/* OnlyKey simulator: idle between SoftTimer passes.
 *
 * SoftTimer::run() is an endless busy loop over the task list, which is fine
 * on the Teensy but keeps a host core at 100%. After each pass it calls this
 * hook, which sleeps until the earliest task is due. Tasks only run once
 * their period has passed, so the firmware sees the same schedule.
 */
#include <time.h>

#include "Arduino.h"
#include "Task.h"

#define IDLE_MAX_US 10000 /* re-check at least every 10 ms */

void sim_softtimer_idle(Task *tasks) {
    uint32_t now = micros();
    uint32_t wait = IDLE_MAX_US;
    for (Task *t = tasks; t; t = t->nextTask) {
        uint32_t elapsed = now - (uint32_t)t->lastCallTimeMicros; /* wraps like the 32-bit device */
        uint32_t period = (uint32_t)t->periodMicros;
        uint32_t due = elapsed >= period ? 0 : period - elapsed;
        if (due < wait) wait = due;
    }
    if (!wait) return;
    struct timespec ts = {0, (long)wait * 1000L};
    nanosleep(&ts, NULL);
}
