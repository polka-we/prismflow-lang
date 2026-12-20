/* ---------------------------------------------------------------- нативные модули (.so) через C ABI: include/prism_ext.h
 * Выключено по умолчанию (vm->natdir == NULL). Значения передаются «ручками» (индекс в таблице на один вызов);
 * ошибки API не прерывают нативный код longjmp-ом — они запоминаются и становятся RuntimeError после возврата. */
#if defined(__unix__) || defined(__APPLE__) || defined(__ANDROID__)
#define PRISM_NATIVE 1
#include <dlfcn.h>
#endif

static Mod *mod_add(VM *vm, const char *nm, const char *src, size_t len);
static Value nat_ext_dispatch(VM *vm, Value *a, int n);
static Value stream_materialize(VM *vm, Value v);

struct PrismCtx { VM *vm; Value *h; int n, cap; int failed; char err[300]; };
struct PrismReg { VM *vm; Obj *o; const char *mod; int failed; char err[300]; };
static PrismFn EXTFN[MAX_NATS];
static char EXTMOD[MAX_NATS];   /* 1 — это нативная функция */

static void cx_fail(PrismCtx *c, const char *fmt, ...) {
    if (c->failed) return;
    va_list ap; va_start(ap, fmt); vsnprintf(c->err, sizeof c->err, fmt, ap); va_end(ap);
    c->failed = 1;
}
static PrismV cx_new(PrismCtx *c, Value v) {
    if (c->failed) return 0;
    if (c->n + 1 >= c->cap) {
        if (c->cap >= (1 << 26)) { cx_fail(c, "too many values in one native call"); return 0; }
        int nc = c->cap ? c->cap * 2 : 32;
        Value *nh = (Value *)realloc(c->h, sizeof(Value) * (size_t)nc);
        if (!nh) { cx_fail(c, "out of memory"); return 0; }
        c->h = nh; c->cap = nc;
    }
    c->h[++c->n] = v;
    return (PrismV)c->n;
}
static Value cx_get(PrismCtx *c, PrismV v) {
    if (v == 0) return V_none();
    if (v < 0 || v > c->n) { cx_fail(c, "invalid value handle %d", (int)v); return V_none(); }
    return c->h[v];
}
/* выполнить код, который может упасть через longjmp (память), не пропуская прыжок сквозь чужие кадры */
#define CX_TRY(c) jmp_buf cx_jb, *cx_sv = (c)->vm->jbp; (c)->vm->jbp = &cx_jb; if (setjmp(cx_jb)) { (c)->vm->jbp = cx_sv; cx_fail((c), "%s", (c)->vm->err); return 0; }
#define CX_END(c) ((c)->vm->jbp = cx_sv)

static int h_kind(PrismCtx *c, PrismV hv) {
    Value v = cx_get(c, hv);
    switch (v.t) { case T_NONE: return PRISM_K_NONE; case T_BOOL: return PRISM_K_BOOL; case T_INT: return PRISM_K_INT; case T_FLT: return PRISM_K_FLOAT;
        case T_STR: return PRISM_K_STR; case T_BYTES: return PRISM_K_BYTES; case T_ARR: return PRISM_K_ARRAY; case T_OBJ: return PRISM_K_OBJECT; case T_ERR: return PRISM_K_ERROR; default: return PRISM_K_OTHER; }
}
static int h_get_bool(PrismCtx *c, PrismV hv) { Value v = cx_get(c, hv); if (v.t != T_BOOL) { cx_fail(c, "expected bool, got %s", type_of(v)); return 0; } return v.u.b; }
static int64_t h_get_int(PrismCtx *c, PrismV hv) { Value v = cx_get(c, hv); if (v.t != T_INT) { cx_fail(c, "expected int, got %s", type_of(v)); return 0; } return v.u.i; }
static double h_get_float(PrismCtx *c, PrismV hv) {
    Value v = cx_get(c, hv);
    if (v.t == T_FLT) return v.u.f;
    if (v.t == T_INT) return (double)v.u.i;
    cx_fail(c, "expected a number, got %s", type_of(v)); return 0;
}
static const char *h_get_str(PrismCtx *c, PrismV hv, size_t *len) {
    Value v = cx_get(c, hv);
    if (v.t != T_STR && v.t != T_BYTES) { cx_fail(c, "expected string or bytes, got %s", type_of(v)); if (len) *len = 0; return ""; }
    if (len) *len = (size_t)v.u.s->len;
    return v.u.s->s;
}
static size_t h_length(PrismCtx *c, PrismV hv) {
    Value v = cx_get(c, hv);
    if (v.t == T_STR || v.t == T_BYTES) return (size_t)v.u.s->len;
    if (v.t == T_ARR) return (size_t)v.u.a->n;
    if (v.t == T_OBJ) return (size_t)v.u.o->n;
    cx_fail(c, "expected string, array or object, got %s", type_of(v)); return 0;
}
static PrismV h_index(PrismCtx *c, PrismV hv, size_t i) {
    Value v = cx_get(c, hv);
    if (v.t != T_ARR) { cx_fail(c, "expected array, got %s", type_of(v)); return 0; }
    if (i >= (size_t)v.u.a->n) { cx_fail(c, "array index %zu out of range (length %d)", i, v.u.a->n); return 0; }
    return cx_new(c, arr_at(v.u.a, (int)i));
}
static PrismV h_field(PrismCtx *c, PrismV hv, const char *name) {
    Value v = cx_get(c, hv);
    if (v.t != T_OBJ) { cx_fail(c, "expected object, got %s", type_of(v)); return 0; }
    CX_TRY(c)
    Str *k = mkstr(c->vm, name, (int)strlen(name));
    CX_END(c);
    int i = obj_find(v.u.o, k);
    return i < 0 ? 0 : cx_new(c, v.u.o->v[i]);
}
static const char *h_key_at(PrismCtx *c, PrismV hv, size_t i, size_t *len) {
    Value v = cx_get(c, hv);
    if (v.t != T_OBJ) { cx_fail(c, "expected object, got %s", type_of(v)); if (len) *len = 0; return ""; }
    obj_norm(v.u.o);
    if (i >= (size_t)v.u.o->n) { cx_fail(c, "object field index %zu out of range", i); if (len) *len = 0; return ""; }
    if (len) *len = (size_t)v.u.o->k[i]->len;
    return v.u.o->k[i]->s;
}
static PrismV h_value_at(PrismCtx *c, PrismV hv, size_t i) {
    Value v = cx_get(c, hv);
    if (v.t != T_OBJ) { cx_fail(c, "expected object, got %s", type_of(v)); return 0; }
    obj_norm(v.u.o);
    if (i >= (size_t)v.u.o->n) { cx_fail(c, "object field index %zu out of range", i); return 0; }
    return cx_new(c, v.u.o->v[i]);
}
static size_t h_read_floats(PrismCtx *c, PrismV hv, double *buf, size_t cap) {
    Value v = cx_get(c, hv);
    if (v.t != T_ARR) { cx_fail(c, "expected array, got %s", type_of(v)); return 0; }
    Arr *a = v.u.a; size_t n = (size_t)a->n, m = n < cap ? n : cap;
    if (a->kind == AK_FLT) { if (m) memcpy(buf, a->raw, m * sizeof(double)); return n; }
    for (size_t i = 0; i < m; i++) {
        Value x = arr_at(a, (int)i);
        if (x.t == T_FLT) buf[i] = x.u.f; else if (x.t == T_INT) buf[i] = (double)x.u.i;
        else { cx_fail(c, "array item %zu: expected a number, got %s", i, type_of(x)); return 0; }
    }
    return n;
}
static size_t h_read_ints(PrismCtx *c, PrismV hv, int64_t *buf, size_t cap) {
    Value v = cx_get(c, hv);
    if (v.t != T_ARR) { cx_fail(c, "expected array, got %s", type_of(v)); return 0; }
    Arr *a = v.u.a; size_t n = (size_t)a->n, m = n < cap ? n : cap;
    if (a->kind == AK_INT) { if (m) memcpy(buf, a->raw, m * sizeof(int64_t)); return n; }
    for (size_t i = 0; i < m; i++) {
        Value x = arr_at(a, (int)i);
        if (x.t != T_INT) { cx_fail(c, "array item %zu: expected int, got %s", i, type_of(x)); return 0; }
        buf[i] = x.u.i;
    }
    return n;
}
static PrismV h_mk_bool(PrismCtx *c, int b) { return cx_new(c, V_bool(b)); }
static PrismV h_mk_int(PrismCtx *c, int64_t x) { return cx_new(c, V_int(x)); }
static PrismV h_mk_float(PrismCtx *c, double x) { return cx_new(c, V_flt(x)); }
static PrismV h_mk_str(PrismCtx *c, const char *s, size_t len) {
    if (len > 0x7fffffffu - 16) { cx_fail(c, "string is too long"); return 0; }
    CX_TRY(c)
    Value v = V_str(mkstr(c->vm, s ? s : "", (int)len));
    CX_END(c);
    return cx_new(c, v);
}
static PrismV h_mk_array(PrismCtx *c, size_t cap) {
    CX_TRY(c)
    Value v = V_arr(arr_new(c->vm, cap > (1u << 26) ? (1 << 26) : (int)cap));
    CX_END(c);
    return cx_new(c, v);
}
static PrismV h_mk_object(PrismCtx *c) {
    CX_TRY(c)
    Value v = V_obj(obj_new(c->vm));
    CX_END(c);
    return cx_new(c, v);
}
static PrismV h_mk_error(PrismCtx *c, const char *msg) {
    CX_TRY(c)
    Value v = V_err(c->vm, msg ? msg : "error");
    CX_END(c);
    return cx_new(c, v);
}
static PrismV h_mk_floats(PrismCtx *c, const double *buf, size_t n) {
    if (n > (1u << 28)) { cx_fail(c, "array is too long"); return 0; }
    CX_TRY(c)
    Arr *a = arr_new_k(c->vm, (int)n, AK_FLT);
    CX_END(c);
    if (n) memcpy(a->raw, buf, n * sizeof(double));
    a->n = (int)n;
    return cx_new(c, V_arr(a));
}
static PrismV h_mk_ints(PrismCtx *c, const int64_t *buf, size_t n) {
    if (n > (1u << 28)) { cx_fail(c, "array is too long"); return 0; }
    CX_TRY(c)
    Arr *a = arr_new_k(c->vm, (int)n, AK_INT);
    CX_END(c);
    if (n) memcpy(a->raw, buf, n * sizeof(int64_t));
    a->n = (int)n;
    return cx_new(c, V_arr(a));
}
static int h_push(PrismCtx *c, PrismV ha, PrismV hv) {
    Value a = cx_get(c, ha), x = cx_get(c, hv);
    if (c->failed) return 1;
    if (a.t != T_ARR) { cx_fail(c, "expected array, got %s", type_of(a)); return 1; }
    jmp_buf jb, *sv = c->vm->jbp; c->vm->jbp = &jb;
    if (setjmp(jb)) { c->vm->jbp = sv; cx_fail(c, "%s", c->vm->err); return 1; }
    arr_push(c->vm, a.u.a, x);
    c->vm->jbp = sv;
    return 0;
}
static int h_set_field(PrismCtx *c, PrismV ho, const char *name, PrismV hv) {
    Value o = cx_get(c, ho), x = cx_get(c, hv);
    if (c->failed) return 1;
    if (o.t != T_OBJ) { cx_fail(c, "expected object, got %s", type_of(o)); return 1; }
    jmp_buf jb, *sv = c->vm->jbp; c->vm->jbp = &jb;
    if (setjmp(jb)) { c->vm->jbp = sv; cx_fail(c, "%s", c->vm->err); return 1; }
    obj_set(c->vm, o.u.o, mkstr(c->vm, name, (int)strlen(name)), x);
    c->vm->jbp = sv;
    return 0;
}
static PrismV h_mk_bytes(PrismCtx *c, const void *data, size_t len) {
    if (len > 268435456u) { cx_fail(c, "bytes are too long"); return 0; }
    CX_TRY(c)
    Value v = bytes_make(c->vm, data ? data : "", len);
    CX_END(c);
    return cx_new(c, v);
}
static const void *h_get_bytes(PrismCtx *c, PrismV hv, size_t *len) {
    Value v = cx_get(c, hv);
    if (v.t != T_BYTES && v.t != T_STR) { cx_fail(c, "expected bytes, got %s", type_of(v)); if (len) *len = 0; return ""; }
    if (len) *len = (size_t)v.u.s->len;
    return v.u.s->s;
}
static void h_fail(PrismCtx *c, const char *msg) { cx_fail(c, "%s", msg ? msg : "native function failed"); }

/* регистрация */
static int rg_add(PrismReg *r, const char *name, Value v) {
    if (r->failed) return 1;
    VM *vm = r->vm;
    jmp_buf jb, *sv = vm->jbp; vm->jbp = &jb;
    if (setjmp(jb)) { vm->jbp = sv; r->failed = 1; snprintf(r->err, sizeof r->err, "%s", vm->err); return 1; }
    obj_set(vm, r->o, mkstr(vm, name, (int)strlen(name)), v);
    vm->jbp = sv;
    return 0;
}
static int h_add_fn(PrismReg *r, const char *name, PrismFn fn) {
    if (r->failed || !name || !fn) return 1;
    char full[300]; snprintf(full, sizeof full, "%s.%s", r->mod, name);
    int id = -1;
    for (int i = 0; i < NNATS; i++) if (EXTMOD[i] && EXTFN[i] == fn && !strcmp(NATNAMES[i], full)) { id = i; break; }
    if (id < 0) {
        if (NNATS >= MAX_NATS) { r->failed = 1; snprintf(r->err, sizeof r->err, "too many native functions (limit %d)", MAX_NATS); return 1; }
        id = NNATS++;
        char *nm = (char *)malloc(strlen(full) + 1); if (!nm) { r->failed = 1; snprintf(r->err, sizeof r->err, "out of memory"); return 1; }
        strcpy(nm, full);
        NATS[id] = NULL; NATNAMES[id] = nm; EXTFN[id] = fn; EXTMOD[id] = 1;
        NATS[id] = nat_ext_dispatch;
    }
    return rg_add(r, name, V_nat(id));
}
static int h_add_int(PrismReg *r, const char *name, int64_t v) { return rg_add(r, name, V_int(v)); }
static int h_add_float(PrismReg *r, const char *name, double v) { return rg_add(r, name, V_flt(v)); }
static int h_add_str(PrismReg *r, const char *name, const char *s) {
    if (r->failed) return 1;
    jmp_buf jb, *sv = r->vm->jbp; r->vm->jbp = &jb;
    if (setjmp(jb)) { r->vm->jbp = sv; r->failed = 1; snprintf(r->err, sizeof r->err, "%s", r->vm->err); return 1; }
    Value v = V_str(mkstr(r->vm, s ? s : "", (int)strlen(s ? s : "")));
    r->vm->jbp = sv;
    return rg_add(r, name, v);
}

static const PrismHost PHOST = {
    PRISM_ABI, (uint32_t)sizeof(PrismHost),
    h_add_fn, h_add_int, h_add_float, h_add_str,
    h_kind, h_get_bool, h_get_int, h_get_float, h_get_str, h_length, h_index, h_field, h_key_at, h_value_at, h_read_floats, h_read_ints,
    h_mk_bool, h_mk_int, h_mk_float, h_mk_str, h_mk_array, h_mk_object, h_mk_error, h_mk_floats, h_mk_ints, h_push, h_set_field, h_fail,
    h_mk_bytes, h_get_bytes
};

/* вызов нативной функции из программы */
static Value nat_ext_dispatch(VM *vm, Value *a, int n) {
    int id = vm->curnat;
    if (id < 0 || id >= MAX_NATS || !EXTMOD[id]) rt(vm, 0, "internal error: native function table");
    const char *nm = NATNAMES[id];
    if (vm->wid) rt(vm, vm->curline, "native function %s cannot be called inside ::par", nm);
    PrismCtx c; memset(&c, 0, sizeof c); c.vm = vm;
    PrismV stackv[8]; PrismV *argv = stackv;
    if (n > 8) { argv = (PrismV *)malloc(sizeof(PrismV) * (size_t)n); if (!argv) rt(vm, 0, "out of memory"); }
    for (int i = 0; i < n; i++) argv[i] = cx_new(&c, a[i].t == T_STREAM ? stream_materialize(vm, a[i]) : a[i]);   /* потоки приходят как массивы */
    PrismV r = c.failed ? 0 : EXTFN[id](&c, n, argv);
    Value out = c.failed ? V_none() : cx_get(&c, r);
    if (argv != stackv) free(argv);
    free(c.h);
    if (c.failed) { char m[320]; snprintf(m, sizeof m, "%s", c.err); rt(vm, vm->curline, "%s: %s", nm, m); }
    return out;
}

/* from("name") → <natdir>/name.so */
static Mod *mod_native(VM *vm, const char *nm) {
#ifdef PRISM_NATIVE
    if (!vm->natdir) return NULL;
    if (strchr(nm, '/') || strchr(nm, '\\') || strstr(nm, "..")) return NULL;
    static const char *pat[] = { "%s/%s.so", "%s/lib%s.so", "%s/%s.dylib", "%s/lib%s.dylib", NULL };
    char path[1100]; int found = 0;
    for (int i = 0; pat[i]; i++) { snprintf(path, sizeof path, pat[i], vm->natdir, nm); if (access(path, R_OK) == 0) { found = 1; break; } }
    if (!found) return NULL;
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) { const char *e = dlerror(); rt(vm, vm->curline, "native module \"%s\": cannot load: %s", nm, e ? e : "unknown error"); }
    typedef int (*InitFn)(const PrismHost *, PrismReg *);
    InitFn init; void *sym = dlsym(h, "prism_module_init");
    if (!sym) { dlclose(h); rt(vm, vm->curline, "native module \"%s\" has no prism_module_init (is it built with prism_ext.h?)", nm); }
    memcpy(&init, &sym, sizeof init);
    Obj *o = obj_new(vm);
    vm->nogc = 1;   /* нативный модуль может держать значения где угодно */
    PrismReg r; memset(&r, 0, sizeof r); r.vm = vm; r.o = o; r.mod = nm;
    int rc = init(&PHOST, &r);
    if (r.failed) rt(vm, vm->curline, "native module \"%s\": %s", nm, r.err);
    if (rc != 0) rt(vm, vm->curline, "native module \"%s\" refused to load (it was probably built for another ABI version; this Prismflow uses %d)", nm, PRISM_ABI);
    Mod *m = mod_add(vm, nm, "", 0);
    m->exp = o; m->state = 2;
    return m;
#else
    (void)vm; (void)nm; return NULL;
#endif
}
