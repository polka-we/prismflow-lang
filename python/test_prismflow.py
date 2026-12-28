"""Tests of the Python module: python3 python/test_prismflow.py"""
import io
import math
import os
import sys
import tempfile
import threading
from contextlib import redirect_stdout
from decimal import Decimal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import prismflow

CODE = """
add a b = a + b
id x = x
TABLE = [name: "a", tags: [1, 2]]
fact n = is n < 2 -> 1 else -> n * fact(n - 1)
depth n = is n == 0 -> 0 else -> 1 + depth(n - 1)
bad x = x.nope()
fail x = error("boom " + str(x))
nums n = range(n)
hello name =
    putln `hi {name}`
    name
later x =
    time.wait(5)
    x * 2
make x = y -> y + x
twice x = from("helper").twice(x)
"""


def raises(kind, f):
    try:
        f()
    except kind as e:
        return str(e)
    raise AssertionError("expected %s" % kind.__name__)


with tempfile.TemporaryDirectory() as d:
    for name, text in (("pf_demo.pr", CODE), ("helper.pr", "twice x = x * 2\n")):
        with open(os.path.join(d, name), "w") as f:
            f.write(text)
    sys.path.insert(0, d)
    import pf_demo as m

    assert m.add(2, 3) == 5 and m.TABLE == {"name": "a", "tags": [1, 2]}
    for v in (None, True, False, 0, -5, 2**63 - 1, -(2**63), 2**64, -(10**40), 1.5, "h\u00e9\0x", "", b"\0\xff",
              [1, [2.5, "a"], {}], {"a": 1, "1": [None]}, Decimal("1.00000000000000000000000000001")):
        r = m.id(v)
        assert r == v and type(r) is type(v), (v, r)
    assert m.id((1, 2)) == [1, 2]
    assert m.fact(3000) == math.factorial(3000)
    assert m.depth(5000) == 5000
    assert "RecursionError" in raises(prismflow.PrismError, lambda: m.depth(10**6))
    assert "no method" in raises(prismflow.PrismError, lambda: m.bad(1))
    assert "boom 1" in raises(prismflow.PrismError, lambda: m.fail(1))
    assert m.nums(3) == [0, 1, 2]
    out = io.StringIO()
    with redirect_stdout(out):
        assert m.hello("x") == "x"
    assert out.getvalue() == "hi x\n"
    assert m.later(21) == 42 and m.later(1) == 2
    assert m.twice(5) == 10
    raises(TypeError, lambda: m.make(1))
    raises(TypeError, lambda: m.id({1: 2}))
    raises(TypeError, lambda: m.id(object()))
    raises(AttributeError, lambda: m.missing)
    cycle = []
    cycle.append(cycle)
    raises(ValueError, lambda: m.id(cycle))
    ok = []
    threads = [threading.Thread(target=lambda i=i: ok.append(all(m.add(i, j) == i + j for j in range(200)))) for i in range(8)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    assert ok == [True] * 8
    print("python: all tests passed")
