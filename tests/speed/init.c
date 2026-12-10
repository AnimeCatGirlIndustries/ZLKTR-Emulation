/*
 * The speed probe's init: writes one well-formed frame to the mixer's and each jog's node, as
 * the deck program would (so their links run at the rate an accepted frame allows, not the
 * slower one of the driver's zeros), then times a fixed loop on one processor three times and
 * says each on the console, then waits. Built static for the deck's processor
 * (tests/speed/run.sh) and booted as the only program of an initramfs.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <time.h>
#include <unistd.h>

static long now_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

/* CRC-16/X-25, as the links' check */
static uint16_t crc(const uint8_t *b, size_t n)
{
    uint16_t c = 0xffff;

    while (n--) {
        c ^= *b++;
        for (int i = 0; i < 8; i++) {
            c = (c & 1) ? (c >> 1) ^ 0x8408 : c >> 1;
        }
    }
    return c ^ 0xffff;
}

/* A frame of zeros with its check, held on the node */
static void stand(const char *node, size_t length, size_t checked)
{
    uint8_t frame[256] = { 0 };
    uint16_t c = crc(frame, checked);
    int fd = open(node, O_WRONLY);

    frame[checked] = c >> 8;
    frame[checked + 1] = c & 0xff;
    if (fd < 0 || write(fd, frame, length) != (ssize_t)length) {
        printf("speed: %s not written\n", node);
    }
    /* left open: the driver keeps sending what was last written while a writer has it */
}

int main(void)
{
    volatile unsigned long sink = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    printf("speed: started at %ld ms\n", now_ms());
    stand("/dev/mcu-mixer", 96, 92);
    stand("/dev/mcu-jog-l", 148, 144);
    stand("/dev/mcu-jog-r", 148, 144);
    sleep(2);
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
