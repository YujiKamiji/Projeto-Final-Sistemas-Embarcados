#ifndef MAZE_RENDER_H
#define MAZE_RENDER_H

#include "maze_game.h"

/* The display task passes NULL for the first frame. */
void maze_render(const maze_view_t *view, const maze_view_t *previous);

#endif
