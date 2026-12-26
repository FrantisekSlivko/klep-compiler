#ifndef KLEPCOMPILER_TYPE_UTILS_H
#define KLEPCOMPILER_TYPE_UTILS_H

#include "passes/inference_check_types.h"

bool is_type_eq(const TC_typeid* a, const TC_typeid* b);


/// performs deep and full copy
TC_typeid TC_typeid_deep_copy(const TC_typeid* restrict src);

/// allocates TC_typeid and makes deep copy
TC_typeid* TC_typeid_new_copy(const TC_typeid* restrict src);

bool tc_type_is_copy(const TC_typeid* t, const TC_TypeTable* nct);
bool tc_type_needs_drop(const TC_typeid* t, const TC_TypeTable* nct);
bool tc_type_contains_borrow(const TC_typeid* t, const TC_TypeTable* nct);
bool tc_is_void_or_empty_struct(const TC_typeid* restrict t, const TC_TypeTable* restrict nct);

#endif //KLEPCOMPILER_TYPE_UTILS_H
