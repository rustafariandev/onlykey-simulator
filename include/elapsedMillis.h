#ifndef SIM_ELAPSEDMILLIS_H
#define SIM_ELAPSEDMILLIS_H
#include "core_pins.h"
class elapsedMillis {
    unsigned long ms;
public:
    elapsedMillis(void) { ms = millis(); }
    elapsedMillis(unsigned long val) { ms = millis() - val; }
    elapsedMillis(const elapsedMillis &orig) { ms = orig.ms; }
    operator unsigned long() const { return millis() - ms; }
    elapsedMillis &operator=(const elapsedMillis &rhs) { ms = rhs.ms; return *this; }
    elapsedMillis &operator=(unsigned long val) { ms = millis() - val; return *this; }
    elapsedMillis &operator-=(unsigned long val) { ms += val; return *this; }
    elapsedMillis &operator+=(unsigned long val) { ms -= val; return *this; }
};
class elapsedMicros {
    unsigned long us;
public:
    elapsedMicros(void) { us = micros(); }
    elapsedMicros(unsigned long val) { us = micros() - val; }
    operator unsigned long() const { return micros() - us; }
    elapsedMicros &operator=(unsigned long val) { us = micros() - val; return *this; }
};
#endif
