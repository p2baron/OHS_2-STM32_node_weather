/*
 * clock.h - wall clock for the node, synced from the gateway's time beacon.
 *
 * No RTC: the node keeps the Unix time from the last beacon plus the ChibiOS
 * system tick. The gateway sends a beacon once an hour, so the drift is only
 * a few seconds at most. After a reboot the clock is unknown until the next
 * beacon arrives (within an hour).
 */
#ifndef CLOCK_H_
#define CLOCK_H_

#include <stdint.h>

// Anything before this is not a real time (2025-01-01 00:00 UTC); the gateway
// sends a bogus time if its own clock has not been set yet.
#define CLOCK_MIN_VALID_UNIX 1735689600UL

/* Called from the radio thread when a time beacon arrives. */
void clockSetFromGateway(uint32_t unixSec);

/* Current Unix time in seconds, or 0 if the clock has not been synced yet. */
uint32_t clockNowUnix(void);

#endif /* CLOCK_H_ */
