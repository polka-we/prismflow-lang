/* ===== десятичные числа произвольной точности (float с точностью, которую задаёт precision) ===== */
const DEC = { prec: 0 };   /* 0 — float это обычный double; n > 0 — дробные числа десятичные, n знаков после запятой */
class Dec {                /* значение = m / 10^s, s >= 0 */
  constructor(m, s) { this.m = m; this.s = s; }
  valueOf() { return decToNumber(this); }
  toString() { return decStr(this); }
}
const decP = () => (DEC.prec > 0 ? DEC.prec : 30);
const POW10 = [1n];
const p10 = k => { while (POW10.length <= k) POW10.push(POW10[POW10.length - 1] * 10n); return POW10[k]; };
function decParse(txt) {
  const m = /^([+-]?)(\d*)(?:\.(\d*))?(?:[eE]([+-]?\d+))?$/.exec(String(txt).trim());
  if (!m || (m[2] === '' && (m[3] === undefined || m[3] === ''))) return null;
  const frac = m[3] || '';
  let mant = BigInt((m[2] + frac) || '0'), s = frac.length - (m[4] ? Number(m[4]) : 0);
  if (s < 0) { mant *= p10(-s); s = 0; }
  return new Dec(m[1] === '-' ? -mant : mant, s);
}
function decFromNumber(x) { return Number.isFinite(x) ? decParse(String(x)) : x; }
function toDec(v) {
  if (v instanceof Dec) return v;
  if (typeof v === 'bigint') return new Dec(v, 0);
  if (typeof v === 'boolean') return new Dec(v ? 1n : 0n, 0);
  if (typeof v === 'number') return decFromNumber(v);
  return v;
}
function decRound(d, P) {
  if (d.s <= P) return d;
  const div = p10(d.s - P); let m = d.m; const neg = m < 0n; if (neg) m = -m;
  let q = m / div; if (2n * (m % div) >= div) q += 1n;
  return new Dec(neg ? -q : q, P);
}
function decAlign(a, b) { const s = Math.max(a.s, b.s); return [a.m * p10(s - a.s), b.m * p10(s - b.s), s]; }
function decCmp(a, b) { const [x, y] = decAlign(a, b); return x < y ? -1 : x > y ? 1 : 0; }
function decNeg(a) { return new Dec(-a.m, a.s); }
function decAbs(a) { return a.m < 0n ? new Dec(-a.m, a.s) : a; }
function decDiv(a, b) {
  if (b.m === 0n) return new PError('division by zero');
  const P = decP();
  let num = a.m * p10(P + 1 + b.s), den = b.m * p10(a.s);
  const neg = (num < 0n) !== (den < 0n); if (num < 0n) num = -num; if (den < 0n) den = -den;
  const q = num / den;
  return decRound(new Dec(neg ? -q : q, P + 1), P);
}
function decArith(op, a, b) {
  const x = toDec(a), y = toDec(b);
  if (!(x instanceof Dec) || !(y instanceof Dec)) { /* inf/nan: обычная арифметика */
    const u = Number(a), v = Number(b);
    switch (op) { case '+': return u + v; case '-': return u - v; case '*': return u * v; case '/': return v === 0 ? new PError('division by zero') : u / v; case '%': return v === 0 ? new PError('division by zero') : ((u % v) + v) % v; default: return Math.pow(u, v); }
  }
  const P = decP();
  switch (op) {
    case '+': { const [p, q, s] = decAlign(x, y); return decRound(new Dec(p + q, s), P); }
    case '-': { const [p, q, s] = decAlign(x, y); return decRound(new Dec(p - q, s), P); }
    case '*': return decRound(new Dec(x.m * y.m, x.s + y.s), P);
    case '/': return decDiv(x, y);
    case '%': { const [p, q, s] = decAlign(x, y); if (q === 0n) return new PError('division by zero'); return new Dec(((p % q) + q) % q, s); }
    case '**': {
      if (y.s === 0 || y.m % p10(y.s) === 0n) {   /* целая степень */
        let e = y.m / p10(y.s); const neg = e < 0n; if (neg) e = -e;
        if (e > 100000n) throw new PrismError('exponent too large');
        let res = new Dec(1n, 0), base = x;
        while (e > 0n) { if (e & 1n) res = decRound(new Dec(res.m * base.m, res.s + base.s), P); e >>= 1n; if (e) base = decRound(new Dec(base.m * base.m, base.s + base.s), P); }
        return neg ? decDiv(new Dec(1n, 0), res) : res;
      }
      const r = Math.pow(decToNumber(x), decToNumber(y));
      return decFromNumber(r);
    }
  }
}
function decStr(d) {
  let m = d.m; const neg = m < 0n; if (neg) m = -m;
  let ds = m.toString(); if (ds.length <= d.s) ds = '0'.repeat(d.s - ds.length + 1) + ds;
  const ip = ds.slice(0, ds.length - d.s); let fp = ds.slice(ds.length - d.s).replace(/0+$/, '');
  return (neg ? '-' : '') + ip + '.' + (fp || '0');
}
function decToNumber(d) { return parseFloat(decStr(d)); }
function decInt(d, mode) {   /* floor | ceil | trunc | round(half away from zero) -> BigInt */
  const div = p10(d.s); let q = d.m / div; const r = d.m % div;   /* усечение к нулю */
  if (r === 0n) return q;
  if (mode === 'trunc') return q;
  if (mode === 'floor') return d.m < 0n ? q - 1n : q;
  if (mode === 'ceil') return d.m < 0n ? q : q + 1n;
  const ar = r < 0n ? -r : r;
  return 2n * ar >= div ? (d.m < 0n ? q - 1n : q + 1n) : q;
}
function decRoundDigits(d, n) {   /* округление до n знаков (в сторону от нуля при .5) */
  if (d.s <= n) return d;
  return decRound(d, n);
}
function isqrt(n) { if (n < 2n) return n; let x = 1n << BigInt((n.toString(2).length + 1) >> 1); for (;;) { const y = (x + n / x) >> 1n; if (y >= x) return x; x = y; } }
function decSqrt(d) {
  if (d.m < 0n) return NaN;
  const P = decP(), Q = P + 1;
  if (d.s > 2 * Q) d = decRound(d, 2 * Q);
  const r = isqrt(d.m * p10(2 * Q - d.s));
  return decRound(new Dec(r, Q), P);
}
'use strict';
/* ===== Prism: общие классы, лексер, парсер ===== */
class PrismError extends Error {
  constructor(msg, line, kind) { super(msg); this.line = line == null ? null : line; this.kind = kind || 'runtime'; this.file = null; this.col = null; }
}
class LoopCtl extends PrismError { constructor(ctl, line) { super('next/stop must be inside a :: loop or a stream stage (select, where, ...)', line); this.ctl = ctl; } }
/* «Did you mean»: как в Python — ближайшее по расстоянию Левенштейна имя, если оно достаточно близко */
function levDist(a, b) {
  if (a.length > 60 || b.length > 60) return 99;
  const row = []; for (let j = 0; j <= b.length; j++) row[j] = j;
  for (let i = 1; i <= a.length; i++) {
    let prev = row[0]; row[0] = i;
    for (let j = 1; j <= b.length; j++) { const tmp = row[j]; row[j] = Math.min(prev + (a[i - 1] === b[j - 1] ? 0 : 1), row[j] + 1, row[j - 1] + 1); prev = tmp; }
  }
  return row[b.length];
}
function suggestName(name, cands) {
  let best = null, bd = 99;
  if (name.length < 3) return null;   /* для коротких имён подсказки только мешают */
  for (const c of cands) {
    if (!c || c[0] === '_' || c[0] === '$' || c === name) continue;
    let d = levDist(name, c); if (name.toLowerCase() === c.toLowerCase()) d = 0;
    if (d > Math.floor((name.length + c.length + 3) / 6)) continue;
    if (best === null || d < bd) { best = c; bd = d; }
  }
  return best;
}
class RetSig { constructor(v) { this.v = v; } }   /* return из ветки is/else: выход из ближайшей функции */
class NeedInput extends Error { constructor() { super('input required'); } }
class PError { constructor(message) { this.message = message; } }
class Stream { constructor(mk, stateful) { this.mk = mk; this.stateful = !!stateful; } [Symbol.iterator]() { return this.mk(); } }
const TYPE = Symbol('type'); /* скрытая метка типа у объекта */
class TypeDef { constructor(name, fields, env) { this.name = name; this.fields = fields; this.env = env; } }
class ArrChain extends Stream {} /* цепочка над массивом: выполняется поэлементно, в конце превращается в массив */
class Closure { constructor(params, body, env, isBlock, name) { this.params = params; this.body = body; this.env = env; this.isBlock = isBlock; this.name = name || null; this.clauses = null; } }
class Native { constructor(name, fn) { this.name = name; this.fn = fn; } }
class Task { constructor(gen) { this.gen = gen; this.done = false; this.value = null; this.error = null; this.wake = undefined; this.waitFor = null; this.running = false; this.awaited = false; } }

const KW = new Set(['fn', 'return', 'match', 'is', 'else', 'as', 'and', 'or', 'not', 'true', 'false', 'none', 'when', 'in', 'await', 'next', 'stop']);
const OPS2 = ['..', ':=', '::', '->', '==', '!=', '<=', '>=', '**', '??', '+=', '-=', '*=', '/=', '?.', '<<', '>>'];
const OPS1 = '+-*/%<>=(){}[],.:@&|^~!?$';
const COP_CH = '+-*/%<>=&|^~!?@$.:';
const COP_BUILTIN = new Set(['+', '-', '*', '/', '%', '<', '>', '=', '&', '|', '^', '.', ':', '..', ':=', '::', '->', '==', '!=', '<=', '>=', '**', '??', '+=', '-=', '*=', '/=', '?.', '<<', '>>', '...']);

// escapes \r \0 \xNN \uXXXX \u{X..} inside strings; returns [text, length of the escape] or null if e is not one of them
function lexEscape(src, j, line, inTick) {
  const e = src[j + 1];
  if (e === 'r') return ['\r', 2];
  if (e === '0' && !/[0-9]/.test(src[j + 2] || '')) return ['\0', 2];
  if (e !== 'x' && e !== 'u') return null;
  let cp = -1, adv = 0;
  if (e === 'x') { const m = /^[0-9a-fA-F]{2}/.exec(src.slice(j + 2, j + 4)); if (m) { cp = parseInt(m[0], 16); adv = 4; } }
  else if (src[j + 2] === '{') { const m = /^([0-9a-fA-F]{1,6})\}/.exec(src.slice(j + 3, j + 11)); if (m) { cp = parseInt(m[1], 16); adv = 4 + m[1].length; } }
  else {
    const m = /^[0-9a-fA-F]{4}/.exec(src.slice(j + 2, j + 6));
    if (m) {
      cp = parseInt(m[0], 16); adv = 6;
      if (cp >= 0xD800 && cp < 0xDC00) {
        const m2 = src[j + 6] === '\\' && src[j + 7] === 'u' ? /^[0-9a-fA-F]{4}/.exec(src.slice(j + 8, j + 12)) : null;
        const lo = m2 ? parseInt(m2[0], 16) : -1;
        if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); adv = 12; } else cp = -1;
      } else if (cp >= 0xDC00 && cp < 0xE000) cp = -1;
    }
  }
  if (cp < 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000))
    throw syntaxErr(e === 'x' ? 'bad \\x escape: two hex digits are required' : 'bad \\u escape: use \\uXXXX or \\u{X...}', line);
  const ch = String.fromCodePoint(cp);
  return [inTick && (ch === '{' || ch === '}') ? '\\' + ch : ch, adv];
}
function syntaxErr(msg, line, col) { const e = new PrismError(msg, line, 'syntax'); if (col != null) e.col = col; return e; }

function lex(src) {
  const toks = []; let i = 0, line = 1, ls = 0; const n = src.length;
  const push = (t, v) => toks.push({ t, v, line, col: i - ls, sp: i > 0 && /\s/.test(src[i - 1]) });
  const idRe = /[\p{L}_][\p{L}\p{N}_]*/uy;
  while (i < n) {
    const c = src[i];
    if (c === '\n') { if (toks.length && toks[toks.length - 1].t !== 'nl') push('nl'); line++; i++; ls = i; continue; }
    if (c === ' ' || c === '\t' || c === '\r') { i++; continue; }
    if (c === '/' && src[i + 1] === '/') { while (i < n && src[i] !== '\n') i++; continue; }
    if (c >= '0' && c <= '9') {
      let j = i; while (j < n && src[j] >= '0' && src[j] <= '9') j++;
      if (src[j] === '.' && src[j + 1] >= '0' && src[j + 1] <= '9') { j++; while (j < n && src[j] >= '0' && src[j] <= '9') j++; }
      { const hm = /_(\d*)(?![\p{L}\p{N}_])/uy; hm.lastIndex = j; const mm = hm.exec(src); /* дырка уровня: 1_, 2_1 */
        if (mm && !/[.]/.test(src.slice(i, j))) { push('id', src.slice(i, j) + mm[0]); i = j + mm[0].length; continue; } }
      const lit = src.slice(i, j);
      if (src[j] === 'd' && !/[\p{L}\p{N}_]/u.test(src[j + 1] || '')) { push('num', decParse(lit)); toks[toks.length - 1].txt = lit; toks[toks.length - 1].dec = true; i = j + 1; continue; }   /* 0.1d, 5d: точное десятичное */
      push('num', /[.]/.test(lit) ? parseFloat(lit) : BigInt(lit));
      if (/[.]/.test(lit)) toks[toks.length - 1].txt = lit;   /* текст дробного литерала нужен, когда включена precision */
      i = j; continue;
    }
    idRe.lastIndex = i;
    const m = idRe.exec(src);
    if (m) { push(KW.has(m[0]) ? 'kw' : 'id', m[0]); i += m[0].length; continue; }
    if (src.startsWith('"""', i)) {
      const end = src.indexOf('"""', i + 3);
      if (end < 0) throw syntaxErr('unterminated multiline string', line);
      let body = src.slice(i + 3, end);
      if (body[0] === '\n') body = body.slice(1);
      push('str', body);
      for (let q = i; q < end + 3; q++) if (src[q] === '\n') { line++; ls = q + 1; }
      i = end + 3; continue;
    }
    if (c === '`') {
      let j = i + 1, s = '';
      for (;;) {
        if (j >= n || src[j] === '\n') throw syntaxErr('unterminated string', line);
        const d = src[j];
        if (d === '`') { j++; break; }
        if (d === '\\') {
          const e = src[j + 1];
          const ex = lexEscape(src, j, line, true); if (ex) { s += ex[0]; j += ex[1]; continue; }
          if (e === 'n') s += '\n'; else if (e === 't') s += '\t'; else if (e === '\\') s += '\\'; else if (e === '`') s += '`';
          else if (e === '{' || e === '}') s += '\\' + e;
          else s += '\\' + (e === undefined ? '' : e);
          j += 2; continue;
        }
        s += d; j++;
      }
      push('istr', s); i = j; continue;
    }
    if (c === '"' || c === "'") {
      let j = i + 1, s = '';
      for (;;) {
        if (j >= n || src[j] === '\n') throw syntaxErr('unterminated string', line);
        const d = src[j];
        if (d === c) { j++; break; }
        if (d === '\\') {
          const e = src[j + 1];
          const ex = lexEscape(src, j, line, false); if (ex) { s += ex[0]; j += ex[1]; continue; }
          if (e === 'n') s += '\n'; else if (e === 't') s += '\t'; else if (e === '\\') s += '\\';
          else if (e === '"' || e === "'") s += e;
          else if (e === '{' || e === '}') s += '\\' + e;
          else s += '\\' + (e === undefined ? '' : e);
          j += 2; continue;
        }
        s += d; j++;
      }
      push('str', s); i = j; continue;
    }
    if (c === ';') { if (toks.length && toks[toks.length - 1].t !== 'nl') push('nl'); i++; continue; }   /* `;` = конец оператора */
    if (COP_CH.includes(c)) {   /* пользовательский оператор: серия знаков между пробелами, не встроенная */
      let j = i; while (j < n && COP_CH.includes(src[j])) j++;
      const run = src.slice(i, j);
      if ((i === 0 || /[\s(\[{,]/.test(src[i - 1])) && (j >= n || /[\s)\]},]/.test(src[j])) && run.length < 12 && !COP_BUILTIN.has(run)) {
        let sym = run, comp = false;
        if (run.length >= 2 && run.endsWith('=') && !COP_BUILTIN.has(run.slice(0, -1))) { sym = run.slice(0, -1); comp = true; }
        push('cop', sym); toks[toks.length - 1].comp = comp; i = j; continue;
      }
    }
    if (src.startsWith('...', i)) { push('op', '...'); i += 3; continue; }
    const two = src.substr(i, 2);
    if (OPS2.includes(two)) { push('op', two); i += 2; continue; }
    if (OPS1.includes(c)) {
      push('op', c);
      if (c === ':' && src[i + 1] === '(' && i > 0 && !/\s/.test(src[i - 1])) toks[toks.length - 1].adj = true; /* f:(...) без пробела */
      i++; continue;
    }
    throw syntaxErr('unexpected character "' + c + '"', line);
  }
  if (toks.length && toks[toks.length - 1].t !== 'nl') push('nl');
  push('eof');
  return toks;
}

const ASSIGN_OPS = new Set(['=', ':=', '+=', '-=', '*=', '/=']);
const IMPLICIT_OPS = new Set(['%', '+', '*', '/', '**', '==', '!=', '<', '>', '<=', '>=']);
const CMP = new Set(['<', '>', '<=', '>=']);
const BIN_PREC = { 'is': 4, 'in': 4, 'or': 1, 'and': 2, '??': 3, '==': 4, '!=': 4, '<': 4, '>': 4, '<=': 4, '>=': 4, '|': 5, '^': 6, '&': 7, '<<': 8, '>>': 8, '+': 9, '-': 9, '*': 10, '/': 10, '%': 10, '**': 11 };

class Parser {
  constructor(toks) { this.toks = toks; this.pos = 0; this.noArrow = false; this.slots = []; this.sidN = 0; }
  peek(k) { return this.toks[Math.min(this.pos + (k || 0), this.toks.length - 1)]; }
  next() { return this.toks[this.pos++]; }
  isOp(v, k) { const t = this.peek(k); return t.t === 'op' && t.v === v; }
  isKw(v, k) { const t = this.peek(k); return t.t === 'kw' && t.v === v; }
  skipNl() { while (this.peek().t === 'nl') this.pos++; }
  nlCount() { let k = 0; while (this.peek(k).t === 'nl') k++; return k; }
  desc(t) { return t.t === 'cop' ? '"' + t.v + (t.comp ? '=' : '') + '"' : t.t === 'eof' ? 'end of file' : t.t === 'nl' ? 'end of line' : '"' + (t.t === 'str' ? '"' + t.v + '"' : t.v) + '"'; }
  fail(msg, t) { const k = t || this.peek(); throw syntaxErr(msg, k.line, k.t === 'eof' ? null : k.col); }
  expectOp(v) {
    if (!this.isOp(v)) {
      // { и } создаёт сам отступ: пользователь их не пишет, поэтому в сообщении про них не говорим
      if (v === '{') this.fail('expected indented block, got ' + this.desc(this.peek()));
      this.fail('expected "' + v + '", got ' + this.desc(this.peek()));
    }
    return this.next();
  }
  expectId() { const t = this.peek(); if (t.t !== 'id') this.fail('expected identifier, got ' + this.desc(t)); return this.next().v; }
  withArrows(f) { const s = this.noArrow; this.noArrow = false; try { return f(); } finally { this.noArrow = s; } }
  findClose(p) {
    let d = 0;
    for (let k = p; k < this.toks.length; k++) {
      const t = this.toks[k];
      if (t.t === 'op') {
        if (t.v === '(' || t.v === '[' || t.v === '{') d++;
        else if (t.v === ')' || t.v === ']' || t.v === '}') { d--; if (d === 0) return k; }
      }
    }
    return -1;
  }
  arrowAfterGroup() {
    if (this.noArrow) return false;
    const c = this.findClose(this.pos);
    if (c < 0) return false;
    let k = c + 1; while (this.toks[k] && this.toks[k].t === 'nl') k++;
    const t = this.toks[k];
    return !!t && t.t === 'op' && t.v === '->';
  }

  parseProgram() { const s = this.parseStatements(false); return s; }
  parseExprOnly() {
    this.skipNl(); const e = this.parseExpr(); this.skipNl();
    if (this.peek().t !== 'eof') this.fail('unexpected token: ' + this.desc(this.peek()));
    return e;
  }
  parseStatements(untilBrace) {
    const out = [];
    for (;;) {
      this.skipNl();
      const t = this.peek();
      if (t.t === 'eof') { if (untilBrace) this.fail('unclosed "{"'); break; }
      if (this.isOp('}')) { if (untilBrace) break; this.fail('unmatched "}"'); }
      const st = this.parseStatement();
      if (this.isOp(',') && st.type === 'ExprStmt' && (st.expr.type === 'Ident' || st.expr.type === 'Member' || st.expr.type === 'Index')) {
        /* a, b := b, a — все правые части вычисляются до присваивания (через скрытые временные имена) */
        const ts = [st.expr], vs = [], ml = st.line, okT = x => x.type === 'Ident' || x.type === 'Member' || x.type === 'Index';
        while (this.isOp(',')) {
          this.next(); this.skipNl();
          if (ts.length >= 16) this.fail('multiple assignment: at most 16 targets');
          const t2 = this.parseUnary();
          if (!okT(t2)) this.fail('multiple assignment: target must be a name, element or field');
          ts.push(t2);
        }
        const aop = this.peek();
        if (!(aop.t === 'op' && (aop.v === '=' || aop.v === ':='))) this.fail('multiple assignment: expected = or := after the target list, got ' + this.desc(aop));
        const mop = aop.v; this.next(); this.skipNl();
        for (;;) {
          if (vs.length >= 16) this.fail('multiple assignment: at most 16 values');
          vs.push(this.parseExpr());
          if (this.isOp(',')) { this.next(); this.skipNl(); continue; }
          break;
        }
        if (vs.length !== ts.length) this.fail('multiple assignment: ' + ts.length + ' targets but ' + vs.length + ' values');
        const mid = (Parser.mcount = (Parser.mcount || 0) + 1);
        ts.forEach((_, k) => out.push({ type: 'ExprStmt', expr: { type: 'Assign', target: { type: 'Ident', name: '$m' + mid + '_' + k, line: ml }, op: ':=', value: vs[k], line: ml }, line: ml }));
        ts.forEach((tg, k) => out.push({ type: 'ExprStmt', expr: { type: 'Assign', target: tg, op: mop, value: { type: 'Ident', name: '$m' + mid + '_' + k, line: ml }, line: ml }, line: ml }));
        const e2 = this.peek();
        if (e2.t === 'nl' || e2.t === 'eof' || this.isOp('}')) continue;
        this.fail('unexpected ' + this.desc(e2) + ' after expression');
      }
      const pv = out[out.length - 1];
      if (st.type === 'FnDecl' && st.head && pv && pv.type === 'FnDecl' && pv.head && pv.name === st.name) pv.clauses.push(...st.clauses);
      else if (pv && pv.type === 'FnDecl' && pv.head && st.type === 'ExprStmt' && st.expr.type === 'Assign' && st.expr.op === '=' && st.expr.target.type === 'Ident' && st.expr.target.name === pv.name) {
        /* «имя = _ * …» после частных случаев — ещё один случай той же функции */
        const lam = st.expr.value; pv.clauses.push(lam.type === 'Lambda' ? { params: lam.params, body: lam.body, isBlock: lam.isBlock } : { params: [], body: lam, isBlock: false });
      } else out.push(st);
      const e = this.peek(), prev = this.toks[this.pos - 1];
      if (e.t === 'nl' || e.t === 'eof' || this.isOp('}') || (prev && prev.t === 'op' && prev.v === '}')) continue;
      this.fail('unexpected ' + this.desc(e) + ' after expression');
    }
    return out;
  }
  /* тело fn: { ... } или -> выражение (значение возвращается сразу) */
  parseFnBody() {
    this.skipNl();
    if (this.isOp('->')) {
      this.next(); this.skipNl();
      if (this.isOp('{')) return { body: this.parseBlock(), isBlock: true };
      return { body: this.withArrows(() => this.parseExpr()), isBlock: false };
    }
    return { body: this.parseBlock(), isBlock: true };
  }
  parseBlock() { this.expectOp('{'); const s = this.parseStatements(true); this.expectOp('}'); return s; }

  /* type Point {x, y}  /  type User {name, age = 18} */
  parseTypeDecl() {
    const t = this.next(), name = this.next().v; this.next(); this.skipNl();
    const fields = [];
    while (!this.isOp('}')) {
      const f = this.peek(); if (f.t !== 'id') this.fail('type: expected field name, got ' + this.desc(f));
      this.next(); let def = null;
      if (this.isOp('=') || this.isOp(':')) { this.next(); this.skipNl(); def = this.withArrows(() => this.parseExpr()); }
      fields.push({ name: f.v, def });
      let sep = false;
      while (this.isOp(',') || this.peek().t === 'nl') { this.next(); sep = true; }
      if (!sep && !this.isOp('}')) this.fail('expected "," or "}", got ' + this.desc(this.peek()));
    }
    this.expectOp('}');
    return { type: 'TypeDecl', name, fields, line: t.line };
  }
  /* заголовок функции: имя a b = выражение | имя(a, b) = выражение | имя a { блок } | имя(a, b) { блок } */
  isHeadTok(t) { return t.t === 'id' || t.t === 'num' || t.t === 'str' || (t.t === 'kw' && (t.v === 'true' || t.v === 'false' || t.v === 'none')); }
  headMode() {
    const t = this.peek(); if (t.t !== 'id') return null;
    const n1 = this.peek(1);
    if (n1.t === 'op' && n1.v === '(') {
      const c = this.findClose(this.pos + 1), a = this.toks[c + 1];
      return c > 0 && a && a.t === 'op' && (a.v === '=' || a.v === '{') ? 'paren' : null;
    }
    if (n1.t === 'op' && n1.v === '{' && n1.gen) return 'bare';
    if (n1.t === 'op' && IMPLICIT_OPS.has(n1.v)) {
      /* имя < 0 = …  — случай по условию на аргумент */
      let d = 0;
      for (let k = 1; ; k++) {
        const x = this.peek(k);
        if (x.t === 'nl' || x.t === 'eof') return null;
        if (x.t !== 'op') continue;
        if (x.v === '(' || x.v === '[' || (x.v === '{' && !(d === 0 && x.gen))) d++;
        else if (x.v === ')' || x.v === ']' || x.v === '}') d--;
        else if (d === 0 && (x.v === '=' || (x.v === '{' && x.gen))) return 'bare';
      }
    }
    const isGrp = tk => tk.t === 'op' && tk.v === '[' && tk.sp;
    if (this.isHeadTok(n1) || isGrp(n1)) {
      let k = 1;
      for (;;) {
        const x = this.peek(k);
        if (this.isHeadTok(x)) k++;
        else if (isGrp(x)) { const c = this.findClose(this.pos + k); if (c <= 0) return null; k = c - this.pos + 1; }
        else break;
      }
      const a = this.peek(k);
      return a.t === 'op' && (a.v === '=' || a.v === '{') ? 'bare' : null;
    }
    return null;
  }
  headParam(inParens) {
    const t = this.peek();
    if (t.t === 'id' && inParens) { /* Point p  /  Rect {w, h} : параметр с типом */
      const nx = this.peek(1);
      if (nx.t === 'id') { this.next(); this.next(); return { k: 'typed', type: t.v, pat: { k: 'id', name: nx.v } }; }
      if (nx.t === 'op' && (nx.v === '{' || nx.v === '[')) { this.next(); return { k: 'typed', type: t.v, pat: this.parsePat(true) }; }
    }
    if (t.t === 'id') { this.next(); return { k: 'id', name: t.v }; }
    if (t.t === 'num') { this.next(); return { k: 'lit', expr: { type: 'Num', v: t.v, txt: t.txt, dec: t.dec, line: t.line } }; }
    if (t.t === 'str') { this.next(); return { k: 'lit', expr: { type: 'Str', v: t.v, line: t.line } }; }
    if (t.t === 'kw' && (t.v === 'true' || t.v === 'false')) { this.next(); return { k: 'lit', expr: { type: 'Bool', v: t.v === 'true', line: t.line } }; }
    if (t.t === 'kw' && t.v === 'none') { this.next(); return { k: 'lit', expr: { type: 'None', line: t.line } }; }
    if (t.t === 'op' && t.v === '-' && this.peek(1).t === 'num') { this.next(); const x = this.next(); return { k: 'lit', expr: { type: 'Num', v: x.v instanceof Dec ? decNeg(x.v) : -x.v, txt: x.txt === undefined ? undefined : '-' + x.txt, dec: x.dec, line: t.line } }; }
    if (t.t === 'op' && (t.v === '{' || t.v === '[')) return this.parsePat(true);
    if (t.t === 'op' && IMPLICIT_OPS.has(t.v)) { const s = this.noArrow; this.noArrow = true; try { return { k: 'cond', expr: this.parseBinaryFrom({ type: 'Ident', name: '$subject', line: t.line }, 0) }; } finally { this.noArrow = s; } }
    this.fail('function header: expected parameter name, literal or pattern, got ' + this.desc(t));
  }
  parseHead(mode) {
    const t = this.next(), params = [];
    this.hdefs = null;
    if (mode === 'paren') {
      this.next(); this.skipNl();
      const defs = [];
      while (!this.isOp(')')) {
        params.push(this.headParam(true));
        if (this.isOp(':')) { this.next(); this.skipNl(); defs[params.length - 1] = this.parseExpr(); } else defs[params.length - 1] = null;
        if (defs[params.length - 1]) this.hdefs = defs;
        this.skipNl();
        if (this.isOp(',')) { this.next(); this.skipNl(); } else if (!this.isOp(')')) this.fail('expected "," or ")", got ' + this.desc(this.peek()));
      }
      this.expectOp(')');
    } else while (!this.isOp('=') && !this.isOp('{')) params.push(this.headParam(false));
    return this.headTail(t.v, t.line, params, mode);
  }
  patName(p) { return p.k === 'id' ? p.name : (p.k === 'typed' && p.pat && p.pat.k === 'id') ? p.pat.name : null; }
  applyDefaults(clause, name, line, defs) {   /* f(a, b: 2): служебные клаузы для вызова с меньшим числом аргументов */
    const np = clause.params.length; let first = -1;
    for (let i = 0; i < np; i++) { if (defs[i]) { if (first < 0) first = i; } else if (first >= 0) this.fail('a parameter without a default value cannot follow one with a default value'); }
    for (let i = 0; i < first; i++) if (!this.patName(clause.params[i])) this.fail('parameters before one with a default value must be plain names');
    clause.defs = defs;
    const out = [clause];
    for (let k = np - 1; k >= first; k--) {
      const args = [];
      for (let i = 0; i < k; i++) args.push({ type: 'Ident', name: this.patName(clause.params[i]), line });
      args.push(defs[k]);
      out.push({ params: clause.params.slice(0, k), body: { type: 'Call', callee: { type: 'Ident', name, line }, args, line }, isBlock: false, synth: true });
    }
    return out;
  }
  headTail(name, line, params, mode) {
    const t = { v: name, line };
    const hd = this.hdefs; this.hdefs = null;
    let body, isBlock;
    if (this.isOp('{')) {
      const zero = mode === 'bare' && !params.length; /* «имя =» с телом на следующих строках */
      const col = []; col.kind = 'd'; if (zero) this.slots.push(col);
      try { body = this.parseBlock(); } finally { if (zero) this.slots.pop(); }
      if (zero && col.length) { const lam = this.mkLambda(col, body, true, t.line); return { type: 'FnDecl', name: t.v, head: true, clauses: [{ params: lam.params, body, isBlock: true }], line: t.line }; }
      if (zero) return { type: 'ExprStmt', expr: { type: 'Assign', target: { type: 'Ident', name: t.v, line: t.line }, op: '=', value: { type: 'Block', body, line: t.line }, line: t.line }, line: t.line };
      isBlock = true;
    } else {
      this.next(); this.skipNl();
      const col = []; col.kind = "d"; this.slots.push(col);
      try { body = this.withArrows(() => this.parseExpr()); } finally { this.slots.pop(); }
      if (col.length) body = this.mkLambda(col, body, false, body.line);
      isBlock = false;
    }
    const cl0 = { params, body, isBlock };
    return { type: 'FnDecl', name: t.v, head: true, clauses: hd ? this.applyDefaults(cl0, t.v, t.line, hd) : [cl0], line: t.line };
  }
  /* параметры лямбды из «дырок»: _ (=_1), _1, _2..., затем старые @имена */
  mkLambda(col, body, isBlock, line) {
    const HR = /^_(\d+)(\$\d+)?$/;
    const us = col.filter(n => HR.test(n)).map(n => +HR.exec(n)[1]), names = col.filter(n => !HR.test(n));
    const params = [];
    const suf = col.sid ? '$' + col.sid : '';
    if (col.sid && col.nodes) for (const nd of col.nodes) if (!nd.name.includes('$')) nd.name += suf;
    if (us.length) for (let i = 1; i <= Math.max(...us); i++) params.push({ k: 'id', name: '_' + i + suf });
    for (const n of names) params.push({ k: 'id', name: n });
    return { type: 'Lambda', params, body, isBlock, line };
  }

  /* ---- пользовательские операторы ---- */
  copPrec(t) {
    switch (t.v[0]) { case '*': case '/': case '%': return 10; case '+': case '-': return 9; case '<': case '>': return 8; case '&': return 7; case '^': return 6; case '|': return 5; case '=': case '!': return 4; default: return 12; }
  }
  copName(t, prefix) { return (prefix === 1 || prefix === true ? 'prefix ' : prefix === 2 ? 'postfix ' : '') + t.v; }
  mkOpCall(name, line, a, b) { return { type: 'Call', callee: { type: 'Ident', name, line }, args: b ? [a, b] : [a], line }; }
  headParamEnd(k) {
    const t = this.peek(k);
    if (t.t === 'id' || t.t === 'num' || t.t === 'str' || (t.t === 'kw' && (t.v === 'true' || t.v === 'false' || t.v === 'none'))) return k + 1;
    if (t.t === 'op' && (t.v === '[' || t.v === '{')) { const c = this.findClose(this.pos + k); return c < 0 ? -1 : c - this.pos + 1; }
    return -1;
  }
  opDeclMode() {
    const t = this.peek();
    if (t.t === 'cop' && !t.comp) { const e = this.headParamEnd(1); return e > 0 && this.isOp('=', e) ? 2 : 0; }
    const e = this.headParamEnd(0); if (e < 0) return 0;
    const o = this.peek(e); if (o.t !== 'cop' || o.comp) return 0;
    if (this.isOp('=', e + 1) || this.isOp('{', e + 1)) return 3;   /* постфиксный: a ! = … */
    const e2 = this.headParamEnd(e + 1); if (e2 < 0) return 0;
    return (this.isOp('=', e2) || this.isOp('{', e2)) ? 1 : 0;
  }
  parseStatement() {
    const t = this.peek();
    if (t.t === 'id' && t.v === 'type' && this.peek(1).t === 'id' && this.isOp('{', 2)) return this.parseTypeDecl();
    { const om = this.opDeclMode();
      if (om) {
        const line = t.line; let name; const ps = [];
        if (om === 3) { ps.push(this.headParam(false)); const o = this.next(); name = this.copName(o, 2); }
        else if (om === 2) { const o = this.next(); name = this.copName(o, true); ps.push(this.headParam(false)); }
        else { ps.push(this.headParam(false)); const o = this.next(); name = this.copName(o, false); ps.push(this.headParam(false)); }
        return this.headTail(name, line, ps, 'op');
      } }
    { const hm = this.headMode(); if (hm) return this.parseHead(hm); }
    if (t.t === 'kw' && t.v === 'return') {
      this.next(); const e = this.peek();
      const prop = (this.arm || 0) > 0;
      if (e.t === 'nl' || e.t === 'eof' || this.isOp('}')) return { type: 'Return', value: null, prop, line: t.line };
      return { type: 'Return', value: this.parseExpr(), prop, line: t.line };
    }
    if (t.t === 'op' && (t.v === '{' || t.v === '[')) {
      const c = this.findClose(this.pos), a = this.toks[c + 1];
      if (c >= 0 && a && a.t === 'op' && (a.v === '=' || a.v === ':=')) {
        const pat = this.parsePat(false);
        const op = this.next().v;
        const value = this.parseExpr();
        return { type: 'Destr', pat, op, value, line: t.line };
      }
    }
    if (t.t === 'kw' && t.v === 'is') return { type: 'ExprStmt', expr: this.parseIsExpr(true), line: t.line };
    const e = this.parseExpr();
    return { type: 'ExprStmt', expr: e, line: t.line };
  }

  /* --- выражения --- */
  parseExpr() {
    const line = this.peek().line;
    let left = this.parseUnary();
    const ak = this.nlCount(), at = this.peek(ak);
    if (((at.t === 'op' && ASSIGN_OPS.has(at.v)) || (at.t === 'cop' && at.comp)) && (left.type === 'Ident' || left.type === 'Member' || left.type === 'Index')) {
      this.pos += ak; const optok = this.next(), op = optok.v; this.skipNl();
      let value;
      if (left.type === 'Ident' && (op === '=' || op === ':=')) { /* x = _ + 1: дырки в правой части делают функцию */
        const col = []; col.kind = "d"; this.slots.push(col);
        try { value = this.parseExpr(); } finally { this.slots.pop(); }
        const up = this.slots[this.slots.length - 1];
        if (col.length && up && value.type === 'Ident' && /^_\d+$/.test(value.name)) { for (const nm of col) if (!up.includes(nm)) up.push(nm); } // k = _ : называет параметр охватывающей функции
        else if (col.length) value = this.mkLambda(col, value, false, value.line);
      } else value = this.parseExpr();
      if (optok.t === 'cop') return { type: 'Assign', target: left, op: ':=', value: this.mkOpCall(this.copName(optok, false), line, left, value), line };
      return { type: 'Assign', target: left, op, value, line };
    }
    left = this.parseBinaryFrom(left, 0);
    for (;;) {
      const k = this.nlCount(), t = this.peek(k);
      if (t.t === 'kw' && t.v === 'match') { this.pos += k; left = this.parseMatch(left); } else break;
    }
    if (this.isKw('when')) {
      const w = this.next(); this.skipNl();
      const cond = this.withArrows(() => this.parseBinary(0));
      left = { type: 'When', fn: left, cond, line: w.line };
    }
    return left;
  }
  parseBinary(min) { return this.parseBinaryFrom(this.parseUnary(), min); }
  parseBinaryFrom(left, min) {
    for (;;) {
      const k = this.nlCount(), t = this.peek(k);
      let op = null;
      if (t.t === 'cop' && !t.comp && k === 0) {   /* постфиксный оператор */
        const nx = this.peek(1);
        if (nx.t === 'nl' || nx.t === 'eof' || (nx.t === 'op' && ([')', ']', '}', ',', '->', '{'].includes(nx.v) || (nx.v !== '-' && BIN_PREC[nx.v] !== undefined))) || (nx.t === 'kw' && ['and', 'or', 'in'].includes(nx.v))) {
          this.next(); left = this.mkOpCall(this.copName(t, 2), t.line, left, null); continue;
        }
      }
      if (t.t === 'cop' && !t.comp) {
        const pr = this.copPrec(t); if (k > 0 || pr < min) break;
        this.pos += k; this.next(); this.skipNl();
        const right = this.parseBinary(pr + 1);
        left = this.mkOpCall(this.copName(t, false), t.line, left, right); continue;
      }
      if (t.t === 'op' && BIN_PREC[t.v] !== undefined) op = t.v;
      else if (t.t === 'kw' && (t.v === 'and' || t.v === 'or' || t.v === 'in' || t.v === 'is')) op = t.v;
      if (op === null) break;
      if (k > 0 && (op === '-' || op === 'is')) break;
      const p = BIN_PREC[op];
      if (p < min) break;
      this.pos += k; this.next(); this.skipNl();
      const right = op === '**' ? this.parseBinary(p) : this.parseBinary(p + 1);
      if (CMP.has(op) && left.type === 'Bin' && CMP.has(left.op) && !left.paren) left = { type: 'Chain', terms: [left.left, left.right, right], ops: [left.op, op], line: t.line };
      else if (CMP.has(op) && left.type === 'Chain' && !left.paren) { left.terms.push(right); left.ops.push(op); }
      else {
        const node = { type: 'Bin', op, left, right, line: t.line, col: t.col };
        const lit = x => x.type === 'Num' && typeof x.v === 'bigint';
        if ((op === '+' || op === '-') && lit(right)) {
          // цепочка «x ± 1 ± 2 …» с целыми литералами считается одной операцией
          let base = null, lits = null, ops = null;
          if (left.type === 'Bin' && left.fold) { base = left.fold.base; lits = left.fold.lits.concat([right.v]); ops = left.fold.ops.concat([op]); }
          else if (left.type === 'Bin' && (left.op === '+' || left.op === '-') && lit(left.right)) { base = left.left; lits = [left.right.v, right.v]; ops = [left.op, op]; }
          if (base) { let total = 0n; for (let i = 0; i < lits.length; i++) total += ops[i] === '+' ? lits[i] : -lits[i]; node.fold = { base, lits, ops, total }; }
        }
        left = node;
      }
    }
    return left;
  }
  parseUnary() {
    const t = this.peek();
    if (t.t === 'kw' && t.v === 'is') return this.parseIsExpr(false);
    if (t.t === 'op' && t.v === '-') { this.next(); this.skipNl(); return { type: 'Un', op: '-', arg: this.parseBinary(11), line: t.line, col: t.col }; }
    if (t.t === 'cop' && !t.comp) { this.next(); this.skipNl(); const a = this.parseBinary(11); return this.mkOpCall(this.copName(t, true), t.line, a, null); }
    if (t.t === 'kw' && t.v === 'await') { this.next(); return { type: 'Await', arg: this.parseUnary(), line: t.line }; }
    if (t.t === 'kw' && t.v === 'not') { this.next(); this.skipNl(); return { type: 'Un', op: 'not', arg: this.parseBinary(4), line: t.line, col: t.col }; }
    return this.parsePostfix(this.parsePrimary());
  }
  parsePostfix(e, noRange, noForeach) {
    for (;;) {
      const t = this.peek();
      if (t.t === 'op') {
        if (t.v === '(') {
          this.next(); const names = [];
          const args = this.withArrows(() => {
            const a = []; this.skipNl();
            const isMethod = e.type === 'Member';
            while (!this.isOp(')')) {
              { const t0 = this.peek(), t1 = this.peek(1), t2 = this.peek(2);
                if (t0.t === 'id' && t1.t === 'op' && t1.v === ':' && !(t2.t === 'op' && t2.v === '(' && !t2.sp)) { this.next(); this.next(); this.skipNl(); names[a.length] = t0.v; }
                else if (t0.t === 'op' && t0.v === '...') { this.next(); names[a.length] = '...'; } }
              if (isMethod) {
                const col = []; col.kind = 'm'; this.slots.push(col); let x;
                try { x = this.parseExpr(); } finally { this.slots.pop(); }
                if (col.length) x = this.mkLambda(col, x, false, x.line);
                a.push(x);
              } else if (this.slots.some(c => c.kind === 'm' || c.kind === 'd')) a.push(this.parseExpr()); // внутри аргумента метода или определения x = … дырки уходят наружу
              else {
                /* обычный вызов вне аргумента метода: twice(_ * 2, 5) — аргумент сам функция; голый _ (add(1, _)) — вся запись */
                const col = []; col.kind = 'p'; this.slots.push(col); let x;
                try { x = this.parseExpr(); } finally { this.slots.pop(); }
                if (col.length) {
                  if (x.type === 'Ident' && /^_\d+$/.test(x.name)) {
                    const up = this.slots[this.slots.length - 1];
                    if (!up) this.fail(x.name === '_1' ? '_ is only valid inside a call argument, a :: body or the right side of x = ...' : x.name + ' has no enclosing function', t);
                    for (const nm of col) if (!up.includes(nm)) up.push(nm);
                  } else x = this.mkLambda(col, x, false, x.line);
                }
                a.push(x);
              }
              this.skipNl();
              if (this.isOp(',')) { this.next(); this.skipNl(); } else if (!this.isOp(')')) this.fail('expected "," or ")", got ' + this.desc(this.peek()));
            }
            return a;
          });
          this.expectOp(')');
          { const cc = (e.col != null && e.col >= 0 && e.line === t.line) ? e.col : t.col;
            e = names.length ? { type: 'NCall', callee: e, args, names: Array.from(names, x => x || null), line: t.line, col: cc } : { type: 'Call', callee: e, args, line: t.line, col: cc }; }
          continue;
        }
        if (t.v === ':' && t.adj) {
          this.next(); this.next();
          const args = this.withArrows(() => {
            const a = []; this.skipNl();
            while (!this.isOp(')')) {
              a.push(this.parseExpr()); this.skipNl();
              if (this.isOp(',')) { this.next(); this.skipNl(); } else if (!this.isOp(')')) this.fail('expected "," or ")", got ' + this.desc(this.peek()));
            }
            return a;
          });
          this.expectOp(')');
          e = { type: 'Bind', callee: e, args, line: t.line }; continue;
        }
        if (t.v === '[') {
          this.next();
          const r = this.withArrows(() => {
            this.skipNl();
            let a = null, slice = false, b = null;
            if (!this.isOp('..')) a = this.parseExpr();
            if (this.isOp('..')) { this.next(); slice = true; if (!this.isOp(']') && this.peek().t !== 'nl') b = this.parseExpr(); }
            this.skipNl();
            return { a, slice, b };
          });
          this.expectOp(']');
          e = r.slice ? { type: 'Slice', obj: e, start: r.a, end: r.b, line: t.line, col: t.col } : { type: 'Index', obj: e, index: r.a, line: t.line, col: t.col };
          continue;
        }
        if (t.v === '.') {
          this.next(); this.skipNl(); const name = this.expectId();
          e = { type: 'Member', obj: e, name, line: t.line, col: t.col }; continue;
        }
        if (t.v === '?.') {
          this.next(); this.skipNl(); const name = this.expectId();
          e = { type: 'Member', obj: e, name, opt: true, line: t.line, col: t.col }; continue;
        }
        if (t.v === '::' && !noForeach) {
          this.next(); this.skipNl();
          let par = false, names = null, pairs = false;
          if (this.peek().t === 'id' && this.peek().v === 'par') {
            let k = 1; while (this.peek(k).t === 'nl') k++;
            if (this.isOp('{', k)) { this.pos += k; par = true; }
            else if (this.namesAhead(1) >= 0) { this.next(); par = true; }
          }
          let fn;
          if (this.namesAhead(0) >= 0) {
            names = [];
            while (!this.isOp('{')) { names.push(this.next().v); if (this.isOp(',')) this.next(); }
            if (names.length > 2) this.fail('at most two names allowed after ::', t);
            this.next(); this.skipNl();
            const body = this.withArrows(() => { const b = this.parseStatements(true); this.expectOp('}'); return b; });
            fn = { type: 'Lambda', params: names.map(n => ({ k: 'id', name: n })), body, isBlock: true, line: t.line };
            pairs = names.length === 2;
          } else if (this.isOp('{')) {
            this.next(); this.skipNl();
            fn = this.withArrows(() => this.parseBraceLambda());
          } else {
            const save = this.pos; const ptmp = []; ptmp.kind = 'm'; this.slots.push(ptmp); let probe; try { probe = this.parsePostfix(this.parsePrimary()); } finally { this.slots.pop(); } const at = this.peek();
            if (((at.t === 'op' && ASSIGN_OPS.has(at.v)) || (at.t === 'cop' && at.comp)) && (probe.type === 'Ident' || probe.type === 'Member' || probe.type === 'Index')) {
              /* xs:: total += _ — тело-присваивание в одну строку */
              this.pos = save;
              const col = []; col.kind = "m"; this.slots.push(col); let ex;
              try { ex = this.parseExpr(); } finally { this.slots.pop(); }
              fn = this.mkLambda(col, [{ type: 'ExprStmt', expr: ex, line: t.line }], true, t.line);
            } else fn = probe;
          }
          e = { type: 'Foreach', src: e, fn, par, pairs, line: t.line }; continue;
        }
      } else if (t.t === 'nl') {
        const k = this.nlCount(), c = this.peek(k);
        if (this.isOp('.', k) || this.isOp('::', k) || (c.t === 'kw' && c.v === 'as' && this.isOp('{', k + 1))) { this.pos += k; continue; }
      } else if (t.t === 'kw' && t.v === 'as' && this.isOp('{', 1)) {
        this.next(); this.next(); this.skipNl();
        const fields = [];
        while (!this.isOp('}')) {
          fields.push(this.expectId()); this.skipNl();
          if (this.isOp(',')) { this.next(); this.skipNl(); }
        }
        this.expectOp('}');
        e = { type: 'As', src: e, fields, line: t.line }; continue;
      }
      break;
    }
    return e;
  }
  namesAhead(k) {
    let i = k;
    for (;;) {
      if (this.peek(i).t !== 'id') return -1;
      i++;
      if (this.isOp(',', i)) { i++; continue; }
      break;
    }
    return this.isOp('{', i) ? i : -1;
  }
  parsePrimary() {
    const t = this.peek();
    if (t.t === 'num') { this.next(); return { type: 'Num', v: t.v, txt: t.txt, dec: t.dec, line: t.line }; }
    if (t.t === 'str') { this.next(); return { type: 'Str', v: t.v, line: t.line }; }
    if (t.t === 'istr') {
      this.next();
      /* дырка `_` внутри {…} относится к охватывающей функции: такие строки разбираем сразу, остальные — при выполнении */
      if (this.slots.length && /\{(?:[^}]*[^A-Za-z0-9_}])?\d*_\d*(?:[^A-Za-z0-9_}][^}]*)?\}/.test(t.v.replace(/\\[{}]/g, ''))) {
        const parts = []; const s = t.v; let i = 0, lit = '';
        while (i < s.length) {
          const c = s[i];
          if (c === '\\' && (s[i + 1] === '{' || s[i + 1] === '}')) { lit += s[i + 1]; i += 2; continue; }
          if (c === '{') {
            let d = 1, j = i + 1; while (j < s.length && d > 0) { if (s[j] === '{') d++; else if (s[j] === '}') d--; j++; }
            if (d !== 0) this.fail('unclosed "{" in interpolation', t);
            if (lit) { parts.push(lit); lit = ''; }
            const sub = new Parser(toV1(lex(s.slice(i + 1, j - 1)), { layout: false }));
            sub.slots = this.slots; sub.sidN = this.sidN;
            parts.push(sub.parseExprOnly()); this.sidN = sub.sidN; i = j; continue;
          }
          lit += c; i++;
        }
        if (lit) parts.push(lit);
        return { type: 'IFmt', parts, line: t.line };
      }
      return { type: 'IStr', v: t.v, line: t.line };
    }
    if (t.t === 'kw') {
      if (t.v === 'true' || t.v === 'false') { this.next(); return { type: 'Bool', v: t.v === 'true', line: t.line }; }
      if (t.v === 'none') { this.next(); return { type: 'None', line: t.line }; }
      if (t.v === 'return' && (this.arm || 0) > 0) {
        this.next(); const e = this.peek();
        if (e.t === 'nl' || e.t === 'eof' || this.isOp('}') || (e.t === 'kw' && (e.v === 'is' || e.v === 'else'))) return { type: 'Return', value: null, prop: true, line: t.line };
        return { type: 'Return', value: this.parseExpr(), prop: true, line: t.line };
      }
      if (t.v === 'next' || t.v === 'stop') { this.next(); return { type: 'Ctl', v: t.v === 'stop' ? 2 : 1, line: t.line }; }
      this.fail('unexpected token "' + t.v + '"');
    }
    if (t.t === 'id') {
      let k = 1; while (this.peek(k).t === 'nl') k++;
      if (!this.noArrow && this.isOp('->', k)) return this.parseLambdaHere();
      const lv = /^(\d+)_(\d*)$/.exec(t.v);
      if (lv) { /* дырка уровня: 1_ — самая внешняя неявная функция, 2_ — следующая, N_k — её k-й параметр */
        this.next();
        const L = +lv[1], k = lv[2] === '' ? 1 : +lv[2];
        const cnt = this.slots.filter(c => c.kind === 'm');
        if (L < 1 || L > cnt.length || k < 1) this.fail(t.v + ': no enclosing function at level ' + L, t);
        const tgt = cnt[L - 1], top = this.slots[this.slots.length - 1];
        let nm = '_' + k;
        if (tgt !== top) { if (!tgt.sid) tgt.sid = ++this.sidN; nm += '$' + tgt.sid; }
        if (!tgt.includes(nm)) tgt.push(nm);
        if (nm.includes('$') && tgt.nodes) { /* уже есть */ }
        return { type: 'Ident', name: nm, line: t.line };
      }
      if (t.v === '_' || /^_\d+$/.test(t.v)) { /* дырка: параметр безымянной функции */
        this.next();
        const slot = this.slots[this.slots.length - 1];
        if (!slot) this.fail(t.v + ' is only valid inside a call argument, a :: body or the right side of x = ...', t);
        const nm = t.v === '_' ? '_1' : t.v;
        if (!slot.includes(nm)) slot.push(nm);
        const nd = { type: 'Ident', name: nm, line: t.line };
        (slot.nodes || (slot.nodes = [])).push(nd);
        return nd;
      }
      this.next(); return { type: 'Ident', name: t.v, line: t.line, col: t.col };
    }
    if (t.t === 'op') {
      if (t.v === '(') {
        if (this.arrowAfterGroup()) return this.parseLambdaHere();
        this.next();
        const e = this.withArrows(() => { this.skipNl(); const x = this.parseExpr(); this.skipNl(); return x; });
        this.expectOp(')'); e.paren = true; return e;
      }
      if (t.v === '[') {
        if (this.arrowAfterGroup()) return this.parseLambdaHere();
        this.next();
        const items = this.withArrows(() => {
          const a = []; this.skipNl();
          while (!this.isOp(']')) {
            if (this.isOp('...')) { const st = this.next(); a.push({ type: 'Spread', arg: this.parseExpr(), line: st.line }); } else a.push(this.parseExpr());
            let sep = false;
            while (this.isOp(',') || this.peek().t === 'nl') { this.next(); sep = true; }
            if (!sep && !this.isOp(']')) this.fail('expected "," or "]", got ' + this.desc(this.peek()));
          }
          return a;
        });
        this.expectOp(']');
        return { type: 'Arr', items, line: t.line };
      }
      if (t.v === '{') {
        if (this.arrowAfterGroup()) return this.parseLambdaHere();
        this.next();
        const props = this.withArrows(() => {
          const a = []; this.skipNl();
          while (!this.isOp('}')) {
            const k = this.peek(); let key;
            if (this.isOp('...')) {
              this.next(); a.push({ spread: true, value: this.parseExpr() });
              let sep2 = false;
              while (this.isOp(',') || this.peek().t === 'nl') { this.next(); sep2 = true; }
              if (!sep2 && !this.isOp('}')) this.fail('expected "," or "}", got ' + this.desc(this.peek()));
              continue;
            }
            if (k.t === 'id' || k.t === 'str') { key = k.v; this.next(); } else this.fail('expected field name, got ' + this.desc(k));
            let value;
            if (this.isOp(':')) { this.next(); this.skipNl(); value = this.parseExpr(); }
            else if (k.t === 'id') value = { type: 'Ident', name: key, line: k.line };
            else this.fail('expected ":" after string key');
            a.push({ key, value });
            let sep = false;
            while (this.isOp(',') || this.peek().t === 'nl') { this.next(); sep = true; }
            if (!sep && !this.isOp('}')) this.fail('expected "," or "}", got ' + this.desc(this.peek()));
          }
          return a;
        });
        this.expectOp('}');
        return { type: 'Obj', props, line: t.line };
      }
    }
    this.fail('unexpected ' + this.desc(t));
  }

  /* --- лямбды и шаблоны --- */
  parseLambdaHead() {
    const t = this.peek(); let params;
    if (t.t === 'id') { this.next(); params = [{ k: 'id', name: t.v }]; }
    else if (t.t === 'op' && t.v === '(') { this.next(); params = this.parseParamList(')'); }
    else if (t.t === 'op' && (t.v === '{' || t.v === '[')) { params = [this.parsePat(false)]; }
    else this.fail('expected function (x -> ...), got ' + this.desc(t));
    this.skipNl(); this.expectOp('->'); this.skipNl();
    return params;
  }
  /* тело после "::{": скобки и есть блок функции; внутри любое число операторов */
  hasLambdaHead() {
    const t = this.peek();
    if (t.t === 'id') { let k = 1; while (this.peek(k).t === 'nl') k++; return this.isOp('->', k); }
    if (t.t === 'op' && (t.v === '(' || t.v === '{' || t.v === '[')) return this.arrowAfterGroup();
    return false;
  }
  parseBraceLambda() {
    const line = this.peek().line;
    if (!this.hasLambdaHead()) { /* ::{ ... @i ... }: параметры берутся из @-имён */
      const col = []; col.kind = "m"; this.slots.push(col); let body;
      try { body = this.parseStatements(true); } finally { this.slots.pop(); }
      this.expectOp('}');
      return this.mkLambda(col, body, true, line);
    }
    const params = this.parseLambdaHead();
    if (this.isOp('{')) { /* старая запись ::{i -> {...}}: внутренний блок занимает всё тело */
      const c = this.findClose(this.pos); let k = c + 1;
      while (this.toks[k] && this.toks[k].t === 'nl') k++;
      const a = this.toks[k];
      if (c >= 0 && a && a.t === 'op' && a.v === '}') {
        const body = this.parseBlock(); this.skipNl(); this.expectOp('}');
        return { type: 'Lambda', params, body, isBlock: true, line };
      }
    }
    const body = this.parseStatements(true); this.expectOp('}');
    return { type: 'Lambda', params, body, isBlock: true, line };
  }
  parseLambdaHere() {
    const t = this.peek();
    const params = this.parseLambdaHead();
    let body, isBlock = false;
    if (this.isOp('{')) { body = this.parseBlock(); isBlock = true; }
    else body = this.withArrows(() => this.parseExpr());
    return { type: 'Lambda', params, body, isBlock, line: t.line };
  }
  parseParamList(close) {
    const ps = []; this.skipNl();
    while (!this.isOp(close)) {
      ps.push(this.parsePat(false)); this.skipNl();
      if (this.isOp(',')) { this.next(); this.skipNl(); } else if (!this.isOp(close)) this.fail('expected "," or "' + close + '", got ' + this.desc(this.peek()));
    }
    this.expectOp(close);
    return ps;
  }
  /* mm=true: шаблон для match (литералы, условия); false: распаковка */
  parsePat(mm) {
    const t = this.peek();
    if (t.t === 'op' && t.v === '{') {
      this.next(); this.skipNl(); const props = [];
      while (!this.isOp('}')) {
        const k = this.peek(); if (k.t !== 'id' && k.t !== 'str') this.fail('expected field name, got ' + this.desc(k));
        if (k.t === 'str' && (this.isOp('.', 1) || this.isOp('(', 1))) {
          /* вычисляемый ключ: {"l{k}".interpret(), name} = obj; имя переменной = значение ключа */
          const keyExpr = this.withArrows(() => this.parsePostfix(this.parsePrimary()));
          let pat = { k: 'dyn' };
          if (this.isOp(':')) { this.next(); this.skipNl(); pat = this.parsePatValue(mm); }
          props.push({ keyExpr, pat });
          this.skipNl(); if (this.isOp(',')) { this.next(); this.skipNl(); }
          continue;
        }
        this.next(); let pat;
        if (this.isOp(':')) { this.next(); this.skipNl(); pat = this.parsePatValue(mm); }
        else pat = { k: 'id', name: k.v };
        props.push({ key: k.v, pat });
        this.skipNl(); if (this.isOp(',')) { this.next(); this.skipNl(); }
      }
      this.expectOp('}'); return { k: 'obj', props };
    }
    if (t.t === 'op' && t.v === '[') {
      this.next(); this.skipNl(); const items = []; let rest = null;
      while (!this.isOp(']')) {
        if (this.isOp('...')) { this.next(); rest = this.expectId(); }
        else items.push(this.parsePatValue(mm));
        this.skipNl(); if (this.isOp(',')) { this.next(); this.skipNl(); }
      }
      this.expectOp(']'); return { k: 'arr', items, rest };
    }
    if (t.t === 'id') { this.next(); return { k: 'id', name: t.v }; }
    this.fail('expected name or pattern, got ' + this.desc(t));
  }
  parsePatValue(mm) {
    const t = this.peek();
    if (t.t === 'op' && (t.v === '{' || t.v === '[')) return this.parsePat(mm);
    if (!mm) return this.parsePat(false);
    if (t.t === 'op' && IMPLICIT_OPS.has(t.v)) {
      const left = { type: 'Ident', name: '$subject', line: t.line };
      return { k: 'cond', expr: this.parseBinaryFrom(left, 0) };
    }
    if (t.t === 'id' && !this.isOp('(', 1) && !this.isOp('.', 1)) {
      const n = this.peek(1);
      if (n.t === 'nl' || (n.t === 'op' && (n.v === ',' || n.v === '}' || n.v === ']' || n.v === '->'))) { this.next(); return { k: 'id', name: t.v }; }
    }
    const s = this.noArrow; this.noArrow = true;
    try { return { k: 'lit', expr: this.parseBinary(0) }; } finally { this.noArrow = s; }
  }

  /* is-выражение: is условие -> значение / is ... / else -> значение */
  parseIsExpr(allowNoElse) {
    const it = this.peek(), arms = []; let hasElse = false;
    for (;;) {
      const t = this.next(); // is | else
      let cond = null;
      if (t.v === 'is') {
        const s = this.noArrow; this.noArrow = true;
        try { cond = this.parseBinary(0); } finally { this.noArrow = s; }
      } else hasElse = true;
      this.skipNl();
      if (!this.isOp('->')) this.fail('expected "->" after is condition, got ' + this.desc(this.peek()));
      this.next(); this.skipNl();
      const arm = { cond, line: t.line };
      this.arm = (this.arm || 0) + 1;
      try {
        if (this.isOp('{')) { arm.body = this.parseBlock(); arm.block = true; }
        else arm.body = this.withArrows(() => this.parseExpr());
      } finally { this.arm--; }
      arms.push(arm);
      if (hasElse) break;
      const k = this.nlCount(), c = this.peek(k);
      if (c.t === 'kw' && (c.v === 'is' || c.v === 'else')) { this.pos += k; continue; }
      break;
    }
    if (!hasElse && !allowNoElse) this.fail('is expression requires an else branch', it);
    return { type: 'IsExpr', arms, line: it.line };
  }

  parseMatch(subject) {
    const mt = this.next(); // match
    this.skipNl();
    if (!this.isOp('{')) this.fail('match: expected indented branches (is ... / else ...), got ' + this.desc(this.peek()));
    this.next(); this.skipNl();
    const arms = []; let hasElse = false;
    while (!this.isOp('}')) {
      const t = this.peek(); let arm;
      if (t.t === 'kw' && t.v === 'else') { this.next(); arm = { kind: 'else' }; hasElse = true; }
      else if (t.t === 'kw' && t.v === 'is') {
        this.next(); this.skipNl(); const c = this.peek();
        const s = this.noArrow; this.noArrow = true;
        try {
          if (c.t === 'op' && (c.v === '{' || c.v === '[')) arm = { kind: 'pat', pat: this.parsePat(true) };
          else if (c.t === 'op' && IMPLICIT_OPS.has(c.v)) arm = { kind: 'cond', expr: this.parseBinaryFrom({ type: 'Ident', name: '$subject', line: c.line }, 0) };
          else arm = { kind: 'cond', expr: this.parseBinary(0) };
        } finally { this.noArrow = s; }
      } else this.fail('match: expected "is ..." or "else", got ' + this.desc(t));
      arm.line = t.line;
      this.skipNl(); this.expectOp('->'); this.skipNl();
      this.arm = (this.arm || 0) + 1;
      try {
        if (this.isOp('{')) { arm.body = this.parseBlock(); arm.block = true; }
        else if (this.isKw('return')) { arm.body = [this.parseStatement()]; arm.block = true; } /* is … -> return x в одну строку */
        else arm.body = this.parseExpr();
      } finally { this.arm--; }
      arms.push(arm);
      const e = this.peek();
      if (!(e.t === 'nl' || this.isOp('}') || this.isKw('is') || this.isKw('else'))) this.fail('match: expected end of line after branch, got ' + this.desc(e));
      this.skipNl();
    }
    this.expectOp('}');
    if (!hasElse) this.fail('match requires an else branch', mt);
    return { type: 'Match', subject, arms, line: mt.line };
  }
}
/* ===== Prism v2: перевод нового синтаксиса (отступы, [k: v], where/select) в токены ядра ===== */
const SYNTAX_DEFAULT = (typeof process !== 'undefined' && process.env && process.env.PRISM_SYNTAX) || 'v2';
const LOWWORDS = new Set(['where', 'select']);
const isLow = t => t && t.t === 'id' && LOWWORDS.has(t.v);
const OPEN = '([{', CLOSE = ')]}';
const endsExpr = t => !!t && (t.t === 'id' || t.t === 'num' || t.t === 'str' || t.t === 'istr' || (t.t === 'kw' && (t.v === 'true' || t.v === 'false' || t.v === 'none' || t.v === 'next' || t.v === 'stop')) || (t.t === 'op' && CLOSE.includes(t.v)));
const mk = (t, v, line, extra) => Object.assign({ t, v, line, col: 0, sp: true }, extra || {});

/* 1. скобки: [k: v] -> объект, [:] -> пустой объект, [a:, b:] -> шаблон; type P [x, y] и as [a, b] -> список полей */
/* фигурные скобки в Prism не нужны: сначала обычная синтаксическая ошибка, затем (только если похоже на объект) подсказка */
function strayBrace(out, i) {
  const t = out[i];
  let msg = 'unexpected character "' + t.v + '"';
  if (t.v === '{') {
    let d = 0, k = i + 1, hasKey = false;
    for (; k < out.length; k++) {
      const x = out[k]; if (x.t !== 'op') continue;
      if (OPEN.includes(x.v)) d++;
      else if (CLOSE.includes(x.v)) { if (d === 0) break; d--; }
      else if (d === 0 && x.v === ':') hasKey = true;
    }
    const closed = k < out.length && out[k].v === '}';
    const empty = closed && out.slice(i + 1, k).every(x => x.t === 'nl');
    if (hasKey) msg += '';
    else if (empty) msg += '';
  }
  return syntaxErr(msg, t.line);
}
function bracketPass(src) {
  const out = src.map(t => Object.assign({}, t));
  const match = new Array(out.length).fill(-1), st = [];
  out.forEach((t, i) => {
    if (t.t !== 'op') return;
    if (t.v === '{' || t.v === '}') throw strayBrace(out, i);
    if (OPEN.includes(t.v)) st.push(i);
    else if (CLOSE.includes(t.v)) { const j = st.pop(); if (j === undefined) throw syntaxErr('unmatched "' + t.v + '"', t.line); match[j] = i; match[i] = j; }
  });
  if (st.length) throw syntaxErr('unclosed "' + out[st[st.length - 1]].v + '"', out[st[st.length - 1]].line);
  for (let i = 0; i < out.length; i++) {
    const t = out[i];
    if (!(t.t === 'op' && t.v === '[')) continue;
    const p = out[i - 1], p2 = out[i - 2], j = match[i];
    if (p && p.t !== 'nl' && endsExpr(p) && !t.sp && !(p.t === 'id' && p2 && p2.t === 'id' && p2.v === 'type')) continue; // a[0]
    const fields = (p && p.t === 'kw' && p.v === 'as') || (p && p.t === 'id' && p2 && p2.t === 'id' && p2.v === 'type' && (i < 3 || out[i - 3].t === 'nl'));
    let obj = fields, empty = false;
    if (!obj) {
      if (j === i + 2 && out[i + 1].t === 'op' && out[i + 1].v === ':') { obj = true; empty = true; }
      else {
        let d = 0;
        for (let k = i + 1; k < j; k++) {
          const x = out[k]; if (x.t !== 'op') continue;
          if (OPEN.includes(x.v)) d++; else if (CLOSE.includes(x.v)) d--;
          else if (d === 0 && x.v === ':' && !x.adj) { obj = true; break; }
        }
      }
    }
    if (!obj) continue;
    out[i].v = '{'; out[i].gen = true; out[j].v = '}'; out[j].gen = true;
    if (empty) out[i + 1].del = true;
    else if (!fields) {
      let d = 0;
      for (let k = i + 1; k < j; k++) {
        const x = out[k]; if (x.t !== 'op') continue;
        if (OPEN.includes(x.v)) d++; else if (CLOSE.includes(x.v)) d--;
        else if (d === 0 && x.v === ':' && !x.adj) { const nx = out[k + 1]; if (k + 1 === j || (nx.t === 'op' && nx.v === ',') || nx.t === 'nl') x.del = true; }
      }
    }
  }
  return out.filter(t => !t.del);
}

/* 2. слова where / select: A where B select C -> (A).filter(B).map(C); ведущая .имя в B и C = _.имя */
function wherePass(src) {
  const a = src.slice();
  for (let guard = 0; guard < 5000; guard++) {
    const i = a.findIndex(isLow); if (i < 0) break;
    const kw = a[i];
    let s = i, d = 0;
    for (let k = i - 1; k >= 0; k--) {
      const x = a[k];
      if (x.t === 'op' && CLOSE.includes(x.v)) { d++; s = k; continue; }
      if (x.t === 'op' && OPEN.includes(x.v)) { if (d === 0) { s = k + 1; break; } d--; s = k; continue; }
      if (d > 0) { s = k; continue; }
      if (x.t === 'nl') { const nx = a[k + 1]; if (nx && (isLow(nx) || (nx.t === 'op' && (nx.v === '.' || nx.v === '::')))) { s = k + 1; continue; } s = k + 1; break; }
      if ((x.t === 'op' && (ASSIGN_OPS.has(x.v) || x.v === '->' || x.v === ',')) || (x.t === 'cop' && x.comp)) { s = k + 1; break; }
      if (x.t === 'kw' && (x.v === 'return' || x.v === 'else' || x.v === 'is')) { s = k + 1; break; }
      s = k;
    }
    while (a[s] && a[s].t === 'nl') s++;
    if (s >= i) throw syntaxErr('expected expression before ' + kw.v, kw.line);
    let e = a.length; d = 0;
    for (let k = i + 1; k < a.length; k++) {
      const x = a[k];
      if (x.t === 'eof') { e = k; break; }
      if (x.t === 'op' && OPEN.includes(x.v)) { d++; continue; }
      if (x.t === 'op' && CLOSE.includes(x.v)) { if (d === 0) { e = k; break; } d--; continue; }
      if (d === 0 && (x.t === 'nl' || isLow(x) || (x.t === 'op' && (x.v === '::' || x.v === ',')))) { e = k; break; }
    }
    const r = a.slice(i + 1, e);
    if (!r.length) throw syntaxErr('expected expression after ' + kw.v, kw.line);
    const rr = [];
    r.forEach((x, m) => {
      if (x.t === 'op' && x.v === '[' && r[m + 1] && r[m + 1].t === 'str' && r[m + 2] && r[m + 2].t === 'op' && r[m + 2].v === ']') { // ["имя"] = _["имя"]
        const pv = r[m - 1];
        if (!pv || ((pv.t === 'op' && !CLOSE.includes(pv.v)) || pv.t === 'cop') || (pv.t === 'kw' && ['and', 'or', 'not', 'is', 'in'].includes(pv.v))) rr.push(mk('id', '_', x.line));
      } else if (x.t === 'op' && x.v === '.' && r[m + 1] && r[m + 1].t === 'id') {
        const pv = r[m - 1];
        if (!pv || ((pv.t === 'op' && !CLOSE.includes(pv.v)) || pv.t === 'cop') || (pv.t === 'kw' && ['and', 'or', 'not', 'is', 'in'].includes(pv.v))) rr.push(mk('id', '_', x.line));
      }
      rr.push(x);
    });
    const L = a.slice(s, i);
    a.splice(s, e - s, mk('op', '(', L[0].line, { col: L[0].col }), ...L, mk('op', ')', kw.line), mk('op', '.', kw.line), mk('id', kw.v === 'where' ? 'filter' : 'map', kw.line), mk('op', '(', kw.line), ...rr, mk('op', ')', kw.line));
  }
  return a;
}

/* 3. отступы -> блоки */
function layoutPass(src) {
  const lines = []; let cur = [], depth = 0;
  for (const t of src) {
    if (t.t === 'eof') break;
    if (t.t === 'nl' && depth === 0) { if (cur.length) lines.push(cur); cur = []; continue; }
    cur.push(t);
    if (t.t === 'op') { if (OPEN.includes(t.v)) depth++; else if (CLOSE.includes(t.v)) depth--; }
  }
  if (cur.length) lines.push(cur);
  const out = [], stack = [];
  const nl = ln => mk('nl', undefined, ln);
  const isHeader = L => {
    if (L.length < 2 || L[0].t !== 'id' || L[L.length - 1].t !== 'op' || L[L.length - 1].v !== '=') return false;
    let d = 0;
    for (let k = 1; k < L.length - 1; k++) {
      const x = L[k];
      if (x.t === 'op') { if (OPEN.includes(x.v)) d++; else if (CLOSE.includes(x.v)) d--; else if (d === 0 && (ASSIGN_OPS.has(x.v) || x.v === '.' || x.v === '::' || x.v === '->')) return false; }
    }
    return true;
  };
  const isForeachTail = L => {
    let k = L.length - 1;
    while (k >= 0 && (L[k].t === 'id' || (L[k].t === 'op' && L[k].v === ','))) k--;
    return k >= 0 && L[k].t === 'op' && L[k].v === '::';
  };
  for (let li = 0; li < lines.length; li++) {
    const L = lines[li].slice(), I = L[0].col, ln = L[0].line;
    while (stack.length && I < stack[stack.length - 1].body) { stack.pop(); out.push(mk('op', '}', ln, { gen: true })); out.push(nl(ln)); }
    for (let k = 0; k < L.length; k++) { // xs::[par] a[,b] -> тело (в одну строку)
      if (!(L[k].t === 'op' && L[k].v === '::')) continue;
      let e = k + 1;
      while (e < L.length && (L[e].t === 'id' || (L[e].t === 'op' && L[e].v === ','))) e++;
      if (e > k + 1 && e < L.length && L[e].t === 'op' && L[e].v === '->' && (e - k > 2 || L[k + 1].v === 'par' || L[e - 1].t === 'id' && e - 1 > k + 1)) {
        L.splice(e, 1, mk('op', '{', ln, { gen: true })); L.push(mk('op', '}', ln, { gen: true })); break;
      }
    }
    const last = L[L.length - 1], next = lines[li + 1];
    let open = false;
    if (next && next[0].col > I) {
      if (last.t === 'op' && last.v === '->') open = true;
      else if (last.t === 'kw' && last.v === 'match') open = true;
      else if (isForeachTail(L)) open = true;
      else if (isHeader(L)) { L.pop(); open = true; }
    }
    out.push(...L);
    if (open) { out.push(mk('op', '{', last.line, { gen: true })); stack.push({ body: next[0].col }); }
    out.push(nl(last.line));
  }
  const ln = out.length ? out[out.length - 1].line : 1;
  while (stack.length) { stack.pop(); out.push(mk('op', '}', ln, { gen: true })); out.push(nl(ln)); }
  out.push({ t: 'eof', line: ln });
  return out;
}

/* 4. многострочная лямбда внутри скобок: f(x ->⏎    тело⏎) — тело идёт до сдвига влево или до закрывающей скобки */
function lambdaBlockPass(src) {
  const a = src.slice();
  let depth = 0;
  for (let i = 0; i < a.length; i++) {
    const t = a[i];
    if (t.t === 'op') { if (OPEN.includes(t.v)) depth++; else if (CLOSE.includes(t.v)) depth--; }
    if (!(depth > 0 && t.t === 'op' && t.v === '->' && a[i + 1] && a[i + 1].t === 'nl')) continue;
    let b = i + 1; while (a[b] && a[b].t === 'nl') b++;
    if (!a[b] || a[b].t === 'eof' || a[b].col === undefined) continue;
    const bodyCol = a[b].col;
    let d = 0, e = -1;
    for (let k = b; k < a.length; k++) {
      const x = a[k];
      if (x.t === 'eof') { e = k; break; }
      if (x.t === 'op' && OPEN.includes(x.v)) { d++; continue; }
      if (x.t === 'op' && CLOSE.includes(x.v)) { if (d === 0) { e = k; break; } d--; continue; }
      if (d === 0 && x.t === 'nl') { let m = k + 1; while (a[m] && a[m].t === 'nl') m++; if (!a[m] || a[m].t === 'eof' || a[m].col < bodyCol || (a[m].t === 'op' && CLOSE.includes(a[m].v))) { e = k; break; } }
    }
    if (e < 0) continue;
    const ln = t.line;
    const body = a.slice(b, e);
    while (body.length && body[body.length - 1].t === 'nl') body.pop();
    body.push({ t: 'eof', line: ln });
    const inner = layoutPass(lambdaBlockPass(body));
    inner.pop();
    a.splice(i + 1, e - (i + 1), mk('op', '{', ln, { gen: true }), ...inner, mk('op', '}', ln, { gen: true }));
    depth = depth; // скобки внутри уже сбалансированы
  }
  return a;
}

function toV1(toks, opts) {
  let t = wherePass(bracketPass(toks));
  if (!opts || opts.layout !== false) t = layoutPass(lambdaBlockPass(t));
  return t;
}
/* ===== Prism: значения и ядро интерпретатора ===== */
const REPR2 = { on: false }; /* в синтаксисе v2 объекты печатаются как [k: v] */
const TYPENAMES = new Set(['number', 'int', 'float', 'string', 'bool', 'none', 'array', 'object', 'function', 'error', 'stream']);
const isPlain = v => v !== null && typeof v === 'object' && !(v instanceof Dec) && !Array.isArray(v) && !(v instanceof Stream) && !(v instanceof PError) && !(v instanceof Closure) && !(v instanceof Native) && !(v instanceof TypeDef) && !(v instanceof Task);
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
  if (v instanceof Task) return '<task' + (v.done ? ' done' : '') + '>';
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
    this.tasks = []; this.main = null; this.warp = 0; this.t0 = performance.now();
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
    return this.err('undefined variable "' + name + '"' + (sg ? '. Did you mean: "' + sg + '"?' : ''), n);
  }
  noMethod(what, name, list, env, n) {
    let sg = suggestName(name, list);
    return this.err(what + ' has no method .' + name + (sg ? '. Did you mean: .' + sg + '?' : ''), n);
  }
  err(msg, n) { const e = new PrismError(msg, n && n.line); if (n && n.col != null && n.col >= 0) e.col = n.col; return e; }

  /* ---- запуск ---- */
  parseSrc(src) { const p = new Parser(this.lexSrc(src, true)).parseProgram(); p.hw = markHw(p); return normAst(p, new WeakMap()); }
  runMain(src) {
    const prog = this.parseSrc(src);
    const env = new Env(this.globals);
    if (prog.hw) this.main = this.spawn(this.gExec(prog, env)); else { try { this.exec(prog, env); if (this.last instanceof Stream) for (const _ of this.last); } catch (e) { if (!(e instanceof RetSig)) throw e; } }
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
    } catch (e) { if (e instanceof RetSig && !lc) return e.v; throw e; }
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
    if (p.k === 'lit' || p.k === 'cond' || p.k === 'typed') return true;
    if (p.k === 'obj') return p.props.some(q => this.hasLit(q.pat));
    if (p.k === 'arr') return p.items.some(q => this.hasLit(q));
    return false;
  }
  mkFn(s, env) {
    markCap(env);
    const mk = (c, blk) => { const f = new Closure(c.params, c.body, env, blk, s.name); f.async = !!c.async; return f; };
    if (!s.clauses) return mk(s, s.isBlock !== false);
    if (s.clauses.length === 1 && !s.clauses[0].params.some(p => this.hasLit(p))) { const c = s.clauses[0]; return mk(c, c.isBlock); }
    const f = new Closure([], null, env, true, s.name); f.clauses = s.clauses; return f;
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
        return ok && this.matchPat(p.pat, v, env, n);
      }
      case 'lit': return eq(this.ev(p.expr, env), v);
      case 'cond': { const e2 = new Env(env); e2.vars.set('$subject', { v, mut: false }); const r = this.ev(p.expr, e2); if (typeof r !== 'boolean') throw this.err('pattern condition must be bool, got ' + typeOf(r), n); return r; }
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
        this.checkWritable(f, name, n); f.b.v = val; return val;
      }
      if (!f) throw this.err('undefined variable "' + name + '"', n);
      if (Array.isArray(f.b.v)) this.checkContent(f, name, n); else this.checkWritable(f, name, n);
      f.b.v = this.compound(op, f.b.v, val, n);
      return f.b.v;
    }
    if (op === '=') throw this.err('cannot assign to a field or element with =', n);
    const root = this.rootIdent(t);
    if (!root) throw this.err('cannot assign to an expression result', n);
    const f = this.findBinding(env, root.name);
    if (!f) throw this.err('undefined variable "' + root.name + '"', n);
    this.checkContent(f, root.name, n);
    const cont = this.ev(t.obj, env);
    if (t.type === 'Member') {
      if (!isPlain(cont)) throw this.err('cannot assign a field of ' + typeOf(cont) + '', n);
      const cur = Object.prototype.hasOwnProperty.call(cont, t.name) ? cont[t.name] : null;
      cont[t.name] = op === ':=' ? val : this.compound(op, cur, val, n);
      return cont[t.name];
    }
    const idx = this.ev(t.index, env);
    if (Array.isArray(cont)) {
      if (typeof idx !== 'bigint') throw this.err('array index must be int, got ' + typeOf(idx), n);
      const i = Number(idx) < 0 ? cont.length + Number(idx) : Number(idx);
      if (i < 0 || i >= cont.length) throw this.err('index ' + idx + ' out of range for array of length ' + cont.length, n);
      cont[i] = op === ':=' ? val : this.compound(op, cont[i], val, n);
      return cont[i];
    }
    if (isPlain(cont)) {
      const k = String(idx);
      const cur = Object.prototype.hasOwnProperty.call(cont, k) ? cont[k] : null;
      cont[k] = op === ':=' ? val : this.compound(op, cur, val, n);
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
        const out = [];
        for (const x of n.items) {
          if (x.type === 'Spread') { const v = this.ev(x.arg, env); for (const y of this.iterOf(v, x)) out.push(y); } else out.push(this.ev(x, env));
        }
        return out;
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
        if (n.op === '??') { const a = this.ev(n.left, env); return (a === null || a instanceof PError) ? this.ev(n.right, env) : a; }
        return this.binop(n.op, this.ev(n.left, env), this.ev(n.right, env), n);
      }
      case 'Lambda': { markCap(env); const c = new Closure(n.params, n.body, env, n.isBlock, null); c.async = !!n.async; return c; }
      case 'Val': return n.v;
      case 'Block': try { return this.runBlock(n.body, new Env(env)); } catch (e) { if (e instanceof RetSig) return e.v; throw e; }
      case 'Await': return this.syncAwait(this.ev(n.arg, env), n);
      case 'NCall': return this.evNCall(n, env);
      case 'Call': { const r = this.evCall(n, env); return r instanceof ArrChain ? Array.from(r) : r; }
      case 'Member': { const o = this.ev(n.obj, env); if (n.opt && o === null) return null; if (n.name === 'len') { if (Array.isArray(o)) return BigInt(o.length); if (typeof o === 'string') return BigInt(sLen(o)); } const r = this.getMember(o, n.name, n, env); if (r instanceof Native) { markCap(env); } return r; }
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
    if (typeof b === 'string') { if (typeof a !== 'string') throw this.err('"x in string" requires a string on the left, got ' + typeOf(a), n); return b.includes(a); }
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
    throw this.err('"in" is not supported for ' + typeOf(b), n);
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
    return new Native((f.name || 'call') + ':(…)', extra => {
      if (extra.length) throw this.err('bound call f:(...) takes no arguments, got ' + extra.length, n);
      return this.callFn(f, args, false, n);
    });
  }
  evCall(n, env) {
    let f;
    if (n.callee.type === 'Member') {
      const recv = this.evRaw(n.callee.obj, env);
      if (n.callee.opt && recv === null) return null;
      f = this.getMember(recv, n.callee.name, n.callee, env);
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
    if (Array.isArray(o) || typeof o === 'string') {
      if (typeof i !== 'bigint') throw this.err('index must be int, got ' + typeOf(i) + (typeof i === 'number' ? '' : ''), n);
      const L = typeof o === 'string' ? sLen(o) : o.length;
      const k = Number(i) < 0 ? L + Number(i) : Number(i);
      if (k < 0 || k >= L) return null;
      return typeof o === 'string' ? sAt(o, k) : o[k];
    }
    if (isPlain(o)) { const k = String(i); return Object.prototype.hasOwnProperty.call(o, k) ? o[k] : null; }
    throw this.err('cannot index ' + typeOf(o), n);
  }
  /* срез a[от..до]: конец не включается, отрицательные счёт с конца, выход за границы обрезается */
  evSlice(n, env) {
    const o = this.ev(n.obj, env);
    const isS = typeof o === 'string';
    if (!isS && !Array.isArray(o)) throw this.err('slice requires an array or string, got ' + typeOf(o), n);
    const bound = (node, dflt) => {
      if (!node) return dflt;
      const v = this.ev(node, env);
      if (typeof v !== 'bigint') throw this.err('slice bounds must be int, got ' + typeOf(v), n);
      return Number(v);
    };
    const L = isS ? sLen(o) : o.length;
    let a = bound(n.start, 0), b = bound(n.end, L);
    a = a < 0 ? Math.max(0, L + a) : Math.min(a, L);
    b = b < 0 ? Math.max(0, L + b) : Math.min(b, L);
    if (a >= b) return isS ? '' : [];
    return isS ? sSlice(o, a, b) : o.slice(a, b);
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
    throw this.err('cannot iterate over ' + typeOf(v), n);
  }
  evForeach(n, env) {
    const raw = this.evRaw(n.src, env);
    const f = this.ev(n.fn, env);
    /* next/stop: LoopCtl из тела; возвращает true, если нужно остановиться */
    const call = (args) => {
      try { this.loopcall = !n.par; const rv = this.callFn(f, args, n.par, n); if (rv instanceof Stream) for (const _ of rv); return false; }
      catch (e) { this.loopcall = false; if (e instanceof LoopCtl) { if (n.par) throw this.err('next/stop cannot be used in ::par', n); return e.ctl === 2; } throw e; }
    };
    if (n.pairs) {
      if (isPlain(raw)) { for (const k of Object.keys(raw)) if (call([k, raw[k]])) break; return null; }
      let i = 0n; for (const x of this.iterOf(raw, n)) if (call([i++, x])) break;
      return null;
    }
    const src = this.iterOf(raw, n);
    if (n.par && src instanceof Stream && src.stateful) throw this.err('::par cannot be used on a stateful stream', n);
    if (f instanceof Closure && !f.clauses && !f.async && f.params.length === 1 && f.params[0].k === 'id') {
      /* простое тело: одно окружение на все итерации, пока его не захватило замыкание */
      const pn = f.params[0].name, body = f.body, blk = f.isBlock, par = n.par;
      let env = null;
      const drain = r => { const lv = r ? r.ret : this.last; if (lv instanceof Stream) for (const _ of lv); };
      const step = x => {
        if (env === null || env.cap) { env = new Env(f.env, par); env.vars.set(pn, { v: x, mut: true, param: true, frozenRef: false }); }
        else { const vm = env.vars; vm.clear(1); const b = vm.v[0]; b.v = x; b.mut = true; b.param = true; b.frozenRef = false; }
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
    if (Array.isArray(a)) return a.concat([b]); // arr + x: новый массив с x в конце
    throw this.err('cannot add ' + typeOf(a) + ' and ' + typeOf(b), n);
  }
  mul(a, b, n) {
    if (isNum(a) && isNum(b)) return this.arith('*', a, b, n);
    let s = null, k = null;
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
  now() { return performance.now() + this.warp; },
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
  sleepUntil(w) {
    const d = w - this.now();
    if (d <= 0) return;
    const o = this.opts;
    if (o.skip > 0 && this.lines <= o.skip) { this.warp += d; return; } // повторный проход после ввода: уже прошедшее ожидание не повторяем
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
    return {
      wait: nat('wait', a => {
        if (a.length !== 1 || !isNum(a[0]) || Number(a[0]) < 0) throw new PrismError('time.wait(ms) takes one number >= 0');
        self.runFor(Number(a[0])); return null;
      }),
      program: nat('program', () => self.now() - self.t0),
      time: nat('time', () => stamp(new Date(Date.now() + self.warp), false)),
      world: nat('world', () => stamp(new Date(Date.now() + self.warp), true)),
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
/* ===== Prism: встроенные функции и методы ===== */
const nat = (name, fn) => new Native(name, fn);
const parseIntStr = s => { const t = s.trim(); return /^[+-]?\d+$/.test(t) ? BigInt(t) : new PError('"' + s + '" is not a valid int'); };
const parseFloatStr = s => { const t = s.trim(); if (!/^[+-]?(\d+\.?\d*|\.\d+)$/.test(t)) return new PError('"' + s + '" is not a valid float'); return DEC.prec > 0 ? decParse(t) : parseFloat(t); };
const ARR_METHODS = ['all', 'any', 'avg', 'chunk', 'count', 'cycle', 'enumerate', 'expand', 'expand_bfs', 'expand_bfs_once', 'expand_once', 'filter', 'find', 'first', 'flat', 'flat_map', 'group_by', 'map', 'max_by', 'min_by', 'par', 'partition', 'reduce', 'repeat', 'scan', 'skip', 'skip_while', 'sort', 'sum', 'take', 'take_while', 'to_list', 'unique', 'window', 'zip', 'contains', 'copy', 'dcopy', 'index_of', 'insert', 'join', 'last', 'len', 'max', 'min', 'pop', 'remove', 'reverse'];
const STR_METHODS = ['capitalize', 'center', 'chars', 'contains', 'count', 'ends_with', 'first', 'index_of', 'insert', 'interpret', 'is_alpha', 'is_digit', 'json', 'last', 'last_index_of', 'len', 'lines', 'lower', 'pad_left', 'pad_right', 'remove', 'repeat', 'replace', 'reverse', 'skip', 'split', 'split_once', 'starts_with', 'strip_prefix', 'strip_suffix', 'take', 'to_float', 'to_int', 'to_number', 'trim', 'upper'];
const NUM_METHODS = ['to_string', 'to_int', 'to_float'];
const METHOD_NAMES = new Set([...ARR_METHODS, ...STR_METHODS, ...NUM_METHODS]);
const ARR_ONLY = new Set(['copy', 'dcopy', 'len', 'last', 'reverse', 'contains', 'index_of', 'join', 'min', 'max', 'pop', 'remove', 'insert']);
const LAZY = new Set(['map', 'filter', 'take', 'skip', 'take_while', 'skip_while', 'zip', 'flat', 'enumerate']);

Object.assign(Interp.prototype, {
  setupGlobals() {
    const g = this.globals, self = this;
    const def = (name, fn) => g.vars.set(name, { v: nat(name, fn), mut: false });
    def('print', a => {
      const k = ++self.lines;
      if (k > self.maxLines) throw new PrismError('output limit exceeded (' + self.maxLines + ' lines)');
      if (k <= (self.opts.skip || 0)) return null; // повторный запуск после ввода: уже показанное пропускаем
      self.opts.print(a.map(str).join(' ')); return null;
    });
    self.mkRange = (s, e, st) => {
      const stream = new Stream(function* () { if (st > 0n) for (let i = s; e === null || i < e; i += st) yield i; else for (let i = s; e === null || i > e; i += st) yield i; });
      stream.range = { s, e, st };
      return stream;
    };
    def('range', a => {
      const nums = a.map(x => { if (typeof x !== 'bigint') throw new PrismError('range: expected int, got ' + typeOf(x) + (typeof x === 'number' ? '' : '')); return x; });
      let s = 0n, e, st = 1n;
      if (nums.length === 1) e = nums[0]; else if (nums.length === 2) { s = nums[0]; e = nums[1]; } else if (nums.length === 3) { s = nums[0]; e = nums[1]; st = nums[2]; }
      else throw new PrismError('range takes 1 to 3 arguments');
      if (st === 0n) throw new PrismError('range: step cannot be 0');
      return self.mkRange(s, e, st);
    });
    def('len', a => { const v = a[0]; if (typeof v === 'string') return BigInt(sLen(v)); if (Array.isArray(v)) return BigInt(v.length); if (v instanceof Stream) return BigInt(Array.from(v).length); if (isPlain(v)) return BigInt(Object.keys(v).length); throw new PrismError('len: not supported for ' + typeOf(v)); });
    def('str', a => str(a[0]));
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
    def('gcd', a => {
      if (a.length !== 2 || !a.every(x => typeof x === 'bigint')) throw new PrismError('gcd(a, b) requires two ints');
      let [x, y] = a; if (x < 0n) x = -x; if (y < 0n) y = -y;
      while (y !== 0n) [x, y] = [y, x % y];
      return x;
    });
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
    def('precision', a => {   /* precision(n): n знаков после запятой для всех дробных чисел; 0 — обычный double; precision() — текущее значение */
      if (!a.length) return BigInt(DEC.prec);
      if (a.length !== 1 || typeof a[0] !== 'bigint' || a[0] < 0n || a[0] > 1000n) throw new PrismError('precision(n): n must be an int in 0..1000');
      DEC.prec = Number(a[0]); return null;
    });
    let seed = (self.opts.seed || 0x9e3779b9) >>> 0;
    def('random', () => { seed = (seed + 0x6D2B79F5) >>> 0; let t = seed; t = Math.imul(t ^ (t >>> 15), t | 1); t ^= t + Math.imul(t ^ (t >>> 7), t | 61); return ((t ^ (t >>> 14)) >>> 0) / 4294967296; });
    /* есть ли ещё строка ввода; если её нет и ввод не закрыт (eof:false) - программа ждёт пользователя */
    const more = () => { if (self.stdinPos < self.stdin.length) return true; if (self.opts.eof === false) throw new NeedInput(); return false; };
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
    const jsonStr = (v, depth) => {
      if (depth > 200) throw new PError('json_str: nesting too deep (cyclic data?)');
      if (v === null) return 'null'; if (typeof v === 'boolean') return v ? 'true' : 'false';
      if (typeof v === 'bigint') return v.toString(); if (v instanceof Dec) return decStr(v);
      if (typeof v === 'number') { if (!Number.isFinite(v)) throw new PError('json_str: cannot encode inf/nan'); return fmtFloat(v); }
      if (typeof v === 'string') return JSON.stringify(v);
      if (Array.isArray(v)) return '[' + v.map(x => jsonStr(x, depth + 1)).join(',') + ']';
      if (isPlain(v)) return '{' + Object.keys(v).map(k => JSON.stringify(k) + ':' + jsonStr(v[k], depth + 1)).join(',') + '}';
      throw new PError('json_str: cannot encode ' + typeOf(v));
    };
    def('json_str', a => {
      if (a.length !== 1) throw new PrismError('json_str(x) takes one argument');
      try { return jsonStr(a[0], 0); } catch (e) { if (e instanceof PError) return e; throw e; }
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
      catch (e) { if (e instanceof PrismError || e instanceof NeedInput) throw e; return new PError(fn + ': ' + (e && e.message || e)); }
      if (r.status >= 400) return new PError(fn + ': HTTP ' + r.status);
      const h = {}; for (const k of Object.keys(r.headers || {})) h[k.toLowerCase().replace(/-/g, '_')] = String(r.headers[k]);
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
    g.vars.set('request', {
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
        }, true))
      }, mut: false
    });
  },

  /* быстрый вызов лямбды с одним параметром: окружение переиспользуется, пока его не захватило замыкание */
  fn1(f, n) {
    if (f instanceof Closure && !f.clauses && !f.async && !f.isBlock && f.params.length === 1 && f.params[0].k === 'id') {
      const pn = f.params[0].name, body = f.body, fenv = f.env;
      let env = null, busy = false;
      return x => {
        if (busy) return this.callFn(f, [x], false, n);
        if (env === null || env.cap) { env = new Env(fenv, false); env.vars.set(pn, { v: x, mut: true, param: true, frozenRef: false }); }
        else { const vm = env.vars; vm.clear(1); const b = vm.v[0]; b.v = x; b.mut = true; b.param = true; b.frozenRef = false; }
        busy = true;
        try { return this.ev(body, env); } finally { busy = false; }
      };
    }
    return x => this.callFn(f, [x], false, n);
  },
  pred1(f, n) {
    const g = this.fn1(f, n);
    return x => { const r = g(x); if (typeof r !== 'boolean') throw this.err('predicate must return bool, got ' + typeOf(r) + ' ' + repr(r), n); return r; };
  },
  pred(f, x, n) {
    const r = this.callFn(f, [x], false, n);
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
    const b = env && env.lookup(name);
    if (!b || !(b.v instanceof Closure || b.v instanceof Native)) return null;
    const recvMut = n && n.obj ? this.isMutPath(n.obj, env) : true;
    return nat(name, a => this.callFn(b.v, [o, ...a], false, n, [recvMut]));
  },
  getMember(o, name, n, env) {
    const r = this.getMember0(o, name, n, env);
    if (r instanceof Native) {
      const NEED_IT = { map: 1, filter: 1, take_while: 1, skip_while: 1, zip: 1, find: 1, any: 1, all: 1, group_by: 1, reduce: 1, contains: 1, index_of: 1 };
      const NEED_STR = { contains: 1, starts_with: 1, ends_with: 1, index_of: 1, replace: 2 };
      const need = typeof o === 'string' ? NEED_STR[name] : (Array.isArray(o) || o instanceof Stream) ? (name === 'contains' || name === 'index_of' ? (Array.isArray(o) ? 1 : 0) : NEED_IT[name]) : 0;
      if (need) { const f = r.fn; return new Native(r.name, a => { if (a.length < need) throw this.err('.' + name + ': missing arguments', n); return f(a); }); }
    }
    return r;
  },
  getMember0(o, name, n, env) {
    if (o === null) throw this.err('cannot access ".' + name + '" of none', n);
    if (o instanceof Closure || o instanceof Native) {
      if (name === 'from') return nat('from', a => this.fromStream(o, a.length ? a[0] : null));
      const u = this.ufcs(o, name, n, env); if (u) return u;
      throw this.err('function has only .from(value)', n);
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
      const u = this.ufcs(o, name, n, env); if (u) return u;
      throw this.noMethod('number', name, NUM_METHODS, env, n);
    }
    if (typeof o === 'boolean') { const u = this.ufcs(o, name, n, env); if (u) return u; throw this.noMethod('bool', name, [], env, n); }
    if (o instanceof PError) { if (name === 'message') return o.message; throw this.err('error has only .message', n); }
    if (Object.prototype.hasOwnProperty.call(o, name)) return o[name];
    if (o instanceof TypeDef) throw this.err('type ' + o.name + ' has no member .' + name, n);
    switch (name) {
      case 'keys': return nat(name, () => Object.keys(o));
      case 'values': return nat(name, () => Object.values(o));
      case 'has': return nat(name, a => Object.prototype.hasOwnProperty.call(o, String(a[0])));
      case 'copy': return nat(name, () => tagLike(o, Object.assign({}, o)));
      case 'dcopy': return nat(name, () => deepCopy(o));
      case 'len': return nat(name, () => BigInt(Object.keys(o).length));
    }
    if (o[TYPE]) { const u = this.ufcs(o, name, n, env); if (u) return u; }
    return null;
  },

  /* методы, общие для массивов и потоков */
  iterMember(src, name, isArr, n, env) {
    const self = this, F = (f, a) => this.callFn(f, a, false, n);
    const st = !!(src instanceof Stream && src.stateful);
    /* массив даёт цепочку, которая идёт поэлементно; поток остаётся потоком */
    const wrap = g => (isArr || src instanceof ArrChain ? new ArrChain(g, st) : new Stream(g, st));
    const cnt = (k, what) => { if (typeof k !== 'bigint') throw self.err(what + '(n): n must be int, got ' + typeOf(k), n); return Number(k); };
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
      case 'zip': return nat(name, a => wrap(function* () {
        const other = self.iterOf(a[0], n)[Symbol.iterator](); const mine = src[Symbol.iterator]();
        for (;;) { const p = mine.next(); if (p.done) return; const q = other.next(); if (q.done) return; yield [p.value, q.value]; }
      }));
      case 'par': return nat(name, () => {
        if (st) throw self.err('.par() cannot be used on a stateful stream', n);
        return wrap(function* () { yield* src; }); // в песочнице выполняется последовательно
      });
      case 'find': return nat(name, a => { for (const x of src) if (self.pred(a[0], x, n)) return x; return null; });
      case 'any': return nat(name, a => { for (const x of src) if (self.pred(a[0], x, n)) return true; return false; });
      case 'all': return nat(name, a => { for (const x of src) if (!self.pred(a[0], x, n)) return false; return true; });
      case 'count': return nat(name, a => { let c = 0n; for (const x of src) if (!a.length || self.pred(a[0], x, n)) c++; return c; });
      case 'first': return nat(name, () => { for (const x of src) return x; return null; });
      case 'to_list': return nat(name, () => Array.from(src));
      case 'sum': return nat(name, () => { let s = 0n; for (const x of src) s = typeof s === 'bigint' && typeof x === 'bigint' ? s + x : self.add(s, x, n); return s; });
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
          if (typeof a[0] !== 'bigint') throw this.err('index must be int', n);
          const i = Number(a[0]) < 0 ? arr.length + Number(a[0]) : Number(a[0]);
          if (i < 0 || i >= arr.length) throw this.err('index ' + a[0] + ' out of range for array of length ' + arr.length, n);
          return arr.splice(i, 1)[0];
        });
      case 'remove': case 'insert':
        if (fromStream) throw this.err('.' + name + ' requires an array stored in a variable', n);
        return nat(name, a => {
          this.requireMutable(n.obj, env, n);
          if (typeof a[0] !== 'bigint') throw this.err('index must be int', n);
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
        if (typeof a[0] !== 'bigint' || a[0] < 0n) throw this.err(name + '(n): n must be int >= 0', n);
        const k = Number(a[0]);
        return name === 'skip' ? sSlice(s, k) : sSlice(s, 0, k);
      });
      case 'remove': case 'insert': return nat(name, a => {   /* строки неизменяемы: новая строка */
        const ins = name === 'insert', cs = Array.from(s), L = cs.length;
        if (a.length !== (ins ? 2 : 1)) throw this.err('.' + name + ' takes ' + (ins ? '2 arguments (index, text)' : '1 argument (index)'), n);
        if (typeof a[0] !== 'bigint') throw this.err('index must be int', n);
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
      case 'lines': return nat(name, () => { const l = s.split(/\r?\n/); if (l.length && l[l.length - 1] === '') l.pop(); return l; });
      case 'split': return nat(name, a => (!a.length ? s.split(/\s+/).filter(x => x !== '') : a[0] === '' ? Array.from(s) : s.split(str(a[0]))));
      case 'contains': return nat(name, a => s.includes(str(a[0])));
      case 'starts_with': return nat(name, a => s.startsWith(str(a[0])));
      case 'ends_with': return nat(name, a => s.endsWith(str(a[0])));
      case 'index_of': return nat(name, a => { const i = s.indexOf(str(a[0])); return i < 0 ? null : BigInt(sLen(s.slice(0, i))); });
      case 'replace': return nat(name, a => s.split(str(a[0])).join(str(a[1])));
      case 'reverse': return nat(name, () => Array.from(s).reverse().join(''));
      case 'repeat': return nat(name, a => { if (typeof a[0] !== 'bigint' || a[0] < 0n) throw this.err('repeat(n): n must be int >= 0', n); if (Number(a[0]) * s.length > 50000000) throw this.err('string too large', n); return s.repeat(Number(a[0])); });
      case 'pad_left': case 'pad_right': return nat(name, a => {
        if (typeof a[0] !== 'bigint') throw this.err(name + '(n, c): n must be int', n);
        const c = a.length > 1 ? a[1] : ' ';
        if (typeof c !== 'string' || sLen(c) !== 1) throw this.err(name + '(n, c): c must be a one-character string', n);
        const k = Number(a[0]) - sLen(s); if (k <= 0) return s;
        return name === 'pad_left' ? c.repeat(k) + s : s + c.repeat(k);
      });
      case 'count': return nat(name, a => { if (a.length !== 1) throw this.err('.count takes 1 argument', n); const x = str(a[0]); if (!x) throw this.err('count(sub): sub must not be empty', n); return BigInt(s.split(x).length - 1); });
      case 'last_index_of': return nat(name, a => { const i = s.lastIndexOf(str(a[0])); return i < 0 ? null : BigInt(sLen(s.slice(0, i))); });
      case 'split_once': return nat(name, a => { const x = str(a[0]); if (!x) throw this.err('split_once(sep): sep must not be empty', n); const i = s.indexOf(x); return i < 0 ? null : [s.slice(0, i), s.slice(i + x.length)]; });
      case 'is_digit': return nat(name, () => /^[0-9]+$/.test(s));
      case 'is_alpha': return nat(name, () => /^[A-Za-z]+$/.test(s));
      case 'capitalize': return nat(name, () => { const cs = Array.from(s); return cs.length ? cs[0].toUpperCase() + cs.slice(1).join('').toLowerCase() : s; });
      case 'center': return nat(name, a => {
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
    const u = this.ufcs(s, name, n, env); if (u) return u;
    throw this.noMethod('string', name, STR_METHODS, env, n);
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
function prismRun(opts) {
  const it = new Interp(opts);
  try { it.runMain(opts.source); return { ok: true }; }
  catch (e) {
    if (e instanceof NeedInput) return { ok: false, needInput: true }; return { ok: false, error: fmtError(e, opts.source), line: e instanceof PrismError && !e.file ? e.line : null }; }
}
if (typeof module !== 'undefined') module.exports = { prismRun };
const PRELUDE_SRC = "// Стандартная библиотека Prismflow, написанная на самом Prismflow:\n// один и тот же текст исполняют C-ядро и JS-песочница.\n// После правки запустите tools/gen_prelude.sh (C) и пересоберите песочницу (prism/build.js).\n\n// ---- числа ----\nlcm a b = is a == 0 or b == 0 -> 0 else -> div(abs(a * b), gcd(a, b))\nfactorial n = range(2, n + 1).reduce(1, (a, b) -> a * b)\nprod xs = xs.reduce(1, (a, b) -> a * b)\ncomb n k =\n    is k < 0 or k > n -> 0\n    else -> div(factorial(n), factorial(k) * factorial(n - k))\nbit_count n =\n    bits := 0\n    m := n\n    range(64):: _i\n        is m <= 0 -> stop\n        bits := bits + m % 2\n        m := div(m, 2)\n    bits\nisqrt n =\n    is n < 0 -> error(\"isqrt: negative number\")\n    is n < 2 -> n\n    else ->\n        nr x = div(x + div(n, x), 2)\n        nr.from(n).until(x -> x * x <= n).last()\n\n// ---- потоки ----\nuntil s p =\n    done := false\n    chk x =\n        r = not done\n        done := p(x)\n        r\n    s.take_while(chk)\niterate f x = f.from(x)\nunfold f seed =\n    st := seed\n    step _k =\n        r = f(st)\n        is r == none -> none\n        else ->\n            st := r[1]\n            r[0]\n    step.from(0).skip(1).take_while(x -> x != none)\n\n// ---- поиск в отсортированном массиве ----\nbisect_left xs x =\n    lo := 0\n    hi := len(xs)\n    range(64):: _i\n        is lo >= hi -> stop\n        mid = div(lo + hi, 2)\n        is xs[mid] < x -> lo := mid + 1\n        else -> hi := mid\n    lo\nbisect_right xs x =\n    lo := 0\n    hi := len(xs)\n    range(64):: _i\n        is lo >= hi -> stop\n        mid = div(lo + hi, 2)\n        is x < xs[mid] -> hi := mid\n        else -> lo := mid + 1\n    lo\npartition_point xs p =\n    lo := 0\n    hi := len(xs)\n    range(64):: _i\n        is lo >= hi -> stop\n        mid = div(lo + hi, 2)\n        is p(xs[mid]) -> lo := mid + 1\n        else -> hi := mid\n    lo\n\n// ---- куча (минимальная; элементы сравниваются как числа, строки или массивы) ----\nheap_push h x =\n    h += x\n    i := len(h) - 1\n    range(64):: _k\n        is i <= 0 -> stop\n        par = div(i - 1, 2)\n        is h[i] < h[par] ->\n            h[i], h[par] := h[par], h[i]\n            i := par\n        else -> stop\n    none\nheap_peek h = is len(h) == 0 -> error(\"heap_peek: heap is empty\") else -> h[0]\nheap_pop h =\n    is len(h) == 0 -> error(\"heap_pop: heap is empty\")\n    else ->\n        top = h[0]\n        tail = h.pop()\n        is len(h) > 0 ->\n            h[0] := tail\n            i := 0\n            range(64):: _k\n                l = 2 * i + 1\n                is l >= len(h) -> stop\n                r = l + 1\n                c = is r < len(h) and h[r] < h[l] -> r else -> l\n                is h[c] < h[i] ->\n                    h[c], h[i] := h[i], h[c]\n                    i := c\n                else -> stop\n        top\n\n// ---- массивы ----\ntranspose m = is len(m) == 0 -> [] else -> range(len(m[0])).map(j -> m.map(r -> r[j]).to_list()).to_list()\nrotate xs k =\n    n = len(xs)\n    is n == 0 -> xs\n    else ->\n        s = k % n\n        [...xs[s..n], ...xs[0..s]]\n\n// ---- комбинаторика (результат — массив массивов) ----\nproduct xs ys = xs.map(x -> ys.map(y -> [x, y]).to_list()).flat().to_list()\ncombinations xs k =\n    is k == 0 -> [[]]\n    is len(xs) < k -> []\n    else ->\n        head = xs[0]\n        tl = xs[1..len(xs)]\n        with_head = combinations(tl, k - 1).map(c -> [head, ...c]).to_list()\n        [...with_head, ...combinations(tl, k)]\n_perm_at xs i = permutations([...xs[0..i], ...xs[i + 1..len(xs)]]).map(p -> [xs[i], ...p]).to_list()\npermutations xs =\n    is len(xs) <= 1 -> [xs]\n    else -> range(len(xs)).map(i -> _perm_at(xs, i)).flat().to_list()\n";
