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
#include "shared.h"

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

void format_dose(double dose, char *buf, size_t bufsize)
{
    if (dose < 10.0)
        snprintf(buf, bufsize, "%.2f%%", dose);
    else
        snprintf(buf, bufsize, "%.1f%%", dose);
}

/* ── Colors and Bar ─────────────────────────────────────────────────── */

static const char *dose_color(double dose)
{
    if (dose >= ALERT_DANGER)  return RED;
    if (dose >= ALERT_WARNING) return YELLOW;
    return GREEN;
}

static const char *db_color(float db)
{
    if (db >= 95.0f) return RED;
    if (db >= DOSE_CRITERION_DB) return YELLOW;
    return GREEN;
}

static void render_bar(FILE *out, double dose)
{
    int filled = (int)(dose / 100.0 * BAR_WIDTH);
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
    format_duration(view->time_left, time_buf, sizeof(time_buf));
    format_duration(view->elapsed, elapsed_buf, sizeof(elapsed_buf));

    const char *color = dose_color(view->dose);

    fputs("\033[H\033[2J", out);

    fputs(BOLD CYAN "  ╔══════════════════════════════════════════════════╗\n", out);
    fputs("  ║          🎧  HEARING STRAIN MONITOR             ║\n", out);
    fputs("  ╠══════════════════════════════════════════════════╣" RESET "\n", out);

    /* Input mode indicator */
    if (view->simulated)
        fputs("  ║  " DIM "Mode:" RESET "        " DIM "Simulation" RESET "\n", out);
    else
        fputs("  ║  " DIM "Mode:" RESET "        " CYAN "I2S MEMS Microphone" RESET "\n", out);

    /* dB level, or a placeholder until the first reading arrives */
    if (!view->has_reading) {
        fputs("  ║  " DIM "dB Level:" RESET "    " DIM "waiting for the first reading…" RESET "\n", out);
    } else {
        fprintf(out, "  ║  " DIM "dB Level:" RESET "    %s%-6.1f dB" RESET,
                db_color(view->db), view->db);
        if (view->db >= 95.0f)                   fputs("   " RED "🔴 VERY LOUD" RESET, out);
        else if (view->db >= DOSE_CRITERION_DB)  fputs("   " YELLOW "🟡 LOUD" RESET, out);
        else if (view->db >= 70.0f)              fputs("   " GREEN "🟢 MODERATE" RESET, out);
        else                                     fputs("   " DIM "🔵 QUIET" RESET, out);
        if (view->reading_age > DISPLAY_STALE_SECONDS) {
            char age_buf[64];
            format_duration(view->reading_age, age_buf, sizeof(age_buf));
            fprintf(out, "   " YELLOW "(no new reading for %s)" RESET, age_buf);
        }
        fputs("\n", out);
    }

    /* Dose bar: share of the day's NIOSH allowance used so far */
    fputs("  ║  " DIM "Noise dose:" RESET "  ", out);
    render_bar(out, view->dose);
    fprintf(out, "  %s%s" RESET DIM " of daily limit" RESET "\n", color, dose_buf);

    /* Time until the dose reaches 100% at the current level */
    fputs("  ║  " DIM "Time Left:" RESET "   ", out);
    if (!view->has_reading) {
        fputs(DIM "--" RESET, out);
    } else {
        fprintf(out, "%s%s" RESET, color, time_buf);
        if (isinf(view->time_left))
            fprintf(out, DIM "  (below %.0f dB, adds no dose)" RESET, DOSE_THRESHOLD_DB);
        else if (view->time_left > 0.0)
            fputs(DIM "  at this level" RESET, out);
    }
    fputs("\n", out);

    /* Elapsed time */
    fprintf(out, "  ║  " DIM "Elapsed:" RESET "     %s\n", elapsed_buf);

    fputs(BOLD CYAN "  ╠══════════════════════════════════════════════════╣" RESET "\n", out);

    /* Status line with alert */
    fputs("  ║  " DIM "Status:" RESET "  ", out);
    if (view->dose >= 100.0)
        fputs(BOLD BG_RED WHITE "  🛑  DAILY LIMIT REACHED — TAKE A BREAK  " RESET, out);
    else if (view->dose >= ALERT_DANGER)
        fputs(BOLD RED "  ⛔  DANGER — HIGH EXPOSURE  " RESET, out);
    else if (view->dose >= ALERT_WARNING)
        fputs(BOLD YELLOW "  ⚠   WARNING — MODERATE EXPOSURE  " RESET, out);
    else
        fputs(BOLD GREEN "  ✅  SAFE — LOW EXPOSURE  " RESET, out);
    fputs("\n", out);

    fputs(BOLD CYAN "  ╚══════════════════════════════════════════════════╝" RESET "\n", out);
    fputs("\n" DIM "  Press Ctrl-C to stop monitoring." RESET "\n", out);

    fflush(out);
}

void display_summary(FILE *out, double dose, double elapsed)
{
    char dose_buf[32];
    char elapsed_buf[64];
    format_dose(dose, dose_buf, sizeof(dose_buf));
    format_duration(elapsed, elapsed_buf, sizeof(elapsed_buf));

    fputs("\n" BOLD CYAN "  Hearing Strain Monitor stopped." RESET "\n", out);
    fprintf(out, DIM "  Final noise dose: %s of the daily limit\n" RESET, dose_buf);
    fprintf(out, DIM "  Total monitoring time: %s\n" RESET, elapsed_buf);
    fflush(out);
}
