#include "ir.h"
#include <inttypes.h>
#include "typecompletion.h"
#include "passes/parser/parser.h"

#include "utils/color.h"
#include "utils/dev.h"
#include <ctype.h>

#include "utils/str.h"

void print_IR_typeuse(const IR_typeuse* restrict ty, const khash_t(sv_u64_map)* restrict identifier_map) {

    switch (ty->tt_ty) {
        case IR_TY_Void: { printf("Void"); return; }
        case IR_TY_Primitive: {
            const SV k = TC_Primitive_TY_to_SV(ty->info.primitive);
            printf(SV_format, SV_v_args(k));
            return;
        }
        case IR_TY_Named: {
            for(size_t n = 0; n < ty->info.named.path.len; n++) {
                const SV* sv = &ty->info.named.path.array[n].span.sv;
                printf(SV_format, SV_p_args(sv));
                if (n + 1 != ty->info.named.path.len) {
                    printf("::");
                }
            }
            return;
        }
        case IR_TY_Ref: {
            printf("Ref<");
            print_IR_typeuse(ty->info.ref.contained, identifier_map);
            printf(">");
            return;
        }
        case IR_TY_MutRef: {
            printf("MutRef<");
            print_IR_typeuse(ty->info.ref.contained, identifier_map);
            printf(">");
            return;
        }
        case IR_TY_Box: {
            printf("Box<");
            print_IR_typeuse(ty->info.box.contained, identifier_map);
            printf(">");
            return;
        }
        case IR_TY_Slice: {
            printf("Slice<");
            print_IR_typeuse(ty->info.slice.contained, identifier_map);
            printf(">");
            return;
        }
        case IR_TY_MutSlice: {
            printf("MutSlice<");
            print_IR_typeuse(ty->info.slice.contained, identifier_map);
            printf(">");
            return;
        }
        case IR_TY_Array: {
            printf("Array<");
            print_IR_typeuse(ty->info.array.contained, identifier_map);
            printf(", %u>", ty->info.array.array_const_size);
            return;
        }
        case IR_TY_List: {
            printf("List<");
            print_IR_typeuse(ty->info.list.contained, identifier_map);
            printf(">");
            return;
        }
        case IR_TY_Generic: {
            for(size_t n = 0; n < ty->info.generic.path.len; n++) {
                const SV* sv = &ty->info.generic.path.array[n].span.sv;
                printf(SV_format, SV_p_args(sv));
                if (n + 1 != ty->info.generic.path.len) {
                    printf("::");
                }
            }
            printf("<");

            for (size_t n = 0; n < ty->info.generic.contained_len; n++) {
                print_IR_typeuse(&ty->info.generic.contained[n], identifier_map);
                if (n + 1 != ty->info.generic.contained_len) {
                    printf(", ");
                }
            }

            printf(">");
            return;
        }
    }
    UNREACHABLE()
}


#define MAKE_SV_LIT(X) (SV){.start=X, .len=sizeof(X)-1}
SV format_IR_typeuse_inner(const SV buffer, const IR_typeuse* restrict ty, const khash_t(sv_u64_map)* restrict identifier_map) {
    switch (ty->tt_ty) {
        case IR_TY_Void: {
            return append_and_advance_buff(&buffer, MAKE_SV_LIT("Void"));
        }
        case IR_TY_Primitive: {
            return append_and_advance_buff(&buffer, TC_Primitive_TY_to_SV(ty->info.primitive));
        }
        case IR_TY_Named: {
            SV nx = buffer;
            for (size_t n = 0; n < ty->info.named.path.len; n++) {
                nx = append_and_advance_buff(&nx, ty->info.named.path.array[n].span.sv);
                if (n + 1 != ty->info.named.path.len) {
                    nx = append_and_advance_buff(&nx, MAKE_SV_LIT("::"));
                }
            }

            return nx;
        }
        case IR_TY_Ref: {
            const SV v1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("Ref<"));
            const SV v2 = format_IR_typeuse_inner(v1, ty->info.ref.contained, identifier_map);
            return append_and_advance_buff(&v2, MAKE_SV_LIT(">"));
        }
        case IR_TY_MutRef: {
            const SV v1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("MutRef<"));
            const SV v2 = format_IR_typeuse_inner(v1, ty->info.ref.contained, identifier_map);
            return append_and_advance_buff(&v2, MAKE_SV_LIT(">"));
        }
        case IR_TY_Box: {
            const SV v1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("Box<"));
            const SV v2 = format_IR_typeuse_inner(v1, ty->info.box.contained, identifier_map);
            return append_and_advance_buff(&v2, MAKE_SV_LIT(">"));
        }
        case IR_TY_Slice: {
            const SV v1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("Slice<"));
            const SV v2 = format_IR_typeuse_inner(v1, ty->info.slice.contained, identifier_map);
            return append_and_advance_buff(&v2, MAKE_SV_LIT(">"));
        }
        case IR_TY_MutSlice: {
            const SV v1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("MutSlice<"));
            const SV v2 = format_IR_typeuse_inner(v1, ty->info.slice.contained, identifier_map);
            return append_and_advance_buff(&v2, MAKE_SV_LIT(">"));
        }
        case IR_TY_List: {
            const SV v1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("List<"));
            const SV v2 = format_IR_typeuse_inner(v1, ty->info.list.contained, identifier_map);
            return append_and_advance_buff(&v2, MAKE_SV_LIT(">"));
        }
        case IR_TY_Array: {
            const SV v1 = append_and_advance_buff(&buffer, MAKE_SV_LIT("Array<"));
            const SV v2 = format_IR_typeuse_inner(v1, ty->info.array.contained, identifier_map);
            const SV v3 = append_and_advance_buff(&v2, MAKE_SV_LIT(", "));
            const int len = snprintf((char*)v3.start, v3.len, "{%u}", ty->info.array.array_const_size);
            const SV v4 = (SV){.start = v3.start + len, .len = v3.len - len };
            return append_and_advance_buff(&v4, MAKE_SV_LIT(">"));
        }
        case IR_TY_Generic: {
            SV nx1 = buffer;
            for (size_t n = 0; n < ty->info.generic.path.len; n++) {
                nx1 = append_and_advance_buff(&nx1, ty->info.generic.path.array[n].span.sv);
                if (n + 1 != ty->info.generic.path.len) {
                    nx1 = append_and_advance_buff(&nx1, MAKE_SV_LIT("::"));
                }
            }

            const SV v1 = nx1;
            const SV v2 = append_and_advance_buff(&v1, MAKE_SV_LIT("<"));

            SV nx2 = v2;
            for (size_t i=0; i < ty->info.generic.contained_len; i++) {
                nx2 = format_IR_typeuse_inner(nx2, &ty->info.generic.contained[i], identifier_map);
                if (i+1 != ty->info.generic.contained_len) {
                    nx2 = append_and_advance_buff(&nx2, MAKE_SV_LIT(", "));
                }
            }
            return append_and_advance_buff(&nx2, MAKE_SV_LIT(">"));
        }
    }
    UNREACHABLE()
}

SV format_IR_typeuse(const IR_typeuse* restrict ty, const khash_t(sv_u64_map)* restrict identifier_map) {
    const size_t MAX_SIZE = 1024;
    char* buff = malloc(sizeof(char)*MAX_SIZE);
    const SV buffer = (SV) {.start = buff, .len = MAX_SIZE };
    const SV ret = format_IR_typeuse_inner(buffer, ty, identifier_map);
    char* new_buff = realloc(buff, ret.start - buffer.start);
    return (SV) { .start = new_buff, .len = ret.start - buffer.start};
}

void print_IR_instr(const IR_instr* restrict instr, const khash_t(sv_u64_map)* restrict identifier_map) {
    switch (instr->ty) {
        case IR_INST_TY__INVALID: {
            printf(C_RED"INVALID IR"C_RESET);
            break;
        }

        case IR_INST_TY__PHI: {
            printf("%%%" PRIu64 " = PHI { ", instr->info.phi.dest.val);
            for (size_t n = 0; n < instr->info.phi.args->len; n++) {
                const IR_temporal_block_phi_record val = instr->info.phi.args->array[n];
                printf("%%%" PRIu64 " BLOCK<%zu>", val.temp.val, val.block);
                if (n+1 < instr->info.phi.args->len) {
                    printf(", ");
                }
            }
            printf("}");
            break;
        }

        case IR_INST_TY__DROP: {
            const SV var_sv = instr->info.drop.var_name.span.sv;
            if (instr->info.drop.type != NULL) {
                const SV d_t_sv = format_IR_typeuse(instr->info.drop.type, identifier_map);
                if (var_sv.len > 0) {
                    printf("DROP $"SV_format" %%%" PRIu64 " '"SV_format"'", SV_v_args(var_sv), instr->info.drop.dest.val, SV_v_args(d_t_sv));
                } else {
                    printf("DROP %%%" PRIu64 " '"SV_format"'", instr->info.drop.dest.val, SV_v_args(d_t_sv));
                }
            } else {
                if (var_sv.len > 0) {
                    printf("DROP $"SV_format" %%%" PRIu64 " <inferred>", SV_v_args(var_sv), instr->info.drop.dest.val);
                } else {
                    printf("DROP %%%" PRIu64 " <inferred>", instr->info.drop.dest.val);
                }
            }
            break;
        }

        case IR_INST_TY__MOVE: {
            printf("%%%" PRIu64 " = MOVE %%%" PRIu64, instr->info.move.dest.val, instr->info.move.src.val);
            break;
        }

        case IR_INST_TY__ASSIGN: {
            printf("%%%" PRIu64 " = ASSIGN .old=", instr->info.assign.dest.val);
            if (instr->info.assign.old.val == 0) {
                printf("None");
            } else {
                printf("%%%" PRIu64, instr->info.assign.old.val);
            }
            printf(", .new=%%%" PRIu64, instr->info.assign.new.val);
            break;
        }

        case IR_INST_TY__REF_OF: {
            printf("%%%" PRIu64 " = %s %%%" PRIu64, instr->info.ref_of.dest.val, instr->info.ref_of.is_mut ? "MUT_REF_OF" : "REF_OF", instr->info.ref_of.src.val);
            break;
        }

        case IR_INST_TY__VAR_DECL: {
            const SV t_sv = format_IR_typeuse(instr->info.var_decl.type, identifier_map);
            printf("VAR_DECL $"SV_format" %%%" PRIu64 " {"SV_format"}", SV_v_args(instr->info.var_decl.var_name.span.sv), instr->info.var_decl.dest.val, SV_v_args(t_sv));
            break;
        }

        case IR_INST_TY__EXPLICIT_CAST: {
            const SV t_sv = format_IR_typeuse(instr->info.explicit_cast.type, identifier_map);
            printf("%%%" PRIu64 " = CAST{"SV_format"}(%%%" PRIu64 ")", instr->info.explicit_cast.dest.val, SV_v_args(t_sv), instr->info.explicit_cast.src.val);
            break;
        }

        case IR_INST_TY__STORE_PTR: {
            printf("STORE_PTR INTO %%%" PRIu64 " VALUE %%%" PRIu64, instr->info.store_ptr.ptr.val, instr->info.store_ptr.value.val);
            break;
        }




        case IR_INST_TY__CONST_INT: {
            printf("%%%" PRIu64 " = CONST_INT %" PRId64, instr->info.const_int.dest.val, instr->info.const_int.val);
            break;
        }
        case IR_INST_TY__CONST_FLOAT: {
            printf("%%%" PRIu64 " = CONST_FLOAT %f", instr->info.const_float.dest.val, instr->info.const_float.val);
            break;
        }
        case IR_INST_TY__CONST_STRING: {
            printf("%%%" PRIu64 " = CONST_STRING \"", instr->info.const_string.dest.val);
            const SV val = SV_from_identifiermap_lookup(identifier_map, instr->info.const_string.string);
            for (size_t i = 0; i < val.len; i++) {
                unsigned char c = val.start[i];
                if (c == '\n') printf("\\n");
                else if (c == '\t') printf("\\t");
                else if (c == '\r') printf("\\r");
                else if (c == '\\') printf("\\\\");
                else if (isprint(c)) putchar(c);
                else printf("\\x%02X", c);
            }
            printf("\"");
            break;
        }
        case IR_INST_TY__MAKE_ARRAY: {
            printf("%%%" PRIu64 " = MAKE_ARRAY [", instr->info.make_array.dest.val);
            for (size_t i = 0; i < instr->info.make_array.items->len; i++) {
                printf("%%%" PRIu64, instr->info.make_array.items->array[i].val);
                if (i+1 != instr->info.make_array.items->len) {
                    printf(", ");
                }
            }
            putc(']' ,stdout);
            break;
        }
        case IR_INST_TY__MAKE_STRUCT: {
            const SV st_sv = format_IR_typeuse(instr->info.make_struct.type, identifier_map);
            printf("%%%" PRIu64 " = MAKE_STRUCT '"SV_format"' {", instr->info.make_struct.dest.val, SV_v_args(st_sv));
            for (size_t i = 0; i < instr->info.make_struct.args->len; i++) {
                const IR_named_value v = instr->info.make_struct.args->array[i];
                printf("'."SV_format"' = %%%" PRIu64, SV_v_args(v.name.span.sv), v.value.val);
                if (i+1 != instr->info.make_struct.args->len) {
                    printf(", ");
                }
            }
            putc('}' ,stdout);
            break;
        }
        case IR_INST_TY__MAKE_ENUM: {
            // const SV variant = SV_from_identifiermap_lookup(identifier_map, instr->info.make_enum.variant);
            const SV variant = instr->info.make_enum.variant.span.sv;
            const SV e_t_sv = format_IR_typeuse(instr->info.make_enum.type, identifier_map);
            printf("%%%" PRIu64 " = MAKE_ENUM '"SV_format"'::'"SV_format"' ", instr->info.make_enum.dest.val, SV_v_args(e_t_sv), SV_v_args(variant));
            if (instr->info.make_enum.args->len == 0) {
                printf("()");
                break;
            }
            printf("( ");
            for (size_t n = 0; n < instr->info.make_enum.args->len; n++) {
                printf("%%%" PRIu64, instr->info.make_enum.args->array[n].val);
                if (n + 1 != instr->info.make_enum.args->len) {
                    printf(", ");
                }
            }
            printf(" )");
            break;
        }
        case IR_INST_TY__MAKE_ENUM_FROM_VALUE: {
            const SV e_t_sv = format_IR_typeuse(instr->info.make_enum_from_value.type, identifier_map);
            printf("%%%" PRIu64 " = MAKE_ENUM_FROM_VALUE '"SV_format"' ( %%%" PRIu64 " )",
                   instr->info.make_enum_from_value.dest.val,
                   SV_v_args(e_t_sv),
                   instr->info.make_enum_from_value.src.val);
            break;
        }


        case IR_INST_TY__OP_ADD: {
            printf("%%%" PRIu64 " = ADD %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }
        case IR_INST_TY__OP_SUB: {
            printf("%%%" PRIu64 " = SUB %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }
        case IR_INST_TY__OP_DIV: {
            printf("%%%" PRIu64 " = DIV %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }
        case IR_INST_TY__OP_MUL: {
            printf("%%%" PRIu64 " = MUL %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }
        case IR_INST_TY__OP_POW: {
            printf("%%%" PRIu64 " = POW %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }


        // case IR_INST_TY__OP_OR: {
        //     printf("%%%lu = OR %%%lu, %%%lu", instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
        //     break;
        // }
        // case IR_INST_TY__OP_AND: {
        //     printf("%%%lu = AND %%%lu, %%%lu", instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
        //     break;
        // }



        case IR_INST_TY__OP_CMP_EQ: {
            printf("%%%" PRIu64 " = CMP_EQ %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }
        case IR_INST_TY__OP_CMP_NOT_EQ: {
            printf("%%%" PRIu64 " = CMP_NOT_EQ %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }
        case IR_INST_TY__OP_CMP_LESS: {
            printf("%%%" PRIu64 " = CMP_LESS %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }
        case IR_INST_TY__OP_CMP_LESS_EQ: {
            printf("%%%" PRIu64 " = CMP_LESS_EQ %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }
        case IR_INST_TY__OP_CMP_GREATER: {
            printf("%%%" PRIu64 " = CMP_GREATER %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }
        case IR_INST_TY__OP_CMP_GREATER_EQ: {
            printf("%%%" PRIu64 " = CMP_GREATER_EQ %%%" PRIu64 ", %%%" PRIu64, instr->info.math_cmp_boolean_op.dest.val, instr->info.math_cmp_boolean_op.src1.val, instr->info.math_cmp_boolean_op.src2.val);
            break;
        }



        case IR_INST_TY__BRANCH: {
            printf("BR %%%" PRIu64 ", (TRUE)->BLOCK<%zu>, (FALSE)->BLOCK<%zu>", instr->info.branch.cond.val, instr->info.branch.branch_true, instr->info.branch.branch_false);
            break;
        }
        case IR_INST_TY__JUMP: {
            printf("JUMP BLOCK<%zu>", instr->info.jump.block);
            break;
        }

        case IR_INST_TY__TO_BOOL: {
            printf("%%%" PRIu64 " = TO_BOOL %%%" PRIu64, instr->info.to_bool.dest.val, instr->info.to_bool.src.val);
            break;
        }
        case IR_INST_TY__OP_NOT: {
            printf("%%%" PRIu64 " = OP_NOT %%%" PRIu64, instr->info.op_not.dest.val, instr->info.op_not.src.val);
            break;
        }

        case IR_INST_TY__RETURN_VOID: {
            printf("RETURN VOID");
            break;
        }
        case IR_INST_TY__RETURN: {
            printf("RETURN %%%" PRIu64, instr->info.return_value.val);
            break;
        }
        case IR_INST_TY__GET_STRUCT_FIELD_PTR: {
            printf("%%%" PRIu64 " = GET_FIELD_PTR %%%" PRIu64 ", '."SV_format"'", instr->info.get_struct_field_ptr.dest.val, instr->info.get_struct_field_ptr.struct_ptr.val, SV_v_args(instr->info.get_struct_field_ptr.field_name.span.sv));
            break;
        }
        case IR_INST_TY__INDEX_PTR: {
            printf("%%%" PRIu64 " = INDEX_PTR %%%" PRIu64 " [ %s%%%" PRIu64 " ]", instr->info.index_ptr.dest.val, instr->info.index_ptr.array_ptr.val, instr->info.index_ptr.is_reverse ? "^" : "", instr->info.index_ptr.index_val.val);
            break;
        }
        case IR_INST_TY__SUBSLICE: {
            printf("%%%" PRIu64 " = SUBSLICE %%%" PRIu64 " [ ", instr->info.subslice.dest.val, instr->info.subslice.array_ptr.val);
            if (instr->info.subslice.has_start) {
                printf("%%%" PRIu64, instr->info.subslice.start_val.val);
            }
            printf("..");
            if (instr->info.subslice.has_end) {
                printf("%%%" PRIu64, instr->info.subslice.end_val.val);
            }
            printf(" ]");
            break;
        }
        case IR_INST_TY__READ_PTR: {
            printf("%%%" PRIu64 " = READ_PTR %%%" PRIu64, instr->info.read_ptr.dest.val, instr->info.read_ptr.ptr.val);
            break;
        }
        case IR_INST_TY__FN_CALL_RETVOID: {
            printf("CALL <"SV_format"> (", SV_v_args(instr->info.fn_call_retvoid.span.sv));
            for (size_t i = 0; i < instr->info.fn_call_retvoid.args->len; i++) {
                printf("%%%" PRIu64, instr->info.fn_call_retvoid.args->array[i].val);
                if (i+1 != instr->info.fn_call_retvoid.args->len) {
                    printf(", ");
                }
            }
            putc(')' ,stdout);
            break;
        }
        case IR_INST_TY__FN_CALL_RETVAL: {
            printf("%%%" PRIu64 " = CALL <"SV_format"> (", instr->info.fn_call_retval.dest.val, SV_v_args(instr->info.fn_call_retval.span.sv));
            for (size_t i = 0; i < instr->info.fn_call_retval.args->len; i++) {
                printf("%%%" PRIu64, instr->info.fn_call_retval.args->array[i].val);
                if (i+1 != instr->info.fn_call_retval.args->len) {
                    printf(", ");
                }
            }
            putc(')' ,stdout);
            break;
        }
        case IR_INST_TY__MATCH_META__TARGET: {
            printf("META: MATCH%s: TARGET %%%" PRIu64, instr->info.match_meta__target.is_mut ? " MUT" : "", instr->info.match_meta__target.target.val);
            break;
        }
        case IR_INST_TY__MATCH_META__MATCH: {
            printf("META: MATCH (%%%" PRIu64 ") { ...patterns }", instr->info.match_meta__target.target.val);
            break;
        }
        case ENUM_GET_FIELD_PTR: {
            printf("%%%" PRIu64 " = ENUM_GET_FIELD_PTR from %%%" PRIu64 " as "SV_format"::"SV_format" %u-nth value",
                instr->info.enum_get_field_ptr.dest.val,
                instr->info.enum_get_field_ptr.enum_src.val,
                SV_v_args(instr->info.enum_get_field_ptr.enum_name.span.sv), SV_v_args(instr->info.enum_get_field_ptr.variant_name.span.sv), instr->info.enum_get_field_ptr.value_nth);
            break;
        }
        case IR_INST_TY__ENUM_VARIANT_NUMBER_EXTRACT: {
            printf("%%%" PRIu64 " = ENUM_VARIANT_NUMBER of enum %%%" PRIu64, instr->info.enum_variant_number_extract.dest.val, instr->info.enum_variant_number_extract.enum_src.val);
            break;
        }
        case IR_INST_TY__ENUM_VARIANT_NUMBER_FROM_TYPE: {
            const SV enum_name = SV_from_identifiermap_lookup(identifier_map, instr->info.enum_variant_number_from_type.enum_name.identifier);
            const SV variant_name = SV_from_identifiermap_lookup(identifier_map, instr->info.enum_variant_number_from_type.variant_name.identifier);
            printf("%%%" PRIu64 " = ENUM_VARIANT_NUMBER of '"SV_format"'::'"SV_format"'", instr->info.enum_variant_number_from_type.dest.val, SV_v_args(enum_name), SV_v_args(variant_name));
            break;
        }
        case IR_INST_TY__MAKE_BOX: {
            printf("%%%" PRIu64 " = MAKE_BOX %%%" PRIu64, instr->info.make_box.dest.val, instr->info.make_box.src.val);
            break;
        }
    }
}

