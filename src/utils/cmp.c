#include "cmp.h"


bool cmp__module_spanned_identifiers(const ModuleSpannedIdentifier* restrict m1, const ModuleSpannedIdentifier* restrict m2) {
    return m1->module_id == m2->module_id && m1->identifier == m2->identifier;
}

bool cmp__module_spanned_identifier_vs(const ModuleSpannedIdentifier* restrict m1, const Identifier* restrict identifier, const ModulePathId* restrict mp2) {
    return m1->module_id == *mp2 && m1->identifier == *identifier;
}
