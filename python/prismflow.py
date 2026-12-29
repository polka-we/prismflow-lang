"""Import Prismflow (.pr) files from Python.

    import prismflow          # enables the import hook
    import calc               # loads calc.pr from sys.path
    calc.add(2, 3)

Values are copied in both directions. See README.md next to this file.
"""
import codecs
import ctypes as C
import importlib.abc
import importlib.util
import itertools
import os
import queue
import re
import shutil
import struct
import subprocess
import sys
import threading
import types
import urllib.error
import urllib.request
from decimal import Decimal

__all__ = ["load", "allow", "PrismError", "PrismFunction"]


class PrismError(Exception):
    """An error raised (or returned as an error value) by Prismflow code."""

    def __init__(self, message, line=0):
        super().__init__(message)
        self.line = line


# ---------------------------------------------------------------- the engine library
_HERE = os.path.dirname(os.path.abspath(__file__))


def _find_library():
    env = os.environ.get("PRISM_LIB")
    if env:
        return env
    lib = os.path.join(_HERE, "libprism.so")
    for src in (os.path.join(_HERE, os.pardir, "c", "src", "prism.c"),   # repository
                os.path.join(_HERE, os.pardir, "src", "prism.c")):   # prism-c package
        if os.path.exists(src):
            break
    if os.path.exists(src) and (not os.path.exists(lib) or os.path.getmtime(lib) < os.path.getmtime(src)):
        build(src, lib)
    if not os.path.exists(lib):
        raise ImportError("libprism.so not found: run python/install.py or set PRISM_LIB")
    return lib


def build(src, lib):
    """Compile libprism.so from the amalgamated prism.c."""
    cc = os.environ.get("CC") or shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
    if not cc:
        raise ImportError("a C compiler is needed to build libprism.so (Termux: pkg install clang)")
    inc = os.path.join(os.path.dirname(src), os.pardir, "include")
    tmp = "%s.%d.tmp" % (lib, os.getpid())
    cmd = [cc, "-O2", "-std=c99", "-w", "-fPIC", "-shared", "-I", inc, src, "-o", tmp, "-lm", "-lpthread", "-ldl"]
    subprocess.check_call(cmd)
    os.replace(tmp, lib)


class _Result(C.Structure):
    _fields_ = [("ok", C.c_int), ("line", C.c_int), ("message", C.c_char * 512)]


_OUT = C.CFUNCTYPE(None, C.c_void_p, C.c_size_t, C.c_void_p)
_IN = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_size_t, C.c_void_p)
_HOST = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint32, C.c_void_p, C.c_size_t, C.POINTER(C.c_void_p), C.POINTER(C.c_size_t))


class _HttpResponse(C.Structure):
    _fields_ = [("status", C.c_int), ("body", C.c_void_p), ("blen", C.c_size_t), ("headers", C.c_void_p), ("error", C.c_void_p)]


_HTTP = C.CFUNCTYPE(C.c_int, C.c_char_p, C.c_char_p, C.c_char_p, C.c_void_p, C.c_size_t, C.c_int,
                    C.POINTER(_HttpResponse), C.c_void_p)


def _open_library():
    lib = C.CDLL(_find_library())
    vm, pp, ps = C.c_void_p, C.POINTER(C.c_void_p), C.POINTER(C.c_size_t)
    for name, res, args in [
        ("prism_new", vm, []),
        ("prism_free", None, [vm]),
        ("prism_run", _Result, [vm, C.c_char_p]),
        ("prism_call", _Result, [vm, C.c_char_p, C.c_char_p, C.c_size_t, pp, ps]),
        ("prism_get", _Result, [vm, C.c_char_p, pp, ps]),
        ("prism_names", C.c_void_p, [vm]),
        ("prism_release", None, [C.c_void_p]),
        ("prism_set_output", None, [vm, _OUT, C.c_void_p]),
        ("prism_set_input", None, [vm, _IN, C.c_void_p]),
        ("prism_set_gc", None, [vm, C.c_int]),
        ("prism_set_max_depth", None, [vm, C.c_int]),
        ("prism_set_module_dir", None, [vm, C.c_char_p]),
        ("prism_set_file_root", None, [vm, C.c_char_p]),
        ("prism_set_memory_limit", None, [vm, C.c_size_t]),
        ("prism_call_value", _Result, [vm, C.c_uint32, C.c_char_p, C.c_size_t, pp, ps]),
        ("prism_drop", None, [vm, C.c_uint32]),
        ("prism_alloc", C.c_void_p, [C.c_size_t]),
        ("prism_set_host_handler", None, [vm, _HOST, C.c_void_p]),
        ("prism_host_dead", C.c_int, [vm, C.POINTER(C.c_uint32), C.c_int]),
        ("prism_set_http_handler", None, [vm, _HTTP, C.c_void_p]),
        ("prism_set_server", None, [vm, C.c_int]),
        ("prism_set_native_dir", None, [vm, C.c_char_p]),
    ]:
        f = getattr(lib, name)
        f.restype, f.argtypes = res, args
    return lib


_lib = _open_library()


# ---------------------------------------------------------------- one thread with a deep stack runs all Prism code
# (deep recursion works from any caller thread, and the engine is never entered twice at once).
# Python functions called by Prism run back on the thread that made the call.
class _Channel:
    def __init__(self):
        self.to_engine = queue.SimpleQueue()
        self.to_caller = queue.SimpleQueue()
        self.dead = False


class _Worker:
    def __init__(self):
        self.pid = None
        self.thread = None
        self.lock = threading.Lock()
        self.depth = 0
        self.local = threading.local()
        self.channel = None   # of the call the engine is executing now

    def _start(self):
        self.jobs = queue.SimpleQueue()
        old = threading.stack_size()
        try:
            for mb in (256, 64, 16, 0):
                try:
                    threading.stack_size(mb << 20)
                    t = threading.Thread(target=self._loop, args=(self.jobs,), daemon=True, name="prismflow")
                    t.start()
                    break
                except (ValueError, RuntimeError, MemoryError):
                    if not mb:
                        raise
        finally:
            threading.stack_size(old)
        self.depth = mb * 100 if mb else 400   # ~10 KB of stack per nested call
        self.thread, self.pid = t, os.getpid()

    @staticmethod
    def _serve(fn, channel):
        try:
            channel.to_caller.put(("done", True, fn()))
        except BaseException as e:
            channel.to_caller.put(("done", False, e))

    def _loop(self, jobs):
        while True:
            fn, channel = jobs.get()
            self.channel = channel
            if channel is None:   # clean-up job, nobody waits for it
                fn()
            else:
                self._serve(fn, channel)
            fn = channel = self.channel = None

    def callback(self, fn):
        """Engine side: run fn on the caller's thread, serving the calls it makes meanwhile."""
        channel = self.channel
        if channel is None or channel.dead:
            return 1, b"the Python caller is gone"
        channel.to_caller.put(("callback", fn))
        while True:
            kind, value = channel.to_engine.get()
            if kind == "return":
                return value
            self._serve(value, channel)

    def run(self, fn):
        if threading.current_thread() is self.thread:
            return fn()
        channel = getattr(self.local, "channel", None)
        if channel is not None:   # a call from inside a callback
            channel.to_engine.put(("job", fn))
            return self._wait(channel)
        with self.lock:
            if self.pid != os.getpid():   # first use, or a forked child
                self._start()
        channel = _Channel()
        self.jobs.put((fn, channel))
        try:
            return self._wait(channel)
        except KeyboardInterrupt:
            channel.dead = True
            channel.to_engine.put(("return", (1, b"interrupted")))
            raise

    def _wait(self, channel):
        while True:
            message = channel.to_caller.get()
            if message[0] == "done":
                _, ok, value = message
                if ok:
                    return value
                try:
                    raise value
                finally:
                    value = message = None
            previous = getattr(self.local, "channel", None)
            self.local.channel = channel
            try:
                result = message[1]()
            finally:
                self.local.channel = previous
            channel.to_engine.put(("return", result))
            message = result = None


_worker = _Worker()


# ---------------------------------------------------------------- values
_LIMB = 10 ** 9


def _split(x, n, out):
    if n == 1:
        out.append(x)
    else:
        half = n // 2
        hi, lo = divmod(x, _LIMB ** half)
        _split(lo, half, out)
        _split(hi, n - half, out)


def _join(limbs, a, b):
    if b - a == 1:
        return limbs[a]
    m = (a + b) // 2
    return _join(limbs, a, m) + _join(limbs, m, b) * _LIMB ** (m - a)


def _blob(out, tag, data):
    out += tag
    out += struct.pack("<I", len(data))
    out += data


def _text(s):
    return s.encode("utf-8", "surrogateescape")


def _encode(v, out, vm, depth=0):
    if depth > 200:
        raise ValueError("argument is nested too deeply (does it contain itself?)")
    ref = getattr(v, "_prism_ref", None) if callable(v) else None
    if ref is not None and ref[0] is vm:   # a function of the same module goes back as itself
        if isinstance(ref[1], int):
            out += b"f" + struct.pack("<I", ref[1])
        else:
            _blob(out, b"g", _text(ref[1]))
        return
    if v is None:
        out += b"N"
    elif isinstance(v, bool):
        out += b"t" if v else b"z"
    elif isinstance(v, int):
        v = int(v)
        if -(1 << 63) <= v < (1 << 63):
            out += b"i" + struct.pack("<q", v)
        else:
            mag, limbs = abs(v), []
            _split(mag, mag.bit_length() * 30103 // 900000 + 2, limbs)
            while limbs and not limbs[-1]:
                limbs.pop()
            out += b"I" + struct.pack("<BI%dI" % len(limbs), v < 0, len(limbs), *limbs)
    elif isinstance(v, float):
        out += b"d" + struct.pack("<d", v)
    elif isinstance(v, Decimal):
        if not v.is_finite():
            raise ValueError("Prismflow decimals cannot be nan or infinite")
        _blob(out, b"D", format(v, "f").encode())
    elif isinstance(v, str):
        _blob(out, b"s", _text(v))
    elif isinstance(v, (bytes, bytearray, memoryview)):
        _blob(out, b"b", bytes(v))
    elif isinstance(v, (list, tuple, range)):
        out += b"a" + struct.pack("<I", len(v))
        for x in v:
            _encode(x, out, vm, depth + 1)
    elif isinstance(v, dict):
        out += b"o" + struct.pack("<I", len(v))
        for k, x in v.items():
            if not isinstance(k, str):
                raise TypeError("dict keys must be str to become a Prismflow object, got %s" % type(k).__name__)
            k = _text(k)
            out += struct.pack("<I", len(k)) + k
            _encode(x, out, vm, depth + 1)
    elif callable(v):
        number = next(vm.numbers)
        vm.callbacks[number] = v
        out += b"h" + struct.pack("<I", number)
    else:
        raise TypeError("cannot pass %s to Prismflow" % type(v).__name__)


class PrismFunction:
    """A Prismflow function received by Python (returned value or callback argument)."""

    def __init__(self, vm, number):
        self._prism_ref = (vm, number)

    def __call__(self, *args, **kwargs):
        vm, number = self._prism_ref
        return vm.invoke(number, args, kwargs)

    def __del__(self):
        vm, number = self._prism_ref
        vm.dropped.append(number)   # released at the next call

    def __repr__(self):
        return "<Prismflow function from %s>" % os.path.basename(self._prism_ref[0].path)


def _decode(buf, pos, vm):
    tag = buf[pos:pos + 1]
    pos += 1
    if tag == b"N":
        return None, pos
    if tag == b"t":
        return True, pos
    if tag == b"z":
        return False, pos
    if tag == b"i":
        return struct.unpack_from("<q", buf, pos)[0], pos + 8
    if tag == b"d":
        return struct.unpack_from("<d", buf, pos)[0], pos + 8
    if tag == b"I":
        neg, n = struct.unpack_from("<BI", buf, pos)
        pos += 5
        x = _join(struct.unpack_from("<%dI" % n, buf, pos), 0, n) if n else 0
        return (-x if neg else x), pos + 4 * n
    if tag == b"f":
        return PrismFunction(vm, struct.unpack_from("<I", buf, pos)[0]), pos + 4
    if tag == b"h":   # a Python function coming back
        return vm.callbacks.get(struct.unpack_from("<I", buf, pos)[0]), pos + 4
    n = struct.unpack_from("<I", buf, pos)[0]
    pos += 4
    if tag == b"a":
        items = []
        for _ in range(n):
            x, pos = _decode(buf, pos, vm)
            items.append(x)
        return items, pos
    if tag == b"o":
        d = {}
        for _ in range(n):
            kl = struct.unpack_from("<I", buf, pos)[0]
            pos += 4
            k = buf[pos:pos + kl].decode("utf-8", "surrogateescape")
            d[k], pos = _decode(buf, pos + kl, vm)
        return d, pos
    data = buf[pos:pos + n]
    pos += n
    if tag == b"b":
        return data, pos
    s = data.decode("utf-8", "surrogateescape")
    if tag == b"s":
        return s, pos
    if tag == b"D":
        return Decimal(s), pos
    if tag == b"E":
        return PrismError(s), pos
    raise PrismError("bad data from the engine")


# ---------------------------------------------------------------- one VM per .pr file
def _check(r):
    if not r.ok:
        raise PrismError(r.message.decode("utf-8", "replace"), r.line)


def _copy(data):
    """A malloc'ed, zero-terminated copy that the engine will free."""
    p = _lib.prism_alloc(len(data) + 1)
    if not p:
        raise MemoryError
    C.memmove(p, data + b"\0", len(data) + 1)
    return p


def _http(method, url, headers, body, blen, timeout_ms, response, _):
    rs = response[0]
    try:
        url = url.decode("utf-8", "surrogateescape")
        if not url.startswith(("http://", "https://")):
            raise ValueError("url must start with http:// or https://")
        request = urllib.request.Request(url, data=C.string_at(body, blen) if blen else None,
                                         method=method.decode("ascii", "replace"))
        for line in headers.decode("latin-1").split("\n"):
            name, colon, value = line.partition(":")
            if colon:
                request.add_header(name.strip(), value.strip())
        try:
            answer = urllib.request.urlopen(request, timeout=max(timeout_ms, 1) / 1000)
        except urllib.error.HTTPError as e:   # 4xx/5xx are responses too
            answer = e
        with answer:
            data = answer.read()
            text = "".join("%s: %s\r\n" % kv for kv in answer.headers.items())
            rs.status = answer.code
        rs.headers = _copy(text.encode("latin-1", "replace"))
        rs.body, rs.blen = _copy(data), len(data)
        return 0
    except BaseException as e:
        try:
            rs.error = _copy(str(getattr(e, "reason", e)).encode("utf-8", "replace"))
        except BaseException:
            pass
        return 1


_http_cb = _HTTP(_http)
_defaults = {"files": None, "memory_mb": None, "http": False, "server": False, "native": None}


def allow(files=None, memory_mb=None, http=False, server=False, native=None):
    """Permissions for the .pr modules imported after this call (see load)."""
    _defaults.update(files=files, memory_mb=memory_mb, http=http, server=server, native=native)


class _VM:
    def __init__(self, path, files=None, memory_mb=None, http=False, server=False, native=None):
        with open(path, "rb") as f:
            self.source = f.read()   # kept alive: the engine quotes it in error messages
        if self.source.startswith(codecs.BOM_UTF8):
            self.source = self.source[3:]
        if b"\0" in self.source:
            raise PrismError("%s contains a zero byte" % path)
        self.path = path
        self.decoder = codecs.getincrementaldecoder("utf-8")("replace")
        self.pending = b""
        self.out_cb = _OUT(self._write)
        self.in_cb = _IN(self._read)
        self.host_cb = _HOST(self._host)
        self.callbacks = {}   # number -> Python function the program still refers to
        self.numbers = itertools.count(1)
        self.dropped = []     # PrismFunction numbers to release
        self.failure = None   # exception raised by the last failed callback
        self.vm = None

        def start():
            vm = _lib.prism_new()
            if not vm:
                raise MemoryError("cannot create a Prismflow VM")
            _lib.prism_set_gc(vm, 1)
            _lib.prism_set_max_depth(vm, _worker.depth)
            _lib.prism_set_output(vm, self.out_cb, None)
            _lib.prism_set_input(vm, self.in_cb, None)
            _lib.prism_set_module_dir(vm, os.fsencode(os.path.dirname(os.path.abspath(path))))
            if files is not None:
                _lib.prism_set_file_root(vm, os.fsencode(files))
            if memory_mb:
                _lib.prism_set_memory_limit(vm, memory_mb << 20)
            _lib.prism_set_host_handler(vm, self.host_cb, None)
            if http:
                _lib.prism_set_http_handler(vm, _http_cb, None)
            if server:
                _lib.prism_set_server(vm, 1)
            if native is not None:
                _lib.prism_set_native_dir(vm, os.fsencode(native))
            self.vm = vm
            _check(_lib.prism_run(vm, self.source))

        _worker.run(start)

    def _write(self, ptr, n, _):
        sys.stdout.write(self.decoder.decode(C.string_at(ptr, n)))

    def _read(self, buf, cap, _):
        if not self.pending:
            self.pending = _text(sys.stdin.readline())
        chunk, self.pending = self.pending[:cap - 1], self.pending[cap - 1:]
        if not chunk:
            return -1
        C.memmove(buf, chunk + b"\0", len(chunk) + 1)
        return len(chunk)

    def _encode_args(self, args, kwargs):
        data = bytearray(struct.pack("<I", len(args)))
        for a in args:
            _encode(a, data, self)
        data += struct.pack("<I", len(kwargs))
        for k, v in kwargs.items():
            k = _text(k)
            data += struct.pack("<I", len(k)) + k
            _encode(v, data, self)
        return bytes(data)

    def _host(self, _, number, args, alen, out, olen):
        """Called by the engine when the program calls a Python function."""
        try:
            raw = C.string_at(args, alen)

            def run():   # on the caller's thread
                try:
                    values, pos = [], 4
                    for _ in range(struct.unpack_from("<I", raw, 0)[0]):
                        value, pos = _decode(raw, pos, self)
                        values.append(value)
                    result = bytearray()
                    _encode(self.callbacks[number](*values), result, self)
                    return 0, bytes(result)
                except BaseException as e:
                    self.failure = e
                    if isinstance(e, PrismError):   # from a nested call: do not stack prefixes
                        text = re.sub(r"^RuntimeError \(line \d+\): ", "", str(e).split("\n")[0])
                    else:
                        text = "Python %s: %s" % (type(e).__name__, e)
                    return 1, text.encode("utf-8", "replace")[:390]

            status, payload = _worker.callback(run)
            out[0] = _copy(payload)
            olen[0] = len(payload)
            return status
        except BaseException as e:   # never let an exception reach ctypes: it would look like success
            self.failure = e
            return 1

    def invoke(self, target, args=None, kwargs=None):
        """target: a name or a function number; args None reads the value of a name."""
        data = None if args is None else self._encode_args(args, kwargs or {})

        def go():
            while self.dropped:
                _lib.prism_drop(self.vm, self.dropped.pop())
            out, n = C.c_void_p(), C.c_size_t()
            if data is None:
                r = _lib.prism_get(self.vm, _text(target), C.byref(out), C.byref(n))
            elif isinstance(target, int):
                r = _lib.prism_call_value(self.vm, target, data, len(data), C.byref(out), C.byref(n))
            else:
                r = _lib.prism_call(self.vm, _text(target), data, len(data), C.byref(out), C.byref(n))
            dead = (C.c_uint32 * 256)()
            while True:
                count = _lib.prism_host_dead(self.vm, dead, 256)
                for i in range(count):
                    self.callbacks.pop(dead[i], None)
                if count < 256:
                    break
            _check(r)
            try:
                return C.string_at(out, n.value)
            finally:
                _lib.prism_release(out)

        try:
            raw = _worker.run(go)
        except PrismError as e:
            failure, self.failure = self.failure, None
            if failure is not None:
                if not isinstance(failure, Exception):   # KeyboardInterrupt, SystemExit
                    raise failure
                if isinstance(failure, PrismError):
                    if str(failure).split("\n")[0].split(": ", 1)[-1] in str(e):
                        raise failure   # the innermost error, with its own line
                elif "Python %s" % type(failure).__name__ in str(e):
                    raise e from failure
            raise
        failure, self.failure = self.failure, None
        if failure is not None and not isinstance(failure, Exception):
            raise failure
        value = _decode(raw, 0, self)[0]
        if isinstance(value, PrismError):
            raise value
        return value

    def names(self):
        def go():
            p = _lib.prism_names(self.vm)
            try:
                return C.string_at(p).decode("utf-8", "replace").split()
            finally:
                _lib.prism_release(p)

        return _worker.run(go)

    def __del__(self):
        vm = getattr(self, "vm", None)
        if vm and _worker.pid == os.getpid() and not sys.is_finalizing():
            _worker.jobs.put((lambda: _lib.prism_free(vm), None))


class PrismModule(types.ModuleType):
    """A loaded .pr file: its top-level functions and values are attributes."""

    def __getattr__(self, name):
        vm = self.__dict__.get("_prism_vm")
        if name == "__all__" and vm is not None:   # for `from calc import *`
            return [n for n in vm.names() if n.isidentifier() and not n.startswith("_")]
        if vm is None or name.startswith("__") or name not in vm.names():
            raise AttributeError("module %r has no attribute %r" % (self.__name__, name))
        value = vm.invoke(name)
        if not isinstance(value, PrismFunction):
            return value

        def call(*args, **kwargs):
            return vm.invoke(name, args, kwargs)

        call.__name__ = call.__qualname__ = name
        call.__module__ = self.__name__
        call._prism_ref = (vm, name)
        self.__dict__[name] = call   # next access is a plain attribute
        return call

    def __dir__(self):
        vm = self.__dict__.get("_prism_vm")
        return sorted(set(self.__dict__) | set(vm.names() if vm else ()))


def load(path, name=None, files=None, memory_mb=None, http=False, server=False, native=None):
    """Load a .pr file by path.

    Everything outside the program is off by default.
    files: folder that file.* may access; http: allow http.get/post/...; server: allow http.listen/serve;
    native: folder with native modules (.so, not sandboxed); memory_mb: memory limit (default 256).
    """
    path = os.fspath(path)
    module = PrismModule(name or os.path.splitext(os.path.basename(path))[0])
    module.__file__ = os.path.abspath(path)
    module._prism_vm = _VM(path, files, memory_mb, http, server, native)
    return module


# ---------------------------------------------------------------- import hook
class _Loader(importlib.abc.Loader):
    def __init__(self, path):
        self.path = path

    def create_module(self, spec):
        return PrismModule(spec.name)

    def exec_module(self, module):
        old = module.__dict__.get("_prism_vm")
        if old is not None:   # importlib.reload: forget the cached functions
            for name in old.names():
                module.__dict__.pop(name, None)
        module._prism_vm = _VM(self.path, **_defaults)


class _Finder(importlib.abc.MetaPathFinder):
    def find_spec(self, fullname, path=None, target=None):
        file = fullname.rpartition(".")[2] + ".pr"
        for d in (sys.path if path is None else path):
            p = os.path.join(d or os.getcwd(), file)
            if os.path.isfile(p):
                spec = importlib.util.spec_from_loader(fullname, _Loader(p), origin=p)
                spec.has_location = True
                return spec
        return None


if not any(type(f).__name__ == "_Finder" and type(f).__module__ == __name__ for f in sys.meta_path):
    sys.meta_path.append(_Finder())   # after the standard finders: a .py file with the same name wins
