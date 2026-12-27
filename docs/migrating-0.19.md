# Moving from 0.19 to 0.20

Version 0.20 renames most of the library and changes a few pieces of syntax. There is no compatibility mode: old names give ordinary errors. The main changes:

- `xs has x` is the main membership test (arrays, strings, object keys; `not xs has x`); `x in xs` was removed in 0.21.4.
- `#x` is the length (it applies to the whole chain on its right: `#xs.keep(f)`, and `(#xs).str` for a method on the number). `len`, `.len`, `.count()` are gone.
- Output is `put` and `putln` only; they return their single argument.
- `x ~= f` means `x := f(x)`.
- A call may drop its parentheses at the start of a line and on the right of `x = …`: `putln a, b`, `f g x` is `f(g(x))`.
- A method or a hole takes an argument the same way: `2.div 3`, `_1 _2` is `_1(_2)`. Inside another call it takes one argument (commas belong to the outer call); at the start of a line `xs.ins 0, 5` takes them all.
- `put (a).b` (space before the parenthesis) prints `a.b`; `put(a).b` calls `.b` on what `put` returns.
- Module functions without arguments need no parentheses: `req.line`, `req.ints`, `time.program`.
- Consecutive lines that hold only one string each are joined with `\n` (handy instead of `"""`).
- `x.f` without parentheses is a call `f(x)`; there are no bound method references (use `_.f` or a lambda).
- One name per operation (table below), `where` / `select` as words are gone.
- New: `pairs`, `dedupe`, `runs`, `tally`, `index_by`, `top`, `at_max` / `at_min`, `ok` / `errors` / `or`, `nums`, `parse`, paths (`at`, `set`, `upd`, `paths`), grid helpers (`cells`, `find_all`, `near`, `near8`, `walk`, `dist`).

**Migrator.** `python3 tools/prismmigrate.py file.pr ...` rewrites 0.19 programs in place (a copy stays as `file.pr.bak`; `--stdout` prints the result, `-o out.pr` writes elsewhere). It converts names, `len`, `in`, `print`/`write`, `"""`, `where`/`select`. It guesses the receiver of `.remove`/`.rem` from literals and from the variable's declaration (array: `pop(i)`, string: `del(i)`, object: `remove(key)`), turns `.repeat(n)` into `* n`, `write(a, b)` into one `put` with interpolation. Places it still cannot decide (a `.remove` on a value of unknown type) are left as they are and reported as `MANUAL:` on stderr. Always run your tests after migrating.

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

`min(f)` and `max(f)` replace `min_by`/`max_by`. `concat` stays (no `cat`), `count` is for strings only, `repeat` is gone (use `*`). Old names give an ordinary "no such method" error; the `prismmigrate` tool converts 0.19 programs.
