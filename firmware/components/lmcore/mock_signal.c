/*
 * mock_signal.c — synthetischer Schuss als ADC-Codes. Siehe mock_signal.h
 * (ADR-38).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "mock_signal.h"
#include "shot_tuning.h"

#include <math.h>

#ifndef LM_PI
#define LM_PI 3.14159265358979323846
#endif

static float urand(unsigned *st)
{
    unsigned x = *st ? *st : 0x1234567u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *st = x;
    return ((float)x / (float)0xFFFFFFFFu) * 2.0f - 1.0f;
}

void mock_defaults(mock_cfg_t *cfg, float sample_rate_hz)
{
    if (!cfg) return;
    cfg->sample_rate_hz     = sample_rate_hz;
    cfg->doppler_hz_per_mps = LM_DOPPLER_HZ_PER_MPS;

    cfg->club_v_start   = 27.0f;
    cfg->club_v_end     = 42.0f;      /* Ground Truth am Impact */
    cfg->club_chirp_ms  = 200.0f;
    cfg->club_amp       = 0.30f;

    cfg->ball_v         = 60.0f;      /* Ground Truth Abflug */
    /* Luftwiderstand bei 60 m/s, gleiche Herleitung wie synth_ball_decel(). */
    cfg->ball_decel     = -0.0172f;
    cfg->ball_start_ms  = 0.5f;
    cfg->ball_duration_ms = 60.0f;
    cfg->ball_amp       = 0.45f;
    cfg->ball_r0_m      = 2.0f;

    cfg->impact_amp     = 0.55f;
    cfg->impact_ms      = 1.5f;
    cfg->noise_rms      = 0.015f;

    /* Mikrofon: leises Umgebungsgeraeusch, lauter kurzer Knack (ADR-39). */
    cfg->mic_noise_rms   = 0.010f;
    cfg->mic_impact_amp  = 0.80f;
    cfg->mic_impact_ms   = 3.0f;

    cfg->adc_full_scale = 4096.0f;
    /* MAX9814 sitzt auf ~1,25 V; bei 3,3 V Referenz und 12 bit sind das
     * 1,25/3,3*4096 = 1551 Codes. */
    cfg->adc_bias_code  = 1551.0f;

    cfg->seed           = 20260726u;
}

int mock_init(mock_state_t *st, const mock_cfg_t *cfg)
{
    if (!st || !cfg) return -1;
    st->ph_club = 0.0;
    st->ph_ball = 0.0;
    st->rng = cfg->seed;
    st->pos = 0;
    return 0;
}

size_t mock_total_samples(const mock_cfg_t *cfg, float pre_ms, float post_ms)
{
    if (!cfg || cfg->sample_rate_hz <= 0.0f) return 0;
    const double n = ((double)pre_ms + (double)post_ms) / 1000.0
                   * (double)cfg->sample_rate_hz;
    if (!(n > 0.0)) return 0;            /* negativ/NaN -> 0, nicht 1,8e19 */
    return (size_t)(n + 0.5);
}

int mock_fill(mock_state_t *st, const mock_cfg_t *cfg, size_t impact_index,
              uint16_t *out, size_t n)
{
    if (!st || !cfg) return -1;
    if (n == 0) return 0;
    if (!out) return -1;
    if (cfg->sample_rate_hz <= 0.0f) return -1;
    if (cfg->adc_full_scale <= 1.0f) return -1;

    const double fs = cfg->sample_rate_hz;
    const double dt_ms = 1000.0 / fs;
    const double k = cfg->doppler_hz_per_mps;
    const double club_slope = (cfg->club_chirp_ms > 0.0f)
        ? ((double)cfg->club_v_end - (double)cfg->club_v_start)
          / (double)cfg->club_chirp_ms
        : 0.0;
    const double bt0 = cfg->ball_start_ms;
    const double bt1 = bt0 + (double)cfg->ball_duration_ms;
    const double noise_a = (double)cfg->noise_rms * 1.7320508075688772;
    /* Aussteuerungsreserve: kleinerer Abstand des Arbeitspunkts zu den beiden
     * Schienen, damit nichts klemmt. Vergleich und Zweig nutzen dieselbe Formel
     * (NIT 8), und ein Arbeitspunkt außerhalb des Bereichs ergibt 0 statt einer
     * negativen Reserve (die das Signal invertiert hätte). */
    double head_lo = (double)cfg->adc_bias_code;
    double head_hi = (double)cfg->adc_full_scale - 1.0 - (double)cfg->adc_bias_code;
    if (head_lo < 0.0) head_lo = 0.0;
    if (head_hi < 0.0) head_hi = 0.0;
    const double headroom = (head_lo < head_hi) ? head_lo : head_hi;

    for (size_t i = 0; i < n; ++i, ++st->pos) {
        const double t = ((double)st->pos - (double)impact_index) * dt_ms;
        double v = 0.0;

        /* Schläger: beschleunigt, endet am Impact. */
        if (cfg->club_amp != 0.0f && t >= -(double)cfg->club_chirp_ms && t <= 0.0) {
            const double vc = (double)cfg->club_v_end + club_slope * t;
            st->ph_club += 2.0 * LM_PI * vc * k / fs;
            v += (double)cfg->club_amp * sin(st->ph_club);
        }

        /* Ball: verzögert, Amplitude ~1/R^2. */
        if (cfg->ball_amp != 0.0f && t >= bt0 && t <= bt1) {
            const double vb = (double)cfg->ball_v + (double)cfg->ball_decel * t;
            st->ph_ball += 2.0 * LM_PI * vb * k / fs;
            double amp = (double)cfg->ball_amp;
            if (cfg->ball_r0_m > 0.0f) {
                const double dist = (double)cfg->ball_v * (t - bt0) / 1000.0;
                const double R = (double)cfg->ball_r0_m + dist;
                amp *= ((double)cfg->ball_r0_m * (double)cfg->ball_r0_m) / (R * R);
            }
            v += amp * sin(st->ph_ball);
        }

        /* Impact-Knack. impact_ms > 0 ist Pflicht: sonst exp(-0/0) = NaN, und
         * die Klemmung unten fängt NaN nicht (NIT 7). */
        if (t >= 0.0 && cfg->impact_ms > 0.0f && t <= (double)cfg->impact_ms) {
            const double r = urand(&st->rng);
            if (cfg->impact_amp != 0.0f) {
                const double env = exp(-t / ((double)cfg->impact_ms * 0.33));
                v += (double)cfg->impact_amp * env * r;
            }
        }

        /* Rauschen (immer ziehen -> Strom bleibt parameterunabhängig). */
        {
            const double r = urand(&st->rng);
            if (noise_a != 0.0) v += noise_a * r;
        }

        /* Auf ADC-Codes abbilden und klemmen. */
        double code = (double)cfg->adc_bias_code + v * headroom;
        if (code < 0.0) code = 0.0;
        const double maxc = (double)cfg->adc_full_scale - 1.0;
        if (code > maxc) code = maxc;
        out[i] = (uint16_t)(code + 0.5);
    }
    return 0;
}

int mock_fill_mic(mock_state_t *st, const mock_cfg_t *cfg, size_t impact_index,
                  float *out, size_t n)
{
    if (!st || !cfg) return -1;
    if (n == 0) return 0;
    if (!out) return -1;
    if (cfg->sample_rate_hz <= 0.0f) return -1;

    const double fs = cfg->sample_rate_hz;
    const double dt_ms = 1000.0 / fs;
    const double noise_a = (double)cfg->mic_noise_rms * 1.7320508075688772;

    for (size_t i = 0; i < n; ++i, ++st->pos) {
        const double t = ((double)st->pos - (double)impact_index) * dt_ms;
        double v = noise_a * urand(&st->rng);

        /* Knack: schneller Anstieg, exponentieller Abfall.
         * mic_impact_ms > 0 ist Pflicht (NIT 7, sonst NaN im Mikrofonstrom —
         * was direkt in den überempfindlichen Trigger-Zustand führte). */
        if (cfg->mic_impact_amp != 0.0f && t >= 0.0 && cfg->mic_impact_ms > 0.0f
            && t <= (double)cfg->mic_impact_ms) {
            const double env = exp(-t / ((double)cfg->mic_impact_ms * 0.3));
            v += (double)cfg->mic_impact_amp * env * urand(&st->rng);
        }

        if (v >  1.0) v =  1.0;
        if (v < -1.0) v = -1.0;
        out[i] = (float)v;
    }
    return 0;
}
