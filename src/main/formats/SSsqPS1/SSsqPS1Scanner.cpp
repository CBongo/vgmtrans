/*
 * VGMTrans (c) 2002-2026
 * Licensed under the zlib license,
 * refer to the included LICENSE.txt file
 */

#include "SSsqPS1Scanner.h"

#include "base/Types.h"
#include "ScannerManager.h"
#include "SSsqPS1Instr.h"
#include "SSsqPS1Seq.h"

#include <spdlog/fmt/fmt.h>

namespace vgmtrans::scanners {
ScannerRegistration<SSsqPS1Scanner> s_sssq_ps1("SSsqPS1");
}

void SSsqPS1Scanner::scan(RawFile* file, void* /*info*/) {
  constexpr u32 SEQ_SIGNATURE = 0x53537371;    // "SSsq"
  constexpr u32 INSTR_SIGNATURE = 0x53536864;  // "SShd"
  constexpr u32 SIGNATURE_OFFSET = 0x0C;       // in both blocks

  const std::string name = file->tag.hasTitle() ? file->tag.title : file->stem();
  u32 numSeqs = 0;

  for (u32 i = SIGNATURE_OFFSET; i + 4 <= file->size(); i++) {
    if (file->readByte(i) != 'S') {
      continue;
    }
    const u32 signature = file->readWordBE(i);
    const u32 offset = i - SIGNATURE_OFFSET;
    if (signature == SEQ_SIGNATURE) {
      const std::string seqName = numSeqs == 0 ? name : fmt::format("{} ({})", name, numSeqs + 1);
      if (pRoot->loadVGMFile<SSsqPS1Seq>(file, offset, seqName)) {
        numSeqs++;
      }
    } else if (signature == INSTR_SIGNATURE) {
      pRoot->loadVGMFile<SSsqPS1InstrSet>(file, offset);
    }
  }
}
