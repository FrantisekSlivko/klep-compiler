#include "_common.h"

#ifndef _WIN32
#include <unistd.h>
#endif

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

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

int32_t __klep_env_platform(void) {
#if defined(__linux__) && (defined(__x86_64__) || defined(_M_X64))
    return 1;
#elif defined(__APPLE__) && defined(__x86_64__)
    return 2;
#elif (defined(_WIN32) || defined(_WIN64)) && (defined(__x86_64__) || defined(_M_X64))
    return 3;
#elif defined(__linux__) && (defined(__aarch64__) || defined(_M_ARM64))
    return 4;
#elif defined(__APPLE__) && (defined(__aarch64__) || defined(__arm64__))
    return 5;
#elif defined(__linux__) && defined(__riscv) && (__riscv_xlen == 64)
    return 6;
#else
    return 0;
#endif
}
