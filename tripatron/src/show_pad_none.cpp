// show_pad_none.cpp - show_pad.h where there is no Lightshow (the macOS port): never a block.
#include "show_pad.h"

#include <cstring>

namespace show_pad {

bool Open(const std::string&) { return false; }
bool Read(Block* b) {
  std::memset(b, 0, sizeof *b);
  return false;
}

}  // namespace show_pad
