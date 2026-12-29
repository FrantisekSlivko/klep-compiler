
#ifndef KLEPCOMPILER_PATH_CANONICALIZATION_H
#define KLEPCOMPILER_PATH_CANONICALIZATION_H

#include <stdlib.h>
#include <string.h>

#include "string_view.h"

char* path_canonicalize(const char* path);
SV path_relative_to_base(SV canonical_path, SV canonical_base_dir);
bool path_equal(SV a, SV b);
bool path_is_under(SV path, SV dir);

#endif //KLEPCOMPILER_PATH_CANONICALIZATION_H
