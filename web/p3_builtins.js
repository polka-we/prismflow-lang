/* ===== Prism: встроенные функции и методы ===== */
const nat = (name, fn) => new Native(name, fn);
const parseIntStr = s => { const t = s.trim(); return /^[+-]?\d+$/.test(t) ? BigInt(t) : new PError('"' + s + '" is not a valid int'); };
const parseFloatStr = s => { const t = s.trim(); if (!/^[+-]?(\d+\.?\d*|\.\d+)$/.test(t)) return new PError('"' + s + '" is not a valid float'); return DEC.prec > 0 ? decParse(t) : parseFloat(t); };
/* type, str, put, putln есть у любого значения, в том числе у none и error */
const isUniversal = (o, name) => (o === null || (o instanceof PError && !(o.ex && Object.prototype.hasOwnProperty.call(o.ex, name)))) && (name === 'type' || name === 'str' || name === 'put' || name === 'putln');
const REN_DEFS = {keep: ['filter', 3], fmap: ['flat_map', 3], part: ['partition', 3], fold: ['reduce', 3], has: ['contains', 3], pos: ['index_of', 3], rpos: ['last_index_of', 3], rev: ['reverse', 3], uniq: ['unique', 3], enum: ['enumerate', 3], wnds: ['window', 3], by: ['group_by', 3], list: ['to_list', 3], obj: ['to_obj', 1], ins: ['insert', 3], padl: ['pad_left', 2], padr: ['pad_right', 2], cap: ['capitalize', 2], cut: ['split_once', 2], starts: ['starts_with', 2], ends: ['ends_with', 2], unpref: ['strip_prefix', 2], unsuf: ['strip_suffix', 2], re_full: ['matches_re', 2], re_has: ['contains_re', 2], re_find: ['find_re', 2], re_all: ['find_all_re', 2], re_sub: ['replace_re', 2], re_split: ['split_re', 2], discard: ['remove_value', 1], del: ['remove', 2], on_error: ['catch_error', 15], unjson: ['json', 2], grow: ['expand', 3], grow1: ['expand_once', 3], bfs: ['expand_bfs', 3], bfs1: ['expand_bfs_once', 3], takew: ['take_while', 3], dropw: ['skip_while', 3], cnt: ['count', 3], interp: ['interpret', 2], alpha: ['is_alpha', 2], digit: ['is_digit', 2], repl: ['replace', 2], _cat: ['concat', 3], b64: ['base64', 8], freq: ['_freq', 3]};   // новое имя → [внутреннее имя, маски получателей: 1 массив/поток, 2 строка, 4 объект, 8 прочее]
const GONE_DEFS = {cat: 1, filter: 3, select: 3, sel: 3, where: 3, wh: 3, whr: 3, reverse: 3, unique: 3, enumerate: 3, window: 3, group_by: 3, group: 3, to_list: 3, to_obj: 3, insert: 3, pad_left: 2, pad_right: 2, capitalize: 2, split_once: 2, starts_with: 2, ends_with: 2, strip_prefix: 2, strip_suffix: 2, matches_re: 2, contains_re: 2, find_re: 2, find_all_re: 2, replace_re: 2, split_re: 2, remove_value: 3, rem_val: 3, contains: 3, index_of: 3, last_index_of: 3, flat_map: 3, partition: 3, reduce: 3, min_by: 3, max_by: 3, repeat: 3, len: 3, idx: 3, last_idx: 3, rem: 7, remove: 3, to_int: 15, to_float: 15, to_string: 15, to_number: 15, json: 2, catch_error: 15, expand: 3, expand_once: 3, expand_bfs: 3, expand_bfs_once: 3, take_while: 3, skip_while: 3, drop_while: 3, count: 3, count_by: 3, interpret: 2, is_alpha: 2, is_digit: 2, replace: 2, concat: 3, base64: 8, chunks: 3, deepcopy: 15, changes: 15, windows: 3};   // старые имена, убранные из языка (остаются функции пользователя и глобальные функции)
const GONE_ONLY = new Set(Object.keys(GONE_DEFS).filter(k => !Object.prototype.hasOwnProperty.call(REN_DEFS, k)));
/* x.nodes - все объекты дерева в порядке обхода в глубину; x.rewrite(f) - новое дерево, f применяется снизу вверх */
const treeDeep = (d, what) => { if (d > 2000) throw new PrismError(what + ': the tree is too deep or refers to itself'); };
function treeNodes(root) {
  const out = [];
  const rec = (v, d) => {
    if (!Array.isArray(v) && !isPlain(v)) return;
    treeDeep(d, 'nodes');
    if (!Array.isArray(v)) out.push(v);
    for (const x of Object.values(v)) rec(x, d + 1);
  };
  rec(root, 0);
  return out;
}
function treeRewrite(self, root, a, n) {
  if (a.length !== 1 || !(a[0] instanceof Closure || a[0] instanceof Native || a[0] instanceof TypeDef)) throw self.err('x.rewrite(f) needs one function', n);
  const g = self.fn1(a[0], n);
  const rec = (v, d) => {
    if (!Array.isArray(v) && !isPlain(v)) return v;
    treeDeep(d, 'rewrite');
    if (Array.isArray(v)) return v.map(x => rec(x, d + 1));
    const o = {}; for (const k of Object.keys(v)) o[k] = rec(v[k], d + 1);
    return g(tagLike(v, o));
  };
  return rec(root, 0);
}
const ARR_METHODS = ['all', 'any', 'avg', 'chunk', 'count', 'concat', 'cycle', 'enumerate', 'expand', 'expand_bfs', 'expand_bfs_once', 'expand_once', 'filter', 'find', 'first', 'flat', 'flat_map', 'group_by', 'map', 'max_by', 'min_by', 'nodes', 'rewrite', 'par', 'partition', 'reduce', 'repeat', 'scan', 'skip', 'skip_while', 'sort', 'sum', 'take', 'take_while', 'to_list', 'to_obj', 'unique', 'window', 'zip', 'contains', 'copy', 'dcopy', 'index_of', 'insert', 'join', 'last', 'len', 'max', 'min', 'pop', 'remove', 'remove_value', 'reverse'];
const STR_METHODS = ['sort', 'contains_re', 'find_all_re', 'find_re', 'matches_re', 'replace_re', 'split_re', 'capitalize', 'center', 'chars', 'contains', 'count', 'ends_with', 'first', 'index_of', 'insert', 'interpret', 'is_alpha', 'is_digit', 'json', 'last', 'last_index_of', 'len', 'lines', 'lower', 'pad_left', 'pad_right', 'remove', 'repeat', 'replace', 'reverse', 'skip', 'split', 'split_once', 'starts_with', 'strip_prefix', 'strip_suffix', 'take', 'to_float', 'to_int', 'to_number', 'trim', 'upper'];
const NUM_METHODS = ['to_string', 'to_int', 'to_float'];
const METHOD_NAMES = new Set([...ARR_METHODS, ...STR_METHODS, ...Object.keys(REN_DEFS)].filter(k => !GONE_ONLY.has(k)));
function visName(o, name, env) {   // → [имя для поиска, убрано ли]
  const rm = (Array.isArray(o) || o instanceof Stream) ? 1 : typeof o === 'string' ? 2 : (o && typeof o === 'object' && !(o instanceof PError) && !(o instanceof Closure) && !(o instanceof Native) && !(o instanceof Uint8Array)) ? 4 : 8;
  const hasOwn = Object.prototype.hasOwnProperty;
  if (hasOwn.call(REN_DEFS, name)) {
    const d = REN_DEFS[name]; if (!(d[1] & rm) || rm === 4) return [name, false];
    const b = env && env.lookup(name); if (b && b.v instanceof Closure) return [name, false];
    return [d[0], false];
  }
  if (hasOwn.call(GONE_DEFS, name) && (GONE_DEFS[name] & rm) && rm !== 4) return [name, true];
  return [name, false];
}
const ARR_ONLY = new Set(['copy', 'dcopy', 'len', 'last', 'reverse', 'contains', 'index_of', 'join', 'min', 'max', 'pop', 'remove', 'remove_value', 'insert']);
const LAZY = new Set(['map', 'filter', 'take', 'skip', 'take_while', 'skip_while', 'zip', 'flat', 'enumerate']);

Object.assign(Interp.prototype, {
  setupGlobals() {
    const g = this.globals, self = this;
    const def = (name, fn) => g.vars.set(name, { v: nat(name, fn), mut: false });
    // put / putln: значения через пробел; возвращают единственный аргумент (удобно посреди цепочки), иначе none
    const putImpl = (a, nl) => {
      const txt = a.map(str).join(' ');
      if (nl) {
        const k = ++self.lines;
        if (k > self.maxLines) throw new PrismError('output limit exceeded (' + self.maxLines + ' lines)');
        const pre = self.wbuf || ''; self.wbuf = '';
        if (k > (self.opts.skip || 0)) self.opts.print(self.opts.partial ? crShow(pre + txt) : pre + txt);
      } else {   /* незаконченная строка копится всегда: при повторном проходе она собирается заново */
        self.wbuf = (self.wbuf || '') + txt;
        if (self.opts.partial) {
          self.wbuf = crPack(self.wbuf);
          const t = Date.now(); if (t - (self.partAt || 0) > 60 && self.lines >= (self.opts.skip || 0)) { self.partAt = t; self.opts.partial(crShow(self.wbuf)); }
        }
      }
      return a.length === 1 ? a[0] : null;
    };
    def('put', a => putImpl(a, false));
    def('putln', a => putImpl(a, true));
    def('assert', a => {
      if (a.length < 1 || a.length > 2) throw new PrismError('assert(cond, message): expected 1 or 2 arguments');
      if (typeof a[0] !== 'boolean') throw new PrismError('assert(cond): cond must be bool, got ' + typeOf(a[0]));
      if (a[0]) return null;
      throw new PrismError(a.length === 2 ? 'assertion failed: ' + str(a[1]) : 'assertion failed');
    });
    def('assert_eq', a => {
      if (a.length < 2 || a.length > 3) throw new PrismError('assert_eq(a, b, message): expected 2 or 3 arguments');
      if (eq(a[0], a[1])) return null;
      throw new PrismError('assertion failed: ' + (a.length === 3 ? str(a[2]) + ' (left: ' + repr(a[0]) + ', right: ' + repr(a[1]) + ')' : 'left: ' + repr(a[0]) + ', right: ' + repr(a[1])));
    });
    def('bytes', a => {
      if (a.length !== 1) throw new PrismError('bytes(x) takes one argument: a string (its UTF-8 bytes), an array of ints 0..255, a length, or bytes');
      let v = a[0];
      if (v instanceof Uint8Array) return v;
      if (typeof v === 'string') return new TextEncoder().encode(v);
      if (typeof v === 'bigint') { if (v < 0n || v > 268435456n) throw new PrismError('bytes(n): n must be in 0..268435456'); return new Uint8Array(Number(v)); }
      if (v instanceof Stream) v = Array.from(v);
      if (Array.isArray(v)) {
        const r = new Uint8Array(v.length);
        v.forEach((x, i) => { if (typeof x !== 'bigint' || x < 0n || x > 255n) throw new PrismError('bytes([...]): item ' + i + ' must be an int in 0..255 (got ' + (typeof x === 'bigint' ? String(x) : typeOf(x)) + ')'); r[i] = Number(x); });
        return r;
      }
      throw new PrismError('bytes(x): cannot make bytes from ' + typeOf(v));
    });
    def('unhex', a => {
      if (a.length !== 1 || typeof a[0] !== 'string') throw new PrismError('unhex(text): text must be a string of hex digits (spaces are ignored)');
      const t = a[0].replace(/[ \n\t\r]/g, '');
      if (/[^0-9a-fA-F]/.test(t)) return new PError('unhex: not a hex digit');
      if (t.length % 2) return new PError('unhex: odd number of hex digits');
      const r = new Uint8Array(t.length / 2); for (let i = 0; i < r.length; i++) r[i] = parseInt(t.substr(i * 2, 2), 16); return r;
    });
    def('unb64', a => {
      if (a.length !== 1 || typeof a[0] !== 'string') throw new PrismError('unb64(text): text must be a string');
      const t = a[0].replace(/[ \n\t\r]/g, '').replace(/-/g, '+').replace(/_/g, '/');
      const m = /^([A-Za-z0-9+/]*)(={0,2})$/.exec(t); if (!m) return new PError('unb64: invalid character');
      const bin = atob(m[1]); const r = new Uint8Array(bin.length); for (let i = 0; i < bin.length; i++) r[i] = bin.charCodeAt(i); return r;
    });
    def('bytes_from_int', a => {
      if (a.length < 2 || a.length > 3 || typeof a[0] !== 'bigint' || typeof a[1] !== 'bigint' || a[1] < 1n || a[1] > 8n) throw new PrismError('bytes_from_int(value, size[, "big"]): value is an int, size is 1..8');
      const big = a.length === 3 && a[2] === 'big'; const sz = Number(a[1]); let u = BigInt.asUintN(64, a[0]); const r = new Uint8Array(sz);
      for (let i = 0; i < sz; i++) { r[big ? sz - 1 - i : i] = Number(u & 255n); u >>= 8n; } return r;
    });
    def('doc', a => {
      if (a.length !== 1) throw new PrismError('doc(f) takes one argument: a function or a type');
      const f = a[0]; let nm = null;
      if (f instanceof Closure) nm = f.name || null; else if (f instanceof TypeDef) nm = f.name; else if (typeof f === 'string') nm = f; else if (!(f instanceof Native)) throw new PrismError('doc(f): expected a function or a type, got ' + typeOf(f));
      const t = nm && self.docs ? self.docs.get(nm) : undefined; return t === undefined ? null : t;
    });
    def('dbg', a => {   // dbg(x) / dbg(label, x): в консоль (stderr), возвращает x
      if (a.length < 1 || a.length > 2) throw new PrismError('dbg(x) or dbg(label, x) takes one or two arguments');
      const t = (a.length === 2 ? (typeof a[0] === 'string' ? a[0] : repr(a[0])) + ': ' : '') + repr(a[a.length - 1]);
      (self.opts.err || console.error)('[dbg] ' + t); return a[a.length - 1];
    });
    self.mkRange = (s, e, st) => {
      const stream = new Stream(function* () { if (st > 0n) for (let i = s; e === null || i < e; i += st) yield i; else for (let i = s; e === null || i > e; i += st) yield i; });
      stream.range = { s, e, st };
      return stream;
    };
    def('range', a => {
      const nums = a.map(x => { x = ci(x); if (typeof x !== 'bigint') throw new PrismError('range: expected int, got ' + typeOf(x) + (typeof x === 'number' ? '' : '')); return x; });
      let s = 0n, e, st = 1n;
      if (nums.length === 1) e = nums[0]; else if (nums.length === 2) { s = nums[0]; e = nums[1]; } else if (nums.length === 3) { s = nums[0]; e = nums[1]; st = nums[2]; }
      else throw new PrismError('range takes 1 to 3 arguments');
      if (st === 0n) throw new PrismError('range: step cannot be 0');
      return self.mkRange(s, e, st);
    });
    def('crange', a => {   /* crange(b) = 1..b, crange(a, b), crange(a, b, step) — включая конец */
      if (a.length < 1 || a.length > 3) throw new PrismError('crange takes 1 to 3 arguments');
      const v = a.map(x => { const y = ci(x); if (typeof y !== 'bigint') throw new PrismError('crange: expected int, got ' + typeOf(x)); return y; });
      const lo = a.length === 1 ? 1n : v[0], hi = a.length === 1 ? v[0] : v[1], st = a.length === 3 ? v[2] : 1n;
      if (st === 0n) throw new PrismError('crange: step cannot be 0');
      return self.mkRange(lo, st > 0n ? hi + 1n : hi - 1n, st);
    });
    def('desc', () => { throw new PrismError('desc is only a marker: use it as .sort(desc) or .sort(key, desc)'); });
    def('#', a => { const v = a[0]; if (typeof v === 'string') return BigInt(sLen(v)); if (v instanceof Uint8Array) return BigInt(v.length); if (Array.isArray(v)) return BigInt(v.length); if (v instanceof Stream) { const r = v.range; if (r && r.e !== null) { const d = r.st > 0n ? r.e - r.s : r.s - r.e, k = r.st > 0n ? r.st : -r.st; return d > 0n ? (d + k - 1n) / k : 0n; } return BigInt(Array.from(v).length); } if (isPlain(v)) return BigInt(Object.keys(v).length); throw new PrismError('len: not supported for ' + typeOf(v)); });
    def('str', a => {
      if (a.length > 1 && typeof a[0] === 'bigint') { if (typeof a[1] !== 'bigint' || a[1] < 2n || a[1] > 36n) throw new PrismError('str(n, base): base must be int in 2..36'); return a[0].toString(Number(a[1])); }
      return str(a[0]);
    });
    def('num', a => {   // строка → целое или дробное по тексту; число остаётся как есть
      const v = a[0];
      if (typeof v === 'bigint' || typeof v === 'number' || v instanceof Dec) return v;
      if (typeof v !== 'string') throw new PrismError('num(): cannot convert ' + typeOf(v));
      const m = self.getMember0(v, 'to_number', null, self.globals);
      return m.fn([]);
    });
    def('type', a => typeOf(a[0]));
    def('error', a => new PError(a.length ? str(a[0]) : 'error'));
    def('from', a => self.loadModule(a[0], null));
    const m1 = (name, fi, ff, fd) => def(name, a => {
      const v = a[0];
      if (v instanceof Dec) { if (fd) return fd(v); return ff(Number(v)); }
      if (fd && DEC.prec > 0 && (typeof v === 'bigint' || typeof v === 'number') && name === 'sqrt') return fd(toDec(v));
      if (typeof v === 'bigint') return fi(v);
      if (typeof v === 'number') return ff(v);
      throw new PrismError(name + ': expected number, got ' + typeOf(v));
    });
    const toI = x => { if (!Number.isFinite(x)) throw new PrismError('cannot convert ' + fmtFloat(x) + ' to int'); return BigInt(x); };
    m1('abs', v => (v < 0n ? -v : v), Math.abs, decAbs);
    m1('sqrt', v => Math.sqrt(Number(v)), Math.sqrt, decSqrt);
    m1('floor', v => v, x => toI(Math.floor(x)), d => decInt(d, 'floor'));
    m1('ceil', v => v, x => toI(Math.ceil(x)), d => decInt(d, 'ceil'));
    m1('round', v => v, x => toI(Math.round(x)), d => decInt(d, 'round'));
    { const r0 = g.vars.get('round').v.fn;
      g.vars.get('round').v = nat('round', a => {
        if (a.length < 2) return r0(a);
        if (a[0] instanceof Dec) { if (typeof a[1] !== 'bigint' || a[1] < 0n || a[1] > 1000n) throw new PrismError('round(x, n): n must be an int in 0..1000'); return decRoundDigits(a[0], Number(a[1])); }
        if (!isNum(a[0]) || typeof a[1] !== 'bigint' || a[1] < 0n || a[1] > 15n) throw new PrismError('round(x, n): x must be a number and n an int in 0..15');
        if (typeof a[0] === 'bigint') return a[0];
        const p = Math.pow(10, Number(a[1])), x = a[0];
        return Number.isFinite(x) ? Math.sign(x) * Math.floor(Math.abs(x) * p + 0.5) / p : x;
      }); }
    const mf = (name, f) => def(name, a => { if (a.length !== 1 || !isNum(a[0])) throw new PrismError(name + ': expected one number, got ' + (a.length === 1 ? typeOf(a[0]) : a.length + ' arguments')); return f(Number(a[0])); });
    mf('sin', Math.sin); mf('cos', Math.cos); mf('tan', Math.tan); mf('atan', Math.atan); mf('asin', Math.asin); mf('acos', Math.acos); mf('exp', Math.exp); mf('log2', Math.log2); mf('log10', Math.log10);
    def('log', a => { if (!a.length || a.length > 2 || !a.every(isNum)) throw new PrismError('log(x) or log(x, base) requires numbers'); return a.length === 1 ? Math.log(Number(a[0])) : Math.log(Number(a[0])) / Math.log(Number(a[1])); });
    def('atan2', a => { if (a.length !== 2 || !a.every(isNum)) throw new PrismError('atan2(y, x) requires two numbers'); return Math.atan2(Number(a[0]), Number(a[1])); });
    g.vars.set('pi', { v: Math.PI, mut: false });
    def('pow', a => {
      if ((a.length !== 2 && a.length !== 3) || !a.every(isNum)) throw new PrismError('pow(a, b) or pow(a, b, mod) requires numbers');
      if (a.length === 3) {
        if (!a.every(x => typeof x === 'bigint')) throw new PrismError('pow(a, b, mod) requires ints');
        let [b, e, m] = a; if (m === 0n) return new PError('division by zero'); if (e < 0n) throw new PrismError('pow(a, b, mod): b must be >= 0');
        let r = 1n; b = ((b % m) + m) % m;
        while (e > 0n) { if (e & 1n) r = (r * b) % m; e >>= 1n; b = (b * b) % m; }
        return ((r % m) + m) % m;
      }
      return self.arith('**', a[0], a[1], null);
    });
    const glArgs = (a, nm) => {
      if (a.length === 1 && Array.isArray(a[0])) a = a[0];
      if (a.length < 1) throw new PrismError(nm + ' needs at least one int');
      if (!a.every(x => typeof x === 'bigint')) throw new PrismError(nm + ' requires ints');
      return a.map(x => x < 0n ? -x : x);
    };
    const gcd2 = (x, y) => { while (y !== 0n) [x, y] = [y, x % y]; return x; };
    def('fact', a => {
      if (a.length !== 1 || typeof a[0] !== 'bigint') throw new PrismError('fact(n) requires an int');
      const n = a[0];
      if (n < 0n) return new PError('factorial of a negative number');
      if (n > 40000000n) throw new PrismError('fact: n too large');
      const prod = (lo, hi) => { if (hi - lo < 8n) { let r = lo; for (let k = lo + 1n; k <= hi; k++) r *= k; return r; } const mid = (lo + hi) / 2n; return prod(lo, mid) * prod(mid + 1n, hi); };
      return n < 2n ? 1n : prod(2n, n);
    });
    def('gcd', a => glArgs(a, 'gcd').reduce(gcd2));
    def('lcm', a => glArgs(a, 'lcm').reduce((x, y) => (x === 0n || y === 0n) ? 0n : x / gcd2(x, y) * y));
    def('divmod', a => {
      if (a.length !== 2 || !a.every(x => typeof x === 'bigint')) throw new PrismError('divmod(a, b) requires two ints');
      const [x, y] = a; if (y === 0n) return new PError('division by zero');
      let q = x / y; if ((x % y !== 0n) && ((x < 0n) !== (y < 0n))) q -= 1n;
      return [q, x - q * y];
    });
    def('sum', a => { const xs = a.length === 1 && (Array.isArray(a[0]) || a[0] instanceof Stream) ? a[0] : null; if (!xs) throw new PrismError('sum(xs) requires an array or stream, got ' + (a.length === 1 ? typeOf(a[0]) : a.length + ' arguments')); let s = 0n; for (const x of xs) s = self.add(s, x, null); return s; });
    def('ord', a => { if (typeof a[0] !== 'string' || sLen(a[0]) !== 1) throw new PrismError('ord(c) requires a one-character string'); return BigInt(a[0].codePointAt(0)); });
    def('chr', a => { if (typeof a[0] !== 'bigint' || a[0] < 0n || a[0] > 0x10FFFFn || (a[0] >= 0xD800n && a[0] <= 0xDFFFn)) throw new PrismError('chr(n) requires a valid code point'); return String.fromCodePoint(Number(a[0])); });
    const mm = (name, sign) => def(name, a => {
      const xs = a.length === 1 && (Array.isArray(a[0]) || a[0] instanceof Stream) ? Array.from(a[0]) : a;
      if (!xs.length) return null;
      if (typeof xs[0] === 'string') {
        return xs.reduce((m, x) => { if (typeof x !== 'string') throw new PrismError(name + ': cannot compare string and ' + typeOf(x)); return sign * self.order(x, m) > 0 ? x : m; });
      }
      if (xs.some(x => !isNum(x))) throw new PrismError(name + ': expected number, got ' + typeOf(xs.find(x => !isNum(x))));
      return xs.reduce((m, x) => (sign * self.order(x, m) > 0 ? x : m));
    });
    mm('min', -1); mm('max', 1);
    def('div', a => {
      if (a.length !== 2 || !isNum(a[0]) || !isNum(a[1])) throw new PrismError('div(a, b) requires two numbers');
      const [x, y] = a;
      if (typeof x === 'bigint' && typeof y === 'bigint') { if (y === 0n) return new PError('division by zero'); let q = x / y; if ((x % y !== 0n) && ((x < 0n) !== (y < 0n))) q -= 1n; return q; }
      if (Number(y) === 0) return new PError('division by zero');
      return toI(Math.floor(Number(x) / Number(y)));
    });
    def('int', a => {
      const v = a[0];
      if (typeof v === 'bigint') return v;
      if (v instanceof Dec) return decInt(v, 'trunc');
      if (typeof v === 'number') return Number.isFinite(v) ? BigInt(Math.trunc(v)) : new PError('cannot convert ' + fmtFloat(v) + ' to int');
      if (typeof v === 'string') {
        if (a.length > 1) {
          const b = a[1]; if (typeof b !== 'bigint' || b < 2n || b > 36n) throw new PrismError('int(s, base): base must be int in 2..36');
          const t = v.trim().toLowerCase(), m = /^([+-]?)([0-9a-z]+)$/.exec(t), base = Number(b);
          const ok = m && [...m[2]].every(ch => parseInt(ch, 36) < base);
          if (!ok) return new PError('"' + v + '" is not a valid int');
          let r = 0n; for (const ch of m[2]) r = r * b + BigInt(parseInt(ch, 36));
          return m[1] === '-' ? -r : r;
        }
        return parseIntStr(v);
      }
      if (typeof v === 'boolean') return v ? 1n : 0n;
      throw new PrismError('int(): cannot convert ' + typeOf(v));
    });
    def('float', a => {
      const v = a[0];
      if (DEC.prec > 0) { /* при включённой precision float — десятичное число */
        if (isNum(v)) return toDec(v);
        if (typeof v === 'string') { const d = decParse(v); return d === null ? parseFloatStr(v) : d; }
      }
      if (isNum(v)) return Number(v);
      if (typeof v === 'string') return parseFloatStr(v);
      throw new PrismError('float(): cannot convert ' + typeOf(v));
    });
    def('dec', a => {   /* dec(x) или dec(x, n): точное десятичное число, при n — округление до n знаков */
      if (!a.length || a.length > 2) throw new PrismError('dec(x) or dec(x, digits) takes one or two arguments');
      if (typeof a[0] !== 'string' && !isNum(a[0]) && typeof a[0] !== 'boolean') throw new PrismError('dec(): cannot convert ' + typeOf(a[0]));
      let d = typeof a[0] === 'string' ? decParse(a[0]) : toDec(a[0]);
      if (d === null) return new PError('"' + a[0] + '" is not a valid number');
      if (!(d instanceof Dec)) return d;
      if (a.length === 2) { if (typeof a[1] !== 'bigint' || a[1] < 0n || a[1] > 1000n) throw new PrismError('dec(x, digits): digits must be an int in 0..1000'); d = decRoundDigits(d, Number(a[1])); }
      return d;
    });
    def('prec', a => {   /* precision(n): n знаков после запятой для всех дробных чисел; 0 — обычный double; precision() — текущее значение */
      if (!a.length) return BigInt(DEC.prec);
      if (a.length !== 1 || typeof a[0] !== 'bigint' || a[0] < 0n || a[0] > 1000n) throw new PrismError('prec(n): n must be an int in 0..1000');
      DEC.prec = Number(a[0]); return null;
    });
    let seed = (self.opts.seed || 0x9e3779b9) >>> 0;
    const next32 = () => { seed = (seed + 0x6D2B79F5) >>> 0; let t = seed; t = Math.imul(t ^ (t >>> 15), t | 1); t ^= t + Math.imul(t ^ (t >>> 7), t | 61); return (t ^ (t >>> 14)) >>> 0; };
    def('rand', a => {
      if (!a.length) return next32() / 4294967296;
      if (a.length !== 2) throw new PrismError('rand() gives a float from 0 to 1, rand(a, b) an int from a to b');
      const [lo, hi] = a; if (typeof lo !== 'bigint' || typeof hi !== 'bigint') throw new PrismError('rand(a, b): a and b must be ints');
      if (lo > hi) throw new PrismError('rand(a, b): a must not be greater than b');
      const span = hi - lo + 1n; let max = 1n, x = 0n; while (max < span) { max <<= 32n; x = (x << 32n) | BigInt(next32()); }
      const lim = max - max % span; while (x >= lim) { x = 0n; for (let m = 1n; m < max; m <<= 32n) x = (x << 32n) | BigInt(next32()); }
      return lo + x % span;
    });
    /* есть ли ещё строка ввода; если её нет и ввод не закрыт (eof:false) - программа ждёт пользователя */
    const more = () => { if (self.opts.interactive) self.endLine(); if (self.opts.live) return self.liveMore(); if (self.stdinPos < self.stdin.length) return true; if (self.opts.eof === false) throw new NeedInput(); return false; };
    g.vars.set('time', { v: self.makeTime(), mut: false });

    /* ---- JSON, file, http: доступ даёт хост (opts.fs / opts.http), по умолчанию выключено; ошибки — значениями error(...) ---- */
    const jsonParse = text => {
      let i = 0; const n = text.length; let bad = null;
      const fail = m => { if (!bad) bad = 'invalid JSON at position ' + i + ': ' + m; return null; };
      const ws = () => { while (i < n && ' \n\t\r'.includes(text[i])) i++; };
      const val = depth => {
        ws(); if (bad) return null;
        if (depth > 200) return fail('nesting too deep');
        if (i >= n) return fail('unexpected end');
        const c = text[i];
        if (c === '{') {
          const o = {}; i++; ws(); if (text[i] === '}') { i++; return o; }
          for (;;) {
            ws(); if (text[i] !== '"') return fail('expected string key');
            const k = str1(); if (bad) return null; ws();
            if (text[i] !== ':') return fail("expected ':'"); i++;
            const v = val(depth + 1); if (bad) return null; o[k] = v; ws();
            if (text[i] === ',') { i++; continue; } if (text[i] === '}') { i++; return o; }
            return fail("expected ',' or '}'");
          }
        }
        if (c === '[') {
          const a = []; i++; ws(); if (text[i] === ']') { i++; return a; }
          for (;;) {
            const v = val(depth + 1); if (bad) return null; a.push(v); ws();
            if (text[i] === ',') { i++; continue; } if (text[i] === ']') { i++; return a; }
            return fail("expected ',' or ']'");
          }
        }
        if (c === '"') return str1();
        if (text.startsWith('true', i)) { i += 4; return true; }
        if (text.startsWith('false', i)) { i += 5; return false; }
        if (text.startsWith('null', i)) { i += 4; return null; }
        if (c === '-' || (c >= '0' && c <= '9')) {
          const m = /^-?\d+(\.\d+)?([eE][+-]?\d+)?/.exec(text.slice(i, i + 400));
          if (!m || /^-?\d+\.(?!\d)/.test(m[0])) return fail('bad number');
          const lit = m[0], isf = m[1] !== undefined || m[2] !== undefined; i += lit.length;
          if (!isf) return BigInt(lit);
          if (DEC.prec > 0) return decParse(lit);
          return parseFloat(lit);
        }
        return fail('unexpected character');
      };
      const str1 = () => {
        let out = ''; i++;
        for (;;) {
          if (i >= n) return fail('unterminated string');
          const c = text[i++];
          if (c === '"') return out;
          if (c < ' ') { i--; return fail('control character in string'); }
          if (c !== '\\') { out += c; continue; }
          if (i >= n) return fail('bad escape');
          const e = text[i++];
          if ('"\\/'.includes(e)) out += e;
          else if (e === 'b') out += '\b'; else if (e === 'f') out += '\f'; else if (e === 'n') out += '\n'; else if (e === 'r') out += '\r'; else if (e === 't') out += '\t';
          else if (e === 'u') { const h = text.slice(i, i + 4); if (!/^[0-9a-fA-F]{4}$/.test(h)) return fail('bad \\u escape'); i += 4; out += String.fromCharCode(parseInt(h, 16)); }
          else { i--; return fail('bad escape'); }
        }
      };
      const v = val(0); if (!bad) { ws(); if (i < n) fail('extra data after value'); }
      return bad ? new PError(bad) : v;
    };
    self.jsonParse = jsonParse;
    const jsonStr = (v, depth, ind) => {
      if (depth > 200) throw new PError('json_str: nesting too deep (cyclic data?)');
      const nl = lv => ind ? '\n' + ' '.repeat(ind * lv) : '';
      if (v === null) return 'null'; if (typeof v === 'boolean') return v ? 'true' : 'false';
      if (typeof v === 'bigint') return v.toString(); if (v instanceof Dec) return decStr(v);
      if (typeof v === 'number') { if (!Number.isFinite(v)) throw new PError('json_str: cannot encode inf/nan'); return fmtFloat(v); }
      if (typeof v === 'string') return JSON.stringify(v);
      if (Array.isArray(v)) return '[' + v.map((x, i) => nl(depth + 1) + jsonStr(x, depth + 1, ind)).join(',') + (v.length ? nl(depth) : '') + ']';
      if (isPlain(v)) { const ks = Object.keys(v); return '{' + ks.map(k => nl(depth + 1) + JSON.stringify(k) + ':' + (ind ? ' ' : '') + jsonStr(v[k], depth + 1, ind)).join(',') + (ks.length ? nl(depth) : '') + '}'; }
      throw new PError('json_str: cannot encode ' + typeOf(v));
    };
    def('json', a => {
      if (a.length < 1 || a.length > 2) throw new PrismError('json_str(x[, indent]) takes one or two arguments');
      let ind = 0;
      if (a.length === 2) { if (typeof a[1] !== 'bigint' || a[1] < 0n || a[1] > 8n) throw new PrismError('json_str: indent must be an int 0..8'); ind = Number(a[1]); }
      try { return jsonStr(a[0], 0, ind); } catch (e) { if (e instanceof PError) return e; throw e; }
    });
    const csvSep = (a, fn) => {
      if (a.length < 2) return ',';
      if (typeof a[1] !== 'string' || [...a[1]].length !== 1 || new TextEncoder().encode(a[1]).length !== 1) throw new PrismError(fn + ': the separator must be a one-character string');
      if (a[1] === '"' || a[1] === '\n' || a[1] === '\r') throw new PrismError(fn + ': bad separator');
      return a[1];
    };
    const csvRows = (t, sep, fn) => {
      const rows = []; let row = [], f = '', i = 0, any = false; const L = t.length;
      while (i < L) {
        const c = t[i];
        if (c === '"' && f === '' && !any) {
          any = true; i++; let closed = false;
          while (i < L) { if (t[i] === '"') { if (t[i + 1] === '"') { f += '"'; i += 2; continue; } i++; closed = true; break; } f += t[i++]; }
          if (!closed) return new PError(fn + ': unterminated quote');
          if (i < L && t[i] !== sep && t[i] !== '\n' && t[i] !== '\r') return new PError(fn + ': unexpected character after a closing quote');
          continue;
        }
        if (c === sep) { row.push(f); f = ''; any = false; i++; continue; }
        if (c === '\n' || c === '\r') { row.push(f); f = ''; any = false; rows.push(row); row = []; if (c === '\r' && t[i + 1] === '\n') i++; i++; continue; }
        f += c; i++;
      }
      if (f !== '' || row.length > 0 || any) { row.push(f); rows.push(row); }
      return rows;
    };
    def('uncsv', a => {
      if (a.length < 1 || a.length > 2 || typeof a[0] !== 'string') throw new PrismError('uncsv(text[, sep]): text must be a string');
      return csvRows(a[0], csvSep(a, 'uncsv'), 'uncsv');
    });
    def('csvobj', a => {
      if (a.length < 1 || a.length > 2 || typeof a[0] !== 'string') throw new PrismError('csvobj(text[, sep]): text must be a string');
      const rows = csvRows(a[0], csvSep(a, 'csvobj'), 'csvobj'); if (rows instanceof PError) return rows;
      const out = []; if (!rows.length) return out; const head = rows[0];
      for (let i = 1; i < rows.length; i++) {
        const r = rows[i];
        if (r.length === 1 && r.length !== head.length && r[0] === '') continue;
        if (r.length !== head.length) return new PError('csvobj: row ' + (i + 1) + ' has ' + r.length + ' fields, the header has ' + head.length);
        const o = {}; head.forEach((k, j) => { o[k] = r[j]; }); out.push(o);
      }
      return out;
    });
    def('csv', a => {
      if (a.length < 1 || a.length > 2 || !Array.isArray(a[0])) throw new PrismError('csv(rows[, sep]): rows must be an array of arrays or of objects');
      const sep = csvSep(a, 'csv'), rows = a[0];
      const cell = v => {
        const t = typeof v === 'string' ? v : v === null ? '' : repr(v);
        return /["\n\r]/.test(t) || t.includes(sep) ? '"' + t.replace(/"/g, '""') + '"' : t;
      };
      let out = ''; const head = rows.length && isPlain(rows[0]) ? Object.keys(rows[0]) : null;
      if (head) out += head.map(cell).join(sep) + '\n';
      rows.forEach((r, i) => {
        if (head) { if (!isPlain(r)) throw new PrismError('csv: row ' + (i + 1) + ' is not an object like the first row'); out += head.map(k => cell(Object.prototype.hasOwnProperty.call(r, k) ? r[k] : null)).join(sep) + '\n'; }
        else { if (!Array.isArray(r)) throw new PrismError('csv: row ' + (i + 1) + ' must be an array'); out += r.map(cell).join(sep) + '\n'; }
      });
      return out;
    });
    const pathOk = p => { if (!p || /^[\/\\]/.test(p) || /^.:/.test(p) || p.includes('\0')) return false; return !p.split(/[\/\\]/).includes('..'); };
    const fsCall = (fn, a, op, nargs) => {
      if (a.length < 1 || typeof a[0] !== 'string') throw new PrismError(fn + ': path must be a string');
      const fs = self.opts.fs; if (!fs) return new PError('file access is disabled');
      if (!pathOk(a[0])) return new PError(fn + ': path "' + a[0] + '" is outside the allowed folder');
      try { const r = op(fs, a[0]); return r === undefined ? null : r; }
      catch (e) { if (e instanceof PrismError || e instanceof NeedInput) throw e; return new PError(fn + ': ' + (e && e.message || e) + ' ("' + a[0] + '")'); }
    };
    const linesOf = t => { if (t instanceof PError) return t; const r = t.split('\n'); if (r.length && r[r.length - 1] === '') r.pop(); return r.map(l => l.endsWith('\r') ? l.slice(0, -1) : l); };
    const wr = (fn, mode) => a => {
      if (a.length !== 2 || typeof a[1] !== 'string') throw new PrismError(fn + '(path, text): text must be a string');
      return fsCall(fn, a, (fs, p) => fs.write(p, a[1], mode));
    };
    const fileObj = {
      read: nat('file.read', a => fsCall('file.read', a, (fs, p) => fs.read(p))),
      lines: nat('file.lines', a => linesOf(fsCall('file.lines', a, (fs, p) => fs.read(p)))),
      write: nat('file.write', wr('file.write', 'w')),
      append: nat('file.append', wr('file.append', 'a')),
      write_lines: nat('file.write_lines', a => {
        if (a.length !== 2 || (!Array.isArray(a[1]) && !(a[1] instanceof Stream))) throw new PrismError('file.write_lines(path, lines): lines must be an array or stream');
        const text = Array.from(a[1]).map(x => (typeof x === 'string' ? x : repr(x)) + '\n').join('');
        return fsCall('file.write_lines', a, (fs, p) => fs.write(p, text, 'w'));
      }),
      exists: nat('file.exists', a => fsCall('file.exists', a, (fs, p) => !!fs.exists(p))),
      delete: nat('file.delete', a => fsCall('file.delete', a, (fs, p) => fs.remove(p))),
      list: nat('file.list', a => fsCall('file.list', a.length ? a : ['.'], (fs, p) => fs.list(p).slice().sort()))
    };
    g.vars.set('file', { v: fileObj, mut: false });
    const hdrStr = (h, fn) => {
      if (h === undefined || h === null) return {};
      if (!isPlain(h)) throw new PrismError(fn + ': headers must be an object like [name: "value"]');
      const o = {}; for (const k of Object.keys(h)) { if (typeof h[k] !== 'string') throw new PrismError(fn + ': header values must be strings'); o[k.replace(/_/g, '-')] = h[k]; }
      return o;
    };
    const httpDo = (fn, method, url, headers, body, timeout) => {
      if (!self.opts.http) return new PError('http is disabled');
      if (!/^https?:\/\//.test(url)) return new PError(fn + ': url must start with http:// or https://');
      let r;
      try { r = self.opts.http(method, url, headers, body, timeout); }
      catch (e) { if (e instanceof PrismError || e instanceof NeedInput) throw e; return new PError(fn + ': ' + (e && e.message || e), { kind: 'HttpError', status: 0n, ok: false, body: '', headers: {}, url }); }
      const h = {}; for (const k of Object.keys(r.headers || {})) h[k.toLowerCase().replace(/-/g, '_')] = String(r.headers[k]);
      if (r.status >= 400) return new PError(fn + ': HTTP ' + r.status, { kind: 'HttpError', status: BigInt(r.status), ok: false, body: String(r.body == null ? '' : r.body), headers: h, url });
      return { status: BigInt(r.status), ok: true, body: String(r.body), headers: h };
    };
    const nobody = (fn, method) => a => {
      if (a.length < 1 || a.length > 2 || typeof a[0] !== 'string') throw new PrismError(fn + '(url[, headers]): url must be a string');
      return httpDo(fn, method, a[0], hdrStr(a[1], fn), null, 30000);
    };
    const withbody = (fn, method) => a => {
      if (a.length < 2 || a.length > 3 || typeof a[0] !== 'string' || typeof a[1] !== 'string') throw new PrismError(fn + '(url, body[, headers]): url and body must be strings (use json_str(x) for objects)');
      return httpDo(fn, method, a[0], hdrStr(a[2], fn), a[1], 30000);
    };
    /* ---- серверные помощники: ответы, маршруты, куки. Сам сервер (listen/serve/WebSocket) есть только в C-движке ---- */
    const REASON = { 100: 'Continue', 101: 'Switching Protocols', 200: 'OK', 201: 'Created', 202: 'Accepted', 204: 'No Content', 206: 'Partial Content', 301: 'Moved Permanently', 302: 'Found', 303: 'See Other', 304: 'Not Modified', 307: 'Temporary Redirect', 308: 'Permanent Redirect', 400: 'Bad Request', 401: 'Unauthorized', 403: 'Forbidden', 404: 'Not Found', 405: 'Method Not Allowed', 408: 'Request Timeout', 409: 'Conflict', 410: 'Gone', 411: 'Length Required', 413: 'Payload Too Large', 414: 'URI Too Long', 415: 'Unsupported Media Type', 422: 'Unprocessable Entity', 426: 'Upgrade Required', 429: 'Too Many Requests', 431: 'Request Header Fields Too Large', 500: 'Internal Server Error', 501: 'Not Implemented', 502: 'Bad Gateway', 503: 'Service Unavailable', 505: 'HTTP Version Not Supported' };
    const reason = st => REASON[st] || (st >= 500 ? 'Server Error' : st >= 400 ? 'Client Error' : st >= 300 ? 'Redirect' : st >= 200 ? 'OK' : 'Status');
    const mkresp = (status, ctype, body) => { const h = {}; if (ctype) h.content_type = ctype; return { status: BigInt(status), headers: h, body }; };
    const argStatus = (fn, a, idx, dflt) => {
      if (a.length <= idx || a[idx] === null) return dflt;
      if (typeof a[idx] !== 'bigint' || a[idx] < 100n || a[idx] > 599n) throw new PrismError(fn + ': status must be an integer 100..599');
      return Number(a[idx]);
    };
    const noBreak = (fn, t) => { if (/[\r\n\0]/.test(t)) throw new PrismError(fn + ': header text must not contain a line break'); };
    const TXT = 'text/plain; charset=utf-8';
    const srvNA = fn => nat(fn, () => new PError(fn + ': a web server is not available in the browser; run the program with the C engine: prismflow --serve program.pr'));
    const urlDec = (t, plus) => {
      const bytes = []; const enc = new TextEncoder();
      for (let i = 0; i < t.length; i++) {
        if (t[i] === '%' && i + 2 < t.length + 0 && /^[0-9a-fA-F]{2}$/.test(t.substr(i + 1, 2))) { bytes.push(parseInt(t.substr(i + 1, 2), 16)); i += 2; }
        else if (plus && t[i] === '+') bytes.push(32);
        else for (const b of enc.encode(t[i] >= '\ud800' && t[i] <= '\udbff' ? t.substr(i++, 2) : t[i])) bytes.push(b);
      }
      return new TextDecoder().decode(new Uint8Array(bytes));
    };
    const routeMatch = (req, pat) => {   /* {ok, pathonly, params} */
      if (!isPlain(req) || typeof req.method !== 'string' || typeof req.path !== 'string') throw new PrismError('route: first argument is not a request');
      let pp = pat, mok = true;
      if (pat[0] !== '/' && pat[0] !== '*') {
        const sp = pat.indexOf(' '); if (sp < 0) throw new PrismError('route: pattern "' + pat.slice(0, 60) + '" must be "/path" or "METHOD /path"');
        mok = false;
        for (const m of pat.slice(0, sp).split('|')) if (m === 'ANY' || m === req.method || (m === 'GET' && req.method === 'HEAD')) mok = true;
        pp = pat.slice(sp + 1).replace(/^ +/, '');
      }
      let rp = req.path; if (rp.length > 1 && rp.endsWith('/')) rp = rp.slice(0, -1);
      while (pp.length > 1 && pp.endsWith('/')) pp = pp.slice(0, -1);
      const ps = pp.split('/'), rs = rp.split('/'), params = {}; let ok = true;
      for (let i = 1; i < ps.length && ok; i++) {
        const seg = ps[i];
        if (seg[0] === '*') { params[seg.length > 1 ? seg.slice(1) : 'rest'] = rs.slice(i).join('/'); rs.length = i; break; }
        if (i >= rs.length) { ok = false; break; }
        if (seg[0] === ':') { if (rs[i] === '') ok = false; else params[seg.slice(1)] = rs[i]; }
        else if (seg !== rs[i]) ok = false;
      }
      if (ok && rs.length > ps.length && !(ps.length > 1 && ps[ps.length - 1][0] === '*')) ok = false;
      return { ok: ok && mok, pathonly: ok && !mok, params };
    };
    const cookieFn = a => {
      if (a.length < 2 || a.length > 3 || typeof a[0] !== 'string' || typeof a[1] !== 'string') throw new PrismError('http.cookie(name, value[, options]): name and value are strings');
      if (!/^[A-Za-z0-9!#$%&'*+\-.^_`|~]+$/.test(a[0])) throw new PrismError('http.cookie: bad cookie name');
      if (/[\x00-\x20",;\\\x7f-￿]/.test(a[1])) throw new PrismError('http.cookie: the value has characters not allowed in a cookie (use http.url_encode)');
      let r = a[0] + '=' + a[1], hasp = false;
      if (a.length === 3) {
        if (!isPlain(a[2])) throw new PrismError('http.cookie: options must be an object');
        for (const k of Object.keys(a[2])) {
          const v = a[2][k];
          if (k === 'max_age' && typeof v === 'bigint') r += '; Max-Age=' + v;
          else if ((k === 'path' || k === 'domain') && typeof v === 'string') { noBreak('http.cookie', v); if (v.includes(';')) throw new PrismError('http.cookie: bad ' + k); r += '; ' + (k === 'path' ? 'Path=' : 'Domain=') + v; if (k === 'path') hasp = true; }
          else if (k === 'http_only' && typeof v === 'boolean') { if (v) r += '; HttpOnly'; }
          else if (k === 'secure' && typeof v === 'boolean') { if (v) r += '; Secure'; }
          else if (k === 'same_site' && (v === 'Lax' || v === 'Strict' || v === 'None')) r += '; SameSite=' + v;
          else throw new PrismError("http.cookie: bad option '" + k + '\' (max_age, path, domain, http_only, secure, same_site: "Lax"/"Strict"/"None")');
        }
      }
      return hasp ? r : r + '; Path=/';
    };
    const statusFn = a => {
      if (a.length < 1 || a.length > 2) throw new PrismError('http.status(code[, text])');
      const st = argStatus('http.status', a, 0, 200);
      if (a.length === 2 && typeof a[1] !== 'string') throw new PrismError('http.status(code, text): text must be a string');
      if (a.length === 2) return mkresp(st, TXT, a[1]);
      return st === 204 || st === 304 ? mkresp(st, null, '') : mkresp(st, TXT, st + ' ' + reason(st) + '\n');
    };
    const routeFn = a => {
      if (a.length !== 2 || !isPlain(a[0]) || typeof a[1] !== 'string') throw new PrismError('req.route(pattern): pattern is a string like "GET /users/:id"');
      const r = routeMatch(a[0], a[1]); return r.ok ? r.params : null;
    };
    const dispatchFn = a => {
      if (a.length !== 2 || !isPlain(a[0]) || (!isPlain(a[1]) && !Array.isArray(a[1]))) throw new PrismError('req.dispatch(routes): routes is an object ["GET /": handler] or an array of [pattern, handler] pairs');
      const routes = isPlain(a[1]) ? Object.keys(a[1]).map(k => [k, a[1][k]]) : a[1].map((pr, i) => {
        if (!Array.isArray(pr) || pr.length !== 2 || typeof pr[0] !== 'string') throw new PrismError('req.dispatch: route ' + (i + 1) + ' must be a [pattern, handler] pair');
        return pr;
      });
      let allow = [];
      for (const [pat, fn] of routes) {
        if (!(fn instanceof Closure || fn instanceof Native)) throw new PrismError('req.dispatch: handler for "' + pat.slice(0, 60) + '" is not a function');
        const r = routeMatch(a[0], pat);
        if (r.ok) { a[0].params = r.params; return this.callFn(fn, [a[0]], false, 0); }
        if (r.pathonly) { const sp = pat.indexOf(' '); if (sp > 0) allow.push(pat.slice(0, sp)); }
      }
      if (allow.length) { const r = statusFn([405n]); r.headers.allow = allow.join(', '); return r; }
      return statusFn([404n]);
    };
    g.vars.set('route', { v: nat('route', routeFn), mut: false });
    g.vars.set('dispatch', { v: nat('dispatch', dispatchFn), mut: false });
    const serverHelpers = {
      listen: srvNA('http.listen'), serve: srvNA('http.serve'),
      text: nat('http.text', a => { if (a.length < 1 || a.length > 2 || typeof a[0] !== 'string') throw new PrismError('http.text(text[, status]): text must be a string'); return mkresp(argStatus('http.text', a, 1, 200), TXT, a[0]); }),
      html: nat('http.html', a => { if (a.length < 1 || a.length > 2 || typeof a[0] !== 'string') throw new PrismError('http.html(html[, status]): html must be a string'); return mkresp(argStatus('http.html', a, 1, 200), 'text/html; charset=utf-8', a[0]); }),
      json: nat('http.json', a => {
        if (a.length < 1 || a.length > 2) throw new PrismError('http.json(value[, status]) takes a value and an optional status');
        let t; try { t = jsonStr(a[0], 0); } catch (e) { if (e instanceof PError) return new PError('http.json: ' + e.message.replace(/^json_str: /, '')); throw e; }
        return mkresp(argStatus('http.json', a, 1, 200), 'application/json; charset=utf-8', t);
      }),
      redirect: nat('http.redirect', a => {
        if (a.length < 1 || a.length > 2 || typeof a[0] !== 'string') throw new PrismError('http.redirect(url[, status]): url must be a string');
        noBreak('http.redirect', a[0]);
        const r = mkresp(argStatus('http.redirect', a, 1, 302), TXT, 'Redirecting to ' + a[0] + '\n'); r.headers.location = a[0]; return r;
      }),
      status: nat('http.status', statusFn),
      cookie: nat('http.cookie', cookieFn),
      url_encode: nat('http.url_encode', a => { if (a.length !== 1 || typeof a[0] !== 'string') throw new PrismError('http.url_encode(text): text must be a string'); return Array.from(new TextEncoder().encode(a[0])).map(b => /[A-Za-z0-9\-_.~]/.test(String.fromCharCode(b)) ? String.fromCharCode(b) : '%' + b.toString(16).toUpperCase().padStart(2, '0')).join(''); }),
      url_decode: nat('http.url_decode', a => { if (a.length !== 1 || typeof a[0] !== 'string') throw new PrismError('http.url_decode(text): text must be a string'); return urlDec(a[0], true); })
    };
    g.vars.set('http', { v: {
      ...serverHelpers,
      get: nat('http.get', nobody('http.get', 'GET')), delete: nat('http.delete', nobody('http.delete', 'DELETE')),
      post: nat('http.post', withbody('http.post', 'POST')), put: nat('http.put', withbody('http.put', 'PUT')),
      request: nat('http.request', a => {
        if (a.length !== 1 || !isPlain(a[0])) throw new PrismError('http.request(options): options must be an object [method:, url:, headers:, body:, timeout:]');
        const o = a[0]; let method = 'GET', url = null, body = null, hv, timeout = 30000;
        for (const k of Object.keys(o)) {
          const v = o[k];
          if (k === 'method' && typeof v === 'string') method = v; else if (k === 'url' && typeof v === 'string') url = v;
          else if (k === 'body' && typeof v === 'string') body = v; else if (k === 'headers') hv = v;
          else if (k === 'timeout' && typeof v === 'bigint' && v > 0n) timeout = Number(v > 600000n ? 600000n : v);
          else throw new PrismError("http.request: bad option '" + k + "' (method, url, headers, body, timeout; strings, timeout int ms)");
        }
        if (url === null) throw new PrismError('http.request: url is required');
        return httpDo('http.request', method, url, hdrStr(hv, 'http.request'), body, timeout);
      })
    }, mut: false });
    const reqOne = word => { if (!more()) return null; const l = self.stdin[self.stdinPos++]; return word ? l.trim() : parseIntStr(l); };
    const reqMany = (a, word) => {
      if (!a.length) return reqOne(word);
      if (typeof a[0] !== 'bigint' || a[0] < 0n) throw new PrismError('request.' + (word ? 'word' : 'int') + '(n): n must be a non-negative integer');
      const r = []; for (let i = 0n; i < a[0]; i++) { const v = reqOne(word); if (v === null) break; r.push(v); }
      return r;
    };
    const reqBinding = {
      v: {
        line: nat('line', () => (more() ? self.stdin[self.stdinPos++] : null)),
        lines: nat('lines', () => new Stream(function* () { while (more()) yield self.stdin[self.stdinPos++]; }, true)),
        words: nat('words', () => new Stream(function* () { while (more()) for (const w of self.stdin[self.stdinPos++].split(/\s+/)) if (w) yield w; }, true)),
        ints: nat('ints', () => new Stream(function* () {
          while (more()) for (const w of self.stdin[self.stdinPos++].split(/\s+/)) {
            if (!w) continue; const v = parseIntStr(w);
            if (v instanceof PError) throw new PrismError('request.ints(): invalid integer "' + w + '"');
            yield v;
          }
        }, true)),
        int: nat('req.int', a => reqMany(a, false)),
        word: nat('req.word', a => reqMany(a, true))
      }, mut: false
    };
    g.vars.set('request', reqBinding); g.vars.set('req', reqBinding);
    {
      const isNode = typeof process !== 'undefined' && process.versions && process.versions.node;
      const osn = isNode ? ({ linux: 'linux', darwin: 'macos', win32: 'windows' })[process.platform] || 'unknown' : 'browser';
      g.vars.set('system', { v: {
        version: '0.26.0', engine: 'js', os: osn, sandbox: false, testing: !!self.opts.test,
        env: nat('env', a => { if (a.length !== 1 || typeof a[0] !== 'string') throw new PrismError('system.env(name) needs a string'); const x = isNode ? process.env[a[0]] : undefined; return x === undefined ? null : x; })
      }, mut: false });
    }
  },

  /* быстрый вызов лямбды с одним параметром: окружение переиспользуется, пока его не захватило замыкание */
  fn1(f, n) {
    if (f instanceof Closure && !f.clauses && !f.async && !f.isBlock && f.params.length === 1 && f.params[0].k === 'id') {
      const pn = f.params[0].name, body = f.body, fenv = f.env;
      let env = null, busy = false;
      return x => {
        if (busy) return this.callFn(f, [x], false, n);
        if (env === null || env.cap) { env = new Env(fenv, false); env.vars.set(pn, { v: x, mut: true, param: true, frozenRef: false }); }
        else { const vm = env.vars; vm.clear(1); const b = vm.v[0]; b.v = x; b.mut = true; b.param = true; b.frozenRef = false; b.w = undefined; }
        busy = true;
        try { return this.ev(body, env); } finally { busy = false; }
      };
    }
    if (f instanceof Closure && !f.clauses && f.params.length >= 2) {   /* (a, b) -> … над элементом-парой: массив раскладывается по параметрам */
      return x => (Array.isArray(x) && x.length === f.params.length ? this.callFn(f, x, false, n) : this.callFn(f, [x], false, n));
    }
    return x => this.callFn(f, [x], false, n);
  },
  pred1(f, n) {
    const g = this.fn1(f, n);
    return x => { const r = g(x); if (typeof r !== 'boolean') throw this.err('predicate must return bool, got ' + typeOf(r) + ' ' + repr(r), n); return r; };
  },
  pred(f, x, n) {
    const r = this.callFn(f, f instanceof Closure && !f.clauses && Array.isArray(x) && f.params.length >= 2 && x.length === f.params.length ? x : [x], false, n);
    if (typeof r !== 'boolean') throw this.err('predicate must return bool, got ' + typeOf(r) + ' ' + repr(r), n);
    return r;
  },
  cmpFor(key, n) {
    return (a, b) => {
      const x = key ? this.callFn(key, [a], false, n) : a, y = key ? this.callFn(key, [b], false, n) : b;
      const r = this.order(x, y);
      if (r === null) throw this.err('cannot compare ' + typeOf(x) + ' and ' + typeOf(y) + ' while sorting', n);
      return r;
    };
  },
  fromStream(f, x0) {
    const self = this;
    return new Stream(function* () { let x = x0; for (;;) { yield x; x = self.callFn(f, [x], false, null); } }, true);
  },

  /* o.f(args) для функции f из области видимости: то же, что f(o, args) */
  ufcs(o, name, n, env) {
    const b = env && env.lookup(name === 'or' ? '_or' : name);
    if (!b || !(b.v instanceof Closure || b.v instanceof Native)) return null;
    const recvMut = n && n.obj ? this.isMutPath(n.obj, env) : true;
    return nat(name, a => this.callFn(b.v, [o, ...a], false, n, [recvMut]));
  },
  getMember(o, name, n, env) {
    if (isUniversal(o, name)) { const u = this.ufcs(o, name, n, env); if (u) return u; }
    if (o instanceof WatchStream) return this.watchMember(o, name, n);
    { const [vn, gone] = visName(o, name, env);
      if (gone) { const u = this.ufcs(o, name, n, env); if (u) return u; throw this.noMethod(typeOf(o), name, [], env, n); }
      name = vn; }
    if (Array.isArray(o) || typeof o === 'string' || o instanceof Stream) {
      const isF = x => x instanceof Closure || x instanceof Native || x instanceof TypeDef;
      const sub = (v, nm, a) => this.getMember0(v, nm, n, env).fn(a);
      if (typeof o === 'string' && (name === 'min' || name === 'max')) return nat(name, a => (a.length ? sub(o, name === 'min' ? 'min_by' : 'max_by', a) : sub(sub(o, 'chars', []), name, [])));
      if (name === 'min' || name === 'max' || name === 'sum' || name === 'avg' || name === 'count' || name === 'sort') {
        const base = this.getMember0(o, name, n, env);
        if (base instanceof Native) return new Native(base.name, a => {
          if (a.length === 1 && isF(a[0])) {
            if (name === 'min' || name === 'max') return sub(o, name === 'min' ? 'min_by' : 'max_by', a);
            if (name === 'sum' || name === 'avg') return sub(sub(o, 'map', a), name, []);
            if (name === 'count' && typeof o === 'string') return sub(sub(o, 'chars', []), 'count', a);
          }
          if (name === 'sort' && a.length && a[a.length - 1] instanceof Native && a[a.length - 1].name === 'desc') {   /* по убыванию, равные остаются в исходном порядке */
            return sub(sub(sub(o, 'reverse', []), 'sort', a.slice(0, -1)), 'reverse', []);
          }
          return base.fn(a);
        });
      }
      if (name === 'to_obj' && !(typeof o === 'string')) return nat(name, () => {
        const out = {};
        for (const x of o) { if (!Array.isArray(x) || x.length !== 2) throw this.err('to_obj expects pairs [key, value], got ' + typeOf(x), n); out[String(x[0])] = x[1]; }
        return out;
      });
    }
    const r = this.getMember0(o, name, n, env);
    if (r instanceof Native) {
      const NEED_IT = { map: 1, filter: 1, take_while: 1, skip_while: 1, zip: 1, find: 1, any: 1, all: 1, group_by: 1, reduce: 1, contains: 1, index_of: 1 };
      const NEED_STR = { contains: 1, starts_with: 1, ends_with: 1, index_of: 1, replace: 2 };
      const need = typeof o === 'string' ? NEED_STR[name] : (Array.isArray(o) || o instanceof Stream) ? (name === 'contains' || name === 'index_of' ? (Array.isArray(o) ? 1 : 0) : NEED_IT[name]) : 0;
      if (need) { const f = r.fn; return new Native(r.name, a => { if (a.length < need) throw this.err('.' + name + ': missing arguments', n); return f(a); }); }
    }
    return r;
  },
  /* регулярные выражения (см. p27_regex.js): matches_re contains_re find_re find_all_re replace_re split_re */
  rxMethod(s, name, a, n) {
    const want = name === 'replace_re' ? 2 : 1;
    if (a.length < want) throw this.err('.' + name + ': missing arguments', n);
    if (typeof a[0] !== 'string') throw this.err('.' + name + '(pattern) needs a string pattern, got ' + typeOf(a[0]), n);
    let rx;
    try { rx = Rx.compile(a[0]); } catch (e) { if (e instanceof Rx.RxError) return new PError('invalid pattern: ' + e.message); throw e; }
    const chars = Array.from(s), cps = chars.map(ch => ch.codePointAt(0)), len = cps.length;
    const cut = (i, j) => chars.slice(i, j).join('');
    const gstr = (sl, g) => (sl[2 * g] >= 0 ? cut(sl[2 * g], sl[2 * g + 1]) : null);
    const mobj = sl => {
      const groups = [], named = {};
      for (let i = 1; i <= rx.ngroups; i++) { groups.push(gstr(sl, i)); if (rx.names[i]) named[rx.names[i]] = gstr(sl, i); }
      return { text: gstr(sl, 0), start: BigInt(sl[0]), end: BigInt(sl[1]), groups, named };
    };
    const all = () => {
      const out = []; let from = 0;
      while (from <= len) {
        const sl = Rx.search(rx, cps, from, 0);
        if (!sl) break;
        out.push(sl.slice()); from = sl[1];
        if (sl[1] === sl[0]) { if (from >= len) break; from++; }
      }
      return out;
    };
    try {
      switch (name) {
        case 'matches_re': return Rx.search(rx, cps, 0, 1) !== null;
        case 'contains_re': return Rx.search(rx, cps, 0, 0) !== null;
        case 'find_re': { const sl = Rx.search(rx, cps, 0, 0); return sl ? mobj(sl) : null; }
        case 'find_all_re': return all().map(mobj);
        case 'replace_re': {
          const rep = a[1];
          if (rep instanceof Closure || rep instanceof Native) {
            const ms = all(), objs = ms.map(mobj); let out = '', last = 0;
            ms.forEach((sl, i) => { out += cut(last, sl[0]) + str(this.callFn(rep, [objs[i]], false, n)); last = sl[1]; });
            return out + cut(last, len);
          }
          const t = Array.from(str(rep)), parts = []; let run = 0, i = 0;
          const isD = c => c >= '0' && c <= '9';
          while (i < t.length) {
            if (t[i] !== '$') { i++; continue; }
            if (i > run) parts.push(t.slice(run, i).join(''));
            let g = -1, adv = 0; const c1 = i + 1 < t.length ? t[i + 1] : '';
            if (c1 === '$') { parts.push('$'); i += 2; run = i; continue; }
            if (isD(c1)) {
              g = +c1; adv = 2; const c2 = i + 2 < t.length ? t[i + 2] : '';
              if (isD(c2) && g * 10 + +c2 <= rx.ngroups) { g = g * 10 + +c2; adv = 3; }
              if (g > rx.ngroups) return new PError('the replacement uses $' + g + ', but the pattern has only ' + rx.ngroups + ' group(s)');
            } else if (c1 === '{') {
              let j = i + 2; while (j < t.length && t[j] !== '}') j++;
              if (j >= t.length) return new PError('unterminated ${...} in the replacement');
              const nb = t.slice(i + 2, j).join('');
              if (nb.length === 0 || nb.length >= 80) return new PError('bad ${...} in the replacement');
              if (isD(nb[0])) { g = parseInt(nb, 10); if (g > rx.ngroups) return new PError('the replacement uses ${' + g + '}, but the pattern has only ' + rx.ngroups + ' group(s)'); }
              else { for (let q = 1; q <= rx.ngroups; q++) if (rx.names[q] === nb) g = q; if (g < 0) return new PError('the pattern has no group named "' + nb + '"'); }
              adv = j + 1 - i;
            } else { i++; continue; }
            parts.push(g); i += adv; run = i;
          }
          if (t.length > run) parts.push(t.slice(run).join(''));
          let out = '', last = 0;
          for (const sl of all()) {
            out += cut(last, sl[0]);
            for (const p of parts) { if (typeof p === 'string') out += p; else if (sl[2 * p] >= 0) out += cut(sl[2 * p], sl[2 * p + 1]); }
            last = sl[1];
          }
          return out + cut(last, len);
        }
        default: {   // split_re
          const out = []; let pos = 0, last = 0;
          for (;;) {
            const sl = Rx.search(rx, cps, pos, 0);
            if (!sl) break;
            const ms = sl[0], me = sl[1];
            if (me === ms) { if (ms >= len) break; if (ms === last) { pos = ms + 1; continue; } }
            out.push(cut(last, ms)); last = me; pos = me;
          }
          out.push(cut(last, len));
          return out;
        }
      }
    } catch (e) {
      if (e instanceof Rx.RxLimit) return new PError('pattern gave up: too many steps (it backtracks too much on this text)');
      throw e;
    }
  },
  catchHandler(a, n) {
    if (a.length !== 1 || !(a[0] instanceof Closure || a[0] instanceof Native)) throw this.err('.on_error(h) needs one function: h receives the error, e.g. risky.on_error(e -> 0)', n);
    return a[0];
  },
  /* защищённый вызов: [значение, true] или [значение-ошибка, false] */
  protCall(f, args, n) {
    const lc = this.loopcall;
    try { const r = this.callFn(f, args, false, n); return r instanceof PError ? [r, false] : [r, true]; }
    catch (e) {
      if (e instanceof LoopCtl || e instanceof NeedInput || e instanceof RetSig) throw e;
      this.loopcall = lc;
      if (e instanceof PrismError) return [new PError(e.message, { kind: e.kind === 'syntax' ? 'SyntaxError' : 'RuntimeError', line: BigInt(e.line || 0) }), false];
      if (e instanceof RangeError) return [new PError('maximum recursion depth exceeded', { kind: 'RecursionError', line: 0n }), false];
      throw e;
    }
  },
  getMember0(o, name, n, env) {
    if (o === null) throw this.err('cannot access ".' + name + '" of none', n);
    if (o instanceof HostObj) { const r = o.get(name, this, n); if ((r === undefined || r === null) && env) { const b = env.lookup(name); if (b && b.v instanceof Closure) return this.ufcs(o, name, n, env); } if (r === undefined) throw this.err(o.kind + ' has no field .' + name, n); return r; }
    if (o instanceof Uint8Array) return this.bytesMember(o, name, n, env);
    if (o instanceof Closure || o instanceof Native) {
      if (name === 'from') return nat('from', a => this.fromStream(o, a.length ? a[0] : null));
      if (name === 'catch_error') return nat(name, a => {
        const h = this.catchHandler(a, n);
        if (o instanceof Native && o.deferred) { const [r, ok] = this.protCall(o, [], n); return ok ? r : this.callFn(h, [r], false, n); }
        return nat(o.name || 'call', args => { const [r, ok] = this.protCall(o, args, n); return ok ? r : this.callFn(h, [r], false, n); });
      });
      const u = this.ufcs(o, name, n, env); if (u) return u;
      throw this.err('function has only .from(value) and .on_error(handler)', n);
    }
    if (o instanceof Stream) return this.iterMember(o, name, false, n, env) || (!ARR_ONLY.has(name) && this.ufcs(o, name, n, env)) || this.arrMember(Array.from(o), name, n, env, true);
    if (Array.isArray(o)) return this.iterMember(o, name, true, n, env) || this.arrMember(o, name, n, env, false);
    if (typeof o === 'string') return this.strMember(o, name, n, env);
    if (isNum(o)) {
      if (name === 'to_string') return nat(name, a => {
        if (a.length && typeof o === 'bigint') { if (typeof a[0] !== 'bigint' || a[0] < 2n || a[0] > 36n) throw this.err('to_string(base): base must be int in 2..36', n); return o.toString(Number(a[0])); }
        return str(o);
      });
      if (name === 'to_int') return nat(name, () => (typeof o === 'bigint' ? o : o instanceof Dec ? decInt(o, 'trunc') : Number.isFinite(o) ? BigInt(Math.trunc(o)) : new PError('cannot convert ' + fmtFloat(o) + ' to int')));
      if (name === 'to_float') return nat(name, () => (DEC.prec > 0 ? toDec(o) : Number(o)));
      if (name === 'fixed') return nat(name, a => {   // x.fixed(k): ровно k знаков после точки
        if (a.length !== 1) throw this.err('fixed(k) takes one argument', n);
        const k = ci(a[0]); if (typeof k !== 'bigint' || k < 0n || k > 40n) throw this.err('fixed(k): k must be an int from 0 to 40', n);
        if (typeof o === 'bigint') return String(o) + (k ? '.' + '0'.repeat(Number(k)) : '');
        return Number(o instanceof Dec ? o.toNumber ? o.toNumber() : Number(String(o)) : o).toFixed(Number(k));
      });
      const u = this.ufcs(o, name, n, env); if (u) return u;
      throw this.noMethod('number', name, NUM_METHODS, env, n);
    }
    if (typeof o === 'boolean') { const u = this.ufcs(o, name, n, env); if (u) return u; throw this.noMethod('bool', name, [], env, n); }
    if (o instanceof PError) {
      if (name === 'message') return o.message;
      if (name === 'or') return nat(name, a => { if (a.length !== 1) throw this.err('.or(default) needs one argument', n); return a[0]; });
      if (name === 'catch_error') return nat(name, a => this.callFn(this.catchHandler(a, n), [o], false, n));
      if (o.ex && Object.prototype.hasOwnProperty.call(o.ex, name)) return o.ex[name];
      return null;
    }
    if (Object.prototype.hasOwnProperty.call(o, name)) return o[name];
    if (o instanceof TypeDef) throw this.err('type ' + o.name + ' has no member .' + name, n);
    switch (name) {
      case 'nodes': return nat(name, () => treeNodes(o));
      case 'rewrite': return nat(name, a => treeRewrite(this, o, a, n));
      case 'keys': return nat(name, () => Object.keys(o));
      case 'values': return nat(name, () => Object.values(o));
      case 'items': return nat(name, () => Object.entries(o).map(([k, v]) => [k, v]));
      case 'mapv': case 'keepv': return nat(name, a => {
        if (a.length !== 1) throw this.err(name + '(f) needs one function', n);
        const out = {}, g = this.fn1(a[0], n);
        for (const [k, v] of Object.entries(o)) { if (name === 'mapv') out[k] = g(v); else if (this.pred(a[0], v, n)) out[k] = v; }
        return out;
      });
      case 'has': return nat(name, a => Object.prototype.hasOwnProperty.call(o, String(a[0])));
      case 'remove': return nat(name, a => {   // убирает ключ, возвращает его значение (none, если ключа не было)
        this.requireMutable(n.obj, env, n);
        if (a.length !== 1) throw this.err('.remove needs 1 argument', n);
        const k = String(a[0]);
        if (!Object.prototype.hasOwnProperty.call(o, k)) return null;
        const v = o[k]; delete o[k]; return v;
      });
      case 'copy': return nat(name, () => tagLike(o, Object.assign({}, o)));
      case 'dcopy': return nat(name, () => deepCopy(o));
      case 'len': return nat(name, () => BigInt(Object.keys(o).length));
    }
    { const u = this.ufcs(o, name, n, env); if (u) return u; }
    return null;
  },

  /* стадии потока изменений: wh/where/filter, sel/select/map, take, skip, take_while, skip_while, window, enumerate, unique, with_old */
  watchMember(ws, name, n) {
    const add = (k, g, cn) => new WatchStream(ws.tgt, ws.stages.concat([{ k, g, n: cn }]), ws.withOld);
    const cnt = a => { const k = ci(a[0]); if (typeof k !== 'bigint') throw this.err(name + '(n): n must be int, got ' + typeOf(k), n); return Number(k); };
    switch (name) {
      case 'map': return nat(name, a => add('map', this.fn1(a[0], n)));
      case 'keep': return nat(name, a => add('filter', this.pred1(a[0], n)));
      case 'takew': return nat(name, a => add('take_while', this.pred1(a[0], n)));
      case 'dropw': return nat(name, a => add('skip_while', this.pred1(a[0], n)));
      case 'take': case 'skip': return nat(name, a => add(name, null, cnt(a)));
      case 'wnds': return nat(name, a => { const k = cnt(a); if (k < 1) throw this.err('wnds(n): n must be >= 1', n); return add('window', null, k); });
      case 'enum': return nat(name, () => add('enumerate', null, 0));
      case 'uniq': return nat(name, () => add('unique', null, 0));
      case 'oldv': return nat(name, () => { if (ws.stages.length) throw this.err('.oldv works directly on x.changes', n); return new WatchStream(ws.tgt, [], true); });
    }
    throw this.err('this stage cannot be used on a change stream (supported: keep, map, take, skip, takew, dropw, wnds, enum, uniq, oldv)', n);
  },

  /* методы, общие для массивов и потоков */
  iterMember(src, name, isArr, n, env) {
    const self = this, F = (f, a) => this.callFn(f, a, false, n);
    const st = !!(src instanceof Stream && src.stateful);
    /* массив даёт цепочку, которая идёт поэлементно; поток остаётся потоком */
    const wrap = g => (isArr || src instanceof ArrChain ? new ArrChain(g, st) : new Stream(g, st));
    const cnt = (k, what) => { k = ci(k); if (typeof k !== 'bigint') throw self.err(what + '(n): n must be int, got ' + typeOf(k), n); return Number(k); };
    switch (name) {
      case 'map': return nat(name, a => { const g = self.fn1(a[0], n); return wrap(function* () { for (const x of src) { let r; try { r = g(x); } catch (e) { if (e instanceof LoopCtl) { if (e.ctl === 2) return; continue; } throw e; } yield r; } }); });
      case 'filter': return nat(name, a => { const g = self.pred1(a[0], n); return wrap(function* () { for (const x of src) { let r; try { r = g(x); } catch (e) { if (e instanceof LoopCtl) { if (e.ctl === 2) return; continue; } throw e; } if (r) yield x; } }); });
      case 'expand': case 'expand_bfs': case 'expand_once': case 'expand_bfs_once': return nat(name, a => {
        const once = name.endsWith('_once'), bfs = name.startsWith('expand_bfs');
        if (a.length < 1 || a.length > 2) throw self.err('.' + name + ': expected a function' + (!bfs ? ' (and an optional exit function)' : ''), n);
        if (bfs && a.length === 2) throw self.err('.' + name + ' takes one function', n);
        const seen = new Set(), fresh = x => { if (!once) return true; const k = repr(x); if (seen.has(k)) return false; seen.add(k); return true; };
        const kids = x => {
          const r = F(a[0], [x]);
          if (r === null) return [];
          if (Array.isArray(r) || r instanceof Stream) return r;
          throw self.err('.' + name + ': children function must return array, stream or none, got ' + typeOf(r) + ' ' + repr(r), n);
        };
        if (!bfs) return wrap(function* () {
          const stack = [{ it: src[Symbol.iterator](), node: undefined }];
          while (stack.length) {
            const top = stack[stack.length - 1], r = top.it.next();
            if (r.done) { stack.pop(); if (top.node !== undefined && a.length === 2) yield F(a[1], [top.node]); continue; }
            if (!fresh(r.value)) continue;
            yield r.value; stack.push({ it: kids(r.value)[Symbol.iterator](), node: r.value });
          }
        });
        return wrap(function* () {
          const q = []; for (const x of src) if (fresh(x)) q.push(x);
          for (let h = 0; h < q.length; h++) { yield q[h]; for (const c of kids(q[h])) if (fresh(c)) q.push(c); }
        });
      });
      case 'scan': return nat(name, a => {
        if (a.length < 1 || a.length > 2) throw self.err('.scan(init, f) or .scan(f)', n);
        return wrap(function* () { let acc, started = a.length === 2, f = a[a.length - 1]; if (started) acc = a[0]; for (const x of src) { if (!started) { acc = x; started = true; } else acc = F(f, [acc, x]); yield acc; } });
      });
      case 'flat_map': return nat(name, a => wrap(function* () { for (const x of src) { let r; try { r = F(a[0], [x]); } catch (e) { if (e instanceof LoopCtl) { if (e.ctl === 2) return; continue; } throw e; } if (Array.isArray(r) || r instanceof Stream) yield* r; else yield r; } }));
      case 'partition': return nat(name, a => { const y = [], no = []; for (const x of src) (self.pred(a[0], x, n) ? y : no).push(x); return [y, no]; });
      case 'min_by': case 'max_by': return nat(name, a => {
        let best, bk, first = true;
        for (const x of src) { const k = F(a[0], [x]); if (first) { best = x; bk = k; first = false; continue; } const c = self.order(k, bk); if (c === null) throw self.err('cannot compare ' + typeOf(k) + ' and ' + typeOf(bk) + ' in ' + name, n); if (name === 'min_by' ? c < 0 : c > 0) { best = x; bk = k; } }
        return first ? null : best;
      });
      case 'cycle': return nat(name, () => wrap(function* () { const buf = Array.from(src); if (!buf.length) return; for (;;) yield* buf; }));
      case 'repeat': return nat(name, a => wrap(function* () { const k = cnt(a[0], 'repeat'); const buf = Array.from(src); for (let i = 0; i < k; i++) yield* buf; }));
      case 'take': return nat(name, a => wrap(function* () { const k = cnt(a[0], 'take'); if (k <= 0) return; let i = 0; for (const x of src) { yield x; if (++i >= k) return; } }));
      case 'skip': return nat(name, a => wrap(function* () { const k = cnt(a[0], 'skip'); let i = 0; for (const x of src) { if (i++ >= k) yield x; } }));
      case 'take_while': return nat(name, a => wrap(function* () { for (const x of src) { if (!self.pred(a[0], x, n)) return; yield x; } }));
      case 'skip_while': return nat(name, a => wrap(function* () { let go = false; for (const x of src) { if (!go && !self.pred(a[0], x, n)) go = true; if (go) yield x; } }));
      case 'enumerate': return nat(name, () => wrap(function* () { let i = 0n; for (const x of src) yield [i++, x]; }));
      case 'flat': return nat(name, () => wrap(function* () { for (const x of src) { if (Array.isArray(x)) yield* x; else yield x; } }));
      case 'zip': return nat(name, a => {   /* zip(b) — пары; zip(b, f) — то же, что zip(b).map(f) */
        const fn = a[1] instanceof Closure || a[1] instanceof Native || a[1] instanceof TypeDef;
        if (a.length > 2 || (a.length === 2 && !fn)) throw self.err('.zip takes another array and an optional function: a.zip(b) or a.zip(b, f)', n);
        const g = a.length === 2 ? self.fn1(a[1], n) : null;
        return wrap(function* () {
          const other = self.iterOf(a[0], n)[Symbol.iterator](); const mine = src[Symbol.iterator]();
          for (;;) { const p = mine.next(); if (p.done) return; const q = other.next(); if (q.done) return; const pair = [p.value, q.value]; yield g ? g(pair) : pair; }
        });
      });
      case 'par': return nat(name, () => {
        if (st) throw self.err('.par() cannot be used on a stateful stream', n);
        return wrap(function* () { yield* src; }); // в песочнице выполняется последовательно
      });
      case 'find': return nat(name, a => { for (const x of src) if (self.pred(a[0], x, n)) return x; return null; });
      case 'any': return nat(name, a => { for (const x of src) if (self.pred(a[0], x, n)) return true; return false; });
      case 'all': return nat(name, a => { for (const x of src) if (!self.pred(a[0], x, n)) return false; return true; });
      case 'count': return nat(name, a => { let c = 0n; const fn = a[0] instanceof Closure || a[0] instanceof Native || a[0] instanceof TypeDef; for (const x of src) if (!a.length || (fn ? self.pred(a[0], x, n) : eq(x, a[0]))) c++; return c; });
      case 'first': return nat(name, () => { for (const x of src) return x; return null; });
      case 'to_list': return nat(name, () => Array.from(src));
      case 'nodes': return nat(name, () => treeNodes(Array.from(src)));
      case 'rewrite': return nat(name, a => treeRewrite(self, Array.from(src), a, n));
      case 'concat': return nat(name, a => {
        const out = Array.from(src);
        for (const x of a) {
          if (Array.isArray(x) || x instanceof Stream) { for (const y of x) out.push(y); }
          else throw self.err('++ joins two arrays, got ' + typeOf(x) + '; to add one element use xs += x', n);
        }
        return out;
      });
      case 'sum': return nat(name, () => { let s = 0n, fst = true; for (const x of src) { if (fst && typeof x === 'string') s = ''; fst = false; s = typeof s === 'bigint' && typeof x === 'bigint' ? s + x : self.add(s, x, n); } return s; });
      case 'reduce': return nat(name, a => {
        let acc, started = false, f;
        if (a.length >= 2) { acc = a[0]; f = a[1]; started = true; } else f = a[0];
        for (const x of src) { if (!started) { acc = x; started = true; } else acc = F(f, [acc, x]); }
        return started ? acc : null;
      });
      case 'sort': return nat(name, a => Array.from(src).sort(self.cmpFor(a[0], n)));
      case 'avg': return nat(name, () => { let s = 0n, c = 0; for (const x of src) { s = self.add(s, x, n); c++; } return c ? (s instanceof Dec || DEC.prec > 0 ? decArith('/', s, BigInt(c)) : Number(s) / c) : null; });
      case 'unique': return nat(name, () => wrap(function* () { const seen = []; for (const x of src) if (!seen.some(y => eq(x, y))) { seen.push(x); yield x; } }));
      case 'chunk': return nat(name, a => wrap(function* () { const k = cnt(a[0], 'chunk'); if (k < 1) throw self.err('chunk(n): n must be >= 1', n); let cur = []; for (const x of src) { cur.push(x); if (cur.length === k) { yield cur; cur = []; } } if (cur.length) yield cur; }));
      case 'window': return nat(name, a => wrap(function* () { const k = cnt(a[0], 'window'); if (k < 1) throw self.err('window(n): n must be >= 1', n); const buf = []; for (const x of src) { buf.push(x); if (buf.length > k) buf.shift(); if (buf.length === k) yield buf.slice(); } }));
      case 'group_by': return nat(name, a => { const o = {}; for (const x of src) { const k = str(F(a[0], [x])); if (!Object.prototype.hasOwnProperty.call(o, k)) o[k] = []; o[k].push(x); } return o; });
    }
    return null;
  },

  arrMember(arr, name, n, env, fromStream) {
    switch (name) {
      case 'copy': return nat(name, () => arr.slice()); // поверхностная копия: вложенные массивы и объекты остаются общими
      case 'dcopy': return nat(name, () => deepCopy(arr)); // глубокая копия
      case 'len': return nat(name, () => BigInt(arr.length));
      case 'last': return nat(name, () => arr.length ? arr[arr.length - 1] : null);
      case 'reverse': return nat(name, () => arr.slice().reverse());
      case 'contains': return nat(name, a => arr.some(x => eq(x, a[0])));
      case 'index_of': return nat(name, a => { const i = arr.findIndex(x => eq(x, a[0])); return i < 0 ? null : BigInt(i); });
      case 'join': return nat(name, a => arr.map(str).join(a.length ? str(a[0]) : ''));
      case 'min': return nat(name, () => this.globals.vars.get('min').v.fn([arr]));
      case 'max': return nat(name, () => this.globals.vars.get('max').v.fn([arr]));
      case 'pop':
        if (fromStream) throw this.err('.pop requires an array stored in a variable', n);
        return nat(name, a => {
          this.requireMutable(n.obj, env, n);
          if (!arr.length) throw this.err('.pop: array is empty', n);
          if (!a.length) return arr.pop();
          if (typeof (a[0] = ci(a[0])) !== 'bigint') throw this.err('index must be int', n);
          const i = Number(a[0]) < 0 ? arr.length + Number(a[0]) : Number(a[0]);
          if (i < 0 || i >= arr.length) throw this.err('index ' + a[0] + ' out of range for array of length ' + arr.length, n);
          return arr.splice(i, 1)[0];
        });
      case 'remove_value':
        if (fromStream) throw this.err('.remove_value requires an array stored in a variable', n);
        return nat(name, a => {
          this.requireMutable(n.obj, env, n);
          if (a.length !== 1) throw this.err('.remove_value needs 1 argument', n);
          const i = arr.findIndex(x => eq(x, a[0]));
          if (i < 0) return false;
          arr.splice(i, 1); return true;
        });
      case '_ext':   /* xs ++= ys */
        if (fromStream) throw this.err('++= requires an array stored in a variable', n);
        return nat(name, a => {
          this.requireMutable(n.obj, env, n);
          if (!(Array.isArray(a[0]) || a[0] instanceof Stream)) throw this.err('++= appends an array, got ' + typeOf(a[0]) + '; to add one element use xs += x', n);
          for (const x of Array.from(a[0])) arr.push(x);
          return null;
        });
      case 'remove': case 'insert':
        if (fromStream) throw this.err('.' + name + ' requires an array stored in a variable', n);
        return nat(name, a => {
          this.requireMutable(n.obj, env, n);
          if (typeof (a[0] = ci(a[0])) !== 'bigint') throw this.err('index must be int', n);
          const i = Number(a[0]) < 0 ? arr.length + Number(a[0]) : Number(a[0]);
          if (name === 'remove') { if (i < 0 || i >= arr.length) throw this.err('index ' + a[0] + ' out of range for array of length ' + arr.length, n); return arr.splice(i, 1)[0]; }
          if (i < 0 || i > arr.length) throw this.err('index ' + a[0] + ' out of range for array of length ' + arr.length, n);
          arr.splice(i, 0, a[1]); return null;
        });
    }
    const u = this.ufcs(arr, name, n, env); if (u) return u;
    throw this.noMethod('array', name, ARR_METHODS, env, n);
  },

  strMember(s, name, n, env) {
    switch (name) {
      case 'len': return nat(name, () => BigInt(sLen(s)));
      case 'first': return nat(name, () => (s.length ? sAt(s, 0) : null));
      case 'last': return nat(name, () => (s.length ? sAt(s, sLen(s) - 1) : null));
      case 'skip': case 'take': return nat(name, a => {
        a[0] = ci(a[0]);
        if (typeof a[0] !== 'bigint' || a[0] < 0n) throw this.err(name + '(n): n must be int >= 0', n);
        const k = Number(a[0]);
        return name === 'skip' ? sSlice(s, k) : sSlice(s, 0, k);
      });
      case 'remove': case 'insert': return nat(name, a => {   /* строки неизменяемы: новая строка */
        const ins = name === 'insert', cs = Array.from(s), L = cs.length;
        if (a.length !== (ins ? 2 : 1)) throw this.err('.' + name + ' takes ' + (ins ? '2 arguments (index, text)' : '1 argument (index)'), n);
        if (typeof (a[0] = ci(a[0])) !== 'bigint') throw this.err('index must be int', n);
        const i = Number(a[0]) < 0 ? L + Number(a[0]) : Number(a[0]);
        if (i < 0 || i > L || (!ins && i >= L)) throw this.err('index ' + a[0] + ' out of range for string of length ' + L, n);
        if (ins) cs.splice(i, 0, str(a[1])); else cs.splice(i, 1);
        return cs.join('');
      });
      case 'upper': return nat(name, () => s.toUpperCase());
      case 'lower': return nat(name, () => s.toLowerCase());
      case 'json': return nat(name, () => this.jsonParse(s));
      case 'trim': return nat(name, () => s.trim());
      case 'chars': return nat(name, () => Array.from(s));
      case 'to_list': return nat(name, () => Array.from(s));
      case 'lines': return nat(name, () => { const l = s.split(/\r?\n/); if (l.length && l[l.length - 1] === '') l.pop(); return l; });
      case 'split': return nat(name, a => (!a.length ? s.split(/\s+/).filter(x => x !== '') : a[0] === '' ? Array.from(s) : s.split(str(a[0]))));
      case 'contains': return nat(name, a => s.includes(str(a[0])));
      case 'starts_with': return nat(name, a => s.startsWith(str(a[0])));
      case 'ends_with': return nat(name, a => s.endsWith(str(a[0])));
      case 'index_of': return nat(name, a => { const i = s.indexOf(str(a[0])); return i < 0 ? null : BigInt(sLen(s.slice(0, i))); });
      case 'replace': return nat(name, a => s.split(str(a[0])).join(str(a[1])));
      case 'sort': return nat(name, a => Array.from(s).sort(this.cmpFor(a[0], n)).join(''));   // новая строка; sort(ключ) — по ключу
      case 'matches_re': case 'contains_re': case 'find_re': case 'find_all_re': case 'replace_re': case 'split_re': return nat(name, a => this.rxMethod(s, name, a, n));
      case 'reverse': return nat(name, () => Array.from(s).reverse().join(''));
      case 'repeat': return nat(name, a => { a[0] = ci(a[0]); if (typeof a[0] !== 'bigint' || a[0] < 0n) throw this.err('repeat(n): n must be int >= 0', n); if (Number(a[0]) * s.length > 50000000) throw this.err('string too large', n); return s.repeat(Number(a[0])); });
      case 'pad_left': case 'pad_right': return nat(name, a => {
        a[0] = ci(a[0]);
        if (typeof a[0] !== 'bigint') throw this.err(name + '(n, c): n must be int', n);
        const c = a.length > 1 ? a[1] : ' ';
        if (typeof c !== 'string' || sLen(c) !== 1) throw this.err(name + '(n, c): c must be a one-character string', n);
        const k = Number(a[0]) - sLen(s); if (k <= 0) return s;
        return name === 'pad_left' ? c.repeat(k) + s : s + c.repeat(k);
      });
      case 'count': return nat(name, a => { if (!a.length) return BigInt(sLen(s)); if (a.length !== 1) throw this.err('.cnt takes 1 argument', n); const x = str(a[0]); if (!x) throw this.err('cnt(sub): sub must not be empty', n); return BigInt(s.split(x).length - 1); });
      case 'last_index_of': return nat(name, a => { const i = s.lastIndexOf(str(a[0])); return i < 0 ? null : BigInt(sLen(s.slice(0, i))); });
      case 'split_once': return nat(name, a => { const x = str(a[0]); if (!x) throw this.err('split_once(sep): sep must not be empty', n); const i = s.indexOf(x); return i < 0 ? null : [s.slice(0, i), s.slice(i + x.length)]; });
      case 'is_digit': return nat(name, () => /^[0-9]+$/.test(s));
      case 'is_alpha': return nat(name, () => /^[A-Za-z]+$/.test(s));
      case 'capitalize': return nat(name, () => { const cs = Array.from(s); return cs.length ? cs[0].toUpperCase() + cs.slice(1).join('').toLowerCase() : s; });
      case 'center': return nat(name, a => {
        a[0] = ci(a[0]);
        if (typeof a[0] !== 'bigint') throw this.err('center(n, c): n must be int', n);
        const c = a.length > 1 ? a[1] : ' ';
        if (typeof c !== 'string' || sLen(c) !== 1) throw this.err('center(n, c): c must be a one-character string', n);
        const k = Number(a[0]) - sLen(s); if (k <= 0) return s;
        const lf = Math.floor(k / 2); return c.repeat(lf) + s + c.repeat(k - lf);
      });
      case 'strip_prefix': return nat(name, a => { const x = str(a[0]); return s.startsWith(x) ? s.slice(x.length) : s; });
      case 'strip_suffix': return nat(name, a => { const x = str(a[0]); return x && s.endsWith(x) ? s.slice(0, s.length - x.length) : s; });
      case 'to_int': return nat(name, () => parseIntStr(s));
      case 'to_float': return nat(name, () => parseFloatStr(s));
      case 'to_number': return nat(name, () => { const t = s.trim(); return /^[+-]?\d+$/.test(t) ? BigInt(t) : parseFloatStr(s); }); // старое имя: int, если записано без точки
      case 'interpret': return nat(name, () => this.interpret(s, env, n));
    }
    {   /* остальные методы потоков работают над символами: "abc".map(f); filter/take_while/skip_while возвращают строку */
      const im = this.iterMember(Array.from(s), name, true, n, env);
      if (im) return (name === 'filter' || name === 'take_while' || name === 'skip_while') ? nat(name, a => Array.from(this.callFn(im, a, false, n)).join('')) : im;
    }
    const u = this.ufcs(s, name, n, env); if (u) return u;
    throw this.noMethod('string', name, STR_METHODS, env, n);
  },

  bytesMember(b, name, n, env) {
    switch (name) {
      case 'hex': return nat(name, () => Array.from(b, x => x.toString(16).padStart(2, '0')).join(''));
      case 'base64': return nat(name, () => { let t = ''; for (const x of b) t += String.fromCharCode(x); return btoa(t); });
      case 'str': return nat(name, () => { try { return new TextDecoder('utf-8', { fatal: true }).decode(b); } catch (e) { return new PError('bytes.str(): the bytes are not valid UTF-8'); } });
      case 'list': return nat(name, () => Array.from(b, x => BigInt(x)));
      case 'copy': return nat(name, () => b.slice());
      case 'find': return nat(name, a => {
        if (a.length !== 1 || !(a[0] instanceof Uint8Array)) throw this.err('bytes.find(sub): sub must be bytes', n);
        const s = a[0]; for (let i = 0; i + s.length <= b.length; i++) { let j = 0; while (j < s.length && b[i + j] === s[j]) j++; if (j === s.length) return BigInt(i); } return -1n;
      });
      case 'uint': case 'int': return nat(name, a => {
        const sg = name === 'int';
        if (a.length < 2 || a.length > 3 || typeof a[0] !== 'bigint' || typeof a[1] !== 'bigint' || a[1] < 1n || a[1] > 8n) throw this.err('bytes.' + name + '(offset, size[, "big"]): size is 1..8', n);
        const big = a.length === 3 && a[2] === 'big'; const off = Number(a[0]) < 0 ? b.length + Number(a[0]) : Number(a[0]); const sz = Number(a[1]);
        if (off < 0 || off + sz > b.length) return new PError('bytes: read is out of range');
        let u = 0n; for (let i = 0; i < sz; i++) u = (u << 8n) | BigInt(b[off + (big ? i : sz - 1 - i)]);
        if (sg) return BigInt.asIntN(sz * 8, u);
        if (sz === 8 && u >> 63n) return new PError('bytes.uint: the value does not fit into an int');
        return u;
      });
    }
    const u = this.ufcs(b, name, n, env); if (u) return u;
    throw this.noMethod('bytes', name, ['hex', 'base64', 'str', 'list', 'copy', 'find', 'uint', 'int'], env, n);
  },

  interpret(s, env, n) {
    let out = '', i = 0;
    while (i < s.length) {
      const c = s[i];
      if (c === '\\' && (s[i + 1] === '{' || s[i + 1] === '}')) { out += s[i + 1]; i += 2; continue; }
      if (c === '{') {
        let d = 1, j = i + 1;
        while (j < s.length && d > 0) { if (s[j] === '{') d++; else if (s[j] === '}') d--; j++; }
        if (d !== 0) throw this.err('unclosed "{" in interpolation', n);
        const src = s.slice(i + 1, j - 1);
        let v;
        try { v = this.ev(new Parser(this.lexSrc(src, false)).parseExprOnly(), env); }
        catch (e) { if (e instanceof PrismError) { e.message = 'in {' + src + '}: ' + e.message; if (e.line == null || e.kind === 'syntax') e.line = n && n.line; e.kind = 'runtime'; } throw e; }
        out += str(v); i = j; continue;
      }
      out += c; i++;
    }
    return out;
  }
});

function addContext(msg, src, line, col) {
  if (!line || line <= 0 || typeof src !== 'string' || msg.includes(' in module "') || msg.includes('in {')) return msg;
  const lines = src.split('\n'); if (line > lines.length) return msg;
  let ln = lines[line - 1]; if (ln.endsWith('\r')) ln = ln.slice(0, -1);
  let chars = Array.from(ln.slice(0, 4000)); let cpos = -1;
  if (col != null && col >= 0 && col <= ln.length) cpos = Array.from(ln.slice(0, col)).length;
  const nc = chars.length; let a = 0, b = nc;
  if (nc > 100) { const c0 = cpos >= 0 ? cpos : 0; a = Math.max(0, c0 - 40); b = a + 100; if (b > nc) { b = nc; a = b - 100; } }
  const w = String(line).length;
  let out = msg + '\n' + String(line).padStart(w) + ' | ' + (a > 0 ? '...' : '') + chars.slice(a, b).join('').replace(/\t/g, ' ') + (b < nc ? '...' : '');
  if (cpos >= 0) out += '\n' + ' '.repeat(w) + ' | ' + ' '.repeat(cpos - a + (a > 0 ? 3 : 0)) + '^';
  return out;
}
function fmtError(e, src) {
  let msg;
  if (e instanceof PrismError) {
    const head = e.kind === 'syntax' ? 'SyntaxError' : 'RuntimeError';
    msg = head + (e.file ? ' in module "' + e.file + '"' : '') + (e.line != null ? ' (line ' + e.line + ')' : '') + ': ' + e.message;
  } else if (e instanceof RangeError) msg = 'RecursionError: maximum recursion depth exceeded';
  else msg = 'InternalError: ' + (e && e.message);
  if (e instanceof PrismError && !e.file) msg = addContext(msg, src, e.line, e.col);
  return msg;
}
/* возврат каретки в странице: текст после \r пишется поверх начала строки, как в терминале */
function crShow(s) { return s.indexOf('\r') < 0 ? s : s.split('\n').map(l => l.split('\r').reduce((r, seg) => seg + r.slice(seg.length), '')).join('\n'); }
function crPack(s) { const i = s.lastIndexOf('\r'); return i < 0 || s.indexOf('\r') === i || s.indexOf('\n') >= 0 ? s : crShow(s.slice(0, i)) + s.slice(i); }
function prismRun(opts) {
  const it = new Interp(opts);
  const flushW = () => { if (it.wbuf) { const t = it.wbuf; it.wbuf = ''; opts.print(opts.partial ? crShow(t) : t); } };
  try { it.runMain(opts.source); flushW(); return { ok: true }; }
  catch (e) {
    if (e instanceof NeedInput && opts.partial) { if (it.lines >= (opts.skip || 0)) opts.partial(crShow(it.wbuf || '')); }
    else flushW();
    if (e instanceof NeedInput) return { ok: false, needInput: true, wake: e.wake }; return { ok: false, error: fmtError(e, opts.source), line: e instanceof PrismError && !e.file ? e.line : null }; }
}
if (typeof module !== 'undefined') module.exports = { prismRun };
