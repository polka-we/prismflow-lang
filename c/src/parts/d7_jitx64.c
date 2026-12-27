/* ------------------------------------------------------------------------------------------------
   JIT: машинный код x86-64 (System V) из промежуточного кода d6_jit.c. Без внешних библиотек.
   Слоты int/bool живут в регистрах rbx, rsi, rdi, r8–r14, float — в xmm2–xmm15; лишние — на стеке.
   rax, rcx, rdx, xmm0, xmm1 — рабочие; rbp — указатель на JCtx; r15 — конец журнала отката записей в массивы.
   ------------------------------------------------------------------------------------------------ */
#if defined(__x86_64__) && (defined(__linux__) || defined(__APPLE__)) && !defined(PRISM_NO_JIT_NATIVE)
#include <sys/mman.h>
#define JIT_HAVE_X64 1

typedef struct XB { uint8_t *p; size_t n, cap; int err; } XB;
static void xb_b(XB *b, int v) { if (b->n >= b->cap) { b->err = 1; return; } b->p[b->n++] = (uint8_t)v; }
static void xb_32(XB *b, uint32_t v) { for (int i = 0; i < 4; i++) xb_b(b, (int)((v >> (8 * i)) & 255)); }
static void xb_64(XB *b, uint64_t v) { for (int i = 0; i < 8; i++) xb_b(b, (int)((v >> (8 * i)) & 255)); }
enum { RAX = 0, RCX = 1, RDX = 2, RBX = 3, RSP = 4, RBP = 5, RSI = 6, RDI = 7, R8 = 8, R9, R10, R11, R12, R13, R14, R15 };

/* общий кодировщик: [pfx] [REX] opc.. modrm [sib] [disp]. mem==0: rm — регистр; mem==1: [rm+disp32]; mem==2: [rm+idx*scale] (idx в disp, scale в sc) */
static void x_enc(XB *b, int pfx, int w, int opc2, int opc, int reg, int rm, int mem, int32_t disp, int sc, int byte_reg) {
    if (pfx) xb_b(b, pfx);
    int rex = 0x40 | (w ? 8 : 0) | ((reg >> 3) & 1 ? 4 : 0) | ((rm >> 3) & 1 ? 1 : 0);
    if (mem == 2) rex |= ((disp >> 3) & 1) ? 2 : 0;
    if (rex != 0x40 || (byte_reg && (reg & 7) >= 4 && reg < 8)) xb_b(b, rex);
    if (opc2) xb_b(b, 0x0F);
    xb_b(b, opc);
    if (!mem) { xb_b(b, 0xC0 | ((reg & 7) << 3) | (rm & 7)); return; }
    if (mem == 2) { xb_b(b, 0x44 | ((reg & 7) << 3)); xb_b(b, (sc << 6) | ((disp & 7) << 3) | (rm & 7)); xb_b(b, 0); return; }
    xb_b(b, 0x80 | ((reg & 7) << 3) | (rm & 7));
    if ((rm & 7) == 4) xb_b(b, 0x24);
    xb_32(b, (uint32_t)disp);
}
#define X_MOVRR(b, d, s)       x_enc(b, 0, 1, 0, 0x8B, d, s, 0, 0, 0, 0)
#define X_LOAD64(b, d, base, o) x_enc(b, 0, 1, 0, 0x8B, d, base, 1, o, 0, 0)
#define X_STORE64(b, base, o, s) x_enc(b, 0, 1, 0, 0x89, s, base, 1, o, 0, 0)
#define X_LOAD32(b, d, base, o) x_enc(b, 0, 0, 0, 0x8B, d, base, 1, o, 0, 0)
#define X_STORE32(b, base, o, s) x_enc(b, 0, 0, 0, 0x89, s, base, 1, o, 0, 0)
static void x_movi(XB *b, int r, int64_t v) {
    if (v >= 0 && v <= 0xFFFFFFFFLL) { if (r >= 8) xb_b(b, 0x41); xb_b(b, 0xB8 + (r & 7)); xb_32(b, (uint32_t)v); }
    else if (v >= INT32_MIN && v <= INT32_MAX) { x_enc(b, 0, 1, 0, 0xC7, 0, r, 0, 0, 0, 0); xb_32(b, (uint32_t)v); }
    else { xb_b(b, 0x48 | (r >= 8 ? 1 : 0)); xb_b(b, 0xB8 + (r & 7)); xb_64(b, (uint64_t)v); }
}
/* арифметика r64, r/m64 */
#define X_ALU_RR(b, opc, d, s) x_enc(b, 0, 1, 0, opc, d, s, 0, 0, 0, 0)     /* 0x03 add, 0x2B sub, 0x3B cmp, 0x23 and, 0x0B or, 0x33 xor, 0x85 test(rm,reg) */
static void x_alu_ri(XB *b, int ext, int r, int64_t v) { x_enc(b, 0, 1, 0, 0x81, ext, r, 0, 0, 0, 0); xb_32(b, (uint32_t)v); }   /* ext: 0 add, 5 sub, 7 cmp */
static int fits32(int64_t v) { return v >= INT32_MIN && v <= INT32_MAX; }
/* SSE: F2 0F op xmm, xmm/m64 */
#define X_SD_RR(b, opc, d, s) x_enc(b, 0xF2, 0, 1, opc, d, s, 0, 0, 0, 0)
#define X_MOVAPD(b, d, s) x_enc(b, 0x66, 0, 1, 0x28, d, s, 0, 0, 0, 0)   /* регистр в регистр целиком: movsd цеплял бы зависимость от старой старшей половины */
#define X_SD_LD(b, d, base, o) x_enc(b, 0xF2, 0, 1, 0x10, d, base, 1, o, 0, 0)
#define X_SD_ST(b, base, o, s) x_enc(b, 0xF2, 0, 1, 0x11, s, base, 1, o, 0, 0)
#define X_SD_OPM(b, opc, d, base, o) x_enc(b, 0xF2, 0, 1, opc, d, base, 1, o, 0, 0)
#define X_MOVQ_X_R(b, x, r) x_enc(b, 0x66, 1, 1, 0x6E, x, r, 0, 0, 0, 0)
#define X_MOVQ_R_X(b, r, x) x_enc(b, 0x66, 1, 1, 0x7E, x, r, 0, 0, 0, 0)
#define X_UCOMISD(b, x, y) x_enc(b, 0x66, 0, 1, 0x2E, x, y, 0, 0, 0, 0)
#define X_XORPD(b, x, y) x_enc(b, 0x66, 0, 1, 0x57, x, y, 0, 0, 0, 0)
static void x_jcc(XB *b, int cc, int *fix_at) { xb_b(b, 0x0F); xb_b(b, 0x80 + cc); *fix_at = (int)b->n; xb_32(b, 0); }
static void x_jmp(XB *b, int *fix_at) { xb_b(b, 0xE9); *fix_at = (int)b->n; xb_32(b, 0); }
enum { CC_O = 0, CC_B = 2, CC_AE = 3, CC_E = 4, CC_NE = 5, CC_BE = 6, CC_A = 7, CC_S = 8, CC_NS = 9, CC_P = 10, CC_NP = 11, CC_L = 12, CC_GE = 13, CC_LE = 14, CC_G = 15 };
static void x_setcc(XB *b, int cc, int r) { x_enc(b, 0, 0, 1, 0x90 + cc, 0, r, 0, 0, 0, 1); }   /* setcc r8 (al/cl) */

typedef struct XFix { int at, lbl; } XFix;   /* lbl >= 0 — метка IR; -1 deopt; -2 cont; -3 stop; -4 done */
typedef struct XG {
    XB b; JKern *k;
    int loc[JIT_MAXSL];   /* >= 0 — регистр (gp или xmm), < 0 — стек: смещение = -loc-1 */
    int frame, logoff, bodypos, deoptpos;
    XFix fx[JIT_MAXCODE * 2 + 64]; int nfx;
    int lblpos[JIT_MAXCODE + 8];
} XG;
#define OFF_CELL(i) ((int)offsetof(JCtx, cell) + 8 * (i))
#define OFF_ARAW(i) ((int)offsetof(JCtx, araw) + 8 * (i))
#define OFF_AN(i) ((int)offsetof(JCtx, an) + 8 * (i))
#define OFF_ACAP(i) ((int)offsetof(JCtx, acap) + 8 * (i))
#define OFF_LOGBASE ((int)offsetof(JCtx, logbase))
#define OFF_LOGEND ((int)offsetof(JCtx, logend))
#define OFF_WHY ((int)offsetof(JCtx, why))
#define OFF_START ((int)offsetof(JCtx, start))
#define OFF_END ((int)offsetof(JCtx, end))
#define OFF_STEP ((int)offsetof(JCtx, step))
#define OFF_DEOPT ((int)offsetof(JCtx, deopt_i))
#define OFF_SAVSP ((int)offsetof(JCtx, savsp))
#define OFF_ERR ((int)offsetof(JCtx, err))
#define OFF_STKLIM ((int)offsetof(JCtx, stklim))

static int g_isf(XG *g, int s) { return g->k->sty[s] == JT_F; }
static int g_inreg(XG *g, int s) { return g->loc[s] >= 0; }
static int g_off(XG *g, int s) { return -g->loc[s] - 1; }
/* целочисленный слот s в регистр: если живёт в регистре — он, иначе загрузить в tmp */
static int g_gp(XG *g, int s, int tmp) { if (g_inreg(g, s)) return g->loc[s]; X_LOAD64(&g->b, tmp, RSP, g_off(g, s)); return tmp; }
static void g_gp_to(XG *g, int s, int r) { if (g_inreg(g, s)) { if (g->loc[s] != r) X_MOVRR(&g->b, r, g->loc[s]); } else X_LOAD64(&g->b, r, RSP, g_off(g, s)); }
static void g_gp_set(XG *g, int s, int r) { if (g_inreg(g, s)) { if (g->loc[s] != r) X_MOVRR(&g->b, g->loc[s], r); } else X_STORE64(&g->b, RSP, g_off(g, s), r); }
static void g_x_to(XG *g, int s, int x) { if (g_inreg(g, s)) { if (g->loc[s] != x) X_MOVAPD(&g->b, x, g->loc[s]); } else X_SD_LD(&g->b, x, RSP, g_off(g, s)); }
static void g_x_set(XG *g, int s, int x) { if (g_inreg(g, s)) { if (g->loc[s] != x) X_MOVAPD(&g->b, g->loc[s], x); } else X_SD_ST(&g->b, RSP, g_off(g, s), x); }
static void g_jump(XG *g, int cc, int lbl) {   /* cc < 0 — безусловный */
    int at; if (cc < 0) x_jmp(&g->b, &at); else x_jcc(&g->b, cc, &at);
    if (g->nfx < (int)(sizeof g->fx / sizeof g->fx[0])) { g->fx[g->nfx].at = at; g->fx[g->nfx].lbl = lbl; g->nfx++; } else g->b.err = 1;
}
#define L_DEOPT (-1)
#define L_CONT (-2)
#define L_STOP (-3)
#define L_DONE (-4)
#define L_GROW (-5)   /* нехватка ёмкости при JO_PUSH: why=1 и откат итерации */

static void g_row(XG *g, JI *j) {   /* строка массива массивов: Value *строки[a] → Arr → raw, n */
    XB *b = &g->b;
    int ri = g_gp(g, j->a, RDX);
    x_enc(b, 0, 1, 0, 0x3B, ri, RBP, 1, OFF_AN(j->b), 0, 0); g_jump(g, CC_AE, L_DEOPT);
    X_LOAD64(b, RCX, RBP, OFF_ARAW(j->b));
    X_MOVRR(b, RAX, ri); x_enc(b, 0, 1, 0, 0xC1, 4, RAX, 0, 0, 0, 0); xb_b(b, 4);        /* rax = idx * sizeof(Value) */
    X_ALU_RR(b, 0x03, RAX, RCX);
    if (j->g == JAK_STR) {
        X_LOAD32(b, RCX, RAX, (int)offsetof(Value, t)); x_alu_ri(b, 7, RCX, T_STR); g_jump(g, CC_NE, L_DEOPT);
        X_LOAD64(b, RAX, RAX, (int)offsetof(Value, u));
        X_LOAD32(b, RCX, RAX, (int)offsetof(Str, asc)); x_alu_ri(b, 7, RCX, 1); g_jump(g, CC_NE, L_DEOPT);
        X_LOAD64(b, RCX, RAX, (int)offsetof(Str, s)); X_STORE64(b, RBP, OFF_ARAW(j->d), RCX);
        X_LOAD32(b, RCX, RAX, (int)offsetof(Str, len)); X_STORE64(b, RBP, OFF_AN(j->d), RCX);
        return;
    }
    X_LOAD32(b, RCX, RAX, (int)offsetof(Value, t)); x_alu_ri(b, 7, RCX, T_ARR); g_jump(g, CC_NE, L_DEOPT);
    X_LOAD64(b, RAX, RAX, (int)offsetof(Value, u));
    X_LOAD32(b, RCX, RAX, (int)offsetof(Arr, kind)); x_alu_ri(b, 7, RCX, j->g); g_jump(g, CC_NE, L_DEOPT);
    X_LOAD64(b, RCX, RAX, (int)offsetof(Arr, raw)); X_STORE64(b, RBP, OFF_ARAW(j->d), RCX);
    X_LOAD32(b, RCX, RAX, (int)offsetof(Arr, n)); X_STORE64(b, RBP, OFF_AN(j->d), RCX);
}
static int jit_native_compile(JKern *k) {
    for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_STREQ) return 0;   /* сравнение строк — только в переносимом исполнителе */
    XG *g = (XG *)calloc(1, sizeof(XG)); if (!g) return 0;
    g->k = k; g->b.cap = 65536; g->b.p = (uint8_t *)malloc(g->b.cap); if (!g->b.p) { free(g); return 0; }
    /* --- распределение регистров по числу обращений --- */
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
            case JO_LDEL: cnt[j->d]++; cnt[j->b]++; break;
            case JO_STEL: cnt[j->d]++; cnt[j->b]++; break;
            case JO_PUSH: cnt[j->d]++; break;
            case JO_STC: cnt[j->a]++; break;
            case JO_ROW: cnt[j->a]++; break;
            case JO_ELV: cnt[j->d]++; cnt[j->b]++; break;
            case JO_LEN: cnt[j->d]++; break;
            case JO_MATH: cnt[j->d]++; cnt[j->a]++; cnt[j->b]++; break;
        }
    }
    static const int gpregs[] = { RBX, RSI, RDI, R8, R9, R10, R11, R12, R13, R14 };
    static const int gpcall[] = { RBX, R12, R13, R14 };   /* при вызовах libm живут только сохраняемые регистры, а float — на стеке */
    const int *gpr = k->hascall ? gpcall : gpregs; int gpn = k->hascall ? 4 : 10, xmn = k->hascall ? 0 : 14;
    int ng = 0, nx = 0, nspill = 0;
    int order[JIT_MAXSL]; for (int i = 0; i < k->nslots; i++) order[i] = i;
    for (int i = 1; i < k->nslots; i++) { int v = order[i], q = i - 1; while (q >= 0 && cnt[order[q]] < cnt[v]) { order[q + 1] = order[q]; q--; } order[q + 1] = v; }
    for (int oi = 0; oi < k->nslots; oi++) {
        int s = order[oi];
        if (cnt[s] == 0) { g->loc[s] = -1; continue; }   /* неиспользуемый слот: обращений нет, но на всякий случай стек */
        if (k->sty[s] == JT_F) { if (nx < xmn) g->loc[s] = 2 + nx++; else g->loc[s] = -(nspill++ * 8) - 1; }
        else { if (ng < gpn) g->loc[s] = gpr[ng++]; else g->loc[s] = -(nspill++ * 8) - 1; }
    }
    g->logoff = nspill * 8; g->frame = g->logoff; g->frame = (g->frame + 15) & ~15;
    if (k->hascall && !k->fn) g->frame += 8;   /* 6 push + адрес возврата: чтобы перед call rsp был кратен 16 */
    /* функция без самовызовов (хвостовые уже стали прыжками) и без libm живёт в регистрах, как цикл;
       с самовызовами — все слоты на стеке: вызов портил бы регистры */
    int leaf = k->fn && !k->hascall;
    for (int i = 0; leaf && i < k->n; i++) if (k->code[i].op == JO_CALLS) leaf = 0;
    int argtmp = 0;
    if (leaf) { argtmp = nspill * 8; g->frame = (((nspill + k->np + 1) * 8 + 15) & ~15) + 8; }
    else if (k->fn) {   /* целая функция: кадр на каждый вызов, все слоты на стеке (значения float — как сырые 64 бита) */
        for (int sl = 0; sl < k->nslots; sl++) g->loc[sl] = -(sl * 8) - 1;
        g->frame = ((k->nslots * 8 + 15) & ~15) + 8;
        if (g->frame > 100000) { free(g->b.p); free(g); return 0; }
    }
    XB *b = &g->b;
    /* --- пролог --- */
    if (k->fn) {
        static const int argr[5] = { RSI, RDX, RCX, R8, R9 };
        xb_b(b, 0x55);                                 /* push rbp */
        if (leaf) { xb_b(b, 0x53); xb_b(b, 0x41); xb_b(b, 0x54); xb_b(b, 0x41); xb_b(b, 0x55); xb_b(b, 0x41); xb_b(b, 0x56); }   /* rbx, r12, r13, r14 */
#define X_LEAF_POP() do { if (leaf) { xb_b(b, 0x41); xb_b(b, 0x5E); xb_b(b, 0x41); xb_b(b, 0x5D); xb_b(b, 0x41); xb_b(b, 0x5C); xb_b(b, 0x5B); } } while (0)
        X_MOVRR(b, RBP, RDI);                          /* rbp = ctx */
        X_STORE64(b, RBP, OFF_SAVSP, RSP);
        int fx_call; xb_b(b, 0xE8); fx_call = (int)b->n; xb_32(b, 0);   /* call body */
        X_LEAF_POP(); xb_b(b, 0x5D); xb_b(b, 0xC3);    /* pop rbp; ret */
        g->deoptpos = (int)b->n;                       /* отказ из любой глубины: вернуть стек и выйти */
        X_LOAD64(b, RSP, RBP, OFF_SAVSP);
        x_movi(b, RAX, 1); X_STORE64(b, RBP, OFF_ERR, RAX); x_movi(b, RAX, 0);
        X_LEAF_POP(); xb_b(b, 0x5D); xb_b(b, 0xC3);
        g->bodypos = (int)b->n; { uint32_t d = (uint32_t)(g->bodypos - (fx_call + 4)); memcpy(b->p + fx_call, &d, 4); }
        x_alu_ri(b, 5, RSP, g->frame);
        x_enc(b, 0, 1, 0, 0x3B, RSP, RBP, 1, OFF_STKLIM, 0, 0); g_jump(g, CC_B, L_DEOPT);   /* rsp < stklim → отказ */
        if (!leaf) for (int i = 0; i < k->np; i++) X_STORE64(b, RSP, g_off(g, i), argr[i]);
        else {   /* регистры аргументов пересекаются с занятыми под слоты — сначала всё на стек */
            for (int i = 0; i < k->np; i++) X_STORE64(b, RSP, argtmp + 8 * i, argr[i]);
            for (int i = 0; i < k->np; i++) {
                if (!cnt[i]) continue;
                if (g_isf(g, i) && g_inreg(g, i)) X_SD_LD(b, g->loc[i], RSP, argtmp + 8 * i);
                else { X_LOAD64(b, RAX, RSP, argtmp + 8 * i); g_gp_set(g, i, RAX); }
            }
        }
    } else {
    xb_b(b, 0x53);                       /* push rbx */
    xb_b(b, 0x55);                       /* push rbp */
    xb_b(b, 0x41); xb_b(b, 0x54);        /* push r12 */
    xb_b(b, 0x41); xb_b(b, 0x55);        /* r13 */
    xb_b(b, 0x41); xb_b(b, 0x56);        /* r14 */
    xb_b(b, 0x41); xb_b(b, 0x57);        /* r15 */
    x_alu_ri(b, 5, RSP, g->frame);       /* sub rsp, frame */
    X_MOVRR(b, RBP, RDI);                /* rbp = ctx */
    }
    /* загрузка свободных переменных (LDC) */
    for (int i = 0; i < k->n; i++) {
        JI *j = &k->code[i]; if (j->op != JO_LDC) continue;
        X_LOAD64(b, RAX, RBP, OFF_CELL(j->a));
        if (g_isf(g, j->d)) { if (g_inreg(g, j->d)) X_SD_LD(b, g->loc[j->d], RAX, 0); else { X_LOAD64(b, RCX, RAX, 0); X_STORE64(b, RSP, g_off(g, j->d), RCX); } }
        else {
            if (j->g == JT_B) X_LOAD32(b, RCX, RAX, 0); else X_LOAD64(b, RCX, RAX, 0);
            g_gp_set(g, j->d, RCX);
        }
    }
    int Lloop = 0;
    if (!k->fn) {
    X_LOAD64(b, RAX, RBP, OFF_START); g_gp_set(g, 0, RAX);
    if (k->nstore) { X_LOAD64(b, R15, RBP, OFF_LOGBASE); }
    for (int pc = 0; pc < k->n; pc++) if (k->code[pc].op == JO_ROW && k->code[pc].cc) g_row(g, &k->code[pc]);   /* строки по неизменному индексу — один раз до цикла */
    Lloop = (int)b->n;
    /* i >= end ? конец */
    { int r = g_gp(g, 0, RAX); x_enc(b, 0, 1, 0, 0x3B, r, RBP, 1, OFF_END, 0, 0); g_jump(g, CC_GE, L_DONE); }
    if (k->nstore) { X_LOAD64(b, R15, RBP, OFF_LOGBASE); }   /* r15 = начало журнала */
    }
    /* --- тело --- */
    for (int pc = 0; pc < k->n && !b->err; pc++) {
        JI *j = &k->code[pc];
        switch (j->op) {
            case JO_LDC: break;
            case JO_LBL: g->lblpos[j->d] = (int)b->n; break;
            case JO_CI: if (g_isf(g, j->d)) { x_movi(b, RAX, j->imm); g_gp_set(g, j->d, RAX); } else g_gp_set(g, j->d, (x_movi(b, RAX, j->imm), RAX)); break;
            case JO_CF: {
                if (g_inreg(g, j->d)) { x_movi(b, RAX, j->imm); X_MOVQ_X_R(b, g->loc[j->d], RAX); }
                else { x_movi(b, RAX, j->imm); X_STORE64(b, RSP, g_off(g, j->d), RAX); }
                break; }
            case JO_MOV:
                if (g_isf(g, j->d)) { g_x_to(g, j->a, 0); g_x_set(g, j->d, 0); }
                else { int r = g_gp(g, j->a, RAX); g_gp_set(g, j->d, r); }
                break;
            case JO_ADDI: case JO_SUBI: case JO_MULI: {
                g_gp_to(g, j->a, RAX);
                if (j->ib && fits32(j->imm)) {
                    if (j->op == JO_MULI) { x_enc(b, 0, 1, 0, 0x69, RAX, RAX, 0, 0, 0, 0); xb_32(b, (uint32_t)j->imm); }
                    else x_alu_ri(b, j->op == JO_ADDI ? 0 : 5, RAX, j->imm);
                } else {
                    int rb; if (j->ib) { x_movi(b, RCX, j->imm); rb = RCX; } else rb = g_gp(g, j->b, RCX);
                    if (j->op == JO_MULI) x_enc(b, 0, 1, 1, 0xAF, RAX, rb, 0, 0, 0, 0);
                    else X_ALU_RR(b, j->op == JO_ADDI ? 0x03 : 0x2B, RAX, rb);
                }
                g_jump(g, CC_O, L_DEOPT);
                g_gp_set(g, j->d, RAX); break; }
            case JO_MODI: {
                if (j->ib && j->imm > 0 && !(j->imm & (j->imm - 1)) && fits32(j->imm - 1)) { g_gp_to(g, j->a, RAX); x_alu_ri(b, 4, RAX, j->imm - 1); g_gp_set(g, j->d, RAX); break; }
                if (j->ib) x_movi(b, RCX, j->imm); else { g_gp_to(g, j->b, RCX); X_ALU_RR(b, 0x85, RCX, RCX); g_jump(g, CC_LE, L_DEOPT); }
                g_gp_to(g, j->a, RAX);
                xb_b(b, 0x48); xb_b(b, 0x99);                         /* cqo */
                x_enc(b, 0, 1, 0, 0xF7, 7, RCX, 0, 0, 0, 0);          /* idiv rcx */
                X_ALU_RR(b, 0x85, RDX, RDX);
                { int fx; x_jcc(b, CC_NS, &fx); X_ALU_RR(b, 0x03, RDX, RCX); int here = (int)b->n; uint32_t d = (uint32_t)(here - (fx + 4)); memcpy(b->p + fx, &d, 4); }
                g_gp_set(g, j->d, RDX); break; }
            case JO_NEGI: g_gp_to(g, j->a, RAX); x_enc(b, 0, 1, 0, 0xF7, 3, RAX, 0, 0, 0, 0); g_jump(g, CC_O, L_DEOPT); g_gp_set(g, j->d, RAX); break;
            case JO_ADDF: case JO_SUBF: case JO_MULF: {
                g_x_to(g, j->a, 0);
                int opc = j->op == JO_ADDF ? 0x58 : j->op == JO_SUBF ? 0x5C : 0x59;
                if (g_inreg(g, j->b)) X_SD_RR(b, opc, 0, g->loc[j->b]); else X_SD_OPM(b, opc, 0, RSP, g_off(g, j->b));
                g_x_set(g, j->d, 0); break; }
            case JO_DIVF: {
                g_x_to(g, j->b, 1);
                X_XORPD(b, 0, 0); X_UCOMISD(b, 1, 0);
                { int fx; x_jcc(b, CC_P, &fx); g_jump(g, CC_E, L_DEOPT); int here = (int)b->n; uint32_t d = (uint32_t)(here - (fx + 4)); memcpy(b->p + fx, &d, 4); }
                g_x_to(g, j->a, 0); X_SD_RR(b, 0x5E, 0, 1);
                g_x_set(g, j->d, 0); break; }
            case JO_NEGF: x_movi(b, RAX, (int64_t)0x8000000000000000ULL); X_MOVQ_X_R(b, 1, RAX); g_x_to(g, j->a, 0); X_XORPD(b, 0, 1); g_x_set(g, j->d, 0); break;
            case JO_NOP: break;
            case JO_DEOPT: g_jump(g, -1, L_DEOPT); break;
            case JO_SQRT: g_x_to(g, j->a, 0); X_SD_RR(b, 0x51, 0, 0); g_x_set(g, j->d, 0); break;
            case JO_DIVI: {
                int sh = jit_pow2_slot(k, j->b);
                if (sh >= 0) { g_gp_to(g, j->a, RAX); if (sh) { x_enc(b, 0, 1, 0, 0xC1, 7, RAX, 0, 0, 0, 0); xb_b(b, (uint8_t)sh); } g_gp_set(g, j->d, RAX); break; }
                g_gp_to(g, j->b, RCX); X_ALU_RR(b, 0x85, RCX, RCX); g_jump(g, CC_LE, L_DEOPT);
                g_gp_to(g, j->a, RAX);
                xb_b(b, 0x48); xb_b(b, 0x99);                         /* cqo */
                x_enc(b, 0, 1, 0, 0xF7, 7, RCX, 0, 0, 0, 0);          /* idiv rcx */
                X_ALU_RR(b, 0x85, RDX, RDX);
                { int fx; x_jcc(b, CC_NS, &fx); x_enc(b, 0, 1, 0, 0xFF, 1, RAX, 0, 0, 0, 0); int here = (int)b->n; uint32_t d = (uint32_t)(here - (fx + 4)); memcpy(b->p + fx, &d, 4); }   /* r < 0 → q-- */
                g_gp_set(g, j->d, RAX); break; }
            case JO_LDM:
                g_gp_to(g, j->a, RAX);
                if (j->g == 8) X_LOAD64(b, RAX, RAX, (int)j->imm); else if (j->g == 4) X_LOAD32(b, RAX, RAX, (int)j->imm); else x_enc(b, 0, 0, 1, 0xB6, RAX, RAX, 1, (int)j->imm, 0, 0);
                g_gp_set(g, j->d, RAX); break;
            case JO_ELV: {
                int ri = g_gp(g, j->b, RDX);
                x_enc(b, 0, 1, 0, 0x3B, ri, RBP, 1, OFF_AN(j->a), 0, 0); g_jump(g, CC_AE, L_DEOPT);
                X_LOAD64(b, RCX, RBP, OFF_ARAW(j->a));
                X_MOVRR(b, RAX, ri); x_enc(b, 0, 1, 0, 0xC1, 4, RAX, 0, 0, 0, 0); xb_b(b, 4);
                X_ALU_RR(b, 0x03, RAX, RCX);
                X_LOAD32(b, RCX, RAX, (int)offsetof(Value, t)); x_alu_ri(b, 7, RCX, T_STR); g_jump(g, CC_NE, L_DEOPT);
                X_LOAD64(b, RAX, RAX, (int)offsetof(Value, u));
                g_gp_set(g, j->d, RAX); break; }
            case JO_LEN: X_LOAD64(b, RAX, RBP, OFF_AN(j->a)); g_gp_set(g, j->d, RAX); break;
            case JO_F2I:
                g_x_to(g, j->a, 0); x_enc(b, 0xF2, 1, 1, 0x2C, RAX, 0, 0, 0, 0, 0);                  /* cvttsd2si rax, xmm0 */
                x_movi(b, RCX, (int64_t)0x8000000000000000ULL); X_ALU_RR(b, 0x3B, RAX, RCX); g_jump(g, CC_E, L_DEOPT);   /* NaN, inf, переполнение → deopt */
                g_gp_set(g, j->d, RAX); break;
            case JO_ROW: if (!j->cc) g_row(g, j); break;
            case JO_XS:
                g_gp_to(g, j->a, RAX);
                X_MOVRR(b, RCX, RAX); x_enc(b, 0, 1, 0, 0xC1, 4, RCX, 0, 0, 0, 0); xb_b(b, 13); X_ALU_RR(b, 0x33, RAX, RCX);   /* x ^= x << 13 */
                X_MOVRR(b, RCX, RAX); x_enc(b, 0, 1, 0, 0xC1, 5, RCX, 0, 0, 0, 0); xb_b(b, 7);  X_ALU_RR(b, 0x33, RAX, RCX);   /* x ^= x >> 7 */
                X_MOVRR(b, RCX, RAX); x_enc(b, 0, 1, 0, 0xC1, 4, RCX, 0, 0, 0, 0); xb_b(b, 17); X_ALU_RR(b, 0x33, RAX, RCX);   /* x ^= x << 17 */
                g_gp_set(g, j->d, RAX); break;
            case JO_RNGF:
                g_gp_to(g, j->a, RAX); x_enc(b, 0, 1, 0, 0xC1, 5, RAX, 0, 0, 0, 0); xb_b(b, 11);                              /* rax >>= 11 */
                X_XORPD(b, 0, 0); x_enc(b, 0xF2, 1, 1, 0x2A, 0, RAX, 0, 0, 0, 0);                                           /* cvtsi2sd xmm0, rax */
                x_movi(b, RAX, (int64_t)0x3CA0000000000000ULL); X_MOVQ_X_R(b, 1, RAX); X_SD_RR(b, 0x59, 0, 1);              /* * 2^-53 */
                g_x_set(g, j->d, 0); break;
            case JO_I2F: {
                g_gp_to(g, j->a, RAX);
                if (j->g) {
                    x_movi(b, RDX, 9007199254740991LL); X_ALU_RR(b, 0x03, RDX, RAX);      /* rdx = a + (2^53-1) */
                    x_movi(b, RCX, 18014398509481983LL); X_ALU_RR(b, 0x3B, RDX, RCX);     /* cmp rdx, 2^54-1 */
                    g_jump(g, CC_AE, L_DEOPT);
                }
                X_XORPD(b, 0, 0); x_enc(b, 0xF2, 1, 1, 0x2A, 0, RAX, 0, 0, 0, 0);       /* cvtsi2sd xmm0, rax */
                g_x_set(g, j->d, 0); break; }
            case JO_CMPI: {
                int ra = g_gp(g, j->a, RAX);
                if (j->ib && fits32(j->imm)) x_alu_ri(b, 7, ra, j->imm);
                else { int rb; if (j->ib) { x_movi(b, RCX, j->imm); rb = RCX; } else rb = g_gp(g, j->b, RCX); X_ALU_RR(b, 0x3B, ra, rb); }
                static const int ccs[] = { CC_E, CC_NE, CC_L, CC_G, CC_LE, CC_GE }, inv[] = { 1, 0, 5, 4, 3, 2 };
                if (k->fuse && k->fuse[pc]) { const JI *nx = &k->code[pc + 1]; g_jump(g, ccs[nx->op == JO_JT ? j->cc : inv[j->cc]], (int)nx->imm); pc++; break; }
                x_setcc(b, ccs[j->cc], RAX); x_enc(b, 0, 0, 1, 0xB6, RAX, RAX, 0, 0, 0, 0);   /* movzx eax, al */
                g_gp_set(g, j->d, RAX); break; }
            case JO_CMPF: {
                int cc = j->cc;
                int first = (cc == JC_LT || cc == JC_LE) ? j->b : j->a, second = (cc == JC_LT || cc == JC_LE) ? j->a : j->b;
                g_x_to(g, first, 0);
                if (g_inreg(g, second)) X_UCOMISD(b, 0, g->loc[second]);
                else { g_x_to(g, second, 1); X_UCOMISD(b, 0, 1); }
                if (cc == JC_EQ) { x_setcc(b, CC_E, RAX); x_setcc(b, CC_NP, RCX); x_enc(b, 0, 0, 0, 0x22, RAX, RCX, 0, 0, 0, 0); }
                else if (cc == JC_NE) { x_setcc(b, CC_NE, RAX); x_setcc(b, CC_P, RCX); x_enc(b, 0, 0, 0, 0x0A, RAX, RCX, 0, 0, 0, 0); }
                else x_setcc(b, (cc == JC_LT || cc == JC_GT) ? CC_A : CC_AE, RAX);
                x_enc(b, 0, 0, 1, 0xB6, RAX, RAX, 0, 0, 0, 0);
                g_gp_set(g, j->d, RAX); break; }
            case JO_NOT: g_gp_to(g, j->a, RAX); x_enc(b, 0, 1, 0, 0x83, 6, RAX, 0, 0, 0, 0); xb_b(b, 1); g_gp_set(g, j->d, RAX); break;
            case JO_JMP: g_jump(g, -1, (int)j->imm); break;
            case JO_JT: case JO_JF: { int r = g_gp(g, j->d, RAX); X_ALU_RR(b, 0x85, r, r); g_jump(g, j->op == JO_JT ? CC_NE : CC_E, (int)j->imm); break; }
            case JO_LDEL: {
                int ri = g_gp(g, j->b, RDX);
                x_enc(b, 0, 1, 0, 0x3B, ri, RBP, 1, OFF_AN(j->a), 0, 0); g_jump(g, CC_AE, L_DEOPT);   /* cmp idx, an[a]; jae deopt */
                X_LOAD64(b, RCX, RBP, OFF_ARAW(j->a));
                if (j->g == AK_BOOL || j->g == JAK_STR) { x_enc(b, 0, 0, 1, 0xB6, RAX, RCX, 2, ri, 0, 0); g_gp_set(g, j->d, RAX); }
                else if (g_isf(g, j->d)) { if (g_inreg(g, j->d)) x_enc(b, 0xF2, 0, 1, 0x10, g->loc[j->d], RCX, 2, ri, 3, 0); else { x_enc(b, 0, 1, 0, 0x8B, RAX, RCX, 2, ri, 3, 0); X_STORE64(b, RSP, g_off(g, j->d), RAX); } }
                else { x_enc(b, 0, 1, 0, 0x8B, RAX, RCX, 2, ri, 3, 0); g_gp_set(g, j->d, RAX); }
                break; }
            case JO_STEL: {
                int ri = g_gp(g, j->b, RDX);
                if (k->nest) { x_enc(b, 0, 1, 0, 0x3B, R15, RBP, 1, OFF_LOGEND, 0, 0); g_jump(g, CC_AE, L_DEOPT); }   /* журнал полон — откат итерации */
                x_enc(b, 0, 1, 0, 0x3B, ri, RBP, 1, OFF_AN(j->a), 0, 0); g_jump(g, CC_AE, L_DEOPT);
                X_LOAD64(b, RCX, RBP, OFF_ARAW(j->a));
                /* rax = адрес элемента */
                if (j->g == AK_BOOL) { x_enc(b, 0, 1, 0, 0x8D, RAX, RCX, 2, ri, 0, 0); }
                else { x_enc(b, 0, 1, 0, 0x8D, RAX, RCX, 2, ri, 3, 0); }
                X_STORE64(b, R15, 0, RAX);                                  /* журнал: адрес */
                if (j->g == AK_BOOL) { x_enc(b, 0, 0, 1, 0xB6, RCX, RAX, 1, 0, 0, 0); X_STORE64(b, R15, 8, RCX); x_movi(b, RCX, 1); }
                else { X_LOAD64(b, RCX, RAX, 0); X_STORE64(b, R15, 8, RCX); x_movi(b, RCX, 8); }
                X_STORE64(b, R15, 16, RCX);
                x_alu_ri(b, 0, R15, 24);
                if (g_isf(g, j->d)) { if (g_inreg(g, j->d)) X_SD_ST(b, RAX, 0, g->loc[j->d]); else { X_LOAD64(b, RDX, RSP, g_off(g, j->d)); X_STORE64(b, RAX, 0, RDX); } }
                else {
                    int rv = g_gp(g, j->d, RDX);
                    if (j->g == AK_BOOL) { if (rv >= 4 && rv < 8) { X_MOVRR(b, RDX, rv); rv = RDX; } x_enc(b, 0, 0, 0, 0x88, rv, RAX, 1, 0, 0, 1); }
                    else X_STORE64(b, RAX, 0, rv);
                }
                break; }
            case JO_PUSH: {   /* a[len] = v; len++ — в журнал пишется старая длина; нет места → откат с why=1 */
                X_LOAD64(b, RDX, RBP, OFF_AN(j->a));
                x_enc(b, 0, 1, 0, 0x3B, RDX, RBP, 1, OFF_ACAP(j->a), 0, 0); g_jump(g, CC_AE, L_GROW);
                if (k->nest) { x_enc(b, 0, 1, 0, 0x3B, R15, RBP, 1, OFF_LOGEND, 0, 0); g_jump(g, CC_AE, L_DEOPT); }
                x_enc(b, 0, 1, 0, 0x8D, RAX, RBP, 1, OFF_AN(j->a), 0, 0);
                X_STORE64(b, R15, 0, RAX); X_STORE64(b, R15, 8, RDX); x_movi(b, RCX, 8); X_STORE64(b, R15, 16, RCX); x_alu_ri(b, 0, R15, 24);
                X_LOAD64(b, RCX, RBP, OFF_ARAW(j->a));
                x_enc(b, 0, 1, 0, 0x8D, RAX, RCX, 2, RDX, j->g == AK_BOOL ? 0 : 3, 0);   /* rax = адрес элемента */
                x_enc(b, 0, 1, 0, 0x83, 0, RBP, 1, OFF_AN(j->a), 0, 0); xb_b(b, 1);        /* add qword [an], 1 */
                if (g_isf(g, j->d)) { if (g_inreg(g, j->d)) X_SD_ST(b, RAX, 0, g->loc[j->d]); else { X_LOAD64(b, RDX, RSP, g_off(g, j->d)); X_STORE64(b, RAX, 0, RDX); } }
                else {
                    int rv = g_gp(g, j->d, RDX);
                    if (j->g == AK_BOOL) { if (rv >= 4 && rv < 8) { X_MOVRR(b, RDX, rv); rv = RDX; } x_enc(b, 0, 0, 0, 0x88, rv, RAX, 1, 0, 0, 1); }
                    else X_STORE64(b, RAX, 0, rv);
                }
                break; }
            case JO_STC: {
                X_LOAD64(b, RCX, RBP, OFF_CELL(j->d));
                if (g_isf(g, j->a)) { if (g_inreg(g, j->a)) X_SD_ST(b, RCX, 0, g->loc[j->a]); else { X_LOAD64(b, RAX, RSP, g_off(g, j->a)); X_STORE64(b, RCX, 0, RAX); } }
                else { int r = g_gp(g, j->a, RAX); if (k->fv[j->d].ty == JT_B) X_STORE32(b, RCX, 0, r); else X_STORE64(b, RCX, 0, r); }
                break; }
            case JO_MATH:
                g_x_to(g, j->a, 0); g_x_to(g, j->b, 1);
                x_movi(b, RAX, (int64_t)(uintptr_t)JIT_MATH[j->g]); xb_b(b, 0xFF); xb_b(b, 0xD0);   /* call rax */
                g_x_set(g, j->d, 0); break;
            case JO_CALLS: {
                static const int argr[5] = { RSI, RDX, RCX, R8, R9 };
                for (int q = 0; q < (int)j->imm && q < 5; q++) X_LOAD64(b, argr[q], RSP, g_off(g, j->a + q));
                xb_b(b, 0xE8); xb_32(b, (uint32_t)(g->bodypos - ((int)b->n + 4)));
                X_STORE64(b, RSP, g_off(g, j->d), RAX); break; }
            case JO_RET:
                if (g_isf(g, j->a) && g_inreg(g, j->a)) { X_SD_ST(b, RSP, 0, g->loc[j->a]); X_LOAD64(b, RAX, RSP, 0); }
                else g_gp_to(g, j->a, RAX);
                g_jump(g, -1, L_DONE); break;
            case JO_CONT: g_jump(g, -1, L_CONT); break;
            case JO_STOP: g_jump(g, -1, L_STOP); break;
        }
    }
    /* --- конец итерации и выходы --- */
    int pos_cont = 0, pos_done = 0, pos_stop = 0, pos_deopt = 0, pos_ret = 0, pos_grow = 0;
    if (k->fn) {
        pos_done = (int)b->n; x_alu_ri(b, 0, RSP, g->frame); xb_b(b, 0xC3);
        pos_cont = pos_stop = pos_done; pos_deopt = g->deoptpos;
    } else {
    pos_cont = (int)b->n;
    { int r = g_gp(g, 0, RAX); x_enc(b, 0, 1, 0, 0x03, r == RAX ? RAX : r, RBP, 1, OFF_STEP, 0, 0);   /* add i, [step] (в регистре или в rax) */
      if (!g_inreg(g, 0)) g_gp_set(g, 0, RAX);
      g_jump(g, CC_O, L_DONE); }
    { int at; xb_b(b, 0xE9); at = (int)b->n; xb_32(b, (uint32_t)(Lloop - (at + 4))); }
    pos_done = (int)b->n; x_movi(b, RAX, 0);
    int fx_ret1; x_jmp(b, &fx_ret1);
    pos_stop = (int)b->n; x_movi(b, RAX, 1);
    int fx_ret2; x_jmp(b, &fx_ret2);
    pos_grow = (int)b->n; x_movi(b, RAX, 1); X_STORE64(b, RBP, OFF_WHY, RAX);   /* дальше — обычный откат */
    pos_deopt = (int)b->n;
    if (k->nstore) {   /* откат журнала записей */
        X_LOAD64(b, RAX, RBP, OFF_LOGBASE);
        int Lrb = (int)b->n;
        X_ALU_RR(b, 0x3B, R15, RAX); { int fx; x_jcc(b, CC_BE, &fx);
        x_alu_ri(b, 5, R15, 24);
        X_LOAD64(b, RCX, R15, 0); X_LOAD64(b, RDX, R15, 8);
        x_enc(b, 0, 1, 0, 0x83, 7, R15, 1, 16, 0, 0); xb_b(b, 1);                   /* cmp qword [r15+16], 1 */
        { int f2; x_jcc(b, CC_NE, &f2);
          x_enc(b, 0, 0, 0, 0x88, RDX, RCX, 1, 0, 0, 1);                              /* mov [rcx], dl */
          { int at; xb_b(b, 0xE9); at = (int)b->n; xb_32(b, (uint32_t)(Lrb - (at + 4))); }
          { uint32_t d = (uint32_t)((int)b->n - (f2 + 4)); memcpy(b->p + f2, &d, 4); }
          X_STORE64(b, RCX, 0, RDX);
          { int at; xb_b(b, 0xE9); at = (int)b->n; xb_32(b, (uint32_t)(Lrb - (at + 4))); } }
        { uint32_t d = (uint32_t)((int)b->n - (fx + 4)); memcpy(b->p + fx, &d, 4); } }
    }
    { int r = g_gp(g, 0, RAX); X_STORE64(b, RBP, OFF_DEOPT, r); }
    x_movi(b, RAX, 2);
    pos_ret = (int)b->n;
    x_alu_ri(b, 0, RSP, g->frame);
    xb_b(b, 0x41); xb_b(b, 0x5F); xb_b(b, 0x41); xb_b(b, 0x5E); xb_b(b, 0x41); xb_b(b, 0x5D); xb_b(b, 0x41); xb_b(b, 0x5C);
    xb_b(b, 0x5D); xb_b(b, 0x5B); xb_b(b, 0xC3);
    { uint32_t d = (uint32_t)(pos_ret - (fx_ret1 + 4)); memcpy(b->p + fx_ret1, &d, 4); d = (uint32_t)(pos_ret - (fx_ret2 + 4)); memcpy(b->p + fx_ret2, &d, 4); }
    }
    /* --- разрешение переходов --- */
    for (int i = 0; i < g->nfx; i++) {
        int target = g->fx[i].lbl >= 0 ? g->lblpos[g->fx[i].lbl] : g->fx[i].lbl == L_DEOPT ? pos_deopt : g->fx[i].lbl == L_GROW ? pos_grow : g->fx[i].lbl == L_CONT ? pos_cont : g->fx[i].lbl == L_STOP ? pos_stop : pos_done;
        uint32_t d = (uint32_t)(target - (g->fx[i].at + 4)); memcpy(b->p + g->fx[i].at, &d, 4);
    }
    int ok = !b->err;
    if (ok) {
        size_t len = (b->n + 4095) & ~(size_t)4095;
        void *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m == MAP_FAILED) ok = 0;
        else {
            memcpy(m, b->p, b->n);
            if (mprotect(m, len, PROT_READ | PROT_EXEC) != 0) { munmap(m, len); ok = 0; }
            else { k->mc = (unsigned char *)m; k->mclen = b->n; }
        }
    }
    if (getenv("PRISM_JITDEBUG") && ok) fprintf(stderr, "[jit] native x86-64: %zu bytes\n", b->n);
    { const char *dd = getenv("PRISM_JITX64DUMP"); if (dd && ok) { static int dn; char fn[512]; snprintf(fn, sizeof fn, "%s/k%d.bin", dd, dn++); FILE *f = fopen(fn, "wb"); if (f) { fwrite(b->p, 1, b->n, f); fclose(f); } } }
    if (getenv("PRISM_JITDUMP") && ok) { FILE *f = fopen(getenv("PRISM_JITDUMP"), "wb"); if (f) { fwrite(b->p, 1, b->n, f); fclose(f); } }
    if (ok) jit_dump(k, b->p, b->n);
    free(b->p); free(g);
    return ok;
}
static int jit_native_run(JKern *k, JCtx *x) { return ((int (*)(JCtx *))(void *)k->mc)(x); }
static int jit_native_run_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res) {
    x->err = 0;
    int64_t r = ((int64_t (*)(JCtx *, int64_t, int64_t, int64_t, int64_t, int64_t))(void *)k->mc)(x, a[0], k->np > 1 ? a[1] : 0, k->np > 2 ? a[2] : 0, k->np > 3 ? a[3] : 0, k->np > 4 ? a[4] : 0);
    if (x->err) return 1;
    *res = r; return 0;
}
#endif
