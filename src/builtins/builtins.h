#ifndef KLEPCOMPILER_BUILTINS_H
#define KLEPCOMPILER_BUILTINS_H

#include <stdint.h>
#include "sv_u64_map.h"

typedef struct TC_TypeTable TC_TypeTable;

typedef enum {
    BUILTIN_NONE = 0,
    BUILTIN_LIST_PUSH,
    BUILTIN_LIST_POP,
    BUILTIN_LIST_CLEAR,
    BUILTIN_LIST_RESERVE,
    BUILTIN_LIST_FROM_RAW,
    BUILTIN_PRINT_SLICE_CHAR,
    BUILTIN_PRINT_I8,
    BUILTIN_PRINT_I16,
    BUILTIN_PRINT_I32,
    BUILTIN_PRINT_I64,
    BUILTIN_PRINT_U8,
    BUILTIN_PRINT_U16,
    BUILTIN_PRINT_U32,
    BUILTIN_PRINT_U64,
    BUILTIN_PRINT_F32,
    BUILTIN_PRINT_F64,
    BUILTIN_PRINT_BOOL,
    BUILTIN_PRINT_CHAR,
} BuiltinKind;

void register_builtins(
    TC_TypeTable* restrict nct,
    khash_t(sv_u64_map)* restrict identifier_map,
    uint64_t* restrict identifier_map_cnt
);

#endif //KLEPCOMPILER_BUILTINS_H
