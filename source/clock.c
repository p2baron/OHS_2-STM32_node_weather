/*
 * clock.c - wall clock for the node, kept in the STM32 hardware RTC
 *
 * Same approach as the fingerprint nodes: each time beacon from the gateway
 * sets the RTC (rtcSetTime), and the time is read back from the RTC
 * (rtcGetTime). The RTC keeps counting between beacons, so the system tick
 * is not used for the time.
 */
#include "ch.h"
#include "hal.h"
#include "clock.h"

#define CLK_SECONDS_PER_DAY  86400UL
#define CLK_OFFSET_YEAR      1970
#define CLK_LEAP_YEAR(y)     ((((y) % 4 == 0) && ((y) % 100 != 0)) || ((y) % 400 == 0))

static const uint8_t clkMonthDays[2][12] = {
  {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31},   // not leap year
  {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}    // leap year
};

static volatile uint8_t synced = 0;   // set once a valid beacon has been received

/* RTCDateTime -> Unix seconds (UTC, no time zone) */
static uint32_t rtcToUnix(const RTCDateTime *dt) {
  uint32_t days = 0;
  uint16_t year = (uint16_t)(dt->year + 1980);
  uint16_t i;

  for (i = CLK_OFFSET_YEAR; i < year; i++) {
    days += CLK_LEAP_YEAR(i) ? 366 : 365;
  }
  for (i = 1; i < dt->month; i++) {
    days += clkMonthDays[CLK_LEAP_YEAR(year)][i - 1];
  }
  days += dt->day - 1;
  return days * CLK_SECONDS_PER_DAY + dt->millisecond / 1000;
}

/* Unix seconds -> RTCDateTime (UTC) */
static void unixToRtc(RTCDateTime *dt, uint32_t unixSec) {
  uint32_t days;
  uint16_t year = CLK_OFFSET_YEAR;
  uint8_t  month;

  dt->millisecond = (unixSec % CLK_SECONDS_PER_DAY) * 1000UL;
  days = unixSec / CLK_SECONDS_PER_DAY;
  dt->dayofweek = (days + 3) % 7 + 1;   // Monday = 1; 1970-01-01 was a Thursday

  while (days >= (CLK_LEAP_YEAR(year) ? 366UL : 365UL)) {
    days -= CLK_LEAP_YEAR(year) ? 366UL : 365UL;
    year++;
  }
  dt->year = year - 1980;

  for (month = 0; month < 12; month++) {
    uint8_t md = clkMonthDays[CLK_LEAP_YEAR(year)][month];
    if (days < md) break;
    days -= md;
  }
  dt->month = month + 1;
  dt->day   = days + 1;
}

void clockSetFromGateway(uint32_t unixSec) {
  RTCDateTime dt;

  if (unixSec < CLOCK_MIN_VALID_UNIX) return;
  unixToRtc(&dt, unixSec);
  rtcSetTime(&RTCD1, &dt);
  synced = 1;
}

uint32_t clockNowUnix(void) {
  RTCDateTime dt;

  if (!synced) return 0;
  rtcGetTime(&RTCD1, &dt);
  return rtcToUnix(&dt);
}
