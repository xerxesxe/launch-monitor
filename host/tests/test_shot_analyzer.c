/*
 * test_shot_analyzer.c — TDD-Kern für shot_analyze (Übergabe Abschnitt 4/7).
 *
 * Bleibt RED bis Schritt 3 (shot_analyzer.c ist Stub). Diese Tests sind die
 * verbindliche Verhaltens-Spezifikation:
 *  - Präzision Schläger-/Ballgeschwindigkeit ±0,3 m/s (konstante Ground-Truth)
 *  - realistischer Chirp: Schläger im plausiblen Band, Ball präzise
 *  - Smash-Faktor + Plausibilität
 *  - Confidence-Abstufung bei sinkendem SNR
 *  - Edge-Cases: kein Ball -> verworfen; Clipping -> misst trotzdem;
 *    Doppel-Peak -> echter (stärkster) Ball gewinnt
 *
 * Präzisionstests nutzen KONSTANTE Frequenzen als Ground Truth; der Chirp
 * 25->42 dient nur dem lockereren Realismus-Test.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "shot_analyzer.h"
#include "synth.h"
#include "test_util.h"

/* Synthese + Analyse in einem Schritt. */
static int run(const synth_params_t *p, const shot_config_t *cfg, shot_result_t *out)
{
    synth_shot_t s;
    if (synth_generate(p, &s) != 0) return -1;
    int rc = shot_analyze(s.samples, s.n, s.impact_index, cfg, out);
    synth_free(&s);
    return rc;
}

int main(void)
{
    T_BEGIN;
    shot_config_t cfg; shot_config_defaults(&cfg);

    /* --- 1. Präzision: konstanter Schläger 42 m/s, Ball 60 m/s --- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 42.0f; p.club_v_end = 42.0f;
        p.ball_v = 60.0f;
        shot_result_t r;
        T_CHECK(run(&p, &cfg, &r) == 0, "analyze rc == 0");
        T_CHECK(r.valid == 1, "gültiger Schuss");
        T_NEAR(r.club_speed_ms, 42.0, 0.3, "club_speed 42 +/-0.3");
        T_NEAR(r.ball_speed_ms, 60.0, 0.3, "ball_speed 60 +/-0.3");
        T_NEAR(r.smash, 60.0 / 42.0, 0.02, "smash ~ 1.43");
        T_CHECK(r.smash_uncertain == 0, "smash im Plausibilitaetsband");
        T_CHECK(r.conf_club > 0.7f, "club confidence > 0.7");
        T_CHECK(r.conf_ball > 0.7f, "ball confidence > 0.7");
    }

    /* --- 2. Realistischer Chirp 25->42, Ball 60 --- */
    {
        synth_params_t p; synth_defaults(&p); /* Chirp 25->42 default */
        p.ball_v = 60.0f;
        shot_result_t r;
        T_CHECK(run(&p, &cfg, &r) == 0, "chirp analyze rc == 0");
        T_CHECK(r.valid == 1, "chirp gültiger Schuss");
        T_CHECK(r.club_speed_ms >= 25.0f && r.club_speed_ms <= 44.0f,
                "club_speed im Chirp-Band [25,44]");
        T_NEAR(r.ball_speed_ms, 60.0, 0.5, "chirp ball_speed 60 +/-0.5");
    }

    /* --- 3. Kein Ball-Peak -> Event verworfen --- */
    {
        synth_params_t p; synth_defaults(&p);
        p.ball_amp = 0.0f; p.ball2_amp = 0.0f;   /* nur Schläger + Knack */
        shot_result_t r;
        run(&p, &cfg, &r);
        T_CHECK(r.valid == 0, "ohne Ball-Peak -> ungültig");
    }

    /* --- 4. Clipping (Übersteuerung) -> misst trotzdem --- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 42.0f; p.club_v_end = 42.0f; p.ball_v = 60.0f;
        p.club_amp = 3.0f; p.ball_amp = 3.0f; p.impact_amp = 3.0f;
        p.clip = 1; p.clip_level = 1.0f;
        shot_result_t r;
        T_CHECK(run(&p, &cfg, &r) == 0, "clip analyze rc == 0");
        T_CHECK(r.valid == 1, "clip gültiger Schuss");
        T_NEAR(r.ball_speed_ms, 60.0, 0.5, "clip ball_speed 60 +/-0.5");
    }

    /* --- 5. Confidence-Abstufung: hoher vs. niedriger SNR --- */
    {
        synth_params_t hi; synth_defaults(&hi);
        hi.club_v_start = 42.0f; hi.club_v_end = 42.0f; hi.ball_v = 60.0f;
        hi.noise_rms = 0.01f;
        synth_params_t lo = hi; lo.noise_rms = 0.30f;

        shot_result_t rhi, rlo;
        T_CHECK(run(&hi, &cfg, &rhi) == 0, "hi-SNR analyze");
        run(&lo, &cfg, &rlo);
        T_CHECK(rhi.conf_ball > rlo.conf_ball,
                "ball confidence sinkt mit SNR");
    }

    /* --- 6. Doppel-Peak: echter Ball (60, stärker) gewinnt gegen 45 --- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 42.0f; p.club_v_end = 42.0f;
        p.ball_v = 60.0f; p.ball_amp = 0.50f;
        p.ball2_v = 45.0f; p.ball2_amp = 0.20f;   /* schwächerer Distraktor */
        shot_result_t r;
        T_CHECK(run(&p, &cfg, &r) == 0, "double-peak analyze");
        T_NEAR(r.ball_speed_ms, 60.0, 0.5, "stärkster Ball-Peak gewinnt");
    }

    T_END("test_shot_analyzer");
}
