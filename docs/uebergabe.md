# Projekt-Übergabe: DIY Golf Launch Monitor – Firmware (Phase 1)

> ## ⚠️ Status dieses Dokuments
>
> Das ist die **ursprüngliche Projektbeschreibung** (von einer KI verfasst) und
> damit ein historisches Dokument, **nicht** die geltende Spezifikation.
>
> Ein Code-Review am 25.07.2026 hat mehrere Stellen gefunden, an denen diese
> Beschreibung in sich widersprüchlich war oder physikalisch das Falsche
> verlangte. Die geltenden Entscheidungen samt Messreihen stehen in
> **[`entscheidungen.md`](entscheidungen.md)**.
>
> Die wichtigsten Abweichungen:
>
> | Abschnitt hier | Was jetzt gilt | Warum |
> |---|---|---|
> | 4.5 Schläger: „höchster Peak … Median der letzten 3" | quadratische Regression, auf t=0 extrapoliert | in sich widersprüchlich (zwei Schätzer), und beide messen −3 bis −15 % zu langsam, weil der Schlägerkopf beschleunigt (ADR-4) |
> | 4.6 Ball: „höchster Peak im Fenster" | lineare Regression, auf t=0 extrapoliert | der Ball verzögert im Fenster; gesucht ist die Abfluggeschwindigkeit (ADR-6) |
> | 3 Peak-Kriterium „≥ 10 dB über Median" | 14 dB **plus** absoluter Energieboden | bei 10 dB passieren 34 % reiner Rauschspektren; rein relativ macht Rundungsrauschen zum Peak (ADR-7, ADR-7b) |
> | 3 Fensterung nach Frame-Mitte | Frame muss **vollständig** im Fenster liegen | 25,6 ms Frames überlappen die Impact-Grenze und killen gültige Schüsse (ADR-5) |
> | 4.7 Smash-Plausibilität 1,0–1,6 | 1,05–1,60, dämpft zusätzlich die Confidence | smash == 1,00 ist die Signatur eines Phantom-Schusses (ADR-10, ADR-13) |
> | 3 Doppler „161 Hz pro m/s" | 160,84 | exakter Wert aus 2·24,125 GHz/c (ADR-27) |
> | 5 JSON ohne Unsicherheits-Flag | `smash_uncertain` + `reject` gehören hinein | sonst kann ein Konsument eine unplausible Messung nicht erkennen (ADR-13, ADR-28) |
> | 6 Repo-Struktur | `shot_tuning.h` als einzige Tuning-Quelle, Scratch-basierte APIs | Tuning-Werte waren doppelt gepflegt bzw. unerreichbar; 17 mallocs pro Schuss (ADR-8, ADR-14) |
> | 2 Hardware „512 KB SRAM" | der S3 Mini hat **auch 2 MB Quad-PSRAM** (ESP32-S3FH4R2) | in Phase 1 nicht aktiviert, aber Reserve (ADR-14) |
> | — (fehlte) | eigene Partitionstabelle, 240 MHz, `-O2` | sonst bricht der Build in Schritt 6/7 ab bzw. läuft 3–4,5× zu langsam (ADR-25, ADR-26) |
> | 2 MCU „ESP32-S3 Mini (z. B. Wemos)" | **Waveshare ESP32-S3-Zero** | das tatsächlich beschaffte Board; Belegung aus dem Schaltplan belegt (ADR-51) |
> | 7 Pinbelegung I2S GPIO5/6/7 | **GPIO11/12/13** | GPIO5/6/7 sind ADC1-Kanäle und damit zu wertvoll; ADC2 ist per Errata ohnehin unbrauchbar (ADR-52) |
> | 4 „alle Frames des Fensters" | nur die Frames in den Messfenstern | 14 von 22 FFTs wurden nie gelesen; 43,4 KiB RAM gespart (ADR-54) |
>
> Was **unverändert gilt**: Sampling mit 40 kHz, FFT 1024 mit Hann, die
> Task-Architektur, die Mock-First-Teststrategie und die Akzeptanzkriterien.

---

Übergabedokument für Claude Code. Ziel: ESP32-S3-Firmware, die aus einem
CDM324-Doppler-Radar Ballgeschwindigkeit, Schlägergeschwindigkeit und
Smash-Faktor extrahiert und per Serial/MQTT ausgibt.

**Wichtig: Die Hardware ist noch nicht eingetroffen.** Die Entwicklung
beginnt im Mock-Modus (Host-Tests mit synthetischen Signalen). Die
Firmware muss von Anfang an so strukturiert sein, dass DSP-Logik ohne
Hardware auf dem Host testbar ist.

---

## 1. Projektkontext

- Nachbau der Kernfunktion eines Golf-Launch-Monitors (Vorbild:
  Shot Scope LM1 / Rapsodo MLM) mit Low-Cost-Hardware (~55 €).
- Referenzprojekt: **OpenFlight** (github.com/jewbetcha/openflight,
  AGPL-3.0) – nutzt teureres OPS243-Radar, aber die Parameter und
  die Schläger/Ball-Trennlogik dienen als Vorlage.
- **Lizenz-Constraint:** Werden Algorithmen aus OpenFlight portiert,
  ist dieses Projekt bei Veröffentlichung AGPL-3.0. Keinen Code aus
  anderen (proprietären) Projekten des Nutzers einmischen.
- Spätere Phasen (NICHT Teil dieser Übergabe, aber architektonisch
  vorzudenken): iPhone-App (Swift) empfängt Messwerte per **BLE**,
  ergänzt Abflugwinkel/Richtung per 240-fps-Kamera, rendert Shot-Tracer.

## 2. Hardware

| Komponente | Detail |
|---|---|
| MCU | ESP32-S3 **Mini** (z. B. Wemos S3 Mini), 4 MB Flash, 512 KB SRAM |
| Radar | CDM324, 24,125 GHz CW-Doppler, **1 Kanal** (kein I/Q), analoger IF-Out |
| Verstärker | MAX9814-Modul (Mikrofonkapsel entfernt, Radar-IF über 100 nF eingespeist), Gain 40/50/60 dB wählbar, Ausgang 1,25 V DC-Bias, max. 2 Vpp |
| Impact-Trigger | I2S-MEMS-Mikrofon (INMP441-Klasse), 3,3 V |
| Versorgung | USB-Powerbank; Radar+Amp an 5 V über RC-Filter (10 Ω + 470 µF) |

### Pinbelegung (Vorschlag, in `config.h` zentral änderbar)

| Signal | Pin | Anmerkung |
|---|---|---|
| MAX9814 OUT → ADC | GPIO1 | Muss ADC1-Kanal sein (GPIO1–10). **ADC2 verboten** (WLAN-Konflikt) |
| I2S WS/LRCLK | GPIO5 | |
| I2S SCK/BCLK | GPIO6 | |
| I2S SD/DOUT | GPIO7 | |
| I2S L/R | GND (Hardware) | linker Kanal |

Alle Pins als benannte Konstanten, da finales Board-Pinout noch offen.

## 3. Physik & Signal-Spezifikation

- Doppler-Konstante bei 24,125 GHz: **161 Hz pro m/s** (71,7 Hz/mph)
- Erwartete Signale:
  - Schlägerkopf: 20–55 m/s → 3,2–8,9 kHz
  - Ball: 15–90 m/s → 2,4–14,5 kHz
- **ADC-Sampling: 40 kHz**, 12 bit, `adc_continuous` (DMA), 1 Kanal
- **Ringpuffer: ~136 ms** (5.440 Samples, aufrunden auf 8.192 = ~205 ms
  für Puffer-Reserve; Fenster um den Impact: 60 ms davor, 76 ms danach)
- **FFT: 1024 Punkte, Hann-Fenster**, via `esp-dsp` (reelle FFT)
  - Auflösung: 39 Hz/Bin ≈ 0,24 m/s
  - Hop-Size 512 (50 % Overlap) → ~78 Spektren/s fürs Spektrogramm
- **Filter:**
  - DC-/Clutter-Maske: Bins unter ~1,1 kHz (≈ 15 mph) immer verwerfen
    (Körperbewegung, Rückschwung-Faltung)
  - Ball-Kandidaten: nur Peaks über ~2,5 kHz (≈ 35 mph) akzeptieren
  - Peak-Kriterium: lokales Maximum ≥ 10 dB über Median-Rauschteppich
    des Spektrums (Schwelle konfigurierbar)
- **Ein-Kanal-Einschränkung:** Positive/negative Doppler werden
  gefaltet. Bewegungen zum Radar hin (Rückschwung) erscheinen im
  selben Spektrum. Abhilfe: Auswertung strikt auf das Impact-Fenster
  begrenzen (Trigger-basiert), Rückschwung-Zeitraum ignorieren.

## 4. Mess-Logik (Kern-Algorithmus)

1. ADC streamt kontinuierlich in Ringpuffer (DMA, verlustfrei).
2. I2S-Task berechnet laufend RMS/Peak des Mikrofonsignals.
   **Impact-Trigger:** Pegelsprung > konfigurierbarer Schwelle
   (Default: 20 dB über gleitendem Hintergrund-RMS, Entprellzeit 500 ms).
3. Bei Trigger: Ringpuffer einfrieren (Snapshot), asynchron auswerten,
   Sampling läuft weiter.
4. Spektrogramm über das Fenster rechnen.
5. **Schlägergeschwindigkeit:** höchster gültiger Peak im Zeitraum
   [-60 ms … -5 ms] vor Impact, Median über die letzten 3 Spektren
   vor Impact.
6. **Ballgeschwindigkeit:** höchster gültiger Peak ≥ 2,5 kHz im
   Zeitraum [+3 ms … +60 ms] nach Impact. Parabel-Interpolation über
   3 Bins um den Peak für Sub-Bin-Genauigkeit.
7. **Smash-Faktor:** Ball/Schläger. Plausibilität: 1,0–1,6, sonst
   Messung als „unsicher" flaggen.
8. **Confidence pro Metrik** (Muster von OpenFlight übernehmen):
   z. B. SNR des Peaks, Anzahl konsistenter Spektren, Plausibilität.
   Ausgabe immer mit `"confidence": 0.0–1.0` und `"method": "measured"`.
9. Cosinus-Korrektur: In Phase 1 NICHT anwenden (Winkel unbekannt),
   aber als Funktion mit Parameter vorsehen (kommt in Phase 3 von der
   iPhone-App).

## 5. Ausgabe

**Seriell (immer):** Zeilenweise JSON auf USB-CDC, 115200 Baud:
```json
{"event":"shot","ts":1234567,"club_speed_ms":41.2,"ball_speed_ms":58.7,
 "smash":1.42,"confidence":{"club":0.87,"ball":0.93},"gain_db":50}
```
Zusätzlich Debug-Modus (per serielle Kommando umschaltbar): rohes
Spektrum/Spektrogramm als CSV dumpen für Analyse am PC.

**MQTT (Phase 1b, WLAN):** Topic-Schema Home-Assistant-kompatibel:
- `launchmonitor/shot` (JSON wie oben)
- `launchmonitor/status` (online/offline, LWT)
- HA MQTT Discovery (Sensoren: ball_speed, club_speed, smash)
- **Wichtig:** WLAN-TX erzeugt ADC-Störungen → Messen und Senden
  zeitlich trennen: Nach Trigger erst auswerten, dann publizieren.
  Optional: WLAN nur auf Anforderung/nach Schlag verbinden.

**BLE (Phase 2, nur Skelett anlegen):** GATT-Service mit
Notify-Characteristic für Shot-Events (JSON), Gerätename
`OpenLM-XXXX`. Muss mit iOS CoreBluetooth kompatibel sein.

## 6. Software-Architektur

- **Framework: ESP-IDF v5.x** (nicht Arduino) – wegen `esp-dsp`,
  `adc_continuous` und sauberem FreeRTOS-Zugriff.
- Tasks:
  - `sampler_task` (Prio hoch): ADC-DMA → Ringpuffer
  - `trigger_task` (Prio hoch): I2S lesen, RMS, Trigger-Erkennung
  - `dsp_task` (Prio mittel): Snapshot auswerten, Ergebnis in Queue
  - `output_task` (Prio niedrig): Serial/MQTT/BLE
- **Strikte Trennung Hardware/Logik:** Alle DSP- und Analyse-Funktionen
  (FFT-Wrapper, Peak-Suche, Schläger/Ball-Trennung, Confidence) als
  plattformunabhängige C-Module ohne IDF-Abhängigkeiten →
  auf dem Host kompilier- und testbar.

### Repo-Struktur

```
launch-monitor/
├── firmware/                 # ESP-IDF-Projekt
│   ├── main/
│   │   ├── config.h          # Pins, Schwellen, Samplerate
│   │   ├── sampler.c/.h
│   │   ├── trigger.c/.h
│   │   ├── output_serial.c
│   │   ├── output_mqtt.c
│   │   └── app_main.c
│   └── components/
│       └── shotdsp/          # plattformunabhängige DSP-Lib
│           ├── spectrogram.c/.h
│           ├── peak.c/.h
│           ├── shot_analyzer.c/.h   # Kernlogik Abschnitt 4
│           └── confidence.c/.h
├── host/                     # Host-Build & Tests (CMake, kein IDF)
│   ├── tests/                # Unit-Tests (Unity oder CTest)
│   └── tools/
│       ├── synth_shot.py     # synthetische Doppler-Signale erzeugen
│       └── plot_spectrogram.py  # CSV-Dumps visualisieren
├── docs/
│   └── steckbrett-aufbau.md  # existiert bereits (vom Nutzer)
└── README.md
```

## 7. Mock-/Test-Strategie (SOFORT umsetzbar, ohne Hardware)

1. **`synth_shot.py`:** Erzeugt WAV/CSV mit 40 kHz: Chirp des
   Schlägerkopfs (ansteigend 25→42 m/s über 200 ms), Impact-Knack,
   Ball-Ton (konstant abfallende Amplitude, 60 m/s), plus weißes
   Rauschen und 50-Hz-Brumm in wählbarem SNR. Auch Edge-Cases:
   Übersteuerung (Clipping), schwaches Signal, Doppel-Peak.
2. **Host-Tests:** `shotdsp` gegen synthetische Signale; Assertions
   auf Geschwindigkeit ±0,3 m/s und korrekte Confidence-Abstufung
   bei sinkendem SNR.
3. **Firmware-Mock:** Compile-Flag `MOCK_ADC`, das den Sampler durch
   Playback einer eingebetteten Testsequenz ersetzt – damit ist die
   komplette Task-Kette auf dem ESP32 ohne Radar testbar.
4. Erst danach Hardware-Bring-up (Tests 1–4 aus dem
   Steckbrett-Dokument).

## 8. Akzeptanzkriterien Phase 1

- [ ] Host-Testsuite grün (synthetische Schläge, Edge-Cases)
- [ ] Firmware bootet auf S3 Mini, `MOCK_ADC`-Schlag erzeugt korrektes
      JSON auf Serial
- [ ] Mit echter Hardware: Handbewegung sichtbar im Debug-Spektrum
- [ ] Geworfener/gependelter Ball liefert plausiblen Speed-Peak
- [ ] Echter Schlag (Netz/Range): Ball- und Schlägerspeed mit
      Confidence > 0,7; Werte im Plausibilitätsvergleich zu einer
      Referenz (z. B. Range-Monitor) ±5 %
- [ ] MQTT-Anbindung: Schlag erscheint in Home Assistant
- [ ] Keine verlorenen Samples während WLAN-Aktivität (oder WLAN
      nachweislich zeitlich getrennt)

## 9. Bekannte Risiken & Entscheidungen

| Risiko | Umgang |
|---|---|
| MAX9814-Gain reicht nicht (Ball >2 m entfernt) | Kaskade aus 2 Modulen vorgesehen; Gain per `config.h` dokumentieren |
| Powerbank-Rauschen im Spektrum | RC-Filter in Hardware; zusätzlich Notch/Median-Filter im DSP vorsehen |
| ESP32-S3-ADC-Rauschen (~10 bit effektiv) | Genügt: Wir brauchen Frequenz, nicht Amplitude. Kalibrierung unnötig |
| Rückschwung-Faltung (1 Kanal) | Strikte Fensterung um Impact-Trigger |
| Trigger-Fehlauslösung (Sprechen, Wind) | Schwelle + Entprellung konfigurierbar; Plausibilitätscheck (kein Ball-Peak → Event verwerfen, zählen) |
| Upgrade auf I/Q (K-LC2) später | `shotdsp` so schreiben, dass komplexe FFT als Variante ergänzbar ist (Interface: Samples rein, Spektrogramm raus) |

## 10. Arbeitsauftrag an Claude Code (Reihenfolge)

1. Repo-Gerüst + CMake für Host-Build von `shotdsp` anlegen
2. `synth_shot.py` + erste Unit-Tests (TDD für `shot_analyzer`)
3. `shotdsp` implementieren (Spektrogramm, Peak, Analyse, Confidence)
4. ESP-IDF-Projekt: Tasks, `MOCK_ADC`, Serial-JSON-Ausgabe
5. `adc_continuous`-Sampler + I2S-Trigger (Hardware-Pfad)
6. MQTT + HA-Discovery
7. BLE-Skelett (GATT-Service, Notify) – nur Gerüst
8. Doku: Flash-Anleitung, serielle Kommandos, Tuning-Guide

Bei Unklarheiten: Konservative Defaults wählen, in `config.h`
zentralisieren und im README als "TUNING" markieren – der Nutzer
kalibriert am realen Aufbau nach.
