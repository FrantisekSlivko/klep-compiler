#include "passes/raii_borrow_check/rb_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void rb_emit_immutable_error(
    const MIR_func* fn,
    const TokenSpan* span,
    const MIR_temporal* mt,
    const bool is_borrow
) {
    char* dyn_msg = NULL;
    const char* msg = is_borrow
        ? "cannot borrow immutable value as mutable"
        : "cannot assign to immutable value";
    if (mt != NULL && mt->is_user_var && mt->var_name.len > 0) {
        const char* fmt = is_borrow
            ? "cannot borrow immutable variable '" SV_format "' as mutable"
            : "cannot assign to immutable variable '" SV_format "'";
        const int needed = snprintf(NULL, 0, fmt, SV_v_args(mt->var_name));
        if (needed >= 0) {
            dyn_msg = malloc((size_t)needed + 1);
            if (dyn_msg) {
                snprintf(dyn_msg, (size_t)needed + 1, fmt, SV_v_args(mt->var_name));
                msg = dyn_msg;
            }
        }
    }
    rb_emit_error(fn, span, msg,
                  (mt != NULL && mt->is_user_var) ? &mt->decl_span : NULL,
                  (mt != NULL && mt->is_user_var) ? "variable declared here" : NULL,
                  true);
    free(dyn_msg);
}

static MIR_temporal_id resolve_reassign_var(
    const MIR_func* fn,
    const RB_temp_prov* provs,
    const size_t orig_num_temps,
    const MIR_temporal_id target
) {
    if (target == 0 || target >= orig_num_temps) return target;
    const MIR_temporal_id direct = rb_resolve_root_temp(provs, orig_num_temps, target);
    if (direct > 0 && direct < orig_num_temps && fn->temporals.array[direct].is_user_var) {
        return direct;
    }

    MIR_temporal_id stack_buf[64];
    bool visited_buf[64] = {0};
    MIR_temporal_id* stack = stack_buf;
    bool* visited = visited_buf;
    size_t cap = 64;
    if (orig_num_temps > 64) {
        cap = orig_num_temps;
        stack = malloc(sizeof(MIR_temporal_id) * cap);
        visited = calloc(cap, sizeof(bool));
        if (!stack || !visited) abort();
    }

    size_t sp = 0;
    stack[sp++] = target;
    visited[target] = true;
    MIR_temporal_id found = direct;

    while (sp > 0) {
        const MIR_temporal_id cur = rb_resolve_root_temp(provs, orig_num_temps, stack[--sp]);
        if (cur > 0 && cur < orig_num_temps && fn->temporals.array[cur].is_user_var) {
            found = cur;
            break;
        }
        for (size_t b = 0; b < fn->blocks.len; b++) {
            const MIR_block* blk = &fn->blocks.array[b];
            for (size_t i = 0; i < blk->instructions.len; i++) {
                const MIR_instr* ins = &blk->instructions.array[i];
                if (ins->type == MIR_TY__PHI && ins->info.phi.dest == cur) {
                    for (size_t a = 0; a < ins->info.phi.args.len; a++) {
                        const MIR_temporal_id arg_t = ins->info.phi.args.array[a].temp;
                        if (arg_t > 0 && arg_t < orig_num_temps && !visited[arg_t]) {
                            visited[arg_t] = true;
                            if (sp < cap) stack[sp++] = arg_t;
                        }
                    }
                } else if ((ins->type == MIR_TY__COPY || ins->type == MIR_TY__MOVE) &&
                           ins->info.move.dest == cur &&
                           ins->info.move.is_reassign) {
                    const MIR_temporal_id prev_t = ins->info.move.reassign_target;
                    if (prev_t > 0 && prev_t < orig_num_temps && !visited[prev_t]) {
                        visited[prev_t] = true;
                        if (sp < cap) stack[sp++] = prev_t;
                    }
                }
            }
        }
    }

    if (orig_num_temps > 64) {
        free(stack);
        free(visited);
    }
    return found;
}

static bool is_loan_ancestor(
    const RB_loan_LIST* active_loans,
    const MIR_temporal_id child_parent_ref,
    const MIR_temporal_id candidate_ancestor
) {
    if (child_parent_ref == 0 || candidate_ancestor == 0) return false;
    if (child_parent_ref == candidate_ancestor) return true;
    const size_t n = active_loans->len;
    if (n == 0) return false;

    MIR_temporal_id stack_buf[64];
    bool visited_buf[64] = {0};
    MIR_temporal_id* stack = stack_buf;
    bool* visited = visited_buf;
    if (n > 64) {
        stack = malloc(sizeof(MIR_temporal_id) * n);
        visited = calloc(n, sizeof(bool));
        if (!stack || !visited) abort();
    }

    size_t sp = 0;
    stack[sp++] = child_parent_ref;
    bool found = false;
    while (sp > 0) {
        const MIR_temporal_id cur = stack[--sp];
        if (cur == candidate_ancestor) {
            found = true;
            break;
        }
        for (size_t i = 0; i < n; i++) {
            if (!visited[i] &&
                active_loans->array[i].ref_temp == cur &&
                active_loans->array[i].parent_ref != 0) {
                visited[i] = true;
                if (sp < n) {
                    stack[sp++] = active_loans->array[i].parent_ref;
                }
            }
        }
    }

    if (n > 64) {
        free(stack);
        free(visited);
    }
    return found;
}

static void remove_loans_for_temp(RB_loan_LIST* active_loans, const MIR_temporal_id dest) {
    for (size_t li = 0; li < active_loans->len; ) {
        if (active_loans->array[li].ref_temp == dest) {
            rb_place_free(&active_loans->array[li].borrowed_place);
            if (li + 1 < active_loans->len) {
                active_loans->array[li] = active_loans->array[active_loans->len - 1];
            }
            active_loans->len--;
        } else {
            li++;
        }
    }
}

static void transfer_loans(
    RB_loan_LIST* active_loans,
    const MIR_temporal_id src,
    const MIR_temporal_id dest,
    const size_t num_temps,
    const uint64_t* la,
    const bool force_shared,
    const MIR_temporal_id parent_fallback
) {
    if (src == 0 || dest == 0 || src >= num_temps || dest >= num_temps) return;
    if (!rb_bitset_test(la, dest, num_temps)) return;
    const size_t n = active_loans->len;
    for (size_t li = 0; li < n; li++) {
        const RB_loan* l = &active_loans->array[li];
        if (l->ref_temp == src) {
            const bool new_is_mut = force_shared ? false : l->is_mut;
            bool dup = false;
            for (size_t k = 0; k < active_loans->len; k++) {
                const RB_loan* existing = &active_loans->array[k];
                if (existing->ref_temp == dest &&
                    existing->is_mut == new_is_mut &&
                    rb_place_eq(&existing->borrowed_place, &l->borrowed_place)) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                const MIR_temporal_id new_parent = (l->parent_ref != 0) ? l->parent_ref : parent_fallback;
                RB_loan_LIST_push(active_loans, (RB_loan){
                    .borrowed_place = rb_place_clone(&l->borrowed_place),
                    .ref_temp = dest,
                    .parent_ref = new_parent,
                    .is_mut = new_is_mut,
                    .origin_span = l->origin_span,
                    .is_active = true,
                });
            }
        }
    }
}

static bool check_place_against_loans(
    const MIR_func* fn,
    const RB_temp_prov* provs,
    const size_t orig_num_temps,
    const RB_loan_LIST* active_loans,
    const MIR_temporal_id src_temp,
    const TokenSpan* span,
    const char* err_msg
) {
    bool ok = true;
    const MIR_temporal_id root = rb_resolve_root_temp(provs, orig_num_temps, src_temp);
    RB_place moved_place = { .base = root, .projections = RB_proj_LIST_new() };
    for (size_t li = 0; li < active_loans->len; li++) {
        if (rb_places_overlap(&moved_place, &active_loans->array[li].borrowed_place)) {
            rb_emit_error(fn, span,
                          err_msg,
                          &active_loans->array[li].origin_span,
                          "borrow of value occurs here",
                          true);
            ok = false;
        }
    }
    rb_place_free(&moved_place);
    return ok;
}

static bool check_move_against_loans(
    const MIR_func* fn,
    const RB_temp_prov* provs,
    const size_t orig_num_temps,
    const RB_loan_LIST* active_loans,
    const MIR_temporal_id src_temp,
    const TokenSpan* span
) {
    return check_place_against_loans(fn, provs, orig_num_temps, active_loans, src_temp, span,
                                     "cannot move out of value because it is borrowed");
}

static bool check_drop_against_loans(
    const MIR_func* fn,
    const RB_temp_prov* provs,
    const size_t orig_num_temps,
    const RB_loan_LIST* active_loans,
    const MIR_temporal_id dest_temp,
    const TokenSpan* span
) {
    return check_place_against_loans(fn, provs, orig_num_temps, active_loans, dest_temp, span,
                                     "cannot drop value because it is borrowed");
}

typedef struct {
    const MIR_func* fn;
    const RB_temp_prov* provs;
    size_t orig_num_temps;
    const RB_loan_LIST* active_loans;
    bool* ok_out;
} RB_check_moved_loan_ctx;

static void check_moved_loan_cb(
    const MIR_instr* instr,
    const MIR_temporal_id op,
    const TC_typeid* op_type,
    void* userdata
) {
    (void)op_type;
    RB_check_moved_loan_ctx* ctx = userdata;
    if (!check_move_against_loans(ctx->fn, ctx->provs, ctx->orig_num_temps,
                                  ctx->active_loans, op, &instr->span)) {
        *ctx->ok_out = false;
    }
}

bool rb_verify_fn_borrows_and_drops(RB_fn_ctx* ctx) {
    MIR_func* fn = ctx->fn;
    const TC_TypeTable* nct = ctx->nct;
    TC_typeid_LIST* type_needing_destructor = ctx->type_needing_destructor;
    const size_t num_blocks = ctx->num_blocks;
    const size_t orig_num_temps = ctx->orig_num_temps;
    const RB_temp_prov* provs = ctx->provs;
    const bool* temp_escapes_mut = ctx->temp_escapes_mut;
    const bool* temp_ptr_materialized = ctx->temp_ptr_materialized;
    const bool* temp_move_consumed = ctx->temp_move_consumed;
    RB_own_state* const* in_states = ctx->in_states;
    RB_own_state* const* out_states = ctx->out_states;
    RB_own_state* const* in_box_inner = ctx->in_box_inner;
    RB_own_state* const* out_box_inner = ctx->out_box_inner;
    const bool* visited = ctx->visited;
    const size_t words = ctx->words;
    const uint64_t* live_out = ctx->live_out;

    bool ok = true;

    // Track which temporals need drop flags (allocated lazily if RB_OWN_MAYBE_MOVED at DROP)
    MIR_temporal_id* drop_flag_slots = calloc(orig_num_temps, sizeof(MIR_temporal_id));
    MIR_temporal_id* box_inner_flag_slots = calloc(orig_num_temps, sizeof(MIR_temporal_id));
    uint8_t** box_split_deref = calloc(num_blocks, sizeof(uint8_t*));
    if (!drop_flag_slots || !box_inner_flag_slots || !box_split_deref) abort();
    for (size_t b = 0; b < num_blocks; b++) {
        const size_t n = fn->blocks.array[b].instructions.len;
        box_split_deref[b] = calloc(n > 0 ? n : 1, sizeof(uint8_t));
        if (!box_split_deref[b]) abort();
    }
    ctx->drop_flag_slots = drop_flag_slots;
    ctx->box_inner_flag_slots = box_inner_flag_slots;
    ctx->box_split_deref = box_split_deref;

    RB_own_state* tmp_state = malloc(sizeof(RB_own_state) * orig_num_temps);
    RB_own_state* tmp_box_inner = malloc(sizeof(RB_own_state) * orig_num_temps);
    uint64_t* def_bs = calloc(words, sizeof(uint64_t));
    uint64_t* use_bs = calloc(words, sizeof(uint64_t));
    uint64_t* seed_bs = calloc(words, sizeof(uint64_t));
    if (!tmp_state || !tmp_box_inner || !def_bs || !use_bs || !seed_bs) abort();

    for (size_t b = 0; b < num_blocks; b++) {
        if (!visited[b]) continue;
        const MIR_block* blk = &fn->blocks.array[b];
        const size_t n_inst = blk->instructions.len;

        // Precompute live-after bitset for each instruction in block b
        uint64_t* live_after = calloc((n_inst + 1) * words, sizeof(uint64_t));
        if (!live_after) abort();
        memcpy(&live_after[n_inst * words], &live_out[b * words], sizeof(uint64_t) * words);
        for (size_t ii = n_inst; ii > 0; ii--) {
            const size_t i = ii - 1;
            memcpy(&live_after[i * words], &live_after[(i + 1) * words], sizeof(uint64_t) * words);
            memset(def_bs, 0, sizeof(uint64_t) * words);
            memset(use_bs, 0, sizeof(uint64_t) * words);
            rb_instr_def_use(&blk->instructions.array[i], def_bs, use_bs, orig_num_temps);
            for (size_t w = 0; w < words; w++) {
                live_after[i * words + w] = (live_after[i * words + w] & ~def_bs[w]) | use_bs[w];
            }
        }

        memcpy(tmp_state, in_states[b], sizeof(RB_own_state) * orig_num_temps);
        memcpy(tmp_box_inner, in_box_inner[b], sizeof(RB_own_state) * orig_num_temps);
        RB_loan_LIST active_loans = RB_loan_LIST_new();

        // Seed active loans for borrow-containing temporals live at entry to block b,
        // including incoming arguments of live MIR_TY__PHI instructions in block b.
        memcpy(seed_bs, &live_after[0], sizeof(uint64_t) * words);
        for (size_t i = 0; i < n_inst; i++) {
            const MIR_instr* phi = &blk->instructions.array[i];
            if (phi->type != MIR_TY__PHI) continue;
            if (phi->info.phi.dest < orig_num_temps &&
                rb_bitset_test(&live_after[(i + 1) * words], phi->info.phi.dest, orig_num_temps)) {
                for (size_t a = 0; a < phi->info.phi.args.len; a++) {
                    rb_bitset_set(seed_bs, phi->info.phi.args.array[a].temp, orig_num_temps);
                }
            }
        }
        for (MIR_temporal_id t = 1; t < orig_num_temps; t++) {
            if (!rb_bitset_test(seed_bs, t, orig_num_temps)) continue;
            if (!tc_type_contains_borrow(&fn->temporals.array[t].type, nct)) continue;
            if (provs[t].places_len == 0) continue;
            const bool type_is_mut = rb_is_mut_borrow_type(&fn->temporals.array[t].type);
            const TokenSpan span = provs[t].has_origin_span
                ? provs[t].origin_span
                : fn->temporals.array[t].decl_span;
            for (size_t pi = 0; pi < provs[t].places_len; pi++) {
                const bool is_mut = provs[t].is_calc_ptr
                    ? temp_escapes_mut[t]
                    : (type_is_mut || provs[t].place_is_mut[pi]);
                RB_loan_LIST_push(&active_loans, (RB_loan){
                    .borrowed_place = rb_place_clone(&provs[t].places[pi]),
                    .ref_temp = t,
                    .parent_ref = provs[t].parent_ref,
                    .is_mut = is_mut,
                    .origin_span = span,
                    .is_active = true,
                });
            }
        }

        for (size_t i = 0; i < n_inst; i++) {
            MIR_instr* instr = &fn->blocks.array[b].instructions.array[i];
            const uint64_t* la = &live_after[(i + 1) * words];

            // Check borrow creation & exclusivity
            if (instr->type == MIR_TY__REF_OF ||
                (instr->type == MIR_TY__CAST && instr->info.cast.is_borrow_cast) ||
                (instr->type == MIR_TY__CALC_PTR && rb_is_borrow_or_mut_ref(&instr->info.calc_ptr.result_type) &&
                 instr->info.calc_ptr.dest < orig_num_temps && temp_ptr_materialized[instr->info.calc_ptr.dest]) ||
                (instr->type == MIR_TY__SUBSLICE &&
                 instr->info.subslice.dest < orig_num_temps && temp_ptr_materialized[instr->info.subslice.dest])) {
                MIR_temporal_id dest = 0;
                MIR_temporal_id src_ref = 0;
                bool is_mut = false;
                if (instr->type == MIR_TY__REF_OF) {
                    dest = instr->info.ref_of.dest;
                    src_ref = instr->info.ref_of.src;
                    is_mut = instr->info.ref_of.is_mut || instr->info.ref_of.type.ty == TC_TY_MutRef;
                } else if (instr->type == MIR_TY__CAST) {
                    dest = instr->info.cast.dest;
                    src_ref = instr->info.cast.src;
                    is_mut = instr->info.cast.is_mut_borrow;
                } else if (instr->type == MIR_TY__SUBSLICE) {
                    dest = instr->info.subslice.dest;
                    src_ref = instr->info.subslice.has_provenance_root
                        ? instr->info.subslice.provenance_root
                        : instr->info.subslice.base_ptr;
                    is_mut = (dest < orig_num_temps) && temp_escapes_mut[dest];
                } else {
                    dest = instr->info.calc_ptr.dest;
                    src_ref = instr->info.calc_ptr.has_provenance_root
                        ? instr->info.calc_ptr.provenance_root
                        : instr->info.calc_ptr.base;
                    is_mut = (dest < orig_num_temps) && temp_escapes_mut[dest];
                }

                // Determine if src_ref is itself an active borrow (making this a reborrow/sub-borrow)
                MIR_temporal_id parent_ref = 0;
                if (src_ref > 0 && src_ref < orig_num_temps &&
                    tc_type_contains_borrow(&fn->temporals.array[src_ref].type, nct)) {
                    parent_ref = src_ref;
                }

                if (is_mut && dest > 0 && dest < orig_num_temps) {
                    for (size_t pi = 0; pi < provs[dest].places_len; pi++) {
                        const MIR_temporal_id base = provs[dest].places[pi].base;
                        if (base > 0 && base < orig_num_temps) {
                            const MIR_temporal* mt = &fn->temporals.array[base];
                            if (mt->is_user_var && !mt->is_mut) {
                                rb_emit_immutable_error(fn, &instr->span, mt, true);
                                ok = false;
                                break;
                            }
                        }
                    }
                }

                if (dest > 0 && dest < orig_num_temps && rb_bitset_test(la, dest, orig_num_temps)) {
                    for (size_t pi = 0; pi < provs[dest].places_len; pi++) {
                        const RB_place* bp = &provs[dest].places[pi];
                        // Check against active loans
                        for (size_t li = 0; li < active_loans.len; li++) {
                            const RB_loan* existing = &active_loans.array[li];
                            if (existing->ref_temp == dest) continue;
                            // Reborrowing/sub-borrowing from an active parent borrow is allowed
                            if (parent_ref != 0 && is_loan_ancestor(&active_loans, parent_ref, existing->ref_temp)) {
                                continue;
                            }
                            if ((is_mut || existing->is_mut) && rb_places_overlap(bp, &existing->borrowed_place)) {
                                rb_emit_error(fn, &instr->span,
                                              is_mut
                                                  ? "cannot borrow value as mutable because it is already borrowed"
                                                  : "cannot borrow value as immutable because it is also borrowed as mutable",
                                              &existing->origin_span,
                                              "previous borrow occurs here",
                                              true);
                                ok = false;
                            }
                        }
                    }
                    remove_loans_for_temp(&active_loans, dest);
                    for (size_t pi = 0; pi < provs[dest].places_len; pi++) {
                        const RB_place* bp = &provs[dest].places[pi];
                        RB_loan_LIST_push(&active_loans, (RB_loan){
                            .borrowed_place = rb_place_clone(bp),
                            .ref_temp = dest,
                            .parent_ref = parent_ref,
                            .is_mut = is_mut,
                            .origin_span = instr->span,
                            .is_active = true,
                        });
                    }
                }
            }

            // Check CALL / BUILTIN_CALL / INDIRECT_CALL moving arguments against active loans,
            // then record bound return borrow propagation
            if (instr->type == MIR_TY__CALL ||
                instr->type == MIR_TY__BUILTIN_CALL ||
                instr->type == MIR_TY__INDIRECT_CALL) {
                const MIR_temporal_id_LIST* args = NULL;
                const bool_LIST* bound_flags = NULL;
                bool has_dest = false;
                MIR_temporal_id dest = 0;
                const TC_typeid* ret_ty = NULL;
                if (instr->type == MIR_TY__CALL) {
                    args = &instr->info.call.args;
                    bound_flags = &instr->info.call.arg_is_bound;
                    has_dest = instr->info.call.has_dest;
                    dest = instr->info.call.dest;
                    ret_ty = &instr->info.call.ret_type;
                } else if (instr->type == MIR_TY__BUILTIN_CALL) {
                    args = &instr->info.builtin_call.args;
                    bound_flags = &instr->info.builtin_call.arg_is_bound;
                    has_dest = instr->info.builtin_call.has_dest;
                    dest = instr->info.builtin_call.dest;
                    ret_ty = &instr->info.builtin_call.ret_type;
                } else {
                    args = &instr->info.indirect_call.args;
                    bound_flags = &instr->info.indirect_call.arg_is_bound;
                    has_dest = instr->info.indirect_call.has_dest;
                    dest = instr->info.indirect_call.dest;
                    ret_ty = &instr->info.indirect_call.ret_type;
                }
                RB_check_moved_loan_ctx loan_ctx = { fn, provs, orig_num_temps, &active_loans, &ok };
                rb_for_each_moved_operand(instr, fn, nct, orig_num_temps, check_moved_loan_cb, &loan_ctx);
                if (has_dest && dest < orig_num_temps && tc_type_contains_borrow(ret_ty, nct) &&
                    rb_bitset_test(la, dest, orig_num_temps)) {
                    const bool is_mut = rb_type_contains_mut_borrow(ret_ty, nct);
                    for (size_t pi = 0; pi < provs[dest].places_len; pi++) {
                        const RB_place* bp = &provs[dest].places[pi];
                        for (size_t li = 0; li < active_loans.len; li++) {
                            const RB_loan* existing = &active_loans.array[li];
                            if (existing->ref_temp == dest) continue;
                            bool is_bound_ancestor = false;
                            for (size_t a = 0; a < args->len && a < bound_flags->len; a++) {
                                if (bound_flags->array[a]) {
                                    const MIR_temporal_id ba = args->array[a];
                                    if (existing->ref_temp == ba ||
                                        is_loan_ancestor(&active_loans, ba, existing->ref_temp)) {
                                        is_bound_ancestor = true;
                                        break;
                                    }
                                }
                            }
                            if (is_bound_ancestor) continue;
                            if ((is_mut || existing->is_mut) && rb_places_overlap(bp, &existing->borrowed_place)) {
                                rb_emit_error(fn, &instr->span,
                                              is_mut
                                                  ? "cannot borrow value as mutable because it is already borrowed"
                                                  : "cannot borrow value as immutable because it is also borrowed as mutable",
                                              &existing->origin_span,
                                              "previous borrow occurs here",
                                              true);
                                ok = false;
                            }
                        }
                    }
                    MIR_temporal_id call_parent_ref = provs[dest].parent_ref;
                    if (call_parent_ref == 0) {
                        for (size_t a = 0; a < args->len && a < bound_flags->len; a++) {
                            if (bound_flags->array[a]) {
                                const MIR_temporal_id ba = args->array[a];
                                if (ba > 0 && ba < orig_num_temps &&
                                    tc_type_contains_borrow(&fn->temporals.array[ba].type, nct)) {
                                    call_parent_ref = ba;
                                    break;
                                }
                            }
                        }
                    }
                    remove_loans_for_temp(&active_loans, dest);
                    for (size_t pi = 0; pi < provs[dest].places_len; pi++) {
                        const RB_place* bp = &provs[dest].places[pi];
                        RB_loan_LIST_push(&active_loans, (RB_loan){
                            .borrowed_place = rb_place_clone(bp),
                            .ref_temp = dest,
                            .parent_ref = call_parent_ref,
                            .is_mut = is_mut,
                            .origin_span = instr->span,
                            .is_active = true,
                        });
                    }
                }
            }

            // Check scalar reassignment to immutable variable
            if ((instr->type == MIR_TY__COPY || instr->type == MIR_TY__MOVE) &&
                instr->info.move.is_reassign) {
                const MIR_temporal_id root = resolve_reassign_var(
                    fn, provs, orig_num_temps, instr->info.move.reassign_target);
                if (root > 0 && root < orig_num_temps) {
                    const MIR_temporal* mt = &fn->temporals.array[root];
                    if (mt->is_user_var && !mt->is_mut) {
                        rb_emit_immutable_error(fn, &instr->span, mt, false);
                        ok = false;
                    }
                }
            }

            // Check MOVE / STORE_INIT / STORE_ASSIGN / composite moves against active loans
            if (instr->type == MIR_TY__MOVE ||
                instr->type == MIR_TY__STORE_INIT ||
                instr->type == MIR_TY__STRUCT_INIT ||
                instr->type == MIR_TY__MAKE_ARRAY ||
                instr->type == MIR_TY__MAKE_ENUM ||
                instr->type == MIR_TY__STORE_ASSIGN) {
                RB_check_moved_loan_ctx loan_ctx = { fn, provs, orig_num_temps, &active_loans, &ok };
                rb_for_each_moved_operand(instr, fn, nct, orig_num_temps, check_moved_loan_cb, &loan_ctx);
            }
            if (instr->type == MIR_TY__STORE_ASSIGN) {
                const MIR_temporal_id ptr = instr->info.store.ptr;
                if (ptr < orig_num_temps) {
                    if (fn->temporals.array[ptr].type.ty != TC_TY_MutRef) {
                        const MIR_temporal_id assigned_root = rb_resolve_root_temp(provs, orig_num_temps, ptr);
                        if (assigned_root > 0 && assigned_root < orig_num_temps) {
                            const MIR_temporal* mt = &fn->temporals.array[assigned_root];
                            if (mt->is_user_var && !mt->is_mut) {
                                rb_emit_immutable_error(fn, &instr->span, mt, false);
                                ok = false;
                            }
                        }
                        RB_place assigned_place = { .base = assigned_root, .projections = RB_proj_LIST_new() };
                        for (size_t li = 0; li < active_loans.len; li++) {
                            if (rb_places_overlap(&assigned_place, &active_loans.array[li].borrowed_place)) {
                                rb_emit_error(fn, &instr->span,
                                              "cannot assign to value because it is borrowed",
                                              &active_loans.array[li].origin_span,
                                              "borrow of value occurs here",
                                              true);
                                ok = false;
                            }
                        }
                        rb_place_free(&assigned_place);
                    } else {
                        for (size_t pi = 0; pi < provs[ptr].places_len; pi++) {
                            const MIR_temporal_id base = provs[ptr].places[pi].base;
                            if (base > 0 && base < orig_num_temps) {
                                const MIR_temporal* mt = &fn->temporals.array[base];
                                if (mt->is_user_var && !mt->is_mut) {
                                    rb_emit_immutable_error(fn, &instr->span, mt, false);
                                    ok = false;
                                    break;
                                }
                            }
                        }
                        if (!temp_escapes_mut[ptr]) {
                            // Two-phase lvalue assignment: check exclusivity at the write point
                            MIR_temporal_id ptr_parent = 0;
                            for (size_t li = 0; li < active_loans.len; li++) {
                                if (active_loans.array[li].ref_temp == ptr) {
                                    ptr_parent = active_loans.array[li].parent_ref;
                                    break;
                                }
                            }
                            for (size_t pi = 0; pi < provs[ptr].places_len; pi++) {
                                const RB_place* wp = &provs[ptr].places[pi];
                                for (size_t li = 0; li < active_loans.len; li++) {
                                    const RB_loan* existing = &active_loans.array[li];
                                    if (existing->ref_temp == ptr) continue;
                                    if (ptr_parent != 0 && is_loan_ancestor(&active_loans, ptr_parent, existing->ref_temp)) {
                                        continue;
                                    }
                                    // Exclude the lvalue's own non-escaping parent CALC_PTR chain
                                    if (existing->ref_temp < orig_num_temps &&
                                        provs[existing->ref_temp].is_calc_ptr &&
                                        !temp_escapes_mut[existing->ref_temp] &&
                                        !existing->is_mut) {
                                        // If existing is a non-escaping CALC_PTR that is dead right after this store, it's our own chain/rhs
                                        if (!rb_bitset_test(la, existing->ref_temp, orig_num_temps)) continue;
                                    }
                                    if (rb_places_overlap(wp, &existing->borrowed_place)) {
                                        rb_emit_error(fn, &instr->span,
                                                      "cannot mutate value because it is borrowed",
                                                      &existing->origin_span,
                                                      "borrow of value occurs here",
                                                      true);
                                        ok = false;
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Check RETURN bound lifetime rule
            if (instr->type == MIR_TY__RETURN && tc_type_contains_borrow(&fn->ret_type, nct)) {
                const MIR_temporal_id rval = instr->info.return_val.val;
                if (rval < orig_num_temps) {
                    if (provs[rval].has_external_borrow) {
                        rb_emit_error(fn, &instr->span,
                                      "cannot return reference that outlives borrowed value",
                                      provs[rval].has_origin_span ? &provs[rval].origin_span : NULL,
                                      "borrowed value does not live long enough",
                                      true);
                        ok = false;
                    }
                    for (size_t pi = 0; pi < provs[rval].places_len; pi++) {
                        const MIR_temporal_id base = provs[rval].places[pi].base;
                        if (base == 0 || base >= orig_num_temps) continue;
                        const MIR_temporal* bmt = &fn->temporals.array[base];
                        const bool valid_bound = bmt->is_arg &&
                                                 bmt->arg_index < fn->args.len &&
                                                 fn->args.array[bmt->arg_index].is_bound;
                        if (!valid_bound) {
                            rb_emit_error(fn, &instr->span,
                                          "cannot return reference that outlives borrowed value",
                                          bmt->is_user_var ? &bmt->decl_span : NULL,
                                          bmt->is_arg
                                              ? "consider marking this parameter as `bound`"
                                              : "borrowed value does not live long enough",
                                          true);
                            ok = false;
                        }
                    }
                }
            }

            // Transfer active loans across MOVE / COPY / LOAD / STORE_INIT / STORE_ASSIGN / CAST / composite init / PHI
            if (instr->type == MIR_TY__MOVE || instr->type == MIR_TY__COPY) {
                transfer_loans(&active_loans, instr->info.move.src, instr->info.move.dest,
                               orig_num_temps, la, false, 0);
            } else if (instr->type == MIR_TY__LOAD) {
                const MIR_temporal_id slot = instr->info.load.slot;
                const MIR_temporal_id parent_fb = (slot < orig_num_temps &&
                    tc_type_contains_borrow(&fn->temporals.array[slot].type, nct)) ? slot : 0;
                transfer_loans(&active_loans, slot, instr->info.load.dest,
                               orig_num_temps, la, false, parent_fb);
            } else if (instr->type == MIR_TY__STORE_INIT || instr->type == MIR_TY__STORE_ASSIGN) {
                if (instr->info.store.ptr < orig_num_temps &&
                    fn->temporals.array[instr->info.store.ptr].type.ty != TC_TY_MutRef) {
                    if (instr->type == MIR_TY__STORE_ASSIGN) {
                        remove_loans_for_temp(&active_loans, instr->info.store.ptr);
                    }
                    transfer_loans(&active_loans, instr->info.store.val, instr->info.store.ptr,
                                   orig_num_temps, la, false, 0);
                }
            } else if (instr->type == MIR_TY__CAST && instr->info.cast.is_borrow_cast) {
                transfer_loans(&active_loans, instr->info.cast.src, instr->info.cast.dest,
                               orig_num_temps, la, !instr->info.cast.is_mut_borrow, 0);
            } else if (instr->type == MIR_TY__STRUCT_INIT) {
                for (size_t f = 0; f < instr->info.struct_init.fields.len; f++) {
                    transfer_loans(&active_loans, instr->info.struct_init.fields.array[f].temp,
                                   instr->info.struct_init.dest, orig_num_temps, la, false, 0);
                }
            } else if (instr->type == MIR_TY__MAKE_ENUM) {
                for (size_t a = 0; a < instr->info.make_enum.args.len; a++) {
                    transfer_loans(&active_loans, instr->info.make_enum.args.array[a],
                                   instr->info.make_enum.dest, orig_num_temps, la, false, 0);
                }
            } else if (instr->type == MIR_TY__MAKE_ARRAY) {
                for (size_t a = 0; a < instr->info.make_array.items.len; a++) {
                    transfer_loans(&active_loans, instr->info.make_array.items.array[a],
                                   instr->info.make_array.dest, orig_num_temps, la, false, 0);
                }
            } else if (instr->type == MIR_TY__PHI) {
                for (size_t a = 0; a < instr->info.phi.args.len; a++) {
                    transfer_loans(&active_loans, instr->info.phi.args.array[a].temp,
                                   instr->info.phi.dest, orig_num_temps, la, false, 0);
                }
            }

            if ((instr->type == MIR_TY__READ_PTR_MOVE || instr->type == MIR_TY__READ_PTR_COPY) &&
                instr->info.read_ptr.ptr < orig_num_temps &&
                instr->info.read_ptr.dest < orig_num_temps &&
                temp_move_consumed[instr->info.read_ptr.dest] &&
                rb_is_owning_move_type(&instr->info.read_ptr.value_type, nct)) {
                const RB_temp_prov* pp = &provs[instr->info.read_ptr.ptr];
                const bool via_index = rb_prov_has_projection_kind(pp, RB_PROJ_INDEX);
                const bool via_field = rb_prov_has_projection_kind(pp, RB_PROJ_FIELD);
                const bool via_enum = rb_prov_has_projection_kind(pp, RB_PROJ_ENUM_PAYLOAD);
                if (via_index || via_field || via_enum) {
                    rb_emit_error(fn, &instr->span,
                                  via_index
                                      ? "cannot move out of an indexed element; it is not owned by this expression"
                                      : "cannot move out of a field; partial moves are not supported",
                                  NULL, NULL, false);
                    ok = false;
                } else if (instr->type == MIR_TY__READ_PTR_MOVE &&
                           instr->info.read_ptr.ptr < orig_num_temps &&
                           rb_is_owning_move_type(&instr->info.read_ptr.value_type, nct)) {
                    if (!check_move_against_loans(fn, provs, orig_num_temps, &active_loans, instr->info.read_ptr.ptr, &instr->span)) {
                        ok = false;
                    }
                }
            }

            // Ownership check + state update
            rb_apply_instr_ownership(instr, fn, nct, provs, orig_num_temps, tmp_state, tmp_box_inner,
                                     out_states, out_box_inner, visited, num_blocks, true, &ok);

            // Drop verification & reduction
            if (instr->type == MIR_TY__DROP) {
                MIR_drop_info* di = &instr->info.drop;
                bool keep_drop = false;
                const bool check_drop_loans = (di->kind == MIR_DROP_VALUE || di->kind == MIR_DROP_SLOT_CONTENTS);
                const uint8_t split_kind = (di->kind == MIR_DROP_SLOT_CONTENTS) ? 2 : 1;
                if ((di->kind == MIR_DROP_VALUE || di->kind == MIR_DROP_SLOT_CONTENTS) &&
                    di->type.ty == TC_TY_Box) {
                    const RB_own_state outer_st = (di->dest < orig_num_temps) ? tmp_state[di->dest] : RB_OWN_UNINIT;
                    const RB_own_state inner_st = (di->dest < orig_num_temps) ? tmp_box_inner[di->dest] : RB_OWN_UNINIT;
                    if (outer_st == RB_OWN_MOVED || outer_st == RB_OWN_UNINIT) {
                        keep_drop = false;
                    } else if (outer_st == RB_OWN_INIT && inner_st == RB_OWN_INIT) {
                        keep_drop = true;
                        rb_register_destructor_type(type_needing_destructor, &di->type);
                    } else if (outer_st == RB_OWN_INIT && inner_st == RB_OWN_MOVED) {
                        keep_drop = true;
                        di->kind = MIR_DROP_BOX_SHELL;
                        di->has_drop_flag = false;
                        di->drop_flag_temp = 0;
                    } else if (outer_st == RB_OWN_MAYBE_MOVED && inner_st == RB_OWN_MOVED) {
                        keep_drop = true;
                        rb_alloc_drop_flag_slot(fn, drop_flag_slots, di->dest);
                        di->kind = MIR_DROP_BOX_SHELL;
                        di->has_drop_flag = true;
                        di->drop_flag_temp = drop_flag_slots[di->dest];
                    } else if (outer_st == RB_OWN_INIT && inner_st == RB_OWN_MAYBE_MOVED) {
                        keep_drop = true;
                        di->kind = MIR_DROP_BOX_SHELL;
                        di->has_drop_flag = false;
                        di->drop_flag_temp = 0;
                        const TC_typeid* inner_ty = di->type.info.contained;
                        if (inner_ty && !tc_type_is_copy(inner_ty, nct) && tc_type_needs_drop(inner_ty, nct)) {
                            rb_alloc_drop_flag_slot(fn, box_inner_flag_slots, di->dest);
                            rb_register_destructor_type(type_needing_destructor, inner_ty);
                            box_split_deref[b][i] = split_kind;
                        }
                    } else if (outer_st == RB_OWN_MAYBE_MOVED && inner_st == RB_OWN_MAYBE_MOVED) {
                        keep_drop = true;
                        rb_alloc_drop_flag_slot(fn, drop_flag_slots, di->dest);
                        di->kind = MIR_DROP_BOX_SHELL;
                        di->has_drop_flag = true;
                        di->drop_flag_temp = drop_flag_slots[di->dest];
                        const TC_typeid* inner_ty = di->type.info.contained;
                        if (inner_ty && !tc_type_is_copy(inner_ty, nct) && tc_type_needs_drop(inner_ty, nct)) {
                            rb_alloc_drop_flag_slot(fn, box_inner_flag_slots, di->dest);
                            rb_register_destructor_type(type_needing_destructor, inner_ty);
                            box_split_deref[b][i] = split_kind;
                        }
                    }

                    if (!keep_drop) {
                        instr->type = MIR_TY__INVALID;
                    }
                } else {
                    if (di->kind == MIR_DROP_VALUE) {
                        if (!tc_type_is_copy(&di->type, nct) && tc_type_needs_drop(&di->type, nct)) {
                            const RB_own_state st = (di->dest < orig_num_temps) ? tmp_state[di->dest] : RB_OWN_UNINIT;
                            if (st == RB_OWN_INIT) {
                                keep_drop = true;
                                rb_register_destructor_type(type_needing_destructor, &di->type);
                            } else if (st == RB_OWN_MAYBE_MOVED) {
                                keep_drop = true;
                                rb_register_destructor_type(type_needing_destructor, &di->type);
                                rb_alloc_drop_flag_slot(fn, drop_flag_slots, di->dest);
                            }
                        }
                    } else if (di->kind == MIR_DROP_SLOT_CONTENTS) {
                        if (!tc_type_is_copy(&di->type, nct) && tc_type_needs_drop(&di->type, nct)) {
                            const RB_own_state st = (di->dest < orig_num_temps) ? tmp_state[di->dest] : RB_OWN_UNINIT;
                            if (st == RB_OWN_INIT) {
                                keep_drop = true;
                                rb_register_destructor_type(type_needing_destructor, &di->type);
                            } else if (st == RB_OWN_MAYBE_MOVED) {
                                keep_drop = true;
                                rb_register_destructor_type(type_needing_destructor, &di->type);
                                rb_alloc_drop_flag_slot(fn, drop_flag_slots, di->dest);
                            }
                        }
                    } else if (di->kind == MIR_DROP_DEREF_CONTENTS) {
                        const TC_typeid* inner = (di->type.ty == TC_TY_MutRef || di->type.ty == TC_TY_Box)
                            ? di->type.info.contained
                            : &di->type;
                        if (!tc_type_is_copy(inner, nct) && tc_type_needs_drop(inner, nct)) {
                            keep_drop = true;
                            rb_register_destructor_type(type_needing_destructor, inner);
                        }
                    }

                    if (!keep_drop) {
                        instr->type = MIR_TY__INVALID; // mark for removal
                    } else if ((di->kind == MIR_DROP_VALUE || di->kind == MIR_DROP_SLOT_CONTENTS) &&
                               di->dest < orig_num_temps &&
                               tmp_state[di->dest] == RB_OWN_MAYBE_MOVED) {
                        // Mark drop_flag_temp as needing load before this drop
                        di->has_drop_flag = true;
                        di->drop_flag_temp = drop_flag_slots[di->dest];
                    }
                }

                if (keep_drop && check_drop_loans) {
                    if (!check_drop_against_loans(fn, provs, orig_num_temps, &active_loans, di->dest, &instr->span)) {
                        ok = false;
                    }
                }
            }

            // Expire loans whose ref_temp is no longer live after this instruction
            for (size_t li = 0; li < active_loans.len; ) {
                RB_loan* loan = &active_loans.array[li];
                bool still_live = rb_bitset_test(la, loan->ref_temp, orig_num_temps);
                if (!still_live) {
                    rb_place_free(&loan->borrowed_place);
                    if (li + 1 < active_loans.len) {
                        active_loans.array[li] = active_loans.array[active_loans.len - 1];
                    }
                    active_loans.len--;
                } else {
                    li++;
                }
            }
        }

        for (size_t li = 0; li < active_loans.len; li++) {
            rb_place_free(&active_loans.array[li].borrowed_place);
        }
        RB_loan_LIST_free(&active_loans);
        free(live_after);
    }

    free(tmp_state);
    free(tmp_box_inner);
    free(def_bs);
    free(use_bs);
    free(seed_bs);

    return ok;
}
