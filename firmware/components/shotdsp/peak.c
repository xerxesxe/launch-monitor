/*
 * peak.c — Peak-Suche: Median-Rauschteppich, SNR-Schwelle, bandbegrenzte
 *          Suche, Sub-Bin-Parabelinterpolation (auf dB-Magnituden).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "peak.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static int fcmp(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

float peak_noise_floor(const float *spectrum, int n_bins)
{
    if (!spectrum || n_bins <= 0) return 0.0f;
    float *tmp = (float *)malloc((size_t)n_bins * sizeof(float));
    if (!tmp) return 0.0f;
    memcpy(tmp, spectrum, (size_t)n_bins * sizeof(float));
    qsort(tmp, (size_t)n_bins, sizeof(float), fcmp);
    float med = (n_bins & 1)
        ? tmp[n_bins / 2]
        : 0.5f * (tmp[n_bins / 2 - 1] + tmp[n_bins / 2]);
    free(tmp);
    return med;
}

float peak_parabolic_offset(float ym1, float y0, float yp1)
{
    float denom = ym1 - 2.0f * y0 + yp1;
    if (fabsf(denom) < 1e-12f) return 0.0f;
    float off = 0.5f * (ym1 - yp1) / denom;
    if (off >  0.5f) off =  0.5f;
    if (off < -0.5f) off = -0.5f;
    return off;
}

int peak_find(const float *spectrum, int n_bins, float bin_hz_step,
              float min_hz, float max_hz, float snr_db, peak_t *out)
{
    if (!spectrum || n_bins < 3 || bin_hz_step <= 0.0f) return 0;

    float floor_mag = peak_noise_floor(spectrum, n_bins);
    if (floor_mag <= 0.0f) floor_mag = 1e-9f;

    int lo = (int)ceilf(min_hz / bin_hz_step);
    int hi = (int)floorf(max_hz / bin_hz_step);
    if (lo < 1) lo = 1;                       /* DC überspringen, Nachbar für Parabel */
    if (hi > n_bins - 2) hi = n_bins - 2;
    if (lo > hi) return 0;

    /* Stärkstes lokales Maximum im Band. */
    int best = -1;
    float best_mag = -1.0f;
    for (int b = lo; b <= hi; ++b) {
        float m = spectrum[b];
        if (m > spectrum[b - 1] && m >= spectrum[b + 1] && m > best_mag) {
            best = b;
            best_mag = m;
        }
    }
    if (best < 0) return 0;

    float snr = 20.0f * log10f(best_mag / floor_mag);
    if (snr < snr_db) return 0;

    /* Parabelinterpolation auf dB-Magnituden für Sub-Bin-Genauigkeit. */
    float ym1 = 20.0f * log10f(fmaxf(spectrum[best - 1], 1e-9f));
    float y0  = 20.0f * log10f(fmaxf(spectrum[best],     1e-9f));
    float yp1 = 20.0f * log10f(fmaxf(spectrum[best + 1], 1e-9f));
    float off = peak_parabolic_offset(ym1, y0, yp1);

    if (out) {
        out->bin = best;
        out->mag = best_mag;
        out->snr_db = snr;
        out->freq_hz = ((float)best + off) * bin_hz_step;
    }
    return 1;
}
