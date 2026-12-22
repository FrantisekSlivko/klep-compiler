#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <sys/stat.h>
#else
#include <sys/stat.h>
#endif

FILE* __klep_stdin(void) {
    return stdin;
}

FILE* __klep_stdout(void) {
    return stdout;
}

FILE* __klep_stderr(void) {
    return stderr;
}

static int32_t __klep_io_map_errno(int err) {
    switch (err) {
        case 0:
            return 0;
        case ENOENT:
#ifdef ENOTDIR
        case ENOTDIR:
#endif
            return 1; /* NotFound */
        case EACCES:
        case EPERM:
            return 2; /* PermissionDenied */
        case EEXIST:
            return 3; /* AlreadyExists */
        case EINVAL:
#ifdef ENAMETOOLONG
        case ENAMETOOLONG:
#endif
            return 4; /* InvalidInput */
#ifdef EISDIR
        case EISDIR:
            return 5; /* IsADirectory */
#endif
#ifdef ENOMEM
        case ENOMEM:
            return 7; /* OutOfMemory */
#endif
        default:
            return 6; /* IoError */
    }
}

static void __klep_io_set_err(int32_t* out_err, int32_t code) {
    if (out_err != NULL) {
        *out_err = code;
    }
}

static int32_t __klep_io_write_bytes_raw(FILE* f, const uint8_t* data, uint32_t len, uint32_t* out_written) {
    if (out_written != NULL) {
        *out_written = 0;
    }
    if (f == NULL) {
        return 4; /* InvalidInput */
    }
    if (len == 0) {
        return 0;
    }
    if (data == NULL) {
        return 4; /* InvalidInput */
    }
    errno = 0;
    size_t written = fwrite(data, 1, len, f);
    if (out_written != NULL) {
        *out_written = (uint32_t)written;
    }
    if (written < len || ferror(f)) {
        return __klep_io_map_errno(errno ? errno : EIO);
    }
    return 0;
}

static int32_t __klep_io_flush_raw(FILE* f) {
    if (f == NULL) {
        return 4; /* InvalidInput */
    }
    errno = 0;
    if (fflush(f) != 0) {
        return __klep_io_map_errno(errno ? errno : EIO);
    }
    return 0;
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

#ifdef _WIN32
static wchar_t* __klep_fs_to_wpath(const char* path, uint32_t path_len, int32_t* out_err) {
    if (path == NULL || path_len == 0 || memchr(path, '\0', path_len) != NULL) {
        __klep_io_set_err(out_err, 4);
        return NULL;
    }
    int wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, (int)path_len, NULL, 0);
    if (wlen <= 0) {
        __klep_io_set_err(out_err, 4);
        return NULL;
    }
    wchar_t* wbuf = (wchar_t*)malloc(((size_t)wlen + 1) * sizeof(wchar_t));
    if (wbuf == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, (int)path_len, wbuf, wlen) <= 0) {
        free(wbuf);
        __klep_io_set_err(out_err, 4);
        return NULL;
    }
    wbuf[wlen] = L'\0';
    return wbuf;
}
#else
static char* __klep_fs_to_cpath(const char* path, uint32_t path_len, int32_t* out_err) {
    if (path == NULL || path_len == 0 || memchr(path, '\0', path_len) != NULL) {
        __klep_io_set_err(out_err, 4);
        return NULL;
    }
    char* buf = (char*)malloc((size_t)path_len + 1);
    if (buf == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }
    memcpy(buf, path, path_len);
    buf[path_len] = '\0';
    return buf;
}
#endif

uint64_t __klep_fs_open(const char* path, uint32_t path_len, int32_t mode, int32_t* out_err) {
    __klep_io_set_err(out_err, 0);

#ifdef _WIN32
    const wchar_t* wmode = NULL;
    switch (mode) {
        case 0: wmode = L"rb"; break;
        case 1: wmode = L"wb"; break;
        case 2: wmode = L"ab"; break;
        case 3: wmode = L"r+b"; break;
        default:
            __klep_io_set_err(out_err, 4);
            return 0;
    }
    wchar_t* wpath = __klep_fs_to_wpath(path, path_len, out_err);
    if (wpath == NULL) {
        return 0;
    }
    errno = 0;
    FILE* f = _wfopen(wpath, wmode);
    int saved_errno = errno;
    if (f == NULL) {
        struct _stat64 st;
        if (_wstat64(wpath, &st) == 0 && (st.st_mode & _S_IFDIR) != 0) {
            free(wpath);
            __klep_io_set_err(out_err, 5);
            return 0;
        }
        free(wpath);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved_errno ? saved_errno : EIO));
        return 0;
    }
    free(wpath);
    return (uint64_t)(uintptr_t)f;
#else
    const char* cmode = NULL;
    switch (mode) {
        case 0: cmode = "rb"; break;
        case 1: cmode = "wb"; break;
        case 2: cmode = "ab"; break;
        case 3: cmode = "r+b"; break;
        default:
            __klep_io_set_err(out_err, 4);
            return 0;
    }
    char* cpath = __klep_fs_to_cpath(path, path_len, out_err);
    if (cpath == NULL) {
        return 0;
    }
    errno = 0;
    FILE* f = fopen(cpath, cmode);
    int saved_errno = errno;
    if (f == NULL) {
        free(cpath);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved_errno ? saved_errno : EIO));
        return 0;
    }
    struct stat st;
    if (stat(cpath, &st) == 0 && S_ISDIR(st.st_mode)) {
        free(cpath);
        fclose(f);
        __klep_io_set_err(out_err, 5);
        return 0;
    }
    free(cpath);
    return (uint64_t)(uintptr_t)f;
#endif
}

int32_t __klep_fs_close(uint64_t handle) {
    if (handle == 0) {
        return 4;
    }
    FILE* f = (FILE*)(uintptr_t)handle;
    errno = 0;
    if (fclose(f) != 0) {
        return __klep_io_map_errno(errno ? errno : EIO);
    }
    return 0;
}

uint8_t* __klep_fs_read(uint64_t handle, uint32_t max_bytes, uint32_t* out_len, int32_t* out_err) {
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (handle == 0 || out_len == NULL) {
        __klep_io_set_err(out_err, 4);
        return NULL;
    }
    if (max_bytes == 0) {
        uint8_t* empty = (uint8_t*)malloc(1);
        if (empty == NULL) {
            __klep_io_set_err(out_err, 7);
            return NULL;
        }
        __klep_io_set_err(out_err, 0);
        return empty;
    }

    FILE* f = (FILE*)(uintptr_t)handle;
    size_t capacity = max_bytes < 4096 ? (size_t)max_bytes : 4096;
    size_t total = 0;
    uint8_t* buf = (uint8_t*)malloc(capacity);
    if (buf == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }

    while (total < (size_t)max_bytes) {
        if (total == capacity) {
            size_t new_cap = capacity * 2;
            if (new_cap > (size_t)max_bytes) {
                new_cap = (size_t)max_bytes;
            }
            uint8_t* new_buf = (uint8_t*)realloc(buf, new_cap);
            if (new_buf == NULL) {
                free(buf);
                __klep_io_set_err(out_err, 7);
                return NULL;
            }
            buf = new_buf;
            capacity = new_cap;
        }
        size_t to_read = capacity - total;
        size_t n = fread(buf + total, 1, to_read, f);
        total += n;
        if (n < to_read) {
            if (ferror(f)) {
                free(buf);
                __klep_io_set_err(out_err, 6);
                return NULL;
            }
            break;
        }
    }

    *out_len = (uint32_t)total;
    __klep_io_set_err(out_err, 0);
    return buf;
}

char* __klep_fs_read_line(uint64_t handle, uint32_t* out_len, bool* out_eof, int32_t* out_err) {
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (out_eof != NULL) {
        *out_eof = false;
    }
    if (handle == 0 || out_len == NULL || out_eof == NULL) {
        __klep_io_set_err(out_err, 4);
        return NULL;
    }

    FILE* f = (FILE*)(uintptr_t)handle;
    size_t capacity = 128;
    size_t length = 0;
    char* buffer = (char*)malloc(capacity);
    if (buffer == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }

    int ch = EOF;
    while ((ch = fgetc(f)) != EOF) {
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

    if (ferror(f)) {
        free(buffer);
        __klep_io_set_err(out_err, 6);
        return NULL;
    }

    if (length == 0 && ch == EOF) {
        free(buffer);
        *out_eof = true;
        __klep_io_set_err(out_err, 0);
        return NULL;
    }

    if (length > 0 && buffer[length - 1] == '\n') {
        --length;
    }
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

uint32_t __klep_fs_write(uint64_t handle, const uint8_t* data, uint32_t len, int32_t* out_err) {
    if (handle == 0) {
        __klep_io_set_err(out_err, 4);
        return 0;
    }
    FILE* f = (FILE*)(uintptr_t)handle;
    uint32_t written = 0;
    int32_t err = __klep_io_write_bytes_raw(f, data, len, &written);
    __klep_io_set_err(out_err, err);
    return written;
}

int32_t __klep_fs_flush(uint64_t handle) {
    if (handle == 0) {
        return 4;
    }
    FILE* f = (FILE*)(uintptr_t)handle;
    return __klep_io_flush_raw(f);
}

FILE* __klep_fs_as_file(const uint64_t* handle) {
    if (handle == NULL) {
        return NULL;
    }
    return (FILE*)(uintptr_t)(*handle);
}

uint8_t* __klep_fs_read_all(const char* path, uint32_t path_len, uint32_t* out_len, int32_t* out_err) {
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (out_len == NULL) {
        __klep_io_set_err(out_err, 4);
        return NULL;
    }

    uint64_t handle = __klep_fs_open(path, path_len, 0, out_err);
    if (handle == 0) {
        return NULL;
    }

    FILE* f = (FILE*)(uintptr_t)handle;
    size_t capacity = 4096;
    size_t total = 0;
    uint8_t* buf = (uint8_t*)malloc(capacity);
    if (buf == NULL) {
        fclose(f);
        __klep_io_set_err(out_err, 7);
        return NULL;
    }

    for (;;) {
        if (total == capacity) {
            if (capacity >= (size_t)UINT32_MAX) {
                free(buf);
                fclose(f);
                __klep_io_set_err(out_err, 4);
                return NULL;
            }
            size_t new_cap = capacity <= (size_t)UINT32_MAX / 2 ? capacity * 2 : (size_t)UINT32_MAX;
            uint8_t* new_buf = (uint8_t*)realloc(buf, new_cap);
            if (new_buf == NULL) {
                free(buf);
                fclose(f);
                __klep_io_set_err(out_err, 7);
                return NULL;
            }
            buf = new_buf;
            capacity = new_cap;
        }
        size_t to_read = capacity - total;
        size_t n = fread(buf + total, 1, to_read, f);
        total += n;
        if (n < to_read) {
            if (ferror(f)) {
                free(buf);
                fclose(f);
                __klep_io_set_err(out_err, 6);
                return NULL;
            }
            break;
        }
    }

    fclose(f);
    *out_len = (uint32_t)total;
    __klep_io_set_err(out_err, 0);
    return buf;
}

int32_t __klep_fs_write_all(const char* path, uint32_t path_len, const uint8_t* data, uint32_t len, bool append) {
    int32_t err = 0;
    uint64_t handle = __klep_fs_open(path, path_len, append ? 2 : 1, &err);
    if (handle == 0) {
        return err;
    }
    FILE* f = (FILE*)(uintptr_t)handle;
    if (len > 0) {
        err = __klep_io_write_bytes_raw(f, data, len, NULL);
        if (err != 0) {
            fclose(f);
            return err;
        }
    }
    errno = 0;
    if (fclose(f) != 0) {
        return __klep_io_map_errno(errno ? errno : EIO);
    }
    return 0;
}

bool __klep_fs_exists(const char* path, uint32_t path_len) {
    int32_t dummy_err = 0;
#ifdef _WIN32
    wchar_t* wpath = __klep_fs_to_wpath(path, path_len, &dummy_err);
    if (wpath == NULL) {
        return false;
    }
    struct _stat64 st;
    bool ok = (_wstat64(wpath, &st) == 0);
    free(wpath);
    return ok;
#else
    char* cpath = __klep_fs_to_cpath(path, path_len, &dummy_err);
    if (cpath == NULL) {
        return false;
    }
    struct stat st;
    bool ok = (stat(cpath, &st) == 0);
    free(cpath);
    return ok;
#endif
}

int32_t __klep_fs_remove(const char* path, uint32_t path_len) {
    int32_t err = 0;
#ifdef _WIN32
    wchar_t* wpath = __klep_fs_to_wpath(path, path_len, &err);
    if (wpath == NULL) {
        return err;
    }
    errno = 0;
    if (_wremove(wpath) != 0) {
        int saved = errno ? errno : EIO;
        free(wpath);
        return __klep_io_map_errno(saved);
    }
    free(wpath);
    return 0;
#else
    char* cpath = __klep_fs_to_cpath(path, path_len, &err);
    if (cpath == NULL) {
        return err;
    }
    errno = 0;
    if (remove(cpath) != 0) {
        int saved = errno ? errno : EIO;
        free(cpath);
        return __klep_io_map_errno(saved);
    }
    free(cpath);
    return 0;
#endif
}
