#ifndef RC_RX_H
#define RC_RX_H

#include <stdint.h>

/* SWD 可读的调试/状态锚点 */
extern volatile uint32_t g_rc_frames;
extern volatile uint32_t g_rc_crc_err;
extern volatile uint32_t g_rc_seq;
extern volatile uint32_t g_rc_thr;
extern volatile uint32_t g_rc_flags;
extern volatile int32_t  g_rc_roll;
extern volatile int32_t  g_rc_pitch;
extern volatile int32_t  g_rc_yaw;
extern volatile uint32_t g_rc_motors[4];
extern volatile uint32_t g_rc_lost_cnt;

/* 有线联调：从串口（USART1 / P1 排针）接收手柄发来的 16 字节 RC 帧。
 *
 * 帧格式与手柄端 firmware/controller/App/rc.c 完全一致：
 *   0    magic 0xA5
 *   1    seq
 *   2-3  thr 1000..2000
 *   4-5  yaw   -500..500
 *   6-7  pitch
 *   8-9  roll
 *   10   flags
 *   11   aux
 *   12   vbat10
 *   13   rsv
 *   14-15 CRC16 (0x1021, init 0xFFFF)，覆盖 0..13
 *
 * 安全策略：
 *   - 必须 F_ARM 位置 1 电机才会转（手柄按住左键 = 解锁）
 *   - 200ms 收不到新帧 → 立即停桨
 *   - 调试用：串口发 "arm" / "disarm" 可以强制解锁/上锁（地面测试用）
 */

#define F_ARM     (1 << 0)
#define F_TAKEOFF (1 << 1)
#define F_LAND    (1 << 2)
#define F_ESTOP   (1 << 3)
#define F_MODE    (1 << 4)
#define F_CALIB   (1 << 5)
#define F_LED     (1 << 6)

/* 返回 1 表示这个字节属于 RC 帧（调用方不要当命令处理） */
int rc_rx_byte(uint8_t b);

/* 主循环里每次调用：处理新帧、执行失控保护 */
void rc_rx_tick(uint32_t now_ms);

/* 是否收到过至少一帧 */
int rc_rx_active(void);

/* 当前是否处于失控保护状态（1 = 200ms 没收到有效帧，已停桨上锁） */
int rc_rx_lost(void);

/* 地面调试：强制解锁，忽略手柄的 F_ARM 位 */
void rc_arm_override(int on);

/* Clear both bench overrides; called by fc_arm(0) so a dead SWD script
 * cannot leave the drone armed. */
void rc_rx_arm_override_clear(void);

/* SWD bench overrides (pid_step_hw.py):
 *   g_rc_arm_override   = 1 -> ignore F_ARM=0
 *   g_rc_stick_override = 1 -> keep fc_sp_* from SWD; ignore stick fields
 * F_ESTOP clears both. */
extern volatile uint32_t g_rc_arm_override;
extern volatile uint32_t g_rc_stick_override;

/* 打印一行统计（供串口 "rc" 命令用） */
void rc_rx_print_stats(void);

#endif /* RC_RX_H */
