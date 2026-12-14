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
 * STRAIN_THRESHOLD represents the maximum cumulative strain before
 * "temporary hearing fatigue" is reached.  The value is unitless and
 * chosen so that continuous exposure to 85 dB (OSHA action level) for
 * ~8 hours maps roughly to 100%.
 *
 *   85 dB × 3600 s/hr × 8 hr ≈ 2,448,000
 *
 * We round to 2,400,000 for clarity.
 */
#define STRAIN_THRESHOLD  2400000.0f

/*
 * SAMPLE_INTERVAL_US is the sleep duration (in microseconds) between
 * audio samples in the producer thread.  1 000 000 µs = 1 Hz sampling.
 */
#define SAMPLE_INTERVAL_US  1000000

/*
 * DISPLAY_INTERVAL_US is the sleep duration (in microseconds) between
 * dashboard refreshes in the main display loop.
 */
#define DISPLAY_INTERVAL_US  1000000

/* ── Alert Thresholds ───────────────────────────────────────────────── */

#define ALERT_WARNING   60.0f   /* score ≥ 60 → yellow warning   */
#define ALERT_DANGER    80.0f   /* score ≥ 80 → red danger alert  */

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
 *   db        – latest decibel reading produced by the audio thread
 *   strain    – cumulative strain value updated by the processing thread
 *   score     – normalized strain score (0–100)
 *   time_left – estimated seconds until threshold is reached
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
    float            strain;
    float            score;
    float            time_left;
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
