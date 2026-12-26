#ifndef KLEPCOMPILER_RB_INTERNAL_H
#define KLEPCOMPILER_RB_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "passes/raii_borrow_check/raii_borrow_check.h"
#include "passes/type_utils.h"

// Per-temporal provenance: a temporal may borrow one or more RB_places (e.g. a struct with multiple Ref fields),
// or have an external/global borrow (from extern fn or non-bound call).
typedef struct {
    RB_place* places;
    bool* place_is_mut;
    size_t places_len;
    size_t places_cap;
    bool has_external_borrow;
    bool is_calc_ptr;
    bool has_origin_span;
    TokenSpan origin_span;
    MIR_temporal_id parent_ref;
    MIR_temporal_id slot_alias; // non-zero if loaded via MIR_TY__LOAD from a stack slot
} RB_temp_prov;

typedef struct {
    MIR_func* fn;
    const TC_TypeTable* nct;
    TC_typeid_LIST* type_needing_destructor;
    size_t num_blocks;
    size_t orig_num_temps;

    // Phase 1: Provenance & pre-scan
    RB_temp_prov* provs;
    bool* temp_escapes_mut;
    bool* temp_ptr_materialized;
    bool* temp_move_consumed;

    // Phase 2: Ownership dataflow
    RB_own_state** in_states;
    RB_own_state** out_states;
    RB_own_state** in_box_inner;
    RB_own_state** out_box_inner;
    bool* visited;

    // Phase 3: Backward liveness
    size_t words;
    uint64_t* live_in;
    uint64_t* live_out;

    // Phase 4 & 5: Drop flags
    MIR_temporal_id* drop_flag_slots;
    MIR_temporal_id* box_inner_flag_slots;
    uint8_t** box_split_deref;
} RB_fn_ctx;

// Bitset helpers for temporals [0 .. num_temps - 1]
static inline size_t rb_bitset_words(const size_t num_temps) {
    return (num_temps + 63) / 64;
}

static inline void rb_bitset_set(uint64_t* bs, const MIR_temporal_id t, const size_t num_temps) {
    if (t < num_temps) {
        bs[t >> 6] |= (1ULL << (t & 63));
    }
}

static inline bool rb_bitset_test(const uint64_t* bs, const MIR_temporal_id t, const size_t num_temps) {
    if (t >= num_temps) return false;
    return (bs[t >> 6] & (1ULL << (t & 63))) != 0;
}

// rb_provenance.c
RB_place rb_place_clone(const RB_place* src);
void rb_place_free(RB_place* p);
bool rb_place_eq(const RB_place* a, const RB_place* b);
bool rb_places_overlap(const RB_place* a, const RB_place* b);
void rb_prov_free(RB_temp_prov* p);
bool rb_prov_has_projection_kind(const RB_temp_prov* pv, RB_proj_kind kind);
MIR_temporal_id rb_resolve_root_temp(const RB_temp_prov* provs, size_t num_temps, MIR_temporal_id t);
bool rb_is_borrow_or_mut_ref(const TC_typeid* t);
bool rb_is_mut_borrow_type(const TC_typeid* t);
bool rb_type_contains_mut_borrow(const TC_typeid* t, const TC_TypeTable* nct);
void rb_build_provenance(RB_fn_ctx* ctx);
void rb_prescan_fn(RB_fn_ctx* ctx);

// rb_ownership.c
typedef void (*RB_moved_op_fn)(
    const MIR_instr* instr,
    MIR_temporal_id op,
    const TC_typeid* op_type,
    void* userdata
);

bool rb_is_owning_move_type(const TC_typeid* t, const TC_TypeTable* nct);
void rb_for_each_moved_operand(
    const MIR_instr* instr,
    const MIR_func* fn,
    const TC_TypeTable* nct,
    size_t num_temps,
    RB_moved_op_fn cb,
    void* userdata
);
void rb_apply_instr_ownership(
    const MIR_instr* instr,
    const MIR_func* fn,
    const TC_TypeTable* nct,
    const RB_temp_prov* provs,
    size_t num_temps,
    RB_own_state* state,
    RB_own_state* box_inner,
    RB_own_state* const* out_states,
    RB_own_state* const* out_box_inner,
    const bool* visited,
    size_t num_blocks,
    bool check_errors,
    bool* ok_out
);
void rb_compute_ownership_dataflow(RB_fn_ctx* ctx);
void rb_instr_def_use(
    const MIR_instr* instr,
    uint64_t* def_bs,
    uint64_t* use_bs,
    size_t num_temps
);
void rb_compute_liveness(RB_fn_ctx* ctx);

// rb_borrow_verify.c
bool rb_verify_fn_borrows_and_drops(RB_fn_ctx* ctx);

// rb_drop_flags.c
void rb_emit_error(
    const MIR_func* fn,
    const TokenSpan* primary_span,
    const char* message,
    const TokenSpan* hint_span,
    const char* hint_message,
    bool is_borrow
);
void rb_emit_moved_value_error(
    const MIR_func* fn,
    const TokenSpan* span,
    const MIR_temporal* mt,
    bool is_load
);
void rb_register_destructor_type(TC_typeid_LIST* list, const TC_typeid* t);
void rb_alloc_drop_flag_slot(MIR_func* fn, MIR_temporal_id* slots, MIR_temporal_id dest);
void rb_materialize_drop_flags(RB_fn_ctx* ctx);

#endif // KLEPCOMPILER_RB_INTERNAL_H
