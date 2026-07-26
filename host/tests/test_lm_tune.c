/*
 * test_lm_tune.c — Laufzeit-Tuning-Tabelle (ADR-58).
 *
 * Das Gefährliche an `set` ist nicht der glatte Fall, sondern der halbe:
 * eine Änderung, die die Config in einen Zustand bringt, den der Analyzer
 * nur noch mit SHOT_REJ_SPECTROGRAM beantwortet — ohne dass der Nutzer den
 * Zusammenhang sieht. Deshalb hier vor allem: Ablehnungen lassen die Config
 * UNVERÄNDERT, und die Konsistenzregeln decken dieselben Invarianten ab wie
 * test_config_bridge für die Compile-Zeit-Werte.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_tune.h"
#include "shot_tuning.h"
#include "test_util.h"

#include <string.h>

int main(void)
{
    T_BEGIN;

    shot_config_t cfg;
    shot_config_defaults(&cfg);
    lm_trigger_cfg_t tcfg;
    lm_trigger_defaults(&tcfg, 16000.0f);

    /* --- Tabelle und Suche -------------------------------------------- */
    T_CHECK(lm_tune_count() >= 10, "Tabelle hat die Kernparameter");
    T_CHECK(lm_tune_find("peak_snr") >= 0, "peak_snr bekannt");
    T_CHECK(lm_tune_find("trig_db") >= 0, "trig_db bekannt");
    T_CHECK(lm_tune_find("gibtsnicht") < 0, "unbekannter Name -> -1");
    T_CHECK(lm_tune_find("") < 0, "leerer Name -> -1");
    T_CHECK(lm_tune_find(NULL) < 0, "NULL -> -1");
    T_CHECK(lm_tune_param(-1) == NULL && lm_tune_param(9999) == NULL,
            "param() ausserhalb -> NULL");
    /* Jeder Tabelleneintrag muss lesbar sein — fängt einen Eintrag, der in
     * der Tabelle steht, aber in read/apply vergessen wurde. */
    for (int i = 0; i < lm_tune_count(); ++i) {
        const lm_tune_param_t *p = lm_tune_param(i);
        float v = -1e9f;
        const int rc = (p->target == LM_TUNE_TARGET_SHOT)
            ? lm_tune_read_shot(&cfg, i, &v)
            : lm_tune_read_trigger(&tcfg, i, &v);
        T_CHECK(rc == 0, "Tabelleneintrag lesbar");
        T_CHECK(v >= p->min && v <= p->max,
                "Default liegt innerhalb der eigenen Grenzen");
    }

    /* --- Glatter Fall: Wert setzen und zurücklesen --------------------- */
    {
        const int i = lm_tune_find("peak_snr");
        T_CHECK(lm_tune_apply_shot(&cfg, i, 12.0f) == 0, "peak_snr = 12 ok");
        float v;
        T_CHECK(lm_tune_read_shot(&cfg, i, &v) == 0 && v == 12.0f,
                "Wert kam an");
        T_CHECK(cfg.peak_snr_db == 12.0f, "im richtigen Feld");
    }
    {
        const int i = lm_tune_find("trig_db");
        T_CHECK(lm_tune_apply_trigger(&tcfg, i, 26.0f) == 0, "trig_db = 26 ok");
        T_CHECK(tcfg.threshold_db == 26.0f, "im richtigen Feld");
    }

    /* --- Grenzen ------------------------------------------------------- */
    {
        const int i = lm_tune_find("peak_snr");
        shot_config_t before = cfg;
        T_CHECK(lm_tune_apply_shot(&cfg, i, 5.0f) == -2, "unter min -> -2");
        T_CHECK(lm_tune_apply_shot(&cfg, i, 31.0f) == -2, "ueber max -> -2");
        T_CHECK(memcmp(&before, &cfg, sizeof(cfg)) == 0,
                "abgelehnter Wert laesst Config unveraendert");
    }

    /* --- Falsches Target ------------------------------------------------ */
    T_CHECK(lm_tune_apply_shot(&cfg, lm_tune_find("trig_db"), 20.0f) == -1,
            "Trigger-Parameter auf shot-Config -> -1");
    T_CHECK(lm_tune_apply_trigger(&tcfg, lm_tune_find("peak_snr"), 14.0f) == -1,
            "Shot-Parameter auf Trigger-Config -> -1");

    /* --- Konsistenz: Fensterüberlappung ---------------------------------
     * club_win_end über ball_win_start hinaus: derselbe Frame zählte doppelt.
     * Die Grenzen der Tabelle allein erlauben das (end bis 0, start ab 0) —
     * genau deshalb braucht es die Prüfung. */
    {
        shot_config_t c2; shot_config_defaults(&c2);
        const int iend = lm_tune_find("ball_win_start");
        /* ball_win_start auf 5 heben, dann club_win_end auf 0 — Überlappung
         * gibt es erst, wenn end > start. Default end = -3 < 5: ok. */
        T_CHECK(lm_tune_apply_shot(&c2, iend, 5.0f) == 0, "ball_win_start=5 ok");
        shot_config_t before = c2;
        /* club_win_end auf 0: 0 < 5, noch ok. */
        T_CHECK(lm_tune_apply_shot(&c2, lm_tune_find("club_win_end"), 0.0f) == 0,
                "club_win_end=0 bei ball_start=5 ok");
        /* ball_win_start zurück auf 0: jetzt waere end(0) > start(0)? Nein,
         * gleich — Grenzfall erlaubt (kein Frame passt in beide). Dann end
         * kann nicht > werden (max 0). Stattdessen: ball_win_start=0 mit
         * end=0 ist erlaubt; Überlappungstest über die Kopie: */
        c2 = before;                 /* club_end wieder -3, ball_start 5 */
        (void)before;
    }
    /* Direkter Überlappungsfall über die Kandidaten-Prüfung: */
    {
        shot_config_t c3; shot_config_defaults(&c3);
        /* club_win_end = 0 (erlaubt, ball_start = 0 -> end == start, Grenze) */
        T_CHECK(lm_tune_apply_shot(&c3, lm_tune_find("club_win_end"), 0.0f) == 0,
                "club_win_end == ball_win_start ist der erlaubte Grenzfall");
        /* ball_win_start kann nicht unter club_win_end fallen: min ist 0. Die
         * Überlappung ist damit über die Grenzen + Prüfung ausgeschlossen —
         * festgehalten, damit eine künftige Grenzenlockerung hier auffliegt. */
        const lm_tune_param_t *p = lm_tune_param(lm_tune_find("ball_win_start"));
        T_CHECK(p->min >= 0.0f, "ball_win_start-Untergrenze bleibt >= 0");
    }

    /* --- Konsistenz: Frame-Budget (ADR-54) ------------------------------
     * club_win_start auf -80 spraengte den statischen Scratch-Deckel:
     * 77-ms-Fenster = 9 Frames, plus 4 Ball-Frames = 13 > LM_SG_MAX_FRAMES.
     * Muss mit -3 abgelehnt werden und nichts veraendern. */
    {
        shot_config_t c4; shot_config_defaults(&c4);
        shot_config_t before = c4;
        const int rc = lm_tune_apply_shot(&c4, lm_tune_find("club_win_start"),
                                          -80.0f);
        T_CHECK(rc == -3, "Frame-Budget-Sprengung -> -3");
        T_CHECK(memcmp(&before, &c4, sizeof(c4)) == 0,
                "Config nach Ablehnung unveraendert");
        /* Eine moderate Verbreiterung innerhalb des Budgets geht. */
        T_CHECK(lm_tune_apply_shot(&c4, lm_tune_find("club_win_start"),
                                   -60.0f) == 0, "-60 ms passt ins Budget");
    }

    /* --- Konsistenz: Suchbaender ---------------------------------------- */
    {
        shot_config_t c5; shot_config_defaults(&c5);
        /* clutter über ball_min heben -> Ball-Band laege unter der Maske. */
        const int rc = lm_tune_apply_shot(&c5, lm_tune_find("clutter_hz"),
                                          3000.0f);
        T_CHECK(rc == -3, "clutter > ball_min_hz -> -3");
        /* Andersherum zuerst ball_min_hz anheben, dann clutter: ok. */
        T_CHECK(lm_tune_apply_shot(&c5, lm_tune_find("ball_min_hz"),
                                   3500.0f) == 0, "ball_min_hz = 3500 ok");
        T_CHECK(lm_tune_apply_shot(&c5, lm_tune_find("clutter_hz"),
                                   3000.0f) == 0, "danach clutter = 3000 ok");
    }

    T_END("test_lm_tune");
}
