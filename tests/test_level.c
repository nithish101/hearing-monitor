/*
 * test_level.c - Tests for converting captured samples to dB SPL
 */

#include "../audio.h"
#include "check.h"

static void test_full_scale_is_94_db(void)
{
    /* A full-scale square wave has mean square = full scale² */
    CHECK_NEAR(audio_level_db(AUDIO_FULL_SCALE * AUDIO_FULL_SCALE), 94.0, 1e-4);
}

static void test_halving_amplitude_drops_6_db(void)
{
    double half = AUDIO_FULL_SCALE / 2.0;
    CHECK_NEAR(audio_level_db(half * half), 94.0 - 20.0 * log10(2.0), 1e-4);
}

static void test_tenth_amplitude_drops_20_db(void)
{
    double tenth = AUDIO_FULL_SCALE / 10.0;
    CHECK_NEAR(audio_level_db(tenth * tenth), 74.0, 1e-4);
}

static void test_silence_and_bad_input_hit_the_floor(void)
{
    CHECK_NEAR(audio_level_db(0.0), AUDIO_DB_FLOOR, 0.0);
    CHECK_NEAR(audio_level_db(-1.0), AUDIO_DB_FLOOR, 0.0);
    CHECK_NEAR(audio_level_db(NAN), AUDIO_DB_FLOOR, 0.0);
    CHECK_NEAR(audio_level_db(1.0), AUDIO_DB_FLOOR, 0.0);   /* 1 LSB ≈ 3.7 dB, below the floor */
}

int main(void)
{
    test_full_scale_is_94_db();
    test_halving_amplitude_drops_6_db();
    test_tenth_amplitude_drops_20_db();
    test_silence_and_bad_input_hit_the_floor();
    return check_report("test_level");
}
