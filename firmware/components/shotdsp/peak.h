/*
 * peak.h — Peak-Suche in einem Spektrum mit Rauschteppich-SNR und
 *          Sub-Bin-Parabelinterpolation.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SHOTDSP_PEAK_H
#define SHOTDSP_PEAK_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int   bin;       /* Integer-Bin des lokalen Maximums */
    float freq_hz;   /* parabel-interpolierte Frequenz [Hz] */
    float mag;       /* lineare Magnitude am Peak */
    float snr_db;    /* dB über Median-Rauschteppich des Spektrums */
} peak_t;

/* Median-basierter Rauschteppich eines Spektrums (lineare Magnituden). */
float peak_noise_floor(const float *spectrum, int n_bins);

/* Parabelinterpolation über 3 Bins -> Sub-Bin-Offset in [-0.5, 0.5].
 * Erwartet die (linearen oder dB-) Magnituden y[-1], y[0], y[+1] um das
 * lokale Maximum. */
float peak_parabolic_offset(float ym1, float y0, float yp1);

/* Stärksten Peak im Frequenzband [min_hz, max_hz] suchen, der mindestens
 * snr_db über dem Median-Rauschteppich liegt.
 *   bin_hz_step = sample_rate / fft_size
 * Rückgabe 1 wenn ein gültiger Peak gefunden, sonst 0. */
int peak_find(const float *spectrum, int n_bins, float bin_hz_step,
              float min_hz, float max_hz, float snr_db, peak_t *out);

#ifdef __cplusplus
}
#endif
#endif /* SHOTDSP_PEAK_H */
