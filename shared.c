/*
 * shared.c - Shared state between the threads: setup, publishing a
 *            reading, shutdown and clock-safe waiting
 *
 * See shared.h for what each function promises.
 */

#include <math.h>
#include <string.h>

#include "shared.h"

/* ── Time ───────────────────────────────────────────────────────────── */

double monotonic_seconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

static struct timespec to_timespec(double seconds)
{
    struct timespec ts;
    ts.tv_sec  = (time_t)seconds;
    ts.tv_nsec = (long)((seconds - (double)ts.tv_sec) * 1e9);
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec  += 1;
        ts.tv_nsec -= 1000000000L;
    }
    return ts;
}

void sleep_us(long us)
{
    struct timespec ts;
    ts.tv_sec  = us / 1000000L;
    ts.tv_nsec = (us % 1000000L) * 1000L;
    nanosleep(&ts, NULL);
}

/* ── Lifecycle ──────────────────────────────────────────────────────── */

int shared_init(SharedData *shared)
{
    memset(shared, 0, sizeof(*shared));
    shared->running   = 1;
    shared->time_left = INFINITY;   /* nothing measured yet, so no limit in sight */

    if (pthread_mutex_init(&shared->lock, NULL) != 0)
        return -1;

    pthread_condattr_t attr;
    if (pthread_condattr_init(&attr) != 0) {
        pthread_mutex_destroy(&shared->lock);
        return -1;
    }
#ifndef __APPLE__
    /*
     * macOS has no pthread_condattr_setclock; there wait_while_running
     * uses a relative wait instead, which is also immune to clock steps.
     */
    if (pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) != 0) {
        pthread_condattr_destroy(&attr);
        pthread_mutex_destroy(&shared->lock);
        return -1;
    }
#endif
    int rc = pthread_cond_init(&shared->changed, &attr);
    if (rc == 0) {
        rc = pthread_cond_init(&shared->result, &attr);
        if (rc != 0)
            pthread_cond_destroy(&shared->changed);
    }
    pthread_condattr_destroy(&attr);
    if (rc != 0) {
        pthread_mutex_destroy(&shared->lock);
        return -1;
    }
    return 0;
}

void shared_destroy(SharedData *shared)
{
    pthread_cond_destroy(&shared->changed);
    pthread_cond_destroy(&shared->result);
    pthread_mutex_destroy(&shared->lock);
}

/* ── Producer and Shutdown ──────────────────────────────────────────── */

int shared_publish(SharedData *shared, float db, double when)
{
    pthread_mutex_lock(&shared->lock);

    if (!shared->running) {
        pthread_mutex_unlock(&shared->lock);
        return 0;
    }

    shared->db          = db;
    shared->sample_time = when;
    shared->readings++;
    shared->updated     = 1;
    pthread_cond_broadcast(&shared->changed);

    pthread_mutex_unlock(&shared->lock);
    return 1;
}

void shared_stop(SharedData *shared, int failed)
{
    pthread_mutex_lock(&shared->lock);
    shared->running = 0;
    if (failed)
        shared->failed = 1;
    pthread_cond_broadcast(&shared->changed);
    pthread_cond_broadcast(&shared->result);
    pthread_mutex_unlock(&shared->lock);
}

void shared_snapshot(SharedData *shared, SharedSnapshot *snapshot)
{
    pthread_mutex_lock(&shared->lock);
    snapshot->processed   = shared->processed;
    snapshot->db          = shared->processed_db;
    snapshot->sample_time = shared->processed_time;
    snapshot->dose        = shared->dose;
    snapshot->time_left   = shared->time_left;
    pthread_mutex_unlock(&shared->lock);
}

void shared_publish_result(SharedData *shared, float db, double sample_time,
                           double dose, double time_left)
{
    shared->dose           = dose;
    shared->time_left      = time_left;
    shared->processed_db   = db;
    shared->processed_time = sample_time;
    shared->processed++;
    pthread_cond_broadcast(&shared->result);
}

/* ── Waiting ────────────────────────────────────────────────────────── */

/*
 * wait_on - wait on `cond` while running is set and, if `seen` is given,
 *           processed still equals *seen, until `us` microseconds pass
 */
static int wait_on(SharedData *shared, pthread_cond_t *cond,
                   const unsigned long *seen, long us)
{
    double end = monotonic_seconds() + (double)us / 1e6;

    pthread_mutex_lock(&shared->lock);
    while (shared->running && (!seen || shared->processed == *seen)) {
        double remaining = end - monotonic_seconds();
        if (remaining <= 0.0)
            break;

        /*
         * Each pass recomputes the remaining time, so spurious wakeups
         * and early timeouts just loop, and the wait always ends at the
         * same monotonic moment.
         */
#ifdef __APPLE__
        struct timespec relative = to_timespec(remaining);
        pthread_cond_timedwait_relative_np(cond, &shared->lock, &relative);
#else
        struct timespec deadline = to_timespec(monotonic_seconds() + remaining);
        pthread_cond_timedwait(cond, &shared->lock, &deadline);
#endif
    }
    int running = shared->running;
    pthread_mutex_unlock(&shared->lock);

    return running;
}

int wait_while_running(SharedData *shared, long us)
{
    return wait_on(shared, &shared->changed, NULL, us);
}

int wait_for_result(SharedData *shared, unsigned long seen, long us)
{
    return wait_on(shared, &shared->result, &seen, us);
}
