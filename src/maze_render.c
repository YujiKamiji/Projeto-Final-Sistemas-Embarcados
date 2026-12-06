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
    PANEL_BACKGROUND = 0x0843,
    PANEL_BORDER = 0x324E,
    PANEL_MUTED = 0x94B6,
    GLYPH_WIDTH = 3,
    GLYPH_HEIGHT = 5,
    GLYPH_SCALE = 2,
    BAND_HEIGHT = MAZE_TILE_SIZE,
    MENU_OPTIONS_Y = 96,
    MENU_OPTION_SPACING = 40,
    PAUSE_X = 16,
    PAUSE_Y = 80,
    PAUSE_WIDTH = ST7789_WIDTH - 2 * PAUSE_X,
    PAUSE_HEIGHT = 96,
};

_Static_assert(ST7789_HEIGHT % BAND_HEIGHT == 0 && (unsigned)MAZE_HUD_HEIGHT <= BAND_HEIGHT,
               "Display bands must fit the screen and the HUD");
_Static_assert(PAUSE_X % MAZE_TILE_SIZE == 0 && PAUSE_WIDTH % MAZE_TILE_SIZE == 0 &&
               (PAUSE_Y - MAZE_HUD_HEIGHT) % MAZE_TILE_SIZE == 0 && PAUSE_HEIGHT % MAZE_TILE_SIZE == 0,
               "The pause panel must cover whole tiles");

typedef struct {
    unsigned x;
    unsigned y;
    unsigned width;
    unsigned height;
} display_band_t;

/* Only the display task accesses these buffers. */
static uint16_t tile_pixels[MAZE_TILE_SIZE * MAZE_TILE_SIZE];
static uint16_t band_pixels[ST7789_WIDTH * BAND_HEIGHT];

#define GLYPH(a, b, c, d, e) ((a) << 12 | (b) << 9 | (c) << 6 | (d) << 3 | (e))

static void paint_rect(const display_band_t *band, unsigned x, unsigned y,
                       unsigned width, unsigned height, uint16_t color)
{
    const unsigned left = x > band->x ? x : band->x;
    const unsigned top = y > band->y ? y : band->y;
    const unsigned band_right = band->x + band->width;
    const unsigned band_bottom = band->y + band->height;
    const unsigned right = x + width < band_right ? x + width : band_right;
    const unsigned bottom = y + height < band_bottom ? y + height : band_bottom;
    if (left >= right || top >= bottom) {
        return;
    }
    for (unsigned row = top; row < bottom; ++row) {
        uint16_t *pixel = &band_pixels[(row - band->y) * band->width + left - band->x];
        for (unsigned column = left; column < right; ++column) {
            *pixel++ = color;
        }
    }
}

static void send_band(const display_band_t *band)
{
    st7789_draw_pixels(band->x, band->y, band->width, band->height, band_pixels);
}

static uint16_t glyph_pattern(unsigned character)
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
        ['F' - 'A'] = GLYPH(7, 4, 6, 4, 4),
        ['G' - 'A'] = GLYPH(7, 4, 5, 5, 7),
        ['I' - 'A'] = GLYPH(7, 2, 2, 2, 7),
        ['J' - 'A'] = GLYPH(1, 1, 1, 5, 7),
        ['L' - 'A'] = GLYPH(4, 4, 4, 4, 7),
        ['M' - 'A'] = GLYPH(5, 7, 7, 5, 5),
        ['N' - 'A'] = GLYPH(5, 7, 7, 7, 5),
        ['O' - 'A'] = GLYPH(7, 5, 5, 5, 7),
        ['P' - 'A'] = GLYPH(6, 5, 6, 4, 4),
        ['Q' - 'A'] = GLYPH(7, 5, 5, 7, 1),
        ['R' - 'A'] = GLYPH(6, 5, 6, 5, 5),
        ['S' - 'A'] = GLYPH(7, 4, 7, 1, 7),
        ['T' - 'A'] = GLYPH(7, 2, 2, 2, 2),
        ['U' - 'A'] = GLYPH(5, 5, 5, 5, 7),
        ['V' - 'A'] = GLYPH(5, 5, 5, 5, 2),
        ['Y' - 'A'] = GLYPH(5, 5, 2, 2, 2),
    };
    static const uint16_t lower[26] = {
        ['c' - 'a'] = GLYPH(0, 7, 4, 4, 7),
        ['e' - 'a'] = GLYPH(0, 7, 5, 6, 7),
        ['n' - 'a'] = GLYPH(0, 6, 5, 5, 5),
        ['o' - 'a'] = GLYPH(0, 7, 5, 5, 7),
        ['r' - 'a'] = GLYPH(0, 6, 5, 4, 4),
        ['u' - 'a'] = GLYPH(0, 5, 5, 5, 7),
    };
    if (character == 0xEAU) {
        character = 'e';
    }
    if (character >= '0' && character <= '9') {
        return digits[character - '0'];
    }
    if (character >= 'A' && character <= 'Z') {
        return letters[character - 'A'];
    }
    if (character >= 'a' && character <= 'z') {
        return lower[character - 'a'];
    }
    return character == '!' ? GLYPH(2, 2, 2, 0, 2) : 0;
}

static void draw_glyph(const display_band_t *band, unsigned x, unsigned y, unsigned scale,
                       unsigned character, uint16_t color)
{
    if (character == 0xEAU) { /* ê */
        paint_rect(band, x + scale, y - scale, scale, scale, color);
        paint_rect(band, x, y, scale, scale, color);
        paint_rect(band, x + 2U * scale, y, scale, scale, color);
    }
    if (y >= band->y + band->height || y + GLYPH_HEIGHT * scale <= band->y) {
        return;
    }
    const uint16_t pattern = glyph_pattern(character);
    for (unsigned row = 0; row < GLYPH_HEIGHT; ++row) {
        const unsigned bits = pattern >> ((GLYPH_HEIGHT - 1U - row) * GLYPH_WIDTH);
        for (unsigned column = 0; column < GLYPH_WIDTH; ++column) {
            if ((bits & (1U << (GLYPH_WIDTH - 1U - column))) != 0U) {
                paint_rect(band, x + column * scale, y + row * scale, scale, scale, color);
            }
        }
    }
}

static unsigned next_character(const char **text)
{
    const unsigned first = (uint8_t)**text;
    ++*text;
    const unsigned next = (uint8_t)**text;
    if ((first & 0xE0U) == 0xC0U && (next & 0xC0U) == 0x80U) {
        ++*text;
        return ((first & 0x1FU) << 6) | (next & 0x3FU);
    }
    return first;
}

static void draw_text(const display_band_t *band, unsigned x, unsigned y, unsigned scale,
                      const char *text, uint16_t color)
{
    for (; *text != '\0'; x += (GLYPH_WIDTH + 1) * scale) {
        draw_glyph(band, x, y, scale, next_character(&text), color);
    }
}

static void draw_centered(const display_band_t *band, unsigned y, unsigned scale, const char *text, uint16_t color)
{
    const char *end = text;
    unsigned characters = 0;
    while (*end != '\0') {
        next_character(&end);
        ++characters;
    }
    const unsigned width = (characters * (GLYPH_WIDTH + 1) - 1U) * scale;
    draw_text(band, (ST7789_WIDTH - width) / 2, y, scale, text, color);
}

static void draw_number(const display_band_t *band, unsigned x, unsigned y, unsigned scale,
                        unsigned digits, unsigned value)
{
    while (digits > 0U) {
        --digits;
        draw_glyph(band, x + digits * (GLYPH_WIDTH + 1) * scale, y, scale, '0' + value % 10U, HUD_SCORE);
        value /= 10U;
    }
}

static void draw_hud(const maze_view_t *view)
{
    const display_band_t band = {0, 0, ST7789_WIDTH, MAZE_HUD_HEIGHT};
    const unsigned top = (MAZE_HUD_HEIGHT - GLYPH_HEIGHT * GLYPH_SCALE) / 2;
    paint_rect(&band, 0, 0, band.width, band.height, HUD_BACKGROUND);
    draw_text(&band, 4, top, GLYPH_SCALE, "PONTOS", HUD_TEXT);
    draw_number(&band, 60, top, GLYPH_SCALE, 5, view->score);

    if (view->input_state == MAZE_SENSOR_WAIT) {
        draw_text(&band, 160, top, GLYPH_SCALE, "SEM SENSOR", HUD_STATUS);
    } else if (view->input_state == MAZE_CALIBRATING) {
        draw_text(&band, 160, top, GLYPH_SCALE, "CALIBRANDO", HUD_STATUS);
    } else if (view->power_seconds != 0U) {
        draw_text(&band, 156, top, GLYPH_SCALE, "ATAQUE", HUD_STATUS);
        draw_number(&band, 212, top, GLYPH_SCALE, 2, view->power_seconds);
        draw_text(&band, 228, top, GLYPH_SCALE, "S", HUD_STATUS);
    }
    send_band(&band);
}

static void draw_menu(const maze_screen_view_t *view, bool options_only)
{
    static const char *const labels[MAZE_LEVEL_COUNT] = {"FASE 1", "FASE 2"};
    const unsigned first_band = options_only ? MENU_OPTIONS_Y : 0;
    const unsigned last_band = options_only ? MENU_OPTIONS_Y + MAZE_LEVEL_COUNT * MENU_OPTION_SPACING : ST7789_HEIGHT;
    for (unsigned y = first_band; y < last_band; y += BAND_HEIGHT) {
        const display_band_t band = {0, y, ST7789_WIDTH, BAND_HEIGHT};
        paint_rect(&band, 0, y, band.width, band.height, PANEL_BACKGROUND);
        paint_rect(&band, 32, 22, 176, 1, PANEL_BORDER);
        draw_centered(&band, 50, 4, "SLIME SLAYER", HUD_TEXT);
        paint_rect(&band, 104, 78, 32, 2, HUD_SCORE);

        for (unsigned i = 0; i < MAZE_LEVEL_COUNT; ++i) {
            const unsigned top = MENU_OPTIONS_Y + i * MENU_OPTION_SPACING;
            const bool selected = i == view->menu_selection;
            const uint16_t border = selected ? HUD_SCORE : PANEL_BORDER;
            paint_rect(&band, 32, top, 176, 32, border);
            paint_rect(&band, 33, top + 1, 174, 30, HUD_BACKGROUND);
            if (selected) {
                paint_rect(&band, 33, top + 1, 3, 30, HUD_SCORE);
            }
            draw_text(&band, 48, top + 11, GLYPH_SCALE, labels[i], HUD_TEXT);
        }

        draw_centered(&band, 194, GLYPH_SCALE, "B1 TROCAR   B2 JOGAR", HUD_STATUS);
        paint_rect(&band, 32, 216, 176, 1, PANEL_BORDER);
        send_band(&band);
    }
}

static void draw_pause(void)
{
    for (unsigned y = PAUSE_Y; y < PAUSE_Y + PAUSE_HEIGHT; y += BAND_HEIGHT) {
        const display_band_t band = {PAUSE_X, y, PAUSE_WIDTH, BAND_HEIGHT};
        paint_rect(&band, PAUSE_X, PAUSE_Y, PAUSE_WIDTH, PAUSE_HEIGHT, HUD_SCORE);
        paint_rect(&band, PAUSE_X + 2, PAUSE_Y + 2, PAUSE_WIDTH - 4, PAUSE_HEIGHT - 4, HUD_BACKGROUND);
        draw_centered(&band, PAUSE_Y + 20, 4, "PAUSADO", HUD_TEXT);
        draw_centered(&band, PAUSE_Y + 60, GLYPH_SCALE, "B1 CONTINUAR   B2 MENU", HUD_STATUS);
        send_band(&band);
    }
}

static void draw_result(const maze_view_t *view)
{
    const bool won = view->outcome == MAZE_WON;
    const uint16_t accent = won ? HUD_SCORE : HUD_LOST;
    for (unsigned y = 0; y < ST7789_HEIGHT; y += BAND_HEIGHT) {
        const display_band_t band = {0, y, ST7789_WIDTH, BAND_HEIGHT};
        paint_rect(&band, 0, y, band.width, band.height, PANEL_BACKGROUND);
        paint_rect(&band, 16, 24, 208, 192, PANEL_BORDER);
        paint_rect(&band, 17, 25, 206, 190, HUD_BACKGROUND);
        paint_rect(&band, 104, 62, 32, 3, accent);
        draw_centered(&band, 93, 4, won ? "Você Venceu!" : "Você Morreu!", accent);
        draw_text(&band, 72, 135, GLYPH_SCALE, "PONTOS", HUD_TEXT);
        draw_number(&band, 130, 135, GLYPH_SCALE, 5, view->score);
        draw_centered(&band, 183, GLYPH_SCALE, "VOLTANDO AO MENU", PANEL_MUTED);
        send_band(&band);
    }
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

static void draw_game(const maze_view_t *view, const maze_view_t *previous, bool clear_pause)
{
    if (previous != NULL && view->level != previous->level) {
        previous = NULL;
    }
    if (previous == NULL || view->score != previous->score || view->power_seconds != previous->power_seconds ||
        view->input_state != previous->input_state) {
        draw_hud(view);
    }

    uint16_t dirty[MAZE_ROWS];
    for (unsigned row = 0; row < MAZE_ROWS; ++row) {
        dirty[row] = previous == NULL ? UINT16_MAX : view->pickups[row] ^ previous->pickups[row];
    }
    if (previous != NULL) {
        mark_moving_sprites(dirty, view, previous);
    }
    if (clear_pause) {
        const unsigned first_row = (PAUSE_Y - MAZE_HUD_HEIGHT) / MAZE_TILE_SIZE;
        const uint16_t mask = ((1U << (PAUSE_WIDTH / MAZE_TILE_SIZE)) - 1U) << (PAUSE_X / MAZE_TILE_SIZE);
        for (unsigned row = first_row; row < first_row + PAUSE_HEIGHT / MAZE_TILE_SIZE; ++row) {
            dirty[row] |= mask;
        }
    }
    for (unsigned row = 0; row < MAZE_ROWS; ++row) {
        for (unsigned column = 0; column < MAZE_COLUMNS; ++column) {
            if ((dirty[row] & (1U << column)) != 0U) {
                draw_tile(view, column, row);
            }
        }
    }
}

void maze_render(const maze_screen_view_t *view, const maze_screen_view_t *previous)
{
    const bool same_screen = previous != NULL && view->screen == previous->screen;
    const bool had_maze = previous != NULL && (previous->screen == MAZE_SCREEN_GAME || previous->screen == MAZE_SCREEN_PAUSE);

    switch (view->screen) {
    case MAZE_SCREEN_MENU:
        draw_menu(view, same_screen);
        break;
    case MAZE_SCREEN_GAME:
        draw_game(&view->game, had_maze ? &previous->game : NULL, had_maze && previous->screen == MAZE_SCREEN_PAUSE);
        break;
    case MAZE_SCREEN_PAUSE:
        if (!same_screen) {
            draw_game(&view->game, had_maze ? &previous->game : NULL, false);
            draw_pause();
        }
        break;
    case MAZE_SCREEN_RESULT:
        if (!same_screen) {
            draw_result(&view->game);
        }
        break;
    }
}
