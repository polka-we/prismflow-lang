/* ------------------------------------------------------------------------------------------------
   JIT: машинный код AArch64 (ARM64: Android, Termux, Apple Silicon) из промежуточного кода d6_jit.c.
   Устройство то же, что у x86-64: x28 — JCtx, x27 — конец журнала отката, x0–x4 — рабочие,
   слоты int/bool — x9–x15, x19–x26, float — d16–d29, остальное на стеке. Генератор не зависит от машины,
   на которой собран (его можно проверять на любой, дизассемблируя результат).
   ------------------------------------------------------------------------------------------------ */
typedef struct AB { uint32_t *w; int n, cap, err; } AB;
static void a_(AB *b, uint32_t v) { if (b->n >= b->cap) { b->err = 1; return; } b->w[b->n++] = v; }
enum { A_CTX = 28, A_LOG = 27 };
enum { AC_EQ = 0, AC_NE = 1, AC_HS = 2, AC_LO = 3, AC_MI = 4, AC_VS = 6, AC_HI = 8, AC_LS = 9, AC_GE = 10, AC_LT = 11, AC_GT = 12, AC_LE = 13 };
static void a_movi(AB *b, int rd, int64_t v) {
    uint64_t u = (uint64_t)v;
    if (~u <= 0xFFFF) { a_(b, 0x92800000u | (uint32_t)((~u & 0xFFFF) << 5) | rd); return; }
    a_(b, 0xD2800000u | (uint32_t)((u & 0xFFFF) << 5) | rd);
    for (int k = 1; k < 4; k++) { uint32_t h = (uint32_t)((u >> (16 * k)) & 0xFFFF); if (h) a_(b, 0xF2800000u | (uint32_t)(k << 21) | (h << 5) | rd); }
}
#define A_MOV(rd, rm) a_(b, 0xAA0003E0u | ((uint32_t)(rm) << 16) | (rd))
#define A_LDRX(rt, rn, off) a_(b, 0xF9400000u | ((uint32_t)((off) / 8) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_STRX(rt, rn, off) a_(b, 0xF9000000u | ((uint32_t)((off) / 8) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_LDRW(rt, rn, off) a_(b, 0xB9400000u | ((uint32_t)((off) / 4) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_STRW(rt, rn, off) a_(b, 0xB9000000u | ((uint32_t)((off) / 4) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_LDRB(rt, rn, off) a_(b, 0x39400000u | ((uint32_t)(off) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_STRB(rt, rn, off) a_(b, 0x39000000u | ((uint32_t)(off) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_LDRD(rt, rn, off) a_(b, 0xFD400000u | ((uint32_t)((off) / 8) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_STRD(rt, rn, off) a_(b, 0xFD000000u | ((uint32_t)((off) / 8) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_LDRX_RO3(rt, rn, rm) a_(b, 0xF8607800u | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5) | (rt))     /* ldr xt, [xn, xm, lsl #3] */
#define A_LDRB_RO(rt, rn, rm) a_(b, 0x38606800u | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5) | (rt))     /* ldrb wt, [xn, xm] */
#define A_LDRD_RO3(rt, rn, rm) a_(b, 0xFC607800u | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5) | (rt))    /* ldr dt, [xn, xm, lsl #3] */
#define A_RRR(op, rd, rn, rm) a_(b, (op) | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5) | (rd))
#define A_ADD(rd, rn, rm) A_RRR(0x8B000000u, rd, rn, rm)
#define A_ADDS(rd, rn, rm) A_RRR(0xAB000000u, rd, rn, rm)
#define A_SUB(rd, rn, rm) A_RRR(0xCB000000u, rd, rn, rm)
#define A_SUBS(rd, rn, rm) A_RRR(0xEB000000u, rd, rn, rm)
#define A_CMP(rn, rm) A_SUBS(31, rn, rm)
#define A_ADD_LSL3(rd, rn, rm) a_(b, 0x8B000000u | ((uint32_t)(rm) << 16) | (3u << 10) | ((uint32_t)(rn) << 5) | (rd))
#define A_ADDI(rd, rn, imm) a_(b, 0x91000000u | ((uint32_t)(imm) << 10) | ((uint32_t)(rn) << 5) | (rd))
#define A_SUBI(rd, rn, imm) a_(b, 0xD1000000u | ((uint32_t)(imm) << 10) | ((uint32_t)(rn) << 5) | (rd))
/* rd = rn ± v для v до 16 МБ: imm12 и imm12<<12 (кадр с журналом отката может быть больше 4 КБ) */
static void a_adj(AB *b, int sub, int rd, int rn, int v) {
    uint32_t base = sub ? 0xD1000000u : 0x91000000u; int hi = v >> 12, lo = v & 0xFFF;
    if (hi) { a_(b, base | 0x400000u | ((uint32_t)hi << 10) | ((uint32_t)rn << 5) | (uint32_t)rd); rn = rd; }
    if (lo || !hi) a_(b, base | ((uint32_t)lo << 10) | ((uint32_t)rn << 5) | (uint32_t)rd);
}
#define A_CMPI(rn, imm) a_(b, 0xF1000000u | ((uint32_t)(imm) << 10) | ((uint32_t)(rn) << 5) | 31)
#define A_MUL(rd, rn, rm) A_RRR(0x9B007C00u, rd, rn, rm)
#define A_SMULH(rd, rn, rm) A_RRR(0x9B407C00u, rd, rn, rm)
#define A_SDIV(rd, rn, rm) A_RRR(0x9AC00C00u, rd, rn, rm)
#define A_MSUB(rd, rn, rm, ra) a_(b, 0x9B008000u | ((uint32_t)(rm) << 16) | ((uint32_t)(ra) << 10) | ((uint32_t)(rn) << 5) | (rd))
#define A_CMP_ASR63(rn, rm) a_(b, 0xEB800000u | ((uint32_t)(rm) << 16) | (63u << 10) | ((uint32_t)(rn) << 5) | 31)   /* cmp xn, xm, asr #63 */
#define A_CSET(rd, cc) a_(b, 0x9A9F07E0u | ((uint32_t)((cc) ^ 1) << 12) | (rd))
#define A_EOR1(rd, rn) a_(b, 0xD2400000u | ((uint32_t)(rn) << 5) | (rd))   /* eor xd, xn, #1 */
#define A_EORSH(rd, rn, rm, typ, imm) a_(b, 0xCA000000u | ((uint32_t)(typ) << 22) | ((uint32_t)(rm) << 16) | ((uint32_t)(imm) << 10) | ((uint32_t)(rn) << 5) | (rd))   /* eor xd, xn, xm, lsl/lsr #imm */
#define A_LSRI(rd, rn, imm) a_(b, 0xD340FC00u | ((uint32_t)(imm) << 16) | ((uint32_t)(rn) << 5) | (rd))
#define A_FSQRT(rd, rn) a_(b, 0x1E61C000u | ((uint32_t)(rn) << 5) | (rd))
#define A_FCVTZS(rd, rn) a_(b, 0x9E780000u | ((uint32_t)(rn) << 5) | (rd))
#define A_NEGS(rd, rm) A_SUBS(rd, 31, rm)
#define A_RET() a_(b, 0xD65F03C0u)
#define A_FRR(op, rd, rn, rm) a_(b, (op) | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5) | (rd))
#define A_FMOV(rd, rn) a_(b, 0x1E604000u | ((uint32_t)(rn) << 5) | (rd))
#define A_FADD(rd, rn, rm) A_FRR(0x1E602800u, rd, rn, rm)
#define A_FSUB(rd, rn, rm) A_FRR(0x1E603800u, rd, rn, rm)
#define A_FMUL(rd, rn, rm) A_FRR(0x1E600800u, rd, rn, rm)
#define A_FDIV(rd, rn, rm) A_FRR(0x1E601800u, rd, rn, rm)
#define A_FNEG(rd, rn) a_(b, 0x1E614000u | ((uint32_t)(rn) << 5) | (rd))
#define A_FCMP(rn, rm) a_(b, 0x1E602000u | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5))
#define A_FCMP0(rn) a_(b, 0x1E602008u | ((uint32_t)(rn) << 5))
#define A_SCVTF(rd, rn) a_(b, 0x9E620000u | ((uint32_t)(rn) << 5) | (rd))
#define A_FMOV_DX(rd, rn) a_(b, 0x9E670000u | ((uint32_t)(rn) << 5) | (rd))
#define A_STP(rt, rt2, rn, off) a_(b, 0xA9000000u | ((uint32_t)(((off) / 8) & 0x7F) << 15) | ((uint32_t)(rt2) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_LDP(rt, rt2, rn, off) a_(b, 0xA9400000u | ((uint32_t)(((off) / 8) & 0x7F) << 15) | ((uint32_t)(rt2) << 10) | ((uint32_t)(rn) << 5) | (rt))

typedef struct AFix { int at, lbl, kind, reg; } AFix;   /* kind: 0 b, 1 b.cond (reg = cond), 2 cbz, 3 cbnz (reg = rt) */
typedef struct AG {
    AB b; JKern *k; int loc[JIT_MAXSL]; int frame, spillbase, logoff, bodypos, deoptpos;
    AFix fx[JIT_MAXCODE * 2 + 64]; int nfx; int lblpos[JIT_MAXCODE + 8];
} AG;
#define AO_CELL(i) ((int)offsetof(JCtx, cell) + 8 * (i))
#define AO_ARAW(i) ((int)offsetof(JCtx, araw) + 8 * (i))
#define AO_AN(i) ((int)offsetof(JCtx, an) + 8 * (i))
#define AO_ACAP(i) ((int)offsetof(JCtx, acap) + 8 * (i))
#define AO_WHY ((int)offsetof(JCtx, why))
#define AO_LOGBASE ((int)offsetof(JCtx, logbase))
#define AO_LOGEND ((int)offsetof(JCtx, logend))
#define AO_START ((int)offsetof(JCtx, start))
#define AO_END ((int)offsetof(JCtx, end))
#define AO_STEP ((int)offsetof(JCtx, step))
#define AO_DEOPT ((int)offsetof(JCtx, deopt_i))
#define AO_SAVSP ((int)offsetof(JCtx, savsp))
#define AO_ERR ((int)offsetof(JCtx, err))
#define AO_STKLIM ((int)offsetof(JCtx, stklim))
#define AL_DEOPT (-1)
#define AL_CONT (-2)
#define AL_STOP (-3)
#define AL_DONE (-4)
#define AL_GROW (-5)   /* нехватка ёмкости при JO_PUSH: why=1 и откат итерации */

static int ag_isf(AG *g, int s) { return g->k->sty[s] == JT_F; }
static int ag_inreg(AG *g, int s) { return g->loc[s] >= 0; }
static int ag_off(AG *g, int s) { return g->spillbase + (-g->loc[s] - 1); }
static int ag_gp(AG *g, int s, int tmp) { AB *b = &g->b; if (ag_inreg(g, s)) return g->loc[s]; A_LDRX(tmp, 31, ag_off(g, s)); return tmp; }
static void ag_gp_set(AG *g, int s, int r) { AB *b = &g->b; if (ag_inreg(g, s)) { if (g->loc[s] != r) A_MOV(g->loc[s], r); } else A_STRX(r, 31, ag_off(g, s)); }
static int ag_fp(AG *g, int s, int tmp) { AB *b = &g->b; if (ag_inreg(g, s)) return g->loc[s]; A_LDRD(tmp, 31, ag_off(g, s)); return tmp; }
static void ag_fp_set(AG *g, int s, int d) { AB *b = &g->b; if (ag_inreg(g, s)) { if (g->loc[s] != d) A_FMOV(g->loc[s], d); } else A_STRD(d, 31, ag_off(g, s)); }
static void ag_br(AG *g, int kind, int reg, int lbl) {   /* kind 0: b; 1: b.cond reg; 2: cbz reg; 3: cbnz reg */
    AB *b = &g->b;
    if (g->nfx >= (int)(sizeof g->fx / sizeof g->fx[0])) { b->err = 1; return; }
    g->fx[g->nfx].at = b->n; g->fx[g->nfx].lbl = lbl; g->fx[g->nfx].kind = kind; g->fx[g->nfx].reg = reg; g->nfx++;
    a_(b, 0);
}
#define AG_B(l) ag_br(g, 0, 0, l)
#define AG_BC(cc, l) ag_br(g, 1, cc, l)

/* Генерирует код в buf (слов не больше cap). Возвращает число слов или 0, если не вышло. */
static void ag_row(AG *g, JI *j) {
    AB *b = &g->b;
    int ri = ag_gp(g, j->a, 0);
    A_LDRX(1, A_CTX, AO_AN(j->b)); A_CMP(ri, 1); AG_BC(AC_HS, AL_DEOPT);
    A_LDRX(1, A_CTX, AO_ARAW(j->b));
    A_ADD(2, ri, ri); A_ADD_LSL3(2, 1, 2);                                    /* x2 = строки + idx * 16 */
    if (j->g == JAK_STR) {
        A_LDRW(1, 2, (int)offsetof(Value, t)); A_CMPI(1, T_STR); AG_BC(AC_NE, AL_DEOPT);
        A_LDRX(2, 2, (int)offsetof(Value, u));
        A_LDRW(1, 2, (int)offsetof(Str, asc)); A_CMPI(1, 1); AG_BC(AC_NE, AL_DEOPT);
        A_LDRX(1, 2, (int)offsetof(Str, s)); A_STRX(1, A_CTX, AO_ARAW(j->d));
        A_LDRW(1, 2, (int)offsetof(Str, len)); A_STRX(1, A_CTX, AO_AN(j->d));
        return;
    }
    A_LDRW(1, 2, (int)offsetof(Value, t)); A_CMPI(1, T_ARR); AG_BC(AC_NE, AL_DEOPT);
    A_LDRX(2, 2, (int)offsetof(Value, u));
    A_LDRW(1, 2, (int)offsetof(Arr, kind)); A_CMPI(1, j->g); AG_BC(AC_NE, AL_DEOPT);
    A_LDRX(1, 2, (int)offsetof(Arr, raw)); A_STRX(1, A_CTX, AO_ARAW(j->d));
    A_LDRW(1, 2, (int)offsetof(Arr, n)); A_STRX(1, A_CTX, AO_AN(j->d));
}
static int jit_a64_gen(JKern *k, uint32_t *buf, int cap) {
    AG *g = (AG *)calloc(1, sizeof(AG)); if (!g) return 0;
    g->k = k; g->b.w = buf; g->b.cap = cap; AB *b = &g->b;
    int cnt[JIT_MAXSL]; memset(cnt, 0, sizeof cnt); cnt[0] += 1000;
    uint8_t dep[JIT_MAXCODE]; jit_loopdepth(k, dep);
    for (int i = 0; i < k->n; i++) {
        JI *j = &k->code[i];
        for (int rep = 0, w = 1 + 7 * dep[i]; rep < w; rep++) switch (j->op) {
            case JO_CI: case JO_CF: case JO_LDC: cnt[j->d]++; break;
            case JO_MOV: case JO_NEGI: case JO_NEGF: case JO_NOT: case JO_I2F: case JO_XS: case JO_RNGF: case JO_F2I: case JO_SQRT: case JO_LDM: cnt[j->d]++; cnt[j->a]++; break;
            case JO_ADDI: case JO_SUBI: case JO_MULI: case JO_MODI: case JO_DIVI: case JO_CMPI: cnt[j->d]++; cnt[j->a]++; if (!j->ib) cnt[j->b]++; break;
            case JO_ADDF: case JO_SUBF: case JO_MULF: case JO_DIVF: case JO_CMPF: cnt[j->d]++; cnt[j->a]++; cnt[j->b]++; break;
            case JO_JT: case JO_JF: cnt[j->d]++; break;
            case JO_LDEL: case JO_STEL: cnt[j->d]++; cnt[j->b]++; break;
            case JO_PUSH: cnt[j->d]++; break;
            case JO_STC: cnt[j->a]++; break;
            case JO_ROW: cnt[j->a]++; break;
            case JO_ELV: cnt[j->d]++; cnt[j->b]++; break;
            case JO_LEN: cnt[j->d]++; break;
            case JO_MATH: cnt[j->d]++; cnt[j->a]++; cnt[j->b]++; break;
        }
    }
    static const int gpregs[] = { 9, 10, 11, 12, 13, 14, 15, 19, 20, 21, 22, 23, 24, 25, 26 };
    const int *gpr = gpregs + (k->hascall ? 7 : 0); int gpn = k->hascall ? 8 : 15, nfmax = k->hascall ? 0 : 14;   /* при вызовах libm: только x19..x26, float — на стеке */
    int ng = 0, nf = 0, nspill = 0;
    int order[JIT_MAXSL]; for (int i = 0; i < k->nslots; i++) order[i] = i;
    for (int i = 1; i < k->nslots; i++) { int v = order[i], q = i - 1; while (q >= 0 && cnt[order[q]] < cnt[v]) { order[q + 1] = order[q]; q--; } order[q + 1] = v; }
    for (int oi = 0; oi < k->nslots; oi++) {
        int s = order[oi];
        if (cnt[s] == 0) { g->loc[s] = -1; continue; }
        if (k->sty[s] == JT_F) { if (nf < nfmax) g->loc[s] = 16 + nf++; else g->loc[s] = -(nspill++ * 8) - 1; }
        else { if (ng < gpn) g->loc[s] = gpr[ng++]; else g->loc[s] = -(nspill++ * 8) - 1; }
    }
    g->spillbase = 96; g->logoff = 96 + nspill * 8; g->frame = g->logoff; g->frame = (g->frame + 15) & ~15;
    int leaf = k->fn && !k->hascall;   /* без самовызовов и libm — слоты в регистрах (см. d7_jitx64.c) */
    for (int i = 0; leaf && i < k->n; i++) if (k->code[i].op == JO_CALLS) leaf = 0;
    if (leaf) { g->spillbase = 16; g->frame = ((nspill + 1) * 8 + 16 + 15) & ~15; }
    else if (k->fn) {   /* целая функция: кадр на вызов, все слоты на стеке; [sp+0] — адрес возврата */
        for (int sl = 0; sl < k->nslots; sl++) g->loc[sl] = -(sl * 8) - 1;
        g->spillbase = 16; g->frame = (k->nslots * 8 + 16 + 15) & ~15;
    }
    if (g->logoff > 4000 || g->frame > (1 << 20)) { free(g); return 0; }   /* смещения в стеке кодируются 12 битами */
    /* пролог */
    if (k->fn) {
        A_SUBI(31, 31, 96);
        A_STP(19, 20, 31, 0); A_STP(21, 22, 31, 16); A_STP(23, 24, 31, 32); A_STP(25, 26, 31, 48); A_STP(27, 28, 31, 64); A_STP(29, 30, 31, 80);
        A_MOV(A_CTX, 0);
        A_ADDI(9, 31, 0); A_STRX(9, A_CTX, AO_SAVSP);
        int fxbl = b->n; a_(b, 0);                              /* bl body (x1..x4 — аргументы) */
        int fxb = b->n; a_(b, 0);                               /* b epilogue */
        g->deoptpos = b->n;                                     /* отказ из любой глубины: вернуть стек и выйти */
        A_LDRX(9, A_CTX, AO_SAVSP); A_ADDI(31, 9, 0); a_movi(b, 9, 1); A_STRX(9, A_CTX, AO_ERR); a_movi(b, 0, 0);
        int pos_e = b->n;
        A_LDP(19, 20, 31, 0); A_LDP(21, 22, 31, 16); A_LDP(23, 24, 31, 32); A_LDP(25, 26, 31, 48); A_LDP(27, 28, 31, 64); A_LDP(29, 30, 31, 80);
        A_ADDI(31, 31, 96); A_RET();
        b->w[fxb] = 0x14000000u | (uint32_t)((pos_e - fxb) & 0x3FFFFFF);
        g->bodypos = b->n; b->w[fxbl] = 0x94000000u | (uint32_t)((g->bodypos - fxbl) & 0x3FFFFFF);
        a_adj(b, 1, 31, 31, g->frame); A_STRX(30, 31, 0);
        A_ADDI(0, 31, 0); A_LDRX(9, A_CTX, AO_STKLIM); A_CMP(0, 9); AG_BC(AC_LO, AL_DEOPT);
        for (int i = 0; i < k->np; i++) {
            if (!leaf) A_STRX(1 + i, 31, ag_off(g, i));
            else if (!cnt[i]) continue;
            else if (ag_isf(g, i) && ag_inreg(g, i)) A_FMOV_DX(g->loc[i], 1 + i);
            else ag_gp_set(g, i, 1 + i);
        }
    } else {
    a_adj(b, 1, 31, 31, g->frame);
    A_STP(19, 20, 31, 0); A_STP(21, 22, 31, 16); A_STP(23, 24, 31, 32); A_STP(25, 26, 31, 48); A_STP(27, 28, 31, 64); A_STP(29, 30, 31, 80);
    A_MOV(A_CTX, 0);
    }
    for (int i = 0; i < k->n; i++) {
        JI *j = &k->code[i]; if (j->op != JO_LDC) continue;
        A_LDRX(1, A_CTX, AO_CELL(j->a));
        if (ag_isf(g, j->d)) { if (ag_inreg(g, j->d)) A_LDRD(g->loc[j->d], 1, 0); else { A_LDRX(2, 1, 0); A_STRX(2, 31, ag_off(g, j->d)); } }
        else { if (j->g == JT_B) A_LDRW(2, 1, 0); else A_LDRX(2, 1, 0); ag_gp_set(g, j->d, 2); }
    }
    int Lloop = 0;
    if (!k->fn) {
    A_LDRX(0, A_CTX, AO_START); ag_gp_set(g, 0, 0);
    if (k->nstore) A_LDRX(A_LOG, A_CTX, AO_LOGBASE);
    for (int pc = 0; pc < k->n; pc++) if (k->code[pc].op == JO_ROW && k->code[pc].cc) ag_row(g, &k->code[pc]);   /* строки по неизменному индексу — один раз до цикла */
    Lloop = b->n;
    { int r = ag_gp(g, 0, 0); A_LDRX(1, A_CTX, AO_END); A_CMP(r, 1); AG_BC(AC_GE, AL_DONE); }
    if (k->nstore) A_LDRX(A_LOG, A_CTX, AO_LOGBASE);   /* x27 = начало журнала */
    }
    for (int pc = 0; pc < k->n && !b->err; pc++) {
        JI *j = &k->code[pc];
        switch (j->op) {
            case JO_LDC: break;
            case JO_LBL: g->lblpos[j->d] = b->n; break;
            case JO_CI: a_movi(b, 0, j->imm); ag_gp_set(g, j->d, 0); break;
            case JO_CF: a_movi(b, 0, j->imm); if (ag_inreg(g, j->d)) A_FMOV_DX(g->loc[j->d], 0); else A_STRX(0, 31, ag_off(g, j->d)); break;
            case JO_MOV:
                if (ag_isf(g, j->d)) { int r = ag_fp(g, j->a, 0); ag_fp_set(g, j->d, r); }
                else { int r = ag_gp(g, j->a, 0); ag_gp_set(g, j->d, r); }
                break;
            case JO_ADDI: case JO_SUBI: {
                int ra = ag_gp(g, j->a, 0), rb;
                if (j->ib) { a_movi(b, 1, j->imm); rb = 1; } else rb = ag_gp(g, j->b, 1);
                if (j->op == JO_ADDI) A_ADDS(2, ra, rb); else A_SUBS(2, ra, rb);
                AG_BC(AC_VS, AL_DEOPT); ag_gp_set(g, j->d, 2); break; }
            case JO_MULI: {
                int ra = ag_gp(g, j->a, 0), rb;
                if (j->ib) { a_movi(b, 1, j->imm); rb = 1; } else rb = ag_gp(g, j->b, 1);
                A_MUL(2, ra, rb); A_SMULH(3, ra, rb); A_CMP_ASR63(3, 2); AG_BC(AC_NE, AL_DEOPT);
                ag_gp_set(g, j->d, 2); break; }
            case JO_MODI: {
                if (j->ib && j->imm > 0 && !(j->imm & (j->imm - 1))) {   /* x & (m-1) */
                    int ra = ag_gp(g, j->a, 0); a_movi(b, 1, j->imm - 1); a_(b, 0x8A000000u | (1u << 16) | ((uint32_t)ra << 5) | 2u);
                    ag_gp_set(g, j->d, 2); break; }
                int rb; if (j->ib) { a_movi(b, 1, j->imm); rb = 1; } else { rb = ag_gp(g, j->b, 1); A_CMPI(rb, 0); AG_BC(AC_LE, AL_DEOPT); }
                int ra = ag_gp(g, j->a, 0);
                A_SDIV(2, ra, rb); A_MSUB(2, 2, rb, ra);               /* x2 = a - (a/b)*b */
                A_CMPI(2, 0); { int at = b->n; a_(b, 0); /* b.ge +2 */ A_ADD(2, 2, rb); b->w[at] = 0x54000000u | (2u << 5) | AC_GE; }
                ag_gp_set(g, j->d, 2); break; }
            case JO_NEGI: { int ra = ag_gp(g, j->a, 0); A_NEGS(2, ra); AG_BC(AC_VS, AL_DEOPT); ag_gp_set(g, j->d, 2); break; }
            case JO_ADDF: case JO_SUBF: case JO_MULF: {
                int ra = ag_fp(g, j->a, 0), rb = ag_fp(g, j->b, 1);
                if (j->op == JO_ADDF) A_FADD(2, ra, rb); else if (j->op == JO_SUBF) A_FSUB(2, ra, rb); else A_FMUL(2, ra, rb);
                ag_fp_set(g, j->d, 2); break; }
            case JO_DIVF: {
                int ra = ag_fp(g, j->a, 0), rb = ag_fp(g, j->b, 1);
                A_FCMP0(rb); AG_BC(AC_EQ, AL_DEOPT);
                A_FDIV(2, ra, rb); ag_fp_set(g, j->d, 2); break; }
            case JO_NEGF: { int ra = ag_fp(g, j->a, 0); A_FNEG(2, ra); ag_fp_set(g, j->d, 2); break; }
            case JO_I2F: {
                int ra = ag_gp(g, j->a, 0);
                if (j->g) { a_movi(b, 1, 9007199254740991LL); A_ADD(2, ra, 1); a_movi(b, 1, 18014398509481983LL); A_CMP(2, 1); AG_BC(AC_HS, AL_DEOPT); }
                A_SCVTF(2, ra); ag_fp_set(g, j->d, 2); break; }
            case JO_CMPI: {
                int ra = ag_gp(g, j->a, 0), rb;
                if (j->ib) { a_movi(b, 1, j->imm); rb = 1; } else rb = ag_gp(g, j->b, 1);
                A_CMP(ra, rb);
                static const int ccs[] = { AC_EQ, AC_NE, AC_LT, AC_GT, AC_LE, AC_GE }, inv[] = { 1, 0, 5, 4, 3, 2 };
                if (k->fuse && k->fuse[pc]) { const JI *nx = &k->code[pc + 1]; AG_BC(ccs[nx->op == JO_JT ? j->cc : inv[j->cc]], (int)nx->imm); pc++; break; }
                A_CSET(2, ccs[j->cc]); ag_gp_set(g, j->d, 2); break; }
            case JO_CMPF: {
                int ra = ag_fp(g, j->a, 0), rb = ag_fp(g, j->b, 1);
                A_FCMP(ra, rb);
                static const int ccs[] = { AC_EQ, AC_NE, AC_MI, AC_GT, AC_LS, AC_GE };
                A_CSET(2, ccs[j->cc]); ag_gp_set(g, j->d, 2); break; }
            case JO_NOP: break;
            case JO_SQRT: { int ra = ag_fp(g, j->a, 0); A_FSQRT(2, ra); ag_fp_set(g, j->d, 2); break; }
            case JO_DIVI: {
                int sh = jit_pow2_slot(k, j->b);
                if (sh >= 0) { int ra = ag_gp(g, j->a, 0); a_(b, 0x9340FC00u | ((uint32_t)sh << 16) | ((uint32_t)ra << 5) | 2u); ag_gp_set(g, j->d, 2); break; }   /* asr */
                int rb = ag_gp(g, j->b, 1); A_CMPI(rb, 0); AG_BC(AC_LE, AL_DEOPT);
                int ra = ag_gp(g, j->a, 0);
                A_SDIV(2, ra, rb); A_MSUB(16, 2, rb, ra);              /* x16 = a - q*b */
                A_CMPI(16, 0); { int at = b->n; a_(b, 0); A_SUBI(2, 2, 1); b->w[at] = 0x54000000u | (2u << 5) | AC_GE; }   /* остаток < 0 → q-- */
                ag_gp_set(g, j->d, 2); break; }
            case JO_LDM: {
                int ra = ag_gp(g, j->a, 0);
                if (j->g == 8) A_LDRX(2, ra, (int)j->imm); else if (j->g == 4) A_LDRW(2, ra, (int)j->imm); else A_LDRB(2, ra, (int)j->imm);
                ag_gp_set(g, j->d, 2); break; }
            case JO_ELV: {
                int ri = ag_gp(g, j->b, 0);
                A_LDRX(1, A_CTX, AO_AN(j->a)); A_CMP(ri, 1); AG_BC(AC_HS, AL_DEOPT);
                A_LDRX(1, A_CTX, AO_ARAW(j->a));
                A_ADD(2, ri, ri); A_ADD_LSL3(2, 1, 2);
                A_LDRW(1, 2, (int)offsetof(Value, t)); A_CMPI(1, T_STR); AG_BC(AC_NE, AL_DEOPT);
                A_LDRX(2, 2, (int)offsetof(Value, u));
                ag_gp_set(g, j->d, 2); break; }
            case JO_LEN: A_LDRX(2, A_CTX, AO_AN(j->a)); ag_gp_set(g, j->d, 2); break;
            case JO_F2I: {
                int ra = ag_fp(g, j->a, 0);
                A_FCMP(ra, ra); AG_BC(AC_VS, AL_DEOPT);                                   /* NaN */
                A_FCVTZS(2, ra);
                a_movi(b, 1, INT64_MAX); A_CMP(2, 1); AG_BC(AC_EQ, AL_DEOPT);           /* насыщение = переполнение */
                a_movi(b, 1, INT64_MIN); A_CMP(2, 1); AG_BC(AC_EQ, AL_DEOPT);
                ag_gp_set(g, j->d, 2); break; }
            case JO_ROW: if (!j->cc) ag_row(g, j); break;
            case JO_XS: { int ra = ag_gp(g, j->a, 0); A_MOV(2, ra); A_EORSH(2, 2, 2, 0, 13); A_EORSH(2, 2, 2, 1, 7); A_EORSH(2, 2, 2, 0, 17); ag_gp_set(g, j->d, 2); break; }
            case JO_RNGF: { int ra = ag_gp(g, j->a, 0); A_LSRI(2, ra, 11); A_SCVTF(2, 2); a_movi(b, 1, (int64_t)0x3CA0000000000000ULL); A_FMOV_DX(3, 1); A_FMUL(2, 2, 3); ag_fp_set(g, j->d, 2); break; }
            case JO_NOT: { int ra = ag_gp(g, j->a, 0); A_EOR1(2, ra); ag_gp_set(g, j->d, 2); break; }
            case JO_JMP: AG_B((int)j->imm); break;
            case JO_JT: case JO_JF: { int r = ag_gp(g, j->d, 0); ag_br(g, j->op == JO_JT ? 3 : 2, r, (int)j->imm); break; }
            case JO_LDEL: case JO_STEL: {
                int ri = ag_gp(g, j->b, 0);                           /* индекс */
                if (j->op == JO_STEL && k->nest) { A_LDRX(1, A_CTX, AO_LOGEND); A_CMP(A_LOG, 1); AG_BC(AC_HS, AL_DEOPT); }   /* журнал полон — откат итерации */
                A_LDRX(1, A_CTX, AO_AN(j->a)); A_CMP(ri, 1); AG_BC(AC_HS, AL_DEOPT);
                A_LDRX(1, A_CTX, AO_ARAW(j->a));
                if (j->op == JO_LDEL) {
                    if (j->g == AK_BOOL || j->g == JAK_STR) { A_LDRB_RO(2, 1, ri); ag_gp_set(g, j->d, 2); }
                    else if (ag_isf(g, j->d)) { if (ag_inreg(g, j->d)) A_LDRD_RO3(g->loc[j->d], 1, ri); else { A_LDRX_RO3(2, 1, ri); A_STRX(2, 31, ag_off(g, j->d)); } }
                    else { A_LDRX_RO3(2, 1, ri); ag_gp_set(g, j->d, 2); }
                } else {
                    if (j->g == AK_BOOL) A_ADD(0, 1, ri); else A_ADD_LSL3(0, 1, ri);   /* x0 = адрес элемента */
                    A_STRX(0, A_LOG, 0);
                    if (j->g == AK_BOOL) { A_LDRB(2, 0, 0); A_STRX(2, A_LOG, 8); a_movi(b, 3, 1); }
                    else { A_LDRX(2, 0, 0); A_STRX(2, A_LOG, 8); a_movi(b, 3, 8); }
                    A_STRX(3, A_LOG, 16); A_ADDI(A_LOG, A_LOG, 24);
                    if (ag_isf(g, j->d)) { int r = ag_fp(g, j->d, 0); A_STRD(r, 0, 0); }
                    else { int r = ag_gp(g, j->d, 2); if (j->g == AK_BOOL) A_STRB(r, 0, 0); else A_STRX(r, 0, 0); }
                }
                break; }
            case JO_PUSH: {   /* a[len] = v; len++ — в журнал пишется старая длина; нет места → откат с why=1 */
                A_LDRX(1, A_CTX, AO_AN(j->a)); A_LDRX(2, A_CTX, AO_ACAP(j->a)); A_CMP(1, 2); AG_BC(AC_HS, AL_GROW);
                if (k->nest) { A_LDRX(3, A_CTX, AO_LOGEND); A_CMP(A_LOG, 3); AG_BC(AC_HS, AL_DEOPT); }
                a_adj(b, 0, 0, A_CTX, AO_AN(j->a)); A_STRX(0, A_LOG, 0); A_STRX(1, A_LOG, 8); a_movi(b, 3, 8); A_STRX(3, A_LOG, 16); A_ADDI(A_LOG, A_LOG, 24);
                A_LDRX(0, A_CTX, AO_ARAW(j->a));
                if (j->g == AK_BOOL) A_ADD(0, 0, 1); else A_ADD_LSL3(0, 0, 1);   /* x0 = адрес элемента */
                A_ADDI(1, 1, 1); A_STRX(1, A_CTX, AO_AN(j->a));
                if (ag_isf(g, j->d)) { int r = ag_fp(g, j->d, 0); A_STRD(r, 0, 0); }
                else { int r = ag_gp(g, j->d, 2); if (j->g == AK_BOOL) A_STRB(r, 0, 0); else A_STRX(r, 0, 0); }
                break; }
            case JO_STC: {
                A_LDRX(1, A_CTX, AO_CELL(j->d));
                if (ag_isf(g, j->a)) { int r = ag_fp(g, j->a, 0); A_STRD(r, 1, 0); }
                else { int r = ag_gp(g, j->a, 0); if (k->fv[j->d].ty == JT_B) A_STRW(r, 1, 0); else A_STRX(r, 1, 0); }
                break; }
            case JO_MATH: {
                int ra = ag_fp(g, j->a, 0); if (ra != 0) A_FMOV(0, ra);
                int rb = ag_fp(g, j->b, 1); if (rb != 1) A_FMOV(1, rb);
                a_movi(b, 16, (int64_t)(uintptr_t)JIT_MATH[j->g]); a_(b, 0xD63F0200u);   /* blr x16 */
                ag_fp_set(g, j->d, 0); break; }
            case JO_CALLS:
                for (int q = 0; q < (int)j->imm && q < 5; q++) A_LDRX(1 + q, 31, ag_off(g, j->a + q));
                a_(b, 0x94000000u | (uint32_t)((g->bodypos - b->n) & 0x3FFFFFF));
                A_STRX(0, 31, ag_off(g, j->d)); break;
            case JO_RET:
                if (!ag_inreg(g, j->a)) A_LDRX(0, 31, ag_off(g, j->a));
                else if (ag_isf(g, j->a)) { A_STRD(g->loc[j->a], 31, g->spillbase); A_LDRX(0, 31, g->spillbase); }
                else A_MOV(0, g->loc[j->a]);
                AG_B(AL_DONE); break;
            case JO_DEOPT: AG_B(AL_DEOPT); break;
            case JO_CONT: AG_B(AL_CONT); break;
            case JO_STOP: AG_B(AL_STOP); break;
        }
    }
    int pos_cont = 0, pos_done = 0, pos_stop = 0, pos_deopt = 0, pos_ret = 0, pos_grow = 0;
    if (k->fn) {
        pos_done = b->n; A_LDRX(30, 31, 0); a_adj(b, 0, 31, 31, g->frame); A_RET();
        pos_cont = pos_stop = pos_done; pos_deopt = g->deoptpos;
    } else {
    pos_cont = b->n;
    { int r = ag_gp(g, 0, 0); A_LDRX(1, A_CTX, AO_STEP); A_ADDS(2, r, 1); AG_BC(AC_VS, AL_DONE); ag_gp_set(g, 0, 2); }
    AG_B(-100 - Lloop);   /* назад к началу цикла (кодируем адрес прямо в метке) */
    pos_done = b->n; a_movi(b, 0, 0); int fxr1 = b->n; a_(b, 0);
    pos_stop = b->n; a_movi(b, 0, 1); int fxr2 = b->n; a_(b, 0);
    pos_grow = b->n; a_movi(b, 0, 1); A_STRX(0, A_CTX, AO_WHY);   /* дальше — обычный откат */
    pos_deopt = b->n;
    if (k->nstore) {
        A_LDRX(0, A_CTX, AO_LOGBASE);
        int Lrb = b->n;
        A_CMP(A_LOG, 0); int fxe = b->n; a_(b, 0);                    /* b.ls done */
        A_SUBI(A_LOG, A_LOG, 24); A_LDRX(1, A_LOG, 0); A_LDRX(2, A_LOG, 8); A_LDRX(3, A_LOG, 16);
        A_CMPI(3, 1); int fxn = b->n; a_(b, 0);                      /* b.ne eight */
        A_STRB(2, 1, 0); a_(b, 0x14000000u | (uint32_t)((Lrb - b->n) & 0x3FFFFFF));
        b->w[fxn] = 0x54000000u | ((uint32_t)(b->n - fxn) << 5) | AC_NE;
        A_STRX(2, 1, 0); a_(b, 0x14000000u | (uint32_t)((Lrb - b->n) & 0x3FFFFFF));
        b->w[fxe] = 0x54000000u | ((uint32_t)(b->n - fxe) << 5) | AC_LS;
    }
    { int r = ag_gp(g, 0, 0); A_STRX(r, A_CTX, AO_DEOPT); }
    a_movi(b, 0, 2);
    pos_ret = b->n;
    A_LDP(19, 20, 31, 0); A_LDP(21, 22, 31, 16); A_LDP(23, 24, 31, 32); A_LDP(25, 26, 31, 48); A_LDP(27, 28, 31, 64); A_LDP(29, 30, 31, 80);
    a_adj(b, 0, 31, 31, g->frame);
    A_RET();
    b->w[fxr1] = 0x14000000u | (uint32_t)((pos_ret - fxr1) & 0x3FFFFFF);
    b->w[fxr2] = 0x14000000u | (uint32_t)((pos_ret - fxr2) & 0x3FFFFFF);
    }
    for (int i = 0; i < g->nfx; i++) {
        AFix *f = &g->fx[i]; int target;
        if (f->lbl <= -100) target = -f->lbl - 100;
        else target = f->lbl >= 0 ? g->lblpos[f->lbl] : f->lbl == AL_DEOPT ? pos_deopt : f->lbl == AL_GROW ? pos_grow : f->lbl == AL_CONT ? pos_cont : f->lbl == AL_STOP ? pos_stop : pos_done;
        int off = target - f->at; uint32_t w;
        if (f->kind == 0) w = 0x14000000u | (uint32_t)(off & 0x3FFFFFF);
        else if (f->kind == 1) w = 0x54000000u | ((uint32_t)(off & 0x7FFFF) << 5) | (uint32_t)f->reg;
        else if (f->kind == 2) w = 0xB4000000u | ((uint32_t)(off & 0x7FFFF) << 5) | (uint32_t)f->reg;
        else w = 0xB5000000u | ((uint32_t)(off & 0x7FFFF) << 5) | (uint32_t)f->reg;
        b->w[f->at] = w;
    }
    int n = b->err ? 0 : b->n;
    free(g);
    return n;
}

#if defined(__aarch64__) && !defined(PRISM_NO_JIT_NATIVE)
#include <sys/mman.h>
static int jit_native_compile(JKern *k) {
    for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_STREQ) return 0;   /* сравнение строк — только в переносимом исполнителе */
    int cap = 16384; uint32_t *w = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)cap); if (!w) return 0;
    int n = jit_a64_gen(k, w, cap); int ok = n > 0;
    if (ok) {
        size_t bytes = (size_t)n * 4, len = (bytes + 4095) & ~(size_t)4095;
        void *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m == MAP_FAILED) ok = 0;
        else {
            memcpy(m, w, bytes);
            if (mprotect(m, len, PROT_READ | PROT_EXEC) != 0) { munmap(m, len); ok = 0; }
            else { __builtin___clear_cache((char *)m, (char *)m + bytes); k->mc = (unsigned char *)m; k->mclen = bytes; }
        }
    }
    if (getenv("PRISM_JITDEBUG") && ok) fprintf(stderr, "[jit] native aarch64: %d instructions\n", n);
    if (ok) jit_dump(k, w, (size_t)n * 4);
    free(w); return ok;
}
static int jit_native_run(JKern *k, JCtx *x) { return ((int (*)(JCtx *))(void *)k->mc)(x); }
static int jit_native_run_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res) {
    x->err = 0;
    int64_t r = ((int64_t (*)(JCtx *, int64_t, int64_t, int64_t, int64_t, int64_t))(void *)k->mc)(x, a[0], k->np > 1 ? a[1] : 0, k->np > 2 ? a[2] : 0, k->np > 3 ? a[3] : 0, k->np > 4 ? a[4] : 0);
    if (x->err) return 1;
    *res = r; return 0;
}
#elif !defined(JIT_HAVE_X64)
static int jit_native_compile(JKern *k) { (void)k; return 0; }
static int jit_native_run(JKern *k, JCtx *x) { (void)k; (void)x; return 2; }
static int jit_native_run_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res) { (void)k; (void)x; (void)a; (void)res; return 1; }
#endif

/* Проверка генератора ARM64 на любой машине: PRISM_JITA64=каталог. Перед каждым запуском цикла снимается состояние,
   цикл выполняется эталоном (jit_run_ir), снимается итог, и всё пишется в файл вместе с ARM64-кодом,
   который затем прогоняет эмулятор (tests/jit/a64emu.py). */
typedef struct AReg { void *p; size_t n; } AReg;
/* области памяти массивов массивов (Value[], структуры Arr, данные строк): эмулятору нужны с теми же адресами */
static int a64_regions(JKern *k, JCtx *x, AReg *r, int cap) {
    int nr = 0;
    if (k->narr && k->iterk == 9) {   /* цикл по .chars(): массив значений-строк, каждая — заголовок Str и байты (односимвольные ASCII — общая таблица) */
        Value *vs = (Value *)x->araw[0]; int n = (int)x->an[0];
        if (nr < cap) { r[nr].p = g_ascii1; r[nr].n = sizeof g_ascii1; nr++; }
        for (int q = 0; q < n && nr + 2 <= cap; q++) {
            if (vs[q].t != T_STR) continue;
            Str *st = vs[q].u.s;
            if ((char *)st >= (char *)g_ascii1 && (char *)st < (char *)g_ascii1 + sizeof g_ascii1) continue;
            r[nr].p = st; r[nr].n = sizeof(Str); nr++;
            r[nr].p = st->s; r[nr].n = (size_t)st->len + 1; nr++;
        }
    }
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].isarr && k->fv[i].rowk) {
        int ai = k->fv[i].aidx; Value *vs = (Value *)x->araw[ai]; int n = (int)x->an[ai];
        if (nr < cap) { r[nr].p = vs; r[nr].n = (size_t)n * sizeof(Value); nr++; }
        for (int q = 0; q < n && nr + 2 <= cap; q++) {
            if (k->fv[i].rowk == JAK_STR) {
                if (vs[q].t != T_STR) continue;
                Str *st = vs[q].u.s; r[nr].p = st; r[nr].n = sizeof(Str); nr++; r[nr].p = st->s; r[nr].n = (size_t)st->len + 1; nr++;
                continue;
            }
            if (vs[q].t != T_ARR) continue;
            Arr *a = vs[q].u.a; r[nr].p = a; r[nr].n = sizeof(Arr); nr++;
            if (!a->raw) continue;   /* строка уже развёрнута в обычный массив: ядро откатится на проверке вида */
            r[nr].p = a->raw; r[nr].n = (size_t)(a->kind == AK_BOOL ? 1 : 8) * (size_t)(a->n > 0 ? a->n : 1); nr++;
        }
    }
    return nr;
}
static int jit_a64_srcarr(JKern *k) { return k->narr && k->iterk; }   /* массив-источник цикла/конвейера (araw[0]) — не переменная, эмулятору описывается отдельно */
static void jit_a64_snap(JKern *k, JCtx *x, FILE *f) {
    for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) fwrite(x->cell[i], 8, 1, f);
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].isarr && !k->fv[i].rowk) fwrite(x->araw[k->fv[i].aidx], (size_t)(k->fv[i].ak == AK_BOOL || k->fv[i].ak == JAK_STR ? 1 : 8), (size_t)(k->apush[k->fv[i].aidx] ? x->acap[k->fv[i].aidx] : x->an[k->fv[i].aidx]), f);
    for (int i = 0; i < k->narr; i++) if (k->apush[i]) fwrite(&x->an[i], 8, 1, f);
    if (jit_a64_srcarr(k)) fwrite(x->araw[0], (size_t)(k->iterk == AK_BOOL ? 1 : k->iterk == 9 ? 16 : 8), (size_t)x->an[0], f);
    AReg r[600]; int nr = a64_regions(k, x, r, 600);
    for (int i = 0; i < nr; i++) fwrite(r[i].p, 1, r[i].n, f);
}
static void jit_a64_mtab(FILE *f) {   /* адреса функций libm этого процесса: эмулятор по ним понимает blr */
    int64_t t[10]; t[0] = 0x4D415448; for (int i = 0; i < JIT_NMATH; i++) t[1 + i] = (int64_t)(uintptr_t)JIT_MATH[i];
    fwrite(t, 8, 10, f);
}
static int jit_a64_check(JKern *k, JCtx *x, const char *dir) {
    static int seq = 0; char path[512]; snprintf(path, sizeof path, "%s/k%04d.bin", dir, seq++);
    uint32_t *w = (uint32_t *)malloc(4 * 16384); int n = jit_a64_gen(k, w, 16384);
    FILE *f = fopen(path, "wb"); if (!f || n <= 0) { if (f) fclose(f); free(w); return jit_run_ir(k, x); }
    int32_t hdr[8] = { 0x41363431, n, k->nfv + jit_a64_srcarr(k), (int)offsetof(JCtx, cell), (int)offsetof(JCtx, araw), (int)offsetof(JCtx, an), (int)offsetof(JCtx, start), (int)offsetof(JCtx, deopt_i) };
    fwrite(hdr, 4, 8, f); fwrite(w, 4, (size_t)n, f);
    fwrite(&x->start, 8, 1, f); fwrite(&x->end, 8, 1, f); fwrite(&x->step, 8, 1, f);
    for (int i = 0; i < k->nfv; i++) {   /* описание переменных: isarr, ty, ak, aidx, n, адрес */
        int64_t d[8] = { k->fv[i].isarr, k->fv[i].ty, k->fv[i].ak, k->fv[i].aidx, k->fv[i].isarr ? x->an[k->fv[i].aidx] : 0,
                         (int64_t)(uintptr_t)(k->fv[i].isarr ? x->araw[k->fv[i].aidx] : (void *)x->cell[i]),
                         k->fv[i].isarr ? x->acap[k->fv[i].aidx] : 0, k->fv[i].isarr ? k->apush[k->fv[i].aidx] : 0 };
        fwrite(d, 8, 8, f);
    }
    if (jit_a64_srcarr(k)) { int64_t d[8] = { 1, 0, k->iterk, 0, x->an[0], (int64_t)(uintptr_t)x->araw[0], 0, 0 }; fwrite(d, 8, 8, f); }
    { AReg rg[600]; int64_t nr = a64_regions(k, x, rg, 600); fwrite(&nr, 8, 1, f); for (int i = 0; i < nr; i++) { int64_t d2[2] = { (int64_t)(uintptr_t)rg[i].p, (int64_t)rg[i].n }; fwrite(d2, 8, 2, f); } }
    jit_a64_snap(k, x, f);
    int r = jit_run_ir(k, x);
    int64_t res[3] = { r, r == 2 ? x->deopt_i : 0, x->why }; fwrite(res, 8, 3, f);
    jit_a64_snap(k, x, f);
    jit_a64_mtab(f);
    fclose(f); free(w); return r;
}

static int jit_a64_check_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res, const char *dir) {
    static int seq = 0; char path[512]; snprintf(path, sizeof path, "%s/f%04d.bin", dir, seq++);
    uint32_t *w = (uint32_t *)malloc(4 * 16384); int n = jit_a64_gen(k, w, 16384);
    FILE *f = fopen(path, "wb"); if (!f || n <= 0) { if (f) fclose(f); free(w); return jit_fn_ir(k, x, a, res); }
    int32_t hdr[8] = { 0x41363432, n, k->nfv, (int)offsetof(JCtx, cell), (int)offsetof(JCtx, savsp), (int)offsetof(JCtx, err), (int)offsetof(JCtx, stklim), k->np };
    fwrite(hdr, 4, 8, f); fwrite(w, 4, (size_t)n, f);
    int64_t av[5] = { a[0], k->np > 1 ? a[1] : 0, k->np > 2 ? a[2] : 0, k->np > 3 ? a[3] : 0, k->np > 4 ? a[4] : 0 }; fwrite(av, 8, 5, f);
    for (int i = 0; i < k->nfv; i++) { int64_t d[3] = { k->fv[i].ty, (int64_t)(uintptr_t)x->cell[i], 0 }; memcpy(&d[2], x->cell[i], k->fv[i].ty == JT_B ? 4 : 8); fwrite(d, 8, 3, f); }
    int r = jit_fn_ir(k, x, a, res);
    int64_t out[2] = { r, r ? 0 : *res }; fwrite(out, 8, 2, f);
    jit_a64_mtab(f);
    fclose(f); free(w); return r;
}
