#ifndef SIM_USB_NAMES_H
#define SIM_USB_NAMES_H
#include <stdint.h>
struct usb_string_descriptor_struct {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint16_t wString[];
};
#ifdef __cplusplus
extern "C" {
#endif
extern struct usb_string_descriptor_struct usb_string_manufacturer_name;
extern struct usb_string_descriptor_struct usb_string_product_name;
extern struct usb_string_descriptor_struct usb_string_serial_number;
#ifdef __cplusplus
}
#endif
#endif
