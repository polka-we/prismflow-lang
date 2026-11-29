import random, sys
r = random.Random(int(sys.argv[1]))
print("n = %d\nk = %d" % (r.randint(70, 600), r.randint(-9, 9)))
for nm in ["a", "b"]: print("%s := %d" % (nm, r.randint(-5, 5)))
def poly(): return r.choice(["i * j", "i + j", "i * j - 2 * i + 1", "3 * j - i", "i * i + j", "j * j", "j", "i", "1", "i * j * j", "(i - 1) * (j + 2)", "j * j * j - k"])
def bound(): return r.choice(["i", "i + 1", "i + 3", "2 * i", "2 * i + 5", "n", "n - i", "n + i", "i - 4", "0", "3", "k + i", "n div 2" if False else "n"])
def cond():
    k = r.random()
    if k < 0.4: return "i %% %d %s %d" % (r.randint(1, 9), r.choice(["==", "!=", "<"]), r.randint(0, 5))
    if k < 0.8: return "i %s %d" % (r.choice(["<", "<=", ">", ">="]), r.randint(-5, 500))
    return "(i %% %d == 0) or (i > %d)" % (r.randint(2, 7), r.randint(0, 300))
for _ in range(5):
    lo = r.choice([0, 1, -r.randint(1, 20)]); hi = r.choice(["n", "n + 7", str(r.randint(70, 300))]); st = r.choice([1, 1, 2, 3])
    inner = ("range(%s)" % bound()) if r.random() < 0.4 else ("range(%s, %s)" % (bound(), bound()))
    print("range(%d, %s, %d)::i ->\n    %s::j ->" % (lo, hi, st, inner))
    for _ in range(r.randint(1, 2)):
        v = r.choice(["a", "b"]); op = r.choice(["+=", "-="])
        if r.random() < 0.5: print("        is %s ->\n            %s %s %s\n        else -> none" % (cond(), v, op, poly()))
        else: print("        %s %s %s" % (v, op, poly()))
print("print(a, b)")
