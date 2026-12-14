#pragma once

#include "common/fmt.hpp"

#define fmtError(srcloc, block)                                                \
  {                                                                            \
    String m = fmtString(block);                                               \
    analyser->logger->error(m, srcloc);                                        \
    analyser->error_count += 1;                                                \
  }

// Sends an error then poisons the resolved data and return
#define expect(ok, srcloc, block)                                              \
  if (!(ok)) {                                                                 \
    fmtError(srcloc, block);                                                   \
    analyser->addResolvedInst(inst->id, {.kind = UIRResolvedKind::Poison});    \
    return;                                                                    \
  }

// Silently poison the resolved data and return
#define expectSilent(ok)                                                       \
  if (!(ok)) {                                                                 \
    analyser->addResolvedInst(inst->id, {.kind = UIRResolvedKind::Poison});    \
    return;                                                                    \
  }

#define checkResolved(__resolved)                                              \
  expectSilent(__resolved->kind != UIRResolvedKind::Poison);                   \
  expect(__resolved->kind != UIRResolvedKind::Pending, inst->source_location,  \
         { _out << "Cyclic dependency detected"; });
