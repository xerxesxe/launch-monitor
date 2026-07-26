/*
 * test_shot_json.c — JSON-Ausgabeformat.
 *
 * Das Format ist die Schnittstelle zu Home Assistant und zur iPhone-App.
 * Geprüft wird: gültige Struktur, alle Pflichtfelder, korrekte Werte,
 * Trunkierungsschutz und dass Verwerfungen als eigenes Event erscheinen.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "shot_json.h"
#include "test_util.h"

#include <stdio.h>
#include <string.h>

static char buf[SHOT_JSON_MAX];

/* Grobe Struktur-Plausibilität: geschweifte Klammern balanciert, keine
 * doppelten Kommas, Anfang/Ende korrekt. */
static int json_shape_ok(const char *s)
{
    if (!s || s[0] != '{') return 0;
    size_t n = strlen(s);
    if (n < 2 || s[n - 1] != '}') return 0;
    int depth = 0, instr = 0;
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        if (instr) { if (c == '"' && s[i - 1] != '\\') instr = 0; continue; }
        if (c == '"') { instr = 1; continue; }
        if (c == '{') ++depth;
        if (c == '}') { --depth; if (depth < 0) return 0; }
        if (c == ',' && i + 1 < n && (s[i + 1] == ',' || s[i + 1] == '}')) return 0;
    }
    if (instr) return 0;
    return depth == 0;
}

static int has(const char *s, const char *needle) { return strstr(s, needle) != NULL; }

int main(void)
{
    T_BEGIN;

    shot_json_ctx_t ctx = { 1234567u, 50, 0, "0.4.0" };

    shot_result_t r;
    memset(&r, 0, sizeof(r));
    r.valid = 1; r.has_club = 1; r.reject = SHOT_OK;
    r.club_speed_ms = 41.23f; r.ball_speed_ms = 58.71f;
    r.smash = 1.4239f; r.smash_uncertain = 0;
    r.conf_club = 0.873f; r.conf_ball = 0.932f;
    r.club_frames = 5; r.ball_frames = 3;
    r.club_snr_db = 47.5f; r.ball_snr_db = 43.2f;
    r.club_slope_ms_per_ms = 0.085f; r.ball_slope_ms_per_ms = -0.017f;
    r.club_fit_quality = 0.97f; r.ball_fit_quality = 0.99f;

    /* --- Shot-Event, ohne Diagnose ------------------------------------- */
    {
        int n = shot_json_shot(buf, sizeof(buf), &r, &ctx);
        T_CHECK(n > 0, "shot serialisiert");
        T_CHECK((size_t)n == strlen(buf), "Rueckgabe == Laenge");
        T_CHECK(json_shape_ok(buf), "gueltige JSON-Struktur");
        T_CHECK(!has(buf, "\n"), "kein Zeilenumbruch im Nutzdatenteil");
        T_CHECK(has(buf, "\"event\":\"shot\""), "event=shot");
        T_CHECK(has(buf, "\"ts\":1234567"), "Zeitstempel");
        T_CHECK(has(buf, "\"club_speed_ms\":41.23"), "club_speed");
        T_CHECK(has(buf, "\"ball_speed_ms\":58.71"), "ball_speed");
        T_CHECK(has(buf, "\"smash\":1.42"), "smash");
        T_CHECK(has(buf, "\"confidence\""), "confidence-Objekt");
        T_CHECK(has(buf, "\"club\":0.87"), "confidence.club");
        T_CHECK(has(buf, "\"ball\":0.93"), "confidence.ball");
        T_CHECK(has(buf, "\"smash_uncertain\":false"), "Unsicherheits-Flag (ADR-36)");
        T_CHECK(has(buf, "\"method\":\"measured\""), "method-Feld (Spec 4.8)");
        T_CHECK(has(buf, "\"gain_db\":50"), "gain_db");
        T_CHECK(!has(buf, "\"diag\""), "ohne Debug-Modus keine Diagnose");
        printf("  shot: %s\n", buf);
    }

    /* --- Unsicherheits-Flag muss durchschlagen ------------------------- */
    {
        shot_result_t u = r; u.smash = 2.5f; u.smash_uncertain = 1;
        T_CHECK(shot_json_shot(buf, sizeof(buf), &u, &ctx) > 0, "unsicher serialisiert");
        T_CHECK(has(buf, "\"smash_uncertain\":true"), "Flag ist true");
    }

    /* --- Diagnose im Debug-Modus -------------------------------------- */
    {
        shot_json_ctx_t dbg = ctx; dbg.include_diag = 1;
        int n = shot_json_shot(buf, sizeof(buf), &r, &dbg);
        T_CHECK(n > 0, "shot mit Diagnose");
        T_CHECK(json_shape_ok(buf), "Struktur mit Diagnose gueltig");
        T_CHECK(has(buf, "\"diag\""), "diag-Objekt vorhanden");
        T_CHECK(has(buf, "\"club_frames\":5"), "club_frames");
        T_CHECK(has(buf, "\"ball_frames\":3"), "ball_frames");
        T_CHECK(has(buf, "\"club_snr_db\":47.5"), "club_snr");
        T_CHECK(has(buf, "\"ball_slope\":-0.017"), "ball_slope negativ");
        T_CHECK(has(buf, "\"fw\":\"0.4.0\""), "Firmware-Version");
        printf("  diag: %s\n", buf);
    }

    /* --- Ohne Schlägermessung: kein Smash, aber gueltiger Ball --------- */
    {
        shot_result_t b = r; b.has_club = 0; b.club_speed_ms = 0.0f;
        b.smash = 0.0f; b.conf_club = 0.0f;
        T_CHECK(shot_json_shot(buf, sizeof(buf), &b, &ctx) > 0, "ball-only");
        T_CHECK(json_shape_ok(buf), "ball-only Struktur");
        T_CHECK(has(buf, "\"ball_speed_ms\":58.71"), "Ball wird gemeldet");
        T_CHECK(has(buf, "\"club_speed_ms\":null"), "club ist null, nicht 0");
        T_CHECK(has(buf, "\"smash\":null"), "smash ist null, nicht 0");
        printf("  ball-only: %s\n", buf);
    }

    /* --- Reject-Event -------------------------------------------------- */
    {
        shot_result_t j;
        memset(&j, 0, sizeof(j));
        j.valid = 0; j.has_club = 1; j.reject = SHOT_REJ_NO_BALL_PEAK;
        j.club_speed_ms = 40.0f; j.club_frames = 5; j.club_snr_db = 44.0f;
        int n = shot_json_reject(buf, sizeof(buf), &j, &ctx);
        T_CHECK(n > 0, "reject serialisiert");
        T_CHECK(json_shape_ok(buf), "reject-Struktur gueltig");
        T_CHECK(has(buf, "\"event\":\"reject\""), "event=reject");
        T_CHECK(has(buf, "\"reason\":\"no_ball_peak\""), "Grund im Klartext");
        T_CHECK(!has(buf, "\"ball_speed_ms\":"), "keine Ballgeschwindigkeit gemeldet");
        printf("  reject: %s\n", buf);

        j.reject = SHOT_REJ_HARMONIC;
        shot_json_reject(buf, sizeof(buf), &j, &ctx);
        T_CHECK(has(buf, "\"reason\":\"harmonic\""), "harmonic-Grund");
        j.reject = SHOT_REJ_PHANTOM_SAME_BIN;
        shot_json_reject(buf, sizeof(buf), &j, &ctx);
        T_CHECK(has(buf, "\"reason\":\"phantom_same_bin\""), "phantom-Grund");
    }

    /* --- Status -------------------------------------------------------- */
    {
        T_CHECK(shot_json_status(buf, sizeof(buf), 1, &ctx) > 0, "status online");
        T_CHECK(json_shape_ok(buf), "status-Struktur");
        T_CHECK(has(buf, "\"state\":\"online\""), "online");
        T_CHECK(has(buf, "\"fw\":\"0.4.0\""), "Version im Status");
        T_CHECK(shot_json_status(buf, sizeof(buf), 0, &ctx) > 0, "status offline");
        T_CHECK(has(buf, "\"state\":\"offline\""), "offline");
        printf("  status: %s\n", buf);
    }

    /* --- Statistik ----------------------------------------------------- */
    {
        lm_stats_t s;
        lm_stats_reset(&s);
        T_CHECK(s.triggers == 0 && s.shots_valid == 0, "reset nullt");

        shot_result_t ok = r;
        lm_stats_count(&s, &ok);
        T_CHECK(s.shots_valid == 1, "gueltiger Schuss gezaehlt");
        T_CHECK(s.rejects_total == 0, "keine Verwerfung gezaehlt");

        shot_result_t nb; memset(&nb, 0, sizeof(nb));
        nb.reject = SHOT_REJ_NO_BALL_PEAK;
        lm_stats_count(&s, &nb);
        nb.reject = SHOT_REJ_HARMONIC;      lm_stats_count(&s, &nb);
        nb.reject = SHOT_REJ_PHANTOM_SAME_BIN; lm_stats_count(&s, &nb);
        nb.reject = SHOT_REJ_BALL_INCONSISTENT; lm_stats_count(&s, &nb);
        nb.reject = SHOT_REJ_SPECTROGRAM;   lm_stats_count(&s, &nb);
        T_CHECK(s.rejects_total == 5, "alle Verwerfungen gezaehlt");
        T_CHECK(s.rej_no_ball == 1, "no_ball einzeln");
        T_CHECK(s.rej_harmonic == 1, "harmonic einzeln");
        T_CHECK(s.rej_phantom == 1, "phantom einzeln");
        T_CHECK(s.rej_inconsistent == 1, "inconsistent einzeln");
        T_CHECK(s.rej_other == 1, "sonstige einzeln");

        s.triggers = 12; s.snapshot_missed = 2; s.queue_dropped = 1;
        s.analyze_last_us = 2300; s.analyze_max_us = 3100;
        int n = shot_json_stats(buf, sizeof(buf), &s, 123456, &ctx);
        T_CHECK(n > 0, "stats serialisiert");
        T_CHECK(json_shape_ok(buf), "stats-Struktur");
        T_CHECK(has(buf, "\"event\":\"stats\""), "event=stats");
        T_CHECK(has(buf, "\"triggers\":12"), "triggers");
        T_CHECK(has(buf, "\"valid\":1"), "valid-Zaehler");
        T_CHECK(has(buf, "\"snapshot_missed\":2"), "verpasste Snapshots");
        T_CHECK(has(buf, "\"queue_dropped\":1"), "verworfene Ausgaben");
        T_CHECK(has(buf, "\"samples\":123456"), "ring-Samples (Totmann, ADR-59)");
        T_CHECK(has(buf, "\"analyze_last_us\":2300"), "letzte Auswertungsdauer");
        T_CHECK(has(buf, "\"analyze_max_us\":3100"), "maximale Auswertungsdauer");
        printf("  stats: %s\n", buf);
    }

    /* --- Trunkierungsschutz (ADR-37) ---------------------------------- */
    {
        char tiny[16];
        T_CHECK(shot_json_shot(tiny, sizeof(tiny), &r, &ctx) < 0,
                "zu kleiner Puffer -> -1");
        T_CHECK(shot_json_reject(tiny, sizeof(tiny), &r, &ctx) < 0, "reject -1");
        T_CHECK(shot_json_status(tiny, sizeof(tiny), 1, &ctx) < 0, "status -1");
        lm_stats_t s; lm_stats_reset(&s);
        T_CHECK(shot_json_stats(tiny, sizeof(tiny), &s, 0, &ctx) < 0, "stats -1");
        /* Kein halbes JSON zurueckgelassen: entweder leer oder gueltig. */
        T_CHECK(tiny[0] == '\0' || json_shape_ok(tiny),
                "kein abgeschnittenes JSON im Puffer");

        /* Genau passender Puffer muss funktionieren. */
        int need = shot_json_shot(buf, sizeof(buf), &r, &ctx);
        T_CHECK(need > 0, "Bedarf ermittelt");
        char *exact = buf;                   /* nur Laengencheck */
        T_CHECK((int)strlen(exact) == need, "Laenge konsistent");
    }

    /* --- Argumentfehler ------------------------------------------------ */
    {
        T_CHECK(shot_json_shot(NULL, 100, &r, &ctx) < 0, "buf NULL");
        T_CHECK(shot_json_shot(buf, sizeof(buf), NULL, &ctx) < 0, "result NULL");
        T_CHECK(shot_json_shot(buf, sizeof(buf), &r, NULL) < 0, "ctx NULL");
        T_CHECK(shot_json_shot(buf, 0, &r, &ctx) < 0, "n=0");
        lm_stats_reset(NULL);                /* darf nicht crashen */
        lm_stats_count(NULL, &r);
        lm_stats_t s; lm_stats_reset(&s);
        lm_stats_count(&s, NULL);
        T_CHECK(s.shots_valid == 0, "NULL-Ergebnis zaehlt nicht");
    }

    T_END("test_shot_json");
}
