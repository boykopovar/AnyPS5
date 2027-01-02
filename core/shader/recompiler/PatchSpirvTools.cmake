get_target_property(spirvToolsSourceDir SPIRV-Tools-opt SOURCE_DIR)
set(spirvToolsRedundancySource "${spirvToolsSourceDir}/redundancy_elimination.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${spirvToolsRedundancySource}")
file(READ "${spirvToolsRedundancySource}" spirvToolsRedundancy)

set(spirvToolsLocalRedundancySource "${spirvToolsSourceDir}/local_redundancy_elimination.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${spirvToolsLocalRedundancySource}")
file(READ "${spirvToolsLocalRedundancySource}" spirvToolsLocalRedundancy)
set(spirvToolsExpectedElimination [=[
  auto func = [this, &vnTable, &modified, value_to_ids](Instruction* inst) {
    if (inst->result_id() == 0) {
      return;
    }

    uint32_t value = vnTable.GetValueNumber(inst);

    if (value == 0) {
      return;
    }

    auto candidate = value_to_ids->insert({value, inst->result_id()});
    if (!candidate.second) {
      context()->KillNamesAndDecorates(inst);
      context()->ReplaceAllUsesWith(inst->result_id(), candidate.first->second);
      context()->KillInst(inst);
      modified = true;
    }
  };
  block->ForEachInst(func);
]=])
string(FIND "${spirvToolsLocalRedundancy}" "${spirvToolsExpectedElimination}" spirvToolsEliminationPosition)
if(spirvToolsEliminationPosition EQUAL -1)
    message(FATAL_ERROR "SPIRV-Tools value elimination has changed; review the local traversal fix")
endif()

set(spirvToolsOldTraversal [=[
  struct State {
    DominatorTreeNode* node;
    std::map<uint32_t, uint32_t> value_to_id_map;
  };
  std::vector<State> todo;
  todo.push_back({bb, std::map<uint32_t, uint32_t>()});
  bool modified = false;
  for (size_t next_node = 0; next_node < todo.size(); next_node++) {
    modified |= EliminateRedundanciesInBB(todo[next_node].node->bb_, vnTable,
                                          &todo[next_node].value_to_id_map);
    const auto& children = todo[next_node].node->children_;
    for (size_t child_index = 0; child_index < children.size(); ++child_index) {
      if (child_index + 1 == children.size()) {
        todo.push_back({children[child_index],
                        std::move(todo[next_node].value_to_id_map)});
      } else {
        todo.push_back(
            {children[child_index], todo[next_node].value_to_id_map});
      }
    }
    todo[next_node].value_to_id_map.clear();
  }
]=])
set(spirvToolsNewTraversal [=[
  struct State {
    DominatorTreeNode* node;
    size_t next_child;
    size_t added_begin;
    bool entered;
  };
  std::map<uint32_t, uint32_t> value_to_id_map;
  std::vector<uint32_t> added_values;
  std::vector<State> todo;
  todo.push_back({bb, 0, 0, false});
  bool modified = false;
  while (!todo.empty()) {
    auto& state = todo.back();
    if (!state.entered) {
      state.entered = true;
      state.node->bb_->ForEachInst([&](Instruction* inst) {
        if (inst->result_id() == 0) return;
        const uint32_t value = vnTable.GetValueNumber(inst);
        if (value == 0) return;
        auto candidate = value_to_id_map.insert({value, inst->result_id()});
        if (candidate.second) {
          added_values.push_back(value);
        } else {
          context()->KillNamesAndDecorates(inst);
          context()->ReplaceAllUsesWith(inst->result_id(), candidate.first->second);
          context()->KillInst(inst);
          modified = true;
        }
      });
    }
    const auto& children = state.node->children_;
    if (state.next_child != children.size()) {
      auto* child = children[state.next_child++];
      todo.push_back({child, 0, added_values.size(), false});
      continue;
    }
    while (added_values.size() != state.added_begin) {
      value_to_id_map.erase(added_values.back());
      added_values.pop_back();
    }
    todo.pop_back();
  }
]=])
string(FIND "${spirvToolsRedundancy}" "${spirvToolsOldTraversal}" spirvToolsTraversalPosition)
if(spirvToolsTraversalPosition EQUAL -1)
    message(FATAL_ERROR "SPIRV-Tools redundancy traversal has changed; review the local memory fix")
endif()
string(REPLACE "${spirvToolsOldTraversal}" "${spirvToolsNewTraversal}" spirvToolsRedundancy "${spirvToolsRedundancy}")

set(spirvToolsPatchedDir "${CMAKE_BINARY_DIR}/3rdparty/SPIRV-Tools/patched")
set(spirvToolsPatchedSource "${spirvToolsPatchedDir}/redundancy_elimination.cpp")
file(MAKE_DIRECTORY "${spirvToolsPatchedDir}")
file(CONFIGURE OUTPUT "${spirvToolsPatchedSource}" CONTENT "${spirvToolsRedundancy}" @ONLY)

set(spirvToolsFoldingSource "${spirvToolsSourceDir}/folding_rules.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${spirvToolsFoldingSource}")
file(READ "${spirvToolsFoldingSource}" spirvToolsFolding)
set(spirvToolsOldAndShift [=[
FoldingRule RedundantAndShift() {
  return [](IRContext* context, Instruction* inst,
            const std::vector<const analysis::Constant*>& constants) {
    assert(inst->opcode() == spv::Op::OpBitwiseAnd && "Wrong opcode.");
    const analysis::Type* type =
        context->get_type_mgr()->GetType(inst->type_id());
    uint32_t width = ElementWidth(type);
    if ((width != 32) && (width != 64)) return false;

    analysis::ConstantManager* const_mgr = context->get_constant_mgr();
    const analysis::Constant* const_input1 = ConstInput(constants);
    if (!const_input1) return false;
    Instruction* other_inst = NonConstInput(context, constants[0], inst);

    spv::Op other_op = other_inst->opcode();
    if (other_op == spv::Op::OpShiftLeftLogical ||
        other_op == spv::Op::OpShiftRightLogical) {
      std::vector<const analysis::Constant*> other_constants =
          const_mgr->GetOperandConstants(other_inst);

      // Only valid  if const is on the right
      if (other_constants[0]) {
        return false;
      }
      const analysis::Constant* const_input2 = other_constants[1];
      if (!const_input2) return false;

      bool can_convert_to_zero = true;
      ForEachIntegerConstantPair(
          const_mgr, const_input1, const_input2,
          [&can_convert_to_zero, other_op](auto lhs, auto rhs) {
            if (other_op == spv::Op::OpShiftRightLogical) {
              can_convert_to_zero = can_convert_to_zero && (lhs << rhs) == 0;
            } else {
              can_convert_to_zero = can_convert_to_zero && (lhs >> rhs) == 0;
            }
          });

      if (can_convert_to_zero) {
        auto zero_id = context->get_constant_mgr()->GetNullConstId(type);
        inst->SetOpcode(spv::Op::OpCopyObject);
        inst->SetInOperands({{SPV_OPERAND_TYPE_ID, {zero_id}}});
        return true;
      }
    }
    return false;
  };
}
]=])
set(spirvToolsNewAndShift [=[
FoldingRule RedundantAndShift() {
  return [](IRContext* context, Instruction* inst,
            const std::vector<const analysis::Constant*>& constants) {
    assert(inst->opcode() == spv::Op::OpBitwiseAnd && "Wrong opcode.");
    const analysis::Type* type =
        context->get_type_mgr()->GetType(inst->type_id());
    uint32_t width = ElementWidth(type);
    if (width != 8 && width != 16 && width != 32 && width != 64) return false;
    const uint64_t width_mask =
        (width == 64) ? ~0ull : ((1ull << width) - 1ull);

    analysis::ConstantManager* const_mgr = context->get_constant_mgr();
    const analysis::Constant* const_input1 = ConstInput(constants);
    if (!const_input1) return false;
    Instruction* other_inst = NonConstInput(context, constants[0], inst);

    spv::Op other_op = other_inst->opcode();
    if (other_op != spv::Op::OpShiftLeftLogical &&
        other_op != spv::Op::OpShiftRightLogical) {
      return false;
    }

    std::vector<const analysis::Constant*> other_constants =
        const_mgr->GetOperandConstants(other_inst);

    if (other_constants[0]) return false;
    const analysis::Constant* const_input2 = other_constants[1];
    if (!const_input2) return false;

    auto get_value_u64 =
        [](const analysis::Constant* c) -> std::optional<uint64_t> {
      if (!c) return std::nullopt;
      const analysis::Integer* int_t = c->type()->AsInteger();
      if (!int_t) return std::nullopt;
      return c->GetZeroExtendedValue();
    };

    auto can_fold_component =
        [&](const analysis::Constant* mask_const,
            const analysis::Constant* shift_const) -> std::optional<bool> {
      auto lhs = get_value_u64(mask_const);
      auto rhs = get_value_u64(shift_const);
      if (!lhs || !rhs) return std::nullopt;
      if (*rhs >= width) return false;
      uint64_t lhs_masked = *lhs & width_mask;
      if (other_op == spv::Op::OpShiftRightLogical) {
        return ((lhs_masked << *rhs) & width_mask) == 0;
      }
      return ((lhs_masked >> *rhs) & width_mask) == 0;
    };

    if (const analysis::Vector* mask_vec = type->AsVector()) {
      const analysis::Vector* shift_vec = const_input2->type()->AsVector();
      if (!shift_vec ||
          shift_vec->element_count() != mask_vec->element_count()) {
        return false;
      }
      const auto mask_components = const_input1->GetVectorComponents(const_mgr);
      const auto shift_components =
          const_input2->GetVectorComponents(const_mgr);
      for (uint32_t i = 0; i != mask_vec->element_count(); ++i) {
        auto result =
            can_fold_component(mask_components[i], shift_components[i]);
        if (!result || !*result) return false;
      }
    } else {
      if (const_input2->type()->AsVector()) return false;
      auto result = can_fold_component(const_input1, const_input2);
      if (!result || !*result) return false;
    }

    auto zero_id = context->get_constant_mgr()->GetNullConstId(type);
    inst->SetOpcode(spv::Op::OpCopyObject);
    inst->SetInOperands({{SPV_OPERAND_TYPE_ID, {zero_id}}});
    return true;
  };
}
]=])
set(spirvToolsFoldingInclude "#include \"ir_builder.h\"")
foreach(expected IN ITEMS "${spirvToolsOldAndShift}" "${spirvToolsFoldingInclude}")
    string(FIND "${spirvToolsFolding}" "${expected}" spirvToolsFoldingPosition)
    if(spirvToolsFoldingPosition EQUAL -1)
        message(FATAL_ERROR "SPIRV-Tools and-shift folding has changed; review the local shift width fix")
    endif()
endforeach()
string(REPLACE "${spirvToolsOldAndShift}" "${spirvToolsNewAndShift}" spirvToolsFolding "${spirvToolsFolding}")
string(REPLACE "${spirvToolsFoldingInclude}" "#include <optional>\n\n#include \"source/opt/ir_builder.h\"" spirvToolsFolding "${spirvToolsFolding}")
set(spirvToolsPatchedFolding "${spirvToolsPatchedDir}/folding_rules.cpp")
file(CONFIGURE OUTPUT "${spirvToolsPatchedFolding}" CONTENT "${spirvToolsFolding}" @ONLY)

get_target_property(spirvToolsSources SPIRV-Tools-opt SOURCES)
set(spirvToolsPatchedSources)
set(spirvToolsReplacements 0)
foreach(source IN LISTS spirvToolsSources)
    get_filename_component(sourcePath "${source}" ABSOLUTE BASE_DIR "${spirvToolsSourceDir}")
    if(sourcePath STREQUAL spirvToolsRedundancySource)
        list(APPEND spirvToolsPatchedSources "${spirvToolsPatchedSource}")
        math(EXPR spirvToolsReplacements "${spirvToolsReplacements} + 1")
    elseif(sourcePath STREQUAL spirvToolsFoldingSource)
        list(APPEND spirvToolsPatchedSources "${spirvToolsPatchedFolding}")
        math(EXPR spirvToolsReplacements "${spirvToolsReplacements} + 1")
    else()
        list(APPEND spirvToolsPatchedSources "${source}")
    endif()
endforeach()
if(NOT spirvToolsReplacements EQUAL 2)
    message(FATAL_ERROR "SPIRV-Tools optimizer sources have changed; review the local memory and shift width fixes")
endif()
set_property(TARGET SPIRV-Tools-opt PROPERTY SOURCES "${spirvToolsPatchedSources}")

set(spirvToolsDceSource "${spirvToolsSourceDir}/aggressive_dead_code_elim_pass.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${spirvToolsDceSource}")
file(READ "${spirvToolsDceSource}" spirvToolsDce)
set(spirvToolsOldLiveInitialization [=[
Pass::Status AggressiveDCEPass::InitializeModuleScopeLiveInstructions() {
]=])
set(spirvToolsNewLiveInitialization [=[
Pass::Status AggressiveDCEPass::InitializeModuleScopeLiveInstructions() {
  if (preserve_interface_) {
    for (auto& inst : get_module()->types_values()) {
      if (inst.opcode() == spv::Op::OpVariable &&
          inst.GetSingleWordInOperand(0u) ==
              static_cast<uint32_t>(spv::StorageClass::PushConstant)) {
        AddToWorklist(&inst);
      }
    }
  }
]=])
string(FIND "${spirvToolsDce}" "${spirvToolsOldLiveInitialization}" spirvToolsLiveInitializationPosition)
if(spirvToolsLiveInitializationPosition EQUAL -1)
    message(FATAL_ERROR "SPIRV-Tools DCE initialization has changed; review push constant interface preservation")
endif()
string(REPLACE "${spirvToolsOldLiveInitialization}" "${spirvToolsNewLiveInitialization}" spirvToolsDce "${spirvToolsDce}")
set(spirvToolsPatchedDce "${spirvToolsPatchedDir}/aggressive_dead_code_elim_pass.cpp")
file(CONFIGURE OUTPUT "${spirvToolsPatchedDce}" CONTENT "${spirvToolsDce}" @ONLY)
get_target_property(spirvToolsSources SPIRV-Tools-opt SOURCES)
set(spirvToolsPatchedSources)
set(spirvToolsReplacements 0)
foreach(source IN LISTS spirvToolsSources)
    get_filename_component(sourcePath "${source}" ABSOLUTE BASE_DIR "${spirvToolsSourceDir}")
    if(sourcePath STREQUAL spirvToolsDceSource)
        list(APPEND spirvToolsPatchedSources "${spirvToolsPatchedDce}")
        math(EXPR spirvToolsReplacements "${spirvToolsReplacements} + 1")
    else()
        list(APPEND spirvToolsPatchedSources "${source}")
    endif()
endforeach()
if(NOT spirvToolsReplacements EQUAL 1)
    message(FATAL_ERROR "SPIRV-Tools optimizer sources have changed; review push constant interface preservation")
endif()
set_property(TARGET SPIRV-Tools-opt PROPERTY SOURCES "${spirvToolsPatchedSources}")

get_target_property(spirvToolsValidatorSourceDir SPIRV-Tools-static SOURCE_DIR)
set(spirvToolsValidatorSource "${spirvToolsValidatorSourceDir}/val/validate_id.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${spirvToolsValidatorSource}")
file(READ "${spirvToolsValidatorSource}" spirvToolsValidator)
string(FIND "${spirvToolsValidator}" "#include <unordered_set>" spirvToolsValidatorInclude)
if(spirvToolsValidatorInclude EQUAL -1)
    message(FATAL_ERROR "SPIRV-Tools validator includes have changed; review the local lifetime fix")
endif()
string(REPLACE "#include <unordered_set>" "#include <algorithm>\n#include <iterator>\n#include <unordered_set>" spirvToolsValidator "${spirvToolsValidator}")
foreach(table IN ITEMS allow deny)
    set(oldDeclaration "static std::unordered_set<spv::Op> instruction_${table}_set{")
    set(newDeclaration "static constexpr spv::Op instruction_${table}_set[]{")
    set(oldLookup "instruction_${table}_set.count(opcode)")
    set(newLookup "(std::find(std::begin(instruction_${table}_set),\n                    std::end(instruction_${table}_set), opcode) !=\n          std::end(instruction_${table}_set))")
    string(FIND "${spirvToolsValidator}" "${oldDeclaration}" declarationPosition)
    string(FIND "${spirvToolsValidator}" "${oldLookup}" lookupPosition)
    if(declarationPosition EQUAL -1 OR lookupPosition EQUAL -1)
        message(FATAL_ERROR "SPIRV-Tools validator type-operand tables have changed; review the local lifetime fix")
    endif()
    string(REPLACE "${oldDeclaration}" "${newDeclaration}" spirvToolsValidator "${spirvToolsValidator}")
    string(REPLACE "${oldLookup}" "${newLookup}" spirvToolsValidator "${spirvToolsValidator}")
endforeach()
set(spirvToolsPatchedValidator "${spirvToolsPatchedDir}/validate_id.cpp")
file(CONFIGURE OUTPUT "${spirvToolsPatchedValidator}" CONTENT "${spirvToolsValidator}" @ONLY)
foreach(validatorTarget IN ITEMS SPIRV-Tools-static SPIRV-Tools-shared)
    if(NOT TARGET ${validatorTarget})
        continue()
    endif()
    get_target_property(validatorSources ${validatorTarget} SOURCES)
    set(patchedValidatorSources)
    set(validatorReplacements 0)
    foreach(source IN LISTS validatorSources)
        get_filename_component(sourcePath "${source}" ABSOLUTE BASE_DIR "${spirvToolsValidatorSourceDir}")
        if(sourcePath STREQUAL spirvToolsValidatorSource)
            list(APPEND patchedValidatorSources "${spirvToolsPatchedValidator}")
            math(EXPR validatorReplacements "${validatorReplacements} + 1")
        else()
            list(APPEND patchedValidatorSources "${source}")
        endif()
    endforeach()
    if(NOT validatorReplacements EQUAL 1)
        message(FATAL_ERROR "SPIRV-Tools validator sources have changed; review the local lifetime fix")
    endif()
    set_property(TARGET ${validatorTarget} PROPERTY SOURCES "${patchedValidatorSources}")
endforeach()

set(spirvToolsBinarySource "${spirvToolsValidatorSourceDir}/binary.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${spirvToolsBinarySource}")
file(READ "${spirvToolsBinarySource}" spirvToolsBinary)
set(spirvToolsExpectedOperandInitialization [=[
  parsed_operand.number_kind = SPV_NUMBER_NONE;
  parsed_operand.number_bit_width = 0;
  parsed_operand.fp_encoding = SPV_FP_ENCODING_UNKNOWN;
]=])
string(FIND "${spirvToolsBinary}" "${spirvToolsExpectedOperandInitialization}" spirvToolsOperandInitializationPosition)
if(spirvToolsOperandInitializationPosition EQUAL -1)
    message(FATAL_ERROR "SPIRV-Tools operand initialization has changed; review the upstream parser fix")
endif()
