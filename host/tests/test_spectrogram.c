/*
 * test_spectrogram.c — Unit-Tests für sg_compute (Übergabe Abschnitt 3).
 *
 * Bleibt RED bis Schritt 3 (spectrogram.c ist Stub). Definiert:
 *  - korrekte Geometrie (n_bins, n_frames)
 *  - Energiekonzentration eines reinen Tons im erwarteten Bin
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "spectrogram.h"
#include "test_util.h"

#include <math.h>
#include <stdlib.h>

#ifndef TPI
#define TPI 6.283185307179586
#endif

int main(void)
{
    T_BEGIN;
    const double fs = 40000.0;
    const double f_tone = 9660.0;          /* 60 m/s */
    const size_t n = 4096;

    float *sig = (float *)malloc(n * sizeof(float));
    for (size_t i = 0; i < n; ++i)
        sig[i] = (float)sin(TPI * f_tone * (double)i / fs);

    sg_params_t p = { .fft_size = 1024, .hop = 512, .sample_rate_hz = 40000.0f };
    sg_spectrogram_t sg;
    int rc = sg_compute(sig, n, &p, &sg);

    T_CHECK(rc == 0, "sg_compute erfolgreich");
    T_CHECK(sg.n_bins == 513, "n_bins = fft/2 + 1");
    /* n_frames = floor((n - fft)/hop) + 1 = (4096-1024)/512 + 1 = 7 */
    T_CHECK(sg.n_frames == 7, "n_frames = 7");

    if (rc == 0 && sg.n_frames > 0) {
        int frame = sg.n_frames / 2;      /* stationärer Ton -> mittlerer Frame */
        int peak_bin = 0; float peak_mag = -1.0f;
        for (int b = 0; b < sg.n_bins; ++b) {
            float m = sg_mag_at(&sg, frame, b);
            if (m > peak_mag) { peak_mag = m; peak_bin = b; }
        }
        int expect_bin = (int)lround(f_tone / (fs / 1024.0)); /* ~247 */
        T_CHECK(abs(peak_bin - expect_bin) <= 2, "Peak-Bin ~ Tonfrequenz");
        T_NEAR(sg_bin_hz(&sg, peak_bin), f_tone, 60.0, "bin_hz am Peak ~ 9660 Hz");
    }

    sg_free(&sg);
    free(sig);
    T_END("test_spectrogram");
}
