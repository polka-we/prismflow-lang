"""Tests of the Python module: python3 python/test_prismflow.py"""
import gc
import http.server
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
apply f x = f(x)
apply2 f a b = f(a, b)
mapf f xs = xs.map(f).list()
sortby f xs = xs.sort(f)
named(a, b: 2, c: 3) = [a, b, c]
compose f g = x -> f(g(x))
give f = f
caught f x = f:(x).on_error(e -> "caught")
loop f n =
    s := 0
    range(n):: i
        s += f(i)
    s
closures n =
    a := []
    range(n):: i
        t = "v" + str(i)
        g = x -> t + str(x)
        a += g
    a
each f n =
    out := []
    range(n):: i
        out += f(x -> x + i)
    out
stored := []
keep f =
    stored += f
    #stored
run_stored x = stored.map(f -> f(x)).list()
asyncall f x =
    time.wait(2)
    f(x)
par f = range(8).map(i -> f(i)).par().list()
get url = http.get(url).body
post url body = http.post(url, body).status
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
    assert m.make(1)(10) == 11 and m.apply(m.make(5), 1) == 6
    assert m.apply(lambda v: v * 2, 21) == 42
    assert m.apply(m.make, 3)(1) == 4
    assert m.apply2(lambda a, b: a - b, 10, 3) == 7
    assert m.apply2(m.add, 2, 3) == 5
    assert m.mapf(str, range(3)) == ["0", "1", "2"]
    assert m.sortby(lambda v: -v, [1, 3, 2]) == [3, 2, 1]
    assert m.compose(lambda v: v + 1, m.make(10))(1) == 12
    assert m.give(len) is len
    assert m.named(1) == [1, 2, 3] and m.named(1, c=9) == [1, 2, 9] and m.named(b=5, a=4) == [4, 5, 3]
    assert "unknown argument" in raises(prismflow.PrismError, lambda: m.named(1, zz=1))

    def boom(v):
        raise KeyError("nope")

    try:
        m.apply(boom, 1)
        raise AssertionError("no error")
    except prismflow.PrismError as e:
        assert "Python KeyError" in str(e) and type(e.__cause__) is KeyError, e
    assert m.caught(boom, 1) == "caught"

    def stop(v):
        raise KeyboardInterrupt

    raises(KeyboardInterrupt, lambda: m.apply(stop, 1))
    raises(KeyboardInterrupt, lambda: m.caught(stop, 1))
    assert m.add(1, 1) == 2
    # callbacks calling back into the same module, on the caller's thread
    me = threading.current_thread()

    def back(v):
        assert threading.current_thread() is me
        return m.fact(v) + m.apply(lambda w: w + 1, v)

    assert m.apply(back, 5) == 126
    assert m.loop(back, 20) == sum(math.factorial(i) + i + 1 for i in range(20))

    def down(n):
        return 0 if n == 0 else 1 + m.apply(down, n - 1)

    assert down(100) == 100
    fs = m.closures(2000)
    assert [f(1) for f in fs[::500]] == ["v01", "v5001", "v10001", "v15001"]
    assert m.each(lambda g: g(100), 500) == [100 + i for i in range(500)]
    assert m.keep(lambda v: v + 1) == 1 and m.keep(m.make(2)) == 2
    for i in range(20000):   # temporary callbacks must be forgotten, stored ones kept
        assert m.apply(lambda v, i=i: v + i, 1) == 1 + i
    m.add(0, 0)
    assert len(m._prism_vm.callbacks) < 5000, len(m._prism_vm.callbacks)
    assert m.run_stored(1) == [2, 3]
    assert m.asyncall(lambda v: v * 3, 4) == 12
    assert m.par(lambda v: v * 2) == [v * 2 for v in range(8)]
    del fs
    gc.collect()
    assert m.add(1, 2) == 3
    assert m.get("http://127.0.0.1:1/") != "hello"   # off by default

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200)
            self.end_headers()
            self.wfile.write(b"hello")

        def do_POST(self):
            self.send_response(404)
            self.end_headers()

        def log_message(self, *a):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = "http://127.0.0.1:%d/" % server.server_address[1]
    web = prismflow.load(os.path.join(d, "pf_demo.pr"), http=True)
    os.environ["no_proxy"] = "127.0.0.1"
    assert web.get(url) == "hello" and web.post(url, "x") == 404
    server.shutdown()
    ns = {}
    exec("from pf_demo import *", ns)
    assert ns["add"](2, 3) == 5 and ns["TABLE"]["name"] == "a" and ns["fact"](5) == 120
    assert not any(n.startswith("_prism") for n in ns)
    exec("from pf_demo import add as plus", ns)
    assert ns["plus"](1, 1) == 2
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
