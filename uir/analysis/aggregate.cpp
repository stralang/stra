#include "../literal.hpp"
#include "../uir.hpp"
#include "define.hpp"
#include "log.hpp"
#include "rir/rir.hpp"
#include "uir/analysis/analysis.hpp"
#include <cassert>

Option<size_t> getFieldIndex(UIRValue *_struct, String name) {
  for (size_t i = 0; i < _struct->_struct.fields.len; i++) {
    UIRStruct::Field *field = _struct->_struct.fields.ptr + i;
    if (field->name.compare(name)) {
      return i;
    }
  }

  return {};
}

void analyseAggregate(UIRAnalyser *analyser, UIRValue *inst) {
  assert(inst->kind == UIRValueKind::Aggregate);

  // Get Type
  UIRValue *type_inst = analyser->ctx->getInst(inst->aggregate.type);
  analyse(analyser, type_inst);

  UIRResolved *type_resolved = analyser->getResolvedInst(inst->aggregate.type);
  checkResolved(type_resolved);
  assert(type_resolved->kind == UIRResolvedKind::Literal);
  expect(type_resolved->literal.data.kind == UIRRawDataKind::TypeId,
         type_inst->source_location,
         { _out << "Initializer type must be typeid"; });

  RIRTypeId aggregate_type_id = type_resolved->literal.data._typeid;
  RIRType *aggregate_type = analyser->rir_ctx->getType(aggregate_type_id);

  // Initial checks
  UIRValue *struct_inst = nullptr;
  if (inst->aggregate.names.ptr == nullptr) {
    expect(aggregate_type->kind == RIRTypeKind::Slice,
           type_inst->source_location,
           { _out << "Cannot list initialize non-slice"; });
  } else {
    expect(aggregate_type->kind == RIRTypeKind::Struct,
           type_inst->source_location,
           { _out << "Cannot name initialize non-struct"; });
    struct_inst = analyser->type_extras.get(aggregate_type_id)->creator;
  }

  // Analyse Aggregate
  Slice<RIRValueId> out_values = {
      .ptr = (RIRValueId *)analyser->allocator->alloc(
          sizeof(RIRValueId) * inst->aggregate.values.len),
      .len = inst->aggregate.values.len,
  };

  for (size_t i = 0; i < inst->aggregate.values.len; i++) {
    // Get Field Index and Type
    size_t index = i;
    RIRTypeId expected_type;
    if (inst->aggregate.names.ptr != nullptr) {
      String name = inst->aggregate.names.ptr[i];
      index = getFieldIndex(struct_inst, name).get();
      expected_type = aggregate_type->_struct.fields.ptr[index];
    } else {
      expected_type = aggregate_type->slice.child;
    }

    // Get Value
    UIRValue *value_inst =
        analyser->ctx->getInst(inst->aggregate.values.ptr[i]);
    analyse(analyser, value_inst);

    UIRResolved *value_resolved = analyser->getResolvedInst(value_inst->id);
    checkResolved(value_resolved);
    RIRValueId out_id =
        getInstFromResolved(analyser, value_resolved, expected_type);

    // Compare types
    RIRValue *out_inst = analyser->rir_ctx->getInst(out_id);
    RIRType *out_type = analyser->rir_ctx->getType(out_inst->result);
    expect(out_type->compare(analyser->rir_ctx->types, expected_type),
           value_inst->source_location,
           { _out << "Initializer value doesn't match element type"; });

    // Set value
    out_values[index] = out_id;
  }

  // TODO: include struct defaults when those are added

  RIRValueId out_id =
      analyser->builder.buildAggregate(aggregate_type_id, out_values);
  analyser->addResolvedInst(inst->id,
                            {.kind = UIRResolvedKind::Inst, .inst = out_id});
}
