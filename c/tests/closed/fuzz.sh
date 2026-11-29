#!/bin/bash
# fuzz: замкнутые формулы против обычного прохода. Использование: bash tests/closed/fuzz.sh [от] [до]
P=${PRISM:-./prism}; D=$(dirname "$0"); bad=0; app=0; crash=0
for s in $(seq ${1:-1} ${2:-200}); do
  python3 "$D/${GEN:-genclosed.py}" $s > /tmp/cf.pr
  PRISM_CLOSEDDEBUG=1 PRISM_CLOSED=1 $P /tmp/cf.pr > /tmp/cfa.txt 2>&1; ra=$?
  PRISM_CLOSED=0 $P /tmp/cf.pr > /tmp/cfb.txt 2>&1; rb=$?
  app=$((app+$(grep -c '^\[closed\]' /tmp/cfa.txt)))
  grep -v '^\[\(closed\|memo\)\]' /tmp/cfa.txt > /tmp/cfa2.txt
  if [ $rb -ge 128 ]; then crash=$((crash+1)); echo "baseline crash seed $s"; continue; fi
  cmp -s /tmp/cfa2.txt /tmp/cfb.txt && [ $ra = $rb ] || { bad=$((bad+1)); echo "BAD seed $s"; }
done
echo "bad=$bad baseline_crashes=$crash applied=$app"
