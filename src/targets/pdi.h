/*
  pdi.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Bit-banged XMEGA PDI physical layer on the shield XPROG adapter logical
  pins (XPROG_PIN_CLK/DATA/VCC/GND). Compiled on both frontends.
  VCC (logical pin 1) is kept high-impedance (input); the XMEGA target must
  be powered externally at 3.3 V (see docs/hardware/xprog_adapter.md).
*/

#pragma once

#include <stdint.h>

struct Session;

// Physical PDI enable sequence (LUFA/AN127): GND low, VCC input, CLK high +
// DATA output low 100 us, DATA high 20 us, two IDLE frames (24 high clocks),
// then DATA input pull-up (RX). Clock idle low; data changes on falling edge
// and is sampled on rising edge, half-bit delay Session::xprogPdiBitUs
// (default 1 us).
void pdiEnablePhysical(Session& s);

// Safe idle after LEAVE or failed ENTER: DATA/CLK/VCC inputs; GND stays as
// set (driven low by pdiEnablePhysical until the next setup).
void pdiDisablePins(Session& s);

// Send one 12-bit PDI frame (start 0, 8 data LSB-first, even parity, stop1/2
// high). Inserts one leading IDLE high bit for RX->TX turnaround; DATA is an
// output and is left driving high after the frame.
void pdiSendByte(Session& s, uint8_t b);

// Receive one 12-bit PDI frame after switching DATA to input pull-up. Scans
// up to 256 clock slots for the low start bit (guard bits + latency), then
// validates parity and both stop bits. Returns XPRG_ERR_OK / TIMEOUT / FAILED.
uint8_t pdiReceiveByte(Session& s, uint8_t& out);
