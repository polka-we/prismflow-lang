// Generates src/parts/a4_case.c (Unicode simple case tables, same data as JavaScript's toUpperCase/toLowerCase).
// Usage: node tools/gen_case.js > src/parts/a4_case.c
const up = [], lo = [], upMulti = [], loMulti = [];
for (let cp = 0; cp < 0x20000; cp++) {
  if (cp >= 0xD800 && cp <= 0xDFFF) continue;
  const ch = String.fromCodePoint(cp), u = ch.toUpperCase(), l = ch.toLowerCase();
  if (u !== ch) { const a = Array.from(u); if (a.length === 1) up.push([cp, a[0].codePointAt(0)]); else upMulti.push([cp, u]); }
  if (l !== ch) { const a = Array.from(l); if (a.length === 1) lo.push([cp, a[0].codePointAt(0)]); else loMulti.push([cp, l]); }
}
function ranges(list) {
  const out = []; let i = 0;
  while (i < list.length) {
    const d = list[i][1] - list[i][0]; let best = { n: 1, st: 1 };
    for (const st of [1, 2]) {
      let n = 1; while (i + n < list.length && list[i + n][0] === list[i][0] + n * st && list[i + n][1] - list[i + n][0] === d) n++;
      if (n > best.n) best = { n, st };
    }
    out.push([list[i][0], list[i + best.n - 1][0], d, best.st]); i += best.n;
  }
  return out;
}
const oct = s => Array.from(Buffer.from(s, 'utf8')).map(b => '\\' + b.toString(8).padStart(3, '0')).join('');
const R = r => r.map(x => `{0x${x[0].toString(16)},0x${x[1].toString(16)},${x[2]},${x[3]}}`).join(',');
const M = m => m.map(x => `{0x${x[0].toString(16)},"${oct(x[1])}"}`).join(',');
console.log('/* Автоматически создано tools/gen_case.js — простые соответствия регистра Unicode (как у toUpperCase/toLowerCase в JS). Не править руками. */');
console.log('typedef struct { uint32_t lo, hi; int32_t d; int st; } CaseR;');
console.log('static const CaseR CASE_UP[] = {' + R(ranges(up)) + '};');
console.log('static const CaseR CASE_LO[] = {' + R(ranges(lo)) + '};');
console.log('typedef struct { uint32_t c; const char *s; } CaseM;');
console.log('static const CaseM CASE_UPM[] = {' + M(upMulti) + '};');
console.log('static const CaseM CASE_LOM[] = {' + M(loMulti) + '};');
console.log(`static uint32_t case_map(uint32_t c, int up) {
    if (c < 0x80) { if (up) return (c >= 'a' && c <= 'z') ? c - 32 : c; return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
    const CaseR *t = up ? CASE_UP : CASE_LO; int n = up ? (int)(sizeof CASE_UP / sizeof *CASE_UP) : (int)(sizeof CASE_LO / sizeof *CASE_LO);
    int a = 0, b = n - 1, k = -1;
    while (a <= b) { int m = (a + b) / 2; if (t[m].lo <= c) { k = m; a = m + 1; } else b = m - 1; }
    if (k >= 0 && c <= t[k].hi && (c - t[k].lo) % (uint32_t)t[k].st == 0) return (uint32_t)((int32_t)c + t[k].d);
    return c;
}
/* многосимвольный результат (ß → SS, İ → i̇ …) или NULL */
static const char *case_multi(uint32_t c, int up) {
    const CaseM *t = up ? CASE_UPM : CASE_LOM; int n = up ? (int)(sizeof CASE_UPM / sizeof *CASE_UPM) : (int)(sizeof CASE_LOM / sizeof *CASE_LOM);
    int a = 0, b = n - 1;
    while (a <= b) { int m = (a + b) / 2; if (t[m].c == c) return t[m].s; if (t[m].c < c) a = m + 1; else b = m - 1; }
    return NULL;
}
static int case_cased(uint32_t c) { return case_map(c, 1) != c || case_map(c, 0) != c || case_multi(c, 1) != NULL; }`);
