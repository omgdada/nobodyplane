#ifndef MIX_CORE_H
#define MIX_CORE_H

#include <stdint.h>

/* 四轴 X 混控（纯函数，便于主机测试）。
 * 输入 base（油门 0..1000）、三轴 PID 输出（‰）、每路 trim（‰）；
 * 输出四路 0..1000 的混控值（还没做 map_output / 电压补偿）。
 */
void mix_core(int32_t base, const int32_t pid[3],
              const int32_t trim[4], int32_t out[4]);

#endif /* MIX_CORE_H */
