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

## Behaviour

- Errors (including returned `error(...)` values) raise `prismflow.PrismError` with the message and `.line`.
- Arguments are positional only. As in Prismflow itself, extra arguments are ignored and missing ones are `none`.
- `putln` writes to `sys.stdout`; `request.line()` reads from `sys.stdin`.
- `file.*` is off. `prismflow.load("x.pr", files="data", memory_mb=512)` allows one folder and changes the memory limit (default 256 MB). `http.*`, the server and native modules are not available.
- Each `.pr` file is one VM; its variables live as long as the module does.
- Calls from several Python threads are executed one at a time.
- Functions cannot be passed or returned yet (neither direction).
- One call costs some tens of microseconds, so prefer fewer, larger calls.
