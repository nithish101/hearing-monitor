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
 * Fields:
 *   db          – latest decibel reading produced by the audio thread
 *   readings    – number of readings written so far (0 = none yet)
 *   sample_time – when that reading was taken (monotonic_seconds())
 *   dose        – noise dose so far, as a percentage of the daily limit;
 *                 updated by the processing thread and not capped at 100
 *   time_left   – seconds until the dose reaches 100% if the current level
 *                 persists; INFINITY when the level adds no dose
 *   updated   – flag: 1 when audio thread has written a new sample that
 *               the processing thread has not yet consumed
 *   running   – flag: 0 signals all threads to exit their loops
 *   failed    – flag: 1 when a worker stopped because of an error (for
 *               example the microphone could not be opened), so main
 *               exits with a failure status
 *   lock      – mutex protecting every field above
 *   changed   – condition variable, broadcast whenever a new sample is
 *               written or running is cleared, so threads wait for work
 *               instead of polling
 */
typedef struct {
    float            db;
    unsigned long    readings;
    double           sample_time;
    double           dose;
    double           time_left;
    int              updated;
    int              running;
    int              failed;
    pthread_mutex_t  lock;
    pthread_cond_t   changed;
} SharedData;

/* ── Sleeping ───────────────────────────────────────────────────────── */

/*
 * sleep_us - sleep for the given number of microseconds
 *
 * Uses POSIX nanosleep() rather than usleep(), which was removed from
 * POSIX in 2008 and is hidden by glibc under -std=c11.  A signal may end
 * the sleep early, which lets the display loop react to Ctrl-C promptly.
 */
static inline void sleep_us(long us)
{
    struct timespec ts;
    ts.tv_sec  = us / 1000000L;
    ts.tv_nsec = (us % 1000000L) * 1000L;
    nanosleep(&ts, NULL);
}

/*
 * monotonic_seconds - seconds on a clock that never jumps backwards
 *
 * Used to measure the real spacing between samples, which wall-clock
 * time cannot do reliably (NTP or the user can change it).
 */
static inline double monotonic_seconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

/*
 * wait_while_running - sleep for up to `us` microseconds, waking early
 *                      if another thread clears shared->running
 *
 * Worker threads use this between samples instead of sleep_us(), so a
 * shutdown request reaches them at once rather than after their sleep.
 * The caller must not hold shared->lock.
 *
 * @return  The value of shared->running when the wait ends
 */
static inline int wait_while_running(SharedData *shared, long us)
{
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec  += us / 1000000L;
    deadline.tv_nsec += (us % 1000000L) * 1000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec  += 1;
        deadline.tv_nsec -= 1000000000L;
    }

    pthread_mutex_lock(&shared->lock);
    int rc = 0;
    while (shared->running && rc == 0)
        rc = pthread_cond_timedwait(&shared->changed, &shared->lock, &deadline);
    int running = shared->running;
    pthread_mutex_unlock(&shared->lock);

    return running;
}

#endif /* SHARED_H */
