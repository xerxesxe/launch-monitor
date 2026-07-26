# Projektstand & Übergabe

**Stand: 26.07.2026.** Dieses Dokument ist der Einstiegspunkt für eine neue
Session ohne Vorwissen. Es sagt: wo wir stehen, was als Nächstes zu tun ist,
und welche Entscheidungen schon gefallen sind.

Reihenfolge zum Einlesen:
1. **dieses Dokument** — Stand und offene Aufgaben
2. [`entscheidungen.md`](entscheidungen.md) — 50 ADRs mit Messungen, das „Warum"
3. [`hardware-aufbau.md`](hardware-aufbau.md) — Aufbau am Gerät
4. [`bedienung.md`](bedienung.md) — Flashen, Konsole, Ausgabeformat
5. [`uebergabe.md`](uebergabe.md) — die *ursprüngliche* Beschreibung, historisch

---

## Wo wir stehen

| Schritt | Status |
|---|---|
| 1. Repo-Gerüst + Host-CMake | ✅ |
| 2. Signalgenerator + TDD-Baseline | ✅ |
| 3. `shotdsp` implementieren | ✅ |
| 3b. Code-Review + Überarbeitung | ✅ 50 ADRs |
| 4. ESP-IDF: Tasks, `MOCK_ADC`, Serial-JSON | ✅ host-verifiziert, IDF-Anbindung ungetestet |
| 4b. Zweiter Review + Fixes | ✅ ein Blocker gefunden und behoben |
| **5. Hardware-Bring-up** | ⏭️ **als Nächstes** |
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

---

## ⚠️ Hardware-Lage: Zielchip hat sich zweimal geändert

**Ursprünglich geplant:** ESP32-S3 Mini (Wemos/LOLIN).
**Zwischenzeitlich vorhanden:** Seeed XIAO ESP32C6 — als untauglich verworfen.
**Jetzt bestellt:** **Waveshare ESP32-S3 Mini, 2 Stück, 19,99 €**, Lieferung
27.07.2026. Chip **ESP32-S3FH4R2** (4 MB Flash + 2 MB PSRAM), castellated,
keramische Antenne, BT5 LE, 240 MHz Dual-Core.

**Warum der C6 verworfen wurde** (Recherche belegt, siehe ADR-49/50):

| Problem | Wirkung |
|---|---|
| Keine Hardware-FPU (RV32IMAC) | 13–32 ms pro FFT statt ~0,4 ms → 0,3–0,7 s pro Schuss |
| Nur ein Anwendungskern | `xTaskCreatePinnedToCore` ignoriert `xCoreID` **stillschweigend** |
| GPIO5/6/7 nicht auf dem Header | Pinplan nicht umsetzbar |
| Errata ADC-1477 (v0.0/v0.1) | Untere **4 ADC-Bits fehlen**, „no workaround" |
| `esp-dsp` | Assembler nur für Xtensa und P4 → auf C6 kein Vorteil |

Auf dem S3 verschwinden alle fünf Punkte. Ein Raspi Zero 2 wurde ebenfalls
erwogen und verworfen: **kein ADC vorhanden** (harter Blocker), plus Linux-Boot
und Stromverbrauch. Bleibt als *späte* Option interessant wegen der
Kameraschnittstelle für Phase 3 — `shotdsp` und `lmcore` sind
plattformunabhängig und würden dort ohne Portierung laufen.

### Teile-Status

| Teil | Status |
|---|---|
| Waveshare ESP32-S3 Mini (2×) | 🛒 bestellt, kommt 27.07. |
| INMP441 (I2S-Mikrofon, rundes Modul) | ✅ vorhanden |
| **CDM324** Doppler-Radar | ❌ **fehlt noch**, 6–12 € |
| **MAX9814** Verstärkermodul | ❌ **fehlt noch**, 5–9 € |
| 100 nF / 10 Ω / 470 µF | vermutlich im Sortiment |
| Stiftleisten 2,54 mm | für das castellated Board nötig |
| Lötkolben, Steckbrett, Multimeter | vorhanden (frühere ESP32-Projekte) |

**Ohne Radar sind Block A und B des Aufbaus schon machbar** (Software im
Mock-Betrieb + Mikrofon-Trigger) — also zwei von vier Blöcken.

---

## 🔜 Nächste Aufgaben, in dieser Reihenfolge

### 1. C6-Änderungen zurücknehmen

Commit `e9e6f43` hat auf den C6 umgestellt. Betroffen:

- `firmware/main/config.h` — Pinplan (ADC GPIO2, I2S GPIO21/22/23) und
  `LM_CORE_DSP` von 1 auf 0
- `firmware/sdkconfig.defaults` — C6-Warnhinweis im Kopf

Zurück auf S3-Werte, **aber**: Der C6-Abschnitt in `hardware-aufbau.md` und die
ADRs 49/50 bleiben als dokumentierte Entscheidung stehen (warum der C6
verworfen wurde) — nur der Code geht zurück.

### 2. Waveshare-Pinbelegung recherchieren und einsetzen

Das ist ein **Waveshare**-Board, kein Wemos/LOLIN — die Belegung weicht ab. Zu
klären (Waveshare-Wiki):

- Welche Pins sind herausgeführt? Mindestens **einer aus GPIO1–10** ist Pflicht
  (das sind die ADC1-Kanäle; **ADC2 ist auf dem S3 im DMA-Modus laut Errata
  ADC-183 defekt**).
- Drei weitere freie GPIOs für I2S (WS, SCK, SD).
- Sind onboard Pins belegt (LED, Taster)?

Dann vier Zeilen in `config.h` und die Tabellen in `hardware-aufbau.md`
anpassen. Der Rest des Guides (Blockaufbau, MAX9814-Umbau, Messpunkte,
Geometrie) bleibt gültig.

### 3. Überflüssige FFTs eliminieren — lohnt doppelt

`sg_compute()` rechnet **alle** Frames im Puffer (22 bei 160 ms), der Analyzer
benutzt aber nur die ~8, die vollständig in den Messfenstern liegen.
**64 % der FFTs sind für die Tonne.**

Zwei Gewinne gleichzeitig:
- Rechenzeit ~2,7× (auf dem S3 unkritisch, aber sauber)
- **RAM: `mag` von 59 KiB auf ~16 KiB** — `LM_SG_MAX_FRAMES = 29` ist für den
  vollen Ringpuffer dimensioniert, gebraucht werden ~8

Dazu: `s_snapshot` ist mit `LM_RING_SAMPLES` (8192) dimensioniert, genutzt
werden `pre+post` = 6400 → **7 KiB geschenkt**.

Statischer RAM danach ~96 KiB statt ~146 KiB, bei ~380 KiB frei und
118–177 KiB für WLAN+MQTT+BLE. Das ist der Unterschied zwischen „knapp" und
„komfortabel".

### 4. Dann erst: Bring-up am Gerät

Reihenfolge steht in [`hardware-aufbau.md`](hardware-aufbau.md). Kurz:
Block A (Mock-Betrieb, validiert die Software ohne jedes Bauteil) → Block B
(Mikrofon, Klatsch-Test) → Block C (5-V-Filter, Spannung messen) → Block D
(Radar, Handbewegungstest).

**Beim ersten Boot Laufzeit messen.** Der Boot-Banner in `app_main.c` gibt
`free`, `min_free` und `largest_internal` aus — damit wird die RAM-Rechnung
verifiziert statt geschätzt. Und `esp_timer` um `shot_analyze()` liefert die
echte Auswertungsdauer.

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

---

## Die wichtigsten inhaltlichen Entscheidungen

Details mit Messungen in [`entscheidungen.md`](entscheidungen.md). Das
Wesentliche:

**Die Spec war an mehreren Stellen physikalisch falsch.** Sie forderte für den
Schläger „höchsten Peak … Median der letzten 3 Spektren" — zwei widersprüchliche
Schätzer, und beide unterschätzen, weil der Schlägerkopf bis zum Impact
*beschleunigt*. Umgekehrt *verzögert* der Ball im Messfenster. Gesucht sind
aber die Werte **am Impact**. Deshalb: Regression über die Frames,
extrapoliert auf t=0 (Schläger quadratisch, Ball linear).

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
   gerechnet. Das Mikrofon liefert ihn mit Latenz und Jitter (`TRIGGER_LATENCY_MS`
   = 4 ms angenommen). Das Schlägerfenster endet bei −3 ms, hat also wenig Rand.
   Symptom bei zu viel Jitter: `club_frames` schwankt stark von Schlag zu Schlag.
3. **Das reale Chirp-Profil** — `club_curv` ist eine plausible Annahme, kein
   gemessenes Profil. `plot_spectrogram.py --profile` liefert genau diese Kurve
   aus echten Aufnahmen.
4. **`LM_PEAK_ABS_MIN_MAG`** ist gegen Float-Residuen dimensioniert, nicht gegen
   den realen ADC-Rauschteppich. Am Aufbau nachziehen.
5. **Laufzeit auf dem S3** ist gerechnet (~2–3 ms nach dem Frame-Culling), nicht
   gemessen.
6. **`dump` (Spektrogramm-CSV)** fehlt noch — der Analyzer behält das
   Spektrogramm nicht über den Aufruf hinaus. Schritt 8.

---

## Kein Git-Remote

Das Repo ist **rein lokal** (`git remote -v` ist leer), Branch `master`,
7 Commits. Falls ein GitHub-Remote gewünscht ist: `xerxesxe/launch-monitor`
wäre konsistent zu den anderen Projekten.
