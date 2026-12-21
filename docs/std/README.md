# Klep Standard Library

The Klep standard library lives under `std/` and provides the automatically loaded prelude (`std/base.klep`) along with standard modules under `std::*`.

## Modules

| Module | File | Documentation | Description |
| --- | --- | --- | --- |
| Prelude (`base`) | `std/base.klep` | [Prelude](#prelude) | Core types and utilities available in every Klep program without importing. |
| `std` | `std/std.klep` | — | Empty placeholder module (currently exports no symbols). |
| `std::io` | `std/std/io.klep` | [`io.md`](io.md) | Standard streams (`stdin`, `stdout`, `stderr`), formatted writing/printing, and line input. |
| `std::fs` | `std/std/fs.klep` | [`fs.md`](fs.md) | Filesystem error types, whole-file helpers, and handle-based file I/O. |

## Importing Modules

Modules under `std/` can be imported in three ways:

- **Module import** — brings the module namespace into scope so items are accessed with `::`:

  ```klep
  import std::io;

  Int main() {
      std::io::print("direct\n");
      return 0;
  }
  ```

- **Selective import** — imports specific symbols directly into the current scope:

  ```klep
  import std::io::{println};

  Int main() {
      println(42);
      return 0;
  }
  ```

- **Wildcard import** — imports all public symbols from a module into the current scope:

  ```klep
  import std::fs::{*};
  ```

## Prelude

Items defined in `std/base.klep` are available automatically in all Klep programs without an `import` statement.

### `Option<T>`

```klep
generic enum Option<T> {
    None,
    Some(T)
}
```

Represents an optional value: either `Option::Some(value)` or `Option::None`.

```klep
Option<Int32> maybe = new Option::Some(10);
match maybe {
    Option::Some(v) => {
        // use v
    }
    Option::None => {
        // handle absence
    }
}
```

### `Result<V, E>`

```klep
generic enum Result<V, E> {
    Ok(V),
    Err(E)
}
```

Represents either a successful value (`Result::Ok(V)`) or an error (`Result::Err(E)`). Used throughout `std::fs` for fallible operations.

### `exit`

```klep
Void exit(Int32 code)
```

Terminates the process immediately with the given exit status `code` (bound to C `exit(int32_t)`).

### `is_empty<T>`

```klep
generic Bool is_empty<T>(Slice<T> list)
```

Returns `true` if `list.len == 0`, or `false` otherwise. Because containers (`Array<T, const N>`, `List<T>`, string literals) implicitly convert to `Slice<T>`, `is_empty` can be called on slices, arrays, and lists (including via UFCS, e.g. `items.is_empty()`).
