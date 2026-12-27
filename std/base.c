#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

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
#include <direct.h>
#include <sys/stat.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifdef __APPLE__
#include <mach-o/dyld.h>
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

void __klep_slice_bounds_check(uint32_t len, uint32_t start, uint32_t end, const char* loc, uint32_t loc_len) {
    if (start > end || end > len) {
        __klep_flush(__klep_stdout());
        FILE* err = __klep_stderr();
        __klep_write_str(err, "\n", 1);
        __klep_write_str(err, loc, loc_len);
        fprintf(err, ": runtime error: slice bounds check failed len=%u, start=%u, end=%u\n", len, start, end);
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

int32_t __klep_fs_create_dir(const char* path, uint32_t path_len) {
    int32_t err = 0;
#ifdef _WIN32
    wchar_t* wpath = __klep_fs_to_wpath(path, path_len, &err);
    if (wpath == NULL) {
        return err;
    }
    errno = 0;
    if (_wmkdir(wpath) != 0) {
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
    if (mkdir(cpath, 0755) != 0) {
        int saved = errno ? errno : EIO;
        free(cpath);
        return __klep_io_map_errno(saved);
    }
    free(cpath);
    return 0;
#endif
}

bool __klep_fs_is_dir(const char* path, uint32_t path_len) {
    int32_t dummy_err = 0;
#ifdef _WIN32
    wchar_t* wpath = __klep_fs_to_wpath(path, path_len, &dummy_err);
    if (wpath == NULL) {
        return false;
    }
    struct _stat64 st;
    bool ok = (_wstat64(wpath, &st) == 0 && (st.st_mode & _S_IFDIR) != 0);
    free(wpath);
    return ok;
#else
    char* cpath = __klep_fs_to_cpath(path, path_len, &dummy_err);
    if (cpath == NULL) {
        return false;
    }
    struct stat st;
    bool ok = (stat(cpath, &st) == 0 && S_ISDIR(st.st_mode));
    free(cpath);
    return ok;
#endif
}

bool __klep_fs_is_file(const char* path, uint32_t path_len) {
    int32_t dummy_err = 0;
#ifdef _WIN32
    wchar_t* wpath = __klep_fs_to_wpath(path, path_len, &dummy_err);
    if (wpath == NULL) {
        return false;
    }
    struct _stat64 st;
    bool ok = (_wstat64(wpath, &st) == 0 && (st.st_mode & _S_IFREG) != 0);
    free(wpath);
    return ok;
#else
    char* cpath = __klep_fs_to_cpath(path, path_len, &dummy_err);
    if (cpath == NULL) {
        return false;
    }
    struct stat st;
    bool ok = (stat(cpath, &st) == 0 && S_ISREG(st.st_mode));
    free(cpath);
    return ok;
#endif
}

char* __klep_fs_read_dir(const char* path, uint32_t path_len, uint32_t* out_len, int32_t* out_err) {
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (out_len == NULL) {
        __klep_io_set_err(out_err, 4);
        return NULL;
    }

    size_t cap = 256;
    size_t total = 0;
    char* buf = (char*)malloc(cap);
    if (buf == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }

#ifdef _WIN32
    wchar_t* wpath = __klep_fs_to_wpath(path, path_len, out_err);
    if (wpath == NULL) {
        free(buf);
        return NULL;
    }
    size_t wlen = wcslen(wpath);
    wchar_t* pattern = (wchar_t*)malloc((wlen + 3) * sizeof(wchar_t));
    if (pattern == NULL) {
        free(wpath);
        free(buf);
        __klep_io_set_err(out_err, 7);
        return NULL;
    }
    memcpy(pattern, wpath, wlen * sizeof(wchar_t));
    if (wlen > 0 && wpath[wlen - 1] != L'/' && wpath[wlen - 1] != L'\\') {
        pattern[wlen] = L'\\';
        pattern[wlen + 1] = L'*';
        pattern[wlen + 2] = L'\0';
    } else {
        pattern[wlen] = L'*';
        pattern[wlen + 1] = L'\0';
    }
    free(wpath);

    WIN32_FIND_DATAW ffd;
    HANDLE hFind = FindFirstFileW(pattern, &ffd);
    free(pattern);
    if (hFind == INVALID_HANDLE_VALUE) {
        DWORD dw = GetLastError();
        free(buf);
        if (dw == ERROR_FILE_NOT_FOUND || dw == ERROR_PATH_NOT_FOUND) {
            __klep_io_set_err(out_err, 1);
        } else if (dw == ERROR_ACCESS_DENIED) {
            __klep_io_set_err(out_err, 2);
        } else {
            __klep_io_set_err(out_err, 6);
        }
        return NULL;
    }

    do {
        if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) {
            continue;
        }
        int utf8_len = WideCharToMultiByte(CP_UTF8, 0, ffd.cFileName, -1, NULL, 0, NULL, NULL);
        if (utf8_len <= 0) {
            continue;
        }
        if (total + (size_t)utf8_len > cap) {
            size_t new_cap = cap * 2;
            while (new_cap < total + (size_t)utf8_len) {
                new_cap *= 2;
            }
            char* nb = (char*)realloc(buf, new_cap);
            if (nb == NULL) {
                FindClose(hFind);
                free(buf);
                __klep_io_set_err(out_err, 7);
                return NULL;
            }
            buf = nb;
            cap = new_cap;
        }
        WideCharToMultiByte(CP_UTF8, 0, ffd.cFileName, -1, buf + total, utf8_len, NULL, NULL);
        total += (size_t)utf8_len;
    } while (FindNextFileW(hFind, &ffd) != 0);

    FindClose(hFind);
    *out_len = (uint32_t)total;
    __klep_io_set_err(out_err, 0);
    return buf;
#else
    char* cpath = __klep_fs_to_cpath(path, path_len, out_err);
    if (cpath == NULL) {
        free(buf);
        return NULL;
    }
    errno = 0;
    DIR* dir = opendir(cpath);
    int saved = errno;
    free(cpath);
    if (dir == NULL) {
        free(buf);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved ? saved : EIO));
        return NULL;
    }

    struct dirent* ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        size_t nlen = strlen(ent->d_name) + 1; /* include '\0' separator */
        if (total + nlen > cap) {
            size_t new_cap = cap * 2;
            while (new_cap < total + nlen) {
                new_cap *= 2;
            }
            char* nb = (char*)realloc(buf, new_cap);
            if (nb == NULL) {
                closedir(dir);
                free(buf);
                __klep_io_set_err(out_err, 7);
                return NULL;
            }
            buf = nb;
            cap = new_cap;
        }
        memcpy(buf + total, ent->d_name, nlen);
        total += nlen;
    }
    closedir(dir);
    *out_len = (uint32_t)total;
    __klep_io_set_err(out_err, 0);
    return buf;
#endif
}

char* __klep_fs_current_dir(uint32_t* out_len, int32_t* out_err) {
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (out_len == NULL) {
        __klep_io_set_err(out_err, 4);
        return NULL;
    }

#ifdef _WIN32
    DWORD wlen = GetCurrentDirectoryW(0, NULL);
    if (wlen == 0) {
        __klep_io_set_err(out_err, 6);
        return NULL;
    }
    wchar_t* wbuf = (wchar_t*)malloc((size_t)wlen * sizeof(wchar_t));
    if (wbuf == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }
    if (GetCurrentDirectoryW(wlen, wbuf) == 0) {
        free(wbuf);
        __klep_io_set_err(out_err, 6);
        return NULL;
    }
    int utf8_len = WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, NULL, 0, NULL, NULL);
    if (utf8_len <= 0) {
        free(wbuf);
        __klep_io_set_err(out_err, 6);
        return NULL;
    }
    char* buf = (char*)malloc((size_t)utf8_len);
    if (buf == NULL) {
        free(wbuf);
        __klep_io_set_err(out_err, 7);
        return NULL;
    }
    WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, utf8_len, NULL, NULL);
    free(wbuf);
    *out_len = (uint32_t)(utf8_len - 1);
    __klep_io_set_err(out_err, 0);
    return buf;
#else
    size_t cap = 256;
    char* buf = (char*)malloc(cap);
    if (buf == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }
    for (;;) {
        errno = 0;
        if (getcwd(buf, cap) != NULL) {
            *out_len = (uint32_t)strlen(buf);
            __klep_io_set_err(out_err, 0);
            return buf;
        }
        if (errno != ERANGE) {
            int saved = errno ? errno : EIO;
            free(buf);
            __klep_io_set_err(out_err, __klep_io_map_errno(saved));
            return NULL;
        }
        if (cap > SIZE_MAX / 2) {
            free(buf);
            __klep_io_set_err(out_err, 7);
            return NULL;
        }
        cap *= 2;
        char* nb = (char*)realloc(buf, cap);
        if (nb == NULL) {
            free(buf);
            __klep_io_set_err(out_err, 7);
            return NULL;
        }
        buf = nb;
    }
#endif
}

uint64_t __klep_fs_modified_time(const char* path, uint32_t path_len, int32_t* out_err) {
    __klep_io_set_err(out_err, 0);
#ifdef _WIN32
    wchar_t* wpath = __klep_fs_to_wpath(path, path_len, out_err);
    if (wpath == NULL) {
        return 0;
    }
    struct _stat64 st;
    errno = 0;
    if (_wstat64(wpath, &st) != 0) {
        int saved = errno ? errno : EIO;
        free(wpath);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved));
        return 0;
    }
    free(wpath);
    return st.st_mtime < 0 ? 0 : (uint64_t)st.st_mtime;
#else
    char* cpath = __klep_fs_to_cpath(path, path_len, out_err);
    if (cpath == NULL) {
        return 0;
    }
    struct stat st;
    errno = 0;
    if (stat(cpath, &st) != 0) {
        int saved = errno ? errno : EIO;
        free(cpath);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved));
        return 0;
    }
    free(cpath);
    return st.st_mtime < 0 ? 0 : (uint64_t)st.st_mtime;
#endif
}

char* __klep_env_var(const char* name, uint32_t name_len, uint32_t* out_len, bool* out_found) {
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (out_found != NULL) {
        *out_found = false;
    }
    if (name == NULL || name_len == 0 || memchr(name, '\0', name_len) != NULL) {
        return NULL;
    }

#ifdef _WIN32
    int32_t dummy_err = 0;
    wchar_t* wname = __klep_fs_to_wpath(name, name_len, &dummy_err);
    if (wname == NULL) {
        return NULL;
    }
    const wchar_t* wval = _wgetenv(wname);
    free(wname);
    if (wval == NULL) {
        return NULL;
    }
    int utf8_len = WideCharToMultiByte(CP_UTF8, 0, wval, -1, NULL, 0, NULL, NULL);
    if (utf8_len <= 0) {
        return NULL;
    }
    size_t slen = (size_t)(utf8_len - 1);
    char* buf = (char*)malloc(slen > 0 ? slen : 1);
    if (buf == NULL) {
        return NULL;
    }
    if (slen > 0) {
        WideCharToMultiByte(CP_UTF8, 0, wval, -1, buf, utf8_len, NULL, NULL);
    }
    if (out_len != NULL) {
        *out_len = (uint32_t)slen;
    }
    if (out_found != NULL) {
        *out_found = true;
    }
    return buf;
#else
    int32_t dummy_err = 0;
    char* cname = __klep_fs_to_cpath(name, name_len, &dummy_err);
    if (cname == NULL) {
        return NULL;
    }
    const char* val = getenv(cname);
    free(cname);
    if (val == NULL) {
        return NULL;
    }
    size_t slen = strlen(val);
    char* buf = (char*)malloc(slen > 0 ? slen : 1);
    if (buf == NULL) {
        return NULL;
    }
    if (slen > 0) {
        memcpy(buf, val, slen);
    }
    if (out_len != NULL) {
        *out_len = (uint32_t)slen;
    }
    if (out_found != NULL) {
        *out_found = true;
    }
    return buf;
#endif
}

char* __klep_env_current_exe(uint32_t* out_len, int32_t* out_err) {
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (out_len == NULL) {
        __klep_io_set_err(out_err, 4);
        return NULL;
    }

#ifdef _WIN32
    DWORD cap = 260;
    wchar_t* wbuf = (wchar_t*)malloc((size_t)cap * sizeof(wchar_t));
    if (wbuf == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }
    for (;;) {
        DWORD n = GetModuleFileNameW(NULL, wbuf, cap);
        if (n == 0) {
            free(wbuf);
            __klep_io_set_err(out_err, 6);
            return NULL;
        }
        if (n < cap) {
            int utf8_len = WideCharToMultiByte(CP_UTF8, 0, wbuf, (int)n, NULL, 0, NULL, NULL);
            if (utf8_len <= 0) {
                free(wbuf);
                __klep_io_set_err(out_err, 6);
                return NULL;
            }
            char* buf = (char*)malloc((size_t)utf8_len);
            if (buf == NULL) {
                free(wbuf);
                __klep_io_set_err(out_err, 7);
                return NULL;
            }
            WideCharToMultiByte(CP_UTF8, 0, wbuf, (int)n, buf, utf8_len, NULL, NULL);
            free(wbuf);
            *out_len = (uint32_t)utf8_len;
            __klep_io_set_err(out_err, 0);
            return buf;
        }
        if (cap > 65536) {
            free(wbuf);
            __klep_io_set_err(out_err, 4);
            return NULL;
        }
        cap *= 2;
        wchar_t* nw = (wchar_t*)realloc(wbuf, (size_t)cap * sizeof(wchar_t));
        if (nw == NULL) {
            free(wbuf);
            __klep_io_set_err(out_err, 7);
            return NULL;
        }
        wbuf = nw;
    }
#elif defined(__APPLE__)
    uint32_t cap = 256;
    char* buf = (char*)malloc((size_t)cap);
    if (buf == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }
    if (_NSGetExecutablePath(buf, &cap) != 0) {
        if (cap == 0) {
            free(buf);
            __klep_io_set_err(out_err, 6);
            return NULL;
        }
        char* nb = (char*)realloc(buf, (size_t)cap);
        if (nb == NULL) {
            free(buf);
            __klep_io_set_err(out_err, 7);
            return NULL;
        }
        buf = nb;
        if (_NSGetExecutablePath(buf, &cap) != 0) {
            free(buf);
            __klep_io_set_err(out_err, 6);
            return NULL;
        }
    }
    *out_len = (uint32_t)strlen(buf);
    __klep_io_set_err(out_err, 0);
    return buf;
#else
    size_t cap = 256;
    char* buf = (char*)malloc(cap);
    if (buf == NULL) {
        __klep_io_set_err(out_err, 7);
        return NULL;
    }
    for (;;) {
        errno = 0;
        ssize_t n = readlink("/proc/self/exe", buf, cap);
        if (n < 0) {
            int saved = errno ? errno : EIO;
            free(buf);
            __klep_io_set_err(out_err, __klep_io_map_errno(saved));
            return NULL;
        }
        if ((size_t)n < cap) {
            *out_len = (uint32_t)n;
            __klep_io_set_err(out_err, 0);
            return buf;
        }
        if (cap > SIZE_MAX / 2) {
            free(buf);
            __klep_io_set_err(out_err, 7);
            return NULL;
        }
        cap *= 2;
        char* nb = (char*)realloc(buf, cap);
        if (nb == NULL) {
            free(buf);
            __klep_io_set_err(out_err, 7);
            return NULL;
        }
        buf = nb;
    }
#endif
}

#ifdef _WIN32
static void __klep_win_append_arg(wchar_t** out, size_t* len, size_t* cap, const wchar_t* arg) {
    size_t alen = wcslen(arg);
    bool need_quotes = (alen == 0);
    for (size_t i = 0; i < alen; i++) {
        if (arg[i] == L' ' || arg[i] == L'\t' || arg[i] == L'\n' || arg[i] == L'\v' || arg[i] == L'"') {
            need_quotes = true;
            break;
        }
    }
    size_t worst = alen * 2 + 4;
    if (*len + worst > *cap) {
        size_t new_cap = (*cap == 0) ? 256 : *cap;
        while (new_cap < *len + worst) {
            new_cap *= 2;
        }
        wchar_t* nb = (wchar_t*)realloc(*out, new_cap * sizeof(wchar_t));
        if (nb == NULL) {
            return;
        }
        *out = nb;
        *cap = new_cap;
    }
    if (!need_quotes) {
        memcpy(*out + *len, arg, alen * sizeof(wchar_t));
        *len += alen;
        return;
    }
    (*out)[(*len)++] = L'"';
    for (size_t i = 0; i < alen; i++) {
        size_t backslashes = 0;
        while (i < alen && arg[i] == L'\\') {
            backslashes++;
            i++;
        }
        if (i == alen) {
            for (size_t b = 0; b < backslashes * 2; b++) {
                (*out)[(*len)++] = L'\\';
            }
            break;
        } else if (arg[i] == L'"') {
            for (size_t b = 0; b < backslashes * 2 + 1; b++) {
                (*out)[(*len)++] = L'\\';
            }
            (*out)[(*len)++] = L'"';
        } else {
            for (size_t b = 0; b < backslashes; b++) {
                (*out)[(*len)++] = L'\\';
            }
            (*out)[(*len)++] = arg[i];
        }
    }
    (*out)[(*len)++] = L'"';
}
#endif

int32_t __klep_process_run(
    const char* program,
    uint32_t prog_len,
    const char* args_packed,
    uint32_t args_packed_len,
    uint32_t argc,
    int32_t* out_err
) {
    __klep_io_set_err(out_err, 0);
    if (program == NULL || prog_len == 0 || memchr(program, '\0', prog_len) != NULL) {
        __klep_io_set_err(out_err, 4);
        return -1;
    }

#ifdef _WIN32
    wchar_t* wprog = __klep_fs_to_wpath(program, prog_len, out_err);
    if (wprog == NULL) {
        return -1;
    }
    wchar_t* cmdline = NULL;
    size_t clen = 0;
    size_t ccap = 0;
    __klep_win_append_arg(&cmdline, &clen, &ccap, wprog);
    free(wprog);

    uint32_t offset = 0;
    for (uint32_t i = 0; i < argc; i++) {
        if (offset > args_packed_len) {
            break;
        }
        const char* a = args_packed + offset;
        size_t alen = strnlen(a, args_packed_len - offset);
        if (clen + 2 > ccap) {
            size_t ncap = ccap * 2 + 16;
            wchar_t* nb = (wchar_t*)realloc(cmdline, ncap * sizeof(wchar_t));
            if (nb == NULL) {
                free(cmdline);
                __klep_io_set_err(out_err, 7);
                return -1;
            }
            cmdline = nb;
            ccap = ncap;
        }
        cmdline[clen++] = L' ';
        int wlen = MultiByteToWideChar(CP_UTF8, 0, a, (int)alen, NULL, 0);
        wchar_t* warg = (wchar_t*)malloc(((size_t)wlen + 1) * sizeof(wchar_t));
        if (warg == NULL) {
            free(cmdline);
            __klep_io_set_err(out_err, 7);
            return -1;
        }
        if (wlen > 0) {
            MultiByteToWideChar(CP_UTF8, 0, a, (int)alen, warg, wlen);
        }
        warg[wlen] = L'\0';
        __klep_win_append_arg(&cmdline, &clen, &ccap, warg);
        free(warg);
        offset += (uint32_t)alen + 1;
    }
    if (cmdline == NULL) {
        __klep_io_set_err(out_err, 7);
        return -1;
    }
    cmdline[clen] = L'\0';

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));

    fflush(stdout);
    fflush(stderr);
    if (!CreateProcessW(NULL, cmdline, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        DWORD dw = GetLastError();
        free(cmdline);
        if (dw == ERROR_FILE_NOT_FOUND || dw == ERROR_PATH_NOT_FOUND) {
            __klep_io_set_err(out_err, 1);
        } else if (dw == ERROR_ACCESS_DENIED) {
            __klep_io_set_err(out_err, 2);
        } else {
            __klep_io_set_err(out_err, 6);
        }
        return -1;
    }
    free(cmdline);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int32_t)exit_code;
#else
    char* cprog = __klep_fs_to_cpath(program, prog_len, out_err);
    if (cprog == NULL) {
        return -1;
    }
    char** argv = (char**)malloc(((size_t)argc + 2) * sizeof(char*));
    if (argv == NULL) {
        free(cprog);
        __klep_io_set_err(out_err, 7);
        return -1;
    }
    argv[0] = cprog;

    uint32_t offset = 0;
    for (uint32_t i = 0; i < argc; i++) {
        if (offset >= args_packed_len) {
            argv[i + 1] = (char*)"";
        } else {
            const char* a = args_packed + offset;
            size_t alen = strnlen(a, args_packed_len - offset);
            argv[i + 1] = (char*)a;
            offset += (uint32_t)alen + 1;
        }
    }
    argv[argc + 1] = NULL;

    int err_pipe[2];
    if (pipe(err_pipe) != 0) {
        int saved = errno ? errno : EIO;
        free(argv);
        free(cprog);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved));
        return -1;
    }
    fcntl(err_pipe[0], F_SETFD, FD_CLOEXEC);
    fcntl(err_pipe[1], F_SETFD, FD_CLOEXEC);

    fflush(stdout);
    fflush(stderr);

    pid_t pid = fork();
    if (pid < 0) {
        int saved = errno ? errno : EIO;
        close(err_pipe[0]);
        close(err_pipe[1]);
        free(argv);
        free(cprog);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved));
        return -1;
    }
    if (pid == 0) {
        close(err_pipe[0]);
        execvp(cprog, argv);
        int child_errno = errno ? errno : EIO;
        ssize_t ignored = write(err_pipe[1], &child_errno, sizeof(child_errno));
        (void)ignored;
        close(err_pipe[1]);
        _exit(127);
    }

    close(err_pipe[1]);
    int child_errno = 0;
    ssize_t nread = read(err_pipe[0], &child_errno, sizeof(child_errno));
    close(err_pipe[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            break;
        }
    }

    free(argv);
    free(cprog);

    if (nread == (ssize_t)sizeof(child_errno)) {
        __klep_io_set_err(out_err, __klep_io_map_errno(child_errno));
        return -1;
    }

    if (WIFEXITED(status)) {
        return (int32_t)WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return (int32_t)(128 + WTERMSIG(status));
    }
    return 1;
#endif
}
