#include "nrf24.h"
#include "board.h"
#include "clock.h"

/* ---------------- nRF24L01+ 寄存器 ---------------- */
#define REG_CONFIG      0x00
#define REG_EN_AA       0x01
#define REG_EN_RXADDR   0x02
#define REG_SETUP_AW    0x03
#define REG_SETUP_RETR  0x04
#define REG_RF_CH       0x05
#define REG_RF_SETUP    0x06
#define REG_STATUS      0x07
#define REG_OBSERVE_TX  0x08
#define REG_RX_ADDR_P0  0x0A
#define REG_TX_ADDR     0x10
#define REG_RX_PW_P0    0x11
#define REG_FIFO_STATUS 0x17

#define CMD_R_REGISTER  0x00
#define CMD_W_REGISTER  0x20
#define CMD_W_TX_PAYLOAD 0xA0
#define CMD_R_RX_PAYLOAD 0x61
#define CMD_FLUSH_TX    0xE1
#define CMD_FLUSH_RX    0xE2
#define CMD_NOP         0xFF

#define STATUS_RX_DR    0x40
#define STATUS_TX_DS    0x20
#define STATUS_MAX_RT   0x10

/* Bounded TX wait: 100 x 20us = 2ms. The old 10ms timeout could starve the
 * lower-priority TLM/UI tasks when the RF stage was stuck. */
#ifndef NRF_TX_WAIT_ITERS
#define NRF_TX_WAIT_ITERS 100
#endif

const uint8_t NRF_ADDR[NRF_ADDR_LEN] = { 0x4E, 0x42, 0x50, 0x4C, 0x31 };  /* "NBPL1" */

static uint8_t  s_ok = 0;
static uint32_t s_sent = 0;
static uint32_t s_fail = 0;

/* ---- 发射诊断（2026-11-30 新增，SWD 可直接读）----
 *
 * 背景：手柄 U1 的 VDD_PA 键合断裂后，`nrf_send()` 仍然每帧返回"成功"——
 * 因为 EN_AA=0（关自动应答）时，TX_DS 只表示"芯片自己发完了"，
 * **不表示对面收到了**。所以要分开统计三类结果，才能看出射频到底行不行：
 *
 *   g_nrf_txds    发完（TX_DS）—— 芯片在动
 *   g_nrf_maxrt   重试用尽（MAX_RT）—— 只有开 EN_AA 才会出现
 *   g_nrf_timeout 等不到任何标志（超时）—— 芯片卡住/SPI 异常
 *   g_nrf_status        最后一次读到的 STATUS
 *   g_nrf_observe       OBSERVE_TX（PLOS_CNT / ARC_CNT）
 *   g_nrf_fifo          FIFO_STATUS（TX_FULL / TX_EMPTY）
 *   g_nrf_last_ms       最后一帧耗时（微秒级估算，0 = 没测）
 */
volatile uint32_t g_nrf_txds    = 0;
volatile uint32_t g_nrf_maxrt   = 0;
volatile uint32_t g_nrf_timeout = 0;
volatile uint32_t g_nrf_status  = 0;
volatile uint32_t g_nrf_observe = 0;
volatile uint32_t g_nrf_fifo    = 0;
volatile uint32_t g_nrf_last_us = 0;

/* ---------------- 硬件连接 ----------------
 * 使用板载 U1(nRF24L01)：
 *   CE = PA3, CSN = PA4, SCK = PA5, MISO = PA6, MOSI = PA7
 *
 * 注意：U1 的 VDD_PA(pin11) 实测 0.056V（正常 1.8V），内部 PA 级供电异常，
 * 所以手柄的 RFX2401C 一直被固定在接收态（TXEN≈0V）。
 * 硬件对策：把 RFX2401C 的 TXEN(U3 pin5) 飞线到 3.3V，RXEN(U3 pin6) 接地，
 * 强制功放工作在发射态。
 */
#define NRF_CSN_PORT  GPIOA
#define NRF_CSN_PIN   4
#define NRF_CE_PORT   GPIOA
#define NRF_CE_PIN    3

static void delay_us(uint32_t us)
{
    while (us--) {
        for (volatile int i = 0; i < 8; i++) {
        }
    }
}

#define CSN_LOW()   (NRF_CSN_PORT->BRR  = (1u << NRF_CSN_PIN))
#define CSN_HIGH()  (NRF_CSN_PORT->BSRR = (1u << NRF_CSN_PIN))
#define CE_LOW()    (NRF_CE_PORT->BRR   = (1u << NRF_CE_PIN))
#define CE_HIGH()   (NRF_CE_PORT->BSRR  = (1u << NRF_CE_PIN))

static uint8_t spi_xfer(uint8_t b)
{
    while ((SPI1->SR & SPI_SR_TXE) == 0) {
    }
    SPI1->DR = b;
    while ((SPI1->SR & SPI_SR_RXNE) == 0) {
    }
    return (uint8_t)SPI1->DR;
}

static void spi1_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN | RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN | RCC_APB2ENR_AFIOEN;

    /* PA5=SCK, PA7=MOSI：复用推挽 50MHz (0xB)；PA6=MISO：上拉输入 (0x8) */
    GPIOA->CRL = (GPIOA->CRL & ~(0xFu << 20)) | (0xBu << 20);
    GPIOA->CRL = (GPIOA->CRL & ~(0xFu << 28)) | (0xBu << 28);
    GPIOA->CRL = (GPIOA->CRL & ~(0xFu << 24)) | (0x8u << 24);

    /* 板载 U1：CSN=PA4, CE=PA3，推挽输出 2MHz */
    GPIOA->CRL = (GPIOA->CRL & ~(0xFu << 16)) | (0x2u << 16);
    GPIOA->CRL = (GPIOA->CRL & ~(0xFu << 12)) | (0x2u << 12);
    CSN_HIGH();
    CE_LOW();

    /* 主机 + 软件 NSS + 模式 0 + 72MHz/8 = 9MHz（nRF 上限 10MHz） */
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_BR_1;
    SPI1->CR1 |= SPI_CR1_SPE;
}

static uint8_t reg_read(uint8_t reg)
{
    CSN_LOW();
    spi_xfer((uint8_t)(CMD_R_REGISTER | reg));
    uint8_t v = spi_xfer(CMD_NOP);
    CSN_HIGH();
    return v;
}

static void reg_write(uint8_t reg, uint8_t val)
{
    CSN_LOW();
    spi_xfer((uint8_t)(CMD_W_REGISTER | reg));
    spi_xfer(val);
    CSN_HIGH();
}

static void buf_write(uint8_t reg, const uint8_t *buf, uint8_t len)
{
    CSN_LOW();
    spi_xfer((uint8_t)(CMD_W_REGISTER | reg));
    for (uint8_t i = 0; i < len; i++) {
        spi_xfer(buf[i]);
    }
    CSN_HIGH();
}

uint8_t nrf_read_reg(uint8_t reg)
{
    return reg_read(reg);
}

/* ---------------- 对外 ---------------- */

int nrf_init(void)
{
    spi1_init();
    CE_LOW();
    delay_us(5000);                 /* 上电稳定 */

    reg_write(REG_CONFIG, 0x0C);    /* 先断电配置 */
    delay_us(100);

    reg_write(REG_EN_AA,     0x00);   /* 关闭自动应答：控制包只要最新值 */
    reg_write(REG_EN_RXADDR, 0x01);
    reg_write(REG_SETUP_AW,  0x03);   /* 地址 5 字节 */
    reg_write(REG_SETUP_RETR, 0x00);  /* 不重传 */
    reg_write(REG_RF_CH,     NRF_CHANNEL);
    reg_write(REG_RF_SETUP,  0x06);   /* 1Mbps, 0dBm */
    buf_write(REG_TX_ADDR, NRF_ADDR, NRF_ADDR_LEN);
    buf_write(REG_RX_ADDR_P0, NRF_ADDR, NRF_ADDR_LEN);
    reg_write(REG_RX_PW_P0,  NRF_PAYLOAD);

    CSN_LOW(); spi_xfer(CMD_FLUSH_TX); CSN_HIGH();
    CSN_LOW(); spi_xfer(CMD_FLUSH_RX); CSN_HIGH();
    reg_write(REG_STATUS, 0x70);      /* 清所有中断标志 */

    /* 上电进入 TX 模式 */
    reg_write(REG_CONFIG, 0x0E);

    delay_us(2000);

    uint8_t cfg = reg_read(REG_CONFIG);
    uint8_t ch  = reg_read(REG_RF_CH);

    s_ok = (cfg == 0x0E && ch == NRF_CHANNEL) ? 1 : 0;
    return s_ok ? 0 : -1;
}

int nrf_send(const uint8_t *payload, uint8_t len)
{
    if (!s_ok) {
        return -2;
    }
    if (len > NRF_PAYLOAD) {
        len = NRF_PAYLOAD;
    }

    CE_LOW();
    /* 确保 TX 模式：从 mode 3（RX 测试）返回时 PRIM_RX 可能还是 1 */
    reg_write(REG_CONFIG, 0x0E);
    CSN_LOW();
    spi_xfer(CMD_W_TX_PAYLOAD);
    for (uint8_t i = 0; i < len; i++) {
        spi_xfer(payload[i]);
    }
    CSN_HIGH();

    reg_write(REG_STATUS, STATUS_TX_DS | STATUS_MAX_RT | STATUS_RX_DR);

    CE_HIGH();
    delay_us(15);
    CE_LOW();

    /* 等发送完成，最多约 2ms（见 NRF_TX_WAIT_ITERS） */
    for (int i = 0; i < NRF_TX_WAIT_ITERS; i++) {
        uint8_t st = reg_read(REG_STATUS);
        g_nrf_status = st;
        if (st & STATUS_TX_DS) {
            reg_write(REG_STATUS, STATUS_TX_DS);
            s_sent++;
            g_nrf_txds++;
            g_nrf_observe = reg_read(0x08);   /* OBSERVE_TX */
            g_nrf_fifo    = reg_read(REG_FIFO_STATUS);
            g_nrf_last_us = (uint32_t)i * 20u;
            return 0;
        }
        if (st & STATUS_MAX_RT) {
            reg_write(REG_STATUS, STATUS_MAX_RT);
            CSN_LOW(); spi_xfer(CMD_FLUSH_TX); CSN_HIGH();
            s_fail++;
            g_nrf_maxrt++;
            g_nrf_observe = reg_read(0x08);
            g_nrf_fifo    = reg_read(REG_FIFO_STATUS);
            g_nrf_last_us = (uint32_t)i * 20u;
            return -1;
        }
        delay_us(20);
    }

    CSN_LOW(); spi_xfer(CMD_FLUSH_TX); CSN_HIGH();
    s_fail++;
    g_nrf_timeout++;
    g_nrf_fifo = reg_read(REG_FIFO_STATUS);
    return -1;
}

/* ---------------- 硬件诊断用 ---------------- */

/* 直接控制 CE 脚高低。M1 模式用它输出 1Hz 方波，
 * 用万用表就能找出芯片的 pin 1（CE），再顺时针数到 pin 11。 */
void nrf_ce(int high)
{
    if (high) {
        CE_HIGH();
    } else {
        CE_LOW();
    }
}

/* 回到待机（切模式时先关掉 CE） */
void nrf_standby(void)
{
    CE_LOW();
}

/* 清空 TX FIFO 和标志位（M2 退出时用） */
void nrf_flush_tx(void)
{
    CSN_LOW();
    spi_xfer(CMD_FLUSH_TX);
    CSN_HIGH();
    reg_write(REG_STATUS, 0x70);
}

uint32_t nrf_sent(void)
{
    return s_sent;
}

uint32_t nrf_fail(void)
{
    return s_fail;
}

/* ---------------- 接收诊断（Test 1 用：nRF51 发测试包，手柄收）---- */
volatile uint32_t g_nrf_rx_count   = 0;   /* CRC 通过的包数 */
volatile uint32_t g_nrf_rx_rpd     = 0;   /* RPD（收到能量时为 1） */
volatile uint32_t g_nrf_rx_crc_bad = 0;   /* 地址匹配但 CRC 错 */
volatile uint32_t g_nrf_rx_status  = 0;   /* 最后一次 STATUS */
volatile uint32_t g_nrf_rx_config = 0;   /* 最后一次 CONFIG（确认 CRC/模式） */
volatile uint32_t g_nrf_rx_magic  = 0;   /* 收到的 payload[0]（Test 1 应为 0xAA） */
volatile uint32_t g_nrf_rx_seq    = 0;   /* 收到的 payload[1]（Test 1 序号） */
/* CRC 开关（诊断用）：1 = CRC 2 字节（默认，和机体一致）；0 = 关 CRC */
volatile uint32_t g_nrf_crc_en = 1;

void nrf_rx_mode(void)
{
    /* 切到 RX 模式：PRIM_RX=1 + PWR_UP=1 + CRC16 使能 */
    CE_LOW();
    reg_write(REG_CONFIG, g_nrf_crc_en ? 0x0F : 0x0B);       /* CRC on/off by g_nrf_crc_en */
    delay_us(2000);
    CSN_LOW(); spi_xfer(CMD_FLUSH_RX); CSN_HIGH();
    reg_write(REG_STATUS, 0x70);      /* 清 RX_DR/TX_DS/MAX_RT */
    CE_HIGH();                        /* RXEN 由 CE 高电平保持 */
}

int nrf_rx_poll(void)
{
    uint8_t st = reg_read(REG_STATUS);
    g_nrf_rx_status = st;              /* 诊断：STATUS 全字节 */
    g_nrf_rx_config = reg_read(REG_CONFIG);  /* 诊断：CONFIG（确认 CRC 开关） */
    if (st & STATUS_RX_DR) {
        /* 读出 payload（16 字节），记录前两字节用于确认是 Test 1 包 */
        uint8_t buf[NRF_PAYLOAD];
        CSN_LOW();
        spi_xfer(CMD_R_RX_PAYLOAD);
        for (int i = 0; i < NRF_PAYLOAD; i++) {
            buf[i] = spi_xfer(CMD_NOP);
        }
        CSN_HIGH();
        reg_write(REG_STATUS, STATUS_RX_DR);
        g_nrf_rx_count++;
        g_nrf_rx_magic = buf[0];
        g_nrf_rx_seq   = buf[1];
        /* RPD：bit0 = 1 表示收到能量（-64 dBm 以上） */
        uint8_t rpd = reg_read(0x09);
        if (rpd & 0x01) {
            g_nrf_rx_rpd = 1;
        }
        return 1;
    }
    /* 顺便采 RPD，确认链路上有没有能量 */
    uint8_t rpd = reg_read(0x09);
    if (rpd & 0x01) {
        g_nrf_rx_rpd = 1;
    }
    return 0;
}
