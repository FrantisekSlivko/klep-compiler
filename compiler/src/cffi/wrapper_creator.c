#include "wrapper_creator.h"

#include "error.h"
#include "overloading/resolve.h"
#include "typeresolve/type_resolve.h"
#include "passes/type_utils.h"
#include "passes/typechecking/utils.h"

void translate_in_arg(const CFFI_c_fn_arg c_arg,
    MIR_temporal_id* restrict out,
    TC_typeid* restrict out_tt,
    MIR_instr_LIST* restrict instrs,
    const CFFI_arg_LIST* args,
    const MIR_func_arg_LIST* tc_typeids,
    size_t* highest_temporal_number,
    const TargetInfo* target_info,
    TC_TypeTable* restrict nct,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
) {
    (void)instrs;
    (void)tc_typeids;
    (void)highest_temporal_number;
    const CFFI_c_typeuse ct = c_arg.c_type;
    switch (ct.kind) {
        case CFFI_TY_INVALID: {
            INTERNAL_ERROR()
        }
        case CFFI_TY_PRIMITIVE: {
            *out_tt = (TC_typeid) {
                .ty = TC_TY_Primitive,
                .info.primitive = ct.primitive
            };
            break;
        }
        case CFFI_TY_PTR:
        case CFFI_TY_ARRAY: {
            *out_tt = (TC_typeid){ .ty = TC_TY_Ref };
            break;
        }
        case CFFI_TY_VOID: INTERNAL_ERROR()
        case CFFI_TY_NAMED: {
            SpannedIdentifier path_item = ct.named;
            const IR_typeuse ir_ty = (IR_typeuse){
                .tt_ty = IR_TY_Named,
                .info.named = {
                    .path = (IR_path){
                        .array = &path_item,
                        .len = 1,
                    },
                    .span = ct.named.span,
                },
            };
            const TC_typeid resolved = resolve_tc_type(&ir_ty, nct, target_info, source_info, identifier_map, current_module_id, modules);
            if (resolved.ty == TC_TY_External_Type) {
                const SV msg = SV_from_str("external type cannot be passed by value in C extern signature");
                type_error(&source_info->source, &source_info->source_filename, &ct.named.span.sv, &msg);
                exit(1);
            }
            *out_tt = resolved;
            break;
        }
    }
    bool found = false;
    for (size_t k = 0; k < args->len; k++) {
        const CFFI_arg k_arg = args->array[k];
        if (!k_arg.has_constructor && k_arg.name.identifier == c_arg.arg_name.identifier) {
            *out = k + 1;
            found = true;
            break;
        } else {

        }
        // for (size_t m = 0; m < k_arg.constructor.len; m++) {
        //     if (k_arg.has_constructor && k_arg.constructor.array[m].identifier == c_arg.arg_name.identifier) {
        //         mir_emit(instrs, (MIR_instr) {
        //             .type = MIR_TY__CALC_PTR,
        //             .info.calc_ptr = {
        //                 .dest = ,
        //                 .base = ,
        //                 .offset = ,
        //                 .scale = ,
        //                 .index = ,
        //                 .has_index =
        //             }
        //         });
        //         // , emit MIR_TY__CALC_PTR (offset 0 for m == 0, target_info->ptr_size for m == 1) and MIR_TY__READ_PTR into a fresh temporal and set *out to that temporal.)
        //     }
        // }
    }
    if (!found) {
        UNIMPLEMENTED()
    }

}

MIR_func create_wrap_cffi_fn(
    const CFFI_IR_extern_fn fn,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const ModulePathId current_module_id,
    const CompilationModule_LIST* restrict modules
) {
    MIR_block_LIST blocks = MIR_block_LIST_new();
    MIR_func_arg_LIST args = MIR_func_arg_LIST_new_with_capacity(fn.args.len);

    for (size_t a = 0; a < fn.args.len; a++) {
        MIR_func_arg_LIST_push(&args, (MIR_func_arg){
            .type = resolve_tc_type(&fn.args.array[a].type, nct, target_info, source_info, identifier_map, current_module_id, modules),
            .is_bound = fn.args.array[a].is_bound,
        });
    }
    size_t highest_temporal_number = fn.args.len + 1;

    const bool has_ret = fn.ret.type.tt_ty != IR_TY_Void;
    const TC_typeid ret_tc_type = resolve_tc_type(&fn.ret.type, nct, target_info, source_info, identifier_map, current_module_id, modules);

    if (fn.c_ret_type.kind == CFFI_TY_INVALID) {
        INTERNAL_ERROR()
    } else if (fn.c_ret_type.kind == CFFI_TY_NAMED) {
        SpannedIdentifier path_item = fn.c_ret_type.named;
        const IR_typeuse ir_ty = (IR_typeuse){
            .tt_ty = IR_TY_Named,
            .info.named = {
                .path = (IR_path){
                    .array = &path_item,
                    .len = 1,
                },
                .span = fn.c_ret_type.named.span,
            },
        };
        const TC_typeid resolved = resolve_tc_type(&ir_ty, nct, target_info, source_info, identifier_map, current_module_id, modules);
        if (resolved.ty == TC_TY_External_Type) {
            const SV msg = SV_from_str("external type cannot be returned by value in C extern signature");
            type_error(&source_info->source, &source_info->source_filename, &fn.c_ret_type.named.span.sv, &msg);
            exit(1);
        }
    }

    MIR_temporal_LIST temporals = MIR_temporal_LIST_new_with_capacity(highest_temporal_number + 1);
    MIR_temporal_LIST_push(&temporals, (MIR_temporal){
        .type = (TC_typeid){.ty = TC_TY_Void},
        .is_addressable = false,
        .sz = (SizeAlign){0, 0},
        .is_mut = false,
        .is_user_var = false,
        .is_arg = false,
        .arg_index = 0,
        .is_pattern_binding = false,
        .var_name = (SV){0},
        .decl_span = (TokenSpan){0},
    });
    for (size_t a = 0; a < args.len; a++) {
        const TC_typeid* at = &args.array[a].type;
        const SizeAlign sa = (at->ty == TC_TY_Void || at->ty == TC_TY_External_Type)
            ? (SizeAlign){0, 0}
            : calc_size_of(at, nct, target_info);
        MIR_temporal_LIST_push(&temporals, (MIR_temporal){
            .type = TC_typeid_deep_copy(at),
            .is_addressable = false,
            .sz = sa,
            .is_mut = false,
            .is_user_var = false,
            .is_arg = true,
            .arg_index = (uint32_t)a,
            .is_pattern_binding = false,
            .var_name = fn.args.array[a].name.span.sv,
            .decl_span = fn.args.array[a].name.span,
        });
    }

    {
        MIR_instr_LIST instrs = MIR_instr_LIST_new();

        TC_typeid_LIST call_args_types = TC_typeid_LIST_new_with_capacity(fn.c_args.len);
        MIR_temporal_id_LIST call_args = MIR_temporal_id_LIST_new_with_capacity(fn.c_args.len);
        bool_LIST call_arg_is_bound = bool_LIST_new_with_capacity(fn.c_args.len);

        for (size_t a = 0; a < fn.c_args.len; a++) {
            MIR_temporal_id out;
            TC_typeid out_tt;
            translate_in_arg(fn.c_args.array[a], &out, &out_tt, &instrs, &fn.args, &args, &highest_temporal_number, target_info, nct, source_info, identifier_map, current_module_id, modules);
            MIR_temporal_id_LIST_push(&call_args, out);
            TC_typeid_LIST_push(&call_args_types, out_tt);
            const bool is_b = (out >= 1 && out <= args.len) ? args.array[out - 1].is_bound : false;
            bool_LIST_push(&call_arg_is_bound, is_b);
        }

        const uint64_t dest = highest_temporal_number++;
        const SizeAlign ret_sa = (has_ret && ret_tc_type.ty != TC_TY_Void && ret_tc_type.ty != TC_TY_External_Type)
            ? calc_size_of(&ret_tc_type, nct, target_info)
            : (SizeAlign){0, 0};
        while (temporals.len < highest_temporal_number) {
            MIR_temporal_LIST_push(&temporals, (MIR_temporal){
                .type = has_ret ? TC_typeid_deep_copy(&ret_tc_type) : (TC_typeid){.ty = TC_TY_Void},
                .is_addressable = false,
                .sz = ret_sa,
                .is_mut = false,
                .is_user_var = false,
                .is_arg = false,
                .arg_index = 0,
                .is_pattern_binding = false,
                .var_name = (SV){0},
                .decl_span = (TokenSpan){0},
            });
        }
        mir_emit(&instrs, (MIR_instr) {
            .type = MIR_TY__CALL,
            .span = fn.kelp_fn_name.span,
            .info.call = {
                .dest = dest,
                .has_dest = has_ret,
                .fn_name = fn.c_fn_name,
                .raw_name = fn.c_fn_name.span.sv,
                .args = call_args,
                .arg_types = call_args_types,
                .arg_is_bound = call_arg_is_bound,
                .ret_type = ret_tc_type,
                .is_variadic = fn.is_variadic,
                .variadic_start_idx = fn.variadic_start_idx,
            }
        });

        if (has_ret) {
            mir_emit(&instrs, (MIR_instr) {
                .type = MIR_TY__RETURN,
                .span = fn.kelp_fn_name.span,
                .info.return_val = { .val = dest }
            });
        } else {
            mir_emit(&instrs, (MIR_instr) {
                .type = MIR_TY__RETURN_VOID,
                .span = fn.kelp_fn_name.span,
            });
        }


        MIR_block_LIST_push(&blocks, (MIR_block) {
            .instructions = instrs,
            .predecessors = (size_t_LIST){0},
            .successors = (size_t_LIST){0},
        });
    }

    return (MIR_func) {
        .fn_name = fn.kelp_fn_name,
        .fn_raw_name = mangle_function_name(&fn.kelp_fn_name, current_module_id, 0),
        .is_main_entry = false,
        .blocks = blocks,
        .highest_temporal_number = highest_temporal_number,
        .temporals = temporals,
        .args = args,
        .has_ret = has_ret,
        .ret_type = ret_tc_type,
        .module_id = current_module_id,
        .source_info = source_info,
        .is_cffi_wrapper = true,
        .is_extern = true,
    };
}
