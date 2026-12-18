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
 *                                │  (per reading) │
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
 *   3. Runs a display loop that redraws the dashboard (display.c) once
 *      per processed reading and drives GPIO indicators
 *   4. On SIGINT (Ctrl-C), SIGTERM or SIGHUP, stops every thread and
 *      joins them, from a dedicated signal thread
 */

#include <errno.h>
#include <poll.h>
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
#include "sim.h"

/* ── Terminal control ───────────────────────────────────────────────── */

#define HIDE_CURSOR  "\033[?25l"
#define SHOW_CURSOR  "\033[?25h"

/* ── Global shared state ────────────────────────────────────────────── */

static SharedData shared;

/* ── Signal Handling ────────────────────────────────────────────────── */

/*
 * SIGINT (Ctrl-C), SIGTERM (`kill`, systemd) and SIGHUP (the terminal or
 * SSH session closing) all stop the program cleanly: LEDs off, audio
 * device closed, threads joined.
 *
 * They are blocked in every thread and collected by one thread with
 * sigwait(), so no code runs inside a signal handler: the signal thread
 * is ordinary code and can call shared_stop(), which broadcasts both
 * condition variables (shared.changed for the workers, shared.result for
 * the display loop), so every thread wakes at once.  Nothing polls to
 * notice a signal, and a worker that fails ends the program just as
 * fast.
 */
static sigset_t stop_signals;

/* Set under shared.lock when main no longer needs the signal thread */
static int signal_thread_done = 0;

/*
 * The main thread, which draws the dashboard.  A stop signal also sends
 * it SIGUSR1, which only it accepts, so a dashboard write that is stuck
 * on a terminal or pipe that stopped reading fails with EINTR and the
 * shutdown goes ahead.
 */
static pthread_t main_thread;

/*
 * A handler that does nothing.  The signals are blocked, so it never
 * runs, but installing it means a signal that the shell set to "ignore"
 * (as it does for a background job's SIGINT) is still delivered.
 */
static void ignore_signal(int sig)
{
    (void)sig;
}

/*
 * A second stop signal ends the program at once, in case a shutdown ever
 * hangs, but only once the first has had this long to work.  Signals
 * sent together (systemd's SIGTERM then SIGHUP, or `kill` aimed at a
 * whole process group) arrive within it and count as one request.
 */
#define FORCE_EXIT_AFTER_SECONDS  2.0

/* A second signal this soon after the first was sent with it */
#define SAME_REQUEST_SECONDS      0.3

/*
 * write_if_ready - write `text` to `fd` only if that cannot block
 *
 * The signal thread must never get stuck on a terminal or pipe that has
 * stopped reading, or no later signal would be handled.
 */
static void write_if_ready(int fd, const char *text, size_t len)
{
    struct pollfd p = { .fd = fd, .events = POLLOUT, .revents = 0 };
    if (poll(&p, 1, 0) == 1 && (p.revents & POLLOUT)) {
        ssize_t ignored = write(fd, text, len);
        (void)ignored;
    }
}

/*
 * signal_thread_func - turn the first stop signal into shared_stop()
 *
 * Main wakes this thread with pthread_kill() when it is done.
 */
static void *signal_thread_func(void *arg)
{
    (void)arg;
    double first_stop = -1.0;   /* monotonic time of the first signal */
    int hinted = 0;             /* the "still stopping" hint was shown */

    while (1) {
        int sig;
        if (sigwait(&stop_signals, &sig) != 0)
            continue;

        pthread_mutex_lock(&shared.lock);
        int done = signal_thread_done;
        pthread_mutex_unlock(&shared.lock);
        if (done)
            return NULL;

        double now = monotonic_seconds();
        int first = first_stop < 0.0;
        if (first) {
            first_stop = now;
            shared_stop(&shared, 0);
        }
        /*
         * Every stop signal pokes main, in case its write got stuck just
         * after an earlier poke.
         */
        pthread_kill(main_thread, SIGUSR1);
        if (first)
            continue;

        if (now - first_stop >= FORCE_EXIT_AFTER_SECONDS) {
            /* Give the terminal its cursor back; stdio is skipped by _exit */
            write_if_ready(STDOUT_FILENO, SHOW_CURSOR, sizeof(SHOW_CURSOR) - 1);
            _exit(128 + sig);
        } else if (now - first_stop >= SAME_REQUEST_SECONDS && !hinted) {
            /*
             * Someone pressed Ctrl-C again while the shutdown is still
             * running: say what a later press will do.  Signals sent
             * together arrive sooner than this and print nothing.
             */
            static const char hint[] =
                "\nStill stopping. If it does not finish, press Ctrl-C again "
                "in a couple of seconds to force quit.\n";
            write_if_ready(STDERR_FILENO, hint, sizeof(hint) - 1);
            hinted = 1;
        }
    }
}

/*
 * block_stop_signals - block the stop signals in this thread and in every
 *                      thread created after it
 *
 * Called first thing in main(), before gpio_init(): pigpio starts helper
 * threads of its own, and a thread created before the signals were
 * blocked could take a stop signal and lose it.
 */
static void block_stop_signals(void)
{
    sigemptyset(&stop_signals);
    sigaddset(&stop_signals, SIGINT);
    sigaddset(&stop_signals, SIGTERM);
    sigaddset(&stop_signals, SIGHUP);

    /* Blocked before the handler goes in, so no signal can slip between */
    pthread_sigmask(SIG_BLOCK, &stop_signals, NULL);

    /*
     * SIGUSR1 is blocked here too, so every thread inherits it blocked;
     * main unblocks it for itself once the other threads exist.  Its
     * handler does nothing and has no SA_RESTART, so it interrupts a
     * blocked write instead of resuming it.
     */
    sigset_t wake;
    sigemptyset(&wake);
    sigaddset(&wake, SIGUSR1);
    pthread_sigmask(SIG_BLOCK, &wake, NULL);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = ignore_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP,  &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);

    /*
     * A closed output (`| head`, a dead `tee`) must not kill the program
     * with SIGPIPE before it can turn the LEDs off: the write fails with
     * EPIPE instead and the display loop stops cleanly.  Nothing else
     * handles it: pigpio's own handlers are off (PI_CFG_NOSIGHANDLER).
     */
    struct sigaction ign;
    memset(&ign, 0, sizeof(ign));
    ign.sa_handler = SIG_IGN;
    sigemptyset(&ign.sa_mask);
    sigaction(SIGPIPE, &ign, NULL);
}

/*
 * stop_signal_thread - wake the signal thread and wait for it to exit
 */
static void stop_signal_thread(pthread_t tid)
{
    pthread_mutex_lock(&shared.lock);
    signal_thread_done = 1;
    pthread_mutex_unlock(&shared.lock);
    pthread_kill(tid, SIGHUP);
    pthread_join(tid, NULL);
}

/*
 * allow_stop_signals - once the signal thread has gone, let a stop
 * signal end the program the ordinary way
 *
 * Only the final summary runs after this, with the LEDs already off.  If
 * the terminal still is not reading, the summary's write blocks, and
 * Ctrl-C must still work.
 */
static void allow_stop_signals(void)
{
    signal(SIGINT,  SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    signal(SIGHUP,  SIG_DFL);
    pthread_sigmask(SIG_UNBLOCK, &stop_signals, NULL);
}

/* ── Main ───────────────────────────────────────────────────────────── */

int main(void)
{
    pthread_t audio_tid, proc_tid;

    /*
     * Stop signals are blocked before anything else, so every thread
     * created from here on (ours and pigpio's) inherits the mask and only
     * the signal thread ever takes a stop signal.
     */
    block_stop_signals();
    main_thread = pthread_self();

    /* ── Check options before anything starts ────────────────────── */
#ifndef RASPBERRY_PI
    /* Unset or empty means a different run each time */
    const char *seed_text = getenv("HEARING_MONITOR_SEED");
    if (seed_text && seed_text[0]) {
        uint32_t seed;
        if (sim_parse_seed(seed_text, &seed) != 0) {
            fprintf(stderr, "error: HEARING_MONITOR_SEED must be a whole number "
                            "from 1 to 4294967295, not \"%s\"\n", seed_text);
            return 2;
        }
        audio_set_simulation_seed(seed);
    }
#endif

    /* ── Initialize shared data ──────────────────────────────────── */
    if (shared_init(&shared) != 0) {
        fprintf(stderr, "error: could not create the thread synchronization objects\n");
        return 1;
    }

    /* ── Initialize GPIO (no-op on non-Pi) ───────────────────────── */
    /*
     * The dashboard clears the screen at every reading, so a warning printed
     * here would vanish; it is kept on the dashboard instead.
     */
    const char *notice = NULL;
    if (gpio_init() != 0) {
        notice = "GPIO init failed: LEDs and buzzer are off";
        fprintf(stderr, "warning: GPIO init failed, continuing without hardware indicators\n");
    }

    /* ── Signal thread, then worker threads ───────────────────────── */
    pthread_t signal_tid;
    if (pthread_create(&signal_tid, NULL, signal_thread_func, NULL) != 0) {
        perror("pthread_create(signals)");
        gpio_shutdown();
        return 1;
    }
    if (pthread_create(&audio_tid, NULL, audio_thread_func, &shared) != 0) {
        perror("pthread_create(audio)");
        stop_signal_thread(signal_tid);
        gpio_shutdown();
        return 1;
    }
    if (pthread_create(&proc_tid, NULL, processing_thread_func, &shared) != 0) {
        perror("pthread_create(processing)");
        shared_stop(&shared, 0);
        pthread_join(audio_tid, NULL);
        stop_signal_thread(signal_tid);
        gpio_shutdown();
        return 1;
    }

    /* Only main takes SIGUSR1, so only its writes are interrupted */
    sigset_t wake;
    sigemptyset(&wake);
    sigaddset(&wake, SIGUSR1);
    pthread_sigmask(SIG_UNBLOCK, &wake, NULL);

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

    /*
     * One frame per processed reading: the loop waits on shared.result,
     * which the consumer broadcasts once per reading, so every frame
     * shows a new reading and none is skipped or shown twice.  A stop
     * signal or a failing worker broadcasts it too and ends the loop at
     * once.  If no reading comes, it redraws after DISPLAY_MAX_WAIT_US.
     */
    unsigned long shown = 0;
    int output_error = 0;   /* errno of a failed dashboard write, or 0 */
    while (1) {
        pthread_mutex_lock(&shared.lock);
        int running = shared.running;
        pthread_mutex_unlock(&shared.lock);
        if (!running)
            break;

        SharedSnapshot snap;
        shared_snapshot(&shared, &snap);
        dashboard_view_update(&view, &snap, monotonic_seconds(), started);
        errno = 0;
        display_dashboard(stdout, &view);
        if (ferror(stdout)) {
            int err = errno ? errno : EIO;
            pthread_mutex_lock(&shared.lock);
            running = shared.running;
            pthread_mutex_unlock(&shared.lock);

            if (!running && err == EINTR) {
                /* A stop signal cut short a write that was stuck */
                clearerr(stdout);
                break;
            }
            /* Nobody can see the dashboard any more: stop as for Ctrl-C */
            output_error = err;
            shared_stop(&shared, 0);
            break;
        }

        /* The LEDs and buzzer are driven by the consumer (processing.c) */

        shown = snap.processed;
        if (!wait_for_result(&shared, shown, DISPLAY_MAX_WAIT_US))
            break;
    }

    double elapsed = monotonic_seconds() - started;

    /* ── Clean shutdown ──────────────────────────────────────────── */
    fputs(SHOW_CURSOR, stdout);

    pthread_join(audio_tid, NULL);
    pthread_join(proc_tid, NULL);
    stop_signal_thread(signal_tid);

    /* Both workers have exited, so these reads need no lock */
    int    failed     = shared.failed;
    int    measured   = shared.processed > 0;
    double final_dose = shared.dose;

    shared_destroy(&shared);

    gpio_shutdown();

    allow_stop_signals();
    /* If the dashboard's output failed, the day's dose goes to stderr */
    display_summary(output_error ? stderr : stdout, measured, final_dose, elapsed);

    if (failed) {
        fprintf(stderr, "Audio capture stopped because of an error (see above).\n");
        return 1;
    }
    if (output_error == EPIPE) {
        fputs("Output closed, so monitoring stopped.\n", stderr);
        return 0;
    }
    if (output_error) {
        fprintf(stderr, "error: cannot write the dashboard: %s\n", strerror(output_error));
        return 1;
    }
    return 0;
}
