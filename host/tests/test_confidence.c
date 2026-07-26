/*
 * test_confidence.c — Unit-Tests für confidence_score.
 *
 * Gegenüber dem ersten Stand: jede Dimension EINZELN variiert (vorher wurden
 * SNR und Konsistenz gleichzeitig geändert, sodass eine entfernte
 * Konsistenz-Modulation unentdeckt blieb), plus Fail-closed-Verhalten,
 * Clamping auf echten Analyzer-Wertebereichen und Smash-Dämpfung.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "confidence.h"
#include "shot_tuning.h"
#include "test_util.h"

#include <math.h>

/* Compound-Literal: liefert ein adressierbares Objekt, damit &mk(...) gilt. */
#define mk(snr, cons, exp, plaus, smash_plaus, fit) \
    ((conf_inputs_t){ (snr), (cons), (exp), (plaus), (smash_plaus), (fit) })

int main(void)
{
    T_BEGIN;

    conf_config_t cfg; confidence_defaults(&cfg);
    T_NEAR(cfg.snr_lo_db, LM_CONF_SNR_LO_DB, 1e-4, "Default snr_lo aus Tuning");
    T_NEAR(cfg.snr_hi_db, LM_CONF_SNR_HI_DB, 1e-4, "Default snr_hi aus Tuning");

    /* --- Wertebereich, auch bei ueberschiessenden Eingaben --------------- */
    {
        float hi = confidence_score(&mk(1000.0f, 99, 3, 1, 1, 5.0f), &cfg);
        T_CHECK(hi <= 1.0f, "Ausgabe nie > 1 (auch bei absurden Eingaben)");
        T_CHECK(hi >= 0.0f, "Ausgabe nie < 0");
        float lo = confidence_score(&mk(-500.0f, -5, 3, 1, 1, -2.0f), &cfg);
        T_CHECK(lo >= 0.0f && lo <= 1.0f, "negative Eingaben bleiben in [0,1]");
    }

    /* --- SNR-Monotonie, alles andere fest ------------------------------- */
    {
        float prev = -1.0f; int mono = 1;
        for (float snr = 0.0f; snr <= 60.0f; snr += 5.0f) {
            float c = confidence_score(&mk(snr, 3, 3, 1, 1, 1.0f), &cfg);
            if (c < prev - 1e-6f) mono = 0;
            prev = c;
        }
        T_CHECK(mono, "Confidence steigt monoton mit SNR");
        /* Auflösung im Nutzbereich: LO..HI muss echte Abstufung liefern. */
        float a = confidence_score(&mk(LM_CONF_SNR_LO_DB + 5.0f, 3, 3, 1, 1, 1.0f), &cfg);
        float b = confidence_score(&mk(LM_CONF_SNR_LO_DB + 15.0f, 3, 3, 1, 1, 1.0f), &cfg);
        float c = confidence_score(&mk(LM_CONF_SNR_HI_DB, 3, 3, 1, 1, 1.0f), &cfg);
        T_CHECK(b > a + 0.1f, "Abstufung zwischen LO+5 und LO+15");
        T_CHECK(c > b + 0.1f, "Abstufung zwischen LO+15 und HI");
        T_NEAR(c, 1.0, 1e-4, "bei HI erreicht der SNR-Term das Maximum");
        T_NEAR(confidence_score(&mk(LM_CONF_SNR_LO_DB, 3, 3, 1, 1, 1.0f), &cfg),
               0.0, 1e-4, "bei LO ist der SNR-Term 0");
    }

    /* --- Konsistenz-Monotonie, SNR fest (fing die alte Luecke) ---------- */
    {
        const float snr = 40.0f;
        float c0 = confidence_score(&mk(snr, 0, 3, 1, 1, 1.0f), &cfg);
        float c1 = confidence_score(&mk(snr, 1, 3, 1, 1, 1.0f), &cfg);
        float c2 = confidence_score(&mk(snr, 2, 3, 1, 1, 1.0f), &cfg);
        float c3 = confidence_score(&mk(snr, 3, 3, 1, 1, 1.0f), &cfg);
        T_CHECK(c1 > c0 && c2 > c1 && c3 > c2, "Konsistenz erhoeht Confidence");
        T_CHECK(c3 > c0 * 1.5f, "Konsistenz-Modulation hat echtes Gewicht");
    }

    /* --- Fit-Guete-Monotonie, alles andere fest ------------------------- */
    {
        const float snr = 40.0f;
        float f0 = confidence_score(&mk(snr, 3, 3, 1, 1, 0.0f), &cfg);
        float f1 = confidence_score(&mk(snr, 3, 3, 1, 1, 1.0f), &cfg);
        T_CHECK(f1 > f0, "bessere Fit-Guete -> mehr Confidence");
        /* Gewicht abschaltbar */
        conf_config_t nofit = cfg; nofit.fit_weight = 0.0f;
        T_NEAR(confidence_score(&mk(snr, 3, 3, 1, 1, 0.0f), &nofit),
               confidence_score(&mk(snr, 3, 3, 1, 1, 1.0f), &nofit), 1e-6,
               "fit_weight=0 macht die Guete wirkungslos");
    }

    /* --- Plausibilitaets-Daempfung ------------------------------------- */
    {
        const float snr = 40.0f;
        float ok    = confidence_score(&mk(snr, 3, 3, 1, 1, 1.0f), &cfg);
        float unpl  = confidence_score(&mk(snr, 3, 3, 0, 1, 1.0f), &cfg);
        float usm   = confidence_score(&mk(snr, 3, 3, 1, 0, 1.0f), &cfg);
        float both  = confidence_score(&mk(snr, 3, 3, 0, 0, 1.0f), &cfg);
        T_CHECK(unpl < ok, "unplausible Geschwindigkeit daempft");
        T_NEAR(unpl, ok * cfg.unplaus_mul, 1e-5, "Daempfungsfaktor exakt");
        T_CHECK(usm < ok, "unplausibler Smash daempft (ADR-13)");
        T_NEAR(usm, ok * cfg.smash_unplaus_mul, 1e-5, "Smash-Faktor exakt");
        T_CHECK(both < unpl && both < usm, "beide Daempfungen wirken zusammen");
    }

    /* --- Fail-closed (ADR-19) ------------------------------------------ */
    {
        T_NEAR(confidence_score(&mk(40.0f, 3, 0, 1, 1, 1.0f), &cfg), 0.0, 1e-6,
               "n_expected=0 -> 0, nicht volle Gutschrift");
        T_NEAR(confidence_score(&mk(40.0f, 3, -1, 1, 1, 1.0f), &cfg), 0.0, 1e-6,
               "n_expected negativ -> 0");
        T_NEAR(confidence_score(&mk(NAN, 3, 3, 1, 1, 1.0f), &cfg), 0.0, 1e-6,
               "NaN-SNR -> 0, kein NaN nach draussen");
        T_CHECK(!isnan(confidence_score(&mk(40.0f, 3, 3, 1, 1, NAN), &cfg)),
                "NaN-Fitguete erzeugt kein NaN");
        T_NEAR(confidence_score(NULL, &cfg), 0.0, 1e-6, "NULL-Eingabe -> 0");
        /* Fehlkonfiguration: LO >= HI */
        conf_config_t bad = cfg; bad.snr_hi_db = bad.snr_lo_db;
        T_NEAR(confidence_score(&mk(40.0f, 3, 3, 1, 1, 1.0f), &bad), 0.0, 1e-6,
               "LO == HI -> 0 statt Division durch 0");
        /* cfg NULL -> Defaults */
        T_NEAR(confidence_score(&mk(40.0f, 3, 3, 1, 1, 1.0f), NULL),
               confidence_score(&mk(40.0f, 3, 3, 1, 1, 1.0f), &cfg), 1e-6,
               "cfg NULL nutzt die Defaults");
    }

    T_END("test_confidence");
}
