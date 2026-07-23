/*
 * confidence.c — Confidence-Score pro Metrik (0.0–1.0).
 *
 * Muster von OpenFlight: SNR des Peaks, Konsistenz über die Spektren und
 * Plausibilität. SNR wird linear zwischen SNR_LO und SNR_HI abgebildet, die
 * Konsistenz moduliert (halbe Gewichtung), Unplausibilität dämpft stark.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "confidence.h"

#define CONF_SNR_LO_DB   6.0f    /* darunter praktisch keine Confidence */
#define CONF_SNR_HI_DB   30.0f   /* darüber SNR-seitig gesättigt */
#define CONF_UNPLAUS_MUL 0.30f   /* Dämpfung bei Unplausibilität */

static float clamp01(float x)
{
    if (x < 0.0f) return 0.0f;
    if (x > 1.0f) return 1.0f;
    return x;
}

float confidence_score(const conf_inputs_t *in)
{
    if (!in) return 0.0f;

    float snr_term = clamp01((in->snr_db - CONF_SNR_LO_DB) /
                             (CONF_SNR_HI_DB - CONF_SNR_LO_DB));

    float consist = 1.0f;
    if (in->n_expected > 0)
        consist = clamp01((float)in->n_consistent / (float)in->n_expected);

    /* Konsistenz moduliert das SNR-Vertrauen (0.5 .. 1.0). */
    float score = snr_term * (0.5f + 0.5f * consist);

    if (!in->plausible) score *= CONF_UNPLAUS_MUL;

    return clamp01(score);
}
