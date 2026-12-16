#include "../analysis/analysis.hpp"
#include "../literal.hpp"
#include "../uir.hpp"
#include "define.hpp"
#include "log.hpp"
#include "rir/rir.hpp"
#include "rir/type.hpp"
#include "uir/comptime/comptime.hpp"
#include <cassert>
#include <cmath>
#include <iostream>

CTPoison<UIRLiteral> executeCastAs(UIRComptime *state,
                                   ComptimeStackFrame *frame, UIRValue *inst) {
  CTPoison<UIRLiteral> psn_src = state->getValue(frame, inst->binop.lhs);
  CTPoison<UIRLiteral> psn_dstt = state->getValue(frame, inst->binop.rhs);
  if (psn_src.isNone() || psn_dstt.isNone()) {
    return {};
  }
  UIRLiteral src = psn_src.get();
  UIRLiteral dstt = psn_dstt.get();

  if (dstt.data.kind != UIRRawDataKind::TypeId) {
    fmtError(inst->source_location, {
      _out << "Cast destination type must be of TypeId !FIXME: Fatal!";
    });
    std::abort(); // FIXME: Return Error
  }

  // Get types
  RIRType *dst_type = state->ctx->types->getPtr(dstt.data._typeid);
  RIRType *src_type = nullptr;
  if (src.lit_type.isSome()) {
    src_type = state->analyser->rir_ctx->getType(src.lit_type.get());
  }

  switch (dst_type->kind) {
  case RIRTypeKind::Bool: {
    if (src.data.kind == UIRRawDataKind::Bool) {
      src.lit_type.setSome(dst_type->id);
      return src;
    } else if (src.data.kind == UIRRawDataKind::Int) {
      src.lit_type.setSome(dst_type->id);
      src.data.kind = UIRRawDataKind::Bool;
      src.data._bool = src.data._int;
      return src;
    }
    break;
  }
  case RIRTypeKind::Integer: {
    if (src.data.kind == UIRRawDataKind::Bool) {
      src.lit_type.setSome(dst_type->id);
      src.data.kind = UIRRawDataKind::Int;
      src.data._int = src.data._bool;
      return src;
    } else if (src.data.kind == UIRRawDataKind::Int) {
      src.lit_type.setSome(dst_type->id);
      return src;
    } else if (src.data.kind == UIRRawDataKind::Float) {
      src.lit_type.setSome(dst_type->id);
      src.data.kind = UIRRawDataKind::Int;
      src.data._int = src.data._float;
      return src;
    }
    break;
  }
  case RIRTypeKind::Float: {
    if (src.data.kind == UIRRawDataKind::Int) {
      src.lit_type.setSome(dst_type->id);
      src.data.kind = UIRRawDataKind::Float;
      src.data._float = src.data._int;
      return src;
    } else if (src.data.kind == UIRRawDataKind::Float) {
      src.lit_type.setSome(dst_type->id);
      return src;
    }
    break;
  }
  }

  fmtError(inst->source_location, {
    _out << "Unhandled cast " << (uint32_t)src.data.kind << " -> "
         << dstt.data._typeid << " !FIXME: Fatal!";
  });
  std::abort(); // FIXME: Return Error
}

CTPoison<UIRLiteral> executeBinary(UIRComptime *state,
                                   ComptimeStackFrame *frame, UIRValue *inst) {
  if (inst->binop.opcode == UIROpcode::As) {
    return executeCastAs(state, frame, inst);
  }

  CTPoison<UIRLiteral> psn_lhs = state->getValue(frame, inst->binop.lhs);
  CTPoison<UIRLiteral> psn_rhs = state->getValue(frame, inst->binop.rhs);
  if (psn_lhs.isNone() || psn_rhs.isNone()) {
    return {};
  }
  UIRLiteral lhs = psn_lhs.get();
  UIRLiteral rhs = psn_rhs.get();

  // Get types
  RIRType *lhs_type = nullptr;
  RIRType *rhs_type = nullptr;
  if (lhs.lit_type.isSome()) {
    lhs_type = state->analyser->rir_ctx->getType(lhs.lit_type.get());
  }
  if (rhs.lit_type.isSome()) {
    rhs_type = state->analyser->rir_ctx->getType(rhs.lit_type.get());
  }

  // Execute
  switch (inst->binop.opcode) {
  case UIROpcode::Add: {
    // TODO: `compareTypes`
    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      lhs.data._int += rhs.data._int;
      return lhs;
    } else if (lhs.data.kind == UIRRawDataKind::Float &&
               rhs.data.kind == UIRRawDataKind::Float) {
      lhs.data._float += rhs.data._float;
      return lhs;
    }
    break;
  }
  case UIROpcode::Sub: {
    // TODO: `compareTypes`
    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      lhs.data._int -= rhs.data._int;
      return lhs;
    } else if (lhs.data.kind == UIRRawDataKind::Float &&
               rhs.data.kind == UIRRawDataKind::Float) {
      lhs.data._float -= rhs.data._float;
      return lhs;
    }
    break;
  }
  case UIROpcode::Mul: {
    // TODO: `compareTypes`
    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      lhs.data._int *= rhs.data._int;
      return lhs;
    } else if (lhs.data.kind == UIRRawDataKind::Float &&
               rhs.data.kind == UIRRawDataKind::Float) {
      lhs.data._float *= rhs.data._float;
      return lhs;
    }
    break;
  }
  case UIROpcode::Div: {
    // TODO: `compareTypes`
    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      lhs.data._int /= rhs.data._int;
      return lhs;
    } else if (lhs.data.kind == UIRRawDataKind::Float &&
               rhs.data.kind == UIRRawDataKind::Float) {
      lhs.data._float /= rhs.data._float;
      return lhs;
    }
    break;
  }
  case UIROpcode::Mod: {
    // TODO: `compareTypes`
    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      lhs.data._int %= rhs.data._int;
      return lhs;
    } else if (lhs.data.kind == UIRRawDataKind::Float &&
               rhs.data.kind == UIRRawDataKind::Float) {
      lhs.data._float = std::fmod(lhs.data._float, rhs.data._float);
      return lhs;
    }
    break;
  }
  case UIROpcode::Or: {
    // TODO: `compareTypes`
    if (lhs.data.kind == UIRRawDataKind::Bool &&
        rhs.data.kind == UIRRawDataKind::Bool) {
      lhs.data._bool |= rhs.data._bool;
      return lhs;
    } else if (lhs.data.kind == UIRRawDataKind::Int &&
               rhs.data.kind == UIRRawDataKind::Int) {
      lhs.data._int |= rhs.data._int;
      return lhs;
    }
    break;
  }
  case UIROpcode::Xor: {
    // TODO: `compareTypes`
    if (lhs.data.kind == UIRRawDataKind::Bool &&
        rhs.data.kind == UIRRawDataKind::Bool) {
      lhs.data._bool ^= rhs.data._bool;
      return lhs;
    } else if (lhs.data.kind == UIRRawDataKind::Int &&
               rhs.data.kind == UIRRawDataKind::Int) {
      lhs.data._int ^= rhs.data._int;
      return lhs;
    }
    break;
  }
  case UIROpcode::And: {
    // TODO: `compareTypes`
    if (lhs.data.kind == UIRRawDataKind::Bool &&
        rhs.data.kind == UIRRawDataKind::Bool) {
      lhs.data._bool &= rhs.data._bool;
      return lhs;
    } else if (lhs.data.kind == UIRRawDataKind::Int &&
               rhs.data.kind == UIRRawDataKind::Int) {
      lhs.data._int &= rhs.data._int;
      return lhs;
    }
    break;
  }
  case UIROpcode::LeftShift: {
    // TODO: `compareTypes`
    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      lhs.data._int <<= rhs.data._int;
      return lhs;
    }
    break;
  }
  case UIROpcode::RightShift: {
    // TODO: `compareTypes`
    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      lhs.data._int >>= rhs.data._int;
      return lhs;
    }
    break;
  }
  case UIROpcode::EqualTo:
  case UIROpcode::NotEqualTo: {
    // TODO: `compareTypes`
    UIRLiteral result = {
        .data = {.kind = UIRRawDataKind::Bool},
        .lit_type = state->ctx->types->push({.kind = RIRTypeKind::Bool}),
    };

    if (lhs.data.kind == UIRRawDataKind::Bool &&
        rhs.data.kind == UIRRawDataKind::Bool) {
      result.data._bool = lhs.data._bool == rhs.data._bool;
    } else if (lhs.data.kind == UIRRawDataKind::Int &&
               rhs.data.kind == UIRRawDataKind::Int) {
      result.data._bool = lhs.data._int == rhs.data._int;
    } else if (lhs.data.kind == UIRRawDataKind::Float &&
               rhs.data.kind == UIRRawDataKind::Float) {
      result.data._bool = lhs.data._float == rhs.data._float;
    } else if (lhs.data.kind == UIRRawDataKind::Pointer &&
               rhs.data.kind == UIRRawDataKind::Pointer) {
      if (lhs.data.ptr.kind == UIRPlaceKind::Inst) {
        RIRValueId lhs_inst = lhs.data.ptr.inst;
        RIRValueId rhs_inst = rhs.data.ptr.inst;
        result.data._bool = lhs_inst.module == rhs_inst.module &&
                            lhs_inst.local == rhs_inst.local;
      } else if (lhs.data.ptr.kind == UIRPlaceKind::Raw) {
        result.data._bool = lhs.data.ptr.data == rhs.data.ptr.data;
      }
    } else if (lhs.data.kind == UIRRawDataKind::Null) {
      result.data._bool = rhs.data.kind == UIRRawDataKind::Null;
    } else {
      break;
    }

    if (inst->binop.opcode == UIROpcode::NotEqualTo) {
      result.data._bool = !result.data._bool;
    }
    return result;
  }
  case UIROpcode::LessThen: {
    // TODO: `compareTypes`
    UIRLiteral result = {
        .data = {.kind = UIRRawDataKind::Bool},
        .lit_type = state->ctx->types->push({.kind = RIRTypeKind::Bool}),
    };

    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      result.data._bool = lhs.data._int < rhs.data._int;
      return result;
    } else if (lhs.data.kind == UIRRawDataKind::Float &&
               rhs.data.kind == UIRRawDataKind::Float) {
      result.data._bool = lhs.data._float < rhs.data._float;
      return result;
    }
  }
  case UIROpcode::GreaterThen: {
    // TODO: `compareTypes`
    UIRLiteral result = {
        .data = {.kind = UIRRawDataKind::Bool},
        .lit_type = state->ctx->types->push({.kind = RIRTypeKind::Bool}),
    };

    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      result.data._bool = lhs.data._int > rhs.data._int;
      return result;
    } else if (lhs.data.kind == UIRRawDataKind::Float &&
               rhs.data.kind == UIRRawDataKind::Float) {
      result.data._bool = lhs.data._float > rhs.data._float;
      return result;
    }
  }
  case UIROpcode::LessThenOrEqualTo: {
    // TODO: `compareTypes`
    UIRLiteral result = {
        .data = {.kind = UIRRawDataKind::Bool},
        .lit_type = state->ctx->types->push({.kind = RIRTypeKind::Bool}),
    };

    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      result.data._bool = lhs.data._int <= rhs.data._int;
      return result;
    } else if (lhs.data.kind == UIRRawDataKind::Float &&
               rhs.data.kind == UIRRawDataKind::Float) {
      result.data._bool = lhs.data._float <= rhs.data._float;
      return result;
    }
  }
  case UIROpcode::GreaterThenOrEqualTo: {
    // TODO: `compareTypes`
    UIRLiteral result = {
        .data = {.kind = UIRRawDataKind::Bool},
        .lit_type = state->ctx->types->push({.kind = RIRTypeKind::Bool}),
    };

    if (lhs.data.kind == UIRRawDataKind::Int &&
        rhs.data.kind == UIRRawDataKind::Int) {
      result.data._bool = lhs.data._int >= rhs.data._int;
      return result;
    } else if (lhs.data.kind == UIRRawDataKind::Float &&
               rhs.data.kind == UIRRawDataKind::Float) {
      result.data._bool = lhs.data._float >= rhs.data._float;
      return result;
    }
  }
  }

  fmtError(inst->source_location, {
    _out << "Opcode `" << (uint16_t)inst->binop.opcode
         << "` cannot operate on `" << lhs_type << "` and `" << rhs_type
         << "` !FIXME: Fatal!";
  });
  std::abort(); // FIXME: Return Error
}
