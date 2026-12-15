/*
 * display.c - Terminal dashboard
 *
 * Draws the dashboard with ANSI colors and box-drawing characters.  All
 * output goes to the FILE * it is given, so tests can render into a
 * temporary file and check what a user would see.
 */

#include <math.h>
#include <stdio.h>

#include "display.h"
#include "dose.h"

/* ── ANSI Color Codes ───────────────────────────────────────────────── */

#define RESET       "\033[0m"
#define BOLD        "\033[1m"
#define DIM         "\033[2m"
#define RED         "\033[31m"
#define GREEN       "\033[32m"
#define YELLOW      "\033[33m"
#define CYAN        "\033[36m"
#define WHITE       "\033[37m"
#define BG_RED      "\033[41m"

#define BAR_WIDTH   25

/*
 * Level bands for the dB row, compared on the level as it is shown
 * (rounded down to 0.1 dB), so one printed number always gets one label.
 * LOUD starts where the dose starts counting (DOSE_THRESHOLD_DB).  VERY
 * LOUD starts at a printed 94.0 dB, the level that uses up a whole day's
 * allowance in ALERT_TIME_LEFT_SECONDS (1 h).  From a fresh start at a
 * steady level it is red when the status line is red for the time left,
 * except between a raw 93.9999 and 94.0012 dB, where the dB row turns red
 * a moment early.  With dose already used, the status turns red at lower
 * levels too.
 */
#define DB_VERY_LOUD   94.0
#define DB_MODERATE    70.0

/* ── View ───────────────────────────────────────────────────────────── */

void dashboard_view_update(DashboardView *view, const SharedSnapshot *snap,
                           double now, double started)
{
    view->has_reading = snap->processed > 0;
    view->db          = view->has_reading ? snap->db : 0.0f;
    view->dose        = snap->dose;
    view->time_left   = snap->time_left;
    view->reading_age = view->has_reading ? now - snap->sample_time : 0.0;
    view->elapsed     = now - started;
}

/* ── Formatting ─────────────────────────────────────────────────────── */

void format_duration(double seconds, char *buf, size_t bufsize)
{
    if (isinf(seconds) && seconds > 0.0) {
        snprintf(buf, bufsize, "∞");
        return;
    }
    if (!(seconds >= 0.0)) {
        snprintf(buf, bufsize, "--");
        return;
    }

    long s   = (long)seconds;
    long h   = s / 3600;
    long m   = (s % 3600) / 60;
    long sec = s % 60;

    if (h > 0)
        snprintf(buf, bufsize, "%ldh %ldm %lds", h, m, sec);
    else if (m > 0)
        snprintf(buf, bufsize, "%ldm %lds", m, sec);
    else
        snprintf(buf, bufsize, "%lds", sec);
}

void format_countdown(double seconds, char *buf, size_t bufsize)
{
    format_duration(dose_countdown_seconds(seconds), buf, bufsize);
}

/*
 * The dose is rounded down, never up, so the dashboard does not show
 * "100.0%" while the limit has not been reached (dose_limit_reached).
 * The tiny epsilon keeps values like 12.34, stored as 12.3399999…, at
 * 12.34.
 */
void format_dose(double dose, char *buf, size_t bufsize)
{
    if (!(dose >= 0.0)) {
        snprintf(buf, bufsize, "--");
        return;
    }
    if (dose < 10.0) {
        snprintf(buf, bufsize, "%.2f%%", floor(dose * 100.0 + 1e-6) / 100.0);
        return;
    }
    /*
     * Show 100.0% exactly when dose_limit_reached() says so.  Rounding
     * already gives 100.0 for a dose within the tolerance while it is
     * below 1e-7; fmax keeps that true if the tolerance ever grows.
     */
    double shown = floor(dose * 10.0 + 1e-6) / 10.0;
    shown = dose_limit_reached(dose) ? fmax(shown, 100.0) : fmin(shown, 99.9);
    snprintf(buf, bufsize, "%.1f%%", shown);
}

/* ── Colors and Bar ─────────────────────────────────────────────────── */

/* The colour of each tier, the same as its LED (gpio_pattern) */
static const char *alert_color(DoseAlert alert)
{
    switch (alert) {
    case DOSE_ALERT_LIMIT:
    case DOSE_ALERT_DANGER:
    case DOSE_ALERT_SOON:
        return RED;
    case DOSE_ALERT_WARNING:
    case DOSE_ALERT_CAUTION:
        return YELLOW;
    case DOSE_ALERT_OK:
        return GREEN;
    case DOSE_ALERT_WAITING:
        break;
    }
    return DIM;
}

/*
 * The dose and Time Left rows take their colour from dose_alert() with
 * the other input left out, so their boundaries are the status line's
 * and are written down once, in dose.c.
 */
static const char *dose_color(double dose)
{
    return alert_color(dose_alert(1, dose, INFINITY));
}

static const char *time_left_color(double seconds)
{
    return alert_color(dose_alert(1, 0.0, seconds));
}

/* The dB level as the dashboard prints it: rounded down to 0.1 dB */
static double shown_db(float db)
{
    /* db is a float, so 94.1 arrives as 94.0999985; the epsilon keeps it */
    return floor((double)db * 10.0 + 1e-3) / 10.0;
}

/* The band a printed level falls in: the number's colour and its label */
typedef struct {
    const char *color;
    const char *label;
} DbBand;

/* Levels that add to the dose are at least yellow */
static DbBand db_band(double shown)
{
    if (shown >= DB_VERY_LOUD)      return (DbBand){ RED,    RED "🔴 VERY LOUD" };
    if (shown >= DOSE_THRESHOLD_DB) return (DbBand){ YELLOW, YELLOW "🟡 LOUD" };
    if (shown >= DB_MODERATE)       return (DbBand){ GREEN,  GREEN "🟢 MODERATE" };
    return (DbBand){ GREEN, DIM "🔵 QUIET" };
}

static void render_bar(FILE *out, double dose)
{
    /* Full whenever the limit is reached, as the 100.0% beside it says */
    int filled = dose_limit_reached(dose) ? BAR_WIDTH : (int)(dose / 100.0 * BAR_WIDTH);
    if (filled > BAR_WIDTH) filled = BAR_WIDTH;
    if (filled < 0) filled = 0;

    fputs(dose_color(dose), out);
    for (int i = 0; i < filled; i++)         fputs("█", out);
    fputs(RESET DIM, out);
    for (int i = filled; i < BAR_WIDTH; i++) fputs("░", out);
    fputs(RESET, out);
}

/* ── Dashboard ──────────────────────────────────────────────────────── */

void display_dashboard(FILE *out, const DashboardView *view)
{
    char dose_buf[32];
    char time_buf[64];
    char elapsed_buf[64];
    format_dose(view->dose, dose_buf, sizeof(dose_buf));
    format_countdown(view->time_left, time_buf, sizeof(time_buf));
    format_duration(view->elapsed, elapsed_buf, sizeof(elapsed_buf));

    fputs("\033[H\033[2J", out);

    /* The headphone emoji is two columns wide, so the title row has one
     * space fewer than its width in characters suggests. */
    fputs(BOLD CYAN "  ╔══════════════════════════════════════════════════╗\n", out);
    fputs("  ║          🎧  HEARING STRAIN MONITOR              ║\n", out);
    fputs("  ╠══════════════════════════════════════════════════╣" RESET "\n", out);

    /* Input mode indicator */
    if (view->simulated)
        fputs(CYAN "  ║" RESET "  " DIM "Mode:" RESET "        " DIM "Simulation" RESET "\n", out);
    else
        fputs(CYAN "  ║" RESET "  " DIM "Mode:" RESET "        " CYAN "I2S MEMS Microphone" RESET "\n", out);

    /* dB level, or a placeholder until the first reading arrives */
    if (!view->has_reading) {
        fputs(CYAN "  ║" RESET "  " DIM "dB Level:" RESET "    " DIM "waiting for the first reading…" RESET "\n", out);
    } else {
        double db = shown_db(view->db);
        DbBand band = db_band(db);
        fprintf(out, CYAN "  ║" RESET "  " DIM "dB Level:" RESET "    %s%5.1f dB" RESET "   %s" RESET,
                band.color, db, band.label);
        fputs("\n", out);

        /* On its own row, so the dB row stays inside the box */
        if (view->reading_age > DISPLAY_STALE_SECONDS) {
            char age_buf[64];
            format_duration(view->reading_age, age_buf, sizeof(age_buf));
            fprintf(out, CYAN "  ║" RESET "  " YELLOW "              no new reading for %s" RESET "\n", age_buf);
        }
    }

    /* Dose bar: share of the day's NIOSH allowance used so far */
    fputs(CYAN "  ║" RESET "  " DIM "Daily dose:" RESET "  ", out);
    render_bar(out, view->dose);
    fprintf(out, "  %s%s" RESET "\n", dose_color(view->dose), dose_buf);

    /* Time until the dose reaches 100% at recent levels (LEVEL_HOLD_SECONDS) */
    fputs(CYAN "  ║" RESET "  " DIM "Time Left:" RESET "   ", out);
    if (!view->has_reading) {
        fputs(DIM "--" RESET, out);
    } else if (isinf(view->time_left)) {
        fprintf(out, GREEN "%s" RESET DIM "  (below %.0f dB, adds no dose)" RESET,
                time_buf, DOSE_THRESHOLD_DB);
    } else if (view->time_left <= 0.0) {
        fputs(BOLD RED "limit reached" RESET, out);
    } else {
        fprintf(out, "%s%s" RESET DIM "  at recent levels" RESET,
                time_left_color(view->time_left), time_buf);
    }
    fputs("\n", out);

    /* Elapsed time */
    fprintf(out, CYAN "  ║" RESET "  " DIM "Elapsed:" RESET "     %s\n", elapsed_buf);

    fputs(BOLD CYAN "  ╠══════════════════════════════════════════════════╣" RESET "\n", out);

    /* Status: one line for the tier dose_alert() picks, as the LEDs do */
    fputs(CYAN "  ║" RESET "  " DIM "Status:" RESET "  ", out);
    switch (dose_alert(view->has_reading, view->dose, view->time_left)) {
    case DOSE_ALERT_WAITING:
        fputs(DIM "  ⏳  WAITING FOR THE FIRST READING  " RESET, out);
        break;
    case DOSE_ALERT_LIMIT:
        fputs(BOLD BG_RED WHITE "  🛑  LIMIT REACHED — TAKE A BREAK  " RESET, out);
        break;
    case DOSE_ALERT_DANGER:
        fputs(BOLD RED "  ⛔  DANGER — HIGH EXPOSURE  " RESET, out);
        break;
    case DOSE_ALERT_SOON:
        fprintf(out, BOLD RED "  ⛔  LOUD — LIMIT IN %s  " RESET, time_buf);
        break;
    case DOSE_ALERT_WARNING:
        fputs(BOLD YELLOW "  ⚠   WARNING — MODERATE EXPOSURE  " RESET, out);
        break;
    case DOSE_ALERT_CAUTION:
        fprintf(out, BOLD YELLOW "  ⚠   LOUD — LIMIT IN %s  " RESET, time_buf);
        break;
    case DOSE_ALERT_OK:
        fputs(BOLD GREEN "  ✅  OK — LOW EXPOSURE SO FAR  " RESET, out);
        break;
    }
    fputs("\n", out);

    fputs(BOLD CYAN "  ╚══════════════════════════════════════════════════╝" RESET "\n", out);

    if (view->notice)
        fprintf(out, "\n" YELLOW "  ⚠  %s" RESET "\n", view->notice);
    fputs("\n" DIM "  Press Ctrl-C to stop monitoring." RESET "\n", out);

    fflush(out);
}

void display_summary(FILE *out, int measured, double dose, double elapsed)
{
    char dose_buf[32];
    char elapsed_buf[64];
    format_dose(dose, dose_buf, sizeof(dose_buf));
    format_duration(elapsed, elapsed_buf, sizeof(elapsed_buf));

    fputs("\n" BOLD CYAN "  Hearing Strain Monitor stopped." RESET "\n", out);
    if (measured)
        fprintf(out, "  " DIM "Final noise dose:" RESET " %s%s" RESET DIM " of the daily limit" RESET "\n",
                dose_color(dose), dose_buf);
    else
        fputs(DIM "  No readings were taken, so there is no dose to report." RESET "\n", out);
    fprintf(out, DIM "  Total monitoring time: %s\n" RESET, elapsed_buf);
    fflush(out);
}
