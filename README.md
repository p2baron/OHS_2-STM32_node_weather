# OHS weather station node (STM32 Radio Node Mini)

ChibiOS firmware for an OHS weather station node. It reads a Halisense UWS-SDTHAIR
weather station over RS485 (Modbus RTU) and sends the readings over RFM69 (868 MHz)
to the OHS gateway, which forwards them to Home Assistant.

Current state: **radio-only test build**. It registers a test sensor with the gateway,
answers registration requests, and sends a ping and an uptime value every 30 s.
The RS485 reader and the temperature/humidity sensor are not added yet.

Design decisions are in the OHS project planning notes (`docs/PLANNING.md`).

## Hardware

- STM32 Radio Node Mini V1.0 (STM32F103C8T6), RFM69HCW 868 MHz module.
- Radio: SPI1 (PA4 NSS, PA5 SCK, PA6 MISO, PA7 MOSI), IRQ on PA3.
- Console: USART2 on PA2 (TX), 115200 baud.

## Radio addressing

| Item | Value |
|---|---|
| Node address | 10 (`NODE_ID`) |
| Gateway address | 1 (`GATEWAY_ID`) |
| Network ID | 100 (`NETWORK_ID`) |
| Frequency | 868 MHz |
| Encryption | AES, key from `secrets.h` (see below) |

The gateway lists this node as address 25 (`senderId + RADIO_UNIT_OFFSET`).

## Building

Needs `arm-none-eabi-gcc` and a checkout of
[vysocan/ChibiOS_21.11.x](https://github.com/vysocan/ChibiOS_21.11.x), which
contains the `OHS_STM32_F103_MINI` board files.

```bash
make CHIBIOS=/path/to/ChibiOS_21.11.x
```

Flash `build/ch.bin` to `0x08000000` with an ST-Link:

```bash
st-flash write build/ch.bin 0x08000000
```

## Encryption key

The gateway key is not stored in this repo. Create `secrets.h` from the example:

```bash
cp secrets.h.example secrets.h
# then edit RADIO_KEY to match the gateway's radio key (16 characters)
```

`secrets.h` is git-ignored. Without it the build compiles but the radio is not encrypted,
and a warning is printed to the console.

## Layout

- `main.c` – application: radio setup, registration, test values.
- `config.h` – addresses, network, registration and timing constants.
- `source/rfm69*.{c,h}` – RFM69 driver, copied from the OHS fingerprint node.
- `cfg/` – ChibiOS HAL/RT configuration, copied from the OHS fingerprint node.
