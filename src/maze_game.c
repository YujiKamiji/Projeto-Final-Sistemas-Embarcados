#include <string.h>

#include "maze_game.h"

/* # is a wall, . is open floor, and o is a potion spawn. */
const maze_level_t maze_level_one = {
    .tiles = {
        "###############",
        "#...#....o....#",
        "#.#.#.###.###.#",
        "#o#...#.....#.#",
        "#.#####.###.#o#",
        "#.....#...#...#",
        "###.#.###.#.###",
        "#...#.....#...#",
        "#.###.###.###.#",
        "#...#.#o#.....#",
        "#.#...#.#.###.#",
        "#.#.###...#.#.#",
        "#.......#.....#",
        "###############",
    },
    .player_start = {1, 1},
    .enemy_starts = {{13, 1}, {9, 11}, {1, 12}},
    .enemy_count = 3,
    .enemy_speed = 36.0f,
};

const maze_level_t maze_level_two = {
    .tiles = {
        "###############",
        "#....#...#....#",
        "#.##.#.#.#.##.#",
        "#....#.#.#....#",
        "###....#....###",
        "#o..##...##..o#",
        "#.#....#....#.#",
        "#.#.##...##.#.#",
        "#...#..o..#...#",
        "###...###...###",
        "#...#.....#...#",
        "#.#...###...#.#",
        "#...#o....#...#",
        "###############",
    },
    .player_start = {7, 12},
    .enemy_starts = {{1, 1}, {13, 1}, {1, 8}, {13, 8}},
    .enemy_count = 4,
    .enemy_speed = 54.0f,
};

enum {
    POTION_DURATION_MS = 10000,
    POTION_POINTS = 10,
    ENEMY_POINTS = 100,
    DIRECTION_COUNT = 4,
    NO_DIRECTION = DIRECTION_COUNT,
};

/* Opposite directions are two entries apart. */
static const int8_t column_step[DIRECTION_COUNT] = {1, 0, -1, 0};
static const int8_t row_step[DIRECTION_COUNT] = {0, 1, 0, -1};
static const float player_radius = 6.0f;
static const float enemy_radius = 6.0f;
static const float dead_zone_g = 0.045f;
static const float acceleration_per_g = 800.0f;
static const float damping_per_step = 0.96f;
static const float max_speed = 95.0f;
static const float step_seconds = MAZE_STEP_MS / 1000.0f;

bool maze_is_wall(const maze_level_t *level, unsigned column, unsigned row)
{
    return column >= MAZE_COLUMNS || row >= MAZE_ROWS || level->tiles[row][column] == '#';
}

static maze_position_t tile_center(maze_tile_t tile)
{
    return (maze_position_t){
        tile.column * MAZE_TILE_SIZE + MAZE_TILE_SIZE / 2,
        tile.row * MAZE_TILE_SIZE + MAZE_TILE_SIZE / 2,
    };
}

void maze_reset(maze_game_t *game, const maze_level_t *level)
{
    const maze_position_t start = tile_center(level->player_start);
    *game = (maze_game_t){.level = level, .x = start.x, .y = start.y,
                          .enemies_alive = level->enemy_count};
    for (unsigned row = 0; row < MAZE_ROWS; ++row) {
        for (unsigned column = 0; column < MAZE_COLUMNS; ++column) {
            if (level->tiles[row][column] == 'o') {
                game->pickups[row] |= (uint16_t)(1U << column);
                ++game->potions;
            }
        }
    }
    for (unsigned i = 0; i < level->enemy_count; ++i) {
        game->enemies[i] = (maze_enemy_t){.tile = level->enemy_starts[i],
                                         .direction = NO_DIRECTION, .alive = true,
                                         .random = (i + 1U) * 0x9E3779B9U};
    }
}

void maze_stop(maze_game_t *game)
{
    game->vx = 0.0f;
    game->vy = 0.0f;
}

static float next_velocity(float velocity, float tilt_g)
{
    if (tilt_g > dead_zone_g) {
        tilt_g -= dead_zone_g;
    } else if (tilt_g < -dead_zone_g) {
        tilt_g += dead_zone_g;
    } else {
        tilt_g = 0.0f;
    }

    velocity = (velocity + tilt_g * acceleration_per_g * step_seconds) * damping_per_step;
    if (velocity > max_speed) {
        return max_speed;
    }
    if (velocity < -max_speed) {
        return -max_speed;
    }
    return velocity;
}

static bool can_occupy(const maze_level_t *level, float x, float y)
{
    const float left = x - player_radius;
    const float right = x + player_radius;
    const float top = y - player_radius;
    const float bottom = y + player_radius;
    if (left < 0 || top < 0 || right >= MAZE_COLUMNS * MAZE_TILE_SIZE || bottom >= MAZE_ROWS * MAZE_TILE_SIZE) {
        return false;
    }

    const unsigned first_column = (unsigned)(left / MAZE_TILE_SIZE);
    const unsigned last_column = (unsigned)(right / MAZE_TILE_SIZE);
    const unsigned first_row = (unsigned)(top / MAZE_TILE_SIZE);
    const unsigned last_row = (unsigned)(bottom / MAZE_TILE_SIZE);
    for (unsigned row = first_row; row <= last_row; ++row) {
        for (unsigned column = first_column; column <= last_column; ++column) {
            if (maze_is_wall(level, column, row)) {
                return false;
            }
        }
    }
    return true;
}

static void add_score(maze_game_t *game, unsigned points)
{
    const unsigned score = game->score + points;
    game->score = score <= UINT16_MAX ? score : UINT16_MAX;
}

void maze_step_player(maze_game_t *game, float tilt_x_g, float tilt_y_g)
{
    game->power_ms = game->power_ms > MAZE_STEP_MS ? game->power_ms - MAZE_STEP_MS : 0U;
    game->vx = next_velocity(game->vx, tilt_x_g);
    game->vy = next_velocity(game->vy, tilt_y_g);

    /* The speed cap keeps each step under two pixels. Test each axis to allow wall sliding. */
    const float next_x = game->x + game->vx * step_seconds;
    if (can_occupy(game->level, next_x, game->y)) {
        game->x = next_x;
    } else {
        game->vx = 0.0f;
    }
    const float next_y = game->y + game->vy * step_seconds;
    if (can_occupy(game->level, game->x, next_y)) {
        game->y = next_y;
    } else {
        game->vy = 0.0f;
    }

    const unsigned row = (unsigned)(game->y / MAZE_TILE_SIZE);
    const unsigned column = (unsigned)(game->x / MAZE_TILE_SIZE);
    const uint16_t pickup = (uint16_t)(1U << column);
    if ((game->pickups[row] & pickup) != 0U) {
        game->pickups[row] &= (uint16_t)~pickup;
        --game->potions;
        game->power_ms = POTION_DURATION_MS;
        add_score(game, POTION_POINTS);
    }
}

static unsigned choose_direction(const maze_level_t *level, maze_enemy_t *enemy)
{
    const unsigned reverse = enemy->direction == NO_DIRECTION ? NO_DIRECTION :
                             (enemy->direction + 2U) % DIRECTION_COUNT;
    uint8_t candidates[DIRECTION_COUNT];
    unsigned count = 0U;
    unsigned fallback = NO_DIRECTION;
    for (unsigned i = 0; i < DIRECTION_COUNT; ++i) {
        if (maze_is_wall(level, enemy->tile.column + column_step[i], enemy->tile.row + row_step[i])) {
            continue;
        }
        if (i == reverse) {
            fallback = i;
        } else {
            candidates[count++] = i;
        }
    }
    if (count == 0U) {
        return fallback;
    }
    if (count == 1U) {
        return candidates[0];
    }

    enemy->random ^= enemy->random << 13;
    enemy->random ^= enemy->random >> 17;
    enemy->random ^= enemy->random << 5;
    return candidates[enemy->random % count];
}

void maze_step_enemy(const maze_level_t *level, maze_enemy_t *enemy, bool vulnerable)
{
    if (enemy->progress == 0.0f) {
        enemy->direction = choose_direction(level, enemy);
        if (enemy->direction == NO_DIRECTION) {
            return;
        }
    }
    const float speed = vulnerable ? level->enemy_speed * 0.7f : level->enemy_speed;
    enemy->progress += speed * step_seconds;
    if (enemy->progress >= MAZE_TILE_SIZE) {
        enemy->tile.column += column_step[enemy->direction];
        enemy->tile.row += row_step[enemy->direction];
        enemy->progress = 0.0f;
    }
}

static maze_position_t enemy_position(const maze_enemy_t *enemy)
{
    maze_position_t position = tile_center(enemy->tile);
    if (enemy->direction != NO_DIRECTION) {
        position.x += column_step[enemy->direction] * enemy->progress;
        position.y += row_step[enemy->direction] * enemy->progress;
    }
    return position;
}

maze_positions_t maze_positions(const maze_game_t *game)
{
    maze_positions_t positions = {.player = {game->x, game->y}};
    for (unsigned i = 0; i < game->level->enemy_count; ++i) {
        if (game->enemies[i].alive) {
            positions.enemies[i] = enemy_position(&game->enemies[i]);
        }
    }
    return positions;
}

static bool touching(const maze_positions_t *before, const maze_positions_t *after, unsigned index)
{
    /* Find the closest point along the relative movement over this step. */
    const float x = before->player.x - before->enemies[index].x;
    const float y = before->player.y - before->enemies[index].y;
    const float dx = after->player.x - after->enemies[index].x - x;
    const float dy = after->player.y - after->enemies[index].y - y;
    const float length_squared = dx * dx + dy * dy;
    float t = 0.0f;
    if (length_squared > 0.0f) {
        t = -(x * dx + y * dy) / length_squared;
        t = t < 0.0f ? 0.0f : t;
        t = t > 1.0f ? 1.0f : t;
    }
    const float closest_x = x + t * dx;
    const float closest_y = y + t * dy;
    const float radius = player_radius + enemy_radius;
    return closest_x * closest_x + closest_y * closest_y <= radius * radius;
}

static void restock_potion(maze_game_t *game, const maze_positions_t *positions)
{
    uint16_t occupied[MAZE_ROWS] = {0};
    const unsigned player_row = (unsigned)(positions->player.y / MAZE_TILE_SIZE);
    const unsigned player_column = (unsigned)(positions->player.x / MAZE_TILE_SIZE);
    occupied[player_row] = (uint16_t)(1U << player_column);
    for (unsigned i = 0; i < game->level->enemy_count; ++i) {
        if (game->enemies[i].alive) {
            const unsigned row = (unsigned)(positions->enemies[i].y / MAZE_TILE_SIZE);
            const unsigned column = (unsigned)(positions->enemies[i].x / MAZE_TILE_SIZE);
            occupied[row] |= (uint16_t)(1U << column);
        }
    }
    for (unsigned row = 0; row < MAZE_ROWS; ++row) {
        for (unsigned column = 0; column < MAZE_COLUMNS; ++column) {
            const uint16_t tile = (uint16_t)(1U << column);
            if (game->level->tiles[row][column] == 'o' && (occupied[row] & tile) == 0U) {
                game->pickups[row] = tile;
                game->potions = 1U;
                return;
            }
        }
    }
}

void maze_resolve_step(maze_game_t *game, const maze_positions_t *before)
{
    const maze_positions_t after = maze_positions(game);
    for (unsigned i = 0; i < game->level->enemy_count; ++i) {
        if (!game->enemies[i].alive || !touching(before, &after, i)) {
            continue;
        }
        if (game->power_ms == 0U) {
            game->outcome = MAZE_LOST;
            maze_stop(game);
            return;
        }
        game->enemies[i].alive = false;
        --game->enemies_alive;
        add_score(game, ENEMY_POINTS);
    }
    if (game->enemies_alive == 0U) {
        game->outcome = MAZE_WON;
        maze_stop(game);
    } else if (game->power_ms == 0U && game->potions == 0U) {
        restock_potion(game, &after);
    }
}

static maze_sprite_position_t sprite_position(maze_position_t position)
{
    return (maze_sprite_position_t){(uint16_t)(position.x + 0.5f), (uint16_t)(position.y + 0.5f)};
}

void maze_make_view(const maze_game_t *game, maze_input_state_t input_state, maze_view_t *view)
{
    const maze_positions_t positions = maze_positions(game);
    *view = (maze_view_t){
        .level = game->level,
        .player = sprite_position(positions.player),
        .score = game->score,
        .power_seconds = (game->power_ms + 999U) / 1000U,
        .input_state = input_state,
        .outcome = game->outcome,
    };
    memcpy(view->pickups, game->pickups, sizeof view->pickups);
    for (unsigned i = 0; i < game->level->enemy_count; ++i) {
        if (game->enemies[i].alive) {
            view->enemy_mask |= (uint8_t)(1U << i);
            view->enemies[i] = sprite_position(positions.enemies[i]);
        }
    }
}
