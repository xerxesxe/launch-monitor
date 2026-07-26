/*
 * test_lm_console.c — serieller Kommando-Parser.
 *
 * Der Überlaufschutz ist der eigentliche Grund für diesen Test: auf dem MCU
 * würde eine überlange Eingabezeile sonst über den Puffer hinaus schreiben.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_console.h"
#include "test_util.h"

#include <string.h>

/* Ganze Zeile einspeisen, Rückgabe: 1 wenn eine Zeile fertig wurde. */
static int feed_line(lm_console_t *c, const char *s)
{
    int done = 0;
    for (const char *p = s; *p; ++p) done = lm_console_feed_char(c, *p);
    return done;
}

int main(void)
{
    T_BEGIN;
    lm_console_t c;
    char arg[32];

    lm_console_init(&c);
    T_CHECK(lm_console_overflowed(&c) == 0, "init: kein Overflow");

    /* --- Zeilenerkennung ---------------------------------------------- */
    T_CHECK(feed_line(&c, "help\n") == 1, "LF beendet die Zeile");
    T_CHECK(strcmp(lm_console_line(&c), "help") == 0, "Zeile ohne LF geliefert");

    lm_console_init(&c);
    T_CHECK(feed_line(&c, "help\r\n") == 1, "CRLF beendet die Zeile");
    T_CHECK(strcmp(lm_console_line(&c), "help") == 0, "CR wird entfernt");

    lm_console_init(&c);
    T_CHECK(feed_line(&c, "help") == 0, "ohne Zeilenende noch nicht fertig");

    lm_console_init(&c);
    T_CHECK(feed_line(&c, "\n") == 1, "Leerzeile ist eine Zeile");
    T_CHECK(lm_console_parse(lm_console_line(&c), NULL, 0, NULL, 0) == LM_CMD_NONE,
            "Leerzeile -> LM_CMD_NONE");

    /* --- Kommandos ---------------------------------------------------- */
    struct { const char *line; lm_cmd_t want; } cases[] = {
        { "help",           LM_CMD_HELP },
        { "?",              LM_CMD_HELP },
        { "debug on",       LM_CMD_DEBUG_ON },
        { "debug off",      LM_CMD_DEBUG_OFF },
        { "stats",          LM_CMD_STATS },
        { "stats reset",    LM_CMD_STATS_RESET },
        { "dump",           LM_CMD_DUMP },
        { "cfg",            LM_CMD_CFG },
        { "mock",           LM_CMD_MOCK },
        { "",               LM_CMD_NONE },
        { "quatsch",        LM_CMD_UNKNOWN },
        { "debug",          LM_CMD_UNKNOWN },     /* Argument fehlt */
        { "debug maybe",    LM_CMD_UNKNOWN },     /* ungueltiges Argument */
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        T_CHECK(lm_console_parse(cases[i].line, NULL, 0, NULL, 0) == cases[i].want,
                cases[i].line[0] ? cases[i].line : "(leer)");

    /* --- Robustheit gegen Formatierung -------------------------------- */
    T_CHECK(lm_console_parse("  help  ", NULL, 0, NULL, 0) == LM_CMD_HELP, "Leerzeichen egal");
    T_CHECK(lm_console_parse("HELP", NULL, 0, NULL, 0) == LM_CMD_HELP, "Grossschreibung egal");
    T_CHECK(lm_console_parse("DeBuG On", NULL, 0, NULL, 0) == LM_CMD_DEBUG_ON, "gemischt");
    T_CHECK(lm_console_parse("debug   on", NULL, 0, NULL, 0) == LM_CMD_DEBUG_ON,
            "mehrere Leerzeichen");
    T_CHECK(lm_console_parse("\tstats\t", NULL, 0, NULL, 0) == LM_CMD_STATS, "Tabs egal");
    T_CHECK(lm_console_parse(NULL, NULL, 0, NULL, 0) == LM_CMD_NONE, "NULL -> NONE");

    /* --- Argument-Ausgabe --------------------------------------------- */
    {
        arg[0] = 'x';
        T_CHECK(lm_console_parse("debug on", arg, sizeof(arg), NULL, 0)
                    == LM_CMD_DEBUG_ON, "parse mit arg");
        T_CHECK(strcmp(arg, "on") == 0, "Argument extrahiert");
        T_CHECK(lm_console_parse("help", arg, sizeof(arg), NULL, 0)
                    == LM_CMD_HELP, "ohne arg");
        T_CHECK(arg[0] == '\0', "arg wird geleert wenn keines da ist");
        /* Zu kleines arg-Puffer darf nicht ueberlaufen. */
        char tiny[3];
        lm_console_parse("debug on", tiny, sizeof(tiny), NULL, 0);
        T_CHECK(strlen(tiny) < sizeof(tiny), "arg-Puffer nicht ueberschritten");
    }

    /* --- set: zwei Argumente (ADR-58) ---------------------------------- */
    {
        char a1[24], a2[24];
        T_CHECK(lm_console_parse("set peak_snr 12.5", a1, sizeof(a1),
                                 a2, sizeof(a2)) == LM_CMD_SET, "set erkannt");
        T_CHECK(strcmp(a1, "peak_snr") == 0, "arg1 = Name");
        T_CHECK(strcmp(a2, "12.5") == 0, "arg2 = Wert");
        /* Exponentenschreibweise überlebt die Kleinschreibung (strtof kann
         * beides — aber nur, wenn das 'e' ankommt). */
        T_CHECK(lm_console_parse("SET PEAK_ABS_MIN 1E-4", a1, sizeof(a1),
                                 a2, sizeof(a2)) == LM_CMD_SET, "set gross");
        T_CHECK(strcmp(a2, "1e-4") == 0, "Wert kleingeschrieben, e erhalten");
        /* Ohne Argumente ist es die Liste, kein Fehler. */
        T_CHECK(lm_console_parse("set", a1, sizeof(a1), a2, sizeof(a2))
                    == LM_CMD_SET, "set ohne Argumente = Liste");
        T_CHECK(a1[0] == '\0' && a2[0] == '\0', "args geleert");
        /* Neue Kommandos rec/last. */
        T_CHECK(lm_console_parse("rec", NULL, 0, NULL, 0) == LM_CMD_REC, "rec");
        T_CHECK(lm_console_parse("last", NULL, 0, NULL, 0) == LM_CMD_LAST,
                "last");
    }

    /* --- Ueberlauf: ueberlange Zeile wird verworfen, nie geschrieben --- */
    {
        lm_console_init(&c);
        char big[LM_CONSOLE_LINE_MAX * 3];
        memset(big, 'A', sizeof(big) - 2);
        big[sizeof(big) - 2] = '\n';
        big[sizeof(big) - 1] = '\0';
        int done = feed_line(&c, big);
        T_CHECK(done == 1, "auch die ueberlange Zeile endet");
        T_CHECK(lm_console_overflowed(&c) == 1, "Overflow gemeldet");
        T_CHECK(strlen(lm_console_line(&c)) < LM_CONSOLE_LINE_MAX,
                "Zeile bleibt in den Puffergrenzen");
        T_CHECK(lm_console_parse(lm_console_line(&c), NULL, 0, NULL, 0) == LM_CMD_UNKNOWN,
                "ueberlange Zeile -> UNKNOWN");

        /* Nach dem Overflow muss die naechste Zeile normal funktionieren. */
        T_CHECK(feed_line(&c, "stats\n") == 1, "naechste Zeile ok");
        T_CHECK(lm_console_overflowed(&c) == 0, "Overflow-Flag zurueckgesetzt");
        T_CHECK(lm_console_parse(lm_console_line(&c), NULL, 0, NULL, 0) == LM_CMD_STATS,
                "Kommando nach Overflow erkannt");
    }

    /* --- Mehrere Zeilen in Folge -------------------------------------- */
    {
        lm_console_init(&c);
        const char *stream = "debug on\nstats\ncfg\n";
        lm_cmd_t got[3]; int k = 0;
        for (const char *p = stream; *p; ++p)
            if (lm_console_feed_char(&c, *p) == 1 && k < 3)
                got[k++] = lm_console_parse(lm_console_line(&c), NULL, 0, NULL, 0);
        T_CHECK(k == 3, "drei Zeilen erkannt");
        T_CHECK(got[0] == LM_CMD_DEBUG_ON && got[1] == LM_CMD_STATS
                && got[2] == LM_CMD_CFG, "alle drei korrekt");
    }

    /* --- Hilfetext ---------------------------------------------------- */
    {
        const char *h = lm_console_help();
        T_CHECK(h != NULL && strlen(h) > 20, "Hilfetext vorhanden");
        T_CHECK(strstr(h, "debug") != NULL, "Hilfe nennt debug");
        T_CHECK(strstr(h, "stats") != NULL, "Hilfe nennt stats");
        T_CHECK(strstr(h, "mock") != NULL, "Hilfe nennt mock");
    }

    /* --- NULL-Sicherheit ---------------------------------------------- */
    lm_console_init(NULL);
    T_CHECK(lm_console_feed_char(NULL, 'x') == 0, "feed NULL");
    T_CHECK(lm_console_line(NULL) != NULL, "line(NULL) liefert leeren String");
    T_CHECK(lm_console_overflowed(NULL) == 0, "overflowed(NULL)");

    T_END("test_lm_console");
}
