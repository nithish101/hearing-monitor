/*
 * processing.c - Noise Dose (Consumer) Thread
 *
 * This module implements the consumer side of the producer-consumer pattern.
 * It reads dB samples deposited by the audio thread and keeps:
 *
 *   1. The noise dose      — the share of the day's NIOSH allowance used so
 *                            far, as a percentage (see dose.h)
 *   2. Time to the limit   — how long until the dose reaches 100% at the
 *                            loudest level of the last 30 s (LevelHold),
 *                            so a noisy room gives a steady estimate
 *
 * Each reading counts for the measured time since the previous one
 * (capped, see dose_interval_seconds), so drift in the sampling loop
 * does not make the dose run fast or slow.
 *
 * The "updated" flag in SharedData acts as a single-slot buffer indicator:
 * the consumer only processes when the producer has written a fresh sample.
 * This avoids double-counting the same dB reading.
 *
 * Concurrency notes:
 *   - All reads of shared->db / sample_time and writes to shared->dose /
 *     time_left / processed* are performed under the mutex, so a
 *     shared_snapshot() always sees a dose with the level it came from.
 *   - The consumer sleeps on the shared->changed condition variable until
 *     the producer broadcasts a new sample or shutdown clears running, so
 *     it neither polls nor busy-waits.  pthread_cond_wait re-checks the
 *     predicate in a loop because condition variables can wake spuriously.
 */

#include "dose.h"
#include "processing.h"

/* ── Thread Entry Point ─────────────────────────────────────────────── */

void *processing_thread_func(void *arg)
{
    SharedData *shared = (SharedData *)arg;
    double previous_time = -1.0;        /* no reading yet */
    LevelHold hold;                     /* loudest recent reading */
    level_hold_init(&hold);

    pthread_mutex_lock(&shared->lock);

    while (1) {
        /* Sleep until there is a new sample or it is time to stop */
        while (shared->running && !shared->updated)
            pthread_cond_wait(&shared->changed, &shared->lock);

        if (!shared->running)
            break;

        double db = shared->db;
        double seconds = dose_interval_seconds(previous_time,
                                               shared->sample_time,
                                               SAMPLE_INTERVAL_S);
        previous_time = shared->sample_time;

        double dose = dose_add(shared->dose, db, seconds);
        double loudest = level_hold_add(&hold, shared->sample_time, db);

        /* Record which reading these results belong to, and wake the display */
        shared_publish_result(shared, (float)db, shared->sample_time,
                              dose, dose_seconds_left(dose, loudest));

        shared->updated = 0;            /* mark sample as consumed */
    }

    pthread_mutex_unlock(&shared->lock);
    return NULL;
}
