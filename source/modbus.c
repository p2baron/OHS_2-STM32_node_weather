/*
 * modbus.c - minimal Modbus RTU master over USART3 (RS485)
 */
#include <string.h>

#include "ch.h"
#include "hal.h"
#include "board.h"
#include "modbus.h"

static const SerialConfig modbusSerialCfg = {
  MODBUS_BAUD, // 4800 baud, 8N1 (default USART format)
  0,
  0,
  0,
};

/* Debug: last raw receive, for diagnosing a failed read */
size_t  modbusLastCount = 0;
uint8_t modbusLastRx[8 + 5 + 2 * MODBUS_MAX_QTY];

static uint16_t crc16(const uint8_t *buf, uint8_t len) {
  uint16_t crc = 0xFFFF;
  for (uint8_t i = 0; i < len; i++) {
    crc ^= buf[i];
    for (uint8_t b = 0; b < 8; b++) {
      if (crc & 0x0001) crc = (crc >> 1) ^ 0xA001;
      else              crc >>= 1;
    }
  }
  return crc;
}

/* Discard anything already waiting in the receive buffer */
static void flushRx(void) {
  while (sdGetTimeout(&SD3, TIME_IMMEDIATE) != MSG_TIMEOUT) { }
}

void modbusInit(void) {
  palSetPadMode(GPIOB, GPIOB_TX3, PAL_MODE_STM32_ALTERNATE_PUSHPULL);
  palSetPadMode(GPIOB, GPIOB_RX3, PAL_MODE_INPUT_PULLUP);
  sdStart(&SD3, &modbusSerialCfg);
}

int modbusReadRegs(uint8_t slave, uint8_t func, uint16_t start, uint16_t qty, uint16_t *out) {
  uint8_t req[8];
  uint8_t rx[8 + 5 + 2 * MODBUS_MAX_QTY];
  size_t  expectReply = 5 + 2 * qty;          // addr, func, bytecount, data, CRC(2)
  size_t  expectTotal = 8 + expectReply;      // echo of request + reply
  size_t  got;
  uint16_t crc;
  size_t  off;

  if ((qty == 0) || (qty > MODBUS_MAX_QTY)) return -3;

  // Request frame
  req[0] = slave;
  req[1] = func;
  req[2] = start >> 8;
  req[3] = start & 0xFF;
  req[4] = qty >> 8;
  req[5] = qty & 0xFF;
  crc = crc16(req, 6);
  req[6] = crc & 0xFF;        // CRC is sent low byte first
  req[7] = crc >> 8;

  flushRx();
  sdWriteTimeout(&SD3, req, sizeof(req), TIME_MS2I(MODBUS_TIMEOUT_MS));

  // Read echo + reply in one go. Stop early if the line goes quiet.
  got = sdReadTimeout(&SD3, rx, expectTotal, TIME_MS2I(MODBUS_TIMEOUT_MS));
  modbusLastCount = got;
  memcpy(modbusLastRx, rx, got);

  // Skip our own echo if present
  off = (got >= 8 && memcmp(rx, req, 8) == 0) ? 8 : 0;
  if (got < off + expectReply) return -1;

  const uint8_t *rep = &rx[off];

  if (rep[0] != slave) return -3;
  if (rep[1] == (func | 0x80)) return -4;     // exception response
  if (rep[1] != func) return -3;
  if (rep[2] != 2 * qty) return -3;

  crc = crc16(rep, 3 + 2 * qty);
  if ((rep[3 + 2 * qty] != (crc & 0xFF)) || (rep[4 + 2 * qty] != (crc >> 8))) return -2;

  for (uint16_t i = 0; i < qty; i++) {
    out[i] = ((uint16_t)rep[3 + 2 * i] << 8) | rep[4 + 2 * i];
  }
  return 0;
}

int modbusWriteReg(uint8_t slave, uint16_t addr, uint16_t value) {
  uint8_t req[8];
  uint8_t rx[16];   // optional echo of our request, then the station reply
  size_t  got;
  size_t  off;
  uint16_t crc;

  req[0] = slave;
  req[1] = 0x06;
  req[2] = addr >> 8;
  req[3] = addr & 0xFF;
  req[4] = value >> 8;
  req[5] = value & 0xFF;
  crc = crc16(req, 6);
  req[6] = crc & 0xFF;
  req[7] = crc >> 8;

  flushRx();
  sdWriteTimeout(&SD3, req, sizeof(req), TIME_MS2I(MODBUS_TIMEOUT_MS));

  got = sdReadTimeout(&SD3, rx, sizeof(rx), TIME_MS2I(MODBUS_TIMEOUT_MS));
  modbusLastCount = got;
  memcpy(modbusLastRx, rx, got < sizeof(modbusLastRx) ? got : sizeof(modbusLastRx));

  // A write reply is the request frame echoed back (8 bytes). If the bus also
  // echoes our own transmission, the reply follows it (16 bytes total).
  off = (got >= 16) ? 8 : 0;
  if (got < off + 8) return -1;                       // station reply missing or short
  if (rx[off + 1] == (0x06 | 0x80)) return -4;        // exception response
  if (memcmp(&rx[off], req, 8) != 0) return -3;       // reply does not match the write
  return 0;
}
