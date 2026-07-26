/*
 * test_mock_chain.c — End-to-End-Beweis für den LM_MOCK_ADC-Pfad.
 *
 * Das ist der Test, der das Akzeptanzkriterium von Schritt 4 auf dem Host
 * absichert: "MOCK_ADC-Schlag erzeugt korrektes JSON". Er fährt die gesamte
 * Kette, die auf dem ESP32 aus vier Tasks besteht:
 *
 *   mock_signal (ADC-Codes) -> lm_ring -> lm_ring_snapshot
 *     -> shot_analyze -> shot_json
 *
 * Damit ist alles außer der reinen IDF-Anbindung (adc_continuous, I2S,
 * FreeRTOS) verifiziert, bevor Hardware existiert.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "mock_signal.h"
#include "lm_ring.h"
#include "lm_trigger.h"
#include "shot_json.h"
#include "shot_analyzer.h"
#include "shot_tuning.h"
#include "config.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

SG_SCRATCH_DEFINE(sgs, LM_FFT_SIZE, LM_SG_MAX_FRAMES);
SHOT_SCRATCH_DEFINE(shs, &sgs, LM_FFT_SIZE, LM_SG_MAX_FRAMES);

static uint16_t ring_mem[LM_RING_SAMPLES];
static float    snapshot[LM_RING_SAMPLES];
static char     json[SHOT_JSON_MAX];

/* Fährt einen kompletten Mock-Schuss durch die Kette. */
static int run_chain(const mock_cfg_t *mc, shot_result_t *out, size_t *impact_out)
{
    const float fs = mc->sample_rate_hz;
    const size_t pre  = (size_t)(LM_WINDOW_PRE_MS  / 1000.0f * fs);
    const size_t post = (size_t)(LM_WINDOW_POST_MS / 1000.0f * fs);

    lm_ring_t ring;
    if (lm_ring_init(&ring, ring_mem, LM_RING_SAMPLES) != 0) return -1;

    mock_state_t st;
    if (mock_init(&st, mc) != 0) return -1;

    /* Wie der Sampler: in Blöcken schreiben. Der Impact liegt so, dass davor
     * und danach genug Daten stehen. */
    const size_t impact = pre + (size_t)(0.010f * fs);   /* etwas Vorlauf */
    const size_t total  = impact + post + (size_t)(0.010f * fs);

    uint16_t blk[256];
    for (size_t done = 0; done < total; ) {
        size_t chunk = total - done;
        if (chunk > sizeof(blk) / sizeof(blk[0])) chunk = sizeof(blk) / sizeof(blk[0]);
        if (mock_fill(&st, mc, impact, blk, chunk) != 0) return -1;
        if (lm_ring_write(&ring, blk, chunk) != 0) return -1;
        done += chunk;
    }

    if (!lm_ring_window_available(&ring, impact, pre, post)) return -2;
    size_t idx = 0;
    if (lm_ring_snapshot(&ring, impact, pre, post, mc->adc_full_scale,
                         snapshot, LM_RING_SAMPLES, &idx) != 0) return -3;

    shot_config_t cfg;
    shot_config_defaults(&cfg);
    if (impact_out) *impact_out = idx;
    return shot_analyze(snapshot, pre + post, idx, &cfg, &shs, out);
}

int main(void)
{
    T_BEGIN;
    T_CHECK(sg_init(&sgs) == 0, "sg_init");

    const float fs = (float)LM_ADC_SAMPLE_RATE_HZ;

    /* --- Defaults sind plausibel --------------------------------------- */
    mock_cfg_t mc;
    mock_defaults(&mc, fs);
    T_NEAR(mc.sample_rate_hz, fs, 1e-3, "samplerate");
    T_NEAR(mc.doppler_hz_per_mps, LM_DOPPLER_HZ_PER_MPS, 1e-3, "Doppler aus Tuning");
    T_CHECK(mc.adc_full_scale > 1.0f, "full scale gesetzt");
    T_CHECK(mc.adc_bias_code > 0.0f, "Arbeitspunkt gesetzt");
    T_CHECK(mock_total_samples(&mc, LM_WINDOW_PRE_MS, LM_WINDOW_POST_MS) > 1000,
            "Gesamtlaenge plausibel");

    /* --- ADC-Codes bleiben im gueltigen Bereich ------------------------ */
    {
        mock_state_t st;
        mock_init(&st, &mc);
        uint16_t b[2048];
        T_CHECK(mock_fill(&st, &mc, 1024, b, 2048) == 0, "fill ok");
        uint16_t lo = 0xFFFF, hi = 0;
        for (int i = 0; i < 2048; ++i) { if (b[i] < lo) lo = b[i]; if (b[i] > hi) hi = b[i]; }
        T_CHECK(hi < (uint16_t)mc.adc_full_scale, "kein Code ueber Full Scale");
        T_CHECK(hi > lo, "Signal hat Dynamik");
        /* Um den Arbeitspunkt zentriert, nicht am Rand geklemmt. */
        T_CHECK(lo > 0, "kein Code auf 0 geklemmt");
        printf("  ADC-Codes: %u .. %u (Bias %.0f, FS %.0f)\n",
               lo, hi, (double)mc.adc_bias_code, (double)mc.adc_full_scale);
    }

    /* --- Determinismus ------------------------------------------------- */
    {
        mock_state_t a, b;
        uint16_t x[512], y[512];
        mock_init(&a, &mc); mock_fill(&a, &mc, 256, x, 512);
        mock_init(&b, &mc); mock_fill(&b, &mc, 256, y, 512);
        T_CHECK(memcmp(x, y, sizeof(x)) == 0, "gleicher Seed -> gleiche Codes");
        mock_cfg_t m2 = mc; m2.seed = mc.seed + 1u;
        mock_init(&b, &m2); mock_fill(&b, &m2, 256, y, 512);
        T_CHECK(memcmp(x, y, sizeof(x)) != 0, "anderer Seed -> andere Codes");
    }

    /* --- Blockweises Erzeugen == Erzeugen in einem Stueck -------------- */
    {
        mock_state_t a, b;
        uint16_t whole[1024], parts[1024];
        mock_init(&a, &mc);
        mock_fill(&a, &mc, 512, whole, 1024);
        mock_init(&b, &mc);
        for (int off = 0; off < 1024; off += 128)
            mock_fill(&b, &mc, 512, parts + off, 128);
        T_CHECK(memcmp(whole, parts, sizeof(whole)) == 0,
                "Blockgrenzen aendern das Signal nicht (Phase laeuft weiter)");
    }

    /* --- DIE KERNPRUEFUNG: Kette messbar, Werte korrekt ---------------- */
    {
        shot_result_t r;
        size_t idx = 0;
        int rc = run_chain(&mc, &r, &idx);
        T_CHECK(rc == 0, "Kette laeuft durch");
        T_CHECK(r.valid == 1, "Mock-Schuss ist gueltig");
        T_CHECK(r.reject == SHOT_OK, "kein Verwerfungsgrund");
        T_CHECK(r.has_club == 1, "Schlaeger gemessen");
        T_NEAR(r.ball_speed_ms, mc.ball_v, 0.5, "Ball trifft die Vorgabe");
        T_NEAR(r.club_speed_ms, mc.club_v_end, 1.0, "Schlaeger trifft die Vorgabe");
        T_CHECK(r.conf_ball > 0.7f, "ball confidence > 0.7 (Akzeptanzkriterium)");
        T_CHECK(r.conf_club > 0.7f, "club confidence > 0.7");
        T_CHECK(r.smash_uncertain == 0, "Smash plausibel");
        printf("  gemessen: club=%.2f (soll %.1f)  ball=%.2f (soll %.1f)  "
               "smash=%.3f  cc=%.2f cb=%.2f\n",
               (double)r.club_speed_ms, (double)mc.club_v_end,
               (double)r.ball_speed_ms, (double)mc.ball_v,
               (double)r.smash, (double)r.conf_club, (double)r.conf_ball);

        /* --- und daraus muss gueltiges JSON entstehen ------------------- */
        shot_json_ctx_t ctx = { 42u, LM_GAIN_DB, 0, "0.4.0" };
        int n = shot_json_shot(json, sizeof(json), &r, &ctx);
        T_CHECK(n > 0, "JSON erzeugt");
        T_CHECK(json[0] == '{' && json[strlen(json) - 1] == '}', "JSON-Klammern");
        T_CHECK(strstr(json, "\"event\":\"shot\"") != NULL, "shot-Event");
        T_CHECK(strstr(json, "\"method\":\"measured\"") != NULL, "method-Feld");
        printf("  JSON: %s\n", json);
    }

    /* --- Verschiedene Geschwindigkeiten -------------------------------- */
    {
        struct { float club, ball; } cs[] = { {35, 50}, {42, 60}, {50, 72} };
        for (unsigned i = 0; i < sizeof(cs) / sizeof(cs[0]); ++i) {
            mock_cfg_t m = mc;
            m.club_v_start = cs[i].club - 15.0f;
            m.club_v_end = cs[i].club;
            m.ball_v = cs[i].ball;
            shot_result_t r;
            int rc = run_chain(&m, &r, NULL);
            char msg[64];
            snprintf(msg, sizeof(msg), "club %.0f / ball %.0f messbar",
                     (double)cs[i].club, (double)cs[i].ball);
            T_CHECK(rc == 0 && r.valid == 1, msg);
            if (r.valid) {
                T_NEAR(r.ball_speed_ms, cs[i].ball, 0.6, "Ball genau");
                T_NEAR(r.club_speed_ms, cs[i].club, 1.2, "Schlaeger genau");
            }
        }
    }

    /* --- Ohne Ball: Kette muss verwerfen, nicht raten ------------------ */
    {
        mock_cfg_t m = mc; m.ball_amp = 0.0f;
        shot_result_t r;
        int rc = run_chain(&m, &r, NULL);
        T_CHECK(rc == 0, "Kette laeuft auch ohne Ball");
        T_CHECK(r.valid == 0, "ohne Ball kein gueltiger Schuss");
        shot_json_ctx_t ctx = { 43u, LM_GAIN_DB, 0, "0.4.0" };
        T_CHECK(shot_json_reject(json, sizeof(json), &r, &ctx) > 0, "reject-JSON");
        T_CHECK(strstr(json, "\"event\":\"reject\"") != NULL, "reject-Event");
        printf("  reject-JSON: %s\n", json);
    }

    /* --- Der Trigger findet den Impact im MIKROFON-Kanal (ADR-39) ------
     * Wichtig: nicht im Radarkanal. Der Schlaegerton haelt dort den
     * Hintergrund dauerhaft hoch, ein Pegelsprung von 20 dB kommt nie
     * zustande. Das Mikrofon hoert den Knack gegen nahezu Stille — genau
     * dafuer ist es im Aufbau da. */
    {
        mock_state_t st; mock_init(&st, &mc);
        const size_t impact = (size_t)(0.400f * fs);   /* Warmlauf abwarten */
        lm_trigger_cfg_t tc; lm_trigger_defaults(&tc, fs);
        lm_trigger_t tr; lm_trigger_init(&tr, &tc);

        float fblk[256];
        int fired = 0; double pos = -1.0;
        const size_t total = impact + (size_t)(0.050f * fs);
        for (size_t done = 0; done < total; ) {
            size_t chunk = total - done;
            if (chunk > 256) chunk = 256;
            T_CHECK(mock_fill_mic(&st, &mc, impact, fblk, chunk) == 0, "mic fill");
            if (lm_trigger_feed(&tr, &tc, fblk, chunk, &pos) == 1) { fired = 1; break; }
            done += chunk;
        }
        T_CHECK(fired == 1, "Trigger erkennt den Impact im Mikrofonkanal");
        if (fired) {
            double err_ms = (pos - (double)impact) / fs * 1000.0;
            printf("  Trigger bei Sample %.0f (Impact %zu), Abweichung %.2f ms\n",
                   pos, impact, err_ms);
            T_CHECK(fabs(err_ms) < 6.0, "Trigger-Position innerhalb 6 ms");
            T_CHECK(err_ms > -1.0, "Trigger nicht VOR dem Impact");
        }

        /* Ohne Knack darf der Trigger nicht ausloesen. */
        mock_cfg_t quiet = mc; quiet.mic_impact_amp = 0.0f;
        mock_state_t q; mock_init(&q, &quiet);
        lm_trigger_t tq; lm_trigger_init(&tq, &tc);
        int spurious = 0;
        for (size_t done = 0; done < total; ) {
            size_t chunk = total - done;
            if (chunk > 256) chunk = 256;
            mock_fill_mic(&q, &quiet, impact, fblk, chunk);
            spurious += lm_trigger_feed(&tq, &tc, fblk, chunk, NULL);
            done += chunk;
        }
        T_CHECK(spurious == 0, "ohne Knack keine Fehlauslösung");
    }

    /* --- Fehlerargumente ---------------------------------------------- */
    {
        mock_state_t st;
        uint16_t b[8];
        T_CHECK(mock_init(NULL, &mc) != 0, "init state NULL");
        T_CHECK(mock_init(&st, NULL) != 0, "init cfg NULL");
        mock_init(&st, &mc);
        T_CHECK(mock_fill(NULL, &mc, 0, b, 8) != 0, "fill state NULL");
        T_CHECK(mock_fill(&st, NULL, 0, b, 8) != 0, "fill cfg NULL");
        T_CHECK(mock_fill(&st, &mc, 0, NULL, 8) != 0, "fill out NULL");
        T_CHECK(mock_fill(&st, &mc, 0, b, 0) == 0, "fill n=0 ist ok");
        mock_cfg_t bad = mc; bad.sample_rate_hz = 0.0f;
        T_CHECK(mock_fill(&st, &bad, 0, b, 8) != 0, "samplerate 0");
        bad = mc; bad.adc_full_scale = 0.0f;
        T_CHECK(mock_fill(&st, &bad, 0, b, 8) != 0, "full scale 0");
        mock_defaults(NULL, fs);            /* darf nicht crashen */
    }

    T_END("test_mock_chain");
}
