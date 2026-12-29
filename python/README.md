# Using Prismflow from Python

`import` a `.pr` file as if it were a Python module. The code runs in the C engine (with JIT), inside your Python process.

```
// calc.pr
add a b = a + b
squares n = range(n).map(_ * _).list()
```

```python
import prismflow          # enables the import hook
import calc               # calc.pr, searched in sys.path

calc.add(2, 3)            # 5
calc.squares(4)           # [0, 1, 4, 9]

from calc import *        # also: from calc import add
```

## Install

A C compiler is needed (Termux: `pkg install python clang`).

```sh
python3 python/install.py
```

Without installing: put `python/` on `PYTHONPATH`; `libprism.so` is built on the first import.

## Values

| Python | Prismflow |
|---|---|
| `None`, `bool`, `int` (any size), `float` | `none`, bool, int, float |
| `str`, `bytes` | string, bytes |
| `decimal.Decimal` | decimal (`0.1d`) |
| `list`, `tuple`, `range` | array |
| `dict` with `str` keys | object |

Streams come back as lists. Arguments and results are **copied**: changes made inside Prismflow are not visible in the Python object.

## Functions

Functions go both ways.

```
// tools.pr
apply f x = f(x)
adder n = x -> x + n
area(w, h: 1) = w * h
```

```python
import tools
tools.apply(lambda v: v * 2, 21)     # 42: Prism calls Python
add5 = tools.adder(5)                # a Prism function, callable from Python
add5(1)                              # 6
tools.area(3, h=4)                   # named arguments
```

- A Python function runs on the thread that made the call and may call back into Prism.
- An exception in it becomes a Prism error (`.on_error` can catch it). Uncaught, it arrives as `PrismError` with the original in `__cause__`; `KeyboardInterrupt` and `SystemExit` come back as themselves.
- Python functions cannot be called inside `::par`. From a callback of an `async` function (with `await` / `time.wait`) you cannot call back into the same module.
- A callback must not wait for another thread that calls Prismflow: that call waits for the current one.

## Permissions

Everything outside the program is off by default.

```python
m = prismflow.load("app.pr", files="data", http=True, server=True, native="ext", memory_mb=512)
prismflow.allow(http=True)     # the same options for later `import`s
```

`http` uses Python's `urllib`. `server` enables `http.listen` / `http.serve`; the call blocks while the server runs. Native modules are not sandboxed.

## Behaviour

- Errors (including returned `error(...)` values) raise `prismflow.PrismError` with the message and `.line`.
- As in Prismflow itself, extra positional arguments are ignored and missing ones are `none`.
- `putln` writes to `sys.stdout`; `request.line()` reads from `sys.stdin`.
- Each `.pr` file is one VM; its variables live as long as the module does.
- Calls from several Python threads are executed one at a time.
- Ctrl-C stops waiting, but Prism code already running continues in the background until it ends.
- One call costs some tens of microseconds, so prefer fewer, larger calls.
