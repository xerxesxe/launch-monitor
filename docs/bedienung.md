# Bedienung: Flashen, Konsole, Ausgabeformat

Stand: Schritt 4. Die Firmware läuft im **Mock-Betrieb** ohne Radar; der
Hardware-Pfad ist verdrahtet, aber ungetestet (siehe „Was noch nicht geprüft
ist").

---

## 1. Flashen

Einmalige Vorbereitung — das Board kommt **mit MicroPython ab Werk**:

```bash
esptool.py --port /dev/ttyACM0 erase_flash
```

Dann bauen und flashen:

```bash
cd firmware
idf.py set-target esp32s3      # verlässlicher als sdkconfig.defaults allein
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

**Ohne Radar** (Mock-Betrieb, empfohlen für den ersten Boot):

```bash
idf.py -p /dev/ttyACM0 build flash monitor -DLM_MOCK_ADC=1
```

Ein paar Fallen, die Zeit kosten können:

- `sdkconfig.defaults` greift **nur im frischen Build-Verzeichnis**. Wenn schon
  ein `sdkconfig` existiert, wird die Datei ignoriert. Bei Zweifeln:
  `rm -rf build sdkconfig && idf.py set-target esp32s3`.
- Der S3 hängt mit GPIO19/20 direkt am USB-C, es gibt **keinen Bridge-Chip**.
  Der Port heißt deshalb typischerweise `/dev/ttyACM0`, nicht `/dev/ttyUSB0`.
- Kommt das Board nicht in den Bootloader: BOOT (GPIO0) halten, RESET tippen.
- **USB-Serial/JTAG hat keine Baudrate.** Eine Baudraten-Angabe im Monitor ist
  wirkungslos. `LM_UART_BAUD` in `config.h` gilt nur, wenn stattdessen UART0
  als Zweitkanal benutzt wird: GPIO43/44, auf dem ESP32-S3-Zero die beiden
  obersten Pins der rechten Reihe, dort mit TX/RX bedruckt.
- **Der Host-Build braucht CMake ≥ 3.16.** Ist keins installiert (`cmake`
  nicht gefunden), geht es ohne root: `pip install --user cmake`. Das war auf
  dieser Maschine nötig.

---

## 2. Was beim Start passiert

```
I app launch-monitor 0.4.0 | 2 Core(s), rev 0 | mock=1
I app [boot] free=... min_free=... largest_internal=...
I sampler MOCK_ADC aktiv: kein Radar noetig, 'mock' auf der Konsole loest einen Schuss aus
I trigger MOCK: Mikrofonkanal aus mock_signal
I dsp bereit: Fenster 3200+3200 Samples (80+80 ms)
{"event":"status","ts":...,"state":"online","fw":"0.4.0"}
I output bereit — 'help' auf der Konsole
I app [tasks gestartet] free=... min_free=... largest_internal=...
I app MOCK: loese einen Schuss aus
{"event":"shot","ts":...,"ball_speed_ms":60.01,"club_speed_ms":42.02,"smash":1.43,
 "confidence":{"ball":1.00,"club":1.00},"smash_uncertain":false,
 "method":"measured","gain_db":50}
I app [nach erstem Schuss] free=... min_free=... largest_internal=...
```

Die drei `[...]`-Zeilen sind kein Schmuck: mit ihnen wird die RAM-Rechnung aus
[`entscheidungen.md`](entscheidungen.md) (ADR-14) auf echter Hardware
**verifiziert** statt geschätzt. `largest_internal` über viele Schläge zeigt
außerdem, ob Fragmentierung auftritt.

---

## 3. Serielle Kommandos

Eingabe im `idf.py monitor` (Zeile mit Enter abschließen):

| Kommando | Wirkung |
|---|---|
| `help`, `?` | Übersicht |
| `debug on` / `debug off` | Diagnosefelder im JSON, Laufzeitmessung im Log |
| `stats` | Zähler als JSON |
| `stats reset` | Zähler nullen |
| `cfg` | aktive Tuning-Werte ausgeben |
| `mock` | einen synthetischen Schuss auslösen |
| `dump` | Spektrogramm-CSV — **noch nicht implementiert** (Schritt 8) |

Groß-/Kleinschreibung und Leerzeichen sind egal. Überlange Zeilen werden
verworfen (mit Hinweis), nicht in den Stack geschrieben.

Ausgabekonvention: Alles, was mit `{` beginnt, ist eine JSON-Zeile für
Maschinen. Alles mit `#` ist ein Kommentar für Menschen. `I`/`W`/`E` sind
IDF-Logzeilen. Ein Parser auf der Gegenseite kann also strikt auf `{` filtern.

---

## 4. Ausgabeformat

### Gültiger Schuss

```json
{"event":"shot","ts":1234567,"ball_speed_ms":58.71,"club_speed_ms":41.23,
 "smash":1.42,"confidence":{"ball":0.93,"club":0.87},
 "smash_uncertain":false,"method":"measured","gain_db":50}
```

- **`ball_speed_ms`** ist die **Abfluggeschwindigkeit** (auf den
  Impact-Zeitpunkt extrapoliert), nicht der Mittelwert über das Messfenster.
- **`club_speed_ms`** ist die Geschwindigkeit **am Impact**, nicht irgendwo im
  Rückschwung.
- **`smash_uncertain`** ist `true`, wenn der Smash-Faktor außerhalb
  1,05–1,60 liegt. Dann ist mindestens eine der beiden Messungen falsch, und
  die Confidence beider ist gedämpft. **Nicht nur auf `confidence` filtern —
  dieses Flag mit auswerten.**
- Wurde der Schläger nicht gemessen, sind `club_speed_ms` und `smash`
  **`null`** (nicht `0` — mit einer Null würde ein Konsument rechnen).

### Verworfenes Ereignis

```json
{"event":"reject","ts":1234570,"reason":"no_ball_peak","club_speed_ms":42.02}
```

| `reason` | Bedeutung | Was zu tun ist |
|---|---|---|
| `no_ball_peak` | kein gültiger Peak im Ballfenster | Gain hoch, Radar näher/besser ausrichten |
| `ball_inconsistent` | Peak nicht über genug Frames gestützt | Signal zu schwach oder Störer |
| `harmonic` | Ball ≈ 2× Schläger → Verstärker übersteuert | **Gain runter** |
| `phantom_same_bin` | Ball == Schläger → Dauerton, kein Schlag | Störquelle suchen (Lüfter, Netzteil) |
| `spectrogram` | Fenster verpasst oder Analysefehler | `stats` prüfen (`snapshot_missed`) |

### Debug-Modus

`debug on` ergänzt ein `diag`-Objekt:

```json
..."diag":{"club_frames":5,"ball_frames":3,"club_snr_db":47.5,"ball_snr_db":43.2,
 "club_slope":0.0850,"ball_slope":-0.0170,"club_fit":0.97,"ball_fit":0.99},
 "fw":"0.4.0"}
```

Das sind die Größen fürs Tuning:

- **`*_frames`**: zu wenige Frames (< 3) heißt Signal zu schwach oder Fenster
  falsch gelegt.
- **`*_snr_db`**: Abstand zum Rauschteppich. Unter ~20 dB wird es marginal, die
  Schwelle liegt bei 14 dB.
- **`ball_slope`** muss **negativ** sein (der Ball verzögert, ca. −0,017 bei
  60 m/s). Positiv heißt: da ist etwas anderes gemessen worden.
- **`club_slope`** muss **positiv** sein (der Schläger beschleunigt).
- **`*_fit`** nahe 1,0 heißt, die Messpunkte liegen auf der Kurve. Deutlich
  darunter heißt Streuung — meist Störer oder zu wenig SNR.

### Statistik

```json
{"event":"stats","ts":...,"triggers":12,"valid":9,"rejects":3,"no_ball":2,
 "inconsistent":1,"harmonic":0,"phantom":0,"other":0,
 "snapshot_missed":0,"queue_dropped":0}
```

- `triggers` deutlich größer als `valid + rejects`: der Trigger löst aus, ohne
  dass eine Auswertung durchläuft → `snapshot_missed` prüfen.
- `snapshot_missed > 0`: die Auswertung ist zu langsam oder der Ring zu klein
  (siehe ADR-41).
- `queue_dropped > 0`: die Ausgabe kommt nicht nach (z. B. kein PC am USB).

---

## 5. Tuning am realen Aufbau

Alle Werte stehen an **einer** Stelle:
[`firmware/components/shotdsp/shot_tuning.h`](../firmware/components/shotdsp/shot_tuning.h).
`host/tests/test_config_bridge.c` stellt sicher, dass Firmware und Tests danach
dieselben Werte sehen.

Empfohlene Reihenfolge:

1. **Gain wählen.** Lieber zu niedrig als zu hoch: Der MAX9814 sitzt auf 1,25 V
   und darf 2 Vpp liefern, die Spitzen landen damit bei 2,25 V — im
   komprimierenden Bereich des S3-ADC (nutzbar bis ~2900 mV, komprimiert ab
   ~2500 mV). Kompression erzeugt Harmonische. Ein `harmonic`-Reject heißt:
   Gain runter.
2. **Trigger einstellen.** `debug on`, dann von Hand vor dem Mikrofon klatschen
   und `stats` beobachten. `LM_TRIGGER_THRESHOLD_DB` so hoch wie möglich,
   solange echte Schläge zuverlässig auslösen.
3. **Signal prüfen.** Hand vor dem Radar bewegen — im Debug-Spektrum muss sich
   etwas zeigen. Dann einen Ball pendeln lassen und `ball_speed_ms` gegen die
   Erwartung prüfen.
4. **Fenster nachziehen**, falls der Trigger-Jitter größer ist als erwartet
   (ADR-40). Symptom: `club_frames` schwankt stark von Schlag zu Schlag.
5. **Gegen eine Referenz messen** (Range-Monitor). Das ist die einzige Prüfung,
   die das ±5-%-Akzeptanzkriterium wirklich belegt.

Signale ohne Hardware ansehen:

```bash
python3 host/tools/synth_shot.py --preset double --csv shot.csv
python3 host/tools/plot_spectrogram.py shot.csv --profile
```

---

## 6. Was noch nicht geprüft ist

Ehrlich getrennt nach Verifikationsstand:

**Host-verifiziert** (13 Tests, `-Werror`, ASan/UBSan clean): Spektrogramm,
Peak-Suche, Schuss-Analyse, Confidence, Ringpuffer, Impact-Trigger,
JSON-Ausgabe, Konsolen-Parser, und die **komplette Kette**
Mock → Ring → Snapshot → Analyse → JSON (`test_mock_chain`).

**Nur syntaktisch geprüft** (`host/tools/syntax_check_firmware.sh` — gültiges C
und interne Konsistenz, aber **nicht** die ESP-IDF-API): `main/app_main.c`,
`sampler.c`, `trigger_task.c`, `dsp_task.c`, `output_serial.c`.

Erwartete Stolpersteine beim ersten `idf.py build`:

- Feldnamen in `adc_continuous_config_t` / `adc_continuous_handle_cfg_t`
- Das `adc_digi_output_data_t`-Bitfeld (Typ-2-Layout ist chipabhängig)
- I2S-Slot-Konfiguration für den INMP441 (24 bit linksbündig in 32-bit-Slots)
- `getchar()` nicht-blockierend — falls es blockiert, hängt `output_task`; dann
  auf `usb_serial_jtag_read_bytes()` mit Timeout umstellen

**Gar nicht geprüft:** Laufzeit auf dem S3 (gerechnet, nicht gemessen),
Trigger-Jitter, Genauigkeit gegen eine echte Referenz, Verhalten bei
WLAN-Aktivität.

⚠ **Vor dem Löten:** Der Pinplan gilt für den **Waveshare ESP32-S3-Zero**
(ADR-51/52) — ADC auf GPIO1, I2S auf GPIO11/12/13. Bei einem anderen S3-Board
zuerst abgleichen, welche Pins dort überhaupt herausgeführt sind und ob eine
Onboard-Funktion dazwischenliegt; die WS2812 sitzt beim Zero auf GPIO21, bei
anderen Boards oft auf GPIO7 oder GPIO8. Alle Pins stehen zentral in
[`firmware/main/config.h`](../firmware/main/config.h), der Aufbau in
[`hardware-aufbau.md`](hardware-aufbau.md).
