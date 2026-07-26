/*
 * test_peak.c — Unit-Tests für die Peak-Bausteine.
 *
 * Deckt jetzt zusätzlich ab: absoluter Energieboden, Fehlerpropagierung des
 * Rauschteppichs, Clamping der Parabelinterpolation, Quickselect-Median bei
 * gerader/ungerader Länge, I/Q-Bandprüfung mit signierten Frequenzen.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "peak.h"
#include "shot_tuning.h"
#include "test_util.h"

#include <math.h>
#include <string.h>

#define NB    513
#define BINHZ (40000.0f / 1024.0f)          /* 39,0625 */

static float scratch[2048];

static peak_spectrum_t mk(const float *mag)
{
    peak_spectrum_t s = { mag, NB, 1024, 0, BINHZ };
    return s;
}
static peak_criteria_t crit(float lo, float hi, float snr)
{
    peak_criteria_t c = { lo, hi, snr, LM_PEAK_ABS_MIN_MAG };
    return c;
}

int main(void)
{
    T_BEGIN;

    /* --- Parabelinterpolation --- */
    T_NEAR(peak_parabolic_offset(1.0f, 4.0f, 1.0f), 0.0, 1e-6, "parabola symmetric");
    T_NEAR(peak_parabolic_offset(0.0f, 1.0f, 0.5f), 0.166667, 1e-4, "parabola asymmetric");
    /* Vorzeichen: rechter Nachbar größer -> Scheitel liegt rechts (positiv). */
    T_CHECK(peak_parabolic_offset(0.0f, 1.0f, 0.8f) > 0.0f, "parabola Vorzeichen rechts");
    T_CHECK(peak_parabolic_offset(0.8f, 1.0f, 0.0f) < 0.0f, "parabola Vorzeichen links");
    /* Clamping: entartetes Tal darf nicht ausbrechen (vorher ungetestet). */
    T_CHECK(fabsf(peak_parabolic_offset(10.0f, 0.0f, 10.0f)) <= 0.5f, "parabola Tal geklemmt");
    T_CHECK(fabsf(peak_parabolic_offset(1.0f, 1.0f, 100.0f)) <= 0.5f, "parabola geklemmt +");
    T_CHECK(fabsf(peak_parabolic_offset(100.0f, 1.0f, 1.0f)) <= 0.5f, "parabola geklemmt -");
    T_NEAR(peak_parabolic_offset(0.0f, 0.0f, 0.0f), 0.0, 1e-9, "parabola flach -> 0");

    /* --- Median-Rauschteppich --- */
    {
        float out = -1.0f;
        float odd[5]  = {5, 1, 4, 2, 3};
        T_CHECK(peak_noise_floor(odd, 5, scratch, &out) == 0, "noise_floor rc ok (odd)");
        T_NEAR(out, 3.0, 1e-6, "Median ungerade = 3");
        float even[4] = {4, 1, 3, 2};
        T_CHECK(peak_noise_floor(even, 4, scratch, &out) == 0, "noise_floor rc ok (even)");
        T_NEAR(out, 2.5, 1e-6, "Median gerade = 2,5");
        float one[1] = {7};
        T_CHECK(peak_noise_floor(one, 1, scratch, &out) == 0, "noise_floor n=1");
        T_NEAR(out, 7.0, 1e-6, "Median n=1 = 7");
        /* Ausreißer darf nicht ziehen */
        float outl[8] = {1, 2, 3, 4, 5, 6, 7, 1000};
        peak_noise_floor(outl, 8, scratch, &out);
        T_NEAR(out, 4.5, 1e-6, "Median robust gegen Ausreisser");
        /* Fehler ist vom Wert unterscheidbar (ADR-18) */
        T_CHECK(peak_noise_floor(NULL, 8, scratch, &out) < 0, "noise_floor NULL -> rc<0");
        T_CHECK(peak_noise_floor(outl, 8, NULL, &out) < 0, "noise_floor ohne scratch -> rc<0");
        T_CHECK(peak_noise_floor(outl, 0, scratch, &out) < 0, "noise_floor n=0 -> rc<0");
    }

    /* --- Peak-Suche: gültiger Ball-Peak --- */
    {
        float sp[NB];
        for (int i = 0; i < NB; ++i) sp[i] = 1.0f;
        sp[246] = 50.0f; sp[247] = 100.0f; sp[248] = 50.0f;   /* SNR = 40 dB */
        peak_spectrum_t s = mk(sp);
        peak_criteria_t c = crit(2500.0f, 20000.0f, LM_PEAK_SNR_DB);
        peak_t pk;
        T_CHECK(peak_find(&s, &c, scratch, &pk) == 1, "in-band peak gefunden");
        T_CHECK(pk.bin == 247, "peak bin 247");
        T_NEAR(pk.freq_hz, 247.0 * BINHZ, 20.0, "peak freq ~ 9648 Hz");
        T_NEAR(pk.snr_db, 40.0, 0.5, "snr ~ 40 dB");
        T_NEAR(pk.noise_floor, 1.0, 1e-4, "noise_floor gemeldet");
    }

    /* --- Bandgrenzen --- */
    {
        float sp[NB];
        for (int i = 0; i < NB; ++i) sp[i] = 1.0f;
        sp[26] = 100.0f;                                  /* ~1016 Hz */
        peak_spectrum_t s = mk(sp);
        peak_criteria_t c = crit(2500.0f, 20000.0f, LM_PEAK_SNR_DB);
        peak_t pk;
        T_CHECK(peak_find(&s, &c, scratch, &pk) == 0, "sub-band peak verworfen");
        /* Mit passendem Band muss derselbe Peak gefunden werden — sonst
         * würde die Assertion oben auch bei kaputter Bandlogik halten. */
        peak_criteria_t c2 = crit(900.0f, 20000.0f, LM_PEAK_SNR_DB);
        T_CHECK(peak_find(&s, &c2, scratch, &pk) == 1, "mit passendem Band gefunden");
        T_CHECK(pk.bin == 26, "bin 26 im erweiterten Band");
    }

    /* --- SNR-Schwelle --- */
    {
        float sp[NB];
        for (int i = 0; i < NB; ++i) sp[i] = 1.0f;
        sp[247] = 2.0f;                                   /* 6 dB < 14 dB */
        peak_spectrum_t s = mk(sp);
        peak_t pk;
        peak_criteria_t c = crit(2500.0f, 20000.0f, LM_PEAK_SNR_DB);
        T_CHECK(peak_find(&s, &c, scratch, &pk) == 0, "low-SNR peak verworfen");
        peak_criteria_t lax = crit(2500.0f, 20000.0f, 3.0f);
        T_CHECK(peak_find(&s, &lax, scratch, &pk) == 1, "bei 3 dB Schwelle akzeptiert");
    }

    /* --- Absoluter Energieboden (ADR-7b) ---
     * Signalfreies Spektrum mit winzigem "Peak": relativ 40 dB, absolut
     * bedeutungslos. Ohne den Boden wäre das ein Phantom-Peak. */
    {
        float sp[NB];
        for (int i = 0; i < NB; ++i) sp[i] = 1e-7f;
        sp[246] = 5e-6f; sp[247] = 1e-5f; sp[248] = 5e-6f;
        peak_spectrum_t s = mk(sp);
        peak_t pk;
        peak_criteria_t c = crit(2500.0f, 20000.0f, LM_PEAK_SNR_DB);
        T_CHECK(peak_find(&s, &c, scratch, &pk) == 0,
                "numerisches Rundungsrauschen verworfen (absoluter Boden)");
        /* Kontrolle: derselbe Peak mit realer Amplitude wird akzeptiert. */
        for (int i = 0; i < NB; ++i) sp[i] = 1.0f;
        sp[246] = 50.0f; sp[247] = 100.0f; sp[248] = 50.0f;
        T_CHECK(peak_find(&s, &c, scratch, &pk) == 1, "realer Peak akzeptiert");
    }

    /* --- Randfälle --- */
    {
        float flat[NB];
        for (int i = 0; i < NB; ++i) flat[i] = 1.0f;
        peak_spectrum_t s = mk(flat);
        peak_criteria_t c = crit(2500.0f, 20000.0f, LM_PEAK_SNR_DB);
        peak_t pk;
        T_CHECK(peak_find(&s, &c, scratch, &pk) == 0, "flaches Spektrum -> kein Peak");

        float zero[NB]; memset(zero, 0, sizeof(zero));
        peak_spectrum_t s0 = mk(zero);
        T_CHECK(peak_find(&s0, &c, scratch, &pk) == 0, "Nullspektrum -> kein Peak");
        T_CHECK(!isnan(pk.freq_hz), "kein NaN im Nullfall");

        /* Plateau: zwei gleich hohe Nachbarbins -> mittig aufloesen */
        float pl[NB];
        for (int i = 0; i < NB; ++i) pl[i] = 1.0f;
        pl[247] = 100.0f; pl[248] = 100.0f;
        peak_spectrum_t sp2 = mk(pl);
        T_CHECK(peak_find(&sp2, &c, scratch, &pk) == 1, "Plateau gefunden");
        T_CHECK(pk.bin == 247, "Plateau -> linker Bin");
        T_NEAR(pk.freq_hz, 247.5 * BINHZ, 1.0, "Plateau interpoliert mittig");

        /* Fehlerargumente */
        T_CHECK(peak_find(NULL, &c, scratch, &pk) < 0, "spectrum NULL -> rc<0");
        T_CHECK(peak_find(&s, NULL, scratch, &pk) < 0, "criteria NULL -> rc<0");
        T_CHECK(peak_find(&s, &c, NULL, &pk) < 0, "scratch NULL -> rc<0");
        peak_spectrum_t tiny = { flat, 2, 1024, 0, BINHZ };
        T_CHECK(peak_find(&tiny, &c, scratch, &pk) < 0, "n_bins=2 -> rc<0");
        peak_spectrum_t nostep = { flat, NB, 1024, 0, 0.0f };
        T_CHECK(peak_find(&nostep, &c, scratch, &pk) < 0, "bin_hz=0 -> rc<0");
    }

    /* --- I/Q-Vorbereitung: signierte Bandprüfung (ADR-16) --- */
    {
        /* Zweiseitiges Spektrum, fft=1024, n_bins=1024.
         * Bin 800 entspricht (800-1024)*39,0625 = -8750 Hz. */
        static float sp[1024];
        for (int i = 0; i < 1024; ++i) sp[i] = 1.0f;
        sp[799] = 50.0f; sp[800] = 100.0f; sp[801] = 50.0f;
        peak_spectrum_t s = { sp, 1024, 1024, 1, BINHZ };
        peak_t pk;
        T_NEAR(peak_bin_hz(&s, 800), -8750.0, 1.0, "negativer Doppler abgebildet");
        T_NEAR(peak_bin_hz(&s, 224), 8750.0, 1.0, "positiver Doppler abgebildet");

        /* Nur positive Doppler suchen -> darf den negativen Peak NICHT finden */
        peak_criteria_t pos = crit(2500.0f, 20000.0f, LM_PEAK_SNR_DB);
        T_CHECK(peak_find(&s, &pos, scratch, &pk) == 0,
                "I/Q: negativer Peak nicht im positiven Band");
        /* Negatives Band -> findet ihn */
        peak_criteria_t neg = crit(-20000.0f, -2500.0f, LM_PEAK_SNR_DB);
        T_CHECK(peak_find(&s, &neg, scratch, &pk) == 1, "I/Q: negatives Band findet Peak");
        T_CHECK(pk.freq_hz < 0.0f, "I/Q: Frequenz ist negativ");
        T_NEAR(pk.freq_hz, -8750.0, 25.0, "I/Q: Frequenz ~ -8750 Hz");
    }

    T_END("test_peak");
}
