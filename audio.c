/*
 * audio.c - Audio Input (Producer) Thread
 *
 * This module implements the producer side of the producer-consumer pattern.
 *
 * On Raspberry Pi (RASPBERRY_PI defined):
 *   Reads PCM audio from an I2S MEMS microphone via ALSA continuously.
 *   Each reading is the RMS level of a full sample interval of audio
 *   (about 44,100 frames), so a loud moment anywhere in that second
 *   counts, and the capture buffer never overruns between readings.
 *
 * On other platforms (simulation mode):
 *   Generates realistic dB readings with the model in sim.c, which smooths
 *   random fluctuations with an exponential moving average.
 *
 * Concurrency notes:
 *   - Every reading is written with shared_publish(), which sets db,
 *     sample_time, readings and updated and wakes the consumer, all under
 *     the mutex, holding it only for those few writes.
 *   - Errors call shared_stop(shared, 1), which stops every thread and
 *     makes main exit with a failure status.
 *   - The Pi capture checks for shutdown after every period it reads
 *     (about 23 ms); the simulation waits on shared->changed between
 *     readings, so a shutdown wakes it at once.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifdef RASPBERRY_PI
/*
 * snd_pcm_hw_params_alloca() expands to alloca(), which glibc's stdlib.h
 * only declares outside strict -std=c11 mode, so include it directly.
 */
#include <alloca.h>
#include <alsa/asoundlib.h>
#endif

#include "audio.h"
#include "sim.h"

/* ── Level conversion (every build) ─────────────────────────────────── */

float audio_level_db(double mean_square)
{
    /* Written as !(x > 0) so NaN and silence both hit the floor */
    if (!(mean_square > 0.0))
        return (float)AUDIO_DB_FLOOR;

    double rms = sqrt(mean_square);
    double db  = 20.0 * log10(rms / AUDIO_FULL_SCALE) + AUDIO_FULL_SCALE_SPL;

    if (db < AUDIO_DB_FLOOR)
        db = AUDIO_DB_FLOOR;
    return (float)db;
}

/* ══════════════════════════════════════════════════════════════════════
 *  RASPBERRY PI: ALSA I2S Microphone Capture
 * ══════════════════════════════════════════════════════════════════════ */

#ifdef RASPBERRY_PI

void audio_set_simulation_seed(uint32_t seed)
{
    (void)seed;
}

/*
 * capture_device - the ALSA device to open
 *
 * HEARING_MONITOR_DEVICE overrides ALSA_DEVICE, because the I2S mic is
 * not always card 0 (HDMI or the headphone jack often take that slot).
 * `arecord -l` lists the cards.
 */
static const char *capture_device(void)
{
    const char *device = getenv("HEARING_MONITOR_DEVICE");
    return (device && device[0]) ? device : ALSA_DEVICE;
}

/*
 * plug_device - the device to suggest when `device` cannot give 16-bit
 *               mono: the same card through ALSA's converting plug layer
 *
 * "hw:1,0" becomes "plughw:1,0"; anything else gets the default,
 * "plughw:0,0", since only the user knows which card the mic is on.
 */
static void plug_device(const char *device, char *buf, size_t bufsize)
{
    if (strncmp(device, "hw:", 3) == 0)
        snprintf(buf, bufsize, "plug%s", device);
    else
        snprintf(buf, bufsize, "%s", ALSA_DEVICE);
}

/* refuse_format - explain that a device cannot give 16-bit mono */
static void refuse_format(const char *device)
{
    char plug[128];
    plug_device(device, plug, sizeof(plug));
    fprintf(stderr, "audio: ALSA device %s cannot capture 16-bit mono; "
                    "set HEARING_MONITOR_DEVICE=%s to let ALSA convert\n", device, plug);
}

/*
 * alsa_init - open and configure the ALSA capture device
 *
 * @param handle_out  Receives the opened PCM handle
 * @param rate_out    Receives the sample rate the device actually uses
 * @return            0 on success, -1 on failure
 */
static int alsa_init(snd_pcm_t **handle_out, unsigned int *rate_out)
{
    snd_pcm_t *handle;
    snd_pcm_hw_params_t *params;
    unsigned int rate = ALSA_RATE;
    int dir = 0;
    const char *device = capture_device();

    if (snd_pcm_open(&handle, device, SND_PCM_STREAM_CAPTURE, 0) < 0) {
        fprintf(stderr, "audio: failed to open ALSA device %s "
                        "(set HEARING_MONITOR_DEVICE to choose another)\n", device);
        return -1;
    }

    snd_pcm_hw_params_alloca(&params);

    /*
     * The capture buffer holds 16-bit mono frames, so the device must
     * deliver exactly that.  A raw "hw:" device for an I2S microphone
     * usually offers only 32-bit stereo; reading it into this buffer
     * would write past its end, so refuse it instead.  "plughw:" devices
     * convert to any format and always work.
     */
    if (snd_pcm_hw_params_any(handle, params) < 0 ||
        snd_pcm_hw_params_set_access(handle, params, SND_PCM_ACCESS_RW_INTERLEAVED) < 0 ||
        snd_pcm_hw_params_set_format(handle, params, SND_PCM_FORMAT_S16_LE) < 0 ||
        snd_pcm_hw_params_set_channels(handle, params, ALSA_CHANNELS) < 0) {
        refuse_format(device);
        snd_pcm_close(handle);
        return -1;
    }
    if (snd_pcm_hw_params_set_rate_near(handle, params, &rate, &dir) < 0 || rate == 0) {
        fprintf(stderr, "audio: ALSA device %s has no usable sample rate\n", device);
        snd_pcm_close(handle);
        return -1;
    }

    /* The period size is only a hint; reads never ask for more than the buffer */
    snd_pcm_uframes_t frames = ALSA_FRAMES;
    snd_pcm_hw_params_set_period_size_near(handle, params, &frames, &dir);

    if (snd_pcm_hw_params(handle, params) < 0) {
        fprintf(stderr, "audio: failed to set ALSA hardware parameters\n");
        snd_pcm_close(handle);
        return -1;
    }

    /* Read back what the device agreed to, rather than trusting the requests */
    snd_pcm_format_t format;
    unsigned int channels = 0;
    if (snd_pcm_hw_params_get_format(params, &format) < 0 || format != SND_PCM_FORMAT_S16_LE ||
        snd_pcm_hw_params_get_channels(params, &channels) < 0 || channels != ALSA_CHANNELS ||
        snd_pcm_hw_params_get_rate(params, &rate, &dir) < 0 || rate == 0) {
        refuse_format(device);
        snd_pcm_close(handle);
        return -1;
    }

    *handle_out = handle;
    *rate_out   = rate;
    return 0;
}

/*
 * still_running - read shared->running under the lock
 */
static int still_running(SharedData *shared)
{
    pthread_mutex_lock(&shared->lock);
    int running = shared->running;
    pthread_mutex_unlock(&shared->lock);
    return running;
}

/* ── Thread Entry Point (ALSA) ──────────────────────────────────────── */

void *audio_thread_func(void *arg)
{
    SharedData *shared = (SharedData *)arg;
    snd_pcm_t *handle = NULL;
    unsigned int rate = 0;

    /* alsa_init() has already said what went wrong */
    if (alsa_init(&handle, &rate) != 0) {
        shared_stop(shared, 1);
        return NULL;
    }

    /*
     * Zeroed, because ALSA's "null" device (used in CI) reports frames
     * without writing any samples; with malloc the level would be read
     * from whatever the allocator left there.
     */
    int16_t *buffer = calloc((size_t)ALSA_FRAMES * ALSA_CHANNELS, sizeof(int16_t));
    if (!buffer) {
        fprintf(stderr, "audio: out of memory for the capture buffer\n");
        snd_pcm_close(handle);
        shared_stop(shared, 1);
        return NULL;
    }

    /* One reading covers a whole sample interval of audio */
    long frames_per_reading = (long)((double)rate * SAMPLE_INTERVAL_S);
    if (frames_per_reading < 1)
        frames_per_reading = 1;

    int running = 1;
    while (running) {
        double started = monotonic_seconds();
        double sum_sq  = 0.0;
        long   counted = 0;

        while (counted < frames_per_reading) {
            snd_pcm_sframes_t rc = snd_pcm_readi(handle, buffer, ALSA_FRAMES);

            if (rc < 0) {
                /*
                 * snd_pcm_recover handles an overrun (-EPIPE) and a
                 * suspend (-ESTRPIPE); anything it cannot recover from
                 * stops the program with an error.
                 */
                int err = snd_pcm_recover(handle, (int)rc, 1);
                if (err < 0) {
                    fprintf(stderr, "audio: read error: %s\n", snd_strerror(err));
                    shared_stop(shared, 1);
                    running = 0;
                    break;
                }
                continue;
            }

            long samples = (long)rc * ALSA_CHANNELS;
            for (long i = 0; i < samples; i++) {
                double sample = (double)buffer[i];
                sum_sq += sample * sample;
            }
            counted += (long)rc;

            if (!still_running(shared)) {
                running = 0;
                break;
            }
        }

        if (!running || counted == 0)
            break;

        double mean_square = sum_sq / ((double)counted * ALSA_CHANNELS);
        if (!shared_publish(shared, audio_level_db(mean_square), monotonic_seconds()))
            break;

        /*
         * A real microphone delivers frames in real time, so capturing a
         * reading already took a sample interval.  A device that returns
         * frames instantly (ALSA's "null" device, used in CI) would spin;
         * wait out the rest of the interval in that case.
         */
        double spent = monotonic_seconds() - started;
        if (spent < SAMPLE_INTERVAL_S / 2.0) {
            long rest_us = (long)((SAMPLE_INTERVAL_S - spent) * 1e6);
            if (!wait_while_running(shared, rest_us))
                break;
        }
    }

    free(buffer);
    snd_pcm_drop(handle);       /* discard what is left; drain would wait for more */
    snd_pcm_close(handle);

    return NULL;
}

#else /* !RASPBERRY_PI — simulation mode */

/* ══════════════════════════════════════════════════════════════════════
 *  SIMULATION: generate realistic dB values for testing
 * ══════════════════════════════════════════════════════════════════════ */

/* Set by main() before the thread starts, so it needs no lock */
static uint32_t simulation_seed = 0;

void audio_set_simulation_seed(uint32_t seed)
{
    simulation_seed = seed;
}

void *audio_thread_func(void *arg)
{
    SharedData *shared = (SharedData *)arg;
    SimState sim;

    /*
     * A fixed seed (HEARING_MONITOR_SEED) replays the same simulated
     * levels on every run, which keeps screenshots and bug reports
     * reproducible.
     */
    uint32_t seed = simulation_seed ? simulation_seed : (uint32_t)time(NULL);
    sim_init(&sim, seed);

    while (1) {
        float db = sim_next(&sim);

        if (!shared_publish(shared, db, monotonic_seconds()))
            break;

        if (!wait_while_running(shared, SAMPLE_INTERVAL_US))
            break;
    }

    return NULL;
}

#endif /* RASPBERRY_PI */
