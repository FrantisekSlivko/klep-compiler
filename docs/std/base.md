# Prelude (`base`)

Core types and built-in functions from `std/base.klep`, along with compiler built-in `List<T>` operations. All items documented here are automatically available in every Klep program without an `import` statement.

## Types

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

Represents either a successful value (`Result::Ok(V)`) or an error (`Result::Err(E)`). Used throughout `std::io` and `std::fs` for fallible operations.

### `Unit`

```klep
struct Unit {}
```

Empty unit struct returned inside `Result<Unit, E>` by operations that produce no value on success.

## Built-in Functions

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

## `List<T>` Operations

Compiler built-in functions for `List<T>` are available in all modules without imports and can be called either as free functions or via UFCS (e.g., `xs.push(10)`). Because they mutate the list, `self` is passed as `MutRef<List<T>>` (so the list variable must be declared `mut`).

| Function  | Signature                                                       | Description                                                                   |
| --------- | --------------------------------------------------------------- | ----------------------------------------------------------------------------- |
| `push`    | `generic Void push<T>(MutRef<List<T>> self, T val)`             | Appends `val` to the end of the list.                                         |
| `pop`     | `generic T pop<T>(MutRef<List<T>> self)`                        | Removes and returns the last element of the list.                             |
| `clear`   | `generic Void clear<T>(MutRef<List<T>> self)`                   | Clears all elements from the list (`len` becomes `0`, capacity is preserved). |
| `reserve` | `generic Void reserve<T>(MutRef<List<T>> self, Uint32 min_cap)` | Ensures the list has capacity for at least `min_cap` elements.                |

```klep
Int main() {
    mut List<Int32> xs = [];
    xs.reserve(8);
    xs.push(10);
    xs.push(20);
    Int32 last = xs.pop();
    xs.clear();
    return 0;
}
```
