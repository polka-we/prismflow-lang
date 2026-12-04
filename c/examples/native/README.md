# Native modules for Prismflow

A module is a shared library with one exported function, `prism_module_init`, that registers functions and constants.
The interface is `include/prism_ext.h` (C ABI version 1). See the tutorial, section "Native modules".

| Folder | Language | Build |
|---|---|---|
| `c/cdemo.c` | C | `cc -shared -fPIC -O2 -I../../../include cdemo.c -o cdemo.so` |
| `cpp/cppdemo.cpp` | C++ | `c++ -shared -fPIC -O2 -std=c++11 -I../../../include cppdemo.cpp -o cppdemo.so` |
| `rust/rustdemo` | Rust (crate `prism-ext`) | `cargo build --release` → `target/release/librustdemo.so` |

Run: put the `.so` into a folder and `prismflow --native FOLDER program.pr`, where the program does `m = from("cdemo")`.
Tests: `bash tests/native/run.sh` builds all three and checks them.

Native code is not sandboxed: load only libraries you trust.
