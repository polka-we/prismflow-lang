#!/bin/bash
# --doc / --trace / --trace-only / --profile. Запуск: bash tests/cli/run.sh [./prism]
P=${1:-./prism}; D=$(dirname "$0"); bad=0; n=0
chk() { n=$((n+1)); if [ "$2" != "$3" ]; then echo "FAIL $1"; bad=$((bad+1)); fi; }
chk doc "$($P --doc $D/doc.pr)" "$(cat $D/doc_cli.expected)"
chk trace "$($P --trace $D/trace.pr 2>&1 >/dev/null | grep -v dbg)" "$(cat $D/trace.expected)"
chk trace_only "$($P --trace-only sq $D/trace.pr 2>&1 >/dev/null | grep -v dbg)" "$(cat $D/trace_only.expected)"
chk dbg "$($P $D/trace.pr 2>&1 | head -1)" '[dbg line 5] v: 3'
chk stdout_clean "$($P --trace $D/trace.pr 2>/dev/null)" '3 9'
chk profile "$($P --profile $D/trace.pr 2>&1 >/dev/null | grep -c 'fib\|sq')" 2
[ $bad = 0 ] && echo "cli tests: $n ok" || { echo "cli tests: $bad of $n failed"; exit 1; }
