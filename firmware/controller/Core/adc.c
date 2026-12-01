#include "adc.h"
#include "board.h"

static volatile uint16_t s_dma[ADC_CH_COUNT];

void adc_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN | RCC_APB2ENR_ADC1EN;
    RCC->AHBENR  |= RCC_AHBENR_DMA1EN;

    /* PA0/PA1/PA2 模拟输入（MODE=00, CNF=00） */
    GPIOA->CRL &= ~((0xFu << 0) | (0xFu << 4) | (0xFu << 8));
    /* PB0/PB1 模拟输入 */
    GPIOB->CRL &= ~((0xFu << 0) | (0xFu << 4));

    /* ---- DMA1 通道 1 <- ADC1->DR，16 位，循环，地址自增 */
    DMA1_Channel1->CPAR  = (uint32_t)&ADC1->DR;
    DMA1_Channel1->CMAR  = (uint32_t)s_dma;
    DMA1_Channel1->CNDTR = ADC_CH_COUNT;
    DMA1_Channel1->CCR   = DMA_CCR_MSIZE_0 | DMA_CCR_PSIZE_0
                         | DMA_CCR_MINC | DMA_CCR_CIRC;

    /* ---- ADC1：扫描 + 连续 + DMA */
    ADC1->CR1 = ADC_CR1_SCAN;
    ADC1->CR2 = ADC_CR2_CONT | ADC_CR2_DMA;

    /* 采样时间：所有通道 41.5 个周期（信号源内阻较大，别用最短的） */
    {
        uint32_t v = 0;
        for (int i = 0; i < 10; i++) {
            v |= (3u << (i * 3));
        }
        ADC1->SMPR2 = v;
    }

    /* 规则组 5 个转换，顺序必须和 board.h 里的 ADC_CH_* 一致 */
    ADC1->SQR1 = (4u << 20);
    ADC1->SQR3 = (0u << 0) | (1u << 5) | (2u << 10) | (8u << 15) | (9u << 20);

    /* ---- 上电 + 校准（不校准误差会到几十个 LSB） */
    ADC1->CR2 |= ADC_CR2_ADON;
    for (volatile int i = 0; i < 1000; i++) {
    }

    ADC1->CR2 |= ADC_CR2_RSTCAL;
    while (ADC1->CR2 & ADC_CR2_RSTCAL) {
    }
    ADC1->CR2 |= ADC_CR2_CAL;
    while (ADC1->CR2 & ADC_CR2_CAL) {
    }

    /* ---- 启动：先开 DMA，再触发转换 */
    DMA1_Channel1->CCR |= DMA_CCR_EN;
    ADC1->CR2 |= ADC_CR2_ADON;
}

uint16_t adc_get(int idx)
{
    if (idx < 0 || idx >= ADC_CH_COUNT) {
        return 0;
    }
    return s_dma[idx];
}

void adc_get_all(uint16_t *out)
{
    for (int i = 0; i < ADC_CH_COUNT; i++) {
        out[i] = s_dma[i];
    }
}
