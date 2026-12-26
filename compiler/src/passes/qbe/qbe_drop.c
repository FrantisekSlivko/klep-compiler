#include "mir_to_qbe.h"
#include "qbe_internal.h"
#include "utils.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

#include "passes/type_utils.h"
#include "passes/typechecking/utils.h"

static bool mir_temp_is_alloc_stack(const MIR_func* restrict fn, const MIR_temporal_id id) {
    if (fn == NULL) return false;
    for (size_t b = 0; b < fn->blocks.len; b++) {
        const MIR_block* blk = &fn->blocks.array[b];
        for (size_t i = 0; i < blk->instructions.len; i++) {
            const MIR_instr* instr = &blk->instructions.array[i];
            if (instr->type == MIR_TY__ALLOC_STACK && instr->info.alloc_stack.dest == id) {
                return true;
            }
        }
    }
    return false;
}

static uint64_t drop_qbe_counter = 0;

static TC_typeid* drop_helpers = NULL;
static size_t drop_helpers_len = 0;
static size_t drop_helpers_cap = 0;

static uint64_t register_drop_helper(const TC_typeid* restrict t, const TC_TypeTable* restrict nct) {
    (void)nct;
    for (size_t i = 0; i < drop_helpers_len; i++) {
        if (is_type_eq(t, &drop_helpers[i])) {
            return (uint64_t)i;
        }
    }
    if (drop_helpers_len == drop_helpers_cap) {
        drop_helpers_cap = (drop_helpers_cap == 0) ? 8 : drop_helpers_cap * 2;
        drop_helpers = realloc(drop_helpers, sizeof(TC_typeid) * drop_helpers_cap);
        if (drop_helpers == NULL) INTERNAL_ERROR("NULL REALLOC")
    }
    drop_helpers[drop_helpers_len] = *t;
    return (uint64_t)(drop_helpers_len++);
}

void mir_instr_drop_to_qbe(
    const MIR_func* restrict fn,
    const MIR_instr* restrict instr,
    FILE* restrict qbe_out,
    const TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info
) {
    const MIR_drop_info* di = &instr->info.drop;
    const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);
    const TC_typeid* target_type = &di->type;
    if (di->kind == MIR_DROP_DEREF_CONTENTS) {
        if (di->type.ty == TC_TY_MutRef || di->type.ty == TC_TY_Box) {
            target_type = di->type.info.contained;
        }
    }
    if (di->kind != MIR_DROP_BOX_SHELL && (!tc_type_needs_drop(target_type, nct) || is_qbe_void_type(target_type, nct))) {
        return;
    }

    const bool is_stack_slot = mir_temp_is_alloc_stack(fn, di->dest);
    const uint64_t did = drop_qbe_counter++;

    if (di->has_drop_flag) {
        fprintf(qbe_out, "  jnz %%v%" PRIu64 ", @drop_run_%" PRIu64 ", @drop_end_%" PRIu64 "\n",
                di->drop_flag_temp, did, did);
        fprintf(qbe_out, "@drop_run_%" PRIu64 "\n", did);
    }

    if (di->kind == MIR_DROP_BOX_SHELL) {
        if (is_stack_slot) {
            fprintf(qbe_out, "  %%drop_ptr_%" PRIu64 " ="SV_format" load"SV_format" %%v%" PRIu64 "\n",
                    did, SV_v_args(ptr_reg), SV_v_args(ptr_reg), di->dest);
            fprintf(qbe_out, "  jnz %%drop_ptr_%" PRIu64 ", @drop_free_%" PRIu64 ", @drop_free_done_%" PRIu64 "\n",
                    did, did, did);
            fprintf(qbe_out, "@drop_free_%" PRIu64 "\n", did);
            fprintf(qbe_out, "  call $free("SV_format" %%drop_ptr_%" PRIu64 ")\n",
                    SV_v_args(ptr_reg), did);
            fprintf(qbe_out, "  jmp @drop_free_done_%" PRIu64 "\n", did);
            fprintf(qbe_out, "@drop_free_done_%" PRIu64 "\n", did);
        } else {
            fprintf(qbe_out, "  jnz %%v%" PRIu64 ", @drop_free_%" PRIu64 ", @drop_free_done_%" PRIu64 "\n",
                    di->dest, did, did);
            fprintf(qbe_out, "@drop_free_%" PRIu64 "\n", did);
            fprintf(qbe_out, "  call $free("SV_format" %%v%" PRIu64 ")\n",
                    SV_v_args(ptr_reg), di->dest);
            fprintf(qbe_out, "  jmp @drop_free_done_%" PRIu64 "\n", did);
            fprintf(qbe_out, "@drop_free_done_%" PRIu64 "\n", did);
        }
    } else if (di->kind == MIR_DROP_DEREF_CONTENTS) {
        const uint64_t helper_id = register_drop_helper(target_type, nct);
        char base_reg[64];
        if (is_stack_slot) {
            fprintf(qbe_out, "  %%drop_deref_%" PRIu64 " ="SV_format" load"SV_format" %%v%" PRIu64 "\n",
                    did, SV_v_args(ptr_reg), SV_v_args(ptr_reg), di->dest);
            snprintf(base_reg, sizeof(base_reg), "%%drop_deref_%" PRIu64, did);
        } else {
            snprintf(base_reg, sizeof(base_reg), "%%v%" PRIu64, di->dest);
        }
        if (target_type->ty == TC_TY_Box) {
            fprintf(qbe_out, "  %%drop_ptr_%" PRIu64 " ="SV_format" load"SV_format" %s\n",
                    did, SV_v_args(ptr_reg), SV_v_args(ptr_reg), base_reg);
            fprintf(qbe_out, "  call $__klep_drop_%" PRIu64 "("SV_format" %%drop_ptr_%" PRIu64 ")\n",
                    helper_id, SV_v_args(ptr_reg), did);
        } else {
            fprintf(qbe_out, "  call $__klep_drop_%" PRIu64 "("SV_format" %s)\n",
                    helper_id, SV_v_args(ptr_reg), base_reg);
        }
    } else {
        const uint64_t helper_id = register_drop_helper(target_type, nct);
        const bool need_load = (target_type->ty == TC_TY_Box) &&
            (di->kind == MIR_DROP_SLOT_CONTENTS || (di->kind == MIR_DROP_VALUE && is_stack_slot));
        if (need_load) {
            fprintf(qbe_out, "  %%drop_ptr_%" PRIu64 " ="SV_format" load"SV_format" %%v%" PRIu64 "\n",
                    did, SV_v_args(ptr_reg), SV_v_args(ptr_reg), di->dest);
            fprintf(qbe_out, "  call $__klep_drop_%" PRIu64 "("SV_format" %%drop_ptr_%" PRIu64 ")\n",
                    helper_id, SV_v_args(ptr_reg), did);
        } else {
            fprintf(qbe_out, "  call $__klep_drop_%" PRIu64 "("SV_format" %%v%" PRIu64 ")\n",
                    helper_id, SV_v_args(ptr_reg), di->dest);
        }
    }

    if (di->has_drop_flag) {
        fprintf(qbe_out, "  jmp @drop_end_%" PRIu64 "\n", did);
        fprintf(qbe_out, "@drop_end_%" PRIu64 "\n", did);
    }
}

static void emit_drop_slot_call(
    FILE* restrict qbe_out,
    const TC_typeid* restrict child_t,
    const uint64_t child_id,
    const char* restrict slot_reg_name,
    const SV ptr_reg,
    const uint64_t tmp_id
) {
    if (child_t->ty == TC_TY_Box) {
        fprintf(qbe_out, "  %%box_ptr_%" PRIu64 " ="SV_format" load"SV_format" %s\n",
                tmp_id, SV_v_args(ptr_reg), SV_v_args(ptr_reg), slot_reg_name);
        fprintf(qbe_out, "  call $__klep_drop_%" PRIu64 "("SV_format" %%box_ptr_%" PRIu64 ")\n",
                child_id, SV_v_args(ptr_reg), tmp_id);
    } else {
        fprintf(qbe_out, "  call $__klep_drop_%" PRIu64 "("SV_format" %s)\n",
                child_id, SV_v_args(ptr_reg), slot_reg_name);
    }
}

void mir_emit_drop_helpers(const TC_typeid_LIST* restrict type_needing_destructor, const TC_TypeTable* restrict nct, FILE* restrict qbe_out, const TargetInfo* restrict target_info) {
    if (type_needing_destructor != NULL) {
        for (size_t i = 0; i < type_needing_destructor->len; i++) {
            const TC_typeid* t = &type_needing_destructor->array[i];
            if (tc_type_needs_drop(t, nct) && !is_qbe_void_type(t, nct)) {
                register_drop_helper(t, nct);
            }
        }
    }

    const SV ptr_reg = reg_size_to_letter(target_info->ptr_size);

    for (size_t i = 0; i < drop_helpers_len; i++) {
        const TC_typeid t = drop_helpers[i];
        fprintf(qbe_out, "\nfunction $__klep_drop_%zu("SV_format" %%ptr) {\n", i, SV_v_args(ptr_reg));
        fprintf(qbe_out, "@entry\n");

        switch (t.ty) {
            case TC_TY_Box: {
                fprintf(qbe_out, "  jnz %%ptr, @nonnull, @done\n");
                fprintf(qbe_out, "@nonnull\n");
                const TC_typeid* inner = t.info.contained;
                if (inner != NULL && !tc_type_is_copy(inner, nct) && tc_type_needs_drop(inner, nct) && !is_qbe_void_type(inner, nct)) {
                    const uint64_t inner_id = register_drop_helper(inner, nct);
                    emit_drop_slot_call(qbe_out, inner, inner_id, "%ptr", ptr_reg, 0);
                }
                fprintf(qbe_out, "  call $free("SV_format" %%ptr)\n", SV_v_args(ptr_reg));
                fprintf(qbe_out, "  jmp @done\n");
                fprintf(qbe_out, "@done\n");
                fprintf(qbe_out, "  ret\n");
                break;
            }
            case TC_TY_List: {
                const TC_typeid* elem_t = t.info.contained;
                const SizeAlign elem_sa = (elem_t != NULL) ? calc_size_of(elem_t, nct, target_info) : (SizeAlign){0};
                fprintf(qbe_out, "  %%data_ptr ="SV_format" load"SV_format" %%ptr\n", SV_v_args(ptr_reg), SV_v_args(ptr_reg));
                if (elem_t != NULL && elem_sa.size > 0 && tc_type_needs_drop(elem_t, nct) && !is_qbe_void_type(elem_t, nct)) {
                    const uint64_t elem_id = register_drop_helper(elem_t, nct);
                    fprintf(qbe_out, "  jnz %%data_ptr, @has_buf, @done\n");
                    fprintf(qbe_out, "@has_buf\n");
                    fprintf(qbe_out, "  %%len_ptr ="SV_format" add %%ptr, %u\n", SV_v_args(ptr_reg), target_info->ptr_size);
                    fprintf(qbe_out, "  %%len =w loaduw %%len_ptr\n");
                    fprintf(qbe_out, "  %%len_l ="SV_format" extuw %%len\n", SV_v_args(ptr_reg));
                    fprintf(qbe_out, "  %%has_elems =w cugtw %%len, 0\n");
                    fprintf(qbe_out, "  jnz %%has_elems, @loop_init, @free_buf\n");
                    fprintf(qbe_out, "@loop_init\n");
                    fprintf(qbe_out, "  %%idx0 ="SV_format" copy 0\n", SV_v_args(ptr_reg));
                    fprintf(qbe_out, "  jmp @loop\n");
                    fprintf(qbe_out, "@loop\n");
                    fprintf(qbe_out, "  %%idx ="SV_format" phi @loop_init %%idx0, @loop %%idx_next\n", SV_v_args(ptr_reg));
                    fprintf(qbe_out, "  %%off ="SV_format" mul %%idx, %zu\n", SV_v_args(ptr_reg), elem_sa.size);
                    fprintf(qbe_out, "  %%elem_ptr ="SV_format" add %%data_ptr, %%off\n", SV_v_args(ptr_reg));
                    emit_drop_slot_call(qbe_out, elem_t, elem_id, "%elem_ptr", ptr_reg, 0);
                    fprintf(qbe_out, "  %%idx_next ="SV_format" add %%idx, 1\n", SV_v_args(ptr_reg));
                    fprintf(qbe_out, "  %%cont =w cult"SV_format" %%idx_next, %%len_l\n", SV_v_args(ptr_reg));
                    fprintf(qbe_out, "  jnz %%cont, @loop, @free_buf\n");
                    fprintf(qbe_out, "@free_buf\n");
                } else {
                    fprintf(qbe_out, "  jnz %%data_ptr, @free_buf, @done\n");
                    fprintf(qbe_out, "@free_buf\n");
                }
                fprintf(qbe_out, "  call $free("SV_format" %%data_ptr)\n", SV_v_args(ptr_reg));
                fprintf(qbe_out, "  jmp @done\n");
                fprintf(qbe_out, "@done\n");
                fprintf(qbe_out, "  ret\n");
                break;
            }
            case TC_TY_Array: {
                const TC_typeid* elem_t = t.info.t_array.contained;
                const uint64_t array_size = t.info.t_array.array_size;
                const SizeAlign elem_sa = (elem_t != NULL) ? calc_size_of(elem_t, nct, target_info) : (SizeAlign){0};
                if (elem_t != NULL && array_size > 0 && elem_sa.size > 0 && tc_type_needs_drop(elem_t, nct) && !is_qbe_void_type(elem_t, nct)) {
                    const uint64_t elem_id = register_drop_helper(elem_t, nct);
                    fprintf(qbe_out, "  %%idx0 ="SV_format" copy 0\n", SV_v_args(ptr_reg));
                    fprintf(qbe_out, "  jmp @loop\n");
                    fprintf(qbe_out, "@loop\n");
                    fprintf(qbe_out, "  %%idx ="SV_format" phi @entry %%idx0, @loop %%idx_next\n", SV_v_args(ptr_reg));
                    fprintf(qbe_out, "  %%off ="SV_format" mul %%idx, %zu\n", SV_v_args(ptr_reg), elem_sa.size);
                    fprintf(qbe_out, "  %%elem_ptr ="SV_format" add %%ptr, %%off\n", SV_v_args(ptr_reg));
                    emit_drop_slot_call(qbe_out, elem_t, elem_id, "%elem_ptr", ptr_reg, 0);
                    fprintf(qbe_out, "  %%idx_next ="SV_format" add %%idx, 1\n", SV_v_args(ptr_reg));
                    fprintf(qbe_out, "  %%cont =w cult"SV_format" %%idx_next, %" PRIu64 "\n", SV_v_args(ptr_reg), array_size);
                    fprintf(qbe_out, "  jnz %%cont, @loop, @done\n");
                    fprintf(qbe_out, "@done\n");
                }
                fprintf(qbe_out, "  ret\n");
                break;
            }
            case TC_TY_Struct: {
                if (nct != NULL && t.info.type_id < nct->structs.len) {
                    const TC_structdef* sd = &nct->structs.array[t.info.type_id];
                    for (size_t f = 0; f < sd->fields.len; f++) {
                        const TC_field* fld = &sd->fields.array[f];
                        if (tc_type_needs_drop(&fld->type, nct) && !is_qbe_void_type(&fld->type, nct)) {
                            const uint64_t fld_id = register_drop_helper(&fld->type, nct);
                            const uint32_t fld_offset = sd->layout.field_offsets[f];
                            if (fld_offset == 0) {
                                emit_drop_slot_call(qbe_out, &fld->type, fld_id, "%ptr", ptr_reg, f);
                            } else {
                                fprintf(qbe_out, "  %%fld_ptr_%zu ="SV_format" add %%ptr, %u\n",
                                        f, SV_v_args(ptr_reg), fld_offset);
                                char buf[64];
                                snprintf(buf, sizeof(buf), "%%fld_ptr_%zu", f);
                                emit_drop_slot_call(qbe_out, &fld->type, fld_id, buf, ptr_reg, f);
                            }
                        }
                    }
                }
                fprintf(qbe_out, "  ret\n");
                break;
            }
            case TC_TY_Enum: {
                if (nct != NULL && t.info.type_id < nct->enums.len) {
                    const TC_enumdef* edef = &nct->enums.array[t.info.type_id];
                    if (!edef->has_backing_type) {
                        const SizeAlign e_sa = calc_size_of(&t, nct, target_info);
                        const char* ld_op = (edef->discriminant_size == 1) ? "loadub" :
                                            (edef->discriminant_size == 2) ? "loaduh" :
                                            (edef->discriminant_size == 4) ? "loaduw" : "loadl";
                        const char ds_c = (edef->discriminant_size == 8) ? 'l' : 'w';
                        fprintf(qbe_out, "  %%disc =%c %s %%ptr\n", ds_c, ld_op);
                        for (size_t v = 0; v < edef->variants.len; v++) {
                            const TC_enumdef_variant* edefv = &edef->variants.array[v];
                            bool var_needs_drop = false;
                            for (size_t f = 0; f < edefv->values_len; f++) {
                                if (tc_type_needs_drop(&edefv->values[f], nct) && !is_qbe_void_type(&edefv->values[f], nct)) {
                                    var_needs_drop = true;
                                    break;
                                }
                            }
                            if (!var_needs_drop) {
                                continue;
                            }
                            fprintf(qbe_out, "  %%is_v%zu =w ceq%c %%disc, %zu\n", v, ds_c, v);
                            fprintf(qbe_out, "  jnz %%is_v%zu, @var_%zu, @next_%zu\n", v, v, v);
                            fprintf(qbe_out, "@var_%zu\n", v);

                            size_t acc_size = (edef->discriminant_size + e_sa.align - 1) & ~(e_sa.align - 1);
                            for (size_t f = 0; f < edefv->values_len; f++) {
                                const SizeAlign sa = calc_size_of(&edefv->values[f], nct, target_info);
                                acc_size = (acc_size + sa.align - 1) & ~(sa.align - 1);
                                if (!is_qbe_void_type(&edefv->values[f], nct) && sa.size > 0 && tc_type_needs_drop(&edefv->values[f], nct)) {
                                    const uint64_t fid = register_drop_helper(&edefv->values[f], nct);
                                    fprintf(qbe_out, "  %%v%zu_f%zu ="SV_format" add %%ptr, %zu\n",
                                            v, f, SV_v_args(ptr_reg), acc_size);
                                    char buf[64];
                                    snprintf(buf, sizeof(buf), "%%v%zu_f%zu", v, f);
                                    emit_drop_slot_call(qbe_out, &edefv->values[f], fid, buf, ptr_reg, v * 1024 + f);
                                }
                                acc_size += sa.size;
                            }

                            fprintf(qbe_out, "  jmp @done\n");
                            fprintf(qbe_out, "@next_%zu\n", v);
                        }
                        fprintf(qbe_out, "  jmp @done\n");
                        fprintf(qbe_out, "@done\n");
                    }
                }
                fprintf(qbe_out, "  ret\n");
                break;
            }
            default: {
                fprintf(qbe_out, "  ret\n");
                break;
            }
        }

        fprintf(qbe_out, "}\n");
    }

    drop_helpers_len = 0;
}
