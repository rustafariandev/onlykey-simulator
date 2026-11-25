/* OnlyKey simulator: the console stands in for the touch buttons and the LED.
 *
 * Button lines use the same syntax as the firmware's DEBUG serial commands:
 *   1..6     tap a button; "1234" taps several in order
 *   1!       hold (128 ticks), 1!! long hold (200), 1!!! (400)
 *   1#250    press for an explicit number of ticks
 * On a DUO (--duo) the buttons are 1, 2 and 3 (= 1 and 2 together); PIN
 * digits 4-6 are a longer press of 1-3, e.g. "1#30".
 */
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <deque>
#include <string>

#include "sim.h"

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static std::deque<std::pair<int, int>> presses;
static uint32_t led_rgb;

#define PRESS_TAP 1
#define PRESS_HOLD 128
#define PRESS_HOLD_LONG 200
#define PRESS_HOLD_MAX 400
#define PRESS_MAX 1000

extern "C" int sim_take_button_press(int *button, int *duration) {
    pthread_mutex_lock(&lock);
    bool have = !presses.empty();
    if (have) {
        *button = presses.front().first;
        *duration = presses.front().second;
        presses.pop_front();
    }
    pthread_mutex_unlock(&lock);
    return have;
}

static bool parse_presses(const std::string &line, std::deque<std::pair<int, int>> &out) {
    char maxb = sim_config.duo ? '3' : '6';
    size_t i = 0;
    while (i < line.size()) {
        char c = line[i++];
        if (c < '1' || c > maxb) {
            fprintf(stderr, "'%c' is not a button 1-%c\n", c, maxb);
            return false;
        }
        int d = PRESS_TAP;
        if (i < line.size() && line[i] == '#') {
            i++;
            int t = 0, digits = 0;
            while (i < line.size() && line[i] >= '0' && line[i] <= '9') {
                if (t <= PRESS_MAX) t = t * 10 + (line[i] - '0');
                i++;
                digits++;
            }
            if (!digits || t < 1) {
                fprintf(stderr, "'#' needs a duration in ticks\n");
                return false;
            }
            d = t > PRESS_MAX ? PRESS_MAX : t;
        } else {
            int holds = 0;
            while (i < line.size() && line[i] == '!') {
                holds++;
                i++;
            }
            if (holds == 1) d = PRESS_HOLD;
            else if (holds == 2) d = PRESS_HOLD_LONG;
            else if (holds >= 3) d = PRESS_HOLD_MAX;
        }
        out.emplace_back(c, d);
    }
    return true;
}

static const char *led_name(uint32_t rgb) {
    int r = (rgb >> 16) & 0xff, g = (rgb >> 8) & 0xff, b = rgb & 0xff;
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    if (mx < 8) return "off";
    /* classify by which channels are lit relative to the brightest */
    bool R = r > mx / 3, G = g > mx / 3, B = b > mx / 3;
    if (R && G && B) return "white";
    if (R && G) return r > g * 2 ? "orange" : "yellow";
    if (R && B) return "purple";
    if (G && B) return "cyan";
    if (R) return "red";
    if (G) return "green";
    if (B) return "blue";
    return "?";
}

extern "C" void sim_led_changed(uint8_t r, uint8_t g, uint8_t b) {
    pthread_mutex_lock(&lock);
    led_rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    pthread_mutex_unlock(&lock);
}

/* Echoing typed keys would print passwords on the console, so only the fact
 * that the device is typing is shown. */
extern "C" void sim_keyboard_report(const uint8_t *report) {
    static struct timespec last;
    if (!(report[0] || report[2]) || sim_config.quiet) return;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long gap_ms = (now.tv_sec - last.tv_sec) * 1000 + (now.tv_nsec - last.tv_nsec) / 1000000;
    if (gap_ms > 1500) sim_log("keyboard: typing");
    last = now;
}

static void help(void) {
    fprintf(stderr,
            "Buttons: 1-%c tap ('1234' = several), 1! hold, 1!! long hold, 1!!! longer, 1#N N ticks\n"
            "%s"
            "Other:   led   show the LED colour\n"
            "         quit  stop the simulator (state is kept)\n",
            sim_config.duo ? '3' : '6',
            sim_config.duo ? "         DUO: 3 = buttons 1+2, PIN digits 4-6 = 1#30, 2#30, 3#30\n" : "");
}

/* Report colour changes, not every brightness step of a fade. */
static void *led_thread(void *) {
    const char *shown = NULL;
    for (;;) {
        usleep(250000);
        pthread_mutex_lock(&lock);
        uint32_t c = led_rgb;
        pthread_mutex_unlock(&lock);
        const char *name = led_name(c);
        if (name != shown && !sim_config.quiet) sim_log("LED: %s", name);
        shown = name;
    }
    return NULL;
}

static void *stdin_thread(void *) {
    char buf[256];
    while (fgets(buf, sizeof buf, stdin)) {
        std::string line(buf);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t s = line.find_first_not_of(" \t");
        line = s == std::string::npos ? "" : line.substr(s);
        if (line.empty()) continue;
        if (line == "help" || line == "?") {
            help();
        } else if (line == "quit" || line == "exit" || line == "q") {
            sim_usb_stop();
            sim_hal_sync();
            _exit(0);
        } else if (line == "led") {
            pthread_mutex_lock(&lock);
            uint32_t c = led_rgb;
            pthread_mutex_unlock(&lock);
            sim_log("LED: %s (#%06x)", led_name(c), c);
        } else {
            std::deque<std::pair<int, int>> p;
            if (parse_presses(line, p)) {
                pthread_mutex_lock(&lock);
                presses.insert(presses.end(), p.begin(), p.end());
                pthread_mutex_unlock(&lock);
            } else {
                help();
            }
        }
    }
    return NULL; /* stdin closed: keep running headless */
}

void sim_console_start(void) {
    pthread_t t;
    pthread_create(&t, NULL, led_thread, NULL);
    pthread_create(&t, NULL, stdin_thread, NULL);
}
