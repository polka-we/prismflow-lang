#!/usr/bin/env python3
"""Async handlers are served concurrently. Usage: python3 tests/server/test_conc.py [prism]"""
import os, re, socket, subprocess, sys, tempfile, threading, time
PRISM = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "..", "prism")
fails = 0
def check(n, c, e=""):
    global fails
    if not c: fails += 1; print("FAIL", n, e)
def start(code):
    d = tempfile.mkdtemp(); p = os.path.join(d, "p.pr"); open(p, "w").write(code)
    pr = subprocess.Popen([PRISM, "--serve", p], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, bufsize=0)
    port = int(re.search(r":(\d+)", pr.stderr.readline()).group(1)); return pr, port
def get(port, path):
    s = socket.create_connection(("127.0.0.1", port), timeout=5); s.sendall(("GET %s HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n" % path).encode())
    b = b""
    while True:
        r = s.recv(65536)
        if not r: break
        b += r
    s.close(); return b.decode()
pr, port = start("""handler req =
    time.wait(300)
    "ok " + req.path
http.serve(0, handler)
""")
res = [None] * 20
def w(i): res[i] = get(port, "/r%d" % i)
t0 = time.time(); ts = [threading.Thread(target=w, args=(i,)) for i in range(20)]
[t.start() for t in ts]; [t.join() for t in ts]; el = time.time() - t0
check("all answered", all(r and r.endswith("ok /r%d" % i) for i, r in enumerate(res)), str(res[:2]))
check("concurrent", el < 1.5, "took %.2f" % el)
pr.kill()
pr, port = start("""handler req =
    is req.path == "/boom" ->
        time.wait(10)
        1 / 0
    else ->
        time.wait(10)
        "fine"
http.serve(0, handler)
""")
r1 = get(port, "/boom"); r2 = get(port, "/x")
check("error is 500", " 500 " in r1.split("\r\n")[0], r1[:40]); check("server alive", r2.endswith("fine"), r2[-30:])
pr.kill()
print("conc tests:", "ok" if not fails else "%d failed" % fails); sys.exit(1 if fails else 0)
