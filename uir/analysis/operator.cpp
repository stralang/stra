#include "debug.hpp"
#include "define.hpp"
#include "log.hpp"
#include "rir/constant.hpp"
#include "rir/debug.hpp"
#include "rir/rir.hpp"
#include "rir/type.hpp"
#include "uir/analysis/analysis.hpp"
#include "uir/literal.hpp"
#include "uir/uir.hpp"

void analyseCast(UIRAnalyser *analyser, UIRValue *inst) {
  UIRValue *lhs_inst = analyser->ctx->getInst(inst->binop.lhs);
  UIRValue *rhs_inst = analyser->ctx->getInst(inst->binop.rhs);
  analyse(analyser, lhs_inst);
  analyse(analyser, rhs_inst);

  UIRResolved *lhs_resolved = analyser->getResolvedInst(inst->binop.lhs);
  UIRResolved *rhs_resolved = analyser->getResolvedInst(inst->binop.rhs);
  checkResolved(lhs_resolved);
  checkResolved(rhs_resolved);
  expect(rhs_resolved->kind == UIRResolvedKind::Literal &&
             rhs_resolved->literal.data.kind == UIRRawDataKind::TypeId,
         inst->source_location, { _out << "Cannot cast to non-type"; });

  // Execute comptime
  if (lhs_resolved->kind == UIRResolvedKind::Literal) {
    CTPoison<UIRLiteral> psn_lit = analyser->comptime_state.execute(inst);
    if (psn_lit.isNone()) {
      analyser->addResolvedInst(inst->id, {.kind = UIRResolvedKind::Poison});
      return;
    }

    UIRLiteral lit = psn_lit.get();
    analyser->addResolvedInst(
        inst->id, {.kind = UIRResolvedKind::Literal, .literal = lit});
    return;
  }

  // Get operand instructions
  RIRValue *lhs;
  RIRType *lhs_type;
  if (lhs_resolved->kind == UIRResolvedKind::Inst) {
    lhs = analyser->rir_ctx->getInst(lhs_resolved->inst);
    lhs_type = analyser->rir_ctx->getType(lhs->result);
  }

  // Casting
  expect(lhs_type->kind != RIRTypeKind::TypeId, lhs_inst->source_location,
         { _out << "LHS must not be a type"; });

  // `As` cast restrictions
  if (inst->binop.opcode == UIROpcode::Bitcast) {
    RIRValueId out_id = analyser->builder.buildCast(
        lhs->id, rhs_resolved->literal.data._typeid, true);
    analyser->addResolvedInst(inst->id,
                              {.kind = UIRResolvedKind::Inst, .inst = out_id});
    return;
  }

  RIRType *src_type = lhs_type;
  RIRType *dst_type =
      analyser->rir_ctx->getType(rhs_resolved->literal.data._typeid);
  bool allowed = false;

  if (src_type->kind == RIRTypeKind::Bool) {
    allowed = (dst_type->kind == RIRTypeKind::Bool ||
               dst_type->kind == RIRTypeKind::Integer ||
               dst_type->kind == RIRTypeKind::Float);
  } else if (src_type->kind == RIRTypeKind::Integer) {
    allowed = dst_type->kind == RIRTypeKind::Integer ||
              dst_type->kind == RIRTypeKind::Float ||
              dst_type->kind == RIRTypeKind::Pointer;
  } else if (src_type->kind == RIRTypeKind::Float) {
    allowed = dst_type->kind == RIRTypeKind::Integer ||
              dst_type->kind == RIRTypeKind::Float;
  } else if (src_type->kind == RIRTypeKind::Pointer) {
    if (dst_type->kind == RIRTypeKind::Integer &&
        !dst_type->integer.is_signed && dst_type->integer.bits == -1) {
      allowed = true;
    } else if (dst_type->kind == RIRTypeKind::Slice &&
               dst_type->slice.length == -1 &&
               dst_type->slice.child == src_type->slice.child) {
      expect(!src_type->pointer.const_pointee || dst_type->slice.const_element,
             inst->source_location, {
               _out << "Cannot cast const pointer to non-cost pointer-slice";
             });
      allowed = true; // Pointer to Pointer-Slice
    } else if (dst_type->kind == RIRTypeKind::Slice &&
               dst_type->slice.length == 0) {
      RIRType *ptr_child = analyser->ctx->getType(src_type->pointer.child);
      if (ptr_child->kind == RIRTypeKind::Slice &&
          ptr_child->slice.length > 0) {
        RIRType *slice_elem = analyser->ctx->getType(ptr_child->slice.child);
        expect(
            slice_elem->compare(analyser->rir_ctx->types,
                                dst_type->slice.child),
            inst->source_location, {
              _out << "Cannot cast array to slice with different element type";
            });
        expect(!ptr_child->slice.const_element || dst_type->slice.const_element,
               inst->source_location,
               { _out << "Cannot cast const slice to non-cost slice"; });

        RIRTypeId usize_type = analyser->ctx->types->push(
            {.kind = RIRTypeKind::Integer, .integer = {false, -1}});
        RIRValueId offset = analyser->builder.buildConstant(
            usize_type, {.kind = RIRConstantKind::Integer, .integer = 0});
        RIRValueId length = analyser->builder.buildConstant(
            usize_type, {.kind = RIRConstantKind::Integer,
                         .integer = ptr_child->slice.length});

        RIRValueId out_id = analyser->builder.buildRange(
            lhs->id, offset, length, dst_type->slice.child,
            dst_type->slice.const_element);
        analyser->addResolvedInst(
            inst->id, {.kind = UIRResolvedKind::Inst, .inst = out_id});
        return;
      }
    }
  } else if (src_type->kind == RIRTypeKind::Slice &&
             dst_type->kind == RIRTypeKind::Integer) {
    // Pointer-Slice to usize
    allowed = src_type->slice.length == -1 && !dst_type->integer.is_signed &&
              dst_type->integer.bits == -1;
  } else if (src_type->kind == RIRTypeKind::Slice &&
             dst_type->kind == RIRTypeKind::Pointer) {
    // Pointer-Slice to Pointer
    allowed = src_type->slice.length == -1 &&
              src_type->slice.child == dst_type->pointer.child;
  } else if (src_type->kind == RIRTypeKind::Slice &&
             dst_type->kind == RIRTypeKind::Slice) {
    if (src_type->slice.length == 0 && dst_type->slice.length == 0) {
      allowed = true; // No-Op
    }

    RIRType *src_elem_type = analyser->rir_ctx->getType(src_type->slice.child);
    allowed &=
        src_elem_type->compare(analyser->rir_ctx->types, dst_type->slice.child);
  } else if (src_type->kind == RIRTypeKind::Enum) {
    allowed = dst_type->kind == RIRTypeKind::Integer;
  }

  expect(allowed, inst->source_location, {
    _out << "Cannot `as` cast `";
    printType(_out, analyser->ctx->types, src_type);
    _out << "` to `";
    printType(_out, analyser->ctx->types, dst_type);
    _out << "`";
  });

  RIRValueId out_id = analyser->builder.buildCast(
      lhs->id, rhs_resolved->literal.data._typeid, false);
  analyser->addResolvedInst(inst->id,
                            {.kind = UIRResolvedKind::Inst, .inst = out_id});
}

void analyseBinary(UIRAnalyser *analyser, UIRValue *inst) {
  if (inst->binop.opcode == UIROpcode::As ||
      inst->binop.opcode == UIROpcode::Bitcast) {
    analyseCast(analyser, inst);
    return;
  }

  UIRValue *lhs_inst = analyser->ctx->getInst(inst->binop.lhs);
  UIRValue *rhs_inst = analyser->ctx->getInst(inst->binop.rhs);
  analyse(analyser, lhs_inst);
  analyse(analyser, rhs_inst);

  UIRResolved *lhs_resolved = analyser->getResolvedInst(inst->binop.lhs);
  UIRResolved *rhs_resolved = analyser->getResolvedInst(inst->binop.rhs);
  checkResolved(lhs_resolved);
  checkResolved(rhs_resolved);

  // Execute comptime
  if (lhs_resolved->kind == UIRResolvedKind::Literal &&
      rhs_resolved->kind == UIRResolvedKind::Literal) {
    CTPoison<UIRLiteral> psn_lit = analyser->comptime_state.execute(inst);
    if (psn_lit.isNone()) {
      analyser->addResolvedInst(inst->id, {.kind = UIRResolvedKind::Poison});
      return;
    }

    UIRLiteral lit = psn_lit.get();
    analyser->addResolvedInst(
        inst->id, {.kind = UIRResolvedKind::Literal, .literal = lit});
    return;
  }

  // Get operand instructions
  RIRValue *lhs;
  RIRValue *rhs;
  RIRType *lhs_type;
  RIRType *rhs_type;
  if (lhs_resolved->kind == UIRResolvedKind::Inst) {
    lhs = analyser->rir_ctx->getInst(lhs_resolved->inst);
    lhs_type = analyser->rir_ctx->getType(lhs->result);
  }
  if (rhs_resolved->kind == UIRResolvedKind::Inst) {
    rhs = analyser->rir_ctx->getInst(rhs_resolved->inst);
    rhs_type = analyser->rir_ctx->getType(rhs->result);
  }

  if (lhs_resolved->kind == UIRResolvedKind::Literal) {
    // Make literal typed
    expect(compareRawDataToType(analyser, lhs_resolved->literal.data.kind,
                                rhs->result),
           lhs_inst->source_location,
           { _out << "LHS literal must match RHS type"; });

    // Get pointer from slice
    if (rhs_type != nullptr &&
        lhs_resolved->literal.data.kind == UIRRawDataKind::Null &&
        rhs_type->kind == RIRTypeKind::Slice) {
      rhs_type = analyser->rir_ctx->getType(rhs_type->slice.child);
      RIRTypeId rhs_type_id = analyser->rir_ctx->types->push(
          {.kind = RIRTypeKind::Pointer,
           .pointer = {.child = rhs_type->id, .const_pointee = true}});
      rhs_type = analyser->rir_ctx->getType(rhs_type_id);

      RIRValueId rhs_id =
          analyser->builder.buildFieldAt(rhs->id, 0, rhs_type->id);
      rhs = analyser->rir_ctx->getInst(rhs_id);
    }

    lhs_type = rhs_type;
    RIRConstant rir_const = uirRawDataToRIRConstant(analyser->allocator,
                                                    lhs_resolved->literal.data);
    RIRValueId lhs_id = analyser->builder.buildConstant(rhs->result, rir_const);
    lhs = analyser->rir_ctx->getInst(lhs_id);
  } else if (rhs_resolved->kind == UIRResolvedKind::Literal) {
    // Make literal typed
    expect(compareRawDataToType(analyser, rhs_resolved->literal.data.kind,
                                lhs->result),
           lhs_inst->source_location,
           { _out << "RHS literal must match LHS type"; });

    // Get pointer from slice
    if (lhs_type != nullptr &&
        rhs_resolved->literal.data.kind == UIRRawDataKind::Null &&
        lhs_type->kind == RIRTypeKind::Slice) {
      lhs_type = analyser->rir_ctx->getType(lhs_type->slice.child);
      RIRTypeId lhs_type_id = analyser->rir_ctx->types->push(
          {.kind = RIRTypeKind::Pointer,
           .pointer = {.child = lhs_type->id, .const_pointee = true}});
      lhs_type = analyser->rir_ctx->getType(lhs_type_id);

      RIRValueId lhs_id =
          analyser->builder.buildFieldAt(lhs->id, 0, lhs_type->id);
      lhs = analyser->rir_ctx->getInst(lhs_id);
    }

    rhs_type = lhs_type;
    RIRConstant rir_const = uirRawDataToRIRConstant(analyser->allocator,
                                                    rhs_resolved->literal.data);
    RIRValueId rhs_id = analyser->builder.buildConstant(lhs->result, rir_const);
    rhs = analyser->rir_ctx->getInst(rhs_id);
  }

  // Get primitive type
  RIRType *lhs_primitive = lhs_type;
  RIRType *rhs_primitive = rhs_type;
  RIRValueId out_id;

  switch (inst->binop.opcode) {
  case UIROpcode::Add:
  case UIROpcode::Sub:
  case UIROpcode::Mul:
  case UIROpcode::Div:
  case UIROpcode::Mod: {
    if (lhs_primitive->kind != RIRTypeKind::Integer &&
        lhs_primitive->kind != RIRTypeKind::Float &&
        lhs_primitive->kind != RIRTypeKind::Pointer) {
      expect(false, lhs_inst->source_location, {
        _out << "LHS must be of Integer, Float, Pointer, or SIMD. Got `";
        printType(_out, analyser->ctx->types, lhs_primitive);
        _out << "`";
      });
    }

    expect(lhs_primitive->compare(analyser->rir_ctx->types, rhs_primitive->id),
           rhs_inst->source_location,
           { _out << "LHS cannot operate with RHS"; });

    out_id = analyser->builder.buildBinOp((RIROpcode)inst->binop.opcode,
                                          lhs->id, rhs->id, lhs->result);
    break;
  }
  case UIROpcode::Or:
  case UIROpcode::And: {
    expect(lhs_primitive->kind == RIRTypeKind::Integer ||
               lhs_primitive->kind == RIRTypeKind::Bool,
           lhs_inst->source_location, {
             _out << "LHS must be a Bool or Integer. Got `";
             printType(_out, analyser->ctx->types, lhs_primitive);
             _out << "`";
           });
    expect(lhs_primitive->compare(analyser->rir_ctx->types, rhs_primitive->id),
           rhs_inst->source_location, {
             _out << "LHS `";
             printType(_out, analyser->ctx->types, lhs_primitive);
             _out << "` cannot operate with RHS `";
             printType(_out, analyser->ctx->types, rhs_primitive);
             _out << "`";
           });

    out_id = analyser->builder.buildBinOp((RIROpcode)inst->binop.opcode,
                                          lhs->id, rhs->id, lhs->result);
    break;
  }
  case UIROpcode::Xor:
  case UIROpcode::LeftShift:
  case UIROpcode::RightShift: {
    expect(lhs_primitive->kind == RIRTypeKind::Integer,
           lhs_inst->source_location, {
             _out << "LHS must be an Integer. Got `";
             printType(_out, analyser->ctx->types, lhs_primitive);
             _out << "`";
           });
    expect(lhs_primitive->compare(analyser->rir_ctx->types, rhs_primitive->id),
           rhs_inst->source_location, {
             _out << "LHS `";
             printType(_out, analyser->ctx->types, lhs_primitive);
             _out << "` cannot operate with RHS `";
             printType(_out, analyser->ctx->types, rhs_primitive);
             _out << "`";
           });

    out_id = analyser->builder.buildBinOp((RIROpcode)inst->binop.opcode,
                                          lhs->id, rhs->id, lhs->result);
    break;
  }
  case UIROpcode::EqualTo:
  case UIROpcode::NotEqualTo: {
    expect(lhs_primitive->compare(analyser->rir_ctx->types, rhs_primitive->id),
           rhs_inst->source_location, {
             _out << "LHS `";
             printType(_out, analyser->ctx->types, lhs_primitive);
             _out << "` cannot operate with RHS `";
             printType(_out, analyser->ctx->types, rhs_primitive);
             _out << "`";
           });

    RIRTypeId result =
        analyser->rir_ctx->types->push({.kind = RIRTypeKind::Bool});
    out_id = analyser->builder.buildBinOp((RIROpcode)inst->binop.opcode,
                                          lhs->id, rhs->id, result);
    break;
  }
  case UIROpcode::LessThen:
  case UIROpcode::GreaterThen:
  case UIROpcode::LessThenOrEqualTo:
  case UIROpcode::GreaterThenOrEqualTo: {
    if (lhs_primitive->kind != RIRTypeKind::Integer &&
        lhs_primitive->kind != RIRTypeKind::Float) {
      expect(false, lhs_inst->source_location, {
        _out << "LHS must be of Integer, Float, or SIMD. Got `";
        printType(_out, analyser->ctx->types, lhs_primitive);
        _out << "`";
      });
    }

    expect(lhs_primitive->compare(analyser->rir_ctx->types, rhs_primitive->id),
           rhs_inst->source_location, {
             _out << "LHS `";
             printType(_out, analyser->ctx->types, lhs_primitive);
             _out << "` cannot operate with RHS `";
             printType(_out, analyser->ctx->types, rhs_primitive);
             _out << "`";
           });

    RIRTypeId result =
        analyser->rir_ctx->types->push({.kind = RIRTypeKind::Bool});
    out_id = analyser->builder.buildBinOp((RIROpcode)inst->binop.opcode,
                                          lhs->id, rhs->id, result);
    break;
  }
  }

  analyser->addResolvedInst(inst->id,
                            {.kind = UIRResolvedKind::Inst, .inst = out_id});
}

void analyseUnary(UIRAnalyser *analyser, UIRValue *inst) {
  UIRValue *value_inst = analyser->ctx->getInst(inst->unaryop.value);
  analyse(analyser, value_inst);

  UIRResolved *child_resolved = analyser->getResolvedInst(inst->unaryop.value);
  checkResolved(child_resolved);

  // Comptime
  if (child_resolved->kind == UIRResolvedKind::Literal) {
    CTPoison<UIRLiteral> psn_lit = analyser->comptime_state.execute(inst);
    if (psn_lit.isNone()) {
      analyser->addResolvedInst(inst->id, {.kind = UIRResolvedKind::Poison});
      return;
    }
    UIRLiteral lit = psn_lit.get();

    if (lit.lit_type.isSome()) {
      RIRConstant rir_const =
          uirRawDataToRIRConstant(analyser->allocator, lit.data);
      RIRValueId out_id =
          analyser->builder.buildConstant(lit.lit_type.get(), rir_const);
      analyser->addResolvedInst(
          inst->id, {.kind = UIRResolvedKind::Inst, .inst = out_id});
    } else {
      analyser->addResolvedInst(
          inst->id, {.kind = UIRResolvedKind::Literal, .literal = lit});
    }
    return;
  }

  RIRValue *child = analyser->rir_ctx->getInst(child_resolved->inst);
  RIRType *child_primitive = analyser->rir_ctx->getType(child->result);

  RIRValueId out_id;

  switch (inst->unaryop.opcode) {
  case UIROpcode::Minus: {
    if (child_primitive->kind != RIRTypeKind::Integer &&
        child_primitive->kind != RIRTypeKind::Float) {
      expect(false, value_inst->source_location, {
        _out << "Child must be of Integer, Float, or SIMD. Got `";
        printType(_out, analyser->ctx->types, child_primitive);
        _out << "`";
      });
    }

    RIRTypeId result = child->result;
    if (child_primitive->kind == RIRTypeKind::Integer &&
        !child_primitive->integer.is_signed) {
      RIRType ty = *child_primitive;
      ty.integer.is_signed = true;
      result = analyser->rir_ctx->types->push(ty);
    }

    out_id = analyser->builder.buildUnaryOp((RIROpcode)inst->binop.opcode,
                                            child->id, result);
    break;
  }
  case UIROpcode::LogicalNot: {
    expect(child_primitive->kind == RIRTypeKind::Bool,
           value_inst->source_location, {
             _out << "Child must be Bool. Got `";
             printType(_out, analyser->ctx->types, child_primitive);
             _out << "`";
           });
    out_id = analyser->builder.buildUnaryOp((RIROpcode)inst->binop.opcode,
                                            child->id, child->result);
    break;
  }
  case UIROpcode::BitwiseNot: {
    expect(child_primitive->kind == RIRTypeKind::Integer,
           value_inst->source_location, {
             _out << "Child must be Integer. Got `";
             printType(_out, analyser->ctx->types, child_primitive);
             _out << "`";
           });

    out_id = analyser->builder.buildUnaryOp((RIROpcode)inst->binop.opcode,
                                            child->id, child->result);
    break;
  }
  }

  analyser->addResolvedInst(inst->id,
                            {.kind = UIRResolvedKind::Inst, .inst = out_id});
}
