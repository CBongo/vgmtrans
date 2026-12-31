/*
 * VGMTrans (c) 2002-2026
 * Licensed under the zlib license,
 * refer to the included LICENSE.txt file
 */

#pragma once

#include "Scanner.h"

class SSsqPS1Scanner : public VGMScanner {
 public:
  explicit SSsqPS1Scanner(Format* format) : VGMScanner(format) {}

  void scan(RawFile* file, void* info = nullptr) override;
};
