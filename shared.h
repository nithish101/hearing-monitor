/*
 * shared.h - Shared data structures and constants for the Hearing Strain Monitor
 *
 * This header defines the shared buffer used in the producer-consumer pattern
 * between the audio sampling thread and the processing thread. Access to shared
 * state is protected by a pthread mutex to prevent race conditions.
 */

#ifndef SHARED_H
#define SHARED_H

#include <pthread.h>
#include <time.h>

/* ── Timing Constants ───────────────────────────────────────────────── */

/*
 * SAMPLE_INTERVAL_US is the time (in microseconds) one reading covers:
 * the length of audio captured for each reading on the Pi, and the wait
 * between simulated readings.  1 000 000 µs = one reading per second.
 */
#define SAMPLE_INTERVAL_US  1000000
#define SAMPLE_INTERVAL_S   (SAMPLE_INTERVAL_US / 1000000.0)

/*
 * The dashboard redraws as soon as each reading has been processed, so
 * every frame shows a new reading.  DISPLAY_MAX_WAIT_US (in microseconds)
 * is the longest it waits for one before redrawing anyway, so the clock
 * and the stale-reading note keep moving when the microphone stalls.
 * It is longer than SAMPLE_INTERVAL_US so a reading that is a little
 * late does not cause an extra frame.
 */
#define DISPLAY_MAX_WAIT_US  1500000

/* ── GPIO Pin Assignments (BCM numbering) ───────────────────────────── */

#ifdef RASPBERRY_PI
#define GPIO_LED_GREEN   17     /* green LED  → GPIO 17 (pin 11) */
#define GPIO_LED_YELLOW  27     /* yellow LED → GPIO 27 (pin 13) */
#define GPIO_LED_RED     22     /* red LED    → GPIO 22 (pin 15) */
#define GPIO_BUZZER      23     /* piezo      → GPIO 23 (pin 16) */
#endif

/* ── ALSA Capture Settings ──────────────────────────────────────────── */

#ifdef RASPBERRY_PI
#define ALSA_DEVICE      "plughw:0,0"   /* I2S MEMS mic (card 0)  */
#define ALSA_RATE        44100           /* sample rate in Hz      */
#define ALSA_CHANNELS    1               /* mono capture           */
#define ALSA_FRAMES      1024            /* frames per read cycle  */
#endif

/* ── Shared Data ────────────────────────────────────────────────────── */

/*
 * SharedData is the central communication structure between threads.
 *
 * Fields written by the audio thread (producer):
 *   db             – latest decibel reading
 *   readings       – number of readings written so far (read only by
 *                    the tests; the dashboard goes by processed)
 *   sample_time    – when the latest reading was taken (monotonic_seconds())
 *   updated        – flag: 1 when a reading has been written that the
 *                    processing thread has not yet consumed
 *
 * Fields written by the processing thread (consumer):
 *   processed      – number of readings turned into dose so far; the
 *                    dashboard shows nothing until this is non-zero, so
 *                    it never pairs a new reading with an old dose
 *   processed_db   – the level the dose and time_left were computed from
 *   processed_time – when that reading was taken
 *   dose           – noise dose so far, as a percentage of the daily
 *                    limit; not capped at 100
 *   time_left      – seconds until the dose reaches 100% if the current
 *                    level persists; INFINITY when the level adds no dose
 *
 * Control:
 *   running        – flag: 0 signals all threads to exit their loops
 *   failed         – flag: 1 when a worker stopped because of an error
 *                    (for example the microphone could not be opened), so
 *                    main exits with a failure status
 *   lock           – mutex protecting every field above
 *   changed        – condition variable, broadcast whenever a reading is
 *                    written or running is cleared, so threads wait for
 *                    work instead of polling
 *   result         – condition variable, broadcast whenever processed
 *                    grows or running is cleared; the display loop waits
 *                    on it, so it wakes once per reading, not also for
 *                    every raw sample
 */
typedef struct {
    float            db;
    unsigned long    readings;
    double           sample_time;
    int              updated;

    unsigned long    processed;
    float            processed_db;
    double           processed_time;
    double           dose;
    double           time_left;

    int              running;
    int              failed;
    pthread_mutex_t  lock;
    pthread_cond_t   changed;
    pthread_cond_t   result;
} SharedData;

/*
 * SharedSnapshot - a consistent copy of what the consumer has computed,
 * taken under the lock in one go so the display never mixes values from
 * different readings.
 */
typedef struct {
    unsigned long  processed;
    float          db;
    double         sample_time;
    double         dose;
    double         time_left;
} SharedSnapshot;

/* ── Lifecycle ──────────────────────────────────────────────────────── */

/*
 * shared_init - zero the structure, set running, and create the mutex and
 *               condition variables
 *
 * The condition variables are set to time its waits on the monotonic clock
 * where the platform allows it, so stepping the wall clock (NTP, `date`,
 * a Pi with no real-time clock catching up at boot) cannot stretch or cut
 * short a wait.  main() and the tests both use this, so they cannot drift
 * apart.
 *
 * @return  0 on success, -1 if a pthread object could not be created
 */
int shared_init(SharedData *shared);

/*
 * shared_destroy - release the mutex and condition variables
 *
 * Call only after every thread using `shared` has been joined.
 */
void shared_destroy(SharedData *shared);

/* ── Producer and Shutdown ──────────────────────────────────────────── */

/*
 * shared_publish - write a new reading and wake the consumer
 *
 * Sets db, sample_time and updated, counts the reading and broadcasts on
 * shared->changed, all under the lock.  Every producer (microphone,
 * simulation, tests) goes through this one function.
 *
 * @param when  Time of the reading from monotonic_seconds()
 * @return      1 if written, 0 if shutdown had started (nothing written)
 */
int shared_publish(SharedData *shared, float db, double when);

/*
 * shared_stop - tell every thread to leave its loop and wake them all
 *
 * @param failed  1 if stopping because of an error, so main exits with
 *                a failure status; 0 for a normal shutdown
 */
void shared_stop(SharedData *shared, int failed);

/*
 * shared_snapshot - copy the consumer's latest results under the lock
 */
void shared_snapshot(SharedData *shared, SharedSnapshot *snapshot);

/*
 * shared_publish_result - record the consumer's results for one reading
 *
 * Sets dose, time_left, processed_db and processed_time, counts the
 * reading in processed and wakes the display loop.  The caller must hold
 * shared->lock (the consumer does all its work under it).
 */
void shared_publish_result(SharedData *shared, float db, double sample_time,
                           double dose, double time_left);

/* ── Time ───────────────────────────────────────────────────────────── */

/*
 * monotonic_seconds - seconds on a clock that never jumps backwards
 *
 * Used to measure the real spacing between samples and to time waits,
 * which wall-clock time cannot do reliably (NTP or the user can change
 * it at any moment).
 */
double monotonic_seconds(void);

/*
 * sleep_us - sleep for the given number of microseconds
 *
 * Uses POSIX nanosleep() rather than usleep(), which was removed from
 * POSIX in 2008 and is hidden by glibc under -std=c11.  Only the tests
 * use it, to pace a producer; the program's threads wait with
 * wait_while_running() or wait_for_result() so a shutdown wakes them.
 */
void sleep_us(long us);

/*
 * wait_while_running - sleep for up to `us` microseconds, waking early
 *                      if another thread clears shared->running
 *
 * Worker threads use this between samples instead of sleep_us(), so a
 * shutdown request reaches them at once rather than after their sleep.
 * The time is measured on the monotonic clock.  The caller must not hold
 * shared->lock.
 *
 * @return  The value of shared->running when the wait ends
 */
int wait_while_running(SharedData *shared, long us);

/*
 * wait_for_result - wait until processed differs from `seen`, for up to
 *                   `us` microseconds, waking early on shutdown
 *
 * The display loop uses this to redraw once per processed reading.  The
 * time is measured on the monotonic clock.  The caller must not hold
 * shared->lock.
 *
 * @return  The value of shared->running when the wait ends
 */
int wait_for_result(SharedData *shared, unsigned long seen, long us);

#endif /* SHARED_H */
