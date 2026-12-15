/*
 * audio.h - Audio input (producer) thread interface
 *
 * Declares the entry point for the audio sampling thread.
 * On Raspberry Pi builds, the thread reads from an I2S MEMS microphone
 * via ALSA.  On other platforms, it generates simulated dB readings.
 */

#ifndef AUDIO_H
#define AUDIO_H

#include <stdint.h>

#include "shared.h"

/*
 * Levels are reported in dB SPL, assuming a full-scale 16-bit signal
 * (0 dBFS) is 94 dB SPL, which is typical for MEMS microphones such as
 * the INMP441 but varies between parts.  Quieter readings are clamped to
 * AUDIO_DB_FLOOR so silence never produces -infinity.
 */
#define AUDIO_FULL_SCALE      32768.0   /* 16-bit full-scale amplitude */
#define AUDIO_FULL_SCALE_SPL  94.0      /* dB SPL at 0 dBFS            */
#define AUDIO_DB_FLOOR        30.0      /* lowest level reported       */

/*
 * audio_level_db - convert the mean square of 16-bit samples to dB SPL
 *
 * dB = 20 × log10(rms / full scale) + 94, clamped to AUDIO_DB_FLOOR.
 * Pure and available in every build, so it can be tested without a
 * microphone.
 *
 * @param mean_square  Average of sample² over the captured frames
 * @return             Level in dB SPL
 */
float audio_level_db(double mean_square);

/*
 * audio_set_simulation_seed - choose the simulation's random seed
 *
 * main() parses HEARING_MONITOR_SEED once and passes the result here
 * before starting the audio thread.  0, the default, seeds from the
 * clock, so each run differs.  Simulation build only: the Pi build has
 * no simulation to seed.
 */
#ifndef RASPBERRY_PI
void audio_set_simulation_seed(uint32_t seed);
#endif

/*
 * audio_thread_func - Producer thread entry point
 *
 * @param arg   Pointer to a SharedData structure (cast from void*)
 * @return      NULL on thread exit
 *
 * Behavior:
 *   1. Pi: capture a full sample interval of audio and compute its level.
 *      Simulation: generate the next simulated level, then wait one
 *      sample interval (waking at once on shutdown).
 *   2. Publish the level with shared_publish(), which records the time
 *      of the reading and wakes the consumer.
 *   3. Repeat until shared->running == 0.  On a capture error, call
 *      shared_stop(shared, 1) so the program exits with an error.
 */
void *audio_thread_func(void *arg);

#endif /* AUDIO_H */
