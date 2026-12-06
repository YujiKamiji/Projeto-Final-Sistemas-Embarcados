#include "stm32f4xx.h"

enum {
    SYSTICK_HZ = 1000,
    LED_TOGGLE_INTERVAL_MS = 500,
};

void SysTick_Handler(void)
{
    static uint32_t elapsed_ms;

    if (++elapsed_ms == LED_TOGGLE_INTERVAL_MS) {
        GPIOC->ODR ^= GPIO_ODR_OD13;
        elapsed_ms = 0;
    }
}

int main(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOCEN;
    (void)RCC->AHB1ENR;

    /* The onboard LED is active-low. Start with it off. */
    GPIOC->BSRR = GPIO_BSRR_BS13;
    GPIOC->MODER = (GPIOC->MODER & ~GPIO_MODER_MODER13_Msk) | GPIO_MODER_MODER13_0;

    SystemCoreClockUpdate();
    SysTick_Config(SystemCoreClock / SYSTICK_HZ);

    for (;;) {
        __WFI();
    }
}
