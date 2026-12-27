# Language

## comments

Klep supports C-style single-line and multiline comments:
- **Single-line (`//`)**: Skips everything from `//` to the end of the line.
- **Multiline / inline (`/* ... */`)**: Skips everything from `/*` through the first closing `*/`, whether spanning multiple lines or placed inline between tokens.
  - Multiline comments do **not** nest: an inner `/*` has no special effect, and the first `*/` closes the comment.
  - An unterminated `/*` that reaches the end of the file without a matching `*/` is a syntax error.

```text
// Single-line comment

/*
   Multiline comment
   spanning multiple lines
*/
Int/*inline*/x = 1;
```


## type system

### built-in types

*primitive types:*
- `Int8` = 8-bit signed integer
- `Int16` = 16-bit signed integer
- `Int32` = 32-bit signed integer
- `Int64` = 64-bit signed integer

- `Uint8` = 8-bit unsigned integer
- `Uint16` = 16-bit unsigned integer
- `Uint32` = 32-bit unsigned integer
- `Uint64` = 64-bit unsigned integer

- `Float32` = 32-bit floating point number
- `Float64` = 64-bit floating point number

- `Char` (implemented as `Uint8`)
- `Bool` (implemented as `Uint8`, `true` is non-zero value and `false` is zero)

*aliases*
- `Int` (equivalent of `Int32`)
- `Uint` (equivalent of `Uint32`)
- `Float` (equivalent of `Float32`)

*storage types:*
- `Array<T, const N>` = stack array (eq. of C's `T[const N]`)
- `List<T>` = dynamic heap based array
- `Ref<T>` = reference (pointer under the hood)
- `MutRef<T>` = mutable reference (pointer under the hood)
- `Box<T>` = owned reference (pointer which owns the data, data strictly in heap)
- `Slice<T>` = reference with list size (pointer+size, used to index without owning data)
- `MutSlice<T>` = mutable reference with list size (pointer+size, used to index without owning data)

*built-in structs:*
- `__Builtin_T__PrintToken` = built-in empty struct used as the accumulator token for `print!` fold calls (cannot be redefined by user code)

*built-in extern types (`std/base.klep`):*
- `FILE` = opaque external stream type (`extern type FILE;`), automatically imported into all modules and used behind `Ref<FILE>` or `MutRef<FILE>`


## type ownership model

| Type                | Storage             | Ownership     | Freed by          |
|---------------------|---------------------|---------------|-------------------|
| `primitives`        | stack / inline      | copy          | scope exit        |
| `structs`/`enums`   | stack / inline      | move          | scope exit        |
| `Array<T, const N>` | stack / inline      | move          | scope exit        |
| `List<T>`           | heap                | unique, owned | scope exit (RAII) |
| `Ref<T>`            | —                   | non-owning    | n/a               |
| `MutRef<T>`         | —                   | non-owning    | n/a               |
| `Box<T>`            | heap                | unique, owned | scope exit (RAII) |
| `Slice<T>`          | fat ptr (ptr + len) | non-owning    | n/a               |
| `MutSlice<T>`       | fat ptr (ptr + len) | non-owning    | n/a               |

> Primitive enums (as well as payload-free enums and structs/enums whose fields or payloads are all `copy`) have `copy` ownership rather than `move`.

## general Ref/Slice rule
A `Ref`, `MutRef`, `Slice`, or `MutSlice` (as well as any `struct` or `enum` containing one) is non-owning and is valid only within the scope of the referenced value — it must not outlive that value.
When a function returns a `Ref`, `MutRef`, `Slice`, `MutSlice`, or a `struct`/`enum` containing one, a `bound` function parameter must be specified to tie the returned reference's lifetime to that argument's scope.


## reference exclusivity

Borrowing follows exclusive mutable borrowing rules (shared read-only access or exclusive mutable access at any given time):
- **Shared (`Ref`, `Slice`)**: A value may be referenced by multiple `Ref` or `Slice` values simultaneously, provided no `MutRef` or `MutSlice` is currently referencing it.
- **Exclusive (`MutRef`, `MutSlice`)**: A value may be referenced by at most one `MutRef` or `MutSlice` at a time, and cannot be simultaneously referenced by any `Ref` or `Slice`.

## ownership, moves and drops

Ownership is verified per function on the MIR by a forward dataflow analysis (`raii_borrow_check.c`). Violations are reported as *ownership errors*.

### ownership states

Every value (variable or temporary) is in one of four states at each program point:

| State         | Meaning                                                          |
|---------------|------------------------------------------------------------------|
| `uninit`      | declared, not yet initialized                                    |
| `init`        | holds a valid value                                              |
| `moved`       | value was moved out                                              |
| `maybe-moved` | moved on some control-flow paths only (e.g. inside one `if` arm) |

- Function arguments start as `init`, all other values as `uninit`.
- At control-flow joins (and `phi` nodes), only reachable predecessor blocks contribute; equal states stay unchanged, and any two different states join to `maybe-moved`.
- Assigning a new value to a variable (`x = ...`) makes it `init` again, including after it was moved.
- For `Box<T>`, the checker tracks two separate ownership states: the **outer** `Box` shell and the **inner** heap value. Both start in the same initial state.

### what is moved

Only owning values are moved. Copy types (e.g. primitives) are never moved, and `MutRef<T>` / `MutSlice<T>` are non-owning borrows and are never treated as moved values.

A value is moved when it is:
- assigned or used as an initializer of another variable (`B b = a;`),
- stored into a field, list or array element, or variable via assignment,
- passed by value as a function argument (including fold calls and UFCS receivers passed by value),
- used as a field in a struct construction, an element in an array literal, or a payload argument in an enum construction,
- returned from a function.

The source of a move becomes `moved`.

Moving out of a `Box<T>` (dereferencing to move its inner value) is allowed: it sets only the `Box`'s **inner** state to `moved` while leaving its **outer** shell `init`. However, moving or loading the `Box<T>` itself requires both its outer and inner states to be `init`. Storing a new non-`Box` value into a `Box<T>` sets its inner state back to `init`.

### use of moved values

Using a value whose state is not `init` is an ownership error. This includes `moved`, `maybe-moved`, and `uninit`:
- `use of moved value 'x'` (a move out of `x`)
- `use of moved or uninitialized value 'x'` (a load from `x`)

The diagnostic carries a hint pointing to the variable declaration.

```text
mut List<Int> a = [1, 2, 3];
List<Int> b = a;     // a is moved
List<Int> c = a;     // error: use of moved value 'a'
a = [4];             // a is initialized again; valid
```

```text
List<Int> a = [1, 2, 3];
if cond {
    consume(a);      // moves a
}
// a is maybe-moved here: any use is an error
```

### moving out of non-owned places

Moving an owning value out of a place that is not itself an owned local (or `Box<T>`) is rejected:
- from an indexed element (`list[i]`, `array[i]`, ...): `cannot move out of an indexed element; it is not owned by this expression`
- from a struct field: `cannot move out of a field; partial moves are not supported`
- from any other reference (`Ref<T>`, `MutRef<T>`, ...): `cannot move out of a reference`

Partial moves out of structs are not supported; move the whole struct instead.

### moving or dropping a borrowed value

Moving a value while a borrow of it is still live (see [borrow checking](#borrow-checking)) is a borrow error: `cannot move out of value because it is borrowed`. This applies to moves into variables, stores, function arguments, struct/array/enum construction, and moving dereferences.

Dropping an owned value while a borrow of it is still live is likewise a borrow error: `cannot drop value because it is borrowed`. Both diagnostics carry a hint `borrow of value occurs here`.

### drops (RAII)

Owning types that need a destructor (e.g. `List<T>`, `Box<T>`, and `struct`/`enum`/`Array` containing them) are dropped at scope exit. The checker decides per drop point:

- value is `init` → the destructor call is kept,
- value is `moved` or `uninit` → the drop is removed,
- value is `maybe-moved` → the destructor call is kept behind a **drop flag**: a hidden `Bool` stack slot that is set to true when the value is initialized or assigned and set to false when it is moved out (arguments start with the flag set to true, other variables with false). The destructor runs only if the flag is true.

Drops of copy types and of types that need no destructor are always removed.

For `Box<T>`, the checker uses both the outer and inner states to reduce the drop:
- outer is `moved` or `uninit` → the drop is removed,
- outer is `init` and inner is `init` → the full `Box` destructor is kept,
- outer is `init` and inner is `moved` → reduced to a shell-only drop (frees the heap allocation without running the inner destructor),
- outer is `maybe-moved` and inner is `moved` → reduced to a shell-only drop guarded by the outer drop flag,
- outer is `init` and inner is `maybe-moved` → reduced to an unconditional shell-only drop, plus (if the inner type needs a destructor) a deref-contents drop guarded by a separate inner drop flag,
- outer is `maybe-moved` and inner is `maybe-moved` → reduced to a shell-only drop guarded by the outer drop flag, plus (if the inner type needs a destructor) a deref-contents drop guarded by a separate inner drop flag.

Deref-contents drops (e.g. overwriting through a `MutRef<T>` or `Box<T>`) are kept whenever the contained type is non-copy and needs a destructor.

The QBE backend (`qbe_drop.c`) lowers all remaining drops to QBE IR: drop-flag guards, shell-only `Box` frees, deref-contents drops, and generated per-type drop helpers for `Box<T>`, `List<T>`, `Array<T, const N>`, `struct`, and `enum` values.


## borrow checking

Borrows are verified per function on the MIR. Violations are reported as *borrow errors*. The analysis is flow-sensitive with non-lexical lifetimes (NLL).

### what creates a borrow

A borrow is created by taking a reference to a value (explicitly or via auto-ref), by borrow-converting casts (`MutRef<T>` -> `Ref<T>`, `List<T>`/`Array<T, N>` -> `Slice<T>`/`MutSlice<T>`, ...), by projections (field, index, subslice, enum payload, deref) that produce a materialized reference, and by calls returning a `Ref`/`MutRef`/`Slice`/`MutSlice` (or a type containing one). When a mutable borrow is cast to a shared borrow (`Ref<T>`/`Slice<T>`), the resulting loan is tracked as shared.

Borrows propagate through variables, copies, loads, `struct`/`enum`/array construction, and merges of control flow: a value containing a reference borrows everything that reference borrows. Provenance is computed to a fixed point over the function's blocks.

### places and overlap

A borrow refers to a *place*: a variable plus a path of projections (field, index, enum payload, deref). Two places conflict when they have the same base variable and their common projection prefix matches. In particular:
- different fields of the same struct (and different enum payloads) do not overlap,
- all index projections of the same kind are treated as overlapping (`xs[0]` and `xs[1]` are the same place for borrow checking),
- a borrow of a whole value overlaps with a borrow of any part of it.

### non-lexical lifetimes

A borrow lasts from its creation until the last use of the reference (or of any value derived from it). Dropping a reference does not count as a use, and an unused `phi` result does not keep incoming borrows live. A borrow whose reference is never used afterwards conflicts with nothing.

```text
mut List<Int> xs = [1, 2];
Ref<List<Int>> r = xs;
print(r.len);
xs.push(3);          // valid: r is not used afterwards
```

```text
mut List<Int> xs = [1, 2];
Ref<List<Int>> r = xs;
xs.push(3);          // error: cannot borrow value as mutable because it is already borrowed
print(r.len);
```

### conflicts

Between two overlapping borrows that are live at the same time:
- `cannot borrow value as mutable because it is already borrowed` — a new `MutRef`/`MutSlice` while any borrow is live,
- `cannot borrow value as immutable because it is also borrowed as mutable` — a new `Ref`/`Slice` while a `MutRef`/`MutSlice` is live.

Both messages include a hint `previous borrow occurs here`. This is the same rule as in [reference exclusivity](#reference-exclusivity).

A reference obtained from a projection (e.g. `a.b[i]`) counts as mutable only if it is actually used mutably, i.e. stored, moved, passed or returned as `MutRef`/`MutSlice`; a projection used only to read a value or as the left side of an assignment does not by itself create a mutable borrow.

### reborrows

Borrowing through an existing reference (a reborrow or sub-borrow of `r`) does not conflict with the borrow `r` itself or with its own ancestors, as long as `r` is live.

### mutability

Local variables are immutable by default; only variables declared with `mut` can be reassigned, mutated through projections (`x.f = ...`, `xs[i] = ...`), or mutably borrowed (`MutRef<T>`, `MutSlice<T>`, `match mut`). Attempting to mutate or mutably borrow an immutable variable is a borrow error:
- `cannot assign to immutable variable '<name>'`
- `cannot borrow immutable variable '<name>' as mutable`

Both diagnostics carry a hint `variable declared here`. Note that writing *through* an immutable `MutRef<T>` or `MutSlice<T>` binding (such as `MutRef<Int> r = a; r = 10;`) is allowed when `a` is `mut`, because it mutates `a` rather than rebinding `r`.

### assignment while borrowed

While a borrow of a variable is live:
- assigning to the variable itself is an error: `cannot assign to value because it is borrowed`,
- assigning through a projection or reference (`x.f = ...`, `list[i] = ...`) is an error if it overlaps another live borrow: `cannot mutate value because it is borrowed`. This is checked at the point of the write, so borrows that end before the write do not conflict.

Both errors include the hint `borrow of value occurs here`.

### returning references

If the function's return type is or contains a `Ref`, `MutRef`, `Slice`, or `MutSlice`, every value the returned reference may borrow from must be a `bound` parameter. Returning a reference to a local variable, to a parameter that is not `bound`, or with an external borrow from a call without `bound` arguments, is an error: `cannot return reference that outlives borrowed value`, with the hint:
- `consider marking this parameter as `bound`` for a non-`bound` parameter,
- `borrowed value does not live long enough` for a local or external borrow.

At a call site, a reference returned by a function borrows from the places passed in its `bound` arguments (reborrowing/sub-borrowing from those `bound` arguments without conflicting with them) and stays live for as long as the result is used.

```text
Ref<Int> first(bound Slice<Int> list) {
    return list[0];       // valid: borrows from bound parameter
}
 
Ref<Int> bad(Slice<Int> list) {
    return list[0];       // error: cannot return reference that outlives borrowed value
}
 
Ref<Int> local() {
    Int x = 1;
    return x;             // error: cannot return reference that outlives borrowed value
}
```

### limitations of the current implementation

- Index projections are not distinguished by index value (see above).
- Calls returning a reference without any `bound` argument are marked as borrowing from an external source and are not tracked against local variables (though returning such a reference from a function is rejected).



## auto-ref and auto-deref
> applies in any expr

```text
Int a = 5;
Ref<Int> ra = a;
Int c = ra;

Box<Int> bx = box(c);
Int ubx = bx;
```

## implicit casts

Implicit casts are applied automatically wherever a value's type differs from the expected target type (variable initialization, assignment, function arguments, and return values) without requiring an explicit `cast<T>(...)`.

### supported implicit conversions

1. **Primitive widening**
   - **Signed integers**: `Int8` -> `Int16` -> `Int32` -> `Int64`
   - **Unsigned integers**: `Uint8` -> `Uint16` -> `Uint32` -> `Uint64`
   - **Unsigned to signed** (only when every possible value fits):
     - `Uint8` -> `Int16`, `Int32`, `Int64`
     - `Uint16` -> `Int32`, `Int64`
     - `Uint32` -> `Int64`
   - **Floating-point**: `Float32` -> `Float64`
   - **`Char` and `Bool`**: `Char` or `Bool` -> any signed or unsigned integer (`Int8`..`Int64`, `Uint8`..`Uint64`)

2. **Integer constant narrowing**
   - A compile-time known integer value (such as an integer literal) can implicitly convert to `Int8`, `Uint8`, `Int16`, `Uint16`, `Int32`, `Uint32`, `Int64`, `Uint64` (for non-negative values), or `Char` (`0..255`) if its value is within the target type's range.

3. **Mutability and reference conversions**
   - `MutRef<T>` -> `Ref<T>`
   - `MutSlice<T>` -> `Slice<T>`

4. **Container-to-slice conversions**
   - `List<T>` -> `Slice<T>` or `MutSlice<T>`
   - `MutRef<List<T>>` -> `MutSlice<T>` or `Slice<T>`
   - `Ref<List<T>>` -> `Slice<T>` (`Ref<List<T>>` does not implicitly cast to `MutSlice<T>`)
   - `Array<T, const N>` -> `Slice<T>` (creates a non-owning slice `{ ptr, len }` with `len == N`; `Array<T, const N>` does not implicitly cast to `MutSlice<T>`)

5. **Primitive enum conversions**
   - A primitive enum implicitly converts to its backing primitive type, as well as any primitive type that the backing type widens to (per **Primitive widening** above).
   - Primitives do **not** implicitly convert to a primitive enum; use `new <Enum>(<expr>)` instead (see [enum construction](#enum-construction)).
   - For explicit casts, `cast<T>(<expr>)` can convert a primitive enum to any primitive type `T`.

### interaction with auto-deref, lifetimes, and overloads
- **Auto-deref**: `Ref<T>`, `MutRef<T>`, and `Box<T>` auto-deref before implicit cast rules are checked (for example, `Ref<Array<T, const N>>` auto-derefs to `Array<T, const N>` and then implicitly casts to `Slice<T>`). For `List<T>` references, `MutRef<List<T>> -> MutSlice<T> | Slice<T>` and `Ref<List<T>> -> Slice<T>` convert directly without moving/copying `List<T>`, and `Ref<List<T>>` cannot convert to `MutSlice<T>`.
- **Lifetimes**: Any `Slice<T>` or `MutSlice<T>` obtained via implicit conversion from `List<T>` or `Array<T, const N>` is non-owning and must not outlive the underlying `List` or `Array` (see [general Ref/Slice rule](#general-refslice-rule)).
- **Overload resolution**: Exact type matches take precedence over implicit casts; widening/container-to-slice conversions rank ahead of constant narrowing, auto-ref/auto-deref, and generic fallback parameters.

### structs

```text
struct TripleInt {
    Int a;
    Int b;
    Int c;
}

struct TwoTripleInt {
    Array<TripleInt, 2> values;
}

struct Empty {}
```

Non-generic empty (zero-field) structs are supported (`struct Empty {}`, constructed with `new Empty {}`). They have size `0` and alignment `1`, and can be stored in variables, passed to and returned from functions, nested in other structs or enums, and used as generic type arguments.


### enums

```text
enum Color {
    Red,
    Green,
    Blue,
    Any(Uint8, Uint8, Uint8)
}
```

#### primitive enums

Primitive enums are enums whose variants are represented by values of a primitive type. An enum can specify a primitive backing type using `enum <name>: <T> { ... }`:

- **Backing types**: `<T>` must resolve to a primitive type (`Int8`..`Int64`, `Uint8`..`Uint64`, `Float32`, `Float64`, `Char`, `Bool`, or primitive aliases `Int`, `Uint`, `Float`). Non-primitive backing types are rejected at compile time. `generic enum` declarations do not support backing types.
- **No payloads**: Variants in a primitive enum cannot carry payloads (e.g., `Variant(Int)` is a syntax error).
- **Variant values**: Variants may optionally specify `= <literal>` (integer, negative integer, float, negative float, `Char`, or `Bool` literal matching the backing type).
- **Auto-incrementing**: If a variant omits `= <literal>`, the first variant defaults to `0` (`0.0` for floats, `false` for `Bool`), and subsequent variants take the previous variant's value `+ 1` (`+ 1.0` for floats).
- **Compile-time validation**: Variant values must fit within the backing type's range (negative values are disallowed for unsigned types, `Char`, and `Bool`; auto-incrementing past the maximum value is an overflow error), and all variant values in the enum must be unique. Variant counts cannot exceed the backing type's capacity (`Bool` ≤ 2, `Int8`/`Uint8`/`Char` ≤ 256, `Int16`/`Uint16` ≤ 65536).
- **Ownership**: Primitive enums have `copy` semantics (they are never moved and require no drop).
- **Equality & `match`**: Two values of the same primitive enum type can be compared with `==` and `!=` (by comparing their backing values), and matched in `match` expressions (`<Enum>::<Variant> => { ... }`).
- **Conversions**: Primitive enums implicitly convert to their backing primitive type (and wider primitives), support explicit `cast<T>(...)` to any primitive type, and can be constructed from a backing-type value with `new <Enum>(<expr>)` (see [enum construction](#enum-construction) and [implicit casts](#implicit-casts)).
- **Attributes**: Primitive `enum` declarations support `@discard` and `@must_use` type attributes.

```text
enum Flag: Uint8 {
    Allow = 1,
    Deny = 2,
    Both         // 3
}

enum SignedNeg: Int8 {
    Neg = -5,
    Zero = 0,
    One          // 1
}

enum SpecialChar: Char {
    NL = '\n',
    Null = '\0',
    A = 'A'
}

enum FlagBool: Bool {
    Off = false,
    On = true
}

enum FloatEnum: Float64 {
    Half = 0.5,
    OneAndHalf = 1.5
}
```


### generic structs

```text
generic struct Pair<A, B> {
    A a;
    B b;
}

generic struct ListViewer<L> {
    Ref<List<L>> list;
    Uint32 position;
}
```

Empty generic structs (e.g. `generic struct Empty<T> {}`) are forbidden.

### generic enums

```text
generic enum Option<T> {
    Some(T),
    None
}

generic enum Result<T, E> {
    Ok(T),
    Err(E)
}
```

### type attributes

Type declarations can be annotated with one or more `@<name>` attributes placed directly before the declaration (whitespace or newlines are allowed between attributes and the declaration keyword):

- **Supported declarations**: `struct`, `enum`, `generic struct`, and `generic enum`.
- **Syntax**: `@<identifier>` (no argument lists). Placing `@` without an identifier, using an unknown attribute name, repeating the same attribute on a declaration, or placing attributes on unsupported declarations (such as functions, `import`, `extern`, or `generic` functions) is a compile-time error.
- **Generics**: Attributes on a `generic struct` or `generic enum` propagate to all materialized instantiations.

#### `@discard`

Marks a `struct`, `enum`, `generic struct`, or `generic enum` as discardable. Calling a function that returns a `@discard` type as a statement (discarding its return value) does not emit a discarded-return-value warning.

```text
@discard
struct Status {
    Int code;
}

@discard
enum Outcome {
    Ok(Int),
    Err
}

@discard
generic struct Boxed<T> {
    T value;
}

@discard
generic enum Opt<T> {
    Some(T),
    None
}

Status get_status() {
    return new Status { code = 0 };
}

Outcome try_op() {
    return new Outcome::Ok(1);
}

Boxed<Int> make_box() {
    return new Boxed { value = 42 };
}

Opt<Int> make_opt() {
    return new Opt::Some(42);
}

Int main() {
    get_status(); // no discarded-return-value warning
    try_op();     // no discarded-return-value warning
    make_box();   // no discarded-return-value warning
    make_opt();   // no discarded-return-value warning
    return 0;
}
```

#### `@must_use`

Marks a `struct`, `enum`, `generic struct`, or `generic enum` as requiring its return value to be used. Calling a function that returns a `@must_use` type and discarding its return value is a compile-time error at the call site.

- **Generics**: When applied to a `generic struct` or `generic enum`, `@must_use` propagates to all materialized instantiations.
- **Incompatibility with `@discard`**: `@must_use` and `@discard` specify conflicting discard policies and cannot be combined on the same declaration; doing so is a compile-time error.

```text
@must_use
struct Important {
    Int value;
}

@must_use
generic enum Outcome<T> {
    Ok(T),
    Err
}

Important make_important() {
    return new Important { value = 42 };
}

Outcome<Int> make_outcome() {
    return new Outcome::Ok(1);
}

Int main() {
    Important imp = make_important(); // valid: return value is consumed
    make_outcome();                   // compile-time error: @must_use return value discarded
    return 0;
}
```

### extern

#### external functions

General syntax:
```text
extern <c_ret_type> <c_fn>(<c_args>) into <klep_ret_type> <klep_fn>(<klep_args>);
```

- **Supported C-side types**:
  - `void` / `Void` (return type only)
  - C primitive names: `char`, `bool`, `int`, `int8_t`, `int16_t`, `int32_t`, `int64_t`, `uint8_t`, `uint16_t`, `uint32_t`, `uint64_t`, `float`, `double`, `float32_t`, `float64_t`
  - Klep primitive type names (`Int8`..`Int64`, `Uint8`..`Uint64`, `Float32`, `Float64`, `Char`, `Bool`, etc.)
  - Pointer and array suffixes on non-`void` types: `*`, `[]`, and `[N]`
- **Parameter mapping**: Each C parameter must match a Klep parameter 1-to-1 by parameter name. C primitives map to Klep primitive types, and C pointer/array types (`*`, `[]`, `[N]`) map to `Ref<T>` or `MutRef<T>`.
- **Variadic C functions (`...`)**: Place at most one `...` marker in the C parameter list at the variadic boundary (e.g., `extern void printf(char* s, ..., int64_t v)`). Typed C parameters after `...` still map 1-to-1 by name to Klep parameters and should use C default-promoted types (`int`/`int64_t`, `double`/`float64_t`).
- **`bound` modifier**: At most one Klep parameter in an `extern` function signature may be marked `bound`.
- **Not yet supported**: `void*` / `void[]`, named C types (including `extern type` names in C signatures), and type constructors such as `{ array, len }` or `Slice`/`List` conversions.

examples:
```text
extern void putchar(char c)
  into Void putc(Char c);

extern void printf(char* s, ..., int64_t v)
  into Void printf_int(Ref<Char> s, Int64 v);

extern int abs(int x)
  into Int32 my_abs(Int32 x);
```

#### external types:
> an extern type cannot be dereferenced, constructed, or sized — because the layout is unknown

`extern type <Name>;` declares an opaque external type. Because its size and layout are unknown, it cannot be used directly by value and must be used behind `Ref<T>` or `MutRef<T>`.
```text
extern type Ctx;
```
> Note: `void*` and named C types (including `extern type` names) are not yet supported in C-side `extern` function signatures.

## functions

general syntax is `<type> <name>(<args>) { <stmts> }` 
where `<args>` is zero or more arguments in format `<type> <name>` and separated by a comma


Type `Void` can be especially used only as return type of a function, 
declaring that such function does not return any value. 


examples:
```text
Int main(Slice<Slice<Char>> args) {
    mut Uint n = 0;
    while n < args.len {
        Slice<Char> arg = args[n];
        print!("arg ", n+1, " is '", arg, "'\n");
        n += 1;
    }
    return 0;
}

Void exit_successfully() {
    exit(0);
}
```

### program entry point (`main`)

Every executable program must define a `main` function in the entry module. `main` cannot be overloaded.

- **Valid return types**:
  - `Void` — program implicitly exits with status `0`.
  - `Int32` (or alias `Int`) — returned value is used as the process exit status.
  - `Uint32` (or alias `Uint`) — returned value is used as the process exit status.
- **Valid parameter lists**:
  - `()` — no parameters.
  - `(Slice<Slice<Char>> <name>)` — receives command-line arguments (`argc`/`argv` converted into a slice of string slices). The parameter cannot be marked `bound`.

All valid `main` signatures:
- `Void main()`
- `Void main(Slice<Slice<Char>> args)`
- `Int32 main()` / `Int main()`
- `Int32 main(Slice<Slice<Char>> args)` / `Int main(Slice<Slice<Char>> args)`
- `Uint32 main()` / `Uint main()`
- `Uint32 main(Slice<Slice<Char>> args)` / `Uint main(Slice<Slice<Char>> args)`

```text
Void main() {
    print("hello\n");
}

Int32 main(Slice<Slice<Char>> args) {
    if args.len < 2 {
        return 1;
    }
    return 0;
}

Uint main() {
    return 0;
}
```

### bound function arg for reference returning functions
> for now, only one argument can be marked as bound

example:
```text
Ref<Int> index(bound Slice<Int> list, Uint index) {
    return list[index];
}
```

### uniform function call syntax (UFCS)

Any function can be called using method-call syntax (`<expr>.<fn_name>(<args>)`), which desugars to `<fn_name>(<expr>, <args>)` (or `<fn_name>(<expr>)` when called with no arguments). Because it desugars to a regular function call, it works with both concrete and generic functions and participates in overload resolution and auto-ref/auto-deref.

```text
Int32 add_offset(Int32 x, Int32 offset) {
    return x + offset;
}

Int32 n = 10;
Int32 r = n.add_offset(5); // equivalent to add_offset(n, 5)
```

### fold function call

A function can be called with the fold call syntax `<fn>!(<args>)` (or module-qualified `<mod>::<fn>!(<args>)`), which desugars in the parser into left-associated nested function calls:

- `fn!()` → `fn()`
- `fn!(a)` → `fn(a)`
- `fn!(a, b)` → `fn(fn(a), b)`
- `fn!(a, b, c)` → `fn(fn(fn(a), b), c)`

Note that `!(` must have no whitespace between `!` and `(`; `fn! (a)` is tokenized as `!` followed by `(` and is not a fold call.

Fold calls are supported in both expression and statement positions (`fn!(a, b);`, where intermediate inner calls return values and the outermost call discards its return value). Arguments and calls are evaluated left-to-right in the exact order of the desugared nested calls: `a` is evaluated and `fn(a)` is called before `b` is evaluated, then `fn(r1, b)` is called before `c` is evaluated, and so on.

```text
Int32 add(Int32 a) {
    return a;
}

Int32 add(Int32 a, Int32 b) {
    return a + b;
}

Int32 sum = add!(1, 2, 3); // equivalent to add(add(add(1), 2), 3)
print!("sum = ", sum, "\n");  // equivalent to print(print(print("sum = "), sum), "\n")
```


## built-in functions

Built-in functions are available in all modules without explicit imports and participate in overload resolution and UFCS alongside user-defined functions. They come from two sources:
- **Compiler built-ins**: `List<T>` operations (`push`, `pop`, `clear`, `reserve`).
- **Standard base (`std/base.klep`)**: automatically wildcard-imported into every module (`FILE`, `stdin`, `stdout`, `stderr`, `flush`, `write`, `print`, `println`, `PrintToken`, `read_line`, `exit`, `Option`, `Result`).

### `List<T>` operations

- `generic Void push<T>(MutRef<List<T>> self, T val)` — appends `val` to the end of the list.
- `generic T pop<T>(MutRef<List<T>> self)` — removes and returns the last element of the list.
- `generic Void clear<T>(MutRef<List<T>> self)` — clears all elements from the list (`len` becomes `0`, capacity is preserved).
- `generic Void reserve<T>(MutRef<List<T>> self, Uint32 min_cap)` — ensures the list has capacity for at least `min_cap` elements.

```text
mut List<Int32> xs = [];
xs.reserve(8);
xs.push(10);
xs.push(20);
Int32 last = xs.pop();
xs.clear();
```

### `write` and `print` (`std/base.klep`)

`write` and `print` overloads are provided in `std/base.klep` for `Slice<Char>`, `Int8`, `Int16`, `Int32`, `Int64`, `Uint8`, `Uint16`, `Uint32`, `Uint64`, `Float32`, `Float64`, `Bool`, and `Char`:

- **Stream writing (`write`)**:
  - `MutRef<FILE> write(MutRef<FILE> file)` — returns `file` (enables fold-call chaining).
  - `MutRef<FILE> write(MutRef<FILE> file, <T> val)` — formats and writes `val` to `file`, returning `file`.
- **Stdout printing (`print`)**:
  - **1-argument**: `PrintToken print(<T> val)` — delegates to `write(stdout(), val)` and returns a `PrintToken`.
  - **2-argument**: `PrintToken print(PrintToken token, <T> val)` — delegates to `write(stdout(), val)` and returns `token`.

Because `write` returns `MutRef<FILE>` and `print` returns `PrintToken` (with 1-argument and 2-argument overloads), multi-argument writing and printing work via fold-call syntax `write!(file, ...)` and `print!(...)`:

```text
write!(stdout(), "x = ", 42, '\n');
write!(stderr(), "err: ", true, '\n');
print(42);
print!("x = ", 42, ", ok = ", true, '\n');
```

User-defined `print` and `write` overloads (such as `Void print(MyStruct s)`) coexist with the `@std/base.klep` overloads.

### standard I/O streams (`std/base.klep`)

- `MutRef<FILE> stdin()` — returns the standard input stream (`stdin`).
- `MutRef<FILE> stdout()` — returns the standard output stream (`stdout`).
- `MutRef<FILE> stderr()` — returns the standard error stream (`stderr`).
- `Void flush(MutRef<FILE> file)` — flushes buffered output for `file` (supports UFCS, e.g., `stdout().flush()`).

```text
MutRef<FILE> out = stdout();
print("hello");
out.flush();
flush(stderr());
```


## generic functions
> each use with different type parameters causes copy of the function to be typechecked and added to the output executable.
> (lazy monomorphization)


general syntax is `generic <type> <function name> <type params> (<args>) { <stmts> }`,
where `<type params>` is `<` + one or more types separated by commas + `>`.

```text
generic T add<T>(T a, T b) {
    return a + b;
}
```

Using function `add` from the example with types `Int32` and `Float32` 
will cause the function to exist in the resulting executable twice, each time compiled for that type.

For use, with previously unused type parameters, the compiler performs checks, typechecking, inference, etc. again, 
and could find issues with ownership and types, for example using function `add` from the example with type that does not support addition.

Type parameters are deduced automatically from the call's argument types and expected return type. Deduction runs in two tiers:
1. **Exact match**: Type parameters bind directly to the passed types without auto-dereferencing bare generic parameters (so calling `generic T id<T>(T val)` with `Ref<Int32>` binds `T = Ref<Int32>`).
2. **Constrained auto-deref fallback**: If exact matching fails, return-type and structured parameters (such as `MutRef<List<T>>`) are matched first; if a bare generic parameter `T` is already bound to `U`, arguments of type `Ref<U>`, `MutRef<U>`, or `Box<U>` (including nested chains like `Ref<Box<U>>`) are unwrapped via auto-deref to match `T`.

## expressions

note: indexing accepts only Uint32 as index

### subslicing

Subslicing creates a non-owning `Slice<T>` or `MutSlice<T>` view over a contiguous half-open range `[J, K)` of elements without copying elements or allocating heap memory.

Four range forms are supported:
- `c[J..K]` — elements from `J` (inclusive) to `K` (exclusive), with length `K - J`
- `c[J..]` — elements from `J` to `c.len` (equivalent to `c[J..c.len]`)
- `c[..K]` — elements from `0` to `K` (equivalent to `c[0..K]`)
- `c[..]` — all elements (equivalent to `c[0..c.len]`)

Both `J` and `K` (when present) must be implicitly coercible to `Uint32`. Empty subslices (`J == K`, where `J <= c.len`) are valid and produce a slice with `.len == 0`. Reverse indexing (`^`) is not supported inside range bounds.

Subslicing is supported on `List<T>`, `Array<T, const N>`, `Slice<T>`, and `MutSlice<T>`, including through auto-deref (`Ref<...>`, `MutRef<...>`, `Box<...>`).

- **Result type & mutability**: Subslicing yields `MutSlice<T>` when the unwrapped container is mutable (`List<T>`, `Array<T, const N>`, `MutSlice<T>`, or accessed via `MutRef<...>` / `Box<...>`), and `Slice<T>` when accessed via `Ref<...>` or `Slice<T>`. `MutSlice<T>` implicitly converts to `Slice<T>`, so an immutable `List<T>` or `Array<T, const N>` can be subsliced into a `Slice<T>` without `mut`.
- **Borrow checking**: A subslice is a non-owning borrow with provenance tied to the underlying container. It is subject to `mut` checks, reference exclusivity (shared `Slice<T>` vs. exclusive `MutSlice<T>`), and `bound` parameter rules when returned from a function.

examples:
```text
List<Int> xs = [10, 20, 30, 40, 50];
Slice<Int> mid = xs[1..4];   // [20, 30, 40]
Slice<Int> tail = xs[2..];   // [30, 40, 50]
Slice<Int> head = xs[..3];   // [10, 20, 30]
Slice<Int> all = xs[..];     // [10, 20, 30, 40, 50]

mut List<Int> ys = [1, 2, 3, 4];
MutSlice<Int> ms = ys[1..3];
ms[0] = 99;                  // mutates ys[1] in place
```

### runtime bounds check

Indexing into `Array<T, const N>`, `List<T>`, `Slice<T>`, and `MutSlice<T>` is bounds-checked at runtime (`index < len` using unsigned 32-bit comparison).

If an index is out of bounds (`index >= len`), the program prints an error message starting on a new line and terminates with exit code `1`:

```text

<file>:<line>:<col>: runtime error: bounds check failed len=<len>, index=<index>
```

Subslicing is also bounds-checked at runtime (`start <= end` and `end <= len` using unsigned 32-bit comparisons). For `Array<T, const N>` with constant bounds satisfying `0 <= start <= end <= N`, the runtime check is folded away at compile time; invalid constant bounds (`start > end` or `end > N`) still fail at runtime.

If a subslice is out of bounds or inverted (`start > end` or `end > len`), the program prints an error message starting on a new line and terminates with exit code `1`:

```text

<file>:<line>:<col>: runtime error: slice bounds check failed len=<len>, start=<start>, end=<end>
```

The leading newline ensures the runtime error is separated from any partial output that may have been printed before the failed index or subslice access.

### comparisons

Built-in comparison operators (`==`, `!=`, `<`, `<=`, `>`, `>=`) evaluate to `Bool` and are supported for the following types:

- **Numeric primitives** (`Int8`–`Int64`, `Uint8`–`Uint64`, `Float32`, `Float64`, and aliases `Int`, `Uint`, `Float`): support all six operators (`==`, `!=`, `<`, `<=`, `>`, `>=`) with standard numeric promotion (widening and constant narrowing).
- **`Char`**: supports all six operators (`==`, `!=`, `<`, `<=`, `>`, `>=`) comparing two `Char` values by their byte/character value.
- **`Bool`**: supports equality operators (`==`, `!=`) only (`Bool` vs `Bool`); ordering operators (`<`, `<=`, `>`, `>=`) are not supported.
- **Primitive (backed) `enum`s** (e.g., `enum Flag: Uint8`): support `==` and `!=` on matching enum types (comparing their backing values), as well as numeric promotion to their backing primitive type.
- **Non-comparable types**: `struct`s, unbacked or payload `enum`s, `Array`, `List`, `Slice`, `MutSlice`, and `extern type`s do not have built-in comparison operators.

#### comparing references (`Ref<T>`, `MutRef<T>`, `Box<T>`)

Comparing `Ref<T>`, `MutRef<T>`, or `Box<T>` automatically dereferences both operands (including nested reference chains such as `Ref<Box<T>>` and mixed reference/value operands such as `Ref<Char> == Char` or `Box<Char> == Ref<Char>`) and compares their **underlying values**, not pointer or memory addresses. Because references are compared by value, comparing references to non-comparable types (for example, `Ref<MyStruct> == Ref<MyStruct>` or `Ref<FILE> == Ref<FILE>`) is rejected as a type error.


## statements

### variable declaration

general syntax is `[mut] <type> <name> = <expr>;`

Variables are immutable by default. Without `mut`, a variable cannot be reassigned, mutated through fields/elements, or mutably borrowed (`MutRef<T>`, `MutSlice<T>`, `match mut`), though it can still be moved from or borrowed immutably (`Ref<T>`, `Slice<T>`).

Declaring a `MutRef<T>` or `MutSlice<T>` binding does not require `mut` in order to mutate the referenced value (e.g. `mut Int a = 5; MutRef<Int> b = a; b = 10;`), because `b = 10;` writes through the reference to `a` rather than rebinding `b`.

examples:
```text
Int a = 1;
mut Uint16 b = (100 + 3) * 5;
mut List<Int> l = [1, 2, 3];
MutRef<List<Int>> r = l;
```

### variable value change

general syntax is `<variable name>[<accessor>] <op> <expr>;`
where `<accessor>` is either index access `[<expr>]` or field access `.<field name>`,
and `<op>` is `=`, `+=`, `-=`, `*=`, or `/=`.
Reassigning a variable or mutating its fields/elements requires the variable to be declared with `mut` (or to be a `MutRef<T>`/`MutSlice<T>` pointing to mutable data).

examples:
```text
a = 10;
b += a;
c.index = 2;
list[3] = list[2];
k.val[0].work.do[n + 4] = "Hi";
```

### string literals

Any string literal is compiled into type inferred by destination type.
Valid destination types for string literals are `Slice<Char>`, `Array<Char, const N>`, and `List<Char>`.

- **`Slice<Char>`** (default when untyped): points directly to the static string literal data without copying.
- **`Array<Char, const N>`**: copies the literal bytes into a stack-allocated array of exact length `N`.
- **`List<Char>`**: allocates a heap buffer and copies the literal bytes into it.


### cast

general syntax is `cast<T>(<expr>)`, and can be used as value inside expressions


examples:
```text
Int a = 3;
Uint b = cast<Uint>(a * 2) + 1;
Char c = cast<Char>(a);
```

### box construction

general syntax is `box(<expr>)`

examples:
```text
Int a = 5;
Box<Int> b = box(a);
Array<Bool, 3> array = [true, true, false];
Box<Array<Bool, 3>> box_array = box(array);
```


### struct construction

general syntax is `new <struct name> { [ <field name> = <expr>, ] }`

examples:
```text
Point p1 = new Point { x=10, y=20 };
TripleInt ti = new TripleInt { a=10, b=20, c=30 }; 
```

### enum construction

general syntax is `new <enum name>::<variant> [ ( [<value>, ] ) ]`, or `new <enum name>(<expr>)` to construct a primitive enum from a value of its backing type.

examples:
```text
Color c1 = new Color::Red;
Color c2 = new Color::Any(255, 255, 0);

Flag f1 = new Flag::Allow;
Flag f2 = new Flag(2);
```

For primitive enums, `new <enum name>(<expr>)` validates at runtime that `<expr>` matches one of the declared variant values; if it does not match any variant, the program prints `runtime error: invalid enum value for <enum name>` and exits with code `1`.

### if/else if/else

general syntax is `if <expr> { <stmts> } [ else if <expr> { <stmts> } ] [ else { <stmts> } ]`

examples:
```text
// single if
if 1 < 3 {
    print("hi");
}

// if + else
if a + 1 < 5 && b >= 3 {
    a += 1;
} else {
    b += 1;
}

// if + 2x else if + else
if a == 1 {
    b = 2*a;
} else if a == 2 {
    b = a / 2;
} else if a == 3 {
    b = a + 3;
} else {
    print!("error, a is ", a, "\n");
    exit(1);
}
```

### while

general syntax is `while <expr> { <stmts> }`

example:
```text
mut Uint i = 0;
while i < 10 {
    i += 1;
    print!("i is ", i);
}
```

### match

general syntax is `match [mut] <expr> { [ <val or enum pattern> => { <stmts> } ] }`

- `match <expr>` borrows the target immutably (`Ref<T>`), so pattern bindings are immutable `Ref`s for owned values and `Box<T>` (if `<expr>` is already a `MutRef<T>`, its mutability is preserved).
- `match mut <expr>` borrows the target mutably (`MutRef<T>`), producing `MutRef` pattern bindings that allow mutating matched payloads in place. It works on addressable values, `Box<T>`, `MutRef<T>`, and mutable projections (e.g., `s.field`, `arr[i]`), and is a compile-time type error when `<expr>` is an immutable `Ref<T>` or immutable projection.

```text
match x {
    0 => {
        print_str("zero");
        x += 1;
    }
    1 => {
        print_str("one");
        x += 2;
    }
    2 => {
        print_str("two");
        x += 2;
    }
    n => {
        print_str("any");
    }
}

enum Color {
    Red,
    Green,
    Blue,
    Any(Uint8, Uint8, Uint8)
}

Color c = new Color::Blue;
match c {
    Color::Red => { print("Red"); }
    Color::Green => { print("Green"); }
    Color::Blue => { print("Blue"); }
    Color::Any(r, g, b) => {
        print!("Any color (", r, ", ", g, ", ", b, ")");
    }
}

mut Option<List<Char>> res = read_line();
match mut res {
    Option::Some(list) => {
        list.push('_');
        print!(list, "\n");
    }
    Option::None => {}
}
```


## modules and imports

Each `.klep` file is a module. Module paths use `::` as a separator and resolve relative to the importing file's directory (for example, `import math;` resolves to `math.klep`, and `import geo::shapes;` resolves to `geo/shapes.klep`).

All top-level definitions in a module (structs, enums, generics, functions, and `extern` functions) are accessible when imported. Imports are not transitive—each module must import what it uses directly.

### import forms

general syntax:
- module import: `import <module_path>;`
- selective import: `import <module_path>::{ <item1>, <item2>, ... };`
- wildcard import: `import <module_path>::{*};`

examples:
```text
// module import (use qualified paths)
import geo::shapes;

// selective import (bring specific types and functions into scope)
import geo::shapes::{Vec2, Rect, make_vec, area};

// wildcard import (bring all types and functions into scope)
import math::{*};
```

### using imported types and functions

With a module import, types, enum variants, and functions are accessed via their `::`-qualified path:
```text
// geo/shapes.klep
struct Vec2 {
    Int32 x;
    Int32 y;
}

enum Color {
    Red,
    Rgb(Uint8, Uint8, Uint8)
}

Vec2 make_vec(Int32 x, Int32 y) {
    return new Vec2 { x = x, y = y };
}
```

```text
// main.klep
import geo::shapes;

Int32 main() {
    geo::shapes::Vec2 v = geo::shapes::make_vec(3, 4);
    geo::shapes::Vec2 v2 = new geo::shapes::Vec2 { x = 1, y = 2 };
    geo::shapes::Color c = new geo::shapes::Color::Rgb(255, 0, 0);
    return v.x + v2.y;
}
```

With selective or wildcard imports, imported symbols can be used directly without qualification:
```text
import geo::shapes::{Vec2, Color, make_vec};

Int32 main() {
    Vec2 v = make_vec(3, 4);
    Color c = new Color::Red;
    return v.x + v.y;
}
```

### overloading and ambiguity

- Function overloads can be imported selectively or via wildcard and resolved by argument types.
- Identical names in different modules stay isolated (e.g. `m_a::Point` and `m_b::Point` are distinct types; an imported `main` does not conflict with the entry `main`).
- If two unqualified imports bring functions with matching signatures into scope, calling the unqualified name reports an ambiguity error; use a qualified call (`m_a::calc(x)`) to disambiguate.


## function overloading

Functions (both concrete and generic) can be overloaded by arity and parameter types. When resolving a call, the compiler filters candidates by matching name, module visibility, and arity, then ranks viable candidates by **specificity**.

### specificity tiers

Each argument is scored according to how specifically the parameter type matches the argument type, from most specific (lowest penalty) to least specific (highest penalty):

1. **Exact match**: Parameter type matches the argument type directly (including `MutRef<T>` to `Ref<T>` only as widening below).
2. **Implicit conversion**:
   - Integer/float widening (e.g., `Int32` -> `Int64`, `Uint8` -> `Int64`, `MutRef<T>` -> `Ref<T>`).
   - Constant narrowing for integer/float literals that fit in the target type (e.g., `5` -> `Int8`).
3. **Structured / containing generics**: A generic parameter that wraps or embeds generic type parameters inside a concrete container or type constructor (e.g., `Box<T>`, `Ref<T>`, `Slice<T>`, `Ref<Option<T>>`, `Pair<A, B>`), matched without auto-referencing.
4. **Auto-ref / auto-deref**:
   - Auto-referencing an addressable value (or `Box<T>`) to `Ref<T>` / `MutRef<T>`.
   - Auto-dereferencing `Ref<T>`, `MutRef<T>`, or `Box<T>` to `T`.
   - Auto-dereferencing followed by implicit widening or constant narrowing.
5. **Bare / unconstrained generics**: A bare generic type parameter (e.g., `T`).

If a generic parameter requires auto-referencing (for example, passing `Int32` to `generic f<T>(Ref<T>)`), the auto-ref penalty is added on top of the structured generic penalty so it ranks below direct structured generics and concrete auto-ref matches. Likewise, if a constrained bare generic parameter requires auto-dereferencing (for example, passing `Ref<Char>` to `T` when `T = Char` is bound by another parameter), the auto-deref penalty is added on top of the bare generic penalty so it ranks below non-deref generic matches and concrete matches.

```text
Void print(Int64 x) { ... }
generic Void print<T>(T x) { ... }

Int32 n = 42;
print(n); // selects print(Int64) via implicit widening (tier 2) over print<T>(T) (tier 5)
```

```text
Int64 score(MutRef<Int32> r) { ... }
Int64 score(Int32 v) { ... }
generic Int64 score<T>(Box<T> b) { ... }

Box<Int32> bx = box(10);
score(bx); // selects score<T>(Box<T>) (tier 3) over auto-ref/auto-deref (tier 4)
```

### generic specificity depth ranking

When multiple generic overloads are viable, they are compared first by fewest auto-referenced arguments, then by fewest auto-dereferenced arguments, and then by **type specificity depth** per argument:

- Bare generic type parameters (`T`) have depth `1`.
- Concrete leaf types (`Int32`, `Char`, `MyStruct`, etc.) have depth `2`.
- Container and generic types (`Ref<...>`, `MutRef<...>`, `Box<...>`, `Slice<...>`, `MutSlice<...>`, `List<...>`, `Array<...>`, `Option<...>`, `Pair<...>`) have depth `1 + max(contained depths)`.

Deeper / more specific patterns win regardless of declaration order:

```text
generic Int32 inspect<T>(T x) { return 1; }
generic Int32 inspect<T>(Ref<T> x) { return 2; }
generic Int32 inspect<T>(Ref<Option<T>> x) { return 3; }

// Specificity order: Ref<Option<T>> (depth 3) > Ref<T> (depth 2) > T (depth 1)
// Similarly, Ref<Int32> (depth 3) beats Ref<T> (depth 2).
```

### multi-argument dominance and ambiguity

- **Concrete vs. concrete**: Candidate `A` dominates `B` if every argument of `A` is at least as specific as `B` and at least one argument is strictly more specific. If no single candidate dominates all others, the call is reported as ambiguous.
- **Generic vs. generic**: Candidate `A` dominates `B` if `A` has fewer auto-referenced arguments, or equal auto-referenced arguments and fewer auto-dereferenced arguments, or equal auto-referenced and auto-dereferenced arguments and every parameter of `A` has specificity depth greater than or equal to `B` with at least one strictly greater. If no unique dominant generic candidate exists and no concrete candidate has a lower total penalty, the call is reported as ambiguous.
- **Concrete vs. generic**: Total penalties are summed across all arguments; the lower total penalty wins (with ties broken in favor of concrete overloads).

