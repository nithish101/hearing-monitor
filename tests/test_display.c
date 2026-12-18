/*
 * test_display.c - Tests for the dashboard formatting and output
 *
 * The dashboard is rendered into a temporary file, its ANSI color codes
 * are stripped, and the text a user would read is checked.
 */

#include <string.h>

#include "../display.h"
#include "../dose.h"
#include "../gpio.h"
#include "check.h"

/* Render a view and return its text, with ANSI escape sequences or without */
static void render_raw(const DashboardView *view, char *text, size_t size, int keep_ansi)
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
        if (c == '\033' && !keep_ansi) {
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

static void render(const DashboardView *view, char *text, size_t size)
{
    render_raw(view, text, size, 0);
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
    CHECK(strstr(text, "2h 0m 0s  at recent levels") != NULL);
    CHECK(strstr(text, "Elapsed:     2m 5s") != NULL);
    CHECK(strstr(text, "LOUD — LIMIT IN 2h 0m 0s") != NULL);   /* < 4 h: caution */
}

static void test_dashboard_ok(void)
{
    char text[8192];
    DashboardView view = sample_view();
    view.db = 84.0f;
    view.time_left = dose_seconds_left(view.dose, 84.0);
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "OK — LOW EXPOSURE SO FAR") != NULL);
    CHECK(strstr(text, "LIMIT IN") == NULL);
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
    CHECK(strstr(text, "LIMIT REACHED — TAKE A BREAK") != NULL);
    CHECK(strstr(text, "140.0%") != NULL);
    CHECK(strstr(text, "limit reached") != NULL);
    CHECK(strstr(text, "at recent levels") == NULL);   /* nothing left to count down */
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

    /* Under an hour left outranks a moderate dose, as on the LEDs */
    view.dose = 65.0;
    view.time_left = dose_seconds_left(65.0, 105.0);
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "LOUD — LIMIT IN") != NULL);
    CHECK(strstr(text, "WARNING") == NULL);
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

/*
 * Count terminal columns: one per character, two for emoji.  The status
 * icons ✅ ⛔ ⏳ are three-byte characters that terminals also draw two
 * columns wide; ⚠ is drawn one column wide.
 */
static size_t columns(const char *line, size_t len)
{
    size_t cols = 0;
    for (size_t i = 0; i < len; ) {
        unsigned char c = (unsigned char)line[i];
        unsigned long cp;
        size_t n;
        if (c < 0x80)      { cp = c;        n = 1; }
        else if (c < 0xE0) { cp = c & 0x1F; n = 2; }
        else if (c < 0xF0) { cp = c & 0x0F; n = 3; }
        else               { cp = c & 0x07; n = 4; }
        for (size_t k = 1; k < n && i + k < len; k++)
            cp = (cp << 6) | ((unsigned char)line[i + k] & 0x3F);
        i += n;
        if (cp == 0xFE0F)
            continue;                   /* emoji presentation selector */
        cols += (cp >= 0x1F000 || cp == 0x2705 || cp == 0x26D4 || cp == 0x23F3) ? 2 : 1;
    }
    return cols;
}

/* Widest line of a render, and the width of the box's top border */
static void measure(const char *text, size_t *border, size_t *title, size_t *widest)
{
    *border = *title = *widest = 0;
    for (const char *line = text; *line; ) {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        size_t cols = columns(line, len);
        const char *top = strstr(line, "╔");
        const char *head = strstr(line, "HEARING STRAIN");
        if (top && top < line + len)
            *border = cols;
        else if (head && head < line + len)
            *title = cols;
        else if (strstr(line, "║") && strstr(line, "║") < line + len && cols > *widest)
            *widest = cols;
        if (!end) break;
        line = end + 1;
    }
}

/* The box edges line up, and no row in any state runs past the box */
static void test_layout_fits_the_box(void)
{
    struct { int has_reading; double dose; double time_left; float db; double age; } cases[] = {
        { 0,   0.0, INFINITY,              0.0f,  0.0 },   /* waiting      */
        { 1,  12.3, 9.0 * 3600.0,         84.0f,  0.0 },   /* OK           */
        { 1,  12.3, 3.0 * 3600.0 + 3599.0, 89.0f, 0.0 },   /* loud, < 4 h  */
        { 1,   1.0, 59.0 * 60.0 + 59.0,  105.0f,  0.0 },   /* loud, < 1 h  */
        { 1,  65.0, 3.0 * 3600.0,         88.0f,  0.0 },   /* warning      */
        { 1,  85.0, 1800.0,               99.0f,  0.0 },   /* danger       */
        { 1, 143.0, 0.0,                 101.0f,  0.0 },   /* limit        */
        { 1,   5.0, INFINITY,             62.0f,  0.0 },   /* quiet        */
        { 1,  85.0, 1800.0,               99.0f, 3725.0 }, /* stale        */
    };
    char text[8192];
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        DashboardView view = sample_view();
        view.has_reading = cases[i].has_reading;
        view.dose        = cases[i].dose;
        view.time_left   = cases[i].time_left;
        view.db          = cases[i].db;
        view.elapsed     = 9.0 * 3600.0 + 59.0 * 60.0 + 59.0;
        view.reading_age = cases[i].age;
        render(&view, text, sizeof(text));

        size_t border, title, widest;
        measure(text, &border, &title, &widest);
        CHECK(border > 0);
        CHECK(title == border);
        CHECK(widest > 0 && widest <= border);
        if (widest > border)
            fprintf(stderr, "  case %zu: a row is %zu columns, the box %zu\n", i, widest, border);
    }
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

/* A countdown never shows 0s while time is left */
static void test_format_countdown(void)
{
    char buf[64];
    format_countdown(0.0, buf, sizeof(buf));     CHECK(strcmp(buf, "0s") == 0);
    format_countdown(0.3, buf, sizeof(buf));     CHECK(strcmp(buf, "1s") == 0);
    format_countdown(1.0, buf, sizeof(buf));     CHECK(strcmp(buf, "1s") == 0);
    format_countdown(59.2, buf, sizeof(buf));    CHECK(strcmp(buf, "1m 0s") == 0);
    format_countdown(1e-10, buf, sizeof(buf));   CHECK(strcmp(buf, "1s") == 0);
    format_countdown(3599.2, buf, sizeof(buf));  CHECK(strcmp(buf, "1h 0m 0s") == 0);
    format_countdown(INFINITY, buf, sizeof(buf)); CHECK(strcmp(buf, "∞") == 0);
}

/*
 * The textbook allowances, added up one second at a time as the program
 * does, end a hair under 100%.  The dashboard must still agree with
 * itself: limit reached everywhere, never "100.0%" beside DANGER.
 */
static void test_textbook_day_reaches_the_limit(void)
{
    struct { double db; int seconds; } days[] = {
        { 94.0, 3600 }, { 91.0, 2 * 3600 }, { 88.0, 4 * 3600 }, { 85.0, 8 * 3600 },
    };
    char text[8192];
    for (size_t i = 0; i < sizeof(days) / sizeof(days[0]); i++) {
        double dose = 0.0;
        for (int t = 0; t < days[i].seconds; t++)
            dose = dose_add(dose, days[i].db, 1.0);

        DashboardView view = sample_view();
        view.db = (float)days[i].db;
        view.dose = dose;
        view.time_left = dose_seconds_left(dose, days[i].db);
        render(&view, text, sizeof(text));

        CHECK(dose_limit_reached(dose));
        CHECK(strstr(text, "LIMIT REACHED — TAKE A BREAK") != NULL);
        CHECK(strstr(text, "limit reached") != NULL);
        CHECK(strstr(text, "100.0%") != NULL);
        CHECK(strstr(text, "DANGER") == NULL);
        CHECK(strstr(text, "█████████████████████████") != NULL);   /* full bar */
        CHECK(strstr(text, "░") == NULL);
    }

    /* Just under the tolerance is not the limit, and never reads as 100% */
    char buf[32];
    format_dose(100.0 - 1e-7, buf, sizeof(buf));
    CHECK(strcmp(buf, "99.9%") == 0);
}

/* Which colour a row is drawn in: 'R'ed, 'Y'ellow, 'G'reen, 'O'ff */
static char row_colour(const DashboardView *view, const char *label)
{
    static char text[8192];
    render_raw(view, text, sizeof(text), 1);
    const char *line = strstr(text, label);
    if (!line)
        return '?';
    const char *end = strchr(line, '\n');
    size_t len = end ? (size_t)(end - line) : strlen(line);
    char buf[512];
    if (len >= sizeof(buf))
        len = sizeof(buf) - 1;
    memcpy(buf, line, len);
    buf[len] = '\0';
    if (strstr(buf, "\033[31m") || strstr(buf, "\033[41m")) return 'R';
    if (strstr(buf, "\033[33m")) return 'Y';
    if (strstr(buf, "\033[32m")) return 'G';
    return 'O';
}

static char status_colour(const DashboardView *view)
{
    return row_colour(view, "Status:");
}

static char led_colour(GpioPattern p)
{
    if (p.red)    return 'R';
    if (p.yellow) return 'Y';
    if (p.green)  return 'G';
    return 'O';
}

/*
 * The status line and the LEDs agree over a grid of doses and times left,
 * including every tier boundary, so a Pi without a screen warns exactly
 * as the screen does.  The buzzer sounds only with LIMIT REACHED.
 */
static void test_status_matches_leds(void)
{
    const double doses[] = {
        0.0, 30.0, 59.99, 60.0, 70.0, 79.99, 80.0, 90.0,
        99.9999999, 100.0 - 5e-10, 100.0, 150.0,
    };
    const double lefts[] = {
        INFINITY, 8.0 * 3600.0, 4.0 * 3600.0 + 0.5, 4.0 * 3600.0, 4.0 * 3600.0 - 0.5,
        3600.4, 3600.0, 3599.6, 3599.0, 1800.0, 1.0, 0.5, 1e-10, 0.0,
    };
    char text[8192];
    int mismatches = 0;

    for (int has = 0; has <= 1; has++)
        for (size_t d = 0; d < sizeof(doses) / sizeof(doses[0]); d++)
            for (size_t t = 0; t < sizeof(lefts) / sizeof(lefts[0]); t++) {
                DashboardView view = sample_view();
                view.has_reading = has;
                view.dose = doses[d];
                view.time_left = lefts[t];

                GpioPattern p = gpio_pattern(has, doses[d], lefts[t]);
                char screen = status_colour(&view);
                render(&view, text, sizeof(text));
                int limit_shown = strstr(text, "LIMIT REACHED") != NULL;

                if (screen != led_colour(p) || limit_shown != p.buzzer) {
                    if (mismatches++ < 5)
                        fprintf(stderr, "  has=%d dose=%.10g left=%g: screen %c, LEDs %c, buzzer %d\n",
                                has, doses[d], lefts[t], screen, led_colour(p), p.buzzer);
                }
            }
    CHECK(mismatches == 0);
}

/*
 * The Daily dose and Time Left rows use the status line's boundaries for
 * their own input: red from 80% or under an hour as shown, yellow from
 * 60% or under four hours as shown.
 */
static void test_rows_match_tiers(void)
{
    const double doses[] = {
        0.0, 30.0, 59.99, 60.0, 70.0, 79.99, 80.0, 90.0,
        99.9999999, 100.0 - 5e-10, 100.0, 150.0,
    };
    const char dose_expected[] = "GGGYYYRRRRRR";
    const double lefts[] = {
        INFINITY, 8.0 * 3600.0, 4.0 * 3600.0 + 0.5, 4.0 * 3600.0, 4.0 * 3600.0 - 0.5,
        3600.4, 3600.0, 3599.6, 3599.0, 1800.0, 1.0, 0.5, 1e-10, 0.0,
    };
    const char left_expected[] = "GGGGGYYYRRRRRR";
    int mismatches = 0;

    for (size_t d = 0; d < sizeof(doses) / sizeof(doses[0]); d++)
        for (size_t t = 0; t < sizeof(lefts) / sizeof(lefts[0]); t++) {
            DashboardView view = sample_view();
            view.has_reading = 1;
            view.dose = doses[d];
            view.time_left = lefts[t];
            char dose_row = row_colour(&view, "Daily dose:");
            char left_row = row_colour(&view, "Time Left:");
            if (dose_row != dose_expected[d] || left_row != left_expected[t]) {
                if (mismatches++ < 5)
                    fprintf(stderr, "  dose=%.10g left=%g: dose row %c (want %c), time row %c (want %c)\n",
                            doses[d], lefts[t], dose_row, dose_expected[d],
                            left_row, left_expected[t]);
            }
        }
    CHECK(mismatches == 0);
}

/*
 * The colour code just before `needle` in `line`: 'R'ed, 'Y'ellow,
 * 'G'reen, 'D'im, or '?' for anything else.  Checking each coloured part
 * of a row on its own means one part cannot hide another's colour.
 */
static char colour_before(const char *line, const char *needle)
{
    const char *at = strstr(line, needle);
    if (!at || at - line < 4)
        return '?';
    if (strncmp(at - 5, "\033[31m", 5) == 0) return 'R';
    if (strncmp(at - 5, "\033[33m", 5) == 0) return 'Y';
    if (strncmp(at - 5, "\033[32m", 5) == 0) return 'G';
    if (strncmp(at - 4, "\033[2m", 4) == 0)  return 'D';
    return '?';
}

/* The dB row of a view, with its colour codes */
static void db_row(const DashboardView *view, char *line, size_t size)
{
    static char text[8192];
    render_raw(view, text, sizeof(text), 1);
    const char *row = strstr(text, "dB Level:");
    size_t len = row ? strcspn(row, "\n") : 0;
    if (len >= size)
        len = size - 1;
    memcpy(line, row ? row : "", len);
    line[len] = '\0';
}

/*
 * The dB row picks its label from the level as printed, so one number
 * never gets two labels; VERY LOUD starts at a printed 94.0 dB.  The
 * number and the label are each checked for their own colour.
 */
static void test_db_row(void)
{
    const struct {
        float db; const char *shown; const char *emoji; const char *label;
        char number, label_colour;
    } cases[] = {
        { 69.96f, " 69.9 dB", "🔵", "QUIET",     'G', 'D' },
        { 70.0f,  " 70.0 dB", "🟢", "MODERATE",  'G', 'G' },
        { 79.96f, " 79.9 dB", "🟢", "MODERATE",  'G', 'G' },
        { 80.0f,  " 80.0 dB", "🟡", "LOUD",      'Y', 'Y' },
        { 93.96f, " 93.9 dB", "🟡", "LOUD",      'Y', 'Y' },
        { 94.0f,  " 94.0 dB", "🔴", "VERY LOUD", 'R', 'R' },
        { 94.04f, " 94.0 dB", "🔴", "VERY LOUD", 'R', 'R' },
        { 101.0f, "101.0 dB", "🔴", "VERY LOUD", 'R', 'R' },
    };
    char line[512];
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        DashboardView view = sample_view();
        view.db = cases[i].db;
        db_row(&view, line, sizeof(line));

        char number = colour_before(line, cases[i].shown);
        char label  = colour_before(line, cases[i].emoji);
        int ok = strstr(line, cases[i].label) != NULL
              && (strcmp(cases[i].label, "LOUD") != 0 || strstr(line, "VERY") == NULL)
              && number == cases[i].number
              && label == cases[i].label_colour;
        if (!ok)
            fprintf(stderr, "  %.2f dB: got \"%s\", number %c, label %c\n",
                    cases[i].db, line, number, label);
        CHECK(ok);
    }

    /*
     * From a fresh start at a steady level, the dB row is red when the
     * status is, swept in 0.0005 dB steps.  The only exception is the
     * documented sliver from a raw 93.9999 to 94.0012 dB, where the dB row
     * is red a moment early.
     */
    int mismatches = 0;
    for (int step = 0; step <= 600; step++) {
        float db = 93.85f + step * 0.0005f;
        if (db >= 93.9999f && db <= 94.0012f)
            continue;
        DashboardView view = sample_view();
        view.db = db;
        view.dose = 0.0;
        view.time_left = dose_seconds_left(0.0, db);
        db_row(&view, line, sizeof(line));
        int db_red = strstr(line, "VERY LOUD") != NULL;
        if (db_red != (status_colour(&view) == 'R')) {
            if (mismatches++ < 3)
                fprintf(stderr, "  %.4f dB: dB row red %d, status %c\n",
                        db, db_red, status_colour(&view));
        }
    }
    CHECK(mismatches == 0);
}

/* main()'s step from a shared snapshot to the view the dashboard draws */
static void test_view_from_snapshot(void)
{
    DashboardView view = sample_view();
    SharedSnapshot snap;
    memset(&snap, 0, sizeof(snap));
    snap.db = 0.0f;
    snap.dose = 0.0;
    snap.time_left = INFINITY;

    /* Before the first processed reading: nothing measured is shown */
    dashboard_view_update(&view, &snap, 105.0, 100.0);
    CHECK(view.has_reading == 0);
    CHECK(view.reading_age == 0.0);
    CHECK(view.elapsed == 5.0);
    CHECK(view.simulated == 1);                 /* left alone */
    char text[8192];
    render(&view, text, sizeof(text));
    CHECK(strstr(text, "WAITING FOR THE FIRST READING") != NULL);
    CHECK(strstr(text, "0.0 dB") == NULL);

    /* After one: the processed level, dose and age */
    snap.processed = 3;
    snap.db = 92.5f;
    snap.dose = 4.0;
    snap.time_left = 3000.0;
    snap.sample_time = 103.5;
    dashboard_view_update(&view, &snap, 105.0, 100.0);
    CHECK(view.has_reading == 1);
    CHECK(view.db == 92.5f);
    CHECK(view.dose == 4.0);
    CHECK(view.time_left == 3000.0);
    CHECK(view.reading_age == 1.5);
}

/* Render the exit summary without ANSI escape sequences */
static void render_summary(int measured, double dose, char *text, size_t size)
{
    FILE *out = tmpfile();
    CHECK(out != NULL);
    text[0] = '\0';
    if (!out)
        return;
    display_summary(out, measured, dose, 125.0);
    rewind(out);
    size_t n = 0;
    int c;
    while ((c = fgetc(out)) != EOF && n + 1 < size) {
        if (c == '\033') {
            while ((c = fgetc(out)) != EOF && !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')))
                ;
            continue;
        }
        text[n++] = (char)c;
    }
    text[n] = '\0';
    fclose(out);
}

/* The summary never reports a dose that was never measured */
static void test_summary(void)
{
    char text[2048];
    render_summary(1, 42.5, text, sizeof(text));
    CHECK(strstr(text, "Final noise dose: 42.5% of the daily limit") != NULL);
    CHECK(strstr(text, "Total monitoring time: 2m 5s") != NULL);

    render_summary(0, 0.0, text, sizeof(text));
    CHECK(strstr(text, "No readings were taken") != NULL);
    CHECK(strstr(text, "0.00%") == NULL);
    CHECK(strstr(text, "Total monitoring time: 2m 5s") != NULL);
}

int main(void)
{
    test_format_duration();
    test_format_dose();
    test_dashboard_shows_reading();
    test_dashboard_ok();
    test_dashboard_before_first_reading();
    test_dashboard_quiet_level();
    test_dashboard_alert_levels();
    test_microphone_mode();
    test_stale_reading();
    test_loud_level_with_low_dose();
    test_counted_level_reads_loud();
    test_layout_fits_the_box();
    test_notice_stays_visible();
    test_format_countdown();
    test_textbook_day_reaches_the_limit();
    test_status_matches_leds();
    test_rows_match_tiers();
    test_db_row();
    test_view_from_snapshot();
    test_summary();
    return check_report("test_display");
}
