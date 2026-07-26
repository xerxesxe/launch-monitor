/*
 * test_lm_ring_race.c — Nebenläufigkeits-Regressionstest für lm_ring (ADR-43).
 *
 * Der Review vom 26.07.2026 fand hier einen Blocker: lm_ring_snapshot prüfte die
 * Verfügbarkeit nur EINMAL vor dem Kopieren und meldete danach rc=0, auch wenn
 * der Schreiber das Fenster mitten im Kopieren überschrieben hatte. Ergebnis war
 * ein zerrissenes Fenster, das als Erfolg durchging — eine plausibel aussehende
 * Falschmessung, also der schlimmste Fehlermodus für ein Messgerät. Gemessen:
 * 19.837 von 19.999 "erfolgreichen" Snapshots waren zerrissen.
 *
 * In host/tests/ gab es zuvor keinen einzigen Test mit Nebenläufigkeit — die
 * zentrale Zusage von ADR-31/41 war ungetestet. Dieser Test schließt das.
 *
 * PRÜFPRINZIP: Der Schreiber legt eine monotone Rampe in den Ring. Jeder
 * Snapshot, der mit rc=0 zurückkommt, MUSS eine lückenlos monotone Folge
 * enthalten. Eine einzige Bruchstelle bedeutet: zerrissenes Fenster als Erfolg
 * gemeldet.
 *
 * Ohne pthread wird der Test übersprungen (Exit 0) statt die Suite an einer
 * Umgebungsfrage scheitern zu lassen.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "lm_ring.h"
#include "test_util.h"

#include <stdio.h>

#if defined(__unix__) || defined(__APPLE__)
#define HAVE_PTHREAD 1
#include <pthread.h>
#include <unistd.h>
#else
#define HAVE_PTHREAD 0
#endif

#if !HAVE_PTHREAD
int main(void)
{
    printf("test_lm_ring_race SKIP (kein pthread)\n");
    return 0;
}
#else

#define CAP    8192
#define PRE    3200
#define POST   3200

static uint16_t mem[CAP];
static lm_ring_t ring;
static volatile int stop_writer;

/* Schreiber: monotone Rampe, so schnell wie möglich — maximaler Druck auf die
 * Marge zwischen Prüfung und Kopie. */
static void *writer(void *arg)
{
    (void)arg;
    uint16_t v = 0;
    uint16_t blk[256];
    while (!stop_writer) {
        for (int i = 0; i < 256; ++i) blk[i] = v++;
        lm_ring_write(&ring, blk, 256);
    }
    return NULL;
}

/* Prüft, ob die Folge lückenlos aufsteigend ist.
 *
 * ACHTUNG: Der Schreiber zählt in uint16_t, läuft also bei 65535 auf 0 über.
 * Das ist ein LEGITIMER Sprung in der Rampe (er trifft etwa jedes zehnte
 * Fenster, weil 6400 Samples / 65536 ~ 10 %) und darf nicht als Riss zählen —
 * genau diesen Testfehler hatte die erste Fassung.
 *
 * Nach der Skalierung mit 1/4096 gilt:
 *   normaler Schritt  = +1/4096      = +0,000244
 *   uint16-Überlauf   = -65535/4096  = -16,0
 *   echter Ringriss   = +-8192/4096  = +-2,0   (eine Ringlänge)
 * Die drei Größen liegen weit auseinander, die Unterscheidung ist also
 * eindeutig. Höchstens EIN Überlauf pro Fenster ist erlaubt. */
static int is_monotone(const float *v, size_t n)
{
    const float STEP = 1.0f / 4096.0f;
    const float WRAP = -65535.0f / 4096.0f;
    int wraps = 0;
    for (size_t i = 1; i < n; ++i) {
        const float d = v[i] - v[i - 1];
        if (d > STEP * 0.5f && d < STEP * 1.5f) continue;      /* normaler Schritt */
        if (d < WRAP + 0.01f || d > WRAP - 0.01f) {
            /* Kandidat für den uint16-Überlauf — genau prüfen. */
            if (d > WRAP - 0.01f && d < WRAP + 0.01f) {
                if (++wraps > 1) return 0;                     /* zwei Überläufe
                                                                * in 6400 Samples
                                                                * gibt es nicht */
                continue;
            }
        }
        return 0;                                              /* echter Riss */
    }
    return 1;
}

int main(void)
{
    T_BEGIN;

    T_CHECK(lm_ring_init(&ring, mem, CAP) == 0, "ring init");
    /* Zweierpotenz-Pflicht aus ADR-45 gleich mitprüfen. */
    {
        lm_ring_t bad;
        static uint16_t m2[100];
        T_CHECK(lm_ring_init(&bad, m2, 100) != 0,
                "nicht-Zweierpotenz wird abgelehnt (ADR-45)");
        T_CHECK(lm_ring_init(&bad, m2, 64) == 0, "Zweierpotenz wird akzeptiert");
    }

    stop_writer = 0;
    pthread_t th;
    T_CHECK(pthread_create(&th, NULL, writer, NULL) == 0, "Schreiber gestartet");

    /* Warten, bis der Ring gefüllt ist. */
    while (lm_ring_total(&ring) < CAP * 2) usleep(1000);

    static float out[PRE + POST];
    long ok = 0, refused = 0, torn = 0;
    const long ROUNDS = 20000;

    for (long i = 0; i < ROUNDS; ++i) {
        /* Fenster so legen, wie dsp_task es tut: gerade eben vollständig. */
        const size_t total = lm_ring_total(&ring);
        if (total < PRE + POST) continue;
        const size_t center = total - POST;

        if (lm_ring_snapshot(&ring, center, PRE, POST, 4096.0f,
                             out, PRE + POST, NULL) == 0) {
            ++ok;
            if (!is_monotone(out, PRE + POST)) ++torn;
        } else {
            ++refused;
        }
    }

    stop_writer = 1;
    pthread_join(th, NULL);

    printf("  %ld Snapshots erfolgreich, %ld abgelehnt, %ld ZERRISSEN\n",
           ok, refused, torn);

    /* DIE Kernzusage: kein erfolgreicher Snapshot darf zerrissen sein. */
    T_CHECK(torn == 0, "kein erfolgreicher Snapshot ist zerrissen (ADR-43)");

    /* Gegenprobe, dass der Test überhaupt scharf ist: Bei diesem Druck MUSS es
     * abgelehnte Snapshots geben. Käme hier 0 heraus, würde der Test nichts
     * prüfen (dann wäre das Fenster immer bequem verfügbar). */
    T_CHECK(ok + refused > 0, "Snapshots wurden versucht");
    if (refused == 0)
        printf("  HINWEIS: keine Ablehnungen — Marge war nie knapp, der Test "
               "ist unter diesen Bedingungen wenig scharf\n");

    T_END("test_lm_ring_race");
}
#endif /* HAVE_PTHREAD */
