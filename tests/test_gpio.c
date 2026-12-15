/*
 * test_gpio.c - Tests for which LEDs and buzzer light up
 *
 * gpio_pattern() holds the indicator rules and is built on every
 * platform, so it is tested here without a Pi.
 */

#include <math.h>

#include "../gpio.h"
#include "check.h"

static int lit(GpioPattern p, int g, int y, int r, int b)
{
    return p.green == g && p.yellow == y && p.red == r && p.buzzer == b;
}

int main(void)
{
    /* Nothing lights before the first reading, as the screen says WAITING */
    CHECK(lit(gpio_pattern(0, 0.0, INFINITY), 0, 0, 0, 0));
    CHECK(lit(gpio_pattern(0, 90.0, 10.0),    0, 0, 0, 0));

    /* Dose tiers */
    CHECK(lit(gpio_pattern(1, 10.0, INFINITY), 1, 0, 0, 0));
    CHECK(lit(gpio_pattern(1, 59.9, 8 * 3600.0), 1, 0, 0, 0));
    CHECK(lit(gpio_pattern(1, 59.9, INFINITY),   1, 0, 0, 0));
    CHECK(lit(gpio_pattern(1, 60.0, 8 * 3600.0), 0, 1, 0, 0));
    CHECK(lit(gpio_pattern(1, 80.0, 8 * 3600.0), 0, 0, 1, 0));
    CHECK(lit(gpio_pattern(1, 100.0, 0.0),       0, 0, 1, 1));

    /* A loud room with a low dose is red at once, as on the dashboard */
    CHECK(lit(gpio_pattern(1, 1.0, 280.0),      0, 0, 1, 0));
    CHECK(lit(gpio_pattern(1, 65.0, 1800.0),    0, 0, 1, 0));
    CHECK(lit(gpio_pattern(1, 1.0, 3600.0),     0, 1, 0, 0));

    /* Under four hours left is yellow; four hours or more is green */
    CHECK(lit(gpio_pattern(1, 1.0, 3.5 * 3600.0), 0, 1, 0, 0));
    CHECK(lit(gpio_pattern(1, 1.0, 4.0 * 3600.0), 1, 0, 0, 0));

    /* A day summed a second at a time ends a hair under 100: still the limit */
    CHECK(lit(gpio_pattern(1, 99.999999999993, 0.0), 0, 0, 1, 1));

    return check_report("test_gpio");
}
