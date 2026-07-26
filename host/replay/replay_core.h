/*
 * replay_core.h — echte Aufzeichnungen durch den Firmware-Algorithmus schicken
 * (ADR-57).
 *
 * Das fehlende Bindeglied zwischen Gerät und Host-Toolchain: `rec` auf der
 * Konsole liefert Roh-ADC-Codes, dieses Modul wertet sie mit EXAKT derselben
 * Kette aus wie dsp_task (Fensternormierung wie lm_ring_snapshot, dann
 * shot_analyze). Damit wird jeder echte Schlag zum reproduzierbaren
 * Testfixture — Tuning-Iteration in Sekunden am Host statt Flash-Zyklen am
 * Gerät.
 *
 * Getrennt vom CLI (lm_replay.c), damit Parser und Scan testbar sind.
 * Host-only: malloc ist hier erlaubt (die Allokationsfreiheit gilt dem
 * MCU-Messpfad, ADR-14 — nicht Werkzeugen).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef REPLAY_CORE_H
#define REPLAY_CORE_H

#include <stddef.h>
#include <stdint.h>
#include "shot_analyzer.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ADC-Codes aus einer Textdatei: Dezimalzahlen, durch Whitespace/Zeilen
 * getrennt; `#` bis Zeilenende ist Kommentar (das Format von rec_extract.py).
 * *out wird alloziert (free() beim Aufrufer). Rückgabe 0, <0 bei Fehler. */
int replay_load(const char *path, uint16_t **out, size_t *n);

typedef struct {
    shot_result_t best;          /* bestes Ergebnis des Scans */
    size_t        best_impact;   /* Impact-Sample des besten Ergebnisses */
    int           n_tried;       /* getestete Impact-Kandidaten */
    int           n_valid;       /* davon gültige Messungen */
    int           rej_count[8];  /* Verwerfungen je shot_reject_t */
} replay_scan_t;

/* Ein einzelner Kandidat: Fenster um `impact` normieren (Mittelwert raus,
 * /full_scale — exakt die lm_ring_snapshot-Semantik) und auswerten.
 * Rückgabe wie shot_analyze. */
int replay_analyze_at(const uint16_t *codes, size_t n, size_t impact,
                      const shot_config_t *cfg, shot_result_t *out);

/* Impact unbekannt (der rec-Dump weiß nicht, wo der Schuss lag): Kandidaten
 * im Raster `step_ms` über den Puffer schieben und das beste Ergebnis melden.
 * "Am besten" = gültig mit höchster Ball-Confidence; gibt es keinen gültigen,
 * der Kandidat mit den meisten Ball- (dann Club-)Frames — der sagt beim
 * Tuning am meisten über das Warum.
 * Rückgabe 0 (auch wenn nichts gültig war — siehe n_valid), <0 bei Fehler. */
int replay_scan(const uint16_t *codes, size_t n, const shot_config_t *cfg,
                float step_ms, replay_scan_t *out);

#ifdef __cplusplus
}
#endif
#endif /* REPLAY_CORE_H */
