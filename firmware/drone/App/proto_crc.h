#ifndef PROTO_CRC_H
#define PROTO_CRC_H

#include <stdint.h>

/* 协议 CRC（纯函数，主机可测）：
 *   crc16: CCITT-FALSE，poly 0x1021，init 0xFFFF
 *   crc8 : poly 0x07，init 0x00
 */
uint16_t proto_crc16(const uint8_t *d, int len);
uint8_t  proto_crc8(const uint8_t *d, int len);

#endif /* PROTO_CRC_H */
