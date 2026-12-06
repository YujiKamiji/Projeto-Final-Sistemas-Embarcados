#include <stddef.h>

#include "board_time.h"
#include "mpu6050.h"
#include "stm32f4xx.h"

enum {
    MPU6050_ADDRESS = 0x68,
    MPU6050_ACCEL_CONFIG = 0x1C,
    MPU6050_ACCEL_XOUT_H = 0x3B,
    MPU6050_PWR_MGMT_1 = 0x6B,
    MPU6050_WHO_AM_I = 0x75,
    I2C1_GPIO_AF = 4,
    I2C_BUS_HZ = 100000,
    I2C_TIMEOUT_MS = 5,
};

static uint32_t i2c_pclk1_hz;

static void i2c_configure(void)
{
    RCC->APB1RSTR |= RCC_APB1RSTR_I2C1RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_I2C1RST;

    const uint32_t clock_mhz = i2c_pclk1_hz / 1000000U;
    I2C1->CR2 = clock_mhz;
    I2C1->OAR1 = 1U << 14; /* Required by RM0383, including in controller mode. */
    I2C1->CCR = i2c_pclk1_hz / (2U * I2C_BUS_HZ);
    I2C1->TRISE = clock_mhz + 1U;
    I2C1->CR1 = I2C_CR1_PE;
}

void mpu6050_setup_bus(uint32_t pclk1_hz)
{
    i2c_pclk1_hz = pclk1_hz;
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;
    (void)RCC->AHB1ENR;
    (void)RCC->APB1ENR;

    /* PB6 = I2C1 SCL, PB7 = I2C1 SDA. The GY-521 provides pull-ups. */
    GPIOB->OTYPER |= GPIO_OTYPER_OT6 | GPIO_OTYPER_OT7;
    GPIOB->AFR[0] = (GPIOB->AFR[0] & ~(GPIO_AFRL_AFSEL6_Msk | GPIO_AFRL_AFSEL7_Msk)) |
                    (I2C1_GPIO_AF << GPIO_AFRL_AFSEL6_Pos) |
                    (I2C1_GPIO_AF << GPIO_AFRL_AFSEL7_Pos);
    GPIOB->MODER = (GPIOB->MODER & ~(GPIO_MODER_MODE6_Msk | GPIO_MODER_MODE7_Msk)) |
                   GPIO_MODER_MODE6_1 | GPIO_MODER_MODE7_1;
    i2c_configure();
}

static bool i2c_wait(uint32_t flag)
{
    const uint32_t errors = I2C_SR1_AF | I2C_SR1_BERR | I2C_SR1_ARLO | I2C_SR1_OVR;
    const uint32_t start = board_millis();
    uint32_t status;
    do {
        status = I2C1->SR1;
        if ((status & errors) != 0U) {
            return false;
        }
        if ((status & flag) != 0U) {
            return true;
        }
    } while (board_millis() - start < I2C_TIMEOUT_MS);
    return false;
}

static bool i2c_abort(void)
{
    if ((I2C1->SR2 & I2C_SR2_MSL) != 0U) {
        I2C1->CR1 |= I2C_CR1_STOP;
        const uint32_t start = board_millis();
        while ((I2C1->SR2 & I2C_SR2_BUSY) != 0U && board_millis() - start < I2C_TIMEOUT_MS) {
        }
    }
    i2c_configure();
    return false;
}

static bool i2c_address(uint8_t address_byte)
{
    I2C1->CR1 |= I2C_CR1_START;
    if (!i2c_wait(I2C_SR1_SB)) {
        return false;
    }
    I2C1->DR = address_byte;
    return i2c_wait(I2C_SR1_ADDR);
}

static bool i2c_select_register(uint8_t reg)
{
    const uint32_t start = board_millis();
    while ((I2C1->SR2 & I2C_SR2_BUSY) != 0U) {
        if (board_millis() - start >= I2C_TIMEOUT_MS) {
            return false;
        }
    }
    if (!i2c_address(MPU6050_ADDRESS << 1)) {
        return false;
    }
    (void)I2C1->SR2; /* Clear ADDR after the SR1 read in i2c_address(). */
    I2C1->DR = reg;
    return i2c_wait(I2C_SR1_BTF);
}

static bool write_register(uint8_t reg, uint8_t value)
{
    if (!i2c_select_register(reg)) {
        return i2c_abort();
    }
    I2C1->DR = value;
    if (!i2c_wait(I2C_SR1_BTF)) {
        return i2c_abort();
    }
    I2C1->CR1 |= I2C_CR1_STOP;
    return true;
}

/* The test reads either one identification byte or a six-byte sample. */
static bool read_register(uint8_t reg, uint8_t *data, size_t count)
{
    if (!i2c_select_register(reg)) {
        return i2c_abort();
    }
    I2C1->CR1 |= I2C_CR1_ACK;
    if (!i2c_address((MPU6050_ADDRESS << 1) | 1U)) {
        return i2c_abort();
    }

    if (count == 1U) {
        const uint32_t irq_mask = __get_PRIMASK();
        __disable_irq();
        I2C1->CR1 &= ~I2C_CR1_ACK;
        (void)I2C1->SR2;
        I2C1->CR1 |= I2C_CR1_STOP;
        __set_PRIMASK(irq_mask);
        if (!i2c_wait(I2C_SR1_RXNE)) {
            return i2c_abort();
        }
        *data = (uint8_t)I2C1->DR;
        return true;
    }

    (void)I2C1->SR2;
    while (count > 3U) {
        if (!i2c_wait(I2C_SR1_RXNE)) {
            return i2c_abort();
        }
        *data++ = (uint8_t)I2C1->DR;
        --count;
    }

    /* Let the peripheral stretch SCL while setting up the last NACK and STOP. */
    if (!i2c_wait(I2C_SR1_BTF)) {
        return i2c_abort();
    }
    I2C1->CR1 &= ~I2C_CR1_ACK;
    *data++ = (uint8_t)I2C1->DR;
    if (!i2c_wait(I2C_SR1_BTF)) {
        return i2c_abort();
    }
    I2C1->CR1 |= I2C_CR1_STOP;
    *data++ = (uint8_t)I2C1->DR;
    *data = (uint8_t)I2C1->DR;
    return true;
}

bool mpu6050_read_id(uint8_t *id)
{
    return read_register(MPU6050_WHO_AM_I, id, 1);
}

bool mpu6050_start(void)
{
    /* Wake with the X-gyro clock reference and select the +/-2 g range. */
    return write_register(MPU6050_PWR_MGMT_1, 0x01) &&
           write_register(MPU6050_ACCEL_CONFIG, 0x00);
}

bool mpu6050_read_acceleration(acceleration_raw_t *axes)
{
    uint8_t sample[6];
    if (!read_register(MPU6050_ACCEL_XOUT_H, sample, sizeof sample)) {
        return false;
    }
    axes->x = (int16_t)((sample[0] << 8) | sample[1]);
    axes->y = (int16_t)((sample[2] << 8) | sample[3]);
    axes->z = (int16_t)((sample[4] << 8) | sample[5]);
    return true;
}
