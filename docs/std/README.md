# Klep Standard Library

The Klep standard library lives under `std/` and provides the automatically loaded prelude (`std/base.klep`) along with standard modules under `std::*`.

## Modules

| Module           | File              | Documentation        | Description                                                                                 |
| ---------------- | ----------------- | -------------------- | ------------------------------------------------------------------------------------------- |
| Prelude (`base`) | `std/base.klep`   | [`base.md`](base.md) | Core types and utilities available in every Klep program without importing.                 |
| `std`            | `std/std.klep`    | —                    | Empty placeholder module (currently exports no symbols).                                    |
| `std::io`        | `std/std/io.klep`      | [`io.md`](io.md)           | Standard streams (`stdin`, `stdout`, `stderr`), formatted writing/printing, and line input. |
| `std::fs`        | `std/std/fs.klep`      | [`fs.md`](fs.md)           | Filesystem error types, whole-file helpers, handle-based file I/O, and directory/metadata operations. |
| `std::string`    | `std/std/string.klep`  | [`string.md`](string.md)   | String comparison, inspection, splitting, and generic `concat` / `concat!` helpers. |
| `std::path`      | `std/std/path.klep`    | [`path.md`](path.md)       | Cross-platform path joining and component extraction (`parent`, `file_name`, `extension`, `is_absolute`). |
| `std::env`       | `std/std/env.klep`     | [`env.md`](env.md)         | Environment variable lookup (`var`), current executable path (`current_exe`), and compiled platform reporting (`Platform`, `platform`, `platform_name`). |
| `std::process`   | `std/std/process.klep` | [`process.md`](process.md) | Synchronous subprocess execution (`run`). |
