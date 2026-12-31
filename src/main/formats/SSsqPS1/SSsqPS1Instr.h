/*
 * VGMTrans (c) 2002-2026
 * Licensed under the zlib license,
 * refer to the included LICENSE.txt file
 */

#pragma once

#include "base/Types.h"
#include "VGMInstrSet.h"
#include "VGMRgn.h"

#include <set>
#include <string>
#include <vector>

// "SShd" block: the instruments, followed by their samples
//
// 0x00 u32 size of this block, 0x04 u32 size of the samples, 0x0C "SShd",
// 0x10 28 s32 offsets of tables. Table 0 has the instruments, table 1 a velocity curve (always a straight line).
class SSsqPS1InstrSet : public VGMInstrSet {
 public:
  SSsqPS1InstrSet(RawFile* file, u32 offset);

  bool parseHeader() override;
  bool parseInstrPointers() override;

  [[nodiscard]] u32 sampleIndex(u32 start) const;

 private:
  u32 findSamples() const;

  u32 m_headerSize{0};
  u32 m_samplesSize{0};
  u32 m_instrTableOffset{0};
  std::set<u32> m_sampleStarts;  // relative to the first sample
};

class SSsqPS1Instr : public VGMInstr {
 public:
  SSsqPS1Instr(SSsqPS1InstrSet* instrSet, u32 offset, u32 length, u32 instrNum);

  bool loadInstr() override;

  [[nodiscard]] static u32 regionCount(u8 firstByte) { return (firstByte & 0x7F) + 1; }
  [[nodiscard]] u16 pitchBendRangeCents() const { return m_pitchBendRangeCents; }

 private:
  u16 m_pitchBendRangeCents{0};
};

class SSsqPS1Rgn : public VGMRgn {
 public:
  SSsqPS1Rgn(SSsqPS1Instr* instr, u32 offset, u32 sampleIndex, u8 instrVolume, u8 instrPan);
};
