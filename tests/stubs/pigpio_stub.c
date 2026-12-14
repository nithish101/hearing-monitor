/*
 * pigpio_stub.c - stand-in for the pigpio library, for CI only
 *
 * gpioInitialise() fails, as it does on a machine without a Pi's GPIO
 * header, so the program takes its "continuing without hardware
 * indicators" path.
 */

#include "pigpio.h"

int gpioInitialise(void)
{
    return -1;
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
