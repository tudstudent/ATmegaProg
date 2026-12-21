/*
  debugwire.cpp
  part of ATmegaProg-fixture

  debugWIRE programming engine for classic AVR devices with the DWEN fuse
  programmed and lock bits clear. See debugwire.h and
  docs/protocol-reference.md.

  Primary references (protocol facts):
    - Microchip ATmega48A/PA/88A/PA/168A/PA/328/P datasheet DS40002061B
      section 25 "debugWIRE On-chip Debug System": DWEN fuse + unprogrammed
      lock bits activate debugWIRE; RESET is a wire-AND (open-drain)
      bidirectional pin; pull-up must be >= 10 kOhm, capacitors/external
      reset disconnected; clock = CKSEL; software breakpoints; DWDR.
    - avrdude git cd9a696 src/pickit5_lut_dw.c:
        EnterProgMode_dw_0        {1e 4a}                 (BREAK sync entry)
        switchtoISP_dw_0          ... 0x06 ...            (disable -> ISP/RESET)
        WriteMem8_dw_0/ReadMem8_dw (66, D0/D1, C2 05/04/00, 20)
        WriteProgmem_dw_0..19     (D0 boot PC, D2+23/33 SPM sequences)
        WriteDataEEmem_dw_0..7    (D2 IN/OUT DWDR, EEAR/EECR/EEDR sequences)
        ReadDataEEmem_dw_0..7     (D2 OUT DWDR readback)
      and src/pickit5.c pickit5_read_dev_id debugWIRE branch (0xF3 -> 2 bytes).
    - Microchip AVR datasheets for classic AVR register/instruction encodings
      (IN/OUT/LPM/SPM/ADIW, SPMCSR commands, EECR EEMPE/EEPE/EERE).

  Derived/encoded by this implementation (documented in protocol-reference):
    - 8N1 UART framing on the open-drain pin and BREAK/0x55 auto-baud.
    - Register read counterpart C2 01 (LUT contains the C2 05 write path;
      C2 01 is the symmetric register-read memory mode).
    - SRAM read/write count fields D1 = len+1 (mode C2 00) and D1 = len+2
      (mode C2 04), taken from the ReadMem8_dw/WriteMem8_dw script loops.
    - Flash/EEPROM data transfer via the CPU DWDR register using D2
      instruction execution (IN r0,DWDR consumes the following wire byte;
      OUT DWDR,r0 returns one byte) with host-supplied I/O register addresses
      and SPM boot-section word PC via XPRG_PARAM_DW_* parameters.
*/

#include "../config.h"

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "debugwire.h"

namespace {

// Pin / timing constants.
const uint8_t kPin = DEBUGWIRE_PIN_DATA;
const uint16_t kBreakMs = 3;          // long enough for >= 12 bit times at 1 MHz
const uint8_t kSyncAttempts = 2;
const uint16_t kSyncWaitUs = 10000;   // bounded wait for 0x55 start bit
const uint16_t kSyncFrameMaxUs = 6000;
const uint8_t kMinBitUs = 4;
const uint8_t kMaxBitUs = 200;
const uint8_t kBreakWaitMs = 50;      // bounded wait for 0x33 BREAK/0x55
const uint16_t kDisableDelayMs = 2;
// Post-SPM and EEPROM byte-write delays come from Session::dwSpmDelayMs /
// Session::dwEepromDelayMs (XPRG_PARAM_DW_SPM_DELAY_MS=0x15 and
// XPRG_PARAM_DW_EEPROM_DELAY_MS=0x16, 0..50 ms, default 5 ms).

// debugWIRE wire command bytes (derived from avrdude pickit5_lut_dw.c).
const uint8_t kCmdGoMem = 0x20;        // GO in memory/register mode
const uint8_t kCmdSingleStep = 0x23;   // single-step execute loaded D2
const uint8_t kCmdSingleStepSync = 0x33; // execute D2 + BREAK/0x55
const uint8_t kCmdMemMode = 0x66;      // memory-access mode flag
const uint8_t kCmdDisableDw = 0x06;    // disable debugWIRE / restore ISP+RESET
const uint8_t kCmdReadId = 0xF3;       // read debugWIRE signature (2 bytes)
const uint8_t kCmdC2 = 0xC2;           // memory/register mode select prefix
const uint8_t kModeReadSram = 0x00;
const uint8_t kModeReadRegs = 0x01;
const uint8_t kModeWriteSram = 0x04;
const uint8_t kModeWriteRegs = 0x05;
const uint8_t kD0 = 0xD0;              // D0/D1/D2 are 3-byte big-endian cmds
const uint8_t kAckSync = 0x55;

// Classic AVR instruction words used by the engine.
const uint16_t kInstrSpm = 0x95E8;
const uint16_t kInstrAdiwR30Inc2 = 0x9632;  // adiw r30, 2
const uint16_t kInstrLpmR0ZPlus = 0x9005;   // lpm r0, Z+
const uint16_t kInstrElpmR0ZPlus = 0x9007;  // elpm r0, Z+ (RAMPZ:Z)

// SPMCSR command bits (classic AVR datasheet).
const uint8_t kSpmcsrPgerS = 0x03;     // SPMEN | PGERS (page erase)
const uint8_t kSpmcsrPgwrt = 0x05;     // SPMEN | PGWRT (page write)
const uint8_t kSpmcsrSpen = 0x01;      // SPMEN (page buffer load)
const uint8_t kSpmcsrRwwsre = 0x11;    // SPMEN | RWWSRE (RWW section read enable)

// ---- open-drain PHY helpers ------------------------------------------------
void pinRelease() { zifMode(kPin, HAL_INPUT); }  // no internal pull-up (3.3 V safe)

void pinDriveLow() {
  zifWrite(kPin, false);
  zifMode(kPin, HAL_OUTPUT);
}

bool pinIsLow() { return !zifRead(kPin); }

inline uint8_t halfOf(uint8_t v) { return (uint8_t)((v / 2) ? (v / 2) : 1); }

void pinsSafe(Session& s) {
  // VCC is never driven; only the single dW/RESET pin is released.
  zifMode(XPROG_PIN_VCC, HAL_INPUT);
  pinRelease();
  s.dwBitUs = 0;
}

uint8_t sendByte(Session& s, uint8_t b) {
  const uint8_t bit = s.dwBitUs;
  if (bit < kMinBitUs) return XPRG_ERR_FAILED;
  const uint8_t half = halfOf(bit);
  const uint8_t rest = (uint8_t)(bit - half);

  // Start bit (low).
  pinDriveLow();
  halDelayUs(bit);
  for (uint8_t i = 0; i < 8; i++) {
    const bool one = ((b >> i) & 1) != 0;
    if (one) pinRelease(); else pinDriveLow();
    if (one) {
      halDelayUs(half);
      // Open-drain collision: the line must be released high for a '1'.
      if (pinIsLow()) { pinRelease(); return XPRG_ERR_COLLISION; }
      halDelayUs(rest);
    } else {
      halDelayUs(bit);
    }
  }
  // Stop bit (released high).
  pinRelease();
  halDelayUs(half);
  if (pinIsLow()) { pinRelease(); return XPRG_ERR_COLLISION; }
  halDelayUs(rest);
  return XPRG_ERR_OK;
}

uint8_t receiveByte(Session& s, uint8_t& out) {
  const uint8_t bit = s.dwBitUs;
  if (bit < kMinBitUs) return XPRG_ERR_FAILED;
  pinRelease();
  uint16_t timeoutUs = (uint16_t)((uint16_t)bit * 64u + 64u);
  uint16_t waited = 0;
  while (!pinIsLow()) {
    halDelayUs(1);
    if (++waited >= timeoutUs) return XPRG_ERR_TIMEOUT;
  }
  // Start bit detected within ~1 us; sample bit centres.
  halDelayUs((uint16_t)bit + (uint16_t)halfOf(bit));
  uint8_t data = 0;
  for (uint8_t i = 0; i < 8; i++) {
    if (!pinIsLow()) data |= (uint8_t)(1u << i);
    if (i < 7) halDelayUs(bit);
  }
  halDelayUs(bit);
  const bool stopHigh = !pinIsLow();
  halDelayUs((uint16_t)(bit / 2));
  if (!stopHigh) return XPRG_ERR_FAILED;  // framing/stop error (debugWIRE is 8N1)
  out = data;
  return XPRG_ERR_OK;
}

}  // namespace

namespace {

uint8_t syncFromBreak(Session& s) {
  // Send BREAK (low), release, then measure the target's 0x55 response.
  s.dwBitUs = 0;
  pinRelease();
  pinDriveLow();
  halDelayMs(kBreakMs);
  pinRelease();

  // Wait for the start bit of 0x55 (bounded 1 us polling).
  uint16_t waited = 0;
  while (!pinIsLow()) {
    halDelayUs(1);
    if (++waited >= kSyncWaitUs) return XPRG_ERR_TIMEOUT;
  }

  // 0x55 (LSB first: 1,0,1,0,1,0,1,0) produces 9 transitions after the
  // start edge: rising at T, falling at 2T, ... rising to stop at 9T.
  uint32_t elapsed = 0;
  uint32_t last = 0;
  uint16_t edges[9];
  uint8_t nEdges = 0;
  bool level = false;  // line is low at start detection
  while (nEdges < 9 && elapsed < kSyncFrameMaxUs) {
    halDelayUs(1);
    elapsed++;
    const bool nowHigh = !pinIsLow();
    if (nowHigh != level) {
      level = nowHigh;
      edges[nEdges] = (uint16_t)(elapsed - last);
      last = elapsed;
      nEdges++;
    }
  }
  if (nEdges < 9) return XPRG_ERR_FAILED;
  if (!level) return XPRG_ERR_FAILED;  // 9th transition must rise to stop high

  // bit time from total 9 bit intervals, rounded.
  uint32_t total = elapsed;
  uint32_t t = (total + 4u) / 9u;
  if (t < kMinBitUs || t > kMaxBitUs) return XPRG_ERR_FAILED;
  // Every transition spacing must be close to one bit time (reject 0xAA etc.).
  const uint32_t tolerance = (t / 2u) > 2u ? (t / 2u) : 2u;
  for (uint8_t i = 0; i < 9; i++) {
    const uint32_t d = edges[i];
    if (d + tolerance < t || d > t + tolerance) return XPRG_ERR_FAILED;
  }
  s.dwBitUs = (uint8_t)t;
  // Let the stop bit finish and verify the line is idle high.
  halDelayUs((uint16_t)t);
  if (pinIsLow()) { s.dwBitUs = 0; return XPRG_ERR_FAILED; }
  return XPRG_ERR_OK;
}

uint8_t waitBreakAndSync(Session& s) {
  // 0x33 target response: BREAK (low) then 0x55. Wait for break start/end.
  uint32_t startMs = halMillis();
  while (!pinIsLow()) {
    halDelayUs(5);
    if ((uint32_t)(halMillis() - startMs) >= kBreakWaitMs) {
      return XPRG_ERR_TIMEOUT;
    }
  }
  startMs = halMillis();
  while (pinIsLow()) {
    halDelayUs(5);
    if ((uint32_t)(halMillis() - startMs) >= kBreakWaitMs) {
      return XPRG_ERR_TIMEOUT;
    }
  }
  uint8_t byte = 0;
  uint8_t err = receiveByte(s, byte);
  if (err != XPRG_ERR_OK) return err;
  if (byte != kAckSync) return XPRG_ERR_FAILED;
  return XPRG_ERR_OK;
}

uint8_t sendBreakAndSync(Session& s) {
  uint8_t last = XPRG_ERR_TIMEOUT;
  for (uint8_t attempt = 0; attempt < kSyncAttempts; attempt++) {
    last = syncFromBreak(s);
    if (last == XPRG_ERR_OK) return XPRG_ERR_OK;
    pinRelease();
  }
  s.dwBitUs = 0;
  return last;
}

// ---- wire command primitives ----------------------------------------------
uint8_t sendD(Session& s, uint8_t reg, uint16_t value) {
  uint8_t err = sendByte(s, (uint8_t)(kD0 | (reg & 0x03)));
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, (uint8_t)(value >> 8));
  if (err != XPRG_ERR_OK) return err;
  return sendByte(s, (uint8_t)(value & 0xFF));
}

uint8_t sendC2(Session& s, uint8_t mode) {
  uint8_t err = sendByte(s, kCmdC2);
  if (err != XPRG_ERR_OK) return err;
  return sendByte(s, mode);
}

uint8_t execInstr(Session& s, uint16_t instr) {
  uint8_t err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x02, instr);  // D2 = instruction register
  if (err != XPRG_ERR_OK) return err;
  return sendByte(s, kCmdSingleStep);
}

uint8_t execInstrSync(Session& s, uint16_t instr) {
  uint8_t err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x02, instr);
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdSingleStepSync);
  if (err != XPRG_ERR_OK) return err;
  return waitBreakAndSync(s);
}

uint16_t instrOut(uint8_t ioAddr, uint8_t reg) {
  return (uint16_t)(0xB800u | (((uint16_t)(ioAddr & 0x30u)) << 5) |
                    (((uint16_t)(reg & 0x1Fu)) << 4) | (ioAddr & 0x0Fu));
}

uint16_t instrIn(uint8_t reg, uint8_t ioAddr) {
  return (uint16_t)(0xB000u | (((uint16_t)(ioAddr & 0x30u)) << 5) |
                    (((uint16_t)(reg & 0x1Fu)) << 4) | (ioAddr & 0x0Fu));
}

uint8_t writeRegs(Session& s, uint8_t start, const uint8_t* data, uint8_t len) {
  uint8_t err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x00, start);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x01, (uint16_t)(start + len));
  if (err != XPRG_ERR_OK) return err;
  err = sendC2(s, kModeWriteRegs);
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdGoMem);
  if (err != XPRG_ERR_OK) return err;
  for (uint8_t i = 0; i < len; i++) {
    err = sendByte(s, data[i]);
    if (err != XPRG_ERR_OK) return err;
  }
  return XPRG_ERR_OK;
}

uint8_t readRegs(Session& s, uint8_t start, uint8_t* out, uint8_t len) {
  uint8_t err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x00, start);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x01, (uint16_t)(start + len));
  if (err != XPRG_ERR_OK) return err;
  err = sendC2(s, kModeReadRegs);
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdGoMem);
  if (err != XPRG_ERR_OK) return err;
  for (uint8_t i = 0; i < len; i++) {
    err = receiveByte(s, out[i]);
    if (err != XPRG_ERR_OK) return err;
  }
  return XPRG_ERR_OK;
}

// Load r16 and OUT it to the configured RAMPZ I/O register. Callers check
// s.dwRampzAddr != 0; address 0 is the disabled marker, never an I/O port.
uint8_t writeRampz(Session& s, uint8_t value) {
  if (s.dwRampzAddr == 0) return XPRG_ERR_FAILED;
  const uint8_t v = value;
  uint8_t err = writeRegs(s, 0x10, &v, 1);  // r16
  if (err != XPRG_ERR_OK) return err;
  return execInstr(s, instrOut(s.dwRampzAddr, 16));
}

uint8_t readSram(Session& s, uint16_t addr, uint8_t* out, uint16_t len) {
  if (len == 0) return XPRG_ERR_OK;
  const uint8_t z[2] = {(uint8_t)addr, (uint8_t)(addr >> 8)};
  uint8_t err = writeRegs(s, 0x1E, z, 2);
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x00, 0x0000);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x01, (uint16_t)(len + 1));
  if (err != XPRG_ERR_OK) return err;
  err = sendC2(s, kModeReadSram);
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdGoMem);
  if (err != XPRG_ERR_OK) return err;
  for (uint16_t i = 0; i < len; i++) {
    err = receiveByte(s, out[i]);
    if (err != XPRG_ERR_OK) return err;
  }
  return XPRG_ERR_OK;
}

uint8_t writeSram(Session& s, uint16_t addr, const uint8_t* data, uint16_t len) {
  if (len == 0) return XPRG_ERR_OK;
  const uint8_t z[2] = {(uint8_t)addr, (uint8_t)(addr >> 8)};
  uint8_t err = writeRegs(s, 0x1E, z, 2);
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x00, 0x0001);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x01, (uint16_t)(len + 2));
  if (err != XPRG_ERR_OK) return err;
  err = sendC2(s, kModeWriteSram);
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdGoMem);
  if (err != XPRG_ERR_OK) return err;
  for (uint16_t i = 0; i < len; i++) {
    err = sendByte(s, data[i]);
    if (err != XPRG_ERR_OK) return err;
  }
  return XPRG_ERR_OK;
}

// Execute IN r0,DWDR (consumes the following wire byte) and OUT DWDR,r0
// (returns one byte). Derived from pickit5_lut_dw.c ReadDataEEmem_dw /
// WriteDataEEmem_dw DWDR transfer sequences and pickit5.c get_sig comment.
uint8_t inDwdr(Session& s, uint8_t reg, uint8_t value) {
  uint8_t err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x02, instrIn(reg, s.dwDwdrAddr));
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdSingleStep);
  if (err != XPRG_ERR_OK) return err;
  return sendByte(s, value);
}

uint8_t outDwdrRecv(Session& s, uint8_t& value) {
  uint8_t err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x02, instrOut(s.dwDwdrAddr, 0));
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdSingleStep);
  if (err != XPRG_ERR_OK) return err;
  return receiveByte(s, value);
}

uint8_t readSignature(Session& s, uint8_t sig[3]) {
  uint8_t err = sendByte(s, kCmdReadId);
  if (err != XPRG_ERR_OK) return err;
  uint8_t b0 = 0, b1 = 0;
  err = receiveByte(s, b0);
  if (err != XPRG_ERR_OK) return err;
  err = receiveByte(s, b1);
  if (err != XPRG_ERR_OK) return err;
  // avrdude pickit5.c pickit5_read_dev_id debugWIRE branch: device does not
  // send the 0x1E first byte; response bytes are byte2 then byte1.
  sig[0] = 0x1E;
  sig[1] = b1;
  sig[2] = b0;
  return XPRG_ERR_OK;
}

bool addrFits(uint32_t addr, uint32_t len) {
  return addr <= 0xFFFFu && len <= 0x10000u - addr;
}

// APPL/BOOT flash byte addresses use Z alone (64 KiB) or RAMPZ:Z when the
// host configures the part's RAMPZ I/O address. RAMPZ is 8 bits, so the
// addressable flash window is the 24-bit datalink range 0..0xFFFFFF
// (16 MiB). Classic debugWIRE parts are <=256 KiB, but the engine accepts
// any non-overflowing range inside this window.
bool flashAddrFits(const Session& s, uint32_t addr, uint32_t len) {
  if (addr > 0xFFFFFFu) return false;
  if (len > 0x1000000u - addr) return false;
  if (addr + len > 0x10000u && s.dwRampzAddr == 0) return false;
  return true;
}

bool eepromConfigured(const Session& s) {
  return s.dwDwdrAddr != 0 && s.dwEepRegs[0] != 0 && s.dwEepRegs[1] != 0 &&
         s.dwEepRegs[2] != 0 && s.dwEepRegs[3] != 0;
}

uint8_t readEepromByte(Session& s, uint16_t addr, uint8_t& value) {
  // r28=EERE(1), r29=1, r30=addrL, r31=addrH (ReadDataEEmem_dw LUT).
  const uint8_t regs[4] = {0x01, 0x01, (uint8_t)addr, (uint8_t)(addr >> 8)};
  uint8_t err = writeRegs(s, 0x1C, regs, 4);
  if (err != XPRG_ERR_OK) return err;
  // out EEARH,r31 ; out EEARL,r30 ; out EECR,r28 ; in r0,EEDR ; out DWDR,r0
  err = execInstr(s, instrOut(s.dwEepRegs[0], 31));
  if (err != XPRG_ERR_OK) return err;
  err = execInstr(s, instrOut(s.dwEepRegs[1], 30));
  if (err != XPRG_ERR_OK) return err;
  err = execInstr(s, instrOut(s.dwEepRegs[2], 28));
  if (err != XPRG_ERR_OK) return err;
  err = execInstr(s, instrIn(0, s.dwEepRegs[3]));
  if (err != XPRG_ERR_OK) return err;
  return outDwdrRecv(s, value);
}

// EEPROM is deliberately programmed byte-at-a-time. Classic AVR EEPROM
// page-write support (page size, page buffer and mode bits) is part-specific
// and debugWIRE exposes only CPU instruction execution, not an EEPROM
// controller command; per-part EEPE ready polling is likewise not configured
// here. The host-supplied per-byte delay (XPRG_PARAM_DW_EEPROM_DELAY_MS,
// 0x16, default 5 ms) remains required and is a target/hardware limitation.
uint8_t writeEepromByte(Session& s, uint16_t addr, uint8_t value) {
  // r26=EEMPE(4), r27=EEPE(2), r28=1, r29=1, r30=addrL, r31=addrH.
  const uint8_t regs[6] = {0x04, 0x02, 0x01, 0x01,
                           (uint8_t)addr, (uint8_t)(addr >> 8)};
  uint8_t err = writeRegs(s, 0x1A, regs, 6);
  if (err != XPRG_ERR_OK) return err;
  // out EEARH,r31 ; out EEARL,r30 ; in r0,DWDR ; out EEDR,r0 ;
  // out EECR,r26 (EEMPE) ; out EECR,r27 (EEPE)
  err = execInstr(s, instrOut(s.dwEepRegs[0], 31));
  if (err != XPRG_ERR_OK) return err;
  err = execInstr(s, instrOut(s.dwEepRegs[1], 30));
  if (err != XPRG_ERR_OK) return err;
  err = inDwdr(s, 0, value);
  if (err != XPRG_ERR_OK) return err;
  err = execInstr(s, instrOut(s.dwEepRegs[3], 0));
  if (err != XPRG_ERR_OK) return err;
  err = execInstr(s, instrOut(s.dwEepRegs[2], 26));
  if (err != XPRG_ERR_OK) return err;
  err = execInstr(s, instrOut(s.dwEepRegs[2], 27));
  if (err != XPRG_ERR_OK) return err;
  if (s.dwEepromDelayMs) halDelayMs(s.dwEepromDelayMs);
  return XPRG_ERR_OK;
}

uint8_t readFlash(Session& s, uint32_t address, uint8_t* out, uint16_t len);

uint8_t writeFlashPage(Session& s, uint32_t address, const uint8_t* data,
                       uint16_t len) {
  const uint16_t pageSize = s.xprogFlashPageSize;
  // Flash page sizes are powers of two 2..256 bytes (page alignment below
  // uses the pageSize-1 mask).
  if (pageSize < 2 || pageSize > 256 || (pageSize & (pageSize - 1u)) != 0) {
    return XPRG_ERR_FAILED;
  }
  if (len == 0 || len > pageSize) return XPRG_ERR_FAILED;
  const uint32_t pageBase = address & ~((uint32_t)pageSize - 1u);
  const uint16_t offset = (uint16_t)(address - pageBase);
  // A write must stay within one flash page; the host splits multi-page
  // requests. Crossing requests are rejected before any wire activity.
  if ((uint32_t)offset + len > pageSize) return XPRG_ERR_FAILED;
  if (!flashAddrFits(s, pageBase, pageSize)) return XPRG_ERR_FAILED;
  if (s.dwDwdrAddr == 0 || s.dwSpmcsrAddr == 0 || s.dwSpmPc == 0) {
    return XPRG_ERR_FAILED;
  }

  // Full aligned page: program directly. Partial/unaligned write: read the
  // current page through debugWIRE (LPM/ELPM), merge the host bytes and
  // program the full merged page (single static <=256 B scratch buffer).
  const bool fullPage = (offset == 0 && len == pageSize);
  const uint8_t* pageData = data;
  if (!fullPage) {
    static uint8_t partialPage[256];
    uint8_t err = readFlash(s, pageBase, partialPage, pageSize);
    if (err != XPRG_ERR_OK) return err;
    for (uint16_t i = 0; i < len; i++) {
      partialPage[offset + i] = data[i];
    }
    pageData = partialPage;
  }

  const uint16_t addr16 = (uint16_t)pageBase;
  const uint8_t z[2] = {(uint8_t)addr16, (uint8_t)(addr16 >> 8)};
  const uint8_t rampz = (uint8_t)(pageBase >> 16);
  const bool useRampz = (s.dwRampzAddr != 0);

  // Set PC into the boot/NRWW section for SPM execution (D0 PC).
  uint8_t err = sendD(s, 0x00, s.dwSpmPc);
  if (err != XPRG_ERR_OK) return err;

  // 1. Page erase: SPMCSR = SPMEN|PGERS (0x03), SPM with 0x33 BREAK/0x55.
  // RAMPZ is set before every SPM phase whenever configured, including low
  // pages, because a previous access may have left RAMPZ non-zero.
  err = writeRegs(s, 0x1E, z, 2);  // Z = page byte address
  if (err != XPRG_ERR_OK) return err;
  if (useRampz) {
    err = writeRampz(s, rampz);
    if (err != XPRG_ERR_OK) return err;
  }
  {
    const uint8_t v = kSpmcsrPgerS;
    err = writeRegs(s, 0x1A, &v, 1);  // r26 = PGERS command
    if (err != XPRG_ERR_OK) return err;
  }
  err = execInstr(s, instrOut(s.dwSpmcsrAddr, 26));
  if (err != XPRG_ERR_OK) return err;
  err = execInstrSync(s, kInstrSpm);
  if (err != XPRG_ERR_OK) return err;
  if (s.dwSpmDelayMs) halDelayMs(s.dwSpmDelayMs);

  // 2. Fill temporary page buffer: r27 = SPMEN (0x01); per word IN DWDR
  // low/high into r0/r1, out SPMCSR,r27, SPM (0x23), adiw r30,2. Pages are
  // aligned and <=256 bytes, so a page never crosses a 64 KiB boundary and
  // RAMPZ stays constant for the whole page.
  err = writeRegs(s, 0x1E, z, 2);
  if (err != XPRG_ERR_OK) return err;
  if (useRampz) {
    err = writeRampz(s, rampz);
    if (err != XPRG_ERR_OK) return err;
  }
  {
    const uint8_t v = kSpmcsrSpen;
    err = writeRegs(s, 0x1B, &v, 1);  // r27 = SPMEN
    if (err != XPRG_ERR_OK) return err;
  }
  for (uint16_t i = 0; i < pageSize; i += 2) {
    err = inDwdr(s, 0, pageData[i]);
    if (err != XPRG_ERR_OK) return err;
    err = inDwdr(s, 1, pageData[i + 1]);
    if (err != XPRG_ERR_OK) return err;
    err = execInstr(s, instrOut(s.dwSpmcsrAddr, 27));
    if (err != XPRG_ERR_OK) return err;
    err = execInstr(s, kInstrSpm);
    if (err != XPRG_ERR_OK) return err;
    err = execInstr(s, kInstrAdiwR30Inc2);
    if (err != XPRG_ERR_OK) return err;
  }

  // 3. Page write: r28 = SPMEN|PGWRT (0x05), out SPMCSR,r28, SPM sync.
  err = writeRegs(s, 0x1E, z, 2);
  if (err != XPRG_ERR_OK) return err;
  if (useRampz) {
    err = writeRampz(s, rampz);
    if (err != XPRG_ERR_OK) return err;
  }
  {
    const uint8_t v = kSpmcsrPgwrt;
    err = writeRegs(s, 0x1C, &v, 1);  // r28 = PGWRT command
    if (err != XPRG_ERR_OK) return err;
  }
  err = execInstr(s, instrOut(s.dwSpmcsrAddr, 28));
  if (err != XPRG_ERR_OK) return err;
  err = execInstrSync(s, kInstrSpm);
  if (err != XPRG_ERR_OK) return err;
  if (s.dwSpmDelayMs) halDelayMs(s.dwSpmDelayMs);

  // 4. Re-enable RWW section: r28 = SPMEN|RWWSRE (0x11), SPM sync.
  {
    const uint8_t v = kSpmcsrRwwsre;
    err = writeRegs(s, 0x1C, &v, 1);
    if (err != XPRG_ERR_OK) return err;
  }
  err = execInstr(s, instrOut(s.dwSpmcsrAddr, 28));
  if (err != XPRG_ERR_OK) return err;
  err = execInstrSync(s, kInstrSpm);
  if (err != XPRG_ERR_OK) return err;
  if (s.dwSpmDelayMs) halDelayMs(s.dwSpmDelayMs);
  return XPRG_ERR_OK;
}

uint8_t readFlash(Session& s, uint32_t address, uint8_t* out, uint16_t len) {
  if (len == 0) return XPRG_ERR_OK;
  if (s.dwDwdrAddr == 0) return XPRG_ERR_FAILED;
  if (!flashAddrFits(s, address, len)) return XPRG_ERR_FAILED;
  // Low-64 KiB-only accesses (and every access without RAMPZ configured) use
  // LPM r0,Z+ exactly as before. Any range that reaches past 0xFFFF uses
  // ELPM r0,Z+ in chunks that never wrap the 16-bit Z pointer; RAMPZ is
  // reloaded at each 64 KiB chunk boundary (at most two chunks for len<=256).
  if (s.dwRampzAddr == 0 || address + (uint32_t)len <= 0x10000u) {
    const uint16_t addr16 = (uint16_t)address;
    const uint8_t z[2] = {(uint8_t)addr16, (uint8_t)(addr16 >> 8)};
    uint8_t err = writeRegs(s, 0x1E, z, 2);
    if (err != XPRG_ERR_OK) return err;
    for (uint16_t i = 0; i < len; i++) {
      err = execInstr(s, kInstrLpmR0ZPlus);
      if (err != XPRG_ERR_OK) return err;
      err = outDwdrRecv(s, out[i]);
      if (err != XPRG_ERR_OK) return err;
    }
    return XPRG_ERR_OK;
  }
  uint16_t done = 0;
  while (done < len) {
    const uint32_t cur = address + done;
    const uint16_t low = (uint16_t)(cur & 0xFFFFu);
    const uint32_t maxChunk = 0x10000u - (uint32_t)low;
    uint16_t n = (uint16_t)(len - done);
    if ((uint32_t)n > maxChunk) n = (uint16_t)maxChunk;
    const uint8_t z[2] = {(uint8_t)low, (uint8_t)(low >> 8)};
    uint8_t err = writeRegs(s, 0x1E, z, 2);
    if (err != XPRG_ERR_OK) return err;
    err = writeRampz(s, (uint8_t)(cur >> 16));
    if (err != XPRG_ERR_OK) return err;
    for (uint16_t i = 0; i < n; i++) {
      err = execInstr(s, kInstrElpmR0ZPlus);
      if (err != XPRG_ERR_OK) return err;
      err = outDwdrRecv(s, out[done + i]);
      if (err != XPRG_ERR_OK) return err;
    }
    done = (uint16_t)(done + n);
  }
  return XPRG_ERR_OK;
}

void clearSession(Session& s) {
  s.progMode = STK_PROGMODE_NONE;
  s.dwBitUs = 0;
}

}  // namespace

uint8_t dwEnter(Session& s) {
  if (!g_frontendCaps.hasDebugWire) return XPRG_ERR_FAILED;
  clearSession(s);
  pinsSafe(s);
  uint8_t err = sendBreakAndSync(s);
  if (err != XPRG_ERR_OK) {
    pinRelease();
    zifMode(XPROG_PIN_VCC, HAL_INPUT);
    clearSession(s);
    return err;
  }
  s.progMode = STK_PROGMODE_DEBUGWIRE;
  return XPRG_ERR_OK;
}

uint8_t dwLeave(Session& s) {
  const bool active = (s.progMode == STK_PROGMODE_DEBUGWIRE);
  if (!active) {
    clearSession(s);  // idempotent and pin-silent before ENTER
    return XPRG_ERR_OK;
  }
  uint8_t err = XPRG_ERR_OK;
  if (s.dwBitUs >= kMinBitUs) {
    // 0x06 disables debugWIRE and restores RESET/ISP (switchtoISP_dw LUT).
    err = sendByte(s, kCmdDisableDw);
    if (err == XPRG_ERR_OK) halDelayMs(kDisableDelayMs);
  }
  pinRelease();
  zifMode(XPROG_PIN_VCC, HAL_INPUT);
  clearSession(s);
  return err;
}

uint8_t dwErase(Session& s, uint8_t eraseType, uint32_t address) {
  (void)eraseType;
  (void)address;
  if (s.progMode != STK_PROGMODE_DEBUGWIRE) return XPRG_ERR_FAILED;
  // debugWIRE has no chip-erase/erase command; flash page writes erase their
  // own page. See avrdude jtag3.c jtag3_chip_erase_dw.
  return XPRG_ERR_FAILED;
}

uint8_t dwWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                      uint32_t address, const uint8_t* data, uint16_t len) {
  (void)writeMode;
  if (s.progMode != STK_PROGMODE_DEBUGWIRE || s.dwBitUs < kMinBitUs) {
    return XPRG_ERR_FAILED;
  }
  if (len == 0 || len > 256) return XPRG_ERR_FAILED;
  switch (memType) {
    case XPRG_MEM_TYPE_DATA:
      if (!addrFits(address, len)) return XPRG_ERR_FAILED;
      return writeSram(s, (uint16_t)address, data, len);
    case XPRG_MEM_TYPE_DEBUGWIRE_REGS:
      if (address > 31u || len > 32u - address) return XPRG_ERR_FAILED;
      return writeRegs(s, (uint8_t)address, data, (uint8_t)len);
    case XPRG_MEM_TYPE_APPL:
    case XPRG_MEM_TYPE_BOOT:
      return writeFlashPage(s, address, data, len);
    case XPRG_MEM_TYPE_EEPROM:
      if (!eepromConfigured(s) || !addrFits(address, len)) {
        return XPRG_ERR_FAILED;
      }
      for (uint16_t i = 0; i < len; i++) {
        const uint8_t err =
            writeEepromByte(s, (uint16_t)(address + i), data[i]);
        if (err != XPRG_ERR_OK) return err;
      }
      return XPRG_ERR_OK;
    default:
      // debugWIRE cannot program fuses, lock bits or user signature directly
      // (hardware protocol property; read/write them over ISP after 0x06).
      return XPRG_ERR_FAILED;
  }
}

uint8_t dwReadMemory(Session& s, uint8_t memType, uint32_t address,
                     uint8_t* out, uint16_t len) {
  if (s.progMode != STK_PROGMODE_DEBUGWIRE || s.dwBitUs < kMinBitUs) {
    return XPRG_ERR_FAILED;
  }
  if (len > 256) return XPRG_ERR_FAILED;
  if (len == 0) return XPRG_ERR_OK;
  switch (memType) {
    case XPRG_MEM_TYPE_DATA:
      if (!addrFits(address, len)) return XPRG_ERR_FAILED;
      return readSram(s, (uint16_t)address, out, len);
    case XPRG_MEM_TYPE_DEBUGWIRE_REGS:
      if (address > 31u || len > 32u - address) return XPRG_ERR_FAILED;
      return readRegs(s, (uint8_t)address, out, (uint8_t)len);
    case XPRG_MEM_TYPE_APPL:
    case XPRG_MEM_TYPE_BOOT:
      return readFlash(s, address, out, len);
    case XPRG_MEM_TYPE_EEPROM:
      if (!eepromConfigured(s) || !addrFits(address, len)) {
        return XPRG_ERR_FAILED;
      }
      for (uint16_t i = 0; i < len; i++) {
        uint8_t v = 0xFF;
        const uint8_t err =
            readEepromByte(s, (uint16_t)(address + i), v);
        if (err != XPRG_ERR_OK) return err;
        out[i] = v;
      }
      return XPRG_ERR_OK;
    case XPRG_MEM_TYPE_DEBUGWIRE_ID: {
      if (address > 2u || len > 3u - address) return XPRG_ERR_FAILED;
      uint8_t sig[3];
      const uint8_t err = readSignature(s, sig);
      if (err != XPRG_ERR_OK) return err;
      for (uint16_t i = 0; i < len; i++) out[i] = sig[address + i];
      return XPRG_ERR_OK;
    }
    default:
      return XPRG_ERR_FAILED;
  }
}
