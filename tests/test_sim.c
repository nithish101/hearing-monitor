/*
 * test_sim.c - Tests for the simulated sound levels
 */

#include "../sim.h"
#include "check.h"

/* The first reading is in range, not dragged down toward 0 dB */
static void test_first_reading_in_range(void)
{
    for (uint32_t seed = 1; seed <= 200; seed++) {
        SimState sim;
        sim_init(&sim, seed);
        float first = sim_next(&sim);
        CHECK(first >= SIM_DB_MIN && first <= SIM_DB_MAX);
    }
}

/* Every reading stays in range over a long run */
static void test_long_run_in_range(void)
{
    SimState sim;
    sim_init(&sim, 42);
    int out_of_range = 0;
    for (int i = 0; i < 100000; i++) {
        float level = sim_next(&sim);
        if (level < SIM_DB_MIN || level > SIM_DB_MAX)
            out_of_range++;
    }
    CHECK(out_of_range == 0);
}

/* Smoothing limits each step to alpha × the largest raw move */
static void test_steps_are_smooth(void)
{
    SimState sim;
    sim_init(&sim, 7);
    float prev = sim_next(&sim);
    float largest = 0.0f;
    for (int i = 0; i < 10000; i++) {
        float level = sim_next(&sim);
        float step = fabsf(level - prev);
        if (step > largest) largest = step;
        prev = level;
    }
    CHECK(largest <= SIM_EMA_ALPHA * (float)SIM_FLUCTUATION + 1e-4f);
}

/* The same seed replays the same levels; a different seed does not */
static void test_seed_is_repeatable(void)
{
    SimState a, b, c;
    sim_init(&a, 1234);
    sim_init(&b, 1234);
    sim_init(&c, 4321);
    int same = 1, differs = 0;
    for (int i = 0; i < 50; i++) {
        float la = sim_next(&a);
        float lb = sim_next(&b);
        float lc = sim_next(&c);
        if (la != lb) same = 0;
        if (la != lc) differs = 1;
    }
    CHECK(same);
    CHECK(differs);
}

/* A zero seed still produces moving levels (xorshift would stick at 0) */
static void test_zero_seed(void)
{
    SimState sim;
    sim_init(&sim, 0);
    float first = sim_next(&sim);
    int moved = 0;
    for (int i = 0; i < 20; i++) {
        if (sim_next(&sim) != first) moved = 1;
    }
    CHECK(moved);
}

/* Seeds are whole numbers in range; anything else is refused */
static void test_parse_seed(void)
{
    uint32_t seed = 0;
    CHECK(sim_parse_seed("7", &seed) == 0 && seed == 7);
    CHECK(sim_parse_seed("2025", &seed) == 0 && seed == 2025);
    CHECK(sim_parse_seed("4294967295", &seed) == 0 && seed == 4294967295u);

    const char *bad[] = { "", "abc", "7x", " 7", "-1", "0", "4294967296",
                          "99999999999999999999999", "1.5" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        seed = 123;
        CHECK(sim_parse_seed(bad[i], &seed) == -1);
        CHECK(seed == 123);             /* left alone on failure */
    }
    CHECK(sim_parse_seed(NULL, &seed) == -1);
}

int main(void)
{
    test_parse_seed();
    test_first_reading_in_range();
    test_long_run_in_range();
    test_steps_are_smooth();
    test_seed_is_repeatable();
    test_zero_seed();
    return check_report("test_sim");
}
