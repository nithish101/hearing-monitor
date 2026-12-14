/*
 * test_display.c - Tests for the dashboard formatting and output
 *
 * The dashboard is rendered into a temporary file, its ANSI color codes
 * are stripped, and the text a user would read is checked.
 */

#include <string.h>

#include "../display.h"
#include "check.h"

/* Render a view and return its text without ANSI escape sequences */
static void render(const DashboardView *view, char *text, size_t size)
{
    FILE *out = tmpfile();
    CHECK(out != NULL);
    if (!out) {
        text[0] = '\0';
        return;
    }

    display_dashboard(out, view);
    rewind(out);

    size_t n = 0;
    int c;
    while ((c = fgetc(out)) != EOF && n + 1 < size) {
        if (c == '\033') {
            /* Skip "ESC [ params letter" */
            while ((c = fgetc(out)) != EOF && !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')))
                ;
            continue;
        }
        text[n++] = (char)c;
    }
    text[n] = '\0';
    fclose(out);
}

static DashboardView sample_view(void)
{
    DashboardView view;
    memset(&view, 0, sizeof(view));
    view.has_reading = 1;
    view.simulated   = 1;
    view.db          = 91.0f;
    view.dose        = 12.34;
    view.time_left   = 2.0 * 3600.0;
    view.elapsed     = 125.0;
    return view;
}

static void test_format_duration(void)
{
    char buf[64];
    format_duration(0.0, buf, sizeof(buf));         CHECK(strcmp(buf, "0s") == 0);
    format_duration(59.9, buf, sizeof(buf));        CHECK(strcmp(buf, "59s") == 0);
    format_duration(60.0, buf, sizeof(buf));        CHECK(strcmp(buf, "1m 0s") == 0);
    format_duration(3725.0, buf, sizeof(buf));      CHECK(strcmp(buf, "1h 2m 5s") == 0);
    format_duration(91400.0, buf, sizeof(buf));     CHECK(strcmp(buf, "25h 23m 20s") == 0);
    format_duration(INFINITY, buf, sizeof(buf));    CHECK(strcmp(buf, "∞") == 0);
    format_duration(-1.0, buf, sizeof(buf));        CHECK(strcmp(buf, "--") == 0);
    format_duration(NAN, buf, sizeof(buf));         CHECK(strcmp(buf, "--") == 0);
    format_duration(-INFINITY, buf, sizeof(buf));   CHECK(strcmp(buf, "--") == 0);
}

static void test_format_dose(void)
{
    char buf[32];
    format_dose(0.0, buf, sizeof(buf));     CHECK(strcmp(buf, "0.00%") == 0);
    format_dose(0.042, buf, sizeof(buf));   CHECK(strcmp(buf, "0.04%") == 0);
    format_dose(9.99, buf, sizeof(buf));    CHECK(strcmp(buf, "9.99%") == 0);
    format_dose(57.25, buf, sizeof(buf));   CHECK(strcmp(buf, "57.2%") == 0 || strcmp(buf, "57.3%") == 0);
    format_dose(143.0, buf, sizeof(buf));   CHECK(strcmp(buf, "143.0%") == 0);
}

static void test_dashboard_shows_reading(void)
{
    char text[8192];
    DashboardView view = sample_view();
    render(&view, text, sizeof(text));

    CHECK(strstr(text, "Simulation") != NULL);
    CHECK(strstr(text, "91.0") != NULL);
    CHECK(strstr(text, "LOUD") != NULL);
    CHECK(strstr(text, "12.3% of daily limit") != NULL);
    CHECK(strstr(text, "2h 0m 0s  at this level") != NULL);
    CHECK(strstr(text, "Elapsed:     2m 5s") != NULL);
    CHECK(strstr(text, "SAFE") != NULL);
}

static void test_dashboard_before_first_reading(void)
{
    char text[8192];
    DashboardView view = sample_view();
    view.has_reading = 0;
    view.dose = 0.0;
    view.db = 0.0f;
    render(&view, text, sizeof(text));

    CHECK(strstr(text, "waiting for the first reading") != NULL);
    CHECK(strstr(text, "0.0 dB") == NULL);       /* no fake silent reading */
    CHECK(strstr(text, "Time Left:   --") != NULL);
}

static void test_dashboard_quiet_level(void)
{
    char text[8192];
    DashboardView view = sample_view();
    view.db = 62.0f;
    view.time_left = INFINITY;
    render(&view, text, sizeof(text));

    CHECK(strstr(text, "QUIET") != NULL);
    CHECK(strstr(text, "∞  (below 80 dB, adds no dose)") != NULL);
}

static void test_dashboard_alert_levels(void)
{
    char text[8192];
    DashboardView view = sample_view();

    view.dose = 65.0;
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "WARNING") != NULL);

    view.dose = 85.0;
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "DANGER") != NULL);

    view.dose = 140.0;
    view.time_left = 0.0;
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "DAILY LIMIT REACHED") != NULL);
    CHECK(strstr(text, "140.0% of daily limit") != NULL);
    CHECK(strstr(text, "at this level") == NULL);   /* nothing left to count down */
}

static void test_microphone_mode(void)
{
    char text[8192];
    DashboardView view = sample_view();
    view.simulated = 0;
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "I2S MEMS Microphone") != NULL);
    CHECK(strstr(text, "Simulation") == NULL);
}

/* A reading that stopped updating says how old it is */
static void test_stale_reading(void)
{
    char text[4096];
    DashboardView view = sample_view();

    view.reading_age = 1.0;
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "no new reading") == NULL);

    view.reading_age = 12.0;
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "no new reading for 12s") != NULL);
}

int main(void)
{
    test_format_duration();
    test_format_dose();
    test_dashboard_shows_reading();
    test_dashboard_before_first_reading();
    test_dashboard_quiet_level();
    test_dashboard_alert_levels();
    test_microphone_mode();
    test_stale_reading();
    return check_report("test_display");
}
