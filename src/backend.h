#ifndef KLEPCOMPILER_BACKEND_H
#define KLEPCOMPILER_BACKEND_H
#include <stdbool.h>
#include <stdio.h>

#include "args.h"
#include "string_view.h"

typedef struct {
    FILE* file;
    char temp_base_obj[1024];
    bool has_temp_base_obj;
} BackendHandle;

bool backend_verify_tools(const CompilerArgs* restrict args);
bool backend_open(BackendHandle* restrict out, const CompilerArgs* restrict args);
bool backend_close(BackendHandle* restrict handle, const CompilerArgs* restrict args);
bool resolve_std_file_path(const CompilerArgs* restrict args, const char* filename, char* out_buf, size_t cap);
bool try_resolve_std_file_path(const CompilerArgs* restrict args, const char* filename, char* out_buf, size_t cap);


#endif //KLEPCOMPILER_BACKEND_H
