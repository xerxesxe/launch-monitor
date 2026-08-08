#!/usr/bin/env bash
# syntax_check_firmware.sh — Syntaxprüfung der ESP-IDF-Dateien ohne ESP-IDF.
#
# WAS DAS PRÜFT:  dass firmware/main/*.c gültiges C ist und in sich konsistent
#                 (Tippfehler, fehlende Deklarationen, falsche Feldnamen an
#                 eigenen Structs, kaputter Kontrollfluss, Signaturbrüche
#                 gegenüber components/).
#
# WAS DAS NICHT PRÜFT:  ob die ESP-IDF-API richtig benutzt wird. Die Stubs unten
#                 sind bewusst nachgebaut, spiegeln also meine Annahmen — sie
#                 können eine falsch benannte IDF-Funktion nicht entlarven.
#                 Das entscheidet erst `idf.py build`.
#
# Beide Betriebsarten werden geprüft (LM_MOCK_ADC=0 und =1), weil die
# Hardware- und Mock-Pfade unterschiedlichen Code kompilieren.
#
# SPDX-License-Identifier: AGPL-3.0-or-later
set -u

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
STUB="$(mktemp -d)"
trap 'rm -rf "$STUB"' EXIT

mkdir -p "$STUB/freertos" "$STUB/esp_adc" "$STUB/driver"

cat > "$STUB/freertos/FreeRTOS.h" <<'EOF'
#ifndef STUB_FREERTOS_H
#define STUB_FREERTOS_H
#include <stdint.h>
#include <stddef.h>
typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned int UBaseType_t;
#define pdTRUE  1
#define pdFALSE 0
#define pdPASS  1
#define pdFAIL  0
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portMAX_DELAY ((TickType_t)0xFFFFFFFFu)
#define configMAX_PRIORITIES 25
#endif
EOF

cat > "$STUB/freertos/task.h" <<'EOF'
#ifndef STUB_TASK_H
#define STUB_TASK_H
#include "freertos/FreeRTOS.h"
typedef void *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
void vTaskDelay(TickType_t t);
void vTaskDelayUntil(TickType_t *prev_wake, TickType_t increment);
TickType_t xTaskGetTickCount(void);
void vTaskDelete(TaskHandle_t h);
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t h);
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name,
                                   uint32_t stack, void *arg, unsigned prio,
                                   TaskHandle_t *out, int core);
#endif
EOF

cat > "$STUB/freertos/queue.h" <<'EOF'
#ifndef STUB_QUEUE_H
#define STUB_QUEUE_H
#include "freertos/FreeRTOS.h"
typedef void *QueueHandle_t;
QueueHandle_t xQueueCreate(uint32_t len, uint32_t item_size);
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait);
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait);
#endif
EOF

cat > "$STUB/esp_err.h" <<'EOF'
#ifndef STUB_ESP_ERR_H
#define STUB_ESP_ERR_H
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NVS_NO_FREE_PAGES 0x1100
#define ESP_ERR_NVS_NEW_VERSION_FOUND 0x1101
void esp_error_check_failed(esp_err_t e);
#define ESP_ERROR_CHECK(x) do { esp_err_t _e = (x); if (_e != ESP_OK) esp_error_check_failed(_e); } while (0)
#endif
EOF

cat > "$STUB/esp_log.h" <<'EOF'
#ifndef STUB_ESP_LOG_H
#define STUB_ESP_LOG_H
int esp_log_printf(const char *fmt, ...);
#define ESP_LOGI(tag, fmt, ...) esp_log_printf("I %s " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) esp_log_printf("W %s " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGE(tag, fmt, ...) esp_log_printf("E %s " fmt "\n", tag, ##__VA_ARGS__)
typedef enum {
    ESP_LOG_NONE, ESP_LOG_ERROR, ESP_LOG_WARN,
    ESP_LOG_INFO, ESP_LOG_DEBUG, ESP_LOG_VERBOSE
} esp_log_level_t;
void esp_log_level_set(const char *tag, esp_log_level_t level);
/* Kommt sonst aus sdkconfig.h, die es hier nicht gibt. */
#ifndef CONFIG_LOG_DEFAULT_LEVEL
#define CONFIG_LOG_DEFAULT_LEVEL 3
#endif
#endif
EOF

cat > "$STUB/esp_timer.h" <<'EOF'
#ifndef STUB_ESP_TIMER_H
#define STUB_ESP_TIMER_H
#include <stdint.h>
int64_t esp_timer_get_time(void);
#endif
EOF

cat > "$STUB/esp_chip_info.h" <<'EOF'
#ifndef STUB_CHIP_INFO_H
#define STUB_CHIP_INFO_H
typedef struct { int cores; int revision; } esp_chip_info_t;
void esp_chip_info(esp_chip_info_t *out);
#endif
EOF

cat > "$STUB/esp_heap_caps.h" <<'EOF'
#ifndef STUB_HEAP_CAPS_H
#define STUB_HEAP_CAPS_H
#include <stddef.h>
#define MALLOC_CAP_INTERNAL 0x800
#define MALLOC_CAP_DMA      0x8
#define MALLOC_CAP_SPIRAM   0x400
size_t heap_caps_get_largest_free_block(uint32_t caps);
size_t heap_caps_get_total_size(uint32_t caps);
#endif
EOF

cat > "$STUB/esp_system.h" <<'EOF'
#ifndef STUB_ESP_SYSTEM_H
#define STUB_ESP_SYSTEM_H
#include <stdint.h>
#include "esp_err.h"
uint32_t esp_get_free_heap_size(void);
uint32_t esp_get_minimum_free_heap_size(void);
#endif
EOF

cat > "$STUB/nvs_flash.h" <<'EOF'
#ifndef STUB_NVS_H
#define STUB_NVS_H
#include "esp_err.h"
esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_erase(void);
#endif
EOF

cat > "$STUB/esp_adc/adc_continuous.h" <<'EOF'
#ifndef STUB_ADC_CONT_H
#define STUB_ADC_CONT_H
#include <stdint.h>
#include "esp_err.h"
#define SOC_ADC_DIGI_RESULT_BYTES 4
#define ADC_MAX_DELAY 0xFFFFFFFFu
typedef void *adc_continuous_handle_t;
typedef enum { ADC_UNIT_1 = 0, ADC_UNIT_2 = 1 } adc_unit_t;
typedef enum { ADC_CHANNEL_0 = 0 } adc_channel_t;
typedef enum { ADC_ATTEN_DB_12 = 3 } adc_atten_t;
typedef enum { ADC_BITWIDTH_12 = 12 } adc_bitwidth_t;
typedef enum { ADC_CONV_SINGLE_UNIT_1 = 1 } adc_digi_convert_mode_t;
typedef enum { ADC_DIGI_OUTPUT_FORMAT_TYPE2 = 1 } adc_digi_output_format_t;
typedef struct { uint32_t max_store_buf_size; uint32_t conv_frame_size; }
        adc_continuous_handle_cfg_t;
typedef struct { adc_atten_t atten; adc_channel_t channel; adc_unit_t unit;
                 adc_bitwidth_t bit_width; } adc_digi_pattern_config_t;
typedef struct { uint32_t sample_freq_hz; adc_digi_convert_mode_t conv_mode;
                 adc_digi_output_format_t format; uint32_t pattern_num;
                 adc_digi_pattern_config_t *adc_pattern; }
        adc_continuous_config_t;
typedef union { struct { uint32_t data : 12; uint32_t reserved : 1;
                         uint32_t channel : 4; uint32_t unit : 1;
                         uint32_t reserved2 : 14; } type2; uint32_t val; }
        adc_digi_output_data_t;
esp_err_t adc_continuous_new_handle(const adc_continuous_handle_cfg_t *c,
                                    adc_continuous_handle_t *out);
esp_err_t adc_continuous_config(adc_continuous_handle_t h,
                                const adc_continuous_config_t *c);
esp_err_t adc_continuous_start(adc_continuous_handle_t h);
esp_err_t adc_continuous_read(adc_continuous_handle_t h, uint8_t *buf,
                              uint32_t len, uint32_t *out_len, uint32_t timeout);
#endif
EOF

cat > "$STUB/driver/i2s_std.h" <<'EOF'
#ifndef STUB_I2S_STD_H
#define STUB_I2S_STD_H
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"
typedef void *i2s_chan_handle_t;
typedef enum { I2S_NUM_AUTO = -1 } i2s_port_t;
typedef enum { I2S_ROLE_MASTER = 0 } i2s_role_t;
typedef enum { I2S_DATA_BIT_WIDTH_32BIT = 32 } i2s_data_bit_width_t;
typedef enum { I2S_SLOT_MODE_MONO = 1 } i2s_slot_mode_t;
#define I2S_GPIO_UNUSED (-1)
typedef struct { int id; i2s_role_t role; } i2s_chan_config_t;
#define I2S_CHANNEL_DEFAULT_CONFIG(p, r) ((i2s_chan_config_t){ (p), (r) })
typedef struct { uint32_t sample_rate_hz; } i2s_std_clk_config_t;
#define I2S_STD_CLK_DEFAULT_CONFIG(rate) ((i2s_std_clk_config_t){ (rate) })
typedef struct { i2s_data_bit_width_t w; i2s_slot_mode_t m; } i2s_std_slot_config_t;
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(w, m) ((i2s_std_slot_config_t){ (w), (m) })
typedef struct { bool mclk_inv, bclk_inv, ws_inv; } i2s_invert_flags_t;
typedef struct { int mclk, bclk, ws, dout, din; i2s_invert_flags_t invert_flags; }
        i2s_std_gpio_config_t;
typedef struct { i2s_std_clk_config_t clk_cfg; i2s_std_slot_config_t slot_cfg;
                 i2s_std_gpio_config_t gpio_cfg; } i2s_std_config_t;
esp_err_t i2s_new_channel(const i2s_chan_config_t *c, i2s_chan_handle_t *tx,
                          i2s_chan_handle_t *rx);
esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t *c);
esp_err_t i2s_channel_enable(i2s_chan_handle_t h);
esp_err_t i2s_channel_read(i2s_chan_handle_t h, void *buf, size_t len,
                           size_t *got, uint32_t timeout);
#endif
EOF

# esp_err.h wird von den IDF-Headern implizit erwartet
sed -i '1a #include "esp_err.h"' "$STUB/esp_log.h" 2>/dev/null || true

FILES="app_main.c sampler.c trigger_task.c dsp_task.c output_serial.c"
INC="-I$STUB -I$REPO/firmware/main -I$REPO/firmware/components/shotdsp -I$REPO/firmware/components/lmcore"
FAIL=0

for MOCK in 0 1; do
  echo "=== LM_MOCK_ADC=$MOCK ==="
  for f in $FILES; do
    if gcc -std=gnu11 -fsyntax-only -Wall -Wextra \
           -DLM_MOCK_ADC=$MOCK $INC "$REPO/firmware/main/$f" 2>"$STUB/err.txt"; then
      printf '  OK   %s\n' "$f"
    else
      printf '  FAIL %s\n' "$f"
      sed 's/^/       /' "$STUB/err.txt" | head -25
      FAIL=1
    fi
  done
done

echo ""
if [ "$FAIL" -eq 0 ]; then
  echo "Syntax OK in beiden Betriebsarten."
  echo "HINWEIS: Das beweist gueltiges C und interne Konsistenz — NICHT, dass"
  echo "die ESP-IDF-API korrekt benutzt wird. Das zeigt erst 'idf.py build'."
else
  echo "Syntaxfehler gefunden (siehe oben)."
fi
exit "$FAIL"
