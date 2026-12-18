# Hearing Strain Monitor

[![CI](https://github.com/nithish101/hearing-monitor/actions/workflows/ci.yml/badge.svg)](https://github.com/nithish101/hearing-monitor/actions/workflows/ci.yml)

Measures ambient sound in real time and tracks your **noise dose**: how much of a day's safe exposure you have used, using the NIOSH recommended exposure limit. It estimates how long you can stay at recent levels before reaching 100%, and lights a green, yellow or red LED (plus a buzzer at the limit).

Runs on a Raspberry Pi with an I2S MEMS microphone for live audio capture, or on any POSIX system in simulation mode for development and testing. A multithreaded C program: a producer thread samples audio, a consumer thread computes the dose, and the main thread draws the dashboard once per reading, coordinated with a mutex and two condition variables.

![Terminal dashboard in simulation mode: 92.1 dB marked LOUD, daily dose 1.30%, 1h 0m 37s left at recent levels, yellow status LOUD, limit in 1h 0m 37s](docs/screenshots/terminal.png)

<details>
<summary>The live dashboard, one frame per second (simulation mode)</summary>

![The dashboard waiting for its first reading, then updating once per reading as the simulated level falls from about 99 dB to 88 dB and rises again to 92 dB: the status stays red while the loud start is under 30 seconds old, then the time left grows as it ages out, and the status turns yellow once more than an hour is left](docs/screenshots/simulation.gif)

</details>

Captured from `HEARING_MONITOR_SEED=2025 ./hearing_monitor` on Linux: each frame the program printed was rendered to an image with `docs/tools/` and joined into the GIF with ffmpeg.

## Hardware

### Components

| Part | Quantity | Notes |
|------|----------|-------|
| Raspberry Pi (3B+ / 4 / Zero 2W) | 1 | Any model with GPIO header |
| INMP441 I2S MEMS microphone | 1 | Or any I2S mic breakout |
| Green LED (5mm) | 1 | Safe indicator |
| Yellow LED (5mm) | 1 | Warning indicator |
| Red LED (5mm) | 1 | Danger indicator |
| Piezo buzzer | 1 | Active, 3.3V compatible |
| 330Ω resistor | 3 | One per LED |
| Breadboard + jumper wires | — | |

### Wiring

**I2S Microphone (INMP441):**

| INMP441 Pin | Pi Pin | BCM |
|-------------|--------|-----|
| VDD | 3.3V (pin 1) | — |
| GND | GND (pin 6) | — |
| SCK | pin 12 | GPIO 18 (BCK) |
| WS | pin 35 | GPIO 19 (LRCK) |
| SD | pin 38 | GPIO 20 (DATA) |
| L/R | GND | — (left channel) |

**LEDs and Buzzer:**

| Component | Pi Pin | BCM | Series Resistor |
|-----------|--------|-----|-----------------|
| Green LED | pin 11 | GPIO 17 | 330Ω |
| Yellow LED | pin 13 | GPIO 27 | 330Ω |
| Red LED | pin 15 | GPIO 22 | 330Ω |
| Piezo buzzer | pin 16 | GPIO 23 | — |

All LED cathodes and the buzzer ground connect to any GND pin on the Pi.

### Enabling I2S on the Pi

Add the following to `/boot/config.txt`:

```
dtparam=i2s=on
dtoverlay=i2s-mems
```

Reboot after saving. Verify the mic shows up with:

```
arecord -l
```

You should see a capture device on card 0.

## Dependencies

### Raspberry Pi

```bash
sudo apt update
sudo apt install libasound2-dev pigpio
```

The `pigpio` daemon does not need to be running — the program initializes it directly. You will need to run the binary with `sudo` for GPIO access.

### macOS / Linux (simulation mode)

No additional dependencies. Only requires `gcc` or `clang`, `make`, and `pthreads` (included with any standard toolchain).

## Building

**Simulation mode** (macOS, Linux, or Pi without hardware):

```bash
make
```

**Raspberry Pi** (with I2S mic and GPIO hardware):

```bash
make pi
```

## Testing

```bash
make test                   # unit and thread tests with AddressSanitizer + UBSan
make test SANITIZE=thread   # the same tests under ThreadSanitizer
make smoke                  # start the program and stop it with SIGINT, SIGTERM and SIGHUP
make pi-check               # build the Pi version without a Pi (needs libasound2-dev)
```

The tests check the dose model against the published NIOSH table, every alert tier and its boundaries, that the status line and the LEDs agree over a grid of doses and times left, the dashboard text and layout in each state, the simulated levels, the dB conversion, and the producer and consumer threads running together, including that a shutdown wakes them at once. `make smoke` starts the real program and checks that SIGINT, SIGTERM and SIGHUP (and SIGTERM and SIGHUP sent together) each stop it cleanly within 100 ms, sent after a random delay and timed inside one Perl process, that a closed output stops it cleanly too, and that a mistyped `HEARING_MONITOR_SEED` is refused.

CI runs on every push and pull request: the build, tests and smoke test with gcc and clang on Linux and with clang on macOS, and the tests under ThreadSanitizer (gcc). It also builds the Pi version against real ALSA and a pigpio stand-in (`tests/stubs/`), then checks that it:

- exits with an error within 300 ms when no microphone is present;
- refuses a device that cannot give 16-bit mono (`tests/alsa/stereo-only.asoundrc`);
- runs its capture loop against ALSA's silent `null` device;
- still stops on each signal when the pigpio stand-in starts a helper thread, as the real library does.

## Running

**Simulation:**

```bash
./hearing_monitor
```

**Raspberry Pi** (GPIO requires root):

```bash
sudo ./hearing_monitor
```

Press `Ctrl-C` (or send `SIGTERM`, or close the terminal) to stop. The program will turn off all LEDs, close the audio device, join threads, and print the final dose. If the microphone cannot be opened or stops working, the program says so and exits with status 1 rather than showing a silent 0 dB.

**Options** (environment variables):

| Variable | Effect |
|----------|--------|
| `HEARING_MONITOR_DEVICE` | ALSA capture device on the Pi (default `plughw:0,0`). Use a `plughw:N,0` device: it converts to the 16-bit mono the program reads, and a raw `hw:` device is refused |
| `HEARING_MONITOR_SEED` | Fixed seed for the simulation (a whole number from 1 to 4294967295), so every run shows the same levels. Unset or empty means a different run each time; any other value stops the program with an error |

## How It Works

Four threads run concurrently:

1. **Audio thread** (producer) — samples the microphone (or generates simulated values) at 1 Hz, writes the dB level and the time of the reading to a shared buffer, and signals a condition variable.
2. **Processing thread** (consumer) — sleeps on the condition variable until a new sample arrives, adds the dose for the time since the previous reading, estimates the time left until 100%, and drives the GPIO indicators (green/yellow/red LED, buzzer at the limit).
3. **Main thread** — redraws the terminal dashboard as soon as each reading has been processed (about once a second). The LEDs are not driven here, so a terminal or pipe that stops reading cannot freeze them.
4. **Signal thread** — waits for SIGINT, SIGTERM or SIGHUP and starts the shutdown (see below).

All access to shared state is protected by a single pthread mutex. The audio thread sets an `updated` flag when it writes a new sample; the processing thread only computes when it sees this flag, preventing the same sample from being counted twice. The consumer waits with `pthread_cond_wait` instead of polling, and publishes each result on a second condition variable that the display loop waits on, so it redraws once per reading. A shutdown broadcasts on both, so every thread stops within milliseconds of Ctrl-C. Stop signals are blocked first thing in `main`, before pigpio starts helper threads of its own, so every thread inherits the mask and only the signal thread collects them, with `sigwait`. No code runs inside a signal handler (locking a mutex there can deadlock), and the signal thread starts the same shutdown a failing worker does. A second signal at least two seconds after the first forces an exit, in case a shutdown hangs; signals sent together count as one, and a second Ctrl-C sooner than that prints how to force quit. SIGPIPE is ignored, so if whatever reads the output goes away (`| head`, a closed `tee`), the program stops cleanly with the LEDs off instead of dying mid-frame. If the output stops being read (a paused `| less`, a stalled SSH session), the signal thread also sends the main thread SIGUSR1, which only main accepts, so a dashboard write stuck on it fails and Ctrl-C still stops the program. Timed waits use the monotonic clock, so changing the system time cannot stall or spin them.

### The noise-dose model

Decibels are logarithmic: every 3 dB doubles the sound energy. The NIOSH recommended exposure limit allows 85 dB for 8 hours and halves the allowed time for every 3 dB above that:

| Level | Allowed per day |
|-------|-----------------|
| 82 dB | 16 hours |
| 85 dB | 8 hours |
| 88 dB | 4 hours |
| 91 dB | 2 hours |
| 94 dB | 1 hour |
| 100 dB | 15 minutes |

Each second at level L uses up 1 / T(L) of the day's allowance, where T(L) = 8 h / 2^((L − 85) / 3). The dose is the running total as a percentage, so 100% means the daily limit is reached, and it keeps counting past 100%. Levels below 80 dB are not counted, as in NIOSH dosimeters. "Time left" is how long the loudest level of the last 30 seconds could continue before the dose reaches 100%. A louder reading counts at once, and a quieter one only once the loud moment is 30 seconds old, so a room whose level swings by a few dB every second gives a steady time left, status and LED instead of one that changes colour every second.

This is a hobby project, not a calibrated dosimeter. The MEMS microphone reading is not A-weighted, and the conversion to dB SPL assumes 0 dBFS ≈ 94 dB SPL, which varies between microphones. Treat the numbers as a guide, not as medical or workplace safety advice.

### GPIO Indicator Behavior

The LEDs and the dashboard's status line come from the same function (`dose_alert` in dose.c), so a Pi without a screen warns exactly as the screen does. The first row that applies wins:

| State | Status line | Green | Yellow | Red | Buzzer |
|-------|-------------|-------|--------|-----|--------|
| Waiting for the first reading | WAITING | off | off | off | off |
| Dose 100% or more | LIMIT REACHED | off | off | ON | ON |
| Dose 80% or more | DANGER | off | off | ON | off |
| Less than 1 hour left at recent levels (above 94 dB from a fresh start) | LOUD — LIMIT IN … | off | off | ON | off |
| Dose 60% or more | WARNING | off | ON | off | off |
| Less than 4 hours left at recent levels (above 88 dB from a fresh start) | LOUD — LIMIT IN … | off | ON | off | off |
| Anything else | OK | ON | off | off | off |

Time left is compared as the dashboard shows it, rounded up to the second, so the first red frame reads "59m 59s", never "1h 0m 0s". With part of the day's dose already used, the time left runs out sooner, so these tiers start at lower levels. The Daily dose and Time Left rows use the same boundaries, and the dB row marks a printed 94.0 dB and up as VERY LOUD.

## Project Structure

```
├── main.c            Entry point, display loop, GPIO integration, signal handling
├── audio.c           Producer thread (ALSA capture on Pi, simulation otherwise)
├── audio.h
├── processing.c      Consumer thread (noise dose and time left)
├── processing.h
├── dose.c            NIOSH noise-dose model (pure functions)
├── dose.h
├── display.c         Terminal dashboard and exit summary
├── display.h
├── sim.c             Simulated sound levels with a seeded random generator
├── sim.h
├── gpio.c            Which indicators to light, and LED and buzzer control (pigpio on Pi)
├── gpio.h
├── shared.c          Thread start-up and shutdown, publishing readings, clock-safe waits
├── shared.h          Shared data, condition variables, constants, pin assignments
├── tests/            Unit and thread tests (test_*.c), smoke.sh and its Perl
│                     helpers, a check helper, a pigpio stand-in (stubs/) and a
│                     stereo-only ALSA device (alsa/)
├── docs/             Dashboard screenshot and GIF, and the scripts that render them
├── .github/workflows/ci.yml
├── Makefile
├── LICENSE
└── README.md
```

## License

[MIT](LICENSE)
