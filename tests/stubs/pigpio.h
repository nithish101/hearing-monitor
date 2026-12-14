/*
 * pigpio.h - stand-in for the pigpio library, for CI only
 *
 * pigpio is only packaged for Raspberry Pi OS, so CI builds the Pi target
 * against this header and pigpio_stub.c to check that the ALSA and GPIO
 * code compiles and links.  The declarations match pigpio's own header.
 * Never used by `make pi`, which links the real library.
 */

#ifndef PIGPIO_STUB_H
#define PIGPIO_STUB_H

#define PI_OUTPUT 1

int  gpioInitialise(void);
void gpioTerminate(void);
int  gpioSetMode(unsigned gpio, unsigned mode);
int  gpioWrite(unsigned gpio, unsigned level);

#endif /* PIGPIO_STUB_H */
