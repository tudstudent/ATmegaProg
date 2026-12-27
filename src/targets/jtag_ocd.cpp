/*
  jtag_ocd.cpp
  part of ATmegaProg

  Generic classic AVR JTAG OCD debugger engine, profile-driven by OCD
  revision 1..4 (ocdProfileFor(), keyed only by the revision number resolved
  from the generated table ocdRev or the host JTAG_OCD_REVISION override; no
  device-name or part-number branches). Wire sources:
    * Atmel datasheets ATmega128 (doc2467) / ATmega64A / ATmega16 / ATmega32
      "JTAG Interface and On-chip Debug System": RUN/EXEC/OCD PRIVATE0..3
      instructions 0x08..0x0B, 4-bit IR, OCDR and the four comparator
      architecture (PSB0/PSB1/PDMSB/PDSB).
    * AVR060 "JTAG ICE Communication Protocol" (2524B-AVR-12/03): break
      comparator roles, data break modes, range mask and break causes.
    * FreeICE "AVR JTAG OCD (Private) Commands" (2003) and JOSMA/JTAGICE
      ATmega16 traces: IR 0x08..0x0C sequences, 21-bit OCD register access,
      OCDR readback register 0xC, control bit 15, rev2 16-bit execute with
      exact RTI cycle counts, 0xFFFF0000 PC read, direct 32-bit IR 0x0A
      flash read, and BCR/BSR layout. Revision 2 is the only profile with
      firmware hardware evidence (ATmega64A).
    * OpenMUPP docs/avr-jtag-ocd.md + AvrJtagOcd.h/AvrJtagDebug.h for
      revisions 3 and 4: 32/38-bit IR 0x0A (opcode high 16 bits, field
      16/22 bits), field-0 instruction execution in Run-Test/Idle with
      exactly one RTI TCK per instruction (+2 PC-field drift per RTI),
      nonzero-field two-scan flash reads with word-0 flash-size alias,
      PC-11 + LDI r31/r30 + WDR + EIND + EIJMP + five restore instructions,
      OCDR second-scan reg0, rev4 regs 4..7 high breakpoint bytes, idle
      BCR 0xC000 / keep mask 0x9FFC / step 0xA000, OpenMUPP reset sequence.
      OpenMUPP issue #105 (rev3 128 KiB word 0) and #123 (last-word PC
      wrap) are documented limitations; Cornell's conflicting 16-bit rev3
      execute claim is unresolved; OpenOCD has no classic AVR JTAG OCD
      implementation and is not a source.
    * PyAvrOCD jtag1backend measured BSR bits (X=bit2, Y=bit3, PSB0=bit5,
      step=bit7) with AVR Studio traces for the BCR/BSR bit map.

  Genuine silicon/API limits (documented in docs/protocol-reference.md):
    * Four comparator slots; PDMSB doubles as the PDSB range mask when
      BCR.BMASK is set, so range mode is mutually exclusive with using PDMSB
      as an independent comparator. BCR bit14 is FreeICE's recorded rev2
      break PC-read offset selector; rev3/4 OpenMUPP treats bits 15/14 as
      opaque debugger-written upper bits (not a PC-width select).
    * OCDEN fuse must be programmed and lock bits clear for OCD to operate;
      rev1 (ATmega128[A]) does not support BREAK software breakpoints.
    * Revision 1 is experimental/rev2-like (no hardware validation); rev3/4
      are host-model-tested only. The vendor XPROG PC/status and SPM_PC API
      remains 16-bit, so >64K-word parts (rev4 ATmega2560 family) cannot
      reach the top boot page via SPM_PC and the table sets SPM_PC=0 (flash
      writes fail cleanly) while rev4 flash reads use full 22-bit wire word
      addresses; rev3 rejects word addresses above its 16-bit field and the
      unrepresentable word-0 alias of 128 KiB rev3 parts (OpenMUPP #105).
      No injected LPM/ELPM flash read and no 2-word JMP/STS execute path is
      used on any profile.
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

// Timeouts (bounded polling; rev3/4 use the same generous limits because
// FORCE_BREAK can take ~70 ms and a single step ~140 ms at 200 kHz TCK).
const uint16_t kMaxWaitMs = 60000;

// Classic AVR opcodes used for CPU-internal debug access.
const uint16_t kOpSpm = 0x95E8;
const uint16_t kOpAdiwR30Inc2 = 0x9632;  // adiw r30, 2
const uint16_t kOpLdR16X = 0x910C;       // ld r16, X
const uint16_t kOpStXR16 = 0x930C;       // st X, r16
const uint16_t kOpIjmp = 0x9409;         // ijmp (1-word)
const uint16_t kOpEijmp = 0x9419;        // eijmp (EIND:Z)
const uint16_t kOpWdr = 0x95A8;          // wdr (used in rev3/4 PC write)
const uint16_t kOpBreak = 0x9598;        // break
const uint8_t kIoEind = 0x3C;            // EIND I/O address (rev3/4 PC write)

// Classic AVR JTAG OCD revision profile. Keyed only by the OCD revision
// number 1..4 (ATDF/avrdude ocdrev metadata or host override), never by a
// device name or part number. Only revision 2 is hardware-validated on
// ATmega64A; revision 1 is experimental (rev2-like, no BREAK software
// breakpoints), revision 3 and 4 follow the OpenMUPP reference sequences.
struct OcdProfile {
  uint8_t revision;
  bool experimental;
  // IR 0x0A and PC/field model.
  bool cycleExactExec;   // rev1/2: 16-bit execute, exact RTI cycle count
  uint8_t execDrBits;    // 16 (rev1/2), 32 (rev3), 38 (rev4)
  uint8_t fieldBits;     // 0 (rev1/2), 16 (rev3), 22 (rev4)
  uint8_t pcFieldBits;   // 16 (rev1/2/3), 22 (rev4)
  uint32_t pcFieldMask;
  bool fieldFlashRead;   // rev3/4 nonzero-field two-scan flash read
  bool eijmpPcWrite;     // rev3/4 Z=PC-11 + WDR + EIND + EIJMP + restore
  bool breakInstruction; // false rev1 (ATmega128[A]: no BREAK SW BP)
  bool highBreakRegs;    // rev4 regs 4..7 = breakpoint address bits 23..16
  bool writeCtrlEnOcdr;  // rev1/2 write reg D bit15; rev3/4 do not
  bool openMuppBcr;      // rev3/4 idle/step BCR upper-bit handling
  uint16_t idleBcr;      // rev3/4 0xC000, rev1/2 0 (preserve rev2 wire)
  uint16_t keepMask;     // 0x9FFC
  uint16_t stepBcr;      // rev3/4 0xA000, rev1/2 0x2000 (+timers)
  uint16_t haltTimeoutMs;
  uint16_t stepTimeoutMs;
  uint16_t resetTimeoutMs;
  uint8_t eereNops;      // EERE read latency: four NOP instruction cycles
};

const OcdProfile* ocdProfileFor(uint8_t rev) {
  static const OcdProfile kRev1 = {
      1, true, true, 16, 0, 16, 0xFFFFu, false, false, false, false, true,
      false, 0x0000u, 0x9FFCu, 0x2000u, 1000, 2000, 1000, 4};
  static const OcdProfile kRev2 = {
      2, false, true, 16, 0, 16, 0xFFFFu, false, false, true, false, true,
      false, 0x0000u, 0x9FFCu, 0x2000u, 1000, 2000, 1000, 4};
  static const OcdProfile kRev3 = {
      3, false, false, 32, 16, 16, 0xFFFFu, true, true, true, false, false,
      true, 0xC000u, 0x9FFCu, 0xA000u, 1000, 2000, 1000, 4};
  static const OcdProfile kRev4 = {
      4, false, false, 38, 22, 22, 0x3FFFFFu, true, true, true, true, false,
      true, 0xC000u, 0x9FFCu, 0xA000u, 1000, 2000, 1000, 4};
  switch (rev) {
    case 1: return &kRev1;
    case 2: return &kRev2;
    case 3: return &kRev3;
    case 4: return &kRev4;
    default: return 0;
  }
}

const OcdProfile& ocdProfile(const Session& s) {
  static const OcdProfile kInvalid = {
      0, true, false, 32, 16, 16, 0xFFFFu, true, false, false, false, false,
      true, 0x0000u, 0x9FFCu, 0x2000u, 1000, 2000, 1000, 4};
  const OcdProfile* p = ocdProfileFor(s.jtagOcdRevision);
  return p ? *p : kInvalid;
}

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
// All non-execute OCD scans stay in Update-IR/Update-DR (no Run-Test/Idle
// clock). Only an instruction-execute scan with field 0 ends in
// Run-Test/Idle; the next scan's first RTI TCK executes the queued opcode.
// Rev1/2 execute cycle-by-cycle in RTI via explicit extra RTI clocks (rev2
// bench-validated); rev3/4 execute exactly one instruction per RTI TCK and
// every extra RTI TCK of the stopped core drifts the PC field by +2.
void ocdIr(Session& s, uint8_t ir) {
  (void)jtagIrScanBitsEnd(s, ir, 4, false);
}

void ocdDr(Session& s, uint64_t in, uint8_t bits, uint64_t* out,
           bool endIdle) {
  jtagDrScan64End(s, in, bits, out, endIdle);
}

uint8_t readOcdrByte(Session& s, uint8_t& value);
uint8_t readIoToOcdr(Session& s, uint8_t ioAddr, uint8_t& value);

uint8_t ocdWriteReg(Session& s, uint8_t reg, uint16_t value) {
  ocdIr(s, kIrOcdAccess);
  uint64_t in = 0x100000ull | ((uint64_t)(reg & 0x0Fu) << 16) | value;
  ocdDr(s, in, 21, 0, false);
  return XPRG_ERR_OK;
}

uint8_t ocdReadReg(Session& s, uint8_t reg, uint16_t& value) {
  ocdIr(s, kIrOcdAccess);
  // IR 0x0B selects a 21-bit DR: bit20=RW, bits19..16=register, bits15..0=data.
  // A read is two 21-bit scans; each scan returns the result of the scan
  // before it. After reading reg C (OCDR) the second scan must address reg 0
  // so a pending OCDR read is not left armed (rev3/4 hardware-tested,
  // preserved for rev1/2 where the current rev2 sequence is bench-validated).
  const uint64_t cmd = (uint64_t)(reg & 0x0Fu) << 16;
  uint64_t r = 0;
  ocdDr(s, cmd, 21, 0, false);
  ocdDr(s, (reg == kOcdRegOcdr) ? 0ull : cmd, 21, &r, false);
  if (((r >> 16) & 0x1Full) != (uint64_t)(reg & 0x0Fu)) {
    return XPRG_ERR_FAILED;
  }
  value = (uint16_t)(r & 0xFFFFu);
  return XPRG_ERR_OK;
}

// Execute one AVR instruction in the stopped core.
// Rev1/2: queue a 16-bit opcode, supply exactly `cycles` RTI TCK cycles
// (cycle-exact rev2 model), then end in Update-IR. Rev3/4: 32/38-bit scan
// with instruction bits high16 and field 0, ending in Run-Test/Idle; the
// next IR scan clocks exactly one RTI TCK (which executes the instruction)
// and ends in Update-IR, so no extra RTI clocks or field drift occur.
uint8_t execN(Session& s, uint16_t opcode, uint8_t cycles) {
  if (cycles == 0) cycles = 1;
  const OcdProfile& p = ocdProfile(s);
  ocdIr(s, kIrExecInstr);
  uint64_t r = 0;
  if (p.cycleExactExec) {
    ocdDr(s, opcode, 16, &r, true);
    for (uint8_t i = 1; i < cycles; i++) {
      (void)jtagIrScanBitsEnd(s, kIrExecInstr, 4, true);
    }
    ocdIr(s, kIrExecInstr);
    return XPRG_ERR_OK;
  }
  const uint64_t in = (uint64_t)opcode << p.fieldBits;
  ocdDr(s, in, p.execDrBits, &r, true);  // field 0: execute in RTI
  ocdIr(s, kIrExecInstr);                // one RTI TCK + flush to Update-IR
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
// (OUT), while parts with extended-I/O SPMCSR (data address >= 0x60, e.g.
// 0x68) write it with a one-word X-pointer + ST X,r16; two-word STS is never
// injected as a single execute scan on any profile.
uint8_t writeSpmcsr(Session& s, uint8_t value) {
  uint8_t err = exec16(s, opLdi(16, value));
  if (err != XPRG_ERR_OK) return err;
  if (s.jtagOcdSpmcsrData != 0) {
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

// Read the raw PC field without executing or moving the PC.
// Rev1/2: 32-bit IR 0x0A scan of 0xFFFF0000; captured low 16 TDO bits.
// Rev3/4: one IR 0x0A scan with a nonzero field (word 1) reads that flash
// word (ignored) and returns the current PC field in the low field bits; it
// stays in Update-DR, so no RTI TCK and no PC drift occur.
uint8_t readPcFieldRaw(Session& s, uint32_t& field) {
  const OcdProfile& p = ocdProfile(s);
  ocdIr(s, kIrExecInstr);
  uint64_t r = 0;
  if (p.fieldFlashRead) {
    const uint64_t in = (0xFFFFull << p.fieldBits) | 1ull;
    ocdDr(s, in, p.execDrBits, &r, false);
    field = (uint32_t)(r & p.pcFieldMask);
  } else {
    ocdDr(s, 0xFFFF0000ull, 32, &r, false);
    field = (uint32_t)(r & 0xFFFFu);
  }
  return XPRG_ERR_OK;
}

uint8_t readPcActual(Session& s, uint16_t& pc) {
  uint32_t raw = 0;
  const uint8_t err = readPcFieldRaw(s, raw);
  if (err != XPRG_ERR_OK) return err;
  const OcdProfile& p = ocdProfile(s);
  uint32_t v = raw & p.pcFieldMask;
  if (s.jtagOcdPcBias) v = (v - 1u) & p.pcFieldMask;
  if (p.fieldFlashRead && s.jtagOcdPcFieldComp != 0) {
    v = (v - (uint32_t)s.jtagOcdPcFieldComp) & p.pcFieldMask;
  }
  pc = (uint16_t)(v & 0xFFFFu);
  return XPRG_ERR_OK;
}

// Rev1/2 PC write: load Z = target-2, execute IJMP, restore r31/r30. This
// preserves r16/EIND and is the hardware-validated rev2 sequence.
uint8_t writePcIjmpPreserveZ(Session& s, uint16_t wordPc, uint8_t r31v,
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
  if (err == XPRG_ERR_OK) {
    s.jtagOcdPcBias = 0;
    s.jtagOcdPcFieldComp = 0;
  }
  return err;
}

// Rev3/4 PC write (OpenMUPP): Z = (PC - 11) masked to the PC field,
// LDI r31, LDI r30, WDR, LDI r16 + OUT EIND, EIJMP, then the five restore
// instructions LDI r31, LDI r30, LDI r16 + OUT EIND, LDI r16. The five
// instructions after EIJMP add 10 to Z+1, so the final PC field equals the
// target word PC. Clobbers/restores r16, r30, r31 and EIND; the caller
// passes the values to keep.
uint8_t writePcEijmp(Session& s, uint16_t wordPc, uint8_t r16v,
                     uint8_t r30v, uint8_t r31v, uint8_t eindv) {
  const OcdProfile& p = ocdProfile(s);
  const uint32_t z = ((uint32_t)wordPc - 11u) & p.pcFieldMask;
  uint8_t err = exec16(s, opLdi(31, (uint8_t)((z >> 8) & 0xFFu)));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(30, (uint8_t)(z & 0xFFu)));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, kOpWdr);
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(16, (uint8_t)((z >> 16) & 0xFFu)));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opOut(kIoEind, 16));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, kOpEijmp);
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(31, r31v));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(30, r30v));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(16, eindv));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opOut(kIoEind, 16));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(16, r16v));
  if (err == XPRG_ERR_OK) {
    s.jtagOcdPcBias = 0;
    s.jtagOcdPcFieldComp = 0;
  }
  return err;
}

uint8_t writePcPreserve(Session& s, uint16_t wordPc, uint8_t r16v,
                        uint8_t r30v, uint8_t r31v, uint8_t eindv) {
  const OcdProfile& p = ocdProfile(s);
  if (p.eijmpPcWrite) {
    return writePcEijmp(s, wordPc, r16v, r30v, r31v, eindv);
  }
  (void)r16v;
  (void)eindv;
  return writePcIjmpPreserveZ(s, wordPc, r31v, r30v);
}

// Set the word PC and leave the temporary registers clobbered (caller
// restores all CPU state afterwards; used by the SPM flash-write path).
uint8_t writePcClobberZ(Session& s, uint16_t wordPc) {
  const OcdProfile& p = ocdProfile(s);
  if (p.eijmpPcWrite) return writePcEijmp(s, wordPc, 0, 0, 0, 0);
  uint8_t err = exec16(s, opLdi(31, (uint8_t)(wordPc >> 8)));
  if (err != XPRG_ERR_OK) return err;
  err = exec16(s, opLdi(30, (uint8_t)(wordPc & 0xFF)));
  if (err != XPRG_ERR_OK) return err;
  err = execN(s, kOpIjmp, 2);
  if (err == XPRG_ERR_OK) {
    s.jtagOcdPcBias = 0;
    s.jtagOcdPcFieldComp = 0;
  }
  return err;
}

uint8_t writePcHardware(Session& s, uint16_t wordPc) {
  const OcdProfile& p = ocdProfile(s);
  if (p.eijmpPcWrite) {
    uint8_t r16v = 0, r30v = 0, r31v = 0, eindv = 0;
    uint8_t err = readRegRaw(s, 16, r16v);
    if (err != XPRG_ERR_OK) return err;
    err = readRegRaw(s, 30, r30v);
    if (err != XPRG_ERR_OK) return err;
    err = readRegRaw(s, 31, r31v);
    if (err != XPRG_ERR_OK) return err;
    err = readIoToOcdr(s, kIoEind, eindv);
    if (err != XPRG_ERR_OK) return err;
    return writePcEijmp(s, wordPc, r16v, r30v, r31v, eindv);
  }
  uint8_t r30 = 0, r31 = 0;
  uint8_t err = readRegRaw(s, 30, r30);
  if (err != XPRG_ERR_OK) return err;
  err = readRegRaw(s, 31, r31);
  if (err != XPRG_ERR_OK) return err;
  return writePcIjmpPreserveZ(s, wordPc, r31, r30);
}

uint8_t forceBreak(Session& s) {
  ocdIr(s, kIrForceBreak);
  s.jtagOcdPcBias = 1;
  s.jtagOcdPcFieldComp = 0;
  return XPRG_ERR_OK;
}

uint8_t runTarget(Session& s) {
  ocdIr(s, kIrRun);
  s.jtagOcdPcBias = 1;
  s.jtagOcdPcFieldComp = 0;
  return XPRG_ERR_OK;
}

uint8_t enableOcdr(Session& s) {
  uint16_t d = 0;
  uint8_t err = ocdReadReg(s, kOcdRegCtrl, d);
  if (err != XPRG_ERR_OK) return err;
  const OcdProfile& p = ocdProfile(s);
  if (!p.writeCtrlEnOcdr) return XPRG_ERR_OK;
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

// Rev3/4 attach can leave a compensated field offset when the core was
// already stopped; normalize it into the PC field before a RUN/STEP so the
// hardware starts at the cached architectural PC.
uint8_t normalizePcBeforeRun(Session& s) {
  const OcdProfile& p = ocdProfile(s);
  if (!p.eijmpPcWrite) return XPRG_ERR_OK;
  // Rev3/4 write the cached architectural PC back before each run/step (as
  // the OpenMUPP write-back does). This also normalizes any attach-time
  // field compensation or injected-instruction field drift into a clean
  // PC field with the jump-back state the core starts from.
  return writePcHardware(s, s.jtagOcdPc);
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
  // Classic AVR instruction cycle counts for opcodes the debugger injects
  // (rev1/2 cycle-exact RTI execution; rev3/4 ignore the cycle count).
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
  const OcdProfile& p = ocdProfile(s);
  // Rev3/4 follow OpenMUPP: the BCR baseline keeps the idle upper bits
  // (0xC000) and the keep mask 0x9FFC is honoured for explicit writes.
  // Rev1/2 preserve the hardware-validated rev2 BCR bit values (baseline 0;
  // RUNTIMER/FLOW/comparator bits only).
  uint16_t bcr = p.openMuppBcr ? p.idleBcr : 0;
  if (flags & XPRG_JTAG_FLAG_TIMERS) bcr |= kBcrRuntimer;
  if (flags & XPRG_JTAG_FLAG_FLOW) bcr |= kBcrEnFlow;
  const bool range = rangeMode(s.jtagOcdBpMode[3]);
  bool ok = true;

  auto writeBreakReg = [&](uint8_t slot, uint16_t addr) {
    if (!ok) return;
    if (ocdWriteReg(s, slot, addr) != XPRG_ERR_OK) ok = false;
    if (p.highBreakRegs && ok) {
      // Rev4 regs 4..7 hold address bits 23..16 of regs 0..3. The XPROG
      // breakpoint API is 16-bit, so the high byte generated here is zero,
      // but the registers still have to be loaded (and cleared on enter).
      if (ocdWriteReg(s, (uint8_t)(4u + slot),
                      (uint16_t)((addr >> 16) & 0xFFu)) != XPRG_ERR_OK) {
        ok = false;
      }
    }
  };

  for (uint8_t slot = 0; slot < 4; slot++) {
    const bool extra = (extraSlot >= 0 && (uint8_t)extraSlot == slot);
    const uint8_t mode = extra ? XPRG_JTAG_BP_MODE_PROGRAM
                               : s.jtagOcdBpMode[slot];
    const uint16_t addr = extra ? extraAddr : s.jtagOcdBpAddr[slot];
    if (slot == 0) {
      if (mode == XPRG_JTAG_BP_MODE_PROGRAM) {
        writeBreakReg(0, addr);
        bcr |= kBcrEnPsb0;
      }
    } else if (slot == 1) {
      if (mode == XPRG_JTAG_BP_MODE_PROGRAM) {
        writeBreakReg(1, addr);
        bcr |= kBcrEnPsb1;
      }
    } else if (slot == 2) {
      if (range) continue;  // PDMSB holds the PDSB range mask
      if (mode != XPRG_JTAG_BP_MODE_OFF) {
        writeBreakReg(2, addr);
        bcr |= kBcrEnPdmsb;
        bcr |= (uint16_t)((uint16_t)modeToCode(mode) << 5);
      }
    } else {
      if (mode == XPRG_JTAG_BP_MODE_OFF) continue;
      if (rangeMode(mode)) {
        writeBreakReg(2, s.jtagOcdBpMask[3]);
        writeBreakReg(3, addr);
        bcr |= (uint16_t)(kBcrBmask | kBcrEnPdsb);
        bcr |= (uint16_t)((uint16_t)modeToCode(rangeBaseMode(mode)) << 3);
      } else {
        writeBreakReg(3, addr);
        bcr |= kBcrEnPdsb;
        bcr |= (uint16_t)((uint16_t)modeToCode(mode) << 3);
      }
    }
  }
  if (!ok) return XPRG_ERR_FAILED;
  return ocdWriteReg(s, kOcdRegBcr, bcr);
}

// ---- CPU context preservation ---------------------------------------------
struct CpuCtx {
  uint8_t regs[32];
  uint8_t sreg;
  uint8_t rampz;
  uint8_t eind;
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
  c.eind = 0;
  const OcdProfile& p = ocdProfile(s);
  if (p.eijmpPcWrite) {
    err = readIoToOcdr(s, kIoEind, c.eind);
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
  return writePcPreserve(s, c.pc, c.regs[16], c.regs[30], c.regs[31],
                         c.eind);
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
      } else if (ocdProfile(s).eijmpPcWrite && io == kIoEind) {
        out[i] = c.eind;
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
      } else if (ocdProfile(s).eijmpPcWrite && io == kIoEind) {
        c.eind = v;  // restored by the rev3/4 PC write backend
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

bool flashByteRangeFits(const Session& s, uint32_t address, uint32_t len) {
  if (!flashAddrFits(s, address, len)) return false;
  if (s.jtagOcdFlashSize != 0 &&
      (address > s.jtagOcdFlashSize ||
       len > s.jtagOcdFlashSize - address)) {
    return false;
  }
  return true;
}

bool flashWordAddressValid(const Session& s, uint32_t wordAddr) {
  const OcdProfile& p = ocdProfile(s);
  if (!p.fieldFlashRead) {
    // Rev1/2 direct 32-bit IR 0x0A pipeline: low 16 bits are the word
    // address; higher word addresses would alias and are rejected.
    return wordAddr <= 0xFFFFu;
  }
  if (wordAddr == 0) {
    // Field 0 executes an instruction, so word 0 is read through the alias
    // equal to the flash size in words (OpenMUPP). It must fit the field
    // (rev3 16-bit parts >=128 KiB fail cleanly: OpenMUPP issue #105) and
    // requires the table/device flash size; an unknown size fails cleanly.
    if (s.jtagOcdFlashSize == 0 || (s.jtagOcdFlashSize & 1u) != 0) {
      return false;
    }
    const uint32_t words = s.jtagOcdFlashSize / 2u;
    return words != 0 && words <= p.pcFieldMask;
  }
  return wordAddr <= p.pcFieldMask;
}

uint8_t readFlashWordHardware(Session& s, uint32_t wordAddr, uint16_t& word) {
  const OcdProfile& p = ocdProfile(s);
  if (!flashWordAddressValid(s, wordAddr)) return XPRG_ERR_FAILED;
  ocdIr(s, kIrExecInstr);
  uint64_t r = 0;
  if (!p.fieldFlashRead) {
    // Rev1/2 direct flash read: two 32-bit IR 0x0A scans with high half
    // 0x0000 and low half word address; TDO bits 31..16 of the second scan
    // return the word armed by the first, bits 15..0 are the PC field.
    // 0xFFFF0000 is reserved for the PC-read sentinel, so high half is 0.
    const uint64_t in = (uint64_t)wordAddr;
    ocdDr(s, in, 32, 0, false);
    ocdDr(s, in, 32, &r, false);
    word = (uint16_t)((r >> 16) & 0xFFFFu);
    return XPRG_ERR_OK;
  }
  // Rev3/4 nonzero-field flash read: two instruction scans, both staying
  // in Update-DR (no RTI clocks, no PC movement). Scan 1 sends the field
  // with the flash word address and returns the current PC field; scan 2
  // sends a nonzero field (the captured PC field, or the address again if
  // it is 0) and returns the requested word in the high 16 TDO bits.
  const uint32_t field =
      (wordAddr == 0) ? (s.jtagOcdFlashSize / 2u) : wordAddr;
  const uint64_t in1 = (0xFFFFull << p.fieldBits) | (uint64_t)field;
  uint64_t r1 = 0;
  ocdDr(s, in1, p.execDrBits, &r1, false);
  uint32_t secondField = (uint32_t)(r1 & p.pcFieldMask);
  if (secondField == 0) secondField = field;
  const uint64_t in2 = (0xFFFFull << p.fieldBits) | (uint64_t)secondField;
  uint64_t r2 = 0;
  ocdDr(s, in2, p.execDrBits, &r2, false);
  word = (uint16_t)((r2 >> p.fieldBits) & 0xFFFFu);
  return XPRG_ERR_OK;
}

bool flashReadRangeValid(const Session& s, uint32_t address, uint16_t len) {
  if (len == 0) return true;
  if (!flashByteRangeFits(s, address, len)) return false;
  const uint32_t firstWord = address >> 1;
  const uint32_t lastWord = (address + (uint32_t)len - 1u) >> 1;
  if (!flashWordAddressValid(s, lastWord)) return false;
  if (firstWord == 0 && !flashWordAddressValid(s, 0)) return false;
  return true;
}

uint8_t readFlashRaw(Session& s, uint32_t address, uint8_t* out,
                     uint16_t len) {
  if (len == 0) return XPRG_ERR_OK;
  if (!flashReadRangeValid(s, address, len)) return XPRG_ERR_FAILED;
  uint16_t i = 0;
  while (i < len) {
    const uint32_t byteAddr = address + i;
    uint16_t word = 0xFFFF;
    const uint8_t err = readFlashWordHardware(s, byteAddr >> 1, word);
    if (err != XPRG_ERR_OK) return err;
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
  if (!flashByteRangeFits(s, pageBase, pageSize)) return XPRG_ERR_FAILED;
  if (!ocdrConfigured(s) || !spmcsrConfigured(s) || s.jtagOcdSpmPc == 0) {
    return XPRG_ERR_FAILED;
  }

  uint8_t pageData[256];
  const bool fullPage = (offset == 0 && len == pageSize);
  if (fullPage) {
    for (uint16_t i = 0; i < pageSize; i++) pageData[i] = data[i];
  } else {
    // Partial in-page write: read-modify-write through the profile flash
    // read path (no injected LPM/ELPM).
    uint8_t err = readFlashRaw(s, pageBase, pageData, pageSize);
    if (err != XPRG_ERR_OK) return err;
    for (uint16_t i = 0; i < len; i++) pageData[offset + i] = data[i];
  }

  const uint16_t addr16 = (uint16_t)pageBase;
  const uint8_t rampz = (uint8_t)(pageBase >> 16);
  const bool useRampz = (s.jtagOcdRampzAddr != 0);
  const OcdProfile& p = ocdProfile(s);
  // Rev3/4: each injected instruction advances the PC field by +2; SPM
  // must run from the boot page, so re-write the debug PC to SPM_PC before
  // every SPM command and reload Z/RAMPZ afterwards. Rev1/2 keep the
  // hardware-validated single PC write + ADIW loop unchanged.
  const bool perSpmPc = p.eijmpPcWrite;
  uint8_t err = XPRG_ERR_OK;
  if (!perSpmPc) {
    err = writePcClobberZ(s, s.jtagOcdSpmPc);
    if (err != XPRG_ERR_OK) return err;
  }

  auto prepareSpmZ = [&](uint16_t zAddr) -> uint8_t {
    if (perSpmPc) {
      uint8_t e = writePcClobberZ(s, s.jtagOcdSpmPc);
      if (e != XPRG_ERR_OK) return e;
    }
    setZRaw(s, zAddr);
    if (useRampz) writeRampzRaw(s, rampz);
    return XPRG_ERR_OK;
  };

  // 1. Page erase: SPMCSR = SPMEN|PGERS (0x03), SPM.
  err = prepareSpmZ(addr16);
  if (err != XPRG_ERR_OK) return err;
  err = writeSpmcsr(s, kSpmcsrPgerS);
  if (err != XPRG_ERR_OK) return err;
  err = execN(s, kOpSpm, 4);
  if (err != XPRG_ERR_OK) return err;
  if (s.jtagOcdSpmDelayMs) halDelayMs(s.jtagOcdSpmDelayMs);

  // 2. Fill the temporary page buffer: r1:r0 = word, SPMCSR=SPMEN, SPM,
  //    ADIW r30,2 (rev1/2) or per-word PC/Z reload (rev3/4).
  if (!perSpmPc) {
    setZRaw(s, addr16);
    if (useRampz) writeRampzRaw(s, rampz);
  }
  for (uint16_t i = 0; i < pageSize; i += 2) {
    if (perSpmPc) {
      err = prepareSpmZ((uint16_t)(addr16 + i));
      if (err != XPRG_ERR_OK) return err;
    }
    err = exec16(s, opLdi(16, pageData[i]));
    if (err != XPRG_ERR_OK) return err;
    err = exec16(s, opMov(0, 16));
    if (err != XPRG_ERR_OK) return err;
    err = exec16(s, opLdi(16, pageData[i + 1]));
    if (err != XPRG_ERR_OK) return err;
    err = exec16(s, opMov(1, 16));
    if (err != XPRG_ERR_OK) return err;
    err = writeSpmcsr(s, kSpmcsrSpen);
    if (err != XPRG_ERR_OK) return err;
    err = execN(s, kOpSpm, 4);
    if (err != XPRG_ERR_OK) return err;
    if (!perSpmPc) {
      err = execN(s, kOpAdiwR30Inc2, 2);
      if (err != XPRG_ERR_OK) return err;
    }
  }

  // 3. Page write: SPMCSR = SPMEN|PGWRT (0x05), SPM.
  err = prepareSpmZ(addr16);
  if (err != XPRG_ERR_OK) return err;
  err = writeSpmcsr(s, kSpmcsrPgwrt);
  if (err != XPRG_ERR_OK) return err;
  err = execN(s, kOpSpm, 4);
  if (err != XPRG_ERR_OK) return err;
  if (s.jtagOcdSpmDelayMs) halDelayMs(s.jtagOcdSpmDelayMs);

  // 4. Re-enable the RWW section: SPMCSR = SPMEN|RWWSRE (0x11), SPM.
  if (perSpmPc) {
    err = prepareSpmZ(addr16);
    if (err != XPRG_ERR_OK) return err;
  }
  err = writeSpmcsr(s, kSpmcsrRwwsre);  // rev1/2 preserve original wire
  if (err != XPRG_ERR_OK) return err;
  err = execN(s, kOpSpm, 4);
  if (err != XPRG_ERR_OK) return err;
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
  // EERE read latency is four AVR cycles; advance the profile's NOP count
  // (four cycles) before reading EEDR so debug instruction stepping does not
  // sample stale data (rev2 hardware-validated; AVR datasheet latency).
  for (uint8_t i = 0; i < ocdProfile(s).eereNops; i++) {
    exec16(s, 0x0000u);
  }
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

// Read Control/Status (reg D) and report whether the core is stopped
// (bit 2). Used by rev3/4; stays in Update-xR (no RTI clocks).
uint8_t readCoreStopped(Session& s, bool& stopped) {
  uint16_t ctrl = 0;
  const uint8_t err = ocdReadReg(s, kOcdRegCtrl, ctrl);
  if (err != XPRG_ERR_OK) return err;
  stopped = (ctrl & 0x0004u) != 0;
  return XPRG_ERR_OK;
}

// Wait for a running target to stop. Rev1/2 poll BSR non-zero (bench-
// validated rev2 sequence). Rev3/4 poll Control/Status bit 2 (OpenMUPP)
// and then read BSR for the cause. Returns OK with state RUNNING if the wait
// expires without a stop event.
uint8_t waitStop(Session& s, uint16_t waitMs, uint8_t out[4]) {
  if (s.jtagOcdState != XPRG_JTAG_STATE_RUNNING) {
    buildStatus(s, out);
    return XPRG_ERR_OK;
  }
  if (waitMs == 0) {
    buildStatus(s, out);
    return XPRG_ERR_OK;
  }
  const OcdProfile& p = ocdProfile(s);
  const uint32_t start = halMillis();
  for (;;) {
    if (p.fieldFlashRead) {
      bool stopped = false;
      uint8_t err = readCoreStopped(s, stopped);
      if (err != XPRG_ERR_OK) return err;
      if (stopped) {
        uint16_t bsr = 0;
        err = ocdReadReg(s, kOcdRegBsr, bsr);
        if (err != XPRG_ERR_OK) return err;
        s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
        s.jtagOcdCause = causeFromBsr(bsr, XPRG_JTAG_CAUSE_STOP);
        uint16_t pc = 0;
        const uint8_t perr = readPcActual(s, pc);
        if (perr != XPRG_ERR_OK) return perr;
        s.jtagOcdPc = pc;
        buildStatus(s, out);
        return XPRG_ERR_OK;
      }
    } else {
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
    }
    if ((uint32_t)(halMillis() - start) >= waitMs) {
      buildStatus(s, out);
      return XPRG_ERR_OK;
    }
  }
}

uint8_t haltTarget(Session& s) {
  if (s.jtagOcdState != XPRG_JTAG_STATE_RUNNING) return XPRG_ERR_OK;
  const OcdProfile& p = ocdProfile(s);
  if (p.openMuppBcr) {
    // OpenMUPP halt sequence: preserve BCR bits via keep mask 0x9FFC and
    // set bit 14 before FORCE_BREAK.
    uint16_t bcr = 0;
    uint8_t err = ocdReadReg(s, kOcdRegBcr, bcr);
    if (err != XPRG_ERR_OK) return err;
    err = ocdWriteReg(s, kOcdRegBcr,
                      (uint16_t)((bcr & p.keepMask) | kBcrBreakPcOffset));
    if (err != XPRG_ERR_OK) return err;
  }
  forceBreak(s);
  const uint32_t start = halMillis();
  for (;;) {
    bool stopped = false;
    uint8_t err = XPRG_ERR_OK;
    if (p.fieldFlashRead) {
      err = readCoreStopped(s, stopped);
    } else {
      uint16_t bsr = 0;
      err = ocdReadReg(s, kOcdRegBsr, bsr);
      if (err == XPRG_ERR_OK && bsr != 0) stopped = true;
    }
    if (err != XPRG_ERR_OK) return err;
    if (stopped) {
      if (p.openMuppBcr) {
        uint16_t bcr = 0;
        if (ocdReadReg(s, kOcdRegBcr, bcr) == XPRG_ERR_OK) {
          // Clear mask/enables/mode2 (bits 9..5) then return to idle.
          (void)ocdWriteReg(s, kOcdRegBcr,
                            (uint16_t)((bcr & p.keepMask) & ~0x03E0u));
        }
        (void)ocdWriteReg(s, kOcdRegBcr, p.idleBcr);
      }
      uint16_t bsr = 0;
      err = ocdReadReg(s, kOcdRegBsr, bsr);
      if (err != XPRG_ERR_OK) return err;
      s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
      s.jtagOcdCause = causeFromBsr(bsr, XPRG_JTAG_CAUSE_FORCE);
      uint16_t pc = 0;
      err = readPcActual(s, pc);
      if (err != XPRG_ERR_OK) return err;
      s.jtagOcdPc = pc;
      return XPRG_ERR_OK;
    }
    if ((uint32_t)(halMillis() - start) >= p.haltTimeoutMs) {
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
  s.jtagOcdPcFieldComp = 0;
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
  s.jtagOcdFlashSize = 0;
  jtagPinsEnter();
  const uint32_t idcode = jtagReadIdcode(s);
  if (!jtagIdcodeIsAtmel(idcode)) {
    jtagPinsLeave();
    return XPRG_ERR_FAILED;
  }
  s.jtagIdcode = idcode;

  // Resolve the OCD revision and table row immediately after IDCODE
  // validation, before any Force Break/OCD/register/PC wire operation.
  // Host SET_PARAM overrides win inside progDbApplyJtag. An unknown IDCODE
  // requires an explicit valid revision override; no rev2 assumption.
  const uint16_t part = (uint16_t)((idcode >> 12) & 0xFFFFu);
  uint16_t idx = 0;
  const bool haveRow = progDbFindJtagByPart(part, &idx);
  if (haveRow) {
    (void)progDbApplyJtag(s, idx);
  } else if ((s.xprogParamOverrides & XPRG_OVR_JTAG_OCD_REVISION) == 0) {
    s.jtagOcdRevision = 0;  // drop any stale table revision
  }
  const OcdProfile* prof = ocdProfileFor(s.jtagOcdRevision);
  if (prof == 0) {
    jtagPinsLeave();
    clearOcdSession(s);
    progDbClearSelection(s);
    s.jtagOcdFlashSize = 0;
    s.progMode = STK_PROGMODE_NONE;
    return XPRG_ERR_FAILED;
  }
  const OcdProfile& p = *prof;
  uint8_t err = XPRG_ERR_OK;
  uint8_t pcComp = 0;
  if (p.eijmpPcWrite) {
    // TAP reset/IDCODE left the TAP in Run-Test/Idle. The IDCODE scan and
    // this first OCD register scan each clock one RTI rising edge; if the
    // core was already stopped, each moves the PC field by +2 (OpenMUPP
    // attach compensation).
    uint16_t ctrl = 0;
    err = ocdReadReg(s, kOcdRegCtrl, ctrl);
    if (err == XPRG_ERR_OK) {
      const bool wasStopped = (ctrl & 0x0004u) != 0;
      pcComp = wasStopped ? 4 : 0;
      forceBreak(s);
      // Bounded wait for FORCE_BREAK to stop the core (~70 ms at 200 kHz).
      const uint32_t start = halMillis();
      for (;;) {
        err = ocdReadReg(s, kOcdRegCtrl, ctrl);
        if (err != XPRG_ERR_OK) break;
        if ((ctrl & 0x0004u) != 0) break;
        if ((uint32_t)(halMillis() - start) >= p.haltTimeoutMs) {
          err = XPRG_ERR_TIMEOUT;
          break;
        }
      }
      if (err == XPRG_ERR_OK) err = ocdWriteReg(s, kOcdRegBcr, p.idleBcr);
    }
  } else {
    // Rev1/2 preserve the hardware-validated sequence: Force Break, enable
    // OCDR (reg D bit 15), clear BCR/comparator registers.
    forceBreak(s);
    err = enableOcdr(s);
    if (err == XPRG_ERR_OK) err = ocdWriteReg(s, kOcdRegBcr, 0);
  }
  if (err == XPRG_ERR_OK) {
    // Clear stale comparator addresses so a fresh session has no breakpoints.
    // Rev4 also clears regs 4..7 (breakpoint address bits 23..16).
    const uint8_t nregs = p.highBreakRegs ? 8 : 4;
    for (uint8_t i = 0; i < nregs && err == XPRG_ERR_OK; i++) {
      err = ocdWriteReg(s, i, 0);
    }
  }
  uint16_t bsr = 0;
  if (err == XPRG_ERR_OK) err = ocdReadReg(s, kOcdRegBsr, bsr);
  uint16_t pc = 0;
  if (err == XPRG_ERR_OK) {
    s.jtagOcdPcBias = 1;
    s.jtagOcdPcFieldComp = pcComp;
    err = readPcActual(s, pc);
  }
  if (err != XPRG_ERR_OK) {
    jtagPinsLeave();
    clearOcdSession(s);
    progDbClearSelection(s);
    s.jtagOcdFlashSize = 0;
    s.progMode = STK_PROGMODE_NONE;
    return err;
  }
  clearOcdSession(s);
  s.jtagOcdActive = 1;
  s.jtagOcdPcBias = 1;
  s.jtagOcdPcFieldComp = pcComp;
  s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
  s.jtagOcdCause = causeFromBsr(bsr, XPRG_JTAG_CAUSE_STOP);
  s.jtagOcdPc = pc;
  s.jtagActiveVariant = XPRG_JTAG_VARIANT_CLASSIC;
  s.progMode = STK_PROGMODE_JTAG;
  return XPRG_ERR_OK;
}

uint8_t jtagOcdLeave(Session& s) {
  if (!s.jtagOcdActive) return XPRG_ERR_OK;  // idempotent, pin-silent
  const OcdProfile& p = ocdProfile(s);
  // Never leave the target stopped in debug state: clear breakpoints and
  // debug control, then Run and release the TAP/pins.
  if (s.jtagOcdState == XPRG_JTAG_STATE_RUNNING) {
    forceBreak(s);
    if (p.fieldFlashRead) {
      bool stopped = false;
      if (readCoreStopped(s, stopped) == XPRG_ERR_OK && !stopped) {
        const uint32_t start = halMillis();
        while ((uint32_t)(halMillis() - start) < p.haltTimeoutMs) {
          if (readCoreStopped(s, stopped) != XPRG_ERR_OK) break;
          if (stopped) break;
        }
      }
    } else {
      uint16_t bsr = 0;
      (void)ocdReadReg(s, kOcdRegBsr, bsr);
    }
  }
  (void)ocdWriteReg(s, kOcdRegBcr, 0);
  if (p.writeCtrlEnOcdr) {
    uint16_t d = 0;
    if (ocdReadReg(s, kOcdRegCtrl, d) == XPRG_ERR_OK) {
      (void)ocdWriteReg(s, kOcdRegCtrl, (uint16_t)(d & 0x7FFFu));
    }
  }
  (void)runTarget(s);
  jtagTapReset(s);
  jtagPinsLeave();
  clearOcdSession(s);
  progDbClearSelection(s);
  s.jtagOcdFlashSize = 0;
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
      uint8_t err = normalizePcBeforeRun(s);
      if (err != XPRG_ERR_OK) return err;
      err = programBreakpoints(s, flags, -1, 0);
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
      const OcdProfile& p = ocdProfile(s);
      uint8_t err = normalizePcBeforeRun(s);
      if (err != XPRG_ERR_OK) return err;
      // Rev1/2 preserve BCR=EN_STEP (session-1.4 trace) with comparators
      // disabled during the step; restore afterward. Rev3/4 use the OpenMUPP
      // step value: (idle & keepMask) | step = 0xA000 (bit15+13, bit14 clear).
      uint16_t bcr;
      if (p.openMuppBcr) {
        bcr = p.stepBcr;
        if (flags & XPRG_JTAG_FLAG_TIMERS) bcr |= kBcrRuntimer;
      } else {
        bcr = kBcrEnStep;
        if (flags & XPRG_JTAG_FLAG_TIMERS) bcr |= kBcrRuntimer;
      }
      if (ocdWriteReg(s, kOcdRegBcr, bcr) != XPRG_ERR_OK) {
        return XPRG_ERR_FAILED;
      }
      runTarget(s);
      s.jtagOcdState = XPRG_JTAG_STATE_RUNNING;
      s.jtagOcdCause = XPRG_JTAG_CAUSE_STOP;
      err = waitStop(s, p.stepTimeoutMs, out);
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
      const OcdProfile& p = ocdProfile(s);
      uint8_t err = XPRG_ERR_OK;
      if (p.openMuppBcr) {
        // OpenMUPP reset: BCR idle, assert AVR_RESET, BCR=0xC298 (mask mode
        // bit9 + reg3 enable bit7 + program mode3), clear reg3/mask and rev4
        // high regs, release reset, poll Control/Status bit2, write idle.
        err = ocdWriteReg(s, kOcdRegBcr, p.idleBcr);
        if (err == XPRG_ERR_OK) {
          ocdIr(s, kIrAvrReset);
          ocdDr(s, 1, 1, 0, false);
          const uint16_t resetBreak = (uint16_t)(
              p.idleBcr | kBcrBmask | kBcrEnPdsb |
              (uint16_t)((uint16_t)modeToCode(XPRG_JTAG_BP_MODE_PROGRAM) << 3));
          err = ocdWriteReg(s, kOcdRegBcr, resetBreak);
        }
        if (err == XPRG_ERR_OK) err = ocdWriteReg(s, kOcdRegPdmsb, 0);
        if (err == XPRG_ERR_OK) err = ocdWriteReg(s, kOcdRegPdsb, 0);
        if (err == XPRG_ERR_OK && p.highBreakRegs) {
          err = ocdWriteReg(s, 6, 0);
          if (err == XPRG_ERR_OK) err = ocdWriteReg(s, 7, 0);
        }
        if (err == XPRG_ERR_OK) {
          ocdIr(s, kIrAvrReset);
          ocdDr(s, 0, 1, 0, false);
          s.jtagOcdState = XPRG_JTAG_STATE_RUNNING;
          const uint32_t start = halMillis();
          for (;;) {
            bool stopped = false;
            err = readCoreStopped(s, stopped);
            if (err != XPRG_ERR_OK) break;
            if (stopped) break;
            if ((uint32_t)(halMillis() - start) >= p.resetTimeoutMs) {
              err = XPRG_ERR_TIMEOUT;
              break;
            }
          }
        }
        (void)ocdWriteReg(s, kOcdRegBcr, p.idleBcr);
        if (err == XPRG_ERR_OK) {
          s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
          s.jtagOcdCause = XPRG_JTAG_CAUSE_RESET;
          s.jtagOcdPcBias = 1;
          s.jtagOcdPcFieldComp = 0;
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
      // Rev1/2 preserve the hardware-validated sequence: assert AVR_RESET,
      // arm PSB0=0, release reset and wait for the reset vector breakpoint
      // (AVR_RESET is IR 0x0C / 1-bit DR; reset-1 trace and freeice JAM
      // reset_avr procedure).
      ocdIr(s, kIrAvrReset);
      ocdDr(s, 1, 1, 0, false);
      ocdWriteReg(s, kOcdRegPsb0, 0);
      ocdWriteReg(s, kOcdRegBcr, kBcrEnPsb0);
      ocdIr(s, kIrAvrReset);
      ocdDr(s, 0, 1, 0, false);
      s.jtagOcdState = XPRG_JTAG_STATE_RUNNING;
      const uint32_t start = halMillis();
      for (;;) {
        uint16_t bsr = 0;
        err = ocdReadReg(s, kOcdRegBsr, bsr);
        if (err != XPRG_ERR_OK) break;
        if (bsr != 0) break;
        if ((uint32_t)(halMillis() - start) >= p.resetTimeoutMs) {
          err = XPRG_ERR_TIMEOUT;
          break;
        }
      }
      if (err == XPRG_ERR_OK) {
        s.jtagOcdState = XPRG_JTAG_STATE_STOPPED;
        s.jtagOcdCause = XPRG_JTAG_CAUSE_RESET;
        s.jtagOcdPcBias = 1;
        s.jtagOcdPcFieldComp = 0;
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
      uint8_t preErr = normalizePcBeforeRun(s);
      if (preErr != XPRG_ERR_OK) return preErr;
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
      // Two-word opcodes cannot be injected as one scan. BREAK is rejected
      // on every profile (rev1 has no BREAK software-breakpoint support at
      // all; rev2-4 preserve the existing API rejection).
      if (op == kOpBreak || isTwoWordOpcode(op)) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      if (!ocdProfile(s).breakInstruction && op == kOpBreak) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      uint8_t xerr = execN(s, op, instructionCycles(op));
      if (xerr != XPRG_ERR_OK) return xerr;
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
      const OcdProfile& p = ocdProfile(s);
      uint16_t pc = 0;
      uint8_t err = readPcActual(s, pc);
      if (err != XPRG_ERR_OK) return err;
      for (uint16_t i = 0; i < len; i++) {
        err = exec16(s, opOut(s.jtagOcdOcdrAddr, (uint8_t)(address + i)));
        if (err != XPRG_ERR_OK) break;
        err = readOcdrByte(s, out[i]);
        if (err != XPRG_ERR_OK) break;
      }
      uint8_t r16 = 0, r30 = 0, r31 = 0, eind = 0;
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
      if (err == XPRG_ERR_OK && p.eijmpPcWrite) {
        if (address <= 16u && len > (uint16_t)(16u - address)) {
          r16 = out[16u - address];
        } else {
          err = readRegRaw(s, 16, r16);
        }
        if (err == XPRG_ERR_OK) {
          err = readIoToOcdr(s, kIoEind, eind);
        }
      }
      const uint8_t rerr = (err == XPRG_ERR_OK)
                               ? writePcPreserve(s, pc, r16, r30, r31, eind)
                               : err;
      s.jtagOcdPc = pc;
      return (err != XPRG_ERR_OK) ? err : rerr;
    }
    case XPRG_MEM_TYPE_APPL:
    case XPRG_MEM_TYPE_BOOT: {
      if (!flashReadRangeValid(s, address, len)) return XPRG_ERR_FAILED;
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
      if (!flashByteRangeFits(s, pageBase, pageSize)) return XPRG_ERR_FAILED;
      // Partial page writes read-modify-write the whole page first; reject
      // unreadable ranges before pin activity as well.
      if ((offset != 0 || len != pageSize) &&
          !flashReadRangeValid(s, pageBase, pageSize)) {
        return XPRG_ERR_FAILED;
      }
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
