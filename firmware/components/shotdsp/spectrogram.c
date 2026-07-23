/*
 * spectrogram.c — STFT / Magnituden-Spektrogramm.
 *
 * Hann-gefensterte reelle FFT über eine eigene abhängigkeitsfreie
 * Radix-2-Cooley-Tukey-FFT (damit shotdsp host-testbar und IDF-frei bleibt).
 * Auf dem Target kann sg_compute später auf esp-dsp umgestellt werden, ohne
 * das Interface zu ändern (Übergabe Abschnitt 9: "Samples rein, Spektrogramm
 * raus"); eine komplexe I/Q-Variante wäre eine zusätzliche Compute-Funktion.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "spectrogram.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>

#ifndef LM_PI
#define LM_PI 3.14159265358979323846
#endif

static int is_pow2(int x) { return x > 0 && (x & (x - 1)) == 0; }

/* In-place Radix-2-DIT-FFT (komplex). n muss Zweierpotenz sein. */
static void fft_radix2(float *re, float *im, int n)
{
    /* Bit-Reversal-Permutation. */
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = re[i]; re[i] = re[j]; re[j] = tr;
            float ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        double ang = -2.0 * LM_PI / (double)len;
        int half = len >> 1;
        for (int i = 0; i < n; i += len) {
            for (int k = 0; k < half; ++k) {
                double wr = cos(ang * (double)k);
                double wi = sin(ang * (double)k);
                float xr = re[i + k + half];
                float xi = im[i + k + half];
                float vr = (float)(xr * wr - xi * wi);
                float vi = (float)(xr * wi + xi * wr);
                float ur = re[i + k];
                float ui = im[i + k];
                re[i + k] = ur + vr;
                im[i + k] = ui + vi;
                re[i + k + half] = ur - vr;
                im[i + k + half] = ui - vi;
            }
        }
    }
}

int sg_compute(const float *samples, size_t n,
               const sg_params_t *p, sg_spectrogram_t *out)
{
    if (out) { out->mag = NULL; out->n_frames = 0; out->n_bins = 0; }
    if (!samples || !p || !out) return -1;

    const int fft = p->fft_size;
    const int hop = p->hop;
    if (!is_pow2(fft) || hop <= 0) return -1;
    if (n < (size_t)fft) return -1;

    const int n_bins = fft / 2 + 1;
    const int n_frames = (int)((n - (size_t)fft) / (size_t)hop) + 1;

    float *mag = (float *)malloc((size_t)n_frames * (size_t)n_bins * sizeof(float));
    float *re  = (float *)malloc((size_t)fft * sizeof(float));
    float *im  = (float *)malloc((size_t)fft * sizeof(float));
    float *win = (float *)malloc((size_t)fft * sizeof(float));
    if (!mag || !re || !im || !win) {
        free(mag); free(re); free(im); free(win);
        return -1;
    }

    /* Hann-Fenster (periodisch). */
    for (int i = 0; i < fft; ++i)
        win[i] = (float)(0.5 - 0.5 * cos(2.0 * LM_PI * (double)i / (double)fft));

    for (int f = 0; f < n_frames; ++f) {
        const size_t start = (size_t)f * (size_t)hop;
        for (int i = 0; i < fft; ++i) {
            re[i] = samples[start + (size_t)i] * win[i];
            im[i] = 0.0f;
        }
        fft_radix2(re, im, fft);
        float *row = &mag[(size_t)f * (size_t)n_bins];
        for (int b = 0; b < n_bins; ++b)
            row[b] = sqrtf(re[b] * re[b] + im[b] * im[b]);
    }

    free(re); free(im); free(win);

    out->mag = mag;
    out->n_frames = n_frames;
    out->n_bins = n_bins;
    out->hop = hop;
    out->sample_rate_hz = p->sample_rate_hz;
    return 0;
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
    int fft_size = (sg->n_bins - 1) * 2;
    return (float)bin * sg->sample_rate_hz / (float)fft_size;
}

float sg_frame_time_ms(const sg_spectrogram_t *sg, int frame)
{
    if (!sg || sg->sample_rate_hz <= 0.0f) return 0.0f;
    int fft_size = (sg->n_bins - 1) * 2;
    float center_sample = (float)frame * (float)sg->hop + (float)fft_size * 0.5f;
    return 1000.0f * center_sample / sg->sample_rate_hz;
}

float sg_mag_at(const sg_spectrogram_t *sg, int frame, int bin)
{
    return sg->mag[(size_t)frame * sg->n_bins + bin];
}
