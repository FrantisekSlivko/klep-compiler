#include "parser.h"

#include "expr.h"
#include "error.h"
#include "overloading/resolve.h"
#include "passes/type_utils.h"
#include "passes/typeinference/typeinference.h"


#define P_require_semicolon() P_require_next_be(p, TT_Semicolon, SV_from_str_len(";", 1));




bool P_has_next(Parser* p) {
    return SVListView_has_next(&p->positioner);
}

Token P_next_token(Parser* p) {
    return SVListView_next(&p->positioner);
}

Token P_peek_token(Parser* p) {
    return SVListView_peek(&p->positioner);
}

void P_get_code_section(Parser* p);


char* TT_to_expected(const TokenType t) {
    switch (t) {
        case TT_Identifier: return "Identifier";
        case TT_Type: return "Type";
        case TT_StartBracket: return "(";
        case TT_EndBracket: return ")";
        case TT_Comma: return ",";
        case TT_StartCurlyBracket: return "{";
        case TT_EndCurlyBracket: return "}";
        case TT_Less: return "<";
        case TT_Greater: return ">";
        case TT_Semicolon: return ";";
        case TT_Equal: return "=";
        case TT_StartSquareBracket: return "[";
        case TT_EndSquareBracket: return "]";
        case TT_Star: return "*";
        case TT_DoubleDot: return ":";
        case TT_Integer: return "Integer";
    }
    UNREACHABLE();
}

void P_syntax_error(const Parser* restrict p, const Token restrict t, SV msg) {
    syntax_error(&p->source, &p->source_filename, t, &msg);
}

void P_require_having_next_token(Parser* p, const TokenType t) {
    if (P_has_next(p)) return;

    const char* expected = TT_to_expected(t);

    const Token last_token = &p->positioner.ref->array[p->positioner.pos - 1];
    expected_token_error(&p->source, &p->source_filename, last_token, expected);
    exit(1);
}

Token P_require_next_be(Parser* p, const TokenType t, const SV cmp) {
    P_require_having_next_token(p, t);
    const Token sb = P_next_token(p);
    if (!SV_pp_cmp_eq(sb, &cmp)) {
        const char* expected = TT_to_expected(t);
        char raw_msg[128];
        const int len = snprintf(raw_msg, sizeof(raw_msg), "expected '%s'", expected);
        const SV msg = SV_from_str_len(raw_msg, (size_t)len);
        P_syntax_error(p, sb, msg);
        exit(1);
    }
    return sb;
}

// -------------------------------------------


Identifier SV_to_identifier(khash_t(sv_u64_map)* restrict identifier_map, uint64_t* restrict identifier_map_cnt,
                            const Token restrict t) {
    const khiter_t kf = kh_get(sv_u64_map, identifier_map, *t);
    if (kf != kh_end(identifier_map)) {
        return kh_value(identifier_map, kf); // found
    }

    int ret;
    const khiter_t k = kh_put(sv_u64_map, identifier_map, *t, &ret);
    const Identifier id = (*identifier_map_cnt)++;
    kh_value(identifier_map, k) = id;
    return id;
}

bool P_is_valid_identifier(const Token t) {
    if (t == NULL || t->len == 0) {
        return false;
    }
    size_t i = 0;
    while (i < t->len && t->start[i] == '_') {
        i++;
    }
    if (i >= t->len) {
        return false;
    }
    const char c = t->start[i];
    return ('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z');
}

Identifier P_to_identifier(Parser* restrict p, const Token restrict t) {
    if (!P_is_valid_identifier(t)) {
        const SV msg = SV_from_str("expected 'Identifier'");
        P_syntax_error(p, t, msg);
        exit(1);
    }
    return SV_to_identifier(p->global_compiler_state->identifier_map, &p->global_compiler_state->identifier_map_cnt, t);
}


SV SV_from_identifiermap_lookup(const khash_t(sv_u64_map)* identifier_map, const uint64_t identifier) {
    for (khint_t k = kh_begin(identifier_map); k != kh_end(identifier_map); ++k) {
        if (!kh_exist(identifier_map, k)) continue;

        const SV key = kh_key(identifier_map, k);
        const uint64_t val = kh_value(identifier_map, k);
        if (val != identifier) {
            continue;
        }

        return key;
    }
    UNREACHABLE("Identifier lookup");
}


IR_typeuse P_get_typeuse(Parser* p, bool allow_void);

IR_typeuse P_get_typeuse_intern_single_generic(Parser* p, const Token name, const IR_typeuse_type ty,
                                               const bool allow_void) {
    P_require_next_be(p, TT_Less, SV_from_str_len("<", 1));

    IR_typeuse* irt = malloc(sizeof(IR_typeuse));
    *irt = P_get_typeuse(p, allow_void);

    const Token end = P_require_next_be(p, TT_Greater, SV_from_str_len(">", 1));

    // const Identifier id_name = P_to_identifier(p, name);

    switch (ty) {
        case IR_TY_Void: {INTERNAL_ERROR()}
        case IR_TY_Primitive: {INTERNAL_ERROR()}
        case IR_TY_Named: {INTERNAL_ERROR()}
        case IR_TY_Ref: {
            return (IR_typeuse) {
                .tt_ty = IR_TY_Ref,
                .info.ref = {
                    .contained = irt,
                    .name = P_span(p, name)
                }
            };
        }
        case IR_TY_MutRef: {
            return (IR_typeuse) {
                .tt_ty = IR_TY_MutRef,
                .info.ref = {
                    .contained = irt,
                    .name = P_span(p, name)
                }
            };
        }
        case IR_TY_Box: {
            return (IR_typeuse) {
                .tt_ty = IR_TY_Box,
                .info.box = {
                    .contained = irt,
                    .name = P_span(p, name)
                }
            };
        }
        case IR_TY_Slice: {
            return (IR_typeuse) {
                .tt_ty = IR_TY_Slice,
                .info.slice = {
                    .contained = irt,
                    .name = P_span(p, name)
                }
            };
        }
        case IR_TY_MutSlice: {
            return (IR_typeuse) {
                .tt_ty = IR_TY_MutSlice,
                .info.slice = {
                    .contained = irt,
                    .name = P_span(p, name)
                }
            };
        }
        case IR_TY_Array: {INTERNAL_ERROR()}
        case IR_TY_List: {
            return (IR_typeuse) {
                .tt_ty = IR_TY_List,
                .info.list = {
                    .contained = irt,
                    .name = P_span(p, name)
                }
            };
        }
        case IR_TY_Generic: {INTERNAL_ERROR()}
    }
    UNREACHABLE()
}

int64_t EX_token_to_int(const Parser* p, const Token t) {
    int64_t val;
    if (!SV_to_int64_copybased(*t, &val)) {
        P_syntax_error(p, t, SV_from_str("failed to parse as Int"));
        exit(1);
    }
    return val;
}

float64_t EX_token_to_float(const Parser* p, const Token t) {
    float64_t val;
    if (!SV_to_float64_copybased(*t, &val)) {
        P_syntax_error(p, t, SV_from_str("failed to parse as Float"));
        exit(1);
    }
    return val;
}

#define MAKE_SV_LIT(X) (SV){.start=X, .len=sizeof(X)-1}
bool P_is_forbidden_type_name(Parser* restrict p, const Identifier name) {

    static bool UNINICIALIZED = true;
    static Identifier FORBIDDEN[23];

    if (UNINICIALIZED) {
        FORBIDDEN[0] = P_to_identifier(p, &MAKE_SV_LIT("Box"));
        FORBIDDEN[1] = P_to_identifier(p, &MAKE_SV_LIT("List"));
        FORBIDDEN[2] = P_to_identifier(p, &MAKE_SV_LIT("Ref"));
        FORBIDDEN[3] = P_to_identifier(p, &MAKE_SV_LIT("Array"));
        FORBIDDEN[4] = P_to_identifier(p, &MAKE_SV_LIT("Slice"));
        FORBIDDEN[5] = P_to_identifier(p, &MAKE_SV_LIT("Void"));
        FORBIDDEN[6] = P_to_identifier(p, &MAKE_SV_LIT("void"));

        FORBIDDEN[7] = P_to_identifier(p, &MAKE_SV_LIT("Int"));
        FORBIDDEN[8] = P_to_identifier(p, &MAKE_SV_LIT("Int8"));
        FORBIDDEN[9] = P_to_identifier(p, &MAKE_SV_LIT("Int16"));
        FORBIDDEN[10] = P_to_identifier(p, &MAKE_SV_LIT("Int32"));
        FORBIDDEN[11] = P_to_identifier(p, &MAKE_SV_LIT("Int64"));

        FORBIDDEN[12] = P_to_identifier(p, &MAKE_SV_LIT("Uint"));
        FORBIDDEN[13] = P_to_identifier(p, &MAKE_SV_LIT("Uint8"));
        FORBIDDEN[14] = P_to_identifier(p, &MAKE_SV_LIT("Uint16"));
        FORBIDDEN[15] = P_to_identifier(p, &MAKE_SV_LIT("Uint32"));
        FORBIDDEN[16] = P_to_identifier(p, &MAKE_SV_LIT("Uint64"));

        FORBIDDEN[17] = P_to_identifier(p, &MAKE_SV_LIT("Float"));
        FORBIDDEN[18] = P_to_identifier(p, &MAKE_SV_LIT("Float32"));
        FORBIDDEN[19] = P_to_identifier(p, &MAKE_SV_LIT("Float64"));

        FORBIDDEN[20] = P_to_identifier(p, &MAKE_SV_LIT("String"));

        FORBIDDEN[21] = P_to_identifier(p, &MAKE_SV_LIT("MutRef"));
        FORBIDDEN[22] = P_to_identifier(p, &MAKE_SV_LIT("MutSlice"));

        UNINICIALIZED = false;
    }

    for (size_t n = 0; n < 23; n++) {
        if (name == FORBIDDEN[n]) {
            return true;
        }
    }

    return false;
}
void P_assert_valid_custom_type_name(Parser* restrict p, const Identifier name, const Token raw_name) {
    if (P_is_forbidden_type_name(p, name)) {
        P_syntax_error(p, raw_name, SV_from_str("defining type with the name of a built-in type is forbidden"));
        exit(1);
    }
}

void default_type_name(const Token name, SV* restrict out) {
    if (Token_cmp(name, "Int")) {
        *out = SV_from_str_len("Int32", 5);
        return;
    }
    if (Token_cmp(name, "Uint")) {
        *out = SV_from_str_len("Uint32", 6);
        return;
    }
    if (Token_cmp(name, "Float")) {
        *out = SV_from_str_len("Float32", 7);
        return;
    }
    *out = *name;
}

IR_typeuse P_get_typeuse(Parser* p, const bool allow_void) {
    const Token name = P_next_token(p);

    if (Token_cmp(name, "Void") || Token_cmp(name, "void")) {
        if (!allow_void) {
            P_syntax_error(p, name, SV_from_str("void as type not allowed here"));
            exit(1);
        }
        return (IR_typeuse){.tt_ty = IR_TY_Void}; // .full_typeuse_span = {*name}
    }

    SV defaulted_type_name;
    default_type_name(name, &defaulted_type_name);

    const Identifier id_name = P_to_identifier(p, &defaulted_type_name);


    TC_Primitive_TY tt;
    if (TC_Primitive_TY_from_SV(&defaulted_type_name, &tt)) {
        return (IR_typeuse){.info.primitive = tt, .tt_ty = IR_TY_Primitive}; // .full_typeuse_span = {*name}
    }

    if (Token_cmp(name, "Ref")) {
        return P_get_typeuse_intern_single_generic(p, name, IR_TY_Ref, false);
    }

    if (Token_cmp(name, "MutRef")) {
        return P_get_typeuse_intern_single_generic(p, name, IR_TY_MutRef, false);
    }

    if (Token_cmp(name, "Array")) {
        P_require_next_be(p, TT_Less, SV_from_str_len("<", 1));

        IR_typeuse* irt = malloc(sizeof(IR_typeuse));
        *irt = P_get_typeuse(p, allow_void);

        // P_require_next_be(p, TT_Comma, SV_from_str_len(",", 1));
        P_require_having_next_token(p, TT_Comma);
        {
            const Token comma = P_next_token(p);
            if (!Token_cmp(comma, ",")) {
                P_syntax_error(p, comma, SV_from_str("expected ',' and than integer literal specifying array size"));
                exit(1);
            }
        }

        P_require_having_next_token(p, TT_Integer);
        const Token raw_array_len = P_next_token(p);
        if (Token_cmp(raw_array_len, "auto")) {
            UNIMPLEMENTED("Array<T, auto> auto-sized array not implemented yet");
        }
        const int64_t array_len = EX_token_to_int(p, raw_array_len);

        if (array_len < 0) {
            P_syntax_error(p, raw_array_len, SV_from_str("negative sized arrays are forbidden"));
            exit(1);
        }
        if (array_len == 0) {
            P_syntax_error(p, raw_array_len, SV_from_str("zero sized arrays are forbidden"));
            exit(1);
        }

        const Token end = P_require_next_be(p, TT_Greater, SV_from_str_len(">", 1));

        // const Identifier t_name = P_to_identifier(p, name);

        return (IR_typeuse){
            .tt_ty = IR_TY_Array,
            .info.array = {
                .contained = irt,
                .array_const_size = array_len,
                .name = P_span(p, name)
            }
        };
    }

    if (Token_cmp(name, "List")) {
        return P_get_typeuse_intern_single_generic(p, name, IR_TY_List, false);
    }

    if (Token_cmp(name, "Box")) {
        return P_get_typeuse_intern_single_generic(p, name, IR_TY_Box, false);
    }

    if (Token_cmp(name, "Slice")) {
        return P_get_typeuse_intern_single_generic(p, name, IR_TY_Slice, false);
    }

    if (Token_cmp(name, "MutSlice")) {
        return P_get_typeuse_intern_single_generic(p, name, IR_TY_MutSlice, false);
    }

    if (P_has_next(p) && Token_cmp(P_peek_token(p), "<")) {
        P_next_token(p);

        IR_typeuse_LIST irts = IR_typeuse_LIST_new();

        // SV end;
        while (1) {
            IR_typeuse_LIST_push(&irts, P_get_typeuse(p, allow_void));
            P_require_having_next_token(p, TT_Comma);
            const Token t = P_next_token(p);
            if (Token_cmp(t, ">")) {
                // end = *t;
                break;
            }
            if (!Token_cmp(t, ",")) {
                P_syntax_error(p, t, SV_from_str("expected either ',' or '>'"));
                exit(1);
            }
        }

        IR_typeuse_LIST_shrink(&irts);

        SpannedIdentifier* sn = malloc(sizeof(SpannedIdentifier));
        *sn = (SpannedIdentifier) { .identifier = id_name, .span = P_span(p, name)};

        return (IR_typeuse){
            .tt_ty = IR_TY_Generic,
            .info.generic = {
                .contained = irts.array,
                .contained_len = irts.len,
                .path = (IR_path) {
                    .array = sn,
                    .len = 1
                }
            }
        };
    }

    if (P_has_next(p) && Token_cmp(P_peek_token(p), "::")) {

        SpannedIdentifier_LIST sns = SpannedIdentifier_LIST_new();
        SpannedIdentifier_LIST_push(&sns, (SpannedIdentifier) { .identifier = id_name, .span = P_span(p, name)});

        while (1) {
            P_require_having_next_token(p, TT_DoubleDot);
            const Token t1 = P_peek_token(p);
            if (Token_cmp(t1, "<")) {
                P_next_token(p);


                IR_typeuse_LIST irts = IR_typeuse_LIST_new();

                // SV end;
                while (1) {
                    IR_typeuse_LIST_push(&irts, P_get_typeuse(p, allow_void));
                    P_require_having_next_token(p, TT_Comma);
                    const Token t = P_next_token(p);
                    if (Token_cmp(t, ">")) {
                        // end = *t;
                        break;
                    }
                    if (!Token_cmp(t, ",")) {
                        P_syntax_error(p, t, SV_from_str("expected either ',' or '>'"));
                        exit(1);
                    }
                }

                IR_typeuse_LIST_shrink(&irts);
                SpannedIdentifier_LIST_shrink(&sns);

                return (IR_typeuse){
                    .tt_ty = IR_TY_Generic,
                    .info.generic = {
                        .contained = irts.array,
                        .contained_len = irts.len,
                        .path = (IR_path) {
                            .array = sns.array,
                            .len = sns.len
                        }
                    }
                };
            } else if (Token_cmp(t1, "::")) {
                P_next_token(p);
                const Token nx = P_next_token(p);
                const Identifier ix = P_to_identifier(p, nx);
                SpannedIdentifier_LIST_push(&sns, (SpannedIdentifier) {
                    .identifier = ix,
                    .span = P_span(p, nx)
                });
            } else {
                break;
            }
        }

        SpannedIdentifier_LIST_shrink(&sns);

        return (IR_typeuse) {
            .tt_ty = IR_TY_Named,
            .info.named = {
                .path = (IR_path) {
                    .array = sns.array,
                    .len = sns.len
                },
                .span = TS_merge(&sns.array[0].span, &sns.array[sns.len - 1].span)
            }
        };
    }

    // else single path name
    SpannedIdentifier* sn = malloc(sizeof(SpannedIdentifier));
    *sn = (SpannedIdentifier) { .identifier = id_name, .span = P_span(p, name)};
    return (IR_typeuse){
        .tt_ty = IR_TY_Named,
        .info.named = {
            .path = (IR_path) {
                .array = sn,
                .len = 1
            },
            .span = P_span(p, name)
        }
    };

}

// -------------------------------------------

/// returns current block's index
size_t P_get_current_block_index(const Parser* restrict p) {
    return p->func_scope_blocks->len - 1;
}

bool P_emit_block_is_empty(const Parser* p) {
    return p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.len == 0;
}

void P_emit_to_block(const Parser* p, const size_t block_nth, const IR_instr instr,
                     const IR_instr_error_info error_info) {
    if (block_nth >= p->func_scope_blocks->len) {
        INTERNAL_ERROR("invalid block position (not that many blocks)");
    }
    IR_block* block = &p->func_scope_blocks->array[block_nth];

    IR_instr new_instr = instr;
    IR_instr_error_info_LIST_push(p->func_error_info_list, error_info);
    new_instr.error_info_index = p->func_error_info_list->len - 1;

    IR_instr_LIST_push(&block->instructions, new_instr);
}

void P_emit_to_block_start(const Parser* p, const size_t block_nth, const IR_instr instr,
                           const IR_instr_error_info error_info) {
    if (block_nth >= p->func_scope_blocks->len) {
        INTERNAL_ERROR("invalid block position (not that many blocks)");
    }
    IR_block* block = &p->func_scope_blocks->array[block_nth];
    IR_instr_LIST_push(&block->instructions, instr); // used to make space

    memmove(&block->instructions.array[1], &block->instructions.array[0],
            (block->instructions.len - 1) * sizeof(IR_instr));

    IR_instr new_instr = instr;
    IR_instr_error_info_LIST_push(p->func_error_info_list, error_info);
    new_instr.error_info_index = p->func_error_info_list->len - 1;

    block->instructions.array[0] = new_instr;
}

IR_SSA_binding_LIST IR_SSA_bindings_deep_clone(const IR_SSA_binding_LIST* original) {
    const IR_SSA_binding_LIST new = (IR_SSA_binding_LIST){
        .len = original->len,
        .cap = original->cap,
        .array = malloc(sizeof(IR_SSA_binding) * original->cap)
    };
    memcpy(new.array, original->array, sizeof(IR_SSA_binding) * original->len);
    return new;
}

/// provide new independent copy of bindings on copy
void P_append_block_with_bindings(const Parser* p, const IR_SSA_binding_LIST bindings) {
    IR_block_LIST_push(p->func_scope_blocks, (IR_block){
                           .instructions = IR_instr_LIST_new(),
                           .bindings = bindings,
                       });
}

void P_append_block(const Parser* p) {
    P_append_block_with_bindings(p, IR_SSA_binding_LIST_new());
}

void P_emit(const Parser* p, const IR_instr instr, const IR_instr_error_info error_info) {
    if (p->func_scope_blocks->len == 0) {
        P_append_block(p);
    }
    IR_block* last = &p->func_scope_blocks->array[p->func_scope_blocks->len - 1];
    IR_instr new_instr = instr;

    IR_instr_error_info_LIST_push(p->func_error_info_list, error_info);
    new_instr.error_info_index = p->func_error_info_list->len - 1;

    IR_instr_LIST_push(&last->instructions, new_instr);
}

IR_SSA_binding_LIST* P_get_current_block_bindings(const Parser* p) {
    if (p->func_scope_blocks->len == 0) {
        return NULL;
    }
    return &p->func_scope_blocks->array[p->func_scope_blocks->len - 1].bindings;
}


IR_temporal P_new_temporal(Parser* p) {
    return (IR_temporal){.val = ++p->temporal_fn_cnt};
}

void P_push_temp_drop_scope(Parser* p) {
    P_temp_drop_scope_LIST_push(&p->temp_drop_scopes, (P_temp_drop_scope){
        .temps = IR_temporal_with_span_LIST_new()
    });
}

void P_track_temp_drop(Parser* p, const IR_temporal temp, const TokenSpan span) {
    if (p->temp_drop_scopes.len == 0) return;
    P_temp_drop_scope* top = P_temp_drop_scope_LIST_peek_last(&p->temp_drop_scopes);
    IR_temporal_with_span_LIST_push(&top->temps, (IR_temporal_with_span){
        .temp = temp,
        .span = span
    });
}

static void P_emit_temp_drop_scope(Parser* p, const P_temp_drop_scope* scope) {
    for (size_t i = scope->temps.len; i-- > 0;) {
        P_emit(p, (IR_instr){
            .ty = IR_INST_TY__DROP,
            .info.drop = {
                .var_name = {0},
                .dest = scope->temps.array[i].temp,
                .type = NULL
            }
        }, (IR_instr_error_info){
            .kind = IR_IEI_drop,
            .info.drop = {.span = scope->temps.array[i].span}
        });
    }
}

void P_emit_active_temp_drop_scopes(Parser* p) {
    for (size_t s = p->temp_drop_scopes.len; s-- > 0;) {
        P_emit_temp_drop_scope(p, &p->temp_drop_scopes.array[s]);
    }
}

void P_flush_temp_drop_scope(Parser* p) {
    if (p->temp_drop_scopes.len == 0) return;
    P_temp_drop_scope* pop = P_temp_drop_scope_LIST_pop(&p->temp_drop_scopes);
    P_emit_temp_drop_scope(p, pop);
    IR_temporal_with_span_LIST_free(&pop->temps);
}

void P_discard_temp_drop_scope(Parser* p) {
    if (p->temp_drop_scopes.len == 0) return;
    P_temp_drop_scope* pop = P_temp_drop_scope_LIST_pop(&p->temp_drop_scopes);
    IR_temporal_with_span_LIST_free(&pop->temps);
}



void P_get_var_dec_stmt(Parser* p) {
    // IR_typeuse* ty = malloc(sizeof(IR_typeuse));
    const SV* decl_start_sv = P_peek_token(p);
    bool is_mut = false;
    if (P_has_next(p) && Token_cmp(decl_start_sv, "mut")) {
        P_next_token(p);
        is_mut = true;
    }
    IR_typeuse ty = P_get_typeuse(p, false);

    P_require_having_next_token(p, TT_Identifier);
    // const size_t name_token_pos = p->positioner.pos;
    const Token raw_name = P_next_token(p);
    const TokenSpan name_span = P_span(p, raw_name);
    const Identifier name = P_to_identifier(p, raw_name);

    // do a scope check
    for (size_t n = p->compilation_scope.len; n > 0; n--) {
        const P_compilation_scope* scope = &p->compilation_scope.array[n - 1];

        for (size_t k = 0; k < scope->variables.len; k++) {
            const P_variable_record* var = &scope->variables.array[k];
            if (var->name.identifier == name) {
                P_syntax_error(p, &var->name.span.sv,
                               SV_from_str("declared here"));
                P_syntax_error(p, raw_name, SV_from_str("redeclaration"));
                exit(1);
            }
        }
    }

    // insert into scope
    P_variable_record_LIST_push(&P_compilation_scope_LIST_peek_last(&p->compilation_scope)->variables,
                                (P_variable_record){
                                    .name = {name, P_span(p, raw_name)},
                                    .type = ty,
                                    .is_mut = is_mut
                                });

    P_require_next_be(p, TT_Equal, SV_from_str_len("=", 1));

    // P_emit(p, (IR_instr){
    //     .ty = IR_INST_TY__VAR_DECL,
    //     .p1.name = name,
    //     .p2.type = ty,
    // });

    // const size_t var_decl_block = p->func_scope_blocks->len - 1;
    // const IR_block* last = &p->func_scope_blocks->array[var_decl_block];
    // const size_t var_decl_nth = last->instructions.len - 1;

    P_push_temp_drop_scope(p);
    const IR_temporal_with_span expr_rs = P_get_expr(p);
    const IR_temporal move_dest = P_new_temporal(p);
    const IR_temporal_with_span rs = (IR_temporal_with_span){move_dest, expr_rs.span};

    // P_emit(p, (IR_instr){
    //            .ty = IR_INST_TY__MOVE,
    //            .info.move = {
    //                .dest = move_dest,
    //                .src = expr_rs.temp
    //            }
    //        }, (IR_instr_error_info){.kind = IR_IEI_move, .info.move = {.value = rs.span}});


    IR_typeuse* ttype = malloc(sizeof(IR_typeuse));
    *ttype = ty;

    const TokenSpan whole = TS_merge(&(TokenSpan){.sv = *decl_start_sv, .file_id = p->module_path_id}, &rs.span);
    P_emit(p, (IR_instr){
               .ty = IR_INST_TY__VAR_DECL,
               .info.var_decl = {
                   .var_name = {name, P_span(p, raw_name)},
                   .dest = rs.temp,
                   .type = ttype,
                   .is_mut = is_mut
               }
           }, (IR_instr_error_info){
               .kind = IR_IEI_variable_declaration,
               .info.variable_declaration = {
                   .name = name_span,
                   // .type = ty.full_typeuse_span,
                   .expr = rs.span,
                   .whole = whole
               }
           });

    // moved from before IR_INST_TY__VAR_DECL
    P_emit(p, (IR_instr){
       .ty = IR_INST_TY__MOVE,
       .info.move = {
           .dest = move_dest,
           .src = expr_rs.temp
       }
   }, (IR_instr_error_info){.kind = IR_IEI_move, .info.move = {.value = rs.span}});

    // // patch VAR_DECL.dest with RS
    // p->func_scope_blocks->array[var_decl_block].instructions.array[var_decl_nth].dest.val = rs.val;


    // var declr

    IR_SSA_binding_LIST* binds = P_get_current_block_bindings(p);
    bool bind_find = false;
    for (size_t n = 0; n < binds->len; n++) {
        if (binds->array[n].variable.identifier == name) {
            bind_find = true;
            binds->array[n].bind = rs.temp;
        }
    }
    if (!bind_find) {
        IR_SSA_binding_LIST_push(binds, (IR_SSA_binding){
                                     .variable = {name, P_span(p, raw_name)},
                                     .bind = rs.temp
                                 });
    }

    P_require_semicolon();
    P_flush_temp_drop_scope(p);
}

bool P_block_is_terminated(const Parser* p, const size_t block_nth) {
    const IR_block* block = &p->func_scope_blocks->array[block_nth];
    if (block->instructions.len == 0) return false;
    const IR_instr_TY last = block->instructions.array[block->instructions.len - 1].ty;
    return last == IR_INST_TY__RETURN
           || last == IR_INST_TY__RETURN_VOID
           || last == IR_INST_TY__BRANCH
           || last == IR_INST_TY__JUMP;
}

IR_SSA_binding_LIST P_PHI_CONDITIONAL_BRANCHING_MERGER(Parser* restrict p, const IR_SSA_binding_LIST* restrict a,
                                                       const size_t a_block_id, const IR_SSA_binding_LIST* restrict b,
                                                       const size_t b_block_id, const TokenSpan trigger) {
    IR_SSA_binding_LIST out = IR_SSA_binding_LIST_new();
    for (size_t n_a = 0; n_a < a->len; n_a++) {
        const IR_SSA_binding a_val = a->array[n_a];
        for (size_t n_b = 0; n_b < b->len; n_b++) {
            const IR_SSA_binding b_val = b->array[n_b];
            if (a_val.variable.identifier == b_val.variable.identifier) {
                if (a_val.bind.val == b_val.bind.val) {
                    IR_SSA_binding_LIST_push(&out, a_val);
                } else {
                    const IR_temporal phi = P_new_temporal(p);

                    IR_temporal_block_phi_record_LIST* args = malloc(sizeof(IR_temporal_block_phi_record_LIST));
                    *args = IR_temporal_block_phi_record_LIST_new();
                    IR_temporal_block_phi_record_LIST_push(args, (IR_temporal_block_phi_record){
                                                               .block = a_block_id,
                                                               .temp = a_val.bind
                                                           });
                    IR_temporal_block_phi_record_LIST_push(args, (IR_temporal_block_phi_record){
                                                               .block = b_block_id,
                                                               .temp = b_val.bind
                                                           });

                    P_emit(p, (IR_instr){
                               .ty = IR_INST_TY__PHI,
                               .info.phi = {
                                   .dest = phi,
                                   .args = args
                               }
                           }, (IR_instr_error_info){
                               .kind = IR_IEI_phi,
                               .info.phi = {trigger}
                           });

                    IR_SSA_binding_LIST_push(&out, (IR_SSA_binding){
                                                 .variable = a_val.variable,
                                                 .bind = phi
                                             });
                }
            }
        }
    }

    return out;
}

bool P_get_if_stmt(Parser* p) {
    const Token if_kw = P_next_token(p);
    if (!Token_cmp(if_kw, "if")) {
        INTERNAL_ERROR("should be 'if' (from calling this fn)")
    }


    P_push_temp_drop_scope(p);
    const IR_temporal_with_span cmp_rs = P_get_expr(p);
    P_flush_temp_drop_scope(p);

    const size_t block_with_cmp = P_get_current_block_index(p);
    const IR_SSA_binding_LIST cmp_bindings = *P_get_current_block_bindings(p);

    P_append_block_with_bindings(p, IR_SSA_bindings_deep_clone(&cmp_bindings));
    const size_t if_section_start_block = P_get_current_block_index(p);
    P_get_code_section(p);
    const size_t if_section_end_block = P_get_current_block_index(p);
    const IR_SSA_binding_LIST if_bindings = *P_get_current_block_bindings(p);

    size_t else_section_start_block;
    size_t else_section_end_block;

    size_t after_block;
    bool if_term = P_block_is_terminated(p, if_section_end_block);
    bool els_term = false;

    if (P_has_next(p)) {
        const Token nx = P_peek_token(p);
        if (!Token_cmp(nx, "else")) {
            P_append_block(p);

            else_section_start_block = P_get_current_block_index(p);
            else_section_end_block = P_get_current_block_index(p);
            after_block = P_get_current_block_index(p);


            IR_SSA_binding_LIST* cur = P_get_current_block_bindings(p);
            IR_SSA_binding_LIST_free(cur);
            if (!if_term) {
                *cur = P_PHI_CONDITIONAL_BRANCHING_MERGER(
                    p, &cmp_bindings, block_with_cmp, &if_bindings, if_section_end_block,
                    P_span(p, if_kw)
                );
            } else {
                // only block_with_cmp reaches merge via false-branch; no PHI
                *cur = IR_SSA_bindings_deep_clone(&cmp_bindings);
            }

            goto end;
        }

        P_next_token(p); // else
        P_require_having_next_token(p, TT_StartCurlyBracket);
        const Token nx2 = P_peek_token(p);
        if (Token_cmp(nx2, "{")) {
            P_append_block_with_bindings(p, IR_SSA_bindings_deep_clone(&cmp_bindings));
            else_section_start_block = P_get_current_block_index(p);
            P_get_code_section(p);
            else_section_end_block = P_get_current_block_index(p);

            const IR_SSA_binding_LIST else_bindings = *P_get_current_block_bindings(p);

            P_append_block(p);

            after_block = P_get_current_block_index(p);

            els_term = P_block_is_terminated(p, else_section_end_block);


            IR_SSA_binding_LIST* cur = P_get_current_block_bindings(p);
            IR_SSA_binding_LIST_free(cur);

            if (!if_term && !els_term) {
                *cur = P_PHI_CONDITIONAL_BRANCHING_MERGER(
                    p, &if_bindings, if_section_end_block, &else_bindings, else_section_end_block,
                    P_span(p, nx)
                );
            } else if (!if_term) {
                *cur = IR_SSA_bindings_deep_clone(&if_bindings);
            } else if (!els_term) {
                *cur = IR_SSA_bindings_deep_clone(&else_bindings);
            }
            // both terminated: merge block is unreachable, leave bindings empty
        } else if (Token_cmp(nx2, "if")) {
            P_append_block_with_bindings(p, IR_SSA_bindings_deep_clone(&cmp_bindings));
            else_section_start_block = P_get_current_block_index(p);

            els_term = P_get_if_stmt(p);

            else_section_end_block = P_get_current_block_index(p);
            const IR_SSA_binding_LIST else_bindings = *P_get_current_block_bindings(p);

            P_append_block(p);

            after_block = P_get_current_block_index(p);

            IR_SSA_binding_LIST* cur = P_get_current_block_bindings(p);
            IR_SSA_binding_LIST_free(cur);

            if (!if_term && !els_term) {
                *cur = P_PHI_CONDITIONAL_BRANCHING_MERGER(
                    p, &if_bindings, if_section_end_block, &else_bindings, else_section_end_block,
                    P_span(p, nx2)
                );
            } else if (!if_term) {
                *cur = IR_SSA_bindings_deep_clone(&if_bindings);
            } else if (!els_term) {
                *cur = IR_SSA_bindings_deep_clone(&else_bindings);
            }

            // both terminated: merge block unreachable
        } else {
            P_syntax_error(p, nx2, SV_from_str("expected 'if' or '{'"));
            exit(1);
        }
    } else {
        expected_token_error(&p->source, &p->source_filename, &p->positioner.ref->array[p->positioner.ref->len - 1],
                             "function end");
        exit(1);
    }

end:


    P_emit_to_block(p, block_with_cmp, (IR_instr){
                        .ty = IR_INST_TY__BRANCH,
                        .info.branch = {
                            .cond = cmp_rs.temp,
                            .branch_true = if_section_start_block,
                            .branch_false = else_section_start_block
                        }
                    }, (IR_instr_error_info){
                        .kind = IR_IEI_branch,
                        .info.branch = {
                            .cmp_expr = cmp_rs.span
                        }
                    });

    if (!if_term) {
        P_emit_to_block(p, if_section_end_block, (IR_instr){
                            .ty = IR_INST_TY__JUMP,
                            .info.jump = {after_block}
                        }, (IR_instr_error_info){.kind = IR_IEI_none});
    }

    if (else_section_end_block != after_block) {
        if (!els_term && !P_block_is_terminated(p, else_section_end_block)) {
            P_emit_to_block(p, else_section_end_block, (IR_instr){
                                .ty = IR_INST_TY__JUMP,
                                .info.jump = {after_block}
                            }, (IR_instr_error_info){.kind = IR_IEI_none});
        }
    }

    return if_term && els_term;
}

void P_get_while_stmt(Parser* p) {
    const Token while_kw = P_next_token(p);
    const TokenSpan while_kw_span = P_span(p, while_kw);
    if (!Token_cmp(while_kw, "while")) {
        INTERNAL_ERROR("should be 'while' (from calling this fn)")
    }

    const IR_SSA_binding_LIST pre_header_bindings = *P_get_current_block_bindings(p);
    const size_t pre_header_block = P_get_current_block_index(p);

    P_append_block(p); // header

    const size_t header_block_start = P_get_current_block_index(p);

    P_emit_to_block(p, pre_header_block, (IR_instr){
                        .ty = IR_INST_TY__JUMP,
                        .info.jump = {header_block_start}
                    }, (IR_instr_error_info){.kind = IR_IEI_none});

    {
        IR_SSA_binding_LIST* binds = P_get_current_block_bindings(p);
        for (size_t n = 0; n < pre_header_bindings.len; n++) {
            const IR_temporal temp = P_new_temporal(p);
            IR_SSA_binding_LIST_push(binds, (IR_SSA_binding){
                                         .bind = temp,
                                         .variable = pre_header_bindings.array[n].variable
                                     });
        }
    }
    const IR_SSA_binding_LIST header_temp_bindings = *P_get_current_block_bindings(p);


    P_push_temp_drop_scope(p);
    const IR_temporal_with_span condition = P_get_expr(p);
    P_flush_temp_drop_scope(p);
    const size_t header_block_end = P_get_current_block_index(p);

    P_append_block_with_bindings(p, IR_SSA_bindings_deep_clone(&header_temp_bindings)); // body start
    const size_t body_blocks_start = P_get_current_block_index(p);
    P_get_code_section(p);
    const size_t body_blocks_end = P_get_current_block_index(p);

    P_emit(p, (IR_instr){
               .ty = IR_INST_TY__JUMP,
               .info.jump = {header_block_start}
           }, (IR_instr_error_info){.kind = IR_IEI_none});

    const IR_SSA_binding_LIST block_end_bindings = *P_get_current_block_bindings(p);


    // now resolve phis
    for (size_t k = 0; k < header_temp_bindings.len; k++) {
        IR_temporal intake_temporal = {.val = 0};
        bool intake_temporal_found = false;
        for (size_t m = 0; m < pre_header_bindings.len; m++) {
            if (pre_header_bindings.array[m].variable.identifier == header_temp_bindings.array[k].variable.identifier) {
                intake_temporal = pre_header_bindings.array[m].bind;
                intake_temporal_found = true;
                break;
            }
        }
        if (!intake_temporal_found) {
            INTERNAL_ERROR("binding disappeared 1n | while SSA phi post calc")
        }

        IR_temporal end_temporal = {.val = 0};
        bool end_temporal_found = false;
        for (size_t n = 0; n < block_end_bindings.len; n++) {
            if (block_end_bindings.array[n].variable.identifier == header_temp_bindings.array[k].variable.identifier) {
                end_temporal = block_end_bindings.array[n].bind;
                end_temporal_found = true;
                break;
            }
        }

        if (!end_temporal_found || end_temporal.val == header_temp_bindings.array[k].bind.val) {
                    // should patch all usage of 'header_temp_bindings.array[k].bind.val' with 'intake_temporal'
                    // header_block_start - body_blocks_end

                    const IR_temporal what_to_replace = header_temp_bindings.array[k].bind;
                    const IR_temporal replace_with = intake_temporal;

                    for (size_t block_n = header_block_start; block_n <= body_blocks_end; block_n++) {
                        const IR_block* block = &p->func_scope_blocks->array[block_n];
                        for (size_t bn = 0; bn < block->bindings.len; bn++) {
                            if (block->bindings.array[bn].bind.val == what_to_replace.val) {
                                block->bindings.array[bn].bind.val = replace_with.val;
                                break;
                            }
                        }

                        for (size_t b = 0; b < block->instructions.len; b++) {
                            IR_instr* instr = &block->instructions.array[b];
                            switch (instr->ty) {
                                case IR_INST_TY__INVALID:
                                    break;
                                case IR_INST_TY__PHI: {
                                    for (size_t sn = 0; sn < instr->info.phi.args->len; sn++) {
                                        const IR_temporal_block_phi_record val = instr->info.phi.args->array[sn];
                                        if (val.temp.val == what_to_replace.val) {
                                            instr->info.phi.args->array[sn].temp.val = replace_with.val;
                                        }
                                    }
                                    break;
                                }
                                case IR_INST_TY__DROP: {
                                    if (instr->info.drop.dest.val == what_to_replace.val) {
                                        instr->info.drop.dest.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__MOVE: {
                                    if (instr->info.move.src.val == what_to_replace.val) {
                                        instr->info.move.src.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__ASSIGN: {
                                    if (instr->info.assign.new.val == what_to_replace.val) {
                                        instr->info.assign.new.val = replace_with.val;
                                    }
                                    if (instr->info.assign.old.val == what_to_replace.val) {
                                        instr->info.assign.old.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__REF_OF: {
                                    if (instr->info.ref_of.src.val == what_to_replace.val) {
                                        instr->info.ref_of.src.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__EXPLICIT_CAST: {
                                    if (instr->info.explicit_cast.src.val == what_to_replace.val) {
                                        instr->info.explicit_cast.src.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__VAR_DECL:
                                    // SHOULD NOT HAVE ANYTHING TO REPLACE
                                    break;
                                case IR_INST_TY__STORE_PTR: {
                                    if (instr->info.store_ptr.value.val == what_to_replace.val) {
                                        instr->info.store_ptr.value.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__CONST_INT:
                                case IR_INST_TY__CONST_FLOAT:
                                case IR_INST_TY__CONST_STRING:
                                    break;
                                case IR_INST_TY__MAKE_ARRAY: {
                                    for (size_t sn = 0; sn < instr->info.make_array.items->len; sn++) {
                                        if (instr->info.make_array.items->array[sn].val == what_to_replace.val) {
                                            instr->info.make_array.items->array[sn].val = replace_with.val;
                                        }
                                    }
                                    break;
                                }
                                case IR_INST_TY__MAKE_STRUCT: {
                                    for (size_t sn = 0; sn < instr->info.make_struct.args->len; sn++) {
                                        if (instr->info.make_struct.args->array[sn].value.val == what_to_replace.val) {
                                            instr->info.make_struct.args->array[sn].value.val = replace_with.val;
                                        }
                                    }
                                    break;
                                }
                                case IR_INST_TY__MAKE_ENUM: {
                                    for (size_t sn = 0; sn < instr->info.make_enum.args->len; sn++) {
                                        if (instr->info.make_enum.args->array[sn].val == what_to_replace.val) {
                                            instr->info.make_enum.args->array[sn].val = replace_with.val;
                                        }
                                    }
                                    break;
                                }
                                case IR_INST_TY__MAKE_ENUM_FROM_VALUE: {
                                    if (instr->info.make_enum_from_value.src.val == what_to_replace.val) {
                                        instr->info.make_enum_from_value.src.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__OP_ADD:
                                case IR_INST_TY__OP_SUB:
                                case IR_INST_TY__OP_DIV:
                                case IR_INST_TY__OP_MUL:
                                case IR_INST_TY__OP_POW:
                                // case IR_INST_TY__OP_OR:
                                // case IR_INST_TY__OP_AND:
                                case IR_INST_TY__OP_CMP_EQ:
                                case IR_INST_TY__OP_CMP_NOT_EQ:
                                case IR_INST_TY__OP_CMP_LESS:
                                case IR_INST_TY__OP_CMP_LESS_EQ:
                                case IR_INST_TY__OP_CMP_GREATER:
                                case IR_INST_TY__OP_CMP_GREATER_EQ: {
                                    if (instr->info.math_cmp_boolean_op.src1.val == what_to_replace.val) {
                                        instr->info.math_cmp_boolean_op.src1.val = replace_with.val;
                                    }
                                    if (instr->info.math_cmp_boolean_op.src2.val == what_to_replace.val) {
                                        instr->info.math_cmp_boolean_op.src2.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__BRANCH:
                                    if (instr->info.branch.cond.val == what_to_replace.val) {
                                        instr->info.branch.cond.val = replace_with.val;
                                    }
                                    break;
                                case IR_INST_TY__TO_BOOL: {
                                    if (instr->info.to_bool.src.val == what_to_replace.val) {
                                        instr->info.to_bool.src.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__OP_NOT: {
                                    if (instr->info.op_not.src.val == what_to_replace.val) {
                                        instr->info.op_not.src.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__JUMP:
                                case IR_INST_TY__RETURN_VOID:
                                    break;
                                case IR_INST_TY__RETURN:
                                    if (instr->info.return_value.val == what_to_replace.val) {
                                        instr->info.return_value.val = replace_with.val;
                                    }
                                    break;
                                case IR_INST_TY__GET_STRUCT_FIELD_PTR: {
                                    if (instr->info.get_struct_field_ptr.struct_ptr.val == what_to_replace.val) {
                                        instr->info.get_struct_field_ptr.struct_ptr.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__INDEX_PTR: {
                                    if (instr->info.index_ptr.array_ptr.val == what_to_replace.val) {
                                        instr->info.index_ptr.array_ptr.val = replace_with.val;
                                    }
                                    if (instr->info.index_ptr.index_val.val == what_to_replace.val) {
                                        instr->info.index_ptr.index_val.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__SUBSLICE: {
                                    if (instr->info.subslice.array_ptr.val == what_to_replace.val) {
                                        instr->info.subslice.array_ptr.val = replace_with.val;
                                    }
                                    if (instr->info.subslice.has_start && instr->info.subslice.start_val.val == what_to_replace.val) {
                                        instr->info.subslice.start_val.val = replace_with.val;
                                    }
                                    if (instr->info.subslice.has_end && instr->info.subslice.end_val.val == what_to_replace.val) {
                                        instr->info.subslice.end_val.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__READ_PTR: {
                                    if (instr->info.read_ptr.ptr.val == what_to_replace.val) {
                                        instr->info.read_ptr.ptr.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__FN_CALL_RETVOID: {
                                    for (size_t sn = 0; sn < instr->info.fn_call_retvoid.args->len; sn++) {
                                        if (instr->info.fn_call_retvoid.args->array[sn].val == what_to_replace.val) {
                                            instr->info.fn_call_retvoid.args->array[sn].val = replace_with.val;
                                        }
                                    }
                                    break;
                                }
                                case IR_INST_TY__FN_CALL_RETVAL: {
                                    for (size_t sn = 0; sn < instr->info.fn_call_retval.args->len; sn++) {
                                        if (instr->info.fn_call_retval.args->array[sn].val == what_to_replace.val) {
                                            instr->info.fn_call_retval.args->array[sn].val = replace_with.val;
                                        }
                                    }
                                    break;
                                }
                                case IR_INST_TY__MATCH_META__TARGET: {
                                    if (instr->info.match_meta__target.target.val == what_to_replace.val) {
                                        instr->info.match_meta__target.target.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__MATCH_META__MATCH: {
                                    if (instr->info.match_meta__match.target.val == what_to_replace.val) {
                                        instr->info.match_meta__match.target.val = replace_with.val;
                                    }
                                    break;
                                }
                                case ENUM_GET_FIELD_PTR: {
                                    if (instr->info.enum_get_field_ptr.enum_src.val == what_to_replace.val) {
                                        instr->info.enum_get_field_ptr.enum_src.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__ENUM_VARIANT_NUMBER_EXTRACT: {
                                    if (instr->info.enum_variant_number_extract.enum_src.val == what_to_replace.val) {
                                        instr->info.enum_variant_number_extract.enum_src.val = replace_with.val;
                                    }
                                    break;
                                }
                                case IR_INST_TY__ENUM_VARIANT_NUMBER_FROM_TYPE:
                                    break;
                                case IR_INST_TY__MAKE_BOX: {
                                    if (instr->info.make_box.src.val == what_to_replace.val) {
                                        instr->info.make_box.src.val = replace_with.val;
                                    }
                                    break;
                                }
                            }
                        }
                    }
                } else {
                    // emit phi as normal
                    IR_temporal_block_phi_record_LIST* args = malloc(sizeof(IR_temporal_block_phi_record_LIST));
                    *args = IR_temporal_block_phi_record_LIST_new();

                    IR_temporal_block_phi_record_LIST_push(args, (IR_temporal_block_phi_record){
                                                               .block = pre_header_block,
                                                               .temp = intake_temporal
                                                           });

                    IR_temporal_block_phi_record_LIST_push(args, (IR_temporal_block_phi_record){
                                                               .block = body_blocks_end,
                                                               .temp = end_temporal
                                                           });

                    // block_end + pre_header merge
                    P_emit_to_block_start(p, header_block_start, (IR_instr){
                                              .ty = IR_INST_TY__PHI,
                                              .info.phi = {
                                                  .dest = header_temp_bindings.array[k].bind,
                                                  .args = args
                                              }
                                          }, (IR_instr_error_info){
                                              .kind = IR_IEI_phi,
                                              .info.phi = {while_kw_span}
                                          });
                }
    }


    P_append_block_with_bindings(p, IR_SSA_bindings_deep_clone(&header_temp_bindings)); // exit
    const size_t exit_block_start = P_get_current_block_index(p);


    P_emit_to_block(p, header_block_end, (IR_instr){
                        .ty = IR_INST_TY__BRANCH,
                        .info.branch = {
                            .cond = condition.temp,
                            .branch_true = body_blocks_start,
                            .branch_false = exit_block_start
                        }
                    }, (IR_instr_error_info){
                        .kind = IR_IEI_branch,
                        .info.branch = {
                            .cmp_expr = condition.span
                        }
                    });
}


void P_get_return_stmt(Parser* p) {
    const Token ret_kw = P_next_token(p);
    if (!Token_cmp(ret_kw, "return")) {
        INTERNAL_ERROR("should be 'return' (from calling this fn)")
    }

    P_require_having_next_token(p, TT_Semicolon);
    const Token nx = P_peek_token(p);
    if (Token_cmp(nx, ";")) {
        P_emit_active_temp_drop_scopes(p);

        // get all scopes, and drop 1by1
        {
            const IR_SSA_binding_LIST* bindings = P_get_current_block_bindings(p);
            for (size_t s = p->compilation_scope.len; s-- > 0;) {
                const P_compilation_scope* sc = &p->compilation_scope.array[s];
                if (sc->is_fn_args_scope) continue;
                for (size_t v = sc->variables.len; v-- > 0;) {
                    if (sc->variables.array[v].is_pattern_binding) continue;
                    for (size_t b = 0; b < bindings->len; b++) {
                        if (
                            bindings->array[b].variable.identifier
                            !=
                            sc->variables.array[v].name.identifier
                        )
                            continue;

                        IR_typeuse* ttype = malloc(sizeof(IR_typeuse));
                        *ttype = sc->variables.array[v].type;

                        P_emit(p, (IR_instr){
                                   .ty = IR_INST_TY__DROP,
                                   .info.drop = {
                                       .var_name = sc->variables.array[v].name,
                                       .dest = bindings->array[b].bind,
                                       .type = ttype
                                   }
                               }, (IR_instr_error_info){
                                   .kind = IR_IEI_drop,
                                   .info.drop = {.span = P_span(p, ret_kw)}
                               });
                        break;
                    }
                }
            }

            // drop args
            if (p->fn_args != NULL) {
                for (size_t n = p->fn_args->len; n-- > 0;) {
                    const IR_fn_arg a = p->fn_args->array[n];
                    for (size_t b = 0; b < bindings->len; b++) {
                        if (bindings->array[b].variable.identifier != a.name.identifier) continue;

                        IR_typeuse* ttype = malloc(sizeof(IR_typeuse));
                        *ttype = a.type;

                        P_emit(p, (IR_instr){
                                   .ty = IR_INST_TY__DROP,
                                   .info.drop = {
                                       .var_name = a.name,
                                       .dest = bindings->array[b].bind,
                                       .type = ttype
                                   }
                               }, (IR_instr_error_info){
                                   .kind = IR_IEI_drop,
                                   .info.drop = {.span = P_span(p, ret_kw)}
                               });
                        break;
                    }
                }
            }
        }

        P_next_token(p);
        P_emit(p, (IR_instr){
                   .ty = IR_INST_TY__RETURN_VOID,
               }, (IR_instr_error_info){
                   .kind = IR_IEI_return_void,
                   .info.return_void = {.span = P_span(p, ret_kw)}
               });
        return;
    }

    P_push_temp_drop_scope(p);
    const IR_temporal_with_span ret = P_get_expr(p);

    const IR_temporal move_dest = P_new_temporal(p);
    P_emit(p, (IR_instr){
               .ty = IR_INST_TY__MOVE,
               .info.move = {
                   .dest = move_dest,
                   .src = ret.temp
               }
           }, (IR_instr_error_info){.kind = IR_IEI_move, .info.move = {.value = ret.span}});
    const IR_temporal_with_span final_out = (IR_temporal_with_span){move_dest, ret.span};
    P_flush_temp_drop_scope(p);
    P_emit_active_temp_drop_scopes(p);


    // get all scopes, and drop 1by1
    {
        const IR_SSA_binding_LIST* bindings = P_get_current_block_bindings(p);
        for (size_t s = p->compilation_scope.len; s-- > 0;) {
            const P_compilation_scope* sc = &p->compilation_scope.array[s];
            if (sc->is_fn_args_scope) continue;
            for (size_t v = sc->variables.len; v-- > 0;) {
                if (sc->variables.array[v].is_pattern_binding) continue;
                for (size_t b = 0; b < bindings->len; b++) {
                    if (
                        bindings->array[b].variable.identifier
                        !=
                        sc->variables.array[v].name.identifier
                    )
                        continue;

                    IR_typeuse* ttype = malloc(sizeof(IR_typeuse));
                    *ttype = sc->variables.array[v].type;

                    P_emit(p, (IR_instr){
                               .ty = IR_INST_TY__DROP,
                               .info.drop = {
                                   .var_name = sc->variables.array[v].name,
                                   .dest = bindings->array[b].bind,
                                   .type = ttype
                               }
                           }, (IR_instr_error_info){
                               .kind = IR_IEI_drop,
                               .info.drop = {.span = P_span(p, ret_kw)}
                           });
                    break;
                }
            }
        }

        // drop args
        if (p->fn_args != NULL) {
            for (size_t n = p->fn_args->len; n-- > 0;) {
                const IR_fn_arg a = p->fn_args->array[n];
                for (size_t b = 0; b < bindings->len; b++) {
                    if (bindings->array[b].variable.identifier != a.name.identifier) continue;

                    IR_typeuse* ttype = malloc(sizeof(IR_typeuse));
                    *ttype = a.type;

                    P_emit(p, (IR_instr){
                               .ty = IR_INST_TY__DROP,
                               .info.drop = {
                                   .dest = bindings->array[b].bind,
                                   .type = ttype,
                                   .var_name = a.name
                               }
                           }, (IR_instr_error_info){
                               .kind = IR_IEI_drop,
                               .info.drop = {.span = P_span(p, ret_kw)}
                           });
                    break;
                }
            }
        }
    }

    P_emit(p, (IR_instr){
               .ty = IR_INST_TY__RETURN,
               .info.return_value = final_out.temp
           }, (IR_instr_error_info){
               .kind = IR_IEI_return_value,
               .info.return_value = {final_out.span}
           });

    P_require_semicolon();
}

/// `a += 6;`
// void P_get_assignment(Parser* p) {
//     const Token origin_name = P_next_token(p);
//     const Identifier name = P_to_identifier(p, origin_name);
//     const TokenSpan name_span = (TokenSpan){*origin_name};
//     const SpannedIdentifier name_spanned = (SpannedIdentifier){name, name_span};
//
//     const IR_temporal dest = P_variable_lookup(p, origin_name, name);
//
//     // bool out_requires_read_ptr = true;
//     const IR_temporal_with_span wrapped_result = P_expr_accesors_wrapper(p, (IR_temporal_with_span){dest, name_span});
//     // const bool is_dest_ptr = dest.val != wrapped_result.temp.val; // && out_requires_read_ptr;
//
//     P_require_having_next_token(p, TT_Equal);
//     const Token assignment_type = P_next_token(p);
//     const TokenSpan assignment_span = (TokenSpan){*assignment_type};
//
//     const IR_temporal_with_span expr = P_get_expr(p);
//
//     P_require_semicolon();
//
//     IR_temporal_with_span out_val = expr;
//     IR_temporal old = {0};
//
//     if (Token_cmp(assignment_type, "+=")) {
//         old = wrapped_result.temp;
//         const IR_temporal rs = P_new_temporal(p);
//         const TokenSpan whole = TS_merge(&name_span, &expr.span);
//         P_emit(p, (IR_instr){
//                    .ty = IR_INST_TY__OP_ADD,
//                    .info.math_cmp_boolean_op = {
//                        .dest = rs,
//                        .src1 = wrapped_result.temp,
//                        .src2 = expr.temp
//                    }
//                }, (IR_instr_error_info){
//                    .kind = IR_IEI_math_operation,
//                    .info.math_operation = {
//                        .v1 = wrapped_result.span,
//                        .v2 = expr.span,
//                        .op = assignment_span,
//                        .whole = whole
//                    }
//                });
//         out_val = (IR_temporal_with_span){rs, expr.span};
//     } else if (Token_cmp(assignment_type, "-=")) {
//         old = wrapped_result.temp;
//         const IR_temporal rs = P_new_temporal(p);
//         const TokenSpan whole = TS_merge(&name_span, &expr.span);
//         P_emit(p, (IR_instr){
//                    .ty = IR_INST_TY__OP_SUB,
//                    .info.math_cmp_boolean_op = {
//                        .dest = rs,
//                        .src1 = wrapped_result.temp,
//                        .src2 = expr.temp
//                    }
//                }, (IR_instr_error_info){
//                    .kind = IR_IEI_math_operation,
//                    .info.math_operation = {
//                        .v1 = wrapped_result.span,
//                        .v2 = expr.span,
//                        .op = assignment_span,
//                        .whole = whole
//                    }
//                });
//         out_val = (IR_temporal_with_span){rs, expr.span};
//     } else if (Token_cmp(assignment_type, "*=")) {
//         old = wrapped_result.temp;
//         const IR_temporal rs = P_new_temporal(p);
//         const TokenSpan whole = TS_merge(&name_span, &expr.span);
//         P_emit(p, (IR_instr){
//                    .ty = IR_INST_TY__OP_MUL,
//                    .info.math_cmp_boolean_op = {
//                        .dest = rs,
//                        .src1 = wrapped_result.temp,
//                        .src2 = expr.temp
//                    }
//                }, (IR_instr_error_info){
//                    .kind = IR_IEI_math_operation,
//                    .info.math_operation = {
//                        .v1 = wrapped_result.span,
//                        .v2 = expr.span,
//                        .op = assignment_span,
//                        .whole = whole
//                    }
//                });
//         out_val = (IR_temporal_with_span){rs, expr.span};
//     } else if (Token_cmp(assignment_type, "/=")) {
//         old = wrapped_result.temp;
//         const IR_temporal rs = P_new_temporal(p);
//         const TokenSpan whole = TS_merge(&name_span, &expr.span);
//         P_emit(p, (IR_instr){
//                    .ty = IR_INST_TY__OP_DIV,
//                    .info.math_cmp_boolean_op = {
//                        .dest = rs,
//                        .src1 = wrapped_result.temp,
//                        .src2 = expr.temp
//                    }
//                }, (IR_instr_error_info){
//                    .kind = IR_IEI_math_operation,
//                    .info.math_operation = {
//                        .v1 = wrapped_result.span,
//                        .v2 = expr.span,
//                        .op = assignment_span,
//                        .whole = whole
//                    }
//                });
//         out_val = (IR_temporal_with_span){rs, expr.span};
//     } else if (Token_cmp(assignment_type, "=")) {
//         old = dest;
//     } else {
//         P_syntax_error(p, assignment_type, SV_from_str("expected one of '=', '+=', '-=', '*=', or '/='"));
//         exit(1);
//     }
//
//     // if (!is_dest_ptr) {
//     //     IR_SSA_binding_LIST* binds = P_get_current_block_bindings(p);
//     //     bool found = false;
//     //     for (size_t n = 0; n < binds->len; n++) {
//     //         if (binds->array[n].variable.identifier == name) {
//     //             found = true;
//     //             break;
//     //         }
//     //     }
//     //     if (found) {
//     //         IR_typeuse* type = malloc(sizeof(IR_typeuse));
//     //         *type = P_variable_type_lookup(p, origin_name, name);
//     //         P_emit(p, (IR_instr){
//     //                    .ty = IR_INST_TY__DROP,
//     //                    .info.drop = {
//     //                        .var_name = name_spanned,
//     //                        .dest = dest,
//     //                        .type = type,
//     //                    }
//     //                }, (IR_instr_error_info){.kind = IR_IEI_none});
//     //     }
//     // }
//
//
//     // if (is_dest_ptr) {
//     //     P_emit(p, (IR_instr){
//     //                .ty = IR_INST_TY__STORE_PTR,
//     //                .info.store_ptr = {
//     //                    .ptr = wrapped_result.temp,
//     //                    .value = out_val.temp
//     //                }
//     //            }, (IR_instr_error_info){
//     //                .kind = IR_IEI_store_ptr,
//     //                .info.store_ptr = {
//     //                    .to = wrapped_result.span,
//     //                    .ptr = out_val.span,
//     //                    .expr = expr.span,
//     //                }
//     //            });
//     // } else
//         {
//         const IR_temporal assign_dest = P_new_temporal(p);
//
//         // P_emit(p, (IR_instr){
//         //            .ty = IR_INST_TY__MOVE,
//         //            .info.move = {
//         //                .dest = move_dest,
//         //                .src = out_val.temp
//         //            }
//         //        }, (IR_instr_error_info){.kind = IR_IEI_move, .info.move = {.value = expr.span}});
//         P_emit(p, (IR_instr) {
//             .ty = IR_INST_TY__ASSIGN,
//             .info.assign = {
//                 .dest = assign_dest,
//                 .old = old,
//                 .new = out_val.temp
//             }
//         }, (IR_instr_error_info){});
//
//         const IR_temporal_with_span final_out = (IR_temporal_with_span){assign_dest, out_val.span};
//
//         IR_SSA_binding_LIST* binds = P_get_current_block_bindings(p);
//         bool found = false;
//         for (size_t n = 0; n < binds->len; n++) {
//             if (binds->array[n].variable.identifier == name) {
//                 found = true;
//                 binds->array[n].bind = final_out.temp;
//                 break;
//             }
//         }
//         if (!found) {
//             IR_SSA_binding_LIST_push(binds, (IR_SSA_binding){
//                 .variable = {name, (TokenSpan){*origin_name}},
//                 .bind = final_out.temp,
//             });
//         }
//     }
//
// }

void P_get_assignment(Parser* p) {
    const Token origin_name = P_next_token(p);
    const Identifier name = P_to_identifier(p, origin_name);
    const TokenSpan name_span = P_span(p, origin_name);
    const IR_temporal dest = P_variable_lookup(p, origin_name, name);
    P_push_temp_drop_scope(p);
    const IR_temporal_with_span wrapped_result = P_expr_accesors_wrapper(p, (IR_temporal_with_span){dest, name_span});
    const bool has_accessors = dest.val != wrapped_result.temp.val;
    P_require_having_next_token(p, TT_Equal);
    const Token assignment_type = P_next_token(p);
    const TokenSpan assignment_span = P_span(p, assignment_type);
    const IR_temporal_with_span expr = P_get_expr(p);
    P_require_semicolon();
    IR_temporal_with_span out_val = expr;
    const IR_temporal old = wrapped_result.temp;
    if (Token_cmp(assignment_type, "+=")) {
        const IR_temporal rs = P_new_temporal(p);
        const TokenSpan whole = TS_merge(&name_span, &expr.span);
        P_emit(p, (IR_instr){
                   .ty = IR_INST_TY__OP_ADD,
                   .info.math_cmp_boolean_op = {
                       .dest = rs,
                       .src1 = wrapped_result.temp,
                       .src2 = expr.temp
                   }
               }, (IR_instr_error_info){
                   .kind = IR_IEI_math_operation,
                   .info.math_operation = {
                       .v1 = wrapped_result.span,
                       .v2 = expr.span,
                       .op = assignment_span,
                       .whole = whole
                   }
               });
        out_val = (IR_temporal_with_span){rs, expr.span};
    } else if (Token_cmp(assignment_type, "-=")) {
        const IR_temporal rs = P_new_temporal(p);
        const TokenSpan whole = TS_merge(&name_span, &expr.span);
        P_emit(p, (IR_instr){
                   .ty = IR_INST_TY__OP_SUB,
                   .info.math_cmp_boolean_op = {
                       .dest = rs,
                       .src1 = wrapped_result.temp,
                       .src2 = expr.temp
                   }
               }, (IR_instr_error_info){
                   .kind = IR_IEI_math_operation,
                   .info.math_operation = {
                       .v1 = wrapped_result.span,
                       .v2 = expr.span,
                       .op = assignment_span,
                       .whole = whole
                   }
               });
        out_val = (IR_temporal_with_span){rs, expr.span};
    } else if (Token_cmp(assignment_type, "*=")) {
        const IR_temporal rs = P_new_temporal(p);
        const TokenSpan whole = TS_merge(&name_span, &expr.span);
        P_emit(p, (IR_instr){
                   .ty = IR_INST_TY__OP_MUL,
                   .info.math_cmp_boolean_op = {
                       .dest = rs,
                       .src1 = wrapped_result.temp,
                       .src2 = expr.temp
                   }
               }, (IR_instr_error_info){
                   .kind = IR_IEI_math_operation,
                   .info.math_operation = {
                       .v1 = wrapped_result.span,
                       .v2 = expr.span,
                       .op = assignment_span,
                       .whole = whole
                   }
               });
        out_val = (IR_temporal_with_span){rs, expr.span};
    } else if (Token_cmp(assignment_type, "/=")) {
        const IR_temporal rs = P_new_temporal(p);
        const TokenSpan whole = TS_merge(&name_span, &expr.span);
        P_emit(p, (IR_instr){
                   .ty = IR_INST_TY__OP_DIV,
                   .info.math_cmp_boolean_op = {
                       .dest = rs,
                       .src1 = wrapped_result.temp,
                       .src2 = expr.temp
                   }
               }, (IR_instr_error_info){
                   .kind = IR_IEI_math_operation,
                   .info.math_operation = {
                       .v1 = wrapped_result.span,
                       .v2 = expr.span,
                       .op = assignment_span,
                       .whole = whole
                   }
               });
        out_val = (IR_temporal_with_span){rs, expr.span};
    } else if (Token_cmp(assignment_type, "=")) {
        // old is already wrapped_result.temp
    } else {
        P_syntax_error(p, assignment_type, SV_from_str("expected one of '=', '+=', '-=', '*=', or '/='"));
        exit(1);
    }
    const IR_temporal assign_dest = P_new_temporal(p);
    P_emit(p, (IR_instr) {
        .ty = IR_INST_TY__ASSIGN,
        .info.assign = {
            .dest = assign_dest,
            .old = old,
            .new = out_val.temp
        }
    }, (IR_instr_error_info){
        .kind = IR_IEI_store_ptr,
        .info.store_ptr = {
            .to = wrapped_result.span,
            .ptr = out_val.span,
            .expr = expr.span,
        }
    });
    if (!has_accessors) {
        const IR_temporal_with_span final_out = (IR_temporal_with_span){assign_dest, out_val.span};
        IR_SSA_binding_LIST* binds = P_get_current_block_bindings(p);
        bool found = false;
        for (size_t n = 0; n < binds->len; n++) {
            if (binds->array[n].variable.identifier == name) {
                found = true;
                binds->array[n].bind = final_out.temp;
                break;
            }
        }
        if (!found) {
            IR_SSA_binding_LIST_push(binds, (IR_SSA_binding){
                .variable = {name, P_span(p, origin_name)},
                .bind = final_out.temp,
            });
        }
    }
    P_flush_temp_drop_scope(p);
}


void P_get_function_call_stmt(Parser* p) {
    P_require_having_next_token(p, TT_Identifier);
    const Token t = P_next_token(p);
    const Identifier name = P_to_identifier(p, t);

    SpannedIdentifier_LIST path_list = SpannedIdentifier_LIST_new();
    SpannedIdentifier_LIST_push(&path_list, (SpannedIdentifier){name, P_span(p, t)});

    while (P_has_next(p) && Token_cmp(P_peek_token(p), "::")) {
        P_next_token(p); // "::"
        P_require_having_next_token(p, TT_Identifier);
        const Token seg_tok = P_next_token(p);
        const Identifier seg_id = P_to_identifier(p, seg_tok);
        SpannedIdentifier_LIST_push(&path_list, (SpannedIdentifier){seg_id, P_span(p, seg_tok)});
    }
    SpannedIdentifier_LIST_shrink(&path_list);
    const TokenSpan name_span = TS_merge(&path_list.array[0].span, &path_list.array[path_list.len - 1].span);

    P_require_having_next_token(p, TT_StartBracket);
    const Token nx = P_next_token(p);
    const bool is_fold = Token_cmp(nx, "!(");
    if (!Token_cmp(nx, "(") && !is_fold) {
        INTERNAL_ERROR("expected '(' or '!(' based on fn_call_stmt being called");
    }

    if (is_fold) {
        P_push_temp_drop_scope(p);
        P_require_having_next_token(p, TT_EndBracket);
        const Token kx = P_peek_token(p);
        if (Token_cmp(kx, ")")) {
            P_next_token(p);
            IR_temporal_LIST* args = malloc(sizeof(IR_temporal_LIST));
            *args = IR_temporal_LIST_new();
            P_emit(p, (IR_instr){
                       .ty = IR_INST_TY__FN_CALL_RETVOID,
                       .info.fn_call_retvoid = {
                           .path = (IR_path){ .array = path_list.array, .len = path_list.len },
                           .span = name_span,
                           .args = args
                       }
                   }, (IR_instr_error_info){
                       .kind = IR_IEI_function_call,
                       .info.function_call = {
                           .name = name_span,
                           .args = NULL,
                           .args_cnt = 0,
                           .whole = TS_merge(&name_span, &(TokenSpan){.sv = *kx, .file_id = p->module_path_id})
                       }
                   });
            P_require_semicolon();
            P_flush_temp_drop_scope(p);
            return;
        }

        const IR_temporal_with_span expr1 = P_get_expr(p);
        P_require_having_next_token(p, TT_EndBracket);
        const Token jx = P_next_token(p);
        if (!Token_cmp(jx, ")") && !Token_cmp(jx, ",")) {
            P_syntax_error(p, jx, SV_from_str("expected either ',' or ')'"));
            exit(1);
        }

        IR_temporal_LIST* args1 = malloc(sizeof(IR_temporal_LIST));
        *args1 = IR_temporal_LIST_new();
        IR_temporal_LIST_push(args1, expr1.temp);
        TokenSpan_LIST args1_spans = TokenSpan_LIST_new();
        TokenSpan_LIST_push(&args1_spans, expr1.span);
        TokenSpan_LIST_shrink(&args1_spans);

        if (Token_cmp(jx, ")")) {
            P_emit(p, (IR_instr){
                       .ty = IR_INST_TY__FN_CALL_RETVOID,
                       .info.fn_call_retvoid = {
                           .path = (IR_path){ .array = path_list.array, .len = path_list.len },
                           .span = name_span,
                           .args = args1
                       }
                   }, (IR_instr_error_info){
                       .kind = IR_IEI_function_call,
                       .info.function_call = {
                           .name = name_span,
                           .args = args1_spans.array,
                           .args_cnt = args1_spans.len,
                           .whole = TS_merge(&name_span, &(TokenSpan){.sv = *jx, .file_id = p->module_path_id})
                       }
                   });
            P_require_semicolon();
            P_flush_temp_drop_scope(p);
            return;
        }

        IR_temporal acc = P_new_temporal(p);
        TokenSpan acc_span = TS_merge(&name_span, &expr1.span);
        SpannedIdentifier* path_copy1 = malloc(sizeof(SpannedIdentifier) * path_list.len);
        memcpy(path_copy1, path_list.array, sizeof(SpannedIdentifier) * path_list.len);

        P_emit(p, (IR_instr){
                   .ty = IR_INST_TY__FN_CALL_RETVAL,
                   .info.fn_call_retval = {
                       .dest = acc,
                       .path = (IR_path){ .array = path_copy1, .len = path_list.len },
                       .span = name_span,
                       .args = args1
                   }
               }, (IR_instr_error_info){
                   .kind = IR_IEI_function_call,
                   .info.function_call = {
                       .name = name_span,
                       .args = args1_spans.array,
                       .args_cnt = args1_spans.len,
                       .whole = acc_span
                   }
               });
        P_track_temp_drop(p, acc, acc_span);

        while (1) {
            const IR_temporal_with_span expr_k = P_get_expr(p);
            P_require_having_next_token(p, TT_EndBracket);
            const Token del = P_next_token(p);
            if (!Token_cmp(del, ")") && !Token_cmp(del, ",")) {
                P_syntax_error(p, del, SV_from_str("expected either ',' or ')'"));
                exit(1);
            }

            const bool is_last = Token_cmp(del, ")");
            IR_temporal_LIST* args_k = malloc(sizeof(IR_temporal_LIST));
            *args_k = IR_temporal_LIST_new();
            IR_temporal_LIST_push(args_k, acc);
            IR_temporal_LIST_push(args_k, expr_k.temp);

            TokenSpan_LIST args_k_spans = TokenSpan_LIST_new();
            TokenSpan_LIST_push(&args_k_spans, acc_span);
            TokenSpan_LIST_push(&args_k_spans, expr_k.span);
            TokenSpan_LIST_shrink(&args_k_spans);

            SpannedIdentifier* path_copy_k = malloc(sizeof(SpannedIdentifier) * path_list.len);
            memcpy(path_copy_k, path_list.array, sizeof(SpannedIdentifier) * path_list.len);

            if (is_last) {
                P_emit(p, (IR_instr){
                           .ty = IR_INST_TY__FN_CALL_RETVOID,
                           .info.fn_call_retvoid = {
                               .path = (IR_path){ .array = path_copy_k, .len = path_list.len },
                               .span = name_span,
                               .args = args_k
                           }
                       }, (IR_instr_error_info){
                           .kind = IR_IEI_function_call,
                           .info.function_call = {
                               .name = name_span,
                               .args = args_k_spans.array,
                               .args_cnt = args_k_spans.len,
                               .whole = TS_merge(&name_span, &(TokenSpan){.sv = *del, .file_id = p->module_path_id})
                           }
                       });
                SpannedIdentifier_LIST_free(&path_list);
                P_require_semicolon();
                P_flush_temp_drop_scope(p);
                return;
            }

            const IR_temporal next_acc = P_new_temporal(p);
            const TokenSpan next_span = TS_merge(&name_span, &expr_k.span);
            P_emit(p, (IR_instr){
                       .ty = IR_INST_TY__FN_CALL_RETVAL,
                       .info.fn_call_retval = {
                           .dest = next_acc,
                           .path = (IR_path){ .array = path_copy_k, .len = path_list.len },
                           .span = name_span,
                           .args = args_k
                       }
                   }, (IR_instr_error_info){
                       .kind = IR_IEI_function_call,
                       .info.function_call = {
                           .name = name_span,
                           .args = args_k_spans.array,
                           .args_cnt = args_k_spans.len,
                           .whole = next_span
                       }
                   });
            P_track_temp_drop(p, next_acc, next_span);
            acc = next_acc;
            acc_span = next_span;
        }
    }

    P_push_temp_drop_scope(p);
    IR_temporal_LIST* args = malloc(sizeof(IR_temporal_LIST));
    *args = IR_temporal_LIST_new();
    TokenSpan_LIST args_spans = TokenSpan_LIST_new();

    TokenSpan end_span;
    while (1) {
        P_require_having_next_token(p, TT_EndBracket);
        const Token kx = P_peek_token(p);
        if (Token_cmp(kx, ")")) {
            P_next_token(p);
            end_span = P_span(p, kx);
            break;
        }

        const IR_temporal_with_span expr = P_get_expr(p);
        IR_temporal_LIST_push(args, expr.temp);
        TokenSpan_LIST_push(&args_spans, expr.span);

        P_require_having_next_token(p, TT_EndBracket);
        const Token jx = P_next_token(p);
        if (Token_cmp(jx, ")")) {
            end_span = P_span(p, jx);
            break;
        }

        if (!Token_cmp(jx, ",")) {
            P_syntax_error(p, jx, SV_from_str("expected either ',' or ')'"));
            exit(1);
        }
    }

    TokenSpan_LIST_shrink(&args_spans);
    P_emit(p, (IR_instr){
               .ty = IR_INST_TY__FN_CALL_RETVOID,
               .info.fn_call_retvoid = {
                   .path = (IR_path){ .array = path_list.array, .len = path_list.len },
                   .span = name_span,
                   .args = args
               }
           }, (IR_instr_error_info){
               .kind = IR_IEI_function_call,
               .info.function_call = {
                   .name = name_span,
                   .args = args_spans.array,
                   .args_cnt = args_spans.len,
                   .whole = TS_merge(&name_span, &end_span)
               }
           });

    P_require_semicolon();
    P_flush_temp_drop_scope(p);
}

Pattern* P_get_pattern(Parser* p) {
    P_require_having_next_token(p, TT_Identifier); // or literal/bracket
    Token t = P_next_token(p);

    Pattern* pat = malloc(sizeof(Pattern));

    const TokenSpan start_span = P_span(p, t);
    pat->span = start_span;

    if (Token_cmp(t, "_")) {
        pat->kind = PAT_WILDCARD;
        return pat;
    }

    if (t->start[0] == '\'') {
        int64_t val;
        P_parse_char_literal(p, t, &val);
        pat->kind = PAT_LITERAL_INT;
        pat->info.int_literal_val = val;
        return pat;
    }

    const bool is_negative = Token_cmp(t, "-");
    if (is_negative) {
        P_require_having_next_token(p, TT_Identifier);
        t = P_next_token(p); // consume the minus sign, get the number
        pat->span = TS_merge(&start_span, &(TokenSpan){.sv = *t, .file_id = p->module_path_id});
    }

    // Check if it's a literal (integer, true/false, etc.)
    if (isdigit(t->start[0]) || Token_cmp(t, "true") || Token_cmp(t, "false")) {
        bool found_dot = false;
        for (size_t n = 1; n < t->len; n++) {
            if (t->start[n] == '.') {
                found_dot = true;
                break;
            }
        }
        if (found_dot) {
            pat->kind = PAT_LITERAL_FLOAT;
            float64_t v = EX_token_to_float(p, t);
            if (is_negative) {
                v = -v;
            }
            pat->info.float_literal_val = v;
        } else {
            pat->kind = PAT_LITERAL_INT;
            if (Token_cmp(t, "true")) {
                pat->info.int_literal_val = 1;
            } else if (Token_cmp(t, "false")) {
                pat->info.int_literal_val = 0;
            } else {
                int64_t v = EX_token_to_int(p, t);
                if (is_negative) {
                    v *= -1;
                }
                pat->info.int_literal_val = v;
            }
        }
        return pat;
    }

    // Check if it's an enum variant path (e.g., Option :: Some)
    if (P_has_next(p) && Token_cmp(P_peek_token(p), "::")) {
        P_next_token(p); // consume "::"
        const Token var_token = P_next_token(p);

        pat->kind = PAT_VARIANT;
        pat->info.variant = (Pattern_Variant){
            .enum_name = (SpannedIdentifier){P_to_identifier(p, t), P_span(p, t)},
            .variant_name = (SpannedIdentifier){P_to_identifier(p, var_token), P_span(p, var_token)},
            .sub_patterns = Pattern_LIST_new(),
        };

        // Check for payload like Some(x) or Some(10)
        if (P_has_next(p) && Token_cmp(P_peek_token(p), "(")) {
            P_next_token(p); // consume '('

            while (1) {
                if (!P_has_next(p)) break;
                if (Token_cmp(P_peek_token(p), ")")) break;
                const Pattern* pt = P_get_pattern(p);
                Pattern_LIST_push(&pat->info.variant.sub_patterns, *pt);

                if (!P_has_next(p)) break;
                if (Token_cmp(P_peek_token(p), ")")) break;

                P_require_next_be(p, TT_Comma, SV_from_str_len(",", 1));
            }

            P_require_next_be(p, TT_EndBracket, SV_from_str(")"));
        }
        return pat;
    }

    // Otherwise, treat any standalone identifier as a NEW binding (e.g., `x`)
    pat->kind = PAT_BINDING;
    const Identifier bind_identf = P_to_identifier(p, t);
    {
        const IR_SSA_binding_LIST* bl = P_get_current_block_bindings(p);
        for (size_t n = 0; n < bl->len; n++) {
            if(bl->array[n].variable.identifier == bind_identf) {
                P_syntax_error(p, t, SV_from_str_len("match binding cannot shadow local variable", 42));
                for (size_t k = 0; k < bl->len; k++) {
                    printf("-> '"SV_format"'\n", SV_v_args(bl->array[k].variable.span.sv));
                }
                exit(1);
            }
        }
    }
    pat->info.binding.name = (SpannedIdentifier){.identifier = bind_identf, .span = P_span(p, t)};
    pat->info.binding.temp = P_new_temporal(p);
    return pat;
}








IR_temporal P_match_partial_case_eval(Parser* restrict p, const Pattern pat, const IR_temporal in_value_temp,
                                      const TokenSpan in_value_span, const TokenSpan match_kw,
                                      P_match_branch_patch_LIST* restrict patches, const size_t case_nth) {
    const size_t block = P_get_current_block_index(p);

    switch (pat.kind) {
        case PAT_LITERAL_INT: {
            const IR_temporal lit = P_new_temporal(p);
            P_emit_to_block(p, block, (IR_instr){
                                .ty = IR_INST_TY__CONST_INT,
                                .info.const_int = {.dest = lit, .val = pat.info.int_literal_val}
                            }, (IR_instr_error_info){
                                .kind = IR_IEI_literal,
                                .info.literal = pat.span
                            });

            const IR_temporal cmp = P_new_temporal(p);
            P_emit_to_block(p, block, (IR_instr){
                                .ty = IR_INST_TY__OP_CMP_EQ,
                                .info.math_cmp_boolean_op = {
                                    .dest = cmp,
                                    .src1 = in_value_temp,
                                    .src2 = lit
                                }
                            }, (IR_instr_error_info){
                                .kind = IR_IEI_math_operation,
                                .info.math_operation = {
                                    .v1 = in_value_span,
                                    .v2 = pat.span,
                                    .op = match_kw,
                                    .whole = match_kw,
                                }
                            });

            return cmp;
        }
        case PAT_LITERAL_FLOAT: {
            const IR_temporal lit = P_new_temporal(p);
            P_emit_to_block(p, block, (IR_instr){
                                .ty = IR_INST_TY__CONST_FLOAT,
                                .info.const_float = {.dest = lit, .val = pat.info.float_literal_val}
                            }, (IR_instr_error_info){
                                .kind = IR_IEI_literal,
                                .info.literal = pat.span
                            });

            const IR_temporal cmp = P_new_temporal(p);
            P_emit_to_block(p, block, (IR_instr){
                                .ty = IR_INST_TY__OP_CMP_EQ,
                                .info.math_cmp_boolean_op = {
                                    .dest = cmp,
                                    .src1 = in_value_temp,
                                    .src2 = lit
                                }
                            }, (IR_instr_error_info){
                                .kind = IR_IEI_math_operation,
                                .info.math_operation = {
                                    .v1 = in_value_span,
                                    .v2 = pat.span,
                                    .op = match_kw,
                                    .whole = match_kw,
                                }
                            });

            return cmp;
        }
        case PAT_BINDING: {
            // P_emit_to_block(p, block, (IR_instr){
            //                     .ty = IR_INST_TY__MOVE,
            //                     .info.move = {.src = in_value_temp, .dest = pat.info.binding.temp}
            //                 }, (IR_instr_error_info){
            //                     .kind = IR_IEI_move,
            //                     .info.move = {
            //                         .value = in_value_span
            //                     }
            //                 });
            IR_SSA_binding_LIST* bindings = P_get_current_block_bindings(p);
            IR_SSA_binding_LIST_push(bindings, (IR_SSA_binding){
                                         .variable = pat.info.binding.name,
                                         .bind = in_value_temp, // pat.info.binding.temp,
                                         .is_pattern_binding = true,
                                     });
            if (p->compilation_scope.len > 0) {
                P_variable_record_LIST* l = &p->compilation_scope.array[p->compilation_scope.len - 1].variables;
                P_variable_record_LIST_push(l, (P_variable_record){
                                                .name = pat.info.binding.name,
                                                .is_pattern_binding = true,
                                            });
            }
            return (IR_temporal){0};
        }
        case PAT_VARIANT: {
            const SpannedIdentifier enum_name = pat.info.variant.enum_name;
            const SpannedIdentifier variant_name = pat.info.variant.variant_name;

            const IR_temporal v1 = P_new_temporal(p);
            const IR_temporal v2 = P_new_temporal(p);

            P_emit(p, (IR_instr){
                                .ty = IR_INST_TY__ENUM_VARIANT_NUMBER_EXTRACT,
                                .info.enum_variant_number_extract = {
                                    .dest = v1,
                                    .enum_src = in_value_temp
                                }
                            }, (IR_instr_error_info){.kind = IR_IEI_none});

            P_emit(p, (IR_instr){
                                .ty = IR_INST_TY__ENUM_VARIANT_NUMBER_FROM_TYPE,
                                .info.enum_variant_number_from_type = {
                                    .dest = v2,
                                    .enum_src = in_value_temp,
                                    .enum_name = enum_name,
                                    .variant_name = variant_name
                                }
                            }, (IR_instr_error_info){.kind = IR_IEI_none});

            const IR_temporal variant_num_cmp_rs = P_new_temporal(p);
            P_emit(p, (IR_instr){
                                .ty = IR_INST_TY__OP_CMP_EQ,
                                .info.math_cmp_boolean_op = {
                                    .dest = variant_num_cmp_rs,
                                    .src1 = v1,
                                    .src2 = v2,
                                }
                            }, (IR_instr_error_info){.kind = IR_IEI_none});

            if (pat.info.variant.sub_patterns.len == 0) {
                return variant_num_cmp_rs;
            }

            P_append_block_with_bindings(p, IR_SSA_bindings_deep_clone(P_get_current_block_bindings(p)));
            const size_t vn_true_block = P_get_current_block_index(p);

            // here a branch will go
            P_match_branch_patch_LIST_push(patches, (P_match_branch_patch){
                                               .block = block,
                                               .br_rs = variant_num_cmp_rs,
                                               .case_nth = case_nth,
                                               .true_block = vn_true_block
                                           });

            IR_temporal ot = {0};
            const Pattern_LIST pl = pat.info.variant.sub_patterns;
            for (size_t n = 0; n < pl.len; n++) {
                const IR_temporal exprt_val = P_new_temporal(p);

                const TokenSpan field_span = pl.array[n].span.sv.start != NULL ? pl.array[n].span : pat.span;
                // P_emit_to_block(p, vn_true_block, (IR_instr){
                P_emit(p, (IR_instr){
                                    .ty = ENUM_GET_FIELD_PTR,
                                    .info.enum_get_field_ptr = {
                                        .dest = exprt_val,
                                        .enum_src = in_value_temp,
                                        .enum_name = enum_name,
                                        .variant_name = variant_name,
                                        .value_nth = n
                                    }
                                }, (IR_instr_error_info){
                                    .kind = IR_IEI_enum_get_field_ptr,
                                    .info.enum_get_field_ptr = {
                                        .whole = field_span
                                    }
                                });

                const IR_temporal nx = P_match_partial_case_eval(p, pl.array[n], exprt_val, pl.array[n].span, match_kw,
                                                                 patches, case_nth);

                if (n + 1 != pl.len && nx.val != 0) {
                    const size_t current_block = P_get_current_block_index(p);

                    P_append_block_with_bindings(p, IR_SSA_bindings_deep_clone(P_get_current_block_bindings(p)));
                    const size_t true_block = P_get_current_block_index(p);

                    // here a branch will go
                    P_match_branch_patch_LIST_push(patches, (P_match_branch_patch){
                                                       .block = current_block,
                                                       .br_rs = nx,
                                                       .case_nth = case_nth,
                                                       .true_block = true_block
                                                   });
                } else {
                    ot = nx;
                }


            }

            // // if sub-patterns were just bindings/wildcards, ot.val will be 0.
            // if (ot.val == 0) {
            //     return variant_num_cmp_rs;
            // }


            return ot;
        }
        case PAT_WILDCARD: {
            return (IR_temporal){0};
        }
    }
    UNREACHABLE()
}


void P_get_match_stmt(Parser* p) {
    const Token match_kw_token = P_next_token(p); // consume "match"
    const TokenSpan match_kw = P_span(p, match_kw_token);

    bool is_mut = false;
    if (P_has_next(p) && Token_cmp(P_peek_token(p), "mut")) {
        P_next_token(p); // consume "mut"
        is_mut = true;
    }

    P_push_temp_drop_scope(p);
    const IR_temporal_with_span raw_target = P_get_expr(p);
    IR_temporal_with_span target;

    if (
        p->func_scope_blocks->len > 0 &&
        p->func_scope_blocks->array[p->func_scope_blocks->len-1].instructions.len > 0 &&
        (
            (
                p->func_scope_blocks->array[p->func_scope_blocks->len-1].instructions.array[p->func_scope_blocks->array[p->func_scope_blocks->len-1].instructions.len-1].ty == IR_INST_TY__INDEX_PTR &&
                p->func_scope_blocks->array[p->func_scope_blocks->len-1].instructions.array[p->func_scope_blocks->array[p->func_scope_blocks->len-1].instructions.len-1].info.index_ptr.dest.val == raw_target.temp.val
            ) ||
            (
                p->func_scope_blocks->array[p->func_scope_blocks->len-1].instructions.array[p->func_scope_blocks->array[p->func_scope_blocks->len-1].instructions.len-1].ty == IR_INST_TY__GET_STRUCT_FIELD_PTR &&
                p->func_scope_blocks->array[p->func_scope_blocks->len-1].instructions.array[p->func_scope_blocks->array[p->func_scope_blocks->len-1].instructions.len-1].info.get_struct_field_ptr.dest.val == raw_target.temp.val
            )
        )
    ) {
        target = raw_target;
    } else {
        target = (IR_temporal_with_span) {.temp = P_new_temporal(p), .span = raw_target.span};

        P_emit(p, (IR_instr) {
        .ty = IR_INST_TY__REF_OF,
        .info.ref_of = {
            .dest = target.temp,
            .src = raw_target.temp,
            .is_mut = is_mut
        }
    }, (IR_instr_error_info) {
        .kind = IR_IEI_ref_of,
        .info.ref_of = {
           .value = raw_target.span,
           .is_from_match = true,
           .match_kw = match_kw
        },
    });
    }

    // const IR_temporal_with_span target = (IR_temporal_with_span) {.temp = P_new_temporal(p), .span = raw_target.span};





    // P_emit(p, (IR_instr) {
    //     .ty = IR_INST_TY__MOVE,
    //     .info.move = {
    //         .dest = target.temp,
    //         .src = raw_target.temp
    //     }
    // }, (IR_instr_error_info) {
    //     .kind = IR_IEI_move,
    //     .info.move = {
    //         .value = raw_target.span
    //     }
    // });


    P_emit(p, (IR_instr){
              .ty = IR_INST_TY__MATCH_META__TARGET,
              .info.match_meta__target = {.target = target.temp, .is_mut = is_mut}
          }, (IR_instr_error_info){
               .kind = IR_IEI__MATCH_META__target,
               .info.match_meta__target = {.expr = target.span}
           });



    const size_t match_start_block = P_get_current_block_index(p);
    const IR_SSA_binding_LIST base_bindings = IR_SSA_bindings_deep_clone(P_get_current_block_bindings(p));

    P_require_next_be(p, TT_StartCurlyBracket, SV_from_str_len("{", 1));

    P_match_arm_info_LIST arms = P_match_arm_info_LIST_new();
    P_match_branch_patch_LIST patches = P_match_branch_patch_LIST_new();

    bool first = true;

    while (1) {
        P_require_having_next_token(p, TT_EndCurlyBracket);
        if (Token_cmp(P_peek_token(p), "}")) {
            P_next_token(p);
            break;
        }

        if (!first) {
            P_append_block_with_bindings(p, IR_SSA_bindings_deep_clone(&base_bindings));
        } else {
            first = false;
        }



        Pattern* pat = P_get_pattern(p); // here for some reasons current bindings contain prev binds


        const Token arrow = P_next_token(p);
        if (!Token_cmp(arrow, "=>")) {
            P_syntax_error(p, arrow, SV_from_str("expected '=>'"));
            exit(1);
        }




        const size_t pre_branch_block = P_get_current_block_index(p);

        P_compilation_scope_LIST_push(&p->compilation_scope, (P_compilation_scope){
                                          .variables = P_variable_record_LIST_new(),
                                      });

        const IR_temporal out = P_match_partial_case_eval(p, *pat, target.temp, target.span, match_kw,
                                                          &patches, arms.len);

        const size_t final_eval_block = P_get_current_block_index(p);

        P_append_block_with_bindings(p, IR_SSA_bindings_deep_clone(P_get_current_block_bindings(p)));

        const size_t start_block = P_get_current_block_index(p);

        P_get_code_section(p);

        P_compilation_scope* arm_scope = P_compilation_scope_LIST_pop(&p->compilation_scope);
        P_variable_record_LIST_free(&arm_scope->variables);

        const size_t arm_end_block = P_get_current_block_index(p);
        const bool terminated = P_block_is_terminated(p, arm_end_block);
        const IR_SSA_binding_LIST arm_bindings = IR_SSA_bindings_deep_clone(P_get_current_block_bindings(p));

        P_match_arm_info_LIST_push(&arms, (P_match_arm_info){
                                       .cond_temp = out,
                                       .is_unconditional = pat->kind == PAT_WILDCARD || pat->kind == PAT_BINDING, //out.val == 0,
                                       .pre_branch_block = pre_branch_block,
                                       .final_eval_block = final_eval_block,
                                       .start_block = start_block,
                                       .end_block = arm_end_block,
                                       .bindings = arm_bindings,
                                       .terminated = terminated,
                                       .pat = pat,
                                   });

        if (P_has_next(p) && Token_cmp(P_peek_token(p), ",")) {
            P_next_token(p);
        }
    }

    if (arms.len == 0) {
        P_syntax_error(p, match_kw_token, SV_from_str_len("match without cases", 19));
        exit(1);
    }

    P_append_block(p);
    const size_t after_block = P_get_current_block_index(p);

    IR_SSA_binding_LIST merged_bindings = IR_SSA_binding_LIST_new();


    size_t_LIST fallback_blocks = size_t_LIST_new();
    bool hit_unconditional = false;

    for (size_t i = 0; i < arms.len; i++) {
        const size_t false_target = (i + 1 < arms.len) ? arms.array[i + 1].pre_branch_block : after_block;

        if (arms.array[i].is_unconditional) {
            // Wildcards/Bindings always hit their start block unconditionally
            P_emit_to_block(p, arms.array[i].pre_branch_block, (IR_instr){
                                .ty = IR_INST_TY__JUMP,
                                .info.jump = {.block = arms.array[i].start_block}
                            }, (IR_instr_error_info){.kind = IR_IEI_none});
            hit_unconditional = true;
            break; // Any code after a wildcard is unreachable anyway!
        } else if (arms.array[i].cond_temp.val == 0) {
            P_emit_to_block(p, arms.array[i].final_eval_block, (IR_instr){
                .ty = IR_INST_TY__JUMP,
                .info.jump = {.block = arms.array[i].start_block}
            }, (IR_instr_error_info){.kind = IR_IEI_none});
        } else {
            // Emit the conditional branch using our stored cond_temp
            P_emit_to_block(p, arms.array[i].final_eval_block, (IR_instr){
                                .ty = IR_INST_TY__BRANCH,
                                .info.branch = {
                                    .cond = arms.array[i].cond_temp,
                                    .branch_true = arms.array[i].start_block,
                                    .branch_false = false_target,
                                    .false_is_unreachable = (i + 1 == arms.len),
                                }
                            }, (IR_instr_error_info){.kind = IR_IEI_branch, .info.branch = {.cmp_expr = match_kw}});
            if (i + 1 == arms.len) {
                size_t_LIST_push(&fallback_blocks, arms.array[i].final_eval_block);
            }
        }
    }


    for (size_t n=0; n < patches.len; n++) {
        const P_match_branch_patch pt = patches.array[n];
        const size_t false_block = (pt.case_nth + 1 == arms.len) ? after_block : arms.array[pt.case_nth+1].pre_branch_block;
        P_emit_to_block(p, pt.block, (IR_instr) {
            .ty = IR_INST_TY__BRANCH,
            .info.branch = {
                .cond = pt.br_rs,
                .branch_true = pt.true_block,
                .branch_false = false_block,
                .false_is_unreachable = (pt.case_nth + 1 == arms.len),
            }
        }, (IR_instr_error_info){});

        if (!hit_unconditional && pt.case_nth + 1 == arms.len) {
            bool already_seen = false;
            for (size_t f = 0; f < fallback_blocks.len; f++) {
                if (fallback_blocks.array[f] == pt.block) {
                    already_seen = true;
                    break;
                }
            }
            if (!already_seen) {
                size_t_LIST_push(&fallback_blocks, pt.block);
            }
        }
    }

    const bool has_fallback_edge = fallback_blocks.len > 0;


    size_t non_terminated_count = 0;

    for (size_t i = 0; i < arms.len; i++) {
        if (!arms.array[i].terminated) {
            non_terminated_count++;
            P_emit_to_block(p, arms.array[i].end_block, (IR_instr){
                                .ty = IR_INST_TY__JUMP,
                                .info.jump = {after_block}
                            }, (IR_instr_error_info){.kind = IR_IEI_none});
        }
    }

    // if all are terminated it means you will never return to the after block, therefore the PHI merger does not make sense
    if (non_terminated_count > 0) {
        for (size_t b = 0; b < base_bindings.len; b++) {
            const IR_SSA_binding base_bind = base_bindings.array[b];

            IR_temporal first_val = {0};
            bool all_same = true;
            bool initialized = false;

            for (size_t i = 0; i < arms.len; i++) {
                if (arms.array[i].terminated) continue;

                IR_temporal arm_val = base_bind.bind;
                for (size_t k = 0; k < arms.array[i].bindings.len; k++) {
                    if (arms.array[i].bindings.array[k].variable.identifier == base_bind.variable.identifier) {
                        arm_val = arms.array[i].bindings.array[k].bind;
                        break;
                    }
                }

                if (!initialized) {
                    first_val = arm_val;
                    initialized = true;
                } else if (arm_val.val != first_val.val) {
                    all_same = false;
                }
            }

            if (all_same && (!has_fallback_edge || first_val.val == base_bind.bind.val)) {
                IR_SSA_binding_LIST_push(&merged_bindings, (IR_SSA_binding){
                                             .variable = base_bind.variable,
                                             .bind = first_val
                                         });
            } else {
                const IR_temporal phi = P_new_temporal(p);
                IR_temporal_block_phi_record_LIST* phi_args = malloc(sizeof(IR_temporal_block_phi_record_LIST));
                *phi_args = IR_temporal_block_phi_record_LIST_new();

                for (size_t i = 0; i < arms.len; i++) {
                    if (arms.array[i].terminated) continue;

                    IR_temporal arm_val = base_bind.bind;
                    for (size_t k = 0; k < arms.array[i].bindings.len; k++) {
                        if (arms.array[i].bindings.array[k].variable.identifier == base_bind.variable.identifier) {
                            arm_val = arms.array[i].bindings.array[k].bind;
                            break;
                        }
                    }

                    IR_temporal_block_phi_record_LIST_push(phi_args, (IR_temporal_block_phi_record){
                                                               .block = arms.array[i].end_block,
                                                               .temp = arm_val
                                                           });
                }

                // ADD THE FALLBACK BLOCKS IF THEY REACH AFTER_BLOCK
                for (size_t f = 0; f < fallback_blocks.len; f++) {
                    IR_temporal_block_phi_record_LIST_push(phi_args, (IR_temporal_block_phi_record){
                        .block = fallback_blocks.array[f],
                        .temp = base_bind.bind
                    });
                }

                P_emit(p, (IR_instr){
                           .ty = IR_INST_TY__PHI,
                           .info.phi = {
                               .dest = phi,
                               .args = phi_args
                           }
                       }, (IR_instr_error_info){
                           .kind = IR_IEI_phi,
                           .info.phi = {base_bind.variable.span}
                       });

                IR_SSA_binding_LIST_push(&merged_bindings, (IR_SSA_binding){
                                             .variable = base_bind.variable,
                                             .bind = phi
                                         });
            }
        }
    }

    size_t_LIST_free(&fallback_blocks);

    IR_SSA_binding_LIST* cur_bindings = P_get_current_block_bindings(p);
    IR_SSA_binding_LIST_free(cur_bindings);
    *cur_bindings = merged_bindings;


    Pattern_LIST patterns = Pattern_LIST_new_with_capacity(arms.len);
    for (size_t n = 0; n < arms.len; n++) {
        Pattern_LIST_push(&patterns, *arms.array[n].pat);
    }
    P_emit(p, (IR_instr){
               .ty = IR_INST_TY__MATCH_META__MATCH,
               .info.match_meta__match = {
                   .target = target.temp,
                   .patterns = patterns
               }
           }, (IR_instr_error_info){
               .kind = IR_IEI__MATCH_META__match,
               .info.match_meta__match = {
                   .target_expr = target.span,
                   .match_kw = match_kw
               }
           });

    P_match_arm_info_LIST_free(&arms);
    if (non_terminated_count > 0) {
        P_flush_temp_drop_scope(p);
    } else {
        P_discard_temp_drop_scope(p);
    }
}

static bool P_stmt_is_chained_expr_stmt(Parser* p) {
    const size_t saved_pos = p->positioner.pos;

    if (!P_has_next(p)) {
        p->positioner.pos = saved_pos;
        return false;
    }
    P_next_token(p); // first identifier

    bool had_namespace = false;
    while (P_has_next(p) && Token_cmp(P_peek_token(p), "::")) {
        had_namespace = true;
        P_next_token(p); // "::"
        if (!P_has_next(p)) {
            p->positioner.pos = saved_pos;
            return false;
        }
        const Token seg = P_next_token(p);
        if (Token_cmp(seg, "<")) {
            p->positioner.pos = saved_pos;
            return false;
        }
    }

    if (P_has_next(p) && (Token_cmp(P_peek_token(p), "(") || Token_cmp(P_peek_token(p), "!("))) {
        P_next_token(p); // "(" or "!("
        size_t depth = 1;
        while (P_has_next(p) && depth > 0) {
            const Token tok = P_next_token(p);
            if (Token_cmp(tok, "(") || Token_cmp(tok, "!(")) {
                depth++;
            } else if (Token_cmp(tok, ")")) {
                depth--;
            }
        }
        const bool is_chained = depth == 0 && P_has_next(p) &&
                                (Token_cmp(P_peek_token(p), ".") || Token_cmp(P_peek_token(p), "["));
        p->positioner.pos = saved_pos;
        return is_chained;
    }

    if (!had_namespace) {
        while (P_has_next(p)) {
            const Token nx = P_peek_token(p);
            if (Token_cmp(nx, ".")) {
                P_next_token(p); // "."
                if (!P_has_next(p)) break;
                const Token field = P_next_token(p);
                if (!P_is_valid_identifier(field)) break;
                if (P_has_next(p) && (Token_cmp(P_peek_token(p), "(") || Token_cmp(P_peek_token(p), "<"))) {
                    p->positioner.pos = saved_pos;
                    return true;
                }
            } else if (Token_cmp(nx, "[")) {
                P_next_token(p); // "["
                size_t depth = 1;
                while (P_has_next(p) && depth > 0) {
                    const Token tok = P_next_token(p);
                    if (Token_cmp(tok, "[")) {
                        depth++;
                    } else if (Token_cmp(tok, "]")) {
                        depth--;
                    }
                }
                if (depth != 0) break;
            } else {
                break;
            }
        }
    }

    p->positioner.pos = saved_pos;
    return false;
}

void P_get_stmt(Parser* p) {
    P_require_having_next_token(p, TT_Semicolon);

    const Token pt = P_peek_token(p);
    if (Token_cmp(pt, ";")) {
        return;
    }

    if (Token_cmp(pt, "if")) {
        P_get_if_stmt(p);
        return;
    }

    if (Token_cmp(pt, "while")) {
        P_get_while_stmt(p);
        return;
    }

    if (Token_cmp(pt, "return")) {
        P_get_return_stmt(p);
        return;
    }

    if (Token_cmp(pt, "match")) {
        P_get_match_stmt(p);
        return;
    }

    if (Token_cmp(pt, "mut")) {
        P_get_var_dec_stmt(p);
        return;
    }

    // do a two token lookahead
    const size_t p_pos = p->positioner.pos;

    P_next_token(p);
    const Token t2 = P_next_token(p);

    p->positioner.pos = p_pos;

    if (Token_cmp(t2, "<")) {
        // type
        P_get_var_dec_stmt(p);
        return;
    }

    if (P_stmt_is_chained_expr_stmt(p)) {
        P_push_temp_drop_scope(p);
        P_get_expr(p);
        P_require_semicolon()
        P_flush_temp_drop_scope(p);
        return;
    }

    if (Token_cmp(t2, "(") || Token_cmp(t2, "!(")) {
        // function call
        P_get_function_call_stmt(p);
        return;
    }

    if (Token_cmp(t2, "::")) {
        const size_t scan_pos = p->positioner.pos;
        P_next_token(p); // first identifier
        bool is_fn_call = false;
        while (P_has_next(p) && Token_cmp(P_peek_token(p), "::")) {
            P_next_token(p); // "::"
            if (!P_has_next(p)) break;
            const Token seg = P_next_token(p);
            if (Token_cmp(seg, "<")) {
                break;
            }
        }
        if (P_has_next(p) && (Token_cmp(P_peek_token(p), "(") || Token_cmp(P_peek_token(p), "!("))) {
            is_fn_call = true;
        }
        p->positioner.pos = scan_pos;
        if (is_fn_call) {
            P_get_function_call_stmt(p);
            return;
        }
    }

    if (
        Token_cmp(t2, "+=") || Token_cmp(t2, "-=") || Token_cmp(t2, "*=") || Token_cmp(t2, "/=") ||
        Token_cmp(t2, "=") ||
        Token_cmp(t2, ".") || Token_cmp(t2, "[") // accessors
    ) {
        P_get_assignment(p);
        return;
    }

    P_get_var_dec_stmt(p);
}

void P_get_code_section(Parser* p) {
    P_require_next_be(p, TT_StartCurlyBracket, SV_from_str_len("{", 1));

    P_compilation_scope_LIST_push(&p->compilation_scope, (P_compilation_scope){
                                      .variables = P_variable_record_LIST_new(),
                                  });

    while (1) {
        P_require_having_next_token(p, TT_EndCurlyBracket);
        if (Token_cmp(P_peek_token(p), "}")) {
            break;
        }

        P_get_stmt(p);
    }

    P_compilation_scope* pop = P_compilation_scope_LIST_pop(&p->compilation_scope);

    if (
        p->func_scope_blocks->len > 0 &&
        p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.len > 0 &&
        (
            p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.array[
                p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.len - 1].ty ==
            IR_INST_TY__RETURN
            ||
            p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.array[
                p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.len - 1].ty ==
            IR_INST_TY__RETURN_VOID
        )) {
        // not
    } else {
        IR_SSA_binding_LIST* bindings = P_get_current_block_bindings(p);
        for (size_t v = pop->variables.len; v-- > 0;) {
            if (pop->variables.array[v].is_pattern_binding) continue;
            for (size_t b = 0; b < bindings->len; b++) {
                if (bindings->array[b].variable.identifier != pop->variables.array[v].name.identifier) continue;

                IR_typeuse* ttype = malloc(sizeof(IR_typeuse));
                *ttype = pop->variables.array[v].type;

                P_emit(p, (IR_instr){
                           .ty = IR_INST_TY__DROP,
                           .info.drop = {
                               .var_name = pop->variables.array[v].name,
                               .dest = bindings->array[b].bind,
                               .type = ttype
                           }
                       }, (IR_instr_error_info){
                           .kind = IR_IEI_drop,
                           .info.drop = {.span = P_span(p, P_peek_token(p))}
                       });
                break;
            }
        }
        // Remove variables declared in this scope from the block's SSA bindings so
        // sibling branches declaring the same name (possibly with different types)
        // are not merged by P_PHI_CONDITIONAL_BRANCHING_MERGER.
        for (size_t v = 0; v < pop->variables.len; v++) {
            for (size_t b = 0; b < bindings->len; b++) {
                if (bindings->array[b].variable.identifier == pop->variables.array[v].name.identifier) {
                    for (size_t s = b + 1; s < bindings->len; s++) {
                        bindings->array[s - 1] = bindings->array[s];
                    }
                    bindings->len--;
                    break;
                }
            }
        }
    }

    P_variable_record_LIST_free(&pop->variables);

    P_require_next_be(p, TT_EndCurlyBracket, SV_from_str_len("}", 1));
}


// -------------------------------------------

void P_get_struct_field_list(Parser* restrict p, IR_field_LIST* restrict fields) {
    while (1) {
        if (!P_has_next(p)) {
            expected_token_error(&p->source, &p->source_filename, &p->positioner.ref->array[p->positioner.ref->len - 1],
                                 "}");
            exit(1);
        }
        const Token nx = P_peek_token(p);
        if (Token_cmp(nx, "}")) {
            P_next_token(p);
            break;
        }
        const IR_typeuse ty = P_get_typeuse(p, false);
        P_require_having_next_token(p, TT_Identifier);
        const Token raw_field_name = P_next_token(p);
        const Identifier field_name = P_to_identifier(p, raw_field_name);

        IR_field_LIST_push(fields, (IR_field){
                               {field_name, P_span(p, raw_field_name)},
                               ty,
                           });

        P_require_having_next_token(p, TT_EndCurlyBracket);
        const Token nx2 = P_next_token(p);
        if (Token_cmp(nx2, "}")) {
            break;
        }
        if (!Token_cmp(nx2, ";")) {
            P_syntax_error(p, nx2, SV_from_str("expected either ';' or '}'"));
            exit(1);
        }
    }
}

void P_get_top_struct(Parser* p, const IR_attribute_LIST attrs) {
    const Token struct_kw = P_next_token(p);
    if (!Token_cmp(struct_kw, "struct")) {
        INTERNAL_ERROR("should be 'struct' (from calling this fn)")
    }

    P_require_having_next_token(p, TT_Identifier);
    const Token raw_struct_name = P_next_token(p);
    const Identifier struct_name = P_to_identifier(p, raw_struct_name);

    P_assert_valid_custom_type_name(p, struct_name, raw_struct_name);

    P_require_next_be(p, TT_StartCurlyBracket, SV_from_str_len("{", 1));

    IR_field_LIST fields = IR_field_LIST_new();


    P_get_struct_field_list(p, &fields);

    IR_structdef_LIST_push(&p->type_table.structs,
                           (IR_structdef){
                               .name = {struct_name, P_span(p, raw_struct_name)},
                               .fields = fields,
                               .attrs = attrs,
                           }
    );
}


IR_fn_arg_LIST P_parse_fn_args(Parser* restrict p) {
    P_require_next_be(p, TT_StartBracket, SV_from_str_len("(", 1));

    IR_fn_arg_LIST args = IR_fn_arg_LIST_new();
    bool has_bound_arg = false;

    while (1) {
        P_require_having_next_token(p, TT_EndBracket);
        if (Token_cmp(P_peek_token(p), ")")) {
            break;
        }

        bool is_bound = false;
        if (Token_cmp(P_peek_token(p), "bound")) {
            const Token bound_tok = P_next_token(p);
            if (has_bound_arg) {
                P_syntax_error(p, bound_tok, SV_from_str("at most one argument per function may be marked 'bound'"));
                exit(1);
            }
            has_bound_arg = true;
            is_bound = true;
        }

        const IR_typeuse ty = P_get_typeuse(p, false);

        P_require_having_next_token(p, TT_Identifier);
        const Token pre_name_token = &p->positioner.ref->array[p->positioner.pos - 1];
        const Token name = P_next_token(p);
        if (Token_cmp(name, ",")) {
            expected_token_error(&p->source, &p->source_filename, pre_name_token, "argument name");
            exit(1);
        }

        const Identifier id_name = P_to_identifier(p, name);

        IR_fn_arg_LIST_push(&args, (IR_fn_arg){.type = ty, .name = {id_name, P_span(p, name)}, .is_bound = is_bound});

        if (Token_cmp(P_peek_token(p), ")")) {
            break;
        }
        P_require_next_be(p, TT_Comma, SV_from_str_len(",", 1));
    }

    P_require_next_be(p, TT_EndBracket, SV_from_str_len(")", 1));
    return args;
}

void P_get_top_fn(Parser* p) {
    p->temporal_fn_cnt = 0;
    p->compilation_scope = P_compilation_scope_LIST_new();
    p->temp_drop_scopes = P_temp_drop_scope_LIST_new();

    const IR_typeuse fn_ret_t = P_get_typeuse(p, true);

    P_require_having_next_token(p, TT_Identifier);
    const Token raw_fn_name = P_next_token(p);
    const Identifier fn_name = P_to_identifier(p, raw_fn_name);

    IR_fn_arg_LIST args = P_parse_fn_args(p);

    // -------------------------------------------------------------


    size_t overloads_cnt = 0;
    for (size_t n = 0; n < p->functions.len; n++) {
        const IR_func* fn = &p->functions.array[n];
        if(fn->fn_name.identifier == fn_name) {
            if (fn->args.len != args.len) {
                overloads_cnt += 1;
                continue;
            }
            bool same = true;
            for (size_t a = 0; a < fn->args.len; a++) {
                if (!cmp_IR_typeuse(&fn->args.array[a].type, &args.array[a].type)) {
                    same = false;
                    break;
                }
            }
            if (same) {
                if (cmp_IR_typeuse(&fn->fn_ret_t, &fn_ret_t)) {
                    P_syntax_error(p, raw_fn_name, SV_from_str("function redefinition"));
                } else {
                    P_syntax_error(p, raw_fn_name, SV_from_str("cannot overload function by return type alone"));
                }
                exit(1);
            }
            overloads_cnt += 1;
        }
    }
    const SV mangled_raw_fn_name = mangle_function_name(&(SpannedIdentifier){.identifier = fn_name, .span = P_span(p, raw_fn_name)}, p->module_path_id, overloads_cnt);


    // -------------------------------------------------------------

    IR_block_LIST* original_blocks = p->func_scope_blocks;
    IR_block_LIST blocks = IR_block_LIST_new();
    p->func_scope_blocks = &blocks;

    IR_instr_error_info_LIST error_info_list = IR_instr_error_info_LIST_new();
    p->func_error_info_list = &error_info_list;

    p->fn_args = &args;

    P_append_block(p);

    for (size_t n = 0; n < args.len; n++) {
        const IR_temporal t = P_new_temporal(p);

        // bind
        IR_SSA_binding_LIST_push(
            P_get_current_block_bindings(p),
            (IR_SSA_binding){.variable = args.array[n].name, .bind = t}
        );

        // emit VAR_DECL
        IR_typeuse* ttype = malloc(sizeof(IR_typeuse));
        *ttype = args.array[n].type;
        P_emit(p, (IR_instr){
                   .ty = IR_INST_TY__VAR_DECL,
                   .info.var_decl = {
                       .var_name = args.array[n].name,
                       .dest = t,
                       .type = ttype,
                       .is_mut = true
                   }
               }, (IR_instr_error_info){
                   .kind = IR_IEI_variable_declaration,
                   .info.variable_declaration = {
                       .name = args.array[n].name.span,
                       // .type = ttype->full_typeuse_span,
                       // .expr = TS_merge(&args.array[n].name.span, &ttype->full_typeuse_span),
                       // .whole = TS_merge(&args.array[n].name.span, &ttype->full_typeuse_span)
                   }
               });

        // ADD TO SCOPE
        if (p->compilation_scope.len == 0) {
            P_compilation_scope_LIST_push(&p->compilation_scope, (P_compilation_scope){
                                              .variables = P_variable_record_LIST_new(),
                                              .is_fn_args_scope = true,
                                          });
        }
        P_variable_record_LIST_push(&P_compilation_scope_LIST_peek_last(&p->compilation_scope)->variables,
                                    (P_variable_record){
                                        .name = args.array[n].name,
                                        .type = args.array[n].type,
                                        .is_mut = true
                                    }
        );
    }

    P_get_code_section(p);

    // drop args
    if (
        p->func_scope_blocks->len > 0 &&
        p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.len > 0 &&
        (p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.array[
             p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.len - 1].ty == IR_INST_TY__RETURN
         ||
         p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.array[
             p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.len - 1].ty ==
         IR_INST_TY__RETURN_VOID)
    ) {
    } else {

        const Token end_tok = &p->positioner.ref->array[p->positioner.pos - 1];
        const IR_SSA_binding_LIST* bindings = P_get_current_block_bindings(p);
        for (size_t n = args.len; n-- > 0;) {
            const IR_fn_arg a = args.array[n];
            for (size_t b = 0; b < bindings->len; b++) {
                if (bindings->array[b].variable.identifier != a.name.identifier) continue;

                IR_typeuse* ttype = malloc(sizeof(IR_typeuse));
                *ttype = a.type;

                P_emit(p, (IR_instr){
                           .ty = IR_INST_TY__DROP,
                           .info.drop = {
                               .var_name = a.name,
                               .dest = bindings->array[b].bind,
                               .type = ttype
                           }
                       }, (IR_instr_error_info){
                           .kind = IR_IEI_drop,
                           .info.drop = {.span = P_span(p, end_tok)}
                       });
                 break;
             }
         }
         P_emit(p, (IR_instr) {
             .ty = IR_INST_TY__RETURN_VOID
         }, (IR_instr_error_info){
             .kind = IR_IEI_return_void,
             .info.return_void = {.span = P_span(p, end_tok)}
         });
     }

     p->func_scope_blocks = original_blocks;

     // -------------------------------------------------------------

     // const size_t new_name_size = sizeof(char)*raw_fn_name->len + 5;
     // char* new_name = malloc(new_name_size);
     // int ns = snprintf(new_name, new_name_size, "FN_"SV_format"", SV_p_args(raw_fn_name));

     IR_func_LIST_push(&p->functions, (IR_func){
                           .fn_ret_t = fn_ret_t,
                           .blocks = blocks,
                           .args = args,
                           .fn_name = (SpannedIdentifier){fn_name, P_span(p, raw_fn_name)},
                          // .raw_name = SV_from_str_len(new_name, ns),
                          .raw_name = mangled_raw_fn_name,
                          .module_id = p->module_path_id,
                          .highest_temporal_number = p->temporal_fn_cnt,
                          .error_info_list = error_info_list
                      });
    // printf("[info] parsed function '"SV_format"'\n", SV_p_args(raw_fn_name));


    // cleanup
    P_compilation_scope_LIST_free(&p->compilation_scope);
    P_temp_drop_scope_LIST_free(&p->temp_drop_scopes);
}

void P_get_enum_variants_defs(Parser* restrict p, IR_enumdef_variant_LIST* restrict variants,
                              const SV* restrict raw_enum_name, const bool is_primitive_enum) {
    while (1) {
        P_require_having_next_token(p, TT_EndCurlyBracket);

        if (Token_cmp(P_peek_token(p), "}")) {
            P_next_token(p);
            break;
        }

        const Token raw_variant_name = P_next_token(p);
        const Identifier variant_name = P_to_identifier(p, raw_variant_name);

        P_require_having_next_token(p, TT_EndCurlyBracket);
        const Token comma_or_vals = P_next_token(p);
        if (Token_cmp(comma_or_vals, "}") || Token_cmp(comma_or_vals, ",")) {
            IR_enumdef_variant_LIST_push(variants, (IR_enumdef_variant){
                                             .name = {variant_name, P_span(p, raw_variant_name)},
                                             .values_len = 0,
                                             .values = NULL,
                                             .has_explicit_value = false,
                                         });
        }
        if (Token_cmp(comma_or_vals, "}")) break;
        if (Token_cmp(comma_or_vals, ",")) continue;

        if (Token_cmp(comma_or_vals, "=")) {
            if (!is_primitive_enum) {
                P_syntax_error(p, comma_or_vals, SV_from_str("cannot assign value to variant of enum without backing type"));
                exit(1);
            }
            P_require_having_next_token(p, TT_Identifier);
            const Token lit_tok = P_next_token(p);
            IR_enumdef_variant v = {
                .name = {variant_name, P_span(p, raw_variant_name)},
                .values_len = 0,
                .values = NULL,
                .has_explicit_value = true,
            };

            if (Token_cmp(lit_tok, "true") || Token_cmp(lit_tok, "True") ||
                Token_cmp(lit_tok, "false") || Token_cmp(lit_tok, "False")) {
                v.literal_kind = IR_ENUM_LIT_BOOL;
                v.int_val = (Token_cmp(lit_tok, "true") || Token_cmp(lit_tok, "True")) ? 1 : 0;
                v.value_span = P_span(p, lit_tok);
            } else if (lit_tok->start[0] == '\'') {
                int64_t ch_val = 0;
                P_parse_char_literal(p, lit_tok, &ch_val);
                v.literal_kind = IR_ENUM_LIT_CHAR;
                v.int_val = ch_val;
                v.value_span = P_span(p, lit_tok);
            } else {
                const bool is_negative = Token_cmp(lit_tok, "-");
                Token num_tok = lit_tok;
                TokenSpan val_span = P_span(p, lit_tok);
                if (is_negative) {
                    P_require_having_next_token(p, TT_Identifier);
                    num_tok = P_next_token(p);
                    val_span = TS_merge(&val_span, &(TokenSpan){.sv = *num_tok, .file_id = p->module_path_id});
                }

                if (num_tok->len == 0 || num_tok->start[0] < '0' || num_tok->start[0] > '9') {
                    P_syntax_error(p, num_tok, SV_from_str("expected literal value"));
                    exit(1);
                }

                bool is_float = false;
                for (size_t n = 0; n < num_tok->len; n++) {
                    if (num_tok->start[n] == '.') {
                        if (is_float) {
                            P_syntax_error(p, num_tok, SV_from_str("malformed float"));
                            exit(1);
                        }
                        is_float = true;
                    }
                }

                if (is_float) {
                    float64_t fval = EX_token_to_float(p, num_tok);
                    if (is_negative) {
                        fval = -fval;
                    }
                    v.literal_kind = IR_ENUM_LIT_FLOAT;
                    v.float_val = fval;
                    v.value_span = val_span;
                } else {
                    int64_t ival = EX_token_to_int(p, num_tok);
                    if (is_negative) {
                        ival = -ival;
                    }
                    v.literal_kind = IR_ENUM_LIT_INT;
                    v.int_val = ival;
                    v.value_span = val_span;
                }
            }

            IR_enumdef_variant_LIST_push(variants, v);

            P_require_having_next_token(p, TT_EndCurlyBracket);
            const Token end = P_next_token(p);
            if (Token_cmp(end, ",")) continue;
            if (Token_cmp(end, "}")) break;

            P_syntax_error(p, end, SV_from_str("expected either ',' or '}'"));
            exit(1);
        } else if (Token_cmp(comma_or_vals, "(")) {
            if (is_primitive_enum) {
                P_syntax_error(p, comma_or_vals, SV_from_str("primitive enum variants cannot carry payloads"));
                exit(1);
            }
            IR_typeuse_LIST irts = IR_typeuse_LIST_new();

            while (1) {
                IR_typeuse_LIST_push(&irts, P_get_typeuse(p, false));
                P_require_having_next_token(p, TT_Comma);
                const Token t = P_next_token(p);
                if (Token_cmp(t, ")")) {
                    break;
                }
                if (!Token_cmp(t, ",")) {
                    P_syntax_error(p, t, SV_from_str("expected either ',' or ')'"));
                    exit(1);
                }
            }

            IR_typeuse_LIST_shrink(&irts);

            IR_enumdef_variant_LIST_push(variants, (IR_enumdef_variant){
                                             .name = {variant_name, P_span(p, raw_variant_name)},
                                             .values = irts.array, // res,
                                             .values_len = irts.len,
                                             .has_explicit_value = false,
                                         });

            P_require_having_next_token(p, TT_EndCurlyBracket);

            const Token end = P_next_token(p);
            if (Token_cmp(end, ",")) continue;
            if (Token_cmp(end, "}")) break;

            P_syntax_error(p, end, SV_from_str("expected either ',' or '}'"));
            exit(1);
        } else {
            P_syntax_error(p, comma_or_vals, SV_from_str("expected either ',', '=', '(' or '}'"));
            exit(1);
        }
    }

    if (variants->len == 0) {
        P_syntax_error(p, raw_enum_name, SV_from_str("enums must have at least one variant"));
        exit(1);
    }
}

void P_get_top_enum(Parser* p, const IR_attribute_LIST attrs) {
    const Token enum_kw = P_next_token(p);
    if (!Token_cmp(enum_kw, "enum")) {
        INTERNAL_ERROR("should be 'enum' (from calling this fn)");
    }

    P_require_having_next_token(p, TT_Identifier);
    const Token raw_enum_name = P_next_token(p);
    const Identifier enum_name = P_to_identifier(p, raw_enum_name);

    P_assert_valid_custom_type_name(p, enum_name, raw_enum_name);

    bool has_backing_type = false;
    IR_typeuse backing_type_use = {0};
    P_require_having_next_token(p, TT_StartCurlyBracket);
    if (Token_cmp(P_peek_token(p), ":")) {
        P_next_token(p); // ':'
        has_backing_type = true;
        backing_type_use = P_get_typeuse(p, false);
    }

    P_require_next_be(p, TT_StartCurlyBracket, SV_from_str_len("{", 1));

    IR_enumdef_variant_LIST variants = IR_enumdef_variant_LIST_new();

    P_get_enum_variants_defs(p, &variants, raw_enum_name, has_backing_type);

    IR_enumdef_LIST_push(&p->type_table.enums, (IR_enumdef){
                             .name = {enum_name, P_span(p, raw_enum_name)},
                             .variants = variants,
                             .attrs = attrs,
                             .has_backing_type = has_backing_type,
                             .backing_type_use = backing_type_use,
                         });
}

void P_get_generic_def_args(Parser* restrict p, SpannedIdentifier_LIST* restrict generic_args) {
    while (1) {
        P_require_having_next_token(p, TT_Greater);
        const Token t1 = P_peek_token(p);
        if (Token_cmp(t1, ">")) break;
        P_next_token(p);

        if (t1->len != 1) {
            goto invalid_name;
        }
        if (t1->start[0] >= 'A' && t1->start[0] <= 'Z') {
            goto valid_continue;
        }
    invalid_name: {
            P_syntax_error(p, t1, SV_from_str("generic argument must be one uppercase letter"));
            exit(1);
        }
    valid_continue: {
            const Identifier name = P_to_identifier(p, t1);
            SpannedIdentifier_LIST_push(generic_args, (SpannedIdentifier){name, P_span(p, t1)});

            P_require_having_next_token(p, TT_Greater);
            const Token t2 = P_peek_token(p);
            if (Token_cmp(t2, ">")) break;
            P_next_token(p);
            if (!Token_cmp(t2, ",")) {
                P_syntax_error(p, t2, SV_from_str("expected either ',' or '>'"));
                exit(1);
            }
        }
    }
}

void P_get_top_generic_struct(Parser* p, const IR_attribute_LIST attrs) {
    P_require_having_next_token(p, TT_Identifier);
    const Token raw_generic_name = P_next_token(p);
    const Identifier generic_name = P_to_identifier(p, raw_generic_name);

    P_assert_valid_custom_type_name(p, generic_name, raw_generic_name);

    P_require_next_be(p, TT_Less, SV_from_str_len("<", 1));

    SpannedIdentifier_LIST generic_args = SpannedIdentifier_LIST_new();

    P_get_generic_def_args(p, &generic_args);

    P_require_next_be(p, TT_Greater, SV_from_str_len(">", 1));

    P_require_next_be(p, TT_StartCurlyBracket, SV_from_str_len("{", 1));

    IR_field_LIST fields = IR_field_LIST_new();

    P_get_struct_field_list(p, &fields);

    if (fields.len == 0) {
        P_syntax_error(p, raw_generic_name, SV_from_str("empty generic structs are forbidden"));
        exit(1);
    }

    IR_generic_structdef_LIST_push(&p->type_table.generic_structs, (IR_generic_structdef){
                                       .name = {generic_name, P_span(p, raw_generic_name), 0},
                                       .fields = fields,
                                       .generic_args = generic_args,
                                       .attrs = attrs,
                                   });
}

void P_get_top_generic_enum(Parser* p, const IR_attribute_LIST attrs) {
    P_require_having_next_token(p, TT_Identifier);
    const Token raw_generic_name = P_next_token(p);
    const Identifier generic_name = P_to_identifier(p, raw_generic_name);

    P_assert_valid_custom_type_name(p, generic_name, raw_generic_name);

    P_require_next_be(p, TT_Less, SV_from_str_len("<", 1));

    SpannedIdentifier_LIST generic_args = SpannedIdentifier_LIST_new();

    P_get_generic_def_args(p, &generic_args);

    P_require_next_be(p, TT_Greater, SV_from_str_len(">", 1));

    P_require_next_be(p, TT_StartCurlyBracket, SV_from_str_len("{", 1));


    IR_enumdef_variant_LIST variants = IR_enumdef_variant_LIST_new();

    P_get_enum_variants_defs(p, &variants, raw_generic_name, false);

    IR_generic_enumdef_LIST_push(&p->type_table.generic_enums, (IR_generic_enumdef){
                                     .name = {generic_name, P_span(p, raw_generic_name), 0},
                                     .generic_args = generic_args,
                                     .variants = variants,
                                     .attrs = attrs,
                                 });
}

void P_get_top_extern_type(Parser* p) {
    P_require_having_next_token(p, TT_Identifier);
    const Token raw_type_name = P_next_token(p);
    const Identifier type_name = P_to_identifier(p, raw_type_name);

    SpannedIdentifier_LIST_push(&p->type_table.extern_types,
                                (SpannedIdentifier){type_name, P_span(p, raw_type_name)});

    P_require_semicolon();
}

void c_type_extension_void_fail(const Parser* restrict p, const CFFI_c_typeuse* restrict in, const Token t) {
    if (in->kind == CFFI_TY_VOID) {
        P_syntax_error(p, t, SV_from_str("not allowed on void, use extern type if needed"));
        exit(1);
    }
}

/// returns TRUE on success (call until false)
bool P_extend_c_typeuse(Parser* restrict p, const CFFI_c_typeuse in, CFFI_c_typeuse* restrict out) {
    P_require_having_next_token(p, TT_Star);
    const Token t = P_peek_token(p);
    if (Token_cmp(t, "*")) {
        c_type_extension_void_fail(p, &in, t);
        P_next_token(p);
        P_require_having_next_token(p, TT_Identifier);
        while (Token_cmp(P_peek_token(p), "const")) {
            P_next_token(p);
            P_require_having_next_token(p, TT_Identifier);
        }
        CFFI_c_typeuse* inner = malloc(sizeof(CFFI_c_typeuse));
        *inner = in;
        *out = (CFFI_c_typeuse){
            .kind = CFFI_TY_PTR,
            .inner = inner
        };
        return true;
    }

    if (Token_cmp(t, "[")) {
        c_type_extension_void_fail(p, &in, t);
        P_next_token(p);
        P_require_having_next_token(p, TT_EndSquareBracket);
        const Token v = P_next_token(p);
        if (Token_cmp(v, "]")) {
            CFFI_c_typeuse* inner = malloc(sizeof(CFFI_c_typeuse));
            *inner = in;
            *out = (CFFI_c_typeuse){
                .kind = CFFI_TY_PTR,
                .inner = inner
            };
            return true;
        }

        const int64_t array_len = EX_token_to_int(p, v);
        P_require_next_be(p, TT_EndSquareBracket, SV_from_str_len("]", 1));

        CFFI_c_typeuse* inner = malloc(sizeof(CFFI_c_typeuse));
        *inner = in;
        *out = (CFFI_c_typeuse){
            .kind = CFFI_TY_ARRAY,
            .inner = inner,
            .array_len = array_len
        };
        return true;
    }

    return false;
}

CFFI_c_typeuse P_get_c_typeuse(Parser* p, const bool allow_void) {
    P_require_having_next_token(p, TT_Identifier);
    while (Token_cmp(P_peek_token(p), "const")) {
        P_next_token(p);
        P_require_having_next_token(p, TT_Identifier);
    }

    const Token name = P_next_token(p);

    SV defaulted_type_name;
    default_type_name(name, &defaulted_type_name);

    CFFI_c_typeuse in;

    if (Token_cmp(&defaulted_type_name, "Void") || Token_cmp(&defaulted_type_name, "void")) {
        if (!allow_void) {
            P_syntax_error(p, name, SV_from_str("void as type not allowed here"));
            exit(1);
        }
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_VOID
        };
        goto end;
    }

    TC_Primitive_TY tt;
    if (TC_Primitive_TY_from_SV(&defaulted_type_name, &tt)) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = tt,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "char")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Char,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "bool")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Bool,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "int") || Token_cmp(&defaulted_type_name, "int32_t")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Int32,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "int8_t")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Int8,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "int16_t")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Int16,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "int64_t")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Int64,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "uint8_t")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Uint8,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "uint16_t")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Uint16,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "uint32_t")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Uint32,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "uint64_t")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Uint64,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "float") || Token_cmp(&defaulted_type_name, "float32_t")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Float32,
        };

        goto end;
    }

    if (Token_cmp(&defaulted_type_name, "double") || Token_cmp(&defaulted_type_name, "float64_t")) {
        in = (CFFI_c_typeuse){
            .kind = CFFI_TY_PRIMITIVE,
            .primitive = TC_Primitive__Float64,
        };

        goto end;
    }

    const Identifier id_name = P_to_identifier(p, name);
    in = (CFFI_c_typeuse){
        .kind = CFFI_TY_NAMED,
        .named = {id_name, P_span(p, name)}
    };
    goto end;

end: {
        // wrapping
        CFFI_c_typeuse out = in;
        while (P_extend_c_typeuse(p, in, &out)) {
            in = out;
        }
        return out;
    }
}

/// returns true on success
/// out is allocated by this function
bool P_get_extern_fn_type_constructor(Parser* restrict p, SpannedIdentifier_LIST* restrict out) {
    P_require_having_next_token(p, TT_StartCurlyBracket);
    const Token t = P_peek_token(p);
    if (!Token_cmp(t, "{")) {
        return false;
    }
    P_next_token(p);

    SpannedIdentifier_LIST ot = SpannedIdentifier_LIST_new();

    while (1) {
        P_require_having_next_token(p, TT_EndCurlyBracket);
        const Token t1 = P_next_token(p);
        if (Token_cmp(t1, "}")) {
            break;
        }
        const Identifier arg = P_to_identifier(p, t1);
        SpannedIdentifier_LIST_push(&ot, (SpannedIdentifier){arg, P_span(p, t1)});

        P_require_having_next_token(p, TT_EndCurlyBracket);
        const Token t2 = P_next_token(p);
        if (Token_cmp(t2, "}")) {
            break;
        }
        if (!Token_cmp(t2, ",")) {
            P_syntax_error(p, t2, SV_from_str("expected either ',' or ')'"));
            exit(1);
        }
    }

    *out = ot;
    return true;
}

void P_get_top_extern_fn(Parser* p) {
    const CFFI_c_typeuse c_ret_type = P_get_c_typeuse(p, true);
    P_require_having_next_token(p, TT_Identifier);
    const Token raw_c_fn_name = P_next_token(p);
    const Identifier c_fn_name = P_to_identifier(p, raw_c_fn_name);

    CFFI_c_fn_arg_LIST c_args = CFFI_c_fn_arg_LIST_new();
    bool is_variadic = false;
    size_t variadic_start_idx = 0;

    P_require_next_be(p, TT_StartBracket, SV_from_str_len("(", 1));

    while (1) {
        P_require_having_next_token(p, TT_EndBracket);
        const Token f1 = P_peek_token(p);
        if (Token_cmp(f1, ")")) {
            P_next_token(p);
            break;
        }
        if (Token_cmp(f1, "...")) {
            const Token ellipsis_tok = P_next_token(p);
            if (is_variadic) {
                P_syntax_error(p, ellipsis_tok, SV_from_str("duplicate '...' in extern function parameter list"));
                exit(1);
            }
            is_variadic = true;
            variadic_start_idx = c_args.len;

            P_require_having_next_token(p, TT_EndBracket);
            const Token f2 = P_next_token(p);
            if (Token_cmp(f2, ")")) {
                break;
            }
            if (!Token_cmp(f2, ",")) {
                P_syntax_error(p, f2, SV_from_str("expected either ')' or ','"));
                exit(1);
            }
            continue;
        }
        const CFFI_c_typeuse t = P_get_c_typeuse(p, false);
        P_require_having_next_token(p, TT_Identifier);
        const Token raw_arg = P_next_token(p);
        const Identifier arg = P_to_identifier(p, raw_arg);
        CFFI_c_fn_arg_LIST_push(&c_args, (CFFI_c_fn_arg){
                                    t,
                                    {arg, P_span(p, raw_arg)}
                                });
        P_require_having_next_token(p, TT_EndBracket);
        const Token f2 = P_next_token(p);
        if (Token_cmp(f2, ")")) {
            break;
        }
        if (!Token_cmp(f2, ",")) {
            P_syntax_error(p, f2, SV_from_str("expected either ')' or ','"));
            exit(1);
        }
    }

    // now we have args

    P_require_next_be(p, TT_Identifier, SV_from_str_len("into", 4));

    const IR_typeuse ret_type = P_get_typeuse(p, true);
    SpannedIdentifier_LIST ret_type_constructor;
    const bool has_ret_type_constructor = P_get_extern_fn_type_constructor(p, &ret_type_constructor);

    P_require_having_next_token(p, TT_Identifier);
    const Token raw_fn_name = P_next_token(p);
    const Identifier fn_name = P_to_identifier(p, raw_fn_name);

    const CFFI_arg ret = (CFFI_arg){
        ret_type, {fn_name, P_span(p, raw_fn_name)}, has_ret_type_constructor, ret_type_constructor, false
    };


    P_require_next_be(p, TT_StartBracket, SV_from_str_len("(", 1));

    CFFI_arg_LIST args = CFFI_arg_LIST_new();
    bool has_bound_arg = false;

    while (1) {
        P_require_having_next_token(p, TT_EndBracket);
        const Token t = P_peek_token(p);
        if (Token_cmp(t, ")")) {
            P_next_token(p);
            break;
        }

        bool is_bound = false;
        if (Token_cmp(t, "bound")) {
            const Token bound_tok = P_next_token(p);
            if (has_bound_arg) {
                P_syntax_error(p, bound_tok, SV_from_str("at most one argument per function may be marked 'bound'"));
                exit(1);
            }
            has_bound_arg = true;
            is_bound = true;
        }

        const IR_typeuse type = P_get_typeuse(p, false);

        P_require_having_next_token(p, TT_Identifier);
        const Token raw_name = P_next_token(p);
        const Identifier name = P_to_identifier(p, raw_name);

        SpannedIdentifier_LIST type_constructor;
        const bool has_type_constructor = P_get_extern_fn_type_constructor(p, &type_constructor);

        CFFI_arg_LIST_push(&args, (CFFI_arg){
                               type, {name, P_span(p, raw_name)}, has_type_constructor, type_constructor, is_bound
                           });

        P_require_having_next_token(p, TT_EndBracket);
        const Token t2 = P_next_token(p);
        if (Token_cmp(t2, ")")) break;
        if (!Token_cmp(t2, ",")) {
            P_syntax_error(p, t2, SV_from_str("expected either ',' or '('"));
            exit(1);
        }
    }

    P_require_semicolon();

    const CFFI_IR_extern_fn extern_fn = (CFFI_IR_extern_fn){
        c_ret_type,

        {c_fn_name, P_span(p, raw_c_fn_name)},
        {fn_name, P_span(p, raw_fn_name)},

        c_args,

        ret,
        args,
        is_variadic,
        variadic_start_idx,
    };

    CFFI_IR_extern_fn_LIST_push(&p->external_functions, extern_fn);
}

/// syntactic comparison
bool cmp_IR_typeuse_with_generic_positions(const IR_typeuse* restrict at, const IR_typeuse* restrict bt, const SpannedIdentifier_LIST* restrict am, const SpannedIdentifier_LIST* restrict bm) {


    /*

Step 1: Build position maps
For each previously-parsed generic function gf:

• Build an array old_positions[] where old_positions[i] = gf->generic_args.array[i].identifier
• Build an array new_positions[] where new_positions[i] = generic_args.array[i].identifier

Step 2: Position-aware type comparison
Implement a local helper (inline in the loop) that compares two IR_typeuse structs, but when encountering IR_TY_Generic, looks up the identifier's position in both position maps and compares the positions instead of the identifiers:

• For IR_TY_Generic: find which position a->info.named.identifier occupies in old_positions[] → say position p. Find which position b->info.named.identifier occupies in new_positions[] → say position q. If p == q, continue comparing contained types. Otherwise, return false.
• For all other types: same as cmp_IR_typeuse()

     */
    if (at->tt_ty != bt->tt_ty) {
        return false;
    }
    switch (at->tt_ty) {
        case IR_TY_Void: return true;
        case IR_TY_Primitive: return at->info.primitive == bt->info.primitive;
        case IR_TY_Named: {

            if (at->info.named.path.len != bt->info.named.path.len) {
                return false;
            }

            if (at->info.named.path.len == 1) {
                bool is_generic = false;
                size_t generic_index = 0;
                const Identifier ati = at->info.named.path.array[0].identifier;
                for (size_t n = 0; n < am->len; n++) {
                    if (ati == am->array[n].identifier) {
                        is_generic = true;
                        generic_index = n;
                    }
                }
                if (is_generic) {
                    return bt->info.named.path.array[0].identifier == bm->array[generic_index].identifier;
                }
            }


            for (size_t n = 0; n < at->info.named.path.len; n++) {
                if (at->info.named.path.array[n].identifier != bt->info.named.path.array[n].identifier) {
                    return false;
                }
            }
            return true;
        }
        case IR_TY_Ref:
        case IR_TY_MutRef: {
            return cmp_IR_typeuse_with_generic_positions(at->info.ref.contained, bt->info.ref.contained, am, bm);
        }
        case IR_TY_Box: {
            return cmp_IR_typeuse_with_generic_positions(at->info.box.contained, bt->info.box.contained, am, bm);
        }
        case IR_TY_Slice:
        case IR_TY_MutSlice: {
            return cmp_IR_typeuse_with_generic_positions(at->info.slice.contained, bt->info.slice.contained, am, bm);
        }
        case IR_TY_List: {
            return cmp_IR_typeuse_with_generic_positions(at->info.list.contained, bt->info.list.contained, am, bm);
        }
        case IR_TY_Array: {
            if (at->info.array.array_const_size != bt->info.array.array_const_size) {
                return false;
            }
            return cmp_IR_typeuse_with_generic_positions(at->info.array.contained, bt->info.array.contained, am, bm);
        }
        case IR_TY_Generic: {
            if (at->info.generic.contained_len != bt->info.generic.contained_len) {
                return false;
            }
            if (at->info.generic.path.len != bt->info.generic.path.len) {
                return false;
            }

            for (size_t n = 0; n < at->info.generic.path.len; n++) {
                if (at->info.generic.path.array[n].identifier != bt->info.generic.path.array[n].identifier) {
                    return false;
                }
            }

            for (size_t n = 0; n < at->info.generic.contained_len; n++) {
                if (!cmp_IR_typeuse_with_generic_positions(&at->info.generic.contained[n], &bt->info.generic.contained[n], am, bm)) {
                    return false;
                }
            }
            return true;
        }
    }
    UNREACHABLE()

}

/// generic <type> <name> <A,B...> ( <args ) { <code> }
void P_get_top_generic_function(Parser* restrict p) {
    p->temporal_fn_cnt = 0;
    p->compilation_scope = P_compilation_scope_LIST_new();
    p->temp_drop_scopes = P_temp_drop_scope_LIST_new();

    const IR_typeuse fn_ret_t = P_get_typeuse(p, true);

    P_require_having_next_token(p, TT_Identifier);
    const Token fn_name_raw = P_next_token(p);
    const Identifier fn_name = P_to_identifier(p, fn_name_raw);

    if (Token_cmp(fn_name_raw, "box") || Token_cmp(fn_name_raw, "box")) {
        P_syntax_error(p, fn_name_raw, SV_from_str("defining function with the name of a built-in function is forbidden"));
        exit(1);
    }

    P_require_next_be(p, TT_Less, SV_from_str_len("<", 1));
    SpannedIdentifier_LIST generic_args = SpannedIdentifier_LIST_new();
    P_get_generic_def_args(p, &generic_args);
    P_require_next_be(p, TT_Greater, SV_from_str_len(">", 1));

    IR_fn_arg_LIST args = P_parse_fn_args(p);

    // check if this generic function is a redefinition

    for (size_t n = 0; n < p->generic_functions.len; n++) {
        const IR_generic_function* gf = &p->generic_functions.array[n];
        if (gf->fn.fn_name.identifier != fn_name) {
            continue;
        }
        if (gf->generic_args.len != generic_args.len) {
            continue;
        }
        if (gf->fn.args.len != args.len) {
            continue;
        }

        // the issue with comparing argument types is following:
        // imagine following:
        /*
        generic f<A>(List<A> a) { ... }
        generic f<B>(List<B> b) { ... }
         */
        // when parsing the second one, it should be judged as redefinition
        bool found_diff = false;
        for (size_t a = 0; a < args.len; a++) {
            const IR_typeuse* at = &gf->fn.args.array[a].type;
            const IR_typeuse* bt = &args.array[a].type;
            if (!cmp_IR_typeuse_with_generic_positions(at, bt, &gf->generic_args, &generic_args)) {
                found_diff = true;
                break;
            }
        }
        if (found_diff) {
            continue;
        }

        const bool ret_matches = cmp_IR_typeuse_with_generic_positions(&gf->fn.fn_ret_t, &fn_ret_t, &gf->generic_args, &generic_args);

        if (ret_matches) {
            P_syntax_error(p, fn_name_raw, SV_from_str("generic function redefinition"));
        } else {
            P_syntax_error(p, fn_name_raw, SV_from_str("cannot overload generic function by return type alone"));
        }

        exit(1);
    }


    // -------------------------------------------------------------

    IR_block_LIST* original_blocks = p->func_scope_blocks;
    IR_block_LIST blocks = IR_block_LIST_new();
    p->func_scope_blocks = &blocks;

    IR_instr_error_info_LIST error_info_list = IR_instr_error_info_LIST_new();
    p->func_error_info_list = &error_info_list;

    p->fn_args = &args;

    P_append_block(p);

    for (size_t n = 0; n < args.len; n++) {
        const IR_temporal t = P_new_temporal(p);

        // bind
        IR_SSA_binding_LIST_push(
            P_get_current_block_bindings(p),
            (IR_SSA_binding){.variable = args.array[n].name, .bind = t}
        );

        // emit VAR_DECL
        IR_typeuse* ttype = malloc(sizeof(IR_typeuse));
        *ttype = args.array[n].type;
        P_emit(p, (IR_instr){
                   .ty = IR_INST_TY__VAR_DECL,
                   .info.var_decl = {
                       .var_name = args.array[n].name,
                       .dest = t,
                       .type = ttype,
                       .is_mut = true
                   }
               }, (IR_instr_error_info){
                   .kind = IR_IEI_variable_declaration,
                   .info.variable_declaration = {
                       .name = args.array[n].name.span,
                       // .type = ttype->full_typeuse_span,
                       // .expr = TS_merge(&args.array[n].name.span, &ttype->full_typeuse_span),
                       // .whole = TS_merge(&args.array[n].name.span, &ttype->full_typeuse_span)
                   }
               });

        // ADD TO SCOPE
        if (p->compilation_scope.len == 0) {
            P_compilation_scope_LIST_push(&p->compilation_scope, (P_compilation_scope){
                                              .variables = P_variable_record_LIST_new(),
                                              .is_fn_args_scope = true,
                                          });
        }
        P_variable_record_LIST_push(&P_compilation_scope_LIST_peek_last(&p->compilation_scope)->variables,
                                    (P_variable_record){
                                        .name = args.array[n].name,
                                        .type = args.array[n].type,
                                        .is_mut = true
                                    }
        );
    }

    P_get_code_section(p);

    // drop args
    if (
        p->func_scope_blocks->len > 0 &&
        p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.len > 0 &&
        (p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.array[
             p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.len - 1].ty == IR_INST_TY__RETURN
         ||
         p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.array[
             p->func_scope_blocks->array[p->func_scope_blocks->len - 1].instructions.len - 1].ty ==
         IR_INST_TY__RETURN_VOID)
    ) {
    } else {
        const Token end_tok = &p->positioner.ref->array[p->positioner.pos - 1];
        const IR_SSA_binding_LIST* bindings = P_get_current_block_bindings(p);
        for (size_t n = args.len; n-- > 0;) {
            const IR_fn_arg a = args.array[n];
            for (size_t b = 0; b < bindings->len; b++) {
                if (bindings->array[b].variable.identifier != a.name.identifier) continue;

                IR_typeuse* ttype = malloc(sizeof(IR_typeuse));
                *ttype = a.type;

                P_emit(p, (IR_instr){
                           .ty = IR_INST_TY__DROP,
                           .info.drop = {
                               .var_name = a.name,
                               .dest = bindings->array[b].bind,
                               .type = ttype
                           }
                       }, (IR_instr_error_info){
                          .kind = IR_IEI_drop,
                          .info.drop = {.span = P_span(p, end_tok)}
                      });
                break;
            }
        }
        P_emit(p, (IR_instr) {
            .ty = IR_INST_TY__RETURN_VOID
        }, (IR_instr_error_info){
            .kind = IR_IEI_return_void,
            .info.return_void = {.span = P_span(p, end_tok)}
        });
    }

    p->func_scope_blocks = original_blocks;

    // -------------------------------------------------------------

    // IR_func_LIST_push(&p->functions, (IR_func){
    //                       .fn_ret_t = fn_ret_t,
    //                       .blocks = blocks,
    //                       .args = args,
    //                       .fn_name = (SpannedIdentifier){fn_name, (TokenSpan){*raw_fn_name}},
    //                       .highest_temporal_number = p->temporal_fn_cnt,
    //                       .error_info_list = error_info_list
    //                   });
    // printf("[info] parsed function '"SV_format"'\n", SV_p_args(raw_fn_name));
    IR_generic_function_LIST_push(&p->generic_functions, (IR_generic_function) {
        .fn = (IR_func){
            .fn_ret_t = fn_ret_t,
            .blocks = blocks,
            .args = args,
            .fn_name = (SpannedIdentifier){fn_name, P_span(p, fn_name_raw)},
            .module_id = p->module_path_id,
            .highest_temporal_number = p->temporal_fn_cnt,
            .error_info_list = error_info_list
        },
        .generic_args = generic_args
    });

    // printf("[info] parsed generic function '"SV_format"'\n", SV_p_args(fn_name_raw));


    // cleanup
    P_compilation_scope_LIST_free(&p->compilation_scope);
    P_temp_drop_scope_LIST_free(&p->temp_drop_scopes);
}

void P_get_top_import(Parser* restrict p) {
    const Token import_kw = P_next_token(p);
    if (!Token_cmp(import_kw, "import")) INTERNAL_ERROR()

    // P_require_having_next_token(p, TT_Identifier);
    // const Token f_path_item = P_next_token(p);

    SpannedIdentifier_LIST module_path = SpannedIdentifier_LIST_new();
    // SpannedIdentifier_LIST_push(&module_path, (SpannedIdentifier) {
        // .identifier = P_to_identifier(p, f_path_item),
        // .span = (TokenSpan) { .sv = *f_path_item }
    // });

    bool nx_curly = false;

    while (1) {
        if (!P_has_next(p)) {
            break;
        }
        const Token k = P_peek_token(p);
        // if (Token_cmp(k, "as")) {
        //     break;
        // }
        const Identifier i = P_to_identifier(p, k);
        P_next_token(p);

        SpannedIdentifier_LIST_push(&module_path, (SpannedIdentifier) {
            .identifier = i,
            .span = P_span(p, k)
        });

        P_require_having_next_token(p, TT_Semicolon);
        const Token nx = P_peek_token(p);
        if (!Token_cmp(nx, "::")) {
            break;
        }
        P_next_token(p);

        P_require_having_next_token(p, TT_Identifier);
        const Token nx3 = P_peek_token(p);
        if (Token_cmp(nx3, "{")) {
            nx_curly = true;
            break;
        }
    }

    if (nx_curly) {
        P_next_token(p);
        P_require_having_next_token(p, TT_EndCurlyBracket);

        if (Token_cmp(P_peek_token(p), "*")) {
            P_next_token(p);
            P_require_next_be(p, TT_EndCurlyBracket, SV_from_str_len("}", 1));
            const Token semi = P_require_semicolon()

            IR_import_LIST_push(&p->type_table.imports, (IR_import) {
                .kind = IR_IMPORT_KIND__Wildcard,
                .module_path = module_path,
                // .alias = (SpannedIdentifier){0},
                .items = (SpannedIdentifier_LIST){0},
                .span = TS_merge(&(TokenSpan){.sv = *import_kw, .file_id = p->module_path_id}, &(TokenSpan){.sv = *semi, .file_id = p->module_path_id}),
                .resolved_module_id = 0
            });
            return;
        }
        SpannedIdentifier_LIST items = SpannedIdentifier_LIST_new();


        P_require_having_next_token(p, TT_Identifier);
        const Token fi = P_next_token(p);
        const Identifier fii = P_to_identifier(p, fi);
        SpannedIdentifier_LIST_push(&items, (SpannedIdentifier){
            .identifier = fii,
            .span = P_span(p, fi)
        });

        while (1) {
            if (!P_has_next(p)) {
                break;
            }
            const Token comma = P_peek_token(p);
            if (Token_cmp(comma, "}")) {
                break;
            }
            if (!Token_cmp(comma, ",")) {
                P_syntax_error(p, comma, SV_from_str("expected ',' or '}'"));
                exit(1);
            }

            P_next_token(p);
            P_require_having_next_token(p, TT_Identifier);
            const Token item = P_peek_token(p);
            if (Token_cmp(item, "}")) {
                break;
            }
            const Identifier itemi = P_to_identifier(p, item);
            P_next_token(p);
            SpannedIdentifier_LIST_push(&items, (SpannedIdentifier){
                .identifier = itemi,
                .span = P_span(p, item)
            });
        }


        P_require_next_be(p, TT_EndCurlyBracket, SV_from_str_len("}", 1));
        const Token semi = P_require_semicolon()

        IR_import_LIST_push(&p->type_table.imports, (IR_import) {
            .kind = IR_IMPORT_KIND__Selective,
            .module_path = module_path,
            // .alias = (SpannedIdentifier){0},
            .items = items,
            .span = TS_merge(&(TokenSpan){.sv = *import_kw, .file_id = p->module_path_id}, &(TokenSpan){.sv = *semi, .file_id = p->module_path_id}),
            .resolved_module_id = 0
        });
        return;
    } else {
        // either with or without AS
        const Token as = P_peek_token(p);
        // if (Token_cmp(as, "as")) {
        //     P_next_token(p);
        //
        //     P_require_having_next_token(p, TT_Identifier);
        //     const Token alias = P_next_token(p);
        //     const Identifier aliasi = P_to_identifier(p, alias);
        //
        //     P_require_semicolon()
        //     IR_import_LIST_push(&p->type_table.imports, (IR_import) {
        //         .kind = IR_IMPORT_KIND__Module,
        //         .module_path = module_path,
        //         .alias = (SpannedIdentifier){
        //             .identifier = aliasi,
        //             .span = (TokenSpan) {*alias}
        //         },
        //         .items = (SpannedIdentifier_LIST){0}
        //     });
        //     return;
        // } else
        {
            const Token semi = P_require_semicolon()
            IR_import_LIST_push(&p->type_table.imports, (IR_import) {
                .kind = IR_IMPORT_KIND__Module,
                .module_path = module_path,
                // .alias = (SpannedIdentifier){0},
                .items = (SpannedIdentifier_LIST){0},
                .span = TS_merge(&(TokenSpan){.sv = *import_kw, .file_id = p->module_path_id}, &(TokenSpan){.sv = *semi, .file_id = p->module_path_id}),
                .resolved_module_id = 0
            });
            return;
        }

    }
    UNREACHABLE()
}

IR_attribute_LIST P_get_top_attributes(Parser* p) {
    IR_attribute_LIST attrs = {0};
    while (P_has_next(p) && Token_cmp(P_peek_token(p), "@")) {
        const Token at_tok = P_next_token(p);
        P_require_having_next_token(p, TT_Identifier);
        const Token attr_name_tok = P_next_token(p);
        if (!P_is_valid_identifier(attr_name_tok) ||
            Token_cmp(attr_name_tok, "struct") ||
            Token_cmp(attr_name_tok, "enum") ||
            Token_cmp(attr_name_tok, "generic") ||
            Token_cmp(attr_name_tok, "extern") ||
            Token_cmp(attr_name_tok, "import")) {
            P_syntax_error(p, at_tok, SV_from_str("expected attribute name after '@'"));
            exit(1);
        }
        const Identifier attr_name = P_to_identifier(p, attr_name_tok);
        const TokenSpan span = TS_merge(&(TokenSpan){.sv = *at_tok, .file_id = p->module_path_id}, &(TokenSpan){.sv = *attr_name_tok, .file_id = p->module_path_id});
        if (attrs.array == NULL) {
            attrs = IR_attribute_LIST_new();
        }
        IR_attribute_LIST_push(&attrs, (IR_attribute){
            .name = {attr_name, P_span(p, attr_name_tok)},
            .span = span,
        });
    }
    return attrs;
}

void P_reject_attrs_on_unsupported_decl(const Parser* restrict p, const IR_attribute_LIST* restrict attrs) {
    if (attrs->len > 0) {
        P_syntax_error(p, &attrs->array[0].span.sv,
                       SV_from_str("attributes are only supported on 'struct', 'enum', 'generic struct', and 'generic enum' declarations"));
        exit(1);
    }
}

void P_get_top(Parser* p) {
    const IR_attribute_LIST attrs = P_get_top_attributes(p);
    if (!P_has_next(p)) {
        P_reject_attrs_on_unsupported_decl(p, &attrs);
        return;
    }
    const Token t1 = P_peek_token(p);
    if (Token_cmp(t1, "struct")) {
        P_get_top_struct(p, attrs);
    } else if (Token_cmp(t1, "enum")) {
        P_get_top_enum(p, attrs);
    } else if (Token_cmp(t1, "generic")) {
        P_next_token(p);
        P_require_having_next_token(p, TT_Identifier);
        const Token t2 = P_peek_token(p);
        if (Token_cmp(t2, "struct")) {
            P_next_token(p);
            P_get_top_generic_struct(p, attrs);
        } else if (Token_cmp(t2, "enum")) {
            P_next_token(p);
            P_get_top_generic_enum(p, attrs);
        } else {
            P_reject_attrs_on_unsupported_decl(p, &attrs);
            P_get_top_generic_function(p);
        }
    } else if (Token_cmp(t1, "extern")) {
        P_reject_attrs_on_unsupported_decl(p, &attrs);
        P_next_token(p);
        P_require_having_next_token(p, TT_Identifier);
        const Token t2 = P_peek_token(p);
        if (Token_cmp(t2, "type")) {
            P_next_token(p);
            P_get_top_extern_type(p);
        } else {
            P_get_top_extern_fn(p);
        }
    } else if (Token_cmp(t1, "import")){
        P_reject_attrs_on_unsupported_decl(p, &attrs);
        P_get_top_import(p);
    } else {
        P_reject_attrs_on_unsupported_decl(p, &attrs);
        P_get_top_fn(p);
    }
}


Parser parse(
    SVList* restrict tokens,
    const SourceInfo source_info,
    // const TargetInfo target_info,
    GlobalCompilerState* restrict global_compiler_state
    // khash_t(sv_u64_map)* restrict identifier_map,
    // IR_func_LIST* restrict functions,
    // CFFI_IR_extern_fn_LIST* restrict external_functions
) {
    Parser p = (Parser){
        SVList_to_view(tokens),
        source_info.source,
        source_info.source_filename,
        source_info.module_path_id,
        IR_func_LIST_new(),
        global_compiler_state,
        NULL,
        NULL,
        0,
        (P_compilation_scope_LIST){0},
        NULL,
        (IR_incomplete_TypeTable){
            IR_structdef_LIST_new(),
            IR_enumdef_LIST_new(),
            IR_generic_structdef_LIST_new(),
            IR_generic_enumdef_LIST_new(),
            SpannedIdentifier_LIST_new(),
            IR_import_LIST_new()
        },
        CFFI_IR_extern_fn_LIST_new(),
        IR_generic_function_LIST_new(),
        (P_temp_drop_scope_LIST){0}
    };

    init__compiler_builtin__tc_types(p.global_compiler_state->identifier_map, &p.global_compiler_state->identifier_map_cnt, &p.global_compiler_state->target_info);


    // ---------------------------------------------------------------------------------

    while (P_has_next(&p)) {
        P_get_top(&p);
    }


    // ---------------------------------------------------------------------------------


    // printf("GENERICS:\n");
    // printf("  STRUCTS:\n");
    // for (size_t n=0; n<p.type_table.generic_structs.len; n++) {
    //     const IR_generic_structdef sd = p.type_table.generic_structs.array[n];
    //     const SV name = SV_from_identifiermap_lookup(p.identifier_map, sd.name);
    //     printf("    '"SV_format"'<", SV_v_args(name));
    //     for (size_t k=0;k<sd.generic_args.len;k++) {
    //         const SV generic_arg = SV_from_identifiermap_lookup(p.identifier_map, sd.generic_args.array[k]);
    //         printf(SV_format, SV_v_args(generic_arg));
    //         if (k+1 != sd.generic_args.len)
    //             printf(", ");
    //     }
    //     printf("> {\n");
    //     for (size_t j=0; j < sd.fields.len; j++) {
    //         const IR_field f = sd.fields.array[j];
    //         const SV field_name = SV_from_identifiermap_lookup(p.identifier_map, f.name);
    //         printf("      ");
    //         print_IR_typeuse(&f.type, p.identifier_map);
    //         printf(" "SV_format";\n", SV_v_args(field_name));
    //     }
    //     printf("    }\n");
    // }
    // printf("  ENUMS:\n");
    // for (size_t n=0; n<p.type_table.generic_enums.len; n++) {
    //     const IR_generic_enumdef ed = p.type_table.generic_enums.array[n];
    //     const SV name = SV_from_identifiermap_lookup(p.identifier_map, ed.name);
    //     printf("    '"SV_format"'<", SV_v_args(name));
    //     for (size_t k=0;k<ed.generic_args.len;k++) {
    //         const SV generic_arg = SV_from_identifiermap_lookup(p.identifier_map, ed.generic_args.array[k]);
    //         printf(SV_format, SV_v_args(generic_arg));
    //         if (k+1 != ed.generic_args.len)
    //             printf(", ");
    //     }
    //     printf("> {\n");
    //     for (size_t j=0; j < ed.variants.len; j++) {
    //         const IR_enumdef_variant v = ed.variants.array[j];
    //         const SV v_name = SV_from_identifiermap_lookup(p.identifier_map, v.name);
    //         printf("      "SV_format, SV_v_args(v_name));
    //         if (v.values_len != 0) {
    //             printf("(");
    //             for (size_t h=0; h<v.values_len; h++) {
    //                 print_IR_typeuse(&v.values[h], p.identifier_map);
    //                 if (h + 1 != v.values_len) {
    //                     printf(", ");
    //                 }
    //             }
    //             printf(")");
    //         }
    //         if (j + 1 != ed.variants.len) {
    //             printf(",");
    //         }
    //         printf("\n");
    //     }
    //     printf("    }\n");
    // }


    // ---------------------------------------------------------------------------------

    return p;
}
