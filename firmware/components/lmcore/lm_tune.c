/*
 * lm_tune.c — Laufzeit-Tuning-Tabelle. Siehe lm_tune.h (ADR-58).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_tune.h"
#include "shot_tuning.h"

#include <string.h>

/* Reihenfolge = Anzeige-Reihenfolge. Die Grenzen sind bewusst weit genug für
 * Experimente, aber eng genug, dass kein Wert die Auswertung mathematisch
 * kippen kann (z. B. negatives Suchband, Fenster jenseits des Puffers). */
static const lm_tune_param_t PARAMS[] = {
    /* name              target                  min      max      unit      */
    { "peak_snr",        LM_TUNE_TARGET_SHOT,     6.0f,   30.0f,  "dB"      },
    { "peak_abs_min",    LM_TUNE_TARGET_SHOT,     1e-6f,  1.0f,   "mag"     },
    { "clutter_hz",      LM_TUNE_TARGET_SHOT,     0.0f,   5000.0f,"Hz"      },
    { "ball_min_hz",     LM_TUNE_TARGET_SHOT,     500.0f, 8000.0f,"Hz"      },
    { "speed_tol",       LM_TUNE_TARGET_SHOT,     0.5f,   10.0f,  "m/s"     },
    { "ball_consist",    LM_TUNE_TARGET_SHOT,     1.0f,   10.0f,  "Frames"  },
    { "club_win_start",  LM_TUNE_TARGET_SHOT,   -80.0f,  -30.0f,  "ms"      },
    { "club_win_end",    LM_TUNE_TARGET_SHOT,   -20.0f,    0.0f,  "ms"      },
    { "ball_win_start",  LM_TUNE_TARGET_SHOT,     0.0f,   10.0f,  "ms"      },
    { "ball_win_end",    LM_TUNE_TARGET_SHOT,    30.0f,   70.0f,  "ms"      },
    { "trig_db",         LM_TUNE_TARGET_TRIGGER,  6.0f,   40.0f,  "dB"      },
    { "trig_debounce",   LM_TUNE_TARGET_TRIGGER,100.0f, 2000.0f,  "ms"      },
    { "trig_hyst",       LM_TUNE_TARGET_TRIGGER,  0.0f,   20.0f,  "dB"      },
    { "trig_bg_tau",     LM_TUNE_TARGET_TRIGGER, 50.0f, 5000.0f,  "ms"      },
};

#define N_PARAMS ((int)(sizeof(PARAMS) / sizeof(PARAMS[0])))

int lm_tune_count(void) { return N_PARAMS; }

const lm_tune_param_t *lm_tune_param(int idx)
{
    return (idx >= 0 && idx < N_PARAMS) ? &PARAMS[idx] : (const lm_tune_param_t *)0;
}

int lm_tune_find(const char *name)
{
    if (!name || !name[0]) return -1;
    for (int i = 0; i < N_PARAMS; ++i)
        if (strcmp(PARAMS[i].name, name) == 0) return i;
    return -1;
}

/* Frames, die vollständig in ein Fenster von `ms` Millisekunden passen —
 * dieselbe Schranke wie LM_WIN_MAX_FRAMES, nur zur Laufzeit auf den
 * KANDIDATEN-Werten gerechnet. */
static int win_max_frames(float ms, const shot_config_t *c)
{
    const float samples = ms / 1000.0f * c->sample_rate_hz;
    if (samples < (float)c->fft_size) return 0;
    return (int)((samples - (float)c->fft_size) / (float)c->fft_hop) + 1;
}

/* Konsistenz einer Kandidaten-Config. Genau die Bedingungen, die
 * test_config_bridge für die Compile-Zeit-Werte festhält — ohne diese Prüfung
 * könnte `set` zur Laufzeit einen Zustand bauen, den der Analyzer nur noch
 * mit SHOT_REJ_SPECTROGRAM beantwortet, und der Nutzer wüsste nicht warum. */
static int shot_cfg_consistent(const shot_config_t *c)
{
    const float frame_ms = 1000.0f * (float)c->fft_size / c->sample_rate_hz;

    if (c->club_win_end_ms <= c->club_win_start_ms) return 0;
    if (c->ball_win_end_ms <= c->ball_win_start_ms) return 0;
    /* Überlappende Fenster: derselbe Frame zählte als Schläger UND Ball. */
    if (c->club_win_end_ms > c->ball_win_start_ms) return 0;
    /* Jedes Fenster muss mindestens einen Frame fassen. */
    if (c->club_win_end_ms - c->club_win_start_ms < frame_ms) return 0;
    if (c->ball_win_end_ms - c->ball_win_start_ms < frame_ms) return 0;
    /* Frame-Budget: der statische Scratch ist auf LM_SG_MAX_FRAMES gedeckelt
     * (ADR-54). Mehr Fensterframes → jede Analyse scheitert hart. */
    if (win_max_frames(c->club_win_end_ms - c->club_win_start_ms, c) +
        win_max_frames(c->ball_win_end_ms - c->ball_win_start_ms, c)
            > LM_SG_MAX_FRAMES)
        return 0;
    /* Suchbänder: Ball-Untergrenze über der Clutter-Maske. */
    if (c->ball_min_hz < c->clutter_cutoff_hz) return 0;
    return 1;
}

int lm_tune_apply_shot(shot_config_t *cfg, int idx, float value)
{
    const lm_tune_param_t *p = lm_tune_param(idx);
    if (!cfg || !p || p->target != LM_TUNE_TARGET_SHOT) return -1;
    if (value < p->min || value > p->max) return -2;

    /* Auf einer Kopie anwenden, prüfen, erst dann übernehmen — eine
     * abgelehnte Änderung darf keine halbe Config hinterlassen. */
    shot_config_t cand = *cfg;
    if      (strcmp(p->name, "peak_snr") == 0)       cand.peak_snr_db = value;
    else if (strcmp(p->name, "peak_abs_min") == 0)   cand.peak_abs_min_mag = value;
    else if (strcmp(p->name, "clutter_hz") == 0)     cand.clutter_cutoff_hz = value;
    else if (strcmp(p->name, "ball_min_hz") == 0)    cand.ball_min_hz = value;
    else if (strcmp(p->name, "speed_tol") == 0)      cand.speed_tol_ms = value;
    else if (strcmp(p->name, "ball_consist") == 0)   cand.ball_min_consist = (int)value;
    else if (strcmp(p->name, "club_win_start") == 0) cand.club_win_start_ms = value;
    else if (strcmp(p->name, "club_win_end") == 0)   cand.club_win_end_ms = value;
    else if (strcmp(p->name, "ball_win_start") == 0) cand.ball_win_start_ms = value;
    else if (strcmp(p->name, "ball_win_end") == 0)   cand.ball_win_end_ms = value;
    else return -1;

    if (!shot_cfg_consistent(&cand)) return -3;
    *cfg = cand;
    return 0;
}

int lm_tune_apply_trigger(lm_trigger_cfg_t *cfg, int idx, float value)
{
    const lm_tune_param_t *p = lm_tune_param(idx);
    if (!cfg || !p || p->target != LM_TUNE_TARGET_TRIGGER) return -1;
    if (value < p->min || value > p->max) return -2;

    if      (strcmp(p->name, "trig_db") == 0)       cfg->threshold_db = value;
    else if (strcmp(p->name, "trig_debounce") == 0) cfg->debounce_ms = value;
    else if (strcmp(p->name, "trig_hyst") == 0)     cfg->hysteresis_db = value;
    else if (strcmp(p->name, "trig_bg_tau") == 0)   cfg->bg_tau_ms = value;
    else return -1;
    return 0;
}

int lm_tune_read_shot(const shot_config_t *cfg, int idx, float *out)
{
    const lm_tune_param_t *p = lm_tune_param(idx);
    if (!cfg || !out || !p || p->target != LM_TUNE_TARGET_SHOT) return -1;
    if      (strcmp(p->name, "peak_snr") == 0)       *out = cfg->peak_snr_db;
    else if (strcmp(p->name, "peak_abs_min") == 0)   *out = cfg->peak_abs_min_mag;
    else if (strcmp(p->name, "clutter_hz") == 0)     *out = cfg->clutter_cutoff_hz;
    else if (strcmp(p->name, "ball_min_hz") == 0)    *out = cfg->ball_min_hz;
    else if (strcmp(p->name, "speed_tol") == 0)      *out = cfg->speed_tol_ms;
    else if (strcmp(p->name, "ball_consist") == 0)   *out = (float)cfg->ball_min_consist;
    else if (strcmp(p->name, "club_win_start") == 0) *out = cfg->club_win_start_ms;
    else if (strcmp(p->name, "club_win_end") == 0)   *out = cfg->club_win_end_ms;
    else if (strcmp(p->name, "ball_win_start") == 0) *out = cfg->ball_win_start_ms;
    else if (strcmp(p->name, "ball_win_end") == 0)   *out = cfg->ball_win_end_ms;
    else return -1;
    return 0;
}

int lm_tune_read_trigger(const lm_trigger_cfg_t *cfg, int idx, float *out)
{
    const lm_tune_param_t *p = lm_tune_param(idx);
    if (!cfg || !out || !p || p->target != LM_TUNE_TARGET_TRIGGER) return -1;
    if      (strcmp(p->name, "trig_db") == 0)       *out = cfg->threshold_db;
    else if (strcmp(p->name, "trig_debounce") == 0) *out = cfg->debounce_ms;
    else if (strcmp(p->name, "trig_hyst") == 0)     *out = cfg->hysteresis_db;
    else if (strcmp(p->name, "trig_bg_tau") == 0)   *out = cfg->bg_tau_ms;
    else return -1;
    return 0;
}
