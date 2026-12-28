/* ---------------------------------------------------------------- вызов функций из хоста (Python и др.)
   Значения передаются байтовой строкой (little-endian):
   N none, t true, z false, i int64, I большое целое (u8 знак, u32 n, n * u32 по основанию 1e9),
   d double, D decimal (u32 n, текст), s строка, b bytes (u32 n, байты), a массив (u32 n, элементы),
   o объект (u32 n, пары: u32 длина ключа, ключ, значение), E значение-ошибка (u32 n, текст),
   f функция Prism (u32 номер; хост -> VM: тот же объект), h функция хоста (u32 номер), g функция верхнего уровня по имени (u32 n, имя). */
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

/* функция, отданная хосту, живёт в vm->exp, пока хост её не отпустит */
static uint32_t emb_export(VM *vm, Value v) {
    esc_all(vm);   /* не откатывать память итерации, в которой функция создана */
    if (!vm->exp) { vm->exp = arr_new(vm, 8); vm->expfree = arr_new(vm, 8); }
    if (vm->expfree->n) { Value id = arr_at(vm->expfree, --vm->expfree->n); arr_set(vm, vm->exp, id.u.i, v); return (uint32_t)id.u.i; }
    arr_push(vm, vm->exp, v);
    return (uint32_t)(vm->exp->n - 1);
}
static Var *emb_find(VM *vm, const char *name, size_t l);
static Value emb_host_fn(VM *vm, uint32_t id) {
    esc_all(vm);
    Fn *f = (Fn *)amalloc(vm, sizeof(Fn));
    f->target = (Value *)amalloc(vm, sizeof(Value)); *f->target = V_int((int64_t)id);
    f->nb = -3; f->name = S(vm, "host function");
    if (vm->nhl == vm->caphl) {
        int nc = vm->caphl ? vm->caphl * 2 : 64; struct HostRef *nl = (struct HostRef *)realloc(vm->hl, sizeof *nl * (size_t)nc);
        if (!nl) rt(vm, 0, "out of memory");
        vm->hl = nl; vm->caphl = nc;
    }
    vm->hl[vm->nhl].p = f; vm->hl[vm->nhl].id = id; vm->nhl++;
    Value v = V_none(); v.t = T_FN; v.u.fn = f; return v;
}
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
        case T_FN:
            if (v.u.fn->target && v.u.fn->nb == -3) { etag(vm, o, 'h'); eu32(vm, o, (uint32_t)v.u.fn->target->u.i); break; }   /* функция хоста возвращается хосту как есть */
            etag(vm, o, 'f'); eu32(vm, o, emb_export(vm, v)); break;
        case T_NAT: case T_TYPE: etag(vm, o, 'f'); eu32(vm, o, emb_export(vm, v)); break;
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
        case 'h': return emb_host_fn(vm, egetu32(vm, in));
        case 'f': { uint32_t id = egetu32(vm, in); if (!vm->exp || id >= (uint32_t)vm->exp->n) rt(vm, 0, "this function no longer exists"); return arr_at(vm->exp, (int)id); }
        case 'g': { uint32_t n = egetu32(vm, in); const char *nm = (const char *)eget(vm, in, n); Var *x = emb_find(vm, nm, n); if (!x) rt(vm, 0, "this function no longer exists"); return x->v; }
    }
    rt(vm, 0, "bad argument data");
    return V_none();
}

static Var *emb_find(VM *vm, const char *name, size_t l) {
    Env *e = vm->user;
    for (int i = 0; i < e->n; i++) if ((size_t)e->vars[i].name->len == l && !memcmp(e->vars[i].name->s, name, l)) return &e->vars[i];
    return NULL;
}

/* вызов функции хоста из программы. Хост не должен разрывать стек longjmp: он возвращает код, ошибку поднимаем здесь */
static Value host_call(VM *vm, Fn *f, Value *args, int nargs, int line) {
    if (vm->wid) rt(vm, line, "host (Python) functions cannot be called inside ::par");
    if (!vm->hostfn) rt(vm, line, "host functions are not available here");
    esc_all(vm);
    EOut o; memset(&o, 0, sizeof o);
    uint32_t n = (uint32_t)nargs; eu32(vm, &o, n);
    for (int i = 0; i < nargs; i++) emb_enc(vm, &o, args[i], 0);
    unsigned char *out = NULL; size_t olen = 0;
    int bad = vm->hostfn(vm->hostud, (uint32_t)f->target->u.i, o.p, o.n, &out, &olen);
    free(o.p);
    free(vm->encbuf); vm->encbuf = out;   /* освободится при следующем вызове, даже если разбор ниже прервётся ошибкой */
    if (bad) rt(vm, line, "%.*s", (int)(olen < 400 ? olen : 400), out ? (const char *)out : "host function failed");
    EIn in; in.p = out; in.end = out + olen;
    Value r = emb_dec(vm, &in, 0);
    free(vm->encbuf); vm->encbuf = NULL;
    return r;
}

enum { EMB_GET, EMB_CALL, EMB_VALUE };   /* прочитать имя; вызвать по имени; вызвать функцию по номеру */
static PrismResult emb_invoke(PrismVM *p, int mode, const char *name, uint32_t id, const unsigned char *args, size_t alen, unsigned char **out, size_t *olen) {
    PrismResult res; memset(&res, 0, sizeof res);
    VM *vm = &p->vm;
    EOut *volatile eo = NULL;
    *out = NULL; *olen = 0;
    int nested = vm->busy;   /* хост вызвал программу из функции, которую вызвала программа */
    if (nested && vm->curtask) { snprintf(res.message, sizeof res.message, "cannot call back into this module from a callback of an async function"); return res; }
    jmp_buf jb, *saved = vm->jbp;
    int sdepth = vm->depth, smax = vm->maxdepth, snmk = vm->nmk, siter = vm->iter, sfi = vm->fn_iter, scur = vm->curline, sctl = vm->ctl, sloop = vm->loopcall, sinl = vm->inl;
    if (nested) {
        esc_all(vm);
        if (vm->depth + 8 > vm->maxdepth) { snprintf(res.message, sizeof res.message, "RecursionError: maximum recursion depth exceeded"); return res; }
        vm->depth += 8;   /* каждый переход хост -> программа занимает заметно больше стека */
        vm->jbp = &jb;
    } else {
        vm->depth = 0; vm->err[0] = 0; vm->errline = 0; vm->errcol = -1; vm->curcol = -1; vm->rtcol = -1; vm->curline = 0; vm->own = 0; tls_own = 0; vm->nmk = 0; vm->iter = 0; vm->ctl = 0;
        vm->jbp = &vm->jb; vm->curtask = NULL; vm->maxdepth = vm->userdepth ? vm->userdepth : PRISM_MAX_DEPTH; vm->inl = 0;
        vm->ntasks = 0; vm->nall = 0; vm->mainTask = NULL; vm->shutdown = 0;
        vm->gc_base = __builtin_frame_address(0);
#ifdef PRISM_THREADS
        vm->gc_thr = (unsigned long)pthread_self();
#endif
    }
    vm->busy = nested + 1;
    if (setjmp(*(nested ? &jb : &vm->jb))) {
        char keep[sizeof vm->err]; int kl = vm->errline; memcpy(keep, vm->err, sizeof keep);
        if (!nested) sched_shutdown(vm);
        memcpy(vm->err, keep, sizeof keep); vm->errline = kl;
        if (eo) { free(eo->p); free(eo); }
        res.ok = 0; res.line = vm->errline;
        snprintf(res.message, sizeof res.message, "%s", vm->err[0] ? vm->err : "InternalError");
        if (vm->err[0]) add_context(res.message, sizeof res.message, vm->msrc, vm->errline, vm->errcol);
        goto done;
    }
    {
        volatile Value r = V_none();
        if (mode == EMB_VALUE) {
            if (!vm->exp || id >= (uint32_t)vm->exp->n) rt(vm, 0, "this function no longer exists");
            r = arr_at(vm->exp, (int)id);
        } else {
            Var *x = emb_find(vm, name, strlen(name));
            if (!x) rt(vm, 0, "undefined name \"%s\"", name);
            r = x->v;
        }
        if (mode != EMB_GET) {   /* args: u32 число позиционных, значения, u32 число именованных, (u32 длина, имя, значение) */
            EIn in; in.p = args; in.end = args + alen;
            uint32_t n = egetu32(vm, &in); if (n > alen) rt(vm, 0, "bad argument data");
            Value *volatile av = (Value *)amalloc(vm, sizeof(Value) * (size_t)(n ? n : 1));
            for (uint32_t i = 0; i < n; i++) av[i] = emb_dec(vm, &in, 0);
            uint32_t nk = egetu32(vm, &in); if (nk > 64) rt(vm, 0, "too many named arguments");
            if (nk) {
                Str *nn[64]; Value nv[64];
                for (uint32_t i = 0; i < nk; i++) { uint32_t l = egetu32(vm, &in); const char *k = (const char *)eget(vm, &in, l); nn[i] = intern(vm, k, (int)l); nv[i] = emb_dec(vm, &in, 0); }
                r = call_named(vm, r, av, (int)n, nn, nv, (int)nk, 0);
            } else r = call_fn(vm, r, av, (int)n, 0, 0, NULL);
            vm->ctl = 0;
            if (r.t == T_TASK) {   /* функция с await / time.wait: дождаться результата */
                if (nested) rt(vm, 0, "an async function cannot be called from inside a callback");
                Task *volatile t = r.u.task; t->awaited = 1;
                sched_drain(vm);
                if (t->hasErr) task_rethrow(vm, t);
                r = t->value;
            } else if (!nested) sched_drain(vm);
        }
        eo = (EOut *)calloc(1, sizeof(EOut)); if (!eo) rt(vm, 0, "out of memory");
        emb_enc(vm, eo, r, 0);
        if (!nested) {
            sched_shutdown(vm);
            /* много функций хоста накопилось: проверить, какие ещё нужны */
            if (vm->nhl > (vm->hlnext > 1000 ? vm->hlnext : 1000)) { gc_collect(vm); vm->hlnext = vm->nhl * 2; }
        }
        *out = eo->p; *olen = eo->n; free(eo);
        res.ok = 1;
    }
done:
    vm->busy = nested;
    if (nested) {
        vm->jbp = saved; vm->depth = sdepth; vm->maxdepth = smax; vm->nmk = snmk; vm->iter = siter; vm->fn_iter = sfi; vm->curline = scur; vm->ctl = sctl; vm->loopcall = sloop; vm->inl = sinl;
        esc_all(vm); vm->err[0] = 0;
    }
    return res;
}
PrismResult prism_call(PrismVM *p, const char *name, const void *args, size_t alen, unsigned char **out, size_t *olen) {
    static const unsigned char none[8] = { 0 };
    return emb_invoke(p, EMB_CALL, name, 0, args ? (const unsigned char *)args : none, args ? alen : 8, out, olen);
}
PrismResult prism_call_value(PrismVM *p, uint32_t fn, const void *args, size_t alen, unsigned char **out, size_t *olen) {
    static const unsigned char none[8] = { 0 };
    return emb_invoke(p, EMB_VALUE, "", fn, args ? (const unsigned char *)args : none, args ? alen : 8, out, olen);
}
PrismResult prism_get(PrismVM *p, const char *name, unsigned char **out, size_t *olen) { return emb_invoke(p, EMB_GET, name, 0, NULL, 0, out, olen); }
void prism_drop(PrismVM *p, uint32_t fn) {
    VM *vm = &p->vm;
    if (!vm->exp || fn >= (uint32_t)vm->exp->n || arr_at(vm->exp, (int)fn).t == T_NONE) return;
    jmp_buf jb, *saved = vm->jbp; vm->jbp = &jb;
    if (!setjmp(jb)) { esc_all(vm); arr_set(vm, vm->exp, (int64_t)fn, V_none()); arr_push(vm, vm->expfree, V_int((int64_t)fn)); }
    vm->jbp = saved;
}
void prism_set_host_handler(PrismVM *p, PrismHostFn fn, void *user) { p->vm.hostfn = fn; p->vm.hostud = user; }
int prism_host_dead(PrismVM *p, uint32_t *ids, int max) {
    VM *vm = &p->vm; int n = vm->ndead < max ? vm->ndead : max;
    if (n > 0) { memcpy(ids, vm->dead + vm->ndead - n, sizeof(uint32_t) * (size_t)n); vm->ndead -= n; }
    return n;
}
char *prism_names(PrismVM *p) {
    Env *e = p->vm.user; size_t n = 1;
    for (int i = 0; i < e->n; i++) n += (size_t)e->vars[i].name->len + 1;
    char *s = (char *)malloc(n), *w = s; if (!s) return NULL;
    for (int i = 0; i < e->n; i++) { memcpy(w, e->vars[i].name->s, (size_t)e->vars[i].name->len); w += e->vars[i].name->len; *w++ = '\n'; }
    *w = 0;
    return s;
}
void *prism_alloc(size_t n) { return malloc(n ? n : 1); }
void prism_release(void *ptr) { free(ptr); }
