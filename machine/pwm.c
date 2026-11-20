/*
 * An i.MX pulse-width modulator, its registers: pwm.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "pwm.h"

const char *const pwm_count_name[PWM_COUNT_KINDS] = {
    [PWM_COUNT_SAMPLES] = "samples",
    [PWM_COUNT_SOFT_RESETS] = "soft-resets",
    [PWM_COUNT_COUNTER_READS] = "counter-reads",
    [PWM_COUNT_NO_REGISTER] = "no-register",
};

static void pwm_reset_registers(Pwm *s)
{
    s->cr = 0;
    s->sr = PWM_SR_FIFO_EMPTY;
    s->ir = 0;
    s->sample = 0;
    s->period = PWM_PR_RESET;
}

void pwm_reset(Pwm *s)
{
    pwm_reset_registers(s);
}

uint32_t pwm_read(Pwm *s, uint32_t offset)
{
    switch (offset & ~3u) {
    case PWM_CR:
        return s->cr;
    case PWM_SR:
        return s->sr;
    case PWM_IR:
        return s->ir;
    case PWM_SAR:
        return s->sample;
    case PWM_PR:
        return s->period;
    case PWM_CNR:
        s->count[PWM_COUNT_COUNTER_READS]++;
        return 0;
    default:
        s->count[PWM_COUNT_NO_REGISTER]++;
        return 0;
    }
}

void pwm_write(Pwm *s, uint32_t offset, uint32_t value)
{
    switch (offset & ~3u) {
    case PWM_CR:
        if (value & PWM_CR_SWR) {
            pwm_reset_registers(s);
            s->count[PWM_COUNT_SOFT_RESETS]++;
            return;
        }
        s->cr = value & PWM_CR_STORED;
        break;
    case PWM_SR:
        s->sr &= ~(value & PWM_SR_EVENTS);
        break;
    case PWM_IR:
        s->ir = value & PWM_IR_STORED;
        break;
    case PWM_SAR:
        s->sample = value & 0xffff;
        s->count[PWM_COUNT_SAMPLES]++;
        break;
    case PWM_PR:
        s->period = value & 0xffff;
        break;
    case PWM_CNR:
        /* read-only */
        break;
    default:
        s->count[PWM_COUNT_NO_REGISTER]++;
        break;
    }
}

bool pwm_enabled(const Pwm *s)
{
    return s->cr & PWM_CR_EN;
}

uint32_t pwm_duty_permille(const Pwm *s)
{
    uint64_t length = (uint64_t)s->period + 2;

    if (!pwm_enabled(s)) {
        return 0;
    }
    return s->sample >= length ? 1000 : (uint32_t)((uint64_t)s->sample * 1000 / length);
}
