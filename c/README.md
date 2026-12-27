# Prismflow C core

`make` → `prism` / `prismflow` binaries. `tests/run.sh` runs the full suite. Public API: `include/prism.h`.
Sources live in `src/parts/*.c`; `tools/amalgamate.sh` produces the single-file `src/prism.c`.

## JIT (on by default on x86-64 and ARM64)

Hot numeric loops and functions are compiled to machine code by default on x86-64 and ARM64; `--no-jit` / `PRISM_JIT=0` disables it. `--jit-why` prints which loops were compiled and why others were not.
Mode 1 runs a portable IR, mode 2 emits native x86-64 / AArch64. Unsupported code falls back to the interpreter.
Sources: `src/parts/d6_jit.c` (compiler/IR/runtime), `d7_jitx64.c`, `d8_jitarm64.c`. Tests: `tests/jit/fuzz.sh`
(random programs, interpreter vs JIT) and `tests/jit/a64_check.sh` (needs `llvm-mc`; emulates generated AArch64).
Env: `PRISM_JITMIN` (min trips, default 32), `PRISM_JITDEBUG=1`, `PRISM_JITDUMP`.

`make prismcheck` builds a standalone static checker (`prismcheck file.pr`, `--json`, `-e code`): syntax errors with line/column, undefined or late-declared names, constant reassignment, wrong calls, unused variables. Nothing is executed. C API: `prism_check()` in `prism.h`.
