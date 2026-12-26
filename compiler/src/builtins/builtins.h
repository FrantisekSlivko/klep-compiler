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
} BuiltinKind;

void register_builtins(
    TC_TypeTable* restrict nct,
    khash_t(sv_u64_map)* restrict identifier_map,
    uint64_t* restrict identifier_map_cnt
);

#endif //KLEPCOMPILER_BUILTINS_H
