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
    size_t    capacity;    /* MUSS Zweierpotenz sein, siehe ADR-45 */
    /* Monoton: insgesamt geschriebene Samples.
     *
     * NEBENLÄUFIGKEIT (ADR-43): Genau EIN Schreiber (sampler_task) und genau
     * EIN Leser (dsp_task). `volatile` ist hier notwendig UND ausreichend:
     *  - notwendig, weil dsp_task in einer Warteschleife auf Wachstum pollt.
     *    Ohne volatile zieht der Optimierer den Ladevorgang aus der Schleife
     *    (mit -flto reproduzierbar) und die Schleife hängt für immer.
     *  - ausreichend, weil ein ausgerichteter 32-bit-Zugriff auf ESP32 atomar
     *    ist und Schreiber und Leser auf DEMSELBEN KERN laufen. Es kann also
     *    kein halb sichtbarer Wert entstehen.
     *
     * ⚠ Die zweite Hälfte ist eine BEDINGUNG, keine Chip-Eigenschaft
     * (ADR-53). Sie hielt bisher trivial, weil der zwischenzeitlich erwogene
     * C6 nur einen Anwendungskern hat. Auf dem S3 hält sie nur, solange
     * sampler_task und dsp_task in app_main.c auf denselben Kern gepinnt sind
     * (beide LM_CORE_DSP). Wer sie trennt, braucht zusätzlich Release-/
     * Acquire-Barrieren: der Xtensa LX7 ordnet Stores über Kerne hinweg nicht,
     * `total` könnte also vor den Daten sichtbar werden, auf die es zeigt.
     * Der Leser würde dann ungeschriebene Samples als gültig ansehen — und
     * ausgerechnet dieser Fehlermodus meldet Erfolg statt zu scheitern. */
    volatile size_t total;
} lm_ring_t;

/* Rückgabe 0 bei Erfolg.
 * capacity muss > 0 UND eine ZWEIERPOTENZ sein (ADR-45): Nur dann bleibt die
 * Slot-Abbildung `total % capacity` über den size_t-Überlauf hinweg konsistent
 * (2^32 mod capacity == 0). Bei 40 kHz läuft ein 32-bit-`total` nach knapp
 * 30 Betriebsstunden über — mit anderer Kapazität lieferte der Snapshot danach
 * still falsche Daten. */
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
/* WICHTIG: Prüft die Verfügbarkeit VOR und NACH dem Kopieren (ADR-43). Wird der
 * Leser mitten im Kopieren verdrängt und überschreibt der Schreiber dabei den
 * Anfang des Fensters, schlägt der Aufruf fehl — statt ein zerrissenes Fenster
 * als Erfolg zu melden. Genau das war vorher der Fall und ist der schlimmste
 * Fehlermodus für ein Messgerät: eine plausibel aussehende Falschmessung. */
int lm_ring_snapshot(const lm_ring_t *r, size_t center, size_t pre, size_t post,
                     float adc_full_scale, float *out, size_t out_len,
                     size_t *impact_index);

/* Rohdaten-Dump für das `rec`-Kommando (ADR-57). */
typedef struct {
    size_t n;            /* kopierte Samples */
    size_t first_total;  /* Gesamtposition von dst[0] (Ring-Zählung) */
    size_t torn_head;    /* so viele der ÄLTESTEN Samples sind womöglich
                          * schon vom weiterlaufenden Schreiber überschrieben
                          * — beim Auswerten verwerfen */
} lm_ring_dump_meta_t;

/* Kopiert die letzten min(total, capacity) Samples ROH (uint16-ADC-Codes) in
 * chronologischer Reihenfolge nach dst (ältestes zuerst).
 *
 * Anders als lm_ring_snapshot schlägt das bei nebenläufigem Schreiben NICHT
 * fehl: Ein Diagnose-Dump, der praktisch nie gelingt, wäre nutzlos — der
 * Schreiber überholt den Dump ja gerade am ältesten Rand. Stattdessen meldet
 * torn_head ehrlich, wie viele der ältesten Samples verdächtig sind; der
 * Konsument (Host-Replay) schneidet sie ab. Für die MESSUNG bleibt
 * lm_ring_snapshot mit seiner harten Nachprüfung die einzige Quelle.
 *
 * dst_len muss >= min(total, capacity) sein. Rückgabe 0, <0 bei Fehler. */
int lm_ring_dump(const lm_ring_t *r, uint16_t *dst, size_t dst_len,
                 lm_ring_dump_meta_t *meta);

#ifdef __cplusplus
}
#endif
#endif /* LM_RING_H */
