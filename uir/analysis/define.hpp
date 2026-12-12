#pragma once

#include "../uir.hpp"
#include "allocator.hpp"
#include "analysis.hpp"
#include "uir/literal.hpp"
#include <sstream>

#define error(srcloc, block)                                                   \
  {                                                                            \
    std::ostringstream _out;                                                   \
    block;                                                                     \
    std::string cpp_str = _out.str();                                          \
    String m = {(uint8_t *)cpp_str.data(), cpp_str.size()};                    \
    analyser->logger->error(m, srcloc);                                        \
    analyser->error_count += 1;                                                \
  }

// Sends an error then poisons the resolved data and return
#define expect(ok, srcloc, block)                                              \
  if (!(ok)) {                                                                 \
    error(srcloc, block);                                                      \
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

void analyseBlock(UIRAnalyser *analyser, UIRBlock *block);
void analyseScope(UIRAnalyser *analyser, UIRScope *scope);

void analyse(UIRAnalyser *analyser, UIRValue *inst);
void analyseBinary(UIRAnalyser *analyser, UIRValue *inst);
void analyseUnary(UIRAnalyser *analyser, UIRValue *inst);
void analyseLookupPtr(UIRAnalyser *analyser, UIRValue *inst);
void analyseLookupValue(UIRAnalyser *analyser, UIRValue *inst);
void analyseCall(UIRAnalyser *analyser, UIRValue *inst);
void analyseAggregate(UIRAnalyser *analyser, UIRValue *inst);

void analyseGlobal(UIRAnalyser *analyser, UIRValue *inst);
void analyseFunction(UIRAnalyser *analyser, UIRValue *inst);
String getLinkName(UIRAnalyser *analyser, UIRValue *inst);

RIRValueId getInstFromResolved(UIRAnalyser *analyser, UIRResolved *resolved,
                               Option<RIRTypeId> default_type);

bool compareRawDataToType(UIRAnalyser *analyser, UIRRawDataKind kind,
                          RIRTypeId type_id);
RIRValue *autoCast(UIRAnalyser *analyser, RIRValue *src, RIRTypeId dst);
RIRConstant uirRawDataToRIRConstant(Allocator *allocator, UIRRawData raw_data);

Option<UIRLiteral> getBuiltinGlobalValue(UIRAnalyser *analyser, UIRValue *inst);
