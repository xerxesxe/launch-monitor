/*
 * shot_analyzer.c — Kern-Algorithmus. Siehe shot_analyzer.h für die
 * Entscheidungen (ADR-4, ADR-5, ADR-6, ADR-10, ADR-11, ADR-20).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "shot_analyzer.h"
#include "shot_tuning.h"
#include "peak.h"

#include <math.h>
#include <stddef.h>

#ifndef LM_PI
#define LM_PI 3.14159265358979323846f
#endif

void shot_config_defaults(shot_config_t *cfg)
{
    if (!cfg) return;

    cfg->fft_size            = LM_FFT_SIZE;
    cfg->fft_hop             = LM_FFT_HOP;
    cfg->sample_rate_hz      = (float)LM_ADC_SAMPLE_RATE_HZ;
    cfg->doppler_hz_per_mps  = LM_DOPPLER_HZ_PER_MPS;

    cfg->club_win_start_ms   = (float)LM_CLUB_WIN_START_MS;
    cfg->club_win_end_ms     = (float)LM_CLUB_WIN_END_MS;
    cfg->ball_win_start_ms   = (float)LM_BALL_WIN_START_MS;
    cfg->ball_win_end_ms     = (float)LM_BALL_WIN_END_MS;

    /* Schläger: quadratisch (ADR-4). Der Schlägerkopf beschleunigt nichtlinear;
     * eine lineare Extrapolation unterschätzt dadurch um 2,6-4,2 %. Die
     * quadratische Variante liegt bei +0,10 % und fällt bei < 4 Frames
     * automatisch auf die lineare zurück.
     * Ball: linear (ADR-6). Der Luftwiderstand verzögert über 70 ms nahezu
     * linear; die lineare Extrapolation auf t=0 trifft die
     * Abfluggeschwindigkeit auf +0,03 %, quadratisch bringt nur Varianz. */
    cfg->club_estimator      = SHOT_EST_FIT2;
    cfg->ball_estimator      = SHOT_EST_FIT;
    cfg->club_median_spectra = 3;
    cfg->club_min_frames_fit = LM_CLUB_MIN_FRAMES_FIT;
    cfg->ball_min_frames_fit = LM_BALL_MIN_FRAMES_FIT;
    cfg->club_slope_min      = LM_CLUB_SLOPE_MIN;
    cfg->club_slope_max      = LM_CLUB_SLOPE_MAX;
    cfg->ball_slope_min      = LM_BALL_SLOPE_MIN;
    cfg->ball_slope_max      = LM_BALL_SLOPE_MAX;

    cfg->clutter_cutoff_hz   = LM_CLUTTER_CUTOFF_HZ;
    cfg->ball_min_hz         = LM_BALL_MIN_HZ;
    cfg->peak_snr_db         = LM_PEAK_SNR_DB;
    cfg->peak_abs_min_mag    = LM_PEAK_ABS_MIN_MAG;

    cfg->speed_tol_ms        = LM_SPEED_TOL_MS;
    cfg->ball_min_consist    = LM_BALL_MIN_CONSIST;
    cfg->club_v_min          = LM_CLUB_V_MIN;
    cfg->club_v_max          = LM_CLUB_V_MAX;
    cfg->ball_v_min          = LM_BALL_V_MIN;
    cfg->ball_v_max          = LM_BALL_V_MAX;
    cfg->smash_min           = LM_SMASH_MIN;
    cfg->smash_max           = LM_SMASH_MAX;

    cfg->harmonic_reject          = LM_HARMONIC_REJECT;
    cfg->harmonic_tol_ms          = LM_HARMONIC_TOL_MS;
    cfg->phantom_same_bin_reject  = LM_PHANTOM_SAME_BIN_REJECT;

    confidence_defaults(&cfg->conf);

    cfg->cosine_correction_deg = 0.0f;   /* Phase 1: keine Korrektur */
}

const char *shot_reject_str(shot_reject_t r)
{
    switch (r) {
    case SHOT_OK:                    return "ok";
    case SHOT_REJ_BAD_ARGS:          return "bad_args";
    case SHOT_REJ_SPECTROGRAM:       return "spectrogram";
    case SHOT_REJ_NO_BALL_PEAK:      return "no_ball_peak";
    case SHOT_REJ_BALL_INCONSISTENT: return "ball_inconsistent";
    case SHOT_REJ_HARMONIC:          return "harmonic";
    case SHOT_REJ_PHANTOM_SAME_BIN:  return "phantom_same_bin";
    default:                         return "unknown";
    }
}

/* ---------------------------------------------------------------- Schätzer */

typedef struct {
    float value;        /* Geschwindigkeit am Extrapolationspunkt t=0 */
    float slope;        /* [m/s pro ms] */
    float fit_quality;  /* R^2 in [0,1] */
    int   n_consistent; /* Frames innerhalb speed_tol um das Modell */
    int   used_fallback;
} estimate_t;

/* Gewichtete Polynom-Regression y = c0 + c1*x + c2*x^2 (order 1 oder 2),
 * gelöst über die Normalengleichungen mit Gauß-Elimination.
 * Gewichte w[i] > 0 lassen SNR-starke Frames stärker zählen.
 * resid_rms ist die gewichtete Residuen-RMS in y-Einheiten (m/s).
 * Rückgabe 0 bei Erfolg. */
static int fit_poly(const float *x, const float *y, const float *w, int n,
                    int order, float coef[3], float *resid_rms)
{
    const int m = order + 1;
    if (n < m + 1) return -1;              /* mindestens ein Freiheitsgrad */
    if (order < 1 || order > 2) return -1;

    /* Normalengleichungen A*c = b, A[j][k] = sum w*x^(j+k) */
    double A[3][4] = {{0}};
    for (int i = 0; i < n; ++i) {
        const double xi = x[i], yi = y[i];
        const double wi = (w && w[i] > 0.0f) ? (double)w[i] : 1.0;
        double xp[5]; xp[0] = 1.0;
        for (int e = 1; e <= 4; ++e) xp[e] = xp[e - 1] * xi;
        for (int j = 0; j < m; ++j) {
            for (int k = 0; k < m; ++k) A[j][k] += wi * xp[j + k];
            A[j][m] += wi * xp[j] * yi;
        }
    }
    /* Gauß mit Spaltenpivotierung */
    for (int col = 0; col < m; ++col) {
        int piv = col;
        for (int r = col + 1; r < m; ++r)
            if (fabs(A[r][col]) > fabs(A[piv][col])) piv = r;
        if (fabs(A[piv][col]) < 1e-12) return -1;
        if (piv != col)
            for (int k = 0; k <= m; ++k) {
                double t = A[col][k]; A[col][k] = A[piv][k]; A[piv][k] = t;
            }
        for (int r = 0; r < m; ++r) {
            if (r == col) continue;
            const double f = A[r][col] / A[col][col];
            for (int k = col; k <= m; ++k) A[r][k] -= f * A[col][k];
        }
    }
    coef[0] = coef[1] = coef[2] = 0.0f;
    for (int j = 0; j < m; ++j) coef[j] = (float)(A[j][m] / A[j][j]);

    /* Residuen-RMS (gewichtet, in m/s) — als Gütemaß statt R^2.
     * R^2 ist hier untauglich: bei konstanter Geschwindigkeit gibt es keine
     * Varianz zu erklären, R^2 geht gegen 0 obwohl der Fit perfekt ist
     * (ADR-23). */
    double sse = 0.0, sw = 0.0;
    for (int i = 0; i < n; ++i) {
        const double wi = (w && w[i] > 0.0f) ? (double)w[i] : 1.0;
        const double mdl = (double)coef[0] + (double)coef[1] * x[i]
                         + ((order >= 2) ? (double)coef[2] * x[i] * x[i] : 0.0);
        const double e = (double)y[i] - mdl;
        sse += wi * e * e; sw += wi;
    }
    *resid_rms = (sw > 0.0) ? (float)sqrt(sse / sw) : 0.0f;
    return 0;
}

/* Robuster Fit: gewichtete Regression mit iterativer Ausreißer-Trimmung.
 * Konkurrierende Ziele (zweiter Ball, Körperecho, leckender Schläger) können
 * einzelne Frames dominieren; ohne Trimmung zieht ein solcher Ausreißer die
 * Extrapolation weg (ADR-24). Trimmung entfernt den Punkt mit dem größten
 * Residuum, solange es > trim_k*tol ist und genug Punkte bleiben.
 * idx[] wird als Arbeitsindexliste benutzt; n_used gibt die Restzahl zurück. */
static int fit_robust(const float *x, const float *y, const float *w, int n,
                      int order, float tol, float coef[3], float *resid_rms,
                      int *n_used, float *xb, float *yb, float *wb)
{
    const float TRIM_K = 2.0f;
    const int min_pts = order + 2;
    int cnt = n;
    for (int i = 0; i < n; ++i) { xb[i] = x[i]; yb[i] = y[i]; wb[i] = w ? w[i] : 1.0f; }

    for (;;) {
        if (fit_poly(xb, yb, wb, cnt, order, coef, resid_rms) != 0) return -1;
        if (cnt <= min_pts) break;
        /* größtes Residuum finden */
        int worst = -1; float wr = 0.0f;
        for (int i = 0; i < cnt; ++i) {
            const float mdl = coef[0] + coef[1] * xb[i]
                            + ((order >= 2) ? coef[2] * xb[i] * xb[i] : 0.0f);
            const float e = fabsf(yb[i] - mdl);
            if (e > wr) { wr = e; worst = i; }
        }
        if (worst < 0 || wr <= TRIM_K * tol) break;
        for (int i = worst; i < cnt - 1; ++i) {
            xb[i] = xb[i + 1]; yb[i] = yb[i + 1]; wb[i] = wb[i + 1];
        }
        --cnt;
    }
    *n_used = cnt;
    return 0;
}

static float median_of(float *buf, int k)
{
    /* Kleines Insertion-Sort — k ist <= club_median_spectra (typ. 3). */
    for (int i = 1; i < k; ++i) {
        float key = buf[i];
        int j = i - 1;
        while (j >= 0 && buf[j] > key) { buf[j + 1] = buf[j]; --j; }
        buf[j + 1] = key;
    }
    return (k & 1) ? buf[k / 2] : 0.5f * (buf[k / 2 - 1] + buf[k / 2]);
}

/* Schätzt die Geschwindigkeit zum Impact aus den Frame-Messungen.
 * t[] ist relativ zum Impact (negativ = davor), aufsteigend sortiert.
 * scratch_med braucht >= n floats (nur für SHOT_EST_MEDIAN). */
static void estimate(shot_estimator_t est, const float *t, const float *v,
                     const float *w, int n,
                     int min_frames_fit, float slope_min, float slope_max,
                     float tol, int median_n, float *scr, int scr_len,
                     estimate_t *out)
{
    out->value = 0.0f; out->slope = 0.0f; out->fit_quality = 0.0f;
    out->n_consistent = 0; out->used_fallback = 0;
    if (n <= 0) return;

    int done = 0;

    /* Scratch für den robusten Fit in drei Bänder aufteilen. */
    const int band = scr_len / 3;
    float *xb = scr, *yb = scr + band, *wb = scr + 2 * band;
    const int fit_ok = (band >= n);

    /* Höchste Ordnung zuerst, dann absteigend zurückfallen. */
    for (int order = (est == SHOT_EST_FIT2 ? 2 : 1);
         order >= 1 && !done && fit_ok; --order) {
        if (est != SHOT_EST_FIT && est != SHOT_EST_FIT2) break;
        if (n < order + 2) continue;
        if (order == 1 && n < min_frames_fit) continue;

        float coef[3], rms; int used = n;
        if (fit_robust(t, v, w, n, order, tol, coef, &rms, &used,
                       xb, yb, wb) != 0) continue;
        if (coef[1] < slope_min || coef[1] > slope_max) continue;

        out->value = coef[0];            /* Wert bei t = 0 */
        out->slope = coef[1];
        /* Güte residuenbasiert: 1 wenn die Punkte praktisch auf der Kurve
         * liegen, 0 wenn die Streuung die Toleranz erreicht (ADR-23). */
        out->fit_quality = (tol > 0.0f) ? (1.0f - rms / tol) : 1.0f;
        if (out->fit_quality < 0.0f) out->fit_quality = 0.0f;
        if (out->fit_quality > 1.0f) out->fit_quality = 1.0f;
        /* Konsistenz gegen das Modell, über ALLE Frames (auch getrimmte). */
        for (int i = 0; i < n; ++i) {
            const float mdl = coef[0] + coef[1] * t[i]
                            + ((order >= 2) ? coef[2] * t[i] * t[i] : 0.0f);
            if (fabsf(v[i] - mdl) <= tol) ++out->n_consistent;
        }
        done = 1;
    }

    if (!done) {
        /* Fallback bzw. explizit gewählter Schätzer. */
        out->used_fallback = (est == SHOT_EST_FIT || est == SHOT_EST_FIT2);
        switch (est) {
        case SHOT_EST_MEDIAN: {
            int take = (median_n > 0 && median_n < n) ? median_n : n;
            if (take > scr_len) take = scr_len;
            for (int i = 0; i < take; ++i) scr[i] = v[n - take + i];
            out->value = median_of(scr, take);
            break;
        }
        case SHOT_EST_MAX: {
            out->value = v[0];
            for (int i = 1; i < n; ++i) if (v[i] > out->value) out->value = v[i];
            break;
        }
        case SHOT_EST_LAST:
        case SHOT_EST_FIT:
        case SHOT_EST_FIT2:
        default:
            out->value = v[n - 1];     /* impact-nächster Frame */
            break;
        }
        /* Konsistenz gegen den Punktschätzer. */
        for (int i = 0; i < n; ++i)
            if (fabsf(v[i] - out->value) <= tol) ++out->n_consistent;
        /* Ohne Fit keine Fit-Güte: neutral bewerten, nicht perfekt. */
        out->fit_quality = 0.5f;
        /* Steigung nur informativ. */
        if (n >= 3 && band >= n) {
            float coef[3], rms; int used = n;
            if (fit_robust(t, v, w, n, 1, tol, coef, &rms, &used, xb, yb, wb) == 0)
                out->slope = coef[1];
        }
    }
}

/* ---------------------------------------------------------------- Analyse */

typedef struct {
    int   n;            /* gültige Peaks (in scratch->t_ms/v/snr/bin) */
    int   win_frames;   /* Frames, die vollständig ins Fenster fielen */
    float best_snr;
    int   best_bin;
} window_stats_t;

/* Sammelt die gültigen Peaks eines Zeitfensters in die Scratch-Arrays.
 * Ein Frame zählt nur, wenn er VOLLSTÄNDIG im Fenster liegt (ADR-5) — die
 * Frame-Mitte allein würde bei 25,6 ms Framebreite Schlägerenergie von vor
 * dem Impact ins Ballfenster lassen. */
/* Liegt ein Frame VOLLSTÄNDIG im Fenster [w0, w1]? Beide Zeiten relativ zum
 * Impact. Diese Bedingung muss mit der in collect_window() Zeichen für Zeichen
 * übereinstimmen — sonst rechnet die Vorauswahl (ADR-54) einen Frame nicht, den
 * collect_window haben will, und das Ergebnis ändert sich stillschweigend.
 * Deshalb genau EINE Funktion, von beiden Seiten benutzt. */
static int frame_in_window(float f_start, float frame_len, float w0, float w1)
{
    const float f_end = f_start + frame_len;
    return !(f_start < w0 - 1e-3f || f_end > w1 + 1e-3f);
}

/* Frame-Vorauswahl (ADR-54).
 *
 * sg_compute() rechnete bisher ALLE Frames des Puffers — bei 160 ms Fenster
 * 22 Stück. Verwendet werden aber nur die, die vollständig in eines der beiden
 * Messfenster fallen: ~8. Die restlichen 14 FFTs kosten Rechenzeit UND
 * Spektrogramm-RAM, ohne je gelesen zu werden. Die Lücke zwischen
 * Schläger- und Ballfenster (hier -3..0 ms plus Framebreite) ist der größte
 * Block davon, deshalb reicht ein zusammenhängender Bereich nicht — es müssen
 * zwei getrennte sein.
 *
 * Rückgabe: Anzahl PASSENDER Frames — auch wenn davon nur max_sel in sel[]
 * geschrieben wurden. Der Aufrufer MUSS deshalb gegen max_sel prüfen: still
 * abschneiden hieße, das Ballfenster (das am Ende liegt) zu verlieren und einen
 * gültigen Schuss als `no_ball_peak` zu melden. */
static int select_frames(int n_total, int hop, float fs,
                         float impact_ms, float frame_len,
                         const shot_config_t *cfg, int *sel, int max_sel)
{
    int k = 0, want = 0;
    for (int f = 0; f < n_total; ++f) {
        const float f_start = sg_frame_start_ms_at(f, hop, fs) - impact_ms;
        if (frame_in_window(f_start, frame_len,
                            cfg->club_win_start_ms, cfg->club_win_end_ms) ||
            frame_in_window(f_start, frame_len,
                            cfg->ball_win_start_ms, cfg->ball_win_end_ms)) {
            ++want;
            if (k < max_sel) sel[k++] = f;
        }
    }
    return want;
}

static void collect_window(const sg_spectrogram_t *sg, const shot_config_t *cfg,
                           shot_scratch_t *scratch, float impact_ms,
                           float frame_len, float bin_hz,
                           float w0, float w1, float lo_hz, float hi_hz,
                           window_stats_t *st)
{
    st->n = 0; st->win_frames = 0; st->best_snr = 0.0f; st->best_bin = -1;
    const float k = cfg->doppler_hz_per_mps;

    for (int f = 0; f < sg->n_frames; ++f) {
        const float f_start = sg_frame_start_ms(sg, f) - impact_ms;
        if (!frame_in_window(f_start, frame_len, w0, w1)) continue;
        ++st->win_frames;
        if (st->n >= scratch->max_frames) break;        /* Scratch-Deckel */

        peak_spectrum_t ps = { sg_frame(sg, f), sg->n_bins, sg->fft_size,
                               sg->two_sided, bin_hz };
        peak_criteria_t pc = { lo_hz, hi_hz, cfg->peak_snr_db,
                               cfg->peak_abs_min_mag };
        peak_t pk;
        if (peak_find(&ps, &pc, scratch->peak_scratch, &pk) != 1) continue;

        scratch->t_ms[st->n] = sg_frame_time_ms(sg, f) - impact_ms;
        scratch->v[st->n]    = pk.freq_hz / k;
        scratch->snr[st->n]  = pk.snr_db;
        scratch->bin[st->n]  = pk.bin;
        if (st->n == 0 || pk.snr_db > st->best_snr) {
            st->best_snr = pk.snr_db;
            st->best_bin = pk.bin;
        }
        ++st->n;
    }
}

int shot_analyze(const float *samples, size_t n, size_t impact_index,
                 const shot_config_t *cfg, shot_scratch_t *scratch,
                 shot_result_t *out)
{
    if (out) {
        out->valid = 0; out->has_club = 0; out->reject = SHOT_REJ_BAD_ARGS;
        out->club_speed_ms = 0.0f; out->ball_speed_ms = 0.0f;
        out->smash = 0.0f; out->smash_uncertain = 0;
        out->conf_club = 0.0f; out->conf_ball = 0.0f;
        out->fft_frames = 0;
        out->club_frames = 0; out->ball_frames = 0;
        out->club_slope_ms_per_ms = 0.0f; out->ball_slope_ms_per_ms = 0.0f;
        out->club_fit_quality = 0.0f; out->ball_fit_quality = 0.0f;
        out->club_snr_db = 0.0f; out->ball_snr_db = 0.0f;
    }
    if (!samples || !cfg || !out || !scratch) return -1;
    if (!scratch->sg || !scratch->peak_scratch || !scratch->t_ms ||
        !scratch->v || !scratch->snr || !scratch->bin) return -1;

    const float fs = cfg->sample_rate_hz;
    const float k  = cfg->doppler_hz_per_mps;
    if (fs <= 0.0f || k <= 0.0f) return -1;
    if (impact_index >= n) return -1;

    const float impact_ms  = 1000.0f * (float)impact_index / fs;
    const float frame_len  = 1000.0f * (float)cfg->fft_size / fs;
    const float bin_hz     = fs / (float)cfg->fft_size;
    const float nyq        = fs * 0.5f;

    /* Erst auswählen, dann rechnen (ADR-54). Die Auswahl kostet n_total
     * Float-Vergleiche und spart typisch 14 von 22 FFTs. */
    const int n_total = sg_frame_count(n, cfg->fft_size, cfg->fft_hop);
    if (n_total < 1) {
        out->reject = SHOT_REJ_SPECTROGRAM;
        return -1;
    }
    const int n_sel = select_frames(n_total, cfg->fft_hop, fs, impact_ms,
                                    frame_len, cfg, scratch->frame_sel,
                                    scratch->max_frames);
    if (n_sel < 1) {
        /* Kein Frame passt vollständig in ein Messfenster — der Puffer ist zu
         * kurz oder der Impact liegt zu nah am Rand. Kein Spektrogramm-Fehler:
         * die Auswertung lief, sie hat nur nichts zu messen gefunden. Damit
         * verhält es sich genau wie vor dem Culling, wo alle Frames gerechnet
         * und dann von collect_window verworfen wurden. */
        out->reject = SHOT_REJ_NO_BALL_PEAK;
        return 0;
    }
    if (n_sel > scratch->max_frames) {
        /* Mehr passende Frames als Platz. Vor dem Culling scheiterte hier
         * sg_compute am selben Deckel; hart scheitern ist richtig, weil eine
         * abgeschnittene Auswahl das Ballfenster verlieren und einen guten
         * Schuss als "kein Ball" abstempeln würde. */
        out->reject = SHOT_REJ_SPECTROGRAM;
        return -1;
    }

    sg_params_t sp = { cfg->fft_size, cfg->fft_hop, fs,
                       scratch->frame_sel, n_sel };
    sg_spectrogram_t sg;
    if (sg_compute(samples, n, &sp, scratch->sg, &sg) != 0) {
        out->reject = SHOT_REJ_SPECTROGRAM;
        return -1;
    }
    if (sg.n_frames > scratch->max_frames) {
        out->reject = SHOT_REJ_SPECTROGRAM;
        return -1;
    }
    out->fft_frames = sg.n_frames;

    /* Suchbänder aus den Plausibilitätsbändern ableiten: ein Club-Peak kann
     * nicht schneller sein als club_v_max. Das verhindert, dass ein
     * (leckender) Ball-Peak als Schläger gemessen wird. */
    float club_max_hz = cfg->club_v_max * k;
    if (club_max_hz > nyq) club_max_hz = nyq;
    float ball_max_hz = cfg->ball_v_max * k;
    if (ball_max_hz > nyq) ball_max_hz = nyq;

    /* --- Fenster einsammeln und auswerten -------------------------------- */
    /* Club zuerst; die Ergebnisse landen in Locals, danach dürfen die
     * Scratch-Arrays für das Ballfenster wiederverwendet werden. */
    int   club_consist = 0, club_bin = -1, club_win_frames = 0;
    int   ball_consist = 0, ball_bin = -2, ball_win_frames = 0;

    {
        window_stats_t w;
        collect_window(&sg, cfg, scratch, impact_ms, frame_len, bin_hz,
                       cfg->club_win_start_ms, cfg->club_win_end_ms,
                       cfg->clutter_cutoff_hz, club_max_hz, &w);
        club_win_frames = w.win_frames;
        if (w.n > 0) {
            estimate_t e;
            estimate(cfg->club_estimator, scratch->t_ms, scratch->v,
                     scratch->snr, w.n,
                     cfg->club_min_frames_fit, cfg->club_slope_min,
                     cfg->club_slope_max, cfg->speed_tol_ms,
                     cfg->club_median_spectra, scratch->peak_scratch,
                     SG_BINS(cfg->fft_size), &e);
            out->has_club             = 1;
            out->club_speed_ms        = e.value;
            out->club_slope_ms_per_ms = e.slope;
            out->club_fit_quality     = e.fit_quality;
            out->club_frames          = w.n;
            out->club_snr_db          = w.best_snr;
            club_consist              = e.n_consistent;
            club_bin                  = w.best_bin;
        }
    }
    {
        window_stats_t w;
        collect_window(&sg, cfg, scratch, impact_ms, frame_len, bin_hz,
                       cfg->ball_win_start_ms, cfg->ball_win_end_ms,
                       cfg->ball_min_hz, ball_max_hz, &w);
        ball_win_frames = w.win_frames;
        if (w.n > 0) {
            estimate_t e;
            estimate(cfg->ball_estimator, scratch->t_ms, scratch->v,
                     scratch->snr, w.n,
                     cfg->ball_min_frames_fit, cfg->ball_slope_min,
                     cfg->ball_slope_max, cfg->speed_tol_ms,
                     0, scratch->peak_scratch,
                     SG_BINS(cfg->fft_size), &e);
            out->ball_speed_ms        = e.value;
            out->ball_slope_ms_per_ms = e.slope;
            out->ball_fit_quality     = e.fit_quality;
            out->ball_frames          = w.n;
            out->ball_snr_db          = w.best_snr;
            ball_consist              = e.n_consistent;
            ball_bin                  = w.best_bin;
        }
    }

    if (out->ball_frames == 0) {
        out->reject = SHOT_REJ_NO_BALL_PEAK;
    } else if (ball_consist < cfg->ball_min_consist) {
        out->reject = SHOT_REJ_BALL_INCONSISTENT;
    } else if (cfg->phantom_same_bin_reject && out->has_club &&
               club_bin == ball_bin) {
        /* Derselbe Bin in beiden Fenstern = durchlaufender Ton (ADR-10). */
        out->reject = SHOT_REJ_PHANTOM_SAME_BIN;
    } else if (cfg->harmonic_reject && out->has_club &&
               fabsf(out->ball_speed_ms - 2.0f * out->club_speed_ms)
                   <= cfg->harmonic_tol_ms) {
        /* Ball ~ 2x Schläger = 2. Harmonische aus ADC-Kompression (ADR-11). */
        out->reject = SHOT_REJ_HARMONIC;
    } else {
        out->reject = SHOT_OK;
        out->valid = 1;
    }

    /* --- Cosinus-Korrektur (Phase 3) ----------------------------------- */
    if (cfg->cosine_correction_deg != 0.0f) {
        float c;
        if (shot_cosine_correct(out->ball_speed_ms, cfg->cosine_correction_deg,
                                1.5f, &c) == 0)
            out->ball_speed_ms = c;
        if (out->has_club &&
            shot_cosine_correct(out->club_speed_ms, cfg->cosine_correction_deg,
                                1.5f, &c) == 0)
            out->club_speed_ms = c;
    }

    /* --- Smash + Plausibilität ------------------------------------------ */
    int smash_plausible = 1;          /* nicht anwendbar => plausibel */
    if (out->valid && out->has_club && out->club_speed_ms > 1e-3f) {
        out->smash = out->ball_speed_ms / out->club_speed_ms;
        out->smash_uncertain =
            (out->smash < cfg->smash_min || out->smash > cfg->smash_max) ? 1 : 0;
        smash_plausible = !out->smash_uncertain;
    }

    /* --- Confidence ----------------------------------------------------- */
    if (out->has_club) {
        conf_inputs_t ci = {
            out->club_snr_db, club_consist,
            club_win_frames > 0 ? club_win_frames : out->club_frames,
            (out->club_speed_ms >= cfg->club_v_min &&
             out->club_speed_ms <= cfg->club_v_max),
            smash_plausible,
            out->club_fit_quality
        };
        out->conf_club = confidence_score(&ci, &cfg->conf);
    }
    if (out->ball_frames > 0) {
        conf_inputs_t bi = {
            out->ball_snr_db, ball_consist,
            ball_win_frames > 0 ? ball_win_frames : out->ball_frames,
            (out->ball_speed_ms >= cfg->ball_v_min &&
             out->ball_speed_ms <= cfg->ball_v_max),
            smash_plausible,
            out->ball_fit_quality
        };
        out->conf_ball = confidence_score(&bi, &cfg->conf);
    }
    /* Verworfene Ereignisse melden keine Ball-Confidence. */
    if (!out->valid) out->conf_ball = 0.0f;

    return 0;
}

int shot_cosine_correct(float radial_ms, float angle_deg, float max_factor,
                        float *out)
{
    if (!out) return -1;
    *out = radial_ms;
    if (angle_deg == 0.0f) return 0;
    if (!(max_factor >= 1.0f)) max_factor = 1.0f;

    const float c = cosf(fabsf(angle_deg) * LM_PI / 180.0f);
    if (c <= 0.0f) return -1;                    /* >= 90 Grad: sinnlos */
    const float factor = 1.0f / c;
    if (factor > max_factor) return -1;          /* zu steil (ADR-20) */
    *out = radial_ms * factor;
    return 0;
}
