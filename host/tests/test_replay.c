/*
 * test_replay.c — Host-Replay: Dateiformat + Impact-Scan (ADR-57).
 *
 * Die Kette, die hier steht, ist exakt der Bring-up-Workflow: Aufzeichnung
 * (hier aus mock_signal statt vom Gerät) → Textdatei → replay_load →
 * replay_scan → JSON-fähiges Ergebnis. Wenn dieser Test grün ist, ist der
 * Weg "echter Schlag → Host-Tuning" durchgängig.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "replay_core.h"
#include "mock_signal.h"
#include "shot_tuning.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N_TOTAL  8192
#define IMPACT   4000

int main(void)
{
    T_BEGIN;

    /* --- Aufzeichnung erzeugen (wie `rec` sie liefern würde) ------------ */
    mock_cfg_t mc;
    mock_defaults(&mc, (float)LM_ADC_SAMPLE_RATE_HZ);
    mock_state_t st;
    T_CHECK(mock_init(&st, &mc) == 0, "mock init");

    static uint16_t codes[N_TOTAL];
    T_CHECK(mock_fill(&st, &mc, IMPACT, codes, N_TOTAL) == 0, "mock fill");

    /* --- Als Textdatei im rec_extract-Format ablegen -------------------- */
    char path[512];
    const char *tmp = getenv("TMPDIR");
    snprintf(path, sizeof(path), "%s/lm_replay_test_%d.txt",
             tmp ? tmp : "/tmp", (int)N_TOTAL);
    {
        FILE *f = fopen(path, "w");
        T_CHECK(f != NULL, "Testdatei angelegt");
        if (!f) T_END("test_replay");
        fprintf(f, "# rec n=%d fs=%d   <- Kommentare muessen ueberlebt werden\n",
                N_TOTAL, LM_ADC_SAMPLE_RATE_HZ);
        for (int i = 0; i < N_TOTAL; ++i)
            fprintf(f, "%u%c", (unsigned)codes[i], (i % 16 == 15) ? '\n' : ' ');
        fprintf(f, "\n# rec_end\n");
        fclose(f);
    }

    /* --- Laden ----------------------------------------------------------- */
    uint16_t *loaded = NULL;
    size_t n = 0;
    T_CHECK(replay_load(path, &loaded, &n) == 0, "Datei geladen");
    T_CHECK(n == N_TOTAL, "alle Samples gelesen (Kommentare ignoriert)");
    int same = 1;
    for (size_t i = 0; i < n && same; ++i)
        if (loaded[i] != codes[i]) same = 0;
    T_CHECK(same, "Samples bitgenau wie geschrieben");

    /* --- Bekannter Impact: exakt wie die Firmware ------------------------ */
    shot_config_t cfg;
    shot_config_defaults(&cfg);
    {
        shot_result_t r;
        T_CHECK(replay_analyze_at(loaded, n, IMPACT, &cfg, &r) == 0,
                "Analyse am wahren Impact laeuft");
        T_CHECK(r.valid, "Schuss erkannt");
        T_NEAR(r.ball_speed_ms, mc.ball_v, 0.5, "Ball ~60 m/s");
        T_NEAR(r.club_speed_ms, mc.club_v_end, 1.5, "Schlaeger ~42 m/s");
    }

    /* --- Scan: findet den Impact OHNE ihn zu kennen ---------------------- */
    {
        replay_scan_t sc;
        T_CHECK(replay_scan(loaded, n, &cfg, 1.0f, &sc) == 0, "Scan laeuft");
        T_CHECK(sc.n_tried > 10, "Scan hat wirklich Kandidaten geprueft");
        T_CHECK(sc.n_valid > 0, "Scan findet den Schuss");
        T_CHECK(sc.best.valid, "bestes Ergebnis ist gueltig");
        T_NEAR(sc.best.ball_speed_ms, mc.ball_v, 1.0, "Scan: Ball ~60 m/s");
        /* Der gefundene Impact muss nah an der Wahrheit liegen. Toleranz
         * 3 ms: das Raster ist 1 ms, und die Fenster verzeihen Verschiebung
         * in dieser Groessenordnung (deshalb funktioniert der Scan ja). */
        const double err_ms = fabs((double)sc.best_impact - (double)IMPACT)
                              / LM_ADC_SAMPLE_RATE_HZ * 1000.0;
        printf("  Scan: Impact %zu (wahr %d), Fehler %.1f ms, "
               "%d/%d Kandidaten gueltig\n",
               sc.best_impact, IMPACT, err_ms, sc.n_valid, sc.n_tried);
        T_CHECK(err_ms <= 3.0, "gefundener Impact trifft die Wahrheit");
    }

    /* --- Rauschen ohne Schuss: Scan bleibt leer, ohne Absturz ------------ */
    {
        mock_cfg_t quiet = mc;
        quiet.club_amp = 0.0f; quiet.ball_amp = 0.0f; quiet.impact_amp = 0.0f;
        mock_state_t qs; mock_init(&qs, &quiet);
        static uint16_t qcodes[N_TOTAL];
        mock_fill(&qs, &quiet, (size_t)-1, qcodes, N_TOTAL);
        replay_scan_t sc;
        T_CHECK(replay_scan(qcodes, N_TOTAL, &cfg, 1.0f, &sc) == 0,
                "Scan auf Rauschen laeuft");
        T_CHECK(sc.n_valid == 0, "Rauschen ergibt keinen gueltigen Schuss");
        T_CHECK(sc.rej_count[SHOT_REJ_NO_BALL_PEAK] > 0,
                "Verwerfungen sind aufgeschluesselt");
    }

    /* --- Fehlerpfade ------------------------------------------------------ */
    {
        uint16_t *p = NULL; size_t m = 0;
        T_CHECK(replay_load("/nonexistent/x.txt", &p, &m) < 0, "fehlende Datei");
        shot_result_t r;
        T_CHECK(replay_analyze_at(loaded, n, 10, &cfg, &r) < 0,
                "Impact zu nah am Anfang -> Fehler");
        T_CHECK(replay_analyze_at(loaded, n, n - 10, &cfg, &r) < 0,
                "Impact zu nah am Ende -> Fehler");
        replay_scan_t sc;
        T_CHECK(replay_scan(loaded, 100, &cfg, 1.0f, &sc) < 0,
                "Aufzeichnung kuerzer als das Fenster -> Fehler");
    }

    free(loaded);
    remove(path);
    T_END("test_replay");
}
