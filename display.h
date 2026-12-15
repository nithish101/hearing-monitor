/*
 * display.h - Terminal dashboard
 *
 * The dashboard is drawn from a DashboardView, a plain snapshot copied out
 * of SharedData under the mutex, so drawing never holds the lock and the
 * output can be tested by rendering into a temporary file.
 */

#ifndef DISPLAY_H
#define DISPLAY_H

#include <stddef.h>
#include <stdio.h>

#include "shared.h"

typedef struct {
    int    has_reading;   /* 0 until the first sample arrives            */
    int    simulated;     /* 1 in simulation mode, 0 with a microphone   */
    float  db;            /* latest level                                */
    double dose;          /* percent of the daily limit, not capped      */
    double time_left;     /* seconds to 100% at recent levels, or INFINITY */
    double elapsed;       /* seconds since monitoring started            */
    double reading_age;   /* seconds since the reading shown was taken   */
    const char *notice;   /* warning to keep on screen, or NULL          */
} DashboardView;

/*
 * A reading older than this is flagged as stale on the dashboard, so a
 * stalled microphone is visible instead of an old level looking current.
 */
#define DISPLAY_STALE_SECONDS  3.0

/*
 * dashboard_view_update - fill a view's reading fields from a snapshot
 *
 * Shows nothing measured until the first reading has been processed
 * (has_reading = 0), so the dashboard never pairs an old dose with a new
 * level or shows a made-up 0 dB.  simulated and notice are left alone.
 *
 * @param now      monotonic_seconds() at the time of drawing
 * @param started  monotonic_seconds() when monitoring started
 */
void dashboard_view_update(DashboardView *view, const SharedSnapshot *snap,
                           double now, double started);

/*
 * format_duration - write a duration such as "1h 5m 3s", "4m 0s" or "9s"
 *
 * INFINITY is written as "∞", and a negative or NaN value as "--".
 * Fractions of a second are dropped.
 */
void format_duration(double seconds, char *buf, size_t bufsize);

/*
 * format_countdown - like format_duration, but rounds up, so a countdown
 *                    shows "1s" until it has really run out, never "0s"
 */
void format_countdown(double seconds, char *buf, size_t bufsize);

/*
 * format_dose - write a dose percentage such as "0.42%" or "57.3%"
 *
 * Below 10% two decimals are shown, so a dose that is growing slowly
 * still visibly moves instead of sitting at 0.0% for the first minutes.
 */
void format_dose(double dose, char *buf, size_t bufsize);

/*
 * display_dashboard - clear the screen and draw the dashboard to `out`
 */
void display_dashboard(FILE *out, const DashboardView *view);

/*
 * display_summary - print the final dose and monitoring time on exit
 *
 * @param measured  0 if no reading was ever processed (for example the
 *                  microphone failed at once): then no dose is reported,
 *                  rather than a 0.00% that was never measured
 */
void display_summary(FILE *out, int measured, double dose, double elapsed);

#endif /* DISPLAY_H */
