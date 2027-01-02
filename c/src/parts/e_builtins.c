
/* ---------------------------------------------------------------- встроенные функции */
static void out_write(VM *vm, const char *s, size_t n) { if (vm->out) vm->out(s, n, vm->outud); }

static Value nat_doc(VM *vm, Value *a, int n) {   /* doc(f): текст /// над функцией или типом (none — нет) */
    if (n != 1) rt(vm, 0, "doc(f) takes one argument: a function or a type");
    const char *nm = NULL;
    if (a[0].t == T_FN && a[0].u.fn->name) nm = a[0].u.fn->name->s;
    else if (a[0].t == T_TYPE) nm = a[0].u.td->name->s;
    else if (a[0].t == T_STR) nm = a[0].u.s->s;
    else if (a[0].t != T_FN && a[0].t != T_NAT) rt(vm, 0, "doc(f): expected a function or a type, got %s", type_of(a[0]));
    const char *t = nm ? doc_find(nm) : NULL;
    return t ? V_str(cstr(vm, t)) : V_none();
}
static Value nat_dbg(VM *vm, Value *a, int n) {   /* dbg(x) / dbg(label, x): вывести в stderr и вернуть x */
    if (n < 1 || n > 2) rt(vm, 0, "dbg(x) or dbg(label, x) takes one or two arguments");
    SB sb; sb_init(vm, &sb); char ln[40]; snprintf(ln, sizeof ln, "[dbg line %d] ", vm->curline); sb_cs(&sb, ln);
    if (n == 2) { if (a[0].t == T_STR) sb_add(&sb, a[0].u.s->s, a[0].u.s->len); else repr_to(&sb, a[0], 0); sb_cs(&sb, ": "); }
    repr_to(&sb, a[n - 1], 0); sb_c(&sb, '\n'); sb_c(&sb, 0);
    fflush(stdout); fputs(sb.b, stderr);
    return a[n - 1];
}
static Value nat_print(VM *vm, Value *a, int n) {
    SB sb; sb_init(vm, &sb);
    for (int i = 0; i < n; i++) { if (i) sb_c(&sb, ' '); Str *s = to_str(vm, a[i], 1); sb_add(&sb, s->s, s->len); }
    sb_c(&sb, '\n');
    out_write(vm, sb.b, (size_t)sb.n);
    return V_none();
}
/* write(...): значения подряд, без пробелов и без перевода строки */
static Value nat_write(VM *vm, Value *a, int n) {
    SB sb; sb_init(vm, &sb);
    for (int i = 0; i < n; i++) { Str *s = to_str(vm, a[i], 1); sb_add(&sb, s->s, s->len); }
    out_write(vm, sb.b, (size_t)sb.n);
    return V_none();
}
/* put / putln: значения через пробел; возвращают свой единственный аргумент (удобно посреди цепочки), иначе none */
static Value nat_put_impl(VM *vm, Value *a, int n, int nl) {
    SB sb; sb_init(vm, &sb);
    for (int i = 0; i < n; i++) { if (i) sb_c(&sb, ' '); Str *s = to_str(vm, a[i], 1); sb_add(&sb, s->s, s->len); }
    if (nl) sb_c(&sb, '\n');
    out_write(vm, sb.b, (size_t)sb.n);
    return n == 1 ? a[0] : V_none();
}
static Value nat_put(VM *vm, Value *a, int n) { return nat_put_impl(vm, a, n, 0); }
static Value nat_putln(VM *vm, Value *a, int n) { return nat_put_impl(vm, a, n, 1); }
static Value mk_stream(VM *vm, int kind, Value up, Value f, int line, int stateful, int arrchain);
static int srv_next(VM *vm, Value *out);
static Value mk_range(VM *vm, int64_t s, int64_t e, int64_t st, int hasE);
/* диапазон с границами за пределами int64 (SK_BRANGE): other — начало, f — конец, st — шаг */
static Value mk_brange(VM *vm, Value lo, Value hi, int64_t st, int hasE);
static int brange_next(VM *vm, Iter *it, Value *out) {
    if (it->hasE) { int c = big_cmp(vm, it->x, it->f); if (it->st > 0 ? c >= 0 : c <= 0) return 0; }
    *out = it->x; it->x = vadd(vm, it->x, V_int(it->st)); return 1;
}
static Value brange_len(VM *vm, Value v);
static int stream_kind(Value v);
static Value nat_range(VM *vm, Value *a, int n) {
    int64_t v[3] = { 0, 0, 1 }; int hasE = 1;
    int big = 0;
    for (int i = 0; i < n && i < 2; i++) if (a[i].t == T_BIG) big = 1;
    if (big && n >= 1 && n <= 3) {
        for (int i = 0; i < n; i++) {
            if (i == 1 && a[1].t == T_NONE) continue;
            coerce_int(&a[i]);
            if (a[i].t != T_INT && a[i].t != T_BIG) rt(vm, 0, "range: expected int, got %s", type_of(a[i]));
        }
        if (n == 3 && a[2].t != T_INT) rt(vm, 0, "range: step is too large");
        int64_t st = n == 3 ? a[2].u.i : 1;
        if (st == 0) rt(vm, 0, "range: step cannot be 0");
        if (st == INT64_MIN) rt(vm, 0, "range: step is too large");
        return mk_brange(vm, n == 1 ? V_int(0) : a[0], n == 1 ? a[0] : a[1], st, n == 1 || a[1].t != T_NONE);
    }
    for (int i = 0; i < n && i < 3; i++) {
        if (i == 1 && n >= 2 && a[1].t == T_NONE) continue;
        { coerce_int(&a[i]); if (a[i].t == T_BIG) rt(vm, 0, "range: step is too large"); if (a[i].t != T_INT) rt(vm, 0, "range: expected int, got %s", type_of(a[i])); }
    }
    if (n == 1) v[1] = a[0].u.i;
    else if (n == 2 || n == 3) { v[0] = a[0].u.i; if (a[1].t == T_NONE) hasE = 0; else v[1] = a[1].u.i; if (n == 3) v[2] = a[2].u.i; }
    else rt(vm, 0, "range takes 1 to 3 arguments");
    if (v[2] == 0) rt(vm, 0, "range: step cannot be 0");
    return mk_range(vm, v[0], v[1], v[2], hasE);
}
static Value nat_desc(VM *vm, Value *a, int n) { rt(vm, 0, "desc is only a marker: use it as .sort(desc) or .sort(key, desc)"); return V_none(); }
static Value nat_crange(VM *vm, Value *a, int n) {   /* закрытый диапазон: crange(b) = 1..b, crange(a, b), crange(a, b, step) — включая конец */
    Value v[3]; if (n < 1 || n > 3) rt(vm, 0, "crange takes 1 to 3 arguments");
    int big = 0;
    for (int i = 0; i < n; i++) { v[i] = a[i]; coerce_int(&v[i]); if (v[i].t == T_BIG && i < 2) big = 1; else if (v[i].t != T_INT) rt(vm, 0, v[i].t == T_BIG ? "crange: step is too large" : "crange: expected int, got %s", type_of(a[i])); }
    if (big) {
        int64_t st = n == 3 ? v[2].u.i : 1;
        if (st == 0) rt(vm, 0, "crange: step cannot be 0");
        if (st == INT64_MIN) rt(vm, 0, "crange: step is too large");
        Value lo = n == 1 ? V_int(1) : v[0], hi = n == 1 ? v[0] : v[1];
        return mk_brange(vm, lo, vadd(vm, hi, V_int(st > 0 ? 1 : -1)), st, 1);
    }
    int64_t lo = n == 1 ? 1 : v[0].u.i, hi = n == 1 ? v[0].u.i : v[1].u.i, st = n == 3 ? v[2].u.i : 1;
    if (st == 0) rt(vm, 0, "crange: step cannot be 0");
    Value r[3] = { V_int(lo), V_int(st > 0 ? hi + 1 : hi - 1), V_int(st) };
    return nat_range(vm, r, 3);
}
static int jit_term_try(VM *vm, Value src, const char *m, Value *a, int n, Value *out);
static int closed_term_try(VM *vm, Value src, const char *m, Value *a, int n, Value *out);
static Value nat_len(VM *vm, Value *a, int n) {
    if (n < 1) rt(vm, 0, "len: missing argument");
    Value v = a[0];
    if (v.t == T_STR) return V_int(str_nchars(v.u.s));
    if (v.t == T_BYTES) return V_int(v.u.s->len);
    if (v.t == T_ARR) return V_int(v.u.a->n);
    if (v.t == T_STREAM && stream_kind(v) == SK_BRANGE) return brange_len(vm, v);
    if (v.t == T_STREAM) { Value jr; if (closed_term_try(vm, v, "count", NULL, 0, &jr)) return jr; if (jit_term_try(vm, v, "count", NULL, 0, &jr)) return jr; return V_int(stream_materialize(vm, v).u.a->n); }
    if (v.t == T_OBJ) return V_int(v.u.o->n);
    rt(vm, 0, "len: not supported for %s", type_of(v));
    return V_none();
}
static Value to_str_base(VM *vm, Value recv, Value base, int line);
static Value parse_int_str(VM *vm, Str *s0);
static Value parse_flt_str(VM *vm, Str *s0);
static Value nat_str(VM *vm, Value *a, int n) { if (n > 1 && a[0].t == T_INT) return to_str_base(vm, a[0], a[1], 0); return V_str(to_str(vm, n ? a[0] : V_none(), 1)); }
static Value nat_num(VM *vm, Value *a, int n) {   /* строка → целое или дробное по тексту; число остаётся как есть */
    if (n < 1) rt(vm, 0, "num(): missing argument");
    Value v = a[0];
    if (v.t == T_INT || v.t == T_FLT || v.t == T_DEC) return v;
    if (v.t != T_STR) rt(vm, 0, "num(): cannot convert %s", type_of(v));
    Value x = parse_int_str(vm, v.u.s); return x.t == T_INT ? x : parse_flt_str(vm, v.u.s);
}
static Value nat_type(VM *vm, Value *a, int n) { return V_str(cstr(vm, type_of(n ? a[0] : V_none()))); }
static Value nat_error(VM *vm, Value *a, int n) {
    Value v = V_none(); v.t = T_ERR; v.u.s = n ? to_str(vm, a[0], 1) : cstr(vm, "error"); return v;
}
/* дробное число за пределами int64 — точное целое: мантисса * 2^порядок */
static Value float_to_big(VM *vm, double x) {
    int ex; double m = frexp(x, &ex);
    Value r = V_int((int64_t)ldexp(m, 53)); ex -= 53;
    while (ex > 0) { int k = ex > 30 ? 30 : ex; r = vmul(vm, r, V_int((int64_t)1 << k)); ex -= k; }
    return r;
}
static Value to_int_checked(VM *vm, double x) {
    if (!isfinite(x)) { char b[64]; fmt_float(x, b, sizeof b); char m[120]; snprintf(m, sizeof m, "cannot convert %s to int", b); return V_err(vm, m); }
    if (x >= 9.2e18 || x <= -9.2e18) return float_to_big(vm, x);
    return V_int((int64_t)x);
}
static Value m1(VM *vm, Value *a, int n, const char *name, int kind) {
    if (n < 1 || !is_num(a[0])) rt(vm, 0, "%s: expected number, got %s", name, type_of(n ? a[0] : V_none()));
    Value v = a[0];
    if (v.t == T_DEC || (kind == 1 && vm->prec > 0 && v.t != T_BIG)) {   /* десятичные: abs, sqrt, floor, ceil, round без потери точности */
        Value d = to_dec(vm, v);
        if (d.t == T_DEC) switch (kind) {
            case 0: return dec_abs(vm, d);
            case 1: return dec_sqrt(vm, d);
            case 2: return dec_to_int(vm, d, 0);
            case 3: return dec_to_int(vm, d, 1);
            default: return dec_to_int(vm, d, 3);
        }
    }
    switch (kind) {
        case 0:
            if (v.t == T_BIG) { Big *b = big_neg(vm, v.u.big); if (v.u.big->sign > 0) return v; return big_norm(b); }
            if (v.t == T_INT) { if (v.u.i == INT64_MIN) return big_norm(big_neg(vm, big_from_i64(vm, v.u.i))); return V_int(v.u.i < 0 ? -v.u.i : v.u.i); }
            return V_flt(fabs(v.u.f));
        case 1: return V_flt(sqrt(as_f(v)));
        case 2: return v.t != T_FLT ? v : to_int_checked(vm, floor(v.u.f));
        case 3: return v.t != T_FLT ? v : to_int_checked(vm, ceil(v.u.f));
        default: return v.t != T_FLT ? v : to_int_checked(vm, floor(v.u.f + 0.5));
    }
}
static Value nat_abs(VM *vm, Value *a, int n) { return m1(vm, a, n, "abs", 0); }
static Value nat_sqrt(VM *vm, Value *a, int n) { return m1(vm, a, n, "sqrt", 1); }
static Value nat_floor(VM *vm, Value *a, int n) { return m1(vm, a, n, "floor", 2); }
static Value nat_ceil(VM *vm, Value *a, int n) { return m1(vm, a, n, "ceil", 3); }
static Value minmax(VM *vm, Value *a, int n, int sign, const char *name) {
    Value *xs = a; int cnt = n; Value drained;
    if (n == 1 && a[0].t == T_STREAM) {   /* min(stream): поток сначала собирается в массив */
        Arr *r = arr_new(vm, 8); Value x; Iter *it = iter_new(vm, a[0], 0);
        while (iter_next(vm, it, &x)) arr_push(vm, r, x);
        drained = V_arr(r); a = &drained; xs = a;
    }
    if (n == 1 && a[0].t == T_ARR) { xs = AV(vm, a[0].u.a); cnt = a[0].u.a->n; }
    if (!cnt) return V_none();
    if (xs[0].t == T_STR) {   /* строки сравниваются по порядку символов */
        Value m = xs[0];
        for (int i = 1; i < cnt; i++) { if (xs[i].t != T_STR) rt(vm, 0, "%s: cannot compare string and %s", name, type_of(xs[i])); if (sign * order_vals(vm, xs[i], m) > 0) m = xs[i]; }
        return m;
    }
    for (int i = 0; i < cnt; i++) if (!is_num(xs[i])) rt(vm, 0, "%s: expected number, got %s", name, type_of(xs[i]));
    Value m = xs[0];
    for (int i = 1; i < cnt; i++) {
        int c = (xs[i].t == T_DEC || m.t == T_DEC) ? dec_cmp_values(xs[i], m) : (xs[i].t == T_INT && m.t == T_INT) ? (xs[i].u.i < m.u.i ? -1 : xs[i].u.i > m.u.i ? 1 : 0) : (xs[i].t != T_FLT && m.t != T_FLT) ? big_cmp(vm, xs[i], m) : (as_f(xs[i]) < as_f(m) ? -1 : as_f(xs[i]) > as_f(m) ? 1 : 0);
        if (sign * c > 0) m = xs[i];
    }
    return m;
}
static Value nat_min(VM *vm, Value *a, int n) { return minmax(vm, a, n, -1, "min"); }
static Value nat_max(VM *vm, Value *a, int n) { return minmax(vm, a, n, 1, "max"); }
static Value nat_div(VM *vm, Value *a, int n) {
    if (n != 2 || !is_num(a[0]) || !is_num(a[1])) rt(vm, 0, "div(a, b) requires two numbers");
    if ((a[0].t == T_BIG || a[1].t == T_BIG) && a[0].t != T_FLT && a[1].t != T_FLT) return big_arith(vm, 5, a[0], a[1], 0);
    if (a[0].t == T_INT && a[1].t == T_INT) {
        int64_t x = a[0].u.i, y = a[1].u.i;
        if (y == 0) return V_err(vm, "division by zero");
        if (y == -1) { if (x == INT64_MIN) return big_norm(big_neg(vm, big_from_i64(vm, x))); return V_int(-x); }
        int64_t q = x / y; if ((x % y != 0) && ((x < 0) != (y < 0))) q -= 1;
        return V_int(q);
    }
    if (as_f(a[1]) == 0) return V_err(vm, "division by zero");
    return to_int_checked(vm, floor(as_f(a[0]) / as_f(a[1])));
}
static Str *trim_str(VM *vm, Str *s) {
    int a = 0, b = s->len;
    while (a < b && isspace((unsigned char)s->s[a])) a++;
    while (b > a && isspace((unsigned char)s->s[b - 1])) b--;
    return mkstr(vm, s->s + a, b - a);
}
static Value parse_int_str(VM *vm, Str *s0) {
    Str *s = trim_str(vm, s0); int i = 0;
    if (i < s->len && (s->s[i] == '+' || s->s[i] == '-')) i++;
    int ok = i < s->len;
    for (int j = i; j < s->len; j++) if (!isdigit((unsigned char)s->s[j])) ok = 0;
    if (!ok) { char m[300]; snprintf(m, sizeof m, "\"%.200s\" is not a valid int", s0->s); return V_err(vm, m); }
    if (s->len - i > 18) return big_parse(vm, s->s + i, s->len - i, s->s[0] == '-');
    return V_int((int64_t)strtoll(cz(vm, s), NULL, 10));
}
static Value parse_flt_str(VM *vm, Str *s0) {
    Str *s = trim_str(vm, s0); int i = 0, dig = 0, dot = 0, ok = 1;
    if (i < s->len && (s->s[i] == '+' || s->s[i] == '-')) i++;
    for (; i < s->len; i++) { if (isdigit((unsigned char)s->s[i])) dig++; else if (s->s[i] == '.' && !dot) dot = 1; else ok = 0; }
    if (!ok || !dig) { char m[300]; snprintf(m, sizeof m, "\"%.200s\" is not a valid float", s0->s); return V_err(vm, m); }
    if (vm->prec > 0) { Value d = dec_parse_str(vm, s->s, s->len); if (d.t == T_DEC) return d; }
    return V_flt(strtod(cz(vm, s), NULL));
}
static Value parse_int_base(VM *vm, Str *s0, Value bv);
static Value nat_int(VM *vm, Value *a, int n) {
    if (n < 1) rt(vm, 0, "int(): missing argument");
    Value v = a[0];
    if (v.t == T_INT) return v;
    if (v.t == T_FLT) return to_int_checked(vm, trunc(v.u.f));
    if (v.t == T_DEC) return dec_to_int(vm, v, 2);
    if (v.t == T_STR) return n > 1 ? parse_int_base(vm, v.u.s, a[1]) : parse_int_str(vm, v.u.s);
    if (v.t == T_BOOL) return V_int(v.u.b);
    rt(vm, 0, "int(): cannot convert %s", type_of(v));
    return V_none();
}
static Value nat_float(VM *vm, Value *a, int n) {
    if (n < 1) rt(vm, 0, "float(): missing argument");
    Value v = a[0];
    if (is_num(v)) { if (vm->prec > 0) { Value d = to_dec(vm, v); if (d.t == T_DEC) return d; } return V_flt(as_f(v)); }
    if (v.t == T_STR) return parse_flt_str(vm, v.u.s);
    rt(vm, 0, "float(): cannot convert %s", type_of(v));
    return V_none();
}
static uint64_t rng_next(VM *vm) { uint64_t x = vm->rng; x ^= x << 13; x ^= x >> 7; x ^= x << 17; vm->rng = x; return x; }
static Value nat_random(VM *vm, Value *a, int n) {
    if (n) {   /* rand(a, b): целое от a до b включительно */
        if (n != 2) rt(vm, vm->curline, "rand() gives a float from 0 to 1, rand(a, b) an int from a to b");
        coerce_int(&a[0]); coerce_int(&a[1]);
        if (a[0].t != T_INT || a[1].t != T_INT) rt(vm, vm->curline, "rand(a, b): a and b must be ints");
        if (a[0].u.i > a[1].u.i) rt(vm, vm->curline, "rand(a, b): a must not be greater than b");
        uint64_t span = (uint64_t)a[1].u.i - (uint64_t)a[0].u.i + 1, x;
        if (!span) return V_int((int64_t)rng_next(vm));
        uint64_t lim = UINT64_MAX - UINT64_MAX % span;
        do x = rng_next(vm); while (x >= lim);
        return V_int((int64_t)((uint64_t)a[0].u.i + x % span));
    }
    uint64_t x = rng_next(vm);
    return V_flt((double)(x >> 11) / 9007199254740992.0);
}
static int read_line(VM *vm, Str **out) {
    if (vm->wid) rt(vm, vm->curline, "request.* cannot be used inside ::par");
    if (!vm->in) return 0;
    if (vm->inrdy) {   /* пока ввода нет, а другие задачи живы — отдаём им время (time.wait в фоне не замирает) */
        for (;;) {
            int others = 0;
            for (int i = 0; i < vm->ntasks; i++) { Task *t = vm->tasks[i]; if (!t->done && t != vm->curtask && t != vm->mainTask) others = 1; }
            if (!others || vm->inrdy(vm->inrdyud)) break;
            wait_ms(vm, 20);
        }
    }
    /* строка любой длины: fgets-подобный обратный вызов отдаёт куски по <=64 КБ, склеиваем до '\n' */
    char sbuf[65536]; char *buf = sbuf; size_t cap = sizeof sbuf, len = 0; int got = 0;
    for (;;) {
        int k = vm->in(buf + len, cap - len, vm->inud);
        if (k < 0) break;
        got = 1;
        if ((size_t)k > cap - len) k = (int)(cap - len);
        len += (size_t)k;
        if (k == 0 || buf[len - 1] == '\n') break;
        if (len + 1 >= cap) {
            size_t nc = cap * 2; char *nb = (char *)malloc(nc);
            if (!nb) break;
            memcpy(nb, buf, len); if (buf != sbuf) free(buf);
            buf = nb; cap = nc;
        }
    }
    if (!got) { if (buf != sbuf) free(buf); return 0; }
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) len--;
    *out = mkstr(vm, buf, (int)len);
    if (buf != sbuf) free(buf);
    return 1;
}
static Value nat_req_line(VM *vm, Value *a, int n) { (void)a; (void)n; Str *s; return read_line(vm, &s) ? V_str(s) : V_none(); }
/* виды потоков */
static Value mk_stream(VM *vm, int kind, Value up, Value f, int line, int stateful, int arrchain);
static Value req_one(VM *vm, int word) {
    Str *s; if (!read_line(vm, &s)) return V_none();
    return word ? V_str(trim_str(vm, s)) : parse_int_str(vm, s);
}
static Value req_many(VM *vm, Value *a, int n, int word) {
    if (n == 0) return req_one(vm, word);
    if (a[0].t != T_INT || a[0].u.i < 0) rt(vm, 0, "request.%s(n): n must be a non-negative integer", word ? "word" : "int");
    Arr *r = arr_new(vm, 8);
    for (int64_t i = 0; i < a[0].u.i; i++) { Value v = req_one(vm, word); if (v.t == T_NONE) break; arr_push(vm, r, v); }
    return V_arr(r);
}
static Value nat_sys_env(VM *vm, Value *a, int n) {
    if (n != 1 || a[0].t != T_STR) rt(vm, 0, "system.env(name) needs a string");
    if (vm->sandbox) return V_none();
    const char *e = getenv(a[0].u.s->s);
    return e ? V_str(mkstr(vm, e, (int)strlen(e))) : V_none();
}
static Value nat_req_word(VM *vm, Value *a, int n) { return req_many(vm, a, n, 1); }
static Value nat_req_int(VM *vm, Value *a, int n) { return req_many(vm, a, n, 0); }
static Value nat_req_lines(VM *vm, Value *a, int n) { (void)a; (void)n; return mk_stream(vm, SK_LINES, V_none(), V_none(), 0, 1, 0); }
static Value nat_req_words(VM *vm, Value *a, int n) { (void)a; (void)n; return mk_stream(vm, SK_WORDS, V_none(), V_none(), 0, 1, 0); }
static Value nat_req_ints(VM *vm, Value *a, int n) { (void)a; (void)n; return mk_stream(vm, SK_INTS, V_none(), V_none(), 0, 1, 0); }


/* ---------------------------------------------------------------- математика и текст */
static Value nat_round2(VM *vm, Value *a, int n) {
    if (n < 2) return m1(vm, a, n, "round", 4);
    if (a[0].t == T_DEC) {
        if (a[1].t != T_INT || a[1].u.i < 0 || a[1].u.i > 1000) rt(vm, 0, "round(x, n): n must be an int in 0..1000");
        return dec_round_to(vm, a[0], (int)a[1].u.i);
    }
    if (!is_num(a[0]) || a[1].t != T_INT || a[1].u.i < 0 || a[1].u.i > 15) rt(vm, 0, "round(x, n): x must be a number and n an int in 0..15");
    if (a[0].t != T_FLT) return a[0];
    double x = a[0].u.f, p = pow(10, (double)a[1].u.i);
    if (!isfinite(x)) return a[0];
    double r = floor(fabs(x) * p + 0.5) / p;
    return V_flt(x < 0 ? -r : (x > 0 ? r : x));
}
#define MATHF(NAME, EXPR) static Value nat_##NAME(VM *vm, Value *a, int n) { \
    if (n != 1 || !is_num(a[0])) rt(vm, 0, #NAME ": expected one number, got %s", n == 1 ? type_of(a[0]) : "wrong argument count"); \
    double x = as_f(a[0]); return V_flt(EXPR); }
MATHF(sin, sin(x)) MATHF(cos, cos(x)) MATHF(tan, tan(x)) MATHF(atan, atan(x)) MATHF(asin, asin(x)) MATHF(acos, acos(x)) MATHF(exp, exp(x)) MATHF(log2, log2(x)) MATHF(log10, log10(x))
static Value nat_log(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || !is_num(a[0]) || (n == 2 && !is_num(a[1]))) rt(vm, 0, "log(x) or log(x, base) requires numbers");
    return V_flt(n == 1 ? log(as_f(a[0])) : log(as_f(a[0])) / log(as_f(a[1])));
}
static Value nat_atan2(VM *vm, Value *a, int n) {
    if (n != 2 || !is_num(a[0]) || !is_num(a[1])) rt(vm, 0, "atan2(y, x) requires two numbers");
    return V_flt(atan2(as_f(a[0]), as_f(a[1])));
}
static int is_intv(Value v) { return v.t == T_INT || v.t == T_BIG; }
static Value nat_pow(VM *vm, Value *a, int n) {
    if ((n != 2 && n != 3) || !is_num(a[0]) || !is_num(a[1]) || (n == 3 && !is_num(a[2]))) rt(vm, 0, "pow(a, b) or pow(a, b, mod) requires numbers");
    if (n == 2) return arith(vm, OP_POW, a[0], a[1], 0);
    if (!is_intv(a[0]) || !is_intv(a[1]) || !is_intv(a[2])) rt(vm, 0, "pow(a, b, mod) requires ints");
    if (a[0].t != T_INT || a[1].t != T_INT || a[2].t != T_INT) {
        /* числа длиннее 64 бит: возведение по битам показателя на больших числах, память каждого шага освобождается */
        Value mv = a[2];
        if (mv.t == T_INT ? mv.u.i == 0 : 0) return V_err(vm, "division by zero");
        if (big_cmp(vm, mv, V_int(0)) <= 0) rt(vm, 0, "pow(a, b, mod): mod must be positive for integers beyond 64 bits");
        if (big_cmp(vm, a[1], V_int(0)) < 0) rt(vm, 0, "pow(a, b, mod): b must be >= 0");
        Value base = arith(vm, OP_MOD, a[0], mv, 0), res = V_int(1), e = a[1];
        int mk = only_task(vm) ? mk_push(vm) : 0;
        while (big_cmp(vm, e, V_int(0)) > 0) {
            Value odd = arith(vm, OP_MOD, e, V_int(2), 0);
            if (odd.u.i == 1) res = arith(vm, OP_MOD, arith(vm, OP_MUL, res, base, 0), mv, 0);
            { Value da[2]; da[0] = e; da[1] = V_int(2); e = nat_div(vm, da, 2); }
            base = arith(vm, OP_MOD, arith(vm, OP_MUL, base, base, 0), mv, 0);
            if (mk) mk_cycle3(vm, &res, &base, &e);
        }
        if (mk) mk_pop_keep(vm, &res);
        return arith(vm, OP_MOD, res, mv, 0);
    }
    int64_t m = a[2].u.i, e = a[1].u.i;
    if (m == 0) return V_err(vm, "division by zero");
    if (e < 0) rt(vm, 0, "pow(a, b, mod): b must be >= 0");
    __int128 mm = m, b = ((__int128)a[0].u.i % mm + mm) % mm, r = 1;
    while (e > 0) { if (e & 1) r = (r * b) % mm; e >>= 1; b = (b * b) % mm; }
    return V_int((int64_t)(((r % mm) + mm) % mm));
}
static int sgn_neg(VM *vm, Value v) { return v.t == T_BIG ? big_cmp(vm, v, V_int(0)) < 0 : v.u.i < 0; }
static Value gcd2(VM *vm, Value x, Value y) {
    if (sgn_neg(vm, x)) x = arith(vm, OP_MUL, x, V_int(-1), 0);
    if (sgn_neg(vm, y)) y = arith(vm, OP_MUL, y, V_int(-1), 0);
    while (!val_eq(y, V_int(0))) { Value t = arith(vm, OP_MOD, x, y, 0); x = y; y = t; }
    return x;
}
/* gcd/lcm: любое число аргументов (>= 1) или один массив целых */
static Value *gl_args(VM *vm, Value *a, int *n, const char *nm) {
    if (*n == 1 && a[0].t == T_ARR) { Arr *r = a[0].u.a; *n = r->n; a = (Value *)amalloc(vm, sizeof(Value) * (size_t)(r->n ? r->n : 1)); for (int i = 0; i < r->n; i++) a[i] = arr_at(r, i); }
    if (*n < 1) rt(vm, 0, "%s needs at least one int", nm);
    for (int i = 0; i < *n; i++) if (!is_intv(a[i])) rt(vm, 0, "%s requires ints", nm);
    return a;
}
/* factorial(n): листья — произведения подряд идущих чисел (< 1e18), дальше дерево произведений с умножением Карацубы */
typedef struct { uint32_t *d; int n; } BigBuf;
static Value nat_factorial(VM *vm, Value *a, int n) {
    if (n != 1 || a[0].t != T_INT) rt(vm, 0, "fact(n) requires an int");
    int64_t N = a[0].u.i;
    if (N < 0) return V_err(vm, "factorial of a negative number");
    if (N > 40000000) rt(vm, 0, "fact: n too large");
    if (N <= 20) { int64_t r = 1; for (int64_t k = 2; k <= N; k++) r *= k; return V_int(r); }
    size_t cap = (size_t)N / 2 + 8, cnt = 0;
    BigBuf *lv = (BigBuf *)malloc(sizeof(BigBuf) * cap);
    int64_t k = 2;
    while (k <= N) {
        uint64_t p = (uint64_t)k++;
        while (k <= N && p <= 1000000000000000000ull / (uint64_t)k) p *= (uint64_t)k++;
        BigBuf b; b.d = (uint32_t *)malloc(sizeof(uint32_t) * 3); b.n = 0;
        while (p) { b.d[b.n++] = (uint32_t)(p % BIG_BASE); p /= BIG_BASE; }
        lv[cnt++] = b;
    }
    while (cnt > 1) {
        size_t o = 0;
        for (size_t i = 0; i + 1 < cnt; i += 2) {
            BigBuf x = lv[i], y = lv[i + 1], r;
            r.n = x.n + y.n; r.d = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)(r.n + 1));
            if (x.n < KARA_TH || y.n < KARA_TH) { memset(r.d, 0, sizeof(uint32_t) * (size_t)(r.n + 1)); mag_school(r.d, x.d, x.n, y.d, y.n); }
            else kmul_rec(r.d, x.d, x.n, y.d, y.n);
            while (r.n > 0 && !r.d[r.n - 1]) r.n--;
            free(x.d); free(y.d); lv[o++] = r;
        }
        if (cnt & 1) lv[o++] = lv[cnt - 1];
        cnt = o;
    }
    Big *res = big_alloc(vm, lv[0].n); memcpy(res->d, lv[0].d, sizeof(uint32_t) * (size_t)lv[0].n);
    free(lv[0].d); free(lv);
    return big_norm(res);
}
static Value nat_gcd(VM *vm, Value *a, int n) {
    a = gl_args(vm, a, &n, "gcd");
    Value x = gcd2(vm, a[0], V_int(0));
    for (int i = 1; i < n; i++) x = gcd2(vm, x, a[i]);
    return x;
}
static Value nat_lcm(VM *vm, Value *a, int n) {
    a = gl_args(vm, a, &n, "lcm");
    Value x = a[0]; if (sgn_neg(vm, x)) x = arith(vm, OP_MUL, x, V_int(-1), 0);
    for (int i = 1; i < n; i++) {
        Value y = a[i]; if (sgn_neg(vm, y)) y = arith(vm, OP_MUL, y, V_int(-1), 0);
        if (val_eq(x, V_int(0)) || val_eq(y, V_int(0))) { x = V_int(0); continue; }
        Value g = gcd2(vm, x, y), p[2] = { x, g };
        Value q = nat_div(vm, p, 2);
        x = arith(vm, OP_MUL, q, y, 0);
    }
    return x;
}
static Value nat_divmod(VM *vm, Value *a, int n) {
    if (n != 2 || !is_intv(a[0]) || !is_intv(a[1])) rt(vm, 0, "divmod(a, b) requires two ints");
    Value q = nat_div(vm, a, 2);
    if (q.t == T_ERR) return q;
    Arr *r = arr_new(vm, 2); arr_push(vm, r, q); arr_push(vm, r, arith(vm, OP_MOD, a[0], a[1], 0));
    return V_arr(r);
}
static Value nat_ord(VM *vm, Value *a, int n) {
    if (n < 1 || a[0].t != T_STR || str_nchars(a[0].u.s) != 1) rt(vm, 0, "ord(c) requires a one-character string");
    int adv; return V_int((int64_t)u8_dec(a[0].u.s->s, &adv));
}
static Value nat_assert(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2) rt(vm, 0, "assert(cond, message): expected 1 or 2 arguments");
    if (a[0].t != T_BOOL) rt(vm, 0, "assert(cond): cond must be bool, got %s", type_of(a[0]));
    if (a[0].u.b) return V_none();
    if (n == 2) { Str *m = to_str(vm, a[1], 1); rt(vm, 0, "assertion failed: %s", m->s); }
    rt(vm, 0, "assertion failed");
    return V_none();
}
static Value nat_assert_eq(VM *vm, Value *a, int n) {
    if (n < 2 || n > 3) rt(vm, 0, "assert_eq(a, b, message): expected 2 or 3 arguments");
    if (val_eq(a[0], a[1])) return V_none();
    Str *l = to_str(vm, a[0], 0), *r = to_str(vm, a[1], 0);
    if (n == 3) { Str *m = to_str(vm, a[2], 1); rt(vm, 0, "assertion failed: %s (left: %s, right: %s)", m->s, l->s, r->s); }
    rt(vm, 0, "assertion failed: left: %s, right: %s", l->s, r->s);
    return V_none();
}
static Value nat_chr(VM *vm, Value *a, int n) {
    if (n < 1 || a[0].t != T_INT || a[0].u.i < 0 || a[0].u.i > 0x10FFFF || (a[0].u.i >= 0xD800 && a[0].u.i <= 0xDFFF)) rt(vm, 0, "chr(n) requires a valid code point");
    char buf[8]; int k = u8_enc((uint32_t)a[0].u.i, buf); return V_str(mkstr(vm, buf, k));
}
static Value pi_value(void) { return V_flt(3.141592653589793); }
static Value to_str_base(VM *vm, Value v, Value b, int line) {
    if (b.t != T_INT || b.u.i < 2 || b.u.i > 36) rt(vm, line, "to_string(base): base must be int in 2..36");
    if (v.t == T_BIG) rt(vm, line, "to_string(base) is not supported for integers beyond 64 bits");
    char buf[80]; int i = 79; buf[i] = 0; int neg = v.u.i < 0; uint64_t u = neg ? (uint64_t)0 - (uint64_t)v.u.i : (uint64_t)v.u.i;
    if (!u) buf[--i] = '0';
    while (u) { int d = (int)(u % (uint64_t)b.u.i); buf[--i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); u /= (uint64_t)b.u.i; }
    if (neg) buf[--i] = '-';
    return V_str(cstr(vm, buf + i));
}
static Value parse_int_base(VM *vm, Str *s0, Value bv) {
    if (bv.t != T_INT || bv.u.i < 2 || bv.u.i > 36) rt(vm, 0, "int(s, base): base must be int in 2..36");
    Str *s = trim_str(vm, s0); int i = 0, neg = 0, base = (int)bv.u.i;
    if (i < s->len && (s->s[i] == '+' || s->s[i] == '-')) { neg = s->s[i] == '-'; i++; }
    int ok = i < s->len; Value r = V_int(0);
    for (int j = i; ok && j < s->len; j++) {
        int c = tolower((unsigned char)s->s[j]), d = isdigit(c) ? c - '0' : (c >= 'a' && c <= 'z') ? c - 'a' + 10 : 99;
        if (d >= base) { ok = 0; break; }
        r = arith(vm, OP_ADD, arith(vm, OP_MUL, r, V_int(base), 0), V_int(d), 0);
    }
    if (!ok) { SB sb; sb_init(vm, &sb); sb_add(&sb, "\"", 1); sb_add(&sb, s0->s, s0->len); sb_add(&sb, "\" is not a valid int", 20); return V_err(vm, sb_str(&sb)->s); }
    return neg ? arith(vm, OP_MUL, r, V_int(-1), 0) : r;
}

static Value nat_sum(VM *vm, Value *a, int n);


/* ---------------------------------------------------------------- модули: from("name") */
static Mod *mod_find(VM *vm, const char *nm) {
    for (int i = 0; i < vm->nmods; i++) if (!strcmp(vm->mods[i].name->s, nm)) return &vm->mods[i];
    return NULL;
}
static Mod *mod_add(VM *vm, const char *nm, const char *src, size_t len) {
    if (vm->nmods == vm->capmods) {
        int nc = vm->capmods ? vm->capmods * 2 : 8;
        Mod *nm2 = (Mod *)amalloc(vm, sizeof(Mod) * (size_t)nc);
        if (vm->nmods) memcpy(nm2, vm->mods, sizeof(Mod) * (size_t)vm->nmods);
        vm->mods = nm2; vm->capmods = nc;
    }
    Mod *m = &vm->mods[vm->nmods++];
    m->name = mkstr(vm, nm, (int)strlen(nm));
    m->src = (char *)amalloc(vm, len + 1); memcpy(m->src, src, len); m->src[len] = 0;
    m->exp = NULL; m->state = 0;
    return m;
}
static Mod *mod_from_file(VM *vm, const char *nm) {
    static const char *ext[] = { ".prism", ".pr", NULL };
    if (strchr(nm, '/') || strchr(nm, '\\') || strstr(nm, "..")) return NULL;
    for (int d = 0; d < 2; d++) {
        if (d == 0 && !vm->moddir) continue;
        for (int e = 0; ext[e]; e++) {
            char path[1024];
            if (d == 0) snprintf(path, sizeof path, "%s/%s%s", vm->moddir, nm, ext[e]);
            else snprintf(path, sizeof path, "%s%s", nm, ext[e]);
            FILE *f = fopen(path, "rb");
            if (!f) continue;
            size_t cap = 4096, len = 0; char *b = (char *)malloc(cap);
            for (;;) {
                size_t k = fread(b + len, 1, cap - len, f); len += k;
                if (len < cap) break;
                cap *= 2; b = (char *)realloc(b, cap);
            }
            fclose(f);
            Mod *m = mod_add(vm, nm, b, len); free(b);
            return m;
        }
    }
    return NULL;
}
static Value nat_from(VM *vm, Value *a, int n) {
    esc_all(vm);
    if (vm->wid) rt(vm, vm->curline, "from() cannot be used inside ::par");
    if (n != 1 || a[0].t != T_STR) rt(vm, 0, "from(name) requires a string module name");
    char nm[256]; snprintf(nm, sizeof nm, "%s", a[0].u.s->s);
    size_t L = strlen(nm);
    if (L > 6 && !strcmp(nm + L - 6, ".prism")) nm[L - 6] = 0;
    else if (L > 3 && !strcmp(nm + L - 3, ".pr")) nm[L - 3] = 0;
    Mod *m = mod_find(vm, nm);
    if (!m) m = mod_from_file(vm, nm);
    if (!m) m = mod_native(vm, nm);
    if (!m) {
        SB sb; sb_init(vm, &sb);
        for (int i = 0; i < vm->nmods; i++) { if (i) sb_cs(&sb, ", "); sb_cs(&sb, vm->mods[i].name->s); }
        rt(vm, vm->curline, "module \"%s\" not found (available: %s)", nm, sb.b ? sb.b : "");
    }
    if (m->state == 2) return V_obj(m->exp);
    if (m->state == 1) rt(vm, vm->curline, "circular import of module \"%s\"", nm);
    m->state = 1;
    Env *env = env_new(vm, vm->globals, 0);
    int save_hw = vm->prog_hw;
    jmp_buf jb, *saved = vm->jbp;
    vm->jbp = &jb;
    if (setjmp(jb)) {
        vm->jbp = saved;
        m->state = 0;
        char tmp[sizeof vm->err]; const char *e = vm->err; const char *at = strstr(e, " (line ");
        if (!at) at = strchr(e, ':');
        if (at && !strstr(e, " in module \"")) {
            int pre = (int)(at - e);
            snprintf(tmp, sizeof tmp, "%.*s in module \"%s\"%s", pre, e, nm, at);
            memcpy(vm->err, tmp, sizeof vm->err);
        }
        longjmp(*vm->jbp, 1);
    }
    int pn = 0;
    Node **prog = parse_program(vm, m->src, (int)strlen(m->src), &pn);
    vm->prog_hw = save_hw;
    exec_block(vm, prog, pn, env);
    if (vm->ctl == 3) vm->ctl = 0;
    vm->jbp = saved;
    Obj *o = obj_new(vm);
    for (int i = 0; i < env->n; i++) if (env->vars[i].name->s[0] != '_') obj_set(vm, o, env->vars[i].name, env->vars[i].v);
    m->exp = o; m->state = 2;
    return V_obj(o);
}

static int reg_nat(VM *vm, const char *name, NatFn fn) {
    int id = NNATS;
    for (int i = 0; i < NNATS; i++) if (NATNAMES[i] && !strcmp(NATNAMES[i], name) && NATS[i] == fn) return i;
    if (NNATS >= MAX_NATS) return 0;
    NATS[NNATS] = fn; NATNAMES[NNATS] = name; NNATS++;
    (void)vm;
    return id;
}
static Value nat_dec(VM *vm, Value *a, int n) {   /* dec(x) / dec(x, digits) */
    if (n < 1 || n > 2) rt(vm, 0, "dec(x) or dec(x, digits) takes one or two arguments");
    Value d;
    if (a[0].t == T_STR) {
        d = dec_parse_str(vm, a[0].u.s->s, a[0].u.s->len);
        if (d.t != T_DEC) { char m[300]; snprintf(m, sizeof m, "\"%.200s\" is not a valid number", a[0].u.s->s); return V_err(vm, m); }
    } else if (is_num(a[0]) || a[0].t == T_BOOL) d = to_dec(vm, a[0]);
    else rt(vm, 0, "dec(): cannot convert %s", type_of(a[0]));
    if (d.t != T_DEC) return d;
    if (n == 2) {
        if (a[1].t != T_INT || a[1].u.i < 0 || a[1].u.i > 1000) rt(vm, 0, "dec(x, digits): digits must be an int in 0..1000");
        d = dec_round_to(vm, d, (int)a[1].u.i);
    }
    return d;
}
static Value nat_precision(VM *vm, Value *a, int n) {   /* precision(n) — знаков после запятой у всех дробных; 0 — double; precision() — текущее */
    if (n == 0) return V_int(vm->prec);
    if (n != 1 || a[0].t != T_INT || a[0].u.i < 0 || a[0].u.i > 1000) rt(vm, 0, "prec(n): n must be an int in 0..1000");
    vm->prec = (int)a[0].u.i; return V_none();
}
static void setup_globals(VM *vm) {
    Env *g = vm->globals;
    static const struct { const char *n; NatFn f; } T[] = {
        {"dbg", nat_dbg}, {"bytes", nat_bytes}, {"unhex", nat_hex_decode}, {"unb64", nat_base64_decode}, {"bytes_from_int", nat_bytes_from_int}, {"doc", nat_doc}, {"put", nat_put}, {"putln", nat_putln}, {"range", nat_range}, {"crange", nat_crange}, {"desc", nat_desc}, {"#", nat_len}, {"num", nat_num}, {"str", nat_str}, {"type", nat_type}, {"error", nat_error},
        {"abs", nat_abs}, {"sqrt", nat_sqrt}, {"floor", nat_floor}, {"ceil", nat_ceil}, {"round", nat_round2},
        {"min", nat_min}, {"max", nat_max}, {"div", nat_div}, {"int", nat_int}, {"float", nat_float}, {"dec", nat_dec}, {"prec", nat_precision}, {"rand", nat_random},
        {"sin", nat_sin}, {"cos", nat_cos}, {"tan", nat_tan}, {"atan", nat_atan}, {"asin", nat_asin}, {"acos", nat_acos}, {"exp", nat_exp}, {"log2", nat_log2}, {"log10", nat_log10}, {"log", nat_log},
        {"atan2", nat_atan2}, {"pow", nat_pow}, {"gcd", nat_gcd}, {"fact", nat_factorial}, {"lcm", nat_lcm}, {"divmod", nat_divmod}, {"sum", nat_sum}, {"from", nat_from}, {"ord", nat_ord}, {"chr", nat_chr}, {"assert", nat_assert}, {"assert_eq", nat_assert_eq}, {NULL, NULL}};
    for (int i = 0; T[i].n; i++) env_def(vm, g, S(vm, T[i].n), V_nat(reg_nat(vm, T[i].n, T[i].f)), 0);
    (void)ascii1(0);
    Obj *rq = obj_new(vm);
    obj_set(vm, rq, S(vm, "line"), V_nat(reg_nat(vm, "line", nat_req_line)));
    obj_set(vm, rq, S(vm, "lines"), V_nat(reg_nat(vm, "lines", nat_req_lines)));
    obj_set(vm, rq, S(vm, "words"), V_nat(reg_nat(vm, "words", nat_req_words)));
    obj_set(vm, rq, S(vm, "ints"), V_nat(reg_nat(vm, "ints", nat_req_ints)));
    obj_set(vm, rq, S(vm, "int"), V_nat(reg_nat(vm, "req.int", nat_req_int)));
    obj_set(vm, rq, S(vm, "word"), V_nat(reg_nat(vm, "req.word", nat_req_word)));
    env_def(vm, g, S(vm, "request"), V_obj(rq), 0);
    env_def(vm, g, S(vm, "req"), V_obj(rq), 0);
    {
        Obj *so = obj_new(vm); vm->sysobj = so;
        obj_set(vm, so, S(vm, "version"), V_str(mkstr(vm, PRISM_VERSION, (int)strlen(PRISM_VERSION))));
        obj_set(vm, so, S(vm, "engine"), V_str(S(vm, "c")));
#if defined(_WIN32)
        obj_set(vm, so, S(vm, "os"), V_str(S(vm, "windows")));
#elif defined(__APPLE__)
        obj_set(vm, so, S(vm, "os"), V_str(S(vm, "macos")));
#elif defined(__linux__)
        obj_set(vm, so, S(vm, "os"), V_str(S(vm, "linux")));
#else
        obj_set(vm, so, S(vm, "os"), V_str(S(vm, "unknown")));
#endif
        obj_set(vm, so, S(vm, "sandbox"), V_bool(vm->sandbox));
        { const char *tm = getenv("PRISM_TEST"); obj_set(vm, so, S(vm, "testing"), V_bool(tm && *tm == '1')); }
        obj_set(vm, so, S(vm, "env"), V_nat(reg_nat(vm, "env", nat_sys_env)));
        env_def(vm, g, S(vm, "system"), V_obj(so), 0);
    }
    env_def(vm, g, S(vm, "pi"), pi_value(), 0);
    setup_time(vm);
    setup_io(vm);
}

/* ---------------------------------------------------------------- вызов функций-значений из методов */
static Value call1(VM *vm, Value f, Value x, int line) {
    Value a[1]; a[0] = x;
    if (f.t == T_FN && x.t == T_ARR && f.u.fn->ncl == 1 && f.u.fn->cl[0].np >= 2 && f.u.fn->cl[0].np == x.u.a->n) {   /* (a, b) -> … над элементом-парой: массив раскладывается по параметрам */
        int np = f.u.fn->cl[0].np; Value sp[16]; if (np <= 16) { for (int i = 0; i < np; i++) sp[i] = arr_at(x.u.a, i); return call_fn(vm, f, sp, np, 0, line, NULL); }
    }
    return call_fn(vm, f, a, 1, 0, line, NULL);
}
static int pred(VM *vm, Value f, Value x, int line) {
    Value r = call1(vm, f, x, line);
    if (r.t != T_BOOL) {
        SB sb; sb_init(vm, &sb); repr_to(&sb, r, 0);
        rt(vm, line, "predicate must return bool, got %s %s", type_of(r), sb.b ? sb.b : "");
    }
    return r.u.b;
}
static Value nat_sum(VM *vm, Value *a, int n) {
    if (n != 1 || (a[0].t != T_ARR && a[0].t != T_STREAM)) rt(vm, 0, "sum(xs) requires an array or stream, got %s", n == 1 ? type_of(a[0]) : "wrong argument count");
    Value s = V_int(0), x; Iter *it = iter_new(vm, a[0], 0);
    while (iter_next(vm, it, &x)) s = add_values(vm, s, x, 0);
    return s;
}
/* поразрядная сортировка (LSD, по байту) для ключей из одних int или одних float: устойчива, результат тот же, что у слияния.
   -0.0 и NaN сюда не берём: для них порядок бит не совпадает со сравнением чисел. */
#define RADIX_MIN 128
static inline int radix_enc(Value x, int t, uint64_t *out) {
    if ((int)x.t != t) return 0;
    if (t == T_INT) { *out = (uint64_t)x.u.i ^ (1ULL << 63); return 1; }
    uint64_t b; memcpy(&b, &x.u.f, 8);
    if (x.u.f != x.u.f || b == (1ULL << 63)) return 0;
    *out = (b >> 63) ? ~b : b | (1ULL << 63); return 1;
}
static inline Value radix_dec(uint64_t k, int t) {
    if (t == T_INT) return V_int((int64_t)(k ^ (1ULL << 63)));
    uint64_t b = (k >> 63) ? k ^ (1ULL << 63) : ~k; double f; memcpy(&f, &b, 8); return V_flt(f);
}
/* k[n] и (если ix не NULL) индексы; t* — рабочие буферы. После вызова *pk и *pix указывают на результат. */
static void radix_run(uint64_t **pk, uint64_t *tk, uint32_t **pix, uint32_t *tix, int n) {
    static const int NB = 8;
    size_t c[8][256]; memset(c, 0, sizeof c);
    uint64_t *k = *pk; uint32_t *ix = pix ? *pix : NULL;
    for (int i = 0; i < n; i++) { uint64_t x = k[i]; for (int b = 0; b < NB; b++) c[b][(x >> (8 * b)) & 255]++; }
    for (int b = 0; b < NB; b++) {
        if (c[b][(k[0] >> (8 * b)) & 255] == (size_t)n) continue;   /* байт у всех одинаков */
        size_t pos = 0; for (int j = 0; j < 256; j++) { size_t m = c[b][j]; c[b][j] = pos; pos += m; }
        if (ix) { for (int i = 0; i < n; i++) { size_t d = c[b][(k[i] >> (8 * b)) & 255]++; tk[d] = k[i]; tix[d] = ix[i]; } uint32_t *w = ix; ix = tix; tix = w; }
        else for (int i = 0; i < n; i++) tk[c[b][(k[i] >> (8 * b)) & 255]++] = k[i];
        uint64_t *w = k; k = tk; tk = w;
    }
    *pk = k; if (pix) *pix = ix;
}
/* массив чисел без ключа: читаем на месте (компактный исходный массив не разворачивается). NULL — не подходит */
static Arr *radix_plain(VM *vm, Arr *src) {
    int n = src->n; if (n < RADIX_MIN) return NULL;
    int t = arr_at(src, 0).t; if (t != T_INT && t != T_FLT) return NULL;
    uint64_t *m = (uint64_t *)malloc(sizeof(uint64_t) * 2 * (size_t)n); if (!m) return NULL;
    uint64_t *k = m;
    for (int i = 0; i < n; i++) if (!radix_enc(arr_at(src, i), t, &k[i])) { free(m); return NULL; }
    radix_run(&k, m + n, NULL, NULL, n);
    Arr *r = arr_new(vm, n);   /* может не хватить памяти: тогда ошибка, а m освободится вместе с процессом */
    for (int i = 0; i < n; i++) arr_push(vm, r, radix_dec(k[i], t));
    free(m); return r;
}
static Value sort_arr(VM *vm, Arr *src, Value key, int haskey, int line) {
    /* ключ считается один раз на элемент (а не дважды на каждое сравнение); сортировка слиянием устойчива */
    int n = src->n;
    if (!haskey) { Arr *r = radix_plain(vm, src); if (r) return V_arr(r); }
    Value *v = (Value *)amalloc(vm, sizeof(Value) * (size_t)(n + 1)), *ks = v;
    memcpy(v, AV(vm, src), sizeof(Value) * (size_t)n);
    if (haskey) { ks = (Value *)amalloc(vm, sizeof(Value) * (size_t)(n + 1)); for (int i = 0; i < n; i++) ks[i] = call1(vm, key, v[i], line); }
    int *a = (int *)amalloc(vm, sizeof(int) * (size_t)(n + 1)), *b = (int *)amalloc(vm, sizeof(int) * (size_t)(n + 1));
    int allint = 1, allstr = 1;
    for (int i = 0; i < n; i++) { a[i] = i; if (ks[i].t != T_INT) allint = 0; if (ks[i].t != T_STR) allstr = 0; }
    uint64_t *pref = NULL;   /* строки: первые 8 байт как число (big-endian) — большинство сравнений решается без обращения к памяти строки */
    if (allstr && n > 1) {
        pref = (uint64_t *)amalloc(vm, sizeof(uint64_t) * (size_t)(n + 1));
        for (int i = 0; i < n; i++) { Str *st = ks[i].u.s; uint64_t x = 0; int l = st->len < 8 ? st->len : 8; for (int j = 0; j < l; j++) x |= (uint64_t)(unsigned char)st->s[j] << (56 - 8 * j); pref[i] = x; }
    }
    if (haskey && n >= RADIX_MIN && (ks[0].t == T_INT || ks[0].t == T_FLT)) {   /* sort(ключ) с числовыми ключами */
        int t = ks[0].t, ok = 1;
        uint64_t *km = (uint64_t *)malloc(sizeof(uint64_t) * 2 * (size_t)n); uint32_t *im = (uint32_t *)malloc(sizeof(uint32_t) * 2 * (size_t)n);
        if (km && im) {
            uint64_t *k = km; uint32_t *ix = im;
            for (int i = 0; i < n && ok; i++) { ix[i] = (uint32_t)i; ok = radix_enc(ks[i], t, &k[i]); }
            if (ok) {
                radix_run(&k, km + n, &ix, im + n, n);
                Arr *r = arr_new(vm, n);
                for (int i = 0; i < n; i++) arr_push(vm, r, v[ix[i]]);
                free(km); free(im); return V_arr(r);
            }
        }
        free(km); free(im);
    }
    for (int w = 1; w < n; w *= 2) {
        for (int i = 0; i < n; i += 2 * w) {
            int m = i + w < n ? i + w : n, e = i + 2 * w < n ? i + 2 * w : n, p = i, q = m, k = i;
            if (allint) {
                while (p < m && q < e) b[k++] = ks[a[q]].u.i < ks[a[p]].u.i ? a[q++] : a[p++];
            } else if (pref) {
                while (p < m && q < e) {
                    int x = a[q], y = a[p]; int lt;   /* строка x строго меньше y? */
                    if (pref[x] != pref[y]) lt = pref[x] < pref[y];
                    else { Str *sx = ks[x].u.s, *sy = ks[y].u.s; if (sx->len <= 8 && sy->len <= 8) lt = sx->len < sy->len; else lt = order_vals(vm, ks[x], ks[y]) < 0; }
                    b[k++] = lt ? a[q++] : a[p++];
                }
            } else {
                while (p < m && q < e) {
                    int c = order_vals(vm, ks[a[q]], ks[a[p]]);
                    if (c == 2) rt(vm, line, "cannot compare %s and %s while sorting", type_of(ks[a[q]]), type_of(ks[a[p]]));
                    b[k++] = c < 0 ? a[q++] : a[p++];
                }
            }
            while (p < m) b[k++] = a[p++];
            while (q < e) b[k++] = a[q++];
        }
        int *t = a; a = b; b = t;
    }
    Arr *r = arr_new(vm, n);
    for (int i = 0; i < n; i++) arr_push(vm, r, v[a[i]]);
    return V_arr(r);
}

/* ---------------------------------------------------------------- потоки (ленивые, поэлементные) */
struct Stream { int kind, line, stateful, arrchain, hasE; Value up, f, other; int64_t k, s, e, st; };
/* вызов лямбды с одним параметром и выражением в теле; окружение переиспользуется между элементами */
static void call1r_prep(Iter *it) {
    if (!it->fk) {   /* один раз на итератор: подходит ли лямбда под быстрый путь */
        it->fk = 2;
        Value fv = it->f;
        if (fv.t == T_FN) {
            Fn *f = fv.u.fn;
            if (!f->multi && !f->target && !f->cl[0].async) {
                Clause *c = &f->cl[0];
                if (!c->simple) clause_classify(c);
                if (c->simple == 1 && c->np == 1 && !c->isBlock) { it->fc = c; it->fenv = f->env; it->fk = 1; }
            }
        }
    }
}
static Value call1r(VM *vm, Iter *it, Value x) {
    call1r_prep(it);
    if (it->fk == 1) {
        Clause *c = it->fc;
        Env *env = it->renv; it->renv = NULL;
        if (!env || env->captured || env->parent != it->fenv) env = env_new(vm, it->fenv, 0);
        else { for (int q = env->vars != env->inl ? 0 : 1; q < env->n; q++) env->vars[q].name->ep++; env->n = 1; if (env->vars != env->inl) { env->vars = env->inl; env->cap = 6; } }
        Var *v0 = &env->inl[0]; v0->name = c->params[0]->name; MARK_MUT(v0->name); v0->v = x; v0->mut = 1; v0->param = 1; v0->frozen = 0; v0->w = 0;
        env->n = 1;
        if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
        vm->inl = 0;
        Value r = ev(vm, c->expr, env);
        vm->depth--;
        it->renv = env;
        return r;
    }
    return call1(vm, it->f, x, it->line);
}
static int predr(VM *vm, Iter *it, Value x) {
    /* окружение для быстрого пути создаётся ДО отметки арены: иначе mk_pop освободит его, а it->renv останется висеть (падало на предикатах с большими числами) */
    call1r_prep(it);
    if (it->fk == 1 && !it->renv) it->renv = env_new(vm, it->fenv, 0);
    int mk = mk_push(vm);
    Value r = call1r(vm, it, x);
    if (mk) mk_pop(vm);   /* результат — bool, мусор предиката освобождается */
    if (vm->ctl) return 0;   /* next/stop внутри предиката: обрабатывает вызывающий */
    if (r.t != T_BOOL) {
        SB sb; sb_init(vm, &sb); repr_to(&sb, r, 0);
        rt(vm, it->line, "predicate must return bool, got %s %s", type_of(r), sb.b ? sb.b : "");
    }
    return r.u.b;
}


static Value mk_stream(VM *vm, int kind, Value up, Value f, int line, int stateful, int arrchain) {
    Stream *s = (Stream *)amalloc(vm, sizeof(Stream));
    s->kind = kind; s->up = up; s->f = f; s->line = line; s->stateful = stateful; s->arrchain = arrchain; s->hasE = 1;
    s->other = V_none();
    Value v = V_none(); v.t = T_STREAM; v.u.sm = s; return v;
}
static Value mk_range(VM *vm, int64_t s, int64_t e, int64_t st, int hasE) {
    Value v = mk_stream(vm, SK_RANGE, V_none(), V_none(), 0, 0, 0);
    v.u.sm->s = s; v.u.sm->e = e; v.u.sm->st = st; v.u.sm->hasE = hasE; return v;
}
static Value mk_brange(VM *vm, Value lo, Value hi, int64_t st, int hasE) {
    Value v = mk_stream(vm, SK_BRANGE, V_none(), hi, 0, 0, 0);
    v.u.sm->other = lo; v.u.sm->st = st; v.u.sm->hasE = hasE; return v;
}
static Value brange_len(VM *vm, Value v) {
    Stream *d = v.u.sm;
    if (!d->hasE) rt(vm, 0, "len: range has no end");
    if (d->st > 0 ? big_cmp(vm, d->other, d->f) >= 0 : big_cmp(vm, d->other, d->f) <= 0) return V_int(0);
    Value span = d->st > 0 ? vsub(vm, d->f, d->other) : vsub(vm, d->other, d->f);
    Value up = vadd(vm, span, V_int((d->st > 0 ? d->st : -d->st) - 1));
    return big_arith(vm, 5, up, V_int(d->st > 0 ? d->st : -d->st), 0);
}
static int stream_kind(Value v) { return v.u.sm->kind; }
static Value chain(VM *vm, Value src, int kind, Value f, int64_t k, int line);
static Value stream_slice(VM *vm, Value src, int skip, int take, int line) {
    if (skip) src = chain(vm, src, SK_SKIP, V_none(), skip, line);
    if (take >= 0) src = chain(vm, src, SK_TAKE, V_none(), take, line);
    return src;
}
static int stream_stateful(Value v) { return v.t == T_STREAM && v.u.sm->stateful; }
static int stream_arrchain(Value v) { return v.t == T_STREAM && v.u.sm->arrchain; }

static Value nat_walk(VM *vm, Value *a, int n);
static Value nat_rewrite(VM *vm, Value *a, int n);
static Arr *stream_to_arr(VM *vm, Value v);
static Iter *iter_new(VM *vm, Value v, int line) {
    Iter *it = (Iter *)amalloc(vm, sizeof(Iter));
    it->line = line;
    if (v.t == T_STR) { Value t; iter_of(vm, v, &t, line); v = t; }
    if (v.t == T_BYTES) v = bytes_to_arr(vm, v);
    if (v.t == T_ARR) { it->kind = SK_ARR; it->a = v.u.a; return it; }
    if (v.t != T_STREAM) rt(vm, line, "cannot iterate over %s", type_of(v));
    Stream *d = v.u.sm;
    it->kind = d->kind; it->f = d->f; it->k = d->k; it->hasE = d->hasE; it->line = d->line ? d->line : line;
    switch (d->kind) {
        case SK_RANGE: it->i = d->s; it->e = d->e; it->st = d->st; break;
        case SK_LINES: case SK_WORDS: case SK_INTS: case SK_SERVE: break;
        case SK_WATCH: it->st = d->st; it->flag = 0; break;
        case SK_FROM: it->x = d->other; it->flag = 0; break;
        case SK_BRANGE: it->x = d->other; it->st = d->st; break;
        case SK_ZIP: it->up = iter_new(vm, d->up, line); it->o = iter_new(vm, d->other, line); break;
        case SK_EXPAND: case SK_EXPANDB: it->up = iter_new(vm, d->up, line); it->x = d->other; it->st = d->st; if (d->st) it->vis = obj_new(vm); break;
        case SK_SCAN: it->up = iter_new(vm, d->up, line); it->x = d->other; it->flag = (int)d->k; break;
        case SK_CYCLE: case SK_REPEAT: it->a = stream_to_arr(vm, d->up); it->i = 0; it->e = 0; break;
        default: it->up = iter_new(vm, d->up, line);
    }
    if (d->kind == SK_UNIQUE || d->kind == SK_WINDOW) it->seen = arr_new(vm, 4);
    return it;
}
static uint64_t uniq_hash(Value v) {   /* согласован с val_eq: 1 и 1.0 равны, значит и хеш один */
    uint64_t h;
    switch (v.t) {
        case T_INT: h = (uint64_t)v.u.i; break;
        case T_FLT: if (v.u.f == floor(v.u.f) && fabs(v.u.f) < 9e18) h = (uint64_t)(int64_t)v.u.f; else memcpy(&h, &v.u.f, 8); break;
        case T_BOOL: h = v.u.b ? 0x9E37u : 0x7F4Au; break;
        case T_STR: { h = 1469598103934665603ULL; for (int i = 0; i < v.u.s->len; i++) h = (h ^ (unsigned char)v.u.s->s[i]) * 1099511628211ULL; return h ^ (h >> 29); }
        default: h = 0xABCDu; break;
    }
    h *= 0x9E3779B97F4A7C15ULL; return h ^ (h >> 32);
}
static Arr *stream_to_arr(VM *vm, Value v) {
    if (v.t == T_ARR) return v.u.a;
    Arr *r = arr_new(vm, 8);
    Iter *it = iter_new(vm, v, 0); Value x;
    while (iter_next(vm, it, &x)) arr_push(vm, r, x);
    return r;
}
static Value stream_materialize(VM *vm, Value v) { return V_arr(stream_to_arr(vm, v)); }

static int range_contains(VM *vm, Value st, Value a, int *known) {
    Stream *d = st.u.sm;
    if (d->kind == SK_BRANGE && (a.t == T_INT || a.t == T_BIG)) {
        *known = 1;
        int lo = big_cmp(vm, a, d->other), hi = d->hasE ? big_cmp(vm, a, d->f) : (d->st > 0 ? -1 : 1);
        if (d->st > 0 ? (lo < 0 || hi >= 0) : (lo > 0 || hi <= 0)) return 0;
        Value r = big_arith(vm, 5, vsub(vm, a, d->other), V_int(d->st), 0);
        return big_cmp(vm, vadd(vm, d->other, vmul(vm, r, V_int(d->st))), a) == 0;
    }
    if (d->kind != SK_RANGE) return 0;
    *known = 1;
    if (a.t != T_INT) return 0;
    int64_t x = a.u.i;
    if (d->st > 0) return x >= d->s && (!d->hasE || x < d->e) && (x - d->s) % d->st == 0;
    return x <= d->s && (!d->hasE || x > d->e) && (d->s - x) % (-d->st) == 0;
}

static int fresh_once(VM *vm, Iter *it, Value x) {
    if (!it->st) return 1;
    SB sb; sb_init(vm, &sb); repr_to(&sb, x, 0);
    Str *k = intern(vm, sb.b ? sb.b : "", sb.n);
    if (obj_find(it->vis, k) >= 0) return 0;
    obj_set(vm, it->vis, k, V_bool(1)); return 1;
}
static int iter_next(VM *vm, Iter *it, Value *out);
__attribute__((noinline)) static int iter_next_slow(VM *vm, Iter *it, Value *out) {
    Value x;
    switch (it->kind) {
        case SK_ARR: if (it->i < it->a->n) { *out = arr_at(it->a, it->i++); return 1; } return 0;
        case SK_RANGE:
            if (it->done) return 0;
            if (it->st > 0 ? (it->hasE && it->i >= it->e) : (it->hasE && it->i <= it->e)) return 0;
            *out = V_int(it->i);
            if (__builtin_add_overflow(it->i, it->st, &it->i)) it->done = 1;
            return 1;
        case SK_BRANGE: return brange_next(vm, it, out);
        case SK_WATCH: if (it->flag) { it->flag = 0; *out = it->x; return 1; } return 0;   /* источник событий: значение подкладывает watch_fire */
        case SK_LINES: { Str *s; if (!read_line(vm, &s)) return 0; *out = V_str(s); return 1; }
        case SK_SERVE: { Value v; if (!srv_next(vm, &v)) return 0; *out = v; return 1; }
        case SK_WORDS: case SK_INTS:
            for (;;) {
                if (it->a && it->i < it->a->n) {
                    Str *w = arr_at(it->a, it->i++).u.s;
                    if (it->kind == SK_WORDS) { *out = V_str(w); return 1; }
                    Value r = parse_int_str(vm, w);
                    if (r.t == T_ERR) rt(vm, it->line, "request.ints(): invalid integer \"%.200s\"", w->s);
                    *out = r; return 1;
                }
                Str *ln; if (!read_line(vm, &ln)) return 0;
                it->a = arr_new(vm, 8); it->i = 0;
                int p = 0;
                while (p < ln->len) {
                    while (p < ln->len && isspace((unsigned char)ln->s[p])) p++;
                    int q = p; while (q < ln->len && !isspace((unsigned char)ln->s[q])) q++;
                    if (q > p) arr_push(vm, it->a, V_str(mkstr(vm, ln->s + p, q - p)));
                    p = q;
                }
            }
        case SK_EXPAND: {
            if (!it->fr) { it->cfr = 16; it->fr = (Iter **)amalloc(vm, sizeof(Iter *) * 16); it->nd = (Value *)amalloc(vm, sizeof(Value) * 16); it->fr[0] = it->up; it->nd[0] = V_none(); it->nfr = 1; }
            while (it->nfr) {
                Iter *top = it->fr[it->nfr - 1];
                if (iter_next(vm, top, &x)) {
                    if (!fresh_once(vm, it, x)) continue;
                    Value kids = call1(vm, it->f, x, it->line);
                    if (kids.t == T_NONE) kids = V_arr(arr_new(vm, 1));
                    if (kids.t != T_ARR && kids.t != T_STREAM) {
                        SB sb; sb_init(vm, &sb); repr_to(&sb, kids, 0);
                        rt(vm, it->line, ".expand: children function must return array, stream or none, got %s %s", type_of(kids), sb.b ? sb.b : "");
                    }
                    if (it->nfr == it->cfr) {
                        Iter **nf = (Iter **)amalloc(vm, sizeof(Iter *) * (size_t)it->cfr * 2); Value *nn = (Value *)amalloc(vm, sizeof(Value) * (size_t)it->cfr * 2);
                        memcpy(nf, it->fr, sizeof(Iter *) * (size_t)it->nfr); memcpy(nn, it->nd, sizeof(Value) * (size_t)it->nfr);
                        it->fr = nf; it->nd = nn; it->cfr *= 2;
                    }
                    it->fr[it->nfr] = iter_new(vm, kids, it->line); it->nd[it->nfr] = x; it->nfr++;
                    *out = x; return 1;
                }
                int root = it->nfr == 1; Value nodev = it->nd[it->nfr - 1]; it->nfr--;
                if (!root && it->k) { *out = call1(vm, it->x, nodev, it->line); return 1; }
            }
            return 0;
        }
        case SK_EXPANDB: {
            if (!it->a) { it->a = arr_new(vm, 8); while (iter_next(vm, it->up, &x)) if (fresh_once(vm, it, x)) arr_push(vm, it->a, x); it->i = 0; }
            if (it->i >= it->a->n) return 0;
            Value cur = arr_at(it->a, it->i++);
            Value kids = call1(vm, it->f, cur, it->line);
            if (kids.t != T_NONE) {
                if (kids.t != T_ARR && kids.t != T_STREAM) {
                    SB sb; sb_init(vm, &sb); repr_to(&sb, kids, 0);
                    rt(vm, it->line, ".expand_bfs: children function must return array, stream or none, got %s %s", type_of(kids), sb.b ? sb.b : "");
                }
                Iter *ki = iter_new(vm, kids, it->line); Value y; while (iter_next(vm, ki, &y)) if (fresh_once(vm, it, y)) arr_push(vm, it->a, y);
            }
            *out = cur; return 1;
        }
        case SK_SCAN:
            if (!iter_next(vm, it->up, &x)) return 0;
            if (!it->flag) { it->x = x; it->flag = 1; }
            else { Value args[2]; args[0] = it->x; args[1] = x; it->x = call_fn(vm, it->f, args, 2, 0, it->line, NULL); }
            *out = it->x; return 1;
        case SK_FLATMAP:
            for (;;) {
                if (it->o) { Value y; if (iter_next(vm, it->o, &y)) { *out = y; return 1; } it->o = NULL; }
                if (!iter_next(vm, it->up, &x)) return 0;
                Value r = call1(vm, it->f, x, it->line);
                if (__builtin_expect(vm->ctl, 0)) { int cc = vm->ctl; vm->ctl = 0; if (cc == 2) { it->kind = SK_ARR; it->a = arr_new(vm, 1); it->i = 0; return 0; } continue; }
                if (r.t == T_ARR || r.t == T_STREAM) it->o = iter_new(vm, r, it->line); else { *out = r; return 1; }
            }
        case SK_CYCLE: case SK_REPEAT:
            if (!it->a->n) return 0;
            if (it->i >= it->a->n) { it->i = 0; it->e++; }
            if (it->kind == SK_REPEAT && it->e >= it->k) return 0;
            *out = arr_at(it->a, it->i++); return 1;
        case SK_FROM:
            if (!it->flag) it->flag = 1; else it->x = call1(vm, it->f, it->x, it->line);
            *out = it->x; return 1;
        case SK_MAP:
            for (;;) {
                if (!iter_next(vm, it->up, &x)) return 0;
                Value r = call1r(vm, it, x);
                if (__builtin_expect(vm->ctl, 0)) { int cc = vm->ctl; vm->ctl = 0; if (cc == 2) { it->kind = SK_ARR; it->a = arr_new(vm, 1); it->i = 0; return 0; } continue; }
                *out = r; return 1;
            }
        case SK_FILTER:
            while (iter_next(vm, it->up, &x)) {
                int ok = predr(vm, it, x);
                if (__builtin_expect(vm->ctl, 0)) { int cc = vm->ctl; vm->ctl = 0; if (cc == 2) { it->kind = SK_ARR; it->a = arr_new(vm, 1); it->i = 0; return 0; } continue; }
                if (ok) { *out = x; return 1; }
            }
            return 0;
        case SK_TAKE: if (it->k <= 0 || it->i >= it->k) return 0; if (!iter_next(vm, it->up, &x)) return 0; it->i++; *out = x; return 1;
        case SK_SKIP: while (iter_next(vm, it->up, &x)) { if (it->i++ >= it->k) { *out = x; return 1; } } return 0;
        case SK_TAKEW:
            if (it->done) return 0;
            if (!iter_next(vm, it->up, &x)) return 0;
            if (!pred(vm, it->f, x, it->line)) { it->done = 1; return 0; }
            *out = x; return 1;
        case SK_SKIPW:
            while (iter_next(vm, it->up, &x)) { if (!it->flag && !pred(vm, it->f, x, it->line)) it->flag = 1; if (it->flag) { *out = x; return 1; } }
            return 0;
        case SK_ENUM: { if (!iter_next(vm, it->up, &x)) return 0; Arr *p = arr_new(vm, 2); arr_push(vm, p, V_int(it->i++)); arr_push(vm, p, x); *out = V_arr(p); return 1; }
        case SK_FLAT:
            for (;;) {
                if (it->a) { if (it->i < it->a->n) { *out = arr_at(it->a, it->i++); return 1; } it->a = NULL; }
                if (!iter_next(vm, it->up, &x)) return 0;
                if (x.t == T_ARR) { it->a = x.u.a; it->i = 0; continue; }
                *out = x; return 1;
            }
        case SK_ZIP: {
            Value p, q;
            if (!iter_next(vm, it->up, &p)) return 0;
            if (!iter_next(vm, it->o, &q)) return 0;
            Arr *r = arr_new(vm, 2); arr_push(vm, r, p); arr_push(vm, r, q); *out = V_arr(r); return 1;
        }
        case SK_PAR: return iter_next(vm, it->up, out);
        case SK_UNIQUE:
            while (iter_next(vm, it->up, &x)) {
                int seen = 0;
                int hashable = it->flag == 0 && (x.t == T_INT || x.t == T_STR || x.t == T_BOOL || x.t == T_NONE || (x.t == T_FLT && x.u.f == x.u.f));
                if (!hashable) it->flag = 1;   /* BIG/DEC/массивы/объекты/NaN: дальше линейный поиск */
                if (hashable) {   /* множество на открытой адресации: индексы в it->seen */
                    if (it->ucap == 0 || (it->seen->n + 1) * 2 > it->ucap) {
                        int nc = it->ucap ? it->ucap * 2 : 64; int32_t *nh = (int32_t *)amalloc(vm, sizeof(int32_t) * (size_t)nc);
                        for (int j = 0; j < nc; j++) nh[j] = -1;
                        for (int j = 0; j < it->seen->n; j++) { size_t h = (size_t)uniq_hash(arr_at(it->seen, j)) & (size_t)(nc - 1); while (nh[h] >= 0) h = (h + 1) & (size_t)(nc - 1); nh[h] = j; }
                        it->uh = nh; it->ucap = nc;
                    }
                    size_t h = (size_t)uniq_hash(x) & (size_t)(it->ucap - 1);
                    while (it->uh[h] >= 0) { if (val_eq(arr_at(it->seen, it->uh[h]), x)) { seen = 1; break; } h = (h + 1) & (size_t)(it->ucap - 1); }
                    if (!seen) { it->uh[h] = it->seen->n; arr_push(vm, it->seen, x); *out = x; return 1; }
                    continue;
                }
                for (int j = 0; j < it->seen->n && !seen; j++) if (val_eq(arr_at(it->seen, j), x)) seen = 1;
                if (!seen) { arr_push(vm, it->seen, x); *out = x; return 1; }
            }
            return 0;
        case SK_CHUNK: {
            Arr *cur = arr_new(vm, (int)it->k);
            while (iter_next(vm, it->up, &x)) { arr_push(vm, cur, x); if (cur->n == it->k) { *out = V_arr(cur); return 1; } }
            if (cur->n) { *out = V_arr(cur); return 1; }
            return 0;
        }
        case SK_WINDOW:
            while (iter_next(vm, it->up, &x)) {
                arr_push(vm, it->seen, x);
                if (it->seen->n > it->k) { memmove(AV(vm, it->seen), AV(vm, it->seen) + 1, sizeof(Value) * (size_t)(it->seen->n - 1)); it->seen->n--; }
                if (it->seen->n == it->k) { *out = shallow_copy(vm, V_arr(it->seen)); return 1; }
            }
            return 0;
    }
    return 0;
}
/* самые частые виды потоков — в небольшой функции без тяжёлого пролога */
static int iter_next(VM *vm, Iter *it, Value *out) {
    Value x;
    switch (it->kind) {
        case SK_ARR: if (it->i < it->a->n) { *out = arr_at(it->a, it->i++); return 1; } return 0;
        case SK_RANGE:
            if (it->done) return 0;
            if (it->st > 0 ? (it->hasE && it->i >= it->e) : (it->hasE && it->i <= it->e)) return 0;
            *out = V_int(it->i);
            if (__builtin_add_overflow(it->i, it->st, &it->i)) it->done = 1;
            return 1;
        case SK_MAP:
            for (;;) {
                if (!iter_next(vm, it->up, &x)) return 0;
                Value r = call1r(vm, it, x);
                if (__builtin_expect(vm->ctl, 0)) { int cc = vm->ctl; vm->ctl = 0; if (cc == 2) { it->kind = SK_ARR; it->a = arr_new(vm, 1); it->i = 0; return 0; } continue; }
                *out = r; return 1;
            }
        case SK_FILTER:
            while (iter_next(vm, it->up, &x)) {
                int ok = predr(vm, it, x);
                if (__builtin_expect(vm->ctl, 0)) { int cc = vm->ctl; vm->ctl = 0; if (cc == 2) { it->kind = SK_ARR; it->a = arr_new(vm, 1); it->i = 0; return 0; } continue; }
                if (ok) { *out = x; return 1; }
            }
            return 0;
    }
    return iter_next_slow(vm, it, out);
}

static int64_t cnt_arg(VM *vm, Value *a, int n, const char *what, int line) {
    if (n >= 1) coerce_int(&a[0]);
    if (n < 1 || a[0].t != T_INT) rt(vm, line, "%s(n): n must be int, got %s", what, type_of(n ? a[0] : V_none()));
    return a[0].u.i;
}
static void need_args(VM *vm, int n, int want, const char *name, int line) {
    if (n < want) rt(vm, line, ".%s: missing arguments", name);
}
static Value chain(VM *vm, Value src, int kind, Value f, int64_t k, int line) {
    int isArr = src.t == T_ARR;
    int st = src.t == T_STREAM && src.u.sm->stateful;
    int ac = isArr || (src.t == T_STREAM && src.u.sm->arrchain);
    Value v = mk_stream(vm, kind, src, f, line, st, ac);
    v.u.sm->k = k; return v;
}

/* методы, общие для массивов и потоков; found=0 — такого метода нет */
/* конвейер range|числовой массив → map/filter → терминал: собирается для JIT (только цепочки из map/filter) */
static int jp_from_stream(VM *vm, Value src, JPipe *p) {
    Value chain[JP_MAXST], cur = src; int ns = 0;
    while (cur.t == T_STREAM && (cur.u.sm->kind == SK_MAP || cur.u.sm->kind == SK_FILTER)) {
        if (ns >= JP_MAXST || cur.u.sm->f.t != T_FN) return 0;
        chain[ns++] = cur; cur = cur.u.sm->up;
    }
    if (cur.t == T_STREAM && cur.u.sm->kind == SK_RANGE) { Stream *s = cur.u.sm; if (!s->hasE || s->st <= 0) return 0; p->base = 0; p->lo = s->s; p->hi = s->e; p->step = s->st; }
    else if (cur.t == T_ARR) { Arr *a = cur.u.a; if (a->kind != AK_INT && a->kind != AK_FLT && a->kind != AK_BOOL) return 0; p->base = a->kind; p->arr = a; p->lo = 0; p->hi = a->n; p->step = 1; }
    else return 0;
    p->ns = ns;
    for (int q = 0; q < ns; q++) { Stream *s = chain[ns - 1 - q].u.sm; p->st[q].kind = s->kind; p->st[q].f = s->f.u.fn; }
    (void)vm; return 1;
}
static int jit_term_try(VM *vm, Value src, const char *m, Value *a, int n, Value *out) {
    if (src.t != T_STREAM || vm->jit == 0) return 0;
    JPipe p; memset(&p, 0, sizeof p);
    p.term = MEQ(m, "sum") ? JP_SUM : MEQ(m, "count") ? JP_COUNT : MEQ(m, "avg") ? JP_AVG : MEQ(m, "min") ? JP_MIN : MEQ(m, "max") ? JP_MAX : -1;
    if (p.term < 0 || (p.term != JP_COUNT && n != 0) || n > 1 || (n == 1 && a[0].t != T_FN)) return 0;
    if (!jp_from_stream(vm, src, &p)) return 0;
    if (n == 1) { if (p.ns >= JP_MAXST) return 0; p.st[p.ns].kind = SK_FILTER; p.st[p.ns++].f = a[0].u.fn; }
    return jit_pipe_term(vm, &p, out);
}
static Value iter_method(VM *vm, Value src, Str *nm, Value *a, int n, int line, int *found) {
    const char *m = nm->s; *found = 1;
    Value x;
    if (MEQ(m, "wh") || MEQ(m, "where")) m = "filter"; else if (MEQ(m, "sel") || MEQ(m, "select")) m = "map";   /* словесные формы и как методы: a.wh(>1) */
    { Value jr; if (closed_term_try(vm, src, m, a, n, &jr)) return jr; if (jit_term_try(vm, src, m, a, n, &jr)) return jr; }
    if (MEQ(m, "map")) { need_args(vm, n, 1, m, line); return chain(vm, src, SK_MAP, a[0], 0, line); }
    if (MEQ(m, "filter")) { need_args(vm, n, 1, m, line); return chain(vm, src, SK_FILTER, a[0], 0, line); }
    if (MEQ(m, "expand") || MEQ(m, "expand_bfs") || MEQ(m, "expand_once") || MEQ(m, "expand_bfs_once")) {
        int bfs = !strncmp(m, "expand_bfs", 10), once = !strcmp(m + strlen(m) - 5, "_once");
        if (n < 1 || n > 2) rt(vm, line, ".%s: expected a function%s", m, bfs ? "" : " (and an optional exit function)");
        if (bfs && n == 2) rt(vm, line, ".%s takes one function", m);
        Value v = chain(vm, src, bfs ? SK_EXPANDB : SK_EXPAND, a[0], n == 2, line);
        v.u.sm->st = once;
        if (n == 2) v.u.sm->other = a[1];
        return v;
    }
    if (MEQ(m, "scan")) {
        if (n < 1 || n > 2) rt(vm, line, ".scan(init, f) or .scan(f)");
        Value v = chain(vm, src, SK_SCAN, a[n - 1], n == 2, line);
        if (n == 2) v.u.sm->other = a[0];
        return v;
    }
    if (MEQ(m, "flat_map")) { need_args(vm, n, 1, m, line); return chain(vm, src, SK_FLATMAP, a[0], 0, line); }
    if (MEQ(m, "cycle")) return chain(vm, src, SK_CYCLE, V_none(), 0, line);
    if (MEQ(m, "repeat")) return chain(vm, src, SK_REPEAT, V_none(), cnt_arg(vm, a, n, "repeat", line), line);
    if (MEQ(m, "oldv")) {
        if (src.t != T_STREAM || src.u.sm->kind != SK_WATCH) rt(vm, line, ".oldv works directly on x.changes");
        Value v = mk_stream(vm, SK_WATCH, V_none(), V_none(), line, 1, 0); v.u.sm->k = src.u.sm->k; v.u.sm->st = 1; return v;
    }
    if (MEQ(m, "take")) return chain(vm, src, SK_TAKE, V_none(), cnt_arg(vm, a, n, "take", line), line);
    if (MEQ(m, "skip")) return chain(vm, src, SK_SKIP, V_none(), cnt_arg(vm, a, n, "skip", line), line);
    if (MEQ(m, "take_while")) { need_args(vm, n, 1, m, line); return chain(vm, src, SK_TAKEW, a[0], 0, line); }
    if (MEQ(m, "skip_while")) { need_args(vm, n, 1, m, line); return chain(vm, src, SK_SKIPW, a[0], 0, line); }
    if (MEQ(m, "enumerate")) return chain(vm, src, SK_ENUM, V_none(), 0, line);
    if (MEQ(m, "flat")) return chain(vm, src, SK_FLAT, V_none(), 0, line);
    if (MEQ(m, "unique")) return chain(vm, src, SK_UNIQUE, V_none(), 0, line);
    if (MEQ(m, "zip")) {   /* zip(b) — пары; zip(b, f) — то же, что zip(b).map(f) */
        need_args(vm, n, 1, m, line);
        if (n > 2 || (n == 2 && !is_callable(a[1]))) rt(vm, line, ".zip takes another array and an optional function: a.zip(b) or a.zip(b, f)");
        Value r = chain(vm, src, SK_ZIP, V_none(), 0, line); r.u.sm->other = a[0];
        return n == 2 ? chain(vm, r, SK_MAP, a[1], 0, line) : r;
    }
    if (MEQ(m, "chunk")) { int64_t k = cnt_arg(vm, a, n, "chunk", line); if (k < 1) rt(vm, line, "chunk(n): n must be >= 1"); return chain(vm, src, SK_CHUNK, V_none(), k, line); }
    if (MEQ(m, "window")) { int64_t k = cnt_arg(vm, a, n, "window", line); if (k < 1) rt(vm, line, "window(n): n must be >= 1"); return chain(vm, src, SK_WINDOW, V_none(), k, line); }
    if (MEQ(m, "par")) {
        if (src.t == T_STREAM && src.u.sm->stateful) rt(vm, line, ".par() cannot be used on a stateful stream");
        return chain(vm, src, SK_PAR, V_none(), 0, line); /* выполняется последовательно */
    }
    Iter *it = NULL;
#define ITER() (it = iter_new(vm, src, line))
    if (MEQ(m, "find")) { need_args(vm, n, 1, m, line); ITER(); while (iter_next(vm, it, &x)) if (pred(vm, a[0], x, line)) return x; return V_none(); }
    if (MEQ(m, "any")) { need_args(vm, n, 1, m, line); ITER(); while (iter_next(vm, it, &x)) if (pred(vm, a[0], x, line)) return V_bool(1); return V_bool(0); }
    if (MEQ(m, "all")) { need_args(vm, n, 1, m, line); ITER(); while (iter_next(vm, it, &x)) if (!pred(vm, a[0], x, line)) return V_bool(0); return V_bool(1); }
    if (MEQ(m, "partition")) {
        need_args(vm, n, 1, m, line);
        Arr *y = arr_new(vm, 8), *no = arr_new(vm, 8); ITER();
        while (iter_next(vm, it, &x)) arr_push(vm, pred(vm, a[0], x, line) ? y : no, x);
        Arr *r = arr_new(vm, 2); arr_push(vm, r, V_arr(y)); arr_push(vm, r, V_arr(no)); return V_arr(r);
    }
    if (MEQ(m, "min_by") || MEQ(m, "max_by")) {
        need_args(vm, n, 1, m, line);
        int mn = m[1] == 'i'; Value best = V_none(), bk = V_none(); int first = 1; ITER();
        while (iter_next(vm, it, &x)) {
            Value k = call1(vm, a[0], x, line);
            if (first) { best = x; bk = k; first = 0; continue; }
            int c = order_vals(vm, k, bk);
            if (c == 2) rt(vm, line, "cannot compare %s and %s in %s", type_of(k), type_of(bk), m);
            if (mn ? c < 0 : c > 0) { best = x; bk = k; }
        }
        return first ? V_none() : best;
    }
    if (MEQ(m, "count")) { int64_t c = 0; ITER(); while (iter_next(vm, it, &x)) if (!n || (is_callable(a[0]) ? pred(vm, a[0], x, line) : val_eq(x, a[0]))) c++; return V_int(c); }
    if (MEQ(m, "first")) { ITER(); return iter_next(vm, it, &x) ? x : V_none(); }
    if (MEQ(m, "to_list")) { Arr *r = arr_new(vm, 8); ITER(); int first = 1; while (iter_next(vm, it, &x)) { if (first) { first = 0; int k = ak_of(x); if (k && vm->wid == 0) r = arr_new_k(vm, 8, k); } arr_push(vm, r, x); } return V_arr(r); }
    if (MEQ(m, "nodes") || MEQ(m, "rewrite")) {
        Arr *all = arr_new(vm, 8); ITER(); while (iter_next(vm, it, &x)) arr_push(vm, all, x);
        Value y[2]; y[0] = V_arr(all); if (n > 0) y[1] = a[0];
        return m[0] == 'n' ? nat_walk(vm, y, 1) : nat_rewrite(vm, y, n + 1);
    }
    if (MEQ(m, "concat")) {   /* новый массив: элементы получателя, затем элементы каждого аргумента-массива; вложенные не раскрываются */
        Arr *r = arr_new(vm, 8); ITER(); while (iter_next(vm, it, &x)) arr_push(vm, r, x);
        for (int i = 0; i < n; i++) {
            if (a[i].t == T_ARR) { for (int j = 0; j < a[i].u.a->n; j++) arr_push(vm, r, arr_at(a[i].u.a, j)); }
            else if (a[i].t == T_STREAM) { Iter *it2 = iter_new(vm, a[i], line); Value y; while (iter_next(vm, it2, &y)) arr_push(vm, r, y); }
            else rt(vm, line, "++ joins two arrays, got %s; to add one element use xs += x", type_of(a[i]));
        }
        return V_arr(r);
    }
    if (MEQ(m, "sum")) { Value s = V_int(0); int fst = 1; ITER(); while (iter_next(vm, it, &x)) { if (fst && x.t == T_STR) s = V_str(vm->s_empty); fst = 0; s = add_values(vm, s, x, line); } return s; }
    if (MEQ(m, "avg")) {
        Value s = V_int(0); int64_t c = 0; ITER();
        while (iter_next(vm, it, &x)) { s = add_values(vm, s, x, line); c++; }
        if (c && (s.t == T_DEC || vm->prec > 0)) return dec_arith(vm, OP_DIV, s, V_int(c), line);
        return c ? V_flt(as_f(want_num(vm, s, "avg", line)) / (double)c) : V_none();
    }
    if (MEQ(m, "reduce")) {
        need_args(vm, n, 1, m, line);
        Value acc = V_none(), f; int started = 0;
        if (n >= 2) { acc = a[0]; f = a[1]; started = 1; } else f = a[0];
        ITER();
        /* по массиву и диапазону память шагов освобождается (большие числа не копятся: factorial-свёртка) */
        int mk = (it->kind == SK_RANGE || it->kind == SK_ARR) && only_task(vm) ? mk_push(vm) : 0;
        while (iter_next(vm, it, &x)) {
            if (!started) { acc = x; started = 1; }
            else { Value args[2]; args[0] = acc; args[1] = x; acc = call_fn(vm, f, args, 2, 0, line, NULL); if (mk) mk_cycle(vm, &acc); }
        }
        if (mk) mk_pop_keep(vm, &acc);
        return started ? acc : V_none();
    }
    if (MEQ(m, "sort")) return sort_arr(vm, stream_to_arr(vm, src), n ? a[0] : V_none(), n > 0, line);
    if (MEQ(m, "group_by")) {
        need_args(vm, n, 1, m, line); Obj *o = obj_new(vm); ITER();
        while (iter_next(vm, it, &x)) {
            Str *k = key_str(vm, call1(vm, a[0], x, line)); k = intern(vm, k->s, k->len);
            int j = obj_find(o, k);
            if (j < 0) { obj_set(vm, o, k, V_arr(arr_new(vm, 4))); j = obj_find(o, k); }
            arr_push(vm, o->v[j].u.a, x);
        }
        return V_obj(o);
    }
#undef ITER
    *found = 0; return V_none();
}

/* методы, которым нужен готовый массив (поток сначала превращается в массив) */
static Value arr_only_method(VM *vm, Arr *arr, Str *nm, Value *a, int n, Node *callee, Env *env, int line, int *found, int fromStream) {
    const char *m = nm->s; *found = 1;
    int N = arr->n; Value *v = AV(vm, arr); Arr *r;
    if (MEQ(m, "copy")) return shallow_copy(vm, V_arr(arr));
    if (MEQ(m, "dcopy")) return deep_copy(vm, V_arr(arr));
    if (MEQ(m, "len")) return V_int(N);
    if (MEQ(m, "last")) return N ? v[N - 1] : V_none();
    if (MEQ(m, "reverse")) { r = arr_new(vm, N); for (int i = N - 1; i >= 0; i--) arr_push(vm, r, v[i]); return V_arr(r); }
    if (MEQ(m, "contains")) { need_args(vm, n, 1, m, line); for (int i = 0; i < N; i++) if (val_eq(v[i], a[0])) return V_bool(1); return V_bool(0); }
    if (MEQ(m, "index_of")) { need_args(vm, n, 1, m, line); for (int i = 0; i < N; i++) if (val_eq(v[i], a[0])) return V_int(i); return V_none(); }
    if (MEQ(m, "join")) {
        SB sb; sb_init(vm, &sb); Str *sep = n ? to_str(vm, a[0], 1) : vm->s_empty;
        for (int i = 0; i < N; i++) { if (i) sb_add(&sb, sep->s, sep->len); Str *s = to_str(vm, v[i], 1); sb_add(&sb, s->s, s->len); }
        return V_str(sb_str(&sb));
    }
    if (MEQ(m, "min")) { Value x = V_arr(arr); return minmax(vm, &x, 1, -1, "min"); }
    if (MEQ(m, "max")) { Value x = V_arr(arr); return minmax(vm, &x, 1, 1, "max"); }
    if (MEQ(m, "pop")) {
        if (fromStream) rt(vm, line, ".pop requires an array stored in a variable");
        require_mutable(vm, callee ? callee->a : NULL, env, line);
        if (!N) rt(vm, line, ".pop: array is empty");
        if (n < 1) return v[--arr->n];
        if ((coerce_int(&a[0]), a[0].t != T_INT)) rt(vm, line, "index must be int");
        int64_t i = a[0].u.i < 0 ? N + a[0].u.i : a[0].u.i;
        if (i < 0 || i >= N) rt(vm, line, "index %lld out of range for array of length %d", (long long)a[0].u.i, N);
        Value x = v[i]; memmove(v + i, v + i + 1, sizeof(Value) * (size_t)(N - i - 1)); arr->n--; return x;
    }
    if (MEQ(m, "remove_value")) {   /* первое вхождение значения; true — удалено, false — такого нет */
        if (fromStream) rt(vm, line, ".remove_value requires an array stored in a variable");
        require_mutable(vm, callee ? callee->a : NULL, env, line);
        need_args(vm, n, 1, m, line);
        for (int i = 0; i < N; i++) if (val_eq(v[i], a[0])) { memmove(v + i, v + i + 1, sizeof(Value) * (size_t)(N - i - 1)); arr->n--; return V_bool(1); }
        return V_bool(0);
    }
    if (MEQ(m, "_ext")) {   /* xs ++= ys */
        if (fromStream) rt(vm, line, "++= requires an array stored in a variable");
        require_mutable(vm, callee ? callee->a : NULL, env, line);
        need_args(vm, n, 1, m, line);
        if (a[0].t == T_STREAM) a[0] = V_arr(stream_to_arr(vm, a[0]));
        if (a[0].t != T_ARR) rt(vm, line, "++= appends an array, got %s; to add one element use xs += x", type_of(a[0]));
        int k = a[0].u.a->n;   /* длина берётся заранее: xs ++= xs */
        for (int j = 0; j < k; j++) {
            Value x = arr_at(a[0].u.a, j);
            if (vm->nmk && is_ptr_val(x)) esc_container(vm, arr);
            arr_push(vm, arr, x);
        }
        return V_none();
    }
    if (MEQ(m, "remove") || MEQ(m, "insert")) {
        if (fromStream) rt(vm, line, ".%s requires an array stored in a variable", m);
        require_mutable(vm, callee ? callee->a : NULL, env, line);
        need_args(vm, n, 1, m, line);
        if ((coerce_int(&a[0]), a[0].t != T_INT)) rt(vm, line, "index must be int");
        int64_t i = a[0].u.i < 0 ? N + a[0].u.i : a[0].u.i;
        if (MEQ(m, "remove")) {
            if (i < 0 || i >= N) rt(vm, line, "index %lld out of range for array of length %d", (long long)a[0].u.i, N);
            Value x = v[i]; memmove(v + i, v + i + 1, sizeof(Value) * (size_t)(N - i - 1)); arr->n--; return x;
        }
        need_args(vm, n, 2, m, line);
        if (i < 0 || i > N) rt(vm, line, "index %lld out of range for array of length %d", (long long)a[0].u.i, N);
        arr_push(vm, arr, V_none());
        if (vm->nmk && is_ptr_val(a[1])) esc_container(vm, arr);
        memmove(AV(vm, arr) + i + 1, AV(vm, arr) + i, sizeof(Value) * (size_t)(N - i)); AV(vm, arr)[i] = a[1];
        return V_none();
    }
    *found = 0; return V_none();
}

/* UTF-8: найти подстроку, вернуть смещение в байтах или -1 */
static int str_find(Str *s, Str *sub) {
    if (!sub->len) return 0;
    const char *p = mem_find(s->s, s->len, sub->s, sub->len);
    return p ? (int)(p - s->s) : -1;
}
/* ---- регулярные выражения: связка движка (a5_regex.c) со строками Prismflow ---- */
typedef struct { Str *s; int boff, cidx; } RxCi;   /* байтовое смещение -> индекс символа (монотонно, без O(n^2)) */
static int rx_cidx(RxCi *c, int off) {
    if (str_ascii(c->s)) return off;
    if (off < c->boff) { c->boff = 0; c->cidx = 0; }
    c->cidx += u8_count(c->s->s + c->boff, off - c->boff); c->boff = off;
    return c->cidx;
}
static Value rx_gstr(VM *vm, Str *s, const int *sl, int g) {
    return sl[2 * g] >= 0 ? V_str(mkstr(vm, s->s + sl[2 * g], sl[2 * g + 1] - sl[2 * g])) : V_none();
}
static Value rx_mobj(VM *vm, Rx *rx, Str *s, const int *sl, RxCi *ci) {
    Obj *o = obj_new(vm);
    int st = rx_cidx(ci, sl[0]), en = rx_cidx(ci, sl[1]);
    obj_set(vm, o, S(vm, "text"), rx_gstr(vm, s, sl, 0));
    obj_set(vm, o, S(vm, "start"), V_int(st));
    obj_set(vm, o, S(vm, "end"), V_int(en));
    Arr *g = arr_new(vm, rx->ngroups + 1);
    for (int i = 1; i <= rx->ngroups; i++) arr_push(vm, g, rx_gstr(vm, s, sl, i));
    obj_set(vm, o, S(vm, "groups"), V_arr(g));
    Obj *nm = obj_new(vm);
    for (int i = 1; i <= rx->ngroups; i++) if (rx->names[i]) obj_set(vm, nm, S(vm, rx->names[i]), rx_gstr(vm, s, sl, i));
    obj_set(vm, o, S(vm, "named"), V_obj(nm));
    return V_obj(o);
}
static Rx *rx_arg(VM *vm, Value pv, const char *m, int line, Value *err) {
    if (pv.t != T_STR) rt(vm, line, ".%s(pattern) needs a string pattern, got %s", m, type_of(pv));
    char eb[220]; Rx *rx = rx_compile(pv.u.s->s, pv.u.s->len, eb, sizeof eb);
    if (!rx) { char msg[300]; snprintf(msg, sizeof msg, "invalid pattern: %s", eb); *err = V_err(vm, msg); }
    return rx;
}
static Value rx_limit_err(VM *vm) { return V_err(vm, "pattern gave up: too many steps (it backtracks too much on this text)"); }
/* все непересекающиеся совпадения подряд (rx->nslots целых на каждое); 0 — ок, -1 — лимит */
static int rx_all(Rx *rx, Str *s, int **out, int *cnt) {
    int w = rx->nslots, cap = 8, k = 0, from = 0;
    int *buf = (int *)malloc(sizeof(int) * (size_t)w * (size_t)cap);
    while (from <= s->len) {
        if (k == cap) { cap *= 2; buf = (int *)realloc(buf, sizeof(int) * (size_t)w * (size_t)cap); }
        int r = rx_search(rx, s->s, s->len, from, 0, buf + (size_t)k * (size_t)w);
        if (r < 0) { free(buf); return -1; }
        if (!r) break;
        int *sl = buf + (size_t)k * (size_t)w; k++;
        from = sl[1];
        if (sl[1] == sl[0]) { if (from >= s->len) break; from += u8_len((unsigned char)s->s[from]); }
    }
    *out = buf; *cnt = k; return 0;
}
typedef struct { int g, off, len; } RxPart;   /* g < 0 — кусок шаблона, иначе номер группы */
/* шаблон замены: $0..$99, ${имя}, ${номер}, $$ — знак доллара. 0 — ок, иначе сообщение в err */
static int rx_tmpl(Rx *rx, Str *t, RxPart **out, int *np, char *err, int errn) {
    RxPart *p = (RxPart *)malloc(sizeof(RxPart) * (size_t)(t->len + 1)); int k = 0, run = 0, i = 0;
    while (i < t->len) {
        if (t->s[i] != '$') { i++; continue; }
        if (i > run) { p[k].g = -1; p[k].off = run; p[k].len = i - run; k++; }
        int g = -1, adv = 0;
        char c1 = i + 1 < t->len ? t->s[i + 1] : 0;
        if (c1 == '$') { p[k].g = -1; p[k].off = i; p[k].len = 1; k++; i += 2; run = i; continue; }
        if (c1 >= '0' && c1 <= '9') {
            g = c1 - '0'; adv = 2;
            char c2 = i + 2 < t->len ? t->s[i + 2] : 0;
            if (c2 >= '0' && c2 <= '9' && g * 10 + (c2 - '0') <= rx->ngroups) { g = g * 10 + (c2 - '0'); adv = 3; }
            if (g > rx->ngroups) { snprintf(err, (size_t)errn, "the replacement uses $%d, but the pattern has only %d group(s)", g, rx->ngroups); free(p); return 1; }
        } else if (c1 == '{') {
            int j = i + 2; while (j < t->len && t->s[j] != '}') j++;
            if (j >= t->len) { snprintf(err, (size_t)errn, "unterminated ${...} in the replacement"); free(p); return 1; }
            int nl = j - (i + 2); char nb[80]; if (nl <= 0 || nl >= (int)sizeof nb) { snprintf(err, (size_t)errn, "bad ${...} in the replacement"); free(p); return 1; }
            memcpy(nb, t->s + i + 2, (size_t)nl); nb[nl] = 0;
            if (isdigit((unsigned char)nb[0])) { g = atoi(nb); if (g > rx->ngroups) { snprintf(err, (size_t)errn, "the replacement uses ${%d}, but the pattern has only %d group(s)", g, rx->ngroups); free(p); return 1; } }
            else { for (int q = 1; q <= rx->ngroups; q++) if (rx->names[q] && !strcmp(rx->names[q], nb)) g = q; if (g < 0) { snprintf(err, (size_t)errn, "the pattern has no group named \"%s\"", nb); free(p); return 1; } }
            adv = j + 1 - i;
        } else { i++; continue; }   /* одиночный $ — обычный символ */
        p[k].g = g; p[k].off = 0; p[k].len = 0; k++;
        i += adv; run = i;
    }
    if (t->len > run) { p[k].g = -1; p[k].off = run; p[k].len = t->len - run; k++; }
    *out = p; *np = k; return 0;
}
static Value rx_str_method(VM *vm, Str *s, const char *m, Value *a, int n, int line, int *found) {
    int kind = MEQ(m, "matches_re") ? 1 : MEQ(m, "contains_re") ? 2 : MEQ(m, "find_re") ? 3 : MEQ(m, "find_all_re") ? 4 : MEQ(m, "replace_re") ? 5 : MEQ(m, "split_re") ? 6 : 0;
    if (!kind) { *found = 0; return V_none(); }
    need_args(vm, n, kind == 5 ? 2 : 1, m, line);
    Value ev = V_none(); Rx *rx = rx_arg(vm, a[0], m, line, &ev);
    if (!rx) return ev;
    int *sl = (int *)malloc(sizeof(int) * (size_t)rx->nslots);
    Value res = V_none(); int rr;
    switch (kind) {
        case 1: rr = rx_search(rx, s->s, s->len, 0, 1, sl); res = rr < 0 ? rx_limit_err(vm) : V_bool(rr); break;
        case 2: rr = rx_search(rx, s->s, s->len, 0, 0, sl); res = rr < 0 ? rx_limit_err(vm) : V_bool(rr); break;
        case 3: rr = rx_search(rx, s->s, s->len, 0, 0, sl);
            if (rr < 0) res = rx_limit_err(vm);
            else if (rr) { RxCi ci = { s, 0, 0 }; res = rx_mobj(vm, rx, s, sl, &ci); }
            break;
        case 4: {
            int *all, cnt;
            if (rx_all(rx, s, &all, &cnt) < 0) { res = rx_limit_err(vm); break; }
            Arr *r = arr_new(vm, cnt > 8 ? cnt : 8); RxCi ci = { s, 0, 0 };
            for (int i = 0; i < cnt; i++) arr_push(vm, r, rx_mobj(vm, rx, s, all + (size_t)i * (size_t)rx->nslots, &ci));
            free(all); res = V_arr(r); break;
        }
        case 5: {
            Value rep = a[1]; int *all, cnt;
            int isfn = rep.t == T_FN || rep.t == T_NAT;
            RxPart *parts = NULL; int np = 0; char eb[200];
            if (!isfn) {
                Str *t = to_str(vm, rep, 1);
                if (rx_tmpl(rx, t, &parts, &np, eb, sizeof eb)) { res = V_err(vm, eb); break; }
                rep = V_str(t);
            }
            if (rx_all(rx, s, &all, &cnt) < 0) { free(parts); res = rx_limit_err(vm); break; }
            int w = rx->nslots;
            if (isfn) {   /* сначала объекты-совпадения, потом освобождаем движок: пользовательская функция может упасть */
                Arr *objs = arr_new(vm, cnt > 8 ? cnt : 8); RxCi ci = { s, 0, 0 };
                for (int i = 0; i < cnt; i++) arr_push(vm, objs, rx_mobj(vm, rx, s, all + (size_t)i * (size_t)w, &ci));
                int *pos = (int *)malloc(sizeof(int) * 2 * (size_t)(cnt + 1));
                for (int i = 0; i < cnt; i++) { pos[2 * i] = all[(size_t)i * (size_t)w]; pos[2 * i + 1] = all[(size_t)i * (size_t)w + 1]; }
                free(all); free(sl); rx_free(rx);
                SB sb; sb_init(vm, &sb); int last = 0;
                for (int i = 0; i < cnt; i++) {
                    Value arg = arr_at(objs, i);
                    Value rv = call_fn(vm, rep, &arg, 1, 0, line, NULL);
                    Str *rs = to_str(vm, rv, 1);
                    sb_add(&sb, s->s + last, pos[2 * i] - last); sb_add(&sb, rs->s, rs->len); last = pos[2 * i + 1];
                }
                sb_add(&sb, s->s + last, s->len - last); free(pos);
                return V_str(sb_str(&sb));
            }
            SB sb; sb_init(vm, &sb); int last = 0;
            for (int i = 0; i < cnt; i++) {
                const int *m1 = all + (size_t)i * (size_t)w;
                sb_add(&sb, s->s + last, m1[0] - last);
                for (int q = 0; q < np; q++) {
                    if (parts[q].g < 0) sb_add(&sb, ((Str *)rep.u.s)->s + parts[q].off, parts[q].len);
                    else if (m1[2 * parts[q].g] >= 0) sb_add(&sb, s->s + m1[2 * parts[q].g], m1[2 * parts[q].g + 1] - m1[2 * parts[q].g]);
                }
                last = m1[1];
            }
            sb_add(&sb, s->s + last, s->len - last);
            free(all); free(parts); res = V_str(sb_str(&sb)); break;
        }
        default: {
            Arr *r = arr_new(vm, 8); int pos = 0, last = 0, lim = 0;
            for (;;) {
                rr = rx_search(rx, s->s, s->len, pos, 0, sl);
                if (rr < 0) { lim = 1; break; }
                if (!rr) break;
                int ms = sl[0], me = sl[1];
                if (me == ms) {
                    if (ms >= s->len) break;
                    if (ms == last) { pos = ms + u8_len((unsigned char)s->s[ms]); continue; }
                }
                arr_push(vm, r, V_str(mkstr(vm, s->s + last, ms - last)));
                last = me; pos = me;
            }
            if (lim) { res = rx_limit_err(vm); break; }
            arr_push(vm, r, V_str(mkstr(vm, s->s + last, s->len - last)));
            res = V_arr(r); break;
        }
    }
    free(sl); rx_free(rx);
    return res;
}
static Value str_method(VM *vm, Str *s, Str *nm, Value *a, int n, Env *env, int line, int *found) {
    const char *m = nm->s; *found = 1;
    int L = str_nchars(s);
    Arr *r;
    if (MEQ(m, "len")) return V_int(L);
    if (MEQ(m, "first")) return s->len ? str_slice(vm, s, 0, 1) : V_none();
    if (MEQ(m, "last")) return s->len ? str_slice(vm, s, L - 1, L) : V_none();
    if (MEQ(m, "skip") || MEQ(m, "take")) {
        if (n >= 1) coerce_int(&a[0]);
        if (n < 1 || a[0].t != T_INT || a[0].u.i < 0) rt(vm, line, "%s(n): n must be int >= 0", m);
        int k = a[0].u.i > L ? L : (int)a[0].u.i;
        return m[0] == 's' ? str_slice(vm, s, k, L) : str_slice(vm, s, 0, k);
    }
    if (MEQ(m, "remove") || MEQ(m, "insert")) {   /* строки неизменяемы: возвращают новую строку */
        int ins = m[0] == 'i';
        if (n != (ins ? 2 : 1)) rt(vm, line, ".%s takes %d argument%s", m, ins ? 2 : 1, ins ? "s (index, text)" : " (index)");
        if ((coerce_int(&a[0]), a[0].t != T_INT)) rt(vm, line, "index must be int");
        int64_t i = a[0].u.i < 0 ? L + a[0].u.i : a[0].u.i;
        if (i < 0 || i > L || (!ins && i >= L)) rt(vm, line, "index %lld out of range for string of length %d", (long long)a[0].u.i, L);
        int o1 = u8_off(s->s, s->len, (int)i);
        int o2 = ins ? o1 : u8_off(s->s, s->len, (int)i + 1);
        Str *t = ins ? to_str(vm, a[1], 1) : NULL;
        int tl = t ? t->len : 0;
        char *buf = (char *)malloc((size_t)s->len + (size_t)tl + 1);
        memcpy(buf, s->s, (size_t)o1); if (tl) memcpy(buf + o1, t->s, (size_t)tl);
        memcpy(buf + o1 + tl, s->s + o2, (size_t)(s->len - o2));
        Str *res = mkstr(vm, buf, s->len - (o2 - o1) + tl); free(buf);
        return V_str(res);
    }
    if (MEQ(m, "upper") || MEQ(m, "lower")) {
        SB sb; sb_init(vm, &sb); int up = m[0] == 'u'; uint32_t prev = 0;
        for (int i = 0; i < s->len;) {
            int adv; uint32_t c = u8_dec(s->s + i, &adv); char b[4]; i += adv;
            const char *mu = c >= 0x80 ? case_multi(c, up) : NULL;
            if (mu) { sb_add(&sb, mu, (int)strlen(mu)); prev = c; continue; }
            uint32_t r;
            if (!up && c == 0x3A3) {   /* Σ в конце слова — ς (как в JS): после буквы и не перед буквой */
                int nx = 0; if (i < s->len) { int a2; nx = case_cased(u8_dec(s->s + i, &a2)); }
                r = (prev && case_cased(prev) && !nx) ? 0x3C2 : 0x3C3;
            } else r = case_map(c, up);
            int k = u8_enc(r, b); sb_add(&sb, b, k); prev = c;
        }
        return V_str(sb_str(&sb));
    }
    if (MEQ(m, "json")) return json_parse_str(vm, s);
    if (MEQ(m, "trim")) return V_str(trim_str(vm, s));
    if (MEQ(m, "sort")) {   /* новая строка с отсортированными символами (по коду символа); sort(ключ) — по ключу, как у массивов */
        int L = str_nchars(s); Arr *ar = arr_new(vm, L > 0 ? L : 1); int pos = 0;
        for (int i = 0; i < L; i++) { int l = u8_len((unsigned char)s->s[pos]); arr_push(vm, ar, V_str(mkstr(vm, s->s + pos, l))); pos += l; }
        Value sv = sort_arr(vm, ar, n ? a[0] : V_none(), n > 0, line);
        SB sb; sb_init(vm, &sb);
        for (int i = 0; i < sv.u.a->n; i++) { Str *c1 = arr_at(sv.u.a, i).u.s; sb_add(&sb, c1->s, c1->len); }
        return V_str(sb_str(&sb));
    }
    if (MEQ(m, "chars")) { Value t; iter_of(vm, V_str(s), &t, line); return t; }
    if (MEQ(m, "to_list")) { Value t; iter_of(vm, V_str(s), &t, line); return V_arr(stream_to_arr(vm, t)); }
    if (MEQ(m, "lines")) {
        r = arr_new(vm, 4); int st = 0;
        for (int i = 0; i <= s->len; i++) if (i == s->len || s->s[i] == '\n') {
            if (i == s->len && st == i) break;
            int e = i; if (e > st && s->s[e - 1] == '\r') e--;
            arr_push(vm, r, V_str(mkstr(vm, s->s + st, e - st))); st = i + 1;
        }
        return V_arr(r);
    }
    if (m[0] != 0 && strstr(m, "_re") && strlen(m) > 5) { int f2 = 1; Value rv = rx_str_method(vm, s, m, a, n, line, &f2); if (f2) return rv; }
    if (MEQ(m, "split")) {
        r = arr_new(vm, 8);
        if (!n) {
            int i = 0;
            while (i < s->len) {
                while (i < s->len && isspace((unsigned char)s->s[i])) i++;
                int st = i; while (i < s->len && !isspace((unsigned char)s->s[i])) i++;
                if (i > st) arr_push(vm, r, V_str(mkstr(vm, s->s + st, i - st)));
            }
            return V_arr(r);
        }
        Str *sep = to_str(vm, a[0], 1);
        if (!sep->len) { Value t; iter_of(vm, V_str(s), &t, line); return t; }
        int st = 0;
        for (;;) {
            const char *p = mem_find(s->s + st, s->len - st, sep->s, sep->len);
            if (!p) { arr_push(vm, r, V_str(mkstr(vm, s->s + st, s->len - st))); break; }
            arr_push(vm, r, V_str(mkstr(vm, s->s + st, (int)(p - s->s) - st))); st = (int)(p - s->s) + sep->len;
        }
        return V_arr(r);
    }
    if (MEQ(m, "contains")) { need_args(vm, n, 1, m, line); return V_bool(str_find(s, to_str(vm, a[0], 1)) >= 0); }
    if (MEQ(m, "starts_with")) { need_args(vm, n, 1, m, line); Str *x = to_str(vm, a[0], 1); return V_bool(x->len <= s->len && !memcmp(s->s, x->s, (size_t)x->len)); }
    if (MEQ(m, "ends_with")) { need_args(vm, n, 1, m, line); Str *x = to_str(vm, a[0], 1); return V_bool(x->len <= s->len && !memcmp(s->s + s->len - x->len, x->s, (size_t)x->len)); }
    if (MEQ(m, "index_of")) { need_args(vm, n, 1, m, line); int o = str_find(s, to_str(vm, a[0], 1)); return o < 0 ? V_none() : V_int(u8_count(s->s, o)); }
    if (MEQ(m, "replace")) {
        need_args(vm, n, 2, m, line);
        Str *x = to_str(vm, a[0], 1), *y = to_str(vm, a[1], 1);
        SB sb; sb_init(vm, &sb); int st = 0;
        if (!x->len) { /* как split("").join(y): между символами */
            int i = 0;
            while (i < s->len) { int k = u8_len((unsigned char)s->s[i]); if (i) sb_add(&sb, y->s, y->len); sb_add(&sb, s->s + i, k); i += k; }
            return V_str(sb_str(&sb));
        }
        for (;;) {
            const char *p = mem_find(s->s + st, s->len - st, x->s, x->len);
            if (!p) { sb_add(&sb, s->s + st, s->len - st); break; }
            sb_add(&sb, s->s + st, (int)(p - s->s) - st); sb_add(&sb, y->s, y->len); st = (int)(p - s->s) + x->len;
        }
        return V_str(sb_str(&sb));
    }
    if (MEQ(m, "reverse")) {
        SB sb; sb_init(vm, &sb); int i = s->len;
        while (i > 0) { int j = i - 1; while (j > 0 && ((unsigned char)s->s[j] & 0xC0) == 0x80) j--; sb_add(&sb, s->s + j, i - j); i = j; }
        return V_str(sb_str(&sb));
    }
    if (MEQ(m, "repeat")) {
        if (n >= 1) coerce_int(&a[0]);
        if (n < 1 || a[0].t != T_INT || a[0].u.i < 0) rt(vm, line, "repeat(n): n must be int >= 0");
        if (a[0].u.i * (int64_t)(s->len ? s->len : 1) > 50000000) rt(vm, line, "string too large");
        SB sb; sb_init(vm, &sb); for (int64_t i = 0; i < a[0].u.i; i++) sb_add(&sb, s->s, s->len); return V_str(sb_str(&sb));
    }
    if (MEQ(m, "pad_left") || MEQ(m, "pad_right")) {
        if (n >= 1) coerce_int(&a[0]);
        if (n < 1 || a[0].t != T_INT) rt(vm, line, "%s(n, c): n must be int", m);
        Str *c = n > 1 ? (a[1].t == T_STR ? a[1].u.s : NULL) : cstr(vm, " ");
        if (!c || str_nchars(c) != 1) rt(vm, line, "%s(n, c): c must be a one-character string", m);
        int64_t k = a[0].u.i - str_nchars(s); if (k <= 0) return V_str(s);
        SB sb; sb_init(vm, &sb);
        if (m[4] == 'l') { for (int64_t i = 0; i < k; i++) sb_add(&sb, c->s, c->len); sb_add(&sb, s->s, s->len); }
        else { sb_add(&sb, s->s, s->len); for (int64_t i = 0; i < k; i++) sb_add(&sb, c->s, c->len); }
        return V_str(sb_str(&sb));
    }
    if (MEQ(m, "count")) {
        if (n == 0) return V_int(str_nchars(s));
        need_args(vm, n, 1, "cnt", line); Str *x = to_str(vm, a[0], 1);
        if (!x->len) rt(vm, line, "cnt(sub): sub must not be empty");
        int64_t c = 0; int st = 0;
        for (;;) { const char *p = mem_find(s->s + st, s->len - st, x->s, x->len); if (!p) break; c++; st = (int)(p - s->s) + x->len; }
        return V_int(c);
    }
    if (MEQ(m, "last_index_of")) {
        need_args(vm, n, 1, m, line); Str *x = to_str(vm, a[0], 1); int best = -1, st = 0;
        for (;;) { const char *p = mem_find(s->s + st, s->len - st, x->s, x->len); if (!p) break; best = (int)(p - s->s); st = best + 1; if (st > s->len) break; }
        return best < 0 ? V_none() : V_int(u8_count(s->s, best));
    }
    if (MEQ(m, "split_once")) {
        need_args(vm, n, 1, m, line); Str *x = to_str(vm, a[0], 1);
        if (!x->len) rt(vm, line, "split_once(sep): sep must not be empty");
        const char *p = mem_find(s->s, s->len, x->s, x->len); if (!p) return V_none();
        r = arr_new(vm, 2); int o = (int)(p - s->s);
        arr_push(vm, r, V_str(mkstr(vm, s->s, o))); arr_push(vm, r, V_str(mkstr(vm, s->s + o + x->len, s->len - o - x->len)));
        return V_arr(r);
    }
    if (MEQ(m, "is_digit") || MEQ(m, "is_alpha")) {
        int dg = m[3] == 'd'; if (!s->len) return V_bool(0);
        for (int i = 0; i < s->len; i++) { unsigned char ch = (unsigned char)s->s[i]; if (dg ? !(ch >= '0' && ch <= '9') : !((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'))) return V_bool(0); }
        return V_bool(1);
    }
    if (MEQ(m, "capitalize")) {
        if (!s->len) return V_str(s);
        int fl = u8_len((unsigned char)s->s[0]); int fo; int pf;
        Str *head = mkstr(vm, s->s, fl), *tail = mkstr(vm, s->s + fl, s->len - fl); (void)fo; (void)pf;
        Value hv = str_method(vm, head, cstr(vm, "upper"), NULL, 0, env, line, found), tv = str_method(vm, tail, cstr(vm, "lower"), NULL, 0, env, line, found);
        *found = 1; SB sb; sb_init(vm, &sb); sb_add(&sb, hv.u.s->s, hv.u.s->len); sb_add(&sb, tv.u.s->s, tv.u.s->len); return V_str(sb_str(&sb));
    }
    if (MEQ(m, "center")) {
        if (n >= 1) coerce_int(&a[0]);
        if (n < 1 || a[0].t != T_INT) rt(vm, line, "center(n, c): n must be int");
        Str *c = n > 1 ? (a[1].t == T_STR ? a[1].u.s : NULL) : cstr(vm, " ");
        if (!c || str_nchars(c) != 1) rt(vm, line, "center(n, c): c must be a one-character string");
        int64_t k = a[0].u.i - str_nchars(s); if (k <= 0) return V_str(s);
        int64_t lf = k / 2; SB sb; sb_init(vm, &sb);
        for (int64_t i = 0; i < lf; i++) sb_add(&sb, c->s, c->len); sb_add(&sb, s->s, s->len); for (int64_t i = 0; i < k - lf; i++) sb_add(&sb, c->s, c->len);
        return V_str(sb_str(&sb));
    }
    if (MEQ(m, "strip_prefix") || MEQ(m, "strip_suffix")) {
        need_args(vm, n, 1, m, line); Str *x = to_str(vm, a[0], 1);
        if (x->len > s->len) return V_str(s);
        if (m[6] == 'p') return !memcmp(s->s, x->s, (size_t)x->len) ? V_str(mkstr(vm, s->s + x->len, s->len - x->len)) : V_str(s);
        return !memcmp(s->s + s->len - x->len, x->s, (size_t)x->len) ? V_str(mkstr(vm, s->s, s->len - x->len)) : V_str(s);
    }
    if (MEQ(m, "to_int")) return parse_int_str(vm, s);
    if (MEQ(m, "to_float")) return parse_flt_str(vm, s);
    if (MEQ(m, "to_number")) { Value x = parse_int_str(vm, s); return x.t == T_INT ? x : parse_flt_str(vm, s); }
    if (MEQ(m, "interpret")) {
        Parser q; memset(&q, 0, sizeof q); q.vm = vm;
        Node *nd = parseIStr(&q, s, line);
        return ev(vm, nd, env);
    }
    *found = 0; return V_none();
}

/* x.nodes - все объекты дерева в порядке обхода в глубину; x.rewrite(f) - новое дерево, f применяется снизу вверх */
#define TREE_DEPTH 2000
static void walk_rec(VM *vm, Value v, Arr *out, int d) {
    if (v.t != T_OBJ && v.t != T_ARR) return;
    if (d > TREE_DEPTH) rt(vm, 0, "nodes: the tree is too deep or refers to itself");
    if (v.t == T_ARR) { for (int i = 0; i < v.u.a->n; i++) walk_rec(vm, arr_at(v.u.a, i), out, d + 1); return; }
    arr_push(vm, out, v); obj_norm(v.u.o);
    for (int i = 0; i < v.u.o->n; i++) walk_rec(vm, v.u.o->v[i], out, d + 1);
}
static Value nat_walk(VM *vm, Value *a, int n) {
    Arr *out = arr_new(vm, 8);
    if (n) walk_rec(vm, a[0], out, 0);
    return V_arr(out);
}
static Value call1(VM *vm, Value f, Value x, int line);
static Value rewrite_rec(VM *vm, Value v, Value f, int d) {
    if (v.t != T_OBJ && v.t != T_ARR) return v;
    if (d > TREE_DEPTH) rt(vm, 0, "rewrite: the tree is too deep or refers to itself");
    if (v.t == T_ARR) {
        Arr *r = arr_new(vm, v.u.a->n);
        for (int i = 0; i < v.u.a->n; i++) arr_push(vm, r, rewrite_rec(vm, arr_at(v.u.a, i), f, d + 1));
        return V_arr(r);
    }
    obj_norm(v.u.o);
    Obj *o = obj_new(vm); o->type = v.u.o->type;
    for (int i = 0; i < v.u.o->n; i++) obj_set(vm, o, v.u.o->k[i], rewrite_rec(vm, v.u.o->v[i], f, d + 1));
    return call1(vm, f, V_obj(o), 0);
}
static Value nat_rewrite(VM *vm, Value *a, int n) {
    if (n != 2 || !is_callable(a[1])) rt(vm, 0, "x.rewrite(f) needs one function");
    return rewrite_rec(vm, a[0], a[1], 0);
}
static Value obj_method(VM *vm, Obj *o, Str *nm, Value *a, int n, int *found) {
    const char *m = nm->s; *found = 1;
    if (MEQ(m, "keys") || MEQ(m, "values")) obj_norm(o);
    if (MEQ(m, "keys")) { Arr *r = arr_new(vm, o->n); for (int i = 0; i < o->n; i++) arr_push(vm, r, V_str(o->k[i])); return V_arr(r); }
    if (MEQ(m, "values")) { Arr *r = arr_new(vm, o->n); for (int i = 0; i < o->n; i++) arr_push(vm, r, o->v[i]); return V_arr(r); }
    if (MEQ(m, "items")) { obj_norm(o); Arr *r = arr_new(vm, o->n); for (int i = 0; i < o->n; i++) { Arr *p = arr_new(vm, 2); arr_push(vm, p, V_str(o->k[i])); arr_push(vm, p, o->v[i]); arr_push(vm, r, V_arr(p)); } return V_arr(r); }
    if (MEQ(m, "mapv") || MEQ(m, "keepv")) {
        if (n != 1 || !is_callable(a[0])) rt(vm, 0, "%s(f) needs one function", m);
        obj_norm(o); Obj *r = obj_new(vm); int mp = m[0] == 'm';
        for (int i = 0; i < o->n; i++) { Value x = o->v[i]; if (mp) obj_set(vm, r, o->k[i], call1(vm, a[0], x, 0)); else if (pred(vm, a[0], x, 0)) obj_set(vm, r, o->k[i], x); }
        return V_obj(r);
    }
    if (MEQ(m, "nodes") || MEQ(m, "rewrite")) {
        Value x[2]; x[0] = V_obj(o); if (n > 0) x[1] = a[0];
        return m[0] == 'n' ? nat_walk(vm, x, 1) : nat_rewrite(vm, x, n + 1);
    }
    if (MEQ(m, "has")) { if (n < 1) return V_bool(0); return V_bool(obj_find(o, key_str(vm, a[0])) >= 0); }
    if (MEQ(m, "copy")) return shallow_copy(vm, V_obj(o));
    if (MEQ(m, "dcopy")) return deep_copy(vm, V_obj(o));
    if (MEQ(m, "len")) return V_int(o->n);
    *found = 0; return V_none();
}

/* o.f(args) для пользовательской функции f из области видимости: то же, что f(o, args) */
static Value ufcs_call(VM *vm, Value recv, Str *name, Value *a, int n, Node *callee, Env *env, int line, int *found) {
    if (name->len == 2 && !memcmp(name->s, "or", 2)) name = S(vm, "_or");   /* or — слово языка: функция называется _or */
    Var *b = env_find(env, name, NULL);
    if (!b || !(b->v.t == T_FN || b->v.t == T_NAT || b->v.t == T_TYPE)) { *found = 0; return V_none(); }
    *found = 1;
    int cnt = n + 1; Value *args = (Value *)amalloc(vm, sizeof(Value) * (size_t)cnt);
    args[0] = recv; for (int i = 0; i < n; i++) args[i + 1] = a[i];
    int *mp = NULL;
    if (b->v.t == T_FN) {
        mp = (int *)amalloc(vm, sizeof(int) * (size_t)cnt);
        for (int i = 0; i < cnt; i++) mp[i] = 1;
        mp[0] = callee && callee->a ? is_mut_path(vm, callee->a, env) : 1;
    }
    return call_fn(vm, b->v, args, cnt, 0, line, mp);
}

/* подсказка для убранного имени метода: чем его заменить сейчас */
static int is_universal(const char *s) { return !strcmp(s, "type") || !strcmp(s, "str") || !strcmp(s, "put") || !strcmp(s, "putln"); }
static const char *now_named(const char *old) {
    static const char *const T[][2] = {{"filter", ".keep(condition)"}, {"cat", "a ++ b"}, {"concat", "a ++ b"}, {"where", ".keep(condition)"}, {"select", ".map(f)"}, {"reduce", ".fold(init, f)"}, {"flat_map", ".fmap(f)"}, {"contains", ".has(x)"}, {"catch_error", ".on_error(h)"}, {"reverse", ".rev()"}, {"unique", ".uniq()"}, {"enumerate", ".enum()"}, {"group_by", ".by(f)"}, {"to_list", ".list()"}, {"insert", ".ins(i, x)"}, {"index_of", ".pos(x)"}, {"last_index_of", ".rpos(x)"}, {"partition", ".part(condition)"}, {"window", ".wnds(n)"}, {"windows", ".wnds(n)"}, {"with_old", ".oldv()"}, {"pad_left", ".padl(n)"}, {"pad_right", ".padr(n)"}, {"capitalize", ".cap()"}, {"starts_with", ".starts(s)"}, {"ends_with", ".ends(s)"}, {"strip_prefix", ".unpref(s)"}, {"strip_suffix", ".unsuf(s)"}, {"split_once", ".cut(sep)"}, {"to_string", "str(x)"}, {"to_int", "int(x)"}, {"to_float", "float(x)"}, {"to_number", "num(x)"}, {"len", "#x"}, {"expand", ".grow(f)"}, {"expand_once", ".grow1(f)"}, {"expand_bfs", ".bfs(f)"}, {"expand_bfs_once", ".bfs1(f)"}, {"take_while", ".takew(f)"}, {"skip_while", ".dropw(f)"}, {"drop_while", ".dropw(f)"}, {"count", ".cnt(x)"}, {"count_by", ".freq(f)"}, {"interpret", ".interp()"}, {"is_alpha", ".alpha()"}, {"is_digit", ".digit()"}, {"replace", ".repl(a, b)"}, {"concat", ".cat(ys)"}, {"base64", ".b64()"}, {"chunks", ".chunk(n)"}, {"deepcopy", ".dcopy()"}, {"changes", ".diffs"}};
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) if (!strcmp(T[i][0], old)) return T[i][1];
    return NULL;
}
static const char *const ARR_METHODS[] = { "all", "any", "avg", "chunk", "count", "concat", "cycle", "enumerate", "expand", "expand_bfs", "expand_bfs_once", "expand_once", "filter", "find", "first", "flat", "flat_map", "group_by", "map", "max_by", "min_by", "nodes", "rewrite", "par", "partition", "reduce", "repeat", "scan", "skip", "skip_while", "sort", "sum", "take", "take_while", "to_list", "to_obj", "unique", "window", "zip", "contains", "copy", "dcopy", "index_of", "insert", "join", "last", "len", "max", "min", "pop", "remove", "reverse", NULL };
static const char *const STR_METHODS[] = { "sort", "contains_re", "find_all_re", "find_re", "matches_re", "replace_re", "split_re", "capitalize", "center", "chars", "contains", "count", "ends_with", "first", "index_of", "insert", "interpret", "is_alpha", "is_digit", "json", "last", "last_index_of", "len", "lines", "lower", "pad_left", "pad_right", "remove", "repeat", "replace", "reverse", "skip", "split", "split_once", "starts_with", "strip_prefix", "strip_suffix", "take", "to_float", "to_int", "to_number", "trim", "upper", NULL };
static const char *const NUM_METHODS[] = { "to_string", "to_int", "to_float", NULL };
static void no_method(VM *vm, int line, const char *what, const char *name, const char *const *list, Env *env) {
    const char *sg = suggest_list(name, list);
    (void)env;
    if (now_named(name)) rt(vm, line, "%s has no method .%s (it is now %s)", what, name, now_named(name));
    if (sg) rt(vm, line, "%s has no method .%s. Did you mean: .%s?", what, name, sg);
    rt(vm, line, "%s has no method .%s", what, name);
}
static const char *const METHOD_ALIAS[][2] = {{"rev", "reverse"}, {"cnt", "count"}, {"rem", "remove"}, {"rem_val", "remove_value"}, {"ins", "insert"}, {"idx", "index_of"}, {"last_idx", "last_index_of"}, {"has", "contains"}, {"starts", "starts_with"}, {"ends", "ends_with"}, {"repl", "replace"}, {"cap", "capitalize"}, {"padl", "pad_left"}, {"padr", "pad_right"}, {"enum", "enumerate"}, {"group", "group_by"}, {"fmap", "flat_map"}, {"uniq", "unique"}, {"list", "to_list"}, {"obj", "to_obj"}};   /* короткие имена методов; функция пользователя с таким именем главнее */
static unsigned short alias_lens[256];   /* для первой буквы — битовая маска длин коротких имён: большинство вызовов методов не доходит до сравнения строк */
static int alias_lens_init(void) { for (size_t i = 0; i < sizeof METHOD_ALIAS / sizeof METHOD_ALIAS[0]; i++) alias_lens[(unsigned char)METHOD_ALIAS[i][0][0]] |= (unsigned short)(1u << strlen(METHOD_ALIAS[i][0])); return 1; }
static int alias_ready = 0;
/* ---- имена методов, видимые пользователю (0.20): новые имена → внутренние, старые имена убраны ---- */
#define RM_A 1
#define RM_S 2
#define RM_O 4
#define RM_N 8
typedef struct { const char *nw, *in; int m; } RenDef;
static const RenDef REN_DEFS[] = {
    {"keep", "filter", 3}, {"fmap", "flat_map", 3}, {"part", "partition", 3}, {"fold", "reduce", 3}, {"has", "contains", 3},
    {"pos", "index_of", 3}, {"rpos", "last_index_of", 3}, {"rev", "reverse", 3}, {"uniq", "unique", 3}, {"enum", "enumerate", 3},
    {"wnds", "window", 3}, {"by", "group_by", 3}, {"list", "to_list", 3}, {"obj", "to_obj", 1},
    {"ins", "insert", 3}, {"padl", "pad_left", 2}, {"padr", "pad_right", 2}, {"cap", "capitalize", 2}, {"cut", "split_once", 2},
    {"starts", "starts_with", 2}, {"ends", "ends_with", 2}, {"unpref", "strip_prefix", 2}, {"unsuf", "strip_suffix", 2},
    {"re_full", "matches_re", 2}, {"re_has", "contains_re", 2}, {"re_find", "find_re", 2}, {"re_all", "find_all_re", 2},
    {"re_sub", "replace_re", 2}, {"re_split", "split_re", 2}, {"discard", "remove_value", 1}, 
    {"del", "remove", 2}, {"on_error", "catch_error", 15}, {"unjson", "json", 2}, 
    {"grow", "expand", 3}, {"grow1", "expand_once", 3}, {"bfs", "expand_bfs", 3}, {"bfs1", "expand_bfs_once", 3}, {"takew", "take_while", 3}, {"dropw", "skip_while", 3}, {"cnt", "count", 3}, {"interp", "interpret", 2}, {"alpha", "is_alpha", 2}, {"digit", "is_digit", 2}, {"repl", "replace", 2}, {"_cat", "concat", 3}, {"b64", "base64", 8}, {"freq", "_freq", 3},
};
static const RenDef GONE_DEFS[] = {
    {"cat", 0, 1},
    {"filter", 0, 3}, {"select", 0, 3}, {"sel", 0, 3}, {"where", 0, 3}, {"wh", 0, 3}, {"whr", 0, 3}, {"reverse", 0, 3}, {"unique", 0, 3},
    {"enumerate", 0, 3}, {"window", 0, 3}, {"group_by", 0, 3}, {"group", 0, 3}, {"to_list", 0, 3}, {"to_obj", 0, 3},
    {"insert", 0, 3}, {"pad_left", 0, 2}, {"pad_right", 0, 2}, {"capitalize", 0, 2}, {"split_once", 0, 2}, {"starts_with", 0, 2},
    {"ends_with", 0, 2}, {"strip_prefix", 0, 2}, {"strip_suffix", 0, 2}, {"matches_re", 0, 2}, {"contains_re", 0, 2}, {"find_re", 0, 2},
    {"find_all_re", 0, 2}, {"replace_re", 0, 2}, {"split_re", 0, 2}, {"remove_value", 0, 3}, {"rem_val", 0, 3}, 
    {"contains", 0, 3}, {"index_of", 0, 3}, {"last_index_of", 0, 3}, {"flat_map", 0, 3}, {"partition", 0, 3}, {"reduce", 0, 3},
    {"min_by", 0, 3}, {"max_by", 0, 3}, {"repeat", 0, 3}, {"len", 0, 3}, {"idx", 0, 3},
    {"last_idx", 0, 3}, {"rem", 0, 7}, {"remove", 0, 3}, {"to_int", 0, 15}, {"to_float", 0, 15},
    {"to_string", 0, 15}, {"to_number", 0, 15}, {"json", 0, 2}, {"catch_error", 0, 15},
    {"expand", 0, 3}, {"expand_once", 0, 3}, {"expand_bfs", 0, 3}, {"expand_bfs_once", 0, 3}, {"take_while", 0, 3}, {"skip_while", 0, 3}, {"drop_while", 0, 3}, {"count", 0, 3}, {"count_by", 0, 3}, {"interpret", 0, 2}, {"is_alpha", 0, 2}, {"is_digit", 0, 2}, {"replace", 0, 2}, {"concat", 0, 3}, {"base64", 0, 8}, {"chunks", 0, 3}, {"deepcopy", 0, 15}, {"changes", 0, 15}, {"windows", 0, 3},
};
typedef struct { Str *k, *in; int m, gone; } RenEnt;
#define REN_N 512
static RenEnt *ren_table(VM *vm) {
    RenEnt *t = (RenEnt *)__atomic_load_n(&vm->rentab, __ATOMIC_ACQUIRE);
    if (t) return t;
    t = (RenEnt *)calloc(REN_N, sizeof(RenEnt));
    for (int pass = 0; pass < 2; pass++) {
        const RenDef *d = pass ? GONE_DEFS : REN_DEFS; size_t cnt = pass ? sizeof GONE_DEFS / sizeof GONE_DEFS[0] : sizeof REN_DEFS / sizeof REN_DEFS[0];
        for (size_t i = 0; i < cnt; i++) {
            Str *k = S(vm, d[i].nw); unsigned h = (unsigned)(((uintptr_t)k >> 4) * 2654435761u) % REN_N;
            while (t[h].k && t[h].k != k) h = (h + 1) % REN_N;
            if (t[h].k == k) { if (pass) continue; }   /* новое имя главнее старого с тем же написанием (rev, uniq, …) */
            t[h].k = k; t[h].in = pass ? NULL : S(vm, d[i].in); t[h].m = d[i].m; t[h].gone = pass;
        }
    }
    void *exp = NULL;
    if (!__atomic_compare_exchange_n(&vm->rentab, &exp, t, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { free(t); t = (RenEnt *)exp; }
    return t;
}
/* *gone = 1 — имя убрано (остаются только функции пользователя и глобальные функции); иначе возвращается внутреннее имя */
static Str *method_vis(VM *vm, Value recv, Str *name, Env *env, int *gone) {
    RenEnt *t = ren_table(vm);
    unsigned h = (unsigned)(((uintptr_t)name >> 4) * 2654435761u) % REN_N;
    *gone = 0;
    while (t[h].k) {
        if (t[h].k == name) {
            int rm = (recv.t == T_ARR || recv.t == T_STREAM) ? RM_A : recv.t == T_STR ? RM_S : recv.t == T_OBJ ? RM_O : RM_N;
            if (!(t[h].m & rm)) return name;
            if (rm == RM_O) return name;                      /* у объектов поля и свои методы главнее */
            if (t[h].gone) { *gone = 1; return name; }
            if (env) { int cr = 0; Var *uv = env_find_o(env, name, &cr, vm->own); if (uv && uv->v.t == T_FN) return name; }   /* функция пользователя главнее */
            return t[h].in;
        }
        h = (h + 1) % REN_N;
    }
    return name;
}

static int is_method_name(const char *m) {
    for (size_t i = 0; i < sizeof REN_DEFS / sizeof REN_DEFS[0]; i++) if (!strcmp(m, REN_DEFS[i].nw)) return 1;   /* rev(xs), uniq(xs), keep(xs, f) */
    for (size_t i = 0; i < sizeof GONE_DEFS / sizeof GONE_DEFS[0]; i++) if (!strcmp(m, GONE_DEFS[i].nw)) return 0;
    for (int i = 0; ARR_METHODS[i]; i++) if (!strcmp(m, ARR_METHODS[i])) return 1;
    for (int i = 0; STR_METHODS[i]; i++) if (!strcmp(m, STR_METHODS[i])) return 1;
    return 0;
}
static int is_arr_only_name(const char *m) {
    static const char *names[] = { "copy", "dcopy", "len", "last", "reverse", "contains", "index_of", "join", "min", "max", "pop", "remove", "insert", NULL };
    for (int i = 0; names[i]; i++) if (!strcmp(m, names[i])) return 1;
    return 0;
}
/* Вызов метода по имени. found=0 — такого метода нет (вызывающий пробует поле объекта). */
/* ---------------------------------------------------------------- f.catch_error(h): перехват ошибок выполнения */
static Value err_from_vm(VM *vm) {   /* vm->err: "RuntimeError (line N): текст" или "RecursionError: текст" */
    const char *m = vm->err, *kind = "RuntimeError"; int line = vm->errline;
    static const char *const KINDS[] = { "RuntimeError", "SyntaxError", "RecursionError", NULL };
    for (int k = 0; KINDS[k]; k++) {
        size_t kl = strlen(KINDS[k]);
        if (strncmp(m, KINDS[k], kl) != 0) continue;
        kind = KINDS[k]; m += kl;
        if (!strncmp(m, " (line ", 7)) { int ln = atoi(m + 7); const char *q = strstr(m, "): "); if (q) { m = q + 3; if (ln > 0) line = ln; } }
        else if (!strncmp(m, ": ", 2)) m += 2;
        break;
    }
    Obj *ex = obj_new(vm);
    obj_set(vm, ex, S(vm, "kind"), V_str(cstr(vm, kind)));
    obj_set(vm, ex, S(vm, "line"), V_int(line));
    return V_err_ex(vm, m, ex);
}
/* 1 — вызов завершился (значение в *out), 0 — ошибка (значение-ошибка в *out) */
static int prot_call(VM *vm, Value f, Value *args, int n, int line, Value *out) {
    jmp_buf jb, *saved = vm->jbp;
    int sdepth = vm->depth, smax = vm->maxdepth, snmk = vm->nmk, siter = vm->iter, sfi = vm->fn_iter, scur = vm->curline;
    int sctl = vm->ctl, sloop = vm->loopcall, sinl = vm->inl;
    vm->jbp = &jb;
    if (setjmp(jb)) {
        vm->jbp = saved; vm->depth = sdepth; vm->maxdepth = smax; vm->nmk = snmk; vm->iter = siter; vm->fn_iter = sfi; vm->curline = scur;
        vm->ctl = sctl; vm->loopcall = sloop; vm->inl = sinl;
        *out = err_from_vm(vm);
        return 0;
    }
    Value r = call_fn(vm, f, args, n, 0, line, NULL);
    vm->jbp = saved;
    if (r.t == T_ERR) { *out = r; return 0; }
    *out = r; return 1;
}
static Value call_caught(VM *vm, Fn *w, Value *args, int nargs, int line) {
    Value r;
    if (prot_call(vm, *w->target, args, nargs, line, &r)) return r;
    Value h = *w->chand;
    return call_fn(vm, h, &r, 1, 0, line, NULL);
}
static int is_deferred_call(Fn *f) { return f->target && !f->mname && f->nb >= 0 && !f->chand; }
static Value fn_catch_error(VM *vm, Value recv, Value *a, int n, int line) {
    if (n != 1 || !(a[0].t == T_FN || a[0].t == T_NAT)) rt(vm, line, ".on_error(h) needs one function: h receives the error, e.g. risky.on_error(e -> 0)");
    if (recv.t == T_FN && is_deferred_call(recv.u.fn)) {   /* f:(args).catch_error(h): вызвать сразу */
        Value r;
        if (prot_call(vm, recv, NULL, 0, line, &r)) return r;
        return call_fn(vm, a[0], &r, 1, 0, line, NULL);
    }
    Fn *w = (Fn *)amalloc(vm, sizeof(Fn));
    w->target = (Value *)amalloc(vm, sizeof(Value)); *w->target = recv;
    w->chand = (Value *)amalloc(vm, sizeof(Value)); *w->chand = a[0];
    w->bline = line; w->nb = -2;
    if (recv.t == T_FN) w->name = recv.u.fn->name;
    Value v = V_none(); v.t = T_FN; v.u.fn = w; return v;
}


static Value call_method_vis(VM *vm, Value recv, Str *name, Value *a, int n, Node *callee, Env *env, int line, int *found) {
    int gone; Str *vn = method_vis(vm, recv, name, env, &gone);
    if (gone) { int f = 0; Value r = ufcs_call(vm, recv, name, a, n, callee, env, line, &f); *found = f; return r; }
    if (vn != name && recv.t == T_ARR && vn->len == 6 && !memcmp(vn->s, "remove", 6) && 0) {}
    return call_method(vm, recv, vn, a, n, callee, env, line, found);
}
static Value call_method(VM *vm, Value recv, Str *name, Value *a, int n, Node *callee, Env *env, int line, int *found) {
    int f = 0; Value r;
    *found = 1;
    if (recv.t == T_STR && n == 0 && (MEQ(name->s, "min") || MEQ(name->s, "max"))) {   /* символ с наименьшим / наибольшим кодом */
        Value cs = call_method(vm, recv, S(vm, "chars"), a, 0, callee, env, line, found); return call_method(vm, cs, name, a, 0, callee, env, line, found);
    }
    if ((recv.t == T_ARR || recv.t == T_STREAM || recv.t == T_STR) && n >= 1) {
        const char *nm = name->s;
        if (is_callable(a[0]) && n == 1 && (MEQ(nm, "min") || MEQ(nm, "max"))) name = S(vm, nm[1] == 'i' ? "min_by" : "max_by");   /* max(f) — по ключу */
        else if (is_callable(a[0]) && n == 1 && (MEQ(nm, "sum") || MEQ(nm, "avg"))) { Value m = call_method(vm, recv, S(vm, "map"), a, 1, callee, env, line, found); return call_method(vm, m, name, a, 0, callee, env, line, found); }
        else if (recv.t == T_STR && is_callable(a[0]) && n == 1 && MEQ(nm, "count")) { Value cs = call_method(vm, recv, S(vm, "chars"), a, 0, callee, env, line, found); return call_method(vm, cs, name, a, 1, callee, env, line, found); }
        else if (MEQ(nm, "sort") && a[n - 1].t == T_NAT && !strcmp(nat_name(a[n - 1].u.nat), "desc")) {   /* sort(desc), sort(f, desc): по убыванию, равные остаются в исходном порядке */
            Value rv = call_method(vm, recv, S(vm, "reverse"), a, 0, callee, env, line, found);
            Value sr = call_method(vm, rv, name, a, n - 1, callee, env, line, found);
            return call_method(vm, sr, S(vm, "reverse"), a, 0, callee, env, line, found);
        }
    }
    if ((recv.t == T_ARR || recv.t == T_STREAM) && MEQ(name->s, "to_obj")) {   /* [[k, v], …] → объект */
        Obj *o = obj_new(vm); Iter *it = iter_new(vm, recv, line); Value x;
        while (iter_next(vm, it, &x)) {
            if (x.t != T_ARR || x.u.a->n != 2) rt(vm, line, "to_obj expects pairs [key, value], got %s", type_of(x));
            obj_set(vm, o, key_str(vm, arr_at(x.u.a, 0)), arr_at(x.u.a, 1));
        }
        return V_obj(o);
    }
    if ((recv.t == T_NONE || recv.t == T_ERR) && is_universal(name->s)) {   /* type, str, put, putln есть у любого значения, в том числе у none и error */
        r = ufcs_call(vm, recv, name, a, n, callee, env, line, &f); if (f) return r;
    }
    switch (recv.t) {
        case T_NONE: rt(vm, line, "cannot access \".%s\" of none", name->s); break;
        case T_ARR: case T_STREAM:
            r = iter_method(vm, recv, name, a, n, line, &f); if (f) return r;
            if (recv.t == T_STREAM && !is_arr_only_name(name->s)) { r = ufcs_call(vm, recv, name, a, n, callee, env, line, &f); if (f) return r; }   /* функция пользователя получает поток как есть (он может быть бесконечным) */
            r = arr_only_method(vm, stream_to_arr(vm, recv), name, a, n, callee, env, line, &f, recv.t == T_STREAM); if (f) return r;
            r = ufcs_call(vm, recv, name, a, n, callee, env, line, &f); if (f) return r;
            no_method(vm, line, "array", name->s, ARR_METHODS, env); break;
        case T_STR:
            r = str_method(vm, recv.u.s, name, a, n, env, line, &f); if (f) return r;
            {   /* остальные методы потоков работают над символами: "abc".map(f), "a1b".filter(f); filter/take_while/skip_while возвращают строку */
                Value cs; iter_of(vm, recv, &cs, line);
                r = iter_method(vm, cs, name, a, n, line, &f);
                if (f) {
                    if (MEQ(name->s, "filter") || MEQ(name->s, "take_while") || MEQ(name->s, "skip_while")) {
                        Value sep = V_str(S(vm, "")); int f2 = 0;
                        return arr_only_method(vm, stream_to_arr(vm, r), S(vm, "join"), &sep, 1, callee, env, line, &f2, 1);
                    }
                    return r;
                }
            }
            r = ufcs_call(vm, recv, name, a, n, callee, env, line, &f); if (f) return r;
            no_method(vm, line, "string", name->s, STR_METHODS, env); break;
        case T_BYTES:
            r = bytes_method(vm, recv, name, a, n, line, &f); if (f) return r;
            r = ufcs_call(vm, recv, name, a, n, callee, env, line, &f); if (f) return r;
            no_method(vm, line, "bytes", name->s, BYTES_METHODS, env); break;
        case T_INT: case T_FLT: case T_DEC:
            if (MEQ(name->s, "fixed")) {   /* x.fixed(k): ровно k знаков после точки */
                if (n != 1) rt(vm, line, "fixed(k) takes one argument");
                coerce_int(&a[0]); if (a[0].t != T_INT || a[0].u.i < 0 || a[0].u.i > 40) rt(vm, line, "fixed(k): k must be an int from 0 to 40");
                int k = (int)a[0].u.i; char buf[512];
                if (recv.t == T_INT) { SB sb; sb_init(vm, &sb); Str *is = to_str(vm, recv, 1); sb_add(&sb, is->s, is->len); if (k) { sb_c(&sb, '.'); for (int i = 0; i < k; i++) sb_c(&sb, '0'); } return V_str(sb_str(&sb)); }
                if (recv.t == T_DEC) { snprintf(buf, sizeof buf, "%.*f", k, as_f(recv)); return V_str(S(vm, buf)); }
                { double x = recv.u.f, sc = fabs(x) * pow(10.0, k);   /* точная середина округляется от нуля, как в JS */
                  if (sc < 4e15 && sc - floor(sc) == 0.5) x = (x < 0 ? -1 : 1) * (floor(sc) + 1) / pow(10.0, k);
                  snprintf(buf, sizeof buf, "%.*f", k, x); }
                return V_str(S(vm, buf));
            }
            if (MEQ(name->s, "to_string")) { if (n > 0 && recv.t == T_INT) return to_str_base(vm, recv, a[0], line); return V_str(to_str(vm, recv, 1)); }
            if (MEQ(name->s, "to_int")) return recv.t == T_INT ? recv : recv.t == T_DEC ? dec_to_int(vm, recv, 2) : to_int_checked(vm, trunc(recv.u.f));
            if (MEQ(name->s, "to_float")) { if (vm->prec > 0) { Value d = to_dec(vm, recv); if (d.t == T_DEC) return d; } return V_flt(as_f(recv)); }
            r = ufcs_call(vm, recv, name, a, n, callee, env, line, &f); if (f) return r;
            no_method(vm, line, "number", name->s, NUM_METHODS, env); break;
        case T_BOOL:
            r = ufcs_call(vm, recv, name, a, n, callee, env, line, &f); if (f) return r;
            { static const char *const none_l[] = { NULL }; no_method(vm, line, "bool", name->s, none_l, env); } break;
        case T_ERR:
            if (MEQ(name->s, "message")) return V_str(recv.u.s);
            if (MEQ(name->s, "or")) { if (n != 1) rt(vm, line, ".or(default) needs one argument"); return a[0]; }
            if (MEQ(name->s, "catch_error")) {   /* значение-ошибка: h(e); так работает и f(x).catch_error(h), если f вернула error */
                if (n != 1 || !(a[0].t == T_FN || a[0].t == T_NAT)) rt(vm, line, ".on_error(h) needs one function");
                return call_fn(vm, a[0], &recv, 1, 0, line, NULL);
            }
            { Obj *ex = err_ex(recv); if (ex && obj_find(ex, name) >= 0) { rt(vm, line, "\"%s\" is a field of the error, not a method: write e.%s without ()", name->s, name->s); } }
            rt(vm, line, "an error value has fields .message, .kind, .line (and .status, .body, .headers for http errors) and the methods .on_error(h) and .or(default)"); break;
        case T_OBJ:
            if (obj_find(recv.u.o, name) >= 0) { *found = 0; return V_none(); }
            if (MEQ(name->s, "remove")) {   /* o.remove(key): убирает ключ, возвращает его значение (none, если ключа не было) */
                require_mutable(vm, callee ? callee->a : NULL, env, line);
                need_args(vm, n, 1, "remove", line);
                Obj *o = recv.u.o; obj_norm(o);
                int i = obj_find(o, key_str(vm, a[0]));
                if (i < 0) return V_none();
                Value old = o->v[i];
                memmove(o->k + i, o->k + i + 1, sizeof(Str *) * (size_t)(o->n - i - 1));
                memmove(o->v + i, o->v + i + 1, sizeof(Value) * (size_t)(o->n - i - 1));
                o->n--;
                if (o->h) { if (o->n >= 16) obj_rehash(vm, o); else o->h = NULL; }
                return old;
            }
            r = obj_method(vm, recv.u.o, name, a, n, &f); if (f) return r;
            { r = ufcs_call(vm, recv, name, a, n, callee, env, line, &f); if (f) return r; }
            *found = 0; return V_none();
        case T_TYPE: rt(vm, line, "type %s has no member .%s", recv.u.td->name->s, name->s); break;
        default:
            if (MEQ(name->s, "catch_error")) return fn_catch_error(vm, recv, a, n, line);
            if (MEQ(name->s, "from")) {
                Value st = mk_stream(vm, SK_FROM, V_none(), recv, line, 1, 0);
                st.u.sm->other = n ? a[0] : V_none(); return st;
            }
            r = ufcs_call(vm, recv, name, a, n, callee, env, line, &f); if (f) return r;
            rt(vm, line, "function has only .from(value) and .on_error(handler)"); break;
    }
    *found = 0; return V_none();
}

/* o.name без вызова: поле объекта (иначе none); у ошибки — message */
static Value get_member(VM *vm, Value o, Str *name, Node *n, Env *env) {
    int line = n ? n->line : 0;
    int gc = n ? n->col : -1;
    if ((o.t == T_NONE || (o.t == T_ERR && !(err_ex(o) && obj_find(err_ex(o), name) >= 0))) && is_universal(name->s)) { int found = 0; Value r = call_method_vis(vm, o, name, NULL, 0, n, env, line, &found); if (found) return r; }
    if (o.t == T_NONE) rtc(vm, gc, line, "cannot access \".%s\" of none", name->s);
    if (o.t == T_OBJ) {
        int j = obj_find(o.u.o, name); if (j >= 0) return o.u.o->v[j];
        static const char *const Z[] = { "keys", "values", "items", "paths", "nodes" };   /* o.paths без скобок: поля нет - это метод */
        for (int i = 0; i < 5; i++) if (!strcmp(name->s, Z[i])) { int found = 0; Value r = call_method_vis(vm, o, name, NULL, 0, n, env, line, &found); if (found) return r; }
        return V_none();
    }
    if (o.t == T_ERR) {
        if (!strcmp(name->s, "message")) return V_str(o.u.s);
        Obj *ex = err_ex(o); if (ex) { int j = obj_find(ex, name); if (j >= 0) return ex->v[j]; }
        return V_none();
    }
    if (o.t == T_FN || o.t == T_NAT) { Var *ub = strcmp(name->s, "from") ? env_find(env, name, NULL) : NULL; if (strcmp(name->s, "catch_error") && (!ub || !(ub->v.t == T_FN || ub->v.t == T_NAT))) rtc(vm, gc, line, "function has only .from(value) and .on_error(handler)"); }
    if (o.t == T_STR || o.t == T_ARR || o.t == T_STREAM || o.t == T_INT || o.t == T_FLT || o.t == T_DEC || o.t == T_BOOL) {   /* x.f без скобок = f(x) */
        int found = 0; Value r = call_method_vis(vm, o, name, NULL, 0, n, env, line, &found);
        if (found) return r;
        { if (now_named(name->s)) rtc(vm, gc, line, "%s has no method .%s (it is now %s)", type_of(o), name->s, now_named(name->s)); rtc(vm, gc, line, "%s has no method .%s", type_of(o), name->s); }
    }
    if (o.t == T_FN || o.t == T_NAT) { /* w.upper без вызова — ссылка на метод с привязанным получателем */
        Fn *b = (Fn *)amalloc(vm, sizeof(Fn));
        b->name = name; b->mname = name; b->bline = line;
        b->target = (Value *)amalloc(vm, sizeof(Value)); *b->target = o;
        Value v = V_none(); v.t = T_FN; v.u.fn = b; return v;
    }
    rtc(vm, gc, line, "%s has no field .%s", type_of(o), name->s);
    return V_none();
}

/* ---------------------------------------------------------------- слежение: x.changes / x.guard(f)
   Цель — переменная (Var.w) или поле объекта (Obj.w). Присваивание идёт через watch_store_*: правило-охранник, запись, затем
   синхронный вызов подписчиков. Подписчик — цепочка обычных стадий потока (wh, sel, take, skip, take_while, window, …) над источником SK_WATCH:
   значение подкладывается в источник, цепочка тянется один раз. Если источник не прочитан (take исчерпан), подписка снимается. */
typedef struct WReg { Iter *chain, *base; Value fn; int active; } WReg;
struct WTgt { Obj *obj; Str *name; Value guard; WReg *regs; int nr, cr; };
typedef struct WTgt WTgt;

static int watch_new(VM *vm) {
    if (vm->nwt == vm->cwt) { vm->cwt = vm->cwt ? vm->cwt * 2 : 8; vm->wt = (WTgt **)realloc(vm->wt, sizeof(WTgt *) * (size_t)vm->cwt); }
    WTgt *t = (WTgt *)calloc(1, sizeof(WTgt)); t->guard = V_none();
    vm->wt[vm->nwt] = t; g_watching = 1; vm->jit = 0;
    return vm->nwt++;
}
static int watch_pure_path(Node *r) { while (r && r->type == N_MEMBER) r = r->a; return r && r->type == N_IDENT; }
static int obj_has_field(Value v, const char *nm) { if (v.t != T_OBJ) return 0; for (int i = 0; i < v.u.o->n; i++) if (!strcmp(v.u.o->k[i]->s, nm)) return 1; return 0; }
/* номер цели слежения для выражения r (x или a.b.c), либо -1: тогда это обычный вызов/поле с таким именем */
static int watch_find(VM *vm, Node *r, Env *env, const char *what, int line) {
    if (r->type == N_IDENT) {
        int cr = 0; Var *f = env_find_cx(env, r, &cr);
        if (!f || obj_has_field(f->v, what)) return -1;
        if (!f->mut) rt(vm, line, "\"%s\" is a constant (declared with =): nothing to watch", r->name->s);
        if (!f->w) { int i = watch_new(vm); f->w = i + 1; }
        return f->w - 1;
    }
    if (r->type == N_MEMBER && watch_pure_path(r->a)) {
        Value c = ev(vm, r->a, env);
        if (c.t != T_OBJ) return -1;
        int j = obj_find(c.u.o, r->name);
        if (j >= 0 && obj_has_field(c.u.o->v[j], what)) return -1;
        Str *key = j >= 0 ? c.u.o->k[j] : r->name;
        for (int i = 0; i < vm->nwt; i++) if (vm->wt[i]->obj == c.u.o && !strcmp(vm->wt[i]->name->s, key->s)) return i;
        int i = watch_new(vm); vm->wt[i]->obj = c.u.o; vm->wt[i]->name = key; c.u.o->w = 1;
        return i;
    }
    return -1;
}
static int watch_changes(VM *vm, Node *n, Env *env, Value *out) {
    int i = watch_find(vm, n->a, env, "diffs", n->line);
    if (i < 0) return 0;
    Value v = mk_stream(vm, SK_WATCH, V_none(), V_none(), n->line, 1, 0); v.u.sm->k = i; *out = v; return 1;
}
static int watch_guard(VM *vm, Node *n, Env *env, Value *out) {
    int i = watch_find(vm, n->a->a, env, "guard", n->line);
    if (i < 0) return 0;
    Value g = ev(vm, n->list[0], env);
    if (g.t != T_NONE && !is_callable(g)) rtn(vm, n, "guard expects a function (or none to remove the guard), got %s", type_of(g));
    vm->wt[i]->guard = g; esc_all(vm); *out = V_none(); return 1;
}
static int watch_source(Value v) {
    while (v.t == T_STREAM) { if (v.u.sm->kind == SK_WATCH) return 1; v = v.u.sm->up; }
    return 0;
}
static void watch_fire(VM *vm, WTgt *t, Value nv, Value old, int line) {
    for (int i = 0; i < t->nr; i++) {
        WReg *r = &t->regs[i]; if (!r->active) continue;
        Value ev = nv;
        if (r->base->st) { Arr *p = arr_new(vm, 2); arr_push(vm, p, nv); arr_push(vm, p, old); ev = V_arr(p); }
        r->base->x = ev; r->base->flag = 1;
        if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
        Value x; int got = iter_next(vm, r->chain, &x);
        int unread = r->base->flag; r->base->flag = 0;
        if (got) {
            if (r->base->st && x.t == T_ARR && r->fn.t == T_FN && r->fn.u.fn->ncl >= 1 && r->fn.u.fn->cl[0].np >= 2) {
                Value two[2] = { arr_at(x.u.a, 0), arr_at(x.u.a, 1) }; call_fn(vm, r->fn, two, 2, 0, line, NULL);
            } else call_fn(vm, r->fn, &x, 1, 0, line, NULL);
            if (vm->ctl) { int c = vm->ctl; vm->ctl = 0; if (c == 2) r->active = 0; }
        } else if (unread) r->active = 0;
        vm->depth--;
    }
}
static Value watch_apply_guard(VM *vm, WTgt *t, Value nv, int line) {
    if (t->guard.t == T_NONE) return nv;
    Value r = call_fn(vm, t->guard, &nv, 1, 0, line, NULL);
    if (vm->nmk && is_ptr_val(r)) esc_all(vm);
    return r;
}
static Value watch_store_var(VM *vm, Var *f, Value nv, int line) {
    WTgt *t = vm->wt[f->w - 1];
    nv = watch_apply_guard(vm, t, nv, line);
    Value old = f->v; f->v = nv;
    if (!val_eq(old, nv)) watch_fire(vm, t, nv, old, line);
    return nv;
}
static Value watch_store_field(VM *vm, Obj *o, Str *k, Value nv, int line) {
    WTgt *t = NULL;
    for (int i = 0; i < vm->nwt; i++) if (vm->wt[i]->obj == o && !strcmp(vm->wt[i]->name->s, k->s)) { t = vm->wt[i]; break; }
    if (!t) { obj_set(vm, o, k, nv); return nv; }
    nv = watch_apply_guard(vm, t, nv, line);
    int j = obj_find(o, k); Value old = j >= 0 ? o->v[j] : V_none();
    if (vm->nmk && is_ptr_val(nv)) esc_container(vm, o);
    obj_set(vm, o, k, nv);
    if (!val_eq(old, nv)) watch_fire(vm, t, nv, old, line);
    return nv;
}
static Value watch_register(VM *vm, Node *n, Value src, Value f) {
    Iter *it = iter_new(vm, src, n->line), *base = it;
    for (Iter *q = it; q; q = q->up) {
        base = q;
        switch (q->kind) {
            case SK_SCAN: case SK_CHUNK: case SK_FLAT: case SK_FLATMAP: case SK_ZIP: case SK_CYCLE: case SK_REPEAT: case SK_EXPAND: case SK_EXPANDB:
                rtn(vm, n, "this stage cannot be used on a change stream (supported: keep, map, take, skip, takew, dropw, wnds, enum, uniq, scan)");
        }
        if (q->kind == SK_WATCH) break;
    }
    WTgt *t = vm->wt[base->k];
    if (t->nr == t->cr) { t->cr = t->cr ? t->cr * 2 : 4; t->regs = (WReg *)realloc(t->regs, sizeof(WReg) * (size_t)t->cr); }
    WReg *r = &t->regs[t->nr++]; r->chain = it; r->base = base; r->fn = f; r->active = 1;
    esc_all(vm);
    return V_none();
}
