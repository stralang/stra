#pragma once

#include "analysis.hpp"
#include "containers.hpp"
#include "srcloc.hpp"

template <typename... Args>
bool assertWarn(UIRAnalyser *self, bool value, SrcLoc srcloc, const String msg,
                Args... args) {
  ArrayList<uint8_t> out_msg;
  out_msg.init(self->allocator, msg.len * 2);

  size_t arg_idx = 0;
  bool next_clean = false;
  bool arg_open = false;
  for (size_t i = 0; i < msg.len; i++) {
    uint8_t c = msg.ptr[i];

    if (!next_clean) {
      if (arg_open && c == '}') {

      } else if (c == '\\') {
        next_clean = true;
        continue;
      } else if (c == '{') {
        arg_open = true;
      }
    }

    out_msg.push(c);
    next_clean = false;
  }
}
