# Hardware-Aufbau: Waveshare ESP32-S3-Zero

Für den **Waveshare ESP32-S3-Zero** (ESP32-S3FH4R2, 23,5 × 18 mm, USB-C,
keramische Antenne, castellated). Die Pinbelegung unten ist aus dem
[offiziellen Schaltplan](https://files.waveshare.com/wiki/ESP32-S3-Zero/ESP32-S3-Zero-Sch.pdf)
übernommen, nicht aus einem Pinout-Bild abgelesen — die Begründung dafür steht
in [`entscheidungen.md`](entscheidungen.md) unter ADR-51, sie ist nicht
akademisch: Espressifs eigene Arduino-Variante listet Pins, die es auf diesem
Board nicht gibt.

---

## SCHRITT 0 — Board identifizieren. Vor allem anderen.

Waveshare verkauft **zwei** Boards unter der Beschreibung „ESP32-S3 Mini
Development Board, ESP32-S3FH4R2". Sie haben unterschiedliche Pinbelegung und
unterschiedliche Anschlüsse:

| | **ESP32-S3-Zero** | ESP32-S3-Tiny |
|---|---|---|
| Größe | 23,5 × 18 mm | 18,5 × 11,5 mm |
| USB-C onboard | **ja** | **nein** (Adapterboard nötig) |
| Hauptleiste | 18 Pins, 2 × 9, 15,24 mm Abstand | nur Pads |
| Dieser Guide gilt | ✅ | ❌ |

**Prüfe zuerst: Ist ein USB-C-Anschluss auf der Platine?** Wenn ja, hast du den
Zero und alles unten passt. Wenn nein, sag es mir — dann brauchst du entweder
das Adapterboard oder wir legen den Pinplan neu.

Zweitens: Es gibt den Zero **ohne** Stiftleisten und als „Zero-**M**" **mit**.
Ohne Leisten musst du 2 × 9 Pins auflöten, bevor du auf ein Steckbrett kannst.
Der Reihenabstand ist 15,24 mm = 6 Rastermaße, das Board überbrückt die
Mittelrinne des Steckbretts also korrekt.

Eine Chip-Revision musst du **nicht** prüfen. Das war beim zwischenzeitlich
erwogenen ESP32-C6 nötig (Errata ADC-1477 zerstörte dort die unteren vier
ADC-Bits ohne Workaround) — auf dem S3 gibt es kein Gegenstück, das uns trifft.

---

## Teileliste

| Teil | Zweck | Anmerkung |
|---|---|---|
| Waveshare ESP32-S3-Zero | Rechner | 4 MB Flash, 512 KB SRAM, 2 MB PSRAM (ungenutzt) |
| CDM324 | Doppler-Radar 24,125 GHz | **4,75–5,25 V**, ~30–40 mA · Pinbelegung `VCC · IF · GND` (Signal in der MITTE!) |
| MAX9814-Modul | Verstärker für das Radar-IF | Mikrofonkapsel muss **ab** |
| INMP441 (I2S-MEMS) | Impact-Trigger („hört" den Schlag) | 3,3 V |
| 100 nF Kondensator | koppelt Radar-IF in den MAX9814 | Keramik, ungepolt |
| 1 Ω *(optional)* | Filter für die 5-V-Schiene | ¼ W — **ab 10 Ω schädlich**, siehe unten |
| 220–470 µF Elko | Puffer der 5-V-Schiene | ≥ 10 V, **Polarität!** |
| 1 kΩ *(optional)* | Serienschutz vor dem ADC-Pin | siehe Block D |
| Stiftleisten 2,54 mm | 2 × 9, falls nicht bestückt | |
| Steckbrett + Jumper | erster Aufbau | |
| USB-C-Kabel | Strom + Flashen + Konsole | Datenkabel, kein Ladekabel! |

---

## Pinplan

Die Hauptleiste `P15`, von oben (USB-Buchse) nach unten gesehen:

```
        ┌─────────────────┐
   5V ──┤1              1├── TX  (GPIO43)
  GND ──┤2              2├── RX  (GPIO44)
  3V3 ──┤3   [USB-C]    3├── GPIO13   ← I2S SD
GPIO1 ──┤4              4├── GPIO12   ← I2S SCK      ADC hier ─┐
GPIO2 ──┤5   ESP32-S3   5├── GPIO11   ← I2S WS                 │
GPIO3 ──┤6              6├── GPIO10                            │
GPIO4 ──┤7              7├── GPIO9                             │
GPIO5 ──┤8              8├── GPIO8                             │
GPIO6 ──┤9              9├── GPIO7                             │
        └─────────────────┘
   └── GPIO1 = ADC1_CH0, direkt neben 3V3 und GND ──────────────┘
```

| Signal | GPIO | Position | Warum dieser Pin |
|---|---|---|---|
| MAX9814 OUT → ADC | **GPIO1** | links 4 | `ADC1_CH0`. Nachbarn führen Gleichspannung (3V3/GND), nicht Flanken — kürzester Rückweg für das Analogsignal |
| I2S WS (LRCLK) | **GPIO11** | rechts 5 | `ADC2_CH0` — für uns wertlos (Errata ADC-183), kostet also keinen nutzbaren ADC-Kanal |
| I2S SCK (BCLK) | **GPIO12** | rechts 4 | dito; SCK ist mit ~1 MHz das schnellste Signal und liegt damit maximal weit vom ADC-Pin |
| I2S SD (DOUT) | **GPIO13** | rechts 3 | dito |
| I2S L/R | — | GND | wählt den linken Kanal |
| CDM324 V+ | **5V** | links 1 | ⚠️ siehe Stromversorgung |
| MAX9814 VDD | **3V3** | links 3 | **nicht 5 V** — siehe Block D |
| INMP441 VDD | **3V3** | links 3 | |
| alle GND | **GND** | links 2 | gemeinsame Masse, zwingend |

**Frei bleiben** GPIO2–GPIO10 (neun weitere ADC1-Kanäle, u. a. für einen
zweiten Radarkanal in einer I/Q-Erweiterung) sowie TX/RX = GPIO43/44 — das ist
UART0 und damit die Notfall-Konsole, falls USB-Serial/JTAG Probleme macht.

### Finger weg von diesen Pins

| Pin | Warum |
|---|---|
| GPIO19, GPIO20 | USB D−/D+ — **deine Konsole** |
| GPIO21 | WS2812-RGB-LED onboard |
| GPIO0 | BOOT-Taster (nur Taster, kein Pad) |
| GPIO26–32 | interner QSPI-Flash |
| GPIO33–37 | laut Waveshare nicht herausgeführt — **auch wenn Espressifs Arduino-Variante sie als D12–D16 listet** (ADR-51) |
| GPIO14–18 | nur Lötpads an der Unterkante, keine Bohrungen |
| GPIO38–42, GPIO45 | nur Lötpads auf der Rückseite |
| GPIO46 | Strapping-Pin |

---

## Stromversorgung — zwei Stolpersteine

**1. `5V` ist direkt VBUS, ohne Schottky-Diode.** Das ist die gute Nachricht:
Am Radar liegen echte ~5,0 V (minus Kabelverlust), nicht die 4,4–4,7 V, die ein
diodenbestücktes Board liefert. Die Kehrseite: **Wenn du extern über den
5V-Pin einspeist, während USB steckt, treibt Strom in den USB-Host zurück.**
Nie beides gleichzeitig. Für Phase 1 gilt: Betrieb am USB-Kabel (PC oder
Powerbank) — du brauchst die Konsole ohnehin.

Waveshare gibt für externe Einspeisung 3,7–6 V an und **mindestens 500 mA**.

**2. Der Serienwiderstand kostet Spannung — meist zu viel.** Ein RC-Filter hielte
Schaltrauschen der USB-Versorgung aus dem Analogpfad. Aber das Datenblatt
(InnoSenT IPM-165) nennt **4,75 / 5,00 / 5,25 V** als min/typ/max, und der
Spielraum nach unten ist winzig:

| Widerstand | Abfall bei 40 mA | Urteil |
|---|---|---|
| 1 Ω | 0,04 V | ideal |
| 2,2 Ω | 0,09 V | gut |
| 4,7 Ω | 0,19 V | grenzwertig — bei schwachem VBUS zu wenig |
| ab 10 Ω | ≥ 0,4 V | ❌ Radar fällt unter seine Mindestspannung |

Realer USB-VBUS liegt oft nur bei 4,85–5,05 V. **Hast du keinen Widerstand
≤ 2,2 Ω: lass ihn ganz weg** und nimm nur den Elko (so aufgebaut, ADR-63). Ein
unterversorgtes Radar ist ein sicherer Fehler, fehlende Filterung nur ein
möglicher — und der Elko arbeitet ohnehin gegen die Zehntel Ohm der Zuleitungen.

⚠️ **Die Händler-Produktbeschreibung nannte „Betriebsspannung typ 5,5 V". Das
ist falsch und läge über dem Maximum des Originals.** Bei Klon-Modulen immer
das Datenblatt des OEM ziehen.

---

## Der MAX9814-Umbau — der fummeligste Teil

Das MAX9814-Modul ist als Mikrofonvorverstärker gebaut. Wir wollen es als
Verstärker für das **Radar-IF-Signal** benutzen. Dafür muss die Mikrofonkapsel
weg und das Radarsignal an ihre Stelle.

**Vorher fotografieren.** Ernsthaft — die Anschlüsse der Kapsel sind winzig, und
ein Foto vor dem Ablöten spart später Rätselraten.

1. **Kapsel entfernen.** Die Elektretkapsel ist meist mit zwei Lötstellen auf
   dem Modul. Mit Lötkolben und etwas Entlötlitze abnehmen. Nicht abreißen —
   die Pads brauchst du.
2. **Welches Pad ist der Signaleingang?** Das Pad, das über einen Kondensator
   an den MAX9814-Pin 1 (MICIN) geht. Das andere ist Masse (mit dem Multimeter
   gegen GND durchpiepen: das Masse-Pad hat 0 Ω zu GND).
3. **100 nF einlöten:** Radar-IF-Ausgang → 100 nF → Signal-Pad. Der Kondensator
   entkoppelt den Gleichanteil; das Radar-IF ist ein kleines Wechselsignal.
4. **Gain wählen.** Der MAX9814 kann 40/50/60 dB. Das Modul hat dafür meist ein
   Pad oder einen Jumper (GAIN-Pin: offen = 60 dB, GND = 50 dB, VDD = 40 dB —
   im Datenblatt deines Moduls prüfen).

   **40 dB (GAIN an VDD) — belegt, nicht bloß vorsichtig.** Das IPM-165-Datenblatt
   nennt für den IF-Ausgang **116 mV Rauschpegel** und Nutzsignale von
   **563–1819 mVpp**. Das Signal ist also drei Größenordnungen stärker als ein
   Mikrofonsignal, für das der MAX9814 gebaut ist. Mit 60 dB (×1000) wäre alles
   hoffnungslos gesättigt.

   Dazu die Aussteuerungsgrenze: Der MAX9814 liefert bis ~2 Vpp auf 1,25 V
   Arbeitspunkt, also Spitzen bei 2,25 V. Der S3-ADC ist bei 12 dB Dämpfung bis
   ~3,1 V nutzbar, komprimiert aber schon ab ~2,5 V — und Kompression erzeugt
   Harmonische, die die Firmware als `harmonic` verwirft. Zu wenig Gain ist
   leicht zu erkennen (`no_ball_peak`) und leicht zu erhöhen. **Zu viel Gain
   sieht wie ein funktionierender Aufbau aus, der falsch misst.**

---

## Verdrahtung Schritt für Schritt

Aufbau in dieser Reihenfolge — nach jedem Block ein Test, statt am Ende alles
gleichzeitig zu debuggen. **Block A und B brauchen kein Radar**, du kannst also
sofort anfangen.

### Block A — nur das Board

```
ESP32-S3-Zero  ──USB-C──  PC
```

Test: Board anstecken, `idf.py -p /dev/ttyACM0 monitor` (oder `flash monitor`).
Die Firmware im Mock-Betrieb flashen (siehe [`bedienung.md`](bedienung.md)) und
prüfen, dass JSON auf der Konsole erscheint. **Damit ist die gesamte Software
validiert, bevor ein einziges Bauteil dranhängt.**

Kommt gar nichts: BOOT (der Taster näher am Rand, GPIO0) halten, USB
anstecken, loslassen — dann flashen. Waveshare weist ausdrücklich darauf hin,
dass dieses Board keine automatische Download-Schaltung hat.

Beim ersten Boot gibt der Banner `free`, `min_free` und `largest_internal` aus.
**Notier die Zahlen** — damit wird die RAM-Rechnung aus ADR-54 (81,3 KiB
statisch für die Messpuffer) am echten Gerät verifiziert statt geschätzt.

### Block B — Mikrofon (Trigger)

```
INMP441          ESP32-S3-Zero
  VDD ──────────── 3V3      (links 3)
  GND ──────────── GND      (links 2)
  SD  ──────────── GPIO13   (rechts 3)
  WS  ──────────── GPIO11   (rechts 5)
  SCK ──────────── GPIO12   (rechts 4)
  L/R ──────────── GND      (linker Kanal)
```

Test: Firmware ohne Mock flashen, `debug on`, in die Hände klatschen. Es muss
ein Ereignis kommen — mangels Radar ein `reject` mit `no_ball_peak`, und **das
ist der Erfolg**: der Trigger funktioniert. `stats` zeigt `triggers` hochzählen.

Klappt es nicht: L/R-Pin prüfen (an GND?), dann WS/SCK vertauscht? Ein häufiger
Fehler ist auch ein Ladekabel ohne Datenleitungen.

### Block C — 5-V-Schiene mit RC-Filter

```
5V ──[ 4,7 Ω ]──┬── zu CDM324 V+
                │
             470 µF          ⚠️ Polarität: Minus an GND
                │
GND ────────────┴── GND
```

Test mit Multimeter: Über dem Elko müssen **≥ 4,75 V** stehen (ohne Radar
praktisch die volle VBUS-Spannung, mit Radar 0,2 V weniger). Deutlich weniger →
Widerstand zu groß oder kalte Lötstelle. Kein Wert → Elko falsch herum.

### Block D — Radar + Verstärker

```
CDM324                  MAX9814 (umgebaut)        ESP32-S3-Zero
  V+  ── 5V (gefiltert)   VDD ── 3V3
  GND ── GND              GND ── GND
  IF  ──[100 nF]────────► Signal-Pad
                          OUT ──[1 kΩ opt.]──────── GPIO1  (links 4)
                          GAIN ── (40 dB zum Start)
```

**Warum MAX9814 an 3V3 und nicht an 5 V:** Der Verstärkerausgang kann dann
prinzipiell nie über 3,3 V steigen, und der ADC-Pin ist inhärent geschützt. An
5 V wäre eine Fehlfunktion des Moduls gleichbedeutend mit 5 V auf einem
3,3-V-GPIO — Chip tot. Der Arbeitspunkt des MAX9814 (1,25 V) wird intern
erzeugt und ändert sich nicht, die nutzbare Aussteuerung bleibt praktisch
gleich. Der optionale 1-kΩ-Serienwiderstand ist zusätzliche Härtung; für 40 kHz
Abtastrate ist er unkritisch.

Test 1: Multimeter an MAX9814 OUT gegen GND → **~1,25 V DC** (der
Arbeitspunkt). Liegt dort 0 V oder die Versorgungsspannung, ist der Verstärker
nicht in Ordnung.

Test 2: Firmware flashen, `debug on`, **die Hand langsam vor dem Radar
bewegen**. Im JSON müssen Werte auftauchen. Das ist der erste echte
Funktionsnachweis der Kette Radar → Verstärker → ADC → FFT.

Test 3: Einen Golfball von Hand pendeln lassen oder werfen. Der gemeldete
`ball_speed_ms` muss grob zur Handbewegung passen (ein geworfener Ball liegt bei
5–15 m/s).

---

## Aufbau-Geometrie

Das Radar muss den Ball **entlang seiner Flugrichtung** sehen — der
Doppler-Effekt misst nur die Geschwindigkeitskomponente zum Sensor hin bzw. von
ihm weg.

```
   Abschlag                    Flugrichtung ──────►
      ●  Ball
      │
      │  ~1,5–2 m
      │
   [Radar]  ← flach hinter dem Ball, in Flugrichtung ausgerichtet
```

- **Abstand ~1,5–2 m hinter dem Ball.** Die Firmware nimmt 2 m als
  Referenzabstand für den Amplitudenabfall an.
- **Möglichst flach**, nicht von oben. Je größer der Winkel zwischen Flugbahn
  und Radarachse, desto stärker unterschätzt die Messung (Cosinus-Fehler). Bei
  30° fehlen schon 13 %. Die Korrektur dafür kommt erst in Phase 3 von der
  Kamera.
- **Mikrofon nahe an den Ball**, damit der Impact-Knack laut gegen die Umgebung
  ankommt.
- **Nichts Metallisches oder Bewegtes im Blickfeld** hinter dem Ball.
  Ventilatoren sind besonders unangenehm — die Firmware verwirft das als
  `phantom_same_bin`, aber besser gar nicht erst.

---

## Wenn etwas nicht geht

Erst `debug on`, dann die Diagnosefelder lesen — die sagen meist direkt, was
fehlt. Die Interpretation steht in [`bedienung.md`](bedienung.md).

| Symptom | Wahrscheinliche Ursache |
|---|---|
| Nichts auf der Konsole | Ladekabel ohne Daten; oder BOOT halten beim Anstecken |
| `triggers` bleibt 0 | Mikrofon-Verdrahtung, L/R nicht an GND |
| Phantom-Schuss direkt nach dem Einschalten | Sollte gefixt sein (ADR-44) — falls doch: melden |
| Immer `no_ball_peak` | Gain zu niedrig, Radar falsch ausgerichtet, oder zu weit weg |
| Immer `harmonic` | **Gain zu hoch** → eine Stufe runter |
| Immer `phantom_same_bin` | Dauerstörer im Blickfeld (Lüfter, Netzteil) |
| Werte springen stark | Störungen auf der 5-V-Schiene → RC-Filter prüfen |
| `snapshot_missed` zählt hoch | Auswertung zu langsam — auf dem S3 unerwartet, bitte melden |
| Spannung am Radar < 4,75 V | RC-Widerstand zu groß (Block C) |

---

## Historisch: warum nicht der ESP32-C6

Dieser Guide war zwischenzeitlich auf einen **Seeed XIAO ESP32C6**
geschrieben, weil nur der verfügbar war. Verworfen wurde er wegen fünf
Punkten, die alle auf dem S3 verschwinden: keine Hardware-FPU (13–32 ms pro
FFT statt ~0,4 ms), nur ein Anwendungskern (Core-Pinning wirkungslos),
GPIO5/6/7 nicht auf dem Header, Errata ADC-1477 (untere vier ADC-Bits fehlen
auf Rev. v0.0/v0.1, ohne Workaround) und `esp-dsp` ohne
Assembler-Optimierung für RISC-V. Details mit Belegen in
[`entscheidungen.md`](entscheidungen.md), ADR-49 und ADR-50.

Ein Raspberry Pi Zero 2 wurde ebenfalls erwogen und an einem harten Blocker
verworfen: **kein ADC vorhanden.** Für Phase 3 (Kamera) bleibt er interessant —
`shotdsp` und `lmcore` würden dort ohne Portierung laufen.

---

## Nächste Schritte in der richtigen Reihenfolge

1. **Board identifizieren** (Schritt 0 — USB-C vorhanden?), Stiftleisten löten
   falls nötig.
2. **Block A**: Firmware im Mock-Betrieb flashen. Beweist die Software ohne
   Hardware. RAM-Zahlen aus dem Boot-Banner notieren.
3. **Block B**: Mikrofon dran, Klatsch-Test.
4. **Block C**: 5-V-Filter, Spannung messen (≥ 4,75 V am Radar).
5. **MAX9814 umbauen**, Arbeitspunkt 1,25 V messen.
6. **Block D**: Radar dran, Handbewegungs-Test.
7. Dann: Laufzeit von `shot_analyze()` aus dem Debug-Log lesen und mit der
   Rechnung (~1 ms nach dem Frame-Culling) vergleichen.

Nicht auslassen: Die IDF-Version muss **≥ 5.2** sein — `ADC_ATTEN_DB_12`
existiert davor nicht und heißt dort `ADC_ATTEN_DB_11`.

---

## Block E — Verstärker mit fester Verstärkung (MCP602)

Ersetzt den MAX9814. Grund siehe ADR-65/ADR-68: Dessen AGC regelt die
Verstärkung fortlaufend nach, damit verschiebt sich der Arbeitspunkt zwischen
zwei Messungen und das Grundrauschen wird mitmoduliert. Ohne feste Verstärkung
ist keine Ruhereferenz vergleichbar — und ohne vergleichbare Referenz ist kein
Ziel nachweisbar.

### Stückliste

| Menge | Teil | Reichelt |
|---|---|---|
| 1 | MCP602 (Dual-OpAmp, DIP-8) | `MCP 602-I/P` |
| 1 | IC-Sockel 8-polig | `GS 8` |
| 2 | 1 kΩ | Sortiment |
| 3 | 100 kΩ | Sortiment |
| 2 | 1,5 µF Folie | `MKS2-63 1,5µ` |
| 2 | 100 pF NP0 | Keramik-Set |
| 2 | 100 nF | Keramik-Set |
| 1 | 10 µF Elko | vorhanden |

### Pinbelegung MCP602 (Standard-Dual-OpAmp)

```
        ┌──∪──┐
OUT A ─┤1   8├─ VDD  (3,3 V)
IN− A ─┤2   7├─ OUT B
IN+ A ─┤3   6├─ IN− B
VSS   ─┤4   5├─ IN+ B
        └─────┘
```

### Schaltung

```
Versorgung:
  3,3 V ──┬── Pin 8      100 nF direkt zwischen Pin 8 und Pin 4,
          │              kurze Beine, unmittelbar am IC
  GND ────┴── Pin 4

Referenz VREF = 1,65 V:
  3,3 V ──[100 kΩ]──┬──[100 kΩ]── GND
                    │
                  VREF ──┬── 10 µF ── GND   (Plus an VREF)
                         └── 100 nF ── GND

Stufe A (Verstärkung 100):
                 ┌──[100 kΩ]──┬──[100 pF]──┐
                 │            │            │
  Radar IF ─[1,5 µF]──[1 kΩ]──┴─ Pin 2     │
                                            │
              VREF ── Pin 3                 │
                                  Pin 1 ────┘──→ Stufe B

Stufe B (identisch):
                 ┌──[100 kΩ]──┬──[100 pF]──┐
                 │            │            │
  Pin 1 ───[1,5 µF]──[1 kΩ]───┴─ Pin 6     │
                                            │
              VREF ── Pin 5                 │
                                  Pin 7 ────┴──[1 kΩ]── GPIO1
```

### Was die Werte bewirken

| Bauteil | Wirkung |
|---|---|
| 100 kΩ / 1 kΩ | 100-fach je Stufe, zusammen **80 dB** |
| 1,5 µF / 1 kΩ | Hochpass **106 Hz** — schneidet den Clutter weg, an dem ADR-68 scheiterte |
| 100 pF / 100 kΩ | Tiefpass **16 kHz** — verhindert Aliasing unterhalb Nyquist (20 kHz) |
| 1 kΩ am Ausgang | Serienschutz vor dem ADC-Pin |
| VDD = 3,3 V | Ausgang kann prinzipiell nie über 3,3 V steigen |

Bei Übersteuerung: 100 kΩ der **zweiten** Stufe gegen 10 kΩ tauschen (dann
60 dB gesamt). Erst hochdrehen, wenn 60 dB zu wenig sind.

### Aufbaureihenfolge — nach jedem Schritt messen

Nicht alles auf einmal stecken. Gestern hat ein einzelner falsch gesteckter
Draht ein Modul zerstört; ein unerklärter Messwert ist ein **Abbruchgrund**,
keine Fußnote (ADR-66).

1. **Nur IC + Versorgung + Abblockung + Referenzteiler.**
   Messen: VREF gegen GND → **1,60–1,70 V**. Abweichung → Teiler prüfen.
   Messen: Pin 8 gegen Pin 4 → **3,3 V**.

2. **Stufe A ergänzen**, Eingang noch offen lassen.
   Messen: Pin 1 gegen GND → **~1,65 V** (Ruhepegel).
   0 V oder 3,3 V → IC verkehrt herum, Pin 3 nicht an VREF, oder IC defekt.

3. **Stufe B ergänzen.**
   Messen: Pin 7 gegen GND → **~1,65 V**.

4. **GPIO1 anschließen**, Radar noch getrennt.
   `rec` → Mittelwert ~2050 (1,65 V), Std klein. Das ist die Ruhereferenz.

5. **Radar anschließen.** IF an den Koppelkondensator, GND **kurz und direkt**
   neben der Signalleitung (ADR-66: die Schleifenfläche ist die Antenne).
   `rec` → Std sollte steigen, Arbeitspunkt bleiben.

### Layoutregeln (aus ADR-65/66 teuer bezahlt)

- **Sternmasse**: Radar-GND, IC-GND und ESP32-GND als drei eigene Drähte zum
  selben Punkt. Keine Kette über die Schiene.
- **IF-Strecke kurz und isoliert.** Ein blanker, frei stehender Draht am
  Eingang ist eine Antenne — das war die Ursache der Selbstschwingung.
- **Ausgangsleitung nicht parallel zur Eingangsleitung führen.** Kreuzen im
  rechten Winkel, nie auf einer Strecke begleiten.
- **100 nF unmittelbar am IC**, nicht am Ende der Versorgungsschiene.
