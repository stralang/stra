#pragma once

#include "common/fmt.hpp"

#define fmtError(srcloc, block)                                                \
  {                                                                            \
    String m = fmtString(block);                                               \
    state->logger->error(m, srcloc);                                           \
    state->analyser->error_count += 1;                                         \
  }

#define expect(ok, srcloc, block)                                              \
  if (!(ok)) {                                                                 \
    fmtError(srclog, block);                                                   \
  }
