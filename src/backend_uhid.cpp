/* OnlyKey simulator: UHID transport.
 *
 * Creates one kernel HID device per interface through /dev/uhid: the
 * keyboard, the FIDO interface and the OnlyKey raw HID interface. They show
 * up as hidraw nodes (and an input device for the keyboard) with the
 * OnlyKey's VID/PID, but there is no USB device, so interface numbers are
 * not visible to host software.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/uhid.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "sim.h"

static int fds[SIM_NUM_IF] = {-1, -1, -1};
static pthread_t thread;
static volatile int running;

static void uhid_write(int fd, const struct uhid_event *ev) {
    ssize_t n = write(fd, ev, sizeof *ev);
    if (n < 0 && errno != EINTR) sim_log("uhid: write: %s", strerror(errno));
}

static void create_device(int iface) {
    int fd = open("/dev/uhid", O_RDWR | O_CLOEXEC);
    if (fd < 0)
        sim_die("open /dev/uhid: %s (run 'sudo onlykey-simulator/scripts/uhid-setup.sh' to give yourself access)", strerror(errno));

    size_t rd_len;
    const uint8_t *rd = sim_report_descriptor(iface, &rd_len);
    if (!rd) sim_die("no report descriptor for interface %d", iface);

    struct uhid_event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = UHID_CREATE2;
    snprintf((char *)ev.u.create2.name, sizeof ev.u.create2.name, "CRYPTOTRUST ONLYKEY");
    snprintf((char *)ev.u.create2.phys, sizeof ev.u.create2.phys, "onlykey-sim/input%d", iface);
    snprintf((char *)ev.u.create2.uniq, sizeof ev.u.create2.uniq, "1000000000");
    memcpy(ev.u.create2.rd_data, rd, rd_len);
    ev.u.create2.rd_size = (uint16_t)rd_len;
    ev.u.create2.bus = 0x03; /* BUS_USB */
    ev.u.create2.vendor = 0x1d50;
    ev.u.create2.product = 0x60fc;
    ev.u.create2.version = 0x0100;
    ev.u.create2.country = 0;
    uhid_write(fd, &ev);
    fds[iface] = fd;
}

static void handle_event(int iface, const struct uhid_event *ev) {
    struct uhid_event r;
    switch (ev->type) {
    case UHID_START:
        sim_usb_set_configured(1);
        break;
    case UHID_STOP:
    case UHID_OPEN:
    case UHID_CLOSE:
        break;
    case UHID_OUTPUT:
        /* Reports are unnumbered: data[0] is the report ID byte (0). */
        if (ev->u.output.rtype == UHID_OUTPUT_REPORT && ev->u.output.size > 1) {
            while (running && !sim_usb_rx(iface, ev->u.output.data + 1, ev->u.output.size - 1)) usleep(1000);
        }
        break;
    case UHID_GET_REPORT: {
        memset(&r, 0, sizeof r);
        r.type = UHID_GET_REPORT_REPLY;
        r.u.get_report_reply.id = ev->u.get_report.id;
        if (ev->u.get_report.rtype == UHID_FEATURE_REPORT) {
            r.u.get_report_reply.data[0] = ev->u.get_report.rnum;
            int n = sim_hid_get_report(iface, 3, ev->u.get_report.rnum, r.u.get_report_reply.data + 1,
                                       sizeof r.u.get_report_reply.data - 1);
            r.u.get_report_reply.size = (uint16_t)(n + 1);
        } else {
            r.u.get_report_reply.err = EIO;
        }
        uhid_write(fds[iface], &r);
        break;
    }
    case UHID_SET_REPORT: {
        uint8_t type = ev->u.set_report.rtype == UHID_FEATURE_REPORT ? 3 : ev->u.set_report.rtype == UHID_OUTPUT_REPORT ? 2 : 1;
        if (ev->u.set_report.size > 0)
            sim_hid_set_report(iface, type, ev->u.set_report.rnum, ev->u.set_report.data + 1, ev->u.set_report.size - 1);
        memset(&r, 0, sizeof r);
        r.type = UHID_SET_REPORT_REPLY;
        r.u.set_report_reply.id = ev->u.set_report.id;
        uhid_write(fds[iface], &r);
        break;
    }
    default:
        break;
    }
}

static void *uhid_thread(void *) {
    struct pollfd pfd[SIM_NUM_IF];
    for (int i = 0; i < SIM_NUM_IF; i++) {
        pfd[i].fd = fds[i];
        pfd[i].events = POLLIN;
    }
    struct uhid_event ev;
    while (running) {
        int n = poll(pfd, SIM_NUM_IF, 200);
        if (n < 0) {
            if (errno == EINTR) continue;
            sim_die("uhid: poll: %s", strerror(errno));
        }
        for (int i = 0; i < SIM_NUM_IF; i++) {
            if (!(pfd[i].revents & POLLIN)) continue;
            ssize_t len = read(fds[i], &ev, sizeof ev);
            if (len <= 0) continue;
            handle_event(i, &ev);
        }
    }
    return NULL;
}

static void uhid_start(void) {
    for (int i = 0; i < SIM_NUM_IF; i++) create_device(i);
    running = 1;
    if (pthread_create(&thread, NULL, uhid_thread, NULL)) sim_die("pthread_create failed");
    sim_log("uhid: created keyboard, FIDO and OnlyKey HID devices (1d50:60fc)");
}

static void uhid_send(int iface, const uint8_t *data, size_t len) {
    if (fds[iface] < 0) return;
    struct uhid_event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = UHID_INPUT2;
    ev.u.input2.size = (uint16_t)len;
    memcpy(ev.u.input2.data, data, len);
    uhid_write(fds[iface], &ev);
}

static int uhid_pending(int) { return 0; }

static void uhid_stop(void) {
    running = 0;
    for (int i = 0; i < SIM_NUM_IF; i++) {
        if (fds[i] < 0) continue;
        struct uhid_event ev;
        memset(&ev, 0, sizeof ev);
        ev.type = UHID_DESTROY;
        uhid_write(fds[i], &ev);
        close(fds[i]);
        fds[i] = -1;
    }
}

const struct sim_backend sim_backend_uhid = {"uhid", uhid_start, uhid_send, uhid_pending, uhid_stop};
