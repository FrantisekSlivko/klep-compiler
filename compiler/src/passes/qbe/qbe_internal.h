#ifndef KLEPCOMPILER_QBE_INTERNAL_H
#define KLEPCOMPILER_QBE_INTERNAL_H

#include "mir.h"

bool is_reg_t(const TC_typeid* restrict t, uint64_t* restrict id_out, const TC_typeid_LIST* restrict qbe_mat_needing_types);
SV reg_size_to_letter(uint64_t align);
void write_type(const TC_typeid* restrict t, const TC_TypeTable* restrict nct, TC_typeid_LIST* restrict qbe_mat_needing_types, FILE* restrict qbe_out, const TargetInfo* restrict target_info);
bool is_aggregate(const TC_typeid* restrict t, size_t size, const TC_TypeTable* restrict nct);

void mir_instr_drop_to_qbe(const MIR_func* restrict fn, const MIR_instr* restrict instr, FILE* restrict qbe_out, const TC_TypeTable* restrict nct, const TargetInfo* restrict target_info);
void mir_instr_builtin_call_to_qbe(const MIR_instr* restrict instr, FILE* restrict qbe_out, const TC_TypeTable* restrict nct, const TargetInfo* restrict target_info, TC_typeid_LIST* restrict qbe_mat_needing_types, SVList* restrict string_const_data);
void mir_instr_make_enum_from_value_to_qbe(const MIR_instr* restrict instr, FILE* restrict qbe_out, const TC_TypeTable* restrict nct, const TargetInfo* restrict target_info, SVList* restrict string_const_data);
void mir_instr_bounds_check_to_qbe(const MIR_instr* restrict instr, FILE* restrict qbe_out, const TargetInfo* restrict target_info, SVList* restrict string_const_data);
void mir_instr_slice_bounds_check_to_qbe(const MIR_instr* restrict instr, FILE* restrict qbe_out, const TargetInfo* restrict target_info, SVList* restrict string_const_data);

#endif //KLEPCOMPILER_QBE_INTERNAL_H
