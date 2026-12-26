#ifndef KLEPCOMPILER_ARGS_H
#define KLEPCOMPILER_ARGS_H
#include "string_view.h"


typedef enum {
    STOP_STAGE_NONE = 0,
    STOP_STAGE_HIR,
    STOP_STAGE_MIR,
    STOP_STAGE_SSA,
    STOP_STAGE_ASM,
} StopStage;

typedef struct {
    SV input_filename;
    const char* raw_input_filename;
    bool input_provided;
    SV output_filename;
    bool output_provided;

    SV emit_ssa_path;
    bool emit_ssa_provided;

    SV emit_asm_path;
    bool emit_asm_provided;

    bool emit_hir;
    bool emit_mir;

    SV std_path;
    bool std_path_provided;
    StopStage stop_after;

    SV qbe_bin;
    SV cc_bin;
    SV qbe_target;
    SV cc_args;
    SV ld_args;
    bool keep_temps;
    bool verbose;
} CompilerArgs;

CompilerArgs parse_args(const SVList* restrict args_list, const SV program_name);


#endif //KLEPCOMPILER_ARGS_H
