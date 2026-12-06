#include "stm32f4xx.h"
#include "tusb.h"

enum {
    USB_LANGUAGE_EN_US = 0x0409,
    USB_VENDOR_STRING = 1,
    USB_PRODUCT_STRING = 2,
    USB_SERIAL_STRING = 3,
    USB_CDC_INTERFACES = 2,
    USB_CONFIG_LENGTH = TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN,
};

static const tusb_desc_device_t device_desc = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0xCAFE, /* TinyUSB example VID/PID for bench testing. */
    .idProduct = 0x4001,
    .bcdDevice = 0x0100,
    .iManufacturer = USB_VENDOR_STRING,
    .iProduct = USB_PRODUCT_STRING,
    .iSerialNumber = USB_SERIAL_STRING,
    .bNumConfigurations = 1,
};

static const uint8_t config_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, USB_CDC_INTERFACES, 0, USB_CONFIG_LENGTH, 0x00, 150),
    TUD_CDC_DESCRIPTOR(0, 0, 0x81, 8, 0x02, 0x82, 64),
};

uint8_t const *tud_descriptor_device_cb(void)
{
    return (const uint8_t *)&device_desc;
}

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    return index == 0U ? config_desc : NULL;
}

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t language)
{
    (void)language;
    static uint16_t descriptor[32];
    size_t length = 0;

    switch (index) {
    case 0:
        descriptor[++length] = USB_LANGUAGE_EN_US;
        break;
    case USB_VENDOR_STRING:
    case USB_PRODUCT_STRING: {
        const char *text = index == USB_VENDOR_STRING ? "ELEW32" : "Blackpill FreeRTOS";
        while (*text != '\0') {
            descriptor[++length] = (uint8_t)*text++;
        }
        break;
    }
    case USB_SERIAL_STRING: {
        static const char hex[] = "0123456789ABCDEF";
        const volatile uint32_t *uid = (const volatile uint32_t *)UID_BASE;
        for (size_t word = 0; word < 3; ++word) {
            const uint32_t value = uid[word];
            for (int shift = 28; shift >= 0; shift -= 4) {
                descriptor[++length] = (uint8_t)hex[(value >> shift) & 0x0FU];
            }
        }
        break;
    }
    default:
        return NULL;
    }

    descriptor[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2U * (length + 1U)));
    return descriptor;
}
