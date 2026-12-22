/*
 * A boot host on the machine's network, with no QEMU in it: the answer that tells a boot
 * loader of ours where its boot server is.
 *
 * On a unit's network the loader takes its lease from the network's DHCP server and its boot
 * server from a second answer to the same broadcast, a proxyDHCP answer: a BOOTP reply that
 * gives no address (yiaddr zero) and names the server (siaddr). The host that serves the image
 * makes it (zlktr-services' `xs serve`), so the network's DHCP server knows nothing of either.
 * This is that host's part on the emulated network: QEMU's user network is the DHCP server and
 * the file server, and this answers a loader's broadcast with the file server's address.
 *
 * Only a client whose vendor class (option 60) is BOOTHOST_CLASS is answered, a discovery by
 * an offer and a request by an acknowledgement; any other frame is no question.
 *
 * This is no part of the deck: it stands for the development host on the unit's network.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_BOOTHOST_H
#define HW_ARM_XDJ_XZ_BOOTHOST_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

/* what a loader of ours sends as its vendor class */
#define BOOTHOST_CLASS "zlktr.loader"

enum {
    /* an answer's length: the Ethernet, IP and UDP headers and a BOOTP message of its
     * shortest length (RFC 951: 300 bytes) */
    BOOTHOST_ANSWER = 14 + 20 + 8 + 300,
};

/* The answer to `frame` (a whole Ethernet frame the guest sent), written to `answer`
 * (BOOTHOST_ANSWER bytes) as a frame from `host` (its Ethernet and IPv4 address) naming
 * `server` as the boot server. False, and nothing written, when the frame is no question of a
 * loader of ours. */
bool boothost_answer(const uint8_t *frame, size_t length, const uint8_t host_mac[6],
                     const uint8_t host_ip[4], const uint8_t server[4],
                     uint8_t answer[BOOTHOST_ANSWER]);

#endif
