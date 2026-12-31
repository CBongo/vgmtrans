/*
 * VGMTrans (c) 2002-2026
 * Licensed under the zlib license,
 * refer to the included LICENSE.txt file
 */

#include "SSsqPS1Seq.h"

#include "ScaleConversion.h"
#include "SSsqPS1Format.h"
#include "SSsqPS1Instr.h"
#include "VGMColl.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include <spdlog/fmt/fmt.h>

DECLARE_FORMAT(SSsqPS1)

namespace {
constexpr u32 NUM_CHANNELS = 16;
constexpr u32 CHANNELS_OFFSET = 0x10;
constexpr u32 CHANNEL_SIZE = 0x10;
constexpr u32 EVENTS_OFFSET = CHANNELS_OFFSET + NUM_CHANNELS * CHANNEL_SIZE;
constexpr u8 NO_PROGRAM = 0xFF;
constexpr u8 BEND_CENTER = 0x40;
constexpr u8 LOOP_FOREVER = 127;

// The driver turns down one side only: in the center, both are at almost full volume.
double sideVolume(u8 pan) {
  return std::min(pan / 64.0, 1.0);
}
}  // namespace

SSsqPS1Seq::SSsqPS1Seq(RawFile* file, u32 offset, std::string name)
    : VGMSeqNoTrks(SSsqPS1Format::name, file, offset, std::move(name)) {
  VGMSeq::setUseLinearAmplitudeScale(true);
  useReverb();
}

bool SSsqPS1Seq::parseHeader() {
  if (offset() + EVENTS_OFFSET > rawFile()->size()) {
    return false;
  }
  const u16 resolution = readShort(offset() + 2);
  const u16 tempo = readShort(offset() + 4);
  if (resolution == 0 || tempo == 0 || (readByte(offset() + EVENTS_OFFSET) & 0x80) == 0) {
    return false;
  }
  setPPQN(resolution);
  nNumTracks = NUM_CHANNELS;

  VGMHeader* header = VGMSeq::addHeader(offset(), EVENTS_OFFSET, "Sequence Header");
  header->addChild(offset(), 1, "Volume");
  header->addChild(offset() + 2, 2, "Ticks per Quarter Note");
  header->addTempo(offset() + 4, 2);
  header->addSig(offset() + 0x0C, 4);
  for (u32 i = 0; i < NUM_CHANNELS; i++) {
    const u32 pos = offset() + CHANNELS_OFFSET + i * CHANNEL_SIZE;
    VGMHeader* channelHeader = header->addHeader(pos, CHANNEL_SIZE, fmt::format("Channel {}", i + 1));
    channelHeader->addChild(pos + 1, 1, "Channel");
    channelHeader->addChild(pos + 2, 1, "Program");
    channelHeader->addChild(pos + 3, 1, "Volume");
    channelHeader->addChild(pos + 4, 1, "Pan");
    channelHeader->addChild(pos + 9, 1, "Modulation");
    channelHeader->addChild(pos + 0x0A, 1, "Pitch Bend");
  }

  setEventsOffset(offset() + EVENTS_OFFSET);
  return true;
}

void SSsqPS1Seq::useColl(const VGMColl* coll) {
  m_pitchBendRanges.clear();
  if (coll == nullptr) {
    return;
  }
  for (const VGMInstrSet* instrSet : coll->instrSets()) {
    for (const VGMInstr* instr : instrSet->instrs()) {
      if (const auto* sssqInstr = dynamic_cast<const SSsqPS1Instr*>(instr)) {
        m_pitchBendRanges[instr->instrNum] = sssqInstr->pitchBendRangeCents();
      }
    }
  }
}

void SSsqPS1Seq::resetVars() {
  VGMSeqNoTrks::resetVars();

  m_status = 0;
  m_dataEntry = 0;
  m_loopStart = 0;

  addTempoBPMNoItem(readShort(offset() + 4));
  for (u32 i = 0; i < NUM_CHANNELS; i++) {
    const u32 pos = offset() + CHANNELS_OFFSET + i * CHANNEL_SIZE;
    const u8 program = readByte(pos + 2);
    m_channels[i] = {readByte(pos + 3), readByte(pos + 4)};
    if (program == NO_PROGRAM) {
      continue;
    }
    setChannel(static_cast<u8>(i));
    addProgramChangeNoItem(program, false);
    addProgramSettingsNoItem(program);
    addVolAndPanNoItem(m_channels[i]);
  }
}

void SSsqPS1Seq::addProgramSettingsNoItem(u8 program) {
  if (const auto range = m_pitchBendRanges.find(program); range != m_pitchBendRanges.end()) {
    addPitchBendRangeNoItem(range->second);
  }
  addPitchBendNoItem(0);
}

void SSsqPS1Seq::addVolAndPanNoItem(const ChannelState& state) {
  double panVolume = 1.0;
  const u8 midiPan = convertVolumeBalanceToStdMidiPan(sideVolume(127 - state.pan), sideVolume(state.pan), &panVolume);
  // MIDI pan keeps the power constant, so the center is louder than the sides here. Scale it to full volume.
  const double volume = readByte(offset()) / 128.0 * state.volume / 127.0 * panVolume / std::numbers::sqrt2;
  addVolNoItem(static_cast<u8>(std::lround(std::clamp(volume, 0.0, 1.0) * 127.0)));
  if (VGMSeq::readMode == READMODE_CONVERT_TO_MIDI) {
    pMidiTrack->addPan(channel, midiPan);
  }
}

bool SSsqPS1Seq::readEvent() {
  const u32 beginOffset = curOffset;

  if ((readByte(curOffset) & 0x80) != 0) {
    m_status = readByte(curOffset++);
  }

  if (m_status == 0xFF) {
    const u8 type = readByte(curOffset++);
    if (type == 0x51) {
      const u16 tempo = readShort(curOffset);
      curOffset += 2;
      if (tempo == 0) {
        return false;
      }
      addTempoBPM(beginOffset, curOffset - beginOffset, tempo);
    } else if (type == 0x2F) {
      addEndOfTrack(beginOffset, curOffset - beginOffset);
      return false;
    } else {
      addUnknown(beginOffset, curOffset - beginOffset, "Meta Event");
      return false;
    }
  } else if (!readChannelEvent(beginOffset, m_status)) {
    return false;
  }

  if (curOffset >= rawFile()->size()) {
    return false;
  }
  addTime(readVarLen(curOffset));
  return true;
}

bool SSsqPS1Seq::readChannelEvent(u32 beginOffset, u8 status) {
  setChannel(status & 0x0F);
  ChannelState& state = m_channels[status & 0x0F];

  switch (status & 0xF0) {
    case 0x80: {
      const u8 key = readByte(curOffset++);
      curOffset++;  // velocity
      addNoteOff(beginOffset, curOffset - beginOffset, key);
      return true;
    }

    case 0x90: {
      const u8 key = readByte(curOffset++);
      const u8 velocity = readByte(curOffset++);
      if (velocity > 0) {
        addNoteOn(beginOffset, curOffset - beginOffset, key, velocity);
      } else {
        addNoteOff(beginOffset, curOffset - beginOffset, key);
      }
      return true;
    }

    case 0xB0:
      return readController(beginOffset, state);

    case 0xC0: {
      const u8 program = readByte(curOffset++);
      addProgramChange(beginOffset, curOffset - beginOffset, program);
      addProgramSettingsNoItem(program);
      return true;
    }

    case 0xE0: {
      const u8 bend = readByte(curOffset++);
      addPitchBendAsPercent(beginOffset, curOffset - beginOffset, (bend - BEND_CENTER) / 64.0);
      return true;
    }

    default:
      addUnknown(beginOffset, curOffset - beginOffset);
      return false;
  }
}

bool SSsqPS1Seq::readController(u32 beginOffset, ChannelState& state) {
  const u8 controller = readByte(curOffset++);
  const u8 value = readByte(curOffset++);
  const u32 eventLength = curOffset - beginOffset;

  switch (controller) {
    case 1:
      addModulation(beginOffset, eventLength, value);
      break;

    case 2:
      addGenericEvent(beginOffset, eventLength, "Vibrato Rate", fmt::format("Rate: {}", value), Type::Lfo);
      break;

    case 6:
      m_dataEntry = value;
      addGenericEvent(beginOffset, eventLength, "Data Entry", fmt::format("Value: {}", value), Type::Misc);
      break;

    case 7:
      state.volume = value;
      addGenericEvent(beginOffset, eventLength, "Volume", fmt::format("Volume: {}", value), Type::Volume);
      addVolAndPanNoItem(state);
      break;

    case 10:
      state.pan = value;
      addGenericEvent(beginOffset, eventLength, "Pan", fmt::format("Pan: {}", value), Type::Pan);
      addVolAndPanNoItem(state);
      break;

    case 98:
      addGenericEvent(beginOffset, eventLength, "Parameter Number",
        fmt::format("Parameter: {} (4-12 envelope, 15 reverb type, 16 reverb depth)", value), Type::Misc);
      break;

    case 99:
      switch (value) {
        case 20:
          addGenericEvent(beginOffset, eventLength, "Loop Start", "", Type::RepeatStart);
          m_loopStart = curOffset;
          break;

        case 30:
          // The data entry before it has the number of times to play. No known song uses another one than 127.
          if (m_dataEntry != LOOP_FOREVER || m_loopStart == 0) {
            addGenericEvent(beginOffset, eventLength, "Loop End", fmt::format("Times: {}", m_dataEntry),
              Type::RepeatEnd);
            break;
          }
          if (!addLoopForever(beginOffset, eventLength)) {
            return false;
          }
          // The time to the next event follows the mark, so it is counted again
          curOffset = m_loopStart;
          break;

        default:
          addGenericEvent(beginOffset, eventLength, "Set Parameter", "", Type::Misc);
          break;
      }
      break;

    default:
      addUnknown(beginOffset, eventLength, "Control Event");
      break;
  }
  return true;
}
