#!/usr/bin/env python3
"""Случайные рекурсивные функции с 1..5 параметрами (int/float) и хвостовыми/нехвостовыми вызовами: genrec2.py SEED > prog.pr"""
import random, sys
r = random.Random(int(sys.argv[1]))
k = r.randint(1, 5)
types = ["I"] + [r.choice(["I", "F"]) for _ in range(k - 1)]
names = ["n", "a", "b", "c", "d"][:k]
R = r.choice(["I", "F"])
def lit(t): return str(r.randint(1, 9)) if t == "I" else "%d.%d" % (r.randint(0, 5), r.randint(1, 9))
def ex(t, d):
    vs = [names[i] for i in range(k) if types[i] == t]
    if d <= 0 or r.random() < 0.3:
        return r.choice(vs) if vs and r.random() < 0.7 else lit(t)
    if t == "I":
        op = r.choice(["+", "-", "*", "mod", "div", "min", "max"])
        a, b = ex("I", d - 1), ex("I", d - 1)
        if op == "mod": return "((%s) %% %d)" % (a, r.randint(2, 9))
        if op == "div": return "div(%s, %d)" % (a, r.randint(1, 5))
        if op in ("min", "max"): return "%s(%s, %s)" % (op, a, b)
        return "((%s) %s (%s))" % (a, op, b)
    op = r.choice(["+", "-", "*", "min", "max"])
    a, b = ex("F", d - 1), ex("F", d - 1)
    if op in ("min", "max"): return "%s(%s, %s)" % (op, a, b)
    return "((%s) %s (%s))" % (a, op, b)
def arg(i):
    t = types[i]
    if i == 0: return "n - 1"
    e = ex(t, 2)
    # держим значения в узде: int по модулю, float — сжатие
    return "(%s) %% 1000003" % e if t == "I" else "min(max(%s, -1000.0), 1000.0) * 0.5" % e
def call(): return "g(%s)" % ", ".join(arg(i) for i in range(k))
def wrap(e, t): return "(%s) %% 1000003" % e if t == "I" else "min(max(%s, -100000.0), 100000.0)" % e
cond = r.choice(["n % 3 == 0", "n % 2 == 0", "n % 5 == 1"])
base = wrap(ex(R, 2), R)
lines = ["g %s =" % " ".join(names)]
lines.append("    is n <= 0 -> %s" % base)
lines.append("    is %s -> %s" % (cond, call()))                                  # хвостовой самовызов
if r.random() < 0.6: lines.append("    is n %% 7 == 3 -> %s" % wrap("%s + %s" % (call(), ex(R, 1)), R))   # нехвостовой
lines.append("    else -> %s" % call())
print("\n".join(lines))
def a0(t): return lit(t)
for _ in range(4):
    print("putln(g(%s))" % ", ".join([str(r.randint(0, 60))] + [a0(types[i]) for i in range(1, k)]))
