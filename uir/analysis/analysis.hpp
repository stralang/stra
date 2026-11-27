#pragma once

#include "../comptime/comptime.hpp"
#include "../uir.hpp"
#include "allocator.hpp"
#include "containers.hpp"
#include "rir/builder.hpp"
#include "rir/rir.hpp"
#include "rir/type.hpp"
#include "uir/environment.hpp"
#include "uir/literal.hpp"

enum class UIRResolvedKind {
  Pending,
  Poison,
  Inst,
  Literal,
};

struct UIRResolved {
  UIRResolvedKind kind;
  union {
    RIRValueId inst;
    UIRLiteral literal;
  };
};

struct UIRExtraTypeInfo {
  uint32_t instance_id;
  UIRValue *creator; // the creator instruction, this is used to find methods
  Slice<UIRLiteral> constants; // Struct defaults, Enum members, etc
};

struct UIRFunctionInfo {
  uint32_t instance_id;
  UIRValueId creator;
  RIRValueId rir;
  ArrayList<RIRTypeId> parameter_types;
};

struct UIRInstance {
  uint32_t id;
  uint32_t parent;
  HashMap<UIRValueId, UIRResolved> resolved_mapping;
  HashMap<UIRBlockId, RIRBlockId> resolved_block_mapping;
};

struct UIRAnalyser {
  // UIR
  UIRContext *ctx;
  UIRComptime comptime_state;

  // RIR
  RIRContext *rir_ctx;
  RIRBuilder builder;

  // State
  HashMap<RIRTypeId, UIRExtraTypeInfo> type_extras;
  HashMap<UIRValueId, String> mangled_name_cache;
  ArrayList<UIRInstance> instances;

  ArrayList<UIRFunctionInfo> function_stack;
  uint32_t current_instance;

  // Misc
  Environment *environment;
  DynamicArena arena;
  Allocator *allocator;

  size_t error_count = 0;
  size_t warning_count = 0;
  void (*error_func)(SrcLoc srcloc, String msg);
  void (*warning_func)(SrcLoc srcloc, String msg);

  void init(Allocator *allocator);
  RIRContext *analyse();
  void deinit();

  UIRResolved *getResolvedInst(UIRValueId inst);
  RIRBlockId *getRIRBlock(UIRBlockId block);
  void addResolvedInst(UIRValueId inst, UIRResolved resolved);
  void mapRIRBlock(UIRBlockId uir, RIRBlockId rir);

  uint32_t createInstance();
};
