# Entscheidungsprotokoll (ADRs)

Jede Abweichung von der ursprünglichen Übergabe (`uebergabe.md`) und jede
nicht-offensichtliche Design-Entscheidung ist hier festgehalten: **Kontext →
Entscheidung → Messung → Konsequenz**. Die Codestellen verweisen mit `ADR-n`
hierher.

Vorgeschichte: Die Übergabe wurde von einer KI verfasst und ist ausdrücklich
hinterfragbar. Ein Code-Review am **25.07.2026** (drei unabhängige Reviewer plus
eigene Verifikation) hat mehrere Punkte gefunden, an denen die Spec entweder in
sich widersprüchlich war oder physikalisch das Falsche verlangte. Die
Entscheidungen unten sind das Ergebnis; alle Zahlen sind gemessen, nicht
geschätzt.

**Messumgebung:** Host-Build, gcc `-O2`, synthetische Signale aus
`host/tests/synth.c`, jeweils über 20–300 Rauschrealisierungen gemittelt.
Ground Truth ist die Geschwindigkeit **am Impact** (Schläger) bzw. die
**Abfluggeschwindigkeit** (Ball).

---

## Zusammenfassung der Wirkung

| Kennzahl | vorher | jetzt |
|---|---|---|
| Schlägergeschwindigkeit, beschleunigender Schläger | **−14,6 %** | **+0,04 %** |
| Ballgeschwindigkeit (50 / 70 / 90 m/s) | −1,0 % (Mittelwert statt Abflug) | **+0,03 / +0,05 / +0,07 %** |
| Phantom-Schuss bei DC-Eingang (MAX9814-Bias) | `valid=1`, conf 0,93 | **`valid=0`** |
| Phantom-Schuss bei gesättigtem ADC (3,3 V) | `valid=1`, smash 1,00, conf 0,85 | **`valid=0`** |
| Fehlauslösungen „kein Ball" (300 Seeds) | 1,4 % | **0,00 %** |
| Confidence-Auflösung | konstant 1,00 über 100× Rauschbereich | **0,98 → 0,03** monoton |
| Unplausibler Smash (2,50) | conf 1,00 / 1,00 | **0,40 / 0,40**, geflaggt |
| Reines Rauschen passiert das SNR-Gate | 34 % | **0,005 %** |
| `malloc` im Messpfad pro Schuss | 17–18 | **0** |
| FFT-Laufzeit (Host, pro FFT) | 0,083 ms | **0,0084 ms** (10×) |
| `double`-`sin`/`cos` pro Schuss | 93.184 | **0** (Tabelle) |
| Mutationsscore der Testsuite | 39 % (18/46) | Lücken geschlossen, s. ADR-29 |

---

## ADR-1 — Twiddle-Tabelle statt `sin`/`cos` pro Butterfly

**Kontext.** `fft_radix2` berechnete die Drehfaktoren im innersten
Butterfly-Loop neu, in **doppelter Präzision**: 10.240 `double`-Trig-Aufrufe pro
1024-Punkt-FFT, 93.184 pro Schuss (9 Frames + Hann-Fenster). Der ESP32-S3 hat
nur eine Single-Precision-FPU und emuliert `double` in Software.

**Entscheidung.** Einmalige `float`-Twiddle-Tabelle (`n/2` komplexe Werte =
4096 B), gefüllt in `sg_init()`. Für Stufe `len` gilt `W_len^k = W_n^(k·n/len)`,
also Index `k·(n/len)`. Das Hann-Fenster wird ebenfalls einmalig vorberechnet.

**Messung.** Gegen `numpy.fft.rfft`: maximale relative Abweichung **1,0e-07 =
−140 dB**, also reine Float-Rundung — mathematisch dieselbe FFT. Laufzeit pro
FFT auf x86: **0,083 ms → 0,0084 ms (10×)**. Auf dem S3, wo `double` emuliert
wird, fällt der Faktor deutlich höher aus.

**Konsequenz.** Die Analyse bleibt weit innerhalb der Kopier-Deadline gegen den
laufenden DMA-Ring (siehe ADR-14). esp-dsp bleibt eine Option, ist aber nicht
mehr nötig, um überhaupt echtzeitfähig zu sein.

---

## ADR-2 — Hop 256 statt 512

**Kontext.** Bei Hop 512 liegen die Frame-Mitten 12,8 ms auseinander. Im
Schlägerfenster ergab das nur 4 Stützstellen, im Ballfenster 4–5 — zu wenig für
eine belastbare Regression.

**Entscheidung.** Hop 256 (75 % Overlap), 6,4 ms Raster.

**Messung.** Schlägerfenster 5 Frames statt 3, Ballfenster 3 vollständig
enthaltene Frames. Kosten: doppelte FFT-Zahl — durch ADR-1 trotzdem
Größenordnungen schneller als der Vorstand.

**Konsequenz.** Die quadratische Regression (ADR-4) wird überhaupt möglich
(braucht ≥ 4 Punkte).

---

## ADR-3 — Fenstergeometrie: PRE/POST 80 ms

**Kontext.** `config.h` hatte `LM_WINDOW_PRE_MS = 60` und
`LM_CLUB_WIN_START_MS = −60`. Eine Frame-**Mitte** braucht aber
`fft_size/2` = 12,8 ms Vorlauf. Die früheste erreichbare Mitte lag damit bei
−47,2 ms, das Fenster war faktisch `[−47,2 … −8,8]` und wurde **stumm
beschnitten**. Zusätzlich lief `synth_defaults()` mit 80/80 ms, die Firmware
aber mit 60/76 — die Tests validierten eine Geometrie, die nie geflasht worden
wäre. Derselbe Schlag kippte allein dadurch von „gültig" zu „unsicher".

**Entscheidung.** PRE = POST = **80 ms**, und `synth_defaults()` liest
`LM_WINDOW_PRE_MS`/`LM_WINDOW_POST_MS` aus derselben Quelle. Die
Konsistenzbedingungen sind als Assertions in `test_config_bridge.c`
festgeschrieben (Fenster mindestens einen Frame breit, PRE/POST deckt die
Fenstergrenzen, Ring deckt PRE+POST, `LM_SG_MAX_FRAMES` deckt den Ring,
Fenster überlappen nicht).

**Konsequenz.** 160 ms Analysefenster gegen 204,8 ms Ring → 44,8 ms für die
Snapshot-Kopie. Tests und Firmware messen dieselbe Geometrie.

---

## ADR-4 — Schläger: quadratische Regression auf t=0 (Spec-Abweichung)

**Kontext.** Die Übergabe forderte in Abschnitt 4.5 *„höchster gültiger Peak im
Zeitraum [−60 … −5] ms, **Median über die letzten 3 Spektren**"* — das sind zwei
verschiedene Schätzer in einem Satz. Beide sind physikalisch falsch: der
Schlägerkopf **beschleunigt** bis zum Impact, also unterschätzt jeder Schätzer,
der irgendeinen Wert *innerhalb* des Fensters nimmt, die Geschwindigkeit **am**
Impact. Gesucht ist aber genau die.

**Entscheidung.** Lineare bzw. quadratische Regression über die Frame-Messungen,
**extrapoliert auf t = 0**. Default für den Schläger ist quadratisch
(`SHOT_EST_FIT2`), mit automatischem Rückfall auf linear bei < 4 Frames und auf
den impact-nächsten Frame, wenn auch das nicht geht. Die Fit-Steigung muss im
plausiblen Beschleunigungsband liegen, sonst greift der Fallback.

**Messung.** Schätzervergleich, Ground Truth 42,0 m/s am Impact:

| Schätzer | linearer Chirp | nichtlineare Beschl. | verrauscht (0,30) |
|---|---|---|---|
| Median letzte 3 (Spec) | −4,53 % | −1,47 % | −4,54 % |
| Maximum im Fenster (Spec) | −3,23 % | −0,89 % | −3,24 % |
| impact-nächster Frame | −3,23 % | −1,63 % | −3,24 % |
| lineare Regression | +0,02 % | −2,63 % | +0,02 % |
| **quadratische Regression** | **+0,04 %** | **+0,10 %** | **+0,01 %** |

Streuung der quadratischen Variante unter Rauschen: σ = 0,39 m/s ≈ 0,9 % —
unkritisch, weil der systematische Fehler das ist, was gegen eine
Referenzmessung zählt.

Fensterbreiten-Sweep (Ende fest −3 ms, quadratisch): kürzere Fenster sind
robuster gegen Krümmung, längere gegen Rauschen. **−55 ms (5 Frames)** ist das
Optimum.

**Konsequenz.** Der Bias von −14,6 % (Auslieferungsgeometrie) bzw. −5,8 %
(Testgeometrie) verschwindet auf **+0,04 %**. Das Akzeptanzkriterium ±5 % gegen
eine Referenz ist damit nicht mehr durch den Algorithmus selbst gefährdet.

---

## ADR-5 — Frames müssen vollständig im Fenster liegen

**Kontext.** Die Fensterprüfung nutzte die Frame-**Mitte**. Ein Frame ist bei
fft=1024 aber 25,6 ms breit. Ein Frame mit Mitte +9,6 ms („im Ballfenster")
überdeckt real `[−3,2 … +22,4]` ms und enthält damit Schlägerenergie von **vor**
dem Impact. Verifiziert: bei schwachem Ball hatte dieses Leck bei 41,93 m/s
**höheren SNR** als der echte Ball, belegte den Auswahlplatz, fand keine
Stützung — und riss den gesamten gültigen Schuss mit. Dasselbe Leck erklärte die
1,4 % Fehlauslösungen im Test „kein Ball".

**Entscheidung.** `f_start >= w0 && f_end <= w1` — der Frame muss vollständig
hineinpassen. Zusätzlich wird das Club-Suchband bei `club_v_max · Doppler`
gedeckelt, damit ein leckender Ball nicht als Schläger gemessen werden kann.

**Messung.** Fehlauslösungen „kein Ball": 1,4 % → **0,00 % über 300 Seeds**.

**Konsequenz.** Verstößt nicht gegen die Spec, sondern setzt deren eigene
Forderung („Auswertung strikt auf das Impact-Fenster begrenzen", Abschnitt 3)
erst korrekt um.

---

## ADR-6 — Ball: Extrapolation auf t=0, Fenster 45 ms

**Kontext.** Der Ball **verzögert** im Messfenster durch Luftwiderstand: bei
60 m/s rund 1,0 m/s über 60 ms, bei 90 m/s rund 2,3 m/s. Ein Punktschätzer oder
Mittelwert liefert damit systematisch weniger als die **Abflug**geschwindigkeit —
und das ist die Größe, die ein Launch-Monitor berichtet.

**Entscheidung.** Lineare Regression über die Ballframes, extrapoliert auf
t = 0. Quadratisch bringt hier nichts (die Verzögerung ist über 45 ms nahezu
linear) und nur Varianz. Fenster `[0 … 45]` ms.

**Messung.** Ball-Fenster-Sweep, Ground Truth 60 m/s: ab 45 ms Fensterende
**+0,04 %** mit 3 Frames, bei 70 ms +0,03 % mit 7 Frames — kein
Genauigkeitsgewinn, aber mehr Rechenzeit und bei schwachen Signalen nur noch
Frames unter der SNR-Schwelle (die Radargleichung lässt die Amplitude mit 1/R²
fallen, über 45 ms bei 60 m/s sind das −13 dB).

Endergebnis über den Geschwindigkeitsbereich:

| Ball (Wahrheit) | gemessen | Fehler |
|---|---|---|
| 50 m/s | 50,02 | +0,03 % |
| 70 m/s | 70,03 | +0,05 % |
| 90 m/s | 90,06 | +0,07 % |

**Konsequenz.** Die Verzögerung ist kein Störeffekt mehr, sondern wird als
Steigung mitgemessen (`ball_slope_ms_per_ms` im Ergebnis, nützlich fürs Tuning).

---

## ADR-7 — SNR-Gate von 10 auf 14 dB

**Kontext.** Der Peak-zu-Median-Abstand ist bei **reinem Rauschen** kein kleiner
Wert, sondern ein Extremwert über ~450 Bins. Gemessen über 20.000
Rauschspektren (unabhängig mit `numpy` und über Extremwerttheorie bestätigt):
Mittel **9,71 dB**, Spannweite 6,99–14,01 dB.

**Messung.** Bei der Spec-Schwelle 10 dB passiert **34 %** aller reinen
Rauschspektren das Gate. Bei 14 dB nur **0,005 %**. Die Verteilung ist so
schmal, dass der Fix fast nichts kostet: 4,3 dB Sensitivität, und die
Geschwindigkeitsgenauigkeit bleibt bis −15 dB Eingangs-SNR bei 0,02 m/s.

**Konsequenz.** Vorher trug das SNR-Gate praktisch nichts zur
Falsch-Positiv-Unterdrückung bei — die lag allein bei der Konsistenzprüfung.
Jetzt sind es zwei unabhängige Schichten.

### ADR-7b — Absoluter Energieboden

**Kontext.** Die SNR-Schwelle ist rein **relativ**. In einem signalfreien
Spektrum ist der Median ≈ 0, und dann wird numerisches **Rundungsrauschen** zu
einem gültigen Peak. Verifiziert: Median 5,8e-07, höchstes Bin 1,5e-05 → SNR
28,4 dB → akzeptiert. Ein DC-Eingang von 1,25 V — exakt der dokumentierte
MAX9814-Arbeitspunkt — erzeugte so einen Phantom-Schuss mit 123,92 m/s und
Confidence 0,93; ein gesättigter ADC (3,3 V) einen mit smash **exakt 1,00** und
Confidence 0,85, also über der Akzeptanzschwelle 0,7.

**Entscheidung.** `LM_PEAK_ABS_MIN_MAG = 1e-3` (lineare FFT-Magnitude), geprüft
**vor** der SNR-Schwelle. Ein Vollaussteuerungs-Ton hat ~256, echte Signale
liegen weit darüber, Float-Residuen bei ~1e-5.

**Messung.** DC 1,25 V / 3,3 V / 0 V: alle drei jetzt `valid=0`.

---

## ADR-8 — `shot_tuning.h` als einzige Quelle

**Kontext.** 14 Tuning-Werte waren in `config.h` **und** in
`shot_config_defaults()` dupliziert, ohne dass etwas die Gleichheit erzwang.
Neun weitere (`SA_*`, `CONF_*`) steckten als `#define` in `.c`-Dateien und waren
von außen überhaupt nicht erreichbar — darunter `SA_BALL_MIN_CONSIST`, die
allein über `valid` entscheidet. Der Kommentar „am realen Aufbau nachziehen"
beschrieb genau den Widerspruch: nachziehen sollte man, erreichbar war es nicht.
Beim Feld-Tuning — dem expliziten Zweck dieser Werte — wäre das stumm
auseinandergelaufen: Firmware mit dem neuen, Tests mit dem alten Wert.

**Entscheidung.** `firmware/components/shotdsp/shot_tuning.h` ist die einzige
Quelle **aller** DSP-Tuning-Werte und gehört zu `shotdsp` (also host-sichtbar).
`config.h` inkludiert sie und enthält nur noch Hardware und Konnektivität. Alle
vormals unerreichbaren Konstanten sind in `shot_config_t` bzw. `conf_config_t`
gehoben. `host/tests/test_config_bridge.c` vergleicht Feld für Feld.

**Konsequenz.** Ein Tuning-Wert lässt sich an genau einer Stelle ändern, und
die Tests laufen danach gegen die geänderte Konfiguration.

---

## ADR-9 — Plausibilitätsbänder auf realistische Werte

**Kontext.** Die Bänder waren Schläger 10–80 und Ball 10–130 m/s — so weit, dass
die Prüfung faktisch nie ansprach. 123,92 m/s (446 km/h Ball) galt als
plausibel, und damit war der Plausibilitäts-Term der Confidence toter Ballast.

**Entscheidung.** Schläger **15–60**, Ball **15–95** m/s. Orientiert an den
erwarteten Signalbereichen der Spec (Abschnitt 3: 20–55 bzw. 15–90) plus etwas
Rand. `test_config_bridge.c` prüft zusätzlich, dass `v_max · Doppler` unter
Nyquist bleibt (kein Aliasing).

---

## ADR-10 — `smash_min > 1,0` und Phantom-Abweisung bei gleichem Bin

**Kontext.** Wenn ein durchlaufender Ton beide Fenster füllt, ist
Schläger = Ball und damit smash **exakt 1,00** — und das lag im
Plausibilitätsband `[1,0 … 1,6]`, war also unauffällig. Genau so sah der
Phantom-Schuss des gesättigten ADC aus.

**Entscheidung.** `LM_SMASH_MIN = 1,05` (ein echter Golfschlag hat immer
ball > club, typisch 1,2–1,5) plus explizite Abweisung, wenn Schläger- und
Ball-Peak im **selben Bin** liegen (`SHOT_REJ_PHANTOM_SAME_BIN`).

---

## ADR-11 — Harmonischen-Abweisung

**Kontext.** Der MAX9814 sitzt auf 1,25 V Bias und darf 2 Vpp liefern → Spitzen
bei 2,25 V. Der S3-ADC ist bei ATTEN_12dB bis ~2900 mV nutzbar, komprimiert aber
oberhalb ~2500 mV. Kompression erzeugt Harmonische. Ein Schläger bei 42 m/s
(6755 Hz) bekommt eine 2. Harmonische bei 13.510 Hz = **84 m/s**, mitten im
Ballband.

**Entscheidung.** Ein Ball-Kandidat bei ~2× Schlägergeschwindigkeit (Toleranz
2,5 m/s) wird als Harmonische verworfen (`SHOT_REJ_HARMONIC`), abschaltbar über
`harmonic_reject`.

**Praktisch relevant** ist das vor allem, wenn die Grundwelle **unter** der
Ball-Untergrenze liegt und nur die Harmonische darüber — also beim Putt/Chip
mit übersteuertem Verstärker. Genau diese Konstellation testet
`test_shot_analyzer.c` (Schläger 14 m/s → 2252 Hz unter 2500 Hz, h2 bei 28 m/s
→ 4503 Hz darüber). Ohne Abweisung wird daraus ein „Ball mit 28 m/s" und
smash exakt 2,0; mit Abweisung `valid=0`. Liegt die Grundwelle im Ballband,
greift stattdessen ADR-10.

**Nebenwirkung, bewusst akzeptiert.** Ein echter Schlag mit smash ≈ 2,0 wäre
physikalisch unmöglich (COR-Grenze ~1,5), das Kriterium kann also keinen
gültigen Schuss verwerfen.

---

## ADR-12 — Confidence auf die tatsächliche dB-Skala kalibriert

**Kontext.** `peak.snr_db` ist Peak-zu-Median **im Spektrum** und enthält damit
einen konstanten FFT-Prozessgewinn. Gemessen über vier Dekaden Rauschpegel:
**+26,5 dB**, sehr konstant. Die alten Grenzen 6/30 dB lagen komplett darunter →
die Confidence war für **jeden** Eingangs-SNR ≥ +3 dB exakt 1,000. Ein
Qualitätssignal, das über einen 100×-Rauschbereich konstant „maximal sicher"
meldet, ist wertlos — und das Akzeptanzkriterium filtert darauf.

**Entscheidung.** Grenzen auf die gemessene Skala: **18 / 45 dB**, konfigurierbar
über `conf_config_t`.

**Messung.**

| Rausch-RMS | vorher | jetzt (`conf_ball`) |
|---|---|---|
| 0,02 | 1,00 | **0,98** |
| 0,05 | 1,00 | **0,69** |
| 0,10 | 1,00 | **0,47** |
| 0,20 | 1,00 | **0,25** |
| 0,40 | 1,00 | **0,03** |
| 0,80 | 1,00 | verworfen |

**Konsequenz.** Die Schwelle 0,7 aus dem Akzeptanzkriterium trennt jetzt
sinnvoll zwischen einem guten und einem marginalen Schuss.

---

## ADR-13 — Unplausibler Smash dämpft beide Metriken

**Kontext.** Spec 4.8 nennt Plausibilität als Confidence-Beitrag, Spec 4.7
verlangt eine „unsicher"-Flagge bei Smash außerhalb 1,0–1,6. Umgesetzt war nur
die Flagge — und das dokumentierte JSON (Spec Abschnitt 5) hat **kein Feld**
dafür. Ein Konsument, der wie im Akzeptanzkriterium auf `confidence > 0,7`
filtert, hätte einen Schuss mit smash 2,50 bei Confidence 1,00/1,00 akzeptiert.

**Entscheidung.** Bei unplausiblem Smash ist mindestens eine der beiden
Messungen falsch, also dämpft es **beide** Confidences (Faktor 0,40).
Zusätzlich wandern `smash_uncertain` und `reject` in die JSON-Ausgabe
(Schritt 4).

**Messung.** smash 2,50: conf 1,00/1,00 → **0,40/0,40**, Flagge gesetzt.

---

## ADR-14 — Allokationsfreier Messpfad

**Kontext.** Gemessen **17–18 `malloc`** pro Schuss-Auswertung, davon einer pro
Frame (2052 B im `peak_noise_floor`), Spitzenbedarf 30,0 KiB gleichzeitig. Die
Allokationsreihenfolge war lehrbuchmäßig fragmentierend: ein langlebiger
18-KiB-Block, darüber drei kurzlebige 4-KiB-Blöcke, danach Churn im
entstehenden Loch — pro Schuss. Bei 100 Schlägen pro Session, verschachtelt mit
den dynamischen WLAN-Puffern, ist das Sägezahn-Fragmentierung. Der Ausfallmodus
war bösartig: `malloc` scheitert → `valid = 0` → **der Schlag ist weg, ohne Log,
ohne Zähler**.

**Entscheidung.** Alle Arbeitspuffer stellt der Aufrufer über `sg_scratch_t` /
`shot_scratch_t` bereit; die Makros `SG_SCRATCH_DEFINE` /
`SHOT_SCRATCH_DEFINE` deklarieren sie statisch. `sg_init()` füllt Fenster und
Twiddles einmalig. `peak_noise_floor()` bekommt einen Scratch-Zeiger.
`sg_compute()` deckelt zusätzlich die Framezahl (`max_frames`) statt bei einem
zu großen Puffer in einen OOM zu laufen.

**Messung.** `malloc` im Messpfad: **0**. Statischer Bedarf ~80 KiB gegen
137–243 KiB freien Heap (gerechnet für WLAN + MQTT + NimBLE).

**Konsequenz.** Der Messpfad kann nicht mehr an Speicher scheitern, die Latenz
ist deterministisch, und dieselbe Signaturänderung liefert die Naht für
ADR-15/ADR-16.

---

## ADR-15 — FFT-Backend-Naht (und eine korrigierte Falschaussage)

**Kontext.** Der Kommentar in `shotdsp/CMakeLists.txt` behauptete, die
Backend-Abstraktion werde „in Schritt 3 eingezogen". Schritt 3 war abgeschlossen
und die Abstraktion **existierte nicht** — `fft_radix2` war eine `static`
Funktion, direkt aufgerufen. Der Kommentar hätte beim Bring-up gelesen und
geglaubt werden.

**Entscheidung.** `sg_fft_forward()` ist die einzige Transformationsstelle, das
Datenlayout ist **interleaved complex** (`re,im,re,im,…`) — genau das, was
`dsps_fft2r_fc32` erwartet. Der Umstieg betrifft diese Funktion plus `sg_init()`
(esp-dsp braucht `dsps_fft2r_init_fc32`), aktiviert per `-DSG_BACKEND_ESPDSP`,
Referenz-FFT bleibt als Fallback. Zusätzlich nötig:
`firmware/main/idf_component.yml` mit `espressif/esp-dsp` (Managed Component,
kein IDF-Kernbestandteil). `REQUIRES esp-dsp` in `shotdsp/CMakeLists.txt` wäre
**falsch** — das würde den Host-Build brechen.

**Konsequenz.** Nach ADR-1 ist esp-dsp kein Muss mehr. Die Naht ist da, falls
die Hardware-Messung sie doch verlangt.

---

## ADR-16 — I/Q-Vorbereitung (K-LC2-Upgrade)

**Kontext.** Die Spec versprach, eine komplexe I/Q-Variante sei „ohne Änderung
der Downstream-Analyse" ergänzbar. Das konnte nicht funktionieren:
`sg_spectrogram_t` **leitete** `fft_size` aus `n_bins` ab (`(n_bins−1)·2`) — nur
für einseitige reelle Spektren richtig; bei zweiseitigem I/Q wären die
Frequenzen um Faktor ~2 falsch gewesen, still und ohne Fehler. `peak_find`
iterierte über Bin-Indizes mit der Annahme „Bin 0 = DC, monoton steigend", und
die Bandgrenzen waren vorzeichenlos — der ganze Sinn von I/Q ist aber die
**vorzeichenbehaftete** Trennung „zum Radar hin" (Rückschwung) von „vom Radar
weg" (Ball).

**Entscheidung.** `sg_spectrogram_t` trägt `fft_size` und `two_sided`
**explizit**. `sg_bin_hz` und `peak_bin_hz` liefern bei `two_sided`
vorzeichenbehaftete Frequenzen. `peak_find` prüft das Band über **Frequenzen**,
nicht über Bin-Indizes — dieselbe Schleife funktioniert damit für beide
Varianten. `test_peak.c` testet das heute schon mit einem synthetischen
zweiseitigen Spektrum (negativer Peak wird im positiven Band **nicht** gefunden,
im negativen schon).

**Konsequenz.** Ein I/Q-Upgrade braucht eine zusätzliche `sg_compute`-Variante
und signierte Bandgrenzen in der Konfiguration — aber keine Änderung an der
Peak-Suche oder der Analyse-Logik. Nebeneffekt: die stille Fehlberechnung im
heutigen reellen Fall ist mit beseitigt.

---

## ADR-17 — Eine Quelle für die Zeit-Frequenz-Abbildung

**Kontext.** `sg_frame_time_ms()` existierte, wurde aber nirgends aufgerufen;
`shot_analyzer.c` rechnete die Frame-Mitte selbst nach und leitete `bin_hz`
ebenfalls selbst her. Zwei parallele Wahrheiten mit unterschiedlichen Quellen
(`sg->hop` vs. `cfg->fft_hop`).

**Entscheidung.** `sg_frame_time_ms()` / `sg_frame_start_ms()` sind die einzige
Zeitabbildung, `sg_bin_hz()` / `peak_bin_hz()` die einzige Frequenzabbildung.
`shot_analyze` benutzt sie.

---

## ADR-18 — `peak_noise_floor` propagiert Fehler statt fail-open

**Kontext.** Bei `malloc`-Fehler gab die Funktion `0.0f` zurück — nicht
unterscheidbar von einem legitimen Ergebnis. `peak_find` deutete die 0 zu
`1e-9` um, das SNR wurde astronomisch (bewiesen: 221 dB), **jeder** Peak
gültig, Confidence 1,0. Aus „kein Speicher" wurde „perfekte Messung mit
maximaler Sicherheit" — der schlechteste denkbare Ausfallmodus für ein
Messgerät.

**Entscheidung.** Signatur `int peak_noise_floor(spec, n, scratch, float *out)`
— Rückgabewert ist der Fehlerkanal, Ergebnis geht über den Zeiger. `peak_find`
propagiert den Fehler. Mit ADR-14 gibt es hier ohnehin kein `malloc` mehr; die
Signatur macht den Fehlerfall aber auch strukturell unmöglich zu übersehen.

**Nebeneffekt.** `qsort` mit Funktionszeiger-Komparator (O(n log n), ~4600
indirekte Aufrufe pro Frame) ist durch **Quickselect** ersetzt (O(n) im Mittel,
inline vergleichbar) — auf dem Xtensa spürbar, weil das pro Frame läuft.

---

## ADR-19 — Confidence ist fail-closed

**Kontext.** Bei `n_expected <= 0` blieb die Konsistenz auf 1,0 stehen, also
**volle Gutschrift genau dann, wenn wir nichts wissen**. NaN im SNR propagierte
nach außen.

**Entscheidung.** `n_expected <= 0` → Confidence 0. NaN → 0. `snr_lo >= snr_hi`
(Fehlkonfiguration) → 0. Alles über `clamp01`, das NaN abfängt.

---

## ADR-20 — Cosinus-Korrektur begrenzt und mit Fehlerkanal

**Kontext.** Die alte Funktion hatte keine Verstärkungsgrenze und einen stillen
Fallback: 89,9° ergab aus 60 m/s **34.380 m/s**, und ab 90° gab sie den
**unkorrigierten** Wert zurück — nicht unterscheidbar von „Korrektur
angewendet". In Phase 3 kommt der Winkel aus der iPhone-Kamera; ein
Ausreißer hätte wortlos Müll oder ungekennzeichnet Unkorrigiertes erzeugt.

**Entscheidung.** `int shot_cosine_correct(radial, angle, max_factor, float *out)`
— Korrekturfaktor auf `max_factor` begrenzt (Default 1,5, entspricht |Winkel|
≤ 48,2°), Rückgabe < 0 wenn überschritten; `*out` enthält dann den
unkorrigierten Radialwert. Der Aufrufer entscheidet, ob er den Schuss verwirft
oder als unkorrigiert markiert.

---

## ADR-21 — C↔Python-Kreuzcheck als Test

**Kontext.** `synth.c` und `synth_shot.py` behaupteten beide, dasselbe
Signalmodell abzubilden — abgesichert war das durch **nichts**. Der
Python-Generator liefert die Plot-Daten und (Schritt 4) die eingebettete
`MOCK_ADC`-Testsequenz; ein Drift hätte bedeutet, dass die Firmware gegen ein
anderes Signal getestet wird als die Host-Suite.

**Entscheidung.** `test_synth_xcheck.c` ruft den Python-Generator mit explizit
gesetzten Parametern auf und vergleicht **sampleweise**. Der xorshift32-RNG ist
in beiden identisch, also müssen auch Rauschen und Knack übereinstimmen. Fehlt
`python3`, meldet der Test „SKIP" statt die Suite an einer Umgebungsfrage
scheitern zu lassen.

**Messung.** max |C − Python| = **2,6e-05** bei RMS-Übereinstimmung auf 6
Stellen. Das ist Float-(C)-gegen-Double-(Python)-Parameterdarstellung im
Phasenakkumulator; Toleranz 1e-4. Eine echte Modellabweichung liegt bei ≥ 1e-2.

---

## ADR-22 — Generator-Physik und getrennte RNG-Ströme

**Kontext.** Vier Punkte machten die Tests systematisch zu leicht:

1. Der Ball war ein **perfekt stationärer** Ton. Real verzögert er um 1,0 m/s
   (60 m/s) bis 2,3 m/s (90 m/s) über 60 ms — genau an bzw. über der
   Konsistenzschwelle. Die Prüfung stand damit nie unter Druck.
2. Der Amplitudenabfall `exp(−t/40 ms)` war gegenüber der Radargleichung
   (∝ 1/R²) um **Faktor 4,7** zu langsam.
3. Knack und Rauschen zogen aus **demselben** RNG-Strom, gegated per
   `impact_amp != 0`. Ändern der Knack-Amplitude verschob das gesamte Rauschen
   (gemessen: 100 % der Samples ab +10 ms unterschiedlich).
4. Der zweite Ball-Ton fiel **nicht** ab, der erste schon — ein unfair
   adversarialer Distraktor.

**Entscheidung.** Ballverzögerung als Parameter mit physikalischer Herleitung
(`synth_ball_decel()`: Cd 0,25, d 42,7 mm, m 45,93 g, ρ 1,225), 1/R²-Abfall mit
Radarabstand `ball_r0_m` (Default 2,0 m), getrennte Seeds (`seed`,
`seed_impact`) mit **unbedingtem** `urand()`-Aufruf, Distraktor mit gleichem
Abfall. Zusätzlich: `club_curv` (nichtlineare Beschleunigung, treibt ADR-4),
`club_follow_ms` (Durchschwung — ohne den ist die Harmonische aus ADR-11
überhaupt nicht testbar) und `club_h2_amp` (Harmonische). Die Momentanfrequenz
läuft jetzt über **Phasenakkumulation**, damit beliebige
Geschwindigkeitsprofile darstellbar sind.

**Konsequenz.** `LM_SPEED_TOL_MS` musste von 1,0 auf **3,0** m/s, weil ein
realer Ball die alte Toleranz überschritten hätte — die Regression prüft
ohnehin gegen die Fit-Kurve statt gegen einen Einzelwert.

---

## ADR-23 — Fit-Güte residuenbasiert, nicht R²

**Kontext.** R² als Gütemaß ist hier untauglich: bei **konstanter**
Geschwindigkeit gibt es keine Varianz zu erklären, R² geht gegen 0, obwohl der
Fit perfekt ist. Gemessen: R² = 0,58 für einen konstanten Schläger — was die
Confidence unnötig drückte.

**Entscheidung.** `fit_quality = 1 − rms_residual / speed_tol`, geklemmt auf
[0,1]. Skalengerecht (m/s gegen m/s) und unabhängig davon, ob die Wahrheit
konstant oder geneigt ist.

---

## ADR-24 — Robuster Fit mit Ausreißer-Trimmung und SNR-Gewichtung

**Kontext.** Eine gewöhnliche Regression über **alle** Frames zieht bei einem
konkurrierenden Ziel (zweiter Ball, Körperecho, leckender Schläger) in die
falsche Richtung. Verifiziert: mit einem 45-m/s-Distraktor meldete der
ungeschützte Fit 45,01 statt 60,00 m/s.

**Entscheidung.** Gewichtete Regression (Gewicht = Peak-SNR, SNR-starke Frames
zählen mehr) mit iterativer Trimmung: der Punkt mit dem größten Residuum fällt
heraus, solange es > 2·`speed_tol` ist und genug Punkte bleiben. Die
**Konsistenz** wird danach gegen **alle** Frames gezählt, auch die getrimmten —
sonst würde Trimmen die Konsistenz künstlich schönen.

---

## ADR-25 — Eigene Partitionstabelle (Bring-up-Blocker)

**Kontext.** Der IDF-Default `partitions_singleapp.csv` gibt der App **1 MB**
und skaliert **nicht** mit der Flash-Größe — von 4 MB wären knapp 3 MB
ungenutzt geblieben. Schon ein reiner BLE-GATT-Server sprengt 1 MB regelmäßig;
mit WLAN + lwIP + mbedTLS + MQTT (Schritt 6) und BLE (Schritt 7) ist es
aussichtslos. Der Build wäre erst in Schritt 6/7 mit „app partition is too small
for binary" abgebrochen.

**Entscheidung.** `firmware/partitions.csv` mit **2,5 MB** App-Partition (kein
OTA, das Gerät wird per USB geflasht) plus 1,4 MB SPIFFS für Debug-Dumps.

---

## ADR-26 — Takt und Optimierung (Bring-up-Blocker)

**Kontext.** Der IDF-Default für Target `esp32s3` ist **160 MHz**, nicht 240
(`components/esp_system/port/soc/esp32s3/Kconfig.cpu`). Alle Laufzeitbudgets
dieses Projekts gehen von 240 MHz aus — ein stiller Faktor 1,5. Besonders
tückisch, weil Arduino/PlatformIO für dieses Board 240 MHz setzen. Dazu ist die
Compiler-Default-Stufe `-Og`, für Float-DSP in engen Schleifen typisch weitere
2–3×.

**Entscheidung.** `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y` und
`CONFIG_COMPILER_OPTIMIZATION_PERF=y` in `sdkconfig.defaults`. Zusätzlich
`CONFIG_FREERTOS_HZ=1000` (Default 100 Hz = 10 ms Tick ist für den Trigger zu
grob) und statische WLAN-TX-Puffer gegen Heap-Churn.

---

## ADR-27 — Doppler-Konstante 160,84 statt 161

**Kontext.** Die Spec nennt 161 Hz pro m/s. Exakt ist
`2 · 24,125 GHz / c = 160,84`.

**Entscheidung.** Mit dem exakten Wert rechnen. Der Unterschied ist 0,1 % —
gegenüber dem Akzeptanzkriterium ±5 % irrelevant, aber es kostet nichts und
vermeidet einen vermeidbaren systematischen Fehler. Der reale Radar-Oszillator
hat ohnehin Toleranz; `LM_DOPPLER_HZ_PER_MPS` ist deshalb kalibrierbar.

---

## ADR-28 — Verwerfungsgründe als Enum mit Klartext

**Kontext.** Die Spec kennt nur „Event verwerfen, zählen". Am Abschlagplatz ist
das nutzlos: man will wissen **warum**.

**Entscheidung.** `shot_reject_t` mit `shot_reject_str()`:
`no_ball_peak`, `ball_inconsistent`, `harmonic`, `phantom_same_bin`,
`spectrogram`, `bad_args`. Wandert in die Serial-/MQTT-Diagnose (Schritt 4/6).
Dazu Diagnosefelder im Ergebnis: Framezahlen, SNRs, Fit-Steigungen und
Fit-Güten — genau die Größen, mit denen sich `TUNING`-Werte am realen Aufbau
nachziehen lassen.

Ebenfalls neu: `valid` bedeutet jetzt „Ballgeschwindigkeit gemessen" und
`has_club` „Schlägergeschwindigkeit gemessen". Die Ballgeschwindigkeit ist die
primäre Größe eines Launch-Monitors und bleibt auch ohne Schlägermessung
brauchbar; Smash braucht beide.

---

## ADR-29 — Testsuite: von Dokumentation zu Beweis

**Kontext.** Ein Mutationstest (46 gezielte Änderungen) ergab einen Score von
**39 %** — 28 Mutationen blieben unentdeckt, darunter *jede* Mutation der
Schläger-Aggregation, der Cosinus-Korrektur und des Plausibilitätsbandes. Die
Suite war grün, bewachte aber die Kernpunkte nicht. Konkrete Ursachen:

- **Toleranz ±0,3 m/s war 60× zu weit.** Die Bin-Breite ist 0,243 m/s; ±0,3
  entspricht 1,24 Bins. Selbst mit abgeschalteter Sub-Bin-Interpolation
  (Fehler 0,118 m/s) bestand der Test. → jetzt **±0,05 m/s**.
- **Der einzige Chirp-Test hatte ein 19 m/s breites Band** `[25, 44]` und
  verdeckte damit den −5,8 %-Bias. → jetzt ±2 %.
- **Alle Präzisionstests liefen mit konstanter Schlägergeschwindigkeit**, wo
  Median, Mittel und Maximum identisch sind. → jetzt zusätzlich Chirp und
  nichtlineares Profil.
- **Ein einziger RNG-Seed für die gesamte Suite.** Der Test „kein Ball" war
  dadurch zu 1,4 % flaky (27 von 2000 Seeds lieferten einen Phantom-Ball) und
  verdeckte gleichzeitig den echten Fehler aus ADR-5. → jetzt 12–300 Seeds pro
  statistischem Fall.
- **Der Confidence-Test belohnte Totalausfall:** er prüfte `rlo.valid` nicht,
  und bei Fehlschlag ist `conf_ball = 0` — was die Assertion *leichter*
  erfüllte. → jetzt wird `valid` geprüft und über 5 SNR-Stufen auf Monotonie
  **und** Auflösung getestet.
- **Edge-Case „schwaches Signal" (Spec 7.1) fehlte ganz.** → jetzt vorhanden,
  plus ein Fall **unter** der Detektionsgrenze, der verworfen werden **muss**.
- **`test_smoke` spiegelte nur Konstanten** (tautologisch). → jetzt
  End-to-End-Invarianten (u. a. `smash == ball/club`), Konstanten-Spiegelung
  macht `test_config_bridge`.

Neu abgedeckt: Cosinus mit 0/30/−30/60/89,9/90/120°, Parabel-Clamping,
`sg_compute`-Fehlerpfade, `smash_uncertain` in beide Richtungen, absoluter
Energieboden, I/Q-Bandprüfung, Fail-closed-Pfade, Generator-Physik
(Verzögerung, Abfall, Brumm, Knack, Chirp an zwei Zeitpunkten, RNG-Trennung),
Reproduzierbarkeit.

**Zusätzlich:** `-Werror` ist eingeschaltet (der Baum ist unter
`-pedantic -Wall -Wextra` warnungsfrei, kostet also nichts), CTest-Timeouts von
120 s und eine `LM_SANITIZE=ON`-Option. ASan+UBSan laufen über alle Tests
**clean**.

> Umgebungshinweis WSL2: Der ASan-Runtime hängt dort in 15–40 % der Läufe
> (bekanntes ASLR/Shadow-Memory-Problem, kein Codefehler). Mit `setarch -R`
> sind es 0/15 Hänger.

---

## ADR-30 — Lizenz-Provenienz korrigiert

**Kontext.** `confidence.c/.h` behaupteten „Muster von OpenFlight übernommen".
Tatsächlich wurde **kein OpenFlight-Code gelesen** — die Umsetzung folgte
ausschließlich der Beschreibung in der Übergabe. Eine erfundene Ableitung ist
für die AGPL-Provenienz nachteilig und einfach falsch dokumentiert.

**Entscheidung.** Kommentare auf „nach der Beschreibung in `uebergabe.md`"
korrigiert. Die AGPL-3.0 bleibt — als bewusste Vorsichtsentscheidung, weil
OpenFlight als konzeptionelle Vorlage diente (Parameter, Trennlogik) und das
Projekt bei Veröffentlichung ohnehin unter AGPL stehen soll. `NOTICE`
dokumentiert das.

---

## Offene Punkte für die Hardware-Phase

Diese Entscheidungen sind gegen **synthetische** Signale validiert. Was die
Messreihen ausdrücklich **nicht** beweisen:

1. **Zirkularität.** Die Genauigkeitszahlen sind gegen dasselbe Signalmodell
   gemessen, das der Analyzer annimmt. Ein echtes Radar-Echo hat
   Mehrwegeausbreitung, Speckle, Körperechos und Trigger-Jitter. Das
   ±5-%-Kriterium gegen einen Range-Monitor ist unberührt und muss am Netz
   gemessen werden.
2. **Trigger-Jitter.** Alle Fenster sind relativ zum *exakten* Impact-Index
   gerechnet. Das I2S-Mikrofon liefert den Impact mit Latenz und Jitter; ein
   Versatz von wenigen ms verschiebt die Fenster. Nach dem Bring-up ist zu
   messen, wie viel Jitter entsteht, und ob die Fenster Rand brauchen.
3. **Der reale Chirp.** `club_curv` ist eine plausible Annahme, kein
   gemessenes Profil. Sobald echte Schläge aufgezeichnet sind, sollte das
   Profil verifiziert und ADR-4 gegengeprüft werden (`--profile` in
   `plot_spectrogram.py` liefert genau diese Kurve).
4. **`LM_PEAK_ABS_MIN_MAG`** ist gegen Float-Residuen dimensioniert, nicht
   gegen den realen ADC-Rauschteppich. Am Aufbau nachziehen.
5. **Laufzeit auf dem S3** ist gerechnet, nicht gemessen. Der Boot-Banner in
   `app_main.c` ist genau dafür vorgesehen (`esp_timer` um `shot_analyze()`,
   `largest_free_block` über viele Schläge).
6. **Board-Variante.** Bei einem S3 Mini **Pro** kollidiert GPIO7 mit dem
   WS2812-VDD-Gate. Vor dem Löten prüfen.

---

# Schritt 4 — Firmware-Anbindung (ADR-31 bis ADR-42)

Leitgedanke: **so viel wie möglich außerhalb der IDF-Tasks**. Alles, was
rechnet oder entscheidet, liegt in `components/lmcore` und ist host-getestet;
in `main/` bleibt nur Verdrahtung. Deshalb sind von Schritt 4 fünf von sieben
Bausteinen verifiziert, obwohl noch keine Hardware existiert.

| Baustein | Ort | Verifikation |
|---|---|---|
| Ringpuffer + Snapshot | `lmcore/lm_ring.c` | `test_lm_ring` |
| Impact-Trigger | `lmcore/lm_trigger.c` | `test_lm_trigger` |
| JSON-Ausgabe | `lmcore/shot_json.c` | `test_shot_json` |
| Konsole | `lmcore/lm_console.c` | `test_lm_console` |
| Mock-Signalquelle | `lmcore/mock_signal.c` | `test_mock_chain` (End-to-End) |
| ADC/I2S/FreeRTOS-Glue | `main/*.c` | nur Syntax (`syntax_check_firmware.sh`) |

## ADR-31 — Monotoner Schreibzähler statt Modulo-Index

**Kontext.** Der ADC schreibt per DMA weiter, während der DSP-Task ein Fenster
einfriert. Mit einem reinen Modulo-Index lässt sich „dieses Fenster ist schon
überschrieben" nicht von „gerade frisch geschrieben" unterscheiden — der Fehler
wäre stumm und das Ergebnis Datenmüll mit gültigem Aussehen.

**Entscheidung.** `lm_ring_t.total` zählt monoton alle je geschriebenen Samples.
`lm_ring_window_available()` prüft damit exakt, ob `[center−pre, center+post)`
noch im Puffer liegt; `lm_ring_snapshot()` verweigert sonst mit Fehler.
Verpasste Fenster werden als `snapshot_missed` gezählt und sind am Aufbau
diagnostizierbar.

## ADR-32 — DC-Entfernung über den Fenstermittelwert

**Kontext.** Der MAX9814 sitzt auf 1,25 V, also **nicht** auf ADC-Mittenskala
(1,65 V bei 3,3 V Referenz). Ein fester Offset wäre falsch, und der Arbeitspunkt
driftet zudem mit Temperatur und Versorgung.

**Entscheidung.** Der Snapshot zieht den Mittelwert des Fensters ab (ein
zusätzlicher Durchlauf, ~6400 Additionen — vernachlässigbar). Nebeneffekt: Ein
reiner DC-Pegel wird **exakt null** und fällt damit sauber durch den absoluten
Energieboden (ADR-7b). Im Test verifiziert.

## ADR-33 — Warmlauf des Triggers

Ohne Warmlauf löst der erste Sub-Block gegen einen Hintergrund von ~0 immer aus.
`LM_TRIGGER_WARMUP_MS` (300 ms) hält den Trigger stumm, bis der EMA steht.

## ADR-34 — Hintergrund während der Sperrzeit einfrieren

Würde der Hintergrund-EMA während der Entprellung nachgeführt, zöge der Impact
selbst ihn nach oben — und der nächste, gleich laute Schlag löste nicht mehr aus.
Im Test: zwei identische Schläge mit Ruhe dazwischen lösen beide aus.

## ADR-35 — Re-Arm-Hysterese gegen Dauerpegel

**Kontext.** ADR-34 hat eine Kehrseite: bei einem **Dauer**pegel (Wind, Gespräch,
Ventilator) ist der Hintergrund nach Ablauf der Sperre noch auf dem alten,
leisen Stand — also löst es sofort wieder aus. Gemessen: **6 Trigger in 3 s**
Dauerlärm, jeder davon eine vergeudete Auswertung.

**Entscheidung.** Nach einem Trigger bleibt der Trigger gesperrt, bis der Pegel
wieder unter (Schwelle − `LM_TRIGGER_HYSTERESIS_DB`) fällt. Ein echter zweiter
Schlag ist nicht betroffen: zwischen zwei Schwüngen liegt ~1 s Ruhe, der Trigger
armiert von selbst.

**Messung.** Dauerpegel: 6 → **1 Trigger**. Zwei echte Schläge: weiterhin beide.

## ADR-36 — JSON trägt `smash_uncertain` und meldet Verwerfungen

**Kontext.** Das in der Übergabe dokumentierte JSON hat kein Feld für
Unsicherheit. Ein Konsument, der wie im Akzeptanzkriterium auf
`confidence > 0.7` filtert, könnte eine unplausible Messung nicht erkennen.
Außerdem verlangt die Spec, Fehlauslösungen zu „zählen" — am Abschlagplatz will
man aber wissen, **warum** nichts kam.

**Entscheidung.** Das Shot-Event enthält zusätzlich `smash_uncertain`.
Verworfene Ereignisse erscheinen als eigenes Event mit `reason` im Klartext.
Ohne Schlägermessung sind `club_speed_ms` und `smash` **`null`**, nicht `0` —
eine Null wäre eine Zahl, mit der ein Konsument rechnen würde.

```json
{"event":"shot","ts":42,"ball_speed_ms":60.01,"club_speed_ms":42.02,
 "smash":1.43,"confidence":{"ball":1.00,"club":1.00},
 "smash_uncertain":false,"method":"measured","gain_db":50}
{"event":"reject","ts":43,"reason":"no_ball_peak","club_speed_ms":42.02}
```

Im Debug-Modus kommt ein `diag`-Objekt hinzu (Framezahlen, SNRs,
Fit-Steigungen, Fit-Güten) — genau die Größen, mit denen sich die
`TUNING`-Werte nachziehen lassen.

## ADR-37 — Trunkierungsschutz beim Serialisieren

Eine abgeschnittene JSON-Zeile ist für den Konsumenten kaputt und schwer zu
diagnostizieren. Alle `shot_json_*`-Funktionen bauen die Zeile in einem lokalen
Puffer und kopieren erst bei vollständigem Erfolg; bei zu kleinem Ziel geben sie
−1 zurück und hinterlassen **nichts Halbes**.

## ADR-38 — Mock prozedural statt eingebettetes Array

**Kontext.** Eine vorberechnete Tabelle für 160 ms wären 6400 Werte: ~40 KB
Quelltext, 12,8 KB Flash — und sie wäre stumm veraltet, sobald sich Samplerate
oder Fenster ändern.

**Entscheidung.** `mock_signal.c` erzeugt den Datenstrom prozedural als
12-bit-ADC-Codes (~1 KB Code), skaliert mit der Konfiguration und ist gegen den
Analyzer verifizierbar. Der Test prüft zusätzlich, dass blockweises Erzeugen
bit-identisch zum Erzeugen in einem Stück ist (die Phase läuft über
Blockgrenzen weiter) — sonst würde die Blockgröße des Samplers das Signal
verändern.

**Messung (End-to-End über die volle Kette).** Mock → Ring → Snapshot →
`shot_analyze` → JSON:

| Größe | Vorgabe | gemessen |
|---|---|---|
| Schläger am Impact | 42,0 m/s | **42,02** |
| Ball Abflug | 60,0 m/s | **60,01** |
| Smash | 1,429 | 1,428 |

Zusätzlich über drei Geschwindigkeitspaare (35/50, 42/60, 50/72 m/s) geprüft.
Ohne Ball verwirft die Kette korrekt und erzeugt ein `reject`-Event.

## ADR-39 — Mock hat einen eigenen Mikrofonkanal

**Kontext.** Beim Schreiben des Tests habe ich den Trigger zunächst mit dem
**Radar**signal gefüttert — und er löste nicht aus. Zu Recht: der
Schlägerkopf-Ton läuft durchgehend und hält den Hintergrund dauerhaft hoch, ein
Sprung von 20 dB kommt nie zustande. Im Gerät hört ein **Mikrofon** den
Impact-Knack gegen nahezu Stille; das sind zwei physikalisch verschiedene
Sensoren.

**Entscheidung.** `mock_fill()` liefert den Radar-/ADC-Kanal,
`mock_fill_mic()` den Mikrofonkanal (leises Umgebungsgeräusch + kurzer Knack).
Der MOCK-Pfad der Firmware speist beide aus derselben Quelle, sodass der Impact
exakt bekannt ist.

**Messung.** Trigger feuert 1,00 ms nach dem Impact; ohne Knack null
Fehlauslösungen.

## ADR-40 — Zeitbezug zwischen Mikrofon- und ADC-Takt

**Kontext.** Der Trigger arbeitet im Mikrofontakt (16 kHz), der Ring im ADC-Takt
(40 kHz), auf **unabhängigen Clocks**. Es gibt keine gemeinsame Sample-Nummer.

**Entscheidung.** Bei einem Trigger wird die Impact-Position aus dem aktuellen
Ring-Stand abgeleitet, korrigiert um `TRIGGER_LATENCY_MS` (4 ms: halber
I2S-Block + halbes RMS-Raster). Der Restfehler ist **Trigger-Jitter** und damit
die wichtigste offene Größe fürs Bring-up — deshalb steht die Latenz als
benannte Konstante im Code und nicht versteckt in einer Rechnung.

**Offen und bewusst so:** Wie groß der Jitter real ist, muss gemessen werden.
Ein Versatz von wenigen ms verschiebt die Analysefenster; das Schlägerfenster
endet bei −3 ms, hat also wenig Rand. Falls der Jitter größer ausfällt, sind die
Fenster zu weiten oder der Impact aus dem Radarsignal nachzujustieren
(der Knack ist auch dort sichtbar).

## ADR-41 — Snapshot als echte Kopie, mit Deadline

Der Ring fasst 204,8 ms, das Analysefenster 160 ms. Nach dem Trigger müssen
erst +80 ms Nachlauf einlaufen, dann bleiben **~44,8 ms** zum Kopieren.
`dsp_task` wartet in 2-ms-Schritten auf den Nachlauf und kopiert dann per
`lm_ring_snapshot()` — ein echtes `memcpy`, kein Zeigertrick, weil der Sampler
weiterschreibt. Reicht die Zeit nicht, meldet der Snapshot einen Fehler und die
Messung ist **verloren, aber nicht falsch** (`snapshot_missed`).

Nach ADR-1 (Twiddle-Tabelle) liegt die Auswertung bei geschätzten 6–9 ms, die
Marge ist also groß. Der Boot-Banner in `app_main.c` misst sie auf echter
Hardware nach.

## ADR-42 — Core-Pinning: Messen auf Core 1, Netz auf Core 0

Eine lange Auswertung darf den WLAN-Stack nicht verhungern lassen (Overruns,
Disconnects), und WLAN-TX stört umgekehrt den ADC. `sampler`, `trigger` und
`dsp` laufen deshalb auf Core 1, `output` auf Core 0. Die Queues sind auf
`LM_SHOT_QUEUE_LEN` begrenzt: bei Überlauf wird verworfen und **gezählt**, nicht
blockiert und nicht gewachsen — sonst frisst der Betrieb ohne PC den Heap.

---

# Zweiter Review (26.07.2026) — ADR-43 bis ADR-50

> **Diese acht Einträge wurden nachgetragen.** Sie entstanden beim zweiten
> Review, wurden aber nur in den Quelldateien vermerkt und nie hier
> dokumentiert — acht Verweise zeigten ins Leere. Aufgefallen beim Abgleich
> „referenzierte gegen dokumentierte ADR-Nummern"; dieser Abgleich lohnt sich
> als wiederkehrende Prüfung.

## ADR-43 — Ringpuffer: Verfügbarkeit VOR *und* NACH dem Kopieren prüfen

Der schwerste Befund des zweiten Reviews. `lm_ring_snapshot()` prüfte die
Verfügbarkeit des Fensters nur einmal *vor* dem `memcpy` und meldete danach
Erfolg — auch wenn der Sampler das Fenster mitten im Kopieren überschrieben
hatte. Gemessen: **19.837 von 19.999 „erfolgreichen" Snapshots waren
zerrissen.** Das ist der schlimmste Fehlermodus für ein Messgerät: eine
plausibel aussehende Falschmessung statt eines Fehlers.

Behoben durch eine Nachprüfung nach dem Kopieren (seqlock-artig): Ist das
Fenster inzwischen aus dem Ring gelaufen, wird der Snapshot verworfen.
`total` ist `volatile`, weil `dsp_task` in einer Warteschleife auf Wachstum
pollt — ohne `volatile` zieht der Optimierer den Ladevorgang aus der Schleife
(mit `-flto` reproduzierbar) und sie hängt für immer.

Abgesichert durch `test_lm_ring_race.c` — vorher gab es in `host/tests/`
**keinen einzigen Test mit Nebenläufigkeit**, die zentrale Zusage war also
ungetestet. Gegenprobe gegen die alte Fassung: 19.304 zerrissene Fenster; mit
Fix: 0.

## ADR-44 — Trigger: der Hintergrund muss plausibel sein, nicht bloß der Warmlauf abgelaufen

Der Warmlauf (ADR-33) allein genügt nicht. Das I2S liefert nach dem Start
zunächst Nullen; ist `bg_rms` am Boden, liegt die Auslöseschwelle bei etwa
−60 dBFS, und der erste Block *echtes Raumrauschen* wird zum Phantom-Schuss —
direkt nach dem Einschalten, also genau dann, wenn man dem Gerät noch nicht
traut. Deshalb ist zusätzlich `bg_rms > bg_floor` Bedingung fürs Auslösen.
Ein NaN im Eingangssignal setzt jetzt `primed = 0` statt `bg_rms = 0`, sonst
wäre daraus dieselbe Falle geworden.

## ADR-45 — Ringkapazität muss eine Zweierpotenz sein

Die Slot-Abbildung ist `total % capacity`. Bei 40 kHz läuft ein 32-bit-`total`
nach knapp **30 Betriebsstunden** über. Nur wenn `capacity` eine Zweierpotenz
ist, gilt `2^32 mod capacity == 0` und die Abbildung bleibt über den Überlauf
hinweg konsistent — sonst liefert der Snapshot danach still falsche Daten.
`lm_ring_init()` lehnt andere Kapazitäten jetzt ab, statt sie zu akzeptieren
und nach 30 Stunden zu lügen.

## ADR-46 — JSON verweigert die Ausgabe bei nicht-endlichen Werten

`nan` und `inf` sind keine JSON-Zahlenliterale; jeder Parser auf der Gegenseite
bricht daran (verifiziert mit Pythons `json.loads`). Über den aktuellen
Analysepfad ist das nicht erreichbar — aber ein Serialisierer, der die
Ausgabegrenze des Systems bildet, darf sich nicht auf die Sauberkeit von fünf
vorgelagerten Modulen verlassen. `all_finite()` prüft alle Zahlenfelder, und im
Zweifel wird **nichts** ausgegeben statt etwas Kaputtes.

## ADR-47 — `sdkconfig.defaults`: die Choice setzen, nicht das abgeleitete Symbol

Dort stand `CONFIG_ESP_WIFI_TX_BUFFER_TYPE=0`. Das ist ein abgeleitetes
int-Symbol **ohne prompt** — `kconfgen` berechnet es aus der Choice neu und
überschreibt jede Vorgabe. Der Eintrag war also wirkungslos, und zwar
**stillschweigend**: ESP-IDF warnt bei nicht setzbaren Symbolen in
`sdkconfig.defaults` nicht (`warn_assign_undef` ist per Default aus). Richtig
ist `CONFIG_ESP_WIFI_STATIC_TX_BUFFER=y`. Außerdem wurde
`CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM` von 8 auf 16 gezogen — der IDF-Hilfetext
empfiehlt ausdrücklich mindestens so viele wie statische (Default 10).

**Lehre über den Einzelfall hinaus:** Eine Konfigurationszeile, die nichts tut,
sieht genauso aus wie eine, die wirkt. Beim ersten echten Build gehört ein Blick
in das erzeugte `sdkconfig`, nicht in die `.defaults`.

## ADR-48 — `clearerr()` in der Konsolenschleife

USB-Serial/JTAG liest per Default nicht-blockierend und liefert bei „keine
Daten" −1/`EWOULDBLOCK`. newlib setzt daraufhin `__SERR`; `__srefill` prüft
dieses Flag nicht, die Schleife funktioniert also dauerhaft
(quellenverifiziert). `clearerr()` ist reine Härtung: Käme je 0 statt −1, würde
newlib `__SEOF` setzen und die Konsole wäre **für immer tot** — ein Ausfall, den
man am Abschlagplatz als „Board hängt" fehldeutet.

## ADR-49 — Zielchip: S3 → C6 → S3

Zwischenzeitlich stand nur ein Seeed XIAO ESP32C6 zur Verfügung, und die
Firmware wurde darauf umgestellt. Nach der Recherche wurde das wieder
zurückgenommen (Fortsetzung in ADR-51). Die fünf Gründe gegen den C6:

| Problem | Wirkung |
|---|---|
| Keine Hardware-FPU (RV32IMAC) | 13–32 ms pro FFT statt ~0,4 ms → 0,3–0,7 s pro Schuss |
| Nur ein Anwendungskern | `xTaskCreatePinnedToCore` ignoriert `xCoreID` (ADR-50) |
| GPIO5/6/7 nicht auf dem Header | nur Test-Pads, zugleich Strapping-/JTAG-Pins |
| Errata **ADC-1477** (Rev. v0.0/v0.1) | untere **vier ADC-Bits fehlen**, „no workaround" |
| `esp-dsp` | Assembler nur für Xtensa und P4 → auf dem C6 kein Vorteil |

Ein Raspberry Pi Zero 2 wurde ebenfalls erwogen und an einem harten Blocker
verworfen: **kein ADC vorhanden.** Er bleibt für Phase 3 interessant
(Kameraschnittstelle) — `shotdsp` und `lmcore` würden dort ohne Portierung
laufen, weil sie plattformunabhängig und host-getestet sind. Genau dafür wurde
der Schnitt so gelegt.

## ADR-50 — Core-Pinning ist auf dem C6 wirkungslos

`CONFIG_FREERTOS_UNICORE` ist dort fest aktiviert, und
`xTaskCreatePinnedToCore` ignoriert das `xCoreID`-Argument
**stillschweigend** (so dokumentiert in der IDF-FreeRTOS-Referenz für esp32c6).
Der Code läuft, tut aber nichts — die Trennung von Messen und Senden hätte über
Prioritäten und zeitliche Staffelung gelöst werden müssen. Auf dem S3 wirkt das
Pinning wieder (ADR-42), was mit ein Grund für die Rückkehr war.

---

# Board-Festlegung und Frame-Culling (26.07.2026) — ADR-51 bis ADR-54

## ADR-51 — Waveshare ESP32-S3-Zero, Pinbelegung aus dem Schaltplan

Das Board ist ein **Waveshare ESP32-S3-Zero** (ESP32-S3FH4R2, 4 MB Flash +
2 MB Quad-PSRAM, 23,5 × 18 mm, USB-C onboard). Händlertitel wie „ESP32-S3 Mini"
sind mehrdeutig — Waveshare verkauft unter derselben Beschreibung auch den
**ESP32-S3-Tiny**, der *keinen* USB-Anschluss hat und ein Adapterboard braucht.

Die Belegung ist aus dem **offiziellen Schaltplan** übernommen
(`files.waveshare.com/wiki/ESP32-S3-Zero/ESP32-S3-Zero-Sch.pdf`), nicht aus
einem Pinout-Bild abgelesen. Das war nötig, weil die Quellen sich widersprechen:
Espressifs eigene Arduino-Variante `waveshare_esp32_s3_zero` listet
`D12..D16 = GPIO37..33` als Header-Pins, während Waveshare schreibt, GPIO33–37
seien nicht herausgeführt. Der Schaltplan entscheidet die Frage: Die Netze
`IO33`–`IO37` liegen dort nicht auf der Stiftleiste. **Wer sich auf das
Variant-File verlässt, lötet auf Pins, die es nicht gibt.**

Aus dem Schaltplan gesichert:

- Hauptleiste `P15`, 18 Pins, durchkontaktiert, Reihenabstand **15,24 mm**
  (= 6 Rastermaße, damit steckbrettfähig): links `5V, GND, 3V3, GPIO1..GPIO6`,
  rechts `TX(GPIO43), RX(GPIO44), GPIO13..GPIO7`.
- **GPIO1–GPIO13 sind komplett auf der Hauptleiste** — damit auch alle zehn
  ADC1-Kanäle (GPIO1–10).
- Nur Lötpads, keine Bohrungen: GPIO14–18 (Unterkante), GPIO38–42 + GPIO45
  (Rückseite). Waveshares FAQ bestätigt das ausdrücklich.
- `GPIO21` = WS2812-RGB-LED, `GPIO0` = nur BOOT-Taster, `GPIO19/20` = USB.
- **`5V` ist direkt VBUS**, ohne Schottky-Diode. Das ist besser als beim XIAO
  C6 (dort nur 4,4–4,7 V), hat aber eine Kehrseite: Wer extern über `5V`
  einspeist, **während USB steckt**, treibt Strom in den Host zurück. Nie
  beides gleichzeitig.
- `3V3` ist der Ausgang eines ME6217C33M5G-LDO, kein Buck-Wandler.

## ADR-52 — I2S auf die ADC2-Pins legen

Der ursprüngliche Plan hatte ADC auf GPIO1 und I2S auf GPIO5/6/7. GPIO5/6/7
sind aber `ADC1_CH4/5/6`. Da **ADC1 die einzige nutzbare Einheit ist** (Errata
ADC-183: ADC2 ist auf dem S3 im DMA-Modus defekt), hätte das drei von zehn
brauchbaren Analogkanälen für drei Digitalsignale verbraucht — Kanäle, die für
eine I/Q-Erweiterung (ADR-16) gebraucht werden.

Jetzt: **ADC auf GPIO1** (`ADC1_CH0`), **I2S auf GPIO11/12/13**
(`ADC2_CH0/1/2` — für uns ohnehin wertlos).

Zwei Gewinne, kein Preis:

1. Alle zehn ADC1-Kanäle bleiben frei.
2. Die I2S-Pins liegen auf der **gegenüberliegenden Reihe**, 15,24 mm vom
   Analogeingang entfernt, mit `3V3` und `GND` als Nachbarn des Analogpins statt
   schnellen Flanken. `SCK` taktet mit ~1 MHz; räumlicher Abstand ist die
   billigste Übersprechdämpfung, die zu haben ist — und die einzige, die man
   nachträglich nicht mehr bekommt.

## ADR-53 — Die Barrierefreiheit des Ringpuffers ist eine Bedingung, keine Chip-Eigenschaft

ADR-43 begründet, warum `volatile` ohne Speicherbarrieren genügt: ein
ausgerichteter 32-bit-Zugriff ist atomar, **und Schreiber und Leser laufen auf
demselben Kern**. Der zweite Teil stand als „auf dem C6 gibt es nur einen Kern"
im Code — eine Chip-Eigenschaft. Mit der Rückkehr zum S3 (`LM_CORE_DSP = 1`,
zwei Kerne) wurde daraus stillschweigend eine **Annahme über das Task-Layout**.

Sie hält weiterhin, weil `sampler_task`, `trigger_task` und `dsp_task` alle auf
`LM_CORE_DSP` gepinnt sind. Aber sie hält nur deshalb. Wer sie trennt, braucht
Release-/Acquire-Barrieren: Der Xtensa LX7 ordnet Stores über Kerne hinweg
nicht, `total` könnte also vor den Daten sichtbar werden, auf die es zeigt — der
Leser hielte ungeschriebene Samples für gültig. Wieder ein Fehler, der Erfolg
meldet statt zu scheitern.

Festgehalten an drei Stellen: in `lm_ring.h` beim Feld selbst, in `app_main.c`
über den `xTaskCreatePinnedToCore`-Aufrufen und hier. Eine Compilezeit-Prüfung
gibt es nicht, weil beide Tasks dasselbe Makro benutzen — der Kommentar ist die
Absicherung, und deswegen steht er dort, wo man ihn ändern müsste.

## ADR-54 — Frame-Culling: nur die Frames rechnen, die verwendet werden

`sg_compute()` rechnete **alle** Frames des Puffers: bei 160 ms Analysefenster
und Hop 256 sind das 22. Der Analyzer verwendet aber nur die Frames, die
**vollständig** in ein Messfenster fallen (ADR-5) — gemessen **8** (5 Schläger,
3 Ball). **14 von 22 FFTs waren reine Heizung.**

Ein zusammenhängender Bereich hätte nicht genügt: Zwischen Schläger- (bis
−3 ms) und Ballfenster (ab 0 ms) liegt eine Lücke, die zusammen mit der
Framebreite von 25,6 ms vier weitere Frames unbrauchbar macht. Die Auswahl ist
deshalb eine Liste von Frame-Indizes, nicht ein Intervall.

**Umsetzung.** `sg_params_t` bekommt eine optionale Frame-Auswahl,
`sg_spectrogram_t` trägt die Rückabbildung `frame_idx`. Entscheidend ist, dass
`sg_frame_time_ms()`/`sg_frame_start_ms()` die Auflösung intern machen: Der
Analyzer arbeitet weiter mit Zeilenindizes und bekommt automatisch die richtige
Zeit. Ohne das hätte jede Zeitberechnung im Analyzer den Offset addieren müssen
— und die eine Stelle, die es vergisst, verschiebt die Regression um 6,4 ms pro
Frame, ohne dass ein Wert unplausibel aussieht.

Zwei Vorkehrungen gegen genau die Fehler, die diese Optimierung gefährlich
machen:

1. **Die Fensterbedingung existiert nur einmal.** `frame_in_window()` wird von
   der Vorauswahl *und* von `collect_window()` benutzt. Zwei Kopien derselben
   Ungleichung, die auseinanderdriften, wären der wahrscheinlichste Weg, hier
   still Stützstellen zu verlieren. Der Test hält fest:
   `fft_frames == club_frames + ball_frames`.
2. **Abschneiden ist verboten.** `select_frames()` gibt die Zahl der *passenden*
   Frames zurück, auch wenn nur `max_frames` geschrieben wurden; der Aufrufer
   scheitert dann hart. Würde die Auswahl stumm gekappt, verlöre man das
   Ballfenster (es liegt am Ende) und ein guter Schuss käme als `no_ball_peak`
   heraus. Eine gesetzte, aber leere Auswahl ist ebenfalls ein Fehler und nicht
   „dann eben alles".

**Was es bringt** — gemessen, nicht geschätzt:

| Puffer | vorher | jetzt |
|---|---|---|
| Spektrogramm `mag` | 59.508 B | 22.572 B |
| `cplx` + `win` + `twiddle` | 16.384 B | 16.384 B |
| `peak_scratch` | 2.052 B | 2.052 B |
| `t/v/snr/bin/frame_sel` | 580 B | 220 B |
| Snapshot (float) | 32.768 B | 25.600 B |
| ADC-Ring (uint16) | 16.384 B | 16.384 B |
| **Summe** | **124,7 KiB** | **81,3 KiB** |

**43,4 KiB gespart (35 %)**, und die Rechenzeit sinkt auf 8/22 ≈ 36 % — auf dem
S3 unkritisch, aber es ist der Unterschied zwischen „knapp" und „komfortabel",
wenn WLAN, MQTT und BLE dazukommen.

Zwei Nebenbefunde, die dabei mit erledigt wurden:

- **`LM_SG_MAX_FRAMES` ist jetzt eine Formel** aus den Fenstergrenzen, keine
  gepflegte 29. Die Grenzen sind TUNING-Werte; eine feste Zahl wäre beim ersten
  Nachziehen am Abschlagplatz zu klein geworden, und dann meldet `shot_analyze`
  `SHOT_REJ_SPECTROGRAM` statt zu messen.
- **Der Snapshot-Puffer war mit `LM_RING_SAMPLES` dimensioniert** (8192), obwohl
  nur `pre + post` = 6400 gebraucht werden. Der Ring ist absichtlich größer als
  das Fenster — das ist die Kopierreserve aus ADR-41 und kein Grund, den
  Snapshot mitzuvergrößern. Zusätzlich rechnete `dsp_task` `pre`/`post` per
  Float nach, während der Puffer separat dimensioniert war: zwei Rechenwege für
  dieselbe Größe. Jetzt beide aus `LM_WINDOW_PRE_SAMPLES`/`_POST_SAMPLES`, plus
  ein `_Static_assert` gegen die Ringgröße.

---

# Dritter Review (26.07.2026, abends) — ADR-55 und ADR-56

## ADR-55 — Impact-Position aus der Trigger-Position, nicht aus einer Pauschal-Latenz

Der schwerste Befund dieses Durchgangs, und er lag im Zusammenspiel zweier
korrekter Bausteine. `lm_trigger_feed()` liefert die Trigger-Position im
Mikrofonstrom auf ein RMS-Sub-Block-Zentrum genau (±1 ms, host-getestet).
`trigger_task` hat diesen Wert entgegengenommen — **und ignoriert**: Die
Impact-Position im Ring wurde als „aktueller Ring-Stand minus fixe 4 ms"
geschätzt, gemessen also vom *Blockende*.

Der Impact kann aber irgendwo im 256-Sample-Block liegen. Bei 16 kHz sind das
**bis zu 16 ms Fehler, je nachdem wo im Block er fällt** — echter Jitter, kein
konstanter Offset, den man wegkalibrieren könnte. Zur Einordnung: Das
Schlägerfenster endet 3 ms vor dem Impact. Ein um 12 ms zu spät gesetzter
Impact schiebt Schlägerenergie ins Ballfenster; ein zu früher kostet
Ball-Stützstellen. Das ist exakt das Symptom „`club_frames` schwankt von Schlag
zu Schlag", das als offene Bring-up-Sorge dokumentiert war — ein Teil davon
war schlicht dieser weggeworfene Messwert.

Jetzt: `behind = lm_trigger_elapsed() − pos` (neuer Accessor, beide auf
derselben Zeitachse — der Test hält das fest) wird in ADC-Samples umgerechnet
und zusätzlich zur Restlatenz abgezogen. `TRIGGER_LATENCY_MS` bedeutet damit
etwas anderes als vorher: nur noch Schalllaufzeit + I2S-DMA-Pufferung (2 ms
statt 4, TUNING), nicht mehr „irgendwas mit Block".

Restfehler: Sub-Block-Raster (±1 ms), Uhren-Drift zwischen Mikrofon- und
ADC-Takt (unabhängige Clocks, über die kurze Blockdauer vernachlässigbar) und
die Restlatenz selbst. Aus bis zu 16 ms Jitter werden ~±1–2 ms.

## ADR-56 — Härtung der IDF-Anbindung (die offenen Punkte aus dem zweiten Review)

Sechs dokumentierte Punkte aus `STATUS.md`, jetzt umgesetzt statt nur notiert:

1. **`i2s_channel_read`: 1000 statt `portMAX_DELAY`.** Der Parameter heißt
   `timeout_ms` — Millisekunden, keine Ticks. `portMAX_DELAY` (0xFFFFFFFF)
   läuft in der internen `pdMS_TO_TICKS`-Umrechnung über: ~71 Minuten statt
   unendlich. 1000 ms genügen: bei 16 kHz kommt ein Block alle 16 ms; ein
   Timeout heißt „I2S ist tot".
2. **`adc_continuous_read`: `ADC_MAX_DELAY` statt `portMAX_DELAY`.** Gleicher
   Parameter-Typ; `ADC_MAX_DELAY` ist der dokumentierte Sonderwert für
   „unbegrenzt". Dass `portMAX_DELAY` denselben Zahlenwert hat, ist ein
   Implementierungsdetail, auf das man nicht baut.
3. **`lm_stats_t`-Felder sind `_Atomic uint32_t`.** Drei Tasks schreiben die
   Zähler (`queue_dropped` hat sogar zwei Schreiber), und ein unterbrochenes
   `++` verliert Zählungen — ausgerechnet in den Diagnosezahlen, mit denen am
   Aufbau Trigger-Schwellen bewertet werden. 32-bit-Atomics sind auf Xtensa
   und dem Host lock-frei. `lm_stats_reset()` setzt feldweise statt `memset`
   (memset auf Atomics umgeht die Atomik).
4. **`debug_mode`/`mock_requested` sind `volatile`.** Geschrieben von
   `output_task`, gelesen in Endlosschleifen anderer Tasks — ohne `volatile`
   darf LTO den Ladevorgang aus der Schleife ziehen (derselbe Effekt wie in
   ADR-43 beim Ringpuffer), und der Sampler sähe eine Mock-Anforderung nie.
5. **`xTaskCreatePinnedToCore`-Rückgabewerte werden geprüft.** Scheitert eine
   Anlage, bricht der Boot mit klarer Meldung ab statt „gebootet, aber ohne
   DSP-Task" weiterzulaufen — ein Zustand, dessen einziges Symptom ewiges
   Schweigen gewesen wäre.
6. **Mock-Pacing exakt.** `(256·1000)/40000` ist Integer-Division: 6 statt
   6,4 ms, der Mock lief 6,7 % zu schnell — für ein *Frequenz*messgerät ein
   6,7-%-Skalenfehler im einzigen Betriebsmodus, der vor der Hardware existiert.
   Jetzt ein Zehntel-ms-Fehlerakkumulator mit `vTaskDelayUntil`: die Tick-Folge
   6,6,7,6,7 ergibt exakt 32 ms pro 5 Blöcke.

Dazu aus demselben Durchgang: Das Mock-Mikrofon bekam eine **eigene cfg-Kopie
mit der Mikrofonrate** — `mock_fill_mic` leitet die Zeit pro Sample aus
`cfg->sample_rate_hz` ab, und mit der ADC-Rate (40 kHz) im Feld dauerte der
Klick 7,5 statt 3 ms, konsumiert mit 16 kHz. Der Host-Test hatte das nie
gesehen, weil er beide Kanäle mit derselben Rate fährt — der Fehler existierte
nur in der Firmware-Verdrahtung. Und das `mock`-Kommando antwortet im
Hardware-Build jetzt ehrlich („nur im MOCK_ADC-Build"), statt einen Schuss zu
versprechen, den niemand auslöst.

---

# Bring-up-Werkzeuge (26.07.2026, nachts) — ADR-57 bis ADR-60

## ADR-57 — `rec` + Host-Replay: jeder echte Schlag wird ein Testfixture

Die Architektur „DSP host-lauffähig" hatte einen ungenutzten Trumpf: Es fehlte
nur das Bindeglied, um **echte** Aufzeichnungen durch exakt denselben
Algorithmus zu schicken. Jetzt:

1. **`rec`** (Konsole) kopiert den Ring-Inhalt (8192 Roh-ADC-Codes, 204,8 ms)
   und dumpt ihn als Hex-Zeilen. Die Kopierlogik ist `lm_ring_dump()` in
   lmcore (host-getestet): chronologisch, mit `torn_head`-Angabe, wie viele
   der ältesten Samples der weiterlaufende Sampler während der Kopie
   überschrieben haben kann. Anders als `lm_ring_snapshot` schlägt der Dump
   bei Nebenläufigkeit bewusst NICHT fehl — ein Diagnosewerkzeug, das
   praktisch nie gelingt, wäre nutzlos; die Messung selbst bleibt bei der
   harten Nachprüfung (ADR-43). Eigener 16-KiB-Puffer: Der Dump über die
   Konsole dauert länger, als der Ring lebt (204,8 ms), ohne Kopie wäre fast
   alles zerrissen. Nach den −43 KiB aus ADR-54 gut bezahlbar.
2. **`host/tools/rec_extract.py`** zieht den Dump aus dem Terminal-Log,
   prüft Vollständigkeit (halbe Dumps durch abgerissenes USB fliegen auf,
   statt leise kürzere Daten zu liefern) und schneidet `torn_head` ab.
3. **`lm_replay`** (Host-CLI) wertet die Datei mit der EXAKTEN
   Firmware-Kette aus — Fensternormierung wie `lm_ring_snapshot`, dann
   `shot_analyze`, Ausgabe als dieselbe JSON-Zeile. Weil der `rec`-Dump nicht
   weiß, wo der Schuss lag, gibt es `--scan`: Impact-Kandidaten im
   1-ms-Raster; dank Frame-Culling (ADR-54) kostet jeder Kandidat nur ~8
   FFTs. Verifiziert: Der Scan findet einen Mock-Impact auf 1 ms genau.

Damit beantworten sich drei offene Bring-up-Fragen aus echten Aufzeichnungen
statt aus Flash-Zyklen: das reale Chirp-Profil, `LM_PEAK_ABS_MIN_MAG` gegen
den echten Rauschteppich, und jede Tuning-Iteration läuft in Sekunden am Host.
Das geplante `dump`-Spektrogramm (Schritt 8) ist damit fast obsolet — Replay
kann alles, was das Spektrogramm-Bild kann, plus Regression.

## ADR-58 — Laufzeit-Tuning über Queues, nicht über geteilte Configs

`set <name> <wert>` auf der Konsole ändert die aktiven Tuning-Werte ohne
Reflash — am Abschlagplatz der Unterschied zwischen einem Nachmittag und einer
halben Stunde. Zwei Entscheidungen darin:

1. **Tabelle, Grenzen und Konsistenzprüfung liegen in lmcore** (`lm_tune`,
   host-getestet), nicht in der Konsole. Die Prüfungen decken dieselben
   Invarianten ab wie `test_config_bridge` für die Compile-Zeit-Werte:
   Fensterüberlappung, Frame-Budget (ADR-54 — sonst baut man sich per `set`
   einen Zustand, den der Analyzer nur noch mit `SHOT_REJ_SPECTROGRAM`
   beantwortet, ohne dass man den Zusammenhang sieht), Suchband-Ordnung.
   Abgelehnte Änderungen lassen die Config **unverändert** — keine halben
   Zustände.
2. **Zustellung über FreeRTOS-Queues** (`g_tune_dsp_queue`,
   `g_tune_trig_queue`), nicht per direktem Schreiben: Die Konsole läuft auf
   Core 0, die Zieltasks auf Core 1, und Cross-Core-Schreiben ohne Barrieren
   könnte eine halb geschriebene Config sichtbar machen — dieselbe Falle wie
   in ADR-53. Die Zieltasks übernehmen zwischen zwei Blöcken/Schüssen; über
   einen `shot_analyze`-Lauf ist die Config damit garantiert konstant.

Die Änderungen gelten bis zum Reboot. Bewährte Werte gehören danach in
`shot_tuning.h` — die Datei bleibt die einzige dauerhafte Quelle (ADR-8).

## ADR-59 — Diagnose: Totmann-Zähler, Auswertungsdauer, `last`, Watermarks

Vier kleine Dinge mit gemeinsamem Motiv — Ausfälle sichtbar machen, die
bisher still waren:

- **`samples` im stats-JSON** (= `lm_ring_total`): Der Sampler blockiert bei
  totem ADC still auf `ADC_MAX_DELAY`; steht der Zähler zwischen zwei
  `stats`-Aufrufen, ist die Erfassung tot. Vorher war dieser Ausfall
  unsichtbar.
- **`analyze_last_us` / `analyze_max_us`**: Die Deadline-Frage aus ADR-41
  (bleibt die Kopier-Marge?) beantwortet sich per `stats` statt per
  Debug-Log.
- **`last`**: die letzten 4 Ergebnisse erneut ausgeben. USB-Serial/JTAG
  verwirft Ausgaben, wenn kein PC lauscht — ohne diesen Puffer wäre ein
  Schuss ohne offenes Terminal weg (bis MQTT das in Schritt 6 richtig löst).
- **Stack-Watermarks** bei `stats` als Kommentarzeile: die 4096/8192-Stacks
  aus `app_main` sind geraten; hier steht, wie viel wirklich übrig ist.

## ADR-60 — Der echte IDF-Build läuft ohne Hardware (Docker + CI)

`idf.py build` braucht kein Board — nur die Toolchain. Mit
`espressif/idf:release-v5.2` als Container baut die Firmware vollständig
(esp32s3, beide Betriebsarten). Ergebnis des ersten echten Builds: **die
gesamte IDF-Anbindung kompiliert und linkt auf Anhieb** — die als „nur
syntaxgeprüft" geführte Lücke ist geschlossen; die Stubs und die zwei
API-Reviews haben sich damit als belastbar erwiesen.

Ein Befund kam trotzdem heraus, und zwar VOR dem ersten Build, beim Lesen der
Build-Verdrahtung: **die dokumentierte Mock-Aktivierung `idf.py build
-DLM_MOCK_ADC=1` war wirkungslos.** Das setzt nur eine CMake-Variable; ohne
Weiterleitung als Compile-Definition fiel `config.h` still auf den
Hardware-Pfad zurück. Genau diese Anleitung stand in README und bedienung.md
— der erste Bring-up-Schritt („Mock flashen, JSON sehen") hätte rätselhaft
geschwiegen. Gefixt in `firmware/main/CMakeLists.txt`; der Mock-Build
verifiziert das Define jetzt in `compile_commands.json`.

Dazu CI (GitHub Actions): Host-Tests + Sanitizer + IDF-Build in beiden
Betriebsarten bei jedem Push — eine kaputte Anbindung fällt ab jetzt beim
Push auf, nicht erst am Gerät. Das Repo hat seit heute ein privates Remote
(`xerxesxe/launch-monitor`); vorher war es rein lokal, ein Plattendefekt
hätte alles gekostet.

---

# Bring-up am echten Gerät (28.07.2026)

## ADR-61 — Erster Kontakt mit Hardware: vier Befunde

Erster Kontakt mit Hardware: Waveshare ESP32-S3-Zero, MAC `3c:0f:02:e4:4a:a8`.
Der Chip meldet sich als **ESP32-S3 (QFN56) rev v0.2, Dual Core, 240 MHz,
4 MB Embedded Flash (XMC), 2 MB Embedded PSRAM (AP_3v3), USB-Serial/JTAG** —
exakt die Annahmen aus ADR-51.

### Was auf Anhieb lief

Die Firmware bootete beim ersten Versuch, alle vier Tasks starteten, das
`status`-JSON kam. **Block A ist bestanden**: der Mock-Schuss läuft durch die
komplette Kette bis zum JSON.

Gemessen statt geschätzt:

| Größe | Erwartung | **gemessen** |
|---|---|---|
| Ballgeschwindigkeit (Wahrheit 60,0) | ±0,5 % | **60,06** (+0,1 %) |
| Schlägergeschw. (Wahrheit 42,0) | ±2 % | **41,81** (−0,45 %) |
| Reproduzierbarkeit über Schüsse | — | **±0,01 m/s** |
| Sampler-Rate über 100 s | 40.000 Hz | **39.923 Hz** (−0,2 ‰) |
| Frames pro Auswertung | 8 | **8** (5 Schläger + 3 Ball) |
| Heap frei nach Task-Start | — | 262.972 B, größter Block 196.608 B |
| Stack frei (min) | — | sampler 2232 · trigger 2012 · dsp 6224 · output 1652 B |

Die Sampler-Rate bestätigt den Fehlerakkumulator aus ADR-56 (naiv wären es
6,7 % Abweichung gewesen, gemessen sind 0,02 %). Die Diagnosewerte des
Analyzers bestätigen die Physik: `club_slope +0,037` (beschleunigt),
`ball_slope −0,017` (verzögert — der Luftwiderstand aus ADR-6), Fit-Güte
0,99 / 1,00.

### Befund 1: Die Laufzeit war um Faktor 5 unterschätzt

`analyze_last_us` meldet **13,2 ms**, geschätzt waren 2–3 ms (ADR-54). Das
sind ~1,65 ms pro Frame statt der angenommenen ~0,4 ms für die reine FFT.

**Unkritisch, aber wichtig zu wissen:** Die Kopier-Deadline aus ADR-41 liegt
bei 44,8 ms, und `snapshot_missed` blieb über alle Läufe 0. Die Marge ist mit
3,4× immer noch komfortabel. Trotzdem war die Schätzung falsch, und die
wahrscheinlichsten Kostenträger sind bekannt: **513 `sqrtf()` pro Frame** für
die Magnitude plus `log10f()` in der Peak-Suche — beides Bibliotheksaufrufe,
keine FPU-Einzelbefehle. Wer Laufzeit braucht, rechnet zuerst auf
Magnitude-QUADRATEN weiter (Median und Peak-Suche sind monoton, es ändert
sich nur der dB-Faktor) — das spart die Wurzeln ganz. Danach erst `esp-dsp`
(ADR-15).

Verifiziert wurde außerdem, dass die Konfiguration wirklich ankommt — genau
die Prüfung, die ADR-47 fordert: im **erzeugten** `sdkconfig` stehen
`CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=240` und `CONFIG_COMPILER_OPTIMIZATION_PERF`.
Die 13,2 ms sind also die Zahl bei voller Leistung.

### Befund 2: Der Mock-Trigger zündete nie — zwei Zeitbasen, die auseinanderlaufen

`triggers` blieb hartnäckig **0**: Der Sampler legte den Impact, der Trigger
sah ihn nie. Ursache war ein Zusammenspiel, das kein Host-Test abbilden kann:

- `sampler_task` zählt **driftfrei** (`vTaskDelayUntil`, ADR-56).
- `trigger_task` führte einen **eigenen** Mock-Zähler und wartete mit
  `vTaskDelay` — das ist relativ, die Verarbeitungszeit kommt oben drauf.
  Er lief damit systematisch nach (~1 %).
- Der Sampler stellt `g_mock_impact_pos` aber schon **80 ms** nach dem Impact
  wieder auf „kein Schuss".

Nach einer Minute Laufzeit war aus 1 % ein Rückstand von mehreren hundert
Millisekunden geworden — das Fenster war längst zu, wenn der Trigger-Zähler
den Impact-Punkt erreichte. Der Klick wurde nie erzeugt.

**Fix:** Der Mikrofon-Mock führt keine eigene Zeit mehr, sondern leitet seine
Position aus `lm_ring_total()` ab — der gemeinsamen Referenz beider Kanäle.
Damit ist der Strom per Konstruktion synchron, egal wie die Tasks jittern.

**Lehre:** Zwei Uhren, die dasselbe Ereignis beschreiben sollen, sind ein
Fehler, kein Implementierungsdetail. Wenn es eine gemeinsame Referenz gibt
(hier der Ring), muss alles daraus abgeleitet werden.

### Befund 3: „jetzt" bedeutet in den beiden Betriebsarten Verschiedenes

Nach dem Trigger-Fix maß das Gerät den Schläger reproduzierbar **2,1 % zu
langsam** (41,10 statt 42,0) — reproduzierbar auf 0,01 m/s, also ein
systematischer Offset, kein Rauschen.

Ursache: `impact_pos_in_ring()` nahm `lm_ring_total()` als „Ende des gerade
verarbeiteten Mikrofonblocks". Das stimmt für die Hardware, weil
`i2s_channel_read` **blockiert**, bis der Block vollständig ist. Im
Mock-Betrieb erzeugt `mock_fill_mic` den Block aber sofort — er liegt relativ
zum Ring in der **Zukunft**. Der Impact landete dadurch einen ganzen Block
(640 ADC-Samples = 16 ms) zu früh, und in diesen 16 ms legt der Schlägerkopf
1,2 m/s zu.

**Fix:** Das Blockende ist jetzt ein Parameter statt einer Annahme; jede
Betriebsart übergibt, was bei ihr wirklich das Blockende ist. Ergebnis:
−2,1 % → **−0,45 %**. Der Rest entspricht exakt `TRIGGER_LATENCY_MS` = 2 ms,
die im Mock gar nicht gelten (sie modellieren Schalllaufzeit und DMA-Puffer)
— am realen Aufbau ist genau das der zu kalibrierende Wert.

### Befund 4: Das eigene Werkzeug bootete das Board bei jeder Abfrage

`stats` zeigte immer `triggers: 0` — auch nach erfolgreichen Schüssen. Grund
war nicht die Firmware, sondern `lm_console.py`: **pyserial setzt beim Öffnen
eines Ports DTR/RTS aktiv, und das USB-Serial/JTAG des S3 macht daraus einen
Hardware-Reset** (denselben Weg nutzt esptool: „resetting via RTS pin"). Jede
Diagnose-Abfrage bootete also das Board und nullte damit die Zähler, die sie
abfragen sollte.

Auffällig wurde es erst am Zeitstempel: `ts=405` bei `samples=8192` — das
Board war 0,4 s alt, obwohl es seit Minuten lief. **Ohne diesen Quercheck
hätte die Spur zu einem Firmware-Fehler geführt, den es nicht gibt.**
Gefixt (`dtr=False`/`rts=False` vor `open()`), und die Regel daraus: Bei
Diagnosewerten immer prüfen, ob der Zeitstempel zur erwarteten Laufzeit passt.

### Offen: `rec` ist so noch nicht feldtauglich

Der Dump-Weg funktioniert vollständig — Gerät → `rec` → `rec_extract.py` →
`lm_replay` liefert aus echten Gerätedaten
`ball 59,79 · club 42,36 · smash 1,41` (Wahrheit 60,0 / 42,0), mit 33 von 45
gültigen Impact-Kandidaten im Scan.

Aber: `rec` dumpt den **Live-Ring**, und der hält nur 204,8 ms. Beim ersten
Versuch mit 350 ms Verzögerung war der Schuss bereits herausgelaufen — der
Replay fand korrekt nichts. Am Abschlagplatz kann niemand schlagen und
innerhalb von 200 ms `rec` tippen.

**Nächster Schritt:** `rec` muss das Fenster des **letzten Schusses** dumpen
statt des Live-Rings. `dsp_task` hat dieses Fenster ohnehin schon; es fehlt
nur eine Rohkopie (6400 × uint16 = 12,8 KB, bei 192 KB freiem Block
unkritisch). Dann ist der Ablauf: schlagen, in Ruhe `rec` tippen, am Host
auswerten.

---

## ADR-62 — Block B: Mikrofon und echter ADC am Gerät verifiziert (29.07.2026)

INMP441 auf dem Steckbrett (I2S WS/SCK/SD auf GPIO11/12/13, L/R an GND),
Hardware-Firmware (`LM_MOCK_ADC=0`), 45 s Klatsch-Test:

```
triggers: 15 · rejects: 15 · no_ball: 15 · snapshot_missed: 0
```

**15 von 15 Klatschern erkannt**, jeder löste eine vollständige Auswertung aus,
jede endete korrekt mit `no_ball_peak`. Damit sind verifiziert: I2S-Anbindung
und Slot-Konfiguration (Philips, 24 bit in 32-bit-Slots — die Annahme aus dem
zweiten Review), die Trigger-Logik unter realem Raumschall (kein Phantom-Trigger
in 45 s, keine Doppelauslösung), `adc_continuous` per DMA (`samples` wächst
kontinuierlich) und der Snapshot unter Last.

Zwei Beobachtungen, die mehr wert sind als der Test selbst:

**Die Auswertung dauert auf echten Daten 9,75–9,86 ms** (±1 %), im Mock waren
es 13,2 ms. Plausibel: Im Rauschen findet die Peak-Suche nichts, was den
teuren Interpolations- und Regressionspfad auslöst. Die Deadline aus ADR-41
hat damit 4,5× Marge.

**Null Phantom-Schüsse, obwohl der Analogeingang frei in der Luft hing.** Ein
offener ADC-Pin fängt normalerweise Störungen ein; 15 Auswertungen ergaben
`club_frames: 0, ball_frames: 0`. Das ist der absolute Energieboden aus
ADR-7b, der genau gegen diesen Fall eingebaut wurde — hier erstmals an echter
Hardware bestätigt, und zwar unter ungünstigeren Bedingungen als im Betrieb.

## ADR-63 — Block C/D verdrahtet: das Datenblatt korrigiert drei Angaben (29.07.2026)

Radar und Verstärker sind aufgebaut. Auf dem Weg dahin hat das
**Original-Datenblatt** (InnoSenT IPM-165, das CDM324 ist ein Klon davon)
drei Angaben widerlegt — zwei davon in `hardware-aufbau.md`, eine in der
Händler-Produktbeschreibung.

### Die drei Korrekturen

| Punkt | vorher angenommen | **laut Datenblatt** |
|---|---|---|
| Pinbelegung | „V+, GND, IF" (IF am Rand) | **Pin 1 VCC · Pin 2 IF1 · Pin 3 GND** — das Signal liegt in der **Mitte** |
| Versorgung | 5,5 V (Händlerangabe) | **4,75 / 5,00 / 5,25 V** (min/typ/max) — 5,5 V läge **über dem Maximum** |
| MAX9814-Gain | 60 dB (meine Empfehlung im Chat) | **40 dB** — das IF-Rauschen allein liegt bei 116 mV, Nutzsignale bei 563–1819 mVpp |

Die Gain-Empfehlung war der gefährlichste Irrtum: Ich hatte µV-Signale
angenommen und deshalb die höchste Stufe empfohlen. Tatsächlich ist das
IF-Signal drei Größenordnungen stärker — mit 60 dB wäre alles gesättigt
gewesen, und die Diagnose hätte auf `harmonic`-Rejects gezeigt, ohne dass die
Ursache offensichtlich gewesen wäre.

**Lehre:** Bei Klon-Modulen immer das Datenblatt des Originals ziehen. Die
Händlerbeschreibung nannte 5,5 V — wer danach baut, betreibt das Modul über
seiner Maximalspannung.

### Filter ohne Serienwiderstand

Der geplante RC-Filter (4,7 Ω) hätte bei 40 mA Radarstrom 0,19 V geschluckt;
zusammen mit realem USB-VBUS (4,85–5,05 V) wäre das Modul unter seine
Mindestspannung von 4,75 V gefallen. 1 Ω wäre richtig gewesen, war aber nicht
vorhanden (kleinster Wert im Sortiment: 22 Ω → 0,88 V Abfall, unbrauchbar).

**Entscheidung: Widerstand weglassen, nur 330 µF Puffer.** Ein unterversorgtes
Radar ist ein sicherer Fehler, fehlende Filterung nur ein möglicher. Die
Zuleitungen haben ohnehin einige Zehntel Ohm, mit denen der Elko
zusammenarbeitet. Nachrüstbar in zwei Minuten, falls das Spektrum Störlinien
zeigt.

### Verifikation ohne Multimeter: der ADC misst sich selbst

Statt den MAX9814-Arbeitspunkt am Multimeter zu prüfen, liefert `rec` die
ADC-Rohwerte — und damit dieselbe Aussage, nur genauer:

```
Mittelwert 1725 (= 1,39 V) · Std-Abw 38 Codes (= 31 mV) · Min/Max 1413/1975
```

**Arbeitspunkt mittig, weit von 0/4095, und es rauscht.** Ein toter oder
falsch verdrahteter Verstärker läge auf einer flachen Linie; die 31 mV
Rauschen belegen, dass verstärktes Signal ankommt. Die Abweichung von den
erwarteten 1,25 V (=1551) geht auf die bekannte ADC-Nichtlinearität bei 12 dB
Dämpfung zurück — unkritisch, weil die Firmware mit dem gemessenen
Fenster-Mittelwert arbeitet statt mit festem Offset (ADR-32).

Das ist ein Nebennutzen des `rec`-Werkzeugs (ADR-57), der bei seinem Bau nicht
geplant war: **Es ersetzt beim Bring-up das Multimeter für alles, was am
ADC-Pin hängt.**

### Offen: der Funktionsnachweis der Radarkette

Verdrahtet und lebendig ist die Kette Radar → Verstärker → ADC. **Nicht
nachgewiesen ist, dass eine Bewegung als Frequenz erscheint** — dafür fehlt
der Handbewegungstest (Hand ~30 cm vor der Antennenfläche, Geschwindigkeitswerte
im JSON erwartet). Danach steht die Kalibrierung von `TRIGGER_LATENCY_MS` und
des Gains an, per `rec` + `lm_replay`.

## Offene Punkte nach Schritt 4

Zusätzlich zu den Punkten oben:

7. **Die IDF-Anbindung ist unverifiziert.** `main/*.c` ist syntaktisch geprüft
   (gültiges C, interne Konsistenz), aber die ESP-IDF-API-Nutzung kann hier
   niemand prüfen — dafür fehlt die Toolchain. Erwartete Stolpersteine beim
   ersten `idf.py build`: Feldnamen in `adc_continuous_config_t`, das
   `adc_digi_output_data_t`-Bitfeld (Typ2-Layout ist chipabhängig) und die
   I2S-Slot-Konfiguration für den INMP441.
8. **`getchar()` nicht-blockierend** ist mit USB-Serial/JTAG angenommen, nicht
   verifiziert. Falls es blockiert, hängt `output_task` — dann auf
   `usb_serial_jtag_read_bytes()` mit Timeout umstellen.
9. **`dump` (Spektrogramm-CSV) fehlt noch.** Der Analyzer behält das
   Spektrogramm nicht über den Aufruf hinaus. Kommt mit Schritt 8, weil es zum
   Tuning-Guide gehört.

## ADR-64 — `rec` verlor stillschweigend ein Viertel des Dumps

**Kontext.** Beim ersten Bring-up-Einsatz kamen von 8192 Samples nur 5936 bzw.
6096 an — bei 25 s wie bei 60 s Lauschfenster nahezu gleich viel. Es war also
keine Zeitgrenze, sondern eine Datengrenze bei ~25 KB. Die Firmware meldete
dabei unverändert `#recend n=8192`, hielt den Dump also für vollständig.

**Ursache.** Die Konsole läuft über USB-Serial/JTAG **ohne installierten
Treiber**. Dessen FIFO fasst 64 Byte; ist er voll, wartet der Polling-Pfad kurz
und **verwirft dann** — er blockiert nicht. Der vorhandene `fflush` alle 1024
Samples half nicht: Er erzwingt das Absenden, schafft aber keinen Platz. Dass
dieser Kanal verwirft, war im Code an anderer Stelle sogar dokumentiert
(`LAST_RESULTS` existiert genau deswegen); der Schluss auf den Dump-Pfad war
nur nie gezogen worden.

**Entscheidung.** Drosseln statt Treiber installieren: nach jeder Dump-Zeile
(32 Samples = 128 Byte) `fflush` plus `vTaskDelay(LM_REC_LINE_DELAY_MS)`,
5 ms ≈ 25 KB/s, voller Dump ~1,3 s.

Den Treiber zu installieren wäre die Lehrbuchlösung, macht das Schreiben aber
**blockierend**: Am Abschlagplatz hängt kein PC am Board, und dann würde die
Ausgabe-Task an einem vollen FIFO stehenbleiben. Die Drossel kostet dagegen nur
im `rec`-Pfad Zeit und lässt den Normalbetrieb unberührt.

**Folgeproblem.** Mit 1,3 s Dumpdauer schoben sich `ESP_LOG`-Ausgaben aus
dsp/trigger **mitten in Datenzeilen** — je 32 Samples unrettbar. Konsole und
Events teilen sich eine Task und stören sich nicht, die Logs anderer Tasks
schon. Darum wird das Logging für die Dauer des Dumps auf `ESP_LOG_NONE`
gesetzt und danach auf `CONFIG_LOG_DEFAULT_LEVEL` zurückgestellt.

**Host-Seite.** `rec_extract.py` stellt die Marker `#rec`/`#recdata`/`#recend`
per Regex frei, bevor es sucht: Sie kleben regelmäßig hinter einer
abgeschnittenen Fremdausgabe (`…"club_speed_ms"#rec v1 fs=…`), und ohne
Umbruch meldete das Werkzeug „kein Dump gefunden", obwohl der Dump vollständig
vorlag. Zusätzlich nennt die Warnung jetzt die ersten verworfenen Zeilen —
vorher sah verschränkte Ausgabe genauso aus wie ein abgerissenes USB-Kabel.

**Konsequenz.** Ohne die Vollständigkeitsprüfung im Extraktor wären alle
folgenden Spektralanalysen auf 75 % der Daten gelaufen, ohne dass man es der
Ausgabe angesehen hätte. Die Prüfung bleibt scharf; Toleranz gegenüber
Fremdzeilen darf nie zu Toleranz gegenüber fehlenden Samples werden.

## ADR-65 — Der Verstärkeraufbau schwingt; das Radar ist unverdächtig

**Kontext.** Nach dem Bring-up lieferte die Kette zwar Ergebnisse (`shot`-Events
mit Smash-Faktor), aber mit unplausiblen Werten (16–24 m/s für eine Hand) und
niedriger `confidence` (~0,10). Das Spektrum wurde durchgehend von einer
Grundwelle mit sauberen 2./3. Harmonischen beherrscht, deren Frequenz über die
Messreihe monoton wanderte: **1431 → 5884 → 6401 → 6973 Hz**.

**Messreihe.** Vier `rec`-Dumps, jeweils 8192 Samples, `torn=0`:

| Zustand | Std-Abw | 5–7 kHz | Befund |
|---|---|---|---|
| Ruhe | 21,0 | 44 430 | Grundwelle + Harmonische |
| Ruhe (Wiederholung) | 20,2 | 42 329 | Peak gewandert, ohne Bewegung |
| Handbewegung ~30 cm | 18,1 | 39 773 | 100–300 Hz bei 0,9× — **kein Echo** |
| Radar-VCC ab | **39,5** | 43 613 | Rauschen fast doppelt so groß |
| GPIO1 auf GND | **5,5** | 4 228 (9,5 %) | Leiter verschwunden |

**Schlussfolgerungen.**

1. *Das Radar ist nicht die Quelle.* Trennt man seine Versorgung, wird das
   Rauschen **größer** statt kleiner (Std 21,0 → 39,5). Eine Signalquelle, deren
   Abschaltung das Signal verstärkt, ist nicht die Quelle.
2. *Die AGC des MAX9814 ist der Motor.* Ohne Eingangssignal dreht sie auf
   Maximum und verstärkt das Eigenrauschen — genau das zeigt Zeile 4.
3. *Der ESP32 ist sauber.* Bei kurzgeschlossenem Eingang bleibt Std 5,5 und
   ein Zehntel der Störbandenergie. Die Schwingung entsteht **außerhalb**.
4. *Es ist eine Selbstschwingung.* Grundwelle mit exakten Harmonischen, deren
   Frequenz thermisch driftet, ist das Signaturbild einer Rückkopplung über die
   Versorgung — nicht das eines Doppler-Echos, das eine ZUSÄTZLICHE Linie
   erzeugen würde statt eine vorhandene zu verschieben.

**Konsequenz für die Fehlersuche.** Der Gain scheidet als Hebel aus: Der
GAIN-Pin liegt bereits auf VDD = **40 dB**, der niedrigsten Stufe (die Pin-Logik
ist unintuitiv — VDD ist das Minimum, offen wären 60 dB). `LM_GAIN_DB` stand
auf 50 und wurde korrigiert; der Wert wandert ins `shot`-JSON, alle bisherigen
Mitschnitte waren also falsch etikettiert.

Offen bleibt der Aufbau: Abblockkondensator (100 nF Keramik unmittelbar am
Chip — ein Elko ist im kHz-Bereich zu träge), Trennung von Ein- und
Ausgangsleitung, kürzere Strecke vom Radar-IF zum Verstärkereingang.

**Methodischer Merksatz.** Der Handbewegungstest aus ADR-63 konnte nie
funktionieren: Die Auswertung wird vom **Mikrofon** ausgelöst, und eine
Handbewegung macht keinen Knall. Erst der Weg über `rec` (am Trigger vorbei)
und der Vergleich gegen eine echte Ruhemessung haben die Frage entschieden.
Ein Bewegungs-Dump ohne Gegenprobe hätte den Störer als Erfolg ausgewiesen.

## ADR-66 — ZURÜCKGEZOGEN (siehe ADR-68): angeblicher Funktionsnachweis

**Ergebnis.** Nach der Neuverdrahtung der Analogseite reagiert das Spektrum
erstmals auf eine Handbewegung, und zwar **schmalbandig**:

| | Ruhe | Bewegung | Faktor |
|---|---|---|---|
| Band 20–100 Hz | 3 964 | 70 339 | **17,7×** |
| Peak 58,6 Hz | 1 871 | 25 250 | **13,5×** |
| Std-Abw gesamt | 15,58 | 40,20 | 2,6× |
| alle übrigen Bänder | — | — | 0,9–1,05× |

Dass **nur** das unterste Band anspricht und der Rest unverändert liegenbleibt,
ist der Unterschied zwischen Echo und Störung. Frühere Messungen hoben stets
alle Bänder gleichmäßig an — das war die Selbstschwingung (ADR-65).

58,6 Hz = 0,36 m/s. Langsamer als die Erwartung von 1,5 m/s (≙ 240 Hz), aber
plausibel: Doppler misst nur die **radiale** Komponente, und bei einer
Hin-und-Her-Bewegung liegt viel Zeit nahe den Umkehrpunkten.

**Was den Unterschied gemacht hat.** Die Analogseite, nicht die Software:
- Verstärker unmittelbar neben das Radar, IF-Strecke von ~5 cm auf ~2 cm
- **blanken, frei stehenden Eingangsdraht** durch kurzen isolierten ersetzt —
  eine nackte Litze am Eingang eines 40-dB-Verstärkers mit AGC ist eine Antenne
- Masse als Rückweg dicht neben der Signalleitung statt über die Schiene

Störband 5–7 kHz danach bei **0,32×** des Ausgangswerts.

**Zwischenfall.** Beim Anlöten des Masserückwegs lag das Mikrofon-Pad an **Plus**
statt an GND — Kurzschluss quer durch den Chip, das Modul rauchte. Es hat
überlebt (Arbeitspunkt wieder 1,352 V). Vorzeichen war ein Arbeitspunkt von
2,100 V statt 1,25 V in der Messung **davor**; der Befund wurde notiert, aber
nicht zum Anlass genommen, die Messreihe zu stoppen und die Verdrahtung zu
prüfen. **Regel daraus: Ein unerklärter Arbeitspunkt ist ein Abbruchgrund,
keine Fußnote.**

**Offen.**
- Bei 30 cm liegt die Hand im **Nahfeld**; ein Teil des Ausschlags kann
  Amplitudenmodulation durch den Abstand sein statt reiner Doppler. Für den
  Funktionsnachweis unerheblich, für die Kalibrierung nicht.
- Nächster Test: schneller Armschwung aus ~1 m (~3 m/s ≙ ~480 Hz) — außerhalb
  des Nahfelds und immer noch unter dem Störteppich.
- Die ESP32-interne Linie bei 15 874 Hz (98,6 m/s) bleibt bestehen. Außerhalb
  des Nutzbereichs, daher vorerst zurückgestellt.

### Nachtrag zu ADR-66 — ZURÜCKGEZOGEN (siehe ADR-68)

Drei weitere Messungen haben den Nachweis präzisiert und eine Erwartung
korrigiert.

**Armschwung, ~1 m, ~3 m/s.** Kein Peak im erwarteten Band (400–700 Hz bei
**0,93×**). Stattdessen wuchs eine Gruppe bei 5308/5366/5459 Hz um das 12- bis
16-fache — 33 m/s, für einen Arm ausgeschlossen. Zusammen mit einem um 0,2 V
gewanderten Gleichanteil deutet das auf AGC-Reaktion und Intermodulation, nicht
auf ein Echo.

**Pappe, ~1 m, von Hand bewegt.** Klarer Treffer:

| | Ruhe | Blech | Faktor |
|---|---|---|---|
| Peak 249,0 Hz (1,55 m/s) | 1 120 | 7 472 | **6,7×** |
| Band 200–400 Hz | 6 643 | 15 988 | 2,41× |

Entscheidend ist die **zeitliche Stabilität**: vier aufeinanderfolgende Frames
mit 234,4 / 234,4 / 273,4 / 234,4 Hz. Ein Störer wandert, ein Rauschmaximum
springt — ein Ziel bleibt stehen.

**Korrektur zum Hauptteil.** Der dort dokumentierte 58,6-Hz-Ausschlag bei 30 cm
war mit hoher Wahrscheinlichkeit doch der Nahfeld-Effekt (Amplitudenmodulation
durch den Abstand), nicht Doppler — der als Vorbehalt notierte Fall ist also
eingetreten. Der belastbare Nachweis ist der Backblech-Versuch.

**Die Empfindlichkeit ist besser als gedacht.** Das Ziel war **Pappe**, nicht
Metall — bei 24 GHz ein *schwacher* Reflektor. Ein 6,7-facher Ausschlag auf 1 m
mit einem solchen Ziel spricht für eine brauchbare Reichweitenreserve.

Eine erste Fassung dieses Nachtrags erklärte den unsichtbaren Arm mit
Zielstärke („Metall gut, Stoff schlecht") und leitete daraus ein Risiko für den
Golfball ab. Das war falsch: Es war nie Metall im Spiel. Die Erklärung wird
zurückgezogen, das abgeleitete Risiko ebenso.

**Warum der Arm dennoch unsichtbar blieb, ist offen.** Naheliegendste Ursache
ist Geometrie, nicht Empfindlichkeit: zu wenig Bewegung **in Strahlrichtung**
(Doppler misst nur die radiale Komponente) oder das Ziel lag außerhalb der
Antennenkeule, die beim CDM324 relativ eng ist.

**Konsequenz.** Der Golfball bleibt zu prüfen — aber als normaler nächster
Schritt, nicht als Machbarkeitsfrage. Er ist klein, dafür sehr schnell, was ihn
weit von jedem Clutter im unteren Spektrum wegrückt.

## ADR-67 — Der 7617-Hz-Störer tarnt sich als Schläger

**Versuch.** Ein Golfball wurde mit der Hand auf dem Schreibtisch vor dem Radar
hin- und hergerollt, Auswertung über den normalen Trigger-Weg (`debug on`,
60 s mitgelauscht). 17 Events.

**Befund 1 ist ZURÜCKGEZOGEN.** Die erste Fassung ging von *geworfenen* Bällen
aus und wertete die Tabelle unten als Nachweis, dass ein Golfball detektierbar
ist. Der Versuch war ein anderer: gerollt, nicht geworfen. Ein gerollter Ball
läuft mit 0,5–2 m/s, eine Hand mit 1–3 m/s — **die gemessenen 6,94 bis
16,29 m/s passen zu keinem von beiden**. Woher sie stammen, ist offen; sie
können Artefakte oder Mischungen aus Hand, Ball und Störer sein.

Damit ist die Frage aus dem ADR-66-Nachtrag — reflektiert ein Golfball stark
genug? — **weiterhin unbeantwortet**. Sie braucht einen Versuch mit *bekanntem*
Ziel und *bekannter* Geschwindigkeit, gegen den sich die Messung prüfen lässt.

*(Tabelle bleibt als Rohbefund stehen, ohne die frühere Deutung.)*

| club_speed | SNR | slope | fit |
|---|---|---|---|
| 6,94 m/s | 18,5 dB | −0,0901 | 0,88 |
| 13,56 m/s | 15,2 dB | 0,0000 | 0,50 |
| 15,73 m/s | 14,0 dB | 0,0000 | 0,50 |
| 16,29 m/s | 18,9 dB | 0,1802 | 0,10 |

Die Ablehnung als `no_ball_peak` ist unabhängig davon **korrekt**: Die Analyse
sucht zwei Objekte (Schläger vor dem Impact, Ball danach). Vor dem Radar bewegte
sich nur eines; es landet im Schläger-Fenster, danach ist nichts mehr da.

**Methodische Lehre.** Drei Deutungen dieses Tages mussten zurückgenommen
werden, weil der Versuchsaufbau angenommen statt erfragt wurde: der
Handbewegungstest (ADR-63, konnte ohne Impact nie auslösen), das „Backblech"
(war Pappe) und dieser hier (gerollt, nicht geworfen). Die Messwerte waren
jedes Mal korrekt — die Geschichte darum herum nicht.

> Vor jeder Messung festhalten: **welches Ziel, welche Bewegung, welcher
> Abstand, welche erwartete Geschwindigkeit.** Ohne Erwartungswert lässt sich
> ein Messergebnis nicht widerlegen, und was nicht widerlegbar ist, ist kein
> Nachweis.

**Befund 2: Der Störer hat einen Fingerabdruck.** Sechs Events meldeten
`phantom_same_bin` mit 47,35 / 47,04 / 47,09 / 47,39 / 47,14 / 47,32 m/s —
durchweg `slope ≈ 0` bei `fit = 1,00`. 47,3 m/s ≙ **7617 Hz**, exakt die Linie,
die heute in jedem Spektrum auftauchte (auch in Ruhe, siehe ADR-65).

**Entscheidung: Nicht das Frequenzband sperren, sondern die Konstanz erkennen.**
Ein Notch bei 7617 Hz wäre riskant, weil 47 m/s eine völlig realistische
Schlägergeschwindigkeit ist — ein Sperrband dort würde echte Schüsse
verschlucken. Das tragfähige Kriterium ist nicht die Lage des Peaks, sondern
sein Verhalten:

> Ein reales Ziel wird durch Luftwiderstand langsamer. Ein stehender Ton nicht.
> `slope ≈ 0` **bei gleichzeitig** `fit ≈ 1,00` ist keine gute Messung, sondern
> die Signatur eines Störers: eine perfekt gefittete Waagerechte.

Die Schwelle ist noch zu bestimmen (echte Schüsse liefern Vergleichsdaten). Ein
zu scharfes Kriterium verwirft langsame, wenig gebremste Ziele — deshalb muss
**beides** zutreffen, nicht nur die flache Steigung.

**Nebenbefund.** Die Events melden weiterhin `gain_db: 50`. Die Korrektur auf 40
(ADR-65) ist zwar in `config.h`, aber seither wurde nicht neu geflasht. Reine
Etikettierung, ohne Einfluss auf die Messung — vor der nächsten Aufzeichnungs-
reihe aber zu flashen, sonst sind die Mitschnitte wieder falsch beschriftet.

## ADR-68 — ADR-66 wird zurückgezogen: die Nachweisschwelle war nie bestimmt

**Anlass.** Ein `rec`-Dump wurde als Rollversuch mit einem Golfball ausgewertet
und lieferte einen scheinbar perfekten Treffer: Vorhersage 161 Hz (1 m/s),
gemessen 156,2 Hz in 5 von 7 Frames, dazu eine Linie mit Faktor 24,8 gegen die
Ruhereferenz. **Zum Zeitpunkt der Aufnahme hatte noch niemand gerollt.**

**Prüfung.** Vier Aufnahmen ohne jedes Ziel gegeneinander, Band 80–400 Hz:

| A | B | max Bin-Faktor | Bandfaktor |
|---|---|---|---|
| ruhe1 | ruhe2 | **165,0×** | **5,43×** |
| nachbrand | ball-roll | 24,8× | 1,29× |
| ruhe1 | nachbrand | 19,1× | 1,16× |

1 % aller Bins liegen über 13×. Der „Treffer" mit 24,8× ist exakt der Maximalwert,
den zwei Ruhemessungen ohnehin auseinanderliegen.

Auch die zeitliche Stabilität — bis dahin das stärkste Argument — hält nicht:

```
Peak je Frame, 80–400 Hz, OHNE Ziel:
ruhe1             117 156 117 156 156 117 156   → 156,2 Hz in 4/7
ball-roll (Ruhe)  156 312 156 117 156 156 156   → 156,2 Hz in 5/7

Peak je Frame, 200–400 Hz:
PAPPE             312 234 352 234 234 273 234   → 234,4 Hz in 4/7
ruhe1             312 273 273 273 234 234 234   → 273,4 Hz in 3/7
```

Ein wiederkehrender Peak über mehrere Frames ist eine **Eigenschaft des
Ruhespektrums**, kein Zielnachweis.

**Entscheidung.** ADR-66 und sein Nachtrag werden zurückgezogen. Weder der
58,6-Hz-Ausschlag (Hand, 30 cm) noch der 249-Hz-Peak (Pappe, 1 m) sind belegt;
beide liegen innerhalb der Streuung zwischen zwei Ruhemessungen. Es gibt
derzeit **keinen** validierten Doppler-Nachweis.

**Was gültig bleibt,** weil die Effekte Größenordnungen über der Streuung liegen:
ADR-64 (Dump-Verlust, direkt abgezählt), ADR-65 (Selbstschwingung: Std 21,0 →
39,5 → 5,5 bei definierten Eingriffen) und ADR-67 Befund 2 (sechs Auswertungen
mit 47,0–47,4 m/s bei `slope ≈ 0`/`fit = 1,00` — diese Enge erzeugt Rauschen nicht).

**Konsequenz für alle künftigen Versuche.**

1. **Referenz unmittelbar davor und danach** aufnehmen (A-B-A), nicht gegen einen
   Dump von vor einer halben Stunde vergleichen.
2. **Nachweisschwelle aus mehreren Ruhemessungen ableiten**, statt sie zu
   schätzen. Aus den obigen Daten: Bandfaktoren unter ~5,5× sind bedeutungslos.
3. **Zielgeschwindigkeit in ein leeres Spektralgebiet legen.** Im Band bis 400 Hz
   ist zu viel Clutter; ein schnelles Ziel (mehrere m/s) ist leichter
   nachzuweisen als ein langsames — entgegen der bisherigen Versuchsanlage.
4. **Blindprobe.** Mindestens eine Messung ohne Ziel, von der der Auswertende
   nicht weiß, dass sie leer ist. Genau daran ist der Fehler heute aufgefallen —
   allerdings durch Zufall, nicht durch Absicht.
