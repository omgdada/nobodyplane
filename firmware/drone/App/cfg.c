#include "cfg.h"
#include "stm32f4xx.h"
#include "fc.h"
#include "batt.h"
#include "imu.h"
#include "uart.h"

#include <stddef.h>
#include <string.h>

/* Sector 3 = 0x0800C000 .. 0x0800FFFF (16 KB). The firmware text ends
 * well below this (currently ~34 KB). Keep it that way. */
#define CFG_FLASH_ADDR   0x0800C000u
#define CFG_FLASH_SECTOR 3u

#define CFG_MAGIC        0x4350424Eu   /* "NBPC" */
#define CFG_VERSION      1u

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    float    trim_roll;
    float    trim_pitch;
    int32_t  idle_duty;
    float    kp;
    float    ki;
    float    kd;
    float    kp_angle;
    int32_t  max_out;
    uint32_t flip_en;
    int32_t  flip_limit;
    uint32_t flip_ms;
    uint32_t stab_en;
    uint32_t imu_mount;
    uint32_t batt_prot_en;
    int32_t  batt_low_mv;
    int32_t  batt_crit_mv;
    uint32_t crc;
} FcConfig;

volatile uint32_t g_cfg_save_req = 0;
volatile uint32_t g_cfg_save_ok  = 0;
volatile uint32_t g_cfg_save_err = 0;
volatile int32_t  g_cfg_last_err = 0;
volatile uint32_t g_cfg_loaded   = 0;

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1u)));
        }
    }
    return ~c;
}

static int flash_unlock(void)
{
    if ((FLASH->CR & FLASH_CR_LOCK) == 0) {
        return 0;
    }
    FLASH->KEYR = 0x45670123u;
    FLASH->KEYR = 0xCDEF89ABu;
    return (FLASH->CR & FLASH_CR_LOCK) ? -1 : 0;
}

static void flash_clear_errors(void)
{
    FLASH->SR = FLASH_SR_EOP | FLASH_SR_OPERR | FLASH_SR_WRPERR
              | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR;
}

static int flash_erase_sector3(void)
{
    while (FLASH->SR & FLASH_SR_BSY) {
    }
    flash_clear_errors();

    FLASH->CR = FLASH_CR_SER | (CFG_FLASH_SECTOR << FLASH_CR_SNB_Pos);
    FLASH->CR |= FLASH_CR_STRT;

    while (FLASH->SR & FLASH_SR_BSY) {
    }

    FLASH->CR &= ~FLASH_CR_SER;
    return (FLASH->SR & (FLASH_SR_OPERR | FLASH_SR_WRPERR
                       | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR))
           ? -1 : 0;
}

static int flash_program(const FcConfig *cfg)
{
    const uint32_t *src = (const uint32_t *)cfg;
    uint32_t *dst = (uint32_t *)CFG_FLASH_ADDR;
    uint32_t words = (uint32_t)((sizeof(FcConfig) + 3u) / 4u);
    int rc = 0;

    /* Program the whole struct with IRQs off: ~76 words, about 1-2 ms.
     * The erase itself is long (~250 ms) but the CPU stalls on flash fetch,
     * so it cannot be interrupted either. */
    __disable_irq();

    FLASH->CR = FLASH_CR_PSIZE_1;   /* x32, PG pulsed per word below */
    __DSB();

    for (uint32_t i = 0; i < words; i++) {
        FLASH->SR = FLASH_SR_EOP;   /* clear stale flag */

        /* F4 requires a fresh PG edge for every word. Wait on BSY only:
         * EOP is not reliable on this part; the final memcmp verify in
         * cfg_save() is the real check. */
        FLASH->CR |= FLASH_CR_PG;
        __DSB();
        dst[i] = src[i];
        __DSB();

        uint32_t guard = 0;
        while (FLASH->SR & FLASH_SR_BSY) {
            if (++guard > 2000000u) {
                break;
            }
        }

        FLASH->CR &= ~FLASH_CR_PG;
        __DSB();
    }

    FLASH->CR &= ~FLASH_CR_PSIZE;
    __DSB();
    __enable_irq();
    return rc;
}

static void cfg_apply(const FcConfig *c)
{
    g_trim_roll  = c->trim_roll;
    g_trim_pitch = c->trim_pitch;
    g_idle_duty  = c->idle_duty;

    g_kp       = c->kp;
    g_ki       = c->ki;
    g_kd       = c->kd;
    g_kp_angle = c->kp_angle;
    g_fc_max_out = c->max_out;

    g_flip_prot_en = c->flip_en;
    g_flip_limit   = c->flip_limit;
    g_flip_ms      = c->flip_ms;
    g_stab_enable  = c->stab_en;

    g_imu_mount = c->imu_mount;

    g_batt_prot_en  = c->batt_prot_en;
    g_batt_low_mv   = c->batt_low_mv;
    g_batt_crit_mv  = c->batt_crit_mv;
}

int cfg_load(void)
{
    const FcConfig *c = (const FcConfig *)CFG_FLASH_ADDR;

    if (c->magic != CFG_MAGIC || c->version != CFG_VERSION
        || c->size != sizeof(FcConfig)) {
        return -1;
    }
    if (c->crc != crc32((const uint8_t *)c, (uint32_t)offsetof(FcConfig, crc))) {
        return -2;
    }

    cfg_apply(c);
    g_cfg_loaded = 1;

    /* Integer-scaled printf: the firmware's log_printf does not pull in
     * the float formatting code. Values are tenths / hundredths. */
    log_printf("cfg: loaded trim=%ld/%ld idle=%ld kp=%ld/%ld/%ld max=%ld\r\n",
               (long)(g_trim_roll * 10.0f), (long)(g_trim_pitch * 10.0f),
               (long)g_idle_duty,
               (long)(g_kp * 100.0f), (long)(g_ki * 1000.0f),
               (long)(g_kd * 10000.0f),
               (long)g_fc_max_out);
    return 0;
}

int cfg_save(void)
{
    FcConfig c;
    memset(&c, 0, sizeof(c));

    c.magic = CFG_MAGIC;
    c.version = CFG_VERSION;
    c.size = (uint16_t)sizeof(FcConfig);

    c.trim_roll  = g_trim_roll;
    c.trim_pitch = g_trim_pitch;
    c.idle_duty  = g_idle_duty;

    c.kp       = g_kp;
    c.ki       = g_ki;
    c.kd       = g_kd;
    c.kp_angle = g_kp_angle;
    c.max_out  = g_fc_max_out;

    c.flip_en    = g_flip_prot_en;
    c.flip_limit = g_flip_limit;
    c.flip_ms    = g_flip_ms;
    c.stab_en    = g_stab_enable;

    c.imu_mount = g_imu_mount;

    c.batt_prot_en = g_batt_prot_en;
    c.batt_low_mv  = g_batt_low_mv;
    c.batt_crit_mv = g_batt_crit_mv;

    c.crc = crc32((const uint8_t *)&c, (uint32_t)offsetof(FcConfig, crc));

    if (flash_unlock() != 0) {
        g_cfg_last_err = -1;
        g_cfg_save_err++;
        return -1;
    }
    if (flash_erase_sector3() != 0) {
        FLASH->CR |= FLASH_CR_LOCK;
        g_cfg_last_err = -2;
        g_cfg_save_err++;
        return -2;
    }
    if (flash_program(&c) != 0) {
        FLASH->CR |= FLASH_CR_LOCK;
        g_cfg_last_err = -3;
        g_cfg_save_err++;
        return -3;
    }

    FLASH->CR |= FLASH_CR_LOCK;

    if (memcmp((const void *)CFG_FLASH_ADDR, &c, sizeof(c)) != 0) {
        g_cfg_last_err = -4;
        g_cfg_save_err++;
        return -4;
    }

    g_cfg_last_err = 0;
    g_cfg_save_ok++;
    return 0;
}
