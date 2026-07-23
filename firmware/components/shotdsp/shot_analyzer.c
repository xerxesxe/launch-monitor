/*
 * shot_analyzer.c — Kern-Algorithmus (Stub-Gerüst).
 *
 * shot_config_defaults und shot_cosine_correct sind echt (trivial).
 * shot_analyze ist Stub -> wird per Test (Übergabe Schritt 2) getrieben und
 * in Schritt 3 gegen synthetische Schüsse implementiert:
 *   1. Spektrogramm über das Fenster (sg_compute)
 *   2. Schläger: höchster gültiger Peak in [club_win], Median der letzten N
 *   3. Ball: höchster Peak >= ball_min_hz in [ball_win], Parabelinterpolation
 *   4. Smash = ball/club, Plausibilität, Confidence pro Metrik
 *
 * Die Default-Werte spiegeln firmware/main/config.h. Bewusst dupliziert,
 * damit shotdsp frei von IDF-/firmware-Abhängigkeiten bleibt; die Firmware
 * überschreibt sie beim Task-Start aus config.h.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "shot_analyzer.h"

#include <math.h>
#include <stddef.h>

/* M_PI ist nicht Teil von ISO-C (-std=c11) -> eigene Konstante. */
#ifndef LM_PI
#define LM_PI 3.14159265358979323846f
#endif

void shot_config_defaults(shot_config_t *cfg)
{
    if (!cfg) return;
    cfg->fft_size            = 1024;
    cfg->fft_hop             = 512;
    cfg->sample_rate_hz      = 40000.0f;

    cfg->club_win_start_ms   = -60;
    cfg->club_win_end_ms     = -5;
    cfg->club_median_spectra = 3;
    cfg->ball_win_start_ms   = 3;
    cfg->ball_win_end_ms     = 60;

    cfg->clutter_cutoff_hz   = 1100.0f;
    cfg->ball_min_hz         = 2500.0f;
    cfg->peak_snr_db         = 10.0f;

    cfg->smash_min           = 1.0f;
    cfg->smash_max           = 1.6f;

    cfg->cosine_correction_deg = 0.0f; /* Phase 1: keine Korrektur */
}

int shot_analyze(const float *samples, size_t n, size_t impact_index,
                 const shot_config_t *cfg, shot_result_t *out)
{
    (void)samples; (void)n; (void)impact_index; (void)cfg;
    if (out) {
        out->valid           = 0;
        out->club_speed_ms   = 0.0f;
        out->ball_speed_ms   = 0.0f;
        out->smash           = 0.0f;
        out->conf_club       = 0.0f;
        out->conf_ball       = 0.0f;
        out->smash_uncertain = 0;
    }
    return -1; /* not implemented — Schritt 3 */
}

float shot_cosine_correct(float radial_ms, float angle_deg)
{
    /* Radial gemessen = wahr * cos(angle) -> wahr = radial / cos(angle).
     * Phase 1: angle_deg == 0 -> Identität. */
    if (angle_deg == 0.0f) return radial_ms;
    float c = cosf(angle_deg * LM_PI / 180.0f);
    if (c <= 1e-6f) return radial_ms; /* degeneriert: keine Korrektur */
    return radial_ms / c;
}
