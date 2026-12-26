#include "passes/raii_borrow_check/rb_internal.h"

#include <stdlib.h>

static bool raii_borrow_check_fn(
    MIR_func* fn,
    const TC_TypeTable* nct,
    TC_typeid_LIST* type_needing_destructor
) {
    if (fn == NULL || fn->is_cffi_wrapper || fn->is_extern) return true;
    if (fn->blocks.len == 0 || fn->temporals.len == 0) return true;

    RB_fn_ctx ctx = {
        .fn = fn,
        .nct = nct,
        .type_needing_destructor = type_needing_destructor,
        .num_blocks = fn->blocks.len,
        .orig_num_temps = fn->temporals.len,
    };

    // 1. Flow-insensitive provenance + escape/materialization pre-scan
    rb_build_provenance(&ctx);
    rb_prescan_fn(&ctx);

    // 2. Forward ownership dataflow (fixed-point)
    rb_compute_ownership_dataflow(&ctx);

    // 3. Backward liveness analysis for NLL borrow checking
    rb_compute_liveness(&ctx);

    // 4. Verify ownership, borrow exclusivity, bound return rules, and drop flags
    const bool ok = rb_verify_fn_borrows_and_drops(&ctx);

    // 5. Materialize drop-flag stack slots, updates, and remove INVALID drops
    rb_materialize_drop_flags(&ctx);

    // Cleanup
    free(ctx.temp_escapes_mut);
    free(ctx.temp_ptr_materialized);
    free(ctx.temp_move_consumed);
    free(ctx.drop_flag_slots);
    free(ctx.box_inner_flag_slots);
    for (size_t b = 0; b < ctx.num_blocks; b++) {
        free(ctx.box_split_deref[b]);
    }
    free(ctx.box_split_deref);
    free(ctx.live_in);
    free(ctx.live_out);
    for (size_t b = 0; b < ctx.num_blocks; b++) {
        free(ctx.in_states[b]);
        free(ctx.out_states[b]);
        free(ctx.in_box_inner[b]);
        free(ctx.out_box_inner[b]);
    }
    free(ctx.in_states);
    free(ctx.out_states);
    free(ctx.in_box_inner);
    free(ctx.out_box_inner);
    free(ctx.visited);
    for (size_t t = 0; t < ctx.orig_num_temps; t++) {
        rb_prov_free(&ctx.provs[t]);
    }
    free(ctx.provs);

    return ok;
}

bool raii_borrow_check_module(
    MIR_func_LIST* mir_funcs,
    const TC_TypeTable* nct,
    TC_typeid_LIST* type_needing_destructor,
    khash_t(sv_u64_map)* identifier_map
) {
    (void)identifier_map;
    if (mir_funcs == NULL) {
        return true;
    }

    bool all_ok = true;
    for (size_t i = 0; i < mir_funcs->len; i++) {
        if (!raii_borrow_check_fn(&mir_funcs->array[i], nct, type_needing_destructor)) {
            all_ok = false;
        }
    }

    return all_ok;
}
