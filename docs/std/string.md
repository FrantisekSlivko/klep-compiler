# `std::string`

String comparison, inspection, splitting, and generic concatenation helpers (`std/std/string.klep`).

```klep
import std::string::{eq, starts_with, ends_with, contains, trim, split, concat};
// or wildcard:
import std::string::{*};
```

## Comparison & Inspection

| Function | Signature | Description |
| --- | --- | --- |
| `eq` | `Bool eq(Slice<Char> a, Slice<Char> b)` | Returns `true` iff `a` and `b` have the same length and identical characters. |
| `starts_with` | `Bool starts_with(Slice<Char> s, Slice<Char> prefix)` | Returns `true` if `s` starts with `prefix`. |
| `ends_with` | `Bool ends_with(Slice<Char> s, Slice<Char> suffix)` | Returns `true` if `s` ends with `suffix`. |
| `contains` | `Bool contains(Slice<Char> s, Slice<Char> needle)` | Returns `true` if `needle` occurs anywhere in `s` (always `true` when `needle` is empty). |
| `trim` | `List<Char> trim(Slice<Char> s)` | Returns a new `List<Char>` with leading and trailing ASCII whitespace (`' '`, `'\t'`, `'\n'`, `'\r'`) removed. |
| `split` | `List<List<Char>> split(Slice<Char> s, Char delim)` | Splits `s` on `delim` into a list of parts. |

## Generic Concatenation (`concat` / `concat!`)

`concat` is generic over `<T>` and works both directly and with Klep's fold-call syntax `concat!(...)` in three variants:

| Variant | Signatures | Behavior |
| --- | --- | --- |
| In-place (`MutRef<List<T>>`) | `generic MutRef<List<T>> concat<T>(bound MutRef<List<T>> out)`<br>`generic MutRef<List<T>> concat<T>(bound MutRef<List<T>> out, Slice<T> s)` | Appends elements into an existing `MutRef<List<T>>` buffer and returns `out`. |
| Pass-through (`List<T>`) | `generic List<T> concat<T>(List<T> acc)`<br>`generic List<T> concat<T>(List<T> acc, Slice<T> s)` | Appends elements into `acc` and returns the `List<T>`. |
| Create-and-pass (`Slice<T>`) | `generic List<T> concat<T>(Slice<T> first)` | Allocates a new `List<T>` from `first` and chains into the `List<T>` pass-through overload. |

### Examples

```klep
import std::io::{println};
import std::string::{*};

Int main() {
    // Create a new List<Char> from slices
    List<Char> greeting = concat!("hello", " ", "klep");
    println(greeting);

    // Append in-place into a MutRef<List<Char>> buffer
    mut List<Char> buf = [];
    MutRef<List<Char>> buf_ref = buf;
    concat!(buf_ref, "src", "/", "main.klep");
    println(buf);

    // Pass-around List<Char>
    mut List<Char> acc = concat!("a");
    acc = concat(acc, "b");
    println(acc);

    return 0;
}
```
