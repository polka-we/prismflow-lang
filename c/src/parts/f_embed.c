/* ---------------------------------------------------------------- вызов функций из хоста (Python и др.)
   Значения передаются байтовой строкой (little-endian):
   N none, t true, z false, i int64, I большое целое (u8 знак, u32 n, n * u32 по основанию 1e9),
   d double, D decimal (u32 n, текст), s строка, b bytes (u32 n, байты), a массив (u32 n, элементы),
   o объект (u32 n, пары: u32 длина ключа, ключ, значение), E значение-ошибка (u32 n, текст), f функция. */
#define EMB_DEPTH 200

typedef struct { unsigned char *p; size_t n, cap; } EOut;
static void eput(VM *vm, EOut *o, const void *d, size_t n) {
    if (o->n + n > o->cap) {
        size_t nc = o->cap ? o->cap : 256; while (nc < o->n + n) nc *= 2;
        unsigned char *np = (unsigned char *)realloc(o->p, nc);
        if (!np) rt(vm, 0, "out of memory");
        o->p = np; o->cap = nc;
    }
    if (n) memcpy(o->p + o->n, d, n);
    o->n += n;
}
static void etag(VM *vm, EOut *o, char t) { eput(vm, o, &t, 1); }
static void eu32(VM *vm, EOut *o, uint32_t x) { eput(vm, o, &x, 4); }
static void eblob(VM *vm, EOut *o, char t, const char *s, size_t n) { etag(vm, o, t); eu32(vm, o, (uint32_t)n); eput(vm, o, s, n); }

static void emb_enc(VM *vm, EOut *o, Value v, int depth) {
    if (depth > EMB_DEPTH) rt(vm, 0, "value is nested too deeply to pass to the host (does an array contain itself?)");
    switch (v.t) {
        case T_NONE: etag(vm, o, 'N'); break;
        case T_BOOL: etag(vm, o, v.u.b ? 't' : 'z'); break;
        case T_INT: etag(vm, o, 'i'); eput(vm, o, &v.u.i, 8); break;
        case T_BIG: { Big *b = v.u.big; unsigned char neg = b->sign < 0; etag(vm, o, 'I'); eput(vm, o, &neg, 1); eu32(vm, o, (uint32_t)b->n); eput(vm, o, b->d, (size_t)b->n * 4); break; }
        case T_FLT: etag(vm, o, 'd'); eput(vm, o, &v.u.f, 8); break;
        case T_DEC: { char *t = dec_text(v); size_t n = strlen(t); etag(vm, o, 'D'); eu32(vm, o, (uint32_t)n); eput(vm, o, t, n); free(t); break; }
        case T_STR: eblob(vm, o, 's', v.u.s->s, (size_t)v.u.s->len); break;
        case T_ERR: eblob(vm, o, 'E', v.u.s->s, (size_t)v.u.s->len); break;
        case T_BYTES: eblob(vm, o, 'b', v.u.s->s, (size_t)v.u.s->len); break;
        case T_ARR: { Arr *a = v.u.a; etag(vm, o, 'a'); eu32(vm, o, (uint32_t)a->n); for (int i = 0; i < a->n; i++) emb_enc(vm, o, arr_at(a, i), depth + 1); break; }
        case T_OBJ: {
            Obj *ob = v.u.o; obj_norm(ob); etag(vm, o, 'o'); eu32(vm, o, (uint32_t)ob->n);
            for (int i = 0; i < ob->n; i++) { eu32(vm, o, (uint32_t)ob->k[i]->len); eput(vm, o, ob->k[i]->s, (size_t)ob->k[i]->len); emb_enc(vm, o, ob->v[i], depth + 1); }
            break;
        }
        case T_STREAM: { volatile Value a = V_arr(stream_to_arr(vm, v)); emb_enc(vm, o, a, depth); break; }
        case T_FN: case T_NAT: case T_TYPE: etag(vm, o, 'f'); break;
        default: rt(vm, 0, "a %s cannot be passed to the host", type_name(v));
    }
}

typedef struct { const unsigned char *p, *end; } EIn;
static const unsigned char *eget(VM *vm, EIn *in, size_t n) {
    if ((size_t)(in->end - in->p) < n) rt(vm, 0, "bad argument data");
    const unsigned char *r = in->p; in->p += n; return r;
}
static uint32_t egetu32(VM *vm, EIn *in) { uint32_t x; memcpy(&x, eget(vm, in, 4), 4); return x; }
static Value emb_dec(VM *vm, EIn *in, int depth) {
    if (depth > EMB_DEPTH) rt(vm, 0, "argument is nested too deeply");
    char t = (char)*eget(vm, in, 1);
    switch (t) {
        case 'N': return V_none();
        case 't': case 'z': { Value v = V_none(); v.t = T_BOOL; v.u.b = t == 't'; return v; }
        case 'i': { int64_t x; memcpy(&x, eget(vm, in, 8), 8); return V_int(x); }
        case 'I': {
            int neg = *eget(vm, in, 1); uint32_t n = egetu32(vm, in);
            const unsigned char *d = eget(vm, in, (size_t)n * 4);
            Big *b = big_alloc(vm, (int)n); memcpy(b->d, d, (size_t)n * 4); b->sign = neg ? -1 : 1; return big_norm(b);
        }
        case 'd': { double x; memcpy(&x, eget(vm, in, 8), 8); return V_flt(x); }
        case 'D': {
            uint32_t n = egetu32(vm, in); const char *s = (const char *)eget(vm, in, n);
            Value r = dec_parse_str(vm, s, (int)n);
            if (r.t == T_NONE) rt(vm, 0, "cannot convert this Decimal (nan and inf are not supported)");
            return r;
        }
        case 's': { uint32_t n = egetu32(vm, in); const char *s = (const char *)eget(vm, in, n); Value v = V_none(); v.t = T_STR; v.u.s = mkstr(vm, s, (int)n); return v; }
        case 'b': { uint32_t n = egetu32(vm, in); const unsigned char *s = eget(vm, in, n); return bytes_make(vm, s, n); }
        case 'a': {
            uint32_t n = egetu32(vm, in); if (n > (size_t)(in->end - in->p)) rt(vm, 0, "bad argument data");
            Arr *a = arr_new(vm, (int)n); volatile Value r = V_arr(a);
            for (uint32_t i = 0; i < n; i++) arr_push(vm, a, emb_dec(vm, in, depth + 1));
            return r;
        }
        case 'o': {
            uint32_t n = egetu32(vm, in); Obj *o = obj_new(vm); volatile Value r = V_obj(o);
            for (uint32_t i = 0; i < n; i++) { uint32_t kl = egetu32(vm, in); const char *k = (const char *)eget(vm, in, kl); Str *ks = intern(vm, k, (int)kl); obj_set(vm, o, ks, emb_dec(vm, in, depth + 1)); }
            return r;
        }
    }
    rt(vm, 0, "bad argument data");
    return V_none();
}

static Var *emb_find(VM *vm, const char *name) {
    Env *e = vm->user; size_t l = strlen(name);
    for (int i = 0; i < e->n; i++) if ((size_t)e->vars[i].name->len == l && !memcmp(e->vars[i].name->s, name, l)) return &e->vars[i];
    return NULL;
}

/* общая часть prism_call и prism_get: args == NULL — прочитать значение, иначе вызвать функцию */
static PrismResult emb_invoke(PrismVM *p, const char *name, const unsigned char *args, size_t alen, unsigned char **out, size_t *olen) {
    PrismResult res; memset(&res, 0, sizeof res);
    VM *vm = &p->vm;
    EOut *volatile eo = NULL;
    *out = NULL; *olen = 0;
    vm->depth = 0; vm->err[0] = 0; vm->errline = 0; vm->errcol = -1; vm->curcol = -1; vm->rtcol = -1; vm->curline = 0; vm->own = 0; tls_own = 0; vm->nmk = 0; vm->iter = 0; vm->ctl = 0;
    vm->jbp = &vm->jb; vm->curtask = NULL; vm->maxdepth = vm->userdepth ? vm->userdepth : PRISM_MAX_DEPTH; vm->inl = 0;
    vm->ntasks = 0; vm->nall = 0; vm->mainTask = NULL; vm->shutdown = 0;
    vm->gc_base = __builtin_frame_address(0);
#ifdef PRISM_THREADS
    vm->gc_thr = (unsigned long)pthread_self();
#endif
    if (setjmp(vm->jb)) {
        char keep[sizeof vm->err]; int kl = vm->errline; memcpy(keep, vm->err, sizeof keep);
        sched_shutdown(vm);
        memcpy(vm->err, keep, sizeof keep); vm->errline = kl;
        if (eo) { free(eo->p); free(eo); }
        res.ok = 0; res.line = vm->errline;
        snprintf(res.message, sizeof res.message, "%s", vm->err[0] ? vm->err : "InternalError");
        if (vm->err[0]) add_context(res.message, sizeof res.message, vm->msrc, vm->errline, vm->errcol);
        return res;
    }
    Var *x = emb_find(vm, name);
    if (!x) rt(vm, 0, "undefined name \"%s\"", name);
    volatile Value r = x->v;
    if (args) {
        EIn in; in.p = args; in.end = args + alen;
        uint32_t n = egetu32(vm, &in); if (n > alen) rt(vm, 0, "bad argument data");
        Value *volatile av = (Value *)amalloc(vm, sizeof(Value) * (size_t)(n ? n : 1));
        for (uint32_t i = 0; i < n; i++) av[i] = emb_dec(vm, &in, 0);
        r = call_fn(vm, r, av, (int)n, 0, 0, NULL);
        vm->ctl = 0;
        if (r.t == T_TASK) {   /* функция с await / time.wait: дождаться результата */
            Task *volatile t = r.u.task; t->awaited = 1;
            sched_drain(vm);
            if (t->hasErr) task_rethrow(vm, t);
            r = t->value;
        } else sched_drain(vm);
    }
    eo = (EOut *)calloc(1, sizeof(EOut)); if (!eo) rt(vm, 0, "out of memory");
    emb_enc(vm, eo, r, 0);
    sched_shutdown(vm);
    *out = eo->p; *olen = eo->n; free(eo);
    res.ok = 1;
    return res;
}
PrismResult prism_call(PrismVM *p, const char *name, const void *args, size_t alen, unsigned char **out, size_t *olen) {
    static const unsigned char none[4] = { 0, 0, 0, 0 };
    return emb_invoke(p, name, args ? (const unsigned char *)args : none, args ? alen : 4, out, olen);
}
PrismResult prism_get(PrismVM *p, const char *name, unsigned char **out, size_t *olen) { return emb_invoke(p, name, NULL, 0, out, olen); }
char *prism_names(PrismVM *p) {
    Env *e = p->vm.user; size_t n = 1;
    for (int i = 0; i < e->n; i++) n += (size_t)e->vars[i].name->len + 1;
    char *s = (char *)malloc(n), *w = s; if (!s) return NULL;
    for (int i = 0; i < e->n; i++) { memcpy(w, e->vars[i].name->s, (size_t)e->vars[i].name->len); w += e->vars[i].name->len; *w++ = '\n'; }
    *w = 0;
    return s;
}
void prism_release(void *ptr) { free(ptr); }
