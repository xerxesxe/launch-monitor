/*
 * confidence.h — Confidence-Score pro Metrik (0.0–1.0).
 *
 * Vier Beiträge: SNR des Peaks, Konsistenz über die Spektren, Plausibilität
 * des Werts und Güte der Regression auf t=0.
 *
 * Provenienz (ADR-30): Umgesetzt nach der Beschreibung in docs/uebergabe.md
 * (Abschnitt 4.8). OpenFlight-Code wurde NICHT gelesen — ein früherer
 * Kommentar behauptete das fälschlich. Siehe NOTICE.
 *
 * KALIBRIERUNG (ADR-12): snr_db ist Peak-zu-Median IM SPEKTRUM und enthält
 * einen konstanten FFT-Prozessgewinn von ~27 dB. Die Grenzen liegen deshalb
 * bei 18/45 dB, nicht bei 6/30 — mit den alten Werten war die Confidence für
 * jeden brauchbaren Eingangs-SNR konstant 1,000 und damit als Qualitätssignal
 * wertlos, obwohl das Akzeptanzkriterium darauf filtert.
 *
 * SMASH (ADR-13): Ein unplausibler Smash-Faktor dämpft BEIDE Metriken, denn
 * dann ist mindestens eine von beiden falsch. Vorher floss das nicht ein —
 * Smash 2,50 lieferte Confidence 1,00/1,00.
 *
 * FAIL-CLOSED (ADR-19): Ungültige Eingaben (n_expected <= 0, NaN) ergeben 0,
 * nicht 1. Ein Messgerät, das bei Unsicherheit hohe Confidence meldet, ist
 * schlimmer als eines, das schweigt.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SHOTDSP_CONFIDENCE_H
#define SHOTDSP_CONFIDENCE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float snr_lo_db;          /* darunter keine Confidence */
    float snr_hi_db;          /* darüber SNR-seitig gesättigt */
    float unplaus_mul;        /* Dämpfung bei unplausibler Geschwindigkeit */
    float smash_unplaus_mul;  /* Dämpfung bei unplausiblem Smash */
    float fit_weight;         /* Gewicht der Regressionsgüte (0 = ignorieren) */
} conf_config_t;

typedef struct {
    float snr_db;          /* SNR des Peaks über Rauschteppich */
    int   n_consistent;    /* Frames, die den Wert stützen */
    int   n_expected;      /* Frames im Fenster (Normierung) */
    int   plausible;       /* 1 wenn Geschwindigkeit im Plausibilitätsband */
    int   smash_plausible; /* 1 wenn Smash im Band ODER nicht anwendbar */
    float fit_quality;     /* Regressionsgüte 0..1 (1.0 wenn nicht anwendbar) */
} conf_inputs_t;

/* Konservative Defaults aus shot_tuning.h. */
void confidence_defaults(conf_config_t *cfg);

/* Bildet die Rohgrößen auf eine Confidence in [0.0, 1.0] ab.
 * cfg darf NULL sein -> Defaults werden verwendet. */
float confidence_score(const conf_inputs_t *in, const conf_config_t *cfg);

#ifdef __cplusplus
}
#endif
#endif /* SHOTDSP_CONFIDENCE_H */
