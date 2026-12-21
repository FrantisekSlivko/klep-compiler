#include <stdbool.h>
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

void __klep_write_f64(FILE* file, double val) {
    if (file != NULL) {
        fprintf(file, "%f", val);
    }
}

void __klep_flush(FILE* file) {
    if (file != NULL) {
        fflush(file);
    }
}




char* __klep_read_line(uint32_t* out_len, bool* failed) {
    if (out_len == NULL) {
        if (failed != NULL) {
            *failed = true;
        }
        return NULL;
    }

    *out_len = 0;

    size_t capacity = 128;
    size_t length = 0;
    char* buffer = malloc(capacity);
    if (buffer == NULL) {
        if (failed != NULL) {
            *failed = true;
        }
        return NULL;
    }

    int ch = EOF;
    while ((ch = fgetc(stdin)) != EOF) {
        if (length + 1 >= capacity) {
            if (capacity > SIZE_MAX / 2) {
                free(buffer);
                if (failed != NULL) {
                    *failed = true;
                }
                return NULL;
            }
            size_t new_capacity = capacity * 2;
            char* new_buffer = realloc(buffer, new_capacity);
            if (new_buffer == NULL) {
                free(buffer);
                if (failed != NULL) {
                    *failed = true;
                }
                return NULL;
            }
            buffer = new_buffer;
            capacity = new_capacity;
        }
        buffer[length++] = (char)ch;
        if (ch == '\n') {
            break;
        }
    }

    if ((length == 0 && ch == EOF) || ferror(stdin)) {
        free(buffer);
        if (failed != NULL) {
            *failed = true;
        }
        return NULL;
    }

    // Strip trailing newline.
    if (length > 0 && buffer[length - 1] == '\n') {
        --length;
    }

    // Strip CR from CRLF.
    if (length > 0 && buffer[length - 1] == '\r') {
        --length;
    }

    if ((uint64_t)length > UINT32_MAX) {
        free(buffer);
        if (failed != NULL) {
            *failed = true;
        }
        return NULL;
    }

    buffer[length] = '\0';
    *out_len = (uint32_t)length;
    if (failed != NULL) {
        *failed = false;
    }
    return buffer;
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

uint32_t __klep_reverse_bounds_check(uint32_t len, uint32_t index, const char* loc, uint32_t loc_len) {
    if (index == 0 || index > len) {
        __klep_flush(__klep_stdout());
        FILE* err = __klep_stderr();
        __klep_write_str(err, "\n", 1);
        __klep_write_str(err, loc, loc_len);
        fprintf(err, ": runtime error: reverse bounds check failed len=%u, index=^%u\n", len, index);
        exit(1);
    }
    return len - index;
}

void __klep_invalid_enum_panic(const char* enum_name) {
    __klep_flush(__klep_stdout());
    fprintf(__klep_stderr(), "runtime error: invalid enum value for %s\n", enum_name);
    exit(1);
}
