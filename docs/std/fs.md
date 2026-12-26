# `std::fs`

Filesystem error types, whole-file path helpers, and handle-based file I/O (`std/std/fs.klep`).

```klep
import std::fs;
// or selectively:
import std::io::{IoError};
import std::fs::{OpenMode, File, open, close, read_to_string, write_file};
// or wildcard:
import std::fs::{*};
```

## Types

All fallible `std::fs` operations return `Result<T, IoError>` using `std::io::IoError` and `Unit` from the standard prelude (`std/base.klep`). See [`std::io`](./io.md) for the `IoError` variants (including `OutOfMemory`).

### `OpenMode`

```klep
enum OpenMode {
    Read,
    Write,
    Append,
    ReadWrite
}
```

All modes open files in binary mode:

| Variant | C `fopen` Mode | Behavior |
| --- | --- | --- |
| `Read` | `"rb"` | Opens an existing file for reading. |
| `Write` | `"wb"` | Creates a new file or truncates an existing file for writing. |
| `Append` | `"ab"` | Opens for appending at EOF, creating the file if it does not exist. |
| `ReadWrite` | `"r+b"` | Opens an existing file for both reading and writing. |

### `File`

```klep
struct File {
    Uint64 _handle;
}
```

Handle to an open file stream. `File` does **not** automatically close on drop; callers must explicitly call `close(f)` when finished. Calling `close(f)` sets `_handle` to `0`, and any subsequent handle operation (`read_bytes`, `read_to_string`, `read_line`, `write_bytes`, `write_str`, `flush`, `close`) returns `Result::Err(IoError::InvalidInput)`.

## Whole-File Path Helpers

All path-taking functions accept `Slice<Char>` (which `Array<Char, N>` and `List<Char>` convert to implicitly). Empty paths or paths containing interior `'\0'` bytes return `Result::Err(IoError::InvalidInput)` (or `false` for `exists`).

| Function | Signature | Description |
| --- | --- | --- |
| `read_bytes` | `Result<List<Uint8>, IoError> read_bytes(Slice<Char> path)` | Reads the entire file into a byte list. |
| `read_to_string` | `Result<List<Char>, IoError> read_to_string(Slice<Char> path)` | Reads the entire file into a `List<Char>`. |
| `write_bytes` | `Result<Unit, IoError> write_bytes(Slice<Char> path, Slice<Uint8> data)` | Creates or truncates `path` and writes all bytes in `data`. |
| `write_file` | `Result<Unit, IoError> write_file(Slice<Char> path, Slice<Char> content)` | Creates or truncates `path` and writes `content`. |
| `append_file` | `Result<Unit, IoError> append_file(Slice<Char> path, Slice<Char> content)` | Appends `content` to `path`, creating the file if needed. |
| `exists` | `Bool exists(Slice<Char> path)` | Returns `true` if `stat` succeeds on `path`, `false` otherwise (including empty paths). |
| `remove_file` | `Result<Unit, IoError> remove_file(Slice<Char> path)` | Deletes the file at `path`. |

## Directory & Metadata Operations

| Function | Signature | Description |
| --- | --- | --- |
| `create_dir` | `Result<Unit, IoError> create_dir(Slice<Char> path)` | Creates a single directory at `path`. |
| `create_dir_all` | `Result<Unit, IoError> create_dir_all(Slice<Char> path)` | Recursively creates `path` and all missing parent directories; succeeds if `path` is already a directory. |
| `is_dir` | `Bool is_dir(Slice<Char> path)` | Returns `true` if `path` exists and is a directory. |
| `is_file` | `Bool is_file(Slice<Char> path)` | Returns `true` if `path` exists and is a regular file. |
| `read_dir` | `Result<List<List<Char>>, IoError> read_dir(Slice<Char> path)` | Lists entry names inside directory `path` (excluding `.` and `..`). |
| `current_dir` | `Result<List<Char>, IoError> current_dir()` | Returns the current working directory. |
| `modified_time` | `Result<Uint64, IoError> modified_time(Slice<Char> path)` | Returns the last modification timestamp of `path` in Unix epoch seconds. |

### Whole-File Example

```klep
import std::io::{println};
import std::fs::{*};

Int main() {
    Slice<Char> path = "example.txt";

    match write_file(path, "hello") {
        Result::Ok(_) => {},
        Result::Err(e) => { return 1; },
    }
    append_file(path, " world");

    match read_to_string(path) {
        Result::Ok(text) => { println(text); },
        Result::Err(e) => { println("read failed"); },
    }

    if exists(path) {
        remove_file(path);
    }
    return 0;
}
```

## Handle-Based Operations

| Function | Signature | Description |
| --- | --- | --- |
| `open` | `Result<File, IoError> open(Slice<Char> path, OpenMode mode)` | Opens `path` in binary `mode`. Returns `IoError::IsADirectory` if `path` is a directory. |
| `read_bytes` | `Result<List<Uint8>, IoError> read_bytes(MutRef<File> file, Uint32 max_bytes)` | Reads up to `max_bytes` bytes from `file`. |
| `read_to_string` | `Result<List<Char>, IoError> read_to_string(MutRef<File> file)` | Reads from the current position to EOF in 4096-byte chunks into a `List<Char>`. |
| `read_line` | `Result<Option<List<Char>>, IoError> read_line(MutRef<File> file)` | Reads one line, stripping trailing `\r\n` or `\n`. Returns `Ok(Option::None)` at EOF with zero bytes read. |
| `write_bytes` | `Result<Uint32, IoError> write_bytes(MutRef<File> file, Slice<Uint8> data)` | Writes `data` to `file` and returns the number of bytes written. |
| `write_str` | `Result<Uint32, IoError> write_str(MutRef<File> file, Slice<Char> content)` | Writes `content` to `file` and returns the number of bytes written. |
| `flush` | `Result<Unit, IoError> flush(MutRef<File> file)` | Flushes buffered writes on `file`. |
| `close` | `Result<Unit, IoError> close(MutRef<File> file)` | Closes `file` and resets its internal handle to `0`. |
| `as_file` | `MutRef<FILE> as_file(bound MutRef<File> file)` | Borrows the underlying `FILE` stream for use with `std::io::write` / `write!`. |

### `as_file` and Borrow Lifetime

`as_file(bound MutRef<File> file)` ties the returned `MutRef<FILE>`'s lifetime to `file` using Klep's `bound` modifier. This lets you use `std::io::write` and `write!` directly on an open `File`, while preventing `file` from being mutated or closed while the `MutRef<FILE>` borrow is still active. Note that if `file` has already been closed, `as_file(file)` returns a null `FILE*` (for which `std::io::write(...).result()` and `std::io::flush(...)` return `Result::Err(IoError::InvalidInput)`).

### Handle-Based Example

```klep
import std::io::{IoError, write, println};
import std::fs::{*};

Int main() {
    Slice<Char> path = "stream.tmp";

    mut Result<File, IoError> w = open(path, new OpenMode::Write);
    match mut w {
        Result::Ok(f) => {
            write_str(f, "line1\n");
            as_file(f).write("line2 ").write(42).write("\r\n");
            flush(f);
            close(f);
        },
        Result::Err(e) => { return 1; },
    }

    mut Result<File, IoError> r = open(path, new OpenMode::Read);
    match mut r {
        Result::Ok(f) => {
            mut Bool reading = true;
            while reading {
                match read_line(f) {
                    Result::Ok(opt) => {
                        match opt {
                            Option::Some(line) => { println(line); },
                            Option::None => { reading = false; },
                        }
                    },
                    Result::Err(e) => { reading = false; },
                }
            }
            close(f);
        },
        Result::Err(e) => { return 1; },
    }

    remove_file(path);
    return 0;
}
```
