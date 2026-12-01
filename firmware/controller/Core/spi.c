#include "spi.h"
#include "board.h"

void spi2_init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_SPI2EN;
    RCC->APB2ENR |= RCC_APB2ENR_IOPBEN;

    /* PB13(SCK) / PB15(MOSI)：复用推挽 50MHz = 0b1011 */
    GPIOB->CRH = (GPIOB->CRH & ~(0xFu << 20)) | (0xBu << 20);
    GPIOB->CRH = (GPIOB->CRH & ~(0xFu << 28)) | (0xBu << 28);
    /* PB12(OLED DC) / PB14(OLED RST)：推挽输出 2MHz = 0b0010 */
    GPIOB->CRH = (GPIOB->CRH & ~(0xFu << 16)) | (0x2u << 16);
    GPIOB->CRH = (GPIOB->CRH & ~(0xFu << 24)) | (0x2u << 24);

    /* 主机 + 软件 NSS + 模式 0 + 时钟 36MHz/8 = 4.5MHz */
    SPI2->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_BR_1;
    SPI2->CR1 |= SPI_CR1_SPE;
}

uint8_t spi2_xfer(uint8_t b)
{
    while ((SPI2->SR & SPI_SR_TXE) == 0) {
    }
    SPI2->DR = b;
    while ((SPI2->SR & SPI_SR_RXNE) == 0) {
    }
    return (uint8_t)SPI2->DR;
}
