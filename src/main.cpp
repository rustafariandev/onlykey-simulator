/* OnlyKey simulator: runs the OnlyKey firmware as a Linux process that shows
 * up as a USB device (FunctionFS gadget on dummy_hcd) or as UHID devices.
 */
#include <dirent.h>
#include <errno.h>
#include <getopt.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <core_pins.h>

#include "sim.h"

void setup(void);
void loop(void);

struct sim_config sim_config;
extern "C" int sim_debug_serial;

static char **saved_argv;

void sim_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fprintf(stderr, "[onlykey-sim] %s\n", buf);
}

void sim_die(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fprintf(stderr, "[onlykey-sim] error: %s\n", buf);
    sim_usb_stop();
    sim_hal_sync();
    _exit(1);
}

extern "C" void sim_cpu_restart(void) {
    static volatile int restarting;
    if (restarting++) _exit(0);
    sim_log("device reset");
    sim_usb_stop();
    sim_hal_sync();
    fflush(stdout); /* not fflush(NULL): the console thread holds stdin's lock in fgets() */
    fflush(stderr);
    /* Unplugging and replugging takes a moment on a real device too; it
     * also lets the host notice the disconnect. */
    usleep(300000);
    execv(sim_self_exe(), saved_argv);
    sim_die("restart: exec failed: %s", strerror(errno));
}

static void *signal_thread(void *arg) {
    sigset_t *set = (sigset_t *)arg;
    int sig;
    sigwait(set, &sig);
    sim_log("stopping (signal %d)", sig);
    sim_usb_stop();
    sim_hal_sync();
    _exit(0);
}

static void usage(FILE *f) {
    fprintf(f,
            "usage: onlykey-sim [options]\n"
            "  -b, --backend gadget|uhid|socket\n"
            "                             transport (default gadget; socket, for tests, is\n"
            "                             the only one on macOS)\n"
            "      --socket PATH          socket backend path (default $XDG_RUNTIME_DIR/onlykey-sim.sock)\n"
            "  -s, --state DIR            device state: flash, EEPROM, chip ID\n"
            "                             (default ~/.local/state/onlykey-sim)\n"
            "      --duo                  emulate an OnlyKey DUO (3 buttons)\n"
            "      --ffs DIR              FunctionFS mount (default /run/onlykey-sim/ffs)\n"
            "      --gadget DIR           configfs gadget (default /sys/kernel/config/usb_gadget/onlykey-sim)\n"
            "      --udc NAME             UDC to bind (default: first in /sys/class/udc, dummy_udc.0)\n"
            "  -d, --debug                print firmware Serial debug output\n"
            "  -q, --quiet                don't print LED and USB events\n"
            "  -h, --help\n"
            "\nType 'help' on the console for the button commands.\n");
}

/* The dummy UDC if there is one, else the first UDC. */
static const char *default_udc(void) {
    static char name[256];
    DIR *d = opendir("/sys/class/udc");
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            if (!name[0] || !strncmp(e->d_name, "dummy_udc", 9)) snprintf(name, sizeof name, "%s", e->d_name);
            if (!strncmp(name, "dummy_udc", 9)) break;
        }
        closedir(d);
    }
    if (!name[0]) snprintf(name, sizeof name, "dummy_udc.0");
    return name;
}

int main(int argc, char **argv) {
    saved_argv = argv;
    sim_precise_timers(); /* before any thread is created: they inherit it */
    static char state_default[4096], udc_file[4096];
    const char *home = getenv("HOME");
    snprintf(state_default, sizeof state_default, "%s/.local/state/onlykey-sim", home ? home : ".");
    sim_config.state_dir = state_default;
#ifdef __linux__
    sim_config.backend = "gadget";
#else
    sim_config.backend = "socket";
#endif
    sim_config.ffs_dir = "/run/onlykey-sim/ffs";
    const char *gadget_dir = "/sys/kernel/config/usb_gadget/onlykey-sim";
    const char *udc = NULL;

    static const struct option opts[] = {
        {"backend", required_argument, 0, 'b'}, {"state", required_argument, 0, 's'},
        {"duo", no_argument, 0, 'D'},           {"ffs", required_argument, 0, 'F'},
        {"gadget", required_argument, 0, 'G'},  {"udc", required_argument, 0, 'U'},
        {"debug", no_argument, 0, 'd'},         {"quiet", no_argument, 0, 'q'},
        {"socket", required_argument, 0, 'S'},  {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0}};
    int c;
    while ((c = getopt_long(argc, argv, "b:s:dqh", opts, NULL)) != -1) {
        switch (c) {
        case 'b': sim_config.backend = optarg; break;
        case 's': sim_config.state_dir = optarg; break;
        case 'D': sim_config.duo = 1; break;
        case 'F': sim_config.ffs_dir = optarg; break;
        case 'G': gadget_dir = optarg; break;
        case 'U': udc = optarg; break;
        case 'S': sim_config.socket_path = optarg; break;
        case 'd': sim_debug_serial = 1; break;
        case 'q': sim_config.quiet = 1; break;
        case 'h': usage(stdout); return 0;
        default: usage(stderr); return 2;
        }
    }
    if (optind < argc) {
        usage(stderr);
        return 2;
    }

    const struct sim_backend *backend;
    if (0) {
#ifdef __linux__
    } else if (!strcmp(sim_config.backend, "gadget")) {
        backend = &sim_backend_gadget;
        snprintf(udc_file, sizeof udc_file, "%s/UDC", gadget_dir);
        sim_config.udc_file = udc_file;
        sim_config.udc_name = udc ? udc : default_udc();
    } else if (!strcmp(sim_config.backend, "uhid")) {
        backend = &sim_backend_uhid;
#endif
    } else if (!strcmp(sim_config.backend, "socket")) {
        backend = &sim_backend_socket;
        if (!sim_config.socket_path) {
            static char sp[4096];
            const char *rt = getenv("XDG_RUNTIME_DIR");
            snprintf(sp, sizeof sp, "%s/onlykey-sim.sock", rt ? rt : "/tmp");
            sim_config.socket_path = sp;
        }
    } else {
#ifdef __linux__
        fprintf(stderr, "unknown backend '%s' (use gadget, uhid or socket)\n", sim_config.backend);
#else
        fprintf(stderr, "unknown backend '%s' (only socket is available on this system)\n", sim_config.backend);
#endif
        return 2;
    }

    /* Signals are handled by one thread; block them everywhere else. */
    static sigset_t sigs;
    sigemptyset(&sigs);
    sigaddset(&sigs, SIGINT);
    sigaddset(&sigs, SIGTERM);
    sigaddset(&sigs, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &sigs, NULL);
    pthread_t st;
    pthread_create(&st, NULL, signal_thread, &sigs);
    signal(SIGPIPE, SIG_IGN);

    sim_hal_init(sim_config.state_dir);
    sim_usb_start(backend);
    sim_console_start();
    sim_log("OnlyKey%s running, state in %s. Type 'help' for button commands.", sim_config.duo ? " DUO" : "",
            sim_config.state_dir);

    setup();
    /* Until setup() returns (it calibrates the touch pads behind the startup
     * rainbow, which takes longer where sleeps overshoot, as on macOS), the
     * firmware does not act on button presses; tests wait for this line. */
    sim_log("firmware ready (%lu ms after start)", (unsigned long)millis());
    /* SoftTimer's loop() never returns; it sleeps between passes through
     * sim_softtimer_idle() (src/softtimer_idle.cpp). */
    for (;;) loop();
}
