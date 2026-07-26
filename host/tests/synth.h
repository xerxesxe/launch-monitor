/*
 * synth.h — In-Memory-Synthese synthetischer Doppler-Schüsse für Host-Tests.
 *
 * Deterministisch, keine Datei-I/O. Bildet dasselbe Signalmodell wie
 * host/tools/synth_shot.py ab; test_synth_xcheck.c hält beide gegeneinander
 * fest, damit sie nicht unbemerkt auseinanderlaufen (ADR-21).
 *
 * PHYSIK-VERBESSERUNGEN GEGENÜBER DEM ERSTEN STAND (ADR-22):
 *  - Ball VERZÖGERT im Fenster (Luftwiderstand: ~1,0 m/s über 60 ms bei
 *    60 m/s, ~2,3 m/s bei 90 m/s). Vorher war der Ball ein stationärer Ton,
 *    wodurch die Konsistenzprüfung nie unter Druck stand.
 *  - Amplitudenabfall nach der Radargleichung (~1/R^2) statt einer viel zu
 *    langsamen Exponentialfunktion (Faktor 4,7 zu optimistisch).
 *  - Schläger optional mit Krümmung (nichtlineare Beschleunigung), um den
 *    linearen Regressionsschätzer gegen eine nichtlineare Wahrheit zu testen.
 *  - Getrennte RNG-Ströme für Knack und Rauschen: vorher verschob das Ändern
 *    von impact_amp den gesamten Rauschstrom, sodass ein Test, der nur die
 *    Knack-Amplitude variieren wollte, faktisch auch das Rauschen variierte.
 *  - Momentanfrequenz per Phasenakkumulation statt geschlossener Formel —
 *    dadurch ist jedes Geschwindigkeitsprofil darstellbar.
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
    float sample_rate_hz;
    float hz_per_mps;

    /* Zeitachse relativ zum Impact */
    float pre_impact_ms;
    float post_impact_ms;

    /* Schlägerkopf: v(t) = club_v_end + slope*t + curv*t^2, t in ms <= 0,
     * slope = (club_v_end - club_v_start)/club_chirp_ms.
     * curv != 0 modelliert nichtlineare Beschleunigung. */
    float club_v_start;
    float club_v_end;          /* Geschwindigkeit AM IMPACT (Ground Truth) */
    float club_chirp_ms;
    float club_curv;           /* [m/s pro ms^2], 0 = linear */
    float club_amp;
    /* Durchschwung: der Schlägerkopf bewegt sich nach dem Impact weiter.
     * Ohne das gibt es nach dem Impact kein Schlägersignal und damit auch
     * keine Harmonische im Ballfenster — der Fall waere untestbar. */
    float club_follow_ms;

    /* Ball: v(t) = ball_v + ball_decel*t, t in ms >= ball_start_ms.
     * ball_decel < 0 = realistische Verzögerung.
     * ball_v ist die ABFLUGgeschwindigkeit bei t=0 (Ground Truth). */
    float ball_v;
    float ball_decel;          /* [m/s pro ms], z. B. -0,017 bei 60 m/s */
    float ball_start_ms;
    float ball_duration_ms;
    float ball_amp;
    /* Amplitudenabfall: 0 = konstant, sonst 1/R^2 mit Startabstand r0_m. */
    float ball_r0_m;

    /* Zweiter Ball-Ton (Doppel-Peak-Edge-Case). Faellt genauso ab wie der
     * erste — ein Distraktor ohne Abfall waere physikalisch unfair und
     * wuerde den Schaetzer kuenstlich hart pruefen. */
    float ball2_v;
    float ball2_amp;

    /* Impact-Knack */
    float impact_amp;
    float impact_ms;
    float impact_tau_ms;

    /* Störungen */
    float noise_rms;
    float hum_amp;
    float hum_hz;

    /* Harmonische (simuliert ADC-/Verstärker-Kompression) */
    float club_h2_amp;         /* Amplitude der 2. Harmonischen des Schlägers */

    /* Clipping */
    int   clip;
    float clip_level;

    unsigned seed;             /* Rauschen */
    unsigned seed_impact;      /* Knack — getrennter Strom (ADR-22) */
} synth_params_t;

typedef struct {
    float *samples;
    size_t n;
    size_t impact_index;
    float  sample_rate_hz;
} synth_shot_t;

/* Realistische Defaults, Geometrie aus shot_tuning.h. */
void synth_defaults(synth_params_t *p);

/* Physikalisch korrekte Ballverzögerung [m/s pro ms] für eine gegebene
 * Geschwindigkeit (Luftwiderstand, Standard-Golfball).
 * Cd=0,25 · d=42,7 mm · m=45,93 g · rho=1,225 kg/m^3 */
float synth_ball_decel(float v_ms);

int  synth_generate(const synth_params_t *p, synth_shot_t *out);
void synth_free(synth_shot_t *out);

#ifdef __cplusplus
}
#endif
#endif /* LM_SYNTH_H */
