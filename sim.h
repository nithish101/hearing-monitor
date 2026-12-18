/*
 * sim.h - Simulated sound levels for running without a microphone
 *
 * The simulation keeps all of its state in a SimState, including its own
 * small random number generator, so it is thread-safe and the same seed
 * always produces the same sequence of levels (which the tests rely on).
 */

#ifndef SIM_H
#define SIM_H

#include <stdint.h>

#define SIM_DB_MIN       55.0f   /* quietest simulated level (dB)          */
#define SIM_DB_MAX      105.0f   /* loudest simulated level (dB)           */
#define SIM_EMA_ALPHA     0.3f   /* weight of the newest raw reading       */
#define SIM_FLUCTUATION   8      /* raw readings move up to ±8 dB per step */

typedef struct {
    uint32_t rng;       /* xorshift32 state, never 0                  */
    int      seeded;    /* 0 until the first reading has been taken   */
    float    level;     /* smoothed level returned by the last call   */
} SimState;

/*
 * sim_init - prepare a simulation
 *
 * @param state  State to initialize
 * @param seed   Any value; 0 is replaced with a fixed non-zero seed
 */
void sim_init(SimState *state, uint32_t seed);

/*
 * sim_next - produce the next simulated level
 *
 * The first reading is a random level in [SIM_DB_MIN, SIM_DB_MAX].  Each
 * later reading takes the previous level, moves it by up to
 * ±SIM_FLUCTUATION dB, clamps it to the range and smooths it with an
 * exponential moving average.  Every value returned is inside the range.
 *
 * @return  Level in dB
 */
float sim_next(SimState *state);

/*
 * sim_parse_seed - read a seed such as the HEARING_MONITOR_SEED value
 *
 * Accepts a whole decimal number from 1 to 4294967295, so a typo ("7x")
 * or an out-of-range value is reported instead of quietly replaying a
 * different run.
 *
 * @param text  The text to read
 * @param seed  Receives the seed on success
 * @return      0 on success, -1 if the text is not a valid seed
 */
int sim_parse_seed(const char *text, uint32_t *seed);

#endif /* SIM_H */
