#ifndef NRF24_H
#define NRF24_H

#include <stdint.h>

/* nRF24L01+ 驱动（手柄板：SPI1 + CE=PA3 + CSN=PA4）
 *
 * 参数按 docs/protocol.md：
 *   1Mbps / 信道 76 / 地址 5 字节 / 16 字节定长包 / CRC 2 字节
 */

#define NRF_CHANNEL   76
#define NRF_ADDR_LEN  5
#define NRF_PAYLOAD   16

extern const uint8_t NRF_ADDR[NRF_ADDR_LEN];

/* 返回 0 = 初始化成功（读回 CONFIG 与写入一致），负数 = 失败 */
int nrf_init(void);

/* 读寄存器（用于自检/诊断） */
uint8_t nrf_read_reg(uint8_t reg);

/* 发送一包（阻塞等待 TX_DS，超时约 2ms；见 nrf24.c NRF_TX_WAIT_ITERS）
 * 返回 0 = 发送完成，-1 = 超时/MAX_RT，-2 = 未初始化 */
int nrf_send(const uint8_t *payload, uint8_t len);

/* 切换到接收模式（PRIM_RX=1，CE 保持高） */
void nrf_rx_mode(void);

/* 轮询接收：收到包就计数，返回 1 表示收到一包 */
int nrf_rx_poll(void);

/* 统计 */
uint32_t nrf_sent(void);
uint32_t nrf_fail(void);

/* Test 1 诊断锚点（SWD 可读） */
extern volatile uint32_t g_nrf_rx_count;
extern volatile uint32_t g_nrf_rx_rpd;
extern volatile uint32_t g_nrf_rx_crc_bad;
extern volatile uint32_t g_nrf_crc_en;
extern volatile uint32_t g_nrf_rx_magic;   /* payload[0]，Test 1 应为 0xAA */
extern volatile uint32_t g_nrf_rx_seq;     /* payload[1]，Test 1 序号 */

/* ---- 发射诊断（SWD 可读，2026-11-30）----
 * 关自动应答时 TX_DS 只表示"芯片自己发完"，不代表对面收到；
 * 所以把三类结果分开计数，换芯片前后可以直接对比。 */
extern volatile uint32_t g_nrf_txds;     /* 发完次数 */
extern volatile uint32_t g_nrf_maxrt;    /* 重试用尽（需 EN_AA） */
extern volatile uint32_t g_nrf_timeout;  /* 等不到标志（芯片卡住） */
extern volatile uint32_t g_nrf_status;   /* 最后一次 STATUS */
extern volatile uint32_t g_nrf_observe;  /* OBSERVE_TX */
extern volatile uint32_t g_nrf_fifo;     /* FIFO_STATUS */
extern volatile uint32_t g_nrf_last_us;  /* 最后一帧耗时估计 */

/* ---------------- 硬件诊断 ----------------
 * M1：nrf_ce() 直接控制 CE 脚，可按 1Hz 方波输出，用来定位芯片 pin 1
 * M2：由 main.c 在循环里连续调用 nrf_send() 打满占空比
 */
void nrf_ce(int high);
void nrf_standby(void);
void nrf_flush_tx(void);

#endif /* NRF24_H */
