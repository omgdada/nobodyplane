#include "mix_core.h"

/* 电机位置（2026-12-02 按实际接线重排）：
 *   M1 右后（A 桨）  M2 左后（B 桨）
 *   M3 左前（A 桨）  M4 右前（B 桨）
 *
 * roll  + = 右压杆 → 左侧 M2/M3 加速
 * pitch + = 前推杆（机头下压）→ 后侧 M1/M2 加速
 * yaw   + = 向右转 → 反扭矩：B 桨电机 M2/M4 加速
 *
 * ⚠️ yaw 列仍需首次试飞确认，反了就整列取反。
 */
static const int8_t MIX[4][3] = {
    { -1, +1, -1 },   /* M1 右后（A 桨） */
    { +1, +1, +1 },   /* M2 左后（B 桨） */
    { +1, -1, -1 },   /* M3 左前（A 桨） */
    { -1, -1, +1 },   /* M4 右前（B 桨） */
};

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void mix_core(int32_t base, const int32_t pid[3],
              const int32_t trim[4], int32_t out[4])
{
    for (int i = 0; i < 4; i++) {
        int32_t d = base
                  + pid[0] * MIX[i][0]
                  + pid[1] * MIX[i][1]
                  + pid[2] * MIX[i][2]
                  + trim[i];
        out[i] = clamp_i32(d, 0, 1000);
    }
}
