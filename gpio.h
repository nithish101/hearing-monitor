/*
 * gpio.h - GPIO hardware control interface (Raspberry Pi)
 *
 * Provides initialization, shutdown, and LED/buzzer control functions
 * for the physical indicator hardware.  Off the Pi, gpio_init,
 * gpio_update and gpio_shutdown are no-ops, so the rest of the code
 * needs no guards; gpio_pattern is built on every platform.
 */

#ifndef GPIO_H
#define GPIO_H

#include "dose.h"
#include "shared.h"

/*
 * gpio_init - initialize GPIO pins for output
 *
 * Sets up the pigpio library and configures the LED and buzzer pins
 * as outputs.  Must be called before any other gpio_* function.
 *
 * @return  0 on success, -1 on failure
 */
int gpio_init(void);

/*
 * gpio_shutdown - release GPIO resources
 *
 * Turns off all outputs and terminates the pigpio library.
 * Safe to call even if gpio_init was never called or failed.
 */
void gpio_shutdown(void);

/*
 * GpioPattern - which indicators are lit
 */
typedef struct {
    int green;
    int yellow;
    int red;
    int buzzer;
} GpioPattern;

/*
 * gpio_pattern - choose the indicators for the dashboard's current state
 *
 * Both this and the dashboard's status line come from dose_alert(), so
 * a Pi running without a screen warns exactly as the screen does.  The
 * first row that applies wins:
 *
 *   no reading yet                                → everything off
 *   dose ≥ 100% (dose_limit_reached)              → red + buzzer
 *   dose ≥ 80%, or < 1 h left at the level        → red
 *   dose ≥ 60%, or < 4 h left at the level        → yellow
 *   otherwise                                     → green
 *
 * Built on every platform, so it can be tested without a Pi.
 *
 * @param has_reading   0 until the first reading has been processed
 * @param dose_percent  Noise dose in percent of the daily limit
 * @param time_left     Seconds to the limit at the current level
 */
GpioPattern gpio_pattern(int has_reading, double dose_percent, double time_left);

/*
 * gpio_update - light the LEDs and buzzer for the current state
 *
 * Takes the same arguments as gpio_pattern().  A no-op off the Pi, or
 * when gpio_init() failed.
 */
void gpio_update(int has_reading, double dose_percent, double time_left);

#endif /* GPIO_H */
