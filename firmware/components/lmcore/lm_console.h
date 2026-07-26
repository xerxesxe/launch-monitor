/*
 * lm_console.h — Zeilenbasierte serielle Kommandos.
 *
 * Die Spec fordert einen per Kommando umschaltbaren Debug-Modus. Der Parser ist
 * plattformunabhängig und getestet, weil ein Pufferüberlauf beim Einlesen einer
 * überlangen Zeile auf einem MCU direkt in den Stack schreiben würde.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_CONSOLE_H
#define LM_CONSOLE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LM_CMD_NONE = 0,      /* Leerzeile */
    LM_CMD_HELP,
    LM_CMD_DEBUG_ON,
    LM_CMD_DEBUG_OFF,
    LM_CMD_STATS,
    LM_CMD_STATS_RESET,
    LM_CMD_DUMP,          /* letztes Spektrogramm als CSV */
    LM_CMD_CFG,           /* aktive Tuning-Werte ausgeben */
    LM_CMD_MOCK,          /* einen synthetischen Schuss auslösen */
    LM_CMD_REC,           /* Ring-Rohdaten als Hex dumpen (ADR-57) */
    LM_CMD_SET,           /* Laufzeit-Tuning: set <name> <wert> (ADR-58) */
    LM_CMD_LAST,          /* letzte Ergebnisse erneut ausgeben */
    LM_CMD_UNKNOWN
} lm_cmd_t;

#define LM_CONSOLE_LINE_MAX 96

typedef struct {
    char   buf[LM_CONSOLE_LINE_MAX];
    size_t len;
    int    acc_overflow;  /* Overflow der Zeile, die gerade eingelesen wird */
    int    overflow;      /* Overflow der zuletzt FERTIGEN Zeile */
} lm_console_t;

void lm_console_init(lm_console_t *c);

/* Ein Zeichen einspeisen. Rückgabe 1, wenn eine Zeile vollständig ist
 * (dann liefert lm_console_line() sie), sonst 0.
 * Überlange Zeilen werden verworfen und als LM_CMD_UNKNOWN gemeldet — es wird
 * NIE über den Puffer hinaus geschrieben. */
int lm_console_feed_char(lm_console_t *c, char ch);

/* Die fertige Zeile (nullterminiert). Nur nach Rückgabe 1 gültig. */
const char *lm_console_line(const lm_console_t *c);

/* War die letzte Zeile zu lang? */
int lm_console_overflowed(const lm_console_t *c);

/* Kommando einer Zeile bestimmen. Groß-/Kleinschreibung und umgebende
 * Leerzeichen sind egal. `arg` erhält (optional) das erste Argument,
 * `arg2` das zweite (für `set <name> <wert>`). Beide dürfen NULL sein. */
lm_cmd_t lm_console_parse(const char *line, char *arg, size_t arg_len,
                          char *arg2, size_t arg2_len);

/* Hilfetext (mehrzeilig, \n-getrennt). */
const char *lm_console_help(void);

#ifdef __cplusplus
}
#endif
#endif /* LM_CONSOLE_H */
