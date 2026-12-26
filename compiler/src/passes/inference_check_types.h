
#ifndef KLEPCOMPILER_TYPECHECKING_TYPES_H
#define KLEPCOMPILER_TYPECHECKING_TYPES_H

#include "typecompletion.h"
#include <stddef.h>


typedef struct {
    TC_typeid type;
    SpannedIdentifier name;
} TC_arg;

init_prefixed_full_list_type(TC_arg)


typedef struct {
    size_t block;
    size_t instr_nth;
} TC_InstrPos;

init_prefixed_full_list_type(TC_InstrPos)

typedef enum {
    TC_VK_Int,
    TC_VK_Float,
    TC_VK_Bool,
    TC_VK_Array,
} TC_Value_kind;

typedef struct TC_Value_LIST TC_Value_LIST;

typedef struct TC_Value {
    TC_Value_kind kind;

    union {
        int64_t Int;
        float64_t Float;
        bool Bool;
        TC_Value_LIST* Array;
    };
} TC_Value;

init_prefixed_full_list_type(TC_Value)


typedef struct {
    /// false if not set
    bool known_temporal;

    TC_typeid type;

    /// will have parallel array with values
    bool is_value_known;
    // is set on the linear pass
    bool is_addressable;
    // union {
    //     void* null;
    //     TC_Value value;
    // };
} TC_Entry;

init_prefixed_full_list_type(TC_Entry)


typedef struct {
    IR_temporal temporal;
    TC_typeid type;
} IR_temporal_and_TC_type;

typedef struct {
    IR_temporal a;
    IR_temporal b;
} DoubleIR_temporal;

typedef struct {
    IR_temporal a;
    IR_temporal b;
    TC_typeid t;
} DoubleIR_temporal_and_TC_typeid;

typedef struct {
    bool has_rewrite;
    IR_temporal rewrite;
} IR_rewrite;

init_prefixed_full_list_type(IR_rewrite)


typedef struct {
    IR_temporal from;
    IR_temporal to;
} IR_temp_map;

init_prefixed_full_list_type(IR_temp_map)

typedef struct {
    bool is_resolved;
    size_t fn_index;
} TC_ResolvedFn;

typedef struct {
    TC_ResolvedFn* items;
    size_t* block_offsets;
    size_t block_count;
    size_t total_instrs;
} TC_FnCallCache;

static inline TC_FnCallCache TC_FnCallCache_new(const IR_func fn) {
    const size_t block_count = fn.blocks.len;
    size_t* block_offsets = block_count > 0 ? malloc(sizeof(size_t) * block_count) : NULL;
    size_t total_instrs = 0;
    for (size_t b = 0; b < block_count; b++) {
        block_offsets[b] = total_instrs;
        total_instrs += fn.blocks.array[b].instructions.len;
    }
    TC_ResolvedFn* items = total_instrs > 0 ? calloc(total_instrs, sizeof(TC_ResolvedFn)) : NULL;
    return (TC_FnCallCache){
        .items = items,
        .block_offsets = block_offsets,
        .block_count = block_count,
        .total_instrs = total_instrs,
    };
}

static inline void TC_FnCallCache_free(TC_FnCallCache* restrict cache) {
    if (cache == NULL) return;
    free(cache->items);
    free(cache->block_offsets);
    *cache = (TC_FnCallCache){0};
}

static inline void TC_FnCallCache_set(
    TC_FnCallCache* restrict cache,
    const size_t block_id,
    const size_t instr_nth,
    const size_t fn_index
) {
    if (cache == NULL || block_id >= cache->block_count) return;
    const size_t idx = cache->block_offsets[block_id] + instr_nth;
    if (idx >= cache->total_instrs) return;
    cache->items[idx] = (TC_ResolvedFn){
        .is_resolved = true,
        .fn_index = fn_index,
    };
}

static inline void TC_FnCallCache_clear(
    TC_FnCallCache* restrict cache,
    const size_t block_id,
    const size_t instr_nth
) {
    if (cache == NULL || block_id >= cache->block_count) return;
    const size_t idx = cache->block_offsets[block_id] + instr_nth;
    if (idx >= cache->total_instrs) return;
    cache->items[idx].is_resolved = false;
}

static inline const IR_func* TC_FnCallCache_get(
    const TC_FnCallCache* restrict cache,
    const size_t block_id,
    const size_t instr_nth,
    const TC_TypeTable* restrict nct
) {
    if (cache == NULL || nct == NULL || block_id >= cache->block_count) return NULL;
    const size_t idx = cache->block_offsets[block_id] + instr_nth;
    if (idx >= cache->total_instrs) return NULL;
    const TC_ResolvedFn entry = cache->items[idx];
    if (!entry.is_resolved || entry.fn_index >= nct->functions.len) return NULL;
    return &nct->functions.array[entry.fn_index];
}



#endif //KLEPCOMPILER_TYPECHECKING_TYPES_H
