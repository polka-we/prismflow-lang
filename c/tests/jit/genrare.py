# случайные циклы с дробным % и ветками, которые уходят в интерпретатор
import random, sys
r = random.Random(int(sys.argv[1]))
def num(v):
    return r.choice([v, 'x', 'y', 'i', str(r.randint(-9, 9)), '%.2f' % r.uniform(-9, 9), 'n', 'a[i % 16]'])
def expr(v):
    op = r.choice(['+', '-', '*', '%', '%'])
    e = '%s %s %s' % (num(v), op, num(v))
    if op == '*': e = '(%s) %% 1000.5' % e
    return e
def cond():
    return r.choice(['i %% %d == %d' % (r.randint(2, 900), r.randint(0, 3)), 'x > %d' % r.randint(0, 300), 'y < %d' % r.randint(-50, 50), 'a[i %% 16] > %d' % r.randint(0, 40), 'i == %d' % r.randint(0, 500)])
def body(d):
    return r.choice([
        'x += %s' % expr('x'), 'y := (%s) %% 97.25' % expr('y'), 'n += i %% %d' % r.randint(1, 9),
        'a[i % 16] += 1', 'out += `{i}:{n}`', 'out += "s" + str(x)', 'a[(i + 3) % 16] := n % 100', 'n += 1; out += str(y)',
        'stop' if r.random() < .15 else 'next', 'x := is i %% %d == 0 -> 1 else -> x / 3.5' % r.randint(2, 500),
        'x += is y > 0 -> n else -> %s' % r.choice(['0.5', 'i / 7', 'x % 3.5']),
    ])
for k in range(3):
    print('x := 0.5\ny := 1.5\nn := 0' if k == 0 else 'x := 1.5\ny := -2.5\nn := 3')
    break
print('a := [0] * 16\nout := []')
for k in range(r.randint(1, 3)):
    print('range(%d):: i' % r.randint(40, 3000))
    for _ in range(r.randint(1, 5)):
        t = r.random()
        if t < .55: print('    is %s -> %s' % (cond(), body(0)))
        elif t < .65:
            print('    range(%d):: j\n        is j == %d -> out += str(j + i)\n        n += j' % (r.randint(2, 9), r.randint(0, 40)))
        else:
            b = body(0)
            if b in ('stop', 'next') or b.startswith('out'): b = 'n += 1'
            print('    ' + b)
        print('    n := n % 100000' if r.random() < .5 else '    y += 0.25')
    print('    x := x % 5000.0')
    print('putln x, y, n, a, #out, out[-3..]')
