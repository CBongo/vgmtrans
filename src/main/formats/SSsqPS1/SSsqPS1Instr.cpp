/*
 * VGMTrans (c) 2002-2026
 * Licensed under the zlib license,
 * refer to the included LICENSE.txt file
 */

#include "SSsqPS1Instr.h"

#include "PSXSPU.h"
#include "SSsqPS1Format.h"

#include <algorithm>
#include <iterator>

#include <spdlog/fmt/fmt.h>

namespace {
constexpr u32 HEADER_SIZE = 0x80;
constexpr u32 INSTR_HEADER_SIZE = 8;
constexpr u32 RGN_SIZE = 16;
constexpr u32 ADPCM_BLOCK_SIZE = 16;
constexpr u16 NO_INSTR = 0xFFFF;

constexpr u8 FLAG_INSTR_BEND_RANGE = 0x10;
constexpr u8 FLAG_REVERB = 0x80;
}  // namespace

// ***************
// SSsqPS1InstrSet
// ***************

SSsqPS1InstrSet::SSsqPS1InstrSet(RawFile* file, u32 offset)
    : VGMInstrSet(SSsqPS1Format::name, file, offset, 0, "SShd Instrument Set") {}

bool SSsqPS1InstrSet::parseHeader() {
  if (offset() + HEADER_SIZE > rawFile()->size()) {
    return false;
  }

  m_headerSize = readWord(offset());
  m_samplesSize = readWord(offset() + 4);
  const u32 tableOffset = readWord(offset() + 0x10);
  if (m_headerSize <= HEADER_SIZE || m_headerSize > 0x10000 || m_samplesSize == 0 || m_samplesSize > 0x80000 ||
      tableOffset < HEADER_SIZE || tableOffset >= m_headerSize || offset() + m_headerSize > rawFile()->size()) {
    return false;
  }
  m_instrTableOffset = offset() + tableOffset;
  setLength(m_headerSize);

  VGMHeader* header = addHeader(offset(), HEADER_SIZE);
  header->addChild(offset(), 4, "Size");
  header->addChild(offset() + 4, 4, "Size of Samples");
  header->addSig(offset() + 0x0C, 4);
  header->addChild(offset() + 0x10, 4, "Instrument Table Offset");
  header->addChild(offset() + 0x14, 4, "Velocity Curve Offset");
  header->addChild(offset() + 0x18, HEADER_SIZE - 0x18, "Other Table Offsets");
  return true;
}

bool SSsqPS1InstrSet::parseInstrPointers() {
  const u32 numInstrs = readShort(m_instrTableOffset) + 1;
  const u32 pointersEnd = m_instrTableOffset + 2 + numInstrs * 2;
  if (numInstrs > 128 || pointersEnd > endOffset()) {
    return false;
  }

  VGMHeader* table = addHeader(m_instrTableOffset, 2 + numInstrs * 2, "Instrument Table");
  table->addChild(m_instrTableOffset, 2, "Last Instrument");

  for (u32 i = 0; i < numInstrs; i++) {
    const u32 pointer = m_instrTableOffset + 2 + i * 2;
    table->addChild(pointer, 2, fmt::format("Instrument {} Offset", i));
    const u16 relOffset = readShort(pointer);
    if (relOffset == NO_INSTR) {
      continue;
    }

    const u32 instrOffset = m_instrTableOffset + relOffset;
    if (instrOffset + INSTR_HEADER_SIZE > endOffset()) {
      return false;
    }
    const u32 instrLength = INSTR_HEADER_SIZE + SSsqPS1Instr::regionCount(readByte(instrOffset)) * RGN_SIZE;
    if (instrOffset + instrLength > endOffset()) {
      return false;
    }
    for (u32 rgn = instrOffset + INSTR_HEADER_SIZE; rgn < instrOffset + instrLength; rgn += RGN_SIZE) {
      m_sampleStarts.insert(readShort(rgn + 4) * 8);
    }
    addInstr<SSsqPS1Instr>(this, instrOffset, instrLength, i);
  }
  if (m_sampleStarts.empty()) {
    return false;
  }

  const u32 samplesOffset = findSamples();
  if (samplesOffset == 0) {
    L_WARN("SShd at 0x{:X}: samples not found", offset());
    return true;
  }

  std::vector<SizeOffsetPair> locations;
  for (const u32 start : m_sampleStarts) {
    bool loop = false;
    const u32 sampleOffset = samplesOffset + start;
    const u32 sampleLength =
        PSXSamp::getSampleLength(rawFile(), sampleOffset, samplesOffset + m_samplesSize, loop);
    locations.emplace_back(start, sampleLength);
  }
  addSampColl<PSXSampColl>(SSsqPS1Format::name, this, samplesOffset, m_samplesSize, locations);
  return true;
}

u32 SSsqPS1InstrSet::sampleIndex(u32 start) const {
  return static_cast<u32>(std::distance(m_sampleStarts.begin(), m_sampleStarts.find(start)));
}

// Nothing points to the samples. On the disc they follow the instruments, aligned to 4 bytes; in PSF files they are at
// an address chosen by the ripper. Each sample begins with an empty block, and all but the first follow an end flag.
u32 SSsqPS1InstrSet::findSamples() const {
  constexpr u32 SEARCH_RANGE = 0x2000;

  if (*m_sampleStarts.rbegin() + ADPCM_BLOCK_SIZE > m_samplesSize) {
    return 0;
  }

  const u32 first = (offset() + m_headerSize + 3) & ~3u;
  for (u32 pos = first; pos < first + SEARCH_RANGE && pos + m_samplesSize <= rawFile()->size(); pos += 4) {
    const bool matches = std::ranges::all_of(m_sampleStarts, [&](u32 start) {
      const u32 sample = pos + start;
      if (readWord(sample) != 0 || readWord(sample + 4) != 0 || readWord(sample + 8) != 0 ||
          readWord(sample + 12) != 0) {
        return false;
      }
      if (start < ADPCM_BLOCK_SIZE) {
        return true;
      }
      const u8 flags = readByte(sample - ADPCM_BLOCK_SIZE + 1);
      return flags <= 7 && (flags & 1) != 0;
    });
    if (matches) {
      return pos;
    }
  }
  return 0;
}

// ************
// SSsqPS1Instr
// ************

SSsqPS1Instr::SSsqPS1Instr(SSsqPS1InstrSet* instrSet, u32 offset, u32 length, u32 instrNum)
    : VGMInstr(instrSet, offset, length, 0, instrNum, fmt::format("Instrument {}", instrNum), 0) {}

bool SSsqPS1Instr::loadInstr() {
  // With 0x80 in the first byte, all regions with the key sound together, otherwise only the first one.
  // In known data, regions overlap only if it is set.
  addChild(offset(), 1, "Last Region / Layered");
  addChild(offset() + 1, 1, "Volume");
  addChild(offset() + 2, 1, "Pan");
  addChild(offset() + 3, 1, "Unknown");
  addChild(offset() + 4, 1, "Pitch Bend Range");
  addChild(offset() + 5, 1, "Unknown");
  addChild(offset() + 6, 1, "First Key");
  addChild(offset() + 7, 1, "Unknown");

  const auto* instrSet = static_cast<const SSsqPS1InstrSet*>(parInstrSet);
  const u32 numRgns = regionCount(readByte(offset()));
  for (u32 i = 0; i < numRgns; i++) {
    const u32 rgnOffset = offset() + INSTR_HEADER_SIZE + i * RGN_SIZE;
    const u32 sampleIndex = instrSet->sampleIndex(readShort(rgnOffset + 4) * 8);
    addRgn<SSsqPS1Rgn>(this, rgnOffset, sampleIndex, readByte(offset() + 1), readByte(offset() + 2));

    const u8 flags = readByte(rgnOffset + 0x0F);
    if ((flags & FLAG_REVERB) != 0) {
      reverb = defaultReverbPercent;
    }
    if (i == 0) {
      const u32 bendOffset = (flags & FLAG_INSTR_BEND_RANGE) != 0 ? offset() + 4 : rgnOffset + 0x0D;
      m_pitchBendRangeCents = readByte(bendOffset) * 100;
    }
  }
  return true;
}

// **********
// SSsqPS1Rgn
// **********

SSsqPS1Rgn::SSsqPS1Rgn(SSsqPS1Instr* instr, u32 offset, u32 sampleIndex, u8 instrVolume, u8 instrPan)
    : VGMRgn(instr, offset, RGN_SIZE) {
  addKeyLow(readByte(offset), offset);
  addKeyHigh(readByte(offset + 1), offset + 1);
  const u8 rootKey = readByte(offset + 2);
  addUnityKey(std::min<u8>(rootKey, 127), offset + 2);
  if (rootKey > 127) {  // beyond the MIDI range
    coarseTune = static_cast<s16>(127 - rootKey);
  }
  // in sixteenths of a semitone
  addFineTune(static_cast<s16>(static_cast<s8>(readByte(offset + 3)) * 100 / 16), offset + 3);
  setSampNum(sampleIndex);
  addGeneralItem(offset + 4, 2, "Sample Offset / 8");
  addADSRValue(offset + 6, 2, "ADSR1");
  addADSRValue(offset + 8, 2, "ADSR2");
  addUnknown(offset + 0x0A, 1);
  addVolume(readByte(offset + 0x0B) / 127.0 * instrVolume / 127.0, offset + 0x0B);
  addPan(static_cast<u8>(std::clamp(readByte(offset + 0x0C) + instrPan - 64, 0, 127)), offset + 0x0C);
  addGeneralItem(offset + 0x0D, 1, "Pitch Bend Range");
  addUnknown(offset + 0x0E, 1);
  addGeneralItem(offset + 0x0F, 1, "Flags (0x80 Reverb, 0x20 Modulation, 0x10 Instrument's Bend Range, 0x02 Noise)");

  psxConvADSR<SSsqPS1Rgn>(this, readShort(offset + 6), readShort(offset + 8), false);
}
