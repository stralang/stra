#pragma once

#include "../literal.hpp"
#include "../uir.hpp"
#include "allocator.hpp"
#include "common/logger.hpp"
#include "containers.hpp"
#include "optional.hpp"
#include "rir/type.hpp"

struct UIRAnalyser; // Forward Declaration
struct UIRComptime; // Forward Declaration

template <typename T> using CTPoison = Option<T>;

struct ComptimeStackFrame {
  HashMap<UIRValueId, size_t> lookup;
  ArrayList<UIRLiteral *> values;
  DynamicArena arena;
  Option<ComptimeStackFrame *> parent;

  Option<RIRTypeId> ret_type;
  size_t arg_count = 0;

  UIRLiteral *inject(UIRLiteral lit) {
    UIRLiteral *ptr = (UIRLiteral *)this->arena.alloc(sizeof(UIRLiteral));
    *ptr = lit;
    this->values.push(ptr);
    return ptr;
  }

  UIRLiteral *add(Option<UIRValueId> inst) {
    if (inst.isSome()) {
      // Second allocation check
      size_t *cache = this->lookup.get(inst.get());
      if (cache != nullptr) {
        return this->values.getUnchecked(*cache);
      }

      // Insert
      this->lookup.insert(inst.get(), this->values.length);
    }

    UIRLiteral *lit = (UIRLiteral *)this->arena.alloc(sizeof(UIRLiteral));
    memset(lit, 0, sizeof(UIRLiteral));
    this->values.push(lit);
    return lit;
  }
};

struct UIRComptime {
  ArrayList<ComptimeStackFrame> call_stack;

  DynamicArena *arena;
  Allocator *allocator;
  UIRAnalyser *analyser;
  Logger *logger;
  UIRContext *ctx;

  CTPoison<UIRLiteral> execute(UIRValue *inst);

  void init(Allocator *allocator, DynamicArena *arena);
  void deinit();

  void pushStack(Option<ComptimeStackFrame *> parent = nullptr);
  void popStack();
  ComptimeStackFrame *currentStack();

  CTPoison<UIRLiteral> getValue(ComptimeStackFrame *frame, UIRValueId from);
};
