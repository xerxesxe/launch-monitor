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
 * lassen. */
typedef struct {
    uint32_t triggers;          /* Impact-Trigger insgesamt */
    uint32_t shots_valid;       /* gültige Messungen */
    uint32_t rejects_total;
    uint32_t rej_no_ball;
    uint32_t rej_inconsistent;
    uint32_t rej_harmonic;
    uint32_t rej_phantom;
    uint32_t rej_other;
    uint32_t snapshot_missed;   /* Fenster war überschrieben (zu langsam) */
    uint32_t queue_dropped;     /* Ausgabe-Queue voll */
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
int shot_json_stats(char *buf, size_t n, const lm_stats_t *s,
                    const shot_json_ctx_t *ctx);

/* Empfohlene Puffergröße für alle Varianten inklusive Diagnose. */
#define SHOT_JSON_MAX 512

#ifdef __cplusplus
}
#endif
#endif /* LM_SHOT_JSON_H */
