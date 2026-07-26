/*
 * test_smoke.c — End-to-End-Rauchtest über die öffentliche API.
 *
 * Vorher spiegelte diese Datei nur die Konstanten aus shot_config_defaults()
 * (tautologisch) — das übernimmt jetzt test_config_bridge.c. Hier läuft
 * stattdessen ein vollständiger Schuss durch die echte Kette und es wird
 * geprüft, dass das Ergebnis in sich konsistent ist: genau die Invarianten,
 * auf die sich die Serial-/MQTT-Ausgabe in Schritt 4/6 verlassen wird.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "shot_analyzer.h"
#include "shot_tuning.h"
#include "synth.h"
#include "test_util.h"

#include <math.h>
#include <string.h>

SG_SCRATCH_DEFINE(sgs, LM_FFT_SIZE, LM_SG_MAX_FRAMES);
SHOT_SCRATCH_DEFINE(shs, &sgs, LM_FFT_SIZE, LM_SG_MAX_FRAMES);

int main(void)
{
    T_BEGIN;

    T_CHECK(sg_init(&sgs) == 0, "sg_init");

    shot_config_t cfg;
    shot_config_defaults(&cfg);

    synth_params_t p;
    synth_defaults(&p);
    p.ball_v = 60.0f;
    p.ball_decel = synth_ball_decel(60.0f);

    synth_shot_t s;
    T_CHECK(synth_generate(&p, &s) == 0, "Testschuss erzeugt");

    shot_result_t r;
    memset(&r, 0xAA, sizeof(r));            /* Muell vorbelegen */
    T_CHECK(shot_analyze(s.samples, s.n, s.impact_index, &cfg, &shs, &r) == 0,
            "shot_analyze laeuft");

    /* --- Invarianten des Ergebnis-Structs ------------------------------- */
    T_CHECK(r.valid == 1, "Schuss ist gueltig");
    T_CHECK(r.reject == SHOT_OK, "kein Verwerfungsgrund");
    T_CHECK(r.has_club == 1, "Schlaeger gemessen");

    T_CHECK(r.ball_speed_ms > 0.0f, "Ballgeschwindigkeit positiv");
    T_CHECK(r.club_speed_ms > 0.0f, "Schlaegergeschwindigkeit positiv");
    T_CHECK(!isnan(r.ball_speed_ms) && !isnan(r.club_speed_ms), "keine NaN");
    T_CHECK(!isinf(r.ball_speed_ms) && !isinf(r.club_speed_ms), "keine Inf");

    /* Smash muss zu den beiden Geschwindigkeiten passen — sonst wuerde die
     * JSON-Ausgabe drei Zahlen melden, die sich widersprechen. */
    T_NEAR(r.smash, r.ball_speed_ms / r.club_speed_ms, 1e-4,
           "smash == ball/club (konsistent)");
    T_CHECK(r.smash_uncertain == 0, "Smash im Plausibilitaetsband");

    T_CHECK(r.conf_ball >= 0.0f && r.conf_ball <= 1.0f, "conf_ball in [0,1]");
    T_CHECK(r.conf_club >= 0.0f && r.conf_club <= 1.0f, "conf_club in [0,1]");

    /* Diagnosefelder muessen befuellt sein (Debug-Ausgabe, Tuning). */
    T_CHECK(r.ball_frames > 0, "ball_frames gesetzt");
    T_CHECK(r.club_frames > 0, "club_frames gesetzt");
    T_CHECK(r.ball_snr_db > 0.0f, "ball_snr_db gesetzt");
    T_CHECK(r.club_snr_db > 0.0f, "club_snr_db gesetzt");
    T_CHECK(r.ball_fit_quality >= 0.0f && r.ball_fit_quality <= 1.0f,
            "ball_fit_quality in [0,1]");
    T_CHECK(r.club_fit_quality >= 0.0f && r.club_fit_quality <= 1.0f,
            "club_fit_quality in [0,1]");

    /* Plausibilitaet gegen die konfigurierten Baender. */
    T_CHECK(r.ball_speed_ms >= cfg.ball_v_min && r.ball_speed_ms <= cfg.ball_v_max,
            "Ball im Plausibilitaetsband");
    T_CHECK(r.club_speed_ms >= cfg.club_v_min && r.club_speed_ms <= cfg.club_v_max,
            "Schlaeger im Plausibilitaetsband");

    /* Verwerfungsgrund hat immer Klartext (fuer die Serial-Diagnose). */
    T_CHECK(strlen(shot_reject_str(r.reject)) > 0, "reject_str nutzbar");

    /* --- Wiederholbarkeit: zweimal derselbe Eingang, dasselbe Ergebnis --- */
    shot_result_t r2;
    T_CHECK(shot_analyze(s.samples, s.n, s.impact_index, &cfg, &shs, &r2) == 0,
            "zweiter Lauf");
    T_NEAR(r2.ball_speed_ms, r.ball_speed_ms, 1e-6, "Ball reproduzierbar");
    T_NEAR(r2.club_speed_ms, r.club_speed_ms, 1e-6, "Schlaeger reproduzierbar");
    T_CHECK(r2.valid == r.valid, "Gueltigkeit reproduzierbar");

    synth_free(&s);
    T_END("test_smoke");
}
