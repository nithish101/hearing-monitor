/*
 * test_pipeline.c - Tests for the producer/consumer threads together
 *
 * Runs the real processing thread (and, in simulation mode, the real
 * audio thread) against a SharedData, the way main() does.  CI also runs
 * this under ThreadSanitizer (make test SANITIZE=thread) to catch data
 * races between the threads.
 */

#include <string.h>

#include "../audio.h"
#include "../dose.h"
#include "../processing.h"
#include "../shared.h"
#include "check.h"

static void shared_setup(SharedData *shared)
{
    CHECK(shared_init(shared) == 0);
}

/* CPU time used by the calling thread, in seconds */
static double thread_cpu_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* Act as the producer: write one reading and wait until it is consumed */
static int produce(SharedData *shared, double db, double when)
{
    if (!shared_publish(shared, (float)db, when))
        return 0;

    for (int i = 0; i < 2000; i++) {          /* up to about 2 seconds */
        pthread_mutex_lock(&shared->lock);
        int pending = shared->updated;
        pthread_mutex_unlock(&shared->lock);
        if (!pending)
            return 1;
        sleep_us(1000);
    }
    return 0;
}

/* Readings are turned into dose using the time between them */
static void test_consumer_accumulates_dose(void)
{
    SharedData shared;
    shared_setup(&shared);

    pthread_t tid;
    CHECK(pthread_create(&tid, NULL, processing_thread_func, &shared) == 0);

    /* First reading counts for one nominal interval */
    CHECK(produce(&shared, 100.0, 1000.0));
    double expected = dose_add(0.0, 100.0, SAMPLE_INTERVAL_S);

    /* A late reading counts for the measured 1.5 s gap */
    CHECK(produce(&shared, 100.0, 1001.5));
    expected = dose_add(expected, 100.0, 1.5);

    /*
     * A quiet reading adds nothing.  The time left still counts the
     * 100 dB from a second ago, the loudest reading of the last 30 s.
     */
    CHECK(produce(&shared, 60.0, 1002.5));

    pthread_mutex_lock(&shared.lock);
    double dose = shared.dose;
    double time_left = shared.time_left;
    pthread_mutex_unlock(&shared.lock);

    CHECK_NEAR(dose, expected, 1e-9);
    CHECK_NEAR(time_left, dose_seconds_left(dose, 100.0), 1e-6);

    /* Once the loud readings are 30 s old, only the quiet one counts */
    CHECK(produce(&shared, 60.0, 1032.5));
    pthread_mutex_lock(&shared.lock);
    time_left = shared.time_left;
    pthread_mutex_unlock(&shared.lock);
    CHECK(isinf(time_left));

    /* A loud reading after that predicts the time left at that level */
    CHECK(produce(&shared, 94.0, 1003.5));
    pthread_mutex_lock(&shared.lock);
    double dose2 = shared.dose;
    time_left = shared.time_left;
    pthread_mutex_unlock(&shared.lock);
    CHECK_NEAR(time_left, dose_seconds_left(dose2, 94.0), 1e-9);

    shared_stop(&shared, 0);
    CHECK(pthread_join(tid, NULL) == 0);
    shared_destroy(&shared);
}

/* A consumer waiting for its first sample still stops when asked */
static void test_consumer_stops_while_waiting(void)
{
    SharedData shared;
    shared_setup(&shared);

    pthread_t tid;
    CHECK(pthread_create(&tid, NULL, processing_thread_func, &shared) == 0);
    sleep_us(20000);

    double before = monotonic_seconds();
    shared_stop(&shared, 0);
    CHECK(pthread_join(tid, NULL) == 0);
    CHECK(monotonic_seconds() - before < 0.5);
    CHECK(shared.dose == 0.0);

    shared_destroy(&shared);
}

/*
 * The simulated producer and the consumer together: readings arrive and
 * the dose grows only for loud levels, and a shutdown request ends both
 * threads at once even though the producer sleeps a second per sample.
 */
static void test_simulation_pipeline_stops_promptly(void)
{
    SharedData shared;
    shared_setup(&shared);

    pthread_t audio_tid, proc_tid;
    CHECK(pthread_create(&audio_tid, NULL, audio_thread_func, &shared) == 0);
    CHECK(pthread_create(&proc_tid, NULL, processing_thread_func, &shared) == 0);

    /* The first simulated reading is written straight away */
    double started = monotonic_seconds();
    unsigned long readings = 0;
    double sample_time = 0.0;
    float db = 0.0f;
    for (int i = 0; i < 2000 && readings == 0; i++) {
        sleep_us(1000);
        pthread_mutex_lock(&shared.lock);
        readings    = shared.readings;
        sample_time = shared.sample_time;
        db          = shared.db;
        pthread_mutex_unlock(&shared.lock);
    }
    CHECK(readings >= 1);
    /* The producer stamps each reading with the current monotonic time */
    CHECK(sample_time >= started - 0.5 && sample_time <= monotonic_seconds());
    CHECK(db >= 55.0f && db <= 105.0f);

    double before = monotonic_seconds();
    shared_stop(&shared, 0);
    CHECK(pthread_join(audio_tid, NULL) == 0);
    CHECK(pthread_join(proc_tid, NULL) == 0);
    CHECK(monotonic_seconds() - before < 0.5);
    CHECK(shared.failed == 0);

    shared_destroy(&shared);
}

/* shared_init starts with no limit in sight and nothing measured */
static void test_init_state(void)
{
    SharedData shared;
    CHECK(shared_init(&shared) == 0);
    CHECK(shared.running == 1);
    CHECK(shared.readings == 0);
    CHECK(shared.dose == 0.0);
    CHECK(isinf(shared.time_left));
    shared_destroy(&shared);
}

/* Publishing after shutdown has started writes nothing */
static void test_publish_after_stop(void)
{
    SharedData shared;
    CHECK(shared_init(&shared) == 0);
    shared_stop(&shared, 0);
    CHECK(shared_publish(&shared, 90.0f, 5.0) == 0);
    CHECK(shared.readings == 0);
    CHECK(shared.updated == 0);
    CHECK(shared.failed == 0);
    shared_stop(&shared, 1);
    CHECK(shared.failed == 1);
    shared_destroy(&shared);
}

/* The snapshot only reports a reading once the consumer has used it */
static void test_snapshot_waits_for_consumer(void)
{
    SharedData shared;
    CHECK(shared_init(&shared) == 0);

    SharedSnapshot snap;
    shared_snapshot(&shared, &snap);
    CHECK(snap.processed == 0);
    CHECK(isinf(snap.time_left));

    /* Written by the producer but not yet consumed: still nothing to show */
    CHECK(shared_publish(&shared, 100.0f, 10.0) == 1);
    shared_snapshot(&shared, &snap);
    CHECK(snap.processed == 0);

    pthread_t tid;
    CHECK(pthread_create(&tid, NULL, processing_thread_func, &shared) == 0);
    for (int i = 0; i < 2000; i++) {          /* up to about 2 seconds */
        shared_snapshot(&shared, &snap);
        if (snap.processed > 0)
            break;
        sleep_us(1000);
    }
    CHECK(snap.processed == 1);
    CHECK_NEAR(snap.db, 100.0, 1e-6);
    CHECK_NEAR(snap.sample_time, 10.0, 1e-9);
    CHECK(snap.dose > 0.0);
    CHECK_NEAR(snap.time_left, dose_seconds_left(snap.dose, 100.0), 1e-9);

    shared_stop(&shared, 0);
    CHECK(pthread_join(tid, NULL) == 0);
    shared_destroy(&shared);
}

/* wait_while_running sleeps the full time when nobody stops it */
static void test_wait_while_running_times_out(void)
{
    SharedData shared;
    shared_setup(&shared);

    double before = monotonic_seconds();
    double cpu_before = thread_cpu_seconds();
    CHECK(wait_while_running(&shared, 200000) == 1);
    double cpu = thread_cpu_seconds() - cpu_before;
    double waited = monotonic_seconds() - before;
    CHECK(waited >= 0.19 && waited < 1.0);

    /*
     * The wait must sleep, not spin.  If the condition variable ran on a
     * different clock from the deadline (the bug shared_init's
     * pthread_condattr_setclock prevents), each timed wait would return
     * at once and this loop would burn the whole 200 ms of CPU.
     */
    CHECK(cpu < 0.02);
    if (cpu >= 0.02)
        fprintf(stderr, "  wait_while_running used %.3f s of CPU in %.3f s\n", cpu, waited);

    shared_destroy(&shared);
}

/*
 * The display loop's wait ends as soon as a reading is processed, not
 * when a raw sample arrives, and otherwise runs to its timeout.
 */
static void test_wait_for_result(void)
{
    SharedData shared;
    shared_setup(&shared);
    pthread_t consumer;
    CHECK(pthread_create(&consumer, NULL, processing_thread_func, &shared) == 0);

    /* Nothing processed: waits the whole 200 ms */
    double start = monotonic_seconds();
    CHECK(wait_for_result(&shared, 0, 200000) == 1);
    double waited = monotonic_seconds() - start;
    CHECK(waited >= 0.19);

    /* One reading processed: a 5 s wait for it ends within a second */
    CHECK(produce(&shared, 90.0, monotonic_seconds()) == 1);
    start = monotonic_seconds();
    CHECK(wait_for_result(&shared, 0, 5000000) == 1);
    CHECK(monotonic_seconds() - start < 1.0);

    /* Already past `seen`: returns at once */
    start = monotonic_seconds();
    CHECK(wait_for_result(&shared, 7, 5000000) == 1);
    CHECK(monotonic_seconds() - start < 1.0);

    /* A shutdown ends the wait and reports it */
    shared_stop(&shared, 0);
    CHECK(wait_for_result(&shared, 1, 5000000) == 0);

    pthread_join(consumer, NULL);
    shared_destroy(&shared);
}

/* Publishes one result 100 ms after it starts, as the consumer would */
static void *publish_later(void *arg)
{
    SharedData *shared = arg;
    sleep_us(100000);
    pthread_mutex_lock(&shared->lock);
    shared_publish_result(shared, 90.0f, monotonic_seconds(), 1.0, 7200.0);
    pthread_mutex_unlock(&shared->lock);
    return NULL;
}

/*
 * A result published while the display loop is already waiting wakes it
 * at once: the wait ends when the broadcast arrives, not when its 5 s
 * timeout runs out.  The result comes from another thread after the wait
 * has begun, so the wait cannot return on its condition alone.
 */
static void test_result_wakes_waiter(void)
{
    SharedData shared;
    shared_setup(&shared);
    pthread_t publisher;

    /* Timed from before the publisher starts its 100 ms sleep */
    double start = monotonic_seconds();
    CHECK(pthread_create(&publisher, NULL, publish_later, &shared) == 0);
    CHECK(wait_for_result(&shared, 0, 5000000) == 1);
    double waited = monotonic_seconds() - start;
    CHECK(waited >= 0.095);
    CHECK(waited < 0.5);

    pthread_mutex_lock(&shared.lock);
    CHECK(shared.processed == 1);
    pthread_mutex_unlock(&shared.lock);

    pthread_join(publisher, NULL);
    shared_destroy(&shared);
}

int main(void)
{
    test_consumer_accumulates_dose();
    test_consumer_stops_while_waiting();
    test_simulation_pipeline_stops_promptly();
    test_wait_while_running_times_out();
    test_init_state();
    test_publish_after_stop();
    test_snapshot_waits_for_consumer();
    test_wait_for_result();
    test_result_wakes_waiter();
    return check_report("test_pipeline");
}
