#include "oled.h"
#include "board.h"
#include "spi.h"
#include "clock.h"
#include "font.h"

#define OLED_WIDTH 128
#define OLED_HEIGHT 64
#define OLED_PAGES (OLED_HEIGHT / 8)

static uint8_t s_fb[OLED_WIDTH * OLED_PAGES];

#define DC_LOW()  (OLED_DC_PORT->BRR  = (1u << OLED_DC_PIN))
#define DC_HIGH() (OLED_DC_PORT->BSRR = (1u << OLED_DC_PIN))
#define RST_LOW() (OLED_RST_PORT->BRR  = (1u << OLED_RST_PIN))
#define RST_HIGH()(OLED_RST_PORT->BSRR = (1u << OLED_RST_PIN))

static void oled_cmd(uint8_t c)
{
    DC_LOW();
    spi2_xfer(c);
}

static void oled_data(const uint8_t *d, int n)
{
    DC_HIGH();
    while (n--) {
        spi2_xfer(*d++);
    }
}

void oled_init(void)
{
    spi2_init();

    RST_LOW();
    delay_ms(20);
    RST_HIGH();
    delay_ms(20);

    static const uint8_t init_seq[] = {
        0xAE,        /* 鍏虫樉绀?*/
        0xD5, 0x80,  /* 鏃堕挓鍒嗛 */
        0xA8, 0x3F,  /* 澶嶇敤鐜?1/64 */
        0xD3, 0x00,  /* 鏄剧ず鍋忕Щ */
        0x40,        /* 璧峰琛?*/
        0x8D, 0x14,  /* 鎵撳紑鐢佃嵎娉?*/
        0x20, 0x02,  /* 椤靛鍧€妯″紡 */
        0xA1,        /* 娈甸噸鏄犲皠 */
        0xC8,        /* COM 鍙嶅悜鎵弿 */
        0xDA, 0x12,  /* COM 寮曡剼閰嶇疆 */
        0x81, 0xCF,  /* 瀵规瘮搴?*/
        0xD9, 0xF1,  /* 棰勫厖鐢靛懆鏈?*/
        0xDB, 0x40,  /* VCOMH */
        0xA4,        /* 杈撳嚭璺熼殢 RAM */
        0xA6,        /* 姝ｅ父鏄剧ず锛堥潪鍙嶈壊锛?*/
        0x2E,        /* 鍏虫粴鍔?*/
        0xAF         /* 寮€鏄剧ず */
    };
    for (unsigned i = 0; i < sizeof(init_seq); i++) {
        oled_cmd(init_seq[i]);
    }

    oled_clear();
    oled_flush();
}

void oled_clear(void)
{
    for (int i = 0; i < (int)sizeof(s_fb); i++) {
        s_fb[i] = 0;
    }
}

void oled_flush(void)
{
    for (int page = 0; page < OLED_PAGES; page++) {
        oled_cmd((uint8_t)(0xB0 | page));
        oled_cmd(0x00);         /* 鍒椾綆 4 浣?*/
        oled_cmd(0x10);         /* 鍒楅珮 4 浣?*/
        oled_data(&s_fb[page * OLED_WIDTH], OLED_WIDTH);
    }
}

void oled_pixel(int x, int y, int on)
{
    if (x < 0 || x >= OLED_WIDTH || y < 0 || y >= OLED_HEIGHT) {
        return;
    }
    uint8_t *p = &s_fb[(y / 8) * OLED_WIDTH + x];
    if (on) {
        *p |= (uint8_t)(1u << (y % 8));
    } else {
        *p &= (uint8_t)~(1u << (y % 8));
    }
}

void oled_frame(int x, int y, int w, int h)
{
    for (int i = 0; i < w; i++) {
        oled_pixel(x + i, y, 1);
        oled_pixel(x + i, y + h - 1, 1);
    }
    for (int i = 0; i < h; i++) {
        oled_pixel(x, y + i, 1);
        oled_pixel(x + w - 1, y + i, 1);
    }
}

void oled_fill_rect(int x, int y, int w, int h, int on)
{
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            oled_pixel(x + i, y + j, on);
        }
    }
}

void oled_hline(int x, int y, int w)
{
    for (int i = 0; i < w; i++) {
        oled_pixel(x + i, y, 1);
    }
}

void oled_bar(int x, int y, int w, int h, int v, int vmax)
{
    if (vmax <= 0) {
        vmax = 1;
    }
    if (v > vmax) {
        v = vmax;
    }
    if (v < -vmax) {
        v = -vmax;
    }

    int mid = w / 2;
    int len = (int)((long)v * mid / vmax);
    int from = (len >= 0) ? mid : (mid + len);
    int to = (len >= 0) ? (mid + len) : mid;

    oled_frame(x, y, w, h);
    for (int i = from; i < to; i++) {
        for (int j = 1; j < h - 1; j++) {
            oled_pixel(x + i, y + j, 1);
        }
    }
    /* 涓偣鍒诲害 */
    for (int j = 1; j < h - 1; j++) {
        oled_pixel(x + mid, y + j, 0);
    }
    oled_pixel(x + mid, y, 1);
    oled_pixel(x + mid, y + h - 1, 1);
}

/* 从左往右填充（0..vmax）。给"没有中位"的量用（油门）：0 = 空，vmax = 满。 */
void oled_bar_pos(int x, int y, int w, int h, int v, int vmax)
{
    if (vmax <= 0) {
        vmax = 1;
    }
    if (v < 0) {
        v = 0;
    }
    if (v > vmax) {
        v = vmax;
    }

    int len = (int)((long)v * (w - 2) / vmax);   /* 留出左右边框 */

    oled_frame(x, y, w, h);
    for (int i = 0; i < len; i++) {
        for (int j = 1; j < h - 1; j++) {
            oled_pixel(x + 1 + i, y + j, 1);
        }
    }
}

void oled_char(int x, int y, char c)
{
    const uint8_t *g = font5x7(c);
    for (int col = 0; col < 5; col++) {
        uint8_t bits = g[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (1u << row)) {
                oled_pixel(x + col, y + row, 1);
            }
        }
    }
}

void oled_str(int x, int y, const char *s)
{
    /* 2026-11-27：加边界裁剪。
     * 屏幕只有 128 px 宽，字符 6 px。原来不裁剪，字符串一长就会画到屏幕外
     * （有的驱动会回绕/丢字，看起来像"乱码"或"截断"）。
     * 现在：超出右边界的字符直接不画。 */
    while (*s) {
        if (x < 0 || x > (128 - 5)) {
            return;
        }
        oled_char(x, y, *s++);
        x += 6;
    }
}
