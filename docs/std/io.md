# `std::io`

Standard input/output streams, formatted writing and printing, and line input (`std/std/io.klep`).

```klep
import std::io;
// or selectively:
import std::io::{stdout, stderr, write, print, println, flush, read_line};
// or wildcard:
import std::io::{*};
```

## Types

### `FILE`

```klep
extern type FILE;
```

Opaque C `FILE` stream handle. Standard stream handles (`stdin()`, `stdout()`, `stderr()`) are borrowed as `MutRef<FILE>`.

### `PrintToken`

```klep
@discard
struct PrintToken {}
```

Zero-sized token returned by `print` overloads to enable method chaining and `print!(...)` fold calls. Because it is marked `@discard`, callers do not need to bind or consume the return value of `print(...)` or `print!(...)`.

## Stream Accessors & Flushing

| Function | Signature | Description |
| --- | --- | --- |
| `stdin` | `MutRef<FILE> stdin()` | Returns a mutable reference to standard input. |
| `stdout` | `MutRef<FILE> stdout()` | Returns a mutable reference to standard output. |
| `stderr` | `MutRef<FILE> stderr()` | Returns a mutable reference to standard error. |
| `flush` | `Void flush(MutRef<FILE> file)` | Flushes buffered output on `file` (no-op if underlying `FILE*` is null). |

## Writing to a Stream (`write` / `write!`)

`write` formats values to an arbitrary `MutRef<FILE>` stream and returns the same `MutRef<FILE>` so calls can be chained or used with Klep's fold-call syntax `write!(stream, ...)`.

### Overloads

- `MutRef<FILE> write(MutRef<FILE> file)` (no-op identity overload)
- `MutRef<FILE> write(MutRef<FILE> file, Slice<Char> val)` (empty slices are a safe no-op)
- `MutRef<FILE> write(MutRef<FILE> file, Char val)`
- `MutRef<FILE> write(MutRef<FILE> file, Bool val)` (writes `"true"` or `"false"`)
- `MutRef<FILE> write(MutRef<FILE> file, Int8 val)`
- `MutRef<FILE> write(MutRef<FILE> file, Int16 val)`
- `MutRef<FILE> write(MutRef<FILE> file, Int32 val)`
- `MutRef<FILE> write(MutRef<FILE> file, Int64 val)`
- `MutRef<FILE> write(MutRef<FILE> file, Uint8 val)`
- `MutRef<FILE> write(MutRef<FILE> file, Uint16 val)`
- `MutRef<FILE> write(MutRef<FILE> file, Uint32 val)`
- `MutRef<FILE> write(MutRef<FILE> file, Uint64 val)`
- `MutRef<FILE> write(MutRef<FILE> file, Float32 val)`
- `MutRef<FILE> write(MutRef<FILE> file, Float64 val)`

Note: `Array<Char, N>` and `List<Char>` implicitly convert to `Slice<Char>`, so they can be passed directly to `write` and `write!`. Floating-point values are formatted using C `fprintf(file, "%f", val)`.

```klep
import std::io::{stdout, stderr, write, flush, FILE};

Int main() {
    MutRef<FILE> out = stdout();
    MutRef<FILE> err = stderr();

    write!(out, "x = ", 42, ", ok = ", true, '\n');
    flush(out);

    write!(err, "err:", 99, '\n');
    flush(err);
    return 0;
}
```

## Printing to `stdout` (`print` / `print!` / `println`)

`print` writes to `stdout()` and returns a `PrintToken`. Two sets of overloads exist for every supported type `T` (`Slice<Char>`, `Char`, `Bool`, `Int8`, `Int16`, `Int32`, `Int64`, `Uint8`, `Uint16`, `Uint32`, `Uint64`, `Float32`, `Float64`):

- `PrintToken print(T val)` — writes `val` to `stdout()` and returns a new `PrintToken`.
- `PrintToken print(PrintToken token, T val)` — writes `val` to `stdout()` and returns `token` (used by `print!(...)` fold calls and chaining).

### `println`

```klep
generic Void println<T>(T v)
```

Writes `v` to `stdout()` via `print(v)` followed by `'\n'`. Works for any type `T` supported by a `print` overload.

```klep
import std::io::{print, println};

Int main() {
    print!("value: ", 42, '\n');
    println(42);
    return 0;
}
```

## Reading Input

### `read_line`

```klep
Option<List<Char>> read_line()
```

Reads a single line from `stdin`:

- Reads characters up to and including `'\n'` or `EOF`.
- Strips a trailing `\r\n` or `\n` if present.
- Returns `Option::None` if `EOF` is reached with zero bytes read, if a stream read error (`ferror(stdin)`) occurs, or on allocation failure.
- Returns `Option::Some(List<Char>)` containing the line contents otherwise (an empty `List<Char>` for a blank line containing only `'\n'`).

```klep
import std::io::{read_line, println};

Int main() {
    match read_line() {
        Option::Some(line) => {
            println(line);
        }
        Option::None => {
            println("EOF");
        }
    }
    return 0;
}
```
