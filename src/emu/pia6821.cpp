// license:BSD-3-Clause
// copyright-holders:Aaron Giles, Nathan Woods, Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/emu/pia6821.cpp
//  Port by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  MC6821 PIA, derived from MAME devices/machine/6821pia.cpp.
// ============================================================================
#include "emu/pia6821.h"

namespace emu {

void Pia6821::reset()
{
  outA_ = outB_ = ddrA_ = ddrB_ = crA_ = crB_ = 0;
  outCa2_ = outCb2_ = false;
  irqA1_ = irqA2_ = irqB1_ = irqB2_ = false;
  irqAState_ = irqBState_ = false;
}

void Pia6821::updateIrq()
{
  irqAState_ = (irqA1_ && (crA_ & 0x01)) || (irqA2_ && (crA_ & 0x08));
  irqBState_ = (irqB1_ && (crB_ & 0x01)) || (irqB2_ && (crB_ & 0x08));
}

uint8_t Pia6821::inAValue() const
{
  return (outA_ & ddrA_) | (inA_ & ~ddrA_);
}

uint8_t Pia6821::inBValue() const
{
  return (outB_ & ddrB_) | (inB_ & ~ddrB_);
}

uint8_t Pia6821::paOutput() const { return inAValue(); }
uint8_t Pia6821::pbOutput() const { return outB_ & ddrB_; }

void Pia6821::setOutCa2(bool v)
{
  outCa2_ = v;
  if (onCa2) onCa2(ctx, v);
}

void Pia6821::setOutCb2(bool v)
{
  if (v == outCb2_) return;
  outCb2_ = v;
  if (onCb2) onCb2(ctx, v);
}

void Pia6821::sendA() { if (onPaWrite) onPaWrite(ctx, paOutput()); }
void Pia6821::sendB() { if (onPbWrite) onPbWrite(ctx, pbOutput()); }

uint8_t Pia6821::readPortA()
{
  uint8_t ret = inAValue();
  irqA1_ = irqA2_ = false;
  updateIrq();
  if (c2Output(crA_) && c2Strobe(crA_)) {
    if (outCa2_) setOutCa2(false);
    if (strobeEReset(crA_)) setOutCa2(true);
  }
  return ret;
}

uint8_t Pia6821::readPortB()
{
  uint8_t ret = inBValue();
  // CB2 write-strobe restored by CB1 transition only when flag is cleared
  if (irqB1_ && c2Output(crB_) && c2Strobe(crB_) && !strobeEReset(crB_))
    setOutCb2(true);
  irqB1_ = irqB2_ = false;
  updateIrq();
  return ret;
}

uint8_t Pia6821::read(int reg)
{
  switch (reg & 3) {
    case 0: return dataSel(crA_) ? readPortA() : ddrA_;
    case 1: {
      uint8_t r = crA_;
      if (irqA1_) r |= 0x80;
      if (irqA2_ && !c2Output(crA_)) r |= 0x40;
      return r;
    }
    case 2: return dataSel(crB_) ? readPortB() : ddrB_;
    default: {
      uint8_t r = crB_;
      if (irqB1_) r |= 0x80;
      if (irqB2_ && !c2Output(crB_)) r |= 0x40;
      return r;
    }
  }
}

void Pia6821::write(int reg, uint8_t v)
{
  switch (reg & 3) {
    case 0:
      if (dataSel(crA_)) { outA_ = v; sendA(); }
      else if (ddrA_ != v) { ddrA_ = v; sendA(); }
      break;
    case 1: {
      v &= 0x3F;
      bool wasOut = c2Output(crA_);
      crA_ = v;
      if (c2Output(v)) {
        if (v & 0x10) {                    // set/reset mode
          bool set = v & 0x08;
          if (!wasOut || outCa2_ != set) setOutCa2(set);
        } else if (!wasOut || !outCa2_) {  // strobe mode idles high
          setOutCa2(true);
        }
      } else if (wasOut) {
        if (onCa2) onCa2(ctx, true);       // input pin pulled up
      }
      updateIrq();
      break;
    }
    case 2:
      if (dataSel(crB_)) {
        outB_ = v; sendB();
        if (c2Strobe(crB_)) {
          setOutCb2(false);
          if (strobeEReset(crB_)) setOutCb2(true);
        }
      } else if (ddrB_ != v) { ddrB_ = v; sendB(); }
      break;
    default:
      crB_ = v & 0x3F;
      setOutCb2((crB_ & 0x10) ? (crB_ & 0x08) != 0 : true);
      updateIrq();
      break;
  }
}

void Pia6821::setCa1(bool level)
{
  if (inCa1_ != level && (level == ((crA_ & 0x02) != 0))) {
    irqA1_ = true;
    updateIrq();
    if (c2Output(crA_) && c2Strobe(crA_) && !strobeEReset(crA_) && !outCa2_)
      setOutCa2(true);
  }
  inCa1_ = level;
}

void Pia6821::setCa2(bool level)
{
  if (!c2Output(crA_) && inCa2_ != level && (level == ((crA_ & 0x10) != 0))) {
    irqA2_ = true;
    updateIrq();
  }
  inCa2_ = level;
}

void Pia6821::setCb1(bool level)
{
  if (inCb1_ != level && (level == ((crB_ & 0x02) != 0))) {
    irqB1_ = true;
    updateIrq();
  }
  inCb1_ = level;
}

void Pia6821::setCb2(bool level)
{
  if (!c2Output(crB_) && inCb2_ != level && (level == ((crB_ & 0x10) != 0))) {
    irqB2_ = true;
    updateIrq();
  }
  inCb2_ = level;
}

} // namespace emu
