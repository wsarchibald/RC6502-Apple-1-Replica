# ESP32-S3 breadboard wiring (replaces the Nano in J2)

Breadboard test rig for `pia_communicator_s3`. Same GPIO map as the planned plug-in adapter PCB, so the firmware does not change later.

## Why buffers are needed

- U9 (MCP23S17) runs at 5 V. Its /CS, SCK, SI and /RESET inputs need **VIH = 0.8 × VDD = 4.0 V**. 3.3 V from the S3 is out of spec.
- The SBC outputs (U9 SO, PIA CA2, DA) swing to 5 V. S3 GPIOs are **not** 5 V tolerant.
- So: S3 → SBC through a **74AHCT541 at 5 V** (TTL inputs, VIH 2.0 V, accept 3.3 V; outputs swing 0–5 V). SBC → S3 through a **CD74HC4050 at 3.3 V** (inputs tolerate more than VCC, outputs 0–3.3 V). Both have fixed direction. Do not use BSS138/TXS0108E auto-direction shifters on these edges.
- DA (PB7) is fed from the PIA through a 10 nF series cap (C12). Nothing DC-drives it. On the Nano, the AVR input clamp diodes kept it in the 0–5 V range. The HC4050 input has no clamp to VCC, so two small Schottky diodes do that job.

## Parts (breadboard)

| Qty | Part | Package | Notes |
|---|---|---|---|
| 1 | ESP32-S3-DevKitC-1 N16R8 | module | use the port marked **USB** (native), not UART |
| 1 | SN74AHCT541N | DIP-20 | S3 → SBC. SN74HCT541N also works |
| 1 | CD74HC4050E | DIP-16 | SBC → S3 |
| 2 | BAT85 (or BAT43) Schottky | DO-35 | DA clamp. Avoid 1N5819: its leakage (µA range) drains C12 |
| 2 | 100 nF ceramic | | one per IC, at the VCC pin |
| 4 | 10 kΩ | | pull resistors on the S3 side |
| ~20 | male-to-female and male-to-male jumpers | | female ends into the J2 Nano sockets |

PCB versions (adapter board, LCSC): SN74AHCT541PWR C50989, SN74LVC245APWR C7848 (replaces the HC4050 on the PCB), BAT54S C171786, 10k 0603 C25804, 100 nF 0603 C14663. See the design study for the full list.

## Before you start

1. **Remove the Nano** from J2.
2. **Fit J8 USB_POWER** for the test. With no Nano in J2, this just puts SBC VCC (bench 5.0 V) on J2.27, which powers the 74AHCT541. **Do not** connect the DevKit 5V pin to J2.27.
3. Leave **JP1 OSC_EN fitted** (crystal X1 runs the 6502). The S3 clock output is not wired.
4. Common ground: DevKit GND to J2.4 or J2.29.
5. DevKit is powered from the Mac over its USB port. The SBC is powered from the bench supply as usual.

## J2 header reference (Nano pin labels)

J2 pin 1 is the Nano TX pin. Pins 1–15 run down one side, 16–30 back up the other.

| J2 | Nano | Net |
|---|---|---|
| 4, 29 | GND | GND |
| 5 | D2 | KBD_READY (PIA CA2) |
| 6 | D3 | OUT_DA (PIA PB7, via C12) |
| 7 | D4 | KBD_STROBE (PIA CA1) |
| 8 | D5 | OUT_RDA (PIA CB1) |
| 9 | D6 | CLOCK (6502 PHI0), **leave open** |
| 13 | D10 | U9 /CS |
| 14 | D11 | U9 SI (MOSI) |
| 15 | D12 | U9 SO (MISO) |
| 16 | D13 | U9 SCK |
| 27 | +5V | SBC VCC (only with J8 fitted) |
| 28 | RESET | U9 /RESET |
| 1, 2 | TX, RX | backplane serial, **leave open** |

## Outputs: S3 → 74AHCT541 → J2

74AHCT541 power: pin 20 = 5 V (J2.27), pin 10 = GND. Pins 1 and 19 (/OE1, /OE2) = GND. 100 nF from pin 20 to pin 10.

| S3 GPIO | Pull (S3 side) | 541 input | 541 output | J2 | Nano | Signal |
|---|---|---|---|---|---|---|
| 10 | 10k to 3V3 | A1 (2) | Y1 (18) | 13 | D10 | U9 /CS |
| 11 | — | A2 (3) | Y2 (17) | 14 | D11 | MOSI |
| 12 | — | A3 (4) | Y3 (16) | 16 | D13 | SCK |
| 4 | 10k to GND | A4 (5) | Y4 (15) | 7 | D4 | KBD_STROBE |
| 7 | 10k to 3V3 | A5 (6) | Y5 (14) | 8 | D5 | OUT_RDA |
| 8 | 10k to GND | A6 (7) | Y6 (13) | 28 | RESET | U9 /RESET |
| — | — | A7 (8) to GND | Y7 (12) n/c | — | — | spare (CLOCK on GPIO9 later) |
| — | — | A8 (9) to GND | Y8 (11) n/c | — | — | spare |

Why the pulls: the S3 GPIOs float for a few hundred ms at boot. The pulls hold /CS high, STROBE low, RDA high (idle) and U9 in reset until the firmware takes over, so no stray keys reach the PIA.

## Inputs: J2 → CD74HC4050 → S3

CD74HC4050 power: pin 1 = **3V3** (DevKit 3V3 pin), pin 8 = GND. 100 nF from pin 1 to pin 8. Pins 13 and 16 are not connected.

| J2 | Nano | Signal | 4050 input | 4050 output | S3 GPIO |
|---|---|---|---|---|---|
| 15 | D12 | MISO (U9 SO) | 1A (3) | 1Y (2) | 13 |
| 5 | D2 | KBD_READY | 2A (5) | 2Y (4) | 5 |
| 6 | D3 | OUT_DA | 3A (7) | 3Y (6) | 6 |
| — | — | unused | 4A (9), 5A (11), 6A (14) to GND | n/c | — |

**DA clamp** (at the 4050 pin 7 / J2.6 node):

- BAT85 #1: anode to DA node, cathode (band) to 5 V (J2.27).
- BAT85 #2: anode to GND, cathode (band) to DA node.

## Wiring tips

- Keep the four SPI wires short (under 15 cm) and next to a ground wire. The firmware runs SPI at 4 MHz (`SPI_CLOCK_HZ`). Drop it to 1 MHz if reads look wrong on a long breadboard run.
- Check with a meter before first power: no 5 V on any DevKit pin, 3.3 V on 4050 pin 1, 5 V on 541 pin 20.
- Power-up order does not matter: 541 inputs and 4050 inputs both tolerate voltage with their own VCC off.

## First test

1. Flash the firmware (see README.md). Open the serial monitor on the DevKit's native USB port (`/dev/cu.usbmodem…` on the Mac).
2. Power the SBC, press RESET on the SBC. You should see `\` from WozMon.
3. Type `FF00.FF0F` and Enter: you should get a hex dump of WozMon itself.
4. Run the long dump/LIST test that showed drops on the Nano.

If nothing appears, set `DEBUG = 1` in the sketch. It prints DA, port A and KBD_READY at start-up, which shows if the 4050 inputs and SPI are working.
