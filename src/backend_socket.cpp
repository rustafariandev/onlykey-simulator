/* OnlyKey simulator: Unix socket transport, for tests (no root needed).
 *
 * A SOCK_SEQPACKET socket (--socket, default $XDG_RUNTIME_DIR/onlykey-sim.sock);
 * one client at a time. Each message is
 *   kind (1 byte), interface (1 byte), payload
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

static void send_msg(uint8_t kind, int iface, const uint8_t *data, size_t len) {
    uint8_t buf[2 + 512];
    if (len > 512) len = 512;
    buf[0] = kind;
    buf[1] = (uint8_t)iface;
    memcpy(buf + 2, data, len);
    pthread_mutex_lock(&send_lock);
    if (cfd >= 0) {
        ssize_t r = send(cfd, buf, 2 + len, MSG_NOSIGNAL);
        (void)r;
    }
    pthread_mutex_unlock(&send_lock);
}

static void *socket_thread(void *) {
    uint8_t buf[2 + 512];
    for (;;) {
        int c = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
        if (c < 0) {
            if (errno == EINTR) continue;
            sim_die("socket: accept: %s", strerror(errno));
        }
        pthread_mutex_lock(&send_lock);
        cfd = c;
        pthread_mutex_unlock(&send_lock);
        sim_usb_set_configured(1);
        for (;;) {
            ssize_t n = recv(c, buf, sizeof buf, 0);
            if (n <= 0) break;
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
    lfd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (lfd < 0) sim_die("socket: %s", strerror(errno));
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
    if (lfd >= 0) {
        close(lfd);
        unlink(sock_path);
        lfd = -1;
    }
}

const struct sim_backend sim_backend_socket = {"socket", socket_start, socket_send, socket_pending, socket_stop};
