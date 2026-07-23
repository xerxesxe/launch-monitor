/*
 * shot_analyzer.c — Kern-Algorithmus (Übergabe Abschnitt 4).
 *
 * 1. Spektrogramm über das Impact-Fenster (sg_compute).
 * 2. Schläger: höchster gültiger Peak in [club_win], Median über die letzten
 *    3 Spektren vor Impact (robust gegen die eine Rand-Frame-Faltung).
 * 3. Ball: stärkster gültiger Peak >= ball_min_hz in [ball_win], nur akzeptiert
 *    wenn über mehrere Spektren konsistent (unterdrückt Rausch-Fehlpeaks ->
 *    "kein Ball-Peak => Event verwerfen").
 * 4. Smash = Ball/Schläger, Plausibilität, Confidence pro Metrik.
 *
 * shot_config_defaults/shot_cosine_correct siehe unten. Cosinus-Korrektur ist
 * in Phase 1 Identität (Winkel 0).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "shot_analyzer.h"
#include "spectrogram.h"
#include "peak.h"
#include "confidence.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>

#ifndef LM_PI
#define LM_PI 3.14159265358979323846f
#endif

/* Tuning der Analyse (bewusst hier lokal; am realen Aufbau nachziehen). */
#define SA_SPEED_TOL_MS      1.0f   /* Konsistenz-Toleranz [m/s] */
#define SA_BALL_MIN_CONSIST  2      /* Ball nur gültig ab so vielen Spektren */
#define SA_CLUB_V_MIN        10.0f
#define SA_CLUB_V_MAX        80.0f
#define SA_BALL_V_MIN        10.0f
#define SA_BALL_V_MAX        130.0f

void shot_config_defaults(shot_config_t *cfg)
{
    if (!cfg) return;
    cfg->fft_size            = 1024;
    cfg->fft_hop             = 512;
    cfg->sample_rate_hz      = 40000.0f;
    cfg->doppler_hz_per_mps  = 161.0f;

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

static int fcmp(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

/* Median einer kleinen Kopie (verändert das Original nicht). */
static float median_of(const float *v, int k)
{
    if (k <= 0) return 0.0f;
    float tmp[8];
    float *buf = (k <= 8) ? tmp : (float *)malloc((size_t)k * sizeof(float));
    if (!buf) return v[0];
    for (int i = 0; i < k; ++i) buf[i] = v[i];
    qsort(buf, (size_t)k, sizeof(float), fcmp);
    float m = (k & 1) ? buf[k / 2] : 0.5f * (buf[k / 2 - 1] + buf[k / 2]);
    if (buf != tmp) free(buf);
    return m;
}

int shot_analyze(const float *samples, size_t n, size_t impact_index,
                 const shot_config_t *cfg, shot_result_t *out)
{
    if (out) {
        out->valid = 0; out->club_speed_ms = 0.0f; out->ball_speed_ms = 0.0f;
        out->smash = 0.0f; out->conf_club = 0.0f; out->conf_ball = 0.0f;
        out->smash_uncertain = 0;
    }
    if (!samples || !cfg || !out) return -1;

    const float fs = cfg->sample_rate_hz;
    const float k  = cfg->doppler_hz_per_mps;
    if (fs <= 0.0f || k <= 0.0f) return -1;

    sg_params_t sp = { cfg->fft_size, cfg->fft_hop, fs };
    sg_spectrogram_t sg;
    if (sg_compute(samples, n, &sp, &sg) != 0) return -1;

    const float bin_hz = fs / (float)cfg->fft_size;
    const float nyq    = fs * 0.5f;

    /* Puffer für Peak-Kandidaten (max. n_frames). */
    float *club_sp  = (float *)malloc((size_t)sg.n_frames * sizeof(float));
    float *club_snr = (float *)malloc((size_t)sg.n_frames * sizeof(float));
    float *ball_sp  = (float *)malloc((size_t)sg.n_frames * sizeof(float));
    float *ball_snr = (float *)malloc((size_t)sg.n_frames * sizeof(float));
    if (!club_sp || !club_snr || !ball_sp || !ball_snr) {
        free(club_sp); free(club_snr); free(ball_sp); free(ball_snr);
        sg_free(&sg);
        return -1;
    }

    int club_n = 0, ball_n = 0, ball_win_frames = 0;

    for (int f = 0; f < sg.n_frames; ++f) {
        float center = (float)f * (float)cfg->fft_hop + (float)cfg->fft_size * 0.5f;
        float t_ms = 1000.0f * (center - (float)impact_index) / fs;
        const float *spec = &sg.mag[(size_t)f * (size_t)sg.n_bins];
        peak_t pk;

        /* Schläger-Fenster. */
        if (t_ms >= (float)cfg->club_win_start_ms && t_ms <= (float)cfg->club_win_end_ms) {
            if (peak_find(spec, sg.n_bins, bin_hz, cfg->clutter_cutoff_hz, nyq,
                          cfg->peak_snr_db, &pk)) {
                club_sp[club_n]  = pk.freq_hz / k;
                club_snr[club_n] = pk.snr_db;
                ++club_n;
            }
        }

        /* Ball-Fenster. */
        if (t_ms >= (float)cfg->ball_win_start_ms && t_ms <= (float)cfg->ball_win_end_ms) {
            ++ball_win_frames;
            if (peak_find(spec, sg.n_bins, bin_hz, cfg->ball_min_hz, nyq,
                          cfg->peak_snr_db, &pk)) {
                ball_sp[ball_n]  = pk.freq_hz / k;
                ball_snr[ball_n] = pk.snr_db;
                ++ball_n;
            }
        }
    }

    /* --- Schläger: Median über die letzten <=3 Spektren vor Impact --- */
    int club_found = 0;
    float club_speed = 0.0f, club_conf = 0.0f;
    if (club_n > 0) {
        int take = club_n < cfg->club_median_spectra ? club_n : cfg->club_median_spectra;
        const float *last = &club_sp[club_n - take];      /* letzte "take" Frames */
        const float *lsnr = &club_snr[club_n - take];
        club_speed = median_of(last, take);
        int consistent = 0;
        for (int i = 0; i < take; ++i)
            if (fabsf(last[i] - club_speed) <= SA_SPEED_TOL_MS) ++consistent;
        conf_inputs_t ci = {
            .snr_db = median_of(lsnr, take),
            .n_consistent = consistent,
            .n_expected = take,
            .plausible = (club_speed >= SA_CLUB_V_MIN && club_speed <= SA_CLUB_V_MAX)
        };
        club_conf = confidence_score(&ci);
        club_found = 1;
    }

    /* --- Ball: stärkster Peak, nur gültig wenn über Spektren konsistent --- */
    int ball_found = 0;
    float ball_speed = 0.0f, ball_conf = 0.0f;
    if (ball_n > 0) {
        int best = 0;
        for (int i = 1; i < ball_n; ++i)
            if (ball_snr[i] > ball_snr[best]) best = i;
        int consistent = 0;
        for (int i = 0; i < ball_n; ++i)
            if (fabsf(ball_sp[i] - ball_sp[best]) <= SA_SPEED_TOL_MS) ++consistent;

        if (consistent >= SA_BALL_MIN_CONSIST) {
            ball_speed = ball_sp[best];
            conf_inputs_t bi = {
                .snr_db = ball_snr[best],
                .n_consistent = consistent,
                .n_expected = ball_win_frames > 0 ? ball_win_frames : consistent,
                .plausible = (ball_speed >= SA_BALL_V_MIN && ball_speed <= SA_BALL_V_MAX)
            };
            ball_conf = confidence_score(&bi);
            ball_found = 1;
        }
    }

    /* --- Zusammenführen: Ball-Peak ist die Gültigkeitsbedingung --- */
    if (ball_found) {
        out->ball_speed_ms = shot_cosine_correct(ball_speed, cfg->cosine_correction_deg);
        out->conf_ball = ball_conf;
        out->valid = 1;
    }
    if (club_found) {
        out->club_speed_ms = shot_cosine_correct(club_speed, cfg->cosine_correction_deg);
        out->conf_club = club_conf;
    }
    if (ball_found && club_found && club_speed > 0.0f) {
        float smash = out->ball_speed_ms / out->club_speed_ms;
        out->smash = smash;
        out->smash_uncertain = (smash < cfg->smash_min || smash > cfg->smash_max) ? 1 : 0;
    }

    free(club_sp); free(club_snr); free(ball_sp); free(ball_snr);
    sg_free(&sg);
    return 0;
}

float shot_cosine_correct(float radial_ms, float angle_deg)
{
    if (angle_deg == 0.0f) return radial_ms;
    float c = cosf(angle_deg * LM_PI / 180.0f);
    if (c <= 1e-6f) return radial_ms;
    return radial_ms / c;
}
