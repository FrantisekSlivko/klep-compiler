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
    SV name;
    SV version;
    SV source_dir;
} LibSource;

init_full_list_type(LibSource, LibSourceList)

typedef struct {
    SV importer_dir;
    SV name;
    SV version;
} LibVisibility;

init_full_list_type(LibVisibility, LibVisibilityList)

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
    SVList cc_args;
    SVList ld_args;
    LibSourceList lib_sources;
    LibVisibilityList lib_visibilities;
    bool keep_temps;
    bool verbose;
} CompilerArgs;

CompilerArgs parse_args(const SVList* restrict args_list, const SV program_name);
void free_args(CompilerArgs* args);


#endif //KLEPCOMPILER_ARGS_H
