/*
 * lm_trigger.h — Impact-Trigger aus dem I2S-Mikrofonsignal.
 *
 * Plattformunabhängige Logik: Samples rein, Trigger-Ereignis raus. Die
 * I2S-Anbindung liegt in main/, damit die Erkennung selbst host-testbar ist
 * (Fehlauslösungen sind laut Spec ein bekanntes Risiko — genau deshalb gehört
 * die Logik unter Test und nicht in eine FreeRTOS-Task).
 *
 * VERFAHREN: gleitender Hintergrund-RMS (EMA) gegen den RMS kurzer Sub-Blöcke.
 * Ein Pegelsprung über `threshold_db` löst aus, danach `debounce_ms` Sperre.
 *
 * WARMLAUF (ADR-33): Vor dem ersten Trigger muss der Hintergrund etabliert
 * sein, sonst löst der erste Block gegen einen Hintergrund von ~0 immer aus.
 * Der Trigger bleibt deshalb `warmup_ms` lang stumm.
 *
 * HINTERGRUND-FREEZE (ADR-34): Während der Sperrzeit wird der Hintergrund NICHT
 * nachgeführt. Sonst zieht der Impact selbst den Hintergrund nach oben und der
 * nächste, gleich laute Schlag löst nicht mehr aus.
 *
 * RE-ARM (ADR-35): Nach einem Trigger bleibt der Trigger gesperrt, bis der
 * Pegel wieder unter (Schwelle - Hysterese) fällt. Sonst löst ein DAUERpegel
 * (Wind, Gespräch) nach jeder Sperrzeit erneut aus — gemessen 6 Trigger in 3 s.
 * Ein echter zweiter Schlag armiert von selbst, weil zwischen zwei Schwüngen
 * Ruhe liegt.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_TRIGGER_H
#define LM_TRIGGER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float sample_rate_hz;
    float threshold_db;     /* Pegelsprung über dem Hintergrund */
    float debounce_ms;
    float warmup_ms;        /* stumm, bis der Hintergrund steht */
    float bg_tau_ms;        /* Zeitkonstante des Hintergrund-EMA */
    int   block_samples;    /* Granularität der RMS-Messung (Zeitauflösung) */
    float bg_floor;         /* Untergrenze des Hintergrunds (Division/Stille) */
    float hysteresis_db;    /* Re-Arm-Schwelle unter threshold_db (ADR-35) */
} lm_trigger_cfg_t;

typedef struct {
    float  bg_rms;
    double elapsed_samples; /* seit init, für Warmlauf und Sperre */
    double cooldown_until;  /* Sample-Position, bis zu der gesperrt ist */
    int    fill;            /* Füllstand des Sub-Block-Akkumulators */
    float  acc;             /* Summe der Quadrate im aktuellen Sub-Block */
    int    primed;
    int    armed;           /* 0 = wartet auf Pegelabfall (ADR-35) */
} lm_trigger_t;

/* Konservative Defaults aus config.h / shot_tuning.h. */
void lm_trigger_defaults(lm_trigger_cfg_t *cfg, float sample_rate_hz);

int lm_trigger_init(lm_trigger_t *t, const lm_trigger_cfg_t *cfg);

/* Block verarbeiten. Rückgabe 1 wenn ein Impact erkannt wurde, sonst 0, <0 bei
 * Argumentfehlern.
 *   trigger_pos: (optional) Gesamt-Sampleposition des Triggers seit init.
 * Bei mehreren Kandidaten im Block gewinnt der erste — die Sperre unterdrückt
 * den Rest. */
int lm_trigger_feed(lm_trigger_t *t, const lm_trigger_cfg_t *cfg,
                    const float *samples, size_t n, double *trigger_pos);

/* Aktueller Hintergrund-RMS (Diagnose/Tuning). */
float lm_trigger_background(const lm_trigger_t *t);

/* Bisher gespeiste Samples seit init — dieselbe Zeitachse wie trigger_pos.
 *
 * Wozu (ADR-55): Der Aufrufer verarbeitet blockweise. Der Trigger kann
 * IRGENDWO im Block liegen; erst `elapsed - trigger_pos` sagt, wie viele
 * Samples zwischen Impact und Blockende liegen. Wer das ignoriert und die
 * Impact-Zeit vom Blockende aus schätzt, baut sich bis zu eine volle
 * Blocklänge Jitter ein — bei 256 Samples @ 16 kHz sind das 16 ms, mehr als
 * der gesamte Abstand zwischen Schlägerfenster-Ende (-3 ms) und Impact. */
double lm_trigger_elapsed(const lm_trigger_t *t);

#ifdef __cplusplus
}
#endif
#endif /* LM_TRIGGER_H */
