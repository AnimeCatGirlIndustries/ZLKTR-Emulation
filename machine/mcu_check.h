/*
 * The check that ends every frame on the microcontrollers' links, with no QEMU in it: a
 * CRC-16/X-25 over the bytes before it, stored high byte first, then two zero bytes
 * (xz-linux, xz/docs/mculink/spec/README.md, the frame and the check). The link driver drops
 * a reply that fails it; a model that acts on a reply's content acts only on one that
 * passes, as the driver does.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_MCU_CHECK_H
#define HW_ARM_XDJ_XZ_MCU_CHECK_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#else
#include "qemu/osdep.h"
#endif

/* CRC-16/X-25: reflected 0x1021, initial and final 0xffff */
uint16_t mcu_check_crc(const uint8_t *bytes, size_t n);
/* Whether a whole frame of `length` bytes carries a good check: its last four bytes the
 * check over those before them, high byte first, and two more. */
bool mcu_check_frame(const uint8_t *frame, uint32_t length);

#endif
