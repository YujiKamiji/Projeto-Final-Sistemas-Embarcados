#ifndef MAZE_GAME_H
#define MAZE_GAME_H

#include <stdbool.h>
#include <stdint.h>

enum {
    MAZE_TILE_SIZE = 16,
    MAZE_COLUMNS = 15,
    MAZE_ROWS = 14,
    MAZE_HUD_HEIGHT = 16,
    MAZE_STEP_MS = 20,
    MAZE_MAX_ENEMIES = 4,
};

typedef enum {
    MAZE_SENSOR_WAIT,
    MAZE_CALIBRATING,
    MAZE_CONTROL_READY,
} maze_input_state_t;

typedef enum {
    MAZE_PLAYING,
    MAZE_WON,
    MAZE_LOST,
} maze_outcome_t;

typedef struct {
    uint8_t column;
    uint8_t row;
} maze_tile_t;

typedef struct {
    char tiles[MAZE_ROWS][MAZE_COLUMNS + 1];
    maze_tile_t player_start;
    maze_tile_t enemy_starts[MAZE_MAX_ENEMIES];
    unsigned enemy_count;
    float enemy_speed;
} maze_level_t;

typedef struct {
    maze_tile_t tile;
    uint8_t direction;
    bool alive;
    float progress;
    uint32_t random;
} maze_enemy_t;

typedef struct {
    float x;
    float y;
} maze_position_t;

typedef struct {
    maze_position_t player;
    maze_position_t enemies[MAZE_MAX_ENEMIES];
} maze_positions_t;

typedef struct {
    const maze_level_t *level;
    float x;
    float y;
    float vx;
    float vy;
    uint16_t pickups[MAZE_ROWS];
    uint16_t score;
    uint16_t power_ms;
    uint8_t potions;
    uint8_t enemies_alive;
    maze_outcome_t outcome;
    maze_enemy_t enemies[MAZE_MAX_ENEMIES];
} maze_game_t;

typedef struct {
    uint16_t x;
    uint16_t y;
} maze_sprite_position_t;

typedef struct {
    const maze_level_t *level;
    uint16_t pickups[MAZE_ROWS];
    maze_sprite_position_t player;
    maze_sprite_position_t enemies[MAZE_MAX_ENEMIES];
    uint16_t score;
    uint8_t enemy_mask;
    uint8_t enemies_alive;
    uint8_t potions;
    uint8_t power_seconds;
    maze_input_state_t input_state;
    maze_outcome_t outcome;
} maze_view_t;

extern const maze_level_t maze_level_one;

bool maze_is_wall(const maze_level_t *level, unsigned column, unsigned row);
void maze_reset(maze_game_t *game, const maze_level_t *level);
void maze_stop(maze_game_t *game);
maze_positions_t maze_positions(const maze_game_t *game);
void maze_step_player(maze_game_t *game, float tilt_x_g, float tilt_y_g);
void maze_step_enemy(const maze_level_t *level, maze_enemy_t *enemy, bool vulnerable);
void maze_resolve_step(maze_game_t *game, const maze_positions_t *before);
void maze_make_view(const maze_game_t *game, maze_input_state_t input_state, maze_view_t *view);

#endif
