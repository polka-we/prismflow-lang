#define malloc(n) gm_malloc(n)
#define calloc(a, b) gm_calloc(a, b)
#define realloc(p, n) gm_realloc(p, n)
#define free(p) gm_free(p)
/* ------------------------------------------------------------------------------------------------
   JIT для самых внутренних циклов `range(..):: i ...` с числовым телом.

   Тело цикла (AST) переводится в простой линейный код над «слотами» (int64: целые, double, логические) со строгим
   выводом типов. Переменные снаружи читаются в слоты при входе, а записанные — возвращаются в свои ячейки в конце
   каждой итерации. Всё, что может выйти за рамки быстрого пути (переполнение int, деление на ноль, индекс вне массива,
   другой тип переменной), — «деоптимизация»: итерация откатывается (ячейки ещё не тронуты, записи в массивы
   отменяются по журналу) и исполняется обычным интерпретатором, который выдаёт точный результат или ошибку.
   Исполняет код либо переносимый исполнитель на C (режим 1), либо машинный код (режим 2, если есть для платформы).
   ------------------------------------------------------------------------------------------------ */
enum { JT_I = 1, JT_F = 2, JT_B = 3, JT_C = 4 };   /* JT_C — код символа строки: только сравнение с литералом-символом */
enum { JO_CI, JO_CF, JO_MOV, JO_ADDI, JO_SUBI, JO_MULI, JO_MODI, JO_NEGI, JO_ADDF, JO_SUBF, JO_MULF, JO_DIVF, JO_NEGF,
       JO_I2F, JO_CMPI, JO_CMPF, JO_NOT, JO_XS, JO_RNGF, JO_F2I, JO_ROW, JO_NOP, JO_SQRT, JO_DIVI, JO_LDM, JO_ELV, JO_LEN, JO_JMP, JO_JT, JO_JF, JO_LBL, JO_LDEL, JO_STEL, JO_LDC, JO_STC, JO_CONT, JO_STOP, JO_CALLS, JO_RET, JO_MATH, JO_PUSH, JO_STREQ, JO_DEOPT };   /* CALLS d=результат, a=первый из imm подряд идущих слотов-аргументов; RET a — вернуть слот (только для функций целиком) */
#define JAK_STR 5   /* вид «массива» для строки только из ASCII: байты, элемент — код символа (JT_C) */
enum { JC_EQ, JC_NE, JC_LT, JC_GT, JC_LE, JC_GE };
#define JIT_MAXSL 400
#define JIT_MAXFV 24
#define JIT_MAXAR 16
#define JIT_MAXCODE 4000
typedef char jit_check_value_is_16_bytes[sizeof(Value) == 16 ? 1 : -1];   /* JO_ROW считает адрес строки как idx * 16 */
#define JIT_MAXG 12      /* вызываемые имена (подставляемые функции и встроенные) */
#define JIT_MAXINL 5     /* глубина подстановки */
#define JIT_MINTRIPS 32
#define JIT_LOGCAP 131072   /* записей журнала отката на итерацию внешнего цикла при вложенных циклах */
#define JIT_MAXNEST 3

typedef struct JI { uint8_t op, cc, ib, g; int d, a, b; int64_t imm; } JI;   /* g: для I2F — проверять |x| < 2^53 */
typedef struct JFV { Str *name, *fld; int ty, slot, written, wr, isarr, ak, aidx, src, rowk, spec, fresh, direct, oi, on; } JFV;   /* fresh: объект в переменной заменяется целиком (p := [..]); oi/on — номер поля и их число */   /* spec>0 — ячейка результата конвейера ctx->out[spec-1] */   /* rowk != 0: массив массивов, внутренние строки — компактные массивы этого вида */   /* src: 0 — окружение цикла, g+1 — окружение подставленной функции g */
typedef struct JBC { Env *e; unsigned gen, ep; Var *v; int cr, ok; } JBC;
typedef struct JKern {
    JI *code; int n, nslots, nlbl, *lblpos;
    JFV fv[JIT_MAXFV]; int nfv;
    Str *absent[8]; int absrc[8]; int nabs;
    Str *gname[JIT_MAXG]; Clause *gcl[JIT_MAXG]; int gsrc[JIT_MAXG], gnat[JIT_MAXG], ng; uint8_t gstg[JIT_MAXG];   /* gstg>0 — стадия конвейера номер gstg-1: функция берётся не по имени, а из цепочки */   /* вызываемые имена: должны при привязке находиться на тех же функциях */
    uint8_t apush[JIT_MAXAR]; int pipek;   /* apush[a]=1: в массив a пишется через += (JO_PUSH); pipek: ядро конвейера */
    int dline; const char *dname;   /* для --jit-dump: строка цикла и имя функции */
    int nrare, rline, rcline; const char *rwhy, *rfn; int64_t ndeopt, niters;   /* nrare: веток, которые выполняет только интерпретатор (JO_DEOPT) */
    int narr, nstore, nldc, iterk;   /* iterk: 0 — цикл по range, иначе вид массива, по которому идёт цикл (9 — массив строк-символов) */
    uint8_t *fuse;   /* fuse[i] = 1: CMPI в позиции i сливается со следующим JT/JF */
    int nest, logcap;   /* nest: в ядре есть вложенные циклы — журнал отката ограничен JIT_LOGCAP записями (переполнение — откат итерации) */
    int term;   /* терминал конвейера (JP_*), 0 — обычный цикл */
    int hascall;   /* есть вызовы libm: слоты только в сохраняемых регистрах/на стеке */
    int fn, np, rty, selfcalls, ncalls; uint8_t pty[8];   /* fn: ядро — целая рекурсивная функция (параметры — слоты 0..np-1, результат типа rty) */
    uint8_t sty[JIT_MAXSL];
    JBC bc[JIT_MAXG + 8 + JIT_MAXFV];   /* кэш поиска имён при привязке: то же окружение и та же эпоха имени — тот же результат */
    unsigned char *mc; size_t mclen; int mcstate;   /* машинный код (режим 2): mcstate 0 — не пробовали, 1 — есть, 2 — не вышло */
} JKern;
typedef struct JCtx {
    int64_t *cell[JIT_MAXFV];
    void *araw[JIT_MAXAR]; int64_t an[JIT_MAXAR]; int64_t acap[JIT_MAXAR];   /* acap — ёмкость буфера (для JO_PUSH) */
    int64_t start, end, step, deopt_i, why;   /* why=1: откат из-за нехватки ёмкости — вызывающий увеличивает буфер и входит снова */
    int64_t out[4];   /* результаты терминалов конвейера */
    void *aobj[JIT_MAXAR];   /* Arr *, к которому привязан массив (для JO_PUSH: длина и буфер возвращаются в Arr) */
    void *logbase, *logend;   /* журнал отката (в куче, на поток): ядро с записями берёт отсюда */
    int64_t savsp, err, stklim, depth, budget;   /* только для функций: savsp — стек при входе (для выхода из глубины), err — отказ, stklim — нижняя граница стека, depth/budget — учёт глубины в исполнителе на C */
} JCtx;

/* ---------------------------------------------------------------- компилятор */
/* ty==12: const-псевдоним строки массива строк (w = words[i]); slot = индекс «массива» с указателем и длиной строки */
typedef struct JScope { Str *name; int slot, ty, mut; Str *an; Env *ae; int asrc; } JScope;   /* ty==10: параметр — массив вызывающего (slot = индекс в k->fv; an/ae/asrc — исходное имя, окружение и источник для проверки записи) */
typedef struct JC {
    VM *vm; Env *fenv; JKern *k; Str *pname;
    int ok; const char *why;
    int line, why_line; const char *fname, *why_fn;   /* для --jit-why */
    uint8_t sty[JIT_MAXSL];
    JScope sc[64]; int nsc;
    int carr[8][4], ncarr;   /* константные строки литерального массива при развороте цикла: слоты элементов */
    int lend, lstop, nloop, inlloop[8];
    Clause *root; int rty, selfcalls;   /* компилируется целая функция root; её результат имеет тип rty */
    int src, inl, scbase, retslot, retlbl;   /* подстановка функций */
    Clause *stk[JIT_MAXINL]; int nstk;
    int novalok, callnv;   /* novalok: вызов стоит в позиции оператора — значение функции не нужно */
    JScope alv[8]; int hasal[8];   /* массивы-аргументы вызова, передаваемые в jc_inline */
    uint8_t ischv[JIT_MAXSL];   /* слот JT_C — элемент цикла по символам строки: -1 для многобайтного символа (ord откатывает итерацию) */
    uint8_t isasc[JIT_MAXSL];   /* слот JT_C — результат s[i] по ASCII-строке: код 0..127, можно сравнивать между собой */
    uint8_t isc[JIT_MAXSL];   /* слот JT_C — литерал-символ */
    struct { int out, idx, row; } rc[8]; int nrc;   /* уже вычисленные JO_ROW: (массив, индекс) → строка; сбрасывается меткой и записью в индекс */
} JC;

static void jc_fail(JC *c, const char *why) { if (c->ok) { c->ok = 0; c->why = why; c->why_line = c->line; c->why_fn = c->fname; } }
static int jc_slot(JC *c, int ty) {
    if (c->k->nslots >= JIT_MAXSL) { jc_fail(c, "too many slots"); return 0; }
    c->sty[c->k->nslots] = (uint8_t)ty; return c->k->nslots++;
}
static void jc_emit(JC *c, int op, int d, int a, int b, int64_t imm, int cc, int ib, int g) {
    if (c->k->n >= JIT_MAXCODE) { jc_fail(c, "body too large"); return; }
    if (op == JO_LBL) c->nrc = 0;
    else if (op != JO_JMP && op != JO_JT && op != JO_JF && op != JO_STEL && op != JO_PUSH && op != JO_STC && op != JO_ROW && op != JO_CONT && op != JO_STOP && op != JO_DEOPT)
        for (int q = 0; q < c->nrc; q++) if (c->rc[q].idx == d) c->rc[q--] = c->rc[--c->nrc];
    JI *i = &c->k->code[c->k->n++]; i->op = (uint8_t)op; i->d = d; i->a = a; i->b = b; i->imm = imm; i->cc = (uint8_t)cc; i->ib = (uint8_t)ib; i->g = (uint8_t)g;
}
static int jc_label(JC *c) { return c->k->nlbl++; }
static void jc_lbl(JC *c, int l) { jc_emit(c, JO_LBL, l, 0, 0, 0, 0, 0, 0); }

#define JIT_FMOD 9   /* номер fmod в JIT_MATH */
static int ak_ty(int ak) { return ak == JAK_STR ? JT_C : ak == AK_BOOL ? JT_B : ak == AK_INT ? JT_I : JT_F; }
static int vt_ty(VT t) { return t == T_INT ? JT_I : t == T_FLT ? JT_F : t == T_BOOL ? JT_B : 0; }

/* свободная переменная: из окружения замыкания. wr — её будут записывать. Возвращает индекс в k->fv или -1 */
static int jc_free2(JC *c, Str *name, Str *fld, int wr) {
    JKern *k = c->k; int idx = -1;
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].name == name && k->fv[i].fld == fld && k->fv[i].src == c->src) idx = i;
    int cr = 0; Var *v = env_find_o(c->fenv, name, &cr, c->vm->own);
    if (idx < 0) {
        if (!v) return -1;
        if (k->nfv >= JIT_MAXFV) { jc_fail(c, "too many outer variables"); return -1; }
        JFV *f = &k->fv[k->nfv]; memset(f, 0, sizeof *f); f->name = name; f->fld = fld; f->src = c->src;
        Value cur = v->v;
        if (fld) {   /* поле объекта в свободной переменной: ведёт себя как переменная (ячейка — само поле) */
            if (v->v.t != T_OBJ) { jc_fail(c, "member of a non-object"); return -1; }
            int fj = obj_find(v->v.u.o, fld); if (fj < 0) { jc_fail(c, "no such field"); return -1; }
            cur = v->v.u.o->v[fj];
        }
        if (cur.t == T_ARR) {
            Arr *oa = cur.u.a;
            if (!oa->kind) { if (!arr_try_compact(c->vm, oa) && oa->n > 0 && oa->g[0].t == T_ARR) for (int q = 0; q < oa->n && oa->g[q].t == T_ARR; q++) arr_try_compact(c->vm, oa->g[q].u.a); }
            int strrows = !oa->kind && oa->n > 0 && oa->g[0].t == T_STR && str_ascii(oa->g[0].u.s);   /* массив ASCII-строк: g[y][x] */
            if (!oa->kind && !strrows && !(oa->n > 0 && oa->g[0].t == T_ARR && oa->g[0].u.a->kind)) { jc_fail(c, "outer array is not compact"); return -1; }
            if (k->narr >= JIT_MAXAR) { jc_fail(c, "too many arrays"); return -1; }
            f->isarr = 1; f->ak = oa->kind; f->aidx = k->narr++;
            if (oa->kind) f->ty = ak_ty(f->ak); else f->rowk = strrows ? JAK_STR : oa->g[0].u.a->kind;
        } else if (cur.t == T_STR && !fld) {   /* строка только из ASCII — только чтение: s[i], len(s) */
            if (!str_ascii(cur.u.s)) { jc_fail(c, "string is not ASCII"); return -1; }
            if (k->narr >= JIT_MAXAR) { jc_fail(c, "too many arrays"); return -1; }
            f->isarr = 1; f->ak = JAK_STR; f->aidx = k->narr++; f->ty = JT_C;
        } else {
            f->ty = vt_ty(cur.t);
            if (!f->ty) { jc_fail(c, "outer variable is not a number"); return -1; }
            f->slot = jc_slot(c, f->ty);
        }
        idx = k->nfv++;
    }
    if (wr) {
        if (v && c->inl) { jc_fail(c, "function assigns an outer variable"); return -1; }
        if (!v || !v->mut || v->frozen || (cr & 1) || (v >= c->vm->globals->vars && v < c->vm->globals->vars + c->vm->globals->n)) { jc_fail(c, "assignment to a non-writable variable"); return -1; }
        k->fv[idx].wr = 1;
        if (!k->fv[idx].isarr) k->fv[idx].written = 1;
    }
    return idx;
}
static int jc_free(JC *c, Str *name, int wr) { return jc_free2(c, name, NULL, wr); }
static JScope *jc_local(JC *c, Str *name) { for (int i = c->nsc - 1; i >= c->scbase; i--) if (c->sc[i].name == name) return &c->sc[i]; return NULL; }
static void jc_absent(JC *c, Str *name) {
    JKern *k = c->k;
    for (int i = 0; i < k->nabs; i++) if (k->absent[i] == name && k->absrc[i] == c->src) return;
    if (k->nabs >= 8) { jc_fail(c, "too many local names"); return; }
    k->absrc[k->nabs] = c->src; k->absent[k->nabs++] = name;
}

static int jc_expr(JC *c, Node *n);
static int jc_call(JC *c, Node *n);
static int jc_val(JC *c, Node *n);
static int jc_match(JC *c, Node *n, int wantval);
static int jc_i2f(JC *c, int s, int guard) {
    if (c->sty[s] == JT_F) return s;
    int d = jc_slot(c, JT_F); jc_emit(c, JO_I2F, d, s, 0, 0, 0, 0, guard); return d;
}
/* бинарная операция над слотами a и b (если ib — b это непосредственное целое imm) */
static int jc_bin(JC *c, int op, int a, int b, int ib, int64_t imm) {
    int ta = c->sty[a], tb = ib ? JT_I : c->sty[b];
    if (!c->ok) return 0;
    if (ta == JT_C || tb == JT_C) {   /* символы: только == и != с литералом-символом */
        if (!(op == OP_EQ || op == OP_NE) || ta != tb || ib || !(c->isc[a] || c->isc[b] || (c->isasc[a] && c->isasc[b]))) { jc_fail(c, "unsupported operation on a character"); return 0; }
        int d = jc_slot(c, JT_B); jc_emit(c, JO_CMPI, d, a, b, 0, op - OP_EQ, 0, 0); return d;
    }
    if (op == OP_ADD || op == OP_SUB || op == OP_MUL) {
        if (ta == JT_B || tb == JT_B) { jc_fail(c, "arithmetic on bool"); return 0; }
        if (ta == JT_I && tb == JT_I) {
            int d = jc_slot(c, JT_I); jc_emit(c, op == OP_ADD ? JO_ADDI : op == OP_SUB ? JO_SUBI : JO_MULI, d, a, b, imm, 0, ib, 0); return d;
        }
        if (ib) { int t = jc_slot(c, JT_I); jc_emit(c, JO_CI, t, 0, 0, imm, 0, 0, 0); b = t; ib = 0; }
        a = jc_i2f(c, a, 1); b = jc_i2f(c, b, 1);
        int d = jc_slot(c, JT_F); jc_emit(c, op == OP_ADD ? JO_ADDF : op == OP_SUB ? JO_SUBF : JO_MULF, d, a, b, 0, 0, 0, 0); return d;
    }
    if (op == OP_DIV) {
        if (ta == JT_B || tb == JT_B) { jc_fail(c, "division of bool"); return 0; }
        if (ib) { int t = jc_slot(c, JT_I); jc_emit(c, JO_CI, t, 0, 0, imm, 0, 0, 0); b = t; ib = 0; }
        int guard = !(ta == JT_I && tb == JT_I);
        a = jc_i2f(c, a, guard); b = jc_i2f(c, b, guard);
        int d = jc_slot(c, JT_F); jc_emit(c, JO_DIVF, d, a, b, 0, 0, 0, 0); return d;
    }
    if (op == OP_MOD) {
        if (ta == JT_B || tb == JT_B) { jc_fail(c, "% of bool"); return 0; }
        if (ta != JT_I || tb != JT_I) {   /* дробный остаток: fmod со знаком делителя, как в интерпретаторе; делитель 0 — откат */
            if (ib) { int t = jc_slot(c, JT_I); jc_emit(c, JO_CI, t, 0, 0, imm, 0, 0, 0); b = t; ib = 0; }
            a = jc_i2f(c, a, 1); b = jc_i2f(c, b, 1);
            int z = jc_slot(c, JT_F), q = jc_slot(c, JT_B), l = jc_label(c), d = jc_slot(c, JT_F);
            jc_emit(c, JO_CF, z, 0, 0, 0, 0, 0, 0); jc_emit(c, JO_CMPF, q, b, z, 0, JC_EQ, 0, 0); jc_emit(c, JO_JF, q, 0, 0, l, 0, 0, 0);
            jc_emit(c, JO_DEOPT, 0, 0, 0, 0, 0, 0, 0); jc_lbl(c, l);
            c->k->hascall = 1; jc_emit(c, JO_MATH, d, a, b, 0, 0, 0, JIT_FMOD); return d;
        }
        if (ib && imm <= 0) { jc_fail(c, "% by non-positive constant"); return 0; }
        int d = jc_slot(c, JT_I); jc_emit(c, JO_MODI, d, a, b, imm, 0, ib, 0); return d;
    }
    if (op >= OP_EQ && op <= OP_GE) {
        int cc = op - OP_EQ;
        int d = jc_slot(c, JT_B);
        if (ta == JT_B || tb == JT_B) {
            if (ta != tb || cc > JC_NE) { jc_fail(c, "bad bool comparison"); return 0; }
            jc_emit(c, JO_CMPI, d, a, b, imm, cc, ib, 0); return d;
        }
        if (ta == JT_I && tb == JT_I) { jc_emit(c, JO_CMPI, d, a, b, imm, cc, ib, 0); return d; }
        if (ib) { int t = jc_slot(c, JT_I); jc_emit(c, JO_CI, t, 0, 0, imm, 0, 0, 0); b = t; ib = 0; }
        a = jc_i2f(c, a, 1); b = jc_i2f(c, b, 1);
        jc_emit(c, JO_CMPF, d, a, b, 0, cc, 0, 0); return d;
    }
    jc_fail(c, "unsupported operator"); return 0;
}
static int jc_arr_of(JC *c, Node *a, int wr, int row) {   /* индекс в k->fv массива-переменной */
    Str *fld = NULL;
    if (a->type == N_MEMBER && a->a->type == N_IDENT) { fld = a->name; a = a->a; }   /* p.xs[i] */
    if (a->type != N_IDENT) { jc_fail(c, "indexing a non-variable"); return -1; }
    JScope *al = jc_local(c, a->name);
    if (al && al->ty == 14) { jc_fail(c, "object used as an array"); return -1; }
    if (al && al->ty == 13) { jc_fail(c, "function used as an array"); return -1; }
    if (al && al->ty == 10 && !fld) {   /* параметр-массив: ссылка на массив вызывающего */
        int f = al->slot;
        if (wr && !c->k->fv[f].wr) {   /* проверка записи — в окружении вызывающего */
            Env *se = c->fenv; int ss = c->src, si = c->inl; c->fenv = al->ae; c->src = al->asrc; c->inl = 0;
            (void)jc_free2(c, al->an, NULL, 1);
            c->fenv = se; c->src = ss; c->inl = si; if (!c->ok) return -1;
        }
        if (wr && c->k->fv[f].ak == JAK_STR) { jc_fail(c, "string is read-only"); return -1; }
        if ((c->k->fv[f].rowk != 0) != row) { jc_fail(c, row ? "indexing twice a flat array" : "array of arrays used as a value"); return -1; }
        return f;
    }
    if (al || a->name == c->pname) { jc_fail(c, "indexing a scalar"); return -1; }
    int f = jc_free2(c, a->name, fld, wr);
    if (f < 0) { if (c->ok) jc_fail(c, "undefined array"); return -1; }
    if (!c->k->fv[f].isarr) { jc_fail(c, "indexing a scalar"); return -1; }
    if (wr && c->k->fv[f].ak == JAK_STR) { jc_fail(c, "string is read-only"); return -1; }
    if ((c->k->fv[f].rowk != 0) != row) { jc_fail(c, row ? "indexing twice a flat array" : "array of arrays used as a value"); return -1; }
    return f;
}
/* a[i] (строка массива массивов) → индекс в ctx->araw; код JO_ROW подставляет указатель и длину строки при каждом обращении */
static int jc_row(JC *c, Node *inner, int wr, int *rowk) {
    int f = jc_arr_of(c, inner->a, wr, 1); if (f < 0) return -1;
    int ix = jc_expr(c, inner->b); if (!c->ok) return -1;
    if (c->sty[ix] != JT_I) { jc_fail(c, "index must be int"); return -1; }
    JKern *k = c->k;
    if (k->narr >= JIT_MAXAR) { jc_fail(c, "too many arrays"); return -1; }
    *rowk = k->fv[f].rowk;
    for (int q = 0; q < c->nrc; q++) if (c->rc[q].out == k->fv[f].aidx && c->rc[q].idx == ix) return c->rc[q].row;
    int ra = k->narr++;
    jc_emit(c, JO_ROW, ra, ix, k->fv[f].aidx, 0, 0, 0, *rowk);
    if (c->nrc < 8) { c->rc[c->nrc].out = k->fv[f].aidx; c->rc[c->nrc].idx = ix; c->rc[c->nrc].row = ra; c->nrc++; }
    return ra;
}
/* e — «строка» массива ASCII-строк: псевдоним (ty 12) или words[i] */
static int jc_is_strrow(JC *c, Node *e) {
    if (e->type == N_IDENT) { JScope *l = jc_local(c, e->name); return l && l->ty == 12; }
    if (e->type != N_INDEX || e->a->type != N_IDENT) return 0;
    Str *nm = e->a->name; JScope *l = jc_local(c, nm);
    if (l) return l->ty == 10 && c->k->fv[l->slot].rowk == JAK_STR;
    if (nm == c->pname) return 0;
    int f = jc_free2(c, nm, NULL, 0); if (f < 0 || !c->ok) return 0;
    return c->k->fv[f].isarr && c->k->fv[f].rowk == JAK_STR;
}
static int jc_strrow_get(JC *c, Node *e) {
    if (e->type == N_IDENT) return jc_local(c, e->name)->slot;
    int rk; return jc_row(c, e, 0, &rk);
}
static int jc_expr(JC *c, Node *n) {
    if (!c->ok) return 0;
    switch (n->type) {
        case N_INT: { if (n->v.t != T_INT) { jc_fail(c, "big literal"); return 0; } int d = jc_slot(c, JT_I); jc_emit(c, JO_CI, d, 0, 0, n->v.u.i, 0, 0, 0); return d; }
        case N_FLT: {
            if (n->flag || n->v.t != T_FLT) { jc_fail(c, "decimal literal"); return 0; }
            int64_t bits; memcpy(&bits, &n->v.u.f, 8);
            int d = jc_slot(c, JT_F); jc_emit(c, JO_CF, d, 0, 0, bits, 0, 0, 0); return d;
        }
        case N_STR: {
            if (n->v.t != T_STR || n->v.u.s->len != 1 || (unsigned char)n->v.u.s->s[0] >= 128) { jc_fail(c, "string literal is not a single ASCII character"); return 0; }
            int d = jc_slot(c, JT_C); c->isc[d] = 1; jc_emit(c, JO_CI, d, 0, 0, (unsigned char)n->v.u.s->s[0], 0, 0, 0); return d;
        }
        case N_BOOL: { int d = jc_slot(c, JT_B); jc_emit(c, JO_CI, d, 0, 0, n->v.u.b ? 1 : 0, 0, 0, 0); return d; }
        case N_MEMBER: {
            if (n->a->type != N_IDENT) { jc_fail(c, "unsupported member access"); return 0; }
            JScope *ol = jc_local(c, n->a->name); int f;
            if (ol && ol->ty == 14) {
                Env *fe = c->fenv; int src = c->src; c->fenv = ol->ae; c->src = ol->asrc;
                f = jc_free2(c, ol->an, n->name, 0); c->fenv = fe; c->src = src;
            } else {
                if (ol || n->a->name == c->pname) { jc_fail(c, "unsupported member access"); return 0; }
                f = jc_free2(c, n->a->name, n->name, 0);
            }
            if (f < 0) { if (c->ok) jc_fail(c, "undefined object"); return 0; }
            if (c->k->fv[f].isarr) { jc_fail(c, "array used as a value"); return 0; }
            return c->k->fv[f].slot;
        }
        case N_IDENT: {
            JScope *l = jc_local(c, n->name); if (l) { if (l->ty == 14) { jc_fail(c, "object used as a value"); return 0; } if (l->ty == 13) { jc_fail(c, "function used as a value"); return 0; } if (l->ty == 10) { jc_fail(c, "array used as a value"); return 0; } if (l->ty == 9) { jc_fail(c, "constant array used as a value"); return 0; } if (l->ty == 12) { jc_fail(c, "string used as a value"); return 0; } return l->slot; }
            if (n->name == c->pname) return 0;
            int f = jc_free(c, n->name, 0);
            if (f < 0) { if (c->ok) jc_fail(c, "undefined name"); return 0; }
            if (c->k->fv[f].isarr) { jc_fail(c, "array used as a value"); return 0; }
            return c->k->fv[f].slot;
        }
        case N_UN: {
            int a = jc_expr(c, n->a); if (!c->ok) return 0;
            if (n->op == OP_NEG) {
                if (c->sty[a] == JT_I) { int d = jc_slot(c, JT_I); jc_emit(c, JO_NEGI, d, a, 0, 0, 0, 0, 0); return d; }
                if (c->sty[a] == JT_F) { int d = jc_slot(c, JT_F); jc_emit(c, JO_NEGF, d, a, 0, 0, 0, 0, 0); return d; }
                jc_fail(c, "negating a bool"); return 0;
            }
            if (n->op == OP_NOT && c->sty[a] == JT_B) { int d = jc_slot(c, JT_B); jc_emit(c, JO_NOT, d, a, 0, 0, 0, 0, 0); return d; }
            jc_fail(c, "unsupported unary operator"); return 0;
        }
        case N_BIN: {
            if (n->fold) {
                int cur = jc_expr(c, n->c);
                for (int i = 0; c->ok && i < n->n; i++) {
                    Node *lit = n->list[i];
                    if (lit->v.t != T_INT) { jc_fail(c, "folded literal"); return 0; }
                    cur = jc_bin(c, n->ops[i], cur, 0, 1, lit->v.u.i);
                }
                return cur;
            }
            if (n->op == OP_AND || n->op == OP_OR) {
                int a = jc_expr(c, n->a); if (!c->ok) return 0;
                if (c->sty[a] != JT_B) { jc_fail(c, "and/or needs bool"); return 0; }
                int d = jc_slot(c, JT_B), l = jc_label(c);
                jc_emit(c, JO_MOV, d, a, 0, 0, 0, 0, 0);
                jc_emit(c, n->op == OP_AND ? JO_JF : JO_JT, d, 0, 0, l, 0, 0, 0);
                int b = jc_expr(c, n->b); if (!c->ok) return 0;
                if (c->sty[b] != JT_B) { jc_fail(c, "and/or needs bool"); return 0; }
                jc_emit(c, JO_MOV, d, b, 0, 0, 0, 0, 0);
                jc_lbl(c, l); return d;
            }
            if ((n->op == OP_EQ || n->op == OP_NE) && ((n->b->type == N_STR && jc_is_strrow(c, n->a)) || (n->a->type == N_STR && jc_is_strrow(c, n->b)))) {
                Node *lit = n->b->type == N_STR ? n->b : n->a, *se = lit == n->b ? n->a : n->b;
                if (lit->v.t != T_STR) { jc_fail(c, "string literal"); return 0; }
                int row = jc_strrow_get(c, se); if (!c->ok || row < 0) return 0;
                int d = jc_slot(c, JT_B); jc_emit(c, JO_STREQ, d, row, 0, (int64_t)(intptr_t)lit->v.u.s, 0, 0, 0);
                if (n->op == OP_EQ) return d;
                int e2 = jc_slot(c, JT_B); jc_emit(c, JO_NOT, e2, d, 0, 0, 0, 0, 0); return e2;
            }
            if (n->op > OP_GE) { jc_fail(c, "unsupported operator"); return 0; }
            if (n->b->type == N_INT && n->b->v.t == T_INT && n->op != OP_DIV) {
                int a = jc_expr(c, n->a); if (!c->ok) return 0;
                if (c->sty[a] == JT_B) { jc_fail(c, "bool vs int"); return 0; }
                return jc_bin(c, n->op, a, 0, 1, n->b->v.u.i);
            }
            int a = jc_expr(c, n->a); int b = jc_expr(c, n->b);
            return jc_bin(c, n->op, a, b, 0, 0);
        }
        case N_INDEX: {
            int aidx, ty, ak;
            if (n->a->type == N_IDENT) {
                JScope *l = jc_local(c, n->a->name);
                if (l && l->ty == 12) {
                    int ix = jc_expr(c, n->b); if (!c->ok) return 0;
                    if (c->sty[ix] != JT_I) { jc_fail(c, "index must be int"); return 0; }
                    int d = jc_slot(c, JT_C); c->isasc[d] = 1;
                    jc_emit(c, JO_LDEL, d, l->slot, ix, 0, 0, 0, JAK_STR); return d;
                }
                if (l && l->ty == 9) {
                    Node *ib = n->b; int len = 0; while (len < 4 && c->carr[l->slot][len] >= 0) len++;
                    if (ib->type != N_INT || ib->v.t != T_INT || ib->v.u.i < 0 || ib->v.u.i >= len) { jc_fail(c, "index of a constant row"); return 0; }
                    return c->carr[l->slot][ib->v.u.i];
                }
            }
            if (n->a->type == N_INDEX) { int rk; aidx = jc_row(c, n->a, 0, &rk); if (aidx < 0) return 0; ak = rk; ty = ak_ty(rk); }
            else { int f = jc_arr_of(c, n->a, 0, 0); if (f < 0) return 0; aidx = c->k->fv[f].aidx; ty = c->k->fv[f].ty; ak = c->k->fv[f].ak; }
            int ix = jc_expr(c, n->b); if (!c->ok) return 0;
            if (c->sty[ix] != JT_I) { jc_fail(c, "index must be int"); return 0; }
            int d = jc_slot(c, ty); if (ak == JAK_STR) c->isasc[d] = 1;
            jc_emit(c, JO_LDEL, d, aidx, ix, 0, 0, 0, ak); return d;
        }
        case N_CALL: return jc_call(c, n);
        case N_MATCH: { int v = jc_val(c, n); if (c->ok && v < 0) jc_fail(c, "match without a value"); return v < 0 ? 0 : v; }
        case N_IS: { int v = jc_val(c, n); if (c->ok && v < 0) jc_fail(c, "is without a value"); return v < 0 ? 0 : v; }
        default: jc_fail(c, "this expression is not compiled (strings, arrays or objects are built here)"); return 0;
    }
}
static void jc_stmt(JC *c, Node *s);
static void jc_unroll(JC *c, Node *s);
static void jc_return(JC *c, Node *s);
static void jc_block(JC *c, Node **list, int n) {
    int mark = c->nsc;
    for (int i = 0; c->ok && i < n; i++) jc_stmt(c, list[i]);
    c->nsc = mark;
}
/* значение v типа vt присваивается переменной типа ty с операцией op (1 := , 2 += , 3 -= , 4 *= ); результат — слот нового значения */
static int jc_apply(JC *c, int op, int cur, int val, int ty) {
    if (op == 1) { if (c->sty[val] != ty) { jc_fail(c, "variable changes type"); return 0; } return val; }
    int r = jc_bin(c, op == 2 ? OP_ADD : op == 3 ? OP_SUB : OP_MUL, cur, val, 0, 0);
    if (!c->ok) return 0;
    if (c->sty[r] != ty) { jc_fail(c, "variable changes type"); return 0; }
    return r;
}
static void jc_objassign(JC *c, Str *name, Obj *o, Node *rhs);
static void jc_assign(JC *c, Node *s) {
    Node *t = s->a; int op = s->op;
    if (op < 0 || op > 4) { jc_fail(c, "unsupported assignment"); return; }
    if (t->type == N_IDENT) {
        Str *name = t->name;
        if (name == c->pname) { jc_fail(c, "assigning the loop variable"); return; }
        JScope *l = jc_local(c, name);
        if (op == 1 && !l) {
            int cr = 0; Var *ov = env_find_o(c->fenv, name, &cr, c->vm->own);
            if (ov && ov->v.t == T_OBJ) { jc_objassign(c, name, ov->v.u.o, s->b); return; }
        }
        if (op == 0 && !l && s->b->type == N_INDEX && jc_is_strrow(c, s->b)) {
            { int cr = 0; if (env_find_o(c->fenv, name, &cr, c->vm->own)) { jc_fail(c, "constant shadows an outer name"); return; } }
            jc_absent(c, name);
            if (c->nsc >= 64) { jc_fail(c, "too many locals"); return; }
            int row = jc_strrow_get(c, s->b); if (!c->ok || row < 0) return;
            c->sc[c->nsc].name = name; c->sc[c->nsc].slot = row; c->sc[c->nsc].ty = 12; c->sc[c->nsc].mut = 0; c->nsc++;
            return;
        }
        int v = jc_expr(c, s->b); if (!c->ok) return;
        if (c->sty[v] == JT_C) { jc_fail(c, "a character cannot be stored in a variable"); return; }
        if (op == 0) {
            if (l) { jc_fail(c, "redeclaration"); return; }
            { int cr = 0; if (env_find_o(c->fenv, name, &cr, c->vm->own)) { jc_fail(c, "constant shadows an outer name"); return; } }
            jc_absent(c, name);
            if (c->nsc >= 64) { jc_fail(c, "too many locals"); return; }
            int d = jc_slot(c, c->sty[v]); jc_emit(c, JO_MOV, d, v, 0, 0, 0, 0, 0);
            c->sc[c->nsc].name = name; c->sc[c->nsc].slot = d; c->sc[c->nsc].ty = c->sty[v]; c->sc[c->nsc].mut = 0; c->nsc++;
            return;
        }
        if (l) {
            if (!l->mut) { jc_fail(c, "assignment to a constant"); return; }
            int r = jc_apply(c, op, l->slot, v, l->ty); if (!c->ok) return;
            if (r != l->slot) jc_emit(c, JO_MOV, l->slot, r, 0, 0, 0, 0, 0);
            return;
        }
        int f = jc_free(c, name, 1);
        if (f < 0) {
            if (!c->ok) return;
            if (op != 1) { jc_fail(c, "undefined variable"); return; }
            jc_absent(c, name);
            if (c->nsc >= 64) { jc_fail(c, "too many locals"); return; }
            int d = jc_slot(c, c->sty[v]); jc_emit(c, JO_MOV, d, v, 0, 0, 0, 0, 0);
            c->sc[c->nsc].name = name; c->sc[c->nsc].slot = d; c->sc[c->nsc].ty = c->sty[v]; c->sc[c->nsc].mut = 1; c->nsc++;
            return;
        }
        JFV *fv = &c->k->fv[f];
        if (fv->isarr) {
            /* a += x — добавление в конец компактного массива (ёмкость проверяется в ядре; не хватило — откат итерации, вызывающий растит буфер) */
            if (op == 2 && !fv->rowk && (fv->ak == AK_INT || fv->ak == AK_FLT || fv->ak == AK_BOOL) && !c->inl && !c->k->pipek && !(c->k->iterk && fv->aidx == 0) && c->sty[v] == ak_ty(fv->ak)) {
                jc_emit(c, JO_PUSH, v, fv->aidx, 0, 0, 0, 0, fv->ak); c->k->nstore++; c->k->apush[fv->aidx] = 1; return;
            }
            jc_fail(c, "assigning an array variable"); return;
        }
        int r = jc_apply(c, op, fv->slot, v, fv->ty); if (!c->ok) return;
        if (r != fv->slot) jc_emit(c, JO_MOV, fv->slot, r, 0, 0, 0, 0, 0);
        return;
    }
    if (t->type == N_MEMBER && op >= 1 && t->a->type == N_IDENT) {
        if (jc_local(c, t->a->name) || t->a->name == c->pname) { jc_fail(c, "assignment to a member of a local"); return; }
        int v = jc_expr(c, s->b); if (!c->ok) return;
        if (c->sty[v] == JT_C) { jc_fail(c, "a character cannot be stored in a field"); return; }
        int f = jc_free2(c, t->a->name, t->name, 1);
        if (f < 0) { if (c->ok) jc_fail(c, "undefined object"); return; }
        JFV *fv = &c->k->fv[f];
        if (fv->isarr) { jc_fail(c, "assigning an array field"); return; }
        fv->direct = 1;
        for (int i = 0; i < c->k->nfv; i++) if (c->k->fv[i].fresh && c->k->fv[i].name == fv->name && c->k->fv[i].src == fv->src) { jc_fail(c, "object is both replaced and changed in place"); return; }
        int r = jc_apply(c, op, fv->slot, v, fv->ty); if (!c->ok) return;
        if (r != fv->slot) jc_emit(c, JO_MOV, fv->slot, r, 0, 0, 0, 0, 0);
        return;
    }
    if (t->type == N_INDEX && op >= 1) {
        { Node *bn = t->a->type == N_INDEX ? t->a->a : t->a; JScope *bl = bn->type == N_IDENT ? jc_local(c, bn->name) : NULL;
          if (c->inl && !(bl && bl->ty == 10)) { jc_fail(c, "function stores into an array"); return; } }
        int aidx, ty, ak;
        if (t->a->type == N_INDEX) { int rk; aidx = jc_row(c, t->a, 1, &rk); if (aidx < 0) return; ak = rk; ty = ak_ty(rk); }
        else { int f = jc_arr_of(c, t->a, 1, 0); if (f < 0) return; aidx = c->k->fv[f].aidx; ty = c->k->fv[f].ty; ak = c->k->fv[f].ak; }
        int ix = jc_expr(c, t->b); if (!c->ok) return;
        if (c->sty[ix] != JT_I) { jc_fail(c, "index must be int"); return; }
        int v = jc_expr(c, s->b); if (!c->ok) return;
        if (c->sty[v] == JT_C) { jc_fail(c, "a character cannot be stored in an array"); return; }
        int cur = 0;
        if (op != 1) { cur = jc_slot(c, ty); jc_emit(c, JO_LDEL, cur, aidx, ix, 0, 0, 0, ak); }
        int r = jc_apply(c, op, cur, v, ty); if (!c->ok) return;
        jc_emit(c, JO_STEL, r, aidx, ix, 0, 0, 0, ak); c->k->nstore++;
        return;
    }
    jc_fail(c, "unsupported assignment target");
}
/* Ветка, которую машинный код не умеет (строки, другой тип…), не отменяет весь цикл: вместо неё ставится выход.
   Итерация откатывается и целиком выполняется интерпретатором, потом цикл продолжается в машинном коде.
   Только в циклах: в ядрах-функциях и конвейерах отката итерации нет. */
static int jc_blockval(JC *c, Node **list, int n);
typedef struct JSnap { JC c; JKern k; } JSnap;
static int jc_rare_ok(const JC *c) { return !c->k->pipek && !c->k->fn && !c->root; }
static JSnap *jc_snap(const JC *c) { JSnap *s = (JSnap *)malloc(sizeof *s); if (s) { s->c = *c; s->k = *c->k; } return s; }
static void jc_back(JC *c, const JSnap *s) { *c->k = s->k; *c = s->c; }
static void jc_rare(JC *c, int line, const char *why, const char *fn, int cline) {
    JKern *k = c->k;
    if (!k->nrare++) { k->rline = line; k->rwhy = why; k->rfn = fn; k->rcline = cline; }
    jc_emit(c, JO_DEOPT, 0, 0, 0, 0, 0, 0, 0);
}
/* тело ветки: значение (слот) или -1. want != 0 — значение другого типа тоже уводит ветку в интерпретатор */
static int jc_arm(JC *c, Node *arm, int wantval, int want) {
    JSnap *s = jc_rare_ok(c) && c->ok ? jc_snap(c) : NULL;
    int line = arm->b && arm->b->line ? arm->b->line : arm->line, v = -1;
    c->line = line;
    if (wantval) v = arm->flag ? jc_blockval(c, arm->list, arm->n) : jc_val(c, arm->b);
    else if (arm->flag) jc_block(c, arm->list, arm->n); else jc_stmt(c, arm->b);
    if (s) {
        if (!c->ok) { const char *why = c->why, *fn = c->why_fn; int wl = c->why_line; jc_back(c, s); jc_rare(c, line, why, fn, wl); v = -1; }
        else if (want && v >= 0 && c->sty[v] != want) { jc_back(c, s); jc_rare(c, line, "value of a different type", c->fname, line); v = -1; }
        free(s);
    }
    return v;
}
static void jc_is(JC *c, Node *n) {
    int lend = jc_label(c);
    for (int i = 0; c->ok && i < n->n; i++) {
        Node *arm = n->list[i]; int lnext = -1;
        if (arm->a) {
            int cs = jc_expr(c, arm->a); if (!c->ok) return;
            if (c->sty[cs] != JT_B) { jc_fail(c, "is condition is not bool"); return; }
            lnext = jc_label(c); jc_emit(c, JO_JF, cs, 0, 0, lnext, 0, 0, 0);
        }
        (void)jc_arm(c, arm, 0, 0);
        if (!arm->a) { jc_lbl(c, lend); return; }
        jc_emit(c, JO_JMP, 0, 0, 0, lend, 0, 0, 0);
        jc_lbl(c, lnext);
    }
    jc_lbl(c, lend);
}

/* ---------------------------------------------------------------- подстановка функций */
static void jc_mov_ret(JC *c, int v) {   /* значение v — результат подставляемой функции */
    if (c->retslot < 0) c->retslot = jc_slot(c, c->sty[v]);
    else if (c->sty[v] != c->sty[c->retslot]) { jc_fail(c, "function returns different types"); return; }
    jc_emit(c, JO_MOV, c->retslot, v, 0, 0, 0, 0, 0);
}
static void jc_return(JC *c, Node *s) {
    if (!c->inl) { jc_fail(c, "return inside a loop"); return; }
    if (!s->a) { jc_fail(c, "return without a value"); return; }
    int v = jc_expr(c, s->a); if (!c->ok) return;
    jc_mov_ret(c, v); jc_emit(c, JO_JMP, 0, 0, 0, c->retlbl, 0, 0, 0);
}
/* значение блока: последний оператор даёт значение. -1 — значения нет (все пути уходят через return) */
static int jc_val_is(JC *c, Node *n, int want);
static int jc_blockval(JC *c, Node **list, int n) {
    int mark = c->nsc, v = -1;
    for (int i = 0; c->ok && i < n; i++) {
        if (i < n - 1) { jc_stmt(c, list[i]); continue; }
        v = jc_val(c, list[i]);
    }
    c->nsc = mark; return v;
}
static int jc_val(JC *c, Node *n) {
    if (!c->ok) return -1;
    if (n->type == N_RETURN) { jc_return(c, n); return -1; }
    if (n->type == N_MATCH) return jc_match(c, n, 1);
    if (n->type == N_ASSIGN || n->type == N_FOREACH) { jc_stmt(c, n); return -1; }   /* значение не берётся: годится только для вызова-оператора */
    if (n->type != N_IS) return jc_expr(c, n);
    JSnap *s = jc_rare_ok(c) ? jc_snap(c) : NULL;
    int v = jc_val_is(c, n, 0);
    if (s && !c->ok && !strcmp(c->why, "is arms differ in type")) {   /* типы веток разные: общий тип берём у else, остальные — в интерпретатор */
        jc_back(c, s);
        Node *last = n->n ? n->list[n->n - 1] : NULL; int want = 0;
        if (last && !last->a) { int t = last->flag ? jc_blockval(c, last->list, last->n) : jc_val(c, last->b); if (c->ok && t >= 0) want = c->sty[t]; jc_back(c, s); }
        v = jc_val_is(c, n, want);
    }
    free(s); return v;
}
static int jc_val_is(JC *c, Node *n, int want) {
    int rs = -1, lend = jc_label(c);
    if (want) rs = jc_slot(c, want);
    for (int i = 0; c->ok && i < n->n; i++) {
        Node *arm = n->list[i]; int lnext = -1;
        if (arm->a) {
            int cs = jc_expr(c, arm->a); if (!c->ok) return -1;
            if (c->sty[cs] != JT_B) { jc_fail(c, "is condition is not bool"); return -1; }
            lnext = jc_label(c); jc_emit(c, JO_JF, cs, 0, 0, lnext, 0, 0, 0);
        }
        int v = jc_arm(c, arm, 1, want);
        if (!c->ok) return -1;
        if (v >= 0) {
            if (rs < 0) rs = jc_slot(c, c->sty[v]); else if (c->sty[v] != c->sty[rs]) { jc_fail(c, "is arms differ in type"); return -1; }
            jc_emit(c, JO_MOV, rs, v, 0, 0, 0, 0, 0);
        }
        if (!arm->a) { jc_lbl(c, lend); return rs; }
        jc_emit(c, JO_JMP, 0, 0, 0, lend, 0, 0, 0);
        jc_lbl(c, lnext);
    }
    jc_fail(c, "is without else in a value position"); return -1;
}
/* match: цепочка сравнений subject с образцами-выражениями; значение — если wantval */
static int jc_match(JC *c, Node *n, int wantval) {
    int subj = jc_expr(c, n->a); if (!c->ok) return -1;
    int ts = c->sty[subj], mark = c->nsc;
    if (c->nsc >= 64) { jc_fail(c, "too many locals"); return -1; }
    c->sc[c->nsc].name = S(c->vm, "$subject"); c->sc[c->nsc].slot = subj; c->sc[c->nsc].ty = ts; c->sc[c->nsc].mut = 0; c->nsc++;
    int rs = -1, lend = jc_label(c);
    for (int i = 0; c->ok && i < n->n; i++) {
        Node *arm = n->list[i]; int lnext = -1;
        if (arm->c) { jc_fail(c, "match guard"); break; }
        if (arm->op == 1) { jc_fail(c, "match pattern"); break; }
        if (arm->op == 0) {
            int es = jc_expr(c, arm->a); if (!c->ok) break;
            int cond = es;
            if (c->sty[es] != JT_B) {
                if (c->sty[es] != ts) { jc_fail(c, "match pattern type differs"); break; }
                cond = jc_slot(c, JT_B);
                if (ts == JT_C) { if (!c->isc[es]) { jc_fail(c, "match pattern is not a character literal"); break; } jc_emit(c, JO_CMPI, cond, subj, es, 0, JC_EQ, 0, 0); }
                else if (ts == JT_F) jc_emit(c, JO_CMPF, cond, subj, es, 0, JC_EQ, 0, 0);
                else jc_emit(c, JO_CMPI, cond, subj, es, 0, JC_EQ, 0, 0);
            }
            lnext = jc_label(c); jc_emit(c, JO_JF, cond, 0, 0, lnext, 0, 0, 0);
        }
        if (wantval) {
            int v = arm->flag ? jc_blockval(c, arm->list, arm->n) : jc_val(c, arm->b);
            if (!c->ok) break;
            if (v >= 0) {
                if (rs < 0) rs = jc_slot(c, c->sty[v]); else if (c->sty[v] != c->sty[rs]) { jc_fail(c, "match arms differ in type"); break; }
                jc_emit(c, JO_MOV, rs, v, 0, 0, 0, 0, 0);
            }
        } else (void)jc_arm(c, arm, 0, 0);
        if (arm->op == 2) { jc_lbl(c, lend); c->nsc = mark; return rs; }
        jc_emit(c, JO_JMP, 0, 0, 0, lend, 0, 0, 0);
        jc_lbl(c, lnext);
    }
    c->nsc = mark;
    if (c->ok) jc_fail(c, "match without else");
    return -1;
}
static int jc_guard(JC *c, Str *name, Clause *cl, int nat) {
    JKern *k = c->k;
    for (int i = 0; i < k->ng; i++) if (k->gname[i] == name && k->gsrc[i] == c->src && k->gcl[i] == cl && k->gnat[i] == nat) return i;
    if (k->ng >= JIT_MAXG) { jc_fail(c, "too many called functions"); return 0; }
    k->gname[k->ng] = name; k->gcl[k->ng] = cl; k->gsrc[k->ng] = c->src; k->gnat[k->ng] = nat; return k->ng++;
}
static int jc_guard_stage(JC *c, int si, Clause *cl) {
    JKern *k = c->k;
    for (int i = 0; i < k->ng; i++) if (k->gstg[i] == si + 1) return i;
    if (k->ng >= JIT_MAXG) { jc_fail(c, "too many called functions"); return 0; }
    k->gname[k->ng] = NULL; k->gcl[k->ng] = cl; k->gsrc[k->ng] = 0; k->gnat[k->ng] = -1; k->gstg[k->ng] = (uint8_t)(si + 1); return k->ng++;
}
/* random(): xorshift64 состояние vm->rng живёт в ячейке-«переменной» без имени; запись откладывается до конца итерации */
static int jc_random(JC *c) {
    JKern *k = c->k; int idx = -1;
    if (c->root) { jc_fail(c, "random() in a recursive function"); return 0; }
    for (int i = 0; i < k->nfv; i++) if (!k->fv[i].name && !k->fv[i].spec) idx = i;
    if (idx < 0) {
        if (k->nfv >= JIT_MAXFV) { jc_fail(c, "too many outer variables"); return 0; }
        JFV *f = &k->fv[k->nfv]; memset(f, 0, sizeof *f); f->ty = JT_I; f->slot = jc_slot(c, JT_I); f->wr = f->written = 1; idx = k->nfv++;
    }
    int st = k->fv[idx].slot, r = jc_slot(c, JT_F);
    jc_emit(c, JO_XS, st, st, 0, 0, 0, 0, 0); jc_emit(c, JO_RNGF, r, st, 0, 0, 0, 0, 0);
    return r;
}
/* функции libm: JO_MATH d=a слот-результат, a/b — аргументы (у одноместных b=a), g — номер в JIT_MATH */
static double jm_sin(double x, double y) { (void)y; return sin(x); }
static double jm_cos(double x, double y) { (void)y; return cos(x); }
static double jm_tan(double x, double y) { (void)y; return tan(x); }
static double jm_atan(double x, double y) { (void)y; return atan(x); }
static double jm_exp(double x, double y) { (void)y; return exp(x); }
static double jm_log2(double x, double y) { (void)y; return log2(x); }
static double jm_log10(double x, double y) { (void)y; return log10(x); }
static double jm_log(double x, double y) { (void)y; return log(x); }
static double jm_atan2(double x, double y) { return atan2(x, y); }
static double jm_fmod(double x, double y) { double r = fmod(x, y); if (r != 0 && ((r < 0) != (y < 0))) r += y; return r; }
static double (*const JIT_MATH[])(double, double) = { jm_sin, jm_cos, jm_tan, jm_atan, jm_exp, jm_log2, jm_log10, jm_log, jm_atan2, jm_fmod };
static const char *const JIT_MNAME[] = { "sin", "cos", "tan", "atan", "exp", "log2", "log10", "log", "atan2" };
#define JIT_NMATH 9
static int jc_native(JC *c, Node *n, int nat) {
    const char *nm = NATNAMES[nat] ? NATNAMES[nat] : "";
    int isabs = !strcmp(nm, "abs"), ismin = !strcmp(nm, "min"), ismax = !strcmp(nm, "max"), isrnd = !strcmp(nm, "random");
    int issq = !strcmp(nm, "sqrt"), isfl = !strcmp(nm, "floor"), isce = !strcmp(nm, "ceil"), isro = !strcmp(nm, "round"), isdv = !strcmp(nm, "div"), isln = !strcmp(nm, "len") || !strcmp(nm, "#"), isord = !strcmp(nm, "ord");
    for (int mi = 0; mi < JIT_NMATH; mi++) if (!strcmp(nm, JIT_MNAME[mi])) {
        int two = mi == 8, lg = mi == 7 && n->n == 2;
        if (n->n != (two || lg ? 2 : 1)) { jc_fail(c, "math function arguments"); return 0; }
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
        int b = two || lg ? jc_expr(c, n->list[1]) : a; if (!c->ok) return 0;
        if ((c->sty[a] != JT_I && c->sty[a] != JT_F) || (c->sty[b] != JT_I && c->sty[b] != JT_F)) { jc_fail(c, "math function argument types"); return 0; }
        int fa = jc_i2f(c, a, 1), fb = two ? jc_i2f(c, b, 1) : fa, d = jc_slot(c, JT_F);
        c->k->hascall = 1;
        jc_emit(c, JO_MATH, d, fa, fb, 0, 0, 0, (uint8_t)mi);
        if (lg) { int fl = jc_i2f(c, b, 1), d2 = jc_slot(c, JT_F), q = jc_slot(c, JT_F); jc_emit(c, JO_MATH, d2, fl, fl, 0, 0, 0, 7); jc_emit(c, JO_DIVF, q, d, d2, 0, 0, 0, 0); return q; }
        return d;
    }
    if (isord && n->n == 1) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
        if (c->sty[a] == JT_C && c->ischv[a]) {   /* код -1 (многобайтный символ) → откат: делитель ev+1 = 0 */
            int one = jc_slot(c, JT_I); jc_emit(c, JO_CI, one, 0, 0, 1, 0, 0, 0);
            int ai = jc_slot(c, JT_I); jc_emit(c, JO_MOV, ai, a, 0, 0, 0, 0, 0);
            int t1 = jc_bin(c, OP_ADD, ai, 0, 1, 1); if (!c->ok) return 0;
            int chk = jc_slot(c, JT_I); jc_emit(c, JO_DIVI, chk, one, t1, 0, 0, 0, 0);
        } else
        if (c->sty[a] != JT_C || !(c->isasc[a] || c->isc[a])) { jc_fail(c, "ord needs an ASCII character"); return 0; }
        int d = jc_slot(c, JT_I); jc_emit(c, JO_MOV, d, a, 0, 0, 0, 0, 0); return d;
    }
    if (isln && n->n == 1) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        Node *an = n->list[0]; int aidx;
        if (an->type == N_IDENT && jc_local(c, an->name) && jc_local(c, an->name)->ty == 12) aidx = jc_local(c, an->name)->slot;
        else if (an->type == N_INDEX) { int rk; aidx = jc_row(c, an, 0, &rk); if (aidx < 0) return 0; }
        else { int f = jc_arr_of(c, an, 0, 0); if (f < 0) return 0; aidx = c->k->fv[f].aidx; }
        int d = jc_slot(c, JT_I); jc_emit(c, JO_LEN, d, aidx, 0, 0, 0, 0, 0); return d;
    }
    if ((issq || isfl || isce || isro) && n->n == 1) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
        int ty = c->sty[a];
        if (ty == JT_B || ty == JT_C) { jc_fail(c, "builtin argument types"); return 0; }
        if (issq) { int x = jc_i2f(c, a, 1), d = jc_slot(c, JT_F); jc_emit(c, JO_SQRT, d, x, 0, 0, 0, 0, 0); return d; }
        if (ty == JT_I) return a;                         /* floor/ceil/round целого — оно же */
        if (isro) { int h = jc_slot(c, JT_F); jc_emit(c, JO_CF, h, 0, 0, (int64_t)0x3FE0000000000000LL, 0, 0, 0); int y = jc_slot(c, JT_F); jc_emit(c, JO_ADDF, y, a, h, 0, 0, 0, 0); a = y; }
        int i = jc_slot(c, JT_I); jc_emit(c, JO_F2I, i, a, 0, 0, 0, 0, 0);
        int f = jc_i2f(c, i, 1), t = jc_slot(c, JT_B), l1 = jc_label(c), r = jc_slot(c, JT_I);
        jc_emit(c, JO_MOV, r, i, 0, 0, 0, 0, 0);
        jc_emit(c, JO_CMPF, t, isce ? a : f, isce ? f : a, 0, JC_GT, 0, 0);     /* floor: f > x → i-1;  ceil: x > f → i+1 */
        jc_emit(c, JO_JF, t, 0, 0, l1, 0, 0, 0);
        jc_emit(c, isce ? JO_ADDI : JO_SUBI, r, i, 0, 1, 0, 1, 0);
        jc_lbl(c, l1); return r;
    }
    if (isdv && n->n == 2) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
        int b = jc_expr(c, n->list[1]); if (!c->ok) return 0;
        if (c->sty[a] != JT_I || c->sty[b] != JT_I) { jc_fail(c, "div needs ints"); return 0; }
        int d = jc_slot(c, JT_I); jc_emit(c, JO_DIVI, d, a, b, 0, 0, 0, 0); return d;
    }
    int isint = !strcmp(nm, "int"), isflt = !strcmp(nm, "float");
    if ((isint || isflt) && n->n == 1) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
        int ty = c->sty[a];
        if (ty == JT_B) { jc_fail(c, "int/float of a bool"); return 0; }
        if (isint) { if (ty == JT_I) return a; int d = jc_slot(c, JT_I); jc_emit(c, JO_F2I, d, a, 0, 0, 0, 0, 0); return d; }
        return jc_i2f(c, a, 1);
    }
    if (isrnd && n->n == 0) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        return jc_random(c);
    }
    if (!(isabs && n->n == 1) && !((ismin || ismax) && n->n == 2)) { static char why[96]; snprintf(why, sizeof why, "unsupported builtin call: %s", nm); jc_fail(c, why); return 0; }
    int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
    int b = n->n == 2 ? jc_expr(c, n->list[1]) : 0; if (!c->ok) return 0;
    int ty = c->sty[a];
    if (ty == JT_B || (n->n == 2 && c->sty[b] != ty)) { jc_fail(c, "builtin argument types"); return 0; }
    int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
    int r = jc_slot(c, ty), l1 = jc_label(c), l2 = jc_label(c), t = jc_slot(c, JT_B);
    if (isabs) {
        if (ty == JT_I) {
            jc_emit(c, JO_CMPI, t, a, 0, 0, JC_LT, 1, 0); jc_emit(c, JO_JF, t, 0, 0, l1, 0, 0, 0);
            jc_emit(c, JO_NEGI, r, a, 0, 0, 0, 0, 0); jc_emit(c, JO_JMP, 0, 0, 0, l2, 0, 0, 0);
            jc_lbl(c, l1); jc_emit(c, JO_MOV, r, a, 0, 0, 0, 0, 0); jc_lbl(c, l2);
        } else {
            int z = jc_slot(c, JT_F); jc_emit(c, JO_CF, z, 0, 0, 0, 0, 0, 0);
            jc_emit(c, JO_CMPF, t, a, z, 0, JC_LT, 0, 0); jc_emit(c, JO_JF, t, 0, 0, l1, 0, 0, 0);
            jc_emit(c, JO_NEGF, r, a, 0, 0, 0, 0, 0); jc_emit(c, JO_JMP, 0, 0, 0, l2, 0, 0, 0);
            jc_lbl(c, l1); jc_emit(c, JO_ADDF, r, a, z, 0, 0, 0, 0); jc_lbl(c, l2);   /* x + 0.0: -0.0 → 0.0, как fabs */
        }
        return r;
    }
    /* min: b < a ? b : a;  max: b > a ? b : a */
    jc_emit(c, ty == JT_I ? JO_CMPI : JO_CMPF, t, b, a, 0, ismin ? JC_LT : JC_GT, 0, 0);
    jc_emit(c, JO_JF, t, 0, 0, l1, 0, 0, 0);
    jc_emit(c, JO_MOV, r, b, 0, 0, 0, 0, 0); jc_emit(c, JO_JMP, 0, 0, 0, l2, 0, 0, 0);
    jc_lbl(c, l1); jc_emit(c, JO_MOV, r, a, 0, 0, 0, 0, 0); jc_lbl(c, l2);
    return r;
}
static int jc_inline(JC *c, Fn *f, Clause *cl, int gid, const int *as);
static int jc_call(JC *c, Node *n) {
    Node *cal = n->a; int nvflag = c->novalok; c->novalok = 0;
    if (cal->type != N_IDENT) { jc_fail(c, "call of a non-name"); return 0; }
    Str *name = cal->name;
    JScope *fl = jc_local(c, name); Env *cenv = c->fenv; int csrc = c->src;
    if (fl && fl->ty == 13) { name = fl->an; cenv = fl->ae; csrc = fl->asrc; }   /* вызов параметра-функции: та, что передал вызывающий */
    else if (fl || name == c->pname) { jc_fail(c, "call of a local"); return 0; }
    int cr = 0; Var *v = env_find_o(cenv, name, &cr, c->vm->own);
    if (!v) { jc_fail(c, "call of an undefined name"); return 0; }
    if (v->v.t == T_NAT) { if (fl) { jc_fail(c, "builtin passed as an argument"); return 0; } return jc_native(c, n, v->v.u.nat); }
    if (v->v.t != T_FN) { jc_fail(c, "call of a non-function"); return 0; }
    Fn *f = v->v.u.fn;
    if (f->target || !(f->onlysyn || (!f->multi && f->ncl == 1))) { jc_fail(c, "call of a bound/multi-clause function"); return 0; }
    Clause *cl = &f->cl[0];
    if (!cl->simple) clause_classify(cl);
    if (cl->simple != 1 || cl->async) { jc_fail(c, "call of an unsupported function"); return 0; }
    if (n->n != cl->np) { jc_fail(c, "argument count differs"); return 0; }
    if (cl == c->root) {   /* рекурсивный вызов компилируемой функции */
        if (c->nstk) { jc_fail(c, "recursive function"); return 0; }
        int ra[8];
        for (int i = 0; i < n->n; i++) { ra[i] = jc_expr(c, n->list[i]); if (!c->ok) return 0; if (c->sty[ra[i]] != c->k->pty[i]) { jc_fail(c, "recursive call changes an argument type"); return 0; } }
        int base = -1;
        for (int i = 0; i < n->n; i++) { int d = jc_slot(c, c->k->pty[i]); if (i == 0) base = d; jc_emit(c, JO_MOV, d, ra[i], 0, 0, 0, 0, 0); }
        int res = jc_slot(c, c->rty); jc_emit(c, JO_CALLS, res, base, 0, n->n, 0, 0, 0); c->selfcalls++;
        return c->ok ? res : 0;
    }
    for (int i = 0; i < c->nstk; i++) if (c->stk[i] == cl) { jc_fail(c, "recursive function"); return 0; }
    if (c->nstk >= JIT_MAXINL) { jc_fail(c, "calls nested too deep"); return 0; }
    int as[8]; JScope alv[8]; int hasal[8]; memset(hasal, 0, sizeof hasal);
    for (int i = 0; i < n->n; i++) {
        Node *an = n->list[i];
        if (an->type == N_IDENT) {   /* массив (или ASCII-строка) переменной передаётся по ссылке */
            JScope *l = jc_local(c, an->name);
            if (l && (l->ty == 10 || l->ty == 13 || l->ty == 14)) { alv[i] = *l; hasal[i] = 1; as[i] = 0; continue; }
            if (!l && an->name != c->pname) {
                int cr2 = 0; Var *av = env_find_o(c->fenv, an->name, &cr2, c->vm->own);
                if (av && av->v.t == T_OBJ) {   /* объект передаётся по имени: p.x в теле — поле объекта вызывающего */
                    JScope *a4 = &alv[i]; memset(a4, 0, sizeof *a4); a4->ty = 14; a4->an = an->name; a4->ae = c->fenv; a4->asrc = c->src; hasal[i] = 1; as[i] = 0; continue;
                }
                if (av && av->v.t == T_FN) {   /* функция передаётся по имени: в теле вызов параметра подставляет именно её */
                    JScope *a3 = &alv[i]; memset(a3, 0, sizeof *a3); a3->ty = 13; a3->an = an->name; a3->ae = c->fenv; a3->asrc = c->src; hasal[i] = 1; as[i] = 0; continue;
                }
                if (av && (av->v.t == T_ARR || av->v.t == T_STR)) {
                    int fi = jc_free2(c, an->name, NULL, 0); if (!c->ok) return 0;
                    if (fi < 0 || !c->k->fv[fi].isarr) { jc_fail(c, "argument is not an array"); return 0; }
                    JScope *a2 = &alv[i]; memset(a2, 0, sizeof *a2); a2->ty = 10; a2->slot = fi; a2->an = an->name; a2->ae = c->fenv; a2->asrc = c->src; hasal[i] = 1; as[i] = 0; continue;
                }
            }
        }
        as[i] = jc_expr(c, an); if (!c->ok) return 0;
    }
    int src0 = c->src; c->src = csrc; int gid = jc_guard(c, name, cl, -1); c->src = src0; if (!c->ok) return 0;
    memcpy(c->alv, alv, sizeof alv); memcpy(c->hasal, hasal, sizeof hasal);
    c->callnv = nvflag;
    return jc_inline(c, f, cl, gid, as);
}
/* подстановка тела функции f (одна клауза cl) в место вызова; гарды gid уже заведены, аргументы — слоты as */
static int jc_inline(JC *c, Fn *f, Clause *cl, int gid, const int *as) {
    /* состояние вызывающего */
    Env *sfenv = c->fenv; Str *spn = c->pname; int ssb = c->scbase, ssrc = c->src, sret = c->retslot, sretl = c->retlbl, sl = c->lend, sst = c->lstop, snsc = c->nsc;
    const char *sfn = c->fname; int sline = c->line; c->fname = f->name ? f->name->s : sfn;
    c->fenv = f->env; c->pname = NULL; c->scbase = c->nsc; c->src = gid + 1; c->inlloop[c->inl & 7] = c->nloop; c->inl++; c->stk[c->nstk++] = cl;
    int nvok = c->callnv; c->callnv = 0;
    JScope alc[8]; int hac[8]; memcpy(alc, c->alv, sizeof alc); memcpy(hac, c->hasal, sizeof hac); memset(c->hasal, 0, sizeof c->hasal);
    for (int i = 0; c->ok && i < cl->np; i++) {
        if (c->nsc >= 64) { jc_fail(c, "too many locals"); break; }
        if (hac[i]) { alc[i].name = cl->params[i]->name; c->sc[c->nsc++] = alc[i]; continue; }
        int d = jc_slot(c, c->sty[as[i]]); jc_emit(c, JO_MOV, d, as[i], 0, 0, 0, 0, 0);
        c->sc[c->nsc].name = cl->params[i]->name; c->sc[c->nsc].slot = d; c->sc[c->nsc].ty = c->sty[as[i]]; c->sc[c->nsc].mut = 1; c->nsc++;
    }
    c->retslot = -1; c->retlbl = jc_label(c);
    int val = -1;
    if (c->ok) {
        if (cl->isBlock) val = jc_blockval(c, cl->body, cl->nbody); else if (cl->expr) val = jc_val(c, cl->expr); else jc_fail(c, "empty function");
    }
    if (c->ok && val >= 0) jc_mov_ret(c, val);
    if (c->ok) { jc_lbl(c, c->retlbl); if (c->retslot < 0) { if (nvok) { int z = jc_slot(c, JT_I); jc_emit(c, JO_CI, z, 0, 0, 0, 0, 0, 0); c->retslot = z; } else jc_fail(c, "function returns no value"); } }
    int res = c->retslot;
    c->fname = sfn; c->line = sline;
    c->nstk--; c->inl--; c->fenv = sfenv; c->pname = spn; c->scbase = ssb; c->src = ssrc; c->retslot = sret; c->retlbl = sretl; c->lend = sl; c->lstop = sst; c->nsc = snsc;
    return c->ok ? res : 0;
}
/* выполняется ли следующая команда ядра на каждом проходе: перед ней нет прыжка за это место и нет stop/next */
static int jc_unconditional(const JC *c) {
    const JKern *k = c->k;
    for (int i = 0; i < k->n; i++) {
        int op = k->code[i].op;
        if (op == JO_STOP || op == JO_CONT) return 0;
        if (op != JO_JMP && op != JO_JT && op != JO_JF) continue;
        int seen = 0; for (int q = 0; q < k->n; q++) if (k->code[q].op == JO_LBL && k->code[q].d == (int)k->code[i].imm) { seen = 1; break; }
        if (!seen) return 0;
    }
    return 1;
}
/* p := [x: .., y: ..] или p := f(p) с таким же набором числовых полей: объект «раскладывается» по полям.
   При входе в ядро переменная получает свою копию объекта, дальше поля пишутся в неё — без выделения на каждом проходе */
static void jc_objassign(JC *c, Str *name, Obj *o, Node *rhs) {
    JKern *k = c->k;
    if (o->type || o->dirty || o->w || o->n < 1 || o->n > 8) { jc_fail(c, "unsupported object"); return; }
    for (int i = 0; i < o->n; i++) if (!vt_ty(o->v[i].t)) { jc_fail(c, "object field is not a number"); return; }
    Env *sfenv = c->fenv; Str *spn = c->pname; int ssb = c->scbase, ssrc = c->src, sret = c->retslot, sretl = c->retlbl, snsc = c->nsc, sinl = c->inl, sstk = c->nstk;
    Node *lit = rhs;
    if (rhs->type == N_CALL) {   /* функция, тело которой заканчивается литералом объекта */
        if (rhs->a->type != N_IDENT || jc_local(c, rhs->a->name) || rhs->a->name == c->pname) { jc_fail(c, "unsupported object value"); return; }
        int cr = 0; Var *v = env_find_o(c->fenv, rhs->a->name, &cr, c->vm->own);
        if (!v || v->v.t != T_FN) { jc_fail(c, "unsupported object value"); return; }
        Fn *f = v->v.u.fn;
        if (f->target || !(f->onlysyn || (!f->multi && f->ncl == 1))) { jc_fail(c, "call of a bound/multi-clause function"); return; }
        Clause *cl = &f->cl[0];
        if (!cl->simple) clause_classify(cl);
        if (cl->simple != 1 || cl->async || rhs->n != cl->np || c->nstk >= JIT_MAXINL) { jc_fail(c, "call of an unsupported function"); return; }
        lit = cl->isBlock ? (cl->nbody > 0 ? cl->body[cl->nbody - 1] : NULL) : cl->expr;
        if (!lit || lit->type != N_OBJ) { jc_fail(c, "function does not end with an object"); return; }
        JScope par[8];
        for (int i = 0; i < rhs->n; i++) {
            Node *an = rhs->list[i]; JScope *a = &par[i]; memset(a, 0, sizeof *a); a->mut = 0;
            if (an->type == N_IDENT && !jc_local(c, an->name)) {
                int cr2 = 0; Var *av = env_find_o(c->fenv, an->name, &cr2, c->vm->own);
                if (av && av->v.t == T_OBJ) { a->ty = 14; a->an = an->name; a->ae = c->fenv; a->asrc = c->src; continue; }
            }
            int val = jc_expr(c, an); if (!c->ok) return;
            a->ty = c->sty[val]; a->slot = jc_slot(c, a->ty); a->mut = 1; jc_emit(c, JO_MOV, a->slot, val, 0, 0, 0, 0, 0);
        }
        int gid = jc_guard(c, rhs->a->name, cl, -1); if (!c->ok) return;
        c->fenv = f->env; c->pname = NULL; c->scbase = c->nsc; c->src = gid + 1; c->inlloop[c->inl & 7] = c->nloop; c->inl++; c->stk[c->nstk++] = cl;
        for (int i = 0; i < cl->np; i++) {
            if (c->nsc >= 64) { jc_fail(c, "too many locals"); break; }
            par[i].name = cl->params[i]->name; c->sc[c->nsc++] = par[i];
        }
        c->retslot = -1; c->retlbl = jc_label(c);
        if (cl->isBlock) for (int i = 0; c->ok && i < cl->nbody - 1; i++) jc_stmt(c, cl->body[i]);
        if (c->ok && c->retslot >= 0) jc_fail(c, "return inside a function that builds an object");
    } else if (rhs->type != N_OBJ) { jc_fail(c, "unsupported object value"); return; }
    int tmp[8];
    if (c->ok && lit->n != o->n) jc_fail(c, "object fields differ");
    for (int i = 0; c->ok && i < o->n; i++) {
        Node *p = lit->list[i];
        if (p->flag || p->name != o->k[i]) { jc_fail(c, "object fields differ"); break; }
        int v = jc_expr(c, p->a); if (!c->ok) break;
        if (c->sty[v] != vt_ty(o->v[i].t)) { jc_fail(c, "field changes type"); break; }
        tmp[i] = jc_slot(c, c->sty[v]); jc_emit(c, JO_MOV, tmp[i], v, 0, 0, 0, 0, 0);   /* все значения вычислены до первой записи */
    }
    c->fenv = sfenv; c->pname = spn; c->scbase = ssb; c->src = ssrc; c->retslot = sret; c->retlbl = sretl; c->nsc = snsc; c->inl = sinl; c->nstk = sstk;
    if (c->ok && !jc_unconditional(c)) jc_fail(c, "object is replaced only sometimes");
    for (int i = 0; c->ok && i < o->n; i++) {
        int f = jc_free2(c, name, o->k[i], 1); if (f < 0) { if (c->ok) jc_fail(c, "undefined object"); return; }
        JFV *fv = &k->fv[f];
        if (fv->isarr || fv->direct) { jc_fail(c, "object is both replaced and changed in place"); return; }
        fv->fresh = 1; fv->oi = i; fv->on = o->n;
        jc_emit(c, JO_MOV, fv->slot, tmp[i], 0, 0, 0, 0, 0);
    }
}
/* цикл по литеральному массиву целых или коротких массивов целых: тело подставляется по разу на элемент */
static int jc_constint(Node *e) { return (e->type == N_INT && e->v.t == T_INT) || (e->type == N_UN && e->op == OP_NEG && e->a->type == N_INT && e->a->v.t == T_INT); }
static void jc_unroll(JC *c, Node *s) {
    Node *src = s->a, *fn = s->b;
    if (!fn || fn->type != N_LAMBDA || fn->ncl != 1) { jc_fail(c, "inner loop body"); return; }
    Clause *cl = &fn->cl[0];
    if (!cl->simple) clause_classify(cl);
    if (cl->simple != 1 || cl->np != 1 || cl->async) { jc_fail(c, "unsupported inner loop body"); return; }
    int n = src->n, sub = 0;
    if (n < 1 || n > 16) { jc_fail(c, "literal array size"); return; }
    if (src->list[0]->type == N_ARR) { sub = src->list[0]->n; if (sub < 1 || sub > 4) { jc_fail(c, "literal row size"); return; } }
    for (int i = 0; i < n; i++) {
        Node *e = src->list[i];
        if (sub) { if (e->type != N_ARR || e->n != sub) { jc_fail(c, "literal rows differ"); return; } for (int j = 0; j < sub; j++) if (!jc_constint(e->list[j])) { jc_fail(c, "literal row element"); return; } }
        else if (!jc_constint(e)) { jc_fail(c, "literal array element"); return; }
    }
    int lout = jc_label(c), sl = c->lend, sst = c->lstop, mark = c->nsc, mc = c->ncarr;
    if (c->nsc >= 64 || (sub && c->ncarr >= 8)) { jc_fail(c, "too many locals"); return; }
    for (int i = 0; i < n && c->ok; i++) {
        int lcont = jc_label(c);
        if (sub) {
            for (int j = 0; j < 4; j++) c->carr[c->ncarr][j] = -1;
            for (int j = 0; j < sub; j++) { int v = jc_expr(c, src->list[i]->list[j]); if (!c->ok) return; c->carr[c->ncarr][j] = v; }
            c->sc[c->nsc].slot = c->ncarr; c->sc[c->nsc].ty = 9; c->ncarr++;
        } else { int v = jc_expr(c, src->list[i]); if (!c->ok) return; c->sc[c->nsc].slot = v; c->sc[c->nsc].ty = JT_I; }
        c->sc[c->nsc].name = cl->params[0]->name; c->sc[c->nsc].mut = 0; c->nsc++;
        c->lend = lcont; c->lstop = lout;
        if (cl->isBlock) jc_block(c, cl->body, cl->nbody); else if (cl->expr) jc_stmt(c, cl->expr);
        c->nsc = mark; c->ncarr = mc;
        jc_lbl(c, lcont);
    }
    c->lend = sl; c->lstop = sst;
    jc_lbl(c, lout);
}
static void jc_loop(JC *c, Node *s) {
    // циклы внутри встроенной функции разрешены
    if (c->nloop >= JIT_MAXNEST) { jc_fail(c, "loops nested too deep"); return; }
    if (s->flag || s->op) { jc_fail(c, "::par or pair loop"); return; }
    Node *src = s->a, *fn = s->b;
    if (src->type == N_ARR) { jc_unroll(c, s); return; }
    if (src->type != N_CALL || src->a->type != N_IDENT || src->n < 1 || src->n > 3) { jc_fail(c, "inner loop is not over range(...)"); return; }
    if (!fn || fn->type != N_LAMBDA || fn->ncl != 1) { jc_fail(c, "inner loop body"); return; }
    Clause *cl = &fn->cl[0];
    if (!cl->simple) clause_classify(cl);
    if (cl->simple != 1 || cl->np != 1 || cl->async) { jc_fail(c, "unsupported inner loop body"); return; }
    Str *nm = src->a->name;
    if (jc_local(c, nm) || nm == c->pname) { jc_fail(c, "range is shadowed"); return; }
    int cr = 0; Var *rv = env_find_o(c->fenv, nm, &cr, c->vm->own);
    if (!rv || rv->v.t != T_NAT || !NATNAMES[rv->v.u.nat] || strcmp(NATNAMES[rv->v.u.nat], "range")) { jc_fail(c, "range is not the builtin"); return; }
    jc_guard(c, nm, NULL, rv->v.u.nat); if (!c->ok) return;
    int64_t stepv = 1; int stepslot = -1, neg = 0;
    if (src->n == 3) {
        Node *st = src->list[2];
        if (st->type == N_INT && st->v.t == T_INT) { if (st->v.u.i == 0) { jc_fail(c, "inner range step is 0"); return; } stepv = st->v.u.i; neg = stepv < 0; }
        else if (st->type == N_UN && st->op == OP_NEG && st->a && st->a->type == N_INT && st->a->v.t == T_INT && st->a->v.u.i > 0) { stepv = -st->a->v.u.i; neg = 1; }
        else {   /* шаг считается во время выполнения: должен быть целым > 0, иначе откат (DIVI откатывает на делителе <= 0) */
            stepslot = jc_expr(c, st); if (!c->ok) return;
            if (c->sty[stepslot] != JT_I) { jc_fail(c, "inner range step must be an int"); return; }
            int one = jc_slot(c, JT_I); jc_emit(c, JO_CI, one, 0, 0, 1, 0, 0, 0);
            int chk = jc_slot(c, JT_I); jc_emit(c, JO_DIVI, chk, one, stepslot, 0, 0, 0, 0);
        }
    }
    int lo, hi;
    if (src->n == 1) { lo = jc_slot(c, JT_I); jc_emit(c, JO_CI, lo, 0, 0, 0, 0, 0, 0); hi = jc_expr(c, src->list[0]); }
    else { lo = jc_expr(c, src->list[0]); if (!c->ok) return; hi = jc_expr(c, src->list[1]); }
    if (!c->ok) return;
    if (c->sty[lo] != JT_I || c->sty[hi] != JT_I) { jc_fail(c, "inner range bounds must be ints"); return; }
    int iv = jc_slot(c, JT_I), hs = jc_slot(c, JT_I);
    jc_emit(c, JO_MOV, iv, lo, 0, 0, 0, 0, 0); jc_emit(c, JO_MOV, hs, hi, 0, 0, 0, 0, 0);   /* граница берётся один раз */
    int ltop = jc_label(c), lcont = jc_label(c), lout = jc_label(c);
    int sl = c->lend, sst = c->lstop, mark = c->nsc;
    if (c->nsc >= 64) { jc_fail(c, "too many locals"); return; }
    jc_lbl(c, ltop);
    int cmp = jc_bin(c, neg ? OP_GT : OP_LT, iv, hs, 0, 0); if (!c->ok) return;
    jc_emit(c, JO_JF, cmp, 0, 0, lout, 0, 0, 0);
    c->sc[c->nsc].name = cl->params[0]->name; c->sc[c->nsc].slot = iv; c->sc[c->nsc].ty = JT_I; c->sc[c->nsc].mut = 0; c->nsc++;
    c->lend = lcont; c->lstop = lout; c->nloop++;
    if (cl->isBlock) jc_block(c, cl->body, cl->nbody); else if (cl->expr) jc_stmt(c, cl->expr);
    c->nloop--; c->lend = sl; c->lstop = sst; c->nsc = mark;
    if (!c->ok) return;
    jc_lbl(c, lcont);
    int nx = stepslot >= 0 ? jc_bin(c, OP_ADD, iv, stepslot, 0, 0) : jc_bin(c, OP_ADD, iv, 0, 1, stepv); if (!c->ok) return;
    jc_emit(c, JO_MOV, iv, nx, 0, 0, 0, 0, 0);
    jc_emit(c, JO_JMP, 0, 0, 0, ltop, 0, 0, 0);
    jc_lbl(c, lout);
    c->k->nest = 1;
}
static void jc_stmt(JC *c, Node *s) {
    if (!c->ok) return;
    if (s->line) c->line = s->line;
    switch (s->type) {
        case N_FOREACH: jc_loop(c, s); return;
        case N_ASSIGN: jc_assign(c, s); return;
        case N_IS: jc_is(c, s); return;
        case N_CTL:
            if (c->inl && c->nloop <= c->inlloop[(c->inl - 1) & 7]) { jc_fail(c, "next/stop inside a function"); return; }   /* разрешено, только если внутренний цикл сам лежит внутри встроенной функции */
            if (s->flag == 1) jc_emit(c, JO_JMP, 0, 0, 0, c->lend, 0, 0, 0);
            else if (s->flag == 2) jc_emit(c, JO_JMP, 0, 0, 0, c->lstop, 0, 0, 0);
            else jc_fail(c, "unsupported control statement");
            return;
        case N_NONE: return;   /* пустая ветка */
        case N_MATCH: (void)jc_match(c, s, 0); return;
        case N_RETURN: jc_return(c, s); return;
        case N_CALL: c->novalok = 1; (void)jc_expr(c, s); c->novalok = 0; return;
        case N_INT: case N_FLT: case N_BOOL: case N_IDENT: case N_BIN: case N_UN: case N_INDEX: (void)jc_expr(c, s); return;
        default: jc_fail(c, "unsupported statement"); return;
    }
}

/* конвейер: источник (range или числовой массив) → стадии map/filter → тело цикла :: или терминал */
enum { JP_LOOP, JP_SUM, JP_COUNT, JP_AVG, JP_MIN, JP_MAX };
#define JP_MAXST 4
typedef struct JPipe {
    int base, ns, term;   /* base: 0 — range, иначе вид компактного массива */
    struct { int kind; Fn *f; } st[JP_MAXST];   /* kind: SK_MAP или SK_FILTER */
    int64_t lo, hi, step; Arr *arr; Iter *bit;
} JPipe;
static int jc_outcell(JC *c, int idx, int ty) {
    JKern *k = c->k;
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].spec == idx + 1) return i;
    if (k->nfv >= JIT_MAXFV) { jc_fail(c, "too many outer variables"); return 0; }
    JFV *f = &k->fv[k->nfv]; memset(f, 0, sizeof *f); f->spec = idx + 1; f->ty = ty; f->slot = jc_slot(c, ty); f->wr = f->written = 1;
    return k->nfv++;
}
/* элемент после всех стадий: слот и его тип */
static int jc_pipe_prelude(JC *c, JPipe *p) {
    JKern *k = c->k; int v = 0;
    if (p->base) { k->iterk = p->base; k->narr = 1; v = jc_slot(c, ak_ty(p->base)); jc_emit(c, JO_LDEL, v, 0, 0, 0, 0, 0, p->base); }
    for (int si = 0; si < p->ns && c->ok; si++) {
        Fn *f = p->st[si].f;
        if (f->target || f->multi || f->ncl != 1) { jc_fail(c, "stage is a bound/multi-clause function"); return 0; }
        Clause *cl = &f->cl[0];
        if (!cl->simple) clause_classify(cl);
        if (cl->simple != 1 || cl->async || cl->np != 1) { jc_fail(c, "unsupported stage function"); return 0; }
        int gid = jc_guard_stage(c, si, cl); if (!c->ok) return 0;
        int res = jc_inline(c, f, cl, gid, &v); if (!c->ok) return 0;
        if (p->st[si].kind == SK_MAP) {
            if (c->sty[res] != JT_I && c->sty[res] != JT_F && c->sty[res] != JT_B) { jc_fail(c, "map returns a non-number"); return 0; }
            v = res;
        } else {
            if (c->sty[res] != JT_B) { jc_fail(c, "filter predicate is not bool"); return 0; }
            jc_emit(c, JO_JF, res, 0, 0, c->lend, 0, 0, 0);
        }
    }
    return v;
}
static void jc_term(JC *c, int term, int v) {
    int ty = c->sty[v];
    if (term == JP_COUNT) {
        int cf = jc_outcell(c, 0, JT_I), cs = c->k->fv[cf].slot;
        int r = jc_bin(c, OP_ADD, cs, 0, 1, 1); if (!c->ok) return; jc_emit(c, JO_MOV, cs, r, 0, 0, 0, 0, 0); return;
    }
    if (ty != JT_I && ty != JT_F) { jc_fail(c, "terminal over a non-number"); return; }
    int af = jc_outcell(c, 0, ty), cf = jc_outcell(c, 1, JT_I); if (!c->ok) return;
    int as = c->k->fv[af].slot, cs = c->k->fv[cf].slot;
    if (term == JP_SUM || term == JP_AVG) {
        int r = jc_bin(c, OP_ADD, as, v, 0, 0); if (!c->ok) return; jc_emit(c, JO_MOV, as, r, 0, 0, 0, 0, 0);
    } else {
        int first = jc_bin(c, OP_EQ, cs, 0, 1, 0), lset = jc_label(c), lskip = jc_label(c);
        jc_emit(c, JO_JT, first, 0, 0, lset, 0, 0, 0);
        int cmp = jc_bin(c, term == JP_MIN ? OP_LT : OP_GT, v, as, 0, 0); if (!c->ok) return;
        jc_emit(c, JO_JF, cmp, 0, 0, lskip, 0, 0, 0);
        jc_lbl(c, lset); jc_emit(c, JO_MOV, as, v, 0, 0, 0, 0, 0); jc_lbl(c, lskip);
    }
    int r = jc_bin(c, OP_ADD, cs, 0, 1, 1); if (!c->ok) return; jc_emit(c, JO_MOV, cs, r, 0, 0, 0, 0, 0);
}

#define JIT_MAXARGS 5   /* параметров у рекурсивной функции: ctx + 5 аргументов в регистрах (rsi, rdx, rcx, r8, r9 / x1..x5) */
static int jit_debug = -1;
/* Строки a[i] с индексом, не меняющимся во внутреннем цикле, берутся один раз перед циклом (JO_ROW — несколько обращений к памяти и два сохранения в ctx) */
static int jit_op_writes(const JI *j) {
    switch (j->op) { case JO_JT: case JO_JF: case JO_JMP: case JO_LBL: case JO_NOP: case JO_STEL: case JO_PUSH: case JO_STC: case JO_CONT: case JO_STOP: case JO_ROW: case JO_RET: case JO_DEOPT: return 0; default: return 1; }
}
/* Копии «t = a op b; x = t» → «x = a op b». Только для операций, где совпадение приёмника с источником безопасно, и для временных слотов, встречающихся ровно дважды. */
static int jit_count_uses(const JKern *k, int *uses) {   /* обращения к слотам (чтение + запись); 0 — встретилась незнакомая операция */
    memset(uses, 0, sizeof(int) * JIT_MAXSL); uses[0] += 100;
    for (int i = 0; i < k->n; i++) {
        const JI *j = &k->code[i];
        switch (j->op) {
            case JO_CI: case JO_CF: case JO_LDC: uses[j->d]++; break;
            case JO_MOV: case JO_NEGI: case JO_NEGF: case JO_NOT: case JO_I2F: case JO_XS: case JO_RNGF: case JO_F2I: case JO_SQRT: case JO_LDM: uses[j->d]++; uses[j->a]++; break;
            case JO_ADDI: case JO_SUBI: case JO_MULI: case JO_MODI: case JO_DIVI: case JO_CMPI: uses[j->d]++; uses[j->a]++; if (!j->ib) uses[j->b]++; break;
            case JO_ADDF: case JO_SUBF: case JO_MULF: case JO_DIVF: case JO_CMPF: uses[j->d]++; uses[j->a]++; uses[j->b]++; break;
            case JO_JT: case JO_JF: uses[j->d]++; break;
            case JO_LDEL: case JO_STEL: case JO_ELV: uses[j->d]++; uses[j->b]++; break;
            case JO_STC: uses[j->a]++; break;
            case JO_PUSH: uses[j->d]++; break;
            case JO_ROW: uses[j->a]++; break;
            case JO_LEN: uses[j->d]++; break;
            case JO_STREQ: uses[j->d]++; break;
            case JO_MATH: uses[j->d]++; uses[j->a]++; uses[j->b]++; break;
            case JO_NOP: case JO_JMP: case JO_LBL: case JO_CONT: case JO_STOP: case JO_DEOPT: break;
            default: return 0;
        }
    }
    return 1;
}
static void jit_coalesce(JKern *k) {
    if (k->fn) return;
    int uses[JIT_MAXSL]; if (!jit_count_uses(k, uses)) return;
    for (int i = 0; i + 1 < k->n; i++) {
        JI *p = &k->code[i], *m = &k->code[i + 1];
        if (m->op != JO_MOV) continue;
        switch (p->op) { case JO_ADDI: case JO_SUBI: case JO_ADDF: case JO_SUBF: case JO_MULF: case JO_DIVF: case JO_I2F: break; default: continue; }
        int t = p->d; if (t == 0 || m->a != t || uses[t] != 2 || m->d == 0 || k->sty[t] != k->sty[m->d]) continue;
        p->d = m->d; m->op = JO_NOP;
    }
}
static void jit_loopdepth(const JKern *k, uint8_t *dep);
/* Константы CI/CF с единственной записью слота, лежащие в цикле, переносятся в начало кода (перед циклами) */
static void jit_hoist_consts(JKern *k) {
    if (k->fn) return;
    int wr[JIT_MAXSL]; memset(wr, 0, sizeof wr);
    for (int i = 0; i < k->n; i++) {
        const JI *j = &k->code[i];
        switch (j->op) {
            case JO_JT: case JO_JF: case JO_JMP: case JO_LBL: case JO_NOP: case JO_STEL: case JO_PUSH: case JO_STC: case JO_CONT: case JO_STOP: case JO_ROW: case JO_DEOPT: break;
            default: wr[j->d]++;
        }
    }
    uint8_t dep[JIT_MAXCODE]; jit_loopdepth(k, dep);
    JI *nc = (JI *)malloc(sizeof(JI) * (size_t)(k->n + 1)); int w = 0;
    for (int i = 0; i < k->n; i++) if ((k->code[i].op == JO_CI || k->code[i].op == JO_CF) && dep[i] > 0 && wr[k->code[i].d] == 1 && k->code[i].d != 0) nc[w++] = k->code[i];
    int nh = w;
    if (!nh) { free(nc); return; }
    for (int i = 0; i < k->n; i++) { int mv = (k->code[i].op == JO_CI || k->code[i].op == JO_CF) && dep[i] > 0 && wr[k->code[i].d] == 1 && k->code[i].d != 0; if (!mv) nc[w++] = k->code[i]; }
    memcpy(k->code, nc, sizeof(JI) * (size_t)w); k->n = w; free(nc);
}
/* Сравнение целых, результат которого нужен только следующему JT/JF: бэкенд делает cmp + переход без булева слота */
static void jit_fuse_cmp(JKern *k) {
    k->fuse = (uint8_t *)calloc((size_t)k->n + 1, 1);
    if (!k->fuse || k->fn) return;
    int uses[JIT_MAXSL]; if (!jit_count_uses(k, uses)) return;
    for (int i = 0; i + 1 < k->n; i++) {
        const JI *c = &k->code[i], *b = &k->code[i + 1];
        if (c->op == JO_CMPI && (b->op == JO_JT || b->op == JO_JF) && b->d == c->d && uses[c->d] == 2) k->fuse[i] = 1;
    }
}
static int jit_hoist_rows(JKern *k) {
    for (int round = 0; round < 8; round++) {
        int lp[256]; for (int i = 0; i < 256; i++) lp[i] = -1;
        for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_LBL && k->code[i].d >= 0 && k->code[i].d < 256) lp[k->code[i].d] = i;
        int found = 0, L = 0, M = 0; int mv[64], nmv = 0;
        for (int m = 0; m < k->n && !found; m++) {
            if (k->code[m].op != JO_JMP) continue;
            int l = (int)k->code[m].imm; if (l < 0 || l >= 256 || lp[l] < 0 || lp[l] > m) continue;
            L = lp[l]; M = m; nmv = 0;
            for (int pc = L + 1; pc < M && nmv < 64; pc++) {
                JI *j = &k->code[pc]; if (j->op != JO_ROW) continue;
                int bad = 0;
                for (int q = L; q <= M && !bad; q++) {
                    JI *o = &k->code[q];
                    if (jit_op_writes(o) && o->d == j->a) bad = 1;                       /* индекс меняется в цикле */
                    if (o->op == JO_ROW && o->d == j->b) bad = 1;                        /* источник — строка, получаемая в цикле */
                    if (q < pc && (o->op == JO_JT || o->op == JO_JF || o->op == JO_JMP) && o->imm >= 0 && o->imm < 256 && lp[o->imm] > pc) bad = 1;   /* ветвление: строка берётся не на каждом проходе */
                }
                if (!bad) mv[nmv++] = pc;
            }
            if (nmv) found = 1;
        }
        if (!found) break;
        if (k->n + nmv > JIT_MAXCODE) return 0;
        JI *nc = (JI *)malloc(sizeof(JI) * (size_t)(k->n + nmv)); int w = 0, mi = 0;
        for (int i = 0; i < k->n; i++) {
            if (i == L) for (int q = 0; q < nmv; q++) nc[w++] = k->code[mv[q]];
            if (mi < nmv && i == mv[mi]) { mi++; memset(&nc[w], 0, sizeof(JI)); nc[w].op = JO_NOP; w++; continue; }
            nc[w++] = k->code[i];
        }
        memcpy(k->code, nc, sizeof(JI) * (size_t)w); k->n = w; free(nc);
    }
    return 1;
}
static int jit_why_on(void);
static JKern *jit_compile(VM *vm, Clause *cl, Env *fenv, Str *pname, Arr *iter, JPipe *pipe) {
    if (jit_debug < 0) jit_debug = getenv("PRISM_JITDEBUG") != NULL;
    JKern *k = (JKern *)calloc(1, sizeof *k);
    k->code = (JI *)malloc(sizeof(JI) * JIT_MAXCODE);
    k->pipek = pipe != NULL;
    JC c; memset(&c, 0, sizeof c); c.vm = vm; c.fenv = fenv; c.k = k; c.pname = pname; c.ok = 1;
    jc_slot(&c, JT_I);   /* слот 0 — переменная цикла (для цикла по массиву — номер элемента) */
    if (iter) {   /* arr::x — элемент x берётся из массива (ctx->araw[0]) в начале каждой итерации */
        k->iterk = iter->kind ? iter->kind : 9; k->narr = 1;
        int ty = iter->kind ? ak_ty(iter->kind) : JT_C, ev = jc_slot(&c, ty);
        if (iter->kind) jc_emit(&c, JO_LDEL, ev, 0, 0, 0, 0, 0, iter->kind);
        else {
            int p = jc_slot(&c, JT_I), ln = jc_slot(&c, JT_I), sp = jc_slot(&c, JT_I), by = jc_slot(&c, JT_I), one = jc_slot(&c, JT_B), l1 = jc_label(&c);
            jc_emit(&c, JO_ELV, p, 0, 0, 0, 0, 0, 0);
            jc_emit(&c, JO_LDM, ln, p, 0, (int64_t)offsetof(Str, len), 0, 0, 4);
            jc_emit(&c, JO_LDM, sp, p, 0, (int64_t)offsetof(Str, s), 0, 0, 8);
            jc_emit(&c, JO_LDM, by, sp, 0, 0, 0, 0, 1);
            jc_emit(&c, JO_CMPI, one, ln, 0, 1, JC_EQ, 1, 0);
            jc_emit(&c, JO_CI, ev, 0, 0, -1, 0, 0, 0);          /* многобайтный символ или пустая строка: код -1, ни с каким ASCII-литералом не совпадёт */
            jc_emit(&c, JO_JF, one, 0, 0, l1, 0, 0, 0);
            jc_emit(&c, JO_MOV, ev, by, 0, 0, 0, 0, 0);
            jc_lbl(&c, l1);
            c.ischv[ev] = 1;
        }
        c.sc[0].name = pname; c.sc[0].slot = ev; c.sc[0].ty = ty; c.sc[0].mut = 1; c.nsc = 1; c.pname = NULL;
    }
    c.lend = jc_label(&c); c.lstop = jc_label(&c);
    if (pipe) {
        k->term = pipe->term;
        int v = jc_pipe_prelude(&c, pipe);
        if (c.ok && pipe->term) jc_term(&c, pipe->term, v);
        else if (c.ok) {   /* тело цикла: параметр — изменяемая копия элемента */
            int ty = c.sty[v], ev = jc_slot(&c, ty); jc_emit(&c, JO_MOV, ev, v, 0, 0, 0, 0, 0);
            c.sc[0].name = pname; c.sc[0].slot = ev; c.sc[0].ty = ty; c.sc[0].mut = 1; c.nsc = 1; c.pname = NULL;
        }
    }
    /* пролог: свободные переменные загружаются при входе (LDC), поэтому их слоты заводятся по мере обнаружения в теле */
    if (!cl || (pipe && pipe->term)) {}
    else if (cl->isBlock) jc_block(&c, cl->body, cl->nbody);
    else if (cl->expr) jc_stmt(&c, cl->expr);
    if (c.ok) {
        jc_lbl(&c, c.lend);
        for (int i = 0; i < k->nfv; i++) if (k->fv[i].written) jc_emit(&c, JO_STC, i, k->fv[i].slot, 0, 0, 0, 0, 0);
        jc_emit(&c, JO_CONT, 0, 0, 0, 0, 0, 0, 0);
        jc_lbl(&c, c.lstop);
        for (int i = 0; i < k->nfv; i++) if (k->fv[i].written) jc_emit(&c, JO_STC, i, k->fv[i].slot, 0, 0, 0, 0, 0);
        jc_emit(&c, JO_STOP, 0, 0, 0, 0, 0, 0, 0);
    }
    if (c.ok) { memcpy(k->sty, c.sty, sizeof k->sty); jit_coalesce(k); }
    if (c.ok) jit_hoist_consts(k);
    if (c.ok) c.ok = jit_hoist_rows(k) ? 1 : (c.why = "body too large", 0);
    if (c.ok) {   /* LDC для всех скалярных свободных переменных — в начало кода */
        int nl = 0; for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) nl++;
        JI hoist[JIT_MAXAR]; int nh = 0;   /* строки по индексу, не меняющемуся в цикле, берутся один раз перед циклом */
        for (int i = 0; i < k->n && nh < JIT_MAXAR; i++) {
            JI *j = &k->code[i]; if (j->op != JO_ROW) continue;
            for (int q = 0; q < k->nfv; q++) if (!k->fv[q].isarr && !k->fv[q].written && k->fv[q].slot == j->a) { hoist[nh] = *j; hoist[nh++].cc = 1; j->op = JO_NOP; break; }
        }
        if (k->n + nl + nh > JIT_MAXCODE) c.ok = 0, c.why = "body too large";
        else {
            memmove(k->code + nl + nh, k->code, sizeof(JI) * (size_t)k->n);
            int p = 0; for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) {
                JI *j = &k->code[p++]; memset(j, 0, sizeof *j); j->op = JO_LDC; j->d = k->fv[i].slot; j->a = i; j->g = (uint8_t)k->fv[i].ty;
            }
            for (int i = 0; i < nh; i++) k->code[p++] = hoist[i];
            k->n += nl + nh;
        }
    }
    if (c.ok) jit_fuse_cmp(k);
    k->logcap = k->nest ? JIT_LOGCAP : k->nstore + 1;
    if (c.ok) { memcpy(k->sty, c.sty, sizeof k->sty); for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) k->nldc++; }
    if (c.ok) {
        k->lblpos = (int *)malloc(sizeof(int) * (size_t)(k->nlbl + 1));
        for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_LBL) k->lblpos[k->code[i].d] = i;
    }
    if (jit_debug) fprintf(stderr, "[jit] %s line %d: %s%s%s (%d ops, %d slots)\n", pipe ? "pipeline" : "loop", !cl ? 0 : cl->isBlock && cl->nbody ? cl->body[0]->line : cl->expr ? cl->expr->line : 0,
                           c.ok ? "compiled" : "refused: ", c.ok ? "" : c.why, "", k->n, k->nslots);
    k->dline = !cl ? 0 : cl->isBlock && cl->nbody ? cl->body[0]->line : cl->expr ? cl->expr->line : 0;
    if (jit_why_on()) {
        int ln = k->dline;
        const char *what = pipe ? "pipeline" : "loop";
        if (!c.ok) fprintf(stderr, "jit-why: line %d: %s not compiled: %s (line %d%s%s)\n", ln, what, c.why, c.why_line ? c.why_line : ln, c.why_fn ? ", in " : "", c.why_fn ? c.why_fn : "");
        else if (k->nrare) fprintf(stderr, "jit-why: line %d: %s compiled; the branch at line %d stays in the interpreter: %s (line %d%s%s)\n", ln, what, k->rline, k->rwhy, k->rcline, k->rfn ? ", in " : "", k->rfn ? k->rfn : "");
        else fprintf(stderr, "jit-why: line %d: %s compiled\n", ln, what);
    }
    if (!c.ok) { free(k->code); free(k); return NULL; }
    return k;
}

/* деление на постоянную степень двойки: если в слот только пишут одну и ту же такую константу — возвращает показатель, иначе -1.
   Тогда машинный код обходится сдвигом (для положительного делителя сдвиг со знаком — это и есть округление вниз). */
static int jit_pow2_slot(const JKern *k, int sl) {
    if (sl <= 0 || sl < k->np) return -1;
    int64_t v = 0;
    for (int i = 0; i < k->n; i++) {
        const JI *j = &k->code[i]; if (j->d != sl) continue;
        if (j->op != JO_CI || j->imm <= 0 || (j->imm & (j->imm - 1)) || (v && v != j->imm)) return -1;
        v = j->imm;
    }
    if (!v) return -1;
    int e = 0; while (((int64_t)1 << e) != v) e++;
    return e;
}
/* Хвостовой самовызов: после CALLS результат только копируется (MOV) и уходит по JMP/метке в RET — тогда вызов заменяется
   присваиванием параметров и прыжком на начало: ни кадра, ни проверки стека, глубина рекурсии не растёт.
   Аргументы уже лежат в свежих слотах base..base+np-1, поэтому копирование в параметры (слоты 0..np-1) безопасно. */
static int jit_tail_ok(const JKern *k, int i, int retlbl) {
    int alias[16], na = 0; alias[na++] = k->code[i].d;
    int pc = i + 1;
    for (int steps = 0; steps < 64 && pc < k->n; steps++) {
        const JI *j = &k->code[pc];
        switch (j->op) {
            case JO_NOP: case JO_LBL: pc++; break;
            case JO_MOV: {
                int in = 0; for (int q = 0; q < na; q++) if (alias[q] == j->a) in = 1;
                if (in) { if (na >= 16) return 0; alias[na++] = j->d; }
                pc++; break; }
            case JO_JMP: {
                int l = (int)j->imm, to = -1;
                for (int q = 0; q < k->n; q++) if (k->code[q].op == JO_LBL && k->code[q].d == l) { to = q; break; }
                if (to < 0) return 0;
                pc = to + 1; break; }
            case JO_RET: for (int q = 0; q < na; q++) if (alias[q] == j->a) return 1; return 0;
            default: return 0;
        }
    }
    (void)retlbl; return 0;
}
static void jit_tailcalls(JC *c, JKern *k, int retlbl, int lentry) {
    int ntail = 0; char *tl = (char *)calloc((size_t)k->n + 1, 1); if (!tl) return;
    for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_CALLS && jit_tail_ok(k, i, retlbl)) { tl[i] = 1; ntail++; }
    if (!ntail) { free(tl); return; }
    int extra = 1; for (int i = 0; i < k->n; i++) if (tl[i]) extra += (int)k->code[i].imm + 2;   /* np MOV + ADDI + JMP вместо CALLS, плюс CI перед меткой */
    if (k->n + extra > JIT_MAXCODE) { free(tl); return; }
    /* Предел глубины: интерпретатор оборвал бы такую цепочку RecursionError на maxdepth; ядро делает тот же счёт на свой лад —
       счётчик кадра растёт на каждом прыжке от INT64_MAX - cap, переполнение ADDI даёт отказ, и вызов целиком повторяет интерпретатор. */
    int tcs = jc_slot(c, JT_I); if (!c->ok) { free(tl); return; }
    int cap = c->vm->maxdepth > 4 ? c->vm->maxdepth - 2 : 2;
    JI *nc = (JI *)malloc(sizeof(JI) * (size_t)(k->n + extra + 1)); if (!nc) { free(tl); return; }
    int w = 0;
    for (int i = 0; i < k->n; i++) {
        if (k->code[i].op == JO_LBL && k->code[i].d == lentry) { JI ci; memset(&ci, 0, sizeof ci); ci.op = JO_CI; ci.d = tcs; ci.imm = INT64_MAX - cap; nc[w++] = ci; }
        if (!tl[i]) { nc[w++] = k->code[i]; continue; }
        const JI *cj = &k->code[i]; int np = (int)cj->imm;
        JI sb; memset(&sb, 0, sizeof sb); sb.op = JO_ADDI; sb.d = tcs; sb.a = tcs; sb.ib = 1; sb.imm = 1; nc[w++] = sb;
        for (int q = 0; q < np; q++) { JI m; memset(&m, 0, sizeof m); m.op = JO_MOV; m.d = q; m.a = cj->a + q; nc[w++] = m; }
        JI jm; memset(&jm, 0, sizeof jm); jm.op = JO_JMP; jm.imm = lentry; nc[w++] = jm;
    }
    memcpy(k->code, nc, sizeof(JI) * (size_t)w); k->n = w; free(nc); free(tl);
}

/* целая рекурсивная чистая функция: числа/булевы на входе и на выходе, без записи во внешнее состояние.
   Любой отказ (переполнение, слишком глубокая рекурсия, деление на 0…) — весь вызов заново выполняет интерпретатор: побочных эффектов нет. */
static JKern *jit_compile_fn(VM *vm, Clause *cl, Fn *f, const Value *args, int rty) {
    if (jit_debug < 0) jit_debug = getenv("PRISM_JITDEBUG") != NULL;
    JKern *k = (JKern *)calloc(1, sizeof *k);
    k->code = (JI *)malloc(sizeof(JI) * JIT_MAXCODE);
    JC c; memset(&c, 0, sizeof c); c.vm = vm; c.fenv = f->env; c.k = k; c.ok = 1; c.root = cl; c.rty = rty; c.inl = 1;
    k->fn = 1; k->np = cl->np; k->rty = rty;
    for (int i = 0; i < cl->np; i++) {
        int ty = vt_ty(args[i].t); k->pty[i] = (uint8_t)ty;
        int sl = jc_slot(&c, ty); c.sc[i].name = cl->params[i]->name; c.sc[i].slot = sl; c.sc[i].ty = ty; c.sc[i].mut = 1;
    }
    c.nsc = cl->np;
    jc_guard(&c, f->name, cl, -1);
    c.retslot = jc_slot(&c, rty); c.retlbl = jc_label(&c); c.lend = jc_label(&c); c.lstop = jc_label(&c);
    int lentry = jc_label(&c); jc_lbl(&c, lentry);   /* сюда прыгает хвостовой самовызов */
    int val = -1;
    if (c.ok) { if (cl->isBlock) val = jc_blockval(&c, cl->body, cl->nbody); else if (cl->expr) val = jc_val(&c, cl->expr); else jc_fail(&c, "empty function"); }
    if (c.ok && val >= 0) jc_mov_ret(&c, val);
    if (c.ok) { jc_lbl(&c, c.retlbl); jc_emit(&c, JO_RET, 0, c.retslot, 0, 0, 0, 0, 0); }
    if (c.ok) jit_tailcalls(&c, k, c.retlbl, lentry);
    for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_CALLS) k->ncalls++;
    if (c.ok && !c.selfcalls) jc_fail(&c, "function is not recursive");
    if (c.ok && k->nstore) jc_fail(&c, "function writes to an array");
    for (int i = 0; c.ok && i < k->n; i++) { int o = k->code[i].op; if (o == JO_ROW || o == JO_ELV || o == JO_STEL || o == JO_STC || o == JO_XS || o == JO_RNGF) jc_fail(&c, "function has side effects or row access"); }
    for (int i = 0; c.ok && i < k->nfv; i++) if (!k->fv[i].name || k->fv[i].written || k->fv[i].wr) jc_fail(&c, "function changes outer state");
    if (c.ok) {   /* чтение внешних скаляров — в начало кода (выполняется на каждый вызов) */
        int nl = 0; for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) nl++;
        if (k->n + nl > JIT_MAXCODE) c.ok = 0, c.why = "body too large";
        else {
            memmove(k->code + nl, k->code, sizeof(JI) * (size_t)k->n);
            int p = 0; for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) {
                JI *j = &k->code[p++]; memset(j, 0, sizeof *j); j->op = JO_LDC; j->d = k->fv[i].slot; j->a = i; j->g = (uint8_t)k->fv[i].ty;
            }
            k->n += nl;
        }
    }
    k->logcap = k->nest ? JIT_LOGCAP : k->nstore + 1;
    if (c.ok) { memcpy(k->sty, c.sty, sizeof k->sty); for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) k->nldc++; }
    if (c.ok) {
        k->lblpos = (int *)malloc(sizeof(int) * (size_t)(k->nlbl + 1));
        for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_LBL) k->lblpos[k->code[i].d] = i;
    }
    k->dname = f->name ? f->name->s : "f";
    if (jit_debug) fprintf(stderr, "[jit] function %s: %s%s (%d ops, %d slots)\n", f->name ? f->name->s : "?", c.ok ? "compiled" : "refused: ", c.ok ? "" : c.why, k->n, k->nslots);
    if (!c.ok) { free(k->code); free(k); return NULL; }
    return k;
}

/* привязка: найти переменные, проверить типы и права записи, заполнить JCtx */
typedef struct JUndo { void *p; uint64_t old; int sz; } JUndo;
static __thread JUndo *jlog_buf; static __thread int64_t jlog_cap;
static int jit_logsetup(JKern *k, JCtx *x) {
    int64_t need = k->nstore ? (k->logcap > 0 ? k->logcap : 1) : 0;
    if (need > jlog_cap) { JUndo *nb = (JUndo *)realloc(jlog_buf, (size_t)need * sizeof(JUndo)); if (!nb) return 0; jlog_buf = nb; jlog_cap = need; }
    x->logbase = jlog_buf; x->logend = jlog_buf ? jlog_buf + need : NULL;
    return 1;
}
static Var *jb_find(JKern *k, int ci, VM *vm, Env *e, Str *name, int *cr) {
    if (vm->own != 0 || g_par_active) return env_find_o(e, name, cr, vm->own);
    JBC *b = &k->bc[ci];
    if (b->ok && b->e == e && b->gen == e->gen && b->ep == name->ep) { *cr = b->cr; return b->v; }
    Var *v = env_find_o(e, name, cr, vm->own);
    b->e = e; b->gen = e->gen; b->ep = name->ep; b->v = v; b->cr = v ? *cr : 0; b->ok = 1;
    return v;
}
static int jit_bind(VM *vm, JKern *k, Env *fenv, JCtx *x, Fn **stg) {
    if (vm->prec != 0) return 0;
    Env *envs[JIT_MAXG + 1]; envs[0] = fenv;
    for (int g = 0; g < k->ng; g++) {   /* вызываемые имена по-прежнему ведут к тем же функциям */
        Env *le = envs[k->gsrc[g]]; envs[g + 1] = NULL;
        if (k->gstg[g]) {
            Fn *f = stg ? stg[k->gstg[g] - 1] : NULL;
            if (!f || f->target || f->multi || f->ncl != 1 || &f->cl[0] != k->gcl[g]) return 0;
            envs[g + 1] = f->env; continue;
        }
        if (!le) return 0;
        int cr = 0; Var *v = jb_find(k, g, vm, le, k->gname[g], &cr);
        if (!v) return 0;
        if (k->gnat[g] >= 0) { if (v->v.t != T_NAT || v->v.u.nat != k->gnat[g]) return 0; }
        else {
            if (v->v.t != T_FN) return 0;
            Fn *f = v->v.u.fn;
            if (f->target || f->multi || f->ncl != 1 || &f->cl[0] != k->gcl[g]) return 0;
            envs[g + 1] = f->env;
        }
    }
    for (int i = 0; i < k->nabs; i++) { int cr = 0; Env *e = envs[k->absrc[i]]; if (!e || jb_find(k, JIT_MAXG + i, vm, e, k->absent[i], &cr)) return 0; }
    Var *seen[JIT_MAXFV];
    for (int i = 0; i < k->nfv; i++) {
        JFV *f = &k->fv[i]; int cr = 0;
        if (!f->name) { seen[i] = NULL; x->cell[i] = f->spec ? &x->out[f->spec - 1] : (int64_t *)&vm->rng; continue; }
        Env *e = envs[f->src]; if (!e) return 0;
        Var *v = jb_find(k, JIT_MAXG + 8 + i, vm, e, f->name, &cr);
        seen[i] = v;
        if (!v) return 0;
        if (f->wr && (!v->mut || v->frozen || (cr & 1) || (v >= vm->globals->vars && v < vm->globals->vars + vm->globals->n))) return 0;
        Value *vp = &v->v;
        if (f->fld) { if (v->v.t != T_OBJ) return 0; int fj = obj_find(v->v.u.o, f->fld); if (fj < 0) return 0; vp = &v->v.u.o->v[fj]; }
        if (f->isarr) {
            if (f->ak == JAK_STR) { if (vp->t != T_STR || !str_ascii(vp->u.s)) return 0; x->araw[f->aidx] = vp->u.s->s; x->an[f->aidx] = vp->u.s->len; continue; }
            if (vp->t == T_ARR && !vp->u.a->kind && f->ak) { if (!arr_try_compact(vm, vp->u.a)) return 0; }
            if (vp->t != T_ARR || vp->u.a->kind != f->ak) return 0;
            if (f->rowk && f->rowk != JAK_STR) for (int64_t q = 0; q < vp->u.a->n; q++) if (vp->u.a->g[q].t == T_ARR) arr_try_compact(vm, vp->u.a->g[q].u.a);
            if (f->rowk && (vp->u.a->n > 0 && (vp->u.a->g[0].t != (f->rowk == JAK_STR ? T_STR : T_ARR)))) return 0;
            if (f->rowk == JAK_STR) for (int64_t q = 0; q < vp->u.a->n; q++) if (vp->u.a->g[q].t != T_STR || !str_ascii(vp->u.a->g[q].u.s)) return 0;   /* признак ASCII у каждой строки известен заранее: ядро только сверяет его */
            x->araw[f->aidx] = f->rowk ? (void *)vp->u.a->g : vp->u.a->raw; x->an[f->aidx] = vp->u.a->n; x->acap[f->aidx] = vp->u.a->cap; x->aobj[f->aidx] = vp->u.a;
        } else {
            if (vt_ty(vp->t) != f->ty) return 0;
            x->cell[i] = (int64_t *)&vp->u;
            for (int j = 0; j < i; j++) if (!k->fv[j].isarr && x->cell[j] == x->cell[i] && (f->wr || k->fv[j].wr)) return 0;   /* одна и та же ячейка под разными именами (в том числе поле объекта-двойника) */
        }
    }
    if (!jit_logsetup(k, x)) return 0;
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].fresh) {   /* заменяемые объекты: та же форма, и объект не виден ядру под другим именем */
        JFV *f = &k->fv[i]; Obj *o = seen[i]->v.u.o;
        if (o->type || o->dirty || o->w || o->n != f->on || o->k[f->oi] != f->fld) return 0;
        for (int j = 0; j < k->nfv; j++) if (j != i && k->fv[j].fld && seen[j] != seen[i] && seen[j]->v.u.o == o) return 0;
    }
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].fresh) {   /* последним шагом: переменная получает свою копию объекта */
        int first = 1; for (int j = 0; j < i; j++) if (k->fv[j].fresh && seen[j] == seen[i]) first = 0;
        if (!first) continue;
        Obj *o = seen[i]->v.u.o, *q = (Obj *)amalloc(vm, sizeof(Obj));
        *q = *o; q->cap = o->n < 4 ? 4 : o->n; q->h = NULL; q->hcap = 0;
        q->k = (Str **)amalloc(vm, sizeof(Str *) * (size_t)q->cap); memcpy(q->k, o->k, sizeof(Str *) * (size_t)o->n);
        q->v = (Value *)amalloc(vm, sizeof(Value) * (size_t)q->cap); memcpy(q->v, o->v, sizeof(Value) * (size_t)o->n);
        seen[i]->v.u.o = q;
        for (int j = 0; j < k->nfv; j++) if (k->fv[j].fld && seen[j] == seen[i] && !k->fv[j].isarr) { int fj = obj_find(q, k->fv[j].fld); x->cell[j] = (int64_t *)&q->v[fj].u; }
    }
    for (int i = 0; i < k->narr; i++) if (k->apush[i]) for (int j = 0; j < k->narr; j++) if (j != i && x->aobj[j] == x->aobj[i]) return 0;   /* в массив пишут через +=, а он же читается под другим именем / перебирается */
    return 1;
}
/* длина массивов, в которые ядро добавляло (JO_PUSH), возвращается в Arr */
static void jit_sync(JKern *k, JCtx *x) { for (int i = 0; i < k->narr; i++) if (k->apush[i]) ((Arr *)x->aobj[i])->n = (int)x->an[i]; }
/* откат из-за нехватки ёмкости: буфер удваивается (как в arr_push), ядро входит снова с той же итерации. 0 — растить нечего */
static int jit_grow(VM *vm, JKern *k, JCtx *x) {
    /* Откат вернул длины к началу итерации, поэтому какой именно массив не влез, неизвестно: сначала растут полные,
       если таких нет (в итерации было несколько добавлений) — растут все, в которые ядро пишет через += */
    int any = 0;
    jit_sync(k, x);
    for (int pass = 0; pass < 2 && !any; pass++)
        for (int i = 0; i < k->narr; i++) if (k->apush[i] && (pass || x->an[i] >= x->acap[i])) {
            Arr *a = (Arr *)x->aobj[i];
            if (vm->nmk) esc_container(vm, a);
            int nc = a->cap < 8 ? 16 : a->cap * 2;
            void *nr = noscan(amalloc_nz(vm, ak_size(a->kind) * (size_t)nc));
            memcpy(nr, a->raw, ak_size(a->kind) * (size_t)a->n);
            a->raw = nr; a->cap = nc; x->araw[i] = nr; x->acap[i] = nc; any = 1;
        }
    return any;
}

/* ---------------------------------------------------------------- переносимый исполнитель (режим 1, он же эталон) */
static inline double jd(int64_t b) { double d; memcpy(&d, &b, 8); return d; }
static inline int64_t jb(double d) { int64_t b; memcpy(&b, &d, 8); return b; }
static inline int jit_exec_op(JKern *k, JCtx *x, int64_t *s, const JI *j, int *ppc) {
    switch (j->op) {
                case JO_LDC: { JFV *f = &k->fv[j->a]; if (f->ty == JT_B) s[j->d] = *(int32_t *)x->cell[j->a]; else s[j->d] = *x->cell[j->a]; break; }
                case JO_STC: { JFV *f = &k->fv[j->d]; if (f->ty == JT_B) *(int32_t *)x->cell[j->d] = (int32_t)s[j->a]; else *x->cell[j->d] = s[j->a]; break; }
                case JO_CI: case JO_CF: s[j->d] = j->imm; break;
                case JO_MOV: s[j->d] = s[j->a]; break;
                case JO_ADDI: { int64_t r, b = j->ib ? j->imm : s[j->b]; if (__builtin_add_overflow(s[j->a], b, &r)) return 1; s[j->d] = r; break; }
                case JO_SUBI: { int64_t r, b = j->ib ? j->imm : s[j->b]; if (__builtin_sub_overflow(s[j->a], b, &r)) return 1; s[j->d] = r; break; }
                case JO_MULI: { int64_t r, b = j->ib ? j->imm : s[j->b]; if (__builtin_mul_overflow(s[j->a], b, &r)) return 1; s[j->d] = r; break; }
                case JO_MODI: { int64_t b = j->ib ? j->imm : s[j->b]; if (b <= 0) return 1; int64_t r = s[j->a] % b; if (r < 0) r += b; s[j->d] = r; break; }
                case JO_NEGI: if (s[j->a] == INT64_MIN) return 1; s[j->d] = -s[j->a]; break;
                case JO_ADDF: s[j->d] = jb(jd(s[j->a]) + jd(s[j->b])); break;
                case JO_SUBF: s[j->d] = jb(jd(s[j->a]) - jd(s[j->b])); break;
                case JO_MULF: s[j->d] = jb(jd(s[j->a]) * jd(s[j->b])); break;
                case JO_DIVF: { double y = jd(s[j->b]); if (y == 0) return 1; s[j->d] = jb(jd(s[j->a]) / y); break; }
                case JO_NEGF: s[j->d] = jb(-jd(s[j->a])); break;
                case JO_I2F: { int64_t v = s[j->a]; if (j->g && !(v > -9007199254740992LL && v < 9007199254740992LL)) return 1; s[j->d] = jb((double)v); break; }
                case JO_CMPI: { int64_t a = s[j->a], b = j->ib ? j->imm : s[j->b]; int r;
                    switch (j->cc) { case JC_EQ: r = a == b; break; case JC_NE: r = a != b; break; case JC_LT: r = a < b; break; case JC_GT: r = a > b; break; case JC_LE: r = a <= b; break; default: r = a >= b; }
                    s[j->d] = r; break; }
                case JO_CMPF: { double a = jd(s[j->a]), b = jd(s[j->b]); int r;
                    switch (j->cc) { case JC_EQ: r = a == b; break; case JC_NE: r = a != b; break; case JC_LT: r = a < b; break; case JC_GT: r = a > b; break; case JC_LE: r = a <= b; break; default: r = a >= b; }
                    s[j->d] = r; break; }
                case JO_NOT: s[j->d] = !s[j->a]; break;
                case JO_NOP: break;
                case JO_DEOPT: return 1;
                case JO_SQRT: s[j->d] = jb(sqrt(jd(s[j->a]))); break;
                case JO_MATH: s[j->d] = jb(JIT_MATH[j->g](jd(s[j->a]), jd(s[j->b]))); break;
                case JO_DIVI: { int64_t b = s[j->b]; if (b <= 0) return 1; int64_t q = s[j->a] / b; if (s[j->a] % b < 0) q--; s[j->d] = q; break; }
                case JO_LDM: { const char *p = (const char *)s[j->a]; int64_t v = j->g == 1 ? (int64_t)(unsigned char)p[j->imm] : j->g == 4 ? (int64_t)*(const uint32_t *)(p + j->imm) : *(const int64_t *)(p + j->imm); s[j->d] = v; break; }
                case JO_ELV: {
                    int64_t ix = s[j->b];
                    if (ix < 0 || ix >= x->an[j->a]) return 1;
                    Value *vp = (Value *)x->araw[j->a] + ix;
                    if (vp->t != T_STR) return 1;
                    s[j->d] = (int64_t)(intptr_t)vp->u.s; break; }
                case JO_LEN: s[j->d] = x->an[j->a]; break;
                case JO_STREQ: { const Str *ls = (const Str *)(intptr_t)j->imm; s[j->d] = x->an[j->a] == (int64_t)ls->len && (ls->len == 0 || memcmp(x->araw[j->a], ls->s, (size_t)ls->len) == 0); break; }
                case JO_F2I: { double v = jd(s[j->a]); if (!(v > -9.2e18 && v < 9.2e18)) return 1; s[j->d] = (int64_t)v; break; }
                case JO_ROW: {
                    int64_t ix = s[j->a];
                    if (ix < 0 || ix >= x->an[j->b]) return 1;
                    Value *vp = (Value *)x->araw[j->b] + ix;
                    if ((int)j->g == JAK_STR) { if (vp->t != T_STR || vp->u.s->asc != 1) return 1; x->araw[j->d] = vp->u.s->s; x->an[j->d] = vp->u.s->len; break; }
                    if (vp->t != T_ARR || vp->u.a->kind != (int)j->g) return 1;
                    x->araw[j->d] = vp->u.a->raw; x->an[j->d] = vp->u.a->n; break; }
                case JO_XS: { uint64_t v = (uint64_t)s[j->a]; v ^= v << 13; v ^= v >> 7; v ^= v << 17; s[j->d] = (int64_t)v; break; }
                case JO_RNGF: s[j->d] = jb((double)((uint64_t)s[j->a] >> 11) / 9007199254740992.0); break;
                case JO_JMP: *ppc = k->lblpos[j->imm]; break;
                case JO_JT: if (s[j->d]) *ppc = k->lblpos[j->imm]; break;
                case JO_JF: if (!s[j->d]) *ppc = k->lblpos[j->imm]; break;
                case JO_LBL: break;
                case JO_LDEL: {
                    int64_t ix = s[j->b]; JFV *f = NULL; (void)f;
                    if (ix < 0 || ix >= x->an[j->a]) return 1;
                    int ak = j->g;
                    if (ak == AK_BOOL || ak == JAK_STR) s[j->d] = ((uint8_t *)x->araw[j->a])[ix]; else s[j->d] = ((int64_t *)x->araw[j->a])[ix];
                    break; }
        default: break;
    }
    return 0;
}
static int jit_run_ir(JKern *k, JCtx *x) {
    int64_t s[JIT_MAXSL];
    JUndo *ulog = (JUndo *)x->logbase;
    const JI *code = k->code; int n = k->n;
    int64_t i = x->start, step = x->step, end = x->end;
    for (;;) {
        if (step > 0 ? i >= end : i <= end) return 0;
        s[0] = i; int nu = 0; int pc = 0;
        for (;;) {
            if (pc >= n) return 0;
            const JI *j = &code[pc++];
            switch (j->op) {
                default: if (jit_exec_op(k, x, s, j, &pc)) goto deopt; break;
                case JO_STEL: {
                    int64_t ix = s[j->b];
                    if (ix < 0 || ix >= x->an[j->a] || nu >= k->logcap) goto deopt;
                    int ak = j->g;
                    if (ak == AK_BOOL) { uint8_t *p = (uint8_t *)x->araw[j->a] + ix; ulog[nu].p = p; ulog[nu].old = *p; ulog[nu].sz = 1; nu++; *p = (uint8_t)(s[j->d] != 0); }
                    else { int64_t *p = (int64_t *)x->araw[j->a] + ix; ulog[nu].p = p; ulog[nu].old = (uint64_t)*p; ulog[nu].sz = 8; nu++; *p = s[j->d]; }
                    break; }
                case JO_PUSH: {
                    int64_t n = x->an[j->a];
                    if (nu >= k->logcap) goto deopt;
                    if (n >= x->acap[j->a]) { x->why = 1; goto deopt; }
                    ulog[nu].p = &x->an[j->a]; ulog[nu].old = (uint64_t)n; ulog[nu].sz = 8; nu++;
                    if (j->g == AK_BOOL) ((uint8_t *)x->araw[j->a])[n] = (uint8_t)(s[j->d] != 0); else ((int64_t *)x->araw[j->a])[n] = s[j->d];
                    x->an[j->a] = n + 1; break; }
                case JO_CONT: goto next_iter;
                case JO_STOP: return 1;
            }
            continue;
        deopt:
            if (jit_debug > 0) fprintf(stderr, "[jit] ir deopt pc=%d op=%d i=%lld nu=%d\n", pc - 1, code[pc - 1].op, (long long)i, nu);
            while (nu > 0) { nu--; if (ulog[nu].sz == 1) *(uint8_t *)ulog[nu].p = (uint8_t)ulog[nu].old; else *(uint64_t *)ulog[nu].p = ulog[nu].old; }
            x->deopt_i = i; return 2;
        }
    next_iter:
        if (__builtin_add_overflow(i, step, &i)) return 0;
    }
}

/* рекурсивная функция в исполнителе на C (режим 1, он же эталон для машинного кода). 0 — результат в *res, 1 — отказ */
static int jit_fn_ir(JKern *k, JCtx *x, const int64_t *args, int64_t *res) {
    int64_t need = (int64_t)k->nslots * 8 + 192;
    if (x->depth + need > x->budget) return 1;
    int64_t s[k->nslots];
    for (int i = 0; i < k->np; i++) s[i] = args[i];
    x->depth += need;
    const JI *code = k->code; int n = k->n, pc = 0;
    for (;;) {
        if (pc >= n) { x->depth -= need; return 1; }
        const JI *j = &code[pc++];
        switch (j->op) {
            case JO_CALLS: {
                int64_t a[8], r; for (int q = 0; q < (int)j->imm; q++) a[q] = s[j->a + q];
                if (jit_fn_ir(k, x, a, &r)) { x->depth -= need; return 1; }
                s[j->d] = r; break; }
            case JO_RET: *res = s[j->a]; x->depth -= need; return 0;
            default: if (jit_exec_op(k, x, s, j, &pc)) { x->depth -= need; return 1; }
        }
    }
}

/* --jit-dump DIR: сырые байты машинного кода, по файлу на ядро */
static void jit_dump(const JKern *k, const void *code, size_t len) {
    const char *dir = getenv("PRISM_JITDUMPDIR"); if (!dir || !*dir) return;
    char path[768]; FILE *f = NULL;
    for (int q = 1; q < 1000; q++) {
        char tail[16] = ""; if (q > 1) snprintf(tail, sizeof tail, "_%d", q);
        if (k->fn) snprintf(path, sizeof path, "%s/fn_%.64s%s.bin", dir, k->dname ? k->dname : "f", tail);
        else snprintf(path, sizeof path, "%s/line%d_%s%s.bin", dir, k->dline, k->pipek ? "pipeline" : "loop", tail);
        FILE *old = fopen(path, "rb"); if (old) { fclose(old); continue; }
        f = fopen(path, "wb"); break;
    }
    if (!f) { fprintf(stderr, "jit-dump: cannot write into %s\n", dir); return; }
    fwrite(code, 1, len, f); fclose(f);
    fprintf(stderr, "jit-dump: %s (%zu bytes)\n", path, len);
}
static int jit_native_compile(JKern *k);
static int jit_native_run(JKern *k, JCtx *x);
static int jit_native_run_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res);
static int jit_a64_check_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res, const char *dir);
static int jit_a64_check(JKern *k, JCtx *x, const char *dir);
/* по умолчанию JIT включён там, где есть машинный код (переносимый исполнитель на простых циклах не быстрее интерпретатора) */
#if !defined(PRISM_NO_JIT_NATIVE) && (defined(__aarch64__) || (defined(__x86_64__) && (defined(__linux__) || defined(__APPLE__))))
#define JIT_DEFAULT 2
#else
#define JIT_DEFAULT 0
#endif
static int jit_mode(VM *vm) {
    if (vm->jit < 0) { const char *e = getenv("PRISM_JIT"); vm->jit = e && *e ? atoi(e) : JIT_DEFAULT; }
    return vm->jit;
}
/* 0 — не подошло/деоптимизация (продолжает интерпретатор с it->i), 1 — цикл выполнен целиком */
static int jit_try_pipe(VM *vm, Clause *c, Env *fenv, Iter *it);
static int jit_why_on(void) { static int on = -1; if (on < 0) on = getenv("PRISM_JITWHY") != NULL; return on; }
static int jit_try(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (it->kind == SK_MAP || it->kind == SK_FILTER) return jit_try_pipe(vm, c, fenv, it);
    int isarr = it->kind == SK_ARR, kk = 0;
    if (c->jstate == 2 || vm->wid != 0 || !jit_mode(vm) || (!isarr && (it->kind != SK_RANGE || !it->hasE || it->done)) || c->np != 1 || c->async) return 0;
    if (isarr) {   /* массив чисел/булевых или строк-символов (результат .chars()) */
        Arr *a = it->a; if (!a->kind && a->n >= JIT_MINTRIPS) arr_try_compact(vm, a);
        kk = a->kind ? a->kind : (a->n > 0 && a->g[0].t == T_STR ? 9 : -1);
        if (kk < 0 || (!a->kind && a->n > 0 && a->g[0].t != T_STR)) return 0;
    }
    int64_t st = isarr ? 1 : it->st, span = isarr ? it->a->n - it->i : (st > 0 ? it->e - it->i : it->i - it->e);
    if (span <= 0 || (st > 0 ? st : -st) <= 0) return 0;
    static int mintrips = -1;
    if (mintrips < 0) { const char *e = getenv("PRISM_JITMIN"); mintrips = e ? atoi(e) : JIT_MINTRIPS; }   /* для проверок: PRISM_JITMIN=1 включает JIT и на коротких циклах */
    if (span / (st > 0 ? st : -st) < mintrips) return 0;
    JKern *k = (JKern *)c->jk;
    if (!k) { k = jit_compile(vm, c, fenv, c->params[0]->name, isarr ? it->a : NULL, NULL); if (!k) { c->jstate = 2; return 0; } c->jk = k; }
    if (k->iterk != (isarr ? kk : 0)) return 0;   /* ядро собрано для другого вида цикла */
    JCtx x; memset(&x, 0, sizeof x);
    if (isarr) { x.araw[0] = it->a->kind ? it->a->raw : (void *)it->a->g; x.an[0] = it->a->n; x.aobj[0] = it->a; x.acap[0] = it->a->cap; }
    if (!jit_bind(vm, k, fenv, &x, NULL)) { if (++c->jdeopt > 8) c->jstate = 2; return 0; }
    x.start = it->i; x.end = isarr ? it->a->n : it->e; x.step = st;
    int64_t entry = it->i;
    int r;
    for (;;) {
        if (getenv("PRISM_JITA64")) r = jit_a64_check(k, &x, getenv("PRISM_JITA64"));
        else if (jit_mode(vm) >= 2 && st > 0 && k->mcstate != 2) {
            if (!k->mcstate) k->mcstate = jit_native_compile(k) ? 1 : 2;
            r = k->mcstate == 1 ? jit_native_run(k, &x) : jit_run_ir(k, &x);
        } else r = jit_run_ir(k, &x);
        if (r == 2 && x.why == 1 && jit_grow(vm, k, &x)) { x.why = 0; x.start = x.deopt_i; continue; }
        break;
    }
    jit_sync(k, &x);
    if (k->nrare) {   /* есть ветки для интерпретатора: сколько бы раз ни выходили, лишь бы редко (не чаще 1 раза на 16 итераций) */
        k->niters += ((r == 2 ? x.deopt_i : x.end) - entry) / st;
        if (r != 2) return 1;
        it->i = x.deopt_i;
        if (++k->ndeopt > 8 && k->ndeopt * 16 > k->niters) { c->jstate = 2; if (jit_why_on()) fprintf(stderr, "jit-why: compiled loop switched off: the interpreter-only branch at line %d is taken too often\n", k->rline); }
        else it->resume = 1;
        return 0;
    }
    if (r == 2) { if (jit_debug > 0) fprintf(stderr, "[jit] deopt at i=%lld (loop %p)\n", (long long)x.deopt_i, (void *)c); it->i = x.deopt_i; if (it->kind == SK_RANGE && it->jres < 32) { it->jres++; it->resume = 1; } else if (++c->jdeopt > 8) c->jstate = 2; return 0; }
    return 1;
}

/* вызов рекурсивной функции из интерпретатора: 1 — результат в *out; 0 — не подошло, считает интерпретатор */
static int jit_try_fn(VM *vm, Clause *c, Fn *f, const Value *args, int nargs, Value *out) {
    if (c->fstate == 2 || vm->wid != 0 || !jit_mode(vm) || nargs != c->np) return 0;
    if (c->async || c->np < 1 || c->np > JIT_MAXARGS || !f->name || f->target) { c->fstate = 2; return 0; }
    int ty[JIT_MAXARGS];
    for (int i = 0; i < nargs; i++) { ty[i] = vt_ty(args[i].t); if (!ty[i]) return 0; }
    JKern *k = (JKern *)c->fk;
    if (!k) {
        for (int rty = JT_I; rty <= JT_B && !k; rty++) k = jit_compile_fn(vm, c, f, args, rty);
        if (!k) { c->fstate = 2; return 0; }
        c->fk = k; c->fstate = 1;
    }
    /* IR-исполнитель настоящей (нехвостовой) рекурсии вдвое медленнее интерпретатора (fib: 650 против 330 мс): такие функции — только машинным кодом */
    if (k->ncalls && (jit_mode(vm) < 2 || k->mcstate == 2)) { c->fstate = 2; return 0; }
    for (int i = 0; i < nargs; i++) if (k->pty[i] != ty[i]) return 0;
    JCtx x; memset(&x, 0, sizeof x);
    if (!jit_bind(vm, k, f->env, &x, NULL)) { if (++c->fdeopt > 8) c->fstate = 2; return 0; }
    int64_t a[JIT_MAXARGS], res = 0;
    for (int i = 0; i < nargs; i++) a[i] = ty[i] == JT_F ? jb(args[i].u.f) : ty[i] == JT_B ? (int64_t)args[i].u.b : args[i].u.i;
    static int64_t budget = -1;
    if (budget < 0) { const char *e = getenv("PRISM_JITSTACK"); budget = (e ? atoi(e) : 256) * 1024LL; }   /* КБ стека на одну рекурсию */
    volatile char probe = 0; x.budget = budget; x.stklim = (int64_t)(intptr_t)&probe - budget; (void)probe;
    int r;
    static const char *a64dir = (const char *)1; if (a64dir == (const char *)1) a64dir = getenv("PRISM_JITA64");
    if (a64dir) r = jit_a64_check_fn(k, &x, a, &res, a64dir);
    else if (jit_mode(vm) >= 2 && k->mcstate != 2) {
        if (!k->mcstate) k->mcstate = jit_native_compile(k) ? 1 : 2;
        if (k->mcstate != 1 && k->ncalls) { c->fstate = 2; return 0; }   /* нет машинного кода для этой платформы — считает интерпретатор */
        r = k->mcstate == 1 ? jit_native_run_fn(k, &x, a, &res) : jit_fn_ir(k, &x, a, &res);
    } else r = jit_fn_ir(k, &x, a, &res);
    if (r) { if (++c->fdeopt > 8) c->fstate = 2; return 0; }
    *out = k->rty == JT_F ? V_flt(jd(res)) : k->rty == JT_B ? V_bool((int)res) : V_int(res);
    return 1;
}

/* глубина вложенности циклов для каждой операции (обратный JMP на метку выше = цикл): регистры отдаются самым горячим слотам */
static void jit_loopdepth(const JKern *k, uint8_t *dep) {
    int lp[256]; for (int i = 0; i < 256; i++) lp[i] = -1;
    for (int i = 0; i < k->n; i++) { dep[i] = 0; if (k->code[i].op == JO_LBL && k->code[i].d >= 0 && k->code[i].d < 256) lp[k->code[i].d] = i; }
    for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_JMP) {
        int l = (int)k->code[i].imm; if (l < 0 || l >= 256 || lp[l] < 0 || lp[l] > i) continue;
        for (int q = lp[l]; q <= i; q++) if (dep[q] < 3) dep[q]++;
    }
}
/* ---------------------------------------------------------------- конвейеры */
typedef struct JPEnt { Clause *loop; int term, base, ns, kind[JP_MAXST]; Clause *cl[JP_MAXST]; JKern *k; int state, deopt; } JPEnt;
static JPEnt jp_cache[64]; static int jp_n;
static int jit_mintrips(void) {
    static int mt = -1;
    if (mt < 0) { const char *e = getenv("PRISM_JITMIN"); mt = e ? atoi(e) : JIT_MINTRIPS; }
    return mt;
}
static JPEnt *jp_find(VM *vm, Clause *loop, Env *fenv, Str *pname, JPipe *p) {
    for (int i = 0; i < jp_n; i++) {
        JPEnt *e = &jp_cache[i];
        if (e->loop != loop || e->term != p->term || e->base != p->base || e->ns != p->ns) continue;
        int same = 1; for (int q = 0; q < p->ns; q++) if (e->kind[q] != p->st[q].kind || e->cl[q] != &p->st[q].f->cl[0]) same = 0;
        if (same) return e;
    }
    if (jp_n >= 64) return NULL;
    JPEnt *e = &jp_cache[jp_n++]; memset(e, 0, sizeof *e);
    e->loop = loop; e->term = p->term; e->base = p->base; e->ns = p->ns;
    for (int q = 0; q < p->ns; q++) { e->kind[q] = p->st[q].kind; e->cl[q] = &p->st[q].f->cl[0]; }
    e->k = jit_compile(vm, loop, fenv, pname, NULL, p); e->state = e->k ? 1 : 2;
    return e;
}
/* запуск ядра конвейера; -1 — привязка не удалась, иначе код возврата ядра (0/1 — готово, 2 — откат) */
static int jp_run(VM *vm, JPEnt *e, JPipe *p, Env *fenv, JCtx *x) {
    JKern *k = e->k; Fn *stg[JP_MAXST];
    for (int q = 0; q < p->ns; q++) stg[q] = p->st[q].f;
    memset(x, 0, sizeof *x);
    if (p->base) { x->araw[0] = p->arr->raw; x->an[0] = p->arr->n; }
    if (!jit_bind(vm, k, fenv, x, stg)) return -1;
    x->start = p->lo; x->end = p->hi; x->step = p->step;
    int r;
    static const char *a64dir = (const char *)1; if (a64dir == (const char *)1) a64dir = getenv("PRISM_JITA64");
    if (a64dir) r = jit_a64_check(k, x, a64dir);
    else if (jit_mode(vm) >= 2 && k->mcstate != 2) {
        if (!k->mcstate) k->mcstate = jit_native_compile(k) ? 1 : 2;
        r = k->mcstate == 1 ? jit_native_run(k, x) : jit_run_ir(k, x);
    } else r = jit_run_ir(k, x);
    return r;
}
static int jp_from_iter(Iter *it, JPipe *p) {
    Iter *chain[JP_MAXST], *cur = it; int ns = 0;
    while (cur->kind == SK_MAP || cur->kind == SK_FILTER) { if (ns >= JP_MAXST || cur->f.t != T_FN || !cur->up) return 0; chain[ns++] = cur; cur = cur->up; }
    if (cur->kind == SK_RANGE) { if (!cur->hasE || cur->done || cur->st <= 0) return 0; p->base = 0; p->lo = cur->i; p->hi = cur->e; p->step = cur->st; }
    else if (cur->kind == SK_ARR) { Arr *a = cur->a; if (a->kind != AK_INT && a->kind != AK_FLT && a->kind != AK_BOOL) return 0; p->base = a->kind; p->arr = a; p->lo = cur->i; p->hi = a->n; p->step = 1; }
    else return 0;
    p->bit = cur; p->ns = ns;
    for (int q = 0; q < ns; q++) { Iter *s = chain[ns - 1 - q]; p->st[q].kind = s->kind; p->st[q].f = s->f.u.fn; }
    return 1;
}
static int jit_try_pipe(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (vm->wid != 0 || !jit_mode(vm) || c->np != 1 || c->async) return 0;
    JPipe p; memset(&p, 0, sizeof p); p.term = JP_LOOP;
    if (!jp_from_iter(it, &p)) return 0;
    int64_t span = p.hi - p.lo; if (span <= 0 || span / p.step < jit_mintrips()) return 0;
    JPEnt *e = jp_find(vm, c, fenv, c->params[0]->name, &p);
    if (!e || e->state == 2) return 0;
    JCtx x; int r = jp_run(vm, e, &p, fenv, &x);
    if (r < 0) { if (++e->deopt > 8) e->state = 2; return 0; }
    if (r == 2) { p.bit->i = x.deopt_i; if (++e->deopt > 8) e->state = 2; return 0; }
    p.bit->i = p.hi;   /* источник исчерпан */
    return 1;
}
/* терминал конвейера (sum/count/avg/min/max) целиком; 1 — результат в *out, 0 — считает интерпретатор с нуля */
static int jit_pipe_term(VM *vm, JPipe *p, Value *out) {
    if (vm->wid != 0 || !jit_mode(vm)) return 0;
    if (p->base == 0 && p->hi <= p->lo) return 0;
    int64_t span = p->hi - p->lo; if (span <= 0 || span / p->step < jit_mintrips()) return 0;
    JPEnt *e = jp_find(vm, NULL, vm->globals, NULL, p);
    if (!e || e->state == 2) return 0;
    uint64_t rng0; memcpy(&rng0, &vm->rng, sizeof rng0);   /* на откате состояние random() возвращается: интерпретатор пройдёт конвейер заново */
    JCtx x; int r = jp_run(vm, e, p, vm->globals, &x);
    if (r != 0 && r != 1) { memcpy(&vm->rng, &rng0, sizeof rng0); if (++e->deopt > 8) e->state = 2; return 0; }
    JKern *k = e->k; int aty = JT_I;
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].spec == 1) aty = k->fv[i].ty;
    int64_t acc = x.out[0], cnt = p->term == JP_COUNT ? acc : x.out[1];
    switch (p->term) {
        case JP_COUNT: *out = V_int(acc); break;
        case JP_SUM: *out = cnt == 0 ? V_int(0) : aty == JT_F ? V_flt(jd(acc)) : V_int(acc); break;
        case JP_AVG: *out = cnt == 0 ? V_none() : V_flt((aty == JT_F ? jd(acc) : (double)acc) / (double)cnt); break;
        default: *out = cnt == 0 ? V_none() : aty == JT_F ? V_flt(jd(acc)) : V_int(acc); break;
    }
    return 1;
}
#undef malloc
#undef calloc
#undef realloc
#undef free
