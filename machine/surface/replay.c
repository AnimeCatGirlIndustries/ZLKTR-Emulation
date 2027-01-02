/* SPDX-License-Identifier: MIT
 * Offline observations after complete transfers. See docs/spec/surface.md.
 * MCU instances own their state for the duration of one replay. */
#include <stdio.h>
#include <stdlib.h>
#include "erp.h"
#include "pnl.h"
#include "mxr.h"
#include "jog.h"

static Erp power;
static Pnl panel;
static Mxr mixer;
static Jog wheels[2];
static uint8_t lamps[24];
static bool have_lamps;
static int gpio = -1;

/* ERP light blocks, power-controller.md, "The lights". Keep the dim flag
 * independent of the duty count. Physical luminous intensity is unknown. */
static unsigned channel(int n, int full)
{
    return n >= full ? 255 : (n * 255 + full / 2) / full;
}

static void deck(const uint8_t *block)
{
    printf("{\"keys\":%u,\"usb\":%u,\"rgb\":[", block[49], block[51] & 1);
    for (int i = 0; i < 12; ++i, block += 4) {
        printf("%s[%u,%u,%u,%d]", i ? "," : "", channel(block[0], 30),
               channel(block[1], 30), channel(block[2], i < 4 ? 30 : 90), !!block[3]);
    }
    printf("]}");
}

/* Post-check data, mixer builder 0x1c014314 to PNL 0xc6e24. This is a
 * separate source, never the SoC's 20-byte PNL update port. */
static void indicators(void)
{
    if (!have_lamps) {
        printf("null");
        return;
    }
    printf("{\"bars\":[");
    for (int i = 0; i < 12; i += 2) {
        printf("%s%u", i ? "," : "", ((lamps[i] << 8) | lamps[i+1]) & 2047);
    }
    printf("],\"xpad\":%u,\"mic\":[%u,%u],\"fx\":%u,\"color\":%u,"
           "\"cue\":%u,\"duty\":%d,\"test\":%u,\"standby\":%u}",
           lamps[12] & 7, lamps[13] & 15, lamps[14] & 7, lamps[15], lamps[16] & 63,
           lamps[17] & 31, (lamps[21] & 128) ? 21 : 11, lamps[20], lamps[23]);
}

static void reply(const char *name, const uint8_t *data, unsigned size)
{
    static bool first;
    if (!name) {
        first = true;
        printf("{\"reply\":{");
        return;
    }
    printf("%s\"%s\":\"", first ? "" : ",", name);
    first = false;
    for (unsigned i = 0; i < size; i++) printf("%02x", data[i]);
    printf("\"");
}

static void snapshot(int64_t now, unsigned gated)
{
    printf("},\"power\":\"%s\",\"write\":%d,\"gated\":%u,"
           "\"ready\":{\"mixer\":%d,\"jog-l\":%d,\"jog-r\":%d},",
           erp_state_name[power.state], panel.write, gated,
           mxr_ready(&mixer, now), jog_ready(&wheels[0], now), jog_ready(&wheels[1], now));
    printf("\"state\":\"%s\",\"level\":%d,\"keysDuty\":%d,\"wake\":%d,\"decks\":",
           mxr_state_name[mixer.state], (mixer.last[7] >> 4) & 3,
           (power.last[105] & 128) ? 21 : 11, erp_standby_light(&power));
    if (power.have_last) {
        printf("[");
        deck(power.last);
        printf(",");
        deck(power.last + 52);
        printf("]");
    } else {
        printf("null");
    }
    printf(",\"dsp\":\"%s\",\"gpio\":", !mixer.have_last ? "unobserved" :
           mixer.state == MXR_STANDBY_DONE ? "reset" : "released");
    if (gpio < 0) printf("null");
    else printf("%d", gpio);
    printf(",\"panel\":");
    indicators();
    printf(",\"jogs\":[");
    for (int i = 0; i < 2; i++) {
        Jog *j = &wheels[i];
        if (i) printf(",");
        if (!j->have_last) {
            printf("null");
        } else {
            int ring = jog_ring(j) ? ((j->header[5] & 15) == 1 ? 1 : 2) : 0;
            printf("[%u,%d,%u]", jog_lights(j), ring, jog_backlight(j));
        }
    }
    printf("],\"ok\":[%u,%u,%u,%u,%u],\"bad\":[%u,%u,%u,%u,%u]}\n",
           power.count[ERP_COUNT_ACCEPTED], panel.accepted, mixer.accepted,
           wheels[0].accepted, wheels[1].accepted,
           power.count[ERP_COUNT_REFUSED], panel.refused, mixer.refused,
           wheels[0].refused, wheels[1].refused);
}

static void read_frame(uint8_t *data, size_t size)
{
    if (fread(data, 1, size, stdin) != size) exit(2);
}

int main(void)
{
    bool cold = getchar() == 1;
    bool cont = false;
    erp_init(&power, 0, 0);
    if (cold) erp_power_up(&power, 0);
    else erp_place(&power, ERP_RUNNING, 0);
    pnl_reset(&panel);
    mxr_reset(&mixer, 0, cold ? MXR_ARM_NS : 0);
    for (int i = 0; i < 2; i++) jog_reset(&wheels[i], 0, cold ? JOG_START_NS : 0);
    int mask;
    int64_t now = 0;
    while ((mask = getchar()) != EOF) {
        uint8_t data[256], out[JOG_FRAME];
        unsigned gated = 0;
        read_frame((uint8_t *)&now, sizeof(now));
        if (mask & 128) cont = getchar() == 1;
        erp_advance(&power, now);
        mxr_advance(&mixer, now);
        int inputs = getchar();
        if (inputs & 1) {
            read_frame(data, ERP_INPUTS);
            erp_set_inputs(&power, data, now);
        }
        if (inputs & 2) {
            read_frame(data, MXR_REPLY_CHECKED);
            mxr_set_inputs(&mixer, data);
        }
        for (int i = 0; i < 2; i++) {
            if (inputs & (4 << i)) {
                read_frame(data, JOG_REPLY_CHECKED);
                jog_set_inputs(&wheels[i], data);
            }
        }
        reply(NULL, NULL, 0);
        if (mask & 1) {
            uint16_t size;
            read_frame((uint8_t *)&size, sizeof(size));
            if (!size || size > sizeof(data)) return 2;
            read_frame(data, size);
            erp_select(&power);
            erp_reply(&power, out);
            reply("erp", out, size < ERP_REPLY ? size : ERP_REPLY);
            erp_frame(&power, data, size, now);
        }
        panel.write = mixer.erp_write = erp_write(&power, cont);
        if (mask & 2) {
            read_frame(data, PNL_FRAME);
            reply("panel", panel.reply, PNL_FRAME);
            pnl_frame(&panel, data, PNL_FRAME);
        }
        if (mask & 4) {
            read_frame(data, MXR_FRAME);
            if (!mxr_ready(&mixer, now)) gated |= 4;
            else {
                mxr_reply(&mixer, out);
                reply("mixer", out, MXR_FRAME);
                mxr_frame(&mixer, data, now);
            }
        }
        for (int i = 0; i < 2; i++) {
            if (mask & (8 << i)) {
                read_frame(data, JOG_FRAME);
                if (!jog_ready(&wheels[i], now)) gated |= 8 << i;
                else {
                    jog_reply(&wheels[i], out);
                    reply(i ? "jog-r" : "jog-l", out, JOG_FRAME);
                    jog_frame(&wheels[i], data, now);
                }
            }
        }
        if (mask & 32) {
            read_frame(lamps, sizeof(lamps));
            have_lamps = true;
        }
        if (mask & 64) {
            read_frame(data, 2);
            gpio = (data[0] << 8) | data[1];
        }
        snapshot(now, gated);
    }
    return ferror(stdin) || fflush(stdout);
}
