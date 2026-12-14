#include "fc.h"
#include "pid_core.h"
#include "mix_core.h"
#include "preflight_core.h"
#include "motor.h"
#include "imu.h"
#include "clock.h"
#include "batt.h"
#include "rc_rx.h"
#include "stm32f4xx.h"

#include <math.h>

/* ---------------- 设定值 ---------------- */
volatile int32_t fc_sp_roll  = 0;
volatile int32_t fc_sp_pitch = 0;
volatile int32_t fc_sp_yaw   = 0;
volatile int32_t fc_sp_thr   = 1000;

/* ---------------- 角速度环参数 ---------------- */
volatile float   g_kp         = 2.0f;
volatile float   g_ki         = 0.0f;
volatile float   g_kd         = 0.0f;
/* Per-axis P scale: idx 0=roll, 1=pitch, 2=yaw. 1.0 = normal flight.
 * On a free 3-axis stand, keep roll at 1.0 and yaw/pitch at ~0.2 so they
 * damp the coupling instead of oscillating. */
volatile float   g_kp_scale[3] = { 1.0f, 1.0f, 1.0f };
volatile float   g_ki_scale[3] = { 1.0f, 1.0f, 1.0f };
volatile int32_t g_fc_max_out = 400;

/* Bench axis mask: bit0=roll, bit1=pitch, bit2=yaw. Normal flight = 7.
 * Set to 1 for a roll-only stand test; disabled axes still show their real
 * gyro/setpoint but their PID output is forced to 0 before the mixer. */
volatile uint32_t g_pid_enable_mask = 7;
volatile int32_t g_fc_sp_scale = 4;

/* ---------------- 角度环 ---------------- */
volatile uint32_t g_stab_enable = 0;
volatile float    g_kp_angle    = 6.0f;
volatile int32_t  g_angle_limit = 30;

/* ---------------- 模拟 IMU ---------------- */
volatile uint32_t g_sim_mode = 0;
volatile int32_t  g_sim_amp  = 100;
volatile int32_t  g_sim_angle = 0;
volatile uint32_t g_fc_arm_req = 0;

/* ---------------- 解锁条件 ---------------- */
volatile uint32_t g_fc_require = 1;
volatile uint32_t g_fc_reject  = 0;

/* ---------------- 电机死区 ---------------- */
volatile uint32_t g_motor_min[4] = { 80, 80, 150, 130 };  /* 2026-11-24 满电复标：M3 换电机后重标为 150 */

/* ---------------- 单电机测试（SWD 驱动，标定死区用） ----------------
 *  g_test_motor = 0 关闭；1..4 = 只驱动该电机
 *  g_test_duty  = 占空比（千分比 0..1000）
 *  ⚠️ 这个模式绕过解锁检查，只能在台架上用，务必不装桨
 */
volatile uint32_t g_test_motor = 0;
volatile uint32_t g_test_duty  = 0;

/* 外部控制心跳 */
volatile uint32_t g_fc_kick_en = 0;
volatile uint32_t g_fc_kick    = 0;
static   uint32_t s_kick_loops = 0;

/* 电池严重低压时的油门上限（由 batt.c 控制） */
volatile uint32_t g_thr_cap_en = 0;
volatile int32_t  g_thr_cap    = 2000;

/* 油门斜坡：每秒最多变化 g_thr_slew 千分比，避免四个电机同时猛加速造成电流冲击 */
volatile int32_t g_thr_slew = 1200;    /* 0 = 关闭斜坡 */

/* ---------------- 调试锚点 ---------------- */
volatile uint32_t g_fc_state   = 0;
volatile uint32_t g_fc_loops   = 0;
volatile int32_t  g_gyro_used[3]  = { 0, 0, 0 };
volatile int32_t  g_angle_used[2] = { 0, 0 };
volatile int32_t  g_rate_sp[3]    = { 0, 0, 0 };
volatile int32_t  g_pid_out[3]    = { 0, 0, 0 };
volatile uint32_t g_motor_out[4]  = { 0, 0, 0, 0 };
volatile int32_t  g_motor_trim[4] = { 0, 0, 0, 0 };
volatile uint32_t g_preflight_fail_mask = PF_NOT_CHECKED;
volatile uint32_t g_preflight_warn_mask = 0;

/* ---- 电压补偿（2026-11-28，参考 RoboFly 的做法）----
 * 电机直接接电池，电压一降，同样占空比推力就变小 → 飞机越飞越"软"，手感漂移。
 * 做法：输出 × (标称电压 / 实际电压)，限制 1.0~1.35，避免掉压时突然爆冲。
 * 电压来自 nRF51 回传的 0x03 帧（App/batt.c 滤波后放在 g_batt_mv）。
 * 没收到有效电压时系数保持 1.0（不补偿）。 */
volatile uint32_t g_batt_comp_en = 1;      /* 1 = 开电压补偿 */
volatile int32_t  g_batt_comp_q8 = 256;    /* 最近一次用的系数（Q8，256 = 1.0） */

/* ---- 机械零点 / 微调（2026-11-28，参考 RoboFly）----
 * 手装机体的重量分布、电机安装角不可能完美对称，会持续往一边偏。
 * 用两个角度偏置把它补掉，比让 PID 一直带杆更稳。
 * 单位：度（可小数，如 1.5）。
 * 调法：机架上松手观察往哪偏 → 往反方向调（例如总往右偏 → g_trim_roll 加正值）。 */
volatile float    g_trim_roll  = 0.0f;
volatile float    g_trim_pitch = 0.0f;

/* 台架油门覆盖：非 0 时代替手柄油门（1000~2000）。0 = 正常由手柄控制。 */
volatile int32_t  g_thr_bench = 0;

/* 台架黑匣子：解锁后按"油门每变化 20‰"记一行 (thr, M1..M4)，最多 48 行。
 * 只用于验证"油门→四路"映射，跑完用 SWD 读出来即可。 */
#define SWEEP_N 48
volatile int32_t  g_sweep_thr[SWEEP_N];
volatile uint32_t g_sweep_m[SWEEP_N][4];
volatile uint32_t g_sweep_n = 0;

/* ---------------- 内部状态 ---------------- */
static int      s_armed = 0;
static pid_core_t s_pid[3];
static uint32_t s_sim_t = 0;
static float    s_sim_ang_f = 0.0f;    /* 模拟角度用浮点累加，否则 0.05° 会被截断成 0 */
static float    s_base = 0.0f;         /* 缓启动后的实际油门（千分比） */
static uint32_t s_flip_cnt = 0;        /* 翻转保护的持续计数（1kHz 即毫秒） */
static int      s_wdg_on = 0;

/* 混控表与混控计算已移到 mix_core.c（纯函数，主机可测）。 */

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static int32_t iabs32(int32_t v)
{
    return (v < 0) ? -v : v;
}

/* ---------------- 看门狗 ---------------- */
volatile uint32_t g_wdg_enable = 1;

void wdg_start(void)
{
    if (s_wdg_on) {
        return;
    }
    IWDG->KR = 0xCCCC;                     /* 启动 */
    IWDG->KR = 0x5555;                     /* 允许改 PR/RLR */
    IWDG->PR  = 4;                         /* LSI/64 ≈ 500Hz */
    IWDG->RLR = 1000;                      /* 1000/500 = 2 秒 */
    while (IWDG->SR != 0) {
    }
    IWDG->KR = 0xAAAA;                     /* 重装 */
    s_wdg_on = 1;
}

void wdg_kick(void)
{
    if (s_wdg_on) {
        IWDG->KR = 0xAAAA;
    }
}

/* ---------------- 初始化 / 解锁 ---------------- */

/* 临时台架调试开关：1 = 上电后自动让 M3 以 20% 常转（排查 M3 线缆用）。
 * 查完务必改回 0 并重新烧录！上电自动转桨有危险，仅在拆桨或做好防护时使用。
 * 2026-11-24：M3 换电机后已修复，开关恢复 0。 */
#define BENCH_M3_AUTORUN 0

void fc_init(void)
{
    s_armed = 0;    g_fc_state = 0;
    for (int i = 0; i < 3; i++) {
        pid_core_reset(&s_pid[i]);
    }
    motor_stop_all();

#if BENCH_M3_AUTORUN
    g_test_duty  = 200;   /* 20% */
    g_test_motor = 3;     /* M3 */
#endif
}

int fc_arm(int on)
{
    if (!on) {
        /* A disarm must also drop the SWD bench overrides; otherwise a dead
         * pid_step_hw.py could leave g_rc_arm_override=1 and re-arm. */
        rc_rx_arm_override_clear();
        s_armed = 0;
        motor_stop_all();
        s_base = 0.0f;
        g_motor_out[0] = g_motor_out[1] = g_motor_out[2] = g_motor_out[3] = 0;
        g_pid_out[0] = g_pid_out[1] = g_pid_out[2] = 0;
        g_rate_sp[0] = g_rate_sp[1] = g_rate_sp[2] = 0;
        g_fc_state = 0;
        return 0;
    }

    if (s_armed) {
        return 0;                          /* 已解锁 */
    }

    /* IMU 不健康（拔线/数据全 0）时禁止解锁：没有姿态反馈的电机差速
     * 是不可控的。插回后 sensor_task 会 1 Hz 重试 imu_init()。 */
    if (!imu_present()) {
        g_fc_reject++;
        return -3;
    }

    /* 电池严重低压禁止解锁：先充电再飞（避免一起飞就触发缓降） */
    if ((g_batt_flags & (BATT_F_VALID | BATT_F_CRIT))
        == (BATT_F_VALID | BATT_F_CRIT)) {
        g_fc_reject++;
        return -2;
    }

    /* 飞行前自检：RC 链路、参数范围等；FAIL 返回 -4。 */
    if (fc_preflight() != 0) {
        g_fc_reject++;
        return -4;
    }

    /* 解锁条件检查：油门必须最低、摇杆必须接近中位 */
    if (g_fc_require) {
        if (fc_sp_thr > FC_ARM_THR_MAX ||
            iabs32(fc_sp_roll)  > FC_ARM_STICK_MAX ||
            iabs32(fc_sp_pitch) > FC_ARM_STICK_MAX ||
            iabs32(fc_sp_yaw)   > FC_ARM_STICK_MAX) {
            g_fc_reject++;
            return -1;
        }
    }

    /* 清积分，避免上次的积累导致突然动作 */
    for (int i = 0; i < 3; i++) {
        pid_core_reset(&s_pid[i]);
    }
    s_armed = 1;
    g_fc_state = 1;
    s_flip_cnt = 0;                        /* 清翻转计数，避免上次的残留立刻触发 */
    s_kick_loops = g_fc_loops;             /* 解锁时重置心跳计时 */
    /* 2026-11-27：解锁后无条件开看门狗。
     *
     * 原来受 g_wdg_enable 控制，而 fc.py 每条命令都会把它置 0（防止 pyocd 暂停
     * 触发复位），结果台架上解锁后完全没有兜底 —— 一旦 MCU 卡死，
     * TIM2/TIM4 会一直输出最后的占空比，电机不停。
     *
     * 解锁是「有桨会转」的状态，安全优先：只要 armed 就必须有看门狗。
     * 代价：IWDG 一旦启动无法关闭，之后 pyocd 若把核心 halt 超过 2 秒，
     * 板子会复位（这是预期行为，不是故障）。 */
    wdg_start();
    return 0;
}

int fc_is_armed(void)
{
    return s_armed;
}

uint32_t fc_preflight(void)
{
    preflight_in_t in;

    in.imu_ok     = imu_present() ? 1 : 0;
    in.batt_valid = (g_batt_flags & BATT_F_VALID) ? 1 : 0;
    in.batt_crit  = (g_batt_flags & BATT_F_CRIT) ? 1 : 0;
    in.batt_low   = (g_batt_flags & BATT_F_LOW) ? 1 : 0;
    in.rc_seen    = (g_rc_frames > 0) ? 1 : 0;
    in.rc_lost    = rc_rx_lost() ? 1 : 0;
    in.kp = g_kp;
    in.ki = g_ki;
    in.kd = g_kd;
    in.kpa = g_kp_angle;
    in.maxout = g_fc_max_out;
    in.idle = g_idle_duty;
    for (int i = 0; i < 3; i++) {
        in.kp_scale[i] = g_kp_scale[i];
        in.ki_scale[i] = g_ki_scale[i];
    }
    for (int i = 0; i < 4; i++) {
        in.trim[i] = g_motor_trim[i];
    }
    in.flip_en = g_flip_prot_en ? 1 : 0;

    uint32_t warn = 0;
    uint32_t fail = preflight_eval(&in, &warn);
    g_preflight_fail_mask = fail;
    g_preflight_warn_mask = warn;
    return fail;
}

/* ---------------- 传感器读取 ---------------- */
static void read_gyro(int32_t *gx, int32_t *gy, int32_t *gz)
{
    if (g_sim_mode == 0) {
        const Imu *im = imu_get();
        if (im->ok) {
            *gx = (int32_t)im->gx;
            *gy = (int32_t)im->gy;
            *gz = (int32_t)im->gz;
        } else {
            *gx = *gy = *gz = 0;
        }
        return;
    }

    s_sim_t++;
    if (g_sim_mode == 1) {
        float ph = 2.0f * 3.14159265f * ((float)(s_sim_t % 1000) / 1000.0f);
        *gx = (int32_t)(sinf(ph) * (float)g_sim_amp);
        *gy = 0;
        *gz = 0;
    } else if (g_sim_mode == 3) {
        uint32_t ph = s_sim_t % 400u;
        int32_t v;
        if (ph < 200u) {
            v = (int32_t)(((int32_t)ph * g_sim_amp) / 200);
        } else {
            v = (int32_t)(((int32_t)(400u - ph) * g_sim_amp) / 200);
        }
        *gx = v;
        *gy = 0;
        *gz = 0;
    } else {
        *gx = (s_sim_t > 500) ? g_sim_amp : 0;
        *gy = 0;
        *gz = 0;
    }

    /* 模拟器自己积分出角度，供角度环闭环使用（必须用浮点累加） */
    s_sim_ang_f += (float)(*gx) * 0.001f;
    if (s_sim_ang_f >  90.0f) s_sim_ang_f =  90.0f;
    if (s_sim_ang_f < -90.0f) s_sim_ang_f = -90.0f;
    g_sim_angle = (int32_t)s_sim_ang_f;
}

static void read_attitude(int32_t *roll, int32_t *pitch)
{
    if (g_sim_mode == 0) {
        const Imu *im = imu_get();
        if (im->ok) {
            *roll  = (int32_t)im->roll;
            *pitch = (int32_t)im->pitch;
        } else {
            *roll = *pitch = 0;
        }
        return;
    }
    *roll  = g_sim_angle;
    *pitch = 0;
}

/* ---------------- PID ---------------- */
static void pid_axis(int idx, int32_t sp, int32_t meas, float dt, volatile int32_t *out)
{
    *out = pid_core_step(&s_pid[idx], g_kp, g_ki, g_kd,
                         g_kp_scale[idx], g_ki_scale[idx],
                         sp, meas, dt, g_fc_max_out);
}

/* ---------------- 输出映射（方案 A：统一死区 + 解锁怠速） ----------------
 *
 * 为什么改掉旧方案：
 *   旧方案是"四路各自死区补偿 + 0→>0 时给一次 460‰ 助推"，实测有三个问题：
 *   1) g_motor_min[] 的四路值（80/80/150/130）来自不同标定条件（空载 vs 装桨），
 *      结果是 M3/M4 在任何油门指令下都比 M1/M2 多 7~8% 占空比，机身一侧永久偏强；
 *   2) 公式把任何 >0 的命令直接抬到 mn，所以 1% 油门就有 8~15% 占空比，低油门极粗；
 *   3) 助推按"这一拍 d 从 0 变 >0"触发；PID 修正大时某路会 0 ↔ 正 反复，导致
 *      "停一下 → 猛踹 46% → 停一下"的反复堵转（实测有"卡茨"异响、电流尖峰）。
 *
 * 新方案：
 *   未解锁 → 0
 *   已解锁 → idle + d*(1000-idle)/1000      （四路完全一致，无助推、无单独死区）
 *
 * 好处：四路永远同步；怠速高于起转阈值 → 不会反复堵转；不再需要助推。
 * 代价：解锁瞬间四路同时以 idle 常转（这是这类有刷四轴的标准做法）。
 *
 * 想回到"低油门可完全停转"，把 g_idle_duty 设小（例如 120）即可；
 * 设 0 则退化成纯线性映射（低油门可能起转不了）。
 */
volatile int32_t g_idle_duty = 200;      /* 解锁后四路怠速占空比（‰），建议 120~260 */

static int32_t map_output(int32_t d)
{
    int32_t idle = (int32_t)g_idle_duty;

    if (idle < 0) {
        idle = 0;
    }
    if (idle > 600) {
        idle = 600;                       /* 防误写：绝不让人一解锁就满油门 */
    }
    d = clamp_i32(d, 0, 1000);
    if (idle == 0) {
        return d;
    }
    return idle + (d * (1000 - idle)) / 1000;
}

/* ---------------- 翻转保护（E3） ----------------
 * 机体倾斜超过 g_flip_limit（默认 45°）并持续 g_flip_ms（默认 500ms），
 * 判定为已经翻覆/失控姿态 → 直接停桨并上锁，避免电机堵转烧线圈。
 * 门限和时长可被 SWD 改，便于台架验证；g_flip_trig 是触发的累计次数（给主循环闪灯用）。
 *
 * 注意：只有在**解锁后**才检查；解锁前角度任意都不影响。
 * 依赖 read_attitude()：有真实 IMU 时用互补滤波角度，没有 IMU 时用 g_sim_angle。
 */
volatile uint32_t g_flip_prot_en = 1;    /* 1 = 启用翻转保护 */
volatile int32_t  g_flip_limit   = 45;   /* 度 */
volatile uint32_t g_flip_ms      = 500;  /* 持续时间门限（毫秒） */
volatile uint32_t g_flip_trig    = 0;    /* 触发次数，main 里据此闪 4 次 */
volatile int32_t  g_flip_angle   = 0;    /* 触发时的角度（诊断用） */

/* 返回 1 = 本次判定为翻转并已停桨 */
static int flip_check(int32_t roll, int32_t pitch)
{
    if (!g_flip_prot_en) {
        return 0;
    }

    int32_t lim = g_flip_limit;
    int32_t a = iabs32(roll);
    int32_t b = iabs32(pitch);
    int32_t worst = (a > b) ? roll : pitch;

    if (iabs32(roll) > lim || iabs32(pitch) > lim) {
        s_flip_cnt++;
        if (s_flip_cnt > g_flip_ms) {        /* 1kHz：计数即毫秒数 */
            g_flip_angle = worst;
            g_flip_trig++;
            s_flip_cnt = 0;
            (void)fc_arm(0);                 /* 上锁 + 停桨 */
            return 1;
        }
    } else {
        s_flip_cnt = 0;
    }
    return 0;
}

/* ---------------- 主循环 ---------------- */
void fc_step(void)
{
    const float dt = 0.001f;

    g_fc_loops++;

    if (g_fc_arm_req == 1) {
        g_fc_arm_req = 0;
        (void)fc_arm(1);
    } else if (g_fc_arm_req == 2) {
        g_fc_arm_req = 0;
        (void)fc_arm(0);
    }

    /* 外部控制心跳：3 秒（3000 个 1kHz 循环）没收到就自动上锁 */
    if (g_fc_kick) {
        g_fc_kick = 0;
        s_kick_loops = g_fc_loops;
    }
    if (s_armed && g_fc_kick_en && (g_fc_loops - s_kick_loops) > 3000u) {
        (void)fc_arm(0);
        g_fc_kick_en = 0;
    }

    /* 单电机测试模式（标定死区用，绕过解锁检查） */
    if (g_test_motor >= 1 && g_test_motor <= 4) {
        uint16_t d = (uint16_t)clamp_i32((int32_t)g_test_duty, 0, 1000);
        for (int i = 1; i <= 4; i++) {
            uint16_t v = ((uint32_t)i == g_test_motor) ? d : 0;
            motor_set(i, v);
            g_motor_out[i - 1] = v;
        }
        g_pid_out[0] = g_pid_out[1] = g_pid_out[2] = 0;
        s_base = 0.0f;          /* 退出测试模式时不带着旧油门，避免第一拍跳变 */
        return;
    }

    int32_t gx, gy, gz;
    int32_t roll, pitch;
    read_gyro(&gx, &gy, &gz);
    read_attitude(&roll, &pitch);

    g_gyro_used[0] = gx;
    g_gyro_used[1] = gy;
    g_gyro_used[2] = gz;
    g_angle_used[0] = roll;
    g_angle_used[1] = pitch;

    /* 翻转保护：倾斜超限且持续 → 停桨上锁（先于控制计算，避免这一拍继续输出） */
    if (s_armed && flip_check(roll, pitch)) {
        motor_stop_all();
        g_motor_out[0] = g_motor_out[1] = g_motor_out[2] = g_motor_out[3] = 0;
        g_pid_out[0] = g_pid_out[1] = g_pid_out[2] = 0;
        g_rate_sp[0] = g_rate_sp[1] = g_rate_sp[2] = 0;
        return;
    }

    if (!s_armed) {
        motor_stop_all();
        g_motor_out[0] = g_motor_out[1] = g_motor_out[2] = g_motor_out[3] = 0;
        g_pid_out[0] = g_pid_out[1] = g_pid_out[2] = 0;
        g_rate_sp[0] = g_rate_sp[1] = g_rate_sp[2] = 0;
        return;
    }

    /* ---- 摇杆 → 期望角速度 ---- */
    int32_t sp_roll, sp_pitch;

    if (g_stab_enable) {
        /* 自稳模式：摇杆给"目标角度"，角度环输出"期望角速度"
         * 机械零点（g_trim_roll/pitch）在这里减掉：相当于把"机体装歪的角度"
         * 当成 0°，PID 就不必一直带杆去抵消它。 */
        int32_t ang_sp_roll  = fc_sp_roll  * g_angle_limit / 500;
        int32_t ang_sp_pitch = fc_sp_pitch * g_angle_limit / 500;

        sp_roll  = clamp_i32((int32_t)(((float)ang_sp_roll  - (float)roll  - g_trim_roll ) * g_kp_angle), -300, 300);
        sp_pitch = clamp_i32((int32_t)(((float)ang_sp_pitch - (float)pitch - g_trim_pitch) * g_kp_angle), -300, 300);
    } else {
        /* 纯手动（角速度）模式 */
        sp_roll  = fc_sp_roll  * g_fc_sp_scale / 10;
        sp_pitch = fc_sp_pitch * g_fc_sp_scale / 10;
    }

    int32_t sp_yaw = fc_sp_yaw * g_fc_sp_scale / 10;

    g_rate_sp[0] = sp_roll;
    g_rate_sp[1] = sp_pitch;
    g_rate_sp[2] = sp_yaw;

    /* ---- 角速度环 ---- */
    pid_axis(0, sp_roll,  gx, dt, &g_pid_out[0]);
    pid_axis(1, sp_pitch, gy, dt, &g_pid_out[1]);
    pid_axis(2, sp_yaw,   gz, dt, &g_pid_out[2]);

    /* Bench axis mask (default 7 = all axes active). */
    if (!(g_pid_enable_mask & 1u)) g_pid_out[0] = 0;
    if (!(g_pid_enable_mask & 2u)) g_pid_out[1] = 0;
    if (!(g_pid_enable_mask & 4u)) g_pid_out[2] = 0;

    /* ---- 混控 ---- */
    /* 电池严重低压时，batt.c 会把 g_thr_cap 从 2000 逐步降到 1100。
     * 只限制油门，横滚/俯仰/偏航仍保留，飞行员还能操纵落地。 */
    int32_t thr_cmd = fc_sp_thr;

    /* 台架油门覆盖（2026-11-30）：非 0 时用它代替手柄油门。
     * 用途：全脚本化测试（SWD 写一个值就能扫油门），不用有人扶着摇杆。
     * 安全：只在"已解锁"时才生效；写 0 恢复手柄控制。 */
    if (g_thr_bench > 0) {
        thr_cmd = clamp_i32(g_thr_bench, 1000, 2000);
    }

    if (g_thr_cap_en) {
        int32_t cap = g_thr_cap;
        if (cap < 1000) cap = 1000;
        if (cap > 2000) cap = 2000;
        if (thr_cmd > cap) {
            thr_cmd = cap;
        }
    }
    int32_t base = clamp_i32(thr_cmd - 1000, 0, 1000);

    /* 油门斜坡（软启动）：避免四路同时猛加速的电流冲击 */
    if (g_thr_slew > 0) {
        float tgt = (float)base;
        float step_max = (float)g_thr_slew * dt;
        if (s_base < tgt) {
            s_base += step_max;
            if (s_base > tgt) s_base = tgt;
        } else if (s_base > tgt) {
            s_base -= step_max;
            if (s_base < tgt) s_base = tgt;
        }
        base = (int32_t)s_base;
    } else {
        s_base = (float)base;
    }

    /* 电压补偿系数（Q8，256 = 1.0）：只放大"怠速以上"的那部分，
     * 这样解锁怠速始终是 200‰，不会因为电池电压不同而变化。
     * 电压无效/超范围时不补偿（k=1.0），避免错补偿造成危险。 */
    int32_t kq8 = 256;
    if (g_batt_comp_en && (g_batt_flags & BATT_F_VALID) &&
        g_batt_mv >= 3000 && g_batt_mv <= 4400) {
        kq8 = (4200 * 256) / g_batt_mv;
        if (kq8 < 256) kq8 = 256;      /* 不低于 1.0（电压高于标称不缩小） */
        if (kq8 > 346) kq8 = 346;      /* 上限 1.35 */
    }
    g_batt_comp_q8 = kq8;

    int32_t pid_in[3] = { g_pid_out[0], g_pid_out[1], g_pid_out[2] };
    int32_t trim_in[4] = { g_motor_trim[0], g_motor_trim[1],
                           g_motor_trim[2], g_motor_trim[3] };
    int32_t mix_out[4];
    mix_core(base, pid_in, trim_in, mix_out);

    for (int i = 0; i < 4; i++) {
        int32_t d = mix_out[i];
        d = map_output(d);

        /* 电压补偿：d = idle + (d - idle) × k */
        {
            int32_t idle = (int32_t)g_idle_duty;
            int32_t over = d - idle;
            if (over > 0 && kq8 != 256) {
                over = (over * kq8) >> 8;
                d = idle + over;
                if (d > 1000) d = 1000;
            }
        }

        motor_set(i + 1, (uint16_t)d);
        g_motor_out[i] = (uint32_t)d;
    }

    /* ---- 台架"黑匣子"：记下 (油门, 四路输出) 的采样表（2026-11-27）----
     *
     * 用途：验证"油门→四路"的映射不用卡时间配合采样 ——
     * 用户随便推一遍油门，事后用 SWD 读这张表就行。
     * 只在解锁状态下录，每 20‰ 记一行，最多 48 行（1000..2000 足够覆盖）。
     */
    if (s_armed && g_sweep_n < SWEEP_N) {
        int32_t tr = fc_sp_thr;
        if (g_sweep_n == 0 || iabs32(tr - g_sweep_thr[g_sweep_n - 1]) >= 20) {
            g_sweep_thr[g_sweep_n] = tr;
            for (int i = 0; i < 4; i++) {
                g_sweep_m[g_sweep_n][i] = g_motor_out[i];
            }
            g_sweep_n++;
        }
    }
}
