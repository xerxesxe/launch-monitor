/*
 * sampler.c — ADC-Erfassung in den Ringpuffer.
 *
 * Zwei Betriebsarten, identische Struktur:
 *   LM_MOCK_ADC=0  adc_continuous (DMA) liest GPIO1 mit 40 kHz
 *   LM_MOCK_ADC=1  mock_signal erzeugt denselben Datenstrom prozedural
 *
 * ⚠ NICHT HOST-KOMPILIERBAR. Dieser Datei fehlt hier ESP-IDF, sie ist also
 *   nur syntaktisch geprüft (host/tools/syntax_check_firmware.sh), nicht gegen
 *   die echte IDF-API. Die Logik, die etwas rechnet, liegt bewusst in
 *   components/lmcore und ist dort getestet.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_app.h"
#include "mock_signal.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#if !LM_MOCK_ADC
#include "esp_adc/adc_continuous.h"
#endif

static const char *TAG = "sampler";

/* Blockgröße: 256 Samples = 6,4 ms bei 40 kHz. Klein genug, dass der
 * Ringpuffer feinkörnig gefüllt wird, groß genug für effizientes DMA. */
#define SAMPLER_BLOCK 256

#if LM_MOCK_ADC
/* ---------------------------------------------------------------- MOCK ----
 * Erzeugt endlos Hintergrundsignal und auf Anforderung einen Schuss. Der
 * Impact wird dabei so gelegt, dass trigger_task ihn im Mikrofonkanal findet
 * (mock_signal liefert beide Kanäle aus demselben Modell).
 */
mock_cfg_t   g_mock_cfg;
mock_state_t g_mock_radar;
size_t       g_mock_impact_pos;      /* Ring-Position des naechsten Impacts */
int          g_mock_shot_active;

void sampler_task(void *arg)
{
    (void)arg;
    mock_defaults(&g_mock_cfg, (float)LM_ADC_SAMPLE_RATE_HZ);
    mock_init(&g_mock_radar, &g_mock_cfg);

    /* Ohne aktiven Schuss liegt der Impact weit in der Zukunft — dadurch
     * erzeugt mock_fill() nur Rauschen (Schläger/Ball sind zeitlich nicht
     * aktiv). Das ist der Ruhezustand. */
    g_mock_impact_pos = (size_t)-1;
    g_mock_shot_active = 0;

    static uint16_t blk[SAMPLER_BLOCK];

    /* Pacing: 256 Samples @ 40 kHz sind 6,4 ms — KEIN ganzes Tick-Vielfaches.
     * Die naive Integer-Division ((256*1000)/40000 = 6) lief 6,7 % zu schnell;
     * fuer ein Frequenzmessgeraet hiesse das 6,7 % Skalenfehler im Mock.
     * Stattdessen ein Zehntel-ms-Fehlerakkumulator mit vTaskDelayUntil:
     * die Tick-Folge 6,6,7,6,7 ergibt exakt 32 ms pro 5 Bloecke. */
    TickType_t last_wake = xTaskGetTickCount();
    uint32_t acc_tenth_ms = 0;
    const uint32_t block_tenth_ms =
        (uint32_t)((uint64_t)SAMPLER_BLOCK * 10000u / LM_ADC_SAMPLE_RATE_HZ);

    ESP_LOGI(TAG, "MOCK_ADC aktiv: kein Radar noetig, 'mock' auf der Konsole "
                  "loest einen Schuss aus");

    for (;;) {
        /* Konsole hat einen Schuss angefordert: Impact eine halbe Fensterlänge
         * in die Zukunft legen, damit der Vorlauf (Schlägerchirp) noch in den
         * Ring passt. */
        if (g_app.mock_requested && !g_mock_shot_active) {
            g_app.mock_requested = 0;
            g_mock_shot_active = 1;
            g_mock_impact_pos = lm_ring_total(&g_app.ring)
                + (size_t)(LM_WINDOW_PRE_MS / 1000.0f * LM_ADC_SAMPLE_RATE_HZ);
            ESP_LOGI(TAG, "Mock-Schuss: Impact bei Sample %u",
                     (unsigned)g_mock_impact_pos);
        }

        mock_fill(&g_mock_radar, &g_mock_cfg, g_mock_impact_pos, blk, SAMPLER_BLOCK);
        lm_ring_write(&g_app.ring, blk, SAMPLER_BLOCK);

        /* Schuss ist durchgelaufen, wenn das Nachlauffenster komplett ist. */
        if (g_mock_shot_active && g_mock_impact_pos != (size_t)-1 &&
            lm_ring_total(&g_app.ring) >
            g_mock_impact_pos + (size_t)(LM_WINDOW_POST_MS / 1000.0f
                                         * LM_ADC_SAMPLE_RATE_HZ)) {
            g_mock_shot_active = 0;
            g_mock_impact_pos = (size_t)-1;
        }

        acc_tenth_ms += block_tenth_ms;
        TickType_t d = pdMS_TO_TICKS(acc_tenth_ms / 10u);
        acc_tenth_ms %= 10u;
        vTaskDelayUntil(&last_wake, d > 0 ? d : 1);
    }
}

#else
/* ------------------------------------------------------------- HARDWARE ---
 * adc_continuous liegt seit IDF v5 in `esp_adc`, nicht mehr in `driver`.
 * ADC2 ist auf dem S3 laut Errata ADC-183 fuer den Digitalcontroller defekt —
 * GPIO1 (ADC1_CH0) ist deshalb Pflicht, nicht Geschmack.
 */
static adc_continuous_handle_t s_adc;

static void adc_init(void)
{
    adc_continuous_handle_cfg_t hcfg = {
        /* Reserve fuer mehrere Bloecke, damit ein kurz blockierter Task keine
         * Samples verliert. */
        .max_store_buf_size = SAMPLER_BLOCK * SOC_ADC_DIGI_RESULT_BYTES * 8,
        .conv_frame_size    = SAMPLER_BLOCK * SOC_ADC_DIGI_RESULT_BYTES,
    };
    ESP_ERROR_CHECK(adc_continuous_new_handle(&hcfg, &s_adc));

    adc_digi_pattern_config_t pattern = {
        .atten     = ADC_ATTEN_DB_12,       /* nutzbar bis ~2900 mV */
        .channel   = ADC_CHANNEL_0,         /* GPIO1 */
        .unit      = ADC_UNIT_1,
        .bit_width = ADC_BITWIDTH_12,
    };
    adc_continuous_config_t dcfg = {
        .sample_freq_hz = LM_ADC_SAMPLE_RATE_HZ,
        .conv_mode      = ADC_CONV_SINGLE_UNIT_1,
        .format         = ADC_DIGI_OUTPUT_FORMAT_TYPE2,
        .pattern_num    = 1,
        .adc_pattern    = &pattern,
    };
    ESP_ERROR_CHECK(adc_continuous_config(s_adc, &dcfg));
    ESP_ERROR_CHECK(adc_continuous_start(s_adc));
    ESP_LOGI(TAG, "adc_continuous laeuft: GPIO%d, %d Hz, 12 bit",
             LM_PIN_ADC_RADAR, LM_ADC_SAMPLE_RATE_HZ);
}

void sampler_task(void *arg)
{
    (void)arg;
    adc_init();

    static uint8_t raw[SAMPLER_BLOCK * SOC_ADC_DIGI_RESULT_BYTES];
    static uint16_t codes[SAMPLER_BLOCK];

    for (;;) {
        uint32_t got = 0;
        /* ADC_MAX_DELAY, nicht portMAX_DELAY: der Parameter ist timeout_ms,
         * und ADC_MAX_DELAY ist der dokumentierte Sonderwert fuer "unbegrenzt".
         * portMAX_DELAY hat zufaellig denselben Zahlenwert — sich darauf zu
         * verlassen hiesse, auf ein Implementierungsdetail zu bauen. */
        const esp_err_t err = adc_continuous_read(s_adc, raw, sizeof(raw),
                                                  &got, ADC_MAX_DELAY);
        if (err != ESP_OK || got == 0) continue;

        size_t n = 0;
        for (uint32_t off = 0; off + SOC_ADC_DIGI_RESULT_BYTES <= got;
             off += SOC_ADC_DIGI_RESULT_BYTES) {
            const adc_digi_output_data_t *p =
                (const adc_digi_output_data_t *)&raw[off];
            /* Nur unser Kanal — bei pattern_num=1 sollte nichts anderes
             * kommen, aber ein fremder Kanal im Strom wuerde die Zeitachse
             * verschieben und die Messung still verfaelschen. */
            if (p->type2.channel != ADC_CHANNEL_0) continue;
            codes[n++] = (uint16_t)p->type2.data;
        }
        if (n) lm_ring_write(&g_app.ring, codes, n);
    }
}
#endif /* LM_MOCK_ADC */
