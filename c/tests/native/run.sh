#!/bin/bash
# Native modules: builds the C / C++ / Rust example modules and runs the .pr tests against them.
# Usage: bash tests/native/run.sh [path/to/prism]      (Rust part is skipped if cargo is missing)
cd "$(dirname "$0")/../.." || exit 1
PRISM=${1:-./prism}
[ -x "$PRISM" ] || { echo "no $PRISM"; exit 1; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok()  { pass=$((pass+1)); }
bad() { fail=$((fail+1)); echo "FAIL: $1"; }
cc  -shared -fPIC -O2 -Iinclude examples/native/c/cdemo.c -o "$T/cdemo.so" || { echo "C build failed"; exit 1; }
c++ -shared -fPIC -O2 -std=c++11 -Iinclude examples/native/cpp/cppdemo.cpp -o "$T/cppdemo.so" || { echo "C++ build failed"; exit 1; }
HAVE_RUST=0
if command -v cargo >/dev/null 2>&1; then
  ( cd examples/native/rust/rustdemo && CARGO_TARGET_DIR="$T/target" cargo build --release --offline -q 2>&1 ) && cp "$T/target/release/librustdemo.so" "$T/" && HAVE_RUST=1
fi
for t in c_basic cpp_basic rust_basic; do
  [ $t = rust_basic ] && [ $HAVE_RUST = 0 ] && { echo "skip rust (no cargo)"; continue; }
  out=$("$PRISM" --native "$T" tests/native/$t.pr 2>/dev/null)
  if [ "$out" == "$(cat tests/native/$t.expected)" ]; then ok; else bad $t; diff <(echo "$out") tests/native/$t.expected | head -5; fi
  out2=$(PRISM_JIT=2 "$PRISM" --native "$T" tests/native/$t.pr 2>/dev/null)
  if [ "$out2" == "$out" ]; then ok; else bad "$t (JIT=2)"; fi
done
# off by default: without --native the module is not found
out=$("$PRISM" tests/native/off.pr 2>&1 | head -1)
case "$out" in *'module "cdemo" not found'*) ok ;; *) bad "off by default: $out" ;; esac
# a broken library gives an error, not a crash
echo garbage > "$T/junk.so"; echo 'from("junk")' > "$T/j.pr"
out=$("$PRISM" --native "$T" "$T/j.pr" 2>&1 | head -1)
case "$out" in *'native module "junk": cannot load'*) ok ;; *) bad "junk: $out" ;; esac
# a path in the module name cannot escape the folder
echo 'from("../x")' > "$T/p.pr"; out=$("$PRISM" --native "$T" "$T/p.pr" 2>&1 | head -1)
case "$out" in *'not found'*) ok ;; *) bad "path: $out" ;; esac
echo "native: $pass passed, $fail failed"
[ $fail = 0 ]
