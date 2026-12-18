# CLAUDE.md

Notes for Claude Code sessions working on this repo.

## What this is

Hearing Strain Monitor: a multithreaded C11 program (pthreads) that reads sound levels and shows a live terminal dashboard. On a Raspberry Pi it captures from ALSA and drives three LEDs through pigpio. Anywhere else it simulates levels.

The `feat/noise-dose` branch (draft PR #2) adds a NIOSH noise dose: 85 dBA for 8 hours is 100%, with a 3 dB exchange rate. Main files:

- `audio.c`: producer thread (ALSA on the Pi, `sim.c` otherwise)
- `processing.c`: consumer thread. Turns readings into dB, adds to the dose, keeps a 30-second loudest-level hold (`LevelHold` in `dose.c`), works out the time left and drives the LEDs (`gpio.c`)
- `dose.c` / `dose.h`: dose model, `dose_alert()` tiers, level hold
- `display.c`: dashboard rows and colours (`db_band()`, `alert_color()`)
- `main.c`: threads, the signal thread (sigwait), stop handling, final summary
- `shared.c`: shared state with two monotonic-clock condition variables (`changed` for stop, `result` for new readings)

## Build and test

Run these before every push. CI (`.github/workflows/ci.yml`) runs all of them.

```
make CFLAGS="-Wall -Wextra -Wpedantic -std=c11 -O2 -Werror"   # strict build
make test                                                     # unit tests, ASan by default
make test SANITIZE=thread                                     # ThreadSanitizer
make test CC=clang SANITIZE=                                  # clang without sanitizers
make smoke                                                    # real program: signals, closed and stalled output
make pi-check                                                 # Pi build with real ALSA and the pigpio stub
```

- `make test` deletes `tests/bin/hearing_monitor_pi`, so run `make pi-check` after it.
- Pi smoke test by hand: `PIGPIO_STUB_THREADS=1 HEARING_MONITOR_DEVICE=null tests/smoke.sh ./tests/bin/hearing_monitor_pi pi`
- ALSA test configs are in `tests/alsa/` (a stereo-only device that must be refused). The pigpio stand-in is in `tests/stubs/`.
- CI jobs: gcc and clang on Linux, macOS (clang), TSan (gcc), Pi build. macOS sometimes sits queued for a while.
- Some smoke checks are Linux only (`/dev/full`, `F_SETPIPE_SZ` in `tests/stalled_output.pl`) and skip elsewhere.
- Run the program: `timeout --preserve-status -s INT 5 ./hearing_monitor`. Set `HEARING_MONITOR_SEED=2025` for repeatable levels.

### Re-recording the README screenshot and GIF

```
(HEARING_MONITOR_SEED=2025 exec timeout --preserve-status -s INT 44.5 ./hearing_monitor > run.log)
python3 -I docs/tools/ansi_to_html.py run.log frames/
node docs/tools/screenshot_frames.cjs frames/        # needs puppeteer on NODE_PATH
ffmpeg -framerate 1 -i frames/f%03d.png -vf "scale=760:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=96[p];[b][p]paletteuse=dither=none" -loop 0 docs/screenshots/simulation.gif
```

## Conventions

- Small, focused commits, each one building and passing tests on its own. Messages like `fix: ...`, `feat: ...`, `test: ...`, `docs: ...`, `refactor: ...`.
- Never backdate commits or fake timestamps.
- Credit only Nithish: no `Co-Authored-By` Claude trailer and no "Generated with Claude Code" line in commits or PR descriptions. Keep the repo's local git identity as his.
- No force-pushes or history rewrites on pushed branches. No repo setting changes.
- PR descriptions use Before / After / How.
- Merge with a merge commit (keep the history), only after the review loop passes and CI is green.
- Every behaviour change comes with a test that fails when the change is reverted.

## Review loop

Each PR goes through five reviewers working in parallel, each in their own clone. Iterate until all five approve. Findings are ranked blocker / should-fix / nit, with file:line and a proposed fix. Nits never block. Reviews stay internal: nothing is posted on GitHub.

Each reviewer re-checks their findings from the previous round and tries to break each fix (mutate the guard, revert the fix and confirm a test fails).

### Lanes, with the lessons that mattered most here

**Priya: correctness and tests (skeptical)**
- Sweep values finely across every boundary (every 0.0005 dB around 80 and 94), not in display steps of 0.1.
- Check the colour code next to each piece of a row on its own; a "most severe colour on the line" helper hides one part losing its colour.
- When a wakeup broadcast is added, remove it and rerun with the trigger fired from another thread after the wait starts.
- Add up a textbook case step by step (1 h at 94 dB in 1 s steps); float drift lands just under the limit.

**Marco: design and UX (user's advocate)**
- Model real noise (±1 to 3 dB) and count colour changes per minute; a smooth simulator hides flicker.
- When the status changes meaning, check every other indicator (LEDs, summary) still agrees with it.
- When a value is printed rounded, take its band from the printed value, or one number gets two labels.
- `_exit` skips the stdio flush, so write terminal-restore codes (show cursor) directly.

**Ken: performance (measures everything)**
- Time the harness alone with a program that exits on the signal; the gap is what the program costs.
- Randomise signal delays in smoke tests; a fixed delay phase-locks to the frame loop.
- Count wakeups per thread in /proc before believing a "1 wakeup a second" comment.
- Start a test's clock before `pthread_create` when its lower bound depends on a helper thread.

**Elena: maintainability (future maintainer)**
- Code under `#ifdef RASPBERRY_PI` only builds in one CI job; mutate it and check that job fails.
- When a tiered rule lives in one function, grep for leftover helpers that still compare the constants.
- A stub that records a config flag but never acts on it guards nothing.
- Probe between printed steps (94.05) before trusting an "exactly when" comment.

**Sam: security and reliability (assumes hostile input)**
- Block signals before any library init that may start threads (pigpio).
- sigwait takes pending signals lowest number first; test TERM and HUP sent together.
- Test a stalled output by shrinking the pipe (`F_SETPIPE_SZ`) and not reading; a blocking write must not freeze the LEDs or the stop.
- In a SIGPIPE test, reset SIGPIPE to default in the child.
- A raw ALSA device needs its negotiated format read back; test with a format-restricted device under ASan.

## Current state (Dec 18, 2026)

- Branch `feat/noise-dose`, draft PR #2, head `ee38420`, 48 commits. All CI jobs pass.
- Review rounds 1 to 5 are done. In round 5 Elena and Ken approved; Priya, Marco and Sam asked for changes, all addressed in six commits (18f387e to ee38420):
  - VERY LOUD starts at a printed 94.0 dB, one `db_band()` for number and label
  - time left from the loudest reading of the last 30 s, so the status and LEDs stop flickering ("at recent levels")
  - LEDs driven by the consumer, so a stalled screen can't freeze them; SIGUSR1 poke so Ctrl-C works with a stalled output
  - the signal thread never blocks (`write_if_ready`), cursor restored on forced quit, summary to stderr when stdout failed
  - hardened smoke helpers, and a re-recorded 46-frame GIF

Next steps:
1. Review round 6: all five reviewers, each confirming whether their round-5 findings are fixed.
2. Fix what they find, re-run every check above, push, and repeat until all five approve.
3. Refresh the PR #2 description (Before / After / How): dose model, tiers, LEDs, 30-second hold, signals, closed and stalled output, seed validation, CI.
4. Mark the PR ready for review and merge it with a merge commit once CI is green.

## Decisions already made

- The project keeps the name "Hearing Strain Monitor".
- A clipping Pi microphone reading 94.0 dB shows VERY LOUD; flagging clipping on its own is a later PR.
- On a forced exit (second signal after 2 s) the LEDs are not turned off, since doing it from the signal thread would race main.
- A final summary stuck on a stalled output isn't interrupted automatically (the LEDs are already off, and Ctrl-C ends it).
- After a capture failure the final dashboard still says "Press Ctrl-C to stop monitoring" above the summary.
