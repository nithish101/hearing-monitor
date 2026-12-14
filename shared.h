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

/* ── Threshold & Timing Constants ───────────────────────────────────── */

/*
 * SAMPLE_INTERVAL_US is the sleep duration (in microseconds) between
 * audio samples in the producer thread.  1 000 000 µs = 1 Hz sampling.
 */
#define SAMPLE_INTERVAL_US  1000000
#define SAMPLE_INTERVAL_S   (SAMPLE_INTERVAL_US / 1000000.0)

/*
 * DISPLAY_INTERVAL_US is the sleep duration (in microseconds) between
 * dashboard refreshes in the main display loop.
 */
#define DISPLAY_INTERVAL_US  1000000

/* ── Alert Thresholds ───────────────────────────────────────────────── */

/*
 * Alerts compare the noise dose, as a percentage of the daily limit (see
 * dose.h), with these levels.  100% means the limit has been reached.
 */
#define ALERT_WARNING   60.0f   /* dose ≥ 60% → yellow warning   */
#define ALERT_DANGER    80.0f   /* dose ≥ 80% → red danger alert  */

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
 *   readings       – number of readings written so far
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
 *               condition variable
 *
 * The condition variable is set to time its waits on the monotonic clock
 * where the platform allows it, so stepping the wall clock (NTP, `date`,
 * a Pi with no real-time clock catching up at boot) cannot stretch or cut
 * short a wait.  main() and the tests both use this, so they cannot drift
 * apart.
 *
 * @return  0 on success, -1 if a pthread object could not be created
 */
int shared_init(SharedData *shared);

/*
 * shared_destroy - release the mutex and condition variable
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
 * POSIX in 2008 and is hidden by glibc under -std=c11.  A signal may end
 * the sleep early, which lets the display loop react to Ctrl-C promptly.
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

#endif /* SHARED_H */
