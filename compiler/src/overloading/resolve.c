#include "resolve.h"

#include <inttypes.h>

#include "passes/type_utils.h"
#include "passes/typechecking/materialization.h"
#include "passes/typechecking/perf.h"
#include "typeresolve/type_resolve.h"


/// scheme:  FN__M{module_id}_O{overload_nth}__{name}
SV mangle_function_name(
    const SpannedIdentifier* restrict fn_name,
    const ModulePathId module_id,
    const size_t overload_nth
) {
    char* rs = malloc(sizeof(char)*1024);
    if (rs==NULL) INTERNAL_ERROR("NULL MALLOC")
    const int len = snprintf(rs, 1024, "FN__M%" PRIu64 "_O%zu__"SV_format"", module_id, overload_nth, SV_v_args(fn_name->span.sv));
    const char* rs2 = realloc(rs, sizeof(char)*(len+1));
    if (rs2==NULL) INTERNAL_ERROR("NULL MALLOC")
    return (SV){.start = rs2, .len = len};
}

bool cmp_IR_typeuse(const IR_typeuse* restrict a, const IR_typeuse* restrict b) {
    if (a->tt_ty != b->tt_ty) return false;
    switch (a->tt_ty) {
        case IR_TY_Void: return true;
        case IR_TY_Primitive: return a->info.primitive == b->info.primitive;
        case IR_TY_Named: {
            if (a->info.named.path.len != b->info.named.path.len) return false;
            for (size_t n = 0; n < a->info.named.path.len; n++) {
                if (a->info.named.path.array[n].identifier != b->info.named.path.array[n].identifier) return false;
            }
            return true;
        }
        case IR_TY_Ref:
        case IR_TY_MutRef: {
            return cmp_IR_typeuse(a->info.ref.contained, b->info.ref.contained);
        }
        case IR_TY_Box: {
            return cmp_IR_typeuse(a->info.box.contained, b->info.box.contained);
        }
        case IR_TY_List: {
            return cmp_IR_typeuse(a->info.list.contained, b->info.list.contained);
        }
        case IR_TY_Slice:
        case IR_TY_MutSlice: {
            return cmp_IR_typeuse(a->info.slice.contained, b->info.slice.contained);
        }
        case IR_TY_Array: {
            if (a->info.array.array_const_size != b->info.array.array_const_size) return false;
            return cmp_IR_typeuse(a->info.array.contained, b->info.array.contained);
        }
        case IR_TY_Generic: {
            if (a->info.generic.path.len != b->info.generic.path.len) return false;
            for (size_t n = 0; n < a->info.generic.path.len; n++) {
                if (a->info.generic.path.array[n].identifier != b->info.generic.path.array[n].identifier) return false;
            }

            if (a->info.generic.contained_len != b->info.generic.contained_len) return false;
            for (size_t n = 0; n < a->info.generic.contained_len; n++) {
                if (!cmp_IR_typeuse(&a->info.generic.contained[n], &b->info.generic.contained[n])) return false;
            }
            return true;
        }
    }
    UNREACHABLE()
}

static OverloadMatchRank score_argument_compatibility(
    const IR_temporal arg_temp,
    const TC_typeid* arg_t,
    const TC_typeid* param_t,
    const TC_Entry_LIST* temporals_map,
    const TC_Value_LIST* temporals_map_values,
    const TC_TypeTable* nct
) {
    if (is_type_eq(arg_t, param_t)) {
        return OVERLOAD_MATCH_EXACT;
    }
    // auto-deref
    bool did_deref = false;
    TC_typeid unwrapped_arg_t = *arg_t;
    while ((unwrapped_arg_t.ty == TC_TY_Ref || unwrapped_arg_t.ty == TC_TY_MutRef || unwrapped_arg_t.ty == TC_TY_Box) &&
           !is_type_eq(&unwrapped_arg_t, param_t)) {
        if ((param_t->ty == TC_TY_Ref || param_t->ty == TC_TY_MutRef) &&
            unwrapped_arg_t.ty == TC_TY_Box &&
            is_type_eq(unwrapped_arg_t.info.contained, param_t->info.contained)) {
            return OVERLOAD_MATCH_AUTO_REF;
        }
        if (unwrapped_arg_t.ty == TC_TY_MutRef &&
            param_t->ty == TC_TY_Ref &&
            is_type_eq(unwrapped_arg_t.info.contained, param_t->info.contained)) {
            return OVERLOAD_MATCH_WIDENING;
        }
        if (unwrapped_arg_t.ty == TC_TY_Ref &&
            param_t->ty == TC_TY_MutRef &&
            is_type_eq(unwrapped_arg_t.info.contained, param_t->info.contained)) {
            return OVERLOAD_MATCH_INCOMPATIBLE;
        }
        if (unwrapped_arg_t.ty == TC_TY_MutRef &&
            unwrapped_arg_t.info.contained->ty == TC_TY_List &&
            (param_t->ty == TC_TY_Slice || param_t->ty == TC_TY_MutSlice) &&
            is_type_eq(unwrapped_arg_t.info.contained->info.contained, param_t->info.contained)) {
            return did_deref ? OVERLOAD_MATCH_AUTO_DEREF_CONVERT : OVERLOAD_MATCH_WIDENING;
        }
        if (unwrapped_arg_t.ty == TC_TY_Ref &&
            unwrapped_arg_t.info.contained->ty == TC_TY_List &&
            param_t->ty == TC_TY_Slice &&
            is_type_eq(unwrapped_arg_t.info.contained->info.contained, param_t->info.contained)) {
            return did_deref ? OVERLOAD_MATCH_AUTO_DEREF_CONVERT : OVERLOAD_MATCH_WIDENING;
        }
        if (unwrapped_arg_t.ty == TC_TY_Ref &&
            param_t->ty == TC_TY_MutSlice) {
            return OVERLOAD_MATCH_INCOMPATIBLE;
        }
        unwrapped_arg_t = *unwrapped_arg_t.info.contained;
        did_deref = true;
    }
    if (is_type_eq(&unwrapped_arg_t, param_t)) {
        return did_deref ? OVERLOAD_MATCH_AUTO_DEREF : OVERLOAD_MATCH_EXACT;
    }
    // only exact match or auto-ref addressable values
    if (param_t->ty == TC_TY_Ref || param_t->ty == TC_TY_MutRef) {
        if (is_type_eq(param_t->info.contained, &unwrapped_arg_t) &&
            temporals_map->array[arg_temp.val].is_addressable) {
            return OVERLOAD_MATCH_AUTO_REF;
        }
        return OVERLOAD_MATCH_INCOMPATIBLE;
    }
    // widening and constant narrowing
    if (can_be_implicit_casted(&unwrapped_arg_t, param_t, nct)) {
        return did_deref ? OVERLOAD_MATCH_AUTO_DEREF_CONVERT : OVERLOAD_MATCH_WIDENING;
    }
    if (can_const_narrow(arg_temp.val, param_t, temporals_map, temporals_map_values)) {
        return did_deref ? OVERLOAD_MATCH_AUTO_DEREF_CONVERT : OVERLOAD_MATCH_CONST_NARROW;
    }
    return OVERLOAD_MATCH_INCOMPATIBLE;
}

static size_t rank_to_penalty(const OverloadMatchRank rank) {
    switch (rank) {
        case OVERLOAD_MATCH_EXACT: {
            return 0;
        }
        case OVERLOAD_MATCH_WIDENING: {
            return 1;
        }
        case OVERLOAD_MATCH_CONST_NARROW: {
            return 2;
        }
        case OVERLOAD_MATCH_GENERIC_STRUCTURED: {
            return 3;
        }
        case OVERLOAD_MATCH_AUTO_REF: {
            return 4;
        }
        case OVERLOAD_MATCH_AUTO_DEREF: {
            return 5;
        }
        case OVERLOAD_MATCH_AUTO_DEREF_CONVERT: {
            return 6;
        }
        case OVERLOAD_MATCH_GENERIC_BARE: {
            return 7;
        }
        case OVERLOAD_MATCH_INCOMPATIBLE: {
            return SIZE_MAX;
        }
    }
    UNREACHABLE()
}

/// returns true if for all n: rank_to_penalty(a->arg_ranks[n]) <= rank_to_penalty(b->arg_ranks[n])
/// AND
/// for at least one n: rank_to_penalty(a->arg_ranks[n]) < rank_to_penalty(b->arg_ranks[n]).
static bool candidate_dominates(const OverloadCandidate* restrict a, const OverloadCandidate* restrict b, const size_t num_args) {
    bool one_less = false;
    for (size_t n = 0; n < num_args; n++) {
        if (rank_to_penalty(a->arg_ranks[n]) > rank_to_penalty(b->arg_ranks[n])) {
            return false;
        }
        if (rank_to_penalty(a->arg_ranks[n]) < rank_to_penalty(b->arg_ranks[n])) {
            one_less = true;
        }
    }
    if (one_less) {
        return true;
    }
    return !a->fn->is_builtin && b->fn->is_builtin;
}


void free_overload_resolution_result(const OverloadResolutionResult* restrict result) {
    if (result->candidates_count > 0 && result->candidates != NULL) {
        for (size_t n = 0; n < result->candidates_count; n++) {
            free(result->candidates[n].arg_ranks);
        }
        free(result->candidates);
    }
    if (result->generic_candidates != NULL) {
        free(result->generic_candidates);
    }
}

typedef struct {
    char* data;
    size_t len;
    size_t cap;
} OverloadStrBuf;

static void osb_append(OverloadStrBuf* sb, const char* str, const size_t len) {
    if (len == 0) return;
    if (sb->len + len + 1 > sb->cap) {
        size_t new_cap = sb->cap == 0 ? 128 : sb->cap;
        while (new_cap < sb->len + len + 1) {
            new_cap *= 2;
        }
        char* new_data = realloc(sb->data, new_cap);
        if (new_data == NULL) INTERNAL_ERROR("NULL REALLOC")
        sb->data = new_data;
        sb->cap = new_cap;
    }
    memcpy(sb->data + sb->len, str, len);
    sb->len += len;
    sb->data[sb->len] = '\0';
}

static void osb_append_cstr(OverloadStrBuf* sb, const char* str) {
    osb_append(sb, str, strlen(str));
}

static void osb_append_sv(OverloadStrBuf* sb, const SV sv) {
    osb_append(sb, sv.start, sv.len);
}

static SV osb_finish(OverloadStrBuf* sb) {
    if (sb->data == NULL) {
        sb->data = malloc(1);
        if (sb->data == NULL) INTERNAL_ERROR("NULL MALLOC")
        sb->data[0] = '\0';
        sb->cap = 1;
    }
    return SV_from_str_len(sb->data, sb->len);
}

SV format_call_arg_types(
    const IR_temporal_LIST* restrict raw_args,
    const TC_Entry_LIST* restrict temporals_map,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const TC_TypeTable* restrict nct
) {
    OverloadStrBuf sb = {0};
    osb_append_cstr(&sb, "(");
    for (size_t i = 0; i < raw_args->len; i++) {
        if (i > 0) {
            osb_append_cstr(&sb, ", ");
        }
        const TC_Entry* entry = &temporals_map->array[raw_args->array[i].val];
        if (entry->known_temporal) {
            const SV ty_sv = format_TC_typeid(&entry->type, identifier_map, nct);
            osb_append_sv(&sb, ty_sv);
            free((void*)ty_sv.start);
        } else {
            osb_append_cstr(&sb, "<unknown>");
        }
    }
    osb_append_cstr(&sb, ")");
    return osb_finish(&sb);
}

static void append_func_params(
    OverloadStrBuf* sb,
    const IR_fn_arg_LIST* restrict args,
    const khash_t(sv_u64_map)* restrict identifier_map
) {
    osb_append_cstr(sb, "(");
    for (size_t i = 0; i < args->len; i++) {
        if (i > 0) {
            osb_append_cstr(sb, ", ");
        }
        if (args->array[i].is_bound) {
            osb_append_cstr(sb, "bound ");
        }
        const SV param_sv = format_IR_typeuse(&args->array[i].type, identifier_map);
        osb_append_sv(sb, param_sv);
        free((void*)param_sv.start);
        osb_append_cstr(sb, " ");
        osb_append_sv(sb, args->array[i].name.span.sv);
    }
    osb_append_cstr(sb, ")");
}

SV format_concrete_func_signature(
    const IR_func* restrict fn,
    const khash_t(sv_u64_map)* restrict identifier_map
) {
    OverloadStrBuf sb = {0};
    const SV ret_sv = format_IR_typeuse(&fn->fn_ret_t, identifier_map);
    osb_append_sv(&sb, ret_sv);
    free((void*)ret_sv.start);
    osb_append_cstr(&sb, " ");
    osb_append_sv(&sb, fn->fn_name.span.sv);
    append_func_params(&sb, &fn->args, identifier_map);
    return osb_finish(&sb);
}

SV format_generic_func_signature(
    const IR_generic_function* restrict gf,
    const khash_t(sv_u64_map)* restrict identifier_map
) {
    OverloadStrBuf sb = {0};
    osb_append_cstr(&sb, "generic ");
    const SV ret_sv = format_IR_typeuse(&gf->fn.fn_ret_t, identifier_map);
    osb_append_sv(&sb, ret_sv);
    free((void*)ret_sv.start);
    osb_append_cstr(&sb, " ");
    osb_append_sv(&sb, gf->fn.fn_name.span.sv);
    osb_append_cstr(&sb, "<");
    for (size_t i = 0; i < gf->generic_args.len; i++) {
        if (i > 0) {
            osb_append_cstr(&sb, ", ");
        }
        osb_append_sv(&sb, gf->generic_args.array[i].span.sv);
    }
    osb_append_cstr(&sb, ">");
    append_func_params(&sb, &gf->fn.args, identifier_map);
    return osb_finish(&sb);
}



init_prefixed_full_list_type(ModulePathId)

static void push_unique_module_id(ModulePathId_LIST* restrict list, const ModulePathId id) {
    for (size_t i = 0; i < list->len; i++) {
        if (list->array[i] == id) return;
    }
    ModulePathId_LIST_push(list, id);
}

static void resolve_candidate_function_modules(
    const IR_path fn_path,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules,
    ModulePathId_LIST* restrict out_modules
) {
    if (fn_path.len == 0 || modules == NULL) {
        return;
    }

    const CompilationModule* current_mod = find_module_by_id(modules, current_module_id);
    if (current_mod == NULL || !current_mod->parsed) {
        return;
    }

    if (fn_path.len == 1) {
        const Identifier target_id = fn_path.array[0].identifier;
        push_unique_module_id(out_modules, current_module_id);

        const IR_import_LIST* imports = &current_mod->parser.type_table.imports;
        for (size_t n = 0; n < imports->len; n++) {
            const IR_import* imp = &imports->array[n];
            if (imp->kind == IR_IMPORT_KIND__Selective) {
                for (size_t k = 0; k < imp->items.len; k++) {
                    if (imp->items.array[k].identifier == target_id) {
                        push_unique_module_id(out_modules, imp->resolved_module_id);
                        break;
                    }
                }
            } else if (imp->kind == IR_IMPORT_KIND__Wildcard) {
                push_unique_module_id(out_modules, imp->resolved_module_id);
            }
        }
        return;
    }

    const size_t prefix_len = fn_path.len - 1;
    const IR_import_LIST* imports = &current_mod->parser.type_table.imports;
    for (size_t n = 0; n < imports->len; n++) {
        const IR_import* imp = &imports->array[n];
        if (imp->kind != IR_IMPORT_KIND__Module) {
            continue;
        }
        if (imp->module_path.len != prefix_len) {
            continue;
        }
        bool path_matches = true;
        for (size_t k = 0; k < prefix_len; k++) {
            if (imp->module_path.array[k].identifier != fn_path.array[k].identifier) {
                path_matches = false;
                break;
            }
        }
        if (path_matches) {
            push_unique_module_id(out_modules, imp->resolved_module_id);
        }
    }
}

static bool module_id_in_list(const ModulePathId_LIST* restrict list, const ModulePathId id) {
    for (size_t i = 0; i < list->len; i++) {
        if (list->array[i] == id) return true;
    }
    return false;
}

OverloadResolutionResult resolve_function_overload_concreate(
    const IR_path fn_path,
    const IR_temporal_LIST* restrict raw_args,
    const TC_Entry_LIST* restrict temporals_map,
    const IR_func_LIST* restrict functions,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const TC_Value_LIST* restrict temporals_map_values,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
) {
    if (fn_path.len == 0) {
        return (OverloadResolutionResult) {
            .status = OVERLOAD_RESULT_NO_MATCH,
            .resolved_fn = NULL,
            .candidates = NULL,
            .candidates_count = 0
        };
    }
    const Identifier fn_name = fn_path.array[fn_path.len - 1].identifier;

    OverloadCandidate_LIST overload_candidates = OverloadCandidate_LIST_new();

    ModulePathId_LIST candidate_modules = ModulePathId_LIST_new();
    if (modules != NULL) {
        resolve_candidate_function_modules(fn_path, current_module_id, modules, &candidate_modules);
    }

    const size_t fn_count = (modules != NULL) ? nct->concrete_functions_len : functions->len;
    for (size_t idx = 0; idx < fn_count; idx++) {
        const IR_func* candidate = (modules != NULL) ? &nct->functions.array[idx] : &functions->array[idx];
        if (candidate->fn_name.identifier != fn_name) continue;

        ModulePathId cand_module_id = current_module_id;
        const SourceInfo* cand_source_info = source_info;
        if (candidate->is_builtin) {
            if (fn_path.len != 1) continue;
        } else if (modules != NULL) {
            cand_module_id = candidate->module_id;
            if (!module_id_in_list(&candidate_modules, cand_module_id)) continue;
            const CompilationModule* cand_mod = find_module_by_id(modules, cand_module_id);
            if (cand_mod == NULL || !cand_mod->parsed) continue;
            cand_source_info = &cand_mod->source_info;
        }

        if (candidate->args.len != raw_args->len) {
            OverloadCandidate_LIST_push(&overload_candidates, (OverloadCandidate) {
                .fn = candidate,
                .fn_index = idx,
                .arg_ranks = NULL,
                .total_penalty = SIZE_MAX,
                .is_viable = false
            });
            continue;
        }
        if (candidate->args.len == 0) {
            OverloadCandidate_LIST_push(&overload_candidates, (OverloadCandidate) {
                .fn = candidate,
                .fn_index = idx,
                .arg_ranks = NULL,
                .total_penalty = 0,
                .is_viable = true
            });
            continue;
        }

        OverloadMatchRank* mr = malloc(sizeof(OverloadMatchRank)*raw_args->len);
        bool is_viable = true;
        size_t total_penalty = 0;
        for (size_t a = 0; a < raw_args->len; a++) {
            const IR_temporal arg_temp = raw_args->array[a];
            const TC_typeid* arg_t = &temporals_map->array[arg_temp.val].type;
            const TC_typeid param_t = resolve_tc_type(
                &candidate->args.array[a].type,
                nct,
                target_info,
                cand_source_info,
                identifier_map,
                cand_module_id,
                modules
            );
            const OverloadMatchRank rank = score_argument_compatibility(
                arg_temp,
                arg_t,
                &param_t,
                temporals_map,
                temporals_map_values,
                nct
            );
            mr[a] = rank;
            if (rank == OVERLOAD_MATCH_INCOMPATIBLE) {
                is_viable = false;
            } else if (is_viable) {
                total_penalty += rank_to_penalty(rank);
            }
        }
        OverloadCandidate_LIST_push(&overload_candidates, (OverloadCandidate) {
            .fn = candidate,
            .fn_index = idx,
            .arg_ranks = mr,
            .total_penalty = is_viable ? total_penalty : SIZE_MAX,
            .is_viable = is_viable
        });
    }
    ModulePathId_LIST_free(&candidate_modules);

    OverloadCandidate_LIST_shrink(&overload_candidates);
    if (overload_candidates.len == 0) {
        return (OverloadResolutionResult) {
            .status = OVERLOAD_RESULT_NO_MATCH,
            .resolved_fn = NULL,
            .candidates = NULL,
            .candidates_count = 0
        };
    }


    size_t arity_match_count = 0;
    size_t viable_count = 0;
    OverloadCandidate* viable = malloc(sizeof(OverloadCandidate)*overload_candidates.len);
    for (size_t i = 0; i < overload_candidates.len; i++) {
        if (overload_candidates.array[i].fn->args.len == raw_args->len) {
            arity_match_count++;
        }
        if (overload_candidates.array[i].is_viable) {
            viable[viable_count] = overload_candidates.array[i];
            viable_count++;
        }
    }

    if (arity_match_count == 0) {
        return (OverloadResolutionResult) {
            .status = OVERLOAD_RESULT_ARITY_MISMATCH,
            .resolved_fn = NULL,
            .candidates = overload_candidates.array,
            .candidates_count = overload_candidates.len
        };
    }

    // Functions with matching arity exist, but none are type-compatible.
    if (viable_count == 0) {
        return (OverloadResolutionResult) {
            .status = OVERLOAD_RESULT_NO_MATCH,
            .resolved_fn = NULL,
            .candidates = overload_candidates.array,
            .candidates_count = overload_candidates.len
        };
    }

    if (viable_count == 1) {
        return (OverloadResolutionResult) {
            .status = OVERLOAD_RESULT_SUCCESS,
            .resolved_fn = viable[0].fn,
            .resolved_fn_idx = viable[0].fn_index,
            .best_penalty = viable[0].total_penalty,
            .candidates = NULL,
            .candidates_count = 0
        };
    }

    // • Multiple Viable Candidates: If viable_count > 1:
    // • Hand off to Step 3 for pairwise candidate dominance comparison.
    const OverloadCandidate* dominates_all = NULL;
    bool multy_dominate_all = false;

    for (size_t j = 0; j < viable_count; j++) {
        OverloadCandidate* a = &viable[j];

        bool dominate_all_a = true;
        for (size_t k = 0; k < viable_count; k++) {
            if (j == k) continue;
            const OverloadCandidate* b = &viable[k];

            if (!candidate_dominates(a, b, raw_args->len)) {
                dominate_all_a = false;
                break;
            }
        }
        if (dominate_all_a) {
            if (dominates_all == NULL) {
                dominates_all = a;
            } else {
                multy_dominate_all = true;
                break;
            }
        }
    }

    if (multy_dominate_all || dominates_all == NULL) {
        return (OverloadResolutionResult) {
            .status = OVERLOAD_RESULT_AMBIGUOUS,
            .resolved_fn = NULL,
            .candidates = viable,
            .candidates_count = viable_count
        };
    }

    return (OverloadResolutionResult) {
        .status = OVERLOAD_RESULT_SUCCESS,
        .resolved_fn = dominates_all->fn,
        .resolved_fn_idx = dominates_all->fn_index,
        .best_penalty = dominates_all->total_penalty,
        .candidates = NULL,
        .candidates_count = 0
    };
}


static bool is_generic_type_param(const IR_typeuse* type, const SpannedIdentifier_LIST* generic_args) {
    if (type->tt_ty != IR_TY_Named || type->info.named.path.len != 1) {
        return false;
    }
    const Identifier id = type->info.named.path.array[0].identifier;
    for (size_t i = 0; i < generic_args->len; i++) {
        if (generic_args->array[i].identifier == id) {
            return true;
        }
    }
    return false;
}

static bool typeuse_uses_generic_param(const IR_typeuse* type, const SpannedIdentifier_LIST* generic_args) {
    switch (type->tt_ty) {
        case IR_TY_Void:
        case IR_TY_Primitive:
            return false;
        case IR_TY_Named:
            return is_generic_type_param(type, generic_args);
        case IR_TY_Ref:
        case IR_TY_MutRef:
            return typeuse_uses_generic_param(type->info.ref.contained, generic_args);
        case IR_TY_Box:
            return typeuse_uses_generic_param(type->info.box.contained, generic_args);
        case IR_TY_Slice:
        case IR_TY_MutSlice:
            return typeuse_uses_generic_param(type->info.slice.contained, generic_args);
        case IR_TY_List:
            return typeuse_uses_generic_param(type->info.list.contained, generic_args);
        case IR_TY_Array:
            return typeuse_uses_generic_param(type->info.array.contained, generic_args);
        case IR_TY_Generic: {
            for (size_t i = 0; i < type->info.generic.contained_len; i++) {
                if (typeuse_uses_generic_param(&type->info.generic.contained[i], generic_args)) {
                    return true;
                }
            }
            return false;
        }
    }
    UNREACHABLE()
}

/// basicly depth of specification
uint64_t calc_type_specificity(const IR_typeuse* t, const SpannedIdentifier_LIST* generic_args) {
    switch (t->tt_ty) {
        case IR_TY_Void:
        case IR_TY_Primitive: {
            return 2;
        }
        case IR_TY_Named: {
            return is_generic_type_param(t, generic_args) ? 1 : 2;
        }
        case IR_TY_Ref:
        case IR_TY_MutRef: {
            return 1 + calc_type_specificity(t->info.ref.contained, generic_args);
        }
        case IR_TY_Box: {
            return 1 + calc_type_specificity(t->info.box.contained, generic_args);
        }
        case IR_TY_Slice:
        case IR_TY_MutSlice: {
            return 1 + calc_type_specificity(t->info.slice.contained, generic_args);
        }
        case IR_TY_List: {
            return 1 + calc_type_specificity(t->info.list.contained, generic_args);
        }
        case IR_TY_Array: {
            return 1 + calc_type_specificity(t->info.array.contained, generic_args);
        }
        case IR_TY_Generic: {
            uint64_t max = 0;
            for (size_t n = 0; n < t->info.generic.contained_len; n++) {
                const uint64_t v = calc_type_specificity(&t->info.generic.contained[n], generic_args);
                if (v > max) {
                    max = v;
                }
            }
            return max + 1;
        }
    }
    UNREACHABLE()
}

typedef struct {
    IR_generic_function* gf;
    size_t auto_refs;
    size_t slice_borrows;
    size_t auto_derefs;
    size_t penalty;
} ViableGenericCandidate;

static bool is_generic_slice_borrow_conversion(const IR_typeuse* param_type, const TC_typeid* arg_t) {
    if (param_type->tt_ty == IR_TY_Slice) {
        TC_typeid t = *arg_t;
        while (t.ty == TC_TY_Ref || t.ty == TC_TY_MutRef || t.ty == TC_TY_Box) {
            t = *t.info.contained;
        }
        return t.ty == TC_TY_List || t.ty == TC_TY_Array;
    }
    if (param_type->tt_ty == IR_TY_MutSlice) {
        TC_typeid t = *arg_t;
        while (t.ty == TC_TY_MutRef || t.ty == TC_TY_Box) {
            t = *t.info.contained;
        }
        return t.ty == TC_TY_List;
    }
    return false;
}

static bool generic_candidate_dominates(const ViableGenericCandidate* a, const ViableGenericCandidate* b) {
    if (a->auto_refs < b->auto_refs) {
        return true;
    }
    if (a->auto_refs > b->auto_refs) {
        return false;
    }
    if (a->slice_borrows < b->slice_borrows) {
        return true;
    }
    if (a->slice_borrows > b->slice_borrows) {
        return false;
    }
    if (a->auto_derefs < b->auto_derefs) {
        return true;
    }
    if (a->auto_derefs > b->auto_derefs) {
        return false;
    }
    bool one_greater = false;
    for (size_t n = 0; n < a->gf->fn.args.len; n++) {
        const uint64_t as = calc_type_specificity(&a->gf->fn.args.array[n].type, &a->gf->generic_args);
        const uint64_t bs = calc_type_specificity(&b->gf->fn.args.array[n].type, &b->gf->generic_args);
        if (as < bs) {
            return false;
        }
        if (as > bs) {
            one_greater = true;
        }
    }
    if (one_greater) {
        return true;
    }
    return !a->gf->fn.is_builtin && b->gf->fn.is_builtin;
}

OverloadResolutionResult resolve_function_overload(
    const IR_path fn_path,
    const IR_temporal_LIST* restrict raw_args,
    const IR_temporal raw_return_v,
    const TC_Entry_LIST* restrict temporals_map,
    const IR_func_LIST* restrict functions,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const TC_Value_LIST* restrict temporals_map_values,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
) {
    const OverloadResolutionResult concreate_result = resolve_function_overload_concreate(
        fn_path,
        raw_args,
        temporals_map,
        functions,
        nct,
        target_info,
        source_info,
        identifier_map,
        temporals_map_values,
        current_module_id,
        modules
    );

    if (concreate_result.status == OVERLOAD_RESULT_SUCCESS && concreate_result.best_penalty == 0) {
        return concreate_result;
    }

    if (fn_path.len == 0) {
        return concreate_result;
    }
    const Identifier fn_name = fn_path.array[fn_path.len - 1].identifier;

    ModulePathId_LIST candidate_modules = ModulePathId_LIST_new();
    if (modules != NULL) {
        resolve_candidate_function_modules(fn_path, current_module_id, modules, &candidate_modules);
    }

    // check generic and rank
    TC_typeid_LIST args = TC_typeid_LIST_new_with_capacity(raw_args->len);
    for (size_t a = 0; a < raw_args->len; a++) {
        if (temporals_map->array[raw_args->array[a].val].known_temporal) {
            TC_typeid_LIST_push(&args, temporals_map->array[raw_args->array[a].val].type);
        } else {
            TC_typeid_LIST_push(&args, (TC_typeid){.ty = TC_TY_Void});
        }
    }

    size_t_LIST generic_rejected_candidates_arity = size_t_LIST_new();
    size_t_LIST generic_rejected_candidates_match = size_t_LIST_new();

    ViableGenericCandidate* viable_generics = NULL;
    size_t viable_generics_len = 0;
    size_t viable_generics_cap = 0;

    for (size_t g = 0; g < nct->generic_functions.len; g++) {
        IR_generic_function* gf = &nct->generic_functions.array[g];
        if (gf->fn.fn_name.identifier != fn_name) {
            continue;
        }
        if (gf->fn.is_builtin) {
            if (fn_path.len != 1) {
                continue;
            }
        } else if (modules != NULL && !module_id_in_list(&candidate_modules, gf->fn.module_id)) {
            continue;
        }
        if (gf->fn.args.len != raw_args->len) {
            size_t_LIST_push(&generic_rejected_candidates_arity, g);
            continue;
        }

        const CompilationModule* cand_mod = gf->fn.is_builtin ? NULL : find_module_by_id(modules, gf->fn.module_id);
        const SourceInfo* cand_source_info = (cand_mod != NULL) ? &cand_mod->source_info : source_info;
        const ModulePathId cand_mod_id = gf->fn.is_builtin ? current_module_id : gf->fn.module_id;

        TC_GenericArgMap_LIST map = TC_GenericArgMap_LIST_new_with_capacity(gf->generic_args.len);
        size_t cand_auto_derefs = 0;

        const bool b = try_match_generic_function_args(
            gf,
            args,
            temporals_map->array[raw_return_v.val].known_temporal ? &temporals_map->array[raw_return_v.val].type : &(TC_typeid){.ty = TC_TY_Void},
            &map,
            nct,
            target_info,
            cand_source_info,
            identifier_map,
            &cand_auto_derefs
        );
        TC_GenericArgMap_LIST_free(&map);
        if (b) {
            size_t cand_auto_refs = 0;
            size_t cand_slice_borrows = 0;
            size_t cand_penalty = cand_auto_derefs * rank_to_penalty(OVERLOAD_MATCH_AUTO_DEREF);
            for (size_t a = 0; a < args.len; a++) {
                const IR_typeuse* param_type = &gf->fn.args.array[a].type;
                size_t arg_penalty = 0;
                const bool uses_generic = typeuse_uses_generic_param(param_type, &gf->generic_args);
                if (is_generic_type_param(param_type, &gf->generic_args)) {
                    arg_penalty = rank_to_penalty(OVERLOAD_MATCH_GENERIC_BARE);
                } else if (uses_generic) {
                    arg_penalty = rank_to_penalty(OVERLOAD_MATCH_GENERIC_STRUCTURED);
                } else {
                    const TC_typeid param_t = resolve_tc_type(
                        param_type,
                        nct,
                        target_info,
                        cand_source_info,
                        identifier_map,
                        cand_mod_id,
                        modules
                    );
                    const OverloadMatchRank rank = score_argument_compatibility(
                        raw_args->array[a],
                        &args.array[a],
                        &param_t,
                        temporals_map,
                        temporals_map_values,
                        nct
                    );
                    if (rank != OVERLOAD_MATCH_INCOMPATIBLE) {
                        arg_penalty = rank_to_penalty(rank);
                    }
                }
                if ((param_type->tt_ty == IR_TY_Ref || param_type->tt_ty == IR_TY_MutRef) &&
                    args.array[a].ty != TC_TY_Ref &&
                    args.array[a].ty != TC_TY_MutRef &&
                    args.array[a].ty != TC_TY_Box) {
                    cand_auto_refs++;
                    if (uses_generic) {
                        arg_penalty += rank_to_penalty(OVERLOAD_MATCH_AUTO_REF);
                    }
                } else if (is_generic_slice_borrow_conversion(param_type, &args.array[a])) {
                    cand_slice_borrows++;
                    if (uses_generic) {
                        arg_penalty += rank_to_penalty(OVERLOAD_MATCH_AUTO_REF);
                    }
                }
                cand_penalty += arg_penalty;
            }
            if (viable_generics_len == viable_generics_cap) {
                viable_generics_cap = (viable_generics_cap == 0) ? 4 : viable_generics_cap * 2;
                viable_generics = realloc(viable_generics, sizeof(ViableGenericCandidate) * viable_generics_cap);
                if (viable_generics == NULL) INTERNAL_ERROR("NULL REALLOC")
            }
            viable_generics[viable_generics_len++] = (ViableGenericCandidate){
                .gf = gf,
                .auto_refs = cand_auto_refs,
                .slice_borrows = cand_slice_borrows,
                .auto_derefs = cand_auto_derefs,
                .penalty = cand_penalty
            };
        } else {
            size_t_LIST_push(&generic_rejected_candidates_match, g);
        }
    }
    ModulePathId_LIST_free(&candidate_modules);

    if (viable_generics_len > 0) {
        const ViableGenericCandidate* dominates_all = NULL;
        bool multi_dominate_all = false;
        if (viable_generics_len == 1) {
            dominates_all = &viable_generics[0];
        } else {
            for (size_t j = 0; j < viable_generics_len; j++) {
                const ViableGenericCandidate* a = &viable_generics[j];
                bool dominates_j = true;
                for (size_t k = 0; k < viable_generics_len; k++) {
                    if (j == k) continue;
                    if (!generic_candidate_dominates(a, &viable_generics[k])) {
                        dominates_j = false;
                        break;
                    }
                }
                if (dominates_j) {
                    if (dominates_all == NULL) {
                        dominates_all = a;
                    } else {
                        multi_dominate_all = true;
                        break;
                    }
                }
            }
        }

        if (multi_dominate_all || dominates_all == NULL) {
            size_t min_generic_penalty = viable_generics[0].penalty;
            for (size_t j = 1; j < viable_generics_len; j++) {
                if (viable_generics[j].penalty < min_generic_penalty) {
                    min_generic_penalty = viable_generics[j].penalty;
                }
            }
            if (concreate_result.status == OVERLOAD_RESULT_SUCCESS && min_generic_penalty >= concreate_result.best_penalty) {
                free(viable_generics);
                TC_typeid_LIST_free(&args);
                size_t_LIST_free(&generic_rejected_candidates_arity);
                size_t_LIST_free(&generic_rejected_candidates_match);
                return concreate_result;
            }
            const IR_generic_function** gen_cands = malloc(sizeof(const IR_generic_function*) * viable_generics_len);
            if (gen_cands == NULL) INTERNAL_ERROR("NULL MALLOC")
            for (size_t j = 0; j < viable_generics_len; j++) {
                gen_cands[j] = viable_generics[j].gf;
            }
            free(viable_generics);
            TC_typeid_LIST_free(&args);
            size_t_LIST_free(&generic_rejected_candidates_arity);
            size_t_LIST_free(&generic_rejected_candidates_match);
            free_overload_resolution_result(&concreate_result);
            return (OverloadResolutionResult) {
                .status = OVERLOAD_RESULT_AMBIGUOUS,
                .resolved_fn = NULL,
                .candidates = NULL,
                .candidates_count = 0,
                .generic_candidates = gen_cands,
                .generic_candidates_count = viable_generics_len
            };
        }

        const size_t generic_penalty = dominates_all->penalty;
        IR_generic_function* best_found_fn = dominates_all->gf;
        free(viable_generics);

        if (concreate_result.status == OVERLOAD_RESULT_SUCCESS && generic_penalty >= concreate_result.best_penalty) {
            TC_typeid_LIST_free(&args);
            size_t_LIST_free(&generic_rejected_candidates_arity);
            size_t_LIST_free(&generic_rejected_candidates_match);
            return concreate_result;
        }
        const TC_typeid found_ret_t = temporals_map->array[raw_return_v.val].type;
        const CompilationModule* best_mod = best_found_fn->fn.is_builtin ? NULL : find_module_by_id(modules, best_found_fn->fn.module_id);
        const SourceInfo* best_source_info = (best_mod != NULL) ? &best_mod->source_info : source_info;
        const size_t out_fn_idx = materialize_function(best_found_fn, args, &found_ret_t, nct, target_info, best_source_info, identifier_map);
        TC_typeid_LIST_free(&args);
        size_t_LIST_free(&generic_rejected_candidates_arity);
        size_t_LIST_free(&generic_rejected_candidates_match);
        free_overload_resolution_result(&concreate_result);
        return (OverloadResolutionResult) {
            .status = OVERLOAD_RESULT_SUCCESS,
            .resolved_fn = &nct->functions.array[out_fn_idx],
            .resolved_fn_idx = out_fn_idx,
            .best_penalty = generic_penalty,
            .candidates = NULL,
            .candidates_count = 0,
            .generic_candidates = NULL,
            .generic_candidates_count = 0
        };
    }

    if (concreate_result.status == OVERLOAD_RESULT_NO_MATCH &&
        concreate_result.candidates_count == 0 &&
        generic_rejected_candidates_arity.len == 0 &&
        generic_rejected_candidates_match.len == 0) {
        TC_typeid_LIST_free(&args);
        size_t_LIST_free(&generic_rejected_candidates_arity);
        size_t_LIST_free(&generic_rejected_candidates_match);
        return (OverloadResolutionResult) {
            .status = OVERLOAD_RESULT_UNDEFINED_FUNCTION,
            .resolved_fn = NULL,
            .candidates = NULL,
            .candidates_count = 0,
            .generic_candidates = NULL,
            .generic_candidates_count = 0
        };
    }

    OverloadResolutionResult result = concreate_result;
    if (result.status == OVERLOAD_RESULT_NO_MATCH || result.status == OVERLOAD_RESULT_ARITY_MISMATCH) {
        if (result.status == OVERLOAD_RESULT_ARITY_MISMATCH && generic_rejected_candidates_match.len > 0) {
            result.status = OVERLOAD_RESULT_NO_MATCH;
        } else if (result.status == OVERLOAD_RESULT_NO_MATCH &&
                   result.candidates_count == 0 &&
                   generic_rejected_candidates_match.len == 0 &&
                   generic_rejected_candidates_arity.len > 0) {
            result.status = OVERLOAD_RESULT_ARITY_MISMATCH;
        }
        const size_t total_generic_cands = generic_rejected_candidates_arity.len + generic_rejected_candidates_match.len;
        if (total_generic_cands > 0) {
            const IR_generic_function** gen_cands = malloc(sizeof(const IR_generic_function*) * total_generic_cands);
            if (gen_cands == NULL) INTERNAL_ERROR("NULL MALLOC")
            size_t out_idx = 0;
            for (size_t i = 0; i < generic_rejected_candidates_arity.len; i++) {
                gen_cands[out_idx++] = &nct->generic_functions.array[generic_rejected_candidates_arity.array[i]];
            }
            for (size_t i = 0; i < generic_rejected_candidates_match.len; i++) {
                gen_cands[out_idx++] = &nct->generic_functions.array[generic_rejected_candidates_match.array[i]];
            }
            result.generic_candidates = gen_cands;
            result.generic_candidates_count = total_generic_cands;
        }
    }

    TC_typeid_LIST_free(&args);
    size_t_LIST_free(&generic_rejected_candidates_arity);
    size_t_LIST_free(&generic_rejected_candidates_match);

    return result;
}
