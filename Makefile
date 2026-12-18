# ──────────────────────────────────────────────────────────────────────
#  Hearing Strain Monitor — Makefile
# ──────────────────────────────────────────────────────────────────────
#  Usage:
#    make            Build in simulation mode (macOS / Linux desktop)
#    make pi         Build for Raspberry Pi with ALSA + GPIO
#    make test       Build and run the tests with AddressSanitizer and UBSan
#                    (make test SANITIZE=thread runs them under TSan)
#    make smoke      Start the program and stop it with each stop signal
#    make pi-check   Build the Pi version without a Pi (needs libasound2-dev)
#    make clean      Remove build artifacts
#    make run        Build (simulation) and run
# ──────────────────────────────────────────────────────────────────────

CC       = gcc
CFLAGS   = -Wall -Wextra -Wpedantic -std=c11 -O2
# Strict -std=c11 hides POSIX names (sigaction, nanosleep) on glibc, so
# ask for POSIX.1-2008 explicitly.  macOS shows them either way.
CPPFLAGS = -D_POSIX_C_SOURCE=200809L
ifeq ($(shell uname -s),Darwin)
# On macOS, _POSIX_C_SOURCE hides Darwin extensions such as
# pthread_cond_timedwait_relative_np; this brings them back.
CPPFLAGS += -D_DARWIN_C_SOURCE
endif
LDLIBS   = -lpthread -lm

TARGET   = hearing_monitor
SRCS     = main.c audio.c processing.c gpio.c sim.c dose.c display.c shared.c
OBJS     = $(SRCS:.c=.o)
HEADERS  = shared.h audio.h processing.h gpio.h sim.h dose.h display.h

# ── Default target (simulation mode) ───────────────────────────────

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

# ── Raspberry Pi target ───────────────────────────────────────────

# The clean runs to completion before the Pi build starts, also under
# make -j, because the two steps are separate make runs.  (As a
# prerequisite, clean would delete objects while they were compiling.)
pi:
	@$(MAKE) --no-print-directory clean
	@$(MAKE) --no-print-directory $(TARGET) CPPFLAGS="$(CPPFLAGS) -DRASPBERRY_PI" \
		LDLIBS="$(LDLIBS) -lasound -lpigpio"

# ── Tests ─────────────────────────────────────────────────────────
#
# Each tests/test_<name>.c is its own program, built together with the
# sources it lists below and run in turn.  SANITIZE picks the sanitizers,
# for example SANITIZE=thread; set it empty to build without them.

SANITIZE    = address,undefined
TEST_CFLAGS = -Wall -Wextra -Wpedantic -std=c11 -O1 -g -fno-omit-frame-pointer
ifneq ($(strip $(SANITIZE)),)
TEST_CFLAGS += -fsanitize=$(SANITIZE) -fno-sanitize-recover=all
endif
TEST_DIR    = tests/bin
TESTS       = $(TEST_DIR)/test_sim $(TEST_DIR)/test_dose $(TEST_DIR)/test_display \
              $(TEST_DIR)/test_pipeline $(TEST_DIR)/test_level $(TEST_DIR)/test_gpio

$(TEST_DIR)/test_sim: tests/test_sim.c sim.c sim.h tests/check.h
$(TEST_DIR)/test_dose: tests/test_dose.c dose.c dose.h tests/check.h
$(TEST_DIR)/test_gpio: tests/test_gpio.c gpio.c dose.c gpio.h dose.h shared.h tests/check.h
$(TEST_DIR)/test_display: tests/test_display.c display.c dose.c gpio.c display.h dose.h gpio.h \
                          shared.h tests/check.h
$(TEST_DIR)/test_level: tests/test_level.c audio.c sim.c shared.c $(HEADERS) tests/check.h
$(TEST_DIR)/test_pipeline: tests/test_pipeline.c processing.c audio.c sim.c dose.c gpio.c shared.c \
                           $(HEADERS) tests/check.h

$(TEST_DIR)/%:
	@mkdir -p $(TEST_DIR)
	$(CC) $(CPPFLAGS) $(TEST_CFLAGS) -o $@ $(filter %.c,$^) $(LDLIBS)

# Rebuild every time so a change of SANITIZE always takes effect.  The
# clean runs to completion before any test is built, also under make -j,
# because the two steps are separate make runs.
test:
	@$(MAKE) --no-print-directory clean-tests
	@$(MAKE) --no-print-directory build-tests
	@for t in $(TESTS); do ./$$t || exit 1; done

build-tests: $(TESTS)

# Start the real program and stop it with SIGINT, SIGTERM and SIGHUP.
smoke: $(TARGET)
	tests/smoke.sh ./$(TARGET)

clean-tests:
	rm -rf $(TEST_DIR)

# ── Raspberry Pi build check (CI) ─────────────────────────────────
#
# Builds the Pi version against the real ALSA library and a stand-in for
# pigpio (which is only packaged for Raspberry Pi OS), so the hardware
# code is compiled and linked on every push.  Needs libasound2-dev.

PI_CHECK = $(TEST_DIR)/hearing_monitor_pi

pi-check:
	@mkdir -p $(TEST_DIR)
	$(CC) $(CPPFLAGS) -DRASPBERRY_PI -Itests/stubs $(CFLAGS) -Werror -o $(PI_CHECK) \
		$(SRCS) tests/stubs/pigpio_stub.c $(LDLIBS) -lasound

# ── Convenience targets ───────────────────────────────────────────

run: $(TARGET)
	./$(TARGET)

clean: clean-tests
	rm -f $(OBJS) $(TARGET)

.PHONY: all build-tests clean clean-tests run pi pi-check smoke test
