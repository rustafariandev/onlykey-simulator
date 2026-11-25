/* OnlyKey simulator: NeoPixel LED. The colour is reported to the HAL so the
 * console can show the LED state. */
#ifndef ADAFRUIT_NEOPIXEL_H
#define ADAFRUIT_NEOPIXEL_H
#include <stdint.h>

#define NEO_GRB ((1 << 6) | (1 << 4) | (0 << 2) | (2))
#define NEO_RGB ((0 << 6) | (0 << 4) | (1 << 2) | (2))
#define NEO_KHZ800 0x0000
#define NEO_KHZ400 0x0100

extern "C" void sim_led_show(uint8_t r, uint8_t g, uint8_t b);

class Adafruit_NeoPixel {
public:
    Adafruit_NeoPixel(uint16_t n = 2, uint8_t pin = 0, uint16_t type = NEO_GRB) : num(n > 8 ? 8 : n) {
        (void)pin;
        (void)type;
        for (int i = 0; i < 8; i++) px[i] = 0;
    }
    void begin(void) {}
    void show(void) {
        uint32_t c = px[0];
        uint16_t b = brightness ? brightness : 256;
        sim_led_show((uint8_t)(((c >> 16) & 0xff) * b >> 8), (uint8_t)(((c >> 8) & 0xff) * b >> 8),
                     (uint8_t)((c & 0xff) * b >> 8));
    }
    void setPin(uint8_t) {}
    void setPixelColor(uint16_t n, uint8_t r, uint8_t g, uint8_t b) {
        if (n < num) px[n] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    }
    void setPixelColor(uint16_t n, uint32_t c) {
        if (n < num) px[n] = c;
    }
    void setBrightness(uint8_t b) { brightness = (uint16_t)(b + 1); }
    void clear(void) {
        for (int i = 0; i < 8; i++) px[i] = 0;
    }
    uint8_t getBrightness(void) const { return (uint8_t)(brightness - 1); }
    uint16_t numPixels(void) const { return num; }
    uint32_t getPixelColor(uint16_t n) const { return n < num ? px[n] : 0; }
    static uint32_t Color(uint8_t r, uint8_t g, uint8_t b) { return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b; }

private:
    uint16_t num;
    uint16_t brightness = 0;
    uint32_t px[8];
};
#endif
