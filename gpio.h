/*
 * gpio.h - GPIO hardware control interface (Raspberry Pi)
 *
 * Provides initialization, shutdown, and LED/buzzer control functions
 * for the physical indicator hardware.  On non-Pi builds these are
 * compiled as no-ops so the rest of the codebase doesn't need guards.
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
 * The LEDs follow the same rules as the dashboard's status line, so a Pi
 * running without a screen warns as early as the screen does:
 *
 *   no reading yet                         → everything off
 *   dose < 60% and > 1 h left at the level → green
 *   dose 60–79%                            → yellow
 *   dose 80–99%, or < 1 h left at the level → red
 *   dose ≥ 100% (dose_limit_reached)       → red + buzzer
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
