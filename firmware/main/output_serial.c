/*
 * output_serial.c — JSON-Zeilen auf USB-Serial/JTAG plus Konsolenkommandos.
 *
 * Die Serialisierung liegt in components/lmcore/shot_json.c und ist
 * host-getestet; der Parser in lm_console.c ebenso. Hier bleibt die Ein-/
 * Ausgabe.
 *
 * USB-Serial/JTAG hat KEINE Baudrate — LM_UART_BAUD gilt nur, wenn stattdessen
 * UART0 (GPIO43/44 auf J3) benutzt wird.
 *
 * ⚠ NICHT HOST-KOMPILIERBAR (kein ESP-IDF). Nur Syntax-geprüft.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_app.h"
#include "lm_console.h"
#include "shot_tuning.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "output";

static char s_json[SHOT_JSON_MAX];
static lm_console_t s_con;

/* Eine JSON-Zeile ausgeben. Bewusst puts() statt ESP_LOGx: Logzeilen tragen
 * Präfixe und Farbcodes, die einen JSON-Parser auf der Gegenseite stören. */
static void emit_line(const char *s)
{
    puts(s);
    fflush(stdout);
}

static void print_cfg(void)
{
    printf("# Tuning (shot_tuning.h)\n");
    printf("#   fft=%d hop=%d fs=%d doppler=%.2f Hz/(m/s)\n",
           LM_FFT_SIZE, LM_FFT_HOP, LM_ADC_SAMPLE_RATE_HZ,
           (double)LM_DOPPLER_HZ_PER_MPS);
    printf("#   club_win=[%d,%d] ms  ball_win=[%d,%d] ms\n",
           LM_CLUB_WIN_START_MS, LM_CLUB_WIN_END_MS,
           LM_BALL_WIN_START_MS, LM_BALL_WIN_END_MS);
    printf("#   peak_snr=%.1f dB  abs_min=%.1e  clutter=%.0f Hz  ball_min=%.0f Hz\n",
           (double)LM_PEAK_SNR_DB, (double)LM_PEAK_ABS_MIN_MAG,
           (double)LM_CLUTTER_CUTOFF_HZ, (double)LM_BALL_MIN_HZ);
    printf("#   speed_tol=%.1f m/s  min_consist=%d  smash=[%.2f,%.2f]\n",
           (double)LM_SPEED_TOL_MS, LM_BALL_MIN_CONSIST,
           (double)LM_SMASH_MIN, (double)LM_SMASH_MAX);
    printf("#   trigger: %.0f dB, debounce %d ms, hysterese %.0f dB\n",
           (double)LM_TRIGGER_THRESHOLD_DB, LM_TRIGGER_DEBOUNCE_MS,
           (double)LM_TRIGGER_HYSTERESIS_DB);
    printf("#   gain_db=%d (Doku), mock=%d\n", LM_GAIN_DB, LM_MOCK_ADC);
    fflush(stdout);
}

void lm_console_dispatch(const char *line)
{
    char arg[24];
    const lm_cmd_t cmd = lm_console_parse(line, arg, sizeof(arg));
    shot_json_ctx_t ctx = { lm_now_ms(), LM_GAIN_DB, g_app.debug_mode,
                            LM_FW_VERSION };

    switch (cmd) {
    case LM_CMD_NONE:
        break;
    case LM_CMD_HELP:
        fputs(lm_console_help(), stdout);
        fflush(stdout);
        break;
    case LM_CMD_DEBUG_ON:
        g_app.debug_mode = 1;
        printf("# debug on\n");
        fflush(stdout);
        break;
    case LM_CMD_DEBUG_OFF:
        g_app.debug_mode = 0;
        printf("# debug off\n");
        fflush(stdout);
        break;
    case LM_CMD_STATS:
        if (shot_json_stats(s_json, sizeof(s_json), &g_app.stats, &ctx) > 0)
            emit_line(s_json);
        break;
    case LM_CMD_STATS_RESET:
        lm_stats_reset(&g_app.stats);
        printf("# stats reset\n");
        fflush(stdout);
        break;
    case LM_CMD_CFG:
        print_cfg();
        break;
    case LM_CMD_MOCK:
#if LM_MOCK_ADC
        g_app.mock_requested = 1;
        printf("# mock: Schuss angefordert\n");
#else
        /* Ehrlich bleiben: im Hardware-Build liest niemand das Flag — die
         * alte Antwort "Schuss angefordert" versprach etwas, das nie kam. */
        printf("# mock: nur im MOCK_ADC-Build verfuegbar (-DLM_MOCK_ADC=1)\n");
#endif
        fflush(stdout);
        break;
    case LM_CMD_DUMP:
        /* Spektrogramm-Dump kommt mit Schritt 8 (Tuning-Guide). Der Analyzer
         * behält das Spektrogramm derzeit nicht über den Aufruf hinaus. */
        printf("# dump: noch nicht implementiert (Schritt 8)\n");
        fflush(stdout);
        break;
    case LM_CMD_UNKNOWN:
    default:
        printf("# unbekanntes Kommando — 'help' fuer die Uebersicht\n");
        fflush(stdout);
        break;
    }
}

void output_task(void *arg)
{
    (void)arg;
    lm_console_init(&s_con);

    shot_json_ctx_t ctx = { lm_now_ms(), LM_GAIN_DB, 0, LM_FW_VERSION };
    if (shot_json_status(s_json, sizeof(s_json), 1, &ctx) > 0)
        emit_line(s_json);
    ESP_LOGI(TAG, "bereit — 'help' auf der Konsole");

    for (;;) {
        /* 1. Ergebnisse ausgeben (nicht blockierend, damit die Konsole
         *    reaktiv bleibt). */
        shot_result_t r;
        while (xQueueReceive((QueueHandle_t)g_result_queue, &r, 0) == pdTRUE) {
            ctx.ts_ms = lm_now_ms();
            ctx.include_diag = g_app.debug_mode;
            const int n = r.valid
                ? shot_json_shot(s_json, sizeof(s_json), &r, &ctx)
                : shot_json_reject(s_json, sizeof(s_json), &r, &ctx);
            if (n > 0) emit_line(s_json);
            else       ESP_LOGE(TAG, "JSON-Puffer zu klein");
        }

        /* 2. Konsoleneingabe. USB-Serial/JTAG liest per Default
         *    nicht-blockierend und liefert bei "keine Daten" -1/EWOULDBLOCK.
         *    newlib setzt daraufhin __SERR (nicht __SEOF), und __srefill prüft
         *    __SERR nicht — der nächste getchar() liest also wieder echt. Die
         *    Schleife funktioniert damit dauerhaft (quellenverifiziert).
         *
         *    clearerr() ist reine Härtung (ADR-48): es räumt das dauerhaft
         *    gesetzte Fehlerflag auf und macht den Code unabhängig davon, dass
         *    IDF -1 statt 0 liefert. Käme je 0, würde newlib __SEOF setzen und
         *    die Konsole wäre für immer tot. */
        int ch;
        while ((ch = getchar()) != EOF) {
            if (lm_console_feed_char(&s_con, (char)ch) == 1) {
                if (lm_console_overflowed(&s_con))
                    printf("# Zeile zu lang, verworfen\n");
                else
                    lm_console_dispatch(lm_console_line(&s_con));
            }
        }

        clearerr(stdin);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
