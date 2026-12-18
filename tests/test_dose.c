/*
 * test_dose.c - Tests for the NIOSH noise dose model
 */

#include "../dose.h"
#include "check.h"

#define HOUR 3600.0

/* The published NIOSH table: 85 dB for 8 h, halving every 3 dB */
static void test_allowed_time_matches_niosh_table(void)
{
    CHECK_NEAR(dose_allowed_seconds(85.0),  8.0 * HOUR, 1e-6);
    CHECK_NEAR(dose_allowed_seconds(88.0),  4.0 * HOUR, 1e-6);
    CHECK_NEAR(dose_allowed_seconds(91.0),  2.0 * HOUR, 1e-6);
    CHECK_NEAR(dose_allowed_seconds(94.0),  1.0 * HOUR, 1e-6);
    CHECK_NEAR(dose_allowed_seconds(100.0), 15.0 * 60.0, 1e-6);
    CHECK_NEAR(dose_allowed_seconds(82.0), 16.0 * HOUR, 1e-6);
    /* 80 dB is the lowest level counted: 8 h × 2^(5/3) ≈ 25.4 h */
    CHECK_NEAR(dose_allowed_seconds(80.0), 8.0 * HOUR * pow(2.0, 5.0 / 3.0), 1e-6);
}

static void test_quiet_levels_add_nothing(void)
{
    CHECK(isinf(dose_allowed_seconds(79.9)));
    CHECK(isinf(dose_allowed_seconds(0.0)));
    CHECK(isinf(dose_allowed_seconds(NAN)));
    CHECK_NEAR(dose_add(12.5, 79.9, HOUR), 12.5, 0.0);
    CHECK_NEAR(dose_add(12.5, NAN, HOUR), 12.5, 0.0);
    CHECK(isinf(dose_seconds_left(12.5, 70.0)));
}

/* A full day at the criterion level is exactly 100% */
static void test_full_day_at_85_is_100_percent(void)
{
    double dose = 0.0;
    for (int s = 0; s < 8 * 3600; s++)
        dose = dose_add(dose, 85.0, 1.0);
    CHECK_NEAR(dose, 100.0, 1e-6);
}

/* Equal energy: 4 h at 88 dB uses the same allowance as 8 h at 85 dB */
static void test_exchange_rate(void)
{
    CHECK_NEAR(dose_add(0.0, 88.0, 4.0 * HOUR), 100.0, 1e-9);
    CHECK_NEAR(dose_add(0.0, 91.0, 1.0 * HOUR), 50.0, 1e-9);
    CHECK_NEAR(dose_add(0.0, 85.0, 2.0 * HOUR), 25.0, 1e-9);
}

/* Mixed exposure adds up: 4 h at 85 dB + 2 h at 88 dB = 50% + 50% */
static void test_mixed_exposure(void)
{
    double dose = dose_add(0.0, 85.0, 4.0 * HOUR);
    dose = dose_add(dose, 88.0, 2.0 * HOUR);
    CHECK_NEAR(dose, 100.0, 1e-9);
}

/* The dose keeps counting past 100% */
static void test_dose_goes_past_100(void)
{
    CHECK_NEAR(dose_add(100.0, 85.0, 8.0 * HOUR), 200.0, 1e-9);
}

static void test_non_positive_intervals_add_nothing(void)
{
    CHECK_NEAR(dose_add(40.0, 100.0, 0.0), 40.0, 0.0);
    CHECK_NEAR(dose_add(40.0, 100.0, -5.0), 40.0, 0.0);
    CHECK_NEAR(dose_add(40.0, 100.0, NAN), 40.0, 0.0);
}

static void test_seconds_left(void)
{
    /* Half the allowance left at 85 dB is half of 8 h */
    CHECK_NEAR(dose_seconds_left(50.0, 85.0), 4.0 * HOUR, 1e-6);
    /* The same 50% left at 100 dB lasts 7.5 minutes */
    CHECK_NEAR(dose_seconds_left(50.0, 100.0), 7.5 * 60.0, 1e-6);
    CHECK_NEAR(dose_seconds_left(100.0, 100.0), 0.0, 0.0);
    CHECK_NEAR(dose_seconds_left(130.0, 70.0), 0.0, 0.0);
    CHECK_NEAR(dose_seconds_left(100.0, 70.0), 0.0, 0.0);   /* exactly at the limit, quiet room */
}

/* Spending the predicted time at that level lands exactly on 100% */
static void test_seconds_left_agrees_with_dose_add(void)
{
    double levels[] = { 80.0, 85.0, 90.5, 97.0, 104.0 };
    for (int i = 0; i < 5; i++) {
        double left = dose_seconds_left(37.0, levels[i]);
        CHECK_NEAR(dose_add(37.0, levels[i], left), 100.0, 1e-9);
    }
}

static void test_interval_seconds(void)
{
    CHECK_NEAR(dose_interval_seconds(-1.0, 10.0, 1.0), 1.0, 0.0);    /* first reading   */
    CHECK_NEAR(dose_interval_seconds(10.0, 11.03, 1.0), 1.03, 1e-12); /* measured gap    */
    CHECK_NEAR(dose_interval_seconds(10.0, 70.0, 1.0), 2.0, 0.0);    /* stall is capped */
    CHECK_NEAR(dose_interval_seconds(10.0, 9.0, 1.0), 0.0, 0.0);     /* clock oddity    */
}

static void test_countdown_seconds(void)
{
    CHECK(dose_countdown_seconds(0.0) == 0.0);
    CHECK(dose_countdown_seconds(1e-10) == 1.0);       /* never 0 while time is left */
    CHECK(dose_countdown_seconds(0.3) == 1.0);
    CHECK(dose_countdown_seconds(59.2) == 60.0);
    CHECK(dose_countdown_seconds(3600.0) == 3600.0);
    CHECK(dose_countdown_seconds(3600.0 + 1e-10) == 3600.0);
    CHECK(isinf(dose_countdown_seconds(INFINITY)));
}

/* Each tier and each boundary, with the more serious tier winning */
static void test_alert_tiers(void)
{
    CHECK(dose_alert(0, 150.0, 0.0)            == DOSE_ALERT_WAITING);
    CHECK(dose_alert(1, 10.0, INFINITY)        == DOSE_ALERT_OK);
    CHECK(dose_alert(1, 10.0, 4.0 * 3600.0)    == DOSE_ALERT_OK);
    CHECK(dose_alert(1, 10.0, 4.0 * 3600.0 - 1.0) == DOSE_ALERT_CAUTION);
    CHECK(dose_alert(1, 59.99, 8.0 * 3600.0)   == DOSE_ALERT_OK);
    CHECK(dose_alert(1, 60.0, 8.0 * 3600.0)    == DOSE_ALERT_WARNING);
    CHECK(dose_alert(1, 60.0, 2.0 * 3600.0)    == DOSE_ALERT_WARNING);  /* dose outranks */
    CHECK(dose_alert(1, 10.0, 3600.0)          == DOSE_ALERT_CAUTION);
    CHECK(dose_alert(1, 10.0, 3599.0)          == DOSE_ALERT_SOON);
    CHECK(dose_alert(1, 70.0, 3599.0)          == DOSE_ALERT_SOON);     /* time outranks */
    CHECK(dose_alert(1, 79.99, 8.0 * 3600.0)   == DOSE_ALERT_WARNING);
    CHECK(dose_alert(1, 80.0, 8.0 * 3600.0)    == DOSE_ALERT_DANGER);
    CHECK(dose_alert(1, 80.0, 60.0)            == DOSE_ALERT_DANGER);
    CHECK(dose_alert(1, 100.0 - 5e-10, 0.0)    == DOSE_ALERT_LIMIT);
    CHECK(dose_alert(1, 150.0, 0.0)            == DOSE_ALERT_LIMIT);

    /*
     * 3599.4 s shows as "1h 0m 0s", so it is not yet "under an hour";
     * the tier follows the time as shown.
     */
    CHECK(dose_alert(1, 10.0, 3599.4)          == DOSE_ALERT_CAUTION);

    /* A NaN time left warns rather than reading as OK */
    CHECK(dose_alert(1, 10.0, NAN)             == DOSE_ALERT_SOON);
}

/* VERY LOUD on the dashboard is any level above the one that allows one hour */
static void test_one_hour_level(void)
{
    CHECK(fabs(dose_allowed_seconds(94.0) - ALERT_TIME_LEFT_SECONDS) < 1e-6);
    CHECK(fabs(dose_allowed_seconds(88.0) - ALERT_CAUTION_SECONDS) < 1e-6);
}

/* The loudest reading of the last 30 s */
static void test_level_hold(void)
{
    LevelHold hold;
    level_hold_init(&hold);

    CHECK_NEAR(level_hold_add(&hold, 0.0, 85.0), 85.0, 0.0);    /* first reading */
    CHECK_NEAR(level_hold_add(&hold, 1.0, 85.0), 85.0, 0.0);    /* steady */
    CHECK_NEAR(level_hold_add(&hold, 2.0, 95.0), 95.0, 0.0);    /* louder: at once */
    CHECK_NEAR(level_hold_add(&hold, 3.0, 60.0), 95.0, 0.0);    /* quieter: held */
    CHECK_NEAR(level_hold_add(&hold, 20.0, 90.0), 95.0, 0.0);
    CHECK_NEAR(level_hold_add(&hold, 31.9, 60.0), 95.0, 0.0);   /* 95 is 29.9 s old */
    CHECK_NEAR(level_hold_add(&hold, 32.0, 60.0), 90.0, 0.0);   /* 30 s: next loudest */
    CHECK_NEAR(level_hold_add(&hold, 50.0, 60.0), 60.0, 0.0);   /* 90 is 30 s old */

    /* A long gap leaves only the new reading */
    CHECK_NEAR(level_hold_add(&hold, 1000.0, 70.0), 70.0, 0.0);

    /* Many readings within the window: stays bounded and correct */
    level_hold_init(&hold);
    double got = 0.0;
    for (int i = 0; i < 1000; i++)
        got = level_hold_add(&hold, i * 0.01, 100.0 - i * 0.01);   /* falling */
    CHECK(hold.count <= LEVEL_HOLD_CAPACITY);
    CHECK(got > 90.0);
}

/* Steps of a small fixed generator, so the test is the same everywhere */
static double noise(unsigned *state)
{
    *state = *state * 1103515245u + 12345u;
    return ((*state >> 16) & 0x7fff) / 32767.0 * 2.0 - 1.0;   /* -1 to 1 */
}

/*
 * Noise that swings by up to 3 dB every second around a tier boundary
 * gives a status (and LED) that settles, instead of one that changes
 * tier every few seconds.  Counted over 30 minutes from a fresh start,
 * against the same readings used without the hold.
 */
static void test_hold_steadies_tier(void)
{
    const double centres[] = { 86.0, 88.0, 92.0, 94.0 };
    for (size_t c = 0; c < sizeof(centres) / sizeof(centres[0]); c++) {
        unsigned state = 2025;
        double dose = 0.0;
        LevelHold hold;
        level_hold_init(&hold);
        DoseAlert last_hold = DOSE_ALERT_WAITING, last_raw = DOSE_ALERT_WAITING;
        int changes_hold = 0, changes_raw = 0;

        for (int second = 0; second < 1800; second++) {
            double db = centres[c] + 3.0 * noise(&state);
            dose = dose_add(dose, db, 1.0);
            double loudest = level_hold_add(&hold, second, db);

            DoseAlert with_hold = dose_alert(1, dose, dose_seconds_left(dose, loudest));
            DoseAlert raw      = dose_alert(1, dose, dose_seconds_left(dose, db));
            if (second > 0 && with_hold != last_hold) changes_hold++;
            if (second > 0 && raw != last_raw)      changes_raw++;
            last_hold = with_hold;
            last_raw = raw;
        }
        if (changes_hold > 3)
            fprintf(stderr, "  around %.0f dB: %d tier changes with the hold, %d without\n",
                    centres[c], changes_hold, changes_raw);
        CHECK(changes_hold <= 3);
    }
}

int main(void)
{
    test_allowed_time_matches_niosh_table();
    test_quiet_levels_add_nothing();
    test_full_day_at_85_is_100_percent();
    test_exchange_rate();
    test_mixed_exposure();
    test_dose_goes_past_100();
    test_non_positive_intervals_add_nothing();
    test_seconds_left();
    test_seconds_left_agrees_with_dose_add();
    test_interval_seconds();
    test_countdown_seconds();
    test_alert_tiers();
    test_one_hour_level();
    test_level_hold();
    test_hold_steadies_tier();
    return check_report("test_dose");
}
