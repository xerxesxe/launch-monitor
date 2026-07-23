/*
 * config.h — Zentrale Konfiguration für den DIY Golf Launch Monitor (Phase 1)
 *
 * ALLE Pins, Schwellen und Signalparameter werden hier zentralisiert.
 * Werte mit "TUNING" im Kommentar sind konservative Defaults, die am realen
 * Aufbau nachkalibriert werden (siehe README, Abschnitt TUNING).
 *
 * Dieses Header ist bewusst frei von IDF-Abhängigkeiten, damit die
 * DSP-Konstanten auch im Host-Build (host/) verfügbar sind.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_CONFIG_H
#define LM_CONFIG_H

/* ======================================================================
 * 1. Physik & Radar
 * ====================================================================== */

/* Doppler-Konstante bei 24,125 GHz: Frequenz [Hz] pro Geschwindigkeit [m/s].
 * f_doppler = 2 * v * f0 / c  ->  ~161 Hz pro m/s (71,7 Hz/mph). */
#define LM_DOPPLER_HZ_PER_MS        161.0f

/* Erwartete Signalbänder (nur zur Doku/Plausibilität):
 *   Schlägerkopf 20–55 m/s -> 3,2–8,9 kHz
 *   Ball         15–90 m/s -> 2,4–14,5 kHz */

/* ======================================================================
 * 2. ADC / Sampling (Radar-IF-Kanal)
 * ====================================================================== */

/* Muss ADC1-Kanal sein (GPIO1–10). ADC2 ist wegen WLAN-Konflikt verboten. */
#define LM_PIN_ADC_RADAR            1       /* GPIO1  (MAX9814 OUT) */

#define LM_ADC_SAMPLE_RATE_HZ       40000   /* 40 kHz, 12 bit, adc_continuous/DMA */
#define LM_ADC_BITS                 12

/* Ringpuffer: Fenster um den Impact = 60 ms davor + 76 ms danach = ~136 ms.
 * 136 ms @ 40 kHz = 5.440 Samples; aufgerundet auf Zweierpotenz 8.192
 * (~205 ms) für Puffer-Reserve. */
#define LM_RING_SAMPLES             8192    /* ~205 ms Reserve */
#define LM_WINDOW_PRE_MS            60      /* Analysefenster vor Impact */
#define LM_WINDOW_POST_MS           76      /* Analysefenster nach Impact */

/* ======================================================================
 * 3. I2S-MEMS-Mikrofon (Impact-Trigger, INMP441-Klasse)
 * ====================================================================== */
#define LM_PIN_I2S_WS               5       /* GPIO5  WS / LRCLK  */
#define LM_PIN_I2S_SCK              6       /* GPIO6  SCK / BCLK  */
#define LM_PIN_I2S_SD               7       /* GPIO7  SD / DOUT   */
/* I2S L/R fest auf GND verdrahtet -> linker Kanal (Hardware, kein Pin-Define) */

/* ======================================================================
 * 4. FFT / Spektrogramm  (esp-dsp reelle FFT auf dem Target, kiss/eigene
 *    Referenz auf dem Host)
 * ====================================================================== */
#define LM_FFT_SIZE                 1024    /* Auflösung 39 Hz/Bin ~ 0,24 m/s */
#define LM_FFT_HOP                  512     /* 50 % Overlap -> ~78 Spektren/s */
/* Fensterfunktion: Hann (im Code, kein Schalter) */

/* Bin-Frequenz-Helfer: bin_hz = bin * SAMPLE_RATE / FFT_SIZE */

/* ======================================================================
 * 5. Filter / Peak-Kriterien   (TUNING)
 * ====================================================================== */

/* DC-/Clutter-Maske: Bins unter dieser Frequenz immer verwerfen
 * (Körperbewegung, Rückschwung-Faltung). ~15 mph. */
#define LM_CLUTTER_CUTOFF_HZ        1100.0f /* TUNING (~1,1 kHz ~ 6,8 m/s) */

/* Ball-Kandidaten: nur Peaks über dieser Frequenz akzeptieren. ~35 mph. */
#define LM_BALL_MIN_HZ              2500.0f /* TUNING (~2,5 kHz ~ 15,5 m/s) */

/* Peak-Kriterium: lokales Maximum muss mindestens so viele dB über dem
 * Median-Rauschteppich des Spektrums liegen. */
#define LM_PEAK_SNR_DB              10.0f   /* TUNING */

/* ======================================================================
 * 6. Impact-Trigger (I2S-RMS)   (TUNING)
 * ====================================================================== */

/* Pegelsprung über gleitendem Hintergrund-RMS, der als Impact zählt. */
#define LM_TRIGGER_THRESHOLD_DB     20.0f   /* TUNING */

/* Entprellzeit nach einem Trigger, bevor erneut ausgelöst werden darf. */
#define LM_TRIGGER_DEBOUNCE_MS      500     /* TUNING */

/* ======================================================================
 * 7. Analysefenster (relativ zum Impact, in ms)   (TUNING)
 * ====================================================================== */

/* Schlägergeschwindigkeit: höchster gültiger Peak in [-60 ms … -5 ms]. */
#define LM_CLUB_WIN_START_MS        (-60)
#define LM_CLUB_WIN_END_MS          (-5)
#define LM_CLUB_MEDIAN_SPECTRA      3       /* Median über letzte N Spektren */

/* Ballgeschwindigkeit: höchster gültiger Peak >= LM_BALL_MIN_HZ
 * in [+3 ms … +60 ms]. */
#define LM_BALL_WIN_START_MS        (3)
#define LM_BALL_WIN_END_MS          (60)

/* ======================================================================
 * 8. Plausibilität / Smash-Faktor   (TUNING)
 * ====================================================================== */
#define LM_SMASH_MIN                1.0f    /* darunter -> "unsicher" flaggen */
#define LM_SMASH_MAX                1.6f    /* darüber  -> "unsicher" flaggen */

/* ======================================================================
 * 9. MAX9814-Gain (nur Doku — Gain ist hardwareseitig/gepinnt gewählt)
 *    40 / 50 / 60 dB. Wird im JSON als "gain_db" mitgeschickt.
 * ====================================================================== */
#define LM_GAIN_DB                  50      /* TUNING (Aufbau-abhängig) */

/* ======================================================================
 * 10. Ausgabe / Konnektivität
 * ====================================================================== */
#define LM_SERIAL_BAUD              115200

/* MQTT (Phase 1b) — Platzhalter, in secrets/menuconfig überschreiben. */
#define LM_MQTT_TOPIC_SHOT          "launchmonitor/shot"
#define LM_MQTT_TOPIC_STATUS        "launchmonitor/status"   /* LWT online/offline */

/* BLE (Phase 2, nur Skelett) — Gerätename OpenLM-XXXX (XXXX = MAC-Suffix). */
#define LM_BLE_NAME_PREFIX          "OpenLM-"

/* ======================================================================
 * 11. Build-Schalter
 * ====================================================================== */
/* MOCK_ADC ersetzt den Hardware-Sampler durch Playback einer eingebetteten
 * Testsequenz -> komplette Task-Kette ohne Radar testbar.
 * Aktivieren via -DMOCK_ADC (CMake/menuconfig). Standard: aus. */
#ifndef LM_MOCK_ADC
#define LM_MOCK_ADC                 0
#endif

#endif /* LM_CONFIG_H */
