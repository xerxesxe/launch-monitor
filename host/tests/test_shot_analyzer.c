/*
 * test_shot_analyzer.c — Verhaltens-Spezifikation der Kernlogik.
 *
 * Gegenüber dem ersten Stand verschärft (Review 2026-07-25):
 *  - Toleranz 0,05 m/s statt 0,3 (0,3 entsprach 1,24 Bins — selbst OHNE
 *    Sub-Bin-Interpolation bestanden). Jetzt prüft der Test die Interpolation.
 *  - Chirp-Fall mit echter Zielgenauigkeit statt eines 19 m/s breiten Bandes.
 *  - Jeder statistische Fall über mehrere Seeds statt über einen einzigen.
 *  - Confidence über mehrere SNR-Stufen monoton, inkl. valid-Prüfung.
 *  - Edge-Case "schwaches Signal" ergänzt (Spec 7.1, fehlte ganz).
 *  - smash_uncertain, Plausibilitätsbänder, Harmonische, Phantom, Cosinus.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "shot_analyzer.h"
#include "shot_tuning.h"
#include "synth.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>

#define NSEED 12

SG_SCRATCH_DEFINE(sgs, LM_FFT_SIZE, LM_SG_MAX_FRAMES);
SHOT_SCRATCH_DEFINE(shs, &sgs, LM_FFT_SIZE, LM_SG_MAX_FRAMES);

static int run1(synth_params_t *p, const shot_config_t *cfg, shot_result_t *out)
{
    synth_shot_t s;
    if (synth_generate(p, &s) != 0) return -1;
    int rc = shot_analyze(s.samples, s.n, s.impact_index, cfg, &shs, out);
    synth_free(&s);
    return rc;
}

/* Aggregat über mehrere Rauschrealisierungen. */
typedef struct {
    int n_valid, n_total;
    double club_mean, ball_mean, smash_mean;
    double club_max_err, ball_max_err;
    double conf_ball_min, conf_club_min;
} agg_t;

static agg_t sweep(synth_params_t base, const shot_config_t *cfg,
                   double club_truth, double ball_truth)
{
    agg_t a = {0, 0, 0, 0, 0, 0, 0, 1.0, 1.0};
    double cs = 0, bs = 0, sm = 0;
    for (unsigned seed = 1; seed <= NSEED; ++seed) {
        synth_params_t p = base;
        p.seed = seed; p.seed_impact = seed * 7u + 3u;
        shot_result_t r;
        ++a.n_total;
        if (run1(&p, cfg, &r) != 0) continue;
        if (!r.valid) continue;
        ++a.n_valid;
        cs += r.club_speed_ms; bs += r.ball_speed_ms; sm += r.smash;
        double ce = fabs(r.club_speed_ms - club_truth);
        double be = fabs(r.ball_speed_ms - ball_truth);
        if (ce > a.club_max_err) a.club_max_err = ce;
        if (be > a.ball_max_err) a.ball_max_err = be;
        if (r.conf_ball < a.conf_ball_min) a.conf_ball_min = r.conf_ball;
        if (r.conf_club < a.conf_club_min) a.conf_club_min = r.conf_club;
    }
    if (a.n_valid) {
        a.club_mean = cs / a.n_valid; a.ball_mean = bs / a.n_valid;
        a.smash_mean = sm / a.n_valid;
    }
    return a;
}

int main(void)
{
    T_BEGIN;
    T_CHECK(sg_init(&sgs) == 0, "sg_init");

    shot_config_t cfg; shot_config_defaults(&cfg);

    /* --- 1. Konstanter Schläger 42, Ball 60: Präzision ----------------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 42.0f; p.club_v_end = 42.0f;
        p.ball_v = 60.0f; p.ball_decel = synth_ball_decel(60.0f);
        agg_t a = sweep(p, &cfg, 42.0, 60.0);
        T_CHECK(a.n_valid == a.n_total, "alle Seeds gueltig (konstanter Club)");
        T_NEAR(a.club_mean, 42.0, 0.05, "club 42 +/-0.05 (Sub-Bin-Genauigkeit)");
        T_NEAR(a.ball_mean, 60.0, 0.05, "ball 60 +/-0.05 (Sub-Bin-Genauigkeit)");
        T_CHECK(a.club_max_err <= 0.15, "club max Fehler <= 0.15 ueber alle Seeds");
        T_CHECK(a.ball_max_err <= 0.15, "ball max Fehler <= 0.15 ueber alle Seeds");
        T_NEAR(a.smash_mean, 60.0 / 42.0, 0.01, "smash ~ 1.429");
        T_CHECK(a.conf_ball_min > 0.7, "ball confidence > 0.7 (Akzeptanzkriterium)");
        T_CHECK(a.conf_club_min > 0.7, "club confidence > 0.7 (Akzeptanzkriterium)");
    }

    /* --- 2. Realistischer beschleunigender Schläger 25->42 -------------
     * Kernanforderung: Der Schätzer muss die Geschwindigkeit AM IMPACT
     * liefern, nicht irgendwo im Fenster. Toleranz 2 % statt 19 m/s. */
    {
        synth_params_t p; synth_defaults(&p);   /* Chirp 25->42 */
        p.ball_v = 60.0f; p.ball_decel = synth_ball_decel(60.0f);
        agg_t a = sweep(p, &cfg, 42.0, 60.0);
        T_CHECK(a.n_valid == a.n_total, "alle Seeds gueltig (Chirp)");
        T_NEAR(a.club_mean, 42.0, 0.84, "Chirp: club am Impact 42 +/-2%");
        T_NEAR(a.ball_mean, 60.0, 0.30, "Chirp: ball 60 +/-0.5%");
        T_NEAR(a.smash_mean, 1.429, 0.04, "Chirp: smash ~1.43");
        T_CHECK(a.smash_mean < 1.60, "Chirp: smash bleibt im Plausibilitaetsband");
    }

    /* --- 3. Nichtlineare Beschleunigung (quadratischer Schaetzer) ------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_curv = 0.0025f;
        p.ball_v = 60.0f; p.ball_decel = synth_ball_decel(60.0f);
        agg_t a = sweep(p, &cfg, 42.0, 60.0);
        T_CHECK(a.n_valid == a.n_total, "alle Seeds gueltig (nichtlinear)");
        T_NEAR(a.club_mean, 42.0, 0.84, "nichtlinear: club 42 +/-2%");
    }

    /* --- 4. Ball verzoegert stark (90 m/s): Extrapolation auf t=0 ------ */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 55.0f; p.club_v_end = 55.0f;
        p.ball_v = 80.0f; p.ball_decel = synth_ball_decel(80.0f);
        agg_t a = sweep(p, &cfg, 55.0, 80.0);
        T_CHECK(a.n_valid == a.n_total, "alle Seeds gueltig (schneller Ball)");
        T_NEAR(a.ball_mean, 80.0, 0.30, "ball 80 trotz Verzoegerung +/-0.3");
        /* Die Steigung muss negativ erkannt werden (Verzoegerung). */
        synth_params_t q = p; q.seed = 1; q.seed_impact = 10;
        shot_result_t r;
        run1(&q, &cfg, &r);
        T_CHECK(r.ball_slope_ms_per_ms < 0.0f, "Ball-Steigung negativ (verzoegert)");
    }

    /* --- 5. Kein Ball -> verworfen, ueber viele Seeds (war 1,4% flaky) - */
    {
        int false_pos = 0;
        for (unsigned seed = 1; seed <= 60; ++seed) {
            synth_params_t p; synth_defaults(&p);
            p.ball_amp = 0.0f; p.ball2_amp = 0.0f;
            p.seed = seed; p.seed_impact = seed * 13u + 1u;
            shot_result_t r;
            if (run1(&p, &cfg, &r) == 0 && r.valid) ++false_pos;
        }
        T_CHECK(false_pos == 0, "kein Ball -> 0 Fehlauslösungen ueber 60 Seeds");
    }

    /* --- 6. Schwaches Signal (Spec 7.1 "weak", fehlte komplett) -------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 42.0f; p.club_v_end = 42.0f;
        p.club_amp = 0.06f; p.ball_amp = 0.10f;
        p.ball_v = 60.0f; p.ball_decel = synth_ball_decel(60.0f);
        p.noise_rms = 0.06f;
        agg_t a = sweep(p, &cfg, 42.0, 60.0);
        T_CHECK(a.n_valid == a.n_total, "schwaches Signal wird noch gemessen");
        if (a.n_valid) {
            T_NEAR(a.ball_mean, 60.0, 0.4, "schwaches Signal: ball 60 +/-0.4");
            T_CHECK(a.conf_ball_min < 0.7,
                    "schwaches Signal: Confidence deutlich unter der guten Stufe");
        }

        /* Unter der Detektionsgrenze MUSS verworfen werden, nicht geraten. */
        synth_params_t q; synth_defaults(&q);
        q.club_v_start = 42.0f; q.club_v_end = 42.0f;
        q.club_amp = 0.02f; q.ball_amp = 0.03f; q.noise_rms = 0.06f;
        q.ball_v = 60.0f; q.ball_decel = synth_ball_decel(60.0f);
        agg_t b = sweep(q, &cfg, 42.0, 60.0);
        T_CHECK(b.n_valid == 0, "unter der Detektionsgrenze wird verworfen");
    }

    /* --- 7. Clipping (Uebersteuerung) ---------------------------------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 42.0f; p.club_v_end = 42.0f;
        p.ball_v = 60.0f; p.ball_decel = synth_ball_decel(60.0f);
        p.club_amp = 3.0f; p.ball_amp = 3.0f; p.impact_amp = 3.0f;
        p.clip = 1; p.clip_level = 1.0f;
        agg_t a = sweep(p, &cfg, 42.0, 60.0);
        T_CHECK(a.n_valid > 0, "Clipping: noch messbar");
        if (a.n_valid) T_NEAR(a.ball_mean, 60.0, 0.5, "Clipping: ball 60 +/-0.5");
    }

    /* --- 8. Doppel-Peak: stärkerer Ball gewinnt ------------------------ */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 42.0f; p.club_v_end = 42.0f;
        p.ball_v = 60.0f; p.ball_decel = synth_ball_decel(60.0f);
        p.ball_amp = 0.50f; p.ball2_v = 45.0f; p.ball2_amp = 0.15f;
        agg_t a = sweep(p, &cfg, 42.0, 60.0);
        T_CHECK(a.n_valid > 0, "Doppel-Peak: gueltig");
        if (a.n_valid) T_NEAR(a.ball_mean, 60.0, 0.5, "staerkerer Ball-Peak gewinnt");
    }

    /* --- 9. Confidence-Abstufung ueber mehrere SNR-Stufen -------------- */
    {
        const float noises[] = {0.02f, 0.10f, 0.30f, 0.60f, 1.00f};
        float conf[5]; int valid[5];
        for (int i = 0; i < 5; ++i) {
            synth_params_t p; synth_defaults(&p);
            p.club_v_start = 42.0f; p.club_v_end = 42.0f;
            p.ball_v = 60.0f; p.ball_decel = synth_ball_decel(60.0f);
            p.noise_rms = noises[i];
            p.seed = 4242u; p.seed_impact = 99u;
            shot_result_t r;
            valid[i] = (run1(&p, &cfg, &r) == 0) && r.valid;
            conf[i] = r.conf_ball;
        }
        /* Die ersten drei Stufen muessen messbar bleiben, sonst prueft der
         * Test Totalausfall statt Abstufung (der alte Fehler). */
        T_CHECK(valid[0] && valid[1] && valid[2],
                "die drei besten SNR-Stufen liefern gueltige Schuesse");
        int monotone = 1;
        for (int i = 1; i < 5; ++i)
            if (valid[i] && conf[i] > conf[i - 1] + 1e-4f) monotone = 0;
        T_CHECK(monotone, "Confidence faellt monoton mit steigendem Rauschen");
        T_CHECK(conf[0] > conf[2] + 0.02f, "Confidence hat Auflösung im Nutzbereich");
        T_CHECK(conf[0] <= 1.0f && conf[4] >= 0.0f, "Confidence in [0,1]");
    }

    /* --- 10. smash_uncertain + Plausibilitaetsband --------------------- */
    {
        /* Ball langsamer als Schläger -> smash < 1.05 */
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 50.0f; p.club_v_end = 50.0f;
        p.ball_v = 40.0f; p.ball_decel = synth_ball_decel(40.0f);
        p.ball_amp = 0.6f;
        shot_result_t r;
        T_CHECK(run1(&p, &cfg, &r) == 0, "smash<1 analysiert");
        T_CHECK(r.smash < cfg.smash_min, "smash unter Untergrenze");
        T_CHECK(r.smash_uncertain == 1, "smash_uncertain gesetzt");
        T_CHECK(r.conf_ball < 0.7f, "unplausibler Smash senkt ball confidence");
        T_CHECK(r.conf_club < 0.7f, "unplausibler Smash senkt club confidence");
    }
    {
        /* Ball deutlich zu schnell -> smash > 1.6 */
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 30.0f; p.club_v_end = 30.0f;
        p.ball_v = 75.0f; p.ball_decel = synth_ball_decel(75.0f);
        p.ball_amp = 0.6f;
        shot_result_t r;
        T_CHECK(run1(&p, &cfg, &r) == 0, "smash>1.6 analysiert");
        T_CHECK(r.smash > cfg.smash_max, "smash ueber Obergrenze");
        T_CHECK(r.smash_uncertain == 1, "smash_uncertain gesetzt (hoch)");
        T_CHECK(r.conf_ball < 0.7f, "hoher unplausibler Smash senkt Confidence");
    }

    /* --- 11. Harmonische abweisen (ADC-Kompression, ADR-11) -----------
     * Physikalisch schluessige Konstellation: Ein langsamer Schlaeger (14 m/s,
     * 2252 Hz) liegt UNTER der Ball-Untergrenze (2500 Hz), seine 2. Harmonische
     * (28 m/s, 4503 Hz) aber darueber. Ohne Abweisung wuerde die Harmonische
     * als "Ball mit 28 m/s" gemeldet -> Smash exakt 2,0. Genau der Fall, den
     * ADC-Kompression am MAX9814-Arbeitspunkt erzeugt.
     * Der Durchschwung (club_follow_ms) ist noetig, damit das Schlaegersignal
     * ueberhaupt bis ins Ballfenster reicht. */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 14.0f; p.club_v_end = 14.0f;
        p.club_amp = 0.5f; p.club_h2_amp = 0.30f;
        p.club_follow_ms = 60.0f;
        p.ball_amp = 0.0f; p.ball2_amp = 0.0f;
        p.impact_amp = 0.0f;
        int rejected = 0, harm = 0;
        for (unsigned seed = 1; seed <= 8; ++seed) {
            p.seed = seed; p.seed_impact = seed * 5u;
            shot_result_t r;
            if (run1(&p, &cfg, &r) == 0) {
                if (!r.valid) ++rejected;
                if (r.reject == SHOT_REJ_HARMONIC) ++harm;
            }
        }
        T_CHECK(rejected == 8, "Harmonische ergibt keinen gueltigen Schuss");
        T_CHECK(harm == 8, "Verwerfungsgrund ist SHOT_REJ_HARMONIC");

        /* Abschaltbar: ohne Abweisung geht derselbe Fall als Schuss durch —
         * das beweist, dass die Assertion oben die Abweisung prueft und nicht
         * bloss ein anderes Kriterium. */
        shot_config_t off = cfg; off.harmonic_reject = 0;
        p.seed = 1; p.seed_impact = 5;
        shot_result_t r2;
        run1(&p, &off, &r2);
        T_CHECK(r2.reject != SHOT_REJ_HARMONIC, "harmonic_reject=0 schaltet ab");
        T_CHECK(r2.valid == 1, "ohne Abweisung wuerde die Harmonische durchgehen");
        T_NEAR(r2.ball_speed_ms, 28.0, 1.0, "und zwar als 28 m/s Phantom-Ball");
    }

    /* --- 12. Phantom: Dauerton in beiden Fenstern (ADR-10) ------------ */
    {
        /* Ein durchgehender Ton derselben Frequenz vor und nach dem Impact:
         * Club-Chirp konstant + "Ball" mit identischer Geschwindigkeit. */
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 50.0f; p.club_v_end = 50.0f; p.club_amp = 0.4f;
        p.ball_v = 50.0f; p.ball_decel = 0.0f; p.ball_amp = 0.4f;
        p.ball_r0_m = 0.0f;                 /* kein Amplitudenabfall */
        p.impact_amp = 0.0f;
        shot_result_t r;
        T_CHECK(run1(&p, &cfg, &r) == 0, "Dauerton analysiert");
        T_CHECK(r.valid == 0, "Dauerton ergibt keinen gueltigen Schuss");
        T_CHECK(r.reject == SHOT_REJ_PHANTOM_SAME_BIN, "Grund: phantom_same_bin");
    }

    /* --- 13. Signalfreie Eingaenge (Phantom durch Rundungsrauschen) --- */
    {
        static float dc[8192];
        for (int i = 0; i < 8192; ++i) dc[i] = 1.25f;   /* MAX9814-DC-Bias */
        shot_result_t r;
        shot_analyze(dc, 8192, 4096, &cfg, &shs, &r);
        T_CHECK(r.valid == 0, "reiner DC-Pegel -> kein Schuss");
        for (int i = 0; i < 8192; ++i) dc[i] = 3.3f;    /* ADC gesaettigt */
        shot_analyze(dc, 8192, 4096, &cfg, &shs, &r);
        T_CHECK(r.valid == 0, "gesaettigter ADC -> kein Schuss");
        for (int i = 0; i < 8192; ++i) dc[i] = 0.0f;
        shot_analyze(dc, 8192, 4096, &cfg, &shs, &r);
        T_CHECK(r.valid == 0, "Nullsignal -> kein Schuss");
        T_CHECK(!isnan(r.ball_speed_ms) && !isnan(r.club_speed_ms), "kein NaN");
    }

    /* --- 14. Cosinus-Korrektur (ADR-20) ------------------------------- */
    {
        float v;
        T_CHECK(shot_cosine_correct(60.0f, 0.0f, 1.5f, &v) == 0, "0 Grad ok");
        T_NEAR(v, 60.0, 1e-4, "0 Grad = Identitaet");
        T_CHECK(shot_cosine_correct(60.0f, 30.0f, 1.5f, &v) == 0, "30 Grad ok");
        T_NEAR(v, 60.0 / cos(30.0 * M_PI / 180.0), 0.01, "30 Grad korrekt");
        T_CHECK(shot_cosine_correct(60.0f, -30.0f, 1.5f, &v) == 0, "-30 Grad ok");
        T_NEAR(v, 60.0 / cos(30.0 * M_PI / 180.0), 0.01, "Vorzeichen egal");
        /* 48,2 Grad ist die Grenze bei max_factor 1.5 */
        T_CHECK(shot_cosine_correct(60.0f, 60.0f, 1.5f, &v) < 0, "60 Grad -> Fehler");
        T_NEAR(v, 60.0, 1e-4, "bei Fehler bleibt der Radialwert stehen");
        T_CHECK(shot_cosine_correct(60.0f, 89.9f, 1.5f, &v) < 0, "89,9 Grad -> Fehler");
        T_CHECK(v < 100.0f, "kein absurder Wert bei 89,9 Grad");
        T_CHECK(shot_cosine_correct(60.0f, 90.0f, 1.5f, &v) < 0, "90 Grad -> Fehler");
        T_CHECK(shot_cosine_correct(60.0f, 120.0f, 1.5f, &v) < 0, "120 Grad -> Fehler");
        T_CHECK(shot_cosine_correct(60.0f, 30.0f, 1.5f, NULL) < 0, "out NULL -> Fehler");
    }

    /* --- 15. Fehlerargumente ------------------------------------------ */
    {
        synth_params_t p; synth_defaults(&p);
        synth_shot_t s; synth_generate(&p, &s);
        shot_result_t r;
        T_CHECK(shot_analyze(NULL, s.n, 0, &cfg, &shs, &r) < 0, "samples NULL");
        T_CHECK(shot_analyze(s.samples, s.n, 0, NULL, &shs, &r) < 0, "cfg NULL");
        T_CHECK(shot_analyze(s.samples, s.n, 0, &cfg, NULL, &r) < 0, "scratch NULL");
        T_CHECK(shot_analyze(s.samples, s.n, 0, &cfg, &shs, NULL) < 0, "out NULL");
        T_CHECK(shot_analyze(s.samples, s.n, s.n, &cfg, &shs, &r) < 0,
                "impact_index == n -> Fehler statt stiller 0-Messung");
        T_CHECK(shot_analyze(s.samples, 100, 50, &cfg, &shs, &r) < 0, "n zu klein");
        { shot_config_t bad = cfg; bad.doppler_hz_per_mps = 0.0f;
          T_CHECK(shot_analyze(s.samples, s.n, s.impact_index, &bad, &shs, &r) < 0,
                  "doppler 0 -> Fehler"); }
        synth_free(&s);
    }

    /* --- 16. Frame-Culling rechnet genau die Fensterframes (ADR-54) -----
     *
     * Die Vorauswahl vor sg_compute und die Annahmebedingung in
     * collect_window MÜSSEN deckungsgleich sein. Weicht die Vorauswahl ab,
     * fehlen Stützstellen in der Regression — und das Ergebnis bleibt
     * plausibel, wird aber falsch. Deshalb wird hier die Gleichheit geprüft
     * und nicht bloss "es ist schneller".
     *
     * Die Fenster überlappen nicht (test_config_bridge hält das fest), also
     * ist jeder gerechnete Frame in GENAU einem Fenster:
     *     fft_frames == club_frames + ball_frames                          */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 42.0f; p.club_v_end = 42.0f;
        p.ball_v = 60.0f; p.ball_decel = synth_ball_decel(60.0f);
        p.seed = 3; p.seed_impact = 24;

        synth_shot_t s;
        T_CHECK(synth_generate(&p, &s) == 0, "Culling-Schuss erzeugt");
        shot_result_t r;
        T_CHECK(shot_analyze(s.samples, s.n, s.impact_index, &cfg, &shs, &r) == 0,
                "Culling-Schuss ausgewertet");
        T_CHECK(r.valid, "Culling-Schuss ist gueltig");

        const int n_total = sg_frame_count(s.n, cfg.fft_size, cfg.fft_hop);
        printf("  Culling: %d von %d Frames gerechnet (club %d + ball %d)\n",
               r.fft_frames, n_total, r.club_frames, r.ball_frames);

        T_CHECK(r.fft_frames == r.club_frames + r.ball_frames,
                "gerechnete Frames == Fensterframes (kein Frame zu viel/zu wenig)");
        T_CHECK(r.fft_frames > 0 && r.fft_frames < n_total,
                "es wird wirklich gekuerzt");
        /* Die Ersparnis festnageln: Fällt das Culling aus, stünde hier n_total
         * (22) und der Test würde es merken, statt nur langsamer zu sein. */
        T_CHECK(r.fft_frames * 2 <= n_total,
                "mindestens die Haelfte der FFTs gespart");
        T_CHECK(r.fft_frames <= LM_SG_MAX_FRAMES,
                "gerechnete Frames passen in den Scratch-Deckel");
        synth_free(&s);
    }

    /* --- 17. Verwerfungsgruende haben Klartext ------------------------ */
    T_CHECK(shot_reject_str(SHOT_OK)[0] != '\0', "reject_str OK");
    T_CHECK(shot_reject_str(SHOT_REJ_HARMONIC)[0] != '\0', "reject_str harmonic");
    T_CHECK(shot_reject_str((shot_reject_t)999)[0] != '\0', "reject_str unbekannt");

    T_END("test_shot_analyzer");
}
