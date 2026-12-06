/*
 * OHS weather station node - radio part (step 1: link to gateway)
 *
 * Radio-only test build:
 *  - registers one test sensor element with the gateway (type 'S', function 'F')
 *  - answers the gateway's registration request ('C', 1)
 *  - sends a ping ('C', 2) and a test value (uptime, 'S' record) every SENSOR_PERIOD_S
 *
 * Hardware: STM32 Radio Node Mini V1.0 with RFM69HCW 868 MHz.
 *   SPI1: SCK PA5, MISO PA6, MOSI PA7, NSS PA4
 *   DIO0 (IRQ): PA3 (LINE_RADIO_INT), RESET: PB11 via jumper JP1 (not used yet)
 *   Console: USART2 PA2 (TX), 115200
 *   LED: PC13
 */
#include <stdint.h>
#include <string.h>

#include "ch.h"
#include "hal.h"
#include "chprintf.h"
#include "board.h"
#include "rfm69.h"
#include "modbus.h"
#include "clock.h"
#include "rain.h"
#include "config.h"

#if __has_include("secrets.h")
#include "secrets.h"   /* RADIO_KEY (16 chars), git-ignored. See secrets.h.example */
#endif

#define CONSOLE (BaseSequentialStream *)&SD1   // USART1: PA9 (TX), PA10 (RX)
// Debug line, printed only when its group in config.h is 1
#define DBG_LOG(group, ...) do { if (group) chprintf(CONSOLE, __VA_ARGS__); } while (0)

typedef union {
  float   val;
  uint8_t b[4];
} floatConv_t;

static const SerialConfig serialCfg = {115200, 0, 0, 0};

static const SPIConfig spi1cfg = {
  .circular  = false,
  .data_cb   = NULL,
  .error_cb  = NULL,
  .ssport    = GPIOA,        // CS port
  .sspad     = GPIOA_SS,     // CS pin
  .cr1       = SPI_CR1_BR_2, // PCLK/32 for RFM69 (see fingerprint node)
  .cr2       = 0,
};

static rfm69Config_t rfm69cfg = {
  &SPID1,
  &spi1cfg,
  LINE_RADIO_INT,
  RADIO_FREQ,
  NODE_ID,
  NETWORK_ID,
};

// Register table: one REG_LEN record per element. Sent to the gateway on registration.
static uint8_t regs[REG_LEN * ELEMENTS];
static uint8_t msgOut[RF69_MAX_DATA_LEN];

/*
 * One register record per element: type 'S', function, number, setting, name.
 * Only the functions the gateway already knows: T, H, P, I.
 * Wind speed, wind direction and rainfall are added later (need new gateway codes).
 */
// Gateway setting bits (ohs_conf.h): bit0 enabled, bits1-4 group, bit6 HA discovery, bit7 MQTT publish.
// The gateway overwrites its stored setting with this value on every registration.
#define SETTING_ENABLED_DEFAULT_GROUP 0x00C1  // enabled, group 0, MQTT publish, HA discovery

static void setRegRecord(uint8_t element, uint8_t function, uint8_t number, const char *name) {
  uint8_t *r = &regs[REG_LEN * element];
  r[0] = 'S';                                     // type: sensor
  r[1] = function;
  r[2] = number;
  r[3] = SETTING_ENABLED_DEFAULT_GROUP >> 8;      // setting high byte
  r[4] = SETTING_ENABLED_DEFAULT_GROUP & 0xFF;    // setting low byte
  strncpy((char *)&r[5], name, NODE_NAME_SIZE - 1);
}

static void setDefaultRegs(void) {
  memset(regs, 0, sizeof(regs));
  setRegRecord(0, 'T', 0, "Temperature");   // °C
  setRegRecord(1, 'H', 1, "Humidity");      // %
  setRegRecord(2, 'P', 2, "Pressure");      // hPa
  setRegRecord(3, 'I', 3, "Illuminance");   // lux
  setRegRecord(4, 'w', 4, "Wind speed");     // m/s
  setRegRecord(5, 'd', 5, "Wind direction"); // degrees
  setRegRecord(6, 'r', 6, "Rain");           // mm, running total since station reset
  setRegRecord(7, 'k', 7, "Rain 24h");       // mm, rolling, calculated on the node
  setRegRecord(8, 'l', 8, "Rain 72h");       // mm, rolling, calculated on the node
  setRegRecord(9, 'g', 9, "Signal");         // dBm, gateway's RSSI for our packets
  setRegRecord(10, 'y', 10, "Rain reset");   // output (type 'I'): HA switch. On = reset the station counter
  regs[REG_LEN * 10] = 'I';                  // type 'I' = output the gateway passes commands to
}

/*
 * Settings store: the register table (names, MQTT/HAD bits, group) can be changed
 * from the gateway ('R' record, sent by Apply). The changed table is kept in the
 * last 1 KB flash page so it survives a reboot. The page must stay clear of the
 * firmware image (the image is about 40 KB of the 64 KB flash).
 */
#define SETTINGS_FLASH_ADDR  0x0800FC00U   // last 1 KB page of the STM32F103C8 flash
#define SETTINGS_MAGIC       0x4F485731U   // marks a valid stored table

typedef struct {
  uint32_t magic;                      // written last, so a power cut leaves no valid image
  uint32_t sum;                        // checksum of regs
  uint8_t  regs[REG_LEN * ELEMENTS];
} settingsImage_t;

static uint32_t settingsSum(const uint8_t *p, uint32_t len) {
  uint32_t s = 0;
  for (uint32_t i = 0; i < len; i++) s = s * 31 + p[i];
  return s;
}

static bool flashWaitReady(void) {
  while (FLASH->SR & FLASH_SR_BSY) {}
  if (FLASH->SR & (FLASH_SR_PGERR | FLASH_SR_WRPRTERR)) {
    FLASH->SR = FLASH_SR_PGERR | FLASH_SR_WRPRTERR;   // clear the error flags
    return false;
  }
  return true;
}

static bool flashSaveImage(const settingsImage_t *img) {
  volatile uint16_t *dst = (volatile uint16_t *)SETTINGS_FLASH_ADDR;
  const uint16_t *src = (const uint16_t *)img;
  const uint32_t hwCount = sizeof(settingsImage_t) / 2;
  bool ok;

  if (FLASH->CR & FLASH_CR_LOCK) {
    FLASH->KEYR = FLASH_KEY1;
    FLASH->KEYR = FLASH_KEY2;
  }
  if (!flashWaitReady()) return false;

  // Erase the page
  FLASH->CR |= FLASH_CR_PER;
  FLASH->AR = SETTINGS_FLASH_ADDR;
  FLASH->CR |= FLASH_CR_STRT;
  ok = flashWaitReady();
  FLASH->CR &= ~FLASH_CR_PER;

  // Program the payload first, then the magic (so a partial write is not valid)
  if (ok) {
    FLASH->CR |= FLASH_CR_PG;
    for (uint32_t i = 2; ok && (i < hwCount); i++) {   // skip magic and sum
      dst[i] = src[i];
      ok = flashWaitReady();
    }
    for (uint32_t i = 0; ok && (i < 2); i++) {         // magic + sum last
      dst[i] = src[i];
      ok = flashWaitReady();
    }
    FLASH->CR &= ~FLASH_CR_PG;
  }
  FLASH->CR |= FLASH_CR_LOCK;
  return ok;
}

static void settingsSave(void) {
  settingsImage_t img;
  img.magic = SETTINGS_MAGIC;
  memcpy(img.regs, regs, sizeof(regs));
  img.sum = settingsSum(regs, sizeof(regs));
  if (flashSaveImage(&img)) DBG_LOG(DBG_BOOT, "settings saved to flash\r\n");
  else                      DBG_LOG(DBG_BOOT, "ERROR: settings flash write failed\r\n");
}

/*
 * Load the stored table after setDefaultRegs(). A stored record is only used when
 * its type, function and number match the default element (same sensor).
 */
static void settingsLoad(void) {
  const settingsImage_t *img = (const settingsImage_t *)SETTINGS_FLASH_ADDR;
  if (img->magic != SETTINGS_MAGIC) return;
  if (img->sum != settingsSum(img->regs, sizeof(img->regs))) return;

  for (uint8_t e = 0; e < ELEMENTS; e++) {
    const uint8_t *s = &img->regs[REG_LEN * e];
    uint8_t *d = &regs[REG_LEN * e];
    if ((s[0] == d[0]) && (s[1] == d[1]) && (s[2] == d[2])) {
      memcpy(d, s, REG_LEN);
    }
  }
  DBG_LOG(DBG_BOOT, "settings restored from flash\r\n");
}

/*
 * Apply one register record sent by the gateway ('R' + REG_LEN bytes).
 * The element is found by type, function and number. The change is stored
 * only when it differs from the current table.
 */
static void applyGatewayRecord(const uint8_t *rec) {
  for (uint8_t e = 0; e < ELEMENTS; e++) {
    uint8_t *r = &regs[REG_LEN * e];
    if ((r[0] == rec[0]) && (r[1] == rec[1]) && (r[2] == rec[2])) {
      if (memcmp(r, rec, REG_LEN) == 0) {
        DBG_LOG(DBG_CONF, "gateway record %u unchanged\r\n", e);
        return;
      }
      memcpy(r, rec, REG_LEN);
      r[REG_LEN - 1] = 0;                 // name always terminated
      DBG_LOG(DBG_CONF, "gateway record %u updated: setting 0x%02X%02X, name %s\r\n",
               e, r[3], r[4], &r[5]);
      settingsSave();
      return;
    }
  }
  DBG_LOG(DBG_CONF, "gateway record for %c-%c-%u not found, ignored\r\n",
           rec[0], rec[1], rec[2]);
}

/*
 * Status LED (PC13, active high: PC13 -> R3 -> D1 -> GND)
 *   one short blink  = packet sent
 *   two short blinks = packet sent AND acknowledged by the gateway
 *   one blink only   = sent, no ACK from the gateway (after MSG_REPEAT tries)
 */
#define LED_LINE     PAL_LINE(GPIOC, GPIOC_LED)
#define LED_BLINK_MS 40   // length of one blink
#define LED_GAP_MS   80   // gap between the two ACK blinks

static void ledBlink(uint32_t onMs) {
  palSetLine(LED_LINE);
  chThdSleepMilliseconds(onMs);
  palClearLine(LED_LINE);
}

/*
 * Send to the gateway with LED feedback. rfm69SendWithRetry() requests an ACK
 * and returns RF69_RSLT_OK only when the gateway acknowledged the packet.
 */
static int8_t sendToGateway(const void *data, uint8_t len) {
  int8_t r = rfm69SendWithRetry(GATEWAY_ID, data, len, MSG_REPEAT);

  ledBlink(LED_BLINK_MS);                // sent
  if (r == RF69_RSLT_OK) {               // acknowledged by gateway
    chThdSleepMilliseconds(LED_GAP_MS);
    ledBlink(LED_BLINK_MS);
  }
  return r;
}

/*
 * Send all register records to the gateway ('R' packets)
 */
static void sendConf(uint32_t delayMs) {
  uint8_t count = 0;

  if (delayMs) chThdSleepMilliseconds(delayMs); // avoid contention with other nodes

  while (count < sizeof(regs)) {
    msgOut[0] = 'R';
    memcpy(&msgOut[1], &regs[count], REG_LEN);
    sendToGateway(msgOut, REG_LEN + 1);
    count += REG_LEN;
  }
  DBG_LOG(DBG_CONF, "conf sent\r\n");
}

/*
 * Ping: 'C' + 2
 */
static int8_t sendPing(void) {
  msgOut[0] = 'C';
  msgOut[1] = 2; // NODE_CMD_PING
  return sendToGateway(msgOut, 2);
}

/*
 * Sensor value: 'S' + function + number + float32 (7 bytes)
 */
static int8_t sendValue(uint8_t element, float value) {
  floatConv_t u;
  u.val = value;
  msgOut[0] = 'S';
  msgOut[1] = regs[(REG_LEN * element) + 1];
  msgOut[2] = regs[(REG_LEN * element) + 2];
  memcpy(&msgOut[3], u.b, 4);
  return sendToGateway(msgOut, 7);
}

/*
 * Output state (type 'I' entry): 'O', function, number, float. The gateway shows
 * it in Home Assistant. Used for the rain reset output (on while resetting).
 */
static int8_t sendOutputState(uint8_t element, float value) {
  floatConv_t u;
  u.val = value;
  msgOut[0] = 'O';
  msgOut[1] = regs[(REG_LEN * element) + 1];
  msgOut[2] = regs[(REG_LEN * element) + 2];
  memcpy(&msgOut[3], u.b, 4);
  return sendToGateway(msgOut, 7);
}

/*
 * Radio receive thread: handles commands from the gateway
 */
#define RAIN_RESET_ELEMENT  10     // element number of the "Rain reset" control (see setDefaultRegs)
#define STATION_RAIN_RESET_REG 24578  // holding register: write 0x5A to reset the rainfall total
#define STATION_RAIN_RESET_VALUE 0x005A
#define RAIN_RESET_HOLD_MS 2000    // how long the output stays on after the reset is written
static volatile uint8_t rainResetPending = 0;
static volatile uint8_t rainResetOn = 0;      // state of the "Rain reset" output (1 while resetting)

static THD_WORKING_AREA(waRadioThread, 512);
static THD_FUNCTION(RadioThread, arg) {
  (void)arg;
  chRegSetThreadName("radio");

  while (true) {
    msg_t resp = chBSemWaitTimeout(&rfm69DataReceived, TIME_INFINITE);

    if ((resp == MSG_OK) && (rfm69GetData() == RF69_RSLT_OK)) {
      DBG_LOG(DBG_RADIO, "rx from %u, len %u, first byte '%c'\r\n",
               rfm69Data.senderId, rfm69Data.length, rfm69Data.data[0]);

      if ((rfm69Data.data[0] == 'C') && (rfm69Data.data[1] == 1)) {
        // Gateway asks for registration (NODE_CMD_REGISTRATION)
        sendConf(0);
      } else if ((rfm69Data.data[0] == 'R') && (rfm69Data.senderId == GATEWAY_ID) &&
                 (rfm69Data.length == REG_LEN + 1)) {
        // Gateway changed a register record (Apply on the Nodes page)
        applyGatewayRecord(&rfm69Data.data[1]);
      } else if ((rfm69Data.data[0] == 'T') && (rfm69Data.senderId == GATEWAY_ID) &&
                 (rfm69Data.length >= 5)) {
        // Gateway time beacon (hourly broadcast): 'T' + Unix time, 4 bytes little-endian
        uint32_t unixSec;
        memcpy(&unixSec, &rfm69Data.data[1], sizeof(unixSec));
        clockSetFromGateway(unixSec);
        DBG_LOG(DBG_CLOCK, "clock: gateway time %lu, node time %lu\r\n",
                 (unsigned long)unixSec, (unsigned long)clockNowUnix());
      } else if ((rfm69Data.data[0] == 'I') && (rfm69Data.senderId == GATEWAY_ID) &&
                 (rfm69Data.length >= 6) && (rfm69Data.data[1] == RAIN_RESET_ELEMENT)) {
        // Control: 'I', number, float value. Value 1 = reset the station rain counter.
        float value;
        memcpy(&value, &rfm69Data.data[2], sizeof(value));
        if (value > 0.5f) {
          rainResetPending = 1;  // main loop does the Modbus write (one UART user)
        }
      }
    }
  }
}

/*
 * Application entry point
 */
int main(void) {
  halInit();
  chSysInit();

  // LED
  palSetPadMode(GPIOC, GPIOC_LED, PAL_MODE_OUTPUT_PUSHPULL);

  // Console
  palSetPadMode(GPIOA, GPIOA_TX1, PAL_MODE_STM32_ALTERNATE_PUSHPULL);
  palSetPadMode(GPIOA, GPIOA_RX1, PAL_MODE_INPUT);
  sdStart(&SD1, &serialCfg);

  // SPI1 + RFM69 pins
  palSetPadMode(GPIOA, GPIOA_SCK, PAL_MODE_STM32_ALTERNATE_PUSHPULL);
  palSetPadMode(GPIOA, GPIOA_MISO, PAL_MODE_INPUT);
  palSetPadMode(GPIOA, GPIOA_MOSI, PAL_MODE_STM32_ALTERNATE_PUSHPULL);
  palSetPadMode(GPIOA, GPIOA_SS, PAL_MODE_OUTPUT_PUSHPULL);
  palSetLineMode(LINE_RADIO_INT, PAL_MODE_INPUT);

  DBG_LOG(DBG_BOOT, "\r\nOHS weather node, node %u -> gateway %u, net %u\r\n",
          NODE_ID, GATEWAY_ID, NETWORK_ID);

  modbusInit();
  spiStart(&SPID1, &spi1cfg);
  rfm69Start(&rfm69cfg);
  rfm69SetHighPower(true); // RFM69HCW

#if defined(RADIO_KEY)
  rfm69Encrypt(RADIO_KEY);
  DBG_LOG(DBG_BOOT, "AES encryption enabled\r\n");
#else
  DBG_LOG(DBG_BOOT, "WARNING: no secrets.h, radio is NOT encrypted\r\n");
#endif

  setDefaultRegs();
  settingsLoad();   // restore gateway changes from flash (if any)
  rfm69AckRssiWanted = 1;  // every packet asks the gateway for its RSSI (signal sensor)
  chThdCreateStatic(waRadioThread, sizeof(waRadioThread), NORMALPRIO, RadioThread, NULL);

  // Register at boot, staggered by node address
  sendConf(NODE_ID * 1000);

  // Weather station is polled every WS_POLL_MS; the radio is updated every
  // RADIO_PERIOD_MS (a whole number of polls).
  uint16_t wsRegs[WS_QTY];
  uint32_t pollCount = 0;
  const uint32_t pollsPerRadio = RADIO_PERIOD_MS / WS_POLL_MS;

  while (true) {
    // Node time once a minute (every 60 s / WS_POLL_MS passes), so the clock sync can be checked
    if (pollCount % (60000 / WS_POLL_MS) == 0) {
      DBG_LOG(DBG_CLOCK, "node time %lu\r\n", (unsigned long)clockNowUnix());
    }

    // Rain counter reset requested from the gateway (write 0x5A to station register 24578)
    if (rainResetPending) {
      rainResetPending = 0;
      rainResetOn = 1;
      sendOutputState(RAIN_RESET_ELEMENT, 1.0f);   // output on: the gateway shows it on
      int wr = modbusWriteReg(WS_SLAVE_ID, STATION_RAIN_RESET_REG, STATION_RAIN_RESET_VALUE);
      DBG_LOG(DBG_RAIN, "rain reset: %s (%d)\r\n", (wr == 0) ? "done" : "FAILED", wr);
      chThdSleepMilliseconds(RAIN_RESET_HOLD_MS);
      rainResetOn = 0;
      sendOutputState(RAIN_RESET_ELEMENT, 0.0f);   // output off again
    }

    // Weather station poll
    int rs = modbusReadRegs(WS_SLAVE_ID, WS_FUNC_INPUT_REGS, WS_START_ADDR, WS_QTY, wsRegs);
    if (rs == 0) {
      if (DBG_STATION && (pollCount % pollsPerRadio == 0)) {  // full register set once per radio cycle
        chprintf(CONSOLE, "station:");
        for (uint8_t i = 0; i < WS_QTY; i++) {
          chprintf(CONSOLE, " [%u]=%d", WS_START_ADDR + i, (int16_t)wsRegs[i]);
        }
        chprintf(CONSOLE, "\r\n");
      }
    } else {
      DBG_LOG(DBG_STATION, "station read failed: %d, rx %u bytes\r\n", rs, (unsigned)modbusLastCount);
    }
    // Rolling rain totals: every good read (about every 2 s) adds to the hourly buckets
    if (rs == 0) {
      rainUpdate(wsRegs[513 - WS_START_ADDR], clockNowUnix());
    }

    // Radio update, once per RADIO_PERIOD_MS
    if (pollCount % pollsPerRadio == 0) {
      int8_t p = sendPing();
      DBG_LOG(DBG_RADIO, "ping %s\r\n", (p == RF69_RSLT_OK) ? "acked" : "NO ACK");
      if (rs == 0) {
        // Register index = address - WS_START_ADDR (see config.h)
        float temp  = (int16_t)wsRegs[505 - WS_START_ADDR] * 0.1f;   // 0.1 °C, signed
        float hum   = wsRegs[504 - WS_START_ADDR] * 0.1f;            // 0.1 %RH
        float press = (float)wsRegs[509 - WS_START_ADDR];            // 0.1 kPa = hPa
        // Illuminance: register 512 is lux / 100 (short form, fits 16 bits)
        uint16_t luxShort = wsRegs[512 - WS_START_ADDR];
        float lux   = (float)luxShort * 100.0f;                      // lux
        float wind  = wsRegs[500 - WS_START_ADDR] * 0.1f;            // 0.1 m/s
        float windDir = (float)wsRegs[503 - WS_START_ADDR];          // degrees, clockwise from N
        int8_t v0 = sendValue(0, temp);
        int8_t v1 = sendValue(1, hum);
        int8_t v2 = sendValue(2, press);
        int8_t v3 = sendValue(3, lux);
        int8_t v4 = sendValue(4, wind);
        int8_t v5 = sendValue(5, windDir);
        // Rain: running total in register 513 (0.1 mm). The gateway keeps the history.
        float rainMm = wsRegs[513 - WS_START_ADDR] * 0.1f;
        int8_t v6 = sendValue(6, rainMm);
        // Rolling totals, calculated on the node from the running total
        float rain24 = rainLastHoursTenths(24) * 0.1f;
        float rain72 = rainLastHoursTenths(72) * 0.1f;
        int8_t v7 = sendValue(7, rain24);
        int8_t v8 = sendValue(8, rain72);
        // Signal strength: the gateway's RSSI for our last packet, in dBm (negative)
        int8_t v9 = RF69_RSLT_OK;
        if (rfm69LastAckValid) v9 = sendValue(9, (float)rfm69LastAckRssi);
        // chprintf has no float support here, so print the integer values
        DBG_LOG(DBG_VALUES, "values; T %d (0.1C) H %d (0.1%%) P %d hPa I %d lux W %d (0.1 m/s) D %d deg R %d (0.1 mm) 24h %d 72h %d (0.1 mm) RSSI %d dBm: %s %s %s %s %s %s %s %s %s\r\n",
                 (int)(temp * 10), (int)(hum * 10), (int)press, (int)lux,
                 (int)(wind * 10), (int)windDir, (int)(rainMm * 10),
                 (int)(rain24 * 10), (int)(rain72 * 10), (int)rfm69LastAckRssi,
                 (v0 == RF69_RSLT_OK) ? "ok" : "NO ACK", (v1 == RF69_RSLT_OK) ? "ok" : "NO ACK",
                 (v2 == RF69_RSLT_OK) ? "ok" : "NO ACK", (v3 == RF69_RSLT_OK) ? "ok" : "NO ACK",
                 (v4 == RF69_RSLT_OK) ? "ok" : "NO ACK", (v5 == RF69_RSLT_OK) ? "ok" : "NO ACK",
                 (v6 == RF69_RSLT_OK) ? "ok" : "NO ACK", (v7 == RF69_RSLT_OK) ? "ok" : "NO ACK",
                 (v8 == RF69_RSLT_OK) ? "ok" : "NO ACK");
        (void)v9;
        // Output state, every cycle, so the gateway and Home Assistant always know it
        (void)sendOutputState(RAIN_RESET_ELEMENT, rainResetOn ? 1.0f : 0.0f);
      } else {
        DBG_LOG(DBG_STATION, "no station data, values not sent\r\n");
      }
    }

    pollCount++;
    chThdSleepMilliseconds(WS_POLL_MS);
  }
}
