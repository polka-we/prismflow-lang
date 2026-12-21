#!/bin/bash
# Проверка генератора ARM64 на любой машине (нужен llvm-mc): код дизассемблируется llvm-mc и исполняется
# эмулятором на Python; итог сравнивается с эталонным исполнителем. Использование: bash tests/jit/a64_check.sh [от] [до]
P=${PRISM:-./prism}; D=$(dirname "$0"); W=$(mktemp -d)
for s in $(seq ${1:-1} ${2:-100}); do mkdir -p $W/$s; python3 "$D/gen.py" $s > $W/p.pr
  PRISM_JIT=1 PRISM_JITMIN=1 PRISM_JITA64=$W/$s timeout 10 $P $W/p.pr >/dev/null 2>&1; done
for s in $(seq 1 ${3:-30}); do mkdir -p $W/r$s; python3 "$D/genrec.py" $s > $W/p.pr   # рекурсивные функции целиком
  PRISM_JIT=2 PRISM_JITA64=$W/r$s timeout 20 $P $W/p.pr >/dev/null 2>&1; done
for s in $(seq 1 ${7:-60}); do mkdir -p $W/q$s; python3 "$D/genrec2.py" $s > $W/p.pr   # рекурсия с 1..5 параметрами, хвостовые вызовы
  PRISM_JIT=2 PRISM_CLOSED=0 PRISM_JITA64=$W/q$s timeout 20 $P $W/p.pr >/dev/null 2>&1; done
for s in $(seq 1 ${4:-60}); do mkdir -p $W/p$s; python3 "$D/genpipe.py" $s > $W/p.pr   # конвейеры
  PRISM_JIT=1 PRISM_JITMIN=1 PRISM_JITA64=$W/p$s timeout 20 $P $W/p.pr >/dev/null 2>&1; done
for s in $(seq 1 ${5:-60}); do mkdir -p $W/n$s; python3 "$D/genloop.py" $s > $W/n.pr   # вложенные циклы
  PRISM_JIT=1 PRISM_JITA64=$W/n$s timeout 60 $P $W/n.pr >/dev/null 2>&1; done
for s in $(seq 1 ${6:-60}); do mkdir -p $W/s$s; python3 "$D/genstr.py" $s > $W/n.pr   # строки
  PRISM_JIT=1 PRISM_JITMIN=1 PRISM_JITA64=$W/s$s timeout 20 $P $W/n.pr >/dev/null 2>&1; done
python3 "$D/a64emu.py" $W/*/k*.bin $W/*/f*.bin | tail -5; rm -rf $W
