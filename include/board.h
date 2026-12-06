#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>
#include <stdint.h>

/* Returns whether the 48 MHz USB clock and USB pins are ready. */
bool board_init(void);
uint32_t board_millis(void);
void board_set_status_led(bool on);
void board_halt(void) __attribute__((noreturn));

#endif
