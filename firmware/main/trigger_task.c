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

/* Latenz zwischen physischem Impact und dem Moment, in dem lm_trigger ihn
 * meldet: ein halber I2S-Block (Pufferung) plus ein halber RMS-Sub-Block
 * (Erkennungsraster). In ADC-Samples umgerechnet. TUNING am Aufbau. */
#define TRIGGER_LATENCY_MS   4.0f

#if LM_MOCK_ADC
extern mock_cfg_t g_mock_cfg;
extern size_t     g_mock_impact_pos;
#endif

/* Aus dem Mikrofon-Trigger die Impact-Position im ADC-Ring bestimmen. */
static size_t impact_pos_in_ring(void)
{
    const size_t now = lm_ring_total(&g_app.ring);
    const size_t back = (size_t)(TRIGGER_LATENCY_MS / 1000.0f
                                 * (float)LM_ADC_SAMPLE_RATE_HZ);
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
     * Jitter-Einfluss zu pruefen. */
    mock_state_t mic;
    mock_init(&mic, &g_mock_cfg);
    const TickType_t period = pdMS_TO_TICKS((MIC_BLOCK * 1000) / LM_I2S_SAMPLE_RATE_HZ);
    ESP_LOGI(TAG, "MOCK: Mikrofonkanal aus mock_signal");

    for (;;) {
        /* Impact-Position in Mikrofon-Samples umrechnen. */
        size_t mic_impact = (size_t)-1;
        if (g_mock_impact_pos != (size_t)-1) {
            const double ratio = (double)LM_I2S_SAMPLE_RATE_HZ
                               / (double)LM_ADC_SAMPLE_RATE_HZ;
            /* Beide Kanaele starten gemeinsam, also skaliert die Position. */
            mic_impact = (size_t)((double)g_mock_impact_pos * ratio);
        }
        mock_fill_mic(&mic, &g_mock_cfg, mic_impact, fblk, MIC_BLOCK);

        double pos = 0.0;
        if (lm_trigger_feed(&trig, &cfg, fblk, MIC_BLOCK, &pos) == 1) {
            lm_impact_evt_t evt = { impact_pos_in_ring(), lm_now_ms() };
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
        size_t got = 0;
        if (i2s_channel_read(rx, raw, sizeof(raw), &got, portMAX_DELAY) != ESP_OK)
            continue;
        const size_t n = got / sizeof(int32_t);
        for (size_t i = 0; i < n; ++i) {
            /* 24 bit linksbündig -> auf +-1 normieren. */
            const int32_t v = raw[i] >> 8;
            fblk[i] = (float)v / 8388608.0f;   /* 2^23 */
        }

        double pos = 0.0;
        if (lm_trigger_feed(&trig, &cfg, fblk, n, &pos) == 1) {
            lm_impact_evt_t evt = { impact_pos_in_ring(), lm_now_ms() };
            ++g_app.stats.triggers;
            if (xQueueSend((QueueHandle_t)g_impact_queue, &evt, 0) != pdTRUE)
                ++g_app.stats.queue_dropped;
        }
    }
#endif
}
