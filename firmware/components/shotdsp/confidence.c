/*
 * confidence.c — Confidence-Score. Siehe confidence.h (ADR-12, ADR-13, ADR-19).
 * Provenienz: nach der Beschreibung in docs/uebergabe.md, nicht aus
 * OpenFlight-Code abgeleitet (ADR-30).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "confidence.h"
#include "shot_tuning.h"

#include <math.h>

static float clamp01(float x)
{
    if (isnan(x)) return 0.0f;           /* fail-closed (ADR-19) */
    if (x < 0.0f) return 0.0f;
    if (x > 1.0f) return 1.0f;
    return x;
}

void confidence_defaults(conf_config_t *cfg)
{
    if (!cfg) return;
    cfg->snr_lo_db         = LM_CONF_SNR_LO_DB;
    cfg->snr_hi_db         = LM_CONF_SNR_HI_DB;
    cfg->unplaus_mul       = LM_CONF_UNPLAUS_MUL;
    cfg->smash_unplaus_mul = LM_CONF_SMASH_UNPLAUS_MUL;
    cfg->fit_weight        = LM_CONF_FIT_WEIGHT;
}

float confidence_score(const conf_inputs_t *in, const conf_config_t *cfg)
{
    if (!in) return 0.0f;

    conf_config_t def;
    if (!cfg) { confidence_defaults(&def); cfg = &def; }

    if (isnan(in->snr_db)) return 0.0f;              /* fail-closed */

    const float span = cfg->snr_hi_db - cfg->snr_lo_db;
    if (!(span > 0.0f)) return 0.0f;                 /* Fehlkonfiguration */

    float snr_term = clamp01((in->snr_db - cfg->snr_lo_db) / span);

    /* Ohne Normierung ist die Konsistenz nicht bewertbar -> gar keine
     * Confidence. Fail-closed (ADR-19): vorher gab dieser Pfad volle
     * Gutschrift, also hohe Confidence genau dann, wenn wir nichts wissen. */
    if (in->n_expected <= 0) return 0.0f;
    const float consist =
        clamp01((float)in->n_consistent / (float)in->n_expected);

    /* Konsistenz moduliert das SNR-Vertrauen (0,5 .. 1,0). */
    float score = snr_term * (0.5f + 0.5f * consist);

    /* Regressionsgüte moduliert zusätzlich (Gewicht konfigurierbar). */
    const float fw = clamp01(cfg->fit_weight);
    if (fw > 0.0f) {
        const float fq = clamp01(in->fit_quality);
        score *= (1.0f - fw) + fw * fq;
    }

    if (!in->plausible)       score *= cfg->unplaus_mul;
    if (!in->smash_plausible) score *= cfg->smash_unplaus_mul;

    return clamp01(score);
}
