
/* ---------------------------------------------------------------- публичный API */
struct PrismVM { VM vm; };

PrismVM *prism_new(void) {
    PrismVM *volatile p = (PrismVM *)calloc(1, sizeof(PrismVM));
    if (!p) return NULL;
    VM *vm = &p->vm;
    vm->limit = (size_t)256 << 20;
    vm->jit = -1;
    vm->maxrange = 50000000u;
    { /* зерно генератора — от времени и адреса, иначе каждый запуск выдаёт одни и те же «случайные» числа; PRISM_SEED=n задаёт его вручную */
        static unsigned long counter = 0;
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
        uint64_t s = (uint64_t)ts.tv_nsec * 0x9E3779B97F4A7C15ULL ^ (uint64_t)ts.tv_sec * 0xBF58476D1CE4E5B9ULL ^ (uint64_t)(uintptr_t)p ^ (++counter * 0x94D049BB133111EBULL);
        const char *es = getenv("PRISM_SEED");
        if (es && *es) s = (uint64_t)strtoull(es, NULL, 10) * 0x9E3779B97F4A7C15ULL + 1;
        if (!s) s = 0x9E3779B97F4A7C15ULL;
        vm->rng = s;
    }
    vm->jbp = &vm->jb; vm->maxdepth = PRISM_MAX_DEPTH;
    vm->tab = (Intern **)calloc(256, sizeof(Intern *)); vm->tabmask = 255; vm->tabn = 0;
    vm->nthreads = par_default_threads();
    { const char *g = getenv("PRISM_GC"); if (g) { vm->gc = atoi(g) > 0; vm->gc_stress = atoi(g) >= 2; } vm->hnext = (size_t)16 << 20; if (vm->gc_stress) vm->hnext = 0; }
    vm->norewind = getenv("PRISM_NO_REWIND") != NULL; vm->poison = getenv("PRISM_POISON") != NULL;
    if (!vm->tab) { free(p); return NULL; }
    if (setjmp(vm->jb)) { arena_free(vm); free(vm->tab); free(p); return NULL; }
    vm->s_empty = mkstr(vm, "", 0);
    vm->globals = env_new(vm, NULL, 0);
    setup_globals(vm);
    { int pn = 0; Node **pg = parse_program(vm, PRELUDE_SRC, (int)sizeof(PRELUDE_SRC) - 1, &pn); exec_block(vm, pg, pn, vm->globals); vm->ctl = 0; hk_snapshot_prelude(vm); { Env *g = vm->globals; g->bm = (unsigned char *)calloc(ENV_BMBITS / 8, 1); for (int i = 0; g->bm && i < g->n; i++) { unsigned h = ENV_BMH(g->vars[i].name); g->bm[h >> 3] |= (unsigned char)(1u << (h & 7)); } } }   /* библиотека на Prismflow */
    vm->user = env_new(vm, vm->globals, 0);
    return p;
}
void prism_free(PrismVM *p) { if (!p) return; if (p->vm.globals) free(p->vm.globals->bm); srv_close_all(&p->vm); gc_free_all(&p->vm); free(p->vm.froot); free(p->vm.natdir); arena_free(&p->vm); free(p->vm.tab); free(p); }
void prism_set_file_root(PrismVM *p, const char *dir) {
    if (!p || p->vm.sandbox) return;
    free(p->vm.froot); p->vm.froot = NULL;
    if (dir && *dir) { size_t l = strlen(dir); while (l > 1 && (dir[l - 1] == '/')) l--; p->vm.froot = (char *)malloc(l + 1); if (p->vm.froot) { memcpy(p->vm.froot, dir, l); p->vm.froot[l] = 0; } }
}
void prism_set_server(PrismVM *p, int enable) { if (p && !p->vm.sandbox) p->vm.srv_on = enable ? 1 : 0; }
void prism_set_http_handler(PrismVM *p, PrismHttpFn fn, void *user) { if (p && !p->vm.sandbox) { p->vm.http = fn; p->vm.httpud = user; } }
void prism_set_threads(PrismVM *p, int n) { if (p && !p->vm.sandbox) p->vm.nthreads = n < 1 ? 1 : (n > 64 ? 64 : n); }
void prism_set_output(PrismVM *p, PrismWriteFn fn, void *user) { p->vm.out = fn; p->vm.outud = user; }
void prism_set_input(PrismVM *p, PrismReadFn fn, void *user) { p->vm.in = fn; p->vm.inud = user; }
void prism_set_input_ready(PrismVM *p, int (*fn)(void *), void *user) { p->vm.inrdy = fn; p->vm.inrdyud = user; }
void prism_set_gc(PrismVM *p, int on) { if (!p || getenv("PRISM_GC")) return; p->vm.gc = on ? 1 : 0; }
void prism_set_memory_limit(PrismVM *p, size_t bytes) { p->vm.limit = bytes; }
void prism_set_jit(PrismVM *p, int mode) { if (p->vm.sandbox) return; p->vm.jit = mode < 0 ? 0 : mode > 2 ? 2 : mode; }
void prism_set_max_depth(PrismVM *pv, int depth) { VM *v = &pv->vm; v->userdepth = depth > 0 ? depth : 0; v->maxdepth = depth > 0 ? depth : PRISM_MAX_DEPTH; }
void prism_add_module(PrismVM *p, const char *name, const char *source) { if (p && name && source) mod_add(&p->vm, name, source, strlen(source)); }
void prism_set_module_dir(PrismVM *p, const char *dir) { if (!p || p->vm.sandbox) return; VM *v = &p->vm; v->moddir = NULL; if (dir && *dir) { size_t l = strlen(dir); v->moddir = (char *)amalloc(v, l + 1); memcpy(v->moddir, dir, l + 1); } }
void prism_set_native_dir(PrismVM *p, const char *dir) { if (!p || p->vm.sandbox) return; VM *v = &p->vm; free(v->natdir); v->natdir = NULL; if (dir && *dir) { size_t l = strlen(dir); while (l > 1 && dir[l - 1] == '/') l--; v->natdir = (char *)malloc(l + 1); if (v->natdir) { memcpy(v->natdir, dir, l); v->natdir[l] = 0; } } }
const char *prism_version(void) { return PRISM_VERSION; }

/* Контекст ошибки: строка исходника и «^» под столбцом (если он известен). Одинаково в обоих движках. */
static void add_context(char *msg, size_t cap, const char *src, int line, int col) {
    if (line <= 0 || !src || strstr(msg, " in module \"") || strstr(msg, "in {")) return;
    const char *ls = src; for (int k = 1; k < line; k++) { ls = strchr(ls, '\n'); if (!ls) return; ls++; }
    const char *le = strchr(ls, '\n'); size_t ll = le ? (size_t)(le - ls) : strlen(ls);
    if (ll && ls[ll - 1] == '\r') ll--;
    if (ll > 4000) ll = 4000;
    int cs[4096], nc = 0, cpos = -1;   /* начала символов (UTF-8) */
    for (size_t i = 0; i < ll; i++) { if (((unsigned char)ls[i] & 0xC0) != 0x80) { if (col >= 0 && (int)i <= col) cpos = nc; cs[nc++] = (int)i; } }
    cs[nc] = (int)ll;
    if (col < 0 || col > (int)ll) cpos = -1;
    int a = 0, b = nc;
    if (nc > 100) { int c0 = cpos >= 0 ? cpos : 0; a = c0 - 40; if (a < 0) a = 0; b = a + 100; if (b > nc) { b = nc; a = b - 100; } }
    int w = 1; for (int t = line; t >= 10; t /= 10) w++;
    size_t n = strlen(msg); char *o = msg + n; size_t room = cap > n ? cap - n : 0;
    if (room < 32) return;
    size_t k = 0;
    #define PUT(ch) do { if (k + 1 < room) o[k++] = (char)(ch); } while (0)
    PUT('\n'); { char nb[16]; int m = snprintf(nb, sizeof nb, "%*d", w, line); for (int i = 0; i < m; i++) PUT(nb[i]); }
    PUT(' '); PUT('|'); PUT(' ');
    if (a > 0) { PUT('.'); PUT('.'); PUT('.'); }
    for (int i = cs[a]; i < cs[b]; i++) PUT(ls[i] == '\t' ? ' ' : ls[i]);
    if (b < nc) { PUT('.'); PUT('.'); PUT('.'); }
    if (cpos >= 0) {
        PUT('\n'); for (int i = 0; i < w; i++) PUT(' '); PUT(' '); PUT('|'); PUT(' ');
        int sp = cpos - a + (a > 0 ? 3 : 0); for (int i = 0; i < sp; i++) PUT(' '); PUT('^');
    }
    o[k] = 0;
    #undef PUT
}

PrismResult prism_run(PrismVM *p, const char *source) {
    PrismResult res; memset(&res, 0, sizeof res);
    VM *vm = &p->vm;
    vm->depth = 0; vm->err[0] = 0; vm->errline = 0; vm->errcol = -1; vm->curcol = -1; vm->rtcol = -1; vm->msrc = source ? source : ""; vm->curline = 0; vm->own = 0; tls_own = 0; vm->nmk = 0; vm->iter = 0;
    vm->jbp = &vm->jb; vm->curtask = NULL; vm->maxdepth = vm->userdepth ? vm->userdepth : PRISM_MAX_DEPTH; vm->inl = 0;
    vm->ntasks = 0; vm->nall = 0; vm->mainTask = NULL; vm->t0 = now_ms();
    vm->gc_base = __builtin_frame_address(0);
#ifdef PRISM_THREADS
    vm->gc_thr = (unsigned long)pthread_self();
#endif
    if (setjmp(vm->jb)) {
        char keep[sizeof vm->err]; int kl = vm->errline; memcpy(keep, vm->err, sizeof keep);
        sched_shutdown(vm);
        memcpy(vm->err, keep, sizeof keep); vm->errline = kl;
        res.ok = 0; res.line = vm->errline;
        snprintf(res.message, sizeof res.message, "%s", vm->err[0] ? vm->err : "InternalError");
        if (vm->err[0]) add_context(res.message, sizeof res.message, vm->msrc, vm->errline, vm->errcol);
        return res;
    }
    const char *src = source ? source : "";
    int len = (int)strlen(src);
    /* первая строка «// syntax: v1» (старый синтаксис со скобками) этой версией не поддерживается */
    if (!strncmp(src, "// syntax: v1", 13)) fail(vm, 1, "RuntimeError: old syntax (// syntax: v1) is not supported");
    int n = 0;
    Node **prog = parse_program(vm, src, len, &n);
    if (vm->prog_hw) { /* на верхнем уровне есть ожидание: программа сама становится задачей */
        Clause *c = (Clause *)amalloc(vm, sizeof(Clause));
        memset(c, 0, sizeof *c); c->isBlock = 1; c->body = prog; c->nbody = n; c->async = 1;
        Value mt = spawn_task(vm, c, vm->user, 0); vm->mainTask = mt.u.task;
    } else {
        Value top = exec_block(vm, prog, n, vm->user);
        if (vm->ctl == 3) vm->ctl = 0;
        else if (!vm->ctl && top.t == T_STREAM) { Iter *tit = iter_new(vm, top, 0); Value tx; while (iter_next(vm, tit, &tx)) {} }
        if (vm->ctl) { vm->ctl = 0; rt(vm, vm->ctlline, "`next`/`stop` are used outside a loop: they only work directly in the body of a `::` loop or of a stream stage (select, where, ...)"); }
    }
    sched_drain(vm);
    sched_shutdown(vm);
    res.ok = 1;
    return res;
}

typedef struct BufOut { char *b; size_t cap, n; } BufOut;
static void buf_write(const char *t, size_t len, void *u) {
    BufOut *o = (BufOut *)u;
    if (!o->cap) return;
    size_t room = o->cap - 1 - o->n;
    if (len > room) len = room;
    memcpy(o->b + o->n, t, len); o->n += len; o->b[o->n] = 0;
}
int prism_run_to_buffer(const char *source, char *out, size_t outcap, char *err, size_t errcap) {
    if (out && outcap) out[0] = 0;
    if (err && errcap) err[0] = 0;
    PrismVM *p = prism_new();
    if (!p) { if (err && errcap) snprintf(err, errcap, "cannot create VM"); return 1; }
    BufOut bo = { out, out ? outcap : 0, 0 };
    prism_set_output(p, buf_write, &bo);
    PrismResult r = prism_run(p, source);
    prism_free(p);
    if (!r.ok) { if (err && errcap) snprintf(err, errcap, "%s", r.message); return 1; }
    return 0;
}

void prism_set_trace(PrismVM *p, int mode, const char *only, int all) {   /* mode: 0 выкл, 1 трассировка, 2 профайлер */
    (void)p; g_hook = mode; g_trace_all = all; g_trace_only[0] = 0;
    if (only) { strncpy(g_trace_only, only, sizeof g_trace_only - 1); g_trace_only[sizeof g_trace_only - 1] = 0; }
    g_nprof = 0; g_prof_over = 0;
}
static int prof_cmp(const void *a, const void *b) { double x = ((const ProfEnt *)a)->self, y = ((const ProfEnt *)b)->self; return x < y ? 1 : x > y ? -1 : 0; }
char *prism_profile_report(PrismVM *p) {   /* malloc'ed text; освободить free() */
    (void)p; qsort(g_prof, (size_t)g_nprof, sizeof(ProfEnt), prof_cmp);
    size_t cap = 256 + (size_t)g_nprof * 120; char *o = (char *)malloc(cap); if (!o) return NULL;
    size_t n = (size_t)snprintf(o, cap, "[profile] %-24s %10s %12s %12s\n", "function", "calls", "self ms", "total ms");
    double all = 0; for (int i = 0; i < g_nprof; i++) all += g_prof[i].self;
    for (int i = 0; i < g_nprof && n + 120 < cap; i++)
        n += (size_t)snprintf(o + n, cap - n, "[profile] %-24.24s %10lld %12.3f %12.3f  %4.1f%%\n", g_prof[i].name ? g_prof[i].name->s : "lambda", g_prof[i].calls, g_prof[i].self, g_prof[i].tot, all > 0 ? 100.0 * g_prof[i].self / all : 0.0);
    if (g_prof_over) n += (size_t)snprintf(o + n, cap - n, "[profile] (%d more functions not shown)\n", g_prof_over);
    n += (size_t)snprintf(o + n, cap - n, "[profile] note: --profile runs the generic interpreter (no JIT, no closed forms); times are relative\n");
    return o;
}

char *prism_docs(const char *source) { char *md = NULL; doc_scan(source, (int)strlen(source), 0, &md); return md; }

/* Песочница: необратимо выключает файлы, http, сервер, нативные модули, модули-файлы, JIT и потоки ::par. */
void prism_set_sandbox(PrismVM *p) {
    if (!p) return; VM *v = &p->vm;
    free(v->froot); v->froot = NULL; free(v->natdir); v->natdir = NULL; v->moddir = NULL;
    v->srv_on = 0; v->http = NULL; v->httpud = NULL; v->nthreads = 1; v->jit = 0; v->sandbox = 1;
    if (v->sysobj) obj_set(v, v->sysobj, S(v, "sandbox"), V_bool(1));
}
