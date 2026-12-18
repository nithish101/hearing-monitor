/*
 * check.h - A tiny test helper shared by the test programs
 *
 * Each test program calls CHECK(...) and CHECK_NEAR(...), then returns
 * check_report("name").  A failed check prints the file, line and
 * expression and the program exits with status 1, so `make test` fails.
 */

#ifndef CHECK_H
#define CHECK_H

#include <math.h>
#include <stdio.h>

static int check_failures = 0;
static int check_count    = 0;

#define CHECK(expr)                                                        \
    do {                                                                   \
        check_count++;                                                     \
        if (!(expr)) {                                                     \
            check_failures++;                                              \
            fprintf(stderr, "%s:%d: check failed: %s\n",                   \
                    __FILE__, __LINE__, #expr);                            \
        }                                                                  \
    } while (0)

#define CHECK_NEAR(actual, expected, tolerance)                            \
    do {                                                                   \
        double check_a_ = (double)(actual);                                \
        double check_e_ = (double)(expected);                              \
        check_count++;                                                     \
        if (!(fabs(check_a_ - check_e_) <= (double)(tolerance))) {         \
            check_failures++;                                              \
            fprintf(stderr, "%s:%d: %s = %.6f, expected %.6f (±%g)\n",      \
                    __FILE__, __LINE__, #actual, check_a_, check_e_,       \
                    (double)(tolerance));                                  \
        }                                                                  \
    } while (0)

static int check_report(const char *name)
{
    if (check_failures > 0) {
        fprintf(stderr, "%s: %d of %d checks failed\n",
                name, check_failures, check_count);
        return 1;
    }
    printf("%s: %d checks passed\n", name, check_count);
    return 0;
}

#endif /* CHECK_H */
