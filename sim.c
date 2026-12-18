/*
 * sim.c - Simulated sound levels for running without a microphone
 *
 * See sim.h for the model.  The random numbers come from a xorshift32
 * generator kept in SimState instead of rand(), so the audio thread does
 * not share hidden global state and tests can replay a fixed seed.
 */

#include <errno.h>
#include <stdlib.h>

#include "sim.h"

#define SIM_DEFAULT_SEED  0x9E3779B9u

/* xorshift32: small, fast and good enough to wiggle a simulated level */
static uint32_t next_random(SimState *state)
{
    uint32_t x = state->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state->rng = x;
    return x;
}

/* Random integer in [0, n) for small n */
static int random_below(SimState *state, int n)
{
    return (int)(next_random(state) % (uint32_t)n);
}

static float clamp_level(float level)
{
    if (level < SIM_DB_MIN) return SIM_DB_MIN;
    if (level > SIM_DB_MAX) return SIM_DB_MAX;
    return level;
}

void sim_init(SimState *state, uint32_t seed)
{
    if (seed == 0)
        seed = SIM_DEFAULT_SEED;

    state->rng    = seed;
    state->seeded = 0;
    state->level  = 0.0f;
}

float sim_next(SimState *state)
{
    if (!state->seeded) {
        /*
         * Start the average at the first reading itself.  Averaging it
         * with an initial 0 would make the first few readings far below
         * SIM_DB_MIN while the average climbed up from silence.
         */
        int span = (int)(SIM_DB_MAX - SIM_DB_MIN) + 1;
        state->level  = SIM_DB_MIN + (float)random_below(state, span);
        state->seeded = 1;
        return state->level;
    }

    int delta = random_below(state, 2 * SIM_FLUCTUATION + 1) - SIM_FLUCTUATION;
    float raw = clamp_level(state->level + (float)delta);

    state->level = SIM_EMA_ALPHA * raw + (1.0f - SIM_EMA_ALPHA) * state->level;
    return state->level;
}

int sim_parse_seed(const char *text, uint32_t *seed)
{
    if (!text || *text < '0' || *text > '9')
        return -1;                      /* also rejects "-1", " 7", "" */

    errno = 0;
    char *end = NULL;
    unsigned long long value = strtoull(text, &end, 10);
    if (errno != 0 || *end != '\0' || value == 0 || value > 0xFFFFFFFFull)
        return -1;

    *seed = (uint32_t)value;
    return 0;
}
