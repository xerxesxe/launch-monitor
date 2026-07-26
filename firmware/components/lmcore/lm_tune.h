/*
 * lm_tune.h — Laufzeit-Tuning: Name → Parameter, mit Grenzen (ADR-58).
 *
 * Die TUNING-Werte aus shot_tuning.h sind Compile-Zeit-Konstanten; am
 * Abschlagplatz hieße jede Anpassung Reflash. Dieses Modul übersetzt
 * `set <name> <wert>` von der Konsole in eine geprüfte Änderung an der
 * aktiven shot_config_t bzw. lm_trigger_cfg_t.
 *
 * BEWUSST HIER (lmcore) statt in main/: Die Tabelle, die Grenzen und die
 * Konsistenzprüfungen sind genau die Sorte Logik, die stumm falsch werden
 * kann — also host-getestet. In main/ bleibt nur das Queue-Routing.
 *
 * Die Änderungen gelten bis zum Reboot. Bewährte Werte trägt man in
 * shot_tuning.h ein — die Datei bleibt die einzige dauerhafte Quelle (ADR-8).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_TUNE_H
#define LM_TUNE_H

#include "shot_analyzer.h"
#include "lm_trigger.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LM_TUNE_TARGET_SHOT = 0,     /* wirkt auf shot_config_t   (dsp_task)     */
    LM_TUNE_TARGET_TRIGGER = 1   /* wirkt auf lm_trigger_cfg_t (trigger_task) */
} lm_tune_target_t;

typedef struct {
    const char      *name;       /* Konsolenname, z. B. "peak_snr" */
    lm_tune_target_t target;
    float            min, max;   /* harte Grenzen, inklusive */
    const char      *unit;       /* nur Anzeige */
} lm_tune_param_t;

/* Update-Nachricht für die Task-Queues (main/). */
typedef struct {
    int   idx;                   /* Index in der Tabelle */
    float value;
} lm_tune_msg_t;

int lm_tune_count(void);
const lm_tune_param_t *lm_tune_param(int idx);   /* NULL bei ungültigem idx */

/* Name (case-sensitiv, wie auf der Konsole) → Tabellenindex, -1 wenn unbekannt. */
int lm_tune_find(const char *name);

/* Wert anwenden. Rückgabe:
 *   0  angewendet
 *  -1  ungültige Argumente / falsches Target für diese Funktion
 *  -2  Wert außerhalb [min, max]
 *  -3  Ergebnis wäre inkonsistent (z. B. Fensterüberlappung, Frame-Budget) —
 *      die Config bleibt dann UNVERÄNDERT. */
int lm_tune_apply_shot(shot_config_t *cfg, int idx, float value);
int lm_tune_apply_trigger(lm_trigger_cfg_t *cfg, int idx, float value);

/* Aktuellen Wert eines Parameters aus der jeweiligen Config lesen
 * (für `set` ohne Wert / Anzeige). Rückgabe 0, -1 bei falschem Target. */
int lm_tune_read_shot(const shot_config_t *cfg, int idx, float *out);
int lm_tune_read_trigger(const lm_trigger_cfg_t *cfg, int idx, float *out);

#ifdef __cplusplus
}
#endif
#endif /* LM_TUNE_H */
