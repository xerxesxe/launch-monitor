/*
 * lm_trigger.c — Impact-Trigger. Siehe lm_trigger.h (ADR-33, ADR-34).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_trigger.h"
#include "shot_tuning.h"

#include <math.h>

void lm_trigger_defaults(lm_trigger_cfg_t *cfg, float sample_rate_hz)
{
    if (!cfg) return;
    cfg->sample_rate_hz = sample_rate_hz;
    cfg->threshold_db   = LM_TRIGGER_THRESHOLD_DB;
    cfg->debounce_ms    = (float)LM_TRIGGER_DEBOUNCE_MS;
    cfg->warmup_ms      = LM_TRIGGER_WARMUP_MS;
    cfg->bg_tau_ms      = LM_TRIGGER_BG_TAU_MS;
    /* 2 ms Sub-Blöcke: fein genug, damit die Trigger-Position das
     * Analysefenster nicht verschiebt, grob genug für einen stabilen RMS. */
    cfg->block_samples  = (int)(sample_rate_hz * 0.002f);
    if (cfg->block_samples < 8) cfg->block_samples = 8;
    cfg->bg_floor       = LM_TRIGGER_BG_FLOOR;
    cfg->hysteresis_db  = LM_TRIGGER_HYSTERESIS_DB;
}

int lm_trigger_init(lm_trigger_t *t, const lm_trigger_cfg_t *cfg)
{
    if (!t || !cfg) return -1;
    t->bg_rms = 0.0f;
    t->elapsed_samples = 0.0;
    t->cooldown_until = -1.0;
    t->fill = 0;
    t->acc = 0.0f;
    t->primed = 0;
    t->armed = 1;
    return 0;
}

float lm_trigger_background(const lm_trigger_t *t)
{
    return t ? t->bg_rms : 0.0f;
}

double lm_trigger_elapsed(const lm_trigger_t *t)
{
    return t ? t->elapsed_samples : 0.0;
}

int lm_trigger_feed(lm_trigger_t *t, const lm_trigger_cfg_t *cfg,
                    const float *samples, size_t n, double *trigger_pos)
{
    if (!t || !cfg) return -1;
    if (n == 0) return 0;
    if (!samples) return -1;
    if (cfg->sample_rate_hz <= 0.0f || cfg->block_samples <= 0) return -1;

    const float bg_floor = (cfg->bg_floor > 0.0f) ? cfg->bg_floor : 1e-7f;
    const double warmup_samples =
        (double)cfg->warmup_ms / 1000.0 * (double)cfg->sample_rate_hz;
    const double debounce_samples =
        (double)cfg->debounce_ms / 1000.0 * (double)cfg->sample_rate_hz;
    /* EMA-Koeffizient pro Sub-Block aus der Zeitkonstante. */
    const double block_ms = (double)cfg->block_samples * 1000.0
                          / (double)cfg->sample_rate_hz;
    float alpha = (cfg->bg_tau_ms > 0.0f)
        ? (float)(1.0 - exp(-block_ms / (double)cfg->bg_tau_ms))
        : 1.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    if (alpha < 0.0f) alpha = 0.0f;

    int fired = 0;

    for (size_t i = 0; i < n; ++i) {
        const float s = samples[i];
        t->acc += s * s;
        ++t->fill;
        t->elapsed_samples += 1.0;

        if (t->fill < cfg->block_samples) continue;

        const float rms = sqrtf(t->acc / (float)t->fill);
        t->acc = 0.0f;
        t->fill = 0;

        const int in_warmup = (t->elapsed_samples < warmup_samples);
        const int in_cooldown = (t->cooldown_until >= 0.0 &&
                                 t->elapsed_samples < t->cooldown_until);

        const float ref = (t->bg_rms > bg_floor) ? t->bg_rms : bg_floor;
        const float jump_db = 20.0f * log10f((rms > 0.0f ? rms : 1e-12f) / ref);

        /* Re-Arm: der Pegel muss erst wieder abfallen (ADR-35). */
        if (!t->armed && jump_db < cfg->threshold_db - cfg->hysteresis_db)
            t->armed = 1;

        /* Der Hintergrund muss PLAUSIBEL sein, nicht bloß der Warmlauf
         * abgelaufen (ADR-44). Das I2S liefert nach dem Start zunächst Nullen;
         * mit bg_rms am Boden läge die Auslöseschwelle bei -60 dBFS, und der
         * erste Block echtes Raumrauschen wäre ein Phantom-Schuss direkt nach
         * dem Einschalten. */
        if (!in_warmup && !in_cooldown && t->primed && t->armed
            && t->bg_rms > bg_floor) {
            if (jump_db >= cfg->threshold_db) {
                /* Trigger. Position ist die Mitte des Sub-Blocks. */
                if (!fired && trigger_pos)
                    *trigger_pos = t->elapsed_samples - (double)cfg->block_samples * 0.5;
                fired = 1;
                t->armed = 0;
                t->cooldown_until = t->elapsed_samples + debounce_samples;
                /* ADR-34: Hintergrund NICHT mit dem Impact nachführen. */
                continue;
            }
        }

        /* Hintergrund nachführen — außer während der Sperrzeit (ADR-34).
         * Sonst zieht der Impact selbst den Hintergrund hoch und der nächste,
         * gleich laute Schlag löst nicht mehr aus. */
        if (!in_cooldown) {
            if (!t->primed || t->bg_rms <= bg_floor) {
                /* Solange der Pegel am Boden liegt (digitale Stille beim
                 * I2S-Anlauf), direkt übernehmen und NICHT als etabliert
                 * gelten lassen — sonst wird gegen den Boden gemessen. */
                t->bg_rms = rms;
                t->primed = (rms > bg_floor);
            } else {
                t->bg_rms += alpha * (rms - t->bg_rms);
            }
            if (isnan(t->bg_rms) || t->bg_rms < 0.0f) {
                /* NaN/negativ: Hintergrund neu aufbauen lassen, statt ihn auf
                 * 0 zu setzen (das wäre genau der überempfindliche Zustand). */
                t->bg_rms = 0.0f;
                t->primed = 0;
            }
        }
    }

    return fired;
}
