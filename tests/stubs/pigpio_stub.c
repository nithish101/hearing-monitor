/*
 * pigpio_stub.c - stand-in for the pigpio library, for CI only
 *
 * By default gpioInitialise() fails, as it does on a machine without a
 * Pi's GPIO header, so the program takes its "continuing without
 * hardware indicators" path.
 *
 * With PIGPIO_STUB_THREADS=1 it succeeds instead and, like the real
 * library, starts a helper thread of its own first.  That thread must
 * never take a stop signal meant for the program, which CI checks by
 * running the smoke test against this mode.  In this mode it also
 * insists on PI_CFG_NOSIGHANDLER, because without it the real library
 * installs signal handlers of its own (SIGINT, SIGTERM, SIGPIPE and
 * more) that would replace the program's.
 */

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "pigpio.h"

static uint32_t internals = 0;

uint32_t gpioCfgGetInternals(void)
{
    return internals;
}

int gpioCfgSetInternals(uint32_t cfgVal)
{
    internals = cfgVal;
    return 0;
}

/* Sleeps forever, as pigpio's alert and FIFO threads mostly do */
static void *helper_thread(void *arg)
{
    (void)arg;
    struct timespec hour = { 3600, 0 };
    while (1)
        nanosleep(&hour, NULL);
    return NULL;
}

int gpioInitialise(void)
{
    const char *threads = getenv("PIGPIO_STUB_THREADS");
    if (!threads || threads[0] != '1')
        return -1;

    if (!(internals & PI_CFG_NOSIGHANDLER)) {
        fputs("pigpio stub: gpioInitialise() called without PI_CFG_NOSIGHANDLER; "
              "the real library would take over the program's signals\n", stderr);
        abort();
    }

    pthread_t tid;
    if (pthread_create(&tid, NULL, helper_thread, NULL) != 0)
        return -1;
    pthread_detach(tid);
    return 0;
}

void gpioTerminate(void)
{
}

int gpioSetMode(unsigned gpio, unsigned mode)
{
    (void)gpio;
    (void)mode;
    return 0;
}

int gpioWrite(unsigned gpio, unsigned level)
{
    (void)gpio;
    (void)level;
    return 0;
}
