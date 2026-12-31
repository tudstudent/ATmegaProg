/*
  fake_jtag_ocd_target.h
  Host-side bit-level classic AVR JTAG model for boundary scan and on-chip
  debug host tests.  Derived from FakeJtagTap (pin sampling, TAP FSM, chain
  support through FakeJtagChain).  Models:
    * IEEE 1149.1 EXTEST/SAMPLE_PRELOAD boundary register of configurable
      length (capture input vector, Update-DR latch, EXTEST pin drive),
      IDCODE, BYPASS, configurable USERCODE, AVR_RESET (1-bit reset reg)
    * Classic AVR OCD instructions 0x08 Force Break, 0x09 Run,
      0x0A Execute AVR Instruction (16-bit and 2-word 32-bit scans, plus
      0xFFFF0000 PC read), 0x0B Access OCD Registers (21-bit write,
      5-bit read latch + 16-bit read), 0x0C AVR_RESET
    * OCD register map PSB0/PSB1/PDMSB/PDSB/BCR/BSR/OCDR readback/
      Control+Status with BCR/BSR bit layout documented in
      docs/protocol-reference.md
    * A compact AVR CPU interpreter for the instructions the firmware uses
      for debug access (LDI/MOV/OUT/IN/LD/ST X/LPM/ELPM/SPM/ADIW/JMP/RJMP/
      IJMP/NOP/BREAK) plus flash/EEPROM/SPM/OCDR I/O registers, four
      hardware comparators with program/data/read/write/access/range mask
      modes, change-of-flow break, single step, and software BREAK stop.
      EEPROM models EEMPE/EEPE, EERE, EEPM modes 0 (atomic), 1 (erase only)
      and 2 (write only), plus EEPE busy polling (configurable busy reads or
      stuck-busy) for ready-poll/timeout tests.
  ---------------------------- IMPORTANT ----------------------------
  chainBypassCount_ (set by FakeJtagChain to N-1) skips transport bits
  before the target window; drShiftBit receives only the device's own data
  bits starting at bit 0.  TDO is emitted one captured bit per Shift-DR
  falling edge (decoupled output queue) so both single-device and chain
  scans observe the same waveform timing as the existing fake TAP models.
*/

#pragma once

#include <algorithm>
#include <cstring>
#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "fake_jtag_tap.h"
#include "targets/prog_device_db.h"

class FakeJtagOcdTarget : public FakeJtagTap {
 public:
  FakeJtagOcdTarget() {
    flash_.assign(0x20000, 0xFF);
    sram_.assign(0x10000, 0x00);
    eeprom_.assign(0x400, 0xFF);
    std::memset(regs_, 0, sizeof(regs_));
    std::memset(io_, 0, sizeof(io_));
    spmPageBuf_.assign(256, 0xFF);
    pcField_ = 1;
  }

  // ---- configuration ----
  void setIdcode(uint32_t v) { idcode_ = v; }
  // Classic AVR JTAG OCD revision profile 1..4. Raw tests must set this to
  // the revision their host parameters/IDCODE resolve to; applyDevice()
  // selects the generated table row's revision automatically.
  void setOcdRevision(uint8_t rev) {
    if (rev >= 1 && rev <= 4) {
      ocdRevision_ = rev;
      if (!running_ && !reset_) {
        pcField_ = (pc_ + 1u) & fieldMask();
        jumped_ = false;
      }
    }
  }
  uint8_t ocdRevision() const { return ocdRevision_; }
  void setFlashSize(uint32_t bytes) {
    flash_.assign(bytes ? bytes : 2u, 0xFF);
  }
  void setUserCode(uint8_t opcode, uint32_t value) {
    usercodeOpcode_ = opcode;
    usercodeValue_ = value;
  }
  void setBoundaryBits(uint16_t bits) {
    bsrBits_ = bits;
    boundaryInput_.resize(bits, 0);
    if (boundaryLatch_.size() < bits) boundaryLatch_.resize(bits, 0);
  }
  void setBoundaryInputBit(uint16_t bit, bool v) {
    if (bit >= boundaryInput_.size()) {
      boundaryInput_.resize((size_t)bit + 1, 0);
      if (bit + 1 > bsrBits_) bsrBits_ = (uint16_t)(bit + 1);
    }
    boundaryInput_[bit] = v ? 1 : 0;
  }
  void setBoundaryInput(const std::vector<uint8_t>& bits) {
    boundaryInput_ = bits;
    if (bsrBits_ < boundaryInput_.size()) {
      bsrBits_ = (uint16_t)boundaryInput_.size();
    }
  }
  void setPc(uint32_t pc) {
    pc_ = pc;
    if (!running_ && !reset_ && ocdRevision_ >= 3) {
      pcField_ = (pc_ + 1u) & fieldMask();
      jumped_ = false;
    }
  }
  void setRunning(bool on) {
    running_ = on;
    if (!on && ocdRevision_ >= 3) {
      pcField_ = (pc_ + 1u) & fieldMask();
      jumped_ = false;
    }
  }
  void setFlashWord(uint32_t wordAddr, uint16_t opcode) {
    const size_t o = (size_t)wordAddr * 2u;
    if (o + 1 < flash_.size()) {
      flash_[o] = (uint8_t)(opcode & 0xFF);
      flash_[o + 1] = (uint8_t)(opcode >> 8);
    }
  }
  uint16_t flashWord(uint32_t wordAddr) const {
    const size_t o = (size_t)wordAddr * 2u;
    if (o + 1 >= flash_.size()) return 0xFFFF;
    return (uint16_t)(flash_[o] | ((uint16_t)flash_[o + 1] << 8));
  }
  uint8_t flashByte(uint32_t addr) const {
    return addr < flash_.size() ? flash_[addr] : 0xFF;
  }
  void setFlashByte(uint32_t addr, uint8_t v) {
    if (addr < flash_.size()) flash_[addr] = v;
  }
  void setSram(uint16_t addr, uint8_t v) {
    if (addr < sram_.size()) sram_[addr] = v;
  }
  uint8_t sram(uint16_t addr) const {
    return addr < sram_.size() ? sram_[addr] : 0;
  }
  void setEeprom(uint16_t addr, uint8_t v) {
    if (addr < eeprom_.size()) eeprom_[addr] = v;
  }
  uint8_t eeprom(uint16_t addr) const {
    return addr < eeprom_.size() ? eeprom_[addr] : 0xFF;
  }
  void setReg(uint8_t r, uint8_t v) { regs_[r & 31] = v; }
  uint8_t reg(uint8_t r) const { return regs_[r & 31]; }
  void setSreg(uint8_t v) { sreg_ = v; }
  uint8_t sreg() const { return sreg_; }
  void setSp(uint16_t v) { sp_ = v; }
  uint16_t sp() const { return sp_; }
  void setIoAddrConfig(uint8_t ocdrIo, uint8_t sregIo, uint8_t splIo,
                       uint8_t sphIo, uint8_t spmcsrIo, uint8_t rampzIo,
                       const uint8_t eep[4]) {
    ocdrIo_ = ocdrIo;
    sregIo_ = sregIo;
    splIo_ = splIo;
    sphIo_ = sphIo;
    spmcsrIo_ = spmcsrIo;
    rampzIo_ = rampzIo;
    for (int i = 0; i < 4; i++) eepIo_[i] = eep[i];
  }
  void setFlashPageSize(uint16_t bytes) { flashPageSize_ = bytes; }
  void setExtendedSpmcsrAddr(uint8_t dataAddr) { extendedSpmcsrData_ = dataAddr; }
  // EEPROM EEPE busy model: after an accepted EEPE write trigger, EECR bit1
  // reads busy for `polls` EECR reads (the next read is ready), or forever
  // while stuckBusy is set (EEMPE/EEPE writes are then ignored).
  void setEepromBusyPolls(int polls) { eepromBusyPolls_ = polls > 0 ? polls : 0; }
  void setEepromStuckBusy(bool on) { eepromStuckBusy_ = on; }
  int eepromProgramCount() const { return eepromProgramCount_; }
  uint8_t lastEepromMode() const { return lastEepromMode_; }
  int eepromBusyPollsSeen() const { return eepromBusyPollsSeen_; }
  bool eepromBusy() const { return eepromBusy_; }

  // Configure the fake from a generated classic JTAG table row (identity,
  // flash/EEPROM geometry, OCD I/O map, extended SPMCSR, boundary register).
  void applyDevice(const ProgJtagDevice& d) {
    idcode_ = ((uint32_t)d.jtagPart << 12) | (0x01Fu << 1) | 1u;
    flashPageSize_ = d.flashPage ? d.flashPage : 128;
    if (d.flashSize) flash_.assign(d.flashSize, 0xFF);
    if (d.eepSize) eeprom_.assign(d.eepSize, 0xFF);
    const uint8_t eep[4] = {d.eearhAddr, d.eearlAddr, d.eecrAddr,
                            d.eedrAddr};
    setIoAddrConfig(d.ocdrAddr, d.sregAddr, d.splAddr, d.sphAddr,
                    d.spmcsrAddr, d.rampzAddr, eep);
    extendedSpmcsrData_ = d.spmcsrData;
    setOcdRevision(d.ocdRev);
    // Rev3/4 flash writes must run SPM from the boot page; the generated
    // SPM_PC is the start of the top flash page (in the boot section for
    // every BOOTSZ). Rev1/2 keep the legacy unrestricted host-test model.
    bootStartWords_ = (d.ocdRev >= 3 && d.spmPc) ? d.spmPc : 0;
    if (d.bsBsrBits) setBoundaryBits(d.bsBsrBits);
    if (d.bsIrBits) setIrBits(d.bsIrBits);
  }

  // ---- observations ----
  uint32_t pc() const { return pc_; }
  uint32_t pcField() const { return pcField_; }
  bool running() const { return running_; }
  // Count of strict-protocol violations detected on OCD scans (wrong DR
  // width/layout, 5-bit latch, BREAK injection on rev1, invalid rev1/2
  // 32-bit scan header, instruction execute while running).
  int protocolErrors() const { return protocolErrors_; }
  int rtiRisingEdges() const { return rtiClocks_; }
  // BCR value observed at the last IR 0x09 update.
  uint16_t lastRunBcr() const { return lastRunBcr_; }
  // Number of EERE requests whose 4-cycle latency completed.
  int eereCompletions() const { return eereCompletions_; }
  bool resetHeld() const { return reset_; }
  uint16_t bsr() const { return bsr_; }
  uint16_t bcr() const { return bcr_; }
  uint16_t ocdReg(uint8_t r) const { return ocdRegs_[r & 0x0F]; }
  uint16_t latchedOcdAddr() const { return ocdLatchedAddr_; }
  uint8_t ocdrData() const { return ocdrData_; }
  bool ocdrDirty() const { return ocdrDirty_; }
  uint8_t io(uint8_t addr) const { return io_[addr & 0x3F]; }
  int forceBreakCount() const { return forceBreakCount_; }
  int runCount() const { return runCount_; }
  int extestUpdateCount() const { return extestUpdateCount_; }
  bool boundaryLatchBit(uint16_t bit) const {
    return bit < boundaryLatch_.size() && boundaryLatch_[bit] != 0;
  }
  bool boundaryDriveBit(uint16_t bit) const {
    return extestActive_ && boundaryLatchBit(bit);
  }
  bool extestActive() const { return extestActive_; }
  uint32_t boundaryLatchValue32() const {
    uint32_t v = 0;
    for (uint16_t i = 0; i < 32 && i < boundaryLatch_.size(); i++) {
      if (boundaryLatch_[i]) v |= ((uint32_t)1u << i);
    }
    return v;
  }
  uint8_t lastIr() const { return lastIr_; }
  uint16_t instrExecCount() const { return instrExecCount_; }

 protected:
  uint8_t defaultIr() const override { return idcodeOpcode_; }

  void onTapReset() override {
    extestActive_ = false;
    lastIr_ = idcodeOpcode_;
  }

  void onIrUpdate(uint8_t ir) override {
    ir_ = ir;
    lastIr_ = ir;
    extestActive_ = (ir == extestOpcode_);
    if (ir == forceBreakOpcode_) {
      forceBreakCount_++;
      bsr_ |= kBsnForce;
      pendingOpValid_ = false;
      pendingCycles_ = 0;
      if (running_) {
        running_ = false;
        if (ocdRevision_ >= 3) {
          pcField_ = (pc_ + 1u) & fieldMask();
          jumped_ = false;
        }
      }
      pcBias_ = true;
    } else if (ir == runOpcode_) {
      runCount_++;
      lastRunBcr_ = bcr_;
      bsr_ = 0;
      pendingDataBp_ = 0;
      pendingOpValid_ = false;
      pendingCycles_ = 0;
      if (ocdRevision_ >= 3 && !running_ && !reset_) {
        const uint32_t words = flashWords();
        uint32_t start = jumped_ ? (pcField_ & fieldMask())
                                 : ((pcField_ - 1u) & fieldMask());
        pc_ = start % words;
        jumped_ = false;
      }
      running_ = !reset_;
      pcBias_ = false;
    }
  }

  // Rising TCK edge while the TAP is in Run-Test/Idle. This is where the
  // stopped classic AVR core executes an injected opcode:
  //  - rev1/2: 16-bit execute opcode takes an exact number of RTI cycles;
  //    extra RTI cycles after completion advance the stopped PC by one word
  //    (no drift when no opcode is pending: rev2 RTI drift is unverified).
  //  - rev3/4: exactly one RTI TCK executes the loaded opcode; every RTI TCK
  //    of the stopped core advances the PC field by 2 (OpenMUPP model).
  void onRtiClock() override {
    if (reset_ || running_) return;
    if (ocdRevision_ >= 3) {
      if (pendingOpValid_) {
        pendingOpValid_ = false;
        executeInjectedRev34(pendingOp_);
        advanceEereCycles(1u);
      } else {
        pcField_ = (pcField_ + 2u) & fieldMask();
      }
      return;
    }
    if (pendingOpValid_) {
      if (pendingCycles_ > 0) pendingCycles_--;
      if (pendingCycles_ <= 0) {
        pendingOpValid_ = false;
        rtiDriftArmed_ = true;
        eereTriggered_ = false;
        execOne(pendingOp_, true);
        advanceEereCycles(eereTriggered_ ? 0u : cyclesForOp(pendingOp_));
      }
    } else if (rtiDriftArmed_) {
      // Extra RTI clock after a rev1/2 instruction completed moves the
      // stopped PC by one word (cycle-exact model). RTI clocks before the
      // first injected instruction (IDCODE/attach) do not drift (rev2 RTI
      // drift is not bench-verified; rev2 attach sequence is bench-validated).
      pc_ = (pc_ + 1u) & 0xFFFFu;
    }
  }

  void drCapture() override {
    if (running_ && !reset_) advanceCpu();
    inBits_.clear();
    outBits_.clear();
    outPos_ = 0;
    bypassMode_ = false;
    if (ir_ == idcodeOpcode_) {
      pushBits(outBits_, idcode_, 32);
    } else if (ir_ == bypassOpcode_) {
      // 1-bit BYPASS register: Capture-DR loads 0, then Shift-DR delays TDI
      // by one TCK (tested below); emulate the one-clock delay directly.
      bypassMode_ = true;
      bypassReg_ = false;
    } else if (ir_ == extestOpcode_ || ir_ == sampleOpcode_) {
      outBits_ = boundaryInput_;
      if (outBits_.size() < bsrBits_) outBits_.resize(bsrBits_, 0);
      if (outBits_.size() > bsrBits_) outBits_.resize(bsrBits_);
    } else if (usercodeOpcode_ != 0xFF && ir_ == usercodeOpcode_) {
      pushBits(outBits_, usercodeValue_, 32);
    } else if (ir_ == avrResetOpcode_) {
      pushBits(outBits_, reset_ ? 1u : 0u, 1);
    } else if (ir_ == execOpcode_) {
      if (ocdRevision_ >= 3) {
        pcField_ &= fieldMask();
        pushBits(outBits_, pcField_, fieldBits());
        pushBits(outBits_, flashReadResult_, 16);
      } else {
        rev12ExecField_ =
            (uint16_t)((pc_ + (pcBias_ ? 1u : 0u)) & 0xFFFFu);
        pushBits(outBits_, rev12ExecField_, 16);
        pushBits(outBits_, 0u, 16);
      }
    } else if (ir_ == ocdAccessOpcode_) {
      pushBits(outBits_, ocdResult_, 21);
    } else {
      bypassMode_ = true;  // unknown instruction behaves as BYPASS
      bypassReg_ = false;
    }
  }

  void drShiftBit(bool tdiBit, uint32_t index) override {
    if (bypassMode_) {
      bypassReg_ = tdiBit;
    }
    if (index >= 4096) return;
    if (inBits_.size() <= index) inBits_.resize(index + 1, 0);
    inBits_[index] = tdiBit ? 1 : 0;
  }

  bool drTdoBit() override {
    if (bypassMode_) return bypassReg_;
    if (ir_ == execOpcode_ && ocdRevision_ < 3) {
      // Rev1/2 IR 0x0A capture: low 16 TDO bits are the PC field; the high
      // 16 bits echo 0xFFFF for a 0xFFFF0000 PC-read scan and carry the
      // pipelined flash word for a 0x0000xxxx flash-read scan.
      if (outPos_ < 16) {
        const bool b = ((rev12ExecField_ >> outPos_) & 1u) != 0;
        outPos_++;
        return b;
      }
      const size_t idx = outPos_ - 16;
      const uint32_t hi =
          (inBits_.size() > 16 && inBits_[16]) ? 0xFFFFu : flashReadResult_;
      outPos_++;
      if (idx >= 16) return false;
      return ((hi >> idx) & 1u) != 0;
    }
    if (outPos_ < outBits_.size()) return outBits_[outPos_++] != 0;
    outPos_++;
    return false;
  }

  void drUpdate(uint32_t input, uint32_t width) override {
    (void)input;
    (void)width;
    // inBits_ holds the device's local Shift-DR TDI stream for every clock,
    // including the N-1 extra chain clocks (other devices in BYPASS). A
    // fixed-width parallel data register ends up with the LAST W bits
    // shifted into it, exactly as in real silicon.
    const uint32_t n = (uint32_t)inBits_.size();
    const uint32_t extra = (uint32_t)chainExtraBits_;
    if (ir_ == extestOpcode_ || ir_ == sampleOpcode_) {
      const uint32_t w = (uint32_t)bsrBits_;
      const uint32_t start = n > w ? n - w : 0;
      boundaryLatch_.assign(bsrBits_, 0);
      for (uint32_t i = 0; i < bsrBits_ && start + i < n; i++) {
        boundaryLatch_[i] = inBits_[start + i];
      }
      if (ir_ == extestOpcode_) extestUpdateCount_++;
    } else if (ir_ == avrResetOpcode_) {
      const bool assert = (n >= 1 && inBits_[n - 1] != 0);
      if (assert) {
        reset_ = true;
        running_ = false;
        pc_ = 0;
        pcField_ = 1;
        jumped_ = false;
        bsr_ = 0;
        pendingOpValid_ = false;
        pendingCycles_ = 0;
      } else if (reset_) {
        reset_ = false;
        pc_ = 0;
        pcField_ = 1;
        jumped_ = false;
        running_ = true;
        bsr_ = 0;
      }
    } else if (ir_ == execOpcode_) {
      if (ocdRevision_ >= 3) {
        const uint32_t w = (ocdRevision_ >= 4) ? 38u : 32u;
        if (n != w + extra) {
          protocolError();
          return;
        }
        const uint32_t start = n - w;
        const uint64_t val = bitsValue64(inBits_, start, w);
        const uint32_t field = (uint32_t)(val & fieldMask());
        const uint16_t instr =
            (uint16_t)((val >> fieldBits()) & 0xFFFFu);
        if (field != 0) {
          // Nonzero field reads the flash word at field (wraps at flash
          // size; does not execute or move the PC field). Stays Update-DR.
          flashReadResult_ = flashWord(field % flashWords());
        } else {
          if (running_ || reset_) {
            protocolError();
            return;
          }
          pendingOp_ = instr;
          pendingOpValid_ = true;
          pendingCycles_ = 1;
        }
      } else {
        if (n == 16u + extra) {
          const uint32_t start = n - 16u;
          const uint16_t op =
              (uint16_t)bitsValue(inBits_, start, 16);
          if (running_ || reset_) {
            protocolError();
            return;
          }
          if (op == 0x9598u && ocdRevision_ == 1) {
            protocolError();
            return;
          }
          pendingOp_ = op;
          pendingOpValid_ = true;
          pendingCycles_ = cyclesForOp(op);
        } else if (n == 32u + extra) {
          const uint32_t start = n - 32u;
          const uint32_t lo = bitsValue(inBits_, start, 32);
          const uint16_t high = (uint16_t)(lo >> 16);
          if (high == 0xFFFFu) {
            // 0xFFFF0000 PC-read sentinel: no instruction, no flash arm.
          } else if (high == 0u) {
            if (running_ || reset_) {
              protocolError();
              return;
            }
            flashReadResult_ = flashWord(lo & 0xFFFFu);
          } else {
            protocolError();
          }
        } else {
          protocolError();
        }
      }
    } else if (ir_ == ocdAccessOpcode_) {
      // Strict 21-bit two-scan register access (both scans Update-DR).
      // 5-bit latches and other widths are protocol errors.
      if (n != 21u + extra) {
        protocolError();
        return;
      }
      const uint32_t start = n - 21u;
      const uint32_t lo = bitsValue(inBits_, start, 21);
      const bool rw = ((lo >> 20) & 1u) != 0;
      const uint8_t addr = (uint8_t)((lo >> 16) & 0x0F);
      const uint16_t data = (uint16_t)(lo & 0xFFFFu);
      if (rw) {
        writeOcdReg(addr, data);
        ocdResult_ = lo;
      } else {
        uint16_t v = 0;
        if (addr == 0xC) {
          v = (uint16_t)((uint16_t)ocdrData_ << 8);
          // A read of OCDR returns the byte and clears the full flag. A
          // second read of reg C while empty stays pending and consumes the
          // next byte the core writes (OpenMUPP issue #93 model); the host
          // reads reg 0 on the second scan after reg C to avoid this.
          ocdrPending_ = !ocdrFull_;
          ocdrFull_ = false;
        } else if (addr == 0xD) {
          v = controlValue();
        } else if (addr >= 4 && addr <= 7) {
          v = (ocdRevision_ >= 4)
                  ? (uint16_t)(ocdRegs_[addr] & 0xFFu)
                  : 0u;
        } else if (addr == 8) {
          v = bcr_;
        } else if (addr == 9) {
          v = bsr_;
        } else {
          v = ocdRegs_[addr];
        }
        ocdLatchedAddr_ = addr;
        ocdResult_ = ((uint32_t)addr << 16) | v;
      }
    }
  }

 private:
  static const uint16_t kBsnSoft = 0x0001;
  static const uint16_t kBsnForce = 0x0002;
  static const uint16_t kBsnPdmsb = 0x0004;
  static const uint16_t kBsnPdsb = 0x0008;
  static const uint16_t kBsnPsb1 = 0x0010;
  static const uint16_t kBsnPsb0 = 0x0020;
  static const uint16_t kBsnFlow = 0x0040;
  static const uint16_t kBsnStep = 0x0080;

  const uint8_t idcodeOpcode_ = 0x1;
  const uint8_t extestOpcode_ = 0x0;
  const uint8_t sampleOpcode_ = 0x2;
  const uint8_t bypassOpcode_ = 0xF;
  const uint8_t avrResetOpcode_ = 0xC;
  const uint8_t forceBreakOpcode_ = 0x08;
  const uint8_t runOpcode_ = 0x09;
  const uint8_t execOpcode_ = 0x0A;
  const uint8_t ocdAccessOpcode_ = 0x0B;

  static void pushBits(std::vector<uint8_t>& v, uint32_t value, int bits) {
    for (int i = 0; i < bits; i++) v.push_back((value >> i) & 1u);
  }
  static uint32_t bitsValue(const std::vector<uint8_t>& v, uint32_t start,
                            uint32_t count) {
    uint32_t r = 0;
    for (uint32_t i = 0; i < count && start + i < v.size() && i < 32; i++) {
      if (v[start + i]) r |= ((uint32_t)1u << i);
    }
    return r;
  }
  static uint64_t bitsValue64(const std::vector<uint8_t>& v, uint32_t start,
                              uint32_t count) {
    uint64_t r = 0;
    for (uint32_t i = 0; i < count && start + i < v.size() && i < 64; i++) {
      if (v[start + i]) r |= (1ULL << i);
    }
    return r;
  }

  void protocolError() { protocolErrors_++; }
  uint8_t fieldBits() const { return ocdRevision_ >= 4 ? 22u : 16u; }
  uint32_t fieldMask() const {
    return ocdRevision_ >= 4 ? 0x3FFFFFu : 0xFFFFu;
  }
  uint32_t flashWords() const {
    const uint32_t words = (uint32_t)(flash_.size() / 2u);
    return words ? words : 1u;
  }

  static int cyclesForOp(uint16_t op) {
    if (op == 0x9409u || op == 0x9419u || op == 0x9632u ||
        op == 0x910Cu || op == 0x930Cu) return 2;  // ijmp/eijmp/adiw/ld/st
    if ((op & 0xFE0Eu) == 0x940Cu || (op & 0xFE0Eu) == 0x940Eu) return 3;
    if ((op & 0xF000u) == 0xC000u) return 2;      // rjmp
    if ((op & 0xF800u) == 0xB800u || (op & 0xF800u) == 0xB000u) return 1;
    if (op == 0x95E8u) return 4;                  // spm
    return 1;
  }

  uint16_t controlValue() const {
    if (reset_) return 0;
    if (!running_) {
      return (uint16_t)(0x000Cu | (ocdrFull_ ? 0x0010u : 0u));
    }
    return (uint16_t)(((bcr_ >> 14) & 1u) | (ocdrFull_ ? 0x0010u : 0u));
  }

  void writeOcdReg(uint8_t reg, uint16_t value) {
    switch (reg) {
      case 0: case 1: case 2: case 3:
        ocdRegs_[reg] = value;
        break;
      case 4: case 5: case 6: case 7:
        // Regs 4..7 hold breakpoint address bits 23..16 on revision 4 only;
        // writes to 0xFFFF read back 0x00FF (low byte).
        ocdRegs_[reg] =
            (ocdRevision_ >= 4) ? (uint16_t)(value & 0xFFu) : 0u;
        break;
      case 8:
        bcr_ = value;
        ocdRegs_[8] = value;
        break;
      case 9:
        // BSR is read-only on classic AVR OCD.
        break;
      case 0xC:
        ocdRegs_[0xC] = value;
        break;
      case 0xD:
        ocdRegs_[0xD] = value;  // write stored for observation; read dynamic
        break;
      default:
        ocdRegs_[reg] = value;
        break;
    }
  }

  // ---- CPU/model state ----
  uint32_t idcode_ = (0x9702u << 12) | (0x01Fu << 1) | 1u;
  uint8_t usercodeOpcode_ = 0xFF;
  uint32_t usercodeValue_ = 0;
  uint16_t bsrBits_ = 0;
  std::vector<uint8_t> boundaryInput_;
  std::vector<uint8_t> boundaryLatch_;
  bool extestActive_ = false;
  int extestUpdateCount_ = 0;
  bool bypassMode_ = false;
  bool bypassReg_ = false;
  std::vector<uint8_t> inBits_;
  std::vector<uint8_t> outBits_;
  size_t outPos_ = 0;

  std::vector<uint8_t> flash_;
  std::vector<uint8_t> sram_;
  std::vector<uint8_t> eeprom_;
  std::vector<uint8_t> spmPageBuf_;
  uint16_t flashPageSize_ = 128;
  uint8_t regs_[32];
  uint8_t sreg_ = 0;
  uint16_t sp_ = 0x08FF;
  uint32_t pc_ = 0;
  uint32_t pcField_ = 1;
  bool jumped_ = false;
  uint8_t ocdRevision_ = 2;
  int protocolErrors_ = 0;
  bool running_ = false;
  bool reset_ = false;
  uint16_t bsr_ = 0;
  uint16_t bcr_ = 0;
  uint16_t ocdRegs_[16];
  uint8_t ocdLatchedAddr_ = 0;
  uint32_t ocdResult_ = 0;
  uint16_t flashReadResult_ = 0;
  uint16_t rev12ExecField_ = 0;
  bool pcBias_ = false;
  uint8_t ocdrData_ = 0;
  bool ocdrDirty_ = false;
  bool ocdrPending_ = false;
  bool ocdrFull_ = false;
  uint8_t io_[64];
  uint8_t ocdrIo_ = 0x31;
  uint8_t sregIo_ = 0x3F;
  uint8_t splIo_ = 0x3D;
  uint8_t sphIo_ = 0x3E;
  uint8_t spmcsrIo_ = 0x37;
  uint8_t extendedSpmcsrData_ = 0;  // e.g. 0x68 on ATmega64/128 (STS/LDS)
  uint8_t rampzIo_ = 0x3B;
  uint8_t eepIo_[4] = {0x1F, 0x1E, 0x1C, 0x1D};
  uint8_t rampz_ = 0;
  uint8_t spmcsr_ = 0;
  uint8_t eepEempe_ = 0;
  int eepromBusyPolls_ = 0;
  int eepromBusyLeft_ = 0;
  bool eepromStuckBusy_ = false;
  bool eepromBusy_ = false;
  int eepromProgramCount_ = 0;
  int eepromBusyPollsSeen_ = 0;
  uint8_t lastEepromMode_ = 0;
  uint8_t lastIr_ = 0x1;
  int forceBreakCount_ = 0;
  int runCount_ = 0;
  uint16_t instrExecCount_ = 0;
  bool pendingOpValid_ = false;
  bool rtiDriftArmed_ = false;
  uint16_t pendingOp_ = 0;
  int pendingCycles_ = 0;
  // EERE read latency: EEDR becomes valid four AVR instruction cycles after
  // the EECR write that sets EERE.
  int eerePendingCycles_ = 0;
  uint8_t eereLatched_ = 0;
  bool eereTriggered_ = false;
  int eereCompletions_ = 0;
  uint16_t lastRunBcr_ = 0;
  uint32_t bootStartWords_ = 0;
  uint16_t pendingDataBp_ = 0;
  // Temporary interpreter state for the current instruction.
  bool flowChanged_ = false;
  bool dataRead_ = false;
  bool dataWrite_ = false;
  uint16_t dataAddr_ = 0;

  // ---- data/IO access ----
  uint8_t ioRead(uint8_t addr) {
    if (addr == ocdrIo_) {
      const uint8_t v = (uint8_t)(ocdrData_ | (ocdrDirty_ ? 0x80u : 0u));
      ocdrDirty_ = false;
      return v;
    }
    if (addr == sregIo_) return sreg_;
    if (addr == splIo_) return (uint8_t)(sp_ & 0xFF);
    if (addr == sphIo_) return (uint8_t)(sp_ >> 8);
    if (addr == rampzIo_) return rampz_;
    if (addr == spmcsrIo_) return spmcsr_;
    if (addr == eepIo_[0]) return io_[addr];
    if (addr == eepIo_[1]) return io_[addr];
    if (addr == eepIo_[2]) {
      // EECR: EEPE (bit1) reads busy until the modeled program time expires;
      // EERE is self-clearing and EEMPE never reads back.
      if (eepromBusy_) {
        eepromBusyPollsSeen_++;
        if (eepromStuckBusy_) return 0x02;
        if (eepromBusyLeft_ > 0) eepromBusyLeft_--;
        if (eepromBusyLeft_ <= 0) eepromBusy_ = false;
        return 0x02;
      }
      return 0;
    }
    if (addr == eepIo_[3]) return io_[addr];
    return io_[addr];
  }

  void ioWrite(uint8_t addr, uint8_t value) {
    if (addr == ocdrIo_) {
      eereTriggered_ = false;
      ocdrData_ = value;
      ocdrDirty_ = true;
      // A pending (armed-but-uncollected) OCDR read consumes this byte and
      // does not set reg D bit 4 (OpenMUPP issue #93 model).
      ocdrFull_ = !ocdrPending_;
      ocdrPending_ = false;
      return;
    }
    if (addr == sregIo_) { sreg_ = value; return; }
    if (addr == splIo_) { sp_ = (uint16_t)((sp_ & 0xFF00u) | value); return; }
    if (addr == sphIo_) { sp_ = (uint16_t)((sp_ & 0x00FFu) | ((uint16_t)value << 8)); return; }
    if (addr == rampzIo_) { rampz_ = value; return; }
    if (addr == spmcsrIo_) {
      spmcsr_ = value;
      return;
    }
    if (addr == eepIo_[0] || addr == eepIo_[1] || addr == eepIo_[3]) {
      io_[addr] = value;
      return;
    }
    if (addr == eepIo_[2]) {
      if (value & 0x04u) eepEempe_ = 1;
      if ((value & 0x01u) && !eepromBusy_) {
        // EERE: latch EEPROM byte after the 4-cycle read latency; EEDR keeps
        // its old value until then (ignored while EEPE is busy).
        const uint16_t ea = (uint16_t)(((uint16_t)io_[eepIo_[0]] << 8) |
                                       io_[eepIo_[1]]);
        eereLatched_ = eeprom(ea);
        eerePendingCycles_ = 4;
        eereTriggered_ = true;
      }
      if ((value & 0x02u) && eepEempe_ && !eepromBusy_) {
        const uint16_t ea = (uint16_t)(((uint16_t)io_[eepIo_[0]] << 8) |
                                       io_[eepIo_[1]]);
        const uint8_t mode = (uint8_t)((value >> 4) & 0x03u);
        if (ea < eeprom_.size()) {
          if (mode == 1u) {
            eeprom_[ea] = 0xFF;  // erase only
          } else if (mode == 2u) {
            eeprom_[ea] = (uint8_t)(eeprom_[ea] & io_[eepIo_[3]]);  // write
          } else {
            eeprom_[ea] = io_[eepIo_[3]];  // atomic erase+write
          }
        }
        lastEepromMode_ = mode;
        eepromProgramCount_++;
        eepEempe_ = 0;
        eepromBusyLeft_ = eepromBusyPolls_;
        eepromBusy_ = (eepromBusyPolls_ > 0) || eepromStuckBusy_;
      }
      return;
    }
    io_[addr] = value;
  }

  uint8_t dataRead(uint16_t addr) {
    if (addr < 0x20) return regs_[addr];
    if (addr <= 0x5F) return ioRead((uint8_t)(addr - 0x20));
    if (extendedSpmcsrData_ != 0 && addr == extendedSpmcsrData_) return spmcsr_;
    return sram_[addr];
  }

  void dataWrite(uint16_t addr, uint8_t value) {
    if (addr < 0x20) { regs_[addr] = value; return; }
    if (addr <= 0x5F) { ioWrite((uint8_t)(addr - 0x20), value); return; }
    if (extendedSpmcsrData_ != 0 && addr == extendedSpmcsrData_) {
      spmcsr_ = value;
      return;
    }
    sram_[addr] = value;
  }

  void recordDataAccess(uint16_t addr, bool write) {
    dataAddr_ = addr;
    if (write) dataWrite_ = true; else dataRead_ = true;
  }

  // ---- comparator matching ----
  static bool dataModeMatch(uint8_t code, bool isWrite) {
    if (code == 0) return !isWrite;          // data read
    if (code == 1) return isWrite;           // data write
    if (code == 2) return true;              // read or write
    return false;
  }
  // A 1 bit in mask means "compare this address bit" (OpenMUPP/AVR060).
  static bool maskedMatch(uint16_t value, uint16_t addr, uint16_t mask) {
    return ((value ^ addr) & mask) == 0;
  }

  bool programAddressMatch(uint8_t slot, uint32_t pc, uint16_t mask) const {
    if (((pc ^ (uint32_t)ocdRegs_[slot]) & mask) != 0) return false;
    if (ocdRevision_ >= 4) {
      // Regs 4..7 hold address bits 23..16 for regs 0..3.
      return ((ocdRegs_[4u + slot] & 0xFFu) == ((pc >> 16) & 0xFFu));
    }
    return ((pc >> 16) & 0xFFu) == 0;
  }

  uint16_t programBpHit(uint32_t pc) const {
    uint16_t hit = 0;
    if ((bcr_ & 0x0800u) && programAddressMatch(0, pc, 0xFFFF)) {
      hit |= kBsnPsb0;
    }
    if ((bcr_ & 0x0400u) && programAddressMatch(1, pc, 0xFFFF)) {
      hit |= kBsnPsb1;
    }
    const bool bmask = (bcr_ & 0x0200u) != 0;
    if (!bmask && (bcr_ & 0x0100u) && ((bcr_ >> 5) & 3u) == 3u) {
      if (programAddressMatch(2, pc, 0xFFFF)) hit |= kBsnPdmsb;
    }
    if (bcr_ & 0x0080u) {
      const uint8_t code = (uint8_t)((bcr_ >> 3) & 3u);
      if (code == 3u) {
        if (bmask) {
          if (programAddressMatch(3, pc, ocdRegs_[2])) hit |= kBsnPdsb;
        } else if (programAddressMatch(3, pc, 0xFFFF)) {
          hit |= kBsnPdsb;
        }
      }
    }
    return hit;
  }

  uint16_t dataBpHit(uint16_t addr, bool write) const {
    uint16_t hit = 0;
    const bool bmask = (bcr_ & 0x0200u) != 0;
    if (!bmask && (bcr_ & 0x0100u)) {
      const uint8_t code = (uint8_t)((bcr_ >> 5) & 3u);
      if (code != 3u && dataModeMatch(code, write)) {
        if (addr == ocdRegs_[2]) hit |= kBsnPdmsb;
      }
    }
    if (bcr_ & 0x0080u) {
      const uint8_t code = (uint8_t)((bcr_ >> 3) & 3u);
      if (code != 3u && dataModeMatch(code, write)) {
        if (bmask) {
          if (maskedMatch(addr, ocdRegs_[3], ocdRegs_[2])) hit |= kBsnPdsb;
        } else if (addr == ocdRegs_[3]) {
          hit |= kBsnPdsb;
        }
      }
    }
    return hit;
  }

  // ---- instruction interpreter ----
  void setZ(uint16_t z) { regs_[30] = (uint8_t)(z & 0xFF); regs_[31] = (uint8_t)(z >> 8); }
  uint16_t getZ() const { return (uint16_t)(regs_[30] | ((uint16_t)regs_[31] << 8)); }

  uint32_t pcMask() const {
    return ocdRevision_ >= 4 ? 0x3FFFFFu : 0xFFFFu;
  }

  void advanceEereCycles(int cycles) {
    if (eerePendingCycles_ <= 0 || cycles <= 0) return;
    eerePendingCycles_ -= cycles;
    if (eerePendingCycles_ <= 0) {
      eerePendingCycles_ = 0;
      io_[eepIo_[3]] = eereLatched_;
      eereCompletions_++;
    }
  }

  void doSpm() {
    // Rev3/4 strict model: SPM only executes from the boot page (the last
    // flash page, matching the generated SPM_PC); rev1/2 host tests keep
    // the legacy unrestricted model.
    const uint32_t words = flashWords();
    const uint32_t at = ((pcField_ + fieldMask()) & fieldMask()) % words;
    if (ocdRevision_ >= 3 && bootStartWords_ != 0 && at < bootStartWords_) {
      return;
    }
    const uint8_t ch = (uint8_t)(spmcsr_ & 0x1Fu);
    const uint32_t addr = ((uint32_t)rampz_ << 16) | getZ();
    const uint16_t ps = flashPageSize_ ? flashPageSize_ : 128;
    const uint32_t base = addr & ~((uint32_t)ps - 1u);
    const uint32_t off = addr - base;
    if (ch == 0x03u) {  // PGERS: flash page erase (page buffer kept)
      for (uint16_t i = 0; i < ps; i++) {
        if (base + i < flash_.size()) flash_[base + i] = 0xFF;
      }
    } else if (ch == 0x05u) {  // PGWRT: page write ANDs buffer into flash
      for (uint16_t i = 0; i < ps; i++) {
        if (base + i < flash_.size()) {
          flash_[base + i] =
              (uint8_t)(flash_[base + i] & spmPageBuf_[i & 0xFFu]);
        }
      }
    } else if (ch == 0x11u) {  // RWWSRE clears the temporary page buffer
      std::fill(spmPageBuf_.begin(), spmPageBuf_.end(), 0xFF);
    } else if (ch == 0x01u) {  // SPMEN: page-buffer load of r1:r0
      if (off + 1 < spmPageBuf_.size()) {
        spmPageBuf_[off] = regs_[0];
        spmPageBuf_[off + 1] = regs_[1];
      }
    }
    spmcsr_ = (uint8_t)(spmcsr_ & 0xE0u);  // command bits self-clear
  }

  bool execOne(uint16_t op, bool debugInjected) {
    uint32_t next = (pc_ + 1u) & pcMask();
    bool flow = false;
    dataRead_ = false;
    dataWrite_ = false;
    eereTriggered_ = false;
    if (op == 0x0000) {
      // NOP
    } else if ((op & 0xF000u) == 0xE000u) {  // LDI Rd,K (r16..r31)
      const uint8_t rd = (uint8_t)(16u + ((op >> 4) & 0x0Fu));
      const uint8_t k = (uint8_t)(((op & 0x0F00u) >> 4) | (op & 0x0Fu));
      regs_[rd] = k;
    } else if ((op & 0xFC00u) == 0x2C00u) {  // MOV Rd,Rr
      const uint8_t d = (uint8_t)(((op >> 4) & 0x1Fu));
      const uint8_t r = (uint8_t)(((op & 0x0Fu)) |
                                  (((op >> 5) & 0x10u)));
      regs_[d & 31] = regs_[r & 31];
    } else if ((op & 0xF800u) == 0xB800u) {  // OUT A,Rr
      const uint8_t a = (uint8_t)((((op >> 5) & 0x30u)) | (op & 0x0Fu));
      const uint8_t r = (uint8_t)(((op >> 4) & 0x1Fu));
      recordDataAccess((uint16_t)(0x20u + a), true);
      ioWrite(a, regs_[r]);
    } else if ((op & 0xF800u) == 0xB000u) {  // IN Rd,A
      const uint8_t a = (uint8_t)((((op >> 5) & 0x30u)) | (op & 0x0Fu));
      const uint8_t d = (uint8_t)(((op >> 4) & 0x1Fu));
      recordDataAccess((uint16_t)(0x20u + a), false);
      regs_[d] = ioRead(a);
    } else if (op == 0x910Cu) {  // LD r16, X
      const uint16_t addr = (uint16_t)(regs_[26] | ((uint16_t)regs_[27] << 8));
      recordDataAccess(addr, false);
      regs_[16] = dataRead(addr);
    } else if (op == 0x930Cu) {  // ST X, r16
      const uint16_t addr = (uint16_t)(regs_[26] | ((uint16_t)regs_[27] << 8));
      recordDataAccess(addr, true);
      dataWrite(addr, regs_[16]);
    } else if ((op & 0xFE0Fu) == 0x9004u || (op & 0xFE0Fu) == 0x9006u ||
               (op & 0xFE0Fu) == 0x9005u || (op & 0xFE0Fu) == 0x9007u) {
      // LPM/ELPM Rd,Z / Rd,Z+. Rev3 hardware test: an injected LPM reads a
      // byte of its own opcode instead of flash (OpenMUPP model for rev<4);
      // rev4 reads flash.
      const bool elpm = (op & 0x0002u) != 0;
      const bool inc = (op & 0x0001u) != 0;
      const uint8_t rd = (uint8_t)((op >> 4) & 0x1Fu);
      if (ocdRevision_ < 4) {
        regs_[rd] = (uint8_t)((getZ() & 1u) ? (op >> 8) : op);
      } else {
        uint32_t addr = getZ();
        if (elpm) addr |= ((uint32_t)rampz_ << 16);
        regs_[rd] = (addr < flash_.size()) ? flash_[addr] : 0xFF;
      }
      if (inc) setZ((uint16_t)(getZ() + 1u));
    } else if (op == 0x95E8u) {  // SPM
      doSpm();
    } else if (op == 0x9632u) {  // ADIW r31:r30, 2
      setZ((uint16_t)(getZ() + 2u));
    } else if ((op & 0xF000u) == 0xC000u) {  // RJMP k
      int16_t k = (int16_t)(op & 0x0FFFu);
      if (k & 0x0800) k = (int16_t)(k | (int16_t)0xF000);
      next = (uint32_t)(pc_ + 1 + k) & pcMask();
      flow = true;
    } else if (op == 0x9409u) {  // IJMP
      next = (uint32_t)getZ() & pcMask();
      flow = true;
      if (debugInjected) pcBias_ = false;
    } else if (op == 0x9419u) {  // EIJMP (EIND:Z)
      next = (((uint32_t)io_[0x3C] << 16) | getZ()) & pcMask();
      flow = true;
    } else if (op == 0x9509u) {  // ICALL (stack push not modeled)
      next = (uint32_t)getZ() & pcMask();
      flow = true;
    } else if (op == 0x9519u) {  // EICALL
      next = (((uint32_t)io_[0x3C] << 16) | getZ()) & pcMask();
      flow = true;
    } else if (op == 0x9598u) {  // BREAK
      if (!debugInjected) {
        if (ocdRevision_ == 1) {
          // Rev1 (ATmega128[A]): BREAK cannot be used for software
          // breakpoints; execute as a no-op and keep running.
        } else {
          bsr_ |= kBsnSoft;
          running_ = false;
          pendingDataBp_ = 0;
          pcBias_ = true;
          if (ocdRevision_ >= 3) {
            pcField_ = (pc_ + 1u) & fieldMask();
            jumped_ = false;
          }
          return false;
        }
      }
    } else {
      // Unknown opcode: NOP-like advance.
    }
    pc_ = next;
    flowChanged_ = flow;
    // Record data breakpoint hits after the instruction completes.
    if (dataRead_ || dataWrite_) {
      const uint16_t hit = dataBpHit(dataAddr_, dataWrite_);
      if (hit) pendingDataBp_ |= hit;
    }
    if (debugInjected) instrExecCount_++;
    return true;
  }

  void executeInjectedRev34(uint16_t op) {
    const uint32_t mask = fieldMask();
    if (op == 0x9419u || op == 0x9519u) {
      const uint32_t target =
          (((uint32_t)io_[0x3C] << 16) | getZ()) & pcMask();
      execOne(op, true);
      pcField_ = (target + 1u) & mask;
      jumped_ = true;
      pc_ = target;
    } else {
      execOne(op, true);
      // OpenMUPP: each injected instruction adds 2 to the PC field.
      pcField_ = (pcField_ + 2u) & mask;
      pc_ = jumped_ ? (pcField_ & mask) : ((pcField_ - 1u) & mask);
    }
    advanceEereCycles(eereTriggered_ ? 0u : cyclesForOp(op));
  }

  void execTwoWord(uint16_t w1, uint16_t w2) {
    if ((w1 & 0xFE0Eu) == 0x940Cu) {  // JMP k
      pc_ = w2;
      flowChanged_ = true;
    } else if ((w1 & 0xFE0Eu) == 0x940Eu) {  // CALL k
      pc_ = w2;
      flowChanged_ = true;
    } else if ((w1 & 0xFE0Fu) == 0x9000u) {  // LDS Rd, k
      const uint8_t rd = (uint8_t)((w1 >> 4) & 0x1Fu);
      recordDataAccess(w2, false);
      regs_[rd & 31] = dataRead(w2);
      pc_ = (uint16_t)(pc_ + 2u);
    } else if ((w1 & 0xFE0Fu) == 0x9200u) {  // STS k, Rr
      const uint8_t rr = (uint8_t)((w1 >> 4) & 0x1Fu);
      recordDataAccess(w2, true);
      dataWrite(w2, regs_[rr & 31]);
      pc_ = (uint16_t)(pc_ + 2u);
    } else {
      execOne(w1, true);
    }
  }

  void stopAtCurrentPc(uint16_t cause) {
    bsr_ |= cause;
    running_ = false;
    pcBias_ = true;
    if (ocdRevision_ >= 3) {
      pcField_ = (pc_ + 1u) & fieldMask();
      jumped_ = false;
    }
  }

  void advanceCpu() {
    if (!running_ || reset_) return;
    for (int step = 0; step < 4096; step++) {
      flowChanged_ = false;
      pendingDataBp_ = 0;
      dataRead_ = false;
      dataWrite_ = false;
      const bool singleStep = (bcr_ & 0x2000u) != 0;
      if (!singleStep) {
        const uint16_t hit = programBpHit(pc_);
        if (hit) {
          if (hit & kBsnPsb0) {
            // Reg 0 is one-shot: its enable clears on a hit.
            bcr_ = (uint16_t)(bcr_ & ~0x0800u);
            ocdRegs_[8] = bcr_;
          }
          stopAtCurrentPc(hit);
          return;
        }
      }
      const uint32_t pcNow = pc_;
      const uint16_t op = flashWord(pcNow);
      if (op == 0x9598u && ocdRevision_ != 1) {  // AVR BREAK instruction
        stopAtCurrentPc(kBsnSoft);
        return;
      }
      eereTriggered_ = false;
      if ((op & 0xFE0Eu) == 0x940Cu || (op & 0xFE0Eu) == 0x940Eu) {
        // JMP/CALL: 2-word instruction; PC becomes the operand word address.
        pc_ = (uint32_t)flashWord(pcNow + 1u) & pcMask();
        flowChanged_ = true;
        advanceEereCycles(3);
      } else if (!execOne(op, false)) {
        return;  // BREAK stop (should not reach; handled above)
      } else {
        advanceEereCycles(eereTriggered_ ? 0 : cyclesForOp(op));
      }
      instrExecCount_++;
      if (pendingDataBp_) {
        stopAtCurrentPc(pendingDataBp_);
        return;
      }
      if (singleStep) {
        // Step clears BCR bit 13.
        bcr_ = (uint16_t)(bcr_ & ~0x2000u);
        ocdRegs_[8] = bcr_;
        stopAtCurrentPc(kBsnStep);
        return;
      }
      if ((bcr_ & 0x1000u) && flowChanged_) {
        stopAtCurrentPc(kBsnFlow);
        return;
      }
    }
  }
};
