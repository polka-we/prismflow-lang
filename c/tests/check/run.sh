#!/bin/sh
# prismcheck: (1) ни одна рабочая программа не даёт ошибок; (2) заведомо плохие дают ожидаемые сообщения
cd "$(dirname "$0")/../.." || exit 1
bad=0
for f in tests/*/*.pr examples/*.pr; do
  case $f in tests/check/*) continue;; esac
  if ! ./prismcheck --no-warn -q "$f" >/dev/null 2>&1; then
    if timeout 10 ./prism "$f" </dev/null >/dev/null 2>&1; then echo "FALSE POSITIVE: $f"; bad=$((bad+1)); fi
  fi
done
out=$(./prismcheck tests/check/bad1.pr)
for m in 'undefined variable "z"' 'Did you mean: "print"' 'used before its declaration' 'already declared as a constant' 'cannot be reassigned' 'not a function' 'unreachable code' 'never used'; do
  echo "$out" | grep -q "$m" || { echo "MISSING: $m"; bad=$((bad+1)); }
done
[ "$(./prismcheck -q -e 'x = 1
print(x)'; echo $?)" = 0 ] || { echo "clean program flagged"; bad=$((bad+1)); }
./prismcheck -q -e 'x = (' >/dev/null; [ $? = 1 ] || { echo "syntax error not detected"; bad=$((bad+1)); }
echo "prismcheck tests: bad=$bad"; [ $bad = 0 ]
