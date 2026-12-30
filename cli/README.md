# Klep CLI (`klep`)

Command-line interface for creating, building, and running Klep projects.

## Usage

```text
klep [options] <command> [args]
```

Running `klep` with no arguments prints the help message to `stdout` and exits with code `0`.

## Global Options

| Option | Description |
| --- | --- |
| `-h`, `--help` | Print usage information, available options, and subcommand descriptions to `stdout`, then exit with `0`. Also supported after a subcommand (e.g., `klep build --help`). |
| `-v`, `--version` | Print `Klep CLI 0.1.0` to `stdout`, then exit with `0`. |

## Subcommands

### `klep new <name>`

Creates a new Klep project in a new directory named `<name>`, generating `klep.toml` and `src/main.klep`.

- **Arguments:**
  - `<name>` (required): Name/path of the project directory to create. Cannot start with `-`.
- **Generated files:**
  - `<name>/klep.toml`: Cargo-style manifest with `[package]` (`name`, `version = "0.1.0"`, commented `# authors = [...]`) and `[dependencies]`.
  - `<name>/src/main.klep`: Runnable `"Hello, world!"` entrypoint.
- **Errors:** Missing `<name>`, passing an option-like value starting with `-`, providing extra positional arguments, an invalid package name (e.g. `.` or `/`), or an already existing `<name>` path prints an error to `stderr` and exits with `1`.

### `klep init`

Creates a new Klep project inside the current working directory, generating `klep.toml` and `src/main.klep` (preserving an existing `src/main.klep` if one already exists).

- **Arguments:** None.
- **Generated files:**
  - `klep.toml`: Cargo-style manifest using the current directory name (falling back to `"klep_project"` if empty).
  - `src/main.klep`: Runnable `"Hello, world!"` entrypoint (created only if it does not already exist).
- **Errors:** Any unexpected positional argument, or an already existing `klep.toml` in the current directory, prints an error to `stderr` and exits with `1`.

### `klep build [--target <name>] [--verbose]`

Reads `[package].name` from `klep.toml`, compiles `src/main.klep` using `klepc` (located sibling to `klep` or via `PATH`), and writes the executable to `./bin/<project_name>` (appending `.exe` when `--target windows-x86_64` is requested and not already suffixed). This early implementation does not resolve dependencies.

- **Options:**
  - `--target <name>` / `--target=<name>` (optional): Target platform name mapped to `klepc --qbe-target <qbe_name>`. When omitted, defaults to the platform returned by `std::env::platform()` (and omits `--qbe-target` if `std::env::platform()` returns `Platform::Unknown`, letting `klepc` choose its own default). Raw QBE target names (such as `amd64_sysv` or `amd64_win`) are rejected. Cross-targets that differ from the host platform are rejected with an error until cross-compiler/linker selection is supported (passing `--qbe-target` alone still invokes the host C compiler and linker).
  - `--verbose` (optional): Forward `--verbose` to `klepc`. Note that in debug builds of `klepc`, `[CMD]` lines are always printed to `stdout` regardless of `--verbose`, while release builds print `[CMD]` lines to `stderr` only when `--verbose` is set.
  - Valid CLI target names:
    - `linux-x86_64` → `amd64_sysv`
    - `macos-x86_64` → `amd64_apple`
    - `windows-x86_64` → `amd64_win`
    - `linux-arm64` → `arm64`
    - `macos-arm64` → `arm64_apple`
    - `linux-riscv64` → `rv64`
- **Errors:** Missing/invalid `klep.toml`, missing or invalid `[package].name`, missing `src/main.klep`, missing/empty/invalid/duplicate `--target`, duplicate `--verbose`, non-host `--target`, unknown options, or unexpected positional arguments print an error to `stderr` and exit with `1`. When `--target` is missing a value, empty, or invalid (including raw QBE names), `klep` prints the valid CLI target list to `stderr`. Compiler failures propagate `klepc`'s non-zero exit code.

### `klep run [--target <name>]`

Reads `[package].name` from `klep.toml`, runs `klep build` (forwarding `--target`) if `./bin/<project_name>` does not exist or is older than `src/main.klep` or `klep.toml`, then executes the binary with inherited standard streams and propagates its exit code.

- **Options:**
  - `--target <name>` / `--target=<name>` (optional): Same valid CLI target names, default behavior (`std::env::platform()`, omitting `--qbe-target` on `Platform::Unknown`), host-only target restriction, and validation rules as `klep build`, mapped to `klepc --qbe-target <qbe_name>`.
- **Errors:** Same validation and build errors as `klep build` (note: `--verbose` is not supported on `run` and is rejected as an unknown option). If the build fails, execution stops and returns the build's exit code.

## Exit Codes

| Code | Meaning |
| --- | --- |
| `0` | Success (help, version, or valid subcommand). |
| `1` | Invalid CLI usage, missing/invalid manifest or entrypoint, or I/O error. CLI argument errors include a `Try '<prog> --help' for more information.` hint on `stderr`. |
| `*` | `klep build` propagates `klepc`'s non-zero exit code; `klep run` propagates the build or executed binary's exit code. |

## Building

The `cli` target is built with CMake using `klepc` (located automatically in `../bin`, `../cmake-build-release`, `../cmake-build-debug`, or `PATH`) and outputs the binary to `../bin/klep`:

```sh
cmake -S cli -B cli/build
cmake --build cli/build
```
