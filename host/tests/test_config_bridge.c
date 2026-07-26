/*
 * test_config_bridge.c — Zementiert, dass firmware/main/config.h und die
 * Defaults der DSP-Lib dieselbe Wahrheit sagen (ADR-8).
 *
 * shot_tuning.h ist die einzige Quelle der Tuning-Werte; config.h inkludiert
 * sie und ergänzt nur Hardware-Belange. Dieser Test bindet BEIDE ein und
 * vergleicht Feld für Feld gegen shot_config_defaults(). Wenn jemand am
 * Abschlagplatz einen Wert dreht und dabei die Quellen auseinanderlaufen
 * lässt, schlägt der Test fehl statt still eine andere Konfiguration zu
 * validieren als die geflashte.
 *
 * Prüft zusätzlich die internen Konsistenzbedingungen der Geometrie, die
 * vorher stumm verletzt waren (Club-Fenster weiter zurück als Frame-Mitten
 * erreichbar sind).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "config.h"                /* Firmware-Sicht */
#include "shot_analyzer.h"
#include "shot_tuning.h"
#include "test_util.h"

int main(void)
{
    T_BEGIN;

    shot_config_t c; shot_config_defaults(&c);

    /* --- Tuning-Werte: Defaults == Header --------------------------------- */
    T_CHECK(c.fft_size           == LM_FFT_SIZE,            "fft_size");
    T_CHECK(c.fft_hop            == LM_FFT_HOP,             "fft_hop");
    T_NEAR (c.sample_rate_hz,       LM_ADC_SAMPLE_RATE_HZ, 1e-3, "sample_rate");
    T_NEAR (c.doppler_hz_per_mps,   LM_DOPPLER_HZ_PER_MPS, 1e-4, "doppler");
    T_NEAR (c.club_win_start_ms,    LM_CLUB_WIN_START_MS,  1e-3, "club_win_start");
    T_NEAR (c.club_win_end_ms,      LM_CLUB_WIN_END_MS,    1e-3, "club_win_end");
    T_NEAR (c.ball_win_start_ms,    LM_BALL_WIN_START_MS,  1e-3, "ball_win_start");
    T_NEAR (c.ball_win_end_ms,      LM_BALL_WIN_END_MS,    1e-3, "ball_win_end");
    T_NEAR (c.clutter_cutoff_hz,    LM_CLUTTER_CUTOFF_HZ,  1e-3, "clutter_cutoff");
    T_NEAR (c.ball_min_hz,          LM_BALL_MIN_HZ,        1e-3, "ball_min_hz");
    T_NEAR (c.peak_snr_db,          LM_PEAK_SNR_DB,        1e-4, "peak_snr_db");
    T_NEAR (c.peak_abs_min_mag,     LM_PEAK_ABS_MIN_MAG,   1e-9, "peak_abs_min_mag");
    T_NEAR (c.speed_tol_ms,         LM_SPEED_TOL_MS,       1e-4, "speed_tol");
    T_CHECK(c.ball_min_consist   == LM_BALL_MIN_CONSIST,    "ball_min_consist");
    T_NEAR (c.club_v_min,           LM_CLUB_V_MIN,         1e-4, "club_v_min");
    T_NEAR (c.club_v_max,           LM_CLUB_V_MAX,         1e-4, "club_v_max");
    T_NEAR (c.ball_v_min,           LM_BALL_V_MIN,         1e-4, "ball_v_min");
    T_NEAR (c.ball_v_max,           LM_BALL_V_MAX,         1e-4, "ball_v_max");
    T_NEAR (c.smash_min,            LM_SMASH_MIN,          1e-4, "smash_min");
    T_NEAR (c.smash_max,            LM_SMASH_MAX,          1e-4, "smash_max");
    T_NEAR (c.conf.snr_lo_db,       LM_CONF_SNR_LO_DB,     1e-4, "conf_snr_lo");
    T_NEAR (c.conf.snr_hi_db,       LM_CONF_SNR_HI_DB,     1e-4, "conf_snr_hi");

    /* --- Geometrie-Konsistenz (war vorher stumm verletzt, ADR-3) --------- */
    {
        const float half_frame_ms =
            500.0f * (float)LM_FFT_SIZE / (float)LM_ADC_SAMPLE_RATE_HZ;
        const float frame_ms =
            1000.0f * (float)LM_FFT_SIZE / (float)LM_ADC_SAMPLE_RATE_HZ;

        /* Ein Frame muss VOLLSTÄNDIG ins Club-Fenster passen. */
        T_CHECK((float)(LM_CLUB_WIN_END_MS - LM_CLUB_WIN_START_MS) >= frame_ms,
                "Club-Fenster ist mindestens einen Frame breit");
        T_CHECK((float)(LM_BALL_WIN_END_MS - LM_BALL_WIN_START_MS) >= frame_ms,
                "Ball-Fenster ist mindestens einen Frame breit");

        /* Der Ringpuffer muss das Fenster vor/nach dem Impact hergeben. */
        T_CHECK((float)LM_WINDOW_PRE_MS >= -(float)LM_CLUB_WIN_START_MS,
                "PRE deckt den Club-Fensterbeginn");
        T_CHECK((float)LM_WINDOW_POST_MS >= (float)LM_BALL_WIN_END_MS,
                "POST deckt das Ball-Fensterende");

        /* Ringpuffer gross genug fuer das gesamte Analysefenster. */
        const float need_ms = (float)(LM_WINDOW_PRE_MS + LM_WINDOW_POST_MS);
        const float ring_ms =
            1000.0f * (float)LM_RING_SAMPLES / (float)LM_ADC_SAMPLE_RATE_HZ;
        T_CHECK(ring_ms >= need_ms, "Ringpuffer deckt PRE+POST");

        /* max_frames deckt die Frames, die in die MESSFENSTER passen.
         *
         * Bis zum Frame-Culling (ADR-54) war die Zusage "deckt den vollen
         * Ringpuffer" — das waren 29 Frames und 59 KiB, obwohl nie mehr als
         * die Fensterframes gelesen wurden. Jetzt ist der Deckel an den
         * Fenstern bemessen, und shot_analyze scheitert hart, wenn die
         * Vorauswahl ihn übersteigt (statt still das Ballfenster zu kappen).
         *
         * Die Schranke hier ist mit Floats nachgerechnet, damit sie NICHT
         * dieselbe Integer-Formel wie shot_tuning.h benutzt: ein Test, der die
         * Formel des Prüflings kopiert, prüft nur sich selbst. */
        {
            const float frame_ms_f =
                1000.0f * (float)LM_FFT_SIZE / (float)LM_ADC_SAMPLE_RATE_HZ;
            const float hop_ms_f =
                1000.0f * (float)LM_FFT_HOP / (float)LM_ADC_SAMPLE_RATE_HZ;
            const float club_ms =
                (float)(LM_CLUB_WIN_END_MS - LM_CLUB_WIN_START_MS);
            const float ball_ms =
                (float)(LM_BALL_WIN_END_MS - LM_BALL_WIN_START_MS);
            const int club_max = (int)((club_ms - frame_ms_f) / hop_ms_f) + 1;
            const int ball_max = (int)((ball_ms - frame_ms_f) / hop_ms_f) + 1;
            T_CHECK(LM_SG_MAX_FRAMES >= club_max + ball_max,
                    "LM_SG_MAX_FRAMES deckt beide Messfenster");

            /* Gegenprobe: Das Culling muss auch wirklich etwas sparen. Ohne
             * diese Zeile könnte LM_SG_MAX_FRAMES unbemerkt auf den alten
             * Ringpuffer-Wert zurückwachsen und der RAM-Gewinn verpuffen. */
            const int full_ring =
                (LM_RING_SAMPLES - LM_FFT_SIZE) / LM_FFT_HOP + 1;
            T_CHECK(LM_SG_MAX_FRAMES * 2 < full_ring,
                    "Fensterframes sind weniger als halb so viele wie der "
                    "volle Ring (ADR-54)");
        }

        /* Fenster duerfen sich nicht ueberlappen, sonst kann derselbe Frame
         * als Schlaeger UND als Ball zaehlen. */
        T_CHECK((float)LM_CLUB_WIN_END_MS <= (float)LM_BALL_WIN_START_MS,
                "Club- und Ball-Fenster ueberlappen nicht");
        (void)half_frame_ms;
    }

    /* --- Plausibilitaetsbaender muessen zu den Suchbaendern passen ------- */
    {
        const float nyq = 0.5f * (float)LM_ADC_SAMPLE_RATE_HZ;
        T_CHECK(LM_BALL_V_MAX * LM_DOPPLER_HZ_PER_MPS <= nyq,
                "ball_v_max bleibt unter Nyquist (kein Aliasing)");
        T_CHECK(LM_CLUB_V_MAX * LM_DOPPLER_HZ_PER_MPS <= nyq,
                "club_v_max bleibt unter Nyquist");
        T_CHECK(LM_BALL_MIN_HZ / LM_DOPPLER_HZ_PER_MPS >= LM_CLUTTER_CUTOFF_HZ
                                                        / LM_DOPPLER_HZ_PER_MPS,
                "Ball-Untergrenze liegt ueber der Clutter-Maske");
        T_CHECK(LM_SMASH_MIN > 1.0f,
                "smash_min > 1,0 (sonst ist club==ball plausibel, ADR-10)");
        T_CHECK(LM_SMASH_MAX <= 1.7f, "smash_max physikalisch begrenzt");
    }

    /* --- Hardware-Zusicherungen aus config.h ---------------------------- */
    T_CHECK(LM_PIN_ADC_RADAR >= 1 && LM_PIN_ADC_RADAR <= 10,
            "ADC-Pin liegt auf ADC1 (GPIO1-10), nicht ADC2");
    T_CHECK(LM_PIN_I2S_WS != LM_PIN_I2S_SCK &&
            LM_PIN_I2S_SCK != LM_PIN_I2S_SD &&
            LM_PIN_I2S_WS != LM_PIN_I2S_SD, "I2S-Pins sind verschieden");
    T_CHECK(LM_PIN_ADC_RADAR != LM_PIN_I2S_WS &&
            LM_PIN_ADC_RADAR != LM_PIN_I2S_SCK &&
            LM_PIN_ADC_RADAR != LM_PIN_I2S_SD, "ADC-Pin kollidiert nicht mit I2S");

    T_END("test_config_bridge");
}
