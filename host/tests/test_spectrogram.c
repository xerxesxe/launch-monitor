/*
 * test_spectrogram.c — Unit-Tests für sg_init / sg_compute.
 *
 * Prüft Geometrie, Energiekonzentration, Zeit-/Frequenzabbildung, die
 * allokationsfreie Scratch-API und die Fehlerpfade (die vorher ungetestet
 * waren und deren Guards eine Mutation überlebt hätten).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "spectrogram.h"
#include "test_util.h"

#include <math.h>
#include <stdlib.h>

#define FFT     1024
#define FRAMES  32
#define TPI     6.283185307179586

SG_SCRATCH_DEFINE(scr, FFT, FRAMES);

int main(void)
{
    T_BEGIN;
    const double fs = 40000.0;
    const double f_tone = 9660.0;          /* 60 m/s */
    const size_t n = 4096;

    float *sig = (float *)malloc(n * sizeof(float));
    T_CHECK(sig != NULL, "Testpuffer alloziert");
    if (!sig) T_END("test_spectrogram");
    for (size_t i = 0; i < n; ++i)
        sig[i] = (float)sin(TPI * f_tone * (double)i / fs);

    /* frames = NULL, n_frames_sel = 0 -> alle Frames rechnen (ADR-54). */
    sg_params_t p = { FFT, 512, 40000.0f, NULL, 0 };
    sg_spectrogram_t sg;

    /* --- sg_compute ohne sg_init muss scheitern (ADR-14) --- */
    T_CHECK(sg_compute(sig, n, &p, &scr, &sg) != 0, "ohne sg_init -> Fehler");

    T_CHECK(sg_init(&scr) == 0, "sg_init erfolgreich");

    /* --- Normalfall --- */
    int rc = sg_compute(sig, n, &p, &scr, &sg);
    T_CHECK(rc == 0, "sg_compute erfolgreich");
    T_CHECK(sg.n_bins == 513, "n_bins = fft/2 + 1");
    T_CHECK(sg.n_frames == 7, "n_frames = (4096-1024)/512+1 = 7");
    T_CHECK(sg.fft_size == FFT, "fft_size explizit getragen");
    T_CHECK(sg.two_sided == 0, "reelle FFT -> two_sided = 0");
    T_CHECK(sg.mag != NULL, "mag zeigt in den Scratch");
    T_CHECK(sg_frame_count(n, FFT, 512) == 7, "sg_frame_count konsistent");

    if (rc == 0) {
        int frame = sg.n_frames / 2;
        int peak_bin = 0; float peak_mag = -1.0f;
        for (int b = 0; b < sg.n_bins; ++b) {
            float m = sg_mag_at(&sg, frame, b);
            if (m > peak_mag) { peak_mag = m; peak_bin = b; }
        }
        int expect_bin = (int)lround(f_tone / (fs / FFT));   /* ~247 */
        T_CHECK(abs(peak_bin - expect_bin) <= 1, "Peak-Bin trifft die Tonfrequenz");
        T_NEAR(sg_bin_hz(&sg, peak_bin), f_tone, 40.0, "bin_hz am Peak ~ 9660 Hz");

        /* Energiekonzentration: der Peak muss den Median klar dominieren.
         * Das fängt ein vertauschtes/fehlendes Fenster, was eine reine
         * Bin-Positionsprüfung nicht tut. */
        float sum = 0.0f;
        for (int b = 0; b < sg.n_bins; ++b) sum += sg_mag_at(&sg, frame, b);
        T_CHECK(peak_mag > 0.25f * sum, "Peak traegt >25% der Spektralsumme");

        /* Hann-Fenster: Nachbarbins ~ halbe Peak-Amplitude, weiter weg
         * praktisch nichts. Ein Rechteckfenster hat deutlich breitere
         * Leckage -> diese Assertion trennt die beiden. */
        float far = 0.0f;
        for (int b = 0; b < sg.n_bins; ++b)
            if (abs(b - peak_bin) > 3 && sg_mag_at(&sg, frame, b) > far)
                far = sg_mag_at(&sg, frame, b);
        T_CHECK(far < 0.02f * peak_mag, "Hann: Fernleckage < 2% (Rechteck waere hoeher)");

        /* Zeitabbildung — einzige Quelle (ADR-17) */
        T_NEAR(sg_frame_start_ms(&sg, 0), 0.0, 1e-4, "Frame 0 startet bei 0 ms");
        T_NEAR(sg_frame_time_ms(&sg, 0), 12.8, 1e-3, "Frame 0 Mitte bei 12,8 ms");
        T_NEAR(sg_frame_start_ms(&sg, 1), 12.8, 1e-3, "Frame 1 startet bei 12,8 ms");
        T_NEAR(sg_frame_time_ms(&sg, 1) - sg_frame_time_ms(&sg, 0), 12.8, 1e-3,
               "Frame-Abstand = hop");
        T_NEAR(sg_frame(&sg, 2)[10], sg_mag_at(&sg, 2, 10), 0.0, "sg_frame == sg_mag_at");
    }

    /* --- Fehlerpfade (vorher ungetestet) --- */
    { sg_params_t q = p; q.fft_size = 1000;
      T_CHECK(sg_compute(sig, n, &q, &scr, &sg) != 0, "fft_size keine 2^n -> Fehler"); }
    { sg_params_t q = p; q.hop = 0;
      T_CHECK(sg_compute(sig, n, &q, &scr, &sg) != 0, "hop = 0 -> Fehler"); }
    { sg_params_t q = p; q.sample_rate_hz = 0.0f;
      T_CHECK(sg_compute(sig, n, &q, &scr, &sg) != 0, "sample_rate 0 -> Fehler"); }
    { sg_params_t q = p; q.fft_size = 512;   /* != scratch.fft_size */
      T_CHECK(sg_compute(sig, n, &q, &scr, &sg) != 0, "Scratch-Mismatch -> Fehler"); }
    T_CHECK(sg_compute(sig, 100, &p, &scr, &sg) != 0, "n < fft_size -> Fehler");
    T_CHECK(sg_compute(NULL, n, &p, &scr, &sg) != 0, "samples NULL -> Fehler");
    T_CHECK(sg_compute(sig, n, &p, NULL, &sg) != 0, "scratch NULL -> Fehler");

    /* Frame-Deckel statt Heap-Explosion: 32 Frames Scratch, 40 angefordert. */
    {
        size_t big = (size_t)FFT + 40u * 512u;
        float *b = (float *)calloc(big, sizeof(float));
        T_CHECK(b != NULL, "grosser Puffer alloziert");
        if (b) {
            T_CHECK(sg_frame_count(big, FFT, 512) > FRAMES, "Testfall uebersteigt max_frames");
            T_CHECK(sg_compute(b, big, &p, &scr, &sg) != 0,
                    "mehr Frames als max_frames -> Fehler statt Ueberlauf");
            free(b);
        }
    }

    /* --- Frame-Auswahl / Culling (ADR-54) -------------------------------
     *
     * DIE Kernzusage: Eine Auswahl liefert für die gewählten Frames GENAU
     * dasselbe wie die Vollberechnung — Magnituden bitgenau, Zeitachse am
     * globalen Index. Wäre das nicht so, verschöbe das Culling die Regression
     * im Analyzer, und zwar unsichtbar: die Zahlen blieben plausibel. */
    {
        static const int sel[3] = { 1, 3, 5 };
        static float ref[3 * (FFT / 2 + 1)];

        /* Referenz: alles rechnen, die drei Zeilen wegkopieren (der Scratch
         * wird beim zweiten Aufruf überschrieben). */
        T_CHECK(sg_compute(sig, n, &p, &scr, &sg) == 0, "Vollberechnung erneut");
        float ref_start[3], ref_center[3];
        for (int i = 0; i < 3; ++i) {
            for (int b = 0; b < sg.n_bins; ++b)
                ref[i * sg.n_bins + b] = sg_mag_at(&sg, sel[i], b);
            ref_start[i]  = sg_frame_start_ms(&sg, sel[i]);
            ref_center[i] = sg_frame_time_ms(&sg, sel[i]);
        }
        T_CHECK(sg.frame_idx == NULL, "ohne Auswahl ist frame_idx NULL");

        sg_params_t q = p;
        q.frames = sel;
        q.n_frames_sel = 3;
        sg_spectrogram_t sc;
        T_CHECK(sg_compute(sig, n, &q, &scr, &sc) == 0, "Auswahl berechnet");
        T_CHECK(sc.n_frames == 3, "nur die ausgewählten Frames sind gerechnet");
        T_CHECK(sc.frame_idx == sel, "frame_idx zeigt auf die Auswahl");

        int bitgleich = 1;
        for (int i = 0; i < 3 && bitgleich; ++i)
            for (int b = 0; b < sc.n_bins; ++b)
                if (sg_mag_at(&sc, i, b) != ref[i * sc.n_bins + b]) {
                    bitgleich = 0;
                    break;
                }
        T_CHECK(bitgleich, "Magnituden bitgenau gleich wie ohne Culling");

        for (int i = 0; i < 3; ++i) {
            T_NEAR(sg_frame_start_ms(&sc, i), ref_start[i], 0.0,
                   "Framebeginn folgt dem GLOBALEN Index, nicht der Zeile");
            T_NEAR(sg_frame_time_ms(&sc, i), ref_center[i], 0.0,
                   "Framemitte folgt dem globalen Index");
        }
        /* Gegenprobe, dass der Test überhaupt etwas prüft: Zeile 0 der Auswahl
         * ist Frame 1, ihre Zeit darf also NICHT 0 ms sein. */
        T_CHECK(sg_frame_start_ms(&sc, 0) > 1.0f,
                "Zeile 0 der Auswahl ist nicht Frame 0 (Test ist scharf)");

        /* Die _at-Helfer müssen dasselbe liefern — sie sind die Grundlage der
         * Vorauswahl im Analyzer. Zwei Formeln, die auseinanderlaufen, wären
         * genau der Fehler, den ADR-17 verhindern soll. */
        T_NEAR(sg_frame_start_ms_at(5, 512, 40000.0f),
               sg_frame_start_ms(&sg, 5), 0.0, "_at == Methode (Beginn)");
        T_NEAR(sg_frame_time_ms_at(5, 512, FFT, 40000.0f),
               sg_frame_time_ms(&sg, 5), 0.0, "_at == Methode (Mitte)");

        /* Fehlerpfade der Auswahl. */
        static const int nicht_aufsteigend[3] = { 3, 1, 5 };
        static const int doppelt[3]           = { 1, 1, 5 };
        static const int zu_gross[2]          = { 0, 99 };
        static const int negativ[2]           = { -1, 2 };
        { sg_params_t r2 = q; r2.frames = nicht_aufsteigend;
          T_CHECK(sg_compute(sig, n, &r2, &scr, &sc) != 0,
                  "unsortierte Auswahl -> Fehler (Zeitachse liefe rueckwaerts)"); }
        { sg_params_t r2 = q; r2.frames = doppelt;
          T_CHECK(sg_compute(sig, n, &r2, &scr, &sc) != 0,
                  "doppelter Frame -> Fehler"); }
        { sg_params_t r2 = q; r2.frames = zu_gross; r2.n_frames_sel = 2;
          T_CHECK(sg_compute(sig, n, &r2, &scr, &sc) != 0,
                  "Frame jenseits des Puffers -> Fehler"); }
        { sg_params_t r2 = q; r2.frames = negativ; r2.n_frames_sel = 2;
          T_CHECK(sg_compute(sig, n, &r2, &scr, &sc) != 0,
                  "negativer Frame -> Fehler"); }
        { sg_params_t r2 = q; r2.n_frames_sel = 0;
          T_CHECK(sg_compute(sig, n, &r2, &scr, &sc) != 0,
                  "gesetzte aber leere Auswahl -> Fehler, NICHT stumm alles"); }
        { sg_params_t r2 = q; r2.n_frames_sel = FRAMES + 1;
          T_CHECK(sg_compute(sig, n, &r2, &scr, &sc) != 0,
                  "Auswahl grösser als max_frames -> Fehler"); }
    }

    /* --- sg_init-Validierung --- */
    { sg_scratch_t bad = scr; bad.fft_size = 1000;
      T_CHECK(sg_init(&bad) != 0, "sg_init lehnt nicht-2^n ab"); }
    { sg_scratch_t bad = scr; bad.max_frames = 0;
      T_CHECK(sg_init(&bad) != 0, "sg_init lehnt max_frames 0 ab"); }
    { sg_scratch_t bad = scr; bad.mag = NULL;
      T_CHECK(sg_init(&bad) != 0, "sg_init lehnt fehlenden Puffer ab"); }
    T_CHECK(sg_init(NULL) != 0, "sg_init(NULL) -> Fehler");

    free(sig);
    T_END("test_spectrogram");
}
