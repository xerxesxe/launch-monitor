# launch-monitor

DIY Golf Launch Monitor — ESP32-S3-Firmware, die aus einem **CDM324
24,125-GHz-Doppler-Radar** Ball- und Schlägergeschwindigkeit sowie den
Smash-Faktor extrahiert und per **Serial / MQTT / BLE** ausgibt.

Low-Cost-Nachbau (~55 €) der Kernfunktion eines Launch-Monitors
(Vorbild: Shot Scope LM1 / Rapsodo MLM).

- **Ursprüngliche Projektbeschreibung:** [`docs/uebergabe.md`](docs/uebergabe.md)
- **Entscheidungen, Messungen und Abweichungen davon:**
  [`docs/entscheidungen.md`](docs/entscheidungen.md) ← *hier steht das Warum*
- **Hardware-Aufbau:** [`docs/steckbrett-aufbau.md`](docs/steckbrett-aufbau.md)

> **Status:** Hardware noch nicht eingetroffen. Die DSP-Logik ist fertig und
> gegen synthetische Signale validiert; Firmware-Bring-up ist Schritt 4.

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
│   ├── main/
│   │   ├── config.h          Hardware: Pins, ADC, Trigger, MQTT/BLE, Tasks
│   │   ├── app_main.c        Task-Architektur (Bring-up Schritt 4)
│   │   └── CMakeLists.txt
│   ├── components/shotdsp/   plattformunabhängige DSP-Lib
│   │   ├── shot_tuning.h     ← EINZIGE Quelle aller Tuning-Werte
│   │   ├── spectrogram.c/.h  STFT, Twiddle-Tabelle, FFT-Backend-Naht
│   │   ├── peak.c/.h         Median-Rauschteppich, SNR + absoluter Boden
│   │   ├── shot_analyzer.c/.h Regression auf t=0, Abweisungen, Confidence
│   │   └── confidence.c/.h
│   ├── partitions.csv        2,5 MB App (Default 1 MB reicht nicht)
│   └── sdkconfig.defaults    240 MHz, -O2, Partitionen, FreeRTOS 1 kHz
├── host/                     Host-Build & Tests (kein IDF)
│   ├── tests/                8 Tests, CTest
│   └── tools/
│       ├── synth_shot.py     synthetische Signale (WAV/CSV, 7 Presets)
│       └── plot_spectrogram.py  ASCII-/PNG-Spektrogramm, Geschwindigkeitsprofil
└── docs/
```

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

**Test-Status: 8/8 grün**, `-Wall -Wextra -Werror` warnungsfrei, ASan+UBSan clean.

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

## Firmware-Build (ESP-IDF v5.x, S3 Mini)

> Skelett — Bring-up in Schritt 4.

```bash
cd firmware
idf.py set-target esp32s3     # verlässlicher als sdkconfig.defaults allein
idf.py build
idf.py -p <PORT> flash monitor
```

Beim ersten Mal: Das Board kommt **mit MicroPython ab Werk** → vorher
`esptool.py erase_flash`.

Mock-Schuss ohne Radar (ab Schritt 4): mit `-DLM_MOCK_ADC=1` kompilieren.

## Fortschritt

- [x] 1. Repo-Gerüst + CMake für Host-Build
- [x] 2. `synth_shot.py` + Unit-Tests (TDD-Baseline)
- [x] 3. `shotdsp` implementieren
- [x] **3b. Code-Review + Überarbeitung** (26 ADRs, siehe `docs/entscheidungen.md`)
- [ ] **4. ESP-IDF: Tasks, `MOCK_ADC`, Serial-JSON-Ausgabe**
- [ ] 5. `adc_continuous`-Sampler + I2S-Trigger (Hardware-Pfad)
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
| `LM_GAIN_DB` | 50 | MAX9814-Gain. **Lieber zu niedrig**: Übersteuerung erzeugt Harmonische |

Pinbelegung: ADC-Radar **GPIO1** (ADC1 — ADC2 ist auf dem S3 laut Errata
ADC-183 für DMA defekt), I2S WS/SCK/SD **GPIO5/6/7**, I2S L/R → GND.

⚠️ **Board-Variante prüfen:** Auf dem S3 Mini **Pro** ist GPIO7 das VDD-Gate der
WS2812 — dort müssen die I2S-Pins wandern.
