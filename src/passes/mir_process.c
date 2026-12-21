
#include "mir_process.h"

#include "passes/typechecking/lowering.h"
#include "passes/typeinference/typeinference.h"
#include "passes/variable_storage_promotion/variable_storage_promotion.h"
#include "typeresolve/type_resolve.h"


MIR_func TC_process_fn(
    const IR_func fn,
    khash_t(sv_u64_map)* restrict identifier_map,
    const IR_func_LIST* restrict functions,
    // const CFFI_IR_extern_fn_LIST* restrict external_functions,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    TC_typeid_LIST* restrict type_needing_destructor,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
) {
    if (fn.is_builtin || fn.blocks.len == 0) {
        return (MIR_func) {0};
    }
    // {
    //     const SV fn_name = fn.fn_name.span.sv;
    //     printf("TYPECHECKING FN '"SV_format"' {raw='"SV_format"'}\n", SV_v_args(fn_name), SV_v_args(fn.raw_name));
    // }

    TC_Entry_LIST temporals;
    TC_Value_LIST temporals_map_values = TC_Value_LIST_new_with_capacity(fn.highest_temporal_number + 1);
    TC_FnCallCache call_cache = TC_FnCallCache_new(fn);

    type_inference_pass_over_fn(fn, identifier_map, functions, nct, target_info, source_info,
                                &temporals, &temporals_map_values, &call_cache, current_module_id, modules);

    /*printf("INFERENCE OVER FN '"SV_format"'\n", SV_v_args(fn.fn_name.span.sv));
    for (size_t t = 1; t < temporals.len; t++) {
        const TC_Entry e = temporals.array[t];
        if (!e.known_temporal) {
            printf("  %%%lu UNKNOWN\n", t);
            continue;
        }
        if (e.type.ty == TC_TY_Void) {
            printf("ERROR: VOID TYPE %%%lu\n", t);
            continue;
        }
        const SV e_t_sv = format_TC_typeid(&e.type, identifier_map, nct);
        printf("   %%%lu = {"SV_format"}\n", t, SV_v_args(e_t_sv));
    }*/

    /// determine if variable is no longer a pure temporal, but ALLOC->PTR
    IR_temporal_LIST promote_to_stack_temps = IR_temporal_LIST_new();

    variable_storage_promotion_pass(fn, identifier_map, functions, temporals, &temporals_map_values, &promote_to_stack_temps, &call_cache, nct, target_info, source_info, current_module_id, modules);

    // printf("------- promote_to_stack_temps ---- \n");
    // for(size_t n = 0; n < promote_to_stack_temps.len; n++) {
    //     printf("  %%%lu\n", promote_to_stack_temps.array[n].val);
    // }


    const MIR_func mir_fn = lowering_and_emission_pass_over_fn(
        fn,
        identifier_map,
        functions,
        // external_functions,
        nct, target_info, source_info,
        &temporals,
        &temporals_map_values,
        promote_to_stack_temps,
        &call_cache,
        type_needing_destructor,
        current_module_id,
        modules
    );

    // TODO: print mir_fn.blocks

    TC_FnCallCache_free(&call_cache);
    TC_Value_LIST_free(&temporals_map_values);
    TC_Entry_LIST_free(&temporals);
    return mir_fn;
}



/// typechecking pass (two passes) + lowering to MIR
/// performs Bidirectional Typechecking
MIR_func_LIST TC_typecheck_and_lower(
    khash_t(sv_u64_map)* restrict identifier_map,
    const IR_func_LIST* restrict functions,
    // const CFFI_IR_extern_fn_LIST* restrict external_functions,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    TC_typeid_LIST* restrict type_needing_destructor,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
) {
    MIR_func_LIST mir_functions = MIR_func_LIST_new();
    if (modules != NULL) {
        for (size_t idx = 0; idx < nct->functions.len; idx++) {
            const IR_func fn = nct->functions.array[idx];
            if (fn.is_builtin || fn.blocks.len == 0) {
                continue;
            }
            const CompilationModule* mod = find_module_by_id(modules, fn.module_id);
            const IR_func_LIST* mod_funcs = (mod != NULL && mod->parsed) ? &mod->parser.functions : functions;
            const SourceInfo* mod_source_info = (mod != NULL) ? &mod->source_info : source_info;
            const ModulePathId mod_id = (mod != NULL) ? mod->id : current_module_id;

            const MIR_func mf = TC_process_fn(
                fn,
                identifier_map,
                mod_funcs,
                nct,
                target_info,
                mod_source_info,
                type_needing_destructor,
                mod_id,
                modules
            );
            MIR_func_LIST_push(&mir_functions, mf);
        }
    } else {
        for (size_t n = 0; n < functions->len; n++) {
            const IR_func fn = functions->array[n];
            if (fn.is_builtin || fn.blocks.len == 0) {
                continue;
            }
            const MIR_func mf = TC_process_fn(fn, identifier_map,
                          functions,
                          nct,
                          target_info,
                          source_info,
                          type_needing_destructor,
                          current_module_id,
                          modules
            );
            MIR_func_LIST_push(&mir_functions, mf);
        }

        size_t mat_idx = nct->concrete_functions_len;
        while (mat_idx < nct->functions.len) {
            const IR_func fn = nct->functions.array[mat_idx];
            if (!fn.is_builtin && fn.blocks.len != 0) {
                const MIR_func mf = TC_process_fn(
                    fn,
                    identifier_map,
                    functions,
                    nct,
                    target_info,
                    source_info,
                    type_needing_destructor,
                    current_module_id,
                    modules
                );
                MIR_func_LIST_push(&mir_functions, mf);
            }
            mat_idx++;
        }
    }
    return mir_functions;
}
