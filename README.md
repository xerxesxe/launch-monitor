# launch-monitor

**English summary.** A DIY golf launch monitor built from an ESP32-S3 and a
~24 GHz CDM324 Doppler radar. The goal is to measure club speed, ball speed and
smash factor for about €55 in parts. The signal processing is plain C without
ESP-IDF dependencies or heap allocation, and is covered by 16 host tests.
**Work in progress: board, microphone trigger and analysis pipeline run on the
device, but detecting a moving target with the radar has not been proven yet.**
The documentation is in German.

---

DIY Golf Launch Monitor — ESP32-S3-Firmware, die aus einem **CDM324
24,125-GHz-Doppler-Radar** Ball- und Schlägergeschwindigkeit sowie den
Smash-Faktor extrahiert und per serieller Schnittstelle als JSON ausgibt
(MQTT und BLE sind geplant).

Low-Cost-Nachbau (~55 €) der Kernfunktion eines Launch-Monitors
(Vorbild: Shot Scope LM1 / Rapsodo MLM).

- **Projektstand & offene Aufgaben:** [`docs/STATUS.md`](docs/STATUS.md)
  ← *hier anfangen, auch nach einer Pause*
- **Hardware-Aufbau:** [`docs/hardware-aufbau.md`](docs/hardware-aufbau.md)
- **Bedienung** (Flashen, Konsole, Ausgabeformat, Tuning):
  [`docs/bedienung.md`](docs/bedienung.md)
- **Entscheidungen, Messungen und Abweichungen von der Spec:**
  [`docs/entscheidungen.md`](docs/entscheidungen.md) ← *hier steht das Warum*
- **Ursprüngliche Projektbeschreibung:** [`docs/uebergabe.md`](docs/uebergabe.md)


> **Status (August 2026): in Arbeit, noch kein funktionierender Launch-Monitor.**
>
> | Baustein | Stand |
> |---|---|
> | Firmware auf dem Board, Auswertung im Mock-Betrieb | ✅ läuft (ADR-61) |
> | Mikrofon-Trigger | ✅ 15 von 15 Klatschern erkannt (ADR-62) |
> | Radar und Verstärker | verdrahtet, liefern ein Signal (ADR-63) |
> | Bewegung sicher per Radar erkennen | ❌ **noch nicht nachgewiesen** (ADR-68) |
> | Messung echter Schläge | offen |
>
> Frühere Hinweise auf einen Nachweis wurden zurückgezogen, weil sie innerhalb
> der Streuung zweier Ruhemessungen lagen. Nächster Schritt ist ein Verstärker
> mit fester Verstärkung
> ([Block E](docs/hardware-aufbau.md#block-e--verstärker-mit-fester-verstärkung-mcp602)).

## Was das Gerät messen soll — und wie genau es das tut

Ein Launch-Monitor berichtet die Geschwindigkeit **zum Impact-Zeitpunkt**: die
Schlägergeschwindigkeit im Moment des Treffens und die **Abflug**geschwindigkeit
des Balls. Beides ist nicht direkt messbar — der Schlägerkopf beschleunigt bis
zum Impact, der Ball verzögert danach durch Luftwiderstand. Deshalb wird die
Geschwindigkeit über das Messfenster als Kurve gefittet und auf **t = 0**
extrapoliert (siehe ADR-4 und ADR-6).

Gemessen gegen synthetische Signale (20–300 Rauschrealisierungen pro Fall):

| Größe | Wahrheit | gemessen | Fehler |
|---|---|---|---|
| Schläger, beschleunigend 25→42 m/s | 42,0 | 42,02 | **+0,04 %** |
| Ball | 50,0 | 50,02 | +0,03 % |
| Ball | 70,0 | 70,03 | +0,05 % |
| Ball | 90,0 | 90,06 | +0,07 % |

⚠️ **Diese Zahlen sind Selbstkonsistenz, nicht Genauigkeit.** Sie sind gegen
dasselbe Signalmodell gemessen, das der Analyzer annimmt. Das
Akzeptanzkriterium „±5 % gegenüber einer Referenz" ist damit **nicht** erfüllt —
das braucht echte Schläge. Siehe „Offene Punkte" in
[`docs/entscheidungen.md`](docs/entscheidungen.md).

### Was das Gerät ablehnt

Ein Messgerät, das bei Unsicherheit rät, ist schlechter als eines, das schweigt.
Jede Verwerfung hat einen benannten Grund (`shot_reject_str()`):

| Grund | Bedeutung |
|---|---|
| `no_ball_peak` | kein gültiger Peak im Ballfenster |
| `ball_inconsistent` | Peak nicht über genug Frames gestützt |
| `harmonic` | Ball ≈ 2× Schläger → ADC-Kompression, keine echte Messung |
| `phantom_same_bin` | Ball == Schläger → durchlaufender Ton, kein Schlag |

Verifiziert abgelehnt: DC-Eingang auf dem MAX9814-Arbeitspunkt (1,25 V),
gesättigter ADC (3,3 V), Nullsignal, „kein Ball" über 300 Rauschrealisierungen
(0 Fehlauslösungen), Signale unter der Detektionsgrenze.

## Lizenz

**AGPL-3.0-or-later** ([`LICENSE`](LICENSE), Herkunft in [`NOTICE`](NOTICE)).
[OpenFlight](https://github.com/jewbetcha/openflight) diente als konzeptionelle
Vorlage; es wurde **kein Fremdcode übernommen**.

## Architektur

Strikte Trennung Hardware ↔ Logik. `shotdsp` ist nachweislich frei von
ESP-IDF-Abhängigkeiten und **allokationsfrei** — kein `malloc` im Messpfad,
also keine Fragmentierung und kein Ausfallmodus „Schlag verschluckt wegen Heap".

```
launch-monitor/
├── firmware/
│   ├── main/                 NUR Verdrahtung, keine Rechenlogik (IDF-abhängig)
│   │   ├── config.h          Hardware: Pins, ADC, Tasks, MQTT/BLE
│   │   ├── app_main.c        4 Tasks, Core-Pinning, Boot-Banner
│   │   ├── sampler.c         adc_continuous / Mock-Playback
│   │   ├── trigger_task.c    I2S-Mikrofon → Impact-Ereignis
│   │   ├── dsp_task.c        Snapshot → shot_analyze → Queue
│   │   └── output_serial.c   JSON-Zeilen + Konsole
│   ├── components/shotdsp/   plattformunabhängige DSP-Lib
│   │   ├── shot_tuning.h     ← EINZIGE Quelle aller Tuning-Werte
│   │   ├── spectrogram.c/.h  STFT, Twiddle-Tabelle, FFT-Backend-Naht
│   │   ├── peak.c/.h         Median-Rauschteppich, SNR + absoluter Boden
│   │   ├── shot_analyzer.c/.h Regression auf t=0, Abweisungen, Confidence
│   │   └── confidence.c/.h
│   ├── components/lmcore/    plattformunabhängige Firmware-Logik
│   │   ├── lm_ring.c/.h      Ringpuffer + Snapshot (monotoner Zähler)
│   │   ├── lm_trigger.c/.h   Impact-Trigger (Warmlauf, Entprellung, Re-Arm)
│   │   ├── shot_json.c/.h    JSON-Serialisierung + Zähler
│   │   ├── lm_console.c/.h   serieller Kommando-Parser
│   │   └── mock_signal.c/.h  synthetischer Schuss als ADC-Codes
│   ├── partitions.csv        2,5 MB App (Default 1 MB reicht nicht)
│   └── sdkconfig.defaults    240 MHz, -O2, Partitionen, FreeRTOS 1 kHz
├── host/                     Host-Build & Tests (kein IDF)
│   ├── replay/               lm_replay: echte Aufzeichnungen durch die Firmware-Kette
│   ├── tests/                16 Tests, CTest
│   └── tools/
│       ├── synth_shot.py     synthetische Signale (WAV/CSV, 7 Presets)
│       ├── plot_spectrogram.py  ASCII-/PNG-Spektrogramm, Geschwindigkeitsprofil
│       └── syntax_check_firmware.sh  IDF-Dateien ohne IDF syntaxprüfen
└── docs/
```

**Architektur-Regel:** Was rechnet oder entscheidet, gehört in `components/` und
ist host-getestet. In `main/` bleibt nur Verdrahtung. So lässt sich fast alles
ohne Hardware prüfen.

## Host-Build & Tests (ohne Hardware)

Benötigt CMake (≥ 3.16), einen C-Compiler und für einen Test `python3`:

```bash
cmake -S host -B build/host
cmake --build build/host
ctest --test-dir build/host --output-on-failure
```

Mit Sanitizern:

```bash
cmake -S host -B build/asan -DLM_SANITIZE=ON
cmake --build build/asan
ctest --test-dir build/asan --output-on-failure
# WSL2: falls ASan hängt (bekanntes ASLR-Problem), `setarch -R ctest ...`
```

**Test-Status: 16/16 grün**, `-pedantic -Wall -Wextra -Werror` warnungsfrei,
ASan+UBSan clean.

| Test | prüft |
|---|---|
| `test_config_bridge` | `config.h` ↔ DSP-Defaults, Geometrie-Invarianten |
| `test_spectrogram` | FFT-Geometrie, Energiekonzentration, Fehlerpfade |
| `test_peak` | Parabel, Median, Bandgrenzen, absoluter Boden, I/Q |
| `test_confidence` | Monotonie je Dimension, Fail-closed, Dämpfungen |
| `test_synth` | Signalgenerator — **ohne** die DSP-Lib (keine Zirkularität) |
| `test_synth_xcheck` | `synth.c` ↔ `synth_shot.py` samplegenau |
| `test_shot_analyzer` | Präzision, Schätzer, Abweisungen, Cosinus |
| `test_smoke` | End-to-End-Invarianten der öffentlichen API |
| `test_lm_ring` | Ringpuffer + Snapshot: Grenzen, Überlauf, DC-Entfernung |
| `test_lm_trigger` | Impact-Trigger: Warmlauf, Entprellung, Re-Arm |
| `test_shot_json` | JSON-Format + Trunkierungsschutz |
| `test_lm_console` | serielle Kommandos + Überlaufschutz |
| `test_lm_ring_race` | Ringpuffer bei gleichzeitigem Schreiben und Lesen |
| `test_lm_tune` | Tuning-Werte zur Laufzeit ändern |
| `test_replay` | Wiedergabe von `rec`-Aufzeichnungen |
| `test_mock_chain` | **komplette Kette** Mock → Ring → Analyse → JSON |

Die ESP-IDF-Dateien brauchen die IDF-Toolchain (per Docker, siehe
[`docs/bedienung.md`](docs/bedienung.md)). Ohne sie gibt es eine schnelle
Syntaxprüfung für **beide** Betriebsarten:

```bash
bash host/tools/syntax_check_firmware.sh
```

Das beweist gültiges C und interne Konsistenz, **nicht** korrekte IDF-API-Nutzung.

## Signale erzeugen und ansehen

```bash
# Synthetischen Schuss erzeugen
python3 host/tools/synth_shot.py --csv shot.csv --wav shot.wav
python3 host/tools/synth_shot.py --preset weak --csv weak.csv
python3 host/tools/synth_shot.py --snr-db 6 --csv noisy.csv
# Presets: clean | weak | clip | double | noball | harmonic | putt

# Ansehen — ASCII (ohne Zusatzpakete) oder PNG (mit matplotlib)
python3 host/tools/plot_spectrogram.py shot.csv
python3 host/tools/plot_spectrogram.py shot.csv --png shot.png

# Geschwindigkeitsverlauf: genau die Kurve, die der Analyzer fittet
python3 host/tools/plot_spectrogram.py shot.csv --profile
```

Der `--profile`-Modus ist das Werkzeug zur Kalibrierung am realen Aufbau — er
zeigt den Schläger-Chirp und den Ball-Ton samt SNR pro Frame.

## Firmware-Build (ESP-IDF ≥ v5.2, Waveshare ESP32-S3-Zero)

Ausführlich in [`docs/bedienung.md`](docs/bedienung.md). Kurzfassung:

```bash
esptool.py --port /dev/ttyACM0 erase_flash   # Board kommt mit MicroPython
cd firmware
idf.py set-target esp32s3                    # verlässlicher als sdkconfig.defaults
idf.py -p /dev/ttyACM0 build flash monitor -DLM_MOCK_ADC=1
```

Im Mock-Betrieb braucht es **kein Radar**: die Firmware erzeugt den Datenstrom
selbst, löst nach 1,5 s einen Schuss aus und gibt das JSON aus. Weitere Schüsse
per `mock` auf der Konsole; `help` zeigt alle Kommandos.

## Fortschritt

- [x] 1. Repo-Gerüst + CMake für Host-Build
- [x] 2. `synth_shot.py` + Unit-Tests (TDD-Baseline)
- [x] 3. `shotdsp` implementieren
- [x] 3b. Code-Review + Überarbeitung (siehe `docs/entscheidungen.md`)
- [x] **4. ESP-IDF: Tasks, `MOCK_ADC`, Serial-JSON-Ausgabe** (host-verifiziert;
      baut gegen die echte IDF-v5.2-API — Docker + CI, ADR-60)
- [x] 4b/4c. Zweiter Review, Board-Festlegung, Frame-Culling
- [x] 4d/4e. Trigger-Jitter-Fix, IDF-Härtung, `rec`+`lm_replay`, `set`,
      Diagnose, Remote+CI (60 ADRs)
- [x] 5a/5b. Board und Mikrofon-Trigger am echten Aufbau (ADR-61/62)
- [x] 5c. Radar und Verstärker verdrahtet (ADR-63)
- [ ] **5d. Bewegung sicher per Radar nachweisen** (Block E, ADR-68)
- [ ] 6. MQTT + HA-Discovery
- [ ] 7. BLE-Skelett (GATT, Notify)
- [ ] 8. Doku: Flash-Anleitung, serielle Kommandos, Tuning-Guide

## TUNING

Alle kalibrierbaren DSP-Werte stehen **an einer Stelle**:
[`firmware/components/shotdsp/shot_tuning.h`](firmware/components/shotdsp/shot_tuning.h).
`test_config_bridge` hält fest, dass Firmware und Tests dieselben Werte sehen.
Hardware-Belange (Pins, ADC-Dämpfung, Trigger, Tasks) stehen in
[`firmware/main/config.h`](firmware/main/config.h).

| Konstante | Default | Bedeutung |
|---|---|---|
| `LM_PEAK_SNR_DB` | 14 dB | Peak über Rauschteppich. Bei 10 dB passieren **34 %** reiner Rauschspektren, bei 14 dB nur 0,005 % |
| `LM_PEAK_ABS_MIN_MAG` | 1e-3 | absoluter Energieboden — ohne ihn wird Rundungsrauschen zum Peak |
| `LM_CLUTTER_CUTOFF_HZ` | 1100 Hz | Körperbewegung/Rückschwung verwerfen |
| `LM_BALL_MIN_HZ` | 2500 Hz | Ball-Kandidaten nur darüber |
| `LM_CLUB_WIN_START_MS` | −55 ms | Schlägerfenster; kürzer = robuster gegen Krümmung, länger = gegen Rauschen |
| `LM_BALL_WIN_END_MS` | 45 ms | darüber bringt der 1/R²-Abfall keine Frames mehr |
| `LM_SPEED_TOL_MS` | 3,0 m/s | Konsistenztoleranz; **muss** die reale Ballverzögerung (bis 2,3 m/s) abdecken |
| `LM_BALL_MIN_CONSIST` | 2 | härteste Konstante — entscheidet über `valid` |
| `LM_SMASH_MIN` / `MAX` | 1,05 / 1,60 | Untergrenze bewusst > 1,0: smash == 1,00 ist die Signatur eines Phantom-Schusses |
| `LM_CONF_SNR_LO/HI_DB` | 18 / 45 | Confidence-Skala; enthält den FFT-Prozessgewinn von +26,5 dB |
| `LM_GAIN_DB` | 40 | MAX9814-Gain (in `config.h`). **Lieber zu niedrig**: Übersteuerung erzeugt Harmonische |

Pinbelegung für den **Waveshare ESP32-S3-Zero**: ADC-Radar **GPIO1**
(`ADC1_CH0` — ADC2 ist auf dem S3 laut Errata ADC-183 für DMA defekt),
I2S WS/SCK/SD **GPIO11/12/13**, I2S L/R → GND. Die I2S-Pins liegen bewusst auf
den ADC2-Kanälen und auf der gegenüberliegenden Pinreihe (ADR-51/52).

⚠️ **Board-Variante prüfen:** Waveshare verkauft unter „ESP32-S3 Mini" auch den
**ESP32-S3-Tiny** ohne USB-Anschluss und mit anderer Belegung. Schritt 0 in
[`docs/hardware-aufbau.md`](docs/hardware-aufbau.md).
