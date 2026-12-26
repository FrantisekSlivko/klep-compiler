# `std::env`

Environment variable lookup and executable path resolution (`std/std/env.klep`).

```klep
import std::env::{var, current_exe};
// or wildcard:
import std::env::{*};
```

## Functions

| Function | Signature | Description |
| --- | --- | --- |
| `var` | `Option<List<Char>> var(Slice<Char> name)` | Looks up environment variable `name`. Returns `Option::None` if unset, empty, or containing `'\0'`. |
| `current_exe` | `Result<List<Char>, IoError> current_exe()` | Returns the full filesystem path of the currently running executable. |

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
    return 0;
}
```
