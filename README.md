# OHS weather station node (STM32 Radio Node Mini)

Weather station node firmware for the [Open Home Security](https://openhomesecurity.blogspot.com/) alarm system. Built for an STM32F103 ("STM32 Radio Node Mini") board with an RFM69HCW 868 MHz radio, it reads a Halisense UWS-SDTHAIR weather station over RS485 (Modbus RTU) and sends the readings to the OHS gateway, which forwards them to MQTT and Home Assistant.

## Gateway requirement

Most features need the modified OHS gateway, not the upstream one:
[p2baron/OHS_2-gateway](https://github.com/p2baron/OHS_2-gateway), branch `master`
at `ac68a91` or later. The upstream gateway ([vysocan/OHS_2-gateway](https://github.com/vysocan/OHS_2-gateway))
does not have the pieces listed below.

| Feature | Upstream gateway | Modified gateway |
|---|---|---|
| Registration, ping and sensor values (temperature, humidity, pressure, illuminance, wind speed, wind direction, rain total) | Expected to work | Works |
| Weather sensor names, units and Home Assistant entities for `w`, `d`, `r`, `k`, `l`, `g` | Not defined | Defined (commit `8df436f`) |
| Clock: hourly time beacon to the node (`T` packet) | Not sent | Sent (`64ad1d3`) |
| Clock: DST offset applied to the beacon | DST month off by one | Fixed (`c0e7266`) |
| Rain 24 h and 72 h (need a synced clock) | Stay 0 | Work once the beacon arrives |
| Rain reset switch in Home Assistant (output `y`, number 10) | Not available | Available (`68b683d`) |
| Rain reset state reported back by the node (`O` packet) | Ignored | Shown in Home Assistant (`68b683d`) |
| Rain reset command from Home Assistant to the node (`I` packet) | Not sent | Sent (`68b683d`, `ohs_th_mqtt_sub.h`) |
| Node group and name kept after a node reboot (gateway sends `R` back) | Not done | Done (`8df436f`) |

The upstream gateway has no `T` beacon sender, no `O` handler and no `I` command path,
so on upstream the clock never syncs and the rain reset switch does nothing.

This table is from reading the code. It has not been tested against the upstream gateway.

Sensors and functions sent to the gateway:

| Element | Function | Source |
|---|---|---|
| 0 | Temperature (°C) | station register 505 (0.1 °C) |
| 1 | Humidity (%) | station register 504 (0.1 %RH) |
| 2 | Pressure (hPa) | station register 509 |
| 3 | Illuminance (lux) | station register 512 (lux / 100, sent as lux) |
| 4 | Wind speed (m/s) | station register 500 (0.1 m/s) |
| 5 | Wind direction (°) | station register 503 |
| 6 | Rain total (mm) | station register 513 (0.1 mm), running total |
| 7 | Rain 24 h (mm) | calculated on the node from hourly buckets |
| 8 | Rain 72 h (mm) | calculated on the node from hourly buckets |
| 9 | Signal strength (dBm) | RSSI of the gateway's last ACK |
| 10 | Rain reset (output) | the gateway switch turns it on; the node writes the reset |

Rain 24 h and 72 h are rolling totals. They are only counted while the clock is
synced (see Time below).

## Hardware

- STM32 Radio Node Mini V1.0 (STM32F103C8T6), RFM69HCW 868 MHz module.
- Radio: SPI1 (PA4 NSS, PA5 SCK, PA6 MISO, PA7 MOSI), IRQ on PA3.
- Console (debug output): USART1 on PA9 (TX) and PA10 (RX), 115200 8N1.
- Weather station (Modbus RTU, 4800 8N1, slave 1): USART3 on PB10 (TX) and PB11 (RX).
- Status LED on PC13.

## Radio addressing

| Item | Value |
|---|---|
| Node address | 10 (`NODE_ID`) |
| Gateway address | 1 (`GATEWAY_ID`) |
| Network ID | 100 (`NETWORK_ID`) |
| Frequency | 868 MHz |
| Encryption | AES, key from `secrets.h` (see below) |

The gateway lists this node as address 25 (`senderId + RADIO_UNIT_OFFSET`).

Packets sent by the node: `R` (register records, at start-up and on request), `C` (ping,
every radio cycle), `S` (sensor values, 6 bytes each), `O` (output state, every cycle).
The gateway sends back `T` (time beacon, every hour) and `I` (output command, for the
rain reset).

## Time

The node has no time source of its own. It sets its STM32 hardware RTC (LSE crystal)
from the gateway's `T` beacon and reads the time from the RTC. The RTC keeps counting
between beacons. After a reboot the time is unknown until the first beacon arrives
(up to one hour).

The beacon carries the gateway's local time (its timezone offset is added). This is a
known, accepted choice: node times are shown as local time, so they are not UTC.

## Building

Needs `arm-none-eabi-gcc` and a checkout of
[vysocan/ChibiOS_21.11.x](https://github.com/vysocan/ChibiOS_21.11.x), which
contains the `OHS_STM32_F103_MINI` board files.

```bash
make CHIBIOS=/path/to/ChibiOS_21.11.x
```

## Flashing

Flash `build/ch.bin` to `0x08000000` with an ST-Link:

```bash
st-flash --connect-under-reset write build/ch.bin 0x08000000
```

## Encryption key

The radio key is not stored in this repo. Create `secrets.h` from the example:

```bash
cp secrets.h.example secrets.h
# then edit RADIO_KEY to match the gateway's radio key (16 characters)
```

`secrets.h` is git-ignored. Without it the build compiles but the radio is not encrypted,
and a warning is printed to the console.

## Debug output

The console prints in groups. Each group is a switch in `config.h`; set it to 1 to see
its lines, 0 to hide them.

| Switch | Default | Shows |
|---|---|---|
| `DBG_BOOT` | 1 | Start-up banner, AES state, settings saved/restored, flash errors |
| `DBG_CONF` | 1 | Register records received from the gateway, `conf sent` |
| `DBG_RADIO` | 0 | Every received packet, `ping acked` / `NO ACK` |
| `DBG_STATION` | 0 | Station read failures, full register dump each radio cycle |
| `DBG_VALUES` | 0 | One line per radio cycle: all values, sent ok / NO ACK, rain totals, RSSI |
| `DBG_CLOCK` | 1 | Gateway time beacon (`clock: gateway time …`), `node time` once a minute |
| `DBG_RAIN` | 1 | Rain reset result |

The output-state packets and the gateway's control messages have no line of their own;
check them in Home Assistant.

## Layout

- `main.c` – application: radio, station polling, rain reset, debug output.
- `config.h` – addresses, network, station mapping, timing and debug switches.
- `source/clock.*` – clock from the gateway beacon, kept in the hardware RTC.
- `source/modbus.*` – Modbus RTU master for the weather station.
- `source/rain.*` – hourly rain buckets and the 24 h / 72 h totals.
- `source/rfm69*.{c,h}` – RFM69 driver, copied from the OHS fingerprint node.
- `cfg/` – ChibiOS HAL/RT configuration, copied from the OHS fingerprint node.
- `uart_test/` – small USART test program.
