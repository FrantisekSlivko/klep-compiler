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

> **Note:** All subcommands are currently parsed and validated as stubs that print a `"not implemented yet"` message and exit with `0`.

### `klep new <name>`

Creates a new empty Klep project in a new directory named `<name>`.

- **Arguments:**
  - `<name>` (required): Name/path of the project directory to create. Cannot start with `-`.
- **Errors:** Missing `<name>`, passing an option-like value starting with `-`, or providing extra positional arguments prints an error to `stderr` and exits with `1`.

### `klep init`

Creates a new empty Klep project inside the current working directory.

- **Arguments:** None.
- **Errors:** Any unexpected positional argument prints an error to `stderr` and exits with `1`.

### `klep build`

Builds and compiles the current Klep project.

- **Arguments:** None.
- **Errors:** Any unexpected positional argument prints an error to `stderr` and exits with `1`.

### `klep run`

Builds the current Klep project if it has not been built yet, and runs the generated executable.

- **Arguments:** None.
- **Errors:** Any unexpected positional argument prints an error to `stderr` and exits with `1`.

## Exit Codes

| Code | Meaning |
| --- | --- |
| `0` | Success (help, version, or valid subcommand). |
| `1` | Invalid CLI usage: unknown option, unknown subcommand, missing required argument, or unexpected extra argument. Error details and a `Try '<prog> --help' for more information.` hint are written to `stderr`. |

## Building

The `cli` target is built with CMake using `klepc` (located automatically in `../bin`, `../cmake-build-release`, `../cmake-build-debug`, or `PATH`) and outputs the binary to `../bin/klep`:

```sh
cmake -S cli -B cli/build
cmake --build cli/build
```
