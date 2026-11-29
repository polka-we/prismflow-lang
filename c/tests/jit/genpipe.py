#!/usr/bin/env python3
# Случайные конвейеры: источник → 1..4 стадии map/filter → терминал или цикл. Сравнение интерпретатор/JIT.
import random, sys
r = random.Random(int(sys.argv[1]))
def num(fl, d=0):
    ch = r.random()
    if d > 2 or ch < 0.3: return "_"
    if ch < 0.45: return str(r.randint(1, 9)) if not fl else "%.2f" % r.uniform(0.1, 5)
    op = r.choice(["+", "-", "*"] + (["%"] if not fl else []))
    if r.random() < 0.1: return "abs(%s)" % num(fl, d + 1)
    if fl and r.random() < 0.1: return "sqrt(abs(%s))" % num(fl, d + 1)
    if fl and r.random() < 0.08: return "sin(%s)" % num(fl, d + 1)
    return "(%s %s %s)" % (num(fl, d + 1), op, ("_" if r.random() < .3 else (str(r.randint(2, 9)) if not fl else "%.1f" % r.uniform(0.5, 3))))
def cond(fl):
    return "%s %s %s" % (num(fl), r.choice(["<", ">", "==", "!=", "<=", ">="]), (str(r.randint(0, 300)) if not fl else "%.1f" % r.uniform(0, 300)))
def withu(e, mk):
    for _ in range(20):
        if "_" in e: return e
        e = mk()
    return "_"
def stage(fl):
    if r.random() < 0.5: return ".map(%s)" % withu(num(fl), lambda: num(fl))
    c = withu(cond(fl), lambda: cond(fl))
    if not fl and r.random() < 0.3: c = "_ %% %d == %d" % (r.randint(2, 7), r.randint(0, 1))
    return ".filter(%s)" % c
out = []
for k in range(8):
    fl = r.random() < 0.4
    n = r.choice([31, 32, 33, 64, 100, 250])
    if r.random() < 0.65: src = "range(%d)" % n if not fl else "range(%d).map(_ * 0.7)" % n
    else:
        out.append("arr%d := range(%d).map(%s).to_list()" % (k, n, "_ * 1.3" if fl else "_ * 3 - 20"))
        src = "arr%d" % k
    chain = src + "".join(stage(fl) for _ in range(r.randint(1, 4)))
    if r.random() < 0.7:
        out.append("print(%s.%s)" % (chain, r.choice(["sum()", "count()", "avg()", "min()", "max()"])))
    else:
        out.append("s%d := %s" % (k, "0.0" if fl else "0"))
        out.append("%s::v -> s%d += v" % (chain, k))
        out.append("print(s%d)" % k)
print("\n".join(out))
