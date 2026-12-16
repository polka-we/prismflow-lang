/* ---------------------------------------------------------------- статический анализатор (prism_check)
 * Не выполняет программу: разбирает её тем же парсером и обходит AST.
 * Находит: синтаксические ошибки (строка/колонка), необъявленные имена, использование до объявления,
 * переопределение const, присваивание константе, неверное число аргументов у своих функций,
 * вызов не-функции, повтор параметров, недостижимый код, неиспользуемые локальные переменные. */

typedef struct CEnt { Str *name; int kind; int mut, used, line; uint64_t arity; int maxnp; Str **pn; int npn; } CEnt;   /* pn: имена параметров (для именованных аргументов) */   /* kind: 0 значение, 1 функция, 2 тип, 3 не-функция (литерал) */
typedef struct CScope CScope;
typedef struct CPend { Clause *cl; } CPend;
struct CScope {
    CScope *parent; CEnt *e; int n, cap;
    Str **later; int nlater, caplater;   /* имена, которые блок объявит ниже по тексту */
    CPend *pend; int npend, cappend;
    int fn, top;
};
typedef struct Chk {
    VM *vm; PrismDiag *out; int max, n, total;
    CScope **all; int nall, capall;
    Str **gl; int ngl;   /* встроенные имена */
} Chk;

static void ck_diag(Chk *k, int line, int sev, const char *name, const char *fmt, ...) {
    char tmp[240]; va_list ap; va_start(ap, fmt); vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    for (int i = 0; i < k->n; i++) if (k->out[i].line == line && !strcmp(k->out[i].message, tmp)) return;   /* дубли */
    k->total++;
    if (k->n >= k->max) return;
    PrismDiag *d = &k->out[k->n++]; memset(d, 0, sizeof *d);
    d->line = line; d->severity = sev; d->col = 0;
    if (name) snprintf(d->name, sizeof d->name, "%s", name);
    snprintf(d->message, sizeof d->message, "%s", tmp);
}
static CScope *ck_scope(Chk *k, CScope *parent, int fn) {
    CScope *s = (CScope *)calloc(1, sizeof *s); s->parent = parent; s->fn = fn;
    if (k->nall == k->capall) { k->capall = k->capall ? k->capall * 2 : 64; k->all = (CScope **)realloc(k->all, sizeof(CScope *) * (size_t)k->capall); }
    k->all[k->nall++] = s; return s;
}
static CEnt *ck_own(CScope *s, Str *nm) { for (int i = 0; i < s->n; i++) if (s->e[i].name == nm || !strcmp(s->e[i].name->s, nm->s)) return &s->e[i]; return NULL; }
static CEnt *ck_add(CScope *s, Str *nm, int kind, int mut, int line) {
    if (s->n == s->cap) { s->cap = s->cap ? s->cap * 2 : 8; s->e = (CEnt *)realloc(s->e, sizeof(CEnt) * (size_t)s->cap); }
    CEnt *e = &s->e[s->n++]; memset(e, 0, sizeof *e); e->name = nm; e->kind = kind; e->mut = mut; e->line = line; e->maxnp = -1; return e;
}
static CEnt *ck_find(CScope *s, Str *nm, CScope **where) {
    for (; s; s = s->parent) { CEnt *e = ck_own(s, nm); if (e) { if (where) *where = s; return e; } }
    return NULL;
}
static int ck_builtin(Chk *k, Str *nm) {
    for (int i = 0; i < k->ngl; i++) if (!strcmp(k->gl[i]->s, nm->s)) return 1;
    return is_method_name(nm->s);
}
static int ck_later(CScope *s, Str *nm) {
    for (; s; s = s->parent) for (int i = 0; i < s->nlater; i++) if (!strcmp(s->later[i]->s, nm->s)) return 1;
    return 0;
}
static void ck_addlater(CScope *s, Str *nm) {
    for (int i = 0; i < s->nlater; i++) if (!strcmp(s->later[i]->s, nm->s)) return;
    if (s->nlater == s->caplater) { s->caplater = s->caplater ? s->caplater * 2 : 8; s->later = (Str **)realloc(s->later, sizeof(Str *) * (size_t)s->caplater); }
    s->later[s->nlater++] = nm;
}
static void ck_pnames(Pat *p, CScope *s) {   /* имена, вводимые образцом (для предварительного просмотра блока) */
    if (!p) return;
    switch (p->k) {
        case P_ID: ck_addlater(s, p->name); break;
        case P_TYPED: ck_pnames(p->sub, s); break;
        case P_COND: if (p->name) ck_addlater(s, p->name); break;
        case P_GUARD: ck_pnames(p->sub, s); break;
        case P_OBJ: for (int i = 0; i < p->n; i++) ck_pnames(p->items[i], s); if (p->rest) ck_addlater(s, p->rest); break;
        case P_ARR: for (int i = 0; i < p->n; i++) ck_pnames(p->items[i], s); if (p->rest) ck_addlater(s, p->rest); break;
        default: break;
    }
}

static void ck_expr(Chk *k, Node *n, CScope *s);
static void ck_block(Chk *k, Node **l, int n, CScope *s);
static void ck_clause(Chk *k, Clause *c, CScope *outer, int line);

static void ck_ref(Chk *k, Str *nm, int line, CScope *s) {
    if (strchr(nm->s, '$')) return;
    if (!strcmp(nm->s, "this")) return;   /* this — объект, у которого вызван метод-поле o.f() */
    CEnt *e = ck_find(s, nm, NULL);
    if (e) { e->used = 1; return; }
    if (ck_builtin(k, nm)) return;
    if (ck_later(s, nm)) { ck_diag(k, line, 2, nm->s, "\"%s\" is used before its declaration", nm->s); return; }
    {   /* операторы хранятся как функции с именем-символом ("<+>", "prefix ~") */
        int pre = !strncmp(nm->s, "prefix ", 7), post = !strncmp(nm->s, "postfix ", 8); const char *sym = pre ? nm->s + 7 : post ? nm->s + 8 : nm->s;
        if (post) { ck_diag(k, line, 2, sym, "postfix operator \"%s\" is not declared (declare it: a %s = ...)", sym, sym); return; }
        if (pre || !(isalpha((unsigned char)nm->s[0]) || nm->s[0] == '_' || (unsigned char)nm->s[0] >= 0x80)) {
            if (pre) ck_diag(k, line, 2, sym, "prefix operator \"%s\" is not declared (declare it: %s a = ...)", sym, sym);
            else ck_diag(k, line, 2, sym, "operator \"%s\" is not declared (declare it: a %s b = ...)", sym, sym);
            return;
        }
    }
    const char *best = NULL; int bd = 99;
    for (CScope *c = s; c; c = c->parent) for (int i = 0; i < c->n; i++) { int d = lev_dist(nm->s, c->e[i].name->s); if (d < bd) { bd = d; best = c->e[i].name->s; } }
    for (int i = 0; i < k->ngl; i++) { int d = lev_dist(nm->s, k->gl[i]->s); if (d < bd) { bd = d; best = k->gl[i]->s; } }
    if (best && bd <= (strlen(nm->s) > 4 ? 2 : 1) && bd < (int)strlen(nm->s)) ck_diag(k, line, 2, nm->s, "undefined variable \"%s\". Did you mean: \"%s\"?", nm->s, best);
    else ck_diag(k, line, 2, nm->s, "undefined variable \"%s\"", nm->s);
}

static void ck_bind(Chk *k, Pat *p, CScope *s, int mut, int check_dup) {
    if (!p) return;
    switch (p->k) {
        case P_ID: {
            if (check_dup && ck_own(s, p->name)) { ck_diag(k, p->line, 1, p->name->s, "duplicate name \"%s\" in parameters/pattern", p->name->s); break; }
            ck_add(s, p->name, 0, mut, p->line)->used = 1; break;
        }
        case P_TYPED: ck_bind(k, p->sub, s, mut, check_dup); break;
        case P_LIT: ck_expr(k, p->expr, s); break;
        case P_GUARD: ck_bind(k, p->sub, s, mut, check_dup); ck_expr(k, p->expr, s); break;
        case P_COND: ck_expr(k, p->expr, s); if (p->name) ck_add(s, p->name, 0, mut, p->line)->used = 1; break;
        case P_OBJ: for (int i = 0; i < p->n; i++) ck_bind(k, p->items[i], s, mut, check_dup); if (p->rest) ck_add(s, p->rest, 0, mut, p->line)->used = 1; break;
        case P_ARR: for (int i = 0; i < p->n; i++) ck_bind(k, p->items[i], s, mut, check_dup); if (p->rest) ck_add(s, p->rest, 0, mut, p->line)->used = 1; break;
    }
}

static void ck_pending(Chk *k, CScope *s) {
    for (int i = 0; i < s->npend; i++) ck_clause(k, s->pend[i].cl, s, 0);
    s->npend = 0;
}
static void ck_defer(CScope *s, Clause *c) {
    if (s->npend == s->cappend) { s->cappend = s->cappend ? s->cappend * 2 : 8; s->pend = (CPend *)realloc(s->pend, sizeof(CPend) * (size_t)s->cappend); }
    s->pend[s->npend++].cl = c;
}
static void ck_clause(Chk *k, Clause *c, CScope *outer, int line) {
    (void)line;
    CScope *s = ck_scope(k, outer, 1);
    for (int i = 0; i < c->np; i++) ck_bind(k, c->params[i], s, 1, 1);   /* параметры можно перезаписать через := */
    if (c->defs) for (int i = 0; i < c->np; i++) if (c->defs[i]) ck_expr(k, c->defs[i], s);
    if (c->isBlock) ck_block(k, c->body, c->nbody, s);
    else if (c->expr) { ck_expr(k, c->expr, s); ck_pending(k, s); }
}
static void ck_unused(Chk *k, CScope *s) {
    if (s->top) return;
    for (int i = 0; i < s->n; i++) {
        CEnt *e = &s->e[i];
        if (e->used || e->kind != 0 || e->name->s[0] == '_' || strchr(e->name->s, '$')) continue;
        ck_diag(k, e->line, 1, e->name->s, "variable \"%s\" is never used", e->name->s);
    }
}

static void ck_decl_fn(Chk *k, CScope *s, Node *n) {   /* N_FNDECL: функции объявлены сразу во всём блоке; несколько клауз одного имени складываются */
    CEnt *e = ck_own(s, n->name);
    if (e && e->kind == 0) { ck_diag(k, n->line, 2, n->name->s, "\"%s\" is already declared in this scope", n->name->s); return; }
    if (!e) { e = ck_add(s, n->name, 1, 0, n->line); e->used = 1; }
    for (int ci = 0; ci < n->ncl; ci++) {
        Clause *c = &n->cl[ci]; int np = c->np; if (np > 63) np = 63;
        e->arity |= (uint64_t)1 << np; if (!c->synth && np > e->maxnp) e->maxnp = np;
        if (!c->synth) for (int i = 0; i < c->np; i++) { Str *q = patName(c->params[i]); if (q) { e->pn = (Str **)realloc(e->pn, sizeof(Str *) * (size_t)(e->npn + 1)); e->pn[e->npn++] = q; } }
    }
}
static int lam_kind(Node *v) { return v && v->type == N_LAMBDA ? 1 : (v && (v->type == N_INT || v->type == N_FLT || v->type == N_STR || v->type == N_BOOL || v->type == N_NONE || v->type == N_ARR || v->type == N_OBJ)) ? 3 : 0; }

static void ck_prescan(Chk *k, Node **l, int n, CScope *s) {
    for (int i = 0; i < n; i++) {
        Node *x = l[i]; if (!x) continue;
        if (x->type == N_FNDECL) ck_decl_fn(k, s, x);
        else if (x->type == N_TYPEDECL) { CEnt *e = ck_own(s, x->name); if (!e) { e = ck_add(s, x->name, 2, 0, x->line); e->used = 1; e->maxnp = x->n; } }
        else if (x->type == N_ASSIGN && x->a->type == N_IDENT && (x->op == 0 || x->op == 1)) ck_addlater(s, x->a->name);
        else if (x->type == N_DESTR) ck_pnames(x->pat, s);
    }
}
static void ck_block(Chk *k, Node **l, int n, CScope *s) {
    ck_prescan(k, l, n, s);
    int dead = 0;
    for (int i = 0; i < n; i++) {
        Node *x = l[i]; if (!x) continue;
        if (dead && x->type != N_FNDECL && x->type != N_TYPEDECL) { ck_diag(k, x->line, 1, NULL, "unreachable code"); dead = 0; }
        ck_expr(k, x, s);
        if ((x->type == N_RETURN && !x->flag) || x->type == N_CTL) dead = 1;
    }
    ck_pending(k, s);
    ck_unused(k, s);
}
static void ck_sub(Chk *k, Node **l, int n, CScope *parent) {   /* вложенный блок со своей областью */
    CScope *s = ck_scope(k, parent, 0); ck_block(k, l, n, s);
}
static void ck_list(Chk *k, Node **l, int n, CScope *s) { for (int i = 0; i < n; i++) ck_expr(k, l[i], s); }

static Node *ck_root(Node *t) { while (t && (t->type == N_MEMBER || t->type == N_INDEX)) t = t->a; return t; }

static void ck_call(Chk *k, Node *n, CScope *s) {
    Node *f = n->a;
    if (f->type == N_IDENT && !strchr(f->name->s, '$')) {
        CEnt *e = ck_find(s, f->name, NULL);
        int spread = 0; for (int i = 0; i < n->n; i++) if (n->list[i]->type == N_SPREAD) spread = 1;
        if (e && !spread) {
            if (e->kind == 1 && e->maxnp >= 0 && !(e->arity & ((uint64_t)1 << (n->n > 63 ? 63 : n->n)))) {
                if (n->n > e->maxnp) ck_diag(k, n->line, 1, f->name->s, "function \"%s\" takes at most %d argument%s, but %d given (extra arguments are ignored)", f->name->s, e->maxnp, e->maxnp == 1 ? "" : "s", n->n);
                else ck_diag(k, n->line, 1, f->name->s, "function \"%s\" called with %d argument%s, it takes up to %d (a partial application, or a missing argument?)", f->name->s, n->n, n->n == 1 ? "" : "s", e->maxnp);
            } else if (e->kind == 3) ck_diag(k, n->line, 2, f->name->s, "\"%s\" is a constant value, not a function", f->name->s);
            else if (e->kind == 2 && e->maxnp >= 0 && n->n > e->maxnp) ck_diag(k, n->line, 2, f->name->s, "type \"%s\" has %d field%s, but %d argument%s given", f->name->s, e->maxnp, e->maxnp == 1 ? "" : "s", n->n, n->n == 1 ? "" : "s");
        }
    }
    ck_expr(k, f, s); ck_list(k, n->list, n->n, s);
}

static void ck_assign(Chk *k, Node *n, CScope *s) {
    Node *t = n->a;
    if (t->type == N_IDENT) {
        Str *nm = t->name;
        if (strchr(nm->s, '$')) { ck_expr(k, n->b, s); return; }
        if (n->op == 0) {
            ck_expr(k, n->b, s);
            CEnt *own = ck_own(s, nm);
            if (own && own->kind != 1) { ck_diag(k, n->line, 2, nm->s, own->mut ? "\"%s\" is already declared as mutable (use :=)" : "\"%s\" is already declared as a constant", nm->s); return; }
            CEnt *out = ck_find(s, nm, NULL);
            if (out && out->mut && out->kind == 0) { ck_diag(k, n->line, 2, nm->s, "\"%s\" is a mutable variable of an outer scope", nm->s); return; }
            if (!own) { CEnt *e = ck_add(s, nm, lam_kind(n->b), 0, n->line); if (e->kind == 1) { e->used = 1; int np = n->b->cl->np; e->maxnp = -1; (void)np; } }
            return;
        }
        if (n->op == 1) {
            ck_expr(k, n->b, s);
            CEnt *e = ck_find(s, nm, NULL);
            if (!e) { ck_add(s, nm, 0, 1, n->line); return; }
            if (!e->mut) ck_diag(k, n->line, 2, nm->s, e->kind == 1 ? "\"%s\" is a function and cannot be reassigned" : "\"%s\" is a constant and cannot be reassigned with :=", nm->s);
            return;
        }
        {   /* += -= *= */
            CEnt *e = ck_find(s, nm, NULL);
            if (!e && !ck_builtin(k, nm)) ck_ref(k, nm, n->line, s);
            ck_expr(k, n->b, s);
            return;
        }
    }
    if (n->op == 0) ck_diag(k, n->line, 2, NULL, "cannot assign to a field or element with = (use :=)");
    Node *r = ck_root(t);
    if (r && r->type == N_IDENT) { ck_ref(k, r->name, n->line, s); }
    else if (!r || (r->type != N_IDENT)) { ck_diag(k, n->line, 2, NULL, "cannot assign to an expression result"); }
    if (t->type == N_MEMBER) ck_expr(k, t->a, s); else { ck_expr(k, t->a, s); ck_expr(k, t->b, s); }
    ck_expr(k, n->b, s);
}

static void ck_arm(Chk *k, Node *a, CScope *s, int match) {
    CScope *as = ck_scope(k, s, 0);
    if (match && a->op == 1 && a->pat) ck_bind(k, a->pat, as, 0, 0);
    else if (a->a) ck_expr(k, a->a, as);
    if (match && a->c) ck_expr(k, a->c, as);
    if (a->flag) ck_block(k, a->list, a->n, as);
    else { if (a->b) ck_expr(k, a->b, as); ck_pending(k, as); ck_unused(k, as); }
}

static void ck_expr(Chk *k, Node *n, CScope *s) {
    if (!n) return;
    switch (n->type) {
        case N_INT: case N_FLT: case N_STR: case N_BOOL: case N_NONE: case N_CTL: break;
        case N_IDENT: ck_ref(k, n->name, n->line, s); break;
        case N_ISTR: case N_IFMT: ck_list(k, n->list, n->n, s); break;
        case N_ARR: ck_list(k, n->list, n->n, s); break;
        case N_OBJ: for (int i = 0; i < n->n; i++) ck_expr(k, n->list[i]->a, s); break;
        case N_SPREAD: case N_AWAIT: case N_UN: case N_TRY: case N_TRYSCOPE: case N_RETURN: ck_expr(k, n->a, s); break;
        case N_LAMBDA: ck_defer(s, n->cl); break;
        case N_CALL: ck_call(k, n, s); break;
        case N_BIND: ck_expr(k, n->a, s); ck_list(k, n->list, n->n, s); break;
        case N_NCALL: {
            if (n->a->type == N_IDENT) {
                CEnt *e = ck_find(s, n->a->name, NULL);
                if (e && e->kind == 1 && e->npn) for (int i = 0; i < n->n; i++) {
                    Str *an = n->names[i]; if (!an || !strcmp(an->s, "...")) continue;
                    int ok = 0; for (int j = 0; j < e->npn; j++) if (!strcmp(e->pn[j]->s, an->s)) ok = 1;
                    if (!ok) ck_diag(k, n->line, 2, an->s, "function \"%s\" has no parameter \"%s\"", n->a->name->s, an->s);
                }
            }
            ck_expr(k, n->a, s); ck_list(k, n->list, n->n, s); break;
        }
        case N_MEMBER: ck_expr(k, n->a, s); break;
        case N_INDEX: case N_SLICE: ck_expr(k, n->a, s); ck_expr(k, n->b, s); ck_expr(k, n->c, s); if (n->type == N_SLICE && n->n) ck_expr(k, n->list[0], s); break;
        case N_BIN: case N_WHEN: ck_expr(k, n->a, s); ck_expr(k, n->b, s); break;
        case N_CHAIN: ck_list(k, n->list, n->n, s); break;
        case N_IS: for (int i = 0; i < n->n; i++) ck_arm(k, n->list[i], s, 0); break;
        case N_MATCH: ck_expr(k, n->a, s); for (int i = 0; i < n->n; i++) ck_arm(k, n->list[i], s, 1); break;
        case N_FOREACH: ck_expr(k, n->a, s); if (n->b && n->b->type == N_LAMBDA) ck_defer(s, n->b->cl); else ck_expr(k, n->b, s); break;
        case N_AS: ck_expr(k, n->a, s); break;
        case N_ASSIGN: ck_assign(k, n, s); break;
        case N_FNDECL: ck_defer(s, n->cl); break;
        case N_TYPEDECL: {
            CScope *ts = ck_scope(k, s, 0);
            for (int i = 0; i < n->n; i++) { if (n->list[i]) ck_expr(k, n->list[i], ts); ck_add(ts, n->names[i], 0, 0, n->line)->used = 1; }
            ck_pending(k, ts); break;
        }
        case N_DESTR: {
            ck_expr(k, n->a, s);
            CScope *tmp = ck_scope(k, s, 0); ck_bind(k, n->pat, tmp, n->flag, 1);   /* имена образца → в текущую область */
            for (int i = 0; i < tmp->n; i++) {
                CEnt *o = ck_own(s, tmp->e[i].name);
                if (o && !o->mut && !n->flag) ck_diag(k, n->line, 2, tmp->e[i].name->s, "\"%s\" is already declared as a constant", tmp->e[i].name->s);
                else if (!o) { CEnt *e = ck_add(s, tmp->e[i].name, 0, n->flag, n->line); e->used = 0; }
            }
            break;
        }
        case N_BLOCK: ck_sub(k, n->list, n->n, s); break;
        default: break;
    }
}

int prism_check(const char *source, PrismDiag *out, int max) {
    const char *src = source ? source : "";
    PrismVM *pv = prism_new();
    if (!pv) return 0;
    VM *vm = &pv->vm;
    Chk k; memset(&k, 0, sizeof k); k.vm = vm; k.out = out; k.max = max;
    vm->err[0] = 0; vm->errline = 0; vm->errcol = 0; vm->jbp = &vm->jb;
    if (setjmp(vm->jb)) {
        const char *m = vm->err; const char *c = strstr(m, "): ");
        if (!strncmp(m, "SyntaxError (line ", 18) && c) m = c + 3; else if (!strncmp(m, "SyntaxError: ", 13)) m += 13;
        if (max > 0) { PrismDiag *d = &out[0]; memset(d, 0, sizeof *d); d->line = vm->errline; d->col = vm->errcol; d->severity = 2; snprintf(d->message, sizeof d->message, "syntax error: %.200s", m); k.n = 1; }
        prism_free(pv); return k.n;
    }
    int n = 0;
    Node **prog = parse_program(vm, src, (int)strlen(src), &n);
    VM *v = vm;
    Env *g = v->globals; k.gl = (Str **)malloc(sizeof(Str *) * (size_t)(g->n + 1)); k.ngl = 0;
    for (int i = 0; i < g->n; i++) k.gl[k.ngl++] = g->vars[i].name;
    CScope *top = ck_scope(&k, NULL, 0); top->top = 1;
    ck_block(&k, prog, n, top);
    for (int i = 0; i < k.nall; i++) { for (int j = 0; j < k.all[i]->n; j++) free(k.all[i]->e[j].pn); free(k.all[i]->e); free(k.all[i]->later); free(k.all[i]->pend); free(k.all[i]); }
    free(k.all); free(k.gl);
    prism_free(pv);
    for (int i = 1; i < k.n; i++) { PrismDiag t = out[i]; int j = i - 1; while (j >= 0 && out[j].line > t.line) { out[j + 1] = out[j]; j--; } out[j + 1] = t; }
    return k.n;
}
