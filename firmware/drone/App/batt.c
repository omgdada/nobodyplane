#include "batt.h"
#include "board.h"
#include "clock.h"
#include "fc.h"
#include "motor.h"
#include "uart.h"

#include "stm32f4xx.h"

#define BATT_UART_TYPE      0x03
#define BATT_PAYLOAD_LEN    6
#define BATT_MAX_PAYLOAD    32
#define BATT_TIMEOUT_MS     1000u
#define BATT_RX_BUF         128

#define BATT_MV_MIN         2500
#define BATT_MV_MAX         4500
#define BATT_SPIKE_MV       1500    /* 相邻两帧跳变超过这个值才丢弃（1S 电池不可能） */

volatile int32_t  g_batt_low_mv  = 3500;
volatile int32_t  g_batt_crit_mv = 3300;
volatile uint32_t g_batt_prot_en = 0;
volatile int32_t  g_batt_sim_mv  = 0;

volatile uint32_t g_batt_land_delay_ms = 3000;
volatile uint32_t g_batt_land_ramp_ms  = 12000;
volatile uint32_t g_batt_land_hold_ms  = 8000;
volatile uint32_t g_batt_land_state    = 0;
volatile int32_t  g_batt_land_cap      = 2000;

#define BATT_LAND_CAP_START  2000
#define BATT_LAND_CAP_END    1100

volatile int32_t  g_batt_mv      = 0;
volatile int32_t  g_batt_mv_raw  = 0;
volatile uint32_t g_batt_adc_raw = 0;
volatile uint32_t g_batt_pct     = 0;
volatile uint32_t g_batt_flags   = 0;
volatile uint32_t g_batt_age_ms  = 0;
volatile uint32_t g_batt_frames  = 0;
volatile uint32_t g_batt_crc_err = 0;
volatile uint32_t g_batt_bad     = 0;
volatile uint32_t g_batt_spike   = 0;
volatile uint32_t g_batt_lost_cnt = 0;
volatile uint32_t g_batt_uart_err = 0;
volatile uint32_t g_batt_alarm_cnt = 0;
volatile uint32_t g_batt_cut_cnt  = 0;

/* ---------------- 分帧状态机 ---------------- */
enum {
    ST_H0 = 0,
    ST_H1,
    ST_LEN,
    ST_TYPE,
    ST_PAYLOAD,
    ST_CRC
};

static uint8_t  s_state = ST_H0;
static uint8_t  s_len = 0;
static uint8_t  s_type = 0;
static uint8_t  s_payload[BATT_MAX_PAYLOAD];
static uint8_t  s_idx = 0;

/* USART2 中断收字节：主循环 1kHz，而 115200 下每 87us 就来一个字节，
 * 轮询必然 ORE 丢字节（实测 5s 丢 10 次），所以必须用中断 + 环形缓冲。 */
static volatile uint8_t s_rxbuf[BATT_RX_BUF];
static volatile uint8_t s_rx_head = 0;
static volatile uint8_t s_rx_tail = 0;

static int      s_have = 0;
static int      s_stale = 1;
static uint32_t s_last_ms = 0;
static int32_t  s_filter = 0;
static uint32_t s_sim_last = 0;
static uint32_t s_land_t0 = 0;

/* ---------------- 工具 ---------------- */
static uint8_t crc8(const uint8_t *d, int n)
{
    uint8_t crc = 0;
    for (int i = 0; i < n; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x07u)
                                : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static int iabs32(int32_t v)
{
    return (v < 0) ? -v : v;
}

static int pct_from_mv(int32_t mv)
{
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
        if (mv <= table[i][0] && mv >= table[i + 1][0]) {
            int32_t hi = table[i][0], lo = table[i + 1][0];
            int32_t phi = table[i][1], plo = table[i + 1][1];
            return (int)(plo + (mv - lo) * (phi - plo) / (hi - lo));
        }
    }
    return 0;
}

/* ---------------- USART2 ---------------- */
static void gpio_af(GPIO_TypeDef *port, int pin, int af)
{
    port->MODER   = (port->MODER   & ~(3u << (pin * 2))) | (2u << (pin * 2));
    port->OSPEEDR = (port->OSPEEDR & ~(3u << (pin * 2))) | (2u << (pin * 2));
    port->PUPDR   = (port->PUPDR   & ~(3u << (pin * 2)));
    if (pin < 8) {
        port->AFR[0] = (port->AFR[0] & ~(0xFu << (pin * 4))) | ((uint32_t)af << (pin * 4));
    } else {
        port->AFR[1] = (port->AFR[1] & ~(0xFu << ((pin - 8) * 4))) | ((uint32_t)af << ((pin - 8) * 4));
    }
}

/* APB1 时钟：和 clock.c 的分频保持一致，不写死 48MHz，
 * 这样 CLK_MHZ=16（HSI 直跑）时串口也不会乱码。 */
static uint32_t pclk1_hz(void)
{
    uint32_t hz = clock_get_hz();
    uint32_t ppre = (RCC->CFGR & RCC_CFGR_PPRE1) >> RCC_CFGR_PPRE1_Pos;

    if (ppre & 4u) {                     /* 1xx: /2 /4 /8 /16 */
        hz >>= ((ppre & 3u) + 1u);
    }
    return hz;
}

static void usart2_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;

    gpio_af(NRF_TX_PORT, NRF_TX_PIN, 7);   /* PA2 = USART2_TX (AF7) */
    gpio_af(NRF_RX_PORT, NRF_RX_PIN, 7);   /* PA3 = USART2_RX (AF7) */

    /* 收脚上拉：nRF51 没上电/没接线时不乱收噪声 */
    NRF_RX_PORT->PUPDR = (NRF_RX_PORT->PUPDR & ~(3u << (NRF_RX_PIN * 2)))
                       | (1u << (NRF_RX_PIN * 2));

    /* 16 倍过采样时 BRR = fCK / baud（整数部分 + 4 位小数） */
    uint32_t pclk = pclk1_hz();
    uint32_t brr = (pclk + (LOG_BAUD / 2u)) / LOG_BAUD;
    USART2->BRR = (uint16_t)brr;
    USART2->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    USART2->CR3 = 0;                     /* 无硬件流控 */

    NVIC_ClearPendingIRQ(USART2_IRQn);
    NVIC_SetPriority(USART2_IRQn, 1);
    NVIC_EnableIRQ(USART2_IRQn);
}

/* Send the FC state to the nRF51 so it can drive DS1 (P0.08).
 * Called at 5 Hz from batt_tick(); the USART2 TX is otherwise idle. */
void batt_send_state(uint8_t state)
{
    uint8_t f[6];
    f[0] = 0xAA;
    f[1] = 0x55;
    f[2] = 1;               /* LEN */
    f[3] = 0x10;            /* TYPE = state */
    f[4] = state;           /* 0=disarmed, 1=armed, 4=failsafe */
    f[5] = crc8(&f[2], 3);

    for (int i = 0; i < 6; i++) {
        while ((USART2->SR & USART_SR_TXE) == 0) {
        }
        USART2->DR = f[i];
    }
}

/* 每次 RXNE 或错误中断：把字节放进环形缓冲，主循环慢慢解析。 */
void USART2_IRQHandler(void)
{
    uint32_t sr = USART2->SR;

    if (sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) {
        (void)USART2->DR;                /* 读 SR + DR 清标志 */
        g_batt_uart_err++;
        return;
    }

    if (sr & USART_SR_RXNE) {
        uint8_t b = (uint8_t)(USART2->DR & 0xFF);
        uint8_t next = (uint8_t)((s_rx_head + 1u) % BATT_RX_BUF);
        if (next == s_rx_tail) {
            g_batt_uart_err++;           /* 环形缓冲满：丢字节并计数 */
        } else {
            s_rxbuf[s_rx_head] = b;
            s_rx_head = next;
        }
    }
}

/* ---------------- 应用一帧 ---------------- */
static void apply_mv(int32_t mv, uint16_t raw, uint32_t pct, uint32_t sender_flags,
                     uint32_t now_ms)
{
    if (mv < BATT_MV_MIN || mv > BATT_MV_MAX) {
        g_batt_bad++;
        return;
    }

    /* 明显跳变先丢弃：电机启动瞬间的尖峰不应该被当成真实电量 */
    if (s_have && iabs32(mv - g_batt_mv_raw) > BATT_SPIKE_MV) {
        g_batt_spike++;
        return;
    }

    g_batt_mv_raw = mv;
    g_batt_adc_raw = raw;

    if (!s_have) {
        s_filter = mv;
    } else {
        s_filter += (mv - s_filter) / 4;   /* alpha = 1/4，约 0.8s 时间常数 */
    }
    g_batt_mv = s_filter;

    if (pct > 100u) {
        pct = 100u;
    }
    g_batt_pct = pct;

    /* 自己按滤波值重算告警位（带 50mV 回差），不完全依赖发送端 */
    uint32_t flags = BATT_F_VALID | (sender_flags & BATT_F_SAT);
    uint32_t prev = g_batt_flags;
    int32_t low = g_batt_low_mv;
    int32_t crit = g_batt_crit_mv;

    if ((prev & BATT_F_CRIT) && s_filter <= crit + 50) {
        flags |= BATT_F_CRIT;
    } else if (s_filter <= crit) {
        flags |= BATT_F_CRIT;
    }
    if (flags & BATT_F_CRIT) {
        flags |= BATT_F_LOW;
    } else if ((prev & BATT_F_LOW) && s_filter <= low + 50) {
        flags |= BATT_F_LOW;
    } else if (s_filter <= low) {
        flags |= BATT_F_LOW;
    }

    /* 首次进入低压 / 严重低压时记一次，主循环据此闪红灯 */
    if ((flags & BATT_F_CRIT) && !(prev & BATT_F_CRIT)) {
        g_batt_alarm_cnt++;
    } else if ((flags & BATT_F_LOW) && !(prev & BATT_F_LOW) && !(flags & BATT_F_CRIT)) {
        g_batt_alarm_cnt++;
    }

    g_batt_flags = flags;
    s_have = 1;
    s_stale = 0;
    s_last_ms = now_ms;
    g_batt_frames++;
}

static void apply_frame(uint32_t now_ms)
{
    if (s_type != BATT_UART_TYPE || s_len != BATT_PAYLOAD_LEN) {
        return;
    }
    uint16_t mv  = (uint16_t)(s_payload[0] | ((uint16_t)s_payload[1] << 8));
    uint16_t raw = (uint16_t)(s_payload[2] | ((uint16_t)s_payload[3] << 8));
    uint8_t  pct = s_payload[4];
    uint8_t  fl  = s_payload[5];
    apply_mv((int32_t)mv, raw, pct, fl, now_ms);
}

static void feed(uint8_t b, uint32_t now_ms)
{
    switch (s_state) {
    case ST_H0:
        if (b == 0xAA) {
            s_state = ST_H1;
        }
        break;

    case ST_H1:
        if (b == 0x55) {
            s_state = ST_LEN;
        } else if (b != 0xAA) {
            s_state = ST_H0;
        }
        break;

    case ST_LEN:
        if (b > BATT_MAX_PAYLOAD) {
            g_batt_bad++;
            s_state = ST_H0;
        } else {
            s_len = b;
            s_state = ST_TYPE;
        }
        break;

    case ST_TYPE:
        s_type = b;
        s_idx = 0;
        s_state = (s_len > 0) ? ST_PAYLOAD : ST_CRC;
        break;

    case ST_PAYLOAD:
        s_payload[s_idx++] = b;
        if (s_idx >= s_len) {
            s_state = ST_CRC;
        }
        break;

    default: {
        /* CRC8 覆盖 LEN / TYPE / PAYLOAD */
        uint8_t body[BATT_MAX_PAYLOAD + 2];
        body[0] = s_len;
        body[1] = s_type;
        for (int i = 0; i < s_len; i++) {
            body[2 + i] = s_payload[i];
        }
        if (crc8(body, s_len + 2) == b) {
            apply_frame(now_ms);
        } else {
            g_batt_crc_err++;
        }
        s_state = ST_H0;
        break;
    }
    }
}

/* ---------------- 严重低压缓降状态机 ---------------- */
static void land_reset(void)
{
    g_batt_land_state = 0;
    g_batt_land_cap   = BATT_LAND_CAP_START;
    g_thr_cap         = BATT_LAND_CAP_START;
    g_thr_cap_en      = 0;
}

/* ---------------- 对外接口 ---------------- */
void batt_init(void)
{
    s_state = ST_H0;
    s_have = 0;
    s_stale = 1;
    s_filter = 0;
    s_last_ms = 0;
    s_sim_last = 0;
    s_land_t0 = 0;
    s_rx_head = 0;
    s_rx_tail = 0;
    land_reset();

    g_batt_flags = 0;
    g_batt_age_ms = 0xFFFFFFFFu;

    usart2_init();
}

void batt_tick(uint32_t now_ms)
{
    /* 0. 每 200 ms 把飞控状态发给 nRF51，用来驱动 DS1（P0.08） */
    static uint32_t s_state_ms = 0;
    if ((now_ms - s_state_ms) >= 200u) {
        s_state_ms = now_ms;
        batt_send_state((uint8_t)g_fc_state);
    }

    /* 1. 解析中断缓冲里的字节 */
    while (s_rx_tail != s_rx_head) {
        uint8_t b = s_rxbuf[s_rx_tail];
        s_rx_tail = (uint8_t)((s_rx_tail + 1u) % BATT_RX_BUF);
        feed(b, now_ms);
    }

    /* 2. 台架模拟：没有 nRF51 固件时也能验证显示/告警/保护 */
    if (g_batt_sim_mv > 0 && (uint32_t)(now_ms - s_sim_last) >= 200u) {
        s_sim_last = now_ms;
        apply_mv(g_batt_sim_mv, 0,
                 (uint32_t)pct_from_mv(g_batt_sim_mv), BATT_F_VALID, now_ms);
    }

    /* 3. 超时：1 秒没有新帧就标记失效，但保留最后一次电压供显示 */
    if (g_batt_frames > 0) {
        g_batt_age_ms = now_ms - s_last_ms;
    }
    if (s_have) {
        uint32_t age = now_ms - s_last_ms;
        if (!s_stale && age > BATT_TIMEOUT_MS) {
            s_stale = 1;
            s_have = 0;                 /* 下一帧重新建立基线，避免尖峰过滤把真实跳变卡死 */
            g_batt_flags &= ~BATT_F_VALID;
            g_batt_lost_cnt++;
            log_printf("\r\n[BATT] 1s 没有收到电压帧（检查 nRF51 P0.30 -> PA3）\r\n");
        }
    }

    /* 4. 可选低压保护：严重低压 -> 限油门缓降 -> 保持 -> 停桨
     *
     * 只有 VALID + CRIT 才动作：链路超时后保留的最后一次电压不能拿来停桨。
     * 时序（默认）：等 3s -> 12s 把油门上限从 2000 线性降到 1100 ->
     *               保持 8s -> 上锁停桨。
     * 缓降期间横滚/俯仰/偏航仍然有效，飞行员可以操纵落地。
     */
    {
        int crit = ((g_batt_flags & (BATT_F_VALID | BATT_F_CRIT))
                    == (BATT_F_VALID | BATT_F_CRIT));

        if (!g_batt_prot_en || !fc_is_armed() || !crit) {
            if (g_batt_land_state != 0) {
                if (!g_batt_prot_en) {
                    log_printf("\r\n[BATT] 低压保护已关闭，取消缓降\r\n");
                } else if (!fc_is_armed()) {
                    log_printf("\r\n[BATT] 已上锁，取消缓降\r\n");
                } else if (!(g_batt_flags & BATT_F_VALID)) {
                    log_printf("\r\n[BATT] 电压数据失效，取消缓降\r\n");
                } else {
                    log_printf("\r\n[BATT] 电压恢复，取消缓降\r\n");
                }
                land_reset();
            }
            return;
        }

        switch (g_batt_land_state) {
        case 0:     /* 刚进入严重低压，先给飞行员反应时间 */
            g_batt_land_state = 1;
            s_land_t0 = now_ms;
            log_printf("\r\n[BATT] 严重低压 %ldmV，%lums 后开始限油门缓降\r\n",
                       (long)g_batt_mv, (unsigned long)g_batt_land_delay_ms);
            break;

        case 1:
            if ((uint32_t)(now_ms - s_land_t0) >= g_batt_land_delay_ms) {
                g_batt_land_state = 2;
                s_land_t0 = now_ms;
                g_thr_cap_en = 1;
                g_batt_land_cap = BATT_LAND_CAP_START;
                g_thr_cap = BATT_LAND_CAP_START;
                log_printf("[BATT] 开始缓降：油门上限 2000 -> %d\r\n",
                           BATT_LAND_CAP_END);
            }
            break;

        case 2: {   /* 线性降油门上限 */
            uint32_t ramp = g_batt_land_ramp_ms;
            if (ramp < 100u) {
                ramp = 100u;
            }
            uint32_t el = now_ms - s_land_t0;
            if (el >= ramp) {
                g_batt_land_cap = BATT_LAND_CAP_END;
                g_batt_land_state = 3;
                s_land_t0 = now_ms;
                log_printf("[BATT] 油门上限已降到 %d，保持 %lums\r\n",
                           BATT_LAND_CAP_END, (unsigned long)g_batt_land_hold_ms);
            } else {
                g_batt_land_cap = BATT_LAND_CAP_START
                                - (int32_t)((uint32_t)(BATT_LAND_CAP_START - BATT_LAND_CAP_END)
                                            * el / ramp);
            }
            g_thr_cap = g_batt_land_cap;
            break;
        }

        case 3:     /* 最低油门保持一段时间后停桨 */
            g_batt_land_cap = BATT_LAND_CAP_END;
            g_thr_cap = BATT_LAND_CAP_END;
            if ((uint32_t)(now_ms - s_land_t0) >= g_batt_land_hold_ms) {
                g_batt_cut_cnt++;
                log_printf("\r\n[BATT] 严重低压保护停桨（%ldmV）\r\n", (long)g_batt_mv);
                (void)fc_arm(0);
                motor_stop_all();
                land_reset();
            }
            break;

        default:
            land_reset();
            break;
        }
    }
}

void batt_print(void)
{
    const char *st = (g_batt_flags & BATT_F_VALID) ? "OK" : "STALE";
    if (g_batt_frames == 0 && g_batt_sim_mv == 0) {
        log_printf("batt: no data (frames=%lu crc=%lu bad=%lu uart_err=%lu)\r\n",
                   (unsigned long)g_batt_frames, (unsigned long)g_batt_crc_err,
                   (unsigned long)g_batt_bad, (unsigned long)g_batt_uart_err);
        return;
    }
    log_printf("batt: %ldmV (%ld.%02ldV) %lu%% %s | raw=%ldmV adc=%lu age=%lums\r\n",
               (long)g_batt_mv, (long)(g_batt_mv / 1000), (long)((g_batt_mv % 1000) / 10),
               (unsigned long)g_batt_pct, st,
               (long)g_batt_mv_raw, (unsigned long)g_batt_adc_raw,
               (unsigned long)g_batt_age_ms);
    log_printf("      flags=0x%02lX low=%ld crit=%ld prot=%lu frames=%lu lost=%lu sim=%ld\r\n",
               (unsigned long)g_batt_flags, (long)g_batt_low_mv, (long)g_batt_crit_mv,
               (unsigned long)g_batt_prot_en, (unsigned long)g_batt_frames,
               (unsigned long)g_batt_lost_cnt, (long)g_batt_sim_mv);
    log_printf("      land=%lu cap=%ld delay=%lums ramp=%lums hold=%lums cuts=%lu\r\n",
               (unsigned long)g_batt_land_state, (long)g_batt_land_cap,
               (unsigned long)g_batt_land_delay_ms, (unsigned long)g_batt_land_ramp_ms,
               (unsigned long)g_batt_land_hold_ms, (unsigned long)g_batt_cut_cnt);
}
