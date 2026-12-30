# AGENTS.md

Guidelines for working in the KlepCompiler repository.

## Session Startup

At the start of every new session, always inform the user that `AGENTS.md` was loaded.

## Rule for Finding Compiler Bugs

Whenever you encounter or uncover a bug or error in the compiler (including adjacent bugs found while investigating something else):

1. **Judge against `LANG.md`** — verify whether the behavior is allowed or forbidden by the language specification before treating it as a compiler bug.
2. **Report it** — clearly state the location (file/line/function), symptom, root cause, and impact in your response.
3. **Record it in `docs/compiler-bugs.md`** — keep the bug log up to date (currently contains only `# Known Compiler Bugs` with no open bugs; add `Open` and `Fixed` sections as entries are recorded):
   - Open bugs (location, symptom, trigger, root cause if known, any workaround)
   - Fixed bugs (root cause, fix summary, regression test path)
4. **Write a regression test when fixing** — add a focused test under `tests/compiler/golden/` (e.g., `run/<category>/<name>.{klep,expected}`) covering the exact failure mode.

## Repository Layout

- `LANG.md` — Language specification (source of truth for semantics).
- `compiler/` — C23 multi-stage SSA compiler (`klepc`) targeting QBE.
  - `compiler/src/passes/parser/` — Tokenizer/parser emitting SSA HIR directly (no AST).
  - `compiler/src/typecompletion.c`, `compiler/src/typeresolve/` — Type table completion & resolution.
  - `compiler/src/passes/typeinference/` — HIR type inference & temporal resolution.
  - `compiler/src/passes/variable_storage_promotion/` — Determines which temporals are promoted to stack storage (`ALLOC` → `PTR`).
  - `compiler/src/passes/typechecking/` — HIR → MIR lowering & type checking.
  - `compiler/src/passes/raii_borrow_check/` — Ownership, drop flags, and NLL borrow checking.
  - `compiler/src/passes/qbe/` — MIR → QBE IR codegen.
- `cli/` — The `klep` CLI written in Klep (depends on `klepc` and `cli/deps/tomlc17`).
- `std/` — Klep standard library (`docs/std/` has module docs).
- `tests/compiler/golden/` — Golden test suite: `errors`, `hir`, `mir`, `multifile`, `run`, `ssa`.
- `docs/compiler-bugs.md` — Living record of discovered and fixed compiler bugs.

## Build & Test

### Building

- Full debug build (compiler + CLI): `./build-debug.sh`
- Full release build (compiler + CLI): `./build-release.sh`
- Rebuild compiler only (incremental):
  ```bash
  cmake --build compiler/cmake-build-debug --parallel
  ```
- Output binaries are placed in `bin/` (`bin/klepc`, `bin/klep`).
- Debug builds use AddressSanitizer, LeakSanitizer, and UndefinedBehaviorSanitizer (`-fsanitize=address,undefined`); run `klepc` (and CLI builds using it) with:
  ```bash
  ASAN_OPTIONS=detect_leaks=0 ...
  ```

### Running Tests

- Run the full compiler test suite in parallel (serial runs can exceed short timeouts):
  ```bash
  ASAN_OPTIONS=detect_leaks=0 ctest -j8 --test-dir compiler/cmake-build-debug --output-on-failure
  ```
- Filter to specific tests with `-R`:
  ```bash
  ASAN_OPTIONS=detect_leaks=0 ctest --test-dir compiler/cmake-build-debug -R '<pattern>' --output-on-failure
  ```
- When updating `tests/compiler/golden/hir/*.expected`, inspect the full diff first to ensure only expected changes occurred (e.g., `binds:` lines).
- When writing new `tests/compiler/golden/run/` tests that use `print!`, include `import std::io::{*};`.

### Useful Compiler Inspection Flags

- `--emit-hir` / `--emit-mir` — print HIR / MIR to stdout and continue.
- `--emit-ssa <file>` / `--emit-asm <file>` — write QBE SSA IR / assembly to a file.
- `--stop-after <stage>` — halt after `hir`, `mir`, `ssa`, or `asm`.
- `--verbose` — print all executed commands.
- `--keep-temps` — keep the temporary stdlib object file and print its path.

## Compiler Architecture & Conventions

- **Pipeline**: Source → Tokenizer → Parser (SSA HIR) → Type Inference → Variable Storage Promotion → Type Checking / Lowering (SSA MIR) → Monomorphization → RAII & Borrow Check → QBE IR → QBE → ASM → CC/Linker.
- **Memory management**: Most internal compiler data structures use process-lifetime allocation; release builds optionally link `libmimalloc.a` if found (otherwise built without it).
- **Dynamic array safety**: Do **not** hold raw pointers into dynamic `*_LIST` arrays (e.g., `nct.enums.array[...]`, `nct.structs.array[...]`) across calls that may push and `realloc` them (such as `resolve_tc_type_no_layout`). Re-fetch by index after such calls.
- **Parser SSA invariants (`compiler/src/passes/parser/parser.c`)**:
  - `P_get_if_stmt` returns `bool` indicating whether all branches terminate; propagate this through `else if` chains and avoid emitting `JUMP` from terminated blocks.
  - `P_get_while_stmt` resolves `header_temp_bindings` by matching `pre_header_bindings` by identifier (not by loop index) and substitutes placeholders with `pre_header_bindings` when there is no fallthrough backedge.
  - `P_get_code_section` removes popped scope variables from the block's SSA bindings so sibling branches declaring the same name with different types are not merged into invalid `PHI`s.
- **Reverse loop in `typeinference.c`**: The instruction loop walks in reverse (`instr_nth-- > 0`), so `instr_nth = instr_nth + 1;` intentionally re-processes a rewritten instruction.

## Git & Editing Notes

- Follow existing C23 style and patterns in the surrounding file; keep changes minimal and focused.
- `klepc` compiles with strict warnings (`-Wall -Wextra -Werror -Wpedantic`, `-Werror=missing-field-initializers`, and `-Wnewline-eof` on Clang); keep edits warning-free.
