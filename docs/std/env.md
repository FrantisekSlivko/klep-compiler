# `std::env`

Environment variable lookup, executable path resolution, and compile-time platform reporting (`std/std/env.klep`).

```klep
import std::env::{Platform, var, current_exe, platform, platform_name};
// or wildcard:
import std::env::{*};
```

## Types

### `Platform`

Represents the OS and CPU architecture `std` was compiled for (determined at compile time in `std/std/env.c`).

| Variant | Name (`platform_name`) | Description |
| --- | --- | --- |
| `Platform::Unknown` | `"unknown"` | Any unrecognized OS/architecture combination. |
| `Platform::LinuxX86_64` | `"linux-x86_64"` | Linux on x86-64. |
| `Platform::MacosX86_64` | `"macos-x86_64"` | macOS on x86-64. |
| `Platform::WindowsX86_64` | `"windows-x86_64"` | Windows on x86-64. |
| `Platform::LinuxArm64` | `"linux-arm64"` | Linux on ARM64 (AArch64). |
| `Platform::MacosArm64` | `"macos-arm64"` | macOS on ARM64 (Apple Silicon). |
| `Platform::LinuxRiscv64` | `"linux-riscv64"` | Linux on RISC-V 64-bit. |

## Functions

| Function | Signature | Description |
| --- | --- | --- |
| `var` | `Option<List<Char>> var(Slice<Char> name)` | Looks up environment variable `name`. Returns `Option::None` if unset, empty, or containing `'\0'`. |
| `current_exe` | `Result<List<Char>, IoError> current_exe()` | Returns the full filesystem path of the currently running executable. |
| `platform` | `Platform platform()` | Returns the `Platform` variant that `std` was compiled for. |
| `platform_name` | `Slice<Char> platform_name(Platform p)` | Returns the canonical string name for `p` (e.g., `"linux-x86_64"`, `"unknown"`). |

### Example

```klep
import std::io::{IoError, println};
import std::env::{*};

Int main() {
    match var("PATH") {
        Option::Some(v) => { println("PATH is set"); },
        Option::None => { println("PATH is unset"); },
    }

    Result<List<Char>, IoError> exe = current_exe();
    match exe {
        Result::Ok(p) => { println(p); },
        Result::Err(e) => { println("failed to get exe path"); },
    }

    Platform p = platform();
    println(platform_name(p));
    return 0;
}
```
