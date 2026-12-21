/*
  commands_internal.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Internal declarations of the STK500v2 command handlers. Each handler
  executes exactly one command whose cmd byte has already been decoded by
  stk500v2Commands() in commands.cpp, mutating s.msgBuffer/s.msgLength and
  the rest of the session exactly like the former monolithic chain.
*/

#pragma once

struct Session;


/* General commands (cmd_general.cpp) */
void handleSignOn(Session& s);
void handleSetParameter(Session& s);
void handleGetParameter(Session& s);
void handleSetDeviceParameters(Session& s);
void handleOsccal(Session& s);
void handleLoadAddress(Session& s);
void handleFirmwareUpgrade(Session& s);
void handleSetControlStack(Session& s);
void handleCheckTargetConnection(Session& s);
void handleLoadRcIdTable(Session& s);
void handleLoadEcIdTable(Session& s);

/* XPROG commands 0x50/0x51 (cmd_xprog.cpp, shield only) */
void handleXprog(Session& s);
void handleXprogSetMode(Session& s);

/* ISP commands 0x10-0x1D (cmd_isp.cpp) */
void handleEnterProgmodeIsp(Session& s);
void handleLeaveProgmodeIsp(Session& s);
void handleChipEraseIsp(Session& s);
void handleProgramFlashIsp(Session& s);
void handleReadFlashIsp(Session& s);
void handleProgramEepromIsp(Session& s);
void handleReadEepromIsp(Session& s);
void handleProgramFuseIsp(Session& s);
void handleReadFuseIsp(Session& s);
void handleProgramLockIsp(Session& s);
void handleReadLockIsp(Session& s);
void handleReadSignatureIsp(Session& s);
void handleReadOsccalIsp(Session& s);
void handleSpiMulti(Session& s);

/* HVPP commands 0x20-0x2C (cmd_hvpp.cpp) */
void handleEnterProgmodePp(Session& s);
void handleLeaveProgmodePp(Session& s);
void handleChipErasePp(Session& s);
void handleProgramFlashPp(Session& s);
void handleReadFlashPp(Session& s);
void handleProgramEepromPp(Session& s);
void handleReadEepromPp(Session& s);
void handleProgramFusePp(Session& s);
void handleReadFusePp(Session& s);
void handleProgramLockPp(Session& s);
void handleReadLockPp(Session& s);
void handleReadSignaturePp(Session& s);
void handleReadOsccalPp(Session& s);

/* HVSP commands 0x30-0x3C/0x3D-0x3E (cmd_hvsp.cpp, shield only) */
void handleEnterProgmodeHvsp(Session& s);
void handleLeaveProgmodeHvsp(Session& s);
void handleChipEraseHvsp(Session& s);
void handleProgramFlashHvsp(Session& s);
void handleReadFlashHvsp(Session& s);
void handleProgramEepromHvsp(Session& s);
void handleReadEepromHvsp(Session& s);
void handleProgramFuseHvsp(Session& s);
void handleReadFuseHvsp(Session& s);
void handleProgramLockHvsp(Session& s);
void handleReadLockHvsp(Session& s);
void handleReadSignatureHvsp(Session& s);
void handleReadOsccalHvsp(Session& s);
