#ifndef KLEPCOMPILER_COMPILER_H
#define KLEPCOMPILER_COMPILER_H

#include "args.h"
#include "khash.h"
#include "source_info.h"
#include "sv_u64_map.h"
#include "target.h"
#include "passes/parser/types.h"


void main_compile(const TargetInfo target_info, const SourceInfo source_info, const CompilerArgs* restrict compiler_args);

typedef struct GlobalCompilerState {
    const TargetInfo target_info;
    khash_t(sv_u64_map)* identifier_map;
    uint64_t identifier_map_cnt;
    /// absolute path to ModulePathId
    khash_t(sv_u64_map)* absolute_file_path_map;
} GlobalCompilerState;

typedef struct {
    ModulePathId id;
    SV canonical_path;      // heap-allocated NUL-terminated string from path_canonicalize()
    SourceInfo source_info; // source buffer + canonical_path + module_path_id
    Parser parser;          // populated once parsed == true
    bool parsed;
    bool source_loaded;
    bool is_std_module;
    SV std_display_path;
} CompilationModule;

init_prefixed_full_list_type(CompilationModule)


#endif //KLEPCOMPILER_COMPILER_H
