#ifndef MAZE_RUNTIME_H
#define MAZE_RUNTIME_H

#include "FreeRTOS.h"
#include "mpu6050.h"

bool maze_start_tasks(UBaseType_t player_priority, UBaseType_t display_priority);
void maze_submit_acceleration(const acceleration_raw_t *axes, uint32_t time_ms);
void maze_press_button(unsigned number);

#endif
