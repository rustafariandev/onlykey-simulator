/* OnlyKey simulator: internal interfaces. */
#ifndef SIM_SIM_H
#define SIM_SIM_H
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sim_config {
    const char *state_dir;
    const char *backend; /* "gadget", "uhid" or "socket" */
    const char *ffs_dir; /* FunctionFS mount point (gadget) */
    const char *udc_file; /* configfs gadget UDC attribute (gadget) */
    const char *udc_name; /* UDC to bind, e.g. dummy_udc.0 (gadget) */
    const char *socket_path; /* socket backend */
    int duo; /* emulate OnlyKey DUO instead of OnlyKey */
    int quiet; /* no LED/keyboard echo on the console */
};
extern struct sim_config sim_config;

void sim_die(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
void sim_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* hal.cpp */
void sim_hal_init(const char *state_dir);
void sim_hal_sync(void);
void sim_isr_enter(void);
void sim_isr_exit(void);

/* console.cpp */
void sim_console_start(void);
void sim_led_changed(uint8_t r, uint8_t g, uint8_t b);
void sim_keyboard_report(const uint8_t *report);

/* usb_sim.cpp: what the backends call. Interface numbers are the real ones:
 * 0 keyboard, 1 FIDO (usage page 0xF1D0), 2 OnlyKey (usage page 0xFFAB). */
#define SIM_IF_KEYBOARD 0
#define SIM_IF_FIDO 1
#define SIM_IF_ONLYKEY 2
#define SIM_NUM_IF 3

const uint8_t *sim_report_descriptor(int iface, size_t *len);
const uint8_t *sim_descriptor(uint16_t wValue, uint16_t wIndex, size_t *len);
void sim_usb_set_configured(int configured);
/* An OUT report (64 bytes) arrived on interface 1 or 2. Returns 0 when the
 * receive queue is full; the caller retries later (the device NAKs). */
int sim_usb_rx(int iface, const uint8_t *data, size_t len);
/* HID class requests on any interface (the device's EP0 interrupt handler). */
int sim_hid_get_report(int iface, uint8_t type, uint8_t id, uint8_t *out, size_t maxlen);
void sim_hid_set_report(int iface, uint8_t type, uint8_t id, const uint8_t *data, size_t len);

/* A USB transport. send() may block only briefly; packets the host has not
 * collected yet count in pending(). */
struct sim_backend {
    const char *name;
    void (*start)(void);
    void (*send)(int iface, const uint8_t *data, size_t len);
    int (*pending)(int iface);
    void (*stop)(void);
};
extern const struct sim_backend sim_backend_uhid;   /* Linux only */
extern const struct sim_backend sim_backend_gadget; /* Linux only */

/* Sleep for us microseconds. On macOS, where short sleeps overshoot by
 * milliseconds (timer coalescing), this sleeps to just short of the deadline
 * and spins the rest, so the firmware keeps its timing. */
void sim_sleep_us(uint64_t us);
/* On macOS, ask for precise timers for the calling thread (and the threads
 * it creates); nothing elsewhere. */
void sim_precise_timers(void);

/* Path of the running simulator binary, to re-execute it. */
const char *sim_self_exe(void);
/* Fill buf with len random bytes; 0 if the system has none to give. */
int sim_random(void *buf, size_t len);
extern const struct sim_backend sim_backend_socket; /* tests */
void sim_usb_start(const struct sim_backend *b);
void sim_usb_stop(void);

#ifdef __cplusplus
}
#endif
#endif
