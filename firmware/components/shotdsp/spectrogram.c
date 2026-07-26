/*
 * spectrogram.c — STFT / Magnituden-Spektrogramm, allokationsfrei.
 *
 * Siehe spectrogram.h für die Architektur-Entscheidungen (ADR-14 bis ADR-17).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "spectrogram.h"

#include <math.h>
#include <stddef.h>

#ifndef LM_PI
#define LM_PI 3.14159265358979323846
#endif

static int is_pow2(int x) { return x > 0 && (x & (x - 1)) == 0; }

/* ======================================================================
 * FFT-Backend (ADR-15)
 *
 * Einzige Stelle, an der transformiert wird. Layout: interleaved complex
 * (re,im,re,im,...) — identisch zu dsps_fft2r_fc32, damit der esp-dsp-Tausch
 * nur diese Funktion und sg_init() betrifft.
 * ====================================================================== */

#ifdef SG_BACKEND_ESPDSP
/* Platzhalter für Schritt 5+: dsps_fft2r_init_fc32() in sg_init(),
 * dsps_fft2r_fc32() + dsps_bit_rev_fc32() hier. Erfordert
 * firmware/main/idf_component.yml mit espressif/esp-dsp. */
#error "SG_BACKEND_ESPDSP ist noch nicht implementiert (siehe docs/entscheidungen.md ADR-15)"
#else

/* Twiddle-Tabelle: tw[2j]=cos(-2pi j/n), tw[2j+1]=sin(-2pi j/n), j < n/2.
 * Für Stufe len gilt W_len^k = W_n^(k*n/len) -> Index k*(n/len). */
static void twiddle_fill(float *tw, int n)
{
    const int half = n / 2;
    for (int j = 0; j < half; ++j) {
        double a = -2.0 * LM_PI * (double)j / (double)n;
        tw[2 * j]     = (float)cos(a);
        tw[2 * j + 1] = (float)sin(a);
    }
}

/* In-place Radix-2-DIT-FFT auf interleaved complex. n muss Zweierpotenz sein. */
static void sg_fft_forward(float *c, int n, const float *tw)
{
    /* Bit-Reversal-Permutation. */
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = c[2 * i];     c[2 * i]     = c[2 * j];     c[2 * j]     = tr;
            float ti = c[2 * i + 1]; c[2 * i + 1] = c[2 * j + 1]; c[2 * j + 1] = ti;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        const int half = len >> 1;
        const int step = n / len;          /* Twiddle-Schrittweite */
        for (int i = 0; i < n; i += len) {
            for (int k = 0; k < half; ++k) {
                const int t = 2 * (k * step);
                const float wr = tw[t];
                const float wi = tw[t + 1];
                const int a = 2 * (i + k);
                const int b = 2 * (i + k + half);
                const float xr = c[b], xi = c[b + 1];
                const float vr = xr * wr - xi * wi;
                const float vi = xr * wi + xi * wr;
                const float ur = c[a], ui = c[a + 1];
                c[a]     = ur + vr;
                c[a + 1] = ui + vi;
                c[b]     = ur - vr;
                c[b + 1] = ui - vi;
            }
        }
    }
}
#endif /* SG_BACKEND_ESPDSP */

/* ====================================================================== */

int sg_init(sg_scratch_t *s)
{
    if (!s || !s->cplx || !s->win || !s->twiddle || !s->mag) return -1;
    if (!is_pow2(s->fft_size) || s->fft_size < 4) return -1;
    if (s->max_frames < 1) return -1;

    const int fft = s->fft_size;
    /* Hann, periodisch — einmalig statt pro sg_compute (war 1024 double-cos
     * pro Schuss). */
    for (int i = 0; i < fft; ++i)
        s->win[i] = (float)(0.5 - 0.5 * cos(2.0 * LM_PI * (double)i / (double)fft));

#ifndef SG_BACKEND_ESPDSP
    twiddle_fill(s->twiddle, fft);
#endif
    s->ready = 1;
    return 0;
}

int sg_frame_count(size_t n, int fft_size, int hop)
{
    if (fft_size <= 0 || hop <= 0 || n < (size_t)fft_size) return 0;
    return (int)((n - (size_t)fft_size) / (size_t)hop) + 1;
}

int sg_compute(const float *samples, size_t n, const sg_params_t *p,
               sg_scratch_t *s, sg_spectrogram_t *out)
{
    if (out) {
        out->n_frames = 0; out->n_bins = 0; out->mag = NULL;
        out->fft_size = 0; out->two_sided = 0; out->frame_idx = NULL;
    }
    if (!samples || !p || !s || !out) return -1;
    if (!s->ready) return -1;                       /* sg_init() vergessen */
    if (p->fft_size != s->fft_size) return -1;      /* Scratch passt nicht */
    if (!is_pow2(p->fft_size) || p->hop <= 0) return -1;
    if (p->sample_rate_hz <= 0.0f) return -1;       /* sonst still 0-Hz-Bins */

    const int fft = p->fft_size;
    const int n_bins = SG_BINS(fft);
    const int n_total = sg_frame_count(n, fft, p->hop);
    if (n_total < 1) return -1;

    /* Frame-Auswahl (ADR-54) prüfen, bevor irgendetwas gerechnet wird.
     * Eine gesetzte, aber leere Auswahl ist ein FEHLER und kein "dann eben
     * alles": Sonst würde ein Aufrufer, dessen Auswahl leer läuft, unbemerkt
     * die volle Berechnung anstoßen — teuer und irreführend. */
    if (p->frames && p->n_frames_sel <= 0) return -1;
    const int *sel = p->frames;
    const int n_frames = sel ? p->n_frames_sel : n_total;
    if (n_frames > s->max_frames) return -1;        /* Deckel statt OOM */
    if (sel) {
        for (int i = 0; i < n_frames; ++i) {
            if (sel[i] < 0 || sel[i] >= n_total) return -1;
            /* Streng aufsteigend: sonst läuft die Zeitachse rückwärts und die
             * Regression im Analyzer fittet gegen eine unsortierte t-Achse —
             * das liefert Zahlen, aber falsche. Lieber hart scheitern. */
            if (i > 0 && sel[i] <= sel[i - 1]) return -1;
        }
    }

    for (int i = 0; i < n_frames; ++i) {
        const int f = sel ? sel[i] : i;
        const size_t start = (size_t)f * (size_t)p->hop;
        float *c = s->cplx;
        for (int i = 0; i < fft; ++i) {
            c[2 * i]     = samples[start + (size_t)i] * s->win[i];
            c[2 * i + 1] = 0.0f;
        }
        sg_fft_forward(c, fft, s->twiddle);
        /* Zeile i, NICHT Zeile f: mag ist dicht gepackt, die Zuordnung zum
         * globalen Frame trägt frame_idx. */
        float *row = &s->mag[(size_t)i * (size_t)n_bins];
        for (int b = 0; b < n_bins; ++b) {
            const float re = c[2 * b], im = c[2 * b + 1];
            row[b] = sqrtf(re * re + im * im);
        }
    }

    out->n_frames = n_frames;
    out->n_bins = n_bins;
    out->fft_size = fft;
    out->hop = p->hop;
    out->two_sided = 0;
    out->sample_rate_hz = p->sample_rate_hz;
    out->mag = s->mag;
    out->frame_idx = sel;
    return 0;
}

float sg_bin_hz(const sg_spectrogram_t *sg, int bin)
{
    if (!sg || sg->fft_size <= 0) return 0.0f;
    const float step = sg->sample_rate_hz / (float)sg->fft_size;
    if (sg->two_sided && bin > sg->fft_size / 2)
        return (float)(bin - sg->fft_size) * step;   /* negativer Doppler */
    return (float)bin * step;
}

float sg_frame_start_ms_at(int frame, int hop, float sample_rate_hz)
{
    if (sample_rate_hz <= 0.0f) return 0.0f;
    return 1000.0f * (float)frame * (float)hop / sample_rate_hz;
}

float sg_frame_time_ms_at(int frame, int hop, int fft_size,
                          float sample_rate_hz)
{
    if (sample_rate_hz <= 0.0f) return 0.0f;
    const float center = (float)frame * (float)hop + (float)fft_size * 0.5f;
    return 1000.0f * center / sample_rate_hz;
}

/* Zeilenindex -> globaler Frame. Die einzige Stelle, die frame_idx auflöst. */
static int global_frame(const sg_spectrogram_t *sg, int frame)
{
    return sg->frame_idx ? sg->frame_idx[frame] : frame;
}

float sg_frame_start_ms(const sg_spectrogram_t *sg, int frame)
{
    if (!sg || sg->sample_rate_hz <= 0.0f) return 0.0f;
    return sg_frame_start_ms_at(global_frame(sg, frame), sg->hop,
                                sg->sample_rate_hz);
}

float sg_frame_time_ms(const sg_spectrogram_t *sg, int frame)
{
    if (!sg || sg->sample_rate_hz <= 0.0f) return 0.0f;
    return sg_frame_time_ms_at(global_frame(sg, frame), sg->hop, sg->fft_size,
                               sg->sample_rate_hz);
}

float sg_mag_at(const sg_spectrogram_t *sg, int frame, int bin)
{
    return sg->mag[(size_t)frame * sg->n_bins + bin];
}

const float *sg_frame(const sg_spectrogram_t *sg, int frame)
{
    return &sg->mag[(size_t)frame * sg->n_bins];
}
