# Prismflow

**A small, readable scripting language built around streams — no `if`, no `while`, no `for`.**

[Playground](https://polka-we.github.io/prismflow-lang/) · [Tutorial](docs/tutorial.md) · [Русская версия](README.ru.md)

```
users = [[name: "Anna", age: 20], [name: "Boris", age: 15], [name: "Vera", age: 31]]
users where .age > 17 select .name :: print      // Anna, Vera
```

Open the **[online playground](https://polka-we.github.io/prismflow-lang/)** — it runs entirely in your browser
(a single `docs/index.html`, no server) and ships with ~30 examples in English and Russian.

## What makes it different

- **No control-flow statements.** Branching is the `is` expression, repetition is `::` ("for each item of this stream").
  `next`, `stop` and early `return` exist, so real algorithms (BFS, Dijkstra, sieves) stay short.
- **Streams everywhere.** `range(1, 10).map(f).filter(g)::print` — lazy, composable, with infinite streams.
- **Words as pipeline.** `where`, `select`, `_` holes and UFCS (`x.f(a)` = `f(x, a)`) read like a sentence.
  Methods can be passed as functions: `.map(split)`.
- **Exact numbers.** Big integers, and exact decimals with `0.1d + 0.2d == 0.3d`.
- **Errors are values.** `10 / 0 ?? "fallback"`, no exceptions to forget.
- **`=` constant, `:=` mutable.** Dynamic typing, indentation blocks, `[k: v]` objects.
- **Two engines, one behaviour.** A C99 core (embeddable, runs on Android/Termux) and a JavaScript engine
  (the playground), checked against each other by 700+ shared tests.
- Helpful errors: "did you mean …?" for typos.

## Examples

```
// Sieve, then O(1)-ish lookups instead of trial division
sieve := [true] * 100001
sieve[0] := false
sieve[1] := false
range(2, 100001):: i
    is sieve[i] and i * i <= 100000 ->
        range(i * i, 100001, i):: j
            sieve[j] := false
primes = range(100001).filter(i -> sieve[i]).to_list()
print(len(primes))      // 9592
```

More in [`examples/`](examples): FizzBuzz, BFS, Dijkstra, word count, Josephus, types and methods, errors and decimals.

## Install

One command (Termux, Linux, macOS; on Termux/macOS it builds from source and needs a C compiler: `pkg install clang make`):

```
curl -fsSL https://polka-we.github.io/prismflow-lang/install.sh | sh
prismflow program.pr
```

It installs `prismflow` (the interpreter) and `prismcheck` (the static checker). Linux x86_64 and aarch64 get a prebuilt binary
from the latest release; everything else is built locally. Uninstall: delete both files from the install directory
(the script prints it). Or build by hand with `make -C c install PREFIX=~/.local`.

## In web pages

Prismflow works as the script language of an HTML page, in place of JavaScript:

```html
<button id="b">Click</button>
<p id="out"></p>
<script src="https://polka-we.github.io/prismflow-lang/web/prism.js"></script>
<script type="text/prism">
n := 0
query("#b").on_click::
    n += 1
    query("#out").text := `clicked {n}`
</script>
```

Guide with the DOM, events, canvas, timers, storage and the list of JavaScript habits that do not apply: [docs/web-guide.md](docs/web-guide.md) ([Русский](docs/web-guide.ru.md)). For AI assistants there is one plain-text file: [llms.txt](https://polka-we.github.io/prismflow-lang/llms.txt). Examples: [`examples/web/`](examples/web).

## Web server

Prism can also receive requests (C engine): HTTP routes, static files, cookies, WebSocket.

```
http.serve(8080, [
    ["GET /", req -> "Hello from Prism"],
    ["GET /users/:id", req -> http.json([id: req.params.id])]
])
```

Run it with `prismflow --serve server.pr`. See the tutorial section "Web server" and [`examples/server/`](examples/server). There is no built-in HTTPS; put Caddy or nginx in front for a public site.

## Run from source

```sh
cd c && make                 # builds ./prism (also copied to ./prismflow)
./prism ../examples/fizzbuzz.pr
bash tests/run.sh            # 700+ tests
```

Needs only a C99 compiler and pthreads. A JS version: `node web/run.js file.pr`
(run `sh web/mk_engine.sh` once).

## Embedding in C

```c
#include "prism.h"
#include <stdio.h>

static void out(const char *t, size_t n, void *u) { fwrite(t, 1, n, stdout); }

int main(void) {
    PrismVM *vm = prism_new();
    prism_set_output(vm, out, NULL);
    PrismResult r = prism_run(vm, "range(5).map(_ * 2)::print");
    (void)r;                       /* see include/prism.h for PrismResult */
    prism_free(vm);
    return 0;
}
```

Compile: `cc demo.c c/src/prism.c -Ic/include -lm -lpthread`. File and HTTP access are disabled unless the host enables
them (see [SECURITY.md](SECURITY.md)).

## Performance

By default an interpreter: expect speed somewhere between Lua without JIT and CPython. Algorithmic choices matter
more than micro-tuning — see the sieve example in the tutorial.

**Optional loop JIT (off by default).** The C core can compile hot, innermost numeric `range` loops to machine code
(x86-64 and AArch64) with a safe fallback to the interpreter:

```sh
prism --jit 2 prog.pr        # 0 = off (default), 1 = fast loop IR (portable), 2 = native code
PRISM_JIT=2 prism prog.pr    # same via environment; --no-jit forces it off
```

Typical gains on numeric loops are 5–15x (a 10M-iteration sum: 0.30 s → 0.02 s). Only simple loops over a `range` with
numbers/booleans/compact arrays (and calls to small non-recursive functions, `abs`, `min`, `max`, `random`, `int`, `float`, 2-D arrays like `a[i][j]`) qualify; anything else (strings, calls, objects, a type change) rolls back the iteration
and runs in the interpreter, and a loop that deopts repeatedly is blacklisted.
Pure recursive functions over numbers (e.g. `fib`) are compiled as a whole: `fib(35)` takes 0.07 s instead of 2 s. Deep recursion, overflow to big integers or non-numeric arguments simply fall back to the interpreter. Embedders: `prism_set_jit(vm, mode)`.
The AArch64 backend is verified by an encoder test and emulator, not yet on real hardware — please report problems.

## Native modules (C, C++, Rust)

Libraries written in C, C++ or Rust load with `from("name")` through a small stable C ABI (`c/include/prism_ext.h`):

```sh
prismflow --native libs program.pr    # from("mylib") loads libs/mylib.so; off by default, not sandboxed
```

C engine only. Examples for all three languages (including a Rust crate) are in `c/examples/native/`; see the tutorial section "Native modules".

## Sandbox, debugging, profiling

```
prismflow --sandbox --time 2 untrusted.pr    # no files/network/server, limits on time, output and memory
prismflow --trace program.pr                  # every call and return to stderr (--trace-only f,g)
prismflow --profile program.pr                # calls and time per function
prismflow --doc program.pr                    # Markdown from /// comments
```
See the tutorial section "Running safely, debugging, data formats".

### Short forms
`req` = `request`, `sel`/`wh` = `select`/`where`, `.rev()`/`.cnt()`, `request.word()`/`request.int()`, `crange(n)` = `range(1, n + 1)`, `f n < 0 = ...`; whole floats and `bool` work as indexes (`list[4 / 2]`). Long names keep working. See "Short forms" in the tutorial.

## Repository layout

| Path | Contents |
|---|---|
| `c/` | C99 core, CLI, tests, Android bits |
| `web/` | JavaScript engine and playground sources |
| `docs/` | Built playground (`index.html`, served by GitHub Pages) and tutorials |
| `examples/` | Sample programs |

Status: 0.10, the syntax may still change before 1.0. License: [MIT](LICENSE). See [CONTRIBUTING.md](CONTRIBUTING.md).
