/*
 * shot_tuning.h — EINZIGE QUELLE für alle DSP-Tuning-Konstanten.
 *
 * Gehört zu `shotdsp` und ist damit sowohl für die Firmware als auch für den
 * Host-Build sichtbar. `firmware/main/config.h` inkludiert diesen Header und
 * enthält nur noch, was `shotdsp` nichts angeht (Pins, ADC, Trigger, MQTT/BLE).
 *
 * Grund für diese Datei (Review 2026-07-25): Die Tuning-Werte waren zuvor in
 * config.h UND in shot_config_defaults() dupliziert, plus neun weitere
 * Konstanten waren als #define in .c-Dateien von außen unerreichbar. Beim
 * Feld-Tuning — dem expliziten Zweck dieser Werte — hätte das stumm
 * auseinanderlaufen können. Siehe docs/entscheidungen.md (ADR-8).
 *
 * Werte mit TUNING kalibriert Jonas am realen Aufbau nach.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SHOTDSP_SHOT_TUNING_H
#define SHOTDSP_SHOT_TUNING_H

/* ======================================================================
 * Physik
 * ====================================================================== */

/* Doppler bei 24,125 GHz: f = 2*v*f0/c -> 160,84 Hz pro m/s.
 * (Die Übergabe nannte 161; wir rechnen mit dem exakten Wert.) */
#define LM_DOPPLER_HZ_PER_MPS       160.84f

/* ======================================================================
 * Sampling & FFT
 * ====================================================================== */
#define LM_ADC_SAMPLE_RATE_HZ       40000
#define LM_FFT_SIZE                 1024    /* 39,06 Hz/Bin ~ 0,243 m/s */

/* Hop 256 statt 512 (Review-Entscheidung ADR-2): 75 % Overlap liefert
 * 6,4 ms Zeitraster statt 12,8 ms. Das verdoppelt die Stützstellen für die
 * Regression im Schlägerfenster (7 statt 4) und schärft die
 * Konsistenzprüfung im Ballfenster. Kosten: 2x FFTs — durch die
 * Twiddle-Tabelle (ADR-1) trotzdem ~30x schneller als der Vorstand. */
#define LM_FFT_HOP                  256

/* LM_SG_MAX_FRAMES steht weiter unten — es leitet sich aus den
 * Fenstergrenzen ab und braucht sie deshalb zuerst. */

/* ======================================================================
 * Analysefenster (Puffer-Geometrie)
 * ====================================================================== */

/* Eine Frame-Mitte braucht LM_FFT_SIZE/2 Samples Vorlauf (12,8 ms). Damit
 * das Schlägerfenster ab -60 ms wirklich erreichbar ist, muss PRE
 * mindestens 60 + 12,8 = 72,8 ms sein. Vorher war PRE=60 -> das Fenster war
 * faktisch [-47,2 .. -8,8] und wurde stumm beschnitten (ADR-3). */
#define LM_WINDOW_PRE_MS            80      /* deckt -60 ms + Halbframe + Reserve */
#define LM_WINDOW_POST_MS           80      /* deckt +60 ms + Halbframe + Reserve */

/* ======================================================================
 * Schlägerfenster & Schätzer
 * ====================================================================== */

/* Fenster relativ zum Impact. Ende bei -3 ms: der letzte Frame soll so nah
 * wie möglich am Impact liegen, aber den Impact-Knack nicht enthalten.
 * Start bei -55 ms: liefert 5 Frames, genug für die quadratische Regression.
 * Empirisch bestimmt (docs/entscheidungen.md ADR-4, Messreihe unten). */
#define LM_CLUB_WIN_START_MS        (-55)   /* TUNING */
#define LM_CLUB_WIN_END_MS          (-3)

/* Mindestzahl Frames für die Regression auf t=0. Darunter Fallback auf den
 * spätesten gültigen Peak. Die quadratische Variante braucht >= 4 und fällt
 * sonst automatisch auf die lineare zurück. */
#define LM_CLUB_MIN_FRAMES_FIT      3

/* Plausible Beschleunigung des Schlägerkopfs im Abschwung [m/s pro ms].
 * Ein Fit mit Steigung außerhalb wird verworfen (dann Fallback). Typisch
 * 0,1-0,4; negative Werte (Abbremsen) sind kurz vor Impact möglich. */
#define LM_CLUB_SLOPE_MIN           (-0.10f)  /* TUNING */
#define LM_CLUB_SLOPE_MAX           (0.60f)   /* TUNING */

/* ======================================================================
 * Ballfenster & Schätzer
 * ====================================================================== */

/* Ball-Frames müssen VOLLSTÄNDIG nach dem Impact liegen (ADR-5). Sonst
 * leckt Schlägerenergie von vor dem Impact ins Ballfenster und kann den
 * Schuss killen (verifiziert im Review). Der Frame-START muss also
 * >= impact + LM_BALL_WIN_START_MS sein, nicht nur die Frame-Mitte. */
#define LM_BALL_WIN_START_MS        (0)
/* Ende bei 45 ms, empirisch bestimmt (ADR-6): Der Ball entfernt sich, und die
 * Radargleichung laesst die Amplitude mit 1/R^2 fallen — nach 45 ms bei 60 m/s
 * sind das schon -13 dB. Laengere Fenster bringen keine Genauigkeit mehr
 * (+0,04 % bei 45 ms, +0,03 % bei 70 ms), kosten aber Rechenzeit und holen bei
 * schwachen Signalen nur noch Frames unterhalb der SNR-Schwelle. */
#define LM_BALL_WIN_END_MS          (45)

/* Der Ball verzögert im Fenster messbar (Luftwiderstand: ~1,0 m/s bei
 * 60 m/s, ~2,3 m/s bei 90 m/s über 60 ms). Ein Launch-Monitor berichtet die
 * ANFANGSgeschwindigkeit, also extrapolieren wir auf t=0 (ADR-6). */
#define LM_BALL_MIN_FRAMES_FIT      3

/* Plausible Ball-Verzögerung [m/s pro ms] (negativ = langsamer werdend).
 * Luftwiderstand gibt -0,017 (60 m/s) bis -0,039 (90 m/s). */
#define LM_BALL_SLOPE_MIN           (-0.12f)  /* TUNING */
#define LM_BALL_SLOPE_MAX           (0.02f)   /* TUNING: leicht positiv erlaubt (Rauschen) */

/* ======================================================================
 * Spektrogramm-Größe (leitet sich aus den Fenstern ab)
 *
 * Vor dem Frame-Culling (ADR-54) war das der volle Ringpuffer: 29 Frames,
 * 59 KiB Magnituden. Gerechnet werden aber nur die Frames, die VOLLSTÄNDIG in
 * ein Messfenster fallen — sonst nichts. Der Deckel darf also so klein sein
 * wie die beiden Fenster zusammen.
 *
 * Bewusst als Formel und nicht als Zahl: Die Fenstergrenzen sind
 * TUNING-Werte. Eine hart gepflegte 11 würde beim ersten Nachziehen am
 * Abschlagplatz zu klein — und dann wirft shot_analyze SHOT_REJ_SPECTROGRAM,
 * statt zu messen.
 * ====================================================================== */

/* Fensterlänge in Samples. Bei 40 kHz sind das exakt 40 Samples pro ms, die
 * Integer-Division geht also für jede ganze Millisekunde auf. */
#define LM_WIN_SAMPLES(ms)      ((int)(ms) * LM_ADC_SAMPLE_RATE_HZ / 1000)

/* Das Analysefenster in Samples — Größe des Snapshot-Puffers im dsp_task.
 * Bewusst hier und als Integer: vorher rechnete dsp_task pre/post mit Floats
 * nach und dimensionierte den Puffer separat mit LM_RING_SAMPLES (8192 statt
 * 6400 nötig). Zwei Rechenwege für dieselbe Größe, plus 7 KiB verschenkt. */
#define LM_WINDOW_PRE_SAMPLES   LM_WIN_SAMPLES(LM_WINDOW_PRE_MS)
#define LM_WINDOW_POST_SAMPLES  LM_WIN_SAMPLES(LM_WINDOW_POST_MS)
#define LM_WINDOW_SAMPLES       (LM_WINDOW_PRE_SAMPLES + LM_WINDOW_POST_SAMPLES)

/* Obere Schranke für Frames, die vollständig in ein Fenster von `ms` passen:
 * Frame-Starts liegen auf Vielfachen von HOP, brauchbar sind die im Intervall
 * [w0, w1 - FFT]. Darin liegen höchstens floor(L/HOP) + 1 Vielfache. */
#define LM_WIN_MAX_FRAMES(ms)                                                 \
    (LM_WIN_SAMPLES(ms) >= LM_FFT_SIZE                                        \
        ? ((LM_WIN_SAMPLES(ms) - LM_FFT_SIZE) / LM_FFT_HOP + 1) : 0)

/* Beide Fenster plus 2 Frames Luft (Rasterphase und kleine Tuning-Änderungen).
 * Bei den aktuellen Werten: 5 (Schläger) + 4 (Ball) + 2 = 11 statt 29. */
#define LM_SG_MAX_FRAMES                                                      \
    (LM_WIN_MAX_FRAMES(LM_CLUB_WIN_END_MS - LM_CLUB_WIN_START_MS) +           \
     LM_WIN_MAX_FRAMES(LM_BALL_WIN_END_MS - LM_BALL_WIN_START_MS) + 2)

/* ======================================================================
 * Filter & Peak-Kriterien
 * ====================================================================== */

/* DC-/Clutter-Maske: Bins darunter immer verwerfen (Körper, Rückschwung). */
#define LM_CLUTTER_CUTOFF_HZ        1100.0f /* TUNING (~6,8 m/s) */

/* Ball-Kandidaten nur oberhalb (~15,5 m/s). */
#define LM_BALL_MIN_HZ              2500.0f /* TUNING */

/* Peak muss so viele dB über dem Median-Rauschteppich liegen.
 * 14 statt 10 dB (ADR-7): Der Peak-zu-Median-Abstand ist bei REINEM
 * Rauschen ein Extremwert über ~450 Bins, im Mittel 9,7 dB. Bei 10 dB
 * passieren 34 % aller Rauschspektren das Gate, bei 14 dB nur 0,005 %.
 * Kosten: 4,3 dB Sensitivität — die Geschwindigkeitsgenauigkeit bleibt
 * bis -15 dB Eingangs-SNR bei 0,02 m/s. */
#define LM_PEAK_SNR_DB              14.0f   /* TUNING */

/* Absoluter Energieboden (ADR-7b): Ein Peak muss nicht nur relativ zum
 * Rauschteppich herausstechen, sondern auch absolut Energie tragen.
 * Ohne diesen Boden wird in einem signalfreien Spektrum das numerische
 * Rundungsrauschen als Peak akzeptiert (verifiziert: DC-Eingang ->
 * Phantom-Schuss mit Confidence 0,93).
 * Einheit: lineare FFT-Magnitude. Bei Hann-Fenster und fft=1024 ist die
 * Magnitude eines Vollaussteuerungs-Tons ~256; 1e-3 liegt ~108 dB darunter
 * und damit weit unter jedem echten Signal, aber weit über Float-Residuen
 * (~1e-5). */
#define LM_PEAK_ABS_MIN_MAG         1e-3f   /* TUNING */

/* ======================================================================
 * Konsistenz & Plausibilität
 * ====================================================================== */

/* Toleranz, innerhalb der zwei Frame-Messungen als konsistent gelten [m/s].
 * Muss die echte Ballverzögerung über das Fenster abdecken (bis ~2,3 m/s
 * bei 90 m/s), sonst verwirft die Konsistenzprüfung reale Bälle. Die
 * Regression (ADR-6) macht die Toleranz zusätzlich unkritisch, weil sie
 * gegen die Fit-Gerade und nicht gegen einen Einzelwert prüft. */
#define LM_SPEED_TOL_MS             3.0f    /* TUNING */

/* Mindestzahl konsistenter Frames, damit ein Ball als real gilt. Das ist
 * die härteste Konstante im Projekt: sie entscheidet über out->valid. */
#define LM_BALL_MIN_CONSIST         2       /* TUNING */

/* Plausibilitätsbänder [m/s]. Vorher 10-80 / 10-130 — so weit, dass die
 * Prüfung faktisch nie ansprach. Jetzt an den erwarteten Signalbereichen
 * (Übergabe Abschnitt 3) plus etwas Rand (ADR-9). */
#define LM_CLUB_V_MIN               15.0f   /* TUNING */
#define LM_CLUB_V_MAX               60.0f   /* TUNING (Tour-Driver ~55) */
#define LM_BALL_V_MIN               15.0f   /* TUNING */
#define LM_BALL_V_MAX               95.0f   /* TUNING (Longdrive ~90) */

/* Smash-Faktor: physikalisch durch die COR begrenzt (~1,50 bei Driver,
 * Regelgrenze 1,50). Untergrenze bewusst ÜBER 1,0: club == ball (smash
 * exakt 1,00) ist die Signatur eines Dauertons, der beide Fenster
 * gleichzeitig füllt — also eines Phantom-Schusses (ADR-10). */
#define LM_SMASH_MIN                1.05f   /* TUNING */
#define LM_SMASH_MAX                1.60f   /* TUNING */

/* Harmonischen-Abweisung (ADR-11): Der MAX9814 sitzt auf 1,25 V Bias und
 * darf 2 Vpp liefern -> Spitzen bei 2,25 V, im komprimierenden Bereich des
 * S3-ADC (nutzbar bis ~2,5 V). Kompression erzeugt Harmonische: ein Club
 * bei 42 m/s (6762 Hz) bekommt eine 2. Harmonische bei 13524 Hz = 84 m/s,
 * mitten im Ballband. Ein Ball-Kandidat bei ~2x Clubgeschwindigkeit wird
 * daher als Harmonische verworfen. */
#define LM_HARMONIC_REJECT          1
#define LM_HARMONIC_TOL_MS          2.5f    /* TUNING */

/* Phantom-Abweisung: Ball- und Schlägerpeak im selben Bin bedeutet einen
 * durchlaufenden Ton, keinen Schlag. */
#define LM_PHANTOM_SAME_BIN_REJECT  1

/* ======================================================================
 * Confidence
 * ====================================================================== */

/* peak.snr_db ist Peak-zu-Median IM SPEKTRUM und enthält damit einen
 * konstanten FFT-Prozessgewinn von ~10*log10(fft_size/2) = 27 dB
 * (gemessen: +26,5 dB über vier Dekaden Rauschpegel). Die alten Grenzen
 * 6/30 dB lagen komplett darunter -> Confidence war für jeden
 * Eingangs-SNR >= +3 dB konstant 1,000 und damit wertlos (ADR-12).
 * Neue Grenzen liegen auf der tatsächlichen Skala. */
/* Empirisch kalibriert an den tatsaechlich gemessenen Peak-SNRs:
 * sauberes Signal ~43-52 dB, brauchbares ~30-40 dB, marginales ~18-25 dB.
 * Damit erreicht ein guter Schuss > 0,8 und ein marginaler ~0,4-0,6 —
 * die Schwelle 0,7 aus dem Akzeptanzkriterium trennt sinnvoll. */
#define LM_CONF_SNR_LO_DB           18.0f
#define LM_CONF_SNR_HI_DB           45.0f

/* Dämpfung, wenn der Wert außerhalb des Plausibilitätsbands liegt. */
#define LM_CONF_UNPLAUS_MUL         0.30f

/* Dämpfung, wenn der Smash-Faktor unplausibel ist. Wirkt auf BEIDE
 * Metriken, denn bei unplausiblem Smash ist mindestens eine falsch
 * (ADR-13). Vorher floss das gar nicht in die Confidence ein: Smash 2,50
 * lieferte conf 1,00/1,00, und das dokumentierte JSON hatte kein Flag —
 * ein Konsument, der auf confidence > 0,7 filtert, hätte den Schuss
 * akzeptiert. */
#define LM_CONF_SMASH_UNPLAUS_MUL   0.40f

/* Gewicht der Fit-Güte (R^2 der Regression) in der Confidence. */
#define LM_CONF_FIT_WEIGHT          0.30f

/* ======================================================================
 * Impact-Trigger (I2S-Mikrofon)
 *
 * Liegt hier und nicht in config.h, weil lm_trigger host-getestet wird und
 * die Testsuite dieselben Werte sehen muss wie die Firmware (ADR-8).
 * ====================================================================== */

/* Pegelsprung über dem gleitenden Hintergrund-RMS, der als Impact zählt. */
#define LM_TRIGGER_THRESHOLD_DB     20.0f   /* TUNING */

/* Sperrzeit nach einem Trigger. Deckt Durchschwung und Nachhall ab und
 * verhindert Mehrfachauslösung an einem Schlag. */
#define LM_TRIGGER_DEBOUNCE_MS      500     /* TUNING */

/* Stumm, bis der Hintergrund etabliert ist (ADR-33). Ohne Warmlauf löst der
 * erste Block gegen einen Hintergrund von ~0 immer aus. */
#define LM_TRIGGER_WARMUP_MS        300.0f  /* TUNING */

/* Zeitkonstante des Hintergrund-EMA. Lang genug, dass ein Schlag ihn nicht
 * nach oben zieht; kurz genug, dass sich der Trigger an wechselnde
 * Umgebungslautstärke anpasst (Range vs. Netz im Keller). */
#define LM_TRIGGER_BG_TAU_MS        400.0f  /* TUNING */

/* Untergrenze des Hintergrunds: verhindert, dass in absoluter Stille jede
 * Winzigkeit als riesiger Pegelsprung erscheint. */
#define LM_TRIGGER_BG_FLOOR         1e-4f   /* TUNING */

/* Re-Arm-Hysterese (ADR-35): Nach einem Trigger ist der Trigger gesperrt, bis
 * der Pegel wieder unter (Schwelle - Hysterese) fällt. Ohne das löst ein
 * DAUERpegel — Wind, Gespräch, laufender Ventilator — nach jeder Sperrzeit
 * erneut aus (gemessen: 6 Trigger in 3 s), weil der Hintergrund während der
 * Sperre bewusst nicht nachgeführt wird (ADR-34). Ein echter zweiter Schlag
 * ist davon nicht betroffen: zwischen zwei Schwüngen liegt ~1 s Ruhe, der
 * Trigger armiert sich also von selbst. */
#define LM_TRIGGER_HYSTERESIS_DB    6.0f    /* TUNING */

#endif /* SHOTDSP_SHOT_TUNING_H */
