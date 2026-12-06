#ifndef MAZE_RENDER_H
#define MAZE_RENDER_H

#include "maze_game.h"

enum { MAZE_LEVEL_COUNT = 2 };

typedef enum {
    MAZE_SCREEN_MENU,
    MAZE_SCREEN_GAME,
    MAZE_SCREEN_PAUSE,
    MAZE_SCREEN_RESULT,
} maze_screen_t;

typedef struct {
    maze_view_t game;
    maze_screen_t screen;
    uint8_t menu_selection;
} maze_screen_view_t;

/* The display task passes NULL for the first frame. */
void maze_render(const maze_screen_view_t *view, const maze_screen_view_t *previous);

#endif
