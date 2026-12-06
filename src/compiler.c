#include "compiler.h"

#include "args.h"
#include "error.h"
#include "ir.h"
#include "khash.h"
#include "backend.h"
#include "sv_u64_map.h"
#include "tokenizer.h"
#include "typecompletion.h"
#include "cffi/wrapper_creator.h"
#include "overloading/resolve.h"
#include "passes/mir_process.h"
#include "passes/parser/parser.h"
#include "passes/qbe/mir_to_qbe.h"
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
static SV resolve_and_canonicalize_import_path(const SourceInfo* restrict importing_source_info, const IR_import* restrict import_stmt) {
    const SV parent_dir = get_parent_dir(importing_source_info->source_filename);
    const SpannedIdentifier_LIST segs = import_stmt->module_path;
    if (segs.len == 0) {
        fprintf(stderr, "Invalid empty import module_path\n");
        exit(1);
    }
    // "<parent_dir>/<seg_0>/<seg_1>...<seg_n>.klep\0"
    size_t total_len = parent_dir.len;
    for (size_t i = 0; i < segs.len; i++) {
        total_len += 1 + segs.array[i].span.sv.len; // '/' + segment
    }
    const size_t ext_len = sizeof(".klep") - 1;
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
        .source_loaded = false
    });

#ifndef NDEBUG
    printf("[info] registered '"SV_format"' as module path\n", SV_v_args(canonical_path));
#endif

    return new_id;
}







Parser initial_parsing(const SourceInfo source_info, GlobalCompilerState* restrict global_compiler_state) {
    SVList tokens = p_tokenize(source_info.source);

    // IR_func_LIST functions;
    // CFFI_IR_extern_fn_LIST external_functions;

    const Parser p = parse(&tokens, source_info, global_compiler_state);

    return p;

    /*

    const TC_TypeTable nct = close_type_table(&p.type_table, p.identifier_map, p.generic_functions, &target_info, &source_info);

    *functions = p.functions;
    *external_functions = p.external_functions;

     */



    SVList_free(&tokens);
}



void main_compile(const TargetInfo target_info, const SourceInfo source_info, const CompilerArgs* restrict compiler_args) {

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
    // 1. Add the main input file's canonicalized path to path_map (id = 0)
    const SV main_canon_path = canonicalize_path_or_die(compiler_args->raw_input_filename);
    const ModulePathId main_id = register_module_path(path_map, &modules, main_canon_path);
    modules.array[main_id].source_info = (SourceInfo) {
        .source = source_info.source,
        .source_filename = main_canon_path,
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
            modules.array[unparsed_idx].source_info = (SourceInfo) {
                .source = file_source,
                .source_filename = canon_path,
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
            const SV import_canon_path = resolve_and_canonicalize_import_path(
                &current_source_info,
                &imports.array[n]
            );
            // Note: register_module_path may push to `modules` and reallocate `modules.array`
            imports.array[n].resolved_module_id = register_module_path(path_map, &modules, import_canon_path);
        }
    }
    // All parsers are now available in `modules.array[0 .. modules.len - 1]` for building the global type table.
    // Parser main_p = modules.array[main_id].parser;

    // for(size_t n = 0; n < main_p.type_table.imports.len; n++) {
    // }

    TC_TypeTable nct = close_type_table(&modules, global_compiler_state.identifier_map, &target_info);


    if (compiler_args->emit_hir) {
        printf("HIR EMISSION START\n");
        for (size_t m = 0; m < modules.len; m++) {
            const CompilationModule* cm = &modules.array[m];
            printf("module %lu at '"SV_format"':\n", cm->id, SV_v_args(cm->canonical_path));
            for (size_t f = 0; f < cm->parser.functions.len; f++) {
                const IR_func* fn = &cm->parser.functions.array[f];
                printf("  function '"SV_format"' ("SV_format") {\n", SV_v_args(fn->fn_name.span.sv), SV_v_args(fn->raw_name));

                if (fn->args.len > 0) {
                    printf("    args: [\n");
                    for (size_t a = 0; a < fn->args.len; a++) {
                        const IR_typename_pair arg = fn->args.array[a];
                        printf("      ");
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
                    printf("      block %lu {\n", b);
                    printf("        binds: { ");
                    for (size_t n = 0; n < block->bindings.len; n++) {
                        const IR_SSA_binding bind = block->bindings.array[n];
                        const SV var = bind.variable.span.sv;
                        printf("'"SV_format"' %%%lu", SV_v_args(var), bind.bind.val);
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

    //
    // #ifndef NDEBUG
    //     if (main_p.external_functions.len > 0) {
    //         printf("EXTERNAL FUNCTIONS COUNT = %lu\n", main_p.external_functions.len);
    //     }
    //
    //     if (main_p.functions.len > 0) {
    //         printf("FUNCTIONS:\n");
    //         for (size_t f = 0; f < main_p.functions.len; f++) {
    //             const SpannedIdentifier fn_name = main_p.functions.array[f].fn_name;
    //
    //             const SV real_fn_name = fn_name.span.sv; // SV_from_identifiermap_lookup(identifier_map, fn_name);
    //
    //             printf("  FUNC <"SV_format"> -> ", SV_v_args(real_fn_name));
    //             print_IR_typeuse(&main_p.functions.array[f].fn_ret_t, identifier_map);
    //             printf(" {\n");
    //
    //             for (size_t b = 0; b < main_p.functions.array[f].blocks.len; b++) {
    //                 const IR_block* block = &main_p.functions.array[f].blocks.array[b];
    //                 printf("    block %lu {\n", b);
    //                 printf("      binds: { ");
    //                 for (size_t n = 0; n < block->bindings.len; n++) {
    //                     const IR_SSA_binding bind = block->bindings.array[n];
    //                     const SV var = bind.variable.span.sv; // SV_from_identifiermap_lookup(identifier_map, bind.variable);
    //                     printf("'"SV_format"' %%%lu", SV_v_args(var), bind.bind.val);
    //                     if (n + 1 != block->bindings.len) {
    //                         printf(", ");
    //                     }
    //                 }
    //                 printf(" }\n");
    //
    //
    //                 for (size_t i = 0; i < block->instructions.len; i++) {
    //                     printf("      ");
    //                     print_IR_instr(&block->instructions.array[i], identifier_map);
    //                     printf("\n");
    //                 }
    //                 printf("    }\n");
    //             }
    //             printf("  }\n");
    //         }
    //     }
    //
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
    // #endif


    // add external fn's stubs for all parsed modules
    for (size_t m = 0; m < modules.len; m++) {
        CompilationModule* mod = &modules.array[m];
        if (!mod->parsed) continue;
        for (size_t n = 0; n < mod->parser.external_functions.len; n++) {
            const CFFI_IR_extern_fn ef = mod->parser.external_functions.array[n];
            const SV mangled_name = mangle_function_name(&ef.kelp_fn_name, mod->id, 0);

            IR_typename_pair_LIST args = IR_typename_pair_LIST_new_with_capacity(ef.args.len);
            for (size_t a = 0; a < ef.args.len; a++) {
                IR_typename_pair_LIST_push(&args, (IR_typename_pair) {
                    .type = ef.args.array[a].type,
                    .name = ef.args.array[a].name
                });
            }
            IR_func_LIST_push(&mod->parser.functions, (IR_func) {
                .fn_ret_t = ef.ret.type,
                .fn_name = ef.kelp_fn_name,
                .raw_name = mangled_name,
                .module_id = mod->id,
                .args = args,
                .blocks = {0},
                .highest_temporal_number = 0,
                .error_info_list = {0}
            });
        }
    }

    TC_typeid_LIST type_needing_destructor = TC_typeid_LIST_new();
    MIR_func_LIST mir_funcs = TC_typecheck_and_lower(identifier_map, &modules.array[main_id].parser.functions, &nct, &target_info, &source_info, &type_needing_destructor, main_id, &modules);

    // create CFFI wrappers for all parsed modules
    for (size_t m = 0; m < modules.len; m++) {
        const CompilationModule* mod = &modules.array[m];
        if (!mod->parsed) continue;
        for (size_t f = 0; f < mod->parser.external_functions.len; f++) {
            const CFFI_IR_extern_fn fn = mod->parser.external_functions.array[f];
            const MIR_func mir_func = create_wrap_cffi_fn(fn, &nct, &target_info, &mod->source_info, identifier_map, mod->id, &modules);
            MIR_func_LIST_push(&mir_funcs, mir_func);
        }
    }


    if (compiler_args->emit_mir) {
        printf("MIR EMISSION START\n");
        for (size_t m = 0; m < modules.len; m++) {
            const CompilationModule* cm = &modules.array[m];
            printf("module %lu at '"SV_format"':\n", cm->id, SV_v_args(cm->canonical_path));
            for (size_t f = 0; f < mir_funcs.len; f++) {
                if (mir_funcs.array[f].module_id != m) continue;
                const MIR_func* fn = &mir_funcs.array[f];
                printf("  function '"SV_format"' ("SV_format") {\n", SV_v_args(fn->fn_name.span.sv), SV_v_args(fn->fn_raw_name));

                if (fn->args.len > 0) {
                    printf("    args: [\n");
                    for (size_t a = 0; a < fn->args.len; a++) {
                        printf("      ");
                        print_TC_typeid(&fn->args.array[a], identifier_map, &nct);
                        printf(" %%%lu", a);
                        if (a + 1 != fn->args.len) {
                            printf(",");
                        }
                        printf("\n");
                    }
                    printf("    ]\n");
                } else {
                    printf("    args: []\n");
                }


                for (size_t b = 0; b < fn->blocks.len; b++) {
                    const MIR_block* block = &fn->blocks.array[b];
                    printf("      block %lu {\n", b);

                    for (size_t i = 0; i < block->instructions.len; i++) {
                        printf("        ");
                        print_MIR_instr(&block->instructions.array[i], identifier_map);
                        printf("\n");
                    }
                }



                printf("  }\n");
            }
        }
        printf("MIR EMISSION END\n");
    }




    FILE* qbe_in = backend_open(compiler_args);
    // if (compiler_args->emit_ssa_provided) {
    //     char name[1024];
    //     snprintf(name, 1024, SV_format, SV_v_args(compiler_args->emit_ssa_path));
    //     qbe_in = fopen(name, "w+");
    // } else {
    //     qbe_in = open_qbe_pipe(compiler_args);
    // }


    if (qbe_in == NULL) {
        perror("fopen");
    }
    // if (qbe_type_out == NULL) {
        // perror("fopen");
    // }

    TC_typeid_LIST qbe_type_table = TC_typeid_LIST_new();
    SVList global_string_const_table = SVList_new();

    mir_types_preregister(&nct, &qbe_type_table, identifier_map, qbe_in, &target_info);

    for (size_t n = 0; n < mir_funcs.len; n++) {
        mir_fn_to_qbe(&mir_funcs.array[n], &nct, &qbe_type_table, identifier_map, qbe_in, &target_info, &global_string_const_table);
    }

    // mir_emit_type_table(&qbe_type_table, &nct, qbe_type_out, &target_info, identifier_map);
    fprintf(qbe_in, "\n\n");
    for (size_t n = 0; n < global_string_const_table.len; n++) {
        fprintf(qbe_in, "data $str%lu = { b ", n);
        for (size_t c = 0; c < global_string_const_table.array[n].len; c++) {
            fprintf(qbe_in, "%u ", global_string_const_table.array[n].start[c]);
        }
        fprintf(qbe_in, ", b 0 }\n");
    }


    // if (output_ssa_to_file) {
    //     fclose(qbe_in);
    // } else {
    //     close_qbe_pipe(qbe_in);
    // }
    backend_close(qbe_in, compiler_args);
    // printf("[WARN] closing pipe/file not implemented yet\n");

    printf("DONE\n");

    // ---------------------------------------------------------------------------------

    // ---------------------------------------------------------------------------------
    // if (external_functions.len > 0) {
    //     printf("EXTERNAL FUNCTIONS:\n");
    //     for (size_t f = 0; f < external_functions.len; f++) {
    //         const CFFI_IR_extern_fn fn = external_functions.array[f];
    //         printf("  EXTERN ");
    //         UNIMPLEMENTED()
    //     }
    // }


    // printf("COMMENCING TYPECHECKING...\n");
    //
    // TC_typeid_LIST type_needing_destructor = TC_typeid_LIST_new();
    // TC_typecheck_and_lower(identifier_map, &functions, &external_functions, &nct, &target_info, &source_info, &type_needing_destructor);
    //
    // printf("DONE\n");
    //
    // if (type_needing_destructor.len > 0) {
    //     printf("TYPES NEEDING DESTRUCTORS:\n");
    //     for (size_t n = 0; n < type_needing_destructor.len; ++n) {
    //         printf("  DESTRUCTOR{");
    //         print_TC_typeid(&type_needing_destructor.array[n], identifier_map, &nct);
    //         printf("}\n");
    //     }
    // }


}

