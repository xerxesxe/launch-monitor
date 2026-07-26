/*
 * config.h — Firmware-Konfiguration: HARDWARE und Konnektivität.
 *
 * Die DSP-Tuning-Werte stehen NICHT hier, sondern in
 * firmware/components/shotdsp/shot_tuning.h — der einzigen Quelle, die
 * Firmware und Host-Tests gemeinsam nutzen (ADR-8). Vorher waren sie
 * doppelt gepflegt, ohne dass etwas die Gleichheit erzwungen hätte.
 * host/tests/test_config_bridge.c hält das jetzt fest.
 *
 * Werte mit TUNING kalibriert Jonas am realen Aufbau nach.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_CONFIG_H
#define LM_CONFIG_H

/* Alle DSP-/Signalparameter (Samplerate, FFT, Fenster, Schwellen,
 * Plausibilität, Confidence, Doppler-Konstante). */
#include "shot_tuning.h"

/* ======================================================================
 * 1. Pinbelegung — Seeed Studio XIAO ESP32C6
 *
 * ⚠ CHIPWECHSEL (ADR-49): Geplant war ein ESP32-S3 Mini mit GPIO1/5/6/7.
 * Vorhanden ist ein XIAO ESP32C6. Dort sind GPIO5/6/7 GAR NICHT auf den
 * Header geführt (nur auf Test-Pads unten) und zugleich Strapping-/JTAG-Pins.
 * Der Pinplan ist deshalb neu — Details und Belege in docs/hardware-aufbau.md.
 *
 * Board-Label -> GPIO:
 *   D0/A0=0  D1/A1=1  D2/A2=2  D3=21  D4/SDA=22  D5/SCL=23
 *   D6/TX=16 D7/RX=17 D8/SCK=19 D9/MISO=20 D10/MOSI=18
 *
 * NICHT benutzen:
 *   GPIO15  Onboard-LED + Strapping
 *   GPIO9   BOOT-Taster + Strapping
 *   GPIO12/13  USB D-/D+ (die Konsole!)
 *   GPIO14  Antennenumschalter (Keramik <-> U.FL)
 *   GPIO3   Power-Enable des Antennenschalters -> ADC1_CH3 fällt weg
 *   GPIO4/5/8  Strapping-Pins (Seeeds Schaltplan warnt selbst)
 *   GPIO0   ADC1_CH0, aber für Seeeds Batteriemessung vorgesehen
 *   GPIO10/11, 24-30  im QFN32-Package nicht vorhanden
 * ====================================================================== */

/* MAX9814 OUT -> ADC. Der C6 hat NUR ADC1 (7 Kanäle auf GPIO0-6), praktisch
 * erreichbar sind auf dem XIAO aber nur GPIO0/1/2. GPIO2 = ADC1_CH2 ist der
 * sauberste: keine Zweitfunktion, die stört.
 *
 * Immerhin: Das S3-Errata ADC-183 (ADC2 im DMA-Modus defekt) hat auf dem C6
 * kein Gegenstück, weil es überhaupt nur eine ADC-Einheit gibt.
 *
 * ⚠ ABER: Errata ADC-1477 — auf Chip-Revision v0.0/v0.1 fehlen die unteren
 * VIER Bit des ADC (effektiv 8 statt 12 Bit), OHNE Workaround. Revision vor
 * dem Aufbau prüfen: `esptool.py chip_id`. Ab v0.2 behoben. */
#define LM_PIN_ADC_RADAR            2       /* D2/A2 = GPIO2 = ADC1_CH2 */

#define LM_PIN_I2S_WS               21      /* D3        */
#define LM_PIN_I2S_SCK              22      /* D4 / SDA  */
#define LM_PIN_I2S_SD               23      /* D5 / SCL  */
/* I2S L/R fest auf GND verdrahtet -> linker Kanal (kein Pin) */

/* D6/GPIO16 und D7/GPIO17 bleiben frei — das ist UART0 und damit die
 * Notfall-Konsole, falls USB-Serial/JTAG Probleme macht. D8/D9/D10 bleiben
 * frei für SPI (späteres Display). */

/* ======================================================================
 * 2. ADC
 *
 * Der S3-ADC ist bei ATTEN_12dB bis ~2900 mV nutzbar und komprimiert
 * oberhalb ~2500 mV. Der MAX9814 sitzt auf 1,25 V Bias und darf 2 Vpp
 * liefern -> Spitzen bei 2,25 V, also am Rand des komprimierenden
 * Bereichs. Kompression erzeugt Harmonische; deshalb weist der Analyzer
 * Ball-Kandidaten bei ~2x Schlägergeschwindigkeit ab (ADR-11).
 * Praktische Folge: Gain lieber zu niedrig als zu hoch wählen.
 * ====================================================================== */
#define LM_ADC_BITS                 12
/* ADC_ATTEN_DB_12: auf dem C6 nutzbar bis 3300 mV (etwas besser als die
 * 3100 mV des S3). ACHTUNG: Das Enum ADC_ATTEN_DB_12 existiert erst ab
 * ESP-IDF v5.2 (bzw. v5.1.3/v5.0.5) — davor heißt es ADC_ATTEN_DB_11. */
#define LM_ADC_ATTEN_DB             12

/* Ringpuffer. 8192 Samples @ 40 kHz = 204,8 ms. Das Analysefenster braucht
 * LM_WINDOW_PRE_MS + LM_WINDOW_POST_MS = 160 ms, bleiben 44,8 ms Reserve
 * für die Snapshot-Kopie nach dem Trigger. */
#define LM_RING_SAMPLES             8192

/* ======================================================================
 * 3. Impact-Trigger (I2S-MEMS, INMP441-Klasse)
 * ====================================================================== */
#define LM_TRIGGER_THRESHOLD_DB     20.0f   /* TUNING: über gleitendem RMS */
#define LM_TRIGGER_DEBOUNCE_MS      500     /* TUNING */
#define LM_I2S_SAMPLE_RATE_HZ       16000   /* Trigger braucht keine Bandbreite */

/* ======================================================================
 * 4. Verstärker (nur Doku — Gain ist hardwareseitig gejumpert)
 * ====================================================================== */
#define LM_GAIN_DB                  50      /* TUNING: 40/50/60 wählbar */

/* ======================================================================
 * 5. Ausgabe / Konnektivität
 * ====================================================================== */

/* USB-Serial/JTAG hat KEINE Baudrate — der S3 hängt mit GPIO19/20 direkt am
 * USB-C, es gibt keinen Bridge-Chip. Der Wert gilt nur, wenn stattdessen
 * UART0 (GPIO43/44 auf J3) als Zweitkanal benutzt wird. */
#define LM_UART_BAUD                115200

#define LM_MQTT_TOPIC_SHOT          "launchmonitor/shot"
#define LM_MQTT_TOPIC_STATUS        "launchmonitor/status"   /* LWT */
#define LM_MQTT_DISCOVERY_PREFIX    "homeassistant"

/* BLE (Phase 2): Gerätename OpenLM-XXXX (XXXX = MAC-Suffix). */
#define LM_BLE_NAME_PREFIX          "OpenLM-"

/* ======================================================================
 * 6. Task-Layout
 *
 * WLAN/BLE stören den ADC. Messen und Senden werden zeitlich getrennt:
 * erst auswerten, dann publizieren.
 *
 * ⚠ CORE-PINNING IST AUF DEM C6 WIRKUNGSLOS (ADR-50): Der C6 hat nur EINEN
 * Anwendungskern, CONFIG_FREERTOS_UNICORE ist fest aktiviert, und
 * xTaskCreatePinnedToCore ignoriert das xCoreID-Argument STILLSCHWEIGEND
 * (so dokumentiert in der IDF-FreeRTOS-Referenz für esp32c6). Die Werte
 * unten bleiben nur, damit derselbe Code auf einem S3 sinnvoll bliebe.
 * Die Trennung Messen/Senden muss auf dem C6 über Prioritäten und zeitliche
 * Staffelung gelöst werden — offener Punkt für Schritt 6.
 * ====================================================================== */
#define LM_CORE_DSP                 0
#define LM_CORE_NET                 0
#define LM_PRIO_SAMPLER             20
#define LM_PRIO_TRIGGER             19
#define LM_PRIO_DSP                 10
#define LM_PRIO_OUTPUT              5
#define LM_SHOT_QUEUE_LEN           4       /* begrenzt: Drop statt Heap-Fressen */

/* ======================================================================
 * 7. Build-Schalter
 * ====================================================================== */
/* LM_MOCK_ADC ersetzt den Hardware-Sampler durch Playback einer
 * eingebetteten Testsequenz -> die komplette Task-Kette ist ohne Radar
 * testbar. Aktivieren via -DLM_MOCK_ADC=1. */
#ifndef LM_MOCK_ADC
#define LM_MOCK_ADC                 0
#endif

#endif /* LM_CONFIG_H */
