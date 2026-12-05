/*
 * rain.h - rolling rainfall totals on the node.
 *
 * The station gives a running total (register 513, 0.1 mm, 16-bit, wraps and
 * can be reset). The node adds up the change per poll into hourly buckets, so
 * "rain in the last 24 h" is a sum of buckets. Totals are kept in RAM only:
 * a reboot starts the buckets at zero.
 */
#ifndef RAIN_H_
#define RAIN_H_

#include <stdint.h>

#define RAIN_HOURS 72   // history length in hourly buckets (covers the 72 h total)

/*
 * Call on every good station read.
 *   counter  - station rainfall register (0.1 mm, running total)
 *   unixSec  - current Unix time, or 0 if the clock is not synced yet
 */
void rainUpdate(uint16_t counter, uint32_t unixSec);

/*
 * Rain over the last 'hours' hours (1..RAIN_HOURS), in 0.1 mm.
 * Accurate to the hour: the current hour counts from its start.
 * Returns 0 if no time has been synced yet.
 */
uint32_t rainLastHoursTenths(uint8_t hours);

#endif /* RAIN_H_ */
