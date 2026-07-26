/*
 * trigger_task.c — Impact-Erkennung aus dem I2S-Mikrofon.
 *
 * Die Erkennungslogik selbst steckt in components/lmcore/lm_trigger.c und ist
 * host-getestet (Warmlauf, Entprellung, Re-Arm gegen Dauerpegel). Hier bleibt
 * nur: I2S lesen, normieren, weitergeben.
 *
 * ZEITBEZUG (ADR-40): Der Trigger arbeitet im MIKROFON-Takt (16 kHz), der Ring
 * im ADC-Takt (40 kHz), und beide laufen auf unabhängigen Clocks. Die
 * Impact-Position im Ring wird deshalb aus dem AKTUELLEN Ring-Stand abgeleitet,
 * korrigiert um die bekannte Verarbeitungslatenz. Der Restfehler ist
 * Trigger-Jitter und die wichtigste offene Größe fürs Bring-up — deshalb wird
 * er als Konstante geführt und nicht versteckt.
 *
 * ⚠ NICHT HOST-KOMPILIERBAR (kein ESP-IDF). Nur Syntax-geprüft.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_app.h"
#include "mock_signal.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"

#if !LM_MOCK_ADC
#include "driver/i2s_std.h"
#endif

static const char *TAG = "trigger";

#define MIC_BLOCK 256

/* Restlatenz zwischen physischem Impact und dem letzten Sample des Blocks,
 * in dem er erkannt wurde: Schalllaufzeit zum Mikrofon (~1 m ≈ 3 ms weniger,
 * Mikro sitzt nah am Ball) plus I2S-DMA-Pufferung. NICHT mehr enthalten ist
 * die Position des Impacts IM Block — die liefert lm_trigger_feed exakt und
 * wird unten herausgerechnet (ADR-55; vorher steckte sie pauschal in diesem
 * Wert, mit bis zu 16 ms Fehler). TUNING am Aufbau: wenn `club_frames` von
 * Schlag zu Schlag schwankt, zuerst hier ansetzen. */
#define TRIGGER_LATENCY_MS   2.0f

#if LM_MOCK_ADC
extern mock_cfg_t g_mock_cfg;
extern size_t     g_mock_impact_pos;
#endif

/* Laufzeit-Tuning uebernehmen (ADR-58): zwischen zwei Bloecken, nie waehrend
 * lm_trigger_feed. Wird von beiden Betriebsarten aufgerufen. */
static void drain_tune(lm_trigger_cfg_t *cfg)
{
    lm_tune_msg_t m;
    while (xQueueReceive((QueueHandle_t)g_tune_trig_queue, &m, 0) == pdTRUE) {
        const int rc = lm_tune_apply_trigger(cfg, m.idx, m.value);
        const lm_tune_param_t *p = lm_tune_param(m.idx);
        if (rc == 0)
            ESP_LOGI(TAG, "tune: %s = %g", p ? p->name : "?", (double)m.value);
        else
            ESP_LOGW(TAG, "tune: %s = %g abgelehnt (rc=%d)",
                     p ? p->name : "?", (double)m.value, rc);
    }
}

/* Aus dem Mikrofon-Trigger die Impact-Position im ADC-Ring bestimmen.
 *
 * behind_mic: Mikrofon-Samples zwischen Impact und dem Ende der gerade
 * verarbeiteten Daten (lm_trigger_elapsed - trigger_pos). Das Blockende ist
 * "jetzt" (der Ring-Stand wird direkt nach dem Feed gelesen); der Impact liegt
 * also behind_mic Mikrofon-Takte plus die feste Restlatenz zurueck. */
static size_t impact_pos_in_ring(double behind_mic)
{
    const size_t now = lm_ring_total(&g_app.ring);
    const double back_ms = (double)TRIGGER_LATENCY_MS
        + behind_mic * 1000.0 / (double)LM_I2S_SAMPLE_RATE_HZ;
    const size_t back =
        (size_t)(back_ms / 1000.0 * (double)LM_ADC_SAMPLE_RATE_HZ);
    return (now > back) ? (now - back) : 0;
}

void trigger_task(void *arg)
{
    (void)arg;

    lm_trigger_cfg_t cfg;
    lm_trigger_defaults(&cfg, (float)LM_I2S_SAMPLE_RATE_HZ);
    lm_trigger_t trig;
    lm_trigger_init(&trig, &cfg);

    static float fblk[MIC_BLOCK];

#if LM_MOCK_ADC
    /* Im Mock-Betrieb liefert dieselbe Signalquelle den Mikrofonkanal. Der
     * Impact ist damit exakt bekannt — ideal, um die Kette ohne
     * Jitter-Einfluss zu pruefen.
     *
     * WICHTIG: eigene cfg-Kopie mit der MIKROFON-Rate. g_mock_cfg traegt die
     * ADC-Rate (40 kHz); mock_fill_mic leitet daraus die Zeit pro Sample ab.
     * Mit der falschen Rate wuerde der Klick 7,5 statt 3 ms dauern und die
     * Trigger-Position entsprechend verschmieren — der Strom hier wird mit
     * LM_I2S_SAMPLE_RATE_HZ konsumiert. */
    mock_cfg_t mic_cfg = g_mock_cfg;
    mic_cfg.sample_rate_hz = (float)LM_I2S_SAMPLE_RATE_HZ;
    mock_state_t mic;
    mock_init(&mic, &mic_cfg);
    const TickType_t period = pdMS_TO_TICKS((MIC_BLOCK * 1000) / LM_I2S_SAMPLE_RATE_HZ);
    ESP_LOGI(TAG, "MOCK: Mikrofonkanal aus mock_signal");

    for (;;) {
        drain_tune(&cfg);

        /* Impact-Position in Mikrofon-Samples umrechnen. */
        size_t mic_impact = (size_t)-1;
        if (g_mock_impact_pos != (size_t)-1) {
            const double ratio = (double)LM_I2S_SAMPLE_RATE_HZ
                               / (double)LM_ADC_SAMPLE_RATE_HZ;
            /* Beide Kanaele starten gemeinsam, also skaliert die Position. */
            mic_impact = (size_t)((double)g_mock_impact_pos * ratio);
        }
        mock_fill_mic(&mic, &mic_cfg, mic_impact, fblk, MIC_BLOCK);

        double pos = 0.0;
        if (lm_trigger_feed(&trig, &cfg, fblk, MIC_BLOCK, &pos) == 1) {
            const double behind = lm_trigger_elapsed(&trig) - pos;
            lm_impact_evt_t evt = { impact_pos_in_ring(behind), lm_now_ms() };
            ++g_app.stats.triggers;
            if (xQueueSend((QueueHandle_t)g_impact_queue, &evt, 0) != pdTRUE)
                ++g_app.stats.queue_dropped;
        }
        vTaskDelay(period > 0 ? period : 1);
    }
#else
    /* --- Hardware: INMP441 an I2S ------------------------------------- */
    i2s_chan_handle_t rx = NULL;
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO,
                                                            I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, NULL, &rx));

    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(LM_I2S_SAMPLE_RATE_HZ),
        /* INMP441 liefert 24 bit linksbündig in 32-bit-Slots, L/R auf GND
         * bedeutet linker Kanal -> Mono. */
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                        I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = LM_PIN_I2S_SCK,
            .ws   = LM_PIN_I2S_WS,
            .dout = I2S_GPIO_UNUSED,
            .din  = LM_PIN_I2S_SD,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(rx));
    ESP_LOGI(TAG, "I2S laeuft: WS=%d SCK=%d SD=%d, %d Hz",
             LM_PIN_I2S_WS, LM_PIN_I2S_SCK, LM_PIN_I2S_SD, LM_I2S_SAMPLE_RATE_HZ);

    static int32_t raw[MIC_BLOCK];
    for (;;) {
        drain_tune(&cfg);

        size_t got = 0;
        /* ⚠ Der Timeout-Parameter ist MILLISEKUNDEN, keine Ticks (so heisst er
         * auch: timeout_ms). portMAX_DELAY liefe in der internen
         * pdMS_TO_TICKS-Umrechnung ueber (~71 min statt unendlich). 1000 ms
         * reichen: bei 16 kHz kommt ein 256er-Block alle 16 ms; ein Timeout
         * hier heisst, das I2S ist tot, und dann ist continue richtig. */
        if (i2s_channel_read(rx, raw, sizeof(raw), &got, 1000) != ESP_OK)
            continue;
        const size_t n = got / sizeof(int32_t);
        for (size_t i = 0; i < n; ++i) {
            /* 24 bit linksbündig -> auf +-1 normieren. */
            const int32_t v = raw[i] >> 8;
            fblk[i] = (float)v / 8388608.0f;   /* 2^23 */
        }

        double pos = 0.0;
        if (lm_trigger_feed(&trig, &cfg, fblk, n, &pos) == 1) {
            /* pos herausrechnen (ADR-55): Der Impact kann irgendwo im Block
             * liegen; vom Blockende aus geschaetzt waeren das bis zu 16 ms
             * Jitter — mehr als der gesamte Rand des Schlaegerfensters. */
            const double behind = lm_trigger_elapsed(&trig) - pos;
            lm_impact_evt_t evt = { impact_pos_in_ring(behind), lm_now_ms() };
            ++g_app.stats.triggers;
            if (xQueueSend((QueueHandle_t)g_impact_queue, &evt, 0) != pdTRUE)
                ++g_app.stats.queue_dropped;
        }
    }
#endif
}
