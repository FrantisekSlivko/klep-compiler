#ifndef KLEPCOMPILER_DEV_H
#define KLEPCOMPILER_DEV_H

#define TO_STRING_HELPER(x) #x
#define TO_STRING(x) TO_STRING_HELPER(x)

#define LINE_STR TO_STRING(__LINE__)

// #define __LINE_STR__ STR(__LINE__)

#define UNIMPLEMENTED(...) do {                                                      \
    fprintf(stderr, __FILE__ ":" LINE_STR ": UNIMPLEMENTED:");                       \
    __VA_OPT__(fprintf(stderr, " "); fprintf(stderr, __VA_ARGS__);)                  \
    fprintf(stderr, "\n");                                                           \
    exit(2);                                                                         \
} while (0);


#define INTERNAL_ERROR(...) do {                                                     \
    fprintf(stderr, "[INTERNAL at " __FILE__ ":" LINE_STR ": ]");                    \
    __VA_OPT__(fprintf(stderr, " "); fprintf(stderr, __VA_ARGS__);)                  \
    fprintf(stderr, "\n");                                                           \
    exit(3);                                                                         \
} while (0);

#define UNREACHABLE(...) do {                                                        \
    fprintf(stderr, "[UNREACHABLE at " __FILE__ ":" LINE_STR ": ]");                 \
    __VA_OPT__(fprintf(stderr, " "); fprintf(stderr, __VA_ARGS__);)                  \
    fprintf(stderr, "\n");                                                           \
    exit(3);                                                                         \
} while (0);

#define WARN(...) do {                                                               \
    printf("[" C_YELLOW "WARNING" C_RESET "]");                                      \
    __VA_OPT__(printf(" "); printf(__VA_ARGS__);)                                    \
    printf("\n");                                                                    \
} while (0);

#endif //KLEPCOMPILER_DEV_H
