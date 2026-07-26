/*
 * mock_signal.h — synthetischer Schuss als ADC-Codes (für LM_MOCK_ADC).
 *
 * Erzeugt das Radarsignal eines Golfschlags direkt als 12-bit-ADC-Rohwerte, so
 * wie sie `adc_continuous` liefern würde. Damit ist die komplette Task-Kette
 * (Sampler -> Ring -> Trigger -> DSP -> Ausgabe) ohne Radar testbar
 * (Übergabe Abschnitt 7.3).
 *
 * PROZEDURAL STATT EINGEBETTETES ARRAY (ADR-38): Eine vorberechnete Tabelle für
 * 160 ms wären 6400 Werte, also ~40 KB Quelltext und 12,8 KB Flash — und sie
 * wäre stumm veraltet, sobald sich Samplerate oder Fenster ändern. Die
 * prozedurale Variante kostet ~1 KB Code, skaliert mit der Konfiguration und
 * ist im Host-Test gegen den Analyzer verifizierbar.
 *
 * MODELL: dasselbe wie host/tests/synth.c (dort mit mehr Parametern für die
 * Edge-Cases). Hier bewusst reduziert auf das, was ein Bring-up-Test braucht.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_MOCK_SIGNAL_H
#define LM_MOCK_SIGNAL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float sample_rate_hz;
    float doppler_hz_per_mps;

    /* Schläger: beschleunigt linear auf club_v_end AM IMPACT */
    float club_v_start;
    float club_v_end;
    float club_chirp_ms;
    float club_amp;

    /* Ball: verzögert, Amplitude ~1/R^2 */
    float ball_v;
    float ball_decel;        /* [m/s pro ms], negativ */
    float ball_start_ms;
    float ball_duration_ms;
    float ball_amp;
    float ball_r0_m;

    float impact_amp;
    float impact_ms;
    float noise_rms;

    /* Mikrofonkanal (I2S-Trigger). Physikalisch ein ANDERER Sensor: er hoert
     * den Impact-Knack gegen nahezu Stille, nicht gegen den durchlaufenden
     * Radarton (ADR-39). Ein Trigger, der gegen das Radarsignal arbeiten
     * muesste, wuerde nie ausloesen — der Schlaegerton haelt den Hintergrund
     * dauerhaft hoch. */
    float mic_noise_rms;     /* Umgebungsgeraeusch */
    float mic_impact_amp;    /* Lautstaerke des Knacks */
    float mic_impact_ms;     /* Dauer des Knacks */

    /* ADC-Abbildung */
    float adc_full_scale;    /* z. B. 4096 */
    float adc_bias_code;     /* Arbeitspunkt des MAX9814, z. B. 1550 (~1,25 V) */

    unsigned seed;
} mock_cfg_t;

typedef struct {
    double   ph_club;
    double   ph_ball;
    unsigned rng;
    size_t   pos;            /* nächster zu erzeugender Sampleindex */
} mock_state_t;

/* Realistische Defaults (Schläger 25->42 m/s, Ball 60 m/s). */
void mock_defaults(mock_cfg_t *cfg, float sample_rate_hz);

/* Zustand für einen Durchlauf vorbereiten. */
int mock_init(mock_state_t *st, const mock_cfg_t *cfg);

/* n ADC-Codes erzeugen und anhängen. `impact_index` ist die Sampleposition des
 * Impacts in derselben Zählung wie `st->pos`.
 * Rückgabe 0 bei Erfolg. Werte sind auf [0, adc_full_scale-1] geklemmt. */
int mock_fill(mock_state_t *st, const mock_cfg_t *cfg, size_t impact_index,
              uint16_t *out, size_t n);

/* Mikrofonkanal erzeugen (float, +-1), für den Impact-Trigger.
 * Eigener Zustand, damit Radar- und Mikrofonstrom unabhaengig sind.
 * Rückgabe 0 bei Erfolg. */
int mock_fill_mic(mock_state_t *st, const mock_cfg_t *cfg, size_t impact_index,
                  float *out, size_t n);

/* Gesamtlänge, die ein vollständiger Mock-Schuss braucht (pre + post). */
size_t mock_total_samples(const mock_cfg_t *cfg, float pre_ms, float post_ms);

#ifdef __cplusplus
}
#endif
#endif /* LM_MOCK_SIGNAL_H */
