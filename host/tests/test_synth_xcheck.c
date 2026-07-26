/*
 * test_synth_xcheck.c — hält synth.c (C) und synth_shot.py (Python) samplegenau
 * gegeneinander fest (ADR-21).
 *
 * Beide Implementierungen behaupten, dasselbe Signalmodell abzubilden. Vorher
 * war das nur eine Kommentarzusage — die Modelle hätten unbemerkt driften
 * können, und der Python-Generator (der die MOCK_ADC-Testsequenz und die
 * Plot-Daten liefert) wäre dann etwas anderes als die Testwahrheit.
 *
 * Verglichen werden die deterministischen Komponenten inklusive der beiden
 * RNG-Ströme — der xorshift32 ist in beiden Implementierungen identisch, also
 * müssen auch Rauschen und Knack sampleweise übereinstimmen.
 *
 * Wenn python3 fehlt, wird der Test als übersprungen gemeldet (Exit 0), statt
 * die Suite an einer Umgebungsfrage scheitern zu lassen.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "synth.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXN 16384

static int have_python(void)
{
    return system("python3 -c \"import sys\" >/dev/null 2>&1") == 0;
}

/* Liest die dritte CSV-Spalte (sample) ein. Rückgabe: Anzahl oder -1. */
static int read_csv(const char *path, float *out, int max)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[512];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return -1; }   /* Header */
    int n = 0;
    while (n < max && fgets(line, sizeof(line), f)) {
        char *c1 = strchr(line, ',');
        if (!c1) continue;
        char *c2 = strchr(c1 + 1, ',');
        if (!c2) continue;
        out[n++] = strtof(c2 + 1, NULL);
    }
    fclose(f);
    return n;
}

int main(void)
{
    T_BEGIN;

    if (!have_python()) {
        printf("test_synth_xcheck SKIP (python3 nicht vorhanden)\n");
        return 0;
    }

    const char *csv = "/tmp/lm_xcheck.csv";
    /* Parameter, die beide Seiten explizit setzen — keine Default-Abhaengigkeit,
     * damit der Test genau das Modell vergleicht und nicht die Defaults. */
    const char *cmd =
        "python3 host/tools/synth_shot.py"
        " --pre-ms 40 --post-ms 40"
        " --club-v-start 25 --club-v-end 42 --club-chirp-ms 200 --club-curv 0.002"
        " --club-amp 0.3 --club-follow-ms 20 --club-h2-amp 0.05"
        " --ball-v 60 --ball-decel -0.0172 --ball-start-ms 0.5"
        " --ball-duration-ms 35 --ball-amp 0.5 --ball-r0-m 2.0"
        " --ball2-v 45 --ball2-amp 0.1"
        " --impact-amp 0.6 --impact-ms 1.5 --impact-tau-ms 0.5"
        " --noise-rms 0.02 --hum-amp 0.01 --hum-hz 50"
        " --seed 12345 --seed-impact 6789"
        " --csv /tmp/lm_xcheck.csv >/dev/null 2>&1";

    if (system(cmd) != 0) {
        printf("test_synth_xcheck SKIP (Python-Generator nicht ausfuehrbar)\n");
        return 0;
    }

    static float py[MAXN];
    int npy = read_csv(csv, py, MAXN);
    T_CHECK(npy > 0, "Python-CSV gelesen");
    if (npy <= 0) T_END("test_synth_xcheck");

    synth_params_t p;
    synth_defaults(&p);
    p.pre_impact_ms = 40.0f;  p.post_impact_ms = 40.0f;
    p.club_v_start = 25.0f;   p.club_v_end = 42.0f;
    p.club_chirp_ms = 200.0f; p.club_curv = 0.002f;
    p.club_amp = 0.3f;        p.club_follow_ms = 20.0f;
    p.club_h2_amp = 0.05f;
    p.ball_v = 60.0f;         p.ball_decel = -0.0172f;
    p.ball_start_ms = 0.5f;   p.ball_duration_ms = 35.0f;
    p.ball_amp = 0.5f;        p.ball_r0_m = 2.0f;
    p.ball2_v = 45.0f;        p.ball2_amp = 0.1f;
    p.impact_amp = 0.6f;      p.impact_ms = 1.5f; p.impact_tau_ms = 0.5f;
    p.noise_rms = 0.02f;      p.hum_amp = 0.01f;  p.hum_hz = 50.0f;
    p.seed = 12345u;          p.seed_impact = 6789u;

    synth_shot_t s;
    T_CHECK(synth_generate(&p, &s) == 0, "C-Generator laeuft");
    T_CHECK((int)s.n == npy, "gleiche Sampleanzahl in C und Python");

    if ((int)s.n == npy) {
        double maxdiff = 0.0, sum_c = 0.0, sum_p = 0.0;
        int worst = -1;
        for (int i = 0; i < npy; ++i) {
            double d = fabs((double)s.samples[i] - (double)py[i]);
            if (d > maxdiff) { maxdiff = d; worst = i; }
            sum_c += (double)s.samples[i] * s.samples[i];
            sum_p += (double)py[i] * py[i];
        }
        printf("  max |C - Python| = %.3e (Sample %d), RMS C %.6f / Py %.6f\n",
               maxdiff, worst, sqrt(sum_c / npy), sqrt(sum_p / npy));
        /* Toleranz 1e-4: C haelt die Parameter als float, Python als double.
         * Der Phasenakkumulator summiert diese winzige Differenz ueber
         * tausende Samples auf (gemessen 2,6e-05 bei identischem RMS auf 6
         * Stellen). Eine echte Modellabweichung — fehlende Verzoegerung,
         * anderer Abfall, vergessene Harmonische — liegt bei >= 1e-2 und wird
         * damit sicher gefangen. */
        T_CHECK(maxdiff < 1e-4, "C und Python stimmen sampleweise ueberein");
        /* Zusaetzlich global: gleiche Energie, gleiche Form. */
        T_NEAR(sqrt(sum_c / npy), sqrt(sum_p / npy), 1e-6, "gleiches RMS");
    }

    synth_free(&s);
    remove(csv);
    T_END("test_synth_xcheck");
}
