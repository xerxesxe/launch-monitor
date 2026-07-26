/*
 * lm_console.c — serieller Kommando-Parser. Siehe lm_console.h.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_console.h"

#include <string.h>

static const char HELP[] =
    "Kommandos:\n"
    "  help | ?          diese Uebersicht\n"
    "  debug on|off      Diagnosefelder und Spektrogramm-Dumps\n"
    "  stats             Zaehler ausgeben\n"
    "  stats reset       Zaehler nullen\n"
    "  last              letzte Ergebnisse erneut ausgeben\n"
    "  rec               Ring-Rohdaten als Hex dumpen (-> lm_replay)\n"
    "  set               Tuning-Parameter auflisten\n"
    "  set <name> <wert> Tuning-Parameter setzen (bis zum Reboot)\n"
    "  dump              letztes Spektrogramm als CSV\n"
    "  cfg               aktive Tuning-Werte\n"
    "  mock              synthetischen Schuss ausloesen\n";

void lm_console_init(lm_console_t *c)
{
    if (!c) return;
    c->buf[0] = '\0';
    c->len = 0;
    c->acc_overflow = 0;
    c->overflow = 0;
}

int lm_console_feed_char(lm_console_t *c, char ch)
{
    if (!c) return 0;

    if (ch == '\n') {
        /* Zeile fertig — evtl. abschließendes CR entfernen. */
        if (c->len > 0 && c->buf[c->len - 1] == '\r') --c->len;
        c->buf[c->len] = '\0';
        c->len = 0;
        /* Das gemeldete Flag beschreibt GENAU diese Zeile (NIT 9). Vorher wurde
         * es über die Zeilengrenze getragen, sodass eine leere Zeile direkt
         * nach einer überlangen fälschlich als "zu lang" gemeldet wurde. */
        c->overflow = c->acc_overflow;
        c->acc_overflow = 0;
        return 1;
    }

    if (c->len + 1 < sizeof(c->buf)) {
        c->buf[c->len++] = ch;
    } else {
        /* Ab hier verwerfen. Es wird NIE über den Puffer hinaus geschrieben;
         * der Rest der Zeile landet im Nichts, das Flag meldet es. */
        c->acc_overflow = 1;
    }
    return 0;
}

const char *lm_console_line(const lm_console_t *c)
{
    static const char empty[] = "";
    return c ? c->buf : empty;
}

int lm_console_overflowed(const lm_console_t *c)
{
    return c ? c->overflow : 0;
}

const char *lm_console_help(void) { return HELP; }

/* --- Parser --------------------------------------------------------------- */

static int is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* Token ab *p lesen (kleingeschrieben), *p hinter das Token setzen.
 * Rückgabe: Länge des Tokens. */
static size_t token(const char **p, char *out, size_t out_n)
{
    const char *s = *p;
    while (*s && is_space(*s)) ++s;
    size_t k = 0;
    while (*s && !is_space(*s)) {
        if (k + 1 < out_n) out[k] = lower(*s);
        ++k; ++s;
    }
    if (out_n > 0) out[(k < out_n - 1) ? k : out_n - 1] = '\0';
    *p = s;
    return k;
}

static void copy_token(const char *src, char *dst, size_t dst_len)
{
    if (!dst || dst_len == 0) return;
    size_t k = 0;
    while (src[k] && k + 1 < dst_len) { dst[k] = src[k]; ++k; }
    dst[k] = '\0';
}

lm_cmd_t lm_console_parse(const char *line, char *arg, size_t arg_len,
                          char *arg2, size_t arg2_len)
{
    if (arg && arg_len > 0) arg[0] = '\0';
    if (arg2 && arg2_len > 0) arg2[0] = '\0';
    if (!line) return LM_CMD_NONE;

    const char *p = line;
    char cmd[24];
    if (token(&p, cmd, sizeof(cmd)) == 0) return LM_CMD_NONE;

    char a[24], b[24];
    const size_t alen = token(&p, a, sizeof(a));
    const size_t blen = token(&p, b, sizeof(b));
    if (alen > 0) copy_token(a, arg, arg_len);
    if (blen > 0) copy_token(b, arg2, arg2_len);

    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "?") == 0) return LM_CMD_HELP;
    if (strcmp(cmd, "dump") == 0) return LM_CMD_DUMP;
    if (strcmp(cmd, "cfg")  == 0) return LM_CMD_CFG;
    if (strcmp(cmd, "mock") == 0) return LM_CMD_MOCK;
    if (strcmp(cmd, "rec")  == 0) return LM_CMD_REC;
    if (strcmp(cmd, "last") == 0) return LM_CMD_LAST;
    /* `set` auch ohne/mit halben Argumenten melden — die Fehlerbehandlung
     * ("kenne ich nicht" vs. "Wert fehlt") gehört zum Kommando, nicht zum
     * Parser. Ohne Argumente = Liste anzeigen. */
    if (strcmp(cmd, "set")  == 0) return LM_CMD_SET;

    if (strcmp(cmd, "debug") == 0) {
        if (strcmp(a, "on")  == 0) return LM_CMD_DEBUG_ON;
        if (strcmp(a, "off") == 0) return LM_CMD_DEBUG_OFF;
        return LM_CMD_UNKNOWN;                 /* Argument fehlt/ungültig */
    }
    if (strcmp(cmd, "stats") == 0) {
        if (alen == 0) return LM_CMD_STATS;
        if (strcmp(a, "reset") == 0) return LM_CMD_STATS_RESET;
        return LM_CMD_UNKNOWN;
    }
    return LM_CMD_UNKNOWN;
}
