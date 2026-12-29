#ifndef KLEP_STD_COMMON_H
#define KLEP_STD_COMMON_H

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
#endif

static inline int32_t __klep_io_map_errno(int err) {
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

static inline void __klep_io_set_err(int32_t* out_err, int32_t code) {
    if (out_err != NULL) {
        *out_err = code;
    }
}

static inline int32_t __klep_io_write_bytes_raw(FILE* f, const uint8_t* data, uint32_t len, uint32_t* out_written) {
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

static inline int32_t __klep_io_flush_raw(FILE* f) {
    if (f == NULL) {
        return 4; /* InvalidInput */
    }
    errno = 0;
    if (fflush(f) != 0) {
        return __klep_io_map_errno(errno ? errno : EIO);
    }
    return 0;
}

#ifdef _WIN32
static inline wchar_t* __klep_fs_to_wpath(const char* path, uint32_t path_len, int32_t* out_err) {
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
static inline char* __klep_fs_to_cpath(const char* path, uint32_t path_len, int32_t* out_err) {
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

#endif
