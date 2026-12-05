/*
 * config.h - weather station node settings
 *
 * Decisions: see docs/PLANNING.md in the OHS project (D-007, D-008).
 */
#ifndef CONFIG_H_
#define CONFIG_H_

// Radio addressing (must match the gateway)
#define NODE_ID             10    // This node's RFM69 address (gateway sees it as 10 + RADIO_UNIT_OFFSET = 25)
#define GATEWAY_ID          1     // OHS gateway RFM69 address
#define NETWORK_ID          100   // OHS network ID
#define RADIO_FREQ          RF69_868MHZ

// Registration / messaging
#define VERSION             1     // Bump when the default register table changes
#define REG_LEN             21    // Size of one register record: type, function, number, setting(2), name(16)
#define NODE_NAME_SIZE      16    // As defined on gateway
#define MSG_REPEAT          3     // Retries per message
#define ELEMENTS            11    // Elements: temperature, humidity, pressure, illuminance, wind speed, wind direction, rain, rain 24h, rain 72h, signal, rain reset

// Weather station (Halisense UWS-SDTHAIR) over RS485, Modbus RTU 4800 8N1
#define WS_SLAVE_ID         1
#define WS_FUNC_INPUT_REGS  0x04
#define WS_START_ADDR      500   // wind speed (protocol address 500 = PLC 40501)
#define WS_QTY              14   // 500..513: wind, humidity, temperature, pressure, light, rainfall
#define WS_POLL_MS        2000   // how often the station is read
#define RADIO_PERIOD_MS  10000   // how often the radio sends (must be a multiple of WS_POLL_MS)

#endif /* CONFIG_H_ */
