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
 *   3. Runs a 1-second display loop that prints a real-time dashboard
 *      and drives GPIO indicators
 *   4. On SIGINT (Ctrl-C) or SIGTERM, signals threads to stop and joins them
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>
#include <math.h>

#include "shared.h"
#include "dose.h"
#include "audio.h"
#include "processing.h"
#include "gpio.h"

/* ── ANSI Color Codes ───────────────────────────────────────────────── */

#define RESET       "\033[0m"
#define BOLD        "\033[1m"
#define DIM         "\033[2m"
#define RED         "\033[31m"
#define GREEN       "\033[32m"
#define YELLOW      "\033[33m"
#define CYAN        "\033[36m"
#define WHITE       "\033[37m"
#define BG_RED      "\033[41m"
#define CLEAR_LINE  "\033[2K"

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
 * handle_stop_signal - record a Ctrl-C (SIGINT) or SIGTERM
 */
static void handle_stop_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

/*
 * install_signal_handlers - route SIGINT and SIGTERM to handle_stop_signal
 *
 * SIGTERM is what `kill` and systemd send, so a service stop shuts down
 * as cleanly as Ctrl-C does (LEDs off, audio device closed).
 */
static void install_signal_handlers(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_stop_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

/*
 * stop_workers - tell every worker thread to leave its loop
 */
static void stop_workers(void)
{
    pthread_mutex_lock(&shared.lock);
    shared.running = 0;
    pthread_cond_broadcast(&shared.changed);
    pthread_mutex_unlock(&shared.lock);
}

/* ── Display Helpers ────────────────────────────────────────────────── */

static void format_time(double seconds, char *buf, size_t bufsize)
{
    if (isinf(seconds)) {
        snprintf(buf, bufsize, "∞");
        return;
    }
    int s = (int)seconds;
    int h = s / 3600;
    int m = (s % 3600) / 60;
    int sec = s % 60;

    if (h > 0)
        snprintf(buf, bufsize, "%dh %dm %ds", h, m, sec);
    else if (m > 0)
        snprintf(buf, bufsize, "%dm %ds", m, sec);
    else
        snprintf(buf, bufsize, "%ds", sec);
}

static const char *score_color(float score)
{
    if (score >= ALERT_DANGER)  return RED;
    if (score >= ALERT_WARNING) return YELLOW;
    return GREEN;
}

static const char *db_color(float db)
{
    if (db >= 95.0f) return RED;
    if (db >= 85.0f) return YELLOW;
    return GREEN;
}

static void render_bar(float score, int width)
{
    int filled = (int)(score / 100.0f * width);
    if (filled > width) filled = width;

    const char *color = score_color(score);

    printf("%s", color);
    for (int i = 0; i < filled; i++)   printf("█");
    printf(RESET DIM);
    for (int i = filled; i < width; i++) printf("░");
    printf(RESET);
}

static void print_dashboard(float db, double dose, double time_left, int elapsed)
{
    /* Bar, colors and alerts use the dose capped at the daily limit */
    float score = dose > 100.0 ? 100.0f : (float)dose;

    char time_buf[64];
    format_time(time_left, time_buf, sizeof(time_buf));

    char elapsed_buf[64];
    format_time((double)elapsed, elapsed_buf, sizeof(elapsed_buf));

    printf("\033[H\033[2J");

    printf(BOLD CYAN "  ╔══════════════════════════════════════════════════╗\n");
    printf("  ║          🎧  HEARING STRAIN MONITOR             ║\n");
    printf("  ╠══════════════════════════════════════════════════╣" RESET "\n");

    /* Input mode indicator */
#ifdef RASPBERRY_PI
    printf("  ║  " DIM "Mode:" RESET "        " CYAN "I2S MEMS Microphone" RESET "\n");
#else
    printf("  ║  " DIM "Mode:" RESET "        " DIM "Simulation" RESET "\n");
#endif

    /* dB level */
    printf("  ║  " DIM "dB Level:" RESET "    %s%-6.1f dB" RESET, db_color(db), db);
    if (db >= 95.0f)       printf("   " RED "🔴 VERY LOUD" RESET);
    else if (db >= 85.0f)  printf("   " YELLOW "🟡 LOUD" RESET);
    else if (db >= 70.0f)  printf("   " GREEN "🟢 MODERATE" RESET);
    else                   printf("   " DIM "🔵 QUIET" RESET);
    printf("\n");

    /* Dose bar: share of the day's NIOSH allowance used so far */
    printf("  ║  " DIM "Noise dose:" RESET "  ");
    render_bar(score, 25);
    printf("  %s%5.1f%%" RESET DIM " of daily limit" RESET "\n",
           score_color(score), dose);

    /* Time until the dose reaches 100% at the current level */
    printf("  ║  " DIM "Time Left:" RESET "   %s%s" RESET,
           score_color(score), time_buf);
    if (isinf(time_left))
        printf(DIM "  (below %.0f dB, adds no dose)" RESET, DOSE_THRESHOLD_DB);
    else if (time_left > 0.0)
        printf(DIM "  at this level" RESET);
    printf("\n");

    /* Elapsed time */
    printf("  ║  " DIM "Elapsed:" RESET "     %-18s\n", elapsed_buf);

    printf(BOLD CYAN "  ╠══════════════════════════════════════════════════╣" RESET "\n");

    /* Status line with alert */
    printf("  ║  " DIM "Status:" RESET "  ");
    if (score >= 100.0f) {
        printf(BOLD BG_RED WHITE "  🛑  DAILY LIMIT REACHED — TAKE A BREAK  " RESET);
    } else if (score >= ALERT_DANGER) {
        printf(BOLD RED "  ⛔  DANGER — HIGH EXPOSURE  " RESET);
    } else if (score >= ALERT_WARNING) {
        printf(BOLD YELLOW "  ⚠   WARNING — MODERATE EXPOSURE  " RESET);
    } else {
        printf(BOLD GREEN "  ✅  SAFE — LOW EXPOSURE  " RESET);
    }
    printf("\n");

    printf(BOLD CYAN "  ╚══════════════════════════════════════════════════╝" RESET "\n");

    printf("\n" DIM "  Press Ctrl-C to stop monitoring." RESET "\n");

    fflush(stdout);
}

/* ── Main ───────────────────────────────────────────────────────────── */

int main(void)
{
    pthread_t audio_tid, proc_tid;

    /* ── Initialize shared data ──────────────────────────────────── */
    memset(&shared, 0, sizeof(shared));
    shared.running = 1;
    pthread_mutex_init(&shared.lock, NULL);
    pthread_cond_init(&shared.changed, NULL);

    /* ── Initialize GPIO (no-op on non-Pi) ───────────────────────── */
    if (gpio_init() != 0) {
        fprintf(stderr, "warning: GPIO init failed, continuing without hardware indicators\n");
    }

    /* ── Install signal handlers for graceful shutdown ────────────── */
    install_signal_handlers();

    /*
     * Block SIGINT and SIGTERM while the workers are created, so they
     * inherit a mask that keeps them from receiving either signal.  The
     * main thread then always gets the signal, and its sleep in the
     * display loop ends at once instead of after up to a second.
     */
    sigset_t stop_signals, old_mask;
    sigemptyset(&stop_signals);
    sigaddset(&stop_signals, SIGINT);
    sigaddset(&stop_signals, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &stop_signals, &old_mask);

    /* ── Spawn worker threads ────────────────────────────────────── */
    if (pthread_create(&audio_tid, NULL, audio_thread_func, &shared) != 0) {
        perror("pthread_create(audio)");
        gpio_shutdown();
        return 1;
    }
    if (pthread_create(&proc_tid, NULL, processing_thread_func, &shared) != 0) {
        perror("pthread_create(processing)");
        stop_workers();
        pthread_join(audio_tid, NULL);
        gpio_shutdown();
        return 1;
    }

    pthread_sigmask(SIG_SETMASK, &old_mask, NULL);

    printf("\033[?25l");  /* hide cursor */

    /* ── Display loop (runs on main thread) ──────────────────────── */
    int elapsed = 0;
    while (1) {
        float db;
        double dose, time_left;

        if (stop_requested) {
            stop_workers();
            break;
        }

        pthread_mutex_lock(&shared.lock);
        if (!shared.running) {
            pthread_mutex_unlock(&shared.lock);
            break;
        }
        db        = shared.db;
        dose      = shared.dose;
        time_left = shared.time_left;
        pthread_mutex_unlock(&shared.lock);

        print_dashboard(db, dose, time_left, elapsed);

        /* ── Drive GPIO indicators ───────────────────────────────── */
        gpio_update(dose > 100.0 ? 100.0f : (float)dose);

        sleep_us(DISPLAY_INTERVAL_US);
        elapsed++;
    }

    /* ── Clean shutdown ──────────────────────────────────────────── */
    printf("\033[?25h");   /* restore cursor */

    pthread_join(audio_tid, NULL);
    pthread_join(proc_tid, NULL);
    int failed = shared.failed;   /* workers have exited; no lock needed */

    pthread_cond_destroy(&shared.changed);
    pthread_mutex_destroy(&shared.lock);

    gpio_shutdown();

    printf("\n" BOLD CYAN "  Hearing Strain Monitor stopped." RESET "\n");
    printf(DIM "  Final noise dose: %.1f%% of the daily limit\n" RESET, shared.dose);
    printf(DIM "  Total monitoring time: %d seconds\n" RESET, elapsed);

    if (failed) {
        fprintf(stderr, "Audio capture stopped because of an error (see above).\n");
        return 1;
    }
    return 0;
}
