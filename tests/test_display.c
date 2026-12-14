/*
 * test_display.c - Tests for the dashboard formatting and output
 *
 * The dashboard is rendered into a temporary file, its ANSI color codes
 * are stripped, and the text a user would read is checked.
 */

#include <string.h>

#include "../display.h"
#include "../dose.h"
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
    format_dose(12.34, buf, sizeof(buf));   CHECK(strcmp(buf, "12.3%") == 0);
    format_dose(57.25, buf, sizeof(buf));   CHECK(strcmp(buf, "57.2%") == 0);
    format_dose(143.0, buf, sizeof(buf));   CHECK(strcmp(buf, "143.0%") == 0);

    /* Rounded down, so the limit is never shown before it is reached */
    format_dose(9.999, buf, sizeof(buf));   CHECK(strcmp(buf, "9.99%") == 0);
    format_dose(99.95, buf, sizeof(buf));   CHECK(strcmp(buf, "99.9%") == 0);
    format_dose(99.999, buf, sizeof(buf));  CHECK(strcmp(buf, "99.9%") == 0);
    format_dose(100.0, buf, sizeof(buf));   CHECK(strcmp(buf, "100.0%") == 0);
}

static void test_dashboard_shows_reading(void)
{
    char text[8192];
    DashboardView view = sample_view();
    render(&view, text, sizeof(text));

    CHECK(strstr(text, "Simulation") != NULL);
    CHECK(strstr(text, "91.0") != NULL);
    CHECK(strstr(text, "LOUD") != NULL);
    CHECK(strstr(text, "Daily dose:") != NULL);
    CHECK(strstr(text, "12.3%") != NULL);
    CHECK(strstr(text, "2h 0m 0s  at this level") != NULL);
    CHECK(strstr(text, "Elapsed:     2m 5s") != NULL);
    CHECK(strstr(text, "OK — LOW EXPOSURE SO FAR") != NULL);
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
    CHECK(strstr(text, "WAITING FOR THE FIRST READING") != NULL);
    CHECK(strstr(text, "OK") == NULL);           /* nothing measured yet */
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
    CHECK(strstr(text, "140.0%") != NULL);
    CHECK(strstr(text, "limit reached") != NULL);
    CHECK(strstr(text, "at this level") == NULL);   /* nothing left to count down */
}

/* A very loud room is flagged at once, before the dose has built up */
static void test_loud_level_with_low_dose(void)
{
    char text[8192];
    DashboardView view = sample_view();
    view.db = 105.0f;
    view.dose = 1.0;
    view.time_left = dose_seconds_left(1.0, 105.0);
    render(&view, text, sizeof(text));

    CHECK(strstr(text, "VERY LOUD") != NULL);
    CHECK(strstr(text, "LOUD — LIMIT IN 4m") != NULL);
    CHECK(strstr(text, "OK — LOW EXPOSURE") == NULL);
}

/* Levels that count toward the dose read as loud, even below 85 dB */
static void test_counted_level_reads_loud(void)
{
    char text[8192];
    DashboardView view = sample_view();
    view.db = 82.0f;
    view.time_left = 10.0 * 3600.0;
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "🟡 LOUD") != NULL);
    CHECK(strstr(text, "MODERATE") == NULL);
}

/* Count terminal columns: one per character, two for the headphone emoji */
static size_t columns(const char *line, size_t len)
{
    size_t cols = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)line[i];
        if ((c & 0xC0) == 0x80)
            continue;                   /* UTF-8 continuation byte */
        cols += (c >= 0xF0) ? 2 : 1;    /* 4-byte sequences are emoji */
    }
    return cols;
}

/* The box edges line up, and the dose line stays inside the box */
static void test_layout_fits_the_box(void)
{
    char text[8192];
    DashboardView view = sample_view();
    view.dose = 143.0;
    render(&view, text, sizeof(text));

    size_t border = 0, title = 0, dose = 0;
    for (char *line = text; *line; ) {
        char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        if (strstr(line, "╔") && strstr(line, "╔") < line + len)
            border = columns(line, len);
        else if (strstr(line, "HEARING STRAIN") && strstr(line, "HEARING STRAIN") < line + len)
            title = columns(line, len);
        else if (strstr(line, "Daily dose:") && strstr(line, "Daily dose:") < line + len)
            dose = columns(line, len);
        if (!end) break;
        line = end + 1;
    }
    CHECK(border > 0);
    CHECK(title == border);
    CHECK(dose > 0 && dose <= border);
}

/* A hardware warning stays on screen after the screen is cleared */
static void test_notice_stays_visible(void)
{
    char text[8192];
    DashboardView view = sample_view();
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "GPIO") == NULL);

    view.notice = "GPIO init failed: LEDs and buzzer are off";
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "GPIO init failed: LEDs and buzzer are off") != NULL);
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
    test_loud_level_with_low_dose();
    test_counted_level_reads_loud();
    test_layout_fits_the_box();
    test_notice_stays_visible();
    return check_report("test_display");
}
