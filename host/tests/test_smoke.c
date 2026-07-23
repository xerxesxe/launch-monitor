/*
 * test_smoke.c — Minimaler Smoke-Test.
 *
 * Prüft nur, dass shotdsp linkt und die trivialen Bausteine stimmen
 * (Config-Defaults, Cosinus-Identität in Phase 1). Die algorithmischen
 * Tests (Geschwindigkeit ±0,3 m/s, Confidence-Abstufung) folgen in Schritt 2.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "shot_analyzer.h"

#include <math.h>
#include <stdio.h>

static int failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s\n", (msg)); ++failures; } \
} while (0)

int main(void)
{
    shot_config_t cfg;
    shot_config_defaults(&cfg);

    CHECK(cfg.fft_size == 1024, "fft_size default");
    CHECK(cfg.fft_hop == 512, "fft_hop default");
    CHECK(cfg.sample_rate_hz == 40000.0f, "sample_rate default");
    CHECK(cfg.club_win_start_ms == -60 && cfg.club_win_end_ms == -5,
          "club window default");
    CHECK(cfg.ball_min_hz == 2500.0f, "ball_min_hz default");
    CHECK(cfg.smash_min == 1.0f && cfg.smash_max == 1.6f, "smash band default");

    /* Phase 1: Cosinus-Korrektur mit 0° ist Identität. */
    CHECK(fabsf(shot_cosine_correct(58.7f, 0.0f) - 58.7f) < 1e-4f,
          "cosine identity at 0 deg");

    if (failures == 0) {
        printf("smoke OK\n");
        return 0;
    }
    printf("%d check(s) failed\n", failures);
    return 1;
}
