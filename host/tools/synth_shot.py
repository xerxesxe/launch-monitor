#!/usr/bin/env python3
"""synth_shot.py — synthetische CDM324-Doppler-Schüsse erzeugen (WAV/CSV).

Eigenständiges Analyse-/Visualisierungs-Tool. Bildet dasselbe Signalmodell ab
wie host/tests/synth.c (das die Unit-Tests speist), ist hier aber für PC-seitige
Nutzung gedacht: WAV zum Anhören/Plotten, CSV für plot_spectrogram.py und als
Basis für die eingebettete MOCK_ADC-Testsequenz (Übergabe-Schritt 4).

Nur Python-Standardbibliothek (math, wave, csv, argparse, random).

Signalkomponenten (Frequenz = Geschwindigkeit * 161 Hz pro m/s):
  - Schlägerkopf-Chirp (linear v_start -> v_end über chirp_ms, endet am Impact)
  - Impact-Knack (kurzer gedämpfter Breitband-Burst)
  - Ball-Ton (konstante Geschwindigkeit, Amplitudenabfall)
  - optional zweiter Ball-Ton (Doppel-Peak)
  - weißes Rauschen + 50-Hz-Brumm
  - optional hartes Clipping (Übersteuerung)

Presets (--preset): clean | weak | clip | double | noball

Beispiele:
  python3 synth_shot.py --csv shot.csv --wav shot.wav
  python3 synth_shot.py --preset weak --csv weak.csv
  python3 synth_shot.py --club-v-start 42 --club-v-end 42 --ball-v 60 --csv const.csv

SPDX-License-Identifier: AGPL-3.0-or-later
"""
import argparse
import csv
import math
import random
import wave
import struct
import sys

HZ_PER_MPS = 161.0  # Doppler bei 24,125 GHz


def build_params():
    p = argparse.ArgumentParser(description="Synthetische Doppler-Schüsse erzeugen.")
    p.add_argument("--fs", type=float, default=40000.0, help="Samplerate [Hz]")
    p.add_argument("--pre-ms", type=float, default=80.0, help="Buffer vor Impact [ms]")
    p.add_argument("--post-ms", type=float, default=80.0, help="Buffer nach Impact [ms]")

    p.add_argument("--club-v-start", type=float, default=25.0, help="Schläger v am Chirp-Beginn [m/s]")
    p.add_argument("--club-v-end", type=float, default=42.0, help="Schläger v am Impact [m/s]")
    p.add_argument("--club-chirp-ms", type=float, default=200.0, help="Chirp-Dauer [ms]")
    p.add_argument("--club-amp", type=float, default=0.30, help="Schläger-Amplitude")

    p.add_argument("--ball-v", type=float, default=60.0, help="Ball-Geschwindigkeit [m/s]")
    p.add_argument("--ball-start-ms", type=float, default=3.0, help="Ball-Beginn nach Impact [ms]")
    p.add_argument("--ball-duration-ms", type=float, default=60.0, help="Ball-Dauer [ms]")
    p.add_argument("--ball-amp", type=float, default=0.50, help="Ball-Amplitude (0 = kein Ball)")
    p.add_argument("--ball-decay-tau-ms", type=float, default=40.0, help="Ball-Abfall tau [ms]")

    p.add_argument("--ball2-v", type=float, default=0.0, help="Zweiter Ball v [m/s]")
    p.add_argument("--ball2-amp", type=float, default=0.0, help="Zweiter Ball Amplitude (0 = aus)")

    p.add_argument("--impact-amp", type=float, default=0.60, help="Impact-Knack-Amplitude")
    p.add_argument("--impact-ms", type=float, default=1.5, help="Impact-Knack-Dauer [ms]")
    p.add_argument("--impact-tau-ms", type=float, default=0.5, help="Impact-Knack tau [ms]")

    p.add_argument("--noise-rms", type=float, default=0.02, help="Weißes Rauschen (RMS)")
    p.add_argument("--hum-amp", type=float, default=0.01, help="50-Hz-Brumm-Amplitude")
    p.add_argument("--hum-hz", type=float, default=50.0, help="Brumm-Frequenz [Hz]")

    p.add_argument("--clip", action="store_true", help="hartes Clipping aktivieren")
    p.add_argument("--clip-level", type=float, default=1.0, help="Clip-Pegel (Full Scale)")
    p.add_argument("--seed", type=int, default=12345, help="RNG-Seed")

    p.add_argument("--preset", choices=["clean", "weak", "clip", "double", "noball"],
                   help="Edge-Case-Preset (überschreibt einzelne Parameter)")

    p.add_argument("--csv", help="CSV-Ausgabepfad (index, t_rel_s, sample)")
    p.add_argument("--wav", help="WAV-Ausgabepfad (16 bit PCM mono)")
    return p.parse_args()


def apply_preset(a):
    if a.preset == "clean":
        a.noise_rms, a.hum_amp = 0.005, 0.0
    elif a.preset == "weak":
        a.ball_amp, a.club_amp = 0.05, 0.05
        a.noise_rms = 0.08
    elif a.preset == "clip":
        a.club_amp, a.ball_amp, a.impact_amp = 3.0, 3.0, 3.0
        a.clip = True
    elif a.preset == "double":
        a.ball2_v, a.ball2_amp = 45.0, 0.20
    elif a.preset == "noball":
        a.ball_amp, a.ball2_amp = 0.0, 0.0


def generate(a):
    """Erzeugt (samples, impact_index). samples: Liste float."""
    fs = a.fs
    n_pre = round(a.pre_ms / 1000.0 * fs)
    n_post = round(a.post_ms / 1000.0 * fs)
    n = n_pre + n_post

    k = HZ_PER_MPS
    chirp_s = a.club_chirp_ms / 1000.0
    f0, f1 = a.club_v_start * k, a.club_v_end * k
    ball_t0 = a.ball_start_ms / 1000.0
    ball_t1 = ball_t0 + a.ball_duration_ms / 1000.0
    ball_tau = a.ball_decay_tau_ms / 1000.0
    f_ball, f_ball2 = a.ball_v * k, a.ball2_v * k
    imp_t1 = a.impact_ms / 1000.0
    imp_tau = a.impact_tau_ms / 1000.0
    noise_a = a.noise_rms * math.sqrt(3.0)  # Uniform-Amplitude für Ziel-RMS

    rng = random.Random(a.seed)
    tau2 = 2.0 * math.pi

    samples = [0.0] * n
    for i in range(n):
        t_abs = i / fs
        t_rel = (i - n_pre) / fs
        v = 0.0

        if a.club_amp != 0.0 and chirp_s > 0.0 and -chirp_s <= t_rel <= 0.0:
            tau = t_rel + chirp_s
            phase = tau2 * (f0 * tau + (f1 - f0) * tau * tau / (2.0 * chirp_s))
            v += a.club_amp * math.sin(phase)

        if a.ball_amp != 0.0 and ball_t0 <= t_rel <= ball_t1:
            tb = t_rel - ball_t0
            amp = a.ball_amp * (math.exp(-tb / ball_tau) if ball_tau > 0 else 1.0)
            v += amp * math.sin(tau2 * f_ball * tb)

        if a.ball2_amp != 0.0 and ball_t0 <= t_rel <= ball_t1:
            tb = t_rel - ball_t0
            amp = a.ball2_amp * (math.exp(-tb / ball_tau) if ball_tau > 0 else 1.0)
            v += amp * math.sin(tau2 * f_ball2 * tb)

        if a.impact_amp != 0.0 and 0.0 <= t_rel <= imp_t1:
            amp = a.impact_amp * (math.exp(-t_rel / imp_tau) if imp_tau > 0 else 1.0)
            v += amp * rng.uniform(-1.0, 1.0)

        if noise_a != 0.0:
            v += noise_a * rng.uniform(-1.0, 1.0)
        if a.hum_amp != 0.0:
            v += a.hum_amp * math.sin(tau2 * a.hum_hz * t_abs)

        if a.clip:
            v = max(-a.clip_level, min(a.clip_level, v))

        samples[i] = v

    return samples, n_pre


def write_csv(path, samples, impact_index, fs):
    with open(path, "w", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["index", "t_rel_s", "sample"])
        for i, s in enumerate(samples):
            w.writerow([i, f"{(i - impact_index) / fs:.6f}", f"{s:.6f}"])


def write_wav(path, samples, fs):
    peak = max(1e-9, max(abs(s) for s in samples))
    scale = 32767.0 / max(1.0, peak)  # nur runterskalieren, wenn übersteuert
    with wave.open(path, "w") as wv:
        wv.setnchannels(1)
        wv.setsampwidth(2)
        wv.setframerate(int(round(fs)))
        frames = bytearray()
        for s in samples:
            val = int(max(-32768, min(32767, round(s * scale))))
            frames += struct.pack("<h", val)
        wv.writeframes(bytes(frames))


def main():
    a = build_params()
    if a.preset:
        apply_preset(a)
    samples, impact_index = generate(a)

    rms = math.sqrt(sum(s * s for s in samples) / len(samples))
    peak = max(abs(s) for s in samples)
    print(f"Samples: {len(samples)}  fs: {a.fs:.0f} Hz  impact_index: {impact_index} "
          f"(t=0)  RMS: {rms:.4f}  Peak: {peak:.4f}")
    print(f"Ball: {a.ball_v:.1f} m/s -> {a.ball_v * HZ_PER_MPS:.0f} Hz | "
          f"Club: {a.club_v_start:.0f}->{a.club_v_end:.0f} m/s -> "
          f"{a.club_v_start * HZ_PER_MPS:.0f}->{a.club_v_end * HZ_PER_MPS:.0f} Hz")

    if a.csv:
        write_csv(a.csv, samples, impact_index, a.fs)
        print(f"CSV geschrieben: {a.csv}")
    if a.wav:
        write_wav(a.wav, samples, a.fs)
        print(f"WAV geschrieben: {a.wav}")
    if not a.csv and not a.wav:
        print("(kein --csv/--wav angegeben — nichts geschrieben)", file=sys.stderr)


if __name__ == "__main__":
    main()
