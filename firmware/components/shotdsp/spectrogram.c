/*
 * spectrogram.c — STFT / Spektrogramm (Stub-Gerüst).
 *
 * TODO (Übergabe Schritt 3): Hann-Fenster + reelle FFT implementieren.
 *   Host: eigene/kiss-FFT-Referenz. Target: esp-dsp (dsps_fft2r / rfft).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "spectrogram.h"

#include <stddef.h>
#include <stdlib.h>

int sg_compute(const float *samples, size_t n,
               const sg_params_t *p, sg_spectrogram_t *out)
{
    (void)samples; (void)n; (void)p;
    if (out) {
        out->n_frames = 0;
        out->n_bins = 0;
        out->hop = 0;
        out->sample_rate_hz = 0.0f;
        out->mag = NULL;
    }
    return -1; /* not implemented — Schritt 3 */
}

void sg_free(sg_spectrogram_t *sg)
{
    if (!sg) return;
    free(sg->mag);
    sg->mag = NULL;
    sg->n_frames = 0;
    sg->n_bins = 0;
}

float sg_bin_hz(const sg_spectrogram_t *sg, int bin)
{
    if (!sg || sg->n_bins <= 1) return 0.0f;
    /* n_bins = fft_size/2 + 1 -> fft_size = (n_bins-1)*2 */
    int fft_size = (sg->n_bins - 1) * 2;
    return (float)bin * sg->sample_rate_hz / (float)fft_size;
}

float sg_frame_time_ms(const sg_spectrogram_t *sg, int frame)
{
    if (!sg || sg->sample_rate_hz <= 0.0f) return 0.0f;
    /* Framemitte: (frame*hop + fft_size/2) / fs. fft_size aus n_bins. */
    int fft_size = (sg->n_bins - 1) * 2;
    float center_sample = (float)frame * (float)sg->hop + (float)fft_size * 0.5f;
    return 1000.0f * center_sample / sg->sample_rate_hz;
}

float sg_mag_at(const sg_spectrogram_t *sg, int frame, int bin)
{
    return sg->mag[(size_t)frame * sg->n_bins + bin];
}
