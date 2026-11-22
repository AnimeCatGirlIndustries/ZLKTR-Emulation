/*
 * The check that ends every frame on the microcontrollers' links: mcu_check.h says what.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "mcu_check.h"

uint16_t mcu_check_crc(const uint8_t *bytes, size_t n)
{
    uint16_t crc = 0xffff;

    for (size_t i = 0; i < n; i++) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0x8408) : (uint16_t)(crc >> 1);
        }
    }
    return crc ^ 0xffff;
}

bool mcu_check_frame(const uint8_t *frame, uint32_t length)
{
    uint16_t crc;

    if (length < 4) {
        return false;
    }
    crc = mcu_check_crc(frame, length - 4);
    return frame[length - 4] == (uint8_t)(crc >> 8) && frame[length - 3] == (uint8_t)crc;
}
