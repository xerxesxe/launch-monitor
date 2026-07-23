/*
 * synth.c — In-Memory-Synthese synthetischer Doppler-Schüsse (Test-Infra).
 *
 * Siehe synth.h. Deterministischer xorshift32-RNG, keine Datei-I/O.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "synth.h"

#include <math.h>
#include <stdlib.h>

#ifndef LM_PI
#define LM_PI 3.14159265358979323846
#endif

/* xorshift32 -> [-1, 1). */
static float urand(unsigned *st)
{
    unsigned x = *st ? *st : 0x1234567u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *st = x;
    return ((float)x / (float)0xFFFFFFFFu) * 2.0f - 1.0f;
}

void synth_defaults(synth_params_t *p)
{
    if (!p) return;
    p->sample_rate_hz    = 40000.0f;
    p->hz_per_mps        = 161.0f;

    p->pre_impact_ms     = 80.0f;
    p->post_impact_ms    = 80.0f;

    p->club_v_start      = 25.0f;   /* realistischer Chirp 25 -> 42 m/s */
    p->club_v_end        = 42.0f;
    p->club_chirp_ms     = 200.0f;
    p->club_amp          = 0.30f;

    p->ball_v            = 60.0f;
    p->ball_start_ms     = 3.0f;
    p->ball_duration_ms  = 60.0f;
    p->ball_amp          = 0.50f;
    p->ball_decay_tau_ms = 40.0f;

    p->ball2_v           = 0.0f;
    p->ball2_amp         = 0.0f;

    p->impact_amp        = 0.60f;
    p->impact_ms         = 1.5f;
    p->impact_tau_ms     = 0.5f;

    p->noise_rms         = 0.02f;
    p->hum_amp           = 0.01f;
    p->hum_hz            = 50.0f;

    p->clip              = 0;
    p->clip_level        = 1.0f;

    p->seed              = 12345u;
}

int synth_generate(const synth_params_t *p, synth_shot_t *out)
{
    if (!p || !out || p->sample_rate_hz <= 0.0f) return -1;

    const double fs = p->sample_rate_hz;
    const size_t n_pre  = (size_t)lround((double)p->pre_impact_ms  / 1000.0 * fs);
    const size_t n_post = (size_t)lround((double)p->post_impact_ms / 1000.0 * fs);
    const size_t n = n_pre + n_post;
    if (n == 0) return -1;

    float *buf = (float *)malloc(n * sizeof(float));
    if (!buf) return -1;

    const double k        = p->hz_per_mps;
    const double chirp_s  = p->club_chirp_ms / 1000.0;
    const double f0       = p->club_v_start * k;
    const double f1       = p->club_v_end   * k;
    const double ball_t0  = p->ball_start_ms / 1000.0;
    const double ball_t1  = ball_t0 + p->ball_duration_ms / 1000.0;
    const double ball_tau = p->ball_decay_tau_ms / 1000.0;
    const double f_ball   = p->ball_v  * k;
    const double f_ball2  = p->ball2_v * k;
    const double imp_t1   = p->impact_ms / 1000.0;
    const double imp_tau  = p->impact_tau_ms / 1000.0;
    const double noise_a  = p->noise_rms * 1.7320508; /* rms -> Uniform-Amplitude */

    unsigned st = p->seed;

    for (size_t i = 0; i < n; ++i) {
        const double t_abs = (double)i / fs;
        const double t_rel = ((double)i - (double)n_pre) / fs;
        double v = 0.0;

        /* Schlägerkopf-Chirp (linear), aktiv [-chirp_s, 0]. */
        if (p->club_amp != 0.0f && chirp_s > 0.0 &&
            t_rel >= -chirp_s && t_rel <= 0.0) {
            double tau = t_rel + chirp_s;              /* 0 .. chirp_s */
            double phase = 2.0 * LM_PI *
                (f0 * tau + (f1 - f0) * tau * tau / (2.0 * chirp_s));
            v += (double)p->club_amp * sin(phase);
        }

        /* Ball-Ton mit Amplitudenabfall, aktiv [ball_t0, ball_t1]. */
        if (p->ball_amp != 0.0f && t_rel >= ball_t0 && t_rel <= ball_t1) {
            double tb = t_rel - ball_t0;
            double amp = (double)p->ball_amp *
                         (ball_tau > 0.0 ? exp(-tb / ball_tau) : 1.0);
            v += amp * sin(2.0 * LM_PI * f_ball * tb);
        }

        /* Zweiter Ball-Ton (Doppel-Peak-Edge-Case). */
        if (p->ball2_amp != 0.0f && t_rel >= ball_t0 && t_rel <= ball_t1) {
            double tb = t_rel - ball_t0;
            double amp = (double)p->ball2_amp *
                         (ball_tau > 0.0 ? exp(-tb / ball_tau) : 1.0);
            v += amp * sin(2.0 * LM_PI * f_ball2 * tb);
        }

        /* Impact-Knack: kurzer gedämpfter Breitband-Burst ab t=0. */
        if (p->impact_amp != 0.0f && t_rel >= 0.0 && t_rel <= imp_t1) {
            double amp = (double)p->impact_amp *
                         (imp_tau > 0.0 ? exp(-t_rel / imp_tau) : 1.0);
            v += amp * urand(&st);
        }

        /* Weißes Rauschen + 50-Hz-Brumm. */
        if (noise_a != 0.0) v += noise_a * urand(&st);
        if (p->hum_amp != 0.0f) v += (double)p->hum_amp * sin(2.0 * LM_PI * p->hum_hz * t_abs);

        /* Clipping (Übersteuerung). */
        if (p->clip) {
            double lvl = p->clip_level;
            if (v >  lvl) v =  lvl;
            if (v < -lvl) v = -lvl;
        }

        buf[i] = (float)v;
    }

    out->samples = buf;
    out->n = n;
    out->impact_index = n_pre;
    out->sample_rate_hz = p->sample_rate_hz;
    return 0;
}

void synth_free(synth_shot_t *out)
{
    if (!out) return;
    free(out->samples);
    out->samples = NULL;
    out->n = 0;
    out->impact_index = 0;
}
