#include "args.h"
#include "utils/path_canonicalization.h"

#include <stdio.h>
#include <string.h>
#include <stdint.h>

static const uint32_t COMPILER_VERSIONING[3] = {0,1,0};


static const char* default_cc(void);
static const char* default_qbe(void);

static void print_usage(FILE* out, const SV program_name) {
    fprintf(out,
        "Klep compiler %u.%u.%u\n"
        "\n"
        "Usage: " SV_format " [options] <input.klep>\n"
        "\n"
        "Options:\n"
        "  -o, --output <file>      Output executable path (default: a.out)\n"
        "  --cc-bin <path>          C compiler binary (default: %s)\n"
        "  --cc-args <args>         Extra C compiler args, shell-split at end; repeating appends (default: none)\n"
        "  --ld-args <args>         Extra linker args, shell-split at end of link; repeating appends (default: none)\n"
        "  --lib-source <spec>      Map library 'NAME@VERSION=SOURCE_DIRECTORY'; repeating appends\n"
        "  --lib-visibility <spec>  Allow library 'IMPORTER_DIRECTORY=NAME@VERSION'; repeating appends\n"
        "  --keep-temps             Keep temporary stdlib object file and print its path\n"
        "  --verbose                Print all executed commands\n"
        "  --qbe-bin <path>         QBE binary (default: %s)\n"
#if defined(_WIN64)
        "  --qbe-target <name>      QBE target, see 'qbe -h' (default: amd64_win)\n"
#else
        "  --qbe-target <name>      QBE target, see 'qbe -h' (default: platform default)\n"
#endif
        "  --emit-ssa <file>        Write QBE SSA IR to <file> and continue (default: not emitted)\n"
        "  --emit-asm <file>        Write assembly to <file> and continue (default: not emitted)\n"
        "  --std-path <dir>         Standard library directory (default: exe-relative / KLEP_STD_DIR)\n"
        "  --stop-after <stage>     Halt compilation after stage: hir, mir, ssa, asm\n"
        "  -h, --help               Show this help and exit\n"
        "  -v, --version            Show version and exit\n"
        "\n"
        "  Long options taking a value also accept '--option=<value>'.\n"
        "\n"
        "Debug options:\n"
        "  --emit-hir               Print HIR to stdout and continue\n"
        "  --emit-mir               Print MIR to stdout and continue\n"
        "\n"
        "Arguments:\n"
        "  <input.klep>             Klep source file to compile (required)\n",
        COMPILER_VERSIONING[0], COMPILER_VERSIONING[1], COMPILER_VERSIONING[2],
        SV_v_args(program_name), default_cc(), default_qbe()
    );
}


static void print_try_help(const SV program_name) {
    fprintf(stderr, "Try '" SV_format " --help' for more information.\n", SV_v_args(program_name));
}


static void print_version(void) {
    printf("Klep Compiler - version %u.%u.%u\n", COMPILER_VERSIONING[0], COMPILER_VERSIONING[1], COMPILER_VERSIONING[2]);
}


static const char* default_cc(void) {
    const char* cc = getenv("CC");
    return (cc && *cc) ? cc : "gcc";
}


static const char* default_qbe(void) {
    const char* qbe = getenv("QBE_BIN");
    return (qbe && *qbe) ? qbe : "qbe";
}


static bool match_long_opt(
    const SVList* restrict args_list,
    size_t* restrict i,
    const char* flag_name,
    const size_t flag_len,
    const SV program_name,
    SV* restrict out_val
) {
    const SV arg = args_list->array[*i];

    // --flag <val>
    if (SV_pv_cmp_eq(&arg, flag_name, flag_len)) {
        if (*i + 1 >= args_list->len) {
            fprintf(stderr, "Error: %s requires an argument.\n", flag_name);
            print_try_help(program_name);
            exit(1);
        }
        (*i)++;
        *out_val = args_list->array[*i];
        return true;
    }

    // --flag=<val>
    if (arg.len > flag_len && arg.start[flag_len] == '=') {
        const SV prefix = SV_lrslice_from_SV(&arg, 0, flag_len);
        if (SV_pv_cmp_eq(&prefix, flag_name, flag_len)) {
            *out_val = SV_lrslice_from_SV(&arg, flag_len + 1, arg.len - (flag_len + 1));
            return true;
        }
    }

    return false;
}


static bool find_char_forward(const SV sv, const char ch, size_t* out_idx) {
    for (size_t i = 0; i < sv.len; i++) {
        if (sv.start[i] == ch) {
            *out_idx = i;
            return true;
        }
    }
    return false;
}


static bool find_char_backward(const SV sv, const char ch, size_t* out_idx) {
    for (size_t i = sv.len; i > 0; i--) {
        if (sv.start[i - 1] == ch) {
            *out_idx = i - 1;
            return true;
        }
    }
    return false;
}


static LibSource parse_lib_source(const SV spec, const SV program_name) {
    size_t eq_idx = 0;
    if (!find_char_forward(spec, '=', &eq_idx)) {
        fprintf(stderr, "Error: Invalid --lib-source '" SV_format "'. Expected NAME@VERSION=SOURCE_DIRECTORY.\n", SV_v_args(spec));
        print_try_help(program_name);
        exit(1);
    }

    const SV left = SV_lrslice_from_SV(&spec, 0, eq_idx);
    const SV source_dir = SV_lrslice_from_SV(&spec, eq_idx + 1, spec.len - (eq_idx + 1));

    size_t at_idx = 0;
    if (!find_char_forward(left, '@', &at_idx)) {
        fprintf(stderr, "Error: Invalid --lib-source '" SV_format "'. Expected NAME@VERSION=SOURCE_DIRECTORY.\n", SV_v_args(spec));
        print_try_help(program_name);
        exit(1);
    }

    const SV name = SV_lrslice_from_SV(&left, 0, at_idx);
    const SV version = SV_lrslice_from_SV(&left, at_idx + 1, left.len - (at_idx + 1));

    if (name.len == 0 || version.len == 0 || source_dir.len == 0) {
        fprintf(stderr, "Error: Invalid --lib-source '" SV_format "'. NAME, VERSION, and SOURCE_DIRECTORY must be non-empty.\n", SV_v_args(spec));
        print_try_help(program_name);
        exit(1);
    }

    return (LibSource){
        .name = name,
        .version = version,
        .source_dir = source_dir,
    };
}


static LibVisibility parse_lib_visibility(const SV spec, const SV program_name) {
    size_t eq_idx = 0;
    if (!find_char_backward(spec, '=', &eq_idx)) {
        fprintf(stderr, "Error: Invalid --lib-visibility '" SV_format "'. Expected IMPORTER_DIRECTORY=NAME@VERSION.\n", SV_v_args(spec));
        print_try_help(program_name);
        exit(1);
    }

    const SV importer_dir = SV_lrslice_from_SV(&spec, 0, eq_idx);
    const SV right = SV_lrslice_from_SV(&spec, eq_idx + 1, spec.len - (eq_idx + 1));

    size_t at_idx = 0;
    if (!find_char_forward(right, '@', &at_idx)) {
        fprintf(stderr, "Error: Invalid --lib-visibility '" SV_format "'. Expected IMPORTER_DIRECTORY=NAME@VERSION.\n", SV_v_args(spec));
        print_try_help(program_name);
        exit(1);
    }

    const SV name = SV_lrslice_from_SV(&right, 0, at_idx);
    const SV version = SV_lrslice_from_SV(&right, at_idx + 1, right.len - (at_idx + 1));

    if (importer_dir.len == 0 || name.len == 0 || version.len == 0) {
        fprintf(stderr, "Error: Invalid --lib-visibility '" SV_format "'. IMPORTER_DIRECTORY, NAME, and VERSION must be non-empty.\n", SV_v_args(spec));
        print_try_help(program_name);
        exit(1);
    }

    return (LibVisibility){
        .importer_dir = importer_dir,
        .name = name,
        .version = version,
    };
}


static SV canonicalize_dir_sv(const SV raw_dir, const char* opt_name, const SV program_name) {
    char* buf = malloc(raw_dir.len + 1);
    if (buf == NULL) {
        perror("malloc");
        exit(1);
    }
    memcpy(buf, raw_dir.start, raw_dir.len);
    buf[raw_dir.len] = '\0';

    char* canon = path_canonicalize(buf);
    free(buf);

    if (canon == NULL) {
        fprintf(stderr, "Error: %s directory '" SV_format "' does not exist.\n", opt_name, SV_v_args(raw_dir));
        print_try_help(program_name);
        exit(1);
    }
    return SV_from_str(canon);
}


static void validate_lib_args(CompilerArgs* args, const SV program_name) {
    for (size_t i = 0; i < args->lib_sources.len; i++) {
        args->lib_sources.array[i].source_dir = canonicalize_dir_sv(
            args->lib_sources.array[i].source_dir, "--lib-source", program_name
        );
    }
    for (size_t i = 0; i < args->lib_visibilities.len; i++) {
        args->lib_visibilities.array[i].importer_dir = canonicalize_dir_sv(
            args->lib_visibilities.array[i].importer_dir, "--lib-visibility", program_name
        );
    }

    for (size_t i = 0; i < args->lib_sources.len; i++) {
        const LibSource a = args->lib_sources.array[i];
        for (size_t j = i + 1; j < args->lib_sources.len; j++) {
            const LibSource b = args->lib_sources.array[j];
            if (!SV_pp_cmp_eq(&a.name, &b.name)) {
                continue;
            }
            if (SV_pp_cmp_eq(&a.version, &b.version)) {
                fprintf(
                    stderr,
                    "Error: Duplicate --lib-source for '" SV_format "@" SV_format "'.\n",
                    SV_v_args(a.name), SV_v_args(a.version)
                );
                print_try_help(program_name);
                exit(1);
            }
            if (path_equal(a.source_dir, b.source_dir)) {
                fprintf(
                    stderr,
                    "Error: --lib-source for '" SV_format "@" SV_format "' and '" SV_format "@" SV_format "' share the same directory '" SV_format "'.\n",
                    SV_v_args(a.name), SV_v_args(a.version),
                    SV_v_args(b.name), SV_v_args(b.version),
                    SV_v_args(a.source_dir)
                );
                print_try_help(program_name);
                exit(1);
            }
        }
    }

    for (size_t i = 0; i < args->lib_visibilities.len; i++) {
        const LibVisibility vis = args->lib_visibilities.array[i];
        bool found_source = false;
        for (size_t j = 0; j < args->lib_sources.len; j++) {
            const LibSource src = args->lib_sources.array[j];
            if (SV_pp_cmp_eq(&vis.name, &src.name) && SV_pp_cmp_eq(&vis.version, &src.version)) {
                found_source = true;
                break;
            }
        }
        if (!found_source) {
            fprintf(
                stderr,
                "Error: --lib-visibility references '" SV_format "@" SV_format "', which has no matching --lib-source.\n",
                SV_v_args(vis.name), SV_v_args(vis.version)
            );
            print_try_help(program_name);
            exit(1);
        }
    }

    for (size_t i = 0; i < args->lib_visibilities.len; i++) {
        const LibVisibility a = args->lib_visibilities.array[i];
        for (size_t j = i + 1; j < args->lib_visibilities.len; j++) {
            const LibVisibility b = args->lib_visibilities.array[j];
            if (!SV_pp_cmp_eq(&a.name, &b.name) || SV_pp_cmp_eq(&a.version, &b.version)) {
                continue;
            }
            if (path_is_under(a.importer_dir, b.importer_dir) || path_is_under(b.importer_dir, a.importer_dir)) {
                fprintf(
                    stderr,
                    "Error: Overlapping --lib-visibility directories for '" SV_format "@" SV_format "' ('" SV_format "') and '" SV_format "@" SV_format "' ('" SV_format "').\n",
                    SV_v_args(a.name), SV_v_args(a.version), SV_v_args(a.importer_dir),
                    SV_v_args(b.name), SV_v_args(b.version), SV_v_args(b.importer_dir)
                );
                print_try_help(program_name);
                exit(1);
            }
        }
    }
}


CompilerArgs parse_args(const SVList* restrict args_list, const SV program_name) {
    const char* cc = default_cc();
    const char* qbe = default_qbe();
    CompilerArgs args = (CompilerArgs){
        .qbe_bin = SV_from_str(qbe),
#if defined(_WIN64)
        .qbe_target = SV_from_str_len("amd64_win", 9),
#endif
        .cc_bin = SV_from_str(cc),
    };

    if (args_list->len < 2) {
        fprintf(stderr, "Error: No input file specified.\n");
        print_try_help(program_name);
        exit(1);
    }

    for (size_t i = 1; i < args_list->len; i++) {
        SV arg = args_list->array[i];

        // --help / -h
        if (SV_pv_cmp_eq(&arg, "--help", 6) || SV_pv_cmp_eq(&arg, "-h", 2)) {
            print_usage(stdout, program_name);
            exit(0);
        }

        // --version / -v
        if (SV_pv_cmp_eq(&arg, "--version", 9) || SV_pv_cmp_eq(&arg, "-v", 2)) {
            print_version();
            exit(0);
        }

        // --output <file> / --output=<file>
        if (match_long_opt(args_list, &i, "--output", 8, program_name, &args.output_filename)) {
            args.output_provided = true;
            continue;
        }

        // -o <file>
        if (SV_pv_cmp_eq(&arg, "-o", 2)) {
            if (i + 1 >= args_list->len) {
                fprintf(stderr, "Error: -o requires an argument.\n");
                print_try_help(program_name);
                exit(1);
            }
            i++;
            args.output_filename = args_list->array[i];
            args.output_provided = true;
            continue;
        }

        // --emit-ssa <path> / --emit-ssa=<path>
        if (match_long_opt(args_list, &i, "--emit-ssa", 10, program_name, &args.emit_ssa_path)) {
            args.emit_ssa_provided = true;
            continue;
        }

        // --emit-asm <path> / --emit-asm=<path>
        if (match_long_opt(args_list, &i, "--emit-asm", 10, program_name, &args.emit_asm_path)) {
            args.emit_asm_provided = true;
            continue;
        }

        // --emit-hir
        if (SV_pv_cmp_eq(&arg, "--emit-hir", 10)) {
            args.emit_hir = true;
            continue;
        }

        // --emit-mir
        if (SV_pv_cmp_eq(&arg, "--emit-mir", 10)) {
            args.emit_mir = true;
            continue;
        }

        // --qbe-bin <path> / --qbe-bin=<path>
        if (match_long_opt(args_list, &i, "--qbe-bin", 9, program_name, &args.qbe_bin)) {
            continue;
        }

        // --cc-bin <path> / --cc-bin=<path>
        if (match_long_opt(args_list, &i, "--cc-bin", 8, program_name, &args.cc_bin)) {
            continue;
        }

        // --qbe-target <target> / --qbe-target=<target>
        if (match_long_opt(args_list, &i, "--qbe-target", 12, program_name, &args.qbe_target)) {
            continue;
        }

        // --cc-args <args> / --cc-args=<args>
        SV cc_arg = {0};
        if (match_long_opt(args_list, &i, "--cc-args", 9, program_name, &cc_arg)) {
            SVList_push(&args.cc_args, cc_arg);
            continue;
        }

        // --ld-args <args> / --ld-args=<args>
        SV ld_arg = {0};
        if (match_long_opt(args_list, &i, "--ld-args", 9, program_name, &ld_arg)) {
            SVList_push(&args.ld_args, ld_arg);
            continue;
        }

        // --lib-source <spec> / --lib-source=<spec>
        SV lib_source_spec = {0};
        if (match_long_opt(args_list, &i, "--lib-source", 12, program_name, &lib_source_spec)) {
            LibSourceList_push(&args.lib_sources, parse_lib_source(lib_source_spec, program_name));
            continue;
        }

        // --lib-visibility <spec> / --lib-visibility=<spec>
        SV lib_visibility_spec = {0};
        if (match_long_opt(args_list, &i, "--lib-visibility", 16, program_name, &lib_visibility_spec)) {
            LibVisibilityList_push(&args.lib_visibilities, parse_lib_visibility(lib_visibility_spec, program_name));
            continue;
        }

        // --keep-temps
        if (SV_pv_cmp_eq(&arg, "--keep-temps", 12)) {
            args.keep_temps = true;
            continue;
        }

        // --verbose
        if (SV_pv_cmp_eq(&arg, "--verbose", 9)) {
            args.verbose = true;
            continue;
        }

        // --std-path <dir> / --std-path=<dir>
        if (match_long_opt(args_list, &i, "--std-path", 10, program_name, &args.std_path)) {
            if (args.std_path.len == 0) {
                fprintf(stderr, "Error: --std-path requires a non-empty directory path.\n");
                print_try_help(program_name);
                exit(1);
            }
            args.std_path_provided = true;
            continue;
        }

        // --stop-after <stage> / --stop-after=<stage>
        SV stop_stage_sv = {0};
        if (match_long_opt(args_list, &i, "--stop-after", 12, program_name, &stop_stage_sv)) {
            if (SV_pv_cmp_eq(&stop_stage_sv, "hir", 3)) {
                args.stop_after = STOP_STAGE_HIR;
            } else if (SV_pv_cmp_eq(&stop_stage_sv, "mir", 3)) {
                args.stop_after = STOP_STAGE_MIR;
            } else if (SV_pv_cmp_eq(&stop_stage_sv, "ssa", 3)) {
                args.stop_after = STOP_STAGE_SSA;
            } else if (SV_pv_cmp_eq(&stop_stage_sv, "asm", 3)) {
                args.stop_after = STOP_STAGE_ASM;
            } else {
                fprintf(stderr, "Error: Unknown --stop-after stage '" SV_format "'. Expected hir, mir, ssa, or asm.\n", SV_v_args(stop_stage_sv));
                print_try_help(program_name);
                exit(1);
            }
            continue;
        }

        // if it starts with '-', it's an unknown flag
        if (arg.len > 0 && arg.start[0] == '-') {
            fprintf(stderr, "Error: Unknown option '" SV_format "'\n", SV_v_args(arg));
            print_try_help(program_name);
            exit(1);
        }

        // positional argument (input file)
        if (!args.input_provided) {
            args.input_filename = arg;
            args.raw_input_filename = arg.start;
            args.input_provided = true;
        } else {
            fprintf(stderr, "Error: Multiple input files not supported.\n");
            print_try_help(program_name);
            exit(1);
        }
    }

    // check that input file was provided
    if (!args.input_provided) {
        fprintf(stderr, "Error: No input file specified.\n");
        print_try_help(program_name);
        exit(1);
    }

    // // default output filename to input.out if not provided
    // if (!args.output_provided) {
    //
    //     // alloc for input_filename + ".out"
    //     // intentional memory leak, this name will be for the duration of the compilation
    //     char* output_buf = malloc(args.input_filename.len + 5);
    //     memcpy(output_buf, args.input_filename.start, args.input_filename.len);
    //     memcpy(output_buf + args.input_filename.len, ".out", 4);
    //     output_buf[args.input_filename.len + 4] = '\0';
    //
    //     args.output_filename = SV_from_str_len(output_buf, args.input_filename.len + 4);
    //     args.output_provided = true;
    // }

    validate_lib_args(&args, program_name);

    return args;
}


void free_args(CompilerArgs* args) {
    if (args == NULL) {
        return;
    }
    SVList_free(&args->cc_args);
    SVList_free(&args->ld_args);
    for (size_t i = 0; i < args->lib_sources.len; i++) {
        free((void*)args->lib_sources.array[i].source_dir.start);
    }
    for (size_t i = 0; i < args->lib_visibilities.len; i++) {
        free((void*)args->lib_visibilities.array[i].importer_dir.start);
    }
    LibSourceList_free(&args->lib_sources);
    LibVisibilityList_free(&args->lib_visibilities);
    args->cc_args = (SVList){0};
    args->ld_args = (SVList){0};
    args->lib_sources = (LibSourceList){0};
    args->lib_visibilities = (LibVisibilityList){0};
}



