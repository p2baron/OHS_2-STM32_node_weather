/*
 * clock.c - wall clock from the gateway's time beacon (see clock.h)
 */
#include "ch.h"
#include "clock.h"

static volatile uint32_t syncUnix = 0;   // Unix time at the last beacon
static volatile uint32_t syncMs   = 0;   // system time (ms, wraps) at the last beacon
static volatile uint8_t  synced   = 0;

/* System time in ms. 64-bit multiply: ST2MS overflows a 32-bit intermediate. */
static uint32_t systemMs(void) {
  return (uint32_t)(((uint64_t)chVTGetSystemTimeX() * 1000ULL) / CH_CFG_ST_FREQUENCY);
}

void clockSetFromGateway(uint32_t unixSec) {
  if (unixSec < CLOCK_MIN_VALID_UNIX) return;
  chSysLock();
  syncUnix = unixSec;
  syncMs   = systemMs();
  synced   = 1;
  chSysUnlock();
}

uint32_t clockNowUnix(void) {
  uint32_t base, baseMs;

  chSysLock();
  if (!synced) {
    chSysUnlock();
    return 0;
  }
  base   = syncUnix;
  baseMs = syncMs;
  chSysUnlock();

  // Unsigned subtraction gives the right answer across the 32-bit ms wrap.
  return base + (systemMs() - baseMs) / 1000UL;
}
