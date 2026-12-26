# `std::path`

Cross-platform path manipulation helpers (`std/std/path.klep`). Handles both `/` and `\` separators.

```klep
import std::path::{join, file_name, parent, extension, is_absolute};
// or wildcard:
import std::path::{*};
```

## Functions

| Function | Signature | Description |
| --- | --- | --- |
| `join` | `List<Char> join(Slice<Char> base, Slice<Char> part)` | Joins `base` and `part` with `/`, avoiding duplicate separators. Returns `part` if `part` is absolute or `base` is empty; returns `base` if `part` is empty. |
| `file_name` | `List<Char> file_name(Slice<Char> path)` | Returns the final path component (after the last separator), ignoring trailing separators. Returns `""` if `path` has no file name (e.g. `"/"` or `""`). |
| `parent` | `List<Char> parent(Slice<Char> path)` | Returns the parent directory of `path`, or `""` if there is no parent (e.g. `"main.klep"` or `"/"`). Returns `"/"` for root children like `"/foo"`. |
| `extension` | `List<Char> extension(Slice<Char> path)` | Returns the extension of `file_name(path)` after the last `.` (excluding a leading `.` such as `".gitignore"`), or `""` if none. |
| `is_absolute` | `Bool is_absolute(Slice<Char> path)` | Returns `true` if `path` starts with `/`, `\`, or a Windows drive root (`X:\` or `X:/`). |

### Example

```klep
import std::io::{println};
import std::path::{*};

Int main() {
    List<Char> p = join("my_app", "src/main.klep");
    println(p);             // my_app/src/main.klep
    println(parent(p));     // my_app/src
    println(file_name(p));  // main.klep
    println(extension(p));  // klep
    return 0;
}
```
