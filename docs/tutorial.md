# Prismflow: a language tutorial

## Introduction

Prismflow (formerly Prism) is a small language with no `if`, no `for` and no `while`. Conditions are written with the `is` expression, and repetition is done with streams. This tutorial goes from the first program to parallel code. You can run every example in the Prismflow playground.

The first program:

```python
putln("Hello, world!")
```

In the playground, click "Run" and the result appears in the output window. If the program waits for input, an input line appears under the output window. You can also fill in the stdin field beforehand, and the program will read its lines from there.

The language rests on three ideas:

- **Only what is declared with `:=` can be changed.** `=` creates a constant, `:=` creates a mutable variable.
- **There is no `if` and no loops.** Instead, there are `is`, `when`, `match`, and streams with the foreach operator `::`.
- **An error is a value.** You can check it, or replace it with a fallback value using `??`.

A comment starts with `//` and runs to the end of the line.

## Values and variables

A name is bound to a value with `=` (a constant) or `:=` (a mutable variable). Code blocks are indented by 4 spaces. The language has no curly braces.

```
x = 10          // constant
y := 1          // mutable
y += 4          // only what is declared with := can be changed
y := y * 2      // a new value for a mutable variable also uses :=
putln(x, y)     // 10 10
```

Trying to change a constant is an error with a hint:

```
x = 1
x += 1          // Error: "x" is a constant (declared with =)
```

### Numbers

There are two types: `int` (an integer of any size) and `float` (a fractional number). The `/` operator always returns a `float`. Integer division is the function `div`.

```
putln(7 / 2, div(7, 2), 7 % 3, 2 ** 10)    // 3.5 3 1 1024
putln(type(5), type(5.0), type("s"), type(true), type(none))
putln(2 ** 100)                            // 1267650600228229401496703205376
putln(int(3.9), float(2), "12".int(), "1.5".float())    // 3 2.0 12 1.5
```

A regular `float` is a double: about 15-17 significant digits, so `0.1 + 0.2 == 0.3` is false. For exact fractions there are arbitrary-precision decimal numbers. They have the same type, `float`.

- `0.1d`, `5d` — a literal with the `d` suffix gives an exact decimal number. `dec(x)` does the same from a number or a string. `dec(x, n)` also rounds to `n` digits after the decimal point.
- `precision(n)` — at the start of the program, it turns on precision for all the code. All fractional literals and division results become decimal, and `/` computes to `n` digits. `precision(0)` returns to the regular double. `precision()` shows the current value (0..1000).

Addition, subtraction and multiplication are exact (the result is rounded to `n` digits, or to 30 without `precision`). Rounding goes away from zero at `.5`. Decimals mix with `int` and with a regular `float`: the result is decimal. A regular `float` is converted to decimal through its shortest representation that round-trips to the same double (`0.1` → `0.1d`), not through its exact binary value. So `0.1 == 0.1d` and `0.1 + 0.1d == 0.2d` are true, `0.1 < 0.1d` is false, and `0.1 + 0.2 == 0.3d` is false: on the left the addition happened in double before mixing and gave `0.30000000000000004`. `sqrt`, `abs`, `floor`, `ceil`, `round(x, n)`, `**` with an integer exponent, `min`, `max`, `sum` and `avg` work without losing precision. But `sin`, `cos`, `exp`, `log`, `pi`, `random` and a power with a fractional exponent are computed as doubles.

```
putln(0.1 + 0.2 == 0.3)                   // false: regular float
putln(0.1d + 0.2d == 0.3d, 0.1d + 0.2d)   // true 0.3
precision(30)
putln(1 / 3)                              // 0.333333333333333333333333333333
putln(sqrt(2), round(2 / 3, 4))           // 1.41421356237309504880168872421 0.6667
precision(0)
```

Exact numbers are slower than doubles: at `precision(30)` addition and multiplication are about 3–4 times slower (around 0.07 µs against 0.02 µs), and division takes about 3 µs, over a hundred times slower. Turn them on where you need the precision.

Indexes and counters are `int` only: `a[1.0]` gives an error, so write `a[int(1.0)]`.

### Strings, bool and none

Strings go in double quotes. Backticks substitute the values in `{...}` right away. A multiline string is written in triple quotes. `true` and `false` are of type `bool`, and `none` means the absence of a value.

```
s = "Hello"
name = "Anna"
putln(s + ", world", #s, s.upper())             // Hello, world 5 HELLO
putln(`Hello, {name}! In a year you will be {20 + 1}`)    // Hello, Anna! In a year you will be 21
putln("a" * 3, "banana".replace("a", "o"))         // aaa bonono
text = "first\nsecond"
putln(text.lines())                                // ["first", "second"]
putln("a,b,c".split(","), " x ".trim())             // ["a", "b", "c"] x
putln("  a   b  c ".split())                       // ["a", "b", "c"]  (no argument: split on any whitespace)
```

`split(sep)` cuts on the exact separator and keeps empty pieces. `split()` without an argument cuts on runs of any whitespace and never gives empty pieces, which is what you want for input like `"1  2   3"`. The full list of string methods is in the reference at the end.

Escapes inside `"…"` and backticks: `\n` (new line), `\t` (tab), `\\` (a backslash), `\"` (a quote), `\'`, `\r` (carriage return), `\0` (the null character), `\xNN` (two hex digits: `\x41` is `A`), `\uXXXX` (four hex digits, `\u00e9` is `é`; a surrogate pair such as `\uD83D\uDE00` gives one character) and `\u{X…}` (1–6 hex digits, `\u{1F600}`). In backticks `\{` gives a literal `{`. A malformed `\x` or `\u` is a syntax error; any other backslash (`\q`) stays in the string as it is. A triple-quoted string has no escapes at all: what you type is what you get.

A regular quoted string does not substitute `{name}` by itself. The substitution is done by `.interpret()` or by backticks.

### Slices with a step, sorting a string

A slice `s[a..b]` works on arrays and strings; the end is not included, negative numbers count from the end. A third number is the step: `xs[a..b..step]`. A negative step goes backwards, and then `a` should be larger than `b`. If the end is omitted, write three dots before the step: `xs[a...step]`, and `xs[...-1]` is the whole array reversed. A step of `0` is an error. The rules are the same as in Python's `xs[a:b:step]`.

```
xs = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9]
putln(xs[2..5], xs[..3], xs[-3..])      // [2, 3, 4] [0, 1, 2] [7, 8, 9]
putln(xs[0..10..3], xs[1..8..2])        // [0, 3, 6, 9] [1, 3, 5, 7]
putln(xs[8..1..-2], xs[...-1])          // [8, 6, 4, 2] [9, 8, 7, 6, 5, 4, 3, 2, 1, 0]
putln("abcdefghij"[1...3], "hello"[..4..2])   // beh hl
putln("hello".sort(), "hello".sort(c -> -c.ord()))   // ehllo ollhe
```

`sort()` on a string returns a new string with the characters in order of their codes (the original does not change); `sort(key)` sorts by a key, as for arrays.

### Regular expressions

Patterns are written as strings and used through methods whose names end in `_re`. All of them work on the characters of a string (the positions are character indices, as everywhere else).

```
text = "Order 12: 3 pcs, order 345: 10 pcs"
putln(text.re_all("\\d+").map(m -> m.text))   // ["12", "3", "345", "10"]
m = text.re_find("(?<id>\\d+): (\\d+) pcs")
putln(m.text, m.start, m.end)                       // 12: 3 pcs 6 15
putln(m.groups, m.named)                            // ["12", "3"] [id: "12"]
putln("abc".re_find("\\d"))                      // none
putln("2026-12-03".re_full("\\d{4}-\\d\\d-\\d\\d")) // true
putln("a1b22".re_sub("\\d+", "<$0>"))          // a<1>b<22>
putln("John Smith".re_sub("(\\w+) (\\w+)", "$2, $1"))   // Smith, John
putln("a1b22".re_sub("\\d+", m -> (m.text.int() * 2).str()))   // a2b44
putln("one, two;three".re_split("[,;]\\s*"))     // ["one", "two", "three"]
putln("(".re_find("("))                             // error("invalid pattern: unmatched ( (position 1)")
```

| Method | Result |
|---|---|
| `matches_re(p)` | `true` if the whole string matches |
| `contains_re(p)` | `true` if the pattern matches somewhere |
| `find_re(p)` | the first match or `none`: an object `[text:, start:, end:, groups:, named:]` |
| `find_all_re(p)` | an array of such objects, non-overlapping, from left to right |
| `replace_re(p, r)` | replaces every match; `r` is a string (`$0` the whole match, `$1`..`$99` groups, `${name}`, `$$` a dollar sign) or a function that gets the match and returns a string |
| `split_re(p)` | splits on the matches (an empty match splits between characters) |

`groups` holds the text of each group in order (`none` for a group that took no part), `named` holds the named ones. A bad pattern, a bad replacement or a pattern that backtracks for too long (the step limit protects the program from hanging on something like `(a+)+c`) gives an `error` value, which you can handle with `.catch_error`. A pattern that is not a string is a normal runtime error.

What is supported: literal characters; `.` (any character except a line break); classes `[abc]`, `[^abc]`, `[a-z]`; `\d` `\w` `\s` and their negations `\D` `\W` `\S`; anchors `^` `$` (whole string) and `\b` `\B`; groups `(...)`, `(?:...)` and `(?<name>...)`; alternation `|`; repeats `*` `+` `?` `{n}` `{n,}` `{n,m}` with a lazy variant (`*?`, `+?`, `??`, `{n,m}?`); the escapes `\n` `\t` `\r` `\xNN` `\uXXXX` `\u{...}` and `\.`-style escaped symbols. Flags go at the very start: `(?i)` ignores case, `(?m)` makes `^` and `$` work per line, `(?s)` lets `.` match a line break. `\d` is only `0`-`9`; `\w` is letters (including Cyrillic, Greek and other scripts with letter case, and CJK), digits and `_`. Not supported: backreferences (`\1`), look-ahead and look-behind, possessive repeats; they give a clear error.

Write patterns in triple quotes (`"""\d+\.\d+"""`): such strings are raw, so the pattern reaches the engine exactly as written. In an ordinary string Prism first processes the escapes it knows (`\\`, `\"`, `\n`, `\xNN` and so on), so a backslash before them has to be doubled.

## Arrays and objects

An array is `[1, 2, 3]`. An object is a named array: `[key: value]`. The empty ones are `[]` for an array and `[:]` for an object. You cannot mix keyed and unkeyed elements in one pair of brackets.

```
nums = [1, 2, 3]
user = [name: "Anna", age: 20, tags: ["a", "b"]]
putln(nums, user, [], [:])        // [1, 2, 3] [name: "Anna", ...] [] [:]
putln(user.name, user.tags[1], nums[0], nums[-1])    // Anna b 1 3
putln(user.missing, nums[10])     // none none: a missing field or element is none
```

### Changing values

Only what lives in a `:=` variable can be changed. You can add object fields on the fly.

```python
u := [name: "Bob"]
u.age := 30             // new field
u.name := "Robert"
putln(u)                // [name: "Robert", age: 30]

n := [1, 2, 3]
n += 4                  // append to the end: [1, 2, 3, 4]
n -= 2                  // remove 2 elements from the end: [1, 2]
gone = n.pop(0)         // remove by index; returns 1
putln(n, gone)          // [2] 1
putln(n + 9, n - 1, n)  // [2, 9] [] [2]: without := the original array does not change
```

`.pop()` removes the last element of a mutable array and returns it. `.pop(i)` removes the element at index `i`. On an empty array, or with a bad index, it is a runtime error (`RuntimeError`), not an `error` value. Reading `a[i]` out of range gives `none` instead.

`a.discard(x)` removes the first element equal to `x` (in place) and returns `true`, or `false` if there is none; `a.pop(i)` removes by index. On an object, `o.remove(key)` deletes the key and returns its value (`none` if the key was not there). `gcd` and `lcm` take any number of ints, or one array of ints: `gcd(12, 18, 30)` is `6`, `lcm(2, 3, 4)` is `12`.


**One name per operation.** Since 0.20 every operation has a single middle-length name (no short and long forms). Value names are nouns or properties, stream stages are verbs, and `f(x)` is the same as `x.f`:

| Name | Replaces | | Name | Replaces |
|---|---|---|---|---|
| `keep` | `filter`, `select`, `where` | | `fmap` | `flat_map` |
| `part` | `partition` | | `fold` | `reduce` |
| `pos` / `rpos` | `index_of` / `last_index_of` | | `rev` | `reverse` |
| `uniq` | `unique` | | `enum` | `enumerate` |
| `chunks` / `windows` | `chunk` / `window` | | `by` | `group_by` |
| `list` / `obj` | `to_list` / `to_obj` | | `ins` | `insert` |
| `padl` / `padr` | `pad_left` / `pad_right` | | `cap` | `capitalize` |
| `cut` | `split_once` | | `starts` / `ends` | `starts_with` / `ends_with` |
| `unpref` / `unsuf` | `strip_prefix` / `strip_suffix` | | `discard` | `remove_value` |
| `re_full` `re_has` `re_find` `re_all` `re_sub` `re_split` | `matches_re` … `split_re` | | `deepcopy` | `dcopy` |
| `del(i)` | string `remove(i)` | | `pop(i)` | array `remove(i)` |
| `on_error` | `catch_error` | | `int` `float` `str` `num` | `to_int` `to_float` `to_string` `to_number` |
| `json` / `unjson` | `json_str` / string `.json()` | | `ords` `pick` `cross` | `permutations` `combinations` `product` |
| `slot` / `slot_after` | `bisect_left` / `bisect_right` | | `binom` | `comb` |

`min(f)` and `max(f)` replace `min_by`/`max_by`. `concat` stays (no `cat`), `count` is for strings only, `repeat` is gone (use `*`). Old names give an ordinary "no such method" error; the `prismmigrate` tool (see the end of this tutorial) converts 0.19 programs.

```
st := [1, 2, 3, 4]
top = st.pop()
putln(top, st)          // 4 [1, 2, 3]
second = st.pop(0)
putln(second, st)       // 1 [2, 3]
```

### References and copies

Arrays and objects are passed by reference. So that two names do not silently change the same thing, `b = a` for a mutable `a` is an error. You need an explicit copy or an explicit reference.

```
a := [[1], [2]]
s := a.copy()       // shallow copy: the inner arrays are shared
d := a.deepcopy()      // deep copy: nothing is shared
a[0][0] := 99
putln(a, s, d)      // [[99], [2]] [[99], [2]] [[1], [2]]

c := a              // reference: both names change the same array
c[1] := [7]
putln(a)            // [[99], [7]]
```

`[x] * n` repeats an array and copies the elements deeply. So `[[0] * 3] * 2` gives two independent rows, not two references to one row.

```
grid := [[0] * 3] * 2
grid[0][1] := 7
putln(grid)    // [[0, 7, 0], [0, 0, 0]]
```

### Destructuring

A pattern to the left of `=` spreads a value over variables. For an object it is `[name:, name:]`, and for an array it is `[a, b, ...rest]`. To rename a field, write `[field: new_name]`.

```
user = [name: "Anna", age: 20]
[age:, name:] = user       // variables age and name
[age: years] = user        // years = 20
[first, ...rest] = [1, 2, 3]
putln(name, age, years, first, rest)    // Anna 20 20 1 [2, 3]
putln([...[1, 2], 3], [...user, city: "Paris"])   // spread: [1, 2, 3] [name: "Anna", ...]
```

To glue arrays together, use `.concat(...)`: it takes any number of arrays and returns a new one, and the inner arrays are not opened up: `[1, 2, 3].concat([4, 5, [6, 7]])` is `[1, 2, 3, 4, 5, [6, 7]]`. To merge objects, spread them all: `[...a, ...b]`. If a key repeats, the later one wins. In such a list, every element must be a spread of an object; to add a field, write it with a key: `[...a, key: value]`.

### Checking and traversing

```
user = [name: "Anna"]
putln(user has "name", user has "x", [1, 2] has 2)   // true false true
putln(user.keys(), user.values())               // ["name"] ["Anna"]
[a: 1, b: 2]::k,v -> putln(k, v)                // a 1 / b 2
```

### Schemas: a table into objects

An array of arrays turns into an array of objects with the given fields. Rows of different lengths are an error.

```
users = [
    [18, "Kirill"]
    [19, "Alena"]
] as [age, name]
putln(users[0].age, users[1].name)    // 18 Alena
```

## Conditions

Instead of `if`, Prismflow has the expression `is condition -> value`. It returns a value, so it also works for assignment.

```
n = 7
putln(is n > 5 -> "big" else -> "small")     // big

// several conditions: consecutive is lines work like else if
size = is n > 100 -> "huge"
       is n > 5 -> "big"
       else -> "small"
putln(size)                                     // big
```

If you do not need the value of the expression (a statement on its own line), you can leave out `else`. If you need the value but there is no `else`, it is a syntax error.

```
is n > 3 -> putln("greater than three")
```

A branch can be a block. After `->`, start a new line and write the body with an indent.

```
is n > 3 ->
    putln("block")
    putln("of two lines")
else ->
    putln("otherwise")
```

If a branch needs only a `return`, you can write it on the same line: `is condition -> return value`. A `return` in a branch exits the whole function (more in the section "Without while: next, stop, return").

```python
f n = n match
    is n < 2 -> return 5
    else -> 7
putln(f(1), f(9))     // 5 7
```

### Logic and comparisons

A condition must be a `bool`: a number or a string in place of a condition is an error. The operators are `and`, `or`, `not`, `has` (`xs has x`). Comparisons can be chained.

```
putln(0 <= n < 10, [1, 5] has 5, not (n == 7))    // true true false
putln(n > 1 and n < 9, n < 1 or n > 6)           // true true
```

Arrays are compared element by element, like words in a dictionary: `[1, 2] < [1, 3]`. If one array is the beginning of another, the shorter one is smaller. The elements must be comparable with each other (numbers, strings or arrays), otherwise it is an error.

```
putln([1, 2] < [1, 3])   // true
putln([2] < [1, 9])      // false
putln([1] < [1, 0])      // true
```

### Deferred call and when

`f:(arguments)` binds the arguments to a function and defers the call until `()`. `function when condition` calls the function with no arguments if the condition is true. If the condition is false, the left side is not evaluated.

```
job = putln:("deferred")
putln("before")           // before
job()                  // deferred

a = [10, 20]
i = 5
putln:(a[i].name) when i < 2      // will not run
putln:("i is big") when i >= 2   // i is big
```

### Safe access

`?.` gives `none` instead of an error, and `??` substitutes a fallback value for `none` and `error`.

```
user = none
putln(user?.name ?? "anonymous")     // anonymous
```

## Functions

A function is declared with a header: the name, the parameters separated by spaces, `=`, and an expression. There can be no parameters: `f() = ...`. The parentheses in a call are required. `fn` is an ordinary name, not a reserved word.

```
square n = n ** 2
add a b = a + b
putln(square(7), add(1, 2))     // 49 3
```

If the body is several lines, leave the `=` at the end of the line and write the body with an indent. The result is the value of the last expression in the block. An early exit from an `is` branch is `return` (see "Without while").

```
greet name =
    text = `Hello, {name}!`
    putln(text)
    return #text
putln(greet("Anna"))             // Hello, Anna! then 11
```

A line `name =` with a body below it and no parameters is a value that is computed once. If the body contains `_`, you get a function of one parameter, and `k = _` at the start of the body gives the parameter a name. The block value is its last expression.

```
total =
    a = 2
    b = 3
    a * b
putln(total)       // 6

twice =
    k = _
    k * 2
putln(twice(5))    // 10: k is the function parameter

area(w, h) =
    w * h
putln(area(3, 4))  // 12: the result is the last expression
```

### Cases by pattern

You can declare one function on several lines. From top to bottom, the first one whose patterns match is chosen.

```
fact 0 = 1
fact n = n * fact(n - 1)
putln(fact(10))                 // 3628800

describe([age: 18]) = "eighteen"
describe([first, ...rest]) = "array, first is " + first
describe(v) = "something else"
putln(describe([age: 18, x: 1]), describe([7, 8]), describe(5))
// eighteen array, first is 7 something else
```

A case can test a condition on the argument: `name < 0 = …`. The same operators work as in `is` (`<`, `>`, `<=`, `>=`, `==`, `!=`, `%` and others). You can also write the general case with `_`: a line `name = _ * …` right after the specific cases is one more case of the same function. But `_` inside a call argument is a separate function, so in recursion `fact(_ - 1)` is not the same as `fact(n - 1)`. For recursion, it is better to name the parameter.

```
sign < 0 = -1
sign 0 = 0
sign > 0 = 1
putln(sign(-5), sign(0), sign(7))   // -1 0 1

fact 0 = 1
fact < 0 = none
fact n = n * fact(n - 1)
putln(fact(5), fact(-3))            // 120 none
```

### Anonymous functions

There are three ways to write a function without a name. The arrow `x -> expression` names the parameter. The hole `_` is one parameter, and `_1`, `_2` are several.

```
sq = x -> x * x
inc = _ + 1
sum = _1 + _2
putln(sq(6), inc(4), sum(2, 3))        // 36 5 5
putln([1, 2, 3].map(sq))               // [1, 4, 9]
```

In an argument of a regular call, a whole expression with `_` becomes a function, and a bare `_` becomes a partial call.

```
twice(f, x) = f(f(x))
putln(twice(_ * 2, 5))                 // 20
add10 = add(10, _)
putln(add10(5))                        // 15
```

Nested holes. When `_` is in an argument inside another method argument, it refers to the nearest function by default. To refer to an outer one, write the level number: `1_` is the outermost implicit function, `2_` is the next one, and so on. `N_k` is its parameter number k. Only implicit functions in method arguments and in `::` bodies are counted. The `x -> ...` form does not take up a level. A nonexistent level is an error.

```python
xs = [1, 2]
ys = [10, 20]
putln(xs.map(ys.map(1_ + _)))      // [[11, 21], [12, 22]]
putln(xs.map(xs.map(xs.map(1_ * 100 + 2_ * 10 + _))))
// [[[111, 112], [121, 122]], [[211, 212], [221, 222]]]
m = [[1, 2], [3, 4]]
putln(m.map(_.map(_ * 2)))         // [[2, 4], [6, 8]]: _ is the nearest one
```

A function is an ordinary value: you can pass and return its name, for example `range(1, 5).reduce(0, add)`.

## Streams instead of loops

Prismflow has no loops. A stream processes the data, and the foreach operator `::` sets the action for each element.

```
range(5)::putln                 // 0 1 2 3 4 (one per line)
range(1, 10, 3)::putln          // 1 4 7
range(3)::x -> putln(x * 10)    // 0 10 20
["a", "b"]::i,x -> putln(i, x)  // 0 a / 1 b: index and value
```

The forms are `range(end)`, `range(start, end)` and `range(start, end, step)`. The end is not included. `range` is a stream, and no array is created. For a multiline body, write it under `::`, with the element name after it. Without a name, `_` works.

```
range(3)::n
    k = n + 1
    putln(`{n} → {k}`)
```

### Filtering and mapping

`keep(f)` keeps the matching elements and `map(f)` transforms each one. A leading dot `.name` means `_.name`, and `["name"]` means `_["name"]`. `obj.x` and `obj["x"]` are the same field.

```
users = [[name: "Anna", age: 20], [name: "Bob", age: 15], [name: "Vera", age: 31]]
users.keep(.age > 17).map(.name) :: putln    // Anna / Vera
adults = users.keep(_.age > 17)
putln(#adults)                             // 2

names = users
    .keep(.age > 17)
    .map(.name.upper())
```

### Stream methods

Methods apply to an array, a string or a stream, and they form a chain. You can break a chain onto the next line if it starts with a dot.

```
putln(range(1, 6).map(_ * _).list())       // [1, 4, 9, 16, 25]
putln(range(1, 11).fold(0, _1 + _2))        // 55
putln([3, 1, 2].sort(), [3, 1, 2].sort(-_))   // [1, 2, 3] [3, 2, 1]
putln([1, 2, 3, 4].sum(), [1, 2, 3, 4].avg()) // 10 2.5
putln(range(7).chunks(3).list())            // [[0, 1, 2], [3, 4, 5], [6]]
putln(range(10).any(_ > 8), range(10).all(_ > 8))   // true false
putln(#range(10).keep(_ % 2 == 0), range(5).find(_ > 2))   // 5 3
```

A method written without parentheses is a call with no arguments: `s.upper` is `s.upper()`, `xs.sort.first` is `xs.sort().first()`, and `#"a-b".split("-")` is the length of the result. To pass a method along as a function, use a hole or a lambda: `.map(_.upper)` or `.map(x -> x.upper())`.

```python
w = "ab"
putln(w.upper)                        // AB
putln(["b", "a"].sort.first)          // a
putln(#"a-b".split("-"))              // 2
```

You can leave out the dot entirely. If a name is not defined as a variable but matches a method, it works as a "method of the first argument" function: `.map(split)` is the same as `.map(x -> x.split())`, and `split("a b")` is the same as `"a b".split()`. A variable is looked up first (your function with the same name wins), then a method, otherwise it is an error. Methods with extra arguments need a lambda: `.map(x -> x.split(","))`.

```
putln(["a b", "c d e"].map(split).list())    // [["a", "b"], ["c", "d", "e"]]
putln(["ab", "cd"].map(upper).list())        // ["AB", "CD"]
```

A stream is lazy: values are computed as needed, so it can be infinite. `.from(start)` turns a function into a stream: each next value is the result of the function applied to the previous one. You limit such a stream with `take` and `take_while`.

```
double i = i * 2
double.from(1).take(6)::putln          // 1 2 4 8 16 32
double.from(1).take_while(_ < 50)::putln
```

### Tree traversal

`.expand(children)` builds a traversal stream. The function receives an element and returns its children (an array, a stream or `none`). `.expand` goes depth-first, and `.expand_bfs` goes breadth-first. The second function in `.expand(children, exit)` adds `exit(node)` to the stream after the children of the node have been traversed. This gives an Euler tour. The stream is lazy: `.take(n)` stops the traversal.

```
adj = [[], [2, 3], [4], [], []]
putln([1].expand(adj[_]).list())          // [1, 2, 4, 3]
putln([1].expand_bfs(adj[_]).list())      // [1, 2, 3, 4]
putln([1].expand(adj[_], -_).list())      // [1, 2, 4, -4, -2, 3, -3, -1]
```

The traversal does not remember visited nodes: in a graph with cycles it will not stop. For a tree given by edges, keep a `[node, parent]` pair in the element (see the example in the section "Practice"). Start a chain with an infinite traversal from `range(...)`, not from an array: over an array, the chain is evaluated element by element in full.

### Sorting by a composite key

`.sort(key)` also accepts an array: the first element is compared first, then the second. A minus reverses a numeric field.

```
words = ["elephant", "cat", "owl", "fox", "lynx"]
putln(words.sort([#_, _]))     // ["cat", "fox", "owl", "lynx", "elephant"]
people = [[name: "Anna", age: 20], [name: "Boris", age: 30], [name: "Vera", age: 20]]
putln(people.sort([-_.age, _.name]).map(_.name))   // ["Boris", "Anna", "Vera"]
```

### In parallel: ::par

`xs::par x -> ...` processes the elements in parallel, so you cannot change outer variables inside it. `par` on a stream with state (`.from(...)`, `request.lines()`) is an error with an explanation.

## Without while: next, stop, return

The language will not get a `while`: repetition is set by streams and `::`. For what is usually written as a loop with `break`, `continue` and an early `return`, there are three tools.

### next and stop

`next` skips the current element, and `stop` ends the traversal. They work in the body of `::` and in the stream stages `map`, `keep`, `fmap` (and in `select`/`where`). In `map`, `next` drops the element from the result, and `stop` cuts the stream off. They are reserved words, and outside a loop or a stream stage they are an error. A function declared by name cannot end the iteration of the code that called it, so `next` or `stop` inside such a function is an error with an explanation: use `return` there, or move the check into the loop body. You cannot use them in `::par`.

```
s := 0
range(10):: i
    is i % 2 == 0 -> next
    is i > 7 -> stop
    s += i
putln(s)                                                   // 16: 1 + 3 + 5 + 7
putln(range(10).map(x -> is x % 3 == 0 -> next else -> x * 10).list())
// [10, 20, 40, 50, 70, 80]
```

### return in branches

A `return` inside an `is`/`else`/`match` branch, including a one-line one, exits the whole function, even from nested `::`. This is how you write "find the first match". In an ordinary block (not in a branch), `return` still just sets the block value, as before. In `map`/`filter` and other stages, `return` exits the lambda of that stage.

```
find_first xs t =
    xs:: x
        is x > t -> return x
    none
putln(find_first([1, 5, 9], 4), find_first([1], 4))        // 5 none

pair n =
    range(n):: i
        range(n):: j
            is i * j == 6 -> return [i, j]
    none
putln(pair(5), pair(2))                                    // [2, 3] none
```

### A worklist instead of while

The body of `::` over a mutable array sees the elements appended during the traversal. This is how you write graph traversals, queues and simulations where the number of steps is not known in advance.

```
g = [[1, 2], [3], [3], []]
dist := [-1, -1, -1, -1]
dist[0] := 0
queue := [0]
queue:: v
    g[v].keep(dist[_] < 0) :: u
        dist[u] := dist[v] + 1
        queue += u
putln(dist)                                                // [0, 1, 1, 2]
```

The Josephus problem also needs no `while` loop: there are exactly `n` people, so `range(n)` is enough.

```
josephus n k =
    ring := range(1, n + 1).list()
    pos := 0
    out := []
    range(n):: _t
        pos := (pos + k - 1) % #ring
        out += ring.pop(pos)
    out
putln(josephus(7, 3))                                      // [3, 6, 2, 7, 5, 1, 4]
```

If you do not know the number of steps in advance, build a stream of steps and cut it off: `step.from(x).take_while(...)`, `until(condition)` or `unfold`.

```
putln(range(1, 100).until(x -> x * x > 50).list())      // [1, 2, 3, 4, 5, 6, 7, 8]: including the first match
putln(unfold(s -> is s > 50 -> none else -> [s, s * 2], 1).list())   // [1, 2, 4, 8, 16, 32]
```

If the last expression of a block is a stream, the function returns that stream and does not run it silently. The stream is "eaten up" by whoever discards the value: a standalone statement, a loop body or the top level of the program.

### Multiple assignment

All right-hand sides are evaluated before the assignment, so a swap and a shift fit on one line. The targets can be names, elements and fields. Both `=` (constants) and `:=` work.

```
a := 1
b := 2
a, b := b, a
xs := [1, 2, 3, 4]
xs[0], xs[3] := xs[3], xs[0]
putln(a, b, xs)                                            // 2 1 [4, 2, 3, 1]
f0 := 0
f1 := 1
range(10):: _k
    f0, f1 := f1, f0 + f1
putln(f0)                                                  // 55
```

## Standard library

Part of the library is written in Prismflow itself (the file `lib/prelude.pr`) and is available without importing. You can shadow built-in and library names with your own variable: `sum := 0` or `comb := 1` creates a new variable.

| What | Functions |
| --- | --- |
| Numbers | `lcm`, `factorial`, `comb`, `prod`, `bit_count`, `isqrt` (an error value for a negative number) |
| Streams | `until(condition)` — a stream up to and including the first match, `iterate(f, x)` (same as `f.from(x)`), `unfold(f, start)` — `f` returns `[value, next]` or `none` |
| Sorted arrays | `bisect_left(xs, x)`, `bisect_right(xs, x)`, `partition_point(xs, condition)` |
| Heap (min) | `heap_push(h, x)`, `heap_pop(h)`, `heap_peek(h)`; `h` is a mutable array, and the elements are compared as numbers, strings or arrays |
| Arrays | `transpose`, `rotate(xs, k)` |
| Combinatorics | `product(xs, ys)`, `combinations(xs, k)`, `permutations(xs)`; the result is an array of arrays |

```
putln(lcm(4, 6), isqrt(99), bit_count(255), binom(5, 2))    // 12 9 8 10
h := []
[5, 1, 4].list():: x
    heap_push(h, x)
putln(heap_pop(h), heap_pop(h), heap_peek(h))              // 1 4 5
putln(#ords([1, 2, 3]), #pick([1, 2, 3, 4], 2))   // 6 6
putln(slot([1, 3, 3, 5], 3), slot_after([1, 3, 3, 5], 3))          // 1 3
```

The heap works well with `[priority, value]` pairs: arrays are compared element by element. A sorted array is already a valid heap.

Strings are immutable, so `s.del(i)` and `s.ins(i, text)` return a new string (the index counts characters, and a negative index counts from the end): `"abcde".remove(1)` gives `"acde"`, and `"ac".insert(1, "b")` gives `"abc"`.

You can call your own functions as methods on streams too, including infinite ones: `nr.from(n).until(...)`.

## match and patterns

`value match` checks the branches from top to bottom and runs the first one that fits. Branches are written with an indent, and an `else` branch is required. In a condition you can leave out the left part: `is % 2 == 0` means "the value being tested % 2 == 0".

```
l = 4
l match
    is % 2 == 0 -> putln("even")
    else -> putln("odd")

x = 2
x match
    is x > 2 -> putln("greater than two")
    is x > 1 ->
        putln("two")       // block branch
        putln("and a block")
    else -> putln("less")
```

`match` returns a value, so you can assign it. A branch with a value compares it with the tested value:

```
r = x match
    is 1 -> "one"
    is 2 -> "two"
    else -> "many"
putln(r)       // two
```

### Patterns

A branch can check a type (`is int`, `is error`, `is Point`) and a structure (`is [age: 18]` for an object whose `age` field equals 18, `is [first, ...rest]` for an array). The names from the pattern are available in the body of the branch.

```
describe v = v match
    is none -> "empty"
    is error -> "error: " + v.message
    is [age: 18] -> "eighteen"
    is [first, ...rest] -> "array, first is " + first
    is int -> "integer"
    is float -> "fractional"
    else -> "other"
putln(describe(none), describe(10 / 0), describe([age: 18, a: 1]))
// empty error: division by zero eighteen
putln(describe([7, 8]), describe(42), describe(4.5), describe("t"))
// array, first is 7 integer fractional other
```

`is number` matches any number, while `is int` and `is float` match only their own type. The same pattern works in function parameters (see "Cases by pattern").

## Types and methods

Prismflow has no classes and no inheritance. A type is a name and a list of fields, and a method is an ordinary function whose first parameter has the right type.

```
type Point [x, y]
type User [name, age = 18]      // default value

p = Point(1, 2)                 // create a value by calling the type
putln(p, type(p), p is Point, p.x)
// Point[x: 1, y: 2] Point true 1
putln(User("Kirill"), User("Alena", 19))
// User[name: "Kirill", age: 18] User[name: "Alena", age: 19]
```

The constructor checks only the number of arguments. Extra or missing ones give an error (`Point(1)` → `missing argument "y" in Point`).

### Methods

The type of the first parameter selects the function case, so one name works for different types. The call `p.f(a)` is the same as `f(p, a)` (UFCS, uniform call syntax). This lets you call methods on any values, including numbers and strings.

```
type Circle [r]
type Rect [w, h]
area(Circle c) = 3 * c.r ** 2
area(Rect [w:, h:]) = w * h        // the pattern unpacks the fields
putln(area(Circle(2)), area(Rect(3, 4)))     // 12 12
putln([Circle(1), Rect(2, 5)].map(area))     // [3, 10]

dist(Point a, Point b) = (a.x - b.x) ** 2 + (a.y - b.y) ** 2
putln(p.dist(Point(4, 6)))                   // 25

double n = n * 2
shout s = s.upper() + "!"
putln(5.double(), "hello".shout())     // 10 HELLO!
```

### Changing things inside a method

A function can change the object passed to it only if the object is in a `:=` variable. If a constant (`=`) is passed, it is an error: the protection depends on where the argument came from.

```
move(Point p, dx, dy) =
    p.x += dx
    p.y += dy
q := Point(0, 0)
q.move(2, 3)
putln(q)               // Point[x: 2, y: 3]
// p.move(1, 1)        // Error: p is a constant

c := p.copy()          // a new copy instead of changing
c.x := 100
putln(p, c)            // Point[x: 1, y: 2] Point[x: 100, y: 2]
```

## Errors as values

Division by zero, reading a number from a bad string and the like do not stop the program. They return a value of type `error`. You can store it, pass it around, check it with `is error`, and replace it using `??`.

```
r = 10 / 0
putln(r, type(r), r ?? "default")
// error("division by zero") error default
putln("abc".int() ?? 0)     // 0
putln(error("my error").message)   // my error

safe n = is n < 0 -> error("negative") else -> n * 2
putln(safe(4), safe(-1))         // 8 error("negative")
putln(safe(-1) is error)         // true
```

A search that finds nothing returns `none`: `[1, 2, 3].find(_ > 5) ?? "not found"`. Violations of the language rules (changing a constant, `b = a` for a mutable `a`, a wrong type) are not values: they stop the program with a message and a line number, unless you catch them (see below).

### Catching errors: `.on_error`

A runtime error (a wrong type, `1 + none`, a call of something that is not a function, too deep recursion) normally stops the program with a message and a line number. To handle it instead, put `.catch_error(handler)` on a function. `f.catch_error(h)` is a new function: it calls `f`, and if `f` fails or returns an `error`, it returns `h(e)` in place of the result. To make one call right away, defer it with `f:(args)` and add `.catch_error(h)`. On an `error` value it simply calls the handler with that value.

```
parse s = s.int()
putln(parse:("x").on_error(e -> 0))          // 0
putln(parse:("42").on_error(e -> 0))         // 42

risky n =
    is n > 2 -> 1 + none
    else -> n * 10
safe = risky.on_error(e -> -1)               // a new function: errors become -1
putln(safe(1), safe(5))                          // 10 -1
r = risky:(5).on_error(e -> [e.kind, e.line, e.message])
putln(r)                                         // ["RuntimeError", 6, "cannot add int and none"]
putln("abc".int().on_error(e -> e.message))   // "abc" is not a valid int
```

The handler receives an error with the fields `.message`, `.kind` (`"RuntimeError"`, `"SyntaxError"` or `"RecursionError"`) and `.line`. An error made by `error("text")` or returned by a built-in has only `.message`; the other fields are `none`. A syntax error in the program text itself is found before the program starts, so it cannot be caught.

## Input, output and modules

`putln(a, b, ...)` prints the values separated by spaces and ends the line. `put(a, b, ...)` prints them without a line break and shows the partial line at once, so `put("\r" + i)` redraws one console line (a progress counter; end it with a plain `putln()`). Both return their single argument (and `none` for any other number of arguments), so `x = putln(f(1))` prints and keeps the value. At the start of a line, a call may drop its parentheses: `putln a, b`; chains read right to left, `f g x` is `f(g(x))`, and commas belong to the innermost call. The browser playground shows the partial line and handles `\r` the same way. Input goes through the `request` object. `request.line()` reads one line, and `request.lines()` gives a stream of all the remaining lines (it is a stream with state, so `par` cannot be applied to it).

```
putln("What is your name?")
name = request.line()
putln(`Hello, {name}!`)

// the sum of numbers up to the word stop
total = request.lines()
    .take_while(_ != "stop")
    .map(_.int())
    .fold(0, _1 + _2)
putln("sum: " + total)
```

`request.ints()` and `request.words()` are streams of all the integers and all the words of the input. Lines are read whole: if you take only some of the numbers from a line, the rest of that line is lost. A token that is not an integer is an error in `request.ints()`.

```
// input: 3 / 10 20 30 / hello world
[n] = request.ints().take(1).list()
putln(request.ints().take(n).sum())     // 60
putln(request.words().list())        // ["hello", "world"]
```

In the playground, you can fill in the input beforehand in the "Prepared input" field, or type lines right under the output window. The end of input is the button or Ctrl+D.

### Modules

Every file is a module. `from("name")` loads a file and returns an object with its top-level names. Names that start with `_` stay private. In the playground, another file is created with a new tab.

```
// file my_lib
pi = 3.14159
_secret = 42                      // private
greet name = "Hello, " + name + "!"
square n = n ** 2

// main file
lib = from("my_lib")
putln(lib.greet("Kirill"), lib.square(7), lib.pi)
// Hello, Kirill! 49 3.14159
```

## Files, network and JSON

Files and network are off by default. The program that runs the language (the host) turns them on. In the console these are the flags `--files DIR` and `--http` (curl is required). In the embedded version, they are `prism_set_file_root(dir)` and `prism_set_http_handler(fn, user)` in the host code. In the playground, files are virtual (they live for the duration of one run), and HTTP goes through the browser with its CORS rules. If access is not allowed, the call returns `error("file access is disabled")` or `error("http is disabled")`.

All errors are ordinary `error` values, as in the rest of the language: no `try` is needed.

### Files

Paths are relative and only inside the allowed folder: absolute paths and `..` are rejected.

```
file.write("a.txt", "one\ntwo\n")      // overwrite
file.append("a.txt", "three\n")
text = file.read("a.txt")
putln(file.lines("a.txt").keep((#_) > 3).map(_.upper()))
file.write_lines("b.txt", [1, "x", 2.5])   // each item is a line of the file
putln(file.exists("a.txt"), file.list("."))
file.delete("b.txt")

r = file.read("missing.txt")
r match
    is error -> putln(r.message)       // file.read: No such file or directory ("missing.txt")
    else -> putln(#r)
```

`file.lines` reads the whole file and returns an array of lines. Streaming reads for very large files are not implemented yet.

### HTTP

The response is an object `[status:, ok:, body:, headers:]`. Statuses 400 and above are returned as `error("http.get: HTTP 404")`, and the body of such a response is not lost: the error has the fields `.status`, `.body`, `.headers` and `.url` (and `.ok` is `false`). A failure to connect gives `.status` equal to `0` and an empty body. You can read them straight from the value (`r.status`, `r.body.json()`) or in a handler: `http.get:(url).catch_error(e -> e.body)`. Header names are written with an underscore instead of a hyphen, so `content_type` is `Content-Type`. The response works the same way: `r.headers.content_type`.

```
r = http.get("https://example.com/api")
r.status                                  // 200
items = r.body.unjson()                     // parse JSON

http.post(url, json([name: "a", n: 1]), [content_type: "application/json"])
http.put(url, "text")
http.delete(url)
http.request([method: "POST", url: url, body: s, headers: [authorization: "Bearer t"], timeout: 5000])
```

The request body is a string only. You turn an object into JSON explicitly with `json`. Requests run one after another. There are no parallel or asynchronous requests (`::par`, `await`) yet.

### JSON

`s.unjson` parses JSON into arrays, objects, numbers, strings, bool and `none`. Integers stay `int`, and very large ones become big `int`s. Fractional numbers are `float`, or decimal under `precision(n)`. `json_str(x)` builds a JSON string from a value. Parsing invalid JSON returns `error("invalid JSON at position N: …")`.

```
d = "[a: 1]".unjson()                      // error(...): in JSON, keys are in quotes
d = "{\"a\": 1, \"b\": [1, 2.5]}".unjson()
putln(d.a, d.b[1], json(d))           // 1 2.5 {"a":1,"b":[1,2.5]}
```

## Web server

Besides sending requests, Prism can receive them: HTTP, static files, WebSocket. The server exists only in the C engine (the browser cannot listen on a port; there `http.listen` returns an `error`). It is off by default: run `prismflow --serve program.pr` (an embedding host calls `prism_set_server(vm, 1)`). It listens on `127.0.0.1` unless you pass `host: "0.0.0.0"`.

### The stream of requests

`http.listen(port)` is a stream of events; every request is one element, and `req.reply(...)` answers it:

```
n := 0
http.listen(8080):: req
    n += 1
    req.reply(`Hello #{n}: {req.method} {req.path}`)
```

Requests are handled one at a time, in order, so ordinary variables are safe. A slow client never blocks the others (bytes are read without waiting). An error inside the handler is printed to stderr and the client gets `500`; the server keeps running. If the handler did not reply, the client gets `500` too. `stop` ends the loop and closes the port.

`http.serve(port, handler_or_routes[, options])` is the same loop with the reply built from the handler's return value: a string (`200`), a response (`http.json(...)`), a number (status), `none` (`404`), an `error` (`500`).

### The request

| field | meaning |
|---|---|
| `method`, `path` (decoded), `url`, `version` | request line |
| `query` | object from `?a=1&b=x%20y` (the last value wins) |
| `headers` | names in lower case, `-` → `_`: `req.headers.user_agent` |
| `cookies`, `form`, `body` | cookies; urlencoded form; raw body |
| `ip`, `ws`, `params` | client address; `true` for a WebSocket upgrade; route parameters |

### Replies

`req.reply("text")`, `req.reply(404)`, `req.reply("text", 201)`, `req.reply(response)`. Builders: `http.text`, `http.html`, `http.json(value[, status])`, `http.redirect(url[, status])`, `http.status(code[, text])`, `http.file(path)`, `http.static(req, dir[, prefix])`, `http.cookie(name, value[, [max_age, path, http_only, secure, same_site]])`. A response is an object `[status, headers, body]`; header names are written in `snake_case` (`content_type`). `set_cookie` may be an array.

Files (`http.file`, `http.static`) live in the folder allowed by `--files DIR`; `..` is rejected, and a directory serves its `index.html`.

### Routing

```
http.serve(8080, [
    ["GET /", home],
    ["GET /users/:id", show],          // req.params.id
    ["POST|PUT /users", save],
    ["GET /files/*path", download],    // req.params.path = "a/b/c"
    ["ANY /ping", req -> "pong"]
])
```

A wrong path gives `404`, a wrong method `405` with `Allow`. In the stream form use `req.route("GET /users/:id")` (returns the parameters or `none`) or `req.dispatch(routes)`.

### WebSocket

```
http.listen(8080):: ev
    ev.kind match
        is "http" ->
            is ev.ws -> ev.accept().send("welcome")
            else -> ev.reply("plain page")
        is "message" -> http.broadcast(`[{ev.id}] {ev.data}`)
        is "close" -> putln(`{ev.id} left ({ev.code})`)
        else -> none
```

`ev.accept()` upgrades the request. Later events have `kind` `"message"` (`id`, `path`, `data`, `binary`) or `"close"` (`code`, `reason`). `ev.send(data)`, `ev.close([code])`, `http.broadcast(data[, except_id])`, `http.clients()`. The server answers pings, pings idle clients every 30 s and drops them after 90 s of silence; frames must be masked, messages ≤ 1 MiB, text must be valid UTF-8.

### Options

`[host, max_body (1 MiB), timeout (10000 ms), max_conns, cors, log, debug, quiet]`. `cors: true` adds `Access-Control-Allow-Origin: *` and answers preflight; `debug: true` shows error text in the `500` page; `log: true` prints one line per request.

### What it does not do

There is no built-in HTTPS/TLS: put a reverse proxy (Caddy, nginx) in front for a public site. No keep-alive (`Connection: close`), no multipart uploads, one listener per program, handlers do not run in parallel (`::par` is not allowed over a server stream). Header block ≤ 64 KB, body ≤ `max_body`, malformed or conflicting `Content-Length`/`Transfer-Encoding` is rejected. Examples: `examples/server/`.

## Time and concurrency

`time.wait(ms)` pauses the program or a function. Inside a function, only that function waits and the rest keeps running. Calling such a function immediately returns a *task*, and `await` waits for its result. The program finishes when the main code and all the tasks are done.

```
worker name ms =
    time.wait(ms)
    putln(name + " is ready")
    return ms

a = worker("slow", 200)    // returned a task right away
b = worker("fast", 50)
putln("started")                  // started
putln("total:", await a + await b)    // fast is ready / slow is ready / total: 250
```

`await` on a value that is not a task returns it as is. `await [a, b]` waits for all the tasks in the array. An error inside a task is propagated to the place of `await`, or, if nobody awaited the task, to the end of the program.

### Loops and waiting

The body of a `::` operator with `time.wait` is part of the loop: the iterations go one after another. If you pass `::` the name of a function that waits, each element starts its own task, and they all run in parallel.

```
[1, 2, 3]::
    time.wait(30)
    putln("step", _)        // step 1 / step 2 / step 3 — one after another

tick n =
    time.wait(90 - n * 30)
    putln("tick", n)
await [1, 2, 3].map(tick)       // tick 3 / tick 2 / tick 1 — in parallel
putln("done")
```

### Clocks and benchmarks

| Call | What it returns |
| --- | --- |
| `time.program()` | milliseconds since the start of the program, `float` |
| `time.time()` | the system (local) time of the device, as an object |
| `time.world()` | world time UTC+0, as an object |
| `time.test(fn, repeats)` | the average time of one run of `fn` in ms, `float`; with no second argument there is one run |

A time object has the fields `year`, `month`, `day`, `hour`, `minute`, `second`, `ms`, `unix` (ms since 1970) and `text` (`YYYY-MM-DD HH:MM:SS`).

```
t = time.world()
putln(t.text, t.unix)
putln(time.test(() -> range(1000).fold(0, _1 + _2), 20), "ms")    // average over 20 runs
```

In the playground, waiting time does not count toward the ten-second run limit, and after input from the console, wait time that has already passed is not repeated.

## Reference

### Syntax at a glance

| What | Notation |
| --- | --- |
| Constant / mutable | `x = 1` / `x := 1` |
| Comment | `// text` |
| Array / object | `[1, 2]` / `[k: v]`; empty `[]` / `[:]` |
| Destructuring | `[a:, b:] = obj`, `[a: x] = obj`, `[h, ...t] = arr` |
| Slice | `s[1..4]`, `s[..3]`, `s[-3..]`, with a step `s[0..9..2]` |
| Schema | `rows as [age, name]` |
| Condition | `is c -> a else -> b`; a chain of `is` lines |
| Callback on a condition | `f when c` |
| Deferred call | `f:(arguments)` |
| Function | `f a b = a + b`, `f(a, b) = ...`, block: `f a =` + an indented body |
| Anonymous | `x -> x + 1`, `_ + 1`, `_1 + _2` |
| Partial call | `add(1, _)` |
| Iteration | `xs::f`, `xs::x -> ...`, `xs::i,x -> ...`, `xs::par x -> ...` |
| Filter / map | `xs where .a > 1 select .b` |
| Type | `type P [x, y = 0]` |
| Branching by pattern | `v match` + `is ... ->` branches + `else ->` |
| Fallback / safe access | `a ?? b`, `a?.b` |
| Waiting | `time.wait(ms)`, `await x` |
| Skip / end the traversal | `next`, `stop` (in `::` and stream stages) |
| Exit a function | `is c -> return x` |
| Swap / multiple assignment | `a, b := b, a` |

A block is opened by a line that ends with `=` (a function header with parameters), `->`, `::` (with or without names) or `match`. The body is written with a larger indent. Line breaks inside brackets do not matter, and a line that starts with `.`, `::`, `where` or `select` continues the previous expression. The value of a block is its last expression. An early exit and an explicit result use `return`. A block with no expressions is `none`.

### Built-in functions

| Function | What it does |
| --- | --- |
| `putln(…)`, `put(…)` | print separated by spaces, with / without a line break |
| `range(end)`, `range(s, e)`, `range(s, e, step)` | a stream of integers, the end is not included |
| `#x` | the length of a string, array or object |
| `str(x)`, `type(x)` | the text of a value; the type name |
| `int(x)`, `float(x)`, `div(a, b)` | conversions; integer division |
| `abs`, `sqrt`, `floor`, `ceil`, `round(x[, n])` | numeric functions |
| `min(a, b, …)`, `max(a, b, …)`, `min(xs)`, `max(xs)`, `sum(xs)` | smallest / largest / total of several numbers or of an array |
| `pow`, `gcd`, `divmod`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `exp`, `log`, `log2`, `log10`, `ord`, `chr` | see "Math and text" |
| `dec(x)`, `precision(n)` | exact decimal numbers (see "Numbers") |
| `json(x)` | a value as a JSON string |
| `random()` | a number from 0 to 1 |
| `error(text)` | create an error value |
| `from("module")` | load a module |
| `request.line()`, `request.lines()` | read a line / a stream of lines |
| `time.…` | time, waiting, benchmarks |

### Methods

An argument in `[brackets]` may be left out. Methods work on arrays, strings, objects and numbers; many of the array ones also work on streams. Most methods silently ignore extra arguments they do not use (`xs.first(2)` is just `xs.first()`). The call `x.f(a)` is `f(x, a)`, so your own functions work as methods too.

**Strings** (strings are immutable: every method returns a new value; indexes count characters)

| Method | What it does |
| --- | --- |
| `#s` | the number of characters |
| `upper()`, `lower()`, `cap()` | case (full Unicode rules) |
| `trim()` | removes whitespace at both ends; takes no argument |
| `split()` | splits on runs of whitespace (spaces, tabs, line breaks) and drops empty pieces: `"  a   b ".split()` is `["a", "b"]` |
| `split(sep)` | splits on the exact separator and keeps empty pieces: `"a,,b".split(",")` is `["a", "", "b"]`. `split("")` gives the characters |
| `cut(sep)` | `[left, right]` at the first separator, or `none` |
| `sort()`, `sort(key)` | a new string with the characters sorted |
| `re_full(p)`, `re_has(p)`, `re_find(p)`, `re_all(p)`, `re_sub(p, r)`, `re_split(p)` | regular expressions, see the section above |
| `lines()` | splits at `\n`; a final line break does not add an empty line. |
| `chars()` | an array of characters |
| `s has sub`, `starts(s)`, `ends(s)` | `true` / `false` |
| `pos(s)`, `rpos(s)` | the index of the first / last match, or `none` |
| `count(sub)` | the number of non-overlapping matches |
| `replace(a, b)` | replaces all occurrences |
| `padl(n[, c])`, `padr(n[, c])`, `center(n[, c])` | pads to width `n` with `c` (a space by default) |
| `unpref(p)`, `unsuf(s)` | removes the prefix / suffix if present |
| `first()`, `last()`, `take(n)`, `skip(n)`, `rev()` | the first / last character (`none` if empty), the first `n` characters, all but the first `n`, reversed |
| `del(i)`, `ins(i, text)` | a new string without / with the text at the index (a negative index counts from the end) |
| `is_digit()`, `is_alpha()` | `true` if the string is not empty and has only ASCII digits / ASCII letters |
| `int`, `float`, `num` | parse the text (spaces around are allowed); an `error` value if it is not a number. `to_number()` gives an `int` for `"12"` and a `float` for `"1.5"`. `to_float()` wants plain decimal notation (no `1e3`); for another base use `int("ff", 16)` |
| `unjson`, `interpret()` | parse JSON; substitute `{name}` from the current variables |

**Arrays and streams.** A function argument `f` is a lambda, a hole `_`, or a function name. `#xs` is the length (it applies to the whole chain on its right: `#xs.keep(f)` is the length of the filtered array, `(#xs).str` is a method on the length).

| Method | What it does |
| --- | --- |
| `#xs`, `first`, `last` | the length; the first / last element (`none` if empty) |
| `map(f)`, `keep(f)`, `fmap(f)`, `part(f)` | transform; keep; transform and flatten one level; `[matching, not matching]` |
| `find(f)` | the first element for which `f` is true, or `none` |
| `any(f)`, `all(f)` | the function is required (`xs.all()` is an error) |
| `xs has x`, `pos(x)`, `rpos(x)` | membership (`not xs has x`); the first / last index or `none` |
| `fold(init, f)`, `fold(f)` | fold; without `init` the first element starts it |
| `scan(init, f)`, `scan(f)` | running results |
| `sum`, `avg`, `min`, `max` | numbers only; on an empty array `sum` is `0`, the others are `none` |
| `min(f)`, `max(f)` | the element with the smallest / largest key |
| `at_min(f)`, `at_max(f)` | the index of the smallest / largest element (`f` is optional) |
| `top(k)`, `top(k, f)` | the `k` largest elements, in descending order |
| `sort`, `sort(key)` | ascending; `key` is a function or an array of keys (`sort(-_.age)`, `sort([_.a, -_.b])`); stable, returns a new array |
| `rev`, `uniq`, `flat`, `enum` | reversed; without repeats; one level flatter; `[index, element]` pairs |
| `pairs`, `dedupe`, `runs` | adjacent pairs `[a, b]`; drop repeats in a row; groups of equal neighbours |
| `concat(a, b, ...)` | a new array: the elements of the receiver, then of each argument array |
| `zip(other)` | pairs `[a, b]`, as long as the shorter one |
| `take(n)`, `skip(n)`, `take_while(f)`, `skip_while(f)` | the beginning / the rest |
| `chunks(n)`, `windows(n)` | pieces of `n` / sliding windows of `n` (`n` ≥ 1) |
| `by(f)`, `tally`, `index_by(f)` | an object: key → array of elements; key → count; key → element |
| `ok`, `errors`, `or(d)` | a stream of results: only the values; only the `error`s; errors replaced by `d` (`int(s).or(0)` works on one value too) |
| `join`, `join(sep)` | a string (no separator by default); elements are converted to text |
| `cycle` | an endless repetition (cut it with `take`); `xs * n` repeats `n` times |
| `expand`, `expand_bfs`, `expand_once`, `expand_bfs_once` | tree and graph traversals (see "Tree traversal") |
| `list`, `copy`, `deepcopy`, `par` | a stream into an array; shallow / deep copy; parallel mode for `::` |
| `f.on_error(h)` | on a function: a function that returns `h(e)` instead of failing; on an `error` value it calls `h` |

**Mutable arrays** (in a `:=` variable): `pop`, `pop(i)`, `ins(i, x)`, `discard(x)`, `+= x`, `-= k`. `pop` and `pop(i)` return the removed element.

**Objects:** `keys`, `values`, `o has key`, `#o`, `copy`, `deepcopy`, `remove(key)`.

**Paths** (arrays and objects nested in each other): `x.at(path)` reads (`none` if the path is missing), `x.set(path, v)` returns a changed copy, `x.upd(path, f)` applies `f` to the value, `x.paths` lists every path to a leaf. A path is an array of keys and indexes: `cfg.at(["db", "hosts", 0])`.

**Text:** `s.nums` — all integers in the text; `s.parse("move {n} from {a} to {b}")` — an object with the fields (numbers become `int`) or `none` if the text does not fit.

**Grids** (an array of strings or of arrays): `g.cells` — `[row, col, value]` triples, `g.find_all(v)` — positions, `g.near(p)` / `g.near8(p)` — neighbours inside the grid, `g.walk(p, dir)` — positions in a straight line, `a.dist(b)` — the Manhattan distance.

**Numbers:** `x.int` (cuts the fraction: `-3.7` → `-3`), `x.float`, `x.str`, `n.str(16)` for an `int` (`255.str(16)` is `"ff"`), `s.int(16)`, `s.num`.

**Functions:** `f.from(start)` is an infinite stream of repeated application.

**Input:** `request.line()`, `request.lines()`, `request.words()`, `request.ints()`.

## Additions: bits, math, streams, errors

### Bitwise operations

`&`, `|`, `^`, `<<`, `>>` work on integers. The precedence is as in Python: lower than `+ -`, higher than comparisons, so `6 & 3 == 2` is `(6 & 3) == 2`. A left shift does not overflow: `1 << 70` gives a big number.

```
putln(5 & 3, 5 | 3, 5 ^ 3)   // 1 7 6
putln(1 << 10, 1024 >> 3)    // 1024 128
```

### Math and text

The functions are `pow(a, b)`, `pow(a, b, mod)`, `gcd(a, b)`, `divmod(a, b)` (rounding down), `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `exp`, `log(x)`, `log(x, base)`, `log2`, `log10`, the constant `pi`, `sum(xs)`, `ord(c)`, `chr(n)`, `round(x, n)` (n from 0 to 15). Number bases: `int("ff", 16)` and `(255).to_string(2)`. Strings: `.repeat(n)`, `.pad_left(n, c)`, `.pad_right(n, c)`, `.center(n, c)`, `.count(sub)`, `.last_index_of(sub)`, `.split_once(sep)` (`[left, right]` or `none`), `.strip_prefix(p)`, `.strip_suffix(s)`, `.capitalize()`, `.is_digit()`, `.is_alpha()` (ASCII letters only). `.upper()` / `.lower()` / `.capitalize()` use full Unicode case rules (`"straße".upper()` is `STRASSE`).

```
putln(pow(3, 200, 1000), gcd(84, 36), divmod(-7, 2))   // 1 12 [-4, 1]
putln(round(3.14159, 2), int("-101", 2), (255).str(16))
putln("7".padl(3, "0"), "ab" * 3)                   // 007 ababab
```

### New stream and array methods

- `.scan(init, f)` and `.scan(f)` — a running total: `range(1, 6).scan(_1 + _2)` → `[1, 3, 6, 10, 15]`. The initial value is not part of the result.
- `.fmap(f)` — `map` plus flattening one level (an array or stream result is expanded, anything else stays as is).
- `.part(condition)` — a pair of arrays `[matching, not matching]`.
- `.min(f)` and `.max(f)` — the element with the smallest or largest key (the first one on a tie, `none` for an empty one).
- `.cycle()` — endless repetition; for n repetitions use `*`.
- `.expand_once(children)` and `.expand_bfs_once(children)` — graph traversal with memory: a node that was already seen is not emitted and not expanded a second time. Good for graphs with cycles.

### Assignment returns a value

The last statement of a function body, if it is an assignment, gives the assigned value: `inc = i -> i += 1` returns `i + 1`. `(i -> i += 1).from(0)` works the same way.

### Arrays in a function header

In a header you can write an array pattern, including a nested one and together with ordinary parameters. A space is required before `[`, otherwise it is an index.

```
swap [a, b] = [b, a]
f [a, [b, c]] n = a + b + c + n
step [a, b] = is a % b == 0 -> [b, a / b]
    else -> [b, a % b]
```

### The `_` rule in calls

Inside an argument of a method (`.map(...)`), a `::` body or a definition `f = ...`, the `_` sign refers to that outer function, even if it sits in an argument of an ordinary call. In `f = _ * int(_ / 2)`, both `_` are the same parameter of `f`, and `int` receives a number. So in `fact = _ * fact(_ - 1)` both `_` are the parameter of `fact`, and the call is an ordinary recursive call. That is only a rule of notation: without a base case such recursion never ends (`RecursionError`). Give the base case as a separate rule: `fact 0 = 1` before `fact = _ * fact(_ - 1)` makes `fact(5) == 120`.

### Specific cases with an ordinary value

After the specific cases of a function you can write `name = value`. This is a general case with no parameters: `parity 0 = "even"`, then `parity = "odd"`.

### Edge cases

- A function or lambda parameter is a local mutable copy: `inc = i -> i += 1` does not change the caller's variable. Arrays and objects are passed by reference: a function can change one only if the caller passed a mutable (`:=`) array; a constant (`=`) array gives a "constant argument" error.
- `/` on integers without `precision` gives a plain double (`1/3` → `0.3333333333333333`). `div(a, b)` rounds down: `div(-7, 2)` is `-4`, matching `divmod(-7, 2) == [-4, 1]`; `%` agrees with it: `-7 % 2` is `1`.
- On an empty array `.sum()` gives `0`, while `.avg()`, `.min()` and `.max()` give `none`.
- `precision(n)` applies to the whole program, imported modules included: calling it in a module changes the precision in the main file too.
- `request.ints()` with no limit reads all the remaining input, and a second call returns an empty array. With `.take(n)` the input is read line by line, only as many lines as needed, and the rest of the last line read is discarded: for `1 2 3` / `4 5`, `request.ints().take(2)` gives `[1, 2]` and the next `request.ints()` gives `[4, 5]`.
- `s.del(i)` and `s.ins(i, x)` on a string return a new string (strings are immutable), while on an array they change it in place.

### Error texts

Errors are printed in a technical format in English: `SyntaxError (line 3): unexpected token "}"`, `RuntimeError (line 5): cannot compare none and int with <`, `RecursionError: maximum recursion depth exceeded`. For unknown names and methods, a Python-style hint is added: `undefined variable "lenx". Did you mean: "lenn"?`, `array has no method .mapp. Did you mean: .map?` (based on edit distance; there are no hints for names shorter than three characters). An error also shows the source line, with a caret under the offending place when it is known:

```
RuntimeError (line 3): undefined variable "foo"
3 | putln(1 + foo(x) + y.bar)
  |           ^
```

The call depth limit is about 100,000 in the C version and about 600 in the playground (a browser stack limit).

## Several statements per line and your own operators

`;` ends a statement, exactly like a line break. In `is cond -> a += 1; b += 1` only `a += 1` belongs to the branch, `b += 1` always runs.

```
a := 0; b := 0
a += 1; b += 2
```

Your own operators are declared with a header, like functions, but with a symbol between the parameters:

```
x <+> y = [x[0] + y[0], x[1] + y[1]]    // infix, two parameters
~ a = -a                                 // prefix, one parameter
a ! = fac(a)                             // postfix: used as `5 !`
[x, y] <?> 0 = x                         // clauses and patterns work as in functions
[x, y] <?> 1 = y
putln([1, 2] <+> [3, 4], ~ 5, [7, 8] <?> 1)
```

- An operator is a run of `+ - * / % < > & | ^ ~ ! ? @ $ . :` written **between spaces** (a prefix operator may also follow `(`, `[`, `{` or `,`). Built-in symbols (`+`, `==`, `->`, `..` …) cannot be redefined.
- Precedence comes from the first character: `*` `/` `%` like multiplication, `+` `-` like addition, `<` `>` between shifts and comparison, `&` `^` `|` like bit operators, `=` `!` like comparison, anything else (`@ ~ ? $ .`) binds tighter than `**`. All are left-associative.
- A postfix operator is written after its operand and followed by a space, `)`, `,` or the end of the line (`5 !`, `[1, 2 !]`); it binds tighter than any infix operator: `1 + 3 ! * 2` = `1 + (3 !) * 2`.
- `a @ b` is an ordinary call of the function declared as `a @ b = …`, so it works with the JIT and with patterns.
- `x @= y` means `x := x @ y`.

## Default and named arguments

A parameter can get a default value with `name: value` in a header written with parentheses. A call can name its arguments with the same `name: value` form:

```
func(a, b: 2) = a + b
putln(func(2))             // 4        b is 2
putln(func(2, 5))          // 7
putln(func(b: 3, 4))       // 7        4 goes to the only parameter that is not named, a
putln(func(b: 3, a: 4))    // 7
obj = [a: 6, b: 7]
putln(func(...obj))        // 13       ... spreads an object into named arguments (and an array into positional ones)
```

- A default may use the parameters before it: `g(x, y: x * 10, z: y + 1)`.
- Parameters with defaults must come last.
- Named arguments also work when creating a value of a type: `Point(y: 4, x: 1)`; type fields take defaults with `y: 0` (or `y = 0`).
- Built-in functions do not accept named arguments.
- `func(obj)` still passes the object itself as one argument. Use `func(...obj)` to unpack it.

## Native modules (C, C++, Rust)

Heavy computations, an existing C library or a fast algorithm can live in a **native module**: a shared library (`.so`) that the program loads with `from("name")` and uses like ordinary functions. This works in the C engine only (`prismflow`), not in the browser playground.

Native code is **off by default** and is not sandboxed: it runs with the rights of the whole process, so load only libraries you trust. Allow it with a folder: `prismflow --native libs program.pr` (from C: `prism_set_native_dir`). `from("mylib")` looks for `libs/mylib.so` (or `libmylib.so`); after the `.pr` files, so a Prismflow module of the same name wins.

```
m = from("mylib")
putln(m.add(2, 3))             // 5
putln(m.sum([1, 2, 3.5]))      // 6.5
```

The interface is a small stable C ABI in `include/prism_ext.h`. A module in C:

```c
#include "prism_ext.h"
static PrismV add(PrismCtx *c, int n, const PrismV *a) {
    return prism_int(c, prism_get_int(c, a[0]) + prism_get_int(c, a[1]));
}
static void init(PrismReg *r) { prism_add(r, "add", add); prism_add_int(r, "ANSWER", 42); }
PRISM_MODULE(init)
```

Build it with `cc -shared -fPIC -O2 -Iinclude mylib.c -o libs/mylib.so`. C++ is the same (`c++ -shared -fPIC`; the header has `extern "C"` built in). For Rust there is the crate `prism-ext` (`examples/native/rust`): build a `cdylib` and declare `prism_module! { "fib" => fib }`, where each function is `fn(&Ctx, &[V]) -> V`.

Rules:
- Values are handles (`PrismV`) valid only during the call; strings are UTF-8 with a length (not necessarily zero-terminated); `0` is `none`. Numeric arrays are copied in bulk by `prism_read_floats` / `prism_read_ints` and created by `prism_floats` / `prism_ints`.
- A wrong type or index never crashes: the call fails with a RuntimeError such as `mylib.add: expected int, got string`. A Rust panic is caught and reported the same way. For an error as a value, return `prism_error(c, "message")`.
- Streams are passed as arrays. Native functions are refused inside `::par`. The JIT treats a native call as an ordinary call.
- The host refuses a module built for another ABI version (`PRISM_ABI`); a broken `.so` is an error message, not a crash. A crash inside native code (a segmentation fault) still kills the process, as in any language.

Examples with tests: `examples/native/` (C, C++, Rust) and `tests/native/run.sh`.

## Running safely, debugging, data formats

### `--sandbox`
```
prismflow --sandbox --time 2 --max-output 64 untrusted.pr
```
Disables files, http, the server, native and file modules, the JIT and `::par`. A program that runs too long ends with exit code 124 (`TimeLimit`), one that prints too much with 125 (`OutputLimit`); memory is limited to 64 MB unless `--mem` says otherwise. `--sandbox` cannot be combined with `--files`, `--native`, `--http`, `--serve`. It limits what the language can do and how much it can use; it is not an operating-system container.

### Documentation from code
```
/// Squares a number.
sq x = x * x

/// 2D point.
type Point [x, y]

putln(doc(sq))     # Squares a number.
```
`///` lines right above a function or `type` are its documentation; a blank line detaches them. `prismflow --doc file.pr` prints all of them as Markdown.

### Debugging
`dbg(x)` and `dbg(label, x)` print to stderr and return the value, so they can be put into the middle of an expression: `total = sum(dbg("items", items))`. `prismflow --trace file.pr` prints every call and return of your functions to stderr (`--trace-only f,g` limits it, `--trace-all` adds lambdas). `prismflow --profile file.pr` prints call counts and time per function; it uses the plain interpreter (no JIT), so compare functions with each other rather than reading absolute times.

### `match` with a condition
```
kind v = v match
    is [a, b] when a > b -> "falling pair"
    is [a, b] -> "pair"
    is int when v > 100 -> "big"
    is int -> "int"
    else -> "other"
```
The condition after `when` must be a `bool`; an arm whose pattern matches but whose condition is `false` is skipped.

### bytes
```
b = bytes("héllo")      # UTF-8 bytes; also bytes([104, 105]) and bytes(16) (zeros)
putln(b.hex(), b[0], b[1..3], #b)
putln(bytes_from_int(258, 2))            # <bytes 02 01>  (little-endian; "big" for big-endian)
putln(b.uint(0, 2), b.find(bytes("llo")))
data = file.read_bytes("photo.png")      # needs --files
```
Bytes are immutable. `.str()` gives an `error` value if the bytes are not valid UTF-8. `hex_decode(text)` and `base64_decode(text)` build bytes; `.hex()` and `.base64()` go back.

### Dates (UTC)
```
t = time.make(2024, 2, 29, 13, 5)        # seconds since 1970
putln(time.format(t, "%A %e %B %Y"))     # Thursday 29 February 2024
putln(time.date(t).weekday, time.parse("2024-03-01") - t)
```
`time.now()`, `time.make`, `time.date`, `time.format`, `time.parse`. Everything is UTC; there are no time zones. Bad input gives an `error` value.

### JSON and CSV
```
putln(json([a: [1, 2], b: "x"], 2))          # pretty-printed
rows = csv_records("name,age\nAnn,30\n")           # [[name: "Ann", age: "30"]]
putln(csv_str(rows))                              # back to text
```
`csv_parse` returns arrays of strings, `csv_records` objects keyed by the header row. Quotes, doubled quotes, embedded commas and line breaks follow RFC 4180; `csv_parse(text, ";")` changes the separator. All values read from CSV are strings.

### Many requests at once
If the handler of `http.serve` / `http.listen` is `async` (it uses `await` or `time.wait`), requests are processed at the same time: 20 requests that each wait 300 ms are answered in about 300 ms in total. Limits: WebSocket events are still handled one by one, and every concurrent request keeps about 3 KB until the program ends.

## Shortcuts

`req` is a short name for the `request` object (the same object). `request.word()` / `request.int()` are gone: use `request.line().trim()` and `request.line().int`.

`crange(b)` is `range(1, b + 1)`: a closed range, `crange(a, b)` and `crange(a, b, step)` include the end. Since 0.20 there are no other short or long aliases: every operation has exactly one name (see "One name per operation"). Strings also accept the stream methods over their characters: `"abc".map(_ + "!")`, `.any`, `.all`, `.find`, `.enum`, `.fold`. `.keep`, `.take_while` and `.skip_while` return a string (`"a1b2".keep(is_digit)` is `"12"`).

Values that mean an integer are accepted where an int is expected (indexes, slices, `range`, `take`, `skip`, `repeat`, `pad_left`, `"ab" * k`):
`list[4 / 2]`, `range(4 / 2)`, `list[a > b]` (`true` is 1, `false` is 0). A float that is not whole (`list[2.5]`) is still an error.

A function header may put a condition on a parameter: `f n < 0 = -n`. For an unnamed parameter, `_` in the body is the argument itself:

```
f <0 = _        // returns the argument when it is negative
f n = 100
```

A condition over several parameters goes after the parameter list with `when`; every parameter is visible in it, the clause is used only when it is `true`, and otherwise the next clause is tried:

```
nod a b when b == 0 = a
nod a b = nod(b, a % b)

mx a b when a > b = a
mx a b = b

w(a, b) when a + b > 10 = `big`      // paren form works too
w(a, b) = `small`
```

`f n < 0 = …` (a condition on one parameter) stays as it is. If no clause matches, the call is an error.

## Practice

Eight small complete programs. Each one has been checked in the playground and in the C version, and the result is given in the comments.

### FizzBuzz

```
range(1, 16) :: i ->
    out = is i % 15 == 0 -> "FizzBuzz"
          is i % 3 == 0 -> "Fizz"
          is i % 5 == 0 -> "Buzz"
          else -> str(i)
    putln(out)
// 1, 2, Fizz, 4, Buzz, Fizz, 7, 8, Fizz, Buzz, 11, Fizz, 13, 14, FizzBuzz
```

### Prime numbers

A condition function with `_` inside `all`: a number is prime if none of `2..n-1` divides it.

```
is_prime n = n > 1 and range(2, n).all(n % _ != 0)
putln(range(1, 50).keep(is_prime).list())
// [2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47]
```

Trial division checks every candidate against all smaller numbers. When you need many answers, build the primes once with the sieve of Eratosthenes and then only look numbers up: `n in primes` is several times faster, and asking the sieve directly (`sieve[n]`, one array access) is hundreds of times faster on large ranges.

```
limit = 5000
sieve := [true] * (limit + 1)
sieve[0] := false
sieve[1] := false
range(2, limit + 1):: i
    is sieve[i] and i * i <= limit ->
        range(i * i, limit + 1, i):: j
            sieve[j] := false
primes = range(limit + 1).keep(i -> sieve[i]).list()
is_prime_fast n = primes has n
putln(#primes, primes.take(5).list())      // 669 [2, 3, 5, 7, 11]
putln(is_prime_fast(4999), sieve[4999])             // true true
```

### Word count

```
text = "to be or not to be that is the question to be"
counts := [:]
text.split(" ") :: w ->
    counts[w] := (counts[w] ?? 0) + 1
putln(counts)
// [to: 3, be: 3, or: 1, not: 1, that: 1, is: 1, the: 1, question: 1]
```

### A bank account

A type, methods with dot syntax, changes only on an object from `:=`, and an error as a value.

```
type Account [owner, balance]

deposit(Account a, sum) =
    a.balance += sum

withdraw(Account a, sum) =
    is a.balance < sum -> error("insufficient funds")
    else ->
        a.balance -= sum
        a.balance

acc := Account("Anna", 100)
acc.deposit(50)
putln(acc)                  // Account[owner: "Anna", balance: 150]
putln(acc.withdraw(30))     // 120
r = acc.withdraw(500)
putln(r)                    // error("insufficient funds")
putln(r ?? "denied")        // denied
```

### A student table

```
students = [
    [name: "Anna", grade: 5],
    [name: "Boris", grade: 3],
    [name: "Vera", grade: 4],
    [name: "Gleb", grade: 5]
]
putln(students.keep(.grade >= 4).map(.name))       // ["Anna", "Vera", "Gleb"]
putln(students.sort(-_.grade).map(_.name))           // ["Anna", "Gleb", "Vera", "Boris"]
putln(students.map(_.grade).avg())                   // 4.25
```

### Fibonacci numbers as a stream

The state is a pair `[a, b]`, the step produces the next pair, and `.from` repeats the step endlessly.

```
step = p -> [p[1], p[0] + p[1]]
putln(step.from([0, 1]).take(10).map(_[0]).list())
// [0, 1, 1, 2, 3, 5, 8, 13, 21, 34]
```

### The Collatz conjecture

There is no loop: `take_while` cuts off the stream of steps.

```
step n = is n % 2 == 0 -> div(n, 2)
         else -> 3 * n + 1
putln(step.from(6).take_while(_ != 1).list())       // [6, 3, 10, 5, 16, 8, 4, 2]
putln(#step.from(27).take_while(_ != 1).list()) // 111
```

### Traversing a tree from input

The input is the number of nodes `n` and `n - 1` edges. A traversal element holds a `[node, parent]` pair, so that it does not go back.

```
// input: 5 / 1 2 / 1 3 / 2 4 / 3 5
[n] = request.ints().take(1).list()
adj := [[]] * (n + 1)
request.ints().take(2 * (n - 1)).chunks(2).list() :: e ->
    adj[e[0]] += e[1]
    adj[e[1]] += e[0]
kids = p -> adj[p[0]].keep(_ != p[1]).map([_, p[0]])
putln([[1, 0]].expand(kids).map(_[0]).list())       // [1, 2, 4, 3, 5]
putln([[1, 0]].expand_bfs(kids).map(_[0]).list())   // [1, 2, 3, 4, 5]
```

### Convenience (0.16)

```
a.find(>2)            // = a.find(_ > 2)
a.map(*2              // = a.map(_ * 2))
o.items().map((k, v) -> k + "=" + v)
o.map_values(_ * 2).filter_values(>1)
words.max(#_)        // element with the longest length
x.fixed(2)            // "3.14"
a.sort(desc)
read(x)? + read(y)?   // an error returns from the function at once
putln(system.version, system.os)
```

## Prism in web pages (0.17)

```html
<button id="b">Click</button>
<p id="out"></p>
<script src="prism.js"></script>
<script type="text/prism">
n := 0
query("#b").on_click::
    n += 1
    query("#out").text := `clicked {n}`
</script>
```

- Events are streams: `el.on_click:: e -> ...` subscribes and returns immediately; the body runs per event.
- Elements: `text`, `html`, `value`, `class`, `style.color := "red"`, `append`, `remove`, `query`, `toggle_class`...; create with `create("li", "text")`.
- `every(ms):: _ -> ...` is a timer stream; `time.wait` works without blocking the page.
- `js` is the browser `window` (for example `js.Telegram.WebApp.ready()`).
- Double-click use (`file://`): `python3 web/prism-pack.py page.html` makes one self-contained file. On a server (GitHub Pages) `<script type="text/prism" src="app.pr">` works as is.

## Named function expressions and `this`

`name(params) = body` is an expression: it defines `name` and returns the function, so it fits inside a call.

```
putln([1, 2, 3].map(inc(x) = x + 1))   # [2, 3, 4]
putln([5].map(f(n) = is n <= 1 -> 1 else -> n * f(n - 1)))   # [120]
```

A function stored in an object field sees the object as `this` when called as `o.f()`:

```
c = [n: 0, add: k -> this.n += k]
c.add(2)
putln(c.n)   # 2
```

`this` is not set for plain calls or UFCS (`add(c, 2)`).

## Methods in objects, watching variables, tests

Methods can be written next to the fields: `name(params): body`.

```
c = [n: 0, add(k): this.n += k, get(): this.n]
```

**Watching.** `x.changes` is a stream of the new values of `x` (or of a field: `p.hp.changes`). The handler runs right at the assignment, only when the value really changes.

```
x := 5
x.changes.keep(<0):: x := 0          # x never stays negative
x.changes.with_old():: new, old -> putln(`{old} -> {new}`)
x.changes.take(3):: v -> putln(v) # stage take, skip, take_while, skip_while, window, enumerate, unique, sel, wh
```

`stop` inside the handler ends the watch. `x.guard(f)` passes each value assigned to `x` through `f` before storing it: `x.guard(max(_, 0))`; `x.guard(none)` removes it. In-place changes of arrays and objects (`a[i] := …`) are not tracked, and while anything is watched the JIT is off.

**Tests.** `assert(cond, msg)` and `assert_eq(a, b)` raise an error when they fail. `test "name":` blocks are skipped in a normal run; `prismflow --test file.pr` runs them and prints a summary (exit code 1 on failures).

```
test "add":
    assert_eq(add(1, 2), 3)
```

New array functions: `drop`, `drop_while`, `flatten`, `count_by`, `shuffle`, `sample`.

### Performance tip: growing arrays

In a loop, append with `a += x` (pushes in place). `a := a + [x]` creates a new array each iteration, and the old copies stay in memory until the program ends, so long loops can hit the memory limit.

## Moving from 0.19 to 0.20

Version 0.20 renames most of the library and changes a few pieces of syntax. There is no compatibility mode: old names give ordinary errors. The main changes:

- `xs has x` instead of `x in xs` (arrays, strings, object keys; `not xs has x`).
- `#x` is the length (it applies to the whole chain on its right: `#xs.keep(f)`, and `(#xs).str` for a method on the number). `len`, `.len`, `.count()` are gone.
- Output is `put` and `putln` only; they return their single argument.
- `x ~= f` means `x := f(x)`.
- A call may drop its parentheses at the start of a line and on the right of `x = …`: `putln a, b`, `f g x` is `f(g(x))`.
- A method or a hole takes an argument the same way: `2.div 3`, `_1 _2` is `_1(_2)`. Inside another call it takes one argument (commas belong to the outer call); at the start of a line `xs.ins 0, 5` takes them all.
- `put (a).b` (space before the parenthesis) prints `a.b`; `put(a).b` calls `.b` on what `put` returns.
- Module functions without arguments need no parentheses: `req.line`, `req.ints`, `time.program`.
- Consecutive lines that hold only one string each are joined with `\n` (instead of `"""`).
- `x.f` without parentheses is a call `f(x)`; there are no bound method references (use `_.f` or a lambda).
- One name per operation (see the table in "One name per operation" above), `where` / `select` as words are gone.
- New: `pairs`, `dedupe`, `runs`, `tally`, `index_by`, `top`, `at_max` / `at_min`, `ok` / `errors` / `or`, `nums`, `parse`, paths (`at`, `set`, `upd`, `paths`), grid helpers (`cells`, `find_all`, `near`, `near8`, `walk`, `dist`).

**Migrator.** `python3 tools/prismmigrate.py file.pr ...` rewrites 0.19 programs in place (a copy stays as `file.pr.bak`; `--stdout` prints the result, `-o out.pr` writes elsewhere). It converts names, `len`, `in`, `print`/`write`, `"""`, `where`/`select`. It guesses the receiver of `.remove`/`.rem` from literals and from the variable's declaration (array: `pop(i)`, string: `del(i)`, object: `remove(key)`), turns `.repeat(n)` into `* n`, `write(a, b)` into one `put` with interpolation, and `request.word()` / `request.int()` into `request.line()…`. Places it still cannot decide (a `.remove` on a value of unknown type) are left as they are and reported as `MANUAL:` on stderr. Always run your tests after migrating.
