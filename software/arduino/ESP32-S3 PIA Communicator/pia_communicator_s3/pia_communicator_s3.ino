/*
 * RC6502 Apple 1 Replica - PIA Communicator for ESP32-S3
 * =====================================================
 *
 * Drop-in replacement for the Arduino Nano on the RC6502 Apple 1 SBC (J2).
 * Port of "PIA Communicator/pia_communicator.ino" (Nano version).
 *
 * What it does
 *   - Terminal on the native USB port (USB CDC, 115200 8N1 nominal; the
 *     baud rate is ignored on native USB).
 *   - Keys from the terminal -> MCP23S17 port B -> PIA port A (KBD),
 *     with a strobe on CA1 and handshake on CA2.
 *   - Characters the 6502 writes to PIA port B (DSP) -> MCP23S17 port A
 *     -> terminal, handshake on PB7 (DA) and CB1 (RDA).
 *
 * Differences from the Nano sketch
 *   1. Display handshake is acknowledged immediately (microseconds) instead
 *      of 12 ms later. DA (PB7) is AC-coupled through C12 (10 nF), so the
 *      old 12 ms window relied on charge held on that cap. If the 6502
 *      read PB7 low early, it wrote the next char before the ack and one
 *      character was lost. A GPIO interrupt on DA's rising edge now flags
 *      each new character.
 *   2. Real back-pressure: the ack is held while the USB transmit buffer is
 *      full (up to TX_HOLD_TIMEOUT_MS), so the 6502 waits instead of the
 *      character being dropped.
 *   3. Native USB: opening the serial port does not reset the ESP32-S3,
 *      so the MCP23S17 is not reset either.
 *   4. MCP23S17 reset is driven by MCP_RESET_PIN and held low until SPI is
 *      configured, so port B never drives random keys into the PIA.
 *   5. Optional DISPLAY_CPS throttle for authentic Apple-1 speed (60 cps).
 *   6. Backspace / Delete are mapped to '_' (the Apple-1 rubout character).
 *
 * All S3 outputs reach the 5 V parts through a 74AHCT541 (or 74HCT541)
 * buffer, and all 5 V inputs come in through a 74LVC245 / CD74HC4050 at
 * 3.3 V. Never connect the S3 directly to the SBC. See WIRING.md.
 *
 * Board: ESP32-S3-DevKitC-1 N16R8 (or WROOM-1-N16R8 module).
 * GPIO choice avoids strapping pins (0, 3, 45, 46), native USB (19, 20),
 * flash (26-32) and octal PSRAM (33-37).
 */

#include <Arduino.h>
#include <SPI.h>

// ===========================================================================
// Pin assignments (ESP32-S3 GPIO numbers)
// ===========================================================================

// SPI to MCP23S17 (U9) - FSPI default pins on the S3
const int SPI_CS_PIN    = 10;  // -> AHCT541 -> J2.13 (Nano D10)  U9 /CS
const int SPI_MOSI_PIN  = 11;  // -> AHCT541 -> J2.14 (Nano D11)  U9 SI
const int SPI_SCK_PIN   = 12;  // -> AHCT541 -> J2.16 (Nano D13)  U9 SCK
const int SPI_MISO_PIN  = 13;  // <- LVC245  <- J2.15 (Nano D12)  U9 SO

// PIA handshake lines
const int KBD_STROBE_PIN = 4;  // -> AHCT541 -> J2.7 (Nano D4)  PIA CA1
const int KBD_READY_PIN  = 5;  // <- LVC245  <- J2.5 (Nano D2)  PIA CA2
const int VIDEO_DA_PIN   = 6;  // <- LVC245  <- J2.6 (Nano D3)  PIA PB7 (+clamp)
const int VIDEO_RDA_PIN  = 7;  // -> AHCT541 -> J2.8 (Nano D5)  PIA CB1

// MCP23S17 hardware reset
const int MCP_RESET_PIN  = 8;  // -> AHCT541 -> J2.28 (Nano RESET) U9 /RESET

// Optional 1 MHz PHI0 clock (only when X1 is disabled with JP1 OSC_EN off)
const int CLOCK_PIN      = 9;  // -> AHCT541 -> jumper -> J2.9 (Nano D6)

// ===========================================================================
// Settings
// ===========================================================================

const uint32_t SERIAL_BAUD        = 115200;   // ignored on native USB CDC
const uint32_t SPI_CLOCK_HZ       = 4000000;  // MCP23S17 max is 10 MHz; 4 MHz
                                              // leaves margin for the buffers
                                              // and breadboard wiring
const uint8_t  MCP_ADDRESS        = 0;        // U9 A0-A2 tied to GND

const bool     ENABLE_CLOCK_OUTPUT = false;   // true ONLY if X1 is disabled
const uint32_t CLOCK_FREQ_HZ      = 1000000;  // 1 MHz like the Apple-1

// Keyboard handshake
const bool     KBD_HANDSHAKE      = true;     // wait on CA2 (stock: true)
const uint32_t KBD_TIMEOUT_US     = 23000;    // per wait (stock: ~23 ms)
const bool     MAP_BACKSPACE      = true;     // BS / DEL -> '_' (rubout)

// Display handshake
const uint32_t DISPLAY_CPS        = 0;        // 0 = full speed, 60 = Apple-1
const uint32_t RDA_PULSE_US       = 2;        // RDA low time before the
                                              // rising (ack) edge on CB1
const uint32_t TX_HOLD_TIMEOUT_MS = 250;      // max time to hold the ack while
                                              // the USB TX buffer is full
const uint32_t DA_FALLBACK_MS     = 50;       // service DA if it has sat high
                                              // this long with no edge seen
const bool     CR_TO_CRLF         = true;     // send CR as CR+LF to terminal

// USB buffers
const size_t   USB_RX_BUFFER      = 4096;     // room for pasted programs
const size_t   USB_TX_BUFFER      = 1024;

const int      DEBUG              = 0;        // 0 off, 1 startup status

// ===========================================================================
// MCP23S17 registers (IOCON.BANK = 0, the power-on default)
// ===========================================================================

const uint8_t MCP_IODIRA = 0x00;
const uint8_t MCP_IODIRB = 0x01;
const uint8_t MCP_IOCON  = 0x0A;
const uint8_t MCP_GPPUA  = 0x0C;
const uint8_t MCP_GPIOA  = 0x12;
const uint8_t MCP_OLATB  = 0x15;

// U9 port A = PIA PB0-PB6 (display data), GPA7 not connected
// U9 port B = PIA PA0-PA7 (keyboard data)

// ===========================================================================
// State
// ===========================================================================

SPISettings mcpSpi(SPI_CLOCK_HZ, MSBFIRST, SPI_MODE0);

volatile bool daEdge = false;      // set by the DA rising-edge interrupt
uint32_t daHighSinceMs = 0;        // for the no-edge fallback
bool     daWasHigh = false;
bool     fallbackUsed = false;     // fallback fires once per DA-high period

bool     pendingValid = false;     // a char read from the PIA, not yet acked
char     pendingChar = 0;
uint32_t pendingSinceMs = 0;
uint32_t lastAckUs = 0;            // for the DISPLAY_CPS throttle

// Forward declarations (so the sketch builds the same in Arduino IDE and
// PlatformIO without relying on auto-generated prototypes)
void startClock();
void serviceDisplay();

// ===========================================================================
// Interrupt: DA (PB7) rising edge = the 6502 wrote a character
// Keep it tiny: no SPI or Serial in here.
// ===========================================================================

void IRAM_ATTR onDisplayAvailable() {
  daEdge = true;
}

// ===========================================================================
// MCP23S17 access
// ===========================================================================

void mcpWrite(uint8_t reg, uint8_t value) {
  SPI.beginTransaction(mcpSpi);
  digitalWrite(SPI_CS_PIN, LOW);
  SPI.transfer(0x40 | (MCP_ADDRESS << 1));      // opcode, write
  SPI.transfer(reg);
  SPI.transfer(value);
  digitalWrite(SPI_CS_PIN, HIGH);
  SPI.endTransaction();
}

uint8_t mcpRead(uint8_t reg) {
  SPI.beginTransaction(mcpSpi);
  digitalWrite(SPI_CS_PIN, LOW);
  SPI.transfer(0x41 | (MCP_ADDRESS << 1));      // opcode, read
  SPI.transfer(reg);
  uint8_t value = SPI.transfer(0x00);
  digitalWrite(SPI_CS_PIN, HIGH);
  SPI.endTransaction();
  return value;
}

void configureBridge() {
  // Hold U9 in reset while SPI comes up, then release it.
  digitalWrite(MCP_RESET_PIN, LOW);
  delay(2);
  digitalWrite(MCP_RESET_PIN, HIGH);
  delay(2);

  mcpWrite(MCP_IOCON, 0x00);   // BANK=0, sequential, no HAEN (addr 0)
  mcpWrite(MCP_IODIRA, 0xFF);  // port A: display data in
  mcpWrite(MCP_GPPUA, 0x80);   // pull-up on unused GPA7 (as stock sketch)
  mcpWrite(MCP_OLATB, 0x00);   // keyboard data low before enabling outputs
  mcpWrite(MCP_IODIRB, 0x00);  // port B: keyboard data out
}

// ===========================================================================
// Setup
// ===========================================================================

void configurePins() {
  // Outputs first, in their idle states
  pinMode(SPI_CS_PIN, OUTPUT);     digitalWrite(SPI_CS_PIN, HIGH);
  pinMode(KBD_STROBE_PIN, OUTPUT); digitalWrite(KBD_STROBE_PIN, LOW);
  pinMode(VIDEO_RDA_PIN, OUTPUT);  digitalWrite(VIDEO_RDA_PIN, HIGH);
  pinMode(MCP_RESET_PIN, OUTPUT);  digitalWrite(MCP_RESET_PIN, LOW);

  // Inputs come from the 3.3 V side of the input buffer, always driven
  pinMode(KBD_READY_PIN, INPUT);
  pinMode(VIDEO_DA_PIN, INPUT);

  if (ENABLE_CLOCK_OUTPUT) startClock();
}

void startClock() {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(CLOCK_PIN, CLOCK_FREQ_HZ, 1);   // 1-bit resolution
  ledcWrite(CLOCK_PIN, 1);                   // 50 % duty
#else
  ledcSetup(0, CLOCK_FREQ_HZ, 1);
  ledcAttachPin(CLOCK_PIN, 0);
  ledcWrite(0, 1);
#endif
}

void setup() {
  configurePins();                 // U9 held in reset from here

  Serial.setRxBufferSize(USB_RX_BUFFER);
  Serial.setTxBufferSize(USB_TX_BUFFER);
  Serial.begin(SERIAL_BAUD);
#if ARDUINO_USB_MODE   // HWCDC: don't block when no terminal is open
  Serial.setTxTimeoutMs(0);
#endif

  SPI.begin(SPI_SCK_PIN, SPI_MISO_PIN, SPI_MOSI_PIN, -1);  // CS by hand
  configureBridge();

  attachInterrupt(digitalPinToInterrupt(VIDEO_DA_PIN), onDisplayAvailable, RISING);

  // If the 6502 wrote a char before we were ready, DA is already high and
  // no edge will come. The DA_FALLBACK_MS check in serviceDisplay() picks
  // it up.

  Serial.println("RC6502 Apple 1 Replica (ESP32-S3)");
  if (DEBUG >= 1) {
    Serial.printf("Video DA: %d\r\n", digitalRead(VIDEO_DA_PIN));
    Serial.printf("Video D0-D6: 0x%02X\r\n", mcpRead(MCP_GPIOA) & 0x7F);
    Serial.printf("Keyboard RDY: %d\r\n", digitalRead(KBD_READY_PIN));
  }
}

// ===========================================================================
// Display path: PIA port B -> terminal
// ===========================================================================

// Pulse RDA (CB1) low then high. The rising edge sets CB2 high in the PIA,
// which (via U7A and C12) pulls DA/PB7 low: "display ready".
void ackDisplay() {
  digitalWrite(VIDEO_RDA_PIN, LOW);
  delayMicroseconds(RDA_PULSE_US);
  digitalWrite(VIDEO_RDA_PIN, HIGH);
  lastAckUs = micros();
}

// True if a character can go to the terminal right now without blocking.
bool usbCanWrite(size_t n) {
  if (!Serial) return true;                 // no host: write is discarded
  return Serial.availableForWrite() >= (int)n;
}

void sendToTerminal(char c) {
  if (c == '\r' && CR_TO_CRLF) Serial.write("\r\n", 2);
  else Serial.write((uint8_t)c);
}

// Called often from loop() and from inside the keyboard waits.
void serviceDisplay() {
  uint32_t nowMs = millis();

  // 1. Catch a new character: on the DA edge, or (fallback) if DA has
  //    sat high with no edge for DA_FALLBACK_MS.
  bool daHigh = digitalRead(VIDEO_DA_PIN) == HIGH;
  if (daHigh && !daWasHigh) daHighSinceMs = nowMs;
  if (!daHigh) fallbackUsed = false;
  daWasHigh = daHigh;

  bool newChar = false;
  if (daEdge) {
    daEdge = false;
    newChar = true;
  } else if (daHigh && !pendingValid && !fallbackUsed &&
             nowMs - daHighSinceMs >= DA_FALLBACK_MS) {
    newChar = true;              // missed edge, or DA high at power-up
    fallbackUsed = true;
  }

  if (newChar && !pendingValid) {
    pendingChar = mcpRead(MCP_GPIOA) & 0x7F;  // PB0-PB6
    pendingValid = true;
    pendingSinceMs = nowMs;
    daHighSinceMs = nowMs;
  }

  if (!pendingValid) return;

  // 2. Optional Apple-1 speed throttle
  if (DISPLAY_CPS > 0 && micros() - lastAckUs < 1000000UL / DISPLAY_CPS) return;

  // 3. Back-pressure: hold the ack while USB is full, but not forever,
  //    so the 6502 never hangs if the terminal stops reading.
  size_t need = (pendingChar == '\r' && CR_TO_CRLF) ? 2 : 1;
  bool canWrite = usbCanWrite(need);
  if (!canWrite && nowMs - pendingSinceMs < TX_HOLD_TIMEOUT_MS) return;

  if (canWrite && Serial) sendToTerminal(pendingChar);
  pendingValid = false;
  ackDisplay();
}

// ===========================================================================
// Keyboard path: terminal -> PIA port A
// ===========================================================================

int mapToAscii(int c) {
  if (MAP_BACKSPACE && (c == 0x08 || c == 0x7F)) c = '_';  // Apple-1 rubout
  if (c >= 'a' && c <= 'z') c -= 32;                       // to UPPERCASE
  return c;
}

// Wait until KBD_READY (CA2) reaches 'level', keeping the display serviced.
// Returns false on timeout.
bool waitKbdReady(int level) {
  uint32_t start = micros();
  while (digitalRead(KBD_READY_PIN) != level) {
    serviceDisplay();
    if (micros() - start >= KBD_TIMEOUT_US) return false;
  }
  return true;
}

void piaSend(int c) {
  digitalWrite(KBD_STROBE_PIN, LOW);           // make sure strobe is off
  c = mapToAscii(c);
  if (c >= 96) return;                         // Apple-1 has no lowercase etc.

  mcpWrite(MCP_OLATB, (uint8_t)(c | 0x80));    // bit 7 set, as Apple-1 KBD
  digitalWrite(KBD_STROBE_PIN, HIGH);          // CA1 rising edge

  if (KBD_HANDSHAKE) {
    waitKbdReady(HIGH);                        // PIA saw the strobe
    digitalWrite(KBD_STROBE_PIN, LOW);
    waitKbdReady(LOW);                         // 6502 has read the key
  } else {
    uint32_t start = micros();
    while (micros() - start < KBD_TIMEOUT_US) serviceDisplay();
    digitalWrite(KBD_STROBE_PIN, LOW);
  }
}

void serviceKeyboard() {
  if (Serial.available() > 0) piaSend(Serial.read());
}

// ===========================================================================
// Main loop
// ===========================================================================

void loop() {
  serviceDisplay();
  serviceKeyboard();
}
