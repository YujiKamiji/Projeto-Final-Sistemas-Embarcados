#include <stdbool.h>
#include <stddef.h>

#include "buttons.h"
#include "stm32f4xx.h"

enum { BUTTON_DEBOUNCE_MS = 25 };

typedef struct {
    uint32_t candidate_since_ms;
    bool candidate_pressed;
    bool stable_pressed;
} button_state_t;

static const uint32_t input_pins[BUTTON_COUNT] = {GPIO_IDR_ID8, GPIO_IDR_ID9};
static button_state_t button_states[BUTTON_COUNT];

void buttons_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    (void)RCC->AHB1ENR;

    /* Both switches short their input to GND when pressed. */
    GPIOB->MODER &= ~(GPIO_MODER_MODE8_Msk | GPIO_MODER_MODE9_Msk);
    GPIOB->PUPDR = (GPIOB->PUPDR & ~(GPIO_PUPDR_PUPD8_Msk | GPIO_PUPDR_PUPD9_Msk)) |
                   GPIO_PUPDR_PUPD8_0 | GPIO_PUPDR_PUPD9_0;

    for (size_t i = 0; i < BUTTON_COUNT; ++i) {
        button_states[i] = (button_state_t){0};
    }
}

button_events_t buttons_poll(uint32_t now_ms)
{
    button_events_t events = {0};
    const uint32_t inputs = GPIOB->IDR;

    for (size_t i = 0; i < BUTTON_COUNT; ++i) {
        button_state_t *state = &button_states[i];
        const bool pressed = (inputs & input_pins[i]) == 0U;

        if (pressed != state->candidate_pressed) {
            state->candidate_pressed = pressed;
            state->candidate_since_ms = now_ms;
        }

        if (pressed != state->stable_pressed &&
            now_ms - state->candidate_since_ms >= BUTTON_DEBOUNCE_MS) {
            state->stable_pressed = pressed;
            const uint8_t bit = (uint8_t)(1U << i);
            if (pressed) {
                events.pressed |= bit;
            } else {
                events.released |= bit;
            }
        }
    }
    return events;
}
