/* 主机端单测：proto_crc.c（gcc 编译，不接硬件）。 */
#include <stdio.h>

#include "proto_crc.h"

int main(void)
{
    const uint8_t s[] = "123456789";
    int fails = 0;

    uint16_t c16 = proto_crc16(s, 9);
    uint8_t  c8  = proto_crc8(s, 9);

    if (c16 != 0x29B1u) {
        printf("FAIL: crc16=0x%04X want 0x29B1\n", c16);
        fails++;
    }
    if (c8 != 0xF4u) {
        printf("FAIL: crc8=0x%02X want 0xF4\n", c8);
        fails++;
    }
    if (proto_crc16(s, 0) != 0xFFFFu) {
        printf("FAIL: empty crc16\n");
        fails++;
    }
    if (proto_crc8(s, 0) != 0u) {
        printf("FAIL: empty crc8\n");
        fails++;
    }

    if (fails) {
        printf("FAIL %d\n", fails);
        return 1;
    }
    printf("PASS\n");
    return 0;
}
