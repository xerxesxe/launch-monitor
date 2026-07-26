#!/usr/bin/env python3
"""synth_shot.py — synthetische CDM324-Doppler-Schüsse erzeugen (WAV/CSV).

Bildet dasselbe Signalmodell ab wie host/tests/synth.c. Die Übereinstimmung
ist NICHT nur Absicht, sondern wird von host/tests/test_synth_xcheck.c
samplegenau geprüft (ADR-21) — vorher konnten die beiden unbemerkt driften.

Nur Python-Standardbibliothek.

Modell (Frequenz = Geschwindigkeit * 160,84 Hz pro m/s):
  - Schlägerkopf: v(t) = club_v_end + slope*t + curv*t^2, t <= 0 (ms),
    optional Durchschwung bis +club_follow_ms
  - Impact-Knack: kurzer gedämpfter Breitband-Burst
  - Ball: v(t) = ball_v + ball_decel*t (Luftwiderstand), Amplitude ~ 1/R^2
  - optional zweiter Ball-Ton (Doppel-Peak), gleicher Abfall
  - optional 2. Harmonische des Schlägers (ADC-Kompression)
  - weißes Rauschen (getrennter RNG-Strom) + 50-Hz-Brumm
  - optional hartes Clipping

Presets: clean | weak | clip | double | noball | harmonic | putt

Beispiele:
  python3 synth_shot.py --csv shot.csv --wav shot.wav
  python3 synth_shot.py --preset harmonic --csv h.csv
  python3 synth_shot.py --snr-db 6 --csv noisy.csv

SPDX-License-Identifier: AGPL-3.0-or-later
"""
import argparse
import csv
import math
import struct
import sys
import wave

HZ_PER_MPS = 160.84          # muss zu LM_DOPPLER_HZ_PER_MPS passen
WINDOW_PRE_MS = 80.0         # muss zu LM_WINDOW_PRE_MS passen
WINDOW_POST_MS = 80.0        # muss zu LM_WINDOW_POST_MS passen


def ball_decel(v_ms):
    """Luftwiderstands-Verzögerung [m/s pro ms]. Spiegelt synth_ball_decel()."""
    rho, cd, m = 1.225, 0.25, 0.04593
    d = 0.0427
    A = math.pi * d * d / 4.0
    return (-0.5 * rho * cd * A * v_ms * v_ms / m) / 1000.0


def build_args():
    p = argparse.ArgumentParser(description="Synthetische Doppler-Schüsse erzeugen.")
    p.add_argument("--fs", type=float, default=40000.0)
    p.add_argument("--pre-ms", type=float, default=WINDOW_PRE_MS)
    p.add_argument("--post-ms", type=float, default=WINDOW_POST_MS)

    p.add_argument("--club-v-start", type=float, default=25.0)
    p.add_argument("--club-v-end", type=float, default=42.0,
                   help="Geschwindigkeit AM IMPACT (Ground Truth)")
    p.add_argument("--club-chirp-ms", type=float, default=200.0)
    p.add_argument("--club-curv", type=float, default=0.0,
                   help="[m/s pro ms^2] nichtlineare Beschleunigung")
    p.add_argument("--club-amp", type=float, default=0.30)
    p.add_argument("--club-follow-ms", type=float, default=0.0,
                   help="Durchschwung nach dem Impact [ms]")
    p.add_argument("--club-h2-amp", type=float, default=0.0,
                   help="2. Harmonische (ADC-Kompression)")

    p.add_argument("--ball-v", type=float, default=60.0,
                   help="ABFLUGgeschwindigkeit bei t=0 (Ground Truth)")
    p.add_argument("--ball-decel", type=float, default=None,
                   help="[m/s pro ms]; Standard: physikalisch aus --ball-v")
    p.add_argument("--ball-start-ms", type=float, default=0.5)
    p.add_argument("--ball-duration-ms", type=float, default=75.0)
    p.add_argument("--ball-amp", type=float, default=0.50)
    p.add_argument("--ball-r0-m", type=float, default=2.0,
                   help="Radarabstand; 0 = kein 1/R^2-Abfall")
    p.add_argument("--ball2-v", type=float, default=0.0)
    p.add_argument("--ball2-amp", type=float, default=0.0)

    p.add_argument("--impact-amp", type=float, default=0.60)
    p.add_argument("--impact-ms", type=float, default=1.5)
    p.add_argument("--impact-tau-ms", type=float, default=0.5)

    p.add_argument("--noise-rms", type=float, default=0.02)
    p.add_argument("--snr-db", type=float, default=None,
                   help="setzt --noise-rms so, dass der Ball diesen SNR hat")
    p.add_argument("--hum-amp", type=float, default=0.01)
    p.add_argument("--hum-hz", type=float, default=50.0)

    p.add_argument("--clip", action="store_true")
    p.add_argument("--clip-level", type=float, default=1.0)
    p.add_argument("--seed", type=int, default=12345)
    p.add_argument("--seed-impact", type=int, default=6789)

    p.add_argument("--preset", choices=["clean", "weak", "clip", "double",
                                        "noball", "harmonic", "putt"])
    p.add_argument("--csv")
    p.add_argument("--wav")
    return p.parse_args()


def apply_preset(a):
    if a.preset == "clean":
        a.noise_rms, a.hum_amp = 0.005, 0.0
    elif a.preset == "weak":
        # An der Detektionsgrenze, aber noch messbar (empirisch bestimmt).
        a.club_amp, a.ball_amp, a.noise_rms = 0.06, 0.10, 0.06
    elif a.preset == "clip":
        a.club_amp = a.ball_amp = a.impact_amp = 3.0
        a.clip = True
    elif a.preset == "double":
        a.ball2_v, a.ball2_amp = 45.0, 0.15
    elif a.preset == "noball":
        a.ball_amp = a.ball2_amp = 0.0
    elif a.preset == "harmonic":
        # Putt mit übersteuertem Verstärker: Grundwelle unter der
        # Ball-Untergrenze, 2. Harmonische darüber.
        a.club_v_start = a.club_v_end = 14.0
        a.club_amp, a.club_h2_amp = 0.5, 0.30
        a.club_follow_ms = 60.0
        a.ball_amp = a.ball2_amp = 0.0
        a.impact_amp = 0.0
    elif a.preset == "putt":
        a.club_v_start = a.club_v_end = 12.0
        a.ball_v, a.ball_amp = 16.0, 0.4


def xorshift32(state):
    """Generator, identisch zu urand() in synth.c."""
    x = state if state else 0x1234567
    while True:
        x ^= (x << 13) & 0xFFFFFFFF
        x ^= x >> 17
        x ^= (x << 5) & 0xFFFFFFFF
        yield (x / 0xFFFFFFFF) * 2.0 - 1.0


def generate(a):
    fs = a.fs
    dt_ms = 1000.0 / fs
    n_pre = int(round(a.pre_ms / 1000.0 * fs))
    n_post = int(round(a.post_ms / 1000.0 * fs))
    n = n_pre + n_post

    k = HZ_PER_MPS
    club_slope = ((a.club_v_end - a.club_v_start) / a.club_chirp_ms
                  if a.club_chirp_ms > 0 else 0.0)
    decel = a.ball_decel if a.ball_decel is not None else ball_decel(a.ball_v)
    bt0 = a.ball_start_ms
    bt1 = bt0 + a.ball_duration_ms
    noise_a = a.noise_rms * math.sqrt(3.0)
    tau = 2.0 * math.pi

    rng_noise = xorshift32(a.seed)
    rng_imp = xorshift32(a.seed_impact)

    ph_club = ph_ball = ph_ball2 = 0.0
    out = [0.0] * n

    for i in range(n):
        t_abs_s = i / fs
        t = (i - n_pre) * dt_ms
        v = 0.0

        if a.club_amp != 0.0 and -a.club_chirp_ms <= t <= a.club_follow_ms:
            tc = 0.0 if t > 0.0 else t
            vc = a.club_v_end + club_slope * tc + a.club_curv * tc * tc
            ph_club += tau * vc * k / fs
            v += a.club_amp * math.sin(ph_club)
            if a.club_h2_amp != 0.0:
                v += a.club_h2_amp * math.sin(2.0 * ph_club)

        if a.ball_amp != 0.0 and bt0 <= t <= bt1:
            vb = a.ball_v + decel * t
            ph_ball += tau * vb * k / fs
            amp = a.ball_amp
            if a.ball_r0_m > 0.0:
                dist = a.ball_v * (t - bt0) / 1000.0
                R = a.ball_r0_m + dist
                amp *= (a.ball_r0_m * a.ball_r0_m) / (R * R)
            v += amp * math.sin(ph_ball)

        if a.ball2_amp != 0.0 and bt0 <= t <= bt1:
            ph_ball2 += tau * a.ball2_v * k / fs
            amp2 = a.ball2_amp
            if a.ball_r0_m > 0.0:
                dist = a.ball2_v * (t - bt0) / 1000.0
                R = a.ball_r0_m + dist
                amp2 *= (a.ball_r0_m * a.ball_r0_m) / (R * R)
            v += amp2 * math.sin(ph_ball2)

        # Knack: eigener RNG-Strom, wird immer gezogen (ADR-22)
        if 0.0 <= t <= a.impact_ms:
            r = next(rng_imp)
            if a.impact_amp != 0.0:
                amp = a.impact_amp * (math.exp(-t / a.impact_tau_ms)
                                      if a.impact_tau_ms > 0 else 1.0)
                v += amp * r

        r = next(rng_noise)
        if noise_a != 0.0:
            v += noise_a * r
        if a.hum_amp != 0.0:
            v += a.hum_amp * math.sin(tau * a.hum_hz * t_abs_s)

        if a.clip:
            v = max(-a.clip_level, min(a.clip_level, v))
        out[i] = v

    return out, n_pre


def write_csv(path, samples, impact_index, fs):
    with open(path, "w", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["index", "t_rel_ms", "sample"])
        for i, s in enumerate(samples):
            w.writerow([i, f"{(i - impact_index) / fs * 1000.0:.6f}", f"{s:.9e}"])


def write_wav(path, samples, fs):
    peak = max(1e-9, max(abs(s) for s in samples))
    scale = 32767.0 / max(1.0, peak)
    with wave.open(path, "w") as wv:
        wv.setnchannels(1)
        wv.setsampwidth(2)
        wv.setframerate(int(round(fs)))
        frames = bytearray()
        for s in samples:
            frames += struct.pack("<h", int(max(-32768, min(32767, round(s * scale)))))
        wv.writeframes(bytes(frames))


def main():
    a = build_args()
    if a.preset:
        apply_preset(a)
    if a.snr_db is not None:
        # Ball-Amplitude -> RMS = amp/sqrt(2); Rausch-RMS aus Ziel-SNR.
        a.noise_rms = (a.ball_amp / math.sqrt(2.0)) / (10.0 ** (a.snr_db / 20.0))

    samples, impact_index = generate(a)
    rms = math.sqrt(sum(s * s for s in samples) / len(samples))
    peak = max(abs(s) for s in samples)
    decel = a.ball_decel if a.ball_decel is not None else ball_decel(a.ball_v)

    print(f"Samples {len(samples)}  fs {a.fs:.0f} Hz  impact_index {impact_index} (t=0)  "
          f"RMS {rms:.4f}  Peak {peak:.4f}")
    print(f"Club {a.club_v_start:.0f}->{a.club_v_end:.0f} m/s "
          f"({a.club_v_end * HZ_PER_MPS:.0f} Hz am Impact)  |  "
          f"Ball {a.ball_v:.1f} m/s ({a.ball_v * HZ_PER_MPS:.0f} Hz), "
          f"Verzoegerung {decel * 1000:.1f} m/s^2")
    print(f"Rausch-RMS {a.noise_rms:.4f}")

    if a.csv:
        write_csv(a.csv, samples, impact_index, a.fs)
        print(f"CSV geschrieben: {a.csv}")
    if a.wav:
        write_wav(a.wav, samples, a.fs)
        print(f"WAV geschrieben: {a.wav}")
    if not a.csv and not a.wav:
        print("(kein --csv/--wav — nichts geschrieben)", file=sys.stderr)


if __name__ == "__main__":
    main()
