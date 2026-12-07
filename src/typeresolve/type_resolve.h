
#ifndef KLEPCOMPILER_TYPE_RESOLVE_H
#define KLEPCOMPILER_TYPE_RESOLVE_H

#include "compiler.h"
#include "passes/inference_check_types.h"

typedef struct {
    size_t index;
    TC_index_record_kind kind;
} TC_incomplete;

init_prefixed_full_list_type(TC_incomplete)

const CompilationModule* find_module_by_id(const CompilationModule_LIST* restrict modules, ModulePathId id);

TC_typeid resolve_tc_type(
    const IR_typeuse* restrict type,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
);

TC_typeid resolve_tc_type_no_layout(
    const IR_typeuse* restrict type,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
);

// SizeAlign path_size_align_for_materialized_type(
//     const TC_typeid* restrict type,
//     const TC_TypeTable* restrict nct,
//
//     // size_t_LIST* restrict in_progress_structs,
//     // size_t_LIST* restrict in_progress_enums,
//     TC_layout_dependency_LIST* restrict in_progress,
//
//     const TargetInfo* restrict target_info,
//     const SourceInfo* restrict source_info
// );



#endif //KLEPCOMPILER_TYPE_RESOLVE_H
