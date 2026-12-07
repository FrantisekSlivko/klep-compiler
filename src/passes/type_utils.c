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
    (void)nct;
    if (t == NULL) return false;
    switch (t->ty) {
        case TC_TY_Void:
        case TC_TY_Primitive:
        case TC_TY_Ref:
        case TC_TY_MutRef:
        case TC_TY_Slice:
        case TC_TY_MutSlice:
            return true;
        case TC_TY_Struct:
        case TC_TY_Enum:
        case TC_TY_Array:
        case TC_TY_List:
        case TC_TY_Box:
        case TC_TY_External_Type:
            return false;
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
