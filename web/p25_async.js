/* ===== Prism: задачи, time.wait и await ===== */
/* Помечаем узлы, внутри которых (не заходя в вложенные функции) есть time.wait(...) или await: узел.hw = true.
   Функция, в теле которой есть такой узел, становится «асинхронной» (узел.async): вызов запускает задачу и сразу возвращает её. */
const isWaitCall = n => n.type === 'Call' && n.callee.type === 'Member' && n.callee.name === 'wait' && n.callee.obj.type === 'Ident' && n.callee.obj.name === 'time';
function markHw(n) {
  if (Array.isArray(n)) { let h = false; for (const x of n) if (markHw(x)) h = true; return h; }
  if (!n || typeof n !== 'object') return false;
  let h = false;
  for (const k of Object.keys(n)) { if (k === 'line' || k === 'hw' || k === 'async') continue; if (markHw(n[k])) h = true; }
  if (n.params && 'body' in n) { n.async = h; return false; } // функция: граница
  if (n.type === 'FnDecl') return false;
  if (n.type === 'Await' || isWaitCall(n)) h = true;
  if (n.type === 'Foreach' && n.fn && n.fn.type === 'Lambda' && n.fn.async && !n.par) h = true; // тело ::{…} с ожиданием — часть цикла
  if (h) n.hw = true;
  return h;
}

Object.assign(Interp.prototype, {
  now() { return this.opts.live ? this.vt : performance.now() + this.warp; },
  spawn(gen) { const t = new Task(gen); this.tasks.push(t); (this.allTasks || (this.allTasks = [])).push(t); this.resume(t); return t; },
  resume(t) {
    t.wake = undefined; t.waitFor = null; t.running = true;
    let r;
    try { r = t.gen.next(); }
    catch (e) { t.running = false; if (e instanceof NeedInput) throw e; t.done = true; t.error = e; return; }
    t.running = false;
    if (r.done) { t.done = true; t.value = r.value === undefined ? null : r.value; return; }
    const y = r.value;
    if (y.sleep !== undefined) t.wake = this.now() + y.sleep; else t.waitFor = y.wait;
  },
  ready(t) { return !t.done && !t.running && (t.waitFor ? t.waitFor.done : (t.wake === undefined || this.now() >= t.wake)); },
  /* крутим задачи, пока pred() не станет истинным или пока не кончатся задачи; deadline - момент, до которого можно ждать */
  loop(pred, deadline) {
    for (;;) {
      if (pred()) return;
      if (deadline !== undefined && this.now() >= deadline) return;
      const live = this.tasks.filter(t => !t.done);
      if (!live.length) { this.tasks = []; if (deadline !== undefined) this.sleepUntil(deadline); return; }
      const rd = live.filter(t => this.ready(t)).sort((a, b) => (a.wake || 0) - (b.wake || 0));
      if (rd.length) { for (const t of rd) { if (this.ready(t)) { this.resume(t); if (pred()) return; } } continue; }
      let w = Infinity;
      for (const t of live) if (t.wake !== undefined && t.wake < w) w = t.wake;
      if (deadline !== undefined && deadline < w) w = deadline;
      if (w === Infinity) throw new PrismError('deadlock: all tasks are waiting for each other');
      this.sleepUntil(w);
    }
  },
  /* ввод с клавиатуры завершает текущую строку (Enter пользователя) — так же при каждом повторном проходе */
  endLine() {
    if (!this.wbuf) return;
    const t = this.wbuf; this.wbuf = '';
    if (++this.lines > (this.opts.skip || 0)) this.opts.print(this.opts.partial ? crShow(t) : t);
  },
  sleepUntil(w) {
    const d = w - this.now();
    if (d <= 0) return;
    const o = this.opts;
    if (o.live) {   /* живой ввод: время виртуальное, настоящее ожидание делает хост; дальше `until` не идём */
      if (w > o.until + 0.001) { this.vt = o.until; throw new NeedInput(w); }
      this.vt = w; return;
    }
    if (o.skip > 0 && this.lines <= o.skip) { this.warp += d; return; } // повторный проход после ввода: уже прошедшее ожидание не повторяем
    if (o.partial && this.lines >= (o.skip || 0)) o.partial(crShow(this.wbuf || ''));
    if (o.flush) o.flush();
    if (o.onSleep) o.onSleep(d);
    const end = performance.now() + d;
    try { if (typeof SharedArrayBuffer !== 'undefined' && typeof Atomics !== 'undefined') { Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, d); return; } } catch (e) { /* нет SharedArrayBuffer */ }
    while (performance.now() < end) { /* ждём */ }
  },
  drain() {
    const m = this.main;
    this.loop(() => m && m.done && m.error);
    if (m && m.error) throw m.error;
    for (const t of this.allTasks || []) if (t.error && !t.awaited) throw t.error;
  },
  /* живой режим (плейграунд): ждём строку ввода, пока идут фоновые задачи; stamps[i] — виртуальное время появления i-й строки */
  liveMore() {
    const o = this.opts;
    if (this.stdinPos < this.stdin.length) {
      const ts = o.stamps[this.stdinPos] || 0;
      if (ts > this.vt) this.loop(() => false, ts);
      return true;
    }
    if (o.eofAt !== null && o.eofAt !== undefined) { if (o.eofAt > this.vt) this.loop(() => false, o.eofAt); return false; }
    this.loop(() => false, o.until + 0.001);   /* включительно: задачи, проснувшиеся ровно в until, тоже идут */
    let w = Infinity;
    for (const t of this.tasks) if (!t.done && t.wake !== undefined && t.wake < w) w = t.wake;
    throw new NeedInput(w);
  },
  /* страница: неблокирующий шаг планировщика; следующий шаг ставим через setTimeout на ближайшее пробуждение */
  pagePump() {
    if (this._pumping) return; this._pumping = true;
    try {
      for (;;) {
        this.tasks = this.tasks.filter(t => !t.done);
        const rd = this.tasks.filter(t => this.ready(t));
        if (!rd.length) break;
        for (const t of rd) if (this.ready(t)) this.resume(t);
      }
      for (const t of this.allTasks || []) if (t.error && !t.awaited && !t.reported) { t.reported = true; if (this.opts.onError) this.opts.onError(t.error); }
    } finally { this._pumping = false; }
    let w = Infinity;
    for (const t of this.tasks) if (!t.done && t.wake !== undefined && t.wake < w) w = t.wake;
    clearTimeout(this._pt);
    if (w !== Infinity) this._pt = setTimeout(() => this.pagePump(), Math.max(0, w - this.now()));
  },
  runFor(ms) { this.loop(() => false, this.now() + ms); },
  syncAwait(v, n) {
    if (Array.isArray(v) && v.some(x => x instanceof Task)) return v.map(x => this.syncAwait(x, n));
    if (!(v instanceof Task)) return v;
    v.awaited = true;
    this.loop(() => v.done);
    if (!v.done) throw this.err('await: task can never complete', n);
    if (v.error) throw v.error;
    return v.value;
  },

  /* ---- вычисление в режиме генератора: только для узлов с hw ---- */
  *gRunBlock(stmts, env) { const r = yield* this.gExec(stmts, env); return r ? r.ret : this.last; },
  *gExec(stmts, env) {
    this.hoist(stmts, env); this.last = null;
    for (const s of stmts) {
      if (!s.hw) { const r = this.execStmt(s, env); if (r) return r; continue; }
      switch (s.type) {
        case 'Return': return { ret: s.value ? yield* this.gEv(s.value, env) : null };
        case 'ExprStmt': { const v = yield* this.gEv(s.expr, env); this.last = null; if (s.expr.type === 'Assign') this.last = v; else if (v instanceof Stream) for (const _ of v) { /* до конца */ } else this.last = v; break; }
        case 'Destr': { this.last = null; const v = yield* this.gEv(s.value, env); this.destructure(s.pat, v, env, s.op === ':=', s); break; }
      }
    }
    return undefined;
  },
  *gSub(v, env, line) {
    if (Array.isArray(v)) { if (!v.some(x => x && x.hw)) return v; const out = []; for (const x of v) out.push(yield* this.gSub(x, env, line)); return out; }
    if (v && typeof v === 'object' && v.hw) {
      if (v.type === 'Spread') return { type: 'Spread', arg: yield* this.gSub(v.arg, env, line), line };
      if (v.type) return { type: 'Val', v: yield* this.gEv(v, env), line };
      const c = Object.assign({}, v); c.hw = false;
      for (const k of Object.keys(v)) if (k !== 'line') c[k] = yield* this.gSub(v[k], env, line);
      return c;
    }
    return v;
  },
  *gEv(n, env) {
    if (!n.hw) return this.ev(n, env);
    switch (n.type) {
      case 'Call':
        if (isWaitCall(n)) {
          if (n.args.length !== 1) throw this.err('time.wait(ms) takes one number', n);
          const ms = yield* this.gEv(n.args[0], env);
          if (!isNum(ms) || Number(ms) < 0) throw this.err('time.wait(ms): expected number >= 0, got ' + repr(ms), n);
          yield { sleep: Number(ms) };
          return null;
        }
        break;
      case 'Await': {
        const v = yield* this.gEv(n.arg, env);
        return yield* this.gAwait(v, n);
      }
      case 'Bin':
        if (n.fold) {
          let x = yield* this.gEv(n.fold.base, env);
          if (typeof x === 'bigint') return x + n.fold.total;
          for (let i = 0; i < n.fold.ops.length; i++) x = this.binop(n.fold.ops[i], x, n.fold.lits[i], n);
          return x;
        }
        if (n.op === 'and' || n.op === 'or') {
          const a = yield* this.gEv(n.left, env);
          if (typeof a !== 'boolean') throw this.err(n.op + ' requires bool on the left, got ' + typeOf(a), n);
          if (n.op === 'and' ? !a : a) return a;
          const b = yield* this.gEv(n.right, env);
          if (typeof b !== 'boolean') throw this.err(n.op + ' requires bool on the right, got ' + typeOf(b), n);
          return b;
        }
        if (n.op === '??') { const a = yield* this.gEv(n.left, env); return (a === null || a instanceof PError) ? yield* this.gEv(n.right, env) : a; }
        break;
      case 'IsExpr':
        for (const arm of n.arms) {
          if (arm.cond) {
            const r = yield* this.gEv(arm.cond, env);
            if (typeof r !== 'boolean') throw this.err('is condition must be bool, got ' + typeOf(r), arm);
            if (!r) continue;
          }
          return arm.block ? yield* this.gRunBlock(arm.body, new Env(env)) : yield* this.gEv(arm.body, env);
        }
        return null;
      case 'Match': {
        const subj = yield* this.gEv(n.subject, env);
        for (const arm of n.arms) {
          const aenv = this.matchArm(arm, subj, env);
          if (aenv) return arm.block ? yield* this.gRunBlock(arm.body, aenv) : yield* this.gEv(arm.body, aenv);
        }
        return null;
      }
      case 'When': {
        const c = yield* this.gEv(n.cond, env);
        if (typeof c !== 'boolean') throw this.err('when condition must be bool, got ' + typeOf(c), n);
        if (!c) return null;
        const f = yield* this.gEv(n.fn, env);
        if (!(f instanceof Closure || f instanceof Native)) throw this.err('when requires a callback function on the left, got ' + typeOf(f), n);
        return this.callFn(f, [], false, n);
      }
      case 'Foreach': return yield* this.gForeach(n, env);
    }
    const c = Object.assign({}, n); c.hw = false;
    for (const k of Object.keys(n)) if (k !== 'line' && k !== 'type') c[k] = yield* this.gSub(n[k], env, n.line);
    return this.ev(c, env);
  },
  *gAwait(v, n) {
    if (Array.isArray(v) && v.some(x => x instanceof Task)) { const out = []; for (const x of v) out.push(yield* this.gAwait(x, n)); return out; }
    if (!(v instanceof Task)) return v;
    v.awaited = true;
    while (!v.done) yield { wait: v };
    if (v.error) throw v.error;
    return v.value;
  },
  /* src::{…} с ожиданием внутри: тело - часть цикла, итерации идут по очереди (par и именованные функции запускаются как задачи) */
  *gForeach(n, env) {
    const raw = n.src.hw ? yield* this.gEv(n.src, env) : this.evRaw(n.src, env);
    const f = n.fn.hw ? yield* this.gEv(n.fn, env) : this.ev(n.fn, env);
    if (raw instanceof Listenable) { raw.listen(x => { try { this.callFn(f, [x], false, n); } catch (e) { if (this.opts.onError) this.opts.onError(e); else throw e; } if (this.pagePump) this.pagePump(); }); return null; }
    const inline = f instanceof Closure && f.async && !f.clauses && !n.par;
    const call = function* (self, args) {
      try {
        if (!inline) { self.callFn(f, args, n.par, n); return false; }
        const e = self.bindParams(f, args, false, n);
        if (f.isBlock) yield* self.gRunBlock(f.body, e); else yield* self.gEv(f.body, e);
        return false;
      } catch (e) { if (e instanceof LoopCtl) return e.ctl === 2; throw e; }
    };
    if (n.pairs) {
      if (isPlain(raw)) { for (const k of Object.keys(raw)) if (yield* call(this, [k, raw[k]])) break; return null; }
      let i = 0n; for (const x of this.iterOf(raw, n)) if (yield* call(this, [i++, x])) break;
      return null;
    }
    const src = this.iterOf(raw, n);
    if (n.par && src instanceof Stream && src.stateful) throw this.err('::par cannot be used on a stateful stream', n);
    for (const x of src) if (yield* call(this, [x])) break;
    return null;
  },

  /* ---- модуль time ---- */
  makeTime() {
    const self = this, nat = (name, fn) => new Native('time.' + name, fn);
    const pad = (x, k) => String(x).padStart(k || 2, '0');
    const stamp = (d, utc) => {
      const g = utc ? { y: d.getUTCFullYear(), mo: d.getUTCMonth() + 1, d: d.getUTCDate(), h: d.getUTCHours(), mi: d.getUTCMinutes(), s: d.getUTCSeconds(), ms: d.getUTCMilliseconds() }
        : { y: d.getFullYear(), mo: d.getMonth() + 1, d: d.getDate(), h: d.getHours(), mi: d.getMinutes(), s: d.getSeconds(), ms: d.getMilliseconds() };
      return { year: BigInt(g.y), month: BigInt(g.mo), day: BigInt(g.d), hour: BigInt(g.h), minute: BigInt(g.mi), second: BigInt(g.s), ms: BigInt(g.ms), unix: BigInt(d.getTime()), text: g.y + '-' + pad(g.mo) + '-' + pad(g.d) + ' ' + pad(g.h) + ':' + pad(g.mi) + ':' + pad(g.s) };
    };
    const TM_WD = ['Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday', 'Sunday'];
    const TM_MN = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'];
    const tmDays = (y, m, d) => { y -= m <= 2 ? 1 : 0; const era = Math.floor(y / 400), yoe = y - era * 400; const doy = Math.floor((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5) + d - 1; const doe = yoe * 365 + Math.floor(yoe / 4) - Math.floor(yoe / 100) + doy; return era * 146097 + doe - 719468; };
    const tmLeap = y => (y % 4 === 0 && y % 100 !== 0) || y % 400 === 0;
    const tmMdays = (y, m) => m === 2 && tmLeap(y) ? 29 : [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31][m - 1];
    const tmSplit = ts => {
      const days = Math.floor(ts / 86400), rem = ts - days * 86400;
      const z = days + 719468, era = Math.floor(z / 146097), doe = z - era * 146097;
      const yoe = Math.floor((doe - Math.floor(doe / 1460) + Math.floor(doe / 36524) - Math.floor(doe / 146096)) / 365);
      const doy = doe - (365 * yoe + Math.floor(yoe / 4) - Math.floor(yoe / 100)), mp = Math.floor((5 * doy + 2) / 153);
      const d = doy - Math.floor((153 * mp + 2) / 5) + 1, mo = mp < 10 ? mp + 3 : mp - 9, y = yoe + era * 400 + (mo <= 2 ? 1 : 0);
      return { y, mo, d, h: Math.floor(rem / 3600), mi: Math.floor(rem % 3600 / 60), s: rem % 60, wd: (((days % 7) + 7 + 3) % 7) + 1, yd: days - tmDays(y, 1, 1) + 1 };
    };
    const tmArg = (a, i, fn) => { if (typeof a[i] !== 'bigint') throw new PrismError(fn + ': expected an int (seconds since 1970, UTC), got ' + (a.length > i ? typeOf(a[i]) : 'nothing')); return a[i]; };
    const tmParse = (s, fm) => {
      let y = 1970, mo = 1, d = 1, h = 0, mi = 0, sc = 0, p = 0;
      const num = mx => { let c = 0, v = 0; while (c < mx && p < s.length && s[p] >= '0' && s[p] <= '9') { v = v * 10 + (s.charCodeAt(p) - 48); p++; c++; } return c ? v : null; };
      for (let i = 0; i < fm.length; i++) {
        if (fm[i] !== '%') { if (s[p] !== fm[i]) return null; p++; continue; }
        i++; const c = fm[i]; let v;
        if (c === 'Y') { if ((v = num(4)) === null) return null; y = v; }
        else if (c === 'm') { if ((v = num(2)) === null) return null; mo = v; }
        else if (c === 'd' || c === 'e') { if ((v = num(2)) === null) return null; d = v; }
        else if (c === 'H') { if ((v = num(2)) === null) return null; h = v; }
        else if (c === 'M') { if ((v = num(2)) === null) return null; mi = v; }
        else if (c === 'S') { if ((v = num(2)) === null) return null; sc = v; }
        else if (c === 'y') { if ((v = num(2)) === null) return null; y = v < 70 ? 2000 + v : 1900 + v; }
        else if (c === 'b' || c === 'B') {
          let ok = false;
          for (let k = 0; k < 12 && !ok; k++) { const nm = c === 'B' ? TM_MN[k] : TM_MN[k].slice(0, 3); if (s.substr(p, nm.length).toLowerCase() === nm.toLowerCase()) { p += nm.length; mo = k + 1; ok = true; } }
          if (!ok) return null;
        }
        else if (c === '%') { if (s[p] !== '%') return null; p++; }
        else return null;
      }
      if (p !== s.length || y < 0 || y > 9999 || mo < 1 || mo > 12 || d < 1 || d > tmMdays(y, mo) || h > 23 || mi > 59 || sc > 59) return null;
      return tmDays(y, mo, d) * 86400 + h * 3600 + mi * 60 + sc;
    };
    return {
      wait: nat('wait', a => {
        if (a.length !== 1 || !isNum(a[0]) || Number(a[0]) < 0) throw new PrismError('time.wait(ms) takes one number >= 0');
        self.runFor(Number(a[0])); return null;
      }),
      program: nat('program', () => self.now() - (self.opts.live ? 0 : self.t0)),
      time: nat('time', () => stamp(new Date(Date.now() + self.warp), false)),
      world: nat('world', () => stamp(new Date(Date.now() + self.warp), true)),
      now: nat('now', () => BigInt(Math.floor((Date.now() + self.warp) / 1000))),
      date: nat('date', a => {
        if (a.length !== 1) throw new PrismError('time.date(ts) takes one argument');
        const ts = tmArg(a, 0, 'time.date');
        if (ts < 0n || ts > 253402300799n) return new PError('time.date: the timestamp is outside years 0000..9999');
        const f = tmSplit(Number(ts));
        return { year: BigInt(f.y), month: BigInt(f.mo), day: BigInt(f.d), hour: BigInt(f.h), minute: BigInt(f.mi), second: BigInt(f.s), weekday: BigInt(f.wd), yday: BigInt(f.yd), unix: ts, text: String(f.y).padStart(4, '0') + '-' + pad(f.mo) + '-' + pad(f.d) + ' ' + pad(f.h) + ':' + pad(f.mi) + ':' + pad(f.s) };
      }),
      make: nat('make', a => {
        if (a.length < 3 || a.length > 6) throw new PrismError('time.make(year, month, day[, hour, minute, second]) takes 3 to 6 ints');
        const v = [0, 1, 1, 0, 0, 0];
        a.forEach((x, i) => { if (typeof x !== 'bigint') throw new PrismError('time.make: argument ' + (i + 1) + ' must be an int, got ' + typeOf(x)); v[i] = Number(x); });
        if (v[0] < 0 || v[0] > 9999 || v[1] < 1 || v[1] > 12 || v[3] < 0 || v[3] > 23 || v[4] < 0 || v[4] > 59 || v[5] < 0 || v[5] > 59 || v[2] < 1 || v[2] > tmMdays(v[0], v[1])) return new PError('time.make: not a valid date');
        return BigInt(tmDays(v[0], v[1], v[2]) * 86400 + v[3] * 3600 + v[4] * 60 + v[5]);
      }),
      format: nat('format', a => {
        if (a.length < 1 || a.length > 2) throw new PrismError('time.format(ts[, format]) takes one or two arguments');
        const ts = tmArg(a, 0, 'time.format'); let fm = '%Y-%m-%dT%H:%M:%SZ';
        if (a.length === 2) { if (typeof a[1] !== 'string') throw new PrismError('time.format: the format must be a string, got ' + typeOf(a[1])); fm = a[1]; }
        if (ts < 0n || ts > 253402300799n) return new PError('time.format: the timestamp is outside years 0000..9999');
        const f = tmSplit(Number(ts)); let out = '';
        for (let i = 0; i < fm.length; i++) {
          if (fm[i] !== '%') { out += fm[i]; continue; }
          i++; const c = fm[i];
          switch (c) {
            case 'Y': out += String(f.y).padStart(4, '0'); break;
            case 'y': out += pad(f.y % 100); break;
            case 'm': out += pad(f.mo); break;
            case 'd': out += pad(f.d); break;
            case 'e': out += f.d; break;
            case 'H': out += pad(f.h); break;
            case 'M': out += pad(f.mi); break;
            case 'S': out += pad(f.s); break;
            case 'j': out += String(f.yd).padStart(3, '0'); break;
            case 'u': out += f.wd; break;
            case 'A': out += TM_WD[f.wd - 1]; break;
            case 'a': out += TM_WD[f.wd - 1].slice(0, 3); break;
            case 'B': out += TM_MN[f.mo - 1]; break;
            case 'b': out += TM_MN[f.mo - 1].slice(0, 3); break;
            case 's': out += String(ts); break;
            case '%': out += '%'; break;
            default: return new PError('time.format: unknown directive %' + (c === undefined ? ' ' : c));
          }
        }
        return out;
      }),
      parse: nat('parse', a => {
        if (a.length < 1 || a.length > 2 || typeof a[0] !== 'string') throw new PrismError('time.parse(text[, format]): text must be a string');
        if (a.length === 2) {
          if (typeof a[1] !== 'string') throw new PrismError('time.parse: the format must be a string, got ' + typeOf(a[1]));
          const r = tmParse(a[0], a[1]); return r === null ? new PError('time.parse: the text does not match the format') : BigInt(r);
        }
        const t = a[0].replace(/^[ \t]+/, '').replace(/[ \tZ]+$/, '');
        if (t.length >= 64) return new PError('time.parse: the text is not an ISO date');
        for (const fm of ['%Y-%m-%dT%H:%M:%S', '%Y-%m-%d %H:%M:%S', '%Y-%m-%dT%H:%M', '%Y-%m-%d %H:%M', '%Y-%m-%d']) { const r = tmParse(t, fm); if (r !== null) return BigInt(r); }
        return new PError('time.parse: the text is not an ISO date (YYYY-MM-DD[ T]HH:MM[:SS][Z])');
      }),
      test: nat('test', a => {
        const f = a[0], k = a.length > 1 ? a[1] : 1n;
        if (!(f instanceof Closure || f instanceof Native)) throw new PrismError('time.test(fn, n): first argument must be a function, got ' + typeOf(f));
        if (typeof k !== 'bigint' || k < 1n) throw new PrismError('time.test: n must be int >= 1');
        const times = Number(k); const t0 = self.now();
        for (let i = 0; i < times; i++) { const r = self.callFn(f, [], false, null); if (r instanceof Task) self.syncAwait(r, null); else if (r instanceof Stream) for (const _ of r) { /* до конца */ } }
        return (self.now() - t0) / times;
      })
    };
  }
});

/* выбор синтаксиса: v2 (по умолчанию) или старый v1 (первая строка "// syntax: v1") */
Interp.prototype.lexSrc = function (src, layout) {
  if (this.v1 === undefined) this.v1 = (this.opts.syntax || SYNTAX_DEFAULT) === 'v1' || /^\s*\/\/\s*syntax:\s*v1/.test(src);
  REPR2.on = !this.v1;
  const t = lex(src);
  return this.v1 ? t : toV1(t, { layout });
};
