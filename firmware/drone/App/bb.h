#ifndef BB_H
#define BB_H

#include <stdint.h>

/* 机体黑匣子：250 Hz × 10 s 的飞行记录（G3）。
 * 设计见 docs/superpowers/specs/2026-12-04-drone-blackbox-design.md。 */

#define BB_CAP        2500u   /* 250 Hz × 10 s */
#define BB_MAGIC      0x3142424Eu  /* "NBB1" */
#define BB_VERSION    1u
#define BB_RATE_HZ    250u
#define BB_DECIM      4u      /* 1 kHz / 4 */
#define BB_REC_SIZE   24u

/* 记录 flags（头部和记录共用同一组位） */
#define BB_F_ARMED    0x01u
#define BB_F_FAILSAFE 0x02u
#define BB_F_FLIP     0x04u
#define BB_F_LOWBAT   0x08u
#define BB_F_THRCAP   0x10u
#define BB_F_FULL     0x20u

typedef struct {
    uint16_t t_ms;      /* 第一条样本起算，0..65535 */
    int16_t  gyro[3];   /* deg/s */
    int16_t  angle[2];  /* roll/pitch，deg */
    int16_t  pid[3];    /* 千分比 */
    uint8_t  motor[4];  /* 0..250 = 0..1000‰ */
    uint8_t  flags;     /* BB_F_* */
    uint8_t  rsv;
} bb_rec_t;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t rec_size;
    uint16_t rate_hz;
    uint16_t capacity;
    uint16_t count;
    uint16_t flags;
    uint32_t start_ms;
    uint32_t end_ms;
    float    kp, ki, kd, kpa;
    int32_t  maxout, idle;
    float    kp_scale[3];
    float    ki_scale[3];
    uint8_t  stab;
    uint8_t  pid_mask;
    uint8_t  batt_comp;
    uint8_t  flip_en;
    int16_t  sp_scale;
    int16_t  trim_roll;
    int16_t  trim_pitch;
} bb_hdr_t;

extern volatile bb_hdr_t g_bb_hdr;
extern bb_rec_t          g_bb_buf[BB_CAP];

void bb_init(void);
void bb_arm(uint32_t now_ms);
void bb_begin(uint32_t now_ms);
void bb_stop(uint32_t now_ms);
void bb_tick(uint32_t now_ms);

#endif /* BB_H */
