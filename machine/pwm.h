/*
 * An i.MX pulse-width modulator (PWM), as the deck's backlight uses the first of the four:
 * a loader enables it with a period and a sample, and a kernel reads them back to find the
 * backlight on and at what level, then sets its own.
 *
 * This is the modulator's registers alone, with no QEMU in it and no time: no waveform. A
 * sample written is the one in use at once, so the sample FIFO is never seen holding one.
 *
 * What does more than hold a value:
 *   - PWMCR's software reset (bit 3): done inside the write, the bit reads clear, every
 *     register at its reset value (the kernel polls it, five times);
 *   - PWMSAR: a write gives the sample; a read gives the sample in use;
 *   - PWMSR: the FIFO reads empty (its count 0, its empty flag set); the three event flags
 *     clear by writing ones and are never set here.
 * The counter, PWMCNR, reads zero: nothing counts. Counted: see PwmCount.
 *
 * Sources: the kernel's driver (drivers/pwm/pwm-imx27.c) and the loader's (xz-uboot,
 * drivers/pwm/pwm-imx.c), with the reset values of the reference manual's PWM chapter as
 * the kernel driver's comments give them (PWMPR 0xfffe; the status register's empty flag).
 * Assumed: every other reset value is zero; the sample is taken at once.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_PWM_H
#define HW_ARM_XDJ_XZ_PWM_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    PWM_REGION = 0x4000,
    PWM_CR = 0x00,
    PWM_SR = 0x04,
    PWM_IR = 0x08,
    PWM_SAR = 0x0c,
    PWM_PR = 0x10,
    PWM_CNR = 0x14,
};

#define PWM_CR_EN (1u << 0)
#define PWM_CR_SWR (1u << 3)
#define PWM_CR_STORED 0x0fffffffu
#define PWM_SR_FIFO_EMPTY (1u << 3)
#define PWM_SR_EVENTS ((1u << 4) | (1u << 5) | (1u << 6))
#define PWM_IR_STORED 0x7u
#define PWM_PR_RESET 0xfffeu

typedef enum {
    PWM_COUNT_SAMPLES,          /* samples written */
    PWM_COUNT_SOFT_RESETS,
    PWM_COUNT_COUNTER_READS,    /* reads of the counter, which does not count */
    PWM_COUNT_NO_REGISTER,      /* an address that is no register: reads zero, a write dropped */
    PWM_COUNT_KINDS,
} PwmCount;

extern const char *const pwm_count_name[PWM_COUNT_KINDS];

typedef struct Pwm {
    uint32_t cr;
    uint32_t sr;
    uint32_t ir;
    uint32_t sample;
    uint32_t period;
    uint32_t count[PWM_COUNT_KINDS];
} Pwm;

void pwm_reset(Pwm *s);
uint32_t pwm_read(Pwm *s, uint32_t offset);
void pwm_write(Pwm *s, uint32_t offset, uint32_t value);
/* Whether the output runs, and how much of each period it is high, in thousandths: the
 * sample over the period's length (the period register plus two counts), as the kernel's
 * driver takes them. Zero when it does not run. */
bool pwm_enabled(const Pwm *s);
uint32_t pwm_duty_permille(const Pwm *s);

#endif
