#!/usr/bin/env python3
"""Tests of http.listen / http.serve / WebSocket. Usage: python3 tests/server/test_server.py [path/to/prism]
Starts the interpreter with --serve on port 0 (the OS picks a free port), talks to it with plain sockets."""
import os, re, socket, struct, subprocess, sys, tempfile, time, base64, hashlib, random, json

PRISM = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "..", "prism")
fails = 0
def check(name, cond, extra=""):
    global fails
    if not cond: fails += 1; print("FAIL", name, extra)

class Server:
    def __init__(self, code, args=(), files=None):
        self.dir = tempfile.mkdtemp()
        if files:
            for k, v in files.items():
                p = os.path.join(self.dir, k); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, "w").write(v)
        self.path = os.path.join(self.dir, "prog.pr"); open(self.path, "w").write(code)
        self.p = subprocess.Popen([PRISM, "--serve", "--files", self.dir, *args, self.path], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, bufsize=0)
        line = self.p.stderr.readline()
        m = re.search(r":(\d+)", line)
        if not m: raise RuntimeError("no port: " + line + self.p.stderr.read())
        self.port = int(m.group(1))
    def conn(self): return socket.create_connection(("127.0.0.1", self.port), timeout=3)
    def raw(self, data, wait=0.15):
        s = self.conn(); s.sendall(data); time.sleep(wait)
        try: r = s.recv(1 << 20)
        except Exception: r = b""
        s.close(); return r
    def get(self, path, method="GET", headers="", body=b""):
        h = "%s %s HTTP/1.1\r\nHost: x\r\n%s" % (method, path, headers)
        if body: h += "Content-Length: %d\r\n" % len(body)
        r = self.raw(h.encode() + b"\r\n" + body)
        head, _, b = r.partition(b"\r\n\r\n"); lines = head.decode("latin1").split("\r\n")
        hd = {}
        hl = []
        for l in lines[1:]:
            k, _, v = l.partition(":"); hd.setdefault(k.lower(), v.strip()); hl.append((k.lower(), v.strip()))
        return int(lines[0].split()[1]) if lines[0] else 0, hd, b, hl
    def close(self):
        self.p.kill(); self.p.wait()
        try: self.p.stderr.close(); self.p.stdout.close()
        except Exception: pass

# ---------------------------------------------------------------- routes, responses, requests
s = Server(r'''
users := [[id: 1, name: "ann"], [id: 2, name: "bob"]]
home req = http.html("<h1>home</h1>")
user req =
    id = req.params.id.to_int()
    u = users.find(x -> x.id == id)
    u match
        is none -> http.status(404, "no such user")
        else -> http.json(u)
add req =
    users += req.body.json()
    http.json([count: len(users)], 201)
cookie req =
    r := http.text("cookie set")
    r.headers.set_cookie := [http.cookie("a", "1", [max_age: 60, http_only: true]), http.cookie("b", "2")]
    r
me req = http.json([ip: req.ip, ua: req.headers.user_agent, cookies: req.cookies, q: req.query, f: req.form, m: req.method, v: req.version])
boom req = 1 + none
silent req = none
nothing req = print("handled but no reply")
direct req = req.reply("direct", 201)
code req = req.reply(418)
asfile req = http.file("pub/a.css")
routes = [
    ["GET /", home], ["GET /users/:id", user], ["POST /users", add], ["GET /old", req -> http.redirect("/")],
    ["GET /cookie", cookie], ["ANY /me", me], ["GET /boom", boom], ["GET /nothing", nothing],
    ["GET /direct", req -> req.reply(http.text("direct", 201))], ["GET /code", req -> req.reply(418)],
    ["GET /file", asfile], ["GET /pub/*", req -> http.static(req, "pub", "/pub")], ["GET /files/*path", req -> http.json(req.params)]
]
http.serve(0, routes, [log: true])
''', files={"pub/index.html": "<i>idx</i>", "pub/a.css": "body{}", "secret.txt": "no"})
try:
    st, h, b, hl = s.get("/");                       check("home", st == 200 and b == b"<h1>home</h1>" and h["content-type"].startswith("text/html"), (st, b))
    check("home length", h["content-length"] == str(len(b)))
    st, h, b, _ = s.get("/users/2");                 check("user json", st == 200 and json.loads(b) == {"id": 2, "name": "bob"} and "json" in h["content-type"])
    st, h, b, _ = s.get("/users/9");                 check("user 404", st == 404 and b == b"no such user")
    st, h, b, _ = s.get("/users/2/");                check("trailing slash", st == 200)
    st, h, b, _ = s.get("/users", "POST", "", b'{"id":3,"name":"cy"}'); check("post 201", st == 201 and json.loads(b) == {"count": 3}, (st, b))
    st, h, b, _ = s.get("/users", "DELETE");         check("405", st == 405 and h.get("allow") == "POST", (st, h))
    st, h, b, _ = s.get("/old");                     check("redirect", st == 302 and h["location"] == "/")
    st, h, b, hl = s.get("/cookie");                 check("cookies", [v for k, v in hl if k == "set-cookie"] == ["a=1; Max-Age=60; HttpOnly; Path=/", "b=2; Path=/"], hl)
    st, h, b, _ = s.get("/me?a=1&b=x%20y&c&a=2", "ANY".replace("ANY", "GET"), "Cookie: x=1; y=2\r\nUser-Agent: T\r\n")
    d = json.loads(b);                               check("request fields", d["ip"] == "127.0.0.1" and d["ua"] == "T" and d["cookies"] == {"x": "1", "y": "2"} and d["q"] == {"a": "2", "b": "x y", "c": ""} and d["m"] == "GET" and d["v"] == "1.1", d)
    st, h, b, _ = s.get("/me", "POST", "Content-Type: application/x-www-form-urlencoded\r\n", b"name=a+b&x=%D1%8F")
    check("form", json.loads(b)["f"] == {"name": "a b", "x": "я"}, b)
    st, h, b, _ = s.get("/direct");                  check("reply with response", st == 201 and b == b"direct")
    st, h, b, _ = s.get("/code");                    check("reply with status code", st == 418 and b"418" in b)
    st, h, b, _ = s.get("/boom");                    check("error in handler -> 500", st == 500)
    st, h, b, _ = s.get("/nothing");                 check("handler returning none -> 404", st == 404)
    st, h, b, _ = s.get("/");                        check("server survives errors", st == 200)
    st, h, b, _ = s.get("/nope");                    check("404", st == 404)
    st, h, b, _ = s.get("/file");                    check("http.file", st == 200 and b == b"body{}" and h["content-type"].startswith("text/css"), (st, b))
    st, h, b, _ = s.get("/pub/a.css");               check("static", st == 200 and b == b"body{}")
    st, h, b, _ = s.get("/pub/");                    check("static index", st == 200 and b == b"<i>idx</i>")
    st, h, b, _ = s.get("/pub/missing.txt");         check("static 404", st == 404)
    st, h, b, _ = s.get("/pub/../secret.txt");       check("traversal literal", st in (404, 400) and b != b"no")
    st, h, b, _ = s.get("/pub/%2e%2e/secret.txt");   check("traversal encoded", st in (404, 400) and b != b"no")
    st, h, b, _ = s.get("/pub/..%2fsecret.txt");     check("traversal encoded slash", b != b"no")
    st, h, b, _ = s.get("/files/a/b/c");             check("wildcard", json.loads(b) == {"path": "a/b/c"}, b)
    st, h, b, _ = s.get("/", "HEAD");                check("HEAD no body", st == 200 and b == b"" and h["content-length"] == "13")
finally: s.close()

# ---------------------------------------------------------------- stream form, stop, debug option
s = Server(r'''
n := 0
http.listen(0, [debug: true, quiet: false]):: req
    n += 1
    is req.path == "/err" -> print(1 + none)
    is req.path == "/stop" ->
        req.reply("bye")
        stop
    req.reply(`#{n} {req.method} {req.path}`)
print("loop ended")
''')
try:
    st, h, b, _ = s.get("/a");   check("stream reply", st == 200 and b == b"#1 GET /a", b)
    st, h, b, _ = s.get("/err"); check("debug shows error", st == 500 and b"cannot add" in b, b)
    st, h, b, _ = s.get("/stop"); check("stop", st == 200 and b == b"bye")
    s.p.wait(timeout=3); out = s.p.stdout.read(); check("loop ended", "loop ended" in out, out)
finally: s.close()

# ---------------------------------------------------------------- protocol edge cases
s = Server(r'''
h req = http.json([m: req.method, n: len(req.body), p: req.path, ct: req.headers.content_type])
http.serve(0, h, [max_body: 1000, timeout: 800])
''')
try:
    slow = s.conn(); slow.sendall(b"GET /slow HTTP/1.1\r\nHost: x\r\n")
    st, h, b, _ = s.get("/fast");                 check("fast while slow client open", st == 200)
    r = s.raw(b"POST /c HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n"); check("chunked", json.loads(r.split(b"\r\n\r\n")[1])["n"] == 11, r)
    r = s.raw(b"POST /c HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\nZZ\r\n"); check("bad chunk", r.startswith(b"HTTP/1.1 400"), r)
    r = s.raw(b"POST /big HTTP/1.1\r\nHost: x\r\nContent-Length: 5000\r\n\r\n" + b"x" * 5000); check("413", r.startswith(b"HTTP/1.1 413"), r[:30])
    r = s.raw(b"POST /big HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n" + b"3e9\r\n" + b"x" * 1001 + b"\r\n0\r\n\r\n"); check("413 chunked", r.startswith(b"HTTP/1.1 413"), r[:30])
    check("garbage", s.raw(b"GARBAGE\r\n\r\n").startswith(b"HTTP/1.1 400"))
    check("lowercase method", s.raw(b"get / HTTP/1.1\r\nHost: x\r\n\r\n").startswith(b"HTTP/1.1 400"))
    check("version", s.raw(b"GET / HTTP/2.0\r\nHost: x\r\n\r\n").startswith(b"HTTP/1.1 505"))
    check("smuggling", s.raw(b"POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 3\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n").startswith(b"HTTP/1.1 400"))
    check("bad content-length", s.raw(b"POST / HTTP/1.1\r\nHost: x\r\nContent-Length: abc\r\n\r\n").startswith(b"HTTP/1.1 400"))
    check("huge header", s.raw(b"GET / HTTP/1.1\r\n" + b"A: b\r\n" * 20000 + b"\r\n").startswith(b"HTTP/1.1 4"))
    c = s.conn(); c.sendall(b"POST /e HTTP/1.1\r\nHost: x\r\nExpect: 100-continue\r\nContent-Length: 4\r\n\r\n"); time.sleep(0.2)
    check("100-continue", c.recv(100) == b"HTTP/1.1 100 Continue\r\n\r\n"); c.sendall(b"abcd"); time.sleep(0.2); check("after 100", c.recv(1000).startswith(b"HTTP/1.1 200")); c.close()
    time.sleep(0.8); slow.settimeout(3); check("408 for the slow client", slow.recv(100).startswith(b"HTTP/1.1 408")); slow.close()
    conns = [s.conn() for _ in range(60)]
    for i, c in enumerate(conns): c.sendall(b"GET /m%d HTTP/1.1\r\nHost: x\r\n\r\n" % i)
    ok = 0
    for c in conns:
        try: ok += c.recv(4096).startswith(b"HTTP/1.1 200")
        except Exception: pass
        c.close()
    check("60 parallel connections", ok == 60, ok)
    g = s.conn(); g.sendall(b"GET /gone HTTP/1.1\r\nHost: x\r\n\r\n"); g.close()
    check("client left before reply", s.get("/still")[0] == 200)
finally: s.close()

# ---------------------------------------------------------------- WebSocket
PEND = {}
def frame(op, payload, fin=1, mask=1):
    h = bytes([(0x80 if fin else 0) | op]); l = len(payload); ml = 0x80 if mask else 0
    h += bytes([ml | l]) if l < 126 else (bytes([ml | 126]) + struct.pack(">H", l) if l < 65536 else bytes([ml | 127]) + struct.pack(">Q", l))
    if not mask: return h + payload
    key = bytes(random.randrange(256) for _ in range(4)); return h + key + bytes(c ^ key[i % 4] for i, c in enumerate(payload))
def read_frame(s):
    def rd(n):
        pb = PEND.get(s.fileno(), b""); d = pb[:n]; PEND[s.fileno()] = pb[n:]
        while len(d) < n:
            c = s.recv(n - len(d))
            if not c: raise EOFError
            d += c
        return d
    b0, b1 = rd(2); l = b1 & 0x7f
    if l == 126: l = struct.unpack(">H", rd(2))[0]
    elif l == 127: l = struct.unpack(">Q", rd(8))[0]
    return b0 & 15, rd(l)
def ws_open(srv, path="/chat"):
    s = srv.conn(); key = base64.b64encode(os.urandom(16)).decode()
    s.sendall(("GET %s HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n" % (path, key)).encode())
    d = b""
    while b"\r\n\r\n" not in d: d += s.recv(1000)
    d, _, rest = d.partition(b"\r\n\r\n"); d += b"\r\n\r\n"; PEND[s.fileno()] = rest
    acc = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
    check("ws handshake accept key", d.startswith(b"HTTP/1.1 101") and ("Sec-WebSocket-Accept: " + acc).encode() in d, d)
    return s
s = Server(r'''
on_http ev =
    is ev.ws ->
        w = ev.accept()
        w.send(`welcome {w.id} {w.path}`)
    else -> ev.reply("plain http")
on_msg ev =
    is ev.data == "bye" -> ev.close(1000)
    is ev.data == "boom" -> print(1 + none)
    is ev.data == "count" -> ev.send(`clients: {len(http.clients())}`)
    else -> http.broadcast(`[{ev.id}] {ev.data}`)
http.listen(0):: ev
    ev.kind match
        is "http" -> on_http(ev)
        is "message" -> on_msg(ev)
        is "close" -> print("closed", ev.id, ev.code)
        else -> none
''')
try:
    a = ws_open(s); b = ws_open(s)
    check("welcome", read_frame(a) == (1, b"welcome 1 /chat") and read_frame(b) == (1, b"welcome 2 /chat"))
    a.sendall(frame(1, b"hi from a")); b.sendall(frame(1, "héllo ✓".encode()))
    got = sorted([read_frame(a)[1], read_frame(a)[1]]); check("broadcast to a", got == sorted([b"[1] hi from a", "[2] héllo ✓".encode()]), got)
    read_frame(b); read_frame(b)
    big = b"x" * 100000; a.sendall(frame(1, big)); op, d = read_frame(b); check("100 KB message", len(d) == 100004, len(d)); read_frame(a)
    a.sendall(frame(1, b"part", fin=0) + frame(0, b"-rest", fin=1)); check("fragmented", read_frame(b)[1] == b"[1] part-rest"); read_frame(a)
    a.sendall(frame(9, b"pp")); check("ping -> pong", read_frame(a) == (10, b"pp"))
    a.sendall(frame(1, b"boom")); a.sendall(frame(1, b"after")); check("handler error keeps the server", read_frame(b)[1] == b"[1] after"); read_frame(a)
    a.sendall(frame(1, b"count")); check("http.clients", read_frame(a) == (1, b"clients: 2"))
    b.sendall(frame(1, b"bye")); op, d = read_frame(b); check("server close frame", op == 8 and struct.unpack(">H", d[:2])[0] == 1000)
    a.sendall(frame(1, b"\xff\xfe")); op, d = read_frame(a); check("invalid UTF-8 -> 1007", op == 8 and struct.unpack(">H", d[:2])[0] == 1007)
    c = ws_open(s); read_frame(c); c.sendall(frame(1, b"unmasked", mask=0)); op, d = read_frame(c); check("unmasked -> 1002", op == 8 and struct.unpack(">H", d[:2])[0] == 1002)
    st = s.get("/")[0]; check("plain http still works", st == 200)
    rnd = random.Random(7)
    for i in range(150):   # garbage must never take the server down
        z = ws_open(s); k = rnd.random()
        try:
            z.sendall(bytes(rnd.randrange(256) for _ in range(rnd.randrange(1, 40))) if k < .4 else frame(rnd.choice([0, 1, 2, 3, 8, 9, 10, 15]), b"abc" * rnd.randrange(5), fin=rnd.randrange(2), mask=rnd.randrange(2)))
        except Exception: pass
        z.close()
    time.sleep(0.3); z = ws_open(s); check("alive after garbage", read_frame(z)[0] == 1)
finally: s.close()

# ---------------------------------------------------------------- off by default, options
p = subprocess.run([PRISM, "-e", "print(http.listen(0))"], capture_output=True, text=True)
check("disabled by default", "server is disabled" in p.stdout, p.stdout + p.stderr)
s = Server("http.listen(0, [host: \"0.0.0.0\", cors: true]):: req\n    req.reply(\"x\")\n")
try:
    st, h, b, _ = s.get("/");  check("cors header", h.get("access-control-allow-origin") == "*")
    r = s.raw(b"OPTIONS /x HTTP/1.1\r\nHost: x\r\nOrigin: o\r\nAccess-Control-Request-Method: POST\r\n\r\n"); check("cors preflight", r.startswith(b"HTTP/1.1 204") and b"Access-Control-Allow-Methods" in r, r)
finally: s.close()
p = subprocess.run([PRISM, "--serve", "-e", "print(http.listen(0, [bogus: 1]))"], capture_output=True, text=True)
check("bad option", "bad option 'bogus'" in p.stdout, p.stdout)
print("server tests:", "all passed" if not fails else "%d failed" % fails)
sys.exit(1 if fails else 0)
