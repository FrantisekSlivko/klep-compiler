#ifndef KLEPCOMPILER_TOKENIZER_H
#define KLEPCOMPILER_TOKENIZER_H
#include <stdbool.h>

#include "source_info.h"
#include "string_view.h"

bool is_operator(char c);
SVList p_tokenize(SourceInfo source_info);


#endif //KLEPCOMPILER_TOKENIZER_H
