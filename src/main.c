#include <stdio.h>

#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

#include "board.h"
#include "buttons.h"
#include "maze_runtime.h"
#include "mpu6050.h"
#include "st7789.h"
#include "tusb.h"

enum {
    LED_PERIOD_MS = 500,
    BUTTON_POLL_MS = 5,
    ACCEL_SAMPLE_MS = 20,
    ACCEL_LOG_MS = 200,
    ACCEL_RETRY_MS = 200,
    ACCEL_COUNTS_PER_G = 16384,
    MPU6050_EXPECTED_ID = 0x68,
    USB_EVENT_WAIT_MS = 10,
    CONSOLE_QUEUE_LENGTH = 24,
    PERIPHERAL_STACK_WORDS = 256,
    USB_STACK_WORDS = 512,

    /* Keep input and USB responsive while the display transmits a frame. */
    DISPLAY_PRIORITY = tskIDLE_PRIORITY + 1U,
    PLAYER_PRIORITY = tskIDLE_PRIORITY + 2U,
    SENSOR_PRIORITY = tskIDLE_PRIORITY + 3U,
    BUTTON_PRIORITY = tskIDLE_PRIORITY + 3U,
    USB_PRIORITY = tskIDLE_PRIORITY + 4U,
};

typedef enum {
    CONSOLE_ACCELERATION,
    CONSOLE_BUTTON_EDGE,
    CONSOLE_SENSOR_NO_RESPONSE,
    CONSOLE_SENSOR_UNEXPECTED_ID,
    CONSOLE_SENSOR_CONFIG_FAILED,
    CONSOLE_SENSOR_READ_FAILED,
} console_event_type_t;

typedef struct {
    console_event_type_t type;
    uint32_t time_ms;
    union {
        acceleration_raw_t acceleration;
        struct {
            uint8_t number;
            bool pressed;
        } button;
        uint8_t sensor_id;
    } data;
} console_event_t;

static QueueHandle_t console_events;

static void publish_event(const console_event_t *event)
{
    /* Diagnostic output may drop under backpressure; sampling stays periodic. */
    if (console_events != NULL) {
        xQueueSend(console_events, event, 0);
    }
}

static void status_led_task(void *argument)
{
    (void)argument;
    TickType_t last_wake = xTaskGetTickCount();
    bool led_on = false;

    for (;;) {
        led_on = !led_on;
        board_set_status_led(led_on);
        xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(LED_PERIOD_MS));
    }
}

static bool start_accelerometer(void)
{
    uint8_t id;
    console_event_t event = {.type = CONSOLE_SENSOR_NO_RESPONSE};
    if (mpu6050_read_id(&id)) {
        if (id != MPU6050_EXPECTED_ID) {
            event.type = CONSOLE_SENSOR_UNEXPECTED_ID;
            event.data.sensor_id = id;
        } else {
            if (mpu6050_start()) {
                return true;
            }
            event.type = CONSOLE_SENSOR_CONFIG_FAILED;
        }
    }

    publish_event(&event);
    return false;
}

static void accelerometer_task(void *argument)
{
    (void)argument;
    bool ready = false;
    uint32_t last_log_ms = 0;
    vTaskDelay(pdMS_TO_TICKS(ACCEL_RETRY_MS));
    TickType_t last_wake = xTaskGetTickCount();

    for (;;) {
        if (!ready) {
            ready = start_accelerometer();
            vTaskDelay(pdMS_TO_TICKS(ACCEL_RETRY_MS));
            last_wake = xTaskGetTickCount();
            continue;
        }

        console_event_t event = {.type = CONSOLE_ACCELERATION, .time_ms = board_millis()};
        if (!mpu6050_read_acceleration(&event.data.acceleration)) {
            ready = false;
            event.type = CONSOLE_SENSOR_READ_FAILED;
            publish_event(&event);
        } else {
            maze_submit_acceleration(&event.data.acceleration, event.time_ms);
            if (event.time_ms - last_log_ms >= ACCEL_LOG_MS) {
                last_log_ms = event.time_ms;
                publish_event(&event);
            }
        }
        xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(ACCEL_SAMPLE_MS));
    }
}

static void buttons_task(void *argument)
{
    (void)argument;
    TickType_t last_wake = xTaskGetTickCount();

    for (;;) {
        const uint32_t now_ms = board_millis();
        const button_events_t edges = buttons_poll(now_ms);
        for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
            const unsigned bit = 1U << i;
            if (((edges.pressed | edges.released) & bit) != 0U) {
                const bool pressed = (edges.pressed & bit) != 0U;
                if (pressed) {
                    maze_press_button(i + 1U);
                }
                const console_event_t event = {
                    .type = CONSOLE_BUTTON_EDGE,
                    .time_ms = now_ms,
                    .data.button = {.number = (uint8_t)(i + 1U), .pressed = pressed},
                };
                publish_event(&event);
            }
        }
        xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(BUTTON_POLL_MS));
    }
}

static long milligravity(int16_t raw)
{
    return (long)raw * 1000L / ACCEL_COUNTS_PER_G;
}

static int format_console_event(const console_event_t *event, char *line, size_t capacity)
{
    switch (event->type) {
    case CONSOLE_ACCELERATION:
        return snprintf(line, capacity, "%lu,%ld,%ld,%ld\r\n", (unsigned long)event->time_ms,
                        milligravity(event->data.acceleration.x), milligravity(event->data.acceleration.y),
                        milligravity(event->data.acceleration.z));
    case CONSOLE_BUTTON_EDGE:
        return snprintf(line, capacity, "# %lu ms, botao %u %s\r\n", (unsigned long)event->time_ms,
                        (unsigned)event->data.button.number, event->data.button.pressed ? "pressionado" : "solto");
    case CONSOLE_SENSOR_NO_RESPONSE:
        return snprintf(line, capacity, "# MPU6050: sem resposta I2C em 0x68\r\n");
    case CONSOLE_SENSOR_UNEXPECTED_ID:
        return snprintf(line, capacity, "# MPU6050: WHO_AM_I inesperado: 0x%02X\r\n",
                        (unsigned)event->data.sensor_id);
    case CONSOLE_SENSOR_CONFIG_FAILED:
        return snprintf(line, capacity, "# MPU6050: falha ao configurar\r\n");
    case CONSOLE_SENSOR_READ_FAILED:
        return snprintf(line, capacity, "# MPU6050: falha na leitura\r\n");
    }
    return 0;
}

static void usb_console_task(void *argument)
{
    (void)argument;
    const tusb_rhport_init_t device = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL};
    NVIC_SetPriority(OTG_FS_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY);
    if (!tusb_init(0, &device)) {
        board_halt();
    }

    static const char header[] = "# FreeRTOS ativo\r\nms,x_mg,y_mg,z_mg\r\n";
    bool header_sent = false;
    for (;;) {
        tud_task_ext(USB_EVENT_WAIT_MS, false);
        if (!tud_cdc_connected()) {
            header_sent = false;
            xQueueReset(console_events);
            continue;
        }
        if (!header_sent) {
            if (tud_cdc_write_available() < sizeof header - 1U) {
                continue;
            }
            tud_cdc_write(header, sizeof header - 1U);
            header_sent = true;
        }

        char line[64];
        console_event_t event;
        while (tud_cdc_write_available() >= sizeof line && xQueueReceive(console_events, &event, 0) == pdPASS) {
            const int length = format_console_event(&event, line, sizeof line);
            if (length > 0 && (size_t)length < sizeof line) {
                tud_cdc_write(line, (uint32_t)length);
            }
        }
        tud_cdc_write_flush();
    }
}

void OTG_FS_IRQHandler(void)
{
    tusb_int_handler(0, true);
}

void vApplicationMallocFailedHook(void)
{
    board_halt();
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name)
{
    (void)task;
    (void)task_name;
    board_halt();
}

int main(void)
{
    const bool usb_ready = board_init();
    /* These drivers update different fields of the same GPIO registers. */
    st7789_setup_bus(board_pclk2_hz());
    mpu6050_setup_bus(board_pclk1_hz());
    buttons_init();

    if (!maze_start_tasks(PLAYER_PRIORITY, DISPLAY_PRIORITY) ||
        xTaskCreate(status_led_task, "StatusLED", configMINIMAL_STACK_SIZE, NULL,
                    DISPLAY_PRIORITY, NULL) != pdPASS ||
        xTaskCreate(accelerometer_task, "MPU6050", PERIPHERAL_STACK_WORDS, NULL,
                    SENSOR_PRIORITY, NULL) != pdPASS ||
        xTaskCreate(buttons_task, "Buttons", configMINIMAL_STACK_SIZE, NULL,
                    BUTTON_PRIORITY, NULL) != pdPASS) {
        board_halt();
    }
    if (usb_ready) {
        console_events = xQueueCreate(CONSOLE_QUEUE_LENGTH, sizeof(console_event_t));
        if (console_events == NULL ||
            xTaskCreate(usb_console_task, "USB", USB_STACK_WORDS, NULL,
                        USB_PRIORITY, NULL) != pdPASS) {
            board_halt();
        }
    }

    vTaskStartScheduler();
    board_halt();
}
