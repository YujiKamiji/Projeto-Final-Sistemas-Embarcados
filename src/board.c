#include "board.h"
#include "stm32f4xx.h"

enum {
    CLOCK_READY_TIMEOUT_MS = 100,
    TIMER_COUNTS_PER_SECOND = 1000,
    USB_GPIO_AF = 10,
};

extern const uint32_t g_pfnVectors[];

static void setup_millisecond_timer(uint32_t initial_ms)
{
    const uint32_t apb1_prescaler = (RCC->CFGR & RCC_CFGR_PPRE1_Msk) >> RCC_CFGR_PPRE1_Pos;
    const uint8_t apb1_shift = APBPrescTable[apb1_prescaler];
    /* With TIMPRE cleared, divided APB1 clocks feed TIM2 at twice PCLK1. */
    const uint32_t timer_clock = apb1_shift == 0U ? SystemCoreClock :
                                 SystemCoreClock >> (apb1_shift - 1U);

    TIM2->CR1 = 0;
    TIM2->PSC = timer_clock / TIMER_COUNTS_PER_SECOND - 1U;
    TIM2->ARR = UINT32_MAX;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->SR = 0;
    TIM2->CNT = initial_ms;
    TIM2->CR1 = TIM_CR1_CEN;
}

uint32_t board_millis(void)
{
    return TIM2->CNT;
}

uint32_t board_pclk1_hz(void)
{
    const uint32_t prescaler = (RCC->CFGR & RCC_CFGR_PPRE1_Msk) >> RCC_CFGR_PPRE1_Pos;
    return SystemCoreClock >> APBPrescTable[prescaler];
}

uint32_t board_pclk2_hz(void)
{
    const uint32_t prescaler = (RCC->CFGR & RCC_CFGR_PPRE2_Msk) >> RCC_CFGR_PPRE2_Pos;
    return SystemCoreClock >> APBPrescTable[prescaler];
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
    SystemCoreClockUpdate();
    setup_millisecond_timer(board_millis());
    RCC->CR &= ~RCC_CR_PLLON;
    RCC->CR |= RCC_CR_HSEON;
    if (!wait_for_clock(&RCC->CR, RCC_CR_PLLRDY, 0) ||
        !wait_for_clock(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY)) {
        return false;
    }

    /* 25 MHz HSE / 25 * 384. PLLP /6 gives 64 MHz, PLLQ /8 gives 48 MHz. */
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

static void setup_usb_pins(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    (void)RCC->AHB1ENR;
    (void)RCC->AHB2ENR;
    RCC->AHB2RSTR |= RCC_AHB2RSTR_OTGFSRST;
    RCC->AHB2RSTR &= ~RCC_AHB2RSTR_OTGFSRST;
    NVIC_ClearPendingIRQ(OTG_FS_IRQn);

    /* PA11 = USB D-, PA12 = USB D+. */
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~(GPIO_AFRH_AFSEL11_Msk | GPIO_AFRH_AFSEL12_Msk)) |
                    (USB_GPIO_AF << GPIO_AFRH_AFSEL11_Pos) |
                    (USB_GPIO_AF << GPIO_AFRH_AFSEL12_Pos);
    GPIOA->OSPEEDR |= GPIO_OSPEEDR_OSPEED11_Msk | GPIO_OSPEEDR_OSPEED12_Msk;
    GPIOA->MODER = (GPIOA->MODER & ~(GPIO_MODER_MODE11_Msk | GPIO_MODER_MODE12_Msk)) |
                   GPIO_MODER_MODE11_1 | GPIO_MODER_MODE12_1;
}

bool board_init(void)
{
    /* Use the application's vectors even when entering from the DFU bootloader. */
    SysTick->CTRL = 0;
    SCB->VTOR = (uint32_t)g_pfnVectors;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
    __DSB();
    __ISB();
    NVIC_SetPriorityGrouping(0);
    NVIC_DisableIRQ(OTG_FS_IRQn);
    NVIC_ClearPendingIRQ(OTG_FS_IRQn);

    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOCEN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    (void)RCC->AHB1ENR;
    (void)RCC->APB1ENR;
    board_set_status_led(false);
    GPIOC->MODER = (GPIOC->MODER & ~GPIO_MODER_MODE13_Msk) | GPIO_MODER_MODE13_0;

    RCC->DCKCFGR &= ~RCC_DCKCFGR_TIMPRE;
    RCC->APB1RSTR |= RCC_APB1RSTR_TIM2RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_TIM2RST;
    SystemCoreClockUpdate();
    /* Keep the initial timer prescaler in range even after a bootloader jump. */
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_PPRE1) | RCC_CFGR_PPRE1_DIV4;
    setup_millisecond_timer(0);

    const bool usb_clock_ready = setup_usb_clock();
    SystemCoreClockUpdate();
    setup_millisecond_timer(board_millis());
    if (usb_clock_ready) {
        setup_usb_pins();
    }
    return usb_clock_ready;
}

void board_set_status_led(bool on)
{
    GPIOC->BSRR = on ? GPIO_BSRR_BR13 : GPIO_BSRR_BS13;
}

void board_halt(void)
{
    __disable_irq();
    board_set_status_led(true);
    for (;;) {
        __WFI();
    }
}
