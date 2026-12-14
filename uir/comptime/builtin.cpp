#include "../analysis/analysis.hpp"
#include "define.hpp"
#include "log.hpp"
#include "uir/comptime/comptime.hpp"
#include "uir/environment.hpp"
#include "uir/literal.hpp"
#include "uir/uir.hpp"
#include <cmath>

ComptimeResult executeBuiltinCall(UIRComptime *state, UIRValue *call_inst,
                                  UIRValue *func_inst) {
  String name = func_inst->name;
  if (func_inst->function.attributes.builtin.isInline()) {
    name = func_inst->function.attributes.builtin.get();
  } else if (func_inst->function.attributes.link_name.isInline()) {
    name = func_inst->function.attributes.link_name.get();
  }

  ComptimeStackFrame *frame = state->currentStack();
  if (name.compare("sizeof")) {
    if (frame->values.length != 1) {
      fmtError(call_inst->source_location,
               { _out << "`sizeof` builtin expects 1 argument"; });
      return ComptimeResult::Error;
    }

    // Get Arguments
    UIRLiteral *lit = *frame->values.back();
    if (lit->data.kind != UIRRawDataKind::TypeId) {
      fmtError(call_inst->source_location, {
        _out << "`sizeof` builtin expects argument 1 to be `typeid`";
      });
      return ComptimeResult::Error;
    }

    // Get Size of Type
    RIRType *ty = state->ctx->getType(lit->data._typeid);
    size_t size_bits = ty->sizeBits(state->ctx->types,
                                    state->analyser->environment->pointer_size);
    int64_t size = std::ceil((double)size_bits / 8.0);

    // Finish
    frame->inject({.data = {.kind = UIRRawDataKind::Int, ._int = size}});
  } else if (name.compare("alignof")) {
    if (frame->values.length != 1) {
      fmtError(call_inst->source_location,
               { _out << "`alignof` builtin expects 1 argument"; });
      return ComptimeResult::Error;
    }

    // Get Arguments
    UIRLiteral *lit = *frame->values.back();
    if (lit->data.kind != UIRRawDataKind::TypeId) {
      fmtError(call_inst->source_location, {
        _out << "`alignof` builtin expects argument 1 to be `typeid`";
      });
      return ComptimeResult::Error;
    }

    // Get Alignment of Type
    RIRType *ty = state->ctx->getType(lit->data._typeid);
    size_t align_bits = ty->alignBits(
        state->ctx->types, state->analyser->environment->pointer_size);
    int64_t align = std::ceil((double)align_bits / 8.0);

    // Finish
    frame->inject({.data = {.kind = UIRRawDataKind::Int, ._int = align}});
  } else if (name.compare("linkLibrary")) {
    if (frame->values.length != 2) {
      fmtError(call_inst->source_location,
               { _out << "`linkLibrary` builtin expects 2 arguments"; });
      return ComptimeResult::Error;
    }

    // Get Arguments
    UIRLiteral *name_arg =
        *frame->values.getPtrUnchecked(frame->values.length - 2);
    UIRLiteral *scope_arg =
        *frame->values.getPtrUnchecked(frame->values.length - 1);
    if (name_arg->data.kind != UIRRawDataKind::Slice) {
      fmtError(call_inst->source_location, {
        _out << "`linkLibrary` builtin expects argument 1 to be a Slice";
      });
      return ComptimeResult::Error;
    }
    if (scope_arg->data.kind != UIRRawDataKind::Int) {
      fmtError(call_inst->source_location, {
        _out << "`linkLibrary` builtin expects argument 2 to be an Integer";
      });
      return ComptimeResult::Error;
    }

    // Values to String
    String out_name = {
        .ptr = state->allocator->alloc(name_arg->data.values.len),
        .len = name_arg->data.values.len,
    };
    for (size_t i = 0; i < name_arg->data.values.len; i++) {
      UIRRawData data = name_arg->data.values[i];
      assert(data.kind == UIRRawDataKind::Int);
      out_name.ptr[i] = data._int;
    }

    // Finish
    state->analyser->environment->link_libraries.push({
        .name = out_name,
        .scope = (LibraryScope)scope_arg->data._int,
    });
    frame->inject({.data = {.kind = UIRRawDataKind::Void}});
  } else if (name.compare("linkDirectory")) {
    if (frame->values.length != 1) {
      fmtError(call_inst->source_location,
               { _out << "`linkDirectory` builtin expects 1 argument"; });
      return ComptimeResult::Error;
    }

    // Get Arguments
    UIRLiteral *path_arg =
        *frame->values.getPtrUnchecked(frame->values.length - 1);
    if (path_arg->data.kind != UIRRawDataKind::Slice) {
      fmtError(call_inst->source_location, {
        _out << "`linkDirectory` builtin expects argument 1 to be a Slice";
      });
      return ComptimeResult::Error;
    }

    // Values to String
    String out_path = {
        .ptr = state->allocator->alloc(path_arg->data.values.len),
        .len = path_arg->data.values.len,
    };
    for (size_t i = 0; i < path_arg->data.values.len; i++) {
      UIRRawData data = path_arg->data.values[i];
      assert(data.kind == UIRRawDataKind::Int);
      out_path.ptr[i] = data._int;
    }

    // Finish
    state->analyser->environment->link_directories.push(out_path);
    frame->inject({.data = {.kind = UIRRawDataKind::Void}});
  } else if (name.compare("linkerScript")) {
    if (frame->values.length != 1) {
      fmtError(call_inst->source_location,
               { _out << "`linkerScript` builtin expects 1 argument"; });
      return ComptimeResult::Error;
    }

    // Get Arguments
    UIRLiteral *path_arg =
        *frame->values.getPtrUnchecked(frame->values.length - 1);
    if (path_arg->data.kind != UIRRawDataKind::Slice) {
      fmtError(call_inst->source_location, {
        _out << "`linkerScript` builtin expects argument 1 to be a Slice";
      });
      return ComptimeResult::Error;
    }

    // Values to String
    String out_path = {
        .ptr = state->allocator->alloc(path_arg->data.values.len),
        .len = path_arg->data.values.len,
    };
    for (size_t i = 0; i < path_arg->data.values.len; i++) {
      UIRRawData data = path_arg->data.values[i];
      assert(data.kind == UIRRawDataKind::Int);
      out_path.ptr[i] = data._int;
    }

    // Finish
    state->analyser->environment->linker_scripts.push(out_path);
    frame->inject({.data = {.kind = UIRRawDataKind::Void}});
  } else if (name.compare("linkerFlags")) {
    if (frame->values.length != 1) {
      fmtError(call_inst->source_location,
               { _out << "`linkerFlags` builtin expects 1 argument"; });
      return ComptimeResult::Error;
    }

    // Get Arguments
    UIRLiteral *flags_arg =
        *frame->values.getPtrUnchecked(frame->values.length - 1);
    if (flags_arg->data.kind != UIRRawDataKind::Slice) {
      fmtError(call_inst->source_location, {
        _out << "`linkerScript` builtin expects argument 1 to be a Slice";
      });
      return ComptimeResult::Error;
    }

    // Values to String
    String out_flags = {
        .ptr = state->allocator->alloc(flags_arg->data.values.len),
        .len = flags_arg->data.values.len,
    };
    for (size_t i = 0; i < flags_arg->data.values.len; i++) {
      UIRRawData data = flags_arg->data.values[i];
      assert(data.kind == UIRRawDataKind::Int);
      out_flags.ptr[i] = data._int;
    }

    // Finish
    state->analyser->environment->linker_flags.push(out_flags);
    frame->inject({.data = {.kind = UIRRawDataKind::Void}});
  }

  return ComptimeResult::Ok;
}
