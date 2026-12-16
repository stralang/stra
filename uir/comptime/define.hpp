#pragma once

#include "../literal.hpp"
#include "../uir.hpp"
#include "common/debug.hpp"
#include "comptime.hpp"

enum class ComptimeResult {
  Ok,
  Error,
};

ComptimeResult executeProgram(UIRComptime *state, UIRBlockId entrypoint_id);

ComptimeResult execute(UIRComptime *state, UIRValue *inst);
CTPoison<UIRLiteral **> executeGetReturn(UIRComptime *state, UIRValue *inst);
CTPoison<UIRLiteral> executeBinary(UIRComptime *state,
                                   ComptimeStackFrame *frame, UIRValue *inst);

CTPoison<Option<UIRLiteral>>
executeLookupPtr(UIRComptime *state, ComptimeStackFrame *frame, UIRValue *inst);
CTPoison<Option<UIRLiteral>> executeLookupValue(UIRComptime *state,
                                                ComptimeStackFrame *frame,
                                                UIRValue *inst);

ComptimeResult executeBuiltinCall(UIRComptime *state, UIRValue *call_inst,
                                  UIRValue *func_inst);

ComptimeResult computeStructType(UIRComptime *state, UIRValue *inst,
                                 RIRTypeId struct_type_id);
ComptimeResult computeEnumType(UIRComptime *state, UIRValue *inst,
                               RIRTypeId enum_type_id);
ComptimeResult computeUnionType(UIRComptime *state, UIRValue *inst,
                                RIRTypeId union_type_id);
