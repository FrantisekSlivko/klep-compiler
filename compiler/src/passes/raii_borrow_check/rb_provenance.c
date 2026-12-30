#include "passes/raii_borrow_check/rb_internal.h"

#include <stdlib.h>

RB_place rb_place_clone(const RB_place* src) {
    RB_place out = {
        .base = src->base,
        .projections = RB_proj_LIST_new_with_capacity(src->projections.len),
    };
    for (size_t i = 0; i < src->projections.len; i++) {
        RB_proj_LIST_push(&out.projections, src->projections.array[i]);
    }
    return out;
}

void rb_place_free(RB_place* p) {
    RB_proj_LIST_free(&p->projections);
    p->base = 0;
}

bool rb_place_eq(const RB_place* a, const RB_place* b) {
    if (a->base != b->base || a->projections.len != b->projections.len) return false;
    for (size_t i = 0; i < a->projections.len; i++) {
        if (a->projections.array[i].kind != b->projections.array[i].kind ||
            a->projections.array[i].index_or_field != b->projections.array[i].index_or_field) {
            return false;
        }
    }
    return true;
}

bool rb_places_overlap(const RB_place* a, const RB_place* b) {
    if (a->base == 0 || b->base == 0) return false;
    if (a->base != b->base) return false;
    const size_t min_len = a->projections.len < b->projections.len
        ? a->projections.len
        : b->projections.len;
    for (size_t i = 0; i < min_len; i++) {
        const RB_proj pa = a->projections.array[i];
        const RB_proj pb = b->projections.array[i];
        if (pa.kind != pb.kind) return false;
        if (pa.kind == RB_PROJ_FIELD || pa.kind == RB_PROJ_ENUM_PAYLOAD) {
            if (pa.index_or_field != pb.index_or_field) {
                return false;
            }
        }
        // RB_PROJ_INDEX and RB_PROJ_DEREF conservatively overlap with same kind
    }
    return true;
}

static bool prov_add_place(RB_temp_prov* dst, const RB_place* p, const bool is_mut) {
    if (p->base == 0) return false;
    for (size_t i = 0; i < dst->places_len; i++) {
        const RB_place* e = &dst->places[i];
        if (e->base == p->base && e->projections.len == p->projections.len) {
            bool same = true;
            for (size_t k = 0; k < e->projections.len; k++) {
                if (e->projections.array[k].kind != p->projections.array[k].kind ||
                    e->projections.array[k].index_or_field != p->projections.array[k].index_or_field) {
                    same = false;
                    break;
                }
            }
            if (same) {
                if (is_mut && !dst->place_is_mut[i]) {
                    dst->place_is_mut[i] = true;
                    return true;
                }
                return false;
            }
        }
    }
    if (dst->places_len == dst->places_cap) {
        dst->places_cap = dst->places_cap == 0 ? 2 : dst->places_cap * 2;
        dst->places = realloc(dst->places, sizeof(RB_place) * dst->places_cap);
        dst->place_is_mut = realloc(dst->place_is_mut, sizeof(bool) * dst->places_cap);
        if (!dst->places || !dst->place_is_mut) abort();
    }
    dst->places[dst->places_len] = rb_place_clone(p);
    dst->place_is_mut[dst->places_len] = is_mut;
    dst->places_len++;
    return true;
}

static bool prov_copy_from_ex(RB_temp_prov* dst, const RB_temp_prov* src, const bool copy_mut) {
    bool changed = false;
    for (size_t i = 0; i < src->places_len; i++) {
        const bool is_mut = copy_mut ? src->place_is_mut[i] : false;
        if (prov_add_place(dst, &src->places[i], is_mut)) {
            changed = true;
        }
    }
    if (src->has_external_borrow && !dst->has_external_borrow) {
        dst->has_external_borrow = true;
        changed = true;
    }
    if (!dst->has_origin_span && src->has_origin_span) {
        dst->origin_span = src->origin_span;
        dst->has_origin_span = true;
        changed = true;
    }
    if (dst->parent_ref == 0 && src->parent_ref != 0) {
        dst->parent_ref = src->parent_ref;
        changed = true;
    }
    return changed;
}

static bool prov_copy_from(RB_temp_prov* dst, const RB_temp_prov* src) {
    return prov_copy_from_ex(dst, src, true);
}

void rb_prov_free(RB_temp_prov* p) {
    for (size_t i = 0; i < p->places_len; i++) {
        rb_place_free(&p->places[i]);
    }
    free(p->places);
    free(p->place_is_mut);
    p->places = NULL;
    p->place_is_mut = NULL;
    p->places_len = 0;
    p->places_cap = 0;
}

bool rb_prov_has_projection_kind(const RB_temp_prov* pv, const RB_proj_kind kind) {
    for (size_t i = 0; i < pv->places_len; i++) {
        for (size_t k = 0; k < pv->places[i].projections.len; k++) {
            if (pv->places[i].projections.array[k].kind == kind) return true;
        }
    }
    return false;
}

MIR_temporal_id rb_resolve_root_temp(
    const RB_temp_prov* provs,
    const size_t num_temps,
    MIR_temporal_id t
) {
    size_t steps = 0;
    while (t > 0 && t < num_temps && provs[t].slot_alias != 0 && steps < num_temps) {
        t = provs[t].slot_alias;
        steps++;
    }
    return t;
}

// Compute all provenance places for `src` (if `src` itself is a borrow, its borrowed places;
// otherwise `{ .base = resolve_root_temp(src) }`).
static bool collect_source_places(
    const RB_temp_prov* provs,
    const size_t num_temps,
    const MIR_temporal_id src,
    RB_temp_prov* out
) {
    if (src == 0 || src >= num_temps) return false;
    if (provs[src].places_len > 0 || provs[src].has_external_borrow) {
        return prov_copy_from_ex(out, &provs[src], false);
    }
    const MIR_temporal_id root = rb_resolve_root_temp(provs, num_temps, src);
    if (root > 0 && root < num_temps) {
        RB_place p = { .base = root, .projections = RB_proj_LIST_new() };
        const bool changed = prov_add_place(out, &p, false);
        rb_place_free(&p);
        return changed;
    }
    return false;
}

bool rb_is_borrow_or_mut_ref(const TC_typeid* t) {
    if (t == NULL) return false;
    return t->ty == TC_TY_Ref || t->ty == TC_TY_MutRef ||
           t->ty == TC_TY_Slice || t->ty == TC_TY_MutSlice;
}

bool rb_is_mut_borrow_type(const TC_typeid* t) {
    if (t == NULL) return false;
    return t->ty == TC_TY_MutRef || t->ty == TC_TY_MutSlice;
}

static bool type_contains_mut_borrow_impl(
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
        case TC_TY_Ref:
        case TC_TY_Slice:
            return false;
        case TC_TY_MutRef:
        case TC_TY_MutSlice:
            return true;
        case TC_TY_Box:
        case TC_TY_List:
            return type_contains_mut_borrow_impl(t->info.contained, nct, visited_structs, visited_enums);
        case TC_TY_Array:
            return type_contains_mut_borrow_impl(t->info.t_array.contained, nct, visited_structs, visited_enums);
        case TC_TY_Struct: {
            if (nct == NULL || t->info.type_id >= nct->structs.len) return false;
            if (visited_structs[t->info.type_id]) return false;
            visited_structs[t->info.type_id] = true;
            const TC_structdef* sd = &nct->structs.array[t->info.type_id];
            for (size_t i = 0; i < sd->fields.len; i++) {
                if (type_contains_mut_borrow_impl(&sd->fields.array[i].type, nct, visited_structs, visited_enums)) {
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
                    if (type_contains_mut_borrow_impl(&var->values[i], nct, visited_structs, visited_enums)) {
                        return true;
                    }
                }
            }
            return false;
        }
    }
    return false;
}

bool rb_type_contains_mut_borrow(const TC_typeid* t, const TC_TypeTable* nct) {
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

    const bool res = type_contains_mut_borrow_impl(t, nct, visited_structs, visited_enums);

    if (alloc_structs) free(visited_structs);
    if (alloc_enums) free(visited_enums);
    return res;
}

void rb_build_provenance(RB_fn_ctx* ctx) {
    const MIR_func* fn = ctx->fn;
    const TC_TypeTable* nct = ctx->nct;
    const size_t num_blocks = ctx->num_blocks;
    const size_t orig_num_temps = ctx->orig_num_temps;

    RB_temp_prov* provs = calloc(orig_num_temps, sizeof(RB_temp_prov));
    if (!provs) abort();
    ctx->provs = provs;

#define SET_PROV_FIELD(field, val) do { \
    if ((field) != (val)) { (field) = (val); prov_changed = true; } \
} while (0)

    bool prov_changed = true;
    while (prov_changed) {
        prov_changed = false;
        for (size_t b = 0; b < num_blocks; b++) {
            const MIR_block* blk = &fn->blocks.array[b];
            for (size_t i = 0; i < blk->instructions.len; i++) {
                const MIR_instr* instr = &blk->instructions.array[i];
                switch (instr->type) {
                    case MIR_TY__LOAD: {
                        const MIR_temporal_id d = instr->info.load.dest;
                        const MIR_temporal_id s = instr->info.load.slot;
                        if (d < orig_num_temps && s < orig_num_temps) {
                            SET_PROV_FIELD(provs[d].slot_alias, s);
                            if (prov_copy_from(&provs[d], &provs[s])) prov_changed = true;
                        }
                        break;
                    }
                    case MIR_TY__COPY:
                    case MIR_TY__MOVE: {
                        const MIR_temporal_id d = instr->info.move.dest;
                        const MIR_temporal_id s = instr->info.move.src;
                        if (d < orig_num_temps && s < orig_num_temps &&
                            tc_type_contains_borrow(&instr->info.move.type, nct)) {
                            if (prov_copy_from(&provs[d], &provs[s])) prov_changed = true;
                        }
                        break;
                    }
                    case MIR_TY__STORE_INIT:
                    case MIR_TY__STORE_ASSIGN: {
                        const MIR_temporal_id ptr = instr->info.store.ptr;
                        const MIR_temporal_id val = instr->info.store.val;
                        if (ptr < orig_num_temps && val < orig_num_temps &&
                            fn->temporals.array[ptr].type.ty != TC_TY_MutRef &&
                            tc_type_contains_borrow(&instr->info.store.val_type, nct)) {
                            if (prov_copy_from(&provs[ptr], &provs[val])) prov_changed = true;
                        }
                        break;
                    }
                    case MIR_TY__REF_OF: {
                        const MIR_temporal_id d = instr->info.ref_of.dest;
                        const MIR_temporal_id s = instr->info.ref_of.src;
                        if (d < orig_num_temps && s < orig_num_temps) {
                            const bool is_mut = instr->info.ref_of.is_mut || instr->info.ref_of.type.ty == TC_TY_MutRef;
                            if (!provs[d].has_origin_span) {
                                provs[d].origin_span = instr->span;
                                provs[d].has_origin_span = true;
                                prov_changed = true;
                            }
                            if (rb_is_borrow_or_mut_ref(&fn->temporals.array[s].type)) {
                                if (provs[d].parent_ref == 0 && s != 0 && tc_type_contains_borrow(&fn->temporals.array[s].type, nct)) {
                                    provs[d].parent_ref = s;
                                    prov_changed = true;
                                }
                                RB_temp_prov tmp = {0};
                                collect_source_places(provs, orig_num_temps, s, &tmp);
                                if (tmp.has_external_borrow && !provs[d].has_external_borrow) {
                                    provs[d].has_external_borrow = true;
                                    prov_changed = true;
                                }
                                for (size_t k = 0; k < tmp.places_len; k++) {
                                    if (prov_add_place(&provs[d], &tmp.places[k], is_mut)) {
                                        prov_changed = true;
                                    }
                                }
                                rb_prov_free(&tmp);
                            } else {
                                const MIR_temporal_id root = rb_resolve_root_temp(provs, orig_num_temps, s);
                                RB_place p = { .base = root, .projections = RB_proj_LIST_new() };
                                if (prov_add_place(&provs[d], &p, is_mut)) {
                                    prov_changed = true;
                                }
                                rb_place_free(&p);
                            }
                        }
                        break;
                    }
                    case MIR_TY__CALC_PTR: {
                        const MIR_temporal_id d = instr->info.calc_ptr.dest;
                        const MIR_temporal_id base = instr->info.calc_ptr.has_provenance_root
                            ? instr->info.calc_ptr.provenance_root
                            : instr->info.calc_ptr.base;
                        if (d < orig_num_temps && base < orig_num_temps) {
                            const bool is_mut = rb_is_mut_borrow_type(&instr->info.calc_ptr.result_type);
                            if (!provs[d].is_calc_ptr) {
                                provs[d].is_calc_ptr = true;
                                prov_changed = true;
                            }
                            if (!provs[d].has_origin_span) {
                                provs[d].origin_span = instr->span;
                                provs[d].has_origin_span = true;
                                prov_changed = true;
                            }
                            if (provs[d].parent_ref == 0 && base != 0 &&
                                tc_type_contains_borrow(&fn->temporals.array[base].type, nct)) {
                                provs[d].parent_ref = base;
                                prov_changed = true;
                            }

                            RB_temp_prov base_places = {0};
                            collect_source_places(provs, orig_num_temps, base, &base_places);
                            if (base_places.has_external_borrow && !provs[d].has_external_borrow) {
                                provs[d].has_external_borrow = true;
                                prov_changed = true;
                            }

                            RB_proj proj = {
                                .kind = RB_PROJ_FIELD,
                                .index_or_field = instr->info.calc_ptr.field_or_variant_idx,
                            };
                            switch (instr->info.calc_ptr.origin) {
                                case MIR_PTR_RAW: proj.kind = RB_PROJ_DEREF; break;
                                case MIR_PTR_STRUCT_FIELD: proj.kind = RB_PROJ_FIELD; break;
                                case MIR_PTR_INDEX: proj.kind = RB_PROJ_INDEX; break;
                                case MIR_PTR_ENUM_PAYLOAD: proj.kind = RB_PROJ_ENUM_PAYLOAD; break;
                            }
                            for (size_t k = 0; k < base_places.places_len; k++) {
                                RB_place np = rb_place_clone(&base_places.places[k]);
                                RB_proj_LIST_push(&np.projections, proj);
                                if (prov_add_place(&provs[d], &np, is_mut)) {
                                    prov_changed = true;
                                }
                                rb_place_free(&np);
                            }
                            rb_prov_free(&base_places);
                        }
                        break;
                    }
                    case MIR_TY__SUBSLICE: {
                        const MIR_temporal_id d = instr->info.subslice.dest;
                        const MIR_temporal_id base = instr->info.subslice.has_provenance_root
                            ? instr->info.subslice.provenance_root
                            : instr->info.subslice.base_ptr;
                        if (d < orig_num_temps && base < orig_num_temps) {
                            const bool is_mut = rb_is_mut_borrow_type(&instr->info.subslice.result_type);
                            if (!provs[d].is_calc_ptr) {
                                provs[d].is_calc_ptr = true;
                                prov_changed = true;
                            }
                            if (!provs[d].has_origin_span) {
                                provs[d].origin_span = instr->span;
                                provs[d].has_origin_span = true;
                                prov_changed = true;
                            }
                            if (provs[d].parent_ref == 0 && base != 0 &&
                                tc_type_contains_borrow(&fn->temporals.array[base].type, nct)) {
                                provs[d].parent_ref = base;
                                prov_changed = true;
                            }

                            RB_temp_prov base_places = {0};
                            collect_source_places(provs, orig_num_temps, base, &base_places);
                            if (base_places.has_external_borrow && !provs[d].has_external_borrow) {
                                provs[d].has_external_borrow = true;
                                prov_changed = true;
                            }

                            const RB_proj proj = {
                                .kind = RB_PROJ_INDEX,
                                .index_or_field = 0,
                            };
                            for (size_t k = 0; k < base_places.places_len; k++) {
                                RB_place np = rb_place_clone(&base_places.places[k]);
                                RB_proj_LIST_push(&np.projections, proj);
                                if (prov_add_place(&provs[d], &np, is_mut)) {
                                    prov_changed = true;
                                }
                                rb_place_free(&np);
                            }
                            rb_prov_free(&base_places);
                        }
                        break;
                    }
                    case MIR_TY__READ_PTR_COPY:
                    case MIR_TY__READ_PTR_MOVE: {
                        const MIR_temporal_id d = instr->info.read_ptr.dest;
                        const MIR_temporal_id p = instr->info.read_ptr.ptr;
                        if (d < orig_num_temps && p < orig_num_temps &&
                            tc_type_contains_borrow(&instr->info.read_ptr.value_type, nct)) {
                            if (prov_copy_from(&provs[d], &provs[p])) prov_changed = true;
                        }
                        break;
                    }
                    case MIR_TY__CAST: {
                        const MIR_temporal_id d = instr->info.cast.dest;
                        const MIR_temporal_id s = instr->info.cast.src;
                        if (d < orig_num_temps && s < orig_num_temps && instr->info.cast.is_borrow_cast) {
                            const bool is_mut = instr->info.cast.is_mut_borrow;
                            if (!provs[d].has_origin_span) {
                                provs[d].origin_span = instr->span;
                                provs[d].has_origin_span = true;
                                prov_changed = true;
                            }
                            if (rb_is_borrow_or_mut_ref(&fn->temporals.array[s].type)) {
                                if (provs[d].parent_ref == 0 && s != 0 &&
                                    tc_type_contains_borrow(&fn->temporals.array[s].type, nct)) {
                                    provs[d].parent_ref = s;
                                    prov_changed = true;
                                }
                                RB_temp_prov tmp = {0};
                                collect_source_places(provs, orig_num_temps, s, &tmp);
                                if (tmp.has_external_borrow && !provs[d].has_external_borrow) {
                                    provs[d].has_external_borrow = true;
                                    prov_changed = true;
                                }
                                for (size_t k = 0; k < tmp.places_len; k++) {
                                    if (prov_add_place(&provs[d], &tmp.places[k], is_mut)) {
                                        prov_changed = true;
                                    }
                                }
                                rb_prov_free(&tmp);
                            } else {
                                const MIR_temporal_id root = rb_resolve_root_temp(provs, orig_num_temps, s);
                                RB_place p = { .base = root, .projections = RB_proj_LIST_new() };
                                if (prov_add_place(&provs[d], &p, is_mut)) {
                                    prov_changed = true;
                                }
                                rb_place_free(&p);
                            }
                        }
                        break;
                    }
                    case MIR_TY__STRUCT_INIT: {
                        const MIR_temporal_id d = instr->info.struct_init.dest;
                        if (d < orig_num_temps &&
                            tc_type_contains_borrow(&fn->temporals.array[d].type, nct)) {
                            for (size_t f = 0; f < instr->info.struct_init.fields.len; f++) {
                                const MIR_temporal_id ft = instr->info.struct_init.fields.array[f].temp;
                                if (ft < orig_num_temps && tc_type_contains_borrow(&fn->temporals.array[ft].type, nct)) {
                                    if (prov_copy_from(&provs[d], &provs[ft])) {
                                        prov_changed = true;
                                    }
                                }
                            }
                        }
                        break;
                    }
                    case MIR_TY__MAKE_ENUM: {
                        const MIR_temporal_id d = instr->info.make_enum.dest;
                        if (d < orig_num_temps &&
                            tc_type_contains_borrow(&fn->temporals.array[d].type, nct)) {
                            for (size_t a = 0; a < instr->info.make_enum.args.len; a++) {
                                const MIR_temporal_id at = instr->info.make_enum.args.array[a];
                                if (at < orig_num_temps && tc_type_contains_borrow(&fn->temporals.array[at].type, nct)) {
                                    if (prov_copy_from(&provs[d], &provs[at])) {
                                        prov_changed = true;
                                    }
                                }
                            }
                        }
                        break;
                    }
                    case MIR_TY__MAKE_ARRAY: {
                        const MIR_temporal_id d = instr->info.make_array.dest;
                        if (d < orig_num_temps &&
                            tc_type_contains_borrow(&instr->info.make_array.array_type, nct)) {
                            for (size_t a = 0; a < instr->info.make_array.items.len; a++) {
                                const MIR_temporal_id it = instr->info.make_array.items.array[a];
                                if (it < orig_num_temps) {
                                    if (prov_copy_from(&provs[d], &provs[it])) {
                                        prov_changed = true;
                                    }
                                }
                            }
                        }
                        break;
                    }
                    case MIR_TY__CALL:
                    case MIR_TY__BUILTIN_CALL:
                    case MIR_TY__INDIRECT_CALL: {
                        const MIR_temporal_id_LIST* args = NULL;
                        const bool_LIST* bound_flags = NULL;
                        const TC_typeid* ret_ty = NULL;
                        bool has_dest = false;
                        MIR_temporal_id dest = 0;
                        if (instr->type == MIR_TY__CALL) {
                            args = &instr->info.call.args;
                            bound_flags = &instr->info.call.arg_is_bound;
                            ret_ty = &instr->info.call.ret_type;
                            has_dest = instr->info.call.has_dest;
                            dest = instr->info.call.dest;
                        } else if (instr->type == MIR_TY__BUILTIN_CALL) {
                            args = &instr->info.builtin_call.args;
                            bound_flags = &instr->info.builtin_call.arg_is_bound;
                            ret_ty = &instr->info.builtin_call.ret_type;
                            has_dest = instr->info.builtin_call.has_dest;
                            dest = instr->info.builtin_call.dest;
                        } else {
                            args = &instr->info.indirect_call.args;
                            bound_flags = &instr->info.indirect_call.arg_is_bound;
                            ret_ty = &instr->info.indirect_call.ret_type;
                            has_dest = instr->info.indirect_call.has_dest;
                            dest = instr->info.indirect_call.dest;
                        }
                        if (has_dest && dest < orig_num_temps && tc_type_contains_borrow(ret_ty, nct)) {
                            const bool is_mut = rb_type_contains_mut_borrow(ret_ty, nct);
                            bool any_bound = false;
                            RB_temp_prov tmp = {0};
                            for (size_t a = 0; a < args->len && a < bound_flags->len; a++) {
                                if (bound_flags->array[a]) {
                                    any_bound = true;
                                    collect_source_places(provs, orig_num_temps, args->array[a], &tmp);
                                }
                            }
                            if (tmp.has_external_borrow && !provs[dest].has_external_borrow) {
                                provs[dest].has_external_borrow = true;
                                prov_changed = true;
                            }
                            for (size_t k = 0; k < tmp.places_len; k++) {
                                if (prov_add_place(&provs[dest], &tmp.places[k], is_mut)) {
                                    prov_changed = true;
                                }
                            }
                            rb_prov_free(&tmp);
                            if (!any_bound && !provs[dest].has_external_borrow) {
                                provs[dest].has_external_borrow = true;
                                prov_changed = true;
                            }
                            if (!provs[dest].has_origin_span) {
                                provs[dest].origin_span = instr->span;
                                provs[dest].has_origin_span = true;
                                prov_changed = true;
                            }
                        }
                        break;
                    }
                    case MIR_TY__PHI: {
                        const MIR_temporal_id d = instr->info.phi.dest;
                        if (d < orig_num_temps && tc_type_contains_borrow(&instr->info.phi.type, nct)) {
                            for (size_t a = 0; a < instr->info.phi.args.len; a++) {
                                const MIR_temporal_id at = instr->info.phi.args.array[a].temp;
                                if (at < orig_num_temps) {
                                    if (prov_copy_from(&provs[d], &provs[at])) {
                                        prov_changed = true;
                                    }
                                }
                            }
                        }
                        break;
                    }
                    default:
                        break;
                }
            }
        }
    }

#undef SET_PROV_FIELD
}

static void mark_move_consumed_cb(
    const MIR_instr* instr,
    const MIR_temporal_id op,
    const TC_typeid* op_type,
    void* userdata
) {
    (void)instr;
    (void)op_type;
    bool* temp_move_consumed = userdata;
    temp_move_consumed[op] = true;
}

void rb_prescan_fn(RB_fn_ctx* ctx) {
    const MIR_func* fn = ctx->fn;
    const TC_TypeTable* nct = ctx->nct;
    const size_t num_blocks = ctx->num_blocks;
    const size_t orig_num_temps = ctx->orig_num_temps;

    bool* temp_escapes_mut = calloc(orig_num_temps, sizeof(bool));
    bool* temp_ptr_materialized = calloc(orig_num_temps, sizeof(bool));
    if (!temp_escapes_mut || !temp_ptr_materialized) abort();
    ctx->temp_escapes_mut = temp_escapes_mut;
    ctx->temp_ptr_materialized = temp_ptr_materialized;

    for (size_t b = 0; b < num_blocks; b++) {
        const MIR_block* blk = &fn->blocks.array[b];
        for (size_t i = 0; i < blk->instructions.len; i++) {
            const MIR_instr* instr = &blk->instructions.array[i];
            switch (instr->type) {
                case MIR_TY__READ_PTR_COPY:
                case MIR_TY__READ_PTR_MOVE:
                    if (instr->info.read_ptr.ptr < orig_num_temps) {
                        temp_ptr_materialized[instr->info.read_ptr.ptr] = true;
                    }
                    break;
                case MIR_TY__STORE_ASSIGN:
                case MIR_TY__STORE_INIT:
                    if (instr->info.store.ptr < orig_num_temps) {
                        temp_ptr_materialized[instr->info.store.ptr] = true;
                    }
                    if (instr->info.store.val < orig_num_temps) {
                        temp_ptr_materialized[instr->info.store.val] = true;
                        if (rb_type_contains_mut_borrow(&instr->info.store.val_type, nct)) {
                            temp_escapes_mut[instr->info.store.val] = true;
                        }
                    }
                    break;
                case MIR_TY__MOVE:
                case MIR_TY__COPY:
                    if (instr->info.move.src < orig_num_temps) {
                        temp_ptr_materialized[instr->info.move.src] = true;
                        if (rb_type_contains_mut_borrow(&instr->info.move.type, nct)) {
                            temp_escapes_mut[instr->info.move.src] = true;
                        }
                    }
                    break;
                case MIR_TY__CAST:
                    if (instr->info.cast.src < orig_num_temps) {
                        temp_ptr_materialized[instr->info.cast.src] = true;
                        if (instr->info.cast.is_mut_borrow) {
                            temp_escapes_mut[instr->info.cast.src] = true;
                        }
                    }
                    break;
                case MIR_TY__CALL:
                case MIR_TY__BUILTIN_CALL:
                case MIR_TY__INDIRECT_CALL: {
                    const MIR_temporal_id_LIST* args = (instr->type == MIR_TY__CALL) ? &instr->info.call.args
                        : (instr->type == MIR_TY__BUILTIN_CALL ? &instr->info.builtin_call.args : &instr->info.indirect_call.args);
                    const TC_typeid_LIST* arg_types = (instr->type == MIR_TY__CALL) ? &instr->info.call.arg_types
                        : (instr->type == MIR_TY__BUILTIN_CALL ? &instr->info.builtin_call.arg_types : &instr->info.indirect_call.arg_types);
                    for (size_t a = 0; a < args->len; a++) {
                        const MIR_temporal_id at = args->array[a];
                        const TC_typeid* ty = (a < arg_types->len) ? &arg_types->array[a]
                            : (at < orig_num_temps ? &fn->temporals.array[at].type : NULL);
                        if (at < orig_num_temps) {
                            temp_ptr_materialized[at] = true;
                            if (rb_type_contains_mut_borrow(ty, nct)) {
                                temp_escapes_mut[at] = true;
                            }
                        }
                    }
                    break;
                }
                case MIR_TY__STRUCT_INIT:
                    for (size_t f = 0; f < instr->info.struct_init.fields.len; f++) {
                        const MIR_temporal_id ft = instr->info.struct_init.fields.array[f].temp;
                        if (ft < orig_num_temps) {
                            temp_ptr_materialized[ft] = true;
                            if (rb_type_contains_mut_borrow(&fn->temporals.array[ft].type, nct)) {
                                temp_escapes_mut[ft] = true;
                            }
                        }
                    }
                    break;
                case MIR_TY__MAKE_ENUM:
                    for (size_t a = 0; a < instr->info.make_enum.args.len; a++) {
                        const MIR_temporal_id at = instr->info.make_enum.args.array[a];
                        if (at < orig_num_temps) {
                            temp_ptr_materialized[at] = true;
                            if (rb_type_contains_mut_borrow(&fn->temporals.array[at].type, nct)) {
                                temp_escapes_mut[at] = true;
                            }
                        }
                    }
                    break;
                case MIR_TY__MAKE_ARRAY:
                    for (size_t a = 0; a < instr->info.make_array.items.len; a++) {
                        const MIR_temporal_id it = instr->info.make_array.items.array[a];
                        if (it < orig_num_temps) {
                            temp_ptr_materialized[it] = true;
                            if (rb_type_contains_mut_borrow(&fn->temporals.array[it].type, nct)) {
                                temp_escapes_mut[it] = true;
                            }
                        }
                    }
                    break;
                case MIR_TY__RETURN:
                    if (instr->info.return_val.val < orig_num_temps) {
                        temp_ptr_materialized[instr->info.return_val.val] = true;
                    }
                    if (instr->info.return_val.val < orig_num_temps &&
                        rb_type_contains_mut_borrow(&instr->info.return_val.type, nct)) {
                        temp_escapes_mut[instr->info.return_val.val] = true;
                    }
                    break;
                case MIR_TY__SUBSLICE:
                    if (instr->info.subslice.base_ptr < orig_num_temps) {
                        temp_ptr_materialized[instr->info.subslice.base_ptr] = true;
                    }
                    if (instr->info.subslice.has_provenance_root &&
                        instr->info.subslice.provenance_root < orig_num_temps) {
                        temp_ptr_materialized[instr->info.subslice.provenance_root] = true;
                    }
                    break;
                default:
                    break;
            }
        }
    }

    bool* temp_move_consumed = calloc(orig_num_temps, sizeof(bool));
    if (!temp_move_consumed) abort();
    ctx->temp_move_consumed = temp_move_consumed;

    for (size_t b = 0; b < num_blocks; b++) {
        const MIR_block* blk = &fn->blocks.array[b];
        for (size_t i = 0; i < blk->instructions.len; i++) {
            rb_for_each_moved_operand(&blk->instructions.array[i], fn, nct, orig_num_temps,
                                      mark_move_consumed_cb, temp_move_consumed);
        }
    }
}
