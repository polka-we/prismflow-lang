# Prismflow

**A small, readable scripting language built around streams — no `if`, no `while`, no `for`.**

[Playground](https://polka-we.github.io/prismflow-lang/) · [Tutorial](docs/tutorial.md) · [Русская версия](README.ru.md)

```
users = [[name: "Anna", age: 20], [name: "Boris", age: 15], [name: "Vera", age: 31]]
users.keep(.age > 17).map(.name) :: putln      // Anna, Vera
```

Open the **[online playground](https://polka-we.github.io/prismflow-lang/)** — it runs entirely in your browser
(a single `docs/index.html`, no server) and ships with ~30 examples in English and Russian.

## What makes it different

- **No control-flow statements.** Branching is the `is` expression, repetition is `::` ("for each item of this stream").
  `next`, `stop` and early `return` exist, so real algorithms (BFS, Dijkstra, sieves) stay short.
- **Streams everywhere.** `range(1, 10).map(f).keep(g)::putln` — lazy, composable, with infinite streams.
- **Short pipelines.** `_` holes and UFCS (`x.f(a)` = `f(x, a)`) read left to right.
  Methods can be passed as functions: `.map(split)`.
- **Exact numbers.** Big integers, and exact decimals with `0.1d + 0.2d == 0.3d`.
- **Errors are values.** `10 / 0 ?? "fallback"`, no exceptions to forget.
- **`=` constant, `:=` mutable.** Dynamic typing, indentation blocks, `[k: v]` objects.
- **Two engines, one behaviour.** A C99 core (embeddable, runs on Android/Termux) and a JavaScript engine
  (the playground), checked against each other by 800+ shared tests.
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
primes = range(100001).keep(i -> sieve[i]).list()
putln(#primes)      // 9592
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

## From Python

```python
import prismflow          # enables the import hook
import calc               # loads calc.pr
calc.add(2, 3)
```

Install with `python3 python/install.py` (needs a C compiler). Details: [python/README.md](python/README.md).

## Embedding in C

```c
#include "prism.h"
#include <stdio.h>

static void out(const char *t, size_t n, void *u) { fwrite(t, 1, n, stdout); }

int main(void) {
    PrismVM *vm = prism_new();
    prism_set_output(vm, out, NULL);
    PrismResult r = prism_run(vm, "range(5).map(_ * 2)::putln");
    (void)r;                       /* see include/prism.h for PrismResult */
    prism_free(vm);
    return 0;
}
```

Compile: `cc demo.c c/src/prism.c -Ic/include -lm -lpthread`. File and HTTP access are disabled unless the host enables
them (see [SECURITY.md](SECURITY.md)).

## Performance

The interpreter alone runs at a speed between Lua and CPython. On x86-64 and ARM64 the C core also compiles hot
numeric loops and functions to machine code (JIT, on by default), which on such code is typically several times faster.
Algorithmic choices still matter more than micro-tuning — see the sieve example in the tutorial.

```sh
prism --jit 0 prog.pr        # 0 = off, 1 = portable, 2 = native code (default on x86-64 and ARM64)
PRISM_JIT=0 prism prog.pr    # same via environment; --no-jit also turns it off
```

The JIT handles loops over a `range` with numbers, booleans and compact arrays, and recursive functions over numbers.
A rarely taken branch with strings or a value of another type does not stop a loop from being compiled: those iterations
run in the interpreter. `prism --jit-why prog.pr` prints which loops were compiled and why others were not.
`prism --jit-dump out prog.pr` saves the machine code; view it with `objdump -D -b binary -m aarch64 out/FILE.bin`
(on x86-64: `-m i386:x86-64`).
Anything else runs in the interpreter; when a value does not fit (another type, overflow into a big integer) execution
falls back to the interpreter. The JIT is off in `--sandbox`. Embedders: `prism_set_jit(vm, mode)`.

## Native modules (C, C++, Rust)

Libraries written in C, C++ or Rust load with `from("name")` through a small stable C ABI (`c/include/prism_ext.h`):

```sh
prismflow --native libs program.pr    # from("mylib") loads libs/mylib.so; off by default, not sandboxed
```

C engine only. Examples for all three languages (including a Rust crate) are in `c/examples/native/`; see the tutorial section "Native modules".

## Sandbox, debugging, profiling

```
prismflow --sandbox --time 2 untrusted.pr    // no files/network/server, limits on time, output and memory
prismflow --trace program.pr                  // every call and return to stderr (--trace-only f,g)
prismflow --profile program.pr                // calls and time per function
prismflow --doc program.pr                    // Markdown from /// comments
```
See the tutorial section "Running safely, debugging, data formats".

## Repository layout

| Path | Contents |
|---|---|
| `c/` | C99 core, CLI, tests, Android bits |
| `web/` | JavaScript engine and playground sources |
| `docs/` | Built playground (`index.html`, served by GitHub Pages) and tutorials |
| `examples/` | Sample programs |

Status: 0.21, the syntax may still change before 1.0. License: [MIT](LICENSE). See [CONTRIBUTING.md](CONTRIBUTING.md).
