/*
 * A boot host on the machine's network: boothost.h says what it is.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "boothost.h"

enum {
    ETHERNET = 14,
    BOOTP_FIXED = 236,          /* a BOOTP message before its cookie */
    PORT_SERVER = 67,
    PORT_CLIENT = 68,
    OPTION_PAD = 0,
    OPTION_TYPE = 53,
    OPTION_SERVER = 54,
    OPTION_CLASS = 60,
    OPTION_END = 255,
    TYPE_DISCOVER = 1,
    TYPE_OFFER = 2,
    TYPE_REQUEST = 3,
    TYPE_ACK = 5,
};

static const uint8_t cookie[4] = { 99, 130, 83, 99 };

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

/* The message type of a loader of ours, or 0: the options hold our class and a type. */
static uint8_t asked(const uint8_t *options, size_t n)
{
    size_t at = 0;
    uint8_t type = 0;
    bool ours = false;

    while (at < n && options[at] != OPTION_END) {
        size_t size;

        if (options[at] == OPTION_PAD) {
            at++;
            continue;
        }
        if (at + 1 >= n || at + 2 + options[at + 1] > n) {
            return 0;
        }
        size = options[at + 1];
        if (options[at] == OPTION_TYPE && size == 1) {
            type = options[at + 2];
        } else if (options[at] == OPTION_CLASS) {
            ours = size == sizeof(BOOTHOST_CLASS) - 1 && !memcmp(options + at + 2, BOOTHOST_CLASS, size);
        }
        at += 2 + size;
    }
    return ours && (type == TYPE_DISCOVER || type == TYPE_REQUEST) ? type : 0;
}

static uint16_t ip_checksum(const uint8_t *header, size_t n)
{
    uint32_t sum = 0;

    for (size_t i = 0; i + 1 < n; i += 2) {
        sum += be16(header + i);
    }
    while (sum >> 16) {
        sum = (sum & 0xffff) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

bool boothost_answer(const uint8_t *frame, size_t length, const uint8_t host_mac[6],
                     const uint8_t host_ip[4], const uint8_t server[4],
                     uint8_t answer[BOOTHOST_ANSWER])
{
    const uint8_t *ip, *udp, *bootp;
    size_t ip_header, bootp_length;
    uint8_t type, *out, *message;
    uint16_t sum;

    /* IPv4 in Ethernet, UDP, to the DHCP server's port */
    if (length < ETHERNET + 20 || be16(frame + 12) != 0x0800) {
        return false;
    }
    ip = frame + ETHERNET;
    ip_header = (size_t)(ip[0] & 0x0f) * 4;
    if ((ip[0] >> 4) != 4 || ip_header < 20 || ip[9] != 17 || length < ETHERNET + ip_header + 8) {
        return false;
    }
    udp = ip + ip_header;
    if (be16(udp + 2) != PORT_SERVER || be16(udp + 4) < 8) {
        return false;
    }
    bootp = udp + 8;
    bootp_length = be16(udp + 4) - 8;
    if (bootp_length > length - (size_t)(bootp - frame) || bootp_length < BOOTP_FIXED + sizeof(cookie)) {
        return false;
    }
    /* a request, of an Ethernet client, with DHCP's options */
    if (bootp[0] != 1 || bootp[1] != 1 || bootp[2] != 6 || memcmp(bootp + BOOTP_FIXED, cookie, sizeof(cookie))) {
        return false;
    }
    type = asked(bootp + BOOTP_FIXED + sizeof(cookie), bootp_length - BOOTP_FIXED - sizeof(cookie));
    if (!type) {
        return false;
    }

    memset(answer, 0, BOOTHOST_ANSWER);
    /* Ethernet: broadcast, as the client has no address yet */
    memset(answer, 0xff, 6);
    memcpy(answer + 6, host_mac, 6);
    answer[12] = 0x08;
    /* IPv4: from the host to the broadcast address */
    out = answer + ETHERNET;
    out[0] = 0x45;
    out[2] = (BOOTHOST_ANSWER - ETHERNET) >> 8;
    out[3] = (BOOTHOST_ANSWER - ETHERNET) & 0xff;
    out[8] = 64;
    out[9] = 17;
    memcpy(out + 12, host_ip, 4);
    memset(out + 16, 0xff, 4);
    sum = ip_checksum(out, 20);
    out[10] = sum >> 8;
    out[11] = sum & 0xff;
    /* UDP: server's port to client's, no checksum */
    out += 20;
    out[1] = PORT_SERVER;
    out[3] = PORT_CLIENT;
    out[4] = (BOOTHOST_ANSWER - ETHERNET - 20) >> 8;
    out[5] = (BOOTHOST_ANSWER - ETHERNET - 20) & 0xff;
    /* BOOTP: a reply to that transaction and that client, no address given, the server named */
    message = out + 8;
    message[0] = 2;
    message[1] = 1;
    message[2] = 6;
    memcpy(message + 4, bootp + 4, 4);
    memcpy(message + 20, server, 4);
    memcpy(message + 28, bootp + 28, 16);
    memcpy(message + BOOTP_FIXED, cookie, sizeof(cookie));
    out = message + BOOTP_FIXED + sizeof(cookie);
    *out++ = OPTION_TYPE;
    *out++ = 1;
    *out++ = type == TYPE_DISCOVER ? TYPE_OFFER : TYPE_ACK;
    *out++ = OPTION_SERVER;
    *out++ = 4;
    memcpy(out, host_ip, 4);
    out += 4;
    *out++ = OPTION_CLASS;
    *out++ = sizeof(BOOTHOST_CLASS) - 1;
    memcpy(out, BOOTHOST_CLASS, sizeof(BOOTHOST_CLASS) - 1);
    out += sizeof(BOOTHOST_CLASS) - 1;
    *out = OPTION_END;
    return true;
}
