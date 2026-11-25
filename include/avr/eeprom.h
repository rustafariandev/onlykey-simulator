/* OnlyKey simulator: EEPROM backed by a file in the state directory. */
#ifndef SIM_AVR_EEPROM_H
#define SIM_AVR_EEPROM_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define E2END 0x7FF
#define EEPROM_SIZE 2048
uint8_t eeprom_read_byte(const uint8_t *addr);
uint16_t eeprom_read_word(const uint16_t *addr);
uint32_t eeprom_read_dword(const uint32_t *addr);
void eeprom_read_block(void *buf, const void *addr, uint32_t len);
void eeprom_write_byte(uint8_t *addr, uint8_t value);
void eeprom_write_word(uint16_t *addr, uint16_t value);
void eeprom_write_dword(uint32_t *addr, uint32_t value);
void eeprom_write_block(const void *buf, void *addr, uint32_t len);
#define eeprom_update_byte eeprom_write_byte
#define eeprom_update_word eeprom_write_word
#define eeprom_update_dword eeprom_write_dword
#define eeprom_update_block eeprom_write_block
static inline int eeprom_is_ready(void) { return 1; }
#define eeprom_busy_wait() do {} while (0)
#ifdef __cplusplus
}
#endif
#endif
