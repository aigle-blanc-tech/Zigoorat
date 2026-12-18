# Zigoorat Programming Language

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![Version](https://img.shields.io/badge/version-0.1.0-blue.svg)

**A statically-typed, compiled, systems-level language with a bracket-based syntax, built from scratch in C.**

Zigoorat compiles to self-contained C (via an embedded runtime), then to native binaries through any C compiler — giving you Rust-style native performance with a syntax where **every block is `[ ... ]`**.

```zig
fn greet(name: string) -> void [
    zignt(zi"Hello, {name}!");
];

fn main() -> void [
    greet("World");
];

main();
```

### Feature highlights

- **Bracket syntax everywhere** — functions, loops, conditions, structs: `[ ... ]`
- **Rich built-in types** — `int` `float` `string` `bool`, auto-growing `int[]`, 2-D `int[][]`, heterogeneous `list`, `dict` (with `.add` and key+value loops), `struct` with constructors/methods (`this`), unions (`A | B`), and `any` for dynamic returns
- **Python-style nested collections** — dicts in lists, lists in dicts, arbitrary depth; `Nil` null literal
- **Error handling** — `ztry` / `zcatch` / `zfinally` / `zthrow`, catchable division-by-zero, catchable `assert`
- **Expressive control flow** — standalone `if`, `if`-expressions, `while`/`do-while`, direction-aware and collection/dynamic-bound `loop`, `match`, `break`/`continue`
- **String interpolation** — `zi"Hi, {name}! — value: {x * 2}"`
- **Rich diagnostics** — stored source lines, error/warning carets at exact columns, contextual hints, compile-time warnings
- **Stdlib imports** — `zig math;` `zig stream;`
- **Self-contained output** — generated C embeds the runtime; 15-file test suite doubles as language documentation

---

## Table of Contents

1. [Quick Start](#quick-start)
2. [Lexical Structure](#lexical-structure)
3. [Type System](#type-system)
4. [Variables & Declarations](#variables--declarations)
5. [Operators](#operators)
6. [Functions](#functions)
7. [Control Flow](#control-flow)
8. [Data Structures](#data-structures)
9. [Structs & Object-Oriented Programming](#structs--object-oriented-programming)
10. [Strings & Interpolation](#strings--interpolation)
11. [Built-in Functions](#built-in-functions)
12. [Error Handling](#error-handling)
13. [Modules & Imports](#modules--imports)
14. [Program Entry Points](#program-entry-points)
15. [Complete Example](#complete-example)
16. [Diagnostics](#diagnostics)
17. [Compiler Architecture](#compiler-architecture)
18. [Project Structure](#project-structure)
19. [Build & Test](#build--test)
20. [Known Limitations](#known-limitations)
21. [Roadmap](#roadmap)
22. [License](#license)

---

## Quick Start

### Build the compiler

```bash
# Windows
build.bat

# Unix / MinGW / Cygwin
make
```

This produces `zgc.exe` (or `zgc`). Requirements: any C11 compiler (gcc/clang).

### Compile and run a program

```bash
zgc program.zg -o program        # compile to native executable
.\program                        # run it (Windows: .\ prefix required)

zgc program.zg -S                # emit generated C source only (program.c)
zgc program.zg -v                # verbose: show each compilation phase
zgc program.zg -O0 -o program    # optimization level passed to the C compiler
```

The generated C file is **self-contained** — the Zigoorat runtime (dynamic
arrays, lists, dictionaries, string conversion) is embedded directly in it,
so only `-lm` is needed at link time.

---

## Lexical Structure

### Comments

```zig
// single-line comment

["multi-line comment
 that can span many lines,
 or serve as docstrings"]
```

> **Comment rules:**
> - `["` opens a comment; the **first `"]` closes it**
> - A `["` at the **start of a line** is always a comment — even directly
>   after a `];` or `}`-like line (no backslash escaping: write `["`,
>   never `\["`)
> - Mid-line, `["` is a comment unless it directly follows an expression
>   (identifier, `)`, `]`, or a string) — that keeps indexing working:
>   `d["key"]` is an index; `helper(); ["note"]` is a comment
> - Unterminated comments are a compile error:
>   `error: unterminated multi-line comment (expected [" ... "])`
> - **Limitation:** since the first `"]` closes the comment, comment text
>   must not contain a `"` immediately followed by `]` (e.g. don't write
>   `d["k"]` inside comment content)

### Identifiers & Keywords

Identifiers: `[a-zA-Z_][a-zA-Z0-9_]*`

| Category | Keywords |
|---|---|
| Definitions | `fn` `struct` `zig` `const` |
| Types | `int` `float` `string` `bool` `void` `list` `dict` `any` |
| Control | `if` `elif` `else` `while` `do` `loop` `in` `match` `default` `break` `continue` `return` |
| Errors | `ztry` `zcatch` `zfinally` |
| Logic | `and` `or` `not` |
| Casting | `as` |
| Objects | `this` |
| Literals | `true` `false` `Nil` |

### Literals

```zig
42          // int (64-bit signed)
3.14        // float (64-bit)
'hello'     // string — single quotes
"hello"     // string — double quotes
true        // bool
Nil         // null — empty list/dict, null any
{1, 2, 3}   // list literal
```

---

## Type System

| Type | Syntax | C representation | Notes |
|---|---|---|---|
| Integer | `int` | `int64_t` | 64-bit signed |
| Float | `float` | `double` | 64-bit |
| Boolean | `bool` | `bool` | `true` / `false` |
| String | `string` | `char*` | both quote styles |
| Void | `void` | `void` | no return value |
| Dynamic array | `int[]` | `ZgIntArr` | auto-growing |
| Fixed array | `int[N]` | `ZgIntArr` | reserved capacity |
| 2-D array | `int[][]` | `ZgIntArr2D` | auto-growing rows |
| List | `list` | `ZgList` | heterogeneous, tagged |
| Dictionary | `dict` | `ZgDict` | string keys; `.add(k, v)` |
| Struct | `struct Name [...]` | `typedef struct` | user-defined |
| Union | `A \| B` | first member | e.g. `list \| int[]` |
| Dynamic | `any` | `ZgAny` (tagged) | functions that don't commit to a type |

---

## Variables & Declarations

Every variable is declared with an explicit type (`name: type`):

```zig
x: int = 10;
pi: float = 3.14;
msg: string = "hi";
ok: bool = false;
```

**Declaration without initializer** gets a type-appropriate default:

| Type | Default |
|---|---|
| `int` | `0` |
| `float` | `0.0` |
| `bool` | `false` |
| `string` | `""` |
| `list` | empty list |
| `dict` | empty dict |
| `int[]` | empty array |
| `int[N]` | capacity-N array |
| `int[][]` | empty 2-D array |
| struct | zeroed fields |

---

## Operators

### Precedence (lowest → highest), C-like

| Level | Operators |
|---|---|
| 1 | `or` |
| 2 | `and` |
| 3 | `\|` (bitwise or) |
| 4 | `^` |
| 5 | `&` |
| 6 | `==` `!=` |
| 7 | `<` `>` `<=` `>=` |
| 8 | `<<` `>>` |
| 9 | `+` `-` |
| 10 | `*` `/` `%` |
| 11 | unary `-` `not` `~` `++` `--`, `as` casts, postfix `++`/`--` |

### Compound assignment

```zig
x += 1;   x -= 1;   x *= 2;   x /= 4;
x &= 3;   x |= 8;   x ^= 1;   x <<= 2;   x >>= 3;
```

### Increment / decrement

```zig
x++;            // postfix: returns old value
++x;            // prefix
y = x--;        // y gets the old x, then x decreases
```

### Bitwise operators

```zig
a & b    // AND        a << 2   // shift left
a | b    // OR         a >> 1   // shift right
a ^ b    // XOR        ~a       // bitwise NOT
```

### Ternary conditional

```zig
best: int = n > 5 ? n : 0;      // C-style
best: int = if n > 5 [n] else [0];  // Zigoorat if-expression (equivalent)
```

### Type casts with `as`

```zig
i: int    = 7.9 as int;      // 7   (truncates)
s: string = 42 as string;    // "42"
b: bool   = 1 as bool;
f: float  = 3 as float;      // 3.0
```

Casts to `string` use the runtime converters; numeric casts map directly
to C casts.

### Polymorphic `+`

- **int/float operands** → arithmetic addition
- **any string-ish operand** → concatenation, with automatic conversion:

```zig
n: int = 5;
s: string = "AdBC";
zignt(zi"{n + s}");        // prints: 5AdBC
```

### String comparison

`==` and `!=` on strings compare **by content** (compiled to `strcmp`),
not by pointer.

---

## Functions

```zig
fn add(a: int, b: int) -> int [
    return a + b;
];

fn greet(name: string) -> void [      // '-> void' must be written explicitly
    zignt(zi"hi {name}");
];
```

- Blocks are `[ ... ]`, terminated by an optional `;`
- **Return types are mandatory** — every function and method must declare
  `-> type` (use `-> void` explicitly for none); omitting it is a compile
  error
- Functions with the same names as C library functions are safe — the
  compiler prefixes all generated functions (`zgfn_add`)

### The `any` return type

When a function doesn't know (or doesn't want to commit to) what it
returns, declare `-> any`. Values are boxed automatically by their static
type and unboxed on print, interpolation, and `as` casts:

```zig
fn classify(x: int) -> any [
    if x > 0 [
        return "positive";     // string
    ];
    if x < 0 [
        return -1;             // int
    ];
    return 0.0;                // float
];

a: any = classify(5);
zignt(zi"{a}");                // positive
n: int = classify(-3) as int;  // -3   (runtime unbox)
s: string = 99 as any as string; // "99"

e: any;                        // uninitialized → null
fn nothing() -> any [
    return;                    // bare return → null
];
```

`any` also works as a variable type, struct field, and constructor
parameter; assignment to an `any` target boxes the value automatically.
`any` is contextual — it's only special in **type position**, so it can
still be used as a normal identifier. Arithmetic/comparison directly on
`any` values is not supported — cast first with `as`.

---

## Control Flow

### if / elif / else

```zig
// standalone — no else required
if x > 0 [
    zignt("positive");
];

// full chain
if score >= 90 and grade == 'A' [
    zignt("excellent");
] elif score >= 60 [
    zignt("pass");
] else [
    zignt("retry");
];
```

Notes:
- The `if` statement works **alone** — `elif`/`else` are always optional
- The closing `]` of a then-block may be omitted before `else`/`elif`
  (both `] else [` and `else [` styles are accepted)
- Conditions may use containers directly — a non-empty `list`/array/`dict`
  is truthy (compiled to a `.len > 0` check)

### while / do-while

```zig
n: int = 5;
while n != 0 [
    zigint(n);
    n -= 1;
];

d: int = 0;
do [                          // body runs at least once
    d += 1;
] while d < 3;                // → d == 3
```

### loop — range and collection loops

```zig
loop i: int in 4:8 [          // ascending, exclusive end: 4 5 6 7
    zigint(i);
];

loop item: int = 13:11 [      // descending when start > end: 13 12
    zignt(zi"{item}");
];

loop i: int in len(arr) [     // single numeric bound → 0 : len(arr)
    zignt(zi"{arr[i]}");
];

nums: int[];
nums[0] = 5; nums[1] = 10;
loop v: int in nums [         // collection bound → iterate ELEMENTS
    zigint(v);                // prints 5, 10
];
```

Numeric direction is resolved **at runtime**, so `a:b` works even when the
bounds are expressions. When the single bound is an array, the loop
iterates its elements instead.

### match

```zig
match code [
    200 => zignt("OK");
    404 => zignt("Not Found");
    default => zignt(zi"code {code}");
];
```

### break & continue

```zig
i: int = 0;
while i < 10 [
    i += 1;
    if i == 4 [
        break;             // exits the innermost loop
    ];
    if i % 2 == 0 [
        continue;          // skips to the next iteration
    ];
    zigint(i);
];
```

**Semantics (C-like):**
- `break` exits the **innermost** enclosing loop *or* match
- Inside a `match` body, `break` exits the match itself — not the loop
  wrapping it. To exit a loop from within a match, put the `break` in an
  `if` outside the match
- In nested loops, `break` affects only the loop it appears in

### if-expression (ternary form)

In expression position (e.g. the right side of an assignment), `if`
produces a value:

```zig
best: int = if a > b [a] else [b];
```

---

## Data Structures

### Arrays

```zig
fixed: int[7];               // reserved capacity of 7
fixed[0] = 10;
fixed[2] = 30;               // out-of-range writes auto-grow safely

dyn: int[];                  // dynamic, starts empty
dyn[0] = 1;                  // indexed assignment auto-grows

part: int[] = dyn[0:2];      // slicing produces a new array
len(part);                   // 2
```

### Strings: indexing & slicing

```zig
word: string = "Zigoorat";
word[0];          // "Z"   — 1-char string (out of range → "")
word[1:4];        // "igo" — slice [start:end), end clamped to length
```

### 2-D arrays & slicing

```zig
m: int[][];                  // dynamic 2-D array
m[0][0] = 6;
m[0][1] = 3;
m[0][2] = 2;

loop i: int in len(m[:]) [   // m[:] → logical column count
    zignt(zi"{m[:][i]}");    // m[:][i] → row 0, element i
    zignt("\n");
];                           // prints 6 3 2
```

### Dictionaries

```zig
ages: dict;                          // string keys → dynamic values
ages["Ali"] = 20;                    // indexed assignment
ages.add("Hasan", 14);               // .add(key, value) method
zignt(zi"Ali is {ages['Ali']}");     // read back
```

- **`dict`** is the declaration form; **`.add(key, value)`** is the
  dictionary counterpart of `list.append`
- Both styles can be mixed on the same dictionary
- The old `set K` / `set K[V]` syntax has been **removed** — using it is
  a compile error that points to `dict`
- Integer values are stored inline (no heap pointer per value); floats,
  strings, lists and arrays are boxed automatically. Reading an untyped
  `dict` entry back as an integer is exact; other value kinds are best
  stored through `.add` (typed reads arrive with the type-checker work)

### Lists (heterogeneous)

```zig
things: list;
things = {1, 'a', 4.0, true};        // any mix of types
zignt(zi"{things}");                 // prints: [1, a, 4, true]
things.append("more");
```

**Element access & iteration** — elements read back as `any` (tag-aware),
with automatic unboxing into declared types:

```zig
nums: list;
nums = {1, 2, 3};

first: int = nums[0];                // auto-unbox any → int (1)
s: string = nums[1] as string;       // explicit cast when needed

loop n: int in nums [                // element iteration
    zigint(n);                       // 1 2 3
];
loop f: float in nums [ ... ];       // unboxes to float
loop w: string in nums [ ... ];      // unboxes to string (best-effort)

i: int = 0;
while i < len(nums) [                // classic index pattern
    zigint(nums[i] as int);
    i += 1;
];
```

Out-of-range list reads yield `null` (no crash).

### Iterating dictionaries

```zig
scores: dict;
scores.add("ali", 90);
scores.add("hasan", 85);
scores.add("reza", 78);

loop k: string in scores [              // iterates KEYS
    zignt(zi"{k}={scores[k]} ");        // ali=90 hasan=85 reza=78
];

loop k: string, v: string in scores [   // KEYS + VALUES
    zignt(zi"{k}={v}");
];

loop k: any, v: any in scores [         // fully dynamic form
    zignt(zi"{k}={v}");
];
```

Dict values are stored **tagged** (like `any`), so value iteration and
reads are honest for every value kind; missing keys read back as `null`.

`while` works with any collection via the length pattern:
`while i < len(coll) [ ... ];`

**Dynamic bounds** — a loop bound may be any expression, including an
indexed read. When the bound is an `any` (e.g. a dict stored inside a
list), the collection is resolved at runtime by its tag:

```zig
mylist: list = Nil;
loop i: int in 3:12 [
    mydict: dict = Nil;
    mydict.add(zi"{i}", i*2);
    mylist.append(mydict);
];

index: int = 0;
while index < len(mylist) [
    loop k: any, v: any in mylist[index] [     // dict read from list!
        zignt(zi"Item {index}: {k} = {v}");
    ];
    zignt("\n");
    index ++;
];
```

Dispatch rules for `any` bounds: dict → key (and key+value) iteration,
list → element iteration, `int[]` → element iteration; any other value
throws a catchable `cannot iterate this value` error.

Each element carries a type tag (int / float / string / bool), so lists
print and convert correctly. Loop variables declared `any` receive the
element untouched:

```zig
loop f: any in mixed [                  // mixed = {1.5, 2.25, 3.125}
    zignt(zi"{f} ");                    // 1.5 2.25 3.125
];
loop w: any in words [                  // words = {1, 'two', 3}
    zignt(zi"[{w}]");                   // [1][two][3]
];
```

### The `Nil` literal

`Nil` is the null literal — assigning it yields the empty/null value of
the declared type:

```zig
words: list = Nil;        // empty list
my_dict: dict = Nil;      // empty dict
nothing: any = Nil;       // null any — prints "null"
zignt(zi"{Nil}");         // null
```

### Nested collections (Python-style)

Lists and dicts can hold **any** value kind, including other lists,
arrays and dicts — in both directions:

```zig
mydict: dict = Nil;
mydict.add("Ali", 23);
mydict.add("Hasan", 18);

mylist: list = Nil;
mylist.append(mydict);            // dict inside a list
zignt(mylist);                    // [{Ali: 23, Hasan: 18}]

inner: dict = Nil;
inner.add("x", 1);
mydict.add("nested", inner);      // dict inside dict
mydict.add("items", {10, 20});    // list inside dict

outer: list = Nil;
outer.append({1, 2});             // list inside list
outer.append(3.5);
zignt(zi"{outer}");               // [[1, 2], 3.5]

deep: list = Nil;                 // arbitrary depth
row: list = Nil;
cell: dict = Nil;
cell.add("v", 99);
row.append(cell);
deep.append(row);
zignt(zi"{deep}");                // [[{v: 99}]]
```

Rendering: lists/arrays print as `[1, 2]`, dicts as `{key: value}`,
recursively at any depth. Dicts also print directly (`zignt(mydict)`).
Nested collections are stored as **snapshot copies** (value semantics):
mutating the original after appending does not change what was stored.

---

## Structs & Object-Oriented Programming

```zig
struct Person [
    name: string;
    familyname: string;
    scores: list | int[];             // union field → uses first member

    // ── Constructor: 'this' MUST be the first parameter ──
    fn _init(this, name: string, familyname: string, scores: list | int[]) -> void [
        this.name = name;
        this.familyname = familyname;
        this.scores = if scores [scores] else [{}];
    ];

    // ── Methods: 'this' MUST be the first parameter ──
    fn mean_scores(this) -> float [
        if this.scores [
            mean: float = sum(this.scores) / len(this.scores);
            return mean;
        else [
            return 0;
        ];
    ];

    fn full_name(this, separator: string) -> string [
        return this.name + separator + this.familyname;
    ];

    fn add_score(this, value: int) -> void [
        this.scores.append(value);
    ];
];
```

### Naming & `this` rules (enforced by the compiler)

- **Struct names are case-sensitive** and **must start with an uppercase
  letter** (`Person`, not `person`) — never a digit or lowercase:

```
error: struct name 'person' must start with an uppercase letter
       (struct names are case-sensitive)
```

| Context | Requirement |
|---|---|
| `_init` constructor | `this` **must** be the first parameter |
| Any struct method | `this` **must** be the first parameter |
| Free function | `this` is **rejected** |

Violations are hard compile errors:

```
error: struct method 'get' must declare 'this' as its first parameter
error: 'this' is only allowed in struct methods and constructors (_init)
```

### Construction

```zig
// named arguments; order doesn't matter, missing params get defaults
student: Person = Person(name='Hasan', familyname='Rezaie');
student.scores = {12, 15, 18, 15};
zigint(student.mean_scores());     // 15
student.add_score(20);             // mutates through this
zignt(zi"{student.full_name(' ')}");
```

Defaults for omitted constructor parameters: `0`, `0.0`, `false`, `""`,
empty `list` / `dict` / `int[]` / `int[][]`, zeroed structs.

---

## Strings & Interpolation

```zig
name: string = "Zigoorat";
version: int = 1;
ratio: float = 2.5;

zignt(zi"Language: {name}, v{version}, ratio: {ratio}");
```

- `zi"..."` — interpolated string; `{expr}` segments are type-converted
  automatically (ints via `%lld`, floats via `%g`, lists rendered as
  `[...]`, bools as `true`/`false`)
- Expressions inside `{}` can be arbitrary: `{a + b}`, `{obj.field}`,
  `{obj.method()}`, `{arr[0]}`
- Escapes: `\n` `\t` `\\` `\"`

---

## Built-in Functions

| Function | Purpose | Example |
|---|---|---|
| `zignt(...)` | print any values (multiple args allowed) | `zignt("a=", 1);` |
| `zigint(x)` | print an integer | `zigint(42);` |
| `len(x)` | length of string/array/list/dict; `len(m[:])` → 2-D column count | `len(s)` |
| `sum(x)` | sum of an `int[]` or `list` of ints (returns float) | `sum(scores)` |
| `assert(c)` / `assert(c, "msg")` | throw a catchable error if `c` is false | `assert(x > 0);` |
| `zthrow([msg])` | raise an error, caught by the nearest `zcatch` | `zthrow("oops");` |

### const declarations

```zig
const MAX: int = 100;        // initializer required
const NAME: string = "zg";
```

Emitted as C `const` — writing to a const is a compile error.

---

## Error Handling

Keywords: `ztry` / `zcatch` / `zfinally` / `zthrow`

```zig
ztry [
    // risky code
    q: int = 100 / d;
    zthrow(zi"custom: {detail}");
] zcatch err: string [
    // error handling — err holds the message
    zignt(zi"caught: {err}");
] zfinally [
    // ALWAYS runs: normal completion, caught error, or propagation
    cleanup();
];
```

- The error binding is **optional**: `zcatch [ ... ]` works too
- The binding may omit the type: `zcatch e [ ... ]`
- `zcatch` may be **omitted when `zfinally` is present**:
  `ztry [ ... ] zfinally [ ... ]` — the error propagates after the
  finally block runs
- A trailing `;` after the last block is optional

### `zfinally` guarantee

| Path | Order of execution |
|---|---|
| try completes normally | try body → finally |
| error caught | try body → catch → finally |
| no catch at this level | try body → finally → **propagate** |
| error thrown *from the catch* | catch (partial) → finally → **propagate** |
| uncaught anywhere | finally blocks run innermost-out → stderr + exit(1) |

Caveat (inherent to the `setjmp` mechanism, documented): a `return`,
`break`, or `continue` **inside the try body** skips the finally block —
use `zfinally` for error-path cleanup, not for control-flow-sensitive
teardown. (Full exception-region support is on the roadmap.)

### What throws

| Source | Example |
|---|---|
| Explicit | `zthrow("message")` / `zthrow(zi"interp {x}")` |
| Integer division/modulo by zero | `100 / 0`, `x %= 0` (checked at runtime) |
| Failed assertion | `assert(c)` / `assert(c, "msg")` |

Float division by zero follows C semantics (±inf) and is **not** catchable.

### Semantics

- Errors unwind to the **nearest enclosing `zcatch`**; handlers compose:
  a `zthrow` inside a catch block propagates outward
- **Uncaught** errors print `Zigoorat error: <msg>` to stderr and exit
  with status 1
- A caught error does **not** stop loops — the enclosing iteration
  continues after the handler (see `tests/test_error.zg` case 9)
- Implemented with a `setjmp`/`longjmp` handler stack in the runtime;
  as in C, local variables *modified inside the try body* have
  indeterminate values in the handler — read them before throwing or
  pass data through globals/messages

---

## Modules & Imports

```zig
zig math;        // imports stdlib/math.zg
zig stream;      // imports stdlib/stream.zg

fn main() -> void [
    zigint(abs(-5));          // imported functions are callable
    zigint(factorial(5));     // even recursive ones
    zignt(repeat("ab", 3));   // ababab
];

main();
```

Import rules:

- Resolved from `stdlib/<name>.zg` **relative to the working directory**
  at compile time; imported functions become part of the program
- **Call order is free** — prototypes are emitted for every function,
  so imported (or forward-declared-local) functions can be called from
  anywhere, including from functions defined earlier
- **Nested imports work** — a library may itself `zig` other libraries;
  the resolver follows the chain (cycles and duplicate imports are
  ignored safely)
- **Name collisions are compile errors** pointing at the first
  definition:

```
error[prog.zg:4:1]: duplicate function 'repeat' — already defined
(locally or by an import); the first definition is shown below
4 | fn repeat(s: string, n: int) -> string [
  |  ^
```

- A missing library is a **warning** (with position); the program still
  compiles — but calling its functions will fail

Shipped libraries:

- **`math.zg`** — `abs`, `max`, `min`, `pow`, `factorial`, `gcd`
- **`stream.zg`** — `print_int`, `print_str`, `print_newline`, `repeat`, `line`

---

## Program Entry Points

Zigoorat programs have **two** equivalent entry styles:

### 1. Top-level statements (script style)

Every top-level statement runs in order — the compiler wraps them in the
C `main()`:

```zig
x: int = 4;
zigint(x * 2);          // runs automatically
```

### 2. Functions + main guard (application style)

```zig
fn main() -> void [
    zignt("app started");
];

if _name == "_main" [
    main();
];
```

The `if _name == "_main"` guard is recognized as the entry marker and its
block is emitted as the program entry. A user-defined `fn main` is renamed
internally (`zg_main`) so it never collides with the C runtime.

---

## Complete Example

```zig
// fizzbuzz.zg — loops, conditionals, match, interpolation

fn main() -> void [
    loop n: int in 1:16 [
        if n % 15 == 0 [
            zignt("FizzBuzz\n");
        elif n % 3 == 0 [
            zignt("Fizz\n");
        elif n % 5 == 0 [
            zignt("Buzz\n");
        else [
            match n [
                7 => zignt("Seven!\n");
                default => zignt(zi"{n}\n");
            ];
        ];
    ];
];

main();
```

---

## Diagnostics

Errors, warnings, and source-line reporting

The compiler stores every line of your source file and reports problems
with the offending line and a caret under the exact column:

```
error[my_test.zg:1:19]: function 'helper' must declare a return type (use '-> type', or '-> void' for none)
1 | fn helper(x: int) [
  |                    ^
```

Errors pinpoint the token involved. Common mistakes get contextual hints:

```
error[my_test.zg:5:1]: unexpected token '\' — backslash is not Zigoorat syntax (multi-line comments are [" ... "] with no escaping)
5 | \["this is a wrong comment attempt"\]
  |  ^
```

**Warnings** never fail the build — they inform and summarize at the end
(`compiled with 2 warning(s)`):

```
warning[foo.zg:2:17]: constant division by zero — this will throw at runtime (catchable with ztry)
2 |     a: int = 10 / 0;
  |                  ^
warning[foo.zg]: program has no entry point — no top-level code, no "_main" guard, and no fn main; the program will do nothing when run
```

Current warnings:

| Warning | Meaning |
|---|---|
| constant division by zero | `x / 0` or `x % 0` with a literal 0 divisor — compiles, throws at runtime (catchable) |
| no entry point | nothing will run — no top-level statements, no `_main` guard, no `fn main` |

Diagnostics flow: parse errors stop before codegen (no point warning
about a program that can't be parsed); lexer errors (unterminated
comments) count as compile errors. Error output is capped at 30 per
run to avoid flooding.

---

## Compiler Architecture

```
  program.zg
      │
      ▼
  ┌─────────┐   tokens (keywords carry no text; zi"..." lexed as one token)
  │  Lexer  │──► // comments, ["..."] comments, two quote styles
  └─────────┘
      │
      ▼
  ┌─────────┐   AST (arena-allocated, zero individual frees)
  │ Parser  │──► recursive descent + precedence climbing
  └─────────┘    speculative '[' disambiguation (index vs block)
      │
      ▼
  ┌───────────┐  symbol table with scopes, best-effort type inference
  │ Codegen   │─► Visitor pattern over the AST
  └───────────┘  Builder pattern: Buf accumulates C output
      │
      ▼
  program.c  (self-contained: embedded runtime)
      │
      ▼
  cc / gcc -lm  ──►  native executable
```

### Design patterns used

| Pattern | Where |
|---|---|
| **Arena allocation** | `src/utils/arena.c` — O(1) alloc, bulk free for AST/parse memory |
| **Visitor** | `cg_gen_expr` / `cg_gen_stmt` dispatch per node kind |
| **Builder** | `Buf` incremental string construction for the C output |
| **Strategy** | `cg_type_name` / `infer_type` choose C representations |
| **Speculative parsing** | `[` tried as index, rolled back to block-start on failure |
| **Two-pass codegen** | pass 1 registers structs/functions; pass 2 emits code |

### The `[` disambiguation rule

Zigoorat uses `[ ]` for **both** indexing (`d["k"]`) and blocks
(`if x [ ... ]`). The parser resolves this speculatively — a `[` becomes
an index only if:

1. it closes with `]` **on the same line**, and
2. it is not followed by `else` / `elif`, and
3. it does not appear in a control-flow condition position

otherwise the lexer state is restored and the `[` starts a block. This is
why `if x [ ... ]`, `match v [ ... ]`, `fn f() -> int [ ... ]`, and
`d["key"]` all coexist unambiguously.

---

## Project Structure

```
zigoorat/
├── LICENSE                  # MIT license
├── README.md                # this file
├── build.bat                # Windows build script
├── Makefile                 # make / make test / make clean
├── src/
│   ├── main.c               # driver: phases, imports, cc invocation
│   ├── compiler/
│   │   ├── lexer.c/h        # tokenizer
│   │   ├── parser.c/h       # recursive descent parser
│   │   ├── ast.c/h          # AST nodes + constructors
│   │   ├── symbols.c/h      # scoped symbol table
│   │   └── codegen.c/h      # AST → C (embeds the runtime)
│   └── utils/
│       ├── arena.c/h        # arena allocator
│       ├── buf.c/h          # dynamic string buffer
│       └── srcdiag.c/h      # stored source lines + error/warning printer
├── stdlib/
│   ├── math.zg
│   └── stream.zg
└── tests/
    ├── test_basic.zg        # functions + arithmetic
    ├── test_loop.zg         # range & while loops
    ├── test_features.zg     # unary, compound assign, standalone if
    ├── test_control.zg      # break / continue / nesting / match
    ├── test_advanced.zg     # ++ -- bitwise ternary do-while assert
    │                        #   const casts string slices array loops
    ├── test_error.zg        # ztry / zcatch / zfinally / zthrow,
    │                        #   14 scenarios incl. propagation
    ├── test_any.zg          # 'any' return type: boxing, casts, null
    ├── test_dict.zg         # 'dict' type + .add method
    ├── test_iter.zg         # iteration: list/dict/array loops, while
    ├── test_kv.zg           # dict k+v loops, any loops, Nil literal
    ├── test_nesting.zg      # nested lists/dicts (Python-style)
    ├── test_dynamic.zg      # dynamic loop bounds (dict-in-list k+v)
    ├── test_comment.zg      # multi-line comment rules
    ├── test_import.zg       # 'zig' imports: calling stdlib functions
    ├── test_patterns.zg     # all 16 language patterns
    └── test_struct.zg       # structs, this-rules, methods
```

Generated files (`*.exe`, `*.c` outputs, `*.o`) are build artifacts —
`make clean` removes them.

---

## Build & Test

```bash
make            # build zgc
make test       # compile & run the whole test suite
make clean      # remove artifacts

# Windows
build.bat
zgc.exe tests\test_patterns.zg -o tests\tp.exe && tests\tp.exe
```

Every test file is both a regression test and a runnable language
demonstration — `tests/test_patterns.zg` exercises all 16 language
patterns end-to-end and prints `ALL PATTERNS PASSED`.

---

## Known Limitations

Documented honestly — each is a candidate for future work:

1. **No indexing inside `if`/`while` conditions** — in `if arr[0] == 1 [`,
   the `[` after the condition always starts the block (disambiguation
   rule above). Index in a variable first: `v: int = arr[0]; if v == 1 [`.
   (Loop bounds are the exception — `loop k, v in mylist[index] [ ... ]`
   works via speculative indexing.)
2. **Type inference is best-effort** — there is no full type checker yet;
   printing/concatenation rely on declared types and simple promotion
   rules. Type errors surface as C compiler errors.
3. **Union types** (`A | B`) use the **first member's** representation.
4. **Imports** resolve only from `stdlib/` relative to the working
   directory; there is no package manager or search path.
5. **No borrow checker / ownership** — memory is managed like C (the
   runtime leaks small allocations by design at this stage).
6. **Single-threaded compilation** — no incremental or parallel builds yet.
7. **List/dict iteration is best-effort for mixed types** — `loop x: int
   in list` unboxes each element by tag; a string element converts
   best-effort (atoi-style), a float element truncates. Declare the loop
   variable to match the elements you iterate, or use `any`.
8. **`const` is not enforced by the Zigoorat checker** — the C compiler
   catches writes; there is no pre-C diagnostic yet.
9. **`return`/`break`/`continue` inside a try body skip `zfinally`** —
   full exception-region support (finally-safe control flow) is planned.
10. **1-D `int[]` reads are unchecked** — reads past the end are raw C
    access (planned: trap-and-catch). Everything else is already safe on
    out-of-range reads: `list` → `null`, `dict` → `null`, string index →
    `""`, slices → clamped, 2-D arrays → `0`.

## Roadmap

- [ ] Full type checker with diagnostics
- [ ] 2-D row iteration (`loop row in m`)
- [ ] Exception regions: finally-safe `return`/`break`/`continue`
- [ ] Checked (catchable) out-of-bounds array reads
- [ ] Ownership & borrow checking (Rust-grade safety)
- [ ] Enums
- [ ] `defer` blocks
- [ ] Direct machine-code backend (bypass C)
- [ ] Incremental + parallel compilation
- [ ] Package manager & search paths
- [ ] LSP server & formatter

---

## License

Zigoorat is released under the **MIT License** — see [LICENSE](LICENSE).

Copyright (c) 2026 Zigoorat Project Authors.

In short: use, modify, merge, publish, distribute, sublicense, and sell
copies — commercial use included — as long as the copyright and permission
notice are kept. The software is provided "as is", without warranty of any
kind.

---

**Zigoorat v0.1.0** — design it, bracket it, compile it.
*Released under the MIT License.*