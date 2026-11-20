/*
 * Host tests of the pulse-width modulator's registers (machine/pwm.c): the backlight as the
 * loader leaves it and the kernel reads it back, the kernel's own setting, the software
 * reset it polls, the sample FIFO it looks at, what is no register.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "pwm.h"
#include "check.h"

static Pwm p;

static void power_on(void)
{
    memset(&p, 0, sizeof(p));
    pwm_reset(&p);
}

static void after_reset_it_is_off(void)
{
    power_on();
    CHECK(pwm_read(&p, PWM_CR) == 0 && pwm_read(&p, PWM_PR) == 0xfffe && pwm_read(&p, PWM_SAR) == 0);
    CHECK(pwm_read(&p, PWM_SR) == PWM_SR_FIFO_EMPTY && pwm_read(&p, PWM_IR) == 0);
    CHECK(!pwm_enabled(&p) && pwm_duty_permille(&p) == 0);
}

/* The loader: off, a period of 1318 counts and a sample of 845, then on. The kernel then
 * reads the enable bit, the period and the sample: the backlight found on at its level. */
static void the_loaders_backlight_is_read_back(void)
{
    power_on();
    pwm_write(&p, PWM_CR, 0x01c20000);
    pwm_write(&p, PWM_PR, 1318);
    pwm_write(&p, PWM_SAR, 845);
    CHECK(!pwm_enabled(&p) && pwm_duty_permille(&p) == 0);
    pwm_write(&p, PWM_CR, 0x01c20001);
    CHECK(pwm_read(&p, PWM_CR) == 0x01c20001 && (pwm_read(&p, PWM_CR) & PWM_CR_EN));
    CHECK(pwm_read(&p, PWM_PR) == 1318 && pwm_read(&p, PWM_SAR) == 845);
    /* 845 of 1320 counts */
    CHECK(pwm_enabled(&p) && pwm_duty_permille(&p) == 640);
    /* the kernel's own level: sample, period, control */
    pwm_write(&p, PWM_SAR, 1320);
    pwm_write(&p, PWM_PR, 1318);
    pwm_write(&p, PWM_CR, 0x03c20001);
    CHECK(pwm_read(&p, PWM_CR) == 0x03c20001 && pwm_duty_permille(&p) == 1000);
    pwm_write(&p, PWM_SAR, 0);
    CHECK(pwm_duty_permille(&p) == 0 && pwm_enabled(&p));
    CHECK(p.count[PWM_COUNT_SAMPLES] == 3);
    /* the registers are sixteen bits wide, the control register twenty-eight */
    pwm_write(&p, PWM_PR, 0x12345678);
    pwm_write(&p, PWM_SAR, 0xabcd1234);
    pwm_write(&p, PWM_CR, 0xf3c20001);
    CHECK(pwm_read(&p, PWM_PR) == 0x5678 && pwm_read(&p, PWM_SAR) == 0x1234 && pwm_read(&p, PWM_CR) == 0x03c20001);
}

/* The kernel's software reset: the bit written, then read until clear, five times at most. */
static void the_software_reset_is_over_when_asked(void)
{
    power_on();
    pwm_write(&p, PWM_PR, 1318);
    pwm_write(&p, PWM_SAR, 845);
    pwm_write(&p, PWM_CR, 0x01c20001);
    pwm_write(&p, PWM_CR, PWM_CR_SWR);
    CHECK((pwm_read(&p, PWM_CR) & PWM_CR_SWR) == 0 && pwm_read(&p, PWM_CR) == 0);
    CHECK(pwm_read(&p, PWM_PR) == 0xfffe && pwm_read(&p, PWM_SAR) == 0 && !pwm_enabled(&p));
    CHECK(p.count[PWM_COUNT_SOFT_RESETS] == 1);
}

/* The kernel looks at the sample FIFO before each sample: never full here, always empty;
 * and at the counter, which does not count. */
static void the_fifo_reads_empty_and_the_counter_zero(void)
{
    power_on();
    pwm_write(&p, PWM_CR, 0x01c20001);
    for (int i = 0; i < 6; i++) {
        pwm_write(&p, PWM_SAR, 100 + i);
        CHECK((pwm_read(&p, PWM_SR) & 7) == 0 && (pwm_read(&p, PWM_SR) & PWM_SR_FIFO_EMPTY));
        CHECK(pwm_read(&p, PWM_SAR) == (uint32_t)(100 + i));
    }
    /* the event flags clear by ones; the empty flag is not theirs to clear */
    p.sr |= PWM_SR_EVENTS;
    pwm_write(&p, PWM_SR, (1u << 5) | PWM_SR_FIFO_EMPTY);
    CHECK(pwm_read(&p, PWM_SR) == (PWM_SR_FIFO_EMPTY | (1u << 4) | (1u << 6)));
    pwm_write(&p, PWM_SR, 0xffffffff);
    CHECK(pwm_read(&p, PWM_SR) == PWM_SR_FIFO_EMPTY);
    pwm_write(&p, PWM_IR, 0xff);
    CHECK(pwm_read(&p, PWM_IR) == 7);
    CHECK(pwm_read(&p, PWM_CNR) == 0);
    pwm_write(&p, PWM_CNR, 55);
    CHECK(pwm_read(&p, PWM_CNR) == 0 && p.count[PWM_COUNT_COUNTER_READS] == 2);
}

static void what_is_no_register_reads_zero_and_is_counted(void)
{
    power_on();
    pwm_write(&p, 0x18, 1);
    CHECK(pwm_read(&p, 0x18) == 0 && pwm_read(&p, 0x3ffc) == 0);
    CHECK(p.count[PWM_COUNT_NO_REGISTER] == 3);
    /* an address not on a word reaches the word it is in */
    pwm_write(&p, PWM_PR, 1318);
    CHECK(pwm_read(&p, PWM_PR + 3) == 1318);
}

int main(void)
{
    RUN(after_reset_it_is_off);
    RUN(the_loaders_backlight_is_read_back);
    RUN(the_software_reset_is_over_when_asked);
    RUN(the_fifo_reads_empty_and_the_counter_zero);
    RUN(what_is_no_register_reads_zero_and_is_counted);
    return check_report("pwm");
}
