#include "stick.h"
#include "board.h"
#include "adc.h"

/* 电位器从中点到一端的行程大概是 1200 LSB，换算出 -500..+500 */
#define STICK_SPAN      1200
#define STICK_DEADBAND  15

/* 3 帧中值滤波：每 10ms 一帧，取最近 3 帧的中值。
 * 为什么需要：电位器/插头偶尔会跳一个尖峰（实测出现过 0 和 4095），
 * 中值能把"孤立的一帧"直接丢掉，比平均更有效（平均会把尖峰摊到 3 帧里）。 */
#define MED_LEN         3

/* 油门限速：每帧（10ms）最多变化 20‰ ⇒ 200‰/s。
 * 即使滤波漏掉一个大尖峰，油门也只能平滑变化，不会瞬间归零/满油。 */
#define THR_SLEW_PER_TICK  20

static Stick s_stick[ST_COUNT];
static uint16_t s_buf[ST_COUNT][MED_LEN];
static uint8_t  s_buf_i[ST_COUNT];
static int32_t  s_thr_pm = 0;          /* 限速后的油门千分比 */

static int16_t clamp16(int16_t v, int16_t lo, int16_t hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

/* 三个数取中值（无分支交换，编译器会优化成 min/max） */
static uint16_t median3(uint16_t a, uint16_t b, uint16_t c)
{
    uint16_t t;
    if (a > b) { t = a; a = b; b = t; }
    if (b > c) { t = b; b = c; c = t; }
    if (a > b) { t = a; a = b; b = t; }
    return b;
}

static uint16_t adc_for(StickId id)
{
    /* ⚠️ 这里必须用**扫描索引**（ADC_IDX_*），不能传通道号：
     * YAW/油门 的通道号是 8/9，而缓冲区只有 5 个元素，
     * 传通道号会让 adc_get() 直接返回 0（2026-11-27 的 bug）。 */
    switch (id) {
    case ST_ROLL:  return adc_get(ADC_IDX_ROLL);
    case ST_PITCH: return adc_get(ADC_IDX_PITCH);
    case ST_YAW:   return adc_get(ADC_IDX_YAW);
    case ST_THR:   return adc_get(ADC_IDX_THRUST);
    default:       return 0;
    }
}

void stick_init(void)
{
    for (int i = 0; i < ST_COUNT; i++) {
        s_stick[i].raw = 0;
        s_stick[i].value = 0;
        s_stick[i].center = 2048;
        s_buf[i][0] = s_buf[i][1] = s_buf[i][2] = 0;
        s_buf_i[i] = 0;
    }
    s_thr_pm = 0;
}

void stick_calibrate(void)
{
    for (int i = 0; i < ST_COUNT; i++) {
        uint32_t sum = 0;
        for (int n = 0; n < 200; n++) {
            sum += adc_for((StickId)i);
            for (volatile int d = 0; d < 2000; d++) {
            }
        }

        int16_t c = (int16_t)(sum / 200);

        /* 2026-11-27：上电标定有两个坑，这里兜住
         *   1) 油门杆不回中 → 它的"中位"没有意义，直接不用
         *   2) 如果上电时摇杆没回中，学到的中心会是个极端值（实测学到过 4095），
         *      之后杆在中位也会被算成"打满"，屏幕上就是白条顶到一边。
         *      这里做合理性检查：中心必须落在 900~3200，否则退回默认中点。 */
        if (i == ST_THR) {
            c = 0;
        } else if (c < 900 || c > 3200) {
            c = 2048;
        }
        s_stick[i].center = c;
        s_buf[i][0] = s_buf[i][1] = s_buf[i][2] = (uint16_t)c;
    }
    /* 标定完直接把油门拉到当前位置，避免上电后还要"爬"上去 */
    {
        int32_t raw = s_stick[ST_THR].raw;
        if (raw < 0) raw = 0;
        if (raw > 4095) raw = 4095;
        s_thr_pm = (raw * 1000) / 4095;
    }
}

void stick_update(void)
{
    for (int i = 0; i < ST_COUNT; i++) {
        /* 一帧取一次新值，放进 3 帧窗口取中值（滤掉孤立尖峰） */
        s_buf[i][s_buf_i[i]] = adc_for((StickId)i);
        s_buf_i[i] = (uint8_t)((s_buf_i[i] + 1u) % MED_LEN);

        uint16_t raw = median3(s_buf[i][0], s_buf[i][1], s_buf[i][2]);
        s_stick[i].raw = (int16_t)raw;

        int32_t v = ((int32_t)((int16_t)raw - s_stick[i].center) * 500) / STICK_SPAN;
        v = clamp16((int16_t)v, -500, 500);
        if (v > -STICK_DEADBAND && v < STICK_DEADBAND) {
            v = 0;
        }
        s_stick[i].value = (int16_t)v;
    }

    /* 油门：绝对行程 + 限速（每帧最多 ±20‰） */
    {
        int32_t target = ((int32_t)s_stick[ST_THR].raw * 1000) / 4095;
        int32_t d;
        if (target < 0)    { target = 0; }
        if (target > 1000) { target = 1000; }
        d = target - s_thr_pm;
        if (d >  THR_SLEW_PER_TICK) { d =  THR_SLEW_PER_TICK; }
        if (d < -THR_SLEW_PER_TICK) { d = -THR_SLEW_PER_TICK; }
        s_thr_pm += d;
    }
}

/* 油门的绝对行程（2026-11-27 新增）。
 *
 * 为什么不用 value：油门杆**不回中**（2026-11-27 用户确认），
 * 用"相对中位"的算法只在杆正好停在标定位置时才对；
 * 一旦上电时杆不在那个位置，行程就被压缩（实测只能输出 0 ~ -500）。
 *
 * 这里按绝对行程换算：raw 0..4095 → 0..1000‰，并且**限速**（见 stick_update）。
 * 约定：**上电时油门杆必须在最低**（不回中的杆天然满足）。
 */
int32_t stick_throttle_permille(void)
{
    return s_thr_pm;
}

const Stick *stick_get(StickId id)
{
    return &s_stick[id];
}

uint32_t stick_battery_mv(void)
{
    /* ADC 参考 3.3V，12 位；分压比 1:1，所以实际电压 x2 */
    uint32_t raw = adc_get(ADC_IDX_BAT);
    return (raw * 3300u * 2u) / 4095u;
}
