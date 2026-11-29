import random, sys
r = random.Random(int(sys.argv[1]))
names = ["a", "b", "c"]
print("m1 = %d\nk = %d" % (r.randint(2, 5000), r.randint(-9, 9)))
for nm in names: print("%s := %d" % (nm, r.randint(-1000, 1000)))
def aff(vs, depth=0):
    k = r.random()
    if depth > 2 or k < 0.35: return r.choice(vs + [str(r.randint(-9, 9)), "k", "m1"])
    if k < 0.6: return "(%s + %s)" % (aff(vs, depth+1), aff(vs, depth+1))
    if k < 0.75: return "(%s - %s)" % (aff(vs, depth+1), aff(vs, depth+1))
    return "(%d * %s)" % (r.randint(-5, 5), aff(vs, depth+1))
for _ in range(5):
    n = r.choice([64, 100, 1000, 5000, 100000, 1000003])
    M = r.choice([0, 0, 1000000007, 998244353, 97, 2**40+15])
    tgt = r.sample(names, r.randint(1, 3))
    print("range(%d)::i ->" % n)
    if r.random() < 0.4: print("    t := %s" % aff(names)); vs = names + ["t"]
    else: vs = names
    for v in tgt:
        e = aff(vs)
        if M: e = "(%s) %% %d" % (e, M)
        print("    %s := %s" % (v, e))
    print("    is false -> none\n    else -> none" if False else "")
print("print(a, b, c)")
