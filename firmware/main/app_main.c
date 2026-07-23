/*
 * app_main.c — Einstiegspunkt der Launch-Monitor-Firmware (Skelett).
 *
 * Task-Architektur (Übergabe Abschnitt 6), Bring-up in Schritt 4–6:
 *
 *   sampler_task   (Prio hoch)   ADC-DMA (adc_continuous) -> Ringpuffer.
 *                                Mit LM_MOCK_ADC=1: Playback einer
 *                                eingebetteten Testsequenz statt Hardware.
 *   trigger_task   (Prio hoch)   I2S-MEMS lesen, gleitendes RMS,
 *                                Impact-Trigger (Pegelsprung + Entprellung).
 *   dsp_task       (Prio mittel) Ringpuffer-Snapshot einfrieren,
 *                                shot_analyze() aufrufen, Ergebnis in Queue.
 *   output_task    (Prio niedrig) Serial-JSON / MQTT / BLE.
 *
 * Wichtig (Abschnitt 5): WLAN-TX stört den ADC. Erst auswerten, dann senden —
 * Messen und Senden zeitlich trennen.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "config.h"
#include "shot_analyzer.h"

/* IDF-Header werden erst beim Bring-up (Schritt 4) eingebunden:
 *   #include "freertos/FreeRTOS.h"
 *   #include "freertos/task.h"
 *   #include "esp_log.h"
 */

void app_main(void)
{
    /* TODO Schritt 4:
     *   1. shot_config_t aus config.h befüllen (shot_config_defaults + Override)
     *   2. Ringpuffer + Queues anlegen
     *   3. sampler_task / trigger_task / dsp_task / output_task starten
     *   4. LM_MOCK_ADC: Testsequenz abspielen -> ein Schuss -> JSON auf Serial
     *
     * Aktuell nur Platzhalter, damit die Struktur/Toolchain steht.
     */
    (void)0;
}
