#include "backend.h"

#include <errno.h>
#include <stdarg.h>
#include <string.h>
#ifndef _WIN32
#include <sys/wait.h>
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
        if (saved_errno != 0) {
            fprintf(stderr, "Backend popen failed for '%s': %s\n", command, strerror(saved_errno));
        } else {
            fprintf(stderr, "Backend popen failed for '%s'\n", command);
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

FILE* backend_open(const CompilerArgs* restrict args) {
    char command[BACKEND_COMMAND_MAX_SIZE];
    command[0] = '\0';
    size_t len = 0;

    // pipe all
    if (!args->emit_ssa_provided && !args->emit_asm_provided) {

        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->qbe_bin))) {
            return NULL;
        }
        if (args->qbe_target.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -t "SV_format" ", SV_v_args(args->qbe_target))) {
                return NULL;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " | ")) {
            return NULL;
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" -x assembler ", SV_v_args(args->cc_bin))) {
            return NULL;
        }
        if (args->cc_args.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" ", SV_v_args(args->cc_args))) {
                return NULL;
            }
        }
        if (args->output_provided) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, "-o \""SV_format"\" ", SV_v_args(args->output_filename))) {
                return NULL;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " - ")) { // gcc pipe
            return NULL;
        }
        return open_pipe(command);
    } else if (!args->emit_ssa_provided && args->emit_asm_provided) {
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->qbe_bin))) {
            return NULL;
        }
        if (args->qbe_target.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -t "SV_format" ", SV_v_args(args->qbe_target))) {
                return NULL;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -o \""SV_format"\" ", SV_v_args(args->emit_asm_path))) {
            return NULL;
        }
        return open_pipe(command);
    } else if (args->emit_ssa_provided) {
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->emit_ssa_path))) {
            return NULL;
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
            return NULL;
        }
        return file;
    } else {
        UNREACHABLE()
    }
    UNREACHABLE()
}


bool backend_close(FILE* file, const CompilerArgs* restrict args) {
    if (args->emit_ssa_provided) {
        if (fclose(file) != 0) {
            perror("fclose");
            return false;
        }
    } else {
        const int pipe_status = close_pipe(file);
        if (!report_command_status(pipe_status, "pclose", NULL)) {
            return false;
        }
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
            return false;
        }
        if (args->qbe_target.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -t "SV_format" ", SV_v_args(args->qbe_target))) {
                return false;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \""SV_format"\" ", SV_v_args(args->emit_ssa_path))) {
            return false;
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " | ")) {
            return false;
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" -x assembler ", SV_v_args(args->cc_bin))) {
            return false;
        }
        if (args->cc_args.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" ", SV_v_args(args->cc_args))) {
                return false;
            }
        }
        if (args->output_provided) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, "-o \""SV_format"\" ", SV_v_args(args->output_filename))) {
                return false;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " - ")) { // gcc pipe
            return false;
        }
        const int cmd_status = run_command(command);
        if (!report_command_status(cmd_status, "command", command)) {
            return false;
        }
    } else if (!args->emit_ssa_provided && args->emit_asm_provided) {
        // gcc <asm>

        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" -x assembler ", SV_v_args(args->cc_bin))) {
            return false;
        }
        if (args->cc_args.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" ", SV_v_args(args->cc_args))) {
                return false;
            }
        }
        if (args->output_provided) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, "-o \""SV_format"\" ", SV_v_args(args->output_filename))) {
                return false;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \""SV_format"\" ", SV_v_args(args->emit_asm_path))) {
            return false;
        }
        const int cmd_status = run_command(command);
        if (!report_command_status(cmd_status, "command", command)) {
            return false;
        }
    } else if (args->emit_ssa_provided && args->emit_asm_provided) {
        // 1. run qbe
        // 2. run gcc
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format, SV_v_args(args->qbe_bin))) {
            return false;
        }
        if (args->qbe_target.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -t "SV_format" ", SV_v_args(args->qbe_target))) {
                return false;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \""SV_format"\" ", SV_v_args(args->emit_ssa_path))) {
            return false;
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " -o \""SV_format"\" ", SV_v_args(args->emit_asm_path))) {
            return false;
        }

        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " && ")) {
            return false;
        }

        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" -x assembler ", SV_v_args(args->cc_bin))) {
            return false;
        }
        if (args->cc_args.len != 0) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, SV_format" ", SV_v_args(args->cc_args))) {
                return false;
            }
        }
        if (args->output_provided) {
            if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, "-o \""SV_format"\" ", SV_v_args(args->output_filename))) {
                return false;
            }
        }
        if (!cmd_append(command, BACKEND_COMMAND_MAX_SIZE, &len, " \""SV_format"\" ", SV_v_args(args->emit_asm_path))) {
            return false;
        }
        const int cmd_status = run_command(command);
        if (!report_command_status(cmd_status, "command", command)) {
            return false;
        }
    } else if (!args->emit_ssa_provided && !args->emit_asm_provided) {
        // do nothing
    } else {
        UNREACHABLE()
    }
    return true;
}



