#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "board_time.h"
#include "buttons.h"
#include "mpu6050.h"
#include "stm32f4xx.h"
#include "tusb.h"

enum {
    SYSTICK_HZ = 1000,
    DISPLAY_SIZE = 240,
    COLOR_HOLD_MS = 1000,
    ACCEL_SAMPLE_MS = 200,
    ACCEL_COUNTS_PER_G = 16384,
    MPU6050_EXPECTED_ID = 0x68,
    SPI1_GPIO_AF = 5,
    USB_GPIO_AF = 10,
    CLOCK_READY_TIMEOUT_MS = 100,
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

uint32_t board_millis(void)
{
    return ticks_ms;
}

uint32_t tusb_time_millis_api(void)
{
    return board_millis();
}

static void delay_ms(uint32_t duration_ms)
{
    const uint32_t start = ticks_ms;

    while (ticks_ms - start < duration_ms) {
        __WFI();
    }
}

static bool wait_for_clock(volatile const uint32_t *reg, uint32_t mask, uint32_t expected)
{
    const uint32_t start = board_millis();
    while ((*reg & mask) != expected) {
        if (board_millis() - start >= CLOCK_READY_TIMEOUT_MS) {
            return false;
        }
    }
    return true;
}

static bool setup_usb_clock(void)
{
    RCC->CR |= RCC_CR_HSION;
    if (!wait_for_clock(&RCC->CR, RCC_CR_HSIRDY, RCC_CR_HSIRDY)) {
        return false;
    }
    RCC->CFGR &= ~RCC_CFGR_SW;
    if (!wait_for_clock(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_HSI)) {
        return false;
    }
    RCC->CFGR &= ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2);
    RCC->CR &= ~RCC_CR_PLLON;
    RCC->CR |= RCC_CR_HSEON;
    if (!wait_for_clock(&RCC->CR, RCC_CR_PLLRDY, 0) ||
        !wait_for_clock(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY)) {
        return false;
    }

    /* 25 MHz / 25 * 384 = 384 MHz VCO. PLLP /6 gives 64 MHz, PLLQ /8 gives 48 MHz. */
    RCC->PLLCFGR = (RCC->PLLCFGR & ~(RCC_PLLCFGR_PLLM | RCC_PLLCFGR_PLLN |
                                     RCC_PLLCFGR_PLLP | RCC_PLLCFGR_PLLQ)) |
                   RCC_PLLCFGR_PLLSRC_HSE | (25U << RCC_PLLCFGR_PLLM_Pos) |
                   (384U << RCC_PLLCFGR_PLLN_Pos) | (2U << RCC_PLLCFGR_PLLP_Pos) |
                   (8U << RCC_PLLCFGR_PLLQ_Pos);
    RCC->CR |= RCC_CR_PLLON;
    if (!wait_for_clock(&RCC->CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY)) {
        return false;
    }

    FLASH->ACR = (FLASH->ACR & ~FLASH_ACR_LATENCY) | FLASH_ACR_LATENCY_2WS |
                 FLASH_ACR_PRFTEN | FLASH_ACR_ICEN;
    (void)FLASH->ACR;
    RCC->CFGR |= RCC_CFGR_PPRE1_DIV2 | RCC_CFGR_SW_PLL;
    if (wait_for_clock(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_PLL)) {
        return true;
    }
    RCC->CFGR &= ~(RCC_CFGR_SW | RCC_CFGR_PPRE1);
    return false;
}

static bool setup_usb(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    (void)RCC->AHB1ENR;
    (void)RCC->AHB2ENR;

    /* PA11 = USB D-, PA12 = USB D+. VBUS is provided by the USB cable. */
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~(GPIO_AFRH_AFSEL11_Msk | GPIO_AFRH_AFSEL12_Msk)) |
                    (USB_GPIO_AF << GPIO_AFRH_AFSEL11_Pos) |
                    (USB_GPIO_AF << GPIO_AFRH_AFSEL12_Pos);
    GPIOA->OSPEEDR |= GPIO_OSPEEDR_OSPEED11_Msk | GPIO_OSPEEDR_OSPEED12_Msk;
    GPIOA->MODER = (GPIOA->MODER & ~(GPIO_MODER_MODE11_Msk | GPIO_MODER_MODE12_Msk)) |
                   GPIO_MODER_MODE11_1 | GPIO_MODER_MODE12_1;

    const tusb_rhport_init_t device = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL};
    NVIC_SetPriority(OTG_FS_IRQn, 5);
    return tusb_init(0, &device);
}

void OTG_FS_IRQHandler(void)
{
    tusb_int_handler(0, true);
}

static void setup_display_pins_and_spi(uint32_t baud_bits)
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

    /* Mode 3, software NSS, 8 MHz SPI in either system clock configuration. */
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_CPOL | SPI_CR1_CPHA | baud_bits |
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

static void display_start_fill(void)
{
    const uint8_t address_range[] = {0, 0, 0, DISPLAY_SIZE - 1};
    display_send(ST7789_CASET, address_range, sizeof address_range);
    display_send(ST7789_RASET, address_range, sizeof address_range);
    display_send(ST7789_RAMWR, NULL, 0);
    GPIOB->BSRR = GPIO_BSRR_BS0;
}

static bool display_test_task(void)
{
    static const uint16_t colors[] = {
        0xF800, /* Red */
        0x07E0, /* Green */
        0x001F, /* Blue */
        0xFFFF, /* White */
        0x0000, /* Black */
    };
    static size_t color_index;
    static size_t row;
    static uint32_t last_fill_ms;
    static bool first_fill = true;

    if (row == 0U) {
        if (!first_fill && board_millis() - last_fill_ms < COLOR_HOLD_MS) {
            return false;
        }
        display_start_fill();
        first_fill = false;
    }

    /* Send one row per call so USB and sensor servicing can run in between. */
    const uint16_t color = colors[color_index];
    for (size_t column = 0; column < DISPLAY_SIZE; ++column) {
        spi_write_byte((uint8_t)(color >> 8));
        spi_write_byte((uint8_t)color);
    }
    if (++row == DISPLAY_SIZE) {
        spi_wait_for_idle();
        row = 0;
        last_fill_ms = board_millis();
        color_index = (color_index + 1U) % (sizeof colors / sizeof colors[0]);
    }
    return true;
}

static bool serial_write(const char *text)
{
    const uint32_t length = (uint32_t)strlen(text);
    if (!tud_cdc_connected() || tud_cdc_write_available() < length) {
        return false;
    }
    tud_cdc_write(text, length);
    tud_cdc_write_flush();
    return true;
}

static void log_button_events(button_events_t events, uint32_t now_ms)
{
    for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
        const unsigned bit = 1U << i;
        if (((events.pressed | events.released) & bit) != 0U) {
            const char *action = (events.pressed & bit) != 0U ? "pressionado" : "solto";
            char line[48];
            snprintf(line, sizeof line, "# %lu ms, botao %u %s\r\n",
                     (unsigned long)now_ms, i + 1U, action);
            serial_write(line);
        }
    }
}

static long milligravity(int16_t raw)
{
    return (long)raw * 1000L / ACCEL_COUNTS_PER_G;
}

static void accelerometer_test_task(void)
{
    static uint32_t last_sample_ms;
    static bool sensor_ready;
    static bool header_sent;
    const uint32_t now = board_millis();

    if (!tud_cdc_connected()) {
        header_sent = false;
    } else if (!header_sent) {
        header_sent = serial_write("ms,x_mg,y_mg,z_mg\r\n");
    }
    if (now - last_sample_ms < ACCEL_SAMPLE_MS) {
        return;
    }
    last_sample_ms = now;

    if (!sensor_ready) {
        uint8_t id;
        if (!mpu6050_read_id(&id)) {
            serial_write("# MPU6050: sem resposta I2C em 0x68\r\n");
        } else if (id != MPU6050_EXPECTED_ID) {
            char message[48];
            snprintf(message, sizeof message, "# MPU6050: WHO_AM_I inesperado: 0x%02X\r\n", (unsigned)id);
            serial_write(message);
        } else {
            sensor_ready = mpu6050_start();
            if (!sensor_ready) {
                serial_write("# MPU6050: falha ao configurar\r\n");
            }
        }
        return;
    }

    acceleration_raw_t sample;
    if (!mpu6050_read_acceleration(&sample)) {
        sensor_ready = false;
        serial_write("# MPU6050: falha na leitura\r\n");
        return;
    }

    char line[48];
    snprintf(line, sizeof line, "%lu,%ld,%ld,%ld\r\n", (unsigned long)now,
             milligravity(sample.x), milligravity(sample.y), milligravity(sample.z));
    serial_write(line);
}

int main(void)
{
    SystemCoreClockUpdate();
    SysTick_Config(SystemCoreClock / SYSTICK_HZ);
    const bool pll_ready = setup_usb_clock();
    SystemCoreClockUpdate();
    SysTick_Config(SystemCoreClock / SYSTICK_HZ);

    setup_display_pins_and_spi(pll_ready ? SPI_CR1_BR_1 : 0U);
    display_init();
    mpu6050_setup_bus(pll_ready ? SystemCoreClock / 2U : SystemCoreClock);
    buttons_init();
    const bool usb_ready = pll_ready && setup_usb();

    for (;;) {
        const uint32_t now_ms = board_millis();
        const button_events_t button_events = buttons_poll(now_ms);
        if (usb_ready) {
            tud_task();
            log_button_events(button_events, now_ms);
            accelerometer_test_task();
        }
        if (!display_test_task()) {
            __WFI();
        }
    }
}
