#ifndef KLEPCOMPILER_RESOLVE_H
#define KLEPCOMPILER_RESOLVE_H
#include "ir.h"
#include "passes/inference_check_types.h"


typedef enum {
    OVERLOAD_MATCH_INCOMPATIBLE = 0,
    OVERLOAD_MATCH_EXACT = 1,
    OVERLOAD_MATCH_WIDENING = 2,
    OVERLOAD_MATCH_CONST_NARROW = 3,
    OVERLOAD_MATCH_GENERIC_STRUCTURED = 4,
    OVERLOAD_MATCH_AUTO_REF = 5,
    OVERLOAD_MATCH_AUTO_DEREF = 6,
    OVERLOAD_MATCH_AUTO_DEREF_CONVERT = 7,
    OVERLOAD_MATCH_GENERIC_BARE = 8
} OverloadMatchRank;

typedef enum {
    OVERLOAD_RESULT_NO_MATCH,
    OVERLOAD_RESULT_SUCCESS,
    OVERLOAD_RESULT_AMBIGUOUS,
    OVERLOAD_RESULT_ARITY_MISMATCH,
    OVERLOAD_RESULT_UNDEFINED_FUNCTION
} OverloadResolutionStatus;

typedef struct {
    const IR_func* fn;
    size_t fn_index;
    OverloadMatchRank* arg_ranks; // array of ranks per argument
    size_t total_penalty;
    bool is_viable;
} OverloadCandidate;

init_prefixed_full_list_type(OverloadCandidate)

typedef struct {
    OverloadResolutionStatus status;
    const IR_func* resolved_fn;
    size_t resolved_fn_idx;
    size_t best_penalty;
    OverloadCandidate* candidates;
    size_t candidates_count;
    const IR_generic_function** generic_candidates;
    size_t generic_candidates_count;
} OverloadResolutionResult;


bool cmp_IR_typeuse(const IR_typeuse* restrict a, const IR_typeuse* restrict b);

SV mangle_function_name(
    const SpannedIdentifier* restrict fn_name,
    ModulePathId module_id,
    size_t overload_nth
);


void free_overload_resolution_result(const OverloadResolutionResult* restrict result);

SV format_call_arg_types(
    const IR_temporal_LIST* restrict raw_args,
    const TC_Entry_LIST* restrict temporals_map,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const TC_TypeTable* restrict nct
);

SV format_concrete_func_signature(
    const IR_func* restrict fn,
    const khash_t(sv_u64_map)* restrict identifier_map
);

SV format_generic_func_signature(
    const IR_generic_function* restrict gf,
    const khash_t(sv_u64_map)* restrict identifier_map
);

OverloadResolutionResult resolve_function_overload(
    IR_path fn_path,
    const IR_temporal_LIST* restrict raw_args,
    IR_temporal raw_return_v,
    const TC_Entry_LIST* restrict temporals_map,
    const IR_func_LIST* restrict functions,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const TC_Value_LIST* restrict temporals_map_values,
    ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
);





#endif //KLEPCOMPILER_RESOLVE_H
