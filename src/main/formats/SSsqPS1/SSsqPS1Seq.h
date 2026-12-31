/*
 * VGMTrans (c) 2002-2026
 * Licensed under the zlib license,
 * refer to the included LICENSE.txt file
 */

#pragma once

#include "base/Types.h"
#include "VGMSeqNoTrks.h"

#include <array>
#include <map>
#include <string>

// "SSsq" block: a sequence for 16 channels in one track
//
// 0x00 volume, 0x02 u16 ticks per quarter note, 0x04 u16 tempo in quarter notes per minute, 0x0C "SSsq",
// 0x10 initial state of the channels, 0x110 events. They are like those of a MIDI file with running status, but the
// time to the next event follows each event.
class SSsqPS1Seq : public VGMSeqNoTrks {
 public:
  SSsqPS1Seq(RawFile* file, u32 offset, std::string name);

  bool parseHeader() override;
  void resetVars() override;
  void useColl(const VGMColl* coll) override;
  bool readEvent() override;

 private:
  struct ChannelState {
    u8 volume{0};
    u8 pan{64};
  };

  bool readChannelEvent(u32 beginOffset, u8 status);
  bool readController(u32 beginOffset, ChannelState& state);
  void addVolAndPanNoItem(const ChannelState& state);
  void addProgramSettingsNoItem(u8 program);

  std::array<ChannelState, 16> m_channels{};
  std::map<u32, u16> m_pitchBendRanges;  // instrument -> cents
  u8 m_status{0};
  u8 m_dataEntry{0};
  u32 m_loopStart{0};
};
