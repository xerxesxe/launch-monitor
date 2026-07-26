/*
 * lm_ring.c — Sample-Ringpuffer mit Snapshot. Siehe lm_ring.h (ADR-31, ADR-32).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_ring.h"

#include <stdint.h>
#include <string.h>

int lm_ring_init(lm_ring_t *r, uint16_t *buf, size_t capacity)
{
    if (!r || !buf || capacity == 0) return -1;
    /* Zweierpotenz erzwingen (ADR-45) — sonst bricht die Slot-Abbildung beim
     * size_t-Überlauf nach ~30 h Laufzeit, und zwar stumm. */
    if ((capacity & (capacity - 1)) != 0) return -1;
    r->data = buf;
    r->capacity = capacity;
    r->total = 0;
    return 0;
}

int lm_ring_put(lm_ring_t *r, uint16_t v)
{
    if (!r || !r->data) return -1;
    r->data[r->total % r->capacity] = v;
    ++r->total;
    return 0;
}

int lm_ring_write(lm_ring_t *r, const uint16_t *src, size_t n)
{
    if (!r || !r->data) return -1;
    if (n == 0) return 0;
    if (!src) return -1;

    /* Ist der Block größer als der Ring, überlebt nur sein Schwanz. Die
     * übersprungenen Samples müssen aber in `total` mitzählen, sonst stimmt
     * die Verfügbarkeitsrechnung nicht mehr. Danach greift der Normalfall. */
    if (n > r->capacity) {
        const size_t skip = n - r->capacity;
        r->total += skip;
        src += skip;
        n = r->capacity;
    }

    const size_t pos = r->total % r->capacity;
    const size_t first = (r->capacity - pos < n) ? (r->capacity - pos) : n;
    memcpy(r->data + pos, src, first * sizeof(uint16_t));
    if (first < n)
        memcpy(r->data, src + first, (n - first) * sizeof(uint16_t));
    r->total += n;
    return 0;
}

size_t lm_ring_total(const lm_ring_t *r)
{
    return r ? r->total : 0;
}

int lm_ring_window_available(const lm_ring_t *r, size_t center,
                             size_t pre, size_t post)
{
    if (!r || !r->data) return 0;
    if (pre + post == 0) return 0;
    if (pre + post > r->capacity) return 0;
    if (center < pre) return 0;                       /* vor dem Anfang */
    if (post > SIZE_MAX - center) return 0;           /* Überlauf (NIT 6) */
    const size_t start = center - pre;
    const size_t end   = center + post;               /* exklusiv */
    if (end > r->total) return 0;                     /* noch nicht geschrieben */
    /* Ältestes noch vorhandenes Sample: total - capacity (falls übergelaufen). */
    const size_t oldest = (r->total > r->capacity) ? (r->total - r->capacity) : 0;
    if (start < oldest) return 0;                     /* schon überschrieben */
    return 1;
}

int lm_ring_dump(const lm_ring_t *r, uint16_t *dst, size_t dst_len,
                 lm_ring_dump_meta_t *meta)
{
    if (meta) { meta->n = 0; meta->first_total = 0; meta->torn_head = 0; }
    if (!r || !r->data || !dst || !meta) return -1;

    const size_t total_before = r->total;
    const size_t n = (total_before < r->capacity) ? total_before : r->capacity;
    if (n == 0) return -1;                     /* noch nichts geschrieben */
    if (dst_len < n) return -1;

    const size_t start = total_before - n;     /* ältestes Sample */

    /* Chronologisch in höchstens zwei memcpy-Stücken: [pos..cap) + [0..pos).
     * Bei 16 KiB dauert das ~100 µs — der Schreiber schafft in der Zeit
     * höchstens einen DMA-Block, und genau den weist torn_head aus. */
    const size_t pos = start % r->capacity;
    const size_t first = (r->capacity - pos < n) ? (r->capacity - pos) : n;
    memcpy(dst, r->data + pos, first * sizeof(uint16_t));
    if (first < n)
        memcpy(dst + first, r->data, (n - first) * sizeof(uint16_t));

    const size_t total_after = r->total;
    size_t delta = total_after - total_before;
    if (delta > n) delta = n;

    meta->n = n;
    meta->first_total = start;
    meta->torn_head = delta;
    return 0;
}

int lm_ring_snapshot(const lm_ring_t *r, size_t center, size_t pre, size_t post,
                     float adc_full_scale, float *out, size_t out_len,
                     size_t *impact_index)
{
    if (!r || !r->data || !out) return -1;
    if (adc_full_scale <= 0.0f) return -1;
    const size_t n = pre + post;
    if (n == 0 || out_len < n) return -1;
    if (!lm_ring_window_available(r, center, pre, post)) return -1;

    const size_t start = center - pre;

    /* Erst rohe Werte holen und Mittelwert bilden (ADR-32): der MAX9814 sitzt
     * auf 1,25 V, also nicht auf ADC-Mittenskala — ein fester Offset waere
     * falsch. */
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const uint16_t v = r->data[(start + i) % r->capacity];
        out[i] = (float)v;
        sum += (double)v;
    }

    /* NACHPRÜFUNG (ADR-43): Der Schreiber lief während des Kopierens weiter.
     * Hat er den Anfang des Fensters überschrieben, ist das Ergebnis
     * zerrissen — dann Fehler melden statt Datenmüll als Erfolg auszugeben.
     * Kostet einen Vergleich und stellt die Zusage aus ADR-41
     * ("verloren, aber nicht falsch") tatsächlich her. */
    {
        const size_t total_after = r->total;
        const size_t oldest_after =
            (total_after > r->capacity) ? (total_after - r->capacity) : 0;
        if (start < oldest_after) return -1;
    }

    const float mean = (float)(sum / (double)n);
    const float inv = 1.0f / adc_full_scale;
    for (size_t i = 0; i < n; ++i)
        out[i] = (out[i] - mean) * inv;

    if (impact_index) *impact_index = pre;
    return 0;
}
