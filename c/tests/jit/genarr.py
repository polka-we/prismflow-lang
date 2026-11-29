#!/usr/bin/env python3
# Случайные программы про массивы-параметры, переменные/отрицательные шаги, компактизацию (map/to_list) — сверка режимов JIT.
import random, sys
r = random.Random(int(sys.argv[1]))
def e(vars_, d=0):
    ch = r.random()
    if d > 2 or ch < 0.3: return r.choice(vars_ + [str(r.randint(0, 9))])
    if ch < 0.6: return "(%s %s %s)" % (e(vars_, d+1), r.choice("+-*"), e(vars_, d+1))
    if ch < 0.75: return "(%s %% %d)" % (e(vars_, d+1), r.randint(2, 11))
    return "%s[%s %% %d]" % (r.choice(["a", "b"]), e(vars_, d+1), N)
N = r.randint(40, 90)
out = []
out.append("swp x i j =\n    tmp = x[i]\n    x[i] := x[j]\n    x[j] := tmp")
out.append("put x i v =\n    x[i] := v")
out.append("get x i = x[i]")
out.append("inc x i =\n    x[i] += 1")
out.append("a := range(%d).map(i -> (i * %d + %d) %% %d).to_list()" % (N, r.randint(1, 50), r.randint(0, 9), r.randint(5, 97)))
out.append("b := range(%d).map(i -> (i * %d) %% %d).to_list()" % (N, r.randint(1, 30), r.randint(3, 50)))
out.append("t := 0")
for blk in range(r.randint(2, 4)):
    kind = r.choice(["rng", "step", "neg", "flat"])
    v = ["k", "t"]
    ind = "    "
    if kind == "rng":
        out.append("range(%d):: k" % r.randint(40, 200))
    elif kind == "step":
        out.append("range(%d):: k" % r.randint(40, 120))
        out.append(ind + "range(%s, %d, %s):: j" % (r.choice(["0", "k % 5"]), N, r.choice(["2", "k % 4 + 1", "3"])))
        ind += "    "; v = ["k", "j", "t"]
    elif kind == "neg":
        out.append("range(%d):: k" % r.randint(40, 120))
        out.append(ind + "range(%d, %s, %s):: j" % (N - 1, r.choice(["0", "k % 7"]), r.choice(["-1", "-2", "-3"])))
        ind += "    "; v = ["k", "j", "t"]
    else:
        out.append("range(%d):: k" % r.randint(40, 200))
    for _ in range(r.randint(1, 4)):
        c = r.random()
        arr = r.choice(["a", "b"])
        if c < 0.25: out.append(ind + "swp(%s, %s %% %d, %s %% %d)" % (arr, e(v), N, e(v), N))
        elif c < 0.45: out.append(ind + "put(%s, %s %% %d, %s)" % (arr, e(v), N, e(v)))
        elif c < 0.6: out.append(ind + "inc(%s, %s %% %d)" % (arr, e(v), N))
        elif c < 0.85: out.append(ind + "t += get(%s, %s %% %d)" % (arr, e(v), N))
        else: out.append(ind + "%s[%s %% %d] := %s" % (arr, e(v), N, e(v)))
out.append("print(t, a.sum(), b.sum(), a[0], b[%d])" % (N - 1))
print("\n".join(out))
