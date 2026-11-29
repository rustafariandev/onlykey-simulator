/* OnlyKey simulator: pin, timing and analog functions (see onlykey-simulator/src/hal.cpp). */
#ifndef SIM_CORE_PINS_H
#define SIM_CORE_PINS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define A0 14
#define A1 15
#define A2 16
#define A3 17
#define A4 18
#define A5 19
#define A6 20
#define A7 21
#define A8 22
#define A9 23
#define A10 34
#define A11 35
#define A12 36
#define A13 37
#define A14 40

uint32_t millis(void);
uint32_t micros(void);
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);
void yield(void);

void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t val);
uint8_t digitalRead(uint8_t pin);
void digitalWriteFast(uint8_t pin, uint8_t val);
int analogRead(uint8_t pin);
void analogWrite(uint8_t pin, int val);
void analogReadResolution(unsigned int bits);
void analogReadAveraging(unsigned int num);
void analogWriteResolution(unsigned int bits);
int touchRead(uint8_t pin);

void __disable_irq(void);
void __enable_irq(void);
#define noInterrupts() __disable_irq()
#define interrupts() __enable_irq()
#define cli() __disable_irq()
#define sei() __enable_irq()

/* Hardware reset. Re-executes the simulator so all static state starts over. */
void sim_cpu_restart(void) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif

#endif
