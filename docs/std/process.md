# `std::process`

Synchronous subprocess execution (`std/std/process.klep`).

```klep
import std::process::{ProcessOutput, run, run_capture};
// or wildcard:
import std::process::{*};
```

## Types

```klep
struct ProcessOutput {
    Int32 status;
    List<Char> stdout;
    List<Char> stderr;
}
```

## Functions

| Function | Signature | Description |
| --- | --- | --- |
| `run` | `Result<Int32, IoError> run(Slice<Char> program, Slice<Slice<Char>> args)` | Spawns `program` with `args` (`program` is passed as `argv[0]`), inherits `stdin`/`stdout`/`stderr`, waits for completion, and returns the child's exit code. |
| `run_capture` | `Result<ProcessOutput, IoError> run_capture(Slice<Char> program, Slice<Slice<Char>> args)` | Spawns `program` with `args`, inherits `stdin`, captures `stdout` and `stderr`, waits for completion, and returns a `ProcessOutput` containing `status`, `stdout`, and `stderr`. |

- Both functions return `Result::Err(IoError::InvalidInput)` if `program` is empty or any argument contains `'\0'`.
- Both functions return `Result::Err(IoError::NotFound)` if `program` cannot be found, or `IoError::PermissionDenied` if it is not executable.
- On POSIX, if the child terminates via a signal, `status` is reported as `128 + signal`.
- In `run_capture`, an empty `stdout` or `stderr` stream produces an empty `List<Char>` (`len == 0`).

### Example

```klep
import std::io::{IoError, print!, println};
import std::process::{ProcessOutput, run, run_capture};

Int main() {
    Slice<Slice<Char>> args = ["hello", "world"];
    Result<Int32, IoError> res = run("echo", args);
    match res {
        Result::Ok(code) => { print!("exit code: ", code, "\n"); },
        Result::Err(e) => { println("failed to spawn process"); },
    }

    Result<ProcessOutput, IoError> cap = run_capture("echo", args);
    match cap {
        Result::Ok(out) => {
            print!("status: ", out.status, ", stdout: ", out.stdout);
        },
        Result::Err(e) => { println("failed to spawn process"); },
    }
    return 0;
}
```
