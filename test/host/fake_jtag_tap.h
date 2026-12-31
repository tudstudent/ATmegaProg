/*
  fake_jtag_tap.h
  Host-side bit-level IEEE 1149.1 TAP model and classic AVR JTAG target on
  the frontend JTAG_PIN_* pins (shield ZIF 5/6/7/8 + GND40; bare D4-D7).
  Samples TCK/TMS/TDI from the fake HAL port registers, drives TDO via
  hosthal::driveExternal() on TCK falling edges (so TDO is stable at the
  rising edge like AVR/XMEGA hardware), and models the classic AVR JTAG
  programming instructions from ATmega128 datasheet Table 130 and avrftdi.c:
  IDCODE, PROG_ENABLE (0xA370), PROG_COMMANDS (15-bit instruction set),
  PROG_PAGELOAD/PROG_PAGEREAD virtual page registers (default, with 8-bit
  read latency) or the 8-bit Flash Data Byte Register (FDBR, ATmega16U4/32U4
  class: one 8-bit DR scan per byte, Update-DR load with low/high
  alternation, Capture-DR read), AVR_RESET, chip erase,
  flash/EEPROM/fuse/lock/signature/OSCCAL.

  FakeJtagChain simulates multiple FakeJtagTap devices in series (index 0
  closest to TDO, last index closest to TDI). Devices in a chain must not be
  attach()ed individually; call chain.attach() instead.
*/

#pragma once

#include <algorithm>
#include <cstring>
#include <map>
#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"

class FakeJtagChain;

class FakeJtagTap {
 public:
  friend class FakeJtagChain;
  enum State : uint8_t {
    TLR, RTI, SEL_DR, CAP_DR, SHIFT_DR, EXIT1_DR, PAUSE_DR, EXIT2_DR,
    UPDATE_DR, SEL_IR, CAP_IR, SHIFT_IR, EXIT1_IR, PAUSE_IR, EXIT2_IR,
    UPDATE_IR
  };

  struct Pin {
    uint8_t port;
    uint8_t mask;
  };

  FakeJtagTap() {
    tck_ = pinOf(JTAG_PIN_TCK);
    tms_ = pinOf(JTAG_PIN_TMS);
    tdi_ = pinOf(JTAG_PIN_TDI);
    tdo_ = pinOf(JTAG_PIN_TDO);
    vcc_ = pinOf(JTAG_PIN_VCC);
  }

  void attach() { hosthal::setPinObserver(&FakeJtagTap::observerThunk, this); }

  bool vccEverOutput() const { return vccEverOutput_; }
  uint8_t ir() const { return ir_; }
  State tapState() const { return state_; }
  int tckRisingEdges() const { return tckEdges_; }
  int rtiRisingEdges() const { return rtiClocks_; }
  // Optional variable IR width for generic boundary-scan tests (1..8 bits).
  // Default 4 preserves the existing AVR/XMEGA TAP models.
  void setIrBits(uint8_t n) {
    if (n >= 1 && n <= 8) irBits_ = n;
  }

 protected:
  static Pin pinOf(uint8_t logicalPin) {
    Pin p;
    p.port = 0xFF;
    p.mask = 0;
    frontendLogicalPin(logicalPin, p.port, p.mask);
    return p;
  }

  static bool drivenLevel(const Pin& p) {
    if (p.mask == 0) return false;
    return (hosthal::ddrReg(p.port) & p.mask) != 0 &&
           (hosthal::portReg(p.port) & p.mask) != 0;
  }

  static bool outputEnabled(const Pin& p) {
    if (p.mask == 0) return false;
    return (hosthal::ddrReg(p.port) & p.mask) != 0;
  }

  static bool level(const Pin& p) {
    if (p.mask == 0) return false;
    return (hosthal::portReg(p.port) & p.mask) != 0;
  }

  void driveTdo(bool bit) {
    if (tdo_.mask == 0) return;
    hosthal::driveExternal(tdo_.port, tdo_.mask, bit ? tdo_.mask : 0);
  }

  static State nextState(State s, bool tms) {
    switch (s) {
      case TLR:      return tms ? TLR : RTI;
      case RTI:      return tms ? SEL_DR : RTI;
      case SEL_DR:   return tms ? SEL_IR : CAP_DR;
      case CAP_DR:   return tms ? EXIT1_DR : SHIFT_DR;
      case SHIFT_DR: return tms ? EXIT1_DR : SHIFT_DR;
      case EXIT1_DR: return tms ? UPDATE_DR : PAUSE_DR;
      case PAUSE_DR: return tms ? EXIT2_DR : PAUSE_DR;
      case EXIT2_DR: return tms ? UPDATE_DR : SHIFT_DR;
      case UPDATE_DR:return tms ? SEL_DR : RTI;
      case SEL_IR:   return tms ? TLR : CAP_IR;
      case CAP_IR:   return tms ? EXIT1_IR : SHIFT_IR;
      case SHIFT_IR: return tms ? EXIT1_IR : SHIFT_IR;
      case EXIT1_IR: return tms ? UPDATE_IR : PAUSE_IR;
      case PAUSE_IR: return tms ? EXIT2_IR : PAUSE_IR;
      case EXIT2_IR: return tms ? UPDATE_IR : SHIFT_IR;
      case UPDATE_IR:return tms ? SEL_DR : RTI;
    }
    return TLR;
  }

  static void observerThunk(void* ctx, uint8_t port, bool isDdr,
                            uint8_t value) {
    (void)isDdr;
    (void)value;
    static_cast<FakeJtagTap*>(ctx)->onAnyWrite(port);
  }

  void onAnyWrite(uint8_t port) {
    if (vcc_.mask != 0 && port == vcc_.port &&
        (hosthal::ddrReg(vcc_.port) & vcc_.mask) != 0) {
      vccEverOutput_ = true;
    }
    if (port != tck_.port && port != tms_.port &&
        port != tdi_.port && port != tdo_.port) {
      return;
    }
    const bool tck = drivenLevel(tck_);
    if (tck && !prevTck_) {
      tckEdges_++;
      onTckRise();
    } else if (!tck && prevTck_) {
      onTckFall();
    }
    prevTck_ = tck;
  }

  void onTckRise() {
    const bool tms = drivenLevel(tms_);
    const bool tdi = drivenLevel(tdi_);
    coreRise(tms, tdi);
  }

  void onTckFall() { driveTdo(coreFall()); }

  // Device core: one TAP clock edge with explicit TDI/TMS. Every device sees
  // its real local TDI/TDO stream for every Shift-DR clock; chain position
  // delay is produced by the physical TDO->TDI wiring in FakeJtagChain, never
  // by skipping clocks here (a REAL device's internal shift state machine,
  // e.g. PROG_PAGELOAD, starts on the first Shift-DR clock it receives).
  void coreRise(bool tms, bool tdi) {
    const State cur = state_;
    if (cur == RTI) {
      rtiClocks_++;
      onRtiClock();
    }
    if (cur == CAP_IR) {
      shift_ = 0x1;  // IEEE 1149.1 capture pattern low bits "01"
      input_ = 0;
      bitCount_ = 0;
      onIrCapture();
    }
    if (cur == CAP_DR) {
      input_ = 0;
      bitCount_ = 0;
      drWidth_ = 0;
      drCapture();
    }
    if (cur == SHIFT_IR) {
      // Shift register of irBits_ bits: TDI enters the MSB, LSB shifted out.
      shift_ = (shift_ >> 1) | ((tdi ? 1u : 0u) << (irBits_ - 1));
      bitCount_++;
    }
    if (cur == SHIFT_DR) {
      drShiftBit(tdi, bitCount_);
      if (drWidth_ > 0 && drWidth_ <= 32) {
        shift_ >>= 1;
        if (tdi) shift_ |= ((uint32_t)1u << (drWidth_ - 1));
      } else {
        shift_ >>= 1;
      }
      bitCount_++;
    }
    state_ = nextState(cur, tms);
    if (state_ == UPDATE_IR) {
      const uint32_t irMask = (1u << irBits_) - 1u;
      ir_ = (uint8_t)(shift_ & irMask);
      onIrUpdate(ir_);
    }
    if (state_ == UPDATE_DR) {
      if (drWidth_ > 0 && drWidth_ <= 32) {
        const uint32_t mask =
            (drWidth_ >= 32) ? 0xFFFFFFFFu : ((1u << drWidth_) - 1u);
        drUpdate(shift_ & mask, drWidth_);
      } else {
        drUpdate(input_, bitCount_);
      }
    }
    if (state_ == TLR) {
      ir_ = defaultIr();
      onTapReset();
    }
  }

  bool coreFall() {
    if (state_ == SHIFT_IR) return (shift_ & 1u) != 0;
    if (state_ == SHIFT_DR) return drTdoBit();
    return false;
  }

  virtual uint8_t defaultIr() const = 0;
  virtual void onTapReset() {}
  virtual void onIrCapture() {}
  virtual void onIrUpdate(uint8_t ir) { (void)ir; }
  // Rising TCK edge while the TAP is in Run-Test/Idle (before the state
  // transition). OCD models use this for injected-instruction execution and
  // PC-field drift.
  virtual void onRtiClock() {}
  virtual void drCapture() = 0;
  virtual void drShiftBit(bool tdiBit, uint32_t index) = 0;
  virtual bool drTdoBit() = 0;
  virtual void drUpdate(uint32_t input, uint32_t width) = 0;

  Pin tck_, tms_, tdi_, tdo_, vcc_;
  State state_ = TLR;
  uint8_t ir_ = 0;
  uint32_t shift_ = 0;
  uint32_t input_ = 0;
  uint32_t drWidth_ = 0;
  uint32_t bitCount_ = 0;
  // Number of extra bypass devices in the chain (chainLen-1). Physical chain
  // delay comes from oldOut propagation; this is only used to validate the
  // total local shift clocks seen by an 8-bit FDBR scan.
  uint8_t chainExtraBits_ = 0;
  uint8_t irBits_ = 4;
  bool prevTck_ = false;
  bool vccEverOutput_ = false;
  int tckEdges_ = 0;
  int rtiClocks_ = 0;
};

// Multi-device IEEE 1149.1 chain. Devices are added in TDO-to-TDI order:
// index 0 drives the programmer's TDO pin, index N-1 receives host TDI.
class FakeJtagChain {
 public:
  FakeJtagChain() {
    tck_ = FakeJtagTap::pinOf(JTAG_PIN_TCK);
    tms_ = FakeJtagTap::pinOf(JTAG_PIN_TMS);
    tdi_ = FakeJtagTap::pinOf(JTAG_PIN_TDI);
    tdo_ = FakeJtagTap::pinOf(JTAG_PIN_TDO);
    vcc_ = FakeJtagTap::pinOf(JTAG_PIN_VCC);
  }

  void addDevice(FakeJtagTap* dev) {
    devices_.push_back(dev);
    out_.push_back(false);
  }

  void attach() {
    const uint8_t extra = devices_.empty()
                              ? 0
                              : (uint8_t)(devices_.size() - 1);
    for (size_t i = 0; i < devices_.size(); i++) {
      devices_[i]->chainExtraBits_ = extra;
      devices_[i]->prevTck_ = false;
    }
    hosthal::setPinObserver(&FakeJtagChain::observerThunk, this);
  }

  bool vccEverOutput() const { return vccEverOutput_; }
  int tckRisingEdges() const { return tckEdges_; }
  size_t deviceCount() const { return devices_.size(); }

 private:
  static void observerThunk(void* ctx, uint8_t port, bool isDdr,
                            uint8_t value) {
    (void)isDdr;
    (void)value;
    static_cast<FakeJtagChain*>(ctx)->onAnyWrite(port);
  }

  void onAnyWrite(uint8_t port) {
    if (vcc_.mask != 0 && port == vcc_.port &&
        (hosthal::ddrReg(vcc_.port) & vcc_.mask) != 0) {
      vccEverOutput_ = true;
      for (size_t i = 0; i < devices_.size(); i++) {
        devices_[i]->vccEverOutput_ = true;
      }
    }
    if (port != tck_.port && port != tms_.port &&
        port != tdi_.port && port != tdo_.port) {
      return;
    }
    const bool tck = FakeJtagTap::drivenLevel(tck_);
    if (tck && !prevTck_) {
      tckEdges_++;
      for (size_t i = 0; i < devices_.size(); i++) {
        devices_[i]->tckEdges_++;
      }
      onTckRise();
    } else if (!tck && prevTck_) {
      onTckFall();
    }
    prevTck_ = tck;
  }

  void onTckRise() {
    if (devices_.empty()) return;
    const bool tms = FakeJtagTap::drivenLevel(tms_);
    const bool tdiHost = FakeJtagTap::drivenLevel(tdi_);
    const std::vector<bool> oldOut = out_;
    for (size_t i = 0; i < devices_.size(); i++) {
      const bool tdi = (i + 1 < devices_.size()) ? oldOut[i + 1] : tdiHost;
      devices_[i]->coreRise(tms, tdi);
    }
  }

  void onTckFall() {
    if (devices_.empty()) return;
    for (size_t i = 0; i < devices_.size(); i++) {
      out_[i] = devices_[i]->coreFall();
    }
    if (tdo_.mask != 0) {
      hosthal::driveExternal(tdo_.port, tdo_.mask,
                             out_[0] ? tdo_.mask : 0);
    }
  }

  std::vector<FakeJtagTap*> devices_;
  std::vector<bool> out_;
  FakeJtagTap::Pin tck_, tms_, tdi_, tdo_, vcc_;
  bool prevTck_ = false;
  bool vccEverOutput_ = false;
  int tckEdges_ = 0;
};

class FakeClassicJtagTarget : public FakeJtagTap {
 public:
  static const uint16_t kFlashSize = 512;
  static const uint16_t kEepromSize = 256;
  static const uint8_t kIrIdcode = 1;
  static const uint8_t kIrProgEnable = 4;
  static const uint8_t kIrProgCommands = 5;
  static const uint8_t kIrProgPageLoad = 6;
  static const uint8_t kIrProgPageRead = 7;
  static const uint8_t kIrAvrReset = 0xC;

  FakeClassicJtagTarget() {
    flash_.assign(kFlashSize, 0xFF);
    eeprom_.assign(kEepromSize, 0xFF);
    fuses_[0] = 0x62;
    fuses_[1] = 0x99;
    fuses_[2] = 0xFF;
    lock_ = 0xFF;
    signature_[0] = 0x1E;
    signature_[1] = 0x97;
    signature_[2] = 0x02;  // ATmega128 style part number 0x9702
    osccal_ = 0xA5;
    std::memset(pageBuf_, 0xFF, sizeof(pageBuf_));
  }

  // ---- configuration ----
  void setIdcode(uint32_t v) { idcode_ = v; }
  void setBusyPolls(int polls) { busyPolls_ = polls; }
  void setBusyForever(bool forever) { busyForever_ = forever; }
  void setPageSize(uint16_t bytes) { pageSize_ = bytes; }
  // false (default): ATmega128-style virtual page register stream.
  // true: ATmega16U4/32U4-class 8-bit Flash Data Byte Register page mode.
  void setFdbrMode(bool on) { fdbr_ = on; }
  void setFlash(uint32_t addr, uint8_t v) {
    if (addr < flash_.size()) flash_[addr] = v;
  }
  void setEeprom(uint32_t addr, uint8_t v) {
    if (addr < eeprom_.size()) eeprom_[addr] = v;
  }
  void setFuse(uint8_t idx, uint8_t v) {
    if (idx < 3) fuses_[idx] = v;
  }
  void setLock(uint8_t v) { lock_ = v; }
  void setSignature(uint8_t a, uint8_t b, uint8_t c) {
    signature_[0] = a; signature_[1] = b; signature_[2] = c;
  }
  void setOsccal(uint8_t v) { osccal_ = v; }
  void setPageLoaded(uint8_t* data, uint16_t len) {
    // Test helper: can inspect via page load IR; not needed externally.
    (void)data; (void)len;
  }

  // ---- observations ----
  uint8_t flash(uint32_t addr) const {
    return addr < flash_.size() ? flash_[addr] : 0xFF;
  }
  uint8_t eeprom(uint32_t addr) const {
    return addr < eeprom_.size() ? eeprom_[addr] : 0xFF;
  }
  uint8_t fuse(uint8_t idx) const { return idx < 3 ? fuses_[idx] : 0xFF; }
  uint8_t lock() const { return lock_; }
  bool progEnabled() const { return progEnabled_; }
  bool avrReset() const { return avrReset_; }
  int chipEraseCount() const { return chipEraseCount_; }
  int flashPageWriteCount() const { return flashPageWriteCount_; }
  int eepromPageWriteCount() const { return eepromPageWriteCount_; }
  int fuseWriteCount() const { return fuseWriteCount_; }
  int lockWriteCount() const { return lockWriteCount_; }
  int progEnableWrites() const { return progEnableWrites_; }
  int resetWrites() const { return resetWrites_; }
  int pollScans() const { return pollScans_; }
  int pageLoadBits() const { return pageLoadBits_; }
  int pageReadBits() const { return pageReadBits_; }
  int pageLoadBytes() const { return pageLoadBytes_; }
  int irUpdates() const { return irUpdates_; }
  int drUpdates() const { return drUpdates_; }
  uint8_t lastIr() const { return lastIr_; }
  uint32_t lastProgCommand() const { return lastProg_; }
  uint8_t pageLoadByteAt(uint16_t i) const {
    return i < sizeof(pageBuf_) ? pageBuf_[i] : 0xFF;
  }
  int fdbrLoadUpdates() const { return fdbrLoadUpdates_; }
  int fdbrReadUpdates() const { return fdbrReadUpdates_; }
  int fdbrCaptures() const { return fdbrCaptureCount_; }
  int fdbrLowUpdates() const { return fdbrLowUpdates_; }
  int fdbrHighUpdates() const { return fdbrHighUpdates_; }
  int fdbrBadWidthCount() const { return fdbrBadWidthCount_; }
  int fdbrMinUpdateGap() const { return fdbrMinUpdateGap_; }
  uint32_t fdbrLoadWord() const { return fdbrLoadWord_; }
  uint32_t fdbrReadWord() const { return fdbrReadWord_; }

 protected:
  uint8_t defaultIr() const override { return kIrIdcode; }

  void onTapReset() override {
    // No target programming state reset is modeled for TAP reset; keep
    // memory and programming-enable bits.
  }

  void onIrUpdate(uint8_t ir) override {
    irUpdates_++;
    lastIr_ = ir;
    ir_ = ir;
    // Entering PROG_PAGELOAD/PAGEREAD resets the internal stream/byte state.
    if (ir == kIrProgPageLoad) {
      pageLoadPos_ = 0;
      pageLoadByte_ = 0;
      pageLoadBit_ = 0;
      fdbrLoadWord_ = wordAddr();
      fdbrLoadLow_ = true;
      fdbrScanBitCount_ = 0;
      fdbrLastUpdateEdge_ = -1;
      fdbrMinUpdateGap_ = -1;
    }
    if (ir == kIrProgPageRead) {
      pageReadLatency_ = 8;
      pageReadByte_ = 0;
      pageReadBit_ = 0;
      fdbrReadWord_ = wordAddr();
      fdbrReadLow_ = true;
      fdbrScanBitCount_ = 0;
    }
  }

  void drCapture() override {
    switch (ir_) {
      case kIrIdcode:
        shift_ = idcode_; drWidth_ = 32; break;
      case kIrProgEnable:
        shift_ = 0; drWidth_ = 16; break;
      case kIrAvrReset:
        shift_ = avrReset_ ? 1u : 0u; drWidth_ = 1; break;
      case kIrProgCommands:
        shift_ = progResult_ & 0x7FFFu; drWidth_ = 15; break;
      case kIrProgPageLoad:
        if (fdbr_) {
          shift_ = 0; drWidth_ = 8; fdbrScanBitCount_ = 0;
        } else {
          shift_ = 0; drWidth_ = 0; pageLoadByte_ = 0; pageLoadBit_ = 0;
        }
        break;
      case kIrProgPageRead:
        if (fdbr_) {
          const uint32_t addr =
              fdbrReadWord_ * 2u + (fdbrReadLow_ ? 0u : 1u);
          shift_ = addr < flash_.size() ? flash_[addr] : 0xFF;
          drWidth_ = 8;
          fdbrCaptureCount_++;
          fdbrScanBitCount_ = 0;
          if (fdbrReadLow_) {
            fdbrReadLow_ = false;
          } else {
            fdbrReadLow_ = true;
            fdbrReadWord_++;  // PC post-increments after reading high byte
          }
        } else {
          shift_ = 0; drWidth_ = 0;
          pageReadLatency_ = 8; pageReadByte_ = 0; pageReadBit_ = 0;
          pageReadBase_ = (uint32_t)wordAddr() * 2u;
        }
        break;
      default:
        shift_ = 0; drWidth_ = 1; break;  // BYPASS
    }
  }

  void drShiftBit(bool tdiBit, uint32_t index) override {
    (void)index;
    if (ir_ == kIrProgPageLoad) {
      if (fdbr_) {
        fdbrScanBitCount_++;
        pageLoadBits_++;
        return;
      }
      // Virtual page-load register has a fixed pageSize*8-bit length;
      // trailing clocks for other chain devices are ignored after it.
      const uint32_t pageBits = (uint32_t)pageSize_ * 8u;
      if ((uint32_t)pageLoadBits_ < pageBits) {
        if (tdiBit) pageLoadByte_ |= (uint8_t)(1u << pageLoadBit_);
        pageLoadBit_++;
        if (pageLoadBit_ == 8) {
          if (pageLoadPos_ < (uint16_t)sizeof(pageBuf_)) {
            pageBuf_[pageLoadPos_] = pageLoadByte_;
          }
          pageLoadPos_++;
          pageLoadBytes_++;
          pageLoadByte_ = 0;
          pageLoadBit_ = 0;
        }
      }
      pageLoadBits_++;
    } else if (ir_ == kIrProgPageRead) {
      pageReadBits_++;
      if (fdbr_) fdbrScanBitCount_++;
    }
  }

  bool drTdoBit() override {
    if (ir_ == kIrProgPageRead) {
      if (fdbr_) return (shift_ & 1u) != 0;
      if (pageReadLatency_ > 0) {
        pageReadLatency_--;
        return false;  // first 8 bits ignored by host
      }
      const uint32_t addr = pageReadBase_ + pageReadByte_;
      const uint8_t b = addr < flash_.size() ? flash_[addr] : 0xFF;
      const bool bit = ((b >> pageReadBit_) & 1) != 0;
      pageReadBit_++;
      if (pageReadBit_ == 8) {
        pageReadBit_ = 0;
        pageReadByte_++;
      }
      return bit;
    }
    if (ir_ == kIrProgPageLoad) {
      return fdbr_ ? ((shift_ & 1u) != 0) : false;
    }
    return (shift_ & 1u) != 0;
  }

  void drUpdate(uint32_t input, uint32_t width) override {
    drUpdates_++;
    switch (ir_) {
      case kIrIdcode:
        break;
      case kIrProgEnable:
        progEnableWrites_++;
        if ((input & 0xFFFFu) == 0xA370u) progEnabled_ = true;
        else if ((input & 0xFFFFu) == 0x0000u) progEnabled_ = false;
        lastProgEnable_ = (uint16_t)(input & 0xFFFFu);
        break;
      case kIrAvrReset:
        resetWrites_++;
        avrReset_ = (input & 1u) != 0;
        break;
      case kIrProgCommands: {
        lastProg_ = input & 0x7FFFu;
        (void)width;
        executeProg((uint16_t)(input & 0x7FFFu));
        break;
      }
      case kIrProgPageLoad:
        if (fdbr_) {
          fdbrLoadUpdates_++;
          if (width != 8 || fdbrScanBitCount_ != 8 + chainExtraBits_)
            fdbrBadWidthCount_++;
          fdbrScanBitCount_ = 0;
          if (fdbrLastUpdateEdge_ >= 0) {
            const int gap = tckEdges_ - fdbrLastUpdateEdge_;
            if (fdbrMinUpdateGap_ < 0 || gap < fdbrMinUpdateGap_) {
              fdbrMinUpdateGap_ = gap;
            }
          }
          fdbrLastUpdateEdge_ = tckEdges_;
          const uint8_t b = (uint8_t)(input & 0xFFu);
          if (pageLoadPos_ < (uint16_t)sizeof(pageBuf_)) {
            pageBuf_[pageLoadPos_] = b;
          }
          pageLoadPos_++;
          pageLoadBytes_++;
          if (fdbrLoadLow_) {
            fdbrLoadLow_ = false;
            fdbrLowUpdates_++;
          } else {
            fdbrLoadLow_ = true;
            fdbrHighUpdates_++;
            fdbrLoadWord_++;
          }
        }
        // Mode 1: Update-DR is unused for the virtual page-load chain;
        // bytes were accumulated in Shift-DR.
        break;
      case kIrProgPageRead:
        if (fdbr_) {
          fdbrReadUpdates_++;
          if (width != 8 || fdbrScanBitCount_ != 8 + chainExtraBits_)
            fdbrBadWidthCount_++;
          fdbrScanBitCount_ = 0;
        }
        break;
      default:
        break;
    }
  }

 private:
  void startBusy() {
    busyLeft_ = busyPolls_;
    if (busyForever_) busyLeft_ = 0x7FFF;
  }
  bool readyNow() {
    if (busyForever_) return false;
    if (busyLeft_ > 0) {
      busyLeft_--;
      return busyLeft_ == 0;
    }
    return true;
  }
  uint16_t statusWord(bool ready, uint8_t data = 0) const {
    return (uint16_t)(data | (ready ? 0x0200u : 0u));
  }
  void commitFlashPage() {
    const uint16_t pageBytes = pageSize_ ? pageSize_ : 256;
    const uint32_t wordBase =
        wordAddr() & ~(uint32_t)((pageBytes / 2u) - 1u);
    const uint32_t byteBase = wordBase * 2u;
    for (uint16_t i = 0; i < pageBytes; i++) {
      const uint32_t a = byteBase + i;
      if (a < flash_.size()) {
        // NOR flash programming only clears bits (erased state 0xFF).
        flash_[a] = (uint8_t)(flash_[a] & pageBuf_[i]);
      }
    }
    flashPageWriteCount_++;
    startBusy();
  }

  void executeProg(uint16_t v) {
    const bool ready = readyNow();
    const uint16_t hi = (uint16_t)(v & 0x7F00u);
    const uint8_t lo = (uint8_t)(v & 0xFFu);

    if (hi == 0x2300u) {
      curCmd_ = lo;
      seq_ = 0;
      progResult_ = statusWord(ready);
      return;
    }
    if (hi == 0x0300u) { addrLow_ = lo; progResult_ = statusWord(ready); return; }
    if (hi == 0x0700u) { addrMid_ = lo; progResult_ = statusWord(ready); return; }
    if (hi == 0x0B00u) { addrHigh_ = lo; progResult_ = statusWord(ready); return; }
    if (hi == 0x1300u) { dataLow_ = lo; progResult_ = statusWord(ready); return; }
    if (hi == 0x1700u) { dataHigh_ = lo; progResult_ = statusWord(ready); return; }

    // Chip erase trigger sequence (low byte carries command 0x80).
    if (curCmd_ == 0x80) {
      if (v == 0x3180u) { eraseSeq_ = 1; progResult_ = statusWord(ready); return; }
      if (v == 0x3380u && eraseSeq_ == 1) { eraseSeq_ = 2; progResult_ = statusWord(ready); return; }
      if (v == 0x3380u && eraseSeq_ == 2) {
        eraseSeq_ = 3;
        std::fill(flash_.begin(), flash_.end(), 0xFF);
        std::fill(eeprom_.begin(), eeprom_.end(), 0xFF);
        lock_ = 0xFF;
        chipEraseCount_++;
        startBusy();
        progResult_ = statusWord(false);
        return;
      }
      if (v == 0x3380u) { pollScans_++; progResult_ = statusWord(readyNow()); return; }
      progResult_ = statusWord(ready);
      return;
    }

    if (curCmd_ == 0x10) {  // Enter Flash Write / page write trigger
      if (v == 0x3700u) {
        if (seq_ == 0) seq_ = 1;
        else if (seq_ == 2) seq_ = 3;
        else if (seq_ == 3) { seq_ = 0; commitFlashPage(); progtResultAfterCommit(); return; }
      } else if (v == 0x3500u && seq_ == 1) {
        seq_ = 2;
      } else {
        seq_ = 0;
      }
      if (seq_ == 3) { pollScans_++; }
      progResult_ = statusWord(readyNow());
      return;
    }

    if (curCmd_ == 0x11) {  // Enter EEPROM Write / latch+page write
      if (v == 0x3700u) {
        if (seq_ == 0) seq_ = 1;
        else if (seq_ == 2) {
          pending_[byteAddr()] = dataLow_;
          seq_ = 0;
        }
      } else if (v == 0x7700u && seq_ == 1) {
        seq_ = 2;
      } else if (v == 0x3300u) {
        if (seq_ == 0) seq_ = 1;
        else if (seq_ == 2) seq_ = 3;
        else if (seq_ == 3) {
          seq_ = 0;
          for (std::map<uint16_t, uint8_t>::iterator it = pending_.begin();
               it != pending_.end(); ++it) {
            if (it->first < eeprom_.size()) eeprom_[it->first] = it->second;
          }
          pending_.clear();
          eepromPageWriteCount_++;
          startBusy();
          progResult_ = statusWord(false);
          return;
        }
      } else if (v == 0x3100u && seq_ == 1) {
        seq_ = 2;
      } else {
        seq_ = 0;
      }
      if (seq_ == 3) pollScans_++;
      progResult_ = statusWord(readyNow());
      return;
    }

    if (curCmd_ == 0x40) {  // Enter Fuse Write
      if (v == 0x3B00u) {
        if (seq_ == 0) seq_ = 1; else if (seq_ == 2) seq_ = 3; else if (seq_ == 3) { seq_ = 0; writeFuse(2); return; }
      } else if (v == 0x3900u && seq_ == 1) seq_ = 2;
      else if (v == 0x3700u) {
        if (seq_ == 0) seq_ = 1; else if (seq_ == 2) seq_ = 3; else if (seq_ == 3) { seq_ = 0; writeFuse(1); return; }
      } else if (v == 0x3500u && seq_ == 1) seq_ = 2;
      else if (v == 0x3300u) {
        if (seq_ == 0) seq_ = 1; else if (seq_ == 2) seq_ = 3; else if (seq_ == 3) { seq_ = 0; writeFuse(0); return; }
      } else if (v == 0x3100u && seq_ == 1) seq_ = 2;
      else seq_ = 0;
      if (seq_ == 3) pollScans_++;
      progResult_ = statusWord(readyNow());
      return;
    }

    if (curCmd_ == 0x20) {  // Lock bit write
      if (v == 0x3300u) {
        if (seq_ == 0) seq_ = 1; else if (seq_ == 2) seq_ = 3; else if (seq_ == 3) {
          seq_ = 0;
          lock_ = (uint8_t)(lock_ & (dataLow_ & 0x3F));
          lockWriteCount_++;
          startBusy();
          progResult_ = statusWord(false);
          return;
        }
      } else if (v == 0x3100u && seq_ == 1) seq_ = 2;
      else seq_ = 0;
      if (seq_ == 3) pollScans_++;
      progResult_ = statusWord(readyNow());
      return;
    }

    if (curCmd_ == 0x04) {  // Fuse/lock read requests
      if (v == 0x3200u) progResult_ = statusWord(ready, fuses_[0]);
      else if (v == 0x3E00u) progResult_ = statusWord(ready, fuses_[1]);
      else if (v == 0x3A00u) progResult_ = statusWord(ready, fuses_[2]);
      else if (v == 0x3600u) progResult_ = statusWord(ready, lock_);
      else progResult_ = statusWord(ready);
      return;
    }

    if (curCmd_ == 0x08) {  // Signature / calibration read requests
      if (v == 0x3200u) {
        progResult_ = statusWord(ready, signature_[addrLow_ < 3 ? addrLow_ : 2]);
      } else if (v == 0x3600u) {
        progResult_ = statusWord(ready, osccal_);
      } else {
        progResult_ = statusWord(ready);
      }
      return;
    }

    if (curCmd_ == 0x03) {  // EEPROM read
      if (v == 0x3200u) {
        progResult_ = statusWord(ready, eeprom(byteAddr()));
      } else {
        progResult_ = statusWord(ready);
      }
      return;
    }

    progResult_ = statusWord(ready);
  }

  void progtResultAfterCommit() { progResult_ = statusWord(false); }

  void writeFuse(uint8_t idx) {
    if (idx < 3) fuses_[idx] = (uint8_t)(fuses_[idx] & dataLow_);
    fuseWriteCount_++;
    startBusy();
    progResult_ = statusWord(false);
  }

  uint16_t byteAddr() const {
    return (uint16_t)(((uint16_t)addrMid_ << 8) | addrLow_);
  }
  uint32_t wordAddr() const {
    return ((uint32_t)addrHigh_ << 16) | ((uint32_t)addrMid_ << 8) | addrLow_;
  }
  void trackProgResult() {}

 protected:
  // (members placed here for compactness)
 private:
  uint32_t idcode_ = (0x9702u << 12) | (0x01Fu << 1) | 1u;
  uint16_t pageSize_ = 256;
  bool fdbr_ = false;
  int busyPolls_ = 0;
  bool busyForever_ = false;
  int busyLeft_ = 0;
  std::vector<uint8_t> flash_;
  std::vector<uint8_t> eeprom_;
  uint8_t fuses_[3];
  uint8_t lock_ = 0xFF;
  uint8_t signature_[3];
  uint8_t osccal_ = 0xA5;

  bool progEnabled_ = false;
  bool avrReset_ = false;
  uint16_t lastProgEnable_ = 0;
  uint8_t curCmd_ = 0;
  uint8_t seq_ = 0;
  uint8_t eraseSeq_ = 0;
  uint8_t addrLow_ = 0, addrMid_ = 0, addrHigh_ = 0;
  uint8_t dataLow_ = 0, dataHigh_ = 0;
  uint8_t pageBuf_[256];
  uint16_t pageLoadPos_ = 0;
  uint8_t pageLoadByte_ = 0;
  uint8_t pageLoadBit_ = 0;
  uint32_t pageReadBase_ = 0;
  uint8_t pageReadLatency_ = 8;
  uint32_t pageReadByte_ = 0;
  uint8_t pageReadBit_ = 0;
  std::map<uint16_t, uint8_t> pending_;

  // FDBR (8-bit Flash Data Byte Register) state.
  uint32_t fdbrLoadWord_ = 0;
  bool fdbrLoadLow_ = true;
  uint32_t fdbrReadWord_ = 0;
  bool fdbrReadLow_ = true;
  int fdbrScanBitCount_ = 0;
  int fdbrLoadUpdates_ = 0;
  int fdbrReadUpdates_ = 0;
  int fdbrCaptureCount_ = 0;
  int fdbrLowUpdates_ = 0;
  int fdbrHighUpdates_ = 0;
  int fdbrBadWidthCount_ = 0;
  int fdbrLastUpdateEdge_ = -1;
  int fdbrMinUpdateGap_ = -1;

  uint16_t progResult_ = 0x0200;
  uint16_t lastProg_ = 0;
  uint8_t lastIr_ = kIrIdcode;
  int chipEraseCount_ = 0;
  int flashPageWriteCount_ = 0;
  int eepromPageWriteCount_ = 0;
  int fuseWriteCount_ = 0;
  int lockWriteCount_ = 0;
  int progEnableWrites_ = 0;
  int resetWrites_ = 0;
  int pollScans_ = 0;
  int pageLoadBits_ = 0;
  int pageReadBits_ = 0;
  int pageLoadBytes_ = 0;
  int irUpdates_ = 0;
  int drUpdates_ = 0;
};
