#include "FreeRTOS.h"
#include "task.h"

#include "board.h"
#include "tusb.h"

enum {
    LED_PERIOD_MS = 500,
    USB_STATUS_PERIOD_MS = 1000,
    USB_EVENT_WAIT_MS = 10,
    USB_STACK_WORDS = 512,
};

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

static void usb_console_task(void *argument)
{
    (void)argument;
    const tusb_rhport_init_t device = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL};
    NVIC_SetPriority(OTG_FS_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY);
    if (!tusb_init(0, &device)) {
        board_halt();
    }

    static const char status[] = "FreeRTOS ativo\r\n";
    TickType_t last_message = xTaskGetTickCount();
    for (;;) {
        tud_task_ext(USB_EVENT_WAIT_MS, false);
        const TickType_t now = xTaskGetTickCount();
        if (tud_cdc_connected() && now - last_message >= pdMS_TO_TICKS(USB_STATUS_PERIOD_MS) &&
            tud_cdc_write_available() >= sizeof status - 1U) {
            tud_cdc_write(status, sizeof status - 1U);
            tud_cdc_write_flush();
            last_message = now;
        }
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
    if (xTaskCreate(status_led_task, "StatusLED", configMINIMAL_STACK_SIZE, NULL,
                    tskIDLE_PRIORITY + 1U, NULL) != pdPASS) {
        board_halt();
    }
    if (usb_ready &&
        xTaskCreate(usb_console_task, "USB", USB_STACK_WORDS, NULL,
                    tskIDLE_PRIORITY + 2U, NULL) != pdPASS) {
        board_halt();
    }

    vTaskStartScheduler();
    board_halt();
}
