/*
 * test_synth.c — Selbsttest des Signalgenerators (Test-Infrastruktur).
 *
 * Validiert den Generator OHNE die zu testende DSP-Lib (Frequenz über
 * Nulldurchgangs-Zählung, keine FFT) — vermeidet Zirkularität.
 *
 * Gegenüber dem ersten Stand ergänzt (Mutationstest fand 6 Lücken):
 * Chirp-Momentanfrequenz an zwei Zeitpunkten, Ball-Verzögerung,
 * Amplitudenabfall, 50-Hz-Brumm, Impact-Knack, ball_start_ms, Harmonische,
 * Durchschwung und die Unabhängigkeit der RNG-Ströme.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "synth.h"
#include "shot_tuning.h"
#include "test_util.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>

/* Frequenzschätzung über Vorzeichenwechsel: crossings ~ 2*f*D. */
static double zc_freq(const float *s, size_t a, size_t b, double fs)
{
    int prev = s[a] >= 0.0f;
    int zc = 0;
    for (size_t i = a + 1; i < b; ++i) {
        int cur = s[i] >= 0.0f;
        if (cur != prev) { ++zc; prev = cur; }
    }
    return (double)zc / (2.0 * ((double)(b - a) / fs));
}

/* RMS eines Bereichs. */
static double rms_of(const float *s, size_t a, size_t b)
{
    double acc = 0.0;
    for (size_t i = a; i < b; ++i) acc += (double)s[i] * (double)s[i];
    return sqrt(acc / (double)(b - a));
}

/* Sampleindex für eine Zeit relativ zum Impact. */
static size_t at_ms(const synth_shot_t *s, double ms)
{
    return s->impact_index + (size_t)lround(ms / 1000.0 * (double)s->sample_rate_hz);
}

int main(void)
{
    T_BEGIN;
    const double fs = (double)LM_ADC_SAMPLE_RATE_HZ;
    const double K = LM_DOPPLER_HZ_PER_MPS;

    /* --- 1. Geometrie kommt aus shot_tuning.h (ADR-3) ------------------- */
    {
        synth_params_t p; synth_defaults(&p);
        T_NEAR(p.pre_impact_ms, LM_WINDOW_PRE_MS, 1e-3, "pre aus Tuning-Header");
        T_NEAR(p.post_impact_ms, LM_WINDOW_POST_MS, 1e-3, "post aus Tuning-Header");
        synth_shot_t s;
        T_CHECK(synth_generate(&p, &s) == 0, "generate ok");
        size_t exp_pre = (size_t)lround((double)LM_WINDOW_PRE_MS / 1000.0 * fs);
        T_CHECK(s.impact_index == exp_pre, "Impact-Index stimmt");
        T_CHECK(s.n == exp_pre + (size_t)lround((double)LM_WINDOW_POST_MS / 1000.0 * fs),
                "Bufferlaenge stimmt");
        synth_free(&s);
    }

    /* --- 2. Ball-Frequenz + VERZOEGERUNG (Mutation S4/S9) --------------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_amp = 0; p.impact_amp = 0; p.noise_rms = 0; p.hum_amp = 0;
        p.ball_v = 60.0f; p.ball_amp = 1.0f; p.ball_r0_m = 0.0f;
        p.ball_decel = synth_ball_decel(60.0f);
        synth_shot_t s;
        T_CHECK(synth_generate(&p, &s) == 0, "ball-only generate");
        /* frueh vs. spaet: der Ball MUSS langsamer werden */
        double f_early = zc_freq(s.samples, at_ms(&s, 2), at_ms(&s, 12), fs);
        double f_late  = zc_freq(s.samples, at_ms(&s, 55), at_ms(&s, 70), fs);
        T_NEAR(f_early / K, 60.0, 0.6, "Ball frueh ~ 60 m/s");
        T_CHECK(f_late < f_early - 20.0, "Ball wird langsamer (Verzoegerung)");
        double dv = (f_early - f_late) / K;
        T_CHECK(dv > 0.4 && dv < 2.5, "Verzoegerung physikalisch plausibel");
        /* ball_start_ms respektiert: vor dem Start ist Stille */
        T_CHECK(rms_of(s.samples, at_ms(&s, -20), at_ms(&s, -5)) < 1e-4,
                "vor dem Impact kein Ballsignal");
        synth_free(&s);
    }

    /* --- 3. Amplitudenabfall 1/R^2 (Mutation S4) ----------------------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_amp = 0; p.impact_amp = 0; p.noise_rms = 0; p.hum_amp = 0;
        p.ball_v = 60.0f; p.ball_amp = 1.0f; p.ball_r0_m = 2.0f;
        p.ball_decel = 0.0f;
        synth_shot_t s;
        synth_generate(&p, &s);
        double r_early = rms_of(s.samples, at_ms(&s, 2), at_ms(&s, 10));
        double r_late  = rms_of(s.samples, at_ms(&s, 50), at_ms(&s, 60));
        T_CHECK(r_late < 0.5 * r_early, "Amplitude faellt deutlich (1/R^2)");
        /* Erwartung: bei 60 m/s ist der Ball nach 55 ms 3,3 m weiter,
         * R geht 2,0 -> 5,3, also Faktor (2/5,3)^2 = 0,14. */
        T_CHECK(r_late < 0.35 * r_early, "Abfall in der richtigen Groessenordnung");
        /* Abschaltbar */
        p.ball_r0_m = 0.0f;
        synth_shot_t s2; synth_generate(&p, &s2);
        double c_early = rms_of(s2.samples, at_ms(&s2, 2), at_ms(&s2, 10));
        double c_late  = rms_of(s2.samples, at_ms(&s2, 50), at_ms(&s2, 60));
        T_NEAR(c_late, c_early, 0.05, "ohne r0 kein Abfall");
        synth_free(&s); synth_free(&s2);
    }

    /* --- 4. Chirp: Momentanfrequenz an ZWEI Zeitpunkten (Mut. S1/S2) --- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 25.0f; p.club_v_end = 42.0f; p.club_chirp_ms = 200.0f;
        p.club_amp = 1.0f; p.ball_amp = 0; p.impact_amp = 0;
        p.noise_rms = 0; p.hum_amp = 0;
        synth_shot_t s;
        synth_generate(&p, &s);
        /* v(t) = 42 + (42-25)/200 * t  ->  slope 0,085 m/s pro ms */
        double f_far  = zc_freq(s.samples, at_ms(&s, -70), at_ms(&s, -60), fs);
        double f_near = zc_freq(s.samples, at_ms(&s, -12), at_ms(&s, -2), fs);
        double v_far = f_far / K, v_near = f_near / K;
        T_NEAR(v_far,  42.0 - 0.085 * 65.0, 0.6, "Chirp bei -65 ms ~ 36,5 m/s");
        T_NEAR(v_near, 42.0 - 0.085 *  7.0, 0.6, "Chirp bei -7 ms ~ 41,4 m/s");
        T_CHECK(v_near > v_far + 3.0, "Chirp steigt Richtung Impact");
        synth_free(&s);
    }

    /* --- 5. Krümmung wirkt (nichtlineare Beschleunigung) --------------- */
    {
        synth_params_t a; synth_defaults(&a);
        a.club_amp = 1.0f; a.ball_amp = 0; a.impact_amp = 0;
        a.noise_rms = 0; a.hum_amp = 0;
        synth_params_t b = a; b.club_curv = 0.005f;
        synth_shot_t sa, sb;
        synth_generate(&a, &sa); synth_generate(&b, &sb);
        double va = zc_freq(sa.samples, at_ms(&sa, -50), at_ms(&sa, -40), fs) / K;
        double vb = zc_freq(sb.samples, at_ms(&sb, -50), at_ms(&sb, -40), fs) / K;
        T_CHECK(fabs(vb - va) > 1.0, "club_curv veraendert das Profil");
        /* Am Impact muss beides club_v_end treffen (Ground Truth bleibt). */
        double ea = zc_freq(sa.samples, at_ms(&sa, -8), at_ms(&sa, -1), fs) / K;
        double eb = zc_freq(sb.samples, at_ms(&sb, -8), at_ms(&sb, -1), fs) / K;
        T_NEAR(ea, 42.0, 0.8, "linear endet bei 42");
        T_NEAR(eb, 42.0, 0.8, "gekruemmt endet ebenfalls bei 42");
        synth_free(&sa); synth_free(&sb);
    }

    /* --- 6. Durchschwung (Mutation: club_follow_ms ignoriert) ---------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 30.0f; p.club_v_end = 30.0f; p.club_amp = 1.0f;
        p.ball_amp = 0; p.impact_amp = 0; p.noise_rms = 0; p.hum_amp = 0;
        p.club_follow_ms = 0.0f;
        synth_shot_t s0; synth_generate(&p, &s0);
        T_CHECK(rms_of(s0.samples, at_ms(&s0, 10), at_ms(&s0, 30)) < 1e-4,
                "ohne Durchschwung: nach dem Impact Stille");
        p.club_follow_ms = 50.0f;
        synth_shot_t s1; synth_generate(&p, &s1);
        T_CHECK(rms_of(s1.samples, at_ms(&s1, 10), at_ms(&s1, 30)) > 0.3,
                "mit Durchschwung: Signal laeuft weiter");
        T_NEAR(zc_freq(s1.samples, at_ms(&s1, 10), at_ms(&s1, 30), fs) / K,
               30.0, 0.6, "Durchschwung behaelt die Geschwindigkeit");
        synth_free(&s0); synth_free(&s1);
    }

    /* --- 7. Harmonische (Mutation: club_h2_amp ignoriert) ------------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 20.0f; p.club_v_end = 20.0f; p.club_amp = 1.0f;
        p.ball_amp = 0; p.impact_amp = 0; p.noise_rms = 0; p.hum_amp = 0;
        synth_shot_t s0; synth_generate(&p, &s0);
        double base = zc_freq(s0.samples, at_ms(&s0, -40), at_ms(&s0, -10), fs);
        p.club_h2_amp = 2.0f;              /* Harmonische dominiert */
        synth_shot_t s1; synth_generate(&p, &s1);
        double withh2 = zc_freq(s1.samples, at_ms(&s1, -40), at_ms(&s1, -10), fs);
        T_CHECK(withh2 > 1.6 * base, "h2 verdoppelt die Nulldurchgangsrate");
        synth_free(&s0); synth_free(&s1);
    }

    /* --- 8. 50-Hz-Brumm (Mutation S6) --------------------------------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_amp = 0; p.ball_amp = 0; p.impact_amp = 0; p.noise_rms = 0;
        p.hum_amp = 0.5f; p.hum_hz = 50.0f;
        synth_shot_t s; synth_generate(&p, &s);
        /* Granularitaet der Nulldurchgangszaehlung ist 1/(2*T) = 3,125 Hz
         * bei 160 ms Fenster — die Toleranz muss darueber liegen. */
        T_NEAR(zc_freq(s.samples, 0, s.n, fs), 50.0, 4.0, "Brumm hat 50 Hz");
        T_NEAR(rms_of(s.samples, 0, s.n), 0.5 / sqrt(2.0), 0.05, "Brumm-RMS");
        p.hum_amp = 0.0f;
        synth_shot_t s2; synth_generate(&p, &s2);
        T_CHECK(rms_of(s2.samples, 0, s2.n) < 1e-5, "ohne Brumm Stille");
        synth_free(&s); synth_free(&s2);
    }

    /* --- 9. Impact-Knack (Mutation S7) -------------------------------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_amp = 0; p.ball_amp = 0; p.noise_rms = 0; p.hum_amp = 0;
        p.impact_amp = 1.0f; p.impact_ms = 1.5f;
        synth_shot_t s; synth_generate(&p, &s);
        double at_impact = rms_of(s.samples, at_ms(&s, 0.0), at_ms(&s, 1.0));
        double before    = rms_of(s.samples, at_ms(&s, -20), at_ms(&s, -5));
        double after     = rms_of(s.samples, at_ms(&s, 10), at_ms(&s, 30));
        T_CHECK(at_impact > 0.1, "Knack ist am Impact vorhanden");
        T_CHECK(before < 1e-5, "vor dem Impact kein Knack");
        T_CHECK(after  < 1e-5, "nach 1,5 ms kein Knack mehr");
        p.impact_amp = 0.0f;
        synth_shot_t s2; synth_generate(&p, &s2);
        T_CHECK(rms_of(s2.samples, at_ms(&s2, 0.0), at_ms(&s2, 1.0)) < 1e-5,
                "impact_amp=0 schaltet den Knack ab");
        synth_free(&s); synth_free(&s2);
    }

    /* --- 10. Rauschen: RMS-Normierung (Mutation S3) ------------------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_amp = 0; p.ball_amp = 0; p.impact_amp = 0; p.hum_amp = 0;
        p.noise_rms = 0.1f;
        synth_shot_t s; synth_generate(&p, &s);
        T_NEAR(rms_of(s.samples, 0, s.n), 0.1, 0.01, "Rausch-RMS trifft die Vorgabe");
        synth_free(&s);
    }

    /* --- 11. Doppler-Konstante (Mutation S5) -------------------------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_amp = 0; p.impact_amp = 0; p.noise_rms = 0; p.hum_amp = 0;
        p.ball_v = 50.0f; p.ball_amp = 1.0f; p.ball_r0_m = 0; p.ball_decel = 0;
        synth_shot_t s; synth_generate(&p, &s);
        T_NEAR(zc_freq(s.samples, at_ms(&s, 5), at_ms(&s, 40), fs),
               50.0 * K, 60.0, "50 m/s -> 8042 Hz");
        synth_free(&s);
    }

    /* --- 12. Clipping (Mutation S8) ----------------------------------- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_amp = 5.0f; p.ball_amp = 5.0f; p.impact_amp = 5.0f;
        p.noise_rms = 0; p.hum_amp = 0;
        p.clip = 1; p.clip_level = 1.0f;
        synth_shot_t s; synth_generate(&p, &s);
        float maxv = -1e9f, minv = 1e9f; int satp = 0, satn = 0;
        for (size_t i = 0; i < s.n; ++i) {
            if (s.samples[i] > maxv) maxv = s.samples[i];
            if (s.samples[i] < minv) minv = s.samples[i];
            if (s.samples[i] >=  0.999f) ++satp;
            if (s.samples[i] <= -0.999f) ++satn;
        }
        T_CHECK(maxv <= 1.0f + 1e-4f && minv >= -1.0f - 1e-4f, "in den Grenzen");
        T_CHECK(satp > 0 && satn > 0, "BEIDE Halbwellen saettigen");
        synth_free(&s);
    }

    /* --- 13. Determinismus + getrennte RNG-Stroeme (ADR-22) ----------- */
    {
        synth_params_t p; synth_defaults(&p);
        synth_shot_t a, b;
        synth_generate(&p, &a); synth_generate(&p, &b);
        int same = (a.n == b.n);
        for (size_t i = 0; i < a.n && same; ++i)
            if (a.samples[i] != b.samples[i]) same = 0;
        T_CHECK(same, "gleicher Seed -> identisches Signal");
        synth_free(&b);

        /* Knack-Amplitude aendern darf das Rauschen NICHT verschieben.
         * Vergleich ab +10 ms, der Knack endet bei +1,5 ms. */
        synth_params_t q = p; q.impact_amp = 0.0f;
        synth_shot_t c; synth_generate(&q, &c);
        size_t from = at_ms(&a, 10.0);
        int diff = 0;
        for (size_t i = from; i < a.n; ++i)
            if (fabsf(a.samples[i] - c.samples[i]) > 1e-6f) ++diff;
        T_CHECK(diff == 0, "impact_amp beeinflusst den Rauschstrom nicht");

        /* Umgekehrt: eigener Seed fuer den Knack wirkt nur dort. */
        synth_params_t r2 = p; r2.seed_impact = 999u;
        synth_shot_t d; synth_generate(&r2, &d);
        int diff_late = 0;
        for (size_t i = from; i < a.n; ++i)
            if (fabsf(a.samples[i] - d.samples[i]) > 1e-6f) ++diff_late;
        T_CHECK(diff_late == 0, "seed_impact beeinflusst nur das Knack-Fenster");
        synth_free(&a); synth_free(&c); synth_free(&d);
    }

    /* --- 14. Fehlerargumente ----------------------------------------- */
    {
        synth_shot_t s;
        T_CHECK(synth_generate(NULL, &s) != 0, "params NULL");
        synth_params_t p; synth_defaults(&p);
        T_CHECK(synth_generate(&p, NULL) != 0, "out NULL");
        p.sample_rate_hz = 0.0f;
        T_CHECK(synth_generate(&p, &s) != 0, "samplerate 0");
        synth_defaults(&p); p.pre_impact_ms = 0; p.post_impact_ms = 0;
        T_CHECK(synth_generate(&p, &s) != 0, "Laenge 0");
    }

    /* --- 15. synth_ball_decel ist physikalisch plausibel ------------- */
    {
        T_CHECK(synth_ball_decel(60.0f) < 0.0f, "Verzoegerung ist negativ");
        T_CHECK(fabsf(synth_ball_decel(90.0f)) > fabsf(synth_ball_decel(60.0f)),
                "schneller Ball verzoegert staerker (v^2)");
        /* 60 m/s -> ca. -0,017 m/s pro ms (= -17 m/s^2) */
        T_NEAR(synth_ball_decel(60.0f), -0.0172, 0.004, "60 m/s: ~ -17 m/s^2");
        T_NEAR(synth_ball_decel(0.0f), 0.0, 1e-9, "v=0 -> keine Verzoegerung");
    }

    T_END("test_synth");
}
