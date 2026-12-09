# klep compiler

**Klep** is a statically typed programming language and multi-stage SSA compiler written in C targeting the [QBE](https://c9x.me) compiler backend.

The project is actively developed and includes a growing language implementation with regression-tested support for generics, overloads, enums, pattern matching, modules, references, and multiple IR stages.


The repository contains golden tests covering successful compilation, runtime execution, compiler diagnostics, and IR generation.


## Architecture
- Frontend & IR: Emits SSA HIR directly during parsing without building an AST or resolving types.
- HIR Analysis: Type inference on temporals and stack slot materialization for address taken or oversized values.
- Middle-End: Progressive lowering from SSA HIR to SSA MIR with static type checking and lazy monomorphization for generics.
- Backend: Lowers verified SSA MIR to QBE IR.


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
QBE IR
  ↓
Machine Code
```

## Language Features

- Structs
- Enums with payloads
- Pattern matching
- References and mutable references
- Arrays and slices
- Modules and imports
- Function overloading
- Generic functions and types
- Method-style calls
- Type inference
- Basic C FFI (`extern` functions for primitives/references and opaque `extern type` declarations)


## Current Status

Implemented and tested:

- Modules and imports
- Generic types and functions
- Function overloading
- Method-style calls
- Structs
- References and mutable references
- Arrays and slices
- Enums with payloads
- Pattern matching
- Type inference
- Monomorphization
- HIR generation
- MIR generation
- Basic C FFI (`extern` functions for primitives/references and opaque `extern type` declarations)
- Golden test suite covering runtime, diagnostics, and IR output

## Roadmap

- Complete QBE backend coverage
- RAII verification pass
- Additional built-in collection functionality
- Create a standard library
- Improved extern interoperability
- Better diagnostics

## usage

```text
Usage: klep [options] <input.klep>

Options:
  -o, --output <file>   Output executable path (default: a.out)
  --cc-bin <path>       C compiler binary (default: gcc)
  --cc-args <args>      Extra C compiler args, shell-split before -o; repeating overwrites (default: none)
  --qbe-bin <path>      QBE binary (default: qbe)
  --qbe-target <name>   QBE target, see 'qbe -h' (default: platform default)
  --emit-ssa <file>     Write QBE SSA IR to <file> and continue (default: not emitted)
  --emit-asm <file>     Write assembly to <file> and continue (default: not emitted)
  -h, --help            Show this help and exit
  -v, --version         Show version and exit

  Long options taking a value also accept '--option=<value>'.

Debug options:
  --emit-hir            Print HIR to stdout and continue
  --emit-mir            Print MIR to stdout and continue

Arguments:
  <input.klep>          Klep source file to compile (required)
```

example of cross-platform compilation:
```shell
klep programs/out_test.klep --cc-bin="x86_64-w64-mingw32-cc" --qbe-target="amd64_win" -o out.exe
```

## example program
> Prints 'Hello World!' and returns with exit number 26.

```
struct A {
    Int v1;
    Int v2;
}

Int add(Int a, Int b) {
    return a + b;
}

Int add(Ref<A> a) {
    return a.v1 + a.v2;
}

Int main() {
    Int v1 = 5;
    Int v2 = v1 + 3;
    Int res = add(v1, v2);

    A s1 = new A { v1=1, v2=2 };
    Ref<A> s2 = s1;
    Int res1 = add(s1);

    Slice<Char> str = "Hello World!\n";
    print_str(str);

    Int i = 0;
    while i < 10 {
        i += 1;
    }
    return i + res + res1;
}

generic Void print_str<T>(T str) {
    Uint c_index = 0;
    while c_index < str.len {
        putc(str[c_index]);
        c_index += 1;
    }
}


extern void putchar(char c)
    into
    Void putc(Char c);

```

--- 

See `LANG.md` for language specification.
