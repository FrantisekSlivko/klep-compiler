#ifndef KLEPCOMPILER_RAII_BORROW_CHECK_H
#define KLEPCOMPILER_RAII_BORROW_CHECK_H

#include <stdbool.h>
#include <stdint.h>

#include "mir.h"
#include "sv_u64_map.h"

typedef enum {
    RB_PROJ_FIELD = 0,
    RB_PROJ_INDEX,
    RB_PROJ_ENUM_PAYLOAD,
    RB_PROJ_DEREF,
} RB_proj_kind;

typedef struct {
    RB_proj_kind kind;
    uint32_t index_or_field; // field/variant index when applicable
} RB_proj;
init_prefixed_full_list_type(RB_proj)

typedef struct {
    MIR_temporal_id base;
    RB_proj_LIST projections;
} RB_place;

typedef enum {
    RB_OWN_UNINIT = 0,
    RB_OWN_INIT,
    RB_OWN_MOVED,
    RB_OWN_MAYBE_MOVED,
} RB_own_state;

typedef struct {
    RB_place borrowed_place;
    MIR_temporal_id ref_temp;
    MIR_temporal_id parent_ref; // non-zero if this loan is a reborrow/sub-borrow of another active loan
    bool is_mut; // true for MutRef / MutSlice, false for Ref / Slice
    TokenSpan origin_span;
    bool is_active;
} RB_loan;
init_prefixed_full_list_type(RB_loan)

typedef struct {
    RB_own_state* own_states; // indexed by MIR_temporal_id (1..highest_temporal_number)
    RB_loan_LIST active_loans;
} RB_block_state;

bool raii_borrow_check_module(
    MIR_func_LIST* mir_funcs,
    const TC_TypeTable* nct,
    TC_typeid_LIST* type_needing_destructor,
    khash_t(sv_u64_map)* identifier_map
);

#endif //KLEPCOMPILER_RAII_BORROW_CHECK_H
