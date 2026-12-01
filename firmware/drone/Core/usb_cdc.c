#include "usb_cdc.h"
#include "board.h"
#include "clock.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ============================================================
 *  STM32F411 内置 USB OTG_FS（仅设备模式）+ CDC-ACM
 *  寄存器地址见 RM0383 第 30 章
 * ============================================================ */

#define USB_BASE      0x50000000UL
#define REG(off)      (*(volatile uint32_t *)(USB_BASE + (off)))

/* 全局寄存器 */
#define GOTGCTL       REG(0x000)
#define GAHBCFG       REG(0x008)
#define GUSBCFG       REG(0x00C)
#define GRSTCTL       REG(0x010)
#define GINTSTS       REG(0x014)
#define GINTMSK       REG(0x018)
#define GRXSTSP       REG(0x020)
#define GRXFSIZ       REG(0x024)
#define DIEPTXF0      REG(0x028)
#define DIEPTXF(n)    REG(0x104 + ((n) - 1) * 4)
#define GCCFG         REG(0x038)
#define DCFG          REG(0x800)
#define DCTL          REG(0x804)
#define DSTS          REG(0x808)
#define DIEPMSK       REG(0x810)
#define DOEPMSK       REG(0x814)
#define DAINT         REG(0x818)
#define DAINTMSK      REG(0x81C)

/* 端点寄存器（每个端点步长 0x20） */
#define DIEPCTL(n)    REG(0x900 + (n) * 0x20)
#define DIEPINT(n)    REG(0x908 + (n) * 0x20)
#define DIEPTSIZ(n)   REG(0x910 + (n) * 0x20)
#define DIEPDMA(n)    REG(0x914 + (n) * 0x20)
#define DOEPCTL(n)    REG(0xB00 + (n) * 0x20)
#define DOEPINT(n)    REG(0xB08 + (n) * 0x20)
#define DOEPTSIZ(n)   REG(0xB10 + (n) * 0x20)
#define DOEPDMA(n)    REG(0xB14 + (n) * 0x20)

/* 位定义（只列用到的） */
#define GINTSTS_USBRST   (1u << 12)
#define GINTSTS_ENUMDNE  (1u << 13)
#define GINTSTS_RXFLVL   (1u << 4)
#define GINTSTS_IEPINT   (1u << 18)
#define GINTSTS_OEPINT   (1u << 19)
#define GINTSTS_SUSP     (1u << 11)
#define GINTSTS_WKUPINT  (1u << 31)
#define GINTSTS_ERLYSUSP (1u << 10)

#define GUSBCFG_FDMOD    (1u << 30)
#define GUSBCFG_TRDT9    (9u << 10)
#define GRSTCTL_CSRST    (1u << 0)
#define GRSTCTL_RXFFLSH  (1u << 4)
#define GRSTCTL_TXFFLSH  (1u << 5)
#define GRSTCTL_AHBIDL   (1u << 31)
#define GAHBCFG_GINT     (1u << 0)
#define GAHBCFG_TXFELVL  (1u << 7)

#define DCFG_DSPD_FS     (3u << 0)
#define DCTL_SDIS        (1u << 1)
#define DCTL_PWRDWN      (1u << 0)

#define DIEPCTL_EPENA    (1u << 31)
#define DIEPCTL_CNAK     (1u << 26)
#define DIEPCTL_SNAK     (1u << 27)
#define DIEPCTL_SD0PID   (1u << 28)
#define DIEPCTL_STALL    (1u << 21)
#define DIEPCTL_TXFNUM(n) ((uint32_t)(n) << 22)
#define DIEPCTL_MPSIZ    0x7FFu
#define DIEPINT_XFRC     (1u << 0)
#define DOEPCTL_EPENA    (1u << 31)
#define DOEPCTL_CNAK     (1u << 26)
#define DOEPCTL_STALL    (1u << 21)
#define DOEPINT_XFRC     (1u << 0)
#define DOEPINT_SETUP    (1u << 3)

#define USB_EP0_MPS      64u
#define USB_EP_DATA_MPS  64u

/* ============================================================ */
/*  描述符                                                       */
/* ============================================================ */

static const uint8_t dev_desc[18] = {
    18, 0x01, 0x00, 0x02, 0x02, 0x00, 0x00, 64,
    0x83, 0x04,             /* VID 0x0483 (ST) */
    0x40, 0x57,             /* PID 0x5740 (虚拟串口) */
    0x00, 0x02,             /* bcdDevice 2.00 */
    1, 2, 3, 1              /* iMan / iProd / iSerial / 配置数 */
};

static const uint8_t cfg_desc[] = {
    /* 配置 */
    9, 0x02, 67, 0, 2, 1, 0, 0x80, 50,
    /* 接口 0：CDC 通信 */
    9, 0x04, 0, 0, 1, 0x02, 0x02, 0x01, 0,
    /* CDC 头 */
    5, 0x24, 0x00, 0x10, 0x01,
    /* 呼叫管理 */
    5, 0x24, 0x01, 0x00, 1,
    /* ACM */
    4, 0x24, 0x02, 0x02,
    /* 联合体 */
    5, 0x24, 0x06, 0, 1,
    /* 通知端点 EP3 IN */
    7, 0x05, 0x83, 0x03, 8, 0, 16,
    /* 接口 1：CDC 数据 */
    9, 0x04, 1, 0, 2, 0x0A, 0x00, 0x00, 0,
    /* 数据 IN EP1 */
    7, 0x05, 0x81, 0x02, 64, 0, 0,
    /* 数据 OUT EP2 */
    7, 0x05, 0x02, 0x02, 64, 0, 0,
};

static const uint8_t str_lang[4]   = { 4, 0x03, 0x09, 0x04 };
static const uint8_t str_man[26]   = { 26, 0x03,
    'n',0,'o',0,'b',0,'o',0,'d',0,'y',0,'p',0,'l',0,'a',0,'n',0,'e',0 };
static const uint8_t str_prod[30]  = { 30, 0x03,
    'D',0,'R',0,'O',0,'N',0,'E',0,' ',0,'C',0,'D',0,'C',0,' ',0 };
static const uint8_t str_ser[10]   = { 10, 0x03,
    '0',0,'0',0,'0',0,'1',0 };

/* ============================================================ */
/*  状态                                                         */
/* ============================================================ */

static volatile uint8_t s_configured = 0;
static volatile uint8_t s_address = 0;

/* EP0 控制传输 */
static uint8_t  s_setup[8];
static const uint8_t *s_tx_ptr = 0;
static uint16_t s_tx_len = 0;

/* CDC 行编码（主机设置，我们只回显） */
static uint8_t s_line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 };

/* 发送缓冲：主循环写，中断里取 */
#define TX_RING 1024
static volatile uint8_t  s_tx_buf[TX_RING];
static volatile uint16_t s_tx_head = 0, s_tx_tail = 0;
static uint8_t  s_tx_pkt[USB_EP_DATA_MPS];
static volatile uint16_t s_tx_pkt_len = 0;
static volatile uint8_t  s_tx_busy = 0;

/* 接收环形缓冲 */
#define RX_RING 512
static volatile uint8_t  s_rx_buf[RX_RING];
static volatile uint16_t s_rx_head = 0, s_rx_tail = 0;

/* ============================================================ */
/*  FIFO 访问                                                    */
/* ============================================================ */

static void fifo_write(uint8_t ep, const uint8_t *buf, uint32_t len)
{
    volatile uint32_t *fifo = (volatile uint32_t *)(USB_BASE + 0x1000 + ep * 0x1000u);
    uint32_t words = (len + 3u) / 4u;
    for (uint32_t i = 0; i < words; i++) {
        uint32_t v = 0;
        for (uint32_t b = 0; b < 4; b++) {
            uint32_t idx = i * 4 + b;
            if (idx < len) {
                v |= (uint32_t)buf[idx] << (8 * b);
            }
        }
        *fifo = v;
    }
}

static void fifo_read(uint8_t ep, uint8_t *buf, uint32_t len)
{
    volatile uint32_t *fifo = (volatile uint32_t *)(USB_BASE + 0x1000 + ep * 0x1000u);
    uint32_t words = (len + 3u) / 4u;
    for (uint32_t i = 0; i < words; i++) {
        uint32_t v = *fifo;
        for (uint32_t b = 0; b < 4; b++) {
            uint32_t idx = i * 4 + b;
            if (idx < len) {
                buf[idx] = (uint8_t)(v >> (8 * b));
            }
        }
    }
}

/* ============================================================ */
/*  端点操作                                                     */
/* ============================================================ */

static void ep0_send(const uint8_t *data, uint16_t len)
{
    s_tx_ptr = data;
    s_tx_len = len;

    uint32_t mps = USB_EP0_MPS;
    uint32_t pkt = (len + mps - 1) / mps;
    if (len == 0) {
        pkt = 1;
    }

    DIEPTSIZ(0) = (pkt << 19) | len;
    DIEPCTL(0) = (DIEPCTL(0) & ~(3u << 0)) | (0u << 0);   /* 清旧状态 */
    DIEPCTL(0) |= DIEPCTL_CNAK | DIEPCTL_EPENA;
}

static void ep0_recv_status(void)
{
    DOEPTSIZ(0) = (1u << 29) | 1u;      /* 1 个包，0 字节 */
    DOEPCTL(0) |= DOEPCTL_CNAK | DOEPCTL_EPENA;
}

static void ep0_stall(void)
{
    DIEPCTL(0) |= DIEPCTL_STALL;
    DOEPCTL(0) |= DOEPCTL_STALL;
}

/* 把发送缓冲里的一段送给 EP1 */
static void cdc_kick_tx(void)
{
    if (s_tx_busy) {
        return;
    }
    uint16_t n = 0;
    while (n < USB_EP_DATA_MPS && s_tx_tail != s_tx_head) {
        s_tx_pkt[n++] = s_tx_buf[s_tx_tail];
        s_tx_tail = (uint16_t)((s_tx_tail + 1u) % TX_RING);
    }
    if (n == 0) {
        return;
    }
    s_tx_pkt_len = n;
    s_tx_busy = 1;

    DIEPTSIZ(1) = n;
    DIEPCTL(1) |= DIEPCTL_CNAK | DIEPCTL_EPENA;
}

/* 准备好接收一个 OUT 包 */
static void cdc_arm_rx(void)
{
    DOEPTSIZ(2) = (1u << 19) | USB_EP_DATA_MPS;   /* 1 个包 */
    DOEPCTL(2) |= DOEPCTL_CNAK | DOEPCTL_EPENA;
}

/* ============================================================ */
/*  标准请求处理                                                 */
/* ============================================================ */

static void handle_setup(void)
{
    uint8_t  bmRequestType = s_setup[0];
    uint8_t  bRequest      = s_setup[1];
    uint16_t wValue        = (uint16_t)(s_setup[2] | (s_setup[3] << 8));
    uint16_t wIndex        = (uint16_t)(s_setup[4] | (s_setup[5] << 8));
    uint16_t wLength       = (uint16_t)(s_setup[6] | (s_setup[7] << 8));
    (void)wIndex;

    /* 标准请求 */
    if ((bmRequestType & 0x60) == 0x00) {
        switch (bRequest) {
        case 0x00:                                  /* GET_STATUS */
        {
            static uint8_t st[2] = { 0, 0 };
            ep0_send(st, 2);
            return;
        }
        case 0x01:                                  /* CLEAR_FEATURE */
            ep0_recv_status();
            return;
        case 0x03:                                  /* SET_FEATURE */
            ep0_recv_status();
            return;
        case 0x05:                                  /* SET_ADDRESS */
            s_address = (uint8_t)(wValue & 0x7F);
            DCFG = (DCFG & ~0x7F8u) | ((uint32_t)s_address << 4);
            ep0_recv_status();
            return;
        case 0x06:                                  /* GET_DESCRIPTOR */
        {
            uint8_t type = (uint8_t)(wValue >> 8);
            uint8_t idx  = (uint8_t)(wValue & 0xFF);
            const uint8_t *p = 0;
            uint16_t len = 0;

            if (type == 0x01) {
                p = dev_desc; len = sizeof(dev_desc);
            } else if (type == 0x02) {
                p = cfg_desc; len = sizeof(cfg_desc);
            } else if (type == 0x03) {
                if (idx == 0)      { p = str_lang; len = sizeof(str_lang); }
                else if (idx == 1) { p = str_man;  len = sizeof(str_man); }
                else if (idx == 2) { p = str_prod; len = sizeof(str_prod); }
                else               { p = str_ser;  len = sizeof(str_ser); }
            }

            if (p == 0) {
                ep0_stall();
                return;
            }
            if (wLength < len) {
                len = wLength;
            }
            ep0_send(p, len);
            return;
        }
        case 0x09:                                  /* SET_CONFIGURATION */
            s_configured = (wValue != 0) ? 1 : 0;
            if (s_configured) {
                /* 使能 EP1 IN / EP2 OUT */
                DIEPCTL(1) = DIEPCTL_TXFNUM(1) | USB_EP_DATA_MPS
                           | DIEPCTL_SD0PID | DIEPCTL_CNAK | DIEPCTL_EPENA;
                DOEPCTL(2) = USB_EP_DATA_MPS | DOEPCTL_CNAK | DOEPCTL_EPENA;
                cdc_arm_rx();
            }
            ep0_recv_status();
            return;
        case 0x0A:                                  /* GET_INTERFACE */
            ep0_send((const uint8_t *)"\0", 1);
            return;
        case 0x0B:                                  /* SET_INTERFACE */
            ep0_recv_status();
            return;
        default:
            ep0_stall();
            return;
        }
    }

    /* CDC 类请求 */
    if (bmRequestType == 0x21 && bRequest == 0x20) {        /* SET_LINE_CODING */
        /* 数据阶段由后面的 OUT 包填进来，这里先接收 */
        DOEPTSIZ(0) = (1u << 19) | 7u;
        DOEPCTL(0) |= DOEPCTL_CNAK | DOEPCTL_EPENA;
        return;
    }
    if (bmRequestType == 0xA1 && bRequest == 0x21) {        /* GET_LINE_CODING */
        ep0_send(s_line_coding, 7);
        return;
    }
    if (bmRequestType == 0x21 && bRequest == 0x22) {        /* SET_CONTROL_LINE_STATE */
        ep0_recv_status();
        return;
    }
    if (bmRequestType == 0x21 && bRequest == 0x23) {        /* SEND_BREAK */
        ep0_recv_status();
        return;
    }

    ep0_stall();
}

/* ============================================================ */
/*  中断                                                         */
/* ============================================================ */

void OTG_FS_IRQHandler(void)
{
    uint32_t gint = GINTSTS;

    /* 复位 */
    if (gint & GINTSTS_USBRST) {
        GINTSTS = GINTSTS_USBRST;
        s_configured = 0;
        s_address = 0;
        s_tx_busy = 0;
        s_tx_head = s_tx_tail = 0;
        s_rx_head = s_rx_tail = 0;

        /* 只保留 EP0 */
        for (int i = 1; i < 4; i++) {
            DIEPCTL(i) = 0;
            DOEPCTL(i) = 0;
        }
        /* 清空所有 FIFO */
        GRSTCTL |= GRSTCTL_RXFFLSH;
        while (GRSTCTL & GRSTCTL_RXFFLSH) {
        }
        GRSTCTL = (16u << 6) | GRSTCTL_TXFFLSH;
        while (GRSTCTL & GRSTCTL_TXFFLSH) {
        }
        DOEPMSK |= DOEPINT_SETUP;
        DOEPCTL(0) = USB_EP0_MPS;
        DIEPCTL(0) = USB_EP0_MPS;
    }

    /* 枚举完成 */
    if (gint & GINTSTS_ENUMDNE) {
        GINTSTS = GINTSTS_ENUMDNE;
        DCFG = (DCFG & ~3u) | DCFG_DSPD_FS;
        DIEPCTL(0) = USB_EP0_MPS;
        DOEPCTL(0) = USB_EP0_MPS;
    }

    /* 接收 FIFO 非空 */
    if (gint & GINTSTS_RXFLVL) {
        GINTMSK &= ~GINTSTS_RXFLVL;
        for (;;) {
            uint32_t sts = GRXSTSP;
            uint32_t ep  = sts & 0xF;
            uint32_t len = (sts >> 4) & 0x7FF;
            uint32_t pkt = (sts >> 17) & 0xF;

            if (ep == 0 && pkt == 4) {              /* SETUP */
                fifo_read(0, s_setup, 8);
                handle_setup();
            } else if (ep == 0 && pkt == 2) {       /* EP0 IN 完成 */
                /* 由 IEPINT 处理 */
            } else if (ep == 0 && pkt == 1) {       /* EP0 OUT 数据（SET_LINE_CODING 等） */
                if (len > sizeof(s_line_coding)) {
                    len = sizeof(s_line_coding);
                }
                fifo_read(0, s_line_coding, len);
            } else if (ep == 2 && pkt == 1) {       /* EP2 数据 */
                uint8_t tmp[USB_EP_DATA_MPS];
                fifo_read(2, tmp, len);
                for (uint32_t i = 0; i < len; i++) {
                    uint16_t next = (uint16_t)((s_rx_head + 1u) % RX_RING);
                    if (next != s_rx_tail) {
                        s_rx_buf[s_rx_head] = tmp[i];
                        s_rx_head = next;
                    }
                }
                cdc_arm_rx();
            } else if (pkt == 3) {                  /* OUT 传输完成 */
                if (ep == 0) {
                    ep0_recv_status();
                } else if (ep == 2) {
                    cdc_arm_rx();
                }
            } else if (pkt == 6) {                  /* SETUP 数据阶段 */
                fifo_read(0, s_setup, len);
            } else {
                break;
            }
            if ((GINTSTS & GINTSTS_RXFLVL) == 0) {
                break;
            }
        }
        GINTMSK |= GINTSTS_RXFLVL;
    }

    /* IN 端点 */
    if (gint & GINTSTS_IEPINT) {
        uint32_t aint = DAINT & 0xFFFFu;
        for (int ep = 0; ep < 4; ep++) {
            if ((aint & (1u << ep)) == 0) {
                continue;
            }
            uint32_t ip = DIEPINT(ep);
            DIEPINT(ep) = ip;

            if ((ip & DIEPINT_XFRC) == 0) {
                continue;
            }

            if (ep == 0) {
                /* 控制传输的数据段：继续发剩余数据 */
                if (s_tx_len > USB_EP0_MPS) {
                    s_tx_len -= USB_EP0_MPS;
                    s_tx_ptr += USB_EP0_MPS;
                    uint16_t left = s_tx_len;
                    uint32_t pkt = (left + USB_EP0_MPS - 1) / USB_EP0_MPS;
                    DIEPTSIZ(0) = (pkt << 19) | left;
                    DIEPCTL(0) |= DIEPCTL_CNAK | DIEPCTL_EPENA;
                } else {
                    s_tx_len = 0;
                    /* 短包/整包之后等主机的状态阶段 */
                }
            } else if (ep == 1) {
                s_tx_busy = 0;
                cdc_kick_tx();
            }
        }
    }

    /* OUT 端点 */
    if (gint & GINTSTS_OEPINT) {
        uint32_t aint = (DAINT >> 16) & 0xFFFFu;
        for (int ep = 0; ep < 4; ep++) {
            if ((aint & (1u << ep)) == 0) {
                continue;
            }
            uint32_t op = DOEPINT(ep);
            DOEPINT(ep) = op;

            if (ep == 0 && (op & DOEPINT_SETUP)) {
                DOEPCTL(0) |= DOEPCTL_CNAK;
            }
        }
    }

    /* 只清我们处理过的中断标志，别乱写保留位 */
    GINTSTS = GINTSTS_USBRST | GINTSTS_ENUMDNE | GINTSTS_IEPINT
            | GINTSTS_OEPINT | GINTSTS_SUSP | GINTSTS_WKUPINT;
}

/* ============================================================ */
/*  对外接口                                                     */
/* ============================================================ */

void usb_init(void)
{
    /* 1. 时钟：OTG_FS 在 AHB2 */
    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;

    /* 2. PA11 = DM, PA12 = DP，复用 AF10 */
    GPIOA->MODER = (GPIOA->MODER & ~((3u << 22) | (3u << 24)))
                 | (2u << 22) | (2u << 24);
    GPIOA->OSPEEDR |= (3u << 22) | (3u << 24);
    GPIOA->PUPDR = (GPIOA->PUPDR & ~((3u << 22) | (3u << 24)));
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~((0xFu << 12) | (0xFu << 16)))
                  | (10u << 12) | (10u << 16);

    /* 3. 软复位内核 */
    GRSTCTL |= GRSTCTL_CSRST;
    while (GRSTCTL & GRSTCTL_CSRST) {
    }
    while ((GRSTCTL & GRSTCTL_AHBIDL) == 0) {
    }

    /* 4. 强制设备模式，USB 收发延迟 */
    GUSBCFG |= GUSBCFG_FDMOD | GUSBCFG_TRDT9;

    /* 5. 设备配置：全速，地址 0 */
    DCFG = DCFG_DSPD_FS;

    /* 关键：GCCFG 的 PWRDWN(bit16) 必须清零，否则收发器一直掉电；
     * 同时置 NOVBUSSENS(bit21)，否则芯片等 PA9 上的 VBUS 检测，永远不连上总线。 */
    GCCFG &= ~(1u << 16);      /* PWRDWN = 0，给收发器供电 */
    GCCFG |=  (1u << 21);      /* NOVBUSSENS = 1，忽略 VBUS 检测 */

    /* 6. FIFO 分配（共 320 个 32bit 字）
     *    RX 128 / EP0 TX 64 / EP1 TX 64 / EP3 TX 32  = 288
     */
    GRXFSIZ  = 128;
    DIEPTXF0 = (64u << 16) | 128;
    DIEPTXF(1) = (64u << 16) | 192;
    DIEPTXF(3) = (32u << 16) | 256;

    /* 7. 端点 0 */
    DIEPCTL(0) = USB_EP0_MPS;
    DOEPCTL(0) = USB_EP0_MPS;

    /* 8. 中断掩码 */
    DIEPMSK  = DIEPINT_XFRC;
    DOEPMSK  = DOEPINT_XFRC | DOEPINT_SETUP;
    DAINTMSK = 0x00010001u;   /* EP0 IN + EP0 OUT */

    GINTMSK = GINTSTS_USBRST | GINTSTS_ENUMDNE | GINTSTS_RXFLVL
            | GINTSTS_IEPINT | GINTSTS_OEPINT | GINTSTS_SUSP | GINTSTS_WKUPINT;
    GAHBCFG |= GAHBCFG_GINT | GAHBCFG_TXFELVL;

    /* 9. 接上总线 */
    DCTL &= ~DCTL_SDIS;

    NVIC_EnableIRQ(OTG_FS_IRQn);
}

void usb_poll(void)
{
    if (s_configured) {
        cdc_kick_tx();
    }
}

int usb_ready(void)
{
    return s_configured != 0;
}

int usb_write(const char *data, int len)
{
    int written = 0;
    for (int i = 0; i < len; i++) {
        uint16_t next = (uint16_t)((s_tx_head + 1u) % TX_RING);
        if (next == s_tx_tail) {
            break;
        }
        s_tx_buf[s_tx_head] = (uint8_t)data[i];
        s_tx_head = next;
        written++;
    }
    if (s_configured) {
        cdc_kick_tx();
    }
    return written;
}

void usb_printf(const char *fmt, ...)
{
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    usb_write(buf, (int)strlen(buf));
}

int usb_available(void)
{
    return (int)((s_rx_head + RX_RING - s_rx_tail) % RX_RING);
}

int usb_read(char *buf, int max)
{
    int n = 0;
    while (n < max && s_rx_tail != s_rx_head) {
        buf[n++] = (char)s_rx_buf[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1u) % RX_RING);
    }
    return n;
}
