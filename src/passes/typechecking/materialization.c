#include "materialization.h"

#include "passes/type_utils.h"
#include "typeresolve/type_resolve.h"



IR_typeuse typeuse_from_tc(const TC_typeid* tc, const TC_TypeTable* restrict nct) {
    switch (tc->ty) {
        case TC_TY_Void: {
            return (IR_typeuse){ .tt_ty = IR_TY_Void };
        }
        case TC_TY_Primitive: {
            return (IR_typeuse){
                .tt_ty = IR_TY_Primitive,
                .info.primitive = tc->info.primitive,
            };
        }
        case TC_TY_Ref: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = typeuse_from_tc(tc->info.contained, nct);
            return (IR_typeuse){
                .tt_ty = IR_TY_Ref,
                .info.ref = { .contained = inner }
            };
        }
        case TC_TY_MutRef: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = typeuse_from_tc(tc->info.contained, nct);
            return (IR_typeuse){
                .tt_ty = IR_TY_MutRef,
                .info.ref = { .contained = inner }
            };
        }
        case TC_TY_Box: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = typeuse_from_tc(tc->info.contained, nct);
            return (IR_typeuse){
                .tt_ty = IR_TY_Box,
                .info.box = { .contained = inner }
            };
        }
        case TC_TY_Slice: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = typeuse_from_tc(tc->info.contained, nct);
            return (IR_typeuse){
                .tt_ty = IR_TY_Slice,
                .info.slice = { .contained = inner }
            };
        }
        case TC_TY_MutSlice: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = typeuse_from_tc(tc->info.contained, nct);
            return (IR_typeuse){
                .tt_ty = IR_TY_MutSlice,
                .info.slice = { .contained = inner }
            };
        }
        case TC_TY_List: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = typeuse_from_tc(tc->info.contained, nct);
            return (IR_typeuse){
                .tt_ty = IR_TY_List,
                .info.list = { .contained = inner }
            };
        }
        case TC_TY_Array: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = typeuse_from_tc(tc->info.t_array.contained, nct);
            return (IR_typeuse){
                .tt_ty = IR_TY_Array,
                .info.array = {
                    .contained = inner,
                    .array_const_size = tc->info.t_array.array_size
                }
            };
        }
        case TC_TY_Struct:
        case TC_TY_Enum: {
            const bool was_generic = (tc->ty == TC_TY_Struct)
                ? nct->structs.array[tc->info.type_id].from_generic
                : nct->enums.array[tc->info.type_id].from_generic;
            if (was_generic) {
                const size_t n = (tc->ty == TC_TY_Struct)
                    ? nct->structs.array[tc->info.type_id].generic_cache_index
                    : nct->enums.array[tc->info.type_id].generic_cache_index;
                const TC_materialized_generic_index_record mr = nct->materialized_generics.array[n];
                SpannedIdentifier* path_arr = malloc(sizeof(SpannedIdentifier));
                *path_arr = (SpannedIdentifier){ .identifier = mr.name.identifier, .span = mr.name.span };
                IR_typeuse* contained = NULL;
                if (mr.args.contained_len > 0) {
                    contained = malloc(sizeof(IR_typeuse) * mr.args.contained_len);
                    for (size_t i = 0; i < mr.args.contained_len; i++) {
                        contained[i] = typeuse_from_tc(&mr.args.contained[i], nct);
                    }
                }
                return (IR_typeuse){
                    .tt_ty = IR_TY_Generic,
                    .info.generic = {
                        .path = (IR_path){ .array = path_arr, .len = 1 },
                        .contained = contained,
                        .contained_len = mr.args.contained_len,
                    }
                };
            }

            const ModuleSpannedIdentifier name = (tc->ty == TC_TY_Struct)
                ? nct->structs.array[tc->info.type_id].name
                : nct->enums.array[tc->info.type_id].name;
            SpannedIdentifier* path_arr = malloc(sizeof(SpannedIdentifier));
            *path_arr = (SpannedIdentifier){ .identifier = name.identifier, .span = name.span };
            return (IR_typeuse){
                .tt_ty = IR_TY_Named,
                .info.named = {
                    .path = (IR_path){ .array = path_arr, .len = 1 },
                    .span = name.span,
                }
            };
        }
        case TC_TY_External_Type: {
            const ModuleSpannedIdentifier name = tc->info.external_type;
            SpannedIdentifier* path_arr = malloc(sizeof(SpannedIdentifier));
            *path_arr = (SpannedIdentifier){ .identifier = name.identifier, .span = name.span };
            return (IR_typeuse){
                .tt_ty = IR_TY_Named,
                .info.named = {
                    .path = (IR_path){ .array = path_arr, .len = 1 },
                    .span = name.span,
                }
            };
        }
    }


    UNREACHABLE()
}


/// returns true if found
bool find_type_param_parallel(
    const IR_typeuse* restrict t1,
    const TC_typeid* restrict t2,
    const SpannedIdentifier_LIST* restrict generic_args,
    TC_GenericArgMap_LIST* restrict out,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const bool allow_auto_deref,
    bool* restrict out_did_auto_deref
) {

    if (t2->ty == TC_TY_Void) return true; // used for function calls discarding return values
    switch (t1->tt_ty) {
        case IR_TY_Void: return true;
        case IR_TY_Primitive: return true;
        case IR_TY_Named: {
            if (t1->info.named.path.len != 1) {
                return true;
            }
            for (size_t n = 0; n < generic_args->len; n++) {
                if (generic_args->array[n].identifier == t1->info.named.path.array[0].identifier) {
                    // t2->ty
                    bool found = false;
                    size_t found_nth = 0;
                    for (size_t k = 0; k < out->len; k++) {
                        if (out->array[k].generic_name.identifier == generic_args->array[n].identifier) {
                            found = true;
                            found_nth = k;
                            break;
                        }
                    }
                    if (!found) {
                        // add
                        TC_GenericArgMap_LIST_push(out, (TC_GenericArgMap){
                                                       .generic_name = generic_args->array[n],
                                                       .generic_name_t = *t2
                                                   });
                    } else {
                        // cmp -> type consistency
                        if (!is_type_eq(&out->array[found_nth].generic_name_t, t2)) {
                            if (!allow_auto_deref) {
                                return false;
                            }
                            TC_typeid unwrapped = *t2;
                            bool matched = false;
                            while (unwrapped.ty == TC_TY_Ref || unwrapped.ty == TC_TY_MutRef || unwrapped.ty == TC_TY_Box) {
                                unwrapped = *unwrapped.info.contained;
                                if (is_type_eq(&out->array[found_nth].generic_name_t, &unwrapped)) {
                                    matched = true;
                                    break;
                                }
                            }
                            if (!matched) {
                                return false;
                            }
                            if (out_did_auto_deref != NULL) {
                                *out_did_auto_deref = true;
                            }
                        }
                    }
                }
            }

            return true;
        }
        case IR_TY_Ref: {
            if (t2->ty == TC_TY_Ref || t2->ty == TC_TY_MutRef || t2->ty == TC_TY_Box) {
                return find_type_param_parallel(t1->info.ref.contained, t2->info.contained, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
            }
            return find_type_param_parallel(t1->info.ref.contained, t2, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
        }
        case IR_TY_MutRef: {
            if (t2->ty == TC_TY_MutRef || t2->ty == TC_TY_Box) {
                return find_type_param_parallel(t1->info.ref.contained, t2->info.contained, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
            }
            if (t2->ty == TC_TY_Ref) return false;
            return find_type_param_parallel(t1->info.ref.contained, t2, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
        }
        case IR_TY_Box: {
            if (t2->ty != TC_TY_Box) return false;
            return find_type_param_parallel(t1->info.box.contained, t2->info.contained, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
        }
        case IR_TY_Slice: {
            if (t2->ty == TC_TY_Ref || t2->ty == TC_TY_MutRef || t2->ty == TC_TY_Box) {
                return find_type_param_parallel(t1, t2->info.contained, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
            }
            if (t2->ty == TC_TY_Array) {
                return find_type_param_parallel(t1->info.slice.contained, t2->info.t_array.contained, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
            }
            if (t2->ty != TC_TY_Slice && t2->ty != TC_TY_MutSlice && t2->ty != TC_TY_List) return false;
            return find_type_param_parallel(t1->info.slice.contained, t2->info.contained, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
        }
        case IR_TY_MutSlice: {
            if (t2->ty == TC_TY_MutRef || t2->ty == TC_TY_Box) {
                return find_type_param_parallel(t1, t2->info.contained, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
            }
            if (t2->ty == TC_TY_Ref) return false;
            if (t2->ty != TC_TY_MutSlice && t2->ty != TC_TY_List) return false;
            return find_type_param_parallel(t1->info.slice.contained, t2->info.contained, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
        }
        case IR_TY_Array: {
            if (t2->ty != TC_TY_Array) return false;
            if (t1->info.array.array_const_size != t2->info.t_array.array_size) return false;
            return find_type_param_parallel(t1->info.array.contained, t2->info.t_array.contained, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
        }
        case IR_TY_List: {
            if (t2->ty != TC_TY_List) return false;
            return find_type_param_parallel(t1->info.list.contained, t2->info.contained, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL);
        }
        case IR_TY_Generic: {
            if (t2->ty != TC_TY_Enum && t2->ty != TC_TY_Struct) return false;

            const size_t t2_type_id = t2->info.type_id;
            const bool from_generics = (t2->ty == TC_TY_Struct) ? nct->structs.array[t2_type_id].from_generic : nct->enums.array[t2_type_id].from_generic;
            if (!from_generics) return false;

            const size_t mtr_index = (t2->ty == TC_TY_Struct) ? nct->structs.array[t2_type_id].generic_cache_index : nct->enums.array[t2_type_id].generic_cache_index;

            if (mtr_index >= nct->materialized_generics.len) return false;

            const TC_materialized_generic_index_record* record = &nct->materialized_generics.array[mtr_index];
            if (record->kind == TC_NIRK_Struct && t2->ty != TC_TY_Struct) {
                return false;
            } else if (record->kind == TC_NIRK_Enum && t2->ty != TC_TY_Enum) {
                return false;
            }


            if (t1->info.generic.contained_len != record->args.contained_len) { // != generic.info.generic.contained_len
                return false;
            }

            for (size_t n = 0; n < t1->info.generic.contained_len; n++) {
                // const TC_typeid tt = resolve_tc_type(&record->generic.info.generic.contained[n], nct, target_info, source_info, identifier_map);
                const TC_typeid tt = record->args.contained[n];
                if (!find_type_param_parallel(&t1->info.generic.contained[n], &tt, generic_args, out, nct, target_info, source_info, identifier_map, false, NULL)) {
                    return false;
                }
            }

            return true;
        }
    }

    UNREACHABLE()
}

static bool is_bare_generic_param(const IR_typeuse* type, const SpannedIdentifier_LIST* generic_args) {
    if (type->tt_ty != IR_TY_Named || type->info.named.path.len != 1) {
        return false;
    }
    for (size_t i = 0; i < generic_args->len; i++) {
        if (generic_args->array[i].identifier == type->info.named.path.array[0].identifier) {
            return true;
        }
    }
    return false;
}

bool try_match_generic_function_args(
    const IR_generic_function* restrict gf,
    const TC_typeid_LIST found_args_t,
    const TC_typeid* found_ret_t,
    TC_GenericArgMap_LIST* restrict out_map,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    size_t* out_auto_derefs
) {
    const size_t initial_len = out_map->len;

    // Tier 1: exact matching without auto-deref on bare generic parameters
    bool tier1_ok = true;
    if (found_ret_t != NULL && !find_type_param_parallel(&gf->fn.fn_ret_t, found_ret_t, &gf->generic_args, out_map, nct, target_info, source_info, identifier_map, false, NULL)) {
        tier1_ok = false;
    }
    if (tier1_ok) {
        for (size_t n = 0; n < found_args_t.len; n++) {
            if (!find_type_param_parallel(&gf->fn.args.array[n].type, &found_args_t.array[n], &gf->generic_args, out_map, nct, target_info, source_info, identifier_map, false, NULL)) {
                tier1_ok = false;
                break;
            }
        }
    }
    if (tier1_ok && out_map->len == gf->generic_args.len) {
        if (out_auto_derefs != NULL) {
            *out_auto_derefs = 0;
        }
        return true;
    }

    // Tier 2: match return type and non-bare parameters first, then allow auto-deref on bare generic parameters
    out_map->len = initial_len;
    if (found_ret_t != NULL && !find_type_param_parallel(&gf->fn.fn_ret_t, found_ret_t, &gf->generic_args, out_map, nct, target_info, source_info, identifier_map, false, NULL)) {
        out_map->len = initial_len;
        return false;
    }
    for (size_t n = 0; n < found_args_t.len; n++) {
        if (is_bare_generic_param(&gf->fn.args.array[n].type, &gf->generic_args)) {
            continue;
        }
        if (!find_type_param_parallel(&gf->fn.args.array[n].type, &found_args_t.array[n], &gf->generic_args, out_map, nct, target_info, source_info, identifier_map, false, NULL)) {
            out_map->len = initial_len;
            return false;
        }
    }
    size_t auto_derefs = 0;
    for (size_t n = 0; n < found_args_t.len; n++) {
        if (!is_bare_generic_param(&gf->fn.args.array[n].type, &gf->generic_args)) {
            continue;
        }
        bool did_auto_deref = false;
        if (!find_type_param_parallel(&gf->fn.args.array[n].type, &found_args_t.array[n], &gf->generic_args, out_map, nct, target_info, source_info, identifier_map, true, &did_auto_deref)) {
            out_map->len = initial_len;
            return false;
        }
        if (did_auto_deref) {
            auto_derefs++;
        }
    }

    // Verify all generic type arguments were successfully bound
    if (out_map->len != gf->generic_args.len) {
        out_map->len = initial_len;
        return false;
    }
    if (out_auto_derefs != NULL) {
        *out_auto_derefs = auto_derefs;
    }
    return true;
}


IR_typeuse materialization_fn_type_patch(
    const IR_typeuse* use,
    const TC_GenericArgMap_LIST* restrict map,
    TC_TypeTable* restrict nct
) {
    switch (use->tt_ty) {
        case IR_TY_Void:
        case IR_TY_Primitive: {
            return *use;
        }
        case IR_TY_Named: {
            if (use->info.named.path.len == 1) {
                for (size_t n = 0; n < map->len; n++) {
                    if (map->array[n].generic_name.identifier == use->info.named.path.array[0].identifier) {
                        return typeuse_from_tc(&map->array[n].generic_name_t, nct);
                    }
                }
            }

            return *use;
        }
        case IR_TY_Ref:
        case IR_TY_MutRef: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = materialization_fn_type_patch(use->info.ref.contained, map, nct);
            return (IR_typeuse) {
                .tt_ty = use->tt_ty,
                .info.ref = {
                    .contained = inner,
                    .name = use->info.ref.name,
                }
            };
        }
        case IR_TY_Box: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = materialization_fn_type_patch(use->info.box.contained, map, nct);
            return (IR_typeuse) {
                .tt_ty = use->tt_ty,
                .info.box = {
                    .contained = inner,
                    .name = use->info.box.name,
                }
            };
        }
        case IR_TY_Slice:
        case IR_TY_MutSlice: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = materialization_fn_type_patch(use->info.slice.contained, map, nct);
            return (IR_typeuse) {
                .tt_ty = use->tt_ty,
                .info.slice = {
                    .contained = inner,
                    .name = use->info.slice.name,
                }
            };
        }
        case IR_TY_List: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = materialization_fn_type_patch(use->info.list.contained, map, nct);
            return (IR_typeuse) {
                .tt_ty = use->tt_ty,
                .info.list = {
                    .contained = inner,
                    .name = use->info.list.name,
                }
            };
        }
        case IR_TY_Array: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = materialization_fn_type_patch(use->info.array.contained, map, nct);

            return (IR_typeuse){
                .tt_ty = use->tt_ty,
                .info.array = {
                    .contained = inner,
                    .array_const_size = use->info.array.array_const_size,
                    .name = use->info.array.name
                }
            };
        }

        case IR_TY_Generic: {
            IR_typeuse* contained = malloc(sizeof(IR_typeuse) * use->info.generic.contained_len);
            for (size_t i = 0; i < use->info.generic.contained_len; i++) {
                contained[i] = materialization_fn_type_patch(&use->info.generic.contained[i], map, nct);
            }
            return (IR_typeuse){
                .tt_ty = IR_TY_Generic,
                .info.generic = {
                    .path = use->info.generic.path,
                    .contained = contained,
                    .contained_len = use->info.generic.contained_len
                }
            };
        }
    }
    UNREACHABLE()
}

/// this should materialize specific already matched generic function
size_t materialize_function(
    const IR_generic_function* restrict gf,
    const TC_typeid_LIST found_args_t,
    const TC_typeid* found_ret_t, TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map
) {
    // find type args in functions args+ret -> in parallel, unwrap IR_typeuse and TC_typeid types
    TC_GenericArgMap_LIST map = TC_GenericArgMap_LIST_new_with_capacity(gf->generic_args.len);

    if (!try_match_generic_function_args(
        gf,
        found_args_t,
        found_ret_t,
        &map,
        nct,
        target_info,
        source_info,
        identifier_map,
        NULL
    )) {
        INTERNAL_ERROR("throw type error here | could not infer type ")
    }

    for (size_t n = 0; n < nct->materialized_generic_functions.len; n++) {
        const IR_materialized_generic_function* gd = &nct->materialized_generic_functions.array[n];
        // if (gd->fn_name == gf->fn.fn_name.identifier) {
        if (gf == gd->original_gf) {
            bool is_valid = true;
            for (size_t k = 0; k < map.len; k++) {
                for (size_t j = 0; j < gd->map.len; j++) {
                    if (gd->map.array[j].generic_name.identifier == map.array[k].generic_name.identifier) {
                        if (!is_type_eq(&gd->map.array[j].generic_name_t, &map.array[k].generic_name_t)) {
                            is_valid = false;
                        }
                        break;
                    }
                }
                if (!is_valid) {
                    break;
                }
            }
            if (!is_valid) {
                continue;
            }
            return gd->fn_index;
        }
    }

    // not found -> materialize

    IR_func out_fn = gf->fn;
    out_fn.blocks = IR_block_LIST_new_with_capacity(gf->fn.blocks.len);
    for (size_t block_n = 0; block_n < gf->fn.blocks.len; block_n++) {
        IR_block b = (IR_block){
            .instructions = IR_instr_LIST_new_with_capacity(gf->fn.blocks.array[block_n].instructions.len),
            .bindings = IR_SSA_binding_LIST_new_with_capacity(gf->fn.blocks.array[block_n].bindings.len)
        };
        for (size_t bb = 0; bb < gf->fn.blocks.array[block_n].bindings.len; bb++) {
            IR_SSA_binding_LIST_push(&b.bindings, gf->fn.blocks.array[block_n].bindings.array[bb]);
        }
        for (size_t ii = 0; ii < gf->fn.blocks.array[block_n].instructions.len; ii++) {
            IR_instr instr = gf->fn.blocks.array[block_n].instructions.array[ii];
            switch (instr.ty) {
                case IR_INST_TY__DROP: {
                    if (instr.info.drop.type != NULL) {
                        const IR_typeuse out = materialization_fn_type_patch(instr.info.drop.type, &map, nct);
                        instr.info.drop.type = malloc(sizeof(IR_typeuse));
                        *instr.info.drop.type = out;
                    }
                    break;
                }
                case IR_INST_TY__VAR_DECL: {
                    const IR_typeuse out = materialization_fn_type_patch(instr.info.var_decl.type, &map, nct);
                    instr.info.var_decl.type = malloc(sizeof(IR_typeuse));
                    *instr.info.var_decl.type = out;
                    break;
                }
                case IR_INST_TY__EXPLICIT_CAST: {
                    const IR_typeuse out = materialization_fn_type_patch(instr.info.explicit_cast.type, &map, nct);
                    instr.info.explicit_cast.type = malloc(sizeof(IR_typeuse));
                    *instr.info.explicit_cast.type = out;
                    break;
                }
                case IR_INST_TY__MAKE_STRUCT: {
                    const IR_typeuse out = materialization_fn_type_patch(instr.info.make_struct.type, &map, nct);
                    instr.info.make_struct.type = malloc(sizeof(IR_typeuse));
                    *instr.info.make_struct.type = out;
                    break;
                }
                case IR_INST_TY__MAKE_ENUM: {
                    const IR_typeuse out = materialization_fn_type_patch(instr.info.make_enum.type, &map, nct);
                    instr.info.make_enum.type = malloc(sizeof(IR_typeuse));
                    *instr.info.make_enum.type = out;
                    break;
                }
                case IR_INST_TY__MAKE_ENUM_FROM_VALUE: {
                    const IR_typeuse out = materialization_fn_type_patch(instr.info.make_enum_from_value.type, &map, nct);
                    instr.info.make_enum_from_value.type = malloc(sizeof(IR_typeuse));
                    *instr.info.make_enum_from_value.type = out;
                    break;
                }
                default: {
                    break;
                }
            }
            IR_instr_LIST_push(&b.instructions, instr);
        }
        IR_block_LIST_push(&out_fn.blocks, b);
    }
    out_fn.error_info_list = IR_instr_error_info_LIST_new_with_capacity(gf->fn.error_info_list.len);
    for (size_t e = 0; e < gf->fn.error_info_list.len; e++) {
        IR_instr_error_info_LIST_push(&out_fn.error_info_list, gf->fn.error_info_list.array[e]);
    }

    const IR_typeuse patched_ret_t = materialization_fn_type_patch(&gf->fn.fn_ret_t, &map, nct);
    out_fn.fn_ret_t = patched_ret_t;

    out_fn.args = IR_fn_arg_LIST_new_with_capacity(gf->fn.args.len);
    for (size_t a = 0; a < gf->fn.args.len; a++) {
        const IR_typeuse patched_t = materialization_fn_type_patch(&gf->fn.args.array[a].type, &map, nct);
        IR_fn_arg_LIST_push(&out_fn.args, (IR_fn_arg){
                                       .type = patched_t,
                                       .name = gf->fn.args.array[a].name,
                                       .is_bound = gf->fn.args.array[a].is_bound
                                   });
    }

    // create new name
    const size_t new_name_size = sizeof(char) * gf->fn.fn_name.span.sv.len + 20;
    char* new_name = malloc(new_name_size);
    int ns = snprintf(new_name, new_name_size, "FN_GT_%lu___"SV_format"", nct->materialized_generic_functions.len + 1,
                      SV_v_args(out_fn.fn_name.span.sv));
    out_fn.raw_name = SV_from_str_len(new_name, ns);

    const size_t fn_index = nct->functions.len;
    IR_func_LIST_push(&nct->functions, out_fn);

    IR_materialized_generic_function_LIST_push(&nct->materialized_generic_functions, (IR_materialized_generic_function){
                                                   .fn_name = out_fn.fn_name.identifier,
                                                   .fn_index = fn_index,
                                                   .module_id = out_fn.module_id,
                                                   .map = map,
                                                    .original_gf = gf
                                               });

    // printf("[INFO] materialized a generic function\n");
    return fn_index;
}



