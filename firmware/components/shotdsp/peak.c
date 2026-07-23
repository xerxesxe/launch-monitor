/*
 * peak.c — Peak-Suche (Stub-Gerüst).
 *
 * TODO (Übergabe Schritt 3): Median-Rauschteppich, SNR-Schwelle, Bandsuche.
 * peak_parabolic_offset bleibt bewusst Stub -> wird per Test (Schritt 2)
 * getrieben implementiert.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "peak.h"

#include <stddef.h>

float peak_noise_floor(const float *spectrum, int n_bins)
{
    (void)spectrum; (void)n_bins;
    return 0.0f; /* TODO Schritt 3: Median der linearen Magnituden */
}

float peak_parabolic_offset(float ym1, float y0, float yp1)
{
    (void)ym1; (void)y0; (void)yp1;
    return 0.0f; /* TODO Schritt 2/3: (ym1 - yp1) / (2*(ym1 - 2*y0 + yp1)) */
}

int peak_find(const float *spectrum, int n_bins, float bin_hz_step,
              float min_hz, float max_hz, float snr_db, peak_t *out)
{
    (void)spectrum; (void)n_bins; (void)bin_hz_step;
    (void)min_hz; (void)max_hz; (void)snr_db;
    if (out) {
        out->bin = -1;
        out->freq_hz = 0.0f;
        out->mag = 0.0f;
        out->snr_db = 0.0f;
    }
    return 0; /* not implemented — kein Peak gefunden */
}
