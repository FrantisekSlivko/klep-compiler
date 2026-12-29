#ifndef KLEPCOMPILER_BACKEND_H
#define KLEPCOMPILER_BACKEND_H
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "args.h"
#include "string_view.h"

typedef struct {
    FILE* file;
    char (*temp_objs)[1024];
    size_t temp_obj_count;
} BackendHandle;

bool backend_verify_tools(const CompilerArgs* restrict args);
bool backend_open(
    BackendHandle* restrict out,
    const CompilerArgs* restrict args,
    const char* const* c_paths,
    size_t c_path_count
);
bool backend_close(BackendHandle* restrict handle, const CompilerArgs* restrict args);
bool resolve_std_file_path(const CompilerArgs* restrict args, const char* filename, char* out_buf, size_t cap);
bool try_resolve_std_file_path(const CompilerArgs* restrict args, const char* filename, char* out_buf, size_t cap);


#endif //KLEPCOMPILER_BACKEND_H
