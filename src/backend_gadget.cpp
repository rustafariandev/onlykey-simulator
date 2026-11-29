/* OnlyKey simulator: USB gadget transport (FunctionFS).
 *
 * onlykey-simulator/scripts/gadget-setup.sh creates a configfs gadget with the OnlyKey's
 * device descriptor values (1d50:60fc, "CRYPTOTRUST" / "ONLYKEY",
 * serial 1000000000) and one FunctionFS function, and mounts it. This
 * backend supplies the interface, HID and endpoint descriptors (taken from
 * the firmware's usb_desc.c), binds the gadget to a UDC (dummy_hcd for a
 * virtual device on this machine), and handles the HID class requests.
 *
 * Interfaces, as on the device: 0 keyboard, 1 FIDO (0xF1D0), 2 OnlyKey
 * (0xFFAB). The device's 4th interface (Teensy serial emulation, used only
 * by debug builds) is left out; firmware Serial output goes to stderr.
 */
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <linux/usb/functionfs.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <deque>
#include <vector>

#include "sim.h"

#define HID_DT_HID 0x21
#define HID_DT_REPORT 0x22
#define HID_REQ_GET_REPORT 0x01
#define HID_REQ_GET_IDLE 0x02
#define HID_REQ_GET_PROTOCOL 0x03
#define HID_REQ_SET_REPORT 0x09
#define HID_REQ_SET_IDLE 0x0A
#define HID_REQ_SET_PROTOCOL 0x0B

/* FunctionFS endpoint files, numbered in order of appearance below. */
enum { EP_KBD_IN = 1, EP_FIDO_IN, EP_FIDO_OUT, EP_OK_IN, EP_OK_OUT, NUM_EP_FILES = EP_OK_OUT };
static const uint8_t ep_addr[NUM_EP_FILES + 1] = {0, 0x81, 0x82, 0x02, 0x83, 0x03};
static const int in_ep_of_iface[SIM_NUM_IF] = {EP_KBD_IN, EP_FIDO_IN, EP_OK_IN};

static int ep0 = -1;
static int ep_fd[NUM_EP_FILES + 1];
static volatile int running, enabled;
static pthread_t ep0_thread, io_threads[SIM_NUM_IF + 2];
static int n_io_threads;

static uint8_t idle_rate[SIM_NUM_IF], protocol[SIM_NUM_IF] = {1, 1, 1};

/* ---------------------------------------------------------------- TX queues */

struct txq {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    std::deque<std::vector<uint8_t>> q;
};
static txq tx[SIM_NUM_IF];

/* ---------------------------------------------------------------- descriptors */

static void put(std::vector<uint8_t> &v, const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p;
    v.insert(v.end(), b, b + n);
}

static void put_le32(std::vector<uint8_t> &v, uint32_t x) {
    x = htole32(x);
    put(v, &x, 4);
}

/* One speed's descriptors: per interface, the interface descriptor, the HID
 * descriptor from the firmware, then its endpoints. */
static int build_speed(std::vector<uint8_t> &v, bool high_speed) {
    int count = 0;
    for (int iface = 0; iface < SIM_NUM_IF; iface++) {
        bool has_out = iface != SIM_IF_KEYBOARD;
        struct usb_interface_descriptor id = {};
        id.bLength = USB_DT_INTERFACE_SIZE;
        id.bDescriptorType = USB_DT_INTERFACE;
        id.bInterfaceNumber = (uint8_t)iface;
        id.bNumEndpoints = has_out ? 2 : 1;
        id.bInterfaceClass = 3; /* HID */
        id.bInterfaceSubClass = iface == SIM_IF_KEYBOARD ? 1 : 0; /* boot */
        id.bInterfaceProtocol = iface == SIM_IF_KEYBOARD ? 1 : 0; /* keyboard */
        put(v, &id, sizeof id);
        count++;

        size_t len;
        const uint8_t *hid = sim_descriptor(0x2100, (uint16_t)iface, &len);
        if (!hid || len != 9) sim_die("no HID descriptor for interface %d", iface);
        put(v, hid, 9);
        count++;

        int in = in_ep_of_iface[iface];
        int eps[2] = {in, in + 1};
        for (int i = 0; i < (has_out ? 2 : 1); i++) {
            struct usb_endpoint_descriptor_no_audio ed = {};
            ed.bLength = USB_DT_ENDPOINT_SIZE;
            ed.bDescriptorType = USB_DT_ENDPOINT;
            ed.bEndpointAddress = ep_addr[eps[i]];
            ed.bmAttributes = USB_ENDPOINT_XFER_INT;
            ed.wMaxPacketSize = htole16(iface == SIM_IF_KEYBOARD ? 8 : 64);
            /* Full speed: ms. High speed: 2^(n-1) microframes. */
            if (high_speed)
                ed.bInterval = iface == SIM_IF_KEYBOARD ? 4 : 6; /* 1 ms, 4 ms */
            else
                ed.bInterval = iface == SIM_IF_KEYBOARD ? 1 : 5; /* as on the device */
            put(v, &ed, sizeof ed);
            count++;
        }
    }
    return count;
}

static void write_descriptors(void) {
    std::vector<uint8_t> fs, hs, d;
    int fs_count = build_speed(fs, false);
    int hs_count = build_speed(hs, true);

    put_le32(d, FUNCTIONFS_DESCRIPTORS_MAGIC_V2);
    put_le32(d, 0); /* length, patched below */
    put_le32(d, FUNCTIONFS_HAS_FS_DESC | FUNCTIONFS_HAS_HS_DESC);
    put_le32(d, (uint32_t)fs_count);
    put_le32(d, (uint32_t)hs_count);
    d.insert(d.end(), fs.begin(), fs.end());
    d.insert(d.end(), hs.begin(), hs.end());
    uint32_t total = htole32((uint32_t)d.size());
    memcpy(&d[4], &total, 4);
    if (write(ep0, d.data(), d.size()) != (ssize_t)d.size())
        sim_die("FunctionFS: writing descriptors failed: %s", strerror(errno));

    struct {
        struct usb_functionfs_strings_head h;
    } __attribute__((packed)) s;
    s.h.magic = htole32(FUNCTIONFS_STRINGS_MAGIC);
    s.h.length = htole32(sizeof s);
    s.h.str_count = 0;
    s.h.lang_count = 0;
    if (write(ep0, &s, sizeof s) != (ssize_t)sizeof s) sim_die("FunctionFS: writing strings failed: %s", strerror(errno));
}

/* ---------------------------------------------------------------- endpoint I/O */

static void *out_thread(void *arg) {
    int ep = (int)(intptr_t)arg;
    int iface = ep == EP_FIDO_OUT ? SIM_IF_FIDO : SIM_IF_ONLYKEY;
    uint8_t buf[64];
    while (running) {
        ssize_t n = read(ep_fd[ep], buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR) continue;
            /* ESHUTDOWN while the host has the configuration disabled. */
            usleep(20000);
            continue;
        }
        /* Queue full: leave the next report with the host (NAK). */
        while (running && !sim_usb_rx(iface, buf, (size_t)n)) usleep(1000);
    }
    return NULL;
}

static void *in_thread(void *arg) {
    int iface = (int)(intptr_t)arg;
    int ep = in_ep_of_iface[iface];
    txq &t = tx[iface];
    while (running) {
        pthread_mutex_lock(&t.lock);
        while (running && t.q.empty()) pthread_cond_wait(&t.cond, &t.lock);
        if (!running) {
            pthread_mutex_unlock(&t.lock);
            break;
        }
        std::vector<uint8_t> pkt = t.q.front();
        pthread_mutex_unlock(&t.lock);

        ssize_t n = write(ep_fd[ep], pkt.data(), pkt.size());
        if (n < 0 && errno == EINTR) continue;

        pthread_mutex_lock(&t.lock);
        if (!t.q.empty()) t.q.pop_front(); /* sent, or dropped because the host went away */
        pthread_mutex_unlock(&t.lock);
    }
    return NULL;
}

static void open_endpoints(void) {
    for (int ep = 1; ep <= NUM_EP_FILES; ep++) {
        char path[4096];
        snprintf(path, sizeof path, "%s/ep%d", sim_config.ffs_dir, ep);
        ep_fd[ep] = open(path, O_RDWR | O_CLOEXEC);
        if (ep_fd[ep] < 0) sim_die("open %s: %s", path, strerror(errno));
    }
    for (int i = 0; i < SIM_NUM_IF; i++) {
        pthread_mutex_init(&tx[i].lock, NULL);
        pthread_cond_init(&tx[i].cond, NULL);
        pthread_create(&io_threads[n_io_threads++], NULL, in_thread, (void *)(intptr_t)i);
    }
    pthread_create(&io_threads[n_io_threads++], NULL, out_thread, (void *)(intptr_t)EP_FIDO_OUT);
    pthread_create(&io_threads[n_io_threads++], NULL, out_thread, (void *)(intptr_t)EP_OK_OUT);
}

static void flush_tx(void) {
    for (int i = 0; i < SIM_NUM_IF; i++) {
        pthread_mutex_lock(&tx[i].lock);
        tx[i].q.clear();
        pthread_mutex_unlock(&tx[i].lock);
    }
}

/* ---------------------------------------------------------------- ep0 */

static void ep0_reply(const void *data, size_t len, uint16_t wLength) {
    if (len > wLength) len = wLength;
    if (write(ep0, data, len) < 0) sim_log("FunctionFS: ep0 reply: %s", strerror(errno));
}

static void ep0_ack(void) {
    if (read(ep0, NULL, 0) < 0) sim_log("FunctionFS: ep0 ack: %s", strerror(errno));
}

static void ep0_stall(const struct usb_ctrlrequest *c) {
    /* FunctionFS stalls when ep0 is accessed in the wrong direction. */
    ssize_t r;
    if (c->bRequestType & USB_DIR_IN)
        r = read(ep0, NULL, 0);
    else
        r = write(ep0, NULL, 0);
    (void)r;
}

static void handle_setup(const struct usb_ctrlrequest *c) {
    uint16_t wValue = le16toh(c->wValue), wIndex = le16toh(c->wIndex), wLength = le16toh(c->wLength);
    int iface = wIndex & 0xff;
    uint8_t type = c->bRequestType & USB_TYPE_MASK;
    uint8_t buf[512];

    if (iface >= SIM_NUM_IF) {
        ep0_stall(c);
        return;
    }

    if (type == USB_TYPE_STANDARD && c->bRequest == USB_REQ_GET_DESCRIPTOR && (c->bRequestType & USB_DIR_IN)) {
        uint8_t dt = wValue >> 8;
        if (dt == HID_DT_REPORT || dt == HID_DT_HID) {
            size_t len;
            const uint8_t *d = sim_descriptor((uint16_t)(dt << 8), (uint16_t)iface, &len);
            if (d) {
                ep0_reply(d, len, wLength);
                return;
            }
        }
        ep0_stall(c);
        return;
    }

    if (type == USB_TYPE_CLASS) {
        switch (c->bRequest) {
        case HID_REQ_GET_REPORT: {
            int n = sim_hid_get_report(iface, wValue >> 8, wValue & 0xff, buf, sizeof buf);
            ep0_reply(buf, (size_t)n, wLength);
            return;
        }
        case HID_REQ_SET_REPORT: {
            size_t n = wLength < sizeof buf ? wLength : sizeof buf;
            ssize_t r = n ? read(ep0, buf, n) : read(ep0, NULL, 0);
            if (r > 0) sim_hid_set_report(iface, wValue >> 8, wValue & 0xff, buf, (size_t)r);
            return;
        }
        case HID_REQ_GET_IDLE:
            ep0_reply(&idle_rate[iface], 1, wLength);
            return;
        case HID_REQ_SET_IDLE:
            idle_rate[iface] = wValue >> 8;
            ep0_ack();
            return;
        case HID_REQ_GET_PROTOCOL:
            ep0_reply(&protocol[iface], 1, wLength);
            return;
        case HID_REQ_SET_PROTOCOL:
            protocol[iface] = wValue & 0xff;
            ep0_ack();
            return;
        }
    }
    ep0_stall(c);
}

static void *ep0_loop(void *) {
    struct usb_functionfs_event ev[4];
    while (running) {
        struct pollfd p = {ep0, POLLIN, 0};
        int pr = poll(&p, 1, 200);
        if (pr <= 0) continue;
        ssize_t n = read(ep0, ev, sizeof ev);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            sim_log("FunctionFS: ep0 read: %s", strerror(errno));
            usleep(100000);
            continue;
        }
        for (size_t i = 0; i < (size_t)n / sizeof ev[0]; i++) {
            switch (ev[i].type) {
            case FUNCTIONFS_ENABLE:
                enabled = 1;
                sim_usb_set_configured(1);
                if (!sim_config.quiet) sim_log("USB: configured by host");
                break;
            case FUNCTIONFS_DISABLE:
                enabled = 0;
                sim_usb_set_configured(0);
                flush_tx();
                break;
            case FUNCTIONFS_SETUP:
                handle_setup(&ev[i].u.setup);
                break;
            case FUNCTIONFS_UNBIND:
                enabled = 0;
                sim_usb_set_configured(0);
                flush_tx();
                break;
            default:
                break;
            }
        }
    }
    return NULL;
}

/* ---------------------------------------------------------------- UDC binding */

static void write_udc(const char *value) {
    int fd = open(sim_config.udc_file, O_WRONLY | O_CLOEXEC);
    if (fd < 0) sim_die("open %s: %s (run 'sudo onlykey-simulator/scripts/gadget-setup.sh' first)", sim_config.udc_file, strerror(errno));
    ssize_t r = write(fd, value, strlen(value));
    int e = errno;
    close(fd);
    if (r < 0 && *value) sim_die("bind gadget to UDC '%s': %s", value, strerror(e));
}

static void gadget_start(void) {
    char path[4096];
    snprintf(path, sizeof path, "%s/ep0", sim_config.ffs_dir);
    ep0 = open(path, O_RDWR | O_CLOEXEC);
    if (ep0 < 0) sim_die("open %s: %s (run 'sudo onlykey-simulator/scripts/gadget-setup.sh' first)", path, strerror(errno));
    write_descriptors();
    running = 1;
    open_endpoints();
    pthread_create(&ep0_thread, NULL, ep0_loop, NULL);
    write_udc(sim_config.udc_name);
    sim_log("gadget: bound to %s as 1d50:60fc", sim_config.udc_name);
}

static void gadget_send(int iface, const uint8_t *data, size_t len) {
    if (!enabled) return;
    txq &t = tx[iface];
    pthread_mutex_lock(&t.lock);
    t.q.emplace_back(data, data + len);
    pthread_cond_signal(&t.cond);
    pthread_mutex_unlock(&t.lock);
}

static int gadget_pending(int iface) {
    txq &t = tx[iface];
    pthread_mutex_lock(&t.lock);
    int n = (int)t.q.size();
    pthread_mutex_unlock(&t.lock);
    return n;
}

static void gadget_stop(void) {
    if (ep0 < 0) return;
    /* Unbinding disconnects the device from the host, like unplugging it. */
    write_udc("");
    running = 0;
    for (int i = 0; i < SIM_NUM_IF; i++) {
        pthread_mutex_lock(&tx[i].lock);
        pthread_cond_broadcast(&tx[i].cond);
        pthread_mutex_unlock(&tx[i].lock);
    }
    for (int ep = 1; ep <= NUM_EP_FILES; ep++)
        if (ep_fd[ep] >= 0) close(ep_fd[ep]);
    close(ep0);
    ep0 = -1;
}

const struct sim_backend sim_backend_gadget = {"gadget", gadget_start, gadget_send, gadget_pending, gadget_stop};
