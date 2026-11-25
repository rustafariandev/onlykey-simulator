#ifndef SIM_AVR_FUNCTIONS_H
#define SIM_AVR_FUNCTIONS_H
#include "avr/eeprom.h"
#ifdef __cplusplus
extern "C" {
#endif
char *ultoa(unsigned long val, char *buf, int radix);
char *ltoa(long val, char *buf, int radix);
char *itoa(int val, char *buf, int radix);
char *utoa(unsigned int val, char *buf, int radix);
#ifdef __cplusplus
}
#endif
#endif
