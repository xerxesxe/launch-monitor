/*
 * confidence.h — Confidence-Score pro Metrik (0.0–1.0).
 *
 * Muster von OpenFlight übernommen: SNR des Peaks, Anzahl konsistenter
 * Spektren und Plausibilität fließen in einen skalaren Confidence-Wert ein.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SHOTDSP_CONFIDENCE_H
#define SHOTDSP_CONFIDENCE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float snr_db;         /* SNR des Peaks über Rauschteppich */
    int   n_consistent;   /* Anzahl konsistenter Spektren, die den Peak stützen */
    int   n_expected;     /* erwartete Anzahl Spektren im Fenster (Normierung) */
    int   plausible;      /* 1 wenn Wert im Plausibilitätsband, sonst 0 */
} conf_inputs_t;

/* Bildet die Rohgrößen auf eine Confidence in [0.0, 1.0] ab. */
float confidence_score(const conf_inputs_t *in);

#ifdef __cplusplus
}
#endif
#endif /* SHOTDSP_CONFIDENCE_H */
