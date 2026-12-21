# `std::fs`

Filesystem error types, whole-file path helpers, and handle-based file I/O (`std/std/fs.klep`).

```klep
import std::fs;
// or selectively:
import std::fs::{FsError, OpenMode, Unit, File, open, close, read_to_string, write_file};
// or wildcard:
import std::fs::{*};
```

## Types

### `FsError`

```klep
enum FsError {
    NotFound,
    PermissionDenied,
    AlreadyExists,
    InvalidInput,
    IsADirectory,
    IoError
}
```

| Variant | Mapped From / Condition |
| --- | --- |
| `NotFound` | `ENOENT`, `ENOTDIR` |
| `PermissionDenied` | `EACCES`, `EPERM` |
| `AlreadyExists` | `EEXIST` |
| `InvalidInput` | `EINVAL`, `ENAMETOOLONG`, empty path, interior NUL byte in path, invalid UTF-8 path (Windows), or closed `File` handle |
| `IsADirectory` | `EISDIR` or opening a directory |
| `IoError` | Other I/O or allocation errors |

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

### `Unit`

```klep
struct Unit {}
```

Empty unit struct returned inside `Result<Unit, FsError>` by operations that produce no value on success.

### `File`

```klep
struct File {
    Uint64 _handle;
}
```

Handle to an open file stream. `File` does **not** automatically close on drop; callers must explicitly call `close(f)` when finished. Calling `close(f)` sets `_handle` to `0`, and any subsequent handle operation (`read_bytes`, `read_to_string`, `read_line`, `write_bytes`, `write_str`, `flush`, `close`) returns `Result::Err(FsError::InvalidInput)`.

## Whole-File Path Helpers

All path-taking functions accept `Slice<Char>` (which `Array<Char, N>` and `List<Char>` convert to implicitly). Empty paths or paths containing interior `'\0'` bytes return `Result::Err(FsError::InvalidInput)` (or `false` for `exists`).

| Function | Signature | Description |
| --- | --- | --- |
| `read_bytes` | `Result<List<Uint8>, FsError> read_bytes(Slice<Char> path)` | Reads the entire file into a byte list. |
| `read_to_string` | `Result<List<Char>, FsError> read_to_string(Slice<Char> path)` | Reads the entire file into a `List<Char>`. |
| `write_bytes` | `Result<Unit, FsError> write_bytes(Slice<Char> path, Slice<Uint8> data)` | Creates or truncates `path` and writes all bytes in `data`. |
| `write_file` | `Result<Unit, FsError> write_file(Slice<Char> path, Slice<Char> content)` | Creates or truncates `path` and writes `content`. |
| `append_file` | `Result<Unit, FsError> append_file(Slice<Char> path, Slice<Char> content)` | Appends `content` to `path`, creating the file if needed. |
| `exists` | `Bool exists(Slice<Char> path)` | Returns `true` if `stat` succeeds on `path`, `false` otherwise (including empty paths). |
| `remove_file` | `Result<Unit, FsError> remove_file(Slice<Char> path)` | Deletes the file at `path`. |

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
| `open` | `Result<File, FsError> open(Slice<Char> path, OpenMode mode)` | Opens `path` in binary `mode`. Returns `FsError::IsADirectory` if `path` is a directory. |
| `read_bytes` | `Result<List<Uint8>, FsError> read_bytes(MutRef<File> file, Uint32 max_bytes)` | Reads up to `max_bytes` bytes from `file`. |
| `read_to_string` | `Result<List<Char>, FsError> read_to_string(MutRef<File> file)` | Reads from the current position to EOF in 4096-byte chunks into a `List<Char>`. |
| `read_line` | `Result<Option<List<Char>>, FsError> read_line(MutRef<File> file)` | Reads one line, stripping trailing `\r\n` or `\n`. Returns `Ok(Option::None)` at EOF with zero bytes read. |
| `write_bytes` | `Result<Uint32, FsError> write_bytes(MutRef<File> file, Slice<Uint8> data)` | Writes `data` to `file` and returns the number of bytes written. |
| `write_str` | `Result<Uint32, FsError> write_str(MutRef<File> file, Slice<Char> content)` | Writes `content` to `file` and returns the number of bytes written. |
| `flush` | `Result<Unit, FsError> flush(MutRef<File> file)` | Flushes buffered writes on `file`. |
| `close` | `Result<Unit, FsError> close(MutRef<File> file)` | Closes `file` and resets its internal handle to `0`. |
| `as_file` | `MutRef<FILE> as_file(bound MutRef<File> file)` | Borrows the underlying `FILE` stream for use with `std::io::write` / `write!`. |

### `as_file` and Borrow Lifetime

`as_file(bound MutRef<File> file)` ties the returned `MutRef<FILE>`'s lifetime to `file` using Klep's `bound` modifier. This lets you use `std::io::write` and `write!` directly on an open `File`, while preventing `file` from being mutated or closed while the `MutRef<FILE>` borrow is still active. Note that if `file` has already been closed, `as_file(file)` returns a null `FILE*` (for which `std::io::write` and `std::io::flush` are no-ops).

### Handle-Based Example

```klep
import std::io::{write, println};
import std::fs::{*};

Int main() {
    Slice<Char> path = "stream.tmp";

    mut Result<File, FsError> w = open(path, new OpenMode::Write);
    match mut w {
        Result::Ok(f) => {
            write_str(f, "line1\n");
            as_file(f).write("line2 ").write(42).write("\r\n");
            flush(f);
            close(f);
        },
        Result::Err(e) => { return 1; },
    }

    mut Result<File, FsError> r = open(path, new OpenMode::Read);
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
