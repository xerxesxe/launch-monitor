/*
 * test_synth.c — Selbsttest des Signalgenerators (Test-Infrastruktur).
 *
 * Validiert den Synthesizer OHNE die zu testende DSP-Lib (Frequenz über
 * Nulldurchgangs-Zählung, keine FFT), damit wir dem Generator vertrauen
 * können, bevor die shot_analyzer-Tests auf ihm aufsetzen.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "synth.h"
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
    double D = (double)(b - a) / fs;
    return (double)zc / (2.0 * D);
}

int main(void)
{
    T_BEGIN;
    const double fs = 40000.0;

    /* --- 1. Geometrie: Länge und Impact-Index --- */
    {
        synth_params_t p; synth_defaults(&p);
        p.pre_impact_ms = 80.0f;
        p.post_impact_ms = 80.0f;
        synth_shot_t s;
        T_CHECK(synth_generate(&p, &s) == 0, "synth_generate erfolgreich");
        size_t exp_pre = (size_t)lround(0.080 * fs);
        size_t exp_n = 2 * exp_pre;
        T_CHECK(s.n == exp_n, "Bufferlänge stimmt");
        T_CHECK(s.impact_index == exp_pre, "Impact-Index stimmt");
        T_NEAR(s.sample_rate_hz, 40000.0f, 0.1, "sample_rate durchgereicht");
        synth_free(&s);
    }

    /* --- 2. Ball-Frequenz: reiner Ball-Ton, 60 m/s -> 9660 Hz --- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_amp = 0.0f; p.impact_amp = 0.0f;
        p.noise_rms = 0.0f; p.hum_amp = 0.0f; p.ball2_amp = 0.0f;
        p.ball_v = 60.0f; p.ball_amp = 1.0f;
        p.pre_impact_ms = 80.0f; p.post_impact_ms = 80.0f;
        synth_shot_t s;
        T_CHECK(synth_generate(&p, &s) == 0, "ball-only generate");
        size_t a = s.impact_index + (size_t)lround(0.008 * fs);
        size_t b = s.impact_index + (size_t)lround(0.040 * fs);
        double f = zc_freq(s.samples, a, b, fs);
        T_NEAR(f, 60.0 * 161.0, 100.0, "Ball-Frequenz ~ 9660 Hz");
        synth_free(&s);
    }

    /* --- 3. Schläger-Frequenz: konstanter Ton, 40 m/s -> 6440 Hz --- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_v_start = 40.0f; p.club_v_end = 40.0f; p.club_amp = 1.0f;
        p.ball_amp = 0.0f; p.impact_amp = 0.0f;
        p.noise_rms = 0.0f; p.hum_amp = 0.0f; p.ball2_amp = 0.0f;
        p.pre_impact_ms = 80.0f; p.post_impact_ms = 80.0f;
        synth_shot_t s;
        T_CHECK(synth_generate(&p, &s) == 0, "club-only generate");
        size_t a = s.impact_index - (size_t)lround(0.060 * fs);
        size_t b = s.impact_index - (size_t)lround(0.020 * fs);
        double f = zc_freq(s.samples, a, b, fs);
        T_NEAR(f, 40.0 * 161.0, 100.0, "Schläger-Frequenz ~ 6440 Hz");
        synth_free(&s);
    }

    /* --- 4. Clipping: harte Sättigung auf clip_level --- */
    {
        synth_params_t p; synth_defaults(&p);
        p.club_amp = 5.0f; p.ball_amp = 5.0f; p.impact_amp = 5.0f;
        p.noise_rms = 0.0f; p.hum_amp = 0.0f;
        p.clip = 1; p.clip_level = 1.0f;
        synth_shot_t s;
        T_CHECK(synth_generate(&p, &s) == 0, "clip generate");
        float maxabs = 0.0f; int saturated = 0;
        for (size_t i = 0; i < s.n; ++i) {
            float a = fabsf(s.samples[i]);
            if (a > maxabs) maxabs = a;
            if (a >= 0.999f) ++saturated;
        }
        T_CHECK(maxabs <= 1.0f + 1e-4f, "kein Sample über clip_level");
        T_CHECK(saturated > 0, "mindestens ein gesättigtes Sample");
        synth_free(&s);
    }

    /* --- 5. Determinismus: gleicher Seed -> gleiches Signal --- */
    {
        synth_params_t p; synth_defaults(&p);
        synth_shot_t s1, s2;
        T_CHECK(synth_generate(&p, &s1) == 0, "det generate 1");
        T_CHECK(synth_generate(&p, &s2) == 0, "det generate 2");
        T_CHECK(s1.n == s2.n, "gleiche Länge");
        int identical = (s1.n == s2.n);
        for (size_t i = 0; i < s1.n && identical; ++i)
            if (s1.samples[i] != s2.samples[i]) identical = 0;
        T_CHECK(identical, "identische Samples bei gleichem Seed");
        synth_free(&s1); synth_free(&s2);
    }

    T_END("test_synth");
}
