#ifndef RC_H
#define RC_H

#include <stdint.h>

/* RC 帧（16 字节），与 docs/protocol.md 一致
 *   0    magic 0xA5
 *   1    seq
 *   2-3  thr  1000..2000
 *   4-5  yaw  -500..500
 *   6-7  pitch
 *   8-9  roll
 *   10   flags
 *   11   aux
 *   12   vbat10
 *   13   rsv
 *   14-15 crc16 (覆盖 0..13)
 */

#define RC_MAGIC  0xA5

#define RC_LEN    16

#define F_ARM     (1 << 0)
#define F_TAKEOFF (1 << 1)
#define F_LAND    (1 << 2)
#define F_ESTOP   (1 << 3)
#define F_MODE    (1 << 4)
#define F_CALIB   (1 << 5)
#define F_LED     (1 << 6)

void rc_build(uint8_t *out, uint8_t seq,
              uint16_t thr, int16_t yaw, int16_t pitch, int16_t roll,
              uint8_t flags, uint8_t vbat10);

uint16_t rc_crc16(const uint8_t *data, int len);

#endif /* RC_H */
