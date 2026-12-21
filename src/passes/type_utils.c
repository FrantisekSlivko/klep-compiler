#include "type_utils.h"


bool is_type_eq(const TC_typeid* a, const TC_typeid* b) {
    if ((ptrdiff_t) a == (ptrdiff_t) b) return true;
    if (a->ty != b->ty) return false;
    switch (a->ty) {
        case TC_TY_Void: return true;
        case TC_TY_Primitive: return a->info.primitive == b->info.primitive;
        case TC_TY_Struct:
        case TC_TY_Enum: return a->info.type_id == b->info.type_id;
        case TC_TY_Ref:
        case TC_TY_MutRef:
        case TC_TY_List:
        case TC_TY_Box:
        case TC_TY_Slice:
        case TC_TY_MutSlice: return is_type_eq(a->info.contained, b->info.contained);
        case TC_TY_Array: {
            if (a->info.t_array.array_size != b->info.t_array.array_size) return false;
            return is_type_eq(a->info.t_array.contained, b->info.t_array.contained);
        }
        case TC_TY_External_Type: return a->info.external_type.identifier == b->info.external_type.identifier;
    }
    INTERNAL_ERROR("control flow error");
}



/// performs deep and full copy
TC_typeid TC_typeid_deep_copy(const TC_typeid* src) {
    TC_typeid out = *src;
    switch (src->ty) {
        case TC_TY_Void:
        case TC_TY_Primitive:
        case TC_TY_Struct:
        case TC_TY_Enum:
        case TC_TY_External_Type:
            return out;
        case TC_TY_Ref:
        case TC_TY_MutRef:
        case TC_TY_List:
        case TC_TY_Box:
        case TC_TY_Slice:
        case TC_TY_MutSlice: {
            out.info.contained = TC_typeid_new_copy(src->info.contained);
            return out;
        }
        case TC_TY_Array: {
            out.info.t_array.contained = TC_typeid_new_copy(src->info.t_array.contained);
            return out;
        }
    }
    UNREACHABLE()
}

/// allocates TC_typeid and makes deep copy
TC_typeid* TC_typeid_new_copy(const TC_typeid* src) {
    TC_typeid* t = malloc(sizeof(TC_typeid));
    if (!t) abort();
    *t = TC_typeid_deep_copy(src);
    return t;
}

bool tc_type_is_copy(const TC_typeid* t, const TC_TypeTable* nct) {
    if (t == NULL) return false;
    switch (t->ty) {
        case TC_TY_Void:
        case TC_TY_Primitive:
        case TC_TY_Ref:
        case TC_TY_Slice:
            return true;
        case TC_TY_MutRef:
        case TC_TY_MutSlice:
        case TC_TY_List:
        case TC_TY_Box:
        case TC_TY_External_Type:
            return false;
        case TC_TY_Array:
            return tc_type_is_copy(t->info.t_array.contained, nct);
        case TC_TY_Struct: {
            if (nct == NULL || t->info.type_id >= nct->structs.len) return false;
            const TC_structdef* sd = &nct->structs.array[t->info.type_id];
            for (size_t i = 0; i < sd->fields.len; i++) {
                if (!tc_type_is_copy(&sd->fields.array[i].type, nct)) return false;
            }
            return true;
        }
        case TC_TY_Enum: {
            if (nct == NULL || t->info.type_id >= nct->enums.len) return false;
            const TC_enumdef* ed = &nct->enums.array[t->info.type_id];
            for (size_t v = 0; v < ed->variants.len; v++) {
                const TC_enumdef_variant* var = &ed->variants.array[v];
                for (size_t i = 0; i < var->values_len; i++) {
                    if (!tc_type_is_copy(&var->values[i], nct)) return false;
                }
            }
            return true;
        }
    }
    UNREACHABLE()
}

bool tc_type_needs_drop(const TC_typeid* t, const TC_TypeTable* nct) {
    if (t == NULL) return false;
    switch (t->ty) {
        case TC_TY_Void:
        case TC_TY_Primitive:
        case TC_TY_Ref:
        case TC_TY_MutRef:
        case TC_TY_Slice:
        case TC_TY_MutSlice:
        case TC_TY_External_Type:
            return false;
        case TC_TY_Box:
        case TC_TY_List:
            return true;
        case TC_TY_Array:
            return tc_type_needs_drop(t->info.t_array.contained, nct);
        case TC_TY_Struct: {
            if (nct == NULL || t->info.type_id >= nct->structs.len) return false;
            const TC_structdef* sd = &nct->structs.array[t->info.type_id];
            for (size_t i = 0; i < sd->fields.len; i++) {
                if (tc_type_needs_drop(&sd->fields.array[i].type, nct)) return true;
            }
            return false;
        }
        case TC_TY_Enum: {
            if (nct == NULL || t->info.type_id >= nct->enums.len) return false;
            const TC_enumdef* ed = &nct->enums.array[t->info.type_id];
            for (size_t v = 0; v < ed->variants.len; v++) {
                const TC_enumdef_variant* var = &ed->variants.array[v];
                for (size_t i = 0; i < var->values_len; i++) {
                    if (tc_type_needs_drop(&var->values[i], nct)) return true;
                }
            }
            return false;
        }
    }
    UNREACHABLE()
}

static bool tc_type_contains_borrow_impl(
    const TC_typeid* t,
    const TC_TypeTable* nct,
    bool* visited_structs,
    bool* visited_enums
) {
    if (t == NULL) return false;
    switch (t->ty) {
        case TC_TY_Void:
        case TC_TY_Primitive:
        case TC_TY_External_Type:
            return false;
        case TC_TY_Ref:
        case TC_TY_MutRef:
        case TC_TY_Slice:
        case TC_TY_MutSlice:
            return true;
        case TC_TY_Box:
        case TC_TY_List:
            return tc_type_contains_borrow_impl(t->info.contained, nct, visited_structs, visited_enums);
        case TC_TY_Array:
            return tc_type_contains_borrow_impl(t->info.t_array.contained, nct, visited_structs, visited_enums);
        case TC_TY_Struct: {
            if (nct == NULL || t->info.type_id >= nct->structs.len) return false;
            if (visited_structs[t->info.type_id]) return false;
            visited_structs[t->info.type_id] = true;
            const TC_structdef* sd = &nct->structs.array[t->info.type_id];
            for (size_t i = 0; i < sd->fields.len; i++) {
                if (tc_type_contains_borrow_impl(&sd->fields.array[i].type, nct, visited_structs, visited_enums)) {
                    return true;
                }
            }
            return false;
        }
        case TC_TY_Enum: {
            if (nct == NULL || t->info.type_id >= nct->enums.len) return false;
            if (visited_enums[t->info.type_id]) return false;
            visited_enums[t->info.type_id] = true;
            const TC_enumdef* ed = &nct->enums.array[t->info.type_id];
            for (size_t v = 0; v < ed->variants.len; v++) {
                const TC_enumdef_variant* var = &ed->variants.array[v];
                for (size_t i = 0; i < var->values_len; i++) {
                    if (tc_type_contains_borrow_impl(&var->values[i], nct, visited_structs, visited_enums)) {
                        return true;
                    }
                }
            }
            return false;
        }
    }
    UNREACHABLE()
}

bool tc_type_contains_borrow(const TC_typeid* t, const TC_TypeTable* nct) {
    if (t == NULL) return false;
    bool stack_structs[64] = {0};
    bool stack_enums[64] = {0};
    bool* visited_structs = NULL;
    bool* visited_enums = NULL;
    bool alloc_structs = false;
    bool alloc_enums = false;

    if (nct != NULL) {
        if (nct->structs.len <= 64) {
            visited_structs = stack_structs;
        } else {
            visited_structs = calloc(nct->structs.len, sizeof(bool));
            if (!visited_structs) abort();
            alloc_structs = true;
        }
        if (nct->enums.len <= 64) {
            visited_enums = stack_enums;
        } else {
            visited_enums = calloc(nct->enums.len, sizeof(bool));
            if (!visited_enums) abort();
            alloc_enums = true;
        }
    }

    const bool res = tc_type_contains_borrow_impl(t, nct, visited_structs, visited_enums);

    if (alloc_structs) free(visited_structs);
    if (alloc_enums) free(visited_enums);
    return res;
}

bool tc_is_void_or_empty_struct(const TC_typeid* restrict t, const TC_TypeTable* restrict nct) {
    if (t == NULL) return false;
    if (t->ty == TC_TY_Void) return true;
    if (t->ty == TC_TY_Struct && nct != NULL && t->info.type_id < nct->structs.len) {
        return nct->structs.array[t->info.type_id].layout.size == 0;
    }
    return false;
}
