#include "comptime.hpp"
#include "../analysis/define.hpp"
#include "../literal.hpp"
#include "../uir.hpp"
#include "common/debug.hpp"
#include "containers.hpp"
#include "define.hpp"
#include "rir/constant.hpp"
#include "rir/type.hpp"
#include "uir/analysis/analysis.hpp"
#include "uir/comptime/log.hpp"
#include <cstdlib>
#include <iostream>

UIRRawData convertRIRConstant(RIRConstant constant) {
  UIRRawData data_out;
  switch (constant.kind) {
  case RIRConstantKind::Null: {
    data_out.kind = UIRRawDataKind::Null;
  }
  case RIRConstantKind::Bool: {
    data_out.kind = UIRRawDataKind::Bool;
    data_out._bool = constant._bool;
    break;
  }
  case RIRConstantKind::Integer: {
    data_out.kind = UIRRawDataKind::Int;
    data_out._int = constant.integer;
    break;
  }
  case RIRConstantKind::Float: {
    data_out.kind = UIRRawDataKind::Float;
    data_out._float = constant._float;
    break;
  }
  }
  return data_out;
}

ComptimeResult execute(UIRComptime *state, UIRValue *inst) {
  ComptimeStackFrame *frame = state->currentStack();

  switch (inst->kind) {
  case UIRValueKind::LocalVariable: {
    // Don't allocate another field
    size_t *ptr_idx = frame->lookup.get(inst->id);
    if (ptr_idx != nullptr) {
      return ComptimeResult::Ok;
    }

    // Get Type
    CTPoison<UIRLiteral> psn_ty_lit =
        state->getValue(frame, inst->local_variable.type);
    if (psn_ty_lit.isNone()) {
      return ComptimeResult::Error;
    }
    UIRLiteral ty_lit = psn_ty_lit.get();

    // Confirm `ty_lit` is of `UIRLiteralKind::TypeId`
    if (ty_lit.data.kind != UIRRawDataKind::TypeId) {
      UIRValue *type_inst = state->ctx->getInst(inst->local_variable.type);
      fmtError(type_inst->source_location,
               { _out << "Variable type must be of typeid"; });
      return ComptimeResult::Error;
    }

    // Allocate value
    UIRLiteral *value_lit = frame->add({});
    value_lit->lit_type = ty_lit.data._typeid;

    if (inst->local_variable.initial.isSome()) {
      CTPoison<UIRLiteral> psn_lit =
          state->getValue(frame, inst->local_variable.initial.get());
      if (psn_lit.isNone()) {
        return ComptimeResult::Error;
      }
      UIRLiteral lit = psn_lit.get();
      value_lit->data = lit.data;

      // Check initial type against type
      if (lit.lit_type.isSome() && ty_lit.data._typeid != lit.lit_type.get()) {
        UIRValue *initial_inst =
            state->ctx->getInst(inst->local_variable.initial.get());
        fmtError(initial_inst->source_location,
                 { _out << "Cannot assign non-matching types"; });
        return ComptimeResult::Error;
      }
    } else {
      RIRType *real_type =
          state->analyser->rir_ctx->getType(ty_lit.data._typeid);
      switch (real_type->kind) {
      case RIRTypeKind::Bool: {
        value_lit->data.kind = UIRRawDataKind::Bool;
        value_lit->data._bool = false;
        break;
      }
      case RIRTypeKind::Integer: {
        value_lit->data.kind = UIRRawDataKind::Int;
        value_lit->data._int = 0;
        break;
      }
      case RIRTypeKind::Float: {
        value_lit->data.kind = UIRRawDataKind::Float;
        value_lit->data._float = 0.0;
        break;
      }
      case RIRTypeKind::Pointer: {
        value_lit->data.kind = UIRRawDataKind::Null;
        break;
      }
      case RIRTypeKind::Slice: {
        value_lit->data.kind = UIRRawDataKind::Null;
        break;
      }
      }
      // TODO: Default
    }

    // Create pointer
    UIRLiteral *lit_out = frame->add(inst->id);
    lit_out->lit_type = state->analyser->rir_ctx->types->push({
        .kind = RIRTypeKind::Pointer,
        .pointer = {ty_lit.data._typeid, inst->local_variable.is_const},
    });
    lit_out->data.kind = UIRRawDataKind::Pointer;
    lit_out->data.ptr = {.kind = UIRPlaceKind::Raw, .data = &value_lit->data};
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Load: {
    CTPoison<UIRLiteral> psn_ptr = state->getValue(frame, inst->load.ptr);
    if (psn_ptr.isNone()) {
      return ComptimeResult::Error;
    }
    UIRLiteral ptr = psn_ptr.get();

    if (ptr.data.kind != UIRRawDataKind::Pointer) {
      fmtError(inst->source_location,
               { _out << "Pointer must be of pointer type"; });
      return ComptimeResult::Error;
    }

    // Create result
    UIRLiteral *lit_out = frame->add(inst->id);
    if (ptr.lit_type.isSome()) {
      RIRType *real_type =
          state->analyser->rir_ctx->getType(ptr.lit_type.get());
      lit_out->lit_type = real_type->pointer.child;
    }

    if (ptr.data.ptr.kind == UIRPlaceKind::Inst) {
      RIRValue *rir_inst = state->analyser->rir_ctx->getInst(ptr.data.ptr.inst);
      if (rir_inst->global_variable.constant.isNone()) {
        fmtError(inst->source_location, {
          _out << "!UIR Internal! global variable initial is not a constant";
        });
        return ComptimeResult::Error;
      }

      lit_out->data =
          convertRIRConstant(rir_inst->global_variable.constant.get());
    } else if (ptr.data.ptr.kind == UIRPlaceKind::Raw) {
      lit_out->data = *ptr.data.ptr.data;
    }
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Store: {
    CTPoison<UIRLiteral> psn_ptr = state->getValue(frame, inst->store.ptr);
    CTPoison<UIRLiteral> psn_value = state->getValue(frame, inst->store.value);
    if (psn_ptr.isNone() || psn_value.isNone()) {
      return ComptimeResult::Error;
    }
    UIRLiteral ptr = psn_ptr.get();
    UIRLiteral value = psn_value.get();

    if (ptr.lit_type.isSome()) {
      RIRType *ptr_type = state->analyser->rir_ctx->getType(ptr.lit_type.get());

      if (ptr_type->pointer.const_pointee) {
        fmtError(inst->source_location,
                 { _out << "Cannot assign to constant"; });
        return ComptimeResult::Error;
      }
    }

    // TODO: Compare types

    if (ptr.data.ptr.kind != UIRPlaceKind::Raw) {
      fmtError(inst->source_location,
               { _out << "Pointer must be compile-time known"; });
      return ComptimeResult::Error;
    }

    *ptr.data.ptr.data = value.data;
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Arg: {
    CTPoison<UIRLiteral> psn_ty_lit = state->getValue(frame, inst->arg.type);
    if (psn_ty_lit.isNone()) {
      return ComptimeResult::Error;
    }
    UIRLiteral ty_lit = psn_ty_lit.get();
    // TODO: Confirm `ty_lit` is of `UIRLiteralKind::TypeId`
    // TODO: Compare types

    UIRLiteral *arg_value = frame->values.get(frame->arg_count);
    frame->arg_count += 1;

    UIRLiteral *lit_out = frame->add(inst->id);
    lit_out->lit_type = state->analyser->rir_ctx->types->push({
        .kind = RIRTypeKind::Pointer,
        .pointer = {ty_lit.data._typeid, inst->arg.is_const},
    });
    lit_out->data.kind = UIRRawDataKind::Pointer;
    lit_out->data.ptr = {
        .kind = UIRPlaceKind::Raw,
        .data = &arg_value->data,
    };
    return ComptimeResult::Ok;
  }
  case UIRValueKind::RetType: {
    CTPoison<UIRLiteral> psn_ty_lit =
        state->getValue(frame, inst->ret_type.return_type);
    if (psn_ty_lit.isNone()) {
      return ComptimeResult::Error;
    }
    UIRLiteral ty_lit = psn_ty_lit.get();
    frame->ret_type = ty_lit.data._typeid;

    // TODO: Early return if this call's result is already cached
    return ComptimeResult::Ok;
  }
  case UIRValueKind::BinOp: {
    CTPoison<UIRLiteral> psn_result = executeBinary(state, frame, inst);
    if (psn_result.isNone()) {
      return ComptimeResult::Error;
    }
    *(frame->add(inst->id)) = psn_result.get();
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Call: {
    state->pushStack();

    // Get Function
    UIRValue *function = nullptr;
    UIRValue *callee_inst = state->ctx->getInst(inst->call.callee);
    if (callee_inst->kind == UIRValueKind::Function) {
      function = callee_inst;
    } else {
      CTPoison<UIRLiteral> psn_fn = state->getValue(frame, inst->call.callee);
      if (psn_fn.isNone()) {
        return ComptimeResult::Error;
      }
      UIRLiteral fn = psn_fn.get();

      if (fn.data.kind != UIRRawDataKind::Function) {
        fmtError(inst->source_location,
                 { _out << "Callee must be a function"; });
      }

      function = state->ctx->getInst(fn.data.function);
    }

    // Inject Arguments
    for (size_t i = 0; i < inst->call.arguments.len; i++) {
      UIRValueId arg = inst->call.arguments.ptr[i];
      CTPoison<UIRLiteral> psn_value = state->getValue(frame, arg);
      if (psn_value.isNone()) {
        return ComptimeResult::Error;
      }
      UIRLiteral value = psn_value.get();

      state->currentStack()->inject(value);
    }

    if (!function->function.undefined) {
      executeProgram(state, function->function.blocks.get(0));
    } else {
      executeBuiltinCall(state, inst, function);
    }

    UIRLiteral result = **state->currentStack()->values.back();
    state->popStack();

    *(frame->add(inst->id)) = result;
    return ComptimeResult::Ok;
  }
  case UIRValueKind::LookupPtr: {
    CTPoison<Option<UIRLiteral>> psn_opt_lit =
        executeLookupPtr(state, frame, inst);
    if (psn_opt_lit.isNone()) {
      return ComptimeResult::Error;
    }

    Option<UIRLiteral> opt_lit = psn_opt_lit.get();
    if (opt_lit.isNone()) {
      fmtError(inst->source_location, {
        _out << "Couldn't find member of name \"" << inst->lookup.member
             << "\"";
      });
      return ComptimeResult::Error;
    }

    *(frame->add(inst->id)) = opt_lit.get();
    return ComptimeResult::Ok;
  }
  case UIRValueKind::LookupValue: {
    CTPoison<Option<UIRLiteral>> psn_opt_lit =
        executeLookupValue(state, frame, inst);
    if (psn_opt_lit.isNone()) {
      return ComptimeResult::Error;
    }

    Option<UIRLiteral> opt_lit = psn_opt_lit.get();
    if (opt_lit.isNone()) {
      fmtError(inst->source_location, {
        _out << "Couldn't find member of name \"" << inst->lookup.member
             << "\"";
      });
      return ComptimeResult::Error;
    }

    *(frame->add(inst->id)) = opt_lit.get();
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Return: {
    UIRLiteral result;
    if (inst->ret.value.isSome()) {
      CTPoison<UIRLiteral> psn_result =
          state->getValue(frame, inst->ret.value.get());
      if (psn_result.isNone()) {
        return ComptimeResult::Error;
      }

      result = psn_result.get();
    } else {
      result.lit_type =
          state->analyser->rir_ctx->types->push({.kind = RIRTypeKind::Void});
      result.data.kind = UIRRawDataKind::Void;
    }

    if (frame->ret_type.isSome()) {
      // TODO: Compare result type to `frame->ret_type`
    }

    *(frame->add(inst->id)) = result;
    return ComptimeResult::Ok;
  }

  case UIRValueKind::Comptime: {
    state->pushStack(frame);
    executeProgram(state, inst->comptime.blocks.get(0));

    UIRLiteral result = **state->currentStack()->values.back();
    state->popStack();

    *(frame->add(inst->id)) = result;
    return ComptimeResult::Ok;
  }
  case UIRValueKind::TypeOf: {
    UIRLiteral *lit_out = frame->add(inst->id);
    lit_out->data.kind = UIRRawDataKind::TypeId;

    UIRLiteral infer_from;
    UIRResolved *resolved_inst =
        state->analyser->getResolvedInst(inst->_typeof);
    if (resolved_inst == nullptr) {
      CTPoison<UIRLiteral> psn_comptime_result =
          state->getValue(frame, inst->_typeof);
      if (psn_comptime_result.isNone()) {
        return ComptimeResult::Error;
      }

      infer_from = psn_comptime_result.get();
    } else if (resolved_inst->kind == UIRResolvedKind::Inst) {
      // Get type from instruction
      RIRValue *rir_inst =
          state->analyser->rir_ctx->getInst(resolved_inst->inst);
      lit_out->data._typeid = rir_inst->result;
      return ComptimeResult::Ok;
    } else if (resolved_inst->kind == UIRResolvedKind::Literal) {
      // Get type from literal
      infer_from = resolved_inst->literal;
    } else {
      return ComptimeResult::Error;
    }

    // Get or guess type
    if (infer_from.lit_type.isSome()) {
      lit_out->data._typeid = infer_from.lit_type.get();
    } else {
      // Guess type from data
      switch (infer_from.data.kind) {
      case UIRRawDataKind::Void: {
        lit_out->data._typeid =
            state->ctx->types->push({.kind = RIRTypeKind::Void});
        break;
      }
      case UIRRawDataKind::Bool: {
        lit_out->data._typeid =
            state->ctx->types->push({.kind = RIRTypeKind::Bool});
        break;
      }
      case UIRRawDataKind::Int: {
        lit_out->data._typeid = state->ctx->types->push(
            {.kind = RIRTypeKind::Integer, .integer = {true, 32}});
        break;
      }
      case UIRRawDataKind::Float: {
        lit_out->data._typeid = state->ctx->types->push(
            {.kind = RIRTypeKind::Float, .float_bits = 32});
        break;
      }
      case UIRRawDataKind::TypeId: {
        lit_out->data._typeid =
            state->ctx->types->push({.kind = RIRTypeKind::TypeId});
        break;
      }
      case UIRRawDataKind::Pointer:
      case UIRRawDataKind::Slice:
      case UIRRawDataKind::Function:
      case UIRRawDataKind::Namespace: {
        fmtError(inst->source_location, { _out << "Cannot guess type"; });
        return ComptimeResult::Error;
      }
      }
    }
    return ComptimeResult::Ok;
  }

  case UIRValueKind::GlobalVariable: {
    CTPoison<UIRLiteral> psn_result = state->getValue(nullptr, inst->id);
    if (psn_result.isNone()) {
      return ComptimeResult::Error;
    }

    *(frame->add(inst->id)) = psn_result.get();
    return ComptimeResult::Ok;
  }

  case UIRValueKind::Literal: {
    *(frame->add(inst->id)) = inst->literal;
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Function: {
    assert(0 && "Cannot execute function instruction in comptime");
    break;
  }
  case UIRValueKind::Pointer: {
    CTPoison<UIRLiteral> psn_lit =
        state->getValue(frame, inst->pointer.pointee);
    if (psn_lit.isNone()) {
      return ComptimeResult::Error;
    }
    UIRLiteral lit = psn_lit.get();

    UIRLiteral *lit_out = frame->add(inst->id);
    lit_out->data.kind = UIRRawDataKind::TypeId;
    lit_out->data._typeid = state->analyser->rir_ctx->types->push({
        .kind = RIRTypeKind::Pointer,
        .pointer = {lit.data._typeid, inst->pointer.const_pointee},
    });
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Struct: {
    RIRType raw_type = {
        .kind = RIRTypeKind::Struct,
        // TODO: Readd constant types
    };
    RIRTypeId struct_type_id = state->analyser->rir_ctx->types->push(raw_type);
    computeStructType(state, inst, struct_type_id);
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Enum: {
    RIRTypeId enum_type_id =
        state->analyser->rir_ctx->types->push({.kind = RIRTypeKind::Enum});
    computeEnumType(state, inst, enum_type_id);
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Union: {
    RIRType raw_type = {
        .kind = RIRTypeKind::Union,
        // TODO: Readd constant types
    };
    RIRTypeId union_type_id = state->analyser->rir_ctx->types->push(raw_type);
    computeUnionType(state, inst, union_type_id);
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Namespace: {
    UIRLiteral *lit_out = frame->add(inst->id);
    lit_out->data = {.kind = UIRRawDataKind::Namespace,
                     ._namespace = inst->_namespace.definitions};
    return ComptimeResult::Ok;
  }
  case UIRValueKind::Slice: {
    RIRType raw_type = {.kind =
                            RIRTypeKind::Slice}; // TODO: Readd constant types

    CTPoison<UIRLiteral> psn_element =
        state->getValue(frame, inst->slice.element);
    if (psn_element.isNone()) {
      return ComptimeResult::Error;
    }
    UIRLiteral element = psn_element.get();
    if (element.data.kind != UIRRawDataKind::TypeId) {
      fmtError(inst->source_location,
               { _out << "Slice element type must be of TypeId"; });
      return ComptimeResult::Error;
    }

    raw_type.slice.child = element.data._typeid;

    if (inst->slice.is_pointer) {
      raw_type.slice.length = -1;
    } else if (inst->slice.length.isSome()) {
      CTPoison<UIRLiteral> psn_length =
          state->getValue(frame, inst->slice.length.get());
      if (psn_length.isNone()) {
        return ComptimeResult::Error;
      }
      UIRLiteral length = psn_length.get();

      if (length.data.kind != UIRRawDataKind::Int) {
        fmtError(inst->source_location,
                 { _out << "Slice length must be of `usize`"; });
        return ComptimeResult::Error;
      }

      if (length.lit_type.isSome()) {
        RIRType *length_type =
            state->analyser->rir_ctx->getType(length.lit_type.get());

        if (length_type->integer.bits != -1 || length_type->integer.is_signed) {
          fmtError(inst->source_location,
                   { _out << "Slice length must be of `usize`"; });
          return ComptimeResult::Error;
        }
      }

      raw_type.slice.length = length.data._int;
    } else {
      raw_type.slice.length = 0;
    }

    UIRLiteral *lit_out = frame->add(inst->id);
    lit_out->data = {.kind = UIRRawDataKind::TypeId,
                     ._typeid =
                         state->analyser->rir_ctx->types->push(raw_type)};
    return ComptimeResult::Ok;
  }
  }

  fmtError(inst->source_location, {
    _out << "Unknown instruction `" << std::hex << (uint16_t)inst->kind
         << "` hit during compile-time execution";
  });
  return ComptimeResult::Error;
}

ComptimeResult executeProgram(UIRComptime *state, UIRBlockId entrypoint_id) {
  UIRBlock *entrypoint = state->ctx->getBlock(entrypoint_id);
  ComptimeStackFrame *frame = state->currentStack();
  ArrayList<UIRValueId> *program = &entrypoint->instructions;
  size_t pc = 0;
  while (pc < program->length) {
    UIRValue *inst = state->ctx->getInst(program->getUnchecked(pc));
    pc += 1;

    // Branch
    if (inst->kind == UIRValueKind::Branch) {
      pc = 0;
      program = &state->ctx->getBlock(inst->br)->instructions;
      continue;
    } else if (inst->kind == UIRValueKind::CondBranch) {
      pc = 0;

      CTPoison<UIRLiteral> opt_cond =
          state->getValue(frame, inst->condbr.condition);
      if (opt_cond.isNone()) { // Handle Poisoned
        return ComptimeResult::Error;
      }
      UIRLiteral cond = opt_cond.get();

      if (cond.data.kind != UIRRawDataKind::Bool) {
        fmtError(inst->source_location,
                 { _out << "Condition was not boolean"; });
        return ComptimeResult::Error;
      }

      if (cond.data._bool) {
        program = &state->ctx->getBlock(inst->condbr.then)->instructions;
      } else {
        program = &state->ctx->getBlock(inst->condbr._else)->instructions;
      }
      continue;
    }

    // Execute instruction
    ComptimeResult result = execute(state, inst);
    if (result != ComptimeResult::Ok) {
      return result;
    }
  }

  return ComptimeResult::Ok;
}

CTPoison<UIRLiteral **> executeGetReturn(UIRComptime *state, UIRValue *inst) {
  ComptimeResult result = execute(state, inst);
  if (result == ComptimeResult::Error) {
    return {};
  }

  return state->currentStack()->values.back();
}

CTPoison<UIRLiteral> UIRComptime::execute(UIRValue *inst) {
  this->pushStack();
  Option<UIRLiteral **> opt_result = executeGetReturn(this, inst);
  if (opt_result.isNone()) {
    this->popStack();
    return {};
  }

  UIRLiteral result = **opt_result.get();

  this->popStack();
  return result;
}

void UIRComptime::init(Allocator *allocator, DynamicArena *arena) {
  this->allocator = allocator;
  this->call_stack.init(allocator, 8);
  this->arena = arena;
}
void UIRComptime::deinit() { this->call_stack.deinit(); }

void UIRComptime::pushStack(Option<ComptimeStackFrame *> parent) {
  ComptimeStackFrame frame;
  frame.lookup.init(this->allocator, 32);
  frame.values.init(this->allocator, 32);
  frame.arena.init(this->allocator, 1024 * 1024);
  frame.parent = parent;
  this->call_stack.push(frame);
}

void UIRComptime::popStack() {
  ComptimeStackFrame frame = this->call_stack.pop();
  frame.lookup.deinit();
  frame.values.deinit();
  frame.arena.deinit();
}

ComptimeStackFrame *UIRComptime::currentStack() {
  return this->call_stack.back();
}

CTPoison<UIRLiteral> UIRComptime::getValue(ComptimeStackFrame *frame,
                                           UIRValueId from) {
  size_t *opt_idx = frame->lookup.get(from);
  if (opt_idx != nullptr) {
    return *frame->values.getUnchecked(*opt_idx);
  } else if (frame->parent.isSome()) {
    return this->getValue(frame->parent.get(), from);
  }

  // Get Instruction
  UIRValue *from_inst = this->ctx->getInst(from);
  if (from_inst->kind == UIRValueKind::Function) {
    return UIRLiteral{
        .data = {.kind = UIRRawDataKind::Function, .function = from}};
  } else if (from_inst->kind == UIRValueKind::Namespace) {
    return UIRLiteral{
        .data = {.kind = UIRRawDataKind::Namespace,
                 ._namespace = from_inst->_namespace.definitions}};
  }

  // Get Resolved data
  UIRResolved *resolved_value = this->analyser->getResolvedInst(from);
  if (resolved_value == nullptr) {
    analyse(this->analyser, from_inst);
    resolved_value = this->analyser->getResolvedInst(from);
  }

  // Cycle and Posion assertion
  // FIXME: This needs to be handled better
  assert(resolved_value->kind != UIRResolvedKind::Pending &&
         resolved_value->kind != UIRResolvedKind::Poison);

  if (resolved_value->kind == UIRResolvedKind::Literal) {
    return resolved_value->literal;
  } else if (from_inst->kind == UIRValueKind::GlobalVariable) {
    UIRValueId constant = from_inst->global_variable.constant.get();
    if (resolved_value == nullptr) {
      analyseGlobal(this->analyser, from_inst);
      resolved_value = this->analyser->getResolvedInst(constant);
    }

    RIRTypeId type_id;
    if (resolved_value->kind == UIRResolvedKind::Inst) {
      type_id = this->analyser->rir_ctx->getInst(resolved_value->inst)->result;
    } else if (resolved_value->kind == UIRResolvedKind::Literal) {
      type_id = resolved_value->literal.lit_type.get();
    }

    RIRTypeId real_vtype = type_id;
    RIRTypeId ptr_type = this->analyser->rir_ctx->types->push({
        .kind = RIRTypeKind::Pointer,
        .pointer = {real_vtype, true},
    });

    // Return Pointer to constant
    UIRLiteral lit_out = {.lit_type = ptr_type};
    lit_out.data.kind = UIRRawDataKind::Pointer;

    if (resolved_value->kind == UIRResolvedKind::Inst) {
      lit_out.data.ptr = {.kind = UIRPlaceKind::Inst,
                          .inst = resolved_value->inst};
    } else {
      lit_out.data.ptr = {.kind = UIRPlaceKind::Raw,
                          .data = &resolved_value->literal.data};
    }

    return lit_out;
  }

  this->logger->error(str("Failed to get comptime value"),
                      from_inst->source_location);
  this->analyser->error_count += 1;
  return {};
}
