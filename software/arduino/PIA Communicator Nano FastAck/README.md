# PIA Communicator: Nano fast-ack variant

Same Nano, same wiring, same MCP23S17 library as the stock `PIA Communicator`. Only the display (6502 → terminal) handshake changes. The stock sketch is untouched.

## Why

The stock `serial_transmit()` reads the character, drops RDA, waits `delay(12)`, prints, and only raises RDA (the ack on CB1) on the next loop pass. That caps output at about 80 chars/s. During those 12 ms the "busy" level on PB7 is held only by charge on the AC-coupling cap C12. If PB7 reads low too early, the 6502 writes the next character before the ack and one character is lost. This is the suspected cause of the ~1 in 2000 dropped characters on dumps and LIST.

This variant:

1. D3 (DA, INT1) rising edge sets a flag in an interrupt.
2. The loop reads U9 port A, sends the character to `Serial` (this blocks only when the 64-byte TX buffer is full, so the 6502 waits instead of losing data).
3. RDA is pulsed low for 2 µs and back high straight away, so the ack happens microseconds after the character was written.
4. If DA sits high for 50 ms with no edge seen (for example a character written before the Nano finished booting), it is serviced once anyway.

## Test

1. Flash it (below), then run the same test that showed drops (memory dump or LIST of a long program) a few times.
2. No drops in ~20 000+ characters = cause confirmed.
3. To go back: flash the stock `PIA Communicator` sketch or your backup.

Output will also be much faster than before (limited by 115200 baud, about 11 000 chars/s, instead of ~80 chars/s).

## Build

**PlatformIO** (VS Code): open this folder, build env `nanoatmega328` (or `nanoatmega328_oldboot` for clones with the old bootloader), upload.

**Arduino IDE**: open `pia_communicator_fastack/pia_communicator_fastack.ino`. Needs the MCP23S17 library: copy `../PIA Communicator/lib/MCP23S17` into `~/Documents/Arduino/libraries/` if it is not installed already. Board: Arduino Nano, Processor: ATmega328P (or "Old Bootloader" for most clones).
