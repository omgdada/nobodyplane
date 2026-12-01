#ifndef FONT_H
#define FONT_H

#include <stdint.h>

/* 5x7 点阵字体，列优先，bit0 = 最上面一行。找不到的字符画成 '?' */
const uint8_t *font5x7(char c);

#endif /* FONT_H */
