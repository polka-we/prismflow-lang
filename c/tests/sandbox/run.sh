#!/bin/bash
# --sandbox: файлы/сеть/сервер выключены, лимиты времени, вывода и памяти. Запуск: bash tests/sandbox/run.sh [./prism]
P=${1:-./prism}; T=$(mktemp -d); bad=0; n=0
chk() { n=$((n+1)); if [ "$2" != "$3" ]; then echo "FAIL $1: expected [$3] got [$2]"; bad=$((bad+1)); fi; }
printf 'print("hi")\nprint(file.read("x"))\nprint(http.get("http://x"))\n' > $T/a.pr
chk disabled "$($P --sandbox $T/a.pr 2>&1 | tr '\n' '|')" 'hi|error("file access is disabled")|error("http is disabled")|'
printf 'x := 0\nrange(1, 900000000)::i -> x += i %% 7\nprint(x)\n' > $T/b.pr
$P --sandbox --time 1 $T/b.pr >/dev/null 2>$T/err; chk time_rc "$?" 124; chk time_msg "$(head -c 9 $T/err)" TimeLimit
printf 'range(1, 1000000)::i -> print("line", i)\n' > $T/c.pr
$P --sandbox --max-output 1 $T/c.pr >$T/out 2>$T/err; chk out_rc "$?" 125; chk out_size "$(wc -c < $T/out | tr -d ' ')" 1024
printf 'a := []\nrange(1, 100000000)::i -> a += [i]\nprint(len(a))\n' > $T/d.pr
chk mem "$($P --sandbox $T/d.pr 2>&1 | head -1)" 'out of memory (limit 64 MB)'
$P --sandbox --files . $T/a.pr >/dev/null 2>&1; chk conflict_files "$?" 2
$P --sandbox --http $T/a.pr >/dev/null 2>&1; chk conflict_http "$?" 2
$P --sandbox --native . $T/a.pr >/dev/null 2>&1; chk conflict_native "$?" 2
printf 'print(1 + 1)\n' > $T/e.pr; chk ok "$($P --sandbox $T/e.pr)" 2
printf 'f n = f(n + 1)\nprint(f(0))\n' > $T/g.pr; chk recursion "$($P --sandbox $T/g.pr 2>&1 | head -1)" 'RecursionError: maximum recursion depth exceeded'
rm -rf $T
[ $bad = 0 ] && echo "sandbox tests: $n ok" || { echo "sandbox tests: $bad of $n failed"; exit 1; }
