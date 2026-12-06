#ifndef ST7789_H
#define ST7789_H

#include <stdint.h>

/* Configure shared GPIO registers before the scheduler starts. */
void st7789_setup_bus(uint32_t pclk2_hz);

/* Initialize and draw from the task that owns the display. */
void st7789_init(void);
void st7789_fill(uint16_t rgb565);

#endif
