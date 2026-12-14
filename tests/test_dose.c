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
    return check_report("test_dose");
}
