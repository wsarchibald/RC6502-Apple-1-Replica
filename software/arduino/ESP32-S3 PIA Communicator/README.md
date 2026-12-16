# PIA Communicator for ESP32-S3

ESP32-S3 replacement for the Arduino Nano in J2 on the RC6502 Apple 1 SBC. Port of `../PIA Communicator` (the stock Nano sketch is not changed).

- Wiring for the breadboard test: [WIRING.md](WIRING.md)
- Firmware: `pia_communicator_s3/pia_communicator_s3.ino`

## Changes from the Nano sketch

| | Nano (stock) | ESP32-S3 |
|---|---|---|
| Terminal | CH340 USB-serial, 115200 8N1 | native USB CDC (baud ignored) |
| Opening the port | resets Nano and U9 | no reset |
| Display ack | `delay(12)`, ack on next loop (~80 chars/s) | DA interrupt, ack within microseconds |
| Terminal buffer full | char may be lost | ack held (up to 250 ms), 6502 waits |
| U9 reset at power-up | Nano RESET pin | GPIO8, held low until SPI is set up |
| Backspace / Delete | dropped | sent as `_` (Apple-1 rubout) |
| CR to terminal | CR LF CR | CR LF |
| Apple-1 speed option | no | `DISPLAY_CPS = 60` |

All pins and settings are named constants at the top of the sketch.

## Build: Arduino IDE

Board package: esp32 by Espressif, 3.x (compile-tested with 3.3.13 and 2.0.9).

| Tools menu | Setting |
|---|---|
| Board | ESP32S3 Dev Module |
| USB CDC On Boot | Enabled |
| USB Mode | Hardware CDC and JTAG |
| Flash Size | 16MB (128Mb) |
| PSRAM | OPI PSRAM |
| Partition Scheme | 16M Flash (3MB APP/9.9MB FATFS) |
| Upload Mode | UART0 / Hardware CDC |
| Port | `/dev/cu.usbmodem…` (DevKit **USB** port) |

## Build: PlatformIO (VS Code)

Open this folder. `platformio.ini` uses the pioarduino platform (Arduino core 3.x), env `esp32s3_n16r8`:

```ini
[env:esp32s3_n16r8]
platform = https://github.com/pioarduino/platform-espressif32/releases/download/stable/platform-espressif32.zip
board = esp32-s3-devkitc-1
framework = arduino
board_build.arduino.memory_type = qio_opi
board_upload.flash_size = 16MB
build_flags = -DARDUINO_USB_MODE=1 -DARDUINO_USB_CDC_ON_BOOT=1 -DBOARD_HAS_PSRAM
```

## Loader script

Change the port in `rc6502_load.py` from `/dev/cu.usbserial-2140` to the DevKit's `/dev/cu.usbmodem…` port. The Esc nudge is no longer needed, because opening the port no longer resets anything, but it does no harm.

## Settings worth knowing

| Constant | Default | Use |
|---|---|---|
| `SPI_CLOCK_HZ` | 4 MHz | drop to 1 MHz on a long breadboard run |
| `DISPLAY_CPS` | 0 | 60 for authentic Apple-1 output speed |
| `TX_HOLD_TIMEOUT_MS` | 250 | how long the 6502 waits on a full USB buffer before the char is dropped |
| `ENABLE_CLOCK_OUTPUT` | false | 1 MHz PHI0 on GPIO9. **Only** with X1 disabled (JP1 off) |
| `KBD_TIMEOUT_US` | 23000 | keyboard handshake timeout, same as stock |
| `DEBUG` | 0 | 1 prints DA, port A and KBD_READY at start-up |
