/*
 * The smallest test harness the machine's host tests need: a check that reports where it
 * failed and keeps going, and a count at the end.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef XZ_TEST_CHECK_H
#define XZ_TEST_CHECK_H

#include <stdio.h>

static int check_failed;
static int check_passed;
static int check_tests;

#define CHECK(condition)                                                                \
    do {                                                                                \
        if (condition) {                                                                \
            check_passed++;                                                             \
        } else {                                                                        \
            check_failed++;                                                             \
            fprintf(stderr, "%s:%d: %s: failed: %s\n", __FILE__, __LINE__, __func__,    \
                    #condition);                                                        \
        }                                                                               \
    } while (0)

#define RUN(test)                                                                       \
    do {                                                                                \
        check_tests++;                                                                  \
        test();                                                                         \
    } while (0)

static inline int check_report(const char *name)
{
    printf("%s: %d tests, %d checks passed, %d failed\n", name, check_tests, check_passed,
           check_failed);
    return check_failed ? 1 : 0;
}

#endif
