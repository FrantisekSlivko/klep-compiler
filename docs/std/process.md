# `std::process`

Synchronous subprocess execution (`std/std/process.klep`).

```klep
import std::process::{run};
// or wildcard:
import std::process::{*};
```

## Functions

| Function | Signature | Description |
| --- | --- | --- |
| `run` | `Result<Int32, IoError> run(Slice<Char> program, Slice<Slice<Char>> args)` | Spawns `program` with `args` (`program` is passed as `argv[0]`), inherits `stdin`/`stdout`/`stderr`, waits for completion, and returns the child's exit code. |

- Returns `Result::Err(IoError::InvalidInput)` if `program` is empty or any argument contains `'\0'`.
- Returns `Result::Err(IoError::NotFound)` if `program` cannot be found, or `IoError::PermissionDenied` if it is not executable.
- On POSIX, if the child terminates via a signal, returns `128 + signal`.

### Example

```klep
import std::io::{IoError, print!, println};
import std::process::{run};

Int main() {
    Slice<Slice<Char>> args = ["hello", "world"];
    Result<Int32, IoError> res = run("echo", args);
    match res {
        Result::Ok(code) => { print!("exit code: ", code, "\n"); },
        Result::Err(e) => { println("failed to spawn process"); },
    }
    return 0;
}
```
