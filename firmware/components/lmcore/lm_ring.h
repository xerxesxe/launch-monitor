/*
 * lm_ring.h — Sample-Ringpuffer mit Snapshot um einen Zeitpunkt.
 *
 * Der ADC schreibt kontinuierlich (DMA), der DSP-Task friert bei einem Trigger
 * ein Fenster ein. Genau hier beißen Off-by-ones und Überschreib-Rennen, also
 * ist das eine eigene, host-getestete Einheit statt Logik in einer IDF-Task.
 *
 * ENTSCHEIDEND (ADR-31): Die Schreibposition ist ein MONOTONER Gesamtzähler,
 * kein Modulo-Index. Nur damit lässt sich überhaupt prüfen, ob ein
 * angefordertes Fenster noch im Puffer liegt oder schon überschrieben wurde.
 * Ein Modulo-Index kann "zu alt" nicht von "gerade geschrieben" unterscheiden —
 * der Fehler wäre stumm und das Ergebnis wäre Datenmüll mit gültigem Aussehen.
 *
 * DC-ENTFERNUNG (ADR-32): Der Snapshot zieht den Mittelwert des Fensters ab.
 * Der MAX9814 sitzt auf 1,25 V, also NICHT auf ADC-Mittenskala — ein fester
 * Offset wäre falsch. Nebeneffekt: ein reiner DC-Pegel wird exakt null und
 * fällt dadurch sauber durch den absoluten Energieboden (ADR-7b).
 *
 * Plattformunabhängig, keine IDF-Abhängigkeit.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_RING_H
#define LM_RING_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t *data;        /* vom Aufrufer bereitgestellt, capacity Elemente */
    size_t    capacity;
    size_t    total;       /* monoton: insgesamt geschriebene Samples */
} lm_ring_t;

/* Rückgabe 0 bei Erfolg. capacity muss > 0 sein. */
int lm_ring_init(lm_ring_t *r, uint16_t *buf, size_t capacity);

/* Block anhängen. Läuft über (überschreibt Ältestes). Rückgabe 0 bei Erfolg. */
int lm_ring_write(lm_ring_t *r, const uint16_t *src, size_t n);

/* Ein einzelnes Sample anhängen (für Tests und MOCK-Playback). */
int lm_ring_put(lm_ring_t *r, uint16_t v);

/* Gesamtzahl je geschriebener Samples (monoton). */
size_t lm_ring_total(const lm_ring_t *r);

/* Liegt das Fenster [center - pre, center + post) noch vollständig im Puffer? */
int lm_ring_window_available(const lm_ring_t *r, size_t center, size_t pre, size_t post);

/* Fenster um `center` (Gesamtposition) als float extrahieren, Mittelwert
 * abgezogen und auf etwa +-1 skaliert (adc_full_scale = z. B. 4096).
 *
 *   out      : mindestens pre + post floats
 *   impact_index (optional): Index des Zentrums innerhalb out[] == pre
 *
 * Rückgabe 0 bei Erfolg, <0 wenn das Fenster nicht (mehr) verfügbar ist oder
 * die Argumente unbrauchbar sind. Ein Fehler ist damit vom Ergebnis
 * unterscheidbar — kein stiller Datenmüll. */
int lm_ring_snapshot(const lm_ring_t *r, size_t center, size_t pre, size_t post,
                     float adc_full_scale, float *out, size_t out_len,
                     size_t *impact_index);

#ifdef __cplusplus
}
#endif
#endif /* LM_RING_H */
