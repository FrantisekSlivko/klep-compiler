#include "tomlc17.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct KlepTomlDoc {
  toml_result_t res;
} KlepTomlDoc;

typedef struct KlepTomlDatum {
  toml_datum_t datum;
} KlepTomlDatum;

static uint64_t doc_to_handle(KlepTomlDoc *doc) {
  return (uint64_t)(uintptr_t)doc;
}

static KlepTomlDoc *handle_to_doc(uint64_t h) {
  return (KlepTomlDoc *)(uintptr_t)h;
}

static uint64_t datum_to_handle(KlepTomlDatum *d) {
  return (uint64_t)(uintptr_t)d;
}

static KlepTomlDatum *handle_to_datum(uint64_t h) {
  return (KlepTomlDatum *)(uintptr_t)h;
}

static char *dup_cstr(const char *src, size_t len, uint32_t *out_len) {
  if (out_len) {
    *out_len = (uint32_t)len;
  }
  char *buf = (char *)malloc(len + 1);
  if (!buf) {
    if (out_len) {
      *out_len = 0;
    }
    return NULL;
  }
  if (len > 0 && src) {
    memcpy(buf, src, len);
  }
  buf[len] = '\0';
  return buf;
}

static char *to_cstr_temp(const char *src, uint32_t len, char *stack_buf,
                          size_t stack_cap, bool *heap_alloc) {
  if (len < stack_cap) {
    *heap_alloc = false;
    if (len > 0 && src) {
      memcpy(stack_buf, src, len);
    }
    stack_buf[len] = '\0';
    return stack_buf;
  }
  *heap_alloc = true;
  char *buf = (char *)malloc((size_t)len + 1);
  if (!buf) {
    return NULL;
  }
  if (len > 0 && src) {
    memcpy(buf, src, len);
  }
  buf[len] = '\0';
  return buf;
}

static uint64_t alloc_unknown_datum(void) {
  KlepTomlDatum *d = (KlepTomlDatum *)malloc(sizeof(KlepTomlDatum));
  if (!d) {
    return 0;
  }
  memset(&d->datum, 0, sizeof(d->datum));
  d->datum.type = TOML_UNKNOWN;
  return datum_to_handle(d);
}

uint64_t __klep_toml_parse(const char *src, uint32_t len) {
  KlepTomlDoc *doc = (KlepTomlDoc *)malloc(sizeof(KlepTomlDoc));
  if (!doc) {
    return 0;
  }
  doc->res = toml_parse(src ? src : "", (int)len);
  return doc_to_handle(doc);
}

uint64_t __klep_toml_parse_file(const char *path, uint32_t len) {
  KlepTomlDoc *doc = (KlepTomlDoc *)malloc(sizeof(KlepTomlDoc));
  if (!doc) {
    return 0;
  }
  char stack_buf[1024];
  bool heap_alloc = false;
  char *c_path =
      to_cstr_temp(path, len, stack_buf, sizeof(stack_buf), &heap_alloc);
  if (!c_path) {
    memset(&doc->res, 0, sizeof(doc->res));
    doc->res.ok = false;
    snprintf(doc->res.errmsg, sizeof(doc->res.errmsg), "out of memory");
    return doc_to_handle(doc);
  }
  doc->res = toml_parse_file_ex(c_path);
  if (heap_alloc) {
    free(c_path);
  }
  return doc_to_handle(doc);
}

void __klep_toml_free(uint64_t doc_handle) {
  KlepTomlDoc *doc = handle_to_doc(doc_handle);
  if (!doc) {
    return;
  }
  toml_free(doc->res);
  free(doc);
}

bool __klep_toml_ok(uint64_t doc_handle) {
  const KlepTomlDoc *doc = handle_to_doc(doc_handle);
  return doc != NULL && doc->res.ok;
}

char *__klep_toml_errmsg(uint64_t doc_handle, uint32_t *out_len) {
  const KlepTomlDoc *doc = handle_to_doc(doc_handle);
  if (!doc || doc->res.ok) {
    return dup_cstr("", 0, out_len);
  }
  size_t len = strlen(doc->res.errmsg);
  return dup_cstr(doc->res.errmsg, len, out_len);
}

uint64_t __klep_toml_root(uint64_t doc_handle) {
  const KlepTomlDoc *doc = handle_to_doc(doc_handle);
  if (!doc || !doc->res.ok) {
    return alloc_unknown_datum();
  }
  KlepTomlDatum *d = (KlepTomlDatum *)malloc(sizeof(KlepTomlDatum));
  if (!d) {
    return 0;
  }
  d->datum = doc->res.toptab;
  return datum_to_handle(d);
}

uint64_t __klep_toml_get(uint64_t tab_handle, const char *key, uint32_t len) {
  const KlepTomlDatum *tab = handle_to_datum(tab_handle);
  if (!tab || tab->datum.type != TOML_TABLE || !key) {
    return alloc_unknown_datum();
  }
  char stack_buf[512];
  bool heap_alloc = false;
  char *c_key =
      to_cstr_temp(key, len, stack_buf, sizeof(stack_buf), &heap_alloc);
  if (!c_key) {
    return alloc_unknown_datum();
  }
  KlepTomlDatum *d = (KlepTomlDatum *)malloc(sizeof(KlepTomlDatum));
  if (!d) {
    if (heap_alloc) {
      free(c_key);
    }
    return 0;
  }
  d->datum = toml_get(tab->datum, c_key);
  if (heap_alloc) {
    free(c_key);
  }
  return datum_to_handle(d);
}

uint64_t __klep_toml_seek(uint64_t tab_handle, const char *path, uint32_t len) {
  const KlepTomlDatum *tab = handle_to_datum(tab_handle);
  if (!tab || tab->datum.type != TOML_TABLE || !path) {
    return alloc_unknown_datum();
  }
  char stack_buf[512];
  bool heap_alloc = false;
  char *c_path =
      to_cstr_temp(path, len, stack_buf, sizeof(stack_buf), &heap_alloc);
  if (!c_path) {
    return alloc_unknown_datum();
  }
  KlepTomlDatum *d = (KlepTomlDatum *)malloc(sizeof(KlepTomlDatum));
  if (!d) {
    if (heap_alloc) {
      free(c_path);
    }
    return 0;
  }
  d->datum = toml_seek(tab->datum, c_path);
  if (heap_alloc) {
    free(c_path);
  }
  return datum_to_handle(d);
}

void __klep_toml_datum_free(uint64_t d_handle) {
  free(handle_to_datum(d_handle));
}

int32_t __klep_toml_type(uint64_t d_handle) {
  const KlepTomlDatum *d = handle_to_datum(d_handle);
  if (!d) {
    return (int32_t)TOML_UNKNOWN;
  }
  return (int32_t)d->datum.type;
}

char *__klep_toml_as_str(uint64_t d_handle, uint32_t *out_len) {
  const KlepTomlDatum *d = handle_to_datum(d_handle);
  if (!d || d->datum.type != TOML_STRING) {
    return dup_cstr("", 0, out_len);
  }
  return dup_cstr(d->datum.u.str.ptr, (size_t)d->datum.u.str.len, out_len);
}

int64_t __klep_toml_as_int(uint64_t d_handle) {
  const KlepTomlDatum *d = handle_to_datum(d_handle);
  if (!d || d->datum.type != TOML_INT64) {
    return 0;
  }
  return d->datum.u.int64;
}

double __klep_toml_as_fp(uint64_t d_handle) {
  const KlepTomlDatum *d = handle_to_datum(d_handle);
  if (!d || d->datum.type != TOML_FP64) {
    return 0.0;
  }
  return d->datum.u.fp64;
}

bool __klep_toml_as_bool(uint64_t d_handle) {
  const KlepTomlDatum *d = handle_to_datum(d_handle);
  if (!d || d->datum.type != TOML_BOOLEAN) {
    return false;
  }
  return d->datum.u.boolean;
}

int32_t __klep_toml_arr_len(uint64_t d_handle) {
  const KlepTomlDatum *d = handle_to_datum(d_handle);
  if (!d || d->datum.type != TOML_ARRAY) {
    return 0;
  }
  return d->datum.u.arr.size;
}

uint64_t __klep_toml_arr_get(uint64_t d_handle, int32_t idx) {
  const KlepTomlDatum *d = handle_to_datum(d_handle);
  if (!d || d->datum.type != TOML_ARRAY || idx < 0 || idx >= d->datum.u.arr.size) {
    return alloc_unknown_datum();
  }
  KlepTomlDatum *out = (KlepTomlDatum *)malloc(sizeof(KlepTomlDatum));
  if (!out) {
    return 0;
  }
  out->datum = d->datum.u.arr.elem[idx];
  return datum_to_handle(out);
}

int32_t __klep_toml_tab_len(uint64_t d_handle) {
  const KlepTomlDatum *d = handle_to_datum(d_handle);
  if (!d || d->datum.type != TOML_TABLE) {
    return 0;
  }
  return d->datum.u.tab.size;
}

char *__klep_toml_tab_key(uint64_t d_handle, int32_t idx, uint32_t *out_len) {
  const KlepTomlDatum *d = handle_to_datum(d_handle);
  if (!d || d->datum.type != TOML_TABLE || idx < 0 || idx >= d->datum.u.tab.size) {
    return dup_cstr("", 0, out_len);
  }
  return dup_cstr(d->datum.u.tab.key[idx], (size_t)d->datum.u.tab.len[idx],
                  out_len);
}

uint64_t __klep_toml_tab_val(uint64_t d_handle, int32_t idx) {
  const KlepTomlDatum *d = handle_to_datum(d_handle);
  if (!d || d->datum.type != TOML_TABLE || idx < 0 || idx >= d->datum.u.tab.size) {
    return alloc_unknown_datum();
  }
  KlepTomlDatum *out = (KlepTomlDatum *)malloc(sizeof(KlepTomlDatum));
  if (!out) {
    return 0;
  }
  out->datum = d->datum.u.tab.value[idx];
  return datum_to_handle(out);
}
