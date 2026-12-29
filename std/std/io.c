#include "_common.h"

FILE* __klep_stdin(void) {
    return stdin;
}

FILE* __klep_stdout(void) {
    return stdout;
}

FILE* __klep_stderr(void) {
    return stderr;
}

int32_t __klep_write_str(FILE* file, const char* ptr, uint32_t len) {
    return __klep_io_write_bytes_raw(file, (const uint8_t*)ptr, len, NULL);
}

int32_t __klep_write_f64(FILE* file, double val) {
    if (file == NULL) {
        return 4; /* InvalidInput */
    }
    errno = 0;
    if (fprintf(file, "%f", val) < 0 || ferror(file)) {
        return __klep_io_map_errno(errno ? errno : EIO);
    }
    return 0;
}

int32_t __klep_flush(FILE* file) {
    return __klep_io_flush_raw(file);
}

char* __klep_read_line(uint32_t* out_len, bool* out_eof, int32_t* out_err) {
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (out_eof != NULL) {
        *out_eof = false;
    }
    if (out_len == NULL || out_eof == NULL) {
        __klep_io_set_err(out_err, 4);
        return NULL;
    }

    size_t capacity = 128;
    size_t length = 0;
    char* buffer = (char*)malloc(capacity);
    if (buffer == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }

    errno = 0;
    int ch = EOF;
    while ((ch = fgetc(stdin)) != EOF) {
        if (length + 1 >= capacity) {
            if (capacity > SIZE_MAX / 2) {
                free(buffer);
                __klep_io_set_err(out_err, 7);
                return NULL;
            }
            size_t new_capacity = capacity * 2;
            char* new_buffer = (char*)realloc(buffer, new_capacity);
            if (new_buffer == NULL) {
                free(buffer);
                __klep_io_set_err(out_err, 7);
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

    if (ferror(stdin)) {
        int saved = errno ? errno : EIO;
        free(buffer);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved));
        return NULL;
    }

    if (length == 0 && ch == EOF) {
        free(buffer);
        *out_eof = true;
        __klep_io_set_err(out_err, 0);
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
        __klep_io_set_err(out_err, 4);
        return NULL;
    }

    buffer[length] = '\0';
    *out_len = (uint32_t)length;
    *out_eof = false;
    __klep_io_set_err(out_err, 0);
    return buffer;
}
