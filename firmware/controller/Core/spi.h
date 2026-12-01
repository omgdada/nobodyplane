#ifndef SPI_H
#define SPI_H

#include <stdint.h>

/* SPI2: SCK=PB13, MOSI=PB15，4.5MHz，模式 0，只给 OLED 用 */
void spi2_init(void);
uint8_t spi2_xfer(uint8_t b);

#endif /* SPI_H */
