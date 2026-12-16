#include "../uir.hpp"
#include "define.hpp"
#include "log.hpp"
#include "rir/constant.hpp"
#include "rir/debug.hpp"
#include "rir/rir.hpp"
#include "rir/type.hpp"
#include "uir/analysis/analysis.hpp"
#include "uir/attributes.hpp"
#include "uir/literal.hpp"

String getLinkName(UIRAnalyser *analyser, UIRValue *inst) {
  // Get attributes
  UIRAttributes *attributes = nullptr;
  switch (inst->kind) {
  case UIRValueKind::GlobalVariable: {
    attributes = &inst->global_variable.attributes;
    break;
  }
  case UIRValueKind::Function: {
    attributes = &inst->function.attributes;
    break;
  }
  case UIRValueKind::Struct: {
    attributes = &inst->_struct.attributes;
    break;
  }
  case UIRValueKind::Enum: {
    attributes = &inst->_enum.attributes;
    break;
  }
  case UIRValueKind::Union: {
    attributes = &inst->_union.attributes;
    break;
  }
  case UIRValueKind::Namespace: {
    attributes = &inst->_namespace.attributes;
    break;
  }
  }

  // Get Link Name
  String link_name;
  if (attributes == nullptr || attributes->link_name.isAbsent()) {
    // Get mangled name
    String parent_mangled_name;
    if (inst->parent.isSome()) {
      String *cached = analyser->mangled_name_cache.get(inst->parent.get());
      if (cached != nullptr) {
        parent_mangled_name = *cached;
      } else {
        UIRValue *parent = analyser->ctx->getInst(inst->parent.get());
        parent_mangled_name = getLinkName(analyser, parent);
      }
    } else if (inst->name.compare("main")) {
      return inst->name;
    } else {
      parent_mangled_name =
          analyser->ctx->modules.getPtr(inst->id.module)->mangling_name;
    }

    std::string len_str = std::to_string(inst->name.len);
    String mangled_name = {
        .ptr = analyser->allocator->alloc(parent_mangled_name.len +
                                          len_str.size() + inst->name.len),
        .len = parent_mangled_name.len + len_str.size() + inst->name.len,
    };

    memcpy(mangled_name.ptr, parent_mangled_name.ptr, parent_mangled_name.len);
    memcpy(mangled_name.ptr + parent_mangled_name.len, len_str.data(),
           len_str.size());
    memcpy(mangled_name.ptr + parent_mangled_name.len + len_str.size(),
           inst->name.ptr, inst->name.len);

    link_name = mangled_name;
  } else if (attributes->link_name.isStub()) {
    link_name = inst->name;
  } else if (attributes->link_name.isInline()) {
    link_name = attributes->link_name.get();
  }

  // Cache and return
  analyser->mangled_name_cache.insert(inst->id, link_name);
  return link_name;
}

void analyseGlobal(UIRAnalyser *analyser, UIRValue *inst) {
  assert(inst->kind == UIRValueKind::GlobalVariable);
  String link_name = getLinkName(analyser, inst);

  // Type
  Option<RIRTypeId> typeId = {};
  if (inst->global_variable.type.isSome()) {
    // Get Type
    UIRValue *type_inst =
        analyser->ctx->getInst(inst->global_variable.type.get());
    CTPoison<UIRLiteral> psn_type_literal =
        analyser->comptime_state.execute(type_inst);
    if (psn_type_literal.isNone()) {
      analyser->addResolvedInst(inst->id, {.kind = UIRResolvedKind::Poison});
      return;
    }
    UIRLiteral type_literal = psn_type_literal.get();
    typeId.setSome(type_literal.data._typeid);

    expect(type_literal.data.kind == UIRRawDataKind::TypeId,
           type_inst->source_location,
           { _out << "Field type must be a typeid"; });
  }

  // Analyse Constant
  if (inst->global_variable.constant.isSome()) {
    expect(inst->global_variable.attributes.builtin.isAbsent(),
           inst->source_location,
           { _out << "Builtin global variable must be undefined"; });

    // Get Initial
    UIRValue *const_inst =
        analyser->ctx->getInst(inst->global_variable.constant.get());
    CTPoison<UIRLiteral> psn_const_literal =
        analyser->comptime_state.execute(const_inst);
    if (psn_const_literal.isNone()) {
      analyser->addResolvedInst(inst->id, {.kind = UIRResolvedKind::Poison});
      return;
    }
    UIRLiteral const_literal = psn_const_literal.get();

    analyser->addResolvedInst(const_inst->id, {.kind = UIRResolvedKind::Literal,
                                               .literal = const_literal});

    if (const_literal.data.kind == UIRRawDataKind::TypeId) {
      // Generate Virtual Variable
      UIRResolved *const_resolved = analyser->getResolvedInst(const_inst->id);
      checkResolved(const_resolved);
      const_resolved->literal.lit_type =
          analyser->rir_ctx->types->push({.kind = RIRTypeKind::TypeId});

      // Create Pointer
      RIRTypeId ptr_type = analyser->rir_ctx->types->push({
          .kind = RIRTypeKind::Pointer,
          .pointer = {const_resolved->literal.lit_type.get(),
                      inst->global_variable.is_const},
      });
      UIRLiteral out_lit = {.data = {.kind = UIRRawDataKind::Pointer},
                            .lit_type = ptr_type};
      out_lit.data.ptr = {.kind = UIRPlaceKind::Raw,
                          .data = &const_resolved->literal.data};

      // Create mapping
      analyser->addResolvedInst(
          inst->id, {.kind = UIRResolvedKind::Literal, .literal = out_lit});
    } else {
      // Generate Real Variable
      RIRType *type = nullptr;
      if (const_literal.lit_type.isSome()) {
        type = analyser->rir_ctx->getType(const_literal.lit_type.get());
      } else if (typeId.isSome()) {
        type = analyser->rir_ctx->getType(typeId.get());
        expect(
            compareRawDataToType(analyser, const_literal.data.kind, type->id),
            const_inst->source_location,
            { _out << "Raw data kind doesn't match type kind"; });
      } else {
        expect(false, inst->source_location, {
          _out << "Global variable couldn't infer type from constant";
        });
      }

      if (typeId.isNone()) {
        typeId.setSome(const_literal.lit_type.get());
      } else {
        RIRType *expected_type = analyser->rir_ctx->getType(typeId.get());
        // TODO: Compile-time Cast
        // autoCast(analyser, const_inst, inst->result_type->child);
        expect(expected_type->compare(analyser->rir_ctx->types, type->id),
               const_inst->source_location, {
                 _out << "Field initial doesn't match type. Field Type: `";
                 printType(_out, analyser->ctx->types, expected_type);
                 _out << "` Initial Type: `";
                 printType(_out, analyser->ctx->types, type);
                 _out << "`\n";
               });
      }

      // Create Instruction
      RIRConstant constant =
          uirRawDataToRIRConstant(analyser->allocator, const_literal.data);
      RIRValueId out_id = analyser->builder.buildGlobalVariable(
          typeId.get(), constant, inst->global_variable.is_const, link_name);
      analyser->addResolvedInst(
          inst->id, {.kind = UIRResolvedKind::Inst, .inst = out_id});
    }
  } else if (!inst->global_variable.attributes.builtin.isAbsent()) {
    Option<UIRLiteral> opt_lit = getBuiltinGlobalValue(analyser, inst);
    expectSilent(opt_lit.isSome());

    UIRLiteral lit = opt_lit.get();
    UIRRawData *data =
        (UIRRawData *)analyser->allocator->alloc(sizeof(UIRRawData));
    *data = lit.data;

    UIRLiteral out = {
        .data = {.kind = UIRRawDataKind::Pointer,
                 .ptr = {.kind = UIRPlaceKind::Raw, .data = data}},
        .lit_type = analyser->ctx->types->push(
            {.kind = RIRTypeKind::Pointer, .pointer = {typeId.get(), true}}),
    };
    analyser->addResolvedInst(
        inst->id, {.kind = UIRResolvedKind::Literal, .literal = out});
  } else {
    RIRValueId out_id = analyser->builder.buildGlobalVariable(
        typeId.get(), {}, inst->global_variable.is_const, link_name);
    analyser->addResolvedInst(inst->id,
                              {.kind = UIRResolvedKind::Inst, .inst = out_id});
  }
}
