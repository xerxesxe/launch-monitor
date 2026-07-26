/*
 * shot_json.h — Serialisierung der Messergebnisse als JSON-Zeilen.
 *
 * Plattformunabhängig und damit host-getestet: Das Ausgabeformat ist die
 * Schnittstelle zu Home Assistant und (Phase 3) zur iPhone-App. Ein
 * Formatfehler oder eine abgeschnittene Zeile fällt sonst erst auf der anderen
 * Seite auf.
 *
 * ABWEICHUNG VON DER ÜBERGABE (ADR-36): Das dort dokumentierte JSON hat kein
 * Feld für die Unsicherheit. Ein Konsument, der wie im Akzeptanzkriterium auf
 * `confidence > 0.7` filtert, könnte eine unplausible Messung nicht erkennen.
 * Deshalb enthält das Shot-Event zusätzlich `smash_uncertain`. Verworfene
 * Ereignisse werden als eigenes Event mit `reason` gemeldet, statt still
 * verschluckt zu werden — die Spec verlangt sie zu "zählen", und am
 * Abschlagplatz will man wissen, WARUM nichts kam.
 *
 * TRUNKIERUNG (ADR-37): Alle Funktionen geben bei zu kleinem Puffer -1 zurück
 * und schreiben nichts Halbes. Eine abgeschnittene JSON-Zeile wäre für den
 * Konsumenten kaputt und schwer zu diagnostizieren.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_SHOT_JSON_H
#define LM_SHOT_JSON_H

#include <stddef.h>
#include <stdint.h>
#include "shot_analyzer.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Laufzeitzähler. Die Spec verlangt, Fehlauslösungen zu zählen; hier sind es
 * alle Ereignisklassen, damit sich Trigger-Schwellen am Aufbau bewerten
 * lassen.
 *
 * _Atomic (ADR-56): Auf die Zähler schreiben DREI Tasks — trigger_task
 * (triggers, queue_dropped), dsp_task (snapshot_missed, queue_dropped,
 * lm_stats_count) und output_task (stats reset per Konsole). Ein plain `++`
 * ist Load-Modify-Store; wird es unterbrochen, verschwinden Zählungen — und
 * zwar genau in den Diagnosezahlen, mit denen man am Aufbau Trigger-Schwellen
 * bewertet. `queue_dropped` hat sogar zwei Schreiber-Tasks. Auf Xtensa und
 * dem Host sind 32-bit-Atomics lock-frei, der `++` kostet praktisch nichts. */
typedef struct {
    _Atomic uint32_t triggers;          /* Impact-Trigger insgesamt */
    _Atomic uint32_t shots_valid;       /* gültige Messungen */
    _Atomic uint32_t rejects_total;
    _Atomic uint32_t rej_no_ball;
    _Atomic uint32_t rej_inconsistent;
    _Atomic uint32_t rej_harmonic;
    _Atomic uint32_t rej_phantom;
    _Atomic uint32_t rej_other;
    _Atomic uint32_t snapshot_missed;   /* Fenster war überschrieben (zu langsam) */
    _Atomic uint32_t queue_dropped;     /* Impact-/Ergebnis-Queue voll */
    /* Auswertungsdauer (ADR-59): letzte und maximale Laufzeit von
     * shot_analyze in µs. Bisher stand die Zahl nur im Debug-Log — für die
     * Deadline-Frage (ADR-41: bleibt die Kopier-Marge?) will man sie im
     * stats-JSON, ohne den Debug-Modus einzuschalten. */
    _Atomic uint32_t analyze_last_us;
    _Atomic uint32_t analyze_max_us;
} lm_stats_t;

void lm_stats_reset(lm_stats_t *s);
/* Zählt ein Analyseergebnis in die Statistik ein. */
void lm_stats_count(lm_stats_t *s, const shot_result_t *r);

typedef struct {
    uint32_t    ts_ms;         /* Zeitstempel des Ereignisses */
    int         gain_db;       /* Verstärkereinstellung (Doku im Datensatz) */
    int         include_diag;  /* Debug-Modus: Diagnosefelder mitschicken */
    const char *fw_version;
} shot_json_ctx_t;

/* Alle Funktionen: Rückgabe = geschriebene Zeichen ohne NUL, oder -1 bei
 * Fehler/zu kleinem Puffer. Es wird immer eine vollständige Zeile ohne
 * Zeilenumbruch geschrieben. */
int shot_json_shot(char *buf, size_t n, const shot_result_t *r,
                   const shot_json_ctx_t *ctx);
int shot_json_reject(char *buf, size_t n, const shot_result_t *r,
                     const shot_json_ctx_t *ctx);
int shot_json_status(char *buf, size_t n, int online, const shot_json_ctx_t *ctx);
/* ring_samples: aktueller Stand von lm_ring_total(). Steht der Zähler bei
 * zwei aufeinanderfolgenden stats-Aufrufen still, ist die ADC-Erfassung tot —
 * vorher war dieser Ausfall unsichtbar, weil der Sampler still auf
 * ADC_MAX_DELAY blockiert (ADR-59). */
int shot_json_stats(char *buf, size_t n, const lm_stats_t *s,
                    size_t ring_samples, const shot_json_ctx_t *ctx);

/* Empfohlene Puffergröße für alle Varianten inklusive Diagnose. */
#define SHOT_JSON_MAX 512

#ifdef __cplusplus
}
#endif
#endif /* LM_SHOT_JSON_H */
