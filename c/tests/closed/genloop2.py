import random, sys
sys.argv = [sys.argv[0], sys.argv[1]]
exec(open(__file__.replace("genloop2.py", "genclosed.py")).read().split('print("n = ')[0])
print("n = %d\nm1 = %d\nk = %d" % (r.randint(100, 5000), r.randint(0, 3000), r.randint(-9, 9)))
names = ["a", "b", "c", "d"]
for nm in names: print("%s := %d" % (nm, r.randint(-5, 5)))
for _ in range(6):
    lo = r.choice([0, 0, 1, -r.randint(1, 500)]); hi = r.choice(["n", "n + 1000", "m1 + 80", str(r.randint(-100, 4000))]); st = r.choice([1, 1, 2, 3, 5])
    print("range(%d, %s, %d)::i ->" % (lo, hi, st))
    for _ in range(r.randint(1, 3)):
        v = r.choice(names); op = r.choice(["+=", "-="]); e = lin().replace("_", "i")
        if r.random() < 0.5:
            print("    is %s ->\n        %s %s %s\n    else -> none" % (pred().replace("_", "i"), v, op, e))
        else:
            print("    %s %s %s" % (v, op, e))
print("print(a, b, c, d)")
