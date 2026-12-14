/*
 * processing.h - Noise dose (consumer) thread interface
 *
 * Declares the entry point for the processing thread.
 * The thread reads dB samples from the shared buffer and computes
 * the noise dose and the time left until it reaches the daily limit.
 */

#ifndef PROCESSING_H
#define PROCESSING_H

#include "shared.h"

/*
 * processing_thread_func - Consumer thread entry point
 *
 * @param arg   Pointer to a SharedData structure (cast from void*)
 * @return      NULL on thread exit
 *
 * Behavior:
 *   1. Lock the mutex
 *   2. Wait on shared->changed until updated is set or running is cleared
 *   3. If running was cleared, unlock and return
 *   4. Otherwise:
 *      a. Read db and sample_time
 *      b. Add the dose for the time since the previous reading
 *      c. Estimate the time left until the dose reaches 100%
 *      d. Record which reading these results came from (processed,
 *         processed_db, processed_time), so shared_snapshot() never
 *         pairs a new level with an old dose
 *      e. Clear updated flag
 *   5. Repeat from step 2
 */
void *processing_thread_func(void *arg);

#endif /* PROCESSING_H */
