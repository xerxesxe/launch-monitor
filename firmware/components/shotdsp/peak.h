/*
 * peak.h — Peak-Suche mit Rauschteppich-SNR, absolutem Energieboden und
 *          Sub-Bin-Parabelinterpolation.
 *
 * ALLOKATIONSFREI (ADR-14): peak_noise_floor() bekommt einen Scratch-Puffer
 * vom Aufrufer. Vorher allozierte es pro Frame 2 KB und gab bei malloc-Fehler
 * einen Rauschteppich von 0 zurück — was peak_find zu "SNR unendlich, jeder
 * Peak gültig, Confidence 1,0" umdeutete. Aus "kein Speicher" wurde also
 * "perfekte Messung" (ADR-18).
 *
 * I/Q-FÄHIG (ADR-16): Das Suchband wird über FREQUENZEN geprüft, die aus dem
 * Bin über peak_spectrum_t abgeleitet werden. Bei two_sided=1 sind die
 * Frequenzen vorzeichenbehaftet, das Band darf negativ sein.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SHOTDSP_PEAK_H
#define SHOTDSP_PEAK_H

#ifdef __cplusplus
extern "C" {
#endif

/* Beschreibt ein Spektrum samt Bin->Frequenz-Abbildung. */
typedef struct {
    const float *mag;      /* n_bins lineare Magnituden */
    int   n_bins;
    int   fft_size;
    int   two_sided;       /* 0 = einseitig reell · 1 = I/Q zweiseitig */
    float bin_hz;          /* sample_rate / fft_size */
} peak_spectrum_t;

/* Akzeptanzkriterien für einen Peak. */
typedef struct {
    float min_hz;          /* Suchband-Untergrenze (signiert bei two_sided) */
    float max_hz;          /* Suchband-Obergrenze */
    float snr_db;          /* relative Schwelle über Median-Rauschteppich */
    float abs_min_mag;     /* absoluter Energieboden (lineare Magnitude) */
} peak_criteria_t;

typedef struct {
    int   bin;             /* Integer-Bin des lokalen Maximums */
    float freq_hz;         /* parabel-interpolierte Frequenz (signiert bei I/Q) */
    float mag;             /* lineare Magnitude am Peak */
    float snr_db;          /* dB über Median-Rauschteppich des Spektrums */
    float noise_floor;     /* verwendeter Rauschteppich (Diagnose) */
} peak_t;

/* Frequenz eines Bins gemäß der Abbildung des Spektrums. */
float peak_bin_hz(const peak_spectrum_t *s, int bin);

/* Median-Rauschteppich (lineare Magnituden).
 * scratch muss >= n_bins floats fassen. Rückgabe <0 bei ungültigen Argumenten,
 * sonst 0; das Ergebnis landet in *out. Der Fehler ist damit vom Wert
 * unterscheidbar (ADR-18). */
int peak_noise_floor(const float *spectrum, int n_bins, float *scratch, float *out);

/* Parabelinterpolation über 3 Bins -> Sub-Bin-Offset in [-0.5, 0.5]. */
float peak_parabolic_offset(float ym1, float y0, float yp1);

/* Stärksten gültigen Peak im Band suchen.
 * scratch muss >= s->n_bins floats fassen.
 * Rückgabe 1 wenn gefunden, 0 wenn keiner gültig, <0 bei Fehler. */
int peak_find(const peak_spectrum_t *s, const peak_criteria_t *crit,
              float *scratch, peak_t *out);

#ifdef __cplusplus
}
#endif
#endif /* SHOTDSP_PEAK_H */
