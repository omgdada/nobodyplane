#include "baro.h"
#include "baro_calc.h"
#include "i2c.h"
#include "uart.h"

/* BMP280 寄存器 */
#define REG_CALIB   0x88u  /* 0x88..0xA1，24 字节标定系数 */
#define REG_CHIP_ID 0xD0u
#define REG_RESET   0xE0u
#define REG_CTRL    0xF4u
#define REG_CONFIG  0xF5u
#define REG_DATA    0xF7u

#define CHIP_ID_BMP280 0x58u

volatile uint32_t g_baro_ok = 0;
volatile uint32_t g_baro_addr = 0;
volatile uint32_t g_baro_pa = 0;
volatile int32_t  g_baro_tc = 0;
volatile uint32_t g_baro_fail = 0;

static baro_cal_t s_cal;
static int32_t    s_t_fine = 0;

static int32_t be16(const uint8_t *p)
{
    return (int32_t)(((uint16_t)p[0] << 8) | p[1]);
}

/* 读 24 字节标定并按 BMP280 手册的顺序拆包（T1,T2,T3,P1..P9） */
static int read_calib(uint8_t addr)
{
    uint8_t b[24];

    if (i2c_read_reg(addr, REG_CALIB, b, 24) != 0) {
        return -1;
    }

    s_cal.t1 = (uint16_t)be16(&b[0]);
    s_cal.t2 = (int16_t)be16(&b[2]);
    s_cal.t3 = (int16_t)be16(&b[4]);
    s_cal.p1 = (uint16_t)be16(&b[6]);
    s_cal.p2 = (int16_t)be16(&b[8]);
    s_cal.p3 = (int16_t)be16(&b[10]);
    s_cal.p4 = (int16_t)be16(&b[12]);
    s_cal.p5 = (int16_t)be16(&b[14]);
    s_cal.p6 = (int16_t)be16(&b[16]);
    s_cal.p7 = (int16_t)be16(&b[18]);
    s_cal.p8 = (int16_t)be16(&b[20]);
    s_cal.p9 = (int16_t)be16(&b[22]);

    /* 标定值全 0 / 全 0xFF 说明读到了空总线 */
    if (s_cal.t1 == 0u || s_cal.t1 == 0xFFFFu || s_cal.p1 == 0u || s_cal.p1 == 0xFFFFu) {
        return -2;
    }
    return 0;
}

int baro_init(void)
{
    static const uint8_t addrs[2] = { 0x76u, 0x77u };
    uint8_t id = 0;

    g_baro_ok = 0;
    g_baro_addr = 0;

    for (int i = 0; i < 2; i++) {
        uint8_t a = addrs[i];

        if (i2c_read_reg8(a, REG_CHIP_ID, &id) != 0 || id != CHIP_ID_BMP280) {
            continue;
        }
        if (read_calib(a) != 0) {
            continue;
        }

        /* osrs_T x2, osrs_P x16, normal mode；IIR 系数 4，t_sb 0.5 ms */
        if (i2c_write_reg8(a, REG_CONFIG, 0x08u) != 0) {
            continue;
        }
        if (i2c_write_reg8(a, REG_CTRL, 0x57u) != 0) {
            continue;
        }

        g_baro_addr = a;
        g_baro_ok = 1;
        g_baro_fail = 0;
        return 0;
    }

    return -1;
}

int baro_read(void)
{
    uint8_t b[6];
    int32_t adc_p, adc_t;

    if (!g_baro_ok) {
        return -1;
    }

    if (i2c_read_reg((uint8_t)g_baro_addr, REG_DATA, b, 6) != 0) {
        g_baro_fail++;
        return -2;
    }

    adc_p = ((int32_t)b[0] << 12) | ((int32_t)b[1] << 4) | (b[2] >> 4);
    adc_t = ((int32_t)b[3] << 12) | ((int32_t)b[4] << 4) | (b[5] >> 4);

    g_baro_tc = baro_calc_temp(adc_t, &s_cal, &s_t_fine);
    g_baro_pa = baro_calc_press(adc_p, &s_cal, s_t_fine);
    g_baro_fail = 0;
    return 0;
}

void baro_print(void)
{
    if (!g_baro_ok) {
        if (baro_init() != 0) {
            log_printf("baro: not found (0x76/0x77, need BMP280)\r\n");
            return;
        }
    }
    if (baro_read() != 0) {
        log_printf("baro: read failed (fail=%lu)\r\n", (unsigned long)g_baro_fail);
        return;
    }

    log_printf("baro: 0x%02lX  T=%ld.%02ldC  P=%luPa\r\n",
               (unsigned long)g_baro_addr,
               (long)(g_baro_tc / 100), (long)(g_baro_tc < 0 ? -(g_baro_tc % 100) : (g_baro_tc % 100)),
               (unsigned long)g_baro_pa);
}
