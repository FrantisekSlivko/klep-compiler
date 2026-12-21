#include "mir_to_qbe.h"
#include "qbe_internal.h"
#include "utils.h"

#include <inttypes.h>

#include "passes/type_utils.h"
#include "passes/typechecking/utils.h"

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
}

bool is_aggregate(const TC_typeid* restrict t, const size_t size, const TC_TypeTable* restrict nct) {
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
    (void)identifier_map;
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

void mir_emit_type_def(const TC_typeid* t, const TC_TypeTable* nct, const TargetInfo* target_info, const khash_t(sv_u64_map)* identifier_map, FILE* restrict qbe_type_out) {
    (void)identifier_map;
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
