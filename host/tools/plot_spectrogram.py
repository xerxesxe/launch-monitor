#!/usr/bin/env python3
"""plot_spectrogram.py — CSV-Dumps visualisieren (Signal, Spektrogramm, Analyse).

Frisst zwei Formate:
  1. Sample-CSV von synth_shot.py:            index, t_rel_ms, sample
  2. Spektrogramm-Dump der Firmware (Debug):  frame, t_rel_ms, bin, freq_hz, mag

Ohne matplotlib/numpy läuft ein ASCII-Modus — auf einer WSL-Konsole ohne
X-Server ist das oft der praktischere Weg, und es hält das Tool
abhängigkeitsfrei. Mit matplotlib gibt es PNG-Ausgabe.

Beispiele:
  python3 synth_shot.py --csv shot.csv
  python3 plot_spectrogram.py shot.csv                 # ASCII-Spektrogramm
  python3 plot_spectrogram.py shot.csv --png shot.png  # braucht matplotlib
  python3 plot_spectrogram.py shot.csv --profile       # Geschwindigkeit über Zeit

SPDX-License-Identifier: AGPL-3.0-or-later
"""
import argparse
import cmath
import csv
import math
import sys

HZ_PER_MPS = 160.84
FFT = 1024
HOP = 256
FS_DEFAULT = 40000.0


# ----------------------------------------------------------------- CSV lesen
def read_samples(path):
    """-> (t_rel_ms[], sample[]) oder None wenn es kein Sample-CSV ist."""
    with open(path, newline="") as fh:
        rows = list(csv.reader(fh))
    if not rows:
        return None
    head = [c.strip().lower() for c in rows[0]]
    if "sample" not in head:
        return None
    it = head.index("sample")
    tt = head.index("t_rel_ms") if "t_rel_ms" in head else None
    t, v = [], []
    for r in rows[1:]:
        if len(r) <= it:
            continue
        v.append(float(r[it]))
        t.append(float(r[tt]) if tt is not None else len(v) - 1.0)
    return t, v


# --------------------------------------------------------------------- FFT
def fft(a):
    """Iterative Radix-2-FFT auf einer Liste komplexer Zahlen."""
    n = len(a)
    if n & (n - 1):
        raise ValueError("Länge muss Zweierpotenz sein")
    j = 0
    a = list(a)
    for i in range(1, n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j ^= bit
        if i < j:
            a[i], a[j] = a[j], a[i]
    length = 2
    while length <= n:
        ang = -2j * math.pi / length
        half = length // 2
        for i in range(0, n, length):
            for k in range(half):
                w = cmath.exp(ang * k)
                u = a[i + k]
                t = w * a[i + k + half]
                a[i + k] = u + t
                a[i + k + half] = u - t
        length <<= 1
    return a


def spectrogram(v, fft_size=FFT, hop=HOP):
    """-> (frames[][bins], n_bins). Hann-gefenstert, wie sg_compute()."""
    win = [0.5 - 0.5 * math.cos(2 * math.pi * i / fft_size) for i in range(fft_size)]
    n_bins = fft_size // 2 + 1
    out = []
    for start in range(0, len(v) - fft_size + 1, hop):
        block = [complex(v[start + i] * win[i], 0.0) for i in range(fft_size)]
        sp = fft(block)
        out.append([abs(sp[b]) for b in range(n_bins)])
    return out, n_bins


# ---------------------------------------------------------------- Ausgaben
RAMP = " .:-=+*#%@"


def ascii_spectrogram(frames, n_bins, fs, t0_ms, hop, max_hz, rows=28, cols=100):
    """Zeit auf der x-Achse, Frequenz (bzw. m/s) auf der y-Achse."""
    if not frames:
        print("keine Frames", file=sys.stderr)
        return
    bin_hz = fs / FFT
    max_bin = min(n_bins - 1, int(max_hz / bin_hz))
    # Auf Rasterzellen reduzieren, jeweils Maximum (Peaks sollen sichtbar sein)
    grid = [[0.0] * cols for _ in range(rows)]
    for ci in range(cols):
        f0 = int(ci * len(frames) / cols)
        f1 = max(f0 + 1, int((ci + 1) * len(frames) / cols))
        for ri in range(rows):
            b0 = int(ri * max_bin / rows) + 1
            b1 = max(b0 + 1, int((ri + 1) * max_bin / rows) + 1)
            m = 0.0
            for f in range(f0, min(f1, len(frames))):
                for b in range(b0, min(b1, n_bins)):
                    if frames[f][b] > m:
                        m = frames[f][b]
            grid[ri][ci] = m

    peak = max(max(r) for r in grid) or 1.0
    floor_db = -45.0
    print(f"\nSpektrogramm  ({len(frames)} Frames, 0 .. {max_hz:.0f} Hz "
          f"= 0 .. {max_hz / HZ_PER_MPS:.0f} m/s)")
    for ri in range(rows - 1, -1, -1):
        hz = (ri + 0.5) * max_bin / rows * bin_hz
        line = ""
        for ci in range(cols):
            val = grid[ri][ci]
            db = 20 * math.log10(val / peak) if val > 0 else -999
            idx = 0 if db < floor_db else min(
                len(RAMP) - 1, int((db - floor_db) / (-floor_db) * (len(RAMP) - 1)))
            line += RAMP[idx]
        print(f"{hz / HZ_PER_MPS:5.1f} m/s |{line}")
    # Zeitachse
    t_end = t0_ms + (len(frames) - 1) * hop / fs * 1000.0 + FFT / fs * 500.0
    print(" " * 11 + "+" + "-" * cols)
    print(" " * 12 + f"{t0_ms:.0f} ms" +
          " " * max(1, cols - 16) + f"{t_end:.0f} ms")
    print(f"           (Impact bei t = 0; Legende: '{RAMP[1]}' = {floor_db:.0f} dB "
          f"... '{RAMP[-1]}' = 0 dB relativ zum Maximum)")


def profile(frames, n_bins, fs, t0_ms, hop, min_hz):
    """Stärkster Peak pro Frame -> Geschwindigkeitsverlauf."""
    bin_hz = fs / FFT
    lo = max(1, int(min_hz / bin_hz))
    print("\nGeschwindigkeitsverlauf (staerkster Peak pro Frame)")
    print(f"{'t_rel[ms]':>10} {'freq[Hz]':>10} {'v[m/s]':>9} {'rel[dB]':>8}")
    peak_all = 0.0
    rows = []
    for i, fr in enumerate(frames):
        best, bmag = lo, 0.0
        for b in range(lo, n_bins - 1):
            if fr[b] > bmag:
                bmag, best = fr[b], b
        # Parabelinterpolation auf dB, wie peak.c
        y0 = 20 * math.log10(max(fr[best], 1e-12))
        ym = 20 * math.log10(max(fr[best - 1], 1e-12))
        yp = 20 * math.log10(max(fr[best + 1], 1e-12))
        den = ym - 2 * y0 + yp
        off = 0.5 * (ym - yp) / den if abs(den) > 1e-12 else 0.0
        off = max(-0.5, min(0.5, off))
        hz = (best + off) * bin_hz
        t = t0_ms + i * hop / fs * 1000.0 + FFT / fs * 500.0
        rows.append((t, hz, hz / HZ_PER_MPS, bmag))
        peak_all = max(peak_all, bmag)
    for t, hz, v, mag in rows:
        db = 20 * math.log10(mag / peak_all) if mag > 0 and peak_all > 0 else -99
        print(f"{t:10.2f} {hz:10.1f} {v:9.2f} {db:8.1f}")


def png(frames, n_bins, fs, t0_ms, hop, max_hz, path):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        print("matplotlib nicht installiert — PNG uebersprungen "
              "(ASCII-Ausgabe funktioniert ohne).", file=sys.stderr)
        return False
    bin_hz = fs / FFT
    max_bin = min(n_bins - 1, int(max_hz / bin_hz))
    data = [[20 * math.log10(max(fr[b], 1e-12)) for fr in frames]
            for b in range(1, max_bin)]
    t_end = t0_ms + (len(frames) - 1) * hop / fs * 1000.0
    fig, ax = plt.subplots(figsize=(11, 5))
    im = ax.imshow(data, aspect="auto", origin="lower",
                   extent=[t0_ms, t_end, bin_hz / HZ_PER_MPS,
                           max_bin * bin_hz / HZ_PER_MPS])
    ax.axvline(0.0, color="w", ls="--", lw=1)
    ax.set_xlabel("Zeit relativ zum Impact [ms]")
    ax.set_ylabel("Geschwindigkeit [m/s]")
    ax.set_title("Doppler-Spektrogramm")
    fig.colorbar(im, ax=ax, label="dB")
    fig.tight_layout()
    fig.savefig(path, dpi=110)
    print(f"PNG geschrieben: {path}")
    return True


def main():
    ap = argparse.ArgumentParser(description="CSV-Dumps visualisieren.")
    ap.add_argument("csv", help="Sample-CSV (index, t_rel_ms, sample)")
    ap.add_argument("--fs", type=float, default=FS_DEFAULT)
    ap.add_argument("--hop", type=int, default=HOP)
    ap.add_argument("--max-hz", type=float, default=16000.0)
    ap.add_argument("--min-hz", type=float, default=1100.0,
                    help="Clutter-Maske für den Profilmodus")
    ap.add_argument("--png")
    ap.add_argument("--profile", action="store_true")
    ap.add_argument("--rows", type=int, default=28)
    ap.add_argument("--cols", type=int, default=100)
    a = ap.parse_args()

    got = read_samples(a.csv)
    if not got:
        print(f"{a.csv}: keine Spalte 'sample' gefunden.", file=sys.stderr)
        return 1
    t, v = got
    if len(v) < FFT:
        print(f"zu wenige Samples ({len(v)} < {FFT})", file=sys.stderr)
        return 1

    frames, n_bins = spectrogram(v, FFT, a.hop)
    t0 = t[0] if t else 0.0
    print(f"{a.csv}: {len(v)} Samples, {len(frames)} Frames "
          f"(FFT {FFT}, Hop {a.hop}, {a.fs:.0f} Hz)")

    if a.profile:
        profile(frames, n_bins, a.fs, t0, a.hop, a.min_hz)
    else:
        ascii_spectrogram(frames, n_bins, a.fs, t0, a.hop, a.max_hz,
                          a.rows, a.cols)
    if a.png:
        png(frames, n_bins, a.fs, t0, a.hop, a.max_hz, a.png)
    return 0


if __name__ == "__main__":
    sys.exit(main())
