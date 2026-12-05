/*
 * modbus.h - minimal Modbus RTU master (read registers) over USART3 / RS485
 *
 * Auto-direction RS485 module: no DE/RE pin. The module also echoes our own
 * transmission back to the RX pin, so the echo is discarded before the reply.
 */
#ifndef MODBUS_H_
#define MODBUS_H_

#include <stdint.h>
#include <stddef.h>

#define MODBUS_MAX_QTY      32   // max registers per read
#define MODBUS_TIMEOUT_MS   1000

/* Serial settings for the weather station: 4800 8N1 */
#define MODBUS_BAUD         4800

/* Initialise USART3 (PB10 TX, PB11 RX) for Modbus RTU. */
void modbusInit(void);

/*
 * Read 'qty' registers with function 'func' (0x03 holding, 0x04 input)
 * starting at protocol address 'start' from slave 'slave'.
 * Returns 0 on success (values in 'out'), negative on error:
 *   -1 timeout / short reply, -2 CRC error, -3 wrong slave/function, -4 exception
 */
int modbusReadRegs(uint8_t slave, uint8_t func, uint16_t start, uint16_t qty, uint16_t *out);

/*
 * Write one holding register (function 0x06) at protocol address 'addr'.
 * Returns 0 on success (station echoed the request), negative on error:
 *   -1 timeout / short reply, -3 wrong reply, -4 exception
 */
int modbusWriteReg(uint8_t slave, uint16_t addr, uint16_t value);

/* Debug: raw bytes of the last read (for diagnosing failures) */
extern size_t  modbusLastCount;
extern uint8_t modbusLastRx[];

#endif /* MODBUS_H_ */
