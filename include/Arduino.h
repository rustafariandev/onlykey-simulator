/* OnlyKey simulator: host replacement for the Teensy 3.x Arduino core.
 *
 * Only the parts of the core that the OnlyKey firmware and its libraries
 * use are provided. Hardware is emulated by onlykey-simulator/src/hal.cpp.
 */
#ifndef SIM_ARDUINO_H
#define SIM_ARDUINO_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <inttypes.h>
#include <math.h>

#include "kinetis.h"
#include "core_pins.h"
#include "avr/pgmspace.h"
#include "avr_functions.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef bool boolean;
typedef uint8_t byte;
typedef uint16_t word;
typedef unsigned int uint;

#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define INPUT_PULLDOWN 3

#define DEC 10
#define HEX 16
#define OCT 8
#define BIN 2

#define PI 3.1415926535897932384626433832795

#define lowByte(w) ((uint8_t)((w) & 0xff))
#define highByte(w) ((uint8_t)((w) >> 8))
#define bitRead(value, bit) (((value) >> (bit)) & 0x01)
#define bitSet(value, bit) ((value) |= (1UL << (bit)))
#define bitClear(value, bit) ((value) &= ~(1UL << (bit)))
#define bit(b) (1UL << (b))

long random_range(long lo, long hi);
void randomSeed(unsigned long seed);

#ifdef __cplusplus
} /* extern "C" */

#include <algorithm>
using std::min;
using std::max;
template <class T, class L, class H>
static inline T constrain(T x, L lo, H hi) { return x < lo ? lo : (x > hi ? hi : x); }
static inline long random(long hi) { return random_range(0, hi); }
static inline long random(long lo, long hi) { return random_range(lo, hi); }
static inline long map(long x, long in_min, long in_max, long out_min, long out_max) {
    return (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min;
}

#include "Print.h"
#include "elapsedMillis.h"
#include "usb_keyboard.h"
#include "usb_rawhid.h"
#include "HardwareSerial.h"
#else
#ifndef min
#define min(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef max
#define max(a, b) ((a) > (b) ? (a) : (b))
#endif
#endif

#endif
