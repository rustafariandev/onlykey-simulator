/* OnlyKey simulator: Arduino EEPROM class over the emulated EEPROM. */
#ifndef SIM_EEPROM_H
#define SIM_EEPROM_H
#include "avr/eeprom.h"
#ifdef __cplusplus
#include <string.h>
struct EEPROMClass {
    uint8_t read(int idx) { return eeprom_read_byte((const uint8_t *)(uintptr_t)idx); }
    void write(int idx, uint8_t val) { eeprom_write_byte((uint8_t *)(uintptr_t)idx, val); }
    void update(int idx, uint8_t val) { write(idx, val); }
    uint16_t length() { return EEPROM_SIZE; }
    template <typename T> T &get(int idx, T &t) {
        eeprom_read_block(&t, (const void *)(uintptr_t)idx, sizeof(T));
        return t;
    }
    template <typename T> const T &put(int idx, const T &t) {
        eeprom_write_block(&t, (void *)(uintptr_t)idx, sizeof(T));
        return t;
    }
};
static EEPROMClass EEPROM __attribute__((unused));
#endif
#endif
