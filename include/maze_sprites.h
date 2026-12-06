#ifndef MAZE_SPRITES_H
#define MAZE_SPRITES_H

#include "maze_game.h"

typedef struct {
    uint16_t pixels[MAZE_TILE_SIZE * MAZE_TILE_SIZE];
    uint16_t opaque[MAZE_TILE_SIZE];
} maze_sprite_t;

extern const maze_sprite_t maze_sprite_floor;
extern const maze_sprite_t maze_sprite_wall;
extern const maze_sprite_t maze_sprite_pickup;
extern const maze_sprite_t maze_sprite_player;
extern const maze_sprite_t maze_sprite_enemy;
extern const maze_sprite_t maze_sprite_enemy_vulnerable;

#endif
