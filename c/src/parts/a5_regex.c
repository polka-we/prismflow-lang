/* Регулярные выражения: собственный движок (разбор -> байт-код -> поиск с откатом, лимит шагов).
   Не зависит от VM. Строки — UTF-8; позиции внутри движка — байтовые смещения.
   Синтаксис: литералы, . [..] [^..] \d \D \w \W \s \S \b \B, ^ $, | , (..) (?:..) (?<имя>..),
   * + ? {n} {n,} {n,m} и ленивые версии (суффикс ?), флаги в начале шаблона (?i) (?m) (?s).
   Не поддерживаются: обратные ссылки, look-ahead/look-behind, притяжательные кванторы. */
enum { RXO_CHAR, RXO_ANY, RXO_ANYNL, RXO_CLASS, RXO_SPLIT, RXO_JMP, RXO_SAVE, RXO_BOL, RXO_EOL, RXO_WB, RXO_NWB, RXO_MARK, RXO_PROG, RXO_MATCH };
typedef struct { int lo, hi, kind, neg; } RxItem;      /* kind: 0 — диапазон lo..hi, 1 — \d, 2 — \w, 3 — \s (neg — отрицание: \D \W \S) */
typedef struct { int n, neg, icase; RxItem *it; } RxClass;
typedef struct { int op, x, y; } RxIns;                /* CHAR: x — символ, y — без учёта регистра; SPLIT: x — первая ветка, y — вторая */
typedef struct Rx {
    RxIns *code; int ncode, ccap;
    RxClass *cls; int ncls;
    int ngroups, nslots;                                /* ngroups — без нулевой; nslots — места под границы групп и метки циклов */
    char **names;                                       /* names[i] — имя группы i (или NULL), i = 0..ngroups */
    int icase, multi, dotall;
} Rx;

#define RX_MAXCODE 200000
#define RX_MAXREP 1000
#define RX_STEPS 40000000L

typedef struct { int t, c, a, b, min, max, lazy, grp; } RxN;   /* a, b — индексы узлов (-1 нет) */
enum { RXN_EMPTY, RXN_CHAR, RXN_ANY, RXN_CLASS, RXN_CAT, RXN_ALT, RXN_REP, RXN_GROUP, RXN_BOL, RXN_EOL, RXN_WB, RXN_NWB };

typedef struct { const char *p; int n, i; Rx *rx; RxN *nd; int nn, ncap; char *err; int errn; int errpos; int ngroups; int failed; } RxP;

static int rx_dec(const char *s, int pos, int n, int *adv) {
    unsigned char c = (unsigned char)s[pos];
    if (c < 0x80) { *adv = 1; return c; }
    int k = c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if (c < 0xC0 || pos + k > n) { *adv = 1; return c; }
    int a = 0; uint32_t cp = u8_dec(s + pos, &a);
    *adv = a > 0 ? a : 1; return (int)cp;
}
static int rx_isword(int c) {
    if (c < 0x80) return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    return case_cased((uint32_t)c) || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3040 && c <= 0x30FF) || (c >= 0xAC00 && c <= 0xD7A3);
}
static int rx_isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static int rx_item_match(const RxItem *it, int c) {
    int r;
    switch (it->kind) {
        case 0: r = c >= it->lo && c <= it->hi; break;
        case 1: r = c >= '0' && c <= '9'; break;
        case 2: r = rx_isword(c); break;
        default: r = rx_isspace(c); break;
    }
    return it->neg ? !r : r;
}
static int rx_class_match(const RxClass *cl, int c) {
    int r = 0;
    for (int i = 0; i < cl->n && !r; i++) r = rx_item_match(&cl->it[i], c);
    if (!r && cl->icase) {
        int lo = (int)case_map((uint32_t)c, 0), up = (int)case_map((uint32_t)c, 1);
        for (int i = 0; i < cl->n && !r; i++) r = (lo != c && rx_item_match(&cl->it[i], lo)) || (up != c && rx_item_match(&cl->it[i], up));
    }
    return cl->neg ? !r : r;
}

static void rxp_fail(RxP *P, const char *msg) {
    if (P->failed) return;
    P->failed = 1; P->errpos = P->i;
    snprintf(P->err, (size_t)P->errn, "%s (position %d)", msg, u8_count(P->p, P->i < P->n ? P->i : P->n));   /* позиция — в символах */
}
static int rxp_node(RxP *P, int t, int c, int a, int b) {
    if (P->nn == P->ncap) { P->ncap = P->ncap ? P->ncap * 2 : 64; P->nd = (RxN *)realloc(P->nd, sizeof(RxN) * (size_t)P->ncap); }
    RxN *x = &P->nd[P->nn]; x->t = t; x->c = c; x->a = a; x->b = b; x->min = x->max = x->lazy = x->grp = 0;
    return P->nn++;
}
static int rxp_peek(RxP *P) { return P->i < P->n ? (unsigned char)P->p[P->i] : -1; }

static int rxp_alt(RxP *P);

static int rxp_hex(RxP *P, int digits) {
    int v = 0;
    for (int k = 0; k < digits; k++) {
        int c = rxp_peek(P), d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) { rxp_fail(P, "bad hex escape"); return 0; }
        v = v * 16 + d; P->i++;
    }
    return v;
}
/* Разбор экранирования после '\'. Возвращает: код символа >= 0; либо -(1..6) для \d \D \w \W \s \S; -10 \b; -11 \B. */
static int rxp_escape(RxP *P, int inclass) {
    if (P->i >= P->n) { rxp_fail(P, "pattern ends with \\"); return 0; }
    int adv, c = rx_dec(P->p, P->i, P->n, &adv); P->i += adv;
    switch (c) {
        case 'd': return -1; case 'D': return -2; case 'w': return -3; case 'W': return -4; case 's': return -5; case 'S': return -6;
        case 'b': return inclass ? 8 : -10;
        case 'B': if (inclass) { rxp_fail(P, "\\B is not allowed inside [...]"); return 0; } return -11;
        case 'n': return '\n'; case 't': return '\t'; case 'r': return '\r'; case 'f': return '\f'; case 'v': return '\v'; case '0': return 0;
        case 'x': return rxp_hex(P, 2);
        case 'u':
            if (rxp_peek(P) == '{') {
                P->i++; int v = 0, cnt = 0;
                for (;;) {
                    int d = rxp_peek(P);
                    if (d == '}') { P->i++; break; }
                    int h = d >= '0' && d <= '9' ? d - '0' : d >= 'a' && d <= 'f' ? d - 'a' + 10 : d >= 'A' && d <= 'F' ? d - 'A' + 10 : -1;
                    if (h < 0 || ++cnt > 6) { rxp_fail(P, "bad \\u{...} escape"); return 0; }
                    v = v * 16 + h; P->i++;
                }
                return v;
            }
            return rxp_hex(P, 4);
    }
    if (c >= '1' && c <= '9') { rxp_fail(P, "backreferences are not supported"); return 0; }
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) { rxp_fail(P, "unknown escape"); return 0; }
    return c;
}
static void rxp_add_item(RxClass *cl, int cap, int lo, int hi, int kind, int neg) {
    (void)cap;
    cl->it = (RxItem *)realloc(cl->it, sizeof(RxItem) * (size_t)(cl->n + 1));
    cl->it[cl->n].lo = lo; cl->it[cl->n].hi = hi; cl->it[cl->n].kind = kind; cl->it[cl->n].neg = neg; cl->n++;
}
static int rxp_class(RxP *P) {   /* после '[' */
    Rx *rx = P->rx;
    RxClass cl; cl.n = 0; cl.neg = 0; cl.icase = rx->icase; cl.it = NULL;
    if (rxp_peek(P) == '^') { cl.neg = 1; P->i++; }
    int first = 1;
    for (;;) {
        if (P->i >= P->n) { rxp_fail(P, "unterminated [...]"); free(cl.it); return -1; }
        int ch = rxp_peek(P);
        if (ch == ']' && !first) { P->i++; break; }
        first = 0;
        int lo, adv;
        if (ch == '\\') {
            P->i++; lo = rxp_escape(P, 1);
            if (P->failed) { free(cl.it); return -1; }
            if (lo <= -1 && lo >= -6) { int k = -lo - 1; rxp_add_item(&cl, 0, 0, 0, k / 2 + 1, k % 2); continue; }
        } else { lo = rx_dec(P->p, P->i, P->n, &adv); P->i += adv; }
        int hi = lo;
        if (rxp_peek(P) == '-' && P->i + 1 < P->n && P->p[P->i + 1] != ']') {
            P->i++;
            if (rxp_peek(P) == '\\') {
                P->i++; hi = rxp_escape(P, 1);
                if (P->failed) { free(cl.it); return -1; }
                if (hi < 0) { rxp_fail(P, "bad range in [...]"); free(cl.it); return -1; }
            } else { hi = rx_dec(P->p, P->i, P->n, &adv); P->i += adv; }
            if (hi < lo) { rxp_fail(P, "range out of order in [...]"); free(cl.it); return -1; }
        }
        rxp_add_item(&cl, 0, lo, hi, 0, 0);
    }
    rx->cls = (RxClass *)realloc(rx->cls, sizeof(RxClass) * (size_t)(rx->ncls + 1));
    rx->cls[rx->ncls] = cl;
    return rxp_node(P, RXN_CLASS, rx->ncls++, -1, -1);
}
static int rxp_atom(RxP *P) {
    int c = rxp_peek(P), adv;
    Rx *rx = P->rx;
    if (c == '(') {
        P->i++;
        int grp = 0; char *name = NULL;
        if (rxp_peek(P) == '?') {
            P->i++;
            if (rxp_peek(P) == ':') P->i++;
            else if (rxp_peek(P) == '<') {
                P->i++;
                int st = P->i;
                while (P->i < P->n && P->p[P->i] != '>') {
                    int ch = (unsigned char)P->p[P->i];
                    if (!(isalnum(ch) || ch == '_')) { rxp_fail(P, "bad group name"); return -1; }
                    P->i++;
                }
                if (P->i >= P->n || P->i == st) { rxp_fail(P, "bad group name"); return -1; }
                name = (char *)malloc((size_t)(P->i - st) + 1); memcpy(name, P->p + st, (size_t)(P->i - st)); name[P->i - st] = 0;
                P->i++;
                grp = ++P->ngroups;
            } else { rxp_fail(P, "unsupported group syntax (only (?:...) and (?<name>...) exist)"); return -1; }
        } else grp = ++P->ngroups;
        if (grp) {
            rx->names = (char **)realloc(rx->names, sizeof(char *) * (size_t)(grp + 1));
            for (int k = rx->ngroups + 1; k < grp; k++) rx->names[k] = NULL;
            rx->names[grp] = name; rx->ngroups = grp;
            if (name) for (int k = 1; k < grp; k++) if (rx->names[k] && !strcmp(rx->names[k], name)) { rxp_fail(P, "duplicate group name"); return -1; }
        }
        int inner = rxp_alt(P);
        if (P->failed) return -1;
        if (rxp_peek(P) != ')') { rxp_fail(P, "unmatched ("); return -1; }
        P->i++;
        if (!grp) return inner;
        int g = rxp_node(P, RXN_GROUP, 0, inner, -1); P->nd[g].grp = grp; return g;
    }
    if (c == '[') { P->i++; return rxp_class(P); }
    if (c == '.') { P->i++; return rxp_node(P, RXN_ANY, 0, -1, -1); }
    if (c == '^') { P->i++; return rxp_node(P, RXN_BOL, 0, -1, -1); }
    if (c == '$') { P->i++; return rxp_node(P, RXN_EOL, 0, -1, -1); }
    if (c == ')') { rxp_fail(P, "unmatched )"); return -1; }
    if (c == '*' || c == '+' || c == '?') { rxp_fail(P, "nothing to repeat"); return -1; }
    if (c == '{') {   /* '{' без допустимого количества — обычный символ */
        P->i++; return rxp_node(P, RXN_CHAR, '{', -1, -1);
    }
    if (c == '\\') {
        P->i++;
        int e = rxp_escape(P, 0);
        if (P->failed) return -1;
        if (e == -10) return rxp_node(P, RXN_WB, 0, -1, -1);
        if (e == -11) return rxp_node(P, RXN_NWB, 0, -1, -1);
        if (e <= -1 && e >= -6) {
            RxClass cl; cl.n = 0; cl.neg = 0; cl.icase = 0; cl.it = NULL;
            int k = -e - 1; rxp_add_item(&cl, 0, 0, 0, k / 2 + 1, k % 2);
            rx->cls = (RxClass *)realloc(rx->cls, sizeof(RxClass) * (size_t)(rx->ncls + 1));
            rx->cls[rx->ncls] = cl;
            return rxp_node(P, RXN_CLASS, rx->ncls++, -1, -1);
        }
        return rxp_node(P, RXN_CHAR, e, -1, -1);
    }
    c = rx_dec(P->p, P->i, P->n, &adv); P->i += adv;
    return rxp_node(P, RXN_CHAR, c, -1, -1);
}
static int rxp_try_count(RxP *P, int *mn, int *mx) {   /* на '{': разобрать {n} {n,} {n,m}; 1 — разобрано, 0 — не квантор */
    int save = P->i, i = P->i + 1, v = 0, d = 0;
    while (i < P->n && isdigit((unsigned char)P->p[i])) { v = v * 10 + (P->p[i] - '0'); if (v > 100000) v = 100000; i++; d++; }
    if (!d) return 0;
    *mn = v; *mx = v;
    if (i < P->n && P->p[i] == ',') {
        i++; int w = 0, d2 = 0;
        while (i < P->n && isdigit((unsigned char)P->p[i])) { w = w * 10 + (P->p[i] - '0'); if (w > 100000) w = 100000; i++; d2++; }
        *mx = d2 ? w : -1;
    }
    if (i >= P->n || P->p[i] != '}') { P->i = save; return 0; }
    P->i = i + 1;
    return 1;
}
static int rxp_seq(RxP *P) {
    int head = -1, tail = -1;
    for (;;) {
        int c = rxp_peek(P);
        if (c < 0 || c == '|' || c == ')') break;
        int a = rxp_atom(P);
        if (P->failed) return -1;
        for (;;) {   /* кванторы */
            c = rxp_peek(P);
            int mn, mx;
            if (c == '*') { mn = 0; mx = -1; P->i++; }
            else if (c == '+') { mn = 1; mx = -1; P->i++; }
            else if (c == '?') { mn = 0; mx = 1; P->i++; }
            else if (c == '{' && rxp_try_count(P, &mn, &mx)) {
                if (mn > RX_MAXREP || mx > RX_MAXREP) { rxp_fail(P, "repeat count is too large (max 1000)"); return -1; }
                if (mx >= 0 && mx < mn) { rxp_fail(P, "bad repeat count: max is less than min"); return -1; }
            } else break;
            int lazy = 0;
            if (rxp_peek(P) == '?') { lazy = 1; P->i++; }
            else if (rxp_peek(P) == '+') { rxp_fail(P, "possessive quantifiers are not supported"); return -1; }
            int r = rxp_node(P, RXN_REP, 0, a, -1);
            P->nd[r].min = mn; P->nd[r].max = mx; P->nd[r].lazy = lazy; a = r;
            if (rxp_peek(P) == '*' || rxp_peek(P) == '+' || rxp_peek(P) == '?') { rxp_fail(P, "nothing to repeat"); return -1; }
        }
        if (head < 0) head = a;
        else { int cat = rxp_node(P, RXN_CAT, 0, head, a); head = cat; }
        (void)tail;
    }
    if (head < 0) head = rxp_node(P, RXN_EMPTY, 0, -1, -1);
    return head;
}
static int rxp_alt(RxP *P) {
    int left = rxp_seq(P);
    if (P->failed) return -1;
    while (rxp_peek(P) == '|') {
        P->i++;
        int right = rxp_seq(P);
        if (P->failed) return -1;
        left = rxp_node(P, RXN_ALT, 0, left, right);
    }
    return left;
}

static int rx_nullable(RxP *P, int k) {
    RxN *x = &P->nd[k];
    switch (x->t) {
        case RXN_CHAR: case RXN_ANY: case RXN_CLASS: return 0;
        case RXN_CAT: return rx_nullable(P, x->a) && rx_nullable(P, x->b);
        case RXN_ALT: return rx_nullable(P, x->a) || rx_nullable(P, x->b);
        case RXN_REP: return x->min == 0 || rx_nullable(P, x->a);
        case RXN_GROUP: return rx_nullable(P, x->a);
        default: return 1;
    }
}
static int rx_emit_ins(Rx *rx, int op, int x, int y) {
    if (rx->ncode >= RX_MAXCODE) return -1;
    if (rx->ncode == rx->ccap) { rx->ccap = rx->ccap ? rx->ccap * 2 : 64; rx->code = (RxIns *)realloc(rx->code, sizeof(RxIns) * (size_t)rx->ccap); }
    rx->code[rx->ncode].op = op; rx->code[rx->ncode].x = x; rx->code[rx->ncode].y = y;
    return rx->ncode++;
}
static int rx_emit(RxP *P, int k) {   /* 0 — успех */
    Rx *rx = P->rx; RxN *x = &P->nd[k];
    int r = 0;
    switch (x->t) {
        case RXN_EMPTY: return 0;
        case RXN_CHAR: {
            int c = x->c;
            return rx_emit_ins(rx, RXO_CHAR, rx->icase ? (int)case_map((uint32_t)c, 0) : c, rx->icase) < 0 ? -1 : 0;
        }
        case RXN_ANY: return rx_emit_ins(rx, rx->dotall ? RXO_ANYNL : RXO_ANY, 0, 0) < 0 ? -1 : 0;
        case RXN_CLASS: return rx_emit_ins(rx, RXO_CLASS, x->c, 0) < 0 ? -1 : 0;
        case RXN_BOL: return rx_emit_ins(rx, RXO_BOL, rx->multi, 0) < 0 ? -1 : 0;
        case RXN_EOL: return rx_emit_ins(rx, RXO_EOL, rx->multi, 0) < 0 ? -1 : 0;
        case RXN_WB: return rx_emit_ins(rx, RXO_WB, 0, 0) < 0 ? -1 : 0;
        case RXN_NWB: return rx_emit_ins(rx, RXO_NWB, 0, 0) < 0 ? -1 : 0;
        case RXN_CAT: if (rx_emit(P, x->a)) return -1; return rx_emit(P, x->b);
        case RXN_GROUP:
            if (rx_emit_ins(rx, RXO_SAVE, 2 * x->grp, 0) < 0) return -1;
            if (rx_emit(P, x->a)) return -1;
            return rx_emit_ins(rx, RXO_SAVE, 2 * x->grp + 1, 0) < 0 ? -1 : 0;
        case RXN_ALT: {
            int sp = rx_emit_ins(rx, RXO_SPLIT, 0, 0); if (sp < 0) return -1;
            rx->code[sp].x = rx->ncode;
            if (rx_emit(P, x->a)) return -1;
            int jm = rx_emit_ins(rx, RXO_JMP, 0, 0); if (jm < 0) return -1;
            rx->code[sp].y = rx->ncode;
            if (rx_emit(P, x->b)) return -1;
            rx->code[jm].x = rx->ncode;
            return 0;
        }
        case RXN_REP: {
            int a = x->a, mn = x->min, mx = x->max, lazy = x->lazy;
            for (int i = 0; i < mn; i++) if (rx_emit(P, a)) return -1;
            if (mx < 0) {   /* x* */
                int nul = rx_nullable(P, a), slot = -1;
                int sp = rx_emit_ins(rx, RXO_SPLIT, 0, 0); if (sp < 0) return -1;
                int body = rx->ncode;
                if (nul) { slot = rx->nslots++; if (rx_emit_ins(rx, RXO_MARK, slot, 0) < 0) return -1; }
                if (rx_emit(P, a)) return -1;
                if (nul && rx_emit_ins(rx, RXO_PROG, slot, 0) < 0) return -1;
                if (rx_emit_ins(rx, RXO_JMP, sp, 0) < 0) return -1;
                int end = rx->ncode;
                if (lazy) { rx->code[sp].x = end; rx->code[sp].y = body; } else { rx->code[sp].x = body; rx->code[sp].y = end; }
                return 0;
            }
            int nopt = mx - mn;
            if (nopt <= 0) return 0;
            int *sps = (int *)malloc(sizeof(int) * (size_t)nopt);
            for (int i = 0; i < nopt && !r; i++) {
                int sp = rx_emit_ins(rx, RXO_SPLIT, 0, 0); if (sp < 0) { r = -1; break; }
                sps[i] = sp; rx->code[sp].x = rx->ncode;
                if (rx_emit(P, a)) r = -1;
            }
            if (!r) {
                int end = rx->ncode;
                for (int i = 0; i < nopt; i++) {
                    if (lazy) { rx->code[sps[i]].y = rx->code[sps[i]].x; rx->code[sps[i]].x = end; }
                    else rx->code[sps[i]].y = end;
                }
            }
            free(sps);
            return r;
        }
    }
    return 0;
}

static void rx_free(Rx *rx) {
    if (!rx) return;
    free(rx->code);
    for (int i = 0; i < rx->ncls; i++) free(rx->cls[i].it);
    free(rx->cls);
    if (rx->names) { for (int i = 1; i <= rx->ngroups; i++) free(rx->names[i]); free(rx->names); }
    free(rx);
}
/* Возвращает Rx или NULL (тогда в err — сообщение). */
static Rx *rx_compile(const char *pat, int n, char *err, int errn) {
    Rx *rx = (Rx *)calloc(1, sizeof(Rx));
    RxP P; memset(&P, 0, sizeof P);
    P.p = pat; P.n = n; P.rx = rx; P.err = err; P.errn = errn;
    /* флаги в начале: (?i) (?m) (?s) и их сочетания */
    while (P.i + 3 < n + 0 && pat[P.i] == '(' && pat[P.i + 1] == '?') {
        int j = P.i + 2, ok = 0, fi = 0, fm = 0, fs = 0;
        while (j < n && (pat[j] == 'i' || pat[j] == 'm' || pat[j] == 's')) { if (pat[j] == 'i') fi = 1; else if (pat[j] == 'm') fm = 1; else fs = 1; j++; ok = 1; }
        if (!ok || j >= n || pat[j] != ')') break;
        if (fi) rx->icase = 1; if (fm) rx->multi = 1; if (fs) rx->dotall = 1;
        P.i = j + 1;
    }
    rx->names = (char **)calloc(1, sizeof(char *));
    int root = rxp_alt(&P);
    if (!P.failed && P.i < P.n) { if (P.p[P.i] == ')') rxp_fail(&P, "unmatched )"); else rxp_fail(&P, "unexpected character"); }
    if (!P.failed) {
        rx->nslots = 2 * (rx->ngroups + 1);
        if (rx_emit(&P, root) || rx_emit_ins(rx, RXO_MATCH, 0, 0) < 0) { P.i = 0; rxp_fail(&P, "pattern is too large"); }
    }
    free(P.nd);
    if (P.failed) { rx_free(rx); return NULL; }
    return rx;
}

typedef struct { int k, a, b; } RxBt;   /* k == 0: ветвь (pc=a, pos=b); k == 1: восстановить слот a значением b */

static int rx_run(Rx *rx, const char *s, int n, int start, int full, int *slots, RxBt **stk, int *scap, long *steps) {
    int sp = 0, pc = 0, pos = start;
    for (;;) {
        if (--*steps < 0) return -1;
        const RxIns *I = &rx->code[pc];
        int adv, c;
        switch (I->op) {
            case RXO_CHAR:
                if (pos < n) {
                    c = rx_dec(s, pos, n, &adv);
                    if (I->y) c = (int)case_map((uint32_t)c, 0);
                    if (c == I->x) { pos += adv; pc++; continue; }
                }
                goto fail;
            case RXO_ANY:
                if (pos < n && s[pos] != '\n') { rx_dec(s, pos, n, &adv); pos += adv; pc++; continue; }
                goto fail;
            case RXO_ANYNL:
                if (pos < n) { rx_dec(s, pos, n, &adv); pos += adv; pc++; continue; }
                goto fail;
            case RXO_CLASS:
                if (pos < n) {
                    c = rx_dec(s, pos, n, &adv);
                    if (rx_class_match(&rx->cls[I->x], c)) { pos += adv; pc++; continue; }
                }
                goto fail;
            case RXO_SPLIT:
                if (sp >= *scap) { if (*scap > 8000000) return -1; *scap = *scap ? *scap * 2 : 1024; *stk = (RxBt *)realloc(*stk, sizeof(RxBt) * (size_t)*scap); }
                (*stk)[sp].k = 0; (*stk)[sp].a = I->y; (*stk)[sp].b = pos; sp++;
                pc = I->x; continue;
            case RXO_JMP: pc = I->x; continue;
            case RXO_SAVE: case RXO_MARK:
                if (sp >= *scap) { if (*scap > 8000000) return -1; *scap = *scap ? *scap * 2 : 1024; *stk = (RxBt *)realloc(*stk, sizeof(RxBt) * (size_t)*scap); }
                (*stk)[sp].k = 1; (*stk)[sp].a = I->x; (*stk)[sp].b = slots[I->x]; sp++;
                slots[I->x] = pos; pc++; continue;
            case RXO_PROG: if (slots[I->x] == pos) goto fail; pc++; continue;
            case RXO_BOL: if (pos == 0 || (I->x && s[pos - 1] == '\n')) { pc++; continue; } goto fail;
            case RXO_EOL: if (pos == n || (I->x && s[pos] == '\n')) { pc++; continue; } goto fail;
            case RXO_WB: case RXO_NWB: {
                int before = 0, after = 0;
                if (pos > 0) { int q = pos - 1; while (q > 0 && ((unsigned char)s[q] & 0xC0) == 0x80) q--; before = rx_isword(rx_dec(s, q, n, &adv)); }
                if (pos < n) after = rx_isword(rx_dec(s, pos, n, &adv));
                if ((before != after) == (I->op == RXO_WB)) { pc++; continue; }
                goto fail;
            }
            case RXO_MATCH:
                if (full && pos != n) goto fail;
                slots[0] = start; slots[1] = pos;
                return 1;
        }
    fail:
        for (;;) {
            if (sp == 0) return 0;
            sp--;
            if ((*stk)[sp].k == 1) { slots[(*stk)[sp].a] = (*stk)[sp].b; continue; }
            pc = (*stk)[sp].a; pos = (*stk)[sp].b; break;
        }
    }
}
/* mode 0 — искать с позиции from; mode 1 — совпадение должно начинаться в from и закончиться в конце строки.
   slots: массив rx->nslots целых; границы группы g — slots[2g], slots[2g+1] (-1 — не участвовала).
   Возврат: 1 найдено, 0 нет, -1 превышен лимит шагов/памяти. */
static int rx_search(Rx *rx, const char *s, int n, int from, int mode, int *slots) {
    long steps = RX_STEPS; RxBt *stk = NULL; int scap = 0, res = 0;
    int st = from;
    for (;;) {
        for (int i = 0; i < rx->nslots; i++) slots[i] = -1;
        int r = rx_run(rx, s, n, st, mode, slots, &stk, &scap, &steps);
        if (r) { res = r; break; }
        if (mode || st >= n) break;
        st += 1; while (st < n && ((unsigned char)s[st] & 0xC0) == 0x80) st++;
    }
    free(stk);
    return res;
}
