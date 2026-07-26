/*
 * spectrogram.h — Plattformunabhängige STFT / Spektrogramm-Berechnung.
 *
 * Interface-Prinzip: "Samples rein, Spektrogramm raus".
 *
 * ALLOKATIONSFREI (ADR-14): Alle Arbeitspuffer stellt der Aufrufer über
 * sg_scratch_t bereit. Auf dem MCU sind das statische Puffer — damit gibt es
 * im DSP-Pfad keinen malloc, keine Fragmentierung und keinen Ausfallmodus
 * "Schuss verschluckt wegen Heap".
 *
 * BACKEND-NAHT (ADR-15): sg_fft_forward() ist der einzige Punkt, an dem die
 * FFT ausgeführt wird. Die Referenz ist eine Radix-2-Cooley-Tukey mit
 * Twiddle-Tabelle. Für esp-dsp genügt es, diese eine Funktion hinter
 * SG_BACKEND_ESPDSP zu ersetzen; das Datenlayout ist bereits interleaved
 * complex (re,im,re,im,...), also genau das, was dsps_fft2r_fc32 erwartet.
 *
 * I/Q-VORBEREITUNG (ADR-16): sg_spectrogram_t trägt fft_size und two_sided
 * explizit, statt fft_size aus n_bins abzuleiten. Eine komplexe I/Q-Variante
 * liefert two_sided=1 und n_bins==fft_size; sg_bin_hz gibt dann
 * VORZEICHENBEHAFTETE Frequenzen zurück (negative Doppler = Bewegung zum
 * Radar hin). Downstream-Code muss deshalb Frequenzen, nicht Bin-Indizes,
 * als Bandgrenzen verwenden.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SHOTDSP_SPECTROGRAM_H
#define SHOTDSP_SPECTROGRAM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --- Puffergrößen (compilezeitfähig, für statische Deklaration) --------- */
#define SG_BINS(fft)              ((fft) / 2 + 1)
#define SG_CPLX_LEN(fft)          ((fft) * 2)      /* interleaved re,im */
#define SG_WIN_LEN(fft)           (fft)
#define SG_TWIDDLE_LEN(fft)       (fft)            /* fft/2 complex */
#define SG_MAG_LEN(fft, frames)   ((frames) * SG_BINS(fft))

/* Arbeitspuffer. Vom Aufrufer bereitgestellt, einmal per sg_init() gefüllt. */
typedef struct {
    int    fft_size;
    int    max_frames;
    float *cplx;      /* SG_CPLX_LEN(fft_size)   — FFT-Arbeitsbereich */
    float *win;       /* SG_WIN_LEN(fft_size)    — Hann, von sg_init gefüllt */
    float *twiddle;   /* SG_TWIDDLE_LEN(fft_size)— von sg_init gefüllt */
    float *mag;       /* SG_MAG_LEN(fft, frames) — Ergebnis-Spektrogramm */
    int    ready;     /* von sg_init gesetzt */
} sg_scratch_t;

/* Bequeme statische Deklaration eines Scratch-Blocks (MCU und Host). */
#define SG_SCRATCH_DEFINE(name, FFT, FRAMES)                                  \
    static float name##_cplx[SG_CPLX_LEN(FFT)];                               \
    static float name##_win[SG_WIN_LEN(FFT)];                                 \
    static float name##_tw[SG_TWIDDLE_LEN(FFT)];                              \
    static float name##_mag[SG_MAG_LEN(FFT, FRAMES)];                         \
    static sg_scratch_t name = { (FFT), (FRAMES), name##_cplx, name##_win,    \
                                 name##_tw, name##_mag, 0 }

typedef struct {
    int   fft_size;        /* explizit, NICHT aus n_bins abgeleitet */
    int   hop;
    float sample_rate_hz;

    /* Frame-Vorauswahl (ADR-54). frames == NULL = alle Frames rechnen.
     * frames != NULL mit n_frames_sel <= 0 ist ein FEHLER (-1), damit eine
     * leer gelaufene Auswahl nicht stumm zur Vollberechnung wird.
     *
     * Sonst: STRENG AUFSTEIGENDE globale Frame-Indizes; nur diese werden
     * transformiert. Der Analyzer nutzt das, weil er von 22 Frames im
     * 160-ms-Fenster nur die ~8 verwendet, die vollständig in einem
     * Messfenster liegen — die anderen 14 FFTs wären reine Heizung.
     *
     * LEBENSDAUER: sg_spectrogram_t.frame_idx zeigt auf dieses Array. Es muss
     * mindestens so lange leben wie das Spektrogramm, sonst rechnet die
     * Zeitabbildung auf Speicherresten. */
    const int *frames;
    int   n_frames_sel;
} sg_params_t;

typedef struct {
    int    n_frames;       /* GERECHNETE Frames (= n_frames_sel bei Auswahl) */
    int    n_bins;         /* einseitig: fft/2+1 · zweiseitig (I/Q): fft */
    int    fft_size;       /* explizit getragen (ADR-16) */
    int    hop;
    int    two_sided;      /* 0 = reelle FFT · 1 = komplexe I/Q-Variante */
    float  sample_rate_hz;
    const float *mag;      /* zeigt in scratch->mag, row-major */

    /* Abbildung Zeile -> globaler Frame-Index. NULL = Zeile i ist Frame i.
     * NUR sg_frame_time_ms()/sg_frame_start_ms() dürfen das auflösen — genau
     * deshalb darf Downstream-Code die Zeit nicht selbst rechnen (ADR-17). */
    const int *frame_idx;
} sg_spectrogram_t;

/* Hann-Fenster und Twiddle-Tabelle einmalig füllen. Muss vor sg_compute()
 * laufen. Rückgabe 0 bei Erfolg. */
int sg_init(sg_scratch_t *s);

/* Hann-gefenstertes Magnituden-Spektrogramm. Alloziert nichts.
 * Rückgabe 0 bei Erfolg, <0 bei Fehler (inkl. "mehr Frames als max_frames"). */
int sg_compute(const float *samples, size_t n, const sg_params_t *p,
               sg_scratch_t *s, sg_spectrogram_t *out);

/* Wie viele Frames sg_compute für n Samples erzeugen würde (<=0 wenn keine). */
int sg_frame_count(size_t n, int fft_size, int hop);

/* Mittenfrequenz eines Bins [Hz]. Bei two_sided VORZEICHENBEHAFTET. */
float sg_bin_hz(const sg_spectrogram_t *sg, int bin);

/* Zeit der Framemitte bzw. des Framebeginns [ms] ab erstem Sample.
 * `frame` ist der ZEILENINDEX im Spektrogramm; die Auflösung auf den globalen
 * Frame passiert hier drin (frame_idx).
 * EINZIGE Quelle für die Zeitabbildung — Downstream darf das nicht
 * nachrechnen (ADR-17). */
float sg_frame_time_ms(const sg_spectrogram_t *sg, int frame);
float sg_frame_start_ms(const sg_spectrogram_t *sg, int frame);

/* Dieselbe Zeitabbildung, aber ohne fertiges Spektrogramm — für die
 * Frame-Vorauswahl, die ja stattfinden muss, BEVOR gerechnet wird (ADR-54).
 * `frame` ist hier immer ein globaler Index.
 * sg_frame_time_ms()/sg_frame_start_ms() rufen genau diese Funktionen auf,
 * damit es bei einer Auswahl keine zweite, leicht abweichende Zeitformel gibt.
 * Das wäre der Fehler, der die Regression stumm verschieben würde. */
float sg_frame_start_ms_at(int frame, int hop, float sample_rate_hz);
float sg_frame_time_ms_at(int frame, int hop, int fft_size,
                          float sample_rate_hz);

/* Magnitude an (frame, bin). Keine Bounds-Prüfung (Hot Path). */
float sg_mag_at(const sg_spectrogram_t *sg, int frame, int bin);

/* Ein Frame als zusammenhängende Zeile (für peak_find). */
const float *sg_frame(const sg_spectrogram_t *sg, int frame);

#ifdef __cplusplus
}
#endif
#endif /* SHOTDSP_SPECTROGRAM_H */
