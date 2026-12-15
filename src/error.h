#ifndef KLEPCOMPILER_ERROR_H
#define KLEPCOMPILER_ERROR_H
#include "string_view.h"

void syntax_error(const SV* source, const SV* restrict source_filename, const SV* token, const SV* message);
void type_error(const SV* source, const SV* restrict source_filename, const SV* token, const SV* message);
void ownership_error(const SV* source, const SV* restrict source_filename, const SV* token, const SV* message);
void borrow_error(const SV* source, const SV* restrict source_filename, const SV* token, const SV* message);

void expected_token_error(const SV* source, const SV* restrict source_filename, const SV* last_token, const char* expected);

void hint_standalone(const SV* message);
void note_standalone(const SV* message);

void hint_on_code(const SV* source, const SV* restrict source_filename, const SV* token, const SV* message);

void warn_on_code(const SV* source, const SV* restrict source_filename, const SV* token, const SV* message);

SV format_source_location(const SV* source, const SV* restrict source_filename, const SV* token);

#endif //KLEPCOMPILER_ERROR_H
