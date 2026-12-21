#!/bin/bash
# Случайные программы: интерпретатор и JIT (режимы 1 и 2) должны давать одинаковый вывод.
# Использование: bash tests/jit/fuzz.sh [от] [до] [рек] [конвейеры] [вложенные] [строки]   (из каталога c/)
P=${PRISM:-./prism}; D=$(dirname "$0"); bad=0; T=$(mktemp)
for s in $(seq ${1:-1} ${2:-300}); do
  python3 "$D/gen.py" $s > "$T.pr" || continue
  export PRISM_SEED=$s   # random() должен давать ту же последовательность и с JIT
  o0=$(PRISM_JIT=0 timeout 10 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')
  for m in 1 2; do
    o=$(PRISM_JIT=$m timeout 10 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')
    [ "$o0" == "$o" ] || { bad=$((bad+1)); cp "$T.pr" "bad_${s}_jit$m.pr"; echo "MISMATCH seed $s mode $m"; }
  done
done
for sd in 1 2 3; do r0=$(PRISM_SEED=$sd PRISM_JIT=0 $P "$D/rng.pr"); for m in 1 2; do [ "$r0" == "$(PRISM_SEED=$sd PRISM_JITMIN=1 PRISM_JIT=$m $P "$D/rng.pr")" ] || { bad=$((bad+1)); echo "MISMATCH rng seed $sd mode $m"; }; done; done
for s in $(seq 1 ${3:-60}); do   # рекурсивные функции целиком
  python3 "$D/genrec.py" $s > "$T.pr"; o0=$(PRISM_JIT=0 timeout 20 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')
  for m in 1 2; do [ "$o0" == "$(PRISM_JIT=$m timeout 20 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')" ] || { bad=$((bad+1)); cp "$T.pr" "bad_rec${s}_jit$m.pr"; echo "MISMATCH rec seed $s mode $m"; }; done
done
for s in $(seq 1 ${7:-150}); do   # рекурсия с 1..5 параметрами, хвостовые и нехвостовые вызовы
  python3 "$D/genrec2.py" $s > "$T.pr"; o0=$(PRISM_JIT=0 PRISM_CLOSED=0 timeout 20 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')
  for m in 1 2; do [ "$o0" == "$(PRISM_JIT=$m PRISM_CLOSED=0 timeout 20 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')" ] || { bad=$((bad+1)); cp "$T.pr" "bad_rec2_${s}_jit$m.pr"; echo "MISMATCH rec2 seed $s mode $m"; }; done
done
for s in $(seq 1 ${4:-150}); do   # конвейеры
  python3 "$D/genpipe.py" $s > "$T.pr"; o0=$(PRISM_JIT=0 timeout 20 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')
  for m in 1 2; do [ "$o0" == "$(PRISM_JIT=$m timeout 20 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')" ] || { bad=$((bad+1)); cp "$T.pr" "bad_pipe${s}_jit$m.pr"; echo "MISMATCH pipe seed $s mode $m"; }; done
done
for s in $(seq 1 ${5:-150}); do   # вложенные циклы
  python3 "$D/genloop.py" $s > "$T.pr"; o0=$(PRISM_JIT=0 timeout 20 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')
  for m in 1 2; do [ "$o0" == "$(PRISM_JIT=$m timeout 20 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')" ] || { bad=$((bad+1)); cp "$T.pr" "bad_nest${s}_jit$m.pr"; echo "MISMATCH nest seed $s mode $m"; }; done
done
for s in $(seq 1 ${6:-150}); do   # строки: s[i], ord, сравнение символов
  python3 "$D/genstr.py" $s > "$T.pr"; o0=$(PRISM_JIT=0 timeout 20 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')
  for m in 1 2; do [ "$o0" == "$(PRISM_JITMIN=1 PRISM_JIT=$m timeout 20 $P "$T.pr" 2>&1 | grep -v '^ *| *\^$')" ] || { bad=$((bad+1)); cp "$T.pr" "bad_str${s}_jit$m.pr"; echo "MISMATCH str seed $s mode $m"; }; done
done
rm -f "$T" "$T.pr"; echo "jit fuzz: $bad mismatches"; [ $bad -eq 0 ]
