/*
 * Host tests of the boot host on the machine's network (machine/boothost.c): a loader of ours
 * is told the boot server and given no address; nobody else is answered.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "boothost.h"
#include "check.h"

static const uint8_t host_mac[6] = { 0x52, 0x54, 0x00, 0x00, 0x00, 0x43 };
static const uint8_t host_ip[4] = { 10, 0, 2, 3 };
static const uint8_t server[4] = { 10, 0, 2, 2 };
static const uint8_t client[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };

/* A client's DHCP broadcast as U-Boot sends it: no address anywhere, its options in order. */
static size_t question(uint8_t *frame, uint8_t type, const char *class, uint8_t op, uint16_t port)
{
    uint8_t *ip = frame + 14, *udp = ip + 20, *bootp = udp + 8, *o;
    size_t n;

    memset(frame, 0, 600);
    memset(frame, 0xff, 6);
    memcpy(frame + 6, client, 6);
    frame[12] = 0x08;
    ip[0] = 0x45;
    ip[9] = 17;
    memset(ip + 16, 0xff, 4);
    udp[1] = 68;
    udp[2] = port >> 8;
    udp[3] = port & 0xff;
    bootp[0] = op;
    bootp[1] = 1;
    bootp[2] = 6;
    bootp[4] = 0x12; bootp[5] = 0x34; bootp[6] = 0xab; bootp[7] = 0xcd;
    memcpy(bootp + 28, client, 6);
    bootp[236] = 99; bootp[237] = 130; bootp[238] = 83; bootp[239] = 99;
    o = bootp + 240;
    *o++ = 53; *o++ = 1; *o++ = type;
    *o++ = 0;                                   /* a pad between options */
    *o++ = 57; *o++ = 2; *o++ = 2; *o++ = 64;
    if (class) {
        *o++ = 60; *o++ = (uint8_t)strlen(class);
        memcpy(o, class, strlen(class));
        o += strlen(class);
    }
    *o++ = 255;
    n = (size_t)(o - bootp);
    udp[4] = (uint8_t)((n + 8) >> 8);
    udp[5] = (uint8_t)((n + 8) & 0xff);
    return (size_t)(o - frame);
}

static void a_loader_of_ours_is_told_the_server_and_given_no_address(void)
{
    uint8_t frame[600], answer[BOOTHOST_ANSWER];
    const uint8_t *ip = answer + 14, *udp = ip + 20, *bootp = udp + 8;
    static const uint8_t none[4];
    size_t n = question(frame, 1, BOOTHOST_CLASS, 1, 67);
    uint32_t sum = 0;

    CHECK(boothost_answer(frame, n, host_mac, host_ip, server, answer));
    /* broadcast from the host, UDP 67 to 68, a whole BOOTP message */
    CHECK(answer[0] == 0xff && answer[5] == 0xff && !memcmp(answer + 6, host_mac, 6));
    CHECK(answer[12] == 0x08 && answer[13] == 0x00 && ip[9] == 17);
    CHECK(!memcmp(ip + 12, host_ip, 4) && ip[16] == 255 && ip[19] == 255);
    CHECK((ip[2] << 8 | ip[3]) == BOOTHOST_ANSWER - 14 && (udp[4] << 8 | udp[5]) == 308);
    for (int i = 0; i < 20; i += 2) {
        sum += (uint32_t)(ip[i] << 8 | ip[i + 1]);
    }
    CHECK(((sum & 0xffff) + (sum >> 16)) == 0xffff);
    CHECK(udp[0] == 0 && udp[1] == 67 && udp[2] == 0 && udp[3] == 68);
    /* what the loader checks: a reply, its transaction, its hardware address */
    CHECK(bootp[0] == 2 && bootp[1] == 1 && bootp[2] == 6);
    CHECK(bootp[4] == 0x12 && bootp[5] == 0x34 && bootp[6] == 0xab && bootp[7] == 0xcd);
    CHECK(!memcmp(bootp + 28, client, 6));
    /* no address given marks a boot server's answer; the server is in the next-server field */
    CHECK(!memcmp(bootp + 12, none, 4) && !memcmp(bootp + 16, none, 4) && !memcmp(bootp + 24, none, 4));
    CHECK(!memcmp(bootp + 20, server, 4));
    CHECK(bootp[240] == 53 && bootp[242] == 2);

    /* a request is acknowledged */
    n = question(frame, 3, BOOTHOST_CLASS, 1, 67);
    CHECK(boothost_answer(frame, n, host_mac, host_ip, server, answer) && bootp[242] == 5);
}

static void nobody_else_is_answered(void)
{
    uint8_t frame[600], answer[BOOTHOST_ANSWER], before[BOOTHOST_ANSWER];
    size_t n;

    memset(answer, 0x5a, sizeof(answer));
    memcpy(before, answer, sizeof(before));
    /* another U-Boot, a PXE client, a client with no class, a class that only begins as ours */
    n = question(frame, 1, "U-Boot.armv7", 1, 67);
    CHECK(!boothost_answer(frame, n, host_mac, host_ip, server, answer));
    n = question(frame, 1, "PXEClient", 1, 67);
    CHECK(!boothost_answer(frame, n, host_mac, host_ip, server, answer));
    n = question(frame, 1, NULL, 1, 67);
    CHECK(!boothost_answer(frame, n, host_mac, host_ip, server, answer));
    n = question(frame, 1, BOOTHOST_CLASS "x", 1, 67);
    CHECK(!boothost_answer(frame, n, host_mac, host_ip, server, answer));
    /* a server's reply, a release, another port, another protocol, a frame cut short */
    n = question(frame, 1, BOOTHOST_CLASS, 2, 67);
    CHECK(!boothost_answer(frame, n, host_mac, host_ip, server, answer));
    n = question(frame, 7, BOOTHOST_CLASS, 1, 67);
    CHECK(!boothost_answer(frame, n, host_mac, host_ip, server, answer));
    n = question(frame, 1, BOOTHOST_CLASS, 1, 69);
    CHECK(!boothost_answer(frame, n, host_mac, host_ip, server, answer));
    n = question(frame, 1, BOOTHOST_CLASS, 1, 67);
    frame[12] = 0x86; frame[13] = 0xdd;
    CHECK(!boothost_answer(frame, n, host_mac, host_ip, server, answer));
    n = question(frame, 1, BOOTHOST_CLASS, 1, 67);
    CHECK(!boothost_answer(frame, n - 6, host_mac, host_ip, server, answer));
    CHECK(!boothost_answer(frame, 20, host_mac, host_ip, server, answer));
    /* nothing was written for any of them */
    CHECK(!memcmp(answer, before, sizeof(answer)));
}

int main(void)
{
    RUN(a_loader_of_ours_is_told_the_server_and_given_no_address);
    RUN(nobody_else_is_answered);
    return check_report("boothost");
}
