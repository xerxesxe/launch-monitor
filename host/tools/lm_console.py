#!/usr/bin/env python3
"""lm_console.py — Konsole zum Board: Kommandos senden, Ausgabe mitschneiden.

Gebaut fuer den Bring-up unter WSL2: Windows haelt den COM-Port, WSL das Repo.
Das Skript laeuft mit der WINDOWS-Python (pyserial dort installiert), wird aber
aus WSL heraus aufgerufen:

    WPY=/mnt/c/Users/Mother/AppData/Local/Programs/Python/Python313/python.exe
    $WPY host/tools/lm_console.py --port COM3 --cmd stats
    $WPY host/tools/lm_console.py --port COM3 --reset --listen 12
    $WPY host/tools/lm_console.py --port COM3 --cmd rec --listen 25 --out log.txt

Optionen:
    --reset      vor dem Lauschen einen Hardware-Reset ausloesen (RTS)
    --cmd C      Kommando senden (mehrfach erlaubt, in Reihenfolge)
    --listen S   Sekunden lauschen (Standard 5)
    --out DATEI  Mitschnitt zusaetzlich in Datei (fuer rec_extract.py)
    --quiet      nur in die Datei schreiben, nicht auf stdout

SPDX-License-Identifier: AGPL-3.0-or-later
"""
import argparse
import sys
import time

try:
    import serial
except ImportError:
    sys.exit("pyserial fehlt. In der WINDOWS-Python installieren:\n"
             "  <python.exe> -m pip install --user pyserial")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", default="COM3")
    ap.add_argument("--baud", type=int, default=115200,
                    help="wirkungslos bei USB-Serial/JTAG, nur fuer UART0")
    ap.add_argument("--reset", action="store_true")
    ap.add_argument("--cmd", action="append", default=[])
    ap.add_argument("--listen", type=float, default=5.0)
    ap.add_argument("--out")
    ap.add_argument("--quiet", action="store_true")
    a = ap.parse_args()

    # ⚠ Port OHNE Auto-Reset oeffnen. pyserial setzt DTR/RTS beim Oeffnen per
    # Default aktiv, und das USB-Serial/JTAG des ESP32-S3 macht daraus einen
    # Hardware-Reset (denselben Weg nutzt esptool: "resetting via RTS pin").
    # Folge waere: Jeder Diagnose-Aufruf bootet das Board und nullt damit alle
    # Zaehler — `stats` zeigte dann immer 0 und man sucht den Fehler in der
    # Firmware statt im Werkzeug. Genau das ist beim Bring-up passiert.
    s = serial.Serial()
    s.port = a.port
    s.baudrate = a.baud
    s.timeout = 0.1
    s.dtr = False
    s.rts = False
    s.open()

    if a.reset:
        # Klassische Auto-Reset-Sequenz; esptool nutzt beim S3 denselben Weg
        # ("Hard resetting via RTS pin"). Ohne Reset ist der Boot-Banner weg,
        # weil USB-Serial/JTAG ohne lauschenden Host verwirft.
        s.setDTR(False)
        s.setRTS(True)
        time.sleep(0.15)
        s.setRTS(False)
        time.sleep(0.05)
        s.reset_input_buffer()

    # Kommandos erst nach kurzer Pause: der Konsolen-Task pollt alle 20 ms,
    # und nach einem Reset braucht er ~200 ms bis er ueberhaupt laeuft.
    if a.cmd:
        time.sleep(1.2 if a.reset else 0.2)
        for c in a.cmd:
            s.write((c + "\n").encode())
            s.flush()
            time.sleep(0.15)

    fh = open(a.out, "w", encoding="utf-8", errors="replace") if a.out else None
    t0 = time.time()
    total = 0
    try:
        while time.time() - t0 < a.listen:
            d = s.read(8192)
            if not d:
                continue
            total += len(d)
            txt = d.decode("utf-8", "replace")
            if fh:
                fh.write(txt)
            if not a.quiet:
                sys.stdout.write(txt)
                sys.stdout.flush()
    finally:
        if fh:
            fh.close()
        s.close()

    print(f"\n--- {total} Bytes in {a.listen:.0f} s"
          + (f", Mitschnitt: {a.out}" if a.out else ""), file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
