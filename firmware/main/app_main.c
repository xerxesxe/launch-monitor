/*
 * app_main.c — Einstiegspunkt der Launch-Monitor-Firmware (Skelett).
 *
 * Task-Architektur (Bring-up in Schritt 4-6):
 *
 *   sampler_task   Core 1, Prio 20  ADC-DMA (adc_continuous) -> Ringpuffer.
 *                                   Mit LM_MOCK_ADC=1: Playback einer
 *                                   eingebetteten Testsequenz.
 *   trigger_task   Core 1, Prio 19  I2S-MEMS lesen, gleitendes RMS,
 *                                   Impact-Trigger + Entprellung.
 *   dsp_task       Core 1, Prio 10  Snapshot KOPIEREN, shot_analyze(),
 *                                   Ergebnis in die Queue.
 *   output_task    Core 0, Prio  5  Serial-JSON / MQTT / BLE.
 *
 * WICHTIG für Schritt 4 (aus dem Review):
 *  - Der Snapshot muss ein echtes memcpy sein, kein Zeigertrick. Der Ring
 *    fasst 204,8 ms, das Analysefenster 160 ms — nach dem Trigger bleiben
 *    ~44,8 ms, um zu kopieren, bevor der Sampler die Daten überschreibt.
 *  - Der DSP-Pfad ist allokationsfrei (ADR-14): sg_init() einmal beim Start,
 *    danach kein malloc. Die Scratch-Puffer sind statisch (s. u.).
 *  - Messen und Senden zeitlich trennen (WLAN-TX stört den ADC): erst
 *    auswerten, dann publizieren. Messtasks auf Core 1, Netzwerk auf Core 0.
 *  - Die Shot-Queue ist begrenzt (LM_SHOT_QUEUE_LEN) mit expliziter
 *    Drop-Politik — sonst frisst sie im Betrieb ohne PC den Heap.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "config.h"
#include "shot_analyzer.h"
#include "spectrogram.h"

/* IDF-Header kommen beim Bring-up (Schritt 4):
 *   #include "freertos/FreeRTOS.h"   #include "freertos/task.h"
 *   #include "freertos/queue.h"      #include "esp_log.h"
 *   #include "esp_chip_info.h"       #include "esp_heap_caps.h"
 *   #include "esp_timer.h"           #include "nvs_flash.h"
 */

/* Statische Arbeitspuffer — kein Heap im Messpfad (ADR-14).
 * Gesamtbedarf ca. 80 KiB, gemessen gegen ~137-243 KiB freien Heap. */
SG_SCRATCH_DEFINE(g_sg_scratch, LM_FFT_SIZE, LM_SG_MAX_FRAMES);
SHOT_SCRATCH_DEFINE(g_shot_scratch, &g_sg_scratch, LM_FFT_SIZE, LM_SG_MAX_FRAMES);

/* Ringpuffer und Snapshot. uint16_t für den Ring (12-bit-ADC-Rohwerte),
 * float für den Snapshot, weil shot_analyze() float erwartet. */
static uint16_t g_ring[LM_RING_SAMPLES];
static float    g_snapshot[LM_RING_SAMPLES];

static shot_config_t g_cfg;

void app_main(void)
{
    /* 1. Konfiguration: Defaults kommen aus shot_tuning.h — dieselbe Quelle,
     *    gegen die die Host-Tests laufen (ADR-8). */
    shot_config_defaults(&g_cfg);

    /* 2. Spektrogramm-Scratch einmalig initialisieren (Hann + Twiddles).
     *    Ohne das schlägt jedes sg_compute() fehl. */
    if (sg_init(&g_sg_scratch) != 0) {
        /* ESP_LOGE(TAG, "sg_init fehlgeschlagen"); */
        return;
    }

    /* 3. TODO Schritt 4 — Boot-Banner. Genau diese Zahlen brauchen wir, um die
     *    RAM-Rechnung auf echter Hardware zu VERIFIZIEREN statt zu schätzen,
     *    und um die Fragmentierung über viele Schläge zu beobachten:
     *
     *    ESP_LOGI(TAG, "rev=%d cpu=%d MHz free=%u min_free=%u largest=%u",
     *             chip.revision, ets_get_cpu_frequency(),
     *             esp_get_free_heap_size(), esp_get_minimum_free_heap_size(),
     *             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
     *
     *    Dieselbe Zeile nach WLAN-Start, nach BLE-Start und nach dem ersten
     *    shot_analyze().
     */

    /* 4. TODO Schritt 4: Queues + Tasks
     *      g_shot_queue = xQueueCreate(LM_SHOT_QUEUE_LEN, sizeof(shot_result_t));
     *      xTaskCreatePinnedToCore(sampler_task, "sampler", 4096, NULL,
     *                              LM_PRIO_SAMPLER, NULL, LM_CORE_DSP);
     *      ... trigger_task, dsp_task (LM_CORE_DSP), output_task (LM_CORE_NET)
     *
     * 5. TODO Schritt 4: LM_MOCK_ADC -> eingebettete Testsequenz abspielen,
     *    einen Schuss auswerten, JSON auf Serial ausgeben.
     */

    (void)g_ring;
    (void)g_snapshot;
    (void)g_shot_scratch;
}
