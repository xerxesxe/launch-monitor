# Hardware-Aufbau: XIAO ESP32C6

Für den **Seeed Studio XIAO ESP32C6** (21 × 17,8 mm, USB-C, keramische Antenne
+ U.FL-Buchse). Das ist Seeeds einziges C6-Board; „C6 Mini" ist ein
Händler-Titel dafür.

> ⚠️ **Achtung, es gibt Verwechslungskandidaten** mit *anderer* Pinbelegung:
> „ESP32-C6 SuperMini" (China-Generic), DFRobot „Beetle ESP32-C6" und
> Espressifs Modul „ESP32-C6-MINI-1" (kein Board). Wenn auf deiner Platine
> nicht **XIAO** steht, gilt der Pinplan unten **nicht** — dann bitte erst
> abgleichen.

---

## SCHRITT 0 — Chip-Revision prüfen. Vor allem anderen.

Der ESP32-C6 hat ein Errata, das das Projekt kippen kann:

| Errata | Wirkung | Betroffen | Workaround |
|---|---|---|---|
| **ADC-1477** | „The lower four bits of the SAR ADC data bits are missing" → effektiv **8 statt 12 Bit** | Revision **v0.0, v0.1** | **Keiner.** |
| ADC-305 | Datenduplikate bei ADC-über-GDMA | v0.0, v0.1 | APB-Divider = 1 (IDF-Default) |

Ab **v0.2** sind beide behoben. Also zuerst:

```bash
esptool.py --port /dev/ttyACM0 chip_id
```

Oder das Board anstecken, `idf.py -p /dev/ttyACM0 monitor`, und im Boot-Log die
Zeile `chip revision: v0.x` lesen.

**Ergebnis eintragen, bevor du weiterbaust:**

- **v0.2 oder höher** → alles gut, weiter mit Schritt 1.
- **v0.0 / v0.1** → du hast effektiv 8 Bit ADC. Das ist **nicht automatisch das
  Ende**: Wir messen eine *Frequenz*, nicht eine Amplitude, und die
  Sub-Bin-Interpolation arbeitet auf dem logarithmierten Spektrum. Aber der
  Rauschabstand sinkt um ~24 dB, und das SNR-Gate liegt bei 14 dB. Sag mir das
  Ergebnis — dann rechne ich durch, ob es reicht, oder ob ein anderes Board
  sinnvoller ist. Nicht ohne diese Rechnung weiterbauen.

---

## Teileliste

| Teil | Zweck | Anmerkung |
|---|---|---|
| XIAO ESP32C6 | Rechner | 4 MB Flash, 512 KB SRAM, **kein PSRAM** |
| CDM324 | Doppler-Radar 24,125 GHz | braucht **5 V**, ~30–40 mA |
| MAX9814-Modul | Verstärker für das Radar-IF | Mikrofonkapsel muss **ab** |
| INMP441 (o. ä. I2S-MEMS) | Impact-Trigger („hört" den Schlag) | 3,3 V |
| 100 nF Kondensator | koppelt Radar-IF in den MAX9814 | Keramik, ungepolt |
| 10 Ω Widerstand | RC-Filter für die 5-V-Schiene | ¼ W reicht |
| 470 µF Elko | RC-Filter, Puffer | ≥ 10 V, **Polarität!** |
| Steckbrett + Jumper | erster Aufbau | |
| USB-C-Kabel | Strom + Flashen + Konsole | Datenkabel, kein Ladekabel! |

---

## Pinplan (NEU — anders als in der ursprünglichen Planung)

Die alte Planung sah GPIO1/5/6/7 vor. **Auf dem XIAO ESP32C6 geht das nicht:**
GPIO5/6/7 sind dort gar nicht auf den Header geführt (nur auf Test-Pads unten)
und sind zugleich Strapping-/JTAG-Pins. Neuer Plan:

| Signal | Board-Label | GPIO | Warum dieser Pin |
|---|---|---|---|
| MAX9814 OUT → ADC | **D2 / A2** | GPIO2 | ADC1_CH2. Sauber, keine Zweitfunktion, die stört |
| I2S WS (LRCLK) | **D3** | GPIO21 | frei |
| I2S SCK (BCLK) | **D4 / SDA** | GPIO22 | frei |
| I2S SD (DOUT) | **D5 / SCL** | GPIO23 | frei |
| I2S L/R | — | GND | wählt den linken Kanal |
| CDM324 V+ | **5V** | — | ⚠️ siehe Stromversorgung |
| INMP441 VDD | **3V3** | — | |
| alle GND | **GND** | — | gemeinsame Masse, siehe Hinweis unten |

**Frei bleiben** D6/GPIO16 und D7/GPIO17 (das ist UART0 — nützlich als
Notfall-Konsole) sowie D8/D9/D10 (SPI, falls später ein Display dazukommt).

### Finger weg von diesen Pins

| Pin | Warum |
|---|---|
| GPIO15 | Onboard-LED **und** Strapping-Pin |
| GPIO9 | BOOT-Taster, Strapping-Pin |
| GPIO12, GPIO13 | USB D−/D+ (deine Konsole!) |
| GPIO14 | Antennenumschalter (Keramik ↔ U.FL) |
| GPIO3 | Power-Enable des Antennenschalters — deshalb ist ADC1_CH3 weg |
| GPIO4, GPIO5, GPIO8 | Strapping-Pins (Seeeds Schaltplan warnt selbst davor) |
| GPIO0 | ADC1_CH0, aber für Seeeds Batteriemessung vorgesehen |
| GPIO10/11, 24–30 | Existieren im QFN32-Package **nicht** |

---

## Stromversorgung — der wichtigste Stolperstein

**Der 5V-Pin liefert nur Spannung, wenn USB angesteckt ist.** Seeeds Wiki ist
eindeutig: *„When using battery power, no voltage will be present on the 5V
pin."* Das Radar braucht aber 5 V.

Konsequenz für Phase 1: **Betrieb am USB-Kabel** (Powerbank oder PC). Das ist
für den Bring-up ohnehin richtig, weil du die Konsole brauchst. Für späteren
Akkubetrieb brauchst du einen Boost-Wandler von 3,7 V auf 5 V — das ist ein
eigener Schritt, nicht Teil dieses Aufbaus.

Zwei Details, die man leicht übersieht:

1. Am 5V-Pin liegen wegen der Schottky-Diode (LMBR4010BST5G) nur
   **~4,4–4,7 V**, nicht 5,0 V. Prüfe im CDM324-Datenblatt, ob das noch im
   Spezifikationsbereich liegt. Falls nicht: Radar direkt an eine 5-V-Quelle,
   **Masse aber mit dem Board verbinden**.
2. Das Board hat einen **Buck-Wandler** (SGM6029), keinen LDO. Am 3V3-Pin sind
   damit mehrere hundert mA verfügbar — Seeed nennt keinen garantierten Wert,
   plane konservativ mit **300–400 mA**. Für das INMP441 (~1,5 mA) völlig
   unkritisch.

---

## Der MAX9814-Umbau — der fummeligste Teil

Das MAX9814-Modul ist als Mikrofonvorverstärker gebaut. Wir wollen es als
Verstärker für das **Radar-IF-Signal** benutzen. Dafür muss die
Mikrofonkapsel weg und das Radarsignal an ihre Stelle.

**Vorher fotografieren.** Ernsthaft — die Anschlüsse der Kapsel sind winzig,
und ein Foto vor dem Ablöten spart später Rätselraten.

1. **Kapsel entfernen.** Die Elektretkapsel ist meist mit zwei Lötstellen auf
   dem Modul. Mit Lötkolben und etwas Entlötlitze abnehmen. Nicht abreißen —
   die Pads brauchst du.
2. **Welches Pad ist der Signaleingang?** Das Pad, das über einen Kondensator
   an den MAX9814-Pin 1 (MICIN) geht. Das andere ist Masse (mit dem
   Multimeter gegen GND durchpiepen: das Masse-Pad hat 0 Ω zu GND).
3. **100 nF einlöten:** Radar-IF-Ausgang → 100 nF → Signal-Pad. Der
   Kondensator entkoppelt den Gleichanteil; das Radar-IF ist ein kleines
   Wechselsignal.
4. **Gain wählen.** Der MAX9814 kann 40/50/60 dB. Das Modul hat dafür meist
   ein Pad oder einen Jumper (GAIN-Pin: offen = 60 dB, GND = 50 dB,
   VDD = 40 dB — im Datenblatt deines Moduls prüfen).

   **Fang mit dem NIEDRIGSTEN Gain an (40 dB).** Begründung: Der MAX9814
   liefert bis 2 Vpp auf 1,25 V Arbeitspunkt, also Spitzen bei 2,25 V. Der
   C6-ADC ist bei 12 dB Dämpfung bis 3,3 V nutzbar — das passt, aber
   Übersteuerung erzeugt Harmonische, und die Firmware verwirft solche
   Messungen dann als `harmonic`. Zu wenig Gain ist leicht zu erkennen
   (`no_ball_peak`) und leicht zu erhöhen. Zu viel Gain sieht wie ein
   funktionierender Aufbau aus, der falsch messt.

---

## Verdrahtung Schritt für Schritt

Aufbau in dieser Reihenfolge — nach jedem Block ein Test, statt am Ende alles
gleichzeitig zu debuggen.

### Block A — nur das Board

```
XIAO ESP32C6  ──USB-C──  PC
```

Test: `esptool.py chip_id` → Revision notieren (Schritt 0). Dann die Firmware
im Mock-Betrieb flashen (siehe [`bedienung.md`](bedienung.md)) und prüfen, dass
JSON auf der Konsole erscheint. **Damit ist die gesamte Software validiert,
bevor ein einziges Bauteil dranhängt.**

### Block B — Mikrofon (Trigger)

```
INMP441          XIAO ESP32C6
  VDD ──────────── 3V3
  GND ──────────── GND
  SD  ──────────── D5  (GPIO23)
  WS  ──────────── D3  (GPIO21)
  SCK ──────────── D4  (GPIO22)
  L/R ──────────── GND        (linker Kanal)
```

Test: Firmware ohne Mock flashen, `debug on`, in die Hände klatschen. Es muss
ein Ereignis kommen (mangels Radar ein `reject` mit `no_ball_peak` — das ist
der **Erfolg**: der Trigger funktioniert). `stats` zeigt `triggers` hochzählen.

Klappt es nicht: L/R-Pin prüfen (an GND?), dann WS/SCK vertauscht? Ein häufiger
Fehler ist auch ein Ladekabel ohne Datenleitungen.

### Block C — 5-V-Schiene mit RC-Filter

Der RC-Filter hält Schaltrauschen der USB-Versorgung aus dem Analogpfad. Ohne
ihn siehst du später Störlinien im Spektrum.

```
5V ──[ 10 Ω ]──┬── zu CDM324 V+ und MAX9814 VDD
               │
            470 µF          ⚠️ Polarität: Minus an GND
               │
GND ───────────┴── GND
```

Test mit Multimeter: Über dem Elko müssen ~4,4–4,7 V stehen. Kein Wert oder
deutlich weniger → Widerstand/Elko falsch herum oder kalte Lötstelle.

### Block D — Radar + Verstärker

```
CDM324                MAX9814 (umgebaut)         XIAO ESP32C6
  V+  ── 5V (gefiltert)   VDD ── 5V (gefiltert)
  GND ── GND              GND ── GND
  IF  ──[100 nF]────────► Signal-Pad
                          OUT ────────────────────── D2 (GPIO2)
                          GAIN ── (40 dB zum Start)
```

Test 1: Multimeter an MAX9814 OUT gegen GND → **~1,25 V DC** (der
Arbeitspunkt). Liegt dort 0 V oder die Versorgungsspannung, ist der
Verstärker nicht in Ordnung.

Test 2: Firmware flashen, `debug on`, **die Hand langsam vor dem Radar
bewegen**. Im JSON müssen Werte auftauchen. Das ist der erste echte
Funktionsnachweis der Kette Radar → Verstärker → ADC → FFT.

Test 3: Einen Golfball von Hand pendeln lassen oder werfen. Der gemeldete
`ball_speed_ms` muss grob zur Handbewegung passen (ein geworfener Ball liegt
bei 5–15 m/s).

---

## Aufbau-Geometrie

Das Radar muss den Ball **entlang seiner Flugrichtung** sehen — der
Doppler-Effekt misst nur die Geschwindigkeitskomponente zum Sensor hin bzw.
von ihm weg.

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
- **Möglichst flach**, nicht von oben. Je größer der Winkel zwischen
  Flugbahn und Radarachse, desto stärker unterschätzt die Messung
  (Cosinus-Fehler). Bei 30° fehlen schon 13 %. Die Korrektur dafür kommt
  erst in Phase 3 von der Kamera.
- **Mikrofon nahe an den Ball**, damit der Impact-Knack laut gegen die
  Umgebung ankommt.
- **Nichts Metallisches oder Bewegtes im Blickfeld** hinter dem Ball.
  Ventilatoren sind besonders unangenehm — die Firmware verwirft das als
  `phantom_same_bin`, aber besser gar nicht erst.

---

## Wenn etwas nicht geht

Erst `debug on`, dann die Diagnosefelder lesen — die sagen meist direkt, was
fehlt. Die Interpretation steht in [`bedienung.md`](bedienung.md).

| Symptom | Wahrscheinliche Ursache |
|---|---|
| Nichts auf der Konsole | Ladekabel ohne Daten; oder BOOT halten + RST tippen |
| `triggers` bleibt 0 | Mikrofon-Verdrahtung, L/R nicht an GND |
| Phantom-Schuss direkt nach dem Einschalten | Sollte gefixt sein (ADR-44) — falls doch: melden |
| Immer `no_ball_peak` | Gain zu niedrig, Radar falsch ausgerichtet, oder zu weit weg |
| Immer `harmonic` | **Gain zu hoch** → eine Stufe runter |
| Immer `phantom_same_bin` | Dauerstörer im Blickfeld (Lüfter, Netzteil) |
| Werte springen stark | Störungen auf der 5-V-Schiene → RC-Filter prüfen |
| `snapshot_missed` zählt hoch | Auswertung zu langsam — auf dem C6 erwartbar, siehe unten |

---

## Was du über den C6 wissen musst, bevor du enttäuscht bist

Das Projekt war auf einen ESP32-**S3** ausgelegt. Der C6 ist ein anderer Chip,
und zwei Unterschiede sind für uns relevant:

**1. Der C6 hat keine Fließkomma-Einheit.** Die ISA ist `RV32IMAC` — kein „F".
Jede `float`-Rechnung läuft in Software. Espressifs eigene Messung (C3, gleiche
ISA, gegen S3): eine Float-Addition kostet **4×**, ein Cosinus **20×** mehr
Zyklen. Hochgerechnet auf unsere FFT: **13–32 ms pro 1024-Punkt-FFT** statt
~0,4 ms auf dem S3. Bei ~22 Frames pro Schuss wären das **0,3–0,7 s**.

Das ist nicht tödlich — du schlägst nicht alle 300 ms — aber es ist der Punkt,
an dem ich als Nächstes ansetzen würde:
- **64 % der FFTs sind ohnehin überflüssig.** Aktuell werden alle Frames im
  Puffer gerechnet, obwohl nur die ~8 gebraucht werden, die vollständig in den
  Messfenstern liegen. Das ist ein reiner Gewinn, unabhängig vom Chip.
- Danach: **Fixed-Point (Q15) statt float.** Die 12-Bit-ADC-Daten passen
  verlustfrei in Q15, und der C6 rechnet Integer nativ. Espressifs `esp-dsp`
  bringt auf dem C6 keinen Geschwindigkeitsvorteil (die Assembler-Optimierungen
  existieren nur für Xtensa und den P4), enthält aber eine getestete
  int16-FFT, die man als Referenz nehmen kann.

**2. Der C6 hat nur einen Anwendungskern.** Mein Task-Layout wollte Messen und
Netzwerk auf getrennte Kerne legen. `xTaskCreatePinnedToCore` ignoriert die
Kern-Angabe auf dem C6 **stillschweigend** — der Code läuft, tut aber nichts.
Beim späteren WLAN/MQTT-Schritt muss das über Prioritäten und zeitliche
Trennung gelöst werden.

Was **unverändert gut** ist: 40 kHz ADC per DMA (Limit 83 kHz, exakt wie beim
S3), I2S für das Mikrofon, BLE 5.3 für die iPhone-App in Phase 3, WiFi 6, und —
kleiner Bonus — der C6 hat nur **eine** ADC-Einheit und damit nicht das
S3-Problem mit dem im DMA-Modus defekten ADC2.

---

## Nächste Schritte in der richtigen Reihenfolge

1. **Chip-Revision auslesen** und mir sagen (Schritt 0 — ADC-1477).
2. **Block A**: Firmware im Mock-Betrieb flashen. Beweist die Software ohne
   Hardware.
3. **Block B**: Mikrofon dran, Klatsch-Test.
4. **Block C**: 5-V-Filter, Spannung messen.
5. **MAX9814 umbauen**, Arbeitspunkt 1,25 V messen.
6. **Block D**: Radar dran, Handbewegungs-Test.
7. Dann erst: Laufzeit auf dem C6 messen (der Boot-Banner gibt die Zahlen aus),
   und danach entscheiden, ob die Fixed-Point-Umstellung nötig ist.

Nicht auslassen: die IDF-Version muss **≥ 5.2** sein (`ADC_ATTEN_DB_12`
existiert davor nicht), und `sdkconfig.defaults` ist noch auf S3 eingestellt —
das ist der erste Codeschritt der nächsten Session.
