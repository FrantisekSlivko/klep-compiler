#include "passes/raii_borrow_check/rb_internal.h"

#include <stdlib.h>
#include <string.h>

static RB_own_state own_join(const RB_own_state a, const RB_own_state b) {
    if (a == b) return a;
    if (a == RB_OWN_MAYBE_MOVED || b == RB_OWN_MAYBE_MOVED) return RB_OWN_MAYBE_MOVED;
    return RB_OWN_MAYBE_MOVED;
}

bool rb_is_owning_move_type(const TC_typeid* t, const TC_TypeTable* nct) {
    if (t == NULL) return false;
    if (tc_type_is_copy(t, nct)) return false;
    // MutRef / MutSlice are non-owning borrows (not owned RAII resources)
    if (t->ty == TC_TY_MutRef || t->ty == TC_TY_MutSlice) return false;
    return true;
}

void rb_for_each_moved_operand(
    const MIR_instr* instr,
    const MIR_func* fn,
    const TC_TypeTable* nct,
    const size_t num_temps,
    RB_moved_op_fn cb,
    void* userdata
) {
    switch (instr->type) {
        case MIR_TY__MOVE:
            if (instr->info.move.src < num_temps &&
                rb_is_owning_move_type(&instr->info.move.type, nct)) {
                cb(instr, instr->info.move.src, &instr->info.move.type, userdata);
            }
            break;
        case MIR_TY__STORE_INIT:
        case MIR_TY__STORE_ASSIGN:
            if (instr->info.store.is_move &&
                instr->info.store.val < num_temps &&
                rb_is_owning_move_type(&instr->info.store.val_type, nct)) {
                cb(instr, instr->info.store.val, &instr->info.store.val_type, userdata);
            }
            break;
        case MIR_TY__CALL:
        case MIR_TY__BUILTIN_CALL:
        case MIR_TY__INDIRECT_CALL: {
            const MIR_temporal_id_LIST* args = (instr->type == MIR_TY__CALL) ? &instr->info.call.args
                : (instr->type == MIR_TY__BUILTIN_CALL ? &instr->info.builtin_call.args : &instr->info.indirect_call.args);
            const TC_typeid_LIST* arg_types = (instr->type == MIR_TY__CALL) ? &instr->info.call.arg_types
                : (instr->type == MIR_TY__BUILTIN_CALL ? &instr->info.builtin_call.arg_types : &instr->info.indirect_call.arg_types);
            for (size_t a = 0; a < args->len; a++) {
                const MIR_temporal_id at = args->array[a];
                const TC_typeid* ty = (a < arg_types->len) ? &arg_types->array[a]
                    : (at < num_temps ? &fn->temporals.array[at].type : NULL);
                if (at < num_temps && rb_is_owning_move_type(ty, nct)) {
                    cb(instr, at, ty, userdata);
                }
            }
            break;
        }
        case MIR_TY__STRUCT_INIT:
            for (size_t f = 0; f < instr->info.struct_init.fields.len; f++) {
                const MIR_temporal_id ft = instr->info.struct_init.fields.array[f].temp;
                if (ft < num_temps && rb_is_owning_move_type(&fn->temporals.array[ft].type, nct)) {
                    cb(instr, ft, &fn->temporals.array[ft].type, userdata);
                }
            }
            break;
        case MIR_TY__MAKE_ARRAY:
            for (size_t a = 0; a < instr->info.make_array.items.len; a++) {
                const MIR_temporal_id it = instr->info.make_array.items.array[a];
                if (it < num_temps && rb_is_owning_move_type(&instr->info.make_array.item_type, nct)) {
                    cb(instr, it, &instr->info.make_array.item_type, userdata);
                }
            }
            break;
        case MIR_TY__MAKE_ENUM:
            for (size_t a = 0; a < instr->info.make_enum.args.len; a++) {
                const MIR_temporal_id at = instr->info.make_enum.args.array[a];
                if (at < num_temps && rb_is_owning_move_type(&fn->temporals.array[at].type, nct)) {
                    cb(instr, at, &fn->temporals.array[at].type, userdata);
                }
            }
            break;
        case MIR_TY__RETURN:
            if (instr->info.return_val.val < num_temps &&
                rb_is_owning_move_type(&instr->info.return_val.type, nct)) {
                cb(instr, instr->info.return_val.val, &instr->info.return_val.type, userdata);
            }
            break;
        default:
            break;
    }
}

typedef struct {
    const MIR_func* fn;
    const RB_temp_prov* provs;
    size_t num_temps;
    RB_own_state* state;
    RB_own_state* box_inner;
    bool check_errors;
    bool* ok_out;
} RB_own_consume_ctx;

static void own_consume_cb(
    const MIR_instr* instr,
    const MIR_temporal_id op,
    const TC_typeid* op_type,
    void* userdata
) {
    RB_own_consume_ctx* ctx = userdata;
    const MIR_temporal_id root = rb_resolve_root_temp(ctx->provs, ctx->num_temps, op);
    const bool is_box = ctx->fn->temporals.array[op].type.ty == TC_TY_Box ||
                        (op_type != NULL && op_type->ty == TC_TY_Box);
    if (ctx->check_errors && (ctx->state[op] != RB_OWN_INIT || (is_box && ctx->box_inner[op] != RB_OWN_INIT))) {
        const MIR_temporal* mt = &ctx->fn->temporals.array[root < ctx->num_temps ? root : op];
        rb_emit_moved_value_error(ctx->fn, &instr->span, mt, false);
        *ctx->ok_out = false;
    }
    ctx->state[op] = RB_OWN_MOVED;
    ctx->box_inner[op] = RB_OWN_MOVED;
    if (root > 0 && root < ctx->num_temps && root != op) {
        ctx->state[root] = RB_OWN_MOVED;
        ctx->box_inner[root] = RB_OWN_MOVED;
    }
}

void rb_apply_instr_ownership(
    const MIR_instr* instr,
    const MIR_func* fn,
    const TC_TypeTable* nct,
    const RB_temp_prov* provs,
    const size_t num_temps,
    RB_own_state* state,
    RB_own_state* box_inner,
    RB_own_state* const* out_states,
    RB_own_state* const* out_box_inner,
    const bool* visited,
    const size_t num_blocks,
    bool check_errors,
    bool* ok_out
) {
    switch (instr->type) {
        case MIR_TY__INVALID:
        case MIR_TY__ALLOC_STACK:
        case MIR_TY__BRANCH:
        case MIR_TY__JUMP:
        case MIR_TY__RETURN_VOID:
        case MIR_TY__DROP:
            break;

        case MIR_TY__CONST_INT:
            if (instr->info.const_int.dest < num_temps) {
                state[instr->info.const_int.dest] = RB_OWN_INIT;
                box_inner[instr->info.const_int.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__CONST_FLOAT:
            if (instr->info.const_float.dest < num_temps) {
                state[instr->info.const_float.dest] = RB_OWN_INIT;
                box_inner[instr->info.const_float.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__LOAD_PTR_TO_CONST_STRING:
            if (instr->info.load_ptr_const_string.dest < num_temps) {
                state[instr->info.load_ptr_const_string.dest] = RB_OWN_INIT;
                box_inner[instr->info.load_ptr_const_string.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__ALLOC_HEAP:
            if (instr->info.alloc_heap.dest < num_temps) {
                state[instr->info.alloc_heap.dest] = RB_OWN_INIT;
                box_inner[instr->info.alloc_heap.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__REF_OF:
            if (instr->info.ref_of.dest < num_temps) {
                state[instr->info.ref_of.dest] = RB_OWN_INIT;
                box_inner[instr->info.ref_of.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__CALC_PTR:
            if (instr->info.calc_ptr.dest < num_temps) {
                state[instr->info.calc_ptr.dest] = RB_OWN_INIT;
                box_inner[instr->info.calc_ptr.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__OP_BINOP:
            if (instr->info.binop.dest < num_temps) {
                state[instr->info.binop.dest] = RB_OWN_INIT;
                box_inner[instr->info.binop.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__OP_CMP:
            if (instr->info.cmp.dest < num_temps) {
                state[instr->info.cmp.dest] = RB_OWN_INIT;
                box_inner[instr->info.cmp.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__BOUNDS_CHECK:
        case MIR_TY__SLICE_BOUNDS_CHECK:
            break;
        case MIR_TY__SUBSLICE:
            if (instr->info.subslice.dest < num_temps) {
                state[instr->info.subslice.dest] = RB_OWN_INIT;
                box_inner[instr->info.subslice.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__MAKE_ENUM_FROM_VALUE:
            if (instr->info.make_enum_from_value.dest < num_temps) {
                state[instr->info.make_enum_from_value.dest] = RB_OWN_INIT;
                box_inner[instr->info.make_enum_from_value.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__CAST:
            if (instr->info.cast.dest < num_temps) {
                state[instr->info.cast.dest] = RB_OWN_INIT;
                box_inner[instr->info.cast.dest] = RB_OWN_INIT;
            }
            break;
        case MIR_TY__LOAD: {
            const MIR_temporal_id dest = instr->info.load.dest;
            const MIR_temporal_id slot = instr->info.load.slot;
            if (slot < num_temps && check_errors && rb_is_owning_move_type(&instr->info.load.type, nct)) {
                const bool box_inner_bad = fn->temporals.array[slot].type.ty == TC_TY_Box && box_inner[slot] != RB_OWN_INIT;
                if (state[slot] != RB_OWN_INIT || box_inner_bad) {
                    const MIR_temporal* mt = &fn->temporals.array[slot];
                    rb_emit_moved_value_error(fn, &instr->span, mt, true);
                    *ok_out = false;
                }
            }
            if (dest < num_temps) {
                state[dest] = RB_OWN_INIT;
                box_inner[dest] = RB_OWN_INIT;
            }
            break;
        }
        case MIR_TY__COPY:
        case MIR_TY__MOVE: {
            const MIR_temporal_id dest = instr->info.move.dest;
            RB_own_consume_ctx ctx = { fn, provs, num_temps, state, box_inner, check_errors, ok_out };
            rb_for_each_moved_operand(instr, fn, nct, num_temps, own_consume_cb, &ctx);
            if (dest < num_temps) {
                state[dest] = RB_OWN_INIT;
                box_inner[dest] = RB_OWN_INIT;
            }
            break;
        }
        case MIR_TY__STORE_INIT:
        case MIR_TY__STORE_ASSIGN: {
            const MIR_temporal_id ptr = instr->info.store.ptr;
            RB_own_consume_ctx ctx = { fn, provs, num_temps, state, box_inner, check_errors, ok_out };
            rb_for_each_moved_operand(instr, fn, nct, num_temps, own_consume_cb, &ctx);
            if (ptr < num_temps && fn->temporals.array[ptr].type.ty != TC_TY_MutRef) {
                if (fn->temporals.array[ptr].type.ty == TC_TY_Box &&
                    instr->info.store.val_type.ty != TC_TY_Box) {
                    const MIR_temporal_id ptr_root = rb_resolve_root_temp(provs, num_temps, ptr);
                    if (check_errors && instr->type == MIR_TY__STORE_ASSIGN && state[ptr] != RB_OWN_INIT) {
                        const MIR_temporal* mt = &fn->temporals.array[ptr_root < num_temps ? ptr_root : ptr];
                        rb_emit_moved_value_error(fn, &instr->span, mt, false);
                        *ok_out = false;
                    }
                    box_inner[ptr] = RB_OWN_INIT;
                    if (ptr_root > 0 && ptr_root < num_temps && ptr_root != ptr) {
                        box_inner[ptr_root] = RB_OWN_INIT;
                    }
                } else {
                    state[ptr] = RB_OWN_INIT;
                    box_inner[ptr] = RB_OWN_INIT;
                }
            }
            break;
        }
        case MIR_TY__READ_PTR_MOVE: {
            const MIR_temporal_id dest = instr->info.read_ptr.dest;
            const MIR_temporal_id ptr = instr->info.read_ptr.ptr;
            if (ptr < num_temps && rb_is_owning_move_type(&instr->info.read_ptr.value_type, nct)) {
                const TC_typeid* ptr_ty = &fn->temporals.array[ptr].type;
                if (ptr_ty->ty == TC_TY_Box) {
                    const MIR_temporal_id root = rb_resolve_root_temp(provs, num_temps, ptr);
                    if (check_errors && (state[ptr] != RB_OWN_INIT || box_inner[ptr] != RB_OWN_INIT)) {
                        const MIR_temporal* mt = &fn->temporals.array[root < num_temps ? root : ptr];
                        rb_emit_moved_value_error(fn, &instr->span, mt, false);
                        *ok_out = false;
                    }
                    box_inner[ptr] = RB_OWN_MOVED;
                    if (root > 0 && root < num_temps && root != ptr) {
                        box_inner[root] = RB_OWN_MOVED;
                    }
                } else if (check_errors &&
                           !rb_prov_has_projection_kind(&provs[ptr], RB_PROJ_INDEX) &&
                           !rb_prov_has_projection_kind(&provs[ptr], RB_PROJ_FIELD) &&
                           !rb_prov_has_projection_kind(&provs[ptr], RB_PROJ_ENUM_PAYLOAD)) {
                    rb_emit_error(fn, &instr->span,
                                  "cannot move out of a reference",
                                  NULL, NULL, false);
                    *ok_out = false;
                }
            }
            if (dest < num_temps) {
                state[dest] = RB_OWN_INIT;
                box_inner[dest] = RB_OWN_INIT;
            }
            break;
        }
        case MIR_TY__READ_PTR_COPY: {
            const MIR_temporal_id dest = instr->info.read_ptr.dest;
            if (dest < num_temps) {
                state[dest] = RB_OWN_INIT;
                box_inner[dest] = RB_OWN_INIT;
            }
            break;
        }
        case MIR_TY__STRUCT_INIT: {
            RB_own_consume_ctx ctx = { fn, provs, num_temps, state, box_inner, check_errors, ok_out };
            rb_for_each_moved_operand(instr, fn, nct, num_temps, own_consume_cb, &ctx);
            if (instr->info.struct_init.dest < num_temps) {
                state[instr->info.struct_init.dest] = RB_OWN_INIT;
                box_inner[instr->info.struct_init.dest] = RB_OWN_INIT;
            }
            break;
        }
        case MIR_TY__MAKE_ARRAY: {
            RB_own_consume_ctx ctx = { fn, provs, num_temps, state, box_inner, check_errors, ok_out };
            rb_for_each_moved_operand(instr, fn, nct, num_temps, own_consume_cb, &ctx);
            if (instr->info.make_array.dest < num_temps) {
                state[instr->info.make_array.dest] = RB_OWN_INIT;
                box_inner[instr->info.make_array.dest] = RB_OWN_INIT;
            }
            break;
        }
        case MIR_TY__MAKE_ENUM: {
            RB_own_consume_ctx ctx = { fn, provs, num_temps, state, box_inner, check_errors, ok_out };
            rb_for_each_moved_operand(instr, fn, nct, num_temps, own_consume_cb, &ctx);
            if (instr->info.make_enum.dest < num_temps) {
                state[instr->info.make_enum.dest] = RB_OWN_INIT;
                box_inner[instr->info.make_enum.dest] = RB_OWN_INIT;
            }
            break;
        }
        case MIR_TY__CALL:
        case MIR_TY__BUILTIN_CALL:
        case MIR_TY__INDIRECT_CALL: {
            const bool has_dest = (instr->type == MIR_TY__CALL) ? instr->info.call.has_dest
                : (instr->type == MIR_TY__BUILTIN_CALL ? instr->info.builtin_call.has_dest : instr->info.indirect_call.has_dest);
            const MIR_temporal_id dest = (instr->type == MIR_TY__CALL) ? instr->info.call.dest
                : (instr->type == MIR_TY__BUILTIN_CALL ? instr->info.builtin_call.dest : instr->info.indirect_call.dest);
            RB_own_consume_ctx ctx = { fn, provs, num_temps, state, box_inner, check_errors, ok_out };
            rb_for_each_moved_operand(instr, fn, nct, num_temps, own_consume_cb, &ctx);
            if (has_dest && dest < num_temps) {
                state[dest] = RB_OWN_INIT;
                box_inner[dest] = RB_OWN_INIT;
            }
            break;
        }
        case MIR_TY__RETURN: {
            RB_own_consume_ctx ctx = { fn, provs, num_temps, state, box_inner, check_errors, ok_out };
            rb_for_each_moved_operand(instr, fn, nct, num_temps, own_consume_cb, &ctx);
            break;
        }
        case MIR_TY__PHI: {
            const MIR_temporal_id d = instr->info.phi.dest;
            if (d < num_temps) {
                RB_own_state joined_st = RB_OWN_UNINIT;
                RB_own_state joined_inner = RB_OWN_UNINIT;
                bool any_arg = false;
                for (size_t a = 0; a < instr->info.phi.args.len; a++) {
                    const MIR_temporal_id at = instr->info.phi.args.array[a].temp;
                    const uint64_t ab = instr->info.phi.args.array[a].block_id;
                    RB_own_state ast = RB_OWN_UNINIT;
                    RB_own_state ainner = RB_OWN_UNINIT;
                    if (out_states != NULL && out_box_inner != NULL && visited != NULL && ab < num_blocks) {
                        if (!visited[ab]) continue;
                        if (at < num_temps) {
                            ast = out_states[ab][at];
                            ainner = out_box_inner[ab][at];
                        }
                    } else if (at < num_temps) {
                        ast = state[at];
                        ainner = box_inner[at];
                    }
                    if (!any_arg) {
                        joined_st = ast;
                        joined_inner = ainner;
                        any_arg = true;
                    } else {
                        joined_st = own_join(joined_st, ast);
                        joined_inner = own_join(joined_inner, ainner);
                    }
                }
                state[d] = joined_st;
                box_inner[d] = joined_inner;
            }
            break;
        }
    }
}

void rb_compute_ownership_dataflow(RB_fn_ctx* ctx) {
    const MIR_func* fn = ctx->fn;
    const TC_TypeTable* nct = ctx->nct;
    const RB_temp_prov* provs = ctx->provs;
    const size_t num_blocks = ctx->num_blocks;
    const size_t orig_num_temps = ctx->orig_num_temps;

    RB_own_state** in_states = calloc(num_blocks, sizeof(RB_own_state*));
    RB_own_state** out_states = calloc(num_blocks, sizeof(RB_own_state*));
    RB_own_state** in_box_inner = calloc(num_blocks, sizeof(RB_own_state*));
    RB_own_state** out_box_inner = calloc(num_blocks, sizeof(RB_own_state*));
    bool* visited = calloc(num_blocks, sizeof(bool));
    if (!in_states || !out_states || !in_box_inner || !out_box_inner || !visited) abort();

    for (size_t b = 0; b < num_blocks; b++) {
        in_states[b] = calloc(orig_num_temps, sizeof(RB_own_state));
        out_states[b] = calloc(orig_num_temps, sizeof(RB_own_state));
        in_box_inner[b] = calloc(orig_num_temps, sizeof(RB_own_state));
        out_box_inner[b] = calloc(orig_num_temps, sizeof(RB_own_state));
        if (!in_states[b] || !out_states[b] || !in_box_inner[b] || !out_box_inner[b]) abort();
    }

    ctx->in_states = in_states;
    ctx->out_states = out_states;
    ctx->in_box_inner = in_box_inner;
    ctx->out_box_inner = out_box_inner;
    ctx->visited = visited;

    // Entry block 0 initialization
    for (size_t t = 1; t < orig_num_temps; t++) {
        const RB_own_state init_st = fn->temporals.array[t].is_arg ? RB_OWN_INIT : RB_OWN_UNINIT;
        in_states[0][t] = init_st;
        in_box_inner[0][t] = init_st;
    }

    RB_own_state* tmp_state = malloc(sizeof(RB_own_state) * orig_num_temps);
    RB_own_state* tmp_box_inner = malloc(sizeof(RB_own_state) * orig_num_temps);
    if (!tmp_state || !tmp_box_inner) abort();

    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t b = 0; b < num_blocks; b++) {
            if (b > 0) {
                bool any_pred = false;
                for (size_t p = 0; p < fn->blocks.array[b].predecessors.len; p++) {
                    const size_t pred = fn->blocks.array[b].predecessors.array[p];
                    if (pred >= num_blocks || !visited[pred]) continue;
                    if (!any_pred) {
                        memcpy(in_states[b], out_states[pred], sizeof(RB_own_state) * orig_num_temps);
                        memcpy(in_box_inner[b], out_box_inner[pred], sizeof(RB_own_state) * orig_num_temps);
                        any_pred = true;
                    } else {
                        for (size_t t = 1; t < orig_num_temps; t++) {
                            in_states[b][t] = own_join(in_states[b][t], out_states[pred][t]);
                            in_box_inner[b][t] = own_join(in_box_inner[b][t], out_box_inner[pred][t]);
                        }
                    }
                }
                if (!any_pred) continue;
            }

            memcpy(tmp_state, in_states[b], sizeof(RB_own_state) * orig_num_temps);
            memcpy(tmp_box_inner, in_box_inner[b], sizeof(RB_own_state) * orig_num_temps);
            const MIR_block* blk = &fn->blocks.array[b];
            for (size_t i = 0; i < blk->instructions.len; i++) {
                bool dummy_ok = true;
                rb_apply_instr_ownership(&blk->instructions.array[i], fn, nct, provs, orig_num_temps,
                                         tmp_state, tmp_box_inner, out_states, out_box_inner, visited, num_blocks,
                                         false, &dummy_ok);
            }

            if (!visited[b] ||
                memcmp(out_states[b], tmp_state, sizeof(RB_own_state) * orig_num_temps) != 0 ||
                memcmp(out_box_inner[b], tmp_box_inner, sizeof(RB_own_state) * orig_num_temps) != 0) {
                memcpy(out_states[b], tmp_state, sizeof(RB_own_state) * orig_num_temps);
                memcpy(out_box_inner[b], tmp_box_inner, sizeof(RB_own_state) * orig_num_temps);
                visited[b] = true;
                changed = true;
            }
        }
    }

    free(tmp_state);
    free(tmp_box_inner);
}

void rb_instr_def_use(
    const MIR_instr* instr,
    uint64_t* def_bs,
    uint64_t* use_bs,
    const size_t num_temps
) {
    switch (instr->type) {
        case MIR_TY__INVALID:
        case MIR_TY__RETURN_VOID:
        case MIR_TY__JUMP:
        case MIR_TY__DROP: // DROP does not count as a borrow-extending use
            break;
        case MIR_TY__ALLOC_STACK:
            rb_bitset_set(def_bs, instr->info.alloc_stack.dest, num_temps);
            break;
        case MIR_TY__ALLOC_HEAP:
            rb_bitset_set(def_bs, instr->info.alloc_heap.dest, num_temps);
            if (instr->info.alloc_heap.use_size_temp)
                rb_bitset_set(use_bs, instr->info.alloc_heap.size, num_temps);
            break;
        case MIR_TY__CONST_INT:
            rb_bitset_set(def_bs, instr->info.const_int.dest, num_temps);
            break;
        case MIR_TY__CONST_FLOAT:
            rb_bitset_set(def_bs, instr->info.const_float.dest, num_temps);
            break;
        case MIR_TY__LOAD_PTR_TO_CONST_STRING:
            rb_bitset_set(def_bs, instr->info.load_ptr_const_string.dest, num_temps);
            break;
        case MIR_TY__MOVE:
        case MIR_TY__COPY:
            rb_bitset_set(def_bs, instr->info.move.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.move.src, num_temps);
            break;
        case MIR_TY__LOAD:
            rb_bitset_set(def_bs, instr->info.load.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.load.slot, num_temps);
            break;
        case MIR_TY__STORE_INIT:
        case MIR_TY__STORE_ASSIGN:
            rb_bitset_set(use_bs, instr->info.store.ptr, num_temps);
            rb_bitset_set(use_bs, instr->info.store.val, num_temps);
            break;
        case MIR_TY__READ_PTR_COPY:
        case MIR_TY__READ_PTR_MOVE:
            rb_bitset_set(def_bs, instr->info.read_ptr.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.read_ptr.ptr, num_temps);
            break;
        case MIR_TY__REF_OF:
            rb_bitset_set(def_bs, instr->info.ref_of.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.ref_of.src, num_temps);
            break;
        case MIR_TY__CALC_PTR:
            rb_bitset_set(def_bs, instr->info.calc_ptr.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.calc_ptr.base, num_temps);
            if (instr->info.calc_ptr.has_index)
                rb_bitset_set(use_bs, instr->info.calc_ptr.index, num_temps);
            if (instr->info.calc_ptr.has_provenance_root)
                rb_bitset_set(use_bs, instr->info.calc_ptr.provenance_root, num_temps);
            break;
        case MIR_TY__STRUCT_INIT:
            rb_bitset_set(def_bs, instr->info.struct_init.dest, num_temps);
            for (size_t i = 0; i < instr->info.struct_init.fields.len; i++)
                rb_bitset_set(use_bs, instr->info.struct_init.fields.array[i].temp, num_temps);
            break;
        case MIR_TY__MAKE_ARRAY:
            rb_bitset_set(def_bs, instr->info.make_array.dest, num_temps);
            for (size_t i = 0; i < instr->info.make_array.items.len; i++)
                rb_bitset_set(use_bs, instr->info.make_array.items.array[i], num_temps);
            break;
        case MIR_TY__MAKE_ENUM:
            rb_bitset_set(def_bs, instr->info.make_enum.dest, num_temps);
            for (size_t i = 0; i < instr->info.make_enum.args.len; i++)
                rb_bitset_set(use_bs, instr->info.make_enum.args.array[i], num_temps);
            break;
        case MIR_TY__MAKE_ENUM_FROM_VALUE:
            rb_bitset_set(def_bs, instr->info.make_enum_from_value.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.make_enum_from_value.src, num_temps);
            break;
        case MIR_TY__CAST:
            rb_bitset_set(def_bs, instr->info.cast.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.cast.src, num_temps);
            break;
        case MIR_TY__OP_BINOP:
            rb_bitset_set(def_bs, instr->info.binop.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.binop.a, num_temps);
            rb_bitset_set(use_bs, instr->info.binop.b, num_temps);
            break;
        case MIR_TY__OP_CMP:
            rb_bitset_set(def_bs, instr->info.cmp.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.cmp.a, num_temps);
            rb_bitset_set(use_bs, instr->info.cmp.b, num_temps);
            break;
        case MIR_TY__BRANCH:
            rb_bitset_set(use_bs, instr->info.branch.cond, num_temps);
            break;
        case MIR_TY__CALL:
            if (instr->info.call.has_dest)
                rb_bitset_set(def_bs, instr->info.call.dest, num_temps);
            for (size_t i = 0; i < instr->info.call.args.len; i++)
                rb_bitset_set(use_bs, instr->info.call.args.array[i], num_temps);
            break;
        case MIR_TY__BUILTIN_CALL:
            if (instr->info.builtin_call.has_dest)
                rb_bitset_set(def_bs, instr->info.builtin_call.dest, num_temps);
            for (size_t i = 0; i < instr->info.builtin_call.args.len; i++)
                rb_bitset_set(use_bs, instr->info.builtin_call.args.array[i], num_temps);
            break;
        case MIR_TY__INDIRECT_CALL:
            if (instr->info.indirect_call.has_dest)
                rb_bitset_set(def_bs, instr->info.indirect_call.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.indirect_call.fn_ptr, num_temps);
            for (size_t i = 0; i < instr->info.indirect_call.args.len; i++)
                rb_bitset_set(use_bs, instr->info.indirect_call.args.array[i], num_temps);
            break;
        case MIR_TY__RETURN:
            rb_bitset_set(use_bs, instr->info.return_val.val, num_temps);
            break;
        case MIR_TY__PHI:
            rb_bitset_set(def_bs, instr->info.phi.dest, num_temps);
            break;
        case MIR_TY__BOUNDS_CHECK:
            if (instr->info.bounds_check.is_reverse)
                rb_bitset_set(def_bs, instr->info.bounds_check.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.bounds_check.len, num_temps);
            rb_bitset_set(use_bs, instr->info.bounds_check.index, num_temps);
            break;
        case MIR_TY__SLICE_BOUNDS_CHECK:
            rb_bitset_set(use_bs, instr->info.slice_bounds_check.len, num_temps);
            rb_bitset_set(use_bs, instr->info.slice_bounds_check.start, num_temps);
            rb_bitset_set(use_bs, instr->info.slice_bounds_check.end, num_temps);
            break;
        case MIR_TY__SUBSLICE:
            rb_bitset_set(def_bs, instr->info.subslice.dest, num_temps);
            rb_bitset_set(use_bs, instr->info.subslice.base_ptr, num_temps);
            rb_bitset_set(use_bs, instr->info.subslice.start, num_temps);
            rb_bitset_set(use_bs, instr->info.subslice.end, num_temps);
            if (instr->info.subslice.has_provenance_root)
                rb_bitset_set(use_bs, instr->info.subslice.provenance_root, num_temps);
            break;
    }
}

void rb_compute_liveness(RB_fn_ctx* ctx) {
    const MIR_func* fn = ctx->fn;
    const size_t num_blocks = ctx->num_blocks;
    const size_t orig_num_temps = ctx->orig_num_temps;

    const size_t words = rb_bitset_words(orig_num_temps);
    ctx->words = words;

    uint64_t* live_in = calloc(num_blocks * words, sizeof(uint64_t));
    uint64_t* live_out = calloc(num_blocks * words, sizeof(uint64_t));
    uint64_t* def_bs = calloc(words, sizeof(uint64_t));
    uint64_t* use_bs = calloc(words, sizeof(uint64_t));
    uint64_t* cur_live = calloc(words, sizeof(uint64_t));
    bool* temp_any_use = calloc(orig_num_temps, sizeof(bool));
    if (!live_in || !live_out || !def_bs || !use_bs || !cur_live || !temp_any_use) abort();

    ctx->live_in = live_in;
    ctx->live_out = live_out;

    for (size_t b = 0; b < num_blocks; b++) {
        const MIR_block* blk = &fn->blocks.array[b];
        for (size_t i = 0; i < blk->instructions.len; i++) {
            const MIR_instr* instr = &blk->instructions.array[i];
            memset(def_bs, 0, sizeof(uint64_t) * words);
            memset(use_bs, 0, sizeof(uint64_t) * words);
            rb_instr_def_use(instr, def_bs, use_bs, orig_num_temps);
            for (size_t t = 1; t < orig_num_temps; t++) {
                if (rb_bitset_test(use_bs, t, orig_num_temps)) {
                    temp_any_use[t] = true;
                }
            }
            if (instr->type == MIR_TY__PHI) {
                for (size_t a = 0; a < instr->info.phi.args.len; a++) {
                    const MIR_temporal_id at = instr->info.phi.args.array[a].temp;
                    if (at < orig_num_temps) temp_any_use[at] = true;
                }
            }
        }
    }

    bool live_changed = true;
    while (live_changed) {
        live_changed = false;
        for (size_t bi = num_blocks; bi > 0; bi--) {
            const size_t b = bi - 1;
            uint64_t* bo = &live_out[b * words];
            uint64_t* bin = &live_in[b * words];
            memset(bo, 0, sizeof(uint64_t) * words);
            for (size_t s = 0; s < fn->blocks.array[b].successors.len; s++) {
                const size_t succ = fn->blocks.array[b].successors.array[s];
                if (succ < num_blocks) {
                    const uint64_t* sin = &live_in[succ * words];
                    for (size_t w = 0; w < words; w++) bo[w] |= sin[w];
                    const MIR_block* sblk = &fn->blocks.array[succ];
                    for (size_t si = 0; si < sblk->instructions.len; si++) {
                        const MIR_instr* sinstr = &sblk->instructions.array[si];
                        if (sinstr->type != MIR_TY__PHI) continue;
                        if (sinstr->info.phi.dest < orig_num_temps && !temp_any_use[sinstr->info.phi.dest]) {
                            continue;
                        }
                        for (size_t a = 0; a < sinstr->info.phi.args.len; a++) {
                            if (sinstr->info.phi.args.array[a].block_id == b) {
                                rb_bitset_set(bo, sinstr->info.phi.args.array[a].temp, orig_num_temps);
                            }
                        }
                    }
                }
            }
            memcpy(cur_live, bo, sizeof(uint64_t) * words);
            const MIR_block* blk = &fn->blocks.array[b];
            for (size_t ii = blk->instructions.len; ii > 0; ii--) {
                const size_t i = ii - 1;
                memset(def_bs, 0, sizeof(uint64_t) * words);
                memset(use_bs, 0, sizeof(uint64_t) * words);
                rb_instr_def_use(&blk->instructions.array[i], def_bs, use_bs, orig_num_temps);
                for (size_t w = 0; w < words; w++) {
                    cur_live[w] = (cur_live[w] & ~def_bs[w]) | use_bs[w];
                }
            }
            if (memcmp(bin, cur_live, sizeof(uint64_t) * words) != 0) {
                memcpy(bin, cur_live, sizeof(uint64_t) * words);
                live_changed = true;
            }
        }
    }

    free(def_bs);
    free(use_bs);
    free(cur_live);
    free(temp_any_use);
}
