/* OnlyKey simulator: subset of the Arduino Time library (the host sets the clock).
 * In include/quote, searched only for #include "Time.h": on a case-insensitive
 * file system it would otherwise be found for <time.h>. */
#ifndef SIM_TIME_H
#define SIM_TIME_H
#include <stdint.h>
#include <sys/types.h>
typedef enum { timeNotSet, timeNeedsSync, timeSet } timeStatus_t;
#ifdef __cplusplus
extern "C" {
#endif
time_t now(void);
void setTime(time_t t);
timeStatus_t timeStatus(void);
#ifdef __cplusplus
}
#endif
#endif
