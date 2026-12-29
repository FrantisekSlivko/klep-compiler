# Klep Compiler
[![CI](https://github.com/FrantisekSlivko/klep-compiler/actions/workflows/ci.yml/badge.svg)](https://github.com/FrantisekSlivko/klep-compiler/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![SSA](https://img.shields.io/badge/IR-SSA-blue)](https://en.wikipedia.org/wiki/Static_single-assignment_form)
[![Backend](https://img.shields.io/badge/backend-QBE-purple.svg)](https://c9x.me/compile/)
[![Build System](https://img.shields.io/badge/build-CMake-blue.svg)](https://cmake.org/)

**Klep** is a statically typed programming language and multi-stage SSA compiler written in C targeting the [QBE](https://c9x.me) compiler backend.

The project is actively developed and includes a growing language implementation with regression-tested support for generics, overloads, enums, pattern matching, modules, references, ownership/RAII, borrow checking, and multiple IR stages.


The repository contains golden tests covering successful compilation, runtime execution, compiler diagnostics, and IR generation.


See [`LANG.md`](LANG.md) for language specification.

See [`docs/std/README.md`](docs/std/README.md) for standard library documentation.


## Architecture
- Frontend & IR: Emits SSA HIR directly during parsing without building an AST or resolving types.
- HIR Analysis: Type inference on temporals and stack slot materialization for address taken or oversized values.
- Middle-End: Progressive lowering from SSA HIR to SSA MIR with static type checking and lazy monomorphization for generics.
- RAII & Borrow Checking: Per-function MIR pass (`raii_borrow_check.c`) performing forward dataflow ownership/drop-flag analysis and flow-sensitive NLL borrow checking (reference exclusivity, reborrows, and `bound` lifetimes).
- Backend: Lowers verified SSA MIR to QBE IR.

### Compiler internal memory management
- uses process-lifetime allocation for most internal data structures
- simplifies development and internal complexity, with minimal drawbacks for short-lived compiler process
- release builds use mimalloc for better allocation performance


## Compiler Pipeline

```text
Source
  ↓
Tokenizer
  ↓
Parser
  ↓
SSA HIR
  ↓
Type Inference
  ↓
Type Checking
  ↓
SSA MIR
  ↓
Monomorphization
  ↓
RAII & Borrow Checking
  ↓
QBE IR
  ↓
QBE
  ↓
Assembly
  ↓
C compiler / Assembler / Linker
  ↓
Executable
```

## Language Features

- Structs
- Enums with payloads
- Pattern matching
- References and mutable references
- Ownership and RAII (automatic drops and `Box<T>` heap ownership)
- Flow-sensitive borrow checking (NLL reference exclusivity, reborrows, and `bound` lifetimes)
- Arrays and slices
- Modules and imports
- Function overloading
- Generic functions and types
- Method-style calls
- Type inference
- Basic C FFI (`extern` functions for primitives/references and opaque `extern type` declarations)


## Current Status

Implemented and tested:

- Modules and imports (module, selective, and wildcard)
- Generic types and functions
- Function overloading (specificity-based resolution)
- Method-style calls (UFCS) and fold calls (`fn!(...)`)
- Structs (including empty structs) and enums with payloads
- Type attributes (`@discard`, `@must_use`)
- Pattern matching (`match` and `match mut`)
- Ownership, RAII drops (with drop flags), and `Box<T>` heap ownership
- Flow-sensitive NLL borrow checking (reference exclusivity, reborrows, and `bound` lifetimes)
- References (`Ref`, `MutRef`) and slices (`Slice`, `MutSlice`)
- `Array<T, const N>` and `List<T>` (`push`, `pop`, `clear`, `reserve`) with runtime bounds checking
- Implicit casts (widening, constant narrowing, mutability, and container-to-slice)
- Type inference and auto-ref / auto-deref
- Monomorphization
- HIR generation
- MIR generation
- QBE IR generation (including RAII drop lowering)
- Basic C FFI (`extern` functions for primitives/references and opaque `extern type` declarations)
- Built-in `print` overloads and basic standard I/O (`std/base.klep`: `FILE`, `stdin`, `stdout`, `stderr`, `flush`) — see [`docs/std/README.md`](docs/std/README.md)
- Golden test suite covering runtime, diagnostics, and IR output

## Roadmap

- Additional built-in collection functionality
- Expand the standard library
- Improved extern interoperability
- Better diagnostics
- More borrow checker testing

## Building

### Requirements

- C23-compatible C compiler
- CMake 3.16 or newer
- QBE
- Python 3 (for tests)
- mimalloc (optional but recommended for Release builds)

### Build

#### Compiler

```bash
cmake -S compiler -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

#### CLI (`klep`)

Requires `klepc` to be built first (or available on `PATH`) and the `cli/deps/tomlc17` submodule initialized:

```bash
git submodule update --init --recursive
cmake -S cli -B cli/build
cmake --build cli/build
```

> Note: If `klepc` was built with AddressSanitizer/LeakSanitizer enabled, run the CLI build step with `ASAN_OPTIONS=detect_leaks=0 cmake --build cli/build`.

The compiled `klep` binary is written to `bin/klep`. Run it with:

```bash
./bin/klep
```

### Running Tests
```bash
ctest --test-dir build --output-on-failure
```

## usage

```text
Klep compiler 0.1.0

Usage: klepc [options] <input.klep>

Options:
  -o, --output <file>      Output executable path (default: a.out)
  --cc-bin <path>          C compiler binary (default: gcc)
  --cc-args <args>         Extra C compiler args, shell-split at end; repeating appends (default: none)
  --ld-args <args>         Extra linker args, shell-split at end of link; repeating appends (default: none)
  --lib-source <spec>      Map library 'NAME@VERSION=SOURCE_DIRECTORY'; repeating appends
  --lib-visibility <spec>  Allow library 'IMPORTER_DIRECTORY=NAME@VERSION'; repeating appends
  --keep-temps             Keep temporary stdlib object file and print its path
  --verbose                Print all executed commands
  --qbe-bin <path>         QBE binary (default: qbe)
  --qbe-target <name>      QBE target, see 'qbe -h' (default: platform default)
  --emit-ssa <file>        Write QBE SSA IR to <file> and continue (default: not emitted)
  --emit-asm <file>        Write assembly to <file> and continue (default: not emitted)
  --std-path <dir>         Standard library directory (default: exe-relative / KLEP_STD_DIR)
  --stop-after <stage>     Halt compilation after stage: hir, mir, ssa, asm
  -h, --help               Show this help and exit
  -v, --version            Show version and exit

  Long options taking a value also accept '--option=<value>'.

Debug options:
  --emit-hir               Print HIR to stdout and continue
  --emit-mir               Print MIR to stdout and continue

Arguments:
  <input.klep>             Klep source file to compile (required)

```

example of cross-platform compilation:
```shell
klepc programs/out_test.klep --cc-bin="x86_64-w64-mingw32-cc" --qbe-target="amd64_win" -o out.exe
```

## example program
> Computes squared lengths for a list of optional 2D vectors using structs, generic enums, pattern matching, UFCS overloads, and `print!` (also in `programs/readme_example.klep`).

```klep
import std::io::{*};

struct Vec2 {
    Int32 x;
    Int32 y;
}

// base type
/* 
generic enum Option<T> {
    None,
    Some(T)
}
*/

Int32 dot(Ref<Vec2> a, Ref<Vec2> b) {
    return a.x * b.x + a.y * b.y;
}

Int32 dot(Ref<Vec2> v) {
    return v.dot(v);
}

Int main() {
    Vec2 origin = new Vec2 { x = 3, y = 4 };
    mut List<Option<Vec2>> items = [
        new Option::Some(origin),
        new Option::None,
        new Option::Some(new Vec2 { x = 1, y = 2 })
    ];
    items.push(new Option::Some(new Vec2 { x = 5, y = 0 }));

    mut Uint i = 0;
    while i < items.len {
        match items[i] {
            Option::Some(v) => {
                print!("item ", i, ": |v|^2 = ", v.dot(), "\n");
            }
            Option::None => {
                print!("item ", i, ": empty\n");
            }
        }
        i += 1;
    }

    return 0;
}
```


## Use of AI Tools

AI tools were used as a development aid for design discussions, documentation review, and generation of test cases and source code.
All AI-generated output was reviewed, modified where necessary, and validated by the author.
All language design decisions and compiler architecture were made by the author.
