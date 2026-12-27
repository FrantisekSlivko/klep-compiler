#include "mir.h"
#include <ctype.h>
#include <inttypes.h>

void mir_emit(MIR_instr_LIST* restrict mir_instr_list, const MIR_instr instr) {
    MIR_instr_LIST_push(mir_instr_list, instr);
}



void print_MIR_instr(const MIR_instr* restrict instr, const khash_t(sv_u64_map)* restrict identifier_map) {
    (void)identifier_map;
    switch (instr->type) {
        case MIR_TY__INVALID: {
            printf("INVALID");
            break;
        }
        case MIR_TY__ALLOC_STACK: {
            printf("%%%" PRIu64 " = ALLOC_STACK", instr->info.alloc_stack.dest);
            break;
        }
        case MIR_TY__ALLOC_HEAP: {
            printf("%%%" PRIu64 " = ALLOC_HEAP", instr->info.alloc_heap.dest);
            if (instr->info.alloc_heap.use_size_temp) {
                printf(" (size=%%%" PRIu64 ")", instr->info.alloc_heap.size);
            }
            break;
        }
        case MIR_TY__CONST_INT: {
            printf("%%%" PRIu64 " = CONST_INT %" PRId64, instr->info.const_int.dest, instr->info.const_int.val);
            break;
        }
        case MIR_TY__CONST_FLOAT: {
            printf("%%%" PRIu64 " = CONST_FLOAT %f", instr->info.const_float.dest, instr->info.const_float.val);
            break;
        }
        case MIR_TY__LOAD_PTR_TO_CONST_STRING: {
            printf("%%%" PRIu64 " = LOAD_PTR_TO_CONST_STRING \"", instr->info.load_ptr_const_string.dest);
            const SV val = instr->info.load_ptr_const_string.str_val;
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
        case MIR_TY__MOVE: {
            printf("%%%" PRIu64 " = MOVE %%%" PRIu64, instr->info.move.dest, instr->info.move.src);
            break;
        }
        case MIR_TY__COPY: {
            printf("%%%" PRIu64 " = COPY %%%" PRIu64, instr->info.move.dest, instr->info.move.src);
            break;
        }
        case MIR_TY__LOAD: {
            printf("%%%" PRIu64 " = LOAD %%%" PRIu64, instr->info.load.dest, instr->info.load.slot);
            break;
        }
        case MIR_TY__STORE_INIT: {
            printf("STORE_INIT INTO %%%" PRIu64 " VALUE %%%" PRIu64 "%s%s",
                instr->info.store.ptr,
                instr->info.store.val,
                instr->info.store.is_val_stack ? " (STACK)" : "",
                instr->info.store.is_move ? " (MOVE)" : " (COPY)");
            break;
        }
        case MIR_TY__STORE_ASSIGN: {
            printf("STORE_ASSIGN INTO %%%" PRIu64 " VALUE %%%" PRIu64 "%s%s",
                instr->info.store.ptr,
                instr->info.store.val,
                instr->info.store.is_val_stack ? " (STACK)" : "",
                instr->info.store.is_move ? " (MOVE)" : " (COPY)");
            break;
        }
        case MIR_TY__READ_PTR_COPY: {
            printf("%%%" PRIu64 " = READ_PTR_COPY %%%" PRIu64 " (offset=%" PRIu64 ", size=%" PRIu64 ")",
                instr->info.read_ptr.dest,
                instr->info.read_ptr.ptr,
                instr->info.read_ptr.offset,
                instr->info.read_ptr.read_size);
            break;
        }
        case MIR_TY__READ_PTR_MOVE: {
            printf("%%%" PRIu64 " = READ_PTR_MOVE %%%" PRIu64 " (offset=%" PRIu64 ", size=%" PRIu64 ")",
                instr->info.read_ptr.dest,
                instr->info.read_ptr.ptr,
                instr->info.read_ptr.offset,
                instr->info.read_ptr.read_size);
            break;
        }
        case MIR_TY__REF_OF: {
            const char* ref_kind = (instr->info.ref_of.is_mut || instr->info.ref_of.type.ty == TC_TY_MutRef) ? "MutRef" : "Ref";
            printf("%%%" PRIu64 " = REF_OF<%s> %%%" PRIu64, instr->info.ref_of.dest, ref_kind, instr->info.ref_of.src);
            break;
        }
        case MIR_TY__CALC_PTR: {
            const char* origin_str = "RAW";
            switch (instr->info.calc_ptr.origin) {
                case MIR_PTR_RAW: origin_str = "RAW"; break;
                case MIR_PTR_STRUCT_FIELD: origin_str = "FIELD"; break;
                case MIR_PTR_INDEX: origin_str = "INDEX"; break;
                case MIR_PTR_ENUM_PAYLOAD: origin_str = "ENUM_PAYLOAD"; break;
            }
            printf("%%%" PRIu64 " = CALC_PTR[%s#%u] %%%" PRIu64 " + %" PRIu64,
                instr->info.calc_ptr.dest,
                origin_str,
                instr->info.calc_ptr.field_or_variant_idx,
                instr->info.calc_ptr.base,
                instr->info.calc_ptr.offset);
            if (instr->info.calc_ptr.has_index) {
                printf(" + %%%" PRIu64 " * %" PRIu64, instr->info.calc_ptr.index, instr->info.calc_ptr.scale);
            }
            if (instr->info.calc_ptr.has_provenance_root) {
                printf(" (root=%%%" PRIu64 ")", instr->info.calc_ptr.provenance_root);
            }
            break;
        }
        case MIR_TY__STRUCT_INIT: {
            printf("%%%" PRIu64 " = STRUCT_INIT #%u {", instr->info.struct_init.dest, instr->info.struct_init.struct_type_id);
            for (size_t i = 0; i < instr->info.struct_init.fields.len; i++) {
                const MIR_struct_init_field f = instr->info.struct_init.fields.array[i];
                printf(" .offset(%u) = %%%" PRIu64, f.offset, f.temp);
                if (i + 1 != instr->info.struct_init.fields.len) {
                    printf(",");
                }
            }
            if (instr->info.struct_init.fields.len > 0) {
                printf(" ");
            }
            printf("}");
            break;
        }
        case MIR_TY__MAKE_ARRAY: {
            printf("%%%" PRIu64 " = MAKE_ARRAY [", instr->info.make_array.dest);
            for (size_t i = 0; i < instr->info.make_array.items.len; i++) {
                printf("%%%" PRIu64, instr->info.make_array.items.array[i]);
                if (i + 1 != instr->info.make_array.items.len) {
                    printf(", ");
                }
            }
            printf("]%s", instr->info.make_array.is_heap ? " (HEAP)" : "");
            break;
        }
        case MIR_TY__MAKE_ENUM: {
            printf("%%%" PRIu64 " = MAKE_ENUM #%u::variant#%" PRIu64 " ",
                instr->info.make_enum.dest,
                instr->info.make_enum.enum_type_id,
                instr->info.make_enum.variant_idx);
            if (instr->info.make_enum.args.len == 0) {
                printf("()");
                break;
            }
            printf("( ");
            for (size_t i = 0; i < instr->info.make_enum.args.len; i++) {
                printf("%%%" PRIu64, instr->info.make_enum.args.array[i]);
                if (i + 1 != instr->info.make_enum.args.len) {
                    printf(", ");
                }
            }
            printf(" )");
            break;
        }
        case MIR_TY__MAKE_ENUM_FROM_VALUE: {
            printf("%%%" PRIu64 " = MAKE_ENUM_FROM_VALUE #%u ( %%%" PRIu64 " )",
                instr->info.make_enum_from_value.dest,
                instr->info.make_enum_from_value.enum_type_id,
                instr->info.make_enum_from_value.src);
            break;
        }
        case MIR_TY__CAST: {
            const char* kind = instr->info.cast.cast_kind == MIR_CAST_EXPLICIT ? "EXPLICIT" : "IMPLICIT";
            const char* borrow = instr->info.cast.is_borrow_cast
                ? (instr->info.cast.is_mut_borrow ? " (MUT_BORROW)" : " (BORROW)")
                : "";
            printf("%%%" PRIu64 " = CAST(%%%" PRIu64 ") %s%s", instr->info.cast.dest, instr->info.cast.src, kind, borrow);
            break;
        }
        case MIR_TY__OP_BINOP: {
            const char* op_str = "UNKNOWN_BINOP";
            switch (instr->info.binop.op) {
                case MIR_BINOP_ADD: op_str = "ADD"; break;
                case MIR_BINOP_SUB: op_str = "SUB"; break;
                case MIR_BINOP_MUL: op_str = "MUL"; break;
                case MIR_BINOP_DIV: op_str = "DIV"; break;
                case MIR_BINOP_MOD: op_str = "MOD"; break;
                case MIR_BINOP_POW: op_str = "POW"; break;
                case MIR_BINOP_BIT_AND: op_str = "BIT_AND"; break;
                case MIR_BINOP_BIT_OR: op_str = "BIT_OR"; break;
                case MIR_BINOP_BIT_XOR: op_str = "BIT_XOR"; break;
                case MIR_BINOP_SHL: op_str = "SHL"; break;
                case MIR_BINOP_SHR: op_str = "SHR"; break;
            }
            printf("%%%" PRIu64 " = %s %%%" PRIu64 ", %%%" PRIu64,
                instr->info.binop.dest,
                op_str,
                instr->info.binop.a,
                instr->info.binop.b);
            break;
        }
        case MIR_TY__OP_CMP: {
            const char* cmp_str = "UNKNOWN_CMP";
            switch (instr->info.cmp.cmp_kind) {
                case MIR_CMP_EQ: cmp_str = "CMP_EQ"; break;
                case MIR_CMP_NOT_EQ: cmp_str = "CMP_NOT_EQ"; break;
                case MIR_CMP_LESS: cmp_str = "CMP_LESS"; break;
                case MIR_CMP_LESS_EQ: cmp_str = "CMP_LESS_EQ"; break;
                case MIR_CMP_GREATER: cmp_str = "CMP_GREATER"; break;
                case MIR_CMP_GREATER_EQ: cmp_str = "CMP_GREATER_EQ"; break;
            }
            printf("%%%" PRIu64 " = %s %%%" PRIu64 ", %%%" PRIu64,
                instr->info.cmp.dest,
                cmp_str,
                instr->info.cmp.a,
                instr->info.cmp.b);
            break;
        }
        case MIR_TY__BRANCH: {
            printf("BR %%%" PRIu64 ", (TRUE)->BLOCK<%" PRIu64 ">, (FALSE)->BLOCK<%" PRIu64 ">",
                instr->info.branch.cond,
                instr->info.branch.branch_true,
                instr->info.branch.branch_false);
            break;
        }
        case MIR_TY__JUMP: {
            printf("JUMP BLOCK<%" PRIu64 ">", instr->info.jump.target_block);
            break;
        }
        case MIR_TY__CALL: {
            if (instr->info.call.has_dest) {
                printf("%%%" PRIu64 " = ", instr->info.call.dest);
            }
            const SV fn_name = instr->info.call.fn_name.span.sv.len > 0
                ? instr->info.call.fn_name.span.sv
                : instr->info.call.raw_name;
            printf("CALL <"SV_format"> (", SV_v_args(fn_name));
            bool first_arg = true;
            for (size_t i = 0; i < instr->info.call.args.len; i++) {
                if (instr->info.call.is_variadic && i == instr->info.call.variadic_start_idx) {
                    if (!first_arg) printf(", ");
                    printf("...");
                    first_arg = false;
                }
                if (!first_arg) printf(", ");
                if (i < instr->info.call.arg_is_bound.len && instr->info.call.arg_is_bound.array[i]) {
                    printf("bound ");
                }
                printf("%%%" PRIu64, instr->info.call.args.array[i]);
                first_arg = false;
            }
            if (instr->info.call.is_variadic && instr->info.call.variadic_start_idx == instr->info.call.args.len) {
                if (!first_arg) printf(", ");
                printf("...");
            }
            printf(")");
            break;
        }
        case MIR_TY__BUILTIN_CALL: {
            if (instr->info.builtin_call.has_dest) {
                printf("%%%" PRIu64 " = ", instr->info.builtin_call.dest);
            }
            printf("BUILTIN_CALL #%d (", (int)instr->info.builtin_call.kind);
            for (size_t i = 0; i < instr->info.builtin_call.args.len; i++) {
                if (i < instr->info.builtin_call.arg_is_bound.len && instr->info.builtin_call.arg_is_bound.array[i]) {
                    printf("bound ");
                }
                printf("%%%" PRIu64, instr->info.builtin_call.args.array[i]);
                if (i + 1 != instr->info.builtin_call.args.len) {
                    printf(", ");
                }
            }
            printf(")");
            break;
        }
        case MIR_TY__INDIRECT_CALL: {
            if (instr->info.indirect_call.has_dest) {
                printf("%%%" PRIu64 " = ", instr->info.indirect_call.dest);
            }
            printf("INDIRECT_CALL %%%" PRIu64 " (", instr->info.indirect_call.fn_ptr);
            for (size_t i = 0; i < instr->info.indirect_call.args.len; i++) {
                if (i < instr->info.indirect_call.arg_is_bound.len && instr->info.indirect_call.arg_is_bound.array[i]) {
                    printf("bound ");
                }
                printf("%%%" PRIu64, instr->info.indirect_call.args.array[i]);
                if (i + 1 != instr->info.indirect_call.args.len) {
                    printf(", ");
                }
            }
            printf(")");
            break;
        }
        case MIR_TY__RETURN: {
            printf("RETURN %%%" PRIu64, instr->info.return_val.val);
            break;
        }
        case MIR_TY__RETURN_VOID: {
            printf("RETURN VOID");
            break;
        }
        case MIR_TY__DROP: {
            const char* kind_str = "";
            switch (instr->info.drop.kind) {
                case MIR_DROP_VALUE: kind_str = ""; break;
                case MIR_DROP_SLOT_CONTENTS: kind_str = " (slot_contents)"; break;
                case MIR_DROP_DEREF_CONTENTS: kind_str = " (deref_contents)"; break;
                case MIR_DROP_BOX_SHELL: kind_str = " (box_shell)"; break;
            }
            printf("DROP %%%" PRIu64 "%s", instr->info.drop.dest, kind_str);
            if (instr->info.drop.has_drop_flag) {
                printf(" if %%%" PRIu64, instr->info.drop.drop_flag_temp);
            }
            break;
        }
        case MIR_TY__PHI: {
            printf("%%%" PRIu64 " = PHI { ", instr->info.phi.dest);
            for (size_t i = 0; i < instr->info.phi.args.len; i++) {
                const MIR_phi_arg arg = instr->info.phi.args.array[i];
                printf("%%%" PRIu64 " BLOCK<%" PRIu64 ">", arg.temp, arg.block_id);
                if (i + 1 != instr->info.phi.args.len) {
                    printf(", ");
                }
            }
            printf("}");
            break;
        }
        case MIR_TY__BOUNDS_CHECK: {
            if (instr->info.bounds_check.is_reverse) {
                printf("%%%" PRIu64 " = ", instr->info.bounds_check.dest);
            }
            printf("BOUNDS_CHECK%s len=%%%" PRIu64 ", index=%%%" PRIu64 ", loc=\"" SV_format "\"",
                instr->info.bounds_check.is_reverse ? " (reverse)" : "",
                instr->info.bounds_check.len,
                instr->info.bounds_check.index,
                SV_v_args(instr->info.bounds_check.loc));
            break;
        }
        case MIR_TY__SLICE_BOUNDS_CHECK: {
            printf("SLICE_BOUNDS_CHECK len=%%%" PRIu64 ", start=%%%" PRIu64 ", end=%%%" PRIu64 ", loc=\"" SV_format "\"",
                instr->info.slice_bounds_check.len,
                instr->info.slice_bounds_check.start,
                instr->info.slice_bounds_check.end,
                SV_v_args(instr->info.slice_bounds_check.loc));
            break;
        }
        case MIR_TY__SUBSLICE: {
            printf("%%%" PRIu64 " = SUBSLICE %%%" PRIu64 " [%%%" PRIu64 "..%%%" PRIu64 "] (elem_size=%" PRIu64 ")",
                instr->info.subslice.dest,
                instr->info.subslice.base_ptr,
                instr->info.subslice.start,
                instr->info.subslice.end,
                instr->info.subslice.elem_size);
            break;
        }
    }
}

void print_MIR_block(const MIR_block* restrict block, const size_t block_idx, const khash_t(sv_u64_map)* restrict identifier_map) {
    printf("      block %zu", block_idx);
    if (block->predecessors.len > 0 || block->successors.len > 0) {
        printf(" (preds=[");
        for (size_t i = 0; i < block->predecessors.len; i++) {
            printf("%zu%s", block->predecessors.array[i], i + 1 < block->predecessors.len ? ", " : "");
        }
        printf("], succs=[");
        for (size_t i = 0; i < block->successors.len; i++) {
            printf("%zu%s", block->successors.array[i], i + 1 < block->successors.len ? ", " : "");
        }
        printf("])");
    }
    printf(" {\n");
    for (size_t i = 0; i < block->instructions.len; i++) {
        printf("        ");
        print_MIR_instr(&block->instructions.array[i], identifier_map);
        printf("\n");
    }
    printf("      }\n");
}

void free_MIR_block(MIR_block* restrict block) {
    MIR_instr_LIST_free(&block->instructions);
    size_t_LIST_free(&block->predecessors);
    size_t_LIST_free(&block->successors);
}

void free_MIR_func(MIR_func* restrict fn) {
    for (size_t i = 0; i < fn->blocks.len; i++) {
        free_MIR_block(&fn->blocks.array[i]);
    }
    MIR_block_LIST_free(&fn->blocks);
    MIR_temporal_LIST_free(&fn->temporals);
    MIR_func_arg_LIST_free(&fn->args);
}
