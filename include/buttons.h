#ifndef BUTTONS_H
#define BUTTONS_H

#include <stdint.h>

enum { BUTTON_COUNT = 2 };

typedef struct {
    uint8_t pressed;
    uint8_t released;
} button_events_t;

void buttons_init(void);

/* Event masks use bit 0 for button 1 (PB8) and bit 1 for button 2 (PB9). */
button_events_t buttons_poll(uint32_t now_ms);

#endif
