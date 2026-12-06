#include <stddef.h>
#include <string.h>

#include "maze_render.h"
#include "maze_sprites.h"
#include "st7789.h"

_Static_assert(MAZE_COLUMNS * MAZE_TILE_SIZE == ST7789_WIDTH, "Maze width must fit the display");
_Static_assert(MAZE_ROWS * MAZE_TILE_SIZE + MAZE_HUD_HEIGHT == ST7789_HEIGHT,
               "Maze and score bar must fit the display");

enum {
    HUD_BACKGROUND = 0x1106,
    HUD_TEXT = 0xFFFF,
    HUD_SCORE = 0xFE6D,
    HUD_STATUS = 0x9F9F,
    HUD_LOST = 0xFB6C,
    GLYPH_WIDTH = 3,
    GLYPH_HEIGHT = 5,
    GLYPH_SCALE = 2,
    GLYPH_ADVANCE = 8,
};

/* Only the display task accesses these buffers. */
static uint16_t tile_pixels[MAZE_TILE_SIZE * MAZE_TILE_SIZE];
static uint16_t hud_pixels[ST7789_WIDTH * MAZE_HUD_HEIGHT];

#define GLYPH(a, b, c, d, e) ((a) << 12 | (b) << 9 | (c) << 6 | (d) << 3 | (e))

static void draw_glyph(unsigned x, char character, uint16_t color)
{
    static const uint16_t digits[] = {
        GLYPH(7, 5, 5, 5, 7), GLYPH(2, 6, 2, 2, 7), GLYPH(7, 1, 7, 4, 7),
        GLYPH(7, 1, 7, 1, 7), GLYPH(5, 5, 7, 1, 1), GLYPH(7, 4, 7, 1, 7),
        GLYPH(7, 4, 7, 5, 7), GLYPH(7, 1, 1, 1, 1), GLYPH(7, 5, 7, 5, 7),
        GLYPH(7, 5, 7, 1, 7),
    };
    static const uint16_t letters[26] = {
        ['A' - 'A'] = GLYPH(2, 5, 7, 5, 5),
        ['B' - 'A'] = GLYPH(6, 5, 6, 5, 6),
        ['C' - 'A'] = GLYPH(7, 4, 4, 4, 7),
        ['D' - 'A'] = GLYPH(6, 5, 5, 5, 6),
        ['E' - 'A'] = GLYPH(7, 4, 6, 4, 7),
        ['I' - 'A'] = GLYPH(7, 2, 2, 2, 7),
        ['L' - 'A'] = GLYPH(4, 4, 4, 4, 7),
        ['M' - 'A'] = GLYPH(5, 7, 7, 5, 5),
        ['N' - 'A'] = GLYPH(5, 7, 7, 7, 5),
        ['O' - 'A'] = GLYPH(7, 5, 5, 5, 7),
        ['P' - 'A'] = GLYPH(6, 5, 6, 4, 4),
        ['R' - 'A'] = GLYPH(6, 5, 6, 5, 5),
        ['S' - 'A'] = GLYPH(7, 4, 7, 1, 7),
        ['T' - 'A'] = GLYPH(7, 2, 2, 2, 2),
        ['U' - 'A'] = GLYPH(5, 5, 5, 5, 7),
        ['V' - 'A'] = GLYPH(5, 5, 5, 5, 2),
        ['Z' - 'A'] = GLYPH(7, 1, 2, 4, 7),
    };
    uint16_t pattern = 0;
    if (character >= '0' && character <= '9') {
        pattern = digits[character - '0'];
    } else if (character >= 'A' && character <= 'Z') {
        pattern = letters[character - 'A'];
    }

    const unsigned top = (MAZE_HUD_HEIGHT - GLYPH_HEIGHT * GLYPH_SCALE) / 2;
    for (unsigned row = 0; row < GLYPH_HEIGHT; ++row) {
        const unsigned bits = pattern >> ((GLYPH_HEIGHT - 1U - row) * GLYPH_WIDTH);
        for (unsigned column = 0; column < GLYPH_WIDTH; ++column) {
            if ((bits & (1U << (GLYPH_WIDTH - 1U - column))) != 0U) {
                const unsigned pixel = (top + row * GLYPH_SCALE) * ST7789_WIDTH + x + column * GLYPH_SCALE;
                hud_pixels[pixel] = color;
                hud_pixels[pixel + 1] = color;
                hud_pixels[pixel + ST7789_WIDTH] = color;
                hud_pixels[pixel + ST7789_WIDTH + 1] = color;
            }
        }
    }
}

static void draw_text(unsigned x, const char *text, uint16_t color)
{
    for (; *text != '\0'; ++text, x += GLYPH_ADVANCE) {
        draw_glyph(x, *text, color);
    }
}

static void draw_number(unsigned x, unsigned digits, unsigned value)
{
    while (digits > 0U) {
        --digits;
        draw_glyph(x + digits * GLYPH_ADVANCE, (char)('0' + value % 10U), HUD_SCORE);
        value /= 10U;
    }
}

static void draw_hud(const maze_view_t *view)
{
    for (size_t i = 0; i < sizeof hud_pixels / sizeof hud_pixels[0]; ++i) {
        hud_pixels[i] = HUD_BACKGROUND;
    }
    draw_text(4, "PONTOS", HUD_TEXT);
    draw_number(60, 5, view->score);
    draw_text(108, "INIM", HUD_TEXT);
    draw_number(148, 1, view->enemies_alive);

    if (view->outcome == MAZE_WON) {
        draw_text(164, "VENCEU", HUD_STATUS);
    } else if (view->outcome == MAZE_LOST) {
        draw_text(164, "MORREU", HUD_LOST);
    } else if (view->input_state == MAZE_SENSOR_WAIT) {
        draw_text(160, "SEM SENSOR", HUD_STATUS);
    } else if (view->input_state == MAZE_CALIBRATING) {
        draw_text(160, "CALIBRANDO", HUD_STATUS);
    } else if (view->power_seconds != 0U) {
        draw_text(164, "AZUL", HUD_STATUS);
        draw_number(204, 2, view->power_seconds);
        draw_text(220, "S", HUD_STATUS);
    } else {
        draw_text(164, "POCAO", HUD_TEXT);
        draw_number(212, 2, view->potions);
    }
    st7789_draw_pixels(0, 0, ST7789_WIDTH, MAZE_HUD_HEIGHT, hud_pixels);
}

static void overlay_sprite(const maze_sprite_t *sprite, int offset_x, int offset_y)
{
    if (offset_x <= -MAZE_TILE_SIZE || offset_x >= MAZE_TILE_SIZE ||
        offset_y <= -MAZE_TILE_SIZE || offset_y >= MAZE_TILE_SIZE) {
        return;
    }
    for (int y = 0; y < MAZE_TILE_SIZE; ++y) {
        const unsigned source_y = (unsigned)(y - offset_y);
        if (source_y >= MAZE_TILE_SIZE) {
            continue;
        }
        for (int x = 0; x < MAZE_TILE_SIZE; ++x) {
            const unsigned source_x = (unsigned)(x - offset_x);
            if (source_x < MAZE_TILE_SIZE && (sprite->opaque[source_y] & (1U << source_x)) != 0U) {
                tile_pixels[y * MAZE_TILE_SIZE + x] = sprite->pixels[source_y * MAZE_TILE_SIZE + source_x];
            }
        }
    }
}

static void draw_tile(const maze_view_t *view, unsigned column, unsigned row)
{
    const maze_sprite_t *base = maze_is_wall(view->level, column, row) ? &maze_sprite_wall : &maze_sprite_floor;
    memcpy(tile_pixels, base->pixels, sizeof tile_pixels);
    if ((view->pickups[row] & (1U << column)) != 0U) {
        overlay_sprite(&maze_sprite_pickup, 0, 0);
    }

    const int x = (int)column * MAZE_TILE_SIZE;
    const int y = (int)row * MAZE_TILE_SIZE;
    const maze_sprite_t *enemy_sprite = view->power_seconds != 0U ? &maze_sprite_enemy_vulnerable : &maze_sprite_enemy;
    for (unsigned i = 0; i < view->level->enemy_count; ++i) {
        if ((view->enemy_mask & (1U << i)) != 0U) {
            overlay_sprite(enemy_sprite, view->enemies[i].x - MAZE_TILE_SIZE / 2 - x,
                           view->enemies[i].y - MAZE_TILE_SIZE / 2 - y);
        }
    }
    overlay_sprite(&maze_sprite_player, view->player.x - MAZE_TILE_SIZE / 2 - x,
                   view->player.y - MAZE_TILE_SIZE / 2 - y);
    st7789_draw_pixels(x, y + MAZE_HUD_HEIGHT, MAZE_TILE_SIZE, MAZE_TILE_SIZE, tile_pixels);
}

static void mark_sprite_tiles(uint16_t dirty[MAZE_ROWS], maze_sprite_position_t position)
{
    const unsigned left = (position.x - MAZE_TILE_SIZE / 2) / MAZE_TILE_SIZE;
    const unsigned right = (position.x + MAZE_TILE_SIZE / 2 - 1) / MAZE_TILE_SIZE;
    const unsigned top = (position.y - MAZE_TILE_SIZE / 2) / MAZE_TILE_SIZE;
    const unsigned bottom = (position.y + MAZE_TILE_SIZE / 2 - 1) / MAZE_TILE_SIZE;
    for (unsigned row = top; row <= bottom; ++row) {
        for (unsigned column = left; column <= right; ++column) {
            dirty[row] |= (uint16_t)(1U << column);
        }
    }
}

static void mark_moving_sprites(uint16_t dirty[MAZE_ROWS], const maze_view_t *view, const maze_view_t *previous)
{
    if (view->player.x != previous->player.x || view->player.y != previous->player.y) {
        mark_sprite_tiles(dirty, previous->player);
        mark_sprite_tiles(dirty, view->player);
    }

    const bool recolor = (view->power_seconds == 0U) != (previous->power_seconds == 0U);
    for (unsigned i = 0; i < view->level->enemy_count; ++i) {
        const bool was_alive = (previous->enemy_mask & (1U << i)) != 0U;
        const bool is_alive = (view->enemy_mask & (1U << i)) != 0U;
        if (was_alive == is_alive && !recolor &&
            view->enemies[i].x == previous->enemies[i].x && view->enemies[i].y == previous->enemies[i].y) {
            continue;
        }
        if (was_alive) {
            mark_sprite_tiles(dirty, previous->enemies[i]);
        }
        if (is_alive) {
            mark_sprite_tiles(dirty, view->enemies[i]);
        }
    }
}

void maze_render(const maze_view_t *view, const maze_view_t *previous)
{
    if (previous != NULL && view->level != previous->level) {
        previous = NULL;
    }
    if (previous == NULL || view->score != previous->score || view->enemies_alive != previous->enemies_alive ||
        view->potions != previous->potions || view->power_seconds != previous->power_seconds ||
        view->input_state != previous->input_state || view->outcome != previous->outcome) {
        draw_hud(view);
    }

    uint16_t dirty[MAZE_ROWS];
    for (unsigned row = 0; row < MAZE_ROWS; ++row) {
        dirty[row] = previous == NULL ? UINT16_MAX : view->pickups[row] ^ previous->pickups[row];
    }
    if (previous != NULL) {
        mark_moving_sprites(dirty, view, previous);
    }
    for (unsigned row = 0; row < MAZE_ROWS; ++row) {
        for (unsigned column = 0; column < MAZE_COLUMNS; ++column) {
            if ((dirty[row] & (1U << column)) != 0U) {
                draw_tile(view, column, row);
            }
        }
    }
}
