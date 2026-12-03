/* nRF51822 无线网桥 v0.1 —— RADIO 收包测试
 *
 * 目标：用 nRF24L01 兼容参数接收手柄发来的 16 字节包。
 *
 * 参数（必须和手柄端一致）：
 *   1Mbps / 信道 76 / 地址 NBPL1(0x4E 0x42 0x50 0x4C 0x31) / 16B 定长 / CRC16
 *
 * 调试关键：g_rx_count 每收到一包 +1，可用 pyOCD 直接读：
 *   python -m pyocd cmd -t nrf51822 -c "read32 0x20000000 16"
 */

#include "nrf51.h"
#include "timebase.h"
#include "batt.h"
#include "uart.h"

volatile uint32_t g_counter = 0;
volatile uint32_t g_hfclk_ok = 0;
volatile uint32_t g_blink = 0;
volatile uint32_t g_rx_count = 0;      /* CRC 通过的包数 */
volatile uint32_t g_end_count = 0;     /* RADIO 收到包尾的次数（地址匹配就算） */
volatile uint32_t g_crc_bad = 0;       /* 地址匹配但 CRC 错 */
volatile uint32_t g_radio_state = 0;   /* 最后一次读到的 RADIO STATE */
volatile uint32_t g_last_seq = 0;
volatile uint8_t  g_last_payload[16];

/* ---- RSSI 采样：判断"天线端到底有没有射频能量" ----
 * RSSISAMPLE 的单位是 dBm 的绝对值：90 表示 -90dBm（噪声底），
 * 50 表示 -50dBm（附近有发射源）。接收灵敏度约 -90dBm。
 */
volatile uint32_t g_rssi_last  = 0;      /* 最近一次采样 */
volatile uint32_t g_rssi_best  = 255;    /* 最强（数值最小）的一次 */
volatile uint32_t g_rssi_n     = 0;      /* 采样次数 */
volatile uint32_t g_rssi_end_ok = 0;     /* RSSIEND 正常回来的次数 */

/* ---- 全信道频谱扫描（诊断用） ----
 * 置 g_sweep_req=1 触发一次扫描，结果写进 g_sweep[0..80]：
 * 数值 = dBm 的绝对值（98 表示 -98dBm，越小表示信号越强）
 */
volatile uint32_t g_sweep_req   = 0;
volatile uint32_t g_sweep_round = 0;
volatile uint8_t  g_sweep[81];

/* ---- 运行时改地址字节序（诊断用） ----
 * 置 g_addr_var=0..3，再置 g_cfg_req=1，固件会重配地址并清零计数
 */
volatile uint32_t g_addr_var = 0;
volatile uint32_t g_lflen    = 0;    /* 0 = 无长度字段；6 = 有 9bit 控制字 */
volatile uint32_t g_cfg_req  = 0;
volatile uint32_t g_tx_test = 0;        /* 1 = 发送测试包（Test 1） */
volatile uint32_t g_tx_test_count = 0;  /* 尝试发送的次数 */
volatile uint32_t g_tx_test_ok = 0;     /* 真正看到 EVENTS_END 的次数 */
volatile uint32_t g_hold     = 0;       /* 1 = 锁在 ch76 连续采样 RSSI */
volatile uint32_t g_ch       = 76;   /* 运行时可改信道（默认 = RF_CHANNEL） */
volatile uint32_t g_endian   = 1;    /* 1 = 小端(LSB先)，0 = 大端(MSB先) */

#define LED_PIN        8     /* P0.08 = LED_B */
#define PIN_PA_RX_EN   19    /* P0.19 = nRF pin 27 -> RFX2401C RXEN（接收时为高） */
#define PIN_PA_TX_DIS  20    /* P0.20 = nRF pin 28 -> RFX2401C TXEN */

#ifndef PA_RX_LEVEL
#define PA_RX_LEVEL    1     /* P0.18 电平 */
#endif
#ifndef PA_TX_LEVEL
#define PA_TX_LEVEL    0     /* P0.19 电平 */
#endif

#define RF_CHANNEL     76

/* 地址字节顺序两种可能，用 -DADDR_VARIANT=n 切换：
 *   0：prefix=第一个上空的字节 0x4E，base=其余 4 字节
 *   1：反过来
 */
#ifndef ADDR_VARIANT
#define ADDR_VARIANT   0
#endif

#if ADDR_VARIANT == 0
/* 假设 prefix 先上空中 */
#  define ADDR_PREFIX  0x4E
#  define ADDR_BASE    0x314C5042UL   /* 内存顺序: 42 50 4C 31 */
#else
/* 假设 base 先上空中，prefix 最后 */
#  define ADDR_PREFIX  0x31
#  define ADDR_BASE    0x4C50424EUL   /* 内存顺序: 4E 42 50 4C */
#endif

/* 白化种子：nRF24L01 的白化 LFSR 用信道号作为初值 */
#ifndef WHITE_IV
#define WHITE_IV       RF_CHANNEL
#endif
#ifndef WHITE_EN
#define WHITE_EN       1
#endif

static void gpio_out(int pin, int high)
{
    NRF_GPIO->PIN_CNF[pin] = (1u << 0)      /* DIR = output */
                           | (1u << 1)      /* disconnect input */
                           | (0u << 2);
    if (high) {
        NRF_GPIO->OUTSET = (1u << pin);
    } else {
        NRF_GPIO->OUTCLR = (1u << pin);
    }
}

/* 接收缓冲区（必须 4 字节对齐） */
static uint8_t s_pkt[16] __attribute__((aligned(4)));

/* 发送缓冲区：nRF24 兼容包 = [LENGTH 1B][S1 1B][payload 16B] */
static uint8_t s_txpkt[18] __attribute__((aligned(4)));

/* ---------------- 包头格式（关键：nRF24L01 兼容） ----------------
 * 手册/头文件确认：
 *   PCNF0.S0LEN  = bit8，只有 1 位（0 或 1 字节）—— 前缀只有 1 个字节
 *   PCNF0.S1LEN  = bit19:16，4 位
 *   PCNF1.BALEN  = bit18:16（基地址字节数 4）
 *   PCNF1.ENDIAN = **bit24**，0=大端(MSB先发)，1=小端(LSB先发)
 *                  nRF24L01 是 LSB 先发，所以必须置 1
 *   PCNF1.WHITEEN= bit25
 */
static const uint8_t s_addr[5] = { 0x4E, 0x42, 0x50, 0x4C, 0x31 };

static void radio_restore_rx(void);

static void radio_send_test(void)
{
    /* nRF24L01+ 兼容发送包：
     *   5 字节地址 + 9bit 控制字（6bit LENGTH + 2bit PID + 1bit NO_ACK）
     *   + 16 字节 payload + CRC16
     * RAM 包格式 = [LENGTH][S1][payload...]，PACKETPTR 指向 LENGTH。
     */
    NRF_RADIO->TASKS_DISABLE = 1;
    for (volatile int i = 0; i < 1000 && (NRF_RADIO->STATE & 0x0F) != 0; i++) {
    }

    NRF_RADIO->MODE = 0;                       /* 1 Mbps */
    NRF_RADIO->FREQUENCY = RF_CHANNEL;         /* ch76 */
    NRF_RADIO->DATAWHITEIV = WHITE_IV & 0x7F;  /* 白化种子 = 76 */
    NRF_RADIO->SHORTS = 0;

    /* LFLEN=6, S0LEN=0, S1LEN=3 */
    NRF_RADIO->PCNF0 = (6u << 0) | (0u << 8) | (3u << 16);
    /* MAXLEN=16, STATLEN=0, BALEN=4, ENDIAN=g_endian, WHITEEN=1 */
    NRF_RADIO->PCNF1 = (16u << 0) | (0u << 8) | (4u << 16)
                     | ((g_endian & 1u) << 24) | (1u << 25);

    /* 5 字节地址：运行时用 g_addr_var 扫 4 种排列 */
    {
        uint32_t base, prefix;
        switch (g_addr_var & 3u) {
        case 0:   /* prefix=a0, base=a1..a4 */
            prefix = s_addr[0];
            base = (uint32_t)s_addr[1] | ((uint32_t)s_addr[2] << 8)
                 | ((uint32_t)s_addr[3] << 16) | ((uint32_t)s_addr[4] << 24);
            break;
        case 1:   /* prefix=a4, base=a0..a3 */
            prefix = s_addr[4];
            base = (uint32_t)s_addr[0] | ((uint32_t)s_addr[1] << 8)
                 | ((uint32_t)s_addr[2] << 16) | ((uint32_t)s_addr[3] << 24);
            break;
        case 2:   /* prefix=a0, base=a4..a1（nRF24：最后写入的字节最先上天） */
            prefix = s_addr[0];
            base = (uint32_t)s_addr[4] | ((uint32_t)s_addr[3] << 8)
                 | ((uint32_t)s_addr[2] << 16) | ((uint32_t)s_addr[1] << 24);
            break;
        default:  /* prefix=a4, base=a3..a0 */
            prefix = s_addr[4];
            base = (uint32_t)s_addr[3] | ((uint32_t)s_addr[2] << 8)
                 | ((uint32_t)s_addr[1] << 16) | ((uint32_t)s_addr[0] << 24);
            break;
        }
        NRF_RADIO->BASE0 = base;
        NRF_RADIO->PREFIX0 = (prefix << 0);
    }
    NRF_RADIO->TXADDRESS = 0;

    /* CRC16：poly 0x1021, init 0xFFFF，地址也参与 */
    NRF_RADIO->CRCCNF = 2;
    NRF_RADIO->CRCINIT = 0xFFFF;
    NRF_RADIO->CRCPOLY = 0x1021;

    /* RAM 包：[LENGTH=16][S1=0][payload 16] */
    s_txpkt[0] = 16;                        /* 6bit LENGTH */
    s_txpkt[1] = 0;                         /* 3bit S1: PID=0, NO_ACK=0 */
    s_txpkt[2] = 0xAA;                      /* magic */
    s_txpkt[3] = (uint8_t)(g_tx_test_count & 0xFF);
    for (int i = 4; i < 18; i++) {
        s_txpkt[i] = (uint8_t)(i * 7 + 3);
    }
    NRF_RADIO->PACKETPTR = (uint32_t)s_txpkt;

    /* 切到发射态：TXEN=1 使能发射，RXEN=0 关闭接收 */
    gpio_out(PIN_PA_RX_EN, 0);
    gpio_out(PIN_PA_TX_DIS, 1);

    NRF_RADIO->EVENTS_READY = 0;
    NRF_RADIO->EVENTS_END = 0;
    NRF_RADIO->TASKS_TXEN = 1;
    for (volatile int i = 0; i < 2000 && NRF_RADIO->EVENTS_READY == 0; i++) {
    }
    NRF_RADIO->TASKS_START = 1;
    for (volatile int i = 0; i < 2000 && NRF_RADIO->EVENTS_END == 0; i++) {
    }
    if (NRF_RADIO->EVENTS_END) {
        g_tx_test_ok++;                     /* 真正发完才计数 */
    }
    NRF_RADIO->EVENTS_END = 0;
    NRF_RADIO->EVENTS_READY = 0;

    /* 切回接收态（PCNF 保持上面的 nRF24 兼容配置） */
    gpio_out(PIN_PA_RX_EN, PA_RX_LEVEL);
    gpio_out(PIN_PA_TX_DIS, 0);
    radio_restore_rx();
}

static void radio_restore_rx(void)
{
    NRF_RADIO->TASKS_DISABLE = 1;
    for (volatile int i = 0; i < 1000 && (NRF_RADIO->STATE & 0x0F) != 0; i++) {
    }
    NRF_RADIO->FREQUENCY = g_ch;
    NRF_RADIO->EVENTS_READY = 0;
    NRF_RADIO->TASKS_RXEN = 1;
    for (volatile int i = 0; i < 2000 && NRF_RADIO->EVENTS_READY == 0; i++) {
    }
    NRF_RADIO->EVENTS_READY = 0;
    NRF_RADIO->TASKS_START = 1;
}

static void radio_apply_cfg(uint32_t lflen, uint32_t addr_var)
{
    uint32_t base, prefix;

    NRF_RADIO->TASKS_DISABLE = 1;

    /* LFLEN: 0 或 6；S0LEN=1（1 字节前缀）；S1LEN: 0 或 3 */
    NRF_RADIO->PCNF0 = ((lflen ? 6u : 0u) << 0)
                     | (1u << 8)
                     | ((lflen ? 3u : 0u) << 16);

    /* MAXLEN=16, STATLEN=16, BALEN=4, ENDIAN, WHITEEN=1 */
    NRF_RADIO->PCNF1 = 16u
                     | (16u << 8)
                     | (4u << 16)
                     | ((g_endian & 1u) << 24)
                     | (WHITE_EN ? (1u << 25) : 0u);

    switch (addr_var & 3u) {
    case 0:   /* 小端：PREFIX=a0，BASE 依次 a1..a4 */
        prefix = s_addr[0];
        base   = (uint32_t)s_addr[1] | ((uint32_t)s_addr[2] << 8)
               | ((uint32_t)s_addr[3] << 16) | ((uint32_t)s_addr[4] << 24);
        break;
    case 1:   /* PREFIX=a4，BASE 依次 a0..a3 */
        prefix = s_addr[4];
        base   = (uint32_t)s_addr[0] | ((uint32_t)s_addr[1] << 8)
               | ((uint32_t)s_addr[2] << 16) | ((uint32_t)s_addr[3] << 24);
        break;
    case 2:   /* PREFIX=a0，BASE 反序 a4..a1 */
        prefix = s_addr[0];
        base   = (uint32_t)s_addr[4] | ((uint32_t)s_addr[3] << 8)
               | ((uint32_t)s_addr[2] << 16) | ((uint32_t)s_addr[1] << 24);
        break;
    default:  /* PREFIX=a4，BASE 反序 a3..a0 */
        prefix = s_addr[4];
        base   = (uint32_t)s_addr[3] | ((uint32_t)s_addr[2] << 8)
               | ((uint32_t)s_addr[1] << 16) | ((uint32_t)s_addr[0] << 24);
        break;
    }

    NRF_RADIO->BASE0 = base;
    NRF_RADIO->PREFIX0 = prefix;
    NRF_RADIO->RXADDRESSES = 0x01;

    radio_restore_rx();
}

static void radio_init(void)
{
    NRF_RADIO->POWER = 1;

    /* 1Mbit GFSK */
    NRF_RADIO->MODE = 0;

    /* CRC16：poly 0x1021, init 0xFFFF（和 nRF24L01 一致）
     * CRCCNF.LEN=2 表示 2 字节 CRC；SKIPADDR=0 表示地址也参与 CRC
     * -DNO_CRC=1 时关闭 CRC，用来判断"信号有没有到" */
#ifndef NO_CRC
#define NO_CRC 0
#endif
    NRF_RADIO->CRCCNF = NO_CRC ? 0 : 2;
    NRF_RADIO->CRCINIT = 0xFFFF;
    NRF_RADIO->CRCPOLY = 0x1021;

    /* 信道与白化种子 */
    NRF_RADIO->FREQUENCY = RF_CHANNEL;
    NRF_RADIO->DATAWHITEIV = WHITE_IV & 0x7F;

    /* 只收不发 */
    NRF_RADIO->PACKETPTR = (uint32_t)s_pkt;
    NRF_RADIO->SHORTS = 0;

    /* 包头格式 + 地址（内部会 DISABLE -> 配置 -> 打开 RX） */
    radio_apply_cfg(0, 0);
}

/* 扫一遍 0~80 信道，每个信道取 20 次 RSSI 里最强的一次
 * （采样多才能抓到低占空比的发射） */
static void sweep_once(void)
{
    for (uint32_t ch = 0; ch <= 80u; ch++) {
        NRF_RADIO->TASKS_DISABLE = 1;
        NRF_RADIO->FREQUENCY = ch;
        NRF_RADIO->EVENTS_READY = 0;
        NRF_RADIO->TASKS_RXEN = 1;
        for (volatile int i = 0; i < 2000 && NRF_RADIO->EVENTS_READY == 0; i++) {
        }
        NRF_RADIO->EVENTS_READY = 0;
        NRF_RADIO->TASKS_START = 1;

        uint32_t best = 255;
        for (int k = 0; k < 20; k++) {
            NRF_RADIO->EVENTS_RSSIEND = 0;
            NRF_RADIO->TASKS_RSSISTART = 1;
            for (volatile int i = 0; i < 2000 && NRF_RADIO->EVENTS_RSSIEND == 0; i++) {
            }
            uint32_t r = NRF_RADIO->RSSISAMPLE;
            if (r < best) {
                best = r;
            }
        }
        g_sweep[ch] = (uint8_t)best;
    }
    g_sweep_round++;
}

int main(void)
{
    /* A1 抗干扰：P0.03 -> STM32 NRST，第一时间主动拉高，
     * 防止电机 EMI 把悬空的 NRST 拉低导致 STM32 随机复位（debug-log 第 20/22 条）。
     * 之后不能再对 P0.03 调 gpio_out。 */
    gpio_out(3, 1);

    /* A7 电源时序：P0.29 -> VEN_D，是两路 RT9193-3.3 的 EN 脚总开关。
     * 不拉高的话 U8(VCCNRF)/U9(VCC) 的 EN 悬空，电源轨不稳：
     * 实测解锁后 20% 油门（四路转）2.5 秒内就会 NRST 复位（debug-log #33）。
     * 必须紧跟着 NRST 一起配好。 */
    gpio_out(29, 1);

    /* 16MHz 晶振 */
    NRF_CLOCK->EVENTS_HFCLKSTARTED = 0;
    NRF_CLOCK->TASKS_HFCLKSTART = 1;
    for (volatile int i = 0; i < 100000 && NRF_CLOCK->EVENTS_HFCLKSTARTED == 0; i++) {
    }
    g_hfclk_ok = (NRF_CLOCK->EVENTS_HFCLKSTARTED != 0) ? 1 : 0;

    gpio_out(LED_PIN, 0);

    /* 打开收发放大器：接收态 = RXEN 高，TXEN 低 */
    gpio_out(PIN_PA_RX_EN, PA_RX_LEVEL);
    gpio_out(PIN_PA_TX_DIS, PA_TX_LEVEL);

    /* 尽早把 P0.05(VBAT_SINK) 拉低并建立第一次采样：
     * 板上 R3 下端没接地，P0.05 悬空时 P0.04 会看到接近电池的电压。 */
    batt_init();

    radio_init();

    /* 电池采样 + 本地串口上报（nRF51 -> STM32 USART2） */
    time_init();
    uart_init();

    /* 先发一帧，飞控上电后不用等 200ms 才看到电压 */
    uart_send_batt(g_batt_mv, (uint16_t)g_batt_raw, g_batt_pct, (uint8_t)g_batt_flags);

    for (;;) {
        uint32_t now = time_ms();

        if (g_tx_test) {
            /* 发送测试模式：每 100 ms 发一包 16 字节，供 Test 1 验证手柄 RX */
            static uint32_t s_last = 0;
            if ((uint32_t)(now - s_last) >= 100u) {
                s_last = now;
                radio_send_test();
                g_tx_test_count++;
            }
            /* 跳过 RX 处理，避免干扰 */
            continue;
        }

        /* 电池每 200ms 更新一次，更新后立刻排一帧上报 */
        if (batt_poll(now)) {
            uart_send_batt(g_batt_mv, (uint16_t)g_batt_raw,
                           g_batt_pct, (uint8_t)g_batt_flags);
        }
        uart_poll();

        /* DS1 (P0.08): drone state sent by the STM32 over USART2.
         *   1=armed solid, 4=failsafe 8 Hz, 0=disarmed 1 Hz,
         *   no valid state for >1 s -> 0.5 Hz heartbeat. */
        if (g_drone_state_ok && (int32_t)(now - g_drone_state_ms) < 1000) {
            if (g_drone_state == 1) {
                gpio_out(LED_PIN, 1);
            } else if (g_drone_state == 4) {
                gpio_out(LED_PIN, (now / 125u) & 1u);
            } else {
                gpio_out(LED_PIN, (now / 500u) & 1u);
            }
        } else {
            gpio_out(LED_PIN, (now / 1000u) & 1u);
        }

        g_counter++;
        g_radio_state = NRF_RADIO->STATE;

        /* 收到请求就重配地址/包格式，并清零计数 */
        if (g_cfg_req) {
            g_cfg_req = 0;
            radio_apply_cfg(g_lflen, g_addr_var);
            g_end_count = 0;
            g_crc_bad   = 0;
            g_rx_count  = 0;
            g_rssi_best = 255;
        }

        /* 常驻监听：锁在 ch76 高频采样，抓低占空比的发射 */
        if (g_hold) {
            NRF_RADIO->EVENTS_RSSIEND = 0;
            NRF_RADIO->TASKS_RSSISTART = 1;
            for (volatile int i = 0; i < 400 && NRF_RADIO->EVENTS_RSSIEND == 0; i++) {
            }
            uint32_t rh = NRF_RADIO->RSSISAMPLE;
            g_rssi_last = rh;
            g_rssi_n++;
            if (rh < g_rssi_best) {
                g_rssi_best = rh;
            }
            continue;
        }

        /* 收到请求就做一次全信道扫描，然后恢复 ch76 接收 */
        if (g_sweep_req) {
            g_sweep_req = 0;
            sweep_once();
            radio_restore_rx();
            continue;
        }

        /* 每 0x40000 次循环采一次 RSSI（RX 状态下随时可采） */
        if ((g_counter & 0x3FFFFu) == 0u) {
            NRF_RADIO->EVENTS_RSSIEND = 0;
            NRF_RADIO->TASKS_RSSISTART = 1;
            for (volatile int i = 0; i < 2000 && NRF_RADIO->EVENTS_RSSIEND == 0; i++) {
            }
            uint32_t r = NRF_RADIO->RSSISAMPLE;
            g_rssi_last = r;
            g_rssi_n++;
            if (NRF_RADIO->EVENTS_RSSIEND) {
                g_rssi_end_ok++;
            }
            if (r < g_rssi_best) {
                g_rssi_best = r;
            }
        }

        if (NRF_RADIO->EVENTS_END) {
            NRF_RADIO->EVENTS_END = 0;
            g_end_count++;
            if (NRF_RADIO->CRCSTATUS == 1) {          /* CRC 通过 */
                g_rx_count++;
                g_last_seq = s_pkt[1];
                for (int i = 0; i < 16; i++) {
                    g_last_payload[i] = s_pkt[i];
                }
            } else {
                g_crc_bad++;
            }
            NRF_RADIO->TASKS_START = 1;               /* 继续收下一包 */
        }
    }
}
