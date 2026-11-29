#!/usr/bin/env python3
"""Генератор случайных рекурсивных функций для сверки режимов JIT: genrec.py SEED > prog.pr"""
import random, sys
r = random.Random(int(sys.argv[1]))
flt = r.random() < 0.3
def lit(): return "%d.%d" % (r.randint(0, 5), r.randint(1, 9)) if flt else str(r.randint(1, 9))
def ex(d, vs, rec):
    if d <= 0 or r.random() < 0.25:
        c = r.random()
        if c < 0.5 and vs: return r.choice(vs)
        if c < 0.7 and rec: return rec.pop() if rec else lit()
        return lit()
    op = r.choice(["+", "-", "*", "+", "-", "min", "max", "abs", "mod", "div"] if not flt else ["+", "-", "*", "min", "max", "abs", "/"])
    a = ex(d - 1, vs, rec)
    if op in ("min", "max"): return "%s(%s, %s)" % (op, a, ex(d - 1, vs, rec))
    if op == "abs": return "abs(%s)" % a
    if op == "mod": return "(%s) %% %d" % (a, r.randint(2, 9))
    if op == "div": return "div(%s, %d)" % (a, r.randint(1, 7))
    if op == "/": return "(%s) / %s" % (a, "%d.5" % r.randint(1, 4))
    return "(%s) %s (%s)" % (a, op, ex(d - 1, vs, rec))
def wrap(e): return "(%s) %% 1000003" % e if (not flt and r.random() < 0.8) else e
nrec = r.choice([1, 1, 2, 2, 3])
rec = []
for i in range(nrec):
    step = r.choice(["n - 1", "n - 1", "n - 2"]) if i else "n - 1"
    arg = wrap(ex(2, ["x", "n"], None))
    if flt: arg = "(%s) * 0.5" % arg
    rec.append("f(%s, %s)" % (step, arg))
base = ex(2, ["x", "n"], None)
body = ex(3, ["x", "n"], list(rec))
for q in rec:
    if q not in body: body = "(%s) + %s" % (body, q)
body = wrap(body)
K = "K = %s\n" % lit() if r.random() < 0.3 else ""
if K: body = "(%s) + K" % body
print(K + "f n x = n match\n    is <= 0 -> %s\n    is == 1 -> %s\n    else -> %s" % (base, ex(2, ["x"], None), body))
for _ in range(3):
    print("print(f(%d, %s))" % (r.randint(0, 11), lit()))
