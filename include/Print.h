/* OnlyKey simulator: minimal Arduino Print class. */
#ifndef SIM_PRINT_H
#define SIM_PRINT_H
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

class Print {
public:
    virtual ~Print() {}
    virtual size_t write(uint8_t b) = 0;
    virtual size_t write(const uint8_t *buf, size_t n) {
        size_t c = 0;
        while (n--) c += write(*buf++);
        return c;
    }
    size_t write(const char *s) { return write((const uint8_t *)s, strlen(s)); }
    size_t write(const char *s, size_t n) { return write((const uint8_t *)s, n); }

    size_t print(const char *s) { return write(s); }
    size_t print(char c) { return write((uint8_t)c); }
    size_t print(unsigned char n, int base = 10) { return printNumber(n, base, false); }
    size_t print(int n, int base = 10) { return printSigned(n, base); }
    size_t print(unsigned int n, int base = 10) { return printNumber(n, base, false); }
    size_t print(long n, int base = 10) { return printSigned(n, base); }
    size_t print(unsigned long n, int base = 10) { return printNumber(n, base, false); }
    size_t print(long long n, int base = 10) { return printSigned(n, base); }
    size_t print(unsigned long long n, int base = 10) { return printNumber(n, base, false); }
    size_t print(double d, int digits = 2) {
        char b[64];
        snprintf(b, sizeof b, "%.*f", digits, d);
        return write(b);
    }

    size_t println(void) { return write("\r\n"); }
    template <typename T> size_t println(T v) { size_t n = print(v); return n + println(); }
    template <typename T> size_t println(T v, int base) { size_t n = print(v, base); return n + println(); }

    int printf(const char *fmt, ...) __attribute__((format(printf, 2, 3))) {
        char b[512];
        va_list ap;
        va_start(ap, fmt);
        int n = vsnprintf(b, sizeof b, fmt, ap);
        va_end(ap);
        write(b);
        return n;
    }

private:
    size_t printSigned(long long n, int base) {
        if (base == 10 && n < 0) return write((uint8_t)'-') + printNumber((unsigned long long)(-n), 10, false);
        /* Arduino prints negative numbers in other bases as unsigned 32-bit. */
        return printNumber(base == 10 ? (unsigned long long)n : (unsigned long long)(uint32_t)n, base, false);
    }
    size_t printNumber(unsigned long long n, int base, bool) {
        char buf[72];
        char *p = &buf[sizeof buf - 1];
        *p = 0;
        if (base < 2) base = 10;
        do {
            int d = (int)(n % base);
            *--p = (char)(d < 10 ? '0' + d : 'A' + d - 10);
            n /= base;
        } while (n);
        return write(p);
    }
};
#endif
