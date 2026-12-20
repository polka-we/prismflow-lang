
/* ---------------------------------------------------------------- большие целые (int без ограничения) */
/* Модуль хранится по основанию 1e9, младший разряд первым. Всё, что помещается в int64, хранится как T_INT. */
static void rt(VM *vm, int line, const char *fmt, ...);
#define BIG_BASE 1000000000u

/* ---- большие числа в куче со сборщиком (консервативная разметка и очистка) ----
   Число от BIG_HEAP_TH разрядов в обычном однопоточном запуске лежит не в арене, а в malloc-куче и учтено в реестре.
   Откат арены его не освобождает — это делает сборщик: он метит всё, на что указывает хоть одно слово в арене,
   в структуре VM, в стеке C (с регистрами) — любое слово, попавшее внутрь числа, считается ссылкой (так что ошибиться можно
   только в сторону «оставить лишнее»). Сборщик работает, только если он видит все ссылки: нет задач, par, серверных
   потоков и нативных модулей. В остальных случаях числа, как и раньше, лежат в арене. */
#define BIG_HEAP_TH 64
typedef struct HB { uint8_t *p; size_t sz; unsigned mark; } HB;
static int only_task(VM *vm);
static int gc_ok(VM *vm) {
    if (!vm->gc || vm->nogc || vm->curtask || vm->prog_hw || vm->srv_on || g_par_active || !vm->gc_base) return 0;
#ifdef PRISM_THREADS
    if (vm->gc_thr != (unsigned long)pthread_self()) return 0;
#endif
    return only_task(vm);
}
static int hb_cmp(const void *a, const void *b) { const HB *x = (const HB *)a, *y = (const HB *)b; return x->p < y->p ? -1 : x->p > y->p; }
static void gc_word(VM *vm, uintptr_t w) {
    size_t lo = 0, hi = vm->hn;   /* последняя запись с p <= w */
    HB *r = (HB *)vm->hreg;
    while (lo < hi) { size_t mid = (lo + hi) / 2; if ((uintptr_t)r[mid].p <= w) lo = mid + 1; else hi = mid; }
    if (!lo) return;
    HB *e = &r[lo - 1];
    if (w <= (uintptr_t)e->p + e->sz) e->mark = 1;   /* включая адрес «за концом»: так компилятор держит указатель на конец массива */
}
static void gc_scan(VM *vm, const void *a, const void *b) {
    HB *r = (HB *)vm->hreg; if (!vm->hn) return;
    uintptr_t mn = (uintptr_t)r[0].p, mx = (uintptr_t)r[vm->hn - 1].p + r[vm->hn - 1].sz;
    for (uintptr_t *w = (uintptr_t *)(((uintptr_t)a + 7) & ~(uintptr_t)7); (const void *)(w + 1) <= b; w++) { uintptr_t x = *w; if (x >= mn && x <= mx) gc_word(vm, x); }
}
__attribute__((noinline)) static void gc_collect(VM *vm) {
    if (!gc_ok(vm) || !vm->hn) return;
    HB *r = (HB *)vm->hreg;
    qsort(r, vm->hn, sizeof(HB), hb_cmp);
    for (size_t i = 0; i < vm->hn; i++) r[i].mark = 0;
    jmp_buf regs; volatile int dummy = 0; __builtin_unwind_init(); setjmp(regs);
    for (Block *b = vm->blocks; b; b = b->next) gc_scan(vm, b + 1, (char *)(b + 1) + b->used);
    gc_scan(vm, vm, (char *)vm + sizeof(VM));
    gc_scan(vm, &regs, (char *)&regs + sizeof regs);
    { char *lo = (char *)&dummy, *hi = (char *)vm->gc_base; if (lo < hi) gc_scan(vm, lo, hi); }
    size_t w = 0, freed = 0;
    for (size_t i = 0; i < vm->hn; i++) {
        if (r[i].mark) r[w++] = r[i];
        else { freed += r[i].sz; if (vm->poison) memset(r[i].p, 0xDD, r[i].sz); free(r[i].p); }
    }
    vm->hn = w; vm->hbytes -= freed; vm->total -= freed; vm->hlive = vm->hbytes;
    vm->hnext = vm->hbytes / 2 > ((size_t)16 << 20) ? vm->hbytes / 2 : ((size_t)16 << 20);
    if (vm->limit / 4 < vm->hnext) vm->hnext = vm->limit / 4;
    if (vm->gc_stress) vm->hnext = 0;
}
static void gc_free_all(VM *vm) {
    HB *r = (HB *)vm->hreg; for (size_t i = 0; i < vm->hn; i++) free(r[i].p);
    free(r); vm->hreg = NULL; vm->hn = vm->hcap = 0; vm->total -= vm->hbytes < vm->total ? vm->hbytes : vm->total; vm->hbytes = vm->hlive = 0;
}
static Big *big_alloc(VM *vm, int n) {
    size_t sz = sizeof(Big) + sizeof(uint32_t) * (size_t)(n + 1);
    if (vm->gc && n >= (vm->gc_stress ? 1 : BIG_HEAP_TH) && gc_ok(vm)) {
        if (vm->gc_stress || vm->hbytes - vm->hlive >= vm->hnext || vm->total + sz > vm->limit) gc_collect(vm);
        if (vm->total + sz > vm->limit) fail(vm, 0, "out of memory (limit %zu MB)", vm->limit >> 20);
        if (vm->hn == vm->hcap) { size_t nc = vm->hcap ? vm->hcap * 2 : 256; HB *nr = (HB *)realloc(vm->hreg, nc * sizeof(HB)); if (!nr) fail(vm, 0, "out of memory"); vm->hreg = nr; vm->hcap = nc; }
        Big *b = (Big *)malloc(sz); if (!b) fail(vm, 0, "out of memory");
        HB *r = (HB *)vm->hreg; r[vm->hn].p = (uint8_t *)b; r[vm->hn].sz = sz; r[vm->hn].mark = 0; vm->hn++;
        vm->hbytes += sz; vm->total += sz;
        b->n = n; b->sign = 1; b->hp = 1; memset(b->d, 0, sizeof(uint32_t) * (size_t)(n + 1));
        return b;
    }
    Big *b = (Big *)amalloc(vm, sz);
    b->n = n; b->sign = 1; b->hp = 0; memset(b->d, 0, sizeof(uint32_t) * (size_t)(n + 1));
    return b;
}
static void big_trim(Big *b) { while (b->n > 0 && b->d[b->n - 1] == 0) b->n--; if (b->n == 0) b->sign = 1; }

/* модуль int64 -> Big */
static Big *big_from_i64(VM *vm, int64_t v) {
    Big *b = big_alloc(vm, 3);
    uint64_t m = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
    b->sign = v < 0 ? -1 : 1;
    for (int i = 0; i < 3 && m; i++) { b->d[i] = (uint32_t)(m % BIG_BASE); m /= BIG_BASE; }
    big_trim(b); return b;
}
static Big *big_of(VM *vm, Value v) { return v.t == T_BIG ? v.u.big : big_from_i64(vm, v.u.i); }

static Value V_bigval(Big *b) { Value v = V_none(); v.t = T_BIG; v.u.big = b; return v; }
/* убрать лишние нули и вернуть T_INT, если число помещается в int64 */
static Value big_norm(Big *b) {
    big_trim(b);
    if (b->n <= 3) {
        static const uint32_t MAXD[3] = { 854775807u, 223372036u, 9u };
        int fits = 1;
        if (b->n == 3) {
            uint32_t lim[3]; memcpy(lim, MAXD, sizeof lim); if (b->sign < 0) lim[0] += 1;
            for (int i = 2; i >= 0; i--) { if (b->d[i] != lim[i]) { fits = b->d[i] < lim[i]; break; } }
        }
        if (fits) {
            uint64_t m = 0;
            for (int i = b->n - 1; i >= 0; i--) m = m * BIG_BASE + b->d[i];
            return V_int(b->sign < 0 ? (int64_t)((uint64_t)0 - m) : (int64_t)m);
        }
    }
    return V_bigval(b);
}
static int mag_cmp(const Big *a, const Big *b) {
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (int i = a->n - 1; i >= 0; i--) if (a->d[i] != b->d[i]) return a->d[i] < b->d[i] ? -1 : 1;
    return 0;
}
static Big *mag_add(VM *vm, const Big *a, const Big *b) {
    int n = (a->n > b->n ? a->n : b->n) + 1;
    Big *r = big_alloc(vm, n); uint64_t c = 0;
    for (int i = 0; i < n; i++) {
        uint64_t s = c + (i < a->n ? a->d[i] : 0) + (i < b->n ? b->d[i] : 0);
        r->d[i] = (uint32_t)(s % BIG_BASE); c = s / BIG_BASE;
    }
    big_trim(r); return r;
}
static Big *mag_sub(VM *vm, const Big *a, const Big *b) { /* |a| >= |b| */
    Big *r = big_alloc(vm, a->n); int64_t c = 0;
    for (int i = 0; i < a->n; i++) {
        int64_t s = (int64_t)a->d[i] - c - (i < b->n ? (int64_t)b->d[i] : 0);
        if (s < 0) { s += BIG_BASE; c = 1; } else c = 0;
        r->d[i] = (uint32_t)s;
    }
    big_trim(r); return r;
}
/* умножение: школьное на малых размерах, Карацуба на больших; временные буферы — malloc (не арена) */
#define KARA_TH 40
static void mag_school(uint32_t *r, const uint32_t *a, int na, const uint32_t *b, int nb) {   /* r длиной na+nb, предыдущее содержимое не важно */
    if (na < nb) { const uint32_t *t = a; a = b; b = t; int tn = na; na = nb; nb = tn; }
    /* по столбцам: до 16 произведений (<1e18) копятся в uint64 без деления, перенос — раз в 16 слагаемых */
    uint64_t hi = 0;
    for (int k = 0; k < na + nb - 1; k++) {
        int i0 = k >= nb ? k - nb + 1 : 0, i1 = k < na ? k : na - 1;
        uint64_t acc = hi; hi = 0;
        int i = i0;
        while (i <= i1) {
            int e = i + 16 <= i1 + 1 ? i + 16 : i1 + 1;
            for (; i < e; i++) acc += (uint64_t)a[i] * b[k - i];
            uint64_t q = acc / BIG_BASE; hi += q; acc -= q * BIG_BASE;
        }
        r[k] = (uint32_t)acc;
        /* hi — перенос в следующий столбец (может быть > BASE), следующий acc начнётся с него */
    }
    r[na + nb - 1] = (uint32_t)hi;   /* hi < BASE в конце */
}
static int kvadd(uint32_t *r, const uint32_t *a, int na, const uint32_t *b, int nb) {   /* r длиной max+1 */
    if (na < nb) { const uint32_t *t = a; a = b; b = t; int tn = na; na = nb; nb = tn; }
    uint32_t c = 0; int i = 0;
    for (; i < nb; i++) { uint32_t x = a[i] + b[i] + c; c = x >= BIG_BASE; r[i] = x - (c ? BIG_BASE : 0); }
    for (; i < na; i++) { uint32_t x = a[i] + c; c = x >= BIG_BASE; r[i] = x - (c ? BIG_BASE : 0); }
    r[na] = c; return na + 1;
}
static void vsub_inplace(uint32_t *r, int nr, const uint32_t *x, int nx) {   /* r -= x, r >= x */
    uint32_t br = 0; int i = 0;
    for (; i < nx; i++) { uint32_t t = r[i] - x[i] - br; br = t >> 31; r[i] = t + (br ? BIG_BASE : 0); }
    for (; br && i < nr; i++) { uint32_t t = r[i] - br; br = t >> 31; r[i] = t + (br ? BIG_BASE : 0); }
}
static void vadd_inplace(uint32_t *r, int nr, const uint32_t *x, int nx) {   /* r += x, результат помещается в nr */
    uint32_t c = 0; int i = 0;
    for (; i < nx; i++) { uint32_t t = r[i] + x[i] + c; c = t >= BIG_BASE; r[i] = t - (c ? BIG_BASE : 0); }
    for (; c && i < nr; i++) { uint32_t t = r[i] + c; c = t >= BIG_BASE; r[i] = t - (c ? BIG_BASE : 0); }
}
static void kmul_rec(uint32_t *r, const uint32_t *a, int na, const uint32_t *b, int nb) {
    memset(r, 0, sizeof(uint32_t) * (size_t)(na + nb));
    while (na > 0 && !a[na - 1]) na--;
    while (nb > 0 && !b[nb - 1]) nb--;
    if (na < nb) { const uint32_t *t = a; a = b; b = t; int tn = na; na = nb; nb = tn; }
    if (nb == 0) return;
    if (nb < KARA_TH) { mag_school(r, a, na, b, nb); return; }
    if (na >= 2 * nb) {
        uint32_t *t = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)(2 * nb + 1));
        for (int off = 0; off < na; off += nb) {
            int len = na - off < nb ? na - off : nb;
            kmul_rec(t, a + off, len, b, nb);
            vadd_inplace(r + off, na + nb - off, t, len + nb);
        }
        free(t); return;
    }
    int m = nb / 2, na1 = na - m, nb1 = nb - m;
    kmul_rec(r, a, m, b, m);
    kmul_rec(r + 2 * m, a + m, na1, b + m, nb1);
    int la = (m > na1 ? m : na1) + 1, lb = (m > nb1 ? m : nb1) + 1;
    uint32_t *sa = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)(la + lb + la + lb + 2));
    uint32_t *sb = sa + la, *z1 = sb + lb;
    kvadd(sa, a, m, a + m, na1); kvadd(sb, b, m, b + m, nb1);
    kmul_rec(z1, sa, la, sb, lb);
    vsub_inplace(z1, la + lb, r, 2 * m);
    vsub_inplace(z1, la + lb, r + 2 * m, na1 + nb1);
    int zl = la + lb; while (zl > 0 && !z1[zl - 1]) zl--;
    vadd_inplace(r + m, na + nb - m, z1, zl);
    free(sa);
}
static Big *mag_mul(VM *vm, const Big *a, const Big *b) {
    if (!a->n || !b->n) return big_alloc(vm, 0);
    Big *r = big_alloc(vm, a->n + b->n);
    if (a->n < KARA_TH || b->n < KARA_TH) mag_school(r->d, a->d, a->n, b->d, b->n);
    else kmul_rec(r->d, a->d, a->n, b->d, b->n);
    big_trim(r); return r;
}
static Big *mag_mul_small(VM *vm, const Big *a, uint32_t k) {
    Big *r = big_alloc(vm, a->n + 1); uint64_t c = 0;
    for (int i = 0; i < a->n || c; i++) {
        uint64_t cur = c + (i < a->n ? (uint64_t)a->d[i] * k : 0);
        r->d[i] = (uint32_t)(cur % BIG_BASE); c = cur / BIG_BASE;
    }
    big_trim(r); return r;
}
/* деление модулей: q = |a| / |b|, r = |a| % |b| (b != 0) */
/* деление «в столбик» (алгоритм D Кнута, основание 1e9): q — na-nb+1 слов, r — nb слов; b[nb-1] != 0, na >= nb */
static void kn_div(uint32_t *q, uint32_t *r, const uint32_t *a, int na, const uint32_t *b, int nb) {
    int n = nb;
    if (n == 1) {
        uint64_t rem = 0, bd = b[0];
        for (int i = na - 1; i >= 0; i--) { uint64_t cur = rem * BIG_BASE + a[i]; q[i] = (uint32_t)(cur / bd); rem = cur % bd; }
        r[0] = (uint32_t)rem; return;
    }
    int m = na - n;
    uint32_t *u = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)(na + 1 + n));
    uint32_t *v = u + na + 1;
    uint64_t d = BIG_BASE / ((uint64_t)b[n - 1] + 1), c = 0;
    for (int i = 0; i < n; i++) { uint64_t t = (uint64_t)b[i] * d + c; c = t / BIG_BASE; v[i] = (uint32_t)(t - c * BIG_BASE); }
    c = 0;
    for (int i = 0; i < na; i++) { uint64_t t = (uint64_t)a[i] * d + c; c = t / BIG_BASE; u[i] = (uint32_t)(t - c * BIG_BASE); }
    u[na] = (uint32_t)c;
    for (int j = m; j >= 0; j--) {
        uint64_t num = (uint64_t)u[j + n] * BIG_BASE + u[j + n - 1];
        uint64_t qh = num / v[n - 1], rh = num % v[n - 1];
        while (qh >= BIG_BASE || qh * v[n - 2] > rh * BIG_BASE + u[j + n - 2]) { qh--; rh += v[n - 1]; if (rh >= BIG_BASE) break; }
        int64_t borrow = 0; uint64_t carry = 0;
        for (int i = 0; i < n; i++) {
            uint64_t p = qh * v[i] + carry; carry = p / BIG_BASE;
            int64_t t = (int64_t)u[i + j] - (int64_t)(p - carry * BIG_BASE) - borrow;
            if (t < 0) { t += BIG_BASE; borrow = 1; } else borrow = 0;
            u[i + j] = (uint32_t)t;
        }
        int64_t t = (int64_t)u[j + n] - (int64_t)carry - borrow;
        if (t < 0) { t += BIG_BASE; borrow = 1; } else borrow = 0;
        u[j + n] = (uint32_t)t;
        if (borrow) {
            qh--; uint32_t cc = 0;
            for (int i = 0; i < n; i++) { uint32_t sm = u[i + j] + v[i] + cc; if (sm >= BIG_BASE) { sm -= BIG_BASE; cc = 1; } else cc = 0; u[i + j] = sm; }
            u[j + n] = (u[j + n] + cc) % BIG_BASE;
        }
        q[j] = (uint32_t)qh;
    }
    uint64_t rem = 0;
    for (int i = n - 1; i >= 0; i--) { uint64_t cur = rem * BIG_BASE + u[i]; r[i] = (uint32_t)(cur / d); rem = cur % d; }
    free(u);
}
/* рекурсивное деление Бурникеля—Циглера: на больших числах опирается на умножение Карацубы */
#define BZ_TH 48
static int ucmp2(const uint32_t *a, int na, const uint32_t *b, int nb) {
    while (na > 0 && !a[na - 1]) na--;
    while (nb > 0 && !b[nb - 1]) nb--;
    if (na != nb) return na < nb ? -1 : 1;
    for (int i = na - 1; i >= 0; i--) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}
static void bz_2n1n(uint32_t *q, uint32_t *r, const uint32_t *a, const uint32_t *b, int n);
/* a — 3h слов, b — 2h слов (старшее >= BASE/2), a < b*BASE^h; q — h слов, r — 2h слов */
static void bz_3n2n(uint32_t *q, uint32_t *r, const uint32_t *a, const uint32_t *b, int h) {
    const uint32_t *b0 = b, *b1 = b + h, *a0 = a, *a1 = a + h, *a2 = a + 2 * h;
    uint32_t *r1 = (uint32_t *)calloc((size_t)(h + 2), sizeof(uint32_t));
    uint32_t *R = (uint32_t *)calloc((size_t)(2 * h + 3), sizeof(uint32_t));
    uint32_t *D = (uint32_t *)calloc((size_t)(2 * h + 2), sizeof(uint32_t));
    if (ucmp2(a2, h, b1, h) < 0) bz_2n1n(q, r1, a1, b1, h);
    else { for (int i = 0; i < h; i++) q[i] = BIG_BASE - 1; kvadd(r1, a1, h, b1, h); }   /* тогда a2 == b1, остаток a1 + b1 */
    memcpy(R, a0, sizeof(uint32_t) * (size_t)h);
    memcpy(R + h, r1, sizeof(uint32_t) * (size_t)(h + 1));
    kmul_rec(D, q, h, b0, h);
    while (ucmp2(R, 2 * h + 1, D, 2 * h + 1) < 0) {
        vadd_inplace(R, 2 * h + 2, b, 2 * h);
        for (int i = 0; i < h; i++) { if (q[i]) { q[i]--; break; } q[i] = BIG_BASE - 1; }
    }
    vsub_inplace(R, 2 * h + 1, D, 2 * h + 1);
    memcpy(r, R, sizeof(uint32_t) * (size_t)(2 * h));
    free(r1); free(R); free(D);
}
/* a — 2n слов, b — n слов (старшее >= BASE/2), a < b*BASE^n; q, r — n слов */
static void bz_2n1n(uint32_t *q, uint32_t *r, const uint32_t *a, const uint32_t *b, int n) {
    if ((n & 1) || n < BZ_TH) {
        uint32_t *tq = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)(n + 1));
        kn_div(tq, r, a, 2 * n, b, n);
        memcpy(q, tq, sizeof(uint32_t) * (size_t)n); free(tq); return;
    }
    int h = n / 2;
    uint32_t *r1 = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)n);
    uint32_t *w = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)(3 * h));
    bz_3n2n(q + h, r1, a + h, b, h);
    memcpy(w, a, sizeof(uint32_t) * (size_t)h); memcpy(w + h, r1, sizeof(uint32_t) * (size_t)n);
    bz_3n2n(q, r, w, b, h);
    free(r1); free(w);
}
/* q — na-nb+1 слов, r — nb слов */
static void bz_divmod(uint32_t *q, uint32_t *r, const uint32_t *a, int na, const uint32_t *b, int nb) {
    uint64_t d = BIG_BASE / ((uint64_t)b[nb - 1] + 1);
    int m = nb, k = 0; while (m >= BZ_TH) { m = (m + 1) / 2; k++; }
    int n = m << k, s = n - nb;
    int t = (na + 1 + s + n - 1) / n + 1, L = t * n;
    uint32_t *A = (uint32_t *)calloc((size_t)(L + 2 * n + 2), sizeof(uint32_t));
    uint32_t *Bn = (uint32_t *)calloc((size_t)n, sizeof(uint32_t));
    uint32_t *Q = (uint32_t *)calloc((size_t)L, sizeof(uint32_t));
    uint32_t *win = A + L, *rc = (uint32_t *)calloc((size_t)n, sizeof(uint32_t));
    uint64_t c = 0;
    for (int i = 0; i < nb; i++) { uint64_t x = (uint64_t)b[i] * d + c; c = x / BIG_BASE; Bn[s + i] = (uint32_t)(x - c * BIG_BASE); }
    c = 0;
    for (int i = 0; i < na; i++) { uint64_t x = (uint64_t)a[i] * d + c; c = x / BIG_BASE; A[s + i] = (uint32_t)(x - c * BIG_BASE); }
    A[s + na] = (uint32_t)c;
    for (int i = t - 1; i >= 0; i--) {
        memcpy(win, A + (size_t)i * n, sizeof(uint32_t) * (size_t)n);
        memcpy(win + n, rc, sizeof(uint32_t) * (size_t)n);
        bz_2n1n(Q + (size_t)i * n, rc, win, Bn, n);
    }
    memcpy(q, Q, sizeof(uint32_t) * (size_t)(na - nb + 1));
    uint64_t rem = 0;
    for (int i = nb - 1; i >= 0; i--) { uint64_t cur = rem * BIG_BASE + rc[s + i]; r[i] = (uint32_t)(cur / d); rem = cur % d; }
    free(A); free(Bn); free(Q); free(rc);
}
static void mag_divmod(VM *vm, const Big *a, const Big *b, Big **q, Big **r) {
    if (mag_cmp(a, b) < 0) { *q = big_alloc(vm, 0); Big *c = big_alloc(vm, a->n); memcpy(c->d, a->d, sizeof(uint32_t) * (size_t)a->n); big_trim(c); *r = c; return; }
    int n = b->n, m = a->n - n;
    Big *Q = big_alloc(vm, m + 1), *R = big_alloc(vm, n);
    if (n >= 2 * BZ_TH && m >= BZ_TH) bz_divmod(Q->d, R->d, a->d, a->n, b->d, n);
    else kn_div(Q->d, R->d, a->d, a->n, b->d, n);
    big_trim(Q); big_trim(R); *q = Q; *r = R;
}

static Big *big_neg(VM *vm, const Big *a) { Big *r = big_alloc(vm, a->n); memcpy(r->d, a->d, sizeof(uint32_t) * (size_t)a->n); r->sign = a->n ? -a->sign : 1; return r; }
static Big *sadd(VM *vm, const Big *a, const Big *b) {
    if (a->sign == b->sign) { Big *r = mag_add(vm, a, b); r->sign = a->sign; if (!r->n) r->sign = 1; return r; }
    int c = mag_cmp(a, b);
    if (c == 0) return big_alloc(vm, 0);
    if (c > 0) { Big *r = mag_sub(vm, a, b); r->sign = a->sign; return r; }
    Big *r = mag_sub(vm, b, a); r->sign = b->sign; return r;
}
static Big *big_mul_s(VM *vm, const Big *a, const Big *b) { Big *r = mag_mul(vm, a, b); r->sign = a->sign * b->sign; if (!r->n) r->sign = 1; return r; }

static double big_to_double(Value v) { /* через десятичную запись: корректное округление */
    const Big *b = v.u.big;
    size_t len = (size_t)b->n * 9 + 4;
    char *buf = (char *)malloc(len); if (!buf) return 0;
    size_t k = 0;
    if (b->sign < 0) buf[k++] = '-';
    k += (size_t)snprintf(buf + k, len - k, "%u", b->d[b->n - 1]);
    for (int i = b->n - 2; i >= 0; i--) k += (size_t)snprintf(buf + k, len - k, "%09u", b->d[i]);
    double r = strtod(buf, NULL); free(buf); return r;
}
static int big_eq(Value a, Value b) { return a.u.big->sign == b.u.big->sign && mag_cmp(a.u.big, b.u.big) == 0; }
static int big_cmp(VM *vm, Value a, Value b) {
    Big *x = big_of(vm, a), *y = big_of(vm, b);
    if (x->n == 0 && y->n == 0) return 0;
    if (x->sign != y->sign) return x->sign < y->sign ? -1 : 1;
    int c = mag_cmp(x, y); return x->sign < 0 ? -c : c;
}
static void big_repr(SB *sb, Value v) {
    const Big *b = v.u.big; char buf[16];
    if (b->sign < 0) sb_c(sb, '-');
    snprintf(buf, sizeof buf, "%u", b->d[b->n - 1]); sb_cs(sb, buf);
    for (int i = b->n - 2; i >= 0; i--) { snprintf(buf, sizeof buf, "%09u", b->d[i]); sb_cs(sb, buf); }
}
/* из десятичной записи (только цифры) */
static Value big_parse(VM *vm, const char *s, int len, int neg) {
    while (len > 1 && *s == '0') { s++; len--; }
    int n = (len + 8) / 9; Big *b = big_alloc(vm, n);
    for (int i = 0; i < n; i++) {
        int e = len - i * 9, st = e - 9 < 0 ? 0 : e - 9; uint32_t x = 0;
        for (int k = st; k < e; k++) x = x * 10 + (uint32_t)(s[k] - '0');
        b->d[i] = x;
    }
    b->sign = neg ? -1 : 1; return big_norm(b);
}

/* арифметика над значениями-целыми (T_INT или T_BIG). op: 0 + 1 - 2 * 3 % 4 ** 5 div */
static Value big_arith(VM *vm, int op, Value a, Value b, int line) {
    Big *x = big_of(vm, a), *y = big_of(vm, b);
    switch (op) {
        case 0: return big_norm(sadd(vm, x, y));
        case 1: return big_norm(sadd(vm, x, big_neg(vm, y)));
        case 2: return big_norm(big_mul_s(vm, x, y));
        case 3: case 5: {
            if (!y->n) return V_err(vm, "division by zero");
            Big *q, *r; mag_divmod(vm, x, y, &q, &r);
            q->sign = x->sign * y->sign; if (!q->n) q->sign = 1;
            r->sign = x->sign; if (!r->n) r->sign = 1;
            if (r->n && x->sign != y->sign) { q = sadd(vm, q, big_from_i64(vm, -1)); r = sadd(vm, r, y); }
            return big_norm(op == 3 ? r : q);
        }
        case 4: {
            if (y->sign < 0 || y->n > 1) { if (y->sign < 0) return V_flt(pow(as_f(a), as_f(b))); rt(vm, line, "exponent too large"); }
            uint32_t e = y->n ? y->d[0] : 0;
            if (x->n > 1 && e > 100000) rt(vm, line, "exponent too large");
            Big *res = big_from_i64(vm, 1), *base = x;
            while (e) { if (e & 1) res = big_mul_s(vm, res, base); e >>= 1; if (e) base = big_mul_s(vm, base, base); }
            return big_norm(res);
        }
    }
    return V_none();
}
