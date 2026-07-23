/*
 * spectrogram.h — Plattformunabhängige STFT / Spektrogramm-Berechnung
 *
 * Interface-Prinzip (siehe Übergabe Abschnitt 9): "Samples rein, Spektrogramm
 * raus". Aktuell reelle FFT (1 Kanal, CDM324). Eine komplexe I/Q-Variante
 * (z. B. K-LC2) kann als zusätzliche Compute-Funktion ergänzt werden, ohne
 * die downstream-Analyse zu ändern — sie liefert dann ein vorzeichenbehaftetes
 * Spektrum (positive/negative Doppler getrennt).
 *
 * Keine ESP-IDF-Abhängigkeiten -> auf dem Host kompilier- und testbar.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SHOTDSP_SPECTROGRAM_H
#define SHOTDSP_SPECTROGRAM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int   fft_size;        /* z. B. 1024 */
    int   hop;             /* z. B. 512 (50 % Overlap) */
    float sample_rate_hz;  /* z. B. 40000 */
} sg_params_t;

typedef struct {
    int    n_frames;       /* Anzahl Zeitframes */
    int    n_bins;         /* fft_size/2 + 1 (reelle FFT) */
    int    hop;
    float  sample_rate_hz;
    float *mag;            /* n_frames * n_bins, lineare Magnitude, row-major */
} sg_spectrogram_t;

/* Hann-gefenstertes Magnituden-Spektrogramm aus reellen Samples berechnen.
 * Rückgabe 0 bei Erfolg. out->mag wird alloziert und gehört dem Aufrufer
 * (mit sg_free freigeben). */
int  sg_compute(const float *samples, size_t n,
                const sg_params_t *p, sg_spectrogram_t *out);

/* Gibt out->mag frei und nullt die Struktur. */
void sg_free(sg_spectrogram_t *sg);

/* Mittenfrequenz eines Bins [Hz]: bin * sample_rate / fft_size. */
float sg_bin_hz(const sg_spectrogram_t *sg, int bin);

/* Zeit der Framemitte [ms] relativ zum ersten Sample. */
float sg_frame_time_ms(const sg_spectrogram_t *sg, int frame);

/* Magnitude an (frame, bin). Keine Bounds-Prüfung (Hot Path). */
float sg_mag_at(const sg_spectrogram_t *sg, int frame, int bin);

#ifdef __cplusplus
}
#endif
#endif /* SHOTDSP_SPECTROGRAM_H */
