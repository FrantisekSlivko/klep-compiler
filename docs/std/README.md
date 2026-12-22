# Klep Standard Library

The Klep standard library lives under `std/` and provides the automatically loaded prelude (`std/base.klep`) along with standard modules under `std::*`.

## Modules

| Module           | File              | Documentation        | Description                                                                                 |
| ---------------- | ----------------- | -------------------- | ------------------------------------------------------------------------------------------- |
| Prelude (`base`) | `std/base.klep`   | [`base.md`](base.md) | Core types and utilities available in every Klep program without importing.                 |
| `std`            | `std/std.klep`    | —                    | Empty placeholder module (currently exports no symbols).                                    |
| `std::io`        | `std/std/io.klep` | [`io.md`](io.md)     | Standard streams (`stdin`, `stdout`, `stderr`), formatted writing/printing, and line input. |
| `std::fs`        | `std/std/fs.klep` | [`fs.md`](fs.md)     | Filesystem error types, whole-file helpers, and handle-based file I/O.                      |
