#include "compiler.h"

#include <inttypes.h>

#include "args.h"
#include "error.h"
#include "ir.h"
#include "khash.h"
#include "backend.h"
#include "builtins/builtins.h"
#include "sv_u64_map.h"
#include "tokenizer.h"
#include "typecompletion.h"
#include "cffi/wrapper_creator.h"
#include "overloading/resolve.h"
#include "passes/mir_process.h"
#include "passes/parser/parser.h"
#include "passes/qbe/mir_to_qbe.h"
#include "passes/raii_borrow_check/raii_borrow_check.h"
#include "typeresolve/type_resolve.h"
#include "utils/color.h"
#include "utils/path_canonicalization.h"


static SV canonicalize_path_or_die(const char* raw_path) {
    const char* resolved = path_canonicalize(raw_path);
    if (resolved == NULL) {
        fprintf(stderr, "Failed to canonicalize path: '%s'\n", raw_path);
        perror("path_canonicalize");
        exit(1);
    }
    return SV_from_str(resolved);
}
static SV get_parent_dir(const SV file_path) {
    for (size_t i = file_path.len; i > 0; i--) {
        const char c = file_path.start[i - 1];
        if (c == '/' || c == '\\') {
            if (i == 1) {
                return (SV){ .start = file_path.start, .len = 1 };
            }
            return (SV){ .start = file_path.start, .len = i - 1 };
        }
    }
    return SV_from_str_len(".", 1);
}
static SV resolve_and_canonicalize_import_path(
    const CompilerArgs* restrict compiler_args,
    const SourceInfo* restrict importing_source_info,
    const SV importing_canon_path,
    const IR_import* restrict import_stmt,
    bool* restrict out_is_std,
    SV* restrict out_std_display_path
) {
    *out_is_std = false;
    *out_std_display_path = (SV){0};
    const SpannedIdentifier_LIST segs = import_stmt->module_path;
    if (segs.len == 0) {
        fprintf(stderr, "Invalid empty import module_path\n");
        exit(1);
    }
    const size_t ext_len = sizeof(".klep") - 1;
    if (SV_pv_cmp_eq(&segs.array[0].span.sv, "std", 3)) {
        // display_path: "std/std.klep" or "std/std/<seg_1>/.../<seg_n>.klep"
        // rel_path (display_path + 4): "std.klep" or "std/<seg_1>/.../<seg_n>.klep"
        size_t display_len = (sizeof("std/std") - 1) + ext_len;
        for (size_t i = 1; i < segs.len; i++) {
            display_len += 1 + segs.array[i].span.sv.len;
        }
        char* display_path = malloc(display_len + 1);
        if (display_path == NULL) {
            perror("malloc");
            exit(1);
        }
        size_t pos = 0;
        memcpy(display_path + pos, "std/std", sizeof("std/std") - 1);
        pos += sizeof("std/std") - 1;
        for (size_t i = 1; i < segs.len; i++) {
            display_path[pos++] = '/';
            const SV seg_sv = segs.array[i].span.sv;
            memcpy(display_path + pos, seg_sv.start, seg_sv.len);
            pos += seg_sv.len;
        }
        memcpy(display_path + pos, ".klep", ext_len);
        pos += ext_len;
        display_path[pos] = '\0';

        const char* rel_path = display_path + (sizeof("std/") - 1);
        char std_path_buf[1024];
        const char* resolved = NULL;
        if (try_resolve_std_file_path(compiler_args, rel_path, std_path_buf, sizeof(std_path_buf))) {
            resolved = path_canonicalize(std_path_buf);
        }
        if (resolved == NULL) {
            const size_t msg_cap = display_len + 64;
            char* msg_buf = malloc(msg_cap);
            if (msg_buf == NULL) {
                perror("malloc");
                free(display_path);
                exit(1);
            }
            const int msg_len = snprintf(msg_buf, msg_cap, "failed to resolve import path '%s'", rel_path);
            const SV msg_sv = SV_from_str_len(msg_buf, msg_len > 0 ? (size_t)msg_len : 0);
            syntax_error(&importing_source_info->source, &importing_source_info->source_filename, &import_stmt->span.sv, &msg_sv);
            free(msg_buf);
            free(display_path);
            exit(1);
        }
        *out_is_std = true;
        *out_std_display_path = SV_from_str_len(display_path, display_len);
        return SV_from_str(resolved);
    }

    const SV lib_name = segs.array[0].span.sv;
    const LibVisibility* matched_vis = NULL;
    for (size_t i = 0; i < compiler_args->lib_visibilities.len; i++) {
        const LibVisibility* vis = &compiler_args->lib_visibilities.array[i];
        if (SV_pp_cmp_eq(&vis->name, &lib_name) && path_is_under(importing_canon_path, vis->importer_dir)) {
            matched_vis = vis;
            break;
        }
    }

    if (matched_vis != NULL) {
        const LibSource* matched_src = NULL;
        for (size_t i = 0; i < compiler_args->lib_sources.len; i++) {
            const LibSource* src = &compiler_args->lib_sources.array[i];
            if (SV_pp_cmp_eq(&src->name, &matched_vis->name) && SV_pp_cmp_eq(&src->version, &matched_vis->version)) {
                matched_src = src;
                break;
            }
        }
        if (matched_src == NULL) {
            fprintf(
                stderr,
                "Internal error: missing --lib-source for '" SV_format "@" SV_format "'\n",
                SV_v_args(matched_vis->name), SV_v_args(matched_vis->version)
            );
            exit(1);
        }

        const SV src_dir = matched_src->source_dir;
        size_t total_len = src_dir.len;
        if (segs.len == 1) {
            total_len += 1 + (sizeof("lib") - 1);
        } else {
            for (size_t i = 1; i < segs.len; i++) {
                total_len += 1 + segs.array[i].span.sv.len;
            }
        }
        total_len += ext_len;
        char* raw_path = malloc(total_len + 1);
        if (raw_path == NULL) {
            perror("malloc");
            exit(1);
        }
        size_t pos = 0;
        memcpy(raw_path + pos, src_dir.start, src_dir.len);
        pos += src_dir.len;
        if (segs.len == 1) {
            if (pos == 0 || (raw_path[pos - 1] != '/' && raw_path[pos - 1] != '\\')) {
                raw_path[pos++] = '/';
            }
            memcpy(raw_path + pos, "lib", sizeof("lib") - 1);
            pos += sizeof("lib") - 1;
        } else {
            for (size_t i = 1; i < segs.len; i++) {
                if (pos == 0 || (raw_path[pos - 1] != '/' && raw_path[pos - 1] != '\\')) {
                    raw_path[pos++] = '/';
                }
                const SV seg_sv = segs.array[i].span.sv;
                memcpy(raw_path + pos, seg_sv.start, seg_sv.len);
                pos += seg_sv.len;
            }
        }
        memcpy(raw_path + pos, ".klep", ext_len);
        pos += ext_len;
        raw_path[pos] = '\0';

        const char* resolved = path_canonicalize(raw_path);
        if (resolved == NULL) {
            const size_t msg_cap = total_len + 64;
            char* msg_buf = malloc(msg_cap);
            if (msg_buf == NULL) {
                perror("malloc");
                free(raw_path);
                exit(1);
            }
            const int msg_len = snprintf(msg_buf, msg_cap, "failed to resolve import path '%s'", raw_path);
            const SV msg_sv = SV_from_str_len(msg_buf, msg_len > 0 ? (size_t)msg_len : 0);
            syntax_error(&importing_source_info->source, &importing_source_info->source_filename, &import_stmt->span.sv, &msg_sv);
            free(msg_buf);
            free(raw_path);
            exit(1);
        }
        free(raw_path);
        return SV_from_str(resolved);
    }

    const SV parent_dir = get_parent_dir(importing_source_info->source_filename);
    // "<parent_dir>/<seg_0>/<seg_1>...<seg_n>.klep\0"
    size_t total_len = parent_dir.len;
    for (size_t i = 0; i < segs.len; i++) {
        total_len += 1 + segs.array[i].span.sv.len; // '/' + segment
    }
    total_len += ext_len;
    char* raw_path = malloc(total_len + 1);
    if (raw_path == NULL) {
        perror("malloc");
        exit(1);
    }
    size_t pos = 0;
    memcpy(raw_path + pos, parent_dir.start, parent_dir.len);
    pos += parent_dir.len;
    for (size_t i = 0; i < segs.len; i++) {
        if (pos == 0 || (raw_path[pos - 1] != '/' && raw_path[pos - 1] != '\\')) {
            raw_path[pos++] = '/';
        }
        const SV seg_sv = segs.array[i].span.sv;
        memcpy(raw_path + pos, seg_sv.start, seg_sv.len);
        pos += seg_sv.len;
    }
    memcpy(raw_path + pos, ".klep", ext_len);
    pos += ext_len;
    raw_path[pos] = '\0';
    const char* resolved = path_canonicalize(raw_path);
    if (resolved == NULL) {
        const size_t msg_cap = total_len + 64;
        char* msg_buf = malloc(msg_cap);
        if (msg_buf == NULL) {
            perror("malloc");
            free(raw_path);
            exit(1);
        }
        const int msg_len = snprintf(msg_buf, msg_cap, "failed to resolve import path '%s'", raw_path);
        const SV msg_sv = SV_from_str_len(msg_buf, msg_len > 0 ? (size_t)msg_len : 0);
        syntax_error(&importing_source_info->source, &importing_source_info->source_filename, &import_stmt->span.sv, &msg_sv);
        free(msg_buf);
        free(raw_path);
        exit(1);
    }
    free(raw_path);
    return SV_from_str(resolved);
}
static SV load_file_contents(const char* canonical_cstr) {
    FILE* source_file = fopen(canonical_cstr, "rb");
    if (source_file == NULL) {
        fprintf(stderr, "Failed to open imported file: '%s'\n", canonical_cstr);
        perror("fopen");
        exit(1);
    }
    if (fseek(source_file, 0, SEEK_END) != 0) {
        fclose(source_file);
        fprintf(stderr, "Failed file seek: '%s'\n", canonical_cstr);
        exit(1);
    }
    const long source_size = ftell(source_file);
    if (source_size < 0) {
        fclose(source_file);
        fprintf(stderr, "Failed ftell: '%s'\n", canonical_cstr);
        exit(1);
    }
    if (fseek(source_file, 0, SEEK_SET) != 0) {
        fclose(source_file);
        fprintf(stderr, "Failed file seek: '%s'\n", canonical_cstr);
        exit(1);
    }
    char* raw_source = malloc((size_t)source_size + 1);
    if (raw_source == NULL) {
        fclose(source_file);
        perror("malloc");
        exit(1);
    }
    const size_t read_bytes = fread(raw_source, 1, (size_t)source_size, source_file);
    raw_source[read_bytes] = '\0';
    fclose(source_file);
    return SV_from_str_len(raw_source, read_bytes);
}
static ModulePathId register_module_path(
    khash_t(sv_u64_map)* path_map,
    CompilationModule_LIST* modules,
    const SV canonical_path
) {
    const khiter_t existing = kh_get(sv_u64_map, path_map, canonical_path);
    if (existing != kh_end(path_map)) {
        // Already in path_map; free the duplicate buffer allocated by path_canonicalize()
        free((void*)canonical_path.start);
        return kh_value(path_map, existing);
    }
    const ModulePathId new_id = modules->len;
    int absent = 0;
    const khiter_t k = kh_put(sv_u64_map, path_map, canonical_path, &absent);
    if (absent < 0) {
        fprintf(stderr, "Failed to insert canonical path into path_map\n");
        exit(1);
    }
    kh_value(path_map, k) = new_id;
    CompilationModule_LIST_push(modules, (CompilationModule){
        .id = new_id,
        .canonical_path = canonical_path,
        .source_info = {0},
        .parser = {0},
        .parsed = false,
        .source_loaded = false,
        .is_std_module = false,
        .std_display_path = {0}
    });

#ifndef NDEBUG
    printf("[info] registered '"SV_format"' as module path\n", SV_v_args(canonical_path));
#endif

    return new_id;
}







Parser initial_parsing(const SourceInfo source_info, GlobalCompilerState* restrict global_compiler_state) {
    SVList tokens = p_tokenize(source_info);

    const Parser p = parse(&tokens, source_info, global_compiler_state);

    SVList_free(&tokens);

    return p;
}



static void validate_main_function(
    const CompilationModule_LIST* restrict modules,
    const ModulePathId main_id,
    TC_TypeTable* restrict nct,
    const TargetInfo* restrict target_info,
    const khash_t(sv_u64_map)* restrict identifier_map
) {
    const CompilationModule* main_mod = &modules->array[main_id];
    const SourceInfo* main_source_info = &main_mod->source_info;
    const IR_func_LIST* funcs = &main_mod->parser.functions;

    const IR_func* main_fn = NULL;
    for (size_t i = 0; i < funcs->len; i++) {
        const IR_func* fn = &funcs->array[i];
        if (fn->is_builtin || fn->blocks.len == 0) {
            continue;
        }
        if (SV_pv_cmp_eq(&fn->fn_name.span.sv, "main", 4)) {
            if (main_fn != NULL) {
                const SV msg = SV_from_str("'"C_BOLD"main"C_RESET"' function cannot be overloaded");
                type_error(&main_source_info->source, &main_source_info->source_filename, &fn->fn_name.span.sv, &msg);
                exit(1);
            }
            main_fn = fn;
        }
    }

    if (main_fn == NULL) {
        const SV tok = (SV){ .start = main_source_info->source.start, .len = 0 };
        const SV msg = SV_from_str("missing '"C_BOLD"main"C_RESET"' function in entry module");
        type_error(&main_source_info->source, &main_source_info->source_filename, &tok, &msg);
        exit(1);
    }

    const TC_typeid ret_type = resolve_tc_type(
        &main_fn->fn_ret_t,
        nct,
        target_info,
        main_source_info,
        identifier_map,
        main_id,
        modules
    );

    const bool valid_ret =
        ret_type.ty == TC_TY_Void ||
        (ret_type.ty == TC_TY_Primitive &&
         (ret_type.info.primitive == TC_Primitive__Int32 ||
          ret_type.info.primitive == TC_Primitive__Uint32));

    if (!valid_ret) {
        const SV ret_t_sv = format_TC_typeid(&ret_type, identifier_map, nct);
        char msg_buf[1024] = {0};
        const int len = snprintf(
            msg_buf,
            sizeof(msg_buf),
            "invalid '"C_BOLD"main"C_RESET"' return type '"C_BOLD""SV_format""C_RESET"'; expected 'Void', 'Int32', or 'Uint32'",
            SV_v_args(ret_t_sv)
        );
        const SV msg = SV_from_str_len(msg_buf, len > 0 ? (size_t)len : 0);
        type_error(&main_source_info->source, &main_source_info->source_filename, &main_fn->fn_name.span.sv, &msg);
        exit(1);
    }

    if (main_fn->args.len == 0) {
        return;
    }

    if (main_fn->args.len > 1) {
        const SV msg = SV_from_str("invalid '"C_BOLD"main"C_RESET"' signature; expected '()' or '(Slice<Slice<Char>>)'");
        type_error(&main_source_info->source, &main_source_info->source_filename, &main_fn->fn_name.span.sv, &msg);
        exit(1);
    }

    const IR_fn_arg arg0 = main_fn->args.array[0];
    if (arg0.is_bound) {
        const SV msg = SV_from_str("invalid '"C_BOLD"main"C_RESET"' parameter; expected 'Slice<Slice<Char>>'");
        type_error(&main_source_info->source, &main_source_info->source_filename, &arg0.name.span.sv, &msg);
        exit(1);
    }

    const TC_typeid arg0_type = resolve_tc_type(
        &arg0.type,
        nct,
        target_info,
        main_source_info,
        identifier_map,
        main_id,
        modules
    );

    const bool valid_arg0 =
        arg0_type.ty == TC_TY_Slice &&
        arg0_type.info.contained != NULL &&
        arg0_type.info.contained->ty == TC_TY_Slice &&
        arg0_type.info.contained->info.contained != NULL &&
        arg0_type.info.contained->info.contained->ty == TC_TY_Primitive &&
        arg0_type.info.contained->info.contained->info.primitive == TC_Primitive__Char;

    if (!valid_arg0) {
        const SV arg_t_sv = format_TC_typeid(&arg0_type, identifier_map, nct);
        char msg_buf[1024] = {0};
        const int len = snprintf(
            msg_buf,
            sizeof(msg_buf),
            "invalid '"C_BOLD"main"C_RESET"' parameter type '"C_BOLD""SV_format""C_RESET"'; expected 'Slice<Slice<Char>>'",
            SV_v_args(arg_t_sv)
        );
        const SV msg = SV_from_str_len(msg_buf, len > 0 ? (size_t)len : 0);
        type_error(&main_source_info->source, &main_source_info->source_filename, &arg0.name.span.sv, &msg);
        exit(1);
    }
}

void main_compile(const TargetInfo target_info, const SourceInfo source_info, const CompilerArgs* restrict compiler_args) {
    if (!backend_verify_tools(compiler_args)) {
        exit(1);
    }

    khash_t(sv_u64_map)* identifier_map = kh_init(sv_u64_map);
    khash_t(sv_u64_map)* path_map = kh_init(sv_u64_map);

    GlobalCompilerState global_compiler_state = (GlobalCompilerState) {
        .target_info = target_info,
        .identifier_map = identifier_map,
        .identifier_map_cnt = 0,
        .absolute_file_path_map = path_map
    };

    // Parser main_p = initial_parsing(source_info, &global_compiler_state);

    CompilationModule_LIST modules = CompilationModule_LIST_new();
    char* canonical_cwd_cstr = path_canonicalize(".");
    const SV canonical_cwd = canonical_cwd_cstr != NULL ? SV_from_str(canonical_cwd_cstr) : (SV){0};
    // 1. Add the main input file's canonicalized path to path_map (id = 0)
    const SV main_canon_path = canonicalize_path_or_die(compiler_args->raw_input_filename);
    const ModulePathId main_id = register_module_path(path_map, &modules, main_canon_path);
    modules.array[main_id].source_info = (SourceInfo) {
        .source = source_info.source,
        .source_filename = path_relative_to_base(main_canon_path, canonical_cwd),
        .module_path_id = main_id
    };
    modules.array[main_id].source_loaded = true;

    // Steps 2-4 iterative parsing loop
    while (1) {
        // 4. Go through path_map / sequential modules list, find first unparsed path; if all parsed, stop
        size_t unparsed_idx = modules.len;
        for (size_t i = 0; i < modules.len; i++) {
            if (!modules.array[i].parsed) {
                unparsed_idx = i;
                break;
            }
        }
        if (unparsed_idx == modules.len) {
            break; // All modules parsed
        }
        // Load file contents if this is an imported module not yet loaded from disk
        if (!modules.array[unparsed_idx].source_loaded) {
            const SV canon_path = modules.array[unparsed_idx].canonical_path;
            const SV file_source = load_file_contents(canon_path.start);
            const SV display_filename = modules.array[unparsed_idx].is_std_module
                ? modules.array[unparsed_idx].std_display_path
                : path_relative_to_base(canon_path, canonical_cwd);
            modules.array[unparsed_idx].source_info = (SourceInfo) {
                .source = file_source,
                .source_filename = display_filename,
                .module_path_id = modules.array[unparsed_idx].id
            };
            modules.array[unparsed_idx].source_loaded = true;
        }
        // 2. Parse the file
        const Parser p = initial_parsing(modules.array[unparsed_idx].source_info, &global_compiler_state);
        modules.array[unparsed_idx].parser = p;
        modules.array[unparsed_idx].parsed = true;
        // 3. Add all imports' canonicalized paths to path_map (hashmap deduplicates automatically)
        const SourceInfo current_source_info = modules.array[unparsed_idx].source_info;
        const IR_import_LIST imports = p.type_table.imports;
        for (size_t n = 0; n < imports.len; n++) {
            bool import_is_std = false;
            SV import_std_display_path = {0};
            const SV import_canon_path = resolve_and_canonicalize_import_path(
                compiler_args,
                &current_source_info,
                modules.array[unparsed_idx].canonical_path,
                &imports.array[n],
                &import_is_std,
                &import_std_display_path
            );
            // Note: register_module_path may push to `modules` and reallocate `modules.array`
            const ModulePathId resolved_id = register_module_path(path_map, &modules, import_canon_path);
            imports.array[n].resolved_module_id = resolved_id;
            if (import_is_std) {
                if (!modules.array[resolved_id].is_std_module) {
                    modules.array[resolved_id].is_std_module = true;
                    modules.array[resolved_id].std_display_path = import_std_display_path;
                } else {
                    free((void*)import_std_display_path.start);
                }
            }
        }
    }

    char base_klep_path_buf[1024];
    if (!resolve_std_file_path(compiler_args, "base.klep", base_klep_path_buf, sizeof(base_klep_path_buf))) {
        free(canonical_cwd_cstr);
        exit(1);
    }
    const SV base_klep_canon_path = canonicalize_path_or_die(base_klep_path_buf);
    const ModulePathId base_module_id = register_module_path(path_map, &modules, base_klep_canon_path);
    modules.array[base_module_id].is_std_module = true;
    modules.array[base_module_id].std_display_path = SV_from_str("std/base.klep");
    if (!modules.array[base_module_id].source_loaded) {
        const SV canon_path = modules.array[base_module_id].canonical_path;
        const SV file_source = load_file_contents(canon_path.start);
        modules.array[base_module_id].source_info = (SourceInfo) {
            .source = file_source,
            .source_filename = SV_from_str("std/base.klep"),
            .module_path_id = modules.array[base_module_id].id
        };
        modules.array[base_module_id].source_loaded = true;
    }
    if (!modules.array[base_module_id].parsed) {
        modules.array[base_module_id].parser = initial_parsing(modules.array[base_module_id].source_info, &global_compiler_state);
        modules.array[base_module_id].parsed = true;
    }
    for (size_t m = 0; m < modules.len; m++) {
        if (m == base_module_id || !modules.array[m].parsed) continue;
        IR_import_LIST_push(&modules.array[m].parser.type_table.imports, (IR_import){
            .kind = IR_IMPORT_KIND__Wildcard,
            .module_path = SpannedIdentifier_LIST_new_with_capacity(0),
            .items = SpannedIdentifier_LIST_new_with_capacity(0),
            .span = (TokenSpan){ .sv = {0}, .file_id = 0 },
            .resolved_module_id = base_module_id,
        });
    }
    // All parsers are now available in `modules.array[0 .. modules.len - 1]` for building the global type table.
    // Parser main_p = modules.array[main_id].parser;

    // for(size_t n = 0; n < main_p.type_table.imports.len; n++) {
    // }

    TC_TypeTable nct = close_type_table(&modules, global_compiler_state.identifier_map, &target_info);


    if (compiler_args->emit_hir) {
        printf("HIR EMISSION START\n");
        for (size_t m = 0; m < modules.len; m++) {
            if (m == base_module_id) continue;
            const CompilationModule* cm = &modules.array[m];
            printf("module %" PRIu64 " at '"SV_format"':\n", cm->id, SV_v_args(cm->canonical_path));
            for (size_t f = 0; f < cm->parser.functions.len; f++) {
                const IR_func* fn = &cm->parser.functions.array[f];
                printf("  function '"SV_format"' ("SV_format") {\n", SV_v_args(fn->fn_name.span.sv), SV_v_args(fn->raw_name));

                if (fn->args.len > 0) {
                    printf("    args: [\n");
                    for (size_t a = 0; a < fn->args.len; a++) {
                        const IR_fn_arg arg = fn->args.array[a];
                        printf("      ");
                        if (arg.is_bound) {
                            printf("bound ");
                        }
                        print_IR_typeuse(&arg.type, identifier_map);
                        printf(" "SV_format, SV_v_args(arg.name.span.sv));
                        if (a + 1 != fn->args.len) {
                            printf(",");
                        }
                        printf("\n");
                    }
                    printf("    ]\n");
                } else {
                    printf("    args: []\n");
                }

                printf("    blocks: [\n");

                for (size_t b = 0; b < fn->blocks.len; b++) {
                    const IR_block* block = &fn->blocks.array[b];
                    printf("      block %zu {\n", b);
                    printf("        binds: { ");
                    for (size_t n = 0; n < block->bindings.len; n++) {
                        const IR_SSA_binding bind = block->bindings.array[n];
                        const SV var = bind.variable.span.sv;
                        printf("'"SV_format"' %%%" PRIu64, SV_v_args(var), bind.bind.val);
                        if (n + 1 != block->bindings.len) {
                            printf(", ");
                        }
                    }
                    printf(" }\n");


                    for (size_t i = 0; i < block->instructions.len; i++) {
                        printf("        ");
                        print_IR_instr(&block->instructions.array[i], identifier_map);
                        printf("\n");
                    }
                }


                printf("    ]\n");
                printf("  }\n");
            }
        }
        printf("HIR EMISSION END\n");
    }

    if (compiler_args->stop_after == STOP_STAGE_HIR) {
        free(canonical_cwd_cstr);
        return;
    }

    //     if (nct.structs.len > 0) {
    //         printf("STRUCTS:\n");
    //         for (size_t n=0; n<nct.structs.len; n++) {
    //             TC_structdef sd = nct.structs.array[n];
    //             TC_struct_layout sl = sd.layout;
    //
    //             SV name = sd.name.span.sv;
    //             printf("  STRUCT '"SV_format"'{%lu}, align=%u, size=%u {\n", SV_v_args(name), n, sl.align, sl.size);
    //             for (size_t k=0; k<sd.fields.len; k++) {
    //                 uint32_t offset = sl.field_offsets == (void*)nullptr ? 0 : sl.field_offsets[k];
    //                 TC_field f = sd.fields.array[k];
    //
    //                 SV f_name = f.name.span.sv;
    //
    //                 printf("    FIELD '"SV_format"', type='", SV_v_args(f_name));
    //                 print_TC_typeid(&f.type, identifier_map, &nct);
    //                 printf("', offset=%u\n", offset);
    //             }
    //             printf("  }\n");
    //
    //         }
    //     }
    //
    //     if (nct.enums.len > 0) {
    //         printf("ENUMS:\n");
    //         for (size_t n=0; n<nct.enums.len; n++) {
    //             TC_enumdef ed = nct.enums.array[n];
    //             printf("  ENUM '"SV_format"'{%lu}, align=%u, size=%u {\n", SV_v_args(ed.name.span.sv), n, ed.align, ed.size);
    //             for (size_t v=0; v<ed.variants.len; v++) {
    //                 TC_enumdef_variant var = ed.variants.array[v];
    //                 printf("    "SV_format, SV_v_args(var.name.span.sv));
    //                 if (var.values_len > 0) {
    //                     printf("(");
    //                     for (size_t l=0; l<var.values_len; l++) {
    //                         print_TC_typeid(&var.values[l], identifier_map, &nct);
    //                         if (l+1 != var.values_len) {
    //                             printf(", ");
    //                         }
    //                     }
    //                     printf(")");
    //                 }
    //                 if (v + 1 != ed.variants.len)
    //                     printf(",");
    //                 printf("\n");
    //             }
    //             printf("  }\n");
    //         }
    //     }


    // add external fn's stubs for all parsed modules
    for (size_t m = 0; m < modules.len; m++) {
        CompilationModule* mod = &modules.array[m];
        if (!mod->parsed) continue;
        for (size_t n = 0; n < mod->parser.external_functions.len; n++) {
            const CFFI_IR_extern_fn ef = mod->parser.external_functions.array[n];
            const SV mangled_name = mangle_function_name(&ef.kelp_fn_name, mod->id, 0);

            IR_fn_arg_LIST args = IR_fn_arg_LIST_new_with_capacity(ef.args.len);
            for (size_t a = 0; a < ef.args.len; a++) {
                IR_fn_arg_LIST_push(&args, (IR_fn_arg) {
                    .type = ef.args.array[a].type,
                    .name = ef.args.array[a].name,
                    .is_bound = ef.args.array[a].is_bound
                });
            }
            const IR_func stub_fn = (IR_func) {
                .fn_ret_t = ef.ret.type,
                .fn_name = ef.kelp_fn_name,
                .raw_name = mangled_name,
                .module_id = mod->id,
                .args = args,
                .blocks = {0},
                .highest_temporal_number = 0,
                .error_info_list = {0}
            };
            IR_func_LIST_push(&mod->parser.functions, stub_fn);
            IR_func_LIST_push(&nct.functions, stub_fn);
        }
    }
    register_builtins(&nct, global_compiler_state.identifier_map, &global_compiler_state.identifier_map_cnt);
    nct.concrete_functions_len = nct.functions.len;

    validate_main_function(&modules, main_id, &nct, &target_info, identifier_map);

    TC_typeid_LIST type_needing_destructor = TC_typeid_LIST_new();
    MIR_func_LIST mir_funcs = TC_typecheck_and_lower(identifier_map, &modules.array[main_id].parser.functions, &nct, &target_info, &source_info, &type_needing_destructor, main_id, &modules);

    // create CFFI wrappers for all parsed modules
    const size_t user_mir_funcs_len = mir_funcs.len;
    for (size_t m = 0; m < modules.len; m++) {
        const CompilationModule* mod = &modules.array[m];
        if (!mod->parsed) continue;
        for (size_t f = 0; f < mod->parser.external_functions.len; f++) {
            const CFFI_IR_extern_fn fn = mod->parser.external_functions.array[f];
            if (mod->is_std_module) {
                const SV mangled_name = mangle_function_name(&fn.kelp_fn_name, mod->id, 0);
                bool used = false;
                for (size_t mf_idx = 0; mf_idx < user_mir_funcs_len && !used; mf_idx++) {
                    const MIR_func* mf = &mir_funcs.array[mf_idx];
                    for (size_t b = 0; b < mf->blocks.len && !used; b++) {
                        const MIR_block* blk = &mf->blocks.array[b];
                        for (size_t i = 0; i < blk->instructions.len; i++) {
                            const MIR_instr* instr = &blk->instructions.array[i];
                            if (instr->type == MIR_TY__CALL &&
                                instr->info.call.raw_name.len == mangled_name.len &&
                                (mangled_name.len == 0 || memcmp(instr->info.call.raw_name.start, mangled_name.start, mangled_name.len) == 0)) {
                                used = true;
                                break;
                            }
                        }
                    }
                }
                if (!used) continue;
            }
            const MIR_func mir_func = create_wrap_cffi_fn(fn, &nct, &target_info, &mod->source_info, identifier_map, mod->id, &modules);
            MIR_func_LIST_push(&mir_funcs, mir_func);
        }
    }


    if (compiler_args->emit_mir) {
        printf("MIR EMISSION START\n");
        for (size_t m = 0; m < modules.len; m++) {
            if (m == base_module_id) continue;
            const CompilationModule* cm = &modules.array[m];
            printf("module %" PRIu64 " at '"SV_format"':\n", cm->id, SV_v_args(cm->canonical_path));
            for (size_t f = 0; f < mir_funcs.len; f++) {
                if (mir_funcs.array[f].module_id != m) continue;
                const MIR_func* fn = &mir_funcs.array[f];
                printf("  function '"SV_format"' ("SV_format") {\n", SV_v_args(fn->fn_name.span.sv), SV_v_args(fn->fn_raw_name));

                if (fn->args.len > 0) {
                    printf("    args: [\n");
                    for (size_t a = 0; a < fn->args.len; a++) {
                        printf("      ");
                        if (fn->args.array[a].is_bound) {
                            printf("bound ");
                        }
                        print_TC_typeid(&fn->args.array[a].type, identifier_map, &nct);
                        printf(" %%%zu", a+1);
                        if (a + 1 != fn->args.len) {
                            printf(",");
                        }
                        printf("\n");
                    }
                    printf("    ]\n");
                } else {
                    printf("    args: []\n");
                }

                if (fn->temporals.len > 0) {
                    const MIR_temporal* mt0 = &fn->temporals.array[0];
                    if (mt0->type.ty != TC_TY_Void || mt0->is_addressable || mt0->sz.size != 0 || mt0->sz.align != 0) {
                        fprintf(stderr, "Internal error: MIR temporal %%0 in function '"SV_format"' is not null\n", SV_v_args(fn->fn_raw_name));
                        exit(1);
                    }
                }

                printf("    temporals: [\n");
                for (size_t t = 1; t < fn->temporals.len; t++) {
                    const MIR_temporal* mt = &fn->temporals.array[t];
                    printf("      %%%zu: ", t);
                    print_TC_typeid(&mt->type, identifier_map, &nct);
                    printf(" (addr=%d, size=%zu, align=%zu)\n", mt->is_addressable ? 1 : 0, mt->sz.size, mt->sz.align);
                }
                printf("    ]\n");


                for (size_t b = 0; b < fn->blocks.len; b++) {
                    print_MIR_block(&fn->blocks.array[b], b, identifier_map);
                }



                printf("  }\n");
            }
        }
        printf("MIR EMISSION END\n");
    }

    if (compiler_args->stop_after == STOP_STAGE_MIR) {
        free(canonical_cwd_cstr);
        return;
    }


    if (!raii_borrow_check_module(&mir_funcs, &nct, &type_needing_destructor, identifier_map)) {
        free(canonical_cwd_cstr);
        exit(1);
    }



    char** std_c_paths = NULL;
    size_t std_c_count = 0;
    size_t std_c_cap = 0;

    if (compiler_args->stop_after == STOP_STAGE_NONE) {
        std_c_cap = modules.len + 1;
        std_c_paths = (char**)malloc(std_c_cap * sizeof(char*));
        if (std_c_paths == NULL) {
            fprintf(stderr, "Out of memory allocating stdlib C paths\n");
            free(canonical_cwd_cstr);
            exit(1);
        }

        char base_c_path[1024];
        if (!resolve_std_file_path(compiler_args, "base.c", base_c_path, sizeof(base_c_path))) {
            free(std_c_paths);
            free(canonical_cwd_cstr);
            exit(1);
        }
        const size_t base_c_len = strlen(base_c_path);
        char* base_c_copy = (char*)malloc(base_c_len + 1);
        if (base_c_copy == NULL) {
            free(std_c_paths);
            free(canonical_cwd_cstr);
            exit(1);
        }
        memcpy(base_c_copy, base_c_path, base_c_len + 1);
        std_c_paths[std_c_count++] = base_c_copy;

        for (size_t m = 0; m < modules.len; m++) {
            if (m == base_module_id || !modules.array[m].is_std_module) {
                continue;
            }
            const SV disp = modules.array[m].std_display_path;
            if (disp.len <= 4 || memcmp(disp.start, "std/", 4) != 0) {
                continue;
            }
            const char* rel_start = disp.start + 4;
            const size_t rel_len = disp.len - 4;
            if (rel_len <= 5 || memcmp(rel_start + rel_len - 5, ".klep", 5) != 0) {
                continue;
            }
            const size_t stem_len = rel_len - 5;
            if (stem_len + 3 > 1024) {
                continue;
            }
            char rel_c[1024];
            memcpy(rel_c, rel_start, stem_len);
            memcpy(rel_c + stem_len, ".c", 3);

            char resolved_c[1024];
            if (!try_resolve_std_file_path(compiler_args, rel_c, resolved_c, sizeof(resolved_c))) {
                continue;
            }

            bool duplicate = false;
            for (size_t k = 0; k < std_c_count; k++) {
                if (strcmp(std_c_paths[k], resolved_c) == 0) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) {
                continue;
            }

            const size_t res_len = strlen(resolved_c);
            char* res_copy = (char*)malloc(res_len + 1);
            if (res_copy == NULL) {
                for (size_t k = 0; k < std_c_count; k++) {
                    free(std_c_paths[k]);
                }
                free(std_c_paths);
                free(canonical_cwd_cstr);
                exit(1);
            }
            memcpy(res_copy, resolved_c, res_len + 1);
            std_c_paths[std_c_count++] = res_copy;
        }
    }

    BackendHandle backend_handle = {0};
    const bool backend_ok = backend_open(
        &backend_handle,
        compiler_args,
        (const char* const*)std_c_paths,
        std_c_count
    );
    for (size_t k = 0; k < std_c_count; k++) {
        free(std_c_paths[k]);
    }
    free(std_c_paths);
    if (!backend_ok) {
        free(canonical_cwd_cstr);
        exit(1);
    }
    FILE* qbe_in = backend_handle.file;

    TC_typeid_LIST qbe_type_table = TC_typeid_LIST_new();
    SVList global_string_const_table = SVList_new();

    mir_types_preregister(&nct, &mir_funcs, &qbe_type_table, identifier_map, qbe_in, &target_info);

    const MIR_func* main_mir_fn = NULL;
    for (size_t n = 0; n < mir_funcs.len; n++) {
        if (mir_funcs.array[n].is_main_entry) {
            main_mir_fn = &mir_funcs.array[n];
        }
        mir_fn_to_qbe(&mir_funcs.array[n], &nct, &qbe_type_table, identifier_map, qbe_in, &target_info, &global_string_const_table);
    }
    if (main_mir_fn != NULL) {
        mir_emit_main_wrapper(main_mir_fn, &nct, &qbe_type_table, qbe_in, &target_info);
    }
    mir_emit_pending_builtin_helpers(qbe_in, &target_info);
    mir_emit_drop_helpers(&type_needing_destructor, &nct, qbe_in, &target_info);

    // mir_emit_type_table(&qbe_type_table, &nct, qbe_type_out, &target_info, identifier_map);
    fprintf(qbe_in, "\n\n");
    for (size_t n = 0; n < global_string_const_table.len; n++) {
        fprintf(qbe_in, "data $str%zu = { ", n);
        if (global_string_const_table.array[n].len > 0) {
            fprintf(qbe_in, "b ");
            for (size_t c = 0; c < global_string_const_table.array[n].len; c++) {
                fprintf(qbe_in, "%u", global_string_const_table.array[n].start[c]);
                if (c + 1 != global_string_const_table.array[n].len) {
                    fprintf(qbe_in, " ");
                }
            }
            fprintf(qbe_in, ", ");
        }
        fprintf(qbe_in, "b 0 }\n");
    }


    if (!backend_close(&backend_handle, compiler_args)) {
        free(canonical_cwd_cstr);
        exit(1);
    }

    free(canonical_cwd_cstr);

    // printf("DONE\n");


    // if (type_needing_destructor.len > 0) {
    //     printf("TYPES NEEDING DESTRUCTORS:\n");
    //     for (size_t n = 0; n < type_needing_destructor.len; ++n) {
    //         printf("  DESTRUCTOR{");
    //         print_TC_typeid(&type_needing_destructor.array[n], identifier_map, &nct);
    //         printf("}\n");
    //     }
    // }


}

