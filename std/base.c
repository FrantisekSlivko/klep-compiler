#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

void __klep_bounds_check(uint32_t len, uint32_t index, const char* loc, uint32_t loc_len) {
    if (index >= len) {
        fflush(stdout);
        fputc('\n', stderr);
        if (loc != NULL && loc_len > 0) {
            fwrite(loc, 1, loc_len, stderr);
        }
        fprintf(stderr, ": runtime error: bounds check failed len=%u, index=%u\n", len, index);
        exit(1);
    }
}

void __klep_slice_bounds_check(uint32_t len, uint32_t start, uint32_t end, const char* loc, uint32_t loc_len) {
    if (start > end || end > len) {
        fflush(stdout);
        fputc('\n', stderr);
        if (loc != NULL && loc_len > 0) {
            fwrite(loc, 1, loc_len, stderr);
        }
        fprintf(stderr, ": runtime error: slice bounds check failed len=%u, start=%u, end=%u\n", len, start, end);
        exit(1);
    }
}

uint32_t __klep_reverse_bounds_check(uint32_t len, uint32_t index, const char* loc, uint32_t loc_len) {
    if (index == 0 || index > len) {
        fflush(stdout);
        fputc('\n', stderr);
        if (loc != NULL && loc_len > 0) {
            fwrite(loc, 1, loc_len, stderr);
        }
        fprintf(stderr, ": runtime error: reverse bounds check failed len=%u, index=^%u\n", len, index);
        exit(1);
    }
    return len - index;
}

void __klep_invalid_enum_panic(const char* enum_name) {
    fflush(stdout);
    fprintf(stderr, "runtime error: invalid enum value for %s\n", enum_name);
    exit(1);
}
