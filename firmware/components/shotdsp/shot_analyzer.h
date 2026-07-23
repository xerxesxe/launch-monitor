/*
 * shot_analyzer.h — Kern-Algorithmus (Übergabe Abschnitt 4).
 *
 * Nimmt ein eingefrorenes Impact-Fenster (reelle ADC-Samples) plus den
 * Impact-Sampleindex entgegen und extrahiert Schläger-/Ballgeschwindigkeit,
 * Smash-Faktor und Confidence pro Metrik.
 *
 * Plattformunabhängig, TDD-Ziel (Übergabe Abschnitt 10, Schritt 2/3).
 * Alle Tuning-Parameter kommen über shot_config_t herein — die Firmware
 * befüllt sie aus config.h, Host-Tests aus shot_config_defaults().
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SHOTDSP_SHOT_ANALYZER_H
#define SHOTDSP_SHOT_ANALYZER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* FFT */
    int   fft_size;
    int   fft_hop;
    float sample_rate_hz;
    float doppler_hz_per_mps;  /* Frequenz->Geschwindigkeit: 161 Hz pro m/s */

    /* Analysefenster relativ zum Impact (ms) */
    int   club_win_start_ms;   /* z. B. -60 */
    int   club_win_end_ms;     /* z. B. -5  */
    int   club_median_spectra; /* Median über letzte N Spektren vor Impact */
    int   ball_win_start_ms;   /* z. B. +3  */
    int   ball_win_end_ms;     /* z. B. +60 */

    /* Filter / Peak-Kriterien */
    float clutter_cutoff_hz;   /* Bins darunter immer verwerfen */
    float ball_min_hz;         /* Ball-Kandidaten nur darüber */
    float peak_snr_db;         /* Peak muss so viele dB über Rauschen liegen */

    /* Plausibilität */
    float smash_min;           /* z. B. 1.0 */
    float smash_max;           /* z. B. 1.6 */

    /* Cosinus-Korrektur (Phase 3). Phase 1: 0 -> keine Korrektur. */
    float cosine_correction_deg;
} shot_config_t;

typedef struct {
    int   valid;            /* 1 wenn ein plausibler Schuss gemessen wurde */
    float club_speed_ms;
    float ball_speed_ms;
    float smash;
    float conf_club;        /* 0.0–1.0 */
    float conf_ball;        /* 0.0–1.0 */
    int   smash_uncertain;  /* 1 wenn Smash außerhalb [smash_min, smash_max] */
} shot_result_t;

/* Konservative Defaults (spiegeln config.h). Firmware darf überschreiben. */
void shot_config_defaults(shot_config_t *cfg);

/* Ein Impact-Fenster auswerten.
 *   samples       : reelle ADC-Samples (float), Länge n
 *   impact_index  : Sampleindex des erkannten Impacts innerhalb samples[]
 * Rückgabe 0 bei Erfolg (out befüllt), != 0 bei Fehler. */
int shot_analyze(const float *samples, size_t n, size_t impact_index,
                 const shot_config_t *cfg, shot_result_t *out);

/* Cosinus-Korrektur (Phase 3): korrigiert eine radial gemessene
 * Geschwindigkeit um den Winkel zwischen Ballbahn und Radarachse.
 * Phase 1: angle_deg == 0 -> Identität. */
float shot_cosine_correct(float radial_ms, float angle_deg);

#ifdef __cplusplus
}
#endif
#endif /* SHOTDSP_SHOT_ANALYZER_H */
