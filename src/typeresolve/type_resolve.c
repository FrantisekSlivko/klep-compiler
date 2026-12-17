
#include "type_resolve.h"

#include "compiler.h"
#include "passes/inference_check_types.h"
#include "passes/type_utils.h"
#include "error.h"
#include "utils/cmp.h"
#include "utils/color.h"


// todo: module path resolve

const CompilationModule* find_module_by_id(const CompilationModule_LIST* restrict modules, const ModulePathId id) {
    if (modules == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < modules->len; i++) {
        if (modules->array[i].id == id) {
            return &modules->array[i];
        }
    }
    return NULL;
}

static bool module_declares_type(const CompilationModule* restrict mod, const Identifier id) {
    if (mod == NULL || !mod->parsed) {
        return false;
    }
    const IR_incomplete_TypeTable* tt = &mod->parser.type_table;
    for (size_t i = 0; i < tt->structs.len; i++) {
        if (tt->structs.array[i].name.identifier == id) {
            return true;
        }
    }
    for (size_t i = 0; i < tt->enums.len; i++) {
        if (tt->enums.array[i].name.identifier == id) {
            return true;
        }
    }
    for (size_t i = 0; i < tt->generic_structs.len; i++) {
        if (tt->generic_structs.array[i].name.identifier == id) {
            return true;
        }
    }
    for (size_t i = 0; i < tt->generic_enums.len; i++) {
        if (tt->generic_enums.array[i].name.identifier == id) {
            return true;
        }
    }
    for (size_t i = 0; i < tt->extern_types.len; i++) {
        if (tt->extern_types.array[i].identifier == id) {
            return true;
        }
    }
    return false;
}

/// return true on success
bool resolve_name_path(const IR_path* restrict ir_path, const ModulePathId current_module_id, const CompilationModule_LIST* restrict modules, ModulePathId* restrict out_m, Identifier* restrict out_i) {
    if (ir_path == NULL || ir_path->len == 0 || modules == NULL) {
        return false;
    }

    const CompilationModule* current_mod = find_module_by_id(modules, current_module_id);
    if (current_mod == NULL || !current_mod->parsed) {
        return false;
    }

    if (ir_path->len == 1) {
        const Identifier target_id = ir_path->array[0].identifier;
        ModulePathId matched_m = 0;
        size_t match_count = 0;

        if (module_declares_type(current_mod, target_id)) {
            matched_m = current_mod->id;
            match_count = 1;
        }

        const IR_import_LIST* imports = &current_mod->parser.type_table.imports;
        for (size_t n = 0; n < imports->len; n++) {
            const IR_import* imp = &imports->array[n];
            if (imp->kind == IR_IMPORT_KIND__Selective) {
                for (size_t k = 0; k < imp->items.len; k++) {
                    if (imp->items.array[k].identifier == target_id) {
                        const CompilationModule* imp_mod = find_module_by_id(modules, imp->resolved_module_id);
                        if (module_declares_type(imp_mod, target_id)) {
                            if (match_count == 0) {
                                matched_m = imp_mod->id;
                                match_count = 1;
                            } else if (matched_m != imp_mod->id) {
                                match_count++;
                            }
                        }
                    }
                }
            } else if (imp->kind == IR_IMPORT_KIND__Wildcard) {
                const CompilationModule* imp_mod = find_module_by_id(modules, imp->resolved_module_id);
                if (module_declares_type(imp_mod, target_id)) {
                    if (match_count == 0) {
                        matched_m = imp_mod->id;
                        match_count = 1;
                    } else if (matched_m != imp_mod->id) {
                        match_count++;
                    }
                }
            }
        }

        if (match_count == 0) {
            return false;
        }
        if (match_count > 1) {
            const SV msg = SV_from_str("ambiguous type name");
            syntax_error(&current_mod->source_info.source, &current_mod->source_info.source_filename, &ir_path->array[0].span.sv, &msg);
            exit(1);
        }

        *out_m = matched_m;
        *out_i = target_id;
        return true;
    }

    const size_t prefix_len = ir_path->len - 1;
    const Identifier target_id = ir_path->array[ir_path->len - 1].identifier;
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
            if (imp->module_path.array[k].identifier != ir_path->array[k].identifier) {
                path_matches = false;
                break;
            }
        }
        if (!path_matches) {
            continue;
        }
        const CompilationModule* imp_mod = find_module_by_id(modules, imp->resolved_module_id);
        if (module_declares_type(imp_mod, target_id)) {
            *out_m = imp_mod->id;
            *out_i = target_id;
            return true;
        }
    }

    return false;
}


static TC_typeid resolve_tc_type2_inner_env(
    const IR_typeuse* restrict type,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    TC_incomplete_LIST* restrict incomplete_list,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules,
    const SpannedIdentifier_LIST* restrict generic_params,
    const TC_typeid* restrict generic_arg_types
) {
    switch (type->tt_ty) {
        case IR_TY_Void: {
            return (TC_typeid){ .ty = TC_TY_Void };
        }
        case IR_TY_Primitive: {
            return (TC_typeid){
                .ty = TC_TY_Primitive,
                .info.primitive = type->info.primitive
            };
        }
        case IR_TY_Named: {
            if (generic_params != NULL && type->info.named.path.len == 1) {
                const Identifier param_id = type->info.named.path.array[0].identifier;
                for (size_t g = 0; g < generic_params->len; g++) {
                    if (generic_params->array[g].identifier == param_id) {
                        return generic_arg_types[g];
                    }
                }
            }
            if (type->info.named.path.len == 1) {
                const Identifier name_id = type->info.named.path.array[0].identifier;
                for (size_t n = 0; n < nct->structs.len; n++) {
                    if (nct->structs.array[n].is_builtin && nct->structs.array[n].name.identifier == name_id) {
                        return (TC_typeid) {
                            .ty = TC_TY_Struct,
                            .info.type_id = n
                        };
                    }
                }
            }
            ModulePathId out_m;
            Identifier out_i;
            if (!resolve_name_path(&type->info.named.path, current_module_id, modules, &out_m, &out_i)) {
                goto unknown_type_error;
            }
            for (size_t n = 0; n < nct->enums.len; n++) {
                if (cmp__module_spanned_identifier_vs(&nct->enums.array[n].name, &out_i, &out_m)) {
                    return (TC_typeid){
                        .ty = TC_TY_Enum,
                        .info.type_id = n
                    };
                }
            }
            for (size_t n = 0; n < nct->structs.len; n++) {
                if (cmp__module_spanned_identifier_vs(&nct->structs.array[n].name, &out_i, &out_m)) {
                    return (TC_typeid) {
                        .ty = TC_TY_Struct,
                        .info.type_id = n
                    };
                }
            }
            for (size_t n = 0; n < nct->external_types.len; n++) {
                if (cmp__module_spanned_identifier_vs(&nct->external_types.array[n], &out_i, &out_m)) {
                    return (TC_typeid){
                        .ty = TC_TY_External_Type,
                        .info.external_type = (ModuleSpannedIdentifier) { .identifier = out_i, .span = type->info.named.span, .module_id = out_m }
                    };
                }
            }
            goto unknown_type_error;
        unknown_type_error:
            const SV msg = SV_from_str_len("unknown type", 12);
            syntax_error(&source_info->source, &source_info->source_filename, &type->info.named.span.sv, &msg);
            if (SV_pv_cmp_eq(&type->info.named.span.sv, "String", 6)) {
                const SV msg2 = SV_from_str(
                    "String as type does not exist, you can use "C_BOLD"Slice<Char>"C_RESET", "C_BOLD"List<Char>"C_RESET
                    ", "C_BOLD"Array<Char, N>"C_RESET" instead");
                hint_standalone(&msg2);
            }
            exit(1);
        }
        case IR_TY_Array: {
            TC_typeid* contained = malloc(sizeof(TC_typeid));
            *contained = resolve_tc_type2_inner_env(type->info.array.contained, nct, target_info, source_info, incomplete_list, current_module_id, modules, generic_params, generic_arg_types);
            TC_type_ty ty = TC_TY_Array;
            return (TC_typeid){
                .ty = ty,
                .info.t_array = {contained, type->info.array.array_const_size},
            };
        }
        case IR_TY_Ref: {
            TC_typeid* contained = malloc(sizeof(TC_typeid));
            *contained = resolve_tc_type2_inner_env(type->info.ref.contained, nct, target_info, source_info, incomplete_list, current_module_id, modules, generic_params, generic_arg_types);
            return (TC_typeid){
                .ty = TC_TY_Ref,
                .info.contained = contained,
            };
        }
        case IR_TY_MutRef: {
            TC_typeid* contained = malloc(sizeof(TC_typeid));
            *contained = resolve_tc_type2_inner_env(type->info.ref.contained, nct, target_info, source_info, incomplete_list, current_module_id, modules, generic_params, generic_arg_types);
            return (TC_typeid){
                .ty = TC_TY_MutRef,
                .info.contained = contained,
            };
        }
        case IR_TY_Box: {
            TC_typeid* contained = malloc(sizeof(TC_typeid));
            *contained = resolve_tc_type2_inner_env(type->info.box.contained, nct, target_info, source_info, incomplete_list, current_module_id, modules, generic_params, generic_arg_types);
            return (TC_typeid){
                .ty = TC_TY_Box,
                .info.contained = contained,
            };
        }
        case IR_TY_Slice:  {
            TC_typeid* contained = malloc(sizeof(TC_typeid));
            *contained = resolve_tc_type2_inner_env(type->info.slice.contained, nct, target_info, source_info, incomplete_list, current_module_id, modules, generic_params, generic_arg_types);
            return (TC_typeid){
                .ty = TC_TY_Slice,
                .info.contained = contained,
            };
        }
        case IR_TY_MutSlice: {
            TC_typeid* contained = malloc(sizeof(TC_typeid));
            *contained = resolve_tc_type2_inner_env(type->info.slice.contained, nct, target_info, source_info, incomplete_list, current_module_id, modules, generic_params, generic_arg_types);
            return (TC_typeid){
                .ty = TC_TY_MutSlice,
                .info.contained = contained,
            };
        }
        case IR_TY_List:  {
            TC_typeid* contained = malloc(sizeof(TC_typeid));
            *contained = resolve_tc_type2_inner_env(type->info.list.contained, nct, target_info, source_info, incomplete_list, current_module_id, modules, generic_params, generic_arg_types);
            return (TC_typeid){
                .ty = TC_TY_List,
                .info.contained = contained,
            };
        }
        case IR_TY_Generic: {
            ModulePathId out_m;
            Identifier out_i;
            if (!resolve_name_path(&type->info.generic.path, current_module_id, modules, &out_m, &out_i)) {
                goto unknown_type_error_generic;
            }

            TC_index_record_kind materialize_kind;
            size_t materialize_nth;

            for (size_t n = 0; n < nct->materialized_generics.len; n++) {
                const TC_materialized_generic_index_record mr = nct->materialized_generics.array[n];
                if (mr.name.identifier != out_i || mr.name.module_id != out_m) {
                    continue;
                }

                if (mr.args.contained_len != type->info.generic.contained_len) {
                    char* r_msg = malloc(sizeof(char) * 100);
                    snprintf(r_msg, 100, "for generic expected %lu args, but got %lu", mr.args.contained_len, type->info.generic.contained_len);
                    const SV msg = SV_from_str(r_msg);
                    const TokenSpan err_span = TS_merge(&type->info.generic.path.array[0].span, &type->info.generic.path.array[type->info.generic.path.len - 1].span);
                    syntax_error(&source_info->source, &source_info->source_filename, &err_span.sv, &msg);
                    free(r_msg);
                    exit(1);
                }

                bool arguments_are_identical = true;
                for (size_t j = 0; j < mr.args.contained_len; j++) {

                    // 1. Resolve BOTH arguments into their true semantic types
                    TC_typeid cached_arg = mr.args.contained[j]; // resolve_tc_type2_inner(&tu.info.generic.contained[j], nct, target_info, source_info, incomplete_list);
                    TC_typeid new_arg = resolve_tc_type2_inner_env(&type->info.generic.contained[j], nct, target_info, source_info, incomplete_list, current_module_id, modules, generic_params, generic_arg_types);

                    // 2. Compare the semantic types!
                    // This perfectly bridges the gap if one was parsed as Named and one as Primitive.
                    if (!is_type_eq(&cached_arg, &new_arg)) {
                        arguments_are_identical = false;
                        break;
                    }
                }
                // if (args_match) {
                // continue;
                // }
                if (!arguments_are_identical) {
                    continue; // Mismatch! Move on to check the next generic in the cache.
                }

                TC_type_ty ty = TC_TY_Struct;
                switch (mr.kind) {
                    case TC_NIRK_Enum: {
                        ty = TC_TY_Enum;
                        break;
                    }
                    case TC_NIRK_Struct: {
                        ty = TC_TY_Struct;
                        break;
                    }
                }
                return (TC_typeid){
                    .ty = ty,
                    .info.type_id = mr.nth,
                };
            }

            for (size_t n = 0; n < nct->generic_enums.len; n++) {
                if (cmp__module_spanned_identifier_vs(&nct->generic_enums.array[n].name, &out_i, &out_m)) {
                // if (nct->generic_enums.array[n].name.identifier == type->info.generic.identifier) {
                    if (nct->generic_enums.array[n].generic_args.len != type->info.generic.contained_len) {
                        char* r_msg = malloc(sizeof(char) * 100);
                        const int len = snprintf(r_msg, 100, "for generic expected %lu args, but got %lu", nct->generic_enums.array[n].generic_args.len, type->info.generic.contained_len);
                        const SV msg = SV_from_str_len(r_msg, len);
                        const TokenSpan err_span = TS_merge(&type->info.generic.path.array[0].span, &type->info.generic.path.array[type->info.generic.path.len - 1].span);
                        syntax_error(&source_info->source, &source_info->source_filename, &err_span.sv, &msg);
                        free(r_msg);
                        exit(1);
                    }
                    materialize_kind = TC_NIRK_Enum;
                    materialize_nth = n;
                    goto materialize;
                }
            }

            for (size_t n = 0; n < nct->generic_structs.len; n++) {
                if (cmp__module_spanned_identifier_vs(&nct->generic_structs.array[n].name, &out_i, &out_m)) {
                // if (nct->generic_structs.array[n].name.identifier == type->info.named.identifier) {
                    if (nct->generic_structs.array[n].generic_args.len != type->info.generic.contained_len) {
                        char* r_msg = malloc(sizeof(char) * 100);
                        snprintf(r_msg, 100, "for generic expected %lu args, but got %lu", nct->generic_structs.array[n].generic_args.len, type->info.generic.contained_len);
                        const SV msg = SV_from_str(r_msg);
                        const TokenSpan err_span = TS_merge(&type->info.generic.path.array[0].span, &type->info.generic.path.array[type->info.generic.path.len - 1].span);
                        syntax_error(&source_info->source, &source_info->source_filename, &err_span.sv, &msg);
                        free(r_msg);
                        exit(1);
                    }
                    materialize_kind = TC_NIRK_Struct;
                    materialize_nth = n;
                    goto materialize;
                }
            }
            goto unknown_type_error_generic;

        unknown_type_error_generic:
            {
                const SV msg = SV_from_str("unknown generic");
                const TokenSpan err_span = TS_merge(&type->info.generic.path.array[0].span, &type->info.generic.path.array[type->info.generic.path.len - 1].span);
                syntax_error(&source_info->source, &source_info->source_filename, &err_span.sv, &msg);
                exit(1);
            }

        // materialize
        materialize: {
                switch (materialize_kind) {
                    case TC_NIRK_Enum: {
                        IR_generic_enumdef ged = nct->generic_enums.array[materialize_nth];

                        TC_typeid_LIST m_args = TC_typeid_LIST_new_with_capacity(ged.generic_args.len);
                        for (size_t n = 0; n < ged.generic_args.len; n++) {
                            const TC_typeid rs = resolve_tc_type2_inner_env(&type->info.generic.contained[n], nct, target_info, source_info, incomplete_list, current_module_id, modules, generic_params, generic_arg_types);
                            TC_typeid_LIST_push(&m_args, rs);
                        }
                        TC_typeid_LIST_shrink(&m_args);

                        TC_enumdef_variant_LIST new_variants = TC_enumdef_variant_LIST_new_with_capacity(ged.variants.len);
                        new_variants.len = ged.variants.len;

                        const CompilationModule* def_mod = find_module_by_id(modules, ged.name.module_id);
                        const SourceInfo* def_source_info = def_mod != NULL ? &def_mod->source_info : source_info;

                        const TC_enumdef new_enumdef = (TC_enumdef){
                            .name = ged.name,
                            .variants = new_variants,
                            .size = 0,
                            .discriminant_size = 0,
                            .align = 0,
                            .from_generic = true,
                            .generic_cache_index = nct->materialized_generics.len,
                            .attrs = lower_type_attributes(&ged.attrs, def_source_info),
                            .has_backing_type = false,
                            .backing_type = 0,
                        };

                        const size_t nth = nct->enums.len;
                        TC_enumdef_LIST_push(&nct->enums, new_enumdef);
                        TC_incomplete_LIST_push(incomplete_list, (TC_incomplete) {
                            nth,
                            TC_NIRK_Enum
                        });

                        TC_materialized_generic_index_record_LIST_push(&nct->materialized_generics,
                                                                       (TC_materialized_generic_index_record){
                                                                           .name = ged.name,
                                                                           .args = {
                                                                               .contained = m_args.array,
                                                                               .contained_len = m_args.len
                                                                            },
                                                                           .kind = TC_NIRK_Enum,
                                                                           .nth = nth
                                                                       });

                        // materialize
                        for (size_t j = 0; j < ged.variants.len; j++) {
                            const IR_enumdef_variant variant = ged.variants.array[j];
                            TC_typeid* new_values = malloc(sizeof(TC_typeid) * variant.values_len);

                            for (size_t v = 0; v < variant.values_len; v++) {
                                const TC_typeid ty = resolve_tc_type2_inner_env(&variant.values[v], nct, target_info, def_source_info, incomplete_list, ged.name.module_id, modules, &ged.generic_args, m_args.array);
                                new_values[v] = ty;
                            }

                            new_variants.array[j] = (TC_enumdef_variant){
                                .name = variant.name,
                                .values = new_values,
                                .values_len = variant.values_len,
                                .backing_val = {0},
                            };
                        }

                        const TC_typeid ret = (TC_typeid){
                            .ty = TC_TY_Enum,
                            .info.type_id = nth,
                        };

                        return ret;
                    }
                    case TC_NIRK_Struct: {
                        IR_generic_structdef ges = nct->generic_structs.array[materialize_nth];

                        TC_typeid_LIST m_args = TC_typeid_LIST_new_with_capacity(ges.generic_args.len);
                        for (size_t n = 0; n < ges.generic_args.len; n++) {
                            const TC_typeid rs = resolve_tc_type2_inner_env(&type->info.generic.contained[n], nct, target_info, source_info, incomplete_list, current_module_id, modules, generic_params, generic_arg_types);
                            TC_typeid_LIST_push(&m_args, rs);
                        }
                        TC_typeid_LIST_shrink(&m_args);

                        TC_field_LIST new_fields = TC_field_LIST_new_with_capacity(ges.fields.len);
                        new_fields.len = ges.fields.len;

                        const CompilationModule* def_mod = find_module_by_id(modules, ges.name.module_id);
                        const SourceInfo* def_source_info = def_mod != NULL ? &def_mod->source_info : source_info;

                        const TC_structdef new_structdef = (TC_structdef){
                            ges.name,
                            new_fields,
                            (TC_struct_layout){
                                0,
                                0,
                                NULL
                            },
                            true,
                            nct->materialized_generics.len,
                            false,
                            lower_type_attributes(&ges.attrs, def_source_info)
                        };

                        const size_t nth = nct->structs.len;
                        TC_structdef_LIST_push(&nct->structs, new_structdef);
                        TC_incomplete_LIST_push(incomplete_list, (TC_incomplete) {
                            nth,
                            TC_NIRK_Struct
                        });

                        TC_materialized_generic_index_record_LIST_push(&nct->materialized_generics,
                                                                       (TC_materialized_generic_index_record){
                                                                           .name = ges.name,
                                                                           .args = {
                                                                               .contained = m_args.array,
                                                                               .contained_len = m_args.len
                                                                           },
                                                                           .kind = TC_NIRK_Struct,
                                                                           .nth = nth
                                                                       });

                        for (size_t j = 0; j < ges.fields.len; j++) {
                            const IR_field fd = ges.fields.array[j];
                            const TC_typeid ty = resolve_tc_type2_inner_env(&fd.type, nct, target_info, def_source_info, incomplete_list, ges.name.module_id, modules, &ges.generic_args, m_args.array);
                            new_fields.array[j] = (TC_field){
                                fd.name,
                                ty
                            };
                        }

                        const TC_typeid ret = (TC_typeid){
                            .ty = TC_TY_Struct,
                            .info.type_id = nth,
                        };

                        return ret;
                    }
                }
            }

            UNREACHABLE()
        }
    }
    UNREACHABLE("type->tt_ty = %u", type->tt_ty)
}

TC_typeid resolve_tc_type2_inner(
    const IR_typeuse* restrict type,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    TC_incomplete_LIST* restrict incomplete_list,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
) {
    return resolve_tc_type2_inner_env(type, nct, target_info, source_info, incomplete_list, current_module_id, modules, NULL, NULL);
}



TC_typeid resolve_tc_type(
    const IR_typeuse* restrict type,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
) {

    TC_incomplete_LIST incomplete_list = TC_incomplete_LIST_new();
    const TC_typeid out = resolve_tc_type2_inner(type, nct, target_info, source_info, &incomplete_list, current_module_id, modules);

    TC_layout_dependency_LIST in_progress = TC_layout_dependency_LIST_new();

    // revisit the resolution and calc size for any incomplete type
    for (size_t n = 0; n < incomplete_list.len; n++) {
        const TC_typeid t = (TC_typeid) {
            incomplete_list.array[n].kind == TC_NIRK_Struct ? TC_TY_Struct : TC_TY_Enum,
            .info.type_id = incomplete_list.array[n].index,
        };

        calc_type_size(&t, nct, &in_progress, target_info, source_info, identifier_map);

        if (in_progress.len > 0) {
            INTERNAL_ERROR()
        }
    }
    TC_layout_dependency_LIST_free(&in_progress);

    TC_incomplete_LIST_free(&incomplete_list);

    return out;
}

TC_typeid resolve_tc_type_no_layout(
    const IR_typeuse* restrict type,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
) {
    (void)identifier_map;
    TC_incomplete_LIST incomplete_list = TC_incomplete_LIST_new();
    const TC_typeid out = resolve_tc_type2_inner(type, nct, target_info, source_info, &incomplete_list, current_module_id, modules);
    TC_incomplete_LIST_free(&incomplete_list);
    return out;
}

