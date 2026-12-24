import random, sys
r = random.Random(int(sys.argv[1]))
def lin(): return r.choice(["_", "_", "_ + %d" % r.randint(-9, 9), "%d * _ + %d" % (r.randint(-5, 5), r.randint(-9, 9)), "_ * _ - %d" % r.randint(0, 9), "_ * _ * _ - 2 * _", "(_ + %d) * (_ - %d)" % (r.randint(-3,3), r.randint(-3,3)), "-_ + n"])
def lin1(): return r.choice(["_", "_ + %d" % r.randint(-9, 9), "%d * _ + %d" % (r.randint(-5, 5), r.randint(-9, 9)), "-_", "n - _"])
def atom():
    k = r.random()
    if k < 0.45: m = r.randint(1, 12); return "%s %% %d %s %d" % (r.choice(["_", lin1(), "_ * _", "(_ + %d) * 3" % r.randint(0,5), "(_ %% %d) * (_ %% %d)" % (r.randint(1,7), r.randint(1,7))]), m, r.choice(["==", "!=", "<", ">=", "=="]), r.randint(0, m))
    if k < 0.9: return "%s %s %s" % (lin1(), r.choice(["<", "<=", ">", ">=", "==", "!="]), r.choice([str(r.randint(-50, 2500)), "n // 2" if False else "m1", "k"]))
    return r.choice(["true", "false"])
def pred(d=0):
    k = r.random()
    if d > 2 or k < 0.4: return atom()
    if k < 0.6: return "(%s) and (%s)" % (pred(d+1), pred(d+1))
    if k < 0.8: return "(%s) or (%s)" % (pred(d+1), pred(d+1))
    return "not (%s)" % pred(d+1)
print("n = %d\nm1 = %d\nk = %d" % (r.randint(100, 5000), r.randint(0, 3000), r.randint(-9, 9)))
for _ in range(25):
    lo = r.choice([0, 0, 1, -r.randint(1, 500), r.randint(0, 300)]); hi = r.choice(["n", "n + 1000", "m1 + 80", str(r.randint(-100, 4000))])
    st = r.choice([1, 1, 1, 2, 3, 5, 7, 12])
    src = "range(%d, %s, %d)" % (lo, hi, st)
    ch = src
    for _ in range(r.randint(0, 3)):
        ch += r.choice([".map(%s)" % lin(), ".keep(%s)" % pred(), ".keep(%s)" % pred()])
    t = r.choice([0, 1, 2])
    print("putln(%s)" % (ch + ".sum()" if t == 0 else "#" + ch if t == 1 else "#" + ch + ".keep(%s)" % pred()))
