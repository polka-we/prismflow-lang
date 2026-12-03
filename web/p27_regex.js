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
