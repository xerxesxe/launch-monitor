/*
 * dsp_task.c — Snapshot einfrieren und auswerten.
 *
 * Ablauf pro Impact:
 *   1. warten, bis das Nachlauffenster vollständig im Ring steht
 *   2. Snapshot KOPIEREN (echtes memcpy, kein Zeigertrick — der Sampler
 *      schreibt weiter)
 *   3. shot_analyze() aufrufen (allokationsfrei, statische Scratch-Puffer)
 *   4. Ergebnis in die Ausgabe-Queue
 *
 * DEADLINE (ADR-41): Der Ring fasst 204,8 ms, das Analysefenster 160 ms. Nach
 * dem Trigger müssen erst +80 ms Nachlauf einlaufen, dann bleiben ~44,8 ms, um
 * zu kopieren. lm_ring_snapshot() prüft das und meldet einen Fehler, statt
 * stillen Datenmüll zu liefern — verpasste Fenster werden gezählt
 * (snapshot_missed) und sind damit am Aufbau diagnostizierbar.
 *
 * ⚠ NICHT HOST-KOMPILIERBAR (kein ESP-IDF). Nur Syntax-geprüft. Die
 *   Kette selbst ist in host/tests/test_mock_chain.c verifiziert.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_app.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "dsp";

/* Statische Arbeitspuffer — kein Heap im Messpfad (ADR-14). */
SG_SCRATCH_DEFINE(s_sg, LM_FFT_SIZE, LM_SG_MAX_FRAMES);
SHOT_SCRATCH_DEFINE(s_shot, &s_sg, LM_FFT_SIZE, LM_SG_MAX_FRAMES);

/* Genau das Analysefenster, nicht der ganze Ring (ADR-54): 6400 statt 8192
 * Floats. Der Ring ist absichtlich größer als das Fenster — das ist die
 * Kopier-Reserve aus ADR-41 und kein Grund, den Snapshot mitzuvergrößern. */
static float s_snapshot[LM_WINDOW_SAMPLES];
_Static_assert(LM_WINDOW_SAMPLES <= LM_RING_SAMPLES,
               "Analysefenster passt nicht in den Ringpuffer (ADR-41)");

static shot_config_t s_cfg;

void dsp_task(void *arg)
{
    (void)arg;

    if (sg_init(&s_sg) != 0) {
        ESP_LOGE(TAG, "sg_init fehlgeschlagen — DSP-Task beendet");
        vTaskDelete(NULL);
        return;
    }
    shot_config_defaults(&s_cfg);

    /* Aus denselben Makros wie die Puffergröße — nicht per Float nachgerechnet,
     * sonst können Puffer und Fenster auseinanderlaufen. */
    const size_t pre  = (size_t)LM_WINDOW_PRE_SAMPLES;
    const size_t post = (size_t)LM_WINDOW_POST_SAMPLES;

    ESP_LOGI(TAG, "bereit: Fenster %u+%u Samples (%d+%d ms)",
             (unsigned)pre, (unsigned)post, LM_WINDOW_PRE_MS, LM_WINDOW_POST_MS);

    for (;;) {
        lm_impact_evt_t evt;
        if (xQueueReceive((QueueHandle_t)g_impact_queue, &evt, portMAX_DELAY) != pdTRUE)
            continue;

        /* Laufzeit-Tuning uebernehmen (ADR-58) — VOR der Auswertung, nie
         * waehrenddessen: die Config muss ueber einen shot_analyze-Lauf
         * konstant sein. lm_tune_apply_shot validiert (Grenzen, Fenster,
         * Frame-Budget) und laesst die Config bei Ablehnung unveraendert. */
        {
            lm_tune_msg_t m;
            while (xQueueReceive((QueueHandle_t)g_tune_dsp_queue, &m, 0)
                   == pdTRUE) {
                const int rc = lm_tune_apply_shot(&s_cfg, m.idx, m.value);
                const lm_tune_param_t *p = lm_tune_param(m.idx);
                if (rc == 0)
                    ESP_LOGI(TAG, "tune: %s = %g", p ? p->name : "?",
                             (double)m.value);
                else
                    ESP_LOGW(TAG, "tune: %s = %g abgelehnt (rc=%d, Config "
                                  "unveraendert)", p ? p->name : "?",
                             (double)m.value, rc);
            }
        }

        /* 1. Auf den Nachlauf warten. Kurze Schlafintervalle, damit die
         *    Kopier-Deadline (ADR-41) nicht durch groben Tick verschenkt wird. */
        const size_t need = evt.impact_pos + post;
        int waited_ms = 0;
        while (lm_ring_total(&g_app.ring) < need && waited_ms < 500) {
            vTaskDelay(pdMS_TO_TICKS(2));
            waited_ms += 2;
        }

        /* 2. Snapshot kopieren. Schlägt fehl, wenn der Sampler das Fenster
         *    überholt hat — dann ist die Messung verloren, aber NICHT falsch. */
        const int64_t t0 = esp_timer_get_time();
        size_t idx = 0;
        if (lm_ring_snapshot(&g_app.ring, evt.impact_pos, pre, post,
                             (float)(1 << LM_ADC_BITS),
                             s_snapshot, LM_WINDOW_SAMPLES, &idx) != 0) {
            ++g_app.stats.snapshot_missed;
            ESP_LOGW(TAG, "Fenster verpasst (Impact %u, Ring %u) — "
                          "Auswertung zu langsam?",
                     (unsigned)evt.impact_pos,
                     (unsigned)lm_ring_total(&g_app.ring));
            continue;
        }

        /* 3. Auswerten. */
        shot_result_t r;
        const int rc = shot_analyze(s_snapshot, pre + post, idx, &s_cfg,
                                    &s_shot, &r);
        const int64_t dt_us = esp_timer_get_time() - t0;

        if (rc != 0) {
            ++g_app.stats.snapshot_missed;
            ESP_LOGW(TAG, "shot_analyze rc=%d", rc);
            continue;
        }
        lm_stats_count(&g_app.stats, &r);

        /* Auswertungsdauer in die Stats (ADR-59) — die Deadline-Frage aus
         * ADR-41 beantwortet sich damit per `stats` statt per Debug-Log. */
        g_app.stats.analyze_last_us = (uint32_t)dt_us;
        if ((uint32_t)dt_us > g_app.stats.analyze_max_us)
            g_app.stats.analyze_max_us = (uint32_t)dt_us;

        if (g_app.debug_mode)
            ESP_LOGI(TAG, "Auswertung %lld us, valid=%d, reject=%s",
                     dt_us, r.valid, shot_reject_str(r.reject));

        /* 4. Weitergeben. Volle Queue heißt verwerfen und zaehlen — nicht
         *    blockieren (der DSP-Task darf den naechsten Schuss nicht
         *    aufhalten) und nicht wachsen lassen. */
        if (xQueueSend((QueueHandle_t)g_result_queue, &r, 0) != pdTRUE)
            ++g_app.stats.queue_dropped;
    }
}
