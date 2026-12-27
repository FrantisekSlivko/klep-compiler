#ifndef KLEPCOMPILER_MIR_H
#define KLEPCOMPILER_MIR_H
#include "typecompletion.h"
#include "list.h"
#include "passes/inference_check_types.h"

typedef struct {
    TC_typeid type;
    bool is_addressable; // True if it needs a stack slot (e.g., its address is taken)
    SizeAlign sz;
    bool is_mut;
    bool is_user_var;
    bool is_arg;
    uint32_t arg_index;
    bool is_pattern_binding;
    SV var_name;
    TokenSpan decl_span;
} MIR_temporal;

init_prefixed_full_list_type(MIR_temporal)

typedef struct {
    TC_typeid type;
    bool is_bound;
} MIR_func_arg;
init_prefixed_full_list_type(MIR_func_arg)

init_prefixed_full_list_type(bool)

typedef enum {
    MIR_PTR_RAW = 0,
    MIR_PTR_STRUCT_FIELD,
    MIR_PTR_INDEX,
    MIR_PTR_ENUM_PAYLOAD,
} MIR_ptr_origin;

typedef uint64_t MIR_temporal_id;
init_prefixed_full_list_type(MIR_temporal_id)

typedef enum {
    MIR_TY__INVALID = 0,
    MIR_TY__ALLOC_STACK,
    MIR_TY__ALLOC_HEAP,
    MIR_TY__CONST_INT,
    MIR_TY__CONST_FLOAT,
    MIR_TY__LOAD_PTR_TO_CONST_STRING,
    MIR_TY__MOVE,
    MIR_TY__COPY,
    MIR_TY__LOAD,
    MIR_TY__STORE_INIT,
    MIR_TY__STORE_ASSIGN,
    MIR_TY__READ_PTR_COPY,
    MIR_TY__READ_PTR_MOVE,
    MIR_TY__REF_OF,
    MIR_TY__CALC_PTR,
    MIR_TY__STRUCT_INIT,
    MIR_TY__MAKE_ARRAY,
    MIR_TY__MAKE_ENUM,
    MIR_TY__MAKE_ENUM_FROM_VALUE,
    MIR_TY__CAST,
    MIR_TY__OP_BINOP,
    MIR_TY__OP_CMP,
    MIR_TY__BRANCH,
    MIR_TY__JUMP,
    MIR_TY__CALL,
    MIR_TY__BUILTIN_CALL,
    MIR_TY__INDIRECT_CALL,
    MIR_TY__RETURN,
    MIR_TY__RETURN_VOID,
    MIR_TY__DROP,
    MIR_TY__PHI,
    MIR_TY__BOUNDS_CHECK,
    MIR_TY__SLICE_BOUNDS_CHECK,
    MIR_TY__SUBSLICE,
} MIR_instr_ty;


typedef struct {
    uint32_t offset;
    MIR_temporal_id temp;
} MIR_struct_init_field;
init_prefixed_full_list_type(MIR_struct_init_field)

typedef struct {
    uint64_t block_id;
    MIR_temporal_id temp;
} MIR_phi_arg;
init_prefixed_full_list_type(MIR_phi_arg)

typedef enum {
    MIR_CMP_EQ = 0,
    MIR_CMP_NOT_EQ,
    MIR_CMP_LESS,
    MIR_CMP_LESS_EQ,
    MIR_CMP_GREATER,
    MIR_CMP_GREATER_EQ,
} MIR_cmp_kind;

typedef enum {
    MIR_BINOP_ADD = 0,
    MIR_BINOP_SUB,
    MIR_BINOP_MUL,
    MIR_BINOP_DIV,
    MIR_BINOP_MOD,
    MIR_BINOP_POW,
    MIR_BINOP_BIT_AND,
    MIR_BINOP_BIT_OR,
    MIR_BINOP_BIT_XOR,
    MIR_BINOP_SHL,
    MIR_BINOP_SHR,
} MIR_binop_kind;

typedef enum {
    MIR_CAST_EXPLICIT = 0,
    MIR_CAST_IMPLICIT,
} MIR_cast_kind;

typedef enum {
    MIR_DROP_VALUE = 0,          // Drop owned value in temporal/slot at scope exit or discard
    MIR_DROP_SLOT_CONTENTS,      // Drop old value inside promoted stack slot before STORE_ASSIGN
    MIR_DROP_DEREF_CONTENTS,     // Drop old value behind MutRef<T> before STORE_ASSIGN
    MIR_DROP_BOX_SHELL,          // Free outer Box<T> allocation only, without dropping inner T
} MIR_drop_kind;

typedef struct {
    MIR_temporal_id dest;
    TC_typeid type;
    MIR_drop_kind kind;
    bool has_drop_flag;
    MIR_temporal_id drop_flag_temp; // Bool temporal initialized/updated by RAII pass
} MIR_drop_info;


typedef struct {
    MIR_instr_ty type;
    TokenSpan span;
    union {
        struct {
            MIR_temporal_id dest;
            int64_t val;
            TC_typeid type;
        } const_int;
        struct {
            MIR_temporal_id dest;
            float64_t val;
            TC_typeid type;
        } const_float;
        struct {
            MIR_temporal_id dest;
            SV str_val;
        } load_ptr_const_string;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id src;
            TC_typeid type;
            bool is_reassign;
            MIR_temporal_id reassign_target;
        } move;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id slot;
            TC_typeid type;
        } load;
        struct {
            MIR_temporal_id ptr;
            MIR_temporal_id val;
            bool is_val_stack;
            bool is_move;
            TC_typeid val_type;
        } store;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id ptr;
            uint64_t offset;
            uint64_t read_size;
            TC_typeid value_type;
        } read_ptr;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id src;
            TC_typeid type;
            bool is_mut;
        } ref_of;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id base;
            uint64_t offset;
            uint64_t scale;
            MIR_temporal_id index;
            bool has_index;
            TC_typeid result_type;
            MIR_ptr_origin origin;
            uint32_t field_or_variant_idx;
            bool has_provenance_root;
            MIR_temporal_id provenance_root;
        } calc_ptr;
        struct {
            MIR_temporal_id dest;
            /// index into nct.structs
            uint32_t struct_type_id;
            MIR_struct_init_field_LIST fields;
            SizeAlign sa;
        } struct_init;
        struct {
            MIR_temporal_id dest;
            TC_typeid array_type;
            TC_typeid item_type;
            MIR_temporal_id_LIST items;
            bool is_heap;
        } make_array;
        struct {
            MIR_temporal_id dest;
            /// index into nct.enums
            uint32_t enum_type_id;
            uint64_t variant_idx;
            MIR_temporal_id_LIST args;
            SizeAlign sa;
        } make_enum;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id src;
            uint32_t enum_type_id;
        } make_enum_from_value;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id src;
            TC_typeid from_type;
            TC_typeid to_type;
            MIR_cast_kind cast_kind;
            bool is_borrow_cast;
            bool is_mut_borrow;
        } cast;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id a;
            MIR_temporal_id b;
            TC_typeid type;
            MIR_binop_kind op;
        } binop;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id a;
            MIR_temporal_id b;
            TC_typeid type;
            MIR_cmp_kind cmp_kind;
        } cmp;
        struct {
            MIR_temporal_id cond;
            uint64_t branch_true;
            uint64_t branch_false;
            bool false_is_unreachable;
        } branch;
        struct {
            uint64_t target_block;
        } jump;
        struct {
            MIR_temporal_id dest;
            bool has_dest;
            SpannedIdentifier fn_name;
            SV raw_name;
            MIR_temporal_id_LIST args;
            TC_typeid_LIST arg_types;
            bool_LIST arg_is_bound;
            TC_typeid ret_type;
            bool is_variadic;
            size_t variadic_start_idx;
        } call;
        struct {
            MIR_temporal_id dest;
            bool has_dest;
            BuiltinKind kind;
            MIR_temporal_id_LIST args;
            TC_typeid_LIST arg_types;
            bool_LIST arg_is_bound;
            TC_typeid ret_type;
        } builtin_call;
        struct {
            MIR_temporal_id dest;
            bool has_dest;
            MIR_temporal_id fn_ptr;
            MIR_temporal_id_LIST args;
            TC_typeid_LIST arg_types;
            bool_LIST arg_is_bound;
            TC_typeid ret_type;
        } indirect_call;
        struct {
            MIR_temporal_id val;
            TC_typeid type;
        } return_val;
        MIR_drop_info drop;
        struct {
            MIR_temporal_id dest;
            TC_typeid type;
            MIR_phi_arg_LIST args;
        } phi;
        struct {
            MIR_temporal_id dest;
            TC_typeid type;
        } alloc_stack;
        struct {
            MIR_temporal_id dest;
            TC_typeid type;
            /// size temp is used as number of bytes
            bool use_size_temp;
            MIR_temporal_id size;
        } alloc_heap;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id len;
            MIR_temporal_id index;
            SV loc;
            bool is_reverse;
        } bounds_check;
        struct {
            MIR_temporal_id len;
            MIR_temporal_id start;
            MIR_temporal_id end;
            SV loc;
        } slice_bounds_check;
        struct {
            MIR_temporal_id dest;
            MIR_temporal_id base_ptr;
            uint64_t elem_size;
            MIR_temporal_id start;
            MIR_temporal_id end;
            TC_typeid result_type;
            bool has_provenance_root;
            MIR_temporal_id provenance_root;
        } subslice;
    } info;
} MIR_instr;

init_prefixed_full_list_type(MIR_instr)


typedef struct {
    MIR_instr_LIST instructions;
    size_t_LIST predecessors;
    size_t_LIST successors;
} MIR_block;

init_prefixed_full_list_type(MIR_block)

typedef struct {
    SpannedIdentifier fn_name;
    SV fn_raw_name;
    bool is_main_entry;
    MIR_block_LIST blocks;
    size_t highest_temporal_number;
    MIR_temporal_LIST temporals;
    MIR_func_arg_LIST args;
    bool has_ret;
    TC_typeid ret_type;
    ModulePathId module_id;
    const SourceInfo* source_info;
    bool is_cffi_wrapper;
    bool is_extern;
} MIR_func;

init_prefixed_full_list_type(MIR_func)

// ------------------------------------

void mir_emit(
    MIR_instr_LIST* restrict mir_instr_list,
    MIR_instr instr
);

void print_MIR_instr(const MIR_instr* instr, const khash_t(sv_u64_map)* identifier_map);
void print_MIR_block(const MIR_block* block, size_t block_idx, const khash_t(sv_u64_map)* identifier_map);
void free_MIR_block(MIR_block* block);
void free_MIR_func(MIR_func* fn);




#endif //KLEPCOMPILER_MIR_H
