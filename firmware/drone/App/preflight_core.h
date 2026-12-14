#ifndef PREFLIGHT_CORE_H
#define PREFLIGHT_CORE_H

#include <stdint.h>

/* 飞行前自检（纯逻辑，主机可测）。
 * 返回 FAIL 位掩码；WARN 位通过 *warn 返回（不影响解锁）。
 */
#define PF_IMU        0x0001u
#define PF_BATT       0x0002u   /* 电池帧无效 */
#define PF_BATT_CRIT  0x0004u   /* 严重低压 */
#define PF_RC         0x0008u   /* 没收到过 RC 帧 / 当前失控 */
#define PF_PARAM      0x0010u   /* PID/缩放/trim 超范围或 NaN */
#define PF_NOT_CHECKED 0x8000u   /* 上电后 mon 还没跑第一拍，禁止当成 PASS */
#define PF_BATT_LOW   0x0100u   /* 低压警告，不阻止解锁 */
#define PF_FLIP_OFF   0x0200u   /* 翻转保护关闭，仅警告 */

typedef struct {
    int   imu_ok;
    int   batt_valid;
    int   batt_crit;
    int   batt_low;
    int   rc_seen;       /* g_rc_frames > 0 */
    int   rc_lost;
    float kp, ki, kd, kpa;
    int   maxout;
    int   idle;
    float kp_scale[3];
    float ki_scale[3];
    int   trim[4];
    int   flip_en;
} preflight_in_t;

uint32_t preflight_eval(const preflight_in_t *in, uint32_t *warn);

#endif /* PREFLIGHT_CORE_H */
