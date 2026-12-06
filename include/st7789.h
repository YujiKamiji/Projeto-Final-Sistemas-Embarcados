#ifndef ST7789_H
#define ST7789_H

#include <stdint.h>

enum { ST7789_WIDTH = 240, ST7789_HEIGHT = 240 };

/* Configure shared GPIO registers before the scheduler starts. */
void st7789_setup_bus(uint32_t pclk2_hz);

/* Initialize and draw from the task that owns the display. */
void st7789_init(void);
void st7789_draw_pixels(uint16_t x, uint16_t y, uint16_t width, uint16_t height, const uint16_t *pixels);

#endif
