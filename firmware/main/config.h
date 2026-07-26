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
 * 1. Pinbelegung — Wemos/LOLIN S3 Mini
 *
 * ACHTUNG Board-Variante: Auf dem S3 Mini **Pro** ist GPIO7 das VDD-Gate
 * der WS2812 und GPIO8 deren Datenleitung. Beim Pro müssen die I2S-Pins
 * wandern (z. B. GPIO13/14/21). Vor dem Löten die Variante prüfen.
 * Onboard belegt beim normalen Mini: GPIO47 (WS2812), GPIO0 (BOOT).
 * GPIO3 ist ein Strapping-Pin (JTAG-Quellenwahl) — meiden.
 * ====================================================================== */

/* MAX9814 OUT -> ADC. Muss ADC1 sein (GPIO1-10) = ADC1_CHANNEL_0.
 * ADC2 ist auf dem S3 laut Errata ADC-183 für den DMA-/Digitalcontroller
 * defekt ("no fix scheduled") — nicht bloß WLAN-gestört. */
#define LM_PIN_ADC_RADAR            1       /* GPIO1  = ADC1_CH0 */

#define LM_PIN_I2S_WS               5       /* GPIO5  WS / LRCLK */
#define LM_PIN_I2S_SCK              6       /* GPIO6  SCK / BCLK */
#define LM_PIN_I2S_SD               7       /* GPIO7  SD / DOUT — s. Pro-Hinweis */
/* I2S L/R fest auf GND verdrahtet -> linker Kanal (kein Pin) */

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
#define LM_ADC_ATTEN_DB             12      /* ADC_ATTEN_DB_12 */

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
 * erst auswerten, dann publizieren. Zusätzlich laufen die Messtasks auf
 * Core 1 und der Netzwerkstack auf Core 0, damit eine lange Auswertung
 * den WLAN-Stack nicht verhungern lässt.
 * ====================================================================== */
#define LM_CORE_DSP                 1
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
