# Projektstand & Übergabe

**Stand: 26.07.2026, abends.** Dieses Dokument ist der Einstiegspunkt für eine
neue Session ohne Vorwissen. Es sagt: wo wir stehen, was als Nächstes zu tun
ist, und welche Entscheidungen schon gefallen sind.

Reihenfolge zum Einlesen:
1. **dieses Dokument** — Stand und offene Aufgaben
2. [`hardware-aufbau.md`](hardware-aufbau.md) — der Aufbau am Gerät, **ist jetzt dran**
3. [`entscheidungen.md`](entscheidungen.md) — 54 ADRs mit Messungen, das „Warum"
4. [`bedienung.md`](bedienung.md) — Flashen, Konsole, Ausgabeformat
5. [`uebergabe.md`](uebergabe.md) — die *ursprüngliche* Beschreibung, historisch

---

## Wo wir stehen

| Schritt | Status |
|---|---|
| 1. Repo-Gerüst + Host-CMake | ✅ |
| 2. Signalgenerator + TDD-Baseline | ✅ |
| 3. `shotdsp` implementieren | ✅ |
| 3b. Code-Review + Überarbeitung | ✅ ADR-1…42 |
| 4. ESP-IDF: Tasks, `MOCK_ADC`, Serial-JSON | ✅ host-verifiziert, IDF-Anbindung ungetestet |
| 4b. Zweiter Review + Fixes | ✅ ADR-43…50, ein Blocker |
| 4c. Board festlegen + Frame-Culling | ✅ ADR-51…54 |
| **5. Hardware-Bring-up** | ⏭️ **als Nächstes, Anleitung liegt bereit** |
| 6. MQTT + HA-Discovery | offen |
| 7. BLE-Skelett | offen |
| 8. Doku: Tuning-Guide, Spektrogramm-Dump | offen |

**14 Tests grün** unter `-std=gnu11 -pedantic -Wall -Wextra -Werror`,
ASan+UBSan clean. Verifikation jederzeit:

```bash
cmake -S host -B build/host && cmake --build build/host
ctest --test-dir build/host --output-on-failure
bash host/tools/syntax_check_firmware.sh      # IDF-Dateien ohne IDF
```

> **Falls `cmake` fehlt:** `pip install --user cmake` (kein root nötig). Auf
> dieser Maschine war CMake nicht systemweit installiert. Und wenn ein Build
> abbricht: `ctest` läuft danach mit den **alten** Binaries weiter und meldet
> fröhlich „100 % passed". Immer erst den Build-Ausgang prüfen.

---

## Hardware: Board ist festgelegt

**Waveshare ESP32-S3-Zero** (ESP32-S3FH4R2, 4 MB Flash + 2 MB PSRAM,
23,5 × 18 mm, USB-C onboard, 240 MHz Dual-Core). 2 Stück, 19,99 €, Lieferung
27.07.2026.

Der Pinplan steht und ist **aus dem offiziellen Schaltplan** belegt, nicht aus
einem Pinout-Bild abgelesen (ADR-51 — die Quellen widersprechen sich, siehe
dort):

| Signal | GPIO | Position auf der 18-poligen Leiste |
|---|---|---|
| MAX9814 OUT → ADC | GPIO1 (`ADC1_CH0`) | links 4, neben 3V3/GND |
| I2S WS | GPIO11 | rechts 5 |
| I2S SCK | GPIO12 | rechts 4 |
| I2S SD | GPIO13 | rechts 3 |

⚠️ **Beim Auspacken zuerst prüfen: Ist USB-C auf der Platine?** Waveshare
verkauft unter „ESP32-S3 Mini" auch den **ESP32-S3-Tiny**, der keinen
USB-Anschluss hat. Dann gilt der Pinplan nicht. Schritt 0 in
[`hardware-aufbau.md`](hardware-aufbau.md).

### Teile-Status

| Teil | Status |
|---|---|
| Waveshare ESP32-S3-Zero (2×) | 🛒 kommt 27.07. |
| INMP441 (I2S-Mikrofon) | ✅ vorhanden |
| **CDM324** Doppler-Radar | ❌ **fehlt**, 6–12 € |
| **MAX9814** Verstärkermodul | ❌ **fehlt**, 5–9 € |
| 100 nF / 4,7 Ω / 470 µF | vermutlich im Sortiment |
| Stiftleisten 2 × 9, 2,54 mm | nur falls die „-M"-Variante ohne Leisten kam |
| Lötkolben, Steckbrett, Multimeter | vorhanden |

**Block A und B des Aufbaus brauchen kein Radar** — Software im Mock-Betrieb
und der Mikrofon-Trigger sind also sofort machbar, sobald das Board da ist. Das
validiert die komplette Kette bis auf den Radarpfad.

---

## 🔜 Nächste Aufgabe: Bring-up am Gerät

Die drei Vorarbeiten sind **erledigt**: C6-Änderungen zurückgenommen,
Waveshare-Pinbelegung recherchiert und eingesetzt, Frame-Culling implementiert.

Reihenfolge steht in [`hardware-aufbau.md`](hardware-aufbau.md):
Schritt 0 (Board identifizieren) → Block A (Mock-Betrieb, validiert die Software
ohne jedes Bauteil) → Block B (Mikrofon, Klatsch-Test) → Block C (5-V-Filter,
Spannung messen) → Block D (Radar, Handbewegungstest).

**Beim ersten Boot zwei Zahlen mitnehmen:**

1. Der Boot-Banner gibt `free`, `min_free` und `largest_internal` aus — damit
   wird die RAM-Rechnung (81,3 KiB statisch für die Messpuffer, ADR-54)
   verifiziert statt geschätzt.
2. Das Debug-Log zeigt die Dauer von `shot_analyze()`. Erwartung nach dem
   Culling: **~2–3 ms** (8 statt 22 FFTs). Das ist gerechnet, nicht gemessen.

---

## Was seit dem letzten Stand passiert ist

**Board und Pinplan** (ADR-51/52). Der ursprüngliche Plan legte I2S auf
GPIO5/6/7 — das sind `ADC1_CH4/5/6`. Da ADC2 auf dem S3 im DMA-Modus laut
Errata ADC-183 unbrauchbar ist, hätte das drei von zehn nutzbaren Analogkanälen
für Digitalsignale verbraucht. Jetzt liegt I2S auf GPIO11/12/13 (den
ADC2-Pins, für uns ohnehin wertlos) und zusätzlich auf der **gegenüberliegenden
Reihe**, 15,24 mm vom Analogeingang — SCK taktet mit ~1 MHz, und räumlicher
Abstand ist die einzige Übersprechdämpfung, die man nachträglich nicht mehr
bekommt.

**Frame-Culling** (ADR-54). `sg_compute()` rechnete alle 22 Frames des
Analysefensters, verwendet werden aber nur die 8, die vollständig in ein
Messfenster fallen. Jetzt wird vorausgewählt. Gemessen:

| | vorher | jetzt |
|---|---|---|
| Gerechnete FFTs pro Schuss | 22 | **8** (5 Schläger + 3 Ball) |
| Statischer RAM der Messpuffer | 124,7 KiB | **81,3 KiB** |

43,4 KiB gespart (35 %). Zwei Fußangeln sind dabei bewusst verbaut: Die
Fensterbedingung existiert nur **einmal** (`frame_in_window()`, von Vorauswahl
und `collect_window()` benutzt), und ein Abschneiden der Auswahl ist ein harter
Fehler statt einer stillen Kürzung — sonst verliert man das Ballfenster und ein
guter Schuss käme als `no_ball_peak` heraus. Der Test hält
`fft_frames == club_frames + ball_frames` fest.

**Nebenbefunde, mit erledigt:**

- **ADR-43…50 waren nie dokumentiert.** Acht ADR-Nummern wurden im Code
  referenziert, aber nur dort begründet — die Verweise zeigten ins Leere.
  Nachgetragen. Der Abgleich „referenzierte gegen dokumentierte ADR-Nummern"
  lohnt sich als wiederkehrende Prüfung.
- **Die Ringpuffer-Zusage hing an einer Chip-Eigenschaft** (ADR-53). ADR-43
  begründet, warum `volatile` ohne Speicherbarrieren reicht — unter anderem
  damit, dass „der C6 nur einen Kern hat". Mit der Rückkehr zum S3
  (`LM_CORE_DSP = 1`) wurde daraus stillschweigend eine Annahme über das
  Task-Layout. Sie hält, weil Sampler und DSP auf denselben Kern gepinnt sind —
  aber nur deshalb. Jetzt an drei Stellen als Bedingung markiert.
- **Doppelt gepflegte Trigger-Konstanten.** `LM_TRIGGER_THRESHOLD_DB` und
  `LM_TRIGGER_DEBOUNCE_MS` standen in `config.h` *und* in `shot_tuning.h`. Die
  Werte waren gleich, deshalb fiel es nicht auf — genau der Fehlermodus, gegen
  den ADR-8 geschrieben wurde. Aus `config.h` entfernt.
- **`LM_SG_MAX_FRAMES` ist jetzt eine Formel** aus den Fenstergrenzen statt
  einer gepflegten 29. Die Grenzen sind TUNING-Werte; eine feste Zahl wäre beim
  ersten Nachziehen am Abschlagplatz zu klein geworden.
- **`docs/steckbrett-aufbau.md`** nannte noch den alten Pinplan und ist jetzt
  ein Verweis auf `hardware-aufbau.md`. Ein Dokument mit falschen Pins ist
  schlechter als keines.

---

## Was beim ersten `idf.py build` erfahrungsgemäß bricht

Die IDF-Anbindung (`firmware/main/*.c`) ist **nur syntaktisch geprüft** — gegen
selbst nachgebaute Stubs, nicht gegen die echte API. Ein Reviewer hat sie gegen
die Espressif-Quellen verifiziert und diese Punkte bestätigt bzw. gefunden:

**Bestätigt korrekt** (nicht „reparieren"): `type2`-Bitfeld (auf dem S3 gibt es
`type1` gar nicht), Philips- statt MSB-Slot für den INMP441, `int32_t` + `>>8`
für die 24-Bit-Extraktion, `SOC_ADC_DIGI_RESULT_BYTES`, Aufrufreihenfolge
`new_handle → config → start`, Partitionstabelle nachgerechnet, alle
Kconfig-Namen außer dem einen unten.

**Noch offen / zu beachten:**

| Punkt | Was tun |
|---|---|
| **IDF-Version ≥ 5.2** | `ADC_ATTEN_DB_12` existiert davor nicht (heißt `ADC_ATTEN_DB_11`). Auf v5.0–5.0.4 und v5.1–5.1.2 bricht der Build. |
| `i2s_channel_read(..., portMAX_DELAY)` | Timeout ist **Millisekunden**, nicht Ticks — `0xFFFFFFFF` läuft in `pdMS_TO_TICKS` über (≈71 min statt unendlich). Auf `1000` ändern. |
| `adc_continuous_read(..., portMAX_DELAY)` | Funktioniert nur numerisch zufällig. Sauber ist `ADC_MAX_DELAY`. |
| `g_app.stats` | Nicht-atomare `++` aus drei Tasks → verlorene Zählungen. `_Atomic uint32_t` oder Spinlock. Betrifft genau die Diagnosezahlen, denen man trauen will. |
| `debug_mode`, `mock_requested` | Cross-Task geteilt, nicht `volatile`. Mit LTO würde `sampler_task` die Mock-Anforderung nie sehen. |
| `xTaskCreatePinnedToCore` | Rückgabewert ungeprüft — bei Heap-Mangel läuft die Firmware „gebootet" weiter, aber ohne DSP-Task. |
| USB-Serial/JTAG ohne PC | Verwirft Ausgabe nach einmalig ~50 ms. JSON-Zeilen gehen im Betrieb ohne PC **still verloren** — Argument für MQTT/BLE. |
| Mock-Sampler | `(256*1000)/40000` ist Integer-Division → 6 statt 6,4 ms, läuft 6,7 % zu schnell. Nur `LM_MOCK_ADC=1`. |
| `sdkconfig.defaults` | Nach dem ersten Build ins **erzeugte** `sdkconfig` schauen, nicht in die `.defaults`. Eine wirkungslose Zeile sieht aus wie eine wirksame (ADR-47). |

---

## Architektur in drei Sätzen

**Was rechnet oder entscheidet, gehört in `components/` und ist host-getestet.
In `main/` bleibt nur Verdrahtung.** Deshalb sind von Schritt 4 fünf von sieben
Bausteinen verifiziert, obwohl noch keine Hardware lief.

- `components/shotdsp/` — Spektrogramm, Peak-Suche, Schuss-Analyse, Confidence.
  Frei von ESP-IDF, allokationsfrei (statische Scratch-Puffer).
  **`shot_tuning.h` ist die EINZIGE Quelle aller Tuning-Werte** —
  `test_config_bridge` hält fest, dass Firmware und Tests dasselbe sehen.
- `components/lmcore/` — Ringpuffer, Impact-Trigger, JSON, Konsole,
  Mock-Signalquelle. Ebenfalls plattformunabhängig.
- `firmware/main/` — ADC/I2S/FreeRTOS-Glue. IDF-abhängig, nur syntaxgeprüft.

Nebeneffekt, der sich schon zweimal ausgezahlt hat: Der Zielchip hat zweimal
gewechselt, ohne dass eine Zeile Algorithmus angefasst werden musste.

---

## Die wichtigsten inhaltlichen Entscheidungen

Details mit Messungen in [`entscheidungen.md`](entscheidungen.md). Das
Wesentliche:

**Die Spec war an mehreren Stellen physikalisch falsch.** Sie forderte für den
Schläger „höchsten Peak … Median der letzten 3 Spektren" — zwei widersprüchliche
Schätzer, und beide unterschätzen, weil der Schlägerkopf bis zum Impact
*beschleunigt*. Umgekehrt *verzögert* der Ball im Messfenster. Gesucht sind aber
die Werte **am Impact**. Deshalb: Regression über die Frames, extrapoliert auf
t=0 (Schläger quadratisch, Ball linear).

| Größe | Spec-Variante | jetzt |
|---|---|---|
| Schläger, beschleunigend | −14,6 % | **+0,04 %** |
| Ball 50/70/90 m/s | ~−1 % | **+0,03/+0,05/+0,07 %** |

**Drei von vier Schutzschichten wirkten nicht** und sind neu kalibriert:
SNR-Gate von 10 auf 14 dB (bei 10 dB passierten **34 %** reiner Rauschspektren),
absoluter Energieboden (ohne den wurde Rundungsrauschen zum Peak → Phantom-Schuss
bei DC-Eingang), Plausibilitätsbänder auf realistische Werte, und die
Confidence-Skala um den gemessenen FFT-Prozessgewinn von +26,5 dB korrigiert
(sie war über einen 100×-Rauschbereich konstant 1,00 und damit wertlos).

⚠️ **Alle Genauigkeitszahlen sind Selbstkonsistenz, nicht Genauigkeit.** Sie
sind gegen dasselbe Signalmodell gemessen, das der Analyzer annimmt. Das
Akzeptanzkriterium „±5 % gegenüber einer Referenz" ist **unberührt** und braucht
echte Schläge gegen einen Range-Monitor.

---

## Offene Punkte für die Hardware-Phase

1. **Zirkularität** — siehe oben. Echte Messung gegen Referenz nötig.
2. **Trigger-Jitter** — alle Fenster sind relativ zum *exakten* Impact-Index
   gerechnet. Das Mikrofon liefert ihn mit Latenz und Jitter
   (`TRIGGER_LATENCY_MS` = 4 ms angenommen). Das Schlägerfenster endet bei
   −3 ms, hat also wenig Rand. Symptom bei zu viel Jitter: `club_frames`
   schwankt stark von Schlag zu Schlag — und weil das Culling jetzt genau diese
   Frames rechnet, sieht man es direkt an `fft_frames`.
3. **Das reale Chirp-Profil** — `club_curv` ist eine plausible Annahme, kein
   gemessenes Profil. `plot_spectrogram.py --profile` liefert genau diese Kurve
   aus echten Aufnahmen.
4. **`LM_PEAK_ABS_MIN_MAG`** ist gegen Float-Residuen dimensioniert, nicht gegen
   den realen ADC-Rauschteppich. Am Aufbau nachziehen.
5. **Laufzeit auf dem S3** ist gerechnet (~2–3 ms), nicht gemessen.
6. **`dump` (Spektrogramm-CSV)** fehlt noch — der Analyzer behält das
   Spektrogramm nicht über den Aufruf hinaus. Schritt 8.
7. **Spannung am Radar messen.** Der RC-Filter kostet Spannung: 10 Ω bei 40 mA
   sind 0,4 V, und das CDM324 will ≥ 4,75 V. Deshalb 4,7 Ω im Guide — aber
   nachmessen.

---

## Kein Git-Remote

Das Repo ist **rein lokal** (`git remote -v` ist leer), Branch `master`.
Falls ein GitHub-Remote gewünscht ist: `xerxesxe/launch-monitor` wäre konsistent
zu den anderen Projekten.
