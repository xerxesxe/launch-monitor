/*
 * test_lm_ring.c — Ringpuffer und Snapshot.
 *
 * Der Snapshot ist die Stelle, an der ein Off-by-one oder ein
 * Überschreib-Rennen stille Datenmüll-Ergebnisse produzieren würde. Deshalb
 * hier explizit: Grenzen, Überlauf, "zu alt", "noch nicht komplett",
 * DC-Entfernung und Skalierung.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_ring.h"
#include "test_util.h"

#include <math.h>
#include <string.h>

#define CAP 64

static uint16_t buf[CAP];

int main(void)
{
    T_BEGIN;
    lm_ring_t r;

    /* --- Init --------------------------------------------------------- */
    T_CHECK(lm_ring_init(&r, buf, CAP) == 0, "init ok");
    T_CHECK(lm_ring_total(&r) == 0, "total startet bei 0");
    T_CHECK(lm_ring_init(NULL, buf, CAP) != 0, "init NULL-ring");
    T_CHECK(lm_ring_init(&r, NULL, CAP) != 0, "init NULL-buffer");
    T_CHECK(lm_ring_init(&r, buf, 0) != 0, "init capacity 0");

    /* --- Schreiben und Zählen ----------------------------------------- */
    lm_ring_init(&r, buf, CAP);
    for (uint16_t i = 0; i < 10; ++i) T_CHECK(lm_ring_put(&r, i) == 0, "put ok");
    T_CHECK(lm_ring_total(&r) == 10, "total nach 10 puts");

    uint16_t blk[8];
    for (int i = 0; i < 8; ++i) blk[i] = (uint16_t)(100 + i);
    T_CHECK(lm_ring_write(&r, blk, 8) == 0, "write block");
    T_CHECK(lm_ring_total(&r) == 18, "total nach Block");
    T_CHECK(lm_ring_write(&r, NULL, 8) != 0, "write NULL");
    T_CHECK(lm_ring_write(&r, blk, 0) == 0, "write n=0 ist erlaubt");

    /* --- Verfügbarkeit des Fensters ----------------------------------- */
    /* total=18, capacity=64: alles ab 0 ist noch da. */
    T_CHECK(lm_ring_window_available(&r, 10, 5, 5) == 1, "Fenster mitten drin");
    T_CHECK(lm_ring_window_available(&r, 10, 5, 20) == 0,
            "Fenster reicht in die Zukunft -> nicht verfuegbar");
    T_CHECK(lm_ring_window_available(&r, 2, 5, 5) == 0,
            "Fenster reicht vor den Anfang -> nicht verfuegbar");

    /* --- Überlauf: Ältestes wird überschrieben ------------------------ */
    lm_ring_init(&r, buf, CAP);
    for (uint16_t i = 0; i < 200; ++i) lm_ring_put(&r, i);
    T_CHECK(lm_ring_total(&r) == 200, "total nach Ueberlauf");
    /* Verfügbar sind nur die letzten CAP Samples: [136, 200) */
    T_CHECK(lm_ring_window_available(&r, 180, 10, 10) == 1, "junges Fenster da");
    /* oldest = 200 - 64 = 136; das aelteste zulaessige Fenster startet dort. */
    T_CHECK(lm_ring_window_available(&r, 146, 10, 10) == 1, "Fenster an der Kante");
    T_CHECK(lm_ring_window_available(&r, 145, 10, 10) == 0,
            "ein Sample zu alt -> abgewiesen (kein stiller Muell)");
    T_CHECK(lm_ring_window_available(&r, 100, 5, 5) == 0, "deutlich zu alt");

    /* --- Snapshot: Inhalt, Zentrum, DC-Entfernung ---------------------- */
    {
        /* Rampe schreiben, damit jeder Wert eindeutig ist. */
        lm_ring_init(&r, buf, CAP);
        for (uint16_t i = 0; i < 100; ++i) lm_ring_put(&r, (uint16_t)(2000 + i));
        /* verfuegbar: [36, 100) */
        float out[32];
        size_t idx = 0;
        int rc = lm_ring_snapshot(&r, 80, 16, 16, 4096.0f, out, 32, &idx);
        T_CHECK(rc == 0, "snapshot ok");
        T_CHECK(idx == 16, "impact_index == pre");

        /* Erwartung: Werte 2064..2095, Mittelwert 2079.5, skaliert /4096.
         * out[0] entspricht Sample 64 -> Rohwert 2064. */
        double mean = 0.0;
        for (int i = 0; i < 32; ++i) mean += out[i];
        T_NEAR(mean / 32.0, 0.0, 1e-6, "Mittelwert ist entfernt (DC-frei)");
        T_NEAR(out[0], (2064.0 - 2079.5) / 4096.0, 1e-6, "erstes Sample korrekt");
        T_NEAR(out[31], (2095.0 - 2079.5) / 4096.0, 1e-6, "letztes Sample korrekt");
        T_NEAR(out[16], (2080.0 - 2079.5) / 4096.0, 1e-6, "Zentrum korrekt");
        /* Monotone Rampe muss monoton bleiben. */
        int mono = 1;
        for (int i = 1; i < 32; ++i) if (!(out[i] > out[i - 1])) mono = 0;
        T_CHECK(mono, "Reihenfolge erhalten (kein verdrehter Modulo-Index)");
    }

    /* --- Snapshot über die Modulo-Naht -------------------------------- */
    {
        lm_ring_init(&r, buf, CAP);
        /* 70 Samples: die Naht liegt bei Gesamtposition 64. */
        for (uint16_t i = 0; i < 70; ++i) lm_ring_put(&r, (uint16_t)(1000 + i));
        /* Naht bei Gesamtposition 64; Fenster [54,70) enthaelt sie und liegt
         * vollstaendig im verfuegbaren Bereich [6,70). */
        float out[16];
        int rc = lm_ring_snapshot(&r, 62, 8, 8, 4096.0f, out, 16, NULL);
        T_CHECK(rc == 0, "snapshot ueber die Naht ok");
        int mono = 1;
        for (int i = 1; i < 16; ++i) if (!(out[i] > out[i - 1])) mono = 0;
        T_CHECK(mono, "Naht korrekt zusammengesetzt");
    }

    /* --- Reines DC wird exakt null (ADR-32) --------------------------- */
    {
        lm_ring_init(&r, buf, CAP);
        for (int i = 0; i < 100; ++i) lm_ring_put(&r, 1550);   /* ~1,25 V */
        float out[32];
        T_CHECK(lm_ring_snapshot(&r, 80, 16, 16, 4096.0f, out, 32, NULL) == 0,
                "DC-snapshot ok");
        float maxabs = 0.0f;
        for (int i = 0; i < 32; ++i) if (fabsf(out[i]) > maxabs) maxabs = fabsf(out[i]);
        T_NEAR(maxabs, 0.0, 1e-9, "reiner DC-Pegel wird exakt 0");
    }

    /* --- Fehlerpfade -------------------------------------------------- */
    {
        lm_ring_init(&r, buf, CAP);
        for (uint16_t i = 0; i < 100; ++i) lm_ring_put(&r, i);
        float out[32];
        T_CHECK(lm_ring_snapshot(&r, 80, 16, 16, 4096.0f, out, 8, NULL) < 0,
                "out zu klein -> Fehler");
        T_CHECK(lm_ring_snapshot(&r, 80, 16, 16, 4096.0f, NULL, 32, NULL) < 0,
                "out NULL -> Fehler");
        T_CHECK(lm_ring_snapshot(NULL, 80, 16, 16, 4096.0f, out, 32, NULL) < 0,
                "ring NULL -> Fehler");
        T_CHECK(lm_ring_snapshot(&r, 80, 16, 16, 0.0f, out, 32, NULL) < 0,
                "full_scale 0 -> Fehler");
        T_CHECK(lm_ring_snapshot(&r, 99, 16, 16, 4096.0f, out, 32, NULL) < 0,
                "Fenster in die Zukunft -> Fehler");
        T_CHECK(lm_ring_snapshot(&r, 40, 32, 0, 4096.0f, out, 32, NULL) < 0,
                "Fenster zu alt -> Fehler");
        T_CHECK(lm_ring_snapshot(&r, 80, 0, 0, 4096.0f, out, 32, NULL) < 0,
                "leeres Fenster -> Fehler");
    }

    /* --- Kapazitätsgrenze: Fenster == Kapazität ----------------------- */
    {
        lm_ring_init(&r, buf, CAP);
        for (uint16_t i = 0; i < 200; ++i) lm_ring_put(&r, (uint16_t)i);
        float out[CAP];
        T_CHECK(lm_ring_snapshot(&r, 200 - CAP / 2, CAP / 2, CAP / 2, 4096.0f,
                                 out, CAP, NULL) == 0,
                "Fenster genau in Kapazitaetsgroesse geht");
    }

    /* --- lm_ring_dump: Rohdaten chronologisch (ADR-57) ----------------- */
    {
        lm_ring_t d;
        static uint16_t dbuf[CAP];
        uint16_t dump[CAP];
        lm_ring_dump_meta_t meta;

        lm_ring_init(&d, dbuf, CAP);
        T_CHECK(lm_ring_dump(&d, dump, CAP, &meta) < 0, "leerer Ring -> Fehler");

        /* Teilgefüllt: liefert genau die geschriebenen, ältestes zuerst. */
        for (uint16_t i = 0; i < 10; ++i) lm_ring_put(&d, (uint16_t)(i + 100));
        T_CHECK(lm_ring_dump(&d, dump, CAP, &meta) == 0, "Teilfuellung ok");
        T_CHECK(meta.n == 10 && meta.first_total == 0 && meta.torn_head == 0,
                "Teilfuellung: Meta stimmt");
        int chrono = 1;
        for (size_t i = 0; i < meta.n; ++i)
            if (dump[i] != (uint16_t)(i + 100)) chrono = 0;
        T_CHECK(chrono, "Teilfuellung: chronologisch, aelteste zuerst");

        /* Übergelaufen: liefert die letzten CAP, über die Ringnaht hinweg. */
        for (uint16_t i = 10; i < 200; ++i) lm_ring_put(&d, (uint16_t)(i + 100));
        T_CHECK(lm_ring_dump(&d, dump, CAP, &meta) == 0, "voller Ring ok");
        T_CHECK(meta.n == CAP && meta.first_total == 200 - CAP,
                "voller Ring: Meta stimmt");
        chrono = 1;
        for (size_t i = 0; i < meta.n; ++i)
            if (dump[i] != (uint16_t)(meta.first_total + i + 100)) chrono = 0;
        T_CHECK(chrono, "voller Ring: Naht korrekt uebersprungen");

        /* Fehlerpfade. */
        T_CHECK(lm_ring_dump(&d, dump, CAP - 1, &meta) < 0, "dst zu klein");
        T_CHECK(lm_ring_dump(&d, NULL, CAP, &meta) < 0, "dst NULL");
        T_CHECK(lm_ring_dump(&d, dump, CAP, NULL) < 0, "meta NULL");
        T_CHECK(lm_ring_dump(NULL, dump, CAP, &meta) < 0, "ring NULL");
    }

    T_END("test_lm_ring");
}
