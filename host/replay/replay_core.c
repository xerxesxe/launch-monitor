/*
 * replay_core.c — siehe replay_core.h (ADR-57).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "replay_core.h"
#include "shot_tuning.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Statische Scratches wie in der Firmware — dieselben Deckel, damit ein
 * Replay auch an denselben Grenzen scheitert wie das Gerät. */
SG_SCRATCH_DEFINE(s_sg, LM_FFT_SIZE, LM_SG_MAX_FRAMES);
SHOT_SCRATCH_DEFINE(s_shot, &s_sg, LM_FFT_SIZE, LM_SG_MAX_FRAMES);
static float s_win[LM_WINDOW_SAMPLES];
static int   s_sg_ready = 0;

int replay_load(const char *path, uint16_t **out, size_t *n)
{
    if (!path || !out || !n) return -1;
    *out = NULL; *n = 0;

    FILE *f = fopen(path, "r");
    if (!f) return -1;

    size_t cap = 16384, cnt = 0;
    uint16_t *buf = (uint16_t *)malloc(cap * sizeof(uint16_t));
    if (!buf) { fclose(f); return -1; }

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        for (char *p = line; *p; ) {
            char *end;
            long v = strtol(p, &end, 10);
            if (end == p) { ++p; continue; }        /* kein Zahlanfang */
            if (v < 0 || v > 0xFFFF) { free(buf); fclose(f); return -2; }
            if (cnt == cap) {
                cap *= 2;
                uint16_t *nb = (uint16_t *)realloc(buf, cap * sizeof(uint16_t));
                if (!nb) { free(buf); fclose(f); return -1; }
                buf = nb;
            }
            buf[cnt++] = (uint16_t)v;
            p = end;
        }
    }
    fclose(f);
    if (cnt == 0) { free(buf); return -3; }
    *out = buf;
    *n = cnt;
    return 0;
}

int replay_analyze_at(const uint16_t *codes, size_t n, size_t impact,
                      const shot_config_t *cfg, shot_result_t *out)
{
    if (!codes || !cfg || !out) return -1;
    const size_t pre  = (size_t)LM_WINDOW_PRE_SAMPLES;
    const size_t post = (size_t)LM_WINDOW_POST_SAMPLES;
    if (impact < pre || impact + post > n) return -1;

    if (!s_sg_ready) {
        if (sg_init(&s_sg) != 0) return -1;
        s_sg_ready = 1;
    }

    /* Normierung EXAKT wie lm_ring_snapshot (ADR-32): Fenster-Mittelwert
     * abziehen (der MAX9814-Arbeitspunkt ist kein fester Offset), auf ±1
     * skalieren. Wer hier abweicht, tunt am Host etwas anderes als das, was
     * die Firmware rechnet — und genau dagegen ist dieses Tool gebaut. */
    const size_t start = impact - pre;
    double sum = 0.0;
    for (size_t i = 0; i < pre + post; ++i) sum += (double)codes[start + i];
    const float mean = (float)(sum / (double)(pre + post));
    /* 4096 = 2^12: dieselbe Full-Scale wie dsp_task (1 << LM_ADC_BITS) und
     * mock_defaults. LM_ADC_BITS lebt in firmware/main/config.h (Hardware-
     * Sicht), die hier bewusst nicht eingezogen wird. */
    const float inv = 1.0f / 4096.0f;
    for (size_t i = 0; i < pre + post; ++i)
        s_win[i] = ((float)codes[start + i] - mean) * inv;

    return shot_analyze(s_win, pre + post, pre, cfg, &s_shot, out);
}

/* Sortierschlüssel für "bester Fehlschlag": erst Ball-, dann Club-Frames. */
static long fail_key(const shot_result_t *r)
{
    return (long)r->ball_frames * 1000 + r->club_frames;
}

int replay_scan(const uint16_t *codes, size_t n, const shot_config_t *cfg,
                float step_ms, replay_scan_t *out)
{
    if (!codes || !cfg || !out) return -1;
    memset(out, 0, sizeof(*out));
    if (step_ms <= 0.0f) step_ms = 1.0f;

    const size_t pre  = (size_t)LM_WINDOW_PRE_SAMPLES;
    const size_t post = (size_t)LM_WINDOW_POST_SAMPLES;
    if (n < pre + post) return -2;                  /* Aufzeichnung zu kurz */

    const size_t step =
        (size_t)(step_ms / 1000.0f * cfg->sample_rate_hz);
    const size_t s = step > 0 ? step : 1;

    float best_conf = -1.0f;
    long  best_fail = -1;

    for (size_t impact = pre; impact + post <= n; impact += s) {
        shot_result_t r;
        if (replay_analyze_at(codes, n, impact, cfg, &r) != 0) continue;
        ++out->n_tried;
        if (r.valid) {
            ++out->n_valid;
            if (r.conf_ball > best_conf) {
                best_conf = r.conf_ball;
                out->best = r;
                out->best_impact = impact;
            }
        } else {
            if ((int)r.reject >= 0 && (int)r.reject < 8)
                ++out->rej_count[(int)r.reject];
            if (out->n_valid == 0 && fail_key(&r) > best_fail) {
                best_fail = fail_key(&r);
                out->best = r;
                out->best_impact = impact;
            }
        }
    }
    return (out->n_tried > 0) ? 0 : -2;
}
