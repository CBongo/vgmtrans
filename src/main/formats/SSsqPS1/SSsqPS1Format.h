/*
 * VGMTrans (c) 2002-2026
 * Licensed under the zlib license,
 * refer to the included LICENSE.txt file
 */

#pragma once

#include "FilegroupMatcher.h"
#include "Format.h"
#include "SSsqPS1Scanner.h"

BEGIN_FORMAT(SSsqPS1)
  USING_SCANNER(SSsqPS1Scanner)
  USING_MATCHER(FilegroupMatcher)
END_FORMAT()
