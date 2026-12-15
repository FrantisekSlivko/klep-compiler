#include "passes/raii_borrow_check/rb_internal.h"

#include <stdio.h>
#include <stdlib.h>

#include "error.h"

static bool span_in_source_info(const SourceInfo* si, const TokenSpan* span) {
    if (si == NULL || span == NULL || span->sv.start == NULL || si->source.start == NULL) {
        return false;
    }
    const char* s_start = si->source.start;
    const char* s_end = si->source.start + si->source.len;
    const char* t_start = span->sv.start;
    const char* t_end = span->sv.start + span->sv.len;
    return t_start >= s_start && t_end <= s_end;
}

void rb_emit_error(
    const MIR_func* fn,
    const TokenSpan* primary_span,
    const char* message,
    const TokenSpan* hint_span,
    const char* hint_message,
    const bool is_borrow
) {
    const SV msg = SV_from_str((char*)message);
    const TokenSpan* use_span = (primary_span && span_in_source_info(fn->source_info, primary_span))
        ? primary_span
        : &fn->fn_name.span;

    if (span_in_source_info(fn->source_info, use_span)) {
        if (is_borrow) {
            borrow_error(&fn->source_info->source, &fn->source_info->source_filename, &use_span->sv, &msg);
        } else {
            ownership_error(&fn->source_info->source, &fn->source_info->source_filename, &use_span->sv, &msg);
        }
    } else {
        fprintf(stderr, "%s in function '" SV_format "': %s\n",
                is_borrow ? "borrow error" : "ownership error",
                SV_v_args(fn->fn_name.span.sv), message);
    }

    if (hint_span != NULL && hint_message != NULL && span_in_source_info(fn->source_info, hint_span)) {
        const SV hmsg = SV_from_str((char*)hint_message);
        hint_on_code(&fn->source_info->source, &fn->source_info->source_filename, &hint_span->sv, &hmsg);
    }
}

void rb_emit_moved_value_error(
    const MIR_func* fn,
    const TokenSpan* span,
    const MIR_temporal* mt,
    const bool is_load
) {
    char* dyn_msg = NULL;
    const char* msg = is_load ? "use of moved or uninitialized value" : "use of moved value";
    if (mt != NULL && mt->is_user_var && mt->var_name.len > 0) {
        const int needed = snprintf(NULL, 0, "use of moved%s value '" SV_format "'",
                                    is_load ? " or uninitialized" : "",
                                    SV_v_args(mt->var_name));
        if (needed >= 0) {
            dyn_msg = malloc((size_t)needed + 1);
            if (dyn_msg) {
                snprintf(dyn_msg, (size_t)needed + 1, "use of moved%s value '" SV_format "'",
                         is_load ? " or uninitialized" : "",
                         SV_v_args(mt->var_name));
                msg = dyn_msg;
            }
        }
    }
    rb_emit_error(fn, span, msg,
                  (mt != NULL && mt->is_user_var) ? &mt->decl_span : NULL,
                  (mt != NULL && mt->is_user_var) ? "variable declared here" : NULL,
                  false);
    free(dyn_msg);
}

void rb_register_destructor_type(TC_typeid_LIST* list, const TC_typeid* t) {
    if (list == NULL || t == NULL) return;
    for (size_t i = 0; i < list->len; i++) {
        if (is_type_eq(&list->array[i], t)) return;
    }
    TC_typeid_LIST_push(list, TC_typeid_deep_copy(t));
}

void rb_alloc_drop_flag_slot(MIR_func* fn, MIR_temporal_id* slots, const MIR_temporal_id dest) {
    if (slots[dest] != 0) return;
    const MIR_temporal_id slot_id = fn->highest_temporal_number++;
    MIR_temporal_LIST_push(&fn->temporals, (MIR_temporal){
        .type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
        .is_addressable = true,
        .sz = (SizeAlign){ .size = 1, .align = 1 },
        .is_mut = true,
        .is_user_var = false,
        .is_arg = false,
        .arg_index = 0,
        .is_pattern_binding = false,
        .var_name = (SV){0},
        .decl_span = (TokenSpan){0},
    });
    slots[dest] = slot_id;
}

static void emit_flag_store(
    MIR_func* fn,
    MIR_instr_LIST* filtered,
    const MIR_temporal_id flag_slot,
    const int64_t val
) {
    const MIR_temporal_id t = fn->highest_temporal_number++;
    MIR_temporal_LIST_push(&fn->temporals, (MIR_temporal){
        .type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
        .sz = (SizeAlign){ .size = 1, .align = 1 },
    });
    mir_emit(filtered, (MIR_instr){
        .type = MIR_TY__CONST_INT,
        .info.const_int = {
            .dest = t,
            .val = val,
            .type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
        },
    });
    mir_emit(filtered, (MIR_instr){
        .type = MIR_TY__STORE_ASSIGN,
        .info.store = {
            .ptr = flag_slot,
            .val = t,
            .val_type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
        },
    });
}

typedef struct {
    MIR_func* fn;
    MIR_instr_LIST* filtered;
    const RB_temp_prov* provs;
    size_t orig_num_temps;
    const MIR_temporal_id* drop_flag_slots;
    const MIR_temporal_id* box_inner_flag_slots;
} RB_flag_zero_ctx;

static void emit_moved_flag_zero_cb(
    const MIR_instr* instr,
    const MIR_temporal_id op,
    const TC_typeid* op_type,
    void* userdata
) {
    (void)instr;
    (void)op_type;
    RB_flag_zero_ctx* ctx = userdata;
    const MIR_temporal_id root = rb_resolve_root_temp(ctx->provs, ctx->orig_num_temps, op);
    if (ctx->drop_flag_slots[op] != 0) emit_flag_store(ctx->fn, ctx->filtered, ctx->drop_flag_slots[op], 0);
    if (ctx->box_inner_flag_slots[op] != 0) emit_flag_store(ctx->fn, ctx->filtered, ctx->box_inner_flag_slots[op], 0);
    if (root > 0 && root < ctx->orig_num_temps && root != op) {
        if (ctx->drop_flag_slots[root] != 0) emit_flag_store(ctx->fn, ctx->filtered, ctx->drop_flag_slots[root], 0);
        if (ctx->box_inner_flag_slots[root] != 0) emit_flag_store(ctx->fn, ctx->filtered, ctx->box_inner_flag_slots[root], 0);
    }
}

void rb_materialize_drop_flags(RB_fn_ctx* ctx) {
    MIR_func* fn = ctx->fn;
    const TC_TypeTable* nct = ctx->nct;
    const size_t num_blocks = ctx->num_blocks;
    const size_t orig_num_temps = ctx->orig_num_temps;
    const RB_temp_prov* provs = ctx->provs;
    const MIR_temporal_id* drop_flag_slots = ctx->drop_flag_slots;
    const MIR_temporal_id* box_inner_flag_slots = ctx->box_inner_flag_slots;
    uint8_t* const* box_split_deref = ctx->box_split_deref;

    bool any_drop_flags = false;
    for (size_t t = 1; t < orig_num_temps; t++) {
        if (drop_flag_slots[t] != 0 || box_inner_flag_slots[t] != 0) {
            any_drop_flags = true;
            break;
        }
    }

    if (any_drop_flags) {
        // Initialize drop flag stack slots at entry block 0
        MIR_instr_LIST init_prefix = MIR_instr_LIST_new();
        for (size_t t = 1; t < orig_num_temps; t++) {
            const MIR_temporal_id slots_for_t[2] = { drop_flag_slots[t], box_inner_flag_slots[t] };
            for (size_t si = 0; si < 2; si++) {
                const MIR_temporal_id flag_slot = slots_for_t[si];
                if (flag_slot == 0) continue;
                const MIR_temporal_id zero_temp = fn->highest_temporal_number++;
                MIR_temporal_LIST_push(&fn->temporals, (MIR_temporal){
                    .type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
                    .is_addressable = false,
                    .sz = (SizeAlign){ .size = 1, .align = 1 },
                });
                mir_emit(&init_prefix, (MIR_instr){
                    .type = MIR_TY__ALLOC_STACK,
                    .info.alloc_stack = {
                        .dest = flag_slot,
                        .type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
                    },
                });
                mir_emit(&init_prefix, (MIR_instr){
                    .type = MIR_TY__CONST_INT,
                    .info.const_int = {
                        .dest = zero_temp,
                        .val = fn->temporals.array[t].is_arg ? 1 : 0,
                        .type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
                    },
                });
                mir_emit(&init_prefix, (MIR_instr){
                    .type = MIR_TY__STORE_INIT,
                    .info.store = {
                        .ptr = flag_slot,
                        .val = zero_temp,
                        .is_val_stack = false,
                        .is_move = false,
                        .val_type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
                    },
                });
            }
        }
        // Prepend init_prefix to block 0
        for (size_t i = 0; i < fn->blocks.array[0].instructions.len; i++) {
            MIR_instr_LIST_push(&init_prefix, fn->blocks.array[0].instructions.array[i]);
        }
        MIR_instr_LIST_free(&fn->blocks.array[0].instructions);
        fn->blocks.array[0].instructions = init_prefix;
    }

    for (size_t b = 0; b < num_blocks; b++) {
        MIR_block* blk = &fn->blocks.array[b];
        MIR_instr_LIST filtered = MIR_instr_LIST_new_with_capacity(blk->instructions.len);
        for (size_t i = 0; i < blk->instructions.len; i++) {
            MIR_instr instr = blk->instructions.array[i];
            if (instr.type == MIR_TY__INVALID) {
                continue;
            }
            if (any_drop_flags && instr.type == MIR_TY__DROP && box_split_deref[b][i] != 0) {
                const MIR_temporal_id inner_slot = box_inner_flag_slots[instr.info.drop.dest];
                const MIR_temporal_id loaded_inner = fn->highest_temporal_number++;
                MIR_temporal_LIST_push(&fn->temporals, (MIR_temporal){
                    .type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
                    .is_addressable = false,
                    .sz = (SizeAlign){ .size = 1, .align = 1 },
                });
                mir_emit(&filtered, (MIR_instr){
                    .type = MIR_TY__LOAD,
                    .info.load = {
                        .dest = loaded_inner,
                        .slot = inner_slot,
                        .type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
                    },
                });
                MIR_temporal_id deref_dest = instr.info.drop.dest;
                if (box_split_deref[b][i] == 2) {
                    const MIR_temporal_id loaded_box = fn->highest_temporal_number++;
                    MIR_temporal_LIST_push(&fn->temporals, (MIR_temporal){
                        .type = TC_typeid_deep_copy(&instr.info.drop.type),
                        .is_addressable = false,
                        .sz = (SizeAlign){ .size = 8, .align = 8 },
                    });
                    mir_emit(&filtered, (MIR_instr){
                        .type = MIR_TY__LOAD,
                        .info.load = {
                            .dest = loaded_box,
                            .slot = instr.info.drop.dest,
                            .type = TC_typeid_deep_copy(&instr.info.drop.type),
                        },
                    });
                    deref_dest = loaded_box;
                }
                mir_emit(&filtered, (MIR_instr){
                    .type = MIR_TY__DROP,
                    .info.drop = {
                        .dest = deref_dest,
                        .type = TC_typeid_deep_copy(&instr.info.drop.type),
                        .kind = MIR_DROP_DEREF_CONTENTS,
                        .has_drop_flag = true,
                        .drop_flag_temp = loaded_inner,
                    },
                });
            }
            if (any_drop_flags && instr.type == MIR_TY__DROP && instr.info.drop.has_drop_flag) {
                const MIR_temporal_id flag_slot = instr.info.drop.drop_flag_temp;
                const MIR_temporal_id loaded = fn->highest_temporal_number++;
                MIR_temporal_LIST_push(&fn->temporals, (MIR_temporal){
                    .type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
                    .is_addressable = false,
                    .sz = (SizeAlign){ .size = 1, .align = 1 },
                });
                mir_emit(&filtered, (MIR_instr){
                    .type = MIR_TY__LOAD,
                    .info.load = {
                        .dest = loaded,
                        .slot = flag_slot,
                        .type = (TC_typeid){ .ty = TC_TY_Primitive, .info.primitive = TC_Primitive__Bool },
                    },
                });
                instr.info.drop.drop_flag_temp = loaded;
            }
            mir_emit(&filtered, instr);

            if (any_drop_flags) {
                // Emit flag updates after transitions of tracked temporals
                RB_flag_zero_ctx flag_ctx = { fn, &filtered, provs, orig_num_temps, drop_flag_slots, box_inner_flag_slots };
                rb_for_each_moved_operand(&instr, fn, nct, orig_num_temps, emit_moved_flag_zero_cb, &flag_ctx);

                if (instr.type == MIR_TY__ALLOC_HEAP) {
                    const MIR_temporal_id d = instr.info.alloc_heap.dest;
                    if (d < orig_num_temps) {
                        if (drop_flag_slots[d] != 0) emit_flag_store(fn, &filtered, drop_flag_slots[d], 1);
                        if (box_inner_flag_slots[d] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[d], 1);
                    }
                } else if (instr.type == MIR_TY__STORE_INIT || instr.type == MIR_TY__STORE_ASSIGN) {
                    const MIR_temporal_id ptr = instr.info.store.ptr;
                    if (ptr < orig_num_temps && fn->temporals.array[ptr].type.ty != TC_TY_MutRef) {
                        if (fn->temporals.array[ptr].type.ty == TC_TY_Box &&
                            instr.info.store.val_type.ty != TC_TY_Box) {
                            if (box_inner_flag_slots[ptr] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[ptr], 1);
                            const MIR_temporal_id ptr_root = rb_resolve_root_temp(provs, orig_num_temps, ptr);
                            if (ptr_root > 0 && ptr_root < orig_num_temps && ptr_root != ptr &&
                                box_inner_flag_slots[ptr_root] != 0) {
                                emit_flag_store(fn, &filtered, box_inner_flag_slots[ptr_root], 1);
                            }
                        } else {
                            if (drop_flag_slots[ptr] != 0) emit_flag_store(fn, &filtered, drop_flag_slots[ptr], 1);
                            if (box_inner_flag_slots[ptr] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[ptr], 1);
                        }
                    }
                } else if (instr.type == MIR_TY__MOVE) {
                    if (instr.info.move.dest < orig_num_temps) {
                        if (drop_flag_slots[instr.info.move.dest] != 0) emit_flag_store(fn, &filtered, drop_flag_slots[instr.info.move.dest], 1);
                        if (box_inner_flag_slots[instr.info.move.dest] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[instr.info.move.dest], 1);
                    }
                } else if (instr.type == MIR_TY__LOAD) {
                    if (instr.info.load.dest < orig_num_temps) {
                        if (drop_flag_slots[instr.info.load.dest] != 0) emit_flag_store(fn, &filtered, drop_flag_slots[instr.info.load.dest], 1);
                        if (box_inner_flag_slots[instr.info.load.dest] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[instr.info.load.dest], 1);
                    }
                } else if (instr.type == MIR_TY__READ_PTR_MOVE) {
                    if (instr.info.read_ptr.dest < orig_num_temps) {
                        if (drop_flag_slots[instr.info.read_ptr.dest] != 0) emit_flag_store(fn, &filtered, drop_flag_slots[instr.info.read_ptr.dest], 1);
                        if (box_inner_flag_slots[instr.info.read_ptr.dest] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[instr.info.read_ptr.dest], 1);
                    }
                    if (rb_is_owning_move_type(&instr.info.read_ptr.value_type, nct)) {
                        const MIR_temporal_id p = instr.info.read_ptr.ptr;
                        const MIR_temporal_id root = rb_resolve_root_temp(provs, orig_num_temps, p);
                        if (p < orig_num_temps && fn->temporals.array[p].type.ty == TC_TY_Box) {
                            if (box_inner_flag_slots[p] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[p], 0);
                            if (root > 0 && root < orig_num_temps && root != p && box_inner_flag_slots[root] != 0) {
                                emit_flag_store(fn, &filtered, box_inner_flag_slots[root], 0);
                            }
                        } else {
                            if (p < orig_num_temps && drop_flag_slots[p] != 0) {
                                emit_flag_store(fn, &filtered, drop_flag_slots[p], 0);
                            } else if (root > 0 && root < orig_num_temps && drop_flag_slots[root] != 0) {
                                emit_flag_store(fn, &filtered, drop_flag_slots[root], 0);
                            }
                        }
                    }
                } else if (instr.type == MIR_TY__STRUCT_INIT) {
                    if (instr.info.struct_init.dest < orig_num_temps) {
                        if (drop_flag_slots[instr.info.struct_init.dest] != 0) emit_flag_store(fn, &filtered, drop_flag_slots[instr.info.struct_init.dest], 1);
                        if (box_inner_flag_slots[instr.info.struct_init.dest] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[instr.info.struct_init.dest], 1);
                    }
                } else if (instr.type == MIR_TY__MAKE_ARRAY) {
                    if (instr.info.make_array.dest < orig_num_temps) {
                        if (drop_flag_slots[instr.info.make_array.dest] != 0) emit_flag_store(fn, &filtered, drop_flag_slots[instr.info.make_array.dest], 1);
                        if (box_inner_flag_slots[instr.info.make_array.dest] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[instr.info.make_array.dest], 1);
                    }
                } else if (instr.type == MIR_TY__MAKE_ENUM) {
                    if (instr.info.make_enum.dest < orig_num_temps) {
                        if (drop_flag_slots[instr.info.make_enum.dest] != 0) emit_flag_store(fn, &filtered, drop_flag_slots[instr.info.make_enum.dest], 1);
                        if (box_inner_flag_slots[instr.info.make_enum.dest] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[instr.info.make_enum.dest], 1);
                    }
                } else if (instr.type == MIR_TY__CALL || instr.type == MIR_TY__BUILTIN_CALL || instr.type == MIR_TY__INDIRECT_CALL) {
                    const bool has_dest = (instr.type == MIR_TY__CALL) ? instr.info.call.has_dest
                        : (instr.type == MIR_TY__BUILTIN_CALL ? instr.info.builtin_call.has_dest : instr.info.indirect_call.has_dest);
                    const MIR_temporal_id dest = (instr.type == MIR_TY__CALL) ? instr.info.call.dest
                        : (instr.type == MIR_TY__BUILTIN_CALL ? instr.info.builtin_call.dest : instr.info.indirect_call.dest);
                    if (has_dest && dest < orig_num_temps) {
                        if (drop_flag_slots[dest] != 0) emit_flag_store(fn, &filtered, drop_flag_slots[dest], 1);
                        if (box_inner_flag_slots[dest] != 0) emit_flag_store(fn, &filtered, box_inner_flag_slots[dest], 1);
                    }
                }
            }
        }
        MIR_instr_LIST_free(&blk->instructions);
        blk->instructions = filtered;
    }
}
