#include "passes/raii_borrow_check/raii_borrow_check.h"

#include <stddef.h>

#include "passes/type_utils.h"

bool raii_borrow_check_module(
    MIR_func_LIST* mir_funcs,
    const TC_TypeTable* nct,
    TC_typeid_LIST* type_needing_destructor,
    khash_t(sv_u64_map)* identifier_map
) {

    if (mir_funcs == NULL) {
        return true;
    }

    for (size_t i = 0; i < mir_funcs->len; i++) {
        const MIR_func* fn = &mir_funcs->array[i];
    }

    return true;
}
