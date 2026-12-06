#ifndef MPU6050_H
#define MPU6050_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int16_t x;
    int16_t y;
    int16_t z;
} acceleration_raw_t;

void mpu6050_setup_bus(uint32_t pclk1_hz);
bool mpu6050_read_id(uint8_t *id);
bool mpu6050_start(void);
bool mpu6050_read_acceleration(acceleration_raw_t *axes);

#endif
