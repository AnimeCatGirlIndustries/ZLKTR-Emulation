/* Exercise the board's actual jog core, without the QEMU bus wrapper.
 * See machine/jog.h for field ownership, frame CRC and the two-transfer delay. */
#include <stdio.h>
#include "jog.h"
#include "mcu_check.h"

int main(void)
{
    Jog jog = {0};
    uint8_t tx[JOG_FRAME] = {1}, rx[JOG_FRAME];
    uint16_t crc = mcu_check_crc(tx, JOG_CHECKED);
    tx[JOG_CHECKED] = crc >> 8;
    tx[JOG_CHECKED + 1] = crc;
    jog_reset(&jog, 0, JOG_START_NS);
    int64_t now = JOG_START_NS;
    unsigned count = 0;
    uint8_t record[JOG_REPLY];
    while (fread(record, 1, sizeof(record), stdin) == sizeof(record)) {
        /* Only stand the nine input bytes. The link derives its own header,
         * calibration, reserved fields, version and CRC. */
        uint8_t inputs[JOG_REPLY_CHECKED] = {0};
        memcpy(inputs + 4, record + 4, 9);
        jog_set_inputs(&jog, inputs);
        if (!jog_ready(&jog, now)) return 1;
        jog_reply(&jog, rx);
        jog_frame(&jog, tx, now);
        if (++count > 2 && fwrite(rx, 1, JOG_REPLY, stdout) != JOG_REPLY) return 1;
        now += JOG_MS;
    }
    return ferror(stdin) || count < 3 || jog.accepted != count || fflush(stdout);
}
