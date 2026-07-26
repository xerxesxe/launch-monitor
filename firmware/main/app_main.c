/*
 * app_main.c — Einstiegspunkt: Verdrahtung der vier Tasks.
 *
 * Die eigentliche Logik liegt in components/ und ist host-getestet:
 *   shotdsp  Spektrogramm, Peak-Suche, Schuss-Analyse, Confidence
 *   lmcore   Ringpuffer, Impact-Trigger, JSON, Konsole, Mock-Signal
 * Diese Datei enthält bewusst keine Rechenlogik.
 *
 * TASK-LAYOUT (Core-Pinning, ADR-42): Die Messtasks laufen auf Core 1, alles
 * Netzwerkartige auf Core 0. Sonst kann eine lange Auswertung den WLAN-Stack
 * verhungern lassen (Puffer-Overruns, Disconnects) — und WLAN-TX stört
 * umgekehrt den ADC, weshalb Messen und Senden ohnehin zeitlich getrennt
 * werden.
 *
 * ⚠ NICHT HOST-KOMPILIERBAR (kein ESP-IDF). Nur Syntax-geprüft
 *   (host/tools/syntax_check_firmware.sh). Die Kette Mock -> Ring -> Analyse
 *   -> JSON ist in host/tests/test_mock_chain.c verifiziert.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_app.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "nvs_flash.h"

#include <stdio.h>
#include <stdlib.h>

static const char *TAG = "app";

lm_app_t g_app;
void *g_impact_queue;
void *g_result_queue;
void *g_tune_dsp_queue;
void *g_tune_trig_queue;
void *g_task_handles[LM_TASK_COUNT];
const char *const g_task_names[LM_TASK_COUNT] =
    { "sampler", "trigger", "dsp", "output" };

/* Ringpuffer-Speicher: 8192 uint16_t = 16 KiB, statisch (ADR-14). */
static uint16_t s_ring_mem[LM_RING_SAMPLES];

uint32_t lm_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* Boot-Banner mit genau den Zahlen, mit denen sich die RAM-Rechnung aus
 * docs/entscheidungen.md auf echter Hardware VERIFIZIEREN lässt statt zu
 * schätzen. Dieselbe Zeile gehört später nach WLAN- und BLE-Start. */
static void log_resources(const char *phase)
{
    ESP_LOGI(TAG, "[%s] free=%u min_free=%u largest_internal=%u",
             phase,
             (unsigned)esp_get_free_heap_size(),
             (unsigned)esp_get_minimum_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

void app_main(void)
{
    /* NVS wird von WLAN (Schritt 6) gebraucht; hier schon initialisieren,
     * damit ein korrupter Bereich früh auffällt. */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    esp_chip_info_t chip;
    esp_chip_info(&chip);
    ESP_LOGI(TAG, "launch-monitor %s | %d Core(s), rev %d | mock=%d",
             LM_FW_VERSION, chip.cores, chip.revision, LM_MOCK_ADC);
    log_resources("boot");

    /* Zustand. */
    g_app.debug_mode = 0;
    g_app.mock_requested = 0;
    lm_stats_reset(&g_app.stats);
    if (lm_ring_init(&g_app.ring, s_ring_mem, LM_RING_SAMPLES) != 0) {
        ESP_LOGE(TAG, "Ringpuffer-Init fehlgeschlagen");
        return;
    }

    /* Begrenzte Queues: bei Überlauf wird verworfen und gezählt, nicht
     * gewachsen (sonst frisst der Betrieb ohne PC den Heap). */
    g_impact_queue = xQueueCreate(LM_SHOT_QUEUE_LEN, sizeof(lm_impact_evt_t));
    g_result_queue = xQueueCreate(LM_SHOT_QUEUE_LEN, sizeof(shot_result_t));
    /* Tuning-Queues (ADR-58): 8 Einträge decken auch ein hastig getipptes
     * Set-Stakkato; Überlauf wird auf der Konsole gemeldet, nicht verschluckt. */
    g_tune_dsp_queue  = xQueueCreate(8, sizeof(lm_tune_msg_t));
    g_tune_trig_queue = xQueueCreate(8, sizeof(lm_tune_msg_t));
    if (!g_impact_queue || !g_result_queue ||
        !g_tune_dsp_queue || !g_tune_trig_queue) {
        ESP_LOGE(TAG, "Queue-Anlage fehlgeschlagen");
        return;
    }

    /* Konsole nicht-blockierend, damit output_task nicht an getchar() hängt. */
    setvbuf(stdin, NULL, _IONBF, 0);

    /* Messtasks auf Core 1, Ausgabe/Netzwerk auf Core 0 (ADR-42).
     *
     * sampler_task und dsp_task MÜSSEN auf demselben Kern bleiben — die
     * Barrierefreiheit des Ringpuffers hängt daran (ADR-43/53, ausführlich in
     * lm_ring.h). Wer sie trennt, muss dort zuerst Release-/Acquire-Barrieren
     * einbauen.
     *
     * Rückgabewerte werden geprüft (ADR-56): scheitert eine Anlage (Heap),
     * liefe die Firmware sonst „gebootet" weiter — nur eben ohne DSP- oder
     * Sampler-Task, und das einzige Symptom wäre ewiges Schweigen. Abbruch mit
     * klarer Meldung ist diagnostizierbar, ein stiller Teilstart nicht. */
    struct { TaskFunction_t fn; const char *name; uint32_t stack;
             UBaseType_t prio; BaseType_t core; } tasks[] = {
        { sampler_task, "sampler", 4096, LM_PRIO_SAMPLER, LM_CORE_DSP },
        { trigger_task, "trigger", 4096, LM_PRIO_TRIGGER, LM_CORE_DSP },
        /* dsp_task braucht mehr Stack: shot_analyze arbeitet mit statischen
         * Puffern, aber die Aufrufkette selbst ist tiefer. */
        { dsp_task,     "dsp",     8192, LM_PRIO_DSP,     LM_CORE_DSP },
        { output_task,  "output",  4096, LM_PRIO_OUTPUT,  LM_CORE_NET },
    };
    for (size_t i = 0; i < sizeof(tasks) / sizeof(tasks[0]); ++i) {
        TaskHandle_t h = NULL;
        if (xTaskCreatePinnedToCore(tasks[i].fn, tasks[i].name, tasks[i].stack,
                                    NULL, tasks[i].prio, &h,
                                    tasks[i].core) != pdPASS) {
            ESP_LOGE(TAG, "Task '%s' nicht anlegbar (Heap?) — Abbruch",
                     tasks[i].name);
            abort();
        }
        if (i < LM_TASK_COUNT) g_task_handles[i] = h;
    }

    log_resources("tasks gestartet");

#if LM_MOCK_ADC
    /* Ohne Hardware gibt es keinen echten Impact — nach dem Warmlaufen des
     * Triggers einen Mock-Schuss anstoßen, damit das Akzeptanzkriterium
     * ("MOCK_ADC-Schlag erzeugt korrektes JSON") ohne Eingriff erfüllt wird.
     * Weitere Schüsse per 'mock' auf der Konsole. */
    vTaskDelay(pdMS_TO_TICKS(1500));
    ESP_LOGI(TAG, "MOCK: loese einen Schuss aus");
    g_app.mock_requested = 1;
#endif

    /* app_main darf zurückkehren; die Tasks laufen weiter. Vorher noch eine
     * Ressourcenzeile, nachdem der erste Schuss durch ist. */
    vTaskDelay(pdMS_TO_TICKS(3000));
    log_resources("nach erstem Schuss");
}
