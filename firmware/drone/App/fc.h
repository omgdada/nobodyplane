#ifndef FC_H
#define FC_H

#include <stdint.h>

/* 飞控核心：1kHz 主循环里的姿态/角速度控制
 *
 * 结构（每 1ms 调一次 fc_step）：
 *
 *   摇杆 → (角度环) → 期望角速度 → (角速度环 PID) → 混控 → 4 路 PWM
 *
 * 目前 IMU 还不可用，所以有「模拟数据源」（g_sim_mode），
 * 可以在没有传感器的情况下验证 PID / 混控 / 输出逻辑。
 * 等 IMU 修好：把 g_sim_mode 置 0，就是真实闭环，其余代码不用改。
 */

#define FC_DISARMED  0
#define FC_ARMED     1

void fc_init(void);

/* 1kHz 调用（主循环里按 millis 节拍调） */
void fc_step(void);

/* 解锁 / 上锁（返回 0 = 成功，-1 = 摇杆/油门不满足，-2 = 电池严重低压，-3 = IMU 不健康） */
int  fc_arm(int on);
int  fc_is_armed(void);

/* ---------------- 设定值（-500..500 / 油门 1000..2000） ---------------- */
extern volatile int32_t fc_sp_roll;
extern volatile int32_t fc_sp_pitch;
extern volatile int32_t fc_sp_yaw;
extern volatile int32_t fc_sp_thr;

/* ---------------- 角速度环参数 ---------------- */
extern volatile float    g_kp;
extern volatile float    g_ki;
extern volatile float    g_kd;
extern volatile float    g_kp_scale[3];  /* 0=roll,1=pitch,2=yaw; 1.0 = normal */
extern volatile float    g_ki_scale[3];  /* same indexing; 0 = no integrator */
extern volatile int32_t  g_fc_max_out;   /* 控制量限幅（千分比） */
extern volatile uint32_t g_pid_enable_mask; /* bit0 roll, bit1 pitch, bit2 yaw */
extern volatile int32_t  g_fc_sp_scale;  /* 摇杆 → 期望角速度（0.1°/s 单位） */
extern volatile int32_t  g_thr_slew;     /* 油门斜坡：每秒最大变化（千分比），0=关闭 */

/* ---------------- 角度环（自稳模式） ---------------- */
extern volatile uint32_t g_stab_enable;  /* 1 = 自稳（角度环）开启 */
extern volatile float    g_kp_angle;     /* 角度环 P（°/s 每度） */
extern volatile int32_t  g_angle_limit;  /* 摇杆满量程对应多少度 */

/* ---------------- 模拟 IMU ----------------
 *   g_sim_mode = 0  用真实 IMU（当前不可用则为 0）
 *                1  正弦波（1Hz）
 *                2  阶跃（前 0.5s 为 0，之后为 +g_sim_amp）
 *                3  三角波（斜率恒定，验证 D 项）
 * 模拟器会自己积分出角度，所以角度环也能闭环验证。
 */
extern volatile uint32_t g_sim_mode;
extern volatile int32_t  g_sim_amp;      /* 度/秒 */
extern volatile int32_t  g_sim_angle;    /* 模拟出来的滚转角（度） */

/* ---------------- 解锁条件检查 ---------------- */
extern volatile uint32_t g_fc_require;   /* 1 = 启用解锁条件检查（默认 1） */
extern volatile uint32_t g_fc_reject;    /* 被拒绝解锁的次数 */

/* ---------------- 翻转保护（E3） ----------------
 * 倾斜超过 g_flip_limit 度、持续 g_flip_ms 毫秒 → 自动上锁停桨。
 * 门限可在线改，便于台架验证。g_flip_trig 是累计触发次数（主循环用它闪灯）。
 */
extern volatile uint32_t g_flip_prot_en; /* 1 = 启用（默认） */
extern volatile int32_t  g_flip_limit;   /* 角度门限（度），默认 45 */
extern volatile uint32_t g_flip_ms;      /* 持续时间门限（毫秒），默认 500 */
extern volatile uint32_t g_flip_trig;    /* 触发次数 */
extern volatile int32_t  g_flip_angle;   /* 触发时的角度（诊断） */

#define FC_ARM_THR_MAX      1060         /* 解锁时油门上限 */
#define FC_ARM_STICK_MAX    60           /* 解锁时摇杆允许的偏差 */

/* ---------------- 电机死区（启动占空比） ---------------- */
extern volatile uint32_t g_motor_min[4]; /* 千分比，0 = 不补偿 */

/* ---------------- 看门狗 ---------------- */
extern volatile uint32_t g_wdg_enable;   /* 1 = 解锁时启用 IWDG（默认），0 = 关闭（台架调试用） */
void wdg_start(void);                    /* 首次解锁时启动 */
void wdg_kick(void);                     /* 主循环里喂狗 */

/* ---------------- SWD 调试锚点 ---------------- */
extern volatile uint32_t g_fc_state;     /* 0=上锁 1=解锁 */
extern volatile uint32_t g_fc_loops;     /* 已执行的 1kHz 次数 */
extern volatile int32_t  g_gyro_used[3]; /* 本周期实际用的角速度 */
extern volatile int32_t  g_angle_used[2];/* 本周期用的 roll/pitch 角度 */
extern volatile int32_t  g_rate_sp[3];   /* 角速度环的设定值（角度环输出） */
extern volatile int32_t  g_pid_out[3];   /* PID 输出：roll/pitch/yaw */
extern volatile uint32_t g_motor_out[4]; /* 最终四路占空比 */
extern volatile int32_t  g_motor_trim[4];/* 每路推力偏置（‰，正=增大） */

/* 飞行前自检结果（1 Hz 刷新；0 = PASS） */
extern volatile uint32_t g_preflight_fail_mask;
extern volatile uint32_t g_preflight_warn_mask;
uint32_t fc_preflight(void);

/* ---------------- 单电机测试（标定死区用） ---------------- */
extern volatile uint32_t g_test_motor;   /* 0=关闭，1..4=只驱动该电机 */
extern volatile uint32_t g_test_duty;    /* 千分比 */

/* ---------------- 外部控制心跳（安全） ----------------
 * g_fc_kick_en=1 时，若 3 秒内没有收到 g_fc_kick=1，自动上锁停桨。
 * 用来防止"电脑/调试器掉线，电机还在转"。
 */
extern volatile uint32_t g_fc_kick_en;
extern volatile uint32_t g_fc_kick;

/* ---------------- 电池低压缓降的油门上限 ----------------
 * batt.c 在严重低压时置 g_thr_cap_en=1，并把 g_thr_cap 从 2000 逐步降到 1100。
 * fc_step() 只限制"油门设定值"，横滚/俯仰/偏航仍然可用，便于操纵落地。
 */
extern volatile uint32_t g_thr_cap_en;
extern volatile int32_t  g_thr_cap;      /* 1000..2000，1000 = 怠速 */

/* SWD 用的解锁请求：写 1 = 解锁，写 2 = 上锁（执行后自动清零） */
extern volatile uint32_t g_fc_arm_req;


/* 电压补偿（2026-11-28） */
extern volatile uint32_t g_batt_comp_en;
extern volatile int32_t  g_batt_comp_q8;

/* 机械零点/微调（度） */
extern volatile float    g_trim_roll;
extern volatile float    g_trim_pitch;
extern volatile int32_t  g_idle_duty;

/* 台架油门覆盖（0 = 用摇杆/手柄） */
extern volatile int32_t  g_thr_bench;

#endif /* FC_H */
