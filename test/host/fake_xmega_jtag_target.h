/*
  fake_xmega_jtag_target.h
  Host-side bit-level fake XMEGA JTAG target on the frontend JTAG_PIN_*
  pins. Extends FakeJtagTap with the XMEGA 4-bit IR (IDCODE=0x3 default,
  PDICOM=0x7, BYPASS=0xF) and the 9-bit PDICOM data register carrying the
  PDI controller byte protocol (8 data bits LSB-first + even parity, BREAK
  0xBB+inverted parity, EMPTY 0xEB, DELAY 0xDB). Per the XMEGA A/AU manual
  sections 28/29, TDO changes on falling TCK and is sampled on rising TCK.
  Models the PDI controller instructions used by targets/xmega_nvm.cpp and
  the NVM controller so the shared XMEGA engine can be exercised over JTAG.
*/

#pragma once

#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <vector>

#include "V2commands.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "fake_jtag_tap.h"
#include "targets/prog_device_db.h"

class FakeXmegaJtagTarget : public FakeJtagTap {
 public:
  static const uint8_t kIrIdcode = 0x3;
  static const uint8_t kIrPdicomm = 0x7;
  static const uint8_t kIrBypass = 0xF;

  static const uint32_t kAppBase = 0x00800000;
  static const uint32_t kBootBase = 0x00810000;
  static const uint32_t kUsersigBase = 0x00820000;
  static const uint32_t kFuseBase = 0x00840000;
  static const uint32_t kLockBase = 0x00850000;
  static const uint32_t kEepromBase = 0x00880000;
  static const uint32_t kRegionSize = 0x00010000;
  static const uint16_t kFlashPageSize = 256;
  static const uint32_t kNvmBaseDefault = 0x010001C0;

  FakeXmegaJtagTarget() {
    for (int i = 0; i < 512; i++) pageBuf_[i] = 0xFF;
    crcDat_[0] = 0x34; crcDat_[1] = 0x12; crcDat_[2] = 0x56;
    hosthal::releaseExternal(tdo_.port);
  }

  // ---- configuration ----
  void setIdcode(uint32_t v) { idcode_ = v; }
  uint32_t idcode() const { return idcode_; }
  void setNvmBase(uint32_t v) { nvmBase_ = v; }
  void setEepPageSize(uint16_t v) { eepPageSize_ = v; }
  void setFlashPageSize(uint16_t v) { flashPageSize_ = v; }
  void applyDevice(const ProgXmegaDevice& d) {
    idcode_ = ((uint32_t)d.jtagPart << 12) | (0x01Fu << 1) | 1u;
    nvmBase_ = d.nvmBase;
    eepPageSize_ = d.eepPageSize;
    flashPageSize_ = d.flashPageSize;
    appBase_ = d.appBase;
    appSize_ = d.appSize ? d.appSize : kRegionSize;
    bootBase_ = d.bootBase;
    bootSize_ = d.bootSize ? d.bootSize : kRegionSize;
    userBase_ = d.userBase;
    userSize_ = d.userSize ? d.userSize : kRegionSize;
    fuseBase_ = d.fuseBase;
    fuseSize_ = d.fuseSize ? d.fuseSize : kRegionSize;
    lockBase_ = d.lockBase;
    lockSize_ = d.lockSize ? d.lockSize : kRegionSize;
    eepBase_ = d.eepBase;
    eepSize_ = d.eepSize ? d.eepSize : kRegionSize;
  }
  void setKeyAllowed(bool allowed) { keyAllowed_ = allowed; }
  void setBusyPolls(int polls) { busyPolls_ = polls; }
  void setBusyForever(bool forever) { busyForever_ = forever; }
  void setDelayFrames(int frames) { delayFrames_ = frames; }
  void setDropReads(bool drop) { dropReads_ = drop; }
  void setCrcResult(uint8_t d0, uint8_t d1, uint8_t d2) {
    crcDat_[0] = d0; crcDat_[1] = d1; crcDat_[2] = d2;
  }
  void setMem(uint32_t addr, uint8_t v) { mem_[addr] = v; }
  uint8_t mem(uint32_t addr) const {
    std::map<uint32_t, uint8_t>::const_iterator it = mem_.find(addr);
    return it == mem_.end() ? 0xFF : it->second;
  }

  // ---- observations ----
  int breakFrames() const { return breakFrames_; }
  int pdicomFrames() const { return pdicomFrames_; }
  int parityErrors() const { return parityErrors_; }
  int delayFramesSent() const { return delayFramesSent_; }
  bool keyMatched() const { return keyMatched_; }
  bool nvmen() const { return nvmen_; }
  uint8_t lastIrSeen() const { return lastIr_; }
  uint8_t lastNvmCmd() const { return lastNvmCmd_; }
  int chipEraseCount() const { return chipEraseCount_; }
  int eepromEraseCount() const { return eepromEraseCount_; }
  int pageWriteCount() const { return pageWriteCount_; }
  int byteWriteCount() const { return byteWriteCount_; }
  int bufferEraseCount() const { return bufferEraseCount_; }
  uint8_t resetReg() const { return resetReg_; }
  uint8_t ctrlReg() const { return ctrlReg_; }
  bool resetCleared() const { return resetCleared_; }
  const std::vector<uint8_t>& nvmCmdLog() const { return nvmCmdLog_; }

 protected:
  uint8_t defaultIr() const override { return kIrIdcode; }

  void onTapReset() override {
    // TAP reset returns IR to IDCODE; PDICOM selection ends.
    prevIr_ = kIrIdcode;
    pdTxMode_ = false;
    txFinishing_ = false;
    txQueue_.clear();
    delayLeft_ = 0;
    rxState_ = R_CMD;
    argBytes_ = 0;
    repeatPending_ = false;
  }

  void onIrUpdate(uint8_t ir) override {
    lastIr_ = ir;
    if (ir == kIrPdicomm && prevIr_ != kIrPdicomm) {
      // Switching into PDICOM initializes PDI controller state to RX.
      pdTxMode_ = false;
      txFinishing_ = false;
      txQueue_.clear();
      delayLeft_ = 0;
      rxState_ = R_CMD;
      argBytes_ = 0;
      repeatPending_ = false;
    }
    prevIr_ = ir;
  }

  void drCapture() override {
    if (ir_ == kIrIdcode) {
      shift_ = idcode_; drWidth_ = 32;
    } else if (ir_ == kIrPdicomm) {
      shift_ = nextTxFrame(); drWidth_ = 9;
    } else {
      shift_ = 0; drWidth_ = 1;  // BYPASS
    }
  }

  void drShiftBit(bool tdiBit, uint32_t index) override {
    (void)tdiBit; (void)index;
  }

  bool drTdoBit() override { return (shift_ & 1u) != 0; }

  void drUpdate(uint32_t input, uint32_t width) override {
    if (ir_ != kIrPdicomm) return;
    if (width < 9) return;
    processHostFrame((uint16_t)(input & 0x1FFu));
  }

 private:
  enum PdRxState {
    R_CMD, R_STCS_VAL, R_KEY, R_LDS_ADDR, R_STS_ADDR, R_STS_DATA,
    R_ST_ADDR, R_REPEAT_COUNT, R_STPI_DATA
  };
  enum {
    REG_STATUS = 0x00, REG_RESET = 0x01, REG_CTRL = 0x02,
    NVM_DAT0 = 0x04, NVM_DAT1 = 0x05, NVM_DAT2 = 0x06,
    NVM_CMD = 0x0A, NVM_CTRLA = 0x0B, NVM_STATUS = 0x0F,
    NVM_LOCKBITS = 0x10
  };
  enum {
    NVM_NOOP = 0x00, NVM_CHIPERASE = 0x40, NVM_READNVM = 0x43,
    NVM_LOADFLASHPAGEBUFF = 0x23, NVM_ERASEFLASHPAGEBUFF = 0x26,
    NVM_FLASHCRC = 0x78, NVM_ERASEAPPSEC = 0x20,
    NVM_ERASEAPPSECPAGE = 0x22, NVM_WRITEAPPSECPAGE = 0x24,
    NVM_ERASEWRITEAPPSECPAGE = 0x25, NVM_APPCRC = 0x38,
    NVM_ERASEBOOTSEC = 0x68, NVM_ERASEBOOTSECPAGE = 0x2A,
    NVM_WRITEBOOTSECPAGE = 0x2C, NVM_ERASEWRITEBOOTSECPAGE = 0x2D,
    NVM_BOOTCRC = 0x39, NVM_ERASEUSERSIG = 0x18, NVM_WRITEUSERSIG = 0x1A,
    NVM_WRITEFUSE = 0x4C, NVM_WRITELOCK = 0x08,
    NVM_LOADEEPROMPAGEBUFF = 0x33, NVM_ERASEEEPROMPAGEBUFF = 0x36,
    NVM_ERASEEEPROM = 0x30, NVM_ERASEEEPROMPAGE = 0x32,
    NVM_ERASEWRITEEEPROMPAGE = 0x35
  };

  static uint16_t frame9(uint8_t data) {
    uint8_t parity = 0;
    for (uint8_t i = 0; i < 8; i++) parity ^= (uint8_t)((data >> i) & 1u);
    return (uint16_t)(data | ((uint16_t)parity << 8));
  }

  void queueResponse(uint8_t b) {
    if (dropReads_) return;
    if (txQueue_.empty()) delayLeft_ = delayFrames_;
    txQueue_.push_back(b);
    pdTxMode_ = true;
  }

  uint16_t nextTxFrame() {
    if (pdTxMode_) {
      if (delayLeft_ > 0) {
        delayLeft_--;
        delayFramesSent_++;
        return 0x1DB;  // DELAY with inverted parity bit
      }
      if (!txQueue_.empty()) {
        const uint8_t b = txQueue_.front();
        txQueue_.pop_front();
        if (txQueue_.empty()) txFinishing_ = true;
        return frame9(b);
      }
      pdTxMode_ = false;
      txFinishing_ = false;
    }
    return 0x1EB;  // EMPTY with inverted parity bit (PDI in RX mode)
  }

  void processHostFrame(uint16_t frame) {
    pdicomFrames_++;
    if (frame == 0x1BB) {  // BREAK character: abort/reset PDI to RX
      breakFrames_++;
      pdTxMode_ = false;
      txQueue_.clear();
      delayLeft_ = 0;
      rxState_ = R_CMD;
      argBytes_ = 0;
      repeatPending_ = false;
      return;
    }
    const uint8_t data = (uint8_t)(frame & 0xFFu);
    uint8_t parity = 0;
    for (uint8_t i = 0; i < 8; i++) parity ^= (uint8_t)((data >> i) & 1u);
    // Even parity: parity bit equals XOR of the 8 data bits.
    const bool evenOk = (((frame >> 8) & 1u) != 0) == (parity != 0);
    if (!evenOk) {
      parityErrors_++;
      pdTxMode_ = false;
      txFinishing_ = false;
      txQueue_.clear();
      rxState_ = R_CMD;
      return;
    }
    if (dropReads_) return;  // test hook: dropped/unanswered read
    if (pdTxMode_) {  // target TX: TDI dummy frame ignored
      if (txFinishing_) {
        pdTxMode_ = false;
        txFinishing_ = false;
      }
      return;
    }
    processPdiByte(data);
  }

  void processPdiByte(uint8_t b) {
    switch (rxState_) {
      case R_CMD: executeCommand(b); break;
      case R_STCS_VAL:
        writeCs(regArg_, b);
        rxState_ = R_CMD;
        break;
      case R_KEY:
        keyBytes_.push_back(b);
        if (--keyRemaining_ == 0) {
          static const uint8_t kKey[8] = {0xFF, 0x88, 0xD8, 0xCD,
                                          0x45, 0xAB, 0x89, 0x12};
          keyMatched_ = keyBytes_.size() == 8;
          for (size_t i = 0; keyMatched_ && i < 8; i++) {
            if (keyBytes_[i] != kKey[i]) keyMatched_ = false;
          }
          if (keyMatched_ && keyAllowed_) nvmen_ = true;
          rxState_ = R_CMD;
        }
        break;
      case R_LDS_ADDR:
        argAddr_ |= ((uint32_t)b) << (8 * argBytes_);
        if (++argBytes_ == 4) {
          queueResponse(readMemByte(argAddr_));
          rxState_ = R_CMD;
        }
        break;
      case R_STS_ADDR:
        argAddr_ |= ((uint32_t)b) << (8 * argBytes_);
        if (++argBytes_ == 4) rxState_ = R_STS_DATA;
        break;
      case R_STS_DATA:
        writeMemByte(argAddr_, b);
        rxState_ = R_CMD;
        break;
      case R_ST_ADDR:
        argAddr_ |= ((uint32_t)b) << (8 * argBytes_);
        if (++argBytes_ == 4) {
          pointer_ = argAddr_;
          rxState_ = R_CMD;
        }
        break;
      case R_REPEAT_COUNT:
        repeatCount_ = (int)b + 1;
        repeatPending_ = true;
        rxState_ = R_CMD;
        break;
      case R_STPI_DATA:
        writeStPiByte(b);
        if (--stPiRemaining_ <= 0) rxState_ = R_CMD;
        break;
    }
  }

  void executeCommand(uint8_t op) {
    if (op == 0xE0) {
      rxState_ = R_KEY; keyRemaining_ = 8; keyBytes_.clear(); keyMatched_ = false;
      return;
    }
    if ((op & 0xF0) == 0xC0) {
      regArg_ = (uint8_t)(op & 0x3F); rxState_ = R_STCS_VAL; return;
    }
    if ((op & 0xF0) == 0x80) {
      queueResponse(readCs((uint8_t)(op & 0x3F))); return;
    }
    if (op == 0x0C) {
      rxState_ = R_LDS_ADDR; argAddr_ = 0; argBytes_ = 0; return;
    }
    if (op == 0x4C) {
      rxState_ = R_STS_ADDR; argAddr_ = 0; argBytes_ = 0; return;
    }
    if (op == 0x6B) {
      rxState_ = R_ST_ADDR; argAddr_ = 0; argBytes_ = 0; return;
    }
    if (op == 0x20) {
      queueResponse(readMemByte(pointer_)); return;
    }
    if (op == 0x24) {
      if (repeatPending_) {
        for (int i = 0; i < repeatCount_; i++) {
          queueResponse(readMemByte(pointer_++));
        }
        repeatPending_ = false;
      } else {
        queueResponse(readMemByte(pointer_++));
      }
      return;
    }
    if (op == 0xA0) {
      rxState_ = R_REPEAT_COUNT; return;
    }
    if (op == 0x64) {
      stPiRemaining_ = repeatPending_ ? repeatCount_ : 1;
      repeatPending_ = false;
      rxState_ = R_STPI_DATA;
      return;
    }
  }

  uint8_t readCs(uint8_t reg) {
    if (reg == REG_STATUS) return nvmen_ ? 0x02 : 0x00;
    if (reg == REG_RESET) return resetReg_;
    if (reg == REG_CTRL) return ctrlReg_;
    return 0;
  }
  void writeCs(uint8_t reg, uint8_t value) {
    if (reg == REG_RESET) {
      if (value == 0x59) { resetReg_ = 0x59; resetCleared_ = false; }
      else if (value == 0x00) { resetReg_ = 0x00; resetCleared_ = true; }
      else resetReg_ = value;
      return;
    }
    if (reg == REG_CTRL) ctrlReg_ = value;
  }

  uint16_t pageSizeAt(uint32_t addr) const {
    if (addr >= eepBase_ && addr < eepBase_ + eepSize_) {
      return eepPageSize_ ? eepPageSize_ : 32;
    }
    return flashPageSize_;
  }
  void eraseRange(uint32_t base, uint32_t size) {
    std::map<uint32_t, uint8_t>::iterator it = mem_.lower_bound(base);
    while (it != mem_.end() && it->first < base + size) it = mem_.erase(it);
  }
  void erasePage(uint32_t addr) {
    const uint16_t ps = pageSizeAt(addr);
    eraseRange(addr & ~(uint32_t)(ps - 1), ps);
  }
  void commitPage(uint32_t addr) {
    const uint16_t ps = pageSizeAt(addr);
    const uint32_t base = addr & ~(uint32_t)(ps - 1);
    for (uint16_t i = 0; i < ps; i++) {
      const uint32_t a = base + i;
      if (pageBuf_[i] == 0xFF) mem_.erase(a);
      else mem_[a] = pageBuf_[i];
    }
    for (int i = 0; i < 512; i++) pageBuf_[i] = 0xFF;
  }
  bool isNvmReg(uint32_t addr, uint8_t& reg) const {
    const uint32_t base = nvmBase_ & ~0x3Fu;
    if ((addr & ~0x3Fu) == base) {
      reg = (uint8_t)(addr & 0x3Fu);
      return true;
    }
    return false;
  }
  uint8_t readNvmReg(uint8_t reg) {
    if (reg == NVM_CMD) return nvmCmd_;
    if (reg == NVM_CTRLA) return ctrla_;
    if (reg == NVM_STATUS) {
      if (busyForever_) return 0x80;
      if (busyLeft_ > 0) { busyLeft_--; return 0x80; }
      return 0x00;
    }
    if (reg == NVM_DAT0) return crcDat_[0];
    if (reg == NVM_DAT1) return crcDat_[1];
    if (reg == NVM_DAT2) return crcDat_[2];
    return nvmRegs_[reg & 0x3F];
  }
  void writeNvmReg(uint8_t reg, uint8_t value) {
    if (reg == NVM_CMD) {
      nvmCmd_ = value; lastNvmCmd_ = value;
      if (value != NVM_READNVM) nvmCmdLog_.push_back(value);
    } else if (reg == NVM_CTRLA) {
      ctrla_ = value;
      if (value & 0x01) triggerCmdExec();
    } else {
      nvmRegs_[reg & 0x3F] = value;
    }
  }
  uint8_t readMemByte(uint32_t addr) {
    uint8_t reg = 0;
    if (isNvmReg(addr, reg)) return readNvmReg(reg);
    return mem(addr);
  }
  void writeMemByte(uint32_t addr, uint8_t value) {
    uint8_t reg = 0;
    if (isNvmReg(addr, reg)) { writeNvmReg(reg, value); return; }
    triggerMemoryWrite(addr, value);
  }
  void writeStPiByte(uint8_t value) {
    if (nvmCmd_ == NVM_LOADFLASHPAGEBUFF ||
        nvmCmd_ == NVM_LOADEEPROMPAGEBUFF) {
      const uint16_t ps = pageSizeAt(pointer_);
      pageBuf_[pointer_ & (ps - 1)] = value;
      pointer_++;
      return;
    }
    mem_[pointer_++] = value;
  }
  void startBusy() { busyLeft_ = busyPolls_; }
  void triggerCmdExec() {
    switch (nvmCmd_) {
      case NVM_CHIPERASE:
        mem_.clear();
        for (int i = 0; i < 512; i++) pageBuf_[i] = 0xFF;
        chipEraseCount_++; startBusy(); break;
      case NVM_ERASEFLASHPAGEBUFF:
      case NVM_ERASEEEPROMPAGEBUFF:
        for (int i = 0; i < 512; i++) pageBuf_[i] = 0xFF;
        bufferEraseCount_++; startBusy(); break;
      case NVM_ERASEEEPROM:
        eraseRange(eepBase_, eepSize_);
        eepromEraseCount_++; startBusy(); break;
      default:
        startBusy(); break;
    }
  }
  void triggerMemoryWrite(uint32_t addr, uint8_t value) {
    switch (nvmCmd_) {
      case NVM_WRITEFUSE:
      case NVM_WRITELOCK:
        mem_[addr] = value; byteWriteCount_++; startBusy(); break;
      case NVM_ERASEAPPSEC:
        eraseRange(appBase_, appSize_); startBusy(); break;
      case NVM_ERASEBOOTSEC:
        eraseRange(bootBase_, bootSize_); startBusy(); break;
      case NVM_ERASEUSERSIG:
        eraseRange(userBase_, userSize_); startBusy(); break;
      case NVM_ERASEAPPSECPAGE:
      case NVM_ERASEBOOTSECPAGE:
      case NVM_ERASEEEPROMPAGE:
        erasePage(addr); startBusy(); break;
      case NVM_WRITEAPPSECPAGE:
      case NVM_WRITEBOOTSECPAGE:
      case NVM_WRITEUSERSIG:
      case NVM_ERASEWRITEEEPROMPAGE:
      case NVM_ERASEWRITEAPPSECPAGE:
      case NVM_ERASEWRITEBOOTSECPAGE:
        commitPage(addr); pageWriteCount_++; startBusy(); break;
      default:
        if (value != 0xFF) mem_[addr] = value;
        else mem_.erase(addr);
        startBusy(); break;
    }
  }

  // ATXMEGA128A1 BSDL IDCODE_REGISTER: part 0x974C, manufacturer 0x01F,
  // LSB 1 (bsdl.info ATXMEGA128A1 = 0xX974C03F).
  uint32_t idcode_ = (0x974Cu << 12) | (0x01Fu << 1) | 1u;
  uint32_t nvmBase_ = kNvmBaseDefault;
  uint16_t flashPageSize_ = kFlashPageSize;
  uint16_t eepPageSize_ = 32;
  uint32_t appBase_ = kAppBase;
  uint32_t appSize_ = kRegionSize;
  uint32_t bootBase_ = kBootBase;
  uint32_t bootSize_ = kRegionSize;
  uint32_t userBase_ = kUsersigBase;
  uint32_t userSize_ = kRegionSize;
  uint32_t fuseBase_ = kFuseBase;
  uint32_t fuseSize_ = kRegionSize;
  uint32_t lockBase_ = kLockBase;
  uint32_t lockSize_ = kRegionSize;
  uint32_t eepBase_ = kEepromBase;
  uint32_t eepSize_ = kRegionSize;
  bool keyAllowed_ = true;
  int busyPolls_ = 0;
  bool busyForever_ = false;
  int busyLeft_ = 0;
  int delayFrames_ = 0;
  bool dropReads_ = false;

  uint8_t prevIr_ = kIrIdcode;
  uint8_t lastIr_ = kIrIdcode;

  // PDICOM / PDI controller state.
  bool pdTxMode_ = false;
  bool txFinishing_ = false;
  std::deque<uint8_t> txQueue_;
  int delayLeft_ = 0;
  int breakFrames_ = 0;
  int pdicomFrames_ = 0;
  int parityErrors_ = 0;
  int delayFramesSent_ = 0;
  PdRxState rxState_ = R_CMD;
  uint8_t regArg_ = 0;
  uint32_t argAddr_ = 0;
  uint8_t argBytes_ = 0;
  uint8_t keyRemaining_ = 0;
  std::vector<uint8_t> keyBytes_;
  bool keyMatched_ = false;
  bool nvmen_ = false;
  int repeatCount_ = 0;
  bool repeatPending_ = false;
  int stPiRemaining_ = 0;
  uint32_t pointer_ = 0;

  uint8_t resetReg_ = 0;
  uint8_t ctrlReg_ = 0;
  bool resetCleared_ = false;

  // NVM model.
  uint8_t nvmCmd_ = 0;
  uint8_t lastNvmCmd_ = 0;
  uint8_t ctrla_ = 0;
  uint8_t nvmRegs_[0x40];
  uint8_t pageBuf_[512];
  uint8_t crcDat_[3];
  std::map<uint32_t, uint8_t> mem_;
  std::vector<uint8_t> nvmCmdLog_;
  int chipEraseCount_ = 0;
  int eepromEraseCount_ = 0;
  int pageWriteCount_ = 0;
  int byteWriteCount_ = 0;
  int bufferEraseCount_ = 0;
};
