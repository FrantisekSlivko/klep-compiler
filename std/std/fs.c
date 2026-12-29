#include "_common.h"

#ifdef _WIN32
#include <direct.h>
#include <sys/stat.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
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
