/*
 * shot_json.c — JSON-Serialisierung. Siehe shot_json.h (ADR-36, ADR-37).
 *
 * Bewusst mit snprintf in einen lokalen Zwischenpuffer und erst danach
 * kopieren: so kann keine halbe Zeile im Zielpuffer landen (ADR-37).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "shot_json.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Nicht-endliche Floats würden als `nan`/`inf` ausgegeben — kein
 * JSON-Zahlenliteral. Jeder Parser auf der Gegenseite bricht daran
 * (verifiziert mit Pythons json.loads). Über den aktuellen Analysepfad ist das
 * nicht erreichbar, aber ein Serialisierer, der die Ausgabegrenze bildet, darf
 * sich nicht auf die Sauberkeit von fünf vorgelagerten Modulen verlassen
 * (ADR-46). Konsequenz wie bei der Trunkierung: lieber nichts als etwas
 * Kaputtes. */
static int all_finite(const shot_result_t *r)
{
    return isfinite(r->ball_speed_ms) && isfinite(r->club_speed_ms)
        && isfinite(r->smash) && isfinite(r->conf_ball) && isfinite(r->conf_club)
        && isfinite(r->club_snr_db) && isfinite(r->ball_snr_db)
        && isfinite(r->club_slope_ms_per_ms) && isfinite(r->ball_slope_ms_per_ms)
        && isfinite(r->club_fit_quality) && isfinite(r->ball_fit_quality);
}

void lm_stats_reset(lm_stats_t *s)
{
    if (!s) return;
    /* Feldweise statt memset: die Felder sind _Atomic, und memset auf Atomics
     * umgeht die Atomik (formal undefiniert). Ein Reset, waehrend andere Tasks
     * zaehlen, bleibt so pro Feld sauber. */
    s->triggers = 0; s->shots_valid = 0; s->rejects_total = 0;
    s->rej_no_ball = 0; s->rej_inconsistent = 0; s->rej_harmonic = 0;
    s->rej_phantom = 0; s->rej_other = 0;
    s->snapshot_missed = 0; s->queue_dropped = 0;
    s->analyze_last_us = 0; s->analyze_max_us = 0;
}

void lm_stats_count(lm_stats_t *s, const shot_result_t *r)
{
    if (!s || !r) return;
    if (r->valid) {
        ++s->shots_valid;
        return;
    }
    ++s->rejects_total;
    switch (r->reject) {
    case SHOT_REJ_NO_BALL_PEAK:      ++s->rej_no_ball;       break;
    case SHOT_REJ_BALL_INCONSISTENT: ++s->rej_inconsistent;  break;
    case SHOT_REJ_HARMONIC:          ++s->rej_harmonic;      break;
    case SHOT_REJ_PHANTOM_SAME_BIN:  ++s->rej_phantom;       break;
    default:                         ++s->rej_other;         break;
    }
}

/* Ergebnis nur bei vollständigem Erfolg in den Zielpuffer übernehmen. */
static int emit(char *dst, size_t dst_n, const char *tmp, int written)
{
    if (written < 0) return -1;
    if ((size_t)written >= dst_n) {
        if (dst_n > 0) dst[0] = '\0';
        return -1;
    }
    memcpy(dst, tmp, (size_t)written + 1);
    return written;
}

/* Diagnose-Objekt (Debug-Modus). Rückgabe: Zeichen oder <0. */
static int diag_part(char *tmp, size_t n, const shot_result_t *r,
                     const shot_json_ctx_t *ctx)
{
    return snprintf(tmp, n,
        ",\"diag\":{\"club_frames\":%d,\"ball_frames\":%d,"
        "\"club_snr_db\":%.1f,\"ball_snr_db\":%.1f,"
        "\"club_slope\":%.4f,\"ball_slope\":%.4f,"
        "\"club_fit\":%.2f,\"ball_fit\":%.2f},\"fw\":\"%s\"",
        r->club_frames, r->ball_frames,
        (double)r->club_snr_db, (double)r->ball_snr_db,
        (double)r->club_slope_ms_per_ms, (double)r->ball_slope_ms_per_ms,
        (double)r->club_fit_quality, (double)r->ball_fit_quality,
        ctx->fw_version ? ctx->fw_version : "?");
}

int shot_json_shot(char *buf, size_t n, const shot_result_t *r,
                   const shot_json_ctx_t *ctx)
{
    if (!buf || n == 0 || !r || !ctx) return -1;
    if (!all_finite(r)) { buf[0] = '\0'; return -1; }   /* ADR-46 */

    char tmp[SHOT_JSON_MAX];
    int w = snprintf(tmp, sizeof(tmp),
        "{\"event\":\"shot\",\"ts\":%lu,\"ball_speed_ms\":%.2f,",
        (unsigned long)ctx->ts_ms, (double)r->ball_speed_ms);
    if (w < 0 || (size_t)w >= sizeof(tmp)) return -1;

    /* Ohne Schlägermessung sind club und smash `null`, nicht 0 — sonst
     * rechnet ein Konsument mit einer Null, die keine Messung ist. */
    int k;
    if (r->has_club) {
        k = snprintf(tmp + w, sizeof(tmp) - (size_t)w,
            "\"club_speed_ms\":%.2f,\"smash\":%.2f,", (double)r->club_speed_ms,
            (double)r->smash);
    } else {
        k = snprintf(tmp + w, sizeof(tmp) - (size_t)w,
            "\"club_speed_ms\":null,\"smash\":null,");
    }
    if (k < 0) return -1;
    w += k;
    if ((size_t)w >= sizeof(tmp)) return -1;

    k = snprintf(tmp + w, sizeof(tmp) - (size_t)w,
        "\"confidence\":{\"ball\":%.2f,\"club\":%.2f},"
        "\"smash_uncertain\":%s,\"method\":\"measured\",\"gain_db\":%d",
        (double)r->conf_ball, (double)r->conf_club,
        r->smash_uncertain ? "true" : "false", ctx->gain_db);
    if (k < 0) return -1;
    w += k;
    if ((size_t)w >= sizeof(tmp)) return -1;

    if (ctx->include_diag) {
        k = diag_part(tmp + w, sizeof(tmp) - (size_t)w, r, ctx);
        if (k < 0) return -1;
        w += k;
        if ((size_t)w >= sizeof(tmp)) return -1;
    }

    k = snprintf(tmp + w, sizeof(tmp) - (size_t)w, "}");
    if (k < 0) return -1;
    w += k;
    if ((size_t)w >= sizeof(tmp)) return -1;

    return emit(buf, n, tmp, w);
}

int shot_json_reject(char *buf, size_t n, const shot_result_t *r,
                     const shot_json_ctx_t *ctx)
{
    if (!buf || n == 0 || !r || !ctx) return -1;
    if (!all_finite(r)) { buf[0] = '\0'; return -1; }   /* ADR-46 */

    char tmp[SHOT_JSON_MAX];
    int w = snprintf(tmp, sizeof(tmp),
        "{\"event\":\"reject\",\"ts\":%lu,\"reason\":\"%s\"",
        (unsigned long)ctx->ts_ms, shot_reject_str(r->reject));
    if (w < 0 || (size_t)w >= sizeof(tmp)) return -1;

    /* Wenn der Schläger gemessen wurde, ist das für die Diagnose wertvoll —
     * "Schläger 40 m/s, aber kein Ball" ist eine andere Aussage als
     * "gar nichts erkannt". Die Ballgeschwindigkeit wird NICHT gemeldet, weil
     * sie in diesem Fall keine Messung ist. */
    if (r->has_club) {
        int k = snprintf(tmp + w, sizeof(tmp) - (size_t)w,
            ",\"club_speed_ms\":%.2f", (double)r->club_speed_ms);
        if (k < 0) return -1;
        w += k;
        if ((size_t)w >= sizeof(tmp)) return -1;
    }

    if (ctx->include_diag) {
        int k = diag_part(tmp + w, sizeof(tmp) - (size_t)w, r, ctx);
        if (k < 0) return -1;
        w += k;
        if ((size_t)w >= sizeof(tmp)) return -1;
    }

    int k = snprintf(tmp + w, sizeof(tmp) - (size_t)w, "}");
    if (k < 0) return -1;
    w += k;
    if ((size_t)w >= sizeof(tmp)) return -1;

    return emit(buf, n, tmp, w);
}

int shot_json_status(char *buf, size_t n, int online, const shot_json_ctx_t *ctx)
{
    if (!buf || n == 0 || !ctx) return -1;
    char tmp[SHOT_JSON_MAX];
    int w = snprintf(tmp, sizeof(tmp),
        "{\"event\":\"status\",\"ts\":%lu,\"state\":\"%s\",\"fw\":\"%s\"}",
        (unsigned long)ctx->ts_ms, online ? "online" : "offline",
        ctx->fw_version ? ctx->fw_version : "?");
    if (w < 0 || (size_t)w >= sizeof(tmp)) return -1;
    return emit(buf, n, tmp, w);
}

int shot_json_stats(char *buf, size_t n, const lm_stats_t *s,
                    size_t ring_samples, const shot_json_ctx_t *ctx)
{
    if (!buf || n == 0 || !s || !ctx) return -1;
    char tmp[SHOT_JSON_MAX];
    int w = snprintf(tmp, sizeof(tmp),
        "{\"event\":\"stats\",\"ts\":%lu,\"triggers\":%lu,\"valid\":%lu,"
        "\"rejects\":%lu,\"no_ball\":%lu,\"inconsistent\":%lu,"
        "\"harmonic\":%lu,\"phantom\":%lu,\"other\":%lu,"
        "\"snapshot_missed\":%lu,\"queue_dropped\":%lu,"
        "\"samples\":%lu,\"analyze_last_us\":%lu,\"analyze_max_us\":%lu}",
        (unsigned long)ctx->ts_ms,
        (unsigned long)s->triggers, (unsigned long)s->shots_valid,
        (unsigned long)s->rejects_total, (unsigned long)s->rej_no_ball,
        (unsigned long)s->rej_inconsistent, (unsigned long)s->rej_harmonic,
        (unsigned long)s->rej_phantom, (unsigned long)s->rej_other,
        (unsigned long)s->snapshot_missed, (unsigned long)s->queue_dropped,
        (unsigned long)ring_samples,
        (unsigned long)s->analyze_last_us, (unsigned long)s->analyze_max_us);
    if (w < 0 || (size_t)w >= sizeof(tmp)) return -1;
    return emit(buf, n, tmp, w);
}
