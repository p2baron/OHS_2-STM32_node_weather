/*
 * UART heartbeat test - temporary firmware
 *
 * Prints a line on USART3 (PB10 TX), 115200 8N1) once per second
 * and toggles the status LED (PC13). Used to check the serial wiring.
 */
#include <stdint.h>
#include "ch.h"
#include "hal.h"
#include "chprintf.h"
#include "board.h"

#define CONSOLE (BaseSequentialStream *)&SD3

static const SerialConfig serialCfg = {115200, 0, 0, 0};

int main(void) {
  uint32_t n = 0;

  halInit();
  chSysInit();

  palSetPadMode(GPIOC, GPIOC_LED, PAL_MODE_OUTPUT_PUSHPULL);
  palSetPadMode(GPIOB, GPIOB_TX3, PAL_MODE_STM32_ALTERNATE_PUSHPULL);
  palSetPadMode(GPIOB, GPIOB_RX3, PAL_MODE_INPUT);
  sdStart(&SD3, &serialCfg);

  chprintf(CONSOLE, "\r\nUART heartbeat test start\r\n");

  while (true) {
    palToggleLine(PAL_LINE(GPIOC, GPIOC_LED));
    chprintf(CONSOLE, "heartbeat %lu\r\n", (unsigned long)n++);
    chThdSleepSeconds(1);
  }
}
