#include "backend.h"

#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include "utils/dev.h"

#ifdef _WIN32
#define POPEN  _popen
#define PCLOSE _pclose
#define POPEN_MODE "wb"
#else
#define POPEN  popen
#define PCLOSE pclose
#define POPEN_MODE "w"
#endif

#define BACKEND_COMMAND_MAX_SIZE 2048

static bool cmd_append(char* buf, size_t cap, size_t* len, const char* fmt, ...) {
    if (*len >= cap) {
        return false;
    }
    va_list args;
    va_start(args, fmt);
    const int written = vsnprintf(buf + *len, cap - *len, fmt, args);
    va_end(args);

    if (written < 0) {
        fprintf(stderr, "Failed to format backend command\n");
        return false;
    }
    const size_t remaining = cap - *len;
    if ((size_t)written >= remaining) {
        errno = ENAMETOOLONG;
        fprintf(stderr, "Backend command exceeds maximum length (%zu bytes)\n", cap - 1);
        return false;
    }
    *len += (size_t)written;
    return true;
}

static bool cmd_append_quoted_sv(char* buf, size_t cap, size_t* len, SV sv) {
    if (sv.len >= 2 &&
        ((sv.start[0] == '"' && sv.start[sv.len - 1] == '"') ||
         (sv.start[0] == '\'' && sv.start[sv.len - 1] == '\''))) {
        return cmd_append(buf, cap, len, SV_format, SV_v_args(sv));
    }
    return cmd_append(buf, cap, len, "\""SV_format"\"", SV_v_args(sv));
}

static const char* wrap_for_shell(const char* cmd) {
#ifdef _WIN32
    const size_t len = strlen(cmd);
    char* nw = malloc(sizeof(char)*(len+4));
    if (nw == NULL) {
        return NULL;
    }
    snprintf(nw, len+4, "\"%s\"", cmd );
    return nw;
#else
    return cmd;
#endif
    UNREACHABLE()
}

FILE* open_pipe(const char* command) {

#ifndef NDEBUG
    printf("[CMD] '%s'\n", command);
#endif

    const char* cm = wrap_for_shell(command);
    if (cm == NULL) {
        const int saved_errno = errno;
        if (command != NULL) {
            if (saved_errno != 0) {
                fprintf(stderr, "Backend popen failed for '%s': %s\n", command, strerror(saved_errno));
            } else {
                fprintf(stderr, "Backend popen failed for '%s'\n", command);
            }
        } else {
            if (saved_errno != 0) {
                fprintf(stderr, "Backend popen failed: %s\n", strerror(saved_errno));
            } else {
                fprintf(stderr, "Backend popen failed\n");
            }
        }
        errno = saved_errno;
        return NULL;
    }

    FILE* pipe = POPEN(cm, POPEN_MODE);
#ifdef _WIN32
    free((void*)cm);
#endif
    if (pipe == NULL) {
        const int saved_errno = errno;
        if (saved_errno != 0) {
            fprintf(stderr, "Backend popen failed for '%s': %s\n", command, strerror(saved_errno));
        } else {
            fprintf(stderr, "Backend popen failed for '%s'\n", command);
        }
        errno = saved_errno;
        return NULL;
    }
    return pipe;
}

int close_pipe(FILE* pipe) {
    return PCLOSE(pipe);
}

static bool report_command_status(int status, const char* context, const char* command) {
    if (status == -1) {
        if (command != NULL) {
            fprintf(stderr, "Backend %s failed for '%s': %s\n", context, command, strerror(errno));
        } else {
            fprintf(stderr, "Backend %s failed: %s\n", context, strerror(errno));
        }
        return false;
    }

#ifndef _WIN32
    if (WIFEXITED(status)) {
        const int exit_code = WEXITSTATUS(status);
        if (exit_code == 0) {
            return true;
        }
        if (command != NULL) {
            fprintf(stderr, "Backend %s '%s' exited with code %d\n", context, command, exit_code);
        } else {
            fprintf(stderr, "Backend %s exited with code %d\n", context, exit_code);
        }
        return false;
    }
    if (WIFSIGNALED(status)) {
        const int sig = WTERMSIG(status);
        if (command != NULL) {
            fprintf(stderr, "Backend %s '%s' terminated by signal %d\n", context, command, sig);
        } else {
            fprintf(stderr, "Backend %s terminated by signal %d\n", context, sig);
        }
        return false;
    }
    if (command != NULL) {
        fprintf(stderr, "Backend %s '%s' terminated abnormally (status %d)\n", context, command, status);
    } else {
        fprintf(stderr, "Backend %s terminated abnormally (status %d)\n", context, status);
    }
    return false;
#else
    if (status == 0) {
        return true;
    }
    if (command != NULL) {
        fprintf(stderr, "Backend %s '%s' exited with code %d\n", context, command, status);
    } else {
        fprintf(stderr, "Backend %s exited with code %d\n", context, status);
    }
    return false;
#endif
}

int run_command(const char* command) {

#ifndef NDEBUG
    printf("[CMD] '%s'\n", command);
#endif

    const char* cm = wrap_for_shell(command);
    if (cm == NULL) {
        return -1;
    }
    const int status = system(cm);
#ifdef _WIN32
    free((void*)cm);
#endif
    return status;
}

static bool file_is_readable(const char* path) {
#ifdef _WIN32
    return _access(path, 4) == 0;
#else
    return access(path, R_OK) == 0;
#endif
}

static bool copy_path_checked(char* out_buf, size_t cap, const char* path) {
    const int written = snprintf(out_buf, cap, "%s", path);
    if (written < 0 || (size_t)written >= cap) {
        errno = ENAMETOOLONG;
        fprintf(stderr, "Path exceeds maximum length (%zu bytes): %s\n", cap - 1, path);
        return false;
    }
    return true;
}

static bool resolve_std_file_path_ex(const CompilerArgs* restrict args, const char* filename, char* out_buf, size_t cap, bool report_error) {
    if (args != NULL && args->std_path_provided) {
        const char* dir = args->std_path.start;
        size_t dir_len = args->std_path.len;
        while (dir_len > 1 && (dir[dir_len - 1] == '/' || dir[dir_len - 1] == '\\')) {
            dir_len--;
        }
        char candidate[1024];
        const bool has_sep = (dir_len > 0 && (dir[dir_len - 1] == '/' || dir[dir_len - 1] == '\\'));
        const int written = snprintf(
            candidate,
            sizeof(candidate),
            has_sep ? "%.*s%s" : "%.*s/%s",
            (int)dir_len,
            dir,
            filename
        );
        if (written > 0 && (size_t)written < sizeof(candidate) && file_is_readable(candidate)) {
            return copy_path_checked(out_buf, cap, candidate);
        }
        if (report_error) {
            fprintf(stderr, "Failed to locate std/%s in --std-path '%.*s'\n", filename, (int)dir_len, dir);
        }
        return false;
    }

    char exe_path[1024];
    bool has_exe_path = false;

#ifdef _WIN32
    const DWORD n = GetModuleFileNameA(NULL, exe_path, (DWORD)sizeof(exe_path));
    if (n > 0 && n < sizeof(exe_path)) {
        exe_path[n] = '\0';
        has_exe_path = true;
    }
#elif defined(__APPLE__)
    uint32_t size = (uint32_t)sizeof(exe_path);
    if (_NSGetExecutablePath(exe_path, &size) == 0) {
        has_exe_path = true;
    }
#elif defined(__linux__)
    const ssize_t n = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
    if (n > 0 && (size_t)n < sizeof(exe_path)) {
        exe_path[n] = '\0';
        has_exe_path = true;
    }
#endif

    if (has_exe_path) {
        char* last_slash = strrchr(exe_path, '/');
#ifdef _WIN32
        char* last_backslash = strrchr(exe_path, '\\');
        if (last_backslash != NULL && (last_slash == NULL || last_backslash > last_slash)) {
            last_slash = last_backslash;
        }
#endif
        if (last_slash != NULL) {
            *last_slash = '\0';
            char candidate[1024];
            const int written = snprintf(candidate, sizeof(candidate), "%s/../std/%s", exe_path, filename);
            if (written > 0 && (size_t)written < sizeof(candidate) && file_is_readable(candidate)) {
                return copy_path_checked(out_buf, cap, candidate);
            }
        }
    }

#ifdef KLEP_STD_DIR
    char fallback[1024];
    const int fb_written = snprintf(fallback, sizeof(fallback), "%s/%s", KLEP_STD_DIR, filename);
    if (fb_written > 0 && (size_t)fb_written < sizeof(fallback) && file_is_readable(fallback)) {
        return copy_path_checked(out_buf, cap, fallback);
    }
    if (report_error) {
        fprintf(stderr, "Failed to locate std/%s (checked executable-relative path and '%s')\n", filename, fallback);
    }
#else
    if (report_error) {
        fprintf(stderr, "Failed to locate std/%s\n", filename);
    }
#endif
    return false;
}

bool resolve_std_file_path(const CompilerArgs* restrict args, const char* filename, char* out_buf, size_t cap) {
    return resolve_std_file_path_ex(args, filename, out_buf, cap, true);
}

bool try_resolve_std_file_path(const CompilerArgs* restrict args, const char* filename, char* out_buf, size_t cap) {
    return resolve_std_file_path_ex(args, filename, out_buf, cap, false);
}

static bool verify_tool_command(const char* tool_name, SV tool_bin, const char* check_flag) {
    char command[BACKEND_COMMAND_MAX_SIZE];
    command[0] = '\0';
    size_t len = 0;

    if (!cmd_append_quoted_sv(command, BACKEND_COMMAND_MAX_SIZE, &len, tool_bin)) {
        return false;
    }
#ifdef _WIN32
    if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " %s >NUL 2>&1", check_flag)) {
        return false;
    }
#else
    if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " %s >/dev/null 2>&1", check_flag)) {
        return false;
    }
#endif

    const int status = run_command(command);
    char context_buf[128];
    snprintf(context_buf, sizeof(context_buf), "%s check", tool_name);
    if (!report_command_status(status, context_buf, command)) {
        fprintf(stderr, "Error: %s '" SV_format "' is not working or could not be executed.\n", tool_name, SV_v_args(tool_bin));
        return false;
    }
    return true;
}

bool backend_verify_tools(const CompilerArgs* restrict args) {
    if (args == NULL) {
        return false;
    }
    if (args->stop_after == STOP_STAGE_HIR ||
        args->stop_after == STOP_STAGE_MIR ||
        args->stop_after == STOP_STAGE_SSA) {
        return true;
    }
    if (args->stop_after == STOP_STAGE_NONE) {
        if (!verify_tool_command("C compiler", args->cc_bin, "--version")) {
            return false;
        }
    }
    if (!verify_tool_command("QBE", args->qbe_bin, "-h")) {
        return false;
    }
    return true;
}

static bool create_temp_obj_path(char* out_buf, size_t cap) {
#ifdef _WIN32
    char tmp_dir[MAX_PATH];
    const DWORD dir_len = GetTempPathA(MAX_PATH, tmp_dir);
    if (dir_len == 0 || dir_len >= MAX_PATH) {
        fprintf(stderr, "Failed to get temporary directory\n");
        return false;
    }
    char tmp_file[MAX_PATH];
    if (GetTempFileNameA(tmp_dir, "klp", 0, tmp_file) == 0) {
        fprintf(stderr, "Failed to create temporary file name\n");
        return false;
    }
    remove(tmp_file);
    const int written = snprintf(out_buf, cap, "%s.o", tmp_file);
    if (written < 0 || (size_t)written >= cap) {
        errno = ENAMETOOLONG;
        fprintf(stderr, "Temporary object path exceeds maximum length (%zu bytes)\n", cap - 1);
        return false;
    }
    return true;
#else
    const char* tmpdir = getenv("TMPDIR");
    if (tmpdir == NULL || tmpdir[0] == '\0') {
        tmpdir = "/tmp";
    }
    size_t tlen = strlen(tmpdir);
    while (tlen > 1 && tmpdir[tlen - 1] == '/') {
        tlen--;
    }
    const int written = snprintf(out_buf, cap, "%.*s/klep_base_XXXXXX.o", (int)tlen, tmpdir);
    if (written < 0 || (size_t)written >= cap) {
        errno = ENAMETOOLONG;
        fprintf(stderr, "Temporary object path exceeds maximum length (%zu bytes)\n", cap - 1);
        return false;
    }
    const int fd = mkstemps(out_buf, 2);
    if (fd == -1) {
        perror("mkstemps");
        return false;
    }
    close(fd);
    return true;
#endif
}

static bool compile_std_base(const CompilerArgs* restrict args, const char* base_c_path, const char* temp_obj_path) {
    char command[BACKEND_COMMAND_MAX_SIZE];
    command[0] = '\0';
    size_t len = 0;

    if (!cmd_append_quoted_sv(command, BACKEND_COMMAND_MAX_SIZE, &len, args->cc_bin)) {
        return false;
    }
    if (args->cc_args.len != 0) {
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " "SV_format, SV_v_args(args->cc_args))) {
            return false;
        }
    }
    if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -c \"%s\" -o \"%s\"", base_c_path, temp_obj_path)) {
        return false;
    }

    const int cmd_status = run_command(command);
    return report_command_status(cmd_status, "compile std/base.c", command);
}

static void cleanup_temp_base_obj(BackendHandle* restrict handle) {
    if (handle != NULL && handle->has_temp_base_obj) {
        if (handle->temp_base_obj[0] != '\0') {
            remove(handle->temp_base_obj);
        }
        handle->has_temp_base_obj = false;
        handle->temp_base_obj[0] = '\0';
    }
}

bool backend_open(BackendHandle* restrict out, const CompilerArgs* restrict args) {
    *out = (BackendHandle){0};

    char command[BACKEND_COMMAND_MAX_SIZE];
    command[0] = '\0';
    size_t len = 0;

    if (args->stop_after == STOP_STAGE_SSA) {
        if (!args->emit_ssa_provided) {
            out->file = stdout;
            return true;
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->emit_ssa_path))) {
            return false;
        }
        FILE* file = fopen(command, "w+");
        if (file == NULL) {
            const int saved_errno = errno;
            if (saved_errno != 0) {
                fprintf(stderr, "Backend fopen failed for '%s': %s\n", command, strerror(saved_errno));
            } else {
                fprintf(stderr, "Backend fopen failed for '%s'\n", command);
            }
            errno = saved_errno;
            return false;
        }
        out->file = file;
        return true;
    }

    if (args->stop_after == STOP_STAGE_ASM) {
        if (args->emit_ssa_provided) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->emit_ssa_path))) {
                return false;
            }
            FILE* file = fopen(command, "w+");
            if (file == NULL) {
                const int saved_errno = errno;
                if (saved_errno != 0) {
                    fprintf(stderr, "Backend fopen failed for '%s': %s\n", command, strerror(saved_errno));
                } else {
                    fprintf(stderr, "Backend fopen failed for '%s'\n", command);
                }
                errno = saved_errno;
                return false;
            }
            out->file = file;
            return true;
        }

        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->qbe_bin))) {
            return false;
        }
        if (args->qbe_target.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -t "SV_format" ", SV_v_args(args->qbe_target))) {
                return false;
            }
        }
        if (args->emit_asm_provided) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -o \""SV_format"\" ", SV_v_args(args->emit_asm_path))) {
                return false;
            }
        }
        out->file = open_pipe(command);
        if (out->file == NULL) {
            return false;
        }
        return true;
    }

    char base_c_path[1024];
    if (!resolve_std_file_path(args, "base.c", base_c_path, sizeof(base_c_path))) {
        return false;
    }
    if (!create_temp_obj_path(out->temp_base_obj, sizeof(out->temp_base_obj))) {
        return false;
    }
    out->has_temp_base_obj = true;

    if (!compile_std_base(args, base_c_path, out->temp_base_obj)) {
        cleanup_temp_base_obj(out);
        return false;
    }

    // pipe all
    if (!args->emit_ssa_provided && !args->emit_asm_provided) {

        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->qbe_bin))) {
            cleanup_temp_base_obj(out);
            return false;
        }
        if (args->qbe_target.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -t "SV_format" ", SV_v_args(args->qbe_target))) {
                cleanup_temp_base_obj(out);
                return false;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " | ")) {
            cleanup_temp_base_obj(out);
            return false;
        }
        if (!cmd_append_quoted_sv(command, BACKEND_COMMAND_MAX_SIZE, &len, args->cc_bin) ||
            !cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \"%s\" -x assembler ", out->temp_base_obj)) {
            cleanup_temp_base_obj(out);
            return false;
        }
        if (args->cc_args.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" ", SV_v_args(args->cc_args))) {
                cleanup_temp_base_obj(out);
                return false;
            }
        }
        if (args->output_provided) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, "-o \""SV_format"\" ", SV_v_args(args->output_filename))) {
                cleanup_temp_base_obj(out);
                return false;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " - ")) { // gcc pipe
            cleanup_temp_base_obj(out);
            return false;
        }
        out->file = open_pipe(command);
        if (out->file == NULL) {
            cleanup_temp_base_obj(out);
            return false;
        }
        return true;
    } else if (!args->emit_ssa_provided && args->emit_asm_provided) {
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->qbe_bin))) {
            cleanup_temp_base_obj(out);
            return false;
        }
        if (args->qbe_target.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -t "SV_format" ", SV_v_args(args->qbe_target))) {
                cleanup_temp_base_obj(out);
                return false;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -o \""SV_format"\" ", SV_v_args(args->emit_asm_path))) {
            cleanup_temp_base_obj(out);
            return false;
        }
        out->file = open_pipe(command);
        if (out->file == NULL) {
            cleanup_temp_base_obj(out);
            return false;
        }
        return true;
    } else if (args->emit_ssa_provided) {
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->emit_ssa_path))) {
            cleanup_temp_base_obj(out);
            return false;
        }
        FILE* file = fopen(command, "w+");
        if (file == NULL) {
            const int saved_errno = errno;
            if (saved_errno != 0) {
                fprintf(stderr, "Backend fopen failed for '%s': %s\n", command, strerror(saved_errno));
            } else {
                fprintf(stderr, "Backend fopen failed for '%s'\n", command);
            }
            errno = saved_errno;
            cleanup_temp_base_obj(out);
            return false;
        }
        out->file = file;
        return true;
    } else {
        UNREACHABLE()
    }
    UNREACHABLE()
}


bool backend_close(BackendHandle* restrict handle, const CompilerArgs* restrict args) {
    FILE* file = handle->file;
    bool ok = false;

    if (args->stop_after == STOP_STAGE_SSA) {
        if (args->emit_ssa_provided) {
            if (fclose(file) != 0) {
                perror("fclose");
                goto cleanup;
            }
        } else {
            if (fflush(file) != 0) {
                perror("fflush");
                goto cleanup;
            }
        }
        ok = true;
        goto cleanup;
    }

    if (args->emit_ssa_provided) {
        if (fclose(file) != 0) {
            perror("fclose");
            goto cleanup;
        }
    } else {
        const int pipe_status = close_pipe(file);
        if (!report_command_status(pipe_status, "pclose", NULL)) {
            goto cleanup;
        }
    }

    if (args->stop_after == STOP_STAGE_ASM) {
        if (args->emit_ssa_provided) {
            char command[BACKEND_COMMAND_MAX_SIZE];
            command[0] = '\0';
            size_t len = 0;

            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->qbe_bin))) {
                goto cleanup;
            }
            if (args->qbe_target.len != 0) {
                if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -t "SV_format" ", SV_v_args(args->qbe_target))) {
                    goto cleanup;
                }
            }
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \""SV_format"\" ", SV_v_args(args->emit_ssa_path))) {
                goto cleanup;
            }
            if (args->emit_asm_provided) {
                if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -o \""SV_format"\" ", SV_v_args(args->emit_asm_path))) {
                    goto cleanup;
                }
            }
            const int cmd_status = run_command(command);
            if (!report_command_status(cmd_status, "command", command)) {
                goto cleanup;
            }
        }
        ok = true;
        goto cleanup;
    }

    // run additional commands based on args
    // using run_command
    char command[BACKEND_COMMAND_MAX_SIZE];
    command[0] = '\0';
    size_t len = 0;

    // read ssa and pipe qbe to gcc
    if (args->emit_ssa_provided && !args->emit_asm_provided) {

        // qbe .... <input_file> | gcc ....
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->qbe_bin))) {
            goto cleanup;
        }
        if (args->qbe_target.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -t "SV_format" ", SV_v_args(args->qbe_target))) {
                goto cleanup;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \""SV_format"\" ", SV_v_args(args->emit_ssa_path))) {
            goto cleanup;
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " | ")) {
            goto cleanup;
        }
        if (!cmd_append_quoted_sv(command, BACKEND_COMMAND_MAX_SIZE, &len, args->cc_bin) ||
            !cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \"%s\" -x assembler ", handle->temp_base_obj)) {
            goto cleanup;
        }
        if (args->cc_args.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" ", SV_v_args(args->cc_args))) {
                goto cleanup;
            }
        }
        if (args->output_provided) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, "-o \""SV_format"\" ", SV_v_args(args->output_filename))) {
                goto cleanup;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " - ")) { // gcc pipe
            goto cleanup;
        }
        const int cmd_status = run_command(command);
        if (!report_command_status(cmd_status, "command", command)) {
            goto cleanup;
        }
    } else if (!args->emit_ssa_provided && args->emit_asm_provided) {
        // gcc <asm>

        if (!cmd_append_quoted_sv(command, BACKEND_COMMAND_MAX_SIZE, &len, args->cc_bin) ||
            !cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \"%s\" -x assembler ", handle->temp_base_obj)) {
            goto cleanup;
        }
        if (args->cc_args.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" ", SV_v_args(args->cc_args))) {
                goto cleanup;
            }
        }
        if (args->output_provided) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, "-o \""SV_format"\" ", SV_v_args(args->output_filename))) {
                goto cleanup;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \""SV_format"\" ", SV_v_args(args->emit_asm_path))) {
            goto cleanup;
        }
        const int cmd_status = run_command(command);
        if (!report_command_status(cmd_status, "command", command)) {
            goto cleanup;
        }
    } else if (args->emit_ssa_provided && args->emit_asm_provided) {
        // 1. run qbe
        // 2. run gcc
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->qbe_bin))) {
            goto cleanup;
        }
        if (args->qbe_target.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -t "SV_format" ", SV_v_args(args->qbe_target))) {
                goto cleanup;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \""SV_format"\" ", SV_v_args(args->emit_ssa_path))) {
            goto cleanup;
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -o \""SV_format"\" ", SV_v_args(args->emit_asm_path))) {
            goto cleanup;
        }

        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " && ")) {
            goto cleanup;
        }

        if (!cmd_append_quoted_sv(command, BACKEND_COMMAND_MAX_SIZE, &len, args->cc_bin) ||
            !cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \"%s\" -x assembler ", handle->temp_base_obj)) {
            goto cleanup;
        }
        if (args->cc_args.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" ", SV_v_args(args->cc_args))) {
                goto cleanup;
            }
        }
        if (args->output_provided) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, "-o \""SV_format"\" ", SV_v_args(args->output_filename))) {
                goto cleanup;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \""SV_format"\" ", SV_v_args(args->emit_asm_path))) {
            goto cleanup;
        }
        const int cmd_status = run_command(command);
        if (!report_command_status(cmd_status, "command", command)) {
            goto cleanup;
        }
    } else if (!args->emit_ssa_provided && !args->emit_asm_provided) {
        // do nothing
    } else {
        UNREACHABLE()
    }
    ok = true;

cleanup:
    cleanup_temp_base_obj(handle);
    return ok;
}



