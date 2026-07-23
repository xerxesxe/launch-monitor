/*
 * test_peak.c — Unit-Tests für die Peak-Bausteine (Übergabe Abschnitt 3/4).
 *
 * Bleibt RED bis Schritt 3 (peak.c ist noch Stub). Definiert:
 *  - Parabelinterpolation (Sub-Bin-Offset)
 *  - Median-Rauschteppich (robust gegen Ausreißer)
 *  - Bandbegrenzte Peak-Suche mit SNR-Schwelle
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "peak.h"
#include "test_util.h"

#include <string.h>

int main(void)
{
    T_BEGIN;

    /* --- Parabelinterpolation --- */
    /* Symmetrischer Peak -> Offset 0. */
    T_NEAR(peak_parabolic_offset(1.0f, 4.0f, 1.0f), 0.0, 1e-6, "parabola symmetric");
    /* (ym1 - yp1) / (2*(ym1 - 2*y0 + yp1)) = (0-0.5)/(2*(0-2+0.5)) = 0.16667 */
    T_NEAR(peak_parabolic_offset(0.0f, 1.0f, 0.5f), 0.166667, 1e-4, "parabola asymmetric");

    /* --- Median-Rauschteppich (Ausreißer 100 darf nicht ziehen) --- */
    {
        float spec[8] = {1, 2, 3, 4, 5, 6, 7, 100};
        T_NEAR(peak_noise_floor(spec, 8), 4.5, 1e-6, "noise floor = median 4.5");
    }

    /* --- Peak-Suche: FFT 1024 @ 40 kHz -> bin_hz = 39.0625 --- */
    const int   N = 513;              /* 1024/2 + 1 */
    const float BINHZ = 40000.0f / 1024.0f;

    /* (a) gültiger Ball-Peak bei ~9648 Hz (bin 247) über flachem Floor. */
    {
        float spec[513];
        for (int i = 0; i < N; ++i) spec[i] = 1.0f;
        spec[246] = 50.0f; spec[247] = 100.0f; spec[248] = 50.0f; /* SNR = 40 dB */
        peak_t pk;
        int found = peak_find(spec, N, BINHZ, 2500.0f, 20000.0f, 10.0f, &pk);
        T_CHECK(found == 1, "in-band peak gefunden");
        T_CHECK(pk.bin == 247, "peak bin 247");
        T_NEAR(pk.freq_hz, 247.0 * BINHZ, 20.0, "peak freq ~ 9648 Hz");
    }

    /* (b) Peak unterhalb des Bandes (~1016 Hz) wird ignoriert. */
    {
        float spec[513];
        for (int i = 0; i < N; ++i) spec[i] = 1.0f;
        spec[26] = 100.0f; /* ~1016 Hz, unter ball_min 2500 */
        peak_t pk;
        int found = peak_find(spec, N, BINHZ, 2500.0f, 20000.0f, 10.0f, &pk);
        T_CHECK(found == 0, "sub-band peak verworfen");
    }

    /* (c) In-Band-Peak unter SNR-Schwelle wird verworfen (2x Floor = 6 dB < 10). */
    {
        float spec[513];
        for (int i = 0; i < N; ++i) spec[i] = 1.0f;
        spec[247] = 2.0f;
        peak_t pk;
        int found = peak_find(spec, N, BINHZ, 2500.0f, 20000.0f, 10.0f, &pk);
        T_CHECK(found == 0, "low-SNR peak verworfen");
    }

    T_END("test_peak");
}
