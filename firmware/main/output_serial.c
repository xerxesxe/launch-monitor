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
#include <stdlib.h>
#include <string.h>

static const char *TAG = "output";

static char s_json[SHOT_JSON_MAX];
static lm_console_t s_con;

/* Letzte Ergebnisse für `last` (ADR-59): USB-Serial/JTAG verwirft Ausgaben,
 * wenn kein PC lauscht — ohne diesen Puffer wäre ein Schuss, der ohne
 * Terminal fiel, unwiederbringlich weg (bis MQTT das in Schritt 6 löst). */
#define LAST_RESULTS 4
static shot_result_t s_last[LAST_RESULTS];
static int s_last_n = 0, s_last_head = 0;

/* Rohdaten-Dump für `rec` (ADR-57). Eigener statischer Puffer: Der Dump über
 * die Konsole dauert Sekundenbruchteile, in denen der Sampler den Ring einmal
 * komplett überschreibt — ohne vorherige Kopie wäre fast alles zerrissen.
 * 16 KiB sind nach dem Frame-Culling (ADR-54, −43 KiB) gut bezahlbar. */
static uint16_t s_rec[LM_RING_SAMPLES];

static void cmd_rec(void)
{
    lm_ring_dump_meta_t meta;
    if (lm_ring_dump(&g_app.ring, s_rec, LM_RING_SAMPLES, &meta) != 0) {
        printf("# rec: noch keine Daten im Ring\n");
        fflush(stdout);
        return;
    }
    /* Logging der ANDEREN Tasks stummschalten (ADR-64): Konsole und Events
     * teilen sich diese Task und können sich nicht ins Wort fallen, ESP_LOG
     * aus dsp/trigger aber schon — und zwar MITTEN in eine Datenzeile. Deren
     * 32 Samples sind dann verloren, nicht bloß schlecht formatiert. Bei
     * Dump-Dauern im Millisekundenbereich fiel das nie auf; mit der Drossel
     * (~1,3 s) trifft es fast jeden Dump. */
    esp_log_level_set("*", ESP_LOG_NONE);

    /* Headerzeile fuer host/tools/rec_extract.py — Format dort dokumentiert. */
    printf("#rec v1 fs=%d bits=%d n=%u first=%u torn=%u\n",
           LM_ADC_SAMPLE_RATE_HZ, LM_ADC_BITS,
           (unsigned)meta.n, (unsigned)meta.first_total,
           (unsigned)meta.torn_head);
    printf("#recdata\n");
    for (size_t i = 0; i < meta.n; ++i) {
        printf("%03x%c", (unsigned)s_rec[i],
               ((i & 31u) == 31u || i + 1 == meta.n) ? '\n' : ' ');
        /* Am Zeilenende (32 Samples = 128 Byte) absenden und den Sendeweg
         * atmen lassen. fflush allein genügt NICHT: Der FIFO des
         * USB-Serial/JTAG fasst 64 Byte, und ohne installierten Treiber
         * VERWIRFT der Polling-Pfad, sobald er voll ist — er blockiert nicht.
         * Am Stück gesendet gingen so ~25 % des Dumps verloren, während die
         * Firmware weiter meldete, alles gesendet zu haben (ADR-64).
         * Den Treiber zu installieren würde das Schreiben blockierend machen
         * und das Gerät ohne lauschenden PC ausbremsen — deshalb drosseln wir
         * hier statt dort. 5 ms/Zeile ≈ 25 KB/s, der Dump braucht ~1,3 s. */
        if ((i & 31u) == 31u) {
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(LM_REC_LINE_DELAY_MS));
        }
    }
    printf("#recend n=%u\n", (unsigned)meta.n);
    fflush(stdout);
    esp_log_level_set("*", (esp_log_level_t)CONFIG_LOG_DEFAULT_LEVEL);
}

/* Für die Anzeige in `cfg`/`set`: die zuletzt per Konsole gesetzten Werte.
 * Die AKTIVEN Configs leben in dsp_task/trigger_task — dieser Schatten dient
 * nur der Anzeige und wird beim erfolgreichen Absenden gepflegt. */
static float s_override_val[32];
static int   s_override_set[32];

static void cmd_set(const char *name, const char *val)
{
    if (!name[0]) {
        printf("# Tuning-Parameter (set <name> <wert>, gilt bis zum Reboot):\n");
        for (int i = 0; i < lm_tune_count(); ++i) {
            const lm_tune_param_t *p = lm_tune_param(i);
            if ((size_t)i < sizeof(s_override_set) / sizeof(s_override_set[0])
                && s_override_set[i])
                printf("#   %-15s %g..%g %-7s = %g (gesetzt)\n",
                       p->name, (double)p->min, (double)p->max, p->unit,
                       (double)s_override_val[i]);
            else
                printf("#   %-15s %g..%g %s\n",
                       p->name, (double)p->min, (double)p->max, p->unit);
        }
        fflush(stdout);
        return;
    }

    const int idx = lm_tune_find(name);
    if (idx < 0) {
        printf("# set: '%s' kenne ich nicht — 'set' listet alle\n", name);
        fflush(stdout);
        return;
    }
    if (!val[0]) {
        printf("# set: Wert fehlt (set %s <wert>)\n", name);
        fflush(stdout);
        return;
    }
    char *end = NULL;
    const float v = strtof(val, &end);
    if (!end || *end != '\0') {
        printf("# set: '%s' ist keine Zahl\n", val);
        fflush(stdout);
        return;
    }

    const lm_tune_param_t *p = lm_tune_param(idx);
    /* Vorab lokal validieren (Grenzen + Konsistenz auf einer Default-Kopie
     * mit den bisherigen Overrides waere Overkill — die Zieltask prueft beim
     * Anwenden erneut und meldet ins Log). Hier reichen die Grenzen: */
    if (v < p->min || v > p->max) {
        printf("# set: %s muss in [%g, %g] %s liegen\n",
               p->name, (double)p->min, (double)p->max, p->unit);
        fflush(stdout);
        return;
    }

    const lm_tune_msg_t msg = { idx, v };
    void *q = (p->target == LM_TUNE_TARGET_SHOT) ? g_tune_dsp_queue
                                                 : g_tune_trig_queue;
    if (xQueueSend((QueueHandle_t)q, &msg, 0) != pdTRUE) {
        printf("# set: Queue voll — kurz warten und erneut\n");
    } else {
        printf("# set: %s = %g %s (wirkt ab dem naechsten Schuss, "
               "bis zum Reboot)\n", p->name, (double)v, p->unit);
        if ((size_t)idx < sizeof(s_override_set) / sizeof(s_override_set[0])) {
            s_override_val[idx] = v;
            s_override_set[idx] = 1;
        }
    }
    fflush(stdout);
}

static void cmd_last(const shot_json_ctx_t *ctx)
{
    if (s_last_n == 0) {
        printf("# last: noch keine Ergebnisse\n");
        fflush(stdout);
        return;
    }
    printf("# last: %d Ergebnis(se), aeltestes zuerst\n", s_last_n);
    for (int i = 0; i < s_last_n; ++i) {
        const int k = (s_last_head - s_last_n + i + LAST_RESULTS) % LAST_RESULTS;
        const shot_result_t *r = &s_last[k];
        const int n = r->valid
            ? shot_json_shot(s_json, sizeof(s_json), r, ctx)
            : shot_json_reject(s_json, sizeof(s_json), r, ctx);
        if (n > 0) { puts(s_json); }
    }
    fflush(stdout);
}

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
    char arg[24], arg2[24];
    const lm_cmd_t cmd = lm_console_parse(line, arg, sizeof(arg),
                                          arg2, sizeof(arg2));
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
        if (shot_json_stats(s_json, sizeof(s_json), &g_app.stats,
                            lm_ring_total(&g_app.ring), &ctx) > 0)
            emit_line(s_json);
        /* Stack-Watermarks (ADR-59): die 4096/8192 aus app_main sind geraten;
         * hier steht, wie viel WIRKLICH uebrig ist (Minimum seit Boot).
         * Einheit ist BYTES — anders als im Vanilla-FreeRTOS, wo dieselbe
         * Funktion Worte liefert. Am Gerät gegengerechnet: dsp meldete 6224
         * bei 8192 Bytes Stack (also 1968 benutzt); in Worten wären 6224
         * mehr als der ganze Stack.
         * Als Kommentar, nicht im JSON — es ist Bring-up-Info, kein Datensatz. */
        {
            printf("# stack min frei (Bytes):");
            for (int i = 0; i < LM_TASK_COUNT; ++i)
                if (g_task_handles[i])
                    printf(" %s=%u", g_task_names[i],
                           (unsigned)uxTaskGetStackHighWaterMark(
                               (TaskHandle_t)g_task_handles[i]));
            printf("\n");
            fflush(stdout);
        }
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
    case LM_CMD_REC:
        cmd_rec();
        break;
    case LM_CMD_SET:
        cmd_set(arg, arg2);
        break;
    case LM_CMD_LAST:
        cmd_last(&ctx);
        break;
    case LM_CMD_DUMP:
        /* Spektrogramm-Dump kommt mit Schritt 8 (Tuning-Guide). Bis dahin:
         * `rec` + host/tools/rec_extract.py + lm_replay leisten dasselbe und
         * mehr (voller Host-Replay statt nur Spektrogramm-Bild). */
        printf("# dump: noch nicht implementiert — nimm 'rec' + lm_replay "
               "(docs/bedienung.md)\n");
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
            /* Fuer `last` aufheben — die Live-Ausgabe unten kann im Betrieb
             * ohne PC im USB-Nirwana landen (ADR-59). */
            s_last[s_last_head] = r;
            s_last_head = (s_last_head + 1) % LAST_RESULTS;
            if (s_last_n < LAST_RESULTS) ++s_last_n;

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
