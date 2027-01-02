# Changelog

## 0.26.1 — 2027-01-02

- Fix (C engine): a loop running inside an awaited task (`await bot.run()`) never released the memory of its iterations, so long-running bots ended with "out of memory".

## 0.26.0 — 2027-01-02

- New: `t.nodes` (every object of a tree, depth-first) and `t.rewrite(f)` (rebuild a tree bottom-up).
- New: `is Add [l, r]` in `match`; `(Add [l, r])` in function headers now matches fields by name (before: never matched).
- Fix: `o.keys`, `o.values`, `o.items`, `o.paths` without parentheses on an object call the method when there is no such field (before: `none` in C, a function in JS).
- `a.zip(b, f)` applies `f` to each pair (before: `f` was silently ignored); other extra arguments are an error.

## 0.25.0 — 2027-01-01

- New: `a ++ b` joins two arrays (or streams) into a new array; `xs ++= ys` appends in place.
- Removed: `.cat(...)` (use `++`). A user-declared `a ++ b` takes priority over the built-in one.
- `rand(a, b)` — random int from `a` to `b` inclusive; other argument counts are errors (before: arguments were silently ignored).
- `f @ a` in a call without parentheses means `f(@ a)` when `f` is a function and `@` has a prefix form (before: `putln @ 5` printed nothing).

## 0.24.3 — 2027-01-01
- Fix: `putln n=expr` (without parentheses) silently declared a new function `putln`, so nothing ran. It now prints the value and binds `n`, like `putln(n=expr)`.

## 0.24.2 — 2026-12-31
- `map_values` → `mapv`, `filter_values` → `keepv` (old names removed).
- Fix: `.type`, `.str`, `.put`, `.putln` work on `none` and on error values (before: an error gave a silent `none`, `none` raised an error).

## 0.24.1 — 2026-12-31
- `windows` → `wnds`, `with_old` → `oldv` (old names removed).

## 0.24.0 — 2026-12-31
**Short names. The old names are removed (no aliases).**
- New: `.freq()` / `.freq(f)` — object `key: count` (was `count_by`). `.cnt(x)` — number of matches of a value, a condition or a substring; `.cnt()` — number of elements (was `.count`).
- Methods: `concat`→`cat`, `replace`→`repl`, `chunks`→`chunk`, `deepcopy`→`dcopy`, `take_while`→`takew`, `skip_while`/`drop_while`→`dropw`, `interpret`→`interp`, `is_alpha`→`alpha`, `is_digit`→`digit`, `changes`→`diffs`, `expand`→`grow`, `expand_once`→`grow1`, `expand_bfs`→`bfs`, `expand_bfs_once`→`bfs1`, `base64`→`b64`.
- Functions: `factorial`→`fact`, `random`→`rand`, `precision`→`prec`, `shuffle`→`shuf`, `sample`→`draw`, `dedupe`→`dedup`, `iterate`→`iter`, `rotate`→`rot`, `transpose`→`flip`, `heap_push/pop/peek`→`hpush/hpop/hpeek`, `base64_decode`→`unb64`, `hex_decode`→`unhex`, `csv_parse`→`uncsv`, `csv_records`→`csvobj`, `csv_str`→`csv`.

## 0.23.4 — 2026-12-29
- Build fix: GCC 14 refused to compile the C engine (`strncasecmp` without `<strings.h>`, present since 0.13.0), so the GitHub release workflow failed. The language itself is unchanged.

## 0.23.3 — 2026-12-29
- Packaging fix: archives of 0.22.0–0.23.2 did not contain the `.pr` test programs and examples under `c/`, so `make test` (and the release workflow) failed. The language itself is unchanged.

## 0.23.2 — 2026-12-29

- `return` written directly in the body of `::` now exits the function (before it only ended that iteration and the value was silently lost).

## 0.23.1 — 2026-12-29

- A call without parentheses now works in one-line function bodies (`p a = putln a`), and before `else` on the same line.
- Python: `from calc import *` imports the module's names (it silently imported nothing).

## 0.23.0 — 2026-12-29

- Python: functions can be passed to Prism and returned from it (callbacks run on the caller's thread and may call back).
- Python: named arguments; `http.*`, the web server and native modules can be allowed (`load(..., http=True, server=True, native=dir)`, `prismflow.allow(...)`).
- C API: `prism_call_value`, `prism_drop`, `prism_set_host_handler`, `prism_host_dead`, `prism_alloc`. `prism_call` arguments now end with a list of named arguments.

## 0.22.0 — 2026-12-29

- Python: `import prismflow` lets Python import `.pr` files and call their functions (`python/`, see `python/README.md`).
- C API: `prism_call`, `prism_get`, `prism_names`, `prism_release` — call functions of a loaded program from the host.

## 0.21.7 — 2026-12-27

- Fixed: the automatic `_` did not apply before `[` and `#`: `.map([0])`, `.keep([0] > 0)`, `.sort([1])`, `.map([1..])`, `.map(#)` now work. `[a, b]`, `[]` and brackets with `_` inside are still array literals.

## 0.21.6 — 2026-12-27

- New flag `--jit-dump DIR`: saves the generated machine code (raw bytes), one file per loop or recursive function; works on x86-64 and ARM64.

## 0.21.5 — 2026-12-27

- JIT: `%` with float operands is compiled.
- JIT: a branch it cannot compile (strings, a value of another type, a call to `putln`) no longer stops the whole loop from being compiled; those iterations run in the interpreter. If such a branch is taken often, the compiled loop is switched off.
- New flag `--jit-why`: which loops were compiled, and why the others were not.
- A float/`%`/string-heavy search loop from a user report: about 18 s → 0.8 s on x86-64.

## 0.21.4 — 2026-12-27

- Removed: `where` / `select` (they still worked and produced a confusing `expected "]", got ","` error). The error now says to use `.keep` / `.map`.
- Removed: `x in xs`. Write `xs has x`.
- Fixed: a lambda body can call without parentheses: `range(2):: v -> putln v`, `f = x -> putln x`.
- Errors for removed methods name the replacement (`.filter` is now `.keep`, and so on); messages no longer suggest old names.
- Docs: the tutorial no longer lists old names (moved to `docs/migrating-0.19.md`); fixed the playground reference; input is shown as `req.line`.

## 0.21.3 — 2026-12-26

- Documentation brought in line with the language: removed names (`.catch_error`, the `*_re` methods' old names, `comb`, `bisect_*`, `permutations`, `reduce`, `filter`, `where`/`select`, the "Short forms" section and others), `#` comments, wrong statements about `a[1.0]`, `_` in recursive calls and the JIT being off by default.
- Installer: the check of a downloaded binary and the closing hint used `print`, which no longer exists.

## 0.21.2 — 2026-12-26

- `sort` on integers or floats (and `sort(key)` with numeric keys) uses a radix sort: several times faster on large arrays, same result, still stable.
- The garbage collector no longer scans compact arrays of numbers and bools.
- JIT: recursive functions whose self-calls are all tail calls keep their values in CPU registers, as loops already did; division and remainder by a constant power of two compile to a shift and a mask. x86-64: copying a float between registers no longer stalls on the old value.

## 0.21.1 — 2026-12-26

- Fixed a 0.21.0 slowdown when the garbage collector ran in a program with very large arrays: finding an array from a pointer into its middle no longer scans backwards through it, loops reuse their memory again after a collection, and picking a free block is constant time.

## 0.21.0 — 2026-12-25

- `req.int` and `req.word` are back (`req.int`, `req.int(n)`).
- `min`/`max` accept a stream (`min(range(5))`, `min(req.ints)`).
- Calls without parentheses work in `is` and `when` conditions (`is type x == "int"` is `type(x) == "int"`) and after `await`.
- Garbage collector for the whole heap (arrays, objects, strings, big numbers): a long loop that keeps replacing an object or an array no longer runs out of memory. It is off while tasks, a server, `::par`, native modules or watching are in use.
- The JIT is on by default on x86-64 and ARM64 (`--no-jit` turns it off; `--sandbox` never uses it).
- JIT: a function can receive another function as an argument (`apply f x = f(x)`).
- JIT: a variable holding an object with numeric fields that a loop replaces on every step (`p := [x: p.x + p.vx, ...]`, `p ~= step`) no longer allocates.
- Loops whose body uses neither `_` nor `i ->` now reach the JIT too.
- Bytecode: a comparison followed by a jump is one instruction (about 5% on recursion).

## 0.20.0 — 2026-12-23
**Breaking release: a new naming scheme and a few syntax changes. There is no compatibility mode (the bot and old programs stay on 0.19.x); `tools/prismmigrate.py` converts programs.**

Syntax:
- `xs has x` replaces `x in xs` (arrays, strings, object keys; `not xs has x`; the hole form `xs has _`).
- `#x` is the length and applies to the whole postfix chain on its right (`#xs.keep(f)`, `(#xs).str`). `len`, `.len`, `.cnt`, `.count()` are gone.
- Output is only `put` / `putln` (space-separated arguments). They return their single argument (otherwise `none`). `print` / `write` are gone.
- `x ~= f` means `x := f(x)`.
- A call may drop its parentheses at the start of a statement and in one-line `is … ->` arms: `putln a, b`; chains `f g x` = `f(g(x))`.
- Consecutive lines that each hold one string literal are joined with `\n` (replaces `"""` for multi-line text).
- `x.f` without parentheses is a call `f(x)` for strings, arrays, streams, numbers and booleans; bound-method references are removed.
- The words `where` / `select` (`wh`, `sel`, …) are removed.
- `.or` is allowed as a member name (`x.or(d)`).

Names (one name per operation): `keep`, `fmap`, `part`, `fold`, `has`, `pos`/`rpos`, `rev`, `uniq`, `enum`, `chunks`, `windows`, `by`, `list`, `obj`, `ins`, `padl`/`padr`, `cap`, `cut`, `starts`/`ends`, `unpref`/`unsuf`, `re_full`/`re_has`/`re_find`/`re_all`/`re_sub`/`re_split`, `discard`, `deepcopy`, `del(i)` (strings), `pop(i)` (arrays), `on_error`, `int`/`float`/`str`/`num` (`s.int(16)`, `n.str(16)`), `json`/`unjson`, `binom`, `ords`, `pick`, `cross`, `slot`/`slot_after`, `min(f)`/`max(f)` instead of `min_by`/`max_by`. `repeat`, `sliding` are removed (`req` stays). Old names give an ordinary error.

New:
- Stages and helpers: `pairs`, `dedupe`, `runs`, `tally`, `index_by`, `top(k, f)`, `at_max` / `at_min`.
- Text: `s.nums`, `s.parse("move {n} from {a} to {b}")`.
- Errors as a stream: `.ok`, `.errors`, `.or(default)` (also on a single value).
- Paths: `at`, `set`, `upd`, `paths`. Objects now accept calls of global functions in method form (`o.at(path)`).
- Grids: `cells`, `find_all`, `near`, `near8`, `walk`, `dist`.
- `tools/prismmigrate.py`: converts 0.19 sources (checked on the 0.19.6 test suite: 553 of 562 programs with plain output migrate to identical output; the rest use removed features). It guesses the receiver of `.remove`/`.rem`, rewrites `.repeat`, multi-argument `write`; reports what it cannot decide as `MANUAL:`.

Fixes found in use:
- Chains without parentheses were silently limited to 8 names (now 64).
- `put (a).method` applies the method to `a`, not to the result of `put`.
- `x.method arg`, `_1 _2` and `y = f x` work without parentheses.
- `req.line` / `req.ints` / `req.words` / `req.lines` and `time.program` / `now` / `date` / `world` / `time` are called without parentheses.
- `_` works in arguments of calls without parentheses (`putln xs.fmap _ * 2`, `if c, _ + 1`).
- `else` without `->` reports what to write.
- Streams can be sliced: `req.ints[1..]`.
- `.reduce` error says that it is now `.fold`.
- C engine: `int()` of a float beyond 64 bits gives a big integer (as the JS engine did); `range` / `crange` accept big integer bounds; `#range(...)` of big bounds in both engines.
- Playground: `put` without `putln` got stuck on its first value in loops with `time.wait`; partial lines are now shown live and `\r` redraws them. Programs that read no input no longer restart while waiting.

Fixes after an audit:
- Migrator no longer renames object fields (`user.count`, `[len: 3]`) or the program's own functions and variables (`product`, `comb`, `reverse`, `len`) — the earlier version silently changed what such programs did. If you migrated with it, migrate again from the `.bak` copies.
- `at_max` / `at_min` of an empty array give `none`; `at` on a path that does not fit gives `none`; `set` / `upd` through a missing path report which key is missing.
- ARM64 JIT check: the emulator did not provide the rollback log (`JCtx.logbase`), so every nested-loop kernel was reported as bad; fixed (the generated code was fine on a sample of 141 kernels).

Checks: tests 836/836 at JIT 0/1/2, GC=2, POISON; server, concurrency, native, sandbox, CLI, prismcheck suites; JIT and closed-form fuzzers; JS parity; speed unchanged (collatz 1.2 s without JIT, 0.18 s with).

## 0.19.6 — 2026-12-21
Speed (C engine, interpreter without JIT):
- The register bytecode now also compiles functions that pass **variables as call arguments** (`clen(cnext(n), k + 1)`, `mit(x, y, cx, cy, k + 1)`, `div(n, 2)`); before, any such function fell back to the slow tree walk. The "constant argument" rules are kept exactly (a frozen parameter passed on stays frozen; checked against `PRISM_NOVM=1`). Measured with `PRISM_JIT=0 PRISM_CLOSED=0`: collatz 2345 → 1218 ms, mandelbrot 663 → 270 ms (x86-64); functions without such calls (fib) are unchanged.
- Test: `tests/parity/vm_pathargs.pr`.

## 0.19.5 — 2026-12-21
Speed (C engine), after the comparison with Python/Node/Lua/C:
- JIT compiles recursive functions with up to **5 parameters** (was 4). The Mandelbrot benchmark written as `mit x y cx cy k = … mit(…, k + 1)` was never compiled: 660 → 50 ms (x86-64; ARM64 checked with the emulator).
- **Tail self-calls** (`clen(cnext(n), k + 1)`) become a jump to the start of the function: no frame, no stack use. The tail chain is capped at the interpreter's recursion depth, so an endless `f n = f(n + 1)` still ends with `RecursionError` instead of hanging.
- `PRISM_JIT=1` no longer makes real recursion slower: the C executor ran `fib` twice as slowly as the interpreter (650 vs 330 ms). Such functions are now compiled only by the native JIT (`PRISM_JIT=2`); tail-recursive ones still run in mode 1.
- Calling a compiled function from the interpreter looks names up through a cache (same environment and name epoch → same variable): 5–8% on call-heavy code.
- `str(int)` and string interpolation of integers no longer go through `snprintf`: the dictionary benchmark −25%.
- Tests: `tests/parity/jit_args5.pr`, `tests/jit/genrec2.py` (random recursion with 1–5 parameters, in `fuzz.sh` and `a64_check.sh`).

## 0.19.4 — 2026-12-20
Big numbers in loops no longer pile up (C engine, command-line `prism`):
- A `::` loop that keeps a big number in an outer variable (`a, b := b, a + b`, `f := f * i`, `q := q * q % m`) now frees the dead intermediate values. Before, every step's number stayed in memory until the loop ended: Fibonacci for 100 000 steps and `f := f * i` for n = 30 000 hit the 256 MB limit. Now both run in about 20 MB (`f := f * i` to 20 000 in 0.2 s, Fibonacci 100 000 steps in 0.3 s).
- How: numbers of 64+ limbs (~570 digits) live in a separate heap with a mark-and-sweep collector. It is conservative: any word in the arena, the VM or the C stack that points inside a number keeps it alive, so it can only keep too much, never free a number that is still reachable (aliases such as `prev := f`, arrays, objects, closures are covered by the same scan). It is stress-tested with a collection on every big-number allocation over the whole test suite (JIT 0 and 2, poisoned freed memory).
- The collector runs only where it can see every reference: plain `prism file.pr` runs without tasks (`async`/`await`), `par`, `--serve`/HTTP server and native modules. In those programs big numbers stay in the arena exactly as before (no behaviour change, just no freeing in loops). The library API (`prism_new`) has it off unless the host calls `prism_set_gc(vm, 1)`. `PRISM_GC=0` turns it off, `PRISM_GC=2` is the stress mode.
- New test `tests/parity/big_gc.pr` (both engines).
- New `write(a, b, ...)`: prints without a line break and without separators and flushes at once (`write("\r" + i)` redraws one console line). In the JS playground the text joins the next `print` line.

## 0.19.3 — 2026-12-20
More big-integer speed (C engine):
- Division of big numbers uses Burnikel–Ziegler recursive division on top of Karatsuba: 280 000-digit by 170 000-digit number 1.6 s → 0.09 s (CPython 0.07 s). Knuth D is still used for small divisors (its inner loop no longer allocates per probe).
- `isqrt(n)` starts Newton's iteration from `10 ** ceil(digits/2)` instead of `n`: `isqrt(10 ** 20000)` 4.9 s / out of memory → 0.02 s (both engines, shared prelude).
- `pow(a, b, mod)` works for integers beyond 64 bits (square-and-multiply, memory of each step freed); `mod` must be positive then.
- (The loop-accumulator limit noted here is fixed in 0.19.4.)

## 0.19.2 — 2026-12-19
Big integers (C engine; the JS engine already used native BigInt):
- `factorial(n)` is now a native function (product tree + Karatsuba multiplication) instead of a prelude `reduce`: `factorial(50000)` 4.4 s → 0.04 s, `factorial(500000)` ~2 s (CPython: 1.5 s); before it needed gigabytes (every step left a copy of the whole number in memory). `factorial(-1)` is now an error value (it used to return 1).
- Multiplication of big ints uses Karatsuba from 40 limbs (base 1e9), schoolbook is carry-delayed; division uses Knuth's algorithm D (it was a binary search per digit with a temporary number per probe, O(n²·30) allocations).
- `reduce` over an array or a range frees the memory of each step, so `range(2, n+1).reduce(1, (a, b) -> a * b)` and `prod(...)` run in constant extra memory (time is still O(n²) for big results, like in any language without a product tree).
Known limit: a loop that keeps a big number in an outer variable (`f := f * i`) still keeps one copy per iteration until the loop ends — use `factorial`, `prod`, or `reduce`.

## 0.19.1 — 2026-12-18
Memory fix for long-running programs (C engine). A Telegram bot written in Prismflow ran out of memory ("out of memory (limit 256 MB)") after 6–8 hours. There is no tracing garbage collector: memory of a `::` loop iteration is released when the iteration ends, and four cases defeated that:
- `return <array/object/string>` inside any function marked every enclosing loop iteration as "still in use", so nothing was freed (the main cause: ~70 KB per getUpdates poll in the bot). Now only iterations that really started before the function was called are kept.
- A loop whose body waits (`http.request`, `time.wait`, `await`) never freed anything. Now it frees its iterations when no other task is running (a task started during the iteration still keeps it, as before).
- A loop body that creates a closure (for example a nested `::` or `.find(x -> …)` over a local) leaked its scope on every iteration.
- A recycled scope that grew past 6 variables kept the whole iteration alive.
Measured on a bot simulation with a fake Telegram server: growth 3 MB/s → 0 (RSS flat at ~7 MB over 60 s). New regression tests: `ret_mem`, `nested_mem`.
Also: `(x match⏎    is …⏎    else …⏎).method()` — a `match` with indented branches inside parentheses now works (it used to fail with a confusing "expected indented branches, got is"); when branches are not indented under `match` the message now says so.
What still grows by design: data you store into long-lived variables/objects (`st.store`, logs, caches) and `a := a + [x]` in a loop (use `a += x`).

## 0.19.0 — 2026-12-17
The 0.18.x work and the JavaScript bridge, released together.
- **JavaScript → Prismflow:** on a page, ordinary JavaScript can use what Prismflow scripts declared: `prism.f(2)` (also `prismflow.f(2)`), `prism.counter = 5` (for `:=` names; a new name creates a variable), `prism.run(code)`, `prism.onready(cb)`. Numbers/strings convert both ways; arrays/objects are copied. See the web guide. Example: `examples/web/from-js.html`.
- Short method names: `rem` (remove, also `o.rem(key)`), `rem_val`, `ins`, `idx`, `last_idx`, `has` (contains), `starts`, `ends`, `repl`, `cap`, `padl`, `padr`, `enum`, `group`, `fmap`, `uniq`, `cat`, `list`, `obj` (plus the earlier `rev`, `cnt`). A function of your own with the same name takes priority. The short forms also work as plain functions, like the full names (`rev(xs)`, `uniq(xs)`, `list(x)`). JS playground: `.wh(...)` / `.sel(...)` now work as methods on arrays and streams (as in the C engine).

- `a.remove_value(x)` removes the first element equal to `x` (returns `true`/`false`); `o.remove(key)` deletes an object key and returns its value (`none` if absent). Both need a mutable variable, like `.pop`.
- `gcd(…)` and `lcm(…)` take any number of ints or one array of ints (`lcm` is now built in).

- Function headers: `when` condition over all parameters — `mx a b when a > b = a`, `nod a b when b == 0 = a`, `w(a, b) when a + b > 10 = …` (also with array/object patterns, `f [x, y] when x > y = …`). Clauses are tried in order; not combinable with default values.
- Speed (C engine): faster method dispatch, `a += x` push without copying, string sort by 8-byte key prefix (~3.5x), `x in array` fast loops for int/string (~8x), cached variable lookup through nested loop scopes, cheaper `:=` declarations. Typical array benchmarks are now 0.1-2x of Node; BFS with a queue stays ~3x (the interpreter overhead is spread evenly, there is no single hot spot; JIT does not compile loops that push arrays). Tip: in loops write `a += x` — `a := a + [x]` builds a new array each time and the old ones are not freed until the program ends.

## 0.18.0 — 2026-12-14
- Named function expressions: `name(params) = body` works anywhere an expression is allowed and returns the function (and defines `name` in the enclosing scope): `print([1,2,3].map(a(x) = x + 1))` → `[2, 3, 4]`. This gives lambdas recursion: `f(n) = is n <= 1 -> 1 else -> n * f(n-1)`. The body may be a block inside parentheses. Not hoisted; only the paren form.
- `this` in object functions: a function stored in an object field and called as `o.f()` sees the object as `this` (also inside lambdas created in it). `this` is mutable: `this.n += 1` works even if the object was bound with `=`. Not set for plain calls, UFCS (`f(o)`) or `(o.f)()`.
- Methods in object literals: `[n: 0, add(k): this.n += k, twice(k):⏎ block]` — `name(params): body` next to `key: value`.
- Watching: `x.changes` is a stream of new values of a variable (or of an object field: `p.hp.changes`), delivered synchronously at assignment, only on real change; use it with `::` and the usual stages (`wh`, `sel`, `take`, `skip`, `take_while`, `skip_while`, `window`, `enumerate`, `unique`); `x.changes.with_old()` yields `[new, old]` (a two-parameter handler gets them as two arguments); `stop` ends the watch. `x.guard(f)` passes every value assigned to `x` through `f` before it is stored (`x.guard(max(_, 0))`, `x.guard(none)` removes it). Handlers may assign (recursion is limited like any recursion). Not tracked: in-place changes of arrays/objects (`a += 1` on an array, `a[i] := …`), loop variables. While something is watched, JIT and closed-form shortcuts are switched off.
- `.wh(f)`, `.where(f)`, `.sel(f)`, `.select(f)` are accepted as method names too (same as the infix words).
- New array functions (UFCS): `drop(n)`, `drop_while(f)`, `sliding(n)`, `flatten()` (any depth), `count_by(f)` (object of counts), `shuffle()`, `sample()` / `sample(n)`.
- Tests: `assert(cond, msg)`, `assert_eq(a, b, msg)`; `test "name":` blocks (skipped in a normal run) and `prismflow --test file.pr` (also `node run.js --test file.pr`): prints ok/FAIL per test and a summary, exit code 1 on failures. `system.testing` is true in that mode.
- HTML pages: all `<script type="text/prism">` blocks of a page now share one scope (a block can use functions defined by an earlier one, e.g. `src="draw.pr"`); user functions are callable on JS objects with dot syntax (`ctx.box(x, y, w, h, "red")`). New examples: `tetris.html`, `draw.pr` + `draw-demo.html` (`src=` needs http/https, not file://).
- Fix: `time.program()` in the playground (live-input mode) started from a negative offset.
- Tests: parity `fn_expr`, `this_obj`, `method_field`, `watch`, `array_extras`, `test_blocks`.

## 0.17.3 — 2026-12-14
- Web pages: indexing browser objects works (`e.raw.touches[0]`, node lists: "cannot index js" is gone); touch events fill `e.x` / `e.y` from the first finger; new example `examples/web/snake.html` (keyboard + swipe).

## 0.17.2 — 2026-12-14
- Web pages: built-in `prompt(text[, default])` (text or `none`), `confirm(text)`, `alert(text)`; errors in handlers assigned with `el.onclick := f` are reported like the others (red box, line number).
- Documentation for web pages: `docs/web-guide.md` / `web-guide.ru.md` (DOM, events, timers, canvas, storage, fetch, a table of JavaScript habits that do not apply, common mistakes) and `docs/llms.txt`, one plain-text file for AI assistants, served at `/llms.txt` on GitHub Pages. All HTML examples in the guides were run in a browser.

## 0.17.1 — 2026-12-13
- Web pages: `snake_case` names reach camelCase JS members (`ctx.fill_rect` = `ctx.fillRect`); typed arrays (`getImageData().data`) arrive as arrays; example `examples/web/canvas.html` (2D canvas, animation with `every`).

## 0.17.0 — 2026-12-13
**Prism in web pages** (JS engine; `web/prism.js`, one file, ~270 KB).
- `<script src="prism.js"></script>` + `<script type="text/prism">…</script>` run Prism in any browser. Several scripts run in order; `src="x.pr"` works over http(s). For `file://` (double click) pack the page into one file: `python3 prism-pack.py page.html`.
- Events are streams: `query("#b").on_click:: e -> …` subscribes and returns at once; `on_submit` (auto prevent-default), `on_input`, `on_keydown`… any `on_<event>`; `e.target`, `e.value`, `e.key`, `e.x`, `e.y`, `e.prevent()`.
- Globals: `query(sel)`, `query_all(sel)`, `create(tag, text?)`, `page` (title, url, body, alert), `every(ms)` / `after(ms)` event streams, `storage.get/set/remove`, `js` (the browser `window`: `js.Telegram.WebApp.ready()`, `js.console.log(x)`).
- Elements: fields `text`, `html`, `value`, `class`, `id`, `checked`, `hidden`, `style.<prop>`, `data.<key>`, `parent`, `children`; methods `query`, `query_all`, `append`, `remove`, `clear`, `attr`, `add_class` / `remove_class` / `toggle_class` / `has_class`, `show`, `hide`, `focus`. Set a field with `:=` (or `=` on a page element).
- `time.wait` and tasks work on a page without blocking it (the browser drives the scheduler). `print` goes to the console and to `<pre id="prism-out">` if present. Errors show in the console and in a red box at the bottom.
- Example: `examples/web/todo.html`.

## 0.16.2 — 2026-12-11
- Playground: live input. While the program waits for a line, background tasks (`time.wait`) keep running and print on time; the input row stays open, so you can type a line or press Ctrl+D at any moment. (Technique: each pass replays the program in virtual time with time-stamped input lines, so there is no `SharedArrayBuffer` requirement and it works on GitHub Pages.) Prepared input in the "Prepared input" field works as before.
## 0.16.1 — 2026-12-11
- Fix: in the C CLI, `request.line()` / `request.lines()` blocked the whole program while waiting for input, so background tasks (`time.wait`) froze until Ctrl+D. Now, while no input is available and other tasks are alive, they keep running (stdin is polled every 20 ms). Embedders can opt in with `prism_set_input_ready`.

## 0.16.0 — 2026-12-11
**Convenience and capabilities.** Both engines.
- Automatic `_`: right after `(` or `,` a lone operator or method gets the hole in front: `a.find(>2)` = `a.find(_ > 2)`, `a sel *2`, `a.map(.upper())`. Unary minus is not touched (`f(-1)` stays `-1`). `sel` / `wh` also work after an expression that ends a line and in chains.
- Objects as streams of pairs: `obj.items()` ([key, value] pairs), `.map_values(f)`, `.filter_values(f)`, `.to_obj()` (pairs back to an object).
- `max(f)` / `min(f)` pick the element with the largest/smallest `f(x)`; `sum(f)` / `avg(f)` aggregate `f(x)`. Behaviour change: `sum(pred)` used to ignore its argument; now `range(5).sum(_ > 2)` is `2`.
- A lambda with two or more parameters receives a pair/array spread: `obj.items().map((k, v) -> ...)`.
- `x.fixed(k)` — text with exactly `k` decimals; `.sort(desc)`, `.sort(f, desc)` (stable).
- Strings: `.min()`, `.max()`, `.count(f)`, `.sum()` (concatenation).
- `?` after an expression: if it is an error, the current function returns that error at once (`a = read(x)? + read(y)?`). Outside of any function it is an ordinary uncaught error.
- `system` object: `system.version`, `system.engine` ("c" / "js"), `system.os`, `system.sandbox`, `system.env(name)` (always `none` in the sandbox and in the browser).
- Not done, on purpose: stack traces. The call paths are many (interpreter, VM, JIT) and a uniform frame record would cost speed in all of them; the error line and the code excerpt stay as before.
- Tests: `auto_hole`, `new_builtins`, `try_op`; `jit_pipe` expectation updated for `sum(f)`.

## 0.15.0 — 2026-12-08
**Shorter code.** Both engines. Every long name keeps working.
- `req` for `request`; `sel` / `wh` for `select` / `where` (a word only between two expressions, so `sel` stays a usable name); `.rev()` and `.cnt()` for `.reverse()` and `.count()`.
- `request.word()` (= `request.line().trim()`), `request.int()` (= `request.line().to_int()`), and `request.word(n)` / `request.int(n)` reading `n` lines into an array.
- `crange(b)` = `range(1, b + 1)`, `crange(a, b)`, `crange(a, b, step)`: a closed range. It is rewritten to `range`, so the JIT and closed-form sums treat it exactly like `range`.
- Integers by meaning: `true`/`false` and whole floats are accepted where an int is expected (`list[4 / 2]`, `range(4 / 2)`, `list[a > b]`, slices, `take`, `skip`, `repeat`, `"ab" * k`). `list[2.5]` is still an error. This changes one old behaviour: `[1, 2][1.0]` was an error and is now `2`.
- Function headers: a parameter may carry a condition (`f n < 0 = -n`), and in `f <0 = _` the `_` is the argument instead of starting a lambda.
- Strings accept the stream methods over their characters: `"abc".map(f)`, `.any`, `.all`, `.find`, `.enumerate`, `.zip`, `.reduce`, `.unique`, ...; `.filter`, `.take_while` and `.skip_while` return a string, the others a list/stream. So `s sel _ + "-"` and `s wh is_digit(_)` work too.
- Tests: `string_streams`, `short_names`, `short_names_user`, `cond_headers`, `crange`, `coerce_int`.

## 0.14.0 — 2026-12-07
**Speed.** C engine only; behaviour does not change.
- **Faster variable lookup in the interpreter.** Every scope now keeps a small bitmap of the names it defines, so a lookup no longer scans the hundreds of built-in names for each variable. Measured against 0.13.0 on our loop benchmarks (interpreter, no JIT): 5–30% less time on loops that declare local variables (e.g. 0.49 s → 0.35 s, 0.15 s → 0.11 s, 0.58 s → 0.45 s); loops with no locals are unchanged.
- **Fewer allocations when assigning object fields**: the key is reused instead of being interned again on every assignment.
- **JIT: arrays of strings** (`--jit`). Loops over an array of ASCII strings now compile: `w = words[i % 4]` (a constant alias of a row), `len(w)`, `w[j]`, `words[i] == "kiwi"`, `w != "fig"`, with literals of any length. Anything unexpected (a non-ASCII string in the array, an index out of range, a changed array) still falls back to the interpreter for that iteration, as before. The string comparison runs in the portable executor (no machine code yet).
  Honest numbers (5 000 000 iterations, 0.13.0 → 0.14.0 with `--jit`; CPython 3 in brackets): `w = words[i%4]; t += len(w)` 0.40 s → 0.13 s (0.41 s); the loop `words[i%4] == "kiwi"` does **not** get faster with the JIT (the interpreter already does it in 0.13 s, the JIT 0.16 s), so the JIT is not a win on every string loop; use `--jit` where you measure a gain.
- Test `tests/parity/jit_strrows.pr` (string rows, comparisons, non-ASCII fallback, nested loops over rows).
- Still not compiled: `a += [x]` of arrays, string-keyed object access, building strings.

## 0.13.0 — 2026-12-06
**Tools for running, debugging and data.** Both engines unless marked *C engine*.
- **`--sandbox` (C engine).** Runs untrusted code: no files, no http, no server, no native or file modules, no JIT, no `::par` threads (the C API `prism_set_sandbox` is irreversible). Limits: `--time SEC` (default 5, exit code 124, message `TimeLimit`), `--max-output KB` (default 1024, exit 125, `OutputLimit`), `--mem MB` (default 64). Cannot be combined with `--files`, `--native`, `--http`, `--serve`. This is a language-level and resource-limit sandbox, not an OS container: for hostile code in production also use OS isolation.
- **Documentation from code.** `///` lines directly above a function or `type` become its documentation (a blank line detaches them). `doc(f)` returns the text (or none); `prismflow --doc file.pr` prints Markdown (*CLI: C engine*).
- **Debugging (C engine, `dbg` in both).** `dbg(x)` / `dbg(label, x)` prints to stderr and returns `x`. `--trace` prints every call of your functions and their results to stderr (`--trace-only f,g`, `--trace-all` adds lambdas). Fast paths (JIT, closed forms) are off while tracing so every call is visible.
- **`match` with conditions.** `is [a, b] when a > b -> ...`: the arm is taken only if the pattern matches and the condition is `true` (a non-bool condition is an error). Not compiled by the JIT (the function runs in the interpreter).
- **Concurrent async handlers (C engine).** `http.serve(port, handler)` and `http.listen(port)::handler` with an `async` handler (one that uses `await`/`time.wait`) now serve requests at the same time instead of one by one. Known limits: WebSocket events are still handled one at a time; each concurrent request keeps about 3 KB until the program ends (use `--mem`).
- **`bytes`.** An immutable byte sequence: `bytes("text")`, `bytes([1, 2])`, `bytes(n)`; indexing, slices (with step), `+`, `in`, `::`, `==`, `len`; methods `.hex() .base64() .str() .list() .copy() .find(sub) .uint(off, size[, "big"]) .int(...)`; `hex_decode`, `base64_decode`, `bytes_from_int(value, size[, "big"])`; `file.read_bytes(path)` and `file.write` of bytes (*files: C engine*). Native modules get `prism_bytes` / `prism_get_bytes` (header grew at the end; ABI stays 1).
- **`time` additions (UTC).** `time.now()`, `time.make(y, m, d[, h, mi, s])`, `time.date(ts)` (an object with `year month day hour minute second weekday yday unix text`), `time.format(ts[, fmt])` (`%Y %y %m %d %e %H %M %S %j %u %a %A %b %B %s %%`), `time.parse(text[, fmt])` (ISO by default). Invalid input is an `error` value.
- **JSON and CSV.** `json_str(x, indent)` pretty-prints (indent 0..8). `csv_parse(text[, sep])`, `csv_records(text[, sep])` (objects by the header row), `csv_str(rows[, sep])` (arrays or objects); RFC 4180 quoting; bad input is an `error` value.
- **`--profile` (C engine).** Prints per-function call counts and self/total time to stderr. It runs the generic interpreter (no JIT, no closed forms), so use it to find where the work is, not for absolute timings.
- JS engine: `xs[a...step]` slices now parse like the C engine.
- Not in this release: the JIT still compiles only numeric loops (string/object loops are not compiled yet).

## 0.12.0 — 2026-12-04
- **Native modules (C engine).** Write a module in C, C++ or Rust, build a shared library and load it with `from("name")`; its functions and constants are used like ordinary ones. Interface: a small stable C ABI, `include/prism_ext.h` (values are handles, numeric arrays are copied in bulk, errors become RuntimeError or error values; ABI version is checked). Off by default and not sandboxed: allow with `prismflow --native DIR` (C API `prism_set_native_dir`). `from("x")` loads `DIR/x.so` or `DIR/libx.so`, after `.pr` modules. Streams are passed as arrays; native calls are refused inside `::par`; a broken or foreign-ABI `.so` is an error message. Rust crate `prism-ext` (`prism_module!`, panics are caught). Examples in `examples/native/` (C, C++, Rust), tests in `tests/native/run.sh` (also clean under ASan/UBSan). The browser playground has no native modules.
- The installer replaces `prismflow` by copying next to it and renaming, so updating while a bot is running no longer fails with "Text file busy".
- Docs: the slice-with-step examples used a syntax the engines do not accept; they now show `xs[...-1]` and `xs[a...step]`.

## 0.11.4 — 2026-12-04
- Slices with a step: `xs[a..b..step]` for arrays and strings, negative steps go backwards, an omitted end is left empty: `xs[a...step]` (`xs[...-1]` reverses). Same rules as Python's `xs[a:b:step]` (checked against it on 400 random slices); a step of `0` or a non-int step is an error.
- `sort()` / `sort(key)` on strings: returns a new string with the characters sorted.
- http (`--http`): warnings printed by the Android dynamic linker in the `curl` output (`linker: ...`, seen where `/proc` is missing) are ignored and no longer treated as the response or as the error text.
- `--files` followed by a file now stops at once with an explanation (it expects a folder; the program file goes as a separate argument), instead of waiting silently for a program on stdin.

## 0.11.3 — 2026-12-03
- Fix: `http.request`/`http.post` with a body (`--http`) failed with "cannot create temp file" where `/tmp` does not exist (Termux). The temporary file for the body is now created in `$TMPDIR`, `$PREFIX/tmp`, `/tmp`, `$HOME` or the current folder (the first that works), with an exclusive 0600 file, and removed afterwards. The error message now says how to fix it.

## 0.11.2 — 2026-12-03
**Regular expressions** (both engines, one shared implementation of the algorithm; no external library).
- New string methods: `matches_re`, `contains_re`, `find_re`, `find_all_re`, `replace_re` (string template with `$1`, `${name}`, `$$`, or a function), `split_re`. A match is an object `[text:, start:, end:, groups:, named:]`; positions are character indices.
- Syntax: `.`, classes, `\d \w \s \D \W \S`, `^ $ \b \B`, groups `(...)` `(?:...)` `(?<name>...)`, `|`, `* + ? {n} {n,} {n,m}` with lazy variants, escapes, flags `(?i) (?m) (?s)` at the start. Not supported (clear error): backreferences, look-around, possessive repeats.
- A bad pattern, a bad replacement or a pattern that backtracks too long (step limit, no hanging) gives an `error` value that `.catch_error` can handle.
- Tests: parity `regex`, `regex_more`, `regex_fuzz`; the engine was also checked against Python's `re` on thousands of random patterns (same match positions and groups) and C against JS.
- JS engine: calling a method on an error value gives the same message as the C engine.

## 0.11.1 — 2026-12-02
**Error handling and fixes** (both engines unless noted).
- `.catch_error(h)`: on a function it returns a function that calls `h(e)` instead of failing (also when the function returns an `error`); `f:(args).catch_error(h)` calls at once; on an `error` value it calls `h`. Runtime errors, `RecursionError` included, no longer have to stop the program.
- Error values have fields: `.message`, `.kind` (`RuntimeError`/`SyntaxError`/`RecursionError`), `.line`.
- http: an error response (status ≥ 400) or a failed connection is an `error` that keeps `.status`, `.body`, `.headers`, `.url`, `.ok`; the body of a failed call is no longer lost.
- `fn` is an ordinary name now (`fn x = 1` declares a function called `fn`).
- `xs.concat(a, b, ...)`: a new array from several arrays; inner arrays are not flattened. `[...a, ...b]` merges objects (later keys win).
- Clearer messages: `next`/`stop` inside a function declared by name (explains that they work only in a `::` body or a stream stage, the line of the `next` is reported), `unexpected ":" / "=" / "->" / a value after expression` now say what the symbol is for, `.select`/`.where` written as methods.
- Installer: no longer fails where `/tmp` does not exist (Termux); it tries `$TMPDIR`, `$PREFIX/tmp`, `/tmp`, `~/.cache`, `~`.
- Tests: parity `catch_error`, `concat_spread`, `fn_name`, `fn_const`, `next_in_fn`, `next_top`, `next_in_lambda`, `colon_hint`, `select_method`; tutorial (EN/RU) has a "Catching errors" section.

## 0.11.0 — 2026-11-30
**Web server.** Prism programs can now receive requests, not only send them (C engine; the browser cannot listen on a port).
- `http.listen(port[, opts])` is a stream of requests (`http.listen(8080):: req` … `req.reply(...)`); `http.serve(port, handler_or_routes[, opts])` builds the reply from the handler's value. Off by default: CLI `--serve`, host API `prism_set_server(vm, 1)`; binds `127.0.0.1` unless `host` is given.
- Request object (`method`, `path`, `url`, `query`, `headers`, `cookies`, `body`, `form`, `ip`, `params`), reply helpers `http.text/html/json/redirect/status/file/static/cookie`, `http.url_encode/url_decode`, routing (`GET /users/:id`, `*rest`, `A|B`, `ANY`; 404/405 with `Allow`) via `http.serve` routes, `req.route(...)` and `req.dispatch(...)`.
- WebSocket: `req.accept()`, `message`/`close` events, `send`, `close`, `http.broadcast`, `http.clients`; pings, idle timeout, masked-frame/UTF-8/size checks.
- Robust by design: sequential handlers, slow clients never block others (non-blocking poll loop), an error in a handler gives `500` and the server keeps running, flat memory per request, header/body limits, chunked bodies, request-smuggling checks, `..` rejected for files, CRLF injection checks, `Expect: 100-continue`, CORS option.
- The pure helpers (`http.text/html/json/redirect/status/cookie/url_encode/url_decode`, `route`, `dispatch`) also exist in the JS engine (parity test `http_helpers`); `http.listen`/`http.serve` there return an `error` that says to use the C engine.
- Not included: built-in HTTPS/TLS (use a reverse proxy such as Caddy or nginx), keep-alive, multipart uploads, several listeners, parallel handlers.
- String escapes, both engines: `\r`, `\0`, `\xNN`, `\uXXXX` (with surrogate pairs) and `\u{X…}` (before, a backslash before these letters stayed in the string). A malformed `\x`/`\u` is a syntax error. Test `string_escapes`.
- Tutorial (EN/RU): the reference now lists every string, array, object and number method with its optional arguments (`split()` without an argument splits on whitespace, `join()`, `pad_left(n[, c])`, `sort()`, `count()` …), the escape sequences of strings are described, and the built-in function table is complete.
- Tests: `python3 tests/server/test_server.py ./prism` (routes, static files, cookies, chunked, limits, 60 parallel clients, WebSocket incl. random garbage); examples in `examples/server/`; tutorial section "Web server".

## 0.10.0 — 2026-11-29
A large update since 0.9.0: JIT compiler, prismcheck, richer language and error messages. Everything below is new relative to 0.9.0.
- Install: `curl -fsSL https://polka-we.github.io/prismflow-lang/install.sh | sh` (prebuilt binaries for Linux x86_64/aarch64, build from source elsewhere, incl. Termux); `make install [PREFIX=…]` / `make uninstall`; the release workflow now builds and tests both Linux architectures and attaches `prismflow-linux-*` / `prismcheck-linux-*`.
- JIT (C engine), more loops compile and run faster: inner loops with a runtime or negative step (`i in a to b step k`); arrays produced by `map`/`to_list` are compacted to typed arrays on entry; array parameters and statement calls (`swap(x, i, j)`) inside inlined functions; `ord(s[i])` in character loops; the undo log is now heap-allocated (128K entries) so long iterations no longer deopt on log overflow. x64 and ARM64 backends updated (ARM64 verified on an emulator only).
  Examples (interpreter → JIT): knapsack 623 → 36 ms, bubble sort 571 → 17 ms, array-function loop 436 → 31 ms, sieve 205 → 43 ms.
- JIT fuzz (`tests/jit/fuzz.sh`) ignores the best-effort caret line of error context; new `tests/jit/genarr.py` fuzzes array code.
- C core: `upper()` / `lower()` / `capitalize()` now follow full Unicode case rules, identical to the JS engine (tables generated by `tools/gen_case.js`, checked against every code point up to U+1FFFF): `"straße".upper()` is `STRASSE`, final sigma in `lower()`, Latin/Greek/Cyrillic/Armenian/fullwidth letters. Previously only ASCII and Cyrillic.
- Error context, both engines: a runtime or syntax error now shows the source line and, when the position is known, a caret under it:
  `RuntimeError (line 3): undefined variable "foo"` / `3 | print(1 + foo(x))` / `  |           ^`. The caret is known for names, operators,
  calls, member and index accesses and for errors raised by built-ins called directly; long lines are cut to a window around the caret.
  The first line of the message is unchanged. Errors inside modules and string interpolations show the message only.
- `x.f()` now works when `x` is a function value: `inc = _ + 1`, `a func = func(10)`, `inc.a()` = `a(inc)` (functions follow the same rule as every other type).
- New string methods in both engines: `count(sub)`, `last_index_of(sub)`, `split_once(sep)`, `is_digit()`, `is_alpha()` (ASCII), `capitalize()`, `center(n, c)`, `strip_prefix(p)`, `strip_suffix(s)`.
- Default parameter values and named arguments, both engines: `f(a, b: 2) = a + b`, `f(2)`, `f(b: 3, 4)`, `f(b: 3, a: 4)`, `f(...obj)` (object → named, array → positional), also for type constructors. prismcheck knows parameter names.
- Removed the leftover old syntax: `fn name(x) …`, `fn(x) …` and the `@i` parameter notation are now syntax errors in both engines (use headers `name x = …`, `x -> …` and holes `_`).
- `;` separates statements on one line (same as a line break): `is c -> a += 1; b += 1` runs `b += 1` always.
- User-defined operators, both engines: `a <+> b = …` (infix) and `~ a = …` (prefix) headers with patterns/clauses, precedence by the first
  character, operators written between spaces, and compound `x @= y` (= `x := x @ y`). Operators are ordinary functions underneath
  (JIT-compatible). Postfix operators too: `a ! = fac(a)`, used as `5 !`. prismcheck reports undeclared operators.
- JIT: after a deoptimisation the loop re-enters machine code after the single interpreted iteration (up to 32 times per loop)
  instead of finishing the whole loop in the interpreter.
- **prismcheck** — a standalone static checker for application developers (`make prismcheck`, `prismcheck file.pr`, `--json`,
  `--no-warn`, `-e code`, `-` for stdin; exit code 1 on errors). It never runs the program. Reports syntax errors (line and column),
  undefined variables with "Did you mean", use before declaration, redeclared constants, `:=` on a constant, calling a non-function,
  too many arguments to a user function, `=` on a field, unreachable code and unused local variables. Also available as
  `prism_check()` in `prism.h`. The interpreter's run path is untouched.
- `asin(x)` and `acos(x)` added to both engines (`atan` / `atan2` already existed).
- Optional loop JIT for the C core (off by default): `--jit 0|1|2`, `--no-jit`, `PRISM_JIT`, `prism_set_jit()`.
  Compiles innermost numeric `range` loops (>= 32 iterations) to a slot IR (mode 1) or native x86-64 / AArch64 code (mode 2),
  with per-iteration rollback, deoptimisation to the interpreter and blacklisting. Debug: `PRISM_JITDEBUG`, `PRISM_JITMIN`.
  AArch64 output is checked with llvm-mc and an emulator (`tests/jit/`), not yet on hardware.
- JIT: calls to ordinary (non-recursive) functions inside hot loops are inlined, including `is`/`return` bodies and
  reads of outer variables and arrays; `abs`, `min`, `max` are compiled too. 
- JIT: `random()` is compiled (same xorshift sequence as the interpreter, so `PRISM_SEED` runs are identical with and without JIT).
- JIT: arrays of compact arrays (`a[i][j]`, matrices built as `[[0.0] * n] * n`) and `int()` / `float()` are compiled.
- JIT: `arr::x` loops over number/bool arrays and `s.chars()` loops are compiled; `match` (value and statement form, single-char string patterns) and `sqrt` / `floor` / `ceil` / `round` / `div` / `len` are compiled.
- JIT: pure recursive functions (`fib`, `tak`, `gcd`, …) are compiled as a whole (own stack frame per call, native `call`/`bl`). Arguments and result must be numbers/booleans; any overflow, `div` by 0 or recursion deeper than the JIT stack budget (`PRISM_JITSTACK`, KB, default 256) redoes the whole call in the interpreter. fib(35): 2.0 s → 0.07 s. Note: `/` on integers is not integer-typed, use `div(a, b)` in compiled recursion.
- JIT: `sin`, `cos`, `tan`, `atan`, `atan2`, `exp`, `log` (also `log(x, base)`), `log2`, `log10` are compiled as direct libm calls from machine code (results are bit-identical to the interpreter). A loop with such calls keeps its values on the stack or in callee-saved registers, so it gains ~3x rather than ~10x.
- JIT: pipelines over `range(...)` or number arrays — `.map(f)` / `.filter(f)` chains (up to 4 stages) ending in `.sum()`, `.count()`, `.avg()`, `.min()`, `.max()`, or driving a `::` loop — are compiled into one fused loop, with no intermediate streams or arrays. `range(1_000_000).map(_ * 2).filter(_ % 3 == 0).sum()`: 42 ms → 4 ms. Semantics are unchanged: empty input gives `none` for `avg`/`min`/`max`, `0` for `sum`; integer overflow, errors and mixed int/float values fall back to the interpreter. Note: mode 1 (portable IR runner) is not faster than the interpreter on short pipelines; the gain is in mode 2.
- JIT: whole nested loops — an outer loop containing inner `range(a[, b[, literal step]])` loops (up to 3 levels) is compiled as one kernel; per-iteration rollback covers the whole nest. 200x200x200 float loop: ~10x faster in mode 2.
- JIT: object fields in hot loops (`p.x += p.vx * 0.5`, `p.n += 1`, `p.hist[i % 8] += 1`) work like variables. A missing field, a field changing its type or two names for the same object fall back to the interpreter. Arrays of objects (`pts::p -> p.x`) are not compiled yet.
- JIT: ASCII strings are readable in loops: `s[i]`, `len(s)`, `ord(s[i])`, `s[i] == t[j]`, `match` on a character. Non-ASCII strings, negative or out-of-range indexes fall back to the interpreter. An empty `none` branch (`else -> none`) no longer blocks compilation. 200K-character scan: 23 ms → 0.5 ms.
- Strings: `s[i]` and `len(s)` on ASCII strings are O(1) (they used to count characters from the start on every call, so a loop over a long string was quadratic); `s.chars()` and single-character indexing share one static table of 128 one-character strings instead of allocating.
- Fix: `request.line()`, `request.lines()`, `request.words()` and `request.ints()` silently split input lines longer than 64 KB into several pieces. Lines of any length are now read whole (new test `long_input`).
- Fix: `a[i] += x` on an array element that overflows into a big integer could store garbage (the escape check looked at the operand instead of the result). `[0] * n` for big `n` is filled by doubling `memcpy`; `len(range(a, b) where p[_])` is counted by the JIT.
- Performance (interpreter and JIT alike): `.unique()` uses a hash set (50,000 numbers: 4.7 s -> 6 ms); the string intern table grows with the program (100,000 distinct object keys: 1.2 s -> 40 ms, 200,000: 8 s -> 100 ms); objects with numeric-looking keys no longer shift/rehash on every insert (100,000 random keys used to exhaust memory, now 40 ms; key order is unchanged and fixed up lazily when listing); `.sort(key)` computes each key once instead of twice per comparison (200,000 records: 434 ms -> 34 ms) and sorts integer keys without generic comparison.
- JIT: `arr += x` (append) on number/bool arrays is compiled, including growth: when the buffer is full the kernel rolls back the iteration, the driver doubles the capacity and re-enters at the same iteration. Not compiled inside pipelines, inlined functions, or on the array being iterated; two names for one array fall back. Empty arrays (`[]`) now start as compact arrays. ARM64 checked on the emulator (2670 generated kernels).
- JIT: grids work — arrays of ASCII strings (`g[y][x] == "."`, lines from `request.lines()`) are readable in compiled loops, and loops over literal arrays of integers or short integer rows (`[[1, 0], [-1, 0], [0, 1], [0, -1]]::d -> … d[0] … d[1]`) are unrolled, with `next`/`stop` working inside. A non-ASCII row, or a row replaced by something else, falls back to the interpreter. Growing an array with `+=` no longer gives up when one iteration appends several times. BFS on a 300x300 grid with a queue: 238 ms → 9 ms.
- Closed forms instead of brute force (both engines, same results; off with `--no-closed` or `PRISM_CLOSED=0`):
  - `range(...).map(...).filter(...).sum()` / `.count()` and loops `range(...)::i -> s += E` (also under `is cond -> … else -> none`, several variables at once) are computed without visiting the elements when `E` and the maps are polynomials of degree ≤ 3 and the conditions are comparisons, `(…) % m == r`, joined by `and` / `or` / `not`. 3·10⁹ elements: 11 s → 0.2 s.
  - Linear recurrences in a loop (`x := (a*x + b) % m`, Fibonacci-style pairs, with temporaries) run in O(log n) by matrix powers.
  - Two nested loops with independent bounds (`range(a)::i -> range(b)::j -> …`) with periodic/interval conditions on `i` and `j`.
  - Pure recursive functions with two or more self-calls (`fib`, grid paths, `tak`, …) and integer arguments are memoized automatically; the cache turns itself off when there are almost no repeats. Not applied to functions that read outer variables, print, or call anything but `abs/min/max/div/gcd/int`.
  - Whenever a result would not fit an int64, or the shape is not recognised, the ordinary evaluation runs, so results never differ. Verified by fuzzing (formula vs plain evaluation, several thousand random programs).
- JIT: functions that contain loops (with `stop`, `next`, early `return`) can now be inlined into a compiled loop; e.g. Collatz lengths for 1..100000 through a helper function: 2.3 s → 0.11 s.
- Closed forms: triangular double loops (`range(n)::i -> range(i)::j -> s += i * j`, inner bounds linear in `i`, conditions on `i`) are computed by formula.
- Fixed (regression of the previous update): the closed form for two nested loops was wrongly applied when the inner range depended on the outer variable (`range(i + 1, n + 1)`), giving a wrong sum for large ranges. Fuzzers now generate dependent bounds.
- Fixed: a crash in `filter`/`count` predicates when intermediate values were big numbers (the cached call environment was released with the iteration scope).
- CLI: `--mem MB` raises the memory limit (default 256).
- Compact arrays: `[false] * n`, `[0] * n`, `[0.0] * n` and `.to_list()` of numbers are stored as bytes / int64 / double
  (up to 16x less memory, sieve of 5M is ~3x faster). Transparent: a different value type converts the array to the usual form.
- Faster `/`, `%`, `==`, `!=` on floats, `and` / `or`, and float assignments in loops.

## 0.9.0 — first public release
- Two engines with identical behaviour: C99 core (`c/`) and JavaScript (`web/`, powers the playground).
- Language: streams and `::`, `is`/`match`, `where`/`select`, UFCS, `_` holes, exact decimals, big integers,
  objects `[k: v]`, `type`, errors as values, `file`/`http`/JSON modules.
- `next` / `stop` in loops, early `return` inside `is` branches, multi-assignment, string `.remove(i)`.
- Methods can be passed as functions: `.map(split)`.
- Standard library written in Prismflow itself (`c/lib/prelude.pr`), shadowable by user code.
- "Did you mean …?" hints for unknown names.
- Bilingual (EN/RU) playground and tutorial.
