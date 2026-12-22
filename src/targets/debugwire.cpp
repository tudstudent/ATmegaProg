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
      OUT DWDR,r0 returns one byte). At ENTER the built-in 54-signature/87-part
      table auto-detects the part from the 0xF3 signature and supplies the I/O
      register addresses, SPM boot-section word PC and EEPROM page geometry;
      XPRG_PARAM_DW_* values override the table or supply unknown parts.
*/

#include "../config.h"

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "debugwire.h"
#include "prog_device_apply.h"
#include "prog_device_db.h"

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

// debugWIRE wire command bytes (derived from avrdude pickit5_lut_dw.c and
// the RikusW/dw-link/dwire-debug protocol description, see docs).
const uint8_t kCmdGoMem = 0x20;        // GO in memory/register mode
const uint8_t kCmdSingleStep = 0x23;   // single-step execute loaded D2
const uint8_t kCmdSingleStepSync = 0x33; // execute D2 + BREAK/0x55
const uint8_t kCmdMemMode = 0x66;      // memory-access mode flag
const uint8_t kCmdDisableDw = 0x06;    // disable debugWIRE / restore ISP+RESET
const uint8_t kCmdReset = 0x07;        // target reset, followed by BREAK/0x55
const uint8_t kCmdGoRun = 0x30;        // resume normal execution
const uint8_t kCmdStepRun = 0x31;      // single-step CPU at PC, BREAK/0x55
const uint8_t kCmdReadId = 0xF3;       // read debugWIRE signature (2 bytes)
const uint8_t kCmdReadPc = 0xF0;       // read word PC (2 bytes, BE)
const uint8_t kCmdReadBp = 0xF1;       // read hardware breakpoint D1 (2 bytes)
const uint8_t kCmdC2 = 0xC2;           // memory/register mode select prefix
const uint8_t kModeReadSram = 0x00;
const uint8_t kModeReadRegs = 0x01;
const uint8_t kModeReadFlash = 0x02;
const uint8_t kModeWriteSram = 0x04;
const uint8_t kModeWriteRegs = 0x05;
const uint8_t kD0 = 0xD0;              // D0/D1/D2 are 3-byte big-endian cmds
const uint8_t kAckSync = 0x55;
// Execution-context flag bytes (RikusW/dw-link): bit 5 clear = timers run,
// 0x60 normal / 0x61 hardware comparator / 0x40 timers / 0x41 both.
const uint8_t kExecCfgNoTimers = 0x60;
const uint8_t kExecCfgTimers = 0x40;
const uint16_t kStepTimeoutMs = 2000;
const uint16_t kHaltTimeoutMs = 1000;
const uint16_t kMaxWaitMs = 60000;
const uint16_t kStopPollUs = 10;
const uint32_t kStopLowLimitUs = 100000; // stuck-low bound while decoding STOP

// Classic AVR instruction words used by the engine.
const uint16_t kInstrSpm = 0x95E8;
const uint16_t kInstrAdiwR30Inc2 = 0x9632;  // adiw r30, 2
const uint8_t kIoAddrSreg = 0x3F;           // SREG I/O address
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

// Any memory/instruction primitive that programs D0-D2 or changes the debug
// PC register invalidates the wire PC; the architectural word PC stays in
// Session::dwPc and is restored on demand (same host-side caching approach as
// dwire-debug/dw-link, needed because debugWIRE uses PC as range counter).
void markPcDirty(Session& s) {
  if (s.dwState & DW_STATE_PC_VALID) s.dwState |= DW_STATE_PC_DIRTY;
  s.dwState &= (uint8_t)~DW_STATE_AFTER_BREAK;
}

uint8_t sendC2(Session& s, uint8_t mode) {
  uint8_t err = sendByte(s, kCmdC2);
  if (err != XPRG_ERR_OK) return err;
  return sendByte(s, mode);
}

uint8_t execInstr(Session& s, uint16_t instr) {
  markPcDirty(s);
  uint8_t err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x02, instr);  // D2 = instruction register
  if (err != XPRG_ERR_OK) return err;
  return sendByte(s, kCmdSingleStep);
}

uint8_t execInstrSync(Session& s, uint16_t instr) {
  markPcDirty(s);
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
  markPcDirty(s);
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
  markPcDirty(s);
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
  markPcDirty(s);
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
  markPcDirty(s);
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
  markPcDirty(s);
  uint8_t err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x02, instrIn(reg, s.dwDwdrAddr));
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdSingleStep);
  if (err != XPRG_ERR_OK) return err;
  return sendByte(s, value);
}

uint8_t outDwdrRecv(Session& s, uint8_t& value) {
  markPcDirty(s);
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
  // EEARH (dwEepRegs[0]) may legitimately be 0 for parts with an 8-bit
  // EEPROM address register (no EEARH); EEARL/EECR/EEDR are required.
  return s.dwDwdrAddr != 0 && s.dwEepRegs[1] != 0 && s.dwEepRegs[2] != 0 &&
         s.dwEepRegs[3] != 0;
}

// Execute IN r0,EECR and read r0. EECR is EEPROM I/O register index 2.
uint8_t readEepromControl(Session& s, uint8_t& value) {
  uint8_t err = execInstr(s, instrIn(0, s.dwEepRegs[2]));
  if (err != XPRG_ERR_OK) return err;
  return readRegs(s, 0, &value, 1);
}

// Classic AVR EEPROM ready sequence: wait until EECR.EEPE (bit 1) clears
// (ATmega328P datasheet DS40002061B 8.6.3 step 1 / EEPE description). The
// host supplies the timeout and poll interval; timeout 0 selects legacy
// fixed-delay-only mode. Polling uses real IN r0,EECR over debugWIRE.
uint8_t waitEepromReady(Session& s) {
  if (s.dwEepReadyTimeoutMs == 0) return XPRG_ERR_OK;
  const uint32_t start = halMillis();
  for (;;) {
    uint8_t eecr = 0;
    uint8_t err = readEepromControl(s, eecr);
    if (err != XPRG_ERR_OK) return err;
    if ((eecr & 0x02) == 0) return XPRG_ERR_OK;
    const uint32_t elapsed = (uint32_t)(halMillis() - start);
    if (elapsed >= s.dwEepReadyTimeoutMs) return XPRG_ERR_TIMEOUT;
    uint32_t remain = (uint32_t)s.dwEepReadyTimeoutMs - elapsed;
    uint32_t step = s.dwEepromDelayMs ? s.dwEepromDelayMs : 1;
    if (step > remain) step = remain;
    if (step == 0) step = 1;
    halDelayMs(step);
  }
}

uint8_t readEepromByte(Session& s, uint16_t addr, uint8_t& value) {
  markPcDirty(s);
  uint8_t err = waitEepromReady(s);
  if (err != XPRG_ERR_OK) return err;
  // r28=EERE(1), r29=1, r30=addrL, r31=addrH (ReadDataEEmem_dw LUT).
  const uint8_t regs[4] = {0x01, 0x01, (uint8_t)addr, (uint8_t)(addr >> 8)};
  err = writeRegs(s, 0x1C, regs, 4);
  if (err != XPRG_ERR_OK) return err;
  // out EEARH,r31 (if present) ; out EEARL,r30 ; out EECR,r28 ;
  // in r0,EEDR ; out DWDR,r0
  if (s.dwEepRegs[0] != 0) {
    err = execInstr(s, instrOut(s.dwEepRegs[0], 31));
    if (err != XPRG_ERR_OK) return err;
  }
  err = execInstr(s, instrOut(s.dwEepRegs[1], 30));
  if (err != XPRG_ERR_OK) return err;
  err = execInstr(s, instrOut(s.dwEepRegs[2], 28));
  if (err != XPRG_ERR_OK) return err;
  err = execInstr(s, instrIn(0, s.dwEepRegs[3]));
  if (err != XPRG_ERR_OK) return err;
  return outDwdrRecv(s, value);
}

// Classic AVR CPU EEPROM programming (DS40002061B 8.6.3): write EEAR/EEDR,
// write EECR with EEMPE=1 and EEPE=0 (preserving EEPM bits 5:4), then within
// four CPU cycles write EECR with EEPE=1 (preserving EEPM). EEPM=00 atomic
// erase+write, 01 erase only, 10 write only. After each trigger the ready
// bit EEPE is polled (or the legacy fixed delay is used when timeout=0).
uint8_t writeEepromByte(Session& s, uint16_t addr, uint8_t value) {
  markPcDirty(s);
  uint8_t err = waitEepromReady(s);
  if (err != XPRG_ERR_OK) return err;
  const uint8_t modeBits = (uint8_t)((s.dwEepMode & 0x03u) << 4);
  const uint8_t eecr1 = (uint8_t)(modeBits | 0x04u);  // EEMPE, EEPE=0
  const uint8_t eecr2 = (uint8_t)(modeBits | 0x02u);  // EEPE=1
  // r26=EECR first write, r27=EECR second, r28=1, r29=1, r30=addrL,r31=addrH.
  const uint8_t regs[6] = {eecr1, eecr2, 0x01, 0x01,
                           (uint8_t)addr, (uint8_t)(addr >> 8)};
  err = writeRegs(s, 0x1A, regs, 6);
  if (err != XPRG_ERR_OK) return err;
  // out EEARH,r31 (if present) ; out EEARL,r30 ; in r0,DWDR ;
  // out EEDR,r0 ; out EECR,r26 (EEMPE) ; out EECR,r27 (EEPE)
  if (s.dwEepRegs[0] != 0) {
    err = execInstr(s, instrOut(s.dwEepRegs[0], 31));
    if (err != XPRG_ERR_OK) return err;
  }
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
  if (s.dwEepReadyTimeoutMs != 0) {
    err = waitEepromReady(s);
    if (err != XPRG_ERR_OK) return err;
  }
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

  markPcDirty(s);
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
  // ADIW r30,2 changes SREG (Z/N/V/S/C) on the target CPU. Save SREG to r16
  // via IN r16,SREG before the page-buffer loop and restore it with OUT
  // SREG,r16 afterwards; no other instruction in the loop touches r16, so
  // neither host-visible SREG nor the target program's flags are corrupted
  // by a debugWIRE flash write / breakpoint RMW. IN/OUT/LPM/SPM themselves
  // do not modify SREG.
  err = execInstr(s, instrIn(16, kIoAddrSreg));
  if (err != XPRG_ERR_OK) return err;
  for (uint16_t i = 0; i < pageSize; i += 2) {
    err = inDwdr(s, 0, pageData[i]);
    if (err != XPRG_ERR_OK) break;
    err = inDwdr(s, 1, pageData[i + 1]);
    if (err != XPRG_ERR_OK) break;
    err = execInstr(s, instrOut(s.dwSpmcsrAddr, 27));
    if (err != XPRG_ERR_OK) break;
    err = execInstr(s, kInstrSpm);
    if (err != XPRG_ERR_OK) break;
    err = execInstr(s, kInstrAdiwR30Inc2);
    if (err != XPRG_ERR_OK) break;
  }
  // Always restore SREG, including error paths after the ADIW sequence.
  {
    const uint8_t restoreErr = execInstr(s, instrOut(kIoAddrSreg, 16));
    if (err == XPRG_ERR_OK) err = restoreErr;
  }
  if (err != XPRG_ERR_OK) return err;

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
  markPcDirty(s);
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

// ---- debugger/OCD primitives (wire commands 0xF0/F1/0x07/0x30/0x31/D0-D2) --
// Receive the byte whose start-bit falling edge was lowUs ago (fallback for a
// target that drives 0x55 directly without a preceding BREAK). 8N1 sampling.
uint8_t receiveAfterLowStart(Session& s, uint32_t lowUs, uint8_t& out) {
  const uint32_t bit = s.dwBitUs;
  if (bit < kMinBitUs) return XPRG_ERR_FAILED;
  const uint32_t firstCentre = bit + (bit / 2u);
  if (lowUs < firstCentre) {
    const uint32_t wait = firstCentre - lowUs;
    halDelayUs((uint16_t)wait);
  }
  uint8_t data = 0;
  for (uint8_t i = 0; i < 8; i++) {
    if (!pinIsLow()) data |= (uint8_t)(1u << i);
    halDelayUs((uint16_t)bit);
  }
  const bool stopHigh = !pinIsLow();
  if (!stopHigh) return XPRG_ERR_FAILED;
  out = data;
  return XPRG_ERR_OK;
}

// Wait up to timeoutMs for the target to stop: target-initiated BREAK
// (low > 10 bit times) + 0x55 or a direct 0x55 start bit. Returns OK with
// stopped=false when the line stays idle for the whole timeout. When
// abortOnSerial is true a pending STK500v2 host byte aborts the wait early
// (so an asynchronous HALT frame can interrupt a long continue wait).
uint8_t receiveStopSync(Session& s, uint32_t timeoutMs, bool abortOnSerial,
                        bool& stopped) {
  stopped = false;
  if (s.dwBitUs < kMinBitUs) return XPRG_ERR_FAILED;
  const uint32_t start = halMillis();
  while (!pinIsLow()) {
    if (abortOnSerial && halSerialAvailable()) return XPRG_ERR_OK;
    if (timeoutMs == 0 || (uint32_t)(halMillis() - start) >= timeoutMs) {
      return XPRG_ERR_OK;
    }
    halDelayUs(kStopPollUs);
  }
  // Measure the low pulse: >=10 bit times is a BREAK, shorter is a start bit.
  uint32_t lowUs = 0;
  while (pinIsLow()) {
    halDelayUs(1);
    lowUs++;
    if (lowUs >= kStopLowLimitUs) return XPRG_ERR_TIMEOUT;
  }
  uint8_t byte = 0;
  const uint32_t breakThreshold = (uint32_t)s.dwBitUs * 10u;
  uint8_t err;
  if (lowUs >= breakThreshold) {
    err = receiveByte(s, byte);
  } else {
    err = receiveAfterLowStart(s, lowUs, byte);
  }
  if (err != XPRG_ERR_OK) return err;
  if (byte != kAckSync) return XPRG_ERR_FAILED;
  s.dwState &= (uint8_t)~DW_STATE_RUNNING;
  s.dwState |= DW_STATE_AFTER_BREAK;
  stopped = true;
  return XPRG_ERR_OK;
}

// F0 read + PC+1 correction after a stop/step/reset (RikusW: "F0 get the PC;
// after a break this will return PC+1"; dw-link DWgetWPc(true) / dwire-debug
// PC=(word-1)). Stores the architectural word PC in Session::dwPc.
uint8_t readWirePc(Session& s, uint16_t& pc) {
  uint8_t err = sendByte(s, kCmdReadPc);
  if (err != XPRG_ERR_OK) return err;
  uint8_t hi = 0, lo = 0;
  err = receiveByte(s, hi);
  if (err != XPRG_ERR_OK) return err;
  err = receiveByte(s, lo);
  if (err != XPRG_ERR_OK) return err;
  pc = (uint16_t)(((uint16_t)hi << 8) | lo);
  if (s.dwState & DW_STATE_AFTER_BREAK) pc = (uint16_t)(pc - 1u);
  s.dwPc = pc;
  s.dwState |= DW_STATE_PC_VALID;
  s.dwState &= (uint8_t)~(DW_STATE_PC_DIRTY | DW_STATE_AFTER_BREAK);
  return XPRG_ERR_OK;
}

uint8_t readWireWord(Session& s, uint8_t cmd, uint16_t& value) {
  uint8_t err = sendByte(s, cmd);
  if (err != XPRG_ERR_OK) return err;
  uint8_t hi = 0, lo = 0;
  err = receiveByte(s, hi);
  if (err != XPRG_ERR_OK) return err;
  err = receiveByte(s, lo);
  if (err != XPRG_ERR_OK) return err;
  value = (uint16_t)(((uint16_t)hi << 8) | lo);
  return XPRG_ERR_OK;
}

void buildStatus(const Session& s, uint8_t out[4]) {
  out[0] = (s.dwState & DW_STATE_RUNNING) ? XPRG_DW_STATE_RUNNING
                                          : XPRG_DW_STATE_STOPPED;
  out[1] = s.dwStopCause;
  out[2] = (uint8_t)(s.dwPc >> 8);
  out[3] = (uint8_t)(s.dwPc & 0xFF);
}

// Wait for a running target stop and refresh the cached architectural PC.
// Returns OK with status record in out; if still running after waitMs the
// state byte is RUNNING (no protocol error).
uint8_t waitStopAndUpdate(Session& s, uint16_t waitMs, bool abortOnSerial,
                          uint8_t out[4]) {
  if (!(s.dwState & DW_STATE_RUNNING)) {
    buildStatus(s, out);
    return XPRG_ERR_OK;
  }
  if (waitMs == 0) {
    buildStatus(s, out);
    return XPRG_ERR_OK;
  }
  bool stopped = false;
  uint8_t err = receiveStopSync(s, waitMs, abortOnSerial, stopped);
  if (err != XPRG_ERR_OK) return err;
  if (!stopped) {
    buildStatus(s, out);
    return XPRG_ERR_OK;
  }
  const bool wasHwbp = (s.dwState & DW_STATE_RUN_HWBP) != 0;
  uint16_t pc = s.dwPc;
  err = readWirePc(s, pc);
  if (err != XPRG_ERR_OK) return err;
  s.dwStopCause = (wasHwbp && (s.dwState & DW_STATE_HWBP_VALID) &&
                   pc == s.dwHwbp)
                      ? XPRG_DW_CAUSE_HWBP
                      : XPRG_DW_CAUSE_STOP;
  s.dwState &= (uint8_t)~DW_STATE_RUN_HWBP;
  buildStatus(s, out);
  return XPRG_ERR_OK;
}

// Send execution context (0x60/0x40 or 0x61/0x41), optional D1 comparator,
// D0 word PC, then a flow-control byte (0x30 GO or 0x31 STEP).
uint8_t sendExecContext(Session& s, uint8_t flags, bool useHwbp,
                        uint8_t flowCmd) {
  if (!(s.dwState & DW_STATE_PC_VALID)) return XPRG_ERR_FAILED;
  uint8_t cfg = (flags & XPRG_DW_FLAG_TIMERS) ? kExecCfgTimers
                                              : kExecCfgNoTimers;
  if (useHwbp) cfg = (uint8_t)(cfg | 0x01u);  // 0x61 / 0x41
  uint8_t err = sendByte(s, cfg);
  if (err != XPRG_ERR_OK) return err;
  if (useHwbp) {
    err = sendD(s, 0x01, s.dwHwbp);
    if (err != XPRG_ERR_OK) return err;
  }
  err = sendD(s, 0x00, s.dwPc);
  if (err != XPRG_ERR_OK) return err;
  return sendByte(s, flowCmd);
}

uint8_t haltTarget(Session& s) {
  if (!(s.dwState & DW_STATE_RUNNING)) return XPRG_ERR_OK;
  pinRelease();
  pinDriveLow();
  halDelayMs(kBreakMs);
  pinRelease();
  bool stopped = false;
  uint8_t err = receiveStopSync(s, kHaltTimeoutMs, false, stopped);
  if (err != XPRG_ERR_OK) return err;
  if (!stopped) return XPRG_ERR_TIMEOUT;
  uint16_t pc = s.dwPc;
  err = readWirePc(s, pc);
  if (err != XPRG_ERR_OK) return err;
  s.dwStopCause = XPRG_DW_CAUSE_STOP;
  s.dwState &= (uint8_t)~DW_STATE_RUN_HWBP;
  return XPRG_ERR_OK;
}

uint8_t debugContinueCommon(Session& s, uint8_t flags, bool useHwbp,
                            uint16_t waitMs, uint8_t out[4]) {
  if (flags & (uint8_t)~(XPRG_DW_FLAG_TIMERS | XPRG_DW_FLAG_HWBP)) {
    return XPRG_ERR_ILLEGAL_PARAM;
  }
  if (waitMs > kMaxWaitMs) return XPRG_ERR_ILLEGAL_PARAM;
  if (s.dwState & DW_STATE_RUNNING) return XPRG_ERR_FAILED;
  useHwbp = useHwbp || ((flags & XPRG_DW_FLAG_HWBP) != 0);
  if (useHwbp && !(s.dwState & DW_STATE_HWBP_VALID)) return XPRG_ERR_FAILED;
  uint8_t err = sendExecContext(s, flags, useHwbp, kCmdGoRun);
  if (err != XPRG_ERR_OK) return err;
  s.dwState |= DW_STATE_RUNNING;
  s.dwState &= (uint8_t)~(DW_STATE_PC_DIRTY | DW_STATE_AFTER_BREAK);
  if (useHwbp) s.dwState |= DW_STATE_RUN_HWBP;
  else s.dwState &= (uint8_t)~DW_STATE_RUN_HWBP;
  s.dwStopCause = XPRG_DW_CAUSE_STOP;
  return waitStopAndUpdate(s, waitMs, true, out);
}

void clearSession(Session& s) {
  s.progMode = STK_PROGMODE_NONE;
  progDbClearSelection(s);
  s.dwBitUs = 0;
  s.dwState = 0;
  s.dwStopCause = XPRG_DW_CAUSE_STOP;
  s.dwPc = 0;
  s.dwHwbp = 0;
}

// Probe a candidate DWDR I/O address by executing OUT addr,r0 offline via D2
// and waiting for the one-byte DWDR response. A wrong (reserved) I/O address
// produces no response (bounded timeout). The architectural PC is restored
// with D0 afterwards so entry PC tracking is unchanged.
uint8_t probeDwdrAddr(Session& s, uint8_t addr) {
  markPcDirty(s);
  uint8_t err = sendByte(s, kCmdMemMode);
  if (err != XPRG_ERR_OK) return err;
  err = sendD(s, 0x02, instrOut(addr, 0));
  if (err != XPRG_ERR_OK) return err;
  err = sendByte(s, kCmdSingleStep);
  if (err != XPRG_ERR_OK) return err;
  uint8_t value = 0;
  err = receiveByte(s, value);
  if ((s.dwState & DW_STATE_PC_VALID) != 0) {
    if (sendD(s, 0x00, s.dwPc) == XPRG_ERR_OK) {
      s.dwState &= (uint8_t)~(DW_STATE_PC_DIRTY | DW_STATE_AFTER_BREAK);
    }
  }
  return err;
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
  // Enter BREAK stops the CPU; F0 returns PC+1 after the stop (corrected).
  s.dwState = DW_STATE_AFTER_BREAK;
  s.dwStopCause = XPRG_DW_CAUSE_STOP;
  uint16_t pc = 0;
  err = readWirePc(s, pc);
  if (err != XPRG_ERR_OK) {
    pinRelease();
    zifMode(XPROG_PIN_VCC, HAL_INPUT);
    clearSession(s);
    return err;
  }
  // Read the debugWIRE signature (0xF3: returns sig2, sig3; byte0 is
  // implicitly 0x1E, matching pickit5.c) and auto-configure the session from
  // the built-in classic-AVR table unless the host supplied overrides.
  uint8_t sig[3] = {0, 0, 0};
  err = readSignature(s, sig);
  if (err != XPRG_ERR_OK) {
    pinRelease();
    zifMode(XPROG_PIN_VCC, HAL_INPUT);
    clearSession(s);
    return err;
  }
  uint16_t idx = 0;
  if (progDbFindDebugWireBySignature(sig[0], sig[1], sig[2], &idx)) {
    progDbApplyDebugWire(s, idx);
    if (s.dwDwdrAltAddr != 0 && s.dwDwdrAltAddr != s.dwDwdrAddr) {
      // Same signature reported by two parts with different DWDR I/O
      // addresses (ATtiny2313 vs ATtiny2313A). Probe each reserved address
      // with OUT DWDR,r0; only the real DWDR returns a byte. Restore the
      // architecture PC via D0 after each probe (single-step advances PC).
      const uint8_t primary = s.dwDwdrAddr;
      const uint8_t alt = s.dwDwdrAltAddr;
      if (probeDwdrAddr(s, primary) == XPRG_ERR_OK) {
        s.dwDwdrAltAddr = 0;
      } else if (probeDwdrAddr(s, alt) == XPRG_ERR_OK) {
        s.dwDwdrAddr = alt;
        s.dwDwdrAltAddr = 0;
      } else {
        s.dwDwdrAltAddr = 0;
      }
    }
  }
  return XPRG_ERR_OK;
}

uint8_t dwLeave(Session& s) {
  const bool active = (s.progMode == STK_PROGMODE_DEBUGWIRE);
  if (!active) {
    clearSession(s);  // idempotent and pin-silent before ENTER
    return XPRG_ERR_OK;
  }
  uint8_t err = XPRG_ERR_OK;
  if ((s.dwState & DW_STATE_RUNNING) && s.dwBitUs >= kMinBitUs) {
    (void)haltTarget(s);  // stop a running target before 0x06
  }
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
  if (s.dwState & DW_STATE_RUNNING) return XPRG_ERR_FAILED;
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
    case XPRG_MEM_TYPE_EEPROM: {
      if (!eepromConfigured(s) || !addrFits(address, len)) {
        return XPRG_ERR_FAILED;
      }
      // Host-configured page grouping. Classic AVR CPU EEPROM exposes only
      // byte programming via EEAR/EEDR/EECR (no CPU page buffer; the 4/8-byte
      // page buffer belongs to parallel/SPI/JTAG programming, which debugWIRE
      // cannot reach), so each page chunk is committed as byte EEMPE/EEPE
      // operations with EEPE ready polling; unaligned/partial pages need no
      // read-modify-write because an EEPROM byte write erases only that byte.
      uint16_t pageSize = s.dwEepPageSize;
      if (pageSize < 2) pageSize = 1;
      uint16_t done = 0;
      while (done < len) {
        const uint16_t curAddr = (uint16_t)(address + done);
        const uint16_t off = (uint16_t)(curAddr & (pageSize - 1u));
        uint16_t chunk = (uint16_t)(pageSize - off);
        if (chunk > (uint16_t)(len - done)) chunk = (uint16_t)(len - done);
        for (uint16_t i = 0; i < chunk; i++) {
          const uint8_t err =
              writeEepromByte(s, (uint16_t)(curAddr + i), data[done + i]);
          if (err != XPRG_ERR_OK) return err;
        }
        done = (uint16_t)(done + chunk);
      }
      return XPRG_ERR_OK;
    }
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
  if (s.dwState & DW_STATE_RUNNING) return XPRG_ERR_FAILED;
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

namespace {
// First word of classic AVR two-word instructions: LDS/STS/JMP/CALL
// (dw-link mkwii.cpp twoWordInstr; offline D2 execution would fetch the
// second word from flash, so EXEC_INSTR rejects them).
bool isTwoWordOpcode(uint16_t op) {
  return ((op & (uint16_t)~0x01F0u) == 0x9000u) ||
         ((op & (uint16_t)~0x01F0u) == 0x9200u) ||
         ((op & 0xFE0Eu) == 0x940Cu) || ((op & 0xFE0Eu) == 0x940Eu);
}
}  // namespace

uint8_t dwDebugCommand(Session& s, uint8_t subcmd, const uint8_t* req,
                       uint16_t reqLen, uint8_t* out, uint8_t& outLen) {
  outLen = 0;
  if (s.progMode != STK_PROGMODE_DEBUGWIRE || s.dwBitUs < kMinBitUs) {
    return XPRG_ERR_FAILED;
  }
  switch (subcmd) {
    case XPRG_CMD_DW_GET_STATUS:
      if (reqLen != 0) return XPRG_ERR_FAILED;
      buildStatus(s, out);
      outLen = 4;
      return XPRG_ERR_OK;

    case XPRG_CMD_DW_HALT: {
      if (reqLen != 0) return XPRG_ERR_FAILED;
      const uint8_t err = haltTarget(s);
      if (err != XPRG_ERR_OK) return err;
      buildStatus(s, out);
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_DW_CONTINUE: {
      if (reqLen != 3) return XPRG_ERR_FAILED;
      const uint8_t flags = req[0];
      const uint16_t waitMs =
          (uint16_t)(((uint16_t)req[1] << 8) | req[2]);
      const uint8_t err =
          debugContinueCommon(s, flags, false, waitMs, out);
      if (err != XPRG_ERR_OK) return err;
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_DW_STEP: {
      if (reqLen != 1) return XPRG_ERR_FAILED;
      const uint8_t flags = req[0];
      if (flags & (uint8_t)~XPRG_DW_FLAG_TIMERS) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      if (s.dwState & DW_STATE_RUNNING) return XPRG_ERR_FAILED;
      if (!(s.dwState & DW_STATE_PC_VALID)) return XPRG_ERR_FAILED;
      uint8_t err = sendExecContext(s, flags, false, kCmdStepRun);
      if (err != XPRG_ERR_OK) return err;
      s.dwState |= DW_STATE_RUNNING;
      s.dwState &= (uint8_t)~(DW_STATE_PC_DIRTY | DW_STATE_AFTER_BREAK |
                              DW_STATE_RUN_HWBP);
      s.dwStopCause = XPRG_DW_CAUSE_STOP;
      err = waitStopAndUpdate(s, kStepTimeoutMs, false, out);
      if (err != XPRG_ERR_OK) return err;
      if (out[0] == XPRG_DW_STATE_RUNNING) return XPRG_ERR_TIMEOUT;
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_DW_RESET: {
      if (reqLen != 0) return XPRG_ERR_FAILED;
      if (s.dwState & DW_STATE_RUNNING) {
        uint8_t err = haltTarget(s);
        if (err != XPRG_ERR_OK) return err;
      }
      uint8_t err = sendByte(s, kCmdReset);
      if (err != XPRG_ERR_OK) return err;
      bool stopped = false;
      err = receiveStopSync(s, kHaltTimeoutMs, false, stopped);
      if (err != XPRG_ERR_OK) return err;
      if (!stopped) return XPRG_ERR_TIMEOUT;
      s.dwState |= DW_STATE_AFTER_BREAK;
      uint16_t pc = 0;
      err = readWirePc(s, pc);
      if (err != XPRG_ERR_OK) return err;
      s.dwState &= (uint8_t)~DW_STATE_RUN_HWBP;
      s.dwStopCause = XPRG_DW_CAUSE_RESET;
      buildStatus(s, out);
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_DW_READ_PC: {
      if (reqLen != 0) return XPRG_ERR_FAILED;
      if (s.dwState & DW_STATE_RUNNING) return XPRG_ERR_FAILED;
      if (s.dwState & DW_STATE_PC_DIRTY) {
        if (!(s.dwState & DW_STATE_PC_VALID)) return XPRG_ERR_FAILED;
        uint8_t err = sendD(s, 0x00, s.dwPc);  // restore clobbered D0
        if (err != XPRG_ERR_OK) return err;
        s.dwState &= (uint8_t)~(DW_STATE_PC_DIRTY | DW_STATE_AFTER_BREAK);
      }
      uint16_t pc = 0;
      const uint8_t err = readWirePc(s, pc);
      if (err != XPRG_ERR_OK) return err;
      out[0] = (uint8_t)(pc >> 8);
      out[1] = (uint8_t)(pc & 0xFF);
      outLen = 2;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_DW_WRITE_PC: {
      if (reqLen != 2) return XPRG_ERR_FAILED;
      if (s.dwState & DW_STATE_RUNNING) return XPRG_ERR_FAILED;
      const uint16_t pc = (uint16_t)(((uint16_t)req[0] << 8) | req[1]);
      const uint8_t err = sendD(s, 0x00, pc);
      if (err != XPRG_ERR_OK) return err;
      s.dwPc = pc;
      s.dwState |= DW_STATE_PC_VALID;
      s.dwState &= (uint8_t)~(DW_STATE_PC_DIRTY | DW_STATE_AFTER_BREAK);
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_DW_RUN_TO: {
      if (reqLen != 5) return XPRG_ERR_FAILED;
      const uint8_t flags = req[0];
      if (flags & (uint8_t)~XPRG_DW_FLAG_TIMERS) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      const uint16_t addr =
          (uint16_t)(((uint16_t)req[1] << 8) | req[2]);
      const uint16_t waitMs =
          (uint16_t)(((uint16_t)req[3] << 8) | req[4]);
      if (waitMs > kMaxWaitMs) return XPRG_ERR_ILLEGAL_PARAM;
      if (s.dwState & DW_STATE_RUNNING) return XPRG_ERR_FAILED;
      s.dwHwbp = addr;
      s.dwState |= DW_STATE_HWBP_VALID;
      const uint8_t err =
          debugContinueCommon(s, flags, true, waitMs, out);
      if (err != XPRG_ERR_OK) return err;
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_DW_SET_HWBP: {
      if (reqLen != 2) return XPRG_ERR_FAILED;
      if (s.dwState & DW_STATE_RUNNING) return XPRG_ERR_FAILED;
      const uint16_t addr =
          (uint16_t)(((uint16_t)req[0] << 8) | req[1]);
      const uint8_t err = sendD(s, 0x01, addr);
      if (err != XPRG_ERR_OK) return err;
      s.dwHwbp = addr;
      s.dwState |= DW_STATE_HWBP_VALID;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_DW_GET_HWBP: {
      if (reqLen != 0) return XPRG_ERR_FAILED;
      if (s.dwState & DW_STATE_RUNNING) return XPRG_ERR_FAILED;
      uint16_t val = 0;
      const uint8_t err = readWireWord(s, kCmdReadBp, val);
      if (err != XPRG_ERR_OK) return err;
      out[0] = (uint8_t)(val >> 8);
      out[1] = (uint8_t)(val & 0xFF);
      outLen = 2;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_DW_EXEC_INSTR: {
      if (reqLen != 2) return XPRG_ERR_FAILED;
      if (s.dwState & DW_STATE_RUNNING) return XPRG_ERR_FAILED;
      if (!(s.dwState & DW_STATE_PC_VALID)) return XPRG_ERR_FAILED;
      const uint16_t op = (uint16_t)(((uint16_t)req[0] << 8) | req[1]);
      if (op == 0x9598u || isTwoWordOpcode(op)) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      uint8_t err = sendD(s, 0x00, s.dwPc);
      if (err != XPRG_ERR_OK) return err;
      err = sendD(s, 0x02, op);
      if (err != XPRG_ERR_OK) return err;
      err = sendByte(s, kCmdSingleStep);
      if (err != XPRG_ERR_OK) return err;
      s.dwState |= DW_STATE_AFTER_BREAK;  // PC advances: F0 returns new PC+1
      uint16_t pc = 0;
      err = readWirePc(s, pc);
      if (err != XPRG_ERR_OK) return err;
      s.dwState &= (uint8_t)~DW_STATE_RUN_HWBP;
      s.dwStopCause = XPRG_DW_CAUSE_STOP;
      buildStatus(s, out);
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_DW_WAIT_STOP: {
      if (reqLen != 2) return XPRG_ERR_FAILED;
      const uint16_t waitMs =
          (uint16_t)(((uint16_t)req[0] << 8) | req[1]);
      if (waitMs > kMaxWaitMs) return XPRG_ERR_ILLEGAL_PARAM;
      const uint8_t err = waitStopAndUpdate(s, waitMs, true, out);
      if (err != XPRG_ERR_OK) return err;
      outLen = 4;
      return XPRG_ERR_OK;
    }

    default:
      return XPRG_ERR_FAILED;
  }
}
