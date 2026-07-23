/*
 * synth.h — In-Memory-Synthese synthetischer Doppler-Schüsse für Host-Tests.
 *
 * Deterministisch (eigener RNG, kein rand()), keine Datei-I/O -> schnelle,
 * reproduzierbare Unit-Tests. Bildet dasselbe Signalmodell wie das
 * eigenständige Tool host/tools/synth_shot.py ab (Chirp des Schlägerkopfs,
 * Impact-Knack, Ball-Ton mit Amplitudenabfall, weißes Rauschen, 50-Hz-Brumm,
 * optional Clipping und ein zweiter Ball-Ton für Doppel-Peak-Edge-Cases).
 *
 * Frequenz = Geschwindigkeit * hz_per_mps (Doppler, 161 Hz pro m/s @ 24,125 GHz).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LM_SYNTH_H
#define LM_SYNTH_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float sample_rate_hz;   /* 40000 */
    float hz_per_mps;       /* 161 (Hz pro m/s) */

    /* Zeitachse (Bufferlänge relativ zum Impact) */
    float pre_impact_ms;    /* Buffer vor Impact (muss Schlägerfenster abdecken) */
    float post_impact_ms;   /* Buffer nach Impact (muss Ballfenster abdecken) */

    /* Schlägerkopf-Chirp: instantane Geschwindigkeit v_start -> v_end über
     * chirp_ms, endend am Impact. v_start == v_end => konstanter Ton. */
    float club_v_start;
    float club_v_end;
    float club_chirp_ms;
    float club_amp;         /* 0 => Schläger aus */

    /* Ball-Ton: konstante Geschwindigkeit, Amplitudenabfall exp(-t/tau). */
    float ball_v;
    float ball_start_ms;    /* Beginn nach Impact (z. B. +3 ms) */
    float ball_duration_ms;
    float ball_amp;         /* 0 => kein Ball (Edge-Case "kein Ball-Peak") */
    float ball_decay_tau_ms;

    /* Zweiter Ball-Ton (Doppel-Peak-Edge-Case). amp2 == 0 => aus. */
    float ball2_v;
    float ball2_amp;

    /* Impact-Knack (kurzer gedämpfter Burst ab t=0). */
    float impact_amp;
    float impact_ms;        /* Dauer */
    float impact_tau_ms;

    /* Störungen */
    float noise_rms;        /* weißes Rauschen (Uniform, Ziel-RMS) */
    float hum_amp;
    float hum_hz;           /* 50 */

    /* Clipping (Edge-Case Übersteuerung): hart auf [-clip_level, clip_level]. */
    int   clip;
    float clip_level;

    unsigned seed;          /* RNG-Seed für Reproduzierbarkeit */
} synth_params_t;

typedef struct {
    float *samples;         /* Länge n, vom Aufrufer mit synth_free freizugeben */
    size_t n;
    size_t impact_index;    /* Sampleindex des Impacts (= pre-Sampleanzahl) */
    float  sample_rate_hz;
} synth_shot_t;

/* Konservative Default-Parameter (realistischer Schuss, moderater SNR). */
void synth_defaults(synth_params_t *p);

/* Erzeugt einen Schuss. Alloziert out->samples. Rückgabe 0 bei Erfolg. */
int  synth_generate(const synth_params_t *p, synth_shot_t *out);

/* Gibt out->samples frei und nullt die Struktur. */
void synth_free(synth_shot_t *out);

#ifdef __cplusplus
}
#endif
#endif /* LM_SYNTH_H */
