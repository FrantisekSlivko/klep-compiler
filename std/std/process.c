#include "_common.h"

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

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

typedef struct {
    char* data;
    size_t len;
    size_t cap;
} __klep_byte_buf;

static bool __klep_buf_append(__klep_byte_buf* buf, const char* chunk, size_t n) {
    if (n == 0) {
        return true;
    }
    if (n > SIZE_MAX - buf->len) {
        return false;
    }
    size_t needed = buf->len + n;
    if (needed > buf->cap) {
        size_t new_cap = (buf->cap == 0) ? 4096 : buf->cap;
        while (new_cap < needed) {
            if (new_cap > SIZE_MAX / 2) {
                new_cap = needed;
                break;
            }
            new_cap *= 2;
        }
        char* nb = (char*)realloc(buf->data, new_cap);
        if (nb == NULL) {
            return false;
        }
        buf->data = nb;
        buf->cap = new_cap;
    }
    memcpy(buf->data + buf->len, chunk, n);
    buf->len += n;
    return true;
}

#ifdef _WIN32
typedef struct {
    HANDLE pipe;
    __klep_byte_buf buf;
    int32_t err;
} __klep_win_drain_ctx;

static void __klep_win_drain_pipe(__klep_win_drain_ctx* ctx) {
    char tmp[4096];
    for (;;) {
        DWORD nread = 0;
        BOOL ok = ReadFile(ctx->pipe, tmp, (DWORD)sizeof(tmp), &nread, NULL);
        if (!ok || nread == 0) {
            if (!ok) {
                DWORD dw = GetLastError();
                if (dw != ERROR_BROKEN_PIPE && dw != ERROR_HANDLE_EOF) {
                    ctx->err = 6;
                }
            }
            break;
        }
        if (!__klep_buf_append(&ctx->buf, tmp, (size_t)nread)) {
            ctx->err = 7;
            break;
        }
    }
}

static DWORD WINAPI __klep_win_drain_thread(LPVOID param) {
    __klep_win_drain_pipe((__klep_win_drain_ctx*)param);
    return 0;
}
#endif

int32_t __klep_process_run_capture(
    const char* program,
    uint32_t prog_len,
    const char* args_packed,
    uint32_t args_packed_len,
    uint32_t argc,
    char** out_stdout,
    uint32_t* out_stdout_len,
    char** out_stderr,
    uint32_t* out_stderr_len,
    int32_t* out_err
) {
    if (out_stdout != NULL) {
        *out_stdout = NULL;
    }
    if (out_stdout_len != NULL) {
        *out_stdout_len = 0;
    }
    if (out_stderr != NULL) {
        *out_stderr = NULL;
    }
    if (out_stderr_len != NULL) {
        *out_stderr_len = 0;
    }
    __klep_io_set_err(out_err, 0);

    if (out_stdout == NULL || out_stdout_len == NULL || out_stderr == NULL || out_stderr_len == NULL) {
        __klep_io_set_err(out_err, 4);
        return -1;
    }
    if (program == NULL || prog_len == 0 || memchr(program, '\0', prog_len) != NULL) {
        __klep_io_set_err(out_err, 4);
        return -1;
    }
    if (args_packed_len > 0 && args_packed == NULL) {
        __klep_io_set_err(out_err, 4);
        return -1;
    }

    char* args_copy = (char*)malloc((size_t)args_packed_len + 1);
    if (args_copy == NULL) {
        __klep_io_set_err(out_err, 7);
        return -1;
    }
    if (args_packed_len > 0) {
        memcpy(args_copy, args_packed, args_packed_len);
    }
    args_copy[args_packed_len] = '\0';

#ifdef _WIN32
    wchar_t* wprog = __klep_fs_to_wpath(program, prog_len, out_err);
    if (wprog == NULL) {
        free(args_copy);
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
        const char* a = args_copy + offset;
        size_t alen = strnlen(a, args_packed_len - offset);
        if (clen + 2 > ccap) {
            size_t ncap = ccap * 2 + 16;
            wchar_t* nb = (wchar_t*)realloc(cmdline, ncap * sizeof(wchar_t));
            if (nb == NULL) {
                free(cmdline);
                free(args_copy);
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
            free(args_copy);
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
    free(args_copy);
    if (cmdline == NULL) {
        __klep_io_set_err(out_err, 7);
        return -1;
    }
    cmdline[clen] = L'\0';

    SECURITY_ATTRIBUTES sa;
    ZeroMemory(&sa, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE out_read = NULL;
    HANDLE out_write = NULL;
    HANDLE err_read = NULL;
    HANDLE err_write = NULL;

    if (!CreatePipe(&out_read, &out_write, &sa, 0)) {
        free(cmdline);
        __klep_io_set_err(out_err, 6);
        return -1;
    }
    if (!SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0)) {
        CloseHandle(out_read);
        CloseHandle(out_write);
        free(cmdline);
        __klep_io_set_err(out_err, 6);
        return -1;
    }
    if (!CreatePipe(&err_read, &err_write, &sa, 0)) {
        CloseHandle(out_read);
        CloseHandle(out_write);
        free(cmdline);
        __klep_io_set_err(out_err, 6);
        return -1;
    }
    if (!SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0)) {
        CloseHandle(out_read);
        CloseHandle(out_write);
        CloseHandle(err_read);
        CloseHandle(err_write);
        free(cmdline);
        __klep_io_set_err(out_err, 6);
        return -1;
    }

    HANDLE inherit_handles[3];
    DWORD inherit_count = 0;
    inherit_handles[inherit_count++] = out_write;
    inherit_handles[inherit_count++] = err_write;

    HANDLE h_stdin = GetStdHandle(STD_INPUT_HANDLE);
    bool has_stdin = false;
    if (h_stdin != NULL && h_stdin != INVALID_HANDLE_VALUE) {
        DWORD hflags = 0;
        if (GetHandleInformation(h_stdin, &hflags) && (hflags & HANDLE_FLAG_INHERIT) != 0) {
            inherit_handles[inherit_count++] = h_stdin;
            has_stdin = true;
        }
    }

    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attr_size);
    LPPROC_THREAD_ATTRIBUTE_LIST attr_list = (LPPROC_THREAD_ATTRIBUTE_LIST)malloc(attr_size);
    if (attr_list == NULL) {
        CloseHandle(out_read);
        CloseHandle(out_write);
        CloseHandle(err_read);
        CloseHandle(err_write);
        free(cmdline);
        __klep_io_set_err(out_err, 7);
        return -1;
    }
    if (!InitializeProcThreadAttributeList(attr_list, 1, 0, &attr_size) ||
        !UpdateProcThreadAttribute(
            attr_list,
            0,
            PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            inherit_handles,
            inherit_count * sizeof(HANDLE),
            NULL,
            NULL
        )) {
        DeleteProcThreadAttributeList(attr_list);
        free(attr_list);
        CloseHandle(out_read);
        CloseHandle(out_write);
        CloseHandle(err_read);
        CloseHandle(err_write);
        free(cmdline);
        __klep_io_set_err(out_err, 6);
        return -1;
    }

    STARTUPINFOEXW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = has_stdin ? h_stdin : NULL;
    si.StartupInfo.hStdOutput = out_write;
    si.StartupInfo.hStdError = err_write;
    si.lpAttributeList = attr_list;
    ZeroMemory(&pi, sizeof(pi));

    fflush(stdout);
    fflush(stderr);
    BOOL created = CreateProcessW(
        NULL,
        cmdline,
        NULL,
        NULL,
        TRUE,
        EXTENDED_STARTUPINFO_PRESENT,
        NULL,
        NULL,
        &si.StartupInfo,
        &pi
    );
    DWORD create_err = created ? 0 : GetLastError();

    DeleteProcThreadAttributeList(attr_list);
    free(attr_list);
    free(cmdline);
    CloseHandle(out_write);
    CloseHandle(err_write);

    if (!created) {
        CloseHandle(out_read);
        CloseHandle(err_read);
        if (create_err == ERROR_FILE_NOT_FOUND || create_err == ERROR_PATH_NOT_FOUND) {
            __klep_io_set_err(out_err, 1);
        } else if (create_err == ERROR_ACCESS_DENIED) {
            __klep_io_set_err(out_err, 2);
        } else {
            __klep_io_set_err(out_err, 6);
        }
        return -1;
    }

    __klep_win_drain_ctx stdout_ctx = { out_read, { NULL, 0, 0 }, 0 };
    __klep_win_drain_ctx stderr_ctx = { err_read, { NULL, 0, 0 }, 0 };

    HANDLE err_thread = CreateThread(NULL, 0, __klep_win_drain_thread, &stderr_ctx, 0, NULL);
    if (err_thread == NULL) {
        CloseHandle(out_read);
        CloseHandle(err_read);
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        __klep_io_set_err(out_err, 6);
        return -1;
    }

    __klep_win_drain_pipe(&stdout_ctx);
    WaitForSingleObject(err_thread, INFINITE);
    CloseHandle(err_thread);
    CloseHandle(out_read);
    CloseHandle(err_read);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (stdout_ctx.err != 0 || stderr_ctx.err != 0 ||
        stdout_ctx.buf.len > UINT32_MAX || stderr_ctx.buf.len > UINT32_MAX) {
        free(stdout_ctx.buf.data);
        free(stderr_ctx.buf.data);
        int32_t err_code = (stdout_ctx.err != 0) ? stdout_ctx.err : (stderr_ctx.err != 0 ? stderr_ctx.err : 7);
        __klep_io_set_err(out_err, err_code);
        return -1;
    }

    *out_stdout = stdout_ctx.buf.data;
    *out_stdout_len = (uint32_t)stdout_ctx.buf.len;
    *out_stderr = stderr_ctx.buf.data;
    *out_stderr_len = (uint32_t)stderr_ctx.buf.len;
    return (int32_t)exit_code;
#else
    char* cprog = __klep_fs_to_cpath(program, prog_len, out_err);
    if (cprog == NULL) {
        free(args_copy);
        return -1;
    }
    char** argv = (char**)malloc(((size_t)argc + 2) * sizeof(char*));
    if (argv == NULL) {
        free(cprog);
        free(args_copy);
        __klep_io_set_err(out_err, 7);
        return -1;
    }
    argv[0] = cprog;

    uint32_t offset = 0;
    for (uint32_t i = 0; i < argc; i++) {
        if (offset >= args_packed_len) {
            argv[i + 1] = (char*)"";
        } else {
            char* a = args_copy + offset;
            size_t alen = strnlen(a, args_packed_len - offset);
            argv[i + 1] = a;
            offset += (uint32_t)alen + 1;
        }
    }
    argv[argc + 1] = NULL;

    int stdout_pipe[2] = { -1, -1 };
    int stderr_pipe[2] = { -1, -1 };
    int err_pipe[2] = { -1, -1 };

    if (pipe(stdout_pipe) != 0) {
        int saved = errno ? errno : EIO;
        free(argv);
        free(cprog);
        free(args_copy);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved));
        return -1;
    }
    if (pipe(stderr_pipe) != 0) {
        int saved = errno ? errno : EIO;
        close(stdout_pipe[0]);
        close(stdout_pipe[1]);
        free(argv);
        free(cprog);
        free(args_copy);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved));
        return -1;
    }
    if (pipe(err_pipe) != 0) {
        int saved = errno ? errno : EIO;
        close(stdout_pipe[0]);
        close(stdout_pipe[1]);
        close(stderr_pipe[0]);
        close(stderr_pipe[1]);
        free(argv);
        free(cprog);
        free(args_copy);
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
        close(stdout_pipe[0]);
        close(stdout_pipe[1]);
        close(stderr_pipe[0]);
        close(stderr_pipe[1]);
        close(err_pipe[0]);
        close(err_pipe[1]);
        free(argv);
        free(cprog);
        free(args_copy);
        __klep_io_set_err(out_err, __klep_io_map_errno(saved));
        return -1;
    }
    if (pid == 0) {
        close(err_pipe[0]);
        close(stdout_pipe[0]);
        close(stderr_pipe[0]);

        while (dup2(stdout_pipe[1], STDOUT_FILENO) < 0) {
            if (errno != EINTR) {
                int child_errno = errno ? errno : EIO;
                ssize_t ignored = write(err_pipe[1], &child_errno, sizeof(child_errno));
                (void)ignored;
                close(err_pipe[1]);
                _exit(127);
            }
        }
        if (stdout_pipe[1] != STDOUT_FILENO) {
            close(stdout_pipe[1]);
        }

        while (dup2(stderr_pipe[1], STDERR_FILENO) < 0) {
            if (errno != EINTR) {
                int child_errno = errno ? errno : EIO;
                ssize_t ignored = write(err_pipe[1], &child_errno, sizeof(child_errno));
                (void)ignored;
                close(err_pipe[1]);
                _exit(127);
            }
        }
        if (stderr_pipe[1] != STDERR_FILENO) {
            close(stderr_pipe[1]);
        }

        execvp(cprog, argv);
        int child_errno = errno ? errno : EIO;
        ssize_t ignored = write(err_pipe[1], &child_errno, sizeof(child_errno));
        (void)ignored;
        close(err_pipe[1]);
        _exit(127);
    }

    close(stdout_pipe[1]);
    close(stderr_pipe[1]);
    close(err_pipe[1]);

    __klep_byte_buf out_buf = { NULL, 0, 0 };
    __klep_byte_buf err_buf = { NULL, 0, 0 };
    int32_t drain_err = 0;

    struct pollfd fds[2];
    fds[0].fd = stdout_pipe[0];
    fds[0].events = POLLIN;
    fds[0].revents = 0;
    fds[1].fd = stderr_pipe[0];
    fds[1].events = POLLIN;
    fds[1].revents = 0;

    int open_fds = 2;
    char tmp[4096];
    while (open_fds > 0 && drain_err == 0) {
        int rc = poll(fds, 2, -1);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            drain_err = __klep_io_map_errno(errno ? errno : EIO);
            break;
        }
        for (int idx = 0; idx < 2; idx++) {
            if (fds[idx].fd < 0) {
                continue;
            }
            if (fds[idx].revents & (POLLIN | POLLHUP | POLLERR)) {
                ssize_t r = read(fds[idx].fd, tmp, sizeof(tmp));
                if (r > 0) {
                    __klep_byte_buf* target = (idx == 0) ? &out_buf : &err_buf;
                    if (!__klep_buf_append(target, tmp, (size_t)r)) {
                        drain_err = 7;
                        break;
                    }
                } else if (r == 0) {
                    close(fds[idx].fd);
                    fds[idx].fd = -1;
                    open_fds--;
                } else {
                    if (errno != EINTR) {
                        drain_err = __klep_io_map_errno(errno ? errno : EIO);
                        break;
                    }
                }
            } else if (fds[idx].revents & POLLNVAL) {
                close(fds[idx].fd);
                fds[idx].fd = -1;
                open_fds--;
            }
        }
    }

    if (fds[0].fd >= 0) {
        close(fds[0].fd);
    }
    if (fds[1].fd >= 0) {
        close(fds[1].fd);
    }

    int child_errno = 0;
    ssize_t nread = 0;
    for (;;) {
        nread = read(err_pipe[0], &child_errno, sizeof(child_errno));
        if (nread < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    close(err_pipe[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            break;
        }
    }

    free(argv);
    free(cprog);
    free(args_copy);

    if (nread == (ssize_t)sizeof(child_errno)) {
        free(out_buf.data);
        free(err_buf.data);
        __klep_io_set_err(out_err, __klep_io_map_errno(child_errno));
        return -1;
    }
    if (drain_err != 0) {
        free(out_buf.data);
        free(err_buf.data);
        __klep_io_set_err(out_err, drain_err);
        return -1;
    }
    if (out_buf.len > UINT32_MAX || err_buf.len > UINT32_MAX) {
        free(out_buf.data);
        free(err_buf.data);
        __klep_io_set_err(out_err, 7);
        return -1;
    }

    *out_stdout = out_buf.data;
    *out_stdout_len = (uint32_t)out_buf.len;
    *out_stderr = err_buf.data;
    *out_stderr_len = (uint32_t)err_buf.len;

    if (WIFEXITED(status)) {
        return (int32_t)WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return (int32_t)(128 + WTERMSIG(status));
    }
    return 1;
#endif
}
