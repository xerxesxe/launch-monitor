/*
 * peak.c — Peak-Suche: Median-Rauschteppich (Quickselect), relative
 *          SNR-Schwelle + absoluter Energieboden, Parabelinterpolation.
 *
 * Siehe peak.h für die Entscheidungen (ADR-14, ADR-16, ADR-18).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "peak.h"

#include <math.h>
#include <stddef.h>

/* Quickselect: k-kleinstes Element, O(n) im Mittel, in-place.
 * Ersetzt qsort (O(n log n) plus indirekter Komparator-Aufruf pro Vergleich) —
 * auf dem Xtensa spürbar, weil das pro Frame läuft. */
static float select_kth(float *a, int n, int k)
{
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        /* Median-of-three als Pivot, robust gegen sortierte Eingaben. */
        int mid = lo + (hi - lo) / 2;
        if (a[mid] < a[lo]) { float t = a[mid]; a[mid] = a[lo]; a[lo] = t; }
        if (a[hi] < a[lo])  { float t = a[hi];  a[hi]  = a[lo]; a[lo] = t; }
        if (a[hi] < a[mid]) { float t = a[hi];  a[hi]  = a[mid]; a[mid] = t; }
        float pivot = a[mid];

        int i = lo, j = hi;
        while (i <= j) {
            while (a[i] < pivot) ++i;
            while (a[j] > pivot) --j;
            if (i <= j) {
                float t = a[i]; a[i] = a[j]; a[j] = t;
                ++i; --j;
            }
        }
        if (k <= j)      hi = j;
        else if (k >= i) lo = i;
        else             return a[k];
    }
    return a[lo];
}

float peak_bin_hz(const peak_spectrum_t *s, int bin)
{
    if (!s) return 0.0f;
    if (s->two_sided && s->fft_size > 0 && bin > s->fft_size / 2)
        return (float)(bin - s->fft_size) * s->bin_hz;
    return (float)bin * s->bin_hz;
}

int peak_noise_floor(const float *spectrum, int n_bins, float *scratch, float *out)
{
    if (!spectrum || !scratch || !out || n_bins <= 0) return -1;
    for (int i = 0; i < n_bins; ++i) scratch[i] = spectrum[i];
    if (n_bins & 1) {
        *out = select_kth(scratch, n_bins, n_bins / 2);
    } else {
        /* Gerade Länge: Mittel der beiden mittleren Ordnungsstatistiken.
         * select_kth partitioniert, danach ist das (k-1)-te das Maximum der
         * linken Hälfte. */
        float hi = select_kth(scratch, n_bins, n_bins / 2);
        float lo = scratch[0];
        for (int i = 1; i < n_bins / 2; ++i)
            if (scratch[i] > lo) lo = scratch[i];
        *out = 0.5f * (lo + hi);
    }
    return 0;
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

int peak_find(const peak_spectrum_t *s, const peak_criteria_t *crit,
              float *scratch, peak_t *out)
{
    if (out) {
        out->bin = -1; out->freq_hz = 0.0f; out->mag = 0.0f;
        out->snr_db = 0.0f; out->noise_floor = 0.0f;
    }
    if (!s || !s->mag || !crit || !scratch || s->n_bins < 3) return -1;
    if (s->bin_hz <= 0.0f) return -1;

    float floor_mag;
    if (peak_noise_floor(s->mag, s->n_bins, scratch, &floor_mag) != 0)
        return -1;                                   /* Fehler propagieren */

    /* Stärkstes lokales Maximum im Frequenzband. Iteration über Bins, aber
     * die Bandprüfung läuft über die (ggf. signierte) Frequenz — damit
     * funktioniert dieselbe Schleife für I/Q (ADR-16).
     * Bin 0 und der letzte Bin bleiben aus, weil die Parabelinterpolation
     * beide Nachbarn braucht. */
    int best = -1;
    float best_mag = -1.0f;
    for (int b = 1; b < s->n_bins - 1; ++b) {
        const float m = s->mag[b];
        if (m <= best_mag) continue;
        if (!(m > s->mag[b - 1] && m >= s->mag[b + 1])) continue;
        const float f = peak_bin_hz(s, b);
        if (f < crit->min_hz || f > crit->max_hz) continue;
        best = b;
        best_mag = m;
    }
    if (best < 0) return 0;

    /* Absoluter Energieboden ZUERST: in einem signalfreien Spektrum ist der
     * Median ~0, und dann macht jede relative Schwelle aus numerischem
     * Rundungsrauschen einen gültigen Peak (ADR-7b). */
    if (best_mag < crit->abs_min_mag) return 0;

    if (floor_mag <= 0.0f) floor_mag = 1e-12f;       /* nur Division absichern */
    const float snr = 20.0f * log10f(best_mag / floor_mag);
    if (snr < crit->snr_db) return 0;

    /* Parabelinterpolation auf dB-Magnituden (3,3x genauer als linear). */
    const float ym1 = 20.0f * log10f(fmaxf(s->mag[best - 1], 1e-12f));
    const float y0  = 20.0f * log10f(fmaxf(s->mag[best],     1e-12f));
    const float yp1 = 20.0f * log10f(fmaxf(s->mag[best + 1], 1e-12f));
    const float off = peak_parabolic_offset(ym1, y0, yp1);

    if (out) {
        out->bin = best;
        out->mag = best_mag;
        out->snr_db = snr;
        out->noise_floor = floor_mag;
        /* Interpolation im Bin-Raum, dann abbilden — korrekt auch bei
         * two_sided, weil peak_bin_hz die Vorzeichenlogik kennt. */
        const float base = peak_bin_hz(s, best);
        out->freq_hz = base + off * s->bin_hz;
    }
    return 1;
}
