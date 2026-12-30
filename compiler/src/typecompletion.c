#include "typecompletion.h"
#include "error.h"
#include "passes/parser/parser.h"
#include "typeresolve/type_resolve.h"
#include "utils/cmp.h"
#include "utils/dev.h"
#include "utils/str.h"


void print_TC_typeid(const TC_typeid* restrict ty, const khash_t(sv_u64_map)* restrict identifier_map, const TC_TypeTable* restrict nct) {
    switch (ty->ty) {
        case TC_TY_Void: {
            printf("Void");
            break;
        }
        case TC_TY_Primitive: {
            const SV k = TC_Primitive_TY_to_SV(ty->info.primitive);
            printf(SV_format, SV_v_args(k));
            break;
        }
        case TC_TY_Struct: {
            const SV name = nct->structs.array[ty->info.type_id].name.span.sv; // SV_from_identifiermap_lookup(identifier_map, nct->structs.array[ty->info.type_id].name);
            printf(SV_format"{%u}", SV_v_args(name), ty->info.type_id);
            break;
        }
        case TC_TY_Enum: {
            const SV name = nct->enums.array[ty->info.type_id].name.span.sv; // SV_from_identifiermap_lookup(identifier_map, nct->enums.array[ty->info.type_id].name);
            printf(SV_format"{%u}", SV_v_args(name), ty->info.type_id);
            break;
        }
        case TC_TY_Ref: {
            printf("Ref<");
            print_TC_typeid(ty->info.contained, identifier_map, nct);
            putc('>', stdout);
            break;
        }
        case TC_TY_MutRef: {
            printf("MutRef<");
            print_TC_typeid(ty->info.contained, identifier_map, nct);
            putc('>', stdout);
            break;
        }
        case TC_TY_Array: {
            printf("Array<");
            print_TC_typeid(ty->info.t_array.contained, identifier_map, nct);
            printf(", %u>", ty->info.t_array.array_size);
            break;
        }
        case TC_TY_List: {
            printf("List<");
            print_TC_typeid(ty->info.contained, identifier_map, nct);
            putc('>', stdout);
            break;
        }
        case TC_TY_Box: {
            printf("Box<");
            print_TC_typeid(ty->info.contained, identifier_map, nct);
            putc('>', stdout);
            break;
        }
        case TC_TY_Slice: {
            printf("Slice<");
            print_TC_typeid(ty->info.contained, identifier_map, nct);
            putc('>', stdout);
            break;
        }
        case TC_TY_MutSlice: {
            printf("MutSlice<");
            print_TC_typeid(ty->info.contained, identifier_map, nct);
            putc('>', stdout);
            break;
        }
        case TC_TY_External_Type: {
            printf("ExternalType{"SV_format"}", SV_v_args(ty->info.external_type.span.sv));
            break;
        }
    }
}


SV format_TC_typeid_inner(SV buffer, const TC_typeid* restrict ty, const khash_t(sv_u64_map)* restrict identifier_map, const TC_TypeTable* restrict nct);

SV format_TC_typeid(const TC_typeid* restrict ty, const khash_t(sv_u64_map)* restrict identifier_map, const TC_TypeTable* restrict nct) {
    const size_t MAX_SIZE = 1024;
    char* buff = malloc(sizeof(char)*MAX_SIZE);
    const SV buffer = (SV) {.start = buff, .len = MAX_SIZE };
    const SV ret = format_TC_typeid_inner(buffer, ty, identifier_map, nct);
    char* new_buff = realloc(buff, ret.start - buffer.start);
    return (SV) { .start = new_buff, .len = ret.start - buffer.start};
}

#define MAKE_SV_LIT(X) (SV){.start=X, .len=sizeof(X)-1}

SV format_TC_typeid_inner(const SV buffer, const TC_typeid* restrict ty, const khash_t(sv_u64_map)* restrict identifier_map, const TC_TypeTable* restrict nct) {
    switch (ty->ty) {
        case TC_TY_Void: {
            return append_and_advance_buff(&buffer, MAKE_SV_LIT("Void"));
            break;
        }
        case TC_TY_Primitive: {
            const SV k = TC_Primitive_TY_to_SV(ty->info.primitive);
            return append_and_advance_buff(&buffer, k);
        }
        case TC_TY_Struct: {
            if (nct->structs.array[ty->info.type_id].from_generic) {
                const TC_materialized_generic_index_record tr = nct->materialized_generics.array[nct->structs.array[ty->info.type_id].generic_cache_index];
                SV nx = buffer;
                nx = append_and_advance_buff(&nx, tr.name.span.sv);
                nx = append_and_advance_buff(&nx, MAKE_SV_LIT("<"));
                for (size_t n = 0; n < tr.args.contained_len; n++) {
                    nx = append_and_advance_buff(&nx, format_TC_typeid(&tr.args.contained[n], identifier_map, nct));
                    if (n + 1 != tr.args.contained_len) {
                        nx = append_and_advance_buff(&nx, MAKE_SV_LIT(", "));
                    }
                }
                nx = append_and_advance_buff(&nx, MAKE_SV_LIT(">"));
                return nx;
            } else {
                const SV name = nct->structs.array[ty->info.type_id].name.span.sv;
                return append_and_advance_buff(&buffer, name);
            }
        }
        case TC_TY_Enum: {

            if (nct->enums.array[ty->info.type_id].from_generic) {
                const TC_materialized_generic_index_record tr = nct->materialized_generics.array[nct->enums.array[ty->info.type_id].generic_cache_index];
                SV nx = buffer;
                nx = append_and_advance_buff(&nx, tr.name.span.sv);
                nx = append_and_advance_buff(&nx, MAKE_SV_LIT("<"));
                for (size_t n = 0; n < tr.args.contained_len; n++) {
                    nx = append_and_advance_buff(&nx, format_TC_typeid(&tr.args.contained[n], identifier_map, nct));
                    if (n + 1 != tr.args.contained_len) {
                        nx = append_and_advance_buff(&nx, MAKE_SV_LIT(", "));
                    }
                }
                nx = append_and_advance_buff(&nx, MAKE_SV_LIT(">"));
                return nx;
            } else {
                const SV name = nct->enums.array[ty->info.type_id].name.span.sv;
                return append_and_advance_buff(&buffer, name);
            }
        }
        case TC_TY_Ref: {
            // printf("Ref<");
            const SV b1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("Ref<"));
            const SV b2 = format_TC_typeid_inner(b1, ty->info.contained, identifier_map, nct);
            const SV b3 = append_and_advance_buff(&b2, MAKE_SV_LIT(">"));
            // putc('>', stdout);
            // break;
            return b3;
        }
        case TC_TY_MutRef: {
            const SV b1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("MutRef<"));
            const SV b2 = format_TC_typeid_inner(b1, ty->info.contained, identifier_map, nct);
            const SV b3 = append_and_advance_buff(&b2, MAKE_SV_LIT(">"));
            return b3;
        }
        case TC_TY_Array: {
            // printf("Array<");
            const SV b1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("Array<"));
            const SV b2 = format_TC_typeid_inner(b1, ty->info.t_array.contained, identifier_map, nct);
            const int len = snprintf((char*)b2.start, b2.len, ", %u>", ty->info.t_array.array_size);
            // printf(", %u>", ty->info.t_array.array_size);
            const SV b3 = (SV){.start = b2.start + len, .len = b2.len - len };;
            // break;
            return b3;
        }
        case TC_TY_List: {
            // printf("List<");
            const SV b1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("List<"));
            const SV b2 = format_TC_typeid_inner(b1, ty->info.contained, identifier_map, nct);
            const SV b3 = append_and_advance_buff(&b2, MAKE_SV_LIT(">"));
            // putc('>', stdout);
            // break;
            return b3;
        }
        case TC_TY_Box: {
            // printf("Box<");
            const SV b1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("Box<"));
            const SV b2 = format_TC_typeid_inner(b1, ty->info.contained, identifier_map, nct);
            // putc('>', stdout);
            const SV b3 = append_and_advance_buff(&b2, MAKE_SV_LIT(">"));
            // break;
            return b3;
        }
        case TC_TY_Slice: {
            // printf("Slice<");
            const SV b1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("Slice<"));
            const SV b2 = format_TC_typeid_inner(b1, ty->info.contained, identifier_map, nct);
            // putc('>', stdout);
            const SV b3 = append_and_advance_buff(&b2, MAKE_SV_LIT(">"));
            // break;
            return b3;
        }
        case TC_TY_MutSlice: {
            const SV b1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("MutSlice<"));
            const SV b2 = format_TC_typeid_inner(b1, ty->info.contained, identifier_map, nct);
            const SV b3 = append_and_advance_buff(&b2, MAKE_SV_LIT(">"));
            return b3;
        }
        case TC_TY_External_Type: {
            const SV b1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("ExternalType{"));
            const SV b2 = append_and_advance_buff(&b1, ty->info.external_type.span.sv);
            const SV b3 = append_and_advance_buff(&b2, MAKE_SV_LIT("}"));
            // printf("ExternalType{"SV_format"}", SV_v_args(ty->info.external_type.span.sv));
            // break;
            return b3;
        }
    }
    UNREACHABLE()
}



/// returns false on fail
bool TC_Primitive_TY_from_u32(const uint32_t num, TC_Primitive_TY* restrict out) {
    if (num >= 1 && num <= 11) {
        *out = (TC_Primitive_TY)num;
        return true;
    }
    return false;
}

/// returns false on fail
bool TC_Primitive_TY_from_SV(const SV* sv, TC_Primitive_TY* restrict out) {
    if (Token_cmp(sv, "Int8")) {
        *out = TC_Primitive__Int8;
        return true;
    }
    if (Token_cmp(sv, "Int16")) {
        *out = TC_Primitive__Int16;
        return true;
    }
    if (Token_cmp(sv, "Int32")) {
        *out = TC_Primitive__Int32;
        return true;
    }
    if (Token_cmp(sv, "Int64")) {
        *out = TC_Primitive__Int64;
        return true;
    }
    if (Token_cmp(sv, "Uint8")) {
        *out = TC_Primitive__Uint8;
        return true;
    }
    if (Token_cmp(sv, "Uint16")) {
        *out = TC_Primitive__Uint16;
        return true;
    }
    if (Token_cmp(sv, "Uint32")) {
        *out = TC_Primitive__Uint32;
        return true;
    }
    if (Token_cmp(sv, "Uint64")) {
        *out = TC_Primitive__Uint64;
        return true;
    }
    if (Token_cmp(sv, "Float32")) {
        *out = TC_Primitive__Float32;
        return true;
    }
    if (Token_cmp(sv, "Float64")) {
        *out = TC_Primitive__Float64;
        return true;
    }
    if (Token_cmp(sv, "Char")) {
        *out = TC_Primitive__Char;
        return true;
    }
    if (Token_cmp(sv, "Bool")) {
        *out = TC_Primitive__Bool;
        return true;
    }
    return false;
}

uint32_t TC_Primitive_TY_size(const TC_Primitive_TY pt) {
    switch (pt) {
        case TC_Primitive__Bool:
        case TC_Primitive__Char:
        case TC_Primitive__Int8:
        case TC_Primitive__Uint8: {
            return 1;
        }
        case TC_Primitive__Int16:
        case TC_Primitive__Uint16: {
            return 2;
        }
        case TC_Primitive__Int32:
        case TC_Primitive__Uint32: {
            return 4;
        }
        case TC_Primitive__Int64:
        case TC_Primitive__Uint64: {
            return 8;
        }
        case TC_Primitive__Float32: {
            return 4;
        }
        case TC_Primitive__Float64: {
            return 8;
        }
        // case TC_Primitive__Number:
        // case TC_Primitive__FloatNumber: {
        //     INTERNAL_ERROR()
        // }
    }
    UNREACHABLE()
}

uint32_t TC_Primitive_TY_to_u32(const TC_Primitive_TY pt) {
    return (uint32_t)pt;
}

SV TC_Primitive_TY_to_SV(const TC_Primitive_TY pt) {
    switch (pt) {
        case TC_Primitive__Int8: {
            return SV_from_str_len("Int8", 4);
        }
        case TC_Primitive__Int16: {
            return SV_from_str_len("Int16", 5);
        }
        case TC_Primitive__Int32: {
            return SV_from_str_len("Int32", 5);
        }
        case TC_Primitive__Int64: {
            return SV_from_str_len("Int64", 5);
        }
        case TC_Primitive__Uint8: {
            return SV_from_str_len("Uint8", 5);
        }
        case TC_Primitive__Uint16: {
            return SV_from_str_len("Uint16", 6);
        }
        case TC_Primitive__Uint32: {
            return SV_from_str_len("Uint32", 6);
        }
        case TC_Primitive__Uint64: {
            return SV_from_str_len("Uint64", 6);
        }
        case TC_Primitive__Float32: {
            return SV_from_str_len("Float32", 7);
        }
        case TC_Primitive__Float64: {
            return SV_from_str_len("Float64", 7);
        }
        case TC_Primitive__Char: {
            return SV_from_str_len("Char", 4);
        }
        // case TC_Primitive__Number: {
        //     return SV_from_str_len("Number", 6);
        // }
        // case TC_Primitive__FloatNumber: {
        //     return SV_from_str_len("FloatNumber", 11);
        // }
        case TC_Primitive__Bool: {
            return SV_from_str_len("Bool", 4);
        }
    }
    UNREACHABLE()
}




/// returns TRUE if EQUAL
bool CMP_TC_typeid(const TC_typeid* restrict a, const TC_typeid* restrict b) {
    if (a->ty != b->ty) return false;
    switch (a->ty) {
        case TC_TY_Void: {
            return true;
        }
        case TC_TY_Primitive: {
            return a->info.primitive == b->info.primitive;
        }
        case TC_TY_Struct:
        case TC_TY_Enum: {
            return a->info.type_id == b->info.type_id;
        }
        case TC_TY_Ref:
        case TC_TY_MutRef:
        case TC_TY_List:
        case TC_TY_Slice:
        case TC_TY_MutSlice:
        case TC_TY_Box: {
            return CMP_TC_typeid(a->info.contained, b->info.contained);
        }
        case TC_TY_Array: {
            return a->info.t_array.array_size == b->info.t_array.array_size && CMP_TC_typeid(a->info.t_array.contained, b->info.t_array.contained);
        }
        case TC_TY_External_Type: {
            return a->info.external_type.identifier == b->info.external_type.identifier;
        }
    }
    UNREACHABLE();
}


/// returns TRUE if a is equal b
/// warning: is a syntactic comparison (does not resolve module paths)
bool CMP_IR_typeuse(const IR_typeuse* restrict a, const IR_typeuse* restrict b) {
    if (a->tt_ty != b->tt_ty) return false;
    switch (a->tt_ty) {
        case IR_TY_Primitive: {
            return a->info.primitive == b->info.primitive;
        }
        case IR_TY_Named: {
            if (a->info.named.path.len != b->info.named.path.len) return false;
            for (size_t n = 0; n < a->info.named.path.len; n++) {
                if (a->info.named.path.array[n].identifier != b->info.named.path.array[n].identifier) return false;
            }
            return true;
        }
        case IR_TY_Ref:
        case IR_TY_MutRef: {
            return CMP_IR_typeuse(a->info.ref.contained, b->info.ref.contained);
        }
        case IR_TY_Box: {
            return CMP_IR_typeuse(a->info.box.contained, b->info.box.contained);
        }
        case IR_TY_Array: {
            if (a->info.array.array_const_size != b->info.array.array_const_size) return false;
            return CMP_IR_typeuse(a->info.array.contained, b->info.array.contained);
        }
        case IR_TY_Slice:
        case IR_TY_MutSlice: {
            return CMP_IR_typeuse(a->info.slice.contained, b->info.slice.contained);
        }
        case IR_TY_List: {
            return CMP_IR_typeuse(a->info.list.contained, b->info.list.contained);
        }
        case IR_TY_Generic: {
            if (a->info.generic.path.len != b->info.generic.path.len) return false;
            for (size_t n = 0; n < a->info.generic.path.len; n++) {
                if (a->info.generic.path.array[n].identifier != b->info.generic.path.array[n].identifier) return false;
            }

            if (a->info.generic.contained_len != b->info.generic.contained_len) return false;

            for (size_t n = 0; n < a->info.generic.contained_len; n++) {
                if (!CMP_IR_typeuse(&a->info.generic.contained[n], &b->info.generic.contained[n])) return false;
            }
            return true;
        }
        case IR_TY_Void: {
            return true;
        }
    }
    UNREACHABLE();
}

IR_typeuse substitute_typeuse(
    const IR_typeuse* restrict input,
    const SpannedIdentifier_LIST* restrict generic_args,
    const IR_typeuse* restrict args
) {
    switch (input->tt_ty) {
        case IR_TY_Void:
        case IR_TY_Primitive: {
            return *input;
        }
        case IR_TY_Named: {
            if (input->info.named.path.len == 1) {
                for (size_t g = 0; g < generic_args->len; g++) {
                    if (input->info.named.path.array[0].identifier == generic_args->array[g].identifier) {
                        return args[g];
                    }
                }
            }

            return *input;
        }
        case IR_TY_Ref:
        case IR_TY_MutRef: {
            IR_typeuse* new_contained = malloc(sizeof(IR_typeuse));
            *new_contained = substitute_typeuse(input->info.ref.contained, generic_args, args);
            return (IR_typeuse) {
                .tt_ty = input->tt_ty,
                .info.ref = {
                    .contained = new_contained,
                    .name = input->info.ref.name
                }
            };
        }
        case IR_TY_Box: {
            IR_typeuse* new_contained = malloc(sizeof(IR_typeuse));
            *new_contained = substitute_typeuse(input->info.box.contained, generic_args, args);
            return (IR_typeuse) {
                .tt_ty = input->tt_ty,
                .info.box = {
                    .contained = new_contained,
                    .name = input->info.box.name
                }
            };
        }
        case IR_TY_Array: {
            IR_typeuse* new_contained = malloc(sizeof(IR_typeuse));
            *new_contained = substitute_typeuse(input->info.array.contained, generic_args, args);
            return (IR_typeuse) {
                .tt_ty = input->tt_ty,
                .info.array = {
                    .contained = new_contained,
                    .name = input->info.array.name,
                    .array_const_size = input->info.array.array_const_size
                }
            };
        }
        case IR_TY_Slice:
        case IR_TY_MutSlice: {
            IR_typeuse* new_contained = malloc(sizeof(IR_typeuse));
            *new_contained = substitute_typeuse(input->info.slice.contained, generic_args, args);
            return (IR_typeuse) {
                .tt_ty = input->tt_ty,
                .info.slice = {
                    .contained = new_contained,
                    .name = input->info.slice.name
                }
            };
        }
        case IR_TY_List: {
            IR_typeuse* new_contained = malloc(sizeof(IR_typeuse));
            *new_contained = substitute_typeuse(input->info.list.contained, generic_args, args);
            return (IR_typeuse) {
                .tt_ty = input->tt_ty,
                .info.list = {
                    .contained = new_contained,
                    .name = input->info.list.name
                }
            };
        }
        case IR_TY_Generic: {

            IR_typeuse* new_contained = malloc(sizeof(IR_typeuse)*input->info.generic.contained_len);
            for(size_t n=0; n<input->info.generic.contained_len; n++) {
                new_contained[n] = substitute_typeuse(&input->info.generic.contained[n], generic_args, args);
            }

            return (IR_typeuse) {
                .tt_ty = IR_TY_Generic,
                .info.generic = {
                    .path = input->info.generic.path,
                    .contained = new_contained,
                    .contained_len = input->info.generic.contained_len
                }
            };
        }
    }
    UNREACHABLE()
}

void print_dependency(
    FILE* out,
    const TC_layout_dependency* dep,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const TC_TypeTable* restrict nct
) {
    switch (dep->dependency_kind) {
        case TC_LAYOUT_DEP_STRUCT_FIELD: {
            const SV type_s = format_TC_typeid(dep->dependency_info.struct_field.field_type, identifier_map, nct);
            fprintf(
                out,
                "field `"SV_format"`: "SV_format"",
                SV_v_args(dep->dependency_info.struct_field.field_name.span.sv),
                SV_v_args(type_s)
            );
            break;
        }
        case TC_LAYOUT_DEP_ENUM_VARIANT: {
            const SV type_s = format_TC_typeid(dep->dependency_info.enum_variant.value_type, identifier_map, nct);
            fprintf(
                out,
                "variant `"SV_format"`: "SV_format"",
                SV_v_args(dep->dependency_info.enum_variant.variant_name.span.sv),
                SV_v_args(type_s)
            );
            break;
        }
        case TC_LAYOUT_DEP_ARRAY_TYPE:
            fprintf(out, "array type");
            break;
    }
}

[[noreturn]] void cycle_error(
    const TC_layout_dependency_LIST* restrict in_progress,
    const size_t in_progress_start,
    const TC_typeid* repeated_type,
    const SourceInfo* restrict source_info,
    const TC_TypeTable* restrict nct,
    const khash_t(sv_u64_map)* restrict identifier_map
) {

    const SV msg = SV_from_str("infinitely sized type");
    SV t_name;
    switch (repeated_type->ty) {
        case TC_TY_Void:
        case TC_TY_Primitive: {
            INTERNAL_ERROR()
            break;
        }
        case TC_TY_Struct: {
            t_name = nct->structs.array[repeated_type->info.type_id].name.span.sv;
            break;
        }
        case TC_TY_Enum: {
            t_name = nct->enums.array[repeated_type->info.type_id].name.span.sv;
            break;
        }
        case TC_TY_Ref:
        case TC_TY_MutRef:
        case TC_TY_Array:
        case TC_TY_List:
        case TC_TY_Box:
        case TC_TY_Slice:
        case TC_TY_MutSlice:
        case TC_TY_External_Type: {
            INTERNAL_ERROR()
            break;
        }
    }
    syntax_error(&source_info->source, &source_info->source_filename, &t_name, &msg);
    fprintf(stderr, " = cycle\n");


    putc(' ', stderr);
    putc(' ', stderr);
    fprintf(stderr, "└── "SV_format"", SV_v_args(format_TC_typeid(repeated_type, identifier_map, nct)));
    putc('\n', stderr);


    for (size_t n = in_progress_start; n < in_progress->len; n++) {
        const size_t level = n - in_progress_start + 1;
        for (size_t i = 0; i < (level*4 + 2); i++) {
            putc(' ', stderr);
        }
        fprintf(stderr, "└── ");
        print_dependency(stderr, &in_progress->array[n], identifier_map, nct);
        putc('\n', stderr);
    }

    const SV hint = SV_from_str("use Box<T> to introduce indirection");
    hint_standalone(&hint);
    exit(1);
}


SizeAlign calc_type_size(
    const TC_typeid* restrict type,
    const TC_TypeTable* restrict nct,

   TC_layout_dependency_LIST* restrict in_progress,

    const TargetInfo* restrict target_info,
    const SourceInfo* restrict source_info,
    const khash_t(sv_u64_map)* restrict identifier_map
) {
    switch (type->ty) {
        case TC_TY_Void: {
            INTERNAL_ERROR("void type does not have size or align")
        }
        case TC_TY_External_Type: {
            const SV msg = SV_from_str("external type has unknown size and therefore cannot be used alone, use it with for example Ref<T>");
            syntax_error(&source_info->source, &source_info->source_filename, &type->info.external_type.span.sv, &msg);
            exit(1);
        }
        case TC_TY_Primitive: {
            return (SizeAlign) { TC_Primitive_TY_size(type->info.primitive), TC_Primitive_TY_size(type->info.primitive)};
        }
        case TC_TY_Slice:
        case TC_TY_MutSlice: {
            return (SizeAlign) { target_info->ptr_size + 4, target_info->ptr_size }; // { ptr; len; }
        }
        case TC_TY_Array: {
            TC_layout_dependency_LIST_push(in_progress, (TC_layout_dependency) {
                type,
                TC_LAYOUT_DEP_ARRAY_TYPE,
                .dependency_info.array_type = {},
            });

            const SizeAlign inner = calc_type_size(type->info.t_array.contained, nct, in_progress, target_info, source_info, identifier_map);

            in_progress->len--;

            return (SizeAlign) {
                type->info.t_array.array_size * inner.size,
                inner.align
            };
        }
        case TC_TY_List: {
            return (SizeAlign) {target_info->ptr_size + 4 + 4, target_info->ptr_size }; // { ptr; len; cap; }
        }
        case TC_TY_Ref:
        case TC_TY_MutRef:
        case TC_TY_Box: {
            return (SizeAlign) {target_info->ptr_size, target_info->ptr_size };
        }
        case TC_TY_Struct: {
            TC_structdef* item = &nct->structs.array[type->info.type_id];

            // already calculated
            if (item->layout.align != 0) {
                return (SizeAlign) { item->layout.size, item->layout.align };
            }

            for (size_t n = 0; n < in_progress->len; n++) {
                if (in_progress->array[n].origin_type->ty == TC_TY_Struct && in_progress->array[n].origin_type->info.type_id == type->info.type_id) {
                    // INTERNAL_ERROR("cycle_struct | todo: error here");
                    cycle_error(
                        in_progress,
                        n,
                        type,
                        source_info,
                        nct,
                        identifier_map
                    );
                }
            }

            // for (size_t n=0; n < in_progress_structs->len; n++) {
            //     if (in_progress_structs->array[n] == type->info.type_id) { // cycle detected
            //         const SV msg = SV_from_str("owned cycles are forbidden, use Box<T> if you need to construct cycle in runtime");
            //         syntax_error(&source_info->source, &source_info->source_filename, &item->name.span.sv, &msg);
            //         exit(1);
            //     }
            // }

            // calc
            // size_t_LIST_push(in_progress_structs, type->info.type_id); // mark as in_progress

            // const size_t this_in_progress_nth = in_progress_structs->len-1;

            uint32_t* field_offsets = item->fields.len == 0 ? NULL : malloc(sizeof(uint32_t)*item->fields.len);


            uint32_t offset = 0;
            uint32_t max_align = 1;

            for (uint32_t i = 0; i < item->fields.len; i++) {
                const TC_typeid* ft = &item->fields.array[i].type;

                TC_layout_dependency_LIST_push(in_progress, (TC_layout_dependency) {
                    type,
                    TC_LAYOUT_DEP_STRUCT_FIELD,
                    .dependency_info.struct_field = {
                        .field_name = item->fields.array[i].name,
                        .field_type = &item->fields.array[i].type
                    }
                });

                const SizeAlign sa = calc_type_size(ft, nct, in_progress, target_info, source_info, identifier_map);

                in_progress->len--;

                const uint32_t fa = sa.align;
                const uint32_t fs = sa.size;

                offset = (offset + fa - 1) & ~(fa - 1); // align up
                field_offsets[i] = offset;
                offset += fs;
                if (fa > max_align) max_align = fa;
            }

            const TC_struct_layout sl = (TC_struct_layout) {
                (offset + max_align - 1) & ~(max_align - 1), // tail padding,
                max_align,
                field_offsets
            };
            item->layout = sl; // write to the struct

            // done
            // in_progress_structs->array[this_in_progress_nth] = SIZE_MAX;

            return (SizeAlign){ item->layout.size, item->layout.align };
        }
        case TC_TY_Enum: {
            TC_enumdef* item = &nct->enums.array[type->info.type_id];

            if (item->size != 0) {
                return (SizeAlign){ item->size, item->align };
            }

            if (item->has_backing_type) {
                const uint32_t sz = TC_Primitive_TY_size(item->backing_type);
                item->size = sz;
                item->align = sz;
                item->discriminant_size = sz;
                return (SizeAlign){ sz, sz };
            }

            for (size_t n = 0; n < in_progress->len; n++) {
                if (in_progress->array[n].origin_type->ty == TC_TY_Enum && in_progress->array[n].origin_type->info.type_id == type->info.type_id) {
                    // INTERNAL_ERROR("cycle_enum | todo: error here");
                    cycle_error(
                        in_progress,
                        n,
                        type,
                        source_info,
                        nct,
                        identifier_map
                    );
                }
            }

            // for (size_t n = 0; n < in_progress_enums->len; n++) {
            //     if (in_progress_enums->array[n] == type->info.type_id) {
            //         const SV msg = SV_from_str("owned cycles are forbidden, use Box<T> if you need to construct cycle in runtime");
            //         syntax_error(&source_info->source, &source_info->source_filename, &item->name.span.sv, &msg);
            //         exit(1);
            //     }
            // }

            // size_t_LIST_push(in_progress_enums, type->info.type_id);
            // const size_t this_in_progress_nth = in_progress_enums->len - 1;

            // discriminant is a primitive integer, align == size
            size_t disc_size;
            if      (item->variants.len <= 0xFF)       disc_size = 1;
            else if (item->variants.len <= 0xFFFF)     disc_size = 2;
            else if (item->variants.len <= 0xFFFFFFFF) disc_size = 4;
            else                                        disc_size = 8;

            size_t max_payload_size  = 0;
            size_t max_payload_align = 1;

            for (size_t v = 0; v < item->variants.len; v++) {
                const TC_enumdef_variant* variant = &item->variants.array[v];

                size_t payload_size  = 0;
                size_t variant_align = 1;

                for (size_t f = 0; f < variant->values_len; f++) {

                    TC_layout_dependency_LIST_push(in_progress, (TC_layout_dependency) {
                        type,
                        TC_LAYOUT_DEP_ENUM_VARIANT,
                        .dependency_info.enum_variant = {
                            .variant_name = variant->name,
                            .value_type = &variant->values[f],
                        }
                    });

                    const SizeAlign sa = calc_type_size(
                        &variant->values[f],
                        nct,
                        in_progress,
                        target_info, source_info,
                        identifier_map
                    );


                    in_progress->len--;


                    payload_size = (payload_size + sa.align - 1) & ~(sa.align - 1);
                    payload_size += sa.size;
                    if (sa.align > variant_align) variant_align = sa.align;
                }

                // round variant payload up to its own alignment
                payload_size = (payload_size + variant_align - 1) & ~(variant_align - 1);

                if (payload_size  > max_payload_size)  max_payload_size  = payload_size;
                if (variant_align > max_payload_align) max_payload_align = variant_align;
            }

            const size_t total_align   = disc_size > max_payload_align ? disc_size : max_payload_align;
            const size_t payload_start = (disc_size + max_payload_align - 1) & ~(max_payload_align - 1);
            const size_t raw_size      = payload_start + max_payload_size;
            const size_t total_size    = (raw_size + total_align - 1) & ~(total_align - 1);

            item->size  = total_size;
            item->align = total_align;
            item->discriminant_size = disc_size;

            // in_progress_enums->array[this_in_progress_nth] = SIZE_MAX;

            return (SizeAlign){ total_size, total_align };
        }
    }
    UNREACHABLE()
}


static const CompilationModule* tc_find_module_by_id(const CompilationModule_LIST* restrict modules, const ModulePathId id) {
    for (size_t i = 0; i < modules->len; i++) {
        if (modules->array[i].id == id) {
            return &modules->array[i];
        }
    }
    return NULL;
}

TC_type_attrs lower_type_attributes(
    const IR_attribute_LIST* restrict attrs,
    const SourceInfo* restrict source_info
) {
    TC_type_attrs out = { .flags = TC_TYPE_ATTR_NONE };
    for (size_t i = 0; i < attrs->len; i++) {
        const IR_attribute attr = attrs->array[i];
        if (SV_pv_cmp_eq(&attr.name.span.sv, "discard", sizeof("discard") - 1)) {
            if (out.flags & TC_TYPE_ATTR_DISCARD) {
                const SV msg = SV_from_str("duplicate attribute 'discard'");
                syntax_error(&source_info->source, &source_info->source_filename, &attr.span.sv, &msg);
                exit(1);
            }
            if (out.flags & TC_TYPE_ATTR_MUST_USE) {
                const SV msg = SV_from_str("attributes '@discard' and '@must_use' cannot be combined");
                syntax_error(&source_info->source, &source_info->source_filename, &attr.span.sv, &msg);
                exit(1);
            }
            out.flags |= TC_TYPE_ATTR_DISCARD;
        } else if (SV_pv_cmp_eq(&attr.name.span.sv, "must_use", sizeof("must_use") - 1)) {
            if (out.flags & TC_TYPE_ATTR_MUST_USE) {
                const SV msg = SV_from_str("duplicate attribute 'must_use'");
                syntax_error(&source_info->source, &source_info->source_filename, &attr.span.sv, &msg);
                exit(1);
            }
            if (out.flags & TC_TYPE_ATTR_DISCARD) {
                const SV msg = SV_from_str("attributes '@discard' and '@must_use' cannot be combined");
                syntax_error(&source_info->source, &source_info->source_filename, &attr.span.sv, &msg);
                exit(1);
            }
            out.flags |= TC_TYPE_ATTR_MUST_USE;
        } else {
            const SV msg = SV_from_str("unknown type attribute");
            syntax_error(&source_info->source, &source_info->source_filename, &attr.span.sv, &msg);
            exit(1);
        }
    }
    return out;
}

TC_TypeTable close_type_table(
    const CompilationModule_LIST* restrict modules,
    const khash_t(sv_u64_map)* restrict identifier_map,
    const TargetInfo* restrict target_info
) {
    TC_structdef_LIST out_structs = TC_structdef_LIST_new();
    TC_enumdef_LIST out_enums = TC_enumdef_LIST_new();
    TC_materialized_generic_index_record_LIST materialized_generics = TC_materialized_generic_index_record_LIST_new();
    IR_generic_structdef_LIST generic_structs = IR_generic_structdef_LIST_new();
    IR_generic_enumdef_LIST generic_enums = IR_generic_enumdef_LIST_new();
    IR_generic_function_LIST generic_functions = IR_generic_function_LIST_new();
    IR_func_LIST functions = IR_func_LIST_new();
    ModuleSpannedIdentifier_LIST external_types = ModuleSpannedIdentifier_LIST_new();

    for (size_t m = 0; m < modules->len; m++) {
        const CompilationModule* mod = &modules->array[m];
        if (!mod->parsed) {
            continue;
        }
        const IR_incomplete_TypeTable* table = &mod->parser.type_table;
        const SourceInfo* mod_source_info = &mod->source_info;

        for (size_t n = 0; n < table->enums.len; n++) {
            const IR_enumdef ed = table->enums.array[n];
            for (size_t k = 0; k < n; k++) {
                if (table->enums.array[k].name.identifier == ed.name.identifier) {
                    const SV msg = SV_from_str("type name collision");
                    syntax_error(&mod_source_info->source, &mod_source_info->source_filename, &ed.name.span.sv, &msg);
                    exit(1);
                }
            }
            TC_enumdef_LIST_push(&out_enums, (TC_enumdef){
                .name = (ModuleSpannedIdentifier){
                    .identifier = ed.name.identifier,
                    .span = ed.name.span,
                    .module_id = mod->id,
                },
                .variants = TC_enumdef_variant_LIST_new_with_capacity(ed.variants.len),
                .size = 0,
                .discriminant_size = 0,
                .align = 0,
                .from_generic = false,
                .generic_cache_index = 0,
                .attrs = lower_type_attributes(&ed.attrs, mod_source_info),
                .has_backing_type = ed.has_backing_type,
                .backing_type = 0,
            });
        }

        for (size_t n = 0; n < table->structs.len; n++) {
            const IR_structdef sd = table->structs.array[n];
            for (size_t k = 0; k < table->enums.len; k++) {
                if (table->enums.array[k].name.identifier == sd.name.identifier) {
                    const SV msg = SV_from_str("type name collision");
                    syntax_error(&mod_source_info->source, &mod_source_info->source_filename, &sd.name.span.sv, &msg);
                    exit(1);
                }
            }
            for (size_t k = 0; k < n; k++) {
                if (table->structs.array[k].name.identifier == sd.name.identifier) {
                    const SV msg = SV_from_str("type name collision");
                    syntax_error(&mod_source_info->source, &mod_source_info->source_filename, &sd.name.span.sv, &msg);
                    exit(1);
                }
            }
            TC_structdef_LIST_push(&out_structs, (TC_structdef){
                .name = (ModuleSpannedIdentifier){
                    .identifier = sd.name.identifier,
                    .span = sd.name.span,
                    .module_id = mod->id,
                },
                .fields = TC_field_LIST_new_with_capacity(sd.fields.len),
                .layout = (TC_struct_layout){
                    0,
                    0,
                    NULL
                },
                .from_generic = false,
                .generic_cache_index = 0,
                .is_builtin = false,
                .attrs = lower_type_attributes(&sd.attrs, mod_source_info),
            });
        }

        for (size_t n = 0; n < table->generic_structs.len; n++) {
            IR_generic_structdef gs = table->generic_structs.array[n];
            (void)lower_type_attributes(&gs.attrs, mod_source_info);
            gs.name.module_id = mod->id;
            IR_generic_structdef_LIST_push(&generic_structs, gs);
        }

        for (size_t n = 0; n < table->generic_enums.len; n++) {
            IR_generic_enumdef ge = table->generic_enums.array[n];
            (void)lower_type_attributes(&ge.attrs, mod_source_info);
            ge.name.module_id = mod->id;
            IR_generic_enumdef_LIST_push(&generic_enums, ge);
        }

        for (size_t n = 0; n < mod->parser.generic_functions.len; n++) {
            IR_generic_function_LIST_push(&generic_functions, mod->parser.generic_functions.array[n]);
        }

        for (size_t n = 0; n < mod->parser.functions.len; n++) {
            IR_func_LIST_push(&functions, mod->parser.functions.array[n]);
        }

        for (size_t n = 0; n < table->extern_types.len; n++) {
            const SpannedIdentifier et = table->extern_types.array[n];
            ModuleSpannedIdentifier_LIST_push(&external_types, (ModuleSpannedIdentifier){
                .identifier = et.identifier,
                .span = et.span,
                .module_id = mod->id,
            });
        }
    }

    TC_TypeTable nct = (TC_TypeTable){
        .structs = out_structs,
        .enums = out_enums,
        .materialized_generics = materialized_generics,
        .generic_structs = generic_structs,
        .generic_enums = generic_enums,
        .generic_functions = generic_functions,
        .materialized_generic_functions = IR_materialized_generic_function_LIST_new(),
        .functions = functions,
        .concrete_functions_len = functions.len,
        .external_types = external_types,
    };

    size_t enum_offset = 0;
    size_t struct_offset = 0;

    for (size_t m = 0; m < modules->len; m++) {
        const CompilationModule* mod = &modules->array[m];
        if (!mod->parsed) {
            continue;
        }
        const IR_incomplete_TypeTable* table = &mod->parser.type_table;
        const SourceInfo* mod_source_info = &mod->source_info;

        for (size_t n = 0; n < table->enums.len; n++) {
            const IR_enumdef ed = table->enums.array[n];

            if (ed.has_backing_type) {
                const TC_typeid resolved_backing = resolve_tc_type_no_layout(
                    &ed.backing_type_use,
                    &nct,
                    target_info,
                    mod_source_info,
                    identifier_map,
                    mod->id,
                    modules
                );
                if (resolved_backing.ty != TC_TY_Primitive) {
                    const SV msg = SV_from_str("enum backing type must be a primitive type");
                    syntax_error(&mod_source_info->source, &mod_source_info->source_filename, &ed.name.span.sv, &msg);
                    exit(1);
                }
                const TC_Primitive_TY bt = resolved_backing.info.primitive;
                nct.enums.array[enum_offset + n].backing_type = bt;
                if (bt == TC_Primitive__Bool && ed.variants.len > 2) {
                    const SV msg = SV_from_str("Bool primitive enum cannot have more than 2 variants");
                    syntax_error(&mod_source_info->source, &mod_source_info->source_filename, &ed.name.span.sv, &msg);
                    exit(1);
                }
                if ((bt == TC_Primitive__Int8 || bt == TC_Primitive__Uint8 || bt == TC_Primitive__Char) && ed.variants.len > 256) {
                    const SV msg = SV_from_str("8-bit primitive enum cannot have more than 256 variants");
                    syntax_error(&mod_source_info->source, &mod_source_info->source_filename, &ed.name.span.sv, &msg);
                    exit(1);
                }
                if ((bt == TC_Primitive__Int16 || bt == TC_Primitive__Uint16) && ed.variants.len > 65536) {
                    const SV msg = SV_from_str("16-bit primitive enum cannot have more than 65536 variants");
                    syntax_error(&mod_source_info->source, &mod_source_info->source_filename, &ed.name.span.sv, &msg);
                    exit(1);
                }
            }

            int64_t prev_signed = 0;
            uint64_t prev_unsigned = 0;
            double prev_float = 0.0;

            for (size_t k = 0; k < ed.variants.len; k++) {
                const IR_enumdef_variant variant = ed.variants.array[k];

                for (size_t j = 0; j < k; j++) {
                    if (variant.name.identifier == ed.variants.array[j].name.identifier) {
                        const SV msg = SV_from_str("variant name must be unique");
                        syntax_error(&mod_source_info->source, &mod_source_info->source_filename, &variant.name.span.sv, &msg);
                        exit(1);
                    }
                }

                TC_typeid* new_values = NULL;
                if (variant.values_len > 0) {
                    new_values = malloc(sizeof(TC_typeid) * variant.values_len);
                    for (size_t j = 0; j < variant.values_len; j++) {
                        new_values[j] = resolve_tc_type_no_layout(
                            &variant.values[j],
                            &nct,
                            target_info,
                            mod_source_info,
                            identifier_map,
                            mod->id,
                            modules
                        );
                    }
                }

                TC_enumdef_variant tc_var = {
                    .name = variant.name,
                    .values = new_values,
                    .values_len = variant.values_len,
                };

                if (ed.has_backing_type) {
                    const TC_Primitive_TY bt = nct.enums.array[enum_offset + n].backing_type;
                    const SV* err_sv = variant.has_explicit_value ? &variant.value_span.sv : &variant.name.span.sv;

                    if (bt == TC_Primitive__Bool) {
                        int64_t val = 0;
                        if (variant.has_explicit_value) {
                            if (variant.literal_kind != IR_ENUM_LIT_BOOL && variant.literal_kind != IR_ENUM_LIT_INT) {
                                const SV msg = SV_from_str("invalid literal type for Bool primitive enum");
                                syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                exit(1);
                            }
                            if (variant.int_val != 0 && variant.int_val != 1) {
                                const SV msg = SV_from_str("enum variant value out of range for Bool");
                                syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                exit(1);
                            }
                            val = variant.int_val;
                        } else {
                            val = (k == 0) ? 0 : (prev_signed + 1);
                            if (val > 1) {
                                const SV msg = SV_from_str("enum variant value overflows Bool backing type");
                                syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                exit(1);
                            }
                        }
                        tc_var.backing_val.unsigned_val = (uint64_t)val;
                        prev_signed = val;
                    } else if (bt == TC_Primitive__Float32 || bt == TC_Primitive__Float64) {
                        double fval = 0.0;
                        if (variant.has_explicit_value) {
                            if (variant.literal_kind == IR_ENUM_LIT_FLOAT) {
                                fval = variant.float_val;
                            } else if (variant.literal_kind == IR_ENUM_LIT_INT) {
                                fval = (double)variant.int_val;
                            } else {
                                const SV msg = SV_from_str("invalid literal type for float primitive enum");
                                syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                exit(1);
                            }
                        } else {
                            fval = (k == 0) ? 0.0 : (prev_float + 1.0);
                        }
                        if (bt == TC_Primitive__Float32) {
                            fval = (double)(float)fval;
                        }
                        tc_var.backing_val.float_val = fval;
                        prev_float = fval;
                    } else if (bt == TC_Primitive__Int8 || bt == TC_Primitive__Int16 ||
                               bt == TC_Primitive__Int32 || bt == TC_Primitive__Int64) {
                        int64_t min_v = INT64_MIN, max_v = INT64_MAX;
                        if (bt == TC_Primitive__Int8) { min_v = INT8_MIN; max_v = INT8_MAX; }
                        else if (bt == TC_Primitive__Int16) { min_v = INT16_MIN; max_v = INT16_MAX; }
                        else if (bt == TC_Primitive__Int32) { min_v = INT32_MIN; max_v = INT32_MAX; }

                        int64_t ival = 0;
                        if (variant.has_explicit_value) {
                            if (variant.literal_kind != IR_ENUM_LIT_INT && variant.literal_kind != IR_ENUM_LIT_CHAR) {
                                const SV msg = SV_from_str("invalid literal type for integer primitive enum");
                                syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                exit(1);
                            }
                            ival = variant.int_val;
                            if (ival < min_v || ival > max_v) {
                                const SV msg = SV_from_str("enum variant value out of range for backing type");
                                syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                exit(1);
                            }
                        } else {
                            if (k == 0) {
                                ival = 0;
                            } else {
                                if (prev_signed == max_v) {
                                    const SV msg = SV_from_str("enum variant value overflows backing type");
                                    syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                    exit(1);
                                }
                                ival = prev_signed + 1;
                            }
                        }
                        tc_var.backing_val.signed_val = ival;
                        prev_signed = ival;
                    } else {
                        // Uint8, Uint16, Uint32, Uint64, Char
                        uint64_t max_u = UINT64_MAX;
                        if (bt == TC_Primitive__Uint8 || bt == TC_Primitive__Char) max_u = UINT8_MAX;
                        else if (bt == TC_Primitive__Uint16) max_u = UINT16_MAX;
                        else if (bt == TC_Primitive__Uint32) max_u = UINT32_MAX;

                        uint64_t uval = 0;
                        if (variant.has_explicit_value) {
                            if (variant.literal_kind != IR_ENUM_LIT_INT && variant.literal_kind != IR_ENUM_LIT_CHAR) {
                                const SV msg = SV_from_str("invalid literal type for unsigned/Char primitive enum");
                                syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                exit(1);
                            }
                            if (variant.int_val < 0) {
                                const SV msg = SV_from_str("negative value cannot be assigned to unsigned/Char primitive enum");
                                syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                exit(1);
                            }
                            uval = (uint64_t)variant.int_val;
                            if (uval > max_u) {
                                const SV msg = SV_from_str("enum variant value out of range for backing type");
                                syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                exit(1);
                            }
                        } else {
                            if (k == 0) {
                                uval = 0;
                            } else {
                                if (prev_unsigned == max_u) {
                                    const SV msg = SV_from_str("enum variant value overflows backing type");
                                    syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                                    exit(1);
                                }
                                uval = prev_unsigned + 1;
                            }
                        }
                        tc_var.backing_val.unsigned_val = uval;
                        prev_unsigned = uval;
                    }

                    for (size_t j = 0; j < k; j++) {
                        const TC_enumdef_variant* prev_var = &nct.enums.array[enum_offset + n].variants.array[j];
                        bool dup = false;
                        if (bt == TC_Primitive__Float32 || bt == TC_Primitive__Float64) {
                            dup = (prev_var->backing_val.float_val == tc_var.backing_val.float_val);
                        } else if (bt == TC_Primitive__Int8 || bt == TC_Primitive__Int16 ||
                                   bt == TC_Primitive__Int32 || bt == TC_Primitive__Int64) {
                            dup = (prev_var->backing_val.signed_val == tc_var.backing_val.signed_val);
                        } else {
                            dup = (prev_var->backing_val.unsigned_val == tc_var.backing_val.unsigned_val);
                        }
                        if (dup) {
                            const SV msg = SV_from_str("duplicate variant value in primitive enum");
                            syntax_error(&mod_source_info->source, &mod_source_info->source_filename, err_sv, &msg);
                            const SV hint_msg = SV_from_str("enum defined here");
                            hint_on_code(&mod_source_info->source, &mod_source_info->source_filename, &ed.name.span.sv, &hint_msg);
                            exit(1);
                        }
                    }
                }

                TC_enumdef_variant_LIST_push(&nct.enums.array[enum_offset + n].variants, tc_var);
            }
        }
        enum_offset += table->enums.len;

        for (size_t n = 0; n < table->structs.len; n++) {
            const IR_structdef sd = table->structs.array[n];

            for (size_t k = 0; k < sd.fields.len; k++) {
                const IR_field field = sd.fields.array[k];

                for (size_t j = 0; j < k; j++) {
                    if (field.name.identifier == sd.fields.array[j].name.identifier) {
                        const SV msg = SV_from_str("field name must be unique");
                        syntax_error(&mod_source_info->source, &mod_source_info->source_filename, &field.name.span.sv, &msg);
                        exit(1);
                    }
                }

                const TC_typeid new_type = resolve_tc_type_no_layout(
                    &field.type,
                    &nct,
                    target_info,
                    mod_source_info,
                    identifier_map,
                    mod->id,
                    modules
                );

                TC_structdef* out_sd = &nct.structs.array[struct_offset + n];
                TC_field_LIST_push(&out_sd->fields, (TC_field){
                    field.name,
                    new_type
                });
            }
        }
        struct_offset += table->structs.len;
    }

    TC_layout_dependency_LIST in_progress = TC_layout_dependency_LIST_new();

    for (size_t n = 0; n < nct.structs.len; n++) {
        const CompilationModule* owner_mod = tc_find_module_by_id(modules, nct.structs.array[n].name.module_id);
        const SourceInfo* owner_source_info = owner_mod != NULL ? &owner_mod->source_info : &modules->array[0].source_info;
        calc_type_size(&(TC_typeid){
            .ty = TC_TY_Struct,
            .info.type_id = n,
        }, &nct, &in_progress, target_info, owner_source_info, identifier_map);

        if (in_progress.len != 0) {
            INTERNAL_ERROR()
        }
    }

    for (size_t n = 0; n < nct.enums.len; n++) {
        const CompilationModule* owner_mod = tc_find_module_by_id(modules, nct.enums.array[n].name.module_id);
        const SourceInfo* owner_source_info = owner_mod != NULL ? &owner_mod->source_info : &modules->array[0].source_info;
        calc_type_size(&(TC_typeid){
            .ty = TC_TY_Enum,
            .info.type_id = n,
        }, &nct, &in_progress, target_info, owner_source_info, identifier_map);

        if (in_progress.len != 0) {
            INTERNAL_ERROR()
        }
    }

    TC_layout_dependency_LIST_free(&in_progress);

    return nct;
}


