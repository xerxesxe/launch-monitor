/*
 * test_lm_trigger.c — Impact-Trigger-Logik.
 *
 * Spec Abschnitt 9 nennt Fehlauslösungen (Sprechen, Wind) als bekanntes Risiko.
 * Genau deshalb hier: löst ein echter Knack aus, löst leises Rauschen NICHT
 * aus, hält die Entprellung, und läuft der Hintergrund nach dem Impact nicht
 * so weit hoch, dass der nächste Schlag verschluckt wird.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_trigger.h"
#include "test_util.h"

#include <math.h>
#include <stddef.h>

#define FS 16000.0f

static unsigned rs = 4242u;
static float nrand(void)
{
    unsigned x = rs; x ^= x << 13; x ^= x >> 17; x ^= x << 5; rs = x;
    return ((float)x / (float)0xFFFFFFFFu) * 2.0f - 1.0f;
}

/* Rauschen einspeisen, Trigger zählen. */
static int feed_noise(lm_trigger_t *t, const lm_trigger_cfg_t *c,
                      float amp, int n_samples, double *pos)
{
    float blk[256];
    int fired = 0;
    int done = 0;
    while (done < n_samples) {
        int chunk = n_samples - done;
        if (chunk > 256) chunk = 256;      /* exakt n_samples speisen */
        for (int i = 0; i < chunk; ++i) blk[i] = amp * nrand();
        double p;
        if (lm_trigger_feed(t, c, blk, (size_t)chunk, &p) == 1) {
            ++fired;
            if (pos) *pos = p;
        }
        done += chunk;
    }
    return fired;
}

int main(void)
{
    T_BEGIN;

    lm_trigger_cfg_t cfg;
    lm_trigger_defaults(&cfg, FS);
    T_NEAR(cfg.sample_rate_hz, FS, 1e-3, "samplerate uebernommen");
    T_CHECK(cfg.threshold_db > 0.0f, "Schwelle gesetzt");
    T_CHECK(cfg.debounce_ms > 0.0f, "Entprellzeit gesetzt");
    T_CHECK(cfg.block_samples > 0, "Blockgroesse gesetzt");

    lm_trigger_t t;
    T_CHECK(lm_trigger_init(&t, &cfg) == 0, "init ok");
    T_CHECK(lm_trigger_init(NULL, &cfg) != 0, "init NULL-state");
    T_CHECK(lm_trigger_init(&t, NULL) != 0, "init NULL-cfg");

    /* --- 1. Warmlauf: der erste Block darf NICHT auslösen (ADR-33) ----- */
    {
        lm_trigger_init(&t, &cfg);
        float blk[256];
        for (int i = 0; i < 256; ++i) blk[i] = 0.5f * nrand();  /* sofort laut */
        T_CHECK(lm_trigger_feed(&t, &cfg, blk, 256, NULL) == 0,
                "kein Trigger im Warmlauf");
    }

    /* --- 2. Ruhiger Hintergrund loest nicht aus ----------------------- */
    {
        lm_trigger_init(&t, &cfg);
        int fired = feed_noise(&t, &cfg, 0.01f, (int)(FS * 2.0f), NULL);
        T_CHECK(fired == 0, "2 s ruhiges Rauschen -> kein Trigger");
        T_CHECK(lm_trigger_background(&t) > 0.0f, "Hintergrund etabliert");
        T_NEAR(lm_trigger_background(&t), 0.01f / sqrtf(3.0f), 0.004,
               "Hintergrund entspricht dem Rausch-RMS");
    }

    /* --- 3. Echter Knack loest aus ------------------------------------ */
    {
        lm_trigger_init(&t, &cfg);
        feed_noise(&t, &cfg, 0.01f, (int)(FS * 0.5f), NULL);   /* Hintergrund */
        float blk[256];
        for (int i = 0; i < 256; ++i) blk[i] = 0.01f * nrand();
        for (int i = 100; i < 130; ++i) blk[i] = 0.9f * nrand(); /* Knack */
        double pos = -1.0;
        T_CHECK(lm_trigger_feed(&t, &cfg, blk, 256, &pos) == 1, "Knack loest aus");
        T_CHECK(pos > 0.0, "Trigger-Position gemeldet");
        /* Position muss im Bereich des Knacks liegen (Blockraster-Toleranz). */
        double blk_start = FS * 0.5;
        T_CHECK(pos >= blk_start + 64 && pos <= blk_start + 200,
                "Trigger-Position trifft den Knack");

        /* elapsed und pos liegen auf DERSELBEN Zeitachse (ADR-55): ihre
         * Differenz ist der Abstand des Impacts zum Blockende — genau die
         * Groesse, mit der trigger_task die Ring-Position korrigiert. Der
         * Knack beginnt bei Sample 100 von 256, der Abstand muss also
         * zwischen 56 (Knack-Ende) und 156 (Knack-Anfang) Samples liegen. */
        const double elapsed = lm_trigger_elapsed(&t);
        T_NEAR(elapsed, blk_start + 256.0, 0.5, "elapsed == gespeiste Samples");
        const double behind = elapsed - pos;
        T_CHECK(behind >= 56.0 && behind <= 156.0,
                "elapsed - pos = Abstand des Impacts zum Blockende");
    }

    /* --- 4. Entprellung: zweiter Knack direkt danach wird geschluckt --- */
    {
        lm_trigger_init(&t, &cfg);
        feed_noise(&t, &cfg, 0.01f, (int)(FS * 0.5f), NULL);
        float blk[256];
        for (int i = 0; i < 256; ++i) blk[i] = 0.01f * nrand();
        for (int i = 10; i < 40; ++i)   blk[i] = 0.9f * nrand();
        for (int i = 120; i < 150; ++i) blk[i] = 0.9f * nrand();
        int first = lm_trigger_feed(&t, &cfg, blk, 256, NULL);
        T_CHECK(first == 1, "erster Knack loest aus");
        /* Direkt weitere laute Blöcke innerhalb der Sperrzeit */
        int extra = 0;
        for (int b = 0; b < 5; ++b) {
            for (int i = 0; i < 256; ++i) blk[i] = 0.9f * nrand();
            extra += lm_trigger_feed(&t, &cfg, blk, 256, NULL);
        }
        T_CHECK(extra == 0, "waehrend der Sperrzeit kein weiterer Trigger");
    }

    /* --- 5. Nach der Sperrzeit loest ein gleich lauter Schlag wieder aus
     *        (ADR-34: der Impact darf den Hintergrund nicht hochziehen) --- */
    {
        lm_trigger_init(&t, &cfg);
        feed_noise(&t, &cfg, 0.01f, (int)(FS * 0.5f), NULL);
        float blk[256];
        /* Erster Schlag */
        for (int i = 0; i < 256; ++i) blk[i] = 0.01f * nrand();
        for (int i = 100; i < 130; ++i) blk[i] = 0.9f * nrand();
        T_CHECK(lm_trigger_feed(&t, &cfg, blk, 256, NULL) == 1, "Schlag 1");
        /* Sperrzeit ruhig aussitzen */
        feed_noise(&t, &cfg, 0.01f, (int)(FS * (cfg.debounce_ms / 1000.0f + 0.2f)), NULL);
        /* Zweiter, identischer Schlag */
        for (int i = 0; i < 256; ++i) blk[i] = 0.01f * nrand();
        for (int i = 100; i < 130; ++i) blk[i] = 0.9f * nrand();
        T_CHECK(lm_trigger_feed(&t, &cfg, blk, 256, NULL) == 1,
                "Schlag 2 loest nach der Sperrzeit wieder aus");
    }

    /* --- 6. Lauter Dauerpegel loest nur EINMAL aus (Wind/Sprechen) ----- */
    {
        lm_trigger_init(&t, &cfg);
        feed_noise(&t, &cfg, 0.01f, (int)(FS * 0.5f), NULL);
        /* 3 s durchgehend laut: der Hintergrund zieht nach, danach ist Ruhe. */
        int fired = feed_noise(&t, &cfg, 0.5f, (int)(FS * 3.0f), NULL);
        T_CHECK(fired == 1,
                "Dauerpegel loest genau EINMAL aus (Re-Arm, ADR-35)");
    }

    /* --- 7. Schwellenwirkung: hoehere Schwelle -> weniger Trigger ------ */
    {
        lm_trigger_cfg_t lax = cfg;  lax.threshold_db = 6.0f;
        lm_trigger_cfg_t strict = cfg; strict.threshold_db = 40.0f;
        lm_trigger_t a, b;
        lm_trigger_init(&a, &lax); lm_trigger_init(&b, &strict);
        rs = 777u; feed_noise(&a, &lax, 0.01f, (int)(FS * 0.5f), NULL);
        rs = 777u; feed_noise(&b, &strict, 0.01f, (int)(FS * 0.5f), NULL);
        float blk[256];
        rs = 999u;
        for (int i = 0; i < 256; ++i) blk[i] = 0.01f * nrand();
        for (int i = 100; i < 130; ++i) blk[i] = 0.08f * nrand();  /* mittlerer Puls */
        rs = 999u;
        int fa = lm_trigger_feed(&a, &lax, blk, 256, NULL);
        for (int i = 0; i < 256; ++i) blk[i] = 0.01f * nrand();
        for (int i = 100; i < 130; ++i) blk[i] = 0.08f * nrand();
        int fb = lm_trigger_feed(&b, &strict, blk, 256, NULL);
        T_CHECK(fa == 1, "6 dB Schwelle: mittlerer Puls loest aus");
        T_CHECK(fb == 0, "40 dB Schwelle: derselbe Puls loest nicht aus");
    }

    /* --- 8. Fehlerargumente ------------------------------------------- */
    {
        lm_trigger_init(&t, &cfg);
        float blk[8] = {0};
        T_CHECK(lm_trigger_feed(NULL, &cfg, blk, 8, NULL) < 0, "state NULL");
        T_CHECK(lm_trigger_feed(&t, NULL, blk, 8, NULL) < 0, "cfg NULL");
        T_CHECK(lm_trigger_feed(&t, &cfg, NULL, 8, NULL) < 0, "samples NULL");
        T_CHECK(lm_trigger_feed(&t, &cfg, blk, 0, NULL) == 0, "n=0 ist ok");
        lm_trigger_cfg_t bad = cfg; bad.sample_rate_hz = 0.0f;
        T_CHECK(lm_trigger_feed(&t, &bad, blk, 8, NULL) < 0, "samplerate 0");
        lm_trigger_cfg_t bad2 = cfg; bad2.block_samples = 0;
        T_CHECK(lm_trigger_feed(&t, &bad2, blk, 8, NULL) < 0, "block_samples 0");
    }

    /* --- 9. Stille erzeugt keine NaN ---------------------------------- */
    {
        lm_trigger_init(&t, &cfg);
        float zero[256] = {0};
        int fired = 0;
        for (int b = 0; b < 50; ++b) fired += lm_trigger_feed(&t, &cfg, zero, 256, NULL);
        T_CHECK(fired == 0, "absolute Stille loest nicht aus");
        T_CHECK(!isnan(lm_trigger_background(&t)), "Hintergrund ist kein NaN");
        T_CHECK(lm_trigger_background(&t) >= 0.0f, "Hintergrund nicht negativ");
    }

    T_END("test_lm_trigger");
}
