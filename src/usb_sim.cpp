/* OnlyKey simulator: replacement for OnlyKey-Firmware/usb_dev.c.
 *
 * The firmware's own usb_rawhid.c and usb_keyboard.c run unchanged on top of
 * this packet interface (usb_malloc/usb_rx/usb_tx). Packets go to and from a
 * transport backend (USB gadget or UHID). The HID GET/SET_REPORT handling is
 * the same as usb_isr()'s in usb_dev.c, including the YubiKey HMAC-SHA1
 * challenge-response exchange on the keyboard interface.
 */
#define USB_DESC_LIST_DEFINE
#include <Arduino.h>
#include <pthread.h>
#include <time.h>
#include <deque>

#include "usb_dev.h"
#include "usb_rawhid.h"
#include "sim.h"

usb_keyboard_class Keyboard;
usb_rawhid_class RawHID;

volatile uint8_t usb_configuration;
uint16_t usb_rx_byte_count_data[NUM_ENDPOINTS];

static const struct sim_backend *backend;

/* ---------------------------------------------------------------- endpoints */

static int tx_endpoint_iface(uint32_t ep) {
    switch (ep) {
    case KEYBOARD_ENDPOINT: return SIM_IF_KEYBOARD;
    case RAWHID_TX_ENDPOINT: return SIM_IF_FIDO;
    case RAWHID_TX_ENDPOINT2: return SIM_IF_ONLYKEY;
    default: return -1; /* serial emulation endpoint: not emulated */
    }
}

static int rx_endpoint_slot(uint32_t ep) {
    switch (ep) {
    case RAWHID_RX_ENDPOINT: return 0;
    case RAWHID_RX_ENDPOINT2: return 1;
    default: return -1;
    }
}

#define RX_QUEUE_MAX 64

static pthread_mutex_t rx_lock = PTHREAD_MUTEX_INITIALIZER;
static std::deque<usb_packet_t *> rx_queue[2];

usb_packet_t *usb_malloc(void) {
    usb_packet_t *p = (usb_packet_t *)calloc(1, sizeof(usb_packet_t));
    if (!p) sim_die("out of memory");
    return p;
}

void usb_free(usb_packet_t *p) { free(p); }

int sim_usb_rx(int iface, const uint8_t *data, size_t len) {
    int slot = iface == SIM_IF_FIDO ? 0 : iface == SIM_IF_ONLYKEY ? 1 : -1;
    if (slot < 0) return 1;
    pthread_mutex_lock(&rx_lock);
    if (rx_queue[slot].size() >= RX_QUEUE_MAX) {
        pthread_mutex_unlock(&rx_lock);
        return 0;
    }
    usb_packet_t *p = usb_malloc();
    if (len > sizeof p->buf) len = sizeof p->buf;
    memcpy(p->buf, data, len); /* short reports are zero padded */
    p->len = sizeof p->buf;
    rx_queue[slot].push_back(p);
    uint32_t ep = slot == 0 ? RAWHID_RX_ENDPOINT : RAWHID_RX_ENDPOINT2;
    usb_rx_byte_count_data[ep - 1] = rx_queue[slot].front()->len;
    pthread_mutex_unlock(&rx_lock);
    return 1;
}

usb_packet_t *usb_rx(uint32_t endpoint) {
    int slot = rx_endpoint_slot(endpoint);
    if (slot < 0) return NULL;
    usb_packet_t *p = NULL;
    pthread_mutex_lock(&rx_lock);
    if (!rx_queue[slot].empty()) {
        p = rx_queue[slot].front();
        rx_queue[slot].pop_front();
    }
    usb_rx_byte_count_data[endpoint - 1] = rx_queue[slot].empty() ? 0 : rx_queue[slot].front()->len;
    pthread_mutex_unlock(&rx_lock);
    if (!p && slot == 1) {
        /* usb_rawhid_recv() polls both endpoints, and the firmware calls it
         * in tight loops while it waits. Sleep a little so an idle device
         * doesn't spin a CPU core on Linux. On macOS sim_sleep_us() spins
         * short sleeps instead (see hal.cpp), so an idle device does keep a
         * core busy there: sleeping here overshot by milliseconds, which
         * made the firmware several times slower. */
        sim_sleep_us(200);
    }
    return p;
}

uint32_t usb_tx_byte_count(uint32_t endpoint) { return usb_tx_packet_count(endpoint) * 64; }

uint32_t usb_tx_packet_count(uint32_t endpoint) {
    int iface = tx_endpoint_iface(endpoint);
    if (iface < 0 || !backend) return 0;
    return (uint32_t)backend->pending(iface);
}

void usb_tx(uint32_t endpoint, usb_packet_t *packet) {
    int iface = tx_endpoint_iface(endpoint);
    if (iface == SIM_IF_KEYBOARD) sim_keyboard_report(packet->buf);
    if (iface >= 0 && backend && usb_configuration) backend->send(iface, packet->buf, packet->len);
    usb_free(packet);
}

void usb_tx_isr(uint32_t endpoint, usb_packet_t *packet) { usb_tx(endpoint, packet); }

/* The firmware calls this once, at the end of an unlock (after the LED
 * fades and a 200 ms window for requests sent while it was locked): what
 * arrives before it may be dropped, so tests wait for its log line. */
void wipe_usb_buffer() {
    size_t dropped = 0;
    pthread_mutex_lock(&rx_lock);
    for (auto &q : rx_queue) {
        dropped += q.size();
        for (usb_packet_t *p : q) usb_free(p);
        q.clear();
    }
    memset(usb_rx_byte_count_data, 0, sizeof usb_rx_byte_count_data);
    pthread_mutex_unlock(&rx_lock);
    sim_log("unlocked: USB input wiped (%zu reports dropped)", dropped);
}

void usb_init(void) { usb_init_serialnumber(); }
void usb_isr(void) {}

void sim_usb_set_configured(int configured) { usb_configuration = configured ? 1 : 0; }

void sim_usb_start(const struct sim_backend *b) {
    usb_init();
    backend = b;
    backend->start();
}

void sim_usb_stop(void) {
    if (backend && backend->stop) backend->stop();
    usb_configuration = 0;
}

/* ---------------------------------------------------------------- descriptors */

const uint8_t *sim_descriptor(uint16_t wValue, uint16_t wIndex, size_t *len) {
    for (const usb_descriptor_list_t *list = usb_descriptor_list; list->addr; list++) {
        if (list->wValue == wValue && list->wIndex == wIndex) {
            /* String descriptors carry their length in their first byte. */
            *len = (wValue >> 8) == 3 ? list->addr[0] : list->length;
            return list->addr;
        }
    }
    *len = 0;
    return NULL;
}

const uint8_t *sim_report_descriptor(int iface, size_t *len) { return sim_descriptor(0x2200, (uint16_t)iface, len); }

/* ---------------------------------------------------------------- HID class requests
 * Ported from usb_isr() in OnlyKey-Firmware/usb_dev.c (cases 0x0921 and
 * 0x01a1). The device answers these on every interface; the YubiKey tools
 * send them to the keyboard interface. */

extern "C" {
extern uint8_t keyboard_buffer[80];
extern uint8_t sess_counter;
extern uint8_t may_block;
}

#define HID_REPORT_TYPE_FEATURE 3

void sim_hid_set_report(int iface, uint8_t type, uint8_t id, const uint8_t *data, size_t len) {
    (void)iface;
    (void)id;
    /* On the device an Output report (keyboard LEDs) would land in setBuffer
     * too; only feature reports carry OnlyKey data, so ignore the rest. */
    if (type != HID_REPORT_TYPE_FEATURE) return;
    sim_isr_enter();
    if (len > 8) len = 8; /* ep0_rx_len = 8 */
    memcpy(setBuffer, data, len);
    sim_isr_exit();
}

int sim_hid_get_report(int iface, uint8_t type, uint8_t id, uint8_t *out, size_t maxlen) {
    (void)iface;
    (void)type;
    (void)id;
    int i;
    const uint8_t *data;
    sim_isr_enter();
    data = getBuffer;

    if (setBuffer[7] >= 0x80 && setBuffer[7] <= 0x89) {
        for (i = 0; i < 7; i++) {
            keyboard_buffer[i + ((setBuffer[7] - 0x80) * 7)] = setBuffer[i];
        }
    }
    // HMACSHA1 Message Types
    // Default Report = RD 00  00 02 02 03 03 03 05 00
    // Reset/Done/ACK - Operation complete
    if (setBuffer[7] == 0x8f || (setBuffer[7] < 0x89 && setBuffer[7] > 0x80)) {
        getBuffer[1] = 0x02;
        getBuffer[2] = 0x02;
        getBuffer[3] = 0x03;
        getBuffer[4] = sess_counter; //slot 1 and 2 configured
        getBuffer[5] = 0x03;
        getBuffer[6] = may_block;
        getBuffer[7] = 0x00;
        getBuffer[8] = 0x00;
        if (setBuffer[7] == 0x8f) {
            for (i = 0; i < 80; i++) {
                keyboard_buffer[i] = 0;
            }
        }
        setBuffer[7] = 0;
    }
    // Get Serial Number
    else if (setBuffer[1] == 0x10 && setBuffer[2] == 0x6b && setBuffer[3] == 0x5b) {
        getBuffer[1] = 0x10; //10C8DF = Serial number 1099999
        getBuffer[2] = 0xbf;
        getBuffer[3] = 0x91;
        getBuffer[4] = 0xed;
        getBuffer[5] = 0x45;
        getBuffer[6] = 0x00;
        getBuffer[7] = 0xc0;
        setBuffer[7] = 0;
    } else if (getBuffer[7] >= 0xa1) { // Waiting for button press
        if (getBuffer[8] == 0x43 || getBuffer[8] == 0xA9) {
            getBuffer[8]++;
            data = keyboard_buffer; // Send second C0
            //Reset getBuffer
            getBuffer[1] = 0x02;
            getBuffer[2] = 0x02;
            getBuffer[3] = 0x03;
            getBuffer[4] = sess_counter;
            getBuffer[5] = 0x03;
            getBuffer[6] = may_block;
            getBuffer[7] = 0x00;
            getBuffer[8] = 0x00;
            setBuffer[7] = 0x8f;
        } else if (getBuffer[8]) { // Already sent first C0
            getBuffer[8]++;
            data = keyboard_buffer + ((getBuffer[8] & 0x0F) * 8);
        } else if (keyboard_buffer[79] == 0xC9) {
            getBuffer[8] = 0xA0; // 10 messages to send
            data = keyboard_buffer; // Send 1st message (C0)
        } else if (keyboard_buffer[31] == 0xC3) {
            getBuffer[8] = 0x40; // 4 messages to send
            data = keyboard_buffer; // Send 1st message (C0)
        }
    } else if (setBuffer[7] == 0x89 && (getBuffer[6] == 0x05 || getBuffer[6] == 0x07)) { //Received all packets
        getBuffer[7] = 0x89;
        setBuffer[8] = 1; // Process packets
    }
    size_t n = maxlen < 8 ? maxlen : 8;
    memcpy(out, data, n);
    sim_isr_exit();
    return (int)n;
}
