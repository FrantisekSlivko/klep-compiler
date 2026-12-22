# `std::io`

Standard input/output streams, formatted writing and printing, and line input (`std/std/io.klep`).

```klep
import std::io;
// or selectively:
import std::io::{IoError, WriteToken, PrintToken, stdout, stderr, write, print, println, flush, read_line, result};
// or wildcard:
import std::io::{*};
```

## Types

### `FILE`

```klep
extern type FILE;
```

Opaque C `FILE` stream handle. Standard stream handles (`stdin()`, `stdout()`, `stderr()`) are borrowed as `MutRef<FILE>`.

### `IoError`

```klep
enum IoError {
    NotFound,
    PermissionDenied,
    AlreadyExists,
    InvalidInput,
    IsADirectory,
    IoError,
    OutOfMemory
}
```

Unified I/O error enum shared across `std::io` and `std::fs`:

| Variant | Mapped From / Condition |
| --- | --- |
| `NotFound` | `ENOENT`, `ENOTDIR` |
| `PermissionDenied` | `EACCES`, `EPERM` |
| `AlreadyExists` | `EEXIST` |
| `InvalidInput` | `EINVAL`, `ENAMETOOLONG`, empty path, interior NUL byte in path, invalid UTF-8 path (Windows), or null/closed `FILE` handle |
| `IsADirectory` | `EISDIR` or opening a directory |
| `IoError` | Other I/O or stream errors |
| `OutOfMemory` | `ENOMEM` or `malloc`/`realloc` allocation failure |

### `WriteToken`

```klep
@discard
struct WriteToken {
    MutRef<FILE> _file;
    Int32 _err;
}
```

Sticky-error token returned by `write` overloads to enable method chaining and `write!(...)` fold calls while preserving the first non-zero error code. Because it is marked `@discard`, callers do not need to bind or consume the return value of `write(...)` or `write!(...)`, or they can call `.result()` (`Result<Unit, IoError> result(WriteToken token)`) at the end of a chain.

### `PrintToken`

```klep
@discard
struct PrintToken {
    Int32 _err;
}
```

Sticky-error token returned by `print` and `println` overloads to enable method chaining and `print!(...)` fold calls while preserving the first non-zero error code. Because it is marked `@discard`, callers do not need to bind or consume the return value, or they can call `.result()` (`Result<Unit, IoError> result(PrintToken token)`) to inspect errors.

## Stream Accessors & Flushing

| Function | Signature | Description |
| --- | --- | --- |
| `stdin` | `MutRef<FILE> stdin()` | Returns a mutable reference to standard input. |
| `stdout` | `MutRef<FILE> stdout()` | Returns a mutable reference to standard output. |
| `stderr` | `MutRef<FILE> stderr()` | Returns a mutable reference to standard error. |
| `flush` | `Result<Unit, IoError> flush(MutRef<FILE> file)` | Flushes buffered output on `file`, returning `IoError::InvalidInput` if the underlying `FILE*` is null. |

## Writing to a Stream (`write` / `write!`)

`write` formats values to an arbitrary `MutRef<FILE>` stream and returns a `WriteToken` so calls can be chained or used with Klep's fold-call syntax `write!(stream, ...)`. Any write error (`fwrite` short write, `ferror`, `fprintf < 0`, or null `FILE*`) is stored in `WriteToken`; subsequent chained calls short-circuit and preserve the first error. Call `.result()` on the final `WriteToken` to obtain `Result<Unit, IoError>`.

### Overloads

Two sets of overloads exist for every supported type `T` (`Slice<Char>`, `Char`, `Bool`, `Int8`, `Int16`, `Int32`, `Int64`, `Uint8`, `Uint16`, `Uint32`, `Uint64`, `Float32`, `Float64`), plus a 0-argument `WriteToken write(bound MutRef<FILE> file)` identity overload:

- `WriteToken write(bound MutRef<FILE> file, T val)` — writes `val` to `file` and returns a `WriteToken`.
- `WriteToken write(WriteToken token, T val)` — writes `val` if `token._err == 0`, or short-circuits and returns `token` preserving the first error.
- `Result<Unit, IoError> result(WriteToken token)` — converts `token` into `Result::Ok(Unit)` or `Result::Err(IoError)`.

Note: `Array<Char, N>` and `List<Char>` implicitly convert to `Slice<Char>`, so they can be passed directly to `write` and `write!`. Empty slices are a safe no-op on valid streams, and return `IoError::InvalidInput` on a null `FILE*`. Floating-point values are formatted using C `fprintf(file, "%f", val)`.

```klep
import std::io::{stdout, stderr, write, flush, result, FILE};

Int main() {
    MutRef<FILE> out = stdout();
    MutRef<FILE> err = stderr();

    write!(out, "x = ", 42, ", ok = ", true, '\n').result();
    flush(out);

    write!(err, "err:", 99, '\n');
    flush(err);
    return 0;
}
```

## Printing to `stdout` (`print` / `print!` / `println`)

`print` writes to `stdout()` and returns a `PrintToken`. Two sets of overloads exist for every supported type `T` (`Slice<Char>`, `Char`, `Bool`, `Int8`, `Int16`, `Int32`, `Int64`, `Uint8`, `Uint16`, `Uint32`, `Uint64`, `Float32`, `Float64`):

- `PrintToken print(T val)` — writes `val` to `stdout()` and returns a new `PrintToken`.
- `PrintToken print(PrintToken token, T val)` — writes `val` to `stdout()` if `token._err == 0`, or short-circuits and returns `token` (used by `print!(...)` fold calls and chaining).
- `Result<Unit, IoError> result(PrintToken token)` — converts `token` into `Result::Ok(Unit)` or `Result::Err(IoError)`.

### `println`

```klep
generic PrintToken println<T>(T v)
```

Writes `v` to `stdout()` via `print(v)` followed by `'\n'`, returning a `PrintToken` (which can be discarded or inspected with `.result()`). Works for any type `T` supported by a `print` overload.

```klep
import std::io::{print, println, result};

Int main() {
    print!("value: ", 42, '\n').result();
    println(42);
    return 0;
}
```

## Reading Input

### `read_line`

```klep
Result<Option<List<Char>>, IoError> read_line()
```

Reads a single line from `stdin`:

- Reads characters up to and including `'\n'` or `EOF`.
- Strips a trailing `\r\n` or `\n` if present.
- Returns `Result::Ok(Option::None)` if `EOF` is reached with zero bytes read.
- Returns `Result::Err(IoError::OutOfMemory)` on allocation failure, or `Result::Err(IoError)` on a stream read error (`ferror(stdin)`).
- Returns `Result::Ok(Option::Some(List<Char>))` containing the line contents otherwise (an empty `List<Char>` for a blank line containing only `'\n'`).

```klep
import std::io::{read_line, println};

Int main() {
    match read_line() {
        Result::Ok(opt) => {
            match opt {
                Option::Some(line) => {
                    println(line);
                }
                Option::None => {
                    println("EOF");
                }
            }
        }
        Result::Err(_) => {
            println("read error");
        }
    }
    return 0;
}
```
