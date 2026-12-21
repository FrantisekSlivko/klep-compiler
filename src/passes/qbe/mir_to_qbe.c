#include "mir_to_qbe.h"

#include <inttypes.h>

#include "mir.h"
#include "utils.h"
#include "passes/type_utils.h"
#include "passes/typechecking/utils.h"


// todo: question, when Slice<> List<> are passed by value, what happens?

bool is_reg_t(const TC_typeid* restrict t, uint64_t* restrict id_out, const TC_typeid_LIST* restrict qbe_mat_needing_types) {
    for (size_t n = 0; n < qbe_mat_needing_types->len; n++) {
        if (is_type_eq(t, &qbe_mat_needing_types->array[n])) {
            *id_out = n;
            return true;
        }
    }
    return false;
}

SV reg_size_to_letter(const uint64_t align) {
    switch (align) {
        case 1: {
            return (SV) {.start = "b", .len = 1};
        }
        case 2: {
            return (SV) {.start = "h", .len = 1};
        }
        case 4: {
            return (SV) {.start = "w", .len = 1};
        }
        case 8: {
            return (SV) {.start = "l", .len = 1};
        }
        default: {
            INTERNAL_ERROR()
        }
    }
}


void write_type(const TC_typeid* restrict t, const TC_TypeTable* restrict nct, TC_typeid_LIST* restrict qbe_mat_needing_types, FILE* restrict qbe_out, const TargetInfo* restrict target_info) {
    if (t->ty == TC_TY_Void) INTERNAL_ERROR()
    if (t->ty == TC_TY_Enum && nct != NULL && t->info.type_id < nct->enums.len &&
        nct->enums.array[t->info.type_id].has_backing_type) {
        const TC_typeid bt = {
            .ty = TC_TY_Primitive,
            .info.primitive = nct->enums.array[t->info.type_id].backing_type,
        };
        write_type(&bt, nct, qbe_mat_needing_types, qbe_out, target_info);
        return;
    }
    if (t->ty == TC_TY_Primitive) {
        switch (t->info.primitive) {
            case TC_Primitive__Int8: { fprintf(qbe_out, "sb "); return; }
            case TC_Primitive__Int16: { fprintf(qbe_out, "sh "); return; }
            case TC_Primitive__Int32: { fprintf(qbe_out, "w "); return; }
            case TC_Primitive__Int64: { fprintf(qbe_out, "l "); return; }

            case TC_Primitive__Uint8: { fprintf(qbe_out, "ub "); return; }
            case TC_Primitive__Uint16: { fprintf(qbe_out, "uh "); return; }
            case TC_Primitive__Uint32: { fprintf(qbe_out, "w "); return; }
            case TC_Primitive__Uint64: { fprintf(qbe_out, "l "); return; }

            case TC_Primitive__Float32: { fprintf(qbe_out, "s "); return; }
            case TC_Primitive__Float64: { fprintf(qbe_out, "d "); return; }

            case TC_Primitive__Char: { fprintf(qbe_out, "ub "); return; }
            case TC_Primitive__Bool: { fprintf(qbe_out, "ub "); return; }
        }
        return;
    }

    if (t->ty == TC_TY_Ref || t->ty == TC_TY_MutRef || t->ty == TC_TY_Box) {
        const SV p = reg_size_to_letter(target_info->ptr_size);
        fprintf(qbe_out, SV_format" ", SV_v_args(p));
        return;
    }


    uint64_t id = 0;
    if (is_reg_t(t, &id, qbe_mat_needing_types)) {
        fprintf(qbe_out, ":t%" PRIu64 " ", id);
        return;
    }
    INTERNAL_ERROR()
    // id = qbe_mat_needing_types->len;
    // TC_typeid_LIST_push(qbe_mat_needing_types, *t);
    // fprintf(qbe_out, ":t%lu ", id);
}

static void emit_qbe_field_members(
    const TC_typeid* restrict t,
    const TC_TypeTable* restrict nct,
    const TC_typeid_LIST* restrict qbe_mat_needing_types,
    FILE* restrict qbe_out,
    const TargetInfo* restrict target_info,
    bool* restrict emitted_any
) {
    switch (t->ty) {
        case TC_TY_Void:
            INTERNAL_ERROR("void in struct field");
        case TC_TY_Primitive:
        case TC_TY_Ref:
        case TC_TY_MutRef:
        case TC_TY_Box:
        case TC_TY_External_Type: {
            if (*emitted_any) fprintf(qbe_out, ", ");
            fprintf(qbe_out, "%c", qbe_store_type(t, nct, target_info));
            *emitted_any = true;
            break;
        }
        case TC_TY_Slice:
        case TC_TY_MutSlice: {
            const char ptr_letter = target_info->ptr_size == 8 ? 'l' : 'w';
            if (*emitted_any) fprintf(qbe_out, ", ");
            fprintf(qbe_out, "%c, w", ptr_letter);
            *emitted_any = true;
            break;
        }
        case TC_TY_List: {
            const char ptr_letter = target_info->ptr_size == 8 ? 'l' : 'w';
            if (*emitted_any) fprintf(qbe_out, ", ");
            fprintf(qbe_out, "%c, w, w", ptr_letter);
            *emitted_any = true;
            break;
        }
        case TC_TY_Array: {
            for (uint64_t i = 0; i < t->info.t_array.array_size; i++) {
                emit_qbe_field_members(t->info.t_array.contained, nct, qbe_mat_needing_types, qbe_out, target_info, emitted_any);
            }
            break;
        }
        case TC_TY_Enum: {
            if (nct != NULL && t->info.type_id < nct->enums.len &&
                nct->enums.array[t->info.type_id].has_backing_type) {
                if (*emitted_any) fprintf(qbe_out, ", ");
                fprintf(qbe_out, "%c", qbe_store_type(t, nct, target_info));
                *emitted_any = true;
                break;
            }
            [[fallthrough]];
        }
        // fallthrough for non-primitive enum
        case TC_TY_Struct: {
            if (is_qbe_void_type(t, nct)) {
                break;
            }
            uint64_t id = 0;
            if (!is_reg_t(t, &id, qbe_mat_needing_types)) {
                INTERNAL_ERROR("unregistered struct/enum field type in mir_type_prereg");
            }
            if (*emitted_any) fprintf(qbe_out, ", ");
            fprintf(qbe_out, ":t%" PRIu64, id);
            *emitted_any = true;
            break;
        }
    }
}

void mir_type_prereg(const TC_typeid* restrict t, const TC_TypeTable* restrict nct, TC_typeid_LIST* restrict qbe_mat_needing_types, khash_t(sv_u64_map)* restrict identifier_map, FILE* restrict qbe_out, const TargetInfo* restrict target_info) {
    const SizeAlign sa = calc_size_of(t, nct, target_info);
    const uint64_t align = sa.align == 0 ? 1 : sa.align;
    fprintf(qbe_out, "type :t%zu = align %" PRIu64 " { ", qbe_mat_needing_types->len, align);
    if (t->ty == TC_TY_Struct) {
        const TC_structdef* sd = &nct->structs.array[t->info.type_id];
        bool emitted_any = false;
        for (size_t f = 0; f < sd->fields.len; f++) {
            emit_qbe_field_members(&sd->fields.array[f].type, nct, qbe_mat_needing_types, qbe_out, target_info, &emitted_any);
        }
        if (!emitted_any) {
            fprintf(qbe_out, "b 0");
        }
    } else if (t->ty == TC_TY_List || t->ty == TC_TY_Slice || t->ty == TC_TY_MutSlice || t->ty == TC_TY_Array) {
        bool emitted_any = false;
        emit_qbe_field_members(t, nct, qbe_mat_needing_types, qbe_out, target_info, &emitted_any);
        if (!emitted_any) {
            fprintf(qbe_out, "b 0");
        }
    } else {
        fprintf(qbe_out, "b %zu", sa.size);
    }
    fprintf(qbe_out, " }\n");
    TC_typeid_LIST_push(qbe_mat_needing_types, *t);
}

static void mir_type_prereg_deps(
    const TC_typeid* restrict t,
    const TC_TypeTable* restrict nct,
    TC_typeid_LIST* restrict qbe_mat_needing_types,
    khash_t(sv_u64_map)* restrict identifier_map,
    FILE* restrict qbe_out,
    const TargetInfo* restrict target_info
) {
    if (is_qbe_void_type(t, nct)) {
        return;
    }
    if (t->ty != TC_TY_Struct && t->ty != TC_TY_Enum &&
        t->ty != TC_TY_List && t->ty != TC_TY_Slice && t->ty != TC_TY_MutSlice &&
        t->ty != TC_TY_Array) {
        return;
    }
    if (t->ty == TC_TY_Enum && nct != NULL && t->info.type_id < nct->enums.len &&
        nct->enums.array[t->info.type_id].has_backing_type) {
        return;
    }
    uint64_t existing_id = 0;
    if (is_reg_t(t, &existing_id, qbe_mat_needing_types)) {
        return;
    }
    if (t->ty == TC_TY_Struct) {
        const TC_structdef* sd = &nct->structs.array[t->info.type_id];
        for (size_t f = 0; f < sd->fields.len; f++) {
            mir_type_prereg_deps(&sd->fields.array[f].type, nct, qbe_mat_needing_types, identifier_map, qbe_out, target_info);
        }
    } else if (t->ty == TC_TY_Array) {
        mir_type_prereg_deps(t->info.t_array.contained, nct, qbe_mat_needing_types, identifier_map, qbe_out, target_info);
    } else if (t->ty == TC_TY_List || t->ty == TC_TY_Slice || t->ty == TC_TY_MutSlice) {
        mir_type_prereg_deps(t->info.contained, nct, qbe_mat_needing_types, identifier_map, qbe_out, target_info);
    }
    mir_type_prereg(t, nct, qbe_mat_needing_types, identifier_map, qbe_out, target_info);
}

static bool tc_type_uses_struct(const TC_typeid* restrict t, const size_t struct_id) {
    switch (t->ty) {
        case TC_TY_Struct:
            return t->info.type_id == struct_id;
        case TC_TY_Array:
            return tc_type_uses_struct(t->info.t_array.contained, struct_id);
        case TC_TY_Ref:
        case TC_TY_MutRef:
        case TC_TY_Box:
        case TC_TY_Slice:
        case TC_TY_MutSlice:
        case TC_TY_List:
            return tc_type_uses_struct(t->info.contained, struct_id);
        default:
            return false;
    }
}

static bool mir_funcs_use_struct(const MIR_func_LIST* restrict mir_funcs, const size_t struct_id) {
    for (size_t f = 0; f < mir_funcs->len; f++) {
        const MIR_func* fn = &mir_funcs->array[f];
        if (fn->has_ret && tc_type_uses_struct(&fn->ret_type, struct_id)) {
            return true;
        }
        for (size_t a = 0; a < fn->args.len; a++) {
            if (tc_type_uses_struct(&fn->args.array[a].type, struct_id)) {
                return true;
            }
        }
    }
    return false;
}

void mir_types_preregister(const TC_TypeTable* restrict nct, const MIR_func_LIST* restrict mir_funcs, TC_typeid_LIST* restrict qbe_mat_needing_types, khash_t(sv_u64_map)* restrict identifier_map, FILE* restrict qbe_out, const TargetInfo* restrict target_info) {
    for (size_t n = 0; n < nct->structs.len; n++) {
        if (nct->structs.array[n].is_builtin && !mir_funcs_use_struct(mir_funcs, n)) {
            continue;
        }
        const TC_typeid t = (TC_typeid) {
            .ty = TC_TY_Struct,
            .info.type_id = n
        };
        mir_type_prereg_deps(&t, nct, qbe_mat_needing_types, identifier_map, qbe_out, target_info);
    }
    for (size_t n = 0; n < nct->enums.len; n++) {
        if (nct->enums.array[n].has_backing_type) {
            continue;
        }
        const TC_typeid t = (TC_typeid) {
            .ty = TC_TY_Enum,
            .info.type_id = n
        };
        mir_type_prereg_deps(&t, nct, qbe_mat_needing_types, identifier_map, qbe_out, target_info);
    }
    for (size_t f = 0; f < mir_funcs->len; f++) {
        const MIR_func* fn = &mir_funcs->array[f];
        if (fn->has_ret) {
            mir_type_prereg_deps(&fn->ret_type, nct, qbe_mat_needing_types, identifier_map, qbe_out, target_info);
        }
        for (size_t a = 0; a < fn->args.len; a++) {
            mir_type_prereg_deps(&fn->args.array[a].type, nct, qbe_mat_needing_types, identifier_map, qbe_out, target_info);
        }
        for (size_t b = 0; b < fn->blocks.len; b++) {
            const MIR_block* block = &fn->blocks.array[b];
            for (size_t i = 0; i < block->instructions.len; i++) {
                const MIR_instr* instr = &block->instructions.array[i];
                if (instr->type == MIR_TY__CALL) {
                    if (instr->info.call.ret_type.ty != TC_TY_Void) {
                        mir_type_prereg_deps(&instr->info.call.ret_type, nct, qbe_mat_needing_types, identifier_map, qbe_out, target_info);
                    }
                    for (size_t a = 0; a < instr->info.call.arg_types.len; a++) {
                        mir_type_prereg_deps(&instr->info.call.arg_types.array[a], nct, qbe_mat_needing_types, identifier_map, qbe_out, target_info);
                    }
                }
            }
        }
    }
}

void mir_instr_to_qbe(const MIR_func* restrict fn, const MIR_instr* restrict instr, FILE* restrict qbe_out, const TC_TypeTable* restrict nct, const TargetInfo* restrict target_info, TC_typeid_LIST* restrict qbe_mat_needing_types, SVList* restrict string_const_data);
static void mir_instr_alloc_to_qbe(const MIR_instr* restrict instr, FILE* restrict qbe_out, const TC_TypeTable* restrict nct, const TargetInfo* restrict target_info);
static void mir_instr_builtin_call_to_qbe(const MIR_instr* restrict instr, FILE* restrict qbe_out, const TC_TypeTable* restrict nct, const TargetInfo* restrict target_info, TC_typeid_LIST* restrict qbe_mat_needing_types, SVList* restrict string_const_data);
static void mir_instr_make_enum_from_value_to_qbe(const MIR_instr* restrict instr, FILE* restrict qbe_out, const TC_TypeTable* restrict nct, const TargetInfo* restrict target_info, SVList* restrict string_const_data);
static void mir_instr_bounds_check_to_qbe(const MIR_instr* restrict instr, FILE* restrict qbe_out, const TargetInfo* restrict target_info, SVList* restrict string_const_data);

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

void mir_fn_to_qbe(const MIR_func* restrict fn, const TC_TypeTable* restrict nct, TC_typeid_LIST* restrict qbe_mat_needing_types, khash_t(sv_u64_map)* restrict identifier_map, FILE* restrict qbe_out, const TargetInfo* restrict target_info, SVList* restrict global_string_const_table) {


    if (fn->is_main_entry) {
        fprintf(qbe_out, "\n\nexport function ");

        if (fn->has_ret && !is_qbe_void_type(&fn->ret_type, nct)) {
            write_type(&fn->ret_type, nct, qbe_mat_needing_types, qbe_out, target_info);
        }
        fprintf(qbe_out, "$main(");
    } else {
        fprintf(qbe_out, "\n\nfunction ");
        if (fn->has_ret && !is_qbe_void_type(&fn->ret_type, nct)) {
            write_type(&fn->ret_type, nct, qbe_mat_needing_types, qbe_out, target_info);

        }
        fprintf(qbe_out, "$"SV_format"(", SV_v_args(fn->fn_raw_name));
    }


    bool first_arg = true;
    for (size_t n = 0; n < fn->args.len; n++) {
        if (is_qbe_void_type(&fn->args.array[n].type, nct)) {
            continue;
        }
        if (!first_arg) {
            fprintf(qbe_out, ", ");
        }
        first_arg = false;
        write_type(&fn->args.array[n].type, nct, qbe_mat_needing_types, qbe_out, target_info);
        char ext_op[6];
        if (qbe_subword_ext_op(&fn->args.array[n].type, nct, ext_op)) {
            fprintf(qbe_out, "%%v%zu_raw", n+1);
        } else {
            fprintf(qbe_out, "%%v%zu", n+1);
        }
    }
    fprintf(qbe_out, ") {\n");

    if (fn->blocks.len > 0) {
        fprintf(qbe_out, "@block_0\n");
        for (size_t n = 0; n < fn->args.len; n++) {
            if (is_qbe_void_type(&fn->args.array[n].type, nct)) {
                continue;
            }
            char ext_op[6];
            if (qbe_subword_ext_op(&fn->args.array[n].type, nct, ext_op)) {
                fprintf(qbe_out, "  %%v%zu =w %s %%v%zu_raw\n", n+1, ext_op, n+1);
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
                mir_instr_to_qbe(fn, &fn->blocks.array[block_id].instructions.array[i], qbe_out, nct, target_info, qbe_mat_needing_types, global_string_const_table);
            }
        }
    }

    fprintf(qbe_out, "}\n");
}

static bool is_aggregate(const TC_typeid* restrict t, const size_t size, const TC_TypeTable* restrict nct) {
    if (t != NULL && t->ty == TC_TY_Enum && nct != NULL && t->info.type_id < nct->enums.len &&
        nct->enums.array[t->info.type_id].has_backing_type) {
        return false;
    }
    const TC_type_ty ty = t->ty;
    return size > 8 ||
                ty == TC_TY_Struct ||
                ty == TC_TY_Enum ||
                ty == TC_TY_Array ||
                ty == TC_TY_Slice ||
                ty == TC_TY_MutSlice ||
                ty == TC_TY_List
            ;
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
        case MIR_TY__DROP:
            break;
        case MIR_TY__BOUNDS_CHECK: {
            mir_instr_bounds_check_to_qbe(instr, qbe_out, target_info, string_const_data);
            break;
        }
    }
}

static uint64_t builtin_qbe_counter = 0;

typedef enum {
    BI_HELPER_LIST_PUSH = 0,
    BI_HELPER_LIST_RESERVE,
    BI_HELPER_INVALID_ENUM_PANIC,
} BuiltinHelperKind;

typedef struct {
    BuiltinHelperKind kind;
    bool is_agg;
    char val_ty;
    char st_ty;
    size_t elem_size;
} BuiltinHelperKey;

static BuiltinHelperKey* builtin_helpers = NULL;
static size_t builtin_helpers_len = 0;
static size_t builtin_helpers_cap = 0;

static void record_builtin_helper(const BuiltinHelperKey key) {
    for (size_t i = 0; i < builtin_helpers_len; i++) {
        const BuiltinHelperKey* k = &builtin_helpers[i];
        if (k->kind == key.kind && k->is_agg == key.is_agg && k->val_ty == key.val_ty &&
            k->st_ty == key.st_ty && k->elem_size == key.elem_size) {
            return;
        }
    }
    if (builtin_helpers_len == builtin_helpers_cap) {
        builtin_helpers_cap = (builtin_helpers_cap == 0) ? 8 : builtin_helpers_cap * 2;
        builtin_helpers = realloc(builtin_helpers, sizeof(BuiltinHelperKey) * builtin_helpers_cap);
        if (builtin_helpers == NULL) INTERNAL_ERROR("NULL REALLOC")
    }
    builtin_helpers[builtin_helpers_len++] = key;
}

void mir_emit_pending_builtin_helpers(FILE* restrict qbe_out, const TargetInfo* restrict target_info) {
    const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
    for (size_t i = 0; i < builtin_helpers_len; i++) {
        const BuiltinHelperKey k = builtin_helpers[i];
        if (k.kind == BI_HELPER_LIST_PUSH) {
            if (k.is_agg) {
                fprintf(qbe_out, "\nfunction $__klep_list_push_agg_%zu("SV_format" %%list_ptr, "SV_format" %%val) {\n",
                        k.elem_size, SV_v_args(ptr_reg), SV_v_args(ptr_reg));
            } else {
                fprintf(qbe_out, "\nfunction $__klep_list_push_%c_%c_%zu("SV_format" %%list_ptr, %c %%val) {\n",
                        k.val_ty, k.st_ty, k.elem_size, SV_v_args(ptr_reg), k.val_ty);
            }
            fprintf(qbe_out, "@entry\n");
            if (k.elem_size > 0) {
                fprintf(qbe_out, "  %%ptr ="SV_format" load"SV_format" %%list_ptr\n", SV_v_args(ptr_reg), SV_v_args(ptr_reg));
            }
            fprintf(qbe_out, "  %%len_ptr ="SV_format" add %%list_ptr, %u\n", SV_v_args(ptr_reg), target_info->ptr_size);
            fprintf(qbe_out, "  %%len =w loaduw %%len_ptr\n");
            fprintf(qbe_out, "  %%cap_ptr ="SV_format" add %%list_ptr, %u\n", SV_v_args(ptr_reg), target_info->ptr_size + 4);
            fprintf(qbe_out, "  %%cap =w loaduw %%cap_ptr\n");
            fprintf(qbe_out, "  %%need_grow =w ceqw %%len, %%cap\n");
            fprintf(qbe_out, "  jnz %%need_grow, @grow, @store\n");

            fprintf(qbe_out, "@grow\n");
            fprintf(qbe_out, "  %%dbl =w mul %%cap, 2\n");
            fprintf(qbe_out, "  %%is_zero =w ceqw %%cap, 0\n");
            fprintf(qbe_out, "  %%add4 =w mul %%is_zero, 4\n");
            fprintf(qbe_out, "  %%new_cap =w add %%dbl, %%add4\n");
            if (k.elem_size > 0) {
                fprintf(qbe_out, "  %%new_cap_l ="SV_format" extuw %%new_cap\n", SV_v_args(ptr_reg));
                fprintf(qbe_out, "  %%new_bytes ="SV_format" mul %%new_cap_l, %zu\n", SV_v_args(ptr_reg), k.elem_size);
                fprintf(qbe_out, "  %%new_ptr ="SV_format" call $realloc("SV_format" %%ptr, "SV_format" %%new_bytes)\n",
                        SV_v_args(ptr_reg), SV_v_args(ptr_reg), SV_v_args(ptr_reg));
                fprintf(qbe_out, "  store"SV_format" %%new_ptr, %%list_ptr\n", SV_v_args(ptr_reg));
            }
            fprintf(qbe_out, "  storew %%new_cap, %%cap_ptr\n");
            fprintf(qbe_out, "  jmp @store\n");

            fprintf(qbe_out, "@store\n");
            if (k.elem_size > 0) {
                fprintf(qbe_out, "  %%buf ="SV_format" phi @entry %%ptr, @grow %%new_ptr\n", SV_v_args(ptr_reg));
                fprintf(qbe_out, "  %%len_l ="SV_format" extuw %%len\n", SV_v_args(ptr_reg));
                fprintf(qbe_out, "  %%off ="SV_format" mul %%len_l, %zu\n", SV_v_args(ptr_reg), k.elem_size);
                fprintf(qbe_out, "  %%el ="SV_format" add %%buf, %%off\n", SV_v_args(ptr_reg));
                if (k.is_agg) {
                    fprintf(qbe_out, "  blit %%val, %%el, %zu\n", k.elem_size);
                } else {
                    fprintf(qbe_out, "  store%c %%val, %%el\n", k.st_ty);
                }
            }
            fprintf(qbe_out, "  %%new_len =w add %%len, 1\n");
            fprintf(qbe_out, "  storew %%new_len, %%len_ptr\n");
            fprintf(qbe_out, "  ret\n");
            fprintf(qbe_out, "}\n");
        } else if (k.kind == BI_HELPER_LIST_RESERVE) {
            fprintf(qbe_out, "\nfunction $__klep_list_reserve_%zu("SV_format" %%list_ptr, w %%min_cap) {\n",
                    k.elem_size, SV_v_args(ptr_reg));
            fprintf(qbe_out, "@entry\n");
            fprintf(qbe_out, "  %%cap_ptr ="SV_format" add %%list_ptr, %u\n", SV_v_args(ptr_reg), target_info->ptr_size + 4);
            fprintf(qbe_out, "  %%cap =w loaduw %%cap_ptr\n");
            fprintf(qbe_out, "  %%need_grow =w cugtw %%min_cap, %%cap\n");
            fprintf(qbe_out, "  jnz %%need_grow, @grow, @done\n");

            fprintf(qbe_out, "@grow\n");
            if (k.elem_size > 0) {
                fprintf(qbe_out, "  %%ptr ="SV_format" load"SV_format" %%list_ptr\n", SV_v_args(ptr_reg), SV_v_args(ptr_reg));
                fprintf(qbe_out, "  %%min_l ="SV_format" extuw %%min_cap\n", SV_v_args(ptr_reg));
                fprintf(qbe_out, "  %%new_bytes ="SV_format" mul %%min_l, %zu\n", SV_v_args(ptr_reg), k.elem_size);
                fprintf(qbe_out, "  %%new_ptr ="SV_format" call $realloc("SV_format" %%ptr, "SV_format" %%new_bytes)\n",
                        SV_v_args(ptr_reg), SV_v_args(ptr_reg), SV_v_args(ptr_reg));
                fprintf(qbe_out, "  store"SV_format" %%new_ptr, %%list_ptr\n", SV_v_args(ptr_reg));
            }
            fprintf(qbe_out, "  storew %%min_cap, %%cap_ptr\n");
            fprintf(qbe_out, "  jmp @done\n");

            fprintf(qbe_out, "@done\n");
            fprintf(qbe_out, "  ret\n");
            fprintf(qbe_out, "}\n");
        } else if (k.kind == BI_HELPER_INVALID_ENUM_PANIC) {
            fprintf(qbe_out, "\ndata $__klep_invalid_enum_fmt = { b \"runtime error: invalid enum value for %%s\\n\", b 0 }\n");
            fprintf(qbe_out, "function $__klep_invalid_enum_panic("SV_format" %%enum_name) {\n", SV_v_args(ptr_reg));
            fprintf(qbe_out, "@entry\n");
            fprintf(qbe_out, "  call $dprintf(w 2, "SV_format" $__klep_invalid_enum_fmt, ..., "SV_format" %%enum_name)\n",
                    SV_v_args(ptr_reg), SV_v_args(ptr_reg));
            fprintf(qbe_out, "  call $exit(w 1)\n");
            fprintf(qbe_out, "  ret\n");
            fprintf(qbe_out, "}\n");
        }
    }
    builtin_helpers_len = 0;
}

static size_t intern_qbe_sv(SVList* restrict string_const_data, const SV sv) {
    for (size_t i = 0; i < string_const_data->len; i++) {
        if (string_const_data->array[i].len == sv.len &&
            (sv.len == 0 || memcmp(string_const_data->array[i].start, sv.start, sv.len) == 0)) {
            return i;
        }
    }
    const size_t idx = string_const_data->len;
    SVList_push(string_const_data, sv);
    return idx;
}

static size_t intern_qbe_str(SVList* restrict string_const_data, const char* s) {
    return intern_qbe_sv(string_const_data, SV_from_str(s));
}

static void mir_instr_make_enum_from_value_to_qbe(
    const MIR_instr* restrict instr,
    FILE* restrict qbe_out,
    const TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    SVList* restrict string_const_data
) {
    const TC_enumdef* edef = &nct->enums.array[instr->info.make_enum_from_value.enum_type_id];
    const TC_typeid bt = {
        .ty = TC_TY_Primitive,
        .info.primitive = edef->backing_type
    };
    const char val_ty = qbe_val_type(&bt, nct, target_info);
    const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
    const uint64_t bid = builtin_qbe_counter++;

    for (size_t v = 0; v < edef->variants.len; v++) {
        const TC_enumdef_variant* var = &edef->variants.array[v];
        if (edef->backing_type == TC_Primitive__Float32 || edef->backing_type == TC_Primitive__Float64) {
            fprintf(qbe_out, "  %%mefv_%" PRIu64 "_cmp_%zu =w ceq%c %%v%" PRIu64 ", %c_%.17g\n",
                    bid, v, val_ty, instr->info.make_enum_from_value.src, val_ty, var->backing_val.float_val);
        } else if (edef->backing_type >= TC_Primitive__Int8 && edef->backing_type <= TC_Primitive__Int64) {
            fprintf(qbe_out, "  %%mefv_%" PRIu64 "_cmp_%zu =w ceq%c %%v%" PRIu64 ", %" PRId64 "\n",
                    bid, v, val_ty, instr->info.make_enum_from_value.src, var->backing_val.signed_val);
        } else {
            fprintf(qbe_out, "  %%mefv_%" PRIu64 "_cmp_%zu =w ceq%c %%v%" PRIu64 ", %" PRIu64 "\n",
                    bid, v, val_ty, instr->info.make_enum_from_value.src, var->backing_val.unsigned_val);
        }
        fprintf(qbe_out, "  jnz %%mefv_%" PRIu64 "_cmp_%zu, @mefv_%" PRIu64 "_ok, @mefv_%" PRIu64 "_next_%zu\n",
                bid, v, bid, bid, v);
        fprintf(qbe_out, "@mefv_%" PRIu64 "_next_%zu\n", bid, v);
    }

    record_builtin_helper((BuiltinHelperKey){
        .kind = BI_HELPER_INVALID_ENUM_PANIC,
        .is_agg = false,
        .val_ty = 'w',
        .st_ty = 'w',
        .elem_size = 0,
    });
    const size_t name_idx = intern_qbe_sv(string_const_data, edef->name.span.sv);
    fprintf(qbe_out, "  call $__klep_invalid_enum_panic("SV_format" $str%zu)\n",
            SV_v_args(ptr_reg), name_idx);

    fprintf(qbe_out, "@mefv_%" PRIu64 "_ok\n", bid);
    fprintf(qbe_out, "  %%v%" PRIu64 " =%c copy %%v%" PRIu64 "\n",
            instr->info.make_enum_from_value.dest, val_ty, instr->info.make_enum_from_value.src);
}

static void mir_instr_bounds_check_to_qbe(
    const MIR_instr* restrict instr,
    FILE* restrict qbe_out,
    const TargetInfo* restrict target_info,
    SVList* restrict string_const_data
) {
    const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
    const size_t loc_idx = intern_qbe_sv(string_const_data, instr->info.bounds_check.loc);
    if (instr->info.bounds_check.is_reverse) {
        fprintf(qbe_out, "  %%v%" PRIu64 " =w call $__klep_reverse_bounds_check(w %%v%" PRIu64 ", w %%v%" PRIu64 ", "SV_format" $str%zu, w %zu)\n",
                instr->info.bounds_check.dest,
                instr->info.bounds_check.len,
                instr->info.bounds_check.index,
                SV_v_args(ptr_reg),
                loc_idx,
                instr->info.bounds_check.loc.len);
    } else {
        fprintf(qbe_out, "  call $__klep_bounds_check(w %%v%" PRIu64 ", w %%v%" PRIu64 ", "SV_format" $str%zu, w %zu)\n",
                instr->info.bounds_check.len,
                instr->info.bounds_check.index,
                SV_v_args(ptr_reg),
                loc_idx,
                instr->info.bounds_check.loc.len);
    }
}

static const TC_typeid* builtin_list_elem_type(const MIR_instr* restrict instr) {
    const TC_typeid* mutref_t = &instr->info.builtin_call.arg_types.array[0];
    if (mutref_t->ty != TC_TY_MutRef || mutref_t->info.contained == NULL) {
        INTERNAL_ERROR("expected MutRef<List<T>> as first argument to list builtin")
    }
    const TC_typeid* list_t = mutref_t->info.contained;
    if (list_t->ty != TC_TY_List || list_t->info.contained == NULL) {
        INTERNAL_ERROR("expected List<T> inside MutRef for list builtin")
    }
    return list_t->info.contained;
}

static void mir_instr_builtin_call_to_qbe(
    const MIR_instr* restrict instr,
    FILE* restrict qbe_out,
    const TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    TC_typeid_LIST* restrict qbe_mat_needing_types,
    SVList* restrict string_const_data
) {
    (void)qbe_mat_needing_types;
    (void)string_const_data;
    const uint64_t bid = builtin_qbe_counter++;
    const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);

    switch (instr->info.builtin_call.kind) {
        case BUILTIN_NONE:
            INTERNAL_ERROR("BUILTIN_NONE in MIR_TY__BUILTIN_CALL")
        case BUILTIN_LIST_PUSH: {
            const MIR_temporal_id list_ptr = instr->info.builtin_call.args.array[0];
            const MIR_temporal_id val_temp = instr->info.builtin_call.args.array[1];
            const TC_typeid* elem_t = builtin_list_elem_type(instr);
            const SizeAlign elem_sa = calc_size_of(elem_t, nct, target_info);
            if (is_qbe_void_type(elem_t, nct) || elem_sa.size == 0) {
                fprintf(qbe_out, "  %%bi_%" PRIu64 "_len_ptr ="SV_format" add %%v%" PRIu64 ", %u\n",
                        bid, SV_v_args(ptr_reg), list_ptr, target_info->ptr_size);
                fprintf(qbe_out, "  %%bi_%" PRIu64 "_len =w loaduw %%bi_%" PRIu64 "_len_ptr\n", bid, bid);
                fprintf(qbe_out, "  %%bi_%" PRIu64 "_new_len =w add %%bi_%" PRIu64 "_len, 1\n", bid, bid);
                fprintf(qbe_out, "  storew %%bi_%" PRIu64 "_new_len, %%bi_%" PRIu64 "_len_ptr\n", bid, bid);
                break;
            }
            const bool elem_is_agg = is_aggregate(elem_t, elem_sa.size, nct);

            if (elem_is_agg) {
                record_builtin_helper((BuiltinHelperKey){
                    .kind = BI_HELPER_LIST_PUSH,
                    .is_agg = true,
                    .val_ty = 'l',
                    .st_ty = 'l',
                    .elem_size = elem_sa.size,
                });
                fprintf(qbe_out, "  call $__klep_list_push_agg_%zu("SV_format" %%v%" PRIu64 ", "SV_format" %%v%" PRIu64 ")\n",
                        elem_sa.size, SV_v_args(ptr_reg), list_ptr, SV_v_args(ptr_reg), val_temp);
            } else {
                const char val_ty = qbe_val_type(elem_t, nct, target_info);
                const char st_ty = qbe_store_type(elem_t, nct, target_info);
                record_builtin_helper((BuiltinHelperKey){
                    .kind = BI_HELPER_LIST_PUSH,
                    .is_agg = false,
                    .val_ty = val_ty,
                    .st_ty = st_ty,
                    .elem_size = elem_sa.size,
                });
                fprintf(qbe_out, "  call $__klep_list_push_%c_%c_%zu("SV_format" %%v%" PRIu64 ", %c %%v%" PRIu64 ")\n",
                        val_ty, st_ty, elem_sa.size, SV_v_args(ptr_reg), list_ptr, val_ty, val_temp);
            }
            break;
        }
        case BUILTIN_LIST_POP: {
            const MIR_temporal_id list_ptr = instr->info.builtin_call.args.array[0];
            const TC_typeid* elem_t = builtin_list_elem_type(instr);
            const SizeAlign elem_sa = calc_size_of(elem_t, nct, target_info);
            const bool elem_is_agg = is_aggregate(elem_t, elem_sa.size, nct);

            fprintf(qbe_out, "  %%bi_%" PRIu64 "_ptr ="SV_format" load"SV_format" %%v%" PRIu64 "\n",
                    bid, SV_v_args(ptr_reg), SV_v_args(ptr_reg), list_ptr);
            fprintf(qbe_out, "  %%bi_%" PRIu64 "_len_ptr ="SV_format" add %%v%" PRIu64 ", %u\n",
                    bid, SV_v_args(ptr_reg), list_ptr, target_info->ptr_size);
            fprintf(qbe_out, "  %%bi_%" PRIu64 "_len =w loaduw %%bi_%" PRIu64 "_len_ptr\n", bid, bid);
            fprintf(qbe_out, "  %%bi_%" PRIu64 "_new_len =w sub %%bi_%" PRIu64 "_len, 1\n", bid, bid);
            fprintf(qbe_out, "  storew %%bi_%" PRIu64 "_new_len, %%bi_%" PRIu64 "_len_ptr\n", bid, bid);

            if (instr->info.builtin_call.has_dest && !is_qbe_void_type(elem_t, nct) && elem_sa.size > 0) {
                const MIR_temporal_id dest = instr->info.builtin_call.dest;
                fprintf(qbe_out, "  %%bi_%" PRIu64 "_idx_l ="SV_format" extuw %%bi_%" PRIu64 "_new_len\n",
                        bid, SV_v_args(ptr_reg), bid);
                fprintf(qbe_out, "  %%bi_%" PRIu64 "_off ="SV_format" mul %%bi_%" PRIu64 "_idx_l, %zu\n",
                        bid, SV_v_args(ptr_reg), bid, elem_sa.size);
                fprintf(qbe_out, "  %%bi_%" PRIu64 "_el ="SV_format" add %%bi_%" PRIu64 "_ptr, %%bi_%" PRIu64 "_off\n",
                        bid, SV_v_args(ptr_reg), bid, bid);
                if (elem_is_agg) {
                    fprintf(qbe_out, "  blit %%bi_%" PRIu64 "_el, %%v%" PRIu64 ", %zu\n", bid, dest, elem_sa.size);
                } else {
                    char ck[2];
                    qbe_fn_call_type(elem_t, nct, target_info, ck);
                    SV rs;
                    if (ck[0] == ' ') {
                        rs = (SV){ .start = &ck[1], .len = 1 };
                    } else {
                        rs = (SV){ .start = ck, .len = 2 };
                    }
                    const char val_ty = qbe_val_type(elem_t, nct, target_info);
                    fprintf(qbe_out, "  %%v%" PRIu64 " =%c load"SV_format" %%bi_%" PRIu64 "_el\n",
                            dest, val_ty, SV_v_args(rs), bid);
                }
            }
            break;
        }
        case BUILTIN_LIST_CLEAR: {
            const MIR_temporal_id list_ptr = instr->info.builtin_call.args.array[0];
            fprintf(qbe_out, "  %%bi_%" PRIu64 "_len_ptr ="SV_format" add %%v%" PRIu64 ", %u\n",
                    bid, SV_v_args(ptr_reg), list_ptr, target_info->ptr_size);
            fprintf(qbe_out, "  storew 0, %%bi_%" PRIu64 "_len_ptr\n", bid);
            break;
        }
        case BUILTIN_LIST_RESERVE: {
            const MIR_temporal_id list_ptr = instr->info.builtin_call.args.array[0];
            const MIR_temporal_id min_cap = instr->info.builtin_call.args.array[1];
            const TC_typeid* elem_t = builtin_list_elem_type(instr);
            const SizeAlign elem_sa = calc_size_of(elem_t, nct, target_info);

            record_builtin_helper((BuiltinHelperKey){
                .kind = BI_HELPER_LIST_RESERVE,
                .is_agg = false,
                .val_ty = 'w',
                .st_ty = 'w',
                .elem_size = elem_sa.size,
            });
            fprintf(qbe_out, "  call $__klep_list_reserve_%zu("SV_format" %%v%" PRIu64 ", w %%v%" PRIu64 ")\n",
                    elem_sa.size, SV_v_args(ptr_reg), list_ptr, min_cap);
            break;
        }
        case BUILTIN_LIST_FROM_RAW: {
            if (instr->info.builtin_call.has_dest) {
                const MIR_temporal_id ptr = instr->info.builtin_call.args.array[0];
                const MIR_temporal_id len = instr->info.builtin_call.args.array[1];
                const MIR_temporal_id dest = instr->info.builtin_call.dest;
                fprintf(qbe_out, "  store"SV_format" %%v%" PRIu64 ", %%v%" PRIu64 "\n",
                        SV_v_args(ptr_reg), ptr, dest);
                fprintf(qbe_out, "  %%bi_%" PRIu64 "_len_ptr ="SV_format" add %%v%" PRIu64 ", %u\n",
                        bid, SV_v_args(ptr_reg), dest, target_info->ptr_size);
                fprintf(qbe_out, "  storew %%v%" PRIu64 ", %%bi_%" PRIu64 "_len_ptr\n", len, bid);
                fprintf(qbe_out, "  %%bi_%" PRIu64 "_cap_ptr ="SV_format" add %%v%" PRIu64 ", %u\n",
                        bid, SV_v_args(ptr_reg), dest, target_info->ptr_size + 4);
                fprintf(qbe_out, "  storew %%v%" PRIu64 ", %%bi_%" PRIu64 "_cap_ptr\n", len, bid);
            }
            break;
        }
    }
}

void mir_emit_type_def(const TC_typeid* t, const TC_TypeTable* nct, const TargetInfo* target_info, const khash_t(sv_u64_map)* identifier_map, FILE* restrict qbe_type_out);

// void mir_emit_type_table(const TC_typeid_LIST* restrict qbe_mat_needing_types, const TC_TypeTable* restrict nct, FILE* restrict qbe_type_out, const TargetInfo* restrict target_info, const khash_t(sv_u64_map)* restrict identifier_map) {
//
//     for (size_t n = 0; n < qbe_mat_needing_types->len; n++) {
//         const SizeAlign sa = calc_size_of(&qbe_mat_needing_types->array[n], nct, target_info);
//         fprintf(qbe_type_out, "type :t%lu = align %lu {", n, sa.align);
//
//         mir_emit_type_def(&qbe_mat_needing_types->array[n], nct, target_info, identifier_map, qbe_type_out);
//
//         const SV t_sv = format_TC_typeid(&qbe_mat_needing_types->array[n], identifier_map, nct);
//         fprintf(qbe_type_out, "} # '"SV_format"'\n", SV_v_args(t_sv));
//     }
//
// }

void mir_emit_type_def(const TC_typeid* t, const TC_TypeTable* nct, const TargetInfo* target_info, const khash_t(sv_u64_map)* identifier_map, FILE* restrict qbe_type_out) {
    switch (t->ty) {
        case TC_TY_Void: INTERNAL_ERROR()
        case TC_TY_Primitive: {
            write_type(t, nct, NULL, qbe_type_out, target_info);
            break;
        }
        case TC_TY_Struct:
            break;
        case TC_TY_Enum:
            break;
        case TC_TY_Ref:
        case TC_TY_MutRef: {
            const SV rg = reg_size_to_letter(target_info->ptr_size);
            fprintf(qbe_type_out, SV_format, SV_v_args(rg));
            break;
        }
        case TC_TY_Array:
            break;
        case TC_TY_List:
            break;
        case TC_TY_Box:
            break;
        case TC_TY_Slice:
        case TC_TY_MutSlice:
            break;
        case TC_TY_External_Type:
            break;
    }
}
