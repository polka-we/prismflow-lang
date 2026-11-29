import random, sys
r = random.Random(int(sys.argv[1]))
print("n = %d\nm1 = %d\nk = %d" % (r.randint(50, 400), r.randint(10, 300), r.randint(-9, 9)))
for nm in ["a", "b"]: print("%s := %d" % (nm, r.randint(-5, 5)))
def poly():
    return r.choice(["i * j", "i + j", "i * j - 2 * i + 1", "3 * j - i", "i * i + j", "i * j * 2 + k", "j", "i", "1", "i * i * j", "(i - 1) * (j + 2)"])
def atom():
    k = r.random()
    if k < 0.5:
        m = r.randint(1, 9); lhs = r.choice(["i * j", "i + j", "i", "j", "i * i + j * j", "(i + 1) * (j + 2)", "i % 3 + j % 4", "(i % 4) * j"])
        return "%s %% %d %s %d" % (lhs, m, r.choice(["==", "!=", "<", ">="]), r.randint(0, m))
    if k < 0.9: return "%s %s %d" % (r.choice(["i", "j", "2 * i - 3", "j + 4", "-j"]), r.choice(["<", "<=", ">", ">=", "=="]), r.randint(-20, 350))
    return r.choice(["true", "false"])
def pred(d=0):
    k = r.random()
    if d > 1 or k < 0.45: return atom()
    if k < 0.65: return "(%s) and (%s)" % (pred(d+1), pred(d+1))
    if k < 0.8: return "(%s) or (%s)" % (pred(d+1), pred(d+1))
    return "not (%s)" % pred(d+1)
for _ in range(6):
    lo1 = r.choice([0, 1, -r.randint(1, 30)]); hi1 = r.choice(["n", "n + 7", str(r.randint(60, 300))]); s1 = r.choice([1, 1, 2, 3])
    lo2 = r.choice([0, 1, -r.randint(1, 30)]); hi2 = r.choice(["m1 + 100", "n", str(r.randint(60, 300))]); s2 = r.choice([1, 1, 2, 5])
    print("range(%d, %s, %d)::i ->\n    range(%d, %s, %d)::j ->" % (lo1, hi1, s1, lo2, hi2, s2))
    for _ in range(r.randint(1, 2)):
        v = r.choice(["a", "b"]); op = r.choice(["+=", "-="])
        if r.random() < 0.6: print("        is %s ->\n            %s %s %s\n        else -> none" % (pred(), v, op, poly()))
        else: print("        %s %s %s" % (v, op, poly()))
print("print(a, b)")
