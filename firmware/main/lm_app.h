/*
 * lm_app.h — gemeinsamer Zustand der Firmware-Tasks.
 *
 * Alles, was die Tasks miteinander teilen, steht hier an einer Stelle statt
 * als verstreute globale Variablen. Die Logik selbst liegt in
 * components/lmcore (host-getestet); diese Ebene ist nur Verdrahtung.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_APP_H
#define LM_APP_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "lm_ring.h"
#include "lm_trigger.h"
#include "shot_json.h"
#include "shot_analyzer.h"

#define LM_FW_VERSION "0.4.0"

/* Ereignis, das trigger_task an dsp_task schickt. */
typedef struct {
    size_t   impact_pos;    /* Impact in ADC-Sampleposition (Ring-Zählung) */
    uint32_t ts_ms;
} lm_impact_evt_t;

/* Laufzeitzustand, den mehrere Tasks brauchen.
 *
 * debug_mode/mock_requested sind volatile (ADR-56): output_task schreibt sie,
 * sampler_task/dsp_task lesen sie in Endlosschleifen. Ohne volatile darf der
 * Optimierer den Ladevorgang aus der Schleife ziehen (mit LTO real passiert,
 * vgl. ADR-43 fuer denselben Effekt beim Ringpuffer) — dann saehe der Sampler
 * eine Mock-Anforderung schlicht nie. Fuer diese Flags reicht volatile:
 * Ein-Wort-Zugriffe, und es haengt keine Datenstruktur an ihnen. */
typedef struct {
    lm_ring_t    ring;
    lm_stats_t   stats;
    volatile int debug_mode;      /* per Konsole umschaltbar */
    volatile int mock_requested;  /* Konsole hat einen Mock-Schuss angefordert */
} lm_app_t;

extern lm_app_t g_app;

/* Zeitstempel in ms seit Boot (esp_timer). */
uint32_t lm_now_ms(void);

/* --- Tasks (jeweils in eigener Datei) ---------------------------------- */
void sampler_task(void *arg);      /* ADC/Mock -> Ringpuffer */
void trigger_task(void *arg);      /* I2S/Mock-Mikrofon -> Impact-Ereignis */
void dsp_task(void *arg);          /* Snapshot -> shot_analyze -> Ergebnis */
void output_task(void *arg);       /* Ergebnis -> Serial (spaeter MQTT/BLE) */

/* Queues (in app_main angelegt). */
extern void *g_impact_queue;       /* QueueHandle_t, lm_impact_evt_t */
extern void *g_result_queue;       /* QueueHandle_t, shot_result_t */

/* Von der Konsole aufgerufen. */
void lm_console_dispatch(const char *line);

#endif /* LM_APP_H */
