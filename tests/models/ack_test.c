/*
 * Host tests of the acknowledgement between a guest and what drives the machine
 * (machine/ack.c): docs/interface.md, "Over the monitor".
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "ack.h"
#include "check.h"

static void both_read_0_until_something_is_asked(void)
{
    Ack a = { .asked = 7, .done = 5 };

    ack_reset(&a);
    CHECK(ack_read(&a, ACK_ASKED) == 0);
    CHECK(ack_read(&a, ACK_DONE) == 0);
    CHECK(!ack_done(&a, 1));
    CHECK(ack_read(&a, ACK_DONE) == 0);
}

static void a_request_is_done_when_the_outside_says_so(void)
{
    Ack a = { 0 };

    ack_write(&a, ACK_ASKED, 1);
    CHECK(ack_read(&a, ACK_ASKED) == 1);
    CHECK(ack_read(&a, ACK_DONE) == 0);
    CHECK(ack_done(&a, 1));
    CHECK(ack_read(&a, ACK_DONE) == 1);
}

static void several_requests_are_acknowledged_one_by_one_or_together(void)
{
    Ack a = { 0 };

    for (uint32_t n = 1; n <= 4; n++) {
        ack_write(&a, ACK_ASKED, n);
    }
    CHECK(ack_done(&a, 1));
    CHECK(ack_read(&a, ACK_DONE) == 1);
    CHECK(ack_done(&a, 4));
    CHECK(ack_read(&a, ACK_DONE) == 4);
    /* said again: no harm; taken back: refused */
    CHECK(ack_done(&a, 4));
    CHECK(!ack_done(&a, 3));
    CHECK(ack_read(&a, ACK_DONE) == 4);
}

static void only_the_next_number_can_be_asked(void)
{
    Ack a = { 0 };

    ack_write(&a, ACK_ASKED, 1);
    ack_write(&a, ACK_ASKED, 1);
    ack_write(&a, ACK_ASKED, 0);
    ack_write(&a, ACK_ASKED, 3);
    CHECK(ack_read(&a, ACK_ASKED) == 1);
    ack_write(&a, ACK_ASKED, 2);
    CHECK(ack_read(&a, ACK_ASKED) == 2);
}

static void the_guest_cannot_acknowledge_itself(void)
{
    Ack a = { 0 };

    ack_write(&a, ACK_ASKED, 1);
    ack_write(&a, ACK_DONE, 1);
    CHECK(ack_read(&a, ACK_DONE) == 0);
    ack_write(&a, 8, 1);
    CHECK(ack_read(&a, 8) == 0);
    /* the next number, written elsewhere, asks nothing */
    ack_write(&a, ACK_DONE, 2);
    ack_write(&a, 8, 2);
    CHECK(ack_read(&a, ACK_ASKED) == 1 && ack_read(&a, ACK_DONE) == 0);
}

static void no_number_after_the_last(void)
{
    Ack a = { .asked = UINT32_MAX, .done = UINT32_MAX };

    ack_write(&a, ACK_ASKED, 0);
    CHECK(ack_read(&a, ACK_ASKED) == UINT32_MAX);
}

static void an_answer_from_before_a_reset_acknowledges_nothing_after_it(void)
{
    Ack a = { 0 };

    ack_write(&a, ACK_ASKED, 1);
    ack_write(&a, ACK_ASKED, 2);
    ack_reset(&a);
    CHECK(!ack_done(&a, 2));
    ack_write(&a, ACK_ASKED, 1);
    CHECK(!ack_done(&a, 2));
    CHECK(ack_read(&a, ACK_DONE) == 0);
    CHECK(ack_done(&a, 1));
}

int main(void)
{
    RUN(both_read_0_until_something_is_asked);
    RUN(a_request_is_done_when_the_outside_says_so);
    RUN(several_requests_are_acknowledged_one_by_one_or_together);
    RUN(only_the_next_number_can_be_asked);
    RUN(the_guest_cannot_acknowledge_itself);
    RUN(no_number_after_the_last);
    RUN(an_answer_from_before_a_reset_acknowledges_nothing_after_it);
    return check_report("ack");
}
