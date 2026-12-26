#ifndef KLEPCOMPILER_CMP_H
#define KLEPCOMPILER_CMP_H
#include "ir_defs.h"

bool cmp__module_spanned_identifiers(const ModuleSpannedIdentifier* restrict m1, const ModuleSpannedIdentifier* restrict m2);
bool cmp__module_spanned_identifier_vs(const ModuleSpannedIdentifier* restrict m1, const Identifier* restrict identifier, const ModulePathId* restrict mp2);

#endif //KLEPCOMPILER_CMP_H
