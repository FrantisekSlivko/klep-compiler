#include "mir_to_qbe.h"
#include "qbe_internal.h"

#include <inttypes.h>

#include "mir.h"
#include "utils.h"
#include "passes/type_utils.h"
#include "passes/typechecking/utils.h"


// todo: question, when Slice<> List<> are passed by value, what happens?

void mir_instr_to_qbe(const MIR_func* restrict fn, const MIR_instr* restrict instr, FILE* restrict qbe_out, const TC_TypeTable* restrict nct, const TargetInfo* restrict target_info, TC_typeid_LIST* restrict qbe_mat_needing_types, SVList* restrict string_const_data);
static void mir_instr_alloc_to_qbe(const MIR_instr* restrict instr, FILE* restrict qbe_out, const TC_TypeTable* restrict nct, const TargetInfo* restrict target_info);

static bool qbe_subword_ext_op(const TC_typeid* restrict t, const TC_TypeTable* restrict nct, char out_op[6]) {
    TC_Primitive_TY prim;
    if (t->ty == TC_TY_Primitive) {
        prim = t->info.primitive;
    } else if (t->ty == TC_TY_Enum && nct != NULL && t->info.type_id < nct->enums.len &&
               nct->enums.array[t->info.type_id].has_backing_type) {
        prim = nct->enums.array[t->info.type_id].backing_type;
    } else {
        return false;
    }
    switch (prim) {
        case TC_Primitive__Int8:   memcpy(out_op, "extsb", 6); return true;
        case TC_Primitive__Int16:  memcpy(out_op, "extsh", 6); return true;
        case TC_Primitive__Uint8:
        case TC_Primitive__Char:
        case TC_Primitive__Bool:   memcpy(out_op, "extub", 6); return true;
        case TC_Primitive__Uint16: memcpy(out_op, "extuh", 6); return true;
        default: return false;
    }
}

static char win64_stack_float_param_type(
    const MIR_func* restrict fn,
    const size_t arg_idx,
    size_t* restrict abi_slot,
    const TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info
) {
    if (!target_info->is_win64_abi) {
        return '\0';
    }
    if (arg_idx == 0) {
        *abi_slot = 0;
        if (fn->has_ret && !is_qbe_void_type(&fn->ret_type, nct)) {
            const SizeAlign ret_sa = calc_size_of(&fn->ret_type, nct, target_info);
            if (is_aggregate(&fn->ret_type, ret_sa.size, nct) &&
                ret_sa.size != 1 && ret_sa.size != 2 && ret_sa.size != 4 && ret_sa.size != 8) {
                *abi_slot = 1;
            }
        }
    }
    const TC_typeid* param_type = &fn->args.array[arg_idx].type;
    if (is_qbe_void_type(param_type, nct)) {
        return '\0';
    }
    const size_t slot = (*abi_slot)++;
    if (slot < 4) {
        return '\0';
    }
    const char vt = qbe_val_type(param_type, nct, target_info);
    return (vt == 's' || vt == 'd') ? vt : '\0';
}

void mir_fn_to_qbe(const MIR_func* restrict fn, const TC_TypeTable* restrict nct, TC_typeid_LIST* restrict qbe_mat_needing_types, khash_t(sv_u64_map)* restrict identifier_map, FILE* restrict qbe_out, const TargetInfo* restrict target_info, SVList* restrict global_string_const_table) {
    bool* promoted_param_pending = NULL;
    if (fn->args.len > 0) {
        for (size_t block_id = 0; block_id < fn->blocks.len; block_id++) {
            for (size_t i = 0; i < fn->blocks.array[block_id].instructions.len; i++) {
                const MIR_instr* instr = &fn->blocks.array[block_id].instructions.array[i];
                if (instr->type == MIR_TY__ALLOC_STACK &&
                    instr->info.alloc_stack.dest >= 1 &&
                    instr->info.alloc_stack.dest <= fn->args.len &&
                    !is_qbe_void_type(&instr->info.alloc_stack.type, nct)) {
                    if (promoted_param_pending == NULL) {
                        promoted_param_pending = calloc(fn->args.len, sizeof(bool));
                    }
                    promoted_param_pending[instr->info.alloc_stack.dest - 1] = true;
                }
            }
        }
    }

    fprintf(qbe_out, "\n\nfunction ");
    if (fn->has_ret && !is_qbe_void_type(&fn->ret_type, nct)) {
        write_type(&fn->ret_type, nct, qbe_mat_needing_types, qbe_out, target_info);
    }
    fprintf(qbe_out, "$"SV_format"(", SV_v_args(fn->fn_raw_name));


    bool first_arg = true;
    size_t abi_slot = 0;
    for (size_t n = 0; n < fn->args.len; n++) {
        const char win64_float = win64_stack_float_param_type(fn, n, &abi_slot, nct, target_info);
        if (is_qbe_void_type(&fn->args.array[n].type, nct)) {
            continue;
        }
        if (!first_arg) {
            fprintf(qbe_out, ", ");
        }
        first_arg = false;
        const char* arg_suffix = (promoted_param_pending != NULL && promoted_param_pending[n]) ? "_arg" : "";
        if (win64_float != '\0') {
            fprintf(qbe_out, "%c %%v%zu_bits", win64_float == 's' ? 'w' : 'l', n+1);
        } else {
            write_type(&fn->args.array[n].type, nct, qbe_mat_needing_types, qbe_out, target_info);
            char ext_op[6];
            if (qbe_subword_ext_op(&fn->args.array[n].type, nct, ext_op)) {
                fprintf(qbe_out, "%%v%zu_raw", n+1);
            } else {
                fprintf(qbe_out, "%%v%zu%s", n+1, arg_suffix);
            }
        }
    }
    fprintf(qbe_out, ") {\n");

    if (fn->blocks.len > 0) {
        fprintf(qbe_out, "@block_0\n");
        abi_slot = 0;
        for (size_t n = 0; n < fn->args.len; n++) {
            const char win64_float = win64_stack_float_param_type(fn, n, &abi_slot, nct, target_info);
            if (is_qbe_void_type(&fn->args.array[n].type, nct)) {
                continue;
            }
            const char* arg_suffix = (promoted_param_pending != NULL && promoted_param_pending[n]) ? "_arg" : "";
            char ext_op[6];
            if (qbe_subword_ext_op(&fn->args.array[n].type, nct, ext_op)) {
                fprintf(qbe_out, "  %%v%zu%s =w %s %%v%zu_raw\n", n+1, arg_suffix, ext_op, n+1);
            } else if (win64_float != '\0') {
                fprintf(qbe_out, "  %%v%zu%s =%c cast %%v%zu_bits\n", n+1, arg_suffix, win64_float, n+1);
            }
        }
        for (size_t block_id = 0; block_id < fn->blocks.len; block_id++) {
            for (size_t i = 0; i < fn->blocks.array[block_id].instructions.len; i++) {
                mir_instr_alloc_to_qbe(&fn->blocks.array[block_id].instructions.array[i], qbe_out, nct, target_info);
            }
        }
        for (size_t block_id = 0; block_id < fn->blocks.len; block_id++) {
            if (block_id > 0) {
                fprintf(qbe_out, "@block_%zu\n", block_id);
            }
            for (size_t i = 0; i < fn->blocks.array[block_id].instructions.len; i++) {
                const MIR_instr* instr = &fn->blocks.array[block_id].instructions.array[i];
                if (promoted_param_pending != NULL) {
                    if (instr->type == MIR_TY__ALLOC_STACK &&
                        instr->info.alloc_stack.dest >= 1 &&
                        instr->info.alloc_stack.dest <= fn->args.len) {
                        promoted_param_pending[instr->info.alloc_stack.dest - 1] = false;
                    } else if ((instr->type == MIR_TY__COPY || instr->type == MIR_TY__MOVE) &&
                               instr->info.move.src >= 1 &&
                               instr->info.move.src <= fn->args.len &&
                               promoted_param_pending[instr->info.move.src - 1]) {
                        if (!is_qbe_void_type(&instr->info.move.type, nct)) {
                            const char val_ty = qbe_val_type(&instr->info.move.type, nct, target_info);
                            fprintf(qbe_out, "  %%v%" PRIu64 " =%c copy %%v%" PRIu64 "_arg\n",
                                    instr->info.move.dest, val_ty, instr->info.move.src);
                        }
                        continue;
                    }
                }
                mir_instr_to_qbe(fn, instr, qbe_out, nct, target_info, qbe_mat_needing_types, global_string_const_table);
            }
        }
    }

    free(promoted_param_pending);
    fprintf(qbe_out, "}\n");
}

void mir_emit_main_wrapper(
    const MIR_func* restrict main_fn,
    const TC_TypeTable* restrict nct,
    TC_typeid_LIST* restrict qbe_mat_needing_types,
    FILE* restrict qbe_out,
    const TargetInfo* restrict target_info
) {
    const bool is_void_ret = !main_fn->has_ret || is_qbe_void_type(&main_fn->ret_type, nct);

    if (main_fn->args.len == 0) {
        fprintf(qbe_out, "\n\nexport function w $main() {\n");
        fprintf(qbe_out, "@entry\n");
        if (is_void_ret) {
            fprintf(qbe_out, "  call $"SV_format"()\n", SV_v_args(main_fn->fn_raw_name));
            fprintf(qbe_out, "  ret 0\n");
        } else {
            fprintf(qbe_out, "  %%ret =w call $"SV_format"()\n", SV_v_args(main_fn->fn_raw_name));
            fprintf(qbe_out, "  ret %%ret\n");
        }
        fprintf(qbe_out, "}\n");
        return;
    }

    const TC_typeid outer_slice_ty = main_fn->args.array[0].type;
    const TC_typeid inner_slice_ty = *outer_slice_ty.info.contained;
    const SizeAlign outer_sa = calc_size_of(&outer_slice_ty, nct, target_info);
    const SizeAlign inner_sa = calc_size_of(&inner_slice_ty, nct, target_info);
    const uint64_t outer_align = outer_sa.align == 0 ? 1 : outer_sa.align;
    const char ptr_c = target_info->ptr_size == 8 ? 'l' : 'w';

    uint64_t outer_type_id = 0;
    if (!is_reg_t(&outer_slice_ty, &outer_type_id, qbe_mat_needing_types)) {
        INTERNAL_ERROR("unregistered Slice<Slice<Char>> type in mir_emit_main_wrapper");
    }

    fprintf(qbe_out, "\n\nexport function w $main(w %%argc, %c %%argv) {\n", ptr_c);
    fprintf(qbe_out, "@entry\n");
    fprintf(qbe_out, "  %%args =%c alloc%" PRIu64 " %zu\n", ptr_c, outer_align, outer_sa.size);
    fprintf(qbe_out, "  %%has_args =w csgtw %%argc, 0\n");
    fprintf(qbe_out, "  jnz %%has_args, @alloc_args, @empty_args\n");

    fprintf(qbe_out, "@empty_args\n");
    fprintf(qbe_out, "  store%c 0, %%args\n", ptr_c);
    fprintf(qbe_out, "  %%args_len_ptr_empty =%c add %%args, %u\n", ptr_c, target_info->ptr_size);
    fprintf(qbe_out, "  storew 0, %%args_len_ptr_empty\n");
    fprintf(qbe_out, "  %%buf_empty =%c copy 0\n", ptr_c);
    fprintf(qbe_out, "  jmp @call_main\n");

    fprintf(qbe_out, "@alloc_args\n");
    if (ptr_c == 'l') {
        fprintf(qbe_out, "  %%argc_ext =l extuw %%argc\n");
        fprintf(qbe_out, "  %%bytes =l mul %%argc_ext, %zu\n", inner_sa.size);
    } else {
        fprintf(qbe_out, "  %%bytes =w mul %%argc, %zu\n", inner_sa.size);
    }
    fprintf(qbe_out, "  %%buf =%c call $malloc(%c %%bytes)\n", ptr_c, ptr_c);
    fprintf(qbe_out, "  %%i_init =w copy 0\n");

    fprintf(qbe_out, "@loop_cond\n");
    fprintf(qbe_out, "  %%i =w phi @alloc_args %%i_init, @loop_body %%i_next\n");
    fprintf(qbe_out, "  %%cond =w csltw %%i, %%argc\n");
    fprintf(qbe_out, "  jnz %%cond, @loop_body, @loop_done\n");

    fprintf(qbe_out, "@loop_body\n");
    if (ptr_c == 'l') {
        fprintf(qbe_out, "  %%i_ext =l extuw %%i\n");
        fprintf(qbe_out, "  %%argv_off =l mul %%i_ext, %u\n", target_info->ptr_size);
        fprintf(qbe_out, "  %%argv_ptr =l add %%argv, %%argv_off\n");
        fprintf(qbe_out, "  %%cstr =l loadl %%argv_ptr\n");
        fprintf(qbe_out, "  %%slen_l =l call $strlen(l %%cstr)\n");
        fprintf(qbe_out, "  %%slen =w copy %%slen_l\n");
        fprintf(qbe_out, "  %%elem_off =l mul %%i_ext, %zu\n", inner_sa.size);
        fprintf(qbe_out, "  %%elem_ptr =l add %%buf, %%elem_off\n");
        fprintf(qbe_out, "  storel %%cstr, %%elem_ptr\n");
        fprintf(qbe_out, "  %%elem_len_ptr =l add %%elem_ptr, %u\n", target_info->ptr_size);
        fprintf(qbe_out, "  storew %%slen, %%elem_len_ptr\n");
    } else {
        fprintf(qbe_out, "  %%argv_off =w mul %%i, %u\n", target_info->ptr_size);
        fprintf(qbe_out, "  %%argv_ptr =w add %%argv, %%argv_off\n");
        fprintf(qbe_out, "  %%cstr =w loadw %%argv_ptr\n");
        fprintf(qbe_out, "  %%slen =w call $strlen(w %%cstr)\n");
        fprintf(qbe_out, "  %%elem_off =w mul %%i, %zu\n", inner_sa.size);
        fprintf(qbe_out, "  %%elem_ptr =w add %%buf, %%elem_off\n");
        fprintf(qbe_out, "  storew %%cstr, %%elem_ptr\n");
        fprintf(qbe_out, "  %%elem_len_ptr =w add %%elem_ptr, %u\n", target_info->ptr_size);
        fprintf(qbe_out, "  storew %%slen, %%elem_len_ptr\n");
    }
    fprintf(qbe_out, "  %%i_next =w add %%i, 1\n");
    fprintf(qbe_out, "  jmp @loop_cond\n");

    fprintf(qbe_out, "@loop_done\n");
    fprintf(qbe_out, "  store%c %%buf, %%args\n", ptr_c);
    fprintf(qbe_out, "  %%args_len_ptr =%c add %%args, %u\n", ptr_c, target_info->ptr_size);
    fprintf(qbe_out, "  storew %%argc, %%args_len_ptr\n");
    fprintf(qbe_out, "  jmp @call_main\n");

    fprintf(qbe_out, "@call_main\n");
    fprintf(qbe_out, "  %%buf_phi =%c phi @empty_args %%buf_empty, @loop_done %%buf\n", ptr_c);
    if (is_void_ret) {
        fprintf(qbe_out, "  call $"SV_format"(:t%" PRIu64 " %%args)\n", SV_v_args(main_fn->fn_raw_name), outer_type_id);
    } else {
        fprintf(qbe_out, "  %%ret =w call $"SV_format"(:t%" PRIu64 " %%args)\n", SV_v_args(main_fn->fn_raw_name), outer_type_id);
    }
    fprintf(qbe_out, "  %%need_free =w cne%c %%buf_phi, 0\n", ptr_c);
    fprintf(qbe_out, "  jnz %%need_free, @free_buf, @done\n");

    fprintf(qbe_out, "@free_buf\n");
    fprintf(qbe_out, "  call $free(%c %%buf_phi)\n", ptr_c);

    fprintf(qbe_out, "@done\n");
    if (is_void_ret) {
        fprintf(qbe_out, "  ret 0\n");
    } else {
        fprintf(qbe_out, "  ret %%ret\n");
    }
    fprintf(qbe_out, "}\n");
}

static void mir_instr_alloc_to_qbe(
    const MIR_instr* restrict instr,
    FILE* restrict qbe_out,
    const TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info
) {
    switch (instr->type) {
        case MIR_TY__ALLOC_STACK: {
            if (is_qbe_void_type(&instr->info.alloc_stack.type, nct)) {
                break;
            }
            const SizeAlign sa = calc_size_of(&instr->info.alloc_stack.type, nct, target_info);
            const SV val_st_sz = reg_size_to_letter(target_info->ptr_size);
            fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" alloc%zu %zu\n", instr->info.alloc_stack.dest, SV_v_args(val_st_sz), sa.align, sa.size);
            break;
        }
        case MIR_TY__READ_PTR_COPY:
        case MIR_TY__READ_PTR_MOVE: {
            if (is_qbe_void_type(&instr->info.read_ptr.value_type, nct)) {
                break;
            }
            if (is_aggregate(&instr->info.read_ptr.value_type, instr->info.read_ptr.read_size, nct)) {
                const SizeAlign sa = calc_size_of(&instr->info.read_ptr.value_type, nct, target_info);
                fprintf(qbe_out, "  %%v%" PRIu64 " =l alloc%zu %zu\n",
                        instr->info.read_ptr.dest, sa.align, sa.size);
            }
            break;
        }
        case MIR_TY__STRUCT_INIT: {
            const TC_structdef* sd = &nct->structs.array[instr->info.struct_init.struct_type_id];
            if (sd->layout.size == 0) {
                break;
            }
            const SV rg = reg_size_to_letter(target_info->ptr_size);
            fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" alloc%u %u\n", instr->info.struct_init.dest, SV_v_args(rg), sd->layout.align, sd->layout.size); // ptr
            break;
        }
        case MIR_TY__MAKE_ARRAY: {
            const MIR_temporal_id dest = instr->info.make_array.dest;
            const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
            if (instr->info.make_array.is_heap) {
                const SizeAlign list_sa = calc_size_of(&instr->info.make_array.array_type, nct, target_info);
                fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" alloc%zu %zu\n", dest, SV_v_args(ptr_reg), list_sa.align, list_sa.size);
            } else {
                const SizeAlign arr_sa = calc_size_of(&instr->info.make_array.array_type, nct, target_info);
                fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" alloc%zu %zu\n", dest, SV_v_args(ptr_reg), arr_sa.align, arr_sa.size);
            }
            break;
        }
        case MIR_TY__MAKE_ENUM: {
            if (nct->enums.array[instr->info.make_enum.enum_type_id].has_backing_type) {
                break;
            }
            const SizeAlign e_sa = instr->info.make_enum.sa;
            const SV rg = reg_size_to_letter(target_info->ptr_size);
            fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" alloc%zu %zu\n", instr->info.make_enum.dest, SV_v_args(rg), e_sa.align, e_sa.size); // ptr
            break;
        }
        case MIR_TY__CAST: {
            if (instr->info.cast.from_type.ty == TC_TY_Array && instr->info.cast.to_type.ty == TC_TY_Slice) {
                const SizeAlign sa = calc_size_of(&instr->info.cast.to_type, nct, target_info);
                const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
                fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" alloc%zu %zu\n",
                        instr->info.cast.dest, SV_v_args(ptr_reg), sa.align, sa.size);
            }
            break;
        }
        case MIR_TY__BUILTIN_CALL: {
            if (instr->info.builtin_call.has_dest) {
                const TC_typeid* ret_t = &instr->info.builtin_call.ret_type;
                const SizeAlign sa = calc_size_of(ret_t, nct, target_info);
                if (!is_qbe_void_type(ret_t, nct) && is_aggregate(ret_t, sa.size, nct)) {
                    const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
                    fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" alloc%zu %zu\n",
                            instr->info.builtin_call.dest, SV_v_args(ptr_reg), sa.align, sa.size);
                }
            }
            break;
        }
        case MIR_TY__SUBSLICE: {
            const SizeAlign sa = calc_size_of(&instr->info.subslice.result_type, nct, target_info);
            const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
            fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" alloc%zu %zu\n",
                    instr->info.subslice.dest, SV_v_args(ptr_reg), sa.align, sa.size);
            break;
        }
        default: {
            break;
        }
    }
}

void mir_instr_to_qbe(const MIR_func* restrict fn, const MIR_instr* restrict instr, FILE* restrict qbe_out, const TC_TypeTable* restrict nct, const TargetInfo* restrict target_info, TC_typeid_LIST* restrict qbe_mat_needing_types, SVList* restrict string_const_data) {
    switch (instr->type) {
        case MIR_TY__INVALID: INTERNAL_ERROR("MIR_TY__INVALID")
        case MIR_TY__ALLOC_STACK: {
            // const SizeAlign sa = calc_size_of(&instr->info.alloc_stack.type, nct, target_info);
            // const SV val_st_sz = reg_size_to_letter(target_info->ptr_size);
            // fprintf(qbe_out, "  %%v%lu ="SV_format" alloc%lu %lu\n", instr->info.alloc_stack.dest, SV_v_args(val_st_sz), sa.align, sa.size);
            break;
        }
        case MIR_TY__ALLOC_HEAP: {
            const SizeAlign elem_sa = calc_size_of(&instr->info.alloc_heap.type, nct, target_info);
            const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
            if (instr->info.alloc_heap.use_size_temp) {
                fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" call $malloc("SV_format" %%v%" PRIu64 ")\n",
                        instr->info.alloc_heap.dest, SV_v_args(ptr_reg), SV_v_args(ptr_reg), instr->info.alloc_heap.size);
            } else {
                fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" call $malloc("SV_format" %zu)\n",
                        instr->info.alloc_heap.dest, SV_v_args(ptr_reg), SV_v_args(ptr_reg), elem_sa.size);
            }
            break;
        }
        case MIR_TY__CONST_INT: {
            // const SizeAlign sa = calc_size_of(&instr->info.const_int.type, nct, target_info);
            // const SV val_st_sz = reg_size_to_letter(sa.size);
            const char val_ty = qbe_val_type(&instr->info.const_int.type, nct, target_info);
            fprintf(qbe_out, "  %%v%" PRIu64 " =%c copy %" PRId64 "\n", instr->info.const_int.dest, val_ty, instr->info.const_int.val);
            break;
        }
        case MIR_TY__CONST_FLOAT: {
            const SizeAlign sa = calc_size_of(&instr->info.const_float.type, nct, target_info);
            SV val_st_sz;
            if (sa.size == 8) {
                val_st_sz = (SV) {.start = "d", .len = 1};
            } else {
                val_st_sz = (SV) {.start = "s", .len = 1};
            }
            fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" copy "SV_format"_%.17g\n",
                    instr->info.const_float.dest,
                    SV_v_args(val_st_sz),
                    SV_v_args(val_st_sz),
                    instr->info.const_float.val);
            break;
        }
        case MIR_TY__LOAD_PTR_TO_CONST_STRING: {
            const SV ptr_size = reg_size_to_letter(target_info->ptr_size);
            fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" copy $str%zu\n", instr->info.load_ptr_const_string.dest, SV_v_args(ptr_size), string_const_data->len);
            SVList_push(string_const_data, instr->info.load_ptr_const_string.str_val);
            break;
        }
        case MIR_TY__MOVE:
        case MIR_TY__COPY: {
            if (is_qbe_void_type(&instr->info.move.type, nct)) {
                break;
            }
            const char val_ty = qbe_val_type(&instr->info.move.type, nct, target_info);
            fprintf(qbe_out, "  %%v%" PRIu64 " =%c copy %%v%" PRIu64 "\n", instr->info.move.dest, val_ty, instr->info.move.src);
            break;
        }
        case MIR_TY__LOAD: {
            if (is_qbe_void_type(&instr->info.load.type, nct)) {
                break;
            }
            char ck[2];
            qbe_fn_call_type(&instr->info.load.type, nct, target_info, ck);
            SV rs;
            if (ck[0] == ' ') {
                rs = (SV) {.start = &ck[1], .len = 1};
            } else {
                rs = (SV) {.start = ck, .len = 2};
            }
            const char val_ty = qbe_val_type(&instr->info.load.type, nct, target_info);
            fprintf(qbe_out, "  %%v%" PRIu64 " =%c load"SV_format" %%v%" PRIu64 "\n",
                    instr->info.load.dest, val_ty, SV_v_args(rs), instr->info.load.slot);
            break;
        }
        case MIR_TY__STORE_INIT:
        case MIR_TY__STORE_ASSIGN: {
            if (is_qbe_void_type(&instr->info.store.val_type, nct)) {
                break;
            }
            const SizeAlign sa = calc_size_of(&instr->info.store.val_type, nct, target_info);
            const bool is_aggregate_v = is_aggregate(&instr->info.store.val_type, sa.size, nct);
            if (instr->info.store.is_val_stack && is_aggregate_v) { // instr->info.store.is_val_stack
                fprintf(qbe_out, "  blit %%v%" PRIu64 ", %%v%" PRIu64 ", %zu\n", instr->info.store.val, instr->info.store.ptr, sa.size);
            } else {
                const char st_ty = qbe_store_type(&instr->info.store.val_type, nct, target_info);
                fprintf(qbe_out, "  store%c %%v%" PRIu64 ", %%v%" PRIu64 "\n", st_ty, instr->info.store.val, instr->info.store.ptr);
            }

            break;
        }
        case MIR_TY__READ_PTR_COPY:
        case MIR_TY__READ_PTR_MOVE: {
            if (is_qbe_void_type(&instr->info.read_ptr.value_type, nct)) {
                break;
            }
            const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
            if (instr->info.read_ptr.offset != 0) {
                fprintf(qbe_out, "  %%rp%" PRIu64 "_ptr ="SV_format" add %%v%" PRIu64 ", %" PRIu64 "\n",
                        instr->info.read_ptr.dest, SV_v_args(ptr_reg),
                        instr->info.read_ptr.ptr, instr->info.read_ptr.offset);
            }
            // load or blit
            if (is_aggregate(&instr->info.read_ptr.value_type, instr->info.read_ptr.read_size, nct)) {
                // const SizeAlign sa = calc_size_of(&instr->info.read_ptr.value_type, nct, target_info);
                // fprintf(qbe_out, "  %%v%lu =l alloc%lu %lu\n",
                //         instr->info.read_ptr.dest, sa.align, sa.size);
                if (instr->info.read_ptr.offset != 0) {
                    fprintf(qbe_out, "  blit %%rp%" PRIu64 "_ptr, %%v%" PRIu64 ", %" PRIu64 "\n",
                            instr->info.read_ptr.dest, instr->info.read_ptr.dest, instr->info.read_ptr.read_size);
                } else {
                    fprintf(qbe_out, "  blit %%v%" PRIu64 ", %%v%" PRIu64 ", %" PRIu64 "\n",
                            instr->info.read_ptr.ptr, instr->info.read_ptr.dest, instr->info.read_ptr.read_size);
                }
            } else {
                char ck[2];
                qbe_fn_call_type(&instr->info.read_ptr.value_type, nct, target_info, ck);
                SV rs;
                if (ck[0] == ' ') {
                    rs = (SV) {.start = &ck[1], .len = 1};
                } else {
                    rs = (SV) {.start = ck, .len = 2};
                }
                const char val_ty = qbe_val_type(&instr->info.read_ptr.value_type, nct, target_info);
                if (instr->info.read_ptr.offset != 0) {
                    fprintf(qbe_out, "  %%v%" PRIu64 " =%c load"SV_format" %%rp%" PRIu64 "_ptr\n",
                            instr->info.read_ptr.dest, val_ty, SV_v_args(rs), instr->info.read_ptr.dest);
                } else {
                    fprintf(qbe_out, "  %%v%" PRIu64 " =%c load"SV_format" %%v%" PRIu64 "\n",
                            instr->info.read_ptr.dest, val_ty, SV_v_args(rs), instr->info.read_ptr.ptr);
                }
            }
            break;
        }
        case MIR_TY__REF_OF: {
            if ((instr->info.ref_of.type.ty == TC_TY_Ref || instr->info.ref_of.type.ty == TC_TY_MutRef) &&
                is_qbe_void_type(instr->info.ref_of.type.info.contained, nct)) {
                fprintf(qbe_out, "  %%v%" PRIu64 " =l copy 0\n", instr->info.ref_of.dest);
                break;
            }
            // already stack slot -> just copy
            fprintf(qbe_out, "  %%v%" PRIu64 " =l copy %%v%" PRIu64 "\n", instr->info.ref_of.dest, instr->info.ref_of.src);
            break;
        }
        case MIR_TY__CALC_PTR: {
            if (instr->info.calc_ptr.has_index) {
                fprintf(qbe_out, "  %%ccp%" PRIu64 "c0 =l extuw %%v%" PRIu64 "\n", instr->info.calc_ptr.dest, instr->info.calc_ptr.index);
                fprintf(qbe_out, "  %%ccp%" PRIu64 "c1 =l mul %%ccp%" PRIu64 "c0, %" PRIu64 "\n", instr->info.calc_ptr.dest, instr->info.calc_ptr.dest, instr->info.calc_ptr.scale);
                if (instr->info.calc_ptr.offset == 0) {
                    fprintf(qbe_out, "  %%v%" PRIu64 " =l add %%v%" PRIu64 ", %%ccp%" PRIu64 "c1\n", instr->info.calc_ptr.dest, instr->info.calc_ptr.base, instr->info.calc_ptr.dest);
                } else {
                    fprintf(qbe_out, "  %%ccp%" PRIu64 "c2 =l add %%v%" PRIu64 ", %%ccp%" PRIu64 "c1\n", instr->info.calc_ptr.dest, instr->info.calc_ptr.base, instr->info.calc_ptr.dest);
                    fprintf(qbe_out, "  %%v%" PRIu64 " =l add %%ccp%" PRIu64 "c2, %" PRIu64 "\n", instr->info.calc_ptr.dest, instr->info.calc_ptr.dest, instr->info.calc_ptr.offset);
                }
            } else if (instr->info.calc_ptr.offset == 0) {
                fprintf(qbe_out, "  %%v%" PRIu64 " =l copy %%v%" PRIu64 "\n", instr->info.calc_ptr.dest, instr->info.calc_ptr.base);
            } else {
                fprintf(qbe_out, "  %%v%" PRIu64 " =l add %%v%" PRIu64 ", %" PRIu64 "\n", instr->info.calc_ptr.dest, instr->info.calc_ptr.base, instr->info.calc_ptr.offset);
            }
            break;
        }
        case MIR_TY__STRUCT_INIT: {

            const TC_structdef* sd = &nct->structs.array[instr->info.struct_init.struct_type_id];
            if (sd->layout.size == 0) {
                break;
            }

            // const SV rg = reg_size_to_letter(target_info->ptr_size);
            // fprintf(qbe_out, "  %%v%lu ="SV_format" alloc%u %u\n", instr->info.struct_init.dest, SV_v_args(rg), sd->layout.align, sd->layout.size); // ptr

            for (size_t f = 0; f < instr->info.struct_init.fields.len; f++) {
                if (is_qbe_void_type(&sd->fields.array[f].type, nct)) {
                    continue;
                }
                const MIR_struct_init_field field = instr->info.struct_init.fields.array[f];

                fprintf(qbe_out, "  %%si%" PRIu64 "off%zu =l add %%v%" PRIu64 ", %u\n", instr->info.struct_init.dest, f, instr->info.struct_init.dest, field.offset);

                const SizeAlign sa = calc_size_of(&sd->fields.array[f].type, nct, target_info);
                if (is_aggregate(&sd->fields.array[f].type, sa.size, nct)) {
                    fprintf(qbe_out, "  blit %%v%" PRIu64 ", %%si%" PRIu64 "off%zu, %zu\n", field.temp, instr->info.struct_init.dest, f, sa.size);
                } else {
                    const char st_ty = qbe_store_type(&sd->fields.array[f].type, nct, target_info);
                    fprintf(qbe_out, "  store%c %%v%" PRIu64 ", %%si%" PRIu64 "off%zu\n", st_ty, field.temp, instr->info.struct_init.dest, f);
                }

            }

            break;
        }
         case MIR_TY__MAKE_ARRAY: {
            const MIR_temporal_id dest = instr->info.make_array.dest;
            const size_t count = instr->info.make_array.items.len;
            const SizeAlign item_sa = calc_size_of(&instr->info.make_array.item_type, nct, target_info);
            const size_t total_bytes = count * item_sa.size;
            const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
            const bool item_is_aggregate = is_aggregate(&instr->info.make_array.item_type, item_sa.size, nct);
            const bool item_is_void = is_qbe_void_type(&instr->info.make_array.item_type, nct) || item_sa.size == 0;
            if (instr->info.make_array.is_heap) {
                // allocate heap buffer for elements: %ma<dest>_buf =l call $malloc(l <bytes>)
                fprintf(qbe_out, "  %%ma%" PRIu64 "_buf ="SV_format" call $malloc("SV_format" %zu)\n", dest, SV_v_args(ptr_reg), SV_v_args(ptr_reg), total_bytes);
                // store or blit each item into %ma<dest>_buf + i * item_sa.size
                if (!item_is_void) {
                    for (size_t i = 0; i < count; i++) {
                        const MIR_temporal_id item_temp = instr->info.make_array.items.array[i];
                        const size_t byte_offset = i * item_sa.size;
                        if (byte_offset == 0) {
                            if (item_is_aggregate) {
                                fprintf(qbe_out, "  blit %%v%" PRIu64 ", %%ma%" PRIu64 "_buf, %zu\n", item_temp, dest, item_sa.size);
                            } else {
                                const char st_ty = qbe_store_type(&instr->info.make_array.item_type, nct, target_info);
                                fprintf(qbe_out, "  store%c %%v%" PRIu64 ", %%ma%" PRIu64 "_buf\n", st_ty, item_temp, dest);
                            }
                        } else {
                            fprintf(qbe_out, "  %%ma%" PRIu64 "_el%zu ="SV_format" add %%ma%" PRIu64 "_buf, %zu\n", dest, i, SV_v_args(ptr_reg), dest, byte_offset);
                            if (item_is_aggregate) {
                                fprintf(qbe_out, "  blit %%v%" PRIu64 ", %%ma%" PRIu64 "_el%zu, %zu\n", item_temp, dest, i, item_sa.size);
                            } else {
                                const char st_ty = qbe_store_type(&instr->info.make_array.item_type, nct, target_info);
                                fprintf(qbe_out, "  store%c %%v%" PRIu64 ", %%ma%" PRIu64 "_el%zu\n", st_ty, item_temp, dest, i);
                            }
                        }
                    }
                }
                // allocate stack header { ptr, len, cap } of size ptr_size + 4 + 4
                // const SizeAlign list_sa = calc_size_of(&instr->info.make_array.array_type, nct, target_info);
                // fprintf(qbe_out, "  %%v%lu ="SV_format" alloc%lu %lu\n", dest, SV_v_args(ptr_reg), list_sa.align, list_sa.size);
                // store heap data ptr at offset 0
                fprintf(qbe_out, "  store"SV_format" %%ma%" PRIu64 "_buf, %%v%" PRIu64 "\n", SV_v_args(ptr_reg), dest, dest);
                // store len (Uint32) at offset ptr_size and cap (Uint32) at offset ptr_size + 4
                fprintf(qbe_out, "  %%ma%" PRIu64 "_len_val =w copy %zu\n", dest, count);
                fprintf(qbe_out, "  %%ma%" PRIu64 "_len_ptr ="SV_format" add %%v%" PRIu64 ", %u\n", dest, SV_v_args(ptr_reg), dest, target_info->ptr_size);
                fprintf(qbe_out, "  storew %%ma%" PRIu64 "_len_val, %%ma%" PRIu64 "_len_ptr\n", dest, dest);
                fprintf(qbe_out, "  %%ma%" PRIu64 "_cap_ptr ="SV_format" add %%v%" PRIu64 ", %u\n", dest, SV_v_args(ptr_reg), dest, target_info->ptr_size + 4);
                fprintf(qbe_out, "  storew %%ma%" PRIu64 "_len_val, %%ma%" PRIu64 "_cap_ptr\n", dest, dest);
            } else if (!item_is_void) {
                // stack array (TC_TY_Array)
                // const SizeAlign arr_sa = calc_size_of(&instr->info.make_array.array_type, nct, target_info);
                // fprintf(qbe_out, "  %%v%lu ="SV_format" alloc%lu %lu\n", dest, SV_v_args(ptr_reg), arr_sa.align, arr_sa.size);
                for (size_t i = 0; i < count; i++) {
                    const MIR_temporal_id item_temp = instr->info.make_array.items.array[i];
                    const size_t byte_offset = i * item_sa.size;
                    if (byte_offset == 0) {
                        if (item_is_aggregate) {
                            fprintf(qbe_out, "  blit %%v%" PRIu64 ", %%v%" PRIu64 ", %zu\n", item_temp, dest, item_sa.size);
                        } else {
                            const char st_ty = qbe_store_type(&instr->info.make_array.item_type, nct, target_info);
                            fprintf(qbe_out, "  store%c %%v%" PRIu64 ", %%v%" PRIu64 "\n", st_ty, item_temp, dest);
                        }
                    } else {
                        fprintf(qbe_out, "  %%ma%" PRIu64 "_el%zu ="SV_format" add %%v%" PRIu64 ", %zu\n", dest, i, SV_v_args(ptr_reg), dest, byte_offset);
                        if (item_is_aggregate) {
                            fprintf(qbe_out, "  blit %%v%" PRIu64 ", %%ma%" PRIu64 "_el%zu, %zu\n", item_temp, dest, i, item_sa.size);
                        } else {
                            const char st_ty = qbe_store_type(&instr->info.make_array.item_type, nct, target_info);
                            fprintf(qbe_out, "  store%c %%v%" PRIu64 ", %%ma%" PRIu64 "_el%zu\n", st_ty, item_temp, dest, i);
                        }
                    }
                }
            }
            break;
        }
        case MIR_TY__MAKE_ENUM: {
            const TC_enumdef edef = nct->enums.array[instr->info.make_enum.enum_type_id];
            if (edef.has_backing_type) {
                const TC_typeid bt = {
                    .ty = TC_TY_Primitive,
                    .info.primitive = edef.backing_type
                };
                const char val_ty = qbe_val_type(&bt, nct, target_info);
                const TC_enumdef_variant* var = &edef.variants.array[instr->info.make_enum.variant_idx];
                if (edef.backing_type == TC_Primitive__Float32 || edef.backing_type == TC_Primitive__Float64) {
                    fprintf(qbe_out, "  %%v%" PRIu64 " =%c copy %c_%.17g\n",
                            instr->info.make_enum.dest, val_ty, val_ty, var->backing_val.float_val);
                } else if (edef.backing_type >= TC_Primitive__Int8 && edef.backing_type <= TC_Primitive__Int64) {
                    fprintf(qbe_out, "  %%v%" PRIu64 " =%c copy %" PRId64 "\n",
                            instr->info.make_enum.dest, val_ty, var->backing_val.signed_val);
                } else {
                    fprintf(qbe_out, "  %%v%" PRIu64 " =%c copy %" PRIu64 "\n",
                            instr->info.make_enum.dest, val_ty, var->backing_val.unsigned_val);
                }
                break;
            }

            const SizeAlign e_sa = instr->info.make_enum.sa;
            // const SV rg = reg_size_to_letter(target_info->ptr_size);
            // fprintf(qbe_out, "  %%v%lu ="SV_format" alloc%lu %lu\n", instr->info.make_enum.dest, SV_v_args(rg), e_sa.align, e_sa.size); // ptr

            // discriminant
            const SV ds_s = reg_size_to_letter(edef.discriminant_size);
            const char ds_c = edef.discriminant_size == 8 ? 'l' : 'w';
            fprintf(qbe_out, "  %%me_disc%" PRIu64 " =%c copy %" PRIu64 "\n", instr->info.make_enum.dest, ds_c, instr->info.make_enum.variant_idx);
            fprintf(qbe_out, "  store"SV_format" %%me_disc%" PRIu64 ", %%v%" PRIu64 "\n", SV_v_args(ds_s), instr->info.make_enum.dest, instr->info.make_enum.dest);

            const TC_enumdef_variant edefv = edef.variants.array[instr->info.make_enum.variant_idx];

            size_t acc_size = (edef.discriminant_size + e_sa.align - 1) & ~(e_sa.align - 1);
            for (size_t v = 0; v < edefv.values_len; v++) {
                const SizeAlign sa = calc_size_of(&edefv.values[v], nct, target_info);
                acc_size = (acc_size + sa.align - 1) & ~(sa.align - 1);

                if (!is_qbe_void_type(&edefv.values[v], nct) && sa.size > 0) {
                    fprintf(qbe_out, "  %%ei%" PRIu64 "off%zu =l add %%v%" PRIu64 ", %zu\n", instr->info.make_enum.dest, v, instr->info.make_enum.dest, acc_size);

                    const MIR_temporal_id arg = instr->info.make_enum.args.array[v];

                    if (is_aggregate(&edefv.values[v], sa.size, nct)) {
                        fprintf(qbe_out, "  blit %%v%" PRIu64 ", %%ei%" PRIu64 "off%zu, %zu\n", arg, instr->info.make_enum.dest, v, sa.size);
                    } else {
                        const char st_ty = qbe_store_type(&edefv.values[v], nct, target_info);
                        fprintf(qbe_out, "  store%c %%v%" PRIu64 ", %%ei%" PRIu64 "off%zu\n", st_ty, arg, instr->info.make_enum.dest, v);
                    }
                }

                acc_size += sa.size;

            }

            break;
        }
        case MIR_TY__MAKE_ENUM_FROM_VALUE: {
            mir_instr_make_enum_from_value_to_qbe(instr, qbe_out, nct, target_info, string_const_data);
            break;
        }
        case MIR_TY__CAST: {
            TC_typeid from_type = instr->info.cast.from_type;
            TC_typeid to_type = instr->info.cast.to_type;
            if (from_type.ty == TC_TY_Enum && nct != NULL && from_type.info.type_id < nct->enums.len &&
                nct->enums.array[from_type.info.type_id].has_backing_type) {
                from_type = (TC_typeid){
                    .ty = TC_TY_Primitive,
                    .info.primitive = nct->enums.array[from_type.info.type_id].backing_type
                };
            }
            if (to_type.ty == TC_TY_Enum && nct != NULL && to_type.info.type_id < nct->enums.len &&
                nct->enums.array[to_type.info.type_id].has_backing_type) {
                to_type = (TC_typeid){
                    .ty = TC_TY_Primitive,
                    .info.primitive = nct->enums.array[to_type.info.type_id].backing_type
                };
            }
            if (from_type.ty == TC_TY_Primitive && to_type.ty == TC_TY_Primitive) {
                const TC_primitive_classification from = tc_primitive_classification(from_type.info.primitive);
                const TC_primitive_classification to = tc_primitive_classification(to_type.info.primitive);

                fprintf(qbe_out, "  %%v%" PRIu64 " =", instr->info.cast.dest);

                if (from.is_float_primitive && to.is_float_primitive) {
                    if (from.primitive_byte_size == 8 && to.primitive_byte_size == 4) {
                        fprintf(qbe_out, "s truncd %%v%" PRIu64 "\n", instr->info.cast.src);
                    } else if (from.primitive_byte_size == 4 && to.primitive_byte_size == 8) {
                        fprintf(qbe_out, "d exts %%v%" PRIu64 "\n", instr->info.cast.src);
                    } else if (from.primitive_byte_size == to.primitive_byte_size) {
                        fprintf(qbe_out, "%c copy %%v%" PRIu64 "\n", qbe_val_type(&to_type, nct, target_info), instr->info.cast.src);
                    } else {
                        INTERNAL_ERROR()
                    }
                } else if (to_type.info.primitive == TC_Primitive__Bool) {
                    const char tc = qbe_val_type(&from_type, nct, target_info);
                    if (tc == 's') {
                        fprintf(qbe_out, "w cnes %%v%" PRIu64 ", s_0\n", instr->info.cast.src);
                    } else if (tc == 'd') {
                        fprintf(qbe_out, "w cned %%v%" PRIu64 ", d_0\n", instr->info.cast.src);
                    } else {
                        fprintf(qbe_out, "w cne%c %%v%" PRIu64 ", 0\n", tc, instr->info.cast.src);
                    }
                } else if (!from.is_float_primitive && to.is_float_primitive) {
                    const char singed = from.is_signed_int_primitive ? 's' : 'u';
                    const char tc = qbe_val_type(&from_type, nct, target_info);
                    const char to_c = qbe_val_type(&to_type, nct, target_info);

                    fprintf(qbe_out, "%c %c%ctof %%v%" PRIu64 "\n", to_c, singed, tc, instr->info.cast.src);
                } else if (from.is_float_primitive && !to.is_float_primitive) {
                    const char tc = qbe_val_type(&from_type, nct, target_info);
                    const char to_c = qbe_val_type(&to_type, nct, target_info);
                    const char singed = to.is_signed_int_primitive ? 's' : 'u';

                    fprintf(qbe_out, "%c %cto%ci %%v%" PRIu64 "\n", to_c, tc, singed, instr->info.cast.src);
                } else { // into to int

                    // narrowing
                    if (from.primitive_byte_size > to.primitive_byte_size) {
                        if (to.primitive_byte_size < 4) {
                            // emit
                            const char sign = to.is_signed_int_primitive ? 's' : 'u';
                            const char size = to.primitive_byte_size == 1 ? 'b' : 'h';
                            fprintf(qbe_out, "w ext%c%c", sign, size);
                        } else if (to.primitive_byte_size == 4) {
                            fprintf(qbe_out, "w copy");
                        }
                    } else if (from.primitive_byte_size == to.primitive_byte_size) {

                        const char size = to.primitive_byte_size == 8 ? 'l' : 'w';
                        fprintf(qbe_out, "%c copy", size);
                    } else { // widening

                        const char size = to.primitive_byte_size == 8 ? 'l' : 'w';
                        const char sign = from.is_signed_int_primitive ? 's' : 'u';
                        char vsize;
                        switch (from.primitive_byte_size) {
                            case 1: {
                                vsize = 'b';
                                break;
                            }
                            case 2: {
                                vsize = 'h';
                                break;
                            }
                            case 4: {
                                vsize = 'w';
                                break;
                            }
                            case 8: {
                                vsize = 'l';
                                break;
                            }
                            default: INTERNAL_ERROR()
                        }
                        fprintf(qbe_out, "%c ext%c%c", size, sign, vsize); // issues
                    }


                    fprintf(qbe_out, " %%v%" PRIu64 "\n", instr->info.cast.src);
                }

            } else if (
                (instr->info.cast.from_type.ty == TC_TY_MutRef && instr->info.cast.to_type.ty == TC_TY_Ref) ||
                (instr->info.cast.from_type.ty == TC_TY_MutSlice && instr->info.cast.to_type.ty == TC_TY_Slice) ||
                (instr->info.cast.from_type.ty == TC_TY_List &&
                 (instr->info.cast.to_type.ty == TC_TY_Slice || instr->info.cast.to_type.ty == TC_TY_MutSlice)) ||
                ((instr->info.cast.from_type.ty == TC_TY_MutRef || instr->info.cast.from_type.ty == TC_TY_Ref) &&
                 instr->info.cast.from_type.info.contained->ty == TC_TY_List &&
                 (instr->info.cast.to_type.ty == TC_TY_Slice || instr->info.cast.to_type.ty == TC_TY_MutSlice))
            ) {
                const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
                fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" copy %%v%" PRIu64 "\n",
                        instr->info.cast.dest, SV_v_args(ptr_reg), instr->info.cast.src);
            } else if (instr->info.cast.from_type.ty == TC_TY_Array && instr->info.cast.to_type.ty == TC_TY_Slice) {
                const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
                const MIR_temporal_id dest = instr->info.cast.dest;
                const MIR_temporal_id src = instr->info.cast.src;
                const size_t len = instr->info.cast.from_type.info.t_array.array_size;
                fprintf(qbe_out, "  store"SV_format" %%v%" PRIu64 ", %%v%" PRIu64 "\n", SV_v_args(ptr_reg), src, dest);
                fprintf(qbe_out, "  %%cast%" PRIu64 "_len_val =w copy %zu\n", dest, len);
                fprintf(qbe_out, "  %%cast%" PRIu64 "_len_ptr ="SV_format" add %%v%" PRIu64 ", %u\n",
                        dest, SV_v_args(ptr_reg), dest, target_info->ptr_size);
                fprintf(qbe_out, "  storew %%cast%" PRIu64 "_len_val, %%cast%" PRIu64 "_len_ptr\n", dest, dest);
            } else {
                INTERNAL_ERROR()
            }
            break;
        }
        case MIR_TY__OP_BINOP: {
            if (instr->info.binop.type.ty != TC_TY_Primitive) {
                INTERNAL_ERROR()
            }
            const char val_ty = qbe_val_type(&instr->info.binop.type, nct, target_info);
            SV op = {0};
            switch (instr->info.binop.op) {
                case MIR_BINOP_ADD: { op = (SV) {.start="add", .len=3}; break; }
                case MIR_BINOP_SUB: { op = (SV) {.start="sub", .len=3}; break; }
                case MIR_BINOP_MUL: { op = (SV) {.start="mul", .len=3}; break; }

                case MIR_BINOP_DIV: {
                    switch (instr->info.binop.type.info.primitive) {
                        case TC_Primitive__Int8:
                        case TC_Primitive__Int16:
                        case TC_Primitive__Int32:
                        case TC_Primitive__Int64:
                        case TC_Primitive__Float32:
                        case TC_Primitive__Float64: {
                            op = (SV) {.start="div", .len=3};
                            break;
                        }
                        case TC_Primitive__Uint8:
                        case TC_Primitive__Uint16:
                        case TC_Primitive__Uint32:
                        case TC_Primitive__Uint64:
                        case TC_Primitive__Char:
                        case TC_Primitive__Bool: {
                            op = (SV) {.start="udiv", .len=4};
                            break;
                        }
                    }

                    break;
                }
                case MIR_BINOP_MOD: {
                    switch (instr->info.binop.type.info.primitive) {
                        case TC_Primitive__Int8:
                        case TC_Primitive__Int16:
                        case TC_Primitive__Int32:
                        case TC_Primitive__Int64:
                        case TC_Primitive__Float32:
                        case TC_Primitive__Float64: {
                            op = (SV) {.start="rem", .len=3};
                            break;
                        }
                        case TC_Primitive__Uint8:
                        case TC_Primitive__Uint16:
                        case TC_Primitive__Uint32:
                        case TC_Primitive__Uint64:
                        case TC_Primitive__Char:
                        case TC_Primitive__Bool: {
                            op = (SV) {.start="urem", .len=4};
                            break;
                        }
                    }
                    break;
                }
                // case MIR_BINOP_POW: { op = (SV) {.start="pow", .len=3}; break; }

                case MIR_BINOP_POW:
                case MIR_BINOP_BIT_AND:
                case MIR_BINOP_BIT_OR:
                case MIR_BINOP_BIT_XOR:
                case MIR_BINOP_SHL:
                case MIR_BINOP_SHR: { UNIMPLEMENTED() }
                default: { UNREACHABLE() }
            }
            fprintf(qbe_out, "  %%v%" PRIu64 " =%c "SV_format" %%v%" PRIu64 ", %%v%" PRIu64 "\n", instr->info.binop.dest, val_ty, SV_v_args(op), instr->info.binop.a, instr->info.binop.b);
            break;
        }
        case MIR_TY__OP_CMP: {
            if (instr->info.cmp.type.ty != TC_TY_Primitive) INTERNAL_ERROR()

            fprintf(qbe_out, "  %%v%" PRIu64 " =w c", instr->info.cmp.dest);

            if (instr->info.cmp.cmp_kind != MIR_CMP_EQ && instr->info.cmp.cmp_kind != MIR_CMP_NOT_EQ) {
                switch (instr->info.cmp.type.info.primitive) {
                    case TC_Primitive__Int8:
                    case TC_Primitive__Int16:
                    case TC_Primitive__Int32:
                    case TC_Primitive__Int64: {
                        fprintf(qbe_out, "s");
                        break;
                    }
                    case TC_Primitive__Uint8:
                    case TC_Primitive__Uint16:
                    case TC_Primitive__Uint32:
                    case TC_Primitive__Uint64:
                    case TC_Primitive__Char:
                    case TC_Primitive__Bool: {
                        fprintf(qbe_out, "u");
                        break;
                    }

                    case TC_Primitive__Float32:
                    case TC_Primitive__Float64: {
                        // nothing
                        break;
                    }
                }
            }

            switch (instr->info.cmp.cmp_kind) {
                case MIR_CMP_EQ: {
                    fprintf(qbe_out, "eq");
                    break;
                }
                case MIR_CMP_NOT_EQ: {
                    fprintf(qbe_out, "ne");
                    break;
                }
                case MIR_CMP_LESS: {
                    fprintf(qbe_out, "lt");
                    break;
                }
                case MIR_CMP_LESS_EQ: {
                    fprintf(qbe_out, "le");
                    break;
                }
                case MIR_CMP_GREATER: {
                    fprintf(qbe_out, "gt");
                    break;
                }
                case MIR_CMP_GREATER_EQ: {
                    fprintf(qbe_out, "ge");
                    break;
                }
            }

            const char rg = qbe_val_type(&instr->info.cmp.type, nct, target_info);
            fprintf(qbe_out, "%c ", rg);

            fprintf(qbe_out, "%%v%" PRIu64 ", %%v%" PRIu64 "\n", instr->info.cmp.a, instr->info.cmp.b);

            break;
        }
        case MIR_TY__BRANCH: {
            fprintf(qbe_out, "  jnz %%v%" PRIu64 ", @block_%" PRIu64 ", @block_%" PRIu64 "\n", instr->info.branch.cond, instr->info.branch.branch_true, instr->info.branch.branch_false);
            break;
        }
        case MIR_TY__JUMP: {
            fprintf(qbe_out, "  jmp @block_%" PRIu64 "\n", instr->info.jump.target_block);
            break;
        }
        case MIR_TY__CALL: {
            const bool ret_is_void = is_qbe_void_type(&instr->info.call.ret_type, nct);
            char ext_op[6];
            const bool needs_ext = !ret_is_void && instr->info.call.has_dest && qbe_subword_ext_op(&instr->info.call.ret_type, nct, ext_op);
            if (!ret_is_void && instr->info.call.has_dest) {
                if (needs_ext) {
                    fprintf(qbe_out, "  %%v%" PRIu64 "_raw =", instr->info.call.dest);
                } else {
                    fprintf(qbe_out, "  %%v%" PRIu64 " =", instr->info.call.dest);
                }
                write_type(&instr->info.call.ret_type, nct, qbe_mat_needing_types, qbe_out, target_info);
            } else if (!ret_is_void) {
                static uint64_t discarded_call_counter = 0;
                fprintf(qbe_out, "  %%_discard_call_%" PRIu64 " =", discarded_call_counter++);
                write_type(&instr->info.call.ret_type, nct, qbe_mat_needing_types, qbe_out, target_info);
            } else {
                fprintf(qbe_out, "  ");
            }
            fprintf(qbe_out, "call $"SV_format" (", SV_v_args(instr->info.call.raw_name));
            bool first_arg = true;
            for (size_t n = 0; n < instr->info.call.args.len; n++) {
                if (instr->info.call.is_variadic && n == instr->info.call.variadic_start_idx) {
                    if (!first_arg) {
                        fprintf(qbe_out, ", ");
                    }
                    fprintf(qbe_out, "...");
                    first_arg = false;
                }
                if (is_qbe_void_type(&instr->info.call.arg_types.array[n], nct)) {
                    continue;
                }
                if (!first_arg) {
                    fprintf(qbe_out, ", ");
                }
                first_arg = false;
                write_type(&instr->info.call.arg_types.array[n], nct, qbe_mat_needing_types, qbe_out, target_info);

                fprintf(qbe_out, " %%v%" PRIu64, instr->info.call.args.array[n]);
            }
            if (instr->info.call.is_variadic && instr->info.call.variadic_start_idx == instr->info.call.args.len) {
                if (!first_arg) {
                    fprintf(qbe_out, ", ");
                }
                fprintf(qbe_out, "...");
            }
            fprintf(qbe_out, ")\n");
            if (needs_ext) {
                fprintf(qbe_out, "  %%v%" PRIu64 " =w %s %%v%" PRIu64 "_raw\n", instr->info.call.dest, ext_op, instr->info.call.dest);
            }
            break;
        }
        case MIR_TY__BUILTIN_CALL: {
            mir_instr_builtin_call_to_qbe(instr, qbe_out, nct, target_info, qbe_mat_needing_types, string_const_data);
            break;
        }
        case MIR_TY__INDIRECT_CALL: {
            UNIMPLEMENTED()
        }
        case MIR_TY__RETURN: {
            if (fn != NULL && fn->has_ret && is_qbe_void_type(&fn->ret_type, nct)) {
                fprintf(qbe_out, "  ret\n");
            } else {
                fprintf(qbe_out, "  ret %%v%" PRIu64 "\n", instr->info.return_val.val);
            }
            break;
        }
        case MIR_TY__RETURN_VOID: {
            fprintf(qbe_out, "  ret\n");
            break;
        }
        case MIR_TY__PHI: {
            if (is_qbe_void_type(&instr->info.phi.type, nct)) {
                break;
            }
            SV rg;
            if (instr->info.phi.type.ty == TC_TY_Ref
                || instr->info.phi.type.ty == TC_TY_MutRef
                || instr->info.phi.type.ty == TC_TY_List
                || instr->info.phi.type.ty == TC_TY_Slice
                || instr->info.phi.type.ty == TC_TY_MutSlice
                || instr->info.phi.type.ty == TC_TY_Box
            ) {
                rg = reg_size_to_letter(target_info->ptr_size);
            } else if (instr->info.phi.type.ty == TC_TY_Primitive ||
                (instr->info.phi.type.ty == TC_TY_Enum && nct != NULL &&
                instr->info.phi.type.info.type_id < nct->enums.len &&
                nct->enums.array[instr->info.phi.type.info.type_id].has_backing_type)
            ) {
                const char vt = qbe_val_type(&instr->info.phi.type, nct, target_info);

                static const char w_ch[] = "w";
                static const char l_ch[] = "l";
                static const char s_ch[] = "s";
                static const char d_ch[] = "d";

                // static const char w_ch = 'w', l_ch = 'l', s_ch = 's', d_ch = 'd';
                const char* p_ch = vt == 'l' ? l_ch : (vt == 's' ? s_ch : (vt == 'd' ? d_ch : w_ch));
                rg = (SV){ .start = p_ch, .len = 1 };
            } else {
                rg = (SV) {.start="a", 1}; // to make compiler satisfied
                UNIMPLEMENTED()
            }
            fprintf(qbe_out, "  %%v%" PRIu64 " ="SV_format" phi ", instr->info.phi.dest, SV_v_args(rg));
            for (size_t n = 0; n < instr->info.phi.args.len; n++) {
                fprintf(qbe_out, "@block_%" PRIu64 " %%v%" PRIu64, instr->info.phi.args.array[n].block_id, instr->info.phi.args.array[n].temp);
                if (n + 1 != instr->info.phi.args.len) {
                    fprintf(qbe_out, ", ");
                }
            }
            fprintf(qbe_out, "\n");
            break;
        }
        case MIR_TY__DROP: {
            mir_instr_drop_to_qbe(fn, instr, qbe_out, nct, target_info);
            break;
        }
        case MIR_TY__BOUNDS_CHECK: {
            mir_instr_bounds_check_to_qbe(instr, qbe_out, target_info, string_const_data);
            break;
        }
        case MIR_TY__SLICE_BOUNDS_CHECK: {
            mir_instr_slice_bounds_check_to_qbe(instr, qbe_out, target_info, string_const_data);
            break;
        }
        case MIR_TY__SUBSLICE: {
            const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
            const MIR_temporal_id dest = instr->info.subslice.dest;
            if (instr->info.subslice.elem_size == 0) {
                fprintf(qbe_out, "  store"SV_format" %%v%" PRIu64 ", %%v%" PRIu64 "\n",
                        SV_v_args(ptr_reg), instr->info.subslice.base_ptr, dest);
            } else {
                if (target_info->ptr_size == 8) {
                    fprintf(qbe_out, "  %%sub%" PRIu64 "_start_ext =l extuw %%v%" PRIu64 "\n",
                            dest, instr->info.subslice.start);
                } else {
                    fprintf(qbe_out, "  %%sub%" PRIu64 "_start_ext ="SV_format" copy %%v%" PRIu64 "\n",
                            dest, SV_v_args(ptr_reg), instr->info.subslice.start);
                }
                fprintf(qbe_out, "  %%sub%" PRIu64 "_off ="SV_format" mul %%sub%" PRIu64 "_start_ext, %" PRIu64 "\n",
                        dest, SV_v_args(ptr_reg), dest, instr->info.subslice.elem_size);
                fprintf(qbe_out, "  %%sub%" PRIu64 "_ptr ="SV_format" add %%v%" PRIu64 ", %%sub%" PRIu64 "_off\n",
                        dest, SV_v_args(ptr_reg), instr->info.subslice.base_ptr, dest);
                fprintf(qbe_out, "  store"SV_format" %%sub%" PRIu64 "_ptr, %%v%" PRIu64 "\n",
                        SV_v_args(ptr_reg), dest, dest);
            }
            fprintf(qbe_out, "  %%sub%" PRIu64 "_len =w sub %%v%" PRIu64 ", %%v%" PRIu64 "\n",
                    dest, instr->info.subslice.end, instr->info.subslice.start);
            fprintf(qbe_out, "  %%sub%" PRIu64 "_len_ptr ="SV_format" add %%v%" PRIu64 ", %u\n",
                    dest, SV_v_args(ptr_reg), dest, target_info->ptr_size);
            fprintf(qbe_out, "  storew %%sub%" PRIu64 "_len, %%sub%" PRIu64 "_len_ptr\n",
                    dest, dest);
            break;
        }
    }
}
