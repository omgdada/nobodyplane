#include "batt.h"
#include "nrf51.h"

#define BATT_PERIOD_MS   200u
#define BATT_AVG_N       8

volatile uint32_t g_batt_raw     = 0;
volatile int32_t  g_batt_pin_mv  = 0;
volatile int32_t  g_batt_mv      = 0;
volatile uint32_t g_batt_samples = 0;
volatile uint32_t g_batt_flags   = 0;
volatile uint8_t  g_batt_pct     = 0;

static uint32_t s_last_ms = 0;
static int32_t  s_filter  = 0;
static int      s_filter_valid = 0;

/* 单次转换（阻塞等待，约几十微秒） */
static uint16_t adc_once(void)
{
    NRF_ADC->EVENTS_END = 0;
    NRF_ADC->TASKS_START = 1;
    for (volatile int i = 0; i < 20000 && NRF_ADC->EVENTS_END == 0; i++) {
    }
    if (NRF_ADC->EVENTS_END == 0) {
        return 0;
    }
    NRF_ADC->EVENTS_END = 0;
    return (uint16_t)(NRF_ADC->RESULT & ADC_RESULT_RESULT_Msk);
}

void batt_init(void)
{
    /* 先把 P0.05(VBAT_SINK) 输出低：板上 R3 的下端没有接地，
     * 不拉低的话 R2/R3 只是串联到高阻输入，中点≈电池电压，分压不成立。 */
    NRF_GPIO->PIN_CNF[BATT_SINK_PIN] = (1u << 0) | (1u << 1);  /* DIR=out, disconnect input */
    NRF_GPIO->OUTCLR = (1u << BATT_SINK_PIN);

    /* 关掉 ADC 再配置（nRF51 要求 ENABLE=0 时改 CONFIG） */
    NRF_ADC->ENABLE = 0;

    /* 10 位 / 内部 1.2V 基准 / 输入 1/3 预分频（量程 3.6V）/ AIN5(P0.04) */
    NRF_ADC->CONFIG = (ADC_CONFIG_RES_10bit << ADC_CONFIG_RES_Pos)
                    | (ADC_CONFIG_INPSEL_AnalogInputOneThirdPrescaling << ADC_CONFIG_INPSEL_Pos)
                    | (ADC_CONFIG_REFSEL_VBG << ADC_CONFIG_REFSEL_Pos)
                    | (BATT_ADC_PSEL << ADC_CONFIG_PSEL_Pos)
                    | (ADC_CONFIG_EXTREFSEL_None << ADC_CONFIG_EXTREFSEL_Pos);

    NRF_ADC->ENABLE = 1;

    /* 第一批采样前先建立一个初值，避免 g_batt_mv 长时间为 0 */
    uint32_t sum = 0;
    for (int i = 0; i < BATT_AVG_N; i++) {
        sum += adc_once();
    }
    g_batt_raw = sum / BATT_AVG_N;
    g_batt_pin_mv = (int32_t)((g_batt_raw * BATT_ADC_FULL_MV + 511u) / 1023u);
    g_batt_mv = g_batt_pin_mv * BATT_DIV_NUM / BATT_DIV_DEN;
    s_filter = g_batt_mv;
    s_filter_valid = 1;

    g_batt_pct = (uint8_t)batt_pct_from_mv(g_batt_mv);
    g_batt_flags = BATT_F_VALID;
    g_batt_samples = 1;
    s_last_ms = 0;
}

int batt_pct_from_mv(int32_t mv)
{
    /* 1S LiPo 近似放电曲线（空载/轻载）。负载下电压会低一些，
     * 所以低电量判断宁早勿晚。 */
    static const int16_t table[][2] = {
        { 4200, 100 }, { 4100, 90 }, { 4000, 80 }, { 3900, 70 },
        { 3800, 60 },  { 3700, 50 }, { 3600, 40 }, { 3500, 30 },
        { 3400, 20 },  { 3300, 10 }, { 3200, 0 },
    };
    const int n = (int)(sizeof(table) / sizeof(table[0]));

    if (mv >= table[0][0]) {
        return 100;
    }
    if (mv <= table[n - 1][0]) {
        return 0;
    }
    for (int i = 0; i < n - 1; i++) {
        int32_t hi = table[i][0];
        int32_t lo = table[i + 1][0];
        if (mv <= hi && mv >= lo) {
            int32_t phi = table[i][1];
            int32_t plo = table[i + 1][1];
            return (int)(plo + (mv - lo) * (phi - plo) / (hi - lo));
        }
    }
    return 0;
}

/* 返回 1 = 有新电压值 */
int batt_poll(uint32_t now_ms)
{
    if ((uint32_t)(now_ms - s_last_ms) < BATT_PERIOD_MS) {
        return 0;
    }
    s_last_ms = now_ms;

    uint32_t sum = 0;
    for (int i = 0; i < BATT_AVG_N; i++) {
        sum += adc_once();
    }
    uint32_t raw = sum / BATT_AVG_N;

    int32_t pin_mv = (int32_t)((raw * BATT_ADC_FULL_MV + 511u) / 1023u);
    int32_t mv = pin_mv * BATT_DIV_NUM / BATT_DIV_DEN;

    /* 一阶低通：alpha = 1/8（200ms 一次 -> 时间常数约 1.6s） */
    if (!s_filter_valid) {
        s_filter = mv;
        s_filter_valid = 1;
    } else {
        s_filter += (mv - s_filter) / 8;
    }

    g_batt_raw = raw;
    g_batt_pin_mv = pin_mv;
    g_batt_mv = s_filter;
    g_batt_samples++;
    g_batt_pct = (uint8_t)batt_pct_from_mv(s_filter);

    uint32_t flags = BATT_F_VALID;

    /* 门限带 50mV 回差 */
    if (g_batt_flags & BATT_F_CRIT) {
        if (s_filter > BATT_CRIT_CLEAR_MV) {
            flags &= ~BATT_F_CRIT;
        } else {
            flags |= BATT_F_CRIT;
        }
    } else if (s_filter <= BATT_CRIT_MV) {
        flags |= BATT_F_CRIT;
    }

    if (g_batt_flags & BATT_F_LOW) {
        if (s_filter > BATT_LOW_CLEAR_MV) {
            flags &= ~BATT_F_LOW;
        } else {
            flags |= BATT_F_LOW;
        }
    } else if (s_filter <= BATT_LOW_MV) {
        flags |= BATT_F_LOW;
    }

    /* 电池 4.2V -> ADC 脚 2.1V，远低于 3.6V；读到 >3.5V 说明分压没接对 */
    if (pin_mv > BATT_ADC_FULL_MV - 50) {
        flags |= BATT_F_SAT;
    }

    g_batt_flags = flags;
    return 1;
}
