/* ===== сборщик мусора: пометка и очистка всей арены =====
   Объекты не перемещаются. Корни — стек C с регистрами, структура VM, таблицы интерпретатора вне арены.
   Разметка консервативная: любое слово, указывающее внутрь объекта, считается ссылкой (ошибиться можно только
   в сторону «оставить лишнее»). Сборщик работает, лишь когда видит все ссылки: нет задач, par, серверных потоков,
   нативных модулей и слежения; иначе память ведёт себя как раньше. */
typedef struct GBlk { Block *b; char *lo, *hi; uint64_t *starts; uint32_t *prev; } GBlk;   /* prev[w] — последнее начало объекта перед словом w карты: внутрь большого объекта не идти шагами */
typedef struct GC { GBlk *bl; size_t nbl; uintptr_t min, max; Hdr **st; size_t sp, cap; int failed; } GC;

static int gc_ok(VM *vm) {
    if (!vm->gc || vm->nogc || vm->curtask || vm->prog_hw || vm->srv_on || g_par_active || !vm->gc_base || g_watching) return 0;
#ifdef PRISM_THREADS
    if (vm->gc_thr != (unsigned long)pthread_self()) return 0;
#endif
    return only_task(vm);
}
static int gblk_cmp(const void *a, const void *b) { const GBlk *x = (const GBlk *)a, *y = (const GBlk *)b; return x->lo < y->lo ? -1 : x->lo > y->lo; }
static inline void gc_word(GC *g, uintptr_t w) {
    if (w < g->min || w > g->max) return;
    size_t lo = 0, hi = g->nbl;   /* последний блок с lo <= w */
    while (lo < hi) { size_t mid = (lo + hi) / 2; if ((uintptr_t)g->bl[mid].lo <= w) lo = mid + 1; else hi = mid; }
    if (!lo) return;
    GBlk *k = &g->bl[lo - 1];
    if (w > (uintptr_t)k->hi) return;
    size_t i = (w - (uintptr_t)k->lo) / 8;   /* ближайшее начало данных не правее w */
    size_t wi = i >> 6; uint64_t m = k->starts[wi] & (~(uint64_t)0 >> (63 - (i & 63)));
    char *data;
    if (m) data = k->lo + ((wi << 6) + (size_t)(63 - __builtin_clzll(m))) * 8;
    else { if (!k->prev[wi]) return; data = k->lo + (size_t)k->prev[wi] * 8; }   /* начала объектов всегда после заголовка, так что 0 = «нет» */
    Hdr *h = (Hdr *)data - 1;
    if (w > (uintptr_t)data + h->sz || (h->fl & (H_MARK | H_FREE))) return;   /* адрес «за концом» тоже ссылка */
    h->fl |= H_MARK;
    if (g->sp == g->cap) {
        size_t nc = g->cap ? g->cap * 2 : 4096; Hdr **ns = (Hdr **)realloc(g->st, nc * sizeof(Hdr *));
        if (!ns) { g->failed = 1; return; }
        g->st = ns; g->cap = nc;
    }
    g->st[g->sp++] = h;
}
static void gc_scan(GC *g, const void *a, const void *b) {
    for (const uintptr_t *w = (const uintptr_t *)(((uintptr_t)a + 7) & ~(uintptr_t)7); (const void *)(w + 1) <= b; w++) gc_word(g, *w);
}
static void gc_roots(VM *vm, GC *g) {
    gc_scan(g, vm, (char *)vm + sizeof(VM));
    if (vm->tab) gc_scan(g, vm->tab, vm->tab + vm->tabmask + 1);
    gc_scan(g, g_prel, (char *)g_prel + sizeof g_prel);
    gc_scan(g, P10C, (char *)P10C + sizeof P10C);
    gc_scan(g, jp_cache, (char *)jp_cache + sizeof jp_cache);
    gc_scan(g, g_prof, (char *)g_prof + sizeof g_prof);
    GM_LOCK();
    for (GM *m = g_gm.next; m != &g_gm; m = m->next) gc_scan(g, m + 1, (char *)(m + 1) + m->sz);
    GM_UNLOCK();
}
/* функции хоста, на которые в программе больше нет ссылок: хост может их забыть */
static void gc_hosts(VM *vm, GC *g) {
    int w = 0;
    for (int i = 0; i < vm->nhl; i++) {
        char *p = (char *)vm->hl[i].p; int live = 0;
        for (size_t k = 0; k < g->nbl; k++) if (p > g->bl[k].lo && p < g->bl[k].hi) { live = (((Hdr *)p - 1)->fl & H_MARK) != 0; break; }
        if (live) { vm->hl[w++] = vm->hl[i]; continue; }
        if (vm->ndead == vm->capdead) {
            int nc = vm->capdead ? vm->capdead * 2 : 64; uint32_t *nd = (uint32_t *)realloc(vm->dead, sizeof(uint32_t) * (size_t)nc);
            if (!nd) { vm->hl[w++] = vm->hl[i]; continue; }
            vm->dead = nd; vm->capdead = nc;
        }
        vm->dead[vm->ndead++] = vm->hl[i].id;
    }
    vm->nhl = w;
}
__attribute__((noinline)) static void gc_collect(VM *vm) {
    if (!gc_ok(vm) || !vm->blocks) return;
    GC g; memset(&g, 0, sizeof g);
    for (Block *b = vm->blocks; b; b = b->next) g.nbl++;
    g.bl = (GBlk *)calloc(g.nbl, sizeof(GBlk)); if (!g.bl) return;
    { size_t i = 0; for (Block *b = vm->blocks; b; b = b->next, i++) { g.bl[i].b = b; g.bl[i].lo = (char *)(b + 1); g.bl[i].hi = (char *)(b + 1) + b->used; } }
    qsort(g.bl, g.nbl, sizeof(GBlk), gblk_cmp);
    g.min = (uintptr_t)g.bl[0].lo; g.max = (uintptr_t)g.bl[g.nbl - 1].hi;
    for (size_t i = 0; i < g.nbl; i++) {
        GBlk *k = &g.bl[i];
        k->starts = (uint64_t *)calloc((size_t)(k->hi - k->lo) / 512 + 2, sizeof(uint64_t));
        if (!k->starts) goto done;
        size_t nw = (size_t)(k->hi - k->lo) / 512 + 2;
        k->prev = (uint32_t *)malloc(nw * sizeof(uint32_t)); if (!k->prev) goto done;
        for (char *p = k->lo; p < k->hi; ) { Hdr *h = (Hdr *)p; size_t o = (size_t)(p + sizeof(Hdr) - k->lo) / 8; h->fl &= ~H_MARK; k->starts[o >> 6] |= (uint64_t)1 << (o & 63); p += sizeof(Hdr) + h->sz; }
        uint32_t last = 0;
        for (size_t w = 0; w < nw; w++) { k->prev[w] = last; uint64_t m = k->starts[w]; if (m) last = (uint32_t)((w << 6) + (size_t)(63 - __builtin_clzll(m))); }
    }
    vm->freeenv = NULL;                       /* запас окружений и буферы дозаписи не должны удерживать мусор */
    memset(vm->sbuf, 0, sizeof vm->sbuf);
    memset(vm->freebin, 0, sizeof vm->freebin); vm->freebig = NULL; vm->nfree = 0; vm->freemask = 0;
    jmp_buf regs; volatile int dummy = 0; __builtin_unwind_init(); setjmp(regs);
    gc_roots(vm, &g);
    gc_scan(&g, &regs, (char *)&regs + sizeof regs);
    { char *lo = (char *)&dummy, *hi = (char *)vm->gc_base; if (lo < hi) gc_scan(&g, lo, hi); }
    while (g.sp) { Hdr *h = g.st[--g.sp]; if (!(h->fl & H_NOSCAN)) gc_scan(&g, h + 1, (char *)(h + 1) + h->sz); }
    if (g.failed) goto done;                  /* разметка неполная — ничего не освобождаем */
    vm->gcruns++;
    if (vm->nhl) gc_hosts(vm, &g);
    /* отметки, поставленные до сборки, больше не откатываются (свободные куски и освобождённые блоки могли оказаться выше них);
       2 — «из-за сборщика»: свёртка под такой отметкой поставит её заново. Отметки после сборки откатываются как обычно */
    for (int i = 0; i < vm->nmk; i++) if (!vm->mk[i].esc) vm->mk[i].esc = 2;
    size_t live = 0;
    Block *head = vm->blocks;
    for (size_t i = 0; i < g.nbl; i++) {
        Block *b = g.bl[i].b; char *lo = g.bl[i].lo, *hi = g.bl[i].hi, *run = NULL;
        if (b != head) {      /* в блоке не осталось живого: вернуть системе целиком */
            char *p = lo; while (p < hi && !(((Hdr *)p)->fl & H_MARK)) p += sizeof(Hdr) + ((Hdr *)p)->sz;
            if (p >= hi) {
                Block **q = &vm->blocks; while (*q != b) q = &(*q)->next;
                *q = b->next; vm->total -= b->cap; free(b); continue;
            }
        }
        for (char *p = lo; ; ) {
            Hdr *h = (Hdr *)p; int alive = p < hi && (h->fl & H_MARK);
            if (p < hi && !alive) { if (!run) run = p; p += sizeof(Hdr) + h->sz; continue; }
            if (run) {
                if (p >= hi) b->used = (size_t)(run - lo);   /* свободный хвост возвращается блоку */
                if (vm->poison) memset(run, 0xDD, (size_t)(p - run));
                if (p < hi) {
                    Hdr *f = (Hdr *)run; f->sz = (uint32_t)((size_t)(p - run) - sizeof(Hdr)); f->fl = H_FREE;
                    void **slot = f->sz <= 512 ? &vm->freebin[f->sz / 8] : &vm->freebig;
                    *(void **)(f + 1) = *slot; *slot = f + 1; vm->nfree++;
                    if (f->sz && f->sz <= 512) vm->freemask |= (uint64_t)1 << (f->sz / 8 - 1);
                }
                run = NULL;
            }
            if (!alive) break;
            live += sizeof(Hdr) + h->sz; p += sizeof(Hdr) + h->sz;
        }
    }
    vm->gcnext = vm->total + (live > ((size_t)8 << 20) ? live : ((size_t)8 << 20));
done:
    for (size_t i = 0; i < g.nbl; i++) { free(g.bl[i].starts); free(g.bl[i].prev); }
    free(g.bl); free(g.st);
}
