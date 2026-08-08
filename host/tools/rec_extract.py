#!/usr/bin/env python3
"""rec_extract.py — `rec`-Dump aus einem Terminal-Log herausziehen (ADR-57).

Am Gerät `rec` eingeben und das Terminal-Log speichern (z. B. mit
`idf.py monitor | tee log.txt` oder der Log-Funktion des Terminals). Dann:

    python3 host/tools/rec_extract.py log.txt > schuss.txt
    ./build/host/replay/lm_replay schuss.txt

Das Gerät sendet:

    #rec v1 fs=40000 bits=12 n=8192 first=123456 torn=256
    #recdata
    0f3a 0e2c ... (32 Hex-Codes je Zeile)
    #recend n=8192

Dieses Skript prüft die Vollständigkeit (n stimmt mit recend überein — eine
halbe Aufzeichnung durch abgerissenes USB soll auffliegen, nicht leise
kürzere Daten liefern) und schneidet die `torn`-Kopfsamples ab, die der
weiterlaufende Sampler während des Dumps überschrieben haben kann.

Sind mehrere Dumps im Log, wird standardmäßig der LETZTE genommen
(--index wählt anders).
"""
import argparse
import re
import sys


def parse_header(line: str) -> dict:
    meta = {}
    for key, val in re.findall(r"(\w+)=(-?\d+)", line):
        meta[key] = int(val)
    return meta


def extract(text: str):
    """Alle vollständigen Dumps als Liste von (meta, samples)."""
    dumps = []
    # Marker freistellen: Sie kleben regelmäßig hinter einer fremden Ausgabe
    # ("…club_speed_ms"#rec v1 fs=…"), weil die Zeile davor beim Senden
    # abgeschnitten wurde. Ohne Umbruch findet die Suche unten den Header
    # nicht und meldet "kein Dump gefunden" — obwohl er vollständig da ist.
    text = re.sub(r"(?<!\n)(#rec(?: v|data|end))", r"\n\1", text)
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        if lines[i].startswith("#rec ") or lines[i].startswith("#rec\t"):
            meta = parse_header(lines[i])
            samples = []
            skipped = []
            j = i + 1
            end_n = None
            while j < len(lines):
                ln = lines[j].strip()
                if ln.startswith("#recend"):
                    m = re.search(r"n=(\d+)", ln)
                    end_n = int(m.group(1)) if m else None
                    break
                if ln.startswith("#recdata") or not ln:
                    j += 1
                    continue
                # Zeile mit Hex-Codes — fremde Logzeilen (ESP_LOG etc.)
                # dazwischen werden übersprungen statt den Dump zu killen.
                toks = ln.split()
                if all(re.fullmatch(r"[0-9a-fA-F]{1,4}", t) for t in toks):
                    samples.extend(int(t, 16) for t in toks)
                else:
                    skipped.append(ln)
                j += 1
            expect = meta.get("n")
            if end_n is not None and expect is not None \
                    and end_n == expect and len(samples) == expect:
                dumps.append((meta, samples))
            else:
                print(f"# WARNUNG: unvollständiger Dump übersprungen "
                      f"(erwartet n={expect}, Endmarke n={end_n}, "
                      f"gelesen {len(samples)})", file=sys.stderr)
                # Ohne diesen Auszug sieht man der Zahl nicht an, WARUM Daten
                # fehlen. Verschränkte Ausgaben (ESP_LOG mitten in einer
                # Datenzeile) kosten je 32 Samples und sahen früher genauso
                # aus wie ein abgerissenes USB-Kabel — siehe ADR-64.
                for ln in skipped[:3]:
                    print(f"#   verworfene Zeile: {ln[:90]}", file=sys.stderr)
                if len(skipped) > 3:
                    print(f"#   … und {len(skipped) - 3} weitere",
                          file=sys.stderr)
            i = j + 1
        else:
            i += 1
    return dumps


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("log", help="Terminal-Log mit mindestens einem rec-Dump "
                                "('-' = stdin)")
    ap.add_argument("--index", type=int, default=-1,
                    help="welcher Dump bei mehreren (0 = erster, "
                         "Standard: letzter)")
    ap.add_argument("--keep-torn", action="store_true",
                    help="die als zerrissen markierten Kopfsamples behalten")
    args = ap.parse_args()

    text = sys.stdin.read() if args.log == "-" else \
        open(args.log, encoding="utf-8", errors="replace").read()
    dumps = extract(text)
    if not dumps:
        print("rec_extract: kein vollständiger #rec-Dump im Log gefunden",
              file=sys.stderr)
        return 1

    try:
        meta, samples = dumps[args.index]
    except IndexError:
        print(f"rec_extract: nur {len(dumps)} Dump(s) im Log, "
              f"--index {args.index} gibt es nicht", file=sys.stderr)
        return 1

    torn = meta.get("torn", 0)
    if torn and not args.keep_torn:
        samples = samples[torn:]

    print(f"# rec_extract: fs={meta.get('fs')} bits={meta.get('bits')} "
          f"n={len(samples)} first={meta.get('first')} "
          f"(torn={torn}{' behalten' if args.keep_torn else ' abgeschnitten'})")
    for k in range(0, len(samples), 16):
        print(" ".join(str(s) for s in samples[k:k + 16]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
