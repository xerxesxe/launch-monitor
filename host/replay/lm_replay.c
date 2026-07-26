/*
 * lm_replay.c — CLI: Aufzeichnung → shot_analyze → JSON (ADR-57).
 *
 * Typischer Ablauf:
 *   1. Am Gerät:  `rec` auf der Konsole, Terminal-Log speichern
 *   2. Am Host:   python3 host/tools/rec_extract.py log.txt > schuss.txt
 *   3.            ./lm_replay schuss.txt            (Scan: findet den Impact)
 *      oder       ./lm_replay --impact 4200 schuss.txt
 *
 * Ausgabe ist dieselbe JSON-Zeile, die auch die Firmware sendet — plus
 * Scan-Zusammenfassung als #-Kommentare. Exit: 0 gültige Messung, 2 keine,
 * 1 Fehler.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "replay_core.h"
#include "shot_json.h"
#include "shot_tuning.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(void)
{
    fprintf(stderr,
        "lm_replay [--impact <sample>] [--step <ms>] [--no-diag] <datei>\n"
        "  <datei>    ADC-Codes dezimal, Whitespace-getrennt, # = Kommentar\n"
        "  --impact   Impact-Sample statt Scan (Standard: Scan in --step-Raster)\n"
        "  --step     Scan-Raster in ms (Standard 1.0)\n");
}

int main(int argc, char **argv)
{
    const char *path = NULL;
    long impact_arg = -1;
    float step_ms = 1.0f;
    int diag = 1;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--impact") == 0 && i + 1 < argc) {
            impact_arg = strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--step") == 0 && i + 1 < argc) {
            step_ms = strtof(argv[++i], NULL);
        } else if (strcmp(argv[i], "--no-diag") == 0) {
            diag = 0;
        } else if (argv[i][0] == '-') {
            usage(); return 1;
        } else {
            path = argv[i];
        }
    }
    if (!path) { usage(); return 1; }

    uint16_t *codes = NULL;
    size_t n = 0;
    if (replay_load(path, &codes, &n) != 0) {
        fprintf(stderr, "lm_replay: kann '%s' nicht lesen (Format: dezimale "
                        "ADC-Codes, # = Kommentar)\n", path);
        return 1;
    }
    printf("# %zu Samples (%.1f ms bei %d Hz)\n",
           n, 1000.0 * (double)n / LM_ADC_SAMPLE_RATE_HZ,
           LM_ADC_SAMPLE_RATE_HZ);

    shot_config_t cfg;
    shot_config_defaults(&cfg);

    shot_result_t best;
    size_t best_impact;
    if (impact_arg >= 0) {
        if (replay_analyze_at(codes, n, (size_t)impact_arg, &cfg, &best) != 0) {
            fprintf(stderr, "lm_replay: Impact %ld passt nicht in die "
                            "Aufzeichnung (brauche %d Samples davor, %d "
                            "danach)\n", impact_arg,
                    LM_WINDOW_PRE_SAMPLES, LM_WINDOW_POST_SAMPLES);
            free(codes);
            return 1;
        }
        best_impact = (size_t)impact_arg;
    } else {
        replay_scan_t sc;
        if (replay_scan(codes, n, &cfg, step_ms, &sc) != 0) {
            fprintf(stderr, "lm_replay: Aufzeichnung zu kurz für das "
                            "Analysefenster (%d Samples)\n",
                    LM_WINDOW_SAMPLES);
            free(codes);
            return 1;
        }
        printf("# Scan: %d Kandidaten, %d gueltig | rejects: no_ball=%d "
               "inconsistent=%d harmonic=%d phantom=%d\n",
               sc.n_tried, sc.n_valid,
               sc.rej_count[SHOT_REJ_NO_BALL_PEAK],
               sc.rej_count[SHOT_REJ_BALL_INCONSISTENT],
               sc.rej_count[SHOT_REJ_HARMONIC],
               sc.rej_count[SHOT_REJ_PHANTOM_SAME_BIN]);
        best = sc.best;
        best_impact = sc.best_impact;
    }

    printf("# Impact bei Sample %zu (%.1f ms)\n", best_impact,
           1000.0 * (double)best_impact / LM_ADC_SAMPLE_RATE_HZ);

    char json[SHOT_JSON_MAX];
    /* gain_db = -1: die Aufzeichnung traegt die Verstaerkung nicht — ehrlicher
     * als eine geratene Zahl im selben Feld, das die Firmware echt befuellt. */
    shot_json_ctx_t ctx = { 0, -1, diag, "lm_replay" };
    const int w = best.valid
        ? shot_json_shot(json, sizeof(json), &best, &ctx)
        : shot_json_reject(json, sizeof(json), &best, &ctx);
    if (w > 0) puts(json);

    free(codes);
    return best.valid ? 0 : 2;
}
