#!/usr/bin/env python3
# Случайные циклы по строкам: s[i], ord(s[i]), сравнения символов, len(s), match по символу, chars(); для сравнения режимов 0/1/2.
import random, sys
R = random.Random(int(sys.argv[1]))
alpha = R.choice(["ab", "abc", "abcdefgh", "aAbB 09_", "xyz\n"])
def lit(): return '"' + R.choice(list(alpha.replace("\n", "a"))) + '"'
def rs(n): return "".join(R.choice(alpha) for _ in range(n)).replace("\n", " ")
out = []
n1, n2 = R.randrange(1, 300), R.randrange(1, 300)
out.append('s := "%s"' % rs(n1))
out.append('t := "%s"' % rs(n2))
if R.random() < 0.15: out.append('u := "%sé%s"' % (rs(5), rs(5)))
else: out.append('u := "%s"' % rs(R.randrange(1, 50)))
out += ["a := 0", "b := 0", "c := 0"]
def idx(v):
    e = idx0(v)
    return "(%s) %% len(%s)" % (e, v) if R.random() < 0.97 else e
def idx0(v): return R.choice(["i", "i + 1", "i - 1", "len(%s) - 1 - i" % v, "(i * 3) %% len(%s)" % v, "i % 7"])
def cond(i):
    k = R.random()
    if k < 0.3: return "s[%s] == %s" % (idx("s"), lit())
    if k < 0.5: return "s[%s] == t[%s]" % (idx("s"), idx("t"))
    if k < 0.65: return "s[%s] != u[%s]" % (idx("s"), idx("u"))
    if k < 0.85: return "ord(s[%s]) %s %d" % (idx("s"), R.choice(["<", ">", "==", ">=", "<="]), R.randrange(30, 125))
    return "ord(t[%s]) + ord(s[%s]) %s %d" % (idx("t"), idx("s"), R.choice(["<", ">"]), R.randrange(100, 240))
for _ in range(R.randrange(2, 5)):
    k = R.random(); n = R.choice(["len(s)", "len(t)", "len(u)", "50", "len(s) + 3"])
    out.append("range(%s)::i ->" % n)
    if k < 0.35:
        out.append("    %s match" % ("s[%s]" % idx("s")))
        out.append("        is %s -> a += 1" % lit())
        out.append("        is %s -> b += 2" % lit())
        out.append("        else -> c += 1")
    elif k < 0.7:
        out.append("    (%s) match" % cond("i"))
        out.append("        is true -> a += ord(t[%s])" % idx("t"))
        out.append("        else -> b += 1")
    elif k < 0.85:
        out.append("    a += ord(s[%s]) * (i %% 5)" % idx("s"))
        out.append("    c := c + len(t)")
    else:
        out.append("    (s[%s] == t[%s]) match" % (idx("s"), idx("t")))
        out.append("        is true -> a += 1")
        out.append("        else -> next")
        out.append("    b += 1")
if R.random() < 0.5:
    out.append("%s.chars()::ch ->" % R.choice(["s", "t", "u"]))
    out.append("    ch match")
    out.append("        is %s -> a += 1" % lit())
    out.append("        else -> c += 1")
out.append("print(a, b, c)")
print("\n".join(out))
