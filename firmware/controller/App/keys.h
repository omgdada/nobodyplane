#ifndef KEYS_H
#define KEYS_H

#include <stdint.h>

typedef enum {
    KEY_L = 0,      /* 手柄左侧按键 */
    KEY_R,          /* 手柄右侧按键 */
    KEY_STICK1,     /* 左摇杆按下 */
    KEY_STICK2,     /* 右摇杆按下 */
    KEY_COUNT
} KeyId;

void keys_init(void);
/* 每 5ms 调一次，内部做 20ms 消抖 */
void keys_update(void);

int keys_down(KeyId k);     /* 当前是否按住 */
int keys_clicked(KeyId k);  /* 本次新按下（读一次就清零） */


/* 调试：每个键的原始电平变化次数（不依赖采样时机，随时可读） */
extern volatile uint32_t g_key_edges[KEY_COUNT];
extern volatile uint8_t  g_key_level[KEY_COUNT];

#endif /* KEYS_H */
