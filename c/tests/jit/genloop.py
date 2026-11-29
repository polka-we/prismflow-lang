#!/usr/bin/env python3
# Случайные программы с вложенными range-циклами: интерпретатор и JIT должны давать одинаковый вывод.
import random, sys
R = random.Random(int(sys.argv[1]))
IV = ['i']; TC = 0
def iex(vs, d=0):
    r = R.random()
    if d > 2 or r < 0.3: return R.choice(vs + [str(R.choice([0, 1, 2, 3, 5, 7]))] + ['a', 'b'])
    if r < 0.7: return '(%s %s %s)' % (iex(vs, d + 1), R.choice(['+', '-', '*']), iex(vs, d + 1))
    if r < 0.8: return '(%s %% %s)' % (iex(vs, d + 1), R.choice(['3', '7', '5', '(%s + 1)' % R.choice(vs)]))
    if r < 0.85: return 'ai[%s]' % R.choice(['(%s) %% 16' % iex(vs, d + 1), '%s %% 16' % R.choice(vs)])
    if r < 0.93: return R.choice(['o.a', 'o.b', 'q.a', 'o.g[%s %% 16]' % R.choice(vs)])
    if r < 0.96: return R.choice(['pa[(%s) %% len(pa)]' % R.choice(vs), 'len(pa)', 'pa[len(pa) - 1]'])
    return 'mi[%s %% 6][%s %% 8]' % (R.choice(vs), R.choice(vs))
def fex(vs, d=0):
    r = R.random()
    if d > 2 or r < 0.25: return R.choice(['x', 'y', '0.5', '1.5', '2.0', '0.25'])
    if r < 0.6: return '(%s %s %s)' % (fex(vs, d + 1), R.choice(['+', '-', '*']), R.choice([fex(vs, d + 1), iex(vs, d + 1)]))
    if r < 0.7: return '(%s / %s)' % (R.choice([fex(vs, d + 1), iex(vs, d + 1)]), R.choice(['2', '4.0', '(%s + 1)' % R.choice(vs)]))
    if r < 0.8: return 'af[%s %% 16]' % R.choice(vs)
    if r < 0.85: return 'mf[%s %% 6][%s %% 8]' % (R.choice(vs), R.choice(vs))
    if r < 0.93: return R.choice(['o.f', 'q.f', 'o.f'])
    return 'float(%s)' % iex(vs, d + 1)
def bex(vs):
    return '(%s %s %s)' % (iex(vs), R.choice(['==', '!=', '<', '>', '<=', '>=']), iex(vs))
def stmt(vs, ind, depth, inloop):
    s = ' ' * ind; r = R.random()
    if R.random() < 0.07:   # добавление в конец компактных массивов
        k = R.random()
        if k < 0.5: return s + 'pa += ' + iex(vs) + '\n'
        if k < 0.8: return s + 'pf += ' + fex(vs) + '\n'
        return s + 'pb += ' + R.choice(['true', 'false', '%s %% 3 == 0' % R.choice(vs)]) + '\n'
    if r < 0.2: return s + '%s %s %s\n' % (R.choice(['a', 'b', 'c']), R.choice(['+=', '-=', '*=', ':=']), iex(vs))
    if r < 0.32: return s + '%s %s %s\n' % (R.choice(['x', 'y']), R.choice(['+=', '-=', ':=']), R.choice([fex(vs), iex(vs)]))
    if r < 0.42: return s + 'ai[%s %% 16] %s %s\n' % (iex(vs), R.choice([':=', '+=']), iex(vs))
    if r < 0.47: return s + 'af[%s %% 16] %s %s\n' % (iex(vs), R.choice([':=', '+=']), fex(vs))
    if r < 0.55: return s + 'mi[%s %% 6][%s %% 8] %s %s\n' % (R.choice(vs), R.choice(vs), R.choice([':=', '+=']), iex(vs))
    if r < 0.6: return s + 'mf[%s %% 6][%s %% 8] %s %s\n' % (R.choice(vs), R.choice(vs), R.choice([':=', '+=']), fex(vs))
    if r < 0.605: return s + 'pa += ' + iex(vs) + '\n'
    if r < 0.612: return s + 'pf += ' + fex(vs) + '\n'
    if r < 0.617: return s + 'pb += ' + R.choice(['true', 'false', '%s %% 3 == 0' % R.choice(vs)]) + '\n'
    if r < 0.62: return s + R.choice(['o.a', 'o.b', 'q.a']) + ' %s %s\n' % (R.choice(['+=', '-=', '*=', ':=']), iex(vs))
    if r < 0.63: return s + R.choice(['o.f', 'q.f']) + ' %s %s\n' % (R.choice(['+=', '-=', ':=']), R.choice([fex(vs), iex(vs)]))
    if r < 0.64: return s + 'o.g[%s %% 16] %s %s\n' % (iex(vs), R.choice([':=', '+=']), iex(vs))
    if r < 0.645: return s + 'ab[%s %% 16] := %s\n' % (iex(vs), bex(vs))
    if r < 0.7 and inloop: return s + 'is %s -> %s\n' % (bex(vs), R.choice(['next', 'next', 'stop']))
    if r < 0.78:
        out = s + 'is %s ->\n' % bex(vs)
        for _ in range(R.randint(1, 2)): out += stmt(vs, ind + 4, depth, inloop)
        return out
    if r < 0.84:
        global TC; TC += 1; nm = 't%d' % TC
        return s + '%s := %s\n' % (nm, iex(vs)) + s + 'a += %s\n' % nm
    if depth < 2 and r < 1.0 and len(vs) < 3 + 1:
        v = 'jk'[depth]
        lo = R.choice(['0', '0', '1', 'i' if 'i' in vs else '0'])
        hi = R.choice(['4', '6', '9', '12', 'i + 3', '(i % 5) + 2' if 'i' in vs else '5', '40' if R.random() < 0.15 else '8'])
        st = R.choice(['', '', ', 2', ', 3'])
        rng = 'range(%s, %s%s)' % (lo, hi, st) if (lo != '0' or st) else 'range(%s)' % hi
        out = s + '%s::%s ->\n' % (rng, v)
        for _ in range(R.randint(1, 4)): out += stmt(vs + [v], ind + 4, depth + 1, True)
        return out
    return s + 'a += %s\n' % iex(vs)
out = ["a := 0", "b := 1", "c := 0", "x := 0.0", "y := 1.0", "ai := [0] * 16", "af := [0.0] * 16", "ab := [false] * 16",
       "mi := [[0] * 8] * 6", "mf := [[0.0] * 8] * 6", "pa := [0]", "pf := [0.5]", "pb := [true]", "o := [a: 1, b: 2, f: 0.5, g: [0] * 16]", "q := " + R.choice(["o", "[a: 5, b: 0, f: 1.5, g: [0] * 16]"])]
for L in range(R.randint(1, 3)):
    n = R.choice([33, 40, 64])
    out.append('range(%d)::i ->' % n)
    body = ''
    for _ in range(R.randint(2, 5)): body += stmt(['i'], 4, 0, True)
    if 'range(' not in body.replace('range(%d)' % n, ''): body += stmt(['i'], 4, 0, True) + "    range(6)::j ->\n        c += j * i\n"
    out.append(body.rstrip('\n'))
    if R.random() < 0.4:   # много записей за итерацию: журнал отката переполняется
        out.append('range(40)::i ->\n    range(3000)::j ->\n        ai[j % 16] += 1\n    b += i')
out.append("print(a, b, c, x, y)")
out.append("print(len(pa), pa.sum(), len(pf), pf.sum(), len(pb), pb[len(pb) - 1])")
out.append("print(o.a, o.b, o.f, o.g.sum(), q.a, q.f)")
out.append("print(ai.sum(), af.sum(), ab.count(_), mi.map(_.sum()).sum(), mf.map(_.sum()).sum())")
print("\n".join(out))
