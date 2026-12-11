#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

FILE* __klep_stdin(void) {
    return stdin;
}

FILE* __klep_stdout(void) {
    return stdout;
}

FILE* __klep_stderr(void) {
    return stderr;
}

void __klep_write_str(FILE* file, const char* ptr, uint32_t len) {
    if (file != NULL && ptr != NULL && len > 0) {
        fwrite(ptr, 1, len, file);
    }
}

void __klep_flush(FILE* file) {
    if (file != NULL) {
        fflush(file);
    }
}

void __klep_bounds_check(uint32_t len, uint32_t index, const char* loc, uint32_t loc_len) {
    if (index >= len) {
        __klep_flush(__klep_stdout());
        FILE* err = __klep_stderr();
        __klep_write_str(err, "\n", 1);
        __klep_write_str(err, loc, loc_len);
        fprintf(err, ": runtime error: bounds check failed len=%u, index=%u\n", len, index);
        exit(1);
    }
}
