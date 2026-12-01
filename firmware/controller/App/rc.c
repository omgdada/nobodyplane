#include "rc.h"

uint16_t rc_crc16(const uint8_t *data, int len)
{
    uint16_t crc = 0xFFFF;
    for (int i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            if (crc & 0x8000) {
                crc = (uint16_t)((crc << 1) ^ 0x1021);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

void rc_build(uint8_t *out, uint8_t seq,
              uint16_t thr, int16_t yaw, int16_t pitch, int16_t roll,
              uint8_t flags, uint8_t vbat10)
{
    out[0] = RC_MAGIC;
    out[1] = seq;

    out[2] = (uint8_t)(thr & 0xFF);
    out[3] = (uint8_t)(thr >> 8);

    out[4] = (uint8_t)(yaw & 0xFF);
    out[5] = (uint8_t)(yaw >> 8);

    out[6] = (uint8_t)(pitch & 0xFF);
    out[7] = (uint8_t)(pitch >> 8);

    out[8] = (uint8_t)(roll & 0xFF);
    out[9] = (uint8_t)(roll >> 8);

    out[10] = flags;
    out[11] = 0;        /* aux */
    out[12] = vbat10;
    out[13] = 0;        /* rsv */

    uint16_t crc = rc_crc16(out, 14);
    out[14] = (uint8_t)(crc & 0xFF);
    out[15] = (uint8_t)(crc >> 8);
}
