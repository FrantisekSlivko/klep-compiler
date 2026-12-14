#include "builtins.h"

#include <stdlib.h>
#include <string.h>

#include "passes/parser/parser.h"
#include "typecompletion.h"

typedef enum {
    BT_VOID = 0,
    BT_PRIMITIVE,
    BT_GENERIC_PARAM,
    BT_MUTREF,
    BT_REF,
    BT_LIST,
    BT_SLICE,
    BT_NAMED_STRUCT,
} BuiltinTypeKind;

typedef struct BuiltinTypeSpec {
    BuiltinTypeKind kind;
    TC_Primitive_TY primitive;
    const char* param_name;
    const struct BuiltinTypeSpec* inner;
} BuiltinTypeSpec;

typedef struct {
    const char* name;
    BuiltinTypeSpec type;
    bool is_bound;
} BuiltinParamSpec;

typedef struct {
    const char* name;
    BuiltinKind kind;
    const char* generic_params[4];
    size_t generic_params_len;
    BuiltinParamSpec params[4];
    size_t params_len;
    BuiltinTypeSpec ret_type;
} BuiltinSpec;

static SpannedIdentifier make_builtin_ident(
    const char* name,
    khash_t(sv_u64_map)* restrict identifier_map,
    uint64_t* restrict identifier_map_cnt
) {
    const SV sv = SV_from_str_len(name, strlen(name));
    const Identifier id = SV_to_identifier(identifier_map, identifier_map_cnt, &sv);
    return (SpannedIdentifier){
        .identifier = id,
        .span = (TokenSpan){ .sv = sv, .file_id = 0 },
    };
}

static IR_typeuse build_builtin_typeuse(
    const BuiltinTypeSpec* spec,
    khash_t(sv_u64_map)* restrict identifier_map,
    uint64_t* restrict identifier_map_cnt
) {
    switch (spec->kind) {
        case BT_VOID:
            return (IR_typeuse){ .tt_ty = IR_TY_Void };
        case BT_PRIMITIVE:
            return (IR_typeuse){
                .tt_ty = IR_TY_Primitive,
                .info.primitive = spec->primitive,
            };
        case BT_GENERIC_PARAM:
        case BT_NAMED_STRUCT: {
            const SpannedIdentifier ident = make_builtin_ident(spec->param_name, identifier_map, identifier_map_cnt);
            SpannedIdentifier* path_arr = malloc(sizeof(SpannedIdentifier));
            *path_arr = ident;
            return (IR_typeuse){
                .tt_ty = IR_TY_Named,
                .info.named = {
                    .path = (IR_path){ .array = path_arr, .len = 1 },
                    .span = ident.span,
                },
            };
        }
        case BT_MUTREF: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = build_builtin_typeuse(spec->inner, identifier_map, identifier_map_cnt);
            return (IR_typeuse){
                .tt_ty = IR_TY_MutRef,
                .info.ref = { .contained = inner, .name = (TokenSpan){ .sv = {0}, .file_id = 0 } },
            };
        }
        case BT_REF: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = build_builtin_typeuse(spec->inner, identifier_map, identifier_map_cnt);
            return (IR_typeuse){
                .tt_ty = IR_TY_Ref,
                .info.ref = { .contained = inner, .name = (TokenSpan){ .sv = {0}, .file_id = 0 } },
            };
        }
        case BT_LIST: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = build_builtin_typeuse(spec->inner, identifier_map, identifier_map_cnt);
            return (IR_typeuse){
                .tt_ty = IR_TY_List,
                .info.list = { .contained = inner, .name = (TokenSpan){ .sv = {0}, .file_id = 0 } },
            };
        }
        case BT_SLICE: {
            IR_typeuse* inner = malloc(sizeof(IR_typeuse));
            *inner = build_builtin_typeuse(spec->inner, identifier_map, identifier_map_cnt);
            return (IR_typeuse){
                .tt_ty = IR_TY_Slice,
                .info.slice = { .contained = inner, .name = (TokenSpan){ .sv = {0}, .file_id = 0 } },
            };
        }
    }
    UNREACHABLE()
}

static void register_builtin_spec(
    const BuiltinSpec* spec,
    TC_TypeTable* restrict nct,
    khash_t(sv_u64_map)* restrict identifier_map,
    uint64_t* restrict identifier_map_cnt
) {
    const SpannedIdentifier fn_name = make_builtin_ident(spec->name, identifier_map, identifier_map_cnt);
    IR_fn_arg_LIST args = IR_fn_arg_LIST_new_with_capacity(spec->params_len);
    for (size_t i = 0; i < spec->params_len; i++) {
        IR_fn_arg_LIST_push(&args, (IR_fn_arg){
            .type = build_builtin_typeuse(&spec->params[i].type, identifier_map, identifier_map_cnt),
            .name = make_builtin_ident(spec->params[i].name, identifier_map, identifier_map_cnt),
            .is_bound = spec->params[i].is_bound,
        });
    }

    const IR_func fn = (IR_func){
        .fn_ret_t = build_builtin_typeuse(&spec->ret_type, identifier_map, identifier_map_cnt),
        .fn_name = fn_name,
        .raw_name = fn_name.span.sv,
        .module_id = 0,
        .args = args,
        .blocks = {0},
        .highest_temporal_number = 0,
        .error_info_list = {0},
        .is_builtin = true,
        .builtin_kind = spec->kind,
    };

    if (spec->generic_params_len > 0) {
        SpannedIdentifier_LIST generic_args = SpannedIdentifier_LIST_new_with_capacity(spec->generic_params_len);
        for (size_t g = 0; g < spec->generic_params_len; g++) {
            SpannedIdentifier_LIST_push(&generic_args, make_builtin_ident(spec->generic_params[g], identifier_map, identifier_map_cnt));
        }
        IR_generic_function_LIST_push(&nct->generic_functions, (IR_generic_function){
            .fn = fn,
            .generic_args = generic_args,
        });
    } else {
        IR_func_LIST_push(&nct->functions, fn);
    }
}

void register_builtins(
    TC_TypeTable* restrict nct,
    khash_t(sv_u64_map)* restrict identifier_map,
    uint64_t* restrict identifier_map_cnt
) {
    const SpannedIdentifier print_token_ident = make_builtin_ident("__Builtin_T__PrintToken", identifier_map, identifier_map_cnt);
    TC_structdef_LIST_push(&nct->structs, (TC_structdef){
        .name = (ModuleSpannedIdentifier){
            .identifier = print_token_ident.identifier,
            .span = print_token_ident.span,
            .module_id = 0,
        },
        .fields = TC_field_LIST_new_with_capacity(0),
        .layout = (TC_struct_layout){
            .size = 0,
            .align = 1,
            .field_offsets = NULL,
        },
        .from_generic = false,
        .generic_cache_index = 0,
        .is_builtin = true,
        .attrs = { .flags = TC_TYPE_ATTR_DISCARD },
    });

    static const BuiltinTypeSpec print_token_type = {
        .kind = BT_NAMED_STRUCT,
        .primitive = 0,
        .param_name = "__Builtin_T__PrintToken",
        .inner = NULL,
    };
    static const BuiltinTypeSpec t_param = {
        .kind = BT_GENERIC_PARAM,
        .primitive = 0,
        .param_name = "T",
        .inner = NULL,
    };
    static const BuiltinTypeSpec list_of_t = {
        .kind = BT_LIST,
        .primitive = 0,
        .param_name = NULL,
        .inner = &t_param,
    };
    static const BuiltinTypeSpec mutref_list_of_t = {
        .kind = BT_MUTREF,
        .primitive = 0,
        .param_name = NULL,
        .inner = &list_of_t,
    };
    static const BuiltinTypeSpec mutref_of_t = {
        .kind = BT_MUTREF,
        .primitive = 0,
        .param_name = NULL,
        .inner = &t_param,
    };
    static const BuiltinTypeSpec void_type = {
        .kind = BT_VOID,
        .primitive = 0,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec int8_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Int8,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec int16_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Int16,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec uint8_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Uint8,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec uint16_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Uint16,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec uint32_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Uint32,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec int32_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Int32,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec int64_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Int64,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec uint64_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Uint64,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec float32_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Float32,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec float64_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Float64,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec bool_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Bool,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec char_type = {
        .kind = BT_PRIMITIVE,
        .primitive = TC_Primitive__Char,
        .param_name = NULL,
        .inner = NULL,
    };
    static const BuiltinTypeSpec slice_char_type = {
        .kind = BT_SLICE,
        .primitive = 0,
        .param_name = NULL,
        .inner = &char_type,
    };

    const BuiltinSpec specs[] = {
        {
            .name = "push",
            .kind = BUILTIN_LIST_PUSH,
            .generic_params = { "T" },
            .generic_params_len = 1,
            .params = {
                { .name = "self", .type = mutref_list_of_t, .is_bound = false },
                { .name = "val", .type = t_param, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = void_type,
        },
        {
            .name = "pop",
            .kind = BUILTIN_LIST_POP,
            .generic_params = { "T" },
            .generic_params_len = 1,
            .params = {
                { .name = "self", .type = mutref_list_of_t, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = t_param,
        },
        {
            .name = "clear",
            .kind = BUILTIN_LIST_CLEAR,
            .generic_params = { "T" },
            .generic_params_len = 1,
            .params = {
                { .name = "self", .type = mutref_list_of_t, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = void_type,
        },
        {
            .name = "reserve",
            .kind = BUILTIN_LIST_RESERVE,
            .generic_params = { "T" },
            .generic_params_len = 1,
            .params = {
                { .name = "self", .type = mutref_list_of_t, .is_bound = false },
                { .name = "min_cap", .type = uint32_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = void_type,
        },
        {
            .name = "__klep_list_from_raw",
            .kind = BUILTIN_LIST_FROM_RAW,
            .generic_params = { "T" },
            .generic_params_len = 1,
            .params = {
                { .name = "ptr", .type = mutref_of_t, .is_bound = false },
                { .name = "len", .type = uint32_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = list_of_t,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_SLICE_CHAR,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = slice_char_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_I8,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = int8_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_I16,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = int16_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_I32,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = int32_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_I64,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = int64_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_U8,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = uint8_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_U16,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = uint16_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_U32,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = uint32_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_U64,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = uint64_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_F32,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = float32_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_F64,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = float64_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_BOOL,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = bool_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_CHAR,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "val", .type = char_type, .is_bound = false },
            },
            .params_len = 1,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_SLICE_CHAR,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = slice_char_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_I8,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = int8_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_I16,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = int16_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_I32,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = int32_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_I64,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = int64_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_U8,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = uint8_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_U16,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = uint16_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_U32,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = uint32_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_U64,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = uint64_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_F32,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = float32_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_F64,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = float64_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_BOOL,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = bool_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
        {
            .name = "print",
            .kind = BUILTIN_PRINT_CHAR,
            .generic_params = {0},
            .generic_params_len = 0,
            .params = {
                { .name = "token", .type = print_token_type, .is_bound = false },
                { .name = "val", .type = char_type, .is_bound = false },
            },
            .params_len = 2,
            .ret_type = print_token_type,
        },
    };

    const size_t spec_count = sizeof(specs) / sizeof(specs[0]);
    for (size_t i = 0; i < spec_count; i++) {
        register_builtin_spec(&specs[i], nct, identifier_map, identifier_map_cnt);
    }
}
