# PIA Communicator: Nano fast-ack variant

Same Nano, same wiring, same MCP23S17 library as the stock `PIA Communicator`. Only the display (6502 → terminal) handshake changes. The stock sketch is untouched.

## Why

The stock `serial_transmit()` reads the character, drops RDA, waits `delay(12)`, prints, and only raises RDA (the ack on CB1) on the next loop pass. That caps output at about 80 chars/s. During those 12 ms the "busy" level on PB7 is held only by charge on the AC-coupling cap C12. If PB7 reads low too early, the 6502 writes the next character before the ack and one character is lost. This is the suspected cause of the ~1 in 2000 dropped characters on dumps and LIST.

This variant:

1. D3 (DA, INT1) rising edge sets a flag in an interrupt.
2. The loop reads U9 port A, sends the character to `Serial` (this blocks only when the 64-byte TX buffer is full, so the 6502 waits instead of losing data).
3. RDA is pulsed low for 2 µs and back high straight away, so the ack happens microseconds after the character was written.
4. If DA sits high for 50 ms with no edge seen (for example a character written before the Nano finished booting), it is serviced once anyway.

## v2: diagnostics and DA latch

FastAck alone cut drops from ~1 in 2000 to ~1 in 3700 (29,808 chars tested) and raised output from ~80 to ~8100 chars/s. The remaining drops are single missing characters mid-line, which means the 6502 saw PB7 low before the Nano acked. Suspect: the busy level on PB7 is only charge on C12.

- `DIAG 1` (default): press **Ctrl-T** in the terminal to print and reset counters (`edges`, `chars`, `multi`, `fallback`, `early`, `maxlat`). Ctrl-T is not passed to the 6502. `early` > 0 means PB7 was already low before the ack (the C12 theory). Note the AVR reads "high" above ~3 V while the 6821 reads "high" above 2.0 V, so a slow droop may cause drops before `early` counts it.
- `DA_LATCH 1`: the interrupt drives D3 high, so PB7 is held busy by the Nano, not by C12. After the ack, D3 drives PB7 low for ~1 µs, then goes back to input to catch the next write. If drops go to zero with `DA_LATCH 1`, C12 is confirmed as the cause and this is a firmware-only fix. Build with `-DDA_LATCH=1` (arduino-cli `--build-property build.extra_flags=-DDA_LATCH=1`) or edit the define.

Test plan: run the dump test with `DA_LATCH 0` and press Ctrl-T at the end, then again with `DA_LATCH 1`.

## Test

1. Flash it (below), then run the same test that showed drops (memory dump or LIST of a long program) a few times.
2. No drops in ~20 000+ characters = cause confirmed.
3. To go back: flash the stock `PIA Communicator` sketch or your backup.

Output will also be much faster than before (limited by 115200 baud, about 11 000 chars/s, instead of ~80 chars/s).

## Build

**PlatformIO** (VS Code): open this folder, build env `nanoatmega328` (or `nanoatmega328_oldboot` for clones with the old bootloader), upload.

**Arduino IDE**: open `pia_communicator_fastack/pia_communicator_fastack.ino`. Needs the MCP23S17 library: copy `../PIA Communicator/lib/MCP23S17` into `~/Documents/Arduino/libraries/` if it is not installed already. Board: Arduino Nano, Processor: ATmega328P (or "Old Bootloader" for most clones).
