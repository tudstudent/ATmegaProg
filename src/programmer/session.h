/*
  session.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Single consolidated session/state object holding all mutable state that
  used to be scattered file-scope globals in ATmegaProg.ino, avr_setup.h and
  stk500v2.h. On AVR exactly one static instance exists (in app.cpp, .bss);
  it is never placed on the stack (msgBuffer alone is 285 bytes).
*/

#pragma once

#include <stdint.h>
#include "../config.h"
#include "../targets/types.h"

/* Programming modes (formerly in stk500v2.h) */
#define STK_PROGMODE_NONE   0
#define STK_PROGMODE_ISP    1
#define STK_PROGMODE_HVPP   2
#define STK_PROGMODE_HVSP   3
#define STK_PROGMODE_JTAG   4
#define STK_PROGMODE_UPDI   5
#define STK_PROGMODE_TPI    6
#define STK_PROGMODE_PDI    7
#define STK_PROGMODE_DEBUGWIRE 8

/* Session::xprogUpdiFlags bits */
#define XPROG_UPDI_FLAG_ADDR24              0x01  // SIB NVM type != '0'
#define XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER 0x02  // one-shot unlock in ENTER
#define XPROG_UPDI_FLAG_12V_ACTIVATION      0x04  // one-shot 12 V HV-UPDI pulse request
#define XPROG_UPDI_FLAG_12V_USED            0x08  // HV pulse applied; release frontend on leave/cleanup

/* Session::xprogParamOverrides bits (set by XPROG_CMD_SET_PARAM when the
   host explicitly supplies a value; per-device auto-config never clobbers an
   overridden field). */
#define XPRG_OVR_NVMBASE               (1UL << 0)
#define XPRG_OVR_EEPPAGESIZE           (1UL << 1)
#define XPRG_OVR_NVMCMD_ADDR           (1UL << 2)
#define XPRG_OVR_NVMCSR_ADDR           (1UL << 3)
#define XPRG_OVR_FLPAGESIZE            (1UL << 4)
#define XPRG_OVR_UPDI_NVMBASE          (1UL << 5)
#define XPRG_OVR_UPDI_APP_BASE         (1UL << 6)
#define XPRG_OVR_UPDI_APP_SIZE         (1UL << 7)
#define XPRG_OVR_UPDI_BOOT_BASE        (1UL << 8)
#define XPRG_OVR_UPDI_BOOT_SIZE        (1UL << 9)
#define XPRG_OVR_UPDI_FLASH_BASE       (1UL << 10)
#define XPRG_OVR_UPDI_FLASH_SIZE       (1UL << 11)
#define XPRG_OVR_DW_DWDR_ADDR          (1UL << 12)
#define XPRG_OVR_DW_SPMCSR_ADDR        (1UL << 13)
#define XPRG_OVR_DW_EEPROM_REGS        (1UL << 14)
#define XPRG_OVR_DW_SPM_PC             (1UL << 15)
#define XPRG_OVR_DW_RAMPZ_ADDR         (1UL << 16)
#define XPRG_OVR_DW_EEPROM_PAGE_SIZE   (1UL << 17)
#define XPRG_OVR_DW_EEPROM_MODE        (1UL << 18)
#define XPRG_OVR_DW_EEPROM_READY_MS    (1UL << 19)
#define XPRG_OVR_DW_SPM_DELAY_MS       (1UL << 20)
#define XPRG_OVR_DW_EEPROM_DELAY_MS    (1UL << 21)
#define XPRG_OVR_JTAG_PAGESIZE         (1ULL << 22)
#define XPRG_OVR_JTAG_PAGE_MODE        (1ULL << 23)
#define XPRG_OVR_JTAG_OCDR_ADDR        (1ULL << 24)
#define XPRG_OVR_JTAG_SREG_ADDR        (1ULL << 25)
#define XPRG_OVR_JTAG_SPL_ADDR         (1ULL << 26)
#define XPRG_OVR_JTAG_SPH_ADDR         (1ULL << 27)
#define XPRG_OVR_JTAG_SPMCSR_ADDR      (1ULL << 28)
#define XPRG_OVR_JTAG_RAMPZ_ADDR       (1ULL << 29)
#define XPRG_OVR_JTAG_EEPROM_REGS      (1ULL << 30)
#define XPRG_OVR_JTAG_SPM_PC           (1ULL << 31)
#define XPRG_OVR_JTAG_SPM_DELAY_MS     (1ULL << 32)
#define XPRG_OVR_JTAG_EEPROM_DELAY_MS  (1ULL << 33)
#define XPRG_OVR_JTAG_EEPROM_PAGE_SIZE (1ULL << 34)
#define XPRG_OVR_JTAG_EEPROM_MODE      (1ULL << 35)
#define XPRG_OVR_JTAG_EEPROM_READY_MS  (1ULL << 36)
#define XPRG_OVR_JTAG_BSDL_IR_LEN      (1ULL << 37)
#define XPRG_OVR_JTAG_BSDL_BSR_LEN     (1ULL << 38)
#define XPRG_OVR_JTAG_BSDL_OPCODE(cls) (1ULL << (39 + (cls)))
#define XPRG_OVR_JTAG_BSDL_OPCODE_MASK (0x3FULL << 39)
#define XPRG_OVR_JTAG_OCD_REVISION     (1ULL << 45)

/* Session::dwState bits */
#define DW_STATE_RUNNING                    0x01  // target running (0x30 GO sent)
#define DW_STATE_PC_VALID                   0x02  // dwPc holds the architectural word PC
#define DW_STATE_PC_DIRTY                   0x04  // wire PC/D0 clobbered by memory access
#define DW_STATE_AFTER_BREAK                0x08  // F0 returns PC+1 until next D0/write
#define DW_STATE_HWBP_VALID                 0x10  // dwHwbp configured (D1)
#define DW_STATE_RUN_HWBP                   0x20  // last GO armed hardware comparator

struct Session {
  /* ---- STK500v2 parser state ---- */
  uint8_t  seqNum;
  uint16_t msgLength;
  uint16_t msgCPoint;
  uint8_t  msgBuffer[285];
  uint8_t  msgState;
  uint8_t  msgChecksum;
  uint32_t msgLastByteMs;

  /* ---- EnterProgMode / session parameters (STKP_*) ---- */
  uint8_t STKP_timeout;           // Command time-out (in ms)
  uint8_t STKP_stabDelay;         // Delay (in ms) used for pin stabilization
  uint8_t STKP_cmdexeDelay;       // Delay (in ms) used for EnterProgMode command execution
  uint8_t STKP_synchLoops;        // Number of synchronization loops
  uint8_t STKP_byteDelay;         // Delay (in ms) between each byte in EnterProgMode
  uint8_t STKP_pollValue;         // Poll value (AVR 0x53; 0x69 is the legacy MCS-51 convention)
  uint8_t STKP_pollIndex;         // Start address, received byte: 0 = no polling, 3 = AVR, 4 = legacy MCS-51 poll index
  uint8_t STKP_progModeDelay;     // Delay (in ms) in connection with EnterProgMode
  uint8_t STKP_latchCycles;       // Number of xtal cycles used to latch OSCCAL
  uint8_t STKP_toggleVtg;         // Toggle Vtg when entering prog.mode (0=no, 1=yes)
  uint8_t STKP_powerOffDelay;     // Power-off delay (in ms)
  uint8_t STKP_resetDelayMs;      // RSTDELAY #1 (in ms)
  uint8_t STKP_resetDelayUs;      // RSTDELAY #2 (in us x 10)

  uint32_t STKP_address;          // Flashing address

  /* ---- XPROG shared state (TPI, PDI/XMEGA and UPDI) ---- */
  uint32_t xprogNvmBase;          // default 0x010001C0 (LUFA default; PDI)
  uint16_t xprogEepPageSize;      // default 32 (PDI/UPDI EEPROM page size)
  uint8_t xprogNvmCmdReg;         // default 0x33 (TPI NVMCMD I/O register)
  uint8_t xprogNvmCsrReg;         // default 0x32 (TPI NVMCSR I/O register)
  uint16_t xprogFlashPageSize;    // default 64 (UPDI XPRG_PARAM_FLPAGESIZE)
  uint16_t xprogUpdiNvmBase;      // default 0x1000 (UPDI XPRG_PARAM_NVMCMD_ADDRX)
  uint8_t xprogUpdiNvmVer;        // SIB NVM version char ('0','2'..'6'); 0xFF unknown
  uint8_t xprogUpdiFlags;         // XPROG_UPDI_FLAG_*
  uint32_t xprogUpdiAppBase;      // default 0 (XPRG_PARAM_UPDI_APP_BASE, 0x18)
  uint32_t xprogUpdiAppSize;      // default 0 (XPRG_PARAM_UPDI_APP_SIZE, 0x19)
  uint32_t xprogUpdiBootBase;     // default 0 (XPRG_PARAM_UPDI_BOOT_BASE, 0x1A)
  uint32_t xprogUpdiBootSize;     // default 0 (XPRG_PARAM_UPDI_BOOT_SIZE, 0x1B)
  uint32_t xprogUpdiFlashBase;    // default 0 (XPRG_PARAM_UPDI_FLASH_BASE, 0x1C)
  uint32_t xprogUpdiFlashSize;    // default 0 (XPRG_PARAM_UPDI_FLASH_SIZE, 0x1D)
  uint16_t xprogUpdiHvPulseUs;    // default 500 (XPRG_PARAM_UPDI_HV_PULSE_US, 0x1E)
  bool    xprogPdiUsart;          // PDI fast path over ATmega2560 USART3 (XPROG vendor param 0xE0)
  uint8_t xprogPdiBitUs;          // PDI bit-bang half-bit delay us (0xE1, default 1)
  uint16_t xprogPdiUsartBaudKhz;  // PDI USART3 sync baud kHz (0xE2, default 2000)
  uint8_t xprogUpdiBitUs;         // UPDI 8E2 bit time us (0xE3, default 10 = ~100 kbaud)
  uint8_t xprogTpiDelayUs;        // TPI bit-bang phase delay us (0xE4, default 1)
  bool    xprogTpiUsart;          // TPI fast path over ATmega2560 USART3 (0xE5)
  uint16_t xprogTpiUsartBaudKhz;  // TPI USART3 sync baud kHz (0xE6, default 1000)
  uint8_t xprogJtagVariant;       // default 2 = XMEGA (1 = classic AVR JTAG)
  uint8_t jtagActiveVariant;      // 0 none, 1 classic AVR, 2 XMEGA (JTAG ENTER)
  uint16_t xprogJtagPageSize;     // default 256 (classic AVR flash page bytes)
  uint8_t xprogJtagPageMode;      // default 1 = virtual page regs, 2 = 8-bit FDBR
  uint8_t xprogJtagChainLen;      // default 1 (devices in JTAG scan chain, 1..16)
  uint8_t xprogJtagChainPos;      // default 0 (target position counted from TDO)
  uint8_t xprogJtagHalfUs;        // default 2 (TCK half-period in us, 1..50)
  uint32_t jtagIdcode;            // last IDCODE read at JTAG ENTER
  /* ---- Built-in device table selection / host overrides ---- */
  uint64_t xprogParamOverrides;   // XPRG_OVR_* bits from SET_PARAM
  uint8_t xprogDevKind;           // PROG_DEV_KIND_* (0 = none/unknown)
  uint16_t xprogDevIndex;         // table row index (0xFFFF = none)
  /* ---- Classic AVR JTAG boundary-scan configuration/state ---- */
  uint8_t jtagBsIrBits;           // target IR length 1..32 (default 4)
  uint8_t jtagBsPart;             // 0=auto IDCODE, 1=ATmega128, 2=ATmega16
  uint8_t jtagBsOpcodeValid;      // bitmask over XPRG_JTAG_BS_INSTR_* host overrides
  uint8_t jtagBsActive;           // boundary-scan session owns the JTAG pins
  uint16_t jtagBsBsrBits;         // boundary register bits (0=built-in/auto)
  uint32_t jtagBsOpcode[6];       // instruction opcodes by class
  /* ---- Classic AVR JTAG OCD debug configuration/state ---- */
  uint8_t jtagOcdActive;          // OCD debug session active (progMode JTAG)
  uint8_t jtagOcdState;           // 0 stopped, 1 running
  uint8_t jtagOcdCause;           // XPRG_JTAG_CAUSE_*
  uint8_t jtagOcdRevision;        // classic JTAG OCD revision 1..4 (0=unknown/unset)
  uint8_t jtagOcdPcFieldComp;     // extra PC-field drift compensation (rev3/4, field units)
  uint32_t jtagOcdFlashSize;      // table flash size bytes (rev3/4 word-0 alias/range)
  uint8_t jtagOcdOcdrAddr;        // OCDR I/O address (0=unset)
  uint8_t jtagOcdSregAddr;        // SREG I/O address (default 0x3F)
  uint8_t jtagOcdSplAddr;         // SPL I/O address (default 0x3D)
  uint8_t jtagOcdSphAddr;         // SPH I/O address (default 0x3E; 0=none)
  uint8_t jtagOcdSpmcsrAddr;      // SPMCSR I/O address (0=unset / extended only)
  uint8_t jtagOcdSpmcsrData;      // extended SPMCSR data-space address (e.g. 0x68)
  uint8_t jtagOcdRampzAddr;       // RAMPZ I/O address (0=disabled)
  uint8_t jtagOcdEepRegs[4];      // EEARH,EEARL,EECR,EEDR I/O addresses
  uint8_t jtagOcdSpmDelayMs;      // post-SPM delay ms (default 5)
  uint8_t jtagOcdEepDelayMs;      // EEPROM settle/poll interval ms (default 5)
  uint8_t jtagOcdEepMode;         // EEPM 0..2 (default 0)
  uint8_t jtagOcdBpMode[4];       // XPRG_JTAG_BP_MODE_* per comparator slot
  uint16_t jtagOcdEepPageSize;    // EEPROM page size 0..256 (default 1)
  uint16_t jtagOcdEepTimeoutMs;   // EEPE ready poll timeout ms (default 20)
  uint16_t jtagOcdSpmPc;          // word PC for SPM boot/NRWW execution
  uint16_t jtagOcdPc;             // cached architectural word PC
  uint8_t jtagOcdPcBias;          // 1 after RUN stop: 0xFFFF0000 PC field is PC+1
  uint16_t jtagOcdBpAddr[4];      // comparator address (word PC or data address)
  uint16_t jtagOcdBpMask[4];      // stored range mask (slot 3 range modes)
  /* ---- XPROG/debugWIRE state ---- */
  uint8_t dwBitUs;                // measured debugWIRE bit time (0 = unsynced)
  uint8_t dwDwdrAddr;             // DWDR I/O address (XPRG_PARAM_DW_DWDR_ADDR)
  uint8_t dwDwdrAltAddr;          // alternate DWDR I/O for ambiguous signature (0 = none)
  uint8_t dwSpmcsrAddr;           // SPMCSR I/O address (XPRG_PARAM_DW_SPMCSR_ADDR)
  uint8_t dwEepRegs[4];           // EEARH, EEARL, EECR, EEDR I/O addresses
  uint8_t dwRampzAddr;            // RAMPZ I/O address (0x14; 0=disabled, default)
  uint16_t dwSpmPc;               // word PC in boot/NRWW section for SPM
  uint8_t dwSpmDelayMs;           // post-SPM delay ms (0x15, default 5)
  uint8_t dwEepromDelayMs;        // EEPROM settle/poll interval ms (0x16, default 5)
  uint16_t dwEepPageSize;         // EEPROM page size 0..256 (0x17, default 1=byte)
  uint8_t dwEepMode;              // EEPM 0=atomic,1=erase-only,2=write-only (0x1F)
  uint16_t dwEepReadyTimeoutMs;   // EEPE ready poll timeout ms (0xE7, default 20)
  uint16_t dwPc;                  // tracked architectural word PC
  uint16_t dwHwbp;                // hardware run-to breakpoint word address (D1)
  uint8_t dwState;                // DW_STATE_* bits
  uint8_t dwStopCause;            // XPRG_DW_CAUSE_* last stop cause

  /* ---- Writeable parameter values ---- */
  uint8_t PARAM_VTARGET_VAL;          // default 50
  uint8_t PARAM_VADJUST_VAL;          // default 50
  uint8_t PARAM_OSC_PSCALE_VAL;       // default 1
  uint8_t PARAM_OSC_CMATCH_VAL;       // default 80
  uint8_t PARAM_RESET_POLARITY_VAL;   // default 1
  uint8_t PARAM_CONTROLLER_INIT_VAL;  // default 0
  uint8_t PARAM_DISCHARGEDELAY_VAL;   // default 0 (STK600 510 ohm reset discharge ms)
  uint8_t hvppAltEntry;               // PARAM_HVPP_ENTRY_ALT (0 normal, 1 alternate entry)
  uint8_t statusLedMask;              // default 0 (PARAM_SCRATCHMONKEY_STATUS_LEDS latch)
  uint16_t PARAM_SCK_DURATION_VAL;    // default 4; SET 0x98 = 1 byte (zero-extended),
                                      // SET 0xC0 = 2 bytes (hi,lo); GET 0x98 returns low byte
  bool sckDurationStk600;             // true when last SCK SET used PARAM2 0xC0 (STK600 formula)
  uint16_t PARAM_AREF0_VAL;           // STK600 PARAM2_AREF0, volts x100, default 500 (5.00 V)
  uint16_t PARAM_AREF1_VAL;           // STK600 PARAM2_AREF1, volts x100, default 500 (5.00 V)
  uint16_t PARAM_CLOCK_CONF_VAL;      // STK600 PARAM2_CLOCK_CONF OCT/DAC register, default 0
  uint16_t rcIdTableRev;              // STK600 virtual RC board-ID table revision, default 1
  uint16_t ecIdTableRev;              // STK600 virtual EC board-ID table revision, default 1
  uint8_t paramResetLevel;            // STK600 PARAM_RESET latched level (default 1 high)

  /* ---- STK500/STK600 control stack (CMD_SET_CONTROL_STACK, 32 bytes) ----
     HVPP control stack (ScratchMonkey/AVR068 format: 8 operation groups x 4
     byte-select entries). controlStackLoaded records that a valid 33-byte
     command was received: when true the HVPP bus primitives use controlStack
     as uploaded (even nonstandard/zeros); when false they fall back to the
     built-in standard ATmega8/64/ATmega328 default stack in targets/hvpp.cpp.
     Both controlStack and controlStackLoaded stay zero/false by default. */
  uint8_t controlStack[32];
  bool controlStackLoaded;            // default false

  /* ---- Legacy STK500 CMD_SET_DEVICE_PARAMETERS (0x04) storage ----
     20-byte AVR061/AVR068 structure (cmd byte excluded). Stored verbatim for
     compatibility; STK500v2 per-command fields remain authoritative and
     ENTER is deliberately not gated on deviceParamsLoaded (avrdude's
     stk500v2/stk500pp/stk500hvsp never send 0x04). */
  bool deviceParamsLoaded;            // default false
  uint8_t deviceCode;
  uint8_t deviceRevision;
  uint8_t deviceProgType;
  uint8_t deviceParMode;
  uint8_t devicePolling;
  uint8_t deviceSelfTimed;
  uint8_t deviceLockBytes;
  uint8_t deviceFuseBytes;
  uint8_t deviceFlashPollVal1;
  uint8_t deviceFlashPollVal2;
  uint8_t deviceEepromPollVal1;
  uint8_t deviceEepromPollVal2;
  uint16_t devicePageSize;
  uint16_t deviceEepromSize;
  uint32_t deviceFlashSize;
  uint8_t xprogMode;                  // default 0 = XPRG_MODE_PDI (CMD_XPROG_SETMODE)

  /* ---- Engine / target state ---- */
  uint8_t ZIF40_PIN_RESET;
  uint8_t ZIF40_PIN_MOSI;
  uint8_t ZIF40_PIN_MISO;
  uint8_t ZIF40_PIN_SCK;

  bool targetISP;                 // false = ZIF40, true = IDC06
  uint8_t ispLimpStep;            // default 0; 0 = normal ISP SPI path (hardware/software/virtualSPI),
                                  // 1..7 = software-SPI limp mode retry step (bounded)
  bool    ispSckSoft;             // true when IDC06 direct path uses normal low-speed GPIO SPI
  uint16_t ispSckQuarterUs;       // normal GPIO SPI quarter-cycle delay us (ceil(250000/SCK))
  uint16_t ispLimpQuarterUs;      // limp-mode quarter-cycle delay us (starts >= normal, doubles)
  uint8_t STKError;
  uint8_t progMode;
  uint8_t signature[3];
  bool newClear;
  bool STKdump;
  uint8_t viewMode;

  AVRPackage currentMCU;
  uint8_t currentMCUpackage;
  HVPP_Pins HVPP;
  HVSP_Pins HVSP;
  /* Last HVPP control-stack byte applied (strobe-safe transition state). */
  uint8_t hvppCtrlState;
  bool hvppCtrlValid;
};

/* Restores the exact initial values the former globals had at startup. */
void sessionInitDefaults(Session& s);

/*
  Legacy CMD_SET_DEVICE_PARAMETERS (AVR061/AVR068 0x04) active-field helpers.
  When deviceParamsLoaded is false (normal STK500v2 session) every helper
  returns true / no-op so standard per-command behavior is unchanged.
  AVR061 field semantics (avrdude stk500.c stk500_initialize):
    progType (byte 2): 0 = serial+parallel, 1 = parallel only
    parMode  (byte 3): 0 = pseudo-parallel/serial only, 1 = full parallel
    lockBytes(byte 6): number of lock bytes (0 = no lock byte)
    fuseBytes(byte 7): number of fuse bytes (index 0..fuseBytes-1)
    flashSize(bytes 16-19), eepromSize(bytes 14-15), pageSize(bytes 12-13)
*/
inline bool legacySerialAllowed(const Session& s) {
  return !s.deviceParamsLoaded || s.deviceProgType == 0;
}
inline bool legacyParallelAllowed(const Session& s) {
  return !s.deviceParamsLoaded || s.deviceParMode != 0;
}
inline bool legacyFuseAllowed(const Session& s, uint8_t index) {
  return !s.deviceParamsLoaded ||
         (s.deviceFuseBytes != 0 && index < s.deviceFuseBytes);
}
inline bool legacyLockAllowed(const Session& s) {
  return !s.deviceParamsLoaded || s.deviceLockBytes != 0;
}
inline bool legacyFlashRangeOk(const Session& s, uint32_t wordAddr,
                               uint32_t bytes) {
  if (!s.deviceParamsLoaded || s.deviceFlashSize == 0) return true;
  if (wordAddr > 0x7FFFFFFFUL) return false;
  const uint32_t byteAddr = wordAddr * 2UL;
  if (byteAddr > s.deviceFlashSize) return false;
  return bytes <= (s.deviceFlashSize - byteAddr);
}
inline bool legacyEepromRangeOk(const Session& s, uint32_t byteAddr,
                                uint32_t bytes) {
  if (!s.deviceParamsLoaded || s.deviceEepromSize == 0) return true;
  if (byteAddr > s.deviceEepromSize) return false;
  return bytes <= (uint32_t)(s.deviceEepromSize - byteAddr);
}
inline bool legacyFlashPageSizeOk(const Session& s, uint32_t bytes) {
  return !s.deviceParamsLoaded || s.devicePageSize == 0 ||
         bytes <= (uint32_t)s.devicePageSize;
}
inline bool legacyPollingSupported(const Session& s) {
  return !s.deviceParamsLoaded || s.devicePolling != 0;
}
