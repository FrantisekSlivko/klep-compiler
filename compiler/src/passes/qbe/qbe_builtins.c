#include "mir_to_qbe.h"
#include "qbe_internal.h"
#include "utils.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "passes/type_utils.h"
#include "passes/typechecking/utils.h"

static uint64_t builtin_qbe_counter = 0;

typedef enum {
    BI_HELPER_LIST_PUSH = 0,
    BI_HELPER_LIST_RESERVE,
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

void mir_instr_make_enum_from_value_to_qbe(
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

    const size_t name_idx = intern_qbe_sv(string_const_data, edef->name.span.sv);
    fprintf(qbe_out, "  call $__klep_invalid_enum_panic("SV_format" $str%zu)\n",
            SV_v_args(ptr_reg), name_idx);

    fprintf(qbe_out, "@mefv_%" PRIu64 "_ok\n", bid);
    fprintf(qbe_out, "  %%v%" PRIu64 " =%c copy %%v%" PRIu64 "\n",
            instr->info.make_enum_from_value.dest, val_ty, instr->info.make_enum_from_value.src);
}

void mir_instr_bounds_check_to_qbe(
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

void mir_instr_slice_bounds_check_to_qbe(
    const MIR_instr* restrict instr,
    FILE* restrict qbe_out,
    const TargetInfo* restrict target_info,
    SVList* restrict string_const_data
) {
    const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
    const size_t loc_idx = intern_qbe_sv(string_const_data, instr->info.slice_bounds_check.loc);
    fprintf(qbe_out, "  call $__klep_slice_bounds_check(w %%v%" PRIu64 ", w %%v%" PRIu64 ", w %%v%" PRIu64 ", "SV_format" $str%zu, w %zu)\n",
            instr->info.slice_bounds_check.len,
            instr->info.slice_bounds_check.start,
            instr->info.slice_bounds_check.end,
            SV_v_args(ptr_reg),
            loc_idx,
            instr->info.slice_bounds_check.loc.len);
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

void mir_instr_builtin_call_to_qbe(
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
