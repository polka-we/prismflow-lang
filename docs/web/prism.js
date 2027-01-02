/* ===== десятичные числа произвольной точности (float с точностью, которую задаёт precision) ===== */
/* места, где ждут int: bool (0/1) и целое float (4/2 -> 2) принимаются как int; дробное остаётся ошибкой */
const ci = x => (x === true ? 1n : x === false ? 0n : (typeof x === 'number' && Number.isInteger(x) && Math.abs(x) < 9e18) ? BigInt(x) : x);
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
class LoopCtl extends PrismError { constructor(ctl, line) { super('`next`/`stop` are used outside a loop: they only work directly in the body of a `::` loop or of a stream stage (map, keep, ...)', line); this.ctl = ctl; } }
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
class TrySig { constructor(v) { this.v = v; } }
class RetSig { constructor(v) { this.v = v; } }   /* return из ветки is/else: выход из ближайшей функции */
class NeedInput extends Error { constructor(wake) { super('input required'); this.wake = wake === undefined ? Infinity : wake; } }   /* wake: виртуальное время (мс), когда задачам снова есть что делать */
class PError { constructor(message, ex) { this.message = message; this.ex = ex || null; } }   /* ex: поля ошибки (kind, line, status, body, ...) */
class Stream { constructor(mk, stateful) { this.mk = mk; this.stateful = !!stateful; } [Symbol.iterator]() { return this.mk(); } }
const TYPE = Symbol('type'); /* скрытая метка типа у объекта */
class TypeDef { constructor(name, fields, env) { this.name = name; this.fields = fields; this.env = env; } }
class ArrChain extends Stream {} /* цепочка над массивом: выполняется поэлементно, в конце превращается в массив */
class Closure { constructor(params, body, env, isBlock, name) { this.params = params; this.body = body; this.env = env; this.isBlock = isBlock; this.name = name || null; this.clauses = null; } }
class Native { constructor(name, fn) { this.name = name; this.fn = fn; } }
/* объект хоста (страница браузера): get/set вызывают JS; Listenable — поток событий: `el.on_click:: e -> …` подписывает тело и сразу возвращается */
class HostObj { constructor(kind, get, set, raw) { this.kind = kind; this.get = get; this.set = set; this.raw = raw; } }
class Listenable { constructor(listen) { this.listen = listen; } }
class Task { constructor(gen) { this.gen = gen; this.done = false; this.value = null; this.error = null; this.wake = undefined; this.waitFor = null; this.running = false; this.awaited = false; } }

function afterHint(t) {   /* пояснение к «unexpected X after expression» */
  if (t.t === 'op') {
    if (t.v === ':') return ' (the statement is already complete). A colon is used only in a field [key: value], a named argument f(name: value), in := and in ::';
    if (t.v === '=') return ' (the statement is already complete). `=` declares a name at the start of a statement (name = value); to compare, write ==';
    if (t.v === ')' || t.v === ']' || t.v === '}') return ' (there is a closing bracket without an opening one)';
    if (t.v === '->') return ' (the statement is already complete). `->` belongs to a function: x -> expression';
  }
  if (t.t === 'id' && (t.v === 'where' || t.v === 'wh')) return ' (there is no `where`: to filter write xs.keep(condition), e.g. xs.keep(<2) or users.keep(.age > 17))';
  if (t.t === 'id' && (t.v === 'select' || t.v === 'sel')) return ' (there is no `select`: to transform write xs.map(f), e.g. xs.map(_ * 2) or users.map(.name))';
  if (t.t === 'id' || t.t === 'int' || t.t === 'num' || t.t === 'flt' || t.t === 'str' || t.t === 'istr') return ' (two values in a row: separate call arguments with commas inside parentheses, f(a, b), or join the values with an operator)';
  return '';
}
const KW = new Set(['return', 'match', 'is', 'else', 'as', 'and', 'or', 'not', 'true', 'false', 'none', 'when', 'in', 'await', 'next', 'stop']);
const OPS2 = ['..', ':=', '::', '->', '==', '!=', '<=', '>=', '**', '??', '+=', '-=', '*=', '/=', '?.', '<<', '>>'];
const OPS1 = '+-*/%<>=(){}[],.:@&|^~!?$#';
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
    if (c === '~' && src[i + 1] === '=' && !COP_CH.includes(src[i + 2] || ' ')) { push('op', '~='); i += 2; continue; }   /* x ~= f: положить f(x) в x */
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

const ASSIGN_OPS = new Set(['=', ':=', '+=', '-=', '*=', '/=', '~=']);
const IMPLICIT_OPS = new Set(['%', '+', '*', '/', '**', '==', '!=', '<', '>', '<=', '>=']);
const CMP = new Set(['<', '>', '<=', '>=']);
const BIN_PREC = { 'is': 4, 'in': 4, 'has': 4, 'or': 1, 'and': 2, '??': 3, '==': 4, '!=': 4, '<': 4, '>': 4, '<=': 4, '>=': 4, '|': 5, '^': 6, '&': 7, '<<': 8, '>>': 8, '+': 9, '-': 9, '*': 10, '/': 10, '%': 10, '**': 11 };


/* Документация из кода: строки /// над функцией или type (пустая строка сбрасывает) — то же, что в C-движке */
const DOC_KW = new Set(['is', 'else', 'return', 'next', 'stop', 'from', 'match', 'and', 'or', 'not', 'in', 'await', 'when']);
const docIsId = c => /[A-Za-z0-9_\u0080-￿]/.test(c);
function docHeader(l) {   // -> { name, head } | null
  let i = 0; const n = l.length; while (i < n && (l[i] === ' ' || l[i] === '\t')) i++;
  if (i >= n || !docIsId(l[i]) || /[0-9]/.test(l[i])) return null;
  const s = i; while (i < n && docIsId(l[i])) i++;
  if (l.slice(s, i) === 'type' && l[i] === ' ') {
    while (i < n && l[i] === ' ') i++;
    const s2 = i; while (i < n && docIsId(l[i])) i++;
    if (i === s2) return null;
    return { name: l.slice(s2, i), head: l.slice(s, n).replace(/[ \r]+$/, '') };
  }
  if (DOC_KW.has(l.slice(s, i))) return null;
  const ne = i; let params = 0;
  for (;;) {
    let j = i; while (j < n && l[j] === ' ') j++;
    if (j >= n) return null;
    if (l[j] === '=' && l[j + 1] !== '=') { if (!params) return null; return { name: l.slice(s, ne), head: l.slice(s, j).replace(/ +$/, '') }; }
    if (j === i) return null;
    let ok = false;
    if (docIsId(l[j])) { while (j < n && (docIsId(l[j]) || l[j] === '.')) j++; ok = true; }
    else if (l[j] === '[' || l[j] === '(') { let d = 0; for (; j < n; j++) { if (l[j] === '[' || l[j] === '(') d++; else if (l[j] === ']' || l[j] === ')') { if (--d === 0) { j++; ok = true; break; } } } }
    if (!ok) return null;
    params = 1; i = j;
  }
}
function docScan(src) {   // -> [{ name, head, text }]
  const out = []; let buf = null;
  for (const l of src.split('\n')) {
    const m = /^[ \t]*\/\/\/ ?(.*?)\r?$/.exec(l);
    if (m) { buf = buf === null ? [m[1]] : buf.concat([m[1]]); continue; }
    if (buf !== null) { const h = docHeader(l); if (h) out.push({ name: h.name, head: h.head.replace(/^[ \t]+/, ''), text: buf.join('\n') }); }
    buf = null;
  }
  return out;
}
class Parser {
  constructor(toks) { this.toks = toks; this.pos = 0; this.noArrow = false; this.tight = false; this.slots = []; this.sidN = 0; }
  peek(k) { return this.toks[Math.min(this.pos + (k || 0), this.toks.length - 1)]; }
  next() { return this.toks[this.pos++]; }
  isOp(v, k) { const t = this.peek(k); return t.t === 'op' && t.v === v; }
  isKw(v, k) { const t = this.peek(k); return t.t === 'kw' && t.v === v; }
  isKwTok(t, v) { return !!t && t.t === 'kw' && t.v === v; }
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
  tightly(f) { const s = this.tight; this.tight = true; try { return f(); } finally { this.tight = s; } }   /* is f x == 1  →  f(x) == 1 */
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
        this.fail('unexpected ' + this.desc(e2) + ' after expression' + afterHint(e2));
      }
      const pv = out[out.length - 1];
      if (st.type === 'FnDecl' && st.head && pv && pv.type === 'FnDecl' && pv.head && pv.name === st.name) pv.clauses.push(...st.clauses);
      else if (pv && pv.type === 'FnDecl' && pv.head && st.type === 'ExprStmt' && st.expr.type === 'Assign' && st.expr.op === '=' && st.expr.target.type === 'Ident' && st.expr.target.name === pv.name) {
        /* «имя = _ * …» после частных случаев — ещё один случай той же функции */
        const lam = st.expr.value; pv.clauses.push(lam.type === 'Lambda' ? { params: lam.params, body: lam.body, isBlock: lam.isBlock } : { params: [], body: lam, isBlock: false });
      } else out.push(st);
      const e = this.peek(), prev = this.toks[this.pos - 1];
      if (e.t === 'nl' || e.t === 'eof' || this.isOp('}') || (prev && prev.t === 'op' && prev.v === '}')) continue;
      this.fail('unexpected ' + this.desc(e) + ' after expression' + afterHint(e));
    }
    return out;
  }
  /* тело fn: { ... } или -> выражение (значение возвращается сразу) */
  parseFnBody() {
    this.skipNl();
    if (this.isOp('->')) {
      this.next(); this.skipNl();
      if (this.isOp('{')) return { body: this.parseBlock(), isBlock: true };
      return { body: this.withArrows(() => (this.cmdAhead() ? this.parseCommand() : this.parseExpr())), isBlock: false };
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
    if ((t.v === 'put' || t.v === 'putln') && n1.t === 'id' && this.peek(2).t === 'op' && this.peek(2).v === '=') return null;   /* «putln n=…» — вывод с присваиванием, а не объявление новой putln */
    if (n1.t === 'op' && n1.v === '(') {
      const c = this.findClose(this.pos + 1), a = this.toks[c + 1];
      if (c > 0 && a && this.isKwTok(a, 'when')) {
        let d = 0;
        for (let q = c + 2; q < this.toks.length; q++) {
          const x = this.toks[q];
          if (x.t === 'nl' || x.t === 'eof') return null;
          if (x.t !== 'op') continue;
          if (x.v === '(' || x.v === '[' || (x.v === '{' && !(d === 0 && x.gen))) d++;
          else if (x.v === ')' || x.v === ']' || x.v === '}') d--;
          else if (d === 0 && (x.v === '=' || (x.v === '{' && x.gen))) return 'paren';
        }
        return null;
      }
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
      if (this.isKwTok(a, 'when') && k > 1) {   /* имя a b when условие = … */
        let d = 0;
        for (let q = k + 1; ; q++) {
          const x = this.peek(q);
          if (x.t === 'nl' || x.t === 'eof') return null;
          if (x.t !== 'op') continue;
          if (x.v === '(' || x.v === '[' || (x.v === '{' && !(d === 0 && x.gen))) d++;
          else if (x.v === ')' || x.v === ']' || x.v === '}') d--;
          else if (d === 0 && (x.v === '=' || (x.v === '{' && x.gen))) return 'bare';
        }
      }
      if (a.t === 'op' && IMPLICIT_OPS.has(a.v) && this.peek(k - 1).t === 'id') {   /* имя n<0 = … — параметр с условием */
        let d = 0;
        for (let q = k; ; q++) {
          const x = this.peek(q);
          if (x.t === 'nl' || x.t === 'eof') return null;
          if (x.t !== 'op') continue;
          if (x.v === '(' || x.v === '[' || (x.v === '{' && !(d === 0 && x.gen))) d++;
          else if (x.v === ')' || x.v === ']' || x.v === '}') d--;
          else if (d === 0 && (x.v === '=' || (x.v === '{' && x.gen))) return 'bare';
        }
      }
      return a.t === 'op' && (a.v === '=' || a.v === '{') ? 'bare' : null;
    }
    return null;
  }
  /* `Add [l, r]`: имена в скобках после типа - это поля (по имени), а не элементы массива */
  typedFields(type, x, at) {
    if (x.k !== 'arr' || TYPENAMES.has(type)) return x;
    const bad = () => this.fail('in ' + type + ' [...] list field names: ' + type + ' [a, b] or ' + type + ' [a:, b: 0]', at);
    if (x.rest) bad();
    return { k: 'obj', props: x.items.filter(e => { if (e.k !== 'id') bad(); return e.name !== '_'; }).map(e => ({ key: e.name, pat: e })) };
  }
  /* `is Add [l, r]` - шаблон с типом, а не обращение по индексу */
  typedArmAhead() {
    const t = this.peek(), o = this.peek(1);
    if (t.t !== 'id' || !/^[A-Z]/.test(t.v) || !(o.t === 'op' && (o.v === '[' || o.v === '{'))) return false;
    for (let i = 0; i + 1 < this.toks.length; i++) if (this.toks[i].t === 'id' && this.toks[i].v === 'type' && this.toks[i + 1].v === t.v) return true;
    const c = this.findClose(this.pos + 1); let d = 0;
    for (let i = this.pos + 1; c >= 0 && i <= c; i++) {
      const k = this.toks[i]; if (k.t !== 'op') continue;
      if (k.v === '(' || k.v === '[' || k.v === '{') d++;
      else if (k.v === ')' || k.v === ']' || k.v === '}') d--;
      else if (d === 1 && (k.v === ',' || k.v === ':')) return true;
    }
    return false;
  }
  headParam(inParens) {
    const t = this.peek();
    if (t.t === 'id' && inParens) { /* Point p  /  Rect {w, h} : параметр с типом */
      const nx = this.peek(1);
      if (nx.t === 'id') { this.next(); this.next(); return { k: 'typed', type: t.v, pat: { k: 'id', name: nx.v } }; }
      if (nx.t === 'op' && (nx.v === '{' || nx.v === '[')) { this.next(); const at = this.peek(); return { k: 'typed', type: t.v, pat: this.typedFields(t.v, this.parsePat(true), at) }; }
    }
    if (t.t === 'id' && !inParens && this.peek(1).t === 'op' && IMPLICIT_OPS.has(this.peek(1).v)) {   /* n<0: имя с условием */
      this.next(); const s = this.noArrow; this.noArrow = true;
      try { return { k: 'cond', name: t.v, expr: this.parseBinaryFrom({ type: 'Ident', name: '$subject', line: t.line }, 0) }; } finally { this.noArrow = s; }
    }
    if (t.t === 'id') { this.next(); return { k: 'id', name: t.v }; }
    if (t.t === 'num') { this.next(); return { k: 'lit', expr: { type: 'Num', v: t.v, txt: t.txt, dec: t.dec, line: t.line } }; }
    if (t.t === 'str') { this.next(); return { k: 'lit', expr: { type: 'Str', v: t.v, line: t.line } }; }
    if (t.t === 'kw' && (t.v === 'true' || t.v === 'false')) { this.next(); return { k: 'lit', expr: { type: 'Bool', v: t.v === 'true', line: t.line } }; }
    if (t.t === 'kw' && t.v === 'none') { this.next(); return { k: 'lit', expr: { type: 'None', line: t.line } }; }
    if (t.t === 'op' && t.v === '-' && this.peek(1).t === 'num') { this.next(); const x = this.next(); return { k: 'lit', expr: { type: 'Num', v: x.v instanceof Dec ? decNeg(x.v) : -x.v, txt: x.txt === undefined ? undefined : '-' + x.txt, dec: x.dec, line: t.line } }; }
    if (t.t === 'op' && (t.v === '{' || t.v === '[')) return this.parsePat(true);
    if (t.t === 'op' && IMPLICIT_OPS.has(t.v)) { const s = this.noArrow; this.noArrow = true; try { return { k: 'cond', anon: true, expr: this.parseBinaryFrom({ type: 'Ident', name: '$subject', line: t.line }, 0) }; } finally { this.noArrow = s; } }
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
    } else while (!this.isOp('=') && !this.isOp('{') && !this.isKw('when')) params.push(this.headParam(false));
    if (this.isKw('when')) {   /* условие над всеми параметрами */
      const w = this.next();
      if (!params.length) this.fail('"when" in a function header needs at least one parameter');
      if (this.hdefs) this.fail('"when" in a function header cannot be combined with default values');
      const s = this.noArrow; this.noArrow = true;
      try { params[params.length - 1] = { k: 'guard', pat: params[params.length - 1], expr: this.tightly(() => this.parseBinary(0)), line: w.line }; } finally { this.noArrow = s; }
    }
    return this.headTail(t.v, t.line, params, mode);
  }
  /* crange(b) -> range(1, b + 1), crange(a, b) -> range(a, b + 1); если программа сама объявляет crange — вызовы не трогаем */
  crangeSugar(c) {
    if (this.crUser === undefined) this.crUser = this.toks.some((t, i) => t.t === 'id' && t.v === 'crange' && (i === 0 || this.toks[i - 1].t === 'nl'));
    if (this.crUser) return c;
    const line = c.line, hi = c.args[c.args.length - 1];
    const lo = c.args.length === 2 ? c.args[0] : { type: 'Num', v: 1n, line };
    return { type: 'Call', callee: { type: 'Ident', name: 'range', line }, args: [lo, { type: 'Bin', op: '+', left: hi, right: { type: 'Num', v: 1n, line }, line }], line, col: c.col };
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
  tryWrap(before, body, isBlock) {
    if ((this.ntry || 0) === before) return { body, isBlock };
    return { body: { type: 'TryScope', arg: isBlock ? { type: 'Block', body, line: 0 } : body, line: 0 }, isBlock: false };
  }
  headTail(name, line, params, mode) {
    const tryb = this.ntry || 0;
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
      try { body = this.withArrows(() => (this.cmdAhead() ? this.parseCommand() : this.parseExpr())); } finally { this.slots.pop(); }
      if (col.length === 1 && col[0] === '_1') {   /* f <0 = _ : дырка — значение аргумента с условием */
        const an = params.filter(p => p.k === 'cond' && p.anon);
        if (an.length === 1) { an[0].name = '_1'; col.length = 0; }
      }
      if (col.length) body = this.mkLambda(col, body, false, body.line);
      isBlock = false;
    }
    ({ body, isBlock } = this.tryWrap(tryb, body, isBlock));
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
  /* `f @ a`: если f - функция, а у оператора @ есть префиксная форма, это f(@a), а не a @ b (для переменных - по-прежнему два операнда) */
  lineStart(i) { return i === 0 || this.toks[i - 1].t === 'nl'; }
  prefixDeclared(sym) {
    const sv = this.pos; let r = false;
    for (let i = 0; i < this.toks.length && !r; i++) { const t = this.toks[i]; if (this.lineStart(i) && t.t === 'cop' && !t.comp && t.v === sym) { this.pos = i; r = this.opDeclMode() === 2; } }
    this.pos = sv; return r;
  }
  /* объявлен ли в файле свой двуместный `a @ b = ...` */
  binDeclared(sym) {
    const sv = this.pos; let r = false;
    for (let i = 0; i < this.toks.length && !r; i++) { if (!this.lineStart(i)) continue; this.pos = i; if (this.opDeclMode() === 1) r = this.peek(this.headParamEnd(0)).v === sym; }
    this.pos = sv; return r;
  }
  isFnName(name) {
    if (name === 'put' || name === 'putln') return true;
    const sv = this.pos; let fn = false, isVar = false;
    for (let i = 0; i < this.toks.length && !fn; i++) {
      const t = this.toks[i]; if (!this.lineStart(i) || t.t !== 'id' || t.v !== name) continue;
      this.pos = i; const n = this.toks[i + 1];
      if (!this.opDeclMode() && this.headMode()) fn = true;
      else if (n && n.t === 'op' && (n.v === '=' || n.v === ':=')) {
        let arrow = false; for (let k = i + 2; k < this.toks.length && this.toks[k].t !== 'nl' && this.toks[k].t !== 'eof'; k++) if (this.toks[k].v === '->') arrow = true;
        if (arrow) fn = true; else isVar = true;
      }
    }
    this.pos = sv;
    if (fn || isVar) return fn;
    return !!(this.isBuiltin && this.isBuiltin(name));
  }
  fnPrefixAt(k) {
    const nm = this.peek(k - 1), c = this.peek(k), x = this.peek(k + 1);
    if (nm.t !== 'id' || c.t !== 'cop' || c.comp || !c.sp || x.t === 'nl' || x.t === 'eof') return false;
    if (x.t === 'op' && (x.v === ')' || x.v === ']' || x.v === '}' || x.v === ',')) return false;
    return this.prefixDeclared(c.v) && this.isFnName(nm.v);
  }
  /* вызов без скобок: `putln a, b`, цепочка `putln max a, b` = putln(max(a, b)) */
  /* put (a).b — скобки после пробела, за которыми выражение продолжается, это аргумент, а не вызов */
  parenArg(k) {
    const open = this.pos + k, c = this.findClose(open);
    if (c < 0 || c + 1 >= this.toks.length) return false;
    for (let i = open + 1, d = 0; i < c; i++) { const y = this.toks[i]; if (y.t !== 'op') continue; if ('([{'.includes(y.v)) d++; else if (')]}'.includes(y.v)) d--; else if (!d && y.v === ',') return false; }
    const a = this.toks[c + 1];
    if (a.t === 'kw') return a.v === 'and' || a.v === 'or' || a.v === 'in';
    if (a.t === 'id') return a.v === 'has';
    if (a.t !== 'op') return false;
    if (['.', '?.', '+', '-', '*', '/', '%', '**', '==', '!=', '<', '>', '<=', '>=', '??', '&', '|', '^', '<<', '>>'].includes(a.v)) return true;
    return a.v === '[' && !a.sp;
  }
  /* «значение аргумент» без скобок: на той же строке через пробел начинается следующий операнд */
  /* аргумент обычного вызова (со скобками или без): _ внутри него делает функцию из этого аргумента */
  parseArg(t) {
    if (this.slots.some(c => c.kind === 'm' || c.kind === 'd')) return this.parseExpr();
    const col = []; col.kind = 'p'; this.slots.push(col); let x;
    try { x = this.parseExpr(); } finally { this.slots.pop(); }
    if (col.length) {
      if (x.type === 'Ident' && /^_\d+$/.test(x.name)) {
        const up = this.slots[this.slots.length - 1];
        if (!up) this.fail(x.name === '_1' ? '_ is only valid inside a call argument, a :: body or the right side of x = ...' : x.name + ' has no enclosing function', t);
        for (const nm of col) if (!up.includes(nm)) up.push(nm);
      } else x = this.mkLambda(col, x, false, x.line);
    }
    return x;
  }
  bareMethodArg() {
    const col = []; col.kind = 'm'; this.slots.push(col); let x;
    try { x = this.parseExpr(); } finally { this.slots.pop(); }
    return col.length ? this.mkLambda(col, x, false, x.line) : x;
  }
  bareArgAhead() {
    const x = this.peek();
    if (!x.sp) return false;
    if (x.t === 'op') return x.v === '#';
    if (x.t === 'kw' && x.v === 'not') return false;
    return this.cmdOperandStart(0);
  }
  cmdOperandStart(k) {
    const x = this.peek(k);
    if (x.t === 'cop') return k >= 1 && this.fnPrefixAt(k);
    if (x.t === 'num' || x.t === 'str' || x.t === 'istr') return true;
    if (x.t === 'id') return x.v !== 'has';
    if (x.t === 'kw') return x.v === 'true' || x.v === 'false' || x.v === 'none' || x.v === 'not' || x.v === 'await';
    if (x.t === 'op') return x.v === '#' || (x.v === '[' && !!x.sp) || (x.v === '(' && !!x.sp && this.parenArg(k));
    return false;
  }
  cmdAhead() {
    const t = this.peek();
    if (t.t !== 'id' || (t.v === 'type' && (this.peek(1).v === '[' || (this.peek(1).t === 'id' && this.peek(2).v === '{'))) || t.v === 'test' || /^_\d*$/.test(t.v)) return false;
    if (!this.cmdOperandStart(1)) return false;
    const bind = (t.v === 'put' || t.v === 'putln') && this.peek(1).t === 'id' && this.peek(2).v === '=';   /* putln n=…: аргумент с присваиванием */
    let depth = 0;
    for (let k = 0; ; k++) {
      const x = this.peek(k);
      if (x.t === 'nl' || x.t === 'eof') break;
      if (x.t === 'op') {
        if ('([{'.includes(x.v)) depth++;
        else if (')]}'.includes(x.v)) { if (depth === 0) break; depth--; }
        else if (depth === 0 && ((ASSIGN_OPS.has(x.v) && !(bind && x.v === '=')) || x.v === '->' || x.v === '::' || x.v === ':')) return false;
      } else if (x.t === 'cop' && x.comp && depth === 0) return false;
      else if (depth === 0 && x.t === 'kw' && (x.v === 'is' || x.v === 'match' || x.v === 'when' || x.v === 'as')) return false;
      else if (depth === 0 && x.t === 'kw' && x.v === 'else') break;
    }
    return true;
  }
  parseCommand() {
    const w = [];
    for (;;) {
      w.push(this.next());
      const nx = this.peek();
      if (w.length < 64 && nx.t === 'id' && nx.v !== 'has' && !/^_\d*$/.test(nx.v) && this.cmdOperandStart(1)) continue;
      break;
    }
    const args = [];
    for (;;) {
      if (args.length >= 8) this.fail('too many arguments in a call without parentheses (use parentheses)');
      args.push(this.parseArg(this.peek()));
      if (this.isOp(',')) { this.next(); this.skipNl(); continue; }
      break;
    }
    let cur = null;
    for (let i = w.length - 1; i >= 0; i--) cur = { type: 'Call', callee: { type: 'Ident', name: w[i].v, line: w[i].line }, args: cur ? [cur] : args, line: w[i].line };
    return cur;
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
    const e = this.cmdAhead() ? this.parseCommand() : this.parseExpr();
    if (e.bare && e.callee.type === 'Member') while (this.isOp(',')) { this.next(); this.skipNl(); e.args.push(this.parseExpr()); }   /* xs.ins 0, 5 */
    return { type: 'ExprStmt', expr: e, line: t.line };
  }

  /* --- выражения --- */
  /* имя(параметры) = тело — именованная функция в выражении: определяет имя и возвращает функцию */
  fnExprAhead() {
    const t = this.peek(), o = this.peek(1);
    if (t.t !== 'id' || !(o && o.t === 'op' && o.v === '(')) return false;
    const c = this.findClose(this.pos + 1);
    if (c < 0) return false;
    const a = this.toks[c + 1];
    return !!a && a.t === 'op' && a.v === '=';
  }
  parseFnExpr() {
    const nm = this.next(); this.next();
    const params = this.parseParamList(')');
    this.expectOp('='); this.skipNl();
    const tryb = this.ntry || 0;
    let body, isBlock = false;
    if (this.isOp('{')) { body = this.parseBlock(); isBlock = true; }
    else body = this.withArrows(() => (this.cmdAhead() ? this.parseCommand() : this.parseExpr()));
    ({ body, isBlock } = this.tryWrap(tryb, body, isBlock));
    return { type: 'Assign', target: { type: 'Ident', name: nm.v, line: nm.line }, op: '=', value: { type: 'Lambda', params, body, isBlock, line: nm.line }, line: nm.line };
  }
  parseExpr() {
    const line = this.peek().line;
    if (this.fnExprAhead()) return this.parseFnExpr();
    let left = this.parseUnary();
    const ak = this.nlCount(), at = this.peek(ak);
    if (((at.t === 'op' && ASSIGN_OPS.has(at.v)) || (at.t === 'cop' && at.comp)) && (left.type === 'Ident' || left.type === 'Member' || left.type === 'Index')) {
      this.pos += ak; const optok = this.next(), op = optok.v; this.skipNl();
      if (op === '~=') {   /* x ~= f  =  x := f(x); цель вычисляется дважды, поэтому вызовы в ней запрещены */
        const col = []; col.kind = 'd'; this.slots.push(col); let fv;
        try { fv = this.parseExpr(); } finally { this.slots.pop(); }
        if (col.length) fv = this.mkLambda(col, fv, false, fv.line);
        const hasCall = x => !!x && (x.type === 'Call' || ((x.type === 'Member' || x.type === 'Index') && (hasCall(x.obj) || (x.type === 'Index' && hasCall(x.index)))));
        if (hasCall(left)) throw syntaxErr('the target of ~= must not contain calls (it is evaluated twice)', line);
        return { type: 'Assign', target: left, op: ':=', value: { type: 'Call', callee: fv, args: [left], line }, line };
      }
      let value;
      if (left.type === 'Ident' && (op === '=' || op === ':=')) { /* x = _ + 1: дырки в правой части делают функцию */
        const col = []; col.kind = "d"; this.slots.push(col);
        try { value = this.cmdAhead() ? this.parseCommand() : this.parseExpr(); } finally { this.slots.pop(); }   /* y = f x */
        const up = this.slots[this.slots.length - 1];
        if (col.length && up && value.type === 'Ident' && /^_\d+$/.test(value.name)) { for (const nm of col) if (!up.includes(nm)) up.push(nm); } // k = _ : называет параметр охватывающей функции
        else if (col.length) value = this.mkLambda(col, value, false, value.line);
      } else value = this.parseExpr();
      if (optok.t === 'cop' && this.copName(optok, false) === '++' && !this.binDeclared('++'))   /* xs ++= ys дописывает на месте */
        return { type: 'Call', callee: { type: 'Member', obj: left, name: '_ext', line }, args: [value], line };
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
      else if (t.t === 'id' && t.v === 'has' && k === 0) op = 'has';   /* xs has x: после операнда */
      if (op === null) break;
      if (op === 'in') throw syntaxErr('there is no `in`: write `xs has x` (the collection comes first; the opposite is `not xs has x`)', this.peek(k).line);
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
    if (t.t === 'op' && t.v === '#') { this.next(); this.skipNl(); return this.mkOpCall('#', t.line, this.parsePostfix(this.parsePrimary()), null); }   /* #x — длина всей цепочки справа */
    if (t.t === 'kw' && t.v === 'await') { this.next(); return { type: 'Await', arg: !this.tight && this.cmdAhead() ? this.parseCommand() : this.tightly(() => this.parseUnary()), line: t.line }; }
    if (t.t === 'kw' && t.v === 'not') { this.next(); this.skipNl(); return { type: 'Un', op: 'not', arg: this.parseBinary(4), line: t.line, col: t.col }; }
    return this.parsePostfix(this.parsePrimary());
  }
  parsePostfix(e, noRange, noForeach) {
    for (;;) {
      const t = this.peek();
      if (this.tight && e.type === 'Ident' && !/^_\d*$/.test(e.name) && this.bareArgAhead()) { e = { type: 'Call', callee: e, args: [this.parseBinary(5)], line: e.line, col: e.col, bare: true }; continue; }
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
              } else a.push(this.parseArg(t));
              this.skipNl();
              if (this.isOp(',')) { this.next(); this.skipNl(); } else if (!this.isOp(')')) this.fail('expected "," or ")", got ' + this.desc(this.peek()));
            }
            return a;
          });
          this.expectOp(')');
          { const cc = (e.col != null && e.col >= 0 && e.line === t.line) ? e.col : t.col;
            e = names.length ? { type: 'NCall', callee: e, args, names: Array.from(names, x => x || null), line: t.line, col: cc } : { type: 'Call', callee: e, args, line: t.line, col: cc };
            if (!names.length && e.callee.type === 'Ident' && e.callee.name === 'crange' && (args.length === 1 || args.length === 2) && !args.some(x => x && x.type === 'Spread')) e = this.crangeSugar(e); }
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
            let a = null, slice = false, b = null, step = null;
            if (!this.isOp('..') && !this.isOp('...')) a = this.parseExpr();
            if (this.isOp('...')) { this.next(); slice = true; step = this.parseExpr(); }   // xs[a...шаг]: конец опущен
            else if (this.isOp('..')) {
              this.next(); slice = true;
              if (!this.isOp(']') && !this.isOp('..') && this.peek().t !== 'nl') b = this.parseExpr();
              if (this.isOp('..')) { this.next(); step = this.parseExpr(); }   // xs[a..b..шаг]
            }
            this.skipNl();
            return { a, slice, b, step };
          });
          this.expectOp(']');
          e = r.slice ? { type: 'Slice', obj: e, start: r.a, end: r.b, step: r.step, line: t.line, col: t.col } : { type: 'Index', obj: e, index: r.a, line: t.line, col: t.col };
          continue;
        }
        if (t.v === '?') {
          this.next(); this.ntry = (this.ntry || 0) + 1; e = { type: 'Try', arg: e, line: t.line, col: t.col }; continue;
        }
        if (t.v === '.') {
          this.next(); this.skipNl(); const name = (this.peek().t === 'kw' && this.peek().v === 'or') ? this.next().v : this.expectId();
          e = { type: 'Member', obj: e, name, line: t.line, col: t.col };
          if (this.bareArgAhead()) e = { type: 'Call', callee: e, args: [this.bareMethodArg()], line: t.line, col: t.col, bare: true };
          continue;
        }
        if (t.v === '?.') {
          this.next(); this.skipNl(); const name = (this.peek().t === 'kw' && this.peek().v === 'or') ? this.next().v : this.expectId();
          e = { type: 'Member', obj: e, name, opt: true, line: t.line, col: t.col };
          if (this.bareArgAhead()) e = { type: 'Call', callee: e, args: [this.bareMethodArg()], line: t.line, col: t.col, bare: true };
          continue;
        }
        if (t.v === '::' && !noForeach) {
          this.next(); this.skipNl();
          let par = false, names = null, pairs = false;
          this.arm = (this.arm || 0) + 1;   /* return в теле :: выходит из функции, как и из ветки is */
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
          } else if (this.isKw('return')) {   /* xs:: return _ */
            const col = []; col.kind = 'm'; this.slots.push(col); let st;
            try { st = this.parseStatement(); } finally { this.slots.pop(); }
            fn = this.mkLambda(col, [st], true, t.line);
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
          this.arm--;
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
        if (this.bareArgAhead()) return { type: 'Call', callee: nd, args: [this.parseExpr()], line: t.line };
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
            if (k.t === 'id' && this.isOp('(')) {
              this.next();
              const params = this.parseParamList(')');
              this.expectOp(':'); this.skipNl();
              const tryb = this.ntry || 0;
              let body, isBlock = false;
              if (this.isOp('{')) { body = this.parseBlock(); isBlock = true; }
              else body = this.withArrows(() => this.parseExpr());
              ({ body, isBlock } = this.tryWrap(tryb, body, isBlock));
              value = { type: 'Lambda', params, body, isBlock, line: k.line };
            }
            else if (this.isOp(':')) { this.next(); this.skipNl(); value = this.parseExpr(); }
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
  lambdaCmdAhead() {
    const a = this.peek(0), b = this.peek(1);
    if (a.t !== 'id' || !(['id', 'int', 'num', 'flt', 'str', 'istr'].includes(b.t) || (b.t === 'kw' && ['true', 'false', 'none'].includes(b.v)))) return false;
    if (b.t === 'id' && b.v === 'has') return false;
    if (!this.cmdAhead()) return false;
    let depth = 0, comma = false;
    for (let k = 0; ; k++) {
      const x = this.peek(k);
      if (x.t === 'nl' || x.t === 'eof') return true;
      if (x.t !== 'op') continue;
      if (x.v === '(' || x.v === '[' || x.v === '{') depth++;
      else if (x.v === ')' || x.v === ']' || x.v === '}') { if (depth === 0) return !comma || x.v === '}'; depth--; }
      else if (depth === 0 && x.v === ',') comma = true;
    }
  }
  parseLambdaHere() {
    const t = this.peek();
    const params = this.parseLambdaHead();
    const tryb = this.ntry || 0;
    let body, isBlock = false;
    if (this.isOp('{')) { body = this.parseBlock(); isBlock = true; }
    else body = this.withArrows(() => (this.lambdaCmdAhead() ? this.parseCommand() : this.parseExpr()));
    ({ body, isBlock } = this.tryWrap(tryb, body, isBlock));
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
        try { cond = this.tightly(() => this.parseBinary(0)); } finally { this.noArrow = s; }
      } else hasElse = true;
      this.skipNl();
      if (!this.isOp('->')) this.fail(cond ? 'expected "->" after is condition, got ' + this.desc(this.peek()) : 'expected "->" after else, got ' + this.desc(this.peek()) + ' (write: else -> value)');
      this.next(); this.skipNl();
      const arm = { cond, line: t.line };
      this.arm = (this.arm || 0) + 1;
      try {
        if (this.isOp('{')) { arm.body = this.parseBlock(); arm.block = true; }
        else arm.body = this.withArrows(() => (this.cmdAhead() ? this.parseCommand() : this.parseExpr()));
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
    if (!this.isOp('{')) {
      const pk = this.peek();
      if (pk && pk.t === 'kw' && (pk.v === 'is' || pk.v === 'else')) this.fail('match: the branches (is / else) must be indented deeper than the line with `match`');
      this.fail('match: expected indented branches (is ... / else ...), got ' + this.desc(pk));
    }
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
          else if (this.typedArmAhead()) { this.next(); const at = this.peek(); arm = { kind: 'pat', pat: { k: 'typed', type: c.v, pat: this.typedFields(c.v, this.parsePat(true), at) } }; }
          else if (c.t === 'op' && IMPLICIT_OPS.has(c.v)) arm = { kind: 'cond', expr: this.parseBinaryFrom({ type: 'Ident', name: '$subject', line: c.line }, 0) };
          else arm = { kind: 'cond', expr: this.parseBinary(0) };
        } finally { this.noArrow = s; }
      } else this.fail('match: expected "is ..." or "else", got ' + this.desc(t));
      arm.line = t.line;
      if (arm.kind !== 'else' && this.isKw('when')) { this.next(); const s2 = this.noArrow; this.noArrow = true; try { arm.guard = this.tightly(() => this.parseBinary(0)); } finally { this.noArrow = s2; } }
      this.skipNl(); this.expectOp('->'); this.skipNl();
      this.arm = (this.arm || 0) + 1;
      try {
        if (this.isOp('{')) { arm.body = this.parseBlock(); arm.block = true; }
        else if (this.isKw('return')) { arm.body = [this.parseStatement()]; arm.block = true; } /* is … -> return x в одну строку */
        else arm.body = this.cmdAhead() ? this.parseCommand() : this.parseExpr();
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
/* ===== Prism v2: перевод нового синтаксиса (отступы, [k: v]) в токены ядра ===== */
const SYNTAX_DEFAULT = (typeof process !== 'undefined' && process.env && process.env.PRISM_SYNTAX) || 'v2';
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
        else if (d === 0 && x.v === ':' && !x.adj) { const nx = out[k + 1]; if ((k + 1 === j || (nx.t === 'op' && nx.v === ',') || nx.t === 'nl') && !(out[k - 1].t === 'op' && CLOSE.includes(out[k - 1].v))) x.del = true; }
      }
    }
  }
  return out.filter(t => !t.del);
}

/* f(<2), a.find(*2), a sel .upper(): аргумент начинается с оператора (или .имя) — слева подразумевается `_` */
const HOLE_BIN = new Set(['<', '<=', '>', '>=', '==', '!=', '*', '/', '%', '**', '&', '|', '^', '<<', '>>', '??', 'and', 'or', 'in']);
function holePass(src) {
  const out = [];
  for (let k = 0; k < src.length; k++) {
    const x = src[k], pv = out[out.length - 1];
    if (pv && pv.t === 'op' && (pv.v === '(' || pv.v === ',') && k + 1 < src.length &&
        (((x.t === 'op' || x.t === 'kw') && HOLE_BIN.has(x.v)) || (x.t === 'op' && x.v === '.' && src[k + 1].t === 'id'))) out.push(Object.assign({}, x, { t: 'id', v: '_' }));
    out.push(x);
  }
  return out;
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
    while (stack.length && I < stack[stack.length - 1].body) { const sc = stack.pop(); out.push(mk('op', '}', ln, { gen: true })); if (sc.close) out.push(mk('op', ')', ln, { gen: true })); out.push(nl(ln)); }
    for (let k = 0; k < L.length; k++) { // xs::[par] a[,b] -> тело (в одну строку)
      if (!(L[k].t === 'op' && L[k].v === '::')) continue;
      let e = k + 1;
      while (e < L.length && (L[e].t === 'id' || (L[e].t === 'op' && L[e].v === ','))) e++;
      if (e > k + 1 && e < L.length && L[e].t === 'op' && L[e].v === '->' && (e - k > 2 || L[k + 1].v === 'par' || L[e - 1].t === 'id' && e - 1 > k + 1)) {
        L.splice(e, 1, mk('op', '{', ln, { gen: true })); L.push(mk('op', '}', ln, { gen: true })); break;
      }
    }
    let tclose = false;   /* test "имя": тело → __test("имя", () -> тело) */
    if (L.length >= 3 && L[0].t === 'id' && L[0].v === 'test' && L[1].t === 'str' && L[2].t === 'op' && L[2].v === ':' && (L.length > 3 || (lines[li + 1] && lines[li + 1][0].col > I))) {
      const M = [mk('id', '__test', ln), mk('op', '(', ln), L[1], mk('op', ',', ln), mk('op', '(', ln), mk('op', ')', ln), mk('op', '->', ln), ...L.slice(3)];
      if (L.length > 3) M.push(mk('op', ')', ln)); else tclose = true;
      L.length = 0; L.push(...M);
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
    if (open) { out.push(mk('op', '{', last.line, { gen: true })); stack.push({ body: next[0].col, close: tclose }); }
    out.push(nl(last.line));
  }
  const ln = out.length ? out[out.length - 1].line : 1;
  while (stack.length) { const sc = stack.pop(); out.push(mk('op', '}', ln, { gen: true })); if (sc.close) out.push(mk('op', ')', ln, { gen: true })); out.push(nl(ln)); }
  out.push({ t: 'eof', line: ln });
  return out;
}

/* 4. многострочная лямбда внутри скобок: f(x ->⏎    тело⏎) — тело идёт до сдвига влево или до закрывающей скобки */
// `.map([0])`, `.keep([0] > 2)`, `.map(#)`: ведущий `[` или одинокий `#` в методе, ждущем функцию, относится к элементу
const FN_METHODS = new Set(['map', 'keep', 'fmap', 'sort', 'by', 'group', 'uniq', 'min', 'max', 'min_by', 'max_by', 'all', 'any', 'takew', 'dropw', 'freq', 'until', 'index_by', 'mapv', 'keepv']);
function indexHolePass(toks) {
  const op = (t, v) => t && t.t === 'op' && t.v === v;
  for (let i = 0; i + 3 < toks.length; i++) {
    if (!(op(toks[i], '.') || op(toks[i], '?.')) || toks[i + 1].t !== 'id' || !op(toks[i + 2], '(')) continue;
    let a = i + 3; while (toks[a] && toks[a].t === 'nl') a++;
    const br = op(toks[a], '['), hash = op(toks[a], '#') && (op(toks[a + 1], ')') || op(toks[a + 1], ','));
    if (!br && !hash) continue;
    if (br) {
      if (!FN_METHODS.has(toks[i + 1].v)) continue;
      let d = 0, comma = false, hole = false, empty = false;
      for (let k = a; k < toks.length && toks[k].t !== 'eof'; k++) {
        const t = toks[k];
        if (op(t, '(') || op(t, '[') || op(t, '{')) d++;
        else if (op(t, ')') || op(t, ']') || op(t, '}')) { if (!d) break; d--; if (!d && k === a + 1) empty = true; }
        else if (op(t, ',')) { if (!d) break; if (d === 1) comma = true; }
        if (t.t === 'id' && /^_\d*$/.test(t.v)) hole = true;
      }
      if (comma || hole || empty) continue;
    }
    const u = Object.assign({}, toks[a], { t: 'id', v: '_' });
    if (br) { u.adj = true; toks[a].sp = false; toks[a].adj = true; toks.splice(a, 0, u); }
    else { u.sp = false; toks.splice(a + 1, 0, u); }
  }
  return toks;
}
function lambdaBlockPass(src) {
  const a = src.slice();
  let depth = 0;
  for (let i = 0; i < a.length; i++) {
    const t = a[i];
    if (t.t === 'op') { if (OPEN.includes(t.v)) depth++; else if (CLOSE.includes(t.v)) depth--; }
    const isMatch = t.t === 'kw' && t.v === 'match';   /* (x match⏎    is …⏎) */
    if (!(depth > 0 && (t.t === 'op' || isMatch) && a[i + 1] && a[i + 1].t === 'nl')) continue;
    if (!isMatch && t.v !== '->') {   /* имя(параметры) =⏎ — именованная функция в выражении */
      if (!((t.v === '=' || t.v === ':') && i >= 3 && a[i - 1].t === 'op' && a[i - 1].v === ')')) continue;
      let dd = 0, k0 = i - 1;
      for (; k0 >= 0; k0--) { const x = a[k0]; if (x.t === 'op') { if (CLOSE.includes(x.v)) dd++; else if (OPEN.includes(x.v)) { dd--; if (dd === 0) break; } } }
      if (k0 < 1 || a[k0 - 1].t !== 'id') continue;
    }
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

/* Соседние строки, в каждой из которых только строковый литерал, на одном отступе склеиваются через \n (только на уровне операторов) */
function strJoinPass(toks) {
  const out = []; let depth = 0, i = 0;
  const isS = t => !!t && (t.t === 'str' || t.t === 'istr');
  while (i < toks.length) {
    const t = toks[i];
    if (t.t === 'op') { if (OPEN.includes(t.v)) depth++; else if (CLOSE.includes(t.v)) depth--; }
    if (depth === 0 && isS(t) && (i === 0 || toks[i - 1].t === 'nl') && toks[i + 1] && toks[i + 1].t === 'nl') {
      let j = i, last = t.line, cnt = 1, anyI = t.t === 'istr';
      while (isS(toks[j + 2]) && toks[j + 2].col === t.col && toks[j + 2].line === last + 1 && toks[j + 3] && toks[j + 3].t === 'nl') { j += 2; last = toks[j].line; cnt++; if (toks[j].t === 'istr') anyI = true; }
      if (cnt > 1) {
        const parts = [];
        for (let k = i; k <= j; k += 2) parts.push(anyI && toks[k].t === 'str' ? toks[k].v.replace(/[{}]/g, m => '\\' + m) : toks[k].v);
        out.push(Object.assign({}, t, { t: anyI ? 'istr' : 'str', v: parts.join('\n') }));
        i = j + 1; continue;
      }
    }
    out.push(t); i++;
  }
  return out;
}

function toV1(toks, opts) {
  let t = indexHolePass(holePass(bracketPass(strJoinPass(toks))));
  if (!opts || opts.layout !== false) t = layoutPass(lambdaBlockPass(t));
  return t;
}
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
/* Регулярные выражения: собственный движок (разбор -> байт-код -> поиск с откатом, лимит шагов).
   Тот же алгоритм и те же ограничения, что в C-ядре (c/src/parts/a5_regex.c). Работает с массивом кодовых точек. */
const Rx = (() => {
  const O = { CHAR: 0, ANY: 1, ANYNL: 2, CLASS: 3, SPLIT: 4, JMP: 5, SAVE: 6, BOL: 7, EOL: 8, WB: 9, NWB: 10, MARK: 11, PROG: 12, MATCH: 13 };
  const N = { EMPTY: 0, CHAR: 1, ANY: 2, CLASS: 3, CAT: 4, ALT: 5, REP: 6, GROUP: 7, BOL: 8, EOL: 9, WB: 10, NWB: 11 };
  const MAXCODE = 200000, MAXREP = 1000, STEPS = 40000000, MAXSTACK = 8000000;
  class RxError extends Error {}
  class RxLimit extends Error {}
  const lower = c => { const t = String.fromCodePoint(c).toLowerCase(); const a = Array.from(t); return a.length === 1 ? a[0].codePointAt(0) : c; };
  const upper = c => { const t = String.fromCodePoint(c).toUpperCase(); const a = Array.from(t); return a.length === 1 ? a[0].codePointAt(0) : c; };
  const cased = c => { const ch = String.fromCodePoint(c); return ch.toLowerCase() !== ch || ch.toUpperCase() !== ch; };
  const isword = c => {
    if (c < 0x80) return (c >= 48 && c <= 57) || (c >= 97 && c <= 122) || (c >= 65 && c <= 90) || c === 95;
    return cased(c) || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3040 && c <= 0x30FF) || (c >= 0xAC00 && c <= 0xD7A3);
  };
  const isspace = c => c === 32 || (c >= 9 && c <= 13);
  const itemMatch = (it, c) => {
    let r;
    switch (it.kind) {
      case 0: r = c >= it.lo && c <= it.hi; break;
      case 1: r = c >= 48 && c <= 57; break;
      case 2: r = isword(c); break;
      default: r = isspace(c); break;
    }
    return it.neg ? !r : r;
  };
  const classMatch = (cl, c) => {
    let r = false;
    for (let i = 0; i < cl.it.length && !r; i++) r = itemMatch(cl.it[i], c);
    if (!r && cl.icase) {
      const lo = lower(c), up = upper(c);
      for (let i = 0; i < cl.it.length && !r; i++) r = (lo !== c && itemMatch(cl.it[i], lo)) || (up !== c && itemMatch(cl.it[i], up));
    }
    return cl.neg ? !r : r;
  };
  const isAlnum = c => (c >= 48 && c <= 57) || (c >= 65 && c <= 90) || (c >= 97 && c <= 122);

  function compile(pattern) {
    const p = Array.from(pattern).map(ch => ch.codePointAt(0)), n = p.length;
    const rx = { code: [], cls: [], ngroups: 0, nslots: 0, names: [null], icase: false, multi: false, dotall: false };
    const P = { i: 0, nd: [], ngroups: 0 };
    const fail = msg => { throw new RxError(msg + ' (position ' + P.i + ')'); };
    const node = (t, c, a, b) => { P.nd.push({ t, c, a, b, min: 0, max: 0, lazy: 0, grp: 0 }); return P.nd.length - 1; };
    const peek = () => (P.i < n ? p[P.i] : -1);
    const hex = digits => {
      let v = 0;
      for (let k = 0; k < digits; k++) {
        const c = peek();
        const d = c >= 48 && c <= 57 ? c - 48 : c >= 97 && c <= 102 ? c - 87 : c >= 65 && c <= 70 ? c - 55 : -1;
        if (d < 0) fail('bad hex escape');
        v = v * 16 + d; P.i++;
      }
      return v;
    };
    const escape = inclass => {
      if (P.i >= n) fail('pattern ends with \\');
      const c = p[P.i++];
      switch (c) {
        case 100: return -1; case 68: return -2; case 119: return -3; case 87: return -4; case 115: return -5; case 83: return -6;
        case 98: return inclass ? 8 : -10;
        case 66: if (inclass) fail('\\B is not allowed inside [...]'); return -11;
        case 110: return 10; case 116: return 9; case 114: return 13; case 102: return 12; case 118: return 11; case 48: return 0;
        case 120: return hex(2);
        case 117:
          if (peek() === 123) {
            P.i++; let v = 0, cnt = 0;
            for (;;) {
              const d = peek();
              if (d === 125) { P.i++; break; }
              const h = d >= 48 && d <= 57 ? d - 48 : d >= 97 && d <= 102 ? d - 87 : d >= 65 && d <= 70 ? d - 55 : -1;
              if (h < 0 || ++cnt > 6) fail('bad \\u{...} escape');
              v = v * 16 + h; P.i++;
            }
            return v;
          }
          return hex(4);
      }
      if (c >= 49 && c <= 57) fail('backreferences are not supported');
      if ((c >= 97 && c <= 122) || (c >= 65 && c <= 90)) fail('unknown escape');
      return c;
    };
    const addItem = (cl, lo, hi, kind, neg) => cl.it.push({ lo, hi, kind, neg });
    const klass = () => {
      const cl = { neg: false, icase: rx.icase, it: [] };
      if (peek() === 94) { cl.neg = true; P.i++; }
      let first = true;
      for (;;) {
        if (P.i >= n) fail('unterminated [...]');
        const ch = peek();
        if (ch === 93 && !first) { P.i++; break; }
        first = false;
        let lo;
        if (ch === 92) {
          P.i++; lo = escape(true);
          if (lo <= -1 && lo >= -6) { const k = -lo - 1; addItem(cl, 0, 0, (k >> 1) + 1, k % 2); continue; }
        } else lo = p[P.i++];
        let hi = lo;
        if (peek() === 45 && P.i + 1 < n && p[P.i + 1] !== 93) {
          P.i++;
          if (peek() === 92) { P.i++; hi = escape(true); if (hi < 0) fail('bad range in [...]'); }
          else hi = p[P.i++];
          if (hi < lo) fail('range out of order in [...]');
        }
        addItem(cl, lo, hi, 0, 0);
      }
      rx.cls.push(cl);
      return node(N.CLASS, rx.cls.length - 1, -1, -1);
    };
    let alt;
    const atom = () => {
      let c = peek();
      if (c === 40) {
        P.i++;
        let grp = 0, name = null;
        if (peek() === 63) {
          P.i++;
          if (peek() === 58) P.i++;
          else if (peek() === 60) {
            P.i++;
            const st = P.i;
            while (P.i < n && p[P.i] !== 62) {
              if (!(isAlnum(p[P.i]) || p[P.i] === 95)) fail('bad group name');
              P.i++;
            }
            if (P.i >= n || P.i === st) fail('bad group name');
            name = String.fromCodePoint(...p.slice(st, P.i));
            P.i++;
            grp = ++P.ngroups;
          } else fail('unsupported group syntax (only (?:...) and (?<name>...) exist)');
        } else grp = ++P.ngroups;
        if (grp) {
          while (rx.names.length < grp) rx.names.push(null);
          rx.names[grp] = name; rx.ngroups = grp;
          if (name) for (let k = 1; k < grp; k++) if (rx.names[k] === name) fail('duplicate group name');
        }
        const inner = alt();
        if (peek() !== 41) fail('unmatched (');
        P.i++;
        if (!grp) return inner;
        const g = node(N.GROUP, 0, inner, -1); P.nd[g].grp = grp; return g;
      }
      if (c === 91) { P.i++; return klass(); }
      if (c === 46) { P.i++; return node(N.ANY, 0, -1, -1); }
      if (c === 94) { P.i++; return node(N.BOL, 0, -1, -1); }
      if (c === 36) { P.i++; return node(N.EOL, 0, -1, -1); }
      if (c === 41) fail('unmatched )');
      if (c === 42 || c === 43 || c === 63) fail('nothing to repeat');
      if (c === 123) { P.i++; return node(N.CHAR, 123, -1, -1); }
      if (c === 92) {
        P.i++;
        const e = escape(false);
        if (e === -10) return node(N.WB, 0, -1, -1);
        if (e === -11) return node(N.NWB, 0, -1, -1);
        if (e <= -1 && e >= -6) {
          const cl = { neg: false, icase: false, it: [] };
          const k = -e - 1; addItem(cl, 0, 0, (k >> 1) + 1, k % 2);
          rx.cls.push(cl);
          return node(N.CLASS, rx.cls.length - 1, -1, -1);
        }
        return node(N.CHAR, e, -1, -1);
      }
      c = p[P.i++];
      return node(N.CHAR, c, -1, -1);
    };
    const tryCount = () => {   // на '{': {n} {n,} {n,m}
      const save = P.i; let i = P.i + 1, v = 0, d = 0;
      while (i < n && p[i] >= 48 && p[i] <= 57) { v = v * 10 + (p[i] - 48); if (v > 100000) v = 100000; i++; d++; }
      if (!d) return null;
      let mn = v, mx = v;
      if (i < n && p[i] === 44) {
        i++; let w = 0, d2 = 0;
        while (i < n && p[i] >= 48 && p[i] <= 57) { w = w * 10 + (p[i] - 48); if (w > 100000) w = 100000; i++; d2++; }
        mx = d2 ? w : -1;
      }
      if (i >= n || p[i] !== 125) { P.i = save; return null; }
      P.i = i + 1;
      return [mn, mx];
    };
    const seq = () => {
      let head = -1;
      for (;;) {
        let c = peek();
        if (c < 0 || c === 124 || c === 41) break;
        let a = atom();
        for (;;) {
          c = peek();
          let mn, mx;
          if (c === 42) { mn = 0; mx = -1; P.i++; }
          else if (c === 43) { mn = 1; mx = -1; P.i++; }
          else if (c === 63) { mn = 0; mx = 1; P.i++; }
          else if (c === 123) {
            const r = tryCount();
            if (!r) break;
            [mn, mx] = r;
            if (mn > MAXREP || mx > MAXREP) fail('repeat count is too large (max 1000)');
            if (mx >= 0 && mx < mn) fail('bad repeat count: max is less than min');
          } else break;
          let lazy = 0;
          if (peek() === 63) { lazy = 1; P.i++; }
          else if (peek() === 43) fail('possessive quantifiers are not supported');
          const r = node(N.REP, 0, a, -1);
          P.nd[r].min = mn; P.nd[r].max = mx; P.nd[r].lazy = lazy; a = r;
          if (peek() === 42 || peek() === 43 || peek() === 63) fail('nothing to repeat');
        }
        head = head < 0 ? a : node(N.CAT, 0, head, a);
      }
      if (head < 0) head = node(N.EMPTY, 0, -1, -1);
      return head;
    };
    alt = () => {
      let left = seq();
      while (peek() === 124) { P.i++; const right = seq(); left = node(N.ALT, 0, left, right); }
      return left;
    };
    const nullable = k => {
      const x = P.nd[k];
      switch (x.t) {
        case N.CHAR: case N.ANY: case N.CLASS: return false;
        case N.CAT: return nullable(x.a) && nullable(x.b);
        case N.ALT: return nullable(x.a) || nullable(x.b);
        case N.REP: return x.min === 0 || nullable(x.a);
        case N.GROUP: return nullable(x.a);
        default: return true;
      }
    };
    const ins = (op, x, y) => {
      if (rx.code.length >= MAXCODE) throw new RxError('pattern is too large (position 0)');
      rx.code.push({ op, x, y });
      return rx.code.length - 1;
    };
    const emit = k => {
      const x = P.nd[k];
      switch (x.t) {
        case N.EMPTY: return;
        case N.CHAR: ins(O.CHAR, rx.icase ? lower(x.c) : x.c, rx.icase ? 1 : 0); return;
        case N.ANY: ins(rx.dotall ? O.ANYNL : O.ANY, 0, 0); return;
        case N.CLASS: ins(O.CLASS, x.c, 0); return;
        case N.BOL: ins(O.BOL, rx.multi ? 1 : 0, 0); return;
        case N.EOL: ins(O.EOL, rx.multi ? 1 : 0, 0); return;
        case N.WB: ins(O.WB, 0, 0); return;
        case N.NWB: ins(O.NWB, 0, 0); return;
        case N.CAT: emit(x.a); emit(x.b); return;
        case N.GROUP: ins(O.SAVE, 2 * x.grp, 0); emit(x.a); ins(O.SAVE, 2 * x.grp + 1, 0); return;
        case N.ALT: {
          const sp = ins(O.SPLIT, 0, 0);
          rx.code[sp].x = rx.code.length; emit(x.a);
          const jm = ins(O.JMP, 0, 0);
          rx.code[sp].y = rx.code.length; emit(x.b);
          rx.code[jm].x = rx.code.length; return;
        }
        case N.REP: {
          const a = x.a, mn = x.min, mx = x.max, lazy = x.lazy;
          for (let i = 0; i < mn; i++) emit(a);
          if (mx < 0) {
            const nul = nullable(a); let slot = -1;
            const sp = ins(O.SPLIT, 0, 0);
            const body = rx.code.length;
            if (nul) { slot = rx.nslots++; ins(O.MARK, slot, 0); }
            emit(a);
            if (nul) ins(O.PROG, slot, 0);
            ins(O.JMP, sp, 0);
            const end = rx.code.length;
            if (lazy) { rx.code[sp].x = end; rx.code[sp].y = body; } else { rx.code[sp].x = body; rx.code[sp].y = end; }
            return;
          }
          const nopt = mx - mn;
          if (nopt <= 0) return;
          const sps = [];
          for (let i = 0; i < nopt; i++) { const sp = ins(O.SPLIT, 0, 0); sps.push(sp); rx.code[sp].x = rx.code.length; emit(a); }
          const end = rx.code.length;
          for (const sp of sps) {
            if (lazy) { rx.code[sp].y = rx.code[sp].x; rx.code[sp].x = end; } else rx.code[sp].y = end;
          }
          return;
        }
      }
    };
    // флаги в начале: (?i) (?m) (?s)
    while (P.i + 3 < n && p[P.i] === 40 && p[P.i + 1] === 63) {
      let j = P.i + 2, ok = false, fi = false, fm = false, fs = false;
      while (j < n && (p[j] === 105 || p[j] === 109 || p[j] === 115)) { if (p[j] === 105) fi = true; else if (p[j] === 109) fm = true; else fs = true; j++; ok = true; }
      if (!ok || j >= n || p[j] !== 41) break;
      if (fi) rx.icase = true; if (fm) rx.multi = true; if (fs) rx.dotall = true;
      P.i = j + 1;
    }
    const root = alt();
    if (P.i < n) { if (p[P.i] === 41) fail('unmatched )'); else fail('unexpected character'); }
    rx.nslots = 2 * (rx.ngroups + 1);
    emit(root); ins(O.MATCH, 0, 0);
    return rx;
  }

  function run(rx, s, n, start, full, slots, st) {
    const stk = st.stk; let sp = 0, pc = 0, pos = start;
    const code = rx.code;
    for (;;) {
      if (--st.steps < 0) return -1;
      const I = code[pc];
      let ok = false;
      switch (I.op) {
        case O.CHAR: if (pos < n) { let c = s[pos]; if (I.y) c = lower(c); if (c === I.x) { pos++; pc++; continue; } } break;
        case O.ANY: if (pos < n && s[pos] !== 10) { pos++; pc++; continue; } break;
        case O.ANYNL: if (pos < n) { pos++; pc++; continue; } break;
        case O.CLASS: if (pos < n && classMatch(rx.cls[I.x], s[pos])) { pos++; pc++; continue; } break;
        case O.SPLIT:
          if (sp >= MAXSTACK) return -1;
          stk[sp * 3] = 0; stk[sp * 3 + 1] = I.y; stk[sp * 3 + 2] = pos; sp++;
          pc = I.x; continue;
        case O.JMP: pc = I.x; continue;
        case O.SAVE: case O.MARK:
          if (sp >= MAXSTACK) return -1;
          stk[sp * 3] = 1; stk[sp * 3 + 1] = I.x; stk[sp * 3 + 2] = slots[I.x]; sp++;
          slots[I.x] = pos; pc++; continue;
        case O.PROG: if (slots[I.x] !== pos) { pc++; continue; } break;
        case O.BOL: if (pos === 0 || (I.x && s[pos - 1] === 10)) { pc++; continue; } break;
        case O.EOL: if (pos === n || (I.x && s[pos] === 10)) { pc++; continue; } break;
        case O.WB: case O.NWB: {
          const before = pos > 0 && isword(s[pos - 1]), after = pos < n && isword(s[pos]);
          if ((before !== after) === (I.op === O.WB)) { pc++; continue; }
          break;
        }
        case O.MATCH:
          if (full && pos !== n) break;
          slots[0] = start; slots[1] = pos;
          return 1;
      }
      for (;;) {
        if (sp === 0) return 0;
        sp--;
        if (stk[sp * 3] === 1) { slots[stk[sp * 3 + 1]] = stk[sp * 3 + 2]; continue; }
        pc = stk[sp * 3 + 1]; pos = stk[sp * 3 + 2]; break;
      }
    }
  }
  // mode 0 — искать с from; mode 1 — совпадение с from до конца. Возвращает массив slots или null; бросает RxLimit.
  function search(rx, s, from, mode) {
    const st = { steps: STEPS, stk: [] }, n = s.length;
    const slots = new Array(rx.nslots).fill(-1);
    for (let start = from; ; start++) {
      slots.fill(-1);
      const r = run(rx, s, n, start, mode, slots, st);
      if (r < 0) throw new RxLimit('limit');
      if (r) return slots;
      if (mode || start >= n) return null;
    }
  }
  return { compile, search, RxError, RxLimit };
})();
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
        version: '0.26.1', engine: 'js', os: osn, sandbox: false, testing: !!self.opts.test,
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
const PRELUDE_SRC = "// Стандартная библиотека Prismflow, написанная на самом Prismflow:\n// один и тот же текст исполняют C-ядро и JS-песочница.\n// После правки запустите tools/gen_prelude.sh (C) и пересоберите песочницу (prism/build.js).\n\n// ---- числа ----\nprod xs = xs.fold(1, (a, b) -> a * b)\nbinom n k =\n    is k < 0 or k > n -> 0\n    else -> div(fact(n), fact(k) * fact(n - k))\nbit_count n =\n    bits := 0\n    m := n\n    range(64):: _i\n        is m <= 0 -> stop\n        bits := bits + m % 2\n        m := div(m, 2)\n    bits\nisqrt n =\n    is n < 0 -> error(\"isqrt: negative number\")\n    is n < 2 -> n\n    else ->\n        nr x = div(x + div(n, x), 2)\n        nr.from(10 ** div(#str(n) + 1, 2)).until(x -> x * x <= n).last()\n\n// ---- массивы ----\na ++ b =\n    t = a.type\n    is t != \"array\" and t != \"stream\" -> error(\"++ joins two arrays, got \" + t)\n    a._cat(b)\n\n// ---- потоки ----\nuntil s p =\n    done := false\n    chk x =\n        r = not done\n        done := p(x)\n        r\n    s.takew(chk)\niter f x = f.from(x)\nunfold f seed =\n    st := seed\n    step _k =\n        r = f(st)\n        is r == none -> none\n        else ->\n            st := r[1]\n            r[0]\n    step.from(0).skip(1).takew(x -> x != none)\n\n// ---- поиск в отсортированном массиве ----\nslot xs x =\n    lo := 0\n    hi := #xs\n    range(64):: _i\n        is lo >= hi -> stop\n        mid = div(lo + hi, 2)\n        is xs[mid] < x -> lo := mid + 1\n        else -> hi := mid\n    lo\nslot_after xs x =\n    lo := 0\n    hi := #xs\n    range(64):: _i\n        is lo >= hi -> stop\n        mid = div(lo + hi, 2)\n        is x < xs[mid] -> hi := mid\n        else -> lo := mid + 1\n    lo\npartition_point xs p =\n    lo := 0\n    hi := #xs\n    range(64):: _i\n        is lo >= hi -> stop\n        mid = div(lo + hi, 2)\n        is p(xs[mid]) -> lo := mid + 1\n        else -> hi := mid\n    lo\n\n// ---- куча (минимальная; элементы сравниваются как числа, строки или массивы) ----\nhpush h x =\n    h += x\n    i := #h - 1\n    range(64):: _k\n        is i <= 0 -> stop\n        par = div(i - 1, 2)\n        is h[i] < h[par] ->\n            h[i], h[par] := h[par], h[i]\n            i := par\n        else -> stop\n    none\nhpeek h = is #h == 0 -> error(\"hpeek: heap is empty\") else -> h[0]\nhpop h =\n    is #h == 0 -> error(\"hpop: heap is empty\")\n    else ->\n        top = h[0]\n        tail = h.pop()\n        is #h > 0 ->\n            h[0] := tail\n            i := 0\n            range(64):: _k\n                l = 2 * i + 1\n                is l >= #h -> stop\n                r = l + 1\n                c = is r < #h and h[r] < h[l] -> r else -> l\n                is h[c] < h[i] ->\n                    h[c], h[i] := h[i], h[c]\n                    i := c\n                else -> stop\n        top\n\n// ---- массивы ----\nflip m = is #m == 0 -> [] else -> range(#m[0]).map(j -> m.map(r -> r[j]).list()).list()\nrot xs k =\n    n = #xs\n    is n == 0 -> xs\n    else ->\n        s = k % n\n        [...xs[s..n], ...xs[0..s]]\n\n// ---- комбинаторика (результат — массив массивов) ----\ncross xs ys = xs.map(x -> ys.map(y -> [x, y]).list()).flat().list()\npick xs k =\n    is k == 0 -> [[]]\n    is #xs < k -> []\n    else ->\n        head = xs[0]\n        tl = xs[1..#xs]\n        with_head = pick(tl, k - 1).map(c -> [head, ...c]).list()\n        [...with_head, ...pick(tl, k)]\n_perm_at xs i = ords([...xs[0..i], ...xs[i + 1..#xs]]).map(p -> [xs[i], ...p]).list()\nords xs =\n    is #xs <= 1 -> [xs]\n    else -> range(#xs).map(i -> _perm_at(xs, i)).flat().list()\n\n// ---- массивы: удобные имена и случайность ----\ndrop xs n = xs.skip(n)\nflatten xs = xs.fmap(x -> is type(x) == \"array\" -> flatten(x) else -> [x]).list()\n_freq(xs, f: none) =\n    r := [:]\n    xs:: x ->\n        k = str(is f == none -> x else -> f(x))\n        r[k] := (is r.has(k) -> r[k] + 1 else -> 1)\n    r\nshuf xs =\n    r := xs.copy()\n    range(#r - 1, 0, -1):: i ->\n        j = int(rand() * (i + 1))\n        r[i], r[j] := r[j], r[i]\n    r\ndraw(xs, n: none) =\n    is #xs == 0 -> error(\"draw: empty array\")\n    is n == none -> xs[int(rand() * #xs)]\n    else -> shuf(xs).take(n).list()\n\n// ---- 0.20: стадии, разбор текста, группировка, ошибки, пути, сетки ----\npairs xs = xs.wnds(2)\ndedup xs =\n    r := []\n    xs:: x ->\n        is #r == 0 or r[#r - 1] != x ->\n            r += x\n    r\nruns xs =\n    r := []\n    cur := []\n    xs:: x ->\n        is #cur > 0 and cur[0] != x ->\n            r += cur\n            cur := []\n        cur += x\n    is #cur > 0 ->\n        r += cur\n    r\ntally xs =\n    r := [:]\n    xs:: x ->\n        r[x] := (is r.has(x) -> r[x] + 1 else -> 1)\n    r\nindex_by xs f =\n    r := [:]\n    xs:: x ->\n        r[f(x)] := x\n    r\ntop xs k f =\n    key = (is f == none -> (x -> x) else -> f)\n    xs.sort(key, desc).take(k).list()\nat_max xs f =\n    key = (is f == none -> (x -> x) else -> f)\n    m = xs.enum().max(p -> key(p[1]))\n    is m == none -> none else -> m[0]\nat_min xs f =\n    key = (is f == none -> (x -> x) else -> f)\n    m = xs.enum().min(p -> key(p[1]))\n    is m == none -> none else -> m[0]\nnums s = s.re_all(\"-?\\\\d+\").map(m -> int(m.text)).list()\n_re_esc s = s.chars().map(c -> (is \"\\\\.^$|()[]{}*+?\".has(c) -> \"\\\\\" + c else -> c)).join(\"\")\nparse s tpl =\n    names = tpl.re_all(\"\\\\{[A-Za-z_0-9]+\\\\}\").map(m -> m.text[1..#m.text - 1]).list()\n    lits = tpl.re_split(\"\\\\{[A-Za-z_0-9]+\\\\}\").map(_re_esc).list()\n    pat := \"^\"\n    range(#lits):: i ->\n        pat := pat + lits[i] + (is i < #names -> \"(.+?)\" else -> \"\")\n    m = s.re_find(pat + \"$\")\n    is m == none -> none\n    else ->\n        r := [:]\n        range(#names):: i ->\n            g = m.groups[i]\n            r[names[i]] := (is g.re_full(\"-?\\\\d+\") -> int(g) else -> g)\n        r\nok xs = xs.keep(x -> type(x) != \"error\")\nerrors xs = xs.keep(x -> type(x) == \"error\")\n_or x d =\n    is type(x) == \"error\" -> d\n    is type(x) == \"array\" or type(x) == \"stream\" -> x.map(v -> (is type(v) == \"error\" -> d else -> v))\n    else -> x\nat x path =\n    cur := x\n    path:: k ->\n        is type(cur) == \"object\" ->\n            is type(k) != \"string\" and type(k) != \"int\" -> return none\n        else ->\n            is (type(cur) != \"array\" and type(cur) != \"string\") or type(k) != \"int\" -> return none\n            is k >= #cur or k < -#cur -> return none\n        cur := cur[k]\n    cur\nset x path v =\n    is #path == 0 -> v\n    else ->\n        r := x.dcopy()\n        cur := r\n        range(#path - 1):: i ->\n            assert(at(cur, [path[i]]) != none, `set: path {path} does not exist (no {path[i]})`)\n            cur := cur[path[i]]\n        cur[path[#path - 1]] := v\n        r\nupd x path f = set(x, path, f(at(x, path)))\n_walk_paths x pre r =\n    is type(x) == \"array\" ->\n        range(#x):: i -> _walk_paths(x[i], [...pre, i], r)\n    is type(x) == \"object\" ->\n        x.keys():: k -> _walk_paths(x[k], [...pre, k], r)\n    else ->\n        r += pre\npaths x =\n    r := []\n    _walk_paths(x, [], r)\n    r\ncells g = range(#g).fmap(r -> range(#g[r]).map(c -> [r, c, g[r][c]]).list()).list()\nfind_all g v = cells(g).keep(t -> t[2] == v).map(t -> [t[0], t[1]]).list()\n_inside g q = q[0] >= 0 and q[0] < #g and q[1] >= 0 and q[1] < #g[q[0]]\nnear g p = [[-1, 0], [1, 0], [0, -1], [0, 1]].map(d -> [p[0] + d[0], p[1] + d[1]]).keep(q -> _inside(g, q)).list()\nnear8 g p = [[-1, -1], [-1, 0], [-1, 1], [0, -1], [0, 1], [1, -1], [1, 0], [1, 1]].map(d -> [p[0] + d[0], p[1] + d[1]]).keep(q -> _inside(g, q)).list()\nwalk g p d = range(1, #g + #g[0] + 1).map(k -> [p[0] + d[0] * k, p[1] + d[1] * k]).takew(q -> _inside(g, q)).list()\ndist a b = a.zip(b).map(t -> abs(t[0] - t[1])).sum()\n\n// ---- тесты: test \"имя\": блок; запуск — prismflow --test file.pr ----\n_test_stats := [ok: 0, bad: 0]\n__test name f =\n    is system.testing ->\n        failed := none\n        f:().on_error(e -> failed := e.message)\n        is failed == none ->\n            _test_stats.ok += 1\n            putln(`ok    {name}`)\n        else ->\n            _test_stats.bad += 1\n            putln(`FAIL  {name}: {failed}`)\n_test_report x =\n    total = _test_stats.ok + _test_stats.bad\n    putln(`{total} tests: {_test_stats.ok} passed, {_test_stats.bad} failed`)\n    assert(_test_stats.bad == 0, `{_test_stats.bad} of {total} tests failed`)\n";
/* ===== Prism на веб-странице: <script type="text/prism"> ===== */
/* Мост JS <-> Prism: любой JS-объект доступен как HostObj; элементы получают короткие имена (text, html, class, query, on_click…) */
const PrismWeb = (() => {
  const SUGAR_GET = { text: 'textContent', html: 'innerHTML', class: 'className', tag: 'localName' };
  const SUGAR_METH = {
    query: (o, a) => o.querySelector(a[0]), query_all: (o, a) => Array.from(o.querySelectorAll(a[0])),
    add_class: (o, a) => o.classList.add(a[0]), remove_class: (o, a) => o.classList.remove(a[0]),
    toggle_class: (o, a) => o.classList.toggle(a[0], ...(a.length > 1 ? [!!a[1]] : [])), has_class: (o, a) => o.classList.contains(a[0]),
    attr: (o, a) => a.length > 1 ? (o.setAttribute(a[0], a[1]), null) : o.getAttribute(a[0]),
    clear: o => { o.textContent = ''; return null; }, hide: o => { o.hidden = true; return null; }, show: o => { o.hidden = false; return null; },
  };
  /* fill_rect -> fillRect, если в объекте нет имени с подчёркиванием */
  const camel = (raw, name) => (name.indexOf('_') > 0 && !(name in raw)) ? name.replace(/_([a-z])/g, (m, c) => c.toUpperCase()) : name;
  function make(win) {
    const cache = new WeakMap();
    let it = null;
    const toJs = v => {
      if (typeof v === 'bigint') return Number(v);
      if (v instanceof HostObj) return v.raw;
      if (v instanceof Closure || v instanceof Native) return (...args) => { try { const r = it.callFn(v, args.map(fromJs), false, null); it.pagePump(); return toJs(r); } catch (e) { if (it.opts.onError) it.opts.onError(e); else throw e; } };
      if (Array.isArray(v)) return v.map(toJs);
      if (v instanceof Dec) return Number(decStr(v));
      if (v !== null && typeof v === 'object' && !(v instanceof Stream)) { const o = {}; for (const k of Object.keys(v)) o[k] = toJs(v[k]); return o; }
      return v;
    };
    const fromJs = (v, self) => {
      if (v === undefined || v === null) return null;
      if (typeof v === 'number') return Number.isInteger(v) ? BigInt(v) : v;
      if (typeof v === 'string' || typeof v === 'boolean') return v;
      if (typeof v === 'bigint') return v;
      if (typeof v === 'function') return nat(v.name || 'js', a => fromJs(v.apply(self, a.map(toJs))));
      if (ArrayBuffer.isView(v) && !(v instanceof DataView)) return Array.from(v, x => (Number.isInteger(x) ? BigInt(x) : x));   /* getImageData().data и т.п. — копия массивом */
      if (Array.isArray(v) || (typeof NodeList !== 'undefined' && (v instanceof NodeList || v instanceof HTMLCollection))) return Array.from(v).map(x => fromJs(x));
      return wrap(v);
    };
    const evt = (el, name) => new Listenable(cb => el.addEventListener(name, e => {
      if (name === 'submit') e.preventDefault();
      const tp = (e.changedTouches && e.changedTouches[0]) || (e.touches && e.touches[0]) || e;   /* касание: x/y из первого пальца */
      const o = { type: e.type, target: fromJs(e.target), key: e.key === undefined ? null : e.key, x: tp.clientX === undefined ? null : BigInt(Math.round(tp.clientX)), y: tp.clientY === undefined ? null : BigInt(Math.round(tp.clientY)),
        value: e.target && e.target.value !== undefined ? e.target.value : null, prevent: nat('prevent', () => { e.preventDefault(); return null; }), raw: wrap(e) };
      cb(o);
    }));
    function wrap(raw) {
      if (cache.has(raw)) return cache.get(raw);
      const isEl = typeof Element !== 'undefined' && raw instanceof Element;
      const kind = isEl ? 'element' : (raw === win ? 'window' : 'js');
      const h = new HostObj(kind, (name, self, n) => {
        if (isEl) {
          if (name.startsWith('on_')) return evt(raw, name.slice(3));
          if (name === 'on') return nat('on', a => evt(raw, String(a[0])));
          if (SUGAR_METH[name]) return nat(name, a => fromJs(SUGAR_METH[name](raw, a.map(toJs)), raw));
          if (name === 'style') return wrapStyle(raw.style);
          if (name === 'data') return wrapStyle(raw.dataset);
          if (SUGAR_GET[name]) return fromJs(raw[SUGAR_GET[name]]);
        }
        if (name === 'on' || name.startsWith('on_')) { if (raw && raw.addEventListener) return name === 'on' ? nat('on', a => evt(raw, String(a[0]))) : evt(raw, name.slice(3)); }
        const v = raw[camel(raw, name)];
        if (v === undefined) return null;
        return fromJs(v, raw);
      }, (name, val, self, n) => {
        const k = isEl && SUGAR_GET[name] ? SUGAR_GET[name] : camel(raw, name);
        if (name === 'class' && isEl) raw.className = String(val); else raw[k] = toJs(val);
      }, raw);
      cache.set(raw, h); return h;
    }
    function wrapStyle(st) {
      return new HostObj('style', (name) => { const v = st[name.replace(/_/g, '-')] !== undefined ? st[name.replace(/_/g, '-')] : st[name]; return v === undefined ? null : fromJs(v); },
        (name, val) => { const k = name.replace(/_([a-z])/g, (m, c) => c.toUpperCase()); st[k] = String(toJs(val)); }, st);
    }
    return { toJs: v => toJs(v), fromJs: v => fromJs(v), attach(interp, doc) {
      it = interp; const g = interp.globals.vars; const def = (k, v) => g.set(k, { v, mut: false });
      const q = (root, sel) => { const e = root.querySelector(sel); return e ? wrap(e) : null; };
      def('query', nat('query', a => q(doc, String(a[0]))));
      def('query_all', nat('query_all', a => Array.from(doc.querySelectorAll(String(a[0]))).map(wrap)));
      def('create', nat('create', a => { const e = doc.createElement(String(a[0])); if (a.length > 1) e.textContent = String(a[1]); return wrap(e); }));
      def('page', new HostObj('page', (name) => {
        if (name === 'title') return doc.title; if (name === 'body') return wrap(doc.body); if (name === 'url') return win.location.href;
        if (name === 'alert') return nat('alert', a => { win.alert(String(a[0])); return null; });
        if (name === 'reload') return nat('reload', () => { win.location.reload(); return null; });
        return undefined;
      }, (name, val) => { if (name === 'title') doc.title = String(val); else throw new PrismError('page.' + name + ' is read-only'); }, doc));
      def('alert', nat('alert', a => { win.alert(a.length ? String(a[0]) : ''); return null; }));
      def('confirm', nat('confirm', a => !!win.confirm(a.length ? String(a[0]) : '')));
      def('prompt', nat('prompt', a => { const r = win.prompt(a.length ? String(a[0]) : '', a.length > 1 ? String(a[1]) : ''); return r === null ? null : r; }));   /* none, если нажали «Отмена» */
      def('every', nat('every', a => new Listenable(cb => { win.setInterval(() => cb(null), Number(a[0])); })));
      def('after', nat('after', a => new Listenable(cb => { win.setTimeout(() => cb(null), Number(a[0])); })));
      def('storage', new HostObj('storage', (name) => {
        const ls = win.localStorage;
        if (name === 'get') return nat('get', a => { const v = ls.getItem(String(a[0])); return v === null ? null : v; });
        if (name === 'set') return nat('set', a => { ls.setItem(String(a[0]), String(a[1])); return null; });
        if (name === 'remove') return nat('remove', a => { ls.removeItem(String(a[0])); return null; });
        return undefined;
      }, () => { throw new PrismError('use storage.set(key, value)'); }, null));
      def('js', wrap(win));   /* window: js.Telegram.WebApp.ready(), js.console.log(x) … */
    } };
  }
  /* window.prism / window.prismflow существуют сразу при загрузке prism.js (обычный <script> на странице идёт раньше старта Prism):
     до старта у них есть только onready(cb), после старта они ведут в Prism-область страницы */
  let live = null; const pending = [], pre = { onready: cb => { pending.push(cb); } };
  const stub = new Proxy({}, {
    get: (_, n) => Reflect.get(live || pre, n), set: (_, n, v) => Reflect.set(live || pre, n, v), has: (_, n) => Reflect.has(live || pre, n),
    ownKeys: () => Reflect.ownKeys(live || pre), getOwnPropertyDescriptor: (_, n) => Reflect.getOwnPropertyDescriptor(live || pre, n),
  });
  function install(win) { if (!win.prism) win.prism = stub; win.prismflow = stub; }
  function start(opts) {
    opts = opts || {};
    const win = opts.window || window, doc = win.document;
    const scripts = Array.from(doc.querySelectorAll('script[type="text/prism"]'));
    const bridge = make(win);
    const out = doc.getElementById('prism-out');
    const report = (e, src) => {
      const msg = fmtError(e, src || '');
      win.console.error(msg);
      if (opts.showErrors !== false) { let box = doc.getElementById('prism-errors'); if (!box) { box = doc.createElement('pre'); box.id = 'prism-errors'; box.style.cssText = 'position:fixed;left:0;right:0;bottom:0;margin:0;padding:8px;background:#400;color:#fcc;font:12px monospace;white-space:pre-wrap;max-height:40%;overflow:auto;z-index:99999'; doc.body.appendChild(box); } box.textContent += msg + '\n'; }
    };
    const it = new Interp({ print: s => { win.console.log(s); if (out) out.textContent += s + '\n'; }, stdin: [], page: true, onError: e => report(e), files: opts.files || {} });
    bridge.attach(it, doc);
    /* prism.f(2), prism.x = 5 — обращение из обычного JS к тому, что объявлено в Prism-скриптах страницы */
    it.pageEnv = it.pageEnv || new Env(it.globals);
    const penv = it.pageEnv, readyCbs = pending; let isReady = false;
    const callJs = (v, args) => { const r = it.callFn(v, args.map(a => bridge.fromJs(a)), false, null); it.pagePump(); return bridge.toJs(r); };
    const api = new Proxy({}, {
      get(_, name) {
        if (typeof name !== 'string') return undefined;
        const b = penv.lookup(name);
        if (b) { const v = b.v; return (v instanceof Closure || v instanceof Native) ? (...args) => callJs(v, args) : bridge.toJs(v); }
        if (name === 'run') return src => { const t0 = it.t0; try { it.runMain(String(src)); } finally { it.t0 = t0; } };
        if (name === 'onready') return cb => { if (isReady) cb(); else readyCbs.push(cb); };
        return undefined;
      },
      set(_, name, val) {
        if (typeof name !== 'string') return false;
        const b = penv.lookup(name);
        if (b && !b.mut) throw new TypeError('prism.' + name + ' is declared with "=" (constant); declare it with ":=" to change it from JS');
        if (b) b.v = bridge.fromJs(val); else penv.vars.set(name, { v: bridge.fromJs(val), mut: true });
        return true;
      },
      has(_, name) { return typeof name === 'string' && !!penv.lookup(name); },
      ownKeys() { return Array.from(penv.vars.keys ? penv.vars.keys() : []); },
      getOwnPropertyDescriptor(_, name) { return penv.vars.get(name) ? { configurable: true, enumerable: true, writable: true } : undefined; },
    });
    live = api; install(win);
    let chain = Promise.resolve();
    const srcs = scripts.map(s => s.src ? fetch(s.src).then(r => { if (!r.ok) throw new Error(s.src + ': ' + r.status); return r.text(); }) : Promise.resolve(s.textContent));
    return Promise.all(srcs).then(all => { for (const src of all) { try { it.runMain(src); } catch (e) { report(e, src); } } isReady = true; readyCbs.splice(0).forEach(cb => { try { cb(); } catch (e) { win.console.error(e); } }); try { win.dispatchEvent(new win.Event('prismready')); } catch (e) {} return it; }, e => { win.console.error(String(e)); });
  }
  return { start, install };
})();
if (typeof document !== 'undefined' && typeof module === 'undefined') {
  PrismWeb.install(window);
  const go = () => { if (!document.querySelector('script[type="text/prism"]')) return; PrismWeb.start(); };
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', go); else go();
}
