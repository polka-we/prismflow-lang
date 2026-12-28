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
import os
import queue
import shutil
import struct
import subprocess
import sys
import threading
import types
from decimal import Decimal

__all__ = ["load", "PrismError"]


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
    ]:
        f = getattr(lib, name)
        f.restype, f.argtypes = res, args
    return lib


_lib = _open_library()


# ---------------------------------------------------------------- one thread with a deep stack runs all Prism code
# (deep recursion works from any caller thread, and the engine is never entered twice at once)
class _Worker:
    def __init__(self):
        self.pid = None
        self.thread = None
        self.lock = threading.Lock()
        self.depth = 0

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
    def _loop(jobs):
        while True:
            fn, box, done = jobs.get()
            try:
                box.append((True, fn()))
            except BaseException as e:
                box.append((False, e))
            if done is not None:
                done.release()
            fn = box = done = None

    def run(self, fn):
        if threading.current_thread() is self.thread:
            return fn()
        with self.lock:
            if self.pid != os.getpid():   # first use, or a forked child
                self._start()
        box, done = [], threading.Lock()
        done.acquire()
        self.jobs.put((fn, box, done))
        done.acquire()   # released by the worker
        ok, value = box.pop()
        if ok:
            return value
        try:
            raise value
        finally:
            value = None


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


def _encode(v, out, depth=0):
    if depth > 200:
        raise ValueError("argument is nested too deeply (does it contain itself?)")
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
            _encode(x, out, depth + 1)
    elif isinstance(v, dict):
        out += b"o" + struct.pack("<I", len(v))
        for k, x in v.items():
            if not isinstance(k, str):
                raise TypeError("dict keys must be str to become a Prismflow object, got %s" % type(k).__name__)
            k = _text(k)
            out += struct.pack("<I", len(k)) + k
            _encode(x, out, depth + 1)
    else:
        raise TypeError("cannot pass %s to Prismflow" % type(v).__name__)


class _Function:
    """Marker for a function inside a returned value."""


def _decode(buf, pos):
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
        return _Function, pos
    n = struct.unpack_from("<I", buf, pos)[0]
    pos += 4
    if tag == b"a":
        items = []
        for _ in range(n):
            x, pos = _decode(buf, pos)
            items.append(x)
        return items, pos
    if tag == b"o":
        d = {}
        for _ in range(n):
            kl = struct.unpack_from("<I", buf, pos)[0]
            pos += 4
            k = buf[pos:pos + kl].decode("utf-8", "surrogateescape")
            d[k], pos = _decode(buf, pos + kl)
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


def _has_function(v):
    if v is _Function:
        return True
    if isinstance(v, list):
        return any(map(_has_function, v))
    if isinstance(v, dict):
        return any(map(_has_function, v.values()))
    return False


# ---------------------------------------------------------------- one VM per .pr file
def _check(r):
    if not r.ok:
        raise PrismError(r.message.decode("utf-8", "replace"), r.line)


class _VM:
    def __init__(self, path, files=None, memory_mb=None):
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

    def invoke(self, name, args=None):
        data = None
        if args is not None:
            data = bytearray(struct.pack("<I", len(args)))
            for a in args:
                _encode(a, data)
            data = bytes(data)

        def go():
            out, n = C.c_void_p(), C.c_size_t()
            if data is None:
                r = _lib.prism_get(self.vm, _text(name), C.byref(out), C.byref(n))
            else:
                r = _lib.prism_call(self.vm, _text(name), data, len(data), C.byref(out), C.byref(n))
            _check(r)
            try:
                return C.string_at(out, n.value)
            finally:
                _lib.prism_release(out)

        value = _decode(_worker.run(go), 0)[0]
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
            _worker.jobs.put((lambda: _lib.prism_free(vm), [], None))


class PrismModule(types.ModuleType):
    """A loaded .pr file: its top-level functions and values are attributes."""

    def __getattr__(self, name):
        vm = self.__dict__.get("_prism_vm")
        if vm is None or name.startswith("__") or name not in vm.names():
            raise AttributeError("module %r has no attribute %r" % (self.__name__, name))
        value = vm.invoke(name)
        if value is _Function:
            def call(*args):
                result = vm.invoke(name, args)
                if _has_function(result):
                    raise TypeError("%s returned a function; functions cannot be passed to Python yet" % name)
                return result

            call.__name__ = call.__qualname__ = name
            call.__module__ = self.__name__
            self.__dict__[name] = call   # next access is a plain attribute
            return call
        if _has_function(value):
            raise TypeError("%r contains functions; they cannot be passed to Python yet" % name)
        return value

    def __dir__(self):
        vm = self.__dict__.get("_prism_vm")
        return sorted(set(self.__dict__) | set(vm.names() if vm else ()))


def load(path, name=None, files=None, memory_mb=None):
    """Load a .pr file by path.

    files: folder that file.* may access (off by default); memory_mb: memory limit (default 256).
    """
    path = os.fspath(path)
    module = PrismModule(name or os.path.splitext(os.path.basename(path))[0])
    module.__file__ = os.path.abspath(path)
    module._prism_vm = _VM(path, files, memory_mb)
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
        module._prism_vm = _VM(self.path)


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
