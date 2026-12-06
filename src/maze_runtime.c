#include <string.h>

#include "FreeRTOS.h"
#include "queue.h"
#include "semphr.h"
#include "task.h"

#include "board.h"
#include "maze_render.h"
#include "maze_runtime.h"
#include "st7789.h"

enum {
    PLAYER_STACK_WORDS = 384,
    DISPLAY_STACK_WORDS = 384,
    ENEMY_STACK_WORDS = 192,
    COMMAND_QUEUE_LENGTH = 8,
    NEUTRAL_SAMPLES = 16,
    MAX_SAMPLE_AGE_MS = 100,
    COUNTS_PER_G = 16384,
    /* Default mounting assumes sensor X points right and Y points up on the display. */
    TILT_X_SIGN = -1,
    TILT_Y_SIGN = 1,
};

typedef struct {
    acceleration_raw_t axes;
    uint32_t time_ms;
} tilt_sample_t;

typedef struct {
    int32_t sum_x;
    int32_t sum_y;
    int16_t zero_x;
    int16_t zero_y;
    unsigned count;
    uint32_t last_sample_ms;
    float x_g;
    float y_g;
} neutral_input_t;

typedef enum { RETRY, RECENTER } player_command_t;

typedef struct {
    const maze_level_t *level;
    maze_enemy_t enemy;
    bool vulnerable;
} enemy_job_t;

typedef struct {
    unsigned index;
    maze_enemy_t enemy;
} enemy_result_t;

static QueueHandle_t tilt_samples;
static QueueHandle_t commands;
static QueueHandle_t enemy_results;
static SemaphoreHandle_t view_mutex;
static SemaphoreHandle_t view_changed;
static maze_view_t shared_view;
static enemy_job_t enemy_jobs[MAZE_MAX_ENEMIES];
static TaskHandle_t enemy_tasks[MAZE_MAX_ENEMIES];

void maze_submit_acceleration(const acceleration_raw_t *axes, uint32_t time_ms)
{
    const tilt_sample_t sample = {.axes = *axes, .time_ms = time_ms};
    xQueueOverwrite(tilt_samples, &sample);
}

void maze_press_button(unsigned number)
{
    if (number != 1U && number != 2U) {
        return;
    }
    const player_command_t command = number == 1U ? RETRY : RECENTER;
    xQueueSend(commands, &command, 0);
}

static maze_input_state_t update_input(neutral_input_t *neutral)
{
    tilt_sample_t sample;
    if (xQueuePeek(tilt_samples, &sample, 0) != pdPASS ||
        board_millis() - sample.time_ms > MAX_SAMPLE_AGE_MS) {
        if (neutral->count < NEUTRAL_SAMPLES) {
            *neutral = (neutral_input_t){0};
        }
        neutral->x_g = 0.0f;
        neutral->y_g = 0.0f;
        return MAZE_SENSOR_WAIT;
    }

    if (neutral->count < NEUTRAL_SAMPLES) {
        if (neutral->count == 0U || neutral->last_sample_ms != sample.time_ms) {
            neutral->last_sample_ms = sample.time_ms;
            neutral->sum_x += sample.axes.x;
            neutral->sum_y += sample.axes.y;
            if (++neutral->count == NEUTRAL_SAMPLES) {
                neutral->zero_x = (int16_t)(neutral->sum_x / NEUTRAL_SAMPLES);
                neutral->zero_y = (int16_t)(neutral->sum_y / NEUTRAL_SAMPLES);
                return MAZE_CONTROL_READY;
            }
        }
        return MAZE_CALIBRATING;
    }

    const float x_g = (sample.axes.x - neutral->zero_x) * (TILT_X_SIGN / (float)COUNTS_PER_G);
    const float y_g = (sample.axes.y - neutral->zero_y) * (TILT_Y_SIGN / (float)COUNTS_PER_G);
    neutral->x_g += (x_g - neutral->x_g) * 0.25f;
    neutral->y_g += (y_g - neutral->y_g) * 0.25f;
    return MAZE_CONTROL_READY;
}

static void enemy_task(void *argument)
{
    const enemy_job_t *job = argument;
    const unsigned index = (unsigned)(job - enemy_jobs);
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        enemy_result_t result = {.index = index, .enemy = job->enemy};
        maze_step_enemy(job->level, &result.enemy, job->vulnerable);
        xQueueSend(enemy_results, &result, portMAX_DELAY);
    }
}

static void play_step(maze_game_t *game, const neutral_input_t *neutral)
{
    const maze_positions_t before = maze_positions(game);
    maze_step_player(game, neutral->x_g, neutral->y_g);

    /* Each enemy computes its move from a copy. Only Player commits moves and resolves contact. */
    for (unsigned i = 0; i < game->level->enemy_count; ++i) {
        if (game->enemies[i].alive) {
            enemy_jobs[i] = (enemy_job_t){.level = game->level, .enemy = game->enemies[i],
                                          .vulnerable = game->power_ms != 0U};
            xTaskNotifyGive(enemy_tasks[i]);
        }
    }
    for (unsigned i = 0; i < game->enemies_alive; ++i) {
        enemy_result_t result;
        xQueueReceive(enemy_results, &result, portMAX_DELAY);
        game->enemies[result.index] = result.enemy;
    }
    maze_resolve_step(game, &before);
}

static void publish_view(const maze_view_t *view)
{
    /* The renderer takes a copy while locked and transfers pixels after unlocking. */
    xSemaphoreTake(view_mutex, portMAX_DELAY);
    const bool changed = shared_view.level != view->level ||
                         shared_view.player.x != view->player.x || shared_view.player.y != view->player.y ||
                         shared_view.score != view->score || shared_view.enemy_mask != view->enemy_mask ||
                         shared_view.input_state != view->input_state || shared_view.outcome != view->outcome ||
                         shared_view.power_seconds != view->power_seconds ||
                         memcmp(shared_view.enemies, view->enemies, sizeof view->enemies) != 0 ||
                         memcmp(shared_view.pickups, view->pickups, sizeof view->pickups) != 0;
    if (changed) {
        shared_view = *view;
    }
    xSemaphoreGive(view_mutex);
    if (changed) {
        xSemaphoreGive(view_changed);
    }
}

static void player_task(void *argument)
{
    (void)argument;
    maze_game_t game;
    neutral_input_t neutral = {0};
    TickType_t last_wake = xTaskGetTickCount();
    maze_reset(&game, &maze_level_one);

    for (;;) {
        player_command_t command;
        while (xQueueReceive(commands, &command, 0) == pdPASS) {
            if (command == RECENTER && game.outcome == MAZE_PLAYING) {
                neutral = (neutral_input_t){0};
                maze_stop(&game);
            } else if (command == RETRY && game.outcome != MAZE_PLAYING) {
                maze_reset(&game, game.level);
            }
        }

        maze_input_state_t input_state = MAZE_CONTROL_READY;
        if (game.outcome == MAZE_PLAYING) {
            input_state = update_input(&neutral);
            if (input_state == MAZE_CONTROL_READY) {
                play_step(&game, &neutral);
            } else {
                maze_stop(&game);
            }
        }
        maze_view_t view;
        maze_make_view(&game, input_state, &view);
        publish_view(&view);
        xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(MAZE_STEP_MS));
    }
}

static void display_task(void *argument)
{
    (void)argument;
    maze_view_t previous;
    bool first_frame = true;
    st7789_init();

    for (;;) {
        xSemaphoreTake(view_changed, portMAX_DELAY);
        xSemaphoreTake(view_mutex, portMAX_DELAY);
        const maze_view_t view = shared_view;
        xSemaphoreGive(view_mutex);

        maze_render(&view, first_frame ? NULL : &previous);
        previous = view;
        first_frame = false;
    }
}

bool maze_start_tasks(UBaseType_t player_priority, UBaseType_t display_priority)
{
    static const char *const enemy_names[MAZE_MAX_ENEMIES] = {"Enemy1", "Enemy2", "Enemy3", "Enemy4"};
    tilt_samples = xQueueCreate(1, sizeof(tilt_sample_t));
    commands = xQueueCreate(COMMAND_QUEUE_LENGTH, sizeof(player_command_t));
    enemy_results = xQueueCreate(maze_level_one.enemy_count, sizeof(enemy_result_t));
    view_mutex = xSemaphoreCreateMutex();
    view_changed = xSemaphoreCreateBinary();
    if (tilt_samples == NULL || commands == NULL || enemy_results == NULL ||
        view_mutex == NULL || view_changed == NULL) {
        return false;
    }
    /* Enemy moves are part of the same simulation step and share Player's priority. */
    for (unsigned i = 0; i < maze_level_one.enemy_count; ++i) {
        if (xTaskCreate(enemy_task, enemy_names[i], ENEMY_STACK_WORDS, &enemy_jobs[i],
                        player_priority, &enemy_tasks[i]) != pdPASS) {
            return false;
        }
    }
    return xTaskCreate(player_task, "Player", PLAYER_STACK_WORDS, NULL, player_priority, NULL) == pdPASS &&
           xTaskCreate(display_task, "Display", DISPLAY_STACK_WORDS, NULL, display_priority, NULL) == pdPASS;
}
