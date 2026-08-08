# Projektstand & Übergabe

**Stand: 29.07.2026.** Dieses Dokument ist der Einstiegspunkt für eine
neue Session ohne Vorwissen. Es sagt: wo wir stehen, was als Nächstes zu tun
ist, und welche Entscheidungen schon gefallen sind.

Reihenfolge zum Einlesen:
1. **dieses Dokument** — Stand und offene Aufgaben
2. [`hardware-aufbau.md`](hardware-aufbau.md) — der Aufbau am Gerät, **ist jetzt dran**
3. [`entscheidungen.md`](entscheidungen.md) — 63 ADRs mit Messungen, das „Warum"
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
| 4d. Dritter Review: Trigger-Jitter + IDF-Härtung | ✅ ADR-55/56 |
| 4e. Bring-up-Werkzeuge: rec/replay, `set`, Diagnose, Docker-Build, CI | ✅ ADR-57…60 |
| **5a. Block A am Gerät: Mock-Schuss → JSON** | ✅ **28.07. bestanden (ADR-61)** |
| **5b. Block B: Mikrofon, Klatsch-Test** | ✅ **29.07. bestanden — 15/15 (ADR-62)** |
| 5c. Block C/D: Radar + Verstärker verdrahtet | ✅ **29.07. — ADC misst 1,39 V ± 31 mV (ADR-63)** |
| 5d. Handbewegungstest: Bewegung → Frequenz | ⏭️ **als Nächstes** |
| 6. MQTT + HA-Discovery | offen |
| 7. BLE-Skelett | offen |
| 8. Doku: Tuning-Guide, Spektrogramm-Dump | offen |

**16 Tests grün** unter `-std=gnu11 -pedantic -Wall -Wextra -Werror`,
ASan+UBSan clean. Verifikation jederzeit:

```bash
cmake -S host -B build/host && cmake --build build/host
ctest --test-dir build/host --output-on-failure
bash host/tools/syntax_check_firmware.sh      # IDF-Dateien ohne IDF (schnell)
# Voller IDF-Build ohne Hardware (Docker, ~3 min): bedienung.md Abschnitt 5b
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
| Waveshare ESP32-S3-Zero (2×) | ✅ da, geflasht, Block A bestanden |
| INMP441 (I2S-Mikrofon) | ✅ vorhanden |
| **CDM324** Doppler-Radar | ❌ **fehlt**, 6–12 € |
| **MAX9814** Verstärkermodul | ❌ **fehlt**, 5–9 € |
| 100 nF / 4,7 Ω / 470 µF | vermutlich im Sortiment |
| **Stiftleisten 2 × 9, 2,54 mm** | ❌ **fehlen** — Board kam ohne, für Block B nötig |
| Lötkolben, Steckbrett, Multimeter | vorhanden |

**Block A und B brauchen kein Radar.** Block A ist bestanden (ADR-61);
Block B braucht nur Stiftleisten und das vorhandene INMP441.

---

## 🔜 Nächste Aufgabe: Block B (Mikrofon)

**Block A ist am 28.07. bestanden** — die Firmware läuft auf dem echten Board,
der Mock-Schuss geht durch die komplette Kette (Details und Messwerte in
ADR-61). Damit ist die Software am Zielchip validiert, ohne ein einziges
Bauteil.

Was Block B braucht: **2 × 9 Stiftleisten** (2,54 mm) auflöten und das
vorhandene **INMP441** nach `hardware-aufbau.md` verdrahten (I2S auf
GPIO11/12/13, L/R an GND). Test: `debug on`, in die Hände klatschen —
`triggers` muss hochzählen, und mangels Radar kommt ein `reject` mit
`no_ball_peak`. **Das ist der Erfolg.**

### Flashen unter WSL2 — ohne usbipd, ohne Admin

Der Weg, der sich bewährt hat: Windows hält den COM-Port, WSL das Repo.

```bash
WPY=/mnt/c/Users/Mother/AppData/Local/Programs/Python/Python313/python.exe
# 1. Firmware bauen (Docker, siehe bedienung.md 5b), dann nach C:\lm-flash kopieren
# 2. Flashen:
cd /mnt/c/lm-flash && "$WPY" -m esptool --chip esp32s3 --port COM3 write-flash @flash_args
# 3. Konsole:
"$WPY" host/tools/lm_console.py --port COM3 --cmd stats --listen 4
```

`lm_console.py` öffnet den Port bewusst **ohne** DTR/RTS — sonst bootet jede
Abfrage das Board und nullt die Zähler (ADR-61, Befund 4).

Reihenfolge steht in [`hardware-aufbau.md`](hardware-aufbau.md):
Schritt 0 (Board identifizieren) → Block A (Mock-Betrieb, validiert die Software
ohne jedes Bauteil) → Block B (Mikrofon, Klatsch-Test) → Block C (5-V-Filter,
Spannung messen) → Block D (Radar, Handbewegungstest).

Dafür stehen seit ADR-57/58 zwei Werkzeuge bereit, die den Zyklus drastisch
verkürzen: **`rec` + `lm_replay`** (jeder echte Schlag wird eine Datei, die
der Host mit derselben Kette auswertet — Tuning ohne Reflash, `bedienung.md`
5a) und **`set <name> <wert>`** auf der Konsole (Tuning-Werte zur Laufzeit,
ohne Neubau).

**Am Gerät gemessen (28.07., ADR-61):** Heap nach Task-Start 262.972 B
frei (größter Block 196.608 B), Auswertung **13,2 ms** (geschätzt waren
2–3 ms — die Deadline von 44,8 ms hält trotzdem mit 3,4× Marge),
Sampler-Rate 39.923 Hz über 100 s, Ball +0,1 % / Schläger −0,45 %.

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

## Stand der IDF-Anbindung: baut gegen die echte API ✅

Die Anbindung (`firmware/main/*.c`) **kompiliert und linkt seit 26.07. nachts
vollständig gegen ESP-IDF v5.2** — beide Betriebsarten, per Docker ohne
Hardware (ADR-60, Anleitung in `bedienung.md` 5b), zusätzlich in der CI bei
jedem Push. Die Kategorie „nur syntaxgeprüft" ist damit Geschichte;
ungetestet bleibt das **Laufzeitverhalten** (das braucht das Board).

Dabei fiel VOR dem ersten Build noch ein Verdrahtungsfehler auf: die
dokumentierte Mock-Aktivierung `-DLM_MOCK_ADC=1` kam nie beim Compiler an —
`config.h` fiel still auf den Hardware-Pfad zurück (ADR-60, gefixt; der
Mock-Build verifiziert das Define jetzt in `compile_commands.json`).

Historie der API-Verifikation (zweiter Review, gegen die Espressif-Quellen):

**Bestätigt korrekt** (nicht „reparieren"): `type2`-Bitfeld (auf dem S3 gibt es
`type1` gar nicht), Philips- statt MSB-Slot für den INMP441, `int32_t` + `>>8`
für die 24-Bit-Extraktion, `SOC_ADC_DIGI_RESULT_BYTES`, Aufrufreihenfolge
`new_handle → config → start`, Partitionstabelle nachgerechnet, alle
Kconfig-Namen außer dem einen unten.

**Erledigt am 26.07. abends (ADR-55/56)** — vorher hier als offen gelistet:
`i2s_channel_read`-Timeout (ms, jetzt 1000), `adc_continuous_read`
(`ADC_MAX_DELAY`), `g_app.stats` (`_Atomic`), `debug_mode`/`mock_requested`
(`volatile`), `xTaskCreatePinnedToCore` (Rückgabewerte geprüft, Abbruch statt
Teilstart), Mock-Pacing (exakt 6,4 ms via Fehlerakkumulator). Dazu der
Trigger-Jitter-Fix: die Impact-Position nutzt jetzt die von `lm_trigger_feed`
gelieferte Position statt einer Pauschal-Latenz — bis zu 16 ms Jitter weniger
(ADR-55).

**Noch offen / zu beachten:**

| Punkt | Was tun |
|---|---|
| **IDF-Version ≥ 5.2** | `ADC_ATTEN_DB_12` existiert davor nicht (heißt `ADC_ATTEN_DB_11`). Auf v5.0–5.0.4 und v5.1–5.1.2 bricht der Build. |
| USB-Serial/JTAG ohne PC | Verwirft Ausgabe nach einmalig ~50 ms. JSON-Zeilen gehen im Betrieb ohne PC **still verloren** — Argument für MQTT/BLE. |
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
- `firmware/main/` — ADC/I2S/FreeRTOS-Glue. IDF-abhängig; kompiliert gegen
  die echte v5.2-API (Docker + CI), Laufzeit noch ungetestet.
- `host/replay/` — `lm_replay`: echte `rec`-Aufzeichnungen durch exakt die
  Firmware-Kette (ADR-57). Der schnellste Tuning-Zyklus.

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
   gerechnet. Der größte Anteil (bis 16 ms Blockraster) ist seit ADR-55
   herausgerechnet; übrig bleiben Sub-Block-Raster (±1 ms), Uhren-Drift
   zwischen Mikrofon- und ADC-Takt und die Restlatenz `TRIGGER_LATENCY_MS`
   (2 ms angenommen, TUNING). Das Schlägerfenster endet bei −3 ms, hat also
   wenig Rand. Symptom bei zu viel Restjitter: `club_frames` schwankt von
   Schlag zu Schlag — und weil das Culling genau diese Frames rechnet, sieht
   man es direkt an `fft_frames`.
3. **Das reale Chirp-Profil** — `club_curv` ist eine plausible Annahme, kein
   gemessenes Profil. `plot_spectrogram.py --profile` liefert genau diese Kurve
   aus echten Aufnahmen.
4. **`LM_PEAK_ABS_MIN_MAG`** ist gegen Float-Residuen dimensioniert, nicht gegen
   den realen ADC-Rauschteppich. Am Aufbau nachziehen.
5. ~~**Laufzeit auf dem S3** ist gerechnet~~ → **gemessen: 13,2 ms**
   (ADR-61). Optimierung liegt bereit, falls je nötig: Magnitude-Quadrate
   statt 513 `sqrtf()` pro Frame.
6. **`dump` (Spektrogramm-CSV)** fehlt noch — der Analyzer behält das
   Spektrogramm nicht über den Aufruf hinaus. Schritt 8.
7. **Spannung am Radar messen.** Der RC-Filter kostet Spannung: 10 Ω bei 40 mA
   sind 0,4 V, und das CDM324 will ≥ 4,75 V. Deshalb 4,7 Ω im Guide — aber
   nachmessen.

---

## Remote, pre-push-Hook & CI

Seit 26.07. nachts: **`github.com/xerxesxe/launch-monitor`** (privat).

**Die aktive Absicherung ist der pre-push-Hook** (`githooks/pre-push`,
~1–2 s): Host-Build mit echtem Ausgangs-Check, alle Tests, Syntax-Check
beider Betriebsarten — vor jedem Push, lokal, budgetfrei. Aktivierung pro
Klon einmalig:

```bash
git config core.hooksPath githooks
```

Die CI (`.github/workflows/ci.yml`: zusätzlich ASan/UBSan und der echte
IDF-Build beider Modi) ist eingerichtet, aber **inaktiv** — die Jobs starten
nicht, weil das GitHub-Konto für private Repos kein Actions-Kontingent frei
hat („Actions budget is preventing further use"). Sie kostet nichts, solange
sie nicht läuft, und springt an, sobald das Spending-Limit in den
GitHub-Billing-Settings freigegeben wird (oder das Repo public ist).
