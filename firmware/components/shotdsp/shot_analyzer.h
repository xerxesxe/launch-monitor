/*
 * shot_analyzer.h — Kern-Algorithmus: Schläger- und Ballgeschwindigkeit,
 *                   Smash-Faktor, Confidence, Verwerfungsgründe.
 *
 * Nimmt ein eingefrorenes Impact-Fenster (reelle ADC-Samples) plus den
 * Impact-Sampleindex und liefert die Messwerte ZUM IMPACT-ZEITPUNKT.
 *
 * ZENTRALE ÄNDERUNG GEGENÜBER DER ÜBERGABE (ADR-4/ADR-6):
 * Die Übergabe forderte für den Schläger "höchsten gültigen Peak … Median über
 * die letzten 3 Spektren" — das ist in sich widersprüchlich, und beide
 * Varianten messen systematisch zu langsam, weil der Schlägerkopf bis zum
 * Impact BESCHLEUNIGT (Median: -14,6 %, Maximum: -5,5 %; verifiziert).
 * Umgekehrt VERZÖGERT der Ball im Messfenster durch Luftwiderstand, sodass ein
 * Mittelwert die Abfluggeschwindigkeit unterschätzt.
 * Deshalb: lineare Regression über die Frames und Extrapolation auf t=0.
 * Das ist die Größe, die ein Launch-Monitor berichten soll.
 *
 * ALLOKATIONSFREI (ADR-14): alle Puffer über shot_scratch_t.
 * FENSTERUNG (ADR-5): Frames müssen VOLLSTÄNDIG im jeweiligen Fenster liegen,
 * nicht nur ihre Mitte — sonst leckt Schlägerenergie ins Ballfenster.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SHOTDSP_SHOT_ANALYZER_H
#define SHOTDSP_SHOT_ANALYZER_H

#include <stddef.h>
#include "spectrogram.h"
#include "confidence.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Schätzer für die Geschwindigkeit aus den Frame-Messungen eines Fensters. */
typedef enum {
    SHOT_EST_FIT    = 0,   /* lineare Regression, extrapoliert auf t=0 (Default) */
    SHOT_EST_MAX    = 1,   /* höchste gemessene Geschwindigkeit im Fenster */
    SHOT_EST_MEDIAN = 2,   /* Median der letzten N Frames (Übergabe-Variante) */
    SHOT_EST_LAST   = 3,   /* impact-nächster Frame */
    SHOT_EST_FIT2   = 4    /* quadratische Regression (nichtlineare Beschleunigung) */
} shot_estimator_t;

/* Warum ein Ereignis verworfen wurde — für Diagnose am Abschlagplatz und
 * für die Fehlauslösungs-Statistik (Übergabe Abschnitt 9). */
typedef enum {
    SHOT_OK = 0,
    SHOT_REJ_BAD_ARGS,
    SHOT_REJ_SPECTROGRAM,
    SHOT_REJ_NO_BALL_PEAK,       /* kein gültiger Peak im Ballfenster */
    SHOT_REJ_BALL_INCONSISTENT,  /* Peak nicht über genug Frames gestützt */
    SHOT_REJ_HARMONIC,           /* Ball ~ 2x Schläger -> ADC-Kompression */
    SHOT_REJ_PHANTOM_SAME_BIN    /* Ball == Schläger -> Dauerton, kein Schlag */
} shot_reject_t;

typedef struct {
    /* FFT / Zeitbasis */
    int   fft_size;
    int   fft_hop;
    float sample_rate_hz;
    float doppler_hz_per_mps;

    /* Fenster relativ zum Impact [ms]; Frames müssen vollständig hineinpassen */
    float club_win_start_ms;
    float club_win_end_ms;
    float ball_win_start_ms;
    float ball_win_end_ms;

    /* Schätzer */
    shot_estimator_t club_estimator;
    shot_estimator_t ball_estimator;
    int   club_median_spectra;   /* nur für SHOT_EST_MEDIAN */
    int   club_min_frames_fit;
    int   ball_min_frames_fit;
    float club_slope_min, club_slope_max;   /* [m/s pro ms] */
    float ball_slope_min, ball_slope_max;

    /* Filter / Peak-Kriterien */
    float clutter_cutoff_hz;
    float ball_min_hz;
    float peak_snr_db;
    float peak_abs_min_mag;

    /* Konsistenz / Plausibilität */
    float speed_tol_ms;
    int   ball_min_consist;
    float club_v_min, club_v_max;
    float ball_v_min, ball_v_max;
    float smash_min, smash_max;

    /* Fehlmessungs-Abweisung */
    int   harmonic_reject;
    float harmonic_tol_ms;
    int   phantom_same_bin_reject;

    /* Confidence */
    conf_config_t conf;

    /* Cosinus-Korrektur (Phase 3, von der iPhone-App). 0 = keine Korrektur. */
    float cosine_correction_deg;
} shot_config_t;

/* Arbeitspuffer. Größen über die Makros unten, statisch deklarierbar. */
typedef struct {
    sg_scratch_t *sg;         /* initialisiertes Spektrogramm-Scratch */
    float *peak_scratch;      /* >= SG_BINS(fft_size) */
    float *t_ms;              /* >= max_frames */
    float *v;                 /* >= max_frames */
    float *snr;               /* >= max_frames */
    int   *bin;               /* >= max_frames */
    int   *frame_sel;         /* >= max_frames — Frame-Vorauswahl (ADR-54) */
    int    max_frames;
} shot_scratch_t;

#define SHOT_SCRATCH_DEFINE(name, sg_ptr, FFT, FRAMES)                        \
    static float name##_pk[SG_BINS(FFT)];                                     \
    static float name##_t[FRAMES];                                            \
    static float name##_v[FRAMES];                                            \
    static float name##_s[FRAMES];                                            \
    static int   name##_b[FRAMES];                                            \
    static int   name##_fs[FRAMES];                                           \
    static shot_scratch_t name = { (sg_ptr), name##_pk, name##_t, name##_v,   \
                                   name##_s, name##_b, name##_fs, (FRAMES) }

typedef struct {
    int   valid;             /* 1 = Ballgeschwindigkeit gemessen */
    int   has_club;          /* 1 = Schlägergeschwindigkeit gemessen */
    shot_reject_t reject;    /* SHOT_OK oder Grund der Verwerfung */

    float club_speed_ms;     /* zum Impact-Zeitpunkt (extrapoliert) */
    float ball_speed_ms;     /* Abfluggeschwindigkeit (extrapoliert auf t=0) */
    float smash;             /* nur wenn valid && has_club */
    int   smash_uncertain;   /* Smash außerhalb [smash_min, smash_max] */

    float conf_club;         /* 0.0–1.0 */
    float conf_ball;

    /* Diagnose (Debug-Ausgabe, Tuning am Aufbau) */
    int   fft_frames;        /* tatsächlich gerechnete FFTs (ADR-54) */
    int   club_frames, ball_frames;
    float club_slope_ms_per_ms, ball_slope_ms_per_ms;
    float club_fit_quality, ball_fit_quality;   /* R^2, 0..1 */
    float club_snr_db, ball_snr_db;
} shot_result_t;

/* Konservative Defaults aus shot_tuning.h. */
void shot_config_defaults(shot_config_t *cfg);

/* Ein Impact-Fenster auswerten. Alloziert nichts.
 * Rückgabe 0 wenn die Auswertung lief (auch wenn verworfen -> out->reject),
 * <0 bei ungültigen Argumenten oder Spektrogramm-Fehler. */
int shot_analyze(const float *samples, size_t n, size_t impact_index,
                 const shot_config_t *cfg, shot_scratch_t *scratch,
                 shot_result_t *out);

/* Klartext zum Verwerfungsgrund (für Serial/MQTT-Diagnose). */
const char *shot_reject_str(shot_reject_t r);

/* Cosinus-Korrektur (Phase 3): radial gemessen -> wahre Geschwindigkeit.
 * Der Korrekturfaktor wird auf max_factor begrenzt; ohne Begrenzung wächst
 * 1/cos gegen unendlich (89° ergäbe aus 60 m/s über 3400 m/s) und ab 90°
 * lieferte die alte Implementierung still den unkorrigierten Wert (ADR-20).
 * Rückgabe 0 bei Erfolg, <0 wenn der Winkel die Grenze überschreitet —
 * *out enthält dann den ungekorrigierten Wert. */
int shot_cosine_correct(float radial_ms, float angle_deg, float max_factor,
                        float *out);

#ifdef __cplusplus
}
#endif
#endif /* SHOTDSP_SHOT_ANALYZER_H */
