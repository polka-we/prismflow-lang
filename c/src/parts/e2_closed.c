#define malloc(n) gm_malloc(n)
#define calloc(a, b) gm_calloc(a, b)
#define realloc(p, n) gm_realloc(p, n)
#define free(p) gm_free(p)
/* Замкнутые формулы вместо перебора: range(...).map(f)...filter(p)....sum() / .count() считаются без прохода по элементам,
   если f — многочлен степени <= 3 от элемента, а p — набор сравнений многочленов и условий вида (...) % m == r, связанных and/or/not.
   Результат — тот же, что у обычного вычисления (точная арифметика в 128 битах; при любом сомнении возвращается 0 — считает обычный путь).
   Одинаково работает в интерпретаторе и под JIT. Выключается PRISM_CLOSED=0 / --no-closed. */
typedef __int128 i128;
#define CL_MAXM 4096
#define CL_NEG_INF INT64_MIN
#define CL_POS_INF INT64_MAX
typedef struct CPoly { i128 c[5]; int d; } CPoly;   /* c[0] + c[1]*x + ... ; d — степень (>= 0) */
typedef struct CSet { int64_t L, H; int M; uint8_t bm[CL_MAXM]; int hasbm; } CSet;   /* x in [L, H] и (hasbm ? bm[x mod M] : всё) */
typedef struct CS { VM *vm; Env *env; Str *pn; CPoly P; int ok; Str *forbid[8]; int nforbid; } CS;   /* forbid — переменные, которые тело цикла меняет: читать их как константы нельзя */

static int closed_on(void) {
    static int on = -1;
    if (g_watching) return 0;
    if (on < 0) { const char *e = getenv("PRISM_CLOSED"); on = e ? atoi(e) != 0 : 1; }
    return on;
}
static i128 c_add(CS *s, i128 a, i128 b) { i128 r; if (__builtin_add_overflow(a, b, &r)) { s->ok = 0; return 0; } return r; }
static i128 c_sub(CS *s, i128 a, i128 b) { i128 r; if (__builtin_sub_overflow(a, b, &r)) { s->ok = 0; return 0; } return r; }
static i128 c_mul(CS *s, i128 a, i128 b) { i128 r; if (__builtin_mul_overflow(a, b, &r)) { s->ok = 0; return 0; } return r; }
static i128 c_fdiv(i128 a, i128 b) { i128 q = a / b; if ((a % b != 0) && ((a < 0) != (b < 0))) q--; return q; }
static i128 c_cdiv(i128 a, i128 b) { return -c_fdiv(-a, b); }
static i128 c_fmod(i128 a, i128 m) { i128 r = a % m; if (r != 0 && ((r < 0) != (m < 0))) r += m; return r; }
static int64_t c_gcd64(int64_t a, int64_t b) { while (b) { int64_t t = a % b; a = b; b = t; } return a < 0 ? -a : a; }

static int c_isparam(CS *s, Node *n) { return n->type == N_IDENT && n->name == s->pn; }
/* значение внешней переменной-целого (None → ok=0) */
static i128 c_outer(CS *s, Node *n) {
    for (int i = 0; i < s->nforbid; i++) if (s->forbid[i] == n->name) { s->ok = 0; return 0; }
    int cr = 0; Var *v = env_find_o(s->env, n->name, &cr, s->vm->own);
    if (!v || v->v.t != T_INT) { s->ok = 0; return 0; }
    return v->v.u.i;
}
static CPoly cp_const(i128 v) { CPoly p; memset(&p, 0, sizeof p); p.c[0] = v; return p; }
static CPoly cp_op(CS *s, int op, CPoly a, CPoly b) {
    CPoly r; memset(&r, 0, sizeof r);
    if (op == OP_MUL) {
        if (a.d + b.d > 4) { s->ok = 0; return r; }
        for (int i = 0; i <= a.d; i++) for (int j = 0; j <= b.d; j++) r.c[i + j] = c_add(s, r.c[i + j], c_mul(s, a.c[i], b.c[j]));
        r.d = a.d + b.d;
    } else {
        r.d = a.d > b.d ? a.d : b.d;
        for (int i = 0; i <= r.d; i++) r.c[i] = op == OP_ADD ? c_add(s, a.c[i], b.c[i]) : c_sub(s, a.c[i], b.c[i]);
    }
    while (r.d > 0 && r.c[r.d] == 0) r.d--;
    return r;
}
static i128 cp_eval(CS *s, CPoly *p, i128 x) { i128 r = 0; for (int i = p->d; i >= 0; i--) r = c_add(s, c_mul(s, r, x), p->c[i]); return r; }
/* выражение как многочлен от элемента (без % и сравнений) */
static CPoly c_poly(CS *s, Node *n) {
    if (!s->ok) return cp_const(0);
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) { s->ok = 0; return cp_const(0); } return cp_const(n->v.u.i);
        case N_IDENT: if (c_isparam(s, n)) return s->P; return cp_const(c_outer(s, n));
        case N_UN: if (n->op != OP_NEG) { s->ok = 0; return cp_const(0); } { CPoly a = c_poly(s, n->a); return cp_op(s, OP_SUB, cp_const(0), a); }
        case N_BIN:
            if (n->op != OP_ADD && n->op != OP_SUB && n->op != OP_MUL) { s->ok = 0; return cp_const(0); }
            { CPoly a = c_poly(s, n->a), b = c_poly(s, n->b); if (!s->ok) return cp_const(0); CPoly r = cp_op(s, n->op, a, b); if (r.d > 3) s->ok = 0; return r; }
        default: s->ok = 0; return cp_const(0);
    }
}
/* значение выражения (с %) при конкретном x */
static i128 c_eval(CS *s, Node *n, i128 x) {
    if (!s->ok) return 0;
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) { s->ok = 0; return 0; } return n->v.u.i;
        case N_IDENT: if (c_isparam(s, n)) return cp_eval(s, &s->P, x); return c_outer(s, n);
        case N_UN: if (n->op != OP_NEG) { s->ok = 0; return 0; } return c_sub(s, 0, c_eval(s, n->a, x));
        case N_BIN: {
            i128 a = c_eval(s, n->a, x), b = c_eval(s, n->b, x); if (!s->ok) return 0;
            switch (n->op) {
                case OP_ADD: return c_add(s, a, b);
                case OP_SUB: return c_sub(s, a, b);
                case OP_MUL: return c_mul(s, a, b);
                case OP_MOD: if (b == 0) { s->ok = 0; return 0; } return c_fmod(a, b);
                default: s->ok = 0; return 0;
            }
        }
        default: s->ok = 0; return 0;
    }
}
/* период выражения по x: 1 — константа, m > 1 — зависит только от x mod m, 0 — зависит от x иначе (многочлен) */
static int64_t c_period(CS *s, Node *n) {
    if (!s->ok) return 0;
    switch (n->type) {
        case N_INT: return 1;
        case N_IDENT: if (c_isparam(s, n)) return s->P.d == 0 ? 1 : 0; return 1;
        case N_UN: return c_period(s, n->a);
        case N_BIN: {
            int64_t a = c_period(s, n->a);
            if (n->op == OP_MOD) {
                i128 m = c_eval(s, n->b, 0); if (!s->ok || c_period(s, n->b) != 1 || m <= 0 || m > CL_MAXM) { s->ok = 0; return 0; }
                return a ? a : (int64_t)m;
            }
            int64_t b = c_period(s, n->b);
            if (!a || !b) return 0;
            { int64_t g = c_gcd64(a, b); i128 l = (i128)a / g * b; if (l > CL_MAXM) { s->ok = 0; return 0; } return (int64_t)l; }
        }
        default: s->ok = 0; return 0;
    }
}
static void cs_all(CSet *t) { memset(t, 0, sizeof *t); t->L = CL_NEG_INF; t->H = CL_POS_INF; t->M = 1; }
static void cs_empty(CSet *t) { cs_all(t); t->L = 1; t->H = 0; }
static int c_cmp_hold(int op, i128 a, i128 b) {   /* a op b */
    switch (op) { case OP_EQ: return a == b; case OP_NE: return a != b; case OP_LT: return a < b; case OP_GT: return a > b; case OP_LE: return a <= b; default: return a >= b; }
}
static int c_flip(int op) { switch (op) { case OP_LT: return OP_GT; case OP_GT: return OP_LT; case OP_LE: return OP_GE; case OP_GE: return OP_LE; default: return op; } }
static void cs_clip(CSet *t, i128 lo, i128 hi) {   /* [lo, hi] — уже в пределах int64 или бесконечность */
    if (lo > (i128)t->L) t->L = lo > (i128)CL_POS_INF ? CL_POS_INF : (int64_t)lo;
    if (hi < (i128)t->H) t->H = hi < (i128)CL_NEG_INF ? CL_NEG_INF : (int64_t)hi;
    if (lo > (i128)CL_POS_INF || hi < (i128)CL_NEG_INF) { t->L = 1; t->H = 0; }
}
static CSet c_set(CS *s, Node *n);
static CSet c_cmp(CS *s, Node *n) {
    CSet t; cs_all(&t);
    int op = n->op;
    /* 1) обе части — многочлены: разность a*x + b OP 0 */
    CS s2 = *s; CPoly pl = c_poly(&s2, n->a), pr = c_poly(&s2, n->b);
    if (s2.ok) {
        CPoly D = cp_op(&s2, OP_SUB, pl, pr); if (!s2.ok) { s->ok = 0; return t; }
        if (D.d == 0) { if (!c_cmp_hold(op, D.c[0], 0)) cs_empty(&t); return t; }
        if (D.d != 1) { s->ok = 0; return t; }
        i128 a = D.c[1], b = D.c[0];
        if (a < 0) { a = -a; b = -b; op = c_flip(op); }
        i128 nb = -b;   /* a*x OP nb */
        switch (op) {
            case OP_LT: cs_clip(&t, CL_NEG_INF, c_fdiv(nb - 1, a)); break;
            case OP_LE: cs_clip(&t, CL_NEG_INF, c_fdiv(nb, a)); break;
            case OP_GT: cs_clip(&t, c_cdiv(nb + 1, a), CL_POS_INF); break;
            case OP_GE: cs_clip(&t, c_cdiv(nb, a), CL_POS_INF); break;
            case OP_EQ: if (c_fmod(nb, a) != 0) cs_empty(&t); else cs_clip(&t, nb / a, nb / a); break;
            default: if (c_fmod(nb, a) != 0) break; s->ok = 0; break;   /* != c : дополнение точки — не интервал */
        }
        return t;
    }
    /* 2) обе части периодичны (или константы): таблица по x mod M */
    CS s3 = *s; s3.ok = 1;
    int64_t pa = c_period(&s3, n->a), pb = c_period(&s3, n->b);
    if (!s3.ok || !pa || !pb) { s->ok = 0; return t; }
    int64_t g = c_gcd64(pa, pb); i128 l = (i128)pa / g * pb; if (l > CL_MAXM) { s->ok = 0; return t; }
    t.M = (int)l; t.hasbm = 1;
    for (int r = 0; r < t.M && s3.ok; r++) { i128 va = c_eval(&s3, n->a, r), vb = c_eval(&s3, n->b, r); t.bm[r] = (uint8_t)c_cmp_hold(op, va, vb); }
    if (!s3.ok) s->ok = 0;
    return t;
}
static int cs_same_iv(const CSet *a, const CSet *b) { return a->L == b->L && a->H == b->H; }
static CSet c_set(CS *s, Node *n) {
    CSet t; cs_all(&t);
    if (!s->ok) return t;
    if (n->type == N_BOOL) { if (!n->v.u.b) cs_empty(&t); return t; }
    if (n->type == N_UN && n->op == OP_NOT) {
        CSet a = c_set(s, n->a); if (!s->ok) return t;
        if (a.L > a.H) { cs_all(&t); return t; }
        if (!a.hasbm) {
            if (a.L == CL_NEG_INF && a.H == CL_POS_INF) { cs_empty(&t); return t; }
            if (a.L == CL_NEG_INF) { t.L = a.H + 1; return t; }
            if (a.H == CL_POS_INF) { t.H = a.L - 1; return t; }
            s->ok = 0; return t;
        }
        if (a.L == CL_NEG_INF && a.H == CL_POS_INF) { t = a; for (int r = 0; r < t.M; r++) t.bm[r] = !t.bm[r]; return t; }
        s->ok = 0; return t;
    }
    if (n->type == N_BIN && (n->op == OP_AND || n->op == OP_OR)) {
        CSet a = c_set(s, n->a), b = c_set(s, n->b); if (!s->ok) return t;
        if (n->op == OP_AND) {
            if (a.L > a.H || b.L > b.H) { cs_empty(&t); return t; }
            t.L = a.L > b.L ? a.L : b.L; t.H = a.H < b.H ? a.H : b.H;
            if (a.hasbm || b.hasbm) {
                int64_t g = c_gcd64(a.M, b.M); i128 l = (i128)a.M / g * b.M; if (l > CL_MAXM) { s->ok = 0; return t; }
                t.M = (int)l; t.hasbm = 1;
                for (int r = 0; r < t.M; r++) t.bm[r] = (uint8_t)((a.hasbm ? a.bm[r % a.M] : 1) && (b.hasbm ? b.bm[r % b.M] : 1));
            }
            return t;
        }
        if (a.L > a.H) return b;
        if (b.L > b.H) return a;
        if (!cs_same_iv(&a, &b)) {   /* объединение разных интервалов — не наш вид (кроме «всё» с одной стороны) */
            if (!a.hasbm && a.L == CL_NEG_INF && a.H == CL_POS_INF) return a;
            if (!b.hasbm && b.L == CL_NEG_INF && b.H == CL_POS_INF) return b;
            s->ok = 0; return t;
        }
        t.L = a.L; t.H = a.H;
        if (!a.hasbm || !b.hasbm) return t;   /* одно из условий — «всё» на этом интервале */
        { int64_t g = c_gcd64(a.M, b.M); i128 l = (i128)a.M / g * b.M; if (l > CL_MAXM) { s->ok = 0; return t; }
          t.M = (int)l; t.hasbm = 1; for (int r = 0; r < t.M; r++) t.bm[r] = (uint8_t)(a.bm[r % a.M] || b.bm[r % b.M]); }
        return t;
    }
    if (n->type == N_BIN && (n->op == OP_EQ || n->op == OP_NE || n->op == OP_LT || n->op == OP_GT || n->op == OP_LE || n->op == OP_GE)) return c_cmp(s, n);
    s->ok = 0; return t;
}
/* простая функция одного аргумента-выражение */
static Clause *c_fn_clause(Fn *f) {
    if (f->target || f->multi || f->ncl != 1) return NULL;
    Clause *cl = &f->cl[0];
    if (!cl->simple) clause_classify(cl);
    if (cl->simple != 1 || cl->async || cl->np != 1 || cl->isBlock || !cl->expr) return NULL;
    return cl;
}
/* i128 → Value, если помещается в int64 */
static int c_tovalue(i128 r, Value *out) {
    if (r > (i128)INT64_MAX || r < (i128)INT64_MIN) return 0;
    *out = V_int((int64_t)r); return 1;
}
/* Σ P(x) (isum) или количество элементов по x = lo + st*k, k < K, x из множества S; 0 — не удалось (считает обычный путь) */
static int c_reduce(CS *cs_, int64_t lo, int64_t st, i128 K, CSet *Sp, CPoly *Pp, int isum, i128 *res) {
    CS cs = *cs_; CSet S = *Sp; cs.P = *Pp;
    /* ограничение интервала → диапазон индексов k, x = lo + st*k */
    i128 kmin = 0, kmax = K - 1;
    if (S.L > S.H) { kmax = -1; }
    else {
        if (S.L != CL_NEG_INF) { i128 k = c_cdiv((i128)S.L - lo, st); if (k > kmin) kmin = k; }
        if (S.H != CL_POS_INF) { i128 k = c_fdiv((i128)S.H - lo, st); if (k < kmax) kmax = k; }
    }
    i128 cnt = 0, sum = 0;
    if (kmax >= kmin) {
        int Mk = 1; int64_t sm = c_gcd64(S.hasbm ? S.M : 1, st);
        if (S.hasbm) { Mk = S.M / (int)sm; if (K < 2 * (i128)S.M) return 0; }
        int jn = Mk; if ((i128)jn > kmax - kmin + 1) jn = (int)(kmax - kmin + 1);
        for (i128 jj = 0; jj < jn; jj++) {
            i128 j = (kmin / Mk) * Mk + jj;   /* класс по модулю Mk, начиная с kmin */
            /* перебираем остатки по модулю Mk: r = (kmin + jj) mod Mk */
            i128 r = c_fmod(kmin + jj, Mk);
            i128 xr = c_fmod((i128)lo + (i128)st * r, S.hasbm ? S.M : 1);
            if (S.hasbm && !S.bm[xr]) continue;
            (void)j;
            i128 t0 = c_cdiv(kmin - r, Mk), t1 = c_fdiv(kmax - r, Mk);
            if (t1 < t0) continue;
            i128 nt = t1 - t0 + 1;
            cnt = c_add(&cs, cnt, nt);
            if (isum) {
                /* x = lo + st*(r + Mk*t) = A + B*t ; элемент = P(x) = Q(t) */
                CPoly lin = cp_const(0); lin.d = 1; lin.c[0] = c_add(&cs, lo, c_mul(&cs, st, r)); lin.c[1] = c_mul(&cs, st, Mk);
                CPoly Q = cp_const(0); CPoly pw = cp_const(1);   /* Q = sum P.c[e] * lin^e */
                for (int e = 0; e <= cs.P.d && cs.ok; e++) { CPoly term = pw; for (int z = 0; z <= term.d; z++) term.c[z] = c_mul(&cs, term.c[z], cs.P.c[e]); Q = cp_op(&cs, OP_ADD, Q, term); if (e < cs.P.d) pw = cp_op(&cs, OP_MUL, pw, lin); }
                /* Σ_{t=t0}^{t1} t^e через F_e(n) = Σ_{t<n} t^e */
                for (int e = 0; e <= Q.d && cs.ok; e++) {
                    i128 hi1 = t1 + 1, lo1 = t0, F1, F0;
                    #define CL_F(nv, e, out) do { i128 nn = (nv); switch (e) { \
                        case 0: out = nn; break; \
                        case 1: out = c_mul(&cs, nn, nn - 1) / 2; break; \
                        case 2: { i128 u = c_mul(&cs, nn - 1, nn); u = c_mul(&cs, u, 2 * nn - 1); out = u / 6; break; } \
                        case 3: { i128 u = c_mul(&cs, nn, nn - 1) / 2; out = c_mul(&cs, u, u); break; } \
                        default: { i128 m_ = nn - 1, u = c_mul(&cs, m_, m_ + 1); u = c_mul(&cs, u, 2 * m_ + 1); out = c_mul(&cs, u, 3 * c_mul(&cs, m_, m_ + 1) - 1) / 30; break; } } } while (0)
                    CL_F(hi1, e, F1); CL_F(lo1, e, F0);
                    sum = c_add(&cs, sum, c_mul(&cs, Q.c[e], c_sub(&cs, F1, F0)));
                }
            }
        }
    }
    if (!cs.ok) return 0;
    *res = isum ? sum : cnt;
    return 1;
}
static int closed_term_try(VM *vm, Value src, const char *m, Value *a, int n, Value *out) {
    if (src.t != T_STREAM || !closed_on()) return 0;
    int isum = !strcmp(m, "sum"), icount = !strcmp(m, "count");
    if (!isum && !icount) return 0;
    if (n > 1 || (isum && n != 0) || (n == 1 && a[0].t != T_FN)) return 0;
    /* цепочка map/filter от range */
    Value chain[8], cur = src; int ns = 0;
    while (cur.t == T_STREAM && (cur.u.sm->kind == SK_MAP || cur.u.sm->kind == SK_FILTER)) {
        if (ns >= 7 || cur.u.sm->f.t != T_FN) return 0;
        chain[ns++] = cur; cur = cur.u.sm->up;
    }
    if (cur.t != T_STREAM || cur.u.sm->kind != SK_RANGE) return 0;
    Stream *rs = cur.u.sm;
    if (!rs->hasE || rs->st <= 0) return 0;
    int64_t lo = rs->s, hi = rs->e, st = rs->st;
    if (hi <= lo) return 0;   /* пусто: пусть считает обычный путь (дёшево) */
    i128 K = ((i128)hi - lo + st - 1) / st;
    if (K < 64) return 0;
    CS cs; memset(&cs, 0, sizeof cs); cs.vm = vm; cs.ok = 1; cs.P = cp_const(0); cs.P.d = 1; cs.P.c[1] = 1;
    CSet S; cs_all(&S);
    int tot = ns + (n == 1 ? 1 : 0);
    for (int q = 0; q < tot && cs.ok; q++) {
        Fn *f; int kind;
        if (q < ns) { Stream *sm = chain[ns - 1 - q].u.sm; f = sm->f.u.fn; kind = sm->kind; } else { f = a[0].u.fn; kind = SK_FILTER; }
        Clause *cl = c_fn_clause(f); if (!cl) return 0;
        cs.env = f->env; cs.pn = cl->params[0]->name;
        if (kind == SK_MAP) { CPoly np = c_poly(&cs, cl->expr); if (!cs.ok) return 0; cs.P = np; }
        else {
            CSet t = c_set(&cs, cl->expr); if (!cs.ok) return 0;
            /* S = S and t */
            if (S.L > S.H || t.L > t.H) { cs_empty(&S); continue; }
            if (t.L > S.L) S.L = t.L;
            if (t.H < S.H) S.H = t.H;
            if (t.hasbm) {
                int64_t g = c_gcd64(S.M, t.M); i128 l = (i128)S.M / g * t.M; if (l > CL_MAXM) return 0;
                CSet u = S; u.M = (int)l; u.hasbm = 1;
                for (int r = 0; r < u.M; r++) u.bm[r] = (uint8_t)((S.hasbm ? S.bm[r % S.M] : 1) && t.bm[r % t.M]);
                S = u;
            }
        }
    }
    if (!cs.ok) return 0;
    i128 resv;
    if (!c_reduce(&cs, lo, st, K, &S, &cs.P, isum, &resv)) return 0;
    if (!c_tovalue(resv, out)) return 0;
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[closed] %s over %lld elements\n", m, (long long)K);
    return 1;
}

/* цикл range(...)::i -> тело, где тело — только `v += E` / `v -= E` (E — многочлен от i), в том числе под `is условие -> … else -> none`.
   Все изменения считаются заранее и применяются, только если получилось всё. 1 — цикл выполнен целиком. */
typedef struct CAcc { Var *v; int sign; CPoly E; CSet S; int has; } CAcc;
static int closed_loop_try(VM *vm, Clause *c, Env *fenv, Iter *it);
static int closed_loop_nest(VM *vm, Clause *c, Env *fenv, Iter *it);
static int closed_loop_tri(VM *vm, Clause *c, Env *fenv, Iter *it);
static int closed_loop_rec(VM *vm, Clause *c, Env *fenv, Iter *it);
static int closed_loop_acc(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (!closed_on() || it->kind != SK_RANGE || !it->hasE || it->st <= 0 || vm->wid != 0) return 0;
    int64_t lo = it->i, hi = it->e, st = it->st;
    if (hi <= lo) return 0;
    i128 K = ((i128)hi - lo + st - 1) / st; if (K < 64) return 0;
    Node *body[8]; int nb = 0;
    if (c->isBlock) { if (c->nbody < 1 || c->nbody > 8) return 0; for (int i = 0; i < c->nbody; i++) body[nb++] = c->body[i]; }
    else if (c->expr) body[nb++] = c->expr; else return 0;
    CS cs; memset(&cs, 0, sizeof cs); cs.vm = vm; cs.env = fenv; cs.pn = c->params[0]->name; cs.ok = 1; cs.P = cp_const(0); cs.P.d = 1; cs.P.c[1] = 1;
    /* 1) цели присваиваний (имена, которые нельзя читать как константы) */
    struct { Node *asg; Node *cond; } items[8]; int ni = 0;
    for (int i = 0; i < nb; i++) {
        Node *st1 = body[i];
        if (st1->type == N_ASSIGN) { if (ni >= 8) return 0; items[ni].asg = st1; items[ni++].cond = NULL; }
        else if (st1->type == N_IS) {
            /* is условие -> присваивание [else -> none] */
            if (st1->n < 1 || st1->n > 2) return 0;
            Node *a0 = st1->list[0]; if (!a0->a) return 0;
            Node *as = a0->flag ? (a0->n == 1 ? a0->list[0] : NULL) : a0->b;   /* одна строка или блок из одной строки */
            if (!as || as->type != N_ASSIGN) return 0;
            if (st1->n == 2) { Node *a1 = st1->list[1]; Node *e1 = a1->flag ? (a1->n == 1 ? a1->list[0] : NULL) : a1->b; if (a1->a || !e1 || e1->type != N_NONE) return 0; }
            if (ni >= 8) return 0; items[ni].asg = as; items[ni++].cond = a0->a;
        } else return 0;
    }
    Var *vars[8]; int sg[8];
    for (int i = 0; i < ni; i++) {
        Node *a = items[i].asg;
        if ((a->op != 2 && a->op != 3) || a->a->type != N_IDENT || a->a->name == cs.pn) return 0;
        for (int j = 0; j < i; j++) if (vars[j]->name == a->a->name) return 0;
        int cr = 0; Var *v = env_find_o(fenv, a->a->name, &cr, vm->own);
        if (!v || v->v.t != T_INT || !v->mut || v->frozen || (cr & 1) || (v >= vm->globals->vars && v < vm->globals->vars + vm->globals->n)) return 0;
        vars[i] = v; sg[i] = a->op == 2 ? 1 : -1; cs.forbid[cs.nforbid++] = a->a->name;
    }
    /* 2) для каждого присваивания: условие → множество, правая часть → многочлен */
    i128 delta[8];
    for (int i = 0; i < ni; i++) {
        CSet S; cs_all(&S);
        if (items[i].cond) { S = c_set(&cs, items[i].cond); if (!cs.ok) return 0; }
        CPoly E = c_poly(&cs, items[i].asg->b); if (!cs.ok) return 0;
        CPoly X = cp_const(0); X.d = 1; X.c[1] = 1;
        i128 sm;
        if (S.L > S.H) sm = 0;
        else if (!c_reduce(&cs, lo, st, K, &S, &E, 1, &sm)) return 0;
        delta[i] = sg[i] > 0 ? sm : -sm; (void)X;
    }
    for (int i = 0; i < ni; i++) { i128 nv = (i128)vars[i]->v.u.i + delta[i]; if (nv > (i128)INT64_MAX || nv < (i128)INT64_MIN) return 0; }
    for (int i = 0; i < ni; i++) vars[i]->v = V_int((int64_t)((i128)vars[i]->v.u.i + delta[i]));
    it->done = 1;
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[closed] loop of %lld iterations, %d assignments\n", (long long)K, ni);
    return 1;
}

/* ---------------------------------------------------------------- автомемоизация чистых рекурсивных функций
   Функция подходит, если в ней >= 2 рекурсивных вызова себя (перекрывающиеся подзадачи), все аргументы — целые, а тело использует только
   параметры, локальные имена, числа, арифметику/сравнения/логику, is/return и abs/min/max/div/gcd/int. Результаты (целые/логические)
   запоминаются по набору аргументов; если за первые обращения повторов почти нет — память освобождается и функция вызывается как раньше. */
typedef struct MemoE { int64_t k[3]; Value v; uint8_t used; } MemoE;
typedef struct Memo { MemoE *e; size_t cap, n; uint64_t hits, miss; } Memo;
typedef struct MS { VM *vm; Fn *fn; Clause *c; Str *loc[16]; int nloc; int selfc; int ok; } MS;
static int ms_isloc(MS *s, Str *n) { for (int i = 0; i < s->c->np; i++) if (s->c->params[i]->name == n) return 1; for (int i = 0; i < s->nloc; i++) if (s->loc[i] == n) return 1; return 0; }
static void ms_scan(MS *s, Node *n) {
    if (!s->ok || !n) return;
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) s->ok = 0; return;
        case N_BOOL: case N_NONE: return;
        case N_IDENT: if (!ms_isloc(s, n->name)) s->ok = 0; return;
        case N_UN: ms_scan(s, n->a); return;
        case N_BIN:
            switch (n->op) { case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD: case OP_EQ: case OP_NE: case OP_LT: case OP_GT: case OP_LE: case OP_GE: case OP_AND: case OP_OR: case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR: break; default: s->ok = 0; return; }
            ms_scan(s, n->a); ms_scan(s, n->b); return;
        case N_RETURN: ms_scan(s, n->a); return;
        case N_ASSIGN:
            if (n->op != 1 || n->a->type != N_IDENT || s->nloc >= 16) { s->ok = 0; return; }
            { int cr = 0; Str *nm = n->a->name; if (!ms_isloc(s, nm) && env_find_o(s->fn->env, nm, &cr, s->vm->own)) { s->ok = 0; return; } if (!ms_isloc(s, nm)) s->loc[s->nloc++] = nm; }
            ms_scan(s, n->b); return;
        case N_IS:
            for (int i = 0; i < n->n && s->ok; i++) {
                Node *arm = n->list[i]; ms_scan(s, arm->a);
                if (arm->flag) { for (int j = 0; j < arm->n; j++) ms_scan(s, arm->list[j]); } else ms_scan(s, arm->b);
            }
            return;
        case N_CALL: {
            if (n->a->type != N_IDENT) { s->ok = 0; return; }
            Str *nm = n->a->name;
            if (!ms_isloc(s, nm)) {
                int cr = 0; Var *v = env_find_o(s->fn->env, nm, &cr, s->vm->own);
                if (!v) { s->ok = 0; return; }
                if (v->v.t == T_FN && v->v.u.fn == s->fn) { if (n->n != s->c->np) { s->ok = 0; return; } s->selfc++; }
                else if (v->v.t == T_NAT && NATNAMES[v->v.u.nat] && (!strcmp(NATNAMES[v->v.u.nat], "abs") || !strcmp(NATNAMES[v->v.u.nat], "min") || !strcmp(NATNAMES[v->v.u.nat], "max") || !strcmp(NATNAMES[v->v.u.nat], "div") || !strcmp(NATNAMES[v->v.u.nat], "gcd") || !strcmp(NATNAMES[v->v.u.nat], "int"))) { }
                else { s->ok = 0; return; }
            } else { s->ok = 0; return; }
            for (int i = 0; i < n->n; i++) ms_scan(s, n->list[i]);
            return;
        }
        default: s->ok = 0; return;
    }
}
static int memo_ok(VM *vm, Clause *c, Fn *fn) {
    if (c->mstate) return c->mstate == 1;
    c->mstate = 2;
    if (!closed_on() || c->async || c->simple != 1 || c->np < 1 || c->np > 3) return 0;
    MS s; memset(&s, 0, sizeof s); s.vm = vm; s.fn = fn; s.c = c; s.ok = 1;
    if (c->isBlock) { for (int i = 0; i < c->nbody; i++) ms_scan(&s, c->body[i]); } else ms_scan(&s, c->expr);
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[memo] %s: ok=%d selfcalls=%d\n", fn->name ? fn->name->s : "?", s.ok, s.selfc);
    if (!s.ok || s.selfc < 2) return 0;
    c->mstate = 1; return 1;
}
static uint64_t memo_hash(const int64_t *k, int np) { uint64_t h = 1469598103934665603ULL; for (int i = 0; i < np; i++) { h ^= (uint64_t)k[i] + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); h *= 1099511628211ULL; } h ^= h >> 29; return h; }
static Value memo_plain(VM *vm, Clause *c, Fn *fn, Value *av, int np) {
    if (!c->vmstate && vm->wid == 0) vm_try_compile(vm, c, fn->env);
    if (c->vmstate == 1 && VM_OK(c, 0)) {
        if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
        Value r = vm_exec(vm, c->code, fn->env, av, np, 0);
        vm->depth--; return r;
    }
    if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
    Env *e2 = env_new(vm, fn->env, 0);
    for (int i = 0; i < np; i++) { Var *x = &e2->inl[i]; x->name = c->params[i]->name; MARK_MUT(x->name); x->v = av[i]; x->mut = 1; x->param = 1; x->frozen = 0; x->w = 0; }
    e2->n = np;
    Value result = run_clause(vm, c, e2);
    env_release(vm, e2); vm->depth--;
    return result;
}
#define MEMO_MAX (1u << 20)
static Value memo_call(VM *vm, Clause *c, Fn *fn, Value *av, int np) {
    int64_t k[3] = {0, 0, 0}; int keyed = 1;
    for (int i = 0; i < np; i++) { if (av[i].t != T_INT) keyed = 0; else k[i] = av[i].u.i; }
    Memo *m = (Memo *)c->memo;
    if (keyed) {
        if (!m) { m = (Memo *)calloc(1, sizeof *m); if (!m) return memo_plain(vm, c, fn, av, np); m->cap = 1024; m->e = (MemoE *)calloc(m->cap, sizeof(MemoE)); if (!m->e) { free(m); return memo_plain(vm, c, fn, av, np); } c->memo = m; }
        size_t i = memo_hash(k, np) & (m->cap - 1);
        while (m->e[i].used) {
            MemoE *e = &m->e[i];
            if (e->k[0] == k[0] && e->k[1] == k[1] && e->k[2] == k[2]) { m->hits++; return e->v; }
            i = (i + 1) & (m->cap - 1);
        }
        m->miss++;
    }
    Value r = memo_plain(vm, c, fn, av, np);
    if (keyed && !vm->ctl && r.t == T_BIG && r.u.big->n <= 64) {   /* большое число копируется из арены в постоянную память (не освобождается) */
        Big *src = r.u.big; Big *cp = (Big *)malloc(sizeof(Big) + sizeof(uint32_t) * (size_t)src->n);
        if (cp) { memcpy(cp, src, sizeof(Big) + sizeof(uint32_t) * (size_t)src->n); Value cv = r; cv.u.big = cp; r = cv; }
    }
    if (keyed && !vm->ctl && (r.t == T_INT || r.t == T_BOOL || r.t == T_BIG)) {
        m = (Memo *)c->memo;
        if (m && m->n < MEMO_MAX) {
            if ((m->n + 1) * 2 > m->cap) {   /* рост таблицы вдвое */
                size_t nc = m->cap * 2; MemoE *ne = (MemoE *)calloc(nc, sizeof(MemoE));
                if (ne) {
                    for (size_t q = 0; q < m->cap; q++) if (m->e[q].used) { size_t j = memo_hash(m->e[q].k, np) & (nc - 1); while (ne[j].used) j = (j + 1) & (nc - 1); ne[j] = m->e[q]; }
                    free(m->e); m->e = ne; m->cap = nc;
                }
            }
            if ((m->n + 1) * 2 <= m->cap) {
                size_t i = memo_hash(k, np) & (m->cap - 1);
                while (m->e[i].used) i = (i + 1) & (m->cap - 1);
                m->e[i].k[0] = k[0]; m->e[i].k[1] = k[1]; m->e[i].k[2] = k[2]; m->e[i].v = r; m->e[i].used = 1; m->n++;
            }
        }
        if (m && m->miss >= 20000 && m->hits * 8 < m->miss) { free(m->e); free(m); c->memo = NULL; c->mstate = 2; }   /* повторов почти нет — кэш не окупается */
    }
    return r;
}

/* ---------------------------------------------------------------- линейные рекуррентности
   range(n)::i -> тело из присваиваний `v := аффинное выражение от переменных-состояний` (временные имена внутри тела разрешены),
   если у всех присваиваний состояния один и тот же внешний `% M` — или его нет вообще. Итерация — матрица (k+1)x(k+1), n итераций — быстрое возведение в степень. */
#define CR_K 4
typedef struct CAff { i128 c[CR_K + 1]; } CAff;   /* коэффициенты при переменных состояния и свободный член (последний) */
typedef struct CRec { CS *cs; int k; Str *tn[8]; CAff tv[8]; int nt; Str *sn[CR_K]; CAff cur[CR_K]; } CRec;
static int cr_isconst(CRec *r, CAff *a) { for (int i = 0; i < r->k; i++) if (a->c[i]) return 0; return 1; }
static CAff cr_expr(CRec *r, Node *n) {
    CAff z; memset(&z, 0, sizeof z);
    CS *s = r->cs; if (!s->ok) return z;
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) { s->ok = 0; return z; } z.c[r->k] = n->v.u.i; return z;
        case N_IDENT:
            if (n->name == s->pn) { s->ok = 0; return z; }
            for (int i = 0; i < r->k; i++) if (r->sn[i] == n->name) return r->cur[i];
            for (int i = 0; i < r->nt; i++) if (r->tn[i] == n->name) return r->tv[i];
            z.c[r->k] = c_outer(s, n); return z;
        case N_UN: if (n->op != OP_NEG) { s->ok = 0; return z; } { CAff a = cr_expr(r, n->a); for (int i = 0; i <= r->k; i++) a.c[i] = c_sub(s, 0, a.c[i]); return a; }
        case N_BIN: {
            if (n->op != OP_ADD && n->op != OP_SUB && n->op != OP_MUL) { s->ok = 0; return z; }
            CAff a = cr_expr(r, n->a), b = cr_expr(r, n->b); if (!s->ok) return z;
            if (n->op == OP_MUL) {
                CAff *cst = cr_isconst(r, &a) ? &a : cr_isconst(r, &b) ? &b : NULL, *oth = cst == &a ? &b : &a;
                if (!cst) { s->ok = 0; return z; }
                for (int i = 0; i <= r->k; i++) z.c[i] = c_mul(s, cst->c[r->k], oth->c[i]);
                return z;
            }
            for (int i = 0; i <= r->k; i++) z.c[i] = n->op == OP_ADD ? c_add(s, a.c[i], b.c[i]) : c_sub(s, a.c[i], b.c[i]);
            return z;
        }
        default: s->ok = 0; return z;
    }
}
typedef struct CMat { i128 m[CR_K + 1][CR_K + 1]; } CMat;
static CMat cm_mul(CS *s, int d, CMat *a, CMat *b, i128 M) {
    CMat r; memset(&r, 0, sizeof r);
    for (int i = 0; i < d; i++) for (int j = 0; j < d; j++) {
        i128 acc = 0;
        for (int q = 0; q < d && s->ok; q++) { i128 t = c_mul(s, a->m[i][q], b->m[q][j]); acc = c_add(s, acc, M ? c_fmod(t, M) : t); }
        r.m[i][j] = M ? c_fmod(acc, M) : acc;
    }
    return r;
}
static int closed_loop_rec(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (it->kind != SK_RANGE || !it->hasE || it->st <= 0 || vm->wid != 0) return 0;
    Node **body; int nbody; Node *one;
    if (c->isBlock) { body = c->body; nbody = c->nbody; } else { one = c->expr; body = &one; nbody = 1; if (!one) return 0; }
    if (nbody < 1 || nbody > 8) return 0;
    int64_t lo = it->i, hi = it->e, st = it->st; if (hi <= lo) return 0;
    i128 K = ((i128)hi - lo + st - 1) / st; if (K < 64) return 0;
    CS cs; memset(&cs, 0, sizeof cs); cs.vm = vm; cs.env = fenv; cs.pn = c->params[0]->name; cs.ok = 1;
    CRec r; memset(&r, 0, sizeof r); r.cs = &cs;
    Var *sv[CR_K];
    /* какие имена присваиваются: внешние целые — состояние, остальные — временные */
    Str *seen[8]; int nseen = 0;
    for (int i = 0; i < nbody; i++) {
        Node *st1 = body[i];
        if (st1->type != N_ASSIGN || st1->op != 1 || st1->a->type != N_IDENT || st1->a->name == cs.pn) return 0;
        int dup = 0; for (int j = 0; j < nseen; j++) if (seen[j] == st1->a->name) dup = 1;
        if (dup) continue;
        seen[nseen++] = st1->a->name;
        int cr = 0; Var *v = env_find_o(fenv, st1->a->name, &cr, vm->own);
        if (v) {
            if (v->v.t != T_INT || !v->mut || v->frozen || (cr & 1) || (v >= vm->globals->vars && v < vm->globals->vars + vm->globals->n) || r.k >= CR_K) return 0;
            r.sn[r.k] = st1->a->name; sv[r.k] = v; r.k++;
        }
    }
    if (r.k == 0) return 0;
    for (int i = 0; i < r.k; i++) { memset(&r.cur[i], 0, sizeof(CAff)); r.cur[i].c[i] = 1; cs.forbid[cs.nforbid++] = r.sn[i]; }
    /* выражения состояния читают ТОЛЬКО r.sn / временные / внешние константы: c_outer запрещает имена из forbid, поэтому читаем их через r.cur */
    i128 M = 0, tmod = 0; int nmod = 0, nstate = 0;
    CAff next[CR_K]; int isstate_set[CR_K] = {0};
    for (int i = 0; i < nbody && cs.ok; i++) {
        Node *st1 = body[i], *rhs = st1->b; i128 mm = 0;
        int ti = -1; for (int j = 0; j < r.k; j++) if (r.sn[j] == st1->a->name) ti = j;
        if (rhs->type == N_BIN && rhs->op == OP_MOD) {
            CS probe = cs; mm = c_eval(&probe, rhs->b, 0);
            if (!probe.ok || c_period(&probe, rhs->b) != 1 || mm <= 0 || mm > ((i128)1 << 61)) return 0;
            rhs = rhs->a;
        }
        CAff a = cr_expr(&r, rhs); if (!cs.ok) return 0;
        if (ti >= 0) {
            nstate++; if (mm) { nmod++; if (M && M != mm) return 0; M = mm; }
            r.cur[ti] = a; isstate_set[ti] = 1; next[ti] = a;
        } else {
            if (mm) { if (tmod && tmod != mm) return 0; tmod = mm; }
            int q = -1; for (int j = 0; j < r.nt; j++) if (r.tn[j] == st1->a->name) q = j;
            if (q < 0) { if (r.nt >= 8) return 0; q = r.nt++; r.tn[q] = st1->a->name; }
            r.tv[q] = a;
        }
    }
    if (!cs.ok || (nmod && nmod != nstate) || (tmod && tmod != M)) return 0;
    int k = r.k, d = k + 1;
    CMat A; memset(&A, 0, sizeof A);
    for (int j = 0; j < k; j++) { for (int q = 0; q < d; q++) A.m[j][q] = M ? c_fmod(r.cur[j].c[q], M) : r.cur[j].c[q]; }
    A.m[k][k] = 1;
    CMat P; memset(&P, 0, sizeof P); for (int j = 0; j < d; j++) P.m[j][j] = 1;
    i128 e = K;
    while (e > 0 && cs.ok) { if (e & 1) P = cm_mul(&cs, d, &P, &A, M); e >>= 1; if (e) A = cm_mul(&cs, d, &A, &A, M); }
    if (!cs.ok) return 0;
    i128 out[CR_K];
    for (int j = 0; j < k; j++) {
        i128 acc = 0;
        for (int q = 0; q < d; q++) { i128 x0 = q < k ? (i128)sv[q]->v.u.i : 1; if (M && q < k) x0 = c_fmod(x0, M); i128 t = c_mul(&cs, P.m[j][q], x0); acc = c_add(&cs, acc, M ? c_fmod(t, M) : t); }
        out[j] = M ? c_fmod(acc, M) : acc;
        if (out[j] > (i128)INT64_MAX || out[j] < (i128)INT64_MIN) return 0;
    }
    if (!cs.ok) return 0;
    for (int j = 0; j < k; j++) sv[j]->v = V_int((int64_t)out[j]);
    it->done = 1;
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[closed] recurrence of %lld iterations, %d variables\n", (long long)K, k);
    return 1;
}
static int closed_loop_try(VM *vm, Clause *c, Env *fenv, Iter *it) {
    return closed_loop_acc(vm, c, fenv, it) || closed_loop_rec(vm, c, fenv, it) || closed_loop_nest(vm, c, fenv, it) || closed_loop_tri(vm, c, fenv, it);
}

/* ---------------------------------------------------------------- двойные циклы с независимыми границами (прямоугольник)
   range(a)::i -> range(b)::j -> [is условие ->] v += E(i, j), где границы не зависят от i; условие — сравнения i и j по отдельности
   (интервалы) и периодические части вида (…) % m ...; сумма считается по остаткам i mod M и j mod M. */
#define C2_M 64
typedef struct CP2 { i128 c[4][4]; } CP2;   /* коэффициент при i^p * j^q, p + q <= 3 */
typedef struct C2S { int64_t L[2], H[2]; int M; int hasbm; uint8_t bm[C2_M * C2_M]; } C2S;
typedef struct C2 { CS *s; Str *pn[2]; } C2;
static int c2_var(C2 *c, Node *n) { if (n->type != N_IDENT) return -1; return n->name == c->pn[0] ? 0 : n->name == c->pn[1] ? 1 : -1; }
static CP2 c2_poly(C2 *c, Node *n) {
    CP2 z; memset(&z, 0, sizeof z); CS *s = c->s; if (!s->ok) return z;
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) { s->ok = 0; return z; } z.c[0][0] = n->v.u.i; return z;
        case N_IDENT: { int v = c2_var(c, n); if (v == 0) { z.c[1][0] = 1; return z; } if (v == 1) { z.c[0][1] = 1; return z; } z.c[0][0] = c_outer(s, n); return z; }
        case N_UN: if (n->op != OP_NEG) { s->ok = 0; return z; } { CP2 a = c2_poly(c, n->a); for (int p = 0; p < 4; p++) for (int q = 0; q < 4; q++) a.c[p][q] = c_sub(s, 0, a.c[p][q]); return a; }
        case N_BIN: {
            if (n->op != OP_ADD && n->op != OP_SUB && n->op != OP_MUL) { s->ok = 0; return z; }
            CP2 a = c2_poly(c, n->a), b = c2_poly(c, n->b); if (!s->ok) return z;
            for (int p = 0; p < 4; p++) for (int q = 0; q < 4; q++) {
                if (n->op == OP_MUL) { for (int p2 = 0; p2 + p < 4; p2++) for (int q2 = 0; q2 + q < 4; q2++) { if (!a.c[p][q] || !b.c[p2][q2]) continue; if (p + p2 + q + q2 > 3) { s->ok = 0; return z; } z.c[p + p2][q + q2] = c_add(s, z.c[p + p2][q + q2], c_mul(s, a.c[p][q], b.c[p2][q2])); } }
                else z.c[p][q] = n->op == OP_ADD ? c_add(s, a.c[p][q], b.c[p][q]) : c_sub(s, a.c[p][q], b.c[p][q]);
            }
            return z;
        }
        default: s->ok = 0; return z;
    }
}
static i128 c2_eval(C2 *c, Node *n, i128 i, i128 j) {
    CS *s = c->s; if (!s->ok) return 0;
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) { s->ok = 0; return 0; } return n->v.u.i;
        case N_IDENT: { int v = c2_var(c, n); if (v == 0) return i; if (v == 1) return j; return c_outer(s, n); }
        case N_UN: if (n->op != OP_NEG) { s->ok = 0; return 0; } return c_sub(s, 0, c2_eval(c, n->a, i, j));
        case N_BIN: {
            i128 a = c2_eval(c, n->a, i, j), b = c2_eval(c, n->b, i, j); if (!s->ok) return 0;
            switch (n->op) { case OP_ADD: return c_add(s, a, b); case OP_SUB: return c_sub(s, a, b); case OP_MUL: return c_mul(s, a, b);
                case OP_MOD: if (b == 0) { s->ok = 0; return 0; } return c_fmod(a, b); default: s->ok = 0; return 0; }
        }
        default: s->ok = 0; return 0;
    }
}
/* i и j входят только под % (период определён), M = НОК модулей; 0 — не подходит */
static int64_t c2_moduli(C2 *c, Node *n, int under) {
    CS *s = c->s; if (!s->ok) return 1;
    switch (n->type) {
        case N_INT: return 1;
        case N_IDENT: if (c2_var(c, n) >= 0 && !under) { s->ok = 0; } return 1;
        case N_UN: return c2_moduli(c, n->a, under);
        case N_BIN: {
            if (n->op == OP_MOD) {
                i128 m = c2_eval(c, n->b, 0, 0); if (!s->ok || m <= 0 || m > C2_M) { s->ok = 0; return 1; }
                int64_t a = c2_moduli(c, n->a, 1); int64_t g = c_gcd64(a, (int64_t)m); return a / g * (int64_t)m;
            }
            int64_t a = c2_moduli(c, n->a, under), b = c2_moduli(c, n->b, under); int64_t g = c_gcd64(a, b); return a / g * b;
        }
        default: s->ok = 0; return 1;
    }
}
static void c2_all(C2S *t) { memset(t, 0, sizeof *t); t->L[0] = t->L[1] = CL_NEG_INF; t->H[0] = t->H[1] = CL_POS_INF; t->M = 1; }
static void c2_clip(C2S *t, int v, i128 lo, i128 hi) {
    if (lo > (i128)t->L[v]) t->L[v] = lo > (i128)CL_POS_INF ? CL_POS_INF : (int64_t)lo;
    if (hi < (i128)t->H[v]) t->H[v] = hi < (i128)CL_NEG_INF ? CL_NEG_INF : (int64_t)hi;
    if (lo > (i128)CL_POS_INF || hi < (i128)CL_NEG_INF) { t->L[v] = 1; t->H[v] = 0; }
}
static int c2_isempty(C2S *t) { return t->L[0] > t->H[0] || t->L[1] > t->H[1]; }
static C2S c2_set(C2 *c, Node *n) {
    C2S t; c2_all(&t); CS *s = c->s; if (!s->ok) return t;
    if (n->type == N_BOOL) { if (!n->v.u.b) t.L[0] = 1, t.H[0] = 0; return t; }
    if (n->type == N_UN && n->op == OP_NOT) {
        C2S a = c2_set(c, n->a); if (!s->ok) return t;
        if (c2_isempty(&a)) return t;
        int full = a.L[0] == CL_NEG_INF && a.H[0] == CL_POS_INF && a.L[1] == CL_NEG_INF && a.H[1] == CL_POS_INF;
        if (a.hasbm && full) { for (int r = 0; r < a.M * a.M; r++) a.bm[r] = !a.bm[r]; return a; }
        if (!a.hasbm && !full) {   /* одно ограничение по одной переменной с одной стороны: не A → дополнение */
            for (int v = 0; v < 2; v++) {
                int other = 1 - v; if (a.L[other] != CL_NEG_INF || a.H[other] != CL_POS_INF) continue;
                if (a.L[v] == CL_NEG_INF && a.H[v] != CL_POS_INF) { t.L[v] = a.H[v] + 1; return t; }
                if (a.H[v] == CL_POS_INF && a.L[v] != CL_NEG_INF) { t.H[v] = a.L[v] - 1; return t; }
            }
        }
        if (!a.hasbm && full) { t.L[0] = 1; t.H[0] = 0; return t; }
        s->ok = 0; return t;
    }
    if (n->type == N_BIN && (n->op == OP_AND || n->op == OP_OR)) {
        C2S a = c2_set(c, n->a), b = c2_set(c, n->b); if (!s->ok) return t;
        if (n->op == OP_AND) {
            for (int v = 0; v < 2; v++) { t.L[v] = a.L[v] > b.L[v] ? a.L[v] : b.L[v]; t.H[v] = a.H[v] < b.H[v] ? a.H[v] : b.H[v]; }
            if (a.hasbm || b.hasbm) {
                int g = (int)c_gcd64(a.M, b.M); int l = a.M / g * b.M; if (l > C2_M) { s->ok = 0; return t; }
                t.M = l; t.hasbm = 1;
                for (int x = 0; x < l; x++) for (int y = 0; y < l; y++)
                    t.bm[x * l + y] = (uint8_t)((a.hasbm ? a.bm[(x % a.M) * a.M + y % a.M] : 1) && (b.hasbm ? b.bm[(x % b.M) * b.M + y % b.M] : 1));
            }
            return t;
        }
        if (c2_isempty(&a)) return b;
        if (c2_isempty(&b)) return a;
        int same = a.L[0] == b.L[0] && a.H[0] == b.H[0] && a.L[1] == b.L[1] && a.H[1] == b.H[1];
        if (!same) { s->ok = 0; return t; }
        t = a;
        if (!a.hasbm || !b.hasbm) { t.hasbm = 0; t.M = 1; return t; }
        { int g = (int)c_gcd64(a.M, b.M); int l = a.M / g * b.M; if (l > C2_M) { s->ok = 0; return t; }
          t.M = l; t.hasbm = 1; for (int x = 0; x < l; x++) for (int y = 0; y < l; y++) t.bm[x * l + y] = (uint8_t)(a.bm[(x % a.M) * a.M + y % a.M] || b.bm[(x % b.M) * b.M + y % b.M]); }
        return t;
    }
    if (n->type == N_BIN && (n->op == OP_EQ || n->op == OP_NE || n->op == OP_LT || n->op == OP_GT || n->op == OP_LE || n->op == OP_GE)) {
        int op = n->op;
        CS s2 = *s; C2 c2 = *c; c2.s = &s2;
        CP2 pl = c2_poly(&c2, n->a), pr = c2_poly(&c2, n->b);
        if (s2.ok) {   /* без % : разность — константа или линейная по одной переменной */
            CP2 D; for (int p = 0; p < 4; p++) for (int q = 0; q < 4; q++) D.c[p][q] = c_sub(&s2, pl.c[p][q], pr.c[p][q]);
            if (!s2.ok) { s->ok = 0; return t; }
            for (int p = 0; p < 4; p++) for (int q = 0; q < 4; q++) if (D.c[p][q] && p + q > 1) { s->ok = 0; return t; }
            i128 a = D.c[1][0], b2 = D.c[0][1], b0 = D.c[0][0];
            if (a && b2) { s->ok = 0; return t; }
            if (!a && !b2) { if (!c_cmp_hold(op, b0, 0)) { t.L[0] = 1; t.H[0] = 0; } return t; }
            int v = a ? 0 : 1; i128 co = a ? a : b2;
            if (co < 0) { co = -co; b0 = -b0; op = c_flip(op); }
            i128 nb = -b0;
            switch (op) {
                case OP_LT: c2_clip(&t, v, CL_NEG_INF, c_fdiv(nb - 1, co)); break;
                case OP_LE: c2_clip(&t, v, CL_NEG_INF, c_fdiv(nb, co)); break;
                case OP_GT: c2_clip(&t, v, c_cdiv(nb + 1, co), CL_POS_INF); break;
                case OP_GE: c2_clip(&t, v, c_cdiv(nb, co), CL_POS_INF); break;
                case OP_EQ: if (c_fmod(nb, co) != 0) { t.L[0] = 1; t.H[0] = 0; } else c2_clip(&t, v, nb / co, nb / co); break;
                default: if (c_fmod(nb, co) != 0) break; s->ok = 0; break;
            }
            return t;
        }
        CS s3 = *s; s3.ok = 1; C2 c3 = *c; c3.s = &s3;
        int64_t ma = c2_moduli(&c3, n->a, 0), mb = c2_moduli(&c3, n->b, 0);
        if (!s3.ok) { s->ok = 0; return t; }
        int g = (int)c_gcd64(ma, mb); int64_t l = ma / g * mb; if (l > C2_M) { s->ok = 0; return t; }
        t.M = (int)l; t.hasbm = 1;
        for (int x = 0; x < t.M && s3.ok; x++) for (int y = 0; y < t.M && s3.ok; y++) t.bm[x * t.M + y] = (uint8_t)c_cmp_hold(op, c2_eval(&c3, n->a, x, y), c2_eval(&c3, n->b, x, y));
        if (!s3.ok) s->ok = 0;
        return t;
    }
    s->ok = 0; return t;
}
/* Σ_{t=t0}^{t1} (A + B t)^p (p = 0..3) */
static i128 c2_powsum(CS *cs, i128 A, i128 B, i128 t0, i128 t1, int p) {
    CPoly lin = cp_const(0); lin.d = 1; lin.c[0] = A; lin.c[1] = B;
    CPoly Q = cp_const(1); for (int e = 0; e < p; e++) Q = cp_op(cs, OP_MUL, Q, lin);
    i128 sum = 0;
    for (int e = 0; e <= Q.d && cs->ok; e++) {
        i128 F1, F0;
        #define CL_F2(nv, e, out) do { i128 nn = (nv); switch (e) { \
            case 0: out = nn; break; \
            case 1: out = c_mul(cs, nn, nn - 1) / 2; break; \
            case 2: { i128 u = c_mul(cs, nn - 1, nn); u = c_mul(cs, u, 2 * nn - 1); out = u / 6; break; } \
            case 3: { i128 u = c_mul(cs, nn, nn - 1) / 2; out = c_mul(cs, u, u); break; } \
            default: { i128 m_ = nn - 1, u = c_mul(cs, m_, m_ + 1); u = c_mul(cs, u, 2 * m_ + 1); out = c_mul(cs, u, 3 * c_mul(cs, m_, m_ + 1) - 1) / 30; break; } } } while (0)
        CL_F2(t1 + 1, e, F1); CL_F2(t0, e, F0);
        sum = c_add(cs, sum, c_mul(cs, Q.c[e], c_sub(cs, F1, F0)));
    }
    return sum;
}
/* для одной переменной: PS[p][r] — Σ x^p по x = lo + st*k из интервала [Lx, Hx] и x mod M == r */
static int c2_classes(CS *cs, int64_t lo, int64_t st, i128 K, int64_t Lx, int64_t Hx, int M, i128 PS[4][C2_M]) {
    i128 kmin = 0, kmax = K - 1;
    if (Lx != CL_NEG_INF) { i128 k = c_cdiv((i128)Lx - lo, st); if (k > kmin) kmin = k; }
    if (Hx != CL_POS_INF) { i128 k = c_fdiv((i128)Hx - lo, st); if (k < kmax) kmax = k; }
    for (int p = 0; p < 4; p++) for (int r = 0; r < C2_M; r++) PS[p][r] = 0;
    if (kmax < kmin) return 1;
    int64_t g = c_gcd64(M, st); int Mk = M / (int)g;
    i128 jn = Mk; if (jn > kmax - kmin + 1) jn = kmax - kmin + 1;
    for (i128 jj = 0; jj < jn; jj++) {
        i128 rk = c_fmod(kmin + jj, Mk);
        int r = (int)c_fmod((i128)lo + (i128)st * rk, M);
        i128 t0 = c_cdiv(kmin - rk, Mk), t1 = c_fdiv(kmax - rk, Mk);
        if (t1 < t0) continue;
        i128 A = c_add(cs, lo, c_mul(cs, st, rk)), B = c_mul(cs, st, Mk);
        for (int p = 0; p < 4; p++) PS[p][r] = c2_powsum(cs, A, B, t0, t1, p);
    }
    return cs->ok;
}
static int c2_range(CS *cs, Node *src, int64_t *lo, int64_t *hi, int64_t *st) {
    if (src->type != N_CALL || src->a->type != N_IDENT || src->n < 1 || src->n > 3) return 0;
    int cr = 0; Var *v = env_find_o(cs->env, src->a->name, &cr, cs->vm->own);
    if (!v || v->v.t != T_NAT || !NATNAMES[v->v.u.nat] || strcmp(NATNAMES[v->v.u.nat], "range")) return 0;
    i128 a[3]; for (int i = 0; i < src->n; i++) { a[i] = c_eval(cs, src->list[i], 0); if (!cs->ok || c_period(cs, src->list[i]) != 1) return 0; }
    if (src->n == 1) { *lo = 0; *hi = (int64_t)a[0]; *st = 1; } else { *lo = (int64_t)a[0]; *hi = (int64_t)a[1]; *st = src->n == 3 ? (int64_t)a[2] : 1; }
    for (int i = 0; i < src->n; i++) if (a[i] > (i128)INT64_MAX || a[i] < (i128)INT64_MIN) return 0;
    return *st > 0;
}
static int closed_loop_nest(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (!closed_on() || it->kind != SK_RANGE || !it->hasE || it->st <= 0 || vm->wid != 0) return 0;
    int64_t lo0 = it->i, hi0 = it->e, st0 = it->st; if (hi0 <= lo0) return 0;
    i128 K0 = ((i128)hi0 - lo0 + st0 - 1) / st0;
    Node *inner = NULL;
    if (c->isBlock) { if (c->nbody != 1) return 0; inner = c->body[0]; } else inner = c->expr;
    if (!inner || inner->type != N_FOREACH || !inner->b || inner->b->type != N_LAMBDA || inner->b->ncl != 1) return 0;
    Clause *ic = &inner->b->cl[0];
    if (ic->np != 1 || ic->async) return 0;
    CS cs; memset(&cs, 0, sizeof cs); cs.vm = vm; cs.env = fenv; cs.pn = c->params[0]->name; cs.ok = 1;
    cs.P = cp_const(0); cs.P.d = 1; cs.P.c[1] = 1;   /* внешняя переменная — не константа: c_period() отвергнет границы, которые от неё зависят */
    cs.forbid[cs.nforbid++] = cs.pn;   /* границы внутреннего цикла не должны читать внешнюю переменную цикла */
    int64_t lo1, hi1, st1; if (!c2_range(&cs, inner->a, &lo1, &hi1, &st1) || hi1 <= lo1) return 0;
    i128 K1 = ((i128)hi1 - lo1 + st1 - 1) / st1;
    if (K0 * K1 < 20000) return 0;
    cs.nforbid = 0;
    C2 c2; c2.s = &cs; c2.pn[0] = c->params[0]->name; c2.pn[1] = ic->params[0]->name; if (c2.pn[0] == c2.pn[1]) return 0;
    Node *body[8]; int nb = 0;
    if (ic->isBlock) { if (ic->nbody < 1 || ic->nbody > 8) return 0; for (int i = 0; i < ic->nbody; i++) body[nb++] = ic->body[i]; } else if (ic->expr) body[nb++] = ic->expr; else return 0;
    struct { Node *asg, *cond; } items[8]; int ni = 0;
    for (int i = 0; i < nb; i++) {
        Node *st = body[i];
        if (st->type == N_ASSIGN) { items[ni].asg = st; items[ni++].cond = NULL; }
        else if (st->type == N_IS) {
            if (st->n < 1 || st->n > 2) return 0;
            Node *a0 = st->list[0]; if (!a0->a) return 0;
            Node *as = a0->flag ? (a0->n == 1 ? a0->list[0] : NULL) : a0->b; if (!as || as->type != N_ASSIGN) return 0;
            if (st->n == 2) { Node *a1 = st->list[1]; Node *e1 = a1->flag ? (a1->n == 1 ? a1->list[0] : NULL) : a1->b; if (a1->a || !e1 || e1->type != N_NONE) return 0; }
            items[ni].asg = as; items[ni++].cond = a0->a;
        } else return 0;
    }
    Var *vars[8]; int sg[8];
    for (int i = 0; i < ni; i++) {
        Node *a = items[i].asg;
        if ((a->op != 2 && a->op != 3) || a->a->type != N_IDENT || a->a->name == c2.pn[0] || a->a->name == c2.pn[1]) return 0;
        for (int j = 0; j < i; j++) if (vars[j]->name == a->a->name) return 0;
        int cr = 0; Var *v = env_find_o(fenv, a->a->name, &cr, vm->own);
        if (!v || v->v.t != T_INT || !v->mut || v->frozen || (cr & 1) || (v >= vm->globals->vars && v < vm->globals->vars + vm->globals->n)) return 0;
        vars[i] = v; sg[i] = a->op == 2 ? 1 : -1; cs.forbid[cs.nforbid++] = a->a->name;
    }
    i128 delta[8];
    for (int q = 0; q < ni; q++) {
        C2S S; c2_all(&S);
        if (items[q].cond) { S = c2_set(&c2, items[q].cond); if (!cs.ok) return 0; }
        CP2 E = c2_poly(&c2, items[q].asg->b); if (!cs.ok) return 0;
        if (c2_isempty(&S)) { delta[q] = 0; continue; }
        int M = S.hasbm ? S.M : 1;
        static i128 PSi[4][C2_M], PSj[4][C2_M];
        if (!c2_classes(&cs, lo0, st0, K0, S.L[0], S.H[0], M, PSi) || !c2_classes(&cs, lo1, st1, K1, S.L[1], S.H[1], M, PSj)) return 0;
        i128 tot = 0;
        for (int x = 0; x < M && cs.ok; x++) for (int y = 0; y < M && cs.ok; y++) {
            if (S.hasbm && !S.bm[x * M + y]) continue;
            for (int p = 0; p < 4; p++) for (int qq = 0; qq + p < 4; qq++) if (E.c[p][qq])
                tot = c_add(&cs, tot, c_mul(&cs, E.c[p][qq], c_mul(&cs, PSi[p][x], PSj[qq][y])));
        }
        if (!cs.ok) return 0;
        delta[q] = sg[q] > 0 ? tot : -tot;
    }
    for (int i = 0; i < ni; i++) { i128 nv = (i128)vars[i]->v.u.i + delta[i]; if (nv > (i128)INT64_MAX || nv < (i128)INT64_MIN) return 0; }
    for (int i = 0; i < ni; i++) vars[i]->v = V_int((int64_t)((i128)vars[i]->v.u.i + delta[i]));
    it->done = 1;
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[closed] nested loops %lld x %lld, %d assignments\n", (long long)K0, (long long)K1, ni);
    return 1;
}

/* ---------------------------------------------------------------- треугольные двойные циклы
   range(a)::i -> range(L(i), H(i))::j -> [is условие_только_от_i ->] v += E(i, j), где L, H — линейные по i (или константы), шаг 1.
   Сумма по j берётся в виде многочлена от i (степени <= 4, знаменатель 12), потом сумма по i как обычно. */
static int closed_loop_tri(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (!closed_on() || it->kind != SK_RANGE || !it->hasE || it->st <= 0 || vm->wid != 0) return 0;
    int64_t lo0 = it->i, hi0 = it->e, st0 = it->st; if (hi0 <= lo0) return 0;
    i128 K0 = ((i128)hi0 - lo0 + st0 - 1) / st0; if (K0 < 64) return 0;
    Node *inner = NULL;
    if (c->isBlock) { if (c->nbody != 1) return 0; inner = c->body[0]; } else inner = c->expr;
    if (!inner || inner->type != N_FOREACH || !inner->b || inner->b->type != N_LAMBDA || inner->b->ncl != 1) return 0;
    Clause *ic = &inner->b->cl[0]; if (ic->np != 1 || ic->async) return 0;
    Node *src = inner->a;
    if (src->type != N_CALL || src->a->type != N_IDENT || src->n < 1 || src->n > 2) return 0;
    CS cs; memset(&cs, 0, sizeof cs); cs.vm = vm; cs.env = fenv; cs.pn = c->params[0]->name; cs.ok = 1; cs.P = cp_const(0); cs.P.d = 1; cs.P.c[1] = 1;
    Str *jn = ic->params[0]->name; if (jn == cs.pn) return 0;
    { int cr = 0; Var *v = env_find_o(fenv, src->a->name, &cr, vm->own);
      if (!v || v->v.t != T_NAT || !NATNAMES[v->v.u.nat] || strcmp(NATNAMES[v->v.u.nat], "range")) return 0; }
    cs.forbid[cs.nforbid++] = jn;   /* j не должна читаться как внешняя переменная */
    CPoly Lp = src->n == 2 ? c_poly(&cs, src->list[0]) : cp_const(0), Hp = c_poly(&cs, src->list[src->n - 1]);
    if (!cs.ok || Lp.d > 1 || Hp.d > 1) return 0;
    cs.nforbid = 0;
    Node *body[8]; int nb = 0;
    if (ic->isBlock) { if (ic->nbody < 1 || ic->nbody > 8) return 0; for (int i = 0; i < ic->nbody; i++) body[nb++] = ic->body[i]; } else if (ic->expr) body[nb++] = ic->expr; else return 0;
    struct { Node *asg, *cond; } items[8]; int ni = 0;
    for (int i = 0; i < nb; i++) {
        Node *st = body[i];
        if (st->type == N_ASSIGN) { items[ni].asg = st; items[ni++].cond = NULL; }
        else if (st->type == N_IS) {
            if (st->n < 1 || st->n > 2) return 0;
            Node *a0 = st->list[0]; if (!a0->a) return 0;
            Node *as = a0->flag ? (a0->n == 1 ? a0->list[0] : NULL) : a0->b; if (!as || as->type != N_ASSIGN) return 0;
            if (st->n == 2) { Node *a1 = st->list[1]; Node *e1 = a1->flag ? (a1->n == 1 ? a1->list[0] : NULL) : a1->b; if (a1->a || !e1 || e1->type != N_NONE) return 0; }
            items[ni].asg = as; items[ni++].cond = a0->a;
        } else return 0;
    }
    Var *vars[8]; int sg[8];
    for (int i = 0; i < ni; i++) {
        Node *a = items[i].asg;
        if ((a->op != 2 && a->op != 3) || a->a->type != N_IDENT || a->a->name == cs.pn || a->a->name == jn) return 0;
        for (int j = 0; j < i; j++) if (vars[j]->name == a->a->name) return 0;
        int cr = 0; Var *v = env_find_o(fenv, a->a->name, &cr, vm->own);
        if (!v || v->v.t != T_INT || !v->mut || v->frozen || (cr & 1) || (v >= vm->globals->vars && v < vm->globals->vars + vm->globals->n)) return 0;
        vars[i] = v; sg[i] = a->op == 2 ? 1 : -1;
    }
    for (int i = 0; i < ni; i++) cs.forbid[cs.nforbid++] = vars[i]->name;
    /* i, где внутренний цикл не пуст: H(i) - L(i) >= 0 */
    CPoly D = cp_op(&cs, OP_SUB, Hp, Lp); if (!cs.ok) return 0;
    CSet nonempty; cs_all(&nonempty);
    if (D.d == 0) { if (D.c[0] < 0) return 0; }
    else if (D.c[1] > 0) cs_clip(&nonempty, c_cdiv(-D.c[0], D.c[1]), CL_POS_INF);
    else cs_clip(&nonempty, CL_NEG_INF, c_fdiv(D.c[0], -D.c[1]));
    C2 c2; c2.s = &cs; c2.pn[0] = cs.pn; c2.pn[1] = jn;
    i128 delta[8];
    for (int q = 0; q < ni; q++) {
        CSet S = nonempty;
        if (items[q].cond) {
            CS cj = cs; cj.forbid[cj.nforbid++] = jn;
            CSet t = c_set(&cj, items[q].cond); if (!cj.ok) return 0;
            if (S.L > S.H || t.L > t.H) { cs_empty(&S); }
            else {
                if (t.L > S.L) S.L = t.L; if (t.H < S.H) S.H = t.H;
                if (t.hasbm) { CSet u = S; u.M = t.M; u.hasbm = 1; memcpy(u.bm, t.bm, sizeof u.bm); S = u; }
            }
        }
        CP2 E = c2_poly(&c2, items[q].asg->b); if (!cs.ok) return 0;
        if (S.L > S.H) { delta[q] = 0; continue; }
        /* T(i) * 12 = Σ_{p,q} E[p][q] * i^p * (F_q(H(i)) - F_q(L(i))) * 12 */
        static const i128 FC[4][5] = { {0, 12, 0, 0, 0}, {0, -6, 6, 0, 0}, {0, 2, -6, 4, 0}, {0, 0, 3, -6, 3} };   /* 12 * F_q(n) как многочлен от n: коэффициенты при n^0..n^4 */
        CPoly T = cp_const(0);
        for (int qq = 0; qq < 4 && cs.ok; qq++) {
            CPoly Fq = cp_const(0);
            for (int side = 0; side < 2; side++) {
                CPoly b = side ? Lp : Hp, pw = cp_const(1), acc = cp_const(0);
                for (int e = 0; e < 5 && cs.ok; e++) {
                    if (FC[qq][e]) { CPoly term = pw; for (int z = 0; z <= term.d; z++) term.c[z] = c_mul(&cs, term.c[z], FC[qq][e]); acc = cp_op(&cs, OP_ADD, acc, term); }
                    if (e < 4) pw = cp_op(&cs, OP_MUL, pw, b);
                }
                Fq = cp_op(&cs, side ? OP_SUB : OP_ADD, Fq, side ? acc : acc);
                if (side == 0) { /* Fq = acc(H) */ } 
            }
            for (int p = 0; p + qq < 4 && cs.ok; p++) if (E.c[p][qq]) {
                CPoly ip = cp_const(1); for (int e = 0; e < p; e++) { CPoly x = cp_const(0); x.d = 1; x.c[1] = 1; ip = cp_op(&cs, OP_MUL, ip, x); }
                CPoly term = cp_op(&cs, OP_MUL, ip, Fq); for (int z = 0; z <= term.d; z++) term.c[z] = c_mul(&cs, term.c[z], E.c[p][qq]);
                T = cp_op(&cs, OP_ADD, T, term);
            }
        }
        if (!cs.ok) return 0;
        i128 sm;
        if (!c_reduce(&cs, lo0, st0, K0, &S, &T, 1, &sm)) return 0;
        if (sm % 12 != 0) return 0;
        sm /= 12;
        delta[q] = sg[q] > 0 ? sm : -sm;
    }
    for (int i = 0; i < ni; i++) { i128 nv = (i128)vars[i]->v.u.i + delta[i]; if (nv > (i128)INT64_MAX || nv < (i128)INT64_MIN) return 0; }
    for (int i = 0; i < ni; i++) vars[i]->v = V_int((int64_t)((i128)vars[i]->v.u.i + delta[i]));
    it->done = 1;
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[closed] triangular loops %lld x ~, %d assignments\n", (long long)K0, ni);
    return 1;
}
#undef malloc
#undef calloc
#undef realloc
#undef free
