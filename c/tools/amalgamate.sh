#!/bin/sh
# Собирает src/prism.c из src/parts/*.c (порядок: a b c d e f).
cd "$(dirname "$0")/.." || exit 1
out=src/prism.c
: > "$out"
for f in a_core a2_big a3_dec a4_case a5_regex a6_doc b_lex c_parse d_interp d6_jit d7_jitx64 d8_jitarm64 d3_vm d2_sched d4_io d4b_bytes d5_prelude e4_native e_builtins e3_server e2_closed f_gc f_api f_embed g_check; do
  echo "/* ===== $f ===== */" >> "$out"
  cat "src/parts/$f.c" >> "$out"
done
echo "собрано $out"
