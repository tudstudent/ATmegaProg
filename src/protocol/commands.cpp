/*
  commands.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  STK500v2 command dispatcher. Decodes the command byte, emits the STKdump
  trace hook, and calls the per-family handler declared in
  commands_internal.h. Unknown commands take the original default path
  (STKError = cmd, msgLength = 2, STATUS_CMD_UNKNOWN, "FAILED" trace).
*/

#include "../V2commands.h"
#include "../hal/ui.h"
#include "../programmer/session.h"
#include "commands.h"
#include "commands_internal.h"
#include "respond.h"

bool stk500v2Commands(Session& s) {
  uint8_t cmd = s.msgBuffer[0];
  uiTraceCommand(s, cmd);

  switch (cmd) {
    // General commands
    case CMD_SIGN_ON:                 handleSignOn(s); return true;
    case CMD_SET_PARAMETER:           handleSetParameter(s); return true;
    case CMD_GET_PARAMETER:           handleGetParameter(s); return true;
    case CMD_SET_DEVICE_PARAMETERS:   handleSetDeviceParameters(s); return true;
    case CMD_OSCCAL:                  handleOsccal(s); return true;
    case CMD_LOAD_ADDRESS:            handleLoadAddress(s); return true;
    case CMD_FIRMWARE_UPGRADE:        handleFirmwareUpgrade(s); return true;
    case CMD_SET_CONTROL_STACK:       handleSetControlStack(s); return true;
    case CMD_CHECK_TARGET_CONNECTION: handleCheckTargetConnection(s); return true;
    case CMD_LOAD_RC_ID_TABLE:        handleLoadRcIdTable(s); return true;
    case CMD_LOAD_EC_ID_TABLE:        handleLoadEcIdTable(s); return true;

    // XPROG commands (0x50/0x51): available on both frontends; engines use
    // the frontend XPROG_PIN_* logical mapping (shield ZIF adapter pins or
    // bare D41/D42/D43 with external VCC).
    case CMD_XPROG:                   handleXprog(s); return true;
    case CMD_XPROG_SETMODE:           handleXprogSetMode(s); return true;

    // ISP commands 0x10-0x1D: available on both frontends (shield ZIF40/IDC06,
    // bare direct D50-D53 IDC06-style header with external target VCC).
    case CMD_ENTER_PROGMODE_ISP:      handleEnterProgmodeIsp(s); return true;
    case CMD_LEAVE_PROGMODE_ISP:      handleLeaveProgmodeIsp(s); return true;
    case CMD_CHIP_ERASE_ISP:          handleChipEraseIsp(s); return true;
    case CMD_PROGRAM_FLASH_ISP:       handleProgramFlashIsp(s); return true;
    case CMD_READ_FLASH_ISP:          handleReadFlashIsp(s); return true;
    case CMD_PROGRAM_EEPROM_ISP:      handleProgramEepromIsp(s); return true;
    case CMD_READ_EEPROM_ISP:         handleReadEepromIsp(s); return true;
    case CMD_PROGRAM_FUSE_ISP:        handleProgramFuseIsp(s); return true;
    case CMD_READ_FUSE_ISP:           handleReadFuseIsp(s); return true;
    case CMD_PROGRAM_LOCK_ISP:        handleProgramLockIsp(s); return true;
    case CMD_READ_LOCK_ISP:           handleReadLockIsp(s); return true;
    case CMD_READ_SIGNATURE_ISP:      handleReadSignatureIsp(s); return true;
    case CMD_READ_OSCCAL_ISP:         handleReadOsccalIsp(s); return true;
    case CMD_SPI_MULTI:               handleSpiMulti(s); return true;

    // HVPP commands
    case CMD_ENTER_PROGMODE_PP:       handleEnterProgmodePp(s); return true;
    case CMD_LEAVE_PROGMODE_PP:       handleLeaveProgmodePp(s); return true;
    case CMD_CHIP_ERASE_PP:           handleChipErasePp(s); return true;
    case CMD_PROGRAM_FLASH_PP:        handleProgramFlashPp(s); return true;
    case CMD_READ_FLASH_PP:           handleReadFlashPp(s); return true;
    case CMD_PROGRAM_EEPROM_PP:       handleProgramEepromPp(s); return true;
    case CMD_READ_EEPROM_PP:          handleReadEepromPp(s); return true;
    case CMD_PROGRAM_FUSE_PP:         handleProgramFusePp(s); return true;
    case CMD_READ_FUSE_PP:            handleReadFusePp(s); return true;
    case CMD_PROGRAM_LOCK_PP:         handleProgramLockPp(s); return true;
    case CMD_READ_LOCK_PP:            handleReadLockPp(s); return true;
    case CMD_READ_SIGNATURE_PP:       handleReadSignaturePp(s); return true;
    case CMD_READ_OSCCAL_PP:          handleReadOsccalPp(s); return true;

    // HVSP commands 0x30-0x3C plus STK600 enter/leave aliases 0x3D/0x3E.
    // Available on both frontends (shield ZIF package 4/5; bare direct header
    // with ATMEGAPROG_BARE_HVSP_PACKAGE profile and external VCC).
    case CMD_ENTER_PROGMODE_HVSP:
    case CMD_ENTER_PROGMODE_HVSP_STK600:
      handleEnterProgmodeHvsp(s);
      return true;
    case CMD_LEAVE_PROGMODE_HVSP:
    case CMD_LEAVE_PROGMODE_HVSP_STK600:
      handleLeaveProgmodeHvsp(s);
      return true;
    case CMD_CHIP_ERASE_HVSP:         handleChipEraseHvsp(s); return true;
    case CMD_PROGRAM_FLASH_HVSP:      handleProgramFlashHvsp(s); return true;
    case CMD_READ_FLASH_HVSP:         handleReadFlashHvsp(s); return true;
    case CMD_PROGRAM_EEPROM_HVSP:     handleProgramEepromHvsp(s); return true;
    case CMD_READ_EEPROM_HVSP:        handleReadEepromHvsp(s); return true;
    case CMD_PROGRAM_FUSE_HVSP:       handleProgramFuseHvsp(s); return true;
    case CMD_READ_FUSE_HVSP:          handleReadFuseHvsp(s); return true;
    case CMD_PROGRAM_LOCK_HVSP:       handleProgramLockHvsp(s); return true;
    case CMD_READ_LOCK_HVSP:          handleReadLockHvsp(s); return true;
    case CMD_READ_SIGNATURE_HVSP:     handleReadSignatureHvsp(s); return true;
    case CMD_READ_OSCCAL_HVSP:        handleReadOsccalHvsp(s); return true;
    default:
      break;
  }

  // Unknown command (original else branch): AVR068 STATUS_CMD_UNKNOWN (0xC9).
  // STKError and the existing "FAILED" UI trace line are kept unchanged.
  uiTraceLine(s, "FAILED");
  s.STKError = s.msgBuffer[0];

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_UNKNOWN;
  return true;
}
