#include <stddef.h>

#include "stm32f4xx.h"

enum {
    SYSTICK_HZ = 1000,
    DISPLAY_SIZE = 240,
    COLOR_HOLD_MS = 1000,
    SPI1_GPIO_AF = 5,
    ST7789_SLPOUT = 0x11,
    ST7789_NORON = 0x13,
    ST7789_INVON = 0x21,
    ST7789_DISPON = 0x29,
    ST7789_CASET = 0x2A,
    ST7789_RASET = 0x2B,
    ST7789_RAMWR = 0x2C,
    ST7789_MADCTL = 0x36,
    ST7789_COLMOD = 0x3A,
};

static volatile uint32_t ticks_ms;

void SysTick_Handler(void)
{
    ++ticks_ms;
}

static void delay_ms(uint32_t duration_ms)
{
    const uint32_t start = ticks_ms;

    while (ticks_ms - start < duration_ms) {
        __WFI();
    }
}

static void setup_display_pins_and_spi(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN;
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    (void)RCC->AHB1ENR;
    (void)RCC->APB2ENR;

    /* PB0 = D/C, PB1 = active-low reset. Hold the display in reset. */
    GPIOB->BSRR = GPIO_BSRR_BR0 | GPIO_BSRR_BR1;
    GPIOB->MODER = (GPIOB->MODER & ~(GPIO_MODER_MODE0_Msk | GPIO_MODER_MODE1_Msk)) |
                   GPIO_MODER_MODE0_0 | GPIO_MODER_MODE1_0;

    /* PA5 = SPI1 SCK, PA7 = SPI1 MOSI. */
    GPIOA->AFR[0] = (GPIOA->AFR[0] & ~(GPIO_AFRL_AFSEL5_Msk | GPIO_AFRL_AFSEL7_Msk)) |
                    (SPI1_GPIO_AF << GPIO_AFRL_AFSEL5_Pos) |
                    (SPI1_GPIO_AF << GPIO_AFRL_AFSEL7_Pos);
    GPIOA->OSPEEDR |= GPIO_OSPEEDR_OSPEED5_0 | GPIO_OSPEEDR_OSPEED7_0;
    GPIOA->MODER = (GPIOA->MODER & ~(GPIO_MODER_MODE5_Msk | GPIO_MODER_MODE7_Msk)) |
                   GPIO_MODER_MODE5_1 | GPIO_MODER_MODE7_1;

    /* Mode 3, BR=0 (PCLK2 / 2, 8 MHz by default), software NSS. */
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_CPOL | SPI_CR1_CPHA |
                SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_BIDIMODE | SPI_CR1_BIDIOE;
    SPI1->CR1 |= SPI_CR1_SPE;
}

__STATIC_FORCEINLINE void spi_write_byte(uint8_t byte)
{
    while ((SPI1->SR & SPI_SR_TXE) == 0U) {
    }
    *(volatile uint8_t *)&SPI1->DR = byte;
}

static void spi_wait_for_idle(void)
{
    while ((SPI1->SR & SPI_SR_TXE) == 0U) {
    }
    while ((SPI1->SR & SPI_SR_BSY) != 0U) {
    }
}

static void display_send(uint8_t command, const uint8_t *data, size_t length)
{
    GPIOB->BSRR = GPIO_BSRR_BR0;
    spi_write_byte(command);
    spi_wait_for_idle();

    if (length != 0U) {
        GPIOB->BSRR = GPIO_BSRR_BS0;
        for (size_t i = 0; i < length; ++i) {
            spi_write_byte(data[i]);
        }
        spi_wait_for_idle();
    }
}

static void display_init(void)
{
    /* Porch, power and gamma settings from the GMT130-V1.0 reference program. */
    static const struct {
        uint8_t command;
        uint8_t length;
        uint8_t data[14];
    } panel_settings[] = {
        {0xB2, 5, {0x0C, 0x0C, 0x00, 0x33, 0x33}},
        {0xB7, 1, {0x35}},
        {0xBB, 1, {0x19}},
        {0xC0, 1, {0x2C}},
        {0xC2, 1, {0x01}},
        {0xC3, 1, {0x12}},
        {0xC4, 1, {0x20}},
        {0xC6, 1, {0x0F}},
        {0xD0, 2, {0xA4, 0xA1}},
        {0xE0, 14, {0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F,
                    0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x23}},
        {0xE1, 14, {0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F,
                    0x44, 0x51, 0x2F, 0x1F, 0x1F, 0x20, 0x23}},
    };

    delay_ms(20);
    GPIOB->BSRR = GPIO_BSRR_BS1;
    delay_ms(120);

    const uint8_t orientation = 0x00;
    const uint8_t rgb565 = 0x55;
    display_send(ST7789_MADCTL, &orientation, 1);
    display_send(ST7789_COLMOD, &rgb565, 1);
    for (size_t i = 0; i < sizeof panel_settings / sizeof panel_settings[0]; ++i) {
        display_send(panel_settings[i].command, panel_settings[i].data, panel_settings[i].length);
    }
    display_send(ST7789_INVON, NULL, 0);
    display_send(ST7789_SLPOUT, NULL, 0);
    delay_ms(120);
    display_send(ST7789_NORON, NULL, 0);
    display_send(ST7789_DISPON, NULL, 0);
}

static void display_fill(uint16_t color)
{
    const uint8_t address_range[] = {0, 0, 0, DISPLAY_SIZE - 1};
    const uint8_t high_byte = (uint8_t)(color >> 8);
    const uint8_t low_byte = (uint8_t)color;

    display_send(ST7789_CASET, address_range, sizeof address_range);
    display_send(ST7789_RASET, address_range, sizeof address_range);
    display_send(ST7789_RAMWR, NULL, 0);
    GPIOB->BSRR = GPIO_BSRR_BS0;

    for (uint32_t pixel = 0; pixel < DISPLAY_SIZE * DISPLAY_SIZE; ++pixel) {
        spi_write_byte(high_byte);
        spi_write_byte(low_byte);
    }
    spi_wait_for_idle();
}

int main(void)
{
    static const uint16_t colors[] = {
        0xF800, /* Red */
        0x07E0, /* Green */
        0x001F, /* Blue */
        0xFFFF, /* White */
        0x0000, /* Black */
    };

    SystemCoreClockUpdate();
    SysTick_Config(SystemCoreClock / SYSTICK_HZ);
    setup_display_pins_and_spi();
    display_init();

    for (;;) {
        for (size_t i = 0; i < sizeof colors / sizeof colors[0]; ++i) {
            display_fill(colors[i]);
            delay_ms(COLOR_HOLD_MS);
        }
    }
}
