/*
 * test_confidence.c — Unit-Tests für confidence_score (Übergabe Abschnitt 4.8).
 *
 * Bleibt RED bis Schritt 3 (confidence.c ist Stub). Definiert:
 *  - Wertebereich [0, 1]
 *  - Monotonie in SNR (mehr SNR -> mehr Confidence)
 *  - Plausibilitäts-Gating (unplausibel -> deutlich geringer)
 *  - Konsistenz der Spektren erhöht Confidence
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "confidence.h"
#include "test_util.h"

int main(void)
{
    T_BEGIN;

    conf_inputs_t high = { .snr_db = 30.0f, .n_consistent = 3, .n_expected = 3, .plausible = 1 };
    conf_inputs_t low  = { .snr_db = 8.0f,  .n_consistent = 1, .n_expected = 3, .plausible = 1 };
    conf_inputs_t unpl = { .snr_db = 30.0f, .n_consistent = 3, .n_expected = 3, .plausible = 0 };

    float c_high = confidence_score(&high);
    float c_low  = confidence_score(&low);
    float c_unpl = confidence_score(&unpl);

    /* Wertebereich */
    T_CHECK(c_high >= 0.0f && c_high <= 1.0f, "high in [0,1]");
    T_CHECK(c_low  >= 0.0f && c_low  <= 1.0f, "low in [0,1]");
    T_CHECK(c_unpl >= 0.0f && c_unpl <= 1.0f, "unpl in [0,1]");

    /* Hoher SNR + volle Konsistenz -> hohe Confidence */
    T_CHECK(c_high > 0.7f, "hohe Confidence bei starkem, konsistentem Peak");

    /* Monotonie in SNR/Konsistenz */
    T_CHECK(c_high > c_low, "mehr SNR/Konsistenz -> mehr Confidence");

    /* Plausibilitäts-Gating */
    T_CHECK(c_unpl < c_high, "unplausibel senkt Confidence");

    T_END("test_confidence");
}
