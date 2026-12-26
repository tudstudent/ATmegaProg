/*
  jtag_ocd.cpp
  part of ATmegaProg

  Classic AVR JTAG OCD debugger engine.  Primary wire sources:
    * Atmel datasheets ATmega128 (doc2467) / ATmega64A / ATmega16 / ATmega32
      "JTAG Interface and On-chip Debug System": ARESET/RUN/EXEC/OCD
      PRIVATE0..3 instructions 0x08..0x0B, 4-bit IR, OCDR and the four
      comparator architecture.
    * AVR060 "JTAG ICE Communication Protocol" (2524B-AVR-12/03): break
      comparator roles (PSB0/PSB1/PDMSB/PDSB), data break modes, range mask,
      Read/Write PC and break-cause semantics.
    * FreeICE "AVR JTAG OCD (Private) Commands" (2003) and FreeICE JOSMA
      JTAGICE spy traces: IR 0x08/0x09/0x0A/0x0B/0x0C wire sequences,
      21-bit OCD register write (bit20 RW, bits19..16 address, bits15..0
      data), 5-bit read latch + 16-bit read, OCDR readback register 0xC,
      control register 0xD bit15 enable, 0xFFFF0000 PC read, execute AVR
      instruction TDO/TDI ordering.
    * Cornell ATmega644 JTAG Debugger: register/OCD/instruction sequences and
      0xFFFF0000 PC read/word-PC scaling, IJMP PC restore notes.
    * PyAvrOCD jtag1backend measured break status bits (X=bit2, Y=bit3,
      PSB0=bit5, step=bit7) used with AVR Studio traces (flow bit6, data
      break encodings 00/01/10/11) to complete the BCR/BSR bit map.

  Genuine silicon limits (documented in docs/protocol-reference.md):
    * Classic AVR JTAG debug has four comparator slots (PSB0, PSB1, PDMSB,
      PDSB); PDMSB doubles as the range mask for PDSB when BCR.BMASK is set,
      so range mode is mutually exclusive with using PDMSB as an independent
      comparator (ATmega128 datasheet pages 249-250, AVR060 pages 14-15).
    * OCDEN fuse must be programmed and lock bits clear for OCD to operate
      (ATmega128 datasheet page 250); otherwise Force Break/OCD are disabled.
    * 16-bit word PC model: repo-cited AVR060 "JTAG ICE Communication
      Protocol" pp. 4-5 documents the JTAG ICE PC as 16 bits (high byte
      ignored on write, read as zero); repo-cited FreeICE notes record raw
      OCD IR 0x0A reading PC as 0xFFFF0000 SDR and BCR bit14 as the +4/+2
      break PC-read offset selector (not a 24-bit PC select; repo-cited
      measurement, not independently re-verified); repo-cited ATmega2560
      datasheet §27.6 documents PRIVATE0..3 only as private instructions
      with no OCD register/PC map or EIND extension (EIND applies only to
      EIJMP/EICALL), and PyAvrOCD's MKI_PARTS excludes ATmega2560. The
      firmware keeps the 16-bit word PC model and implements no 24-bit
      PC/EIND extension; 2-word JMP writes reach the full 0x0000..0xFFFF
      word address range, and >128 KiB parts carry SPM_PC=0 so top-page OCD
      flash writes fail cleanly.
*/

#include "../config.h"

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../programmer/session.h"
#include "jtag_tap.h"
#include "jtag_ocd.h"
#include "prog_device_apply.h"
#include "prog_device_db.h"

namespace {

// Classic AVR JTAG instruction register opcodes (4-bit IR).
const uint8_t kIrForceBreak = 0x08;  // PRIVATE0: Force Break (freeice)
const uint8_t kIrRun = 0x09;         // PRIVATE1: Run (freeice)
const uint8_t kIrExecInstr = 0x0A;   // PRIVATE2: Execute AVR instruction
const uint8_t kIrOcdAccess = 0x0B;   // PRIVATE3: Access OCD registers
const uint8_t kIrAvrReset = 0x0C;    // AVR_RESET (datasheets)

// OCD register addresses (freeice AVR-OCD-Documentation / AVR Studio).
const uint8_t kOcdRegPsb0 = 0x0;
const uint8_t kOcdRegPsb1 = 0x1;
const uint8_t kOcdRegPdmsb = 0x2;
const uint8_t kOcdRegPdsb = 0x3;
const uint8_t kOcdRegBcr = 0x8;
const uint8_t kOcdRegBsr = 0x9;
const uint8_t kOcdRegOcdr = 0xC;
const uint8_t kOcdRegCtrl = 0xD;

// Break Control Register bits (ATmega16 AVR Studio traces + Cornell/AVR060).
const uint16_t kBcrRuntimer = 0x8000;  // timers run while stopped
// BCR bit14: FreeICE-recorded break PC-read offset selector (+4 vs +2 for
// two-word instructions; repo-cited, not independently re-verified), NOT a
// 24-bit PC select; no 24-bit PC/EIND extension is implemented (see top
// comment).
const uint16_t kBcrBreakPcOffset = 0x4000;
const uint16_t kBcrEnStep = 0x2000;    // single step
const uint16_t kBcrEnFlow = 0x1000;    // break on change of program flow
const uint16_t kBcrEnPsb0 = 0x0800;    // comparator PSB0 enable
const uint16_t kBcrEnPsb1 = 0x0400;    // comparator PSB1 enable
const uint16_t kBcrBmask = 0x0200;     // PDMSB is PDSB range mask
const uint16_t kBcrEnPdmsb = 0x0100;   // comparator X (PDMSB) enable
const uint16_t kBcrEnPdsb = 0x0080;    // comparator Y (PDSB) enable
const uint16_t kBcrPdmsbMode = 0x0060; // X comparator mode bits 6:5
const uint16_t kBcrPdsbMode = 0x0018;  // Y comparator mode bits 4:3

// Break Status Register bits (freeice/Cornell + PyAvrOCD measured bits).
const uint16_t kBsrSoft = 0x0001;      // AVR BREAK instruction (0x9598)
const uint16_t kBsrForce = 0x0002;     // Force Break instruction 0x08
const uint16_t kBsrPdmsb = 0x0004;     // comparator X (PDMSB) match
const uint16_t kBsrPdsb = 0x0008;      // comparator Y (PDSB) match
const uint16_t kBsrPsb1 = 0x0010;      // comparator PSB1 match
const uint16_t kBsrPsb0 = 0x0020;      // comparator PSB0 match
const uint16_t kBsrFlow = 0x0040;      // break on change of flow
const uint16_t kBsrStep = 0x0080;      // single-step break

// Control/Status register 0xD bits.
const uint16_t kCtrlEnOcdr = 0x8000;

// Timeouts.
const uint16_t kHaltTimeoutMs = 1000;
const uint16_t kStepTimeoutMs = 2000;
const uint16_t kResetTimeoutMs = 1000;
const uint16_t kMaxWaitMs = 60000;

// Classic AVR opcodes used for CPU-internal debug access.
const uint16_t kOpSpm = 0x95E8;
const uint16_t kOpAdiwR30Inc2 = 0x9632;  // adiw r30, 2
const uint16_t kOpLpmR0ZPlus = 0x9005;   // lpm r0, Z+
const uint16_t kOpElpmR0ZPlus = 0x9007;  // elpm r0, Z+ (RAMPZ:Z)
const uint16_t kOpLdR16X = 0x910C;       // ld r16, X
const uint16_t kOpStXR16 = 0x930C;       // st X, r16
const uint16_t kOpJmp = 0x940C;          // jmp k (2-word)
const uint16_t kOpIjmp = 0x9409;         // ijmp (1-word)
const uint16_t kOpBreak = 0x9598;        // break

// SPMCSR command bits (classic AVR datasheets; same as debugWIRE).
const uint8_t kSpmcsrPgerS = 0x03;     // SPMEN | PGERS
const uint8_t kSpmcsrPgwrt = 0x05;     // SPMEN | PGWRT
const uint8_t kSpmcsrSpen = 0x01;      // SPMEN
const uint8_t kSpmcsrRwwsre = 0x11;    // SPMEN | RWWSRE

uint16_t opOut(uint8_t ioAddr, uint8_t reg) {
  return (uint16_t)(0xB800u | (((uint16_t)(ioAddr & 0x30u)) << 5) |
                    (((uint16_t)(reg & 0x1Fu)) << 4) | (ioAddr & 0x0Fu));
}

uint16_t opIn(uint8_t reg, uint8_t ioAddr) {
  return (uint16_t)(0xB000u | (((uint16_t)(ioAddr & 0x30u)) << 5) |
                    (((uint16_t)(reg & 0x1Fu)) << 4) | (ioAddr & 0x0Fu));
}

uint16_t opLdi(uint8_t reg, uint8_t value) {
  return (uint16_t)(0xE000u | (((uint16_t)(value & 0xF0u)) << 4) |
                    (((uint16_t)(reg - 16u)) << 4) | (value & 0x0Fu));
}

uint16_t opMov(uint8_t rd, uint8_t rr) {
  return (uint16_t)(0x2C00u | (((uint16_t)(rr & 0x10u)) << 5) |
                    (((uint16_t)(rd & 0x10u)) << 4) |
                    (((uint16_t)(rd & 0x0Fu)) << 4) | (rr & 0x0Fu));
}

// ---- low-level TAP / OCD register primitives ------------------------------
// Keep TAP scans in Update-IR/Update-DR. Only an instruction-execute scan
// ending in Run-Test/Idle queues an opcode; the next scan's first RTI TCK
// executes it. This matches the classic AVR OCD timing and avoids unintended
// PC movement from extra Run-Test/Idle cycles (ATmega64A OCD revision 2).
void ocdIr(Session& s, uint8_t ir) {
  (void)jtagIrScanBitsEnd(s, ir, 4, false);
}

void ocdDr(Session& s, uint32_t in, uint8_t bits, uint32_t* out,
           bool endIdle) {
  jtagDrScanEnd(s, in, bits, out, endIdle);
}

uint8_t readOcdrByte(Session& s, uint8_t& value);

uint8_t ocdWriteReg(Session& s, uint8_t reg, uint16_t value) {
  ocdIr(s, kIrOcdAccess);
  uint32_t in = 0x100000u | ((uint32_t)(reg & 0x0Fu) << 16) | value;
  ocdDr(s, in, 21, 0, false);
  return XPRG_ERR_OK;
}

uint8_t ocdReadReg(Session& s, uint8_t reg, uint16_t& value) {
  ocdIr(s, kIrOcdAccess);
  // IR 0x0B selects a 21-bit DR: bit20=RW, bits19..16=register, bits15..0=data.
  // A read is two 21-bit scans; each scan returns the result of the scan
  // before it. After reading reg C (OCDR) the second scan must address reg 0
  // so a pending OCDR read is not left armed.
  const uint32_t cmd = (uint32_t)(reg & 0x0Fu) << 16;
  uint32_t r = 0;
  ocdDr(s, cmd, 21, 0, false);
  ocdDr(s, (reg == kOcdRegOcdr) ? 0u : cmd, 21, &r, false);
  if (((r >> 16) & 0x1Fu) != (uint32_t)(reg & 0x0Fu)) {
    return XPRG_ERR_FAILED;
  }
  value = (uint16_t)(r & 0xFFFFu);
  return XPRG_ERR_OK;
}

// Queue one 16-bit AVR instruction and supply exactly `cycles` TCK cycles
// in Run-Test/Idle. Classic AVR OCD revision 2 executes the injected
// instruction cycle-by-cycle in Run-Test/Idle; each extra cycle after the
// instruction completes moves the stopped PC by one word. The routine ends
// in Update-IR with the instruction fully executed and no pending opcode.
uint8_t execN(Session& s, uint16_t opcode, uint8_t cycles) {
  if (cycles == 0) cycles = 1;
  ocdIr(s, kIrExecInstr);
  uint32_t r = 0;
  ocdDr(s, opcode, 16, &r, true);
  for (uint8_t i = 1; i < cycles; i++) {
    (void)jtagIrScanBitsEnd(s, kIrExecInstr, 4, true);
  }
  ocdIr(s, kIrExecInstr);
  return XPRG_ERR_OK;
}

uint8_t exec16(Session& s, uint16_t opcode) {
  return execN(s, opcode, 1);
}

uint8_t readRegRaw(Session& s, uint8_t reg, uint8_t& value) {
  uint8_t err = exec16(s, opOut(s.jtagOcdOcdrAddr, reg));
  if (err != XPRG_ERR_OK) return err;
  return readOcdrByte(s, value);
}

bool spmcsrConfigured(const Session& s) {
  return (s.jtagOcdSpmcsrAddr != 0 && s.jtagOcdSpmcsrAddr <= 0x3F) ||
         s.jtagOcdSpmcsrData != 0;
}

// Write SPMCSR (r16 = value). Classic parts place SPMCSR in low I/O space
// (OUT), while ATmega64/128-class parts place it in extended I/O at data
// address 0x68 (I/O 0x48, not addressable by OUT), written with STS.
uint8_t writeSpmcsr(Session& s, uint8_t value) {
  uint8_t err = exec16(s, opLdi(16, value));
  if (err != XPRG_ERR_OK) return err;
  if (s.jtagOcdSpmcsrData != 0) {
    // Extended-I/O SPMCSR (data address >= 0x60): use X pointer + one-word
    // ST X,r16 instead of the 2-word STS, which OCD revision 2 cannot inject
    // as a single one-word execute scan.
    uint8_t err2 = exec16(s, opLdi(27, (uint8_t)(s.jtagOcdSpmcsrData >> 8)));
    if (err2 != XPRG_ERR_OK) return err2;
    err2 = exec16(s, opLdi(26, (uint8_t)(s.jtagOcdSpmcsrData & 0xFF)));
    if (err2 != XPRG_ERR_OK) return err2;
    return execN(s, kOpStXR16, 2);
  }
  if (s.jtagOcdSpmcsrAddr == 0 || s.jtagOcdSpmcsrAddr > 0x3F) {
    return XPRG_ERR_FAILED;
  }
  return exec16(s, opOut(s.jtagOcdSpmcsrAddr, 16));
}

uint8_t readPcHardware(Session& s, uint16_t& pc) {
  ocdIr(s, kIrExecInstr);
  // Rev2 PC field: 32-bit shift of 0xFFFF0000; captured low 16 TDO bits.
  // After a RUN/break/step stop the field is architectural PC+1; after a
  // debugger PC write (IJMP sequence) it is exact.
  uint32_t r = 0;
  ocdDr(s, 0xFFFF0000u, 32, &r, false);
  pc = (uint16_t)(r & 0xFFFFu);
  return XPRG_ERR_OK;
}

uint8_t readPcActual(Session& s, uint16_t& pc) {
  uint16_t raw = 0;
  const uint8_t err = readPcHardware(s, raw);
  if (err != XPRG_ERR_OK) return err;
  pc = s.jtagOcdPcBias ? (uint16_t)(raw - 1u) : raw;
  return XPRG_ERR_OK;
}

// Set the word PC using only one-word instructions. Loading Z with
// target-2, IJMP, then reloading r31/r30 lands at target with both Z
// registers restored.
uint8_t writePcPreserveZ(Session& s, uint16_t wordPc, uint8_t r31v,
                         uint8_t r30v) {
  const uint16_t z = (uint16_t)(wordPc - 2u);
  uint8_t err = exec16(s, opLdi(31, (uint8_t)(z >> 8)));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(30, (uint8_t)(z & 0xFF)));
  if (err != XPRG_ERR_OK) return err;
  err = execN(s, kOpIjmp, 2);
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(31, r31v));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(30, r30v));
  if (err == XPRG_ERR_OK) s.jtagOcdPcBias = 0;
  return err;
}

// Set the word PC and leave Z holding the target address (caller restores
// all CPU state afterwards).
uint8_t writePcClobberZ(Session& s, uint16_t wordPc) {
  uint8_t err = exec16(s, opLdi(31, (uint8_t)(wordPc >> 8)));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(30, (uint8_t)(wordPc & 0xFF)));
  if (err != XPRG_ERR_OK) return err;
  err = execN(s, kOpIjmp, 2);
  if (err == XPRG_ERR_OK) s.jtagOcdPcBias = 0;
  return err;
}

uint8_t writePcHardware(Session& s, uint16_t wordPc) {
  uint8_t r30 = 0, r31 = 0;
  uint8_t err = readRegRaw(s, 30, r30);
  if (err != XPRG_ERR_OK) return err;
  err = readRegRaw(s, 31, r31);
  if (err != XPRG_ERR_OK) return err;
  return writePcPreserveZ(s, wordPc, r31, r30);
}

uint8_t forceBreak(Session& s) {
  ocdIr(s, kIrForceBreak);
  s.jtagOcdPcBias = 1;
  return XPRG_ERR_OK;
}

uint8_t runTarget(Session& s) {
  ocdIr(s, kIrRun);
  s.jtagOcdPcBias = 1;
  return XPRG_ERR_OK;
}

uint8_t enableOcdr(Session& s) {
  uint16_t d = 0;
  uint8_t err = ocdReadReg(s, kOcdRegCtrl, d);
  if (err != XPRG_ERR_OK) return err;
  return ocdWriteReg(s, kOcdRegCtrl,
                     (uint16_t)(kCtrlEnOcdr | (d & 0x000Fu)));
}

uint8_t readOcdrByte(Session& s, uint8_t& value) {
  uint16_t v = 0;
  uint8_t err = ocdReadReg(s, kOcdRegOcdr, v);
  if (err != XPRG_ERR_OK) return err;
  value = (uint8_t)((v >> 8) & 0xFFu);
  return XPRG_ERR_OK;
}

bool ocdrConfigured(const Session& s) {
  return s.jtagOcdOcdrAddr != 0 && s.jtagOcdOcdrAddr <= 0x3F;
}

bool eepromConfigured(const Session& s) {
  return ocdrConfigured(s) && s.jtagOcdEepRegs[0] != 0 &&
         s.jtagOcdEepRegs[1] != 0 && s.jtagOcdEepRegs[2] != 0 &&
         s.jtagOcdEepRegs[3] != 0;
}

bool addrFits(uint32_t addr, uint32_t len) {
  return addr <= 0xFFFFu && len <= 0x10000u - addr;
}

bool flashAddrFits(const Session& s, uint32_t addr, uint32_t len) {
  if (addr > 0xFFFFFFu) return false;
  if (len > 0x1000000u - addr) return false;
  if (addr + len > 0x10000u && s.jtagOcdRampzAddr == 0) return false;
  return true;
}

uint8_t instructionCycles(uint16_t op) {
  // Exact ATmega64A cycle counts for opcodes the debugger injects/accepts.
  if (op == kOpIjmp || op == kOpAdiwR30Inc2 || op == kOpLdR16X ||
      op == kOpStXR16) return 2;
  if (op == 0x9409u || op == 0x9519u) return 2;      // ijmp/eijmp
  if ((op & 0xFE0Eu) == 0x940Cu || (op & 0xFE0Eu) == 0x940Eu) return 3;
  if ((op & 0xF000u) == 0xC000u) return 2;            // rjmp
  if ((op & 0xFC00u) == 0x2C00u) return 1;            // mov
  if ((op & 0xF800u) == 0xB800u || (op & 0xF800u) == 0xB000u) return 1;
  if (op == kOpSpm) return 4;
  return 1;
}

bool isTwoWordOpcode(uint16_t op) {
  return ((op & (uint16_t)~0x01F0u) == 0x9000u) ||
         ((op & (uint16_t)~0x01F0u) == 0x9200u) ||
         ((op & 0xFE0Eu) == 0x940Cu) || ((op & 0xFE0Eu) == 0x940Eu);
}

uint8_t causeFromBsr(uint16_t bsr, uint8_t fallback) {
  if (bsr & kBsrSoft) return XPRG_JTAG_CAUSE_SW_BREAK;
  if (bsr & (kBsrPdmsb | kBsrPdsb | kBsrPsb1 | kBsrPsb0)) {
    return XPRG_JTAG_CAUSE_HWBP;
  }
  if (bsr & kBsrStep) return XPRG_JTAG_CAUSE_STEP;
  if (bsr & kBsrFlow) return XPRG_JTAG_CAUSE_FLOW;
  if (bsr & kBsrForce) return XPRG_JTAG_CAUSE_FORCE;
  return fallback;
}

void buildStatus(const Session& s, uint8_t out[4]) {
  out[0] = s.jtagOcdState;
  out[1] = s.jtagOcdCause;
  out[2] = (uint8_t)(s.jtagOcdPc >> 8);
  out[3] = (uint8_t)(s.jtagOcdPc & 0xFF);
}

// Mode encoding for comparator bits: 00=data read, 01=data write,
// 10=data access, 11=program (ATmega16 AVR Studio traces BCR=0x4090/
// 0x4088/0x4898; AVR060 data read/write/access modes).
uint8_t modeToCode(uint8_t mode) {
  if (mode == XPRG_JTAG_BP_MODE_PROGRAM) return 3;
  if (mode == XPRG_JTAG_BP_MODE_DATA_READ) return 0;
  if (mode == XPRG_JTAG_BP_MODE_DATA_WRITE) return 1;
  if (mode == XPRG_JTAG_BP_MODE_DATA_ACCESS) return 2;
  return 0;
}

bool rangeMode(uint8_t mode) {
  return mode >= XPRG_JTAG_BP_MODE_PROGRAM_RANGE &&
         mode <= XPRG_JTAG_BP_MODE_DATA_ACCESS_RANGE;
}

uint8_t rangeBaseMode(uint8_t mode) {
  return (uint8_t)(mode - 4u);  // 5..8 -> 1..4
}

// Program comparator registers and BCR from Session breakpoint state.
// Optional extra comparator (used by RUN_TO temporary breakpoint) is passed
// as extraSlot 0..3 / extraAddr; extraSlot = -1 for the persistent config.
uint8_t programBreakpoints(Session& s, uint8_t flags, int8_t extraSlot,
                           uint16_t extraAddr) {
  uint16_t bcr = 0;
  if (flags & XPRG_JTAG_FLAG_TIMERS) bcr |= kBcrRuntimer;
  if (flags & XPRG_JTAG_FLAG_FLOW) bcr |= kBcrEnFlow;
  const bool range = rangeMode(s.jtagOcdBpMode[3]);

  for (uint8_t slot = 0; slot < 4; slot++) {
    const bool extra = (extraSlot >= 0 && (uint8_t)extraSlot == slot);
    const uint8_t mode = extra ? XPRG_JTAG_BP_MODE_PROGRAM
                               : s.jtagOcdBpMode[slot];
    const uint16_t addr = extra ? extraAddr : s.jtagOcdBpAddr[slot];
    if (slot == 0) {
      if (mode == XPRG_JTAG_BP_MODE_PROGRAM) {
        ocdWriteReg(s, kOcdRegPsb0, addr);
        bcr |= kBcrEnPsb0;
      }
    } else if (slot == 1) {
      if (mode == XPRG_JTAG_BP_MODE_PROGRAM) {
        ocdWriteReg(s, kOcdRegPsb1, addr);
        bcr |= kBcrEnPsb1;
      }
    } else if (slot == 2) {
      if (range) continue;  // PDMSB holds the PDSB range mask
      if (mode != XPRG_JTAG_BP_MODE_OFF) {
        ocdWriteReg(s, kOcdRegPdmsb, addr);
        bcr |= kBcrEnPdmsb;
        bcr |= (uint16_t)((uint16_t)modeToCode(mode) << 5);
      }
    } else {
      if (mode == XPRG_JTAG_BP_MODE_OFF) continue;
      if (rangeMode(mode)) {
        ocdWriteReg(s, kOcdRegPdmsb, s.jtagOcdBpMask[3]);
        ocdWriteReg(s, kOcdRegPdsb, addr);
        bcr |= (uint16_t)(kBcrBmask | kBcrEnPdsb);
        bcr |= (uint16_t)((uint16_t)modeToCode(rangeBaseMode(mode)) << 3);
      } else {
        ocdWriteReg(s, kOcdRegPdsb, addr);
        bcr |= kBcrEnPdsb;
        bcr |= (uint16_t)((uint16_t)modeToCode(mode) << 3);
      }
    }
  }
  return ocdWriteReg(s, kOcdRegBcr, bcr);
}

// ---- CPU context preservation ---------------------------------------------
struct CpuCtx {
  uint8_t regs[32];
  uint8_t sreg;
  uint8_t rampz;
  uint16_t sp;
  uint16_t pc;
};

uint8_t readIoToOcdr(Session& s, uint8_t ioAddr, uint8_t& value) {
  if (ioAddr > 0x3F) return XPRG_ERR_FAILED;
  uint8_t err = exec16(s, opIn(16, ioAddr));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opOut(s.jtagOcdOcdrAddr, 16));
  if (err != XPRG_ERR_OK) return err;
  return readOcdrByte(s, value);
}

uint8_t saveCtx(Session& s, CpuCtx& c) {
  if (!ocdrConfigured(s)) return XPRG_ERR_FAILED;
  if (s.jtagOcdSregAddr == 0 || s.jtagOcdSregAddr > 0x3F) {
    return XPRG_ERR_FAILED;
  }
  if (s.jtagOcdSplAddr == 0 || s.jtagOcdSplAddr > 0x3F) {
    return XPRG_ERR_FAILED;
  }
  uint8_t err = readPcActual(s, c.pc);
  if (err != XPRG_ERR_OK) return err;
  for (uint8_t i = 0; i < 32; i++) {
    err = exec16(s, opOut(s.jtagOcdOcdrAddr, i));
    if (err != XPRG_ERR_OK) return err;
    err = readOcdrByte(s, c.regs[i]);
    if (err != XPRG_ERR_OK) return err;
  }
  err = readIoToOcdr(s, s.jtagOcdSregAddr, c.sreg);
  if (err != XPRG_ERR_OK) return err;
  uint8_t spl = 0, sph = 0;
  err = readIoToOcdr(s, s.jtagOcdSplAddr, spl);
  if (err != XPRG_ERR_OK) return err;
  if (s.jtagOcdSphAddr != 0) {
    if (s.jtagOcdSphAddr > 0x3F) return XPRG_ERR_FAILED;
    err = readIoToOcdr(s, s.jtagOcdSphAddr, sph);
    if (err != XPRG_ERR_OK) return err;
  }
  c.sp = (uint16_t)(spl | ((uint16_t)sph << 8));
  c.rampz = 0;
  if (s.jtagOcdRampzAddr != 0) {
    if (s.jtagOcdRampzAddr > 0x3F) return XPRG_ERR_FAILED;
    err = readIoToOcdr(s, s.jtagOcdRampzAddr, c.rampz);
    if (err != XPRG_ERR_OK) return err;
  }
  return XPRG_ERR_OK;
}

uint8_t restoreCtx(Session& s, const CpuCtx& c) {
  uint8_t err = exec16(s, opLdi(16, c.sreg));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opOut(s.jtagOcdSregAddr, 16));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(16, (uint8_t)(c.sp & 0xFF)));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opOut(s.jtagOcdSplAddr, 16));
  if (err != XPRG_ERR_OK) return err;
  if (s.jtagOcdSphAddr != 0) {
    err = exec16(s, opLdi(16, (uint8_t)(c.sp >> 8)));
    if (err != XPRG_ERR_OK) return err;
    err = exec16(s, opOut(s.jtagOcdSphAddr, 16));
    if (err != XPRG_ERR_OK) return err;
  }
  if (s.jtagOcdRampzAddr != 0) {
    err = exec16(s, opLdi(16, c.rampz));
    if (err != XPRG_ERR_OK) return err;
    err = exec16(s, opOut(s.jtagOcdRampzAddr, 16));
    if (err != XPRG_ERR_OK) return err;
  }
  for (uint8_t i = 0; i < 16; i++) {
    err = exec16(s, opLdi(16, c.regs[i]));
    if (err != XPRG_ERR_OK) return err;
    err = exec16(s, opMov(i, 16));
    if (err != XPRG_ERR_OK) return err;
  }
  for (uint8_t i = 16; i < 32; i++) {
    err = exec16(s, opLdi(i, c.regs[i]));
    if (err != XPRG_ERR_OK) return err;
  }
  return writePcPreserveZ(s, c.pc, c.regs[31], c.regs[30]);
}

void writeRampzRaw(Session& s, uint8_t value) {
  // Caller checks s.jtagOcdRampzAddr != 0.
  exec16(s, opLdi(16, value));
  exec16(s, opOut(s.jtagOcdRampzAddr, 16));
}

void setZRaw(Session& s, uint16_t z) {
  exec16(s, opLdi(31, (uint8_t)(z >> 8)));
  exec16(s, opLdi(30, (uint8_t)(z & 0xFF)));
}

uint8_t readDataRaw(Session& s, const CpuCtx& c, uint16_t addr,
                    uint8_t* out, uint16_t len) {
  for (uint16_t i = 0; i < len; i++) {
    const uint16_t a = (uint16_t)(addr + i);
    if (a < 32) {
      out[i] = c.regs[a];
    } else if (a <= 0x5F) {
      const uint8_t io = (uint8_t)(a - 0x20);
      if (io == s.jtagOcdSregAddr) {
        out[i] = c.sreg;
      } else if (io == s.jtagOcdSplAddr) {
        out[i] = (uint8_t)(c.sp & 0xFF);
      } else if (s.jtagOcdSphAddr != 0 && io == s.jtagOcdSphAddr) {
        out[i] = (uint8_t)(c.sp >> 8);
      } else if (s.jtagOcdRampzAddr != 0 && io == s.jtagOcdRampzAddr) {
        out[i] = c.rampz;
      } else {
        uint8_t v = 0;
        uint8_t err = exec16(s, opIn(16, io));
        if (err != XPRG_ERR_OK) return err;
        err = exec16(s, opOut(s.jtagOcdOcdrAddr, 16));
        if (err != XPRG_ERR_OK) return err;
        err = readOcdrByte(s, v);
        if (err != XPRG_ERR_OK) return err;
        out[i] = v;
      }
    } else {
      uint8_t v = 0;
      uint8_t err = exec16(s, opLdi(27, (uint8_t)(a >> 8)));
      if (err != XPRG_ERR_OK) return err;
      err = exec16(s, opLdi(26, (uint8_t)(a & 0xFF)));
      if (err != XPRG_ERR_OK) return err;
      err = execN(s, kOpLdR16X, 2);
      if (err != XPRG_ERR_OK) return err;
      err = exec16(s, opOut(s.jtagOcdOcdrAddr, 16));
      if (err != XPRG_ERR_OK) return err;
      err = readOcdrByte(s, v);
      if (err != XPRG_ERR_OK) return err;
      out[i] = v;
    }
  }
  return XPRG_ERR_OK;
}

uint8_t writeDataRaw(Session& s, CpuCtx& c, uint16_t addr,
                     const uint8_t* data, uint16_t len) {
  for (uint16_t i = 0; i < len; i++) {
    const uint16_t a = (uint16_t)(addr + i);
    const uint8_t v = data[i];
    if (a < 32) {
      c.regs[a] = v;
    } else if (a <= 0x5F) {
      const uint8_t io = (uint8_t)(a - 0x20);
      if (io == s.jtagOcdSregAddr) {
        c.sreg = v;  // restored at end by restoreCtx
      } else if (io == s.jtagOcdSplAddr) {
        c.sp = (uint16_t)((c.sp & 0xFF00u) | v);
      } else if (s.jtagOcdSphAddr != 0 && io == s.jtagOcdSphAddr) {
        c.sp = (uint16_t)((c.sp & 0x00FFu) | ((uint16_t)v << 8));
      } else if (s.jtagOcdRampzAddr != 0 && io == s.jtagOcdRampzAddr) {
        c.rampz = v;
      } else {
        uint8_t err = exec16(s, opLdi(16, v));
        if (err != XPRG_ERR_OK) return err;
        err = exec16(s, opOut(io, 16));
        if (err != XPRG_ERR_OK) return err;
      }
    } else {
      uint8_t err = exec16(s, opLdi(27, (uint8_t)(a >> 8)));
      if (err != XPRG_ERR_OK) return err;
      err = exec16(s, opLdi(26, (uint8_t)(a & 0xFF)));
      if (err != XPRG_ERR_OK) return err;
      err = exec16(s, opLdi(16, v));
      if (err != XPRG_ERR_OK) return err;
      err = execN(s, kOpStXR16, 2);
      if (err != XPRG_ERR_OK) return err;
    }
  }
  return XPRG_ERR_OK;
}

uint16_t readFlashWordHardware(Session& s, uint16_t wordAddr) {
  ocdIr(s, kIrExecInstr);
  uint32_t r = 0;
  // Flash read: 32-bit IR 0x0A scans with high half 0x0000 and low half
  // word address return the previous scan's flash word in TDO bits 31..16
  // and the PC field in bits 15..0 (ATmega64A OCD revision 2). 0xFFFF0000
  // is reserved for the PC-read sentinel, so high half must be 0 here.
  ocdDr(s, (uint32_t)wordAddr, 32, 0, false);
  ocdDr(s, (uint32_t)wordAddr, 32, &r, false);
  return (uint16_t)(r >> 16);
}

uint8_t readFlashRaw(Session& s, uint32_t address, uint8_t* out,
                     uint16_t len) {
  if (len == 0) return XPRG_ERR_OK;
  if (!flashAddrFits(s, address, len)) return XPRG_ERR_FAILED;
  uint16_t i = 0;
  while (i < len) {
    const uint32_t byteAddr = address + i;
    const uint16_t word = readFlashWordHardware(s, (uint16_t)(byteAddr >> 1));
    const bool high = (byteAddr & 1u) != 0;
    out[i++] = high ? (uint8_t)(word >> 8) : (uint8_t)(word & 0xFF);
  }
  return XPRG_ERR_OK;
}

uint8_t writeFlashPageRaw(Session& s, uint32_t address, const uint8_t* data,
                          uint16_t len) {
  const uint16_t pageSize = s.xprogJtagPageSize;
  if (pageSize < 2 || pageSize > 256 ||
      (pageSize & (pageSize - 1u)) != 0) {
    return XPRG_ERR_FAILED;
  }
  if (len == 0 || len > pageSize) return XPRG_ERR_FAILED;
  const uint32_t pageBase = address & ~((uint32_t)pageSize - 1u);
  const uint16_t offset = (uint16_t)(address - pageBase);
  if ((uint32_t)offset + len > pageSize) return XPRG_ERR_FAILED;
  if (!flashAddrFits(s, pageBase, pageSize)) return XPRG_ERR_FAILED;
  if (!ocdrConfigured(s) || !spmcsrConfigured(s) || s.jtagOcdSpmPc == 0) {
    return XPRG_ERR_FAILED;
  }

  uint8_t pageData[256];
  const bool fullPage = (offset == 0 && len == pageSize);
  if (fullPage) {
    for (uint16_t i = 0; i < pageSize; i++) pageData[i] = data[i];
  } else {
    // Partial in-page write: read-modify-write via LPM/ELPM.
    uint8_t err = readFlashRaw(s, pageBase, pageData, pageSize);
    if (err != XPRG_ERR_OK) return err;
    for (uint16_t i = 0; i < len; i++) pageData[offset + i] = data[i];
  }

  const uint16_t addr16 = (uint16_t)pageBase;
  const uint8_t rampz = (uint8_t)(pageBase >> 16);
  const bool useRampz = (s.jtagOcdRampzAddr != 0);
  // Move the debug PC into the host-configured boot/NRWW address while SPM
  // executes (the surrounding saveCtx/restoreCtx restores the real PC).
  uint8_t err = writePcClobberZ(s, s.jtagOcdSpmPc);
  if (err != XPRG_ERR_OK) return err;

  // 1. Page erase: SPMCSR = SPMEN|PGERS (0x03), SPM.
  setZRaw(s, addr16);
  if (useRampz) writeRampzRaw(s, rampz);
  (void)writeSpmcsr(s, kSpmcsrPgerS);
  execN(s, kOpSpm, 4);
  if (s.jtagOcdSpmDelayMs) halDelayMs(s.jtagOcdSpmDelayMs);

  // 2. Fill the temporary page buffer: r1:r0 = word, SPMCSR=SPMEN, SPM,
  //    ADIW r30,2.
  setZRaw(s, addr16);
  if (useRampz) writeRampzRaw(s, rampz);
  for (uint16_t i = 0; i < pageSize; i += 2) {
    exec16(s, opLdi(16, pageData[i]));
    exec16(s, opMov(0, 16));
    exec16(s, opLdi(16, pageData[i + 1]));
    exec16(s, opMov(1, 16));
    (void)writeSpmcsr(s, kSpmcsrSpen);
    execN(s, kOpSpm, 4);
    execN(s, kOpAdiwR30Inc2, 2);
  }

  // 3. Page write: SPMCSR = SPMEN|PGWRT (0x05), SPM.
  setZRaw(s, addr16);
  if (useRampz) writeRampzRaw(s, rampz);
  (void)writeSpmcsr(s, kSpmcsrPgwrt);
  execN(s, kOpSpm, 4);
  if (s.jtagOcdSpmDelayMs) halDelayMs(s.jtagOcdSpmDelayMs);

  // 4. Re-enable the RWW section: SPMCSR = SPMEN|RWWSRE (0x11), SPM.
  (void)writeSpmcsr(s, kSpmcsrRwwsre);
  execN(s, kOpSpm, 4);
  if (s.jtagOcdSpmDelayMs) halDelayMs(s.jtagOcdSpmDelayMs);
  return XPRG_ERR_OK;
}

uint8_t readEepromControlRaw(Session& s, uint8_t& value) {
  uint8_t err = exec16(s, opIn(16, s.jtagOcdEepRegs[2]));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opOut(s.jtagOcdOcdrAddr, 16));
  if (err != XPRG_ERR_OK) return err;
  return readOcdrByte(s, value);
}

uint8_t waitEepromReadyRaw(Session& s) {
  if (s.jtagOcdEepTimeoutMs == 0) return XPRG_ERR_OK;
  const uint32_t start = halMillis();
  for (;;) {
    uint8_t eecr = 0;
    uint8_t err = readEepromControlRaw(s, eecr);
    if (err != XPRG_ERR_OK) return err;
    if ((eecr & 0x02u) == 0) return XPRG_ERR_OK;
    const uint32_t elapsed = (uint32_t)(halMillis() - start);
    if (elapsed >= s.jtagOcdEepTimeoutMs) return XPRG_ERR_TIMEOUT;
    uint32_t remain = (uint32_t)s.jtagOcdEepTimeoutMs - elapsed;
    uint32_t step = s.jtagOcdEepDelayMs ? s.jtagOcdEepDelayMs : 1;
    if (step > remain) step = remain;
    if (step == 0) step = 1;
    halDelayMs(step);
  }
}

uint8_t readEepromByteRaw(Session& s, uint16_t addr, uint8_t& value) {
  uint8_t err = waitEepromReadyRaw(s);
  if (err != XPRG_ERR_OK) return err;
  exec16(s, opLdi(16, (uint8_t)(addr >> 8)));
  exec16(s, opOut(s.jtagOcdEepRegs[0], 16));
  exec16(s, opLdi(16, (uint8_t)(addr & 0xFF)));
  exec16(s, opOut(s.jtagOcdEepRegs[1], 16));
  exec16(s, opLdi(16, 0x01));  // EERE
  exec16(s, opOut(s.jtagOcdEepRegs[2], 16));
  // EERE read latency is four AVR cycles; advance four NOP cycles before
  // reading EEDR so debug instruction stepping does not sample stale data.
  for (uint8_t i = 0; i < 4; i++) exec16(s, 0x0000u);
  err = exec16(s, opIn(16, s.jtagOcdEepRegs[3]));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opOut(s.jtagOcdOcdrAddr, 16));
  if (err != XPRG_ERR_OK) return err;
  return readOcdrByte(s, value);
}

uint8_t writeEepromByteRaw(Session& s, uint16_t addr, uint8_t value) {
  uint8_t err = waitEepromReadyRaw(s);
  if (err != XPRG_ERR_OK) return err;
  const uint8_t modeBits = (uint8_t)((s.jtagOcdEepMode & 0x03u) << 4);
  const uint8_t eecr1 = (uint8_t)(modeBits | 0x04u);  // EEMPE
  const uint8_t eecr2 = (uint8_t)(modeBits | 0x02u);  // EEPE
  exec16(s, opLdi(16, (uint8_t)(addr >> 8)));
  exec16(s, opOut(s.jtagOcdEepRegs[0], 16));
  exec16(s, opLdi(16, (uint8_t)(addr & 0xFF)));
  exec16(s, opOut(s.jtagOcdEepRegs[1], 16));
  exec16(s, opLdi(16, value));
  exec16(s, opOut(s.jtagOcdEepRegs[3], 16));
  exec16(s, opLdi(16, eecr1));
  exec16(s, opLdi(17, eecr2));
  exec16(s, opOut(s.jtagOcdEepRegs[2], 16));
  exec16(s, opOut(s.jtagOcdEepRegs[2], 17));
  if (s.jtagOcdEepDelayMs) halDelayMs(s.jtagOcdEepDelayMs);
  if (s.jtagOcdEepTimeoutMs != 0) {
    err = waitEepromReadyRaw(s);
    if (err != XPRG_ERR_OK) return err;
  }
  return XPRG_ERR_OK;
}

// Wait for a running target to stop by polling BSR (read-only, non-zero
// after a stop event; Run clears the previous status).  Returns OK with
// state RUNNING if the wait expires without a stop event.
uint8_t waitStop(Session& s, uint16_t waitMs, uint8_t out[4]) {
  if (s.jtagOcdState != XPRG_JTAG_STATE_RUNNING) {
    buildStatus(s, out);
    return XPRG_ERR_OK;
  }
  if (waitMs == 0) {
    buildStatus(s, out);
    return XPRG_ERR_OK;
  }
  const uint32_t start = halMillis();
  for (;;) {
    uint16_t bsr = 0;
    const uint8_t err = ocdReadReg(s, kOcdRegBsr, bsr);
    if (err != XPRG_ERR_OK) return err;
    if (bsr != 0) {
      s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
      s.jtagOcdCause = causeFromBsr(bsr, XPRG_JTAG_CAUSE_STOP);
      uint16_t pc = 0;
      const uint8_t perr = readPcActual(s, pc);
      if (perr != XPRG_ERR_OK) return perr;
      s.jtagOcdPc = pc;
      buildStatus(s, out);
      return XPRG_ERR_OK;
    }
    if ((uint32_t)(halMillis() - start) >= waitMs) {
      buildStatus(s, out);
      return XPRG_ERR_OK;
    }
  }
}

uint8_t haltTarget(Session& s) {
  if (s.jtagOcdState != XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_OK;
  forceBreak(s);
  const uint32_t start = halMillis();
  for (;;) {
    uint16_t bsr = 0;
    uint8_t err = ocdReadReg(s, kOcdRegBsr, bsr);
    if (err != XPRG_ERR_OK) return err;
    if (bsr != 0) {
      s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
      s.jtagOcdCause = causeFromBsr(bsr, XPRG_JTAG_CAUSE_FORCE);
      uint16_t pc = 0;
      err = readPcActual(s, pc);
      if (err != XPRG_ERR_OK) return err;
      s.jtagOcdPc = pc;
      return XPRG_ERR_OK;
    }
    if ((uint32_t)(halMillis() - start) >= kHaltTimeoutMs) {
      return XPRG_ERR_TIMEOUT;
    }
  }
}

void clearOcdSession(Session& s) {
  s.jtagOcdActive = 0;
  s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
  s.jtagOcdCause = XPRG_JTAG_CAUSE_STOP;
  s.jtagOcdPc = 0;
  s.jtagOcdPcBias = 0;
  for (uint8_t i = 0; i < 4; i++) {
    s.jtagOcdBpMode[i] = XPRG_JTAG_BP_MODE_OFF;
    s.jtagOcdBpAddr[i] = 0;
    s.jtagOcdBpMask[i] = 0;
  }
  s.jtagActiveVariant = 0;
}

}  // namespace

uint8_t jtagOcdEnter(Session& s) {
  if (s.jtagOcdActive) return XPRG_ERR_FAILED;
  if (s.jtagBsActive) return XPRG_ERR_FAILED;
  if (s.progMode != STK_PROGMODE_NONE) return XPRG_ERR_FAILED;
  if (s.xprogJtagVariant != XPRG_JTAG_VARIANT_CLASSIC) {
    return XPRG_ERR_FAILED;
  }
  progDbClearSelection(s);
  jtagPinsEnter();
  const uint32_t idcode = jtagReadIdcode(s);
  if (!jtagIdcodeIsAtmel(idcode)) {
    jtagPinsLeave();
    return XPRG_ERR_FAILED;
  }
  s.jtagIdcode = idcode;
  forceBreak(s);
  uint8_t err = enableOcdr(s);
  if (err == XPRG_ERR_OK) err = ocdWriteReg(s, kOcdRegBcr, 0);
  if (err == XPRG_ERR_OK) {
    // Clear stale comparator addresses so a fresh session has no breakpoints.
    for (uint8_t i = 0; i < 4 && err == XPRG_ERR_OK; i++) {
      err = ocdWriteReg(s, i, 0);
    }
  }
  uint16_t bsr = 0;
  if (err == XPRG_ERR_OK) err = ocdReadReg(s, kOcdRegBsr, bsr);
  uint16_t pc = 0;
  if (err == XPRG_ERR_OK) err = readPcActual(s, pc);
  if (err != XPRG_ERR_OK) {
    jtagPinsLeave();
    clearOcdSession(s);
    progDbClearSelection(s);
    s.progMode = STK_PROGMODE_NONE;
    return err;
  }
  clearOcdSession(s);
  s.jtagOcdActive = 1;
  s.jtagOcdPcBias = 1;
  s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
  s.jtagOcdCause = causeFromBsr(bsr, XPRG_JTAG_CAUSE_STOP);
  s.jtagOcdPc = pc;
  s.jtagActiveVariant = XPRG_JTAG_VARIANT_CLASSIC;
  s.progMode = STK_PROGMODE_JTAG;
  const uint16_t part = (uint16_t)((idcode >> 12) & 0xFFFFu);
  uint16_t idx = 0;
  if (progDbFindJtagByPart(part, &idx)) {
    (void)progDbApplyJtag(s, idx);
  }
  return XPRG_ERR_OK;
}

uint8_t jtagOcdLeave(Session& s) {
  if (!s.jtagOcdActive) return XPRG_ERR_OK;  // idempotent, pin-silent
  // Never leave the target stopped in debug state: clear breakpoints and
  // debug control, then Run and release the TAP/pins.
  if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) {
    forceBreak(s);
    uint16_t bsr = 0;
    (void)ocdReadReg(s, kOcdRegBsr, bsr);
  }
  (void)ocdWriteReg(s, kOcdRegBcr, 0);
  uint16_t d = 0;
  if (ocdReadReg(s, kOcdRegCtrl, d) == XPRG_ERR_OK) {
    (void)ocdWriteReg(s, kOcdRegCtrl, (uint16_t)(d & 0x7FFFu));
  }
  (void)runTarget(s);
  jtagTapReset(s);
  jtagPinsLeave();
  clearOcdSession(s);
  progDbClearSelection(s);
  s.progMode = STK_PROGMODE_NONE;
  return XPRG_ERR_OK;
}

namespace {

uint8_t ocdDebugDispatch(Session& s, uint8_t subcmd, const uint8_t* req,
                         uint16_t reqLen, uint8_t* out, uint8_t& outLen) {
  outLen = 0;
  switch (subcmd) {
    case XPRG_CMD_JTAG_OCD_ENTER: {
      if (reqLen != 0) return XPRG_ERR_FAILED;
      const uint8_t err = jtagOcdEnter(s);
      if (err != XPRG_ERR_OK) return err;
      buildStatus(s, out);
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_LEAVE:
      if (reqLen != 0) return XPRG_ERR_FAILED;
      if (!s.jtagOcdActive) return XPRG_ERR_OK;  // idempotent, pin-silent
      return jtagOcdLeave(s);

    default:
      break;
  }
  if (!s.jtagOcdActive) return XPRG_ERR_FAILED;

  switch (subcmd) {
    case XPRG_CMD_JTAG_OCD_GET_STATUS:
      if (reqLen != 0) return XPRG_ERR_FAILED;
      buildStatus(s, out);
      outLen = 4;
      return XPRG_ERR_OK;

    case XPRG_CMD_JTAG_OCD_HALT: {
      if (reqLen != 0) return XPRG_ERR_FAILED;
      uint8_t err = XPRG_ERR_OK;
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) {
        err = haltTarget(s);
      }
      if (err != XPRG_ERR_OK) return err;
      buildStatus(s, out);
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_CONTINUE: {
      if (reqLen != 3) return XPRG_ERR_FAILED;
      const uint8_t flags = req[0];
      if (flags & (uint8_t)~(XPRG_JTAG_FLAG_TIMERS | XPRG_JTAG_FLAG_FLOW)) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      const uint16_t waitMs =
          (uint16_t)(((uint16_t)req[1] << 8) | req[2]);
      if (waitMs > kMaxWaitMs) return XPRG_ERR_ILLEGAL_PARAM;
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_FAILED;
      uint8_t err = programBreakpoints(s, flags, -1, 0);
      if (err != XPRG_ERR_OK) return err;
      runTarget(s);
      s.jtagOcdState = XPRG_JTAG_STATE_RUNNING;
      s.jtagOcdCause = XPRG_JTAG_CAUSE_STOP;
      err = waitStop(s, waitMs, out);
      if (err != XPRG_ERR_OK) return err;
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_STEP: {
      if (reqLen != 1) return XPRG_ERR_FAILED;
      const uint8_t flags = req[0];
      if (flags & (uint8_t)~XPRG_JTAG_FLAG_TIMERS) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_FAILED;
      // AVR Studio uses BCR=EN_STEP with breakpoints disabled during a
      // single step; restore the configured breakpoints afterward (traces
      // session-1.4). Bit14 is the FreeICE +4/+2 break PC-read offset, not
      // a 24-bit PC select, and is not set here.
      uint16_t bcr = kBcrEnStep;
      if (flags & XPRG_JTAG_FLAG_TIMERS) bcr |= kBcrRuntimer;
      if (ocdWriteReg(s, kOcdRegBcr, bcr) != XPRG_ERR_OK) {
        return XPRG_ERR_FAILED;
      }
      runTarget(s);
      s.jtagOcdState = XPRG_JTAG_STATE_RUNNING;
      s.jtagOcdCause = XPRG_JTAG_CAUSE_STOP;
      uint8_t err = waitStop(s, kStepTimeoutMs, out);
      if (err != XPRG_ERR_OK) return err;
      if (out[0] == XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_TIMEOUT;
      (void)programBreakpoints(s, 0, -1, 0);  // restore comparator config
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_RESET: {
      if (reqLen != 0) return XPRG_ERR_FAILED;
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) {
        const uint8_t err = haltTarget(s);
        if (err != XPRG_ERR_OK) return err;
      }
      // Assert AVR_RESET, arm PSB0=0, release reset and wait for the reset
      // vector breakpoint (AVR_RESET is IR 0x0C / 1-bit DR; reset-1 trace and
      // freeice JAM reset_avr procedure).
      ocdIr(s, kIrAvrReset);
      ocdDr(s, 1, 1, 0, false);
      ocdWriteReg(s, kOcdRegPsb0, 0);
      ocdWriteReg(s, kOcdRegBcr, kBcrEnPsb0);
      ocdIr(s, kIrAvrReset);
      ocdDr(s, 0, 1, 0, false);
      s.jtagOcdState = XPRG_JTAG_STATE_RUNNING;
      const uint32_t start = halMillis();
      uint8_t err = XPRG_ERR_OK;
      for (;;) {
        uint16_t bsr = 0;
        err = ocdReadReg(s, kOcdRegBsr, bsr);
        if (err != XPRG_ERR_OK) break;
        if (bsr != 0) break;
        if ((uint32_t)(halMillis() - start) >= kResetTimeoutMs) {
          err = XPRG_ERR_TIMEOUT;
          break;
        }
      }
      if (err == XPRG_ERR_OK) {
        s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
        s.jtagOcdCause = XPRG_JTAG_CAUSE_RESET;
        s.jtagOcdPcBias = 1;
        uint16_t pc = 0;
        err = readPcActual(s, pc);
        if (err == XPRG_ERR_OK) s.jtagOcdPc = pc;
      }
      (void)programBreakpoints(s, 0, -1, 0);
      if (err != XPRG_ERR_OK) return err;
      buildStatus(s, out);
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_READ_PC: {
      if (reqLen != 0) return XPRG_ERR_FAILED;
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_FAILED;
      uint16_t pc = 0;
      const uint8_t err = readPcActual(s, pc);
      if (err != XPRG_ERR_OK) return err;
      s.jtagOcdPc = pc;
      out[0] = (uint8_t)(pc >> 8);
      out[1] = (uint8_t)(pc & 0xFF);
      outLen = 2;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_WRITE_PC: {
      if (reqLen != 2) return XPRG_ERR_FAILED;
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_FAILED;
      const uint16_t pc = (uint16_t)(((uint16_t)req[0] << 8) | req[1]);
      const uint8_t err = writePcHardware(s, pc);
      if (err != XPRG_ERR_OK) return err;
      s.jtagOcdPc = pc;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_RUN_TO: {
      if (reqLen != 5) return XPRG_ERR_FAILED;
      const uint8_t flags = req[0];
      if (flags & (uint8_t)~(XPRG_JTAG_FLAG_TIMERS | XPRG_JTAG_FLAG_FLOW)) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      const uint16_t addr =
          (uint16_t)(((uint16_t)req[1] << 8) | req[2]);
      const uint16_t waitMs =
          (uint16_t)(((uint16_t)req[3] << 8) | req[4]);
      if (waitMs > kMaxWaitMs) return XPRG_ERR_ILLEGAL_PARAM;
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_FAILED;
      // Borrow one free comparator slot for the temporary program break.
      int8_t slot = -1;
      const bool slot3Range = rangeMode(s.jtagOcdBpMode[3]);
      for (uint8_t i = 0; i < 4; i++) {
        if (s.jtagOcdBpMode[i] != XPRG_JTAG_BP_MODE_OFF) continue;
        if (i == XPRG_JTAG_BP_SLOT_PDMSB && slot3Range) continue;
        slot = (int8_t)i;
        break;
      }
      if (slot < 0) return XPRG_ERR_FAILED;  // all four comparators busy
      const uint8_t oldMode = s.jtagOcdBpMode[slot];
      const uint16_t oldAddr = s.jtagOcdBpAddr[slot];
      const uint16_t oldMask = s.jtagOcdBpMask[slot];
      s.jtagOcdBpMode[slot] = XPRG_JTAG_BP_MODE_PROGRAM;
      s.jtagOcdBpAddr[slot] = addr;
      s.jtagOcdBpMask[slot] = 0;
      uint8_t err = programBreakpoints(s, flags, -1, 0);
      if (err == XPRG_ERR_OK) {
        runTarget(s);
        s.jtagOcdState = XPRG_JTAG_STATE_RUNNING;
        s.jtagOcdCause = XPRG_JTAG_CAUSE_STOP;
        err = waitStop(s, waitMs, out);
      }
      // Restore the persistent Session configuration; if the target is still
      // running, hardware retains the temporary comparator until the next
      // stop/run overwrites BCR (documented behavior).
      s.jtagOcdBpMode[slot] = oldMode;
      s.jtagOcdBpAddr[slot] = oldAddr;
      s.jtagOcdBpMask[slot] = oldMask;
      if (err != XPRG_ERR_OK) return err;
      if (out[0] == XPRG_JTAG_STATE_STOPPED) {
        (void)programBreakpoints(s, 0, -1, 0);
      }
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_SET_HWBP: {
      if (reqLen != 6) return XPRG_ERR_FAILED;
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_FAILED;
      const uint8_t slot = req[0];
      const uint8_t mode = req[1];
      const uint16_t addr =
          (uint16_t)(((uint16_t)req[2] << 8) | req[3]);
      const uint16_t mask =
          (uint16_t)(((uint16_t)req[4] << 8) | req[5]);
      if (slot > 3) return XPRG_ERR_ILLEGAL_PARAM;
      if (mode > XPRG_JTAG_BP_MODE_DATA_ACCESS_RANGE) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      if (slot < 2) {
        if (mode > XPRG_JTAG_BP_MODE_PROGRAM || mask != 0) {
          return XPRG_ERR_ILLEGAL_PARAM;
        }
      } else if (slot == 2) {
        if (mode > XPRG_JTAG_BP_MODE_DATA_ACCESS || mask != 0) {
          return XPRG_ERR_ILLEGAL_PARAM;
        }
        if (mode != XPRG_JTAG_BP_MODE_OFF && rangeMode(s.jtagOcdBpMode[3])) {
          return XPRG_ERR_ILLEGAL_PARAM;  // PDMSB is the PDSB range mask
        }
      } else {
        if (rangeMode(mode)) {
          if (s.jtagOcdBpMode[2] != XPRG_JTAG_BP_MODE_OFF) {
            return XPRG_ERR_ILLEGAL_PARAM;  // PDMSB mask conflicts slot 2
          }
        } else if (mask != 0) {
          return XPRG_ERR_ILLEGAL_PARAM;
        }
      }
      s.jtagOcdBpMode[slot] = mode;
      s.jtagOcdBpAddr[slot] = addr;
      s.jtagOcdBpMask[slot] = (slot == 3 && rangeMode(mode)) ? mask : 0;
      if (programBreakpoints(s, 0, -1, 0) != XPRG_ERR_OK) {
        return XPRG_ERR_FAILED;
      }
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_GET_HWBP: {
      if (reqLen != 1) return XPRG_ERR_FAILED;
      const uint8_t slot = req[0];
      if (slot > 3) return XPRG_ERR_ILLEGAL_PARAM;
      out[0] = s.jtagOcdBpMode[slot];
      out[1] = (uint8_t)(s.jtagOcdBpAddr[slot] >> 8);
      out[2] = (uint8_t)(s.jtagOcdBpAddr[slot] & 0xFF);
      const uint16_t mask = (slot == 3 && rangeMode(s.jtagOcdBpMode[3]))
                                ? s.jtagOcdBpMask[3]
                                : 0;
      out[3] = (uint8_t)(mask >> 8);
      out[4] = (uint8_t)(mask & 0xFF);
      outLen = 5;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_READ_OCD_REG: {
      if (reqLen != 1) return XPRG_ERR_FAILED;
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_FAILED;
      const uint8_t reg = req[0];
      if (reg > 0x0F) return XPRG_ERR_ILLEGAL_PARAM;
      uint16_t value = 0;
      if (ocdReadReg(s, reg, value) != XPRG_ERR_OK) return XPRG_ERR_FAILED;
      out[0] = (uint8_t)(value >> 8);
      out[1] = (uint8_t)(value & 0xFF);
      outLen = 2;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_WRITE_OCD_REG: {
      if (reqLen != 3) return XPRG_ERR_FAILED;
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_FAILED;
      const uint8_t reg = req[0];
      if (reg > 0x0F) return XPRG_ERR_ILLEGAL_PARAM;
      const uint16_t value =
          (uint16_t)(((uint16_t)req[1] << 8) | req[2]);
      if (ocdWriteReg(s, reg, value) != XPRG_ERR_OK) return XPRG_ERR_FAILED;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_EXEC_INSTR: {
      if (reqLen != 2) return XPRG_ERR_FAILED;
      if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_FAILED;
      const uint16_t op =
          (uint16_t)(((uint16_t)req[0] << 8) | req[1]);
      if (op == kOpBreak || isTwoWordOpcode(op)) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      execN(s, op, instructionCycles(op));
      uint16_t pc = 0;
      const uint8_t err = readPcActual(s, pc);
      if (err != XPRG_ERR_OK) return err;
      s.jtagOcdPc = pc;
      s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
      s.jtagOcdCause = XPRG_JTAG_CAUSE_STOP;
      buildStatus(s, out);
      outLen = 4;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_OCD_WAIT_STOP: {
      if (reqLen != 2) return XPRG_ERR_FAILED;
      const uint16_t waitMs =
          (uint16_t)(((uint16_t)req[0] << 8) | req[1]);
      if (waitMs > kMaxWaitMs) return XPRG_ERR_ILLEGAL_PARAM;
      const uint8_t err = waitStop(s, waitMs, out);
      if (err != XPRG_ERR_OK) return err;
      outLen = 4;
      return XPRG_ERR_OK;
    }

    default:
      return XPRG_ERR_FAILED;
  }
}

}  // namespace

uint8_t jtagOcdDebugCommand(Session& s, uint8_t subcmd, const uint8_t* req,
                            uint16_t reqLen, uint8_t* out, uint8_t& outLen) {
  return ocdDebugDispatch(s, subcmd, req, reqLen, out, outLen);
}

uint8_t jtagOcdReadMemory(Session& s, uint8_t memType, uint32_t address,
                          uint8_t* out, uint16_t len) {
  if (!s.jtagOcdActive || s.jtagOcdState != XPRG_JTAG_STATE_STOPPED) {
    return XPRG_ERR_FAILED;
  }
  if (len > 256) return XPRG_ERR_FAILED;
  if (len == 0) return XPRG_ERR_OK;
  if (!ocdrConfigured(s)) return XPRG_ERR_FAILED;
  switch (memType) {
    case XPRG_MEM_TYPE_DATA: {
      if (!addrFits(address, len)) return XPRG_ERR_FAILED;
      CpuCtx ctx;
      uint8_t err = saveCtx(s, ctx);
      if (err != XPRG_ERR_OK) return err;
      err = readDataRaw(s, ctx, (uint16_t)address, out, len);
      const uint8_t rerr = restoreCtx(s, ctx);
      return (err != XPRG_ERR_OK) ? err : rerr;
    }
    case XPRG_MEM_TYPE_JTAG_REGS: {
      if (address > 31u || len > 32u - address) return XPRG_ERR_FAILED;
      uint16_t pc = 0;
      uint8_t err = readPcActual(s, pc);
      if (err != XPRG_ERR_OK) return err;
      for (uint16_t i = 0; i < len; i++) {
        err = exec16(s, opOut(s.jtagOcdOcdrAddr, (uint8_t)(address + i)));
        if (err != XPRG_ERR_OK) break;
        err = readOcdrByte(s, out[i]);
        if (err != XPRG_ERR_OK) break;
      }
      uint8_t r30 = 0, r31 = 0;
      if (err == XPRG_ERR_OK) {
        if (address <= 30u && len > (uint16_t)(30u - address)) {
          r30 = out[30u - address];
        } else {
          err = readRegRaw(s, 30, r30);
        }
      }
      if (err == XPRG_ERR_OK) {
        if (address <= 31u && len > (uint16_t)(31u - address)) {
          r31 = out[31u - address];
        } else {
          err = readRegRaw(s, 31, r31);
        }
      }
      const uint8_t rerr = (err == XPRG_ERR_OK)
                               ? writePcPreserveZ(s, pc, r31, r30)
                               : err;
      s.jtagOcdPc = pc;
      return (err != XPRG_ERR_OK) ? err : rerr;
    }
    case XPRG_MEM_TYPE_APPL:
    case XPRG_MEM_TYPE_BOOT: {
      if (!flashAddrFits(s, address, len)) return XPRG_ERR_FAILED;
      CpuCtx ctx;
      uint8_t err = saveCtx(s, ctx);
      if (err != XPRG_ERR_OK) return err;
      err = readFlashRaw(s, address, out, len);
      const uint8_t rerr = restoreCtx(s, ctx);
      return (err != XPRG_ERR_OK) ? err : rerr;
    }
    case XPRG_MEM_TYPE_EEPROM: {
      if (!eepromConfigured(s) || !addrFits(address, len)) {
        return XPRG_ERR_FAILED;
      }
      CpuCtx ctx;
      uint8_t err = saveCtx(s, ctx);
      if (err != XPRG_ERR_OK) return err;
      for (uint16_t i = 0; i < len; i++) {
        err = readEepromByteRaw(s, (uint16_t)(address + i), out[i]);
        if (err != XPRG_ERR_OK) break;
      }
      const uint8_t rerr = restoreCtx(s, ctx);
      return (err != XPRG_ERR_OK) ? err : rerr;
    }
    default:
      return XPRG_ERR_FAILED;
  }
}

uint8_t jtagOcdWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                           uint32_t address, const uint8_t* data,
                           uint16_t len) {
  (void)writeMode;
  if (!s.jtagOcdActive || s.jtagOcdState != XPRG_JTAG_STATE_STOPPED) {
    return XPRG_ERR_FAILED;
  }
  if (len == 0 || len > 256) return XPRG_ERR_FAILED;
  if (!ocdrConfigured(s)) return XPRG_ERR_FAILED;
  switch (memType) {
    case XPRG_MEM_TYPE_DATA: {
      if (!addrFits(address, len)) return XPRG_ERR_FAILED;
      CpuCtx ctx;
      uint8_t err = saveCtx(s, ctx);
      if (err != XPRG_ERR_OK) return err;
      err = writeDataRaw(s, ctx, (uint16_t)address, data, len);
      const uint8_t rerr = restoreCtx(s, ctx);
      return (err != XPRG_ERR_OK) ? err : rerr;
    }
    case XPRG_MEM_TYPE_JTAG_REGS: {
      if (address > 31u || len > 32u - address) return XPRG_ERR_FAILED;
      CpuCtx ctx;
      uint8_t err = saveCtx(s, ctx);
      if (err != XPRG_ERR_OK) return err;
      for (uint16_t i = 0; i < len; i++) {
        ctx.regs[address + i] = data[i];
      }
      return restoreCtx(s, ctx);
    }
    case XPRG_MEM_TYPE_APPL:
    case XPRG_MEM_TYPE_BOOT: {
      // Validate page geometry before saving context (no pin activity on
      // invalid requests).
      const uint16_t pageSize = s.xprogJtagPageSize;
      if (pageSize < 2 || pageSize > 256 ||
          (pageSize & (pageSize - 1u)) != 0) {
        return XPRG_ERR_FAILED;
      }
      const uint32_t pageBase = address & ~((uint32_t)pageSize - 1u);
      const uint16_t offset = (uint16_t)(address - pageBase);
      if ((uint32_t)offset + len > pageSize) return XPRG_ERR_FAILED;
      if (!flashAddrFits(s, pageBase, pageSize)) return XPRG_ERR_FAILED;
      if (!spmcsrConfigured(s) || s.jtagOcdSpmPc == 0) {
        return XPRG_ERR_FAILED;
      }
      CpuCtx ctx;
      uint8_t err = saveCtx(s, ctx);
      if (err != XPRG_ERR_OK) return err;
      err = writeFlashPageRaw(s, address, data, len);
      const uint8_t rerr = restoreCtx(s, ctx);
      return (err != XPRG_ERR_OK) ? err : rerr;
    }
    case XPRG_MEM_TYPE_EEPROM: {
      if (!eepromConfigured(s) || !addrFits(address, len)) {
        return XPRG_ERR_FAILED;
      }
      CpuCtx ctx;
      uint8_t err = saveCtx(s, ctx);
      if (err != XPRG_ERR_OK) return err;
      // Host-configured page grouping. Classic AVR CPU EEPROM exposes only
      // byte programming via EEAR/EEDR/EECR (no CPU page buffer; the 4/8-byte
      // page buffer belongs to the parallel/SPI/JTAG programming interface,
      // which this debug instruction path does not enter), so each page chunk
      // is committed byte-by-byte with EEMPE/EEPE and EEPE ready polling;
      // unaligned/partial/cross-page chunks need no read-modify-write because
      // an EEPROM byte operation touches only the addressed byte (same model
      // as debugWIRE).
      uint16_t pageSize = s.jtagOcdEepPageSize;
      if (pageSize < 2) pageSize = 1;
      uint16_t done = 0;
      while (done < len && err == XPRG_ERR_OK) {
        const uint16_t curAddr = (uint16_t)(address + done);
        const uint16_t off = (uint16_t)(curAddr & (pageSize - 1u));
        uint16_t chunk = (uint16_t)(pageSize - off);
        if (chunk > (uint16_t)(len - done)) {
          chunk = (uint16_t)(len - done);
        }
        for (uint16_t i = 0; i < chunk; i++) {
          err = writeEepromByteRaw(s, (uint16_t)(curAddr + i),
                                   data[done + i]);
          if (err != XPRG_ERR_OK) break;
        }
        done = (uint16_t)(done + chunk);
      }
      const uint8_t rerr = restoreCtx(s, ctx);
      return (err != XPRG_ERR_OK) ? err : rerr;
    }
    default:
      return XPRG_ERR_FAILED;
  }
}
