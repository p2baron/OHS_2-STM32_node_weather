/*
 * rain.c - rolling rainfall totals on the node (see rain.h)
 */
#include <stdint.h>
#include "rain.h"

// A change of more than 200 mm between two polls (2 s) is not rain: it is a
// station reset or a bad read. Such a change is ignored.
#define RAIN_MAX_DELTA 2000

static uint16_t lastCounter = 0;
static uint8_t  haveLast    = 0;
static uint32_t curHour     = 0;               // Unix hour of the newest bucket
static uint32_t bucket[RAIN_HOURS];            // 0.1 mm per hour; slot = hour % RAIN_HOURS

void rainUpdate(uint16_t counter, uint32_t unixSec) {
  uint16_t delta;
  uint32_t hour;

  if (!haveLast) {
    lastCounter = counter;
    haveLast = 1;
  }
  // 16-bit subtraction gives the right change even if the counter wrapped.
  delta = (uint16_t)(counter - lastCounter);
  lastCounter = counter;

  if (delta > RAIN_MAX_DELTA) return;   // station reset or glitch
  if (unixSec == 0) return;             // clock not synced: do not guess the hour

  hour = unixSec / 3600UL;
  if ((hour - curHour) > RAIN_HOURS) {  // first time, a time jump, or a clock set back
    for (uint8_t i = 0; i < RAIN_HOURS; i++) bucket[i] = 0;
    curHour = hour;
  }
  while (curHour < hour) {              // step into the new hour(s), clearing old slots
    curHour++;
    bucket[curHour % RAIN_HOURS] = 0;
  }
  bucket[hour % RAIN_HOURS] += delta;
}

uint32_t rainLastHoursTenths(uint8_t hours) {
  uint32_t sum = 0;

  if (curHour == 0) return 0;
  if (hours == 0) return 0;
  if (hours > RAIN_HOURS) hours = RAIN_HOURS;
  for (uint8_t h = 0; h < hours; h++) {
    sum += bucket[(curHour - h) % RAIN_HOURS];
  }
  return sum;
}
