/* OnlyKey simulator: "Serial" debug output goes to stderr when enabled. */
#ifndef SIM_HARDWARESERIAL_H
#define SIM_HARDWARESERIAL_H
#include "Print.h"

extern "C" int sim_debug_serial;

class SimSerial : public Print {
public:
    void begin(long) {}
    void end() {}
    int available() { return 0; }
    int read() { return -1; }
    int peek() { return -1; }
    void flush() {}
    operator bool() { return true; }
    using Print::write;
    size_t write(uint8_t b) override {
        if (sim_debug_serial) fputc(b, stderr);
        return 1;
    }
};
extern SimSerial Serial;
#endif
