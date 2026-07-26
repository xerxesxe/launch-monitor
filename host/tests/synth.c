/*
 * synth.c — In-Memory-Synthese synthetischer Doppler-Schüsse.
 * Siehe synth.h (ADR-21, ADR-22).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "synth.h"
#include "shot_tuning.h"

#include <math.h>
#include <stdlib.h>

#ifndef LM_PI
#define LM_PI 3.14159265358979323846
#endif

/* xorshift32 -> [-1, 1). Eigener Zustand pro Strom. */
static float urand(unsigned *st)
{
    unsigned x = *st ? *st : 0x1234567u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *st = x;
    return ((float)x / (float)0xFFFFFFFFu) * 2.0f - 1.0f;
}

float synth_ball_decel(float v_ms)
{
    /* a = -0.5 * rho * Cd * A * v^2 / m   [m/s^2]  -> /1000 fuer m/s pro ms */
    const double rho = 1.225, cd = 0.25, m = 0.04593;
    const double d = 0.0427, A = LM_PI * d * d / 4.0;
    const double a = -0.5 * rho * cd * A * (double)v_ms * (double)v_ms / m;
    return (float)(a / 1000.0);
}

void synth_defaults(synth_params_t *p)
{
    if (!p) return;
    p->sample_rate_hz    = (float)LM_ADC_SAMPLE_RATE_HZ;
    p->hz_per_mps        = LM_DOPPLER_HZ_PER_MPS;

    /* Geometrie aus der EINEN Quelle — die Tests prüfen damit dieselbe
     * Fenstergeometrie, die auch geflasht wird (ADR-3). */
    p->pre_impact_ms     = (float)LM_WINDOW_PRE_MS;
    p->post_impact_ms    = (float)LM_WINDOW_POST_MS;

    p->club_v_start      = 25.0f;
    p->club_v_end        = 42.0f;      /* Ground Truth am Impact */
    p->club_chirp_ms     = 200.0f;
    p->club_curv         = 0.0f;
    p->club_amp          = 0.30f;
    p->club_follow_ms    = 0.0f;      /* 0 = Signal endet am Impact */

    p->ball_v            = 60.0f;      /* Ground Truth Abflug */
    p->ball_decel        = synth_ball_decel(60.0f);
    p->ball_start_ms     = 0.5f;
    p->ball_duration_ms  = 75.0f;
    p->ball_amp          = 0.50f;
    p->ball_r0_m         = 2.0f;       /* Radar ~2 m vom Ball (typischer Aufbau) */

    p->ball2_v           = 0.0f;
    p->ball2_amp         = 0.0f;

    p->impact_amp        = 0.60f;
    p->impact_ms         = 1.5f;
    p->impact_tau_ms     = 0.5f;

    p->noise_rms         = 0.02f;
    p->hum_amp           = 0.01f;
    p->hum_hz            = 50.0f;

    p->club_h2_amp       = 0.0f;

    p->clip              = 0;
    p->clip_level        = 1.0f;

    p->seed              = 12345u;
    p->seed_impact       = 6789u;
}

int synth_generate(const synth_params_t *p, synth_shot_t *out)
{
    if (!p || !out || p->sample_rate_hz <= 0.0f) return -1;

    const double fs = p->sample_rate_hz;
    const double dt_ms = 1000.0 / fs;
    const size_t n_pre  = (size_t)lround((double)p->pre_impact_ms  / 1000.0 * fs);
    const size_t n_post = (size_t)lround((double)p->post_impact_ms / 1000.0 * fs);
    const size_t n = n_pre + n_post;
    if (n == 0) return -1;

    float *buf = (float *)malloc(n * sizeof(float));
    if (!buf) return -1;

    const double k = p->hz_per_mps;
    const double club_slope = (p->club_chirp_ms > 0.0f)
        ? ((double)p->club_v_end - (double)p->club_v_start) / (double)p->club_chirp_ms
        : 0.0;
    const double ball_t0 = p->ball_start_ms;
    const double ball_t1 = ball_t0 + p->ball_duration_ms;

    /* Phasenakkumulatoren — erlauben beliebige Geschwindigkeitsprofile. */
    double ph_club = 0.0, ph_ball = 0.0, ph_ball2 = 0.0;
    unsigned st_noise = p->seed, st_imp = p->seed_impact;
    const double noise_a = p->noise_rms * 1.7320508075688772; /* rms -> Uniform */

    for (size_t i = 0; i < n; ++i) {
        const double t_abs_s = (double)i / fs;
        const double t = ((double)i - (double)n_pre) * dt_ms;   /* ms rel. Impact */
        double v = 0.0;

        /* --- Schlägerkopf: aktiv [-chirp, +follow] ---------------------- */
        if (p->club_amp != 0.0f && t >= -(double)p->club_chirp_ms
            && t <= (double)p->club_follow_ms) {
            /* Nach dem Impact haelt der Kopf naeherungsweise seine
             * Geschwindigkeit (Energieabgabe an den Ball vernachlaessigt). */
            const double tc = (t > 0.0) ? 0.0 : t;
            const double vc = (double)p->club_v_end + club_slope * tc
                            + (double)p->club_curv * tc * tc;
            const double f = vc * k;
            ph_club += 2.0 * LM_PI * f / fs;
            v += (double)p->club_amp * sin(ph_club);
            if (p->club_h2_amp != 0.0f)
                v += (double)p->club_h2_amp * sin(2.0 * ph_club);
        }

        /* --- Ball: aktiv [ball_t0, ball_t1], verzögert ------------------ */
        if (p->ball_amp != 0.0f && t >= ball_t0 && t <= ball_t1) {
            const double vb = (double)p->ball_v + (double)p->ball_decel * t;
            ph_ball += 2.0 * LM_PI * vb * k / fs;
            double amp = (double)p->ball_amp;
            if (p->ball_r0_m > 0.0f) {
                /* 1/R^2: R waechst mit der geflogenen Strecke. */
                const double dist = (double)p->ball_v * (t - ball_t0) / 1000.0;
                const double R = (double)p->ball_r0_m + dist;
                amp *= ((double)p->ball_r0_m * (double)p->ball_r0_m) / (R * R);
            }
            v += amp * sin(ph_ball);
        }

        /* --- zweiter Ball-Ton (Doppel-Peak), gleicher Abfall ------------ */
        if (p->ball2_amp != 0.0f && t >= ball_t0 && t <= ball_t1) {
            ph_ball2 += 2.0 * LM_PI * (double)p->ball2_v * k / fs;
            double amp2 = (double)p->ball2_amp;
            if (p->ball_r0_m > 0.0f) {
                const double dist = (double)p->ball2_v * (t - ball_t0) / 1000.0;
                const double R = (double)p->ball_r0_m + dist;
                amp2 *= ((double)p->ball_r0_m * (double)p->ball_r0_m) / (R * R);
            }
            v += amp2 * sin(ph_ball2);
        }

        /* --- Impact-Knack: EIGENER RNG-Strom (ADR-22) ------------------- */
        if (t >= 0.0 && t <= (double)p->impact_ms) {
            const double r = urand(&st_imp);          /* immer ziehen */
            if (p->impact_amp != 0.0f) {
                const double amp = (double)p->impact_amp *
                    (p->impact_tau_ms > 0.0f ? exp(-t / (double)p->impact_tau_ms) : 1.0);
                v += amp * r;
            }
        }

        /* --- Rauschen + Brumm ------------------------------------------ */
        {
            const double r = urand(&st_noise);        /* immer ziehen */
            if (noise_a != 0.0) v += noise_a * r;
        }
        if (p->hum_amp != 0.0f)
            v += (double)p->hum_amp * sin(2.0 * LM_PI * p->hum_hz * t_abs_s);

        if (p->clip) {
            const double lvl = p->clip_level;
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
