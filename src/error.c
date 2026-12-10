#include "error.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "utils/color.h"

typedef struct {
    size_t line_start;
    size_t line_len;
    size_t line_num;
    size_t inline_start;
} TokenLocation;

static void print_diagnostic(
    const SV* restrict filename,
    const size_t line_num,
    const size_t char_num,
    const char* color,
    const char* label,
    const SV* message,
    const SV* code_line,
    const size_t ptr_start,
    const size_t ptr_len
) {
    fprintf(stderr, "\n");

    fprintf(stderr, C_BLUE SV_format ":%zu:%zu:" C_RESET " %s%s:" C_RESET " " SV_format "\n",
            SV_p_args(filename), line_num, char_num, color, label, SV_p_args(message));

    fprintf(stderr, "  ");
    size_t col = 0;
    for (size_t i = 0; i < code_line->len; i++) {
        const unsigned char c = (unsigned char)code_line->start[i];
        if (c == '\t') {
            const size_t spaces = 4 - (col % 4);
            for (size_t s = 0; s < spaces; s++) {
                putc(' ', stderr);
            }
            col += spaces;
        } else {
            putc(c, stderr);
            if ((c & 0xC0) != 0x80) {
                col++;
            }
        }
    }
    putc('\n', stderr);

    fprintf(stderr, "  ");
    size_t ptr_col = 0;
    const size_t prefix_bytes = ptr_start < code_line->len ? ptr_start : code_line->len;
    for (size_t i = 0; i < prefix_bytes; i++) {
        const unsigned char c = (unsigned char)code_line->start[i];
        if (c == '\t') {
            const size_t spaces = 4 - (ptr_col % 4);
            for (size_t s = 0; s < spaces; s++) {
                putc(' ', stderr);
            }
            ptr_col += spaces;
        } else if ((c & 0xC0) != 0x80) {
            putc(' ', stderr);
            ptr_col++;
        }
    }
    for (size_t i = prefix_bytes; i < ptr_start; i++) {
        putc(' ', stderr);
        ptr_col++;
    }

    const size_t caret_end = ptr_start + ptr_len;
    const size_t code_end = caret_end < code_line->len ? caret_end : code_line->len;
    size_t carets = 0;
    for (size_t i = ptr_start; i < code_end; i++) {
        const unsigned char c = (unsigned char)code_line->start[i];
        if (c == '\t') {
            const size_t spaces = 4 - (ptr_col % 4);
            carets += spaces;
            ptr_col += spaces;
        } else if ((c & 0xC0) != 0x80) {
            carets++;
            ptr_col++;
        }
    }
    if (caret_end > code_line->len) {
        const size_t extra_start = ptr_start > code_line->len ? ptr_start : code_line->len;
        carets += caret_end - extra_start;
    }
    if (carets == 0 && ptr_len > 0) {
        carets = 1;
    }
    for (size_t n = 0; n < carets; n++) {
        putc('^', stderr);
    }
    putc('\n', stderr);
}

TokenLocation locate_token(const SV* source, const SV* token) {
    size_t line_num = 0;
    const char* r_line_start = source->start;
    size_t char_num = 0;

    size_t i = 0;
    for (; i < source->len; i++) {
        if (source->start[i] != '\n' && r_line_start == 0) {
            r_line_start = &source->start[i];
        }

        if (&source->start[i] == token->start) {
            break;
        }

        if (source->start[i] != '\n') {
            char_num++;
        } else {
            char_num = 0;
            line_num++;
            r_line_start = 0;
        }

    }

    size_t char_num_end = char_num;
    for (; i < source->len && source->start[i] != '\n'; i++) char_num_end++;

    return (TokenLocation) {
        .line_start = r_line_start ? (size_t)(r_line_start - source->start) : i,
        .line_len =  char_num_end,
        .line_num = line_num,
        .inline_start = char_num
    };
}

void syntax_error(const SV* source, const SV* restrict source_filename, const SV* token, const SV* message) {
    const TokenLocation tl = locate_token(source, token);

    const SV line = SV_from_str_len(source->start + tl.line_start, tl.line_len);
    print_diagnostic(source_filename, tl.line_num+1, tl.inline_start+1, C_RED, "error", message, &line, tl.inline_start, token->len);
}

void type_error(const SV* source, const SV* restrict source_filename, const SV* token, const SV* message) {
    const TokenLocation tl = locate_token(source, token);

    const SV line = SV_from_str_len(source->start + tl.line_start, tl.line_len);
    print_diagnostic(source_filename, tl.line_num+1, tl.inline_start+1, C_RED, "type error", message, &line, tl.inline_start, token->len);
}

void expected_token_error(const SV* source, const SV* restrict source_filename, const SV* last_token, const char* restrict expected) {

    const TokenLocation tl = locate_token(source, last_token);

    const SV line = SV_from_str_len(source->start + tl.line_start, tl.line_len);

    char* raw_message = calloc(1, 100);
    snprintf(raw_message, 100, "expected '%s'", expected);

    const SV message = SV_from_str(raw_message);

    print_diagnostic(source_filename, tl.line_num+1, tl.inline_start+last_token->len+1, C_RED, "error", &message, &line, tl.inline_start + last_token->len, 1);

    free(raw_message);
}

void hint_standalone(const SV* message) {
    fprintf(stderr, ""C_CYAN"hint:"C_RESET" "SV_format"\n", SV_p_args(message));
}

void note_standalone(const SV* message) {
    fprintf(stderr, ""C_CYAN"note:"C_RESET" "SV_format"\n", SV_p_args(message));
}

void hint_on_code(const SV* source, const SV* restrict source_filename, const SV* token, const SV* message) {
    const TokenLocation tl = locate_token(source, token);

    const SV line = SV_from_str_len(source->start + tl.line_start, tl.line_len);
    print_diagnostic(source_filename, tl.line_num+1, tl.inline_start+1, C_CYAN, "hint", message, &line, tl.inline_start, token->len);
}

void warn_on_code(const SV* source, const SV* restrict source_filename, const SV* token, const SV* message) {
    const TokenLocation tl = locate_token(source, token);

    const SV line = SV_from_str_len(source->start + tl.line_start, tl.line_len);
    print_diagnostic(source_filename, tl.line_num+1, tl.inline_start+1, C_YELLOW, "warn", message, &line, tl.inline_start, token->len);
}

SV format_source_location(const SV* source, const SV* restrict source_filename, const SV* token) {
    const TokenLocation tl = locate_token(source, token);
    const size_t line = tl.line_num + 1;
    const size_t col = tl.inline_start + 1;
    const int needed = snprintf(NULL, 0, SV_format ":%zu:%zu", SV_p_args(source_filename), line, col);
    if (needed < 0) {
        return (SV){ .start = "", .len = 0 };
    }
    char* buf = malloc((size_t)needed + 1);
    snprintf(buf, (size_t)needed + 1, SV_format ":%zu:%zu", SV_p_args(source_filename), line, col);
    return SV_from_str_len(buf, (size_t)needed);
}
