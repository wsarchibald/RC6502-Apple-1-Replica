/*
 * RC6502 Apple 1 Replica - PIA Communicator, Nano FAST-ACK variant
 *
 * Same as the stock "PIA Communicator" sketch except for the display
 * (6502 -> terminal) handshake:
 *
 *   Stock:  RDA set high at the top of every loop. When DA is high, read the
 *           char, set RDA low, delay(12), print. The ack (RDA rising edge on
 *           CB1) only happens on the NEXT loop, ~12 ms later, so output is
 *           capped at ~80 chars/s and "busy" on PB7 is held only by charge on
 *           the AC-coupling cap C12 for those 12 ms.
 *
 *   Here:   DA (D3) rising edge -> INT1 interrupt sets a flag. The loop reads
 *           the char, sends it to Serial (blocks only if the 64-byte TX
 *           buffer is full = real back-pressure), then pulses RDA low/high
 *           straight away (a few microseconds). No delay(12).
 *
 * v2 additions (2026-12-17), after FastAck alone cut drops only from
 * ~1/2000 to ~1/3700:
 *
 *   DA_LATCH 1: on the DA rising edge the ISR drives D3 HIGH itself, so PB7
 *           reads "busy" from a DC source instead of charge on C12. At the
 *           ack, D3 is driven LOW (ready), RDA is pulsed, then D3 goes back
 *           to input to catch the next write. Tests whether C12 losing the
 *           busy level early is the cause.
 *   DIAG 1: counts handshake events. Press Ctrl-T (STATS_KEY) in the
 *           terminal to print and reset them. Ctrl-T is not sent to the 6502.
 *             edges     DA rising edges seen by the interrupt
 *             chars     characters read and acked
 *             multi     more than one edge before a char was serviced
 *             fallback  chars serviced by the 50 ms no-edge fallback
 *             early     PB7 (D3) already low just before our ack
 *                       (DA_LATCH 0 only: D3 is driven in latch mode)
 *             maxlat    longest edge-to-ack time, microseconds
 *
 * Purpose: confirm whether the ~1 in 2000 dropped characters come from the
 * stock delay(12) handshake. Flash this, run the same dump/LIST test. If the
 * drops are gone, the cause is confirmed. Go back to the stock sketch at any
 * time by flashing "PIA Communicator" (or your backup).
 */

#include <Arduino.h>
#include <MCP23S17.h>
#include <SPI.h>

#define DEBUG 0
#define KBD_INTERRUPT_ENABLE true
#define KBD_SEND_TIMEOUT 23

#define IO_SS 10

#define IO_VIDEO 0
#define IO_VIDEO_D0 0
#define IO_VIDEO_D6 6
#define VIDEO_RDA 5
#define VIDEO_DA 3

#define IO_KBD 1
#define IO_KBD_D0 8
#define IO_KBD_D6 14
#define IO_KBD_DA 15
#define KBD_READY 2
#define KBD_STROBE 4

/* Fast-ack settings */
#define RDA_PULSE_US 2        /* RDA low time before the rising (ack) edge */
#define DA_FALLBACK_MS 50     /* service DA if high this long with no edge */

#ifndef DA_LATCH               /* can be set with -DDA_LATCH=1 */
#define DA_LATCH 0            /* 1 = Nano holds PB7 high until it acks */
#endif
#define DA_RELEASE_US 1       /* latch mode: D3 held low this long after ack.
                                 Keep < 3 us: the 6502 can write the next
                                 char ~6 us after it sees PB7 low, and that
                                 edge is only seen once D3 is an input */
#ifndef DIAG
#define DIAG 1                /* 1 = count handshake events (Ctrl-T prints) */
#endif
#define STATS_KEY 0x14        /* Ctrl-T: print + reset counters, not sent */

/* D3 = AVR PD3 (INT1). Direct port access so the ISR is fast. */
#define DA_BIT _BV(PD3)

volatile bool da_edge = false;           /* set by the DA (INT1) interrupt */
volatile unsigned long da_edge_us = 0;   /* time of the latest edge */
volatile unsigned int da_edge_count = 0; /* edges since last service */

/* Diagnostic counters (DIAG 1) */
unsigned long stat_edges = 0, stat_chars = 0, stat_multi = 0;
unsigned long stat_fallback = 0, stat_early = 0, stat_maxlat = 0;

/* INT1 on D3: the 6502 wrote a character (PB7 / DA went high) */
void da_isr() {
#if DA_LATCH
  PORTD |= DA_BIT;    /* output latch high first ...            */
  DDRD  |= DA_BIT;    /* ... then drive: PB7 held busy by D3    */
#endif
  da_edge = true;
  da_edge_us = micros();
  da_edge_count++;
}

/* Latch mode: release D3 back to a plain input (no pull-up) */
void da_release() {
  DDRD  &= ~DA_BIT;
  PORTD &= ~DA_BIT;
}

MCP23S17 bridge(&SPI, IO_SS, 0);

void setup() {
  Serial.begin(115200);
  configure_pins();
  configure_bridge();
  output_status();
  attachInterrupt(digitalPinToInterrupt(VIDEO_DA), da_isr, RISING);
}

void configure_pins() {
  pinMode(KBD_READY, INPUT);
  pinMode(VIDEO_DA, INPUT);
  pinMode(KBD_STROBE, OUTPUT);
  pinMode(VIDEO_RDA, OUTPUT);
  digitalWrite(VIDEO_RDA, HIGH);   /* idle high, ack = rising edge */
}

void configure_bridge() {
  bridge.begin();

  /* Configure video section */
  for (int i = IO_VIDEO_D0; i <= IO_VIDEO_D6; i++) {
    bridge.pinMode(i, INPUT);
  }
  bridge.pinMode(7, INPUT_PULLUP);

  /* Configure keyboard section */
  for (int i = 8; i <= 15; i++) {
    bridge.pinMode(i, OUTPUT);
  }
}

void output_status() {
  Serial.println("RC6502 Apple 1 Replica");
  
  debug_value("Video DA", digitalRead(VIDEO_DA));
  debug_value("Video D0-D6", bridge.readPort(IO_VIDEO) & 127);
  debug_value("Keyboard RDY", digitalRead(KBD_READY));
}

void debug_value(String description, byte value) {
  debug_value(description, value, 1);
}

void debug_value(String description, byte value, int level) {
  if (DEBUG < level) return;
  Serial.print(description);
  Serial.print(": ");
  print_hex(value);
}

void print_hex(byte value) {
  print_hex(value, true);
}

void print_hex(byte value, bool newline) {
  if (value <= 0xF) {
    Serial.print("0x0");
  } else {
    Serial.print("0x");
  }
  
  if (newline) Serial.println(value, HEX);
  else Serial.print(value, HEX);
}

void serial_receive() {
  if (Serial.available() > 0) {
    int c = Serial.read();
    if (DIAG && c == STATS_KEY) {
      print_stats();
      return;
    }
    debug_value("PIA RX", c, 10);
    pia_send(c);
  }
}

void pia_send(int c) {
  /* Make sure STROBE signal is off */
  digitalWrite(KBD_STROBE, LOW);
  c = map_to_ascii(c);

  /* Output the actual keys as long as it's supported */
  if (c < 96) {
    bridge.writePort(IO_KBD, c | 128);

    digitalWrite(KBD_STROBE, HIGH);
    if (KBD_INTERRUPT_ENABLE) {
      byte timeout;

      /* Wait for KBD_READY (CA2) to go HIGH */
      timeout = KBD_SEND_TIMEOUT;
      while(digitalRead(KBD_READY) != HIGH) {
        delay(1);
        if (timeout == 0) break;
        else timeout--;
      }
      digitalWrite(KBD_STROBE, LOW);

      /* Wait for KBD_READY (CA2) to go LOW */
      timeout = KBD_SEND_TIMEOUT;
      while(digitalRead(KBD_READY) != LOW) {
        delay(1);
        if (timeout == 0) break;
        else timeout--;
      }
    } else {
      delay(KBD_SEND_TIMEOUT);
      digitalWrite(KBD_STROBE, LOW);
    }
  }
}

char map_to_ascii(int c) {
  /* Convert ESC key */
  if (c == 203) {
    c = 27;
  }

  /* Ctrl A-Z */
  if (c > 576 && c < 603) {
    c -= 576;
  }

  /* Convert lowercase keys to UPPERCASE */
  if (c > 96 && c < 123) {
    c -= 32;
  }
  
  return c;
}

void serial_transmit() {
  static unsigned long da_high_since = 0;
  static bool da_was_high = false;
  static bool fallback_used = false;

  bool da_high = digitalRead(VIDEO_DA) == HIGH;
  unsigned long now = millis();
  if (da_high && !da_was_high) da_high_since = now;
  if (!da_high) fallback_used = false;
  da_was_high = da_high;

  bool new_char = false;
  bool by_fallback = false;
  unsigned int edges;
  unsigned long edge_us;
  noInterrupts();
  edges = da_edge_count;
  edge_us = da_edge_us;
  if (da_edge) {
    da_edge = false;
    da_edge_count = 0;
    new_char = true;
  }
  interrupts();

  /* Fallback: DA high with no edge seen (e.g. char written before power-up
     finished). Fires once per DA-high period. */
  if (!new_char && da_high && !fallback_used &&
      now - da_high_since >= DA_FALLBACK_MS) {
    new_char = true;
    by_fallback = true;
    fallback_used = true;
  }

  if (!new_char) return;

  char c = bridge.readPort(IO_VIDEO) & 127;
  debug_value("PIA TX", c, 10);
  send_ascii(c);                  /* blocks only if Serial TX buffer full */

  /* Diagnostics: was PB7 already low (6502 told "ready") before our ack? */
  bool early = !DA_LATCH && digitalRead(VIDEO_DA) == LOW;

  /* Ack now: RDA rising edge -> CB1 -> CB2 high -> DA (PB7) low */
  digitalWrite(VIDEO_RDA, LOW);
  delayMicroseconds(RDA_PULSE_US);
  digitalWrite(VIDEO_RDA, HIGH);

#if DA_LATCH
  /* Only AFTER the ack (CB2 is high again) tell the 6502 "ready" by driving
     PB7 low. Doing it before the ack could let the 6502 write the next
     char while CB2 is still low, and that write would produce no edge.
     Hold low ~1 us (sets C12 to 0 V across), then let go of D3 before the
     6502 can write again. */
  PORTD &= ~DA_BIT;
  delayMicroseconds(DA_RELEASE_US);
  da_release();
#endif

  if (DIAG) {
    unsigned long lat = micros() - edge_us;
    stat_chars++;
    stat_edges += edges;
    if (edges > 1) stat_multi++;
    if (by_fallback) stat_fallback++;
    else if (lat > stat_maxlat) stat_maxlat = lat;
    if (early) stat_early++;
  }
}

void print_stats() {
  Serial.println();
  Serial.print(F("[FastAck DA_LATCH=")); Serial.print(DA_LATCH);
  Serial.print(F(" edges="));    Serial.print(stat_edges);
  Serial.print(F(" chars="));    Serial.print(stat_chars);
  Serial.print(F(" multi="));    Serial.print(stat_multi);
  Serial.print(F(" fallback=")); Serial.print(stat_fallback);
  Serial.print(F(" early="));    Serial.print(stat_early);
  Serial.print(F(" maxlat="));   Serial.print(stat_maxlat);
  Serial.println(F("us]"));
  stat_edges = stat_chars = stat_multi = 0;
  stat_fallback = stat_early = stat_maxlat = 0;
}

void send_ascii(char c) {
  if (DEBUG >= 5) Serial.print("[");
  switch (c) {
    case 0x0d: Serial.println(); /* Replace CR with LF */
    default:
      Serial.print(c);
  }
  if (DEBUG >= 5) Serial.print("]");
}

void loop() {
  serial_receive();
  serial_transmit();
}
