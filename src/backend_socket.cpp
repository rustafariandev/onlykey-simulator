/* OnlyKey simulator: Unix socket transport, for tests (no root needed).
 *
 * A SOCK_STREAM Unix socket (--socket, default $XDG_RUNTIME_DIR/onlykey-sim.sock);
 * one client at a time. Stream rather than SOCK_SEQPACKET so that it works on
 * macOS too, so each message is framed:
 *   length (2 bytes, little-endian, the bytes that follow), kind (1 byte),
 *   interface (1 byte), payload
 * client -> simulator:
 *   'O' iface report[64]   OUT report (interface 1 FIDO, 2 OnlyKey)
 *   'S' iface data[8]      SET_REPORT (feature)
 *   'G' iface              GET_REPORT (feature); answered with 'F'
 * simulator -> client:
 *   'I' iface report       IN report (interface 0 keyboard: 8 bytes, 1/2: 64)
 *   'F' iface data[8]      GET_REPORT answer
 * See onlykey-simulator/tools/okclient.py.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "sim.h"

static int lfd = -1;
static volatile int cfd = -1;
static pthread_t thread;
static pthread_mutex_t send_lock = PTHREAD_MUTEX_INITIALIZER;
static const char *sock_path;
/* Set before the listening socket is closed (stop, CPU reset): accept then
 * fails (macOS wakes it; on Linux the next call gets EBADF), and the thread
 * must end quietly rather than take the simulator down. */
static volatile int stopping;

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 /* macOS: SIGPIPE is ignored (main.cpp) and SO_NOSIGPIPE is set */
#endif

enum { MAX_MSG = 2 + 512 };

static void set_cloexec(int fd) { fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC); }

/* Read exactly len bytes; false at end of stream or on error. */
static bool read_full(int fd, uint8_t *buf, size_t len) {
    while (len) {
        ssize_t n = recv(fd, buf, len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        buf += n;
        len -= (size_t)n;
    }
    return true;
}

/* One framed message into buf (at most MAX_MSG bytes); its length, or -1 at
 * the end of the stream. A message longer than buf is skipped. */
static ssize_t recv_msg(int fd, uint8_t *buf) {
    for (;;) {
        uint8_t hdr[2];
        if (!read_full(fd, hdr, 2)) return -1;
        size_t len = hdr[0] | (size_t)hdr[1] << 8;
        if (len <= MAX_MSG) return read_full(fd, buf, len) ? (ssize_t)len : -1;
        uint8_t skip[256];
        while (len) {
            size_t n = len < sizeof skip ? len : sizeof skip;
            if (!read_full(fd, skip, n)) return -1;
            len -= n;
        }
    }
}

static void send_msg(uint8_t kind, int iface, const uint8_t *data, size_t len) {
    uint8_t buf[2 + MAX_MSG];
    if (len > MAX_MSG - 2) len = MAX_MSG - 2;
    size_t msg = 2 + len;
    buf[0] = (uint8_t)msg;
    buf[1] = (uint8_t)(msg >> 8);
    buf[2] = kind;
    buf[3] = (uint8_t)iface;
    memcpy(buf + 4, data, len);
    pthread_mutex_lock(&send_lock);
    if (cfd >= 0) {
        const uint8_t *p = buf;
        size_t left = 2 + msg;
        while (left) {
            ssize_t r = send(cfd, p, left, MSG_NOSIGNAL);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break; /* the reader notices the client is gone */
            p += r;
            left -= (size_t)r;
        }
    }
    pthread_mutex_unlock(&send_lock);
}

static void *socket_thread(void *) {
    uint8_t buf[MAX_MSG];
    for (;;) {
        int c = accept(lfd, NULL, NULL);
        if (c < 0) {
            if (stopping) return NULL;
            if (errno == EINTR || errno == ECONNABORTED) continue;
            sim_die("socket: accept: %s", strerror(errno));
        }
        set_cloexec(c);
#ifdef SO_NOSIGPIPE
        int one = 1;
        setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        pthread_mutex_lock(&send_lock);
        cfd = c;
        pthread_mutex_unlock(&send_lock);
        sim_usb_set_configured(1);
        for (;;) {
            ssize_t n = recv_msg(c, buf);
            if (n < 0) break;
            if (n < 2 || buf[1] >= SIM_NUM_IF) continue;
            int iface = buf[1];
            switch (buf[0]) {
            case 'O':
                while (!sim_usb_rx(iface, buf + 2, (size_t)n - 2)) usleep(1000);
                break;
            case 'S':
                sim_hid_set_report(iface, 3, 0, buf + 2, (size_t)n - 2);
                break;
            case 'G': {
                uint8_t r[8];
                int len = sim_hid_get_report(iface, 3, 0, r, sizeof r);
                send_msg('F', iface, r, (size_t)len);
                break;
            }
            }
        }
        sim_usb_set_configured(0);
        pthread_mutex_lock(&send_lock);
        close(c);
        cfd = -1;
        pthread_mutex_unlock(&send_lock);
    }
    return NULL;
}

static void socket_start(void) {
    sock_path = sim_config.socket_path;
    lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (lfd < 0) sim_die("socket: %s", strerror(errno));
    set_cloexec(lfd);
    struct sockaddr_un a = {};
    a.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof a.sun_path) sim_die("socket path too long: %s", sock_path);
    snprintf(a.sun_path, sizeof a.sun_path, "%s", sock_path);
    unlink(sock_path);
    if (bind(lfd, (struct sockaddr *)&a, sizeof a) < 0) sim_die("bind %s: %s", sock_path, strerror(errno));
    if (listen(lfd, 1) < 0) sim_die("listen: %s", strerror(errno));
    pthread_create(&thread, NULL, socket_thread, NULL);
    sim_log("socket: listening on %s", sock_path);
}

static void socket_send(int iface, const uint8_t *data, size_t len) { send_msg('I', iface, data, len); }

static int socket_pending(int) { return 0; }

static void socket_stop(void) {
    stopping = 1;
    if (lfd >= 0) {
        close(lfd);
        unlink(sock_path);
        lfd = -1;
    }
}

const struct sim_backend sim_backend_socket = {"socket", socket_start, socket_send, socket_pending, socket_stop};
