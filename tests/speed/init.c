/*
 * The speed probe's init: times a fixed loop on one processor, three times, and says each on
 * the console, then waits. Built static for the deck's processor (tests/speed/run.sh) and
 * booted as the only program of an initramfs, so what slows it is the machine, not a program.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <time.h>
#include <unistd.h>

static long now_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

int main(void)
{
    volatile unsigned long sink = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("speed: started at %ld ms\n", now_ms());
    for (int run = 0; run < 3; run++) {
        long start = now_ms();

        for (unsigned long i = 0; i < 100000000UL; i++) {
            sink += i;
        }
        printf("speed: loop %ld ms\n", now_ms() - start);
    }
    printf("speed: done\n");
    for (;;) {
        pause();
    }
}
