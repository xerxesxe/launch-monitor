# launch-monitor

DIY Golf Launch Monitor – ESP32-S3-Firmware, die aus einem **CDM324
24,125-GHz-Doppler-Radar** Ball- und Schlägergeschwindigkeit sowie den
Smash-Faktor extrahiert und per **Serial / MQTT / BLE** ausgibt.

Low-Cost-Nachbau (~55 €) der Kernfunktion eines Launch-Monitors
(Vorbild: Shot Scope LM1 / Rapsodo MLM). Vollständige Spezifikation:
[`docs/uebergabe.md`](docs/uebergabe.md).

> **Status:** Hardware noch nicht eingetroffen. Entwicklung startet im
> **Mock-Modus** — die DSP-/Analyse-Logik (`shotdsp`) ist bewusst
> plattformunabhängig und ohne Radar auf dem Host testbar.

## Lizenz

**AGPL-3.0-or-later** ([`LICENSE`](LICENSE)). Grund: Parameter und die
Schläger/Ball-Trennlogik werden vom Referenzprojekt
[OpenFlight](https://github.com/jewbetcha/openflight) (AGPL-3.0)
übernommen. Kein Code aus proprietären Projekten einmischen.

## Architektur

Strikte Trennung Hardware ↔ Logik:

- **`firmware/components/shotdsp/`** — reine C-Lib ohne ESP-IDF-Abhängigkeit:
  Spektrogramm, Peak-Suche, Schuss-Analyse, Confidence. Auf dem Host
  kompilier- und testbar.
- **`firmware/main/`** — ESP-IDF-Tasks (Sampler, Trigger, DSP, Output) und
  die zentrale [`config.h`](firmware/main/config.h).
- **`host/`** — CMake/CTest-Build von `shotdsp` plus Tools (`synth_shot.py`,
  `plot_spectrogram.py`).

```
launch-monitor/
├── firmware/
│   ├── main/                config.h, app_main.c, (später) sampler/trigger/output
│   └── components/shotdsp/  spectrogram · peak · shot_analyzer · confidence
├── host/                    Host-Build & Tests (kein IDF)
│   ├── tests/               CTest-Suite
│   └── tools/               synth_shot.py, plot_spectrogram.py
├── docs/                    uebergabe.md, steckbrett-aufbau.md
├── LICENSE                  AGPL-3.0
└── README.md
```

## Host-Build & Tests (ohne Hardware)

Benötigt nur CMake (≥ 3.16) und einen C-Compiler:

```bash
cmake -S host -B build/host
cmake --build build/host
ctest --test-dir build/host --output-on-failure
```

## Firmware-Build (ESP-IDF v5.x, S3 Mini)

> Skelett — Bring-up in Schritt 4. Benötigt eine eingerichtete ESP-IDF-Umgebung.

```bash
cd firmware
idf.py set-target esp32s3
idf.py build
idf.py -p <PORT> flash monitor
```

Mock-Schuss ohne Radar (sobald Schritt 4 fertig): mit `LM_MOCK_ADC=1`
kompilieren — die Firmware spielt eine eingebettete Testsequenz ab und
gibt ein JSON-Shot-Event auf Serial aus.

## Fortschritt (Arbeitsauftrag, Übergabe Abschnitt 10)

- [x] 1. Repo-Gerüst + CMake für Host-Build von `shotdsp`
- [x] **2. `synth_shot.py` + erste Unit-Tests (TDD-RED-Baseline für Schritt 3)**
- [ ] 3. `shotdsp` implementieren (Spektrogramm, Peak, Analyse, Confidence)
- [ ] 4. ESP-IDF-Projekt: Tasks, `MOCK_ADC`, Serial-JSON-Ausgabe
- [ ] 5. `adc_continuous`-Sampler + I2S-Trigger (Hardware-Pfad)
- [ ] 6. MQTT + HA-Discovery
- [ ] 7. BLE-Skelett (GATT-Service, Notify)
- [ ] 8. Doku: Flash-Anleitung, serielle Kommandos, Tuning-Guide

**Test-Status (bewusste TDD-RED-Baseline):** Die Verhaltens-Spezifikation für
Schritt 3 liegt als Tests vor. Grün sind `test_smoke` (Linkbarkeit) und
`test_synth` (Signalgenerator-Infrastruktur). **Rot bis Schritt 3** sind
`test_peak`, `test_spectrogram`, `test_confidence` und `test_shot_analyzer` —
die algorithmischen Funktionen (`sg_compute`, `peak_find`, `shot_analyze`,
`confidence_score`) sind noch kompilierbare **Stubs** mit `TODO (Schritt 3)`.
Schritt 3 implementiert `shotdsp`, bis die gesamte Suite grün ist.

Synthetische Signale erzeugen (Analyse/Plot am PC, Edge-Case-Presets):

```bash
python3 host/tools/synth_shot.py --preset double --csv shot.csv --wav shot.wav
# Presets: clean | weak | clip | double | noball
```

## TUNING

Alle kalibrierbaren Werte liegen zentral in
[`firmware/main/config.h`](firmware/main/config.h) und sind dort mit
`TUNING` markiert. Am realen Aufbau nachzujustieren:

| Konstante | Default | Bedeutung |
|---|---|---|
| `LM_CLUTTER_CUTOFF_HZ` | 1100 Hz | Bins darunter verwerfen (Körper/Rückschwung) |
| `LM_BALL_MIN_HZ` | 2500 Hz | Ball-Kandidaten nur darüber (~35 mph) |
| `LM_PEAK_SNR_DB` | 10 dB | Peak muss so viel über dem Rauschteppich liegen |
| `LM_TRIGGER_THRESHOLD_DB` | 20 dB | Impact-Pegelsprung über Hintergrund-RMS |
| `LM_TRIGGER_DEBOUNCE_MS` | 500 ms | Entprellzeit nach Trigger |
| `LM_GAIN_DB` | 50 dB | MAX9814-Gain (Aufbau-abhängig) |
| `LM_SMASH_MIN` / `LM_SMASH_MAX` | 1.0 / 1.6 | Plausibilitätsband Smash-Faktor |

Pinbelegung (ebenfalls `config.h`): ADC-Radar **GPIO1** (ADC1 — **ADC2
verboten**, WLAN-Konflikt), I2S WS/SCK/SD **GPIO5/6/7**, I2S L/R → GND.
