const AUTO_NATS = new Set(['time.program', 'time.time', 'time.world', 'time.now', 'time.date', 'line', 'lines', 'words', 'ints', 'req.int', 'req.word', 'keys', 'values', 'items', 'paths', 'nodes']);   /* функции модулей без аргументов: x = req.line */
/* ===== Prism: значения и ядро интерпретатора ===== */
const REPR2 = { on: false }; /* в синтаксисе v2 объекты печатаются как [k: v] */
const TYPENAMES = new Set(['number', 'int', 'float', 'string', 'bool', 'none', 'array', 'object', 'function', 'error', 'stream', 'bytes']);
const isPlain = v => v !== null && typeof v === 'object' && !(v instanceof Dec) && !(v instanceof Uint8Array) && !Array.isArray(v) && !(v instanceof Stream) && !(v instanceof PError) && !(v instanceof Closure) && !(v instanceof Native) && !(v instanceof TypeDef) && !(v instanceof Task) && !(v instanceof HostObj) && !(v instanceof Listenable);
function typeOf(v) {
  if (v === null || v === undefined) return 'none';
  if (typeof v === 'boolean') return 'bool';
  if (typeof v === 'bigint') return 'int';
  if (typeof v === 'number' || v instanceof Dec) return 'float';
  if (typeof v === 'string') return 'string';
  if (Array.isArray(v)) return 'array';
  if (v instanceof Stream) return 'stream';
  if (v instanceof Closure || v instanceof Native) return 'function';
  if (v instanceof PError) return 'error';
  if (v instanceof TypeDef) return 'type';
  if (v instanceof Task) return 'task';
  if (v instanceof HostObj) return v.kind;
  if (v instanceof Listenable) return 'events';
  if (v instanceof Uint8Array) return 'bytes';
  if (v[TYPE]) return v[TYPE].name;
  return 'object';
}
function repr(v) {
  if (v === null || v === undefined) return 'none';
  if (typeof v === 'string') return '"' + v.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n') + '"';
  if (typeof v === 'bigint') return String(v);
  if (typeof v === 'number') return fmtFloat(v);
  if (v instanceof Dec) return decStr(v);
  if (typeof v === 'boolean') return v ? 'true' : 'false';
  if (Array.isArray(v)) return '[' + v.map(repr).join(', ') + ']';
  if (v instanceof Stream) return repr(Array.from(v));
  if (v instanceof Closure) return '<fn ' + (v.name || 'lambda') + '>';
  if (v instanceof Native) return '<fn ' + v.name + '>';
  if (v instanceof PError) return 'error(' + repr(v.message) + ')';
  if (v instanceof TypeDef) return '<type ' + v.name + '>';
  if (v instanceof HostObj) return '<' + v.kind + '>';
  if (v instanceof Listenable) return '<events>';
  if (v instanceof Task) return '<task' + (v.done ? ' done' : '') + '>';
  if (v instanceof Uint8Array) { let t = '<bytes'; for (let i = 0; i < Math.min(v.length, 32); i++) t += ' ' + v[i].toString(16).padStart(2, '0'); if (v.length > 32) t += ' ... ' + v.length + ' bytes'; return t + '>'; }
  const body = Object.keys(v).map(k => k + ': ' + repr(v[k])).join(', '), nm = v[TYPE] ? v[TYPE].name : '';
  return REPR2.on ? nm + '[' + (body || ':') + ']' : nm + '{' + body + '}';
}
const hasType = (v, def) => isPlain(v) && v[TYPE] === def;
function tagLike(from, to) { if (from && from[TYPE]) Object.defineProperty(to, TYPE, { value: from[TYPE] }); return to; }
function matchTypeName(name, v) { return name === 'number' ? isNum(v) : name === 'object' ? isPlain(v) : typeOf(v) === name; }
function fmtFloat(v) {
  if (Number.isNaN(v)) return 'nan';
  if (v === Infinity) return 'inf'; if (v === -Infinity) return '-inf';
  return Number.isInteger(v) && Math.abs(v) < 1e21 ? v.toFixed(1) : String(v);
}
const isNum = v => typeof v === 'bigint' || typeof v === 'number' || v instanceof Dec;
const isInt = v => typeof v === 'bigint';
const toF = v => Number(v);
/* индекс/счётчик: только int; возвращает обычное число JS */
const idx = v => Number(v);
function deepCopy(v) {
  if (Array.isArray(v)) return v.map(deepCopy);
  if (isPlain(v)) { const o = {}; for (const k of Object.keys(v)) o[k] = deepCopy(v[k]); return tagLike(v, o); }
  return v;
}
const str = v => typeof v === 'string' ? v : repr(v);
function eq(a, b) {
  if (a === b) return true;
  if (isNum(a) && isNum(b)) { if (a instanceof Dec || b instanceof Dec) { const x = toDec(a), y = toDec(b); return x instanceof Dec && y instanceof Dec ? decCmp(x, y) === 0 : Number(a) === Number(b); } return a == b; } // eslint-disable-line eqeqeq

  if (a instanceof Uint8Array || b instanceof Uint8Array) return a instanceof Uint8Array && b instanceof Uint8Array && a.length === b.length && a.every((x, i) => x === b[i]);
  if (Array.isArray(a) && Array.isArray(b)) return a.length === b.length && a.every((x, i) => eq(x, b[i]));
  if (isPlain(a) && isPlain(b)) { if (a[TYPE] !== b[TYPE]) return false; const ka = Object.keys(a), kb = Object.keys(b); return ka.length === kb.length && ka.every(k => Object.prototype.hasOwnProperty.call(b, k) && eq(a[k], b[k])); }
  return false;
}

/* строки считаются по символам (кодовым точкам), а не по внутренним единицам JS */
const SURR = /[\ud800-\udfff]/;
const sLen = s => (SURR.test(s) ? Array.from(s).length : s.length);
const sSlice = (s, a, b) => (SURR.test(s) ? Array.from(s).slice(a, b).join('') : s.slice(a, b));
const sAt = (s, i) => (SURR.test(s) ? Array.from(s)[i] : s[i]);

/* таблица имён окружения: маленькие области — линейный поиск по массивам (быстрее Map), большие — индекс в Map */
class VarMap {
  constructor() { this.k = [null, null, null, null]; this.v = [null, null, null, null]; this.n = 0; this.m = null; }
  get size() { return this.n; }
  get(name) {
    if (this.m !== null) { const i = this.m.get(name); return i === undefined ? undefined : this.v[i]; }
    const k = this.k;
    for (let i = this.n - 1; i >= 0; i--) if (k[i] === name) return this.v[i];
    return undefined;
  }
  has(name) { return this.get(name) !== undefined; }
  set(name, b) {
    const k = this.k, n = this.n;
    if (this.m !== null) {
      const i = this.m.get(name);
      if (i !== undefined) { this.v[i] = b; return this; }
      this.m.set(name, n); k[n] = name; this.v[n] = b; this.n = n + 1; return this;
    }
    for (let i = n - 1; i >= 0; i--) if (k[i] === name) { this.v[i] = b; return this; }
    k[n] = name; this.v[n] = b; this.n = n + 1;
    if (n >= 8) { this.m = new Map(); for (let i = 0; i <= n; i++) this.m.set(k[i], i); }
    return this;
  }
  clear(keep) { this.n = keep; this.m = null; }
  values() { return this.v.slice(0, this.n)[Symbol.iterator](); }
  keys() { return this.k.slice(0, this.n)[Symbol.iterator](); }
  *entries() { for (let i = 0; i < this.n; i++) yield [this.k[i], this.v[i]]; }
  [Symbol.iterator]() { return this.entries(); }
}
/* поток изменений x.changes: набор стадий, которые применяются к каждому новому значению (см. Interp.watchFire) */
class WatchStream { constructor(tgt, stages, withOld) { this.tgt = tgt; this.stages = stages; this.withOld = withOld; } }
class Env {
  constructor(parent, par) { this.vars = new VarMap(); this.parent = parent || null; this.par = !!par; this.cap = false; }
  lookup(name) { for (let e = this; e; e = e.parent) { const b = e.vars.get(name); if (b !== undefined) return b; } return null; }
}

/* все узлы AST — одного класса с общей формой: обращения n.type/n.op/... остаются мономорфными */
class ANode {
  constructor() {
    this.type = undefined; this.line = undefined; this.name = undefined; this.v = undefined; this.callee = undefined; this.args = undefined;
    this.expr = undefined; this.obj = undefined; this.op = undefined; this.left = undefined; this.right = undefined; this.items = undefined;
    this.value = undefined; this.target = undefined; this.body = undefined; this.params = undefined; this.isBlock = undefined; this.async = undefined;
    this.head = undefined; this.clauses = undefined; this.props = undefined; this.index = undefined; this.src = undefined; this.fn = undefined;
    this.par = undefined; this.pairs = undefined; this.arg = undefined; this.hw = undefined; this.paren = undefined; this.arms = undefined;
    this.pat = undefined; this.fields = undefined; this.k = undefined; this.subject = undefined; this.start = undefined; this.end = undefined;
    this.cond = undefined; this.opt = undefined; this.terms = undefined; this.ops = undefined; this.fold = undefined;
  }
}
function normAst(x, memo) {
  if (x === null || typeof x !== 'object') return x;
  const m = memo.get(x); if (m !== undefined) return m;
  if (Array.isArray(x)) {
    memo.set(x, x);
    for (let i = 0; i < x.length; i++) x[i] = normAst(x[i], memo);
    return x;
  }
  if (typeof x.type === 'string' && Object.getPrototypeOf(x) === Object.prototype) {
    const n = new ANode(); memo.set(x, n);
    for (const k of Object.keys(x)) { if (!(k in n)) { n[k] = x[k]; continue; } n[k] = normAst(x[k], memo); }
    return n;
  }
  if (Object.getPrototypeOf(x) === Object.prototype) { memo.set(x, x); for (const k of Object.keys(x)) x[k] = normAst(x[k], memo); }
  return x;
}

/* окружение «захвачено» (замыканием, привязанным методом): его нельзя переиспользовать между итерациями цикла */
function markCap(env) { for (let e = env; e && !e.cap; e = e.parent) e.cap = true; }

class Interp {
  constructor(opts) {
    this.opts = opts; this.files = opts.files || {}; this.stdin = (opts.stdin || []).slice(); this.stdinPos = 0;
    this.lines = 0; this.maxLines = opts.maxLines || 20000; this.cache = new Map();
    this.tasks = []; this.main = null; this.warp = 0; this.vt = 0; this.t0 = performance.now();
    this.globals = new Env(null); this.setupGlobals();
    if (typeof PRELUDE_SRC === 'string') { this.exec(this.parseSrc(PRELUDE_SRC), this.globals); this.lines = 0; }   /* библиотека на Prismflow */
  }
  /* split без точки: если переменной нет — метод элемента (split(x) = x.split()); иначе ошибка с подсказкой */
  undefVarOrMethod(name, env, n) {
    if (METHOD_NAMES.has(name)) return new Native(name, a => {
      if (!a.length) throw this.err('method .' + name + ' needs a value to call it on', n);
      const m = this.getMember(a[0], name, n, env);
      return (m instanceof Native || m instanceof Closure) ? this.callFn(m, a.slice(1), false, n) : m;
    });
    throw this.undefVar(name, env, n);
  }
  undefVar(name, env, n) {
    { const pre = name.startsWith('prefix '), post = name.startsWith('postfix '); if (pre || post || !/^[\p{L}_]/u.test(name)) return this.err((pre ? 'prefix ' : post ? 'postfix ' : '') + 'operator "' + (pre ? name.slice(7) : post ? name.slice(8) : name) + '" is not declared', n); }
    const c = []; for (let e = env; e; e = e.parent) for (const k of e.vars.keys()) c.push(k);
    const sg = suggestName(name, c);
    if (!sg && (name === 'where' || name === 'select')) return this.err('undefined variable "' + name + '" (there is no `' + name + '`: ' + (name === 'where' ? 'to filter write xs.keep(condition), e.g. xs.keep(<2))' : 'to transform write xs.map(f), e.g. xs.map(_ * 2))'), n);
    return this.err('undefined variable "' + name + '"' + (sg ? '. Did you mean: "' + sg + '"?' : ''), n);
  }
  noMethod(what, name, list, env, n) {
    const now = {filter: '.keep(condition)', where: '.keep(condition)', select: '.map(f)', reduce: '.fold(init, f)', flat_map: '.fmap(f)', contains: '.has(x)', catch_error: '.on_error(h)', reverse: '.rev()', unique: '.uniq()', enumerate: '.enum()', group_by: '.by(f)', to_list: '.list()', insert: '.ins(i, x)', index_of: '.pos(x)', last_index_of: '.rpos(x)', partition: '.part(condition)', window: '.wnds(n)', windows: '.wnds(n)', with_old: '.oldv()', pad_left: '.padl(n)', pad_right: '.padr(n)', capitalize: '.cap()', starts_with: '.starts(s)', ends_with: '.ends(s)', strip_prefix: '.unpref(s)', strip_suffix: '.unsuf(s)', split_once: '.cut(sep)', to_string: 'str(x)', to_int: 'int(x)', to_float: 'float(x)', to_number: 'num(x)', len: '#x', expand: '.grow(f)', expand_once: '.grow1(f)', expand_bfs: '.bfs(f)', expand_bfs_once: '.bfs1(f)', take_while: '.takew(f)', skip_while: '.dropw(f)', drop_while: '.dropw(f)', count: '.cnt(x)', count_by: '.freq(f)', interpret: '.interp()', is_alpha: '.alpha()', is_digit: '.digit()', replace: '.repl(a, b)', concat: 'a ++ b', cat: 'a ++ b', base64: '.b64()', chunks: '.chunk(n)', deepcopy: '.dcopy()', changes: '.diffs'};
    if (Object.prototype.hasOwnProperty.call(now, name)) return this.err(what + ' has no method .' + name + ' (it is now ' + now[name] + ')', n);
    let sg = suggestName(name, list);
    return this.err(what + ' has no method .' + name + (sg ? '. Did you mean: .' + sg + '?' : ''), n);
  }
  err(msg, n) { const e = new PrismError(msg, n && n.line); if (n && n.col != null && n.col >= 0) e.col = n.col; return e; }

  /* ---- запуск ---- */
  parseSrc(src) { if (!this.docs) this.docs = new Map(); for (const d of docScan(src)) this.docs.set(d.name, d.text); const ps = new Parser(this.lexSrc(src, true)); ps.isBuiltin = nm => { const b = this.globals && this.globals.vars.get(nm); return !!b && (b.v instanceof Native || b.v instanceof Closure); }; const p = ps.parseProgram(); p.hw = markHw(p); return normAst(p, new WeakMap()); }
  runMain(src) {
    const prog = this.parseSrc(src);
    const env = this.opts.page ? (this.pageEnv || (this.pageEnv = new Env(this.globals))) : new Env(this.globals); this.t0 = performance.now();   /* на странице все <script type="text/prism"> видят общие имена */
    if (prog.hw) this.main = this.spawn(this.gExec(prog, env)); else { try { this.exec(prog, env); if (this.last instanceof Stream) for (const _ of this.last); } catch (e) { if (!(e instanceof RetSig)) throw e; } }
    if (this.opts.page) { this.pagePump(); return; }   /* страница: задачи ведёт браузер (setTimeout), а не блокирующий цикл */
    this.drain();
  }
  loadModule(name, n) {
    name = String(name).replace(/\.prism$/, '');
    if (!Object.prototype.hasOwnProperty.call(this.files, name)) throw this.err('module "' + name + '" not found (available: ' + Object.keys(this.files).join(', ') + ')', n);
    if (this.cache.has(name)) {
      const c = this.cache.get(name);
      if (c === 'loading') throw this.err('circular import of module "' + name + '"', n);
      return c;
    }
    this.cache.set(name, 'loading');
    const env = new Env(this.globals);
    try { this.exec(this.parseSrc(this.files[name]), env); }
    catch (e) { if (e instanceof PrismError && !e.file) e.file = name; throw e; }
    const out = {};
    for (const [k, b] of env.vars) if (k[0] !== '_') out[k] = b.v;
    this.cache.set(name, out);
    return out;
  }

  /* ---- вызовы ---- */
  /* откуда пришёл аргумент: изменяемое имя (или свежее значение) -> true; константа -> false */
  isMutPath(node, env) {
    const r = this.rootIdent(node);
    if (!r) return true;
    const f = this.findBinding(env, r.name);
    return !f || (f.b.mut && !f.b.frozenRef);
  }
  construct(def, args, n) {
    if (args.length > def.fields.length) throw this.err(def.name + ' takes at most ' + def.fields.length + ' arguments (' + def.fields.map(x => x.name).join(', ') + '), got ' + args.length, n);
    const o = {};
    def.fields.forEach((fl, i) => {
      if (i < args.length) o[fl.name] = args[i];
      else if (fl.def) o[fl.name] = this.ev(fl.def, def.env);
      else throw this.err('missing argument "' + fl.name + '" in ' + def.name + '(' + def.fields.map(x => x.name).join(', ') + ')', n);
    });
    Object.defineProperty(o, TYPE, { value: def });
    return o;
  }
  callFn(f, args, par, n, muts) {
    if (f instanceof TypeDef) return this.construct(f, args, n);
    if (f instanceof Native) return f.fn(args);
    if (!(f instanceof Closure)) throw this.err('expected a function, got ' + typeOf(f) + (f === null ? '' : ' ' + repr(f)), n);
    const lc = this.loopcall; this.loopcall = false;
    try {
      if (f.clauses) return this.callClauses(f, args, par, n, muts);
      const env = this.bindParams(f, args, par, n, muts);
      if (f.async) return this.spawn(f.isBlock ? this.gRunBlock(f.body, env) : this.gEv(f.body, env));
      if (!f.isBlock) return this.ev(f.body, env);
      const r = this.exec(f.body, env);
      return r ? r.ret : this.last;
    } catch (e) {
      if (e instanceof RetSig && !lc) return e.v;
      if (e instanceof LoopCtl && !lc && f.decl) { const w = e.ctl === 2 ? 'stop' : 'next'; throw new PrismError('`' + w + '` is used inside a function, but it only works directly in the body of a `::` loop or of a stream stage; a function cannot end the caller\'s iteration. Use `return` to leave the function, or move the `' + w + '` check into the loop body', e.line); }
      throw e;
    }
  }
  bindParams(f, args, par, n, muts) {
    const env = new Env(f.env, par);
    const ps = f.params;
    for (let i = 0; i < ps.length; i++) {
      const p = ps[i], a = i < args.length ? args[i] : null;
      if (p.k === 'id') env.vars.set(p.name, { v: a, mut: true, param: true, frozenRef: !!muts && muts[i] === false && (Array.isArray(a) || isPlain(a)) });
      else this.destructure(p, a, env, true, n);
    }
    return env;
  }
  /* функция из нескольких случаев: первый подошедший по шаблонам */
  callClauses(f, args, par, n, muts) {
    let env = null;
    for (const c of f.clauses) {
      if (c.synth ? args.length !== c.params.length : (c.defs && args.length < c.params.length)) continue;   /* параметры по умолчанию */
      if (env === null) env = new Env(f.env, par);
      else if (env.vars.n) env.vars.clear(0);
      let ok = true;
      for (let i = 0; i < c.params.length; i++) if (!this.matchPat(c.params[i], i < args.length ? args[i] : null, env, n)) { ok = false; break; }
      if (!ok) continue;
      for (const b of env.vars.values()) { b.mut = true; b.param = true; }
      if (muts) c.params.forEach((p, i) => { const q = p.k === 'typed' ? p.pat : p; if (q.k === 'id' && muts[i] === false) { const b = env.vars.get(q.name); if (b && (Array.isArray(b.v) || isPlain(b.v))) b.frozenRef = true; } });
      if (c.async) return this.spawn(c.isBlock ? this.gRunBlock(c.body, env) : this.gEv(c.body, env));
      return c.isBlock ? this.runBlock(c.body, env) : this.ev(c.body, env);
    }
    throw this.err('no matching clause in ' + (f.name || 'function') + ' for arguments (' + args.map(repr).join(', ') + ')', n);
  }
  hasLit(p) {
    if (!p) return false;
    if (p.k === 'lit' || p.k === 'cond' || p.k === 'typed' || p.k === 'guard') return true;
    if (p.k === 'obj') return p.props.some(q => this.hasLit(q.pat));
    if (p.k === 'arr') return p.items.some(q => this.hasLit(q));
    return false;
  }
  mkFn(s, env) {
    markCap(env);
    const mk = (c, blk) => { const f = new Closure(c.params, c.body, env, blk, s.name); f.async = !!c.async; f.decl = true; return f; };
    if (!s.clauses) return mk(s, s.isBlock !== false);
    if (s.clauses.length === 1 && !s.clauses[0].params.some(p => this.hasLit(p))) { const c = s.clauses[0]; return mk(c, c.isBlock); }
    const f = new Closure([], null, env, true, s.name); f.clauses = s.clauses; f.decl = true; return f;
  }
  runBlock(stmts, env) { const r = this.exec(stmts, env); return r ? r.ret : this.last; } /* без return значение блока = значение его последнего выражения */

  /* ---- операторы ---- */
  hoist(stmts, env) {
    for (const s of stmts) {
      if (s.type === 'FnDecl') {
        const ex = env.vars.get(s.name);
        if (ex) {
          if (ex.v instanceof Closure && ex.v.clauses && s.clauses) { ex.v.clauses = ex.v.clauses.concat(s.clauses); continue; } // ещё один случай уже объявленной функции
          throw this.err('name "' + s.name + '" is already defined in this scope', s);
        }
        env.vars.set(s.name, { v: this.mkFn(s, env), mut: false });
      } else if (s.type === 'TypeDecl') {
        if (env.vars.has(s.name)) throw this.err('name "' + s.name + '" is already defined in this scope', s);
        env.vars.set(s.name, { v: new TypeDef(s.name, s.fields, env), mut: false });
      }
    }
  }
  exec(stmts, env) {
    if (stmts.hd === undefined) stmts.hd = stmts.some(s => s.type === 'FnDecl' || s.type === 'TypeDecl');
    if (stmts.hd) this.hoist(stmts, env);
    this.last = null;
    const last = stmts.length - 1;
    for (let i = 0; i <= last; i++) { const r = this.execStmt(stmts[i], env, i === last); if (r) return r; }
    return undefined;
  }
  execStmt(s, env, isLast) {
    this.last = null;
    switch (s.type) {
      case 'Return': { const rv = s.value ? this.ev(s.value, env) : null; if (s.prop) throw new RetSig(rv); return { ret: rv }; }
      case 'ExprStmt': {
        const v = this.ev(s.expr, env);
        if (s.expr.type === 'Assign') this.last = v;
        else if (v instanceof Stream && !isLast) for (const _ of v) { /* поток на уровне оператора выполняется до конца; последний оператор блока отдаёт поток как значение */ }
        else this.last = v;
        break;
      }
      case 'Destr': this.evDestr(s, env); break;
    }
    return undefined;
  }
  evDestr(s, env) {
    const v = this.ev(s.value, env);
    this.destructure(s.pat, v, env, s.op === ':=', s);
    return null;
  }
  patKey(q, env, n) {
    if (!q.keyExpr) return q.key;
    const k = this.ev(q.keyExpr, env);
    if (typeof k !== 'string') throw this.err('pattern key must be a string, got ' + typeOf(k), n);
    return k;
  }
  /* распаковка в переменные (мягкая: недостающее = none) */
  destructure(p, v, env, mut, n) {
    if (p.k === 'id') { if (p.name !== '_') env.vars.set(p.name, { v, mut }); return; }
    if (p.k === 'obj') {
      if (!isPlain(v)) throw this.err('cannot destructure ' + typeOf(v) + ' as object: expected object', n);
      for (const q of p.props) {
        const key = this.patKey(q, env, n);
        const val = Object.prototype.hasOwnProperty.call(v, key) ? v[key] : null;
        this.destructure(q.pat.k === 'dyn' ? { k: 'id', name: key } : q.pat, val, env, mut, n);
      }
      return;
    }
    if (p.k === 'arr') {
      if (!Array.isArray(v)) throw this.err('cannot destructure ' + typeOf(v) + ' as array: expected array', n);
      p.items.forEach((q, i) => this.destructure(q, i < v.length ? v[i] : null, env, mut, n));
      if (p.rest) env.vars.set(p.rest, { v: v.slice(p.items.length), mut });
      return;
    }
    throw this.err('unsupported pattern', n);
  }
  /* строгое сопоставление для match */
  matchPat(p, v, env, n) {
    switch (p.k) {
      case 'id': if (p.name !== '_') env.vars.set(p.name, { v, mut: false }); return true;
      case 'typed': {
        const b = env.lookup(p.type);
        let ok;
        if (b && b.v instanceof TypeDef) ok = hasType(v, b.v);
        else if (TYPENAMES.has(p.type)) ok = matchTypeName(p.type, v);
        else throw this.err('unknown type "' + p.type + '" in function header', n);
        if (ok && isPlain(v) && b && b.v instanceof TypeDef && p.pat.k === 'obj')   /* опечатка в имени поля не должна молча не совпадать */
          for (const q of p.pat.props) if (!Object.prototype.hasOwnProperty.call(v, q.key)) throw this.err('type ' + p.type + ' has no field "' + q.key + '"', n);
        return ok && this.matchPat(p.pat, v, env, n);
      }
      case 'lit': return eq(this.ev(p.expr, env), v);
      case 'guard': { if (!this.matchPat(p.pat, v, env, n)) return false; const r = this.ev(p.expr, env); if (typeof r !== 'boolean') throw this.err('"when" condition must be bool, got ' + typeOf(r), n); return r; }
      case 'cond': { const e2 = new Env(env); e2.vars.set('$subject', { v, mut: false }); const r = this.ev(p.expr, e2); if (typeof r !== 'boolean') throw this.err('pattern condition must be bool, got ' + typeOf(r), n); if (r && p.name) env.vars.set(p.name, { v, mut: false }); return r; }
      case 'obj':
        if (!isPlain(v)) return false;
        for (const q of p.props) { const key = this.patKey(q, env, n); if (!Object.prototype.hasOwnProperty.call(v, key)) return false; if (!this.matchPat(q.pat.k === 'dyn' ? { k: 'id', name: key } : q.pat, v[key], env, n)) return false; }
        return true;
      case 'arr':
        if (!Array.isArray(v)) return false;
        if (p.rest ? v.length < p.items.length : v.length !== p.items.length) return false;
        for (let i = 0; i < p.items.length; i++) if (!this.matchPat(p.items[i], v[i], env, n)) return false;
        if (p.rest) env.vars.set(p.rest, { v: v.slice(p.items.length), mut: false });
        return true;
    }
    return false;
  }

  findBinding(env, name) {
    let crossed = false;
    for (let e = env; e; e = e.parent) { const b = e.vars.get(name); if (b) return { b, crossed, env: e }; if (e.par) crossed = true; }
    return null;
  }
  checkWritable(f, name, n) {
    if (!f.b.mut) throw this.err('"' + name + '" is a constant (declared with =)', n);
    if (f.crossed) throw this.err('cannot assign to outer variable "' + name + '" inside ::par', n);
  }
  /* менять содержимое массива/объекта: имя изменяемое и значение пришло не как константа */
  checkContent(f, name, n) {
    this.checkWritable(f, name, n);
    if (f.b.frozenRef) throw this.err('"' + name + '" is a constant argument: its contents cannot be modified', n);
  }
  rootIdent(t) { while (t && (t.type === 'Member' || t.type === 'Index')) t = t.obj; return t && t.type === 'Ident' ? t : null; }
  requireMutable(node, env, n) {
    const r = this.rootIdent(node);
    if (!r) throw this.err('cannot modify a value that is not stored in a mutable variable', n);
    const f = this.findBinding(env, r.name);
    if (!f) throw this.err('undefined variable "' + r.name + '"', n);
    this.checkContent(f, r.name, n);
  }

  evAssign(n, env) {
    const t = n.target, op = n.op;
    const val = this.ev(n.value, env);
    if (t.type === 'Ident') {
      const name = t.name;
      this.checkAlias(n, op, val, env);
      if (op === '=') {
        const own = env.vars.get(name);
        if (own) throw this.err(own.mut ? '"' + name + '" is already declared as mutable' : '"' + name + '" is already declared as a constant', n);
        const outer = this.findBinding(env, name);
        if (outer && outer.b.mut) throw this.err('"' + name + '" is a mutable variable of an outer scope', n);
        env.vars.set(name, { v: val, mut: false }); return val;
      }
      const f = this.findBinding(env, name);
      if (op === ':=') {
        if (!f || f.env === this.globals) { env.vars.set(name, { v: val, mut: true }); return val; }   /* встроенные имена можно перекрыть своей переменной */
        this.checkWritable(f, name, n); if (f.b.w) return this.watchStoreVar(f.b, val, n); f.b.v = val; return val;
      }
      if (!f) throw this.err('undefined variable "' + name + '"', n);
      if (Array.isArray(f.b.v)) this.checkContent(f, name, n); else this.checkWritable(f, name, n);
      if (f.b.w) return this.watchStoreVar(f.b, this.compound(op, f.b.v, val, n), n);
      f.b.v = this.compound(op, f.b.v, val, n);
      return f.b.v;
    }
    if (op === '=' && !(t.type === 'Member' && this.opts.page)) throw this.err('cannot assign to a field or element with =', n);
    const root = this.rootIdent(t);
    let cont0;
    if (t.type === 'Member') {   /* поле объекта страницы: el.text := "…", query("#x").value := "" */
      cont0 = this.ev(t.obj, env);
      if (cont0 instanceof HostObj) { const cur = op === ':=' || op === '=' ? null : cont0.get(t.name, this, n); const nv = op === ':=' || op === '=' ? val : this.compound(op, cur, val, n); cont0.set(t.name, nv, this, n); return nv; }
    }
    if (op === '=') throw this.err('cannot assign a field or element with =', n);
    if (!root) throw this.err('cannot assign to an expression result', n);
    const f = this.findBinding(env, root.name);
    if (!f) throw this.err('undefined variable "' + root.name + '"', n);
    this.checkContent(f, root.name, n);
    const cont = cont0 !== undefined ? cont0 : this.ev(t.obj, env);
    if (t.type === 'Member') {
      if (!isPlain(cont)) throw this.err('cannot assign a field of ' + typeOf(cont) + '', n);
      const cur = Object.prototype.hasOwnProperty.call(cont, t.name) ? cont[t.name] : null;
      const nv = op === ':=' ? val : this.compound(op, cur, val, n);
      if (this.fieldW !== undefined && this.fieldW.has(cont)) return this.watchStoreField(cont, t.name, nv, n);
      cont[t.name] = nv;
      return cont[t.name];
    }
    let idx = this.ev(t.index, env);
    if (Array.isArray(cont)) {
      if (typeof (idx = ci(idx)) !== 'bigint') throw this.err('array index must be int, got ' + typeOf(idx), n);
      const i = Number(idx) < 0 ? cont.length + Number(idx) : Number(idx);
      if (i < 0 || i >= cont.length) throw this.err('index ' + idx + ' out of range for array of length ' + cont.length, n);
      cont[i] = op === ':=' ? val : this.compound(op, cont[i], val, n);
      return cont[i];
    }
    if (isPlain(cont)) {
      const k = String(idx);
      const cur = Object.prototype.hasOwnProperty.call(cont, k) ? cont[k] : null;
      const nv = op === ':=' ? val : this.compound(op, cur, val, n);
      if (this.fieldW !== undefined && this.fieldW.has(cont)) return this.watchStoreField(cont, k, nv, n);
      cont[k] = nv;
      return cont[k];
    }
    throw this.err('cannot assign an element of ' + typeOf(cont), n);
  }
  /* b = a, где a — изменяемое имя массива/объекта: ошибка; b := a, где a — константа: тоже ошибка */
  checkAlias(n, op, val, env) {
    if (n.value.type !== 'Ident' || !(Array.isArray(val) || isPlain(val))) return;
    const src = this.findBinding(env, n.value.name);
    if (!src || src.b.param) return;
    if (op === '=' && src.b.mut) throw this.err('cannot alias mutable "' + n.value.name + '" as constant "' + n.target.name + '"', n);
    if (op === ':=' && !src.b.mut) throw this.err('cannot alias constant "' + n.value.name + '" as mutable "' + n.target.name + '"', n);
  }
  compound(op, cur, val, n) {
    if (op === '+=') { if (Array.isArray(cur)) { cur.push(val); return cur; } return this.binop('+', cur, val, n); }
    if (op === '-=') {
      if (Array.isArray(cur)) {
        if (typeof val !== 'bigint' || val < 0n) throw this.err('array -= k: k must be int >= 0', n);
        if (Number(val) > cur.length) throw this.err('cannot remove ' + val + ' elements: array length is ' + cur.length, n);
        cur.length = cur.length - Number(val); return cur;
      }
      return this.binop('-', cur, val, n);
    }
    return this.binop(op[0], cur, val, n);
  }

  /* ---- выражения ---- */
  ev(n, env) {
    const t = n.type;
    if (t === 'Ident') {
      for (let e = env; e; e = e.parent) { const b = e.vars.get(n.name); if (b !== undefined) return b.v; }
      return this.undefVarOrMethod(n.name, env, n);
    }
    if (t === 'Str' || t === 'Bool' || (t === 'Num' && n.txt === undefined)) return n.v;
    switch (t) {
      case 'Num': if (n.txt !== undefined && (DEC.prec > 0 || n.dec) && !(n.v instanceof Dec)) return n.dv || (n.dv = decParse(n.txt)); return n.v;
      case 'Str': case 'Bool': return n.v;
      case 'None': return null;
      case 'Ident': { const b = env.lookup(n.name); if (!b) return this.undefVarOrMethod(n.name, env, n); return b.v; }
      case 'Arr': {
        const out = []; let mo = null;   /* [...a, ...b]: если все элементы — spread объектов, это слияние объектов (позже стоящие ключи побеждают) */
        for (const x of n.items) {
          if (x.type === 'Spread') {
            const v = this.ev(x.arg, env);
            if (isPlain(v)) {
              if (out.length > 0 || n.items.some(q => q.type !== 'Spread')) throw this.err('cannot mix an object spread with array elements; to merge objects write [...a, ...b], to add a field write [...a, key: value]', n);
              if (!mo) mo = {};
              Object.assign(mo, v); continue;
            }
            if (mo) throw this.err('cannot mix an object spread with an array spread: [...a, ...b] needs all objects or all arrays', n);
            for (const y of this.iterOf(v, x)) out.push(y);
          } else out.push(this.ev(x, env));
        }
        return mo || out;
      }
      case 'Obj': {
        const o = {};
        for (const p of n.props) {
          if (p.spread) { const v = this.ev(p.value, env); if (!isPlain(v)) throw this.err('spread into object requires an object, got ' + typeOf(v), n); Object.assign(o, v); } else o[p.key] = this.ev(p.value, env);
        }
        return o;
      }
      case 'IStr': return this.interpret(n.v, env, n);
      case 'IFmt': { let o = ''; for (const x of n.parts) o += typeof x === 'string' ? x : str(this.ev(x, env)); return o; }
      case 'Chain': {
        let prev = this.ev(n.terms[0], env);
        for (let i = 0; i < n.ops.length; i++) {
          const cur = this.ev(n.terms[i + 1], env);
          if (!this.cmp(n.ops[i], prev, cur, n)) return false;
          prev = cur;
        }
        return true;
      }
      case 'Un': {
        const a = this.ev(n.arg, env);
        if (n.op === '-') { if (!isNum(a)) throw this.err('unary - requires a number, got ' + typeOf(a), n); return a instanceof Dec ? decNeg(a) : -a; }
        if (typeof a !== 'boolean') throw this.err('not requires bool, got ' + typeOf(a), n);
        return !a;
      }
      case 'Bin': {
        if (n.fold) {
          let x = this.ev(n.fold.base, env);
          if (typeof x === 'bigint') return x + n.fold.total;
          for (let i = 0; i < n.fold.ops.length; i++) x = this.binop(n.fold.ops[i], x, n.fold.lits[i], n);
          return x;
        }
        if (n.op === 'and' || n.op === 'or') {
          const a = this.ev(n.left, env);
          if (typeof a !== 'boolean') throw this.err(n.op + ' requires bool on the left, got ' + typeOf(a), n);
          if (n.op === 'and' ? !a : a) return a;
          const b = this.ev(n.right, env);
          if (typeof b !== 'boolean') throw this.err(n.op + ' requires bool on the right, got ' + typeOf(b), n);
          return b;
        }
        if (n.op === 'is') return this.evIsType(n, env);
        if (n.op === 'in') return this.evIn(this.ev(n.left, env), this.ev(n.right, env), n);
        if (n.op === 'has') { const l = this.ev(n.left, env), r = this.ev(n.right, env); return this.evIn(r, l, n); }
        if (n.op === '??') { const a = this.ev(n.left, env); return (a === null || a instanceof PError) ? this.ev(n.right, env) : a; }
        return this.binop(n.op, this.ev(n.left, env), this.ev(n.right, env), n);
      }
      case 'Lambda': { markCap(env); const c = new Closure(n.params, n.body, env, n.isBlock, null); c.async = !!n.async; return c; }
      case 'Val': return n.v;
      case 'Block': try { return this.runBlock(n.body, new Env(env)); } catch (e) { if (e instanceof RetSig) return e.v; throw e; }
      case 'Try': { const v = this.ev(n.arg, env); if (v instanceof PError) { if (!(this.tryDepth > 0)) throw new PrismError(v.message, n.line); throw new TrySig(v); } return v; }
      case 'TryScope': { this.tryDepth = (this.tryDepth || 0) + 1; try { return this.ev(n.arg, env); } catch (e) { if (e instanceof TrySig) return e.v; throw e; } finally { this.tryDepth--; } }
      case 'Await': return this.syncAwait(this.ev(n.arg, env), n);
      case 'NCall': return this.evNCall(n, env);
      case 'Call': { const r = this.evCall(n, env); return r instanceof ArrChain ? Array.from(r) : r; }
      case 'Member': { if (n.name === 'diffs') { const w = this.watchChanges(n, env); if (w !== undefined) return w; } const o = this.ev(n.obj, env); if (n.opt && o === null) return null; const r = this.getMember(o, n.name, n, env); if (r instanceof Native && (isUniversal(o, n.name) || (isPlain(o) && AUTO_NATS.has(r.name)))) return this.callFn(r, [], false, n); if (r instanceof Native) { markCap(env); }
        if ((Array.isArray(o) || typeof o === 'string' || o instanceof Stream || typeof o === 'bigint' || typeof o === 'number' || typeof o === 'boolean') && (r instanceof Native || r instanceof Closure)) return this.callFn(r, [], false, n);   /* x.f без скобок = f(x) */
        return r; }
      case 'Index': return this.evIndex(this.ev(n.obj, env), this.ev(n.index, env), n);
      case 'Slice': return this.evSlice(n, env);
      case 'Match': return this.evMatch(n, env);
      case 'IsExpr': return this.evIs(n, env);
      case 'When': return this.evWhen(n, env);
      case 'Bind': return this.evBind(n, env);
      case 'Ctl': throw new LoopCtl(n.v, n.line);
      case 'Return': throw new RetSig(n.value ? this.ev(n.value, env) : null);
      case 'Foreach': return this.evForeach(n, env);
      case 'As': return this.evAs(n, env);
      case 'Assign': return this.evAssign(n, env);
    }
    throw this.err('unknown node ' + n.type, n);
  }
  /* значение без сворачивания цепочки над массивом (для поэлементного выполнения) */
  evIsType(n, env) {
    const v = this.ev(n.left, env);
    if (n.right.type !== 'Ident') throw this.err('expected a type name after is', n);
    const nm = n.right.name, b = env.lookup(nm);
    if (b && b.v instanceof TypeDef) return hasType(v, b.v);
    if (TYPENAMES.has(nm)) return matchTypeName(nm, v);
    throw this.err('unknown type "' + nm + '"', n);
  }
  evIn(a, b, n) {
    if (Array.isArray(b)) return b.some(x => eq(x, a));
    if (b instanceof Uint8Array) {
      if (typeof a === 'bigint') return a >= 0n && a < 256n && b.includes(Number(a));
      if (!(a instanceof Uint8Array)) throw this.err('`bytes has x` needs x to be an int or bytes, got ' + typeOf(a), n);
      if (a.length === 0) return true;
      for (let i = 0; i + a.length <= b.length; i++) { let j = 0; while (j < a.length && b[i + j] === a[j]) j++; if (j === a.length) return true; } return false;
    }
    if (typeof b === 'string') { if (typeof a !== 'string') throw this.err('`text has x` needs x to be a string, got ' + typeOf(a), n); return b.includes(a); }
    if (isPlain(b)) return Object.prototype.hasOwnProperty.call(b, str(a));
    if (b instanceof Stream) {
      if (b.range && isNum(a)) {
        if (typeof a === 'number' && !Number.isInteger(a)) return false;
        const x = BigInt(a), { s, e, st } = b.range;
        if (st > 0n) return x >= s && (e === null || x < e) && (x - s) % st === 0n;
        return x <= s && (e === null || x > e) && (s - x) % (-st) === 0n;
      }
      for (const y of b) if (eq(y, a)) return true;
      return false;
    }
    throw this.err('"has" is not supported for ' + typeOf(b), n);
  }
  evRaw(n, env) { return n.type === 'Call' ? this.evCall(n, env) : this.ev(n, env); }
  evIs(n, env) {
    for (const arm of n.arms) {
      if (arm.cond) {
        const r = this.ev(arm.cond, env);
        if (typeof r !== 'boolean') throw this.err('is condition must be bool, got ' + typeOf(r), arm);
        if (!r) continue;
      }
      return arm.block ? this.runBlock(arm.body, new Env(env)) : this.ev(arm.body, env);
    }
    return null;
  }
  evWhen(n, env) {
    const c = this.ev(n.cond, env);
    if (typeof c !== 'boolean') throw this.err('when condition must be bool, got ' + typeOf(c), n);
    if (!c) return null;
    const f = this.ev(n.fn, env);
    if (!(f instanceof Closure || f instanceof Native)) throw this.err('when requires a callback function on the left, got ' + typeOf(f), n);
    return this.callFn(f, [], false, n);
  }
  evBind(n, env) {
    const f = this.ev(n.callee, env);
    if (!(f instanceof Closure || f instanceof Native)) throw this.err('f:(...) requires a function, got ' + typeOf(f), n);
    const args = n.args.map(a => this.ev(a, env));
    const bn = new Native((f.name || 'call') + ':(…)', extra => {
      if (extra.length) throw this.err('bound call f:(...) takes no arguments, got ' + extra.length, n);
      return this.callFn(f, args, false, n);
    });
    bn.deferred = true; return bn;
  }
  evCall(n, env) {
    let f;
    if (n.callee.type === 'Member') {
      if (n.callee.name === 'guard' && n.args.length === 1) { const w = this.watchGuard(n, env); if (w !== undefined) return w; }
      const recv = this.evRaw(n.callee.obj, env);
      if (n.callee.opt && recv === null) return null;
      f = this.getMember(recv, n.callee.name, n.callee, env);
      if (f instanceof Closure && isPlain(recv) && !Array.isArray(recv) && Object.prototype.hasOwnProperty.call(recv, n.callee.name)) {   /* o.f(): внутри функции-поля доступно this */
        const f2 = Object.assign(Object.create(Object.getPrototypeOf(f)), f), e2 = new Env(f.env);
        e2.vars.set('this', { v: recv, mut: true });
        f2.env = e2; f = f2;
      }
      if (recv instanceof PError && !(f instanceof Closure || f instanceof Native)) {
        if (recv.ex && Object.prototype.hasOwnProperty.call(recv.ex, n.callee.name)) throw this.err('"' + n.callee.name + '" is a field of the error, not a method: write e.' + n.callee.name + ' without ()', n);
        throw this.err('an error value has fields .message, .kind, .line (and .status, .body, .headers for http errors) and the methods .on_error(h) and .or(default)', n);
      }
    } else f = this.ev(n.callee, env);
    const na = n.args, args = new Array(na.length);
    let hasObj = false;
    for (let i = 0; i < na.length; i++) { const a = this.ev(na[i], env); args[i] = a; if (typeof a === 'object' && a !== null && (Array.isArray(a) || isPlain(a))) hasObj = true; }
    const muts = hasObj && f instanceof Closure ? na.map(a => this.isMutPath(a, env)) : undefined; /* нужны только для массивов и объектов */
    if (!(f instanceof Closure || f instanceof Native || f instanceof TypeDef)) throw this.err('cannot call ' + this.calleeText(n.callee) + ': it is ' + typeOf(f) + (f === null ? '' : ' ' + repr(f)) + ', not a function' + (f === null ? ' (variable or member is not defined, or holds none)' : ''), n);
    try { return this.callFn(f, args, false, n, muts); }
    catch (e) { if (e instanceof PrismError && e.line == null) { e.line = n.line; if (n.col != null && n.col >= 0) e.col = n.col; } throw e; }
  }
  /* вызов с именованными аргументами и ...obj */
  evNCall(n, env) {
    const f = this.ev(n.callee, env);
    const pos = [], nn = [], nv = [];
    n.args.forEach((a, i) => {
      const an = n.names[i], v = this.ev(a, env);
      if (an === null || an === undefined) pos.push(v);
      else if (an === '...') {
        if (Array.isArray(v)) pos.push(...v);
        else if (isPlain(v)) for (const k of Object.keys(v)) { nn.push(k); nv.push(v[k]); }
        else throw this.err('... in a call needs an array or an object, got ' + typeOf(v), n);
      } else { nn.push(an); nv.push(v); }
    });
    if (!(f instanceof Closure || f instanceof Native || f instanceof TypeDef)) throw this.err('cannot call ' + this.calleeText(n.callee) + ': it is ' + typeOf(f), n);
    try {
      if (!nn.length) return this.callFn(f, pos, false, n);
      return this.callNamed(f, pos, nn, nv, n);
    } catch (e) { if (e instanceof PrismError && e.line == null) { e.line = n.line; if (n.col != null && n.col >= 0) e.col = n.col; } throw e; }
  }
  pName(p) { return p.k === 'id' ? p.name : (p.k === 'typed' && p.pat && p.pat.k === 'id') ? p.pat.name : null; }
  callNamed(f, pos, nn, nv, n) {
    if (f instanceof TypeDef) {
      const cnt = f.fields.length, full = new Array(cnt), set = new Array(cnt).fill(false);
      nn.forEach((k, i) => {
        const j = f.fields.findIndex(x => x.name === k);
        if (j < 0) throw this.err(f.name + ' has no field "' + k + '"', n);
        if (set[j]) throw this.err('argument "' + k + '" is given twice', n);
        full[j] = nv[i]; set[j] = true;
      });
      let p = 0; for (let j = 0; j < cnt; j++) if (!set[j] && p < pos.length) { full[j] = pos[p++]; set[j] = true; }
      if (p < pos.length) throw this.err(f.name + ' takes at most ' + cnt + ' arguments, got ' + (pos.length + nn.length), n);
      let last = -1; for (let j = 0; j < cnt; j++) if (set[j]) last = j;
      for (let j = 0; j <= last; j++) if (!set[j]) {
        if (f.fields[j].def) full[j] = this.ev(f.fields[j].def, f.env);
        else throw this.err('missing argument "' + f.fields[j].name + '" in ' + f.name, n);
      }
      return this.construct(f, full.slice(0, last + 1), n);
    }
    if (f instanceof Native) throw this.err('named arguments are not supported for built-in functions', n);
    const cls = f.clauses ? f.clauses : [f];
    let why = '';
    for (const c of cls) {
      if (c.synth) continue;
      const params = c.params, np = params.length, full = new Array(np), set = new Array(np).fill(false);
      let ok = true;
      for (let k = 0; k < nn.length && ok; k++) {
        const j = params.findIndex(q => this.pName(q) === nn[k]);
        if (j < 0) { why = 'unknown argument "' + nn[k] + '"'; ok = false; }
        else if (set[j]) { why = 'argument "' + nn[k] + '" is given twice'; ok = false; }
        else { full[j] = nv[k]; set[j] = true; }
      }
      if (!ok) continue;
      let p = 0; for (let j = 0; j < np; j++) if (!set[j] && p < pos.length) { full[j] = pos[p++]; set[j] = true; }
      if (p < pos.length) { why = 'too many arguments: the function takes ' + np + ', got ' + (pos.length + nn.length); continue; }
      let de = null;
      for (let j = 0; j < np && ok; j++) if (!set[j]) {
        const pn = this.pName(params[j]);
        if (!c.defs || !c.defs[j]) { why = 'missing argument' + (pn ? ' ' + pn : ''); ok = false; break; }
        if (!de) { de = new Env(f.env, false); params.forEach((q, i) => { const qn = this.pName(q); if (set[i] && qn) de.vars.set(qn, { v: full[i], mut: true, param: true }); }); }
        const dv = this.ev(c.defs[j], de); full[j] = dv; set[j] = true; if (pn) de.vars.set(pn, { v: dv, mut: true, param: true });
      }
      if (!ok) continue;
      return this.callFn(f, full, false, n);
    }
    throw this.err(why || 'no function clause matches these arguments', n);
  }
  calleeText(c) {
    if (c.type === 'Ident') return '"' + c.name + '"';
    if (c.type === 'Member') { const o = c.obj; const t = o.type === 'Ident' ? o.name : o.type === 'Member' ? this.calleeText(o).slice(1, -1) : '…'; return '"' + t + '.' + c.name + '"'; }
    return 'the expression';
  }
  evIndex(o, i, n) {
    i = ci(i);
    if (o instanceof Uint8Array) { if (typeof i !== 'bigint') throw this.err('index must be int, got ' + typeOf(i), n); const k = Number(i) < 0 ? o.length + Number(i) : Number(i); return k < 0 || k >= o.length ? null : BigInt(o[k]); }
    if (Array.isArray(o) || typeof o === 'string') {
      if (typeof i !== 'bigint') throw this.err('index must be int, got ' + typeOf(i) + (typeof i === 'number' ? '' : ''), n);
      const L = typeof o === 'string' ? sLen(o) : o.length;
      const k = Number(i) < 0 ? L + Number(i) : Number(i);
      if (k < 0 || k >= L) return null;
      return typeof o === 'string' ? sAt(o, k) : o[k];
    }
    if (isPlain(o)) { const k = String(i); return Object.prototype.hasOwnProperty.call(o, k) ? o[k] : null; }
    if (o instanceof HostObj) { const v = o.get(String(i), this, n); return v === undefined ? null : v; }   /* touches[0], nodeList[2] */
    throw this.err('cannot index ' + typeOf(o), n);
  }
  /* срез a[от..до]: конец не включается, отрицательные счёт с конца, выход за границы обрезается */
  evSlice(n, env) {
    const o = n.obj.arr || this.ev(n.obj, env);
    const isS = typeof o === 'string', isB = o instanceof Uint8Array;
    if (o instanceof Stream) {   /* s[a..b] у потока: без отрицательных границ и шага — ленивые skip/take, иначе через массив */
      const bv = (node, d) => { if (!node) return d; const v = ci(this.ev(node, env)); if (typeof v !== 'bigint') throw this.err('slice bounds must be int, got ' + typeOf(v), n); return v; };
      const a = bv(n.start, 0n), b = bv(n.end, -1n);
      if (!n.step && a >= 0n && (!n.end || b >= 0n)) {
        let r = o;
        if (a > 0n) r = this.getMember(r, 'skip', n, env).fn([a]);
        if (n.end) r = this.getMember(r, 'take', n, env).fn([b > a ? b - a : 0n]);
        return r;
      }
      return this.evSlice(Object.assign({}, n, { obj: { type: 'Lit', arr: Array.from(o) } }), env);
    }
    if (!isS && !isB && !Array.isArray(o)) throw this.err('slice requires an array, string or bytes, got ' + typeOf(o), n);
    const bound = (node, dflt) => {
      if (!node) return dflt;
      let v = this.ev(node, env);
      if (typeof (v = ci(v)) !== 'bigint') throw this.err('slice bounds must be int, got ' + typeOf(v), n);
      return Number(v);
    };
    const L = isS ? sLen(o) : o.length;
    let step = 1;
    if (n.step) {
      let sv = this.ev(n.step, env);
      if (typeof (sv = ci(sv)) !== 'bigint') throw this.err('slice step must be an int, got ' + typeOf(sv), n);
      if (sv === 0n) throw this.err('slice step cannot be 0', n);
      step = sv > 1000000000n ? 1000000000 : sv < -1000000000n ? -1000000000 : Number(sv);
    }
    const lower = step > 0 ? 0 : -1, upper = step > 0 ? L : L - 1;
    const clampB = v => { if (v < 0) v += L; return v < lower ? lower : v > upper ? upper : v; };
    const a = n.start ? clampB(bound(n.start, 0)) : (step > 0 ? lower : upper);
    const b = n.end ? clampB(bound(n.end, 0)) : (step > 0 ? upper : lower);
    if (isB) { if (step === 1) return a >= b ? new Uint8Array(0) : o.slice(a, b); const ix = []; if (step > 0) for (let i = a; i < b; i += step) ix.push(i); else for (let i = a; i > b; i += step) ix.push(i); return Uint8Array.from(ix.map(i => o[i])); }
    if (step === 1) {
      if (a >= b) return isS ? '' : [];
      return isS ? sSlice(o, a, b) : o.slice(a, b);
    }
    const out = [];
    if (step > 0) for (let i = a; i < b; i += step) out.push(i); else for (let i = a; i > b; i += step) out.push(i);
    if (isS) { const chars = Array.from(o); return out.map(i => chars[i]).join(''); }
    return out.map(i => o[i]);
  }
  matchArm(arm, subj, env) {
    const aenv = new Env(env);
    aenv.vars.set('$subject', { v: subj, mut: false });
    let ok;
    if (arm.kind === 'else') ok = true;
    else if (arm.kind === 'pat') ok = this.matchPat(arm.pat, subj, aenv, arm);
    else {
      const ex = arm.expr;
      const tb = ex.type === 'Ident' ? env.lookup(ex.name) : null;
      if (tb && tb.v instanceof TypeDef) ok = hasType(subj, tb.v);
      else if (ex.type === 'Ident' && TYPENAMES.has(ex.name)) ok = matchTypeName(ex.name, subj);
      else {
        const r = this.ev(ex, aenv);
        ok = typeof r === 'boolean' ? r : eq(r, subj);
      }
    }
    if (ok && arm.guard) {
      const g = this.ev(arm.guard, aenv);
      if (typeof g !== 'boolean') throw this.err('match: the condition after "when" must be a bool, got ' + typeOf(g), arm);
      ok = g;
    }
    return ok ? aenv : null;
  }
  evMatch(n, env) {
    const subj = this.ev(n.subject, env);
    for (const arm of n.arms) {
      const aenv = this.matchArm(arm, subj, env);
      if (aenv) return arm.block ? this.runBlock(arm.body, aenv) : this.ev(arm.body, aenv);
    }
    return null;
  }
  iterOf(v, n) {
    if (Array.isArray(v) || v instanceof Stream) return v;
    if (typeof v === 'string') return Array.from(v);
    if (v instanceof Uint8Array) return Array.from(v, x => BigInt(x));
    throw this.err('cannot iterate over ' + typeOf(v), n);
  }
  /* ---- слежение: x.changes / x.guard(f) ---- */
  watchFind(r, env, what, n) {
    const has = (v, k) => isPlain(v) && !Array.isArray(v) && Object.prototype.hasOwnProperty.call(v, k);
    if (r.type === 'Ident') {
      const f = this.findBinding(env, r.name);
      if (!f || has(f.b.v, what)) return undefined;
      if (!f.b.mut) throw this.err('"' + r.name + '" is a constant (declared with =): nothing to watch', n);
      return f.b.w || (f.b.w = { guard: null, regs: [] });
    }
    if (r.type === 'Member') {
      let p = r.obj; while (p.type === 'Member') p = p.obj;
      if (p.type !== 'Ident') return undefined;
      const c = this.ev(r.obj, env);
      if (!isPlain(c) || Array.isArray(c)) return undefined;
      if (has(c, r.name) && has(c[r.name], what)) return undefined;
      if (this.fieldW === undefined) this.fieldW = new WeakMap();
      let m = this.fieldW.get(c); if (!m) this.fieldW.set(c, m = new Map());
      let t = m.get(r.name); if (!t) m.set(r.name, t = { guard: null, regs: [] });
      return t;
    }
    return undefined;
  }
  watchChanges(n, env) { const t = this.watchFind(n.obj, env, 'diffs', n); return t === undefined ? undefined : new WatchStream(t, [], false); }
  watchGuard(n, env) {
    const t = this.watchFind(n.callee.obj, env, 'guard', n);
    if (t === undefined) return undefined;
    const g = this.ev(n.args[0], env);
    if (g !== null && !(g instanceof Closure || g instanceof Native || g instanceof TypeDef)) throw this.err('guard expects a function (or none to remove the guard), got ' + typeOf(g), n);
    t.guard = g; return null;
  }
  watchStoreVar(b, nv, n) {
    const t = b.w;
    if (t.guard !== null) nv = this.callFn(t.guard, [nv], false, n);
    const old = b.v; b.v = nv;
    if (!eq(old, nv)) this.watchFire(t, nv, old, n);
    return nv;
  }
  watchStoreField(o, k, nv, n) {
    const t = this.fieldW.get(o).get(k);
    if (!t) { o[k] = nv; return nv; }
    if (t.guard !== null) nv = this.callFn(t.guard, [nv], false, n);
    const old = Object.prototype.hasOwnProperty.call(o, k) ? o[k] : null;
    o[k] = nv;
    if (!eq(old, nv)) this.watchFire(t, nv, old, n);
    return nv;
  }
  watchRegister(ws, f, n) {
    ws.tgt.regs.push({ active: true, f, withOld: ws.withOld, stages: ws.stages.map(s => ({ k: s.k, g: s.g, n: s.n, i: 0, buf: [], seen: new Set(), done: false })) });
    return null;
  }
  watchFire(t, nv, old, n) {
    for (const reg of t.regs.slice()) {
      if (!reg.active) continue;
      let v = reg.withOld ? [nv, old] : nv, emit = true;
      for (const st of reg.stages) {
        try {
          switch (st.k) {
            case 'map': v = st.g(v); break;
            case 'filter': if (!st.g(v)) emit = false; break;
            case 'take': if (st.i >= st.n) { reg.active = false; emit = false; } else st.i++; break;
            case 'skip': if (st.i < st.n) { st.i++; emit = false; } break;
            case 'take_while': if (!st.g(v)) { reg.active = false; emit = false; } break;
            case 'skip_while': if (!st.done) { if (st.g(v)) emit = false; else st.done = true; } break;
            case 'window': st.buf.push(v); if (st.buf.length > st.n) st.buf.shift(); if (st.buf.length === st.n) v = st.buf.slice(); else emit = false; break;
            case 'enumerate': v = [BigInt(st.i++), v]; break;
            case 'unique': { const key = repr(v); if (st.seen.has(key)) emit = false; else st.seen.add(key); break; }
          }
        } catch (e) { if (e instanceof LoopCtl) { if (e.ctl === 2) reg.active = false; emit = false; } else throw e; }
        if (!emit) break;
      }
      if (!emit) continue;
      try {
        const f = reg.f;
        if (reg.withOld && f instanceof Closure && !f.clauses && f.params && f.params.length >= 2) this.callFn(f, [v[0], v[1]], false, n);
        else { const rv = this.callFn(f, [v], false, n); if (rv instanceof Stream) for (const _ of rv); }
      } catch (e) { if (e instanceof LoopCtl) { if (e.ctl === 2) reg.active = false; } else throw e; }
    }
  }
  evForeach(n, env) {
    const raw = this.evRaw(n.src, env);
    const f = this.ev(n.fn, env);
    /* next/stop: LoopCtl из тела; возвращает true, если нужно остановиться */
    const call = (args) => {
      try { this.loopcall = !n.par; const rv = this.callFn(f, args, n.par, n); if (rv instanceof Stream) for (const _ of rv); return false; }
      catch (e) { this.loopcall = false; if (e instanceof LoopCtl) { if (n.par) throw this.err('next/stop cannot be used in ::par', n); return e.ctl === 2; } throw e; }
    };
    if (raw instanceof WatchStream) return this.watchRegister(raw, f, n);
    if (n.pairs) {
      if (isPlain(raw)) { for (const k of Object.keys(raw)) if (call([k, raw[k]])) break; return null; }
      let i = 0n; for (const x of this.iterOf(raw, n)) if (call([i++, x])) break;
      return null;
    }
    if (raw instanceof Listenable) { raw.listen(x => { try { call([x]); } catch (e) { if (this.opts.onError) this.opts.onError(e); else throw e; } if (this.pagePump) this.pagePump(); }); return null; }   /* поток событий: тело вызывается на каждое событие */
    const src = this.iterOf(raw, n);
    if (n.par && src instanceof Stream && src.stateful) throw this.err('::par cannot be used on a stateful stream', n);
    if (f instanceof Closure && !f.clauses && !f.async && f.params.length === 1 && f.params[0].k === 'id') {
      /* простое тело: одно окружение на все итерации, пока его не захватило замыкание */
      const pn = f.params[0].name, body = f.body, blk = f.isBlock, par = n.par;
      let env = null;
      const drain = r => { const lv = r ? r.ret : this.last; if (lv instanceof Stream) for (const _ of lv); };
      const step = x => {
        if (env === null || env.cap) { env = new Env(f.env, par); env.vars.set(pn, { v: x, mut: true, param: true, frozenRef: false }); }
        else { const vm = env.vars; vm.clear(1); const b = vm.v[0]; b.v = x; b.mut = true; b.param = true; b.frozenRef = false; b.w = undefined; }
        try { if (blk) drain(this.exec(body, env)); else { const rv = this.ev(body, env); if (rv instanceof Stream) for (const _ of rv); } }
        catch (e) { if (e instanceof LoopCtl) { if (par) throw this.err('next/stop cannot be used in ::par', n); return e.ctl === 2; } throw e; }
        return false;
      };
      if (src instanceof Stream && src.range !== undefined && !(src instanceof ArrChain)) { /* range без генератора */
        const { s, e, st } = src.range;
        if (st > 0n) { for (let i = s; e === null || i < e; i += st) if (step(i)) break; } else { for (let i = s; e === null || i > e; i += st) if (step(i)) break; }
      } else for (const x of src) if (step(x)) break;
      return null;
    }
    for (const x of src) if (call([x])) break;
    return null;
  }
  evAs(n, env) {
    let src = this.ev(n.src, env);
    if (src instanceof Stream) src = Array.from(src);
    if (!Array.isArray(src)) throw this.err('"as [...]" requires an array of arrays, got ' + typeOf(src), n);
    return src.map((row, i) => {
      if (!Array.isArray(row)) throw this.err('row ' + (i + 1) + ' must be an array, got ' + typeOf(row), n);
      if (row.length !== n.fields.length) throw this.err('row ' + (i + 1) + ' has ' + row.length + ' values, schema has ' + n.fields.length + ' (' + n.fields.join(', ') + ')', n);
      const o = {}; n.fields.forEach((k, j) => { o[k] = row[j]; }); return o;
    });
  }

  /* ---- арифметика: int = BigInt, float = number ---- */
  num(v, op, n) {
    if (typeof v === 'boolean') return BigInt(v ? 1 : 0);
    if (!isNum(v)) throw this.err('operator ' + op + ' requires a number, got ' + typeOf(v) + (v instanceof PError ? ' (' + v.message + ')' : ''), n);
    return v;
  }
  arith(op, a, b, n) {
    a = this.num(a, op, n); b = this.num(b, op, n);
    if (a instanceof Dec || b instanceof Dec) return decArith(op, a, b);
    if (typeof a === 'bigint' && typeof b === 'bigint') {
      switch (op) {
        case '+': return a + b; case '-': return a - b; case '*': return a * b;
        case '%': return b === 0n ? new PError('division by zero') : ((a % b) + b) % b;
        case '**': return b >= 0n ? a ** b : DEC.prec > 0 ? decArith('**', a, b) : Math.pow(Number(a), Number(b));
      }
    }
    const x = Number(a), y = Number(b);
    switch (op) {
      case '+': return x + y; case '-': return x - y; case '*': return x * y;
      case '%': return y === 0 ? new PError('division by zero') : ((x % y) + y) % y;
      case '**': return Math.pow(x, y);
    }
  }
  add(a, b, n) {
    if (typeof a === 'string' || typeof b === 'string') return str(a) + str(b);
    if ((isNum(a) || typeof a === 'boolean') && (isNum(b) || typeof b === 'boolean')) return this.arith('+', a, b, n);
    if (a instanceof Uint8Array && b instanceof Uint8Array) { const r = new Uint8Array(a.length + b.length); r.set(a); r.set(b, a.length); return r; }
    if (Array.isArray(a)) return a.concat([b]); // arr + x: новый массив с x в конце
    throw this.err('cannot add ' + typeOf(a) + ' and ' + typeOf(b), n);
  }
  mul(a, b, n) {
    if (isNum(a) && isNum(b)) return this.arith('*', a, b, n);
    let s = null, k = null;
    if (typeof a === 'string' || Array.isArray(a)) b = ci(b); else if (typeof b === 'string' || Array.isArray(b)) a = ci(a);
    if ((typeof a === 'string' || Array.isArray(a)) && typeof b === 'bigint') { s = a; k = Number(b); }
    else if ((typeof b === 'string' || Array.isArray(b)) && typeof a === 'bigint') { s = b; k = Number(a); }
    if (s === null) throw this.err('cannot multiply ' + typeOf(a) + ' and ' + typeOf(b), n);
    if (k < 0) throw this.err('repeat count must be int >= 0', n);
    if (typeof s === 'string') return s.repeat(k);
    const out = []; for (let i = 0; i < k; i++) for (const x of s) out.push(deepCopy(x)); return out;
  }
  /* порядок: числа, строки, массивы (по элементам, более короткий префикс меньше); иначе null */
  order(a, b) {
    if (isNum(a) && isNum(b)) {
      if (a instanceof Dec || b instanceof Dec) { const x = toDec(a), y = toDec(b); if (x instanceof Dec && y instanceof Dec) return decCmp(x, y); a = Number(a); b = Number(b); }
      return a < b ? -1 : a > b ? 1 : 0;
    }
    if (typeof a === 'string' && typeof b === 'string') return a < b ? -1 : a > b ? 1 : 0;
    if (Array.isArray(a) && Array.isArray(b)) {
      const m = Math.min(a.length, b.length);
      for (let i = 0; i < m; i++) { const r = this.order(a[i], b[i]); if (r === null || r !== 0) return r; }
      return a.length < b.length ? -1 : a.length > b.length ? 1 : 0;
    }
    return null;
  }
  cmp(op, a, b, n) {
    const r = this.order(a, b);
    if (r === null) throw this.err('cannot compare ' + typeOf(a) + ' and ' + typeOf(b) + ' with ' + op, n);
    switch (op) { case '<': return r < 0; case '>': return r > 0; case '<=': return r <= 0; default: return r >= 0; }
  }
  binop(op, a, b, n) {
    if (typeof a === 'bigint' && typeof b === 'bigint') {
      switch (op) {
        case '+': return a + b; case '-': return a - b; case '*': return a * b;
        case '<': return a < b; case '>': return a > b; case '<=': return a <= b; case '>=': return a >= b;
        case '==': return a === b; case '!=': return a !== b;
        case '%': if (b !== 0n) { const r = a % b; return r !== 0n && (r < 0n) !== (b < 0n) ? r + b : r; } break;
      }
    } else if (typeof a === 'number' && typeof b === 'number') {
      switch (op) {
        case '+': return a + b; case '-': return a - b; case '*': return a * b;
        case '<': return a < b; case '>': return a > b; case '<=': return a <= b; case '>=': return a >= b;
      }
    }
    switch (op) {
      case '+': return this.add(a, b, n);
      case '*': return this.mul(a, b, n);
      case '-':
        if (typeof a === 'string') { // s - k: новая строка без k последних символов
          if (typeof b !== 'bigint' || b < 0n) throw this.err('string - k: k must be int >= 0' + (typeof b === 'string' ? '' : ''), n);
          const L = sLen(a), k = Number(b);
          if (k > L) throw this.err('cannot remove ' + b + ' characters: string length is ' + L, n);
          return sSlice(a, 0, L - k);
        }
        if (Array.isArray(a)) { // arr - k: новый массив без k последних элементов
          if (typeof b !== 'bigint' || b < 0n) throw this.err('array - k: k must be int >= 0', n);
          if (Number(b) > a.length) throw this.err('cannot remove ' + b + ' elements: array length is ' + a.length, n);
          return a.slice(0, a.length - Number(b));
        }
        return this.arith('-', a, b, n);
      case '/': {
        a = this.num(a, op, n); b = this.num(b, op, n);
        if (a instanceof Dec || b instanceof Dec || DEC.prec > 0) return decArith('/', a, b);
        const x = Number(a), y = Number(b); return y === 0 ? new PError('division by zero') : x / y;
      }
      case '%': return this.arith('%', a, b, n);
      case '**': return this.arith('**', a, b, n);
      case '==': return eq(a, b);
      case '!=': return !eq(a, b);
      case '&': case '|': case '^': case '<<': case '>>': {
        if (typeof a !== 'bigint' || typeof b !== 'bigint') throw this.err('operator ' + op + ' requires int, got ' + typeOf(typeof a !== 'bigint' ? a : b), n);
        if (op === '&') return a & b;
        if (op === '|') return a | b;
        if (op === '^') return a ^ b;
        if (b < 0n) throw this.err('negative shift count', n);
        if (b > 65536n) throw this.err('shift count too large', n);
        return op === '<<' ? a << b : a >> b;
      }
      default: return this.cmp(op, a, b, n);
    }
  }
}
