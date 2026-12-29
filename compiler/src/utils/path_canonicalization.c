#include "path_canonicalization.h"

#ifdef _WIN32
#include <ctype.h>
#endif




#ifdef _WIN32

#include <windows.h>
#include <wchar.h>

static wchar_t* utf8_to_wide(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    if (n == 0) return NULL;

    wchar_t *w = malloc((size_t)n * sizeof *w);
    if (w == NULL) return NULL;

    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) == 0) {
        free(w);
        return NULL;
    }
    return w;
}

static char* wide_to_utf8(const wchar_t* w) {
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, NULL, 0, NULL, NULL);
    if (n == 0) return NULL;

    char *s = malloc((size_t)n);
    if (s == NULL) return NULL;

    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, s, n, NULL, NULL) == 0) {
        free(s);
        return NULL;
    }
    return s;
}

char* path_canonicalize(const char* path) {
    if (path == NULL) return NULL;

    wchar_t *wpath = utf8_to_wide(path);
    if (wpath == NULL) return NULL;

    HANDLE h = CreateFileW(wpath, 0,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(wpath);
    if (h == INVALID_HANDLE_VALUE) return NULL;

    DWORD n = GetFinalPathNameByHandleW(h, NULL, 0, VOLUME_NAME_DOS);
    if (n == 0) {
        CloseHandle(h);
        return NULL;
    }

    wchar_t *buf = malloc(((size_t)n + 1) * sizeof *buf);
    if (buf == NULL) {
        CloseHandle(h);
        return NULL;
    }

    DWORD m = GetFinalPathNameByHandleW(h, buf, n + 1, VOLUME_NAME_DOS);
    CloseHandle(h);
    if (m == 0 || m > n) {
        free(buf);
        return NULL;
    }

    const wchar_t *start = buf;
    if (wcsncmp(buf, L"\\\\?\\UNC\\", 8) == 0) {
        buf[6] = L'\\';
        start = buf + 6;
    } else if (wcsncmp(buf, L"\\\\?\\", 4) == 0 && buf[4] != L'\0' && buf[5] == L':') {
        start = buf + 4;
    }

    char *result = wide_to_utf8(start);
    free(buf);
    return result;
}

#else


char* path_canonicalize(const char* path) {
    if (path == NULL) return NULL;
    return realpath(path, NULL);
}

#endif

static bool path_is_sep(const char c) {
    return c == '/' || c == '\\';
}

static bool path_prefix_matches(const char* path, const char* base, const size_t len) {
#ifdef _WIN32
    for (size_t i = 0; i < len; i++) {
        const char a = path[i];
        const char b = base[i];
        if (path_is_sep(a) && path_is_sep(b)) {
            continue;
        }
        if (tolower((unsigned char)a) != tolower((unsigned char)b)) {
            return false;
        }
    }
    return true;
#else
    return memcmp(path, base, len) == 0;
#endif
}

SV path_relative_to_base(const SV canonical_path, const SV canonical_base_dir) {
    if (canonical_base_dir.len == 0 || canonical_path.len <= canonical_base_dir.len) {
        return canonical_path;
    }

    if (!path_prefix_matches(canonical_path.start, canonical_base_dir.start, canonical_base_dir.len)) {
        return canonical_path;
    }

    if (path_is_sep(canonical_base_dir.start[canonical_base_dir.len - 1])) {
        return SV_from_str_len(
            canonical_path.start + canonical_base_dir.len,
            canonical_path.len - canonical_base_dir.len
        );
    }

    if (!path_is_sep(canonical_path.start[canonical_base_dir.len]) ||
        canonical_path.len <= canonical_base_dir.len + 1) {
        return canonical_path;
    }

    return SV_from_str_len(
        canonical_path.start + canonical_base_dir.len + 1,
        canonical_path.len - canonical_base_dir.len - 1
    );
}

bool path_equal(const SV a, const SV b) {
    if (a.len != b.len) {
        return false;
    }
    return path_prefix_matches(a.start, b.start, a.len);
}

bool path_is_under(const SV path, const SV dir) {
    if (dir.len == 0 || path.len < dir.len) {
        return false;
    }
    if (!path_prefix_matches(path.start, dir.start, dir.len)) {
        return false;
    }
    return path.len == dir.len
        || path_is_sep(dir.start[dir.len - 1])
        || path_is_sep(path.start[dir.len]);
}
