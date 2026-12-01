#include "keys.h"
#include "board.h"

/* 历史位移寄存器：8 次采样（10ms x 8 = 80ms）全都一致才认为稳定。
 * 2026-11-30：从 4 次提到 8 次 —— KEY_R 实测一次按压会抖出多次边沿，
 * 40ms 消抖不够，切页会连翻 3 页。 */
static uint8_t s_hist[KEY_COUNT];
static uint8_t s_down[KEY_COUNT];
static uint8_t s_click[KEY_COUNT];

/* 上电时学到的"空闲电平"（0 或 1）。
 * 2026-11-27：不再假设按键是高有效还是低有效 ——
 * 实测 KEY_L(PB11) 配上拉也恒为 0、KEY_R(PC15) 配下拉也恒为 0，
 * 两种极性都对不上。改成：全部配置为"输入 + 上拉"，开机先记录空闲电平，
 * 之后"电平与空闲不同"就算按下。这样低有效/高有效硬件都能识别。 */
static uint8_t s_idle[KEY_COUNT];

/* 调试用：每个键的"电平变化次数"和"当前电平"。
 * 用途：按键是否真的接到引脚上，不需要卡时间采样 ——
 * 让用户随便按几下，之后读计数器就知道有没有电信号变化。 */
volatile uint32_t g_key_edges[KEY_COUNT];
volatile uint8_t  g_key_level[KEY_COUNT];
static uint8_t s_last[KEY_COUNT];

static int pin_level(GPIO_TypeDef *port, int pin)
{
    return (int)((port->IDR >> pin) & 1u);
}

static int raw_level(KeyId k)
{
    switch (k) {
    case KEY_L:      return pin_level(KEY_L_PORT, KEY_L_PIN);
    case KEY_R:      return pin_level(KEY_R_PORT, KEY_R_PIN);
    case KEY_STICK1: return pin_level(KEY_STICK1_PORT, KEY_STICK1_PIN);
    case KEY_STICK2: return pin_level(KEY_STICK2_PORT, KEY_STICK2_PIN);
    default:         return 0;
    }
}

/* 把引脚设成"输入 + 上拉"（STM32F1 用 CRL/CRH，不是 MODER） */
static void pin_input_pullup(GPIO_TypeDef *port, int pin)
{
    volatile uint32_t *cr = (pin < 8) ? &port->CRL : &port->CRH;
    int sh = (pin & 7) * 4u;
    *cr = (*cr & ~(0xFu << sh)) | (0x8u << sh);   /* CNF=10, MODE=00 → 输入 */
    port->ODR |= (1u << pin);                     /* ODR=1 → 上拉 */
}

static void short_delay(void)
{
    for (volatile int d = 0; d < 3000; d++) {
    }
}

void keys_init(void)
{
    pin_input_pullup(KEY_L_PORT, KEY_L_PIN);
    pin_input_pullup(KEY_R_PORT, KEY_R_PIN);
    pin_input_pullup(KEY_STICK1_PORT, KEY_STICK1_PIN);
    pin_input_pullup(KEY_STICK2_PORT, KEY_STICK2_PIN);

    /* 2026-11-27：改成**固定按"低有效"判定**，开机不再学习空闲电平。
     *
     * 原因：开机学习有一个致命副作用 —— 如果上电那一刻手正按着某个键，
     * 就把"按下"学成了空闲电平，之后这个键整个会话都失效
     * （实测就踩到了：s_idle[KEY_L] 学成 0，按下去反而"没变化"）。
     *
     * 现在四个脚都上拉，实测空闲=1、按下=0，所以直接约定：
     *   按下 = 低电平。如果以后换高有效按键，只需把 pressed 判断反过来。 */
    for (int i = 0; i < KEY_COUNT; i++) {
        s_idle[i] = 1;          /* 上拉后的空闲电平 */
        s_last[i] = 1;
        s_hist[i] = 0;
        s_down[i] = 0;
        s_click[i] = 0;
        g_key_edges[i] = 0;
        g_key_level[i] = 1;
    }
}

void keys_update(void)
{
    for (int i = 0; i < KEY_COUNT; i++) {
        int lvl = raw_level((KeyId)i);

        /* 记录原始电平变化（调试用，见 g_key_edges） */
        g_key_level[i] = (uint8_t)lvl;
        if ((uint8_t)lvl != s_last[i]) {
            s_last[i] = (uint8_t)lvl;
            g_key_edges[i]++;
        }

        int pressed = (lvl != (int)s_idle[i]) ? 1 : 0;
        s_hist[i] = (uint8_t)((s_hist[i] << 1) | (pressed ? 1u : 0u));

        if (s_hist[i] == 0xFF && !s_down[i]) {       /* 连续 8 次按下 */
            s_down[i] = 1;
            s_click[i] = 1;
        } else if (s_hist[i] == 0x00 && s_down[i]) { /* 连续 8 次松开 */
            s_down[i] = 0;
        }
    }
}

int keys_down(KeyId k)
{
    return s_down[k];
}

int keys_clicked(KeyId k)
{
    int c = s_click[k];
    s_click[k] = 0;
    return c;
}
