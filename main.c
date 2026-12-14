/*
 * main.c - Hearing Strain Monitor: Entry Point & Display Loop
 *
 * ┌─────────────────────┐        ┌───────────────┐        ┌──────────────┐
 * │  Audio Thread        │──dB──▶│ Shared Buffer  │──────▶│  Processing  │
 * │  (producer, 1 Hz)   │        │  (mutex-locked)│        │  Thread      │
 * └─────────────────────┘        └───────┬───────┘        └──────────────┘
 *                                        │
 *                                        ▼
 *                                ┌───────────────┐
 *                                │  Main Thread   │
 *                                │  (display, 1s) │
 *                                └───────────────┘
 *                                        │
 *                                        ▼
 *                                ┌───────────────┐
 *                                │  GPIO Output   │
 *                                │  (LEDs/buzzer) │
 *                                └───────────────┘
 *
 * This file:
 *   1. Initializes the shared data, mutex, and GPIO (on Pi)
 *   2. Spawns the audio producer and processing consumer threads
 *   3. Runs a 1-second display loop that draws the dashboard (display.c)
 *      and drives GPIO indicators
 *   4. On SIGINT (Ctrl-C) or SIGTERM, signals threads to stop and joins them
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>

#include "shared.h"
#include "display.h"
#include "audio.h"
#include "processing.h"
#include "gpio.h"

/* ── Terminal control ───────────────────────────────────────────────── */

#define HIDE_CURSOR  "\033[?25l"
#define SHOW_CURSOR  "\033[?25h"

/* ── Global shared state ────────────────────────────────────────────── */

static SharedData shared;

/* ── Signal Handling ────────────────────────────────────────────────── */

/*
 * Set by the signal handler, read by the display loop.
 *
 * A signal handler may only call async-signal-safe functions, and
 * pthread_mutex_lock is not one of them: if the signal arrived while the
 * main thread held shared.lock, locking it again inside the handler
 * would deadlock.  So the handler only sets this flag, and the display
 * loop turns it into shared.running = 0 under the mutex.
 */
static volatile sig_atomic_t stop_requested = 0;

/*
 * handle_stop_signal - record SIGINT, SIGTERM or SIGHUP
 */
static void handle_stop_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

/*
 * install_signal_handlers - route the stop signals to handle_stop_signal
 *
 * SIGTERM is what `kill` and systemd send, and SIGHUP arrives when the
 * terminal or SSH session closes, so either shuts down as cleanly as
 * Ctrl-C does (LEDs off, audio device closed).
 *
 * SA_RESETHAND puts the default action back after the first signal, so
 * if shutdown ever hangs, a second Ctrl-C still ends the program.
 */
static void install_signal_handlers(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_stop_signal;
    sa.sa_flags   = SA_RESETHAND;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP,  &sa, NULL);
}

/*
 * wait_for_next_frame - sleep until the next refresh, or until a stop
 *                       signal arrives
 *
 * The flag is checked between short naps rather than relying on the
 * signal interrupting one long sleep: a signal that lands just before
 * the sleep starts would otherwise be noticed only a second later.
 */
static void wait_for_next_frame(void)
{
    const long slice_us = 50000;                     /* 50 ms */
    double until = monotonic_seconds() + DISPLAY_INTERVAL_US / 1e6;

    while (!stop_requested) {
        double remaining = until - monotonic_seconds();
        if (remaining <= 0.0)
            break;
        long us = (long)(remaining * 1e6);
        sleep_us(us < slice_us ? us : slice_us);
    }
}

/* ── Main ───────────────────────────────────────────────────────────── */

int main(void)
{
    pthread_t audio_tid, proc_tid;

    /* ── Initialize shared data ──────────────────────────────────── */
    if (shared_init(&shared) != 0) {
        fprintf(stderr, "error: could not create the thread synchronization objects\n");
        return 1;
    }

    /* ── Initialize GPIO (no-op on non-Pi) ───────────────────────── */
    /*
     * The dashboard clears the screen every second, so a warning printed
     * here would vanish; it is kept on the dashboard instead.
     */
    const char *notice = NULL;
    if (gpio_init() != 0) {
        notice = "GPIO init failed: LEDs and buzzer are off";
        fprintf(stderr, "warning: GPIO init failed, continuing without hardware indicators\n");
    }

    /* ── Install signal handlers for graceful shutdown ────────────── */
    install_signal_handlers();

    /*
     * Block the stop signals while the workers are created, so they
     * inherit a mask that keeps them from receiving any of them.  The
     * main thread then always gets the signal and notices it within one
     * nap of the display loop.
     */
    sigset_t stop_signals, old_mask;
    sigemptyset(&stop_signals);
    sigaddset(&stop_signals, SIGINT);
    sigaddset(&stop_signals, SIGTERM);
    sigaddset(&stop_signals, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &stop_signals, &old_mask);

    /* ── Spawn worker threads ────────────────────────────────────── */
    if (pthread_create(&audio_tid, NULL, audio_thread_func, &shared) != 0) {
        perror("pthread_create(audio)");
        gpio_shutdown();
        return 1;
    }
    if (pthread_create(&proc_tid, NULL, processing_thread_func, &shared) != 0) {
        perror("pthread_create(processing)");
        shared_stop(&shared, 0);
        pthread_join(audio_tid, NULL);
        gpio_shutdown();
        return 1;
    }

    pthread_sigmask(SIG_SETMASK, &old_mask, NULL);

    fputs(HIDE_CURSOR, stdout);

    /* ── Display loop (runs on main thread) ──────────────────────── */
    /*
     * Elapsed time comes from the monotonic clock rather than counting
     * loop passes, which a signal can cut short.
     */
    double started = monotonic_seconds();
    DashboardView view;
    memset(&view, 0, sizeof(view));
#ifdef RASPBERRY_PI
    view.simulated = 0;
#else
    view.simulated = 1;
#endif
    view.notice = notice;

    while (1) {
        if (stop_requested) {
            shared_stop(&shared, 0);
            break;
        }

        pthread_mutex_lock(&shared.lock);
        int running = shared.running;
        pthread_mutex_unlock(&shared.lock);
        if (!running)
            break;

        SharedSnapshot snap;
        shared_snapshot(&shared, &snap);
        double now = monotonic_seconds();

        view.has_reading = snap.processed > 0;
        view.db          = snap.db;
        view.dose        = snap.dose;
        view.time_left   = snap.time_left;
        view.reading_age = snap.processed > 0 ? now - snap.sample_time : 0.0;
        view.elapsed     = now - started;
        display_dashboard(stdout, &view);

        /* ── Drive GPIO indicators ───────────────────────────────── */
        gpio_update(view.dose > 100.0 ? 100.0f : (float)view.dose);

        wait_for_next_frame();
    }

    double elapsed = monotonic_seconds() - started;

    /* ── Clean shutdown ──────────────────────────────────────────── */
    fputs(SHOW_CURSOR, stdout);

    pthread_join(audio_tid, NULL);
    pthread_join(proc_tid, NULL);

    /* Both workers have exited, so these reads need no lock */
    int    failed     = shared.failed;
    double final_dose = shared.dose;

    shared_destroy(&shared);

    gpio_shutdown();

    display_summary(stdout, final_dose, elapsed);

    if (failed) {
        fprintf(stderr, "Audio capture stopped because of an error (see above).\n");
        return 1;
    }
    return 0;
}
