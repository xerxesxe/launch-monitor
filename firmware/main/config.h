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
 * 1. Pinbelegung — Waveshare ESP32-S3-Zero (ESP32-S3FH4R2)
 *
 * Belegt aus dem OFFIZIELLEN SCHALTPLAN (ADR-51), nicht aus einem
 * Pinout-Bild geraten:
 * files.waveshare.com/wiki/ESP32-S3-Zero/ESP32-S3-Zero-Sch.pdf
 *
 * Die 18-polige Hauptleiste P15 (durchkontaktierte Löcher, 15,24 mm
 * Reihenabstand, also steckbrettfähig):
 *
 *   linke Reihe               rechte Reihe
 *   ------------------        ------------------
 *   1  5V   (= VBUS)          1  TX  (GPIO43, über 499 R)
 *   2  GND                    2  RX  (GPIO44)
 *   3  3V3  (LDO-Ausgang)     3  GPIO13
 *   4  GPIO1                  4  GPIO12
 *   5  GPIO2                  5  GPIO11
 *   6  GPIO3                  6  GPIO10
 *   7  GPIO4                  7  GPIO9
 *   8  GPIO5                  8  GPIO8
 *   9  GPIO6                  9  GPIO7
 *
 * NICHT auf der Leiste, nur als Lötpads: GPIO14-18 (Unterkante),
 * GPIO38-42 + GPIO45 (Rückseite).
 *
 * NICHT herausgeführt / belegt:
 *   GPIO0        BOOT-Taster (nur Taster, kein Pad)
 *   GPIO19/20    USB D-/D+ — die Konsole
 *   GPIO21       WS2812-RGB-LED onboard
 *   GPIO26-32    interner QSPI-Flash
 *   GPIO33-37    laut Waveshare nicht herausgeführt
 *   GPIO47/48    nur am Chip
 * ====================================================================== */

/* MAX9814 OUT -> ADC.
 *
 * ADC1 ist Pflicht: Errata ADC-183 — ADC2 ist auf dem S3 im DMA-Modus
 * defekt und liefert dort keine brauchbaren Daten. ADC1 liegt auf
 * GPIO1-10 (CH0-CH9), alle zehn sind auf P15 herausgeführt.
 *
 * GPIO1 = ADC1_CH0. Gewählt, weil es direkt neben 3V3 und GND liegt: die
 * analoge Signalleitung bekommt damit den kürzest möglichen Rückweg, und
 * die beiden Nachbarpins führen Gleichspannung statt schneller Flanken. */
#define LM_PIN_ADC_RADAR            1       /* links Pos. 4, ADC1_CH0 */

/* I2S bewusst auf GPIO11/12/13 = ADC2_CH0/CH1/CH2 (ADR-52).
 *
 * Zwei Gründe. Erstens: ADC2 ist wegen ADC-183 für uns ohnehin unbrauchbar,
 * diese drei Pins kosten also nichts — auf GPIO5/6/7 (dem ursprünglichen
 * Plan) hätten sie drei nutzbare ADC1-Kanäle blockiert. Zweitens liegen sie
 * auf der GEGENÜBERLIEGENDEN Reihe, 15,24 mm vom Analogpin entfernt. SCK
 * taktet mit ~1 MHz; dieser Abstand ist die billigste Übersprechdämpfung,
 * die zu haben ist. */
#define LM_PIN_I2S_WS               11      /* rechts Pos. 5 */
#define LM_PIN_I2S_SCK              12      /* rechts Pos. 4 */
#define LM_PIN_I2S_SD               13      /* rechts Pos. 3 */
/* I2S L/R fest auf GND verdrahtet -> linker Kanal (kein Pin) */

/* GPIO43/44 (TX/RX) bleiben frei — UART0 und damit die Notfall-Konsole,
 * falls USB-Serial/JTAG Probleme macht. GPIO2-10 bleiben frei: neun
 * ADC1-Kanäle für einen zweiten Radarkanal (I/Q, siehe ADR-16) oder ein
 * Display. */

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
/* ADC_ATTEN_DB_12: auf dem S3 nutzbar bis ~3100 mV. ACHTUNG: Das Enum
 * ADC_ATTEN_DB_12 existiert erst ab ESP-IDF v5.2 (bzw. v5.1.3/v5.0.5) —
 * davor heißt es ADC_ATTEN_DB_11. */
#define LM_ADC_ATTEN_DB             12

/* Ringpuffer. 8192 Samples @ 40 kHz = 204,8 ms. Das Analysefenster braucht
 * LM_WINDOW_PRE_MS + LM_WINDOW_POST_MS = 160 ms, bleiben 44,8 ms Reserve
 * für die Snapshot-Kopie nach dem Trigger. */
#define LM_RING_SAMPLES             8192

/* ======================================================================
 * 3. Impact-Trigger (I2S-MEMS, INMP441-Klasse)
 *
 * Schwelle, Sperrzeit, Warmlauf und Hysterese stehen NICHT hier, sondern in
 * shot_tuning.h — lm_trigger ist host-getestet, und die Testsuite muss
 * dieselben Werte sehen wie die Firmware (ADR-8). Hier bleibt nur die
 * Samplerate, weil die eine Hardware-Eigenschaft ist.
 *
 * (Vorher standen LM_TRIGGER_THRESHOLD_DB und LM_TRIGGER_DEBOUNCE_MS
 * zusätzlich hier. Die Werte waren gleich, also blieb es unbemerkt —
 * genau der Fehlermodus, gegen den ADR-8 geschrieben wurde.)
 * ====================================================================== */
#define LM_I2S_SAMPLE_RATE_HZ       16000   /* Trigger braucht keine Bandbreite */

/* ======================================================================
 * 4. Verstärker (nur Doku — Gain ist hardwareseitig gejumpert)
 * ====================================================================== */
/* Am Gerät gemessen: GAIN-Pin des MAX9814 liegt auf VDD = 40 dB.
 * Die Pin-Logik ist unintuitiv — VDD ist die NIEDRIGSTE Stufe:
 *   GAIN an VDD = 40 dB · GAIN an GND = 50 dB · GAIN offen = 60 dB
 * Der Wert wandert unverändert ins shot-JSON; stand er falsch, wären alle
 * Mitschnitte mit einer falschen Verstärkung etikettiert gewesen. */
#define LM_GAIN_DB                  40      /* TUNING: 40/50/60 gejumpert */

/* ======================================================================
 * 5. Ausgabe / Konnektivität
 * ====================================================================== */

/* USB-Serial/JTAG hat KEINE Baudrate — der S3 hängt mit GPIO19/20 direkt am
 * USB-C, es gibt keinen Bridge-Chip (Waveshare bestätigt: "does not employ a
 * USB to UART chip"). Der Wert gilt nur, wenn stattdessen UART0 als
 * Zweitkanal benutzt wird: GPIO43/44, die beiden obersten Pins der rechten
 * Reihe, auf dem Board mit TX/RX bedruckt. */
#define LM_UART_BAUD                115200

/* Pause nach jeder Dump-Zeile (32 Samples = 128 Byte) bei `rec`. Ohne sie
 * verwirft der FIFO des USB-Serial/JTAG stillschweigend — siehe ADR-64.
 * 5 ms ≈ 25 KB/s, ein voller Dump (8192 Samples) braucht damit ~1,3 s. */
#define LM_REC_LINE_DELAY_MS        5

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
 * Der S3 hat zwei Anwendungskerne, Core-Pinning wirkt hier also wirklich
 * (auf dem zwischenzeitlich erwogenen C6 wäre es stillschweigend ignoriert
 * worden — ADR-50, mit ein Grund für die Rückkehr zum S3).
 * Kern 1: Messen und Rechnen. Kern 0: WLAN/BLE-Stack, der dort ohnehin
 * seine eigenen Tasks hat.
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
