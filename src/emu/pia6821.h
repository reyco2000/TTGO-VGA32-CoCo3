// license:BSD-3-Clause
// copyright-holders:Aaron Giles, Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/pia6821.h
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  MC6821 PIA, derived from MAME devices/machine/6821pia.cpp.
// ============================================================================
#pragma once
#include <cstdint>
#include "emu/config.h"

namespace emu {

class Pia6821 {
 public:
  void reset();
  uint8_t read(int reg);              // reg 0..3; reading data reg clears IRQ flags
  void write(int reg, uint8_t v);
  void setPaInput(uint8_t v) { inA_ = v; }
  void setPbInput(uint8_t v) { inB_ = v; }
  uint8_t pbInput() const { return inB_; }
  void setCa1(bool level);
  void setCb1(bool level);
  void setCa2(bool level);            // CA2 as input
  void setCb2(bool level);            // CB2 as input
  uint8_t paOutput() const;
  uint8_t pbOutput() const;
  uint8_t pbLatch() const { return outB_; }  // last value written to the data register
  uint8_t ddrA() const { return ddrA_; }
  uint8_t ddrB() const { return ddrB_; }
  bool ca2Out() const { return outCa2_; }
  bool cb2Out() const { return outCb2_; }
  bool irqA() const { return irqAState_; }
  bool irqB() const { return irqBState_; }

  void (*onPaWrite)(void*, uint8_t) = nullptr;
  void (*onPbWrite)(void*, uint8_t) = nullptr;
  void (*onCa2)(void*, bool) = nullptr;
  void (*onCb2)(void*, bool) = nullptr;
  void* ctx = nullptr;

 private:
  static bool dataSel(uint8_t c) { return c & 0x04; }
  static bool c2Output(uint8_t c) { return c & 0x20; }
  static bool c2Strobe(uint8_t c) { return !(c & 0x10); }
  static bool strobeEReset(uint8_t c) { return c & 0x08; }

  uint8_t readPortA();
  uint8_t readPortB();
  uint8_t inAValue() const;
  uint8_t inBValue() const;
  void updateIrq();
  void setOutCa2(bool v);
  void setOutCb2(bool v);
  void sendA();
  void sendB();

  uint8_t inA_ = 0xFF, inB_ = 0;
  uint8_t outA_ = 0, outB_ = 0, ddrA_ = 0, ddrB_ = 0;
  uint8_t crA_ = 0, crB_ = 0;
  bool inCa1_ = true, inCa2_ = true, inCb1_ = false, inCb2_ = false;
  bool outCa2_ = false, outCb2_ = false;
  bool irqA1_ = false, irqA2_ = false, irqB1_ = false, irqB2_ = false;
  bool irqAState_ = false, irqBState_ = false;
};

} // namespace emu
