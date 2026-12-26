
#ifndef KLEPCOMPILER_VARIABLE_STORAGE_PROMOTION_H
#define KLEPCOMPILER_VARIABLE_STORAGE_PROMOTION_H

#include "passes/inference_check_types.h"

void variable_storage_promotion_pass(
    const IR_func fn,
    khash_t(sv_u64_map)* restrict identifier_map,
    const IR_func_LIST* restrict functions,
    const TC_Entry_LIST temporals,
    const TC_Value_LIST* restrict temporals_map_values,
    IR_temporal_LIST* restrict promote_to_stack_temps,
    const TC_FnCallCache* restrict call_cache,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
);



#endif //KLEPCOMPILER_VARIABLE_STORAGE_PROMOTION_H
