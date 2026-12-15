/*
 * gpio.c - GPIO hardware control (Raspberry Pi)
 *
 * Controls three indicator LEDs and a piezo buzzer connected to the
 * Raspberry Pi's GPIO header.  Uses the pigpio library for reliable
 * timing and pin control.
 *
 * Off the Pi, gpio_init, gpio_update and gpio_shutdown are no-ops;
 * gpio_pattern, which picks the indicators, is built everywhere.
 *
 * Wiring (BCM pin numbering):
 *   GPIO 17 (pin 11) → Green LED  (anode) → 330Ω → GND
 *   GPIO 27 (pin 13) → Yellow LED (anode) → 330Ω → GND
 *   GPIO 22 (pin 15) → Red LED    (anode) → 330Ω → GND
 *   GPIO 23 (pin 16) → Piezo buzzer (+)   → GND
 */

#ifdef RASPBERRY_PI

#include <stdio.h>
#include <pigpio.h>
#include "gpio.h"

static int gpio_ready = 0;

/* ── Helper: turn all outputs off ───────────────────────────────────── */

static void all_off(void)
{
    gpioWrite(GPIO_LED_GREEN,  0);
    gpioWrite(GPIO_LED_YELLOW, 0);
    gpioWrite(GPIO_LED_RED,    0);
    gpioWrite(GPIO_BUZZER,     0);
}

/* ── Public API ─────────────────────────────────────────────────────── */

int gpio_init(void)
{
    /*
     * pigpio installs its own handlers for most signals, which would end
     * the program without the clean shutdown in main.c.  Turn them off:
     * main.c already blocks the stop signals before this runs, and the
     * helper threads pigpio starts inherit that mask.
     */
    gpioCfgSetInternals(gpioCfgGetInternals() | PI_CFG_NOSIGHANDLER);

    if (gpioInitialise() < 0) {
        fprintf(stderr, "gpio: pigpio init failed (run as root?)\n");
        return -1;
    }

    gpioSetMode(GPIO_LED_GREEN,  PI_OUTPUT);
    gpioSetMode(GPIO_LED_YELLOW, PI_OUTPUT);
    gpioSetMode(GPIO_LED_RED,    PI_OUTPUT);
    gpioSetMode(GPIO_BUZZER,     PI_OUTPUT);

    all_off();
    gpio_ready = 1;
    return 0;
}

void gpio_shutdown(void)
{
    if (gpio_ready) {
        all_off();
        gpioTerminate();
        gpio_ready = 0;
    }
}

void gpio_update(int has_reading, double dose_percent, double time_left)
{
    if (!gpio_ready) return;

    GpioPattern p = gpio_pattern(has_reading, dose_percent, time_left);
    gpioWrite(GPIO_LED_GREEN,  (unsigned)p.green);
    gpioWrite(GPIO_LED_YELLOW, (unsigned)p.yellow);
    gpioWrite(GPIO_LED_RED,    (unsigned)p.red);
    gpioWrite(GPIO_BUZZER,     (unsigned)p.buzzer);
}

#else /* !RASPBERRY_PI — stubs */

#include "gpio.h"

int  gpio_init(void)           { return 0; }
void gpio_shutdown(void)       { }
void gpio_update(int has_reading, double dose_percent, double time_left)
{
    (void)has_reading; (void)dose_percent; (void)time_left;
}

#endif /* RASPBERRY_PI */

/* ── Indicator rules (every platform) ───────────────────────────────── */

GpioPattern gpio_pattern(int has_reading, double dose_percent, double time_left)
{
    GpioPattern p = { 0, 0, 0, 0 };

    switch (dose_alert(has_reading, dose_percent, time_left)) {
    case DOSE_ALERT_WAITING:
        break;
    case DOSE_ALERT_OK:
        p.green = 1;
        break;
    case DOSE_ALERT_CAUTION:
    case DOSE_ALERT_WARNING:
        p.yellow = 1;
        break;
    case DOSE_ALERT_SOON:
    case DOSE_ALERT_DANGER:
        p.red = 1;
        break;
    case DOSE_ALERT_LIMIT:
        p.red = 1;
        p.buzzer = 1;
        break;
    }
    return p;
}
