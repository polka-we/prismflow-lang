
/* ---------------------------------------------------------------- AST */
typedef struct Pat Pat;

enum { P_ID, P_LIT, P_COND, P_OBJ, P_ARR, P_TYPED, P_GUARD };   /* P_GUARD: sub — последний параметр, expr — условие `when …` над всеми параметрами */
struct Pat {
    int k, line, n, anon;
    Str *name, *type, *rest;
    Node *expr;
    Pat *sub;
    Pat **items;
    Str **keys;
};

struct Clause {
    Pat **params; int np;
    int decl;                 /* объявлена как функция с именем (а не анонимная лямбда): next/stop из неё наружу — ошибка */
    int async;                /* в теле есть time.wait / await: вызов запускает задачу */
    Node **body; int nbody;   /* блок */
    Node *expr;               /* выражение (если не блок) */
    int isBlock;
    int simple;               /* 0 — не проверено, 1 — все параметры простые имена, 2 — нет */
    struct VCode *code; int vmstate, vmw; void *jk; int jstate, jdeopt; void *fk; int fstate, fdeopt; void *memo; int mstate;
    Node **defs;              /* значения параметров по умолчанию (по одному на параметр, NULL — нет) */
    int synth;                /* 1 — служебная клауза, дописанная для вызова с меньшим числом аргументов */   /* байткод тела: vmstate 0 — не пробовали, 1 — скомпилировано, 2 — не подходит */
};

enum {
    N_INT, N_FLT, N_STR, N_ISTR, N_BOOL, N_NONE, N_IDENT, N_ARR, N_OBJ, N_SPREAD, N_LAMBDA, N_CALL, N_MEMBER,
    N_INDEX, N_SLICE, N_BIN, N_UN, N_CHAIN, N_IS, N_MATCH, N_ARM, N_FOREACH, N_AS, N_ASSIGN, N_RETURN, N_CTL,
    N_FNDECL, N_TYPEDECL, N_DESTR, N_PROP, N_IFMT, N_BLOCK, N_BIND, N_WHEN, N_AWAIT, N_TRY, N_TRYSCOPE, N_NCALL   /* N_NCALL: вызов с именованными аргументами или ...obj; names[i] = имя, NULL (позиционный) или "..." (spread) */
};

struct Node {
    int type, line, col, op, flag, n, fold, chops, cidx, pure;
    Value dv;   /* N_FLT: готовое десятичное значение (вне арены) */
    Var *cv; Env *cte; unsigned cgen, cep, hep; int ccr, chit, cfail;   /* кэш поиска имени (см. env_find_cxo) */
    Value (*fn)(VM *, struct Node *, Env *);   /* специализированный вычислитель узла (выбирается при первом выполнении) */
    Str *name;
    Value v;
    Node *a, *b, *c;
    Node **list;
    Str **names;
    int *ops;
    Pat *pat;
    Clause *cl; int ncl;
};

typedef struct NV { Node **v; int n, cap; } NV;
static void nv_push(VM *vm, NV *nv, Node *x) {
    if (nv->n == nv->cap) {
        int nc = nv->cap ? nv->cap * 2 : 8;
        Node **a = (Node **)amalloc(vm, sizeof(Node *) * (size_t)nc);
        if (nv->n) memcpy(a, nv->v, sizeof(Node *) * (size_t)nv->n);
        nv->v = a; nv->cap = nc;
    }
    nv->v[nv->n++] = x;
}

typedef struct Slot { int kind; Str *nm[24]; int n; int sid; Node *nodes[32]; int nn; } Slot;
typedef struct Parser {
    VM *vm;
    Tok *t; int n, pos;
    int noArrow, tight; int sidN; int arm; int crUser; int ntry;
    Slot *slots[64]; int nslots;
    char dbuf[160];
    Node *hdefs[64]; int hdefn;
} Parser;

static Node *mknode(Parser *p, int type, int line) {
    Node *n = (Node *)amalloc(p->vm, sizeof(Node));
    n->type = type; n->line = line;
    n->col = -1;
    return n;
}
static Str *pi(Parser *p, const char *s) { return intern(p->vm, s, (int)strlen(s)); }

static Tok *peek(Parser *p, int k) { int i = p->pos + k; if (i >= p->n) i = p->n - 1; return &p->t[i]; }
static Tok *next(Parser *p) { Tok *t = &p->t[p->pos < p->n - 1 ? p->pos : p->n - 1]; if (p->pos < p->n - 1) p->pos++; return t; }
static int isOp(Parser *p, const char *v, int k) { return op_is(peek(p, k), v); }
static int isKw(Parser *p, const char *v, int k) { return kw_is(peek(p, k), v); }
static void skipNl(Parser *p) { while (peek(p, 0)->t == TK_NL) p->pos++; }
static int nlCount(Parser *p) { int k = 0; while (peek(p, k)->t == TK_NL) k++; return k; }
static const char *desc(Parser *p, Tok *t) {
    switch (t->t) {
        case TK_EOF: return "end of file";
        case TK_NL: return "end of line";
        case TK_STR: snprintf(p->dbuf, sizeof p->dbuf, "\"\"%.100s\"\"", t->str->s); return p->dbuf;
        case TK_ISTR: snprintf(p->dbuf, sizeof p->dbuf, "\"%.100s\"", t->str->s); return p->dbuf;
        case TK_ID: case TK_KW: snprintf(p->dbuf, sizeof p->dbuf, "\"%.100s\"", t->str->s); return p->dbuf;
        case TK_INT: snprintf(p->dbuf, sizeof p->dbuf, "\"%lld\"", (long long)t->i); return p->dbuf;
        case TK_FLT: snprintf(p->dbuf, sizeof p->dbuf, "\"%g\"", t->f); return p->dbuf;
        case TK_COP: snprintf(p->dbuf, sizeof p->dbuf, "\"%s%s\"", t->str->s, t->i ? "=" : ""); return p->dbuf;
        default: snprintf(p->dbuf, sizeof p->dbuf, "\"%s\"", t->o); return p->dbuf;
    }
}
static const char *after_hint(Tok *t) {   /* пояснение к «unexpected X after expression»: что здесь обычно имелось в виду */
    if (t->t == TK_OP && !t->o[1]) {
        switch (t->o[0]) {
            case ':': return " (the statement is already complete). A colon is used only in a field [key: value], a named argument f(name: value), in := and in ::";
            case '=': return " (the statement is already complete). `=` declares a name at the start of a statement (name = value); to compare, write ==";
            case ')': case ']': case '}': return " (there is a closing bracket without an opening one)";
        }
    }
    if (t->t == TK_OP && !strcmp(t->o, "->")) return " (the statement is already complete). `->` belongs to a function: x -> expression";
    if (t->t == TK_ID && (id_is(t, "where") || id_is(t, "wh"))) return " (there is no `where`: to filter write xs.keep(condition), e.g. xs.keep(<2) or users.keep(.age > 17))";
    if (t->t == TK_ID && (id_is(t, "select") || id_is(t, "sel"))) return " (there is no `select`: to transform write xs.map(f), e.g. xs.map(_ * 2) or users.map(.name))";
    if (t->t == TK_ID || t->t == TK_INT || t->t == TK_FLT || t->t == TK_STR || t->t == TK_ISTR) return " (two values in a row: separate call arguments with commas inside parentheses, f(a, b), or join the values with an operator)";
    return "";
}
static void pfail(Parser *p, Tok *t, const char *fmt, ...) {
    char tmp[300]; va_list ap; va_start(ap, fmt); vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    { Tok *et = t ? t : peek(p, 0); p->vm->errcol = et->t == TK_EOF ? -1 : et->col; synerr(p->vm, et->line, "%s", tmp); }
}
static void expectOp(Parser *p, const char *v) {
    if (!isOp(p, v, 0)) {
        /* { и } создаёт сам отступ: в сообщении про них не говорим */
        if (!strcmp(v, "{")) pfail(p, NULL, "expected indented block, got %s", desc(p, peek(p, 0)));
        pfail(p, NULL, "expected \"%s\", got %s", v, desc(p, peek(p, 0)));
    }
    next(p);
}
static Str *expectId(Parser *p) {
    Tok *t = peek(p, 0);
    if (t->t != TK_ID) pfail(p, NULL, "expected identifier, got %s", desc(p, t));
    return next(p)->str;
}
static int findClose(Parser *p, int from) {
    int d = 0;
    for (int k = from; k < p->n; k++) {
        Tok *t = &p->t[k];
        if (t->t == TK_OP) {
            if (is_open(t)) d++;
            else if (is_close(t)) { d--; if (d == 0) return k; }
        }
    }
    return -1;
}
static int arrowAfterGroup(Parser *p) {
    if (p->noArrow) return 0;
    int c = findClose(p, p->pos);
    if (c < 0) return 0;
    int k = c + 1; while (k < p->n && p->t[k].t == TK_NL) k++;
    return k < p->n && op_is(&p->t[k], "->");
}

static Node *parseExpr(Parser *p);
static int hasCall(Node *n);
static Node *parseBinary(Parser *p, int min);
static Node *parseBinaryFrom(Parser *p, Node *left, int min);
static Node *parseUnary(Parser *p);
static Node *parsePostfix(Parser *p, Node *e);
static Node *parsePrimary(Parser *p);
static Pat *parsePat(Parser *p, int mm);
static Pat *parsePatValue(Parser *p, int mm);
static Node *parseIsExpr(Parser *p, int allowNoElse);
static Node *parseMatch(Parser *p, Node *subject);
static Node *parseLambdaHere(Parser *p);
static Node **parseStatements(Parser *p, int untilBrace, int *outn);
static Node **parseBlock(Parser *p, int *outn);
static Node *parseStatement(Parser *p);
static Node *parseIStr(Parser *p, Str *raw, int line);

static int binPrec(const char *o) {
    static const struct { const char *o; int p; } T[] = {
        {"or",1},{"and",2},{"??",3},{"==",4},{"!=",4},{"<",4},{">",4},{"<=",4},{">=",4},{"in",4},{"has",4},{"is",4},
        {"|",5},{"^",6},{"&",7},{"<<",8},{">>",8},{"+",9},{"-",9},{"*",10},{"/",10},{"%",10},{"**",11},{NULL,0}};
    for (int i = 0; T[i].o; i++) if (!strcmp(T[i].o, o)) return T[i].p;
    return -1;
}
static int opCode(const char *o) {
    static const struct { const char *o; int c; } T[] = {
        {"+",OP_ADD},{"-",OP_SUB},{"*",OP_MUL},{"/",OP_DIV},{"%",OP_MOD},{"**",OP_POW},{"==",OP_EQ},{"!=",OP_NE},
        {"<",OP_LT},{">",OP_GT},{"<=",OP_LE},{">=",OP_GE},{"and",OP_AND},{"or",OP_OR},{"in",OP_IN},{"has",OP_HAS},{"is",OP_IS},{"??",OP_NC},{"&",OP_BAND},{"|",OP_BOR},{"^",OP_BXOR},{"<<",OP_SHL},{">>",OP_SHR},{NULL,0}};
    for (int i = 0; T[i].o; i++) if (!strcmp(T[i].o, o)) return T[i].c;
    return -1;
}
static int isCmp(int op) { return op == OP_LT || op == OP_GT || op == OP_LE || op == OP_GE; }
static int isImplicitOp(const Tok *t) {
    if (t->t != TK_OP) return 0;
    static const char *I[] = { "%", "+", "*", "/", "**", "==", "!=", "<", ">", "<=", ">=", NULL };
    for (int i = 0; I[i]; i++) if (!strcmp(t->o, I[i])) return 1;
    return 0;
}

/* ---------------------------------------------------------------- «дырки» _ */
static int isHoleName(Str *s) { /* _ или _N */
    if (s->s[0] != '_') return 0;
    if (s->len == 1) return 1;
    for (int i = 1; i < s->len; i++) if (!isdigit((unsigned char)s->s[i])) return 0;
    return 1;
}
static Pat *mkIdPat(Parser *p, Str *name, int line) { Pat *x = (Pat *)amalloc(p->vm, sizeof(Pat)); x->k = P_ID; x->name = name; x->line = line; return x; }

static Node *mkLambdaFromSlot(Parser *p, Slot *col, Node *body, Node **stmts, int nst, int isBlock, int line) {
    int maxn = 0;
    for (int i = 0; i < col->n; i++) {
        Str *s = col->nm[i];
        if (s->s[0] == '_' && s->len > 1) { int k = atoi(s->s + 1); if (k > maxn) maxn = k; }
    }
    char suf[16] = ""; if (col->sid) snprintf(suf, sizeof suf, "$%d", col->sid);
    for (int i = 0; i < col->nn; i++) if (!strchr(col->nodes[i]->name->s, '$')) { char b[40]; snprintf(b, sizeof b, "%s%s", col->nodes[i]->name->s, suf); col->nodes[i]->name = pi(p, b); }
    int np = maxn;
    for (int i = 0; i < col->n; i++) if (!(col->nm[i]->s[0] == '_' && col->nm[i]->len > 1)) np++;
    Clause *c = (Clause *)amalloc(p->vm, sizeof(Clause));
    c->params = (Pat **)amalloc(p->vm, sizeof(Pat *) * (size_t)(np + 1)); c->np = np;
    for (int i = 1; i <= maxn; i++) { char b[16]; snprintf(b, sizeof b, "_%d%s", i, suf); c->params[i - 1] = mkIdPat(p, pi(p, b), line); }
    int w = maxn;
    for (int i = 0; i < col->n; i++) if (!(col->nm[i]->s[0] == '_' && col->nm[i]->len > 1)) c->params[w++] = mkIdPat(p, col->nm[i], line);
    c->isBlock = isBlock;
    if (isBlock) { c->body = stmts; c->nbody = nst; } else c->expr = body;
    Node *n = mknode(p, N_LAMBDA, line); n->cl = c; n->ncl = 1;
    return n;
}
static void slotAdd(Slot *s, Str *nm) {
    for (int i = 0; i < s->n; i++) if (s->nm[i] == nm) return;
    if (s->n < 24) s->nm[s->n++] = nm;
}
static void pushSlot(Parser *p, Slot *s, int kind) {
    if (p->nslots >= 64) pfail(p, NULL, "nesting too deep");
    memset(s, 0, sizeof *s); s->kind = kind; p->slots[p->nslots++] = s;
}
static void popSlot(Parser *p) { p->nslots--; }

/* ---------------------------------------------------------------- операторы */
static Node **parseStatements(Parser *p, int untilBrace, int *outn) {
    NV out = { 0 };
    for (;;) {
        skipNl(p);
        Tok *t = peek(p, 0);
        if (t->t == TK_EOF) { if (untilBrace) pfail(p, NULL, "unclosed \"{\""); break; }
        if (isOp(p, "}", 0)) { if (untilBrace) break; pfail(p, NULL, "unmatched \"}\""); }
        Node *st = parseStatement(p);
        if (isOp(p, ",", 0) && (st->type == N_IDENT || st->type == N_MEMBER || st->type == N_INDEX)) {
            /* a, b := b, a — все правые части вычисляются до присваивания (через скрытые временные имена) */
            Node *ts[16]; Node *vs[16]; int nt = 1, nvs = 0; ts[0] = st; int mline = st->line;
            while (isOp(p, ",", 0)) {
                next(p); skipNl(p);
                if (nt >= 16) pfail(p, NULL, "multiple assignment: at most 16 targets");
                Node *t2 = parseUnary(p);
                if (t2->type != N_IDENT && t2->type != N_MEMBER && t2->type != N_INDEX) pfail(p, NULL, "multiple assignment: target must be a name, element or field");
                ts[nt++] = t2;
            }
            Tok *aop = peek(p, 0);
            if (!(aop->t == TK_OP && (!strcmp(aop->o, "=") || !strcmp(aop->o, ":=")))) pfail(p, NULL, "multiple assignment: expected = or := after the target list, got %s", desc(p, aop));
            int mop = !strcmp(aop->o, "=") ? 0 : 1;
            next(p); skipNl(p);
            for (;;) {
                if (nvs >= 16) pfail(p, NULL, "multiple assignment: at most 16 values");
                vs[nvs++] = parseExpr(p);
                if (isOp(p, ",", 0)) { next(p); skipNl(p); continue; }
                break;
            }
            if (nvs != nt) pfail(p, NULL, "multiple assignment: %d targets but %d values", nt, nvs);
            static int mcount = 0; int mid = mcount++;
            for (int k = 0; k < nt; k++) {
                char nm[40]; snprintf(nm, sizeof nm, "$m%d_%d", mid, k);
                Node *id = mknode(p, N_IDENT, mline); id->name = pi(p, nm);
                Node *as = mknode(p, N_ASSIGN, mline); as->a = id; as->b = vs[k]; as->op = 1;
                nv_push(p->vm, &out, as);
            }
            for (int k = 0; k < nt; k++) {
                char nm[40]; snprintf(nm, sizeof nm, "$m%d_%d", mid, k);
                Node *id = mknode(p, N_IDENT, mline); id->name = pi(p, nm);
                Node *as = mknode(p, N_ASSIGN, mline); as->a = ts[k]; as->b = id; as->op = mop;
                nv_push(p->vm, &out, as);
            }
            Tok *e2 = peek(p, 0);
            if (e2->t == TK_NL || e2->t == TK_EOF || isOp(p, "}", 0)) continue;
            pfail(p, NULL, "unexpected %s after expression%s", desc(p, e2), after_hint(e2));
        }
        Node *pv = out.n ? out.v[out.n - 1] : NULL;
        if (st->type == N_FNDECL && st->flag && pv && pv->type == N_FNDECL && pv->flag && pv->name == st->name) {
            Clause *nc = (Clause *)amalloc(p->vm, sizeof(Clause) * (size_t)(pv->ncl + st->ncl));
            memcpy(nc, pv->cl, sizeof(Clause) * (size_t)pv->ncl);
            memcpy(nc + pv->ncl, st->cl, sizeof(Clause) * (size_t)st->ncl);
            pv->cl = nc; pv->ncl += st->ncl;
        } else if (pv && pv->type == N_FNDECL && pv->flag && st->type == N_ASSIGN && st->op == 0 && st->a->type == N_IDENT && st->a->name == pv->name) {
            /* «имя = _ * …» после частных случаев — ещё один случай той же функции */
            Clause *nc = (Clause *)amalloc(p->vm, sizeof(Clause) * (size_t)(pv->ncl + 1));
            memcpy(nc, pv->cl, sizeof(Clause) * (size_t)pv->ncl);
            if (st->b->type == N_LAMBDA) nc[pv->ncl] = st->b->cl[0];
            else { memset(&nc[pv->ncl], 0, sizeof(Clause)); nc[pv->ncl].expr = st->b; }
            pv->cl = nc; pv->ncl += 1;
        } else nv_push(p->vm, &out, st);
        Tok *e = peek(p, 0); Tok *prev = &p->t[p->pos > 0 ? p->pos - 1 : 0];
        if (e->t == TK_NL || e->t == TK_EOF || isOp(p, "}", 0) || (prev->t == TK_OP && !strcmp(prev->o, "}"))) continue;
        pfail(p, NULL, "unexpected %s after expression%s", desc(p, e), after_hint(e));
    }
    *outn = out.n;
    return out.v;
}
static Node **parseBlock(Parser *p, int *outn) {
    expectOp(p, "{");
    Node **s = parseStatements(p, 1, outn);
    expectOp(p, "}");
    return s;
}

static int isHeadTok(Tok *t) { return t->t == TK_ID || t->t == TK_INT || t->t == TK_FLT || t->t == TK_STR || (t->t == TK_KW && (kw_is(t, "true") || kw_is(t, "false") || kw_is(t, "none"))); }
static int headMode(Parser *p) { /* 0 - нет, 1 - paren, 2 - bare */
    Tok *t = peek(p, 0); if (t->t != TK_ID) return 0;
    Tok *n1 = peek(p, 1);
    if ((id_is(t, "put") || id_is(t, "putln")) && n1->t == TK_ID && op_is(peek(p, 2), "=")) return 0;   /* «putln n=…» — это вывод с присваиванием, а не объявление новой putln */
    if (op_is(n1, "(")) {
        int c = findClose(p, p->pos + 1);
        if (c > 0 && c + 1 < p->n) {
            Tok *a = &p->t[c + 1];
            if (kw_is(a, "when")) { int d = 0; for (int q = c + 2; q < p->n; q++) { Tok *x = &p->t[q]; if (x->t == TK_NL || x->t == TK_EOF) return 0; if (x->t != TK_OP) continue; int sg = x->o[1] == 0; if (sg && (x->o[0] == '(' || x->o[0] == '[' || (x->o[0] == '{' && !(d == 0 && x->gen)))) d++; else if (sg && (x->o[0] == ')' || x->o[0] == ']' || x->o[0] == '}')) d--; else if (d == 0 && sg && (x->o[0] == '=' || (x->o[0] == '{' && x->gen))) return 1; } return 0; }
            return a->t == TK_OP && (!strcmp(a->o, "=") || !strcmp(a->o, "{")) ? 1 : 0;
        }
        return 0;
    }
    if (n1->t == TK_OP && n1->o[0] == '{' && n1->o[1] == 0 && n1->gen) return 2;
    if (isImplicitOp(n1)) {
        /* имя < 0 = …  — случай по условию на аргумент */
        int d = 0;
        for (int k = 1; ; k++) {
            Tok *x = peek(p, k);
            if (x->t == TK_NL || x->t == TK_EOF) return 0;
            if (x->t != TK_OP) continue;
            int single = x->o[1] == 0;
            if (single && (x->o[0] == '(' || x->o[0] == '[' || (x->o[0] == '{' && !(d == 0 && x->gen)))) d++;
            else if (single && (x->o[0] == ')' || x->o[0] == ']' || x->o[0] == '}')) d--;
            else if (d == 0 && ((single && x->o[0] == '=') || (single && x->o[0] == '{' && x->gen))) return 2;
        }
    }
    #define ISGRP(tk) ((tk)->t == TK_OP && (tk)->o[0] == '[' && (tk)->o[1] == 0 && (tk)->sp)
    if (isHeadTok(n1) || ISGRP(n1)) {
        int k = 1;
        for (;;) {
            Tok *x = peek(p, k);
            if (isHeadTok(x)) k++;
            else if (ISGRP(x)) { int c = findClose(p, p->pos + k); if (c <= 0) return 0; k = c - p->pos + 1; }
            else break;
        }
        Tok *a = peek(p, k);
        if (kw_is(a, "when") && k > 1) {   /* имя a b when условие = … */
            int d = 0;
            for (int q = k + 1; ; q++) {
                Tok *x = peek(p, q);
                if (x->t == TK_NL || x->t == TK_EOF) return 0;
                if (x->t != TK_OP) continue;
                int sg = x->o[1] == 0;
                if (sg && (x->o[0] == '(' || x->o[0] == '[' || (x->o[0] == '{' && !(d == 0 && x->gen)))) d++;
                else if (sg && (x->o[0] == ')' || x->o[0] == ']' || x->o[0] == '}')) d--;
                else if (d == 0 && sg && (x->o[0] == '=' || (x->o[0] == '{' && x->gen))) return 2;
            }
        }
        if (isImplicitOp(a) && peek(p, k - 1)->t == TK_ID) {   /* имя n<0 = … — параметр с условием */
            int d = 0;
            for (int q = k; ; q++) {
                Tok *x = peek(p, q);
                if (x->t == TK_NL || x->t == TK_EOF) return 0;
                if (x->t != TK_OP) continue;
                int single = x->o[1] == 0;
                if (single && (x->o[0] == '(' || x->o[0] == '[' || (x->o[0] == '{' && !(d == 0 && x->gen)))) d++;
                else if (single && (x->o[0] == ')' || x->o[0] == ']' || x->o[0] == '}')) d--;
                else if (d == 0 && ((single && x->o[0] == '=') || (single && x->o[0] == '{' && x->gen))) return 2;
            }
        }
        return a->t == TK_OP && (!strcmp(a->o, "=") || !strcmp(a->o, "{")) ? 2 : 0;
    }
    return 0;
}
static Value tok_int(Parser *p, Tok *t) { return t->gen ? big_parse(p->vm, t->str->s, t->str->len, 0) : V_int(t->i); }
static Pat *newPat(Parser *p, int k, int line) { Pat *x = (Pat *)amalloc(p->vm, sizeof(Pat)); x->k = k; x->line = line; return x; }
static Pat *litPat(Parser *p, Node *e) { Pat *x = newPat(p, P_LIT, e->line); x->expr = e; return x; }

static int is_typename(const char *s);
/* `Add [l, r]`: имена в скобках после типа - это поля (по имени), а не элементы массива */
static Pat *typedFields(Parser *p, Str *type, Pat *x, Tok *at) {
    if (x->k != P_ARR || is_typename(type->s)) return x;
    Pat *o = newPat(p, P_OBJ, x->line); o->n = 0;
    o->keys = (Str **)amalloc(p->vm, sizeof(Str *) * (size_t)(x->n + 1));
    o->items = (Pat **)amalloc(p->vm, sizeof(Pat *) * (size_t)(x->n + 1));
    if (x->rest) pfail(p, at, "in %s [...] list field names: %s [a, b] or %s [a:, b: 0]", type->s, type->s, type->s);
    for (int i = 0; i < x->n; i++) {
        Pat *e = x->items[i];
        if (e->k != P_ID) pfail(p, at, "in %s [...] list field names: %s [a, b] or %s [a:, b: 0]", type->s, type->s, type->s);
        if (!strcmp(e->name->s, "_")) continue;
        o->keys[o->n] = e->name; o->items[o->n] = e; o->n++;
    }
    return o;
}
/* `is Add [l, r]` - шаблон с типом, а не обращение по индексу */
static int typedArmAhead(Parser *p) {
    Tok *t = peek(p, 0), *o = peek(p, 1);
    if (t->t != TK_ID || !(t->str->s[0] >= 'A' && t->str->s[0] <= 'Z') || !(op_is(o, "[") || op_is(o, "{"))) return 0;
    for (int i = 0; i + 1 < p->n; i++)
        if (p->t[i].t == TK_ID && id_is(&p->t[i], "type") && p->t[i + 1].t == TK_ID && p->t[i + 1].str == t->str) return 1;
    int c = findClose(p, p->pos + 1), d = 0;
    for (int i = p->pos + 1; c >= 0 && i <= c; i++) {
        Tok *k = &p->t[i];
        if (op_is(k, "(") || op_is(k, "[") || op_is(k, "{")) d++;
        else if (op_is(k, ")") || op_is(k, "]") || op_is(k, "}")) d--;
        else if (d == 1 && (op_is(k, ",") || op_is(k, ":"))) return 1;
    }
    return 0;
}
static Pat *headParam(Parser *p, int inParens) {
    Tok *t = peek(p, 0);
    if (t->t == TK_ID && inParens) {
        Tok *nx = peek(p, 1);
        if (nx->t == TK_ID) { next(p); next(p); Pat *x = newPat(p, P_TYPED, t->line); x->type = t->str; x->sub = mkIdPat(p, nx->str, t->line); return x; }
        if (nx->t == TK_OP && (!strcmp(nx->o, "{") || !strcmp(nx->o, "["))) { next(p); Pat *x = newPat(p, P_TYPED, t->line); x->type = t->str; Tok *at = peek(p, 0); x->sub = typedFields(p, t->str, parsePat(p, 1), at); return x; }
    }
    if (t->t == TK_ID && !inParens && isImplicitOp(peek(p, 1))) {   /* n<0: имя с условием */
        next(p);
        Node *left = mknode(p, N_IDENT, t->line); left->name = pi(p, "$subject");
        int sv = p->noArrow; p->noArrow = 1;
        Pat *x = newPat(p, P_COND, t->line); x->name = t->str; x->expr = parseBinaryFrom(p, left, 0);
        p->noArrow = sv; return x;
    }
    if (t->t == TK_ID) { next(p); return mkIdPat(p, t->str, t->line); }
    if (t->t == TK_INT) { next(p); Node *e = mknode(p, N_INT, t->line); e->v = tok_int(p, t); return litPat(p, e); }
    if (t->t == TK_FLT) { next(p); Node *e = mknode(p, N_FLT, t->line); e->v = V_flt(t->f); e->name = t->str; e->flag = t->gen; return litPat(p, e); }
    if (t->t == TK_STR) { next(p); Node *e = mknode(p, N_STR, t->line); e->v = V_str(t->str); return litPat(p, e); }
    if (kw_is(t, "true") || kw_is(t, "false")) { next(p); Node *e = mknode(p, N_BOOL, t->line); e->v = V_bool(kw_is(t, "true")); return litPat(p, e); }
    if (kw_is(t, "none")) { next(p); return litPat(p, mknode(p, N_NONE, t->line)); }
    if (op_is(t, "-") && (peek(p, 1)->t == TK_INT || peek(p, 1)->t == TK_FLT)) {
        next(p); Tok *x = next(p);
        Node *e = mknode(p, x->t == TK_INT ? N_INT : N_FLT, t->line);
        e->v = x->t == TK_INT ? (x->gen ? big_norm(big_neg(p->vm, big_of(p->vm, tok_int(p, x)))) : V_int(-x->i)) : V_flt(-x->f);
        if (x->t == TK_FLT && x->str) { char nb[96]; snprintf(nb, sizeof nb, "-%s", x->str->s); e->name = mkstr(p->vm, nb, (int)strlen(nb)); e->flag = x->gen; }
        return litPat(p, e);
    }
    if (op_is(t, "{") || op_is(t, "[")) return parsePat(p, 1);
    if (isImplicitOp(t)) {
        Node *left = mknode(p, N_IDENT, t->line); left->name = pi(p, "$subject");
        int sv = p->noArrow; p->noArrow = 1;
        Pat *x = newPat(p, P_COND, t->line); x->expr = parseBinaryFrom(p, left, 0); x->anon = 1;
        p->noArrow = sv; return x;
    }
    pfail(p, t, "function header: expected parameter name, literal or pattern, got %s", desc(p, t));
    return NULL;
}
static Node *headTail(Parser *p, Str *name, int line, Pat **params, int np, int mode);
static int cmdAhead(Parser *p);
static Node *parseCommand(Parser *p);
/* crange(b) → range(1, b + 1), crange(a, b) → range(a, b + 1): остаётся обычным range, поэтому JIT и замкнутые формулы работают как раньше;
   если программа сама объявляет функцию crange — вызовы не трогаем */
static Node *crangeSugar(Parser *p, Node *c) {
    if (!p->crUser) {
        p->crUser = 1;
        for (int i = 0; i < p->n; i++) if (p->t[i].t == TK_ID && p->t[i].str && !strcmp(p->t[i].str->s, "crange") && (i == 0 || p->t[i - 1].t == TK_NL)) { p->crUser = 2; break; }
    }
    if (p->crUser == 2) return c;
    for (int i = 0; i < c->n; i++) if (c->list[i]->type == N_SPREAD) return c;
    int line = c->line;
    Node *hi = c->list[c->n - 1];
    Node *one = mknode(p, N_INT, line); one->v = V_int(1);
    Node *add = mknode(p, N_BIN, line); add->op = OP_ADD; add->a = hi; add->b = one;
    Node *lo = c->n == 2 ? c->list[0] : NULL;
    if (!lo) { lo = mknode(p, N_INT, line); lo->v = V_int(1); }
    Node *id = mknode(p, N_IDENT, line); id->name = pi(p, "range");
    Node *r = mknode(p, N_CALL, line); r->col = c->col; r->a = id; r->n = 2;
    r->list = (Node **)amalloc(p->vm, sizeof(Node *) * 3); r->list[0] = lo; r->list[1] = add;
    return r;
}
static Node *parseHead(Parser *p, int mode) {
    Tok *t = next(p);
    Pat *params[64]; int np = 0;
    p->hdefn = 0;
    if (mode == 1) {
        next(p); skipNl(p);
        while (!isOp(p, ")", 0)) {
            if (np >= 64) pfail(p, NULL, "too many parameters");
            params[np++] = headParam(p, 1); p->hdefs[np - 1] = NULL;
            if (isOp(p, ":", 0)) { next(p); skipNl(p); p->hdefs[np - 1] = parseExpr(p); p->hdefn++; }
            skipNl(p);
            if (isOp(p, ",", 0)) { next(p); skipNl(p); }
            else if (!isOp(p, ")", 0)) pfail(p, NULL, "expected \",\" or \")\", got %s", desc(p, peek(p, 0)));
        }
        expectOp(p, ")");
    } else while (!isOp(p, "=", 0) && !isOp(p, "{", 0) && !isKw(p, "when", 0)) { if (np >= 64) pfail(p, NULL, "too many parameters"); params[np++] = headParam(p, 0); }
    if (isKw(p, "when", 0)) {   /* условие над всеми параметрами */
        Tok *w = next(p);
        if (np == 0) pfail(p, w, "\"when\" in a function header needs at least one parameter");
        if (p->hdefn) pfail(p, w, "\"when\" in a function header cannot be combined with default values");
        int sv = p->noArrow; p->noArrow = 1;
        Pat *g = newPat(p, P_GUARD, w->line); g->sub = params[np - 1]; int st = p->tight; p->tight = 1; g->expr = parseBinary(p, 0); p->tight = st;
        p->noArrow = sv; params[np - 1] = g;
    }
    return headTail(p, t->str, t->line, params, np, mode);
}
static Str *patName(Pat *x) { return x->k == P_ID ? x->name : (x->k == P_TYPED && x->sub && x->sub->k == P_ID) ? x->sub->name : NULL; }
static Node *applyDefaults(Parser *p, Node *n, Str *name, int line, Node **defs) {
    Clause *c = n->cl; int np = c->np, first = -1;
    for (int i = 0; i < np; i++) {
        if (defs[i]) { if (first < 0) first = i; }
        else if (first >= 0) pfail(p, NULL, "a parameter without a default value cannot follow one with a default value");
    }
    for (int i = 0; i < first; i++) if (!patName(c->params[i])) pfail(p, NULL, "parameters before one with a default value must be plain names");
    int extra = np - first;
    Clause *nc = (Clause *)amalloc(p->vm, sizeof(Clause) * (size_t)(1 + extra));
    nc[0] = *c; nc[0].defs = (Node **)amalloc(p->vm, sizeof(Node *) * (size_t)(np + 1)); memcpy(nc[0].defs, defs, sizeof(Node *) * (size_t)np);
    for (int k = np - 1; k >= first; k--) {
        Clause *sc = &nc[1 + (np - 1 - k)]; memset(sc, 0, sizeof *sc);
        sc->np = k; sc->synth = 1; sc->params = (Pat **)amalloc(p->vm, sizeof(Pat *) * (size_t)(k + 1)); memcpy(sc->params, c->params, sizeof(Pat *) * (size_t)k);
        Node *call = mknode(p, N_CALL, line); Node *id = mknode(p, N_IDENT, line); id->name = name; call->a = id; call->n = k + 1;   /* по одному значению за шаг: следующее значение по умолчанию видит предыдущие */
        call->list = (Node **)amalloc(p->vm, sizeof(Node *) * (size_t)(k + 2));
        for (int i = 0; i < k; i++) { Node *a = mknode(p, N_IDENT, line); a->name = patName(c->params[i]); call->list[i] = a; }
        call->list[k] = defs[k];
        sc->expr = call; sc->isBlock = 0;
    }
    n->cl = nc; n->ncl = 1 + extra; return n;
}
static void wrapTry(Parser *p, Clause *c, int before);
static Node *headTail(Parser *p, Str *name, int line, Pat **params, int np, int mode) {
    int tryb = p->ntry;
    Node *ldefs[64]; int ldn = p->hdefn; if (ldn) memcpy(ldefs, p->hdefs, sizeof(Node *) * (size_t)np); p->hdefn = 0;
    Clause *c = (Clause *)amalloc(p->vm, sizeof(Clause));
    c->params = (Pat **)amalloc(p->vm, sizeof(Pat *) * (size_t)(np + 1)); memcpy(c->params, params, sizeof(Pat *) * (size_t)np); c->np = np;
    if (isOp(p, "{", 0)) {
        int zero = mode == 2 && np == 0; /* «имя =» с телом на следующих строках */
        Slot col; memset(&col, 0, sizeof col);
        if (zero) pushSlot(p, &col, 'd');
        c->body = parseBlock(p, &c->nbody); c->isBlock = 1;
        if (zero) popSlot(p);
        if (zero && col.n) {
            Node *lam = mkLambdaFromSlot(p, &col, NULL, c->body, c->nbody, 1, line);
            Node *n = mknode(p, N_FNDECL, line); n->name = name; n->flag = 1; n->cl = lam->cl; n->ncl = 1; return n;
        }
        if (zero) {
            Node *blk = mknode(p, N_BLOCK, line); blk->list = c->body; blk->n = c->nbody;
            Node *id = mknode(p, N_IDENT, line); id->name = name;
            Node *as = mknode(p, N_ASSIGN, line); as->a = id; as->b = blk; as->op = 0; return as;
        }
    }
    else {
        next(p); skipNl(p);
        Slot col; pushSlot(p, &col, 'd');
        int sv = p->noArrow; p->noArrow = 0;
        Node *body = cmdAhead(p) ? parseCommand(p) : parseExpr(p);
        p->noArrow = sv; popSlot(p);
        if (col.n == 1 && col.nm[0] == pi(p, "_1")) {   /* f <0 = _ : дырка — значение аргумента с условием */
            int na = 0, wa = -1; for (int i = 0; i < np; i++) if (params[i]->k == P_COND && params[i]->anon) { na++; wa = i; }
            if (na == 1) { params[wa]->name = col.nm[0]; c->params[wa] = params[wa]; col.n = 0; }
        }
        if (col.n) body = mkLambdaFromSlot(p, &col, body, NULL, 0, 0, body->line);
        c->expr = body; c->isBlock = 0;
    }
    wrapTry(p, c, tryb);
    Node *n = mknode(p, N_FNDECL, line); n->name = name; n->flag = 1; n->cl = c; n->ncl = 1;
    if (ldn) return applyDefaults(p, n, name, line, ldefs);
    return n;
}

static Pat **parseParamList(Parser *p, const char *close, int *outn) {
    Pat *tmp[64]; int n = 0; skipNl(p);
    while (!isOp(p, close, 0)) {
        if (n >= 64) pfail(p, NULL, "too many parameters");
        tmp[n++] = parsePat(p, 0); skipNl(p);
        if (isOp(p, ",", 0)) { next(p); skipNl(p); }
        else if (!isOp(p, close, 0)) pfail(p, NULL, "expected \",\" or \"%s\", got %s", close, desc(p, peek(p, 0)));
    }
    expectOp(p, close);
    Pat **r = (Pat **)amalloc(p->vm, sizeof(Pat *) * (size_t)(n + 1)); memcpy(r, tmp, sizeof(Pat *) * (size_t)n);
    *outn = n; return r;
}
static void wrapTry(Parser *p, Clause *c, int before) {
    if (p->ntry == before) return;
    Node *sc = mknode(p, N_TRYSCOPE, 0);
    if (c->isBlock) { Node *b = mknode(p, N_BLOCK, 0); b->list = c->body; b->n = c->nbody; sc->a = b; c->body = NULL; c->nbody = 0; c->isBlock = 0; }
    else sc->a = c->expr;
    c->expr = sc;
}
static void parseFnBody0(Parser *p, Clause *c);
static int cmdAhead(Parser *p);
static Node *parseCommand(Parser *p);
static void parseFnBody(Parser *p, Clause *c) { int b = p->ntry; parseFnBody0(p, c); wrapTry(p, c, b); }
static void parseFnBody0(Parser *p, Clause *c) {
    skipNl(p);
    if (isOp(p, "->", 0)) {
        next(p); skipNl(p);
        if (isOp(p, "{", 0)) { c->body = parseBlock(p, &c->nbody); c->isBlock = 1; return; }
        int sv = p->noArrow; p->noArrow = 0; c->expr = cmdAhead(p) ? parseCommand(p) : parseExpr(p); p->noArrow = sv; c->isBlock = 0; return;
    }
    c->body = parseBlock(p, &c->nbody); c->isBlock = 1;
}

static Node *parseTypeDecl(Parser *p) {
    Tok *t = next(p); Str *name = next(p)->str; next(p); skipNl(p);
    Str *fields[64]; Node *defs[64]; int n = 0;
    while (!isOp(p, "}", 0)) {
        Tok *f = peek(p, 0);
        if (f->t != TK_ID) pfail(p, NULL, "type: expected field name, got %s", desc(p, f));
        next(p); Node *def = NULL;
        if (isOp(p, "=", 0) || isOp(p, ":", 0)) { next(p); skipNl(p); int sv = p->noArrow; p->noArrow = 0; def = parseExpr(p); p->noArrow = sv; }
        if (n >= 64) pfail(p, NULL, "too many fields");
        fields[n] = f->str; defs[n] = def; n++;
        int sep = 0;
        while (isOp(p, ",", 0) || peek(p, 0)->t == TK_NL) { next(p); sep = 1; }
        if (!sep && !isOp(p, "}", 0)) pfail(p, NULL, "expected \",\" or \"}\", got %s", desc(p, peek(p, 0)));
    }
    expectOp(p, "}");
    Node *nd = mknode(p, N_TYPEDECL, t->line); nd->name = name; nd->n = n;
    nd->names = (Str **)amalloc(p->vm, sizeof(Str *) * (size_t)(n + 1)); memcpy(nd->names, fields, sizeof(Str *) * (size_t)n);
    nd->list = (Node **)amalloc(p->vm, sizeof(Node *) * (size_t)(n + 1)); memcpy(nd->list, defs, sizeof(Node *) * (size_t)n);
    return nd;
}


/* ---------------------------------------------------------------- пользовательские операторы */
static int copPrec(const Tok *t) {   /* приоритет по первому символу, как в Scala */
    switch (t->str->s[0]) {
        case '*': case '/': case '%': return 10;
        case '+': case '-': return 9;
        case '<': case '>': return 8;
        case '&': return 7;
        case '^': return 6;
        case '|': return 5;
        case '=': case '!': return 4;
        default: return 12;   /* @ ~ ? $ . : */
    }
}
static Str *copName(Parser *p, const Tok *t, int prefix) {
    char b[40]; snprintf(b, sizeof b, "%s%s", prefix == 1 ? "prefix " : prefix == 2 ? "postfix " : "", t->str->s); return pi(p, b);
}
static Node *mkOpCall(Parser *p, Str *name, int line, Node *a, Node *b) {
    Node *id = mknode(p, N_IDENT, line); id->name = name;
    Node *c = mknode(p, N_CALL, line); c->a = id; c->n = b ? 2 : 1;
    c->list = (Node **)amalloc(p->vm, sizeof(Node *) * 2); c->list[0] = a; if (b) c->list[1] = b; return c;
}
/* объявление оператора: `a <+> b = …` (1), `~ a = …` (2); 0 - не объявление */
static int headParamEnd(Parser *p, int k) {   /* индекс токена после одного параметра, начиная с k; -1 если не параметр */
    Tok *t = peek(p, k);
    if (t->t == TK_ID || t->t == TK_INT || t->t == TK_FLT || t->t == TK_STR || kw_is(t, "true") || kw_is(t, "false") || kw_is(t, "none")) return k + 1;
    if (op_is(t, "[") || op_is(t, "{")) { int c = findClose(p, p->pos + k); return c < 0 ? -1 : c - p->pos + 1; }
    return -1;
}
static int opDeclMode(Parser *p) {
    Tok *t = peek(p, 0);
    if (t->t == TK_COP && !t->i) { int e = headParamEnd(p, 1); return e > 0 && isOp(p, "=", e) ? 2 : 0; }
    int e = headParamEnd(p, 0); if (e < 0) return 0;
    Tok *o = peek(p, e); if (o->t != TK_COP || o->i) return 0;
    if (isOp(p, "=", e + 1) || isOp(p, "{", e + 1)) return 3;   /* постфиксный: a ! = … */
    int e2 = headParamEnd(p, e + 1); if (e2 < 0) return 0;
    return (isOp(p, "=", e2) || isOp(p, "{", e2)) ? 1 : 0;
}
/* `f @ a`: если f - функция, а у оператора @ есть префиксная форма, это f(@a), а не a @ b (для переменных - по-прежнему два операнда) */
static Var *env_find_o(Env *e, Str *name, int *crossed, int own);
static int opDeclMode(Parser *p);
static int lineStart(Parser *p, int i) { return i == 0 || p->t[i - 1].t == TK_NL; }
static int prefixDeclared(Parser *p, Str *sym) {
    int sv = p->pos, r = 0;
    for (int i = 0; i < p->n && !r; i++)
        if (lineStart(p, i) && p->t[i].t == TK_COP && !p->t[i].i && p->t[i].str == sym) { p->pos = i; r = opDeclMode(p) == 2; }
    p->pos = sv; return r;
}
/* объявлен ли в файле свой двуместный `a @ b = ...` */
static int binDeclared(Parser *p, const char *sym) {
    int sv = p->pos, r = 0;
    for (int i = 0; i < p->n && !r; i++) {
        if (!lineStart(p, i)) continue;
        p->pos = i;
        if (opDeclMode(p) != 1) continue;
        Tok *o = peek(p, headParamEnd(p, 0));
        r = !strcmp(o->str->s, sym);
    }
    p->pos = sv; return r;
}
static int isFnName(Parser *p, Str *name) {
    if (!strcmp(name->s, "put") || !strcmp(name->s, "putln")) return 1;
    int sv = p->pos, fn = 0, var = 0;
    for (int i = 0; i < p->n && !fn; i++) {
        if (!lineStart(p, i) || p->t[i].t != TK_ID || p->t[i].str != name) continue;
        p->pos = i;
        if (!opDeclMode(p) && headMode(p)) fn = 1;
        else if (i + 1 < p->n && (op_is(&p->t[i + 1], "=") || op_is(&p->t[i + 1], ":="))) {
            int arrow = 0; for (int k = i + 2; k < p->n && p->t[k].t != TK_NL && p->t[k].t != TK_EOF; k++) if (op_is(&p->t[k], "->")) arrow = 1;
            if (arrow) fn = 1; else var = 1;
        }
    }
    p->pos = sv;
    if (fn || var) return fn;
    Var *v = env_find_o(p->vm->globals, name, NULL, 0);
    return v && (v->v.t == T_FN || v->v.t == T_NAT);
}
static int fnPrefixAt(Parser *p, int k) {
    Tok *nm = peek(p, k - 1), *c = peek(p, k), *x = peek(p, k + 1);
    if (nm->t != TK_ID || c->t != TK_COP || c->i || !c->sp || x->t == TK_NL || x->t == TK_EOF) return 0;
    if (x->t == TK_OP && (op_is(x, ")") || op_is(x, "]") || op_is(x, "}") || op_is(x, ","))) return 0;
    return prefixDeclared(p, c->str) && isFnName(p, nm->str);
}
/* ---------------------------------------------------------------- вызов без скобок: `putln a, b`, цепочка `putln max a, b` = putln(max(a, b)) */
static int parenArg(Parser *p, int k) {
    int open = p->pos + k;
    int c = findClose(p, open); if (c < 0 || c + 1 >= p->n) return 0;
    int depth = 0;
    for (int i = open + 1; i < c; i++) { Tok *y = &p->t[i]; if (y->t != TK_OP) continue; if (is_open(y)) depth++; else if (is_close(y)) depth--; else if (!depth && !strcmp(y->o, ",")) return 0; }
    Tok *a = &p->t[c + 1];
    if (a->t == TK_KW) return kw_is(a, "and") || kw_is(a, "or") || kw_is(a, "in");
    if (a->t == TK_ID) return id_is(a, "has");
    if (a->t != TK_OP) return 0;
    static const char *const cont[] = { ".", "?.", "+", "-", "*", "/", "%", "**", "==", "!=", "<", ">", "<=", ">=", "??", "&", "|", "^", "<<", ">>", NULL };
    for (int i = 0; cont[i]; i++) if (!strcmp(a->o, cont[i])) return 1;
    return op_is(a, "[") && !a->sp;
}
static int cmdOperandStart(Parser *p, int k) {
    Tok *x = peek(p, k);
    if (x->t == TK_COP) return k >= 1 && fnPrefixAt(p, k);
    if (x->t == TK_INT || x->t == TK_FLT || x->t == TK_STR || x->t == TK_ISTR) return 1;
    if (x->t == TK_ID) return !id_is(x, "has");
    if (x->t == TK_KW) return kw_is(x, "true") || kw_is(x, "false") || kw_is(x, "none") || kw_is(x, "not") || kw_is(x, "await");
    if (x->t == TK_OP) return op_is(x, "#") || (op_is(x, "[") && x->sp) || (op_is(x, "(") && x->sp && parenArg(p, k));
    return 0;
}
static int cmdAhead(Parser *p);
static Node *parseCommand(Parser *p);
static int isHoleName(Str *s);
static Node *parseArg(Parser *p, Tok *t);
static int cmdAhead(Parser *p) {
    Tok *t = peek(p, 0);
    if (t->t != TK_ID || (id_is(t, "type") && (op_is(peek(p, 1), "[") || (peek(p, 1)->t == TK_ID && op_is(peek(p, 2), "{")))) || id_is(t, "test") || isHoleName(t->str)) return 0;
    if (!cmdOperandStart(p, 1)) return 0;
    int bind = (id_is(t, "put") || id_is(t, "putln")) && peek(p, 1)->t == TK_ID && op_is(peek(p, 2), "=");   /* putln n=…: аргумент с присваиванием */
    int depth = 0;
    for (int k = 0; ; k++) {
        Tok *x = peek(p, k);
        if (x->t == TK_NL || x->t == TK_EOF) break;
        if (x->t == TK_OP) {
            if (is_open(x)) depth++; else if (is_close(x)) { if (depth == 0) break; depth--; }
            else if (depth == 0 && ((is_assign_op(x) && !(bind && !strcmp(x->o, "="))) || !strcmp(x->o, "->") || !strcmp(x->o, "::") || !strcmp(x->o, ":"))) return 0;
        } else if (x->t == TK_COP && x->i && depth == 0) return 0;
        else if (depth == 0 && x->t == TK_KW && (kw_is(x, "is") || kw_is(x, "match") || kw_is(x, "when") || kw_is(x, "as"))) return 0;
        else if (depth == 0 && x->t == TK_KW && kw_is(x, "else")) break;
    }
    return 1;
}
static Node *parseCommand(Parser *p) {
    int line = peek(p, 0)->line;
    Tok *w[64]; int nw = 0;
    for (;;) {
        w[nw++] = next(p);
        Tok *nx = peek(p, 0);
        if (nw < 64 && nx->t == TK_ID && !id_is(nx, "has") && !isHoleName(nx->str) && cmdOperandStart(p, 1)) continue;
        break;
    }
    Node **args = (Node **)amalloc(p->vm, sizeof(Node *) * 8); int na = 0;
    for (;;) {
        if (na >= 8) synerr(p->vm, line, "too many arguments in a call without parentheses (use parentheses)");
        args[na++] = parseArg(p, peek(p, 0));
        if (isOp(p, ",", 0)) { next(p); skipNl(p); continue; }
        break;
    }
    Node *cur = NULL;
    for (int i = nw - 1; i >= 0; i--) {
        Node *id = mknode(p, N_IDENT, w[i]->line); id->name = w[i]->str;
        Node *c = mknode(p, N_CALL, w[i]->line); c->a = id;
        if (!cur) { c->n = na; c->list = args; }
        else { c->n = 1; c->list = (Node **)amalloc(p->vm, sizeof(Node *)); c->list[0] = cur; }
        cur = c;
    }
    return cur;
}
static Node *parseStatement(Parser *p) {
    Tok *t = peek(p, 0);
    if (t->t == TK_ID && id_is(t, "type") && peek(p, 1)->t == TK_ID && isOp(p, "{", 2)) return parseTypeDecl(p);
    if (kw_is(t, "is")) return parseIsExpr(p, 1);
    { int om = opDeclMode(p);
      if (om) {
          Pat *ps[2]; int np = 0; Str *nm; int line = t->line;
          if (om == 3) { ps[np++] = headParam(p, 0); Tok *o = next(p); nm = copName(p, o, 2); }
          else if (om == 2) { Tok *o = next(p); nm = copName(p, o, 1); ps[np++] = headParam(p, 0); }
          else { ps[np++] = headParam(p, 0); Tok *o = next(p); nm = copName(p, o, 0); ps[np++] = headParam(p, 0); }
          return headTail(p, nm, line, ps, np, 0);
      } }
    { int hm = headMode(p); if (hm) return parseHead(p, hm); }
    if (kw_is(t, "return")) {
        next(p); Tok *e = peek(p, 0);
        Node *n = mknode(p, N_RETURN, t->line); n->flag = p->arm > 0;
        if (e->t == TK_NL || e->t == TK_EOF || isOp(p, "}", 0)) return n;
        n->a = parseExpr(p); return n;
    }
    if (t->t == TK_OP && (!strcmp(t->o, "{") || !strcmp(t->o, "["))) {
        int c = findClose(p, p->pos);
        if (c >= 0 && c + 1 < p->n && p->t[c + 1].t == TK_OP && (!strcmp(p->t[c + 1].o, "=") || !strcmp(p->t[c + 1].o, ":="))) {
            Pat *pat = parsePat(p, 0);
            Tok *op = next(p);
            Node *n = mknode(p, N_DESTR, t->line); n->pat = pat; n->flag = !strcmp(op->o, ":=");
            n->a = parseExpr(p);
            return n;
        }
    }
    if (cmdAhead(p)) return parseCommand(p);
    Node *e = parseExpr(p);
    if (e->type == N_CALL && e->flag == 2 && e->a->type == N_MEMBER && isOp(p, ",", 0)) {   /* xs.ins 0, 5 */
        NV args = { 0 }; nv_push(p->vm, &args, e->list[0]);
        while (isOp(p, ",", 0)) { next(p); skipNl(p); nv_push(p->vm, &args, parseExpr(p)); }
        e->list = args.v; e->n = args.n;
    }
    return e;
}

/* ---------------------------------------------------------------- выражения */
/* имя(параметры) = тело — именованная функция в позиции выражения: определяет имя и возвращает функцию */
static int fnExprAhead(Parser *p) {
    Tok *t = peek(p, 0);
    if (t->t != TK_ID || !op_is(peek(p, 1), "(")) return 0;
    int c = findClose(p, p->pos + 1);
    if (c < 0) return 0;
    int k = c + 1;
    return k < p->n && op_is(&p->t[k], "=");
}
static Node *parseFnExpr(Parser *p) {
    Tok *nm = next(p); next(p);
    Clause *c = (Clause *)amalloc(p->vm, sizeof(Clause));
    c->params = parseParamList(p, ")", &c->np);
    expectOp(p, "="); skipNl(p);
    int tryb = p->ntry;
    if (isOp(p, "{", 0)) { c->body = parseBlock(p, &c->nbody); c->isBlock = 1; }
    else { int sv = p->noArrow; p->noArrow = 0; c->expr = cmdAhead(p) ? parseCommand(p) : parseExpr(p); p->noArrow = sv; }
    wrapTry(p, c, tryb);
    Node *lam = mknode(p, N_LAMBDA, nm->line); lam->cl = c; lam->ncl = 1;
    Node *id = mknode(p, N_IDENT, nm->line); id->name = nm->str;
    Node *as = mknode(p, N_ASSIGN, nm->line); as->a = id; as->b = lam; as->op = 0;
    return as;
}
static Node *parseExpr(Parser *p) {
    int line = peek(p, 0)->line;
    if (fnExprAhead(p)) return parseFnExpr(p);
    Node *left = parseUnary(p);
    int ak = nlCount(p); Tok *at = peek(p, ak);
    if (((at->t == TK_OP && is_assign_op(at)) || (at->t == TK_COP && at->i)) && (left->type == N_IDENT || left->type == N_MEMBER || left->type == N_INDEX)) {
        p->pos += ak; Tok *op = next(p); skipNl(p);
        Node *value;
        if (left->type == N_IDENT && (!strcmp(op->o, "=") || !strcmp(op->o, ":="))) {
            Slot col; pushSlot(p, &col, 'd');
            value = cmdAhead(p) ? parseCommand(p) : parseExpr(p);   /* y = f x */
            popSlot(p);
            Slot *up = p->nslots ? p->slots[p->nslots - 1] : NULL;
            if (col.n && up && value->type == N_IDENT && value->name->s[0] == '_' && value->name->len > 1 && isdigit((unsigned char)value->name->s[1])) {
                for (int i = 0; i < col.n; i++) slotAdd(up, col.nm[i]); /* k = _ : называет параметр охватывающей функции */
            } else if (col.n) value = mkLambdaFromSlot(p, &col, value, NULL, 0, 0, value->line);
        } else if (!strcmp(op->o, "~=")) {
            Slot col; pushSlot(p, &col, 'd');
            value = parseExpr(p);
            popSlot(p);
            if (col.n) value = mkLambdaFromSlot(p, &col, value, NULL, 0, 0, value->line);
            if (hasCall(left)) synerr(p->vm, line, "the target of ~= must not contain calls (it is evaluated twice)");
            Node *c = mknode(p, N_CALL, line); c->a = value; c->n = 1;
            c->list = (Node **)amalloc(p->vm, sizeof(Node *)); c->list[0] = left;
            Node *n = mknode(p, N_ASSIGN, line); n->a = left; n->b = c; n->op = 1; return n;
        } else value = parseExpr(p);
        Node *n = mknode(p, N_ASSIGN, line);
        n->a = left; n->b = value;
        if (op == at && at->t == TK_COP && !strcmp(copName(p, at, 0)->s, "++") && !binDeclared(p, "++")) {   /* xs ++= ys дописывает на месте */
            Node *m = mknode(p, N_MEMBER, line); m->a = left; m->name = intern(p->vm, "_ext", 4);
            Node *c = mknode(p, N_CALL, line); c->a = m; c->n = 1;
            c->list = (Node **)amalloc(p->vm, sizeof(Node *)); c->list[0] = value; return c;
        }
        if (op == at && at->t == TK_COP) { n->op = 1; n->b = mkOpCall(p, copName(p, at, 0), line, left, value); return n; }
        n->op = !strcmp(op->o, "=") ? 0 : !strcmp(op->o, ":=") ? 1 : !strcmp(op->o, "+=") ? 2 : !strcmp(op->o, "-=") ? 3 : !strcmp(op->o, "*=") ? 4 : 5;
        return n;
    }
    left = parseBinaryFrom(p, left, 0);
    for (;;) {
        int k = nlCount(p); Tok *t = peek(p, k);
        if (kw_is(t, "match")) { p->pos += k; left = parseMatch(p, left); } else break;
    }
    if (isKw(p, "when", 0)) {
        Tok *w = next(p); skipNl(p);
        int sv = p->noArrow; p->noArrow = 0;
        Node *cond = parseBinary(p, 0);
        p->noArrow = sv;
        Node *n = mknode(p, N_WHEN, w->line); n->a = left; n->b = cond; return n;
    }
    return left;
}
static int hasCall(Node *n) {   /* в цели ~= нет вызовов: она вычисляется дважды */
    if (!n) return 0;
    if (n->type == N_CALL) return 1;
    if (n->type == N_MEMBER || n->type == N_INDEX) return hasCall(n->a) || (n->type == N_INDEX && hasCall(n->b));
    return 0;
}
static Node *parseBinary(Parser *p, int min) { return parseBinaryFrom(p, parseUnary(p), min); }
static Node *parseBinaryFrom(Parser *p, Node *left, int min) {
    for (;;) {
        int k = nlCount(p); Tok *t = peek(p, k);
        const char *os = NULL;
        if (t->t == TK_COP && !t->i && k == 0) {   /* постфиксный оператор: после него конец выражения; привязывается к ближайшему операнду */
            Tok *nx = peek(p, 1);
            if (nx->t == TK_NL || nx->t == TK_EOF || (nx->t == TK_OP && (!strcmp(nx->o, ")") || !strcmp(nx->o, "]") || !strcmp(nx->o, "}") || !strcmp(nx->o, ",") || !strcmp(nx->o, "->") || !strcmp(nx->o, "{") || (strcmp(nx->o, "-") && binPrec(nx->o) >= 0))) || (nx->t == TK_KW && (kw_is(nx, "and") || kw_is(nx, "or") || kw_is(nx, "in")))) {
                next(p); left = mkOpCall(p, copName(p, t, 2), t->line, left, NULL); continue;
            }
        }
        if (t->t == TK_COP && !t->i) {
            int pr = copPrec(t); if (k > 0 || pr < min) break;
            p->pos += k; next(p); skipNl(p);
            Node *right = parseBinary(p, pr + 1);
            left = mkOpCall(p, copName(p, t, 0), t->line, left, right); continue;
        }
        if (t->t == TK_OP && binPrec(t->o) >= 0) os = t->o;
        else if (t->t == TK_KW && (kw_is(t, "and") || kw_is(t, "or") || kw_is(t, "in") || kw_is(t, "is"))) os = t->str->s;
        else if (t->t == TK_ID && id_is(t, "has")) os = "has";   /* xs has x: после операнда */
        if (!os) break;
        if (!strcmp(os, "in")) pfail(p, t, "there is no `in`: write `xs has x` (the collection comes first; the opposite is `not xs has x`)");
        int op = opCode(os);
        if (op < 0) break;
        if (k > 0 && (op == OP_SUB || op == OP_IS)) break;
        int pr = binPrec(os);
        if (pr < min) break;
        p->pos += k; next(p); skipNl(p);
        Node *right = op == OP_POW ? parseBinary(p, pr) : parseBinary(p, pr + 1);
        if (isCmp(op) && left->type == N_BIN && isCmp(left->op) && !left->flag) {
            Node *c = mknode(p, N_CHAIN, t->line);
            c->n = 3; c->list = (Node **)amalloc(p->vm, sizeof(Node *) * 3);
            c->list[0] = left->a; c->list[1] = left->b; c->list[2] = right;
            c->ops = (int *)amalloc(p->vm, sizeof(int) * 2); c->ops[0] = left->op; c->ops[1] = op;
            left = c;
        } else if (isCmp(op) && left->type == N_CHAIN && !left->flag) {
            Node **nl = (Node **)amalloc(p->vm, sizeof(Node *) * (size_t)(left->n + 1));
            int *no = (int *)amalloc(p->vm, sizeof(int) * (size_t)left->n);
            memcpy(nl, left->list, sizeof(Node *) * (size_t)left->n); memcpy(no, left->ops, sizeof(int) * (size_t)(left->n - 1));
            nl[left->n] = right; no[left->n - 1] = op;
            left->list = nl; left->ops = no; left->n++;
        } else {
            Node *b = mknode(p, N_BIN, t->line); b->col = t->col; b->op = op; b->a = left; b->b = right;
            if ((op == OP_ADD || op == OP_SUB) && right->type == N_INT && right->v.t == T_INT) {
                /* цепочка «x ± 1 ± 2 …» с целыми литералами: считаем одной операцией */
                Node *base = NULL; int m = 0; Node **ls = NULL; int *os2 = NULL;
                if (left->type == N_BIN && left->fold) {
                    base = left->c; m = left->n;
                    ls = (Node **)amalloc(p->vm, sizeof(Node *) * (size_t)(m + 1)); os2 = (int *)amalloc(p->vm, sizeof(int) * (size_t)(m + 1));
                    memcpy(ls, left->list, sizeof(Node *) * (size_t)m); memcpy(os2, left->ops, sizeof(int) * (size_t)m);
                } else if (left->type == N_BIN && !left->fold && (left->op == OP_ADD || left->op == OP_SUB) && left->b->type == N_INT && left->b->v.t == T_INT) {
                    base = left->a;
                    ls = (Node **)amalloc(p->vm, sizeof(Node *) * 2); os2 = (int *)amalloc(p->vm, sizeof(int) * 2);
                    ls[0] = left->b; os2[0] = left->op; m = 1;
                }
                if (base) {
                    ls[m] = right; os2[m] = op; m++;
                    int64_t tot = 0; int ok = 1;
                    for (int i = 0; i < m && ok; i++) {
                        int64_t v = ls[i]->v.u.i;
                        if (os2[i] == OP_ADD ? __builtin_add_overflow(tot, v, &tot) : __builtin_sub_overflow(tot, v, &tot)) ok = 0;
                    }
                    if (ok) { b->fold = 1; b->c = base; b->list = ls; b->ops = os2; b->n = m; b->v = V_int(tot); }
                }
            }
            left = b;
        }
    }
    return left;
}
static Node *parseUnary(Parser *p) {
    Tok *t = peek(p, 0);
    if (kw_is(t, "is")) return parseIsExpr(p, 0);
    if (kw_is(t, "await")) {
        next(p); Node *n = mknode(p, N_AWAIT, t->line); if (!p->tight && cmdAhead(p)) { n->a = parseCommand(p); return n; }   /* await f a, b — как обычный вызов без скобок */
        int st = p->tight; p->tight = 1; n->a = parseUnary(p); p->tight = st; return n;
    }
    if (op_is(t, "-")) { next(p); skipNl(p); Node *n = mknode(p, N_UN, t->line); n->col = t->col; n->op = OP_NEG; n->a = parseBinary(p, 11); return n; }
    if (t->t == TK_COP && !t->i) { next(p); skipNl(p); Node *a = parseBinary(p, 11); return mkOpCall(p, copName(p, t, 1), t->line, a, NULL); }
    if (op_is(t, "#")) { next(p); skipNl(p); Node *a = parsePostfix(p, parsePrimary(p)); return mkOpCall(p, intern(p->vm, "#", 1), t->line, a, NULL); }   /* #x — длина всей цепочки справа */
    if (kw_is(t, "not")) { next(p); skipNl(p); Node *n = mknode(p, N_UN, t->line); n->col = t->col; n->op = OP_NOT; n->a = parseBinary(p, 4); return n; }
    return parsePostfix(p, parsePrimary(p));
}

static int namesAhead(Parser *p, int k) {
    int i = k;
    for (;;) {
        if (peek(p, i)->t != TK_ID) return -1;
        i++;
        if (isOp(p, ",", i)) { i++; continue; }
        break;
    }
    return isOp(p, "{", i) ? i : -1;
}
static Node *parseBraceLambda(Parser *p);

/* «значение аргумент» без скобок: на той же строке через пробел начинается следующий операнд */
/* аргумент обычного вызова (со скобками или без): _ внутри него делает функцию из этого аргумента */
static Node *parseArg(Parser *p, Tok *t) {
    for (int i = 0; i < p->nslots; i++) if (p->slots[i]->kind == 'm' || p->slots[i]->kind == 'd') return parseExpr(p);
    Slot col; pushSlot(p, &col, 'p');
    Node *x = parseExpr(p); popSlot(p);
    if (col.n) {
        if (x->type == N_IDENT && x->name->s[0] == '_' && x->name->len > 1 && isdigit((unsigned char)x->name->s[1])) {
            Slot *up = p->nslots ? p->slots[p->nslots - 1] : NULL;
            if (!up) pfail(p, t, x->name == pi(p, "_1") ? "_ is only valid inside a call argument, a :: body or the right side of x = ..." : "%s has no enclosing function", x->name->s);
            for (int i = 0; i < col.n; i++) slotAdd(up, col.nm[i]);
        } else x = mkLambdaFromSlot(p, &col, x, NULL, 0, 0, x->line);
    }
    return x;
}
static int bareArgAhead(Parser *p) {
    Tok *x = peek(p, 0);
    if (!x->sp) return 0;
    if (x->t == TK_OP) return op_is(x, "#");
    if (x->t == TK_KW && kw_is(x, "not")) return 0;
    return cmdOperandStart(p, 0);
}
static Node *bareCall(Parser *p, Node *f, int line) {
    Node *c = mknode(p, N_CALL, line); c->col = f->col; c->a = f; c->n = 1;
    c->list = (Node **)amalloc(p->vm, sizeof(Node *));
    if (f->type != N_MEMBER) { c->list[0] = parseExpr(p); return c; }   /* _1 _2: дырки аргумента — параметры внешней функции */
    Slot col; pushSlot(p, &col, 'm'); Node *x = parseExpr(p); popSlot(p);
    c->list[0] = col.n ? mkLambdaFromSlot(p, &col, x, NULL, 0, 0, x->line) : x; return c;
}
static Node *parsePostfix(Parser *p, Node *e) {
    for (;;) {
        Tok *t = peek(p, 0);
        if (p->tight && e->type == N_IDENT && !isHoleName(e->name) && bareArgAhead(p)) {   /* is f x == 1  →  f(x) == 1 */
            Node *c = mknode(p, N_CALL, e->line); c->col = e->col; c->a = e; c->n = 1; c->flag = 2;
            c->list = (Node **)amalloc(p->vm, sizeof(Node *)); c->list[0] = parseBinary(p, 5); e = c; continue;
        }
        if (t->t == TK_OP) {
            if (!strcmp(t->o, "(")) {
                next(p);
                int sv = p->noArrow; p->noArrow = 0;
                NV args = { 0 }; skipNl(p);
                int isMethod = e->type == N_MEMBER;
                Str *anm[64]; int anyNamed = 0;
                while (!isOp(p, ")", 0)) {
                    Node *x; Str *an = NULL;
                    if (peek(p, 0)->t == TK_ID && op_is(peek(p, 1), ":") && !(op_is(peek(p, 2), "(") && !peek(p, 2)->sp)) { an = next(p)->str; next(p); skipNl(p); anyNamed = 1; }
                    else if (isOp(p, "...", 0)) { next(p); an = pi(p, "..."); anyNamed = 1; }
                    if (isMethod) {
                        Slot col; pushSlot(p, &col, 'm');
                        x = parseExpr(p); popSlot(p);
                        if (col.n) x = mkLambdaFromSlot(p, &col, x, NULL, 0, 0, x->line);
                    } else {
                        x = parseArg(p, t);
                    }
                    if (args.n < 64) anm[args.n] = an; else if (anyNamed) pfail(p, NULL, "too many arguments in a call with named arguments");
                    nv_push(p->vm, &args, x);
                    skipNl(p);
                    if (isOp(p, ",", 0)) { next(p); skipNl(p); }
                    else if (!isOp(p, ")", 0)) pfail(p, NULL, "expected \",\" or \")\", got %s", desc(p, peek(p, 0)));
                }
                p->noArrow = sv;
                expectOp(p, ")");
                Node *c = mknode(p, anyNamed ? N_NCALL : N_CALL, t->line); c->col = (e->col >= 0 && e->line == t->line) ? e->col : t->col; c->a = e; c->list = args.v; c->n = args.n;
                if (anyNamed) { c->names = (Str **)amalloc(p->vm, sizeof(Str *) * (size_t)(args.n + 1)); memcpy(c->names, anm, sizeof(Str *) * (size_t)args.n); }
                if (!anyNamed && e->type == N_IDENT && (args.n == 1 || args.n == 2) && !strcmp(e->name->s, "crange")) c = crangeSugar(p, c);
                e = c; continue;
            }
            if (!strcmp(t->o, ":") && t->adj) {
                next(p); next(p);
                int sv = p->noArrow; p->noArrow = 0;
                NV args = { 0 }; skipNl(p);
                while (!isOp(p, ")", 0)) {
                    nv_push(p->vm, &args, parseExpr(p)); skipNl(p);
                    if (isOp(p, ",", 0)) { next(p); skipNl(p); }
                    else if (!isOp(p, ")", 0)) pfail(p, NULL, "expected \",\" or \")\", got %s", desc(p, peek(p, 0)));
                }
                p->noArrow = sv;
                expectOp(p, ")");
                Node *b = mknode(p, N_BIND, t->line); b->a = e; b->list = args.v; b->n = args.n; e = b; continue;
            }
            if (!strcmp(t->o, "[")) {
                next(p);
                int sv = p->noArrow; p->noArrow = 0;
                skipNl(p);
                Node *a = NULL, *b = NULL, *stp = NULL; int slice = 0;
                if (!isOp(p, "..", 0) && !isOp(p, "...", 0)) a = parseExpr(p);
                if (isOp(p, "...", 0)) { next(p); slice = 1; stp = parseExpr(p); }   /* xs[a...шаг]: от a до конца с шагом (конец опущен) */
                else if (isOp(p, "..", 0)) {
                    next(p); slice = 1;
                    if (!isOp(p, "]", 0) && peek(p, 0)->t != TK_NL) b = parseExpr(p);
                    if (isOp(p, "..", 0)) { next(p); stp = parseExpr(p); }   /* xs[a..b..шаг] */
                }
                skipNl(p);
                p->noArrow = sv;
                expectOp(p, "]");
                Node *n = mknode(p, slice ? N_SLICE : N_INDEX, t->line); n->col = t->col; n->a = e; n->b = a; n->c = b;
                if (stp) { n->list = (Node **)amalloc(p->vm, sizeof(Node *)); n->list[0] = stp; n->n = 1; }
                e = n; continue;
            }
            if (t->o[0] == '?' && t->o[1] == 0) {   /* x? — если значение-ошибка, функция возвращает эту ошибку; иначе значение */
                next(p); p->ntry++; Node *n = mknode(p, N_TRY, t->line); n->col = t->col; n->a = e; e = n; continue;
            }
            if (!strcmp(t->o, ".") || !strcmp(t->o, "?.")) {
                next(p); skipNl(p); Str *nm = (peek(p, 0)->t == TK_KW && kw_is(peek(p, 0), "or")) ? next(p)->str : expectId(p);
                Node *n = mknode(p, N_MEMBER, t->line); n->col = t->col; n->a = e; n->name = nm; n->flag = t->o[0] == '?'; e = n;
                if (bareArgAhead(p)) { e = bareCall(p, n, t->line); e->flag = 2; }
                continue;
            }
            if (!strcmp(t->o, "::")) {
                next(p); skipNl(p);
                int par = 0, pairs = 0; Node *fn;
                p->arm++;   /* return в теле :: выходит из функции, как и из ветки is */
                if (peek(p, 0)->t == TK_ID && id_is(peek(p, 0), "par")) {
                    int k = 1; while (peek(p, k)->t == TK_NL) k++;
                    if (isOp(p, "{", k)) { p->pos += k; par = 1; }
                    else if (namesAhead(p, 1) >= 0) { next(p); par = 1; }
                }
                if (namesAhead(p, 0) >= 0) {
                    Str *names[2]; int nn = 0;
                    while (!isOp(p, "{", 0)) { Str *s = next(p)->str; if (nn < 2) names[nn] = s; nn++; if (isOp(p, ",", 0)) next(p); }
                    if (nn > 2) pfail(p, t, "at most two names allowed after ::");
                    next(p); skipNl(p);
                    int sv = p->noArrow; p->noArrow = 0;
                    int bn; Node **body = parseStatements(p, 1, &bn); expectOp(p, "}");
                    p->noArrow = sv;
                    Clause *c = (Clause *)amalloc(p->vm, sizeof(Clause));
                    c->params = (Pat **)amalloc(p->vm, sizeof(Pat *) * 3); c->np = nn;
                    for (int i = 0; i < nn; i++) c->params[i] = mkIdPat(p, names[i], t->line);
                    c->body = body; c->nbody = bn; c->isBlock = 1;
                    fn = mknode(p, N_LAMBDA, t->line); fn->cl = c; fn->ncl = 1;
                    pairs = nn == 2;
                } else if (isOp(p, "{", 0)) {
                    next(p); skipNl(p);
                    int sv = p->noArrow; p->noArrow = 0;
                    fn = parseBraceLambda(p);
                    p->noArrow = sv;
                } else if (isKw(p, "return", 0)) {   /* xs:: return _ */
                    Slot col; pushSlot(p, &col, 'm');
                    Node **body = (Node **)amalloc(p->vm, sizeof(Node *)); body[0] = parseStatement(p); popSlot(p);
                    fn = mkLambdaFromSlot(p, &col, NULL, body, 1, 1, t->line);
                } else {
                    int save = p->pos; Slot ptmp; pushSlot(p, &ptmp, 'm'); Node *probe = parsePostfix(p, parsePrimary(p)); popSlot(p); Tok *at = peek(p, 0);   /* пробный разбор: дырки `_` в цели (p[_] := …) не должны быть ошибкой */
                    if (((at->t == TK_OP && is_assign_op(at)) || (at->t == TK_COP && at->i)) && (probe->type == N_IDENT || probe->type == N_MEMBER || probe->type == N_INDEX)) {
                        /* xs:: total += _ — тело-присваивание в одну строку */
                        p->pos = save;
                        Slot col; pushSlot(p, &col, 'm');
                        Node *ex = parseExpr(p); popSlot(p);
                        Node **body = (Node **)amalloc(p->vm, sizeof(Node *)); body[0] = ex;
                        fn = mkLambdaFromSlot(p, &col, NULL, body, 1, 1, t->line);
                    } else fn = probe;
                }
                if (fn->type == N_LAMBDA && fn->ncl == 1 && fn->cl[0].np == 0) {   /* тело без _ и без имени: скрытый параметр, чтобы цикл шёл теми же быстрыми путями (в том числе JIT) */
                    Clause *c = &fn->cl[0];
                    c->params = (Pat **)amalloc(p->vm, sizeof(Pat *)); c->params[0] = mkIdPat(p, intern(p->vm, "$it", 3), t->line); c->np = 1;
                }
                p->arm--;
                Node *f = mknode(p, N_FOREACH, t->line); f->a = e; f->b = fn; f->flag = par; f->op = pairs; e = f; continue;
            }
        } else if (t->t == TK_NL) {
            int k = nlCount(p); Tok *c = peek(p, k);
            if (isOp(p, ".", k) || isOp(p, "::", k) || (kw_is(c, "as") && isOp(p, "{", k + 1))) { p->pos += k; continue; }
        } else if (kw_is(t, "as") && isOp(p, "{", 1)) {
            next(p); next(p); skipNl(p);
            Str *fields[64]; int nf = 0;
            while (!isOp(p, "}", 0)) {
                Str *s = expectId(p); skipNl(p);
                if (nf < 64) fields[nf++] = s;
                if (isOp(p, ",", 0)) { next(p); skipNl(p); }
            }
            expectOp(p, "}");
            Node *n = mknode(p, N_AS, t->line); n->a = e; n->n = nf;
            n->names = (Str **)amalloc(p->vm, sizeof(Str *) * (size_t)(nf + 1)); memcpy(n->names, fields, sizeof(Str *) * (size_t)nf);
            e = n; continue;
        }
        break;
    }
    return e;
}

static Node *parseBraceLambda(Parser *p) {
    int line = peek(p, 0)->line;
    /* hasLambdaHead */
    int head = 0; Tok *t = peek(p, 0);
    if (t->t == TK_ID) { int k = 1; while (peek(p, k)->t == TK_NL) k++; head = isOp(p, "->", k); }
    else if (t->t == TK_OP && (!strcmp(t->o, "(") || !strcmp(t->o, "{") || !strcmp(t->o, "["))) head = arrowAfterGroup(p);
    Clause *c = (Clause *)amalloc(p->vm, sizeof(Clause));
    if (!head) { /* ::{ ... _ ... }: параметры берутся из «дырок» */
        Slot col; pushSlot(p, &col, 'm');
        int bn; Node **body = parseStatements(p, 1, &bn);
        popSlot(p); expectOp(p, "}");
        return mkLambdaFromSlot(p, &col, NULL, body, bn, 1, line);
    }
    /* заголовок лямбды */
    if (t->t == TK_ID) { next(p); c->params = (Pat **)amalloc(p->vm, sizeof(Pat *) * 2); c->params[0] = mkIdPat(p, t->str, t->line); c->np = 1; }
    else if (!strcmp(t->o, "(")) { next(p); c->params = parseParamList(p, ")", &c->np); }
    else { c->params = (Pat **)amalloc(p->vm, sizeof(Pat *) * 2); c->params[0] = parsePat(p, 0); c->np = 1; }
    skipNl(p); expectOp(p, "->"); skipNl(p);
    if (isOp(p, "{", 0)) {
        int cl = findClose(p, p->pos), k = cl + 1;
        while (k < p->n && p->t[k].t == TK_NL) k++;
        if (cl >= 0 && k < p->n && op_is(&p->t[k], "}")) {
            c->body = parseBlock(p, &c->nbody); skipNl(p); expectOp(p, "}");
            c->isBlock = 1;
            Node *n = mknode(p, N_LAMBDA, line); n->cl = c; n->ncl = 1; return n;
        }
    }
    c->body = parseStatements(p, 1, &c->nbody); expectOp(p, "}"); c->isBlock = 1;
    Node *n = mknode(p, N_LAMBDA, line); n->cl = c; n->ncl = 1; return n;
}

/* тело функции `x -> put x` без скобок: только когда два значения стоят подряд (раньше это всегда было ошибкой).
   Внутри скобок запятая принадлежит внешнему вызову, поэтому там команда берётся, лишь если запятых нет. */
static int lambdaCmdAhead(Parser *p) {
    Tok *a = peek(p, 0), *b = peek(p, 1);
    if (a->t != TK_ID || !(b->t == TK_ID || b->t == TK_INT || b->t == TK_FLT || b->t == TK_STR || b->t == TK_ISTR || kw_is(b, "true") || kw_is(b, "false") || kw_is(b, "none"))) return 0;
    if (b->t == TK_ID && id_is(b, "has")) return 0;
    if (!cmdAhead(p)) return 0;
    int depth = 0, comma = 0;
    for (int k = 0; ; k++) {
        Tok *x = peek(p, k);
        if (x->t == TK_NL || x->t == TK_EOF) return 1;
        if (x->t != TK_OP) continue;
        if (is_open(x)) depth++;
        else if (is_close(x)) { if (depth == 0) return !comma || x->o[0] == '}'; depth--; }
        else if (depth == 0 && !strcmp(x->o, ",")) comma = 1;
    }
}
static Node *parseLambdaHere(Parser *p) {
    Tok *t = peek(p, 0);
    Clause *c = (Clause *)amalloc(p->vm, sizeof(Clause));
    if (t->t == TK_ID) { next(p); c->params = (Pat **)amalloc(p->vm, sizeof(Pat *) * 2); c->params[0] = mkIdPat(p, t->str, t->line); c->np = 1; }
    else if (op_is(t, "(")) { next(p); c->params = parseParamList(p, ")", &c->np); }
    else if (op_is(t, "{") || op_is(t, "[")) { c->params = (Pat **)amalloc(p->vm, sizeof(Pat *) * 2); c->params[0] = parsePat(p, 0); c->np = 1; }
    else pfail(p, t, "expected function (x -> ...), got %s", desc(p, t));
    skipNl(p); expectOp(p, "->"); skipNl(p);
    int tryb = p->ntry;
    if (isOp(p, "{", 0)) { c->body = parseBlock(p, &c->nbody); c->isBlock = 1; }
    else { int sv = p->noArrow; p->noArrow = 0; c->expr = lambdaCmdAhead(p) ? parseCommand(p) : parseExpr(p); p->noArrow = sv; }
    wrapTry(p, c, tryb);
    Node *n = mknode(p, N_LAMBDA, t->line); n->cl = c; n->ncl = 1; return n;
}

static Node *parsePrimary(Parser *p) {
    Tok *t = peek(p, 0);
    if (t->t == TK_INT) { next(p); Node *n = mknode(p, N_INT, t->line); n->v = tok_int(p, t); return n; }
    if (t->t == TK_FLT) { next(p); Node *n = mknode(p, N_FLT, t->line); n->v = V_flt(t->f); n->name = t->str; n->flag = t->gen; return n; }
    if (t->t == TK_STR) { next(p); Node *n = mknode(p, N_STR, t->line); n->v = V_str(t->str); return n; }
    if (t->t == TK_ISTR) { next(p); return parseIStr(p, t->str, t->line); }
    if (t->t == TK_KW) {
        if (kw_is(t, "true") || kw_is(t, "false")) { next(p); Node *n = mknode(p, N_BOOL, t->line); n->v = V_bool(kw_is(t, "true")); return n; }
        if (kw_is(t, "none")) { next(p); return mknode(p, N_NONE, t->line); }
        if (kw_is(t, "return") && p->arm > 0) {
            next(p); Tok *e = peek(p, 0);
            Node *n = mknode(p, N_RETURN, t->line); n->flag = 1;
            if (e->t == TK_NL || e->t == TK_EOF || isOp(p, "}", 0) || isKw(p, "is", 0) || isKw(p, "else", 0)) return n;
            n->a = parseExpr(p); return n;
        }
        if (kw_is(t, "next") || kw_is(t, "stop")) { next(p); Node *n = mknode(p, N_CTL, t->line); n->flag = kw_is(t, "stop") ? 2 : 1; return n; }
        pfail(p, t, "unexpected token \"%s\"", t->str->s);
    }
    if (t->t == TK_ID) {
        int k = 1; while (peek(p, k)->t == TK_NL) k++;
        if (!p->noArrow && isOp(p, "->", k)) return parseLambdaHere(p);
        if (isdigit((unsigned char)t->str->s[0])) { /* дырка уровня: N_ или N_k */
            next(p);
            int L = atoi(t->str->s); const char *u = strchr(t->str->s, '_'); int k = u[1] ? atoi(u + 1) : 1;
            Slot *cnt[64]; int nc = 0;
            for (int i = 0; i < p->nslots; i++) if (p->slots[i]->kind == 'm') cnt[nc++] = p->slots[i];
            if (L < 1 || L > nc || k < 1) pfail(p, t, "%s: no enclosing function at level %d", t->str->s, L);
            Slot *tgt = cnt[L - 1], *top = p->slots[p->nslots - 1];
            char b[40];
            if (tgt != top) { if (!tgt->sid) tgt->sid = ++p->sidN; snprintf(b, sizeof b, "_%d$%d", k, tgt->sid); }
            else snprintf(b, sizeof b, "_%d", k);
            Str *nm = pi(p, b);
            slotAdd(tgt, nm);
            Node *n = mknode(p, N_IDENT, t->line); n->name = nm; return n;
        }
        if (isHoleName(t->str)) {
            next(p);
            Slot *slot = p->nslots ? p->slots[p->nslots - 1] : NULL;
            if (!slot) pfail(p, t, "%s is only valid inside a call argument, a :: body or the right side of x = ...", t->str->s);
            Str *nm = t->str->len == 1 ? pi(p, "_1") : t->str;
            slotAdd(slot, nm);
            Node *n = mknode(p, N_IDENT, t->line); n->name = nm;
            if (slot->nn < 32) slot->nodes[slot->nn++] = n;
            if (bareArgAhead(p)) return bareCall(p, n, t->line);
            return n;
        }
        next(p);
        Node *n = mknode(p, N_IDENT, t->line); n->col = t->col; n->name = t->str; return n;
    }
    if (t->t == TK_OP) {
        if (!strcmp(t->o, "(")) {
            if (arrowAfterGroup(p)) return parseLambdaHere(p);
            next(p);
            int sv = p->noArrow; p->noArrow = 0;
            skipNl(p); Node *e = parseExpr(p); skipNl(p);
            p->noArrow = sv;
            expectOp(p, ")"); e->flag = 1; /* paren */
            return e;
        }
        if (!strcmp(t->o, "[")) {
            if (arrowAfterGroup(p)) return parseLambdaHere(p);
            next(p);
            int sv = p->noArrow; p->noArrow = 0;
            NV items = { 0 }; skipNl(p);
            while (!isOp(p, "]", 0)) {
                if (isOp(p, "...", 0)) { Tok *st = next(p); Node *sp = mknode(p, N_SPREAD, st->line); sp->a = parseExpr(p); nv_push(p->vm, &items, sp); }
                else nv_push(p->vm, &items, parseExpr(p));
                int sep = 0;
                while (isOp(p, ",", 0) || peek(p, 0)->t == TK_NL) { next(p); sep = 1; }
                if (!sep && !isOp(p, "]", 0)) pfail(p, NULL, "expected \",\" or \"]\", got %s", desc(p, peek(p, 0)));
            }
            p->noArrow = sv;
            expectOp(p, "]");
            Node *n = mknode(p, N_ARR, t->line); n->list = items.v; n->n = items.n; return n;
        }
        if (!strcmp(t->o, "{")) {
            if (arrowAfterGroup(p)) return parseLambdaHere(p);
            next(p);
            int sv = p->noArrow; p->noArrow = 0;
            NV props = { 0 }; skipNl(p);
            while (!isOp(p, "}", 0)) {
                Tok *k = peek(p, 0);
                Node *pr = mknode(p, N_PROP, k->line);
                if (isOp(p, "...", 0)) {
                    next(p); pr->flag = 1; pr->a = parseExpr(p);
                } else {
                    if (k->t != TK_ID && k->t != TK_STR) pfail(p, NULL, "expected field name, got %s", desc(p, k));
                    pr->name = k->str; next(p);
                    if (k->t == TK_ID && isOp(p, "(", 0)) {
                        next(p);
                        Clause *c = (Clause *)amalloc(p->vm, sizeof(Clause));
                        c->params = parseParamList(p, ")", &c->np);
                        expectOp(p, ":"); skipNl(p);
                        int tryb = p->ntry;
                        if (isOp(p, "{", 0)) { c->body = parseBlock(p, &c->nbody); c->isBlock = 1; }
                        else { int sv2 = p->noArrow; p->noArrow = 0; c->expr = parseExpr(p); p->noArrow = sv2; }
                        wrapTry(p, c, tryb);
                        Node *lam = mknode(p, N_LAMBDA, k->line); lam->cl = c; lam->ncl = 1;
                        pr->a = lam;
                    }
                    else if (isOp(p, ":", 0)) { next(p); skipNl(p); pr->a = parseExpr(p); }
                    else if (k->t == TK_ID) { Node *id = mknode(p, N_IDENT, k->line); id->name = k->str; pr->a = id; }
                    else pfail(p, NULL, "expected \":\" after string key");
                }
                nv_push(p->vm, &props, pr);
                int sep = 0;
                while (isOp(p, ",", 0) || peek(p, 0)->t == TK_NL) { next(p); sep = 1; }
                if (!sep && !isOp(p, "}", 0)) pfail(p, NULL, "expected \",\" or \"}\", got %s", desc(p, peek(p, 0)));
            }
            p->noArrow = sv;
            expectOp(p, "}");
            Node *n = mknode(p, N_OBJ, t->line); n->list = props.v; n->n = props.n; return n;
        }
    }
    pfail(p, t, "unexpected %s", desc(p, t));
    return NULL;
}

/* ---------------------------------------------------------------- шаблоны */
static Pat *parsePat(Parser *p, int mm) {
    Tok *t = peek(p, 0);
    if (op_is(t, "{")) {
        next(p); skipNl(p);
        Str *keys[64]; Pat *vals[64]; int n = 0;
        while (!isOp(p, "}", 0)) {
            Tok *k = peek(p, 0);
            if (k->t != TK_ID && k->t != TK_STR) pfail(p, NULL, "expected field name, got %s", desc(p, k));
            if (k->t == TK_STR && (isOp(p, ".", 1) || isOp(p, "(", 1))) pfail(p, k, "computed keys in patterns are not supported");
            next(p);
            Pat *pat;
            if (isOp(p, ":", 0)) { next(p); skipNl(p); pat = parsePatValue(p, mm); }
            else pat = mkIdPat(p, k->str, k->line);
            if (n >= 64) pfail(p, NULL, "too many pattern fields");
            keys[n] = k->str; vals[n] = pat; n++;
            skipNl(p); if (isOp(p, ",", 0)) { next(p); skipNl(p); }
        }
        expectOp(p, "}");
        Pat *x = newPat(p, P_OBJ, t->line); x->n = n;
        x->keys = (Str **)amalloc(p->vm, sizeof(Str *) * (size_t)(n + 1)); memcpy(x->keys, keys, sizeof(Str *) * (size_t)n);
        x->items = (Pat **)amalloc(p->vm, sizeof(Pat *) * (size_t)(n + 1)); memcpy(x->items, vals, sizeof(Pat *) * (size_t)n);
        return x;
    }
    if (op_is(t, "[")) {
        next(p); skipNl(p);
        Pat *items[64]; int n = 0; Str *rest = NULL;
        while (!isOp(p, "]", 0)) {
            if (isOp(p, "...", 0)) { next(p); rest = expectId(p); }
            else { if (n >= 64) pfail(p, NULL, "too many pattern elements"); items[n++] = parsePatValue(p, mm); }
            skipNl(p); if (isOp(p, ",", 0)) { next(p); skipNl(p); }
        }
        expectOp(p, "]");
        Pat *x = newPat(p, P_ARR, t->line); x->n = n; x->rest = rest;
        x->items = (Pat **)amalloc(p->vm, sizeof(Pat *) * (size_t)(n + 1)); memcpy(x->items, items, sizeof(Pat *) * (size_t)n);
        return x;
    }
    if (t->t == TK_ID) { next(p); return mkIdPat(p, t->str, t->line); }
    pfail(p, t, "expected name or pattern, got %s", desc(p, t));
    return NULL;
}
static Pat *parsePatValue(Parser *p, int mm) {
    Tok *t = peek(p, 0);
    if (t->t == TK_OP && (!strcmp(t->o, "{") || !strcmp(t->o, "["))) return parsePat(p, mm);
    if (!mm) return parsePat(p, 0);
    if (isImplicitOp(t)) {
        Node *left = mknode(p, N_IDENT, t->line); left->name = pi(p, "$subject");
        Pat *x = newPat(p, P_COND, t->line); x->expr = parseBinaryFrom(p, left, 0); return x;
    }
    if (t->t == TK_ID && !isOp(p, "(", 1) && !isOp(p, ".", 1)) {
        Tok *n = peek(p, 1);
        if (n->t == TK_NL || (n->t == TK_OP && (!strcmp(n->o, ",") || !strcmp(n->o, "}") || !strcmp(n->o, "]") || !strcmp(n->o, "->")))) { next(p); return mkIdPat(p, t->str, t->line); }
    }
    int sv = p->noArrow; p->noArrow = 1;
    Pat *x = litPat(p, parseBinary(p, 0));
    p->noArrow = sv;
    return x;
}

/* ---------------------------------------------------------------- is / match */
static Node *parseIsExpr(Parser *p, int allowNoElse) {
    Tok *it = peek(p, 0);
    NV arms = { 0 }; int hasElse = 0;
    for (;;) {
        Tok *t = next(p); /* is | else */
        Node *cond = NULL;
        if (kw_is(t, "is")) {
            int sv = p->noArrow, st = p->tight; p->noArrow = 1; p->tight = 1;
            cond = parseBinary(p, 0);
            p->noArrow = sv; p->tight = st;
        } else hasElse = 1;
        skipNl(p);
        if (!isOp(p, "->", 0)) pfail(p, NULL, cond ? "expected \"->\" after is condition, got %s" : "expected \"->\" after else, got %s (write: else -> value)", desc(p, peek(p, 0)));
        next(p); skipNl(p);
        Node *arm = mknode(p, N_ARM, t->line); arm->a = cond;
        p->arm++;
        if (isOp(p, "{", 0)) { arm->list = parseBlock(p, &arm->n); arm->flag = 1; }
        else { int sv = p->noArrow; p->noArrow = 0; arm->b = cmdAhead(p) ? parseCommand(p) : parseExpr(p); p->noArrow = sv; }
        p->arm--;
        nv_push(p->vm, &arms, arm);
        if (hasElse) break;
        int k = nlCount(p); Tok *c = peek(p, k);
        if (kw_is(c, "is") || kw_is(c, "else")) { p->pos += k; continue; }
        break;
    }
    if (!hasElse && !allowNoElse) pfail(p, it, "is expression requires an else branch");
    Node *n = mknode(p, N_IS, it->line); n->list = arms.v; n->n = arms.n; return n;
}

static Node *parseMatch(Parser *p, Node *subject) {
    Tok *mt = next(p);
    skipNl(p);
    if (!isOp(p, "{", 0)) {
        Tok *pk = peek(p, 0);
        if (pk->t == TK_KW && (kw_is(pk, "is") || kw_is(pk, "else"))) pfail(p, NULL, "match: the branches (is / else) must be indented deeper than the line with `match`");
        pfail(p, NULL, "match: expected indented branches (is ... / else ...), got %s", desc(p, peek(p, 0)));
    }
    next(p); skipNl(p);
    NV arms = { 0 }; int hasElse = 0;
    while (!isOp(p, "}", 0)) {
        Tok *t = peek(p, 0);
        Node *arm = mknode(p, N_ARM, t->line);
        if (kw_is(t, "else")) { next(p); arm->op = 2; hasElse = 1; }
        else if (kw_is(t, "is")) {
            next(p); skipNl(p); Tok *c = peek(p, 0);
            int sv = p->noArrow; p->noArrow = 1;
            if (c->t == TK_OP && (!strcmp(c->o, "{") || !strcmp(c->o, "["))) { arm->op = 1; arm->pat = parsePat(p, 1); }
            else if (typedArmAhead(p)) {
                next(p); Pat *x = newPat(p, P_TYPED, c->line); x->type = c->str; Tok *at = peek(p, 0);
                x->sub = typedFields(p, c->str, parsePat(p, 1), at); arm->op = 1; arm->pat = x;
            }
            else if (isImplicitOp(c)) {
                Node *left = mknode(p, N_IDENT, c->line); left->name = pi(p, "$subject");
                arm->op = 0; arm->a = parseBinaryFrom(p, left, 0);
            } else { arm->op = 0; arm->a = parseBinary(p, 0); }
            p->noArrow = sv;
        } else pfail(p, NULL, "match: expected \"is ...\" or \"else\", got %s", desc(p, t));
        if (arm->op != 2 && isKw(p, "when", 0)) { next(p); int sv2 = p->noArrow; p->noArrow = 1; int st2 = p->tight; p->tight = 1; arm->c = parseBinary(p, 0); p->tight = st2; p->noArrow = sv2; }   /* is шаблон when условие -> … */
        skipNl(p); expectOp(p, "->"); skipNl(p);
        p->arm++;
        if (isOp(p, "{", 0)) { arm->list = parseBlock(p, &arm->n); arm->flag = 1; }
        else if (isKw(p, "return", 0)) { Node **one = (Node **)amalloc(p->vm, sizeof(Node *)); one[0] = parseStatement(p); arm->list = one; arm->n = 1; arm->flag = 1; }
        else arm->b = cmdAhead(p) ? parseCommand(p) : parseExpr(p);
        p->arm--;
        nv_push(p->vm, &arms, arm);
        Tok *e = peek(p, 0);
        if (!(e->t == TK_NL || isOp(p, "}", 0) || isKw(p, "is", 0) || isKw(p, "else", 0))) pfail(p, NULL, "match: expected end of line after branch, got %s", desc(p, e));
        skipNl(p);
    }
    expectOp(p, "}");
    if (!hasElse) pfail(p, mt, "match requires an else branch");
    Node *n = mknode(p, N_MATCH, mt->line); n->a = subject; n->list = arms.v; n->n = arms.n; return n;
}

/* ---------------------------------------------------------------- интерполяция `... {expr} ...` */
static Node *parseIStr(Parser *p, Str *raw, int line) {
    VM *vm = p->vm;
    NV parts = { 0 };
    SB sb; sb_init(vm, &sb);
    const char *s = raw->s; int n = raw->len, i = 0;
    while (i < n) {
        char c = s[i];
        if (c == '\\' && i + 1 < n && (s[i + 1] == '{' || s[i + 1] == '}')) { sb_c(&sb, s[i + 1]); i += 2; continue; }
        if (c == '{') {
            int d = 1, j = i + 1;
            while (j < n && d > 0) { if (s[j] == '{') d++; else if (s[j] == '}') d--; j++; }
            if (d != 0) rt(vm, line, "unclosed \"{\" in interpolation");
            if (sb.n) { Node *l = mknode(p, N_STR, line); l->v = V_str(sb_str(&sb)); nv_push(vm, &parts, l); sb_init(vm, &sb); }
            TokVec tv = { 0 };
            lex_src(vm, s + i + 1, j - i - 2, &tv, 0);
            Parser q; memset(&q, 0, sizeof q); q.vm = vm; q.t = tv.v; q.n = tv.n;
            q.nslots = p->nslots; q.sidN = p->sidN; memcpy(q.slots, p->slots, sizeof(Slot *) * (size_t)p->nslots);   /* дырки `_` внутри {…} относятся к охватывающей функции */
            skipNl(&q);
            Node *e = parseExpr(&q); skipNl(&q);
            if (peek(&q, 0)->t != TK_EOF) pfail(&q, NULL, "unexpected token: %s", desc(&q, peek(&q, 0)));
            for (int k = 0; k < tv.n; k++) if (tv.v[k].line) tv.v[k].line = line;
            p->sidN = q.sidN;
            nv_push(vm, &parts, e);
            i = j; continue;
        }
        sb_c(&sb, c); i++;
    }
    if (sb.n) { Node *l = mknode(p, N_STR, line); l->v = V_str(sb_str(&sb)); nv_push(vm, &parts, l); }
    Node *nd = mknode(p, N_IFMT, line); nd->list = parts.v; nd->n = parts.n; return nd;
}

/* ---------------------------------------------------------------- асинхронные функции */
/* Функция «асинхронная» (clause.async), если в её теле (не заходя во вложенные функции) есть time.wait(…), await
   или тело ::-цикла с ожиданием. Вызов такой функции запускает задачу. */
static int mark_hw(Node *n);
static int mark_hw_list(Node **l, int n) { int h = 0; for (int i = 0; i < n; i++) if (mark_hw(l[i])) h = 1; return h; }
static int is_wait_call(Node *n) {
    return n->type == N_CALL && n->a->type == N_MEMBER && !strcmp(n->a->name->s, "wait") && n->a->a->type == N_IDENT && !strcmp(n->a->a->name->s, "time");
}
static int mark_hw(Node *n) {
    if (!n) return 0;
    if (n->type == N_LAMBDA || n->type == N_FNDECL) {
        for (int i = 0; i < n->ncl; i++) {
            Clause *c = &n->cl[i];
            c->async = c->isBlock ? mark_hw_list(c->body, c->nbody) : mark_hw(c->expr);
        }
        return 0;
    }
    int h = 0;
    if (mark_hw(n->a)) h = 1;
    if (mark_hw(n->b)) h = 1;
    if (mark_hw(n->c)) h = 1;
    if (n->list && n->type != N_TYPEDECL && mark_hw_list(n->list, n->n)) h = 1;
    if (n->type == N_AWAIT || is_wait_call(n)) h = 1;
    if (n->type == N_FOREACH && n->b && n->b->type == N_LAMBDA && n->b->cl[0].async && !n->flag) h = 1;
    return h;
}

/* `.map([0])`, `.keep([0] > 2)`, `.sort([1])`, `.map(#)`: в методе, который ждёт функцию, ведущий `[` или одинокий `#`
   относится к элементу (`_[0]`, `#_`), а не начинает новый массив. Если в аргументе уже есть `_`, ничего не меняется. */
static void index_hole_pass(VM *vm, TokVec *tv) {
    static const char *FNM[] = { "map", "keep", "fmap", "sort", "by", "group", "uniq", "min", "max", "min_by", "max_by", "all", "any",
        "takew", "dropw", "freq", "until", "index_by", "mapv", "keepv", NULL };
    for (int i = 0; i + 3 < tv->n; i++) {
        if (!(op_is(&tv->v[i], ".") || op_is(&tv->v[i], "?.")) || tv->v[i + 1].t != TK_ID || !op_is(&tv->v[i + 2], "(")) continue;
        int a = i + 3; while (a < tv->n - 1 && tv->v[a].t == TK_NL) a++;
        int br = op_is(&tv->v[a], "["), hash = op_is(&tv->v[a], "#") && a + 1 < tv->n && (op_is(&tv->v[a + 1], ")") || op_is(&tv->v[a + 1], ","));
        if (!br && !hash) continue;
        if (br) {
            int known = 0; for (int q = 0; FNM[q]; q++) if (!strcmp(tv->v[i + 1].str->s, FNM[q])) known = 1;
            if (!known) continue;
            int d = 0, comma = 0, hole = 0, items = 0, k = a;
            for (; k < tv->n && tv->v[k].t != TK_EOF; k++) {
                const Tok *t = &tv->v[k];
                if (op_is(t, "(") || op_is(t, "[") || op_is(t, "{")) d++;
                else if (op_is(t, ")") || op_is(t, "]") || op_is(t, "}")) { if (!d) break; d--; if (!d && k == a + 1) items = -1; }
                else if (op_is(t, ",")) { if (!d) break; if (d == 1) comma = 1; }
                if (t->t == TK_ID && t->str->s[0] == '_') { const char *s = t->str->s + 1; while (*s >= '0' && *s <= '9') s++; if (!*s) hole = 1; }
            }
            if (comma || hole || items < 0) continue;   /* [a, b] — литерал; [] — пустой массив */
        }
        Tok u = tv->v[a]; u.t = TK_ID; u.str = intern(vm, "_", 1); u.o[0] = 0;
        if (br) { u.adj = 1; tv->v[a].sp = 0; tv->v[a].adj = 1; tv_splice(vm, tv, a, 0, &u, 1); }
        else { u.sp = 0; tv_splice(vm, tv, a + 1, 0, &u, 1); }
    }
}

static Node **parse_program(VM *vm, const char *src, int len, int *outn) {
    doc_scan(src, len, 1, NULL);
    TokVec raw = { 0 }, tv = { 0 };
    lex(vm, src, len, &raw, 1);
    strjoin_pass(vm, &raw);
    bracket_pass(vm, &raw);
      hole_pass(vm, &raw);
    index_hole_pass(vm, &raw);
    lambda_block_pass(vm, &raw);
    layout_pass(vm, &raw, &tv);
    Parser p; memset(&p, 0, sizeof p); p.vm = vm; p.t = tv.v; p.n = tv.n;
    Node **prog = parseStatements(&p, 0, outn);
    vm->prog_hw = mark_hw_list(prog, *outn);
    return prog;
}
