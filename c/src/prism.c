/* ===== a_core ===== */
/*
 * Prism 0.1 — ядро: лексер, раскладка отступов, парсер, интерпретатор дерева.
 * Единый файл (amalgamation): собирается из src/parts/ скриптом tools/amalgamate.sh.
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "prism.h"
#include "prism_ext.h"

#include <ctype.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <strings.h>   /* strncasecmp */
#endif
#include <time.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#if defined(__unix__) || defined(__APPLE__) || defined(__ANDROID__)
#include <pthread.h>
#include <unistd.h>
#define PRISM_THREADS 1
#endif

#define PRISM_MAX_DEPTH 1200

/* ---------------------------------------------------------------- типы */
typedef struct VM VM;
typedef struct Str Str;
typedef struct Arr Arr;
typedef struct Obj Obj;
typedef struct Fn Fn;
typedef struct Env Env;
typedef struct Node Node;
typedef struct Big Big;
struct Big { int sign; int n; int hp; uint32_t d[1]; };   /* hp: 1 — лежит в куче под сборщиком (вне арены), 0 — в арене */
typedef struct Stream Stream;
typedef struct Clause Clause;
typedef struct Task Task;

struct Str { int len; unsigned ep; char *s; int asc; };   /* asc: 0 — не проверялась, 1 — только ASCII (индекс = байт), 2 — есть многобайтные */   /* s — байты (обычно сразу за заголовком; у строк, растущих через +=, общий буфер). За s[len] может быть не 0 — для C-функций см. cz() */   /* ep — «эпоха» имени: растёт при каждом новом определении переменной с этим именем (кэш поиска) */

typedef struct TypeDef TypeDef;
typedef enum { T_NONE, T_BOOL, T_INT, T_FLT, T_STR, T_ARR, T_OBJ, T_FN, T_NAT, T_ERR, T_TYPE, T_STREAM, T_BIG, T_TASK, T_DEC, T_BYTES } VT;
typedef struct Dec Dec;

typedef struct Value {
    VT t;
    union { int b; int64_t i; double f; Str *s; Arr *a; Obj *o; Fn *fn; int nat; TypeDef *td; Stream *sm; Big *big; Task *task; Dec *dec; } u;
} Value;

struct Arr { int n, cap; Value *g; void *raw; int kind; };
struct Obj { int n, cap; Str **k; Value *v; TypeDef *type; int *h; int hcap; int dirty; int w; };   /* dirty: ключи-индексы добавлены не по порядку; obj_norm() наводит порядок перед перечислением */
struct Fn { Clause *cl; int ncl; int multi; int onlysyn, dfirst;   /* onlysyn: первая клауза + служебные клаузы параметров по умолчанию; вызов точного числа аргументов идёт как у одноклаузной */
    Env *env; Str *name; int nb, bline; Value *bargs; Value *target; Str *mname; Value *chand; /* chand: обработчик f.catch_error(h); target — исходная функция */ };
struct TypeDef { Str *name; int n; Str **fields; Node **defs; Env *env; };

typedef struct Var { Str *name; Value v; int mut, param, frozen, w; } Var;   /* w: номер цели слежения (x.changes / x.guard), 0 — нет */
#define MEQ(m, lit) ((m)[0] == (lit)[0] && !strcmp((m), (lit)))   /* имя метода: первая буква отсекает почти все сравнения */
static int g_watching;   /* хоть раз вешали слежение: JIT и замкнутые формулы выключены, быстрые пути присваивания обходятся */
struct Env { Env *parent; Var *vars; int n, cap; int par, captured, owner, iter; unsigned gen; unsigned char *bm; Var inl[6]; };   /* bm: битовая карта имён (только у глобального окружения, где сотни имён): промах поиска не сканирует */
#define ENV_BMBITS 4096
static unsigned char g_anymut[ENV_BMBITS / 8 + 1];   /* бит имени (по хэшу указателя): когда-либо определялась изменяемая переменная с таким именем; 0 — внешнюю изменяемую искать не надо */
#define MARK_MUT(nm) __atomic_fetch_or(&g_anymut[ENV_BMH(nm) >> 3], (unsigned char)(1u << (ENV_BMH(nm) & 7)), __ATOMIC_RELAXED)
#define MAYBE_MUT(nm) (g_anymut[ENV_BMH(nm) >> 3] & (1u << (ENV_BMH(nm) & 7)))
#define ENV_BMH(nm) ((unsigned)((((uintptr_t)(nm)) >> 4) * 2654435761u >> 16) & (ENV_BMBITS - 1))

typedef struct Block { struct Block *next; size_t cap, used; } Block;

typedef struct Intern { Str *s; struct Intern *next; } Intern;

typedef struct Mod { Str *name; char *src; Obj *exp; int state; } Mod;
typedef struct Mark { struct Block *blk; size_t used; int id, esc; } Mark;
struct VM {
    Arr *exp, *expfree;   /* функции, отданные хосту (f_embed.c): корни для сборщика */
    PrismHostFn hostfn; void *hostud; int busy;   /* функции хоста (Python), вложенные вызовы */
    struct HostRef { void *p; uint32_t id; } *hl; int nhl, caphl, hlnext; uint32_t *dead; int ndead, capdead; void *encbuf;
    void *rentab;   /* таблица переименованных методов (e_builtins.c) */
    struct WTgt **wt; int nwt, cwt;   /* цели слежения */
    Mod *mods; int nmods, capmods; char *moddir, *natdir; int curnat; int sandbox;
    Block *blocks;
    size_t total, limit;
    Env *globals, *user;
    jmp_buf jb, *jbp;
    Value tryv; int trythrow, tryscope; Obj *sysobj; int (*inrdy)(void *); void *inrdyud;
    unsigned egen;
    int maxdepth, userdepth, inl, prog_hw, shutdown;
    Task *curtask, *mainTask, **tasks, **alltasks;
    int ntasks, captasks, nall, capall;
    double t0;
    char err[480];
    int errline, errcol; const char *msrc;
    int depth;
    PrismWriteFn out; void *outud;
    PrismReadFn in; void *inud;
    Intern **tab; unsigned tabmask, tabn;   /* таблица интернирования растёт: цепочки короткие и при сотнях тысяч ключей */
    int wid, own, nthreads;
    int iter, fn_iter, iter_seq, nmk, norewind, poison; Mark mk[8];
    struct { char *end, *lim; } sbuf[4]; int sbi;   /* буферы дозаписи строк: конец занятой части и предел */
    Value retval;
    uint64_t rng;
    char *froot; PrismHttpFn http; void *httpud;   /* file/http: корень файлов и обработчик HTTP от хоста (NULL — выключено) */
    int loopcall; Value retv;   /* ctl==3: return из ветки is/else — выходит из ближайшей функции */
    int ctlline;   /* строка последнего next/stop */
    int ctl;   /* 1 — next, 2 — stop: ждёт обработки в ближайшем цикле :: или в select/where/… */
    int jit;   /* JIT: -1 — спросить у PRISM_JIT, 0 — выключен, 1 — исполнитель на C, 2 — машинный код */
    int prec;   /* precision(n): 0 — float это double, n > 0 — десятичные дробные числа с n знаками */
    Str *s_empty;
    int curline, curcol, rtcol, rtline;
    Env *freeenv;
    size_t maxrange;
    int gc, gc_stress, nogc; void *gc_base; unsigned long gc_thr;   /* сборщик мусора (f_gc.c) */
    size_t gcnext; unsigned long gcruns, gcallocs; void *freebin[65], *freebig; size_t nfree; uint64_t freemask;
    TypeDef *srv_td[2]; void *srv; int srv_on;   /* HTTP-сервер: состояние и разрешение от хоста (по умолчанию выключено) */
};

/* ---------------------------------------------------------------- ошибки */
static void fail(VM *vm, int line, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(vm->err, sizeof vm->err, fmt, ap);
    va_end(ap);
    vm->errline = line;
    longjmp(*vm->jbp, 1);
}

/* ---------------------------------------------------------------- память: арена */
static void gc_collect(VM *vm);
static Value host_call(VM *vm, Fn *f, Value *args, int nargs, int line);
/* объект в арене: заголовок (размер, флаги) и данные; освобождённые сборщиком куски связаны в списки */
typedef struct { uint32_t sz, fl; } Hdr;
#define H_MARK 1u
#define H_FREE 2u
#define H_NOSCAN 4u   /* в объекте нет ссылок (буфер чисел / bool компактного массива): сборщик его не просматривает */
static inline void *noscan(void *p) { ((Hdr *)p - 1)->fl |= H_NOSCAN; return p; }
static void *free_take(VM *vm, size_t sz) {
    Hdr *h = NULL;
    if (sz <= 512) {   /* маска непустых списков: неудачный поиск не должен стоить прохода по всем */
        unsigned i = (unsigned)(sz / 8);
        uint64_t m = vm->freemask & (~(uint64_t)0 << (i - 1));
        if (i < 64) m &= ~((uint64_t)1 << i);   /* остаток меньше заголовка с одним словом не отрезать */
        if (m) {
            unsigned k = (unsigned)__builtin_ctzll(m) + 1;
            h = (Hdr *)vm->freebin[k] - 1; vm->freebin[k] = *(void **)vm->freebin[k];
            if (!vm->freebin[k]) vm->freemask &= ~((uint64_t)1 << (k - 1));
        }
    }
    if (!h) for (void **pp = &vm->freebig; *pp; pp = (void **)*pp) {
        Hdr *c = (Hdr *)*pp - 1;
        if (c->sz == sz || c->sz >= sz + 16) { h = c; *pp = *(void **)*pp; break; }
    }
    if (!h) return NULL;
    vm->nfree--;
    if (h->sz > sz) {
        Hdr *r = (Hdr *)((char *)(h + 1) + sz); r->sz = (uint32_t)(h->sz - sz - sizeof(Hdr)); r->fl = H_FREE; h->sz = (uint32_t)sz;
        void **slot = r->sz <= 512 ? &vm->freebin[r->sz / 8] : &vm->freebig;
        *(void **)(r + 1) = *slot; *slot = r + 1; vm->nfree++;
        if (r->sz && r->sz <= 512) vm->freemask |= (uint64_t)1 << (r->sz / 8 - 1);
    }
    h->fl = 0; return h + 1;
}
static void *amalloc_nz(VM *vm, size_t sz);   /* без обнуления: для буферов, которые тут же целиком заполняются */
static void *amalloc(VM *vm, size_t sz) {
    void *p = amalloc_nz(vm, sz);
    memset(p, 0, (sz + 7u) & ~(size_t)7u);
    return p;
}
static void *amalloc_nz(VM *vm, size_t sz) {
    sz = sz ? (sz + 7u) & ~(size_t)7u : 8;
    if (sz > 0xFFFFFF00u) fail(vm, 0, "out of memory");
    if (vm->gc_stress && ++vm->gcallocs % 997 == 0) gc_collect(vm);
    if (vm->nfree) { void *p = free_take(vm, sz); if (p) return p; }
    size_t need = sz + sizeof(Hdr);
    Block *b = vm->blocks;
    if (!b || b->used + need > b->cap) {
        size_t cap = need + 64 * 1024;
        if (vm->gc && (vm->total + cap > vm->gcnext || vm->total + cap > vm->limit)) {
            gc_collect(vm);
            if (vm->nfree) { void *p = free_take(vm, sz); if (p) return p; }
            b = vm->blocks;
        }
        if (!b || b->used + need > b->cap) {
            if (vm->total + cap > vm->limit) fail(vm, 0, "out of memory (limit %zu MB)", vm->limit >> 20);
            b = (Block *)malloc(sizeof(Block) + cap);
            if (!b) fail(vm, 0, "out of memory");
            b->cap = cap; b->used = 0; b->next = vm->blocks; vm->blocks = b;
            vm->total += cap;
        }
    }
    Hdr *h = (Hdr *)((char *)(b + 1) + b->used); h->sz = (uint32_t)sz; h->fl = 0;
    b->used += need;
    return h + 1;
}

/* память вне арены, в которой лежат указатели на объекты (байткод, ядра JIT, мемо): сборщик просматривает её целиком */
typedef struct GM { struct GM *prev, *next; size_t sz, pad; } GM;
static GM g_gm = { &g_gm, &g_gm, 0, 0 };
#ifdef PRISM_THREADS
static pthread_mutex_t g_gm_mu = PTHREAD_MUTEX_INITIALIZER;
#define GM_LOCK() pthread_mutex_lock(&g_gm_mu)
#define GM_UNLOCK() pthread_mutex_unlock(&g_gm_mu)
#else
#define GM_LOCK() ((void)0)
#define GM_UNLOCK() ((void)0)
#endif
static void gm_link(GM *m) { GM_LOCK(); m->next = g_gm.next; m->prev = &g_gm; m->next->prev = m; g_gm.next = m; GM_UNLOCK(); }
static void gm_unlink(GM *m) { GM_LOCK(); m->prev->next = m->next; m->next->prev = m->prev; GM_UNLOCK(); }
static void *gm_malloc(size_t n) { GM *m = (GM *)malloc(sizeof(GM) + n); if (!m) return NULL; m->sz = n; gm_link(m); return m + 1; }
static void *gm_calloc(size_t a, size_t b) { void *p = gm_malloc(a * b); if (p) memset(p, 0, a * b); return p; }
static void gm_free(void *p) { if (!p) return; GM *m = (GM *)p - 1; gm_unlink(m); free(m); }
static void *gm_realloc(void *p, size_t n) {
    if (!p) return gm_malloc(n);
    GM *m = (GM *)p - 1; gm_unlink(m);
    GM *q = (GM *)realloc(m, sizeof(GM) + n); if (!q) { gm_link(m); return NULL; }
    q->sz = n; gm_link(q); return q + 1;
}

static void arena_free(VM *vm) {
    Block *b = vm->blocks;
    while (b) { Block *n = b->next; free(b); b = n; }
    vm->blocks = NULL; vm->total = 0;
}

/* ---------------------------------------------------------------- строки */
static Str *mkstr(VM *vm, const char *s, int len) {
    Str *r = (Str *)amalloc_nz(vm, sizeof(Str) + (size_t)len + 1);
    r->len = len; r->ep = 0; r->asc = 0; r->s = (char *)(r + 1);
    if (len) memcpy(r->s, s, (size_t)len);
    r->s[len] = 0;
    return r;
}
/* поиск подстроки в [h, h+hl) без опоры на нуль-терминатор */
static const char *mem_find(const char *h, int hl, const char *nd, int nl) {
    if (nl == 0) return h;
    for (int i = 0; i + nl <= hl; i++) { const char *q = memchr(h + i, nd[0], (size_t)(hl - i - nl + 1)); if (!q) return NULL; i = (int)(q - h); if (!memcmp(q, nd, (size_t)nl)) return q; }
    return NULL;
}
/* C-строка с нулём на конце: у строки, выросшей через +=, за s[len] могут лежать чужие байты */
static const char *cz(VM *vm, const Str *s) { return s->s[s->len] == 0 ? s->s : mkstr(vm, s->s, s->len)->s; }
static Str *cstr(VM *vm, const char *s) { return mkstr(vm, s, (int)strlen(s)); }

static unsigned hash_bytes(const char *s, int len) {
    unsigned h = 2166136261u;
    for (int i = 0; i < len; i++) { h ^= (unsigned char)s[i]; h *= 16777619u; }
    return h;
}
#ifdef PRISM_THREADS
static pthread_mutex_t INTERN_MX = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_par_active;
static __thread int tls_own;
#else
static int tls_own;
#define g_par_active 0
#endif
static Str *intern_locked(VM *vm, const char *s, int len);
static void esc_all(VM *vm);
static Str *intern(VM *vm, const char *s, int len) {
#ifdef PRISM_THREADS
    if (g_par_active) { pthread_mutex_lock(&INTERN_MX); Str *r = intern_locked(vm, s, len); pthread_mutex_unlock(&INTERN_MX); return r; }
#endif
    return intern_locked(vm, s, len);
}
static Str *intern_locked(VM *vm, const char *s, int len) {
    unsigned h = hash_bytes(s, len) & vm->tabmask;
    for (Intern *e = vm->tab[h]; e; e = e->next)
        if (e->s->len == len && memcmp(e->s->s, s, (size_t)len) == 0) return e->s;
    if (vm->nmk) esc_all(vm);
    Intern *e = (Intern *)amalloc(vm, sizeof(Intern));
    e->s = mkstr(vm, s, len); e->next = vm->tab[h]; vm->tab[h] = e;
    if (++vm->tabn > vm->tabmask + 1u) {   /* загрузка > 1: вдвое больше корзин */
        unsigned nm = vm->tabmask * 2u + 1u;
        Intern **nt = (Intern **)calloc((size_t)nm + 1, sizeof(Intern *));
        if (nt) {
            for (unsigned b = 0; b <= vm->tabmask; b++) for (Intern *q = vm->tab[b], *nx; q; q = nx) { nx = q->next; unsigned j = hash_bytes(q->s->s, q->s->len) & nm; q->next = nt[j]; nt[j] = q; }
            free(vm->tab); vm->tab = nt; vm->tabmask = nm;
        }
    }
    return e->s;
}
static int str_eq(const Str *a, const Str *b) { return a == b || (a->len == b->len && memcmp(a->s, b->s, (size_t)a->len) == 0); }

/* UTF-8 */
static int str_ascii(Str *s) {   /* ленивая проверка «только ASCII»: тогда индекс символа = индекс байта, и s[i], len(s) за O(1) */
    int a = s->asc;
    if (!a) {
        const unsigned char *p = (const unsigned char *)s->s; int n = s->len, i = 0, bad = 0;
        for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, p + i, 8); if (w & 0x8080808080808080ULL) { bad = 1; break; } }
        for (; !bad && i < n; i++) if (p[i] & 0x80) bad = 1;
        a = bad ? 2 : 1; s->asc = a;
    }
    return a == 1;
}
static int u8_len(unsigned char c) { return c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; }
static int u8_count(const char *s, int len) {
    int n = 0;
    for (int i = 0; i < len; i += u8_len((unsigned char)s[i])) n++;
    return n;
}
static int str_nchars(Str *s) { return str_ascii(s) ? s->len : u8_count(s->s, s->len); }
/* смещение в байтах начала символа с номером k (k может быть = число символов) */
static int u8_off(const char *s, int len, int k) {
    int i = 0;
    while (k > 0 && i < len) { i += u8_len((unsigned char)s[i]); k--; }
    return i > len ? len : i;
}
static uint32_t u8_dec(const char *s, int *adv) {
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80) { *adv = 1; return c; }
    if (c < 0xE0) { *adv = 2; return ((c & 0x1Fu) << 6) | ((unsigned char)s[1] & 0x3Fu); }
    if (c < 0xF0) { *adv = 3; return ((c & 0x0Fu) << 12) | (((unsigned char)s[1] & 0x3Fu) << 6) | ((unsigned char)s[2] & 0x3Fu); }
    *adv = 4;
    return ((c & 0x07u) << 18) | (((unsigned char)s[1] & 0x3Fu) << 12) | (((unsigned char)s[2] & 0x3Fu) << 6) | ((unsigned char)s[3] & 0x3Fu);
}
static int u8_enc(uint32_t c, char *o) {
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | (c >> 6)); o[1] = (char)(0x80 | (c & 0x3F)); return 2; }
    if (c < 0x10000) { o[0] = (char)(0xE0 | (c >> 12)); o[1] = (char)(0x80 | ((c >> 6) & 0x3F)); o[2] = (char)(0x80 | (c & 0x3F)); return 3; }
    o[0] = (char)(0xF0 | (c >> 18)); o[1] = (char)(0x80 | ((c >> 12) & 0x3F)); o[2] = (char)(0x80 | ((c >> 6) & 0x3F)); o[3] = (char)(0x80 | (c & 0x3F)); return 4;
}

/* ---------------------------------------------------------------- построитель строк */
typedef struct SB { VM *vm; char *b; int n, cap; } SB;
static void sb_init(VM *vm, SB *sb) { sb->vm = vm; sb->b = NULL; sb->n = 0; sb->cap = 0; }
static void sb_add(SB *sb, const char *s, int len) {
    if (sb->n + len + 1 > sb->cap) {
        int nc = sb->cap ? sb->cap * 2 : 64;
        while (nc < sb->n + len + 1) nc *= 2;
        char *nb = (char *)amalloc(sb->vm, (size_t)nc);
        if (sb->n) memcpy(nb, sb->b, (size_t)sb->n);
        sb->b = nb; sb->cap = nc;
    }
    if (len) memcpy(sb->b + sb->n, s, (size_t)len);
    sb->n += len;
    sb->b[sb->n] = 0;
}
static void sb_cs(SB *sb, const char *s) { sb_add(sb, s, (int)strlen(s)); }
static void sb_c(SB *sb, char c) { sb_add(sb, &c, 1); }
static Str *sb_str(SB *sb) { return mkstr(sb->vm, sb->b ? sb->b : "", sb->n); }

/* ---------------------------------------------------------------- значения */
static inline Value V_none(void) { Value v = { T_NONE, { 0 } }; return v; }
static inline Value V_bool(int b) { Value v = { T_BOOL, { 0 } }; v.u.b = b ? 1 : 0; return v; }
static inline Value V_int(int64_t i) { Value v = { T_INT, { 0 } }; v.u.i = i; return v; }
/* места, где ждут int: bool (0/1) и целое float (4/2 → 2) принимаются как int; дробное остаётся ошибкой */
static inline void coerce_int(Value *v) {
    if (v->t == T_BOOL) { int64_t k = v->u.b ? 1 : 0; *v = V_int(k); }
    else if (v->t == T_FLT) { double f = v->u.f; if (f == f && f >= -9.0e18 && f <= 9.0e18 && f == (double)(int64_t)f) *v = V_int((int64_t)f); }
}
static inline Value V_flt(double f) { Value v = { T_FLT, { 0 } }; v.u.f = f; return v; }
static inline Value V_str(Str *s) { Value v = { T_STR, { 0 } }; v.u.s = s; return v; }
static inline Value V_arr(Arr *a) { Value v = { T_ARR, { 0 } }; v.u.a = a; return v; }
static inline Value V_obj(Obj *o) { Value v = { T_OBJ, { 0 } }; v.u.o = o; return v; }
static Value V_err(VM *vm, const char *msg) { Value v = V_none(); v.t = T_ERR; v.u.s = cstr(vm, msg); return v; }
/* ошибка с дополнительными полями (status, body, line…): за текстом сообщения лежит указатель на объект, asc == 7 — признак */
static Value V_err_ex(VM *vm, const char *msg, Obj *ex) {
    size_t n = strlen(msg), off = (n + 1 + 7u) & ~(size_t)7u;
    char *mem = (char *)amalloc(vm, sizeof(Str) + off + sizeof(Obj *));
    Str *s = (Str *)mem; s->len = (int)n; s->s = mem + sizeof(Str); memcpy(s->s, msg, n + 1); s->asc = 7;
    *(Obj **)(s->s + off) = ex;
    Value v = V_none(); v.t = T_ERR; v.u.s = s; return v;
}
static Obj *err_ex(Value v) {
    Str *s = v.u.s; if (v.t != T_ERR || s->asc != 7) return NULL;
    return *(Obj **)(s->s + (((size_t)s->len + 1 + 7u) & ~(size_t)7u));
}


/* ---- освобождение памяти итерации цикла ::: арена откатывается, если ничто из созданного в итерации не попало в старые данные */
static int blk_has(const Block *b, const void *p) { return (const char *)p >= (const char *)(b + 1) && (const char *)p < (const char *)(b + 1) + b->cap; }
static int in_region(const VM *vm, int d, const void *p) {
    const Block *mb = vm->mk[d].blk;
    for (const Block *b = vm->blocks; b; b = b->next) {
        if (b == mb) return blk_has(b, p) && (const char *)p >= (const char *)(b + 1) + vm->mk[d].used;
        if (blk_has(b, p)) return 1;
    }
    return 0;
}
static void esc_container(VM *vm, const void *p) {
    for (int d = vm->nmk - 1; d >= 0; d--) { if (in_region(vm, d, p)) return; vm->mk[d].esc = 1; }
}
static void esc_var(VM *vm, int env_iter) { for (int d = 0; d < vm->nmk; d++) if (vm->mk[d].id > env_iter) vm->mk[d].esc = 1; }
static void esc_all(VM *vm) { for (int d = 0; d < vm->nmk; d++) vm->mk[d].esc = 1; }
static inline int is_ptr_val(Value v) { return v.t != T_NONE && v.t != T_BOOL && v.t != T_INT && v.t != T_FLT && v.t != T_NAT && !(v.t == T_BIG && v.u.big->hp); }   /* большое число из кучи не живёт в арене: откат итерации его не трогает */

/* Массив бывает обычным (kind 0: g — массив Value) или компактным: bool — байты, int — int64, float — double (raw).
   Компактный массив разворачивается в обычный при первом же обращении через AV() или записи значения другого типа. */
enum { AK_GEN, AK_BOOL, AK_INT, AK_FLT };
static inline size_t ak_size(int k) { return k == AK_BOOL ? 1 : 8; }
static inline Value arr_at(const Arr *a, int i) {
    switch (a->kind) {
        case AK_GEN: return a->g[i];
        case AK_BOOL: return V_bool(((const uint8_t *)a->raw)[i]);
        case AK_INT: return V_int(((const int64_t *)a->raw)[i]);
        default: return V_flt(((const double *)a->raw)[i]);
    }
}
static inline int ak_of(Value x) { return x.t == T_BOOL ? AK_BOOL : x.t == T_INT ? AK_INT : x.t == T_FLT ? AK_FLT : AK_GEN; }
static inline void ak_store(Arr *a, int i, Value x) {
    switch (a->kind) {
        case AK_BOOL: ((uint8_t *)a->raw)[i] = (uint8_t)(x.u.b != 0); break;
        case AK_INT: ((int64_t *)a->raw)[i] = x.u.i; break;
        default: ((double *)a->raw)[i] = x.u.f; break;
    }
}
static void arr_inflate(VM *vm, Arr *a) {   /* на месте: после этого kind == 0 */
    if (!a->kind) return;
    if (vm->nmk) esc_container(vm, a);   /* новый буфер живёт не дольше текущей итерации, а массив мог появиться раньше */
    Value *g = (Value *)amalloc_nz(vm, sizeof(Value) * (size_t)a->cap);
    for (int i = 0; i < a->n; i++) g[i] = arr_at(a, i);
    a->g = g; a->kind = AK_GEN; a->raw = NULL;
}
/* обратное разворачиванию: обычный массив из одних bool / int / float становится компактным (результат .map(...), .to_list(), range(...) и т.п.).
   Нужен JIT: он читает и пишет только компактные массивы. Возвращает 1, если массив компактный. */
static int arr_try_compact(VM *vm, Arr *a) {
    if (a->kind) return 1;
    if (a->n <= 0 || vm->wid != 0) return 0;
    int k = ak_of(a->g[0]); if (!k) return 0;
    for (int i = 1; i < a->n; i++) if (ak_of(a->g[i]) != k) return 0;
    if (vm->nmk) esc_container(vm, a);
    void *raw = noscan(amalloc_nz(vm, ak_size(k) * (size_t)a->cap));
    Value *g = a->g; a->kind = k; a->raw = raw;
    for (int i = 0; i < a->n; i++) ak_store(a, i, g[i]);
    return 1;
}
static Value *arr_infl(VM *vm, Arr *a) {   /* чтение/запись через указатель на Value */
    if (vm->wid != 0) {   /* в потоке ::par общий массив не трогаем: отдаём копию для чтения */
        Value *g = (Value *)amalloc_nz(vm, sizeof(Value) * (size_t)(a->n ? a->n : 1));
        for (int i = 0; i < a->n; i++) g[i] = arr_at(a, i);
        return g;
    }
    arr_inflate(vm, a);
    return a->g;
}
#define AV(vm, a) ((a)->kind ? arr_infl((vm), (a)) : (a)->g)
static Arr *arr_new(VM *vm, int cap) {
    Arr *a = (Arr *)amalloc(vm, sizeof(Arr));
    a->cap = cap < 4 ? 4 : cap;
    a->g = (Value *)amalloc(vm, sizeof(Value) * (size_t)a->cap);
    return a;
}
static Arr *arr_new_k(VM *vm, int n, int kind) {   /* компактный массив длины n, заполненный нулями (false / 0 / 0.0) */
    if (vm->wid != 0) kind = AK_GEN;
    Arr *a = (Arr *)amalloc(vm, sizeof(Arr));
    a->cap = n < 4 ? 4 : n; a->n = 0; a->kind = kind;
    if (kind) a->raw = noscan(amalloc(vm, ak_size(kind) * (size_t)a->cap)); else a->g = (Value *)amalloc(vm, sizeof(Value) * (size_t)a->cap);
    return a;
}
static inline void arr_set(VM *vm, Arr *a, int64_t i, Value x) {   /* a[i] = x для 0 <= i < n */
    if (a->kind) {
        if (ak_of(x) == a->kind) { ak_store(a, (int)i, x); return; }
        arr_inflate(vm, a);
    }
    a->g[i] = x;
}
static Arr *arr_clone_compact(VM *vm, const Arr *s) {   /* копия компактного массива без разворачивания */
    Arr *a = arr_new_k(vm, s->n, s->kind);
    memcpy(a->raw, s->raw, ak_size(s->kind) * (size_t)s->n); a->n = s->n;
    return a;
}
static void arr_push(VM *vm, Arr *a, Value x) {
    if (!a->kind && a->n == 0 && vm->wid == 0 && ak_of(x) != AK_GEN) {   /* пустой массив становится компактным по первому элементу: числа/булевы занимают 8 байт и доступны JIT */
        int ck = ak_of(x), cc = a->cap > 0 ? a->cap : 4;
        if (vm->nmk) esc_container(vm, a);
        a->raw = noscan(amalloc_nz(vm, ak_size(ck) * (size_t)cc)); a->kind = ck; a->cap = cc;
    }
    if (a->kind) {
        if (ak_of(x) == a->kind && vm->wid == 0) {
            if (vm->nmk && a->n == a->cap) esc_container(vm, a);
            if (a->n == a->cap) {
                int nc = a->cap * 2;
                void *nr = noscan(amalloc_nz(vm, ak_size(a->kind) * (size_t)nc));
                memcpy(nr, a->raw, ak_size(a->kind) * (size_t)a->n);
                a->raw = nr; a->cap = nc;
            }
            ak_store(a, a->n++, x);
            return;
        }
        arr_inflate(vm, a);
    }
    if (vm->nmk && (a->n == a->cap || is_ptr_val(x))) esc_container(vm, a);
    if (a->n == a->cap) {
        int nc = a->cap * 2;
        Value *nv = (Value *)amalloc_nz(vm, sizeof(Value) * (size_t)nc);
        memcpy(nv, a->g, sizeof(Value) * (size_t)a->n);
        a->g = nv; a->cap = nc;
    }
    a->g[a->n++] = x;
}
static Obj *obj_new(VM *vm) {
    Obj *o = (Obj *)amalloc(vm, sizeof(Obj));
    o->cap = 4;
    o->k = (Str **)amalloc(vm, sizeof(Str *) * 4);
    o->v = (Value *)amalloc(vm, sizeof(Value) * 4);
    return o;
}
static unsigned str_hash(const Str *k) {
    unsigned h = 2166136261u;
    for (int i = 0; i < k->len; i++) { h ^= (unsigned char)k->s[i]; h *= 16777619u; }
    return h;
}
static int obj_find(const Obj *o, const Str *k) {
    if (o->h) {
        unsigned m = (unsigned)o->hcap - 1, i = str_hash(k) & m;
        while (o->h[i] >= 0) { if (str_eq(o->k[o->h[i]], k)) return o->h[i]; i = (i + 1) & m; }
        return -1;
    }
    for (int i = 0; i < o->n; i++) if (str_eq(o->k[i], k)) return i;
    return -1;
}
static void obj_rehash(VM *vm, Obj *o) {
    int hc = 32; while (hc < o->n * 2 + 2) hc *= 2;
    o->h = (int *)amalloc(vm, sizeof(int) * (size_t)hc); o->hcap = hc;
    for (int i = 0; i < hc; i++) o->h[i] = -1;
    unsigned m = (unsigned)hc - 1;
    for (int i = 0; i < o->n; i++) { unsigned j = str_hash(o->k[i]) & m; while (o->h[j] >= 0) j = (j + 1) & m; o->h[j] = i; }
}
/* ключ-«индекс» (0, 1, 2…): как в песочнице, такие ключи идут первыми по возрастанию */
static int key_index(const Str *k, unsigned long long *out) {
    if (!k->len || k->len > 10) return 0;
    if (k->s[0] == '0' && k->len > 1) return 0;
    unsigned long long v = 0;
    for (int i = 0; i < k->len; i++) { if (k->s[i] < '0' || k->s[i] > '9') return 0; v = v * 10 + (unsigned)(k->s[i] - '0'); }
    if (v >= 4294967295ULL) return 0;
    *out = v; return 1;
}
typedef struct { unsigned long long key; int idx; } NormEnt;
static int norm_cmp(const void *a, const void *b) {
    const NormEnt *x = (const NormEnt *)a, *y = (const NormEnt *)b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->idx - y->idx;
}
static void obj_norm(Obj *o) {   /* ключи-индексы (0, 1, 2…) первыми по возрастанию, остальные в порядке добавления; на месте */
    if (!o->dirty) return;
    o->dirty = 0;
    int n = o->n, ni = 0; unsigned long long kv;
    NormEnt *e = (NormEnt *)malloc(sizeof(NormEnt) * (size_t)(n ? n : 1));
    Str **nk = (Str **)malloc(sizeof(Str *) * (size_t)(n ? n : 1)); Value *nv = (Value *)malloc(sizeof(Value) * (size_t)(n ? n : 1));
    if (!e || !nk || !nv) { free(e); free(nk); free(nv); return; }
    for (int i = 0; i < n; i++) if (key_index(o->k[i], &kv)) { e[ni].key = kv; e[ni].idx = i; ni++; }
    qsort(e, (size_t)ni, sizeof(NormEnt), norm_cmp);
    int w = 0;
    for (int q = 0; q < ni; q++) { nk[w] = o->k[e[q].idx]; nv[w] = o->v[e[q].idx]; w++; }
    for (int i = 0; i < n; i++) if (!key_index(o->k[i], &kv)) { nk[w] = o->k[i]; nv[w] = o->v[i]; w++; }
    memcpy(o->k, nk, sizeof(Str *) * (size_t)n); memcpy(o->v, nv, sizeof(Value) * (size_t)n);
    if (o->h) {
        for (int i = 0; i < o->hcap; i++) o->h[i] = -1;
        unsigned m = (unsigned)o->hcap - 1;
        for (int i = 0; i < n; i++) { unsigned j = str_hash(o->k[i]) & m; while (o->h[j] >= 0) j = (j + 1) & m; o->h[j] = i; }
    }
    free(e); free(nk); free(nv);
}
static void obj_set(VM *vm, Obj *o, Str *k, Value x) {
    int i = obj_find(o, k);
    if (vm->nmk && (i < 0 || is_ptr_val(x))) esc_container(vm, o);
    if (i >= 0) { o->v[i] = x; return; }
    if (o->n == o->cap) {
        int nc = o->cap * 2;
        Str **nk = (Str **)amalloc(vm, sizeof(Str *) * (size_t)nc);
        Value *nv = (Value *)amalloc(vm, sizeof(Value) * (size_t)nc);
        memcpy(nk, o->k, sizeof(Str *) * (size_t)o->n);
        memcpy(nv, o->v, sizeof(Value) * (size_t)o->n);
        o->k = nk; o->v = nv; o->cap = nc;
    }
    unsigned long long kv, ov;
    if (!o->dirty && key_index(k, &kv)) {   /* ключи-индексы идут первыми по возрастанию: если новый не встаёт в конец — порядок наведём лениво */
        if (o->n && !(key_index(o->k[o->n - 1], &ov) && ov < kv)) o->dirty = 1;
    }
    o->k[o->n] = k; o->v[o->n] = x; o->n++;
    if ((o->h && o->n * 2 + 2 > o->hcap) || (!o->h && o->n >= 16)) obj_rehash(vm, o);
    else if (o->h) {
        unsigned m = (unsigned)o->hcap - 1, j = str_hash(k) & m;
        while (o->h[j] >= 0) j = (j + 1) & m;
        o->h[j] = o->n - 1;
    }
    (void)x;
}

static const char *type_name(Value v) {
    switch (v.t) {
        case T_NONE: return "none";
        case T_BOOL: return "bool";
        case T_INT: case T_BIG: return "int";
        case T_FLT: case T_DEC: return "float";
        case T_STR: return "string";
        case T_ARR: return "array";
        case T_OBJ: return "object";
        case T_FN: case T_NAT: return "function";
        case T_TYPE: return "type";
        case T_STREAM: return "stream";
        case T_TASK: return "task";
        case T_BYTES: return "bytes";
        case T_ERR: return "error";
    }
    return "?";
}

static void fmt_float(double f, char *buf, size_t cap) {
    if (isnan(f)) { snprintf(buf, cap, "nan"); return; }
    if (isinf(f)) { snprintf(buf, cap, f < 0 ? "-inf" : "inf"); return; }
    if (f == floor(f) && fabs(f) < 1e21) { if (f == 0) f = 0.0; snprintf(buf, cap, "%.1f", f); return; }
    for (int p = 1; p <= 17; p++) {
        snprintf(buf, cap, "%.*g", p, f);
        if (strtod(buf, NULL) == f) break;
    }
}

static void repr_to(SB *sb, Value v, int top);
static Arr *stream_to_arr(VM *vm, Value v);
static void big_repr(SB *sb, Value v);
static void dec_repr(SB *sb, Value v);
static int dec_cmp_values(Value a, Value b);
static double big_to_double(Value v);
static const char *nat_name(int id);
static int big_eq(Value a, Value b);
/* int64 -> десятичная строка без snprintf (он заметно дороже самого разбора); возвращает длину */
static inline int itoa64(int64_t x, char *out) {
    char t[24]; int n = 0; uint64_t u = x < 0 ? 0 - (uint64_t)x : (uint64_t)x;
    do { t[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    int w = 0; if (x < 0) out[w++] = '-';
    while (n) out[w++] = t[--n];
    out[w] = 0; return w;
}
static void repr_to(SB *sb, Value v, int top) {
    char buf[64];
    switch (v.t) {
        case T_NONE: sb_cs(sb, "none"); break;
        case T_BOOL: sb_cs(sb, v.u.b ? "true" : "false"); break;
        case T_INT: itoa64(v.u.i, buf); sb_cs(sb, buf); break;
        case T_FLT: fmt_float(v.u.f, buf, sizeof buf); sb_cs(sb, buf); break;
        case T_STR:
            if (top) { sb_add(sb, v.u.s->s, v.u.s->len); break; }
            sb_c(sb, '"');
            for (int i = 0; i < v.u.s->len; i++) {
                char c = v.u.s->s[i];
                if (c == '"') sb_cs(sb, "\\\"");
                else if (c == '\\') sb_cs(sb, "\\\\");
                else if (c == '\n') sb_cs(sb, "\\n");
                else if (c == '\t') sb_cs(sb, "\\t");
                else sb_c(sb, c);
            }
            sb_c(sb, '"');
            break;
        case T_ARR:
            sb_c(sb, '[');
            for (int i = 0; i < v.u.a->n; i++) { if (i) sb_cs(sb, ", "); repr_to(sb, arr_at(v.u.a, i), 0); }
            sb_c(sb, ']');
            break;
        case T_OBJ:
            if (v.u.o->type) sb_add(sb, v.u.o->type->name->s, v.u.o->type->name->len);
            sb_c(sb, '[');
            obj_norm(v.u.o);
            if (v.u.o->n == 0) sb_c(sb, ':');
            for (int i = 0; i < v.u.o->n; i++) {
                if (i) sb_cs(sb, ", ");
                sb_add(sb, v.u.o->k[i]->s, v.u.o->k[i]->len);
                sb_cs(sb, ": ");
                repr_to(sb, v.u.o->v[i], 0);
            }
            sb_c(sb, ']');
            break;
        case T_FN:
            sb_cs(sb, "<fn ");
            sb_cs(sb, v.u.fn->name ? v.u.fn->name->s : "lambda");
            sb_c(sb, '>');
            break;
        case T_NAT: sb_cs(sb, "<fn "); sb_cs(sb, nat_name(v.u.nat)); sb_c(sb, '>'); break;
        case T_BIG: big_repr(sb, v); break;
        case T_DEC: dec_repr(sb, v); break;
        case T_TASK: sb_cs(sb, "<task>"); break;
        case T_BYTES: { sb_cs(sb, "<bytes"); int L = v.u.s->len; for (int i = 0; i < L && i < 32; i++) { char t[4]; snprintf(t, sizeof t, " %02x", (unsigned char)v.u.s->s[i]); sb_cs(sb, t); } if (L > 32) { char t[40]; snprintf(t, sizeof t, " ... %d bytes", L); sb_cs(sb, t); } sb_c(sb, '>'); break; }
        case T_STREAM: repr_to(sb, V_arr(stream_to_arr(sb->vm, v)), top); break;
        case T_TYPE: sb_cs(sb, "<type "); sb_add(sb, v.u.td->name->s, v.u.td->name->len); sb_c(sb, '>'); break;
        case T_ERR: sb_cs(sb, "error("); { Value s = V_str(v.u.s); repr_to(sb, s, 0); } sb_c(sb, ')'); break;
    }
}
static Str *to_str(VM *vm, Value v, int top) {
    if (v.t == T_STR && top) return v.u.s;
    if (v.t == T_INT) { char b[24]; int n = itoa64(v.u.i, b); return mkstr(vm, b, n); }
    SB sb; sb_init(vm, &sb);
    repr_to(&sb, v, top);
    return sb_str(&sb);
}

static int is_num(Value v) { return v.t == T_INT || v.t == T_FLT || v.t == T_BIG || v.t == T_DEC; }
static double dec_to_double(Value v);
static double as_f(Value v) { return v.t == T_INT ? (double)v.u.i : v.t == T_BIG ? big_to_double(v) : v.t == T_DEC ? dec_to_double(v) : v.u.f; }

static int val_eq(Value a, Value b) {
    if (is_num(a) && is_num(b)) {
        if (a.t == T_INT && b.t == T_INT) return a.u.i == b.u.i;
        if (a.t == T_BIG && b.t == T_BIG) return big_eq(a, b);
        if ((a.t == T_BIG && b.t == T_INT) || (a.t == T_INT && b.t == T_BIG)) return 0;
        if (a.t == T_DEC || b.t == T_DEC) return dec_cmp_values(a, b) == 0;
        return as_f(a) == as_f(b);
    }
    if (a.t != b.t) return 0;
    switch (a.t) {
        case T_NONE: return 1;
        case T_BOOL: return a.u.b == b.u.b;
        case T_STR: case T_ERR: return str_eq(a.u.s, b.u.s);
        case T_ARR:
            if (a.u.a == b.u.a) return 1;
            if (a.u.a->n != b.u.a->n) return 0;
            for (int i = 0; i < a.u.a->n; i++) if (!val_eq(arr_at(a.u.a, i), arr_at(b.u.a, i))) return 0;
            return 1;
        case T_OBJ: {
            if (a.u.o == b.u.o) return 1;
            if (a.u.o->type != b.u.o->type) return 0;
            if (a.u.o->n != b.u.o->n) return 0;
            for (int i = 0; i < a.u.o->n; i++) {
                int j = obj_find(b.u.o, a.u.o->k[i]);
                if (j < 0 || !val_eq(a.u.o->v[i], b.u.o->v[j])) return 0;
            }
            return 1;
        }
        case T_FN: return a.u.fn == b.u.fn;
        case T_NAT: return a.u.nat == b.u.nat;
        case T_TYPE: return a.u.td == b.u.td;
        case T_STREAM: return a.u.sm == b.u.sm;
        case T_TASK: return a.u.task == b.u.task;
        case T_BYTES: return a.u.s->len == b.u.s->len && memcmp(a.u.s->s, b.u.s->s, (size_t)a.u.s->len) == 0;
        default: return 0;
    }
}

static Value deep_copy(VM *vm, Value v) {
    if (v.t == T_ARR) {
        if (v.u.a->kind && vm->wid == 0) return V_arr(arr_clone_compact(vm, v.u.a));
        Arr *a = arr_new(vm, v.u.a->n);
        for (int i = 0; i < v.u.a->n; i++) arr_push(vm, a, deep_copy(vm, arr_at(v.u.a, i)));
        return V_arr(a);
    }
    if (v.t == T_OBJ) {
        Obj *o = obj_new(vm); o->type = v.u.o->type;
        for (int i = 0; i < v.u.o->n; i++) obj_set(vm, o, v.u.o->k[i], deep_copy(vm, v.u.o->v[i]));
        return V_obj(o);
    }
    return v;
}
static Value shallow_copy(VM *vm, Value v) {
    if (v.t == T_ARR) {
        if (v.u.a->kind && vm->wid == 0) return V_arr(arr_clone_compact(vm, v.u.a));
        Arr *a = arr_new(vm, v.u.a->n);
        for (int i = 0; i < v.u.a->n; i++) arr_push(vm, a, arr_at(v.u.a, i));
        return V_arr(a);
    }
    if (v.t == T_OBJ) {
        Obj *o = obj_new(vm); o->type = v.u.o->type;
        for (int i = 0; i < v.u.o->n; i++) obj_set(vm, o, v.u.o->k[i], v.u.o->v[i]);
        return V_obj(o);
    }
    return v;
}
/* ===== a2_big ===== */

/* ---------------------------------------------------------------- большие целые (int без ограничения) */
/* Модуль хранится по основанию 1e9, младший разряд первым. Всё, что помещается в int64, хранится как T_INT. */
static void rt(VM *vm, int line, const char *fmt, ...);
#define BIG_BASE 1000000000u

static Big *big_alloc(VM *vm, int n) {
    Big *b = (Big *)amalloc(vm, sizeof(Big) + sizeof(uint32_t) * (size_t)(n + 1));
    b->n = n; b->sign = 1; b->hp = 0;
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
/* ===== a3_dec ===== */
/* ---------------------------------------------------------------- десятичные числа произвольной точности
   Значение = m / 10^s (m — int или большое int, s >= 0). Тип называется float: с precision(n) все дробные числа такие,
   иначе float — обычный double, а десятичные получаются из литералов 0.1d, 5d и функции dec(). */
enum { OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POW, OP_EQ, OP_NE, OP_LT, OP_GT, OP_LE, OP_GE, OP_AND, OP_OR, OP_IN, OP_IS, OP_NC, OP_NEG, OP_NOT, OP_ASSIGN, OP_MUTASSIGN, OP_BAND, OP_BOR, OP_BXOR, OP_SHL, OP_SHR, OP_HAS };
struct Dec { Value m; int s; };

static Value V_decv(Dec *d) { Value v = V_none(); v.t = T_DEC; v.u.dec = d; return v; }
static Value dec_new(VM *vm, Value m, int s) { Dec *d = (Dec *)amalloc(vm, sizeof(Dec)); d->m = m; d->s = s; return V_decv(d); }
static int dec_p(VM *vm) { return vm->prec > 0 ? vm->prec : 30; }

/* 10^k как значение-целое: кэш в обычной памяти (не в арене), общий для потоков */
#define P10_MAX 4200
static Big *P10C[P10_MAX];
static Value pow10v(VM *vm, int k) {
    if (k < 0 || k >= P10_MAX) rt(vm, 0, "precision is too large");
    if (k < 19) { int64_t r = 1; for (int i = 0; i < k; i++) r *= 10; return V_int(r); }
    Big *c = __atomic_load_n(&P10C[k], __ATOMIC_ACQUIRE);
    if (!c) {
        Value v = big_arith(vm, 4, V_int(10), V_int(k), 0);
        Big *src = big_of(vm, v);
        c = (Big *)malloc(sizeof(Big) + sizeof(uint32_t) * (size_t)(src->n + 1));
        c->n = src->n; c->sign = 1; memcpy(c->d, src->d, sizeof(uint32_t) * (size_t)(src->n + 1));
        __atomic_store_n(&P10C[k], c, __ATOMIC_RELEASE);
    }
    return big_norm(c);   /* big_norm не копирует: значение указывает на кэш; операции над ним результат в арене */
}
static int vsign(Value v) { return v.t == T_INT ? (v.u.i < 0 ? -1 : v.u.i > 0 ? 1 : 0) : (v.u.big->n == 0 ? 0 : v.u.big->sign); }
static Value vneg(VM *vm, Value v) { return big_arith(vm, 1, V_int(0), v, 0); }
static Value vabs(VM *vm, Value v) { return vsign(v) < 0 ? vneg(vm, v) : v; }
static Value vmul(VM *vm, Value a, Value b) { return big_arith(vm, 2, a, b, 0); }
static Value vadd(VM *vm, Value a, Value b) { return big_arith(vm, 0, a, b, 0); }
static Value vsub(VM *vm, Value a, Value b) { return big_arith(vm, 1, a, b, 0); }
static int vcmp(VM *vm, Value a, Value b) {
    if (a.t == T_INT && b.t == T_INT) return a.u.i < b.u.i ? -1 : a.u.i > b.u.i ? 1 : 0;
    return big_cmp(vm, a, b);
}
/* деление модулей с усечением: q, r для |a| / |b| (b != 0) */
static void vdivmod_abs(VM *vm, Value a, Value b, Value *q, Value *r) {
    Big *x = big_of(vm, vabs(vm, a)), *y = big_of(vm, vabs(vm, b)), *qq, *rr;
    mag_divmod(vm, x, y, &qq, &rr);
    qq->sign = 1; rr->sign = 1;
    *q = big_norm(qq); *r = big_norm(rr);
}

/* ---- текстовая форма без арены (для вывода, преобразования в double и сравнения) ---- */
typedef struct { int neg; char *dig; int n; int s; } DT;   /* цифры без знака, s знаков после запятой */
static void dt_free(DT *d) { free(d->dig); d->dig = NULL; }
static void dt_norm(DT *d) {   /* убрать ведущие нули целой части и хвостовые нули дробной */
    int lead = 0; while (lead < d->n - d->s - 1 && d->dig[lead] == '0') lead++;
    if (lead) { memmove(d->dig, d->dig + lead, (size_t)(d->n - lead)); d->n -= lead; }
    while (d->s > 0 && d->n > 1 && d->dig[d->n - 1] == '0') { d->n--; d->s--; }
    if (d->n == 1 && d->dig[0] == '0') d->neg = 0;
    d->dig[d->n] = 0;
}
static int dt_parse(const char *t, int len, DT *d) {   /* [+-]цифры[.цифры][e[+-]цифры]; 0 при ошибке */
    int i = 0, neg = 0;
    while (i < len && isspace((unsigned char)t[i])) i++;
    while (len > i && isspace((unsigned char)t[len - 1])) len--;
    if (i < len && (t[i] == '+' || t[i] == '-')) { neg = t[i] == '-'; i++; }
    char *dig = (char *)malloc((size_t)(len - i) + 8); int n = 0, s = 0, seen = 0, dot = 0;
    for (; i < len; i++) {
        if (isdigit((unsigned char)t[i])) { dig[n++] = t[i]; seen = 1; if (dot) s++; }
        else if (t[i] == '.' && !dot) dot = 1;
        else break;
    }
    if (!seen) { free(dig); return 0; }
    long ex = 0;
    if (i < len && (t[i] == 'e' || t[i] == 'E')) {
        i++; int en = 0; if (i < len && (t[i] == '+' || t[i] == '-')) { en = t[i] == '-'; i++; }
        if (i >= len) { free(dig); return 0; }
        for (; i < len && isdigit((unsigned char)t[i]); i++) { ex = ex * 10 + (t[i] - '0'); if (ex > 100000) { free(dig); return 0; } }
        if (en) ex = -ex;
    }
    if (i != len) { free(dig); return 0; }
    long sc = (long)s - ex;
    if (sc < 0) { dig = (char *)realloc(dig, (size_t)(n - sc) + 2); for (long k = 0; k < -sc; k++) dig[n++] = '0'; sc = 0; }
    d->neg = neg; d->dig = dig; d->n = n; d->s = (int)sc; dig[n] = 0;
    return 1;
}
static void m_digits(Value m, DT *d) {   /* цифры мантиссы (модуль) */
    if (m.t == T_INT) {
        char buf[32]; uint64_t u = m.u.i < 0 ? (uint64_t)0 - (uint64_t)m.u.i : (uint64_t)m.u.i;
        snprintf(buf, sizeof buf, "%llu", (unsigned long long)u);
        d->n = (int)strlen(buf); d->dig = (char *)malloc((size_t)d->n + 2); memcpy(d->dig, buf, (size_t)d->n + 1); d->neg = m.u.i < 0;
        return;
    }
    const Big *b = m.u.big;
    d->dig = (char *)malloc((size_t)b->n * 9 + 4); int k = 0;
    k += snprintf(d->dig + k, 12, "%u", b->d[b->n - 1]);
    for (int i = b->n - 2; i >= 0; i--) k += snprintf(d->dig + k, 12, "%09u", b->d[i]);
    d->n = k; d->neg = b->sign < 0;
}
static void dec_dt(Value v, DT *d) {   /* T_DEC -> DT, нормализованный: цифр не меньше s+1 */
    m_digits(v.u.dec->m, d); d->s = v.u.dec->s;
    if (d->n <= d->s) {
        int pad = d->s - d->n + 1;
        d->dig = (char *)realloc(d->dig, (size_t)(d->n + pad) + 2);
        memmove(d->dig + pad, d->dig, (size_t)d->n); memset(d->dig, '0', (size_t)pad); d->n += pad;
    }
    d->dig[d->n] = 0; dt_norm(d);
}
/* число любого вида -> DT; 0 для не конечных значений */
static int num_dt(Value v, DT *d) {
    switch (v.t) {
        case T_DEC: dec_dt(v, d); return 1;
        case T_INT: case T_BIG: m_digits(v, d); d->s = 0; dt_norm(d); return 1;
        case T_BOOL: m_digits(V_int(v.u.b), d); d->s = 0; return 1;
        case T_FLT: { if (!isfinite(v.u.f)) return 0; char buf[64]; fmt_float(v.u.f, buf, sizeof buf); if (!dt_parse(buf, (int)strlen(buf), d)) return 0; dt_norm(d); return 1; }
        default: return 0;
    }
}
static int dt_cmp(const DT *a, const DT *b) {
    int za = a->n == 1 && a->dig[0] == '0', zb = b->n == 1 && b->dig[0] == '0';
    if (za && zb) return 0;
    if (a->neg != b->neg) return a->neg ? -1 : 1;
    int ia = a->n - a->s, ib = b->n - b->s, c = 0;
    if (ia != ib) c = ia < ib ? -1 : 1;
    else {
        int m = a->n > b->n ? a->n : b->n;
        for (int k = 0; k < m && !c; k++) { char x = k < a->n ? a->dig[k] : '0', y = k < b->n ? b->dig[k] : '0'; if (x != y) c = x < y ? -1 : 1; }
    }
    return a->neg ? -c : c;
}
/* сравнение двух чисел, из которых хотя бы одно — decimal; 2 — если сравнить нельзя (nan/inf) */
static int dec_cmp_values(Value a, Value b) {
    DT x, y;
    if (!num_dt(a, &x)) return 2;
    if (!num_dt(b, &y)) { dt_free(&x); return 2; }
    int c = dt_cmp(&x, &y); dt_free(&x); dt_free(&y); return c;
}
/* текст значения: целое выглядит как 12.0, хвостовые нули дроби убраны */
static char *dec_text(Value v) {
    DT d; dec_dt(v, &d);
    int il = d.n - d.s; char *o = (char *)malloc((size_t)d.n + 6); int k = 0;
    if (d.neg) o[k++] = '-';
    memcpy(o + k, d.dig, (size_t)il); k += il; o[k++] = '.';
    if (d.s) { memcpy(o + k, d.dig + il, (size_t)d.s); k += d.s; } else o[k++] = '0';
    o[k] = 0; dt_free(&d); return o;
}
static void dec_repr(SB *sb, Value v) { char *t = dec_text(v); sb_cs(sb, t); free(t); }
static double dec_to_double(Value v) { char *t = dec_text(v); double r = strtod(t, NULL); free(t); return r; }

/* ---- создание ---- */
static Value dec_from_dt(VM *vm, const DT *d) {
    Value m = big_parse(vm, d->dig, d->n, d->neg);
    return dec_new(vm, m, d->s);
}
static Value dec_parse_str(VM *vm, const char *t, int len) {   /* none, если запись неверна */
    DT d; if (!dt_parse(t, len, &d)) return V_none();
    Value r = dec_from_dt(vm, &d); dt_free(&d); return r;
}
/* любое число -> decimal; не конечный double остаётся double */
static Value to_dec(VM *vm, Value v) {
    if (v.t == T_DEC) return v;
    if (v.t == T_INT || v.t == T_BIG) return dec_new(vm, v, 0);
    if (v.t == T_BOOL) return dec_new(vm, V_int(v.u.b), 0);
    if (v.t == T_FLT) {
        if (!isfinite(v.u.f)) return v;
        char buf[64]; fmt_float(v.u.f, buf, sizeof buf);
        return dec_parse_str(vm, buf, (int)strlen(buf));
    }
    return v;
}

/* ---- арифметика ---- */
static Value dec_round_to(VM *vm, Value d, int P) {   /* до P знаков после запятой, .5 — от нуля */
    Dec *x = d.u.dec; if (x->s <= P) return d;
    Value div = pow10v(vm, x->s - P), q, r;
    vdivmod_abs(vm, x->m, div, &q, &r);
    if (vcmp(vm, vmul(vm, V_int(2), r), div) >= 0) q = vadd(vm, q, V_int(1));
    if (vsign(x->m) < 0) q = vneg(vm, q);
    return dec_new(vm, q, P);
}
static void dec_align(VM *vm, Dec *a, Dec *b, Value *p, Value *q, int *s) {
    *s = a->s > b->s ? a->s : b->s;
    *p = a->s < *s ? vmul(vm, a->m, pow10v(vm, *s - a->s)) : a->m;
    *q = b->s < *s ? vmul(vm, b->m, pow10v(vm, *s - b->s)) : b->m;
}
static Value dec_div(VM *vm, Dec *a, Dec *b) {
    if (vsign(b->m) == 0) return V_err(vm, "division by zero");
    int P = dec_p(vm);
    Value num = vmul(vm, a->m, pow10v(vm, P + 1 + b->s)), den = vmul(vm, b->m, pow10v(vm, a->s)), q, r;
    int neg = (vsign(num) < 0) != (vsign(den) < 0);
    vdivmod_abs(vm, num, den, &q, &r);
    if (neg) q = vneg(vm, q);
    return dec_round_to(vm, dec_new(vm, q, P + 1), P);
}
static Value dec_from_double(VM *vm, double x) { return to_dec(vm, V_flt(x)); }
/* op: OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POW */
static Value dec_arith_raw(VM *vm, int op, Value a, Value b, int line) {
    Value x = to_dec(vm, a), y = to_dec(vm, b);
    if (x.t != T_DEC || y.t != T_DEC) {   /* inf / nan: обычная арифметика double */
        double u = as_f(a), v = as_f(b);
        switch (op) {
            case OP_ADD: return V_flt(u + v); case OP_SUB: return V_flt(u - v); case OP_MUL: return V_flt(u * v);
            case OP_DIV: if (v == 0) return V_err(vm, "division by zero"); return V_flt(u / v);
            case OP_MOD: if (v == 0) return V_err(vm, "division by zero"); { double r = fmod(u, v); if (r != 0 && ((r < 0) != (v < 0))) r += v; return V_flt(r); }
            default: return V_flt(pow(u, v));
        }
    }
    Dec *p = x.u.dec, *q = y.u.dec; int P = dec_p(vm);
    switch (op) {
        case OP_ADD: case OP_SUB: {
            Value m1, m2; int s; dec_align(vm, p, q, &m1, &m2, &s);
            return dec_round_to(vm, dec_new(vm, op == OP_ADD ? vadd(vm, m1, m2) : vsub(vm, m1, m2), s), P);
        }
        case OP_MUL: return dec_round_to(vm, dec_new(vm, vmul(vm, p->m, q->m), p->s + q->s), P);
        case OP_DIV: return dec_div(vm, p, q);
        case OP_MOD: {
            Value m1, m2; int s; dec_align(vm, p, q, &m1, &m2, &s);
            if (vsign(m2) == 0) return V_err(vm, "division by zero");
            return dec_new(vm, big_arith(vm, 3, m1, m2, line), s);
        }
        default: {   /* ** */
            Value div = pow10v(vm, q->s), e, r;
            vdivmod_abs(vm, q->m, div, &e, &r);
            if (vsign(r) == 0) {   /* целая степень */
                if (e.t != T_INT || e.u.i > 100000) rt(vm, line, "exponent too large");
                int64_t k = e.u.i; int neg = vsign(q->m) < 0;
                Value res = dec_new(vm, V_int(1), 0), base = x;
                while (k > 0) {
                    if (k & 1) res = dec_round_to(vm, dec_new(vm, vmul(vm, res.u.dec->m, base.u.dec->m), res.u.dec->s + base.u.dec->s), P);
                    k >>= 1;
                    if (k) base = dec_round_to(vm, dec_new(vm, vmul(vm, base.u.dec->m, base.u.dec->m), base.u.dec->s * 2), P);
                }
                { Value one = dec_new(vm, V_int(1), 0); return neg ? dec_div(vm, one.u.dec, res.u.dec) : res; }
            }
            return dec_from_double(vm, pow(dec_to_double(x), dec_to_double(y)));
        }
    }
}
static Value dec_neg(VM *vm, Value d) { return dec_new(vm, vneg(vm, d.u.dec->m), d.u.dec->s); }
static Value dec_abs(VM *vm, Value d) { return vsign(d.u.dec->m) < 0 ? dec_neg(vm, d) : d; }
/* целая часть: mode 0 floor, 1 ceil, 2 trunc, 3 round (.5 от нуля); результат int */
static Value dec_to_int(VM *vm, Value d, int mode) {
    Dec *x = d.u.dec; if (x->s == 0) return x->m;
    Value div = pow10v(vm, x->s), q, r;
    vdivmod_abs(vm, x->m, div, &q, &r);
    int neg = vsign(x->m) < 0, nz = vsign(r) != 0;
    if (!nz) return neg ? vneg(vm, q) : q;
    switch (mode) {
        case 2: return neg ? vneg(vm, q) : q;
        case 0: return neg ? vneg(vm, vadd(vm, q, V_int(1))) : q;
        case 1: return neg ? vneg(vm, q) : vadd(vm, q, V_int(1));
        default: if (vcmp(vm, vmul(vm, V_int(2), r), div) >= 0) q = vadd(vm, q, V_int(1)); return neg ? vneg(vm, q) : q;
    }
}
static Value dec_sqrt_raw(VM *vm, Value d) {
    Dec *x = d.u.dec;
    if (vsign(x->m) < 0) return V_flt(NAN);
    int P = dec_p(vm), Q = P + 1;
    if (x->s > 2 * Q) d = dec_round_to(vm, d, 2 * Q), x = d.u.dec;
    Value n = vmul(vm, x->m, pow10v(vm, 2 * Q - x->s));
    Value r;
    if (vcmp(vm, n, V_int(2)) < 0) r = n;
    else {
        DT t; m_digits(n, &t); int nd = t.n; dt_free(&t);
        Value cur = pow10v(vm, (nd + 1) / 2);
        for (;;) {   /* Ньютон по целым */
            Value qv, rv; vdivmod_abs(vm, n, cur, &qv, &rv);
            Value y = big_arith(vm, 5, vadd(vm, cur, qv), V_int(2), 0);
            if (vcmp(vm, y, cur) >= 0) break;
            cur = y;
        }
        r = cur;
    }
    return dec_round_to(vm, dec_new(vm, r, Q), P);
}

/* копия значения вне арены (для литералов, хранимых в узлах дерева) */
static Value dec_persist(Value d) {
    Dec *x = d.u.dec, *y = (Dec *)malloc(sizeof(Dec));
    y->s = x->s; y->m = x->m;
    if (x->m.t == T_BIG) {
        Big *b = x->m.u.big, *c = (Big *)malloc(sizeof(Big) + sizeof(uint32_t) * (size_t)(b->n + 1));
        c->n = b->n; c->sign = b->sign; memcpy(c->d, b->d, sizeof(uint32_t) * (size_t)(b->n + 1));
        y->m.u.big = c;
    }
    return V_decv(y);
}

/* Промежуточные вычисления над большими целыми засоряют арену; оставляем в ней только результат: копируем его, откатываем арену и кладём заново */
static Value dec_compact(VM *vm, Value r, Block *b0, size_t u0) {
    if (r.t != T_DEC || !b0 || vm->blocks != b0 || vm->gcruns) return r;
    char *base = (char *)(b0 + 1) + u0;
    Dec *x = r.u.dec;
    int dec_above = (char *)x >= base, mant_above = x->m.t == T_BIG && (char *)x->m.u.big >= base;
    if (!dec_above && !mant_above) return r;
    uint32_t tmp[512]; int sign = 1, n = 0; int64_t small = 0; Value m = x->m; int s = x->s;
    if (m.t == T_BIG) {
        n = m.u.big->n; sign = m.u.big->sign;
        if (n > 500) return r;
        memcpy(tmp, m.u.big->d, sizeof(uint32_t) * (size_t)n);
    } else small = m.u.i;
    b0->used = u0;
    Value nm;
    if (n) { Big *b = big_alloc(vm, n); b->sign = sign; memcpy(b->d, tmp, sizeof(uint32_t) * (size_t)n); nm = V_bigval(b); }
    else nm = V_int(small);
    return dec_new(vm, nm, s);
}
static Value dec_arith(VM *vm, int op, Value a, Value b, int line) {
    Block *b0 = vm->blocks; size_t u0 = b0 ? b0->used : 0;
    return dec_compact(vm, dec_arith_raw(vm, op, a, b, line), b0, u0);
}
static Value dec_sqrt(VM *vm, Value d) {
    Block *b0 = vm->blocks; size_t u0 = b0 ? b0->used : 0;
    return dec_compact(vm, dec_sqrt_raw(vm, d), b0, u0);
}
/* ===== a4_case ===== */
/* Автоматически создано tools/gen_case.js — простые соответствия регистра Unicode (как у toUpperCase/toLowerCase в JS). Не править руками. */
typedef struct { uint32_t lo, hi; int32_t d; int st; } CaseR;
static const CaseR CASE_UP[] = {{0x61,0x7a,-32,1},{0xb5,0xb5,743,1},{0xe0,0xf6,-32,1},{0xf8,0xfe,-32,1},{0xff,0xff,121,1},{0x101,0x12f,-1,2},{0x131,0x131,-232,1},{0x133,0x137,-1,2},{0x13a,0x148,-1,2},{0x14b,0x177,-1,2},{0x17a,0x17e,-1,2},{0x17f,0x17f,-300,1},{0x180,0x180,195,1},{0x183,0x185,-1,2},{0x188,0x188,-1,1},{0x18c,0x18c,-1,1},{0x192,0x192,-1,1},{0x195,0x195,97,1},{0x199,0x199,-1,1},{0x19a,0x19a,163,1},{0x19b,0x19b,42561,1},{0x19e,0x19e,130,1},{0x1a1,0x1a5,-1,2},{0x1a8,0x1a8,-1,1},{0x1ad,0x1ad,-1,1},{0x1b0,0x1b0,-1,1},{0x1b4,0x1b6,-1,2},{0x1b9,0x1b9,-1,1},{0x1bd,0x1bd,-1,1},{0x1bf,0x1bf,56,1},{0x1c5,0x1c5,-1,1},{0x1c6,0x1c6,-2,1},{0x1c8,0x1c8,-1,1},{0x1c9,0x1c9,-2,1},{0x1cb,0x1cb,-1,1},{0x1cc,0x1cc,-2,1},{0x1ce,0x1dc,-1,2},{0x1dd,0x1dd,-79,1},{0x1df,0x1ef,-1,2},{0x1f2,0x1f2,-1,1},{0x1f3,0x1f3,-2,1},{0x1f5,0x1f5,-1,1},{0x1f9,0x21f,-1,2},{0x223,0x233,-1,2},{0x23c,0x23c,-1,1},{0x23f,0x240,10815,1},{0x242,0x242,-1,1},{0x247,0x24f,-1,2},{0x250,0x250,10783,1},{0x251,0x251,10780,1},{0x252,0x252,10782,1},{0x253,0x253,-210,1},{0x254,0x254,-206,1},{0x256,0x257,-205,1},{0x259,0x259,-202,1},{0x25b,0x25b,-203,1},{0x25c,0x25c,42319,1},{0x260,0x260,-205,1},{0x261,0x261,42315,1},{0x263,0x263,-207,1},{0x264,0x264,42343,1},{0x265,0x265,42280,1},{0x266,0x266,42308,1},{0x268,0x268,-209,1},{0x269,0x269,-211,1},{0x26a,0x26a,42308,1},{0x26b,0x26b,10743,1},{0x26c,0x26c,42305,1},{0x26f,0x26f,-211,1},{0x271,0x271,10749,1},{0x272,0x272,-213,1},{0x275,0x275,-214,1},{0x27d,0x27d,10727,1},{0x280,0x280,-218,1},{0x282,0x282,42307,1},{0x283,0x283,-218,1},{0x287,0x287,42282,1},{0x288,0x288,-218,1},{0x289,0x289,-69,1},{0x28a,0x28b,-217,1},{0x28c,0x28c,-71,1},{0x292,0x292,-219,1},{0x29d,0x29d,42261,1},{0x29e,0x29e,42258,1},{0x345,0x345,84,1},{0x371,0x373,-1,2},{0x377,0x377,-1,1},{0x37b,0x37d,130,1},{0x3ac,0x3ac,-38,1},{0x3ad,0x3af,-37,1},{0x3b1,0x3c1,-32,1},{0x3c2,0x3c2,-31,1},{0x3c3,0x3cb,-32,1},{0x3cc,0x3cc,-64,1},{0x3cd,0x3ce,-63,1},{0x3d0,0x3d0,-62,1},{0x3d1,0x3d1,-57,1},{0x3d5,0x3d5,-47,1},{0x3d6,0x3d6,-54,1},{0x3d7,0x3d7,-8,1},{0x3d9,0x3ef,-1,2},{0x3f0,0x3f0,-86,1},{0x3f1,0x3f1,-80,1},{0x3f2,0x3f2,7,1},{0x3f3,0x3f3,-116,1},{0x3f5,0x3f5,-96,1},{0x3f8,0x3f8,-1,1},{0x3fb,0x3fb,-1,1},{0x430,0x44f,-32,1},{0x450,0x45f,-80,1},{0x461,0x481,-1,2},{0x48b,0x4bf,-1,2},{0x4c2,0x4ce,-1,2},{0x4cf,0x4cf,-15,1},{0x4d1,0x52f,-1,2},{0x561,0x586,-48,1},{0x10d0,0x10fa,3008,1},{0x10fd,0x10ff,3008,1},{0x13f8,0x13fd,-8,1},{0x1c80,0x1c80,-6254,1},{0x1c81,0x1c81,-6253,1},{0x1c82,0x1c82,-6244,1},{0x1c83,0x1c84,-6242,1},{0x1c85,0x1c85,-6243,1},{0x1c86,0x1c86,-6236,1},{0x1c87,0x1c87,-6181,1},{0x1c88,0x1c88,35266,1},{0x1c8a,0x1c8a,-1,1},{0x1d79,0x1d79,35332,1},{0x1d7d,0x1d7d,3814,1},{0x1d8e,0x1d8e,35384,1},{0x1e01,0x1e95,-1,2},{0x1e9b,0x1e9b,-59,1},{0x1ea1,0x1eff,-1,2},{0x1f00,0x1f07,8,1},{0x1f10,0x1f15,8,1},{0x1f20,0x1f27,8,1},{0x1f30,0x1f37,8,1},{0x1f40,0x1f45,8,1},{0x1f51,0x1f57,8,2},{0x1f60,0x1f67,8,1},{0x1f70,0x1f71,74,1},{0x1f72,0x1f75,86,1},{0x1f76,0x1f77,100,1},{0x1f78,0x1f79,128,1},{0x1f7a,0x1f7b,112,1},{0x1f7c,0x1f7d,126,1},{0x1fb0,0x1fb1,8,1},{0x1fbe,0x1fbe,-7205,1},{0x1fd0,0x1fd1,8,1},{0x1fe0,0x1fe1,8,1},{0x1fe5,0x1fe5,7,1},{0x214e,0x214e,-28,1},{0x2170,0x217f,-16,1},{0x2184,0x2184,-1,1},{0x24d0,0x24e9,-26,1},{0x2c30,0x2c5f,-48,1},{0x2c61,0x2c61,-1,1},{0x2c65,0x2c65,-10795,1},{0x2c66,0x2c66,-10792,1},{0x2c68,0x2c6c,-1,2},{0x2c73,0x2c73,-1,1},{0x2c76,0x2c76,-1,1},{0x2c81,0x2ce3,-1,2},{0x2cec,0x2cee,-1,2},{0x2cf3,0x2cf3,-1,1},{0x2d00,0x2d25,-7264,1},{0x2d27,0x2d27,-7264,1},{0x2d2d,0x2d2d,-7264,1},{0xa641,0xa66d,-1,2},{0xa681,0xa69b,-1,2},{0xa723,0xa72f,-1,2},{0xa733,0xa76f,-1,2},{0xa77a,0xa77c,-1,2},{0xa77f,0xa787,-1,2},{0xa78c,0xa78c,-1,1},{0xa791,0xa793,-1,2},{0xa794,0xa794,48,1},{0xa797,0xa7a9,-1,2},{0xa7b5,0xa7c3,-1,2},{0xa7c8,0xa7ca,-1,2},{0xa7cd,0xa7db,-1,2},{0xa7f6,0xa7f6,-1,1},{0xab53,0xab53,-928,1},{0xab70,0xabbf,-38864,1},{0xff41,0xff5a,-32,1},{0x10428,0x1044f,-40,1},{0x104d8,0x104fb,-40,1},{0x10597,0x105a1,-39,1},{0x105a3,0x105b1,-39,1},{0x105b3,0x105b9,-39,1},{0x105bb,0x105bc,-39,1},{0x10cc0,0x10cf2,-64,1},{0x10d70,0x10d85,-32,1},{0x118c0,0x118df,-32,1},{0x16e60,0x16e7f,-32,1},{0x16ebb,0x16ed3,-27,1},{0x1e922,0x1e943,-34,1}};
static const CaseR CASE_LO[] = {{0x41,0x5a,32,1},{0xc0,0xd6,32,1},{0xd8,0xde,32,1},{0x100,0x12e,1,2},{0x132,0x136,1,2},{0x139,0x147,1,2},{0x14a,0x176,1,2},{0x178,0x178,-121,1},{0x179,0x17d,1,2},{0x181,0x181,210,1},{0x182,0x184,1,2},{0x186,0x186,206,1},{0x187,0x187,1,1},{0x189,0x18a,205,1},{0x18b,0x18b,1,1},{0x18e,0x18e,79,1},{0x18f,0x18f,202,1},{0x190,0x190,203,1},{0x191,0x191,1,1},{0x193,0x193,205,1},{0x194,0x194,207,1},{0x196,0x196,211,1},{0x197,0x197,209,1},{0x198,0x198,1,1},{0x19c,0x19c,211,1},{0x19d,0x19d,213,1},{0x19f,0x19f,214,1},{0x1a0,0x1a4,1,2},{0x1a6,0x1a6,218,1},{0x1a7,0x1a7,1,1},{0x1a9,0x1a9,218,1},{0x1ac,0x1ac,1,1},{0x1ae,0x1ae,218,1},{0x1af,0x1af,1,1},{0x1b1,0x1b2,217,1},{0x1b3,0x1b5,1,2},{0x1b7,0x1b7,219,1},{0x1b8,0x1b8,1,1},{0x1bc,0x1bc,1,1},{0x1c4,0x1c4,2,1},{0x1c5,0x1c5,1,1},{0x1c7,0x1c7,2,1},{0x1c8,0x1c8,1,1},{0x1ca,0x1ca,2,1},{0x1cb,0x1db,1,2},{0x1de,0x1ee,1,2},{0x1f1,0x1f1,2,1},{0x1f2,0x1f4,1,2},{0x1f6,0x1f6,-97,1},{0x1f7,0x1f7,-56,1},{0x1f8,0x21e,1,2},{0x220,0x220,-130,1},{0x222,0x232,1,2},{0x23a,0x23a,10795,1},{0x23b,0x23b,1,1},{0x23d,0x23d,-163,1},{0x23e,0x23e,10792,1},{0x241,0x241,1,1},{0x243,0x243,-195,1},{0x244,0x244,69,1},{0x245,0x245,71,1},{0x246,0x24e,1,2},{0x370,0x372,1,2},{0x376,0x376,1,1},{0x37f,0x37f,116,1},{0x386,0x386,38,1},{0x388,0x38a,37,1},{0x38c,0x38c,64,1},{0x38e,0x38f,63,1},{0x391,0x3a1,32,1},{0x3a3,0x3ab,32,1},{0x3cf,0x3cf,8,1},{0x3d8,0x3ee,1,2},{0x3f4,0x3f4,-60,1},{0x3f7,0x3f7,1,1},{0x3f9,0x3f9,-7,1},{0x3fa,0x3fa,1,1},{0x3fd,0x3ff,-130,1},{0x400,0x40f,80,1},{0x410,0x42f,32,1},{0x460,0x480,1,2},{0x48a,0x4be,1,2},{0x4c0,0x4c0,15,1},{0x4c1,0x4cd,1,2},{0x4d0,0x52e,1,2},{0x531,0x556,48,1},{0x10a0,0x10c5,7264,1},{0x10c7,0x10c7,7264,1},{0x10cd,0x10cd,7264,1},{0x13a0,0x13ef,38864,1},{0x13f0,0x13f5,8,1},{0x1c89,0x1c89,1,1},{0x1c90,0x1cba,-3008,1},{0x1cbd,0x1cbf,-3008,1},{0x1e00,0x1e94,1,2},{0x1e9e,0x1e9e,-7615,1},{0x1ea0,0x1efe,1,2},{0x1f08,0x1f0f,-8,1},{0x1f18,0x1f1d,-8,1},{0x1f28,0x1f2f,-8,1},{0x1f38,0x1f3f,-8,1},{0x1f48,0x1f4d,-8,1},{0x1f59,0x1f5f,-8,2},{0x1f68,0x1f6f,-8,1},{0x1f88,0x1f8f,-8,1},{0x1f98,0x1f9f,-8,1},{0x1fa8,0x1faf,-8,1},{0x1fb8,0x1fb9,-8,1},{0x1fba,0x1fbb,-74,1},{0x1fbc,0x1fbc,-9,1},{0x1fc8,0x1fcb,-86,1},{0x1fcc,0x1fcc,-9,1},{0x1fd8,0x1fd9,-8,1},{0x1fda,0x1fdb,-100,1},{0x1fe8,0x1fe9,-8,1},{0x1fea,0x1feb,-112,1},{0x1fec,0x1fec,-7,1},{0x1ff8,0x1ff9,-128,1},{0x1ffa,0x1ffb,-126,1},{0x1ffc,0x1ffc,-9,1},{0x2126,0x2126,-7517,1},{0x212a,0x212a,-8383,1},{0x212b,0x212b,-8262,1},{0x2132,0x2132,28,1},{0x2160,0x216f,16,1},{0x2183,0x2183,1,1},{0x24b6,0x24cf,26,1},{0x2c00,0x2c2f,48,1},{0x2c60,0x2c60,1,1},{0x2c62,0x2c62,-10743,1},{0x2c63,0x2c63,-3814,1},{0x2c64,0x2c64,-10727,1},{0x2c67,0x2c6b,1,2},{0x2c6d,0x2c6d,-10780,1},{0x2c6e,0x2c6e,-10749,1},{0x2c6f,0x2c6f,-10783,1},{0x2c70,0x2c70,-10782,1},{0x2c72,0x2c72,1,1},{0x2c75,0x2c75,1,1},{0x2c7e,0x2c7f,-10815,1},{0x2c80,0x2ce2,1,2},{0x2ceb,0x2ced,1,2},{0x2cf2,0x2cf2,1,1},{0xa640,0xa66c,1,2},{0xa680,0xa69a,1,2},{0xa722,0xa72e,1,2},{0xa732,0xa76e,1,2},{0xa779,0xa77b,1,2},{0xa77d,0xa77d,-35332,1},{0xa77e,0xa786,1,2},{0xa78b,0xa78b,1,1},{0xa78d,0xa78d,-42280,1},{0xa790,0xa792,1,2},{0xa796,0xa7a8,1,2},{0xa7aa,0xa7aa,-42308,1},{0xa7ab,0xa7ab,-42319,1},{0xa7ac,0xa7ac,-42315,1},{0xa7ad,0xa7ad,-42305,1},{0xa7ae,0xa7ae,-42308,1},{0xa7b0,0xa7b0,-42258,1},{0xa7b1,0xa7b1,-42282,1},{0xa7b2,0xa7b2,-42261,1},{0xa7b3,0xa7b3,928,1},{0xa7b4,0xa7c2,1,2},{0xa7c4,0xa7c4,-48,1},{0xa7c5,0xa7c5,-42307,1},{0xa7c6,0xa7c6,-35384,1},{0xa7c7,0xa7c9,1,2},{0xa7cb,0xa7cb,-42343,1},{0xa7cc,0xa7da,1,2},{0xa7dc,0xa7dc,-42561,1},{0xa7f5,0xa7f5,1,1},{0xff21,0xff3a,32,1},{0x10400,0x10427,40,1},{0x104b0,0x104d3,40,1},{0x10570,0x1057a,39,1},{0x1057c,0x1058a,39,1},{0x1058c,0x10592,39,1},{0x10594,0x10595,39,1},{0x10c80,0x10cb2,64,1},{0x10d50,0x10d65,32,1},{0x118a0,0x118bf,32,1},{0x16e40,0x16e5f,32,1},{0x16ea0,0x16eb8,27,1},{0x1e900,0x1e921,34,1}};
typedef struct { uint32_t c; const char *s; } CaseM;
static const CaseM CASE_UPM[] = {{0xdf,"\123\123"},{0x149,"\312\274\116"},{0x1f0,"\112\314\214"},{0x390,"\316\231\314\210\314\201"},{0x3b0,"\316\245\314\210\314\201"},{0x587,"\324\265\325\222"},{0x1e96,"\110\314\261"},{0x1e97,"\124\314\210"},{0x1e98,"\127\314\212"},{0x1e99,"\131\314\212"},{0x1e9a,"\101\312\276"},{0x1f50,"\316\245\314\223"},{0x1f52,"\316\245\314\223\314\200"},{0x1f54,"\316\245\314\223\314\201"},{0x1f56,"\316\245\314\223\315\202"},{0x1f80,"\341\274\210\316\231"},{0x1f81,"\341\274\211\316\231"},{0x1f82,"\341\274\212\316\231"},{0x1f83,"\341\274\213\316\231"},{0x1f84,"\341\274\214\316\231"},{0x1f85,"\341\274\215\316\231"},{0x1f86,"\341\274\216\316\231"},{0x1f87,"\341\274\217\316\231"},{0x1f88,"\341\274\210\316\231"},{0x1f89,"\341\274\211\316\231"},{0x1f8a,"\341\274\212\316\231"},{0x1f8b,"\341\274\213\316\231"},{0x1f8c,"\341\274\214\316\231"},{0x1f8d,"\341\274\215\316\231"},{0x1f8e,"\341\274\216\316\231"},{0x1f8f,"\341\274\217\316\231"},{0x1f90,"\341\274\250\316\231"},{0x1f91,"\341\274\251\316\231"},{0x1f92,"\341\274\252\316\231"},{0x1f93,"\341\274\253\316\231"},{0x1f94,"\341\274\254\316\231"},{0x1f95,"\341\274\255\316\231"},{0x1f96,"\341\274\256\316\231"},{0x1f97,"\341\274\257\316\231"},{0x1f98,"\341\274\250\316\231"},{0x1f99,"\341\274\251\316\231"},{0x1f9a,"\341\274\252\316\231"},{0x1f9b,"\341\274\253\316\231"},{0x1f9c,"\341\274\254\316\231"},{0x1f9d,"\341\274\255\316\231"},{0x1f9e,"\341\274\256\316\231"},{0x1f9f,"\341\274\257\316\231"},{0x1fa0,"\341\275\250\316\231"},{0x1fa1,"\341\275\251\316\231"},{0x1fa2,"\341\275\252\316\231"},{0x1fa3,"\341\275\253\316\231"},{0x1fa4,"\341\275\254\316\231"},{0x1fa5,"\341\275\255\316\231"},{0x1fa6,"\341\275\256\316\231"},{0x1fa7,"\341\275\257\316\231"},{0x1fa8,"\341\275\250\316\231"},{0x1fa9,"\341\275\251\316\231"},{0x1faa,"\341\275\252\316\231"},{0x1fab,"\341\275\253\316\231"},{0x1fac,"\341\275\254\316\231"},{0x1fad,"\341\275\255\316\231"},{0x1fae,"\341\275\256\316\231"},{0x1faf,"\341\275\257\316\231"},{0x1fb2,"\341\276\272\316\231"},{0x1fb3,"\316\221\316\231"},{0x1fb4,"\316\206\316\231"},{0x1fb6,"\316\221\315\202"},{0x1fb7,"\316\221\315\202\316\231"},{0x1fbc,"\316\221\316\231"},{0x1fc2,"\341\277\212\316\231"},{0x1fc3,"\316\227\316\231"},{0x1fc4,"\316\211\316\231"},{0x1fc6,"\316\227\315\202"},{0x1fc7,"\316\227\315\202\316\231"},{0x1fcc,"\316\227\316\231"},{0x1fd2,"\316\231\314\210\314\200"},{0x1fd3,"\316\231\314\210\314\201"},{0x1fd6,"\316\231\315\202"},{0x1fd7,"\316\231\314\210\315\202"},{0x1fe2,"\316\245\314\210\314\200"},{0x1fe3,"\316\245\314\210\314\201"},{0x1fe4,"\316\241\314\223"},{0x1fe6,"\316\245\315\202"},{0x1fe7,"\316\245\314\210\315\202"},{0x1ff2,"\341\277\272\316\231"},{0x1ff3,"\316\251\316\231"},{0x1ff4,"\316\217\316\231"},{0x1ff6,"\316\251\315\202"},{0x1ff7,"\316\251\315\202\316\231"},{0x1ffc,"\316\251\316\231"},{0xfb00,"\106\106"},{0xfb01,"\106\111"},{0xfb02,"\106\114"},{0xfb03,"\106\106\111"},{0xfb04,"\106\106\114"},{0xfb05,"\123\124"},{0xfb06,"\123\124"},{0xfb13,"\325\204\325\206"},{0xfb14,"\325\204\324\265"},{0xfb15,"\325\204\324\273"},{0xfb16,"\325\216\325\206"},{0xfb17,"\325\204\324\275"}};
static const CaseM CASE_LOM[] = {{0x130,"\151\314\207"}};
static uint32_t case_map(uint32_t c, int up) {
    if (c < 0x80) { if (up) return (c >= 'a' && c <= 'z') ? c - 32 : c; return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
    const CaseR *t = up ? CASE_UP : CASE_LO; int n = up ? (int)(sizeof CASE_UP / sizeof *CASE_UP) : (int)(sizeof CASE_LO / sizeof *CASE_LO);
    int a = 0, b = n - 1, k = -1;
    while (a <= b) { int m = (a + b) / 2; if (t[m].lo <= c) { k = m; a = m + 1; } else b = m - 1; }
    if (k >= 0 && c <= t[k].hi && (c - t[k].lo) % (uint32_t)t[k].st == 0) return (uint32_t)((int32_t)c + t[k].d);
    return c;
}
/* многосимвольный результат (ß → SS, İ → i̇ …) или NULL */
static const char *case_multi(uint32_t c, int up) {
    const CaseM *t = up ? CASE_UPM : CASE_LOM; int n = up ? (int)(sizeof CASE_UPM / sizeof *CASE_UPM) : (int)(sizeof CASE_LOM / sizeof *CASE_LOM);
    int a = 0, b = n - 1;
    while (a <= b) { int m = (a + b) / 2; if (t[m].c == c) return t[m].s; if (t[m].c < c) a = m + 1; else b = m - 1; }
    return NULL;
}
static int case_cased(uint32_t c) { return case_map(c, 1) != c || case_map(c, 0) != c || case_multi(c, 1) != NULL; }
/* ===== a5_regex ===== */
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
/* ===== a6_doc ===== */
/* ---- документация из кода: строки `///` прямо над функцией или `type` (пустая строка между ними сбрасывает документ) ---- */
typedef struct DocEnt { char *name, *head, *text; } DocEnt;
static DocEnt *g_docs = NULL; static int g_ndocs = 0, g_capdocs = 0;
static int doc_isid(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (unsigned char)c >= 0x80 || (c >= '0' && c <= '9'); }
/* заголовок: `name p1 p2 =` (>= 1 параметр) или `type Name ...`; возвращает длину имени (0 — не заголовок), head — до « =» */
static int doc_header(const char *l, int n, int *nstart, int *hend) {
    int i = 0; while (i < n && (l[i] == ' ' || l[i] == '\t')) i++;
    if (i >= n || !(doc_isid(l[i]) && !(l[i] >= '0' && l[i] <= '9'))) return 0;
    int s = i; while (i < n && doc_isid(l[i])) i++;
    if (i - s == 4 && !strncmp(l + s, "type", 4) && i < n && l[i] == ' ') {
        while (i < n && l[i] == ' ') i++;
        int s2 = i; while (i < n && doc_isid(l[i])) i++;
        if (i == s2) return 0;
        *nstart = s2; *hend = n; while (*hend > s2 && (l[*hend - 1] == ' ' || l[*hend - 1] == '\r')) (*hend)--;
        return i - s2;
    }
    static const char *const kw[] = {"is", "else", "return", "next", "stop", "from", "match", "and", "or", "not", "in", "await", "when", NULL};
    for (int k = 0; kw[k]; k++) if ((int)strlen(kw[k]) == i - s && !strncmp(l + s, kw[k], (size_t)(i - s))) return 0;
    int ne = i, params = 0;
    for (;;) {
        int j = i; while (j < n && l[j] == ' ') j++;
        if (j >= n) return 0;
        if (l[j] == '=' && (j + 1 >= n || l[j + 1] != '=')) { if (!params) return 0; *nstart = s; *hend = j; while (*hend > s && l[*hend - 1] == ' ') (*hend)--; return ne - s; }
        if (j == i) return 0;   /* параметры отделяются пробелом */
        int ok = 0;
        if (doc_isid(l[j])) { while (j < n && (doc_isid(l[j]) || l[j] == '.')) j++; ok = 1; }
        else if (l[j] == '[' || l[j] == '(') { int d = 0; for (; j < n; j++) { if (l[j] == '[' || l[j] == '(') d++; else if (l[j] == ']' || l[j] == ')') { if (--d == 0) { j++; ok = 1; break; } } } }
        if (!ok) return 0;
        params = 1; i = j;
    }
}
static void doc_add(const char *name, int nl, const char *head, int hl, const char *text, size_t tl) {
    for (int i = 0; i < g_ndocs; i++) if ((int)strlen(g_docs[i].name) == nl && !strncmp(g_docs[i].name, name, (size_t)nl)) { free(g_docs[i].head); free(g_docs[i].text); g_docs[i].head = strndup(head, (size_t)hl); g_docs[i].text = strndup(text, tl); return; }
    if (g_ndocs == g_capdocs) { g_capdocs = g_capdocs ? g_capdocs * 2 : 32; g_docs = (DocEnt *)realloc(g_docs, sizeof(DocEnt) * (size_t)g_capdocs); }
    g_docs[g_ndocs].name = strndup(name, (size_t)nl); g_docs[g_ndocs].head = strndup(head, (size_t)hl); g_docs[g_ndocs].text = strndup(text, tl); g_ndocs++;
}
/* только = собрать в таблицу и вернуть число найденных */
static int doc_scan(const char *src, int len, int reg, char **md) {
    char *buf = (char *)malloc((size_t)len + 1); size_t bn = 0; int found = 0;
    char *out = NULL; size_t on = 0, oc = 0;
    int pos = 0;
    while (pos < len) {
        int e = pos; while (e < len && src[e] != '\n') e++;
        const char *l = src + pos; int n = e - pos; int i = 0; while (i < n && (l[i] == ' ' || l[i] == '\t')) i++;
        if (i + 2 < n + 0 && l[i] == '/' && l[i + 1] == '/' && l[i + 2] == '/') {
            int k = i + 3; if (k < n && l[k] == ' ') k++;
            int m = n; if (m > k && l[m - 1] == '\r') m--;
            if (bn) buf[bn++] = '\n';
            memcpy(buf + bn, l + k, (size_t)(m - k)); bn += (size_t)(m - k);
        } else if (i + 3 == n + 0 && l[i] == '/' && l[i + 1] == '/' && l[i + 2] == '/') { if (bn) buf[bn++] = '\n'; }
        else {
            if (bn) {
                int ns = 0, he = 0; int nl = doc_header(l, n, &ns, &he);
                if (nl) {
                    found++;
                    if (reg) doc_add(l + ns, nl, l + i, he - i, buf, bn);
                    if (md) {
                        size_t need = on + bn + (size_t)(he - i) + 32;
                        if (need > oc) { oc = need * 2; out = (char *)realloc(out, oc); }
                        on += (size_t)snprintf(out + on, oc - on, "### `%.*s`\n\n", he - i, l + i);
                        memcpy(out + on, buf, bn); on += bn; out[on++] = '\n'; out[on++] = '\n'; out[on] = 0;
                    }
                }
            }
            bn = 0;
        }
        pos = e + 1;
    }
    free(buf);
    if (md) { if (!out) { out = (char *)malloc(1); out[0] = 0; } *md = out; }
    return found;
}
static const char *doc_find(const char *name) { for (int i = 0; i < g_ndocs; i++) if (!strcmp(g_docs[i].name, name)) return g_docs[i].text; return NULL; }
static void doc_free_all(void) { for (int i = 0; i < g_ndocs; i++) { free(g_docs[i].name); free(g_docs[i].head); free(g_docs[i].text); } free(g_docs); g_docs = NULL; g_ndocs = g_capdocs = 0; }
/* ===== b_lex ===== */

/* ---------------------------------------------------------------- ошибки с префиксом */
static void synerr(VM *vm, int line, const char *fmt, ...) {
    char tmp[400]; va_list ap; va_start(ap, fmt); vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    if (line > 0) fail(vm, line, "SyntaxError (line %d): %s", line, tmp);
    fail(vm, line, "SyntaxError: %s", tmp);
}
static void rt(VM *vm, int line, const char *fmt, ...) {
    char tmp[400]; va_list ap; va_start(ap, fmt); vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    if (line <= 0) line = vm->curline;
    vm->errcol = line == vm->rtline ? vm->rtcol : -1; vm->rtcol = -1;
    if (line > 0) fail(vm, line, "RuntimeError (line %d): %s", line, tmp);
    fail(vm, line, "RuntimeError: %s", tmp);
}

#define SETLN(vm, nd) ((vm)->curline = (nd)->line, (vm)->curcol = (nd)->col)
#define SETST(vm, nd) ((vm)->curline = (nd)->line, (vm)->curcol = -1)
#define rtc(vm, c, ln, ...) ((vm)->rtcol = (c), (vm)->rtline = (ln), rt((vm), (ln), __VA_ARGS__))
#define rtn(vm, nd, ...) rtc(vm, (nd)->col, (nd)->line, __VA_ARGS__)

/* ---------------------------------------------------------------- лексер */
typedef enum { TK_EOF, TK_NL, TK_INT, TK_FLT, TK_STR, TK_ISTR, TK_ID, TK_KW, TK_OP, TK_COP } TK;   /* TK_COP: пользовательский оператор (str = символ, i = 1 для составного `@=`) */

typedef struct Tok {
    TK t;
    int line, col, sp, gen, del, adj;
    char o[4];
    Str *str;
    int64_t i;
    double f;
} Tok;

typedef struct TokVec { Tok *v; int n, cap; } TokVec;

static void tv_reserve(VM *vm, TokVec *tv, int need) {
    if (need <= tv->cap) return;
    int nc = tv->cap ? tv->cap : 256;
    while (nc < need) nc *= 2;
    Tok *nv = (Tok *)amalloc(vm, sizeof(Tok) * (size_t)nc);
    if (tv->n) memcpy(nv, tv->v, sizeof(Tok) * (size_t)tv->n);
    tv->v = nv; tv->cap = nc;
}
static void tv_push(VM *vm, TokVec *tv, Tok t) { tv_reserve(vm, tv, tv->n + 1); tv->v[tv->n++] = t; }
/* заменить del токенов начиная с s на ins[0..nins) */
static void tv_splice(VM *vm, TokVec *tv, int s, int del, const Tok *ins, int nins) {
    int nn = tv->n - del + nins;
    Tok *nv = (Tok *)amalloc(vm, sizeof(Tok) * (size_t)(nn + 16));
    memcpy(nv, tv->v, sizeof(Tok) * (size_t)s);
    if (nins) memcpy(nv + s, ins, sizeof(Tok) * (size_t)nins);
    memcpy(nv + s + nins, tv->v + s + del, sizeof(Tok) * (size_t)(tv->n - s - del));
    tv->v = nv; tv->n = nn; tv->cap = nn + 16;
}

static const char *KEYWORDS[] = { "return", "match", "is", "else", "as", "and", "or", "not", "true", "false", "none", "when", "in", "await", "next", "stop", NULL };

static int op_is(const Tok *t, const char *o) { return t->t == TK_OP && strcmp(t->o, o) == 0; }
static int kw_is(const Tok *t, const char *k) { return t->t == TK_KW && strcmp(t->str->s, k) == 0; }
static int id_is(const Tok *t, const char *k) { return t->t == TK_ID && strcmp(t->str->s, k) == 0; }
static Tok mk_tok(TK t, const char *o, int line) {
    Tok r; memset(&r, 0, sizeof r); r.t = t; r.line = line; r.sp = 1;
    if (o) strncpy(r.o, o, 3);
    return r;
}
static Tok mk_id(VM *vm, const char *name, int line) {
    Tok r = mk_tok(TK_ID, NULL, line); r.str = intern(vm, name, (int)strlen(name)); return r;
}

static int is_idstart(unsigned char c) { return isalpha(c) || c == '_' || c >= 0x80; }
static int is_idchar(unsigned char c) { return isalnum(c) || c == '_' || c >= 0x80; }

#define COP_CH "+-*/%<>=&|^~!?@$.:"
static int cop_builtin(const char *s, int len) {
    static const char *B[] = { "+", "-", "*", "/", "%", "<", ">", "=", "&", "|", "^", ".", ":", "..", ":=", "::", "->", "==", "!=", "<=", ">=", "**", "??", "+=", "-=", "*=", "/=", "?.", "<<", ">>", "...", NULL };
    for (int k = 0; B[k]; k++) if ((int)strlen(B[k]) == len && !memcmp(B[k], s, (size_t)len)) return 1;
    return 0;
}
/* hex-цифры подряд для \x и \u в строках: cnt цифр (или до '}' при cnt == 0) */
static int lex_hex(const char *s, int n, int j, int cnt, uint32_t *out, int *used) {
    uint32_t v = 0; int k = 0;
    while (j + k < n && isxdigit((unsigned char)s[j + k]) && (cnt == 0 ? k < 7 : k < cnt)) {
        char h = s[j + k]; v = v * 16 + (uint32_t)(h <= '9' ? h - '0' : (h | 32) - 'a' + 10); k++;
    }
    if (cnt ? k != cnt : k == 0) return 0;
    *out = v; *used = k; return 1;
}
static void lex(VM *vm, const char *src, int n, TokVec *tv, int line0) {
    int i = 0, line = line0, ls = 0;
    while (i < n) {
        char c = src[i];
        if (c == '\n') {
            if (tv->n && tv->v[tv->n - 1].t != TK_NL) tv_push(vm, tv, mk_tok(TK_NL, NULL, line));
            line++; i++; ls = i; continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
        if (c == '/' && i + 1 < n && src[i + 1] == '/') { while (i < n && src[i] != '\n') i++; continue; }
        Tok t; memset(&t, 0, sizeof t);
        t.line = line; t.col = i - ls; t.sp = i > 0 && isspace((unsigned char)src[i - 1]);
        if (isdigit((unsigned char)c)) {
            int j = i;
            while (j < n && isdigit((unsigned char)src[j])) j++;
            int isf = 0;
            if (j + 1 < n && src[j] == '.' && isdigit((unsigned char)src[j + 1])) { isf = 1; j++; while (j < n && isdigit((unsigned char)src[j])) j++; }
            if (!isf && j < n && src[j] == '_') { /* дырка уровня: 1_, 2_1 */
                int e = j + 1; while (e < n && isdigit((unsigned char)src[e])) e++;
                if (!(e < n && is_idchar((unsigned char)src[e]))) { t.t = TK_ID; t.str = intern(vm, src + i, e - i); i = e; tv_push(vm, tv, t); continue; }
            }
            char buf[80]; int len = j - i;
            if (len > 70) synerr(vm, line, "number literal too long");
            memcpy(buf, src + i, (size_t)len); buf[len] = 0;
            if (j < n && src[j] == 'd' && !(j + 1 < n && is_idchar((unsigned char)src[j + 1]))) {   /* 0.1d, 5d: точное десятичное */
                t.t = TK_FLT; t.f = strtod(buf, NULL); t.gen = 1; t.str = mkstr(vm, buf, len);
                i = j + 1; tv_push(vm, tv, t); continue;
            }
            if (isf) { t.t = TK_FLT; t.f = strtod(buf, NULL); t.str = mkstr(vm, buf, len); }
            else {
                t.t = TK_INT;
                if (len > 19 || (len == 19 && strcmp(buf, "9223372036854775807") > 0)) { t.gen = 1; t.str = mkstr(vm, buf, len); } /* большое целое */
                else t.i = (int64_t)strtoull(buf, NULL, 10);
            }
            i = j; tv_push(vm, tv, t); continue;
        }
        if (is_idstart((unsigned char)c)) {
            int j = i;
            while (j < n && is_idchar((unsigned char)src[j])) j++;
            int len = j - i;
            t.t = TK_ID; t.str = intern(vm, src + i, len);
            for (int k = 0; KEYWORDS[k]; k++) if ((int)strlen(KEYWORDS[k]) == len && memcmp(KEYWORDS[k], src + i, (size_t)len) == 0) { t.t = TK_KW; break; }
            i = j; tv_push(vm, tv, t); continue;
        }
        if (c == '"' && i + 2 < n && src[i + 1] == '"' && src[i + 2] == '"') {
            int j = i + 3;
            while (j + 2 < n && !(src[j] == '"' && src[j + 1] == '"' && src[j + 2] == '"')) j++;
            if (j + 2 >= n) synerr(vm, line, "unterminated multiline string");
            int bs = i + 3; if (bs < j && src[bs] == '\n') bs++;
            t.t = TK_STR; t.str = mkstr(vm, src + bs, j - bs);
            for (int q = i; q < j + 3; q++) if (src[q] == '\n') { line++; ls = q + 1; }
            i = j + 3; tv_push(vm, tv, t); continue;
        }
        if (c == '`' || c == '"' || c == '\'') {
            SB sb; sb_init(vm, &sb);
            int j = i + 1;
            for (;;) {
                if (j >= n || src[j] == '\n') synerr(vm, line, c == '`' ? "unterminated string" : "unterminated string", c);
                char d = src[j];
                if (d == c) { j++; break; }
                if (d == '\\') {
                    char e = j + 1 < n ? src[j + 1] : 0;
                    if (e == 'n') sb_c(&sb, '\n');
                    else if (e == 't') sb_c(&sb, '\t');
                    else if (e == '\\') sb_c(&sb, '\\');
                    else if (e == 'r') sb_c(&sb, '\r');
                    else if (e == '0' && !(j + 2 < n && isdigit((unsigned char)src[j + 2]))) sb_c(&sb, '\0');
                    else if (e == 'x' || e == 'u') {
                        uint32_t cp = 0; int used = 0, ok, adv;
                        if (e == 'x') { ok = lex_hex(src, n, j + 2, 2, &cp, &used); adv = 2 + used; }
                        else if (j + 2 < n && src[j + 2] == '{') { ok = lex_hex(src, n, j + 3, 0, &cp, &used) && j + 3 + used < n && src[j + 3 + used] == '}'; adv = 4 + used; }
                        else {
                            ok = lex_hex(src, n, j + 2, 4, &cp, &used); adv = 2 + used;
                            if (ok && cp >= 0xD800 && cp < 0xDC00) {
                                uint32_t lo; int u2;
                                if (j + 7 < n && src[j + 6] == '\\' && src[j + 7] == 'u' && lex_hex(src, n, j + 8, 4, &lo, &u2) && lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); adv = 12; }
                                else ok = 0;
                            } else if (ok && cp >= 0xDC00 && cp < 0xE000) ok = 0;
                        }
                        if (!ok || cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000)) synerr(vm, line, e == 'x' ? "bad \\x escape: two hex digits are required" : "bad \\u escape: use \\uXXXX or \\u{X...}");
                        char b[4]; int k = u8_enc(cp, b);
                        if (c == '`' && (cp == '{' || cp == '}')) sb_c(&sb, '\\');
                        sb_add(&sb, b, k);
                        j += adv; continue;
                    }
                    else if (e == c || (c != '`' && (e == '"' || e == '\''))) sb_c(&sb, e);
                    else { sb_c(&sb, '\\'); if (e) sb_c(&sb, e); }
                    j += 2; continue;
                }
                sb_c(&sb, d); j++;
            }
            t.t = c == '`' ? TK_ISTR : TK_STR; t.str = sb_str(&sb);
            i = j; tv_push(vm, tv, t); continue;
        }
        if (c == ';') { if (tv->n && tv->v[tv->n - 1].t != TK_NL) tv_push(vm, tv, mk_tok(TK_NL, NULL, line)); i++; continue; }   /* `;` = конец оператора, как перевод строки */
        if (c == '~' && i + 1 < n && src[i + 1] == '=' && (i + 2 >= n || !strchr(COP_CH, src[i + 2]))) {   /* x ~= f: «положить f(x) в x» */
            t.t = TK_OP; t.o[0] = '~'; t.o[1] = '='; t.o[2] = 0; i += 2; tv_push(vm, tv, t); continue;
        }
        if (c && strchr(COP_CH, c)) {   /* пользовательский оператор: серия знаков, отделённая пробелами, не встроенная */
            int j = i; while (j < n && src[j] && strchr(COP_CH, src[j])) j++;
            int bo = i == 0 || isspace((unsigned char)src[i - 1]) || strchr("([{,", src[i - 1]), ao = j >= n || isspace((unsigned char)src[j]) || strchr(")]},", src[j]);
            if (bo && ao && j - i < 12 && !cop_builtin(src + i, j - i)) {
                int len = j - i, comp = 0;
                if (len >= 2 && src[j - 1] == '=' && !cop_builtin(src + i, len - 1)) { comp = 1; len--; }
                else if (len >= 2 && src[j - 1] == '=') comp = 0;
                t.t = TK_COP; t.str = intern(vm, src + i, len); t.i = comp; i = j; tv_push(vm, tv, t); continue;
            }
        }
        t.t = TK_OP;
        if (i + 2 < n && src[i] == '.' && src[i + 1] == '.' && src[i + 2] == '.') { memcpy(t.o, "...", 3); i += 3; tv_push(vm, tv, t); continue; }
        static const char *OPS2[] = { "..", ":=", "::", "->", "==", "!=", "<=", ">=", "**", "??", "+=", "-=", "*=", "/=", "?.", "<<", ">>", NULL };
        int done = 0;
        for (int k = 0; OPS2[k]; k++) if (i + 1 < n && src[i] == OPS2[k][0] && src[i + 1] == OPS2[k][1]) { memcpy(t.o, OPS2[k], 2); i += 2; done = 1; break; }
        if (!done) {
            if (c && strchr("+-*/%<>=()[]{},.:@&|^~!?$#", c)) { t.o[0] = c; i++; }
            else synerr(vm, line, "unexpected character \"%c\"", c);
        }
        if (t.o[0] == ':' && t.o[1] == 0 && i < n && src[i] == '(' && i >= 2 && !isspace((unsigned char)src[i - 2])) t.adj = 1; /* f:(…) без пробела */
        tv_push(vm, tv, t);
    }
    if (tv->n && tv->v[tv->n - 1].t != TK_NL) tv_push(vm, tv, mk_tok(TK_NL, NULL, line));
    tv_push(vm, tv, mk_tok(TK_EOF, NULL, line));
}

static int is_assign_op(const Tok *t) {
    if (t->t != TK_OP) return 0;
    return !strcmp(t->o, "=") || !strcmp(t->o, ":=") || !strcmp(t->o, "+=") || !strcmp(t->o, "-=") || !strcmp(t->o, "*=") || !strcmp(t->o, "/=") || !strcmp(t->o, "~=");
}
static int is_assign_tok(const Tok *t) { return is_assign_op(t) || (t->t == TK_COP && t->i); }
static int is_open(const Tok *t) { return t->t == TK_OP && t->o[1] == 0 && (t->o[0] == '(' || t->o[0] == '[' || t->o[0] == '{'); }
static int is_close(const Tok *t) { return t->t == TK_OP && t->o[1] == 0 && (t->o[0] == ')' || t->o[0] == ']' || t->o[0] == '}'); }
static int ends_expr(const Tok *t) {
    return t->t == TK_ID || t->t == TK_INT || t->t == TK_FLT || t->t == TK_STR || t->t == TK_ISTR ||
           (t->t == TK_KW && (kw_is(t, "true") || kw_is(t, "false") || kw_is(t, "none"))) || is_close(t);
}

/* фигурные скобки в Prism не нужны: обычная синтаксическая ошибка, а если похоже на объект — подсказка */
static void stray_brace(VM *vm, Tok *o, int n, int i) {
    Tok *t = &o[i];
    if (t->o[0] == '{') {
        int d = 0, k = i + 1, has_key = 0;
        for (; k < n; k++) {
            Tok *x = &o[k]; if (x->t != TK_OP) continue;
            char c = x->o[0];
            if (x->o[1] == 0 && (c == '(' || c == '[' || c == '{')) d++;
            else if (x->o[1] == 0 && (c == ')' || c == ']' || c == '}')) { if (d == 0) break; d--; }
            else if (d == 0 && c == ':' && x->o[1] == 0) has_key = 1;
        }
        int closed = k < n && o[k].t == TK_OP && o[k].o[0] == '}';
        int empty = closed;
        for (int m = i + 1; empty && m < k; m++) if (o[m].t != TK_NL) empty = 0;
        if (has_key) synerr(vm, t->line, "unexpected character \"{\"");
        if (empty) synerr(vm, t->line, "unexpected character \"{\"");
    }
    synerr(vm, t->line, "unexpected character \"%c\"", t->o[0]);
}

/* 1. скобки: [k: v] -> объект, [:] -> пустой объект, [a:, b:] -> шаблон; type P [x, y] и as [a, b] -> список полей */
static void bracket_pass(VM *vm, TokVec *tv) {
    int n = tv->n;
    Tok *o = tv->v;
    int *match = (int *)amalloc(vm, sizeof(int) * (size_t)(n + 1));
    int *st = (int *)amalloc(vm, sizeof(int) * (size_t)(n + 1)); int sp = 0;
    for (int i = 0; i < n; i++) match[i] = -1;
    for (int i = 0; i < n; i++) {
        if (o[i].t == TK_OP && (o[i].o[0] == '{' || o[i].o[0] == '}') && o[i].o[1] == 0) stray_brace(vm, o, n, i);
        if (is_open(&o[i])) st[sp++] = i;
        else if (is_close(&o[i])) {
            if (!sp) synerr(vm, o[i].line, "unmatched \"%s\"", o[i].o);
            int j = st[--sp]; match[j] = i; match[i] = j;
        }
    }
    if (sp) synerr(vm, o[st[sp - 1]].line, "unclosed \"%s\"", o[st[sp - 1]].o);
    for (int i = 0; i < n; i++) {
        Tok *t = &o[i];
        if (!(t->t == TK_OP && t->o[0] == '[' && t->o[1] == 0)) continue;
        Tok *p = i > 0 ? &o[i - 1] : NULL, *p2 = i > 1 ? &o[i - 2] : NULL;
        int j = match[i];
        if (p && p->t != TK_NL && ends_expr(p) && !t->sp && !(p->t == TK_ID && p2 && id_is(p2, "type"))) continue;
        int fields = (p && kw_is(p, "as")) || (p && p->t == TK_ID && p2 && id_is(p2, "type") && (i < 3 || o[i - 3].t == TK_NL));
        int obj = fields, empty = 0;
        if (!obj) {
            if (j == i + 2 && op_is(&o[i + 1], ":")) { obj = 1; empty = 1; }
            else {
                int d = 0;
                for (int k = i + 1; k < j; k++) {
                    Tok *x = &o[k]; if (x->t != TK_OP) continue;
                    if (is_open(x)) d++; else if (is_close(x)) d--;
                    else if (d == 0 && !strcmp(x->o, ":") && !x->adj) { obj = 1; break; }
                }
            }
        }
        if (!obj) continue;
        o[i].o[0] = '{'; o[i].gen = 1; o[j].o[0] = '}'; o[j].gen = 1;
        if (empty) o[i + 1].del = 1;
        else if (!fields) {
            int d = 0;
            for (int k = i + 1; k < j; k++) {
                Tok *x = &o[k]; if (x->t != TK_OP) continue;
                if (is_open(x)) d++; else if (is_close(x)) d--;
                else if (d == 0 && !strcmp(x->o, ":") && !x->adj) {
                    Tok *nx = &o[k + 1];
                    if ((k + 1 == j || op_is(nx, ",") || nx->t == TK_NL) && !is_close(&o[k - 1])) x->del = 1;
                }
            }
        }
    }
    int w = 0;
    for (int i = 0; i < n; i++) if (!o[i].del) o[w++] = o[i];
    tv->n = w;
}

static int hole_binop(const Tok *t);
/* f(<2), a.find(*2), a sel .upper(): аргумент начинается с оператора (или .имя) — слева подразумевается `_` */
static int hole_binop(const Tok *t) {
    static const char *B[] = { "<", "<=", ">", ">=", "==", "!=", "*", "/", "%", "**", "&", "|", "^", "<<", ">>", "??", NULL };
    if (t->t == TK_OP) { for (int i = 0; B[i]; i++) if (!strcmp(t->o, B[i])) return 1; return 0; }
    return t->t == TK_KW && (kw_is(t, "and") || kw_is(t, "or") || kw_is(t, "in"));
}
static void hole_pass(VM *vm, TokVec *tv) {
    int cnt = 0;
    for (int k = 1; k + 1 < tv->n; k++) {
        const Tok *pv = &tv->v[k - 1], *x = &tv->v[k];
        if (!(op_is(pv, "(") || op_is(pv, ","))) continue;
        if (hole_binop(x) || (op_is(x, ".") && tv->v[k + 1].t == TK_ID)) cnt++;
    }
    if (!cnt) return;
    Tok *nv = (Tok *)amalloc(vm, sizeof(Tok) * (size_t)(tv->n + cnt + 1)); int m = 0;
    for (int k = 0; k < tv->n; k++) {
        if (k >= 1 && k + 1 < tv->n && (op_is(&tv->v[k - 1], "(") || op_is(&tv->v[k - 1], ",")) &&
            (hole_binop(&tv->v[k]) || (op_is(&tv->v[k], ".") && tv->v[k + 1].t == TK_ID))) {
            Tok h = mk_id(vm, "_", tv->v[k].line); h.col = tv->v[k].col; nv[m++] = h;
        }
        nv[m++] = tv->v[k];
    }
    tv->v = nv; tv->n = m;
}
/* 3. отступы -> блоки */
typedef struct Ln { int s, e; } Ln;
static int line_is_header(const Tok *L, int n) {
    if (n < 2 || L[0].t != TK_ID || !op_is(&L[n - 1], "=")) return 0;
    int d = 0;
    for (int k = 1; k < n - 1; k++) {
        const Tok *x = &L[k];
        if (x->t != TK_OP) continue;
        if (is_open(x)) d++;
        else if (is_close(x)) d--;
        else if (d == 0 && (is_assign_op(x) || !strcmp(x->o, ".") || !strcmp(x->o, "::") || !strcmp(x->o, "->"))) return 0;
    }
    return 1;
}
static int line_foreach_tail(const Tok *L, int n) {
    int k = n - 1;
    while (k >= 0 && (L[k].t == TK_ID || op_is(&L[k], ","))) k--;
    return k >= 0 && op_is(&L[k], "::");
}
static void layout_pass(VM *vm, TokVec *in, TokVec *out) {
    Ln *lines = (Ln *)amalloc(vm, sizeof(Ln) * (size_t)(in->n + 1));
    int nl = 0, depth = 0, start = 0;
    for (int i = 0; i < in->n; i++) {
        Tok *t = &in->v[i];
        if (t->t == TK_EOF) break;
        if (t->t == TK_NL && depth == 0) { if (i > start) { lines[nl].s = start; lines[nl].e = i; nl++; } start = i + 1; continue; }
        if (is_open(t)) depth++; else if (is_close(t)) depth--;
    }
    if (in->n > 0) {
        int e = in->n; while (e > start && (in->v[e - 1].t == TK_EOF || in->v[e - 1].t == TK_NL)) e--;
        if (e > start) { lines[nl].s = start; lines[nl].e = e; nl++; }
    }
    int *stack = (int *)amalloc(vm, sizeof(int) * (size_t)(nl + 2)); int sp = 0;
    int *clo = (int *)amalloc(vm, sizeof(int) * (size_t)(nl + 2));   /* 1: после закрывающей } нужна ) от test-блока */
    int lastline = 1;
    for (int li = 0; li < nl; li++) {
        int n0 = lines[li].e - lines[li].s;
        Tok *L = (Tok *)amalloc(vm, sizeof(Tok) * (size_t)(n0 + 4));
        memcpy(L, in->v + lines[li].s, sizeof(Tok) * (size_t)n0);
        int n = n0;
        int indent = L[0].col, ln = L[0].line;
        while (sp > 0 && indent < stack[sp - 1]) {
            sp--; Tok b = mk_tok(TK_OP, "}", ln); b.gen = 1; tv_push(vm, out, b); if (clo[sp]) { Tok c = mk_tok(TK_OP, ")", ln); c.gen = 1; tv_push(vm, out, c); } tv_push(vm, out, mk_tok(TK_NL, NULL, ln));
        }
        /* test "имя": тело  →  __test("имя", () -> тело): блок проверок, выполняется только под --test */
        int tclose = 0;
        if (n >= 3 && id_is(&L[0], "test") && L[1].t == TK_STR && op_is(&L[2], ":") && (n > 3 || (li + 1 < nl && in->v[lines[li + 1].s].col > indent))) {
            Tok *M = (Tok *)amalloc(vm, sizeof(Tok) * (size_t)(n + 8)); int m = 0;
            M[m++] = mk_id(vm, "__test", ln); M[m++] = mk_tok(TK_OP, "(", ln); M[m++] = L[1]; M[m++] = mk_tok(TK_OP, ",", ln);
            M[m++] = mk_tok(TK_OP, "(", ln); M[m++] = mk_tok(TK_OP, ")", ln); M[m++] = mk_tok(TK_OP, "->", ln);
            for (int k = 3; k < n; k++) M[m++] = L[k];
            if (n > 3) M[m++] = mk_tok(TK_OP, ")", ln); else tclose = 1;
            L = M; n = m;
        }
        /* xs::[par] a[,b] -> тело (в одну строку) */
        for (int k = 0; k < n; k++) {
            if (!op_is(&L[k], "::")) continue;
            int e = k + 1;
            while (e < n && (L[e].t == TK_ID || op_is(&L[e], ","))) e++;
            if (e > k + 1 && e < n && op_is(&L[e], "->") && (e - k > 2 || id_is(&L[k + 1], "par") || (L[e - 1].t == TK_ID && e - 1 > k + 1))) {
                Tok b = mk_tok(TK_OP, "{", ln); b.gen = 1; L[e] = b;
                Tok c = mk_tok(TK_OP, "}", ln); c.gen = 1; L[n++] = c;
                break;
            }
        }
        const Tok *last = &L[n - 1];
        int open = 0, drop = 0;
        if (li + 1 < nl) {
            const Tok *N = &in->v[lines[li + 1].s];
            if (N->col > indent) {
                if (op_is(last, "->") || kw_is(last, "match") || line_foreach_tail(L, n)) open = 1;
                else if (line_is_header(L, n)) { open = 1; drop = 1; }
            }
        }
        for (int k = 0; k < n - drop; k++) tv_push(vm, out, L[k]);
        if (open) {
            Tok b = mk_tok(TK_OP, "{", L[n - 1].line); b.gen = 1; tv_push(vm, out, b);
            clo[sp] = tclose; stack[sp++] = in->v[lines[li + 1].s].col;
        }
        tv_push(vm, out, mk_tok(TK_NL, NULL, L[n - 1].line));
        lastline = L[n - 1].line;
    }
    while (sp > 0) {
        sp--; Tok b = mk_tok(TK_OP, "}", lastline); b.gen = 1; tv_push(vm, out, b); if (clo[sp]) { Tok c = mk_tok(TK_OP, ")", lastline); c.gen = 1; tv_push(vm, out, c); } tv_push(vm, out, mk_tok(TK_NL, NULL, lastline));
    }
    tv_push(vm, out, mk_tok(TK_EOF, NULL, lastline));
}

/* 4. многострочная лямбда внутри скобок: f(x ->⏎    тело⏎) — тело идёт до сдвига влево или до закрывающей скобки */
static void lambda_block_pass(VM *vm, TokVec *tv) {
    int depth = 0;
    for (int i = 0; i < tv->n; i++) {
        Tok *t = &tv->v[i];
        if (is_open(t)) depth++; else if (is_close(t)) depth--;
        if (!(depth > 0 && i + 1 < tv->n && tv->v[i + 1].t == TK_NL)) continue;
        if (!op_is(t, "->") && !kw_is(t, "match")) {   /* имя(параметры) =⏎ — именованная функция в выражении */
            if (!((op_is(t, "=") || op_is(t, ":")) && i >= 3 && op_is(&tv->v[i - 1], ")"))) continue;
            int dd = 0, k0 = i - 1;
            for (; k0 >= 0; k0--) { if (is_close(&tv->v[k0])) dd++; else if (is_open(&tv->v[k0])) { dd--; if (dd == 0) break; } }
            if (k0 < 1 || tv->v[k0 - 1].t != TK_ID) continue;
        }
        int b = i + 1; while (b < tv->n && tv->v[b].t == TK_NL) b++;
        if (b >= tv->n || tv->v[b].t == TK_EOF) continue;
        int bodyCol = tv->v[b].col, d = 0, e = -1;
        for (int k = b; k < tv->n; k++) {
            Tok *x = &tv->v[k];
            if (x->t == TK_EOF) { e = k; break; }
            if (is_open(x)) { d++; continue; }
            if (is_close(x)) { if (d == 0) { e = k; break; } d--; continue; }
            if (d == 0 && x->t == TK_NL) {
                int m = k + 1; while (m < tv->n && tv->v[m].t == TK_NL) m++;
                if (m >= tv->n || tv->v[m].t == TK_EOF || tv->v[m].col < bodyCol || is_close(&tv->v[m])) { e = k; break; }
            }
        }
        if (e < 0) continue;
        int line = t->line;
        int be = e; while (be > b && tv->v[be - 1].t == TK_NL) be--;
        TokVec body = { 0 }, inner = { 0 };
        for (int k = b; k < be; k++) tv_push(vm, &body, tv->v[k]);
        lambda_block_pass(vm, &body);
        layout_pass(vm, &body, &inner);
        int in_n = inner.n; if (in_n > 0 && inner.v[in_n - 1].t == TK_EOF) in_n--;
        Tok *ins = (Tok *)amalloc(vm, sizeof(Tok) * (size_t)(in_n + 2));
        int ni = 0;
        Tok ob = mk_tok(TK_OP, "{", line); ob.gen = 1; ins[ni++] = ob;
        for (int k = 0; k < in_n; k++) ins[ni++] = inner.v[k];
        Tok cb = mk_tok(TK_OP, "}", line); cb.gen = 1; ins[ni++] = cb;
        tv_splice(vm, tv, i + 1, e - (i + 1), ins, ni);
    }
}


/* Соседние строки, в каждой из которых только строковый литерал, на одном отступе склеиваются в одну строку через \n.
   Работает только на уровне операторов (не внутри скобок), чтобы пропущенная запятая не давала молча неверный текст. */
static void strjoin_pass(VM *vm, TokVec *tv) {
    int depth = 0, changed = 0;
    TokVec out = { 0 };
    depth = 0;
    int i = 0;
    while (i < tv->n) {
        Tok *t = &tv->v[i];
        if (is_open(t)) depth++; else if (is_close(t)) depth--;
        int sline = depth == 0 && (t->t == TK_STR || t->t == TK_ISTR) && (i == 0 || tv->v[i - 1].t == TK_NL) && i + 1 < tv->n && tv->v[i + 1].t == TK_NL;
        if (!sline) { tv_push(vm, &out, *t); i++; continue; }
        int j = i, last = t->line, cnt = 1, anyi = t->t == TK_ISTR;
        while (j + 3 < tv->n + 1 && j + 2 < tv->n) {
            Tok *a = &tv->v[j + 2];
            if ((a->t == TK_STR || a->t == TK_ISTR) && a->col == t->col && a->line == last + 1 && j + 3 < tv->n && tv->v[j + 3].t == TK_NL) { last = a->line; j += 2; cnt++; if (a->t == TK_ISTR) anyi = 1; } else break;
        }
        if (cnt == 1) { tv_push(vm, &out, *t); i++; continue; }
        SB sb; sb_init(vm, &sb);
        for (int k = 0, q = i; k < cnt; k++, q += 2) {
            Tok *a = &tv->v[q];
            if (k) sb_c(&sb, '\n');
            if (anyi && a->t == TK_STR) { for (int z = 0; z < a->str->len; z++) { char ch = a->str->s[z]; if (ch == '{' || ch == '}') sb_c(&sb, '\\'); sb_c(&sb, ch); } }
            else sb_add(&sb, a->str->s, a->str->len);
        }
        Tok m = *t; m.t = anyi ? TK_ISTR : TK_STR; m.str = sb_str(&sb);
        tv_push(vm, &out, m); changed = 1;
        i = j + 1;   /* дальше идёт NL последней строки */
    }
    if (changed) *tv = out;
}

/* исходный текст -> поток токенов ядра */
static void lex_src(VM *vm, const char *src, int n, TokVec *out, int with_layout) {
    TokVec raw = { 0 };
    lex(vm, src, n, &raw, 1);
    strjoin_pass(vm, &raw);
    bracket_pass(vm, &raw);
    
    
    hole_pass(vm, &raw);
    if (with_layout) { lambda_block_pass(vm, &raw); layout_pass(vm, &raw, out); }
    else *out = raw;
}
/* ===== c_parse ===== */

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
/* ===== d_interp ===== */

/* ---------------------------------------------------------------- окружения */
static Env *env_new(VM *vm, Env *parent, int par) {
    Env *e;
    /* окружение из списка свободных годится, только если лежит в области текущей итерации: иначе рост его таблицы переменных (env_def) пометит итерацию как «утёкшую» */
    if (vm->freeenv && (!vm->nmk || vm->freeenv->iter >= vm->iter)) { e = vm->freeenv; vm->freeenv = e->parent; }
    else e = (Env *)amalloc(vm, sizeof(Env));
    e->parent = parent; e->par = par; e->vars = e->inl; e->cap = 6; e->n = 0; e->captured = 0; e->owner = vm->own; e->iter = vm->iter; e->gen = ++vm->egen; e->bm = NULL;
    return e;
}
static void env_release(VM *vm, Env *e) {
    if (e->captured) return;
    e->parent = vm->freeenv; vm->freeenv = e;
}
static void env_capture(Env *e) { for (; e && !__atomic_load_n(&e->captured, __ATOMIC_RELAXED); e = e->parent) __atomic_store_n(&e->captured, 1, __ATOMIC_RELAXED); }

static Var *env_own(Env *e, Str *name) {
    for (int i = e->n - 1; i >= 0; i--) if (e->vars[i].name == name) return &e->vars[i];
    return NULL;
}
static Var *env_find_o(Env *e, Str *name, int *crossed, int own) {
    int cr = 0;
    for (; e; e = e->parent) {
        if (!e->bm || (e->bm[ENV_BMH(name) >> 3] & (1u << (ENV_BMH(name) & 7))))
            for (int i = e->n - 1; i >= 0; i--) if (e->vars[i].name == name) { if (crossed) *crossed = (cr || e->owner != own) | (e->iter << 1); return &e->vars[i]; }
        if (e->par) cr = 1;
    }
    return NULL;
}
__attribute__((noinline)) static Var *env_find_slow(Env *e0, Node *n, int *crossed, int own) {
    Env *e = e0;
    Str *name = n->name; int cv = __atomic_load_n(&n->cidx, __ATOMIC_RELAXED), h = 0, cr = 0;
    int hops = (cv >> 16) - 1, cix = cv & 0xFFFF;
    for (; e; e = e->parent, h++) {
        int i = -1;
        if (h == hops && cix < e->n && e->vars[cix].name == name) i = cix;
        else if (!e->bm || (e->bm[ENV_BMH(name) >> 3] & (1u << (ENV_BMH(name) & 7)))) for (int k = e->n - 1; k >= 0; k--) if (e->vars[k].name == name) { i = k; break; }
        if (i >= 0) {
            if (h != hops && h < 32000 && i < 65535) __atomic_store_n(&n->cidx, ((h + 1) << 16) | i, __ATOMIC_RELAXED);
            if (crossed) *crossed = (cr || e->owner != own) | (e->iter << 1);
            if (!g_par_active) n->hep = name->ep;   /* полный обход подтвердил: ближе имени нет — до следующего определения этого имени */
            if (!g_par_active && (n->chit || n->cfail < 8)) {   /* кэш, который ни разу не сработал (вызовы с новым окружением каждый раз), перестаём обновлять */
                if (n->chit) n->chit = 0; else n->cfail++;
                n->cv = &e->vars[i]; n->cte = e; n->ccr = cr; n->cep = name->ep; n->cgen = e0->gen;
            }
            return &e->vars[i];
        }
        if (e->par) cr = 1;
    }
    return NULL;
}
__attribute__((noinline)) static Var *env_find_h2(Env *e, Node *n, int *crossed, int own, int cix) {
    if (e->n > 4 || !e->parent) return NULL;
    int k = 0; for (; k < e->n; k++) if (e->vars[k].name == n->name) return NULL;
    Env *pe = e->parent;
    if (cix < pe->n && pe->vars[cix].name == n->name) { if (crossed) *crossed = (e->par || pe->owner != own) | (pe->iter << 1); return &pe->vars[cix]; }
    return NULL;
}
/* Быстрый путь: окружение то же самое (gen) и с тех пор нигде не определялась новая переменная с этим именем (ep) —
   результат прошлого поиска остаётся верным. */
static inline Var *env_find_cxo(Env *e, Node *n, int *crossed, int own) {
    if (e->gen == n->cgen && n->name->ep == n->cep && !g_par_active) {
#ifdef PRISM_LOOKUP_CHECK
        { int d1; Var *chk = env_find_slow(e, n, &d1, own); if (chk != n->cv) { fprintf(stderr, "lookup cache mismatch: %s\n", n->name->s); abort(); } }
#endif
        n->chit = 1;
        if (crossed) { Env *te = n->cte; *crossed = (n->ccr || te->owner != own) | (te->iter << 1); }
        return n->cv;
    }
    { int cv = __atomic_load_n(&n->cidx, __ATOMIC_RELAXED), cix = cv & 0xFFFF;   /* имя в самом окружении: типичный случай параметров */
      if ((cv >> 16) == 1 && cix < e->n && e->vars[cix].name == n->name) { if (crossed) *crossed = (e->owner != own) | (e->iter << 1); return &e->vars[cix]; }
      if ((cv >> 16) == 2 && n->cfail >= 8) { Var *r = env_find_h2(e, n, crossed, own, cix); if (r) return r; }
      /* переменная внешней области, а окружения каждый раз новые (тело цикла): прыгаем сразу на сохранённую глубину.
         Верно, пока имя нигде не определялось заново (эпоха не менялась): промежуточные окружения — те же лексические области. */
      if ((cv >> 16) >= 2 && n->name->ep == n->hep && !g_par_active) {
          Env *t = e; int cr = 0, hops = (cv >> 16) - 1;
          for (int h = 0; h < hops && t; h++) { cr |= t->par; t = t->parent; }
          if (t && cix < t->n && t->vars[cix].name == n->name) {
#ifdef PRISM_LOOKUP_CHECK
              { int d1; Var *chk = env_find_slow(e, n, &d1, own); if (chk != &t->vars[cix]) { fprintf(stderr, "hop-jump mismatch: %s\n", n->name->s); abort(); } }
#endif
              if (crossed) *crossed = (cr || t->owner != own) | (t->iter << 1); return &t->vars[cix]; }
      } }
    return env_find_slow(e, n, crossed, own);
}
#define env_find_cx(e, n, c) env_find_cxo((e), (n), (c), vm->own)
#define env_find(e, nm, c) env_find_o((e), (nm), (c), vm->own)
#define env_find_c(e, n) env_find_cxo((e), (n), NULL, 0)
static Var *env_def(VM *vm, Env *e, Str *name, Value v, int mut) {
    Var *x = env_own(e, name);
    if (!x) {
        if (e->n == e->cap) {
            if (vm->nmk) esc_container(vm, e);
            int nc = e->cap * 2;
            for (int i = 0; i < e->n; i++) e->vars[i].name->ep++;   /* переменные переедут: кэшированные указатели недействительны */
            Var *nv = (Var *)amalloc(vm, sizeof(Var) * (size_t)nc);
            memcpy(nv, e->vars, sizeof(Var) * (size_t)e->n);
            e->vars = nv; e->cap = nc;
        }
        x = &e->vars[e->n++];
        name->ep++;
        if (e->bm) { unsigned h = ENV_BMH(name); e->bm[h >> 3] |= (unsigned char)(1u << (h & 7)); }
    }
    memset(x, 0, sizeof *x);
    x->name = name; x->v = v; x->mut = mut; if (mut) MARK_MUT(name);
    return x;
}

/* ---------------------------------------------------------------- прототипы */
static inline Value ev(VM *vm, Node *n, Env *env);
static Value ev_call(VM *vm, Node *n, Env *env);
/* дробный литерал: double, а при precision(n) или суффиксе d — десятичное число (разбирается один раз и хранится вне арены) */
static Value ev_flt(VM *vm, Node *n, Env *env) {
    (void)env;
    if (n->name && (n->flag || vm->prec > 0)) {
        if (n->dv.t == T_DEC) return n->dv;
        Value d = dec_parse_str(vm, n->name->s, n->name->len);
        if (d.t == T_DEC) { d = dec_persist(d); n->dv = d; return d; }
    }
    return n->v;
}
static inline Value evq(VM *vm, Node *n, Env *env);
static Value call_fn(VM *vm, Value f, Value *args, int nargs, int par, int line, int *muts);
static Value bytes_make(VM *vm, const void *data, size_t len);
static Value bytes_concat(VM *vm, Value x, Value y);
static Value bytes_to_arr(VM *vm, Value b);
static int g_hook = 0;   /* 0 — нет, 1 — трассировка, 2 — профайлер */
static int memo_ok(VM *vm, Clause *c, Fn *fn);
static Value memo_call(VM *vm, Clause *c, Fn *fn, Value *av, int np);

static void vm_try_compile(VM *vm, Clause *c, Env *cenv);
static int jit_try_fn(VM *vm, Clause *c, Fn *f, const Value *args, int nargs, Value *out);
static Value ev_assign_v(VM *vm, Node *n, Env *env, Value val);
static Value vm_exec(VM *vm, struct VCode *code, Env *cenv, Value *args, int nargs, unsigned fz);
static void err_not_callable(VM *vm, Node *callee, int line, Value f);
static int par_run(VM *vm, Value f, Arr *items, int64_t base, int op, int line);
static int par_default_threads(void);
static double now_us(void);
static Value exec_block(VM *vm, Node **st, int n, Env *env);
static Value do_return(VM *vm, Node *s, Env *env);
static int is_method_name(const char *m);
/* «Did you mean»: как в Python — ближайшее по расстоянию Левенштейна имя, если оно достаточно близко */
static int lev_dist(const char *a, const char *b) {
    int la = (int)strlen(a), lb = (int)strlen(b);
    if (la > 60 || lb > 60) return 99;
    int row[64], prev, tmp;
    for (int j = 0; j <= lb; j++) row[j] = j;
    for (int i = 1; i <= la; i++) {
        prev = row[0]; row[0] = i;
        for (int j = 1; j <= lb; j++) {
            tmp = row[j];
            int c = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int m = prev + c; if (row[j] + 1 < m) m = row[j] + 1; if (row[j - 1] + 1 < m) m = row[j - 1] + 1;
            row[j] = m; prev = tmp;
        }
    }
    return row[lb];
}
typedef struct { const char *best; int bd; } Sugg;
static void sugg_add(Sugg *s, const char *name, const char *cand) {
    if (!cand[0] || cand[0] == '_' || cand[0] == '$' || !strcmp(name, cand)) return;
    int la = (int)strlen(name), lc = (int)strlen(cand);
    if (la < 3) return;   /* для коротких имён подсказки только мешают */
    int d = lev_dist(name, cand);
    { int same = la == lc; for (int i = 0; same && i < la; i++) if (tolower((unsigned char)name[i]) != tolower((unsigned char)cand[i])) same = 0; if (same) d = 0; }
    if (d > (la + lc + 3) / 6) return;
    if (!s->best || d < s->bd) { s->best = cand; s->bd = d; }
}
static const char *suggest_env(Env *env, const char *name, int fnOnly) {
    Sugg s = { NULL, 99 };
    for (Env *e = env; e; e = e->parent)
        for (int i = 0; i < e->n; i++) {
            if (fnOnly && e->vars[i].v.t != T_FN && e->vars[i].v.t != T_NAT) continue;
            sugg_add(&s, name, e->vars[i].name->s);
        }
    return s.best;
}
static const char *suggest_list(const char *name, const char *const *list) {
    Sugg s = { NULL, 99 };
    for (int i = 0; list[i]; i++) sugg_add(&s, name, list[i]);
    return s.best;
}

static void drain_val(VM *vm, Value v, int line);
static Value call_method(VM *vm, Value recv, Str *name, Value *args, int nargs, Node *callee, Env *env, int line, int *found);
static Value call_method_vis(VM *vm, Value recv, Str *name, Value *args, int nargs, Node *callee, Env *env, int line, int *found);
static Value get_member(VM *vm, Value o, Str *name, Node *n, Env *env);
static Str *S(VM *vm, const char *s) { return intern(vm, s, (int)strlen(s)); }

static const char *type_of(Value v) {
    if (v.t == T_OBJ && v.u.o->type) return v.u.o->type->name->s;
    return type_name(v);
}
static int is_callable(Value v) { return v.t == T_FN || v.t == T_NAT || v.t == T_TYPE; }
#define VM_OK(c, par) (!(c)->vmw || (!(par) && !vm->own && vm->wid == 0))   /* код с записью во внешние переменные не работает внутри ::par */
static int is_container(Value v) { return v.t == T_ARR || v.t == T_OBJ; }

static Str *key_str(VM *vm, Value v) { return to_str(vm, v, 1); }

/* ---------------------------------------------------------------- арифметика */
static Value want_num(VM *vm, Value v, const char *op, int line) {
    if (v.t == T_BOOL) return V_int(v.u.b);
    if (!is_num(v)) {
        if (v.t == T_ERR) rt(vm, line, "operator %s requires a number, got %s (%s)", op, type_of(v), v.u.s->s);
        rt(vm, line, "operator %s requires a number, got %s", op, type_of(v));
    }
    return v;
}
static Value nat_div(VM *vm, Value *a, int n);
static Value arith(VM *vm, int op, Value a, Value b, int line) {
    static const char *NM[] = { "+", "-", "*", "/", "%", "**" };
    a = want_num(vm, a, NM[op], line); b = want_num(vm, b, NM[op], line);
    if (a.t == T_DEC || b.t == T_DEC) return dec_arith(vm, op, a, b, line);
    static const int BOP[] = { 0, 1, 2, -1, 3, 4 };
    if ((a.t == T_BIG || b.t == T_BIG) && a.t != T_FLT && b.t != T_FLT) return big_arith(vm, BOP[op], a, b, line);
    if (a.t == T_INT && b.t == T_INT) {
        int64_t x = a.u.i, y = b.u.i, r;
        switch (op) {
            case OP_ADD: if (__builtin_add_overflow(x, y, &r)) return big_arith(vm, 0, a, b, line); return V_int(r);
            case OP_SUB: if (__builtin_sub_overflow(x, y, &r)) return big_arith(vm, 1, a, b, line); return V_int(r);
            case OP_MUL: if (__builtin_mul_overflow(x, y, &r)) return big_arith(vm, 2, a, b, line); return V_int(r);
            case OP_MOD: if (y == 0) return V_err(vm, "division by zero"); if (y == -1) return V_int(0); r = x % y; if (r != 0 && ((r < 0) != (y < 0))) r += y; return V_int(r);
            case OP_POW:
                if (y >= 0) {
                    int64_t res = 1, base = x; int64_t e = y;
                    while (e > 0) {
                        if (e & 1) { if (__builtin_mul_overflow(res, base, &res)) return big_arith(vm, 4, a, b, line); }
                        e >>= 1;
                        if (e && __builtin_mul_overflow(base, base, &base)) return big_arith(vm, 4, a, b, line);
                    }
                    return V_int(res);
                }
                if (vm->prec > 0) return dec_arith(vm, OP_POW, a, b, line);
                return V_flt(pow((double)x, (double)y));
        }
    }
    double x = as_f(a), y = as_f(b);
    switch (op) {
        case OP_ADD: return V_flt(x + y);
        case OP_SUB: return V_flt(x - y);
        case OP_MUL: return V_flt(x * y);
        case OP_MOD: if (y == 0) return V_err(vm, "division by zero"); { double r = fmod(x, y); if (r != 0 && ((r < 0) != (y < 0))) r += y; return V_flt(r); }
        case OP_POW: return V_flt(pow(x, y));
    }
    return V_none();
}
static Value add_values(VM *vm, Value a, Value b, int line) {
    if (a.t == T_BYTES && b.t == T_BYTES) return bytes_concat(vm, a, b);
    if (a.t == T_INT && b.t == T_INT) { int64_t r; if (!__builtin_add_overflow(a.u.i, b.u.i, &r)) return V_int(r); }
    if (a.t == T_STR || b.t == T_STR) {
        Str *x = to_str(vm, a, 1), *y = to_str(vm, b, 1);
        int n = x->len + y->len;
        if (x->len >= 64) {   /* длинная строка: дозапись на месте в запас буфера, как у append в Go (старые значения не меняются: у каждого своя длина) */
            for (int k = 0; k < 4; k++) {
                if (vm->sbuf[k].end != x->s + x->len) continue;
                if ((size_t)(vm->sbuf[k].lim - vm->sbuf[k].end) > (size_t)y->len) {
                    char *e = vm->sbuf[k].end; memcpy(e, y->s, (size_t)y->len); e += y->len; *e = 0; vm->sbuf[k].end = e;
                    Str *r = (Str *)amalloc(vm, sizeof(Str)); r->len = n; r->s = x->s;
                    return V_str(r);
                }
                break;
            }
            size_t cap = (size_t)n * 2 + 16;
            char *buf = (char *)amalloc_nz(vm, cap);
            memcpy(buf, x->s, (size_t)x->len); memcpy(buf + x->len, y->s, (size_t)y->len); buf[n] = 0;
            int k = vm->sbi++ & 3; vm->sbuf[k].end = buf + n; vm->sbuf[k].lim = buf + cap - 1;
            Str *r = (Str *)amalloc(vm, sizeof(Str)); r->len = n; r->s = buf;
            return V_str(r);
        }
        Str *r = (Str *)amalloc_nz(vm, sizeof(Str) + (size_t)n + 1);
        r->len = n; r->ep = 0; r->asc = 0; r->s = (char *)(r + 1); memcpy(r->s, x->s, (size_t)x->len); memcpy(r->s + x->len, y->s, (size_t)y->len); r->s[n] = 0;
        return V_str(r);
    }
    if ((is_num(a) || a.t == T_BOOL) && (is_num(b) || b.t == T_BOOL)) return arith(vm, OP_ADD, a, b, line);
    if (a.t == T_ARR) {
        Arr *r = arr_new(vm, a.u.a->n + 1);
        for (int i = 0; i < a.u.a->n; i++) arr_push(vm, r, arr_at(a.u.a, i));
        arr_push(vm, r, b); return V_arr(r);
    }
    rt(vm, line, "cannot add %s and %s", type_of(a), type_of(b));
    return V_none();
}
static Value mul_values(VM *vm, Value a, Value b, int line) {
    if (is_num(a) && is_num(b)) return arith(vm, OP_MUL, a, b, line);
    Value s = V_none(); int64_t k = 0; int ok = 0;
    if (a.t == T_STR || a.t == T_ARR) coerce_int(&b); else if (b.t == T_STR || b.t == T_ARR) coerce_int(&a);
    if ((a.t == T_STR || a.t == T_ARR) && b.t == T_INT) { s = a; k = b.u.i; ok = 1; }
    else if ((b.t == T_STR || b.t == T_ARR) && a.t == T_INT) { s = b; k = a.u.i; ok = 1; }
    if (!ok) rt(vm, line, "cannot multiply %s and %s", type_of(a), type_of(b));
    if (k < 0) rt(vm, line, "repeat count must be int >= 0");
    if (s.t == T_STR) {
        if ((double)s.u.s->len * (double)k > (double)vm->limit) rt(vm, line, "string too large");
        SB sb; sb_init(vm, &sb);
        for (int64_t i = 0; i < k; i++) sb_add(&sb, s.u.s->s, s.u.s->len);
        return V_str(sb_str(&sb));
    }
    if ((double)s.u.a->n * (double)k > 1e8) rt(vm, line, "array too large");
    int hk = AK_GEN;   /* повтор массива из однотипных чисел/логических значений — компактный массив */
    if (s.u.a->n > 0 && vm->wid == 0) { hk = ak_of(arr_at(s.u.a, 0)); for (int j = 1; j < s.u.a->n && hk; j++) if (ak_of(arr_at(s.u.a, j)) != hk) hk = AK_GEN; }
    Arr *r = hk ? arr_new_k(vm, (int)(s.u.a->n * k), hk) : arr_new(vm, (int)(s.u.a->n * k));
    if (hk) {   /* компактный массив: образец копируется удвоением, без поэлементного arr_push */
        int sn = s.u.a->n; int64_t tot = (int64_t)sn * k; r->n = 0;
        for (int j = 0; j < sn && tot > 0; j++) ak_store(r, r->n++, arr_at(s.u.a, j));
        size_t es = ak_size(hk);
        while (r->n < tot) { int64_t c = r->n < tot - r->n ? r->n : tot - r->n; memcpy((char *)r->raw + es * (size_t)r->n, r->raw, es * (size_t)c); r->n += (int)c; }
        return V_arr(r);
    }
    for (int64_t i = 0; i < k; i++) for (int j = 0; j < s.u.a->n; j++) arr_push(vm, r, deep_copy(vm, arr_at(s.u.a, j)));
    return V_arr(r);
}
/* порядок: числа, строки, массивы (по элементам; короткий префикс меньше). -1/0/1, 2 — несравнимо */
static int order_vals(VM *vm, Value a, Value b) {
    if (a.t == T_ARR && b.t == T_ARR) {
        int m = a.u.a->n < b.u.a->n ? a.u.a->n : b.u.a->n;
        for (int i = 0; i < m; i++) { int r = order_vals(vm, arr_at(a.u.a, i), arr_at(b.u.a, i)); if (r != 0) return r; }
        return a.u.a->n < b.u.a->n ? -1 : a.u.a->n > b.u.a->n ? 1 : 0;
    }
    if (a.t == T_STR && b.t == T_STR) {
        int m = a.u.s->len < b.u.s->len ? a.u.s->len : b.u.s->len; int c = memcmp(a.u.s->s, b.u.s->s, (size_t)m);
        if (!c) c = a.u.s->len - b.u.s->len;
        return c < 0 ? -1 : c > 0 ? 1 : 0;
    }
    if (is_num(a) && is_num(b)) {
        if (a.t == T_INT && b.t == T_INT) return a.u.i < b.u.i ? -1 : a.u.i > b.u.i ? 1 : 0;
        if (a.t == T_DEC || b.t == T_DEC) { int c = dec_cmp_values(a, b); if (c != 2) return c; }
        else if (a.t != T_FLT && b.t != T_FLT) return big_cmp(vm, a, b);
        double x = as_f(a), y = as_f(b); return x < y ? -1 : x > y ? 1 : 0;
    }
    return 2;
}
static int cmp_values(VM *vm, int op, Value a, Value b, int line) {
    static const char *NM[] = { "<", ">", "<=", ">=" };
    if (a.t == T_ARR && b.t == T_ARR) {
        int c = order_vals(vm, a, b);
        if (c == 2) rt(vm, line, "cannot compare %s and %s with %s", type_of(a), type_of(b), NM[op - OP_LT]);
        switch (op) { case OP_LT: return c < 0; case OP_GT: return c > 0; case OP_LE: return c <= 0; default: return c >= 0; }
    }
    int ok = (is_num(a) && is_num(b)) || (a.t == T_STR && b.t == T_STR);
    if (ok && (a.t == T_DEC || b.t == T_DEC)) {
        int c = dec_cmp_values(a, b); if (c == 2) return 0;
        switch (op) { case OP_LT: return c < 0; case OP_GT: return c > 0; case OP_LE: return c <= 0; default: return c >= 0; }
    }
    if (ok && (a.t == T_BIG || b.t == T_BIG) && a.t != T_FLT && b.t != T_FLT) {
        int c = big_cmp(vm, a, b);
        switch (op) { case OP_LT: return c < 0; case OP_GT: return c > 0; case OP_LE: return c <= 0; default: return c >= 0; }
    }
    if (!ok) rt(vm, line, "cannot compare %s and %s with %s", type_of(a), type_of(b), NM[op - OP_LT]);
    int c;
    if (a.t == T_STR) { int m = a.u.s->len < b.u.s->len ? a.u.s->len : b.u.s->len; c = memcmp(a.u.s->s, b.u.s->s, (size_t)m); if (!c) c = a.u.s->len - b.u.s->len; }
    else if (a.t == T_INT && b.t == T_INT) c = a.u.i < b.u.i ? -1 : a.u.i > b.u.i ? 1 : 0;
    else { double x = as_f(a), y = as_f(b); if (x != x || y != y) return 0; c = x < y ? -1 : x > y ? 1 : 0; }
    switch (op) { case OP_LT: return c < 0; case OP_GT: return c > 0; case OP_LE: return c <= 0; default: return c >= 0; }
}
/* односимвольные ASCII-строки: неизменяемая статическая таблица (chars(), s[i] не выделяют память) */
static struct { Str h; char c[2]; } g_ascii1[128];
static int g_ascii1_ok;
static Str *ascii1(unsigned char ch) {
    if (!g_ascii1_ok) { for (int i = 0; i < 128; i++) { g_ascii1[i].h.len = 1; g_ascii1[i].h.ep = 0; g_ascii1[i].h.asc = 1; g_ascii1[i].h.s = g_ascii1[i].c; g_ascii1[i].c[0] = (char)i; g_ascii1[i].c[1] = 0; } g_ascii1_ok = 1; }
    return &g_ascii1[ch].h;
}
static Value str_slice(VM *vm, Str *s, int a, int b) { /* по символам */
    if (str_ascii(s)) { if (b == a + 1 && a >= 0 && a < s->len) return V_str(ascii1((unsigned char)s->s[a])); if (a > s->len) a = s->len; if (b > s->len) b = s->len; return V_str(mkstr(vm, s->s + a, b > a ? b - a : 0)); }
    int oa = u8_off(s->s, s->len, a), ob = u8_off(s->s, s->len, b);
    return V_str(mkstr(vm, s->s + oa, ob - oa));
}
static Value binop(VM *vm, int op, Value a, Value b, int line) {
    switch (op) {
        case OP_ADD: return add_values(vm, a, b, line);
        case OP_MUL: return mul_values(vm, a, b, line);
        case OP_SUB:
            if (a.t == T_STR) {
                if (b.t != T_INT || b.u.i < 0) rt(vm, line, "string - k: k must be int >= 0%s", b.t == T_STR ? "" : "");
                int L = str_nchars(a.u.s);
                if (b.u.i > L) rt(vm, line, "cannot remove %lld characters: string length is %d", (long long)b.u.i, L);
                return str_slice(vm, a.u.s, 0, L - (int)b.u.i);
            }
            if (a.t == T_ARR) {
                if (b.t != T_INT || b.u.i < 0) rt(vm, line, "array - k: k must be int >= 0");
                if (b.u.i > a.u.a->n) rt(vm, line, "cannot remove %lld elements: array length is %d", (long long)b.u.i, a.u.a->n);
                Arr *r = arr_new(vm, a.u.a->n);
                for (int i = 0; i < a.u.a->n - (int)b.u.i; i++) arr_push(vm, r, arr_at(a.u.a, i));
                return V_arr(r);
            }
            return arith(vm, OP_SUB, a, b, line);
        case OP_DIV: {
            a = want_num(vm, a, "/", line); b = want_num(vm, b, "/", line);
            if (a.t == T_DEC || b.t == T_DEC || vm->prec > 0) return dec_arith(vm, OP_DIV, a, b, line);
            double x = as_f(a), y = as_f(b);
            if (y == 0) return V_err(vm, "division by zero");
            return V_flt(x / y);
        }
        case OP_MOD: case OP_POW: return arith(vm, op, a, b, line);
        case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR: {
            static const char *nm[] = { "&", "|", "^", "<<", ">>" };
            const char *o = nm[op - OP_BAND];
            if ((a.t != T_INT && a.t != T_BIG) || (b.t != T_INT && b.t != T_BIG)) rt(vm, line, "operator %s requires int, got %s", o, type_of((a.t != T_INT && a.t != T_BIG) ? a : b));
            if (op == OP_SHL || op == OP_SHR) {
                if (b.t == T_BIG ? big_cmp(vm, b, V_int(0)) < 0 : b.u.i < 0) rt(vm, line, "negative shift count");
                if (b.t == T_BIG || b.u.i > 65536) rt(vm, line, "shift count too large");
                int64_t k = b.u.i;
                if (op == OP_SHR) {
                    if (a.t == T_BIG) { Value ar[2]; ar[0] = a; ar[1] = arith(vm, OP_POW, V_int(2), b, line); return nat_div(vm, ar, 2); }
                    return V_int(k >= 64 ? (a.u.i < 0 ? -1 : 0) : (a.u.i >> k));
                }
                if (a.t == T_INT && k < 63) { int64_t r; if (!__builtin_mul_overflow(a.u.i, (int64_t)1 << k, &r)) return V_int(r); }
                return arith(vm, OP_MUL, a, arith(vm, OP_POW, V_int(2), b, line), line);
            }
            if (a.t == T_BIG || b.t == T_BIG) rt(vm, line, "operator %s is not supported for integers beyond 64 bits", o);
            return V_int(op == OP_BAND ? (a.u.i & b.u.i) : op == OP_BOR ? (a.u.i | b.u.i) : (a.u.i ^ b.u.i));
        }
        case OP_EQ: return V_bool(val_eq(a, b));
        case OP_NE: return V_bool(!val_eq(a, b));
        default: return V_bool(cmp_values(vm, op, a, b, line));
    }
}

/* ---------------------------------------------------------------- итерация */
typedef struct Iter Iter;
enum { SK_RANGE, SK_LINES, SK_FROM, SK_MAP, SK_FILTER, SK_TAKE, SK_SKIP, SK_TAKEW, SK_SKIPW, SK_ENUM, SK_FLAT, SK_ZIP, SK_PAR, SK_UNIQUE, SK_CHUNK, SK_WINDOW, SK_WORDS, SK_INTS, SK_EXPAND, SK_EXPANDB, SK_SCAN, SK_FLATMAP, SK_CYCLE, SK_REPEAT, SK_SERVE, SK_WATCH, SK_BRANGE, SK_ARR = 100 };
static void srv_foreach(VM *vm, Value f, int line, int inl);
static Value call_caught(VM *vm, Fn *w, Value *args, int nargs, int line);
static int srv_is_stream(Value v);
struct Iter { int kind, line, done, flag, hasE; Iter *up, *o; Value f, x; int64_t i, k, e, st; Arr *a, *buf, *seen; Obj *vis; Iter **fr; Value *nd; int nfr, cfr; Env *renv; Clause *fc; Env *fenv; int fk; int32_t *uh; int ucap; int resume, jres; };
static Iter *iter_new(VM *vm, Value v, int line);
static int iter_next(VM *vm, Iter *it, Value *out);
static Value stream_materialize(VM *vm, Value v);
static int range_contains(VM *vm, Value st, Value a, int *known);
static Value spawn_task(VM *vm, Clause *c, Env *env, int line);
static Value await_value(VM *vm, Value v, int line);
static int stream_stateful(Value v);
static int stream_arrchain(Value v);
static void iter_of(VM *vm, Value v, Value *tmp, int line) {
    if (v.t == T_ARR) { *tmp = v; return; }
    if (v.t == T_STREAM) { *tmp = stream_materialize(vm, v); return; }
    if (v.t == T_STR) {
        Arr *a = arr_new(vm, v.u.s->len);
        for (int i = 0; i < v.u.s->len;) { unsigned char c0 = (unsigned char)v.u.s->s[i]; if (c0 < 128) { arr_push(vm, a, V_str(ascii1(c0))); i++; continue; } int l = u8_len(c0); if (i + l > v.u.s->len) l = v.u.s->len - i; arr_push(vm, a, V_str(mkstr(vm, v.u.s->s + i, l))); i += l; }
        *tmp = V_arr(a); return;
    }
    rt(vm, line, "cannot iterate over %s", type_of(v));
}

/* ---------------------------------------------------------------- типы */
static int is_typename(const char *s) {
    static const char *T[] = { "number", "int", "float", "string", "bool", "none", "array", "object", "function", "error", "stream", "bytes", NULL };
    for (int i = 0; T[i]; i++) if (!strcmp(s, T[i])) return 1;
    return 0;
}
static int match_typename(const char *nm, Value v) {
    if (!strcmp(nm, "number")) return is_num(v);
    if (!strcmp(nm, "object")) return v.t == T_OBJ;
    if (!strcmp(nm, "stream")) return v.t == T_STREAM;
    return !strcmp(type_of(v), nm) && !(v.t == T_OBJ && v.u.o->type);
}
static int has_type(Value v, TypeDef *td) { return v.t == T_OBJ && v.u.o->type == td; }

/* ---------------------------------------------------------------- шаблоны */
static void destructure(VM *vm, Pat *p, Value v, Env *env, int mut, int line) {
    switch (p->k) {
        case P_ID: if (strcmp(p->name->s, "_") != 0) env_def(vm, env, p->name, v, mut); return;
        case P_OBJ:
            if (v.t != T_OBJ) rt(vm, line, "cannot destructure %s as object: expected object", type_of(v));
            for (int i = 0; i < p->n; i++) {
                int j = obj_find(v.u.o, p->keys[i]);
                destructure(vm, p->items[i], j >= 0 ? v.u.o->v[j] : V_none(), env, mut, line);
            }
            return;
        case P_ARR:
            if (v.t != T_ARR) rt(vm, line, "cannot destructure %s as array: expected array", type_of(v));
            for (int i = 0; i < p->n; i++) destructure(vm, p->items[i], i < v.u.a->n ? arr_at(v.u.a, i) : V_none(), env, mut, line);
            if (p->rest) {
                Arr *r = arr_new(vm, 4);
                for (int i = p->n; i < v.u.a->n; i++) arr_push(vm, r, arr_at(v.u.a, i));
                env_def(vm, env, p->rest, V_arr(r), mut);
            }
            return;
        default: rt(vm, line, "unsupported pattern");
    }
}
static int match_pat(VM *vm, Pat *p, Value v, Env *env, int line) {
    switch (p->k) {
        case P_ID: if (strcmp(p->name->s, "_") != 0) env_def(vm, env, p->name, v, 0); return 1;
        case P_TYPED: {
            Var *b = env_find(env, p->type, NULL); int ok = 0;
            if (b && b->v.t == T_TYPE) ok = has_type(v, b->v.u.td);
            else if (is_typename(p->type->s)) ok = match_typename(p->type->s, v);
            else rt(vm, line, "unknown type \"%s\" in function header", p->type->s);
            if (ok && v.t == T_OBJ && v.u.o->type && p->sub->k == P_OBJ)   /* опечатка в имени поля не должна молча не совпадать */
                for (int i = 0; i < p->sub->n; i++)
                    if (obj_find(v.u.o, p->sub->keys[i]) < 0) rt(vm, line, "type %s has no field \"%s\"", p->type->s, p->sub->keys[i]->s);
            return ok && match_pat(vm, p->sub, v, env, line);
        }
        case P_LIT: return val_eq(ev(vm, p->expr, env), v);
        case P_GUARD: {
            if (!match_pat(vm, p->sub, v, env, line)) return 0;
            Value r = ev(vm, p->expr, env);
            if (r.t != T_BOOL) rt(vm, line, "\"when\" condition must be bool, got %s", type_of(r));
            return r.u.b;
        }
        case P_COND: {
            Env *e2 = env_new(vm, env, 0); env_def(vm, e2, S(vm, "$subject"), v, 0);
            Value r = ev(vm, p->expr, e2); env_release(vm, e2);
            if (r.t != T_BOOL) rt(vm, line, "pattern condition must be bool, got %s", type_of(r));
            if (r.u.b && p->name) env_def(vm, env, p->name, v, 0);
            return r.u.b;
        }
        case P_OBJ:
            if (v.t != T_OBJ) return 0;
            for (int i = 0; i < p->n; i++) {
                int j = obj_find(v.u.o, p->keys[i]);
                if (j < 0) return 0;
                if (!match_pat(vm, p->items[i], v.u.o->v[j], env, line)) return 0;
            }
            return 1;
        case P_ARR:
            if (v.t != T_ARR) return 0;
            if (p->rest ? v.u.a->n < p->n : v.u.a->n != p->n) return 0;
            for (int i = 0; i < p->n; i++) if (!match_pat(vm, p->items[i], arr_at(v.u.a, i), env, line)) return 0;
            if (p->rest) {
                Arr *r = arr_new(vm, 4);
                for (int i = p->n; i < v.u.a->n; i++) arr_push(vm, r, arr_at(v.u.a, i));
                env_def(vm, env, p->rest, V_arr(r), 0);
            }
            return 1;
    }
    return 0;
}
static int has_lit(Pat *p) {
    if (!p) return 0;
    if (p->k == P_LIT || p->k == P_COND || p->k == P_TYPED || p->k == P_GUARD) return 1;
    if (p->k == P_OBJ || p->k == P_ARR) { for (int i = 0; i < p->n; i++) if (has_lit(p->items[i])) return 1; }
    return 0;
}

/* ---------------------------------------------------------------- функции */
static void fn_onlysyn(Fn *f) {
    f->onlysyn = 0;
    if (f->ncl < 2 || f->cl[0].synth || !f->cl[0].defs) return;
    for (int i = 1; i < f->ncl; i++) if (!f->cl[i].synth) return;
    for (int j = 0; j < f->cl[0].np; j++) if (has_lit(f->cl[0].params[j])) return;
    f->onlysyn = 1; f->dfirst = 0;
    while (f->dfirst < f->cl[0].np && !f->cl[0].defs[f->dfirst]) f->dfirst++;
}
static Value mk_fn(VM *vm, Clause *cl, int ncl, Env *env, Str *name) {
    Fn *f = (Fn *)amalloc(vm, sizeof(Fn));
    f->cl = cl; f->ncl = ncl; f->env = env; f->name = name;
    f->multi = ncl > 1;
    for (int i = 0; i < ncl && !f->multi; i++) for (int j = 0; j < cl[i].np; j++) if (has_lit(cl[i].params[j])) f->multi = 1;
    fn_onlysyn(f);
    env_capture(env);
    Value v = V_none(); v.t = T_FN; v.u.fn = f; return v;
}
static Value run_clause(VM *vm, Clause *c, Env *env) {
    int lc = vm->loopcall; vm->loopcall = 0;
    int sfi = vm->fn_iter; if (!lc) vm->fn_iter = vm->iter;   /* итерации, открытые ВНУТРИ этой функции: только их return помечает «значение утекло» */
    Value r = c->isBlock ? exec_block(vm, c->body, c->nbody, env) : ev(vm, c->expr, env);
    vm->fn_iter = sfi;
    if (__builtin_expect(vm->ctl == 3, 0) && !lc) { vm->ctl = 0; r = vm->retv; }   /* return из ветки: значение функции */
    else if (__builtin_expect(vm->ctl, 0) && !lc && vm->ctl != 3 && c->decl) {
        int cc = vm->ctl, ln = vm->ctlline; vm->ctl = 0;
        rt(vm, ln, "`%s` is used inside a function, but it only works directly in the body of a `::` loop or of a stream stage; a function cannot end the caller's iteration. Use `return` to leave the function, or move the `%s` check into the loop body", cc == 2 ? "stop" : "next", cc == 2 ? "stop" : "next");
    }
    return r;
}
static Value construct(VM *vm, TypeDef *td, Value *args, int n, int line) {
    if (n > td->n) rt(vm, line, "%s takes at most %d arguments, got %d", td->name->s, td->n, n);
    Obj *o = obj_new(vm); o->type = td;
    for (int i = 0; i < td->n; i++) {
        if (i < n) obj_set(vm, o, td->fields[i], args[i]);
        else if (td->defs[i]) obj_set(vm, o, td->fields[i], ev(vm, td->defs[i], td->env));
        else rt(vm, line, "missing argument \"%s\" in %s", td->fields[i]->s, td->name->s);
    }
    return V_obj(o);
}
typedef Value (*NatFn)(VM *, Value *, int);
#define MAX_NATS 1152   /* встроенные (меньше 128) + нативные функции модулей .so */
static NatFn NATS[MAX_NATS];
static const char *NATNAMES[MAX_NATS];
static const char *nat_name(int id) { return NATNAMES[id] ? NATNAMES[id] : "builtin"; }
static int NNATS = 0;
static Value V_nat(int id) { Value v = V_none(); v.t = T_NAT; v.u.nat = id; return v; }

static void clause_classify(Clause *c) {
    int ok = c->np <= 6 && !g_hook;
    for (int i = 0; ok && i < c->np; i++) { if (c->params[i]->k != P_ID) ok = 0; for (int j = 0; ok && j < i; j++) if (c->params[j]->name == c->params[i]->name) ok = 0; }
    __atomic_store_n(&c->simple, ok ? 1 : 2, __ATOMIC_RELAXED);
}
static Value call_defaults(VM *vm, Fn *f, Value *args, int nargs, int line) {   /* меньше аргументов, чем параметров: недостающие берутся из значений по умолчанию слева направо */
    Clause *c = &f->cl[0];
    if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
    Env *env = env_new(vm, f->env, 0);
    for (int i = 0; i < c->np; i++) {
        Pat *p = c->params[i]; Value a = i < nargs ? args[i] : ev(vm, c->defs[i], env);
        if (p->k == P_ID) { Var *x = env_def(vm, env, p->name, a, 1); x->param = 1; x->frozen = 0; x->w = 0; }
        else destructure(vm, p, a, env, 1, line);
    }
    Value result = run_clause(vm, c, env);
    env_release(vm, env);
    vm->depth--;
    return result;
}

/* ---- трассировка (--trace) и профайлер (--profile): обёртка вокруг call_fn; быстрые пути выключены, чтобы вызовы были видны ---- */
static int g_trace_all = 0; static char g_trace_only[256];
static Fn *g_prel[1024]; static int g_nprel = 0;
#define PROF_MAX 512
typedef struct { Fn *f; Str *name; long long calls; double tot, self; } ProfEnt;
static ProfEnt g_prof[PROF_MAX]; static int g_nprof = 0;
static double g_pstk_child[1024]; static int g_prof_over = 0;
static double hk_now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6; }
static int hk_is_prel(Fn *f) { for (int i = 0; i < g_nprel; i++) if (g_prel[i] == f) return 1; return 0; }
static void hk_snapshot_prelude(VM *vm) {
    g_nprel = 0;
    for (int i = 0; i < vm->globals->n && g_nprel < 1024; i++) if (vm->globals->vars[i].v.t == T_FN) g_prel[g_nprel++] = vm->globals->vars[i].v.u.fn;
}
static int hk_wanted(Fn *f) {
    if (hk_is_prel(f)) return 0;
    if (!f->name) return g_trace_all;
    if (g_trace_only[0]) {
        char *q = g_trace_only; size_t L = strlen(f->name->s);
        while (*q) { char *e = strchr(q, ','); size_t l = e ? (size_t)(e - q) : strlen(q); if (l == L && !strncmp(q, f->name->s, l)) return 1; if (!e) break; q = e + 1; }
        return 0;
    }
    return 1;
}
static void hk_val(SB *sb, Value v) {
    SB t; sb_init(sb->vm, &t); repr_to(&t, v, 0);
    if (t.n > 60) { sb_add(sb, t.b, 57); sb_cs(sb, "..."); } else if (t.b) sb_add(sb, t.b, t.n);
}
static Value call_fn_raw(VM *vm, Value fv, Value *args, int nargs, int par, int line, int *muts);
static Value call_fn(VM *vm, Value fv, Value *args, int nargs, int par, int line, int *muts) {
    if (!g_hook || fv.t != T_FN || fv.u.fn->target || fv.u.fn->chand || !hk_wanted(fv.u.fn)) return call_fn_raw(vm, fv, args, nargs, par, line, muts);
    Fn *f = fv.u.fn; const char *nm = f->name ? f->name->s : "lambda";
    if (g_hook == 1) {
        SB sb; sb_init(vm, &sb);
        for (int i = 0; i < vm->depth && i < 40; i++) sb_cs(&sb, "  ");
        sb_cs(&sb, "[trace] -> "); sb_cs(&sb, nm); sb_c(&sb, '(');
        for (int i = 0; i < nargs; i++) { if (i) sb_cs(&sb, ", "); hk_val(&sb, args[i]); }
        char ln[32]; snprintf(ln, sizeof ln, ")  line %d", line); sb_cs(&sb, ln); sb_c(&sb, '\n'); sb_c(&sb, 0);
        fputs(sb.b, stderr);
        Value r = call_fn_raw(vm, fv, args, nargs, par, line, muts);
        SB o; sb_init(vm, &o);
        for (int i = 0; i < vm->depth && i < 40; i++) sb_cs(&o, "  ");
        sb_cs(&o, "[trace] <- "); sb_cs(&o, nm); sb_cs(&o, " = "); hk_val(&o, r); sb_c(&o, '\n'); sb_c(&o, 0);
        fputs(o.b, stderr);
        return r;
    }
    int d = vm->depth; if (d < 0) d = 0; if (d > 1022) d = 1022;
    g_pstk_child[d + 1] = 0;
    double t0 = hk_now();
    Value r = call_fn_raw(vm, fv, args, nargs, par, line, muts);
    double dt = hk_now() - t0;
    int k = -1; for (int i = 0; i < g_nprof; i++) if (g_prof[i].f == f) { k = i; break; }
    if (k < 0) { if (g_nprof < PROF_MAX) { k = g_nprof++; g_prof[k].f = f; g_prof[k].name = f->name; g_prof[k].calls = 0; g_prof[k].tot = 0; g_prof[k].self = 0; } else g_prof_over++; }
    if (k >= 0) { g_prof[k].calls++; g_prof[k].self += dt - g_pstk_child[d + 1]; g_prof[k].tot += dt; }
    g_pstk_child[d] += dt;
    return r;
}
static Value call_fn_raw(VM *vm, Value fv, Value *args, int nargs, int par, int line, int *muts) {
    if (fv.t == T_TYPE) return construct(vm, fv.u.td, args, nargs, line);
    if (fv.t == T_NAT) { if (line > 0) vm->curline = line; vm->curnat = fv.u.nat; return NATS[fv.u.nat](vm, args, nargs); }
    if (fv.t != T_FN) {
        SB sb; sb_init(vm, &sb); repr_to(&sb, fv, 0);
        rt(vm, line, "expected a function, got %s %s", type_of(fv), sb.b ? sb.b : "");
    }
    Fn *f = fv.u.fn;
    if (f->chand) return call_caught(vm, f, args, nargs, line);
    if (f->target) {
        if (f->nb == -3) return host_call(vm, f, args, nargs, line);   /* функция хоста */
        if (f->mname && f->nb == -1) {   /* несвязанный метод: первый аргумент — получатель */
            if (nargs < 1) rt(vm, line, "method .%s needs a value to call it on", f->mname->s);
            int found; Value r = call_method_vis(vm, args[0], f->mname, args + 1, nargs - 1, NULL, NULL, line, &found);
            if (!found) rt(vm, line, "%s has no method .%s", type_of(args[0]), f->mname->s);
            return r;
        }
        if (f->mname) { int found; Value r = call_method_vis(vm, *f->target, f->mname, args, nargs, NULL, NULL, line, &found); if (!found) rt(vm, line, "%s has no method .%s", type_of(*f->target), f->mname->s); return r; }
        if (nargs) rt(vm, f->bline, "bound call f:(...) takes no arguments, got %d", nargs);
        return call_fn(vm, *f->target, f->bargs, f->nb, 0, f->bline, NULL);
    }
    if (f->onlysyn && nargs < f->cl[0].np && nargs >= f->dfirst && !f->cl[0].async) return call_defaults(vm, f, args, nargs, line);
    int single = !f->multi || (f->onlysyn && nargs == f->cl[0].np);
    if (single && !f->cl[0].async) {
        Clause *c = &f->cl[0];
        if (!c->simple) clause_classify(c);
        if (c->simple == 1) {
            vm->inl = 0;
            if (c->mstate != 2 && vm->wid == 0 && nargs == c->np && memo_ok(vm, c, f)) return memo_call(vm, c, f, args, nargs);
            if (c->fstate != 2 && vm->jit != 0) { Value jr; if (jit_try_fn(vm, c, f, args, nargs, &jr)) return jr; }
            if (!c->vmstate && vm->wid == 0) vm_try_compile(vm, c, f->env);
            if (c->vmstate == 1 && VM_OK(c, par)) {
                if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
                unsigned fz = 0; if (muts) for (int i = 0; i < nargs && i < 6; i++) if (muts[i] == 0 && is_container(args[i])) fz |= 1u << i;
                Value r = vm_exec(vm, c->code, f->env, args, nargs, fz);
                vm->depth--;
                return r;
            }
            if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
            Env *env = env_new(vm, f->env, par);
            int np = c->np;
            for (int i = 0; i < np; i++) {
                Var *x = &env->inl[i]; Value a = i < nargs ? args[i] : V_none();
                x->name = c->params[i]->name; x->v = a; x->mut = 1; x->param = 1; MARK_MUT(x->name);
                x->frozen = muts && i < nargs && muts[i] == 0 && is_container(a);
            }
            env->n = np;
            Value result = run_clause(vm, c, env);
            env_release(vm, env);
            vm->depth--;
            return result;
        }
    }
    int inl = vm->inl; vm->inl = 0;
    if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
    Value result;
    if (single) {
        Clause *c = &f->cl[0];
        Env *env = env_new(vm, f->env, par);
        for (int i = 0; i < c->np; i++) {
            Pat *p = c->params[i]; Value a = i < nargs ? args[i] : V_none();
            if (p->k == P_ID) {
                Var *x = env_def(vm, env, p->name, a, 1); x->param = 1;
                x->frozen = muts && i < nargs && muts[i] == 0 && is_container(a);
            } else destructure(vm, p, a, env, 1, line);
        }
        if (c->async && !inl) { vm->depth--; return spawn_task(vm, c, env, line); }
        result = run_clause(vm, c, env);
        env_release(vm, env);
    } else {
        int done = 0; result = V_none();
        for (int ci = 0; ci < f->ncl && !done; ci++) {
            Clause *c = &f->cl[ci];
            if (c->synth ? nargs != c->np : (c->defs && nargs < c->np)) continue;   /* параметры по умолчанию: меньше аргументов — служебная клауза */
            Env *env = env_new(vm, f->env, par);
            int ok = 1;
            for (int i = 0; i < c->np; i++) if (!match_pat(vm, c->params[i], i < nargs ? args[i] : V_none(), env, line)) { ok = 0; break; }
            if (!ok) { env_release(vm, env); continue; }
            for (int i = 0; i < env->n; i++) { env->vars[i].mut = 1; env->vars[i].param = 1; MARK_MUT(env->vars[i].name); }
            if (muts) for (int i = 0; i < c->np && i < nargs; i++) {
                Pat *p = c->params[i]; if (p->k == P_TYPED) p = p->sub;
                if (p->k == P_ID && muts[i] == 0) { Var *x = env_own(env, p->name); if (x && is_container(x->v)) x->frozen = 1; }
            }
            if (c->async && !inl) { vm->depth--; return spawn_task(vm, c, env, line); }
            result = run_clause(vm, c, env); env_release(vm, env); done = 1;
        }
        if (!done) {
            SB sb; sb_init(vm, &sb);
            for (int i = 0; i < nargs; i++) { if (i) sb_cs(&sb, ", "); repr_to(&sb, args[i], 0); }
            rt(vm, line, "no matching clause in %s for arguments (%s)", f->name ? f->name->s : "function", sb.b ? sb.b : "");
        }
    }
    vm->depth--;
    return result;
}

/* ---------------------------------------------------------------- операторы */
static void hoist(VM *vm, Node **st, int n, Env *env) {
    for (int i = 0; i < n; i++) {
        Node *s = st[i];
        if (s->type == N_FNDECL) {
            Var *ex = env_own(env, s->name);
            if (ex) {
                if (ex->v.t == T_FN && ex->v.u.fn->multi && s->flag) {
                    Fn *f = ex->v.u.fn;
                    Clause *nc = (Clause *)amalloc(vm, sizeof(Clause) * (size_t)(f->ncl + s->ncl));
                    memcpy(nc, f->cl, sizeof(Clause) * (size_t)f->ncl); memcpy(nc + f->ncl, s->cl, sizeof(Clause) * (size_t)s->ncl);
                    f->cl = nc; f->ncl += s->ncl; fn_onlysyn(f); continue;
                }
                rt(vm, s->line, "name \"%s\" is already defined in this scope", s->name->s);
            }
            for (int ci = 0; ci < s->ncl; ci++) s->cl[ci].decl = 1;
            env_def(vm, env, s->name, mk_fn(vm, s->cl, s->ncl, env, s->name), 0);
        } else if (s->type == N_TYPEDECL) {
            if (env_own(env, s->name)) rt(vm, s->line, "name \"%s\" is already defined in this scope", s->name->s);
            TypeDef *td = (TypeDef *)amalloc(vm, sizeof(TypeDef));
            td->name = s->name; td->n = s->n; td->fields = s->names; td->defs = s->list; td->env = env;
            env_capture(env);
            Value v = V_none(); v.t = T_TYPE; v.u.td = td;
            env_def(vm, env, s->name, v, 0);
        }
    }
}

static Node *root_ident(Node *t) {
    while (t && (t->type == N_MEMBER || t->type == N_INDEX)) t = t->a;
    return t && t->type == N_IDENT ? t : NULL;
}
static int is_mut_path(VM *vm, Node *node, Env *env) {
    Node *r = root_ident(node);
    if (!r) return 1;
    int cr = 0; Var *f = env_find_cx(env, r, &cr);
    if (f && vm->own && (cr & 1)) return 0;   /* в параллельном ::par внешние данные только для чтения */
    return !f || (f->mut && !f->frozen);
}
static void check_writable(VM *vm, Var *f, int crossed, Str *name, int line) {
    if (!f->mut) rt(vm, line, "\"%s\" is a constant (declared with =)", name->s);
    if (crossed & 1) rt(vm, line, "cannot assign to outer variable \"%s\" inside ::par", name->s);
}
static void check_content(VM *vm, Var *f, int crossed, Str *name, int line) {
    check_writable(vm, f, crossed, name, line);
    if (f->frozen) rt(vm, line, "\"%s\" is a constant argument: its contents cannot be modified", name->s);
}
static void require_mutable(VM *vm, Node *node, Env *env, int line) {
    Node *r = root_ident(node);
    if (!r) rt(vm, line, "cannot modify a value that is not stored in a mutable variable");
    int cr = 0; Var *f = env_find(env, r->name, &cr);
    if (!f) rt(vm, line, "undefined variable \"%s\"", r->name->s);
    check_content(vm, f, cr, r->name, line);
}
static void check_alias(VM *vm, Node *n, Value val, Env *env) {
    if (n->b->type != N_IDENT || !is_container(val)) return;
    int cr = 0; Var *src = env_find(env, n->b->name, &cr);
    if (src && vm->own && (cr & 1) && n->op == 1) rtn(vm, n, "cannot alias outer variable \"%s\" as mutable inside ::par", n->b->name->s);
    if (!src || src->param) return;
    const char *t = n->a->name->s, *s = n->b->name->s;
    if (n->op == 0 && src->mut) rtn(vm, n, "cannot alias mutable \"%s\" as constant \"%s\"", s, t);
    if (n->op == 1 && !src->mut) rtn(vm, n, "cannot alias constant \"%s\" as mutable \"%s\"", s, t);
}
static Value compound(VM *vm, int op, Value cur, Value val, int line) {
    if (cur.t == T_INT && val.t == T_INT) {
        int64_t r;
        if (op == 2) { if (!__builtin_add_overflow(cur.u.i, val.u.i, &r)) return V_int(r); }
        else if (op == 3) { if (!__builtin_sub_overflow(cur.u.i, val.u.i, &r)) return V_int(r); }
        else if (op == 4) { if (!__builtin_mul_overflow(cur.u.i, val.u.i, &r)) return V_int(r); }
    }
    if (op == 2) {
        if (cur.t == T_ARR) { arr_push(vm, cur.u.a, val); return cur; }
        return binop(vm, OP_ADD, cur, val, line);
    }
    if (op == 3) {
        if (cur.t == T_ARR) {
            if (val.t != T_INT || val.u.i < 0) rt(vm, line, "array -= k: k must be int >= 0");
            if (val.u.i > cur.u.a->n) rt(vm, line, "cannot remove %lld elements: array length is %d", (long long)val.u.i, cur.u.a->n);
            cur.u.a->n -= (int)val.u.i; return cur;
        }
        return binop(vm, OP_SUB, cur, val, line);
    }
    return binop(vm, op == 4 ? OP_MUL : OP_DIV, cur, val, line);
}

static Value ev_assign_slow(VM *vm, Node *n, Env *env, Value val);
static Value watch_store_var(VM *vm, Var *f, Value nv, int line);
static Value watch_store_field(VM *vm, Obj *o, Str *k, Value nv, int line);
static int watch_changes(VM *vm, Node *n, Env *env, Value *out);
static int watch_guard(VM *vm, Node *n, Env *env, Value *out);
static Value watch_register(VM *vm, Node *n, Value src, Value f);
static int watch_source(Value v);
static inline __attribute__((always_inline)) Value ev_assign_core(VM *vm, Node *n, Env *env, Value val);
static Value ev_assign(VM *vm, Node *n, Env *env) { Value v = evq(vm, n->b, env); if (__builtin_expect(vm->ctl, 0)) return V_none(); return ev_assign_core(vm, n, env, v); }
static Value ev_assign_v(VM *vm, Node *n, Env *env, Value val) { return ev_assign_core(vm, n, env, val); }
static inline __attribute__((always_inline)) Value ev_assign_core(VM *vm, Node *n, Env *env, Value val) {
    Node *t = n->a;
    if (__builtin_expect(g_watching, 0)) return ev_assign_slow(vm, n, env, val);
    if (t->type == N_IDENT && val.t == T_INT && n->op >= 1 && n->op <= 4) { /* x = v / x += v / x -= v / x *= v над целыми: без лишних проверок */
        int cr = 0; Var *f = env_find_cx(env, t, &cr);
        if (f && f->mut && !(cr & 1)) {
            if (n->op == 1) { f->v = val; return val; }
            if (f->v.t == T_INT) {
                int64_t r; int64_t x = f->v.u.i, y = val.u.i;
                int ok = n->op == 2 ? !__builtin_add_overflow(x, y, &r) : n->op == 3 ? !__builtin_sub_overflow(x, y, &r) : !__builtin_mul_overflow(x, y, &r);
                if (ok) { f->v.u.i = r; return f->v; }
            }
        }
    }
    if (t->type == N_IDENT && n->op >= 1 && n->op <= 4 && (val.t == T_FLT || val.t == T_BOOL || val.t == T_NONE)) {   /* то же для дробных и простых значений без указателей */
        int cr = 0; Var *f = env_find_cx(env, t, &cr);
        if (f && f->mut && !(cr & 1)) {
            if (n->op == 1) { f->v = val; return val; }
            if (val.t == T_FLT && f->v.t == T_FLT) {
                double x = f->v.u.f, y = val.u.f;
                f->v.u.f = n->op == 2 ? x + y : n->op == 3 ? x - y : x * y; return f->v;
            }
        }
    }
    if (t->type == N_IDENT && n->op == 2) {   /* arr += x для массива в изменяемой переменной: сразу в конец */
        int cr = 0; Var *f = env_find_cx(env, t, &cr);
        if (f && f->v.t == T_ARR && f->mut && !f->frozen && !(cr & 1) && !f->w) {
            arr_push(vm, f->v.u.a, val);
            if (vm->nmk) esc_var(vm, cr >> 1);
            return f->v;
        }
    }
    if (t->type == N_INDEX && n->op == 1 && t->a->type == N_IDENT && (t->b->type == N_IDENT || t->b->type == N_INT)) { /* a[i] := v для массива в изменяемой переменной */
        int cr = 0; Var *f = env_find_cx(env, t->a, &cr);
        if (f && f->v.t == T_ARR && f->mut && !f->frozen && !(cr & 1)) {
            Value idx = evq(vm, t->b, env);
            Arr *a = f->v.u.a;
            if (idx.t == T_INT && idx.u.i >= 0 && idx.u.i < a->n) {
                if (vm->nmk && is_ptr_val(val)) esc_container(vm, a);
                arr_set(vm, a, idx.u.i, val); return val;
            }
        }
    }
    if (t->type == N_MEMBER && n->op >= 1 && n->op <= 4 && t->a->type == N_IDENT) {   /* o.f = v / o.f += v для существующего поля объекта в изменяемой переменной */
        int cr = 0; Var *f = env_find_cx(env, t->a, &cr);
        if (f && f->v.t == T_OBJ && f->mut && !f->frozen && !(cr & 1)) {
            Obj *o = f->v.u.o; int j = obj_find(o, t->name);
            if (j >= 0) {
                Value nv = n->op == 1 ? val : compound(vm, n->op, o->v[j], val, n->line);
                if (vm->nmk && is_ptr_val(nv)) esc_container(vm, o);
                o->v[j] = nv; return nv;
            }
        }
    }
    return ev_assign_slow(vm, n, env, val);
}
__attribute__((noinline)) static Value ev_assign_slow(VM *vm, Node *n, Env *env, Value val) {
    Node *t = n->a; int op = n->op, line = n->line;
    if (t->type == N_IDENT) {
        Str *name = t->name;
        check_alias(vm, n, val, env);
        if (op == 0) {
            Var *own = env_own(env, name);
            if (own) rt(vm, line, own->mut ? "\"%s\" is already declared as mutable" : "\"%s\" is already declared as a constant", name->s);
            Var *outer = MAYBE_MUT(name) ? env_find(env, name, NULL) : NULL;
            if (outer && outer->mut) rt(vm, line, "\"%s\" is a mutable variable of an outer scope", name->s);
            env_def(vm, env, name, val, 0); return val;
        }
        int cr = 0; Var *f = env_find_cx(env, t, &cr);
        if (op == 1) {
            if (!f || (f >= vm->globals->vars && f < vm->globals->vars + vm->globals->n)) { env_def(vm, env, name, val, 1); return val; }   /* встроенные имена (sum, max, comb…) можно перекрыть своей переменной */
            check_writable(vm, f, cr, name, line); if (vm->nmk && is_ptr_val(val)) esc_var(vm, cr >> 1); if (f->w) return watch_store_var(vm, f, val, line); f->v = val; return val;
        }
        if (!f) rt(vm, line, "undefined variable \"%s\"", name->s);
        if (f->v.t == T_ARR) check_content(vm, f, cr, name, line); else check_writable(vm, f, cr, name, line);
        if (f->w) { Value nv = compound(vm, op, f->v, val, line); if (vm->nmk && is_ptr_val(nv)) esc_var(vm, cr >> 1); return watch_store_var(vm, f, nv, line); }
        f->v = compound(vm, op, f->v, val, line);
        if (vm->nmk && is_ptr_val(f->v)) esc_var(vm, cr >> 1);
        return f->v;
    }
    if (op == 0) rt(vm, line, "cannot assign to a field or element with =");
    Node *root = root_ident(t);
    if (!root) rt(vm, line, "cannot assign to an expression result");
    int cr = 0; Var *f = env_find_cx(env, root, &cr);
    if (!f) rt(vm, line, "undefined variable \"%s\"", root->name->s);
    check_content(vm, f, cr, root->name, line);
    Value cont = ev(vm, t->a, env);
    if (t->type == N_MEMBER) {
        if (cont.t != T_OBJ) rt(vm, line, "cannot assign a field of %s", type_of(cont));
        int j = obj_find(cont.u.o, t->name);
        Value cur = j >= 0 ? cont.u.o->v[j] : V_none();
        Value nv = op == 1 ? val : compound(vm, op, cur, val, line);
        if (cont.u.o->w) return watch_store_field(vm, cont.u.o, t->name, nv, line);
        obj_set(vm, cont.u.o, t->name, nv);
        return nv;
    }
    Value idx = ev(vm, t->b, env);
    if (cont.t == T_ARR) {
        if ((coerce_int(&idx), idx.t != T_INT)) rt(vm, line, "array index must be int, got %s", type_of(idx));
        int64_t i = idx.u.i < 0 ? cont.u.a->n + idx.u.i : idx.u.i;
        if (i < 0 || i >= cont.u.a->n) rt(vm, line, "index %lld out of range for array of length %d", (long long)idx.u.i, cont.u.a->n);
        Value nv = op == 1 ? val : compound(vm, op, arr_at(cont.u.a, i), val, line);   /* результат += может быть Big: утекает из итерации, даже если операнд — int */
        if (vm->nmk && is_ptr_val(nv)) esc_container(vm, cont.u.a);
        arr_set(vm, cont.u.a, i, nv);
        return arr_at(cont.u.a, i);
    }
    if (cont.t == T_OBJ) {
        Str *k = key_str(vm, idx);
        int j = obj_find(cont.u.o, k);
        if (j >= 0) k = cont.u.o->k[j]; else { k = intern(vm, k->s, k->len); }   /* ключ уже есть — берём тот же Str, intern не нужен */
        Value cur = j >= 0 ? cont.u.o->v[j] : V_none();
        Value nv = op == 1 ? val : compound(vm, op, cur, val, line);
        if (cont.u.o->w) return watch_store_field(vm, cont.u.o, k, nv, line);
        obj_set(vm, cont.u.o, k, nv);
        return nv;
    }
    rt(vm, line, "cannot assign an element of %s", type_of(cont));
    return V_none();
}

static Value do_return(VM *vm, Node *s, Env *env) {
    Value v = s->a ? ev(vm, s->a, env) : V_none();
    if (vm->ctl) return V_none();
    vm->retv = v; vm->ctl = 3;
    if (vm->nmk && is_ptr_val(v)) esc_var(vm, vm->fn_iter);
    return V_none();
}
static void drain_val(VM *vm, Value v, int line) {
    if (v.t != T_STREAM) return;
    Iter *it = iter_new(vm, v, line); Value x; while (iter_next(vm, it, &x)) {}
}
/* Тело блока: значение — из return либо значение последнего выражения (если последний оператор — присваивание/распаковка/объявление, то none). */
static Value exec_block(VM *vm, Node **st, int n, Env *env) {
    if (n == 1) {   /* один оператор: без объявлений и разбора списка */
        Node *s = st[0];
        if (s->type == N_ASSIGN) { SETST(vm, s); return ev_assign(vm, s, env); }
        if (s->type == N_RETURN) { SETST(vm, s); if (s->flag) return do_return(vm, s, env); return s->a ? ev(vm, s->a, env) : V_none(); }
        if (s->type != N_DESTR && s->type != N_FNDECL && s->type != N_TYPEDECL) {
            SETST(vm, s);
            return ev(vm, s, env);   /* поток как значение блока возвращается; доедает его тот, кто значение отбрасывает */
        }
    }
    hoist(vm, st, n, env);
    Value last = V_none();
    for (int i = 0; i < n; i++) {
        Node *s = st[i];
        SETST(vm, s);
        switch (s->type) {
            case N_RETURN: { if (s->flag) return do_return(vm, s, env); return s->a ? ev(vm, s->a, env) : V_none(); }
            case N_DESTR: {
                Value v = ev(vm, s->a, env);
                destructure(vm, s->pat, v, env, s->flag, s->line);
                last = V_none(); break;
            }
            case N_FNDECL: case N_TYPEDECL: last = V_none(); break;
            default: {
                last = ev(vm, s, env);
                if (__builtin_expect(vm->ctl, 0)) return V_none();   /* next/stop: остальные операторы блока не выполняются */
                if (last.t == T_STREAM && s->type != N_ASSIGN && i < n - 1) { Iter *it = iter_new(vm, last, s->line); Value x; while (iter_next(vm, it, &x)) {} last = V_none(); }
            }
        }
    }
    return last;
}

/* ---------------------------------------------------------------- выражения */
static Value ev_index(VM *vm, Value o, Value i, int line) {
    if (o.t == T_BYTES) {
        if ((coerce_int(&i), i.t != T_INT)) rt(vm, line, "index must be int, got %s", type_of(i));
        int64_t k = i.u.i < 0 ? o.u.s->len + i.u.i : i.u.i;
        if (k < 0 || k >= o.u.s->len) return V_none();
        return V_int((unsigned char)o.u.s->s[k]);
    }
    if (o.t == T_ARR || o.t == T_STR) {
        if ((coerce_int(&i), i.t != T_INT)) rt(vm, line, "index must be int, got %s%s", type_of(i), i.t == T_FLT ? "" : "");
        int L = o.t == T_STR ? str_nchars(o.u.s) : o.u.a->n;
        int64_t k = i.u.i < 0 ? L + i.u.i : i.u.i;
        if (k < 0 || k >= L) return V_none();
        if (o.t == T_ARR) return arr_at(o.u.a, k);
        return str_slice(vm, o.u.s, (int)k, (int)k + 1);
    }
    if (o.t == T_OBJ) {
        Str *k = key_str(vm, i); int j = obj_find(o.u.o, k);
        return j >= 0 ? o.u.o->v[j] : V_none();
    }
    rt(vm, line, "cannot index %s", type_of(o));
    return V_none();
}
static int slice_bound(VM *vm, Node *nd, Env *env, int dflt, int line) {
    if (!nd) return dflt;
    Value v = ev(vm, nd, env);
    if ((coerce_int(&v), v.t != T_INT)) rt(vm, line, "slice bounds must be int, got %s", type_of(v));
    if (v.u.i > 1000000000) return 1000000000;
    if (v.u.i < -1000000000) return -1000000000;
    return (int)v.u.i;
}
static Value stream_slice(VM *vm, Value src, int skip, int take, int line);
static Arr *stream_to_arr(VM *vm, Value v);
static Value ev_slice(VM *vm, Node *n, Env *env) {
    Value o = ev(vm, n->a, env);
    if (o.t == T_STREAM) {   /* s[a..b] у потока: без отрицательных границ и шага — ленивые skip/take, иначе через массив */
        int a = slice_bound(vm, n->b, env, 0, n->line), b = slice_bound(vm, n->c, env, -1, n->line);
        if (!n->n && a >= 0 && (!n->c || b >= 0)) return stream_slice(vm, o, a, n->c ? (b > a ? b - a : 0) : -1, n->line);
        o = V_arr(stream_to_arr(vm, o));
        int isA = 1; (void)isA;
        Node *cp = (Node *)amalloc(vm, sizeof(Node)); *cp = *n;
        Node *k = (Node *)amalloc(vm, sizeof(Node)); k->type = N_STR; k->v = o; k->line = n->line; cp->a = k;
        return ev_slice(vm, cp, env);
    }
    int isS = o.t == T_STR, isB = o.t == T_BYTES;
    if (!isS && !isB && o.t != T_ARR) rtn(vm, n, "slice requires an array, string or bytes, got %s", type_of(o));
    int L = isS ? str_nchars(o.u.s) : isB ? o.u.s->len : o.u.a->n;
    int step = 1;
    if (n->n) {
        Value sv = ev(vm, n->list[0], env);
        if ((coerce_int(&sv), sv.t != T_INT)) rtn(vm, n, "slice step must be an int, got %s", type_of(sv));
        if (sv.u.i == 0) rtn(vm, n, "slice step cannot be 0");
        step = sv.u.i > 1000000000 ? 1000000000 : sv.u.i < -1000000000 ? -1000000000 : (int)sv.u.i;
    }
    int lower = step > 0 ? 0 : -1, upper = step > 0 ? L : L - 1;
    int a, b;
    if (n->b) { a = slice_bound(vm, n->b, env, 0, n->line); if (a < 0) a += L; a = a < lower ? lower : a > upper ? upper : a; } else a = step > 0 ? lower : upper;
    if (n->c) { b = slice_bound(vm, n->c, env, 0, n->line); if (b < 0) b += L; b = b < lower ? lower : b > upper ? upper : b; } else b = step > 0 ? upper : lower;
    if (isB) {
        if (step == 1) return a >= b ? bytes_make(vm, "", 0) : bytes_make(vm, o.u.s->s + a, (size_t)(b - a));
        int cnt0 = step > 0 ? (a < b ? (int)(((long)b - a + step - 1) / step) : 0) : (a > b ? (int)(((long)a - b + (-(long)step) - 1) / (-(long)step)) : 0);
        unsigned char *z = (unsigned char *)malloc((size_t)cnt0 + 1); for (int k = 0; k < cnt0; k++) z[k] = (unsigned char)o.u.s->s[a + k * step];
        Value r = bytes_make(vm, z, (size_t)cnt0); free(z); return r;
    }
    if (step == 1) {
        if (a >= b) return isS ? V_str(vm->s_empty) : V_arr(arr_new(vm, 0));
        if (isS) return str_slice(vm, o.u.s, a, b);
        Arr *r = arr_new(vm, b - a);
        for (int i = a; i < b; i++) arr_push(vm, r, arr_at(o.u.a, i));
        return V_arr(r);
    }
    int cnt = step > 0 ? (a < b ? (int)(((long)b - a + step - 1) / step) : 0) : (a > b ? (int)(((long)a - b + (-(long)step) - 1) / (-(long)step)) : 0);
    if (isS) {
        if (cnt == 0) return V_str(vm->s_empty);
        SB sb; sb_init(vm, &sb);
        Str *ss = o.u.s;
        if (str_ascii(ss)) { for (int k = 0; k < cnt; k++) sb_add(&sb, ss->s + a + k * step, 1); }
        else {   /* UTF-8: сначала смещения символов (один проход), потом выбор */
            int *off = (int *)malloc(sizeof(int) * (size_t)(L + 1)); int pos = 0;
            for (int i = 0; i < L; i++) { off[i] = pos; pos += u8_len((unsigned char)ss->s[pos]); }
            off[L] = pos;
            for (int k = 0; k < cnt; k++) { int i = a + k * step; sb_add(&sb, ss->s + off[i], off[i + 1] - off[i]); }
            free(off);
        }
        return V_str(sb_str(&sb));
    }
    Arr *r = arr_new(vm, cnt > 0 ? cnt : 1);
    for (int k = 0; k < cnt; k++) arr_push(vm, r, arr_at(o.u.a, a + k * step));
    return V_arr(r);
}
static int ev_in(VM *vm, Value a, Value b, int line) {
    if (b.t == T_ARR) {
        Arr *r = b.u.a; int cnt = r->n;
        if (a.t == T_INT && r->kind == AK_INT) { const int64_t *q = (const int64_t *)r->raw; int64_t x = a.u.i; for (int i = 0; i < cnt; i++) if (q[i] == x) return 1; return 0; }
        if (!r->kind) {   /* обычный массив: целые и строки сравниваем сразу, остальное — общим сравнением */
            const Value *g = r->g;
            if (a.t == T_INT) { int64_t x = a.u.i; for (int i = 0; i < cnt; i++) { if (g[i].t == T_INT ? g[i].u.i == x : val_eq(g[i], a)) return 1; } return 0; }
            if (a.t == T_STR) { const Str *x = a.u.s; for (int i = 0; i < cnt; i++) { if (g[i].t == T_STR ? (g[i].u.s == x || (g[i].u.s->len == x->len && !memcmp(g[i].u.s->s, x->s, (size_t)x->len))) : val_eq(g[i], a)) return 1; } return 0; }
        }
        for (int i = 0; i < cnt; i++) if (val_eq(arr_at(r, i), a)) return 1;
        return 0;
    }
    if (b.t == T_STR) {
        if (a.t != T_STR) rt(vm, line, "`text has x` needs x to be a string, got %s", type_of(a));
        return mem_find(b.u.s->s, b.u.s->len, a.u.s->s, a.u.s->len) != NULL;
    }
    if (b.t == T_BYTES) {
        if (a.t == T_INT) return a.u.i >= 0 && a.u.i < 256 && memchr(b.u.s->s, (int)a.u.i, (size_t)b.u.s->len) != NULL;
        if (a.t != T_BYTES) rt(vm, line, "`bytes has x` needs x to be an int or bytes, got %s", type_of(a));
        if (a.u.s->len == 0) return 1;
        return mem_find(b.u.s->s, b.u.s->len, a.u.s->s, a.u.s->len) != NULL;
    }
    if (b.t == T_OBJ) return obj_find(b.u.o, key_str(vm, a)) >= 0;
    if (b.t == T_STREAM) {
        int known = 0; int r = range_contains(vm, b, a, &known);
        if (known) return r;
        Iter *it = iter_new(vm, b, line); Value y;
        while (iter_next(vm, it, &y)) if (val_eq(y, a)) return 1;
        return 0;
    }
    rt(vm, line, "\"has\" is not supported for %s", type_of(b));
    return 0;
}
static Value ev_is_expr(VM *vm, Node *n, Env *env) {
    for (int i = 0; i < n->n; i++) {
        Node *arm = n->list[i];
        if (arm->a) {
            Value r = evq(vm, arm->a, env);
            if (r.t != T_BOOL) rt(vm, arm->line, "is condition must be bool, got %s", type_of(r));
            if (!r.u.b) continue;
        }
        if (arm->flag) { Env *e = env_new(vm, env, 0); Value r = exec_block(vm, arm->list, arm->n, e); env_release(vm, e); return r; }
        return ev(vm, arm->b, env);
    }
    return V_none();
}
static Env *match_arm(VM *vm, Node *arm, Value subj, Env *env) {
    Env *aenv = env_new(vm, env, 0);
    env_def(vm, aenv, S(vm, "$subject"), subj, 0);
    int ok;
    if (arm->op == 2) ok = 1;
    else if (arm->op == 1) ok = match_pat(vm, arm->pat, subj, aenv, arm->line);
    else {
        Node *ex = arm->a;
        Var *tb = ex->type == N_IDENT ? env_find(env, ex->name, NULL) : NULL;
        if (tb && tb->v.t == T_TYPE) ok = has_type(subj, tb->v.u.td);
        else if (ex->type == N_IDENT && is_typename(ex->name->s)) ok = match_typename(ex->name->s, subj);
        else { Value r = ev(vm, ex, aenv); ok = r.t == T_BOOL ? r.u.b : val_eq(r, subj); }
    }
    if (ok && arm->c) {
        Value g = ev(vm, arm->c, aenv);
        if (g.t != T_BOOL) rt(vm, arm->line, "match: the condition after \"when\" must be a bool, got %s", type_of(g));
        ok = g.u.b;
    }
    if (!ok) { env_release(vm, aenv); return NULL; }
    return aenv;
}
static Value ev_match(VM *vm, Node *n, Env *env) {
    Value subj = ev(vm, n->a, env);
    for (int i = 0; i < n->n; i++) {
        Node *arm = n->list[i];
        Env *ae = match_arm(vm, arm, subj, env);
        if (!ae) continue;
        Value r = arm->flag ? exec_block(vm, arm->list, arm->n, ae) : ev(vm, arm->b, ae);
        env_release(vm, ae);
        return r;
    }
    return V_none();
}

/* итерация цикла ::: может освободить свою память: mk_push ставит отметку, mk_pop откатывает арену, если ничего не утекло */
static inline int mk_push(VM *vm) {
    if (vm->norewind || vm->nmk >= 8 || !vm->blocks) return 0;
    Mark *m = &vm->mk[vm->nmk++];
    m->blk = vm->blocks; m->used = vm->blocks->used; m->id = ++vm->iter_seq; m->esc = 0;
    vm->iter = m->id;
    return 1;
}
static void mk_pop_slow(VM *vm, int d);
static inline void mk_pop(VM *vm) {
    int d = --vm->nmk;
    Mark *m = &vm->mk[d];
    if (m->esc || !(vm->blocks == m->blk && m->blk->used == m->used)) mk_pop_slow(vm, d);
    vm->iter = d ? vm->mk[d - 1].id : 0;
}
__attribute__((noinline)) static void mk_pop_slow(VM *vm, int d) {
    Mark *m = &vm->mk[d];
    if (!m->esc && !(vm->blocks == m->blk && m->blk->used == m->used)) {
        vm->nmk = d + 1;                                   /* in_region смотрит на отметку d */
        Env **pp = &vm->freeenv;
        while (*pp) { if (in_region(vm, d, *pp)) *pp = (*pp)->parent; else pp = &(*pp)->parent; }
        vm->nmk = d;
        Block *mb = m->blk;
        while (vm->blocks != mb) {
            Block *b = vm->blocks; vm->blocks = b->next; vm->total -= b->cap;
            if (vm->poison) memset(b + 1, 0xDD, b->cap);
            free(b);
        }
        if (vm->poison) memset((char *)(mb + 1) + m->used, 0xDD, mb->used - m->used);
        mb->used = m->used;
        memset(vm->sbuf, 0, sizeof vm->sbuf);   /* буфер дозаписи мог лежать в освобождённой области */
    }
}
/* значение функции, вычисленное под отметкой итерации: большое число переносится, остальное указатели — итерация считается утёкшей */
static void mk_pop_keep(VM *vm, Value *keep) {
    int d = vm->nmk - 1; Mark *m = &vm->mk[d];
    if (is_ptr_val(*keep) && keep->t != T_BIG) m->esc = 1;
    if (!m->esc && keep->t == T_BIG && in_region(vm, d, keep->u.big)) {
        size_t sz = sizeof(Big) + sizeof(uint32_t) * (size_t)(keep->u.big->n + 1); void *t = malloc(sz); memcpy(t, keep->u.big, sz);
        mk_pop(vm);
        void *nb = amalloc(vm, sz); memcpy(nb, t, sz); free(t); keep->u.big = (Big *)nb;
        return;
    }
    mk_pop(vm);
}
/* свёртка под одной отметкой: после каждого шага значение переносится в начало области, мусор шага освобождается */
static void mk_cycle(VM *vm, Value *keep) {
    int d = vm->nmk - 1; Mark *m = &vm->mk[d];
    if (is_ptr_val(*keep) && keep->t != T_BIG) m->esc = 1;
    if (m->esc == 2) { m->blk = vm->blocks; m->used = vm->blocks->used; m->esc = 0; return; }
    if (m->esc) return;
    void *t = NULL; size_t sz = 0;
    if (keep->t == T_BIG && in_region(vm, d, keep->u.big)) { sz = sizeof(Big) + sizeof(uint32_t) * (size_t)(keep->u.big->n + 1); t = malloc(sz); memcpy(t, keep->u.big, sz); }
    mk_pop(vm); mk_push(vm);
    if (t) { void *nb = amalloc(vm, sz); memcpy(nb, t, sz); free(t); keep->u.big = (Big *)nb; }
}
/* то же для трёх значений (res, base, e в pow(a, b, mod)) */
static void mk_cycle3(VM *vm, Value *k1, Value *k2, Value *k3) {
    int d = vm->nmk - 1; Mark *m = &vm->mk[d];
    Value *ks[3] = { k1, k2, k3 }; void *t[3] = { NULL, NULL, NULL }; size_t sz[3] = { 0, 0, 0 };
    for (int i = 0; i < 3; i++) if (is_ptr_val(*ks[i]) && ks[i]->t != T_BIG) m->esc = 1;
    if (m->esc == 2) { m->blk = vm->blocks; m->used = vm->blocks->used; m->esc = 0; return; }
    if (m->esc) return;
    for (int i = 0; i < 3; i++) if (ks[i]->t == T_BIG && in_region(vm, d, ks[i]->u.big)) { sz[i] = sizeof(Big) + sizeof(uint32_t) * (size_t)(ks[i]->u.big->n + 1); t[i] = malloc(sz[i]); memcpy(t[i], ks[i]->u.big, sz[i]); }
    mk_pop(vm); mk_push(vm);
    for (int i = 0; i < 3; i++) if (t[i]) { void *nb = amalloc(vm, sz[i]); memcpy(nb, t[i], sz[i]); free(t[i]); ks[i]->u.big = (Big *)nb; }
}
static int only_task(VM *vm);   /* d2_sched.c */
static int jit_try(VM *vm, Clause *c, Env *fenv, Iter *it);
static Value ev_foreach_body(VM *vm, Node *n, Value src, Value f);
static int closed_loop_try(VM *vm, Clause *c, Env *fenv, Iter *it);
static Value ev_foreach(VM *vm, Node *n, Env *env) {
    Value src = n->a->type == N_CALL ? ev_call(vm, n->a, env) : ev(vm, n->a, env);
    Value f = ev(vm, n->b, env);
    if (!is_callable(f)) rtn(vm, n, "expected a function after ::, got %s", type_of(f));
    if (n->flag && src.t == T_STREAM && stream_stateful(src)) rtn(vm, n, "::par cannot be used on a stateful stream");
    if (n->flag && vm->wid == 0 && f.t == T_FN) {
        int anyasync = 0; for (int k = 0; k < f.u.fn->ncl; k++) if (f.u.fn->cl[k].async) anyasync = 1;
        if (!anyasync) {
            /* тело ::par не меняет ничего снаружи: окружения помечены владельцем, чужие только для чтения */
            int so = vm->own, st = tls_own; vm->own = 1000; tls_own = 1000;
            Value r = ev_foreach_body(vm, n, src, f);
            vm->own = so; tls_own = st;
            return r;
        }
    }
    return ev_foreach_body(vm, n, src, f);
}
static Value ev_foreach_body(VM *vm, Node *n, Value src, Value f) {
    if (n->op && src.t == T_OBJ) { /* пары (ключ, значение) */
        Obj *o = src.u.o;
        obj_norm(o);
        for (int i = 0; i < o->n; i++) { Value a[2]; a[0] = V_str(o->k[i]); a[1] = o->v[i]; vm->loopcall = !n->flag; Value rr = call_fn(vm, f, a, 2, n->flag, n->line, NULL); vm->loopcall = 0; drain_val(vm, rr, n->line); if (vm->ctl) { int c = vm->ctl; if (c == 3) break; vm->ctl = 0; if (c == 2) break; } }
        return V_none();
    }
    if (src.t == T_STREAM && watch_source(src)) return watch_register(vm, n, src, f);
    if (srv_is_stream(src) && !n->op) {   /* поток запросов сервера: ошибка в обработчике — ответ 500, сервер живёт */
        int sinl = f.t == T_FN && !f.u.fn->multi && !f.u.fn->target && f.u.fn->cl[0].async && !n->flag;
        srv_foreach(vm, f, n->line, sinl); return V_none();
    }
    Iter *it = iter_new(vm, src, n->line); Value x; int64_t idx = 0;
    if (n->flag && vm->wid == 0 && vm->nthreads > 1 && f.t == T_FN && !f.u.fn->target) {
        int anyasync = 0; for (int k = 0; k < f.u.fn->ncl; k++) if (f.u.fn->cl[k].async) anyasync = 1;
        if (!anyasync) {
            /* первая итерация идёт обычным путём и даёт оценку стоимости; остальные — на потоках, если игра стоит свеч */
            if (!iter_next(vm, it, &x)) return V_none();
            double t0 = now_us();
            if (n->op) { Value a[2]; a[0] = V_int(0); a[1] = x; call_fn(vm, f, a, 2, 1, n->line, NULL); }
            else { Value a[1]; a[0] = x; call_fn(vm, f, a, 1, 1, n->line, NULL); }
            double dt = now_us() - t0;
            if (vm->ctl) { int cc = vm->ctl; vm->ctl = 0; if (cc == 2) rtn(vm, n, "stop cannot be used in ::par"); }
            Arr *rest = arr_new(vm, 16); while (iter_next(vm, it, &x)) arr_push(vm, rest, x);
            if (rest->n >= 2 && dt * rest->n >= 300.0 && par_run(vm, f, rest, 1, n->op, n->line)) return V_none();
            for (int i = 0; i < rest->n; i++) {
                if (n->op) { Value a[2]; a[0] = V_int(1 + i); a[1] = arr_at(rest, i); call_fn(vm, f, a, 2, 1, n->line, NULL); }
                else { Value a[1]; a[0] = arr_at(rest, i); call_fn(vm, f, a, 1, 1, n->line, NULL); }
                if (vm->ctl) { int cc = vm->ctl; vm->ctl = 0; if (cc == 2) rtn(vm, n, "stop cannot be used in ::par"); }
            }
            return V_none();
        }
    }
    if (f.t == T_FN && !n->op && !n->flag && !f.u.fn->multi && !f.u.fn->target && !f.u.fn->cl[0].async) {
        Clause *c = &f.u.fn->cl[0];
        if (!c->simple) clause_classify(c);
#ifdef PRISM_VM_LOOPS   /* по замерам цикл в байткоде не быстрее специализированного дерева: по умолчанию выключено */
        if (c->simple == 1 && c->np == 1 && !c->vmstate && vm->wid == 0) vm_try_compile(vm, c, f.u.fn->env);
        if (c->simple == 1 && c->np == 1 && c->vmstate == 1 && VM_OK(c, 0)) {
            /* тело цикла скомпилировано в байткод: окружение на итерацию не нужно */
            if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
            int isr = it->kind == SK_RANGE; Env *fe = f.u.fn->env; struct VCode *vc = c->code;
            for (;;) {
                if (isr) {
                    if (it->done || (it->st > 0 ? (it->hasE && it->i >= it->e) : (it->hasE && it->i <= it->e))) break;
                    x = V_int(it->i);
                    if (__builtin_add_overflow(it->i, it->st, &it->i)) it->done = 1;
                } else if (!iter_next(vm, it, &x)) break;
                vm->inl = 0;
                int mk = mk_push(vm);
                vm_exec(vm, vc, fe, &x, 1, 0);
                if (mk) mk_pop(vm);
            }
            vm->depth--;
            return V_none();
        }
#endif
        if (c->simple == 1 && c->np == 1 && it->kind == SK_RANGE && closed_loop_try(vm, c, f.u.fn->env, it)) return V_none();
        if (c->simple == 1 && c->np == 1 && (it->kind == SK_RANGE || it->kind == SK_ARR || it->kind == SK_MAP || it->kind == SK_FILTER) && jit_try(vm, c, f.u.fn->env, it)) return V_none();
        if (c->simple == 1 && c->np == 1) {
            /* простое тело цикла: одно окружение на все итерации, пока в нём не создана замыкающая функция */
            if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
            Env *env = NULL; Str *pn = c->params[0]->name;
            int isr = it->kind == SK_RANGE, rec = 0;   /* rec: окружение захвачено замыканием — новое создаём уже внутри отметки итерации, чтобы оно освобождалось вместе с ней */
            for (;;) {
                if (isr) { /* диапазон: значения без вызова iter_next */
                    if (it->done || (it->st > 0 ? (it->hasE && it->i >= it->e) : (it->hasE && it->i <= it->e))) break;
                    x = V_int(it->i);
                    if (__builtin_add_overflow(it->i, it->st, &it->i)) it->done = 1;
                } else if (!iter_next(vm, it, &x)) break;
                int mk = 0, fresh = 0;
                if (!env && rec) { mk = mk_push(vm); fresh = mk; }
                if (!env) env = env_new(vm, f.u.fn->env, 0);
                Var *v0 = &env->vars[0];
                if (env->n > 1 || env->vars != env->inl) { for (int q = env->vars != env->inl ? 0 : 1; q < env->n; q++) env->vars[q].name->ep++; }
                if (env->vars != env->inl) { env->vars = env->inl; env->cap = 6; }
                v0 = &env->inl[0]; v0->name = pn; MARK_MUT(pn); v0->v = x; v0->mut = 1; v0->param = 1; v0->frozen = 0; v0->w = 0;
                env->n = 1; vm->inl = 0;
                if (!mk) mk = mk_push(vm);
                env->iter = vm->iter;
                vm->loopcall = 1; { Value rr = run_clause(vm, c, env); if (rr.t == T_STREAM) drain_val(vm, rr, n->line); } vm->loopcall = 0;
                int cap = env->captured;
                if (mk) mk_pop(vm);
                if (cap || fresh) { env = NULL; rec = cap; }
                if (__builtin_expect(vm->ctl, 0)) { int cc = vm->ctl; if (cc == 3) break; vm->ctl = 0; if (cc == 2) break; }
                if (__builtin_expect(it->resume, 0)) {   /* JIT вышел из кода на одной итерации: она выполнена здесь, остаток снова пробуем в машинном коде */
                    it->resume = 0;
                    if ((isr || it->kind == SK_ARR) && jit_try(vm, c, f.u.fn->env, it)) break;
                }
            }
            if (env) env_release(vm, env);
            vm->depth--;
            return V_none();
        }
    }
    int inl = f.t == T_FN && !f.u.fn->multi && !f.u.fn->target && f.u.fn->cl[0].async && !n->flag; /* тело ::-цикла с ожиданием — часть цикла */
    while (iter_next(vm, it, &x)) {
        vm->inl = inl;
        int mk = (!inl || only_task(vm)) && !n->flag && f.t == T_FN ? mk_push(vm) : 0;
        vm->loopcall = !n->flag;
        Value rr;
        if (n->op) { Value a[2]; a[0] = V_int(idx++); a[1] = x; rr = call_fn(vm, f, a, 2, n->flag, n->line, NULL); }
        else { Value a[1]; a[0] = x; rr = call_fn(vm, f, a, 1, n->flag, n->line, NULL); }
        vm->loopcall = 0;
        drain_val(vm, rr, n->line);
        if (mk) mk_pop(vm);
        if (__builtin_expect(vm->ctl, 0)) { int cc = vm->ctl; if (cc == 3) break; vm->ctl = 0; if (cc == 2) break; }
    }
    return V_none();
}
static Value ev_as(VM *vm, Node *n, Env *env) {
    Value src = ev(vm, n->a, env);
    if (src.t == T_STREAM) src = stream_materialize(vm, src);
    if (src.t != T_ARR) rtn(vm, n, "\"as [...]\" requires an array of arrays, got %s", type_of(src));
    Arr *out = arr_new(vm, src.u.a->n);
    for (int i = 0; i < src.u.a->n; i++) {
        Value row = arr_at(src.u.a, i);
        if (row.t != T_ARR) rtn(vm, n, "row %d must be an array, got %s", i + 1, type_of(row));
        if (row.u.a->n != n->n) {
            SB sb; sb_init(vm, &sb);
            for (int j = 0; j < n->n; j++) { if (j) sb_cs(&sb, ", "); sb_cs(&sb, n->names[j]->s); }
            rtn(vm, n, "row %d has %d values, schema has %d (%s)", i + 1, row.u.a->n, n->n, sb.b ? sb.b : "");
        }
        Obj *o = obj_new(vm);
        for (int j = 0; j < n->n; j++) obj_set(vm, o, n->names[j], arr_at(row.u.a, j));
        arr_push(vm, out, V_obj(o));
    }
    return V_arr(out);
}

static void callee_text(SB *sb, Node *c) {
    if (c->type == N_IDENT) { sb_cs(sb, "\""); sb_cs(sb, c->name->s); sb_cs(sb, "\""); return; }
    if (c->type == N_MEMBER) {
        sb_cs(sb, "\"");
        Node *o = c->a;
        if (o->type == N_IDENT) sb_cs(sb, o->name->s);
        else if (o->type == N_MEMBER && o->a->type == N_IDENT) { sb_cs(sb, o->a->name->s); sb_cs(sb, "."); sb_cs(sb, o->name->s); }
        else sb_cs(sb, "\xE2\x80\xA6");
        sb_cs(sb, "."); sb_cs(sb, c->name->s); sb_cs(sb, "\""); return;
    }
    sb_cs(sb, "the expression");
}
static void err_not_callable(VM *vm, Node *callee, int line, Value f) {
    SB sb; sb_init(vm, &sb);
    callee_text(&sb, callee);
    char buf[160]; snprintf(buf, sizeof buf, "%s", sb.b ? sb.b : "the expression");
    SB rb; sb_init(vm, &rb); repr_to(&rb, f, 0);
    if (f.t == T_NONE) rt(vm, line, "cannot call %s: it is none, not a function (variable or member is not defined, or holds none)", buf);
    rt(vm, line, "cannot call %s: it is %s %s, not a function", buf, type_of(f), rb.b ? rb.b : "");
}
/* ---------------------------------------------------------------- вызовы с именованными аргументами */
static Value call_named(VM *vm, Value fv, Value *pos, int npos, Str **nn, Value *nv, int nnamed, int line) {
    if (fv.t == T_TYPE) {
        TypeDef *td = fv.u.td; int cnt = td->n; Value full[64]; char set[64];
        if (cnt > 64) rt(vm, line, "%s has too many fields", td->name->s);
        memset(set, 0, sizeof set);
        for (int k = 0; k < nnamed; k++) {
            int j = -1; for (int i = 0; i < cnt; i++) if (!strcmp(td->fields[i]->s, nn[k]->s)) { j = i; break; }
            if (j < 0) rt(vm, line, "%s has no field \"%s\"", td->name->s, nn[k]->s);
            if (set[j]) rt(vm, line, "argument \"%s\" is given twice", nn[k]->s);
            full[j] = nv[k]; set[j] = 1;
        }
        int p = 0; for (int j = 0; j < cnt; j++) if (!set[j] && p < npos) { full[j] = pos[p++]; set[j] = 1; }
        if (p < npos) rt(vm, line, "%s takes at most %d arguments, got %d", td->name->s, cnt, npos + nnamed);
        int last = -1; for (int j = 0; j < cnt; j++) if (set[j]) last = j;
        for (int j = 0; j <= last; j++) if (!set[j]) {
            if (td->defs[j]) full[j] = ev(vm, td->defs[j], td->env);
            else rt(vm, line, "missing argument \"%s\" in %s", td->fields[j]->s, td->name->s);
        }
        return construct(vm, td, full, last + 1, line);
    }
    if (fv.t == T_NAT) rt(vm, line, "named arguments are not supported for built-in functions");
    if (fv.t != T_FN || fv.u.fn->target) rt(vm, line, "named arguments are supported only for functions declared in the program");
    Fn *f = fv.u.fn; char why[200]; why[0] = 0;
    for (int ci = 0; ci < f->ncl; ci++) {
        Clause *c = &f->cl[ci]; if (c->synth) continue;
        int np = c->np; if (np > 64) continue;
        Value full[64]; char set[64]; memset(set, 0, (size_t)np + 1);
        int ok = 1;
        for (int k = 0; k < nnamed && ok; k++) {
            int j = -1; for (int i = 0; i < np; i++) { Str *pn = patName(c->params[i]); if (pn && !strcmp(pn->s, nn[k]->s)) { j = i; break; } }
            if (j < 0) { snprintf(why, sizeof why, "unknown argument \"%s\"", nn[k]->s); ok = 0; }
            else if (set[j]) { snprintf(why, sizeof why, "argument \"%s\" is given twice", nn[k]->s); ok = 0; }
            else { full[j] = nv[k]; set[j] = 1; }
        }
        if (!ok) continue;
        int p = 0; for (int j = 0; j < np; j++) if (!set[j] && p < npos) { full[j] = pos[p++]; set[j] = 1; }
        if (p < npos) { snprintf(why, sizeof why, "too many arguments: the function takes %d, got %d", np, npos + nnamed); continue; }
        Env *de = NULL;
        for (int j = 0; j < np && ok; j++) if (!set[j]) {
            Str *pn = patName(c->params[j]);
            if (!c->defs || !c->defs[j]) { snprintf(why, sizeof why, "missing argument%s%s", pn ? " " : "", pn ? pn->s : ""); ok = 0; break; }
            if (!de) { de = env_new(vm, f->env, 0); for (int i = 0; i < np; i++) { Str *q = patName(c->params[i]); if (set[i] && q) env_def(vm, de, q, full[i], 1); } }
            Value dv = ev(vm, c->defs[j], de); full[j] = dv; set[j] = 1; if (pn) env_def(vm, de, pn, dv, 1);
        }
        if (!ok) continue;
        return call_fn(vm, fv, full, np, 0, line, NULL);
    }
    rt(vm, line, "%s", why[0] ? why : "no function clause matches these arguments");
    return V_none();
}
static Value ev_ncall(VM *vm, Node *n, Env *env) {
    Value f = ev(vm, n->a, env);
    Value pos[64], nv[64]; Str *nn[64]; int npos = 0, nnamed = 0;
    for (int i = 0; i < n->n; i++) {
        Str *an = n->names[i];
        if (!an) { if (npos >= 64) rtn(vm, n, "too many arguments"); pos[npos++] = ev(vm, n->list[i], env); continue; }
        if (!strcmp(an->s, "...")) {
            Value v = ev(vm, n->list[i], env);
            if (v.t == T_ARR) { for (int j = 0; j < v.u.a->n; j++) { if (npos >= 64) rtn(vm, n, "too many arguments"); pos[npos++] = arr_at(v.u.a, j); } }
            else if (v.t == T_OBJ) { Obj *o = v.u.o; for (int j = 0; j < o->n; j++) { if (nnamed >= 64) rtn(vm, n, "too many arguments"); nn[nnamed] = o->k[j]; nv[nnamed++] = o->v[j]; } }
            else rtn(vm, n, "... in a call needs an array or an object, got %s", type_of(v));
            continue;
        }
        if (nnamed >= 64) rtn(vm, n, "too many arguments");
        nn[nnamed] = an; nv[nnamed++] = ev(vm, n->list[i], env);
    }
    SETLN(vm, n);
    if (f.t != T_FN && f.t != T_NAT && f.t != T_TYPE) err_not_callable(vm, n->a, n->line, f);
    if (!nnamed) return call_fn(vm, f, pos, npos, 0, n->line, NULL);
    return call_named(vm, f, pos, npos, nn, nv, nnamed, n->line);
}

/* o.f(args), где f — пользовательская функция в поле объекта: внутри f доступно `this` (сам объект) */
static Value bind_this(VM *vm, Value f, Value recv) {
    Fn *fn = f.u.fn;
    if (fn->target || fn->mname) return f;
    Fn *f2 = (Fn *)amalloc(vm, sizeof(Fn)); *f2 = *fn;
    Env *e2 = env_new(vm, fn->env, 0);
    Var *x = &e2->inl[0]; x->name = S(vm, "this"); MARK_MUT(x->name); x->v = recv; x->mut = 1; x->param = 0; x->frozen = 0; x->w = 0;
    e2->n = 1; f2->env = e2;
    Value r = f; r.u.fn = f2; return r;
}
static Value ev_call(VM *vm, Node *n, Env *env) {
    if (n->pure == 1 && n->a->type == N_IDENT && n->n <= 6) {   /* быстрый путь: f(выражения) — простая функция из одной ветки без асинхронности */
        Var *b = env_find_c(env, n->a);
        if (b && b->v.t == T_FN) {
            Fn *fn = b->v.u.fn; Clause *c = &fn->cl[0];
            if ((!fn->multi || fn->onlysyn) && !fn->target && c->simple == 1 && !c->async && c->np == n->n) {
                int np = c->np; Value av[6];
                for (int i = 0; i < np; i++) av[i] = evq(vm, n->list[i], env);
                SETLN(vm, n); vm->inl = 0;
                if (c->mstate != 2 && vm->wid == 0 && memo_ok(vm, c, fn)) return memo_call(vm, c, fn, av, np);
                if (!c->vmstate && vm->wid == 0) vm_try_compile(vm, c, fn->env);
                if (c->vmstate == 1 && VM_OK(c, 0)) {
                    if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
                    Value r = vm_exec(vm, c->code, fn->env, av, np, 0);
                    vm->depth--;
                    return r;
                }
                if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
                Env *e2 = env_new(vm, fn->env, 0);
                for (int i = 0; i < np; i++) { Var *x = &e2->inl[i]; x->name = c->params[i]->name; MARK_MUT(x->name); x->v = av[i]; x->mut = 1; x->param = 1; x->frozen = 0; x->w = 0; }
                e2->n = np;
                Value result = run_clause(vm, c, e2);
                env_release(vm, e2);
                vm->depth--;
                return result;
            }
        }
    }
    Value f; Value *args; int na = n->n;
    Value stackargs[8];
    args = na <= 8 ? stackargs : (Value *)amalloc(vm, sizeof(Value) * (size_t)na);
    if (n->a->type == N_MEMBER) {
        Node *m = n->a;
        if (__builtin_expect(m->name->len == 5 && !memcmp(m->name->s, "guard", 5) && na == 1, 0)) { Value wv; if (watch_guard(vm, n, env, &wv)) return wv; }
        Value recv = m->a->type == N_CALL ? ev_call(vm, m->a, env) : ev(vm, m->a, env);
        if (m->flag && recv.t == T_NONE) return V_none();
        for (int i = 0; i < na; i++) args[i] = evq(vm, n->list[i], env);
        SETLN(vm, n);
        int found = 0;
        vm->rtcol = m->col; vm->rtline = n->line;
        Value r = call_method_vis(vm, recv, m->name, args, na, m, env, n->line, &found);
        vm->rtcol = -1;
        if (found) return r;
        f = get_member(vm, recv, m->name, m, env);
        if (recv.t == T_OBJ && f.t == T_FN) f = bind_this(vm, f, recv);
    } else {
        f = ev(vm, n->a, env);
        for (int i = 0; i < na; i++) args[i] = evq(vm, n->list[i], env);
    }
    SETLN(vm, n);
    int muts[16]; int *mp = NULL;
    if (f.t == T_FN && na <= 16) {
        if (!n->pure) { int pu = 1; for (int i = 0; i < na; i++) if (root_ident(n->list[i])) pu = 0; __atomic_store_n(&n->pure, pu ? 1 : 2, __ATOMIC_RELAXED); }
        if (n->pure == 2) { for (int i = 0; i < na; i++) muts[i] = is_mut_path(vm, n->list[i], env); mp = muts; }
    }
    if (f.t != T_FN && f.t != T_NAT && f.t != T_TYPE) err_not_callable(vm, n->a, n->line, f);
    if (f.t == T_NAT) { vm->rtcol = n->col; vm->rtline = n->line; Value nr = call_fn(vm, f, args, na, 0, n->line, mp); vm->rtcol = -1; return nr; }
    return call_fn(vm, f, args, na, 0, n->line, mp);
}

static inline Value evq(VM *vm, Node *n, Env *env) {
    switch (n->type) {
        case N_INT: case N_STR: case N_BOOL: return n->v;
        case N_IDENT: { Var *b = env_find_c(env, n); if (b) return b->v; break; }
    }
    return ev(vm, n, env);
}
static Value ev_slow(VM *vm, Node *n, Env *env);
static Value ev_is_expr(VM *vm, Node *n, Env *env);
static Value ev_assign(VM *vm, Node *n, Env *env);

/* ---------------------------------------------------------------- специализированные вычислители узлов */
static Value ev_select(VM *vm, Node *n, Env *env);
static inline Value ev(VM *vm, Node *n, Env *env) {
    Value (*f)(VM *, Node *, Env *) = n->fn;
    return f ? f(vm, n, env) : ev_select(vm, n, env);
}
static Value ev_k(VM *vm, Node *n, Env *env) { (void)vm; (void)env; return n->v; }
static Value ev_id(VM *vm, Node *n, Env *env) { Var *b = env_find_c(env, n); if (b) return b->v; return ev_slow(vm, n, env); }
static Value ev_bin_rest(VM *vm, Node *n, Value a, Value b) {
    int ta = a.t, tb = b.t;
    if ((ta == T_FLT && (tb == T_FLT || tb == T_INT)) || (ta == T_INT && tb == T_FLT)) {
        double x, y; int ok = 1;
        if (ta == T_FLT) x = a.u.f; else { ok = a.u.i > -9007199254740992LL && a.u.i < 9007199254740992LL; x = (double)a.u.i; }
        if (tb == T_FLT) y = b.u.f; else { ok = ok && b.u.i > -9007199254740992LL && b.u.i < 9007199254740992LL; y = (double)b.u.i; }
        if (ok) switch (n->op) {
            case OP_ADD: return V_flt(x + y);
            case OP_SUB: return V_flt(x - y);
            case OP_MUL: return V_flt(x * y);
            case OP_LT: return V_bool(x < y);
            case OP_GT: return V_bool(x > y);
            case OP_LE: return V_bool(x <= y);
            case OP_GE: return V_bool(x >= y);
            case OP_EQ: return V_bool(x == y);
            case OP_NE: return V_bool(x != y);
            case OP_DIV: if (vm->prec == 0 && y != 0) return V_flt(x / y); break;
            case OP_MOD: if (y != 0) { double r = fmod(x, y); if (r != 0 && ((r < 0) != (y < 0))) r += y; return V_flt(r); } break;
        }
    }
    { vm->rtcol = n->col; Value br = binop(vm, n->op, a, b, n->line); vm->rtcol = -1; return br; }
}
#define BIN_FN(NAME, FAST) \
static Value NAME(VM *vm, Node *n, Env *env) { \
    Value a = evq(vm, n->a, env), b = evq(vm, n->b, env); \
    if (a.t == T_INT && b.t == T_INT) { int64_t x = a.u.i, y = b.u.i, r; (void)r; FAST } \
    return ev_bin_rest(vm, n, a, b); \
} \
static Value NAME##_c(VM *vm, Node *n, Env *env) { /* правый операнд — целая константа */ \
    Value a = evq(vm, n->a, env); \
    if (a.t == T_INT) { int64_t x = a.u.i, y = n->b->v.u.i, r; (void)r; FAST } \
    return ev_bin_rest(vm, n, a, n->b->v); \
}
BIN_FN(ev_add, if (!__builtin_add_overflow(x, y, &r)) return V_int(r);)
BIN_FN(ev_sub, if (!__builtin_sub_overflow(x, y, &r)) return V_int(r);)
BIN_FN(ev_mul, if (!__builtin_mul_overflow(x, y, &r)) return V_int(r);)
BIN_FN(ev_mod, if (y > 0) { r = x % y; if (r < 0) r += y; return V_int(r); })
BIN_FN(ev_div, if (y != 0 && vm->prec == 0) return V_flt((double)x / (double)y);)
BIN_FN(ev_eq, return V_bool(x == y);)
BIN_FN(ev_ne, return V_bool(x != y);)
BIN_FN(ev_lt, return V_bool(x < y);)
BIN_FN(ev_gt, return V_bool(x > y);)
BIN_FN(ev_le, return V_bool(x <= y);)
BIN_FN(ev_ge, return V_bool(x >= y);)
static Value ev_andor(VM *vm, Node *n, Env *env) {
    int isand = n->op == OP_AND;
    Value a = ev(vm, n->a, env);
    if (a.t != T_BOOL) rtn(vm, n, "%s requires bool on the left, got %s", isand ? "and" : "or", type_of(a));
    if (isand ? !a.u.b : a.u.b) return a;
    Value b = ev(vm, n->b, env);
    if (b.t != T_BOOL) rtn(vm, n, "%s requires bool on the right, got %s", isand ? "and" : "or", type_of(b));
    return b;
}
static Value ev_asgn(VM *vm, Node *n, Env *env) { return ev_assign(vm, n, env); }
static Value ev_callx(VM *vm, Node *n, Env *env) { Value r = ev_call(vm, n, env); if (r.t == T_STREAM && stream_arrchain(r)) return stream_materialize(vm, r); return r; }
static Value ev_isx(VM *vm, Node *n, Env *env) { return ev_is_expr(vm, n, env); }
static Value ev_generic(VM *vm, Node *n, Env *env);
static Value ev_idx(VM *vm, Node *n, Env *env) {   /* a[i]: массив и int без обхода общего ev_slow */
    Value o = evq(vm, n->a, env); Value i = evq(vm, n->b, env);
    if (o.t == T_ARR && i.t == T_INT) {
        int64_t k = i.u.i, L = o.u.a->n; if (k < 0) k += L;
        return (uint64_t)k < (uint64_t)L ? arr_at(o.u.a, k) : V_none();
    }
    vm->rtcol = n->col; { Value ir = ev_index(vm, o, i, n->line); vm->rtcol = -1; return ir; }
}
static Value auto_nat(VM *vm, Value v, int line) {
    if (v.t != T_NAT) return v;
    const char *nm = NATNAMES[v.u.nat]; if (!nm) return v;
    static const char *const z[] = { "time.program", "time.time", "time.world", "time.now", "time.date", "line", "lines", "words", "ints", "req.int", "req.word", NULL };
    for (int i = 0; z[i]; i++) if (!strcmp(nm, z[i])) return call_fn(vm, v, NULL, 0, 0, line, NULL);
    return v;
}
static Value ev_mem(VM *vm, Node *n, Env *env) {   /* o.name: поле объекта без вызова get_member */
    if (__builtin_expect(n->name->len == 5 && !memcmp(n->name->s, "diffs", 5), 0)) { Value wv; if (watch_changes(vm, n, env, &wv)) return wv; }
    Value o = evq(vm, n->a, env);
    if (o.t == T_OBJ) { int j = obj_find(o.u.o, n->name); return j >= 0 ? auto_nat(vm, o.u.o->v[j], n->line) : get_member(vm, o, n->name, n, env); }
    if (n->flag && o.t == T_NONE) return V_none();
    return get_member(vm, o, n->name, n, env);
}
static Value ev_select(VM *vm, Node *n, Env *env) {
    Value (*f)(VM *, Node *, Env *) = ev_generic;
    switch (n->type) {
        case N_INT: case N_STR: case N_BOOL: f = ev_k; break;
        case N_FLT: f = ev_flt; break;
        case N_IDENT: f = ev_id; break;
        case N_ASSIGN: f = ev_asgn; break;
        case N_CALL: f = ev_callx; break;
        case N_IS: f = ev_isx; break;
        case N_INDEX: f = ev_idx; break;
        case N_MEMBER: f = ev_mem; break;
        case N_BIN: {
            if (n->fold) break;
            if (n->op == OP_AND || n->op == OP_OR) { f = ev_andor; break; }
            if (n->op > OP_GE && n->op != OP_DIV) break;
            int c = n->b->type == N_INT;
            switch (n->op) {
#define PICK(OP, F) case OP: f = c ? F##_c : F; break;
                PICK(OP_DIV, ev_div) PICK(OP_ADD, ev_add) PICK(OP_SUB, ev_sub) PICK(OP_MUL, ev_mul) PICK(OP_MOD, ev_mod)
                PICK(OP_EQ, ev_eq) PICK(OP_NE, ev_ne) PICK(OP_LT, ev_lt) PICK(OP_GT, ev_gt) PICK(OP_LE, ev_le) PICK(OP_GE, ev_ge)
#undef PICK
            }
            break;
        }
    }
    __atomic_store_n(&n->fn, f, __ATOMIC_RELAXED);
    return f(vm, n, env);
}
static Value ev_generic(VM *vm, Node *n, Env *env) {
    switch (n->type) {
        case N_INT: case N_STR: case N_BOOL: return n->v;
        case N_IDENT: { Var *b = env_find_c(env, n); if (b) return b->v; break; }
        case N_BIN: {
            int op = n->op;
            if (n->fold || op > OP_GE) break;
            Value a = evq(vm, n->a, env); Value b = evq(vm, n->b, env);
            if (a.t == T_INT && b.t == T_INT) {
                int64_t x = a.u.i, y = b.u.i, r;
                switch (op) {
                    case OP_ADD: if (!__builtin_add_overflow(x, y, &r)) return V_int(r); break;
                    case OP_SUB: if (!__builtin_sub_overflow(x, y, &r)) return V_int(r); break;
                    case OP_MUL: if (!__builtin_mul_overflow(x, y, &r)) return V_int(r); break;
                    case OP_MOD: if (y > 0) { r = x % y; if (r < 0) r += y; return V_int(r); } break;
                    case OP_EQ: return V_bool(x == y);
                    case OP_NE: return V_bool(x != y);
                    case OP_LT: return V_bool(x < y);
                    case OP_GT: return V_bool(x > y);
                    case OP_LE: return V_bool(x <= y);
                    case OP_GE: return V_bool(x >= y);
                }
            }
            else if (a.t == T_FLT && (b.t == T_FLT || b.t == T_INT)) {
                double x = a.u.f, y = b.t == T_FLT ? b.u.f : (double)b.u.i;
                if (b.t == T_FLT || (b.u.i > -9007199254740992LL && b.u.i < 9007199254740992LL)) switch (op) {
                    case OP_ADD: return V_flt(x + y);
                    case OP_SUB: return V_flt(x - y);
                    case OP_MUL: return V_flt(x * y);
                    case OP_LT: return V_bool(x < y);
                    case OP_GT: return V_bool(x > y);
                    case OP_LE: return V_bool(x <= y);
                    case OP_GE: return V_bool(x >= y);
                }
            }
            return binop(vm, op, a, b, n->line);
        }
        case N_CALL: { Value r = ev_call(vm, n, env); if (r.t == T_STREAM && stream_arrchain(r)) return stream_materialize(vm, r); return r; }
        case N_IS: return ev_is_expr(vm, n, env);
        case N_ASSIGN: return ev_assign(vm, n, env);
    }
    return ev_slow(vm, n, env);
}
__attribute__((noinline)) static Value ev_slow(VM *vm, Node *n, Env *env) {
    switch (n->type) {
        case N_INT: case N_STR: case N_BOOL: return n->v;
        case N_NONE: return V_none();
        case N_CTL: vm->ctl = n->flag; vm->ctlline = n->line; return V_none();
        case N_RETURN: return do_return(vm, n, env);
        case N_TRY: {
            Value v = ev(vm, n->a, env);
            if (vm->ctl || v.t != T_ERR) return v;
            if (vm->tryscope <= 0) rtn(vm, n, "%s", v.u.s->s);   /* вне функции ошибка не поймана */
            vm->tryv = v; vm->trythrow = 1;
            longjmp(*vm->jbp, 1);
        }
        case N_TRYSCOPE: {
            jmp_buf jb, *saved = vm->jbp;
            int sdepth = vm->depth, smax = vm->maxdepth, snmk = vm->nmk, siter = vm->iter, sfi = vm->fn_iter, scur = vm->curline;
            int sloop = vm->loopcall, sinl = vm->inl, sts = vm->tryscope;
            vm->jbp = &jb; vm->tryscope = sts + 1;
            if (setjmp(jb)) {
                vm->jbp = saved; vm->tryscope = sts;
                vm->depth = sdepth; vm->maxdepth = smax; vm->nmk = snmk; vm->iter = siter; vm->fn_iter = sfi; vm->curline = scur;
                vm->loopcall = sloop; vm->inl = sinl;
                if (vm->trythrow) { vm->trythrow = 0; vm->ctl = 0; return vm->tryv; }
                longjmp(*vm->jbp, 1);   /* настоящая ошибка — дальше */
            }
            Value r = ev(vm, n->a, env);
            vm->jbp = saved; vm->tryscope = sts;
            return r;
        }
        case N_IDENT: {
            Var *b = env_find_c(env, n);
            if (!b && is_method_name(n->name->s)) {   /* split без точки: если переменной нет — метод элемента, split(x) = x.split() */
                Fn *mf = (Fn *)amalloc(vm, sizeof(Fn));
                mf->name = n->name; mf->mname = n->name; mf->bline = n->line; mf->nb = -1;
                mf->target = (Value *)amalloc(vm, sizeof(Value)); *mf->target = V_none();
                Value mv = V_none(); mv.t = T_FN; mv.u.fn = mf; return mv;
            }
            if (!b) { { const char *nm = n->name->s; int pre = !strncmp(nm, "prefix ", 7), post = !strncmp(nm, "postfix ", 8); if (pre || post || !(isalpha((unsigned char)nm[0]) || nm[0] == '_' || (unsigned char)nm[0] >= 0x80)) rtn(vm, n, "%soperator \"%s\" is not declared", pre ? "prefix " : post ? "postfix " : "", pre ? nm + 7 : post ? nm + 8 : nm); } const char *sg = suggest_env(env, n->name->s, 0); if (sg) rtn(vm, n, "undefined variable \"%s\". Did you mean: \"%s\"?", n->name->s, sg); if (!strcmp(n->name->s, "where")) rtn(vm, n, "undefined variable \"where\" (there is no `where`: to filter write xs.keep(condition), e.g. xs.keep(<2))"); if (!strcmp(n->name->s, "select")) rtn(vm, n, "undefined variable \"select\" (there is no `select`: to transform write xs.map(f), e.g. xs.map(_ * 2))"); rtn(vm, n, "undefined variable \"%s\"", n->name->s); }
            return b->v;
        }
        case N_ARR: {
            Arr *a = arr_new(vm, n->n); Obj *mo = NULL;   /* [...a, ...b]: если все элементы — spread объектов, это слияние объектов (позже стоящие ключи побеждают) */
            for (int i = 0; i < n->n; i++) {
                Node *x = n->list[i];
                if (x->type == N_SPREAD) {
                    Value v = ev(vm, x->a, env), it;
                    if (v.t == T_OBJ) {
                        int all = 1; for (int j = 0; j < n->n; j++) if (n->list[j]->type != N_SPREAD) all = 0;
                        if (!all || a->n > 0) rtn(vm, n, "cannot mix an object spread with array elements; to merge objects write [...a, ...b], to add a field write [...a, key: value]");
                        if (!mo) mo = obj_new(vm);
                        for (int j = 0; j < v.u.o->n; j++) obj_set(vm, mo, v.u.o->k[j], v.u.o->v[j]);
                        continue;
                    }
                    if (mo) rtn(vm, n, "cannot mix an object spread with an array spread: [...a, ...b] needs all objects or all arrays");
                    iter_of(vm, v, &it, x->line);
                    for (int j = 0; j < it.u.a->n; j++) arr_push(vm, a, arr_at(it.u.a, j));
                } else arr_push(vm, a, ev(vm, x, env));
            }
            if (mo) return V_obj(mo);
            if (n->n == 0 && vm->wid == 0 && !a->kind) {   /* пустой [] — компактный (целые): первое же не-целое развернёт его; зато циклы с += доступны JIT */
                a->cap = a->cap > 0 ? a->cap : 4; a->raw = noscan(amalloc_nz(vm, sizeof(int64_t) * (size_t)a->cap)); a->kind = AK_INT;
            }
            return V_arr(a);
        }
        case N_OBJ: {
            Obj *o = obj_new(vm);
            for (int i = 0; i < n->n; i++) {
                Node *p = n->list[i];
                if (p->flag) {
                    Value v = ev(vm, p->a, env);
                    if (v.t != T_OBJ) rtn(vm, n, "spread into object requires an object, got %s", type_of(v));
                    for (int j = 0; j < v.u.o->n; j++) obj_set(vm, o, v.u.o->k[j], v.u.o->v[j]);
                } else obj_set(vm, o, p->name, ev(vm, p->a, env));
            }
            return V_obj(o);
        }
        case N_IFMT: {
            SB sb; sb_init(vm, &sb);
            for (int i = 0; i < n->n; i++) {
                Value v = ev(vm, n->list[i], env);
                Str *s = to_str(vm, v, 1); sb_add(&sb, s->s, s->len);
            }
            return V_str(sb_str(&sb));
        }
        case N_CHAIN: {
            Value prev = ev(vm, n->list[0], env);
            for (int i = 0; i < n->n - 1; i++) {
                Value cur = ev(vm, n->list[i + 1], env);
                if (!cmp_values(vm, n->ops[i], prev, cur, n->line)) return V_bool(0);
                prev = cur;
            }
            return V_bool(1);
        }
        case N_UN: {
            Value a = ev(vm, n->a, env);
            if (n->op == OP_NEG) {
                if (a.t == T_INT) { if (a.u.i == INT64_MIN) return big_norm(big_neg(vm, big_from_i64(vm, a.u.i))); return V_int(-a.u.i); }
                if (a.t == T_BIG) return big_norm(big_neg(vm, a.u.big));
                if (a.t == T_FLT) return V_flt(-a.u.f);
                if (a.t == T_DEC) return dec_neg(vm, a);
                rtn(vm, n, "unary - requires a number, got %s", type_of(a));
            }
            if (a.t != T_BOOL) rtn(vm, n, "not requires bool, got %s", type_of(a));
            return V_bool(!a.u.b);
        }
        case N_BIN: {
            int op = n->op;
            if (n->fold) {
                Value x = evq(vm, n->c, env); int64_t r;
                if (x.t == T_INT && !__builtin_add_overflow(x.u.i, n->v.u.i, &r)) return V_int(r);
                for (int i = 0; i < n->n; i++) x = binop(vm, n->ops[i], x, n->list[i]->v, n->line);
                return x;
            }
            if (op == OP_AND || op == OP_OR) {
                Value a = ev(vm, n->a, env);
                const char *nm = op == OP_AND ? "and" : "or";
                if (a.t != T_BOOL) rtn(vm, n, "%s requires bool on the left, got %s", nm, type_of(a));
                if (op == OP_AND ? !a.u.b : a.u.b) return a;
                Value b = ev(vm, n->b, env);
                if (b.t != T_BOOL) rtn(vm, n, "%s requires bool on the right, got %s", nm, type_of(b));
                return b;
            }
            if (op == OP_IS) {
                Value v = ev(vm, n->a, env);
                if (n->b->type != N_IDENT) rtn(vm, n, "expected a type name after is");
                Str *nm = n->b->name; Var *b = env_find(env, nm, NULL);
                if (b && b->v.t == T_TYPE) return V_bool(has_type(v, b->v.u.td));
                if (is_typename(nm->s)) return V_bool(match_typename(nm->s, v));
                rtn(vm, n, "unknown type \"%s\"", nm->s);
            }
            if (op == OP_HAS) { Value a = ev(vm, n->a, env); Value b = ev(vm, n->b, env); return V_bool(ev_in(vm, b, a, n->line)); }
            if (op == OP_IN) { Value a = ev(vm, n->a, env); Value b = ev(vm, n->b, env); return V_bool(ev_in(vm, a, b, n->line)); }
            if (op == OP_NC) { Value a = ev(vm, n->a, env); return (a.t == T_NONE || a.t == T_ERR) ? ev(vm, n->b, env) : a; }
            Value a = evq(vm, n->a, env); Value b = evq(vm, n->b, env);
            if (a.t == T_INT && b.t == T_INT) {
                int64_t x = a.u.i, y = b.u.i, r;
                switch (op) {
                    case OP_ADD: if (!__builtin_add_overflow(x, y, &r)) return V_int(r); break;
                    case OP_SUB: if (!__builtin_sub_overflow(x, y, &r)) return V_int(r); break;
                    case OP_MUL: if (!__builtin_mul_overflow(x, y, &r)) return V_int(r); break;
                    case OP_MOD: if (y > 0) { r = x % y; if (r < 0) r += y; return V_int(r); } break;
                    case OP_EQ: return V_bool(x == y);
                    case OP_NE: return V_bool(x != y);
                    case OP_LT: return V_bool(x < y);
                    case OP_GT: return V_bool(x > y);
                    case OP_LE: return V_bool(x <= y);
                    case OP_GE: return V_bool(x >= y);
                }
            }
            return binop(vm, op, a, b, n->line);
        }
        case N_LAMBDA: return mk_fn(vm, n->cl, n->ncl, env, NULL);
        case N_CALL: {
            Value r = ev_call(vm, n, env);
            if (r.t == T_STREAM && stream_arrchain(r)) return stream_materialize(vm, r);
            return r;
        }
        case N_MEMBER: {
            Value o = ev(vm, n->a, env);
            if (n->flag && o.t == T_NONE) return V_none();
            Value mv = get_member(vm, o, n->name, n, env);
            return o.t == T_OBJ ? auto_nat(vm, mv, n->line) : mv;
        }
        case N_INDEX: { Value o = evq(vm, n->a, env); Value i = evq(vm, n->b, env); return ev_index(vm, o, i, n->line); }
        case N_BLOCK: { Env *e = env_new(vm, env, 0); Value r = exec_block(vm, n->list, n->n, e); env_release(vm, e); if (vm->ctl == 3) { vm->ctl = 0; r = vm->retv; } return r; }
        case N_WHEN: {
            Value c = ev(vm, n->b, env);
            if (c.t != T_BOOL) rtn(vm, n, "when condition must be bool, got %s", type_of(c));
            if (!c.u.b) return V_none();
            Value f = ev(vm, n->a, env);
            if (!(f.t == T_FN || f.t == T_NAT)) rtn(vm, n, "when requires a callback function on the left, got %s", type_of(f));
            return call_fn(vm, f, NULL, 0, 0, n->line, NULL);
        }
        case N_BIND: {
            Value f = ev(vm, n->a, env);
            if (!(f.t == T_FN || f.t == T_NAT)) rtn(vm, n, "f:(...) requires a function, got %s", type_of(f));
            Fn *b = (Fn *)amalloc(vm, sizeof(Fn));
            b->nb = n->n; b->bline = n->line; b->bargs = (Value *)amalloc(vm, sizeof(Value) * (size_t)(n->n + 1));
            for (int i = 0; i < n->n; i++) b->bargs[i] = ev(vm, n->list[i], env);
            b->target = (Value *)amalloc(vm, sizeof(Value)); *b->target = f;
            Value v = V_none(); v.t = T_FN; v.u.fn = b; return v;
        }
        case N_AWAIT: { Value v = ev(vm, n->a, env); return await_value(vm, v, n->line); }
        case N_NCALL: return ev_ncall(vm, n, env);
        case N_SLICE: return ev_slice(vm, n, env);
        case N_MATCH: return ev_match(vm, n, env);
        case N_IS: return ev_is_expr(vm, n, env);
        case N_FOREACH: return ev_foreach(vm, n, env);
        case N_AS: return ev_as(vm, n, env);
        case N_ASSIGN: return ev_assign(vm, n, env);
        default: rtn(vm, n, "unknown node %d", n->type);
    }
    return V_none();
}
/* ===== d6_jit ===== */
#define malloc(n) gm_malloc(n)
#define calloc(a, b) gm_calloc(a, b)
#define realloc(p, n) gm_realloc(p, n)
#define free(p) gm_free(p)
/* ------------------------------------------------------------------------------------------------
   JIT для самых внутренних циклов `range(..):: i ...` с числовым телом.

   Тело цикла (AST) переводится в простой линейный код над «слотами» (int64: целые, double, логические) со строгим
   выводом типов. Переменные снаружи читаются в слоты при входе, а записанные — возвращаются в свои ячейки в конце
   каждой итерации. Всё, что может выйти за рамки быстрого пути (переполнение int, деление на ноль, индекс вне массива,
   другой тип переменной), — «деоптимизация»: итерация откатывается (ячейки ещё не тронуты, записи в массивы
   отменяются по журналу) и исполняется обычным интерпретатором, который выдаёт точный результат или ошибку.
   Исполняет код либо переносимый исполнитель на C (режим 1), либо машинный код (режим 2, если есть для платформы).
   ------------------------------------------------------------------------------------------------ */
enum { JT_I = 1, JT_F = 2, JT_B = 3, JT_C = 4 };   /* JT_C — код символа строки: только сравнение с литералом-символом */
enum { JO_CI, JO_CF, JO_MOV, JO_ADDI, JO_SUBI, JO_MULI, JO_MODI, JO_NEGI, JO_ADDF, JO_SUBF, JO_MULF, JO_DIVF, JO_NEGF,
       JO_I2F, JO_CMPI, JO_CMPF, JO_NOT, JO_XS, JO_RNGF, JO_F2I, JO_ROW, JO_NOP, JO_SQRT, JO_DIVI, JO_LDM, JO_ELV, JO_LEN, JO_JMP, JO_JT, JO_JF, JO_LBL, JO_LDEL, JO_STEL, JO_LDC, JO_STC, JO_CONT, JO_STOP, JO_CALLS, JO_RET, JO_MATH, JO_PUSH, JO_STREQ, JO_DEOPT };   /* CALLS d=результат, a=первый из imm подряд идущих слотов-аргументов; RET a — вернуть слот (только для функций целиком) */
#define JAK_STR 5   /* вид «массива» для строки только из ASCII: байты, элемент — код символа (JT_C) */
enum { JC_EQ, JC_NE, JC_LT, JC_GT, JC_LE, JC_GE };
#define JIT_MAXSL 400
#define JIT_MAXFV 24
#define JIT_MAXAR 16
#define JIT_MAXCODE 4000
typedef char jit_check_value_is_16_bytes[sizeof(Value) == 16 ? 1 : -1];   /* JO_ROW считает адрес строки как idx * 16 */
#define JIT_MAXG 12      /* вызываемые имена (подставляемые функции и встроенные) */
#define JIT_MAXINL 5     /* глубина подстановки */
#define JIT_MINTRIPS 32
#define JIT_LOGCAP 131072   /* записей журнала отката на итерацию внешнего цикла при вложенных циклах */
#define JIT_MAXNEST 3

typedef struct JI { uint8_t op, cc, ib, g; int d, a, b; int64_t imm; } JI;   /* g: для I2F — проверять |x| < 2^53 */
typedef struct JFV { Str *name, *fld; int ty, slot, written, wr, isarr, ak, aidx, src, rowk, spec, fresh, direct, oi, on; } JFV;   /* fresh: объект в переменной заменяется целиком (p := [..]); oi/on — номер поля и их число */   /* spec>0 — ячейка результата конвейера ctx->out[spec-1] */   /* rowk != 0: массив массивов, внутренние строки — компактные массивы этого вида */   /* src: 0 — окружение цикла, g+1 — окружение подставленной функции g */
typedef struct JBC { Env *e; unsigned gen, ep; Var *v; int cr, ok; } JBC;
typedef struct JKern {
    JI *code; int n, nslots, nlbl, *lblpos;
    JFV fv[JIT_MAXFV]; int nfv;
    Str *absent[8]; int absrc[8]; int nabs;
    Str *gname[JIT_MAXG]; Clause *gcl[JIT_MAXG]; int gsrc[JIT_MAXG], gnat[JIT_MAXG], ng; uint8_t gstg[JIT_MAXG];   /* gstg>0 — стадия конвейера номер gstg-1: функция берётся не по имени, а из цепочки */   /* вызываемые имена: должны при привязке находиться на тех же функциях */
    uint8_t apush[JIT_MAXAR]; int pipek;   /* apush[a]=1: в массив a пишется через += (JO_PUSH); pipek: ядро конвейера */
    int dline; const char *dname;   /* для --jit-dump: строка цикла и имя функции */
    int nrare, rline, rcline; const char *rwhy, *rfn; int64_t ndeopt, niters;   /* nrare: веток, которые выполняет только интерпретатор (JO_DEOPT) */
    int narr, nstore, nldc, iterk;   /* iterk: 0 — цикл по range, иначе вид массива, по которому идёт цикл (9 — массив строк-символов) */
    uint8_t *fuse;   /* fuse[i] = 1: CMPI в позиции i сливается со следующим JT/JF */
    int nest, logcap;   /* nest: в ядре есть вложенные циклы — журнал отката ограничен JIT_LOGCAP записями (переполнение — откат итерации) */
    int term;   /* терминал конвейера (JP_*), 0 — обычный цикл */
    int hascall;   /* есть вызовы libm: слоты только в сохраняемых регистрах/на стеке */
    int fn, np, rty, selfcalls, ncalls; uint8_t pty[8];   /* fn: ядро — целая рекурсивная функция (параметры — слоты 0..np-1, результат типа rty) */
    uint8_t sty[JIT_MAXSL];
    JBC bc[JIT_MAXG + 8 + JIT_MAXFV];   /* кэш поиска имён при привязке: то же окружение и та же эпоха имени — тот же результат */
    unsigned char *mc; size_t mclen; int mcstate;   /* машинный код (режим 2): mcstate 0 — не пробовали, 1 — есть, 2 — не вышло */
} JKern;
typedef struct JCtx {
    int64_t *cell[JIT_MAXFV];
    void *araw[JIT_MAXAR]; int64_t an[JIT_MAXAR]; int64_t acap[JIT_MAXAR];   /* acap — ёмкость буфера (для JO_PUSH) */
    int64_t start, end, step, deopt_i, why;   /* why=1: откат из-за нехватки ёмкости — вызывающий увеличивает буфер и входит снова */
    int64_t out[4];   /* результаты терминалов конвейера */
    void *aobj[JIT_MAXAR];   /* Arr *, к которому привязан массив (для JO_PUSH: длина и буфер возвращаются в Arr) */
    void *logbase, *logend;   /* журнал отката (в куче, на поток): ядро с записями берёт отсюда */
    int64_t savsp, err, stklim, depth, budget;   /* только для функций: savsp — стек при входе (для выхода из глубины), err — отказ, stklim — нижняя граница стека, depth/budget — учёт глубины в исполнителе на C */
} JCtx;

/* ---------------------------------------------------------------- компилятор */
/* ty==12: const-псевдоним строки массива строк (w = words[i]); slot = индекс «массива» с указателем и длиной строки */
typedef struct JScope { Str *name; int slot, ty, mut; Str *an; Env *ae; int asrc; } JScope;   /* ty==10: параметр — массив вызывающего (slot = индекс в k->fv; an/ae/asrc — исходное имя, окружение и источник для проверки записи) */
typedef struct JC {
    VM *vm; Env *fenv; JKern *k; Str *pname;
    int ok; const char *why;
    int line, why_line; const char *fname, *why_fn;   /* для --jit-why */
    uint8_t sty[JIT_MAXSL];
    JScope sc[64]; int nsc;
    int carr[8][4], ncarr;   /* константные строки литерального массива при развороте цикла: слоты элементов */
    int lend, lstop, nloop, inlloop[8];
    Clause *root; int rty, selfcalls;   /* компилируется целая функция root; её результат имеет тип rty */
    int src, inl, scbase, retslot, retlbl;   /* подстановка функций */
    Clause *stk[JIT_MAXINL]; int nstk;
    int novalok, callnv;   /* novalok: вызов стоит в позиции оператора — значение функции не нужно */
    JScope alv[8]; int hasal[8];   /* массивы-аргументы вызова, передаваемые в jc_inline */
    uint8_t ischv[JIT_MAXSL];   /* слот JT_C — элемент цикла по символам строки: -1 для многобайтного символа (ord откатывает итерацию) */
    uint8_t isasc[JIT_MAXSL];   /* слот JT_C — результат s[i] по ASCII-строке: код 0..127, можно сравнивать между собой */
    uint8_t isc[JIT_MAXSL];   /* слот JT_C — литерал-символ */
    struct { int out, idx, row; } rc[8]; int nrc;   /* уже вычисленные JO_ROW: (массив, индекс) → строка; сбрасывается меткой и записью в индекс */
} JC;

static void jc_fail(JC *c, const char *why) { if (c->ok) { c->ok = 0; c->why = why; c->why_line = c->line; c->why_fn = c->fname; } }
static int jc_slot(JC *c, int ty) {
    if (c->k->nslots >= JIT_MAXSL) { jc_fail(c, "too many slots"); return 0; }
    c->sty[c->k->nslots] = (uint8_t)ty; return c->k->nslots++;
}
static void jc_emit(JC *c, int op, int d, int a, int b, int64_t imm, int cc, int ib, int g) {
    if (c->k->n >= JIT_MAXCODE) { jc_fail(c, "body too large"); return; }
    if (op == JO_LBL) c->nrc = 0;
    else if (op != JO_JMP && op != JO_JT && op != JO_JF && op != JO_STEL && op != JO_PUSH && op != JO_STC && op != JO_ROW && op != JO_CONT && op != JO_STOP && op != JO_DEOPT)
        for (int q = 0; q < c->nrc; q++) if (c->rc[q].idx == d) c->rc[q--] = c->rc[--c->nrc];
    JI *i = &c->k->code[c->k->n++]; i->op = (uint8_t)op; i->d = d; i->a = a; i->b = b; i->imm = imm; i->cc = (uint8_t)cc; i->ib = (uint8_t)ib; i->g = (uint8_t)g;
}
static int jc_label(JC *c) { return c->k->nlbl++; }
static void jc_lbl(JC *c, int l) { jc_emit(c, JO_LBL, l, 0, 0, 0, 0, 0, 0); }

#define JIT_FMOD 9   /* номер fmod в JIT_MATH */
static int ak_ty(int ak) { return ak == JAK_STR ? JT_C : ak == AK_BOOL ? JT_B : ak == AK_INT ? JT_I : JT_F; }
static int vt_ty(VT t) { return t == T_INT ? JT_I : t == T_FLT ? JT_F : t == T_BOOL ? JT_B : 0; }

/* свободная переменная: из окружения замыкания. wr — её будут записывать. Возвращает индекс в k->fv или -1 */
static int jc_free2(JC *c, Str *name, Str *fld, int wr) {
    JKern *k = c->k; int idx = -1;
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].name == name && k->fv[i].fld == fld && k->fv[i].src == c->src) idx = i;
    int cr = 0; Var *v = env_find_o(c->fenv, name, &cr, c->vm->own);
    if (idx < 0) {
        if (!v) return -1;
        if (k->nfv >= JIT_MAXFV) { jc_fail(c, "too many outer variables"); return -1; }
        JFV *f = &k->fv[k->nfv]; memset(f, 0, sizeof *f); f->name = name; f->fld = fld; f->src = c->src;
        Value cur = v->v;
        if (fld) {   /* поле объекта в свободной переменной: ведёт себя как переменная (ячейка — само поле) */
            if (v->v.t != T_OBJ) { jc_fail(c, "member of a non-object"); return -1; }
            int fj = obj_find(v->v.u.o, fld); if (fj < 0) { jc_fail(c, "no such field"); return -1; }
            cur = v->v.u.o->v[fj];
        }
        if (cur.t == T_ARR) {
            Arr *oa = cur.u.a;
            if (!oa->kind) { if (!arr_try_compact(c->vm, oa) && oa->n > 0 && oa->g[0].t == T_ARR) for (int q = 0; q < oa->n && oa->g[q].t == T_ARR; q++) arr_try_compact(c->vm, oa->g[q].u.a); }
            int strrows = !oa->kind && oa->n > 0 && oa->g[0].t == T_STR && str_ascii(oa->g[0].u.s);   /* массив ASCII-строк: g[y][x] */
            if (!oa->kind && !strrows && !(oa->n > 0 && oa->g[0].t == T_ARR && oa->g[0].u.a->kind)) { jc_fail(c, "outer array is not compact"); return -1; }
            if (k->narr >= JIT_MAXAR) { jc_fail(c, "too many arrays"); return -1; }
            f->isarr = 1; f->ak = oa->kind; f->aidx = k->narr++;
            if (oa->kind) f->ty = ak_ty(f->ak); else f->rowk = strrows ? JAK_STR : oa->g[0].u.a->kind;
        } else if (cur.t == T_STR && !fld) {   /* строка только из ASCII — только чтение: s[i], len(s) */
            if (!str_ascii(cur.u.s)) { jc_fail(c, "string is not ASCII"); return -1; }
            if (k->narr >= JIT_MAXAR) { jc_fail(c, "too many arrays"); return -1; }
            f->isarr = 1; f->ak = JAK_STR; f->aidx = k->narr++; f->ty = JT_C;
        } else {
            f->ty = vt_ty(cur.t);
            if (!f->ty) { jc_fail(c, "outer variable is not a number"); return -1; }
            f->slot = jc_slot(c, f->ty);
        }
        idx = k->nfv++;
    }
    if (wr) {
        if (v && c->inl) { jc_fail(c, "function assigns an outer variable"); return -1; }
        if (!v || !v->mut || v->frozen || (cr & 1) || (v >= c->vm->globals->vars && v < c->vm->globals->vars + c->vm->globals->n)) { jc_fail(c, "assignment to a non-writable variable"); return -1; }
        k->fv[idx].wr = 1;
        if (!k->fv[idx].isarr) k->fv[idx].written = 1;
    }
    return idx;
}
static int jc_free(JC *c, Str *name, int wr) { return jc_free2(c, name, NULL, wr); }
static JScope *jc_local(JC *c, Str *name) { for (int i = c->nsc - 1; i >= c->scbase; i--) if (c->sc[i].name == name) return &c->sc[i]; return NULL; }
static void jc_absent(JC *c, Str *name) {
    JKern *k = c->k;
    for (int i = 0; i < k->nabs; i++) if (k->absent[i] == name && k->absrc[i] == c->src) return;
    if (k->nabs >= 8) { jc_fail(c, "too many local names"); return; }
    k->absrc[k->nabs] = c->src; k->absent[k->nabs++] = name;
}

static int jc_expr(JC *c, Node *n);
static int jc_call(JC *c, Node *n);
static int jc_val(JC *c, Node *n);
static int jc_match(JC *c, Node *n, int wantval);
static int jc_i2f(JC *c, int s, int guard) {
    if (c->sty[s] == JT_F) return s;
    int d = jc_slot(c, JT_F); jc_emit(c, JO_I2F, d, s, 0, 0, 0, 0, guard); return d;
}
/* бинарная операция над слотами a и b (если ib — b это непосредственное целое imm) */
static int jc_bin(JC *c, int op, int a, int b, int ib, int64_t imm) {
    int ta = c->sty[a], tb = ib ? JT_I : c->sty[b];
    if (!c->ok) return 0;
    if (ta == JT_C || tb == JT_C) {   /* символы: только == и != с литералом-символом */
        if (!(op == OP_EQ || op == OP_NE) || ta != tb || ib || !(c->isc[a] || c->isc[b] || (c->isasc[a] && c->isasc[b]))) { jc_fail(c, "unsupported operation on a character"); return 0; }
        int d = jc_slot(c, JT_B); jc_emit(c, JO_CMPI, d, a, b, 0, op - OP_EQ, 0, 0); return d;
    }
    if (op == OP_ADD || op == OP_SUB || op == OP_MUL) {
        if (ta == JT_B || tb == JT_B) { jc_fail(c, "arithmetic on bool"); return 0; }
        if (ta == JT_I && tb == JT_I) {
            int d = jc_slot(c, JT_I); jc_emit(c, op == OP_ADD ? JO_ADDI : op == OP_SUB ? JO_SUBI : JO_MULI, d, a, b, imm, 0, ib, 0); return d;
        }
        if (ib) { int t = jc_slot(c, JT_I); jc_emit(c, JO_CI, t, 0, 0, imm, 0, 0, 0); b = t; ib = 0; }
        a = jc_i2f(c, a, 1); b = jc_i2f(c, b, 1);
        int d = jc_slot(c, JT_F); jc_emit(c, op == OP_ADD ? JO_ADDF : op == OP_SUB ? JO_SUBF : JO_MULF, d, a, b, 0, 0, 0, 0); return d;
    }
    if (op == OP_DIV) {
        if (ta == JT_B || tb == JT_B) { jc_fail(c, "division of bool"); return 0; }
        if (ib) { int t = jc_slot(c, JT_I); jc_emit(c, JO_CI, t, 0, 0, imm, 0, 0, 0); b = t; ib = 0; }
        int guard = !(ta == JT_I && tb == JT_I);
        a = jc_i2f(c, a, guard); b = jc_i2f(c, b, guard);
        int d = jc_slot(c, JT_F); jc_emit(c, JO_DIVF, d, a, b, 0, 0, 0, 0); return d;
    }
    if (op == OP_MOD) {
        if (ta == JT_B || tb == JT_B) { jc_fail(c, "% of bool"); return 0; }
        if (ta != JT_I || tb != JT_I) {   /* дробный остаток: fmod со знаком делителя, как в интерпретаторе; делитель 0 — откат */
            if (ib) { int t = jc_slot(c, JT_I); jc_emit(c, JO_CI, t, 0, 0, imm, 0, 0, 0); b = t; ib = 0; }
            a = jc_i2f(c, a, 1); b = jc_i2f(c, b, 1);
            int z = jc_slot(c, JT_F), q = jc_slot(c, JT_B), l = jc_label(c), d = jc_slot(c, JT_F);
            jc_emit(c, JO_CF, z, 0, 0, 0, 0, 0, 0); jc_emit(c, JO_CMPF, q, b, z, 0, JC_EQ, 0, 0); jc_emit(c, JO_JF, q, 0, 0, l, 0, 0, 0);
            jc_emit(c, JO_DEOPT, 0, 0, 0, 0, 0, 0, 0); jc_lbl(c, l);
            c->k->hascall = 1; jc_emit(c, JO_MATH, d, a, b, 0, 0, 0, JIT_FMOD); return d;
        }
        if (ib && imm <= 0) { jc_fail(c, "% by non-positive constant"); return 0; }
        int d = jc_slot(c, JT_I); jc_emit(c, JO_MODI, d, a, b, imm, 0, ib, 0); return d;
    }
    if (op >= OP_EQ && op <= OP_GE) {
        int cc = op - OP_EQ;
        int d = jc_slot(c, JT_B);
        if (ta == JT_B || tb == JT_B) {
            if (ta != tb || cc > JC_NE) { jc_fail(c, "bad bool comparison"); return 0; }
            jc_emit(c, JO_CMPI, d, a, b, imm, cc, ib, 0); return d;
        }
        if (ta == JT_I && tb == JT_I) { jc_emit(c, JO_CMPI, d, a, b, imm, cc, ib, 0); return d; }
        if (ib) { int t = jc_slot(c, JT_I); jc_emit(c, JO_CI, t, 0, 0, imm, 0, 0, 0); b = t; ib = 0; }
        a = jc_i2f(c, a, 1); b = jc_i2f(c, b, 1);
        jc_emit(c, JO_CMPF, d, a, b, 0, cc, 0, 0); return d;
    }
    jc_fail(c, "unsupported operator"); return 0;
}
static int jc_arr_of(JC *c, Node *a, int wr, int row) {   /* индекс в k->fv массива-переменной */
    Str *fld = NULL;
    if (a->type == N_MEMBER && a->a->type == N_IDENT) { fld = a->name; a = a->a; }   /* p.xs[i] */
    if (a->type != N_IDENT) { jc_fail(c, "indexing a non-variable"); return -1; }
    JScope *al = jc_local(c, a->name);
    if (al && al->ty == 14) { jc_fail(c, "object used as an array"); return -1; }
    if (al && al->ty == 13) { jc_fail(c, "function used as an array"); return -1; }
    if (al && al->ty == 10 && !fld) {   /* параметр-массив: ссылка на массив вызывающего */
        int f = al->slot;
        if (wr && !c->k->fv[f].wr) {   /* проверка записи — в окружении вызывающего */
            Env *se = c->fenv; int ss = c->src, si = c->inl; c->fenv = al->ae; c->src = al->asrc; c->inl = 0;
            (void)jc_free2(c, al->an, NULL, 1);
            c->fenv = se; c->src = ss; c->inl = si; if (!c->ok) return -1;
        }
        if (wr && c->k->fv[f].ak == JAK_STR) { jc_fail(c, "string is read-only"); return -1; }
        if ((c->k->fv[f].rowk != 0) != row) { jc_fail(c, row ? "indexing twice a flat array" : "array of arrays used as a value"); return -1; }
        return f;
    }
    if (al || a->name == c->pname) { jc_fail(c, "indexing a scalar"); return -1; }
    int f = jc_free2(c, a->name, fld, wr);
    if (f < 0) { if (c->ok) jc_fail(c, "undefined array"); return -1; }
    if (!c->k->fv[f].isarr) { jc_fail(c, "indexing a scalar"); return -1; }
    if (wr && c->k->fv[f].ak == JAK_STR) { jc_fail(c, "string is read-only"); return -1; }
    if ((c->k->fv[f].rowk != 0) != row) { jc_fail(c, row ? "indexing twice a flat array" : "array of arrays used as a value"); return -1; }
    return f;
}
/* a[i] (строка массива массивов) → индекс в ctx->araw; код JO_ROW подставляет указатель и длину строки при каждом обращении */
static int jc_row(JC *c, Node *inner, int wr, int *rowk) {
    int f = jc_arr_of(c, inner->a, wr, 1); if (f < 0) return -1;
    int ix = jc_expr(c, inner->b); if (!c->ok) return -1;
    if (c->sty[ix] != JT_I) { jc_fail(c, "index must be int"); return -1; }
    JKern *k = c->k;
    if (k->narr >= JIT_MAXAR) { jc_fail(c, "too many arrays"); return -1; }
    *rowk = k->fv[f].rowk;
    for (int q = 0; q < c->nrc; q++) if (c->rc[q].out == k->fv[f].aidx && c->rc[q].idx == ix) return c->rc[q].row;
    int ra = k->narr++;
    jc_emit(c, JO_ROW, ra, ix, k->fv[f].aidx, 0, 0, 0, *rowk);
    if (c->nrc < 8) { c->rc[c->nrc].out = k->fv[f].aidx; c->rc[c->nrc].idx = ix; c->rc[c->nrc].row = ra; c->nrc++; }
    return ra;
}
/* e — «строка» массива ASCII-строк: псевдоним (ty 12) или words[i] */
static int jc_is_strrow(JC *c, Node *e) {
    if (e->type == N_IDENT) { JScope *l = jc_local(c, e->name); return l && l->ty == 12; }
    if (e->type != N_INDEX || e->a->type != N_IDENT) return 0;
    Str *nm = e->a->name; JScope *l = jc_local(c, nm);
    if (l) return l->ty == 10 && c->k->fv[l->slot].rowk == JAK_STR;
    if (nm == c->pname) return 0;
    int f = jc_free2(c, nm, NULL, 0); if (f < 0 || !c->ok) return 0;
    return c->k->fv[f].isarr && c->k->fv[f].rowk == JAK_STR;
}
static int jc_strrow_get(JC *c, Node *e) {
    if (e->type == N_IDENT) return jc_local(c, e->name)->slot;
    int rk; return jc_row(c, e, 0, &rk);
}
static int jc_expr(JC *c, Node *n) {
    if (!c->ok) return 0;
    switch (n->type) {
        case N_INT: { if (n->v.t != T_INT) { jc_fail(c, "big literal"); return 0; } int d = jc_slot(c, JT_I); jc_emit(c, JO_CI, d, 0, 0, n->v.u.i, 0, 0, 0); return d; }
        case N_FLT: {
            if (n->flag || n->v.t != T_FLT) { jc_fail(c, "decimal literal"); return 0; }
            int64_t bits; memcpy(&bits, &n->v.u.f, 8);
            int d = jc_slot(c, JT_F); jc_emit(c, JO_CF, d, 0, 0, bits, 0, 0, 0); return d;
        }
        case N_STR: {
            if (n->v.t != T_STR || n->v.u.s->len != 1 || (unsigned char)n->v.u.s->s[0] >= 128) { jc_fail(c, "string literal is not a single ASCII character"); return 0; }
            int d = jc_slot(c, JT_C); c->isc[d] = 1; jc_emit(c, JO_CI, d, 0, 0, (unsigned char)n->v.u.s->s[0], 0, 0, 0); return d;
        }
        case N_BOOL: { int d = jc_slot(c, JT_B); jc_emit(c, JO_CI, d, 0, 0, n->v.u.b ? 1 : 0, 0, 0, 0); return d; }
        case N_MEMBER: {
            if (n->a->type != N_IDENT) { jc_fail(c, "unsupported member access"); return 0; }
            JScope *ol = jc_local(c, n->a->name); int f;
            if (ol && ol->ty == 14) {
                Env *fe = c->fenv; int src = c->src; c->fenv = ol->ae; c->src = ol->asrc;
                f = jc_free2(c, ol->an, n->name, 0); c->fenv = fe; c->src = src;
            } else {
                if (ol || n->a->name == c->pname) { jc_fail(c, "unsupported member access"); return 0; }
                f = jc_free2(c, n->a->name, n->name, 0);
            }
            if (f < 0) { if (c->ok) jc_fail(c, "undefined object"); return 0; }
            if (c->k->fv[f].isarr) { jc_fail(c, "array used as a value"); return 0; }
            return c->k->fv[f].slot;
        }
        case N_IDENT: {
            JScope *l = jc_local(c, n->name); if (l) { if (l->ty == 14) { jc_fail(c, "object used as a value"); return 0; } if (l->ty == 13) { jc_fail(c, "function used as a value"); return 0; } if (l->ty == 10) { jc_fail(c, "array used as a value"); return 0; } if (l->ty == 9) { jc_fail(c, "constant array used as a value"); return 0; } if (l->ty == 12) { jc_fail(c, "string used as a value"); return 0; } return l->slot; }
            if (n->name == c->pname) return 0;
            int f = jc_free(c, n->name, 0);
            if (f < 0) { if (c->ok) jc_fail(c, "undefined name"); return 0; }
            if (c->k->fv[f].isarr) { jc_fail(c, "array used as a value"); return 0; }
            return c->k->fv[f].slot;
        }
        case N_UN: {
            int a = jc_expr(c, n->a); if (!c->ok) return 0;
            if (n->op == OP_NEG) {
                if (c->sty[a] == JT_I) { int d = jc_slot(c, JT_I); jc_emit(c, JO_NEGI, d, a, 0, 0, 0, 0, 0); return d; }
                if (c->sty[a] == JT_F) { int d = jc_slot(c, JT_F); jc_emit(c, JO_NEGF, d, a, 0, 0, 0, 0, 0); return d; }
                jc_fail(c, "negating a bool"); return 0;
            }
            if (n->op == OP_NOT && c->sty[a] == JT_B) { int d = jc_slot(c, JT_B); jc_emit(c, JO_NOT, d, a, 0, 0, 0, 0, 0); return d; }
            jc_fail(c, "unsupported unary operator"); return 0;
        }
        case N_BIN: {
            if (n->fold) {
                int cur = jc_expr(c, n->c);
                for (int i = 0; c->ok && i < n->n; i++) {
                    Node *lit = n->list[i];
                    if (lit->v.t != T_INT) { jc_fail(c, "folded literal"); return 0; }
                    cur = jc_bin(c, n->ops[i], cur, 0, 1, lit->v.u.i);
                }
                return cur;
            }
            if (n->op == OP_AND || n->op == OP_OR) {
                int a = jc_expr(c, n->a); if (!c->ok) return 0;
                if (c->sty[a] != JT_B) { jc_fail(c, "and/or needs bool"); return 0; }
                int d = jc_slot(c, JT_B), l = jc_label(c);
                jc_emit(c, JO_MOV, d, a, 0, 0, 0, 0, 0);
                jc_emit(c, n->op == OP_AND ? JO_JF : JO_JT, d, 0, 0, l, 0, 0, 0);
                int b = jc_expr(c, n->b); if (!c->ok) return 0;
                if (c->sty[b] != JT_B) { jc_fail(c, "and/or needs bool"); return 0; }
                jc_emit(c, JO_MOV, d, b, 0, 0, 0, 0, 0);
                jc_lbl(c, l); return d;
            }
            if ((n->op == OP_EQ || n->op == OP_NE) && ((n->b->type == N_STR && jc_is_strrow(c, n->a)) || (n->a->type == N_STR && jc_is_strrow(c, n->b)))) {
                Node *lit = n->b->type == N_STR ? n->b : n->a, *se = lit == n->b ? n->a : n->b;
                if (lit->v.t != T_STR) { jc_fail(c, "string literal"); return 0; }
                int row = jc_strrow_get(c, se); if (!c->ok || row < 0) return 0;
                int d = jc_slot(c, JT_B); jc_emit(c, JO_STREQ, d, row, 0, (int64_t)(intptr_t)lit->v.u.s, 0, 0, 0);
                if (n->op == OP_EQ) return d;
                int e2 = jc_slot(c, JT_B); jc_emit(c, JO_NOT, e2, d, 0, 0, 0, 0, 0); return e2;
            }
            if (n->op > OP_GE) { jc_fail(c, "unsupported operator"); return 0; }
            if (n->b->type == N_INT && n->b->v.t == T_INT && n->op != OP_DIV) {
                int a = jc_expr(c, n->a); if (!c->ok) return 0;
                if (c->sty[a] == JT_B) { jc_fail(c, "bool vs int"); return 0; }
                return jc_bin(c, n->op, a, 0, 1, n->b->v.u.i);
            }
            int a = jc_expr(c, n->a); int b = jc_expr(c, n->b);
            return jc_bin(c, n->op, a, b, 0, 0);
        }
        case N_INDEX: {
            int aidx, ty, ak;
            if (n->a->type == N_IDENT) {
                JScope *l = jc_local(c, n->a->name);
                if (l && l->ty == 12) {
                    int ix = jc_expr(c, n->b); if (!c->ok) return 0;
                    if (c->sty[ix] != JT_I) { jc_fail(c, "index must be int"); return 0; }
                    int d = jc_slot(c, JT_C); c->isasc[d] = 1;
                    jc_emit(c, JO_LDEL, d, l->slot, ix, 0, 0, 0, JAK_STR); return d;
                }
                if (l && l->ty == 9) {
                    Node *ib = n->b; int len = 0; while (len < 4 && c->carr[l->slot][len] >= 0) len++;
                    if (ib->type != N_INT || ib->v.t != T_INT || ib->v.u.i < 0 || ib->v.u.i >= len) { jc_fail(c, "index of a constant row"); return 0; }
                    return c->carr[l->slot][ib->v.u.i];
                }
            }
            if (n->a->type == N_INDEX) { int rk; aidx = jc_row(c, n->a, 0, &rk); if (aidx < 0) return 0; ak = rk; ty = ak_ty(rk); }
            else { int f = jc_arr_of(c, n->a, 0, 0); if (f < 0) return 0; aidx = c->k->fv[f].aidx; ty = c->k->fv[f].ty; ak = c->k->fv[f].ak; }
            int ix = jc_expr(c, n->b); if (!c->ok) return 0;
            if (c->sty[ix] != JT_I) { jc_fail(c, "index must be int"); return 0; }
            int d = jc_slot(c, ty); if (ak == JAK_STR) c->isasc[d] = 1;
            jc_emit(c, JO_LDEL, d, aidx, ix, 0, 0, 0, ak); return d;
        }
        case N_CALL: return jc_call(c, n);
        case N_MATCH: { int v = jc_val(c, n); if (c->ok && v < 0) jc_fail(c, "match without a value"); return v < 0 ? 0 : v; }
        case N_IS: { int v = jc_val(c, n); if (c->ok && v < 0) jc_fail(c, "is without a value"); return v < 0 ? 0 : v; }
        default: jc_fail(c, "this expression is not compiled (strings, arrays or objects are built here)"); return 0;
    }
}
static void jc_stmt(JC *c, Node *s);
static void jc_unroll(JC *c, Node *s);
static void jc_return(JC *c, Node *s);
static void jc_block(JC *c, Node **list, int n) {
    int mark = c->nsc;
    for (int i = 0; c->ok && i < n; i++) jc_stmt(c, list[i]);
    c->nsc = mark;
}
/* значение v типа vt присваивается переменной типа ty с операцией op (1 := , 2 += , 3 -= , 4 *= ); результат — слот нового значения */
static int jc_apply(JC *c, int op, int cur, int val, int ty) {
    if (op == 1) { if (c->sty[val] != ty) { jc_fail(c, "variable changes type"); return 0; } return val; }
    int r = jc_bin(c, op == 2 ? OP_ADD : op == 3 ? OP_SUB : OP_MUL, cur, val, 0, 0);
    if (!c->ok) return 0;
    if (c->sty[r] != ty) { jc_fail(c, "variable changes type"); return 0; }
    return r;
}
static void jc_objassign(JC *c, Str *name, Obj *o, Node *rhs);
static void jc_assign(JC *c, Node *s) {
    Node *t = s->a; int op = s->op;
    if (op < 0 || op > 4) { jc_fail(c, "unsupported assignment"); return; }
    if (t->type == N_IDENT) {
        Str *name = t->name;
        if (name == c->pname) { jc_fail(c, "assigning the loop variable"); return; }
        JScope *l = jc_local(c, name);
        if (op == 1 && !l) {
            int cr = 0; Var *ov = env_find_o(c->fenv, name, &cr, c->vm->own);
            if (ov && ov->v.t == T_OBJ) { jc_objassign(c, name, ov->v.u.o, s->b); return; }
        }
        if (op == 0 && !l && s->b->type == N_INDEX && jc_is_strrow(c, s->b)) {
            { int cr = 0; if (env_find_o(c->fenv, name, &cr, c->vm->own)) { jc_fail(c, "constant shadows an outer name"); return; } }
            jc_absent(c, name);
            if (c->nsc >= 64) { jc_fail(c, "too many locals"); return; }
            int row = jc_strrow_get(c, s->b); if (!c->ok || row < 0) return;
            c->sc[c->nsc].name = name; c->sc[c->nsc].slot = row; c->sc[c->nsc].ty = 12; c->sc[c->nsc].mut = 0; c->nsc++;
            return;
        }
        int v = jc_expr(c, s->b); if (!c->ok) return;
        if (c->sty[v] == JT_C) { jc_fail(c, "a character cannot be stored in a variable"); return; }
        if (op == 0) {
            if (l) { jc_fail(c, "redeclaration"); return; }
            { int cr = 0; if (env_find_o(c->fenv, name, &cr, c->vm->own)) { jc_fail(c, "constant shadows an outer name"); return; } }
            jc_absent(c, name);
            if (c->nsc >= 64) { jc_fail(c, "too many locals"); return; }
            int d = jc_slot(c, c->sty[v]); jc_emit(c, JO_MOV, d, v, 0, 0, 0, 0, 0);
            c->sc[c->nsc].name = name; c->sc[c->nsc].slot = d; c->sc[c->nsc].ty = c->sty[v]; c->sc[c->nsc].mut = 0; c->nsc++;
            return;
        }
        if (l) {
            if (!l->mut) { jc_fail(c, "assignment to a constant"); return; }
            int r = jc_apply(c, op, l->slot, v, l->ty); if (!c->ok) return;
            if (r != l->slot) jc_emit(c, JO_MOV, l->slot, r, 0, 0, 0, 0, 0);
            return;
        }
        int f = jc_free(c, name, 1);
        if (f < 0) {
            if (!c->ok) return;
            if (op != 1) { jc_fail(c, "undefined variable"); return; }
            jc_absent(c, name);
            if (c->nsc >= 64) { jc_fail(c, "too many locals"); return; }
            int d = jc_slot(c, c->sty[v]); jc_emit(c, JO_MOV, d, v, 0, 0, 0, 0, 0);
            c->sc[c->nsc].name = name; c->sc[c->nsc].slot = d; c->sc[c->nsc].ty = c->sty[v]; c->sc[c->nsc].mut = 1; c->nsc++;
            return;
        }
        JFV *fv = &c->k->fv[f];
        if (fv->isarr) {
            /* a += x — добавление в конец компактного массива (ёмкость проверяется в ядре; не хватило — откат итерации, вызывающий растит буфер) */
            if (op == 2 && !fv->rowk && (fv->ak == AK_INT || fv->ak == AK_FLT || fv->ak == AK_BOOL) && !c->inl && !c->k->pipek && !(c->k->iterk && fv->aidx == 0) && c->sty[v] == ak_ty(fv->ak)) {
                jc_emit(c, JO_PUSH, v, fv->aidx, 0, 0, 0, 0, fv->ak); c->k->nstore++; c->k->apush[fv->aidx] = 1; return;
            }
            jc_fail(c, "assigning an array variable"); return;
        }
        int r = jc_apply(c, op, fv->slot, v, fv->ty); if (!c->ok) return;
        if (r != fv->slot) jc_emit(c, JO_MOV, fv->slot, r, 0, 0, 0, 0, 0);
        return;
    }
    if (t->type == N_MEMBER && op >= 1 && t->a->type == N_IDENT) {
        if (jc_local(c, t->a->name) || t->a->name == c->pname) { jc_fail(c, "assignment to a member of a local"); return; }
        int v = jc_expr(c, s->b); if (!c->ok) return;
        if (c->sty[v] == JT_C) { jc_fail(c, "a character cannot be stored in a field"); return; }
        int f = jc_free2(c, t->a->name, t->name, 1);
        if (f < 0) { if (c->ok) jc_fail(c, "undefined object"); return; }
        JFV *fv = &c->k->fv[f];
        if (fv->isarr) { jc_fail(c, "assigning an array field"); return; }
        fv->direct = 1;
        for (int i = 0; i < c->k->nfv; i++) if (c->k->fv[i].fresh && c->k->fv[i].name == fv->name && c->k->fv[i].src == fv->src) { jc_fail(c, "object is both replaced and changed in place"); return; }
        int r = jc_apply(c, op, fv->slot, v, fv->ty); if (!c->ok) return;
        if (r != fv->slot) jc_emit(c, JO_MOV, fv->slot, r, 0, 0, 0, 0, 0);
        return;
    }
    if (t->type == N_INDEX && op >= 1) {
        { Node *bn = t->a->type == N_INDEX ? t->a->a : t->a; JScope *bl = bn->type == N_IDENT ? jc_local(c, bn->name) : NULL;
          if (c->inl && !(bl && bl->ty == 10)) { jc_fail(c, "function stores into an array"); return; } }
        int aidx, ty, ak;
        if (t->a->type == N_INDEX) { int rk; aidx = jc_row(c, t->a, 1, &rk); if (aidx < 0) return; ak = rk; ty = ak_ty(rk); }
        else { int f = jc_arr_of(c, t->a, 1, 0); if (f < 0) return; aidx = c->k->fv[f].aidx; ty = c->k->fv[f].ty; ak = c->k->fv[f].ak; }
        int ix = jc_expr(c, t->b); if (!c->ok) return;
        if (c->sty[ix] != JT_I) { jc_fail(c, "index must be int"); return; }
        int v = jc_expr(c, s->b); if (!c->ok) return;
        if (c->sty[v] == JT_C) { jc_fail(c, "a character cannot be stored in an array"); return; }
        int cur = 0;
        if (op != 1) { cur = jc_slot(c, ty); jc_emit(c, JO_LDEL, cur, aidx, ix, 0, 0, 0, ak); }
        int r = jc_apply(c, op, cur, v, ty); if (!c->ok) return;
        jc_emit(c, JO_STEL, r, aidx, ix, 0, 0, 0, ak); c->k->nstore++;
        return;
    }
    jc_fail(c, "unsupported assignment target");
}
/* Ветка, которую машинный код не умеет (строки, другой тип…), не отменяет весь цикл: вместо неё ставится выход.
   Итерация откатывается и целиком выполняется интерпретатором, потом цикл продолжается в машинном коде.
   Только в циклах: в ядрах-функциях и конвейерах отката итерации нет. */
static int jc_blockval(JC *c, Node **list, int n);
typedef struct JSnap { JC c; JKern k; } JSnap;
static int jc_rare_ok(const JC *c) { return !c->k->pipek && !c->k->fn && !c->root; }
static JSnap *jc_snap(const JC *c) { JSnap *s = (JSnap *)malloc(sizeof *s); if (s) { s->c = *c; s->k = *c->k; } return s; }
static void jc_back(JC *c, const JSnap *s) { *c->k = s->k; *c = s->c; }
static void jc_rare(JC *c, int line, const char *why, const char *fn, int cline) {
    JKern *k = c->k;
    if (!k->nrare++) { k->rline = line; k->rwhy = why; k->rfn = fn; k->rcline = cline; }
    jc_emit(c, JO_DEOPT, 0, 0, 0, 0, 0, 0, 0);
}
/* тело ветки: значение (слот) или -1. want != 0 — значение другого типа тоже уводит ветку в интерпретатор */
static int jc_arm(JC *c, Node *arm, int wantval, int want) {
    JSnap *s = jc_rare_ok(c) && c->ok ? jc_snap(c) : NULL;
    int line = arm->b && arm->b->line ? arm->b->line : arm->line, v = -1;
    c->line = line;
    if (wantval) v = arm->flag ? jc_blockval(c, arm->list, arm->n) : jc_val(c, arm->b);
    else if (arm->flag) jc_block(c, arm->list, arm->n); else jc_stmt(c, arm->b);
    if (s) {
        if (!c->ok) { const char *why = c->why, *fn = c->why_fn; int wl = c->why_line; jc_back(c, s); jc_rare(c, line, why, fn, wl); v = -1; }
        else if (want && v >= 0 && c->sty[v] != want) { jc_back(c, s); jc_rare(c, line, "value of a different type", c->fname, line); v = -1; }
        free(s);
    }
    return v;
}
static void jc_is(JC *c, Node *n) {
    int lend = jc_label(c);
    for (int i = 0; c->ok && i < n->n; i++) {
        Node *arm = n->list[i]; int lnext = -1;
        if (arm->a) {
            int cs = jc_expr(c, arm->a); if (!c->ok) return;
            if (c->sty[cs] != JT_B) { jc_fail(c, "is condition is not bool"); return; }
            lnext = jc_label(c); jc_emit(c, JO_JF, cs, 0, 0, lnext, 0, 0, 0);
        }
        (void)jc_arm(c, arm, 0, 0);
        if (!arm->a) { jc_lbl(c, lend); return; }
        jc_emit(c, JO_JMP, 0, 0, 0, lend, 0, 0, 0);
        jc_lbl(c, lnext);
    }
    jc_lbl(c, lend);
}

/* ---------------------------------------------------------------- подстановка функций */
static void jc_mov_ret(JC *c, int v) {   /* значение v — результат подставляемой функции */
    if (c->retslot < 0) c->retslot = jc_slot(c, c->sty[v]);
    else if (c->sty[v] != c->sty[c->retslot]) { jc_fail(c, "function returns different types"); return; }
    jc_emit(c, JO_MOV, c->retslot, v, 0, 0, 0, 0, 0);
}
static void jc_return(JC *c, Node *s) {
    if (!c->inl) { jc_fail(c, "return inside a loop"); return; }
    if (!s->a) { jc_fail(c, "return without a value"); return; }
    int v = jc_expr(c, s->a); if (!c->ok) return;
    jc_mov_ret(c, v); jc_emit(c, JO_JMP, 0, 0, 0, c->retlbl, 0, 0, 0);
}
/* значение блока: последний оператор даёт значение. -1 — значения нет (все пути уходят через return) */
static int jc_val_is(JC *c, Node *n, int want);
static int jc_blockval(JC *c, Node **list, int n) {
    int mark = c->nsc, v = -1;
    for (int i = 0; c->ok && i < n; i++) {
        if (i < n - 1) { jc_stmt(c, list[i]); continue; }
        v = jc_val(c, list[i]);
    }
    c->nsc = mark; return v;
}
static int jc_val(JC *c, Node *n) {
    if (!c->ok) return -1;
    if (n->type == N_RETURN) { jc_return(c, n); return -1; }
    if (n->type == N_MATCH) return jc_match(c, n, 1);
    if (n->type == N_ASSIGN || n->type == N_FOREACH) { jc_stmt(c, n); return -1; }   /* значение не берётся: годится только для вызова-оператора */
    if (n->type != N_IS) return jc_expr(c, n);
    JSnap *s = jc_rare_ok(c) ? jc_snap(c) : NULL;
    int v = jc_val_is(c, n, 0);
    if (s && !c->ok && !strcmp(c->why, "is arms differ in type")) {   /* типы веток разные: общий тип берём у else, остальные — в интерпретатор */
        jc_back(c, s);
        Node *last = n->n ? n->list[n->n - 1] : NULL; int want = 0;
        if (last && !last->a) { int t = last->flag ? jc_blockval(c, last->list, last->n) : jc_val(c, last->b); if (c->ok && t >= 0) want = c->sty[t]; jc_back(c, s); }
        v = jc_val_is(c, n, want);
    }
    free(s); return v;
}
static int jc_val_is(JC *c, Node *n, int want) {
    int rs = -1, lend = jc_label(c);
    if (want) rs = jc_slot(c, want);
    for (int i = 0; c->ok && i < n->n; i++) {
        Node *arm = n->list[i]; int lnext = -1;
        if (arm->a) {
            int cs = jc_expr(c, arm->a); if (!c->ok) return -1;
            if (c->sty[cs] != JT_B) { jc_fail(c, "is condition is not bool"); return -1; }
            lnext = jc_label(c); jc_emit(c, JO_JF, cs, 0, 0, lnext, 0, 0, 0);
        }
        int v = jc_arm(c, arm, 1, want);
        if (!c->ok) return -1;
        if (v >= 0) {
            if (rs < 0) rs = jc_slot(c, c->sty[v]); else if (c->sty[v] != c->sty[rs]) { jc_fail(c, "is arms differ in type"); return -1; }
            jc_emit(c, JO_MOV, rs, v, 0, 0, 0, 0, 0);
        }
        if (!arm->a) { jc_lbl(c, lend); return rs; }
        jc_emit(c, JO_JMP, 0, 0, 0, lend, 0, 0, 0);
        jc_lbl(c, lnext);
    }
    jc_fail(c, "is without else in a value position"); return -1;
}
/* match: цепочка сравнений subject с образцами-выражениями; значение — если wantval */
static int jc_match(JC *c, Node *n, int wantval) {
    int subj = jc_expr(c, n->a); if (!c->ok) return -1;
    int ts = c->sty[subj], mark = c->nsc;
    if (c->nsc >= 64) { jc_fail(c, "too many locals"); return -1; }
    c->sc[c->nsc].name = S(c->vm, "$subject"); c->sc[c->nsc].slot = subj; c->sc[c->nsc].ty = ts; c->sc[c->nsc].mut = 0; c->nsc++;
    int rs = -1, lend = jc_label(c);
    for (int i = 0; c->ok && i < n->n; i++) {
        Node *arm = n->list[i]; int lnext = -1;
        if (arm->c) { jc_fail(c, "match guard"); break; }
        if (arm->op == 1) { jc_fail(c, "match pattern"); break; }
        if (arm->op == 0) {
            int es = jc_expr(c, arm->a); if (!c->ok) break;
            int cond = es;
            if (c->sty[es] != JT_B) {
                if (c->sty[es] != ts) { jc_fail(c, "match pattern type differs"); break; }
                cond = jc_slot(c, JT_B);
                if (ts == JT_C) { if (!c->isc[es]) { jc_fail(c, "match pattern is not a character literal"); break; } jc_emit(c, JO_CMPI, cond, subj, es, 0, JC_EQ, 0, 0); }
                else if (ts == JT_F) jc_emit(c, JO_CMPF, cond, subj, es, 0, JC_EQ, 0, 0);
                else jc_emit(c, JO_CMPI, cond, subj, es, 0, JC_EQ, 0, 0);
            }
            lnext = jc_label(c); jc_emit(c, JO_JF, cond, 0, 0, lnext, 0, 0, 0);
        }
        if (wantval) {
            int v = arm->flag ? jc_blockval(c, arm->list, arm->n) : jc_val(c, arm->b);
            if (!c->ok) break;
            if (v >= 0) {
                if (rs < 0) rs = jc_slot(c, c->sty[v]); else if (c->sty[v] != c->sty[rs]) { jc_fail(c, "match arms differ in type"); break; }
                jc_emit(c, JO_MOV, rs, v, 0, 0, 0, 0, 0);
            }
        } else (void)jc_arm(c, arm, 0, 0);
        if (arm->op == 2) { jc_lbl(c, lend); c->nsc = mark; return rs; }
        jc_emit(c, JO_JMP, 0, 0, 0, lend, 0, 0, 0);
        jc_lbl(c, lnext);
    }
    c->nsc = mark;
    if (c->ok) jc_fail(c, "match without else");
    return -1;
}
static int jc_guard(JC *c, Str *name, Clause *cl, int nat) {
    JKern *k = c->k;
    for (int i = 0; i < k->ng; i++) if (k->gname[i] == name && k->gsrc[i] == c->src && k->gcl[i] == cl && k->gnat[i] == nat) return i;
    if (k->ng >= JIT_MAXG) { jc_fail(c, "too many called functions"); return 0; }
    k->gname[k->ng] = name; k->gcl[k->ng] = cl; k->gsrc[k->ng] = c->src; k->gnat[k->ng] = nat; return k->ng++;
}
static int jc_guard_stage(JC *c, int si, Clause *cl) {
    JKern *k = c->k;
    for (int i = 0; i < k->ng; i++) if (k->gstg[i] == si + 1) return i;
    if (k->ng >= JIT_MAXG) { jc_fail(c, "too many called functions"); return 0; }
    k->gname[k->ng] = NULL; k->gcl[k->ng] = cl; k->gsrc[k->ng] = 0; k->gnat[k->ng] = -1; k->gstg[k->ng] = (uint8_t)(si + 1); return k->ng++;
}
/* random(): xorshift64 состояние vm->rng живёт в ячейке-«переменной» без имени; запись откладывается до конца итерации */
static int jc_random(JC *c) {
    JKern *k = c->k; int idx = -1;
    if (c->root) { jc_fail(c, "rand() in a recursive function"); return 0; }
    for (int i = 0; i < k->nfv; i++) if (!k->fv[i].name && !k->fv[i].spec) idx = i;
    if (idx < 0) {
        if (k->nfv >= JIT_MAXFV) { jc_fail(c, "too many outer variables"); return 0; }
        JFV *f = &k->fv[k->nfv]; memset(f, 0, sizeof *f); f->ty = JT_I; f->slot = jc_slot(c, JT_I); f->wr = f->written = 1; idx = k->nfv++;
    }
    int st = k->fv[idx].slot, r = jc_slot(c, JT_F);
    jc_emit(c, JO_XS, st, st, 0, 0, 0, 0, 0); jc_emit(c, JO_RNGF, r, st, 0, 0, 0, 0, 0);
    return r;
}
/* функции libm: JO_MATH d=a слот-результат, a/b — аргументы (у одноместных b=a), g — номер в JIT_MATH */
static double jm_sin(double x, double y) { (void)y; return sin(x); }
static double jm_cos(double x, double y) { (void)y; return cos(x); }
static double jm_tan(double x, double y) { (void)y; return tan(x); }
static double jm_atan(double x, double y) { (void)y; return atan(x); }
static double jm_exp(double x, double y) { (void)y; return exp(x); }
static double jm_log2(double x, double y) { (void)y; return log2(x); }
static double jm_log10(double x, double y) { (void)y; return log10(x); }
static double jm_log(double x, double y) { (void)y; return log(x); }
static double jm_atan2(double x, double y) { return atan2(x, y); }
static double jm_fmod(double x, double y) { double r = fmod(x, y); if (r != 0 && ((r < 0) != (y < 0))) r += y; return r; }
static double (*const JIT_MATH[])(double, double) = { jm_sin, jm_cos, jm_tan, jm_atan, jm_exp, jm_log2, jm_log10, jm_log, jm_atan2, jm_fmod };
static const char *const JIT_MNAME[] = { "sin", "cos", "tan", "atan", "exp", "log2", "log10", "log", "atan2" };
#define JIT_NMATH 9
static int jc_native(JC *c, Node *n, int nat) {
    const char *nm = NATNAMES[nat] ? NATNAMES[nat] : "";
    int isabs = !strcmp(nm, "abs"), ismin = !strcmp(nm, "min"), ismax = !strcmp(nm, "max"), isrnd = !strcmp(nm, "rand");
    int issq = !strcmp(nm, "sqrt"), isfl = !strcmp(nm, "floor"), isce = !strcmp(nm, "ceil"), isro = !strcmp(nm, "round"), isdv = !strcmp(nm, "div"), isln = !strcmp(nm, "len") || !strcmp(nm, "#"), isord = !strcmp(nm, "ord");
    for (int mi = 0; mi < JIT_NMATH; mi++) if (!strcmp(nm, JIT_MNAME[mi])) {
        int two = mi == 8, lg = mi == 7 && n->n == 2;
        if (n->n != (two || lg ? 2 : 1)) { jc_fail(c, "math function arguments"); return 0; }
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
        int b = two || lg ? jc_expr(c, n->list[1]) : a; if (!c->ok) return 0;
        if ((c->sty[a] != JT_I && c->sty[a] != JT_F) || (c->sty[b] != JT_I && c->sty[b] != JT_F)) { jc_fail(c, "math function argument types"); return 0; }
        int fa = jc_i2f(c, a, 1), fb = two ? jc_i2f(c, b, 1) : fa, d = jc_slot(c, JT_F);
        c->k->hascall = 1;
        jc_emit(c, JO_MATH, d, fa, fb, 0, 0, 0, (uint8_t)mi);
        if (lg) { int fl = jc_i2f(c, b, 1), d2 = jc_slot(c, JT_F), q = jc_slot(c, JT_F); jc_emit(c, JO_MATH, d2, fl, fl, 0, 0, 0, 7); jc_emit(c, JO_DIVF, q, d, d2, 0, 0, 0, 0); return q; }
        return d;
    }
    if (isord && n->n == 1) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
        if (c->sty[a] == JT_C && c->ischv[a]) {   /* код -1 (многобайтный символ) → откат: делитель ev+1 = 0 */
            int one = jc_slot(c, JT_I); jc_emit(c, JO_CI, one, 0, 0, 1, 0, 0, 0);
            int ai = jc_slot(c, JT_I); jc_emit(c, JO_MOV, ai, a, 0, 0, 0, 0, 0);
            int t1 = jc_bin(c, OP_ADD, ai, 0, 1, 1); if (!c->ok) return 0;
            int chk = jc_slot(c, JT_I); jc_emit(c, JO_DIVI, chk, one, t1, 0, 0, 0, 0);
        } else
        if (c->sty[a] != JT_C || !(c->isasc[a] || c->isc[a])) { jc_fail(c, "ord needs an ASCII character"); return 0; }
        int d = jc_slot(c, JT_I); jc_emit(c, JO_MOV, d, a, 0, 0, 0, 0, 0); return d;
    }
    if (isln && n->n == 1) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        Node *an = n->list[0]; int aidx;
        if (an->type == N_IDENT && jc_local(c, an->name) && jc_local(c, an->name)->ty == 12) aidx = jc_local(c, an->name)->slot;
        else if (an->type == N_INDEX) { int rk; aidx = jc_row(c, an, 0, &rk); if (aidx < 0) return 0; }
        else { int f = jc_arr_of(c, an, 0, 0); if (f < 0) return 0; aidx = c->k->fv[f].aidx; }
        int d = jc_slot(c, JT_I); jc_emit(c, JO_LEN, d, aidx, 0, 0, 0, 0, 0); return d;
    }
    if ((issq || isfl || isce || isro) && n->n == 1) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
        int ty = c->sty[a];
        if (ty == JT_B || ty == JT_C) { jc_fail(c, "builtin argument types"); return 0; }
        if (issq) { int x = jc_i2f(c, a, 1), d = jc_slot(c, JT_F); jc_emit(c, JO_SQRT, d, x, 0, 0, 0, 0, 0); return d; }
        if (ty == JT_I) return a;                         /* floor/ceil/round целого — оно же */
        if (isro) { int h = jc_slot(c, JT_F); jc_emit(c, JO_CF, h, 0, 0, (int64_t)0x3FE0000000000000LL, 0, 0, 0); int y = jc_slot(c, JT_F); jc_emit(c, JO_ADDF, y, a, h, 0, 0, 0, 0); a = y; }
        int i = jc_slot(c, JT_I); jc_emit(c, JO_F2I, i, a, 0, 0, 0, 0, 0);
        int f = jc_i2f(c, i, 1), t = jc_slot(c, JT_B), l1 = jc_label(c), r = jc_slot(c, JT_I);
        jc_emit(c, JO_MOV, r, i, 0, 0, 0, 0, 0);
        jc_emit(c, JO_CMPF, t, isce ? a : f, isce ? f : a, 0, JC_GT, 0, 0);     /* floor: f > x → i-1;  ceil: x > f → i+1 */
        jc_emit(c, JO_JF, t, 0, 0, l1, 0, 0, 0);
        jc_emit(c, isce ? JO_ADDI : JO_SUBI, r, i, 0, 1, 0, 1, 0);
        jc_lbl(c, l1); return r;
    }
    if (isdv && n->n == 2) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
        int b = jc_expr(c, n->list[1]); if (!c->ok) return 0;
        if (c->sty[a] != JT_I || c->sty[b] != JT_I) { jc_fail(c, "div needs ints"); return 0; }
        int d = jc_slot(c, JT_I); jc_emit(c, JO_DIVI, d, a, b, 0, 0, 0, 0); return d;
    }
    int isint = !strcmp(nm, "int"), isflt = !strcmp(nm, "float");
    if ((isint || isflt) && n->n == 1) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
        int ty = c->sty[a];
        if (ty == JT_B) { jc_fail(c, "int/float of a bool"); return 0; }
        if (isint) { if (ty == JT_I) return a; int d = jc_slot(c, JT_I); jc_emit(c, JO_F2I, d, a, 0, 0, 0, 0, 0); return d; }
        return jc_i2f(c, a, 1);
    }
    if (isrnd && n->n == 0) {
        int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
        return jc_random(c);
    }
    if (!(isabs && n->n == 1) && !((ismin || ismax) && n->n == 2)) { static char why[96]; snprintf(why, sizeof why, "unsupported builtin call: %s", nm); jc_fail(c, why); return 0; }
    int a = jc_expr(c, n->list[0]); if (!c->ok) return 0;
    int b = n->n == 2 ? jc_expr(c, n->list[1]) : 0; if (!c->ok) return 0;
    int ty = c->sty[a];
    if (ty == JT_B || (n->n == 2 && c->sty[b] != ty)) { jc_fail(c, "builtin argument types"); return 0; }
    int guard = jc_guard(c, n->a->name, NULL, nat); (void)guard; if (!c->ok) return 0;
    int r = jc_slot(c, ty), l1 = jc_label(c), l2 = jc_label(c), t = jc_slot(c, JT_B);
    if (isabs) {
        if (ty == JT_I) {
            jc_emit(c, JO_CMPI, t, a, 0, 0, JC_LT, 1, 0); jc_emit(c, JO_JF, t, 0, 0, l1, 0, 0, 0);
            jc_emit(c, JO_NEGI, r, a, 0, 0, 0, 0, 0); jc_emit(c, JO_JMP, 0, 0, 0, l2, 0, 0, 0);
            jc_lbl(c, l1); jc_emit(c, JO_MOV, r, a, 0, 0, 0, 0, 0); jc_lbl(c, l2);
        } else {
            int z = jc_slot(c, JT_F); jc_emit(c, JO_CF, z, 0, 0, 0, 0, 0, 0);
            jc_emit(c, JO_CMPF, t, a, z, 0, JC_LT, 0, 0); jc_emit(c, JO_JF, t, 0, 0, l1, 0, 0, 0);
            jc_emit(c, JO_NEGF, r, a, 0, 0, 0, 0, 0); jc_emit(c, JO_JMP, 0, 0, 0, l2, 0, 0, 0);
            jc_lbl(c, l1); jc_emit(c, JO_ADDF, r, a, z, 0, 0, 0, 0); jc_lbl(c, l2);   /* x + 0.0: -0.0 → 0.0, как fabs */
        }
        return r;
    }
    /* min: b < a ? b : a;  max: b > a ? b : a */
    jc_emit(c, ty == JT_I ? JO_CMPI : JO_CMPF, t, b, a, 0, ismin ? JC_LT : JC_GT, 0, 0);
    jc_emit(c, JO_JF, t, 0, 0, l1, 0, 0, 0);
    jc_emit(c, JO_MOV, r, b, 0, 0, 0, 0, 0); jc_emit(c, JO_JMP, 0, 0, 0, l2, 0, 0, 0);
    jc_lbl(c, l1); jc_emit(c, JO_MOV, r, a, 0, 0, 0, 0, 0); jc_lbl(c, l2);
    return r;
}
static int jc_inline(JC *c, Fn *f, Clause *cl, int gid, const int *as);
static int jc_call(JC *c, Node *n) {
    Node *cal = n->a; int nvflag = c->novalok; c->novalok = 0;
    if (cal->type != N_IDENT) { jc_fail(c, "call of a non-name"); return 0; }
    Str *name = cal->name;
    JScope *fl = jc_local(c, name); Env *cenv = c->fenv; int csrc = c->src;
    if (fl && fl->ty == 13) { name = fl->an; cenv = fl->ae; csrc = fl->asrc; }   /* вызов параметра-функции: та, что передал вызывающий */
    else if (fl || name == c->pname) { jc_fail(c, "call of a local"); return 0; }
    int cr = 0; Var *v = env_find_o(cenv, name, &cr, c->vm->own);
    if (!v) { jc_fail(c, "call of an undefined name"); return 0; }
    if (v->v.t == T_NAT) { if (fl) { jc_fail(c, "builtin passed as an argument"); return 0; } return jc_native(c, n, v->v.u.nat); }
    if (v->v.t != T_FN) { jc_fail(c, "call of a non-function"); return 0; }
    Fn *f = v->v.u.fn;
    if (f->target || !(f->onlysyn || (!f->multi && f->ncl == 1))) { jc_fail(c, "call of a bound/multi-clause function"); return 0; }
    Clause *cl = &f->cl[0];
    if (!cl->simple) clause_classify(cl);
    if (cl->simple != 1 || cl->async) { jc_fail(c, "call of an unsupported function"); return 0; }
    if (n->n != cl->np) { jc_fail(c, "argument count differs"); return 0; }
    if (cl == c->root) {   /* рекурсивный вызов компилируемой функции */
        if (c->nstk) { jc_fail(c, "recursive function"); return 0; }
        int ra[8];
        for (int i = 0; i < n->n; i++) { ra[i] = jc_expr(c, n->list[i]); if (!c->ok) return 0; if (c->sty[ra[i]] != c->k->pty[i]) { jc_fail(c, "recursive call changes an argument type"); return 0; } }
        int base = -1;
        for (int i = 0; i < n->n; i++) { int d = jc_slot(c, c->k->pty[i]); if (i == 0) base = d; jc_emit(c, JO_MOV, d, ra[i], 0, 0, 0, 0, 0); }
        int res = jc_slot(c, c->rty); jc_emit(c, JO_CALLS, res, base, 0, n->n, 0, 0, 0); c->selfcalls++;
        return c->ok ? res : 0;
    }
    for (int i = 0; i < c->nstk; i++) if (c->stk[i] == cl) { jc_fail(c, "recursive function"); return 0; }
    if (c->nstk >= JIT_MAXINL) { jc_fail(c, "calls nested too deep"); return 0; }
    int as[8]; JScope alv[8]; int hasal[8]; memset(hasal, 0, sizeof hasal);
    for (int i = 0; i < n->n; i++) {
        Node *an = n->list[i];
        if (an->type == N_IDENT) {   /* массив (или ASCII-строка) переменной передаётся по ссылке */
            JScope *l = jc_local(c, an->name);
            if (l && (l->ty == 10 || l->ty == 13 || l->ty == 14)) { alv[i] = *l; hasal[i] = 1; as[i] = 0; continue; }
            if (!l && an->name != c->pname) {
                int cr2 = 0; Var *av = env_find_o(c->fenv, an->name, &cr2, c->vm->own);
                if (av && av->v.t == T_OBJ) {   /* объект передаётся по имени: p.x в теле — поле объекта вызывающего */
                    JScope *a4 = &alv[i]; memset(a4, 0, sizeof *a4); a4->ty = 14; a4->an = an->name; a4->ae = c->fenv; a4->asrc = c->src; hasal[i] = 1; as[i] = 0; continue;
                }
                if (av && av->v.t == T_FN) {   /* функция передаётся по имени: в теле вызов параметра подставляет именно её */
                    JScope *a3 = &alv[i]; memset(a3, 0, sizeof *a3); a3->ty = 13; a3->an = an->name; a3->ae = c->fenv; a3->asrc = c->src; hasal[i] = 1; as[i] = 0; continue;
                }
                if (av && (av->v.t == T_ARR || av->v.t == T_STR)) {
                    int fi = jc_free2(c, an->name, NULL, 0); if (!c->ok) return 0;
                    if (fi < 0 || !c->k->fv[fi].isarr) { jc_fail(c, "argument is not an array"); return 0; }
                    JScope *a2 = &alv[i]; memset(a2, 0, sizeof *a2); a2->ty = 10; a2->slot = fi; a2->an = an->name; a2->ae = c->fenv; a2->asrc = c->src; hasal[i] = 1; as[i] = 0; continue;
                }
            }
        }
        as[i] = jc_expr(c, an); if (!c->ok) return 0;
    }
    int src0 = c->src; c->src = csrc; int gid = jc_guard(c, name, cl, -1); c->src = src0; if (!c->ok) return 0;
    memcpy(c->alv, alv, sizeof alv); memcpy(c->hasal, hasal, sizeof hasal);
    c->callnv = nvflag;
    return jc_inline(c, f, cl, gid, as);
}
/* подстановка тела функции f (одна клауза cl) в место вызова; гарды gid уже заведены, аргументы — слоты as */
static int jc_inline(JC *c, Fn *f, Clause *cl, int gid, const int *as) {
    /* состояние вызывающего */
    Env *sfenv = c->fenv; Str *spn = c->pname; int ssb = c->scbase, ssrc = c->src, sret = c->retslot, sretl = c->retlbl, sl = c->lend, sst = c->lstop, snsc = c->nsc;
    const char *sfn = c->fname; int sline = c->line; c->fname = f->name ? f->name->s : sfn;
    c->fenv = f->env; c->pname = NULL; c->scbase = c->nsc; c->src = gid + 1; c->inlloop[c->inl & 7] = c->nloop; c->inl++; c->stk[c->nstk++] = cl;
    int nvok = c->callnv; c->callnv = 0;
    JScope alc[8]; int hac[8]; memcpy(alc, c->alv, sizeof alc); memcpy(hac, c->hasal, sizeof hac); memset(c->hasal, 0, sizeof c->hasal);
    for (int i = 0; c->ok && i < cl->np; i++) {
        if (c->nsc >= 64) { jc_fail(c, "too many locals"); break; }
        if (hac[i]) { alc[i].name = cl->params[i]->name; c->sc[c->nsc++] = alc[i]; continue; }
        int d = jc_slot(c, c->sty[as[i]]); jc_emit(c, JO_MOV, d, as[i], 0, 0, 0, 0, 0);
        c->sc[c->nsc].name = cl->params[i]->name; c->sc[c->nsc].slot = d; c->sc[c->nsc].ty = c->sty[as[i]]; c->sc[c->nsc].mut = 1; c->nsc++;
    }
    c->retslot = -1; c->retlbl = jc_label(c);
    int val = -1;
    if (c->ok) {
        if (cl->isBlock) val = jc_blockval(c, cl->body, cl->nbody); else if (cl->expr) val = jc_val(c, cl->expr); else jc_fail(c, "empty function");
    }
    if (c->ok && val >= 0) jc_mov_ret(c, val);
    if (c->ok) { jc_lbl(c, c->retlbl); if (c->retslot < 0) { if (nvok) { int z = jc_slot(c, JT_I); jc_emit(c, JO_CI, z, 0, 0, 0, 0, 0, 0); c->retslot = z; } else jc_fail(c, "function returns no value"); } }
    int res = c->retslot;
    c->fname = sfn; c->line = sline;
    c->nstk--; c->inl--; c->fenv = sfenv; c->pname = spn; c->scbase = ssb; c->src = ssrc; c->retslot = sret; c->retlbl = sretl; c->lend = sl; c->lstop = sst; c->nsc = snsc;
    return c->ok ? res : 0;
}
/* выполняется ли следующая команда ядра на каждом проходе: перед ней нет прыжка за это место и нет stop/next */
static int jc_unconditional(const JC *c) {
    const JKern *k = c->k;
    for (int i = 0; i < k->n; i++) {
        int op = k->code[i].op;
        if (op == JO_STOP || op == JO_CONT) return 0;
        if (op != JO_JMP && op != JO_JT && op != JO_JF) continue;
        int seen = 0; for (int q = 0; q < k->n; q++) if (k->code[q].op == JO_LBL && k->code[q].d == (int)k->code[i].imm) { seen = 1; break; }
        if (!seen) return 0;
    }
    return 1;
}
/* p := [x: .., y: ..] или p := f(p) с таким же набором числовых полей: объект «раскладывается» по полям.
   При входе в ядро переменная получает свою копию объекта, дальше поля пишутся в неё — без выделения на каждом проходе */
static void jc_objassign(JC *c, Str *name, Obj *o, Node *rhs) {
    JKern *k = c->k;
    if (o->type || o->dirty || o->w || o->n < 1 || o->n > 8) { jc_fail(c, "unsupported object"); return; }
    for (int i = 0; i < o->n; i++) if (!vt_ty(o->v[i].t)) { jc_fail(c, "object field is not a number"); return; }
    Env *sfenv = c->fenv; Str *spn = c->pname; int ssb = c->scbase, ssrc = c->src, sret = c->retslot, sretl = c->retlbl, snsc = c->nsc, sinl = c->inl, sstk = c->nstk;
    Node *lit = rhs;
    if (rhs->type == N_CALL) {   /* функция, тело которой заканчивается литералом объекта */
        if (rhs->a->type != N_IDENT || jc_local(c, rhs->a->name) || rhs->a->name == c->pname) { jc_fail(c, "unsupported object value"); return; }
        int cr = 0; Var *v = env_find_o(c->fenv, rhs->a->name, &cr, c->vm->own);
        if (!v || v->v.t != T_FN) { jc_fail(c, "unsupported object value"); return; }
        Fn *f = v->v.u.fn;
        if (f->target || !(f->onlysyn || (!f->multi && f->ncl == 1))) { jc_fail(c, "call of a bound/multi-clause function"); return; }
        Clause *cl = &f->cl[0];
        if (!cl->simple) clause_classify(cl);
        if (cl->simple != 1 || cl->async || rhs->n != cl->np || c->nstk >= JIT_MAXINL) { jc_fail(c, "call of an unsupported function"); return; }
        lit = cl->isBlock ? (cl->nbody > 0 ? cl->body[cl->nbody - 1] : NULL) : cl->expr;
        if (!lit || lit->type != N_OBJ) { jc_fail(c, "function does not end with an object"); return; }
        JScope par[8];
        for (int i = 0; i < rhs->n; i++) {
            Node *an = rhs->list[i]; JScope *a = &par[i]; memset(a, 0, sizeof *a); a->mut = 0;
            if (an->type == N_IDENT && !jc_local(c, an->name)) {
                int cr2 = 0; Var *av = env_find_o(c->fenv, an->name, &cr2, c->vm->own);
                if (av && av->v.t == T_OBJ) { a->ty = 14; a->an = an->name; a->ae = c->fenv; a->asrc = c->src; continue; }
            }
            int val = jc_expr(c, an); if (!c->ok) return;
            a->ty = c->sty[val]; a->slot = jc_slot(c, a->ty); a->mut = 1; jc_emit(c, JO_MOV, a->slot, val, 0, 0, 0, 0, 0);
        }
        int gid = jc_guard(c, rhs->a->name, cl, -1); if (!c->ok) return;
        c->fenv = f->env; c->pname = NULL; c->scbase = c->nsc; c->src = gid + 1; c->inlloop[c->inl & 7] = c->nloop; c->inl++; c->stk[c->nstk++] = cl;
        for (int i = 0; i < cl->np; i++) {
            if (c->nsc >= 64) { jc_fail(c, "too many locals"); break; }
            par[i].name = cl->params[i]->name; c->sc[c->nsc++] = par[i];
        }
        c->retslot = -1; c->retlbl = jc_label(c);
        if (cl->isBlock) for (int i = 0; c->ok && i < cl->nbody - 1; i++) jc_stmt(c, cl->body[i]);
        if (c->ok && c->retslot >= 0) jc_fail(c, "return inside a function that builds an object");
    } else if (rhs->type != N_OBJ) { jc_fail(c, "unsupported object value"); return; }
    int tmp[8];
    if (c->ok && lit->n != o->n) jc_fail(c, "object fields differ");
    for (int i = 0; c->ok && i < o->n; i++) {
        Node *p = lit->list[i];
        if (p->flag || p->name != o->k[i]) { jc_fail(c, "object fields differ"); break; }
        int v = jc_expr(c, p->a); if (!c->ok) break;
        if (c->sty[v] != vt_ty(o->v[i].t)) { jc_fail(c, "field changes type"); break; }
        tmp[i] = jc_slot(c, c->sty[v]); jc_emit(c, JO_MOV, tmp[i], v, 0, 0, 0, 0, 0);   /* все значения вычислены до первой записи */
    }
    c->fenv = sfenv; c->pname = spn; c->scbase = ssb; c->src = ssrc; c->retslot = sret; c->retlbl = sretl; c->nsc = snsc; c->inl = sinl; c->nstk = sstk;
    if (c->ok && !jc_unconditional(c)) jc_fail(c, "object is replaced only sometimes");
    for (int i = 0; c->ok && i < o->n; i++) {
        int f = jc_free2(c, name, o->k[i], 1); if (f < 0) { if (c->ok) jc_fail(c, "undefined object"); return; }
        JFV *fv = &k->fv[f];
        if (fv->isarr || fv->direct) { jc_fail(c, "object is both replaced and changed in place"); return; }
        fv->fresh = 1; fv->oi = i; fv->on = o->n;
        jc_emit(c, JO_MOV, fv->slot, tmp[i], 0, 0, 0, 0, 0);
    }
}
/* цикл по литеральному массиву целых или коротких массивов целых: тело подставляется по разу на элемент */
static int jc_constint(Node *e) { return (e->type == N_INT && e->v.t == T_INT) || (e->type == N_UN && e->op == OP_NEG && e->a->type == N_INT && e->a->v.t == T_INT); }
static void jc_unroll(JC *c, Node *s) {
    Node *src = s->a, *fn = s->b;
    if (!fn || fn->type != N_LAMBDA || fn->ncl != 1) { jc_fail(c, "inner loop body"); return; }
    Clause *cl = &fn->cl[0];
    if (!cl->simple) clause_classify(cl);
    if (cl->simple != 1 || cl->np != 1 || cl->async) { jc_fail(c, "unsupported inner loop body"); return; }
    int n = src->n, sub = 0;
    if (n < 1 || n > 16) { jc_fail(c, "literal array size"); return; }
    if (src->list[0]->type == N_ARR) { sub = src->list[0]->n; if (sub < 1 || sub > 4) { jc_fail(c, "literal row size"); return; } }
    for (int i = 0; i < n; i++) {
        Node *e = src->list[i];
        if (sub) { if (e->type != N_ARR || e->n != sub) { jc_fail(c, "literal rows differ"); return; } for (int j = 0; j < sub; j++) if (!jc_constint(e->list[j])) { jc_fail(c, "literal row element"); return; } }
        else if (!jc_constint(e)) { jc_fail(c, "literal array element"); return; }
    }
    int lout = jc_label(c), sl = c->lend, sst = c->lstop, mark = c->nsc, mc = c->ncarr;
    if (c->nsc >= 64 || (sub && c->ncarr >= 8)) { jc_fail(c, "too many locals"); return; }
    for (int i = 0; i < n && c->ok; i++) {
        int lcont = jc_label(c);
        if (sub) {
            for (int j = 0; j < 4; j++) c->carr[c->ncarr][j] = -1;
            for (int j = 0; j < sub; j++) { int v = jc_expr(c, src->list[i]->list[j]); if (!c->ok) return; c->carr[c->ncarr][j] = v; }
            c->sc[c->nsc].slot = c->ncarr; c->sc[c->nsc].ty = 9; c->ncarr++;
        } else { int v = jc_expr(c, src->list[i]); if (!c->ok) return; c->sc[c->nsc].slot = v; c->sc[c->nsc].ty = JT_I; }
        c->sc[c->nsc].name = cl->params[0]->name; c->sc[c->nsc].mut = 0; c->nsc++;
        c->lend = lcont; c->lstop = lout;
        if (cl->isBlock) jc_block(c, cl->body, cl->nbody); else if (cl->expr) jc_stmt(c, cl->expr);
        c->nsc = mark; c->ncarr = mc;
        jc_lbl(c, lcont);
    }
    c->lend = sl; c->lstop = sst;
    jc_lbl(c, lout);
}
static void jc_loop(JC *c, Node *s) {
    // циклы внутри встроенной функции разрешены
    if (c->nloop >= JIT_MAXNEST) { jc_fail(c, "loops nested too deep"); return; }
    if (s->flag || s->op) { jc_fail(c, "::par or pair loop"); return; }
    Node *src = s->a, *fn = s->b;
    if (src->type == N_ARR) { jc_unroll(c, s); return; }
    if (src->type != N_CALL || src->a->type != N_IDENT || src->n < 1 || src->n > 3) { jc_fail(c, "inner loop is not over range(...)"); return; }
    if (!fn || fn->type != N_LAMBDA || fn->ncl != 1) { jc_fail(c, "inner loop body"); return; }
    Clause *cl = &fn->cl[0];
    if (!cl->simple) clause_classify(cl);
    if (cl->simple != 1 || cl->np != 1 || cl->async) { jc_fail(c, "unsupported inner loop body"); return; }
    Str *nm = src->a->name;
    if (jc_local(c, nm) || nm == c->pname) { jc_fail(c, "range is shadowed"); return; }
    int cr = 0; Var *rv = env_find_o(c->fenv, nm, &cr, c->vm->own);
    if (!rv || rv->v.t != T_NAT || !NATNAMES[rv->v.u.nat] || strcmp(NATNAMES[rv->v.u.nat], "range")) { jc_fail(c, "range is not the builtin"); return; }
    jc_guard(c, nm, NULL, rv->v.u.nat); if (!c->ok) return;
    int64_t stepv = 1; int stepslot = -1, neg = 0;
    if (src->n == 3) {
        Node *st = src->list[2];
        if (st->type == N_INT && st->v.t == T_INT) { if (st->v.u.i == 0) { jc_fail(c, "inner range step is 0"); return; } stepv = st->v.u.i; neg = stepv < 0; }
        else if (st->type == N_UN && st->op == OP_NEG && st->a && st->a->type == N_INT && st->a->v.t == T_INT && st->a->v.u.i > 0) { stepv = -st->a->v.u.i; neg = 1; }
        else {   /* шаг считается во время выполнения: должен быть целым > 0, иначе откат (DIVI откатывает на делителе <= 0) */
            stepslot = jc_expr(c, st); if (!c->ok) return;
            if (c->sty[stepslot] != JT_I) { jc_fail(c, "inner range step must be an int"); return; }
            int one = jc_slot(c, JT_I); jc_emit(c, JO_CI, one, 0, 0, 1, 0, 0, 0);
            int chk = jc_slot(c, JT_I); jc_emit(c, JO_DIVI, chk, one, stepslot, 0, 0, 0, 0);
        }
    }
    int lo, hi;
    if (src->n == 1) { lo = jc_slot(c, JT_I); jc_emit(c, JO_CI, lo, 0, 0, 0, 0, 0, 0); hi = jc_expr(c, src->list[0]); }
    else { lo = jc_expr(c, src->list[0]); if (!c->ok) return; hi = jc_expr(c, src->list[1]); }
    if (!c->ok) return;
    if (c->sty[lo] != JT_I || c->sty[hi] != JT_I) { jc_fail(c, "inner range bounds must be ints"); return; }
    int iv = jc_slot(c, JT_I), hs = jc_slot(c, JT_I);
    jc_emit(c, JO_MOV, iv, lo, 0, 0, 0, 0, 0); jc_emit(c, JO_MOV, hs, hi, 0, 0, 0, 0, 0);   /* граница берётся один раз */
    int ltop = jc_label(c), lcont = jc_label(c), lout = jc_label(c);
    int sl = c->lend, sst = c->lstop, mark = c->nsc;
    if (c->nsc >= 64) { jc_fail(c, "too many locals"); return; }
    jc_lbl(c, ltop);
    int cmp = jc_bin(c, neg ? OP_GT : OP_LT, iv, hs, 0, 0); if (!c->ok) return;
    jc_emit(c, JO_JF, cmp, 0, 0, lout, 0, 0, 0);
    c->sc[c->nsc].name = cl->params[0]->name; c->sc[c->nsc].slot = iv; c->sc[c->nsc].ty = JT_I; c->sc[c->nsc].mut = 0; c->nsc++;
    c->lend = lcont; c->lstop = lout; c->nloop++;
    if (cl->isBlock) jc_block(c, cl->body, cl->nbody); else if (cl->expr) jc_stmt(c, cl->expr);
    c->nloop--; c->lend = sl; c->lstop = sst; c->nsc = mark;
    if (!c->ok) return;
    jc_lbl(c, lcont);
    int nx = stepslot >= 0 ? jc_bin(c, OP_ADD, iv, stepslot, 0, 0) : jc_bin(c, OP_ADD, iv, 0, 1, stepv); if (!c->ok) return;
    jc_emit(c, JO_MOV, iv, nx, 0, 0, 0, 0, 0);
    jc_emit(c, JO_JMP, 0, 0, 0, ltop, 0, 0, 0);
    jc_lbl(c, lout);
    c->k->nest = 1;
}
static void jc_stmt(JC *c, Node *s) {
    if (!c->ok) return;
    if (s->line) c->line = s->line;
    switch (s->type) {
        case N_FOREACH: jc_loop(c, s); return;
        case N_ASSIGN: jc_assign(c, s); return;
        case N_IS: jc_is(c, s); return;
        case N_CTL:
            if (c->inl && c->nloop <= c->inlloop[(c->inl - 1) & 7]) { jc_fail(c, "next/stop inside a function"); return; }   /* разрешено, только если внутренний цикл сам лежит внутри встроенной функции */
            if (s->flag == 1) jc_emit(c, JO_JMP, 0, 0, 0, c->lend, 0, 0, 0);
            else if (s->flag == 2) jc_emit(c, JO_JMP, 0, 0, 0, c->lstop, 0, 0, 0);
            else jc_fail(c, "unsupported control statement");
            return;
        case N_NONE: return;   /* пустая ветка */
        case N_MATCH: (void)jc_match(c, s, 0); return;
        case N_RETURN: jc_return(c, s); return;
        case N_CALL: c->novalok = 1; (void)jc_expr(c, s); c->novalok = 0; return;
        case N_INT: case N_FLT: case N_BOOL: case N_IDENT: case N_BIN: case N_UN: case N_INDEX: (void)jc_expr(c, s); return;
        default: jc_fail(c, "unsupported statement"); return;
    }
}

/* конвейер: источник (range или числовой массив) → стадии map/filter → тело цикла :: или терминал */
enum { JP_LOOP, JP_SUM, JP_COUNT, JP_AVG, JP_MIN, JP_MAX };
#define JP_MAXST 4
typedef struct JPipe {
    int base, ns, term;   /* base: 0 — range, иначе вид компактного массива */
    struct { int kind; Fn *f; } st[JP_MAXST];   /* kind: SK_MAP или SK_FILTER */
    int64_t lo, hi, step; Arr *arr; Iter *bit;
} JPipe;
static int jc_outcell(JC *c, int idx, int ty) {
    JKern *k = c->k;
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].spec == idx + 1) return i;
    if (k->nfv >= JIT_MAXFV) { jc_fail(c, "too many outer variables"); return 0; }
    JFV *f = &k->fv[k->nfv]; memset(f, 0, sizeof *f); f->spec = idx + 1; f->ty = ty; f->slot = jc_slot(c, ty); f->wr = f->written = 1;
    return k->nfv++;
}
/* элемент после всех стадий: слот и его тип */
static int jc_pipe_prelude(JC *c, JPipe *p) {
    JKern *k = c->k; int v = 0;
    if (p->base) { k->iterk = p->base; k->narr = 1; v = jc_slot(c, ak_ty(p->base)); jc_emit(c, JO_LDEL, v, 0, 0, 0, 0, 0, p->base); }
    for (int si = 0; si < p->ns && c->ok; si++) {
        Fn *f = p->st[si].f;
        if (f->target || f->multi || f->ncl != 1) { jc_fail(c, "stage is a bound/multi-clause function"); return 0; }
        Clause *cl = &f->cl[0];
        if (!cl->simple) clause_classify(cl);
        if (cl->simple != 1 || cl->async || cl->np != 1) { jc_fail(c, "unsupported stage function"); return 0; }
        int gid = jc_guard_stage(c, si, cl); if (!c->ok) return 0;
        int res = jc_inline(c, f, cl, gid, &v); if (!c->ok) return 0;
        if (p->st[si].kind == SK_MAP) {
            if (c->sty[res] != JT_I && c->sty[res] != JT_F && c->sty[res] != JT_B) { jc_fail(c, "map returns a non-number"); return 0; }
            v = res;
        } else {
            if (c->sty[res] != JT_B) { jc_fail(c, "filter predicate is not bool"); return 0; }
            jc_emit(c, JO_JF, res, 0, 0, c->lend, 0, 0, 0);
        }
    }
    return v;
}
static void jc_term(JC *c, int term, int v) {
    int ty = c->sty[v];
    if (term == JP_COUNT) {
        int cf = jc_outcell(c, 0, JT_I), cs = c->k->fv[cf].slot;
        int r = jc_bin(c, OP_ADD, cs, 0, 1, 1); if (!c->ok) return; jc_emit(c, JO_MOV, cs, r, 0, 0, 0, 0, 0); return;
    }
    if (ty != JT_I && ty != JT_F) { jc_fail(c, "terminal over a non-number"); return; }
    int af = jc_outcell(c, 0, ty), cf = jc_outcell(c, 1, JT_I); if (!c->ok) return;
    int as = c->k->fv[af].slot, cs = c->k->fv[cf].slot;
    if (term == JP_SUM || term == JP_AVG) {
        int r = jc_bin(c, OP_ADD, as, v, 0, 0); if (!c->ok) return; jc_emit(c, JO_MOV, as, r, 0, 0, 0, 0, 0);
    } else {
        int first = jc_bin(c, OP_EQ, cs, 0, 1, 0), lset = jc_label(c), lskip = jc_label(c);
        jc_emit(c, JO_JT, first, 0, 0, lset, 0, 0, 0);
        int cmp = jc_bin(c, term == JP_MIN ? OP_LT : OP_GT, v, as, 0, 0); if (!c->ok) return;
        jc_emit(c, JO_JF, cmp, 0, 0, lskip, 0, 0, 0);
        jc_lbl(c, lset); jc_emit(c, JO_MOV, as, v, 0, 0, 0, 0, 0); jc_lbl(c, lskip);
    }
    int r = jc_bin(c, OP_ADD, cs, 0, 1, 1); if (!c->ok) return; jc_emit(c, JO_MOV, cs, r, 0, 0, 0, 0, 0);
}

#define JIT_MAXARGS 5   /* параметров у рекурсивной функции: ctx + 5 аргументов в регистрах (rsi, rdx, rcx, r8, r9 / x1..x5) */
static int jit_debug = -1;
/* Строки a[i] с индексом, не меняющимся во внутреннем цикле, берутся один раз перед циклом (JO_ROW — несколько обращений к памяти и два сохранения в ctx) */
static int jit_op_writes(const JI *j) {
    switch (j->op) { case JO_JT: case JO_JF: case JO_JMP: case JO_LBL: case JO_NOP: case JO_STEL: case JO_PUSH: case JO_STC: case JO_CONT: case JO_STOP: case JO_ROW: case JO_RET: case JO_DEOPT: return 0; default: return 1; }
}
/* Копии «t = a op b; x = t» → «x = a op b». Только для операций, где совпадение приёмника с источником безопасно, и для временных слотов, встречающихся ровно дважды. */
static int jit_count_uses(const JKern *k, int *uses) {   /* обращения к слотам (чтение + запись); 0 — встретилась незнакомая операция */
    memset(uses, 0, sizeof(int) * JIT_MAXSL); uses[0] += 100;
    for (int i = 0; i < k->n; i++) {
        const JI *j = &k->code[i];
        switch (j->op) {
            case JO_CI: case JO_CF: case JO_LDC: uses[j->d]++; break;
            case JO_MOV: case JO_NEGI: case JO_NEGF: case JO_NOT: case JO_I2F: case JO_XS: case JO_RNGF: case JO_F2I: case JO_SQRT: case JO_LDM: uses[j->d]++; uses[j->a]++; break;
            case JO_ADDI: case JO_SUBI: case JO_MULI: case JO_MODI: case JO_DIVI: case JO_CMPI: uses[j->d]++; uses[j->a]++; if (!j->ib) uses[j->b]++; break;
            case JO_ADDF: case JO_SUBF: case JO_MULF: case JO_DIVF: case JO_CMPF: uses[j->d]++; uses[j->a]++; uses[j->b]++; break;
            case JO_JT: case JO_JF: uses[j->d]++; break;
            case JO_LDEL: case JO_STEL: case JO_ELV: uses[j->d]++; uses[j->b]++; break;
            case JO_STC: uses[j->a]++; break;
            case JO_PUSH: uses[j->d]++; break;
            case JO_ROW: uses[j->a]++; break;
            case JO_LEN: uses[j->d]++; break;
            case JO_STREQ: uses[j->d]++; break;
            case JO_MATH: uses[j->d]++; uses[j->a]++; uses[j->b]++; break;
            case JO_NOP: case JO_JMP: case JO_LBL: case JO_CONT: case JO_STOP: case JO_DEOPT: break;
            default: return 0;
        }
    }
    return 1;
}
static void jit_coalesce(JKern *k) {
    if (k->fn) return;
    int uses[JIT_MAXSL]; if (!jit_count_uses(k, uses)) return;
    for (int i = 0; i + 1 < k->n; i++) {
        JI *p = &k->code[i], *m = &k->code[i + 1];
        if (m->op != JO_MOV) continue;
        switch (p->op) { case JO_ADDI: case JO_SUBI: case JO_ADDF: case JO_SUBF: case JO_MULF: case JO_DIVF: case JO_I2F: break; default: continue; }
        int t = p->d; if (t == 0 || m->a != t || uses[t] != 2 || m->d == 0 || k->sty[t] != k->sty[m->d]) continue;
        p->d = m->d; m->op = JO_NOP;
    }
}
static void jit_loopdepth(const JKern *k, uint8_t *dep);
/* Константы CI/CF с единственной записью слота, лежащие в цикле, переносятся в начало кода (перед циклами) */
static void jit_hoist_consts(JKern *k) {
    if (k->fn) return;
    int wr[JIT_MAXSL]; memset(wr, 0, sizeof wr);
    for (int i = 0; i < k->n; i++) {
        const JI *j = &k->code[i];
        switch (j->op) {
            case JO_JT: case JO_JF: case JO_JMP: case JO_LBL: case JO_NOP: case JO_STEL: case JO_PUSH: case JO_STC: case JO_CONT: case JO_STOP: case JO_ROW: case JO_DEOPT: break;
            default: wr[j->d]++;
        }
    }
    uint8_t dep[JIT_MAXCODE]; jit_loopdepth(k, dep);
    JI *nc = (JI *)malloc(sizeof(JI) * (size_t)(k->n + 1)); int w = 0;
    for (int i = 0; i < k->n; i++) if ((k->code[i].op == JO_CI || k->code[i].op == JO_CF) && dep[i] > 0 && wr[k->code[i].d] == 1 && k->code[i].d != 0) nc[w++] = k->code[i];
    int nh = w;
    if (!nh) { free(nc); return; }
    for (int i = 0; i < k->n; i++) { int mv = (k->code[i].op == JO_CI || k->code[i].op == JO_CF) && dep[i] > 0 && wr[k->code[i].d] == 1 && k->code[i].d != 0; if (!mv) nc[w++] = k->code[i]; }
    memcpy(k->code, nc, sizeof(JI) * (size_t)w); k->n = w; free(nc);
}
/* Сравнение целых, результат которого нужен только следующему JT/JF: бэкенд делает cmp + переход без булева слота */
static void jit_fuse_cmp(JKern *k) {
    k->fuse = (uint8_t *)calloc((size_t)k->n + 1, 1);
    if (!k->fuse || k->fn) return;
    int uses[JIT_MAXSL]; if (!jit_count_uses(k, uses)) return;
    for (int i = 0; i + 1 < k->n; i++) {
        const JI *c = &k->code[i], *b = &k->code[i + 1];
        if (c->op == JO_CMPI && (b->op == JO_JT || b->op == JO_JF) && b->d == c->d && uses[c->d] == 2) k->fuse[i] = 1;
    }
}
static int jit_hoist_rows(JKern *k) {
    for (int round = 0; round < 8; round++) {
        int lp[256]; for (int i = 0; i < 256; i++) lp[i] = -1;
        for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_LBL && k->code[i].d >= 0 && k->code[i].d < 256) lp[k->code[i].d] = i;
        int found = 0, L = 0, M = 0; int mv[64], nmv = 0;
        for (int m = 0; m < k->n && !found; m++) {
            if (k->code[m].op != JO_JMP) continue;
            int l = (int)k->code[m].imm; if (l < 0 || l >= 256 || lp[l] < 0 || lp[l] > m) continue;
            L = lp[l]; M = m; nmv = 0;
            for (int pc = L + 1; pc < M && nmv < 64; pc++) {
                JI *j = &k->code[pc]; if (j->op != JO_ROW) continue;
                int bad = 0;
                for (int q = L; q <= M && !bad; q++) {
                    JI *o = &k->code[q];
                    if (jit_op_writes(o) && o->d == j->a) bad = 1;                       /* индекс меняется в цикле */
                    if (o->op == JO_ROW && o->d == j->b) bad = 1;                        /* источник — строка, получаемая в цикле */
                    if (q < pc && (o->op == JO_JT || o->op == JO_JF || o->op == JO_JMP) && o->imm >= 0 && o->imm < 256 && lp[o->imm] > pc) bad = 1;   /* ветвление: строка берётся не на каждом проходе */
                }
                if (!bad) mv[nmv++] = pc;
            }
            if (nmv) found = 1;
        }
        if (!found) break;
        if (k->n + nmv > JIT_MAXCODE) return 0;
        JI *nc = (JI *)malloc(sizeof(JI) * (size_t)(k->n + nmv)); int w = 0, mi = 0;
        for (int i = 0; i < k->n; i++) {
            if (i == L) for (int q = 0; q < nmv; q++) nc[w++] = k->code[mv[q]];
            if (mi < nmv && i == mv[mi]) { mi++; memset(&nc[w], 0, sizeof(JI)); nc[w].op = JO_NOP; w++; continue; }
            nc[w++] = k->code[i];
        }
        memcpy(k->code, nc, sizeof(JI) * (size_t)w); k->n = w; free(nc);
    }
    return 1;
}
static int jit_why_on(void);
static JKern *jit_compile(VM *vm, Clause *cl, Env *fenv, Str *pname, Arr *iter, JPipe *pipe) {
    if (jit_debug < 0) jit_debug = getenv("PRISM_JITDEBUG") != NULL;
    JKern *k = (JKern *)calloc(1, sizeof *k);
    k->code = (JI *)malloc(sizeof(JI) * JIT_MAXCODE);
    k->pipek = pipe != NULL;
    JC c; memset(&c, 0, sizeof c); c.vm = vm; c.fenv = fenv; c.k = k; c.pname = pname; c.ok = 1;
    jc_slot(&c, JT_I);   /* слот 0 — переменная цикла (для цикла по массиву — номер элемента) */
    if (iter) {   /* arr::x — элемент x берётся из массива (ctx->araw[0]) в начале каждой итерации */
        k->iterk = iter->kind ? iter->kind : 9; k->narr = 1;
        int ty = iter->kind ? ak_ty(iter->kind) : JT_C, ev = jc_slot(&c, ty);
        if (iter->kind) jc_emit(&c, JO_LDEL, ev, 0, 0, 0, 0, 0, iter->kind);
        else {
            int p = jc_slot(&c, JT_I), ln = jc_slot(&c, JT_I), sp = jc_slot(&c, JT_I), by = jc_slot(&c, JT_I), one = jc_slot(&c, JT_B), l1 = jc_label(&c);
            jc_emit(&c, JO_ELV, p, 0, 0, 0, 0, 0, 0);
            jc_emit(&c, JO_LDM, ln, p, 0, (int64_t)offsetof(Str, len), 0, 0, 4);
            jc_emit(&c, JO_LDM, sp, p, 0, (int64_t)offsetof(Str, s), 0, 0, 8);
            jc_emit(&c, JO_LDM, by, sp, 0, 0, 0, 0, 1);
            jc_emit(&c, JO_CMPI, one, ln, 0, 1, JC_EQ, 1, 0);
            jc_emit(&c, JO_CI, ev, 0, 0, -1, 0, 0, 0);          /* многобайтный символ или пустая строка: код -1, ни с каким ASCII-литералом не совпадёт */
            jc_emit(&c, JO_JF, one, 0, 0, l1, 0, 0, 0);
            jc_emit(&c, JO_MOV, ev, by, 0, 0, 0, 0, 0);
            jc_lbl(&c, l1);
            c.ischv[ev] = 1;
        }
        c.sc[0].name = pname; c.sc[0].slot = ev; c.sc[0].ty = ty; c.sc[0].mut = 1; c.nsc = 1; c.pname = NULL;
    }
    c.lend = jc_label(&c); c.lstop = jc_label(&c);
    if (pipe) {
        k->term = pipe->term;
        int v = jc_pipe_prelude(&c, pipe);
        if (c.ok && pipe->term) jc_term(&c, pipe->term, v);
        else if (c.ok) {   /* тело цикла: параметр — изменяемая копия элемента */
            int ty = c.sty[v], ev = jc_slot(&c, ty); jc_emit(&c, JO_MOV, ev, v, 0, 0, 0, 0, 0);
            c.sc[0].name = pname; c.sc[0].slot = ev; c.sc[0].ty = ty; c.sc[0].mut = 1; c.nsc = 1; c.pname = NULL;
        }
    }
    /* пролог: свободные переменные загружаются при входе (LDC), поэтому их слоты заводятся по мере обнаружения в теле */
    if (!cl || (pipe && pipe->term)) {}
    else if (cl->isBlock) jc_block(&c, cl->body, cl->nbody);
    else if (cl->expr) jc_stmt(&c, cl->expr);
    if (c.ok) {
        jc_lbl(&c, c.lend);
        for (int i = 0; i < k->nfv; i++) if (k->fv[i].written) jc_emit(&c, JO_STC, i, k->fv[i].slot, 0, 0, 0, 0, 0);
        jc_emit(&c, JO_CONT, 0, 0, 0, 0, 0, 0, 0);
        jc_lbl(&c, c.lstop);
        for (int i = 0; i < k->nfv; i++) if (k->fv[i].written) jc_emit(&c, JO_STC, i, k->fv[i].slot, 0, 0, 0, 0, 0);
        jc_emit(&c, JO_STOP, 0, 0, 0, 0, 0, 0, 0);
    }
    if (c.ok) { memcpy(k->sty, c.sty, sizeof k->sty); jit_coalesce(k); }
    if (c.ok) jit_hoist_consts(k);
    if (c.ok) c.ok = jit_hoist_rows(k) ? 1 : (c.why = "body too large", 0);
    if (c.ok) {   /* LDC для всех скалярных свободных переменных — в начало кода */
        int nl = 0; for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) nl++;
        JI hoist[JIT_MAXAR]; int nh = 0;   /* строки по индексу, не меняющемуся в цикле, берутся один раз перед циклом */
        for (int i = 0; i < k->n && nh < JIT_MAXAR; i++) {
            JI *j = &k->code[i]; if (j->op != JO_ROW) continue;
            for (int q = 0; q < k->nfv; q++) if (!k->fv[q].isarr && !k->fv[q].written && k->fv[q].slot == j->a) { hoist[nh] = *j; hoist[nh++].cc = 1; j->op = JO_NOP; break; }
        }
        if (k->n + nl + nh > JIT_MAXCODE) c.ok = 0, c.why = "body too large";
        else {
            memmove(k->code + nl + nh, k->code, sizeof(JI) * (size_t)k->n);
            int p = 0; for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) {
                JI *j = &k->code[p++]; memset(j, 0, sizeof *j); j->op = JO_LDC; j->d = k->fv[i].slot; j->a = i; j->g = (uint8_t)k->fv[i].ty;
            }
            for (int i = 0; i < nh; i++) k->code[p++] = hoist[i];
            k->n += nl + nh;
        }
    }
    if (c.ok) jit_fuse_cmp(k);
    k->logcap = k->nest ? JIT_LOGCAP : k->nstore + 1;
    if (c.ok) { memcpy(k->sty, c.sty, sizeof k->sty); for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) k->nldc++; }
    if (c.ok) {
        k->lblpos = (int *)malloc(sizeof(int) * (size_t)(k->nlbl + 1));
        for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_LBL) k->lblpos[k->code[i].d] = i;
    }
    if (jit_debug) fprintf(stderr, "[jit] %s line %d: %s%s%s (%d ops, %d slots)\n", pipe ? "pipeline" : "loop", !cl ? 0 : cl->isBlock && cl->nbody ? cl->body[0]->line : cl->expr ? cl->expr->line : 0,
                           c.ok ? "compiled" : "refused: ", c.ok ? "" : c.why, "", k->n, k->nslots);
    k->dline = !cl ? 0 : cl->isBlock && cl->nbody ? cl->body[0]->line : cl->expr ? cl->expr->line : 0;
    if (jit_why_on()) {
        int ln = k->dline;
        const char *what = pipe ? "pipeline" : "loop";
        if (!c.ok) fprintf(stderr, "jit-why: line %d: %s not compiled: %s (line %d%s%s)\n", ln, what, c.why, c.why_line ? c.why_line : ln, c.why_fn ? ", in " : "", c.why_fn ? c.why_fn : "");
        else if (k->nrare) fprintf(stderr, "jit-why: line %d: %s compiled; the branch at line %d stays in the interpreter: %s (line %d%s%s)\n", ln, what, k->rline, k->rwhy, k->rcline, k->rfn ? ", in " : "", k->rfn ? k->rfn : "");
        else fprintf(stderr, "jit-why: line %d: %s compiled\n", ln, what);
    }
    if (!c.ok) { free(k->code); free(k); return NULL; }
    return k;
}

/* деление на постоянную степень двойки: если в слот только пишут одну и ту же такую константу — возвращает показатель, иначе -1.
   Тогда машинный код обходится сдвигом (для положительного делителя сдвиг со знаком — это и есть округление вниз). */
static int jit_pow2_slot(const JKern *k, int sl) {
    if (sl <= 0 || sl < k->np) return -1;
    int64_t v = 0;
    for (int i = 0; i < k->n; i++) {
        const JI *j = &k->code[i]; if (j->d != sl) continue;
        if (j->op != JO_CI || j->imm <= 0 || (j->imm & (j->imm - 1)) || (v && v != j->imm)) return -1;
        v = j->imm;
    }
    if (!v) return -1;
    int e = 0; while (((int64_t)1 << e) != v) e++;
    return e;
}
/* Хвостовой самовызов: после CALLS результат только копируется (MOV) и уходит по JMP/метке в RET — тогда вызов заменяется
   присваиванием параметров и прыжком на начало: ни кадра, ни проверки стека, глубина рекурсии не растёт.
   Аргументы уже лежат в свежих слотах base..base+np-1, поэтому копирование в параметры (слоты 0..np-1) безопасно. */
static int jit_tail_ok(const JKern *k, int i, int retlbl) {
    int alias[16], na = 0; alias[na++] = k->code[i].d;
    int pc = i + 1;
    for (int steps = 0; steps < 64 && pc < k->n; steps++) {
        const JI *j = &k->code[pc];
        switch (j->op) {
            case JO_NOP: case JO_LBL: pc++; break;
            case JO_MOV: {
                int in = 0; for (int q = 0; q < na; q++) if (alias[q] == j->a) in = 1;
                if (in) { if (na >= 16) return 0; alias[na++] = j->d; }
                pc++; break; }
            case JO_JMP: {
                int l = (int)j->imm, to = -1;
                for (int q = 0; q < k->n; q++) if (k->code[q].op == JO_LBL && k->code[q].d == l) { to = q; break; }
                if (to < 0) return 0;
                pc = to + 1; break; }
            case JO_RET: for (int q = 0; q < na; q++) if (alias[q] == j->a) return 1; return 0;
            default: return 0;
        }
    }
    (void)retlbl; return 0;
}
static void jit_tailcalls(JC *c, JKern *k, int retlbl, int lentry) {
    int ntail = 0; char *tl = (char *)calloc((size_t)k->n + 1, 1); if (!tl) return;
    for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_CALLS && jit_tail_ok(k, i, retlbl)) { tl[i] = 1; ntail++; }
    if (!ntail) { free(tl); return; }
    int extra = 1; for (int i = 0; i < k->n; i++) if (tl[i]) extra += (int)k->code[i].imm + 2;   /* np MOV + ADDI + JMP вместо CALLS, плюс CI перед меткой */
    if (k->n + extra > JIT_MAXCODE) { free(tl); return; }
    /* Предел глубины: интерпретатор оборвал бы такую цепочку RecursionError на maxdepth; ядро делает тот же счёт на свой лад —
       счётчик кадра растёт на каждом прыжке от INT64_MAX - cap, переполнение ADDI даёт отказ, и вызов целиком повторяет интерпретатор. */
    int tcs = jc_slot(c, JT_I); if (!c->ok) { free(tl); return; }
    int cap = c->vm->maxdepth > 4 ? c->vm->maxdepth - 2 : 2;
    JI *nc = (JI *)malloc(sizeof(JI) * (size_t)(k->n + extra + 1)); if (!nc) { free(tl); return; }
    int w = 0;
    for (int i = 0; i < k->n; i++) {
        if (k->code[i].op == JO_LBL && k->code[i].d == lentry) { JI ci; memset(&ci, 0, sizeof ci); ci.op = JO_CI; ci.d = tcs; ci.imm = INT64_MAX - cap; nc[w++] = ci; }
        if (!tl[i]) { nc[w++] = k->code[i]; continue; }
        const JI *cj = &k->code[i]; int np = (int)cj->imm;
        JI sb; memset(&sb, 0, sizeof sb); sb.op = JO_ADDI; sb.d = tcs; sb.a = tcs; sb.ib = 1; sb.imm = 1; nc[w++] = sb;
        for (int q = 0; q < np; q++) { JI m; memset(&m, 0, sizeof m); m.op = JO_MOV; m.d = q; m.a = cj->a + q; nc[w++] = m; }
        JI jm; memset(&jm, 0, sizeof jm); jm.op = JO_JMP; jm.imm = lentry; nc[w++] = jm;
    }
    memcpy(k->code, nc, sizeof(JI) * (size_t)w); k->n = w; free(nc); free(tl);
}

/* целая рекурсивная чистая функция: числа/булевы на входе и на выходе, без записи во внешнее состояние.
   Любой отказ (переполнение, слишком глубокая рекурсия, деление на 0…) — весь вызов заново выполняет интерпретатор: побочных эффектов нет. */
static JKern *jit_compile_fn(VM *vm, Clause *cl, Fn *f, const Value *args, int rty) {
    if (jit_debug < 0) jit_debug = getenv("PRISM_JITDEBUG") != NULL;
    JKern *k = (JKern *)calloc(1, sizeof *k);
    k->code = (JI *)malloc(sizeof(JI) * JIT_MAXCODE);
    JC c; memset(&c, 0, sizeof c); c.vm = vm; c.fenv = f->env; c.k = k; c.ok = 1; c.root = cl; c.rty = rty; c.inl = 1;
    k->fn = 1; k->np = cl->np; k->rty = rty;
    for (int i = 0; i < cl->np; i++) {
        int ty = vt_ty(args[i].t); k->pty[i] = (uint8_t)ty;
        int sl = jc_slot(&c, ty); c.sc[i].name = cl->params[i]->name; c.sc[i].slot = sl; c.sc[i].ty = ty; c.sc[i].mut = 1;
    }
    c.nsc = cl->np;
    jc_guard(&c, f->name, cl, -1);
    c.retslot = jc_slot(&c, rty); c.retlbl = jc_label(&c); c.lend = jc_label(&c); c.lstop = jc_label(&c);
    int lentry = jc_label(&c); jc_lbl(&c, lentry);   /* сюда прыгает хвостовой самовызов */
    int val = -1;
    if (c.ok) { if (cl->isBlock) val = jc_blockval(&c, cl->body, cl->nbody); else if (cl->expr) val = jc_val(&c, cl->expr); else jc_fail(&c, "empty function"); }
    if (c.ok && val >= 0) jc_mov_ret(&c, val);
    if (c.ok) { jc_lbl(&c, c.retlbl); jc_emit(&c, JO_RET, 0, c.retslot, 0, 0, 0, 0, 0); }
    if (c.ok) jit_tailcalls(&c, k, c.retlbl, lentry);
    for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_CALLS) k->ncalls++;
    if (c.ok && !c.selfcalls) jc_fail(&c, "function is not recursive");
    if (c.ok && k->nstore) jc_fail(&c, "function writes to an array");
    for (int i = 0; c.ok && i < k->n; i++) { int o = k->code[i].op; if (o == JO_ROW || o == JO_ELV || o == JO_STEL || o == JO_STC || o == JO_XS || o == JO_RNGF) jc_fail(&c, "function has side effects or row access"); }
    for (int i = 0; c.ok && i < k->nfv; i++) if (!k->fv[i].name || k->fv[i].written || k->fv[i].wr) jc_fail(&c, "function changes outer state");
    if (c.ok) {   /* чтение внешних скаляров — в начало кода (выполняется на каждый вызов) */
        int nl = 0; for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) nl++;
        if (k->n + nl > JIT_MAXCODE) c.ok = 0, c.why = "body too large";
        else {
            memmove(k->code + nl, k->code, sizeof(JI) * (size_t)k->n);
            int p = 0; for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) {
                JI *j = &k->code[p++]; memset(j, 0, sizeof *j); j->op = JO_LDC; j->d = k->fv[i].slot; j->a = i; j->g = (uint8_t)k->fv[i].ty;
            }
            k->n += nl;
        }
    }
    k->logcap = k->nest ? JIT_LOGCAP : k->nstore + 1;
    if (c.ok) { memcpy(k->sty, c.sty, sizeof k->sty); for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) k->nldc++; }
    if (c.ok) {
        k->lblpos = (int *)malloc(sizeof(int) * (size_t)(k->nlbl + 1));
        for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_LBL) k->lblpos[k->code[i].d] = i;
    }
    k->dname = f->name ? f->name->s : "f";
    if (jit_debug) fprintf(stderr, "[jit] function %s: %s%s (%d ops, %d slots)\n", f->name ? f->name->s : "?", c.ok ? "compiled" : "refused: ", c.ok ? "" : c.why, k->n, k->nslots);
    if (!c.ok) { free(k->code); free(k); return NULL; }
    return k;
}

/* привязка: найти переменные, проверить типы и права записи, заполнить JCtx */
typedef struct JUndo { void *p; uint64_t old; int sz; } JUndo;
static __thread JUndo *jlog_buf; static __thread int64_t jlog_cap;
static int jit_logsetup(JKern *k, JCtx *x) {
    int64_t need = k->nstore ? (k->logcap > 0 ? k->logcap : 1) : 0;
    if (need > jlog_cap) { JUndo *nb = (JUndo *)realloc(jlog_buf, (size_t)need * sizeof(JUndo)); if (!nb) return 0; jlog_buf = nb; jlog_cap = need; }
    x->logbase = jlog_buf; x->logend = jlog_buf ? jlog_buf + need : NULL;
    return 1;
}
static Var *jb_find(JKern *k, int ci, VM *vm, Env *e, Str *name, int *cr) {
    if (vm->own != 0 || g_par_active) return env_find_o(e, name, cr, vm->own);
    JBC *b = &k->bc[ci];
    if (b->ok && b->e == e && b->gen == e->gen && b->ep == name->ep) { *cr = b->cr; return b->v; }
    Var *v = env_find_o(e, name, cr, vm->own);
    b->e = e; b->gen = e->gen; b->ep = name->ep; b->v = v; b->cr = v ? *cr : 0; b->ok = 1;
    return v;
}
static int jit_bind(VM *vm, JKern *k, Env *fenv, JCtx *x, Fn **stg) {
    if (vm->prec != 0) return 0;
    Env *envs[JIT_MAXG + 1]; envs[0] = fenv;
    for (int g = 0; g < k->ng; g++) {   /* вызываемые имена по-прежнему ведут к тем же функциям */
        Env *le = envs[k->gsrc[g]]; envs[g + 1] = NULL;
        if (k->gstg[g]) {
            Fn *f = stg ? stg[k->gstg[g] - 1] : NULL;
            if (!f || f->target || f->multi || f->ncl != 1 || &f->cl[0] != k->gcl[g]) return 0;
            envs[g + 1] = f->env; continue;
        }
        if (!le) return 0;
        int cr = 0; Var *v = jb_find(k, g, vm, le, k->gname[g], &cr);
        if (!v) return 0;
        if (k->gnat[g] >= 0) { if (v->v.t != T_NAT || v->v.u.nat != k->gnat[g]) return 0; }
        else {
            if (v->v.t != T_FN) return 0;
            Fn *f = v->v.u.fn;
            if (f->target || f->multi || f->ncl != 1 || &f->cl[0] != k->gcl[g]) return 0;
            envs[g + 1] = f->env;
        }
    }
    for (int i = 0; i < k->nabs; i++) { int cr = 0; Env *e = envs[k->absrc[i]]; if (!e || jb_find(k, JIT_MAXG + i, vm, e, k->absent[i], &cr)) return 0; }
    Var *seen[JIT_MAXFV];
    for (int i = 0; i < k->nfv; i++) {
        JFV *f = &k->fv[i]; int cr = 0;
        if (!f->name) { seen[i] = NULL; x->cell[i] = f->spec ? &x->out[f->spec - 1] : (int64_t *)&vm->rng; continue; }
        Env *e = envs[f->src]; if (!e) return 0;
        Var *v = jb_find(k, JIT_MAXG + 8 + i, vm, e, f->name, &cr);
        seen[i] = v;
        if (!v) return 0;
        if (f->wr && (!v->mut || v->frozen || (cr & 1) || (v >= vm->globals->vars && v < vm->globals->vars + vm->globals->n))) return 0;
        Value *vp = &v->v;
        if (f->fld) { if (v->v.t != T_OBJ) return 0; int fj = obj_find(v->v.u.o, f->fld); if (fj < 0) return 0; vp = &v->v.u.o->v[fj]; }
        if (f->isarr) {
            if (f->ak == JAK_STR) { if (vp->t != T_STR || !str_ascii(vp->u.s)) return 0; x->araw[f->aidx] = vp->u.s->s; x->an[f->aidx] = vp->u.s->len; continue; }
            if (vp->t == T_ARR && !vp->u.a->kind && f->ak) { if (!arr_try_compact(vm, vp->u.a)) return 0; }
            if (vp->t != T_ARR || vp->u.a->kind != f->ak) return 0;
            if (f->rowk && f->rowk != JAK_STR) for (int64_t q = 0; q < vp->u.a->n; q++) if (vp->u.a->g[q].t == T_ARR) arr_try_compact(vm, vp->u.a->g[q].u.a);
            if (f->rowk && (vp->u.a->n > 0 && (vp->u.a->g[0].t != (f->rowk == JAK_STR ? T_STR : T_ARR)))) return 0;
            if (f->rowk == JAK_STR) for (int64_t q = 0; q < vp->u.a->n; q++) if (vp->u.a->g[q].t != T_STR || !str_ascii(vp->u.a->g[q].u.s)) return 0;   /* признак ASCII у каждой строки известен заранее: ядро только сверяет его */
            x->araw[f->aidx] = f->rowk ? (void *)vp->u.a->g : vp->u.a->raw; x->an[f->aidx] = vp->u.a->n; x->acap[f->aidx] = vp->u.a->cap; x->aobj[f->aidx] = vp->u.a;
        } else {
            if (vt_ty(vp->t) != f->ty) return 0;
            x->cell[i] = (int64_t *)&vp->u;
            for (int j = 0; j < i; j++) if (!k->fv[j].isarr && x->cell[j] == x->cell[i] && (f->wr || k->fv[j].wr)) return 0;   /* одна и та же ячейка под разными именами (в том числе поле объекта-двойника) */
        }
    }
    if (!jit_logsetup(k, x)) return 0;
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].fresh) {   /* заменяемые объекты: та же форма, и объект не виден ядру под другим именем */
        JFV *f = &k->fv[i]; Obj *o = seen[i]->v.u.o;
        if (o->type || o->dirty || o->w || o->n != f->on || o->k[f->oi] != f->fld) return 0;
        for (int j = 0; j < k->nfv; j++) if (j != i && k->fv[j].fld && seen[j] != seen[i] && seen[j]->v.u.o == o) return 0;
    }
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].fresh) {   /* последним шагом: переменная получает свою копию объекта */
        int first = 1; for (int j = 0; j < i; j++) if (k->fv[j].fresh && seen[j] == seen[i]) first = 0;
        if (!first) continue;
        Obj *o = seen[i]->v.u.o, *q = (Obj *)amalloc(vm, sizeof(Obj));
        *q = *o; q->cap = o->n < 4 ? 4 : o->n; q->h = NULL; q->hcap = 0;
        q->k = (Str **)amalloc(vm, sizeof(Str *) * (size_t)q->cap); memcpy(q->k, o->k, sizeof(Str *) * (size_t)o->n);
        q->v = (Value *)amalloc(vm, sizeof(Value) * (size_t)q->cap); memcpy(q->v, o->v, sizeof(Value) * (size_t)o->n);
        seen[i]->v.u.o = q;
        for (int j = 0; j < k->nfv; j++) if (k->fv[j].fld && seen[j] == seen[i] && !k->fv[j].isarr) { int fj = obj_find(q, k->fv[j].fld); x->cell[j] = (int64_t *)&q->v[fj].u; }
    }
    for (int i = 0; i < k->narr; i++) if (k->apush[i]) for (int j = 0; j < k->narr; j++) if (j != i && x->aobj[j] == x->aobj[i]) return 0;   /* в массив пишут через +=, а он же читается под другим именем / перебирается */
    return 1;
}
/* длина массивов, в которые ядро добавляло (JO_PUSH), возвращается в Arr */
static void jit_sync(JKern *k, JCtx *x) { for (int i = 0; i < k->narr; i++) if (k->apush[i]) ((Arr *)x->aobj[i])->n = (int)x->an[i]; }
/* откат из-за нехватки ёмкости: буфер удваивается (как в arr_push), ядро входит снова с той же итерации. 0 — растить нечего */
static int jit_grow(VM *vm, JKern *k, JCtx *x) {
    /* Откат вернул длины к началу итерации, поэтому какой именно массив не влез, неизвестно: сначала растут полные,
       если таких нет (в итерации было несколько добавлений) — растут все, в которые ядро пишет через += */
    int any = 0;
    jit_sync(k, x);
    for (int pass = 0; pass < 2 && !any; pass++)
        for (int i = 0; i < k->narr; i++) if (k->apush[i] && (pass || x->an[i] >= x->acap[i])) {
            Arr *a = (Arr *)x->aobj[i];
            if (vm->nmk) esc_container(vm, a);
            int nc = a->cap < 8 ? 16 : a->cap * 2;
            void *nr = noscan(amalloc_nz(vm, ak_size(a->kind) * (size_t)nc));
            memcpy(nr, a->raw, ak_size(a->kind) * (size_t)a->n);
            a->raw = nr; a->cap = nc; x->araw[i] = nr; x->acap[i] = nc; any = 1;
        }
    return any;
}

/* ---------------------------------------------------------------- переносимый исполнитель (режим 1, он же эталон) */
static inline double jd(int64_t b) { double d; memcpy(&d, &b, 8); return d; }
static inline int64_t jb(double d) { int64_t b; memcpy(&b, &d, 8); return b; }
static inline int jit_exec_op(JKern *k, JCtx *x, int64_t *s, const JI *j, int *ppc) {
    switch (j->op) {
                case JO_LDC: { JFV *f = &k->fv[j->a]; if (f->ty == JT_B) s[j->d] = *(int32_t *)x->cell[j->a]; else s[j->d] = *x->cell[j->a]; break; }
                case JO_STC: { JFV *f = &k->fv[j->d]; if (f->ty == JT_B) *(int32_t *)x->cell[j->d] = (int32_t)s[j->a]; else *x->cell[j->d] = s[j->a]; break; }
                case JO_CI: case JO_CF: s[j->d] = j->imm; break;
                case JO_MOV: s[j->d] = s[j->a]; break;
                case JO_ADDI: { int64_t r, b = j->ib ? j->imm : s[j->b]; if (__builtin_add_overflow(s[j->a], b, &r)) return 1; s[j->d] = r; break; }
                case JO_SUBI: { int64_t r, b = j->ib ? j->imm : s[j->b]; if (__builtin_sub_overflow(s[j->a], b, &r)) return 1; s[j->d] = r; break; }
                case JO_MULI: { int64_t r, b = j->ib ? j->imm : s[j->b]; if (__builtin_mul_overflow(s[j->a], b, &r)) return 1; s[j->d] = r; break; }
                case JO_MODI: { int64_t b = j->ib ? j->imm : s[j->b]; if (b <= 0) return 1; int64_t r = s[j->a] % b; if (r < 0) r += b; s[j->d] = r; break; }
                case JO_NEGI: if (s[j->a] == INT64_MIN) return 1; s[j->d] = -s[j->a]; break;
                case JO_ADDF: s[j->d] = jb(jd(s[j->a]) + jd(s[j->b])); break;
                case JO_SUBF: s[j->d] = jb(jd(s[j->a]) - jd(s[j->b])); break;
                case JO_MULF: s[j->d] = jb(jd(s[j->a]) * jd(s[j->b])); break;
                case JO_DIVF: { double y = jd(s[j->b]); if (y == 0) return 1; s[j->d] = jb(jd(s[j->a]) / y); break; }
                case JO_NEGF: s[j->d] = jb(-jd(s[j->a])); break;
                case JO_I2F: { int64_t v = s[j->a]; if (j->g && !(v > -9007199254740992LL && v < 9007199254740992LL)) return 1; s[j->d] = jb((double)v); break; }
                case JO_CMPI: { int64_t a = s[j->a], b = j->ib ? j->imm : s[j->b]; int r;
                    switch (j->cc) { case JC_EQ: r = a == b; break; case JC_NE: r = a != b; break; case JC_LT: r = a < b; break; case JC_GT: r = a > b; break; case JC_LE: r = a <= b; break; default: r = a >= b; }
                    s[j->d] = r; break; }
                case JO_CMPF: { double a = jd(s[j->a]), b = jd(s[j->b]); int r;
                    switch (j->cc) { case JC_EQ: r = a == b; break; case JC_NE: r = a != b; break; case JC_LT: r = a < b; break; case JC_GT: r = a > b; break; case JC_LE: r = a <= b; break; default: r = a >= b; }
                    s[j->d] = r; break; }
                case JO_NOT: s[j->d] = !s[j->a]; break;
                case JO_NOP: break;
                case JO_DEOPT: return 1;
                case JO_SQRT: s[j->d] = jb(sqrt(jd(s[j->a]))); break;
                case JO_MATH: s[j->d] = jb(JIT_MATH[j->g](jd(s[j->a]), jd(s[j->b]))); break;
                case JO_DIVI: { int64_t b = s[j->b]; if (b <= 0) return 1; int64_t q = s[j->a] / b; if (s[j->a] % b < 0) q--; s[j->d] = q; break; }
                case JO_LDM: { const char *p = (const char *)s[j->a]; int64_t v = j->g == 1 ? (int64_t)(unsigned char)p[j->imm] : j->g == 4 ? (int64_t)*(const uint32_t *)(p + j->imm) : *(const int64_t *)(p + j->imm); s[j->d] = v; break; }
                case JO_ELV: {
                    int64_t ix = s[j->b];
                    if (ix < 0 || ix >= x->an[j->a]) return 1;
                    Value *vp = (Value *)x->araw[j->a] + ix;
                    if (vp->t != T_STR) return 1;
                    s[j->d] = (int64_t)(intptr_t)vp->u.s; break; }
                case JO_LEN: s[j->d] = x->an[j->a]; break;
                case JO_STREQ: { const Str *ls = (const Str *)(intptr_t)j->imm; s[j->d] = x->an[j->a] == (int64_t)ls->len && (ls->len == 0 || memcmp(x->araw[j->a], ls->s, (size_t)ls->len) == 0); break; }
                case JO_F2I: { double v = jd(s[j->a]); if (!(v > -9.2e18 && v < 9.2e18)) return 1; s[j->d] = (int64_t)v; break; }
                case JO_ROW: {
                    int64_t ix = s[j->a];
                    if (ix < 0 || ix >= x->an[j->b]) return 1;
                    Value *vp = (Value *)x->araw[j->b] + ix;
                    if ((int)j->g == JAK_STR) { if (vp->t != T_STR || vp->u.s->asc != 1) return 1; x->araw[j->d] = vp->u.s->s; x->an[j->d] = vp->u.s->len; break; }
                    if (vp->t != T_ARR || vp->u.a->kind != (int)j->g) return 1;
                    x->araw[j->d] = vp->u.a->raw; x->an[j->d] = vp->u.a->n; break; }
                case JO_XS: { uint64_t v = (uint64_t)s[j->a]; v ^= v << 13; v ^= v >> 7; v ^= v << 17; s[j->d] = (int64_t)v; break; }
                case JO_RNGF: s[j->d] = jb((double)((uint64_t)s[j->a] >> 11) / 9007199254740992.0); break;
                case JO_JMP: *ppc = k->lblpos[j->imm]; break;
                case JO_JT: if (s[j->d]) *ppc = k->lblpos[j->imm]; break;
                case JO_JF: if (!s[j->d]) *ppc = k->lblpos[j->imm]; break;
                case JO_LBL: break;
                case JO_LDEL: {
                    int64_t ix = s[j->b]; JFV *f = NULL; (void)f;
                    if (ix < 0 || ix >= x->an[j->a]) return 1;
                    int ak = j->g;
                    if (ak == AK_BOOL || ak == JAK_STR) s[j->d] = ((uint8_t *)x->araw[j->a])[ix]; else s[j->d] = ((int64_t *)x->araw[j->a])[ix];
                    break; }
        default: break;
    }
    return 0;
}
static int jit_run_ir(JKern *k, JCtx *x) {
    int64_t s[JIT_MAXSL];
    JUndo *ulog = (JUndo *)x->logbase;
    const JI *code = k->code; int n = k->n;
    int64_t i = x->start, step = x->step, end = x->end;
    for (;;) {
        if (step > 0 ? i >= end : i <= end) return 0;
        s[0] = i; int nu = 0; int pc = 0;
        for (;;) {
            if (pc >= n) return 0;
            const JI *j = &code[pc++];
            switch (j->op) {
                default: if (jit_exec_op(k, x, s, j, &pc)) goto deopt; break;
                case JO_STEL: {
                    int64_t ix = s[j->b];
                    if (ix < 0 || ix >= x->an[j->a] || nu >= k->logcap) goto deopt;
                    int ak = j->g;
                    if (ak == AK_BOOL) { uint8_t *p = (uint8_t *)x->araw[j->a] + ix; ulog[nu].p = p; ulog[nu].old = *p; ulog[nu].sz = 1; nu++; *p = (uint8_t)(s[j->d] != 0); }
                    else { int64_t *p = (int64_t *)x->araw[j->a] + ix; ulog[nu].p = p; ulog[nu].old = (uint64_t)*p; ulog[nu].sz = 8; nu++; *p = s[j->d]; }
                    break; }
                case JO_PUSH: {
                    int64_t n = x->an[j->a];
                    if (nu >= k->logcap) goto deopt;
                    if (n >= x->acap[j->a]) { x->why = 1; goto deopt; }
                    ulog[nu].p = &x->an[j->a]; ulog[nu].old = (uint64_t)n; ulog[nu].sz = 8; nu++;
                    if (j->g == AK_BOOL) ((uint8_t *)x->araw[j->a])[n] = (uint8_t)(s[j->d] != 0); else ((int64_t *)x->araw[j->a])[n] = s[j->d];
                    x->an[j->a] = n + 1; break; }
                case JO_CONT: goto next_iter;
                case JO_STOP: return 1;
            }
            continue;
        deopt:
            if (jit_debug > 0) fprintf(stderr, "[jit] ir deopt pc=%d op=%d i=%lld nu=%d\n", pc - 1, code[pc - 1].op, (long long)i, nu);
            while (nu > 0) { nu--; if (ulog[nu].sz == 1) *(uint8_t *)ulog[nu].p = (uint8_t)ulog[nu].old; else *(uint64_t *)ulog[nu].p = ulog[nu].old; }
            x->deopt_i = i; return 2;
        }
    next_iter:
        if (__builtin_add_overflow(i, step, &i)) return 0;
    }
}

/* рекурсивная функция в исполнителе на C (режим 1, он же эталон для машинного кода). 0 — результат в *res, 1 — отказ */
static int jit_fn_ir(JKern *k, JCtx *x, const int64_t *args, int64_t *res) {
    int64_t need = (int64_t)k->nslots * 8 + 192;
    if (x->depth + need > x->budget) return 1;
    int64_t s[k->nslots];
    for (int i = 0; i < k->np; i++) s[i] = args[i];
    x->depth += need;
    const JI *code = k->code; int n = k->n, pc = 0;
    for (;;) {
        if (pc >= n) { x->depth -= need; return 1; }
        const JI *j = &code[pc++];
        switch (j->op) {
            case JO_CALLS: {
                int64_t a[8], r; for (int q = 0; q < (int)j->imm; q++) a[q] = s[j->a + q];
                if (jit_fn_ir(k, x, a, &r)) { x->depth -= need; return 1; }
                s[j->d] = r; break; }
            case JO_RET: *res = s[j->a]; x->depth -= need; return 0;
            default: if (jit_exec_op(k, x, s, j, &pc)) { x->depth -= need; return 1; }
        }
    }
}

/* --jit-dump DIR: сырые байты машинного кода, по файлу на ядро */
static void jit_dump(const JKern *k, const void *code, size_t len) {
    const char *dir = getenv("PRISM_JITDUMPDIR"); if (!dir || !*dir) return;
    char path[768]; FILE *f = NULL;
    for (int q = 1; q < 1000; q++) {
        char tail[16] = ""; if (q > 1) snprintf(tail, sizeof tail, "_%d", q);
        if (k->fn) snprintf(path, sizeof path, "%s/fn_%.64s%s.bin", dir, k->dname ? k->dname : "f", tail);
        else snprintf(path, sizeof path, "%s/line%d_%s%s.bin", dir, k->dline, k->pipek ? "pipeline" : "loop", tail);
        FILE *old = fopen(path, "rb"); if (old) { fclose(old); continue; }
        f = fopen(path, "wb"); break;
    }
    if (!f) { fprintf(stderr, "jit-dump: cannot write into %s\n", dir); return; }
    fwrite(code, 1, len, f); fclose(f);
    fprintf(stderr, "jit-dump: %s (%zu bytes)\n", path, len);
}
static int jit_native_compile(JKern *k);
static int jit_native_run(JKern *k, JCtx *x);
static int jit_native_run_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res);
static int jit_a64_check_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res, const char *dir);
static int jit_a64_check(JKern *k, JCtx *x, const char *dir);
/* по умолчанию JIT включён там, где есть машинный код (переносимый исполнитель на простых циклах не быстрее интерпретатора) */
#if !defined(PRISM_NO_JIT_NATIVE) && (defined(__aarch64__) || (defined(__x86_64__) && (defined(__linux__) || defined(__APPLE__))))
#define JIT_DEFAULT 2
#else
#define JIT_DEFAULT 0
#endif
static int jit_mode(VM *vm) {
    if (vm->jit < 0) { const char *e = getenv("PRISM_JIT"); vm->jit = e && *e ? atoi(e) : JIT_DEFAULT; }
    return vm->jit;
}
/* 0 — не подошло/деоптимизация (продолжает интерпретатор с it->i), 1 — цикл выполнен целиком */
static int jit_try_pipe(VM *vm, Clause *c, Env *fenv, Iter *it);
static int jit_why_on(void) { static int on = -1; if (on < 0) on = getenv("PRISM_JITWHY") != NULL; return on; }
static int jit_try(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (it->kind == SK_MAP || it->kind == SK_FILTER) return jit_try_pipe(vm, c, fenv, it);
    int isarr = it->kind == SK_ARR, kk = 0;
    if (c->jstate == 2 || vm->wid != 0 || !jit_mode(vm) || (!isarr && (it->kind != SK_RANGE || !it->hasE || it->done)) || c->np != 1 || c->async) return 0;
    if (isarr) {   /* массив чисел/булевых или строк-символов (результат .chars()) */
        Arr *a = it->a; if (!a->kind && a->n >= JIT_MINTRIPS) arr_try_compact(vm, a);
        kk = a->kind ? a->kind : (a->n > 0 && a->g[0].t == T_STR ? 9 : -1);
        if (kk < 0 || (!a->kind && a->n > 0 && a->g[0].t != T_STR)) return 0;
    }
    int64_t st = isarr ? 1 : it->st, span = isarr ? it->a->n - it->i : (st > 0 ? it->e - it->i : it->i - it->e);
    if (span <= 0 || (st > 0 ? st : -st) <= 0) return 0;
    static int mintrips = -1;
    if (mintrips < 0) { const char *e = getenv("PRISM_JITMIN"); mintrips = e ? atoi(e) : JIT_MINTRIPS; }   /* для проверок: PRISM_JITMIN=1 включает JIT и на коротких циклах */
    if (span / (st > 0 ? st : -st) < mintrips) return 0;
    JKern *k = (JKern *)c->jk;
    if (!k) { k = jit_compile(vm, c, fenv, c->params[0]->name, isarr ? it->a : NULL, NULL); if (!k) { c->jstate = 2; return 0; } c->jk = k; }
    if (k->iterk != (isarr ? kk : 0)) return 0;   /* ядро собрано для другого вида цикла */
    JCtx x; memset(&x, 0, sizeof x);
    if (isarr) { x.araw[0] = it->a->kind ? it->a->raw : (void *)it->a->g; x.an[0] = it->a->n; x.aobj[0] = it->a; x.acap[0] = it->a->cap; }
    if (!jit_bind(vm, k, fenv, &x, NULL)) { if (++c->jdeopt > 8) c->jstate = 2; return 0; }
    x.start = it->i; x.end = isarr ? it->a->n : it->e; x.step = st;
    int64_t entry = it->i;
    int r;
    for (;;) {
        if (getenv("PRISM_JITA64")) r = jit_a64_check(k, &x, getenv("PRISM_JITA64"));
        else if (jit_mode(vm) >= 2 && st > 0 && k->mcstate != 2) {
            if (!k->mcstate) k->mcstate = jit_native_compile(k) ? 1 : 2;
            r = k->mcstate == 1 ? jit_native_run(k, &x) : jit_run_ir(k, &x);
        } else r = jit_run_ir(k, &x);
        if (r == 2 && x.why == 1 && jit_grow(vm, k, &x)) { x.why = 0; x.start = x.deopt_i; continue; }
        break;
    }
    jit_sync(k, &x);
    if (k->nrare) {   /* есть ветки для интерпретатора: сколько бы раз ни выходили, лишь бы редко (не чаще 1 раза на 16 итераций) */
        k->niters += ((r == 2 ? x.deopt_i : x.end) - entry) / st;
        if (r != 2) return 1;
        it->i = x.deopt_i;
        if (++k->ndeopt > 8 && k->ndeopt * 16 > k->niters) { c->jstate = 2; if (jit_why_on()) fprintf(stderr, "jit-why: compiled loop switched off: the interpreter-only branch at line %d is taken too often\n", k->rline); }
        else it->resume = 1;
        return 0;
    }
    if (r == 2) { if (jit_debug > 0) fprintf(stderr, "[jit] deopt at i=%lld (loop %p)\n", (long long)x.deopt_i, (void *)c); it->i = x.deopt_i; if (it->kind == SK_RANGE && it->jres < 32) { it->jres++; it->resume = 1; } else if (++c->jdeopt > 8) c->jstate = 2; return 0; }
    return 1;
}

/* вызов рекурсивной функции из интерпретатора: 1 — результат в *out; 0 — не подошло, считает интерпретатор */
static int jit_try_fn(VM *vm, Clause *c, Fn *f, const Value *args, int nargs, Value *out) {
    if (c->fstate == 2 || vm->wid != 0 || !jit_mode(vm) || nargs != c->np) return 0;
    if (c->async || c->np < 1 || c->np > JIT_MAXARGS || !f->name || f->target) { c->fstate = 2; return 0; }
    int ty[JIT_MAXARGS];
    for (int i = 0; i < nargs; i++) { ty[i] = vt_ty(args[i].t); if (!ty[i]) return 0; }
    JKern *k = (JKern *)c->fk;
    if (!k) {
        for (int rty = JT_I; rty <= JT_B && !k; rty++) k = jit_compile_fn(vm, c, f, args, rty);
        if (!k) { c->fstate = 2; return 0; }
        c->fk = k; c->fstate = 1;
    }
    /* IR-исполнитель настоящей (нехвостовой) рекурсии вдвое медленнее интерпретатора (fib: 650 против 330 мс): такие функции — только машинным кодом */
    if (k->ncalls && (jit_mode(vm) < 2 || k->mcstate == 2)) { c->fstate = 2; return 0; }
    for (int i = 0; i < nargs; i++) if (k->pty[i] != ty[i]) return 0;
    JCtx x; memset(&x, 0, sizeof x);
    if (!jit_bind(vm, k, f->env, &x, NULL)) { if (++c->fdeopt > 8) c->fstate = 2; return 0; }
    int64_t a[JIT_MAXARGS], res = 0;
    for (int i = 0; i < nargs; i++) a[i] = ty[i] == JT_F ? jb(args[i].u.f) : ty[i] == JT_B ? (int64_t)args[i].u.b : args[i].u.i;
    static int64_t budget = -1;
    if (budget < 0) { const char *e = getenv("PRISM_JITSTACK"); budget = (e ? atoi(e) : 256) * 1024LL; }   /* КБ стека на одну рекурсию */
    volatile char probe = 0; x.budget = budget; x.stklim = (int64_t)(intptr_t)&probe - budget; (void)probe;
    int r;
    static const char *a64dir = (const char *)1; if (a64dir == (const char *)1) a64dir = getenv("PRISM_JITA64");
    if (a64dir) r = jit_a64_check_fn(k, &x, a, &res, a64dir);
    else if (jit_mode(vm) >= 2 && k->mcstate != 2) {
        if (!k->mcstate) k->mcstate = jit_native_compile(k) ? 1 : 2;
        if (k->mcstate != 1 && k->ncalls) { c->fstate = 2; return 0; }   /* нет машинного кода для этой платформы — считает интерпретатор */
        r = k->mcstate == 1 ? jit_native_run_fn(k, &x, a, &res) : jit_fn_ir(k, &x, a, &res);
    } else r = jit_fn_ir(k, &x, a, &res);
    if (r) { if (++c->fdeopt > 8) c->fstate = 2; return 0; }
    *out = k->rty == JT_F ? V_flt(jd(res)) : k->rty == JT_B ? V_bool((int)res) : V_int(res);
    return 1;
}

/* глубина вложенности циклов для каждой операции (обратный JMP на метку выше = цикл): регистры отдаются самым горячим слотам */
static void jit_loopdepth(const JKern *k, uint8_t *dep) {
    int lp[256]; for (int i = 0; i < 256; i++) lp[i] = -1;
    for (int i = 0; i < k->n; i++) { dep[i] = 0; if (k->code[i].op == JO_LBL && k->code[i].d >= 0 && k->code[i].d < 256) lp[k->code[i].d] = i; }
    for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_JMP) {
        int l = (int)k->code[i].imm; if (l < 0 || l >= 256 || lp[l] < 0 || lp[l] > i) continue;
        for (int q = lp[l]; q <= i; q++) if (dep[q] < 3) dep[q]++;
    }
}
/* ---------------------------------------------------------------- конвейеры */
typedef struct JPEnt { Clause *loop; int term, base, ns, kind[JP_MAXST]; Clause *cl[JP_MAXST]; JKern *k; int state, deopt; } JPEnt;
static JPEnt jp_cache[64]; static int jp_n;
static int jit_mintrips(void) {
    static int mt = -1;
    if (mt < 0) { const char *e = getenv("PRISM_JITMIN"); mt = e ? atoi(e) : JIT_MINTRIPS; }
    return mt;
}
static JPEnt *jp_find(VM *vm, Clause *loop, Env *fenv, Str *pname, JPipe *p) {
    for (int i = 0; i < jp_n; i++) {
        JPEnt *e = &jp_cache[i];
        if (e->loop != loop || e->term != p->term || e->base != p->base || e->ns != p->ns) continue;
        int same = 1; for (int q = 0; q < p->ns; q++) if (e->kind[q] != p->st[q].kind || e->cl[q] != &p->st[q].f->cl[0]) same = 0;
        if (same) return e;
    }
    if (jp_n >= 64) return NULL;
    JPEnt *e = &jp_cache[jp_n++]; memset(e, 0, sizeof *e);
    e->loop = loop; e->term = p->term; e->base = p->base; e->ns = p->ns;
    for (int q = 0; q < p->ns; q++) { e->kind[q] = p->st[q].kind; e->cl[q] = &p->st[q].f->cl[0]; }
    e->k = jit_compile(vm, loop, fenv, pname, NULL, p); e->state = e->k ? 1 : 2;
    return e;
}
/* запуск ядра конвейера; -1 — привязка не удалась, иначе код возврата ядра (0/1 — готово, 2 — откат) */
static int jp_run(VM *vm, JPEnt *e, JPipe *p, Env *fenv, JCtx *x) {
    JKern *k = e->k; Fn *stg[JP_MAXST];
    for (int q = 0; q < p->ns; q++) stg[q] = p->st[q].f;
    memset(x, 0, sizeof *x);
    if (p->base) { x->araw[0] = p->arr->raw; x->an[0] = p->arr->n; }
    if (!jit_bind(vm, k, fenv, x, stg)) return -1;
    x->start = p->lo; x->end = p->hi; x->step = p->step;
    int r;
    static const char *a64dir = (const char *)1; if (a64dir == (const char *)1) a64dir = getenv("PRISM_JITA64");
    if (a64dir) r = jit_a64_check(k, x, a64dir);
    else if (jit_mode(vm) >= 2 && k->mcstate != 2) {
        if (!k->mcstate) k->mcstate = jit_native_compile(k) ? 1 : 2;
        r = k->mcstate == 1 ? jit_native_run(k, x) : jit_run_ir(k, x);
    } else r = jit_run_ir(k, x);
    return r;
}
static int jp_from_iter(Iter *it, JPipe *p) {
    Iter *chain[JP_MAXST], *cur = it; int ns = 0;
    while (cur->kind == SK_MAP || cur->kind == SK_FILTER) { if (ns >= JP_MAXST || cur->f.t != T_FN || !cur->up) return 0; chain[ns++] = cur; cur = cur->up; }
    if (cur->kind == SK_RANGE) { if (!cur->hasE || cur->done || cur->st <= 0) return 0; p->base = 0; p->lo = cur->i; p->hi = cur->e; p->step = cur->st; }
    else if (cur->kind == SK_ARR) { Arr *a = cur->a; if (a->kind != AK_INT && a->kind != AK_FLT && a->kind != AK_BOOL) return 0; p->base = a->kind; p->arr = a; p->lo = cur->i; p->hi = a->n; p->step = 1; }
    else return 0;
    p->bit = cur; p->ns = ns;
    for (int q = 0; q < ns; q++) { Iter *s = chain[ns - 1 - q]; p->st[q].kind = s->kind; p->st[q].f = s->f.u.fn; }
    return 1;
}
static int jit_try_pipe(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (vm->wid != 0 || !jit_mode(vm) || c->np != 1 || c->async) return 0;
    JPipe p; memset(&p, 0, sizeof p); p.term = JP_LOOP;
    if (!jp_from_iter(it, &p)) return 0;
    int64_t span = p.hi - p.lo; if (span <= 0 || span / p.step < jit_mintrips()) return 0;
    JPEnt *e = jp_find(vm, c, fenv, c->params[0]->name, &p);
    if (!e || e->state == 2) return 0;
    JCtx x; int r = jp_run(vm, e, &p, fenv, &x);
    if (r < 0) { if (++e->deopt > 8) e->state = 2; return 0; }
    if (r == 2) { p.bit->i = x.deopt_i; if (++e->deopt > 8) e->state = 2; return 0; }
    p.bit->i = p.hi;   /* источник исчерпан */
    return 1;
}
/* терминал конвейера (sum/count/avg/min/max) целиком; 1 — результат в *out, 0 — считает интерпретатор с нуля */
static int jit_pipe_term(VM *vm, JPipe *p, Value *out) {
    if (vm->wid != 0 || !jit_mode(vm)) return 0;
    if (p->base == 0 && p->hi <= p->lo) return 0;
    int64_t span = p->hi - p->lo; if (span <= 0 || span / p->step < jit_mintrips()) return 0;
    JPEnt *e = jp_find(vm, NULL, vm->globals, NULL, p);
    if (!e || e->state == 2) return 0;
    uint64_t rng0; memcpy(&rng0, &vm->rng, sizeof rng0);   /* на откате состояние random() возвращается: интерпретатор пройдёт конвейер заново */
    JCtx x; int r = jp_run(vm, e, p, vm->globals, &x);
    if (r != 0 && r != 1) { memcpy(&vm->rng, &rng0, sizeof rng0); if (++e->deopt > 8) e->state = 2; return 0; }
    JKern *k = e->k; int aty = JT_I;
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].spec == 1) aty = k->fv[i].ty;
    int64_t acc = x.out[0], cnt = p->term == JP_COUNT ? acc : x.out[1];
    switch (p->term) {
        case JP_COUNT: *out = V_int(acc); break;
        case JP_SUM: *out = cnt == 0 ? V_int(0) : aty == JT_F ? V_flt(jd(acc)) : V_int(acc); break;
        case JP_AVG: *out = cnt == 0 ? V_none() : V_flt((aty == JT_F ? jd(acc) : (double)acc) / (double)cnt); break;
        default: *out = cnt == 0 ? V_none() : aty == JT_F ? V_flt(jd(acc)) : V_int(acc); break;
    }
    return 1;
}
#undef malloc
#undef calloc
#undef realloc
#undef free
/* ===== d7_jitx64 ===== */
/* ------------------------------------------------------------------------------------------------
   JIT: машинный код x86-64 (System V) из промежуточного кода d6_jit.c. Без внешних библиотек.
   Слоты int/bool живут в регистрах rbx, rsi, rdi, r8–r14, float — в xmm2–xmm15; лишние — на стеке.
   rax, rcx, rdx, xmm0, xmm1 — рабочие; rbp — указатель на JCtx; r15 — конец журнала отката записей в массивы.
   ------------------------------------------------------------------------------------------------ */
#if defined(__x86_64__) && (defined(__linux__) || defined(__APPLE__)) && !defined(PRISM_NO_JIT_NATIVE)
#include <sys/mman.h>
#define JIT_HAVE_X64 1

typedef struct XB { uint8_t *p; size_t n, cap; int err; } XB;
static void xb_b(XB *b, int v) { if (b->n >= b->cap) { b->err = 1; return; } b->p[b->n++] = (uint8_t)v; }
static void xb_32(XB *b, uint32_t v) { for (int i = 0; i < 4; i++) xb_b(b, (int)((v >> (8 * i)) & 255)); }
static void xb_64(XB *b, uint64_t v) { for (int i = 0; i < 8; i++) xb_b(b, (int)((v >> (8 * i)) & 255)); }
enum { RAX = 0, RCX = 1, RDX = 2, RBX = 3, RSP = 4, RBP = 5, RSI = 6, RDI = 7, R8 = 8, R9, R10, R11, R12, R13, R14, R15 };

/* общий кодировщик: [pfx] [REX] opc.. modrm [sib] [disp]. mem==0: rm — регистр; mem==1: [rm+disp32]; mem==2: [rm+idx*scale] (idx в disp, scale в sc) */
static void x_enc(XB *b, int pfx, int w, int opc2, int opc, int reg, int rm, int mem, int32_t disp, int sc, int byte_reg) {
    if (pfx) xb_b(b, pfx);
    int rex = 0x40 | (w ? 8 : 0) | ((reg >> 3) & 1 ? 4 : 0) | ((rm >> 3) & 1 ? 1 : 0);
    if (mem == 2) rex |= ((disp >> 3) & 1) ? 2 : 0;
    if (rex != 0x40 || (byte_reg && (reg & 7) >= 4 && reg < 8)) xb_b(b, rex);
    if (opc2) xb_b(b, 0x0F);
    xb_b(b, opc);
    if (!mem) { xb_b(b, 0xC0 | ((reg & 7) << 3) | (rm & 7)); return; }
    if (mem == 2) { xb_b(b, 0x44 | ((reg & 7) << 3)); xb_b(b, (sc << 6) | ((disp & 7) << 3) | (rm & 7)); xb_b(b, 0); return; }
    xb_b(b, 0x80 | ((reg & 7) << 3) | (rm & 7));
    if ((rm & 7) == 4) xb_b(b, 0x24);
    xb_32(b, (uint32_t)disp);
}
#define X_MOVRR(b, d, s)       x_enc(b, 0, 1, 0, 0x8B, d, s, 0, 0, 0, 0)
#define X_LOAD64(b, d, base, o) x_enc(b, 0, 1, 0, 0x8B, d, base, 1, o, 0, 0)
#define X_STORE64(b, base, o, s) x_enc(b, 0, 1, 0, 0x89, s, base, 1, o, 0, 0)
#define X_LOAD32(b, d, base, o) x_enc(b, 0, 0, 0, 0x8B, d, base, 1, o, 0, 0)
#define X_STORE32(b, base, o, s) x_enc(b, 0, 0, 0, 0x89, s, base, 1, o, 0, 0)
static void x_movi(XB *b, int r, int64_t v) {
    if (v >= 0 && v <= 0xFFFFFFFFLL) { if (r >= 8) xb_b(b, 0x41); xb_b(b, 0xB8 + (r & 7)); xb_32(b, (uint32_t)v); }
    else if (v >= INT32_MIN && v <= INT32_MAX) { x_enc(b, 0, 1, 0, 0xC7, 0, r, 0, 0, 0, 0); xb_32(b, (uint32_t)v); }
    else { xb_b(b, 0x48 | (r >= 8 ? 1 : 0)); xb_b(b, 0xB8 + (r & 7)); xb_64(b, (uint64_t)v); }
}
/* арифметика r64, r/m64 */
#define X_ALU_RR(b, opc, d, s) x_enc(b, 0, 1, 0, opc, d, s, 0, 0, 0, 0)     /* 0x03 add, 0x2B sub, 0x3B cmp, 0x23 and, 0x0B or, 0x33 xor, 0x85 test(rm,reg) */
static void x_alu_ri(XB *b, int ext, int r, int64_t v) { x_enc(b, 0, 1, 0, 0x81, ext, r, 0, 0, 0, 0); xb_32(b, (uint32_t)v); }   /* ext: 0 add, 5 sub, 7 cmp */
static int fits32(int64_t v) { return v >= INT32_MIN && v <= INT32_MAX; }
/* SSE: F2 0F op xmm, xmm/m64 */
#define X_SD_RR(b, opc, d, s) x_enc(b, 0xF2, 0, 1, opc, d, s, 0, 0, 0, 0)
#define X_MOVAPD(b, d, s) x_enc(b, 0x66, 0, 1, 0x28, d, s, 0, 0, 0, 0)   /* регистр в регистр целиком: movsd цеплял бы зависимость от старой старшей половины */
#define X_SD_LD(b, d, base, o) x_enc(b, 0xF2, 0, 1, 0x10, d, base, 1, o, 0, 0)
#define X_SD_ST(b, base, o, s) x_enc(b, 0xF2, 0, 1, 0x11, s, base, 1, o, 0, 0)
#define X_SD_OPM(b, opc, d, base, o) x_enc(b, 0xF2, 0, 1, opc, d, base, 1, o, 0, 0)
#define X_MOVQ_X_R(b, x, r) x_enc(b, 0x66, 1, 1, 0x6E, x, r, 0, 0, 0, 0)
#define X_MOVQ_R_X(b, r, x) x_enc(b, 0x66, 1, 1, 0x7E, x, r, 0, 0, 0, 0)
#define X_UCOMISD(b, x, y) x_enc(b, 0x66, 0, 1, 0x2E, x, y, 0, 0, 0, 0)
#define X_XORPD(b, x, y) x_enc(b, 0x66, 0, 1, 0x57, x, y, 0, 0, 0, 0)
static void x_jcc(XB *b, int cc, int *fix_at) { xb_b(b, 0x0F); xb_b(b, 0x80 + cc); *fix_at = (int)b->n; xb_32(b, 0); }
static void x_jmp(XB *b, int *fix_at) { xb_b(b, 0xE9); *fix_at = (int)b->n; xb_32(b, 0); }
enum { CC_O = 0, CC_B = 2, CC_AE = 3, CC_E = 4, CC_NE = 5, CC_BE = 6, CC_A = 7, CC_S = 8, CC_NS = 9, CC_P = 10, CC_NP = 11, CC_L = 12, CC_GE = 13, CC_LE = 14, CC_G = 15 };
static void x_setcc(XB *b, int cc, int r) { x_enc(b, 0, 0, 1, 0x90 + cc, 0, r, 0, 0, 0, 1); }   /* setcc r8 (al/cl) */

typedef struct XFix { int at, lbl; } XFix;   /* lbl >= 0 — метка IR; -1 deopt; -2 cont; -3 stop; -4 done */
typedef struct XG {
    XB b; JKern *k;
    int loc[JIT_MAXSL];   /* >= 0 — регистр (gp или xmm), < 0 — стек: смещение = -loc-1 */
    int frame, logoff, bodypos, deoptpos;
    XFix fx[JIT_MAXCODE * 2 + 64]; int nfx;
    int lblpos[JIT_MAXCODE + 8];
} XG;
#define OFF_CELL(i) ((int)offsetof(JCtx, cell) + 8 * (i))
#define OFF_ARAW(i) ((int)offsetof(JCtx, araw) + 8 * (i))
#define OFF_AN(i) ((int)offsetof(JCtx, an) + 8 * (i))
#define OFF_ACAP(i) ((int)offsetof(JCtx, acap) + 8 * (i))
#define OFF_LOGBASE ((int)offsetof(JCtx, logbase))
#define OFF_LOGEND ((int)offsetof(JCtx, logend))
#define OFF_WHY ((int)offsetof(JCtx, why))
#define OFF_START ((int)offsetof(JCtx, start))
#define OFF_END ((int)offsetof(JCtx, end))
#define OFF_STEP ((int)offsetof(JCtx, step))
#define OFF_DEOPT ((int)offsetof(JCtx, deopt_i))
#define OFF_SAVSP ((int)offsetof(JCtx, savsp))
#define OFF_ERR ((int)offsetof(JCtx, err))
#define OFF_STKLIM ((int)offsetof(JCtx, stklim))

static int g_isf(XG *g, int s) { return g->k->sty[s] == JT_F; }
static int g_inreg(XG *g, int s) { return g->loc[s] >= 0; }
static int g_off(XG *g, int s) { return -g->loc[s] - 1; }
/* целочисленный слот s в регистр: если живёт в регистре — он, иначе загрузить в tmp */
static int g_gp(XG *g, int s, int tmp) { if (g_inreg(g, s)) return g->loc[s]; X_LOAD64(&g->b, tmp, RSP, g_off(g, s)); return tmp; }
static void g_gp_to(XG *g, int s, int r) { if (g_inreg(g, s)) { if (g->loc[s] != r) X_MOVRR(&g->b, r, g->loc[s]); } else X_LOAD64(&g->b, r, RSP, g_off(g, s)); }
static void g_gp_set(XG *g, int s, int r) { if (g_inreg(g, s)) { if (g->loc[s] != r) X_MOVRR(&g->b, g->loc[s], r); } else X_STORE64(&g->b, RSP, g_off(g, s), r); }
static void g_x_to(XG *g, int s, int x) { if (g_inreg(g, s)) { if (g->loc[s] != x) X_MOVAPD(&g->b, x, g->loc[s]); } else X_SD_LD(&g->b, x, RSP, g_off(g, s)); }
static void g_x_set(XG *g, int s, int x) { if (g_inreg(g, s)) { if (g->loc[s] != x) X_MOVAPD(&g->b, g->loc[s], x); } else X_SD_ST(&g->b, RSP, g_off(g, s), x); }
static void g_jump(XG *g, int cc, int lbl) {   /* cc < 0 — безусловный */
    int at; if (cc < 0) x_jmp(&g->b, &at); else x_jcc(&g->b, cc, &at);
    if (g->nfx < (int)(sizeof g->fx / sizeof g->fx[0])) { g->fx[g->nfx].at = at; g->fx[g->nfx].lbl = lbl; g->nfx++; } else g->b.err = 1;
}
#define L_DEOPT (-1)
#define L_CONT (-2)
#define L_STOP (-3)
#define L_DONE (-4)
#define L_GROW (-5)   /* нехватка ёмкости при JO_PUSH: why=1 и откат итерации */

static void g_row(XG *g, JI *j) {   /* строка массива массивов: Value *строки[a] → Arr → raw, n */
    XB *b = &g->b;
    int ri = g_gp(g, j->a, RDX);
    x_enc(b, 0, 1, 0, 0x3B, ri, RBP, 1, OFF_AN(j->b), 0, 0); g_jump(g, CC_AE, L_DEOPT);
    X_LOAD64(b, RCX, RBP, OFF_ARAW(j->b));
    X_MOVRR(b, RAX, ri); x_enc(b, 0, 1, 0, 0xC1, 4, RAX, 0, 0, 0, 0); xb_b(b, 4);        /* rax = idx * sizeof(Value) */
    X_ALU_RR(b, 0x03, RAX, RCX);
    if (j->g == JAK_STR) {
        X_LOAD32(b, RCX, RAX, (int)offsetof(Value, t)); x_alu_ri(b, 7, RCX, T_STR); g_jump(g, CC_NE, L_DEOPT);
        X_LOAD64(b, RAX, RAX, (int)offsetof(Value, u));
        X_LOAD32(b, RCX, RAX, (int)offsetof(Str, asc)); x_alu_ri(b, 7, RCX, 1); g_jump(g, CC_NE, L_DEOPT);
        X_LOAD64(b, RCX, RAX, (int)offsetof(Str, s)); X_STORE64(b, RBP, OFF_ARAW(j->d), RCX);
        X_LOAD32(b, RCX, RAX, (int)offsetof(Str, len)); X_STORE64(b, RBP, OFF_AN(j->d), RCX);
        return;
    }
    X_LOAD32(b, RCX, RAX, (int)offsetof(Value, t)); x_alu_ri(b, 7, RCX, T_ARR); g_jump(g, CC_NE, L_DEOPT);
    X_LOAD64(b, RAX, RAX, (int)offsetof(Value, u));
    X_LOAD32(b, RCX, RAX, (int)offsetof(Arr, kind)); x_alu_ri(b, 7, RCX, j->g); g_jump(g, CC_NE, L_DEOPT);
    X_LOAD64(b, RCX, RAX, (int)offsetof(Arr, raw)); X_STORE64(b, RBP, OFF_ARAW(j->d), RCX);
    X_LOAD32(b, RCX, RAX, (int)offsetof(Arr, n)); X_STORE64(b, RBP, OFF_AN(j->d), RCX);
}
static int jit_native_compile(JKern *k) {
    for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_STREQ) return 0;   /* сравнение строк — только в переносимом исполнителе */
    XG *g = (XG *)calloc(1, sizeof(XG)); if (!g) return 0;
    g->k = k; g->b.cap = 65536; g->b.p = (uint8_t *)malloc(g->b.cap); if (!g->b.p) { free(g); return 0; }
    /* --- распределение регистров по числу обращений --- */
    int cnt[JIT_MAXSL]; memset(cnt, 0, sizeof cnt); cnt[0] += 1000;
    uint8_t dep[JIT_MAXCODE]; jit_loopdepth(k, dep);
    for (int i = 0; i < k->n; i++) {
        JI *j = &k->code[i];
        for (int rep = 0, w = 1 + 7 * dep[i]; rep < w; rep++) switch (j->op) {
            case JO_CI: case JO_CF: case JO_LDC: cnt[j->d]++; break;
            case JO_MOV: case JO_NEGI: case JO_NEGF: case JO_NOT: case JO_I2F: case JO_XS: case JO_RNGF: case JO_F2I: case JO_SQRT: case JO_LDM: cnt[j->d]++; cnt[j->a]++; break;
            case JO_ADDI: case JO_SUBI: case JO_MULI: case JO_MODI: case JO_DIVI: case JO_CMPI: cnt[j->d]++; cnt[j->a]++; if (!j->ib) cnt[j->b]++; break;
            case JO_ADDF: case JO_SUBF: case JO_MULF: case JO_DIVF: case JO_CMPF: cnt[j->d]++; cnt[j->a]++; cnt[j->b]++; break;
            case JO_JT: case JO_JF: cnt[j->d]++; break;
            case JO_LDEL: cnt[j->d]++; cnt[j->b]++; break;
            case JO_STEL: cnt[j->d]++; cnt[j->b]++; break;
            case JO_PUSH: cnt[j->d]++; break;
            case JO_STC: cnt[j->a]++; break;
            case JO_ROW: cnt[j->a]++; break;
            case JO_ELV: cnt[j->d]++; cnt[j->b]++; break;
            case JO_LEN: cnt[j->d]++; break;
            case JO_MATH: cnt[j->d]++; cnt[j->a]++; cnt[j->b]++; break;
        }
    }
    static const int gpregs[] = { RBX, RSI, RDI, R8, R9, R10, R11, R12, R13, R14 };
    static const int gpcall[] = { RBX, R12, R13, R14 };   /* при вызовах libm живут только сохраняемые регистры, а float — на стеке */
    const int *gpr = k->hascall ? gpcall : gpregs; int gpn = k->hascall ? 4 : 10, xmn = k->hascall ? 0 : 14;
    int ng = 0, nx = 0, nspill = 0;
    int order[JIT_MAXSL]; for (int i = 0; i < k->nslots; i++) order[i] = i;
    for (int i = 1; i < k->nslots; i++) { int v = order[i], q = i - 1; while (q >= 0 && cnt[order[q]] < cnt[v]) { order[q + 1] = order[q]; q--; } order[q + 1] = v; }
    for (int oi = 0; oi < k->nslots; oi++) {
        int s = order[oi];
        if (cnt[s] == 0) { g->loc[s] = -1; continue; }   /* неиспользуемый слот: обращений нет, но на всякий случай стек */
        if (k->sty[s] == JT_F) { if (nx < xmn) g->loc[s] = 2 + nx++; else g->loc[s] = -(nspill++ * 8) - 1; }
        else { if (ng < gpn) g->loc[s] = gpr[ng++]; else g->loc[s] = -(nspill++ * 8) - 1; }
    }
    g->logoff = nspill * 8; g->frame = g->logoff; g->frame = (g->frame + 15) & ~15;
    if (k->hascall && !k->fn) g->frame += 8;   /* 6 push + адрес возврата: чтобы перед call rsp был кратен 16 */
    /* функция без самовызовов (хвостовые уже стали прыжками) и без libm живёт в регистрах, как цикл;
       с самовызовами — все слоты на стеке: вызов портил бы регистры */
    int leaf = k->fn && !k->hascall;
    for (int i = 0; leaf && i < k->n; i++) if (k->code[i].op == JO_CALLS) leaf = 0;
    int argtmp = 0;
    if (leaf) { argtmp = nspill * 8; g->frame = (((nspill + k->np + 1) * 8 + 15) & ~15) + 8; }
    else if (k->fn) {   /* целая функция: кадр на каждый вызов, все слоты на стеке (значения float — как сырые 64 бита) */
        for (int sl = 0; sl < k->nslots; sl++) g->loc[sl] = -(sl * 8) - 1;
        g->frame = ((k->nslots * 8 + 15) & ~15) + 8;
        if (g->frame > 100000) { free(g->b.p); free(g); return 0; }
    }
    XB *b = &g->b;
    /* --- пролог --- */
    if (k->fn) {
        static const int argr[5] = { RSI, RDX, RCX, R8, R9 };
        xb_b(b, 0x55);                                 /* push rbp */
        if (leaf) { xb_b(b, 0x53); xb_b(b, 0x41); xb_b(b, 0x54); xb_b(b, 0x41); xb_b(b, 0x55); xb_b(b, 0x41); xb_b(b, 0x56); }   /* rbx, r12, r13, r14 */
#define X_LEAF_POP() do { if (leaf) { xb_b(b, 0x41); xb_b(b, 0x5E); xb_b(b, 0x41); xb_b(b, 0x5D); xb_b(b, 0x41); xb_b(b, 0x5C); xb_b(b, 0x5B); } } while (0)
        X_MOVRR(b, RBP, RDI);                          /* rbp = ctx */
        X_STORE64(b, RBP, OFF_SAVSP, RSP);
        int fx_call; xb_b(b, 0xE8); fx_call = (int)b->n; xb_32(b, 0);   /* call body */
        X_LEAF_POP(); xb_b(b, 0x5D); xb_b(b, 0xC3);    /* pop rbp; ret */
        g->deoptpos = (int)b->n;                       /* отказ из любой глубины: вернуть стек и выйти */
        X_LOAD64(b, RSP, RBP, OFF_SAVSP);
        x_movi(b, RAX, 1); X_STORE64(b, RBP, OFF_ERR, RAX); x_movi(b, RAX, 0);
        X_LEAF_POP(); xb_b(b, 0x5D); xb_b(b, 0xC3);
        g->bodypos = (int)b->n; { uint32_t d = (uint32_t)(g->bodypos - (fx_call + 4)); memcpy(b->p + fx_call, &d, 4); }
        x_alu_ri(b, 5, RSP, g->frame);
        x_enc(b, 0, 1, 0, 0x3B, RSP, RBP, 1, OFF_STKLIM, 0, 0); g_jump(g, CC_B, L_DEOPT);   /* rsp < stklim → отказ */
        if (!leaf) for (int i = 0; i < k->np; i++) X_STORE64(b, RSP, g_off(g, i), argr[i]);
        else {   /* регистры аргументов пересекаются с занятыми под слоты — сначала всё на стек */
            for (int i = 0; i < k->np; i++) X_STORE64(b, RSP, argtmp + 8 * i, argr[i]);
            for (int i = 0; i < k->np; i++) {
                if (!cnt[i]) continue;
                if (g_isf(g, i) && g_inreg(g, i)) X_SD_LD(b, g->loc[i], RSP, argtmp + 8 * i);
                else { X_LOAD64(b, RAX, RSP, argtmp + 8 * i); g_gp_set(g, i, RAX); }
            }
        }
    } else {
    xb_b(b, 0x53);                       /* push rbx */
    xb_b(b, 0x55);                       /* push rbp */
    xb_b(b, 0x41); xb_b(b, 0x54);        /* push r12 */
    xb_b(b, 0x41); xb_b(b, 0x55);        /* r13 */
    xb_b(b, 0x41); xb_b(b, 0x56);        /* r14 */
    xb_b(b, 0x41); xb_b(b, 0x57);        /* r15 */
    x_alu_ri(b, 5, RSP, g->frame);       /* sub rsp, frame */
    X_MOVRR(b, RBP, RDI);                /* rbp = ctx */
    }
    /* загрузка свободных переменных (LDC) */
    for (int i = 0; i < k->n; i++) {
        JI *j = &k->code[i]; if (j->op != JO_LDC) continue;
        X_LOAD64(b, RAX, RBP, OFF_CELL(j->a));
        if (g_isf(g, j->d)) { if (g_inreg(g, j->d)) X_SD_LD(b, g->loc[j->d], RAX, 0); else { X_LOAD64(b, RCX, RAX, 0); X_STORE64(b, RSP, g_off(g, j->d), RCX); } }
        else {
            if (j->g == JT_B) X_LOAD32(b, RCX, RAX, 0); else X_LOAD64(b, RCX, RAX, 0);
            g_gp_set(g, j->d, RCX);
        }
    }
    int Lloop = 0;
    if (!k->fn) {
    X_LOAD64(b, RAX, RBP, OFF_START); g_gp_set(g, 0, RAX);
    if (k->nstore) { X_LOAD64(b, R15, RBP, OFF_LOGBASE); }
    for (int pc = 0; pc < k->n; pc++) if (k->code[pc].op == JO_ROW && k->code[pc].cc) g_row(g, &k->code[pc]);   /* строки по неизменному индексу — один раз до цикла */
    Lloop = (int)b->n;
    /* i >= end ? конец */
    { int r = g_gp(g, 0, RAX); x_enc(b, 0, 1, 0, 0x3B, r, RBP, 1, OFF_END, 0, 0); g_jump(g, CC_GE, L_DONE); }
    if (k->nstore) { X_LOAD64(b, R15, RBP, OFF_LOGBASE); }   /* r15 = начало журнала */
    }
    /* --- тело --- */
    for (int pc = 0; pc < k->n && !b->err; pc++) {
        JI *j = &k->code[pc];
        switch (j->op) {
            case JO_LDC: break;
            case JO_LBL: g->lblpos[j->d] = (int)b->n; break;
            case JO_CI: if (g_isf(g, j->d)) { x_movi(b, RAX, j->imm); g_gp_set(g, j->d, RAX); } else g_gp_set(g, j->d, (x_movi(b, RAX, j->imm), RAX)); break;
            case JO_CF: {
                if (g_inreg(g, j->d)) { x_movi(b, RAX, j->imm); X_MOVQ_X_R(b, g->loc[j->d], RAX); }
                else { x_movi(b, RAX, j->imm); X_STORE64(b, RSP, g_off(g, j->d), RAX); }
                break; }
            case JO_MOV:
                if (g_isf(g, j->d)) { g_x_to(g, j->a, 0); g_x_set(g, j->d, 0); }
                else { int r = g_gp(g, j->a, RAX); g_gp_set(g, j->d, r); }
                break;
            case JO_ADDI: case JO_SUBI: case JO_MULI: {
                g_gp_to(g, j->a, RAX);
                if (j->ib && fits32(j->imm)) {
                    if (j->op == JO_MULI) { x_enc(b, 0, 1, 0, 0x69, RAX, RAX, 0, 0, 0, 0); xb_32(b, (uint32_t)j->imm); }
                    else x_alu_ri(b, j->op == JO_ADDI ? 0 : 5, RAX, j->imm);
                } else {
                    int rb; if (j->ib) { x_movi(b, RCX, j->imm); rb = RCX; } else rb = g_gp(g, j->b, RCX);
                    if (j->op == JO_MULI) x_enc(b, 0, 1, 1, 0xAF, RAX, rb, 0, 0, 0, 0);
                    else X_ALU_RR(b, j->op == JO_ADDI ? 0x03 : 0x2B, RAX, rb);
                }
                g_jump(g, CC_O, L_DEOPT);
                g_gp_set(g, j->d, RAX); break; }
            case JO_MODI: {
                if (j->ib && j->imm > 0 && !(j->imm & (j->imm - 1)) && fits32(j->imm - 1)) { g_gp_to(g, j->a, RAX); x_alu_ri(b, 4, RAX, j->imm - 1); g_gp_set(g, j->d, RAX); break; }
                if (j->ib) x_movi(b, RCX, j->imm); else { g_gp_to(g, j->b, RCX); X_ALU_RR(b, 0x85, RCX, RCX); g_jump(g, CC_LE, L_DEOPT); }
                g_gp_to(g, j->a, RAX);
                xb_b(b, 0x48); xb_b(b, 0x99);                         /* cqo */
                x_enc(b, 0, 1, 0, 0xF7, 7, RCX, 0, 0, 0, 0);          /* idiv rcx */
                X_ALU_RR(b, 0x85, RDX, RDX);
                { int fx; x_jcc(b, CC_NS, &fx); X_ALU_RR(b, 0x03, RDX, RCX); int here = (int)b->n; uint32_t d = (uint32_t)(here - (fx + 4)); memcpy(b->p + fx, &d, 4); }
                g_gp_set(g, j->d, RDX); break; }
            case JO_NEGI: g_gp_to(g, j->a, RAX); x_enc(b, 0, 1, 0, 0xF7, 3, RAX, 0, 0, 0, 0); g_jump(g, CC_O, L_DEOPT); g_gp_set(g, j->d, RAX); break;
            case JO_ADDF: case JO_SUBF: case JO_MULF: {
                g_x_to(g, j->a, 0);
                int opc = j->op == JO_ADDF ? 0x58 : j->op == JO_SUBF ? 0x5C : 0x59;
                if (g_inreg(g, j->b)) X_SD_RR(b, opc, 0, g->loc[j->b]); else X_SD_OPM(b, opc, 0, RSP, g_off(g, j->b));
                g_x_set(g, j->d, 0); break; }
            case JO_DIVF: {
                g_x_to(g, j->b, 1);
                X_XORPD(b, 0, 0); X_UCOMISD(b, 1, 0);
                { int fx; x_jcc(b, CC_P, &fx); g_jump(g, CC_E, L_DEOPT); int here = (int)b->n; uint32_t d = (uint32_t)(here - (fx + 4)); memcpy(b->p + fx, &d, 4); }
                g_x_to(g, j->a, 0); X_SD_RR(b, 0x5E, 0, 1);
                g_x_set(g, j->d, 0); break; }
            case JO_NEGF: x_movi(b, RAX, (int64_t)0x8000000000000000ULL); X_MOVQ_X_R(b, 1, RAX); g_x_to(g, j->a, 0); X_XORPD(b, 0, 1); g_x_set(g, j->d, 0); break;
            case JO_NOP: break;
            case JO_DEOPT: g_jump(g, -1, L_DEOPT); break;
            case JO_SQRT: g_x_to(g, j->a, 0); X_SD_RR(b, 0x51, 0, 0); g_x_set(g, j->d, 0); break;
            case JO_DIVI: {
                int sh = jit_pow2_slot(k, j->b);
                if (sh >= 0) { g_gp_to(g, j->a, RAX); if (sh) { x_enc(b, 0, 1, 0, 0xC1, 7, RAX, 0, 0, 0, 0); xb_b(b, (uint8_t)sh); } g_gp_set(g, j->d, RAX); break; }
                g_gp_to(g, j->b, RCX); X_ALU_RR(b, 0x85, RCX, RCX); g_jump(g, CC_LE, L_DEOPT);
                g_gp_to(g, j->a, RAX);
                xb_b(b, 0x48); xb_b(b, 0x99);                         /* cqo */
                x_enc(b, 0, 1, 0, 0xF7, 7, RCX, 0, 0, 0, 0);          /* idiv rcx */
                X_ALU_RR(b, 0x85, RDX, RDX);
                { int fx; x_jcc(b, CC_NS, &fx); x_enc(b, 0, 1, 0, 0xFF, 1, RAX, 0, 0, 0, 0); int here = (int)b->n; uint32_t d = (uint32_t)(here - (fx + 4)); memcpy(b->p + fx, &d, 4); }   /* r < 0 → q-- */
                g_gp_set(g, j->d, RAX); break; }
            case JO_LDM:
                g_gp_to(g, j->a, RAX);
                if (j->g == 8) X_LOAD64(b, RAX, RAX, (int)j->imm); else if (j->g == 4) X_LOAD32(b, RAX, RAX, (int)j->imm); else x_enc(b, 0, 0, 1, 0xB6, RAX, RAX, 1, (int)j->imm, 0, 0);
                g_gp_set(g, j->d, RAX); break;
            case JO_ELV: {
                int ri = g_gp(g, j->b, RDX);
                x_enc(b, 0, 1, 0, 0x3B, ri, RBP, 1, OFF_AN(j->a), 0, 0); g_jump(g, CC_AE, L_DEOPT);
                X_LOAD64(b, RCX, RBP, OFF_ARAW(j->a));
                X_MOVRR(b, RAX, ri); x_enc(b, 0, 1, 0, 0xC1, 4, RAX, 0, 0, 0, 0); xb_b(b, 4);
                X_ALU_RR(b, 0x03, RAX, RCX);
                X_LOAD32(b, RCX, RAX, (int)offsetof(Value, t)); x_alu_ri(b, 7, RCX, T_STR); g_jump(g, CC_NE, L_DEOPT);
                X_LOAD64(b, RAX, RAX, (int)offsetof(Value, u));
                g_gp_set(g, j->d, RAX); break; }
            case JO_LEN: X_LOAD64(b, RAX, RBP, OFF_AN(j->a)); g_gp_set(g, j->d, RAX); break;
            case JO_F2I:
                g_x_to(g, j->a, 0); x_enc(b, 0xF2, 1, 1, 0x2C, RAX, 0, 0, 0, 0, 0);                  /* cvttsd2si rax, xmm0 */
                x_movi(b, RCX, (int64_t)0x8000000000000000ULL); X_ALU_RR(b, 0x3B, RAX, RCX); g_jump(g, CC_E, L_DEOPT);   /* NaN, inf, переполнение → deopt */
                g_gp_set(g, j->d, RAX); break;
            case JO_ROW: if (!j->cc) g_row(g, j); break;
            case JO_XS:
                g_gp_to(g, j->a, RAX);
                X_MOVRR(b, RCX, RAX); x_enc(b, 0, 1, 0, 0xC1, 4, RCX, 0, 0, 0, 0); xb_b(b, 13); X_ALU_RR(b, 0x33, RAX, RCX);   /* x ^= x << 13 */
                X_MOVRR(b, RCX, RAX); x_enc(b, 0, 1, 0, 0xC1, 5, RCX, 0, 0, 0, 0); xb_b(b, 7);  X_ALU_RR(b, 0x33, RAX, RCX);   /* x ^= x >> 7 */
                X_MOVRR(b, RCX, RAX); x_enc(b, 0, 1, 0, 0xC1, 4, RCX, 0, 0, 0, 0); xb_b(b, 17); X_ALU_RR(b, 0x33, RAX, RCX);   /* x ^= x << 17 */
                g_gp_set(g, j->d, RAX); break;
            case JO_RNGF:
                g_gp_to(g, j->a, RAX); x_enc(b, 0, 1, 0, 0xC1, 5, RAX, 0, 0, 0, 0); xb_b(b, 11);                              /* rax >>= 11 */
                X_XORPD(b, 0, 0); x_enc(b, 0xF2, 1, 1, 0x2A, 0, RAX, 0, 0, 0, 0);                                           /* cvtsi2sd xmm0, rax */
                x_movi(b, RAX, (int64_t)0x3CA0000000000000ULL); X_MOVQ_X_R(b, 1, RAX); X_SD_RR(b, 0x59, 0, 1);              /* * 2^-53 */
                g_x_set(g, j->d, 0); break;
            case JO_I2F: {
                g_gp_to(g, j->a, RAX);
                if (j->g) {
                    x_movi(b, RDX, 9007199254740991LL); X_ALU_RR(b, 0x03, RDX, RAX);      /* rdx = a + (2^53-1) */
                    x_movi(b, RCX, 18014398509481983LL); X_ALU_RR(b, 0x3B, RDX, RCX);     /* cmp rdx, 2^54-1 */
                    g_jump(g, CC_AE, L_DEOPT);
                }
                X_XORPD(b, 0, 0); x_enc(b, 0xF2, 1, 1, 0x2A, 0, RAX, 0, 0, 0, 0);       /* cvtsi2sd xmm0, rax */
                g_x_set(g, j->d, 0); break; }
            case JO_CMPI: {
                int ra = g_gp(g, j->a, RAX);
                if (j->ib && fits32(j->imm)) x_alu_ri(b, 7, ra, j->imm);
                else { int rb; if (j->ib) { x_movi(b, RCX, j->imm); rb = RCX; } else rb = g_gp(g, j->b, RCX); X_ALU_RR(b, 0x3B, ra, rb); }
                static const int ccs[] = { CC_E, CC_NE, CC_L, CC_G, CC_LE, CC_GE }, inv[] = { 1, 0, 5, 4, 3, 2 };
                if (k->fuse && k->fuse[pc]) { const JI *nx = &k->code[pc + 1]; g_jump(g, ccs[nx->op == JO_JT ? j->cc : inv[j->cc]], (int)nx->imm); pc++; break; }
                x_setcc(b, ccs[j->cc], RAX); x_enc(b, 0, 0, 1, 0xB6, RAX, RAX, 0, 0, 0, 0);   /* movzx eax, al */
                g_gp_set(g, j->d, RAX); break; }
            case JO_CMPF: {
                int cc = j->cc;
                int first = (cc == JC_LT || cc == JC_LE) ? j->b : j->a, second = (cc == JC_LT || cc == JC_LE) ? j->a : j->b;
                g_x_to(g, first, 0);
                if (g_inreg(g, second)) X_UCOMISD(b, 0, g->loc[second]);
                else { g_x_to(g, second, 1); X_UCOMISD(b, 0, 1); }
                if (cc == JC_EQ) { x_setcc(b, CC_E, RAX); x_setcc(b, CC_NP, RCX); x_enc(b, 0, 0, 0, 0x22, RAX, RCX, 0, 0, 0, 0); }
                else if (cc == JC_NE) { x_setcc(b, CC_NE, RAX); x_setcc(b, CC_P, RCX); x_enc(b, 0, 0, 0, 0x0A, RAX, RCX, 0, 0, 0, 0); }
                else x_setcc(b, (cc == JC_LT || cc == JC_GT) ? CC_A : CC_AE, RAX);
                x_enc(b, 0, 0, 1, 0xB6, RAX, RAX, 0, 0, 0, 0);
                g_gp_set(g, j->d, RAX); break; }
            case JO_NOT: g_gp_to(g, j->a, RAX); x_enc(b, 0, 1, 0, 0x83, 6, RAX, 0, 0, 0, 0); xb_b(b, 1); g_gp_set(g, j->d, RAX); break;
            case JO_JMP: g_jump(g, -1, (int)j->imm); break;
            case JO_JT: case JO_JF: { int r = g_gp(g, j->d, RAX); X_ALU_RR(b, 0x85, r, r); g_jump(g, j->op == JO_JT ? CC_NE : CC_E, (int)j->imm); break; }
            case JO_LDEL: {
                int ri = g_gp(g, j->b, RDX);
                x_enc(b, 0, 1, 0, 0x3B, ri, RBP, 1, OFF_AN(j->a), 0, 0); g_jump(g, CC_AE, L_DEOPT);   /* cmp idx, an[a]; jae deopt */
                X_LOAD64(b, RCX, RBP, OFF_ARAW(j->a));
                if (j->g == AK_BOOL || j->g == JAK_STR) { x_enc(b, 0, 0, 1, 0xB6, RAX, RCX, 2, ri, 0, 0); g_gp_set(g, j->d, RAX); }
                else if (g_isf(g, j->d)) { if (g_inreg(g, j->d)) x_enc(b, 0xF2, 0, 1, 0x10, g->loc[j->d], RCX, 2, ri, 3, 0); else { x_enc(b, 0, 1, 0, 0x8B, RAX, RCX, 2, ri, 3, 0); X_STORE64(b, RSP, g_off(g, j->d), RAX); } }
                else { x_enc(b, 0, 1, 0, 0x8B, RAX, RCX, 2, ri, 3, 0); g_gp_set(g, j->d, RAX); }
                break; }
            case JO_STEL: {
                int ri = g_gp(g, j->b, RDX);
                if (k->nest) { x_enc(b, 0, 1, 0, 0x3B, R15, RBP, 1, OFF_LOGEND, 0, 0); g_jump(g, CC_AE, L_DEOPT); }   /* журнал полон — откат итерации */
                x_enc(b, 0, 1, 0, 0x3B, ri, RBP, 1, OFF_AN(j->a), 0, 0); g_jump(g, CC_AE, L_DEOPT);
                X_LOAD64(b, RCX, RBP, OFF_ARAW(j->a));
                /* rax = адрес элемента */
                if (j->g == AK_BOOL) { x_enc(b, 0, 1, 0, 0x8D, RAX, RCX, 2, ri, 0, 0); }
                else { x_enc(b, 0, 1, 0, 0x8D, RAX, RCX, 2, ri, 3, 0); }
                X_STORE64(b, R15, 0, RAX);                                  /* журнал: адрес */
                if (j->g == AK_BOOL) { x_enc(b, 0, 0, 1, 0xB6, RCX, RAX, 1, 0, 0, 0); X_STORE64(b, R15, 8, RCX); x_movi(b, RCX, 1); }
                else { X_LOAD64(b, RCX, RAX, 0); X_STORE64(b, R15, 8, RCX); x_movi(b, RCX, 8); }
                X_STORE64(b, R15, 16, RCX);
                x_alu_ri(b, 0, R15, 24);
                if (g_isf(g, j->d)) { if (g_inreg(g, j->d)) X_SD_ST(b, RAX, 0, g->loc[j->d]); else { X_LOAD64(b, RDX, RSP, g_off(g, j->d)); X_STORE64(b, RAX, 0, RDX); } }
                else {
                    int rv = g_gp(g, j->d, RDX);
                    if (j->g == AK_BOOL) { if (rv >= 4 && rv < 8) { X_MOVRR(b, RDX, rv); rv = RDX; } x_enc(b, 0, 0, 0, 0x88, rv, RAX, 1, 0, 0, 1); }
                    else X_STORE64(b, RAX, 0, rv);
                }
                break; }
            case JO_PUSH: {   /* a[len] = v; len++ — в журнал пишется старая длина; нет места → откат с why=1 */
                X_LOAD64(b, RDX, RBP, OFF_AN(j->a));
                x_enc(b, 0, 1, 0, 0x3B, RDX, RBP, 1, OFF_ACAP(j->a), 0, 0); g_jump(g, CC_AE, L_GROW);
                if (k->nest) { x_enc(b, 0, 1, 0, 0x3B, R15, RBP, 1, OFF_LOGEND, 0, 0); g_jump(g, CC_AE, L_DEOPT); }
                x_enc(b, 0, 1, 0, 0x8D, RAX, RBP, 1, OFF_AN(j->a), 0, 0);
                X_STORE64(b, R15, 0, RAX); X_STORE64(b, R15, 8, RDX); x_movi(b, RCX, 8); X_STORE64(b, R15, 16, RCX); x_alu_ri(b, 0, R15, 24);
                X_LOAD64(b, RCX, RBP, OFF_ARAW(j->a));
                x_enc(b, 0, 1, 0, 0x8D, RAX, RCX, 2, RDX, j->g == AK_BOOL ? 0 : 3, 0);   /* rax = адрес элемента */
                x_enc(b, 0, 1, 0, 0x83, 0, RBP, 1, OFF_AN(j->a), 0, 0); xb_b(b, 1);        /* add qword [an], 1 */
                if (g_isf(g, j->d)) { if (g_inreg(g, j->d)) X_SD_ST(b, RAX, 0, g->loc[j->d]); else { X_LOAD64(b, RDX, RSP, g_off(g, j->d)); X_STORE64(b, RAX, 0, RDX); } }
                else {
                    int rv = g_gp(g, j->d, RDX);
                    if (j->g == AK_BOOL) { if (rv >= 4 && rv < 8) { X_MOVRR(b, RDX, rv); rv = RDX; } x_enc(b, 0, 0, 0, 0x88, rv, RAX, 1, 0, 0, 1); }
                    else X_STORE64(b, RAX, 0, rv);
                }
                break; }
            case JO_STC: {
                X_LOAD64(b, RCX, RBP, OFF_CELL(j->d));
                if (g_isf(g, j->a)) { if (g_inreg(g, j->a)) X_SD_ST(b, RCX, 0, g->loc[j->a]); else { X_LOAD64(b, RAX, RSP, g_off(g, j->a)); X_STORE64(b, RCX, 0, RAX); } }
                else { int r = g_gp(g, j->a, RAX); if (k->fv[j->d].ty == JT_B) X_STORE32(b, RCX, 0, r); else X_STORE64(b, RCX, 0, r); }
                break; }
            case JO_MATH:
                g_x_to(g, j->a, 0); g_x_to(g, j->b, 1);
                x_movi(b, RAX, (int64_t)(uintptr_t)JIT_MATH[j->g]); xb_b(b, 0xFF); xb_b(b, 0xD0);   /* call rax */
                g_x_set(g, j->d, 0); break;
            case JO_CALLS: {
                static const int argr[5] = { RSI, RDX, RCX, R8, R9 };
                for (int q = 0; q < (int)j->imm && q < 5; q++) X_LOAD64(b, argr[q], RSP, g_off(g, j->a + q));
                xb_b(b, 0xE8); xb_32(b, (uint32_t)(g->bodypos - ((int)b->n + 4)));
                X_STORE64(b, RSP, g_off(g, j->d), RAX); break; }
            case JO_RET:
                if (g_isf(g, j->a) && g_inreg(g, j->a)) { X_SD_ST(b, RSP, 0, g->loc[j->a]); X_LOAD64(b, RAX, RSP, 0); }
                else g_gp_to(g, j->a, RAX);
                g_jump(g, -1, L_DONE); break;
            case JO_CONT: g_jump(g, -1, L_CONT); break;
            case JO_STOP: g_jump(g, -1, L_STOP); break;
        }
    }
    /* --- конец итерации и выходы --- */
    int pos_cont = 0, pos_done = 0, pos_stop = 0, pos_deopt = 0, pos_ret = 0, pos_grow = 0;
    if (k->fn) {
        pos_done = (int)b->n; x_alu_ri(b, 0, RSP, g->frame); xb_b(b, 0xC3);
        pos_cont = pos_stop = pos_done; pos_deopt = g->deoptpos;
    } else {
    pos_cont = (int)b->n;
    { int r = g_gp(g, 0, RAX); x_enc(b, 0, 1, 0, 0x03, r == RAX ? RAX : r, RBP, 1, OFF_STEP, 0, 0);   /* add i, [step] (в регистре или в rax) */
      if (!g_inreg(g, 0)) g_gp_set(g, 0, RAX);
      g_jump(g, CC_O, L_DONE); }
    { int at; xb_b(b, 0xE9); at = (int)b->n; xb_32(b, (uint32_t)(Lloop - (at + 4))); }
    pos_done = (int)b->n; x_movi(b, RAX, 0);
    int fx_ret1; x_jmp(b, &fx_ret1);
    pos_stop = (int)b->n; x_movi(b, RAX, 1);
    int fx_ret2; x_jmp(b, &fx_ret2);
    pos_grow = (int)b->n; x_movi(b, RAX, 1); X_STORE64(b, RBP, OFF_WHY, RAX);   /* дальше — обычный откат */
    pos_deopt = (int)b->n;
    if (k->nstore) {   /* откат журнала записей */
        X_LOAD64(b, RAX, RBP, OFF_LOGBASE);
        int Lrb = (int)b->n;
        X_ALU_RR(b, 0x3B, R15, RAX); { int fx; x_jcc(b, CC_BE, &fx);
        x_alu_ri(b, 5, R15, 24);
        X_LOAD64(b, RCX, R15, 0); X_LOAD64(b, RDX, R15, 8);
        x_enc(b, 0, 1, 0, 0x83, 7, R15, 1, 16, 0, 0); xb_b(b, 1);                   /* cmp qword [r15+16], 1 */
        { int f2; x_jcc(b, CC_NE, &f2);
          x_enc(b, 0, 0, 0, 0x88, RDX, RCX, 1, 0, 0, 1);                              /* mov [rcx], dl */
          { int at; xb_b(b, 0xE9); at = (int)b->n; xb_32(b, (uint32_t)(Lrb - (at + 4))); }
          { uint32_t d = (uint32_t)((int)b->n - (f2 + 4)); memcpy(b->p + f2, &d, 4); }
          X_STORE64(b, RCX, 0, RDX);
          { int at; xb_b(b, 0xE9); at = (int)b->n; xb_32(b, (uint32_t)(Lrb - (at + 4))); } }
        { uint32_t d = (uint32_t)((int)b->n - (fx + 4)); memcpy(b->p + fx, &d, 4); } }
    }
    { int r = g_gp(g, 0, RAX); X_STORE64(b, RBP, OFF_DEOPT, r); }
    x_movi(b, RAX, 2);
    pos_ret = (int)b->n;
    x_alu_ri(b, 0, RSP, g->frame);
    xb_b(b, 0x41); xb_b(b, 0x5F); xb_b(b, 0x41); xb_b(b, 0x5E); xb_b(b, 0x41); xb_b(b, 0x5D); xb_b(b, 0x41); xb_b(b, 0x5C);
    xb_b(b, 0x5D); xb_b(b, 0x5B); xb_b(b, 0xC3);
    { uint32_t d = (uint32_t)(pos_ret - (fx_ret1 + 4)); memcpy(b->p + fx_ret1, &d, 4); d = (uint32_t)(pos_ret - (fx_ret2 + 4)); memcpy(b->p + fx_ret2, &d, 4); }
    }
    /* --- разрешение переходов --- */
    for (int i = 0; i < g->nfx; i++) {
        int target = g->fx[i].lbl >= 0 ? g->lblpos[g->fx[i].lbl] : g->fx[i].lbl == L_DEOPT ? pos_deopt : g->fx[i].lbl == L_GROW ? pos_grow : g->fx[i].lbl == L_CONT ? pos_cont : g->fx[i].lbl == L_STOP ? pos_stop : pos_done;
        uint32_t d = (uint32_t)(target - (g->fx[i].at + 4)); memcpy(b->p + g->fx[i].at, &d, 4);
    }
    int ok = !b->err;
    if (ok) {
        size_t len = (b->n + 4095) & ~(size_t)4095;
        void *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m == MAP_FAILED) ok = 0;
        else {
            memcpy(m, b->p, b->n);
            if (mprotect(m, len, PROT_READ | PROT_EXEC) != 0) { munmap(m, len); ok = 0; }
            else { k->mc = (unsigned char *)m; k->mclen = b->n; }
        }
    }
    if (getenv("PRISM_JITDEBUG") && ok) fprintf(stderr, "[jit] native x86-64: %zu bytes\n", b->n);
    { const char *dd = getenv("PRISM_JITX64DUMP"); if (dd && ok) { static int dn; char fn[512]; snprintf(fn, sizeof fn, "%s/k%d.bin", dd, dn++); FILE *f = fopen(fn, "wb"); if (f) { fwrite(b->p, 1, b->n, f); fclose(f); } } }
    if (getenv("PRISM_JITDUMP") && ok) { FILE *f = fopen(getenv("PRISM_JITDUMP"), "wb"); if (f) { fwrite(b->p, 1, b->n, f); fclose(f); } }
    if (ok) jit_dump(k, b->p, b->n);
    free(b->p); free(g);
    return ok;
}
static int jit_native_run(JKern *k, JCtx *x) { return ((int (*)(JCtx *))(void *)k->mc)(x); }
static int jit_native_run_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res) {
    x->err = 0;
    int64_t r = ((int64_t (*)(JCtx *, int64_t, int64_t, int64_t, int64_t, int64_t))(void *)k->mc)(x, a[0], k->np > 1 ? a[1] : 0, k->np > 2 ? a[2] : 0, k->np > 3 ? a[3] : 0, k->np > 4 ? a[4] : 0);
    if (x->err) return 1;
    *res = r; return 0;
}
#endif
/* ===== d8_jitarm64 ===== */
/* ------------------------------------------------------------------------------------------------
   JIT: машинный код AArch64 (ARM64: Android, Termux, Apple Silicon) из промежуточного кода d6_jit.c.
   Устройство то же, что у x86-64: x28 — JCtx, x27 — конец журнала отката, x0–x4 — рабочие,
   слоты int/bool — x9–x15, x19–x26, float — d16–d29, остальное на стеке. Генератор не зависит от машины,
   на которой собран (его можно проверять на любой, дизассемблируя результат).
   ------------------------------------------------------------------------------------------------ */
typedef struct AB { uint32_t *w; int n, cap, err; } AB;
static void a_(AB *b, uint32_t v) { if (b->n >= b->cap) { b->err = 1; return; } b->w[b->n++] = v; }
enum { A_CTX = 28, A_LOG = 27 };
enum { AC_EQ = 0, AC_NE = 1, AC_HS = 2, AC_LO = 3, AC_MI = 4, AC_VS = 6, AC_HI = 8, AC_LS = 9, AC_GE = 10, AC_LT = 11, AC_GT = 12, AC_LE = 13 };
static void a_movi(AB *b, int rd, int64_t v) {
    uint64_t u = (uint64_t)v;
    if (~u <= 0xFFFF) { a_(b, 0x92800000u | (uint32_t)((~u & 0xFFFF) << 5) | rd); return; }
    a_(b, 0xD2800000u | (uint32_t)((u & 0xFFFF) << 5) | rd);
    for (int k = 1; k < 4; k++) { uint32_t h = (uint32_t)((u >> (16 * k)) & 0xFFFF); if (h) a_(b, 0xF2800000u | (uint32_t)(k << 21) | (h << 5) | rd); }
}
#define A_MOV(rd, rm) a_(b, 0xAA0003E0u | ((uint32_t)(rm) << 16) | (rd))
#define A_LDRX(rt, rn, off) a_(b, 0xF9400000u | ((uint32_t)((off) / 8) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_STRX(rt, rn, off) a_(b, 0xF9000000u | ((uint32_t)((off) / 8) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_LDRW(rt, rn, off) a_(b, 0xB9400000u | ((uint32_t)((off) / 4) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_STRW(rt, rn, off) a_(b, 0xB9000000u | ((uint32_t)((off) / 4) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_LDRB(rt, rn, off) a_(b, 0x39400000u | ((uint32_t)(off) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_STRB(rt, rn, off) a_(b, 0x39000000u | ((uint32_t)(off) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_LDRD(rt, rn, off) a_(b, 0xFD400000u | ((uint32_t)((off) / 8) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_STRD(rt, rn, off) a_(b, 0xFD000000u | ((uint32_t)((off) / 8) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_LDRX_RO3(rt, rn, rm) a_(b, 0xF8607800u | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5) | (rt))     /* ldr xt, [xn, xm, lsl #3] */
#define A_LDRB_RO(rt, rn, rm) a_(b, 0x38606800u | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5) | (rt))     /* ldrb wt, [xn, xm] */
#define A_LDRD_RO3(rt, rn, rm) a_(b, 0xFC607800u | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5) | (rt))    /* ldr dt, [xn, xm, lsl #3] */
#define A_RRR(op, rd, rn, rm) a_(b, (op) | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5) | (rd))
#define A_ADD(rd, rn, rm) A_RRR(0x8B000000u, rd, rn, rm)
#define A_ADDS(rd, rn, rm) A_RRR(0xAB000000u, rd, rn, rm)
#define A_SUB(rd, rn, rm) A_RRR(0xCB000000u, rd, rn, rm)
#define A_SUBS(rd, rn, rm) A_RRR(0xEB000000u, rd, rn, rm)
#define A_CMP(rn, rm) A_SUBS(31, rn, rm)
#define A_ADD_LSL3(rd, rn, rm) a_(b, 0x8B000000u | ((uint32_t)(rm) << 16) | (3u << 10) | ((uint32_t)(rn) << 5) | (rd))
#define A_ADDI(rd, rn, imm) a_(b, 0x91000000u | ((uint32_t)(imm) << 10) | ((uint32_t)(rn) << 5) | (rd))
#define A_SUBI(rd, rn, imm) a_(b, 0xD1000000u | ((uint32_t)(imm) << 10) | ((uint32_t)(rn) << 5) | (rd))
/* rd = rn ± v для v до 16 МБ: imm12 и imm12<<12 (кадр с журналом отката может быть больше 4 КБ) */
static void a_adj(AB *b, int sub, int rd, int rn, int v) {
    uint32_t base = sub ? 0xD1000000u : 0x91000000u; int hi = v >> 12, lo = v & 0xFFF;
    if (hi) { a_(b, base | 0x400000u | ((uint32_t)hi << 10) | ((uint32_t)rn << 5) | (uint32_t)rd); rn = rd; }
    if (lo || !hi) a_(b, base | ((uint32_t)lo << 10) | ((uint32_t)rn << 5) | (uint32_t)rd);
}
#define A_CMPI(rn, imm) a_(b, 0xF1000000u | ((uint32_t)(imm) << 10) | ((uint32_t)(rn) << 5) | 31)
#define A_MUL(rd, rn, rm) A_RRR(0x9B007C00u, rd, rn, rm)
#define A_SMULH(rd, rn, rm) A_RRR(0x9B407C00u, rd, rn, rm)
#define A_SDIV(rd, rn, rm) A_RRR(0x9AC00C00u, rd, rn, rm)
#define A_MSUB(rd, rn, rm, ra) a_(b, 0x9B008000u | ((uint32_t)(rm) << 16) | ((uint32_t)(ra) << 10) | ((uint32_t)(rn) << 5) | (rd))
#define A_CMP_ASR63(rn, rm) a_(b, 0xEB800000u | ((uint32_t)(rm) << 16) | (63u << 10) | ((uint32_t)(rn) << 5) | 31)   /* cmp xn, xm, asr #63 */
#define A_CSET(rd, cc) a_(b, 0x9A9F07E0u | ((uint32_t)((cc) ^ 1) << 12) | (rd))
#define A_EOR1(rd, rn) a_(b, 0xD2400000u | ((uint32_t)(rn) << 5) | (rd))   /* eor xd, xn, #1 */
#define A_EORSH(rd, rn, rm, typ, imm) a_(b, 0xCA000000u | ((uint32_t)(typ) << 22) | ((uint32_t)(rm) << 16) | ((uint32_t)(imm) << 10) | ((uint32_t)(rn) << 5) | (rd))   /* eor xd, xn, xm, lsl/lsr #imm */
#define A_LSRI(rd, rn, imm) a_(b, 0xD340FC00u | ((uint32_t)(imm) << 16) | ((uint32_t)(rn) << 5) | (rd))
#define A_FSQRT(rd, rn) a_(b, 0x1E61C000u | ((uint32_t)(rn) << 5) | (rd))
#define A_FCVTZS(rd, rn) a_(b, 0x9E780000u | ((uint32_t)(rn) << 5) | (rd))
#define A_NEGS(rd, rm) A_SUBS(rd, 31, rm)
#define A_RET() a_(b, 0xD65F03C0u)
#define A_FRR(op, rd, rn, rm) a_(b, (op) | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5) | (rd))
#define A_FMOV(rd, rn) a_(b, 0x1E604000u | ((uint32_t)(rn) << 5) | (rd))
#define A_FADD(rd, rn, rm) A_FRR(0x1E602800u, rd, rn, rm)
#define A_FSUB(rd, rn, rm) A_FRR(0x1E603800u, rd, rn, rm)
#define A_FMUL(rd, rn, rm) A_FRR(0x1E600800u, rd, rn, rm)
#define A_FDIV(rd, rn, rm) A_FRR(0x1E601800u, rd, rn, rm)
#define A_FNEG(rd, rn) a_(b, 0x1E614000u | ((uint32_t)(rn) << 5) | (rd))
#define A_FCMP(rn, rm) a_(b, 0x1E602000u | ((uint32_t)(rm) << 16) | ((uint32_t)(rn) << 5))
#define A_FCMP0(rn) a_(b, 0x1E602008u | ((uint32_t)(rn) << 5))
#define A_SCVTF(rd, rn) a_(b, 0x9E620000u | ((uint32_t)(rn) << 5) | (rd))
#define A_FMOV_DX(rd, rn) a_(b, 0x9E670000u | ((uint32_t)(rn) << 5) | (rd))
#define A_STP(rt, rt2, rn, off) a_(b, 0xA9000000u | ((uint32_t)(((off) / 8) & 0x7F) << 15) | ((uint32_t)(rt2) << 10) | ((uint32_t)(rn) << 5) | (rt))
#define A_LDP(rt, rt2, rn, off) a_(b, 0xA9400000u | ((uint32_t)(((off) / 8) & 0x7F) << 15) | ((uint32_t)(rt2) << 10) | ((uint32_t)(rn) << 5) | (rt))

typedef struct AFix { int at, lbl, kind, reg; } AFix;   /* kind: 0 b, 1 b.cond (reg = cond), 2 cbz, 3 cbnz (reg = rt) */
typedef struct AG {
    AB b; JKern *k; int loc[JIT_MAXSL]; int frame, spillbase, logoff, bodypos, deoptpos;
    AFix fx[JIT_MAXCODE * 2 + 64]; int nfx; int lblpos[JIT_MAXCODE + 8];
} AG;
#define AO_CELL(i) ((int)offsetof(JCtx, cell) + 8 * (i))
#define AO_ARAW(i) ((int)offsetof(JCtx, araw) + 8 * (i))
#define AO_AN(i) ((int)offsetof(JCtx, an) + 8 * (i))
#define AO_ACAP(i) ((int)offsetof(JCtx, acap) + 8 * (i))
#define AO_WHY ((int)offsetof(JCtx, why))
#define AO_LOGBASE ((int)offsetof(JCtx, logbase))
#define AO_LOGEND ((int)offsetof(JCtx, logend))
#define AO_START ((int)offsetof(JCtx, start))
#define AO_END ((int)offsetof(JCtx, end))
#define AO_STEP ((int)offsetof(JCtx, step))
#define AO_DEOPT ((int)offsetof(JCtx, deopt_i))
#define AO_SAVSP ((int)offsetof(JCtx, savsp))
#define AO_ERR ((int)offsetof(JCtx, err))
#define AO_STKLIM ((int)offsetof(JCtx, stklim))
#define AL_DEOPT (-1)
#define AL_CONT (-2)
#define AL_STOP (-3)
#define AL_DONE (-4)
#define AL_GROW (-5)   /* нехватка ёмкости при JO_PUSH: why=1 и откат итерации */

static int ag_isf(AG *g, int s) { return g->k->sty[s] == JT_F; }
static int ag_inreg(AG *g, int s) { return g->loc[s] >= 0; }
static int ag_off(AG *g, int s) { return g->spillbase + (-g->loc[s] - 1); }
static int ag_gp(AG *g, int s, int tmp) { AB *b = &g->b; if (ag_inreg(g, s)) return g->loc[s]; A_LDRX(tmp, 31, ag_off(g, s)); return tmp; }
static void ag_gp_set(AG *g, int s, int r) { AB *b = &g->b; if (ag_inreg(g, s)) { if (g->loc[s] != r) A_MOV(g->loc[s], r); } else A_STRX(r, 31, ag_off(g, s)); }
static int ag_fp(AG *g, int s, int tmp) { AB *b = &g->b; if (ag_inreg(g, s)) return g->loc[s]; A_LDRD(tmp, 31, ag_off(g, s)); return tmp; }
static void ag_fp_set(AG *g, int s, int d) { AB *b = &g->b; if (ag_inreg(g, s)) { if (g->loc[s] != d) A_FMOV(g->loc[s], d); } else A_STRD(d, 31, ag_off(g, s)); }
static void ag_br(AG *g, int kind, int reg, int lbl) {   /* kind 0: b; 1: b.cond reg; 2: cbz reg; 3: cbnz reg */
    AB *b = &g->b;
    if (g->nfx >= (int)(sizeof g->fx / sizeof g->fx[0])) { b->err = 1; return; }
    g->fx[g->nfx].at = b->n; g->fx[g->nfx].lbl = lbl; g->fx[g->nfx].kind = kind; g->fx[g->nfx].reg = reg; g->nfx++;
    a_(b, 0);
}
#define AG_B(l) ag_br(g, 0, 0, l)
#define AG_BC(cc, l) ag_br(g, 1, cc, l)

/* Генерирует код в buf (слов не больше cap). Возвращает число слов или 0, если не вышло. */
static void ag_row(AG *g, JI *j) {
    AB *b = &g->b;
    int ri = ag_gp(g, j->a, 0);
    A_LDRX(1, A_CTX, AO_AN(j->b)); A_CMP(ri, 1); AG_BC(AC_HS, AL_DEOPT);
    A_LDRX(1, A_CTX, AO_ARAW(j->b));
    A_ADD(2, ri, ri); A_ADD_LSL3(2, 1, 2);                                    /* x2 = строки + idx * 16 */
    if (j->g == JAK_STR) {
        A_LDRW(1, 2, (int)offsetof(Value, t)); A_CMPI(1, T_STR); AG_BC(AC_NE, AL_DEOPT);
        A_LDRX(2, 2, (int)offsetof(Value, u));
        A_LDRW(1, 2, (int)offsetof(Str, asc)); A_CMPI(1, 1); AG_BC(AC_NE, AL_DEOPT);
        A_LDRX(1, 2, (int)offsetof(Str, s)); A_STRX(1, A_CTX, AO_ARAW(j->d));
        A_LDRW(1, 2, (int)offsetof(Str, len)); A_STRX(1, A_CTX, AO_AN(j->d));
        return;
    }
    A_LDRW(1, 2, (int)offsetof(Value, t)); A_CMPI(1, T_ARR); AG_BC(AC_NE, AL_DEOPT);
    A_LDRX(2, 2, (int)offsetof(Value, u));
    A_LDRW(1, 2, (int)offsetof(Arr, kind)); A_CMPI(1, j->g); AG_BC(AC_NE, AL_DEOPT);
    A_LDRX(1, 2, (int)offsetof(Arr, raw)); A_STRX(1, A_CTX, AO_ARAW(j->d));
    A_LDRW(1, 2, (int)offsetof(Arr, n)); A_STRX(1, A_CTX, AO_AN(j->d));
}
static int jit_a64_gen(JKern *k, uint32_t *buf, int cap) {
    AG *g = (AG *)calloc(1, sizeof(AG)); if (!g) return 0;
    g->k = k; g->b.w = buf; g->b.cap = cap; AB *b = &g->b;
    int cnt[JIT_MAXSL]; memset(cnt, 0, sizeof cnt); cnt[0] += 1000;
    uint8_t dep[JIT_MAXCODE]; jit_loopdepth(k, dep);
    for (int i = 0; i < k->n; i++) {
        JI *j = &k->code[i];
        for (int rep = 0, w = 1 + 7 * dep[i]; rep < w; rep++) switch (j->op) {
            case JO_CI: case JO_CF: case JO_LDC: cnt[j->d]++; break;
            case JO_MOV: case JO_NEGI: case JO_NEGF: case JO_NOT: case JO_I2F: case JO_XS: case JO_RNGF: case JO_F2I: case JO_SQRT: case JO_LDM: cnt[j->d]++; cnt[j->a]++; break;
            case JO_ADDI: case JO_SUBI: case JO_MULI: case JO_MODI: case JO_DIVI: case JO_CMPI: cnt[j->d]++; cnt[j->a]++; if (!j->ib) cnt[j->b]++; break;
            case JO_ADDF: case JO_SUBF: case JO_MULF: case JO_DIVF: case JO_CMPF: cnt[j->d]++; cnt[j->a]++; cnt[j->b]++; break;
            case JO_JT: case JO_JF: cnt[j->d]++; break;
            case JO_LDEL: case JO_STEL: cnt[j->d]++; cnt[j->b]++; break;
            case JO_PUSH: cnt[j->d]++; break;
            case JO_STC: cnt[j->a]++; break;
            case JO_ROW: cnt[j->a]++; break;
            case JO_ELV: cnt[j->d]++; cnt[j->b]++; break;
            case JO_LEN: cnt[j->d]++; break;
            case JO_MATH: cnt[j->d]++; cnt[j->a]++; cnt[j->b]++; break;
        }
    }
    static const int gpregs[] = { 9, 10, 11, 12, 13, 14, 15, 19, 20, 21, 22, 23, 24, 25, 26 };
    const int *gpr = gpregs + (k->hascall ? 7 : 0); int gpn = k->hascall ? 8 : 15, nfmax = k->hascall ? 0 : 14;   /* при вызовах libm: только x19..x26, float — на стеке */
    int ng = 0, nf = 0, nspill = 0;
    int order[JIT_MAXSL]; for (int i = 0; i < k->nslots; i++) order[i] = i;
    for (int i = 1; i < k->nslots; i++) { int v = order[i], q = i - 1; while (q >= 0 && cnt[order[q]] < cnt[v]) { order[q + 1] = order[q]; q--; } order[q + 1] = v; }
    for (int oi = 0; oi < k->nslots; oi++) {
        int s = order[oi];
        if (cnt[s] == 0) { g->loc[s] = -1; continue; }
        if (k->sty[s] == JT_F) { if (nf < nfmax) g->loc[s] = 16 + nf++; else g->loc[s] = -(nspill++ * 8) - 1; }
        else { if (ng < gpn) g->loc[s] = gpr[ng++]; else g->loc[s] = -(nspill++ * 8) - 1; }
    }
    g->spillbase = 96; g->logoff = 96 + nspill * 8; g->frame = g->logoff; g->frame = (g->frame + 15) & ~15;
    int leaf = k->fn && !k->hascall;   /* без самовызовов и libm — слоты в регистрах (см. d7_jitx64.c) */
    for (int i = 0; leaf && i < k->n; i++) if (k->code[i].op == JO_CALLS) leaf = 0;
    if (leaf) { g->spillbase = 16; g->frame = ((nspill + 1) * 8 + 16 + 15) & ~15; }
    else if (k->fn) {   /* целая функция: кадр на вызов, все слоты на стеке; [sp+0] — адрес возврата */
        for (int sl = 0; sl < k->nslots; sl++) g->loc[sl] = -(sl * 8) - 1;
        g->spillbase = 16; g->frame = (k->nslots * 8 + 16 + 15) & ~15;
    }
    if (g->logoff > 4000 || g->frame > (1 << 20)) { free(g); return 0; }   /* смещения в стеке кодируются 12 битами */
    /* пролог */
    if (k->fn) {
        A_SUBI(31, 31, 96);
        A_STP(19, 20, 31, 0); A_STP(21, 22, 31, 16); A_STP(23, 24, 31, 32); A_STP(25, 26, 31, 48); A_STP(27, 28, 31, 64); A_STP(29, 30, 31, 80);
        A_MOV(A_CTX, 0);
        A_ADDI(9, 31, 0); A_STRX(9, A_CTX, AO_SAVSP);
        int fxbl = b->n; a_(b, 0);                              /* bl body (x1..x4 — аргументы) */
        int fxb = b->n; a_(b, 0);                               /* b epilogue */
        g->deoptpos = b->n;                                     /* отказ из любой глубины: вернуть стек и выйти */
        A_LDRX(9, A_CTX, AO_SAVSP); A_ADDI(31, 9, 0); a_movi(b, 9, 1); A_STRX(9, A_CTX, AO_ERR); a_movi(b, 0, 0);
        int pos_e = b->n;
        A_LDP(19, 20, 31, 0); A_LDP(21, 22, 31, 16); A_LDP(23, 24, 31, 32); A_LDP(25, 26, 31, 48); A_LDP(27, 28, 31, 64); A_LDP(29, 30, 31, 80);
        A_ADDI(31, 31, 96); A_RET();
        b->w[fxb] = 0x14000000u | (uint32_t)((pos_e - fxb) & 0x3FFFFFF);
        g->bodypos = b->n; b->w[fxbl] = 0x94000000u | (uint32_t)((g->bodypos - fxbl) & 0x3FFFFFF);
        a_adj(b, 1, 31, 31, g->frame); A_STRX(30, 31, 0);
        A_ADDI(0, 31, 0); A_LDRX(9, A_CTX, AO_STKLIM); A_CMP(0, 9); AG_BC(AC_LO, AL_DEOPT);
        for (int i = 0; i < k->np; i++) {
            if (!leaf) A_STRX(1 + i, 31, ag_off(g, i));
            else if (!cnt[i]) continue;
            else if (ag_isf(g, i) && ag_inreg(g, i)) A_FMOV_DX(g->loc[i], 1 + i);
            else ag_gp_set(g, i, 1 + i);
        }
    } else {
    a_adj(b, 1, 31, 31, g->frame);
    A_STP(19, 20, 31, 0); A_STP(21, 22, 31, 16); A_STP(23, 24, 31, 32); A_STP(25, 26, 31, 48); A_STP(27, 28, 31, 64); A_STP(29, 30, 31, 80);
    A_MOV(A_CTX, 0);
    }
    for (int i = 0; i < k->n; i++) {
        JI *j = &k->code[i]; if (j->op != JO_LDC) continue;
        A_LDRX(1, A_CTX, AO_CELL(j->a));
        if (ag_isf(g, j->d)) { if (ag_inreg(g, j->d)) A_LDRD(g->loc[j->d], 1, 0); else { A_LDRX(2, 1, 0); A_STRX(2, 31, ag_off(g, j->d)); } }
        else { if (j->g == JT_B) A_LDRW(2, 1, 0); else A_LDRX(2, 1, 0); ag_gp_set(g, j->d, 2); }
    }
    int Lloop = 0;
    if (!k->fn) {
    A_LDRX(0, A_CTX, AO_START); ag_gp_set(g, 0, 0);
    if (k->nstore) A_LDRX(A_LOG, A_CTX, AO_LOGBASE);
    for (int pc = 0; pc < k->n; pc++) if (k->code[pc].op == JO_ROW && k->code[pc].cc) ag_row(g, &k->code[pc]);   /* строки по неизменному индексу — один раз до цикла */
    Lloop = b->n;
    { int r = ag_gp(g, 0, 0); A_LDRX(1, A_CTX, AO_END); A_CMP(r, 1); AG_BC(AC_GE, AL_DONE); }
    if (k->nstore) A_LDRX(A_LOG, A_CTX, AO_LOGBASE);   /* x27 = начало журнала */
    }
    for (int pc = 0; pc < k->n && !b->err; pc++) {
        JI *j = &k->code[pc];
        switch (j->op) {
            case JO_LDC: break;
            case JO_LBL: g->lblpos[j->d] = b->n; break;
            case JO_CI: a_movi(b, 0, j->imm); ag_gp_set(g, j->d, 0); break;
            case JO_CF: a_movi(b, 0, j->imm); if (ag_inreg(g, j->d)) A_FMOV_DX(g->loc[j->d], 0); else A_STRX(0, 31, ag_off(g, j->d)); break;
            case JO_MOV:
                if (ag_isf(g, j->d)) { int r = ag_fp(g, j->a, 0); ag_fp_set(g, j->d, r); }
                else { int r = ag_gp(g, j->a, 0); ag_gp_set(g, j->d, r); }
                break;
            case JO_ADDI: case JO_SUBI: {
                int ra = ag_gp(g, j->a, 0), rb;
                if (j->ib) { a_movi(b, 1, j->imm); rb = 1; } else rb = ag_gp(g, j->b, 1);
                if (j->op == JO_ADDI) A_ADDS(2, ra, rb); else A_SUBS(2, ra, rb);
                AG_BC(AC_VS, AL_DEOPT); ag_gp_set(g, j->d, 2); break; }
            case JO_MULI: {
                int ra = ag_gp(g, j->a, 0), rb;
                if (j->ib) { a_movi(b, 1, j->imm); rb = 1; } else rb = ag_gp(g, j->b, 1);
                A_MUL(2, ra, rb); A_SMULH(3, ra, rb); A_CMP_ASR63(3, 2); AG_BC(AC_NE, AL_DEOPT);
                ag_gp_set(g, j->d, 2); break; }
            case JO_MODI: {
                if (j->ib && j->imm > 0 && !(j->imm & (j->imm - 1))) {   /* x & (m-1) */
                    int ra = ag_gp(g, j->a, 0); a_movi(b, 1, j->imm - 1); a_(b, 0x8A000000u | (1u << 16) | ((uint32_t)ra << 5) | 2u);
                    ag_gp_set(g, j->d, 2); break; }
                int rb; if (j->ib) { a_movi(b, 1, j->imm); rb = 1; } else { rb = ag_gp(g, j->b, 1); A_CMPI(rb, 0); AG_BC(AC_LE, AL_DEOPT); }
                int ra = ag_gp(g, j->a, 0);
                A_SDIV(2, ra, rb); A_MSUB(2, 2, rb, ra);               /* x2 = a - (a/b)*b */
                A_CMPI(2, 0); { int at = b->n; a_(b, 0); /* b.ge +2 */ A_ADD(2, 2, rb); b->w[at] = 0x54000000u | (2u << 5) | AC_GE; }
                ag_gp_set(g, j->d, 2); break; }
            case JO_NEGI: { int ra = ag_gp(g, j->a, 0); A_NEGS(2, ra); AG_BC(AC_VS, AL_DEOPT); ag_gp_set(g, j->d, 2); break; }
            case JO_ADDF: case JO_SUBF: case JO_MULF: {
                int ra = ag_fp(g, j->a, 0), rb = ag_fp(g, j->b, 1);
                if (j->op == JO_ADDF) A_FADD(2, ra, rb); else if (j->op == JO_SUBF) A_FSUB(2, ra, rb); else A_FMUL(2, ra, rb);
                ag_fp_set(g, j->d, 2); break; }
            case JO_DIVF: {
                int ra = ag_fp(g, j->a, 0), rb = ag_fp(g, j->b, 1);
                A_FCMP0(rb); AG_BC(AC_EQ, AL_DEOPT);
                A_FDIV(2, ra, rb); ag_fp_set(g, j->d, 2); break; }
            case JO_NEGF: { int ra = ag_fp(g, j->a, 0); A_FNEG(2, ra); ag_fp_set(g, j->d, 2); break; }
            case JO_I2F: {
                int ra = ag_gp(g, j->a, 0);
                if (j->g) { a_movi(b, 1, 9007199254740991LL); A_ADD(2, ra, 1); a_movi(b, 1, 18014398509481983LL); A_CMP(2, 1); AG_BC(AC_HS, AL_DEOPT); }
                A_SCVTF(2, ra); ag_fp_set(g, j->d, 2); break; }
            case JO_CMPI: {
                int ra = ag_gp(g, j->a, 0), rb;
                if (j->ib) { a_movi(b, 1, j->imm); rb = 1; } else rb = ag_gp(g, j->b, 1);
                A_CMP(ra, rb);
                static const int ccs[] = { AC_EQ, AC_NE, AC_LT, AC_GT, AC_LE, AC_GE }, inv[] = { 1, 0, 5, 4, 3, 2 };
                if (k->fuse && k->fuse[pc]) { const JI *nx = &k->code[pc + 1]; AG_BC(ccs[nx->op == JO_JT ? j->cc : inv[j->cc]], (int)nx->imm); pc++; break; }
                A_CSET(2, ccs[j->cc]); ag_gp_set(g, j->d, 2); break; }
            case JO_CMPF: {
                int ra = ag_fp(g, j->a, 0), rb = ag_fp(g, j->b, 1);
                A_FCMP(ra, rb);
                static const int ccs[] = { AC_EQ, AC_NE, AC_MI, AC_GT, AC_LS, AC_GE };
                A_CSET(2, ccs[j->cc]); ag_gp_set(g, j->d, 2); break; }
            case JO_NOP: break;
            case JO_SQRT: { int ra = ag_fp(g, j->a, 0); A_FSQRT(2, ra); ag_fp_set(g, j->d, 2); break; }
            case JO_DIVI: {
                int sh = jit_pow2_slot(k, j->b);
                if (sh >= 0) { int ra = ag_gp(g, j->a, 0); a_(b, 0x9340FC00u | ((uint32_t)sh << 16) | ((uint32_t)ra << 5) | 2u); ag_gp_set(g, j->d, 2); break; }   /* asr */
                int rb = ag_gp(g, j->b, 1); A_CMPI(rb, 0); AG_BC(AC_LE, AL_DEOPT);
                int ra = ag_gp(g, j->a, 0);
                A_SDIV(2, ra, rb); A_MSUB(16, 2, rb, ra);              /* x16 = a - q*b */
                A_CMPI(16, 0); { int at = b->n; a_(b, 0); A_SUBI(2, 2, 1); b->w[at] = 0x54000000u | (2u << 5) | AC_GE; }   /* остаток < 0 → q-- */
                ag_gp_set(g, j->d, 2); break; }
            case JO_LDM: {
                int ra = ag_gp(g, j->a, 0);
                if (j->g == 8) A_LDRX(2, ra, (int)j->imm); else if (j->g == 4) A_LDRW(2, ra, (int)j->imm); else A_LDRB(2, ra, (int)j->imm);
                ag_gp_set(g, j->d, 2); break; }
            case JO_ELV: {
                int ri = ag_gp(g, j->b, 0);
                A_LDRX(1, A_CTX, AO_AN(j->a)); A_CMP(ri, 1); AG_BC(AC_HS, AL_DEOPT);
                A_LDRX(1, A_CTX, AO_ARAW(j->a));
                A_ADD(2, ri, ri); A_ADD_LSL3(2, 1, 2);
                A_LDRW(1, 2, (int)offsetof(Value, t)); A_CMPI(1, T_STR); AG_BC(AC_NE, AL_DEOPT);
                A_LDRX(2, 2, (int)offsetof(Value, u));
                ag_gp_set(g, j->d, 2); break; }
            case JO_LEN: A_LDRX(2, A_CTX, AO_AN(j->a)); ag_gp_set(g, j->d, 2); break;
            case JO_F2I: {
                int ra = ag_fp(g, j->a, 0);
                A_FCMP(ra, ra); AG_BC(AC_VS, AL_DEOPT);                                   /* NaN */
                A_FCVTZS(2, ra);
                a_movi(b, 1, INT64_MAX); A_CMP(2, 1); AG_BC(AC_EQ, AL_DEOPT);           /* насыщение = переполнение */
                a_movi(b, 1, INT64_MIN); A_CMP(2, 1); AG_BC(AC_EQ, AL_DEOPT);
                ag_gp_set(g, j->d, 2); break; }
            case JO_ROW: if (!j->cc) ag_row(g, j); break;
            case JO_XS: { int ra = ag_gp(g, j->a, 0); A_MOV(2, ra); A_EORSH(2, 2, 2, 0, 13); A_EORSH(2, 2, 2, 1, 7); A_EORSH(2, 2, 2, 0, 17); ag_gp_set(g, j->d, 2); break; }
            case JO_RNGF: { int ra = ag_gp(g, j->a, 0); A_LSRI(2, ra, 11); A_SCVTF(2, 2); a_movi(b, 1, (int64_t)0x3CA0000000000000ULL); A_FMOV_DX(3, 1); A_FMUL(2, 2, 3); ag_fp_set(g, j->d, 2); break; }
            case JO_NOT: { int ra = ag_gp(g, j->a, 0); A_EOR1(2, ra); ag_gp_set(g, j->d, 2); break; }
            case JO_JMP: AG_B((int)j->imm); break;
            case JO_JT: case JO_JF: { int r = ag_gp(g, j->d, 0); ag_br(g, j->op == JO_JT ? 3 : 2, r, (int)j->imm); break; }
            case JO_LDEL: case JO_STEL: {
                int ri = ag_gp(g, j->b, 0);                           /* индекс */
                if (j->op == JO_STEL && k->nest) { A_LDRX(1, A_CTX, AO_LOGEND); A_CMP(A_LOG, 1); AG_BC(AC_HS, AL_DEOPT); }   /* журнал полон — откат итерации */
                A_LDRX(1, A_CTX, AO_AN(j->a)); A_CMP(ri, 1); AG_BC(AC_HS, AL_DEOPT);
                A_LDRX(1, A_CTX, AO_ARAW(j->a));
                if (j->op == JO_LDEL) {
                    if (j->g == AK_BOOL || j->g == JAK_STR) { A_LDRB_RO(2, 1, ri); ag_gp_set(g, j->d, 2); }
                    else if (ag_isf(g, j->d)) { if (ag_inreg(g, j->d)) A_LDRD_RO3(g->loc[j->d], 1, ri); else { A_LDRX_RO3(2, 1, ri); A_STRX(2, 31, ag_off(g, j->d)); } }
                    else { A_LDRX_RO3(2, 1, ri); ag_gp_set(g, j->d, 2); }
                } else {
                    if (j->g == AK_BOOL) A_ADD(0, 1, ri); else A_ADD_LSL3(0, 1, ri);   /* x0 = адрес элемента */
                    A_STRX(0, A_LOG, 0);
                    if (j->g == AK_BOOL) { A_LDRB(2, 0, 0); A_STRX(2, A_LOG, 8); a_movi(b, 3, 1); }
                    else { A_LDRX(2, 0, 0); A_STRX(2, A_LOG, 8); a_movi(b, 3, 8); }
                    A_STRX(3, A_LOG, 16); A_ADDI(A_LOG, A_LOG, 24);
                    if (ag_isf(g, j->d)) { int r = ag_fp(g, j->d, 0); A_STRD(r, 0, 0); }
                    else { int r = ag_gp(g, j->d, 2); if (j->g == AK_BOOL) A_STRB(r, 0, 0); else A_STRX(r, 0, 0); }
                }
                break; }
            case JO_PUSH: {   /* a[len] = v; len++ — в журнал пишется старая длина; нет места → откат с why=1 */
                A_LDRX(1, A_CTX, AO_AN(j->a)); A_LDRX(2, A_CTX, AO_ACAP(j->a)); A_CMP(1, 2); AG_BC(AC_HS, AL_GROW);
                if (k->nest) { A_LDRX(3, A_CTX, AO_LOGEND); A_CMP(A_LOG, 3); AG_BC(AC_HS, AL_DEOPT); }
                a_adj(b, 0, 0, A_CTX, AO_AN(j->a)); A_STRX(0, A_LOG, 0); A_STRX(1, A_LOG, 8); a_movi(b, 3, 8); A_STRX(3, A_LOG, 16); A_ADDI(A_LOG, A_LOG, 24);
                A_LDRX(0, A_CTX, AO_ARAW(j->a));
                if (j->g == AK_BOOL) A_ADD(0, 0, 1); else A_ADD_LSL3(0, 0, 1);   /* x0 = адрес элемента */
                A_ADDI(1, 1, 1); A_STRX(1, A_CTX, AO_AN(j->a));
                if (ag_isf(g, j->d)) { int r = ag_fp(g, j->d, 0); A_STRD(r, 0, 0); }
                else { int r = ag_gp(g, j->d, 2); if (j->g == AK_BOOL) A_STRB(r, 0, 0); else A_STRX(r, 0, 0); }
                break; }
            case JO_STC: {
                A_LDRX(1, A_CTX, AO_CELL(j->d));
                if (ag_isf(g, j->a)) { int r = ag_fp(g, j->a, 0); A_STRD(r, 1, 0); }
                else { int r = ag_gp(g, j->a, 0); if (k->fv[j->d].ty == JT_B) A_STRW(r, 1, 0); else A_STRX(r, 1, 0); }
                break; }
            case JO_MATH: {
                int ra = ag_fp(g, j->a, 0); if (ra != 0) A_FMOV(0, ra);
                int rb = ag_fp(g, j->b, 1); if (rb != 1) A_FMOV(1, rb);
                a_movi(b, 16, (int64_t)(uintptr_t)JIT_MATH[j->g]); a_(b, 0xD63F0200u);   /* blr x16 */
                ag_fp_set(g, j->d, 0); break; }
            case JO_CALLS:
                for (int q = 0; q < (int)j->imm && q < 5; q++) A_LDRX(1 + q, 31, ag_off(g, j->a + q));
                a_(b, 0x94000000u | (uint32_t)((g->bodypos - b->n) & 0x3FFFFFF));
                A_STRX(0, 31, ag_off(g, j->d)); break;
            case JO_RET:
                if (!ag_inreg(g, j->a)) A_LDRX(0, 31, ag_off(g, j->a));
                else if (ag_isf(g, j->a)) { A_STRD(g->loc[j->a], 31, g->spillbase); A_LDRX(0, 31, g->spillbase); }
                else A_MOV(0, g->loc[j->a]);
                AG_B(AL_DONE); break;
            case JO_DEOPT: AG_B(AL_DEOPT); break;
            case JO_CONT: AG_B(AL_CONT); break;
            case JO_STOP: AG_B(AL_STOP); break;
        }
    }
    int pos_cont = 0, pos_done = 0, pos_stop = 0, pos_deopt = 0, pos_ret = 0, pos_grow = 0;
    if (k->fn) {
        pos_done = b->n; A_LDRX(30, 31, 0); a_adj(b, 0, 31, 31, g->frame); A_RET();
        pos_cont = pos_stop = pos_done; pos_deopt = g->deoptpos;
    } else {
    pos_cont = b->n;
    { int r = ag_gp(g, 0, 0); A_LDRX(1, A_CTX, AO_STEP); A_ADDS(2, r, 1); AG_BC(AC_VS, AL_DONE); ag_gp_set(g, 0, 2); }
    AG_B(-100 - Lloop);   /* назад к началу цикла (кодируем адрес прямо в метке) */
    pos_done = b->n; a_movi(b, 0, 0); int fxr1 = b->n; a_(b, 0);
    pos_stop = b->n; a_movi(b, 0, 1); int fxr2 = b->n; a_(b, 0);
    pos_grow = b->n; a_movi(b, 0, 1); A_STRX(0, A_CTX, AO_WHY);   /* дальше — обычный откат */
    pos_deopt = b->n;
    if (k->nstore) {
        A_LDRX(0, A_CTX, AO_LOGBASE);
        int Lrb = b->n;
        A_CMP(A_LOG, 0); int fxe = b->n; a_(b, 0);                    /* b.ls done */
        A_SUBI(A_LOG, A_LOG, 24); A_LDRX(1, A_LOG, 0); A_LDRX(2, A_LOG, 8); A_LDRX(3, A_LOG, 16);
        A_CMPI(3, 1); int fxn = b->n; a_(b, 0);                      /* b.ne eight */
        A_STRB(2, 1, 0); a_(b, 0x14000000u | (uint32_t)((Lrb - b->n) & 0x3FFFFFF));
        b->w[fxn] = 0x54000000u | ((uint32_t)(b->n - fxn) << 5) | AC_NE;
        A_STRX(2, 1, 0); a_(b, 0x14000000u | (uint32_t)((Lrb - b->n) & 0x3FFFFFF));
        b->w[fxe] = 0x54000000u | ((uint32_t)(b->n - fxe) << 5) | AC_LS;
    }
    { int r = ag_gp(g, 0, 0); A_STRX(r, A_CTX, AO_DEOPT); }
    a_movi(b, 0, 2);
    pos_ret = b->n;
    A_LDP(19, 20, 31, 0); A_LDP(21, 22, 31, 16); A_LDP(23, 24, 31, 32); A_LDP(25, 26, 31, 48); A_LDP(27, 28, 31, 64); A_LDP(29, 30, 31, 80);
    a_adj(b, 0, 31, 31, g->frame);
    A_RET();
    b->w[fxr1] = 0x14000000u | (uint32_t)((pos_ret - fxr1) & 0x3FFFFFF);
    b->w[fxr2] = 0x14000000u | (uint32_t)((pos_ret - fxr2) & 0x3FFFFFF);
    }
    for (int i = 0; i < g->nfx; i++) {
        AFix *f = &g->fx[i]; int target;
        if (f->lbl <= -100) target = -f->lbl - 100;
        else target = f->lbl >= 0 ? g->lblpos[f->lbl] : f->lbl == AL_DEOPT ? pos_deopt : f->lbl == AL_GROW ? pos_grow : f->lbl == AL_CONT ? pos_cont : f->lbl == AL_STOP ? pos_stop : pos_done;
        int off = target - f->at; uint32_t w;
        if (f->kind == 0) w = 0x14000000u | (uint32_t)(off & 0x3FFFFFF);
        else if (f->kind == 1) w = 0x54000000u | ((uint32_t)(off & 0x7FFFF) << 5) | (uint32_t)f->reg;
        else if (f->kind == 2) w = 0xB4000000u | ((uint32_t)(off & 0x7FFFF) << 5) | (uint32_t)f->reg;
        else w = 0xB5000000u | ((uint32_t)(off & 0x7FFFF) << 5) | (uint32_t)f->reg;
        b->w[f->at] = w;
    }
    int n = b->err ? 0 : b->n;
    free(g);
    return n;
}

#if defined(__aarch64__) && !defined(PRISM_NO_JIT_NATIVE)
#include <sys/mman.h>
static int jit_native_compile(JKern *k) {
    for (int i = 0; i < k->n; i++) if (k->code[i].op == JO_STREQ) return 0;   /* сравнение строк — только в переносимом исполнителе */
    int cap = 16384; uint32_t *w = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)cap); if (!w) return 0;
    int n = jit_a64_gen(k, w, cap); int ok = n > 0;
    if (ok) {
        size_t bytes = (size_t)n * 4, len = (bytes + 4095) & ~(size_t)4095;
        void *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m == MAP_FAILED) ok = 0;
        else {
            memcpy(m, w, bytes);
            if (mprotect(m, len, PROT_READ | PROT_EXEC) != 0) { munmap(m, len); ok = 0; }
            else { __builtin___clear_cache((char *)m, (char *)m + bytes); k->mc = (unsigned char *)m; k->mclen = bytes; }
        }
    }
    if (getenv("PRISM_JITDEBUG") && ok) fprintf(stderr, "[jit] native aarch64: %d instructions\n", n);
    if (ok) jit_dump(k, w, (size_t)n * 4);
    free(w); return ok;
}
static int jit_native_run(JKern *k, JCtx *x) { return ((int (*)(JCtx *))(void *)k->mc)(x); }
static int jit_native_run_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res) {
    x->err = 0;
    int64_t r = ((int64_t (*)(JCtx *, int64_t, int64_t, int64_t, int64_t, int64_t))(void *)k->mc)(x, a[0], k->np > 1 ? a[1] : 0, k->np > 2 ? a[2] : 0, k->np > 3 ? a[3] : 0, k->np > 4 ? a[4] : 0);
    if (x->err) return 1;
    *res = r; return 0;
}
#elif !defined(JIT_HAVE_X64)
static int jit_native_compile(JKern *k) { (void)k; return 0; }
static int jit_native_run(JKern *k, JCtx *x) { (void)k; (void)x; return 2; }
static int jit_native_run_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res) { (void)k; (void)x; (void)a; (void)res; return 1; }
#endif

/* Проверка генератора ARM64 на любой машине: PRISM_JITA64=каталог. Перед каждым запуском цикла снимается состояние,
   цикл выполняется эталоном (jit_run_ir), снимается итог, и всё пишется в файл вместе с ARM64-кодом,
   который затем прогоняет эмулятор (tests/jit/a64emu.py). */
typedef struct AReg { void *p; size_t n; } AReg;
/* области памяти массивов массивов (Value[], структуры Arr, данные строк): эмулятору нужны с теми же адресами */
static int a64_regions(JKern *k, JCtx *x, AReg *r, int cap) {
    int nr = 0;
    if (k->narr && k->iterk == 9) {   /* цикл по .chars(): массив значений-строк, каждая — заголовок Str и байты (односимвольные ASCII — общая таблица) */
        Value *vs = (Value *)x->araw[0]; int n = (int)x->an[0];
        if (nr < cap) { r[nr].p = g_ascii1; r[nr].n = sizeof g_ascii1; nr++; }
        for (int q = 0; q < n && nr + 2 <= cap; q++) {
            if (vs[q].t != T_STR) continue;
            Str *st = vs[q].u.s;
            if ((char *)st >= (char *)g_ascii1 && (char *)st < (char *)g_ascii1 + sizeof g_ascii1) continue;
            r[nr].p = st; r[nr].n = sizeof(Str); nr++;
            r[nr].p = st->s; r[nr].n = (size_t)st->len + 1; nr++;
        }
    }
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].isarr && k->fv[i].rowk) {
        int ai = k->fv[i].aidx; Value *vs = (Value *)x->araw[ai]; int n = (int)x->an[ai];
        if (nr < cap) { r[nr].p = vs; r[nr].n = (size_t)n * sizeof(Value); nr++; }
        for (int q = 0; q < n && nr + 2 <= cap; q++) {
            if (k->fv[i].rowk == JAK_STR) {
                if (vs[q].t != T_STR) continue;
                Str *st = vs[q].u.s; r[nr].p = st; r[nr].n = sizeof(Str); nr++; r[nr].p = st->s; r[nr].n = (size_t)st->len + 1; nr++;
                continue;
            }
            if (vs[q].t != T_ARR) continue;
            Arr *a = vs[q].u.a; r[nr].p = a; r[nr].n = sizeof(Arr); nr++;
            if (!a->raw) continue;   /* строка уже развёрнута в обычный массив: ядро откатится на проверке вида */
            r[nr].p = a->raw; r[nr].n = (size_t)(a->kind == AK_BOOL ? 1 : 8) * (size_t)(a->n > 0 ? a->n : 1); nr++;
        }
    }
    return nr;
}
static int jit_a64_srcarr(JKern *k) { return k->narr && k->iterk; }   /* массив-источник цикла/конвейера (araw[0]) — не переменная, эмулятору описывается отдельно */
static void jit_a64_snap(JKern *k, JCtx *x, FILE *f) {
    for (int i = 0; i < k->nfv; i++) if (!k->fv[i].isarr) fwrite(x->cell[i], 8, 1, f);
    for (int i = 0; i < k->nfv; i++) if (k->fv[i].isarr && !k->fv[i].rowk) fwrite(x->araw[k->fv[i].aidx], (size_t)(k->fv[i].ak == AK_BOOL || k->fv[i].ak == JAK_STR ? 1 : 8), (size_t)(k->apush[k->fv[i].aidx] ? x->acap[k->fv[i].aidx] : x->an[k->fv[i].aidx]), f);
    for (int i = 0; i < k->narr; i++) if (k->apush[i]) fwrite(&x->an[i], 8, 1, f);
    if (jit_a64_srcarr(k)) fwrite(x->araw[0], (size_t)(k->iterk == AK_BOOL ? 1 : k->iterk == 9 ? 16 : 8), (size_t)x->an[0], f);
    AReg r[600]; int nr = a64_regions(k, x, r, 600);
    for (int i = 0; i < nr; i++) fwrite(r[i].p, 1, r[i].n, f);
}
static void jit_a64_mtab(FILE *f) {   /* адреса функций libm этого процесса: эмулятор по ним понимает blr */
    int64_t t[10]; t[0] = 0x4D415448; for (int i = 0; i < JIT_NMATH; i++) t[1 + i] = (int64_t)(uintptr_t)JIT_MATH[i];
    fwrite(t, 8, 10, f);
}
static int jit_a64_check(JKern *k, JCtx *x, const char *dir) {
    static int seq = 0; char path[512]; snprintf(path, sizeof path, "%s/k%04d.bin", dir, seq++);
    uint32_t *w = (uint32_t *)malloc(4 * 16384); int n = jit_a64_gen(k, w, 16384);
    FILE *f = fopen(path, "wb"); if (!f || n <= 0) { if (f) fclose(f); free(w); return jit_run_ir(k, x); }
    int32_t hdr[8] = { 0x41363431, n, k->nfv + jit_a64_srcarr(k), (int)offsetof(JCtx, cell), (int)offsetof(JCtx, araw), (int)offsetof(JCtx, an), (int)offsetof(JCtx, start), (int)offsetof(JCtx, deopt_i) };
    fwrite(hdr, 4, 8, f); fwrite(w, 4, (size_t)n, f);
    fwrite(&x->start, 8, 1, f); fwrite(&x->end, 8, 1, f); fwrite(&x->step, 8, 1, f);
    for (int i = 0; i < k->nfv; i++) {   /* описание переменных: isarr, ty, ak, aidx, n, адрес */
        int64_t d[8] = { k->fv[i].isarr, k->fv[i].ty, k->fv[i].ak, k->fv[i].aidx, k->fv[i].isarr ? x->an[k->fv[i].aidx] : 0,
                         (int64_t)(uintptr_t)(k->fv[i].isarr ? x->araw[k->fv[i].aidx] : (void *)x->cell[i]),
                         k->fv[i].isarr ? x->acap[k->fv[i].aidx] : 0, k->fv[i].isarr ? k->apush[k->fv[i].aidx] : 0 };
        fwrite(d, 8, 8, f);
    }
    if (jit_a64_srcarr(k)) { int64_t d[8] = { 1, 0, k->iterk, 0, x->an[0], (int64_t)(uintptr_t)x->araw[0], 0, 0 }; fwrite(d, 8, 8, f); }
    { AReg rg[600]; int64_t nr = a64_regions(k, x, rg, 600); fwrite(&nr, 8, 1, f); for (int i = 0; i < nr; i++) { int64_t d2[2] = { (int64_t)(uintptr_t)rg[i].p, (int64_t)rg[i].n }; fwrite(d2, 8, 2, f); } }
    jit_a64_snap(k, x, f);
    int r = jit_run_ir(k, x);
    int64_t res[3] = { r, r == 2 ? x->deopt_i : 0, x->why }; fwrite(res, 8, 3, f);
    jit_a64_snap(k, x, f);
    jit_a64_mtab(f);
    fclose(f); free(w); return r;
}

static int jit_a64_check_fn(JKern *k, JCtx *x, const int64_t *a, int64_t *res, const char *dir) {
    static int seq = 0; char path[512]; snprintf(path, sizeof path, "%s/f%04d.bin", dir, seq++);
    uint32_t *w = (uint32_t *)malloc(4 * 16384); int n = jit_a64_gen(k, w, 16384);
    FILE *f = fopen(path, "wb"); if (!f || n <= 0) { if (f) fclose(f); free(w); return jit_fn_ir(k, x, a, res); }
    int32_t hdr[8] = { 0x41363432, n, k->nfv, (int)offsetof(JCtx, cell), (int)offsetof(JCtx, savsp), (int)offsetof(JCtx, err), (int)offsetof(JCtx, stklim), k->np };
    fwrite(hdr, 4, 8, f); fwrite(w, 4, (size_t)n, f);
    int64_t av[5] = { a[0], k->np > 1 ? a[1] : 0, k->np > 2 ? a[2] : 0, k->np > 3 ? a[3] : 0, k->np > 4 ? a[4] : 0 }; fwrite(av, 8, 5, f);
    for (int i = 0; i < k->nfv; i++) { int64_t d[3] = { k->fv[i].ty, (int64_t)(uintptr_t)x->cell[i], 0 }; memcpy(&d[2], x->cell[i], k->fv[i].ty == JT_B ? 4 : 8); fwrite(d, 8, 3, f); }
    int r = jit_fn_ir(k, x, a, res);
    int64_t out[2] = { r, r ? 0 : *res }; fwrite(out, 8, 2, f);
    jit_a64_mtab(f);
    fclose(f); free(w); return r;
}
/* ===== d3_vm ===== */
#define malloc(n) gm_malloc(n)
#define calloc(a, b) gm_calloc(a, b)
#define realloc(p, n) gm_realloc(p, n)
#define free(p) gm_free(p)
/* ---------------------------------------------------------------- регистровая ВМ (ярус 1)
   Тело простой функции (без присваиваний, лямбд, блоков в ветках и т.п.) компилируется в байткод и выполняется без
   окружения: параметры лежат в регистрах. Что не подходит — остаётся в дереве (vmstate = 2) и работает как раньше. */
typedef struct { uint8_t op, a, b, c; int32_t imm, nd, kx; } VIns;
typedef struct VCode { VIns *ins; int n; Value *k; Node **nodes; int np, nregs; } VCode;

enum { VO_K, VO_MOV, VO_LOADO, VO_NONE, VO_RET, VO_JMP, VO_JF, VO_CALL, VO_DRAIN, VO_GEN, VO_LINE, VO_CHKC, VO_ASGO, VO_FLT,
       VO_ADD, VO_SUB, VO_MUL, VO_MOD, VO_EQ, VO_NE, VO_LT, VO_GT, VO_LE, VO_GE,
       VO_ADDI, VO_SUBI, VO_MULI, VO_MODI, VO_EQI, VO_NEI, VO_LTI, VO_GTI, VO_LEI, VO_GEI,
       VO_BEQ, VO_BNE, VO_BLT, VO_BGT, VO_BLE, VO_BGE, VO_BEQI, VO_BNEI, VO_BLTI, VO_BGTI, VO_BLEI, VO_BGEI };   /* B..: сравнение и сразу переход следующего за ним VO_JF */
#define VM_MAXREG 32

typedef struct { Clause *c; Env *cenv; Str *nm[VM_MAXREG]; unsigned char nr[VM_MAXREG], nmut[VM_MAXREG]; int nnm, pin, writes; VIns *ins; int n, cap; Value *k; int nk, kcap; Node **nodes; int nn, ncap; int np, next, maxreg, ok; uint32_t pathused, passigned; } VComp;

static int vc_emit(VComp *C, int op, int a, int b, int c, int imm, int nd) {
    if (C->n == C->cap) { C->cap = C->cap ? C->cap * 2 : 32; C->ins = (VIns *)realloc(C->ins, sizeof(VIns) * (size_t)C->cap); }
    VIns *x = &C->ins[C->n]; x->op = (uint8_t)op; x->a = (uint8_t)a; x->b = (uint8_t)b; x->c = (uint8_t)c; x->imm = imm; x->nd = nd; x->kx = -1;
    return C->n++;
}
static int vc_k(VComp *C, Value v) {
    if (C->nk == C->kcap) { C->kcap = C->kcap ? C->kcap * 2 : 8; C->k = (Value *)realloc(C->k, sizeof(Value) * (size_t)C->kcap); }
    C->k[C->nk] = v; return C->nk++;
}
static int vc_node(VComp *C, Node *n) {
    if (C->nn == C->ncap) { C->ncap = C->ncap ? C->ncap * 2 : 8; C->nodes = (Node **)realloc(C->nodes, sizeof(Node *) * (size_t)C->ncap); }
    C->nodes[C->nn] = n; return C->nn++;
}
static int vc_tmp(VComp *C) {
    int r = C->next++;
    if (C->next > C->maxreg) C->maxreg = C->next;
    if (C->next > VM_MAXREG) C->ok = 0;
    return C->ok ? r : 0;
}
static int vc_nameidx(VComp *C, Str *name) {
    for (int i = C->nnm - 1; i >= 0; i--) if (C->nm[i] == name) return i;
    return -1;
}
static int vc_param(VComp *C, Node *n) {   /* регистр переменной (параметр или локальная константа) или -1 */
    if (n->type != N_IDENT) return -1;
    int i = vc_nameidx(C, n->name);
    return i < 0 ? -1 : C->nr[i];
}
static void vc_name(VComp *C, Str *name, int reg, int mut) {
    if (C->nnm >= VM_MAXREG) { C->ok = 0; return; }
    C->nm[C->nnm] = name; C->nr[C->nnm] = (uint8_t)reg; C->nmut[C->nnm] = (uint8_t)mut; C->nnm++;
}
static void vc_expr(VComp *C, Node *n, int dst);
static int vc_op(VComp *C, Node *n) {   /* регистр, в котором окажется значение выражения */
    int p = vc_param(C, n);
    if (p >= 0) return p;
    int t = vc_tmp(C);
    vc_expr(C, n, t);
    return t;
}
static void vc_expr(VComp *C, Node *n, int dst) {
    if (!C->ok) return;
    switch (n->type) {
        case N_FLT: vc_emit(C, VO_FLT, dst, 0, 0, 0, vc_node(C, n)); return;
        case N_INT: case N_STR: case N_BOOL:
            vc_emit(C, VO_K, dst, 0, 0, vc_k(C, n->v), 0); return;
        case N_NONE: vc_emit(C, VO_NONE, dst, 0, 0, 0, 0); return;
        case N_IDENT: {
            int p = vc_param(C, n);
            if (p >= 0) { if (p != dst) vc_emit(C, VO_MOV, dst, p, 0, 0, 0); }
            else vc_emit(C, VO_LOADO, dst, 0, 0, 0, vc_node(C, n));
            return;
        }
        case N_BIN: {
            int op = n->op;
            if (n->fold || op > OP_GE) { C->ok = 0; return; }
            int save = C->next;
            int a = vc_op(C, n->a);
            int simple = op == OP_ADD || op == OP_SUB || op == OP_MUL || op == OP_MOD || op >= OP_EQ;
            if (simple && n->b->type == N_INT && n->b->v.t == T_INT && n->b->v.u.i >= -1000000000 && n->b->v.u.i <= 1000000000) {
                int base = op == OP_ADD ? VO_ADDI : op == OP_SUB ? VO_SUBI : op == OP_MUL ? VO_MULI : op == OP_MOD ? VO_MODI
                         : VO_EQI + (op - OP_EQ);
                vc_emit(C, base, dst, a, 0, (int32_t)n->b->v.u.i, vc_node(C, n));
            } else {
                int b = vc_op(C, n->b);
                int code = !simple ? VO_GEN : op == OP_ADD ? VO_ADD : op == OP_SUB ? VO_SUB : op == OP_MUL ? VO_MUL : op == OP_MOD ? VO_MOD
                         : VO_EQ + (op - OP_EQ);
                vc_emit(C, code, dst, a, b, 0, vc_node(C, n));
            }
            C->next = save;
            return;
        }
        case N_IS: {
            int jend[64], nj = 0;
            for (int i = 0; i < n->n && C->ok; i++) {
                Node *arm = n->list[i];
                if (arm->flag || !arm->b) { C->ok = 0; return; }
                int jf = -1;
                if (arm->a) {
                    int save = C->next;
                    int r = vc_op(C, arm->a);
                    jf = vc_emit(C, VO_JF, r, 0, 0, 0, vc_node(C, arm));
                    C->next = save;
                }
                vc_expr(C, arm->b, dst);
                if (nj >= 64) { C->ok = 0; return; }
                jend[nj++] = vc_emit(C, VO_JMP, 0, 0, 0, 0, 0);
                if (jf >= 0) C->ins[jf].imm = C->n;
            }
            vc_emit(C, VO_NONE, dst, 0, 0, 0, 0);   /* ни одна ветка не подошла */
            for (int i = 0; i < nj; i++) C->ins[jend[i]].imm = C->n;
            return;
        }
        case N_CALL: {
            Node *f = n->a;
            if (f->type != N_IDENT || vc_param(C, f) >= 0 || n->n > 6) { C->ok = 0; return; }
            uint64_t enc = 0;
            for (int i = 0; i < n->n; i++) {
                Node *x = n->list[i];
                if (x->type == N_SPREAD) { C->ok = 0; return; }
                Node *r = root_ident(x);
                if (!r) continue;
                int ni = vc_nameidx(C, r->name), kind;
                if (ni < 0) kind = 4;                                  /* внешняя: изменяемость узнаём при вызове */
                else if (C->nr[ni] < C->np) {                          /* параметр: признак «заморожен» берём из маски входа */
                    if (C->passigned & (1u << C->nr[ni])) { C->ok = 0; return; }
                    C->pathused |= 1u << C->nr[ni]; kind = 1;
                } else kind = C->nmut[ni] ? 3 : 2;
                enc |= (uint64_t)((kind << 5) | (ni < 0 ? 0 : C->nr[ni])) << (8 * i);
            }
            int save = C->next, base = C->next;
            for (int i = 0; i < n->n; i++) vc_tmp(C);
            for (int i = 0; i < n->n; i++) vc_expr(C, n->list[i], base + i);
            int ci = vc_emit(C, VO_CALL, dst, base, n->n, n->line, vc_node(C, n));
            if (enc) C->ins[ci].kx = vc_k(C, V_int((int64_t)enc));
            C->next = save;
            return;
        }
        default: C->ok = 0; return;
    }
}
static void vc_assign(VComp *C, Node *n, int want) {   /* want — регистр для значения присваивания или -1 */
    Node *t = n->a;
    if (t->type != N_IDENT) { C->ok = 0; return; }
    int op = n->op, ni = vc_nameidx(C, t->name), p = ni < 0 ? -1 : C->nr[ni];
    if (op == 0) {                                   /* x = e: новая локальная константа */
        if (p >= 0) { C->ok = 0; return; }
        int L = vc_tmp(C); C->pin = C->next;
        vc_expr(C, n->b, L);
        vc_emit(C, VO_CHKC, 0, 0, 0, n->line, vc_node(C, t));
        vc_name(C, t->name, L, 0);
        if (want >= 0 && want != L) vc_emit(C, VO_MOV, want, L, 0, 0, 0);
    } else if (op == 1 && p >= 0) {                  /* x := e для параметра */
        if (!C->nmut[ni]) { C->ok = 0; return; }
        if (C->pathused & (1u << p)) { C->ok = 0; return; }
        C->passigned |= 1u << p;
        vc_expr(C, n->b, p);
        if (want >= 0 && want != p) vc_emit(C, VO_MOV, want, p, 0, 0, 0);
    } else if (p >= 0) { C->ok = 0; return; }        /* составное присваивание параметру: проверки содержимого оставляем дереву */
    else {                                           /* внешняя переменная */
        if (op == 1 && !env_find_o(C->cenv, t->name, NULL, 0)) { C->ok = 0; return; }   /* x := e может создавать локальную: неясно заранее */
        int save = C->next;
        int v = vc_op(C, n->b);
        int d = want >= 0 ? want : vc_tmp(C);
        vc_emit(C, VO_ASGO, d, v, 0, 0, vc_node(C, n));
        C->writes = 1;
        C->next = save;
    }
}
static void vm_try_compile(VM *vm, Clause *c, Env *cenv) {
    (void)vm;
    if (c->vmstate) return;
    VComp C; memset(&C, 0, sizeof C);
    if (getenv("PRISM_NOVM")) { __atomic_store_n(&c->vmstate, 2, __ATOMIC_RELEASE); return; }
    C.c = c; C.cenv = cenv; C.np = c->np; C.next = c->np; C.maxreg = c->np; C.ok = c->simple == 1 && !c->async && c->np <= 6;
    if (C.ok) {
        for (int i = 0; i < c->np; i++) vc_name(&C, c->params[i]->name, i, 1);
        int r = vc_tmp(&C); C.pin = C.next;   /* регистр результата */
        if (!c->isBlock) { vc_expr(&C, c->expr, r); vc_emit(&C, VO_RET, r, 0, 0, 0, 0); }
        else {
            int done = 0;
            vc_emit(&C, VO_NONE, r, 0, 0, 0, 0);
            for (int i = 0; i < c->nbody && C.ok && !done; i++) {
                Node *s = c->body[i];
                int last = i == c->nbody - 1;
                C.next = C.pin;
                vc_emit(&C, VO_LINE, 0, 0, 0, s->line, 0);
                if (s->type == N_RETURN) {
                    if (s->a) { int x = vc_op(&C, s->a); vc_emit(&C, VO_RET, x, 0, 0, 0, 0); }
                    else { int t = vc_tmp(&C); vc_emit(&C, VO_NONE, t, 0, 0, 0, 0); vc_emit(&C, VO_RET, t, 0, 0, 0, 0); }
                    done = 1;
                } else if (s->type == N_ASSIGN) {
                    vc_assign(&C, s, last ? r : -1);
                } else {
                    int d = last ? r : vc_tmp(&C);
                    vc_expr(&C, s, d);
                    vc_emit(&C, VO_DRAIN, d, 0, 0, 0, 0);
                }
            }
            if (!done && C.ok) vc_emit(&C, VO_RET, r, 0, 0, 0, 0);
        }
    }
    if (getenv("PRISM_VMDEBUG")) fprintf(stderr, "[vm] clause line %d: %s (%d ins)\n", c->isBlock && c->nbody ? c->body[0]->line : c->expr ? c->expr->line : 0, C.ok && C.maxreg <= VM_MAXREG ? "compiled" : "tree", C.n);
    if (!C.ok || C.maxreg > VM_MAXREG) {
        free(C.ins); free(C.k); free(C.nodes);
        __atomic_store_n(&c->vmstate, 2, __ATOMIC_RELEASE);
        return;
    }
    for (int i = 0; i + 1 < C.n; i++) {   /* склейка «сравнить + перейти»: VO_JF остаётся на месте, так что прыжки на него по-прежнему верны */
        VIns *x = &C.ins[i];
        if (C.ins[i + 1].op != VO_JF || C.ins[i + 1].a != x->a) continue;
        if (x->op >= VO_EQ && x->op <= VO_GE) x->op = (uint8_t)(VO_BEQ + (x->op - VO_EQ));
        else if (x->op >= VO_EQI && x->op <= VO_GEI) x->op = (uint8_t)(VO_BEQI + (x->op - VO_EQI));
    }
    VCode *vc = (VCode *)malloc(sizeof(VCode));
    vc->ins = C.ins; vc->n = C.n; vc->k = C.k; vc->nodes = C.nodes; vc->np = c->np; vc->nregs = C.maxreg;
    c->code = vc; c->vmw = C.writes;
    __atomic_store_n(&c->vmstate, 1, __ATOMIC_RELEASE);
}

static Value vm_exec(VM *vm, VCode *code, Env *cenv, Value *args, int nargs, unsigned fz) {
    Value R[VM_MAXREG];
    int np = code->np;
    for (int i = 0; i < np; i++) R[i] = i < nargs ? args[i] : V_none();
    VIns *ip = code->ins;
    static const void *tab[] = { &&L_K, &&L_MOV, &&L_LOADO, &&L_NONE, &&L_RET, &&L_JMP, &&L_JF, &&L_CALL, &&L_DRAIN, &&L_GEN, &&L_LINE, &&L_CHKC, &&L_ASGO, &&L_FLT,
        &&L_ADD, &&L_SUB, &&L_MUL, &&L_MOD, &&L_EQ, &&L_NE, &&L_LT, &&L_GT, &&L_LE, &&L_GE,
        &&L_ADDI, &&L_SUBI, &&L_MULI, &&L_MODI, &&L_EQI, &&L_NEI, &&L_LTI, &&L_GTI, &&L_LEI, &&L_GEI,
        &&L_BEQ, &&L_BNE, &&L_BLT, &&L_BGT, &&L_BLE, &&L_BGE, &&L_BEQI, &&L_BNEI, &&L_BLTI, &&L_BGTI, &&L_BLEI, &&L_BGEI };
#define NEXT do { ip++; goto *tab[ip->op]; } while (0)
    goto *tab[ip->op];
L_K: R[ip->a] = code->k[ip->imm]; NEXT;
L_MOV: R[ip->a] = R[ip->b]; NEXT;
L_NONE: R[ip->a] = V_none(); NEXT;
L_LOADO: {
        Node *nd = code->nodes[ip->nd];
        Var *b = env_find_c(cenv, nd);
        R[ip->a] = b ? b->v : ev_slow(vm, nd, cenv);
        NEXT;
    }
L_LINE: vm->curline = ip->imm; vm->curcol = -1; NEXT;
L_FLT: R[ip->a] = ev_flt(vm, code->nodes[ip->nd], cenv); NEXT;
L_CHKC: {
        Node *nd = code->nodes[ip->nd];
        Var *o = env_find_c(cenv, nd);
        if (o && o->mut) rt(vm, ip->imm, "\"%s\" is a mutable variable of an outer scope", nd->name->s);
        NEXT;
    }
L_ASGO: {
        Node *nd = code->nodes[ip->nd];
        if (nd->op == 1 && !env_find_c(cenv, nd->a)) rt(vm, nd->line, "undefined variable \"%s\"", nd->a->name->s);
        R[ip->a] = ev_assign_v(vm, nd, cenv, R[ip->b]);
        NEXT;
    }
L_RET: return R[ip->a];
L_JMP: ip = code->ins + ip->imm; goto *tab[ip->op];
L_JF: {
        Value v = R[ip->a];
        if (v.t != T_BOOL) rt(vm, code->nodes[ip->nd]->line, "is condition must be bool, got %s", type_of(v));
        if (!v.u.b) { ip = code->ins + ip->imm; goto *tab[ip->op]; }
        NEXT;
    }
L_DRAIN: {
        Value v = R[ip->a];
        if (v.t == T_STREAM) { Iter *it = iter_new(vm, v, vm->curline); Value x; while (iter_next(vm, it, &x)) {} R[ip->a] = V_none(); }
        NEXT;
    }
L_GEN: { Node *nd = code->nodes[ip->nd]; R[ip->a] = binop(vm, nd->op, R[ip->b], R[ip->c], nd->line); NEXT; }
#define RR(LBL, FAST) LBL: { Value a = R[ip->b], b = R[ip->c]; \
        if (a.t == T_INT && b.t == T_INT) { int64_t x = a.u.i, y = b.u.i, r; (void)r; FAST } \
        R[ip->a] = ev_bin_rest(vm, code->nodes[ip->nd], a, b); NEXT; }
#define RI(LBL, FAST) LBL: { Value a = R[ip->b]; \
        if (a.t == T_INT) { int64_t x = a.u.i, y = ip->imm, r; (void)r; FAST } \
        R[ip->a] = ev_bin_rest(vm, code->nodes[ip->nd], a, V_int(ip->imm)); NEXT; }
#define F_ADD if (!__builtin_add_overflow(x, y, &r)) { R[ip->a] = V_int(r); NEXT; }
#define F_SUB if (!__builtin_sub_overflow(x, y, &r)) { R[ip->a] = V_int(r); NEXT; }
#define F_MUL if (!__builtin_mul_overflow(x, y, &r)) { R[ip->a] = V_int(r); NEXT; }
#define F_MOD if (y > 0) { r = x % y; if (r < 0) r += y; R[ip->a] = V_int(r); NEXT; }
#define F_CMP(OPR) { R[ip->a] = V_bool(x OPR y); NEXT; }
    RR(L_ADD, F_ADD) RR(L_SUB, F_SUB) RR(L_MUL, F_MUL) RR(L_MOD, F_MOD)
    RR(L_EQ, F_CMP(==)) RR(L_NE, F_CMP(!=)) RR(L_LT, F_CMP(<)) RR(L_GT, F_CMP(>)) RR(L_LE, F_CMP(<=)) RR(L_GE, F_CMP(>=))
    RI(L_ADDI, F_ADD) RI(L_SUBI, F_SUB) RI(L_MULI, F_MUL) RI(L_MODI, F_MOD)
    RI(L_EQI, F_CMP(==)) RI(L_NEI, F_CMP(!=)) RI(L_LTI, F_CMP(<)) RI(L_GTI, F_CMP(>)) RI(L_LEI, F_CMP(<=)) RI(L_GEI, F_CMP(>=))
#define F_BR(OPR) { int t = x OPR y; R[ip->a] = V_bool(t); ip = t ? ip + 2 : code->ins + ip[1].imm; goto *tab[ip->op]; }
    RR(L_BEQ, F_BR(==)) RR(L_BNE, F_BR(!=)) RR(L_BLT, F_BR(<)) RR(L_BGT, F_BR(>)) RR(L_BLE, F_BR(<=)) RR(L_BGE, F_BR(>=))
    RI(L_BEQI, F_BR(==)) RI(L_BNEI, F_BR(!=)) RI(L_BLTI, F_BR(<)) RI(L_BGTI, F_BR(>)) RI(L_BLEI, F_BR(<=)) RI(L_BGEI, F_BR(>=))
#undef F_BR
L_CALL: {
        Node *callee = code->nodes[ip->nd]->a;
        Var *b = env_find_c(cenv, callee);
        Value f = b ? b->v : ev_slow(vm, callee, cenv);
        int na = ip->c, line = ip->imm;
        Value r; int mbuf[6], *muts = NULL;
        vm->curline = line; vm->curcol = code->nodes[ip->nd]->col;
        if (ip->kx >= 0) {
            uint64_t enc = (uint64_t)code->k[ip->kx].u.i; Node *cn = code->nodes[ip->nd];
            for (int i = 0; i < na; i++) {
                unsigned e = (unsigned)((enc >> (8 * i)) & 255);
                if (!e || !is_container(R[ip->b + i])) continue;
                int m;
                switch (e >> 5) { case 1: m = !((fz >> (e & 31)) & 1); break; case 2: m = 0; break; case 3: m = 1; break; default: m = is_mut_path(vm, cn->list[i], cenv); }
                if (!m) { if (!muts) { for (int j = 0; j < na; j++) mbuf[j] = 1; muts = mbuf; } mbuf[i] = 0; }
            }
        }
        if (muts) { r = call_fn(vm, f, &R[ip->b], na, 0, line, muts); goto have_result; }
        if (f.t == T_FN) {
            Fn *fn = f.u.fn; Clause *cl = &fn->cl[0];
            if ((!fn->multi || (fn->onlysyn && na == cl->np)) && !fn->target && !cl->async) {
                if (!cl->simple) clause_classify(cl);
                if (cl->simple == 1) {
                    if (cl->mstate != 2 && vm->wid == 0 && na == cl->np && memo_ok(vm, cl, fn)) { r = memo_call(vm, cl, fn, &R[ip->b], na); goto have_result; }
                    if (cl->fstate != 2 && vm->jit != 0) { Value jr; if (jit_try_fn(vm, cl, fn, &R[ip->b], na, &jr)) { r = jr; goto have_result; } }
                    if (!cl->vmstate && vm->wid == 0) vm_try_compile(vm, cl, fn->env);
                    if (cl->vmstate == 1 && VM_OK(cl, 0)) {
                        vm->inl = 0;
                        if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
                        r = vm_exec(vm, cl->code, fn->env, &R[ip->b], na, 0);
                        vm->depth--;
                        goto have_result;
                    }
                }
            }
        } else if (f.t != T_NAT && f.t != T_TYPE) err_not_callable(vm, callee, line, f);
        r = call_fn(vm, f, &R[ip->b], na, 0, line, NULL);
    have_result:
        if (r.t == T_STREAM && stream_arrchain(r)) r = stream_materialize(vm, r);
        R[ip->a] = r;
        NEXT;
    }
#undef NEXT
}
#undef malloc
#undef calloc
#undef realloc
#undef free
/* ===== d2_sched ===== */

/* ---------------------------------------------------------------- задачи: time.wait, await */
/*
 * Каждая асинхронная функция выполняется как сопрограмма на собственном потоке ОС, но одновременно работает
 * ровно один поток (управление передаётся через мьютекс и условные переменные), поэтому ВМ не нуждается в блокировках.
 * Порядок планирования повторяет песочницу: готовые задачи по возрастанию времени пробуждения.
 */
#ifdef PRISM_THREADS
typedef struct Co { pthread_cond_t cv; int go; } Co;
static pthread_mutex_t SCHED_MX = PTHREAD_MUTEX_INITIALIZER;
#endif

struct Task {
#ifdef PRISM_THREADS
    Co co; Co *resumer; pthread_t th;
#endif
    VM *vm;
    int started, done, running, awaited, kill, hasWake, hasErr, errline, line;
    char errmsg[480];
    double wake;
    Task *waitFor;
    Value value;
    Clause *c; Env *env;
    jmp_buf jb;
};

static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}
static void sleep_ms(double d) {
    if (d <= 0) return;
    struct timespec ts; ts.tv_sec = (time_t)(d / 1000.0); ts.tv_nsec = (long)((d - (double)ts.tv_sec * 1000.0) * 1e6);
    while (nanosleep(&ts, &ts) != 0) {}
}

static int reg_nat(VM *vm, const char *name, NatFn fn);
static Value V_task(Task *t) { Value v = V_none(); v.t = T_TASK; v.u.task = t; return v; }

static void list_push(VM *vm, Task ***arr, int *n, int *cap, Task *t) {
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 16;
        Task **na = (Task **)amalloc(vm, sizeof(Task *) * (size_t)nc);
        if (*n) memcpy(na, *arr, sizeof(Task *) * (size_t)*n);
        *arr = na; *cap = nc;
    }
    (*arr)[(*n)++] = t;
}

#ifdef PRISM_THREADS
static void co_init(Co *c) { pthread_cond_init(&c->cv, NULL); c->go = 0; }

static void *task_main(void *arg) {
    Task *t = (Task *)arg; VM *vm = t->vm;
    pthread_mutex_lock(&SCHED_MX); pthread_mutex_unlock(&SCHED_MX);
    vm->jbp = &t->jb; vm->depth = 0; vm->maxdepth = 200;
    int rc = setjmp(t->jb);
    if (rc == 0) {
        t->value = run_clause(vm, t->c, t->env);
    } else if (rc == 1) {
        t->hasErr = 1; t->errline = vm->errline;
        snprintf(t->errmsg, sizeof t->errmsg, "%s", vm->err);
    }
    pthread_mutex_lock(&SCHED_MX);
    t->done = 1;
    t->resumer->go = 1; pthread_cond_signal(&t->resumer->cv);
    pthread_mutex_unlock(&SCHED_MX);
    return NULL;
}

/* запустить/продолжить задачу и ждать, пока она не приостановится или не закончится */
static void task_resume(VM *vm, Task *t) {
    Co me; co_init(&me);
    Task *prev = vm->curtask; jmp_buf *sj = vm->jbp; int sd = vm->depth, sm = vm->maxdepth, sl = vm->curline, sf = vm->fn_iter;
    t->hasWake = 0; t->waitFor = NULL; t->running = 1; t->resumer = &me;
    vm->curtask = t;
    pthread_mutex_lock(&SCHED_MX);
    if (!t->started) {
        t->started = 1; co_init(&t->co);
        pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, (size_t)8 << 20);
        if (pthread_create(&t->th, &at, task_main, t) != 0) { pthread_mutex_unlock(&SCHED_MX); t->running = 0; vm->curtask = prev; fail(vm, vm->curline, "RuntimeError: cannot create task thread"); }
        pthread_detach(t->th); pthread_attr_destroy(&at);
    } else { t->co.go = 1; pthread_cond_signal(&t->co.cv); }
    while (!me.go) pthread_cond_wait(&me.cv, &SCHED_MX);
    pthread_mutex_unlock(&SCHED_MX);
    pthread_cond_destroy(&me.cv);
    vm->curtask = prev; vm->jbp = sj; vm->depth = sd; vm->maxdepth = sm; vm->curline = sl; vm->fn_iter = sf;
    t->running = 0;
    if (vm->shutdown && vm->curtask) longjmp(vm->curtask->jb, 2);
}
/* вызывается в потоке задачи: отдать управление тому, кто её запустил */
static void task_yield(VM *vm, Task *t) {
    esc_all(vm);   /* пока задача спит, другие выделяют память: начатые итерации циклов не откатываются */
    int sd = vm->depth, sm = vm->maxdepth, sl = vm->curline, sfi = vm->fn_iter, sit = vm->iter;
    pthread_mutex_lock(&SCHED_MX);
    t->co.go = 0;
    t->resumer->go = 1; pthread_cond_signal(&t->resumer->cv);
    while (!t->co.go) pthread_cond_wait(&t->co.cv, &SCHED_MX);
    pthread_mutex_unlock(&SCHED_MX);
    vm->jbp = &t->jb; vm->depth = sd; vm->maxdepth = sm; vm->curline = sl; vm->fn_iter = (vm->iter == sit) ? sfi : 0;   /* контекст отметок тот же — порог прежний; иначе консервативно 0 */
    if (t->kill) longjmp(t->jb, 2);
}
#else
static void task_resume(VM *vm, Task *t) {
    Task *prev = vm->curtask; vm->curtask = t; t->running = 1;
    t->value = run_clause(vm, t->c, t->env);
    t->done = 1; t->running = 0; vm->curtask = prev;
}
static void task_yield(VM *vm, Task *t) { (void)vm; (void)t; }
#endif

/* цикл с await в теле можно откатывать по итерациям, только если во время итерации никто другой не может выполняться.
   Не в счёт задачи, которые ждут текущую (прямо или по цепочке), и те, что запустили её и ещё не получили управление обратно
   (running): они продолжатся не раньше, чем текущая уснёт, а task_yield и spawn_task помечают все отметки как «утекшие» */
static int only_task(VM *vm) {
    for (int i = 0; i < vm->ntasks; i++) {
        Task *t = vm->tasks[i];
        if (t->done || t == vm->curtask || (vm->curtask && t->running)) continue;
        Task *w = t->waitFor;
        for (int k = 0; w && w != vm->curtask && k < vm->ntasks; k++) w = w->waitFor;
        if (!vm->curtask || w != vm->curtask) return 0;
    }
    return 1;
}
static Task *task_new(VM *vm, Clause *c, Env *env, int line) {
    Task *t = (Task *)amalloc(vm, sizeof(Task));
    memset(t, 0, sizeof *t);
    t->vm = vm; t->c = c; t->env = env; t->line = line; t->value = V_none();
    return t;
}
static Value spawn_task(VM *vm, Clause *c, Env *env, int line) {
    esc_all(vm);
    if (vm->wid) rt(vm, line, "await and time.wait cannot be used inside ::par");
    Task *t = task_new(vm, c, env, line);
    list_push(vm, &vm->tasks, &vm->ntasks, &vm->captasks, t);
    list_push(vm, &vm->alltasks, &vm->nall, &vm->capall, t);
    if (vm->nall == 1 && vm->prog_hw && !vm->mainTask && vm->curtask == NULL && !vm->inl) vm->mainTask = t;
    env_capture(env);
    task_resume(vm, t);
    return V_task(t);
}

static int task_ready(Task *t) {
    if (t->done || t->running) return 0;
    if (t->waitFor) return t->waitFor->done;
    return !t->hasWake || now_ms() >= t->wake;
}
enum { PR_FALSE, PR_TASK_DONE, PR_MAIN_ERR };
static int pred_ok(VM *vm, int mode, Task *pt) {
    if (mode == PR_TASK_DONE) return pt->done;
    if (mode == PR_MAIN_ERR) return vm->mainTask && vm->mainTask->done && vm->mainTask->hasErr;
    return 0;
}
/* крутим задачи, пока условие не выполнится или не кончатся задачи; deadline < 0 — без срока */
static void sched_loop(VM *vm, int mode, Task *pt, double deadline) {
    for (;;) {
        if (pred_ok(vm, mode, pt)) return;
        if (deadline >= 0 && now_ms() >= deadline) return;
        int nlive = 0;
        for (int i = 0; i < vm->ntasks; i++) if (!vm->tasks[i]->done) nlive++;
        if (!nlive) { vm->ntasks = 0; if (deadline >= 0) sleep_ms(deadline - now_ms()); return; }
        Task **rd = (Task **)amalloc(vm, sizeof(Task *) * (size_t)(nlive + 1)); int nr = 0;
        for (int i = 0; i < vm->ntasks; i++) if (task_ready(vm->tasks[i])) rd[nr++] = vm->tasks[i];
        if (nr) {
            for (int i = 1; i < nr; i++) { /* устойчивая сортировка по времени пробуждения */
                Task *x = rd[i]; double wx = x->hasWake ? x->wake : 0; int j = i - 1;
                while (j >= 0 && (rd[j]->hasWake ? rd[j]->wake : 0) > wx) { rd[j + 1] = rd[j]; j--; }
                rd[j + 1] = x;
            }
            for (int i = 0; i < nr; i++) if (task_ready(rd[i])) { task_resume(vm, rd[i]); if (pred_ok(vm, mode, pt)) return; }
            continue;
        }
        double w = 1e300;
        for (int i = 0; i < vm->ntasks; i++) { Task *t = vm->tasks[i]; if (!t->done && t->hasWake && t->wake < w) w = t->wake; }
        if (deadline >= 0 && deadline < w) w = deadline;
        if (w >= 1e300) rt(vm, 0, "deadlock: all tasks are waiting for each other");
        sleep_ms(w - now_ms());
    }
}

/* один проход: запускает готовые задачи; возвращает число живых, *next — ближайшее время пробуждения (мс) или -1 */
static int sched_step(VM *vm, double *next) {
    Task *rd[256]; int nr = 0, live = 0; *next = -1;
    for (int i = 0; i < vm->ntasks; i++) { Task *t = vm->tasks[i]; if (t->done) continue; live++; if (task_ready(t) && nr < 256) rd[nr++] = t; }
    for (int i = 0; i < nr; i++) if (task_ready(rd[i])) task_resume(vm, rd[i]);
    live = 0;
    for (int i = 0; i < vm->ntasks; i++) { Task *t = vm->tasks[i]; if (t->done) continue; live++; if (t->hasWake && !t->waitFor && (*next < 0 || t->wake < *next)) *next = t->wake; }
    return live;
}
static void task_rethrow(VM *vm, Task *t) { fail(vm, t->errline, "%s", t->errmsg); }

static void wait_ms(VM *vm, double ms) {
    Task *t = vm->curtask;
    if (t) { t->wake = now_ms() + ms; t->hasWake = 1; t->waitFor = NULL; task_yield(vm, t); }
    else sched_loop(vm, PR_FALSE, NULL, now_ms() + ms);
}
static Value await_value(VM *vm, Value v, int line) {
    if (vm->wid) rt(vm, line, "await and time.wait cannot be used inside ::par");
    if (v.t == T_ARR) {
        int any = 0; for (int i = 0; i < v.u.a->n; i++) if (arr_at(v.u.a, i).t == T_TASK) any = 1;
        if (!any) return v;
        Arr *r = arr_new(vm, v.u.a->n);
        for (int i = 0; i < v.u.a->n; i++) arr_push(vm, r, await_value(vm, arr_at(v.u.a, i), line));
        return V_arr(r);
    }
    if (v.t != T_TASK) return v;
    Task *t = v.u.task; t->awaited = 1;
    if (vm->curtask) { while (!t->done) { vm->curtask->waitFor = t; vm->curtask->hasWake = 0; task_yield(vm, vm->curtask); } }
    else { sched_loop(vm, PR_TASK_DONE, t, -1); if (!t->done) rt(vm, line, "await: task can never complete"); }
    if (t->hasErr) task_rethrow(vm, t);
    return t->value;
}

/* после выполнения программы: довести задачи до конца (как drain в песочнице) */
static void sched_drain(VM *vm) {
    sched_loop(vm, PR_MAIN_ERR, NULL, -1);
    if (vm->mainTask && vm->mainTask->hasErr) task_rethrow(vm, vm->mainTask);
    for (int i = 0; i < vm->nall; i++) { Task *t = vm->alltasks[i]; if (t->hasErr && !t->awaited) task_rethrow(vm, t); }
}
/* завершить зависшие потоки (после успеха или ошибки) */
static void sched_shutdown(VM *vm) {
    vm->shutdown = 1;
    vm->curtask = NULL; vm->jbp = &vm->jb;
#ifdef PRISM_THREADS
    for (int i = 0; i < vm->nall; i++) {
        Task *t = vm->alltasks[i];
        if (t->started && !t->done && !t->running) { t->kill = 1; task_resume(vm, t); }
    }
#endif
    vm->shutdown = 0; vm->ntasks = 0; vm->nall = 0; vm->mainTask = NULL;
}

/* ---------------------------------------------------------------- модуль time */
static Value stamp_obj(VM *vm, int utc) {
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    time_t sec = ts.tv_sec; struct tm g;
    if (utc) gmtime_r(&sec, &g); else localtime_r(&sec, &g);
    Obj *o = obj_new(vm); char buf[40];
    obj_set(vm, o, S(vm, "year"), V_int(g.tm_year + 1900)); obj_set(vm, o, S(vm, "month"), V_int(g.tm_mon + 1));
    obj_set(vm, o, S(vm, "day"), V_int(g.tm_mday)); obj_set(vm, o, S(vm, "hour"), V_int(g.tm_hour));
    obj_set(vm, o, S(vm, "minute"), V_int(g.tm_min)); obj_set(vm, o, S(vm, "second"), V_int(g.tm_sec));
    obj_set(vm, o, S(vm, "ms"), V_int(ts.tv_nsec / 1000000));
    obj_set(vm, o, S(vm, "unix"), V_int((int64_t)sec * 1000 + ts.tv_nsec / 1000000));
    snprintf(buf, sizeof buf, "%04d-%02d-%02d %02d:%02d:%02d", g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec);
    obj_set(vm, o, S(vm, "text"), V_str(cstr(vm, buf)));
    return V_obj(o);
}
static Value nat_time_wait(VM *vm, Value *a, int n) {
    if (vm->wid) rt(vm, vm->curline, "await and time.wait cannot be used inside ::par");
    if (n != 1) rt(vm, vm->curline, "time.wait(ms) takes one number");
    if (!is_num(a[0]) || as_f(a[0]) < 0) { SB sb; sb_init(vm, &sb); repr_to(&sb, a[0], 0); rt(vm, vm->curline, "time.wait(ms): expected number >= 0, got %s", sb.b ? sb.b : ""); }
    wait_ms(vm, as_f(a[0])); return V_none();
}
static Value nat_time_program(VM *vm, Value *a, int n) { (void)a; (void)n; return V_flt(now_ms() - vm->t0); }
static Value nat_time_time(VM *vm, Value *a, int n) { (void)a; (void)n; return stamp_obj(vm, 0); }
static Value nat_time_world(VM *vm, Value *a, int n) { (void)a; (void)n; return stamp_obj(vm, 1); }
static Value nat_time_test(VM *vm, Value *a, int n) {
    if (n < 1 || !(a[0].t == T_FN || a[0].t == T_NAT)) rt(vm, 0, "time.test(fn, n): first argument must be a function, got %s", type_of(n ? a[0] : V_none()));
    int64_t k = 1;
    if (n > 1) { if (a[1].t != T_INT || a[1].u.i < 1) rt(vm, 0, "time.test: n must be int >= 1"); k = a[1].u.i; }
    double t0 = now_ms();
    for (int64_t i = 0; i < k; i++) {
        Value r = call_fn(vm, a[0], NULL, 0, 0, 0, NULL);
        if (r.t == T_TASK) await_value(vm, r, 0);
        else if (r.t == T_STREAM) { Iter *it = iter_new(vm, r, 0); Value x; while (iter_next(vm, it, &x)) {} }
    }
    return V_flt((now_ms() - t0) / (double)k);
}

/* ---- даты UTC: время в секундах Unix (int); чистая арифметика, без часовых поясов ---- */
static int64_t tm_days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2; int64_t era = (y >= 0 ? y : y - 399) / 400; int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static void tm_civil_from_days(int64_t z, int64_t *y, int *m, int *d) {
    z += 719468; int64_t era = (z >= 0 ? z : z - 146096) / 146097; int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; int64_t yy = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100); int64_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1); *m = (int)(mp < 10 ? mp + 3 : mp - 9); *y = yy + (*m <= 2);
}
static int tm_leap(int64_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int tm_mdays(int64_t y, int m) { static const int dm[] = {31,28,31,30,31,30,31,31,30,31,30,31}; return m == 2 && tm_leap(y) ? 29 : dm[m - 1]; }
typedef struct { int64_t y; int mo, d, h, mi, s, wd, yd; } TmF;
static void tm_split(int64_t ts, TmF *f) {
    int64_t days = ts >= 0 ? ts / 86400 : -((-ts + 86399) / 86400); int64_t rem = ts - days * 86400;
    tm_civil_from_days(days, &f->y, &f->mo, &f->d);
    f->h = (int)(rem / 3600); f->mi = (int)(rem % 3600 / 60); f->s = (int)(rem % 60);
    f->wd = (int)(((days % 7) + 7 + 3) % 7) + 1; f->yd = (int)(days - tm_days_from_civil(f->y, 1, 1)) + 1;
}
static const char *const TM_WD[] = {"Monday","Tuesday","Wednesday","Thursday","Friday","Saturday","Sunday"};
static const char *const TM_MN[] = {"January","February","March","April","May","June","July","August","September","October","November","December"};
static int tm_valid(int64_t y, int mo, int d, int h, int mi, int s) {
    return y >= 0 && y <= 9999 && mo >= 1 && mo <= 12 && d >= 1 && d <= tm_mdays(y, mo) && h >= 0 && h < 24 && mi >= 0 && mi < 60 && s >= 0 && s < 60;
}
static Value time_date_obj(VM *vm, int64_t ts) {
    TmF f; tm_split(ts, &f); Obj *o = obj_new(vm); char buf[40];
    obj_set(vm, o, S(vm, "year"), V_int(f.y)); obj_set(vm, o, S(vm, "month"), V_int(f.mo)); obj_set(vm, o, S(vm, "day"), V_int(f.d));
    obj_set(vm, o, S(vm, "hour"), V_int(f.h)); obj_set(vm, o, S(vm, "minute"), V_int(f.mi)); obj_set(vm, o, S(vm, "second"), V_int(f.s));
    obj_set(vm, o, S(vm, "weekday"), V_int(f.wd)); obj_set(vm, o, S(vm, "yday"), V_int(f.yd)); obj_set(vm, o, S(vm, "unix"), V_int(ts));
    snprintf(buf, sizeof buf, "%04lld-%02d-%02d %02d:%02d:%02d", (long long)f.y, f.mo, f.d, f.h, f.mi, f.s);
    obj_set(vm, o, S(vm, "text"), V_str(cstr(vm, buf)));
    return V_obj(o);
}
static int64_t time_arg_ts(VM *vm, Value *a, int n, int i, const char *fn) {
    if (n <= i || a[i].t != T_INT) rt(vm, vm->curline, "%s: expected an int (seconds since 1970, UTC), got %s", fn, n > i ? type_of(a[i]) : "nothing");
    return a[i].u.i;
}
static Value nat_time_date(VM *vm, Value *a, int n) {
    if (n != 1) rt(vm, vm->curline, "time.date(ts) takes one argument");
    int64_t ts = time_arg_ts(vm, a, n, 0, "time.date");
    if (ts < 0 || ts > 253402300799LL) return V_err(vm, "time.date: the timestamp is outside years 0000..9999");
    return time_date_obj(vm, ts);
}
static Value nat_time_make(VM *vm, Value *a, int n) {
    if (n < 3 || n > 6) rt(vm, vm->curline, "time.make(year, month, day[, hour, minute, second]) takes 3 to 6 ints");
    int64_t v[6] = {0, 1, 1, 0, 0, 0};
    for (int i = 0; i < n; i++) { if (a[i].t != T_INT) rt(vm, vm->curline, "time.make: argument %d must be an int, got %s", i + 1, type_of(a[i])); v[i] = a[i].u.i; }
    if (v[0] < 0 || v[0] > 9999 || v[1] < 1 || v[1] > 12 || v[3] < 0 || v[3] > 23 || v[4] < 0 || v[4] > 59 || v[5] < 0 || v[5] > 59 || v[2] < 1 || v[2] > tm_mdays(v[0], (int)v[1]))
        return V_err(vm, "time.make: not a valid date");
    return V_int(tm_days_from_civil(v[0], (int)v[1], (int)v[2]) * 86400 + v[3] * 3600 + v[4] * 60 + v[5]);
}
static Value nat_time_format(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2) rt(vm, vm->curline, "time.format(ts[, format]) takes one or two arguments");
    int64_t ts = time_arg_ts(vm, a, n, 0, "time.format"); const char *fm = "%Y-%m-%dT%H:%M:%SZ";
    if (n == 2) { if (a[1].t != T_STR) rt(vm, vm->curline, "time.format: the format must be a string, got %s", type_of(a[1])); fm = a[1].u.s->s; }
    if (ts < 0 || ts > 253402300799LL) return V_err(vm, "time.format: the timestamp is outside years 0000..9999");
    TmF f; tm_split(ts, &f); SB sb; sb_init(vm, &sb); char t[48];
    for (const char *p = fm; *p; p++) {
        if (*p != '%') { sb_c(&sb, *p); continue; }
        p++;
        switch (*p) {
            case 'Y': snprintf(t, sizeof t, "%04lld", (long long)f.y); break;
            case 'y': snprintf(t, sizeof t, "%02d", (int)(f.y % 100)); break;
            case 'm': snprintf(t, sizeof t, "%02d", f.mo); break;
            case 'd': snprintf(t, sizeof t, "%02d", f.d); break;
            case 'e': snprintf(t, sizeof t, "%d", f.d); break;
            case 'H': snprintf(t, sizeof t, "%02d", f.h); break;
            case 'M': snprintf(t, sizeof t, "%02d", f.mi); break;
            case 'S': snprintf(t, sizeof t, "%02d", f.s); break;
            case 'j': snprintf(t, sizeof t, "%03d", f.yd); break;
            case 'u': snprintf(t, sizeof t, "%d", f.wd); break;
            case 'A': snprintf(t, sizeof t, "%s", TM_WD[f.wd - 1]); break;
            case 'a': snprintf(t, sizeof t, "%.3s", TM_WD[f.wd - 1]); break;
            case 'B': snprintf(t, sizeof t, "%s", TM_MN[f.mo - 1]); break;
            case 'b': snprintf(t, sizeof t, "%.3s", TM_MN[f.mo - 1]); break;
            case 's': snprintf(t, sizeof t, "%lld", (long long)ts); break;
            case '%': snprintf(t, sizeof t, "%%"); break;
            default: { char m[80]; snprintf(m, sizeof m, "time.format: unknown directive %%%c", *p ? *p : ' '); return V_err(vm, m); }
        }
        sb_cs(&sb, t); if (!*p) break;
    }
    return V_str(sb_str(&sb));
}
static int tm_num(const char **p, int maxd, int *out) {
    int c = 0, v = 0; while (c < maxd && **p >= '0' && **p <= '9') { v = v * 10 + (**p - '0'); (*p)++; c++; }
    if (!c) return 0; *out = v; return 1;
}
static int tm_parse_fmt(const char *s, const char *fm, int64_t *res) {
    int y = 1970, mo = 1, d = 1, h = 0, mi = 0, sc = 0, v;
    for (; *fm; fm++) {
        if (*fm != '%') { if (*s != *fm) return 0; s++; continue; }
        fm++;
        switch (*fm) {
            case 'Y': if (!tm_num(&s, 4, &y)) return 0; break;
            case 'm': if (!tm_num(&s, 2, &mo)) return 0; break;
            case 'd': case 'e': if (!tm_num(&s, 2, &d)) return 0; break;
            case 'H': if (!tm_num(&s, 2, &h)) return 0; break;
            case 'M': if (!tm_num(&s, 2, &mi)) return 0; break;
            case 'S': if (!tm_num(&s, 2, &sc)) return 0; break;
            case 'y': if (!tm_num(&s, 2, &v)) return 0; y = v < 70 ? 2000 + v : 1900 + v; break;
            case 'b': case 'B': {
                int k, ok = 0;
                for (k = 0; k < 12 && !ok; k++) {
                    size_t L = strlen(TM_MN[k]);
                    if (*fm == 'B' ? strncasecmp(s, TM_MN[k], L) == 0 : strncasecmp(s, TM_MN[k], 3) == 0) { s += *fm == 'B' ? L : 3; mo = k + 1; ok = 1; }
                }
                if (!ok) return 0; break; }
            case '%': if (*s != '%') return 0; s++; break;
            default: return 0;
        }
    }
    if (*s || !tm_valid(y, mo, d, h, mi, sc)) return 0;
    *res = tm_days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + sc; return 1;
}
static Value nat_time_parse(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || a[0].t != T_STR) rt(vm, vm->curline, "time.parse(text[, format]): text must be a string");
    int64_t r;
    if (n == 2) {
        if (a[1].t != T_STR) rt(vm, vm->curline, "time.parse: the format must be a string, got %s", type_of(a[1]));
        if (!tm_parse_fmt(a[0].u.s->s, a[1].u.s->s, &r)) return V_err(vm, "time.parse: the text does not match the format");
        return V_int(r);
    }
    char buf[64]; size_t L = a[0].u.s->len; const char *t = a[0].u.s->s;
    while (L && (*t == ' ' || *t == '\t')) { t++; L--; }
    while (L && (t[L - 1] == ' ' || t[L - 1] == '\t' || t[L - 1] == 'Z')) L--;
    if (L >= sizeof buf) return V_err(vm, "time.parse: the text is not an ISO date");
    memcpy(buf, t, L); buf[L] = 0;
    static const char *const fms[] = {"%Y-%m-%dT%H:%M:%S", "%Y-%m-%d %H:%M:%S", "%Y-%m-%dT%H:%M", "%Y-%m-%d %H:%M", "%Y-%m-%d", NULL};
    for (int i = 0; fms[i]; i++) if (tm_parse_fmt(buf, fms[i], &r)) return V_int(r);
    return V_err(vm, "time.parse: the text is not an ISO date (YYYY-MM-DD[ T]HH:MM[:SS][Z])");
}
static Value nat_time_now(VM *vm, Value *a, int n) {
    (void)vm; (void)a; (void)n; struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); return V_int((int64_t)ts.tv_sec);
}
static void setup_time(VM *vm) {
    Obj *o = obj_new(vm);
    obj_set(vm, o, S(vm, "wait"), V_nat(reg_nat(vm, "time.wait", nat_time_wait)));
    obj_set(vm, o, S(vm, "program"), V_nat(reg_nat(vm, "time.program", nat_time_program)));
    obj_set(vm, o, S(vm, "time"), V_nat(reg_nat(vm, "time.time", nat_time_time)));
    obj_set(vm, o, S(vm, "world"), V_nat(reg_nat(vm, "time.world", nat_time_world)));
    obj_set(vm, o, S(vm, "test"), V_nat(reg_nat(vm, "time.test", nat_time_test)));
    obj_set(vm, o, S(vm, "now"), V_nat(reg_nat(vm, "time.now", nat_time_now)));
    obj_set(vm, o, S(vm, "date"), V_nat(reg_nat(vm, "time.date", nat_time_date)));
    obj_set(vm, o, S(vm, "make"), V_nat(reg_nat(vm, "time.make", nat_time_make)));
    obj_set(vm, o, S(vm, "format"), V_nat(reg_nat(vm, "time.format", nat_time_format)));
    obj_set(vm, o, S(vm, "parse"), V_nat(reg_nat(vm, "time.parse", nat_time_parse)));
    env_def(vm, vm->globals, S(vm, "time"), V_obj(o), 0);
}

/* ---------------------------------------------------------------- параллельный ::par */
static double now_us(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}
#ifdef PRISM_THREADS
static int par_default_threads(void) {
    const char *e = getenv("PRISM_THREADS_PAR");
    if (e && atoi(e) > 0) return atoi(e) > 64 ? 64 : atoi(e);
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    if (n < 1) n = 1;
    return n > 8 ? 8 : (int)n;
}
typedef struct ParSeg { int w; size_t off, len; } ParSeg;
typedef struct ParCtx {
    Value f; Arr *items; int64_t base; int op, line, n, chunk;
    int next, minerr;
    pthread_mutex_t mx;
    char err[sizeof(((VM *)0)->err)]; int errline;
    ParSeg *segs;
} ParCtx;
typedef struct ParW {
    ParCtx *c; VM vm; int wid, started;
    char *buf; size_t len, cap;
    pthread_t th;
} ParW;

static void par_out(const char *t, size_t n, void *u) {
    ParW *w = (ParW *)u;
    if (w->len + n > w->cap) {
        size_t nc = w->cap ? w->cap * 2 : 4096;
        while (nc < w->len + n) nc *= 2;
        char *nb = (char *)realloc(w->buf, nc);
        if (!nb) return;
        w->buf = nb; w->cap = nc;
    }
    memcpy(w->buf + w->len, t, n); w->len += n;
}
static void par_work(ParW *w) {
    ParCtx *c = w->c; VM *vm = &w->vm;
    int old = tls_own; tls_own = w->wid;
    for (;;) {
        int s = __atomic_fetch_add(&c->next, c->chunk, __ATOMIC_RELAXED);
        if (s >= c->n) break;
        int e = s + c->chunk < c->n ? s + c->chunk : c->n;
        for (volatile int i = s; i < e; i++) {
            if (i > __atomic_load_n(&c->minerr, __ATOMIC_RELAXED)) break;
            ParSeg *sg = &c->segs[i]; sg->w = w->wid - 1; sg->off = w->len;
            vm->depth = 0; vm->jbp = &vm->jb; vm->inl = 0; vm->curline = 0;
            if (setjmp(vm->jb)) {
                pthread_mutex_lock(&c->mx);
                if (i < c->minerr) { c->minerr = i; memcpy(c->err, vm->err, sizeof c->err); c->errline = vm->errline; }
                pthread_mutex_unlock(&c->mx);
                sg->len = w->len - sg->off;
                continue;
            }
            Value x = arr_at(c->items, i);
            if (c->op) { Value a[2]; a[0] = V_int(c->base + i); a[1] = x; call_fn(vm, c->f, a, 2, 1, c->line, NULL); }
            else { Value a[1]; a[0] = x; call_fn(vm, c->f, a, 1, 1, c->line, NULL); }
            if (vm->ctl) { int cc = vm->ctl; vm->ctl = 0; if (cc == 2) rt(vm, c->line, "stop cannot be used in ::par"); }
            sg->len = w->len - sg->off;
        }
    }
    tls_own = old;
}
static void *par_thread(void *arg) { par_work((ParW *)arg); return NULL; }

static int par_run(VM *vm, Value f, Arr *items, int64_t base, int op, int line) {
    int n = items->n;
    int T = vm->nthreads < n ? vm->nthreads : n;
    if (T < 2) return 0;
    ParCtx c; memset(&c, 0, sizeof c);
    c.f = f; c.items = items; c.base = base; c.op = op; c.line = line; c.n = n; c.minerr = 0x7fffffff;
    c.chunk = n / (T * 8); if (c.chunk < 1) c.chunk = 1;
    pthread_mutex_init(&c.mx, NULL);
    c.segs = (ParSeg *)calloc((size_t)n, sizeof(ParSeg));
    ParW *ws = (ParW *)calloc((size_t)T, sizeof(ParW));
    if (!c.segs || !ws) { free(c.segs); free(ws); return 0; }
    size_t room = vm->limit > vm->total ? vm->limit - vm->total : 0;
    for (int k = 0; k < T; k++) {
        ParW *w = &ws[k]; w->c = &c; w->wid = k + 1;
        w->vm = *vm; VM *v = &w->vm;
        memset(v->sbuf, 0, sizeof v->sbuf); v->sbi = 0;
        v->blocks = NULL; v->total = 0; v->gc = 0; v->gc_stress = 0; v->nfree = 0; v->freemask = 0; v->freebig = NULL; memset(v->freebin, 0, sizeof v->freebin); v->limit = room / (size_t)T; v->freeenv = NULL;
        v->wid = v->own = k + 1; v->nmk = 0; v->iter = 0; v->curtask = NULL; v->mainTask = NULL; v->tasks = NULL; v->alltasks = NULL; v->ntasks = v->nall = v->captasks = v->capall = 0;
        v->out = par_out; v->outud = w; v->depth = 0;
        v->rng ^= (uint64_t)(k + 1) * 0x9E3779B97F4A7C15ULL;
        v->maxdepth = k == 0 ? (vm->maxdepth - vm->depth > 100 ? vm->maxdepth - vm->depth : 100) : (vm->maxdepth < 6000 ? vm->maxdepth : 6000);
    }
    g_par_active = 1;
    for (int k = 1; k < T; k++) {
        pthread_attr_t at; pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, (size_t)64 << 20);
        if (pthread_create(&ws[k].th, &at, par_thread, &ws[k]) == 0) ws[k].started = 1;
        pthread_attr_destroy(&at);
    }
    par_work(&ws[0]);              /* текущий поток тоже работает (рабочий №1) */
    for (int k = 1; k < T; k++) if (ws[k].started) pthread_join(ws[k].th, NULL);
    g_par_active = 0;
    /* память рабочих переходит в главную арену: значения в ней остаются живыми */
    for (int k = 0; k < T; k++) {
        Block *wb = ws[k].vm.blocks;
        if (!wb) continue;
        Block *t = wb; while (t->next) t = t->next;
        if (vm->blocks) { t->next = vm->blocks->next; vm->blocks->next = wb; } else vm->blocks = wb;
        vm->total += ws[k].vm.total;
    }
    int last = c.minerr == 0x7fffffff ? n - 1 : c.minerr;
    for (int i = 0; i <= last; i++) {
        ParSeg *sg = &c.segs[i];
        if (sg->len && sg->w >= 0) { if (vm->out) vm->out(ws[sg->w].buf + sg->off, sg->len, vm->outud); }
    }
    int failed = c.minerr != 0x7fffffff; int eline = c.errline; char emsg[sizeof c.err]; memcpy(emsg, c.err, sizeof emsg);
    for (int k = 0; k < T; k++) free(ws[k].buf);
    free(ws); free(c.segs); pthread_mutex_destroy(&c.mx);
    if (failed) { memcpy(vm->err, emsg, sizeof vm->err); vm->errline = eline; longjmp(*vm->jbp, 1); }
    return 1;
}
#else
static int par_default_threads(void) { return 1; }
static int par_run(VM *vm, Value f, Arr *items, int64_t base, int op, int line) { (void)vm; (void)f; (void)items; (void)base; (void)op; (void)line; return 0; }
#endif
/* ===== d4_io ===== */

/* ---------------------------------------------------------------- JSON, file, http */
/* Файлы и сеть по умолчанию выключены: хост включает их через prism_set_file_root / prism_set_http_handler.
   Ошибки возвращаются как значения error(...), как и в остальном языке. */

typedef struct JP { VM *vm; const char *s; int n, i; char err[120]; } JP;
static void jp_ws(JP *p) { while (p->i < p->n && (p->s[p->i] == ' ' || p->s[p->i] == '\n' || p->s[p->i] == '\t' || p->s[p->i] == '\r')) p->i++; }
static Value jp_fail(JP *p, const char *m) { if (!p->err[0]) snprintf(p->err, sizeof p->err, "invalid JSON at position %d: %s", p->i, m); return V_none(); }
static int jp_hex4(JP *p, unsigned *out) {
    if (p->i + 4 > p->n) return 0; unsigned v = 0;
    for (int k = 0; k < 4; k++) { char c = p->s[p->i + k]; v <<= 4; if (c >= '0' && c <= '9') v |= (unsigned)(c - '0'); else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10); else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10); else return 0; }
    p->i += 4; *out = v; return 1;
}
static Str *jp_string(JP *p) {   /* p->i стоит на открывающей кавычке */
    SB sb; sb_init(p->vm, &sb); p->i++;
    for (;;) {
        if (p->i >= p->n) { jp_fail(p, "unterminated string"); return NULL; }
        unsigned char c = (unsigned char)p->s[p->i++];
        if (c == '"') break;
        if (c < 0x20) { p->i--; jp_fail(p, "control character in string"); return NULL; }
        if (c != '\\') { sb_c(&sb, (char)c); continue; }
        if (p->i >= p->n) { jp_fail(p, "bad escape"); return NULL; }
        char e = p->s[p->i++];
        switch (e) {
            case '"': sb_c(&sb, '"'); break; case '\\': sb_c(&sb, '\\'); break; case '/': sb_c(&sb, '/'); break;
            case 'b': sb_c(&sb, '\b'); break; case 'f': sb_c(&sb, '\f'); break; case 'n': sb_c(&sb, '\n'); break;
            case 'r': sb_c(&sb, '\r'); break; case 't': sb_c(&sb, '\t'); break;
            case 'u': {
                unsigned u; if (!jp_hex4(p, &u)) { jp_fail(p, "bad \\u escape"); return NULL; }
                if (u >= 0xD800 && u < 0xDC00 && p->i + 1 < p->n && p->s[p->i] == '\\' && p->s[p->i + 1] == 'u') {
                    int sv = p->i; p->i += 2; unsigned lo;
                    if (jp_hex4(p, &lo) && lo >= 0xDC00 && lo < 0xE000) u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); else p->i = sv;
                }
                char b[4]; int k = u8_enc(u, b); sb_add(&sb, b, k); break;
            }
            default: p->i--; jp_fail(p, "bad escape"); return NULL;
        }
    }
    return sb_str(&sb);
}
static Value jp_value(JP *p, int depth) {
    jp_ws(p);
    if (p->err[0]) return V_none();
    if (depth > 200) return jp_fail(p, "nesting too deep");
    if (p->i >= p->n) return jp_fail(p, "unexpected end");
    char c = p->s[p->i];
    if (c == '{') {
        Obj *o = obj_new(p->vm); p->i++; jp_ws(p);
        if (p->i < p->n && p->s[p->i] == '}') { p->i++; return V_obj(o); }
        for (;;) {
            jp_ws(p);
            if (p->i >= p->n || p->s[p->i] != '"') return jp_fail(p, "expected string key");
            Str *k = jp_string(p); if (!k) return V_none();
            jp_ws(p); if (p->i >= p->n || p->s[p->i] != ':') return jp_fail(p, "expected ':'");
            p->i++; Value v = jp_value(p, depth + 1); if (p->err[0]) return V_none();
            obj_set(p->vm, o, intern(p->vm, k->s, k->len), v);
            jp_ws(p);
            if (p->i < p->n && p->s[p->i] == ',') { p->i++; continue; }
            if (p->i < p->n && p->s[p->i] == '}') { p->i++; return V_obj(o); }
            return jp_fail(p, "expected ',' or '}'");
        }
    }
    if (c == '[') {
        Arr *a = arr_new(p->vm, 4); p->i++; jp_ws(p);
        if (p->i < p->n && p->s[p->i] == ']') { p->i++; return V_arr(a); }
        for (;;) {
            Value v = jp_value(p, depth + 1); if (p->err[0]) return V_none();
            arr_push(p->vm, a, v); jp_ws(p);
            if (p->i < p->n && p->s[p->i] == ',') { p->i++; continue; }
            if (p->i < p->n && p->s[p->i] == ']') { p->i++; return V_arr(a); }
            return jp_fail(p, "expected ',' or ']'");
        }
    }
    if (c == '"') { Str *s = jp_string(p); return s ? V_str(s) : V_none(); }
    if (!strncmp(p->s + p->i, "true", 4) && p->i + 4 <= p->n) { p->i += 4; return V_bool(1); }
    if (!strncmp(p->s + p->i, "false", 5) && p->i + 5 <= p->n) { p->i += 5; return V_bool(0); }
    if (!strncmp(p->s + p->i, "null", 4) && p->i + 4 <= p->n) { p->i += 4; return V_none(); }
    if (c == '-' || (c >= '0' && c <= '9')) {
        int st = p->i, neg = 0, isf = 0; if (c == '-') { neg = 1; p->i++; }
        int ds = p->i; while (p->i < p->n && p->s[p->i] >= '0' && p->s[p->i] <= '9') p->i++;
        if (p->i == ds) return jp_fail(p, "bad number");
        if (p->i < p->n && p->s[p->i] == '.') { isf = 1; p->i++; int fs = p->i; while (p->i < p->n && p->s[p->i] >= '0' && p->s[p->i] <= '9') p->i++; if (p->i == fs) return jp_fail(p, "bad number"); }
        if (p->i < p->n && (p->s[p->i] == 'e' || p->s[p->i] == 'E')) { isf = 1; p->i++; if (p->i < p->n && (p->s[p->i] == '+' || p->s[p->i] == '-')) p->i++; int es = p->i; while (p->i < p->n && p->s[p->i] >= '0' && p->s[p->i] <= '9') p->i++; if (p->i == es) return jp_fail(p, "bad number"); }
        char buf[400]; int L = p->i - st; if (L >= (int)sizeof buf) return jp_fail(p, "number too long");
        memcpy(buf, p->s + st, (size_t)L); buf[L] = 0;
        if (!isf) { int dl = p->i - ds; if (dl <= 18) return V_int(strtoll(buf, NULL, 10)); return big_parse(p->vm, p->s + ds, dl, neg); }
        if (p->vm->prec > 0) { Value d = dec_parse_str(p->vm, buf, L); if (d.t == T_DEC) return d; }
        return V_flt(strtod(buf, NULL));
    }
    return jp_fail(p, "unexpected character");
}
static Value json_parse_str(VM *vm, Str *s) {
    JP p; p.vm = vm; p.s = s->s; p.n = s->len; p.i = 0; p.err[0] = 0;
    Value v = jp_value(&p, 0);
    if (!p.err[0]) { jp_ws(&p); if (p.i < p.n) jp_fail(&p, "extra data after value"); }
    if (p.err[0]) return V_err(vm, p.err);
    return v;
}
static void js_str(SB *sb, const char *s, int len) {
    sb_c(sb, '"');
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '"': sb_cs(sb, "\\\""); break; case '\\': sb_cs(sb, "\\\\"); break; case '\n': sb_cs(sb, "\\n"); break;
            case '\r': sb_cs(sb, "\\r"); break; case '\t': sb_cs(sb, "\\t"); break; case '\b': sb_cs(sb, "\\b"); break; case '\f': sb_cs(sb, "\\f"); break;
            default: if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); sb_cs(sb, b); } else sb_c(sb, (char)c);
        }
    }
    sb_c(sb, '"');
}
static int js_val2(VM *vm, SB *sb, Value v, int depth, int ind, char *bad, size_t badcap);
static int js_val(VM *vm, SB *sb, Value v, int depth, char *bad, size_t badcap) { return js_val2(vm, sb, v, depth, 0, bad, badcap); }
static void js_nl(SB *sb, int ind, int lvl) { if (!ind) return; sb_c(sb, '\n'); for (int i = 0; i < ind * lvl; i++) sb_c(sb, ' '); }
static int js_val2(VM *vm, SB *sb, Value v, int depth, int ind, char *bad, size_t badcap) {   /* 0 — ошибка (bad заполнен) */
    if (depth > 200) { snprintf(bad, badcap, "json_str: nesting too deep (cyclic data?)"); return 0; }
    switch (v.t) {
        case T_NONE: sb_cs(sb, "null"); return 1;
        case T_BOOL: sb_cs(sb, v.u.b ? "true" : "false"); return 1;
        case T_INT: case T_BIG: case T_DEC: { Value s = V_str(NULL); SB t; sb_init(vm, &t); repr_to(&t, v, 0); (void)s; sb_add(sb, t.b ? t.b : "", t.n); return 1; }
        case T_FLT: if (v.u.f != v.u.f || v.u.f > 1.7976931348623157e308 || v.u.f < -1.7976931348623157e308) { snprintf(bad, badcap, "json_str: cannot encode inf/nan"); return 0; }
            { char b[64]; fmt_float(v.u.f, b, sizeof b); sb_cs(sb, b); } return 1;
        case T_STR: js_str(sb, v.u.s->s, v.u.s->len); return 1;
        case T_ARR: sb_c(sb, '['); for (int i = 0; i < v.u.a->n; i++) { if (i) sb_c(sb, ','); js_nl(sb, ind, depth + 1); if (!js_val2(vm, sb, arr_at(v.u.a, i), depth + 1, ind, bad, badcap)) return 0; } if (v.u.a->n) js_nl(sb, ind, depth); sb_c(sb, ']'); return 1;
        case T_OBJ: obj_norm(v.u.o); sb_c(sb, '{'); for (int i = 0; i < v.u.o->n; i++) { if (i) sb_c(sb, ','); js_nl(sb, ind, depth + 1); js_str(sb, v.u.o->k[i]->s, v.u.o->k[i]->len); sb_c(sb, ':'); if (ind) sb_c(sb, ' '); if (!js_val2(vm, sb, v.u.o->v[i], depth + 1, ind, bad, badcap)) return 0; } if (v.u.o->n) js_nl(sb, ind, depth); sb_c(sb, '}'); return 1;
        default: snprintf(bad, badcap, "json_str: cannot encode %s", type_of(v)); return 0;
    }
}
static Value nat_json_str(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2) rt(vm, 0, "json_str(x[, indent]) takes one or two arguments");
    int ind = 0;
    if (n == 2) { if (a[1].t != T_INT || a[1].u.i < 0 || a[1].u.i > 8) rt(vm, 0, "json_str: indent must be an int 0..8"); ind = (int)a[1].u.i; }
    SB sb; sb_init(vm, &sb); char bad[120];
    if (!js_val2(vm, &sb, a[0], 0, ind, bad, sizeof bad)) return V_err(vm, bad);
    return V_str(sb_str(&sb));
}

/* --- CSV (RFC 4180): csv_parse(text[, sep]) -> [[строки]], csv_records(text[, sep]) -> [объекты по заголовку], csv_str(rows[, sep]) --- */
static int csv_sep(VM *vm, Value *a, int n, const char *fn) {
    if (n < 2) return ',';
    if (a[1].t != T_STR || a[1].u.s->len != 1) rt(vm, 0, "%s: the separator must be a one-character string", fn);
    char c = a[1].u.s->s[0]; if (c == '"' || c == '\n' || c == '\r') rt(vm, 0, "%s: bad separator", fn);
    return (unsigned char)c;
}
static Value csv_rows(VM *vm, const char *t, size_t L, int sep, const char *fn) {
    Arr *rows = arr_new(vm, 8); Arr *row = arr_new(vm, 8); SB f; sb_init(vm, &f); size_t i = 0; int any = 0;
    char m[100];
    while (i < L) {
        char c = t[i];
        if (c == '"' && f.n == 0 && !any) {
            any = 1; i++; int closed = 0;
            while (i < L) { if (t[i] == '"') { if (i + 1 < L && t[i + 1] == '"') { sb_c(&f, '"'); i += 2; continue; } i++; closed = 1; break; } sb_c(&f, t[i++]); }
            if (!closed) { snprintf(m, sizeof m, "%s: unterminated quote", fn); return V_err(vm, m); }
            if (i < L && t[i] != sep && t[i] != '\n' && t[i] != '\r') { snprintf(m, sizeof m, "%s: unexpected character after a closing quote", fn); return V_err(vm, m); }
            continue;
        }
        if (c == sep) { arr_push(vm, row, V_str(sb_str(&f))); sb_init(vm, &f); any = 0; i++; continue; }
        if (c == '\n' || c == '\r') {
            arr_push(vm, row, V_str(sb_str(&f))); sb_init(vm, &f); any = 0;
            arr_push(vm, rows, V_arr(row)); row = arr_new(vm, 8);
            if (c == '\r' && i + 1 < L && t[i + 1] == '\n') i++;
            i++; continue;
        }
        sb_c(&f, c); i++;
    }
    if (f.n > 0 || row->n > 0 || any) { arr_push(vm, row, V_str(sb_str(&f))); arr_push(vm, rows, V_arr(row)); }
    return V_arr(rows);
}
static Value nat_csv_parse(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || a[0].t != T_STR) rt(vm, 0, "uncsv(text[, sep]): text must be a string");
    return csv_rows(vm, a[0].u.s->s, a[0].u.s->len, csv_sep(vm, a, n, "uncsv"), "uncsv");
}
static Value nat_csv_records(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || a[0].t != T_STR) rt(vm, 0, "csvobj(text[, sep]): text must be a string");
    Value r = csv_rows(vm, a[0].u.s->s, a[0].u.s->len, csv_sep(vm, a, n, "csvobj"), "csvobj");
    if (r.t != T_ARR) return r;
    Arr *rows = r.u.a; Arr *out = arr_new(vm, 8);
    if (rows->n == 0) return V_arr(out);
    Arr *head = arr_at(rows, 0).u.a;
    for (int i = 1; i < rows->n; i++) {
        Arr *row = arr_at(rows, i).u.a;
        if (row->n == 1 && row->n != head->n && arr_at(row, 0).u.s->len == 0) continue;   /* пустая строка */
        if (row->n != head->n) { char m[100]; snprintf(m, sizeof m, "csvobj: row %d has %d fields, the header has %d", i + 1, row->n, head->n); return V_err(vm, m); }
        Obj *o = obj_new(vm);
        for (int k = 0; k < head->n; k++) obj_set(vm, o, arr_at(head, k).u.s, arr_at(row, k));
        arr_push(vm, out, V_obj(o));
    }
    return V_arr(out);
}
static void csv_cell(VM *vm, SB *sb, Value v, int sep) {
    SB t; sb_init(vm, &t);
    if (v.t == T_STR) sb_add(&t, v.u.s->s, (int)v.u.s->len); else if (v.t != T_NONE) repr_to(&t, v, 0);
    int q = 0; for (int i = 0; i < t.n; i++) { char c = t.b[i]; if (c == sep || c == '"' || c == '\n' || c == '\r') q = 1; }
    if (q) { sb_c(sb, '"'); for (int i = 0; i < t.n; i++) { if (t.b[i] == '"') sb_c(sb, '"'); sb_c(sb, t.b[i]); } sb_c(sb, '"'); }
    else if (t.n) sb_add(sb, t.b, t.n);
}
static Value nat_csv_str(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || a[0].t != T_ARR) rt(vm, 0, "csv(rows[, sep]): rows must be an array of arrays or of objects");
    int sep = csv_sep(vm, a, n, "csv"); Arr *rows = a[0].u.a; SB sb; sb_init(vm, &sb);
    Obj *head = NULL;
    if (rows->n && arr_at(rows, 0).t == T_OBJ) {
        head = arr_at(rows, 0).u.o; obj_norm(head);
        for (int k = 0; k < head->n; k++) { if (k) sb_c(&sb, (char)sep); csv_cell(vm, &sb, V_str(head->k[k]), sep); }
        sb_c(&sb, '\n');
    }
    for (int i = 0; i < rows->n; i++) {
        Value r = arr_at(rows, i);
        if (head) {
            if (r.t != T_OBJ) rt(vm, 0, "csv: row %d is not an object like the first row", i + 1);
            for (int k = 0; k < head->n; k++) { if (k) sb_c(&sb, (char)sep); obj_norm(r.u.o); int ix = obj_find(r.u.o, head->k[k]); Value x = ix >= 0 ? r.u.o->v[ix] : V_none(); csv_cell(vm, &sb, x, sep); }
        } else {
            if (r.t != T_ARR) rt(vm, 0, "csv: row %d must be an array", i + 1);
            for (int k = 0; k < r.u.a->n; k++) { if (k) sb_c(&sb, (char)sep); csv_cell(vm, &sb, arr_at(r.u.a, k), sep); }
        }
        sb_c(&sb, '\n');
    }
    return V_str(sb_str(&sb));
}

/* --- пути: только внутри корня, без абсолютных и «..» --- */
static int path_ok(const char *p) {
    if (!p[0] || p[0] == '/' || p[0] == '\\' || (p[0] && p[1] == ':')) return 0;
    for (const char *q = p; *q;) {
        const char *e = q; while (*e && *e != '/' && *e != '\\') e++;
        if (e - q == 2 && q[0] == '.' && q[1] == '.') return 0;
        if (e - q == 0 && *e == 0) break;
        q = *e ? e + 1 : e;
    }
    return 1;
}
static Value io_path(VM *vm, Value *a, int n, int need, const char *fn, char *out, size_t cap, Value *errv) {
    if (n < need || a[0].t != T_STR) rt(vm, 0, "%s: path must be a string", fn);
    if (!vm->froot) { *errv = V_err(vm, "file access is disabled"); return V_bool(0); }
    const char *ps = cz(vm, a[0].u.s);
    if (!path_ok(ps) || memchr(a[0].u.s->s, 0, (size_t)a[0].u.s->len)) { char m[300]; snprintf(m, sizeof m, "%s: path \"%.200s\" is outside the allowed folder", fn, ps); *errv = V_err(vm, m); return V_bool(0); }
    snprintf(out, cap, "%s/%s", vm->froot, ps);
    return V_bool(1);
}
static Value io_errno(VM *vm, const char *fn, Value path) {
    char m[400]; snprintf(m, sizeof m, "%s: %s (\"%.150s\")", fn, strerror(errno), cz(vm, path.u.s)); return V_err(vm, m);
}
static Value nat_file_read_bytes(VM *vm, Value *a, int n);
static Value nat_file_read(VM *vm, Value *a, int n) {
    char fp[1024]; Value ev; if (!io_path(vm, a, n, 1, "file.read", fp, sizeof fp, &ev).u.b) return ev;
    FILE *f = fopen(fp, "rb"); if (!f) return io_errno(vm, "file.read", a[0]);
    SB sb; sb_init(vm, &sb); char buf[8192]; size_t k; size_t total = 0;
    while ((k = fread(buf, 1, sizeof buf, f)) > 0) { total += k; if (vm->limit && total > vm->limit / 2) { fclose(f); return V_err(vm, "file.read: file is too large"); } sb_add(&sb, buf, (int)k); }
    fclose(f); return V_str(sb_str(&sb));
}
static Value nat_file_lines(VM *vm, Value *a, int n) {
    Value t = nat_file_read(vm, a, n); if (t.t != T_STR) return t;
    Arr *r = arr_new(vm, 8); int st = 0, L = t.u.s->len; const char *s = t.u.s->s;
    for (int i = 0; i <= L; i++) if (i == L || s[i] == '\n') {
        if (i == L && st == L) break;
        int e = i; if (e > st && s[e - 1] == '\r') e--;
        arr_push(vm, r, V_str(mkstr(vm, s + st, e - st))); st = i + 1;
    }
    return V_arr(r);
}
static Value io_write(VM *vm, Value *a, int n, const char *mode, const char *fn) {
    char fp[1024]; Value ev; if (!io_path(vm, a, n, 1, fn, fp, sizeof fp, &ev).u.b) return ev;
    if (n != 2 || (a[1].t != T_STR && a[1].t != T_BYTES)) rt(vm, 0, "%s(path, text): text must be a string or bytes", fn);
    FILE *f = fopen(fp, mode); if (!f) return io_errno(vm, fn, a[0]);
    size_t w = fwrite(a[1].u.s->s, 1, (size_t)a[1].u.s->len, f);
    int bad = (w != (size_t)a[1].u.s->len) | (fclose(f) != 0);
    if (bad) return io_errno(vm, fn, a[0]);
    return V_none();
}
static Value nat_file_write(VM *vm, Value *a, int n) { return io_write(vm, a, n, "wb", "file.write"); }
static Value nat_file_append(VM *vm, Value *a, int n) { return io_write(vm, a, n, "ab", "file.append"); }
static Value nat_file_write_lines(VM *vm, Value *a, int n) {
    if (n != 2 || (a[1].t != T_ARR && a[1].t != T_STREAM)) rt(vm, 0, "file.write_lines(path, lines): lines must be an array or stream");
    SB sb; sb_init(vm, &sb); Iter *it = iter_new(vm, a[1], 0); Value x;
    while (iter_next(vm, it, &x)) { if (x.t == T_STR) sb_add(&sb, x.u.s->s, x.u.s->len); else repr_to(&sb, x, 1); sb_c(&sb, '\n'); }
    Value args[2]; args[0] = a[0]; args[1] = V_str(sb_str(&sb));
    return io_write(vm, args, 2, "wb", "file.write_lines");
}
static Value nat_file_exists(VM *vm, Value *a, int n) {
    char fp[1024]; Value ev; if (!io_path(vm, a, n, 1, "file.exists", fp, sizeof fp, &ev).u.b) return ev;
    FILE *f = fopen(fp, "rb"); if (f) { fclose(f); return V_bool(1); }
    struct stat st; return V_bool(stat(fp, &st) == 0);
}
static Value nat_file_delete(VM *vm, Value *a, int n) {
    char fp[1024]; Value ev; if (!io_path(vm, a, n, 1, "file.delete", fp, sizeof fp, &ev).u.b) return ev;
    if (remove(fp) != 0) return io_errno(vm, "file.delete", a[0]);
    return V_none();
}
static int cmp_cstr(const void *x, const void *y) { return strcmp(*(char *const *)x, *(char *const *)y); }
static Value nat_file_list(VM *vm, Value *a, int n) {
    Value path = n ? a[0] : V_str(S(vm, "."));
    Value args[1]; args[0] = path; char fp[1024]; Value ev;
    if (!io_path(vm, args, 1, 1, "file.list", fp, sizeof fp, &ev).u.b) return ev;
    DIR *d = opendir(fp); if (!d) return io_errno(vm, "file.list", path);
    char **names = NULL; int cnt = 0, cap = 0; struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (cnt == cap) { cap = cap ? cap * 2 : 16; names = (char **)realloc(names, sizeof(char *) * (size_t)cap); }
        names[cnt++] = strdup(e->d_name);
    }
    closedir(d); if (cnt) qsort(names, (size_t)cnt, sizeof(char *), cmp_cstr);
    Arr *r = arr_new(vm, cnt + 1);
    for (int i = 0; i < cnt; i++) { arr_push(vm, r, V_str(cstr(vm, names[i]))); free(names[i]); }
    free(names); return V_arr(r);
}

static void srv_register(VM *vm, Obj *ho);
static Obj *http_hdrs_obj(VM *vm, const char *hdrs) {   /* "name: value\n" — имена в нижнем регистре, '-' -> '_' */
    Obj *h = obj_new(vm);
    if (hdrs) {
        const char *p = hdrs;
        while (*p) {
            const char *e = strchr(p, '\n'); if (!e) e = p + strlen(p);
            const char *c = memchr(p, ':', (size_t)(e - p));
            if (c) {
                char nm[200]; int nl = (int)(c - p); if (nl > 199) nl = 199;
                for (int i = 0; i < nl; i++) nm[i] = (char)((p[i] >= 'A' && p[i] <= 'Z') ? p[i] + 32 : (p[i] == '-' ? '_' : p[i]));
                nm[nl] = 0; const char *v = c + 1; while (v < e && *v == ' ') v++;
                const char *ve = e; if (ve > v && ve[-1] == '\r') ve--;
                obj_set(vm, h, intern(vm, nm, nl), V_str(mkstr(vm, v, (int)(ve - v))));
            }
            p = *e ? e + 1 : e;
        }
    }
    return h;
}
/* ошибка http: сообщение плюс поля status / body / headers / url — тело ответа не пропадает */
static Value http_err(VM *vm, const char *msg, int status, const char *body, size_t blen, const char *hdrs, Str *url) {
    Obj *ex = obj_new(vm);
    obj_set(vm, ex, S(vm, "kind"), V_str(S(vm, "HttpError")));
    obj_set(vm, ex, S(vm, "status"), V_int(status));
    obj_set(vm, ex, S(vm, "ok"), V_bool(0));
    obj_set(vm, ex, S(vm, "body"), V_str(mkstr(vm, body ? body : "", (int)blen)));
    obj_set(vm, ex, S(vm, "headers"), V_obj(http_hdrs_obj(vm, hdrs)));
    if (url) obj_set(vm, ex, S(vm, "url"), V_str(url));
    return V_err_ex(vm, msg, ex);
}
/* --- http: через колбэк хоста (TLS и сеть — забота хоста) --- */
static Value http_do(VM *vm, const char *fn, Str *method, Str *url, const char *hdrs, Str *body, int timeout) {
    if (!vm->http) return V_err(vm, "http is disabled");
    PrismHttpResponse rs; memset(&rs, 0, sizeof rs);
    int rc = vm->http(cz(vm, method), cz(vm, url), hdrs ? hdrs : "", body ? body->s : "", body ? (size_t)body->len : 0, timeout, &rs, vm->httpud);
    if (rc != 0) { char m[400]; snprintf(m, sizeof m, "%s: %.300s", fn, rs.error ? rs.error : "request failed"); Value ev = http_err(vm, m, 0, rs.body, rs.blen, rs.headers, url); free(rs.error); free(rs.body); free(rs.headers); return ev; }
    if (rs.status >= 400) {
        char m[400]; snprintf(m, sizeof m, "%s: HTTP %d", fn, rs.status);
        Value ev = http_err(vm, m, rs.status, rs.body, rs.blen, rs.headers, url);
        free(rs.error); free(rs.body); free(rs.headers); return ev;
    }
    Value body_v = V_str(mkstr(vm, rs.body ? rs.body : "", (int)rs.blen));
    Obj *h = http_hdrs_obj(vm, rs.headers);
    Obj *o = obj_new(vm);
    obj_set(vm, o, S(vm, "status"), V_int(rs.status));
    obj_set(vm, o, S(vm, "ok"), V_bool(1));
    obj_set(vm, o, S(vm, "body"), body_v);
    obj_set(vm, o, S(vm, "headers"), V_obj(h));
    free(rs.error); free(rs.body); free(rs.headers);
    return V_obj(o);
}
static const char *http_hdr_str(VM *vm, Value h, const char *fn) {   /* объект [name: value] -> "name: value\n..." */
    if (h.t == T_NONE) return NULL;
    if (h.t != T_OBJ) rt(vm, 0, "%s: headers must be an object like [name: \"value\"]", fn);
    SB sb; sb_init(vm, &sb);
    for (int i = 0; i < h.u.o->n; i++) {
        Value v = h.u.o->v[i]; if (v.t != T_STR) rt(vm, 0, "%s: header values must be strings", fn);
        for (int q = 0; q < h.u.o->k[i]->len; q++) { char ch = h.u.o->k[i]->s[q]; sb_c(&sb, ch == '_' ? '-' : ch); } sb_cs(&sb, ": "); sb_add(&sb, v.u.s->s, v.u.s->len); sb_c(&sb, '\n');
    }
    return sb_str(&sb)->s;
}
static Value nat_http_get(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || a[0].t != T_STR) rt(vm, 0, "http.get(url[, headers]): url must be a string");
    return http_do(vm, "http.get", S(vm, "GET"), a[0].u.s, n > 1 ? http_hdr_str(vm, a[1], "http.get") : NULL, NULL, 30000);
}
static Value http_body(VM *vm, Value *a, int n, const char *fn, const char *method) {
    if (n < 2 || n > 3 || a[0].t != T_STR || a[1].t != T_STR) rt(vm, 0, "%s(url, body[, headers]): url and body must be strings (use json_str(x) for objects)", fn);
    return http_do(vm, fn, S(vm, method), a[0].u.s, n > 2 ? http_hdr_str(vm, a[2], fn) : NULL, a[1].u.s, 30000);
}
static Value nat_http_post(VM *vm, Value *a, int n) { return http_body(vm, a, n, "http.post", "POST"); }
static Value nat_http_put(VM *vm, Value *a, int n) { return http_body(vm, a, n, "http.put", "PUT"); }
static Value nat_http_delete(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || a[0].t != T_STR) rt(vm, 0, "http.delete(url[, headers]): url must be a string");
    return http_do(vm, "http.delete", S(vm, "DELETE"), a[0].u.s, n > 1 ? http_hdr_str(vm, a[1], "http.delete") : NULL, NULL, 30000);
}
static Value nat_http_request(VM *vm, Value *a, int n) {   /* http.request([method:, url:, headers:, body:, timeout:]) */
    if (n != 1 || a[0].t != T_OBJ) rt(vm, 0, "http.request(options): options must be an object [method:, url:, headers:, body:, timeout:]");
    Obj *o = a[0].u.o; Str *method = S(vm, "GET"), *url = NULL, *body = NULL; Value hv = V_none(); int timeout = 30000;
    obj_norm(o);
    for (int i = 0; i < o->n; i++) {
        const char *k = o->k[i]->s; Value v = o->v[i];
        if (!strcmp(k, "method") && v.t == T_STR) method = v.u.s;
        else if (!strcmp(k, "url") && v.t == T_STR) url = v.u.s;
        else if (!strcmp(k, "body") && v.t == T_STR) body = v.u.s;
        else if (!strcmp(k, "headers")) hv = v;
        else if (!strcmp(k, "timeout") && v.t == T_INT && v.u.i > 0) timeout = (int)(v.u.i > 600000 ? 600000 : v.u.i);
        else rt(vm, 0, "http.request: bad option '%s' (method, url, headers, body, timeout; strings, timeout int ms)", k);
    }
    if (!url) rt(vm, 0, "http.request: url is required");
    return http_do(vm, "http.request", method, url, http_hdr_str(vm, hv, "http.request"), body, timeout);
}
static void setup_io(VM *vm) {
    Env *g = vm->globals;
    Obj *fo = obj_new(vm);
    obj_set(vm, fo, S(vm, "read"), V_nat(reg_nat(vm, "file.read", nat_file_read)));
    obj_set(vm, fo, S(vm, "lines"), V_nat(reg_nat(vm, "file.lines", nat_file_lines)));
    obj_set(vm, fo, S(vm, "read_bytes"), V_nat(reg_nat(vm, "file.read_bytes", nat_file_read_bytes)));
    obj_set(vm, fo, S(vm, "write"), V_nat(reg_nat(vm, "file.write", nat_file_write)));
    obj_set(vm, fo, S(vm, "append"), V_nat(reg_nat(vm, "file.append", nat_file_append)));
    obj_set(vm, fo, S(vm, "write_lines"), V_nat(reg_nat(vm, "file.write_lines", nat_file_write_lines)));
    obj_set(vm, fo, S(vm, "exists"), V_nat(reg_nat(vm, "file.exists", nat_file_exists)));
    obj_set(vm, fo, S(vm, "delete"), V_nat(reg_nat(vm, "file.delete", nat_file_delete)));
    obj_set(vm, fo, S(vm, "list"), V_nat(reg_nat(vm, "file.list", nat_file_list)));
    env_def(vm, g, S(vm, "file"), V_obj(fo), 0);
    Obj *ho = obj_new(vm);
    obj_set(vm, ho, S(vm, "get"), V_nat(reg_nat(vm, "http.get", nat_http_get)));
    obj_set(vm, ho, S(vm, "post"), V_nat(reg_nat(vm, "http.post", nat_http_post)));
    obj_set(vm, ho, S(vm, "put"), V_nat(reg_nat(vm, "http.put", nat_http_put)));
    obj_set(vm, ho, S(vm, "delete"), V_nat(reg_nat(vm, "http.delete", nat_http_delete)));
    obj_set(vm, ho, S(vm, "request"), V_nat(reg_nat(vm, "http.request", nat_http_request)));
    srv_register(vm, ho);
    env_def(vm, g, S(vm, "http"), V_obj(ho), 0);
    env_def(vm, g, S(vm, "uncsv"), V_nat(reg_nat(vm, "uncsv", nat_csv_parse)), 0);
    env_def(vm, g, S(vm, "csvobj"), V_nat(reg_nat(vm, "csvobj", nat_csv_records)), 0);
    env_def(vm, g, S(vm, "csv"), V_nat(reg_nat(vm, "csv", nat_csv_str)), 0);
    env_def(vm, g, S(vm, "json"), V_nat(reg_nat(vm, "json_str", nat_json_str)), 0);
}
/* ===== d4b_bytes ===== */
/* ---- bytes: неизменяемая последовательность байтов (тип T_BYTES делит с T_STR структуру Str) ---- */
static Value bytes_make(VM *vm, const void *data, size_t len) {
    if (len > 268435456u) rt(vm, vm->curline, "bytes: too large");
    Value v = V_str(mkstr(vm, (const char *)data, (int)len)); v.t = T_BYTES; return v;
}
static int utf8_strict(const unsigned char *s, int n) {   /* 1 — корректный UTF-8 (без суррогатов и избыточных форм) */
    int i = 0;
    while (i < n) {
        unsigned c = s[i];
        if (c < 0x80) { i++; continue; }
        int k = c >= 0xF0 ? (c <= 0xF4 ? 3 : -1) : c >= 0xE0 ? 2 : c >= 0xC2 ? 1 : -1;
        if (k < 0 || i + k >= n) return 0;
        unsigned cp = k == 1 ? c & 0x1F : k == 2 ? c & 0x0F : c & 0x07;
        for (int j = 1; j <= k; j++) { if ((s[i + j] & 0xC0) != 0x80) return 0; cp = (cp << 6) | (s[i + j] & 0x3F); }
        if ((k == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) || (k == 3 && (cp < 0x10000 || cp > 0x10FFFF))) return 0;
        i += k + 1;
    }
    return 1;
}
static const char B64A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static Value nat_bytes(VM *vm, Value *a, int n) {
    if (n != 1) rt(vm, 0, "bytes(x) takes one argument: a string (its UTF-8 bytes), an array of ints 0..255, a length, or bytes");
    Value v = a[0];
    if (v.t == T_BYTES) return v;
    if (v.t == T_STR) return bytes_make(vm, v.u.s->s, (size_t)v.u.s->len);
    if (v.t == T_INT) {
        if (v.u.i < 0 || v.u.i > 268435456) rt(vm, 0, "bytes(n): n must be in 0..268435456");
        if (vm->limit && (size_t)v.u.i > vm->limit / 2) rt(vm, 0, "bytes(n): n is larger than the memory limit allows");
        char *z = (char *)calloc((size_t)v.u.i + 1, 1); Value r = bytes_make(vm, z, (size_t)v.u.i); free(z); return r;
    }
    if (v.t == T_STREAM) v = stream_materialize(vm, v);
    if (v.t == T_ARR) {
        int L = v.u.a->n; unsigned char *z = (unsigned char *)malloc((size_t)L + 1);
        for (int i = 0; i < L; i++) {
            Value x = arr_at(v.u.a, i);
            if (x.t != T_INT || x.u.i < 0 || x.u.i > 255) {
                char t[40]; if (x.t == T_INT) snprintf(t, sizeof t, "%lld", (long long)x.u.i); else snprintf(t, sizeof t, "%s", type_of(x));
                free(z); rt(vm, 0, "bytes([...]): item %d must be an int in 0..255 (got %s)", i, t);
            }
            z[i] = (unsigned char)x.u.i;
        }
        Value r = bytes_make(vm, z, (size_t)L); free(z); return r;
    }
    rt(vm, 0, "bytes(x): cannot make bytes from %s", type_of(v));
    return V_none();
}
static Value nat_hex_decode(VM *vm, Value *a, int n) {
    if (n != 1 || a[0].t != T_STR) rt(vm, 0, "unhex(text): text must be a string of hex digits (spaces are ignored)");
    const char *s = a[0].u.s->s; int L = a[0].u.s->len; unsigned char *z = (unsigned char *)malloc((size_t)L / 2 + 2); int nd = 0, hi = -1;
    for (int i = 0; i < L; i++) {
        char c = s[i]; if (c == ' ' || c == '\n' || c == '\t' || c == '\r') continue;
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) { free(z); return V_err(vm, "unhex: not a hex digit"); }
        if (hi < 0) hi = d; else { z[nd++] = (unsigned char)(hi * 16 + d); hi = -1; }
    }
    if (hi >= 0) { free(z); return V_err(vm, "unhex: odd number of hex digits"); }
    Value r = bytes_make(vm, z, (size_t)nd); free(z); return r;
}
static Value nat_base64_decode(VM *vm, Value *a, int n) {
    if (n != 1 || a[0].t != T_STR) rt(vm, 0, "unb64(text): text must be a string");
    const char *s = a[0].u.s->s; int L = a[0].u.s->len; unsigned char *z = (unsigned char *)malloc((size_t)L + 3); int nd = 0, bits = 0; unsigned acc = 0, pad = 0;
    for (int i = 0; i < L; i++) {
        char c = s[i]; if (c == ' ' || c == '\n' || c == '\t' || c == '\r') continue;
        if (c == '=') { pad++; continue; }
        if (pad) { free(z); return V_err(vm, "unb64: invalid character"); }
        if (c == '-') c = '+'; else if (c == '_') c = '/';
        const char *p = c ? strchr(B64A, c) : NULL; if (!p) { free(z); return V_err(vm, "unb64: invalid character"); }
        acc = (acc << 6) | (unsigned)(p - B64A); bits += 6;
        if (bits >= 8) { bits -= 8; z[nd++] = (unsigned char)((acc >> bits) & 0xFF); }
    }
    if (pad > 2) { free(z); return V_err(vm, "unb64: invalid character"); }
    Value r = bytes_make(vm, z, (size_t)nd); free(z); return r;
}
static Value nat_bytes_from_int(VM *vm, Value *a, int n) {
    if (n < 2 || n > 3 || a[0].t != T_INT || a[1].t != T_INT || a[1].u.i < 1 || a[1].u.i > 8) rt(vm, 0, "bytes_from_int(value, size[, \"big\"]): value is an int, size is 1..8");
    int big = n == 3 && a[2].t == T_STR && !strcmp(a[2].u.s->s, "big"); int sz = (int)a[1].u.i; uint64_t u = (uint64_t)a[0].u.i; unsigned char z[8];
    for (int i = 0; i < sz; i++) { z[big ? sz - 1 - i : i] = (unsigned char)(u & 255); u >>= 8; }
    return bytes_make(vm, z, (size_t)sz);
}
static Value nat_file_read_bytes(VM *vm, Value *a, int n) {
    Value t = nat_file_read(vm, a, n); if (t.t != T_STR) return t;
    return bytes_make(vm, t.u.s->s, (size_t)t.u.s->len);
}
static Value bytes_concat(VM *vm, Value x, Value y) {
    int L = x.u.s->len + y.u.s->len; unsigned char *z = (unsigned char *)malloc((size_t)L + 1);
    memcpy(z, x.u.s->s, (size_t)x.u.s->len); memcpy(z + x.u.s->len, y.u.s->s, (size_t)y.u.s->len);
    Value r = bytes_make(vm, z, (size_t)L); free(z); return r;
}
static Value bytes_to_arr(VM *vm, Value b) {
    Arr *r = arr_new(vm, b.u.s->len > 0 ? b.u.s->len : 1);
    for (int i = 0; i < b.u.s->len; i++) arr_push(vm, r, V_int((unsigned char)b.u.s->s[i]));
    return V_arr(r);
}
static Value bytes_method(VM *vm, Value recv, Str *name, Value *a, int n, int line, int *found) {
    Str *s = recv.u.s; const unsigned char *b = (const unsigned char *)s->s; int L = s->len; *found = 1;
    const char *m = name->s;
    if (!strcmp(m, "hex")) { SB sb; sb_init(vm, &sb); for (int i = 0; i < L; i++) { char t[3]; snprintf(t, sizeof t, "%02x", b[i]); sb_add(&sb, t, 2); } return V_str(sb_str(&sb)); }
    if (!strcmp(m, "base64")) {
        SB sb; sb_init(vm, &sb);
        for (int i = 0; i < L; i += 3) {
            unsigned v = (unsigned)b[i] << 16 | (i + 1 < L ? (unsigned)b[i + 1] << 8 : 0) | (i + 2 < L ? b[i + 2] : 0);
            char t[4] = { B64A[v >> 18 & 63], B64A[v >> 12 & 63], i + 1 < L ? B64A[v >> 6 & 63] : '=', i + 2 < L ? B64A[v & 63] : '=' };
            sb_add(&sb, t, 4);
        }
        return V_str(sb_str(&sb));
    }
    if (!strcmp(m, "str")) { if (!utf8_strict(b, L)) return V_err(vm, "bytes.str(): the bytes are not valid UTF-8"); return V_str(mkstr(vm, s->s, L)); }
    if (!strcmp(m, "list")) return bytes_to_arr(vm, recv);
    if (!strcmp(m, "copy")) return bytes_make(vm, s->s, (size_t)L);
    if (!strcmp(m, "find")) {
        if (n != 1 || a[0].t != T_BYTES) rt(vm, line, "bytes.find(sub): sub must be bytes");
        if (a[0].u.s->len == 0) return V_int(0);
        const char *p = mem_find(s->s, L, a[0].u.s->s, a[0].u.s->len); return V_int(p ? p - s->s : -1);
    }
    if (!strcmp(m, "uint") || !strcmp(m, "int")) {
        int sg = m[0] == 'i';
        if (n < 2 || n > 3 || a[0].t != T_INT || a[1].t != T_INT || a[1].u.i < 1 || a[1].u.i > 8) rt(vm, line, "bytes.%s(offset, size[, \"big\"]): size is 1..8", m);
        int big = n == 3 && a[2].t == T_STR && !strcmp(a[2].u.s->s, "big"); int sz = (int)a[1].u.i;
        int64_t off = a[0].u.i < 0 ? L + a[0].u.i : a[0].u.i;
        if (off < 0 || off + sz > L) return V_err(vm, "bytes: read is out of range");
        uint64_t u = 0; for (int i = 0; i < sz; i++) u = (u << 8) | b[off + (big ? i : sz - 1 - i)];
        if (sg) { if (sz < 8) { uint64_t sbit = 1ull << (sz * 8 - 1); if (u & sbit) u |= ~((sbit << 1) - 1); } return V_int((int64_t)u); }
        if (sz == 8 && (u >> 63)) return V_err(vm, "bytes.uint: the value does not fit into an int");
        return V_int((int64_t)u);
    }
    *found = 0; return V_none();
}
static const char *const BYTES_METHODS[] = { "base64", "copy", "find", "hex", "int", "list", "str", "uint", NULL };
/* ===== d5_prelude ===== */
/* сгенерировано tools/gen_prelude.sh из lib/prelude.pr — не править вручную */
static const char PRELUDE_SRC[] =
"// Стандартная библиотека Prismflow, написанная на самом Prismflow:\n"
"// один и тот же текст исполняют C-ядро и JS-песочница.\n"
"// После правки запустите tools/gen_prelude.sh (C) и пересоберите песочницу (prism/build.js).\n"
"\n"
"// ---- числа ----\n"
"prod xs = xs.fold(1, (a, b) -> a * b)\n"
"binom n k =\n"
"    is k < 0 or k > n -> 0\n"
"    else -> div(fact(n), fact(k) * fact(n - k))\n"
"bit_count n =\n"
"    bits := 0\n"
"    m := n\n"
"    range(64):: _i\n"
"        is m <= 0 -> stop\n"
"        bits := bits + m % 2\n"
"        m := div(m, 2)\n"
"    bits\n"
"isqrt n =\n"
"    is n < 0 -> error(\"isqrt: negative number\")\n"
"    is n < 2 -> n\n"
"    else ->\n"
"        nr x = div(x + div(n, x), 2)\n"
"        nr.from(10 ** div(#str(n) + 1, 2)).until(x -> x * x <= n).last()\n"
"\n"
"// ---- массивы ----\n"
"a ++ b =\n"
"    t = a.type\n"
"    is t != \"array\" and t != \"stream\" -> error(\"++ joins two arrays, got \" + t)\n"
"    a._cat(b)\n"
"\n"
"// ---- потоки ----\n"
"until s p =\n"
"    done := false\n"
"    chk x =\n"
"        r = not done\n"
"        done := p(x)\n"
"        r\n"
"    s.takew(chk)\n"
"iter f x = f.from(x)\n"
"unfold f seed =\n"
"    st := seed\n"
"    step _k =\n"
"        r = f(st)\n"
"        is r == none -> none\n"
"        else ->\n"
"            st := r[1]\n"
"            r[0]\n"
"    step.from(0).skip(1).takew(x -> x != none)\n"
"\n"
"// ---- поиск в отсортированном массиве ----\n"
"slot xs x =\n"
"    lo := 0\n"
"    hi := #xs\n"
"    range(64):: _i\n"
"        is lo >= hi -> stop\n"
"        mid = div(lo + hi, 2)\n"
"        is xs[mid] < x -> lo := mid + 1\n"
"        else -> hi := mid\n"
"    lo\n"
"slot_after xs x =\n"
"    lo := 0\n"
"    hi := #xs\n"
"    range(64):: _i\n"
"        is lo >= hi -> stop\n"
"        mid = div(lo + hi, 2)\n"
"        is x < xs[mid] -> hi := mid\n"
"        else -> lo := mid + 1\n"
"    lo\n"
"partition_point xs p =\n"
"    lo := 0\n"
"    hi := #xs\n"
"    range(64):: _i\n"
"        is lo >= hi -> stop\n"
"        mid = div(lo + hi, 2)\n"
"        is p(xs[mid]) -> lo := mid + 1\n"
"        else -> hi := mid\n"
"    lo\n"
"\n"
"// ---- куча (минимальная; элементы сравниваются как числа, строки или массивы) ----\n"
"hpush h x =\n"
"    h += x\n"
"    i := #h - 1\n"
"    range(64):: _k\n"
"        is i <= 0 -> stop\n"
"        par = div(i - 1, 2)\n"
"        is h[i] < h[par] ->\n"
"            h[i], h[par] := h[par], h[i]\n"
"            i := par\n"
"        else -> stop\n"
"    none\n"
"hpeek h = is #h == 0 -> error(\"hpeek: heap is empty\") else -> h[0]\n"
"hpop h =\n"
"    is #h == 0 -> error(\"hpop: heap is empty\")\n"
"    else ->\n"
"        top = h[0]\n"
"        tail = h.pop()\n"
"        is #h > 0 ->\n"
"            h[0] := tail\n"
"            i := 0\n"
"            range(64):: _k\n"
"                l = 2 * i + 1\n"
"                is l >= #h -> stop\n"
"                r = l + 1\n"
"                c = is r < #h and h[r] < h[l] -> r else -> l\n"
"                is h[c] < h[i] ->\n"
"                    h[c], h[i] := h[i], h[c]\n"
"                    i := c\n"
"                else -> stop\n"
"        top\n"
"\n"
"// ---- массивы ----\n"
"flip m = is #m == 0 -> [] else -> range(#m[0]).map(j -> m.map(r -> r[j]).list()).list()\n"
"rot xs k =\n"
"    n = #xs\n"
"    is n == 0 -> xs\n"
"    else ->\n"
"        s = k % n\n"
"        [...xs[s..n], ...xs[0..s]]\n"
"\n"
"// ---- комбинаторика (результат — массив массивов) ----\n"
"cross xs ys = xs.map(x -> ys.map(y -> [x, y]).list()).flat().list()\n"
"pick xs k =\n"
"    is k == 0 -> [[]]\n"
"    is #xs < k -> []\n"
"    else ->\n"
"        head = xs[0]\n"
"        tl = xs[1..#xs]\n"
"        with_head = pick(tl, k - 1).map(c -> [head, ...c]).list()\n"
"        [...with_head, ...pick(tl, k)]\n"
"_perm_at xs i = ords([...xs[0..i], ...xs[i + 1..#xs]]).map(p -> [xs[i], ...p]).list()\n"
"ords xs =\n"
"    is #xs <= 1 -> [xs]\n"
"    else -> range(#xs).map(i -> _perm_at(xs, i)).flat().list()\n"
"\n"
"// ---- массивы: удобные имена и случайность ----\n"
"drop xs n = xs.skip(n)\n"
"flatten xs = xs.fmap(x -> is type(x) == \"array\" -> flatten(x) else -> [x]).list()\n"
"_freq(xs, f: none) =\n"
"    r := [:]\n"
"    xs:: x ->\n"
"        k = str(is f == none -> x else -> f(x))\n"
"        r[k] := (is r.has(k) -> r[k] + 1 else -> 1)\n"
"    r\n"
"shuf xs =\n"
"    r := xs.copy()\n"
"    range(#r - 1, 0, -1):: i ->\n"
"        j = int(rand() * (i + 1))\n"
"        r[i], r[j] := r[j], r[i]\n"
"    r\n"
"draw(xs, n: none) =\n"
"    is #xs == 0 -> error(\"draw: empty array\")\n"
"    is n == none -> xs[int(rand() * #xs)]\n"
"    else -> shuf(xs).take(n).list()\n"
"\n"
"// ---- 0.20: стадии, разбор текста, группировка, ошибки, пути, сетки ----\n"
"pairs xs = xs.wnds(2)\n"
"dedup xs =\n"
"    r := []\n"
"    xs:: x ->\n"
"        is #r == 0 or r[#r - 1] != x ->\n"
"            r += x\n"
"    r\n"
"runs xs =\n"
"    r := []\n"
"    cur := []\n"
"    xs:: x ->\n"
"        is #cur > 0 and cur[0] != x ->\n"
"            r += cur\n"
"            cur := []\n"
"        cur += x\n"
"    is #cur > 0 ->\n"
"        r += cur\n"
"    r\n"
"tally xs =\n"
"    r := [:]\n"
"    xs:: x ->\n"
"        r[x] := (is r.has(x) -> r[x] + 1 else -> 1)\n"
"    r\n"
"index_by xs f =\n"
"    r := [:]\n"
"    xs:: x ->\n"
"        r[f(x)] := x\n"
"    r\n"
"top xs k f =\n"
"    key = (is f == none -> (x -> x) else -> f)\n"
"    xs.sort(key, desc).take(k).list()\n"
"at_max xs f =\n"
"    key = (is f == none -> (x -> x) else -> f)\n"
"    m = xs.enum().max(p -> key(p[1]))\n"
"    is m == none -> none else -> m[0]\n"
"at_min xs f =\n"
"    key = (is f == none -> (x -> x) else -> f)\n"
"    m = xs.enum().min(p -> key(p[1]))\n"
"    is m == none -> none else -> m[0]\n"
"nums s = s.re_all(\"-?\\\\d+\").map(m -> int(m.text)).list()\n"
"_re_esc s = s.chars().map(c -> (is \"\\\\.^$|()[]{}*+?\".has(c) -> \"\\\\\" + c else -> c)).join(\"\")\n"
"parse s tpl =\n"
"    names = tpl.re_all(\"\\\\{[A-Za-z_0-9]+\\\\}\").map(m -> m.text[1..#m.text - 1]).list()\n"
"    lits = tpl.re_split(\"\\\\{[A-Za-z_0-9]+\\\\}\").map(_re_esc).list()\n"
"    pat := \"^\"\n"
"    range(#lits):: i ->\n"
"        pat := pat + lits[i] + (is i < #names -> \"(.+?)\" else -> \"\")\n"
"    m = s.re_find(pat + \"$\")\n"
"    is m == none -> none\n"
"    else ->\n"
"        r := [:]\n"
"        range(#names):: i ->\n"
"            g = m.groups[i]\n"
"            r[names[i]] := (is g.re_full(\"-?\\\\d+\") -> int(g) else -> g)\n"
"        r\n"
"ok xs = xs.keep(x -> type(x) != \"error\")\n"
"errors xs = xs.keep(x -> type(x) == \"error\")\n"
"_or x d =\n"
"    is type(x) == \"error\" -> d\n"
"    is type(x) == \"array\" or type(x) == \"stream\" -> x.map(v -> (is type(v) == \"error\" -> d else -> v))\n"
"    else -> x\n"
"at x path =\n"
"    cur := x\n"
"    path:: k ->\n"
"        is type(cur) == \"object\" ->\n"
"            is type(k) != \"string\" and type(k) != \"int\" -> return none\n"
"        else ->\n"
"            is (type(cur) != \"array\" and type(cur) != \"string\") or type(k) != \"int\" -> return none\n"
"            is k >= #cur or k < -#cur -> return none\n"
"        cur := cur[k]\n"
"    cur\n"
"set x path v =\n"
"    is #path == 0 -> v\n"
"    else ->\n"
"        r := x.dcopy()\n"
"        cur := r\n"
"        range(#path - 1):: i ->\n"
"            assert(at(cur, [path[i]]) != none, `set: path {path} does not exist (no {path[i]})`)\n"
"            cur := cur[path[i]]\n"
"        cur[path[#path - 1]] := v\n"
"        r\n"
"upd x path f = set(x, path, f(at(x, path)))\n"
"_walk_paths x pre r =\n"
"    is type(x) == \"array\" ->\n"
"        range(#x):: i -> _walk_paths(x[i], [...pre, i], r)\n"
"    is type(x) == \"object\" ->\n"
"        x.keys():: k -> _walk_paths(x[k], [...pre, k], r)\n"
"    else ->\n"
"        r += pre\n"
"paths x =\n"
"    r := []\n"
"    _walk_paths(x, [], r)\n"
"    r\n"
"cells g = range(#g).fmap(r -> range(#g[r]).map(c -> [r, c, g[r][c]]).list()).list()\n"
"find_all g v = cells(g).keep(t -> t[2] == v).map(t -> [t[0], t[1]]).list()\n"
"_inside g q = q[0] >= 0 and q[0] < #g and q[1] >= 0 and q[1] < #g[q[0]]\n"
"near g p = [[-1, 0], [1, 0], [0, -1], [0, 1]].map(d -> [p[0] + d[0], p[1] + d[1]]).keep(q -> _inside(g, q)).list()\n"
"near8 g p = [[-1, -1], [-1, 0], [-1, 1], [0, -1], [0, 1], [1, -1], [1, 0], [1, 1]].map(d -> [p[0] + d[0], p[1] + d[1]]).keep(q -> _inside(g, q)).list()\n"
"walk g p d = range(1, #g + #g[0] + 1).map(k -> [p[0] + d[0] * k, p[1] + d[1] * k]).takew(q -> _inside(g, q)).list()\n"
"dist a b = a.zip(b).map(t -> abs(t[0] - t[1])).sum()\n"
"\n"
"// ---- тесты: test \"имя\": блок; запуск — prismflow --test file.pr ----\n"
"_test_stats := [ok: 0, bad: 0]\n"
"__test name f =\n"
"    is system.testing ->\n"
"        failed := none\n"
"        f:().on_error(e -> failed := e.message)\n"
"        is failed == none ->\n"
"            _test_stats.ok += 1\n"
"            putln(`ok    {name}`)\n"
"        else ->\n"
"            _test_stats.bad += 1\n"
"            putln(`FAIL  {name}: {failed}`)\n"
"_test_report x =\n"
"    total = _test_stats.ok + _test_stats.bad\n"
"    putln(`{total} tests: {_test_stats.ok} passed, {_test_stats.bad} failed`)\n"
"    assert(_test_stats.bad == 0, `{_test_stats.bad} of {total} tests failed`)\n"
;
/* ===== e4_native ===== */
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
/* ===== e_builtins ===== */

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
/* ===== e3_server ===== */
/* ---------------------------------------------------------------- HTTP-сервер и WebSocket */
/* http.listen(порт)::req — поток запросов; req.reply(...) отвечает; req.accept() переводит запрос в WebSocket.
   Один поток исполнения: обработчики идут по очереди, а чтение запросов и WebSocket-кадров ведёт цикл poll(),
   так что медленный клиент не задерживает остальных. По умолчанию выключено: хост включает prism_set_server(vm, 1)
   (CLI: --serve). TLS здесь нет — ставьте обратный прокси (nginx, Caddy). */

#if defined(__unix__) || defined(__APPLE__) || defined(__ANDROID__)
#define HAVE_SRV 1
#include <sys/socket.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <fcntl.h>
#include <signal.h>
#include <strings.h>
#else
#define HAVE_SRV 0
#endif

static int srv_is_stream(Value v) { return v.t == T_STREAM && v.u.sm->kind == SK_SERVE; }
#if HAVE_SRV
#define SRV_MAXCONN 256
#define SRV_HDRMAX 65536
typedef struct SConn {
    int fd, id, st;                 /* st: 0 свободна, 1 читает запрос, 2 запрос у обработчика, 3 WebSocket */
    char *buf; size_t len, cap;
    double t0, last, lastping;      /* мс: начало запроса, последняя активность, последний ping */
    char ip[48];
    int sent100, head, closing, closecode;
    char *path;                     /* путь запроса (для событий WebSocket) */
    char *wskey;                    /* Sec-WebSocket-Key, если это запрос на апгрейд */
    char *msg; size_t mlen, mcap; int mop;   /* сборка фрагментированного сообщения */
    char *creason; char method[16];
} SConn;
typedef struct SPend { Task *t; int id; } SPend;
typedef struct Srv {
    int lfd, port, nextid, cur, replied, rr;
    int conc, serve_mode, npend, cappend; struct SPend *pend;   /* conc: async-обработчик, запросы обрабатываются одновременно */
    size_t max_body; int timeout, cors, debug, logreq, maxconn, quiet;
    char host[64];
    SConn c[SRV_MAXCONN];
} Srv;

static double srv_now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6; }

static const char *srv_reason(int st) {
    switch (st) {
        case 100: return "Continue"; case 101: return "Switching Protocols";
        case 200: return "OK"; case 201: return "Created"; case 202: return "Accepted"; case 204: return "No Content"; case 206: return "Partial Content";
        case 301: return "Moved Permanently"; case 302: return "Found"; case 303: return "See Other"; case 304: return "Not Modified"; case 307: return "Temporary Redirect"; case 308: return "Permanent Redirect";
        case 400: return "Bad Request"; case 401: return "Unauthorized"; case 403: return "Forbidden"; case 404: return "Not Found"; case 405: return "Method Not Allowed";
        case 408: return "Request Timeout"; case 409: return "Conflict"; case 410: return "Gone"; case 411: return "Length Required"; case 413: return "Payload Too Large";
        case 414: return "URI Too Long"; case 415: return "Unsupported Media Type"; case 422: return "Unprocessable Entity"; case 426: return "Upgrade Required"; case 429: return "Too Many Requests";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error"; case 501: return "Not Implemented"; case 502: return "Bad Gateway"; case 503: return "Service Unavailable"; case 505: return "HTTP Version Not Supported";
        default: return st >= 500 ? "Server Error" : st >= 400 ? "Client Error" : st >= 300 ? "Redirect" : st >= 200 ? "OK" : "Status";
    }
}

/* ---------- SHA-1 и base64 (для рукопожатия WebSocket) ---------- */
static void sha1(const unsigned char *d, size_t n, unsigned char out[20]) {
    uint32_t h0 = 0x67452301, h1 = 0xEFCDAB89, h2 = 0x98BADCFE, h3 = 0x10325476, h4 = 0xC3D2E1F0;
    size_t total = ((n + 8) / 64 + 1) * 64;
    unsigned char *m = (unsigned char *)calloc(total, 1); if (!m) { memset(out, 0, 20); return; }
    memcpy(m, d, n); m[n] = 0x80;
    uint64_t bits = (uint64_t)n * 8; for (int i = 0; i < 8; i++) m[total - 1 - (size_t)i] = (unsigned char)(bits >> (8 * i));
    for (size_t off = 0; off < total; off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) w[i] = ((uint32_t)m[off + (size_t)i * 4] << 24) | ((uint32_t)m[off + (size_t)i * 4 + 1] << 16) | ((uint32_t)m[off + (size_t)i * 4 + 2] << 8) | m[off + (size_t)i * 4 + 3];
        for (int i = 16; i < 80; i++) { uint32_t x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16]; w[i] = (x << 1) | (x >> 31); }
        uint32_t a = h0, b = h1, c = h2, dd = h3, e = h4;
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & dd); k = 0x5A827999; } else if (i < 40) { f = b ^ c ^ dd; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & dd) | (c & dd); k = 0x8F1BBCDC; } else { f = b ^ c ^ dd; k = 0xCA62C1D6; }
            uint32_t t = ((a << 5) | (a >> 27)) + f + e + k + w[i];
            e = dd; dd = c; c = (b << 30) | (b >> 2); b = a; a = t;
        }
        h0 += a; h1 += b; h2 += c; h3 += dd; h4 += e;
    }
    free(m);
    uint32_t hs[5] = { h0, h1, h2, h3, h4 };
    for (int i = 0; i < 5; i++) { out[i * 4] = (unsigned char)(hs[i] >> 24); out[i * 4 + 1] = (unsigned char)(hs[i] >> 16); out[i * 4 + 2] = (unsigned char)(hs[i] >> 8); out[i * 4 + 3] = (unsigned char)hs[i]; }
}
static void b64enc(const unsigned char *d, size_t n, char *out) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)d[i] << 16 | (i + 1 < n ? (uint32_t)d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
        out[o++] = T[(v >> 18) & 63]; out[o++] = T[(v >> 12) & 63];
        out[o++] = i + 1 < n ? T[(v >> 6) & 63] : '='; out[o++] = i + 2 < n ? T[v & 63] : '=';
    }
    out[o] = 0;
}
static int utf8_ok(const unsigned char *s, size_t n) {
    for (size_t i = 0; i < n;) {
        unsigned char c = s[i];
        if (c < 0x80) { i++; continue; }
        int k = c >= 0xF0 && c <= 0xF4 ? 3 : c >= 0xE0 ? 2 : c >= 0xC2 && c < 0xE0 ? 1 : -1;
        if (k < 0 || i + (size_t)k >= n) return 0;
        for (int j = 1; j <= k; j++) if ((s[i + (size_t)j] & 0xC0) != 0x80) return 0;
        if (c == 0xE0 && s[i + 1] < 0xA0) return 0;
        if (c == 0xED && s[i + 1] >= 0xA0) return 0;
        if (c == 0xF0 && s[i + 1] < 0x90) return 0;
        if (c == 0xF4 && s[i + 1] >= 0x90) return 0;
        i += (size_t)k + 1;
    }
    return 1;
}

/* ---------- сокеты ---------- */
static int srv_wait(int fd, int events, int ms) {
    struct pollfd p; p.fd = fd; p.events = (short)events; p.revents = 0;
    for (;;) { int r = poll(&p, 1, ms); if (r < 0 && errno == EINTR) continue; return r; }
}
static int srv_write(int fd, const char *d, size_t n, int ms) {   /* 1 — записано, 0 — ошибка/таймаут */
    size_t off = 0;
    while (off < n) {
        ssize_t k = send(fd, d + off, n - off,
#ifdef MSG_NOSIGNAL
            MSG_NOSIGNAL
#else
            0
#endif
        );
        if (k > 0) { off += (size_t)k; continue; }
        if (k < 0 && errno == EINTR) continue;
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) { if (srv_wait(fd, POLLOUT, ms) <= 0) return 0; continue; }
        return 0;
    }
    return 1;
}
static void srv_free_conn(SConn *c) {
    if (c->fd >= 0) close(c->fd);
    free(c->buf); free(c->path); free(c->wskey); free(c->msg); free(c->creason);
    memset(c, 0, sizeof *c); c->fd = -1;
}
static void srv_drop(Srv *s, int i) { SConn *c = &s->c[i]; srv_free_conn(c); if (s->cur == i) s->cur = -1; }

/* ---------- разбор запроса ---------- */
typedef struct HReq { char method[20]; char *target; int minor; char *hdr; size_t hlen; char *body; size_t blen; int upgrade; } HReq;
static void hreq_free(HReq *r) { free(r->target); free(r->hdr); free(r->body); memset(r, 0, sizeof *r); }
static int ci_eq(const char *a, size_t al, const char *b) { size_t bl = strlen(b); if (al != bl) return 0; for (size_t i = 0; i < al; i++) if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0; return 1; }
/* заголовок по имени из блока "Name: value\r\n..." — указатель на значение и длина; 0 если нет */
static int hdr_find(const char *h, size_t hn, const char *name, const char **v, size_t *vl) {
    size_t nl = strlen(name), i = 0;
    while (i < hn) {
        size_t e = i; while (e < hn && h[e] != '\n') e++;
        size_t le = e; if (le > i && h[le - 1] == '\r') le--;
        if (le - i > nl && h[i + nl] == ':' && ci_eq(h + i, nl, name)) {
            size_t b = i + nl + 1; while (b < le && (h[b] == ' ' || h[b] == '\t')) b++;
            size_t en = le; while (en > b && (h[en - 1] == ' ' || h[en - 1] == '\t')) en--;
            *v = h + b; *vl = en - b; return 1;
        }
        i = e + 1;
    }
    return 0;
}
/* 0 — нужно больше данных, 1 — запрос готов, -N — ответить ошибкой N и закрыть */
static int srv_parse(Srv *s, SConn *c, HReq *r) {
    char *b = c->buf; size_t n = c->len, he = 0; int found = 0;
    for (size_t i = 0; i + 3 < n; i++) if (b[i] == '\r' && b[i + 1] == '\n' && b[i + 2] == '\r' && b[i + 3] == '\n') { he = i; found = 1; break; }
    if (!found) return n > SRV_HDRMAX ? -431 : 0;
    if (he > SRV_HDRMAX) return -431;
    size_t le = 0; while (le < he && b[le] != '\r') le++;
    /* строка запроса: METHOD SP target SP HTTP/1.x */
    size_t p1 = 0; while (p1 < le && b[p1] != ' ') p1++;
    if (p1 == 0 || p1 >= 16 || p1 >= le) return -400;
    for (size_t i = 0; i < p1; i++) if (!isupper((unsigned char)b[i])) return -400;
    memcpy(r->method, b, p1); r->method[p1] = 0;
    size_t t0 = p1 + 1, t1 = t0; while (t1 < le && b[t1] != ' ') t1++;
    if (t1 >= le || t1 == t0) return -400;
    if (t1 - t0 > 8192) return -414;
    if (le - t1 - 1 != 8 || memcmp(b + t1 + 1, "HTTP/1.", 7) != 0 || (b[le - 1] != '0' && b[le - 1] != '1')) return -505;
    r->minor = b[le - 1] - '0';
    r->target = (char *)malloc(t1 - t0 + 1); if (!r->target) return -500;
    memcpy(r->target, b + t0, t1 - t0); r->target[t1 - t0] = 0;
    for (size_t i = 0; r->target[i]; i++) if ((unsigned char)r->target[i] < 0x20 || r->target[i] == 0x7f) return -400;
    if (r->target[0] != '/' && strcmp(r->target, "*") != 0) {   /* absolute-form: http://host/path */
        char *q = strstr(r->target, "://");
        if (!q) return -400;
        char *sl = strchr(q + 3, '/'); if (!sl) return -400;
        memmove(r->target, sl, strlen(sl) + 1);
    }
    size_t hs = le + 2 <= he ? le + 2 : he;
    r->hlen = he > hs ? he - hs : 0;
    r->hdr = (char *)malloc(r->hlen + 1); if (!r->hdr) return -500;
    memcpy(r->hdr, b + hs, r->hlen); r->hdr[r->hlen] = 0;
    /* проверка строк заголовков */
    for (size_t i = 0; i < r->hlen;) {
        size_t e = i; while (e < r->hlen && r->hdr[e] != '\n') e++;
        size_t ee = e; if (ee > i && r->hdr[ee - 1] == '\r') ee--;
        if (ee > i) { const char *col = (const char *)memchr(r->hdr + i, ':', ee - i); if (!col || col == r->hdr + i || r->hdr[i] == ' ' || r->hdr[i] == '\t') return -400; }
        i = e + 1;
    }
    const char *v; size_t vl;
    int chunked = 0; size_t cl = 0; int hascl = 0;
    if (hdr_find(r->hdr, r->hlen, "transfer-encoding", &v, &vl)) { if (ci_eq(v, vl, "chunked")) chunked = 1; else return -501; }
    if (hdr_find(r->hdr, r->hlen, "content-length", &v, &vl)) {
        if (chunked || vl == 0 || vl > 12) return -400;
        for (size_t i = 0; i < vl; i++) { if (!isdigit((unsigned char)v[i])) return -400; cl = cl * 10 + (size_t)(v[i] - '0'); }
        hascl = 1;
    }
    size_t bs = he + 4;
    if (hascl) {
        if (cl > s->max_body) return -413;
        if (n - bs < cl) {
            if (!c->sent100 && hdr_find(r->hdr, r->hlen, "expect", &v, &vl) && ci_eq(v, vl, "100-continue")) { c->sent100 = 1; srv_write(c->fd, "HTTP/1.1 100 Continue\r\n\r\n", 25, 2000); }
            return 0;
        }
        r->body = (char *)malloc(cl + 1); if (!r->body) return -500;
        memcpy(r->body, b + bs, cl); r->body[cl] = 0; r->blen = cl;
    } else if (chunked) {
        size_t pos = bs, cap = 256, bl = 0; char *out = (char *)malloc(cap); if (!out) return -500;
        for (;;) {
            size_t e = pos; while (e + 1 < n && !(b[e] == '\r' && b[e + 1] == '\n')) e++;
            if (e + 1 >= n) { free(out); if (!c->sent100 && hdr_find(r->hdr, r->hlen, "expect", &v, &vl) && ci_eq(v, vl, "100-continue")) { c->sent100 = 1; srv_write(c->fd, "HTTP/1.1 100 Continue\r\n\r\n", 25, 2000); } return n > s->max_body + SRV_HDRMAX + 4096 ? -413 : 0; }
            size_t sz = 0; int nd = 0; size_t q = pos;
            for (; q < e && b[q] != ';'; q++) { int h = isdigit((unsigned char)b[q]) ? b[q] - '0' : (b[q] >= 'a' && b[q] <= 'f') ? b[q] - 'a' + 10 : (b[q] >= 'A' && b[q] <= 'F') ? b[q] - 'A' + 10 : -1; if (h < 0) { free(out); return -400; } sz = sz * 16 + (size_t)h; nd++; if (nd > 10) { free(out); return -413; } }
            if (!nd) { free(out); return -400; }
            pos = e + 2;
            if (sz == 0) {   /* трейлеры до пустой строки */
                for (;;) {
                    size_t e2 = pos; while (e2 + 1 < n && !(b[e2] == '\r' && b[e2 + 1] == '\n')) e2++;
                    if (e2 + 1 >= n) { free(out); return 0; }
                    int empty = e2 == pos; pos = e2 + 2;
                    if (empty) break;
                }
                break;
            }
            if (bl + sz > s->max_body) { free(out); return -413; }
            if (pos + sz + 2 > n) { free(out); return 0; }
            if (bl + sz + 1 > cap) { while (bl + sz + 1 > cap) cap *= 2; char *no = (char *)realloc(out, cap); if (!no) { free(out); return -500; } out = no; }
            memcpy(out + bl, b + pos, sz); bl += sz; pos += sz;
            if (b[pos] != '\r' || b[pos + 1] != '\n') { free(out); return -400; }
            pos += 2;
        }
        out[bl] = 0; r->body = out; r->blen = bl;
    } else { r->body = (char *)calloc(1, 1); r->blen = 0; if (!r->body) return -500; }
    if (hdr_find(r->hdr, r->hlen, "upgrade", &v, &vl) && ci_eq(v, vl, "websocket")) r->upgrade = 1;
    return 1;
}

/* ---------- значения запроса ---------- */
static int hexv(int ch) { return isdigit(ch) ? ch - '0' : (ch >= 'a' && ch <= 'f') ? ch - 'a' + 10 : (ch >= 'A' && ch <= 'F') ? ch - 'A' + 10 : -1; }
static Str *url_dec(VM *vm, const char *s, size_t n, int plus) {
    SB sb; sb_init(vm, &sb);
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '%' && i + 2 < n && hexv((unsigned char)s[i + 1]) >= 0 && hexv((unsigned char)s[i + 2]) >= 0) { sb_c(&sb, (char)(hexv((unsigned char)s[i + 1]) * 16 + hexv((unsigned char)s[i + 2]))); i += 2; }
        else if (plus && s[i] == '+') sb_c(&sb, ' ');
        else sb_c(&sb, s[i]);
    }
    return sb_str(&sb);
}
static void parse_pairs(VM *vm, Obj *o, const char *s, size_t n, char sep, int plus, int trim) {   /* a=1&b=2 -> [a: "1", b: "2"] */
    size_t i = 0;
    while (i < n) {
        size_t e = i; while (e < n && s[e] != sep) e++;
        size_t a = i, b = e; if (trim) { while (a < b && s[a] == ' ') a++; }
        const char *eq = (const char *)memchr(s + a, '=', b - a);
        if (b > a) {
            size_t kl = eq ? (size_t)(eq - (s + a)) : b - a;
            Str *k = url_dec(vm, s + a, kl, plus);
            Str *v = eq ? url_dec(vm, eq + 1, b - a - kl - 1, plus) : S(vm, "");
            if (k->len > 0) obj_set(vm, o, intern(vm, k->s, k->len), V_str(v));
        }
        i = e + 1;
    }
}
static Obj *hdr_obj(VM *vm, const char *h, size_t hn) {   /* имена в нижнем регистре, '-' -> '_'; повторы склеиваются через ", " */
    Obj *o = obj_new(vm);
    for (size_t i = 0; i < hn;) {
        size_t e = i; while (e < hn && h[e] != '\n') e++;
        size_t le = e; if (le > i && h[le - 1] == '\r') le--;
        const char *col = le > i ? (const char *)memchr(h + i, ':', le - i) : NULL;
        if (col) {
            char nm[200]; size_t nl = (size_t)(col - (h + i)); if (nl > 199) nl = 199;
            for (size_t q = 0; q < nl; q++) { char ch = h[i + q]; nm[q] = (char)((ch >= 'A' && ch <= 'Z') ? ch + 32 : (ch == '-' ? '_' : ch)); }
            nm[nl] = 0;
            const char *v = col + 1; while (v < h + le && (*v == ' ' || *v == '\t')) v++;
            size_t vl = (size_t)(h + le - v); while (vl > 0 && (v[vl - 1] == ' ' || v[vl - 1] == '\t')) vl--;
            Str *k = intern(vm, nm, (int)nl); int ix = obj_find(o, k);
            if (ix >= 0 && o->v[ix].t == T_STR) { SB sb; sb_init(vm, &sb); sb_add(&sb, o->v[ix].u.s->s, o->v[ix].u.s->len); sb_cs(&sb, strcmp(nm, "cookie") == 0 ? "; " : ", "); sb_add(&sb, v, (int)vl); obj_set(vm, o, k, V_str(sb_str(&sb))); }
            else obj_set(vm, o, k, V_str(mkstr(vm, v, (int)vl)));
        }
        i = e + 1;
    }
    return o;
}
static Value srv_make_req(VM *vm, Srv *s, SConn *c, HReq *r) {
    Obj *o = obj_new(vm); o->type = vm->srv_td[0];
    obj_set(vm, o, S(vm, "kind"), V_str(S(vm, "http")));
    obj_set(vm, o, S(vm, "id"), V_int(c->id));
    obj_set(vm, o, S(vm, "method"), V_str(cstr(vm, r->method)));
    const char *q = strchr(r->target, '?');
    size_t pl = q ? (size_t)(q - r->target) : strlen(r->target);
    obj_set(vm, o, S(vm, "path"), V_str(url_dec(vm, r->target, pl, 0)));
    obj_set(vm, o, S(vm, "url"), V_str(cstr(vm, r->target)));
    Obj *qo = obj_new(vm); if (q) parse_pairs(vm, qo, q + 1, strlen(q + 1), '&', 1, 0);
    obj_set(vm, o, S(vm, "query"), V_obj(qo));
    Obj *ho = hdr_obj(vm, r->hdr, r->hlen);
    obj_set(vm, o, S(vm, "headers"), V_obj(ho));
    Obj *co = obj_new(vm); { int ix = obj_find(ho, S(vm, "cookie")); if (ix >= 0 && ho->v[ix].t == T_STR) parse_pairs(vm, co, ho->v[ix].u.s->s, (size_t)ho->v[ix].u.s->len, ';', 0, 1); }
    obj_set(vm, o, S(vm, "cookies"), V_obj(co));
    obj_set(vm, o, S(vm, "body"), V_str(mkstr(vm, r->body ? r->body : "", (int)r->blen)));
    Obj *fo = obj_new(vm);
    { const char *v; size_t vl; if (hdr_find(r->hdr, r->hlen, "content-type", &v, &vl) && vl >= 33 && ci_eq(v, 33, "application/x-www-form-urlencoded")) parse_pairs(vm, fo, r->body, r->blen, '&', 1, 0); }
    obj_set(vm, o, S(vm, "form"), V_obj(fo));
    obj_set(vm, o, S(vm, "ip"), V_str(cstr(vm, c->ip)));
    obj_set(vm, o, S(vm, "version"), V_str(S(vm, r->minor ? "1.1" : "1.0")));
    obj_set(vm, o, S(vm, "ws"), V_bool(r->upgrade && c->wskey != NULL));
    (void)s;
    return V_obj(o);
}

/* ---------- ответ ---------- */
static int srv_respond(Srv *s, SConn *c, int status, const char *hdrs, const char *body, size_t blen, int head) {
    char top[512];
    int k = snprintf(top, sizeof top, "HTTP/1.1 %d %s\r\nServer: Prismflow\r\nConnection: close\r\nContent-Length: %zu\r\n", status, srv_reason(status), blen);
    size_t hl = hdrs ? strlen(hdrs) : 0, cors = s->cors ? 128 : 0;
    char *m = (char *)malloc((size_t)k + hl + cors + 4 + (head ? 0 : blen));
    if (!m) return 0;
    size_t o = 0; memcpy(m, top, (size_t)k); o = (size_t)k;
    if (hl) { memcpy(m + o, hdrs, hl); o += hl; }
    if (s->cors) { const char *cx = "Access-Control-Allow-Origin: *\r\n"; memcpy(m + o, cx, strlen(cx)); o += strlen(cx); }
    memcpy(m + o, "\r\n", 2); o += 2;
    if (!head && blen) { memcpy(m + o, body, blen); o += blen; }
    int ok = srv_write(c->fd, m, o, 10000);
    free(m);
    return ok;
}
static void srv_error_close(Srv *s, SConn *c, int status) {
    char body[96]; int bl = snprintf(body, sizeof body, "%d %s\n", status, srv_reason(status));
    srv_respond(s, c, status, "Content-Type: text/plain; charset=utf-8\r\n", body, (size_t)bl, 0);
}

/* ---------- WebSocket: кадры ---------- */
static int ws_frame(Srv *s, SConn *c, int op, const char *d, size_t n) {
    (void)s;
    unsigned char hd[10]; size_t hn = 0; hd[hn++] = (unsigned char)(0x80 | op);
    if (n < 126) hd[hn++] = (unsigned char)n; else if (n < 65536) { hd[hn++] = 126; hd[hn++] = (unsigned char)(n >> 8); hd[hn++] = (unsigned char)n; }
    else { hd[hn++] = 127; for (int i = 7; i >= 0; i--) hd[hn++] = (unsigned char)((uint64_t)n >> (8 * i)); }
    char *m = (char *)malloc(hn + n); if (!m) return 0;
    memcpy(m, hd, hn); if (n) memcpy(m + hn, d, n);
    int ok = srv_write(c->fd, m, hn + n, 10000); free(m); return ok;
}
static void ws_mark_close(SConn *c, int code, const char *reason, size_t rl) {
    if (c->closing) return;
    c->closing = 1; c->closecode = code;
    free(c->creason); c->creason = (char *)malloc(rl + 1); if (c->creason) { memcpy(c->creason, reason, rl); c->creason[rl] = 0; }
}
/* 1 — событие готово (message / close), 0 — нужно ещё данных */
static int ws_event(VM *vm, Srv *s, int slot, Value *out) {
    SConn *c = &s->c[slot];
    Value r = V_none();
    for (;;) {
        if (c->closing) {
            Obj *o = obj_new(vm); o->type = vm->srv_td[1];
            obj_set(vm, o, S(vm, "kind"), V_str(S(vm, "close")));
            obj_set(vm, o, S(vm, "id"), V_int(c->id));
            obj_set(vm, o, S(vm, "path"), V_str(cstr(vm, c->path ? c->path : "")));
            obj_set(vm, o, S(vm, "code"), V_int(c->closecode));
            obj_set(vm, o, S(vm, "reason"), V_str(cstr(vm, c->creason ? c->creason : "")));
            *out = V_obj(o); srv_drop(s, slot); return 1;
        }
        unsigned char *b = (unsigned char *)c->buf; size_t n = c->len;
        if (n < 2) return 0;
        int fin = b[0] & 0x80, op = b[0] & 0x0f, masked = b[1] & 0x80; uint64_t pl = b[1] & 0x7f; size_t hp = 2;
        if (b[0] & 0x70) { ws_frame(s, c, 8, "\x03\xea", 2); ws_mark_close(c, 1002, "reserved bits", 13); continue; }
        if (pl == 126) { if (n < 4) return 0; pl = ((uint64_t)b[2] << 8) | b[3]; hp = 4; }
        else if (pl == 127) { if (n < 10) return 0; pl = 0; for (int i = 0; i < 8; i++) pl = (pl << 8) | b[2 + i]; hp = 10; }
        if (!masked) { ws_frame(s, c, 8, "\x03\xea", 2); ws_mark_close(c, 1002, "unmasked frame", 14); continue; }
        if (pl > s->max_body) { ws_frame(s, c, 8, "\x03\xf1", 2); ws_mark_close(c, 1009, "message too big", 15); continue; }
        if (n < hp + 4 + pl) return 0;
        unsigned char key[4]; memcpy(key, b + hp, 4);
        unsigned char *pd = b + hp + 4; for (uint64_t i = 0; i < pl; i++) pd[i] ^= key[i & 3];
        size_t total = hp + 4 + (size_t)pl;
        if (op >= 8) {   /* управляющие кадры */
            if (!fin || pl > 125) { ws_frame(s, c, 8, "\x03\xea", 2); ws_mark_close(c, 1002, "bad control frame", 17); continue; }
            if (op == 9) ws_frame(s, c, 10, (const char *)pd, (size_t)pl);
            else if (op == 8) {
                int code = pl >= 2 ? (pd[0] << 8) | pd[1] : 1005;
                ws_frame(s, c, 8, (const char *)pd, pl >= 2 ? 2 : 0);
                ws_mark_close(c, code, pl > 2 ? (const char *)pd + 2 : "", pl > 2 ? (size_t)pl - 2 : 0);
            }
            memmove(c->buf, c->buf + total, c->len - total); c->len -= total; continue;
        }
        if (op == 0 ? c->mop == 0 : 0) { ws_frame(s, c, 8, "\x03\xea", 2); ws_mark_close(c, 1002, "unexpected continuation", 23); continue; }
        if (op != 0 && c->mop != 0) { ws_frame(s, c, 8, "\x03\xea", 2); ws_mark_close(c, 1002, "unfinished message", 18); continue; }
        if (op != 0 && op != 1 && op != 2) { ws_frame(s, c, 8, "\x03\xea", 2); ws_mark_close(c, 1002, "bad opcode", 10); continue; }
        if (c->mlen + (size_t)pl > s->max_body) { ws_frame(s, c, 8, "\x03\xf1", 2); ws_mark_close(c, 1009, "message too big", 15); continue; }
        if (c->mlen + (size_t)pl + 1 > c->mcap) { size_t nc = c->mcap ? c->mcap : 256; while (nc < c->mlen + (size_t)pl + 1) nc *= 2; char *nm = (char *)realloc(c->msg, nc); if (!nm) { ws_mark_close(c, 1011, "out of memory", 13); continue; } c->msg = nm; c->mcap = nc; }
        memcpy(c->msg + c->mlen, pd, (size_t)pl); c->mlen += (size_t)pl;
        if (op != 0) c->mop = op;
        memmove(c->buf, c->buf + total, c->len - total); c->len -= total;
        if (!fin) continue;
        int mop = c->mop; c->mop = 0;
        if (mop == 1 && !utf8_ok((const unsigned char *)c->msg, c->mlen)) { c->mlen = 0; ws_frame(s, c, 8, "\x03\xef", 2); ws_mark_close(c, 1007, "invalid UTF-8", 13); continue; }
        Obj *o = obj_new(vm); o->type = vm->srv_td[1];
        obj_set(vm, o, S(vm, "kind"), V_str(S(vm, "message")));
        obj_set(vm, o, S(vm, "id"), V_int(c->id));
        obj_set(vm, o, S(vm, "path"), V_str(cstr(vm, c->path ? c->path : "")));
        obj_set(vm, o, S(vm, "data"), V_str(mkstr(vm, c->msg ? c->msg : "", (int)c->mlen)));
        obj_set(vm, o, S(vm, "binary"), V_bool(mop == 2));
        c->mlen = 0; *out = V_obj(o); (void)r; return 1;
    }
}

/* ---------- слушающий сокет и главный цикл ---------- */
static void srv_close_all(VM *vm) {
    Srv *s = (Srv *)vm->srv; if (!s) return;
    for (int i = 0; i < SRV_MAXCONN; i++) if (s->c[i].fd >= 0 && s->c[i].st) { if (s->c[i].st == 3) ws_frame(s, &s->c[i], 8, "\x03\xe9", 2); srv_free_conn(&s->c[i]); }
    if (s->lfd >= 0) close(s->lfd);
    free(s); vm->srv = NULL;
}
static void srv_autoreply(VM *vm, Srv *s) {   /* обработчик закончил, не ответив */
    (void)vm;
    if (s->conc) { s->cur = -1; return; }
    if (s->cur < 0) return;
    SConn *c = &s->c[s->cur];
    if (c->st == 2 && !s->replied) { srv_error_close(s, c, 500); fprintf(stderr, "[server] the handler finished without replying; sent 500\n"); }
    if (c->st == 2) srv_free_conn(c);
    s->cur = -1;
}
static int srv_accept(Srv *s) {
    for (;;) {
        struct sockaddr_storage ss; socklen_t sl = sizeof ss;
        int fd = accept(s->lfd, (struct sockaddr *)&ss, &sl);
        if (fd < 0) return 0;
        int slot = -1, used = 0;
        for (int i = 0; i < SRV_MAXCONN; i++) { if (s->c[i].st) used++; else if (slot < 0) slot = i; }
        if (slot < 0 || used >= s->maxconn) { const char *m = "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 0\r\n\r\n"; send(fd, m, strlen(m), 0); close(fd); continue; }
        int fl = fcntl(fd, F_GETFL, 0); fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        int one = 1; setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        SConn *c = &s->c[slot]; memset(c, 0, sizeof *c);
        c->fd = fd; c->st = 1; c->id = ++s->nextid; c->t0 = c->last = c->lastping = srv_now();
        c->ip[0] = 0;
        if (ss.ss_family == AF_INET) inet_ntop(AF_INET, &((struct sockaddr_in *)&ss)->sin_addr, c->ip, sizeof c->ip);
        else if (ss.ss_family == AF_INET6) inet_ntop(AF_INET6, &((struct sockaddr_in6 *)&ss)->sin6_addr, c->ip, sizeof c->ip);
        else snprintf(c->ip, sizeof c->ip, "unknown");
    }
}
static void srv_pump(VM *vm, Srv *s, int *pto);
/* следующее событие: запрос, сообщение или закрытие WebSocket. 0 — сервер остановлен */
static int srv_next(VM *vm, Value *out) {
    Srv *s = (Srv *)vm->srv; if (!s) return 0;
    srv_autoreply(vm, s);
    for (;;) {
        double now = srv_now();
        for (int k = 0; k < SRV_MAXCONN; k++) {
            int i = (s->rr + k) % SRV_MAXCONN; SConn *c = &s->c[i];
            if (!c->st) continue;
            if (c->st == 1 && c->len > 0) {
                HReq r; memset(&r, 0, sizeof r);
                int rc = srv_parse(s, c, &r);
                if (rc < 0) { srv_error_close(s, c, -rc); hreq_free(&r); srv_drop(s, i); continue; }
                if (rc == 1) {
                    c->head = strcmp(r.method, "HEAD") == 0; snprintf(c->method, sizeof c->method, "%s", r.method);
                    const char *v; size_t vl;
                    if (s->cors && strcmp(r.method, "OPTIONS") == 0 && hdr_find(r.hdr, r.hlen, "access-control-request-method", &v, &vl)) {
                        srv_respond(s, c, 204, "Access-Control-Allow-Methods: GET, POST, PUT, PATCH, DELETE, OPTIONS\r\nAccess-Control-Allow-Headers: *\r\nAccess-Control-Max-Age: 86400\r\n", "", 0, 0);
                        hreq_free(&r); srv_drop(s, i); continue;
                    }
                    if (r.upgrade && hdr_find(r.hdr, r.hlen, "sec-websocket-key", &v, &vl) && vl > 0 && vl < 64) { c->wskey = (char *)malloc(vl + 1); if (c->wskey) { memcpy(c->wskey, v, vl); c->wskey[vl] = 0; } }
                    c->st = 2; s->cur = i; s->replied = 0; s->rr = i + 1;
                    free(c->path); { const char *q = strchr(r.target, '?'); size_t pl = q ? (size_t)(q - r.target) : strlen(r.target); Str *ps = url_dec(vm, r.target, pl, 0); c->path = (char *)malloc((size_t)ps->len + 1); if (c->path) { memcpy(c->path, ps->s, (size_t)ps->len); c->path[ps->len] = 0; } }
                    *out = srv_make_req(vm, s, c, &r);
                    hreq_free(&r); free(c->buf); c->buf = NULL; c->len = c->cap = 0;
                    return 1;
                }
                hreq_free(&r);
            } else if (c->st == 3) {
                if (c->closing || c->len > 0) { Value ev; if (ws_event(vm, s, i, &ev)) { s->rr = i + 1; *out = ev; return 1; } }
            }
        }
        /* таймауты */
        now = srv_now();
        for (int i = 0; i < SRV_MAXCONN; i++) {
            SConn *c = &s->c[i];
            if (c->st == 1 && now - c->t0 > s->timeout) { if (c->len > 0) srv_error_close(s, c, 408); srv_drop(s, i); }
            else if (c->st == 3 && !c->closing) {
                if (now - c->last > 90000) { ws_frame(s, c, 8, "\x03\xe9", 2); ws_mark_close(c, 1001, "timeout", 7); }
                else if (now - c->lastping > 30000) { if (!ws_frame(s, c, 9, "", 0)) ws_mark_close(c, 1006, "", 0); c->lastping = now; }
            }
        }
        struct pollfd pf[SRV_MAXCONN + 1]; int map[SRV_MAXCONN + 1]; int np = 0;
        pf[np].fd = s->lfd; pf[np].events = POLLIN; pf[np].revents = 0; map[np] = -1; np++;
        for (int i = 0; i < SRV_MAXCONN; i++) { SConn *c = &s->c[i]; if ((c->st == 1 || c->st == 3) && !c->closing) { pf[np].fd = c->fd; pf[np].events = POLLIN; pf[np].revents = 0; map[np] = i; np++; } }
        int anyclosing = 0; for (int i = 0; i < SRV_MAXCONN; i++) if (s->c[i].st == 3 && s->c[i].closing) anyclosing = 1;
        int pto = 500;
        if (s->conc && s->npend) { srv_pump(vm, s, &pto); }
        int rc = anyclosing ? 0 : poll(pf, (nfds_t)np, pto);
        if (rc < 0) { if (errno == EINTR) continue; return 0; }
        for (int q = 0; q < np && rc > 0; q++) {
            if (!pf[q].revents) continue;
            if (map[q] < 0) { srv_accept(s); continue; }
            SConn *c = &s->c[map[q]];
            char tmp[16384];
            for (;;) {
                ssize_t k = recv(c->fd, tmp, sizeof tmp, 0);
                if (k > 0) {
                    size_t lim = (size_t)SRV_HDRMAX + s->max_body + 8192;
                    if (c->len + (size_t)k > lim) { if (c->st == 1) { srv_error_close(s, c, 413); srv_drop(s, map[q]); } else ws_mark_close(c, 1009, "too big", 7); break; }
                    if (c->len + (size_t)k + 1 > c->cap) { size_t nc = c->cap ? c->cap : 1024; while (nc < c->len + (size_t)k + 1) nc *= 2; char *nb = (char *)realloc(c->buf, nc); if (!nb) { srv_drop(s, map[q]); break; } c->buf = nb; c->cap = nc; }
                    memcpy(c->buf + c->len, tmp, (size_t)k); c->len += (size_t)k; c->last = srv_now();
                    if ((size_t)k < sizeof tmp) break;
                    continue;
                }
                if (k == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) { if (c->st == 3) ws_mark_close(c, 1006, "", 0); else srv_drop(s, map[q]); }
                break;
            }
        }
    }
}

/* ---------- запуск ---------- */
static Value srv_start(VM *vm, const char *fn, Value *a, int n) {
    if (!vm->srv_on) return V_err(vm, "server is disabled (run prismflow with --serve, or call prism_set_server)");
    if (vm->wid) rt(vm, vm->curline, "%s cannot be used inside ::par", fn);
    if (vm->srv) return V_err(vm, "server is already running (only one http.listen / http.serve per program)");
    if (n < 1 || a[0].t != T_INT || a[0].u.i < 0 || a[0].u.i > 65535) rt(vm, vm->curline, "%s(port[, options]): port must be an integer 0..65535", fn);
    Obj *op = NULL; if (n >= 2 && a[n - 1].t == T_OBJ) op = a[n - 1].u.o;
    if (n > 2 || (n == 2 && a[1].t != T_OBJ && a[1].t != T_NONE)) rt(vm, vm->curline, "%s(port[, options]): options must be an object like [host: \"0.0.0.0\"]", fn);
    Srv *s = (Srv *)calloc(1, sizeof(Srv)); if (!s) return V_err(vm, "out of memory");
    for (int i = 0; i < SRV_MAXCONN; i++) s->c[i].fd = -1;
    s->lfd = -1; s->cur = -1; s->max_body = 1048576; s->timeout = 10000; s->maxconn = 128; snprintf(s->host, sizeof s->host, "127.0.0.1");
    if (op) for (int i = 0; i < op->n; i++) {
        const char *k = op->k[i]->s; Value v = op->v[i];
        if (!strcmp(k, "host") && v.t == T_STR && v.u.s->len < 63) snprintf(s->host, sizeof s->host, "%.*s", v.u.s->len, v.u.s->s);
        else if (!strcmp(k, "max_body") && v.t == T_INT && v.u.i > 0 && v.u.i < ((int64_t)1 << 31)) s->max_body = (size_t)v.u.i;
        else if (!strcmp(k, "timeout") && v.t == T_INT && v.u.i > 0 && v.u.i < 3600000) s->timeout = (int)v.u.i;
        else if (!strcmp(k, "max_conns") && v.t == T_INT && v.u.i > 0) s->maxconn = v.u.i > SRV_MAXCONN ? SRV_MAXCONN : (int)v.u.i;
        else if (!strcmp(k, "cors") && v.t == T_BOOL) s->cors = v.u.b;
        else if (!strcmp(k, "log") && v.t == T_BOOL) s->logreq = v.u.b;
        else if (!strcmp(k, "debug") && v.t == T_BOOL) s->debug = v.u.b;
        else if (!strcmp(k, "quiet") && v.t == T_BOOL) s->quiet = v.u.b;
        else { char m[200]; snprintf(m, sizeof m, "%s: bad option '%.40s' (host, max_body, timeout, max_conns, cors, log, debug, quiet)", fn, k); free(s); return V_err(vm, m); }
    }
    signal(SIGPIPE, SIG_IGN);
    struct sockaddr_in sa; memset(&sa, 0, sizeof sa); sa.sin_family = AF_INET; sa.sin_port = htons((uint16_t)a[0].u.i);
    if (inet_pton(AF_INET, !strcmp(s->host, "localhost") ? "127.0.0.1" : s->host, &sa.sin_addr) != 1) { char m[200]; snprintf(m, sizeof m, "%s: host must be an IPv4 address like \"127.0.0.1\" or \"0.0.0.0\"", fn); free(s); return V_err(vm, m); }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { char m[200]; snprintf(m, sizeof m, "%s: %s", fn, strerror(errno)); free(s); return V_err(vm, m); }
    int one = 1; setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(fd, 128) < 0) { char m[200]; snprintf(m, sizeof m, "%s: cannot listen on %s:%d: %s", fn, s->host, (int)a[0].u.i, strerror(errno)); close(fd); free(s); return V_err(vm, m); }
    { socklen_t sl = sizeof sa; if (getsockname(fd, (struct sockaddr *)&sa, &sl) == 0) s->port = ntohs(sa.sin_port); else s->port = (int)a[0].u.i; }
    int fl = fcntl(fd, F_GETFL, 0); fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    s->lfd = fd; vm->srv = s;
    if (!s->quiet) fprintf(stderr, "[prismflow] listening on http://%s:%d\n", s->host, s->port);
    return V_none();
}

/* ================= значения для программы: ответы, маршруты, WebSocket ================= */
static const char *mime_of(const char *path) {
    const char *dot = strrchr(path, '.'); if (!dot) return "application/octet-stream";
    static const char *T[][2] = { {"html","text/html; charset=utf-8"}, {"htm","text/html; charset=utf-8"}, {"css","text/css; charset=utf-8"}, {"js","text/javascript; charset=utf-8"}, {"mjs","text/javascript; charset=utf-8"},
        {"json","application/json"}, {"txt","text/plain; charset=utf-8"}, {"md","text/markdown; charset=utf-8"}, {"csv","text/csv; charset=utf-8"}, {"xml","application/xml"}, {"svg","image/svg+xml"},
        {"png","image/png"}, {"jpg","image/jpeg"}, {"jpeg","image/jpeg"}, {"gif","image/gif"}, {"webp","image/webp"}, {"ico","image/x-icon"}, {"woff","font/woff"}, {"woff2","font/woff2"},
        {"ttf","font/ttf"}, {"pdf","application/pdf"}, {"zip","application/zip"}, {"wasm","application/wasm"}, {"mp3","audio/mpeg"}, {"mp4","video/mp4"}, {"webm","video/webm"}, {"pr","text/plain; charset=utf-8"}, {NULL,NULL} };
    for (int i = 0; T[i][0]; i++) if (!strcasecmp(dot + 1, T[i][0])) return T[i][1];
    return "application/octet-stream";
}
static Value mkresp(VM *vm, int status, const char *ctype, Str *body) {
    Obj *o = obj_new(vm), *h = obj_new(vm);
    if (ctype) obj_set(vm, h, S(vm, "content_type"), V_str(cstr(vm, ctype)));
    obj_set(vm, o, S(vm, "status"), V_int(status));
    obj_set(vm, o, S(vm, "headers"), V_obj(h));
    obj_set(vm, o, S(vm, "body"), V_str(body));
    return V_obj(o);
}
static int arg_status(VM *vm, const char *fn, Value *a, int n, int idx, int dflt) {
    if (n <= idx || a[idx].t == T_NONE) return dflt;
    if (a[idx].t != T_INT || a[idx].u.i < 100 || a[idx].u.i > 599) rt(vm, vm->curline, "%s: status must be an integer 100..599", fn);
    return (int)a[idx].u.i;
}
static Value nat_http_text(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || a[0].t != T_STR) rt(vm, vm->curline, "http.text(text[, status]): text must be a string");
    return mkresp(vm, arg_status(vm, "http.text", a, n, 1, 200), "text/plain; charset=utf-8", a[0].u.s);
}
static Value nat_http_html(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || a[0].t != T_STR) rt(vm, vm->curline, "http.html(html[, status]): html must be a string");
    return mkresp(vm, arg_status(vm, "http.html", a, n, 1, 200), "text/html; charset=utf-8", a[0].u.s);
}
static Value nat_http_json(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2) rt(vm, vm->curline, "http.json(value[, status]) takes a value and an optional status");
    SB sb; sb_init(vm, &sb); char bad[120];
    if (!js_val(vm, &sb, a[0], 0, bad, sizeof bad)) { char m[160]; snprintf(m, sizeof m, "http.json: %s", bad + (strncmp(bad, "json_str: ", 10) == 0 ? 10 : 0)); return V_err(vm, m); }
    return mkresp(vm, arg_status(vm, "http.json", a, n, 1, 200), "application/json; charset=utf-8", sb_str(&sb));
}
static void check_hv(VM *vm, const char *fn, const char *v, int n) { for (int i = 0; i < n; i++) if (v[i] == '\r' || v[i] == '\n' || v[i] == 0) rt(vm, vm->curline, "%s: header text must not contain a line break", fn); }
static Value nat_http_redirect(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || a[0].t != T_STR) rt(vm, vm->curline, "http.redirect(url[, status]): url must be a string");
    check_hv(vm, "http.redirect", a[0].u.s->s, a[0].u.s->len);
    int st = arg_status(vm, "http.redirect", a, n, 1, 302);
    SB sb; sb_init(vm, &sb); sb_cs(&sb, "Redirecting to "); sb_add(&sb, a[0].u.s->s, a[0].u.s->len); sb_c(&sb, '\n');
    Value r = mkresp(vm, st, "text/plain; charset=utf-8", sb_str(&sb));
    obj_set(vm, r.u.o->v[obj_find(r.u.o, S(vm, "headers"))].u.o, S(vm, "location"), a[0]);
    return r;
}
static Value nat_http_status(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2) rt(vm, vm->curline, "http.status(code[, text])");
    int st = arg_status(vm, "http.status", a, 1, 0, 200);
    if (n == 2 && a[1].t != T_STR) rt(vm, vm->curline, "http.status(code, text): text must be a string");
    if (n == 2) { SB sb; sb_init(vm, &sb); sb_add(&sb, a[1].u.s->s, a[1].u.s->len); return mkresp(vm, st, "text/plain; charset=utf-8", sb_str(&sb)); }
    char b[96]; snprintf(b, sizeof b, "%d %s\n", st, srv_reason(st));
    return mkresp(vm, st, st == 204 || st == 304 ? NULL : "text/plain; charset=utf-8", st == 204 || st == 304 ? S(vm, "") : cstr(vm, b));
}
static Value file_resp(VM *vm, const char *fn, const char *rel, int status) {
    if (!vm->froot) return V_err(vm, "file access is disabled (run prismflow with --files DIR)");
    if (!path_ok(rel)) { char m[300]; snprintf(m, sizeof m, "%s: path \"%.200s\" is outside the allowed folder", fn, rel); return V_err(vm, m); }
    char fp[1024]; snprintf(fp, sizeof fp, "%s/%s", vm->froot, rel);
    struct stat stt; if (stat(fp, &stt) != 0) { char m[400]; snprintf(m, sizeof m, "%s: %s (\"%.150s\")", fn, strerror(errno), rel); return V_err(vm, m); }
    if (S_ISDIR(stt.st_mode)) { char m[300]; snprintf(m, sizeof m, "%s: \"%.200s\" is a folder", fn, rel); return V_err(vm, m); }
    FILE *f = fopen(fp, "rb"); if (!f) { char m[400]; snprintf(m, sizeof m, "%s: %s (\"%.150s\")", fn, strerror(errno), rel); return V_err(vm, m); }
    SB sb; sb_init(vm, &sb); char buf[16384]; size_t k, total = 0;
    while ((k = fread(buf, 1, sizeof buf, f)) > 0) { total += k; if (vm->limit && total > vm->limit / 2) { fclose(f); return V_err(vm, "file is too large to send from memory"); } sb_add(&sb, buf, (int)k); }
    fclose(f);
    return mkresp(vm, status, mime_of(rel), sb_str(&sb));
}
static Value nat_http_file(VM *vm, Value *a, int n) {
    if (n < 1 || n > 2 || a[0].t != T_STR) rt(vm, vm->curline, "http.file(path[, status]): path must be a string");
    return file_resp(vm, "http.file", cz(vm, a[0].u.s), arg_status(vm, "http.file", a, n, 1, 200));
}
static Str *obj_str(VM *vm, Obj *o, const char *k) { int i = obj_find(o, S(vm, k)); return i >= 0 && o->v[i].t == T_STR ? o->v[i].u.s : NULL; }
static Value nat_http_static(VM *vm, Value *a, int n) {   /* http.static(req, "public"): файл по пути запроса или ответ 404/405 */
    if ((n != 2 && n != 3) || a[0].t != T_OBJ || a[1].t != T_STR || (n == 3 && a[2].t != T_STR)) rt(vm, vm->curline, "http.static(req, folder[, prefix]): req is a request, folder and prefix are strings");
    Str *method = obj_str(vm, a[0].u.o, "method"), *path = obj_str(vm, a[0].u.o, "path");
    if (!method || !path) rt(vm, vm->curline, "http.static(req, folder): first argument is not a request");
    if (strcmp(method->s, "GET") != 0 && strcmp(method->s, "HEAD") != 0) { Value r = nat_http_status(vm, (Value[]){ V_int(405) }, 1); return r; }
    SB sb; sb_init(vm, &sb); sb_add(&sb, a[1].u.s->s, a[1].u.s->len);
    const char *p = path->s;
    if (n == 3) { size_t pl = (size_t)a[2].u.s->len; while (pl > 1 && a[2].u.s->s[pl - 1] == '/') pl--; if (pl > 0 && strncmp(p, a[2].u.s->s, pl) == 0 && (p[pl] == '/' || p[pl] == 0)) p += pl; }
    while (*p == '/') p++;
    if (sb.n > 0 && sb.b[sb.n - 1] != '/') sb_c(&sb, '/');
    sb_cs(&sb, p);
    if (*p == 0 || p[strlen(p) - 1] == '/') sb_cs(&sb, "index.html");
    Str *rel = sb_str(&sb);
    if (memchr(rel->s, 0, (size_t)rel->len)) return nat_http_status(vm, (Value[]){ V_int(400) }, 1);
    if (vm->froot && path_ok(cz(vm, rel))) {
        char fp[1024]; snprintf(fp, sizeof fp, "%s/%s", vm->froot, cz(vm, rel)); struct stat st;
        if (stat(fp, &st) == 0 && S_ISDIR(st.st_mode)) { sb_init(vm, &sb); sb_add(&sb, rel->s, rel->len); sb_cs(&sb, "/index.html"); rel = sb_str(&sb); }
        else if (stat(fp, &st) != 0) return nat_http_status(vm, (Value[]){ V_int(404) }, 1);
    }
    Value r = file_resp(vm, "http.static", cz(vm, rel), 200);
    if (r.t == T_ERR && vm->froot && strstr(r.u.s->s, "outside")) return nat_http_status(vm, (Value[]){ V_int(404) }, 1);
    return r;
}
static Value nat_http_urlenc(VM *vm, Value *a, int n) {
    if (n != 1 || a[0].t != T_STR) rt(vm, vm->curline, "http.url_encode(text): text must be a string");
    SB sb; sb_init(vm, &sb);
    for (int i = 0; i < a[0].u.s->len; i++) { unsigned char c = (unsigned char)a[0].u.s->s[i]; if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') sb_c(&sb, (char)c); else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); sb_cs(&sb, b); } }
    return V_str(sb_str(&sb));
}
static Value nat_http_urldec(VM *vm, Value *a, int n) {
    if (n != 1 || a[0].t != T_STR) rt(vm, vm->curline, "http.url_decode(text): text must be a string");
    return V_str(url_dec(vm, a[0].u.s->s, (size_t)a[0].u.s->len, 1));
}
static Value nat_http_cookie(VM *vm, Value *a, int n) {   /* http.cookie(name, value[, [max_age:, path:, domain:, http_only:, secure:, same_site:]]) -> строка Set-Cookie */
    if (n < 2 || n > 3 || a[0].t != T_STR || a[1].t != T_STR) rt(vm, vm->curline, "http.cookie(name, value[, options]): name and value are strings");
    for (int i = 0; i < a[0].u.s->len; i++) { unsigned char c = (unsigned char)a[0].u.s->s[i]; if (!isalnum(c) && !strchr("!#$%&'*+-.^_`|~", c)) rt(vm, vm->curline, "http.cookie: bad cookie name"); }
    for (int i = 0; i < a[1].u.s->len; i++) { unsigned char c = (unsigned char)a[1].u.s->s[i]; if (c <= 0x20 || c == '"' || c == ',' || c == ';' || c == '\\' || c >= 0x7f) rt(vm, vm->curline, "http.cookie: the value has characters not allowed in a cookie (use http.url_encode)"); }
    SB sb; sb_init(vm, &sb); sb_add(&sb, a[0].u.s->s, a[0].u.s->len); sb_c(&sb, '='); sb_add(&sb, a[1].u.s->s, a[1].u.s->len);
    int hasp = 0;
    if (n == 3) {
        if (a[2].t != T_OBJ) rt(vm, vm->curline, "http.cookie: options must be an object");
        Obj *o = a[2].u.o;
        for (int i = 0; i < o->n; i++) {
            const char *k = o->k[i]->s; Value v = o->v[i];
            if (!strcmp(k, "max_age") && v.t == T_INT) { char b[40]; snprintf(b, sizeof b, "; Max-Age=%lld", (long long)v.u.i); sb_cs(&sb, b); }
            else if (!strcmp(k, "path") && v.t == T_STR) { check_hv(vm, "http.cookie", v.u.s->s, v.u.s->len); if (memchr(v.u.s->s, ';', (size_t)v.u.s->len)) rt(vm, vm->curline, "http.cookie: bad path"); sb_cs(&sb, "; Path="); sb_add(&sb, v.u.s->s, v.u.s->len); hasp = 1; }
            else if (!strcmp(k, "domain") && v.t == T_STR) { check_hv(vm, "http.cookie", v.u.s->s, v.u.s->len); if (memchr(v.u.s->s, ';', (size_t)v.u.s->len)) rt(vm, vm->curline, "http.cookie: bad domain"); sb_cs(&sb, "; Domain="); sb_add(&sb, v.u.s->s, v.u.s->len); }
            else if (!strcmp(k, "http_only") && v.t == T_BOOL) { if (v.u.b) sb_cs(&sb, "; HttpOnly"); }
            else if (!strcmp(k, "secure") && v.t == T_BOOL) { if (v.u.b) sb_cs(&sb, "; Secure"); }
            else if (!strcmp(k, "same_site") && v.t == T_STR && (!strcmp(v.u.s->s, "Lax") || !strcmp(v.u.s->s, "Strict") || !strcmp(v.u.s->s, "None"))) { sb_cs(&sb, "; SameSite="); sb_add(&sb, v.u.s->s, v.u.s->len); }
            else rt(vm, vm->curline, "http.cookie: bad option '%s' (max_age, path, domain, http_only, secure, same_site: \"Lax\"/\"Strict\"/\"None\")", k);
        }
    }
    if (!hasp) sb_cs(&sb, "; Path=/");
    return V_str(sb_str(&sb));
}

/* ---------- ответ на запрос ---------- */
static Srv *need_srv(VM *vm, const char *fn) { if (!vm->srv) rt(vm, vm->curline, "%s: no server is running", fn); return (Srv *)vm->srv; }
static int conn_id(VM *vm, const char *fn, Value v) {
    if (v.t == T_INT) return (int)v.u.i;
    if (v.t == T_OBJ) { int i = obj_find(v.u.o, S(vm, "id")); if (i >= 0 && v.u.o->v[i].t == T_INT) return (int)v.u.o->v[i].u.i; }
    rt(vm, vm->curline, "%s: first argument must be a request / WebSocket event (an object with id) or a connection id", fn);
    return -1;
}
static SConn *conn_by_id(Srv *s, int id, int st) { for (int i = 0; i < SRV_MAXCONN; i++) if (s->c[i].st == st && s->c[i].id == id) return &s->c[i]; return NULL; }
static void hdr_line(VM *vm, SB *hd, const char *fn, const char *name, int nl, const char *val, int vl) {
    check_hv(vm, fn, val, vl);
    for (int i = 0; i < nl; i++) { char c = name[i]; if (!isalnum((unsigned char)c) && c != '_' && c != '-') rt(vm, vm->curline, "%s: bad header name \"%.40s\"", fn, name); sb_c(hd, c == '_' ? '-' : ((i == 0 || name[i - 1] == '_' || name[i - 1] == '-') ? (char)toupper((unsigned char)c) : c)); }
    sb_cs(hd, ": "); sb_add(hd, val, vl); sb_cs(hd, "\r\n");
}
static void resp_build(VM *vm, Srv *s, const char *fn, Value x, int sov, int *status, SB *hd, Str **body) {
    int has_ct = 0; *status = 200; *body = S(vm, "");
    switch (x.t) {
        case T_STR: *body = x.u.s; sb_cs(hd, "Content-Type: text/plain; charset=utf-8\r\n"); has_ct = 1; break;
        case T_INT: { if (x.u.i < 100 || x.u.i > 599) rt(vm, vm->curline, "%s: a status code must be 100..599", fn); *status = (int)x.u.i; char b[96]; snprintf(b, sizeof b, "%d %s\n", *status, srv_reason(*status)); if (*status != 204 && *status != 304) { *body = cstr(vm, b); sb_cs(hd, "Content-Type: text/plain; charset=utf-8\r\n"); } has_ct = 1; break; }
        case T_NONE: *status = 404; *body = S(vm, "404 Not Found\n"); sb_cs(hd, "Content-Type: text/plain; charset=utf-8\r\n"); has_ct = 1; break;
        case T_ERR: *status = 500; *body = S(vm, "500 Internal Server Error\n"); sb_cs(hd, "Content-Type: text/plain; charset=utf-8\r\n"); has_ct = 1;
            if (s) { fprintf(stderr, "[server] replied 500 for an error value: %.300s\n", x.u.s->s); if (s->debug) { SB t; sb_init(vm, &t); sb_cs(&t, "500: "); sb_add(&t, x.u.s->s, x.u.s->len); sb_c(&t, '\n'); *body = sb_str(&t); } }
            break;
        case T_OBJ: {
            Obj *o = x.u.o; int i;
            if ((i = obj_find(o, S(vm, "status"))) >= 0) { Value v = o->v[i]; if (v.t != T_INT || v.u.i < 100 || v.u.i > 599) rt(vm, vm->curline, "%s: response.status must be an integer 100..599", fn); *status = (int)v.u.i; }
            if ((i = obj_find(o, S(vm, "body"))) >= 0) { Value v = o->v[i]; if (v.t == T_STR) *body = v.u.s; else if (v.t != T_NONE) rt(vm, vm->curline, "%s: response.body must be a string (use http.json(x) for data), got %s", fn, type_of(v)); }
            if ((i = obj_find(o, S(vm, "headers"))) >= 0) {
                Value hv = o->v[i]; if (hv.t == T_NONE) break;
                if (hv.t != T_OBJ) rt(vm, vm->curline, "%s: response.headers must be an object like [content_type: \"text/html\"]", fn);
                for (int q = 0; q < hv.u.o->n; q++) {
                    Str *k = hv.u.o->k[q]; Value v = hv.u.o->v[q];
                    if (k->len == 12 && !strncasecmp(k->s, "content_type", 12)) has_ct = 1;
                    if (k->len == 14 && !strncasecmp(k->s, "content_length", 14)) continue;
                    if (v.t == T_STR) hdr_line(vm, hd, fn, k->s, k->len, v.u.s->s, v.u.s->len);
                    else if (v.t == T_INT) { char b[32]; snprintf(b, sizeof b, "%lld", (long long)v.u.i); hdr_line(vm, hd, fn, k->s, k->len, b, (int)strlen(b)); }
                    else if (v.t == T_ARR) { for (int w = 0; w < v.u.a->n; w++) { Value e = arr_at(v.u.a, w); if (e.t != T_STR) rt(vm, vm->curline, "%s: header values must be strings", fn); hdr_line(vm, hd, fn, k->s, k->len, e.u.s->s, e.u.s->len); } }
                    else if (v.t != T_NONE) rt(vm, vm->curline, "%s: header \"%.40s\" must be a string (or an array of strings for repeated headers)", fn, k->s);
                }
            }
            if (!has_ct && (*body)->len > 0) sb_cs(hd, "Content-Type: text/plain; charset=utf-8\r\n");
            break;
        }
        default: rt(vm, vm->curline, "%s: expected a string, a response (http.json(...), http.html(...), ...) or a status code, got %s", fn, type_of(x));
    }
    (void)has_ct;
    if (sov > 0) *status = sov;
}
static Value srv_reply_to(VM *vm, Srv *s, const char *fn, int id, Value x, int sov) {
    SConn *c = conn_by_id(s, id, 2);
    if (!c || (!s->conc && (s->cur != (int)(c - s->c) || s->replied))) return V_err(vm, "reply: this request was already answered or is no longer active");
    SB hd; sb_init(vm, &hd); int status; Str *body;
    resp_build(vm, s, fn, x, sov, &status, &hd, &body);
    int bodyless = status == 204 || status == 304 || (status >= 100 && status < 200);
    int ok = srv_respond(s, c, status, hd.b ? hd.b : "", body->s, bodyless ? 0 : (size_t)body->len, c->head || bodyless);
    if (s->logreq) fprintf(stderr, "[server] %s %s -> %d (%s)\n", c->method, c->path ? c->path : "-", status, c->ip);
    s->replied = 1; srv_free_conn(c); s->cur = -1;
    return V_bool(ok);
}
static Value nat_reply(VM *vm, Value *a, int n) {   /* req.reply(строка | ответ | код[, статус]) */
    if (n < 2 || n > 3) rt(vm, vm->curline, "req.reply(response[, status]): a string, a response from http.json(...)/http.html(...)/..., or a status code");
    Srv *s = need_srv(vm, "reply"); int id = conn_id(vm, "reply", a[0]);
    return srv_reply_to(vm, s, "reply", id, a[1], arg_status(vm, "reply", a, n, 2, 0));
}
static Value nat_accept(VM *vm, Value *a, int n) {   /* req.accept() -> WebSocket */
    if (n != 1) rt(vm, vm->curline, "req.accept() takes only the request");
    Srv *s = need_srv(vm, "accept"); int id = conn_id(vm, "accept", a[0]);
    SConn *c = conn_by_id(s, id, 2);
    if (!c || s->cur != (int)(c - s->c) || s->replied) return V_err(vm, "accept: this request was already answered or is no longer active");
    if (!c->wskey) return V_err(vm, "accept: this is not a WebSocket upgrade request (check req.ws first)");
    char cat[160]; snprintf(cat, sizeof cat, "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", c->wskey);
    unsigned char dg[20]; sha1((const unsigned char *)cat, strlen(cat), dg);
    char acc[40]; b64enc(dg, 20, acc);
    char rs[256]; int k = snprintf(rs, sizeof rs, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", acc);
    if (!srv_write(c->fd, rs, (size_t)k, 10000)) { srv_free_conn(c); s->cur = -1; s->replied = 1; return V_err(vm, "accept: the client has gone away"); }
    c->st = 3; c->last = c->lastping = srv_now(); free(c->buf); c->buf = NULL; c->len = c->cap = 0; s->replied = 1; s->cur = -1;
    Obj *o = obj_new(vm); o->type = vm->srv_td[1];
    obj_set(vm, o, S(vm, "kind"), V_str(S(vm, "ws")));
    obj_set(vm, o, S(vm, "id"), V_int(c->id));
    obj_set(vm, o, S(vm, "path"), V_str(cstr(vm, c->path ? c->path : "")));
    obj_set(vm, o, S(vm, "ip"), V_str(cstr(vm, c->ip)));
    return V_obj(o);
}
static Value nat_send(VM *vm, Value *a, int n) {   /* ws.send(текст[, binary]) */
    if (n < 2 || n > 3 || a[1].t != T_STR) rt(vm, vm->curline, "ws.send(data[, binary]): data must be a string");
    Srv *s = need_srv(vm, "send"); int id = conn_id(vm, "send", a[0]);
    SConn *c = conn_by_id(s, id, 3);
    if (!c || c->closing) return V_err(vm, "send: the WebSocket is closed");
    int bin = n == 3 && a[2].t == T_BOOL && a[2].u.b;
    if (!ws_frame(s, c, bin ? 2 : 1, a[1].u.s->s, (size_t)a[1].u.s->len)) { ws_mark_close(c, 1006, "", 0); return V_err(vm, "send: the connection is lost"); }
    return V_bool(1);
}
static Value nat_close(VM *vm, Value *a, int n) {   /* ws.close([код]) */
    if (n < 1 || n > 2) rt(vm, vm->curline, "ws.close([code])");
    Srv *s = need_srv(vm, "close"); int id = conn_id(vm, "close", a[0]);
    SConn *c = conn_by_id(s, id, 3);
    if (!c) return V_bool(0);
    int code = 1000; if (n == 2) { if (a[1].t != T_INT || a[1].u.i < 1000 || a[1].u.i > 4999) rt(vm, vm->curline, "ws.close(code): code must be 1000..4999"); code = (int)a[1].u.i; }
    char b[2] = { (char)(code >> 8), (char)code }; ws_frame(s, c, 8, b, 2); srv_free_conn(c);
    return V_bool(1);
}
static Value nat_http_broadcast(VM *vm, Value *a, int n) {   /* http.broadcast(data[, except_id]) -> сколько клиентов получили */
    if (n < 1 || n > 2 || a[0].t != T_STR) rt(vm, vm->curline, "http.broadcast(data[, except]): data must be a string");
    Srv *s = need_srv(vm, "http.broadcast"); int ex = n == 2 ? conn_id(vm, "http.broadcast", a[1]) : -1, cnt = 0;
    for (int i = 0; i < SRV_MAXCONN; i++) { SConn *c = &s->c[i]; if (c->st == 3 && !c->closing && c->id != ex) { if (ws_frame(s, c, 1, a[0].u.s->s, (size_t)a[0].u.s->len)) cnt++; else ws_mark_close(c, 1006, "", 0); } }
    return V_int(cnt);
}
static Value nat_http_clients(VM *vm, Value *a, int n) {   /* http.clients() -> id всех открытых WebSocket */
    (void)a; (void)n; Srv *s = (Srv *)vm->srv; Arr *r = arr_new(vm, 4);
    if (s) for (int i = 0; i < SRV_MAXCONN; i++) if (s->c[i].st == 3 && !s->c[i].closing) arr_push(vm, r, V_int(s->c[i].id));
    return V_arr(r);
}

/* ---------- маршруты ---------- */
/* шаблон: "[МЕТОД|МЕТОД ]/путь/:имя/*остаток". Возвращает 1 при совпадении, params заполняется; *pathonly — путь подошёл, метод нет */
static int route_match(VM *vm, Obj *req, const char *pat, Obj *params, int *pathonly) {
    Str *method = obj_str(vm, req, "method"), *path = obj_str(vm, req, "path");
    if (!method || !path) rt(vm, vm->curline, "route: first argument is not a request");
    const char *pp = pat; int mok = 1;
    if (*pat != '/' && *pat != '*') {
        const char *sp = strchr(pat, ' '); if (!sp) rt(vm, vm->curline, "route: pattern \"%.60s\" must be \"/path\" or \"METHOD /path\"", pat);
        mok = 0; const char *q = pat;
        while (q < sp) { const char *e = q; while (e < sp && *e != '|') e++; size_t l = (size_t)(e - q); if ((l == 3 && !strncmp(q, "ANY", 3)) || (l == strlen(method->s) && !strncmp(q, method->s, l)) || (l == 3 && !strncmp(q, "GET", 3) && !strcmp(method->s, "HEAD"))) mok = 1; q = e < sp ? e + 1 : sp; }
        pp = sp + 1; while (*pp == ' ') pp++;
    }
    const char *rp = path->s; size_t rl = (size_t)path->len;
    if (rl > 1 && rp[rl - 1] == '/') rl--;
    size_t plen = strlen(pp); while (plen > 1 && pp[plen - 1] == '/') plen--;
    size_t pi = 0, ri = 0; int ok = 1;
    Obj *tmp = obj_new(vm);
    while (ok) {
        if (pi >= plen && ri >= rl) break;
        if (pi >= plen || ri >= rl) { if (pi < plen && pp[pi] == '/' && pi + 1 < plen && pp[pi + 1] == '*' && ri >= rl) { /* пустой остаток */ } else { ok = 0; break; } }
        if (pi < plen && pp[pi] != '/') { ok = 0; break; }
        if (pi < plen && pp[pi] == '/' ) {
            if (ri >= rl && !(pi + 1 < plen && pp[pi + 1] == '*')) { ok = 0; break; }
            if (ri < rl && rp[ri] != '/') { ok = 0; break; }
            size_t ps = pi + 1, pe = ps; while (pe < plen && pp[pe] != '/') pe++;
            size_t rs = ri + 1, re = rs; while (re < rl && rp[re] != '/') re++;
            if (ps < pe && pp[ps] == '*') {
                const char *nm = pe - ps > 1 ? pp + ps + 1 : "rest"; size_t nl = pe - ps > 1 ? pe - ps - 1 : 4;
                obj_set(vm, tmp, intern(vm, nm, (int)nl), V_str(mkstr(vm, ri < rl ? rp + rs : "", (int)(ri < rl ? rl - rs : 0))));
                pi = plen; ri = rl; break;
            }
            if (ri >= rl) { ok = 0; break; }
            if (ps < pe && pp[ps] == ':') { if (re == rs) { ok = 0; break; } obj_set(vm, tmp, intern(vm, pp + ps + 1, (int)(pe - ps - 1)), V_str(mkstr(vm, rp + rs, (int)(re - rs)))); }
            else if (pe - ps != re - rs || memcmp(pp + ps, rp + rs, pe - ps) != 0) { ok = 0; break; }
            pi = pe; ri = re;
        }
    }
    if (pathonly) *pathonly = ok && !mok;
    if (!ok || !mok) return 0;
    if (params) for (int i = 0; i < tmp->n; i++) obj_set(vm, params, tmp->k[i], tmp->v[i]);
    return 1;
}
static Value nat_route(VM *vm, Value *a, int n) {   /* req.route("GET /users/:id") -> [id: "5"] или none */
    if (n != 2 || a[0].t != T_OBJ || a[1].t != T_STR) rt(vm, vm->curline, "req.route(pattern): pattern is a string like \"GET /users/:id\"");
    Obj *p = obj_new(vm);
    if (!route_match(vm, a[0].u.o, cz(vm, a[1].u.s), p, NULL)) return V_none();
    return V_obj(p);
}
static Value nat_dispatch(VM *vm, Value *a, int n) {   /* req.dispatch(routes): routes — объект [шаблон: функция] или массив пар [[шаблон, функция], ...] */
    if (n != 2 || a[0].t != T_OBJ || (a[1].t != T_OBJ && a[1].t != T_ARR)) rt(vm, vm->curline, "req.dispatch(routes): routes is an object [\"GET /\": handler] or an array of [pattern, handler] pairs");
    int cnt = a[1].t == T_OBJ ? a[1].u.o->n : a[1].u.a->n, allow405 = 0; SB allow; sb_init(vm, &allow);
    if (a[1].t == T_OBJ) obj_norm(a[1].u.o);
    for (int i = 0; i < cnt; i++) {
        Str *pat; Value fn;
        if (a[1].t == T_OBJ) { pat = a[1].u.o->k[i]; fn = a[1].u.o->v[i]; }
        else { Value pr = arr_at(a[1].u.a, i); if (pr.t != T_ARR || pr.u.a->n != 2 || arr_at(pr.u.a, 0).t != T_STR) rt(vm, vm->curline, "req.dispatch: route %d must be a [pattern, handler] pair", i + 1); pat = arr_at(pr.u.a, 0).u.s; fn = arr_at(pr.u.a, 1); }
        if (!is_callable(fn)) rt(vm, vm->curline, "req.dispatch: handler for \"%.60s\" is not a function", pat->s);
        Obj *p = obj_new(vm); int po = 0;
        if (route_match(vm, a[0].u.o, cz(vm, pat), p, &po)) {
            obj_set(vm, a[0].u.o, S(vm, "params"), V_obj(p));
            Value arg[1]; arg[0] = a[0];
            return call_fn(vm, fn, arg, 1, 0, vm->curline, NULL);
        }
        if (po) { allow405 = 1; const char *sp = strchr(pat->s, ' '); if (sp) { if (allow.n) sb_cs(&allow, ", "); sb_add(&allow, pat->s, (int)(sp - pat->s)); } }
    }
    if (allow405) { Value r = nat_http_status(vm, (Value[]){ V_int(405) }, 1); if (allow.n) obj_set(vm, r.u.o->v[obj_find(r.u.o, S(vm, "headers"))].u.o, S(vm, "allow"), V_str(sb_str(&allow))); return r; }
    return nat_http_status(vm, (Value[]){ V_int(404) }, 1);
}

/* ---------- запуск и цикл обработчиков ---------- */
/* ---- одновременная обработка: async-обработчик запускается как задача, ответ уходит, когда задача завершится ---- */
static void srv_finish(VM *vm, Srv *s, SPend *p, int serve) {
    Task *t = p->t; SConn *c = conn_by_id(s, p->id, 2);
    jmp_buf jb, *saved = vm->jbp; int sdepth = vm->depth, smax = vm->maxdepth, snmk = vm->nmk, siter = vm->iter, sfi = vm->fn_iter, scur = vm->curline;
    vm->jbp = &jb;
    if (setjmp(jb)) { vm->jbp = saved; vm->depth = sdepth; vm->maxdepth = smax; vm->nmk = snmk; vm->iter = siter; vm->fn_iter = sfi; vm->curline = scur; vm->ctl = 0; vm->loopcall = 0; vm->inl = 0;
        fprintf(stderr, "[server] error while answering (line %d): %s\n", vm->errline, vm->err); if (c && c->st == 2) { srv_error_close(s, c, 500); srv_free_conn(c); } return; }
    if (t->hasErr) {
        fprintf(stderr, "[server] error in the handler (line %d): %s\n", t->errline, t->errmsg);
        if (c && c->st == 2) { if (s->debug) { SB sb; sb_init(vm, &sb); sb_cs(&sb, "500 "); sb_cs(&sb, t->errmsg); sb_c(&sb, '\n'); srv_respond(s, c, 500, "Content-Type: text/plain; charset=utf-8\r\n", sb.b ? sb.b : "", (size_t)sb.n, 0); } else srv_error_close(s, c, 500); srv_free_conn(c); }
    } else if (c && c->st == 2) {
        if (serve) srv_reply_to(vm, s, "reply", p->id, t->value, 0);
        else { srv_error_close(s, c, 500); srv_free_conn(c); fprintf(stderr, "[server] the handler finished without replying; sent 500\n"); }
    }
    vm->jbp = saved;
}
static void srv_pump(VM *vm, Srv *s, int *pto) {
    double nxt; sched_step(vm, &nxt);
    int j = 0;
    for (int i = 0; i < s->npend; i++) {
        SPend p = s->pend[i];
        if (p.t->done) { p.t->awaited = 1; srv_finish(vm, s, &p, s->serve_mode); } else s->pend[j++] = p;
    }
    s->npend = j;
    if (!j) { *pto = 500; return; }
    double now = srv_now(), d = 5;   /* время задач — now_ms(); берём короткий шаг */
    (void)now; if (nxt >= 0) { double w = nxt - now_ms(); d = w < 0 ? 0 : w > 20 ? 20 : w; }
    *pto = (int)d;
}
static void srv_pend_add(Srv *s, Task *t, int id) {
    if (s->npend == s->cappend) { s->cappend = s->cappend ? s->cappend * 2 : 16; s->pend = (SPend *)realloc(s->pend, sizeof(SPend) * (size_t)s->cappend); }
    s->pend[s->npend].t = t; s->pend[s->npend].id = id; s->npend++;
}
static int srv_call(VM *vm, Value f, Value x, int line, int serve, int inl) {   /* 1 — обработчик отработал, 0 — ошибка (500 уже учтён) */
    Srv *s = (Srv *)vm->srv;
    jmp_buf jb, *saved = vm->jbp;
    int sdepth = vm->depth, smax = vm->maxdepth, snmk = vm->nmk, siter = vm->iter, sfi = vm->fn_iter, scur = vm->curline;
    vm->jbp = &jb;
    if (setjmp(jb)) {
        vm->jbp = saved; vm->depth = sdepth; vm->maxdepth = smax; vm->nmk = snmk; vm->iter = siter; vm->fn_iter = sfi; vm->curline = scur;
        vm->ctl = 0; vm->loopcall = 0; vm->inl = 0;
        fprintf(stderr, "[server] error in the handler (line %d): %s\n", vm->errline, vm->err);
        if (s && s->cur >= 0 && s->c[s->cur].st == 2 && !s->replied && s->debug) {
            SB sb; sb_init(vm, &sb); sb_cs(&sb, "500 "); sb_cs(&sb, vm->err); sb_c(&sb, '\n');
            srv_respond(s, &s->c[s->cur], 500, "Content-Type: text/plain; charset=utf-8\r\n", sb.b ? sb.b : "", (size_t)sb.n, 0); s->replied = 1;
        }
        return 0;
    }
    Value rr;
    vm->inl = inl; vm->loopcall = !serve;
    if (serve && !is_callable(f)) { Value arg[2]; arg[0] = x; arg[1] = f; rr = nat_dispatch(vm, arg, 2); }
    else { Value arg[1]; arg[0] = x; rr = call_fn(vm, f, arg, 1, 0, line, NULL); }
    vm->loopcall = 0;
    if (serve) {
        if (s && s->cur >= 0 && s->c[s->cur].st == 2 && !s->replied && x.t == T_OBJ) {
            Str *kind = obj_str(vm, x.u.o, "kind");
            if (kind && !strcmp(kind->s, "http")) srv_reply_to(vm, s, "reply", s->c[s->cur].id, rr, 0);
        }
    } else drain_val(vm, rr, line);
    vm->jbp = saved;
    return 1;
}
static int srv_conc_ok(Value f) { return f.t == T_FN && !f.u.fn->target && !f.u.fn->chand && f.u.fn->ncl == 1 && !f.u.fn->multi && f.u.fn->cl[0].async; }
static void srv_call_conc(VM *vm, Value f, Value x, int line, int serve) {
    Srv *s = (Srv *)vm->srv; int id = -1;
    if (x.t == T_OBJ) { int k = obj_find(x.u.o, S(vm, "id")); if (k >= 0 && x.u.o->v[k].t == T_INT) id = (int)x.u.o->v[k].u.i; }
    jmp_buf jb, *saved = vm->jbp; int sdepth = vm->depth, smax = vm->maxdepth, snmk = vm->nmk, siter = vm->iter, sfi = vm->fn_iter, scur = vm->curline;
    vm->jbp = &jb;
    if (setjmp(jb)) { vm->jbp = saved; vm->depth = sdepth; vm->maxdepth = smax; vm->nmk = snmk; vm->iter = siter; vm->fn_iter = sfi; vm->curline = scur; vm->ctl = 0; vm->loopcall = 0; vm->inl = 0;
        fprintf(stderr, "[server] error in the handler (line %d): %s\n", vm->errline, vm->err);
        SConn *c = conn_by_id(s, id, 2); if (c) { srv_error_close(s, c, 500); srv_free_conn(c); } return; }
    Value arg[1]; arg[0] = x; vm->loopcall = !serve;
    Value rr = call_fn(vm, f, arg, 1, 0, line, NULL);
    vm->loopcall = 0; vm->jbp = saved;
    SConn *c = conn_by_id(s, id, 2);
    if (rr.t == T_TASK && !rr.u.task->done) srv_pend_add(s, rr.u.task, id);
    else if (rr.t == T_TASK) { rr.u.task->awaited = 1; SPend p = { rr.u.task, id }; srv_finish(vm, s, &p, serve); }
    else if (c && serve) srv_reply_to(vm, s, "reply", id, rr, 0);
    else if (c) { srv_error_close(s, c, 500); srv_free_conn(c); }
}
static void srv_run(VM *vm, Value f, int line, int serve, int inl) {
    Srv *s0 = (Srv *)vm->srv;
    if (s0 && srv_conc_ok(f)) {
        s0->conc = 1; s0->serve_mode = serve;
        for (;;) {
            Value x;
            if (!vm->srv || !srv_next(vm, &x)) break;
            srv_call_conc(vm, f, x, line, serve);
            fflush(stdout);
            if (__builtin_expect(vm->ctl, 0)) { int cc = vm->ctl; if (cc == 3) break; vm->ctl = 0; if (cc == 2) break; }
        }
        srv_close_all(vm);
        return;
    }
    for (;;) {
        int mk = mk_push(vm); Value x;
        if (!vm->srv || !srv_next(vm, &x)) { if (mk) mk_pop(vm); break; }
        srv_call(vm, f, x, line, serve, inl);
        fflush(stdout);
        if (mk) mk_pop(vm);
        if (__builtin_expect(vm->ctl, 0)) { int cc = vm->ctl; if (cc == 3) break; vm->ctl = 0; if (cc == 2) break; }
    }
    if (vm->srv) srv_autoreply(vm, (Srv *)vm->srv);
    srv_close_all(vm);
}
static Value nat_http_listen(VM *vm, Value *a, int n) {
    Value e = srv_start(vm, "http.listen", a, n); if (e.t == T_ERR) return e;
    return mk_stream(vm, SK_SERVE, V_none(), V_none(), 0, 1, 0);
}
static Value nat_http_serve(VM *vm, Value *a, int n) {   /* http.serve(порт, обработчик[, настройки]) */
    if (n < 2 || n > 3) rt(vm, vm->curline, "http.serve(port, handler[, options]): handler is a function or a routes table");
    if (!is_callable(a[1]) && a[1].t != T_OBJ && a[1].t != T_ARR) rt(vm, vm->curline, "http.serve: handler must be a function (req -> response) or a routes table, got %s", type_of(a[1]));
    Value args[2]; args[0] = a[0]; if (n == 3) args[1] = a[2];
    Value e = srv_start(vm, "http.serve", args, n == 3 ? 2 : 1); if (e.t == T_ERR) return e;
    srv_run(vm, a[1], vm->curline, 1, 0);
    return V_none();
}
static void srv_foreach(VM *vm, Value f, int line, int inl) { srv_run(vm, f, line, 0, inl); }

static void srv_register(VM *vm, Obj *ho) {
    Env *g = vm->globals;
    static const char *tn[2] = { "Request", "WebSocket" };
    for (int i = 0; i < 2; i++) {   /* типы запроса и события WebSocket: у объекта с типом работает вызов req.reply(...) как reply(req, ...) */
        TypeDef *td = (TypeDef *)amalloc(vm, sizeof(TypeDef)); memset(td, 0, sizeof *td);
        td->name = S(vm, tn[i]); td->env = g; vm->srv_td[i] = td;
        Value tv = V_none(); tv.t = T_TYPE; tv.u.td = td; env_def(vm, g, td->name, tv, 0);
    }
    obj_set(vm, ho, S(vm, "listen"), V_nat(reg_nat(vm, "http.listen", nat_http_listen)));
    obj_set(vm, ho, S(vm, "serve"), V_nat(reg_nat(vm, "http.serve", nat_http_serve)));
    obj_set(vm, ho, S(vm, "text"), V_nat(reg_nat(vm, "http.text", nat_http_text)));
    obj_set(vm, ho, S(vm, "html"), V_nat(reg_nat(vm, "http.html", nat_http_html)));
    obj_set(vm, ho, S(vm, "json"), V_nat(reg_nat(vm, "http.json", nat_http_json)));
    obj_set(vm, ho, S(vm, "file"), V_nat(reg_nat(vm, "http.file", nat_http_file)));
    obj_set(vm, ho, S(vm, "static"), V_nat(reg_nat(vm, "http.static", nat_http_static)));
    obj_set(vm, ho, S(vm, "redirect"), V_nat(reg_nat(vm, "http.redirect", nat_http_redirect)));
    obj_set(vm, ho, S(vm, "status"), V_nat(reg_nat(vm, "http.status", nat_http_status)));
    obj_set(vm, ho, S(vm, "cookie"), V_nat(reg_nat(vm, "http.cookie", nat_http_cookie)));
    obj_set(vm, ho, S(vm, "url_encode"), V_nat(reg_nat(vm, "http.url_encode", nat_http_urlenc)));
    obj_set(vm, ho, S(vm, "url_decode"), V_nat(reg_nat(vm, "http.url_decode", nat_http_urldec)));
    obj_set(vm, ho, S(vm, "broadcast"), V_nat(reg_nat(vm, "http.broadcast", nat_http_broadcast)));
    obj_set(vm, ho, S(vm, "clients"), V_nat(reg_nat(vm, "http.clients", nat_http_clients)));
    env_def(vm, g, S(vm, "reply"), V_nat(reg_nat(vm, "reply", nat_reply)), 0);
    env_def(vm, g, S(vm, "accept"), V_nat(reg_nat(vm, "accept", nat_accept)), 0);
    env_def(vm, g, S(vm, "send"), V_nat(reg_nat(vm, "send", nat_send)), 0);
    env_def(vm, g, S(vm, "close"), V_nat(reg_nat(vm, "close", nat_close)), 0);
    env_def(vm, g, S(vm, "route"), V_nat(reg_nat(vm, "route", nat_route)), 0);
    env_def(vm, g, S(vm, "dispatch"), V_nat(reg_nat(vm, "dispatch", nat_dispatch)), 0);
}
#else   /* нет сокетов */
static int srv_next(VM *vm, Value *out) { (void)vm; (void)out; return 0; }
static void srv_close_all(VM *vm) { (void)vm; }
static void srv_foreach(VM *vm, Value f, int line, int inl) { (void)vm; (void)f; (void)line; (void)inl; }
static Value nat_http_listen(VM *vm, Value *a, int n) { (void)a; (void)n; return V_err(vm, "server is not supported on this platform"); }
static void srv_register(VM *vm, Obj *ho) { obj_set(vm, ho, S(vm, "listen"), V_nat(reg_nat(vm, "http.listen", nat_http_listen))); obj_set(vm, ho, S(vm, "serve"), V_nat(reg_nat(vm, "http.listen", nat_http_listen))); }
#endif
/* ===== e2_closed ===== */
#define malloc(n) gm_malloc(n)
#define calloc(a, b) gm_calloc(a, b)
#define realloc(p, n) gm_realloc(p, n)
#define free(p) gm_free(p)
/* Замкнутые формулы вместо перебора: range(...).map(f)...filter(p)....sum() / .count() считаются без прохода по элементам,
   если f — многочлен степени <= 3 от элемента, а p — набор сравнений многочленов и условий вида (...) % m == r, связанных and/or/not.
   Результат — тот же, что у обычного вычисления (точная арифметика в 128 битах; при любом сомнении возвращается 0 — считает обычный путь).
   Одинаково работает в интерпретаторе и под JIT. Выключается PRISM_CLOSED=0 / --no-closed. */
typedef __int128 i128;
#define CL_MAXM 4096
#define CL_NEG_INF INT64_MIN
#define CL_POS_INF INT64_MAX
typedef struct CPoly { i128 c[5]; int d; } CPoly;   /* c[0] + c[1]*x + ... ; d — степень (>= 0) */
typedef struct CSet { int64_t L, H; int M; uint8_t bm[CL_MAXM]; int hasbm; } CSet;   /* x in [L, H] и (hasbm ? bm[x mod M] : всё) */
typedef struct CS { VM *vm; Env *env; Str *pn; CPoly P; int ok; Str *forbid[8]; int nforbid; } CS;   /* forbid — переменные, которые тело цикла меняет: читать их как константы нельзя */

static int closed_on(void) {
    static int on = -1;
    if (g_watching) return 0;
    if (on < 0) { const char *e = getenv("PRISM_CLOSED"); on = e ? atoi(e) != 0 : 1; }
    return on;
}
static i128 c_add(CS *s, i128 a, i128 b) { i128 r; if (__builtin_add_overflow(a, b, &r)) { s->ok = 0; return 0; } return r; }
static i128 c_sub(CS *s, i128 a, i128 b) { i128 r; if (__builtin_sub_overflow(a, b, &r)) { s->ok = 0; return 0; } return r; }
static i128 c_mul(CS *s, i128 a, i128 b) { i128 r; if (__builtin_mul_overflow(a, b, &r)) { s->ok = 0; return 0; } return r; }
static i128 c_fdiv(i128 a, i128 b) { i128 q = a / b; if ((a % b != 0) && ((a < 0) != (b < 0))) q--; return q; }
static i128 c_cdiv(i128 a, i128 b) { return -c_fdiv(-a, b); }
static i128 c_fmod(i128 a, i128 m) { i128 r = a % m; if (r != 0 && ((r < 0) != (m < 0))) r += m; return r; }
static int64_t c_gcd64(int64_t a, int64_t b) { while (b) { int64_t t = a % b; a = b; b = t; } return a < 0 ? -a : a; }

static int c_isparam(CS *s, Node *n) { return n->type == N_IDENT && n->name == s->pn; }
/* значение внешней переменной-целого (None → ok=0) */
static i128 c_outer(CS *s, Node *n) {
    for (int i = 0; i < s->nforbid; i++) if (s->forbid[i] == n->name) { s->ok = 0; return 0; }
    int cr = 0; Var *v = env_find_o(s->env, n->name, &cr, s->vm->own);
    if (!v || v->v.t != T_INT) { s->ok = 0; return 0; }
    return v->v.u.i;
}
static CPoly cp_const(i128 v) { CPoly p; memset(&p, 0, sizeof p); p.c[0] = v; return p; }
static CPoly cp_op(CS *s, int op, CPoly a, CPoly b) {
    CPoly r; memset(&r, 0, sizeof r);
    if (op == OP_MUL) {
        if (a.d + b.d > 4) { s->ok = 0; return r; }
        for (int i = 0; i <= a.d; i++) for (int j = 0; j <= b.d; j++) r.c[i + j] = c_add(s, r.c[i + j], c_mul(s, a.c[i], b.c[j]));
        r.d = a.d + b.d;
    } else {
        r.d = a.d > b.d ? a.d : b.d;
        for (int i = 0; i <= r.d; i++) r.c[i] = op == OP_ADD ? c_add(s, a.c[i], b.c[i]) : c_sub(s, a.c[i], b.c[i]);
    }
    while (r.d > 0 && r.c[r.d] == 0) r.d--;
    return r;
}
static i128 cp_eval(CS *s, CPoly *p, i128 x) { i128 r = 0; for (int i = p->d; i >= 0; i--) r = c_add(s, c_mul(s, r, x), p->c[i]); return r; }
/* выражение как многочлен от элемента (без % и сравнений) */
static CPoly c_poly(CS *s, Node *n) {
    if (!s->ok) return cp_const(0);
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) { s->ok = 0; return cp_const(0); } return cp_const(n->v.u.i);
        case N_IDENT: if (c_isparam(s, n)) return s->P; return cp_const(c_outer(s, n));
        case N_UN: if (n->op != OP_NEG) { s->ok = 0; return cp_const(0); } { CPoly a = c_poly(s, n->a); return cp_op(s, OP_SUB, cp_const(0), a); }
        case N_BIN:
            if (n->op != OP_ADD && n->op != OP_SUB && n->op != OP_MUL) { s->ok = 0; return cp_const(0); }
            { CPoly a = c_poly(s, n->a), b = c_poly(s, n->b); if (!s->ok) return cp_const(0); CPoly r = cp_op(s, n->op, a, b); if (r.d > 3) s->ok = 0; return r; }
        default: s->ok = 0; return cp_const(0);
    }
}
/* значение выражения (с %) при конкретном x */
static i128 c_eval(CS *s, Node *n, i128 x) {
    if (!s->ok) return 0;
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) { s->ok = 0; return 0; } return n->v.u.i;
        case N_IDENT: if (c_isparam(s, n)) return cp_eval(s, &s->P, x); return c_outer(s, n);
        case N_UN: if (n->op != OP_NEG) { s->ok = 0; return 0; } return c_sub(s, 0, c_eval(s, n->a, x));
        case N_BIN: {
            i128 a = c_eval(s, n->a, x), b = c_eval(s, n->b, x); if (!s->ok) return 0;
            switch (n->op) {
                case OP_ADD: return c_add(s, a, b);
                case OP_SUB: return c_sub(s, a, b);
                case OP_MUL: return c_mul(s, a, b);
                case OP_MOD: if (b == 0) { s->ok = 0; return 0; } return c_fmod(a, b);
                default: s->ok = 0; return 0;
            }
        }
        default: s->ok = 0; return 0;
    }
}
/* период выражения по x: 1 — константа, m > 1 — зависит только от x mod m, 0 — зависит от x иначе (многочлен) */
static int64_t c_period(CS *s, Node *n) {
    if (!s->ok) return 0;
    switch (n->type) {
        case N_INT: return 1;
        case N_IDENT: if (c_isparam(s, n)) return s->P.d == 0 ? 1 : 0; return 1;
        case N_UN: return c_period(s, n->a);
        case N_BIN: {
            int64_t a = c_period(s, n->a);
            if (n->op == OP_MOD) {
                i128 m = c_eval(s, n->b, 0); if (!s->ok || c_period(s, n->b) != 1 || m <= 0 || m > CL_MAXM) { s->ok = 0; return 0; }
                return a ? a : (int64_t)m;
            }
            int64_t b = c_period(s, n->b);
            if (!a || !b) return 0;
            { int64_t g = c_gcd64(a, b); i128 l = (i128)a / g * b; if (l > CL_MAXM) { s->ok = 0; return 0; } return (int64_t)l; }
        }
        default: s->ok = 0; return 0;
    }
}
static void cs_all(CSet *t) { memset(t, 0, sizeof *t); t->L = CL_NEG_INF; t->H = CL_POS_INF; t->M = 1; }
static void cs_empty(CSet *t) { cs_all(t); t->L = 1; t->H = 0; }
static int c_cmp_hold(int op, i128 a, i128 b) {   /* a op b */
    switch (op) { case OP_EQ: return a == b; case OP_NE: return a != b; case OP_LT: return a < b; case OP_GT: return a > b; case OP_LE: return a <= b; default: return a >= b; }
}
static int c_flip(int op) { switch (op) { case OP_LT: return OP_GT; case OP_GT: return OP_LT; case OP_LE: return OP_GE; case OP_GE: return OP_LE; default: return op; } }
static void cs_clip(CSet *t, i128 lo, i128 hi) {   /* [lo, hi] — уже в пределах int64 или бесконечность */
    if (lo > (i128)t->L) t->L = lo > (i128)CL_POS_INF ? CL_POS_INF : (int64_t)lo;
    if (hi < (i128)t->H) t->H = hi < (i128)CL_NEG_INF ? CL_NEG_INF : (int64_t)hi;
    if (lo > (i128)CL_POS_INF || hi < (i128)CL_NEG_INF) { t->L = 1; t->H = 0; }
}
static CSet c_set(CS *s, Node *n);
static CSet c_cmp(CS *s, Node *n) {
    CSet t; cs_all(&t);
    int op = n->op;
    /* 1) обе части — многочлены: разность a*x + b OP 0 */
    CS s2 = *s; CPoly pl = c_poly(&s2, n->a), pr = c_poly(&s2, n->b);
    if (s2.ok) {
        CPoly D = cp_op(&s2, OP_SUB, pl, pr); if (!s2.ok) { s->ok = 0; return t; }
        if (D.d == 0) { if (!c_cmp_hold(op, D.c[0], 0)) cs_empty(&t); return t; }
        if (D.d != 1) { s->ok = 0; return t; }
        i128 a = D.c[1], b = D.c[0];
        if (a < 0) { a = -a; b = -b; op = c_flip(op); }
        i128 nb = -b;   /* a*x OP nb */
        switch (op) {
            case OP_LT: cs_clip(&t, CL_NEG_INF, c_fdiv(nb - 1, a)); break;
            case OP_LE: cs_clip(&t, CL_NEG_INF, c_fdiv(nb, a)); break;
            case OP_GT: cs_clip(&t, c_cdiv(nb + 1, a), CL_POS_INF); break;
            case OP_GE: cs_clip(&t, c_cdiv(nb, a), CL_POS_INF); break;
            case OP_EQ: if (c_fmod(nb, a) != 0) cs_empty(&t); else cs_clip(&t, nb / a, nb / a); break;
            default: if (c_fmod(nb, a) != 0) break; s->ok = 0; break;   /* != c : дополнение точки — не интервал */
        }
        return t;
    }
    /* 2) обе части периодичны (или константы): таблица по x mod M */
    CS s3 = *s; s3.ok = 1;
    int64_t pa = c_period(&s3, n->a), pb = c_period(&s3, n->b);
    if (!s3.ok || !pa || !pb) { s->ok = 0; return t; }
    int64_t g = c_gcd64(pa, pb); i128 l = (i128)pa / g * pb; if (l > CL_MAXM) { s->ok = 0; return t; }
    t.M = (int)l; t.hasbm = 1;
    for (int r = 0; r < t.M && s3.ok; r++) { i128 va = c_eval(&s3, n->a, r), vb = c_eval(&s3, n->b, r); t.bm[r] = (uint8_t)c_cmp_hold(op, va, vb); }
    if (!s3.ok) s->ok = 0;
    return t;
}
static int cs_same_iv(const CSet *a, const CSet *b) { return a->L == b->L && a->H == b->H; }
static CSet c_set(CS *s, Node *n) {
    CSet t; cs_all(&t);
    if (!s->ok) return t;
    if (n->type == N_BOOL) { if (!n->v.u.b) cs_empty(&t); return t; }
    if (n->type == N_UN && n->op == OP_NOT) {
        CSet a = c_set(s, n->a); if (!s->ok) return t;
        if (a.L > a.H) { cs_all(&t); return t; }
        if (!a.hasbm) {
            if (a.L == CL_NEG_INF && a.H == CL_POS_INF) { cs_empty(&t); return t; }
            if (a.L == CL_NEG_INF) { t.L = a.H + 1; return t; }
            if (a.H == CL_POS_INF) { t.H = a.L - 1; return t; }
            s->ok = 0; return t;
        }
        if (a.L == CL_NEG_INF && a.H == CL_POS_INF) { t = a; for (int r = 0; r < t.M; r++) t.bm[r] = !t.bm[r]; return t; }
        s->ok = 0; return t;
    }
    if (n->type == N_BIN && (n->op == OP_AND || n->op == OP_OR)) {
        CSet a = c_set(s, n->a), b = c_set(s, n->b); if (!s->ok) return t;
        if (n->op == OP_AND) {
            if (a.L > a.H || b.L > b.H) { cs_empty(&t); return t; }
            t.L = a.L > b.L ? a.L : b.L; t.H = a.H < b.H ? a.H : b.H;
            if (a.hasbm || b.hasbm) {
                int64_t g = c_gcd64(a.M, b.M); i128 l = (i128)a.M / g * b.M; if (l > CL_MAXM) { s->ok = 0; return t; }
                t.M = (int)l; t.hasbm = 1;
                for (int r = 0; r < t.M; r++) t.bm[r] = (uint8_t)((a.hasbm ? a.bm[r % a.M] : 1) && (b.hasbm ? b.bm[r % b.M] : 1));
            }
            return t;
        }
        if (a.L > a.H) return b;
        if (b.L > b.H) return a;
        if (!cs_same_iv(&a, &b)) {   /* объединение разных интервалов — не наш вид (кроме «всё» с одной стороны) */
            if (!a.hasbm && a.L == CL_NEG_INF && a.H == CL_POS_INF) return a;
            if (!b.hasbm && b.L == CL_NEG_INF && b.H == CL_POS_INF) return b;
            s->ok = 0; return t;
        }
        t.L = a.L; t.H = a.H;
        if (!a.hasbm || !b.hasbm) return t;   /* одно из условий — «всё» на этом интервале */
        { int64_t g = c_gcd64(a.M, b.M); i128 l = (i128)a.M / g * b.M; if (l > CL_MAXM) { s->ok = 0; return t; }
          t.M = (int)l; t.hasbm = 1; for (int r = 0; r < t.M; r++) t.bm[r] = (uint8_t)(a.bm[r % a.M] || b.bm[r % b.M]); }
        return t;
    }
    if (n->type == N_BIN && (n->op == OP_EQ || n->op == OP_NE || n->op == OP_LT || n->op == OP_GT || n->op == OP_LE || n->op == OP_GE)) return c_cmp(s, n);
    s->ok = 0; return t;
}
/* простая функция одного аргумента-выражение */
static Clause *c_fn_clause(Fn *f) {
    if (f->target || f->multi || f->ncl != 1) return NULL;
    Clause *cl = &f->cl[0];
    if (!cl->simple) clause_classify(cl);
    if (cl->simple != 1 || cl->async || cl->np != 1 || cl->isBlock || !cl->expr) return NULL;
    return cl;
}
/* i128 → Value, если помещается в int64 */
static int c_tovalue(i128 r, Value *out) {
    if (r > (i128)INT64_MAX || r < (i128)INT64_MIN) return 0;
    *out = V_int((int64_t)r); return 1;
}
/* Σ P(x) (isum) или количество элементов по x = lo + st*k, k < K, x из множества S; 0 — не удалось (считает обычный путь) */
static int c_reduce(CS *cs_, int64_t lo, int64_t st, i128 K, CSet *Sp, CPoly *Pp, int isum, i128 *res) {
    CS cs = *cs_; CSet S = *Sp; cs.P = *Pp;
    /* ограничение интервала → диапазон индексов k, x = lo + st*k */
    i128 kmin = 0, kmax = K - 1;
    if (S.L > S.H) { kmax = -1; }
    else {
        if (S.L != CL_NEG_INF) { i128 k = c_cdiv((i128)S.L - lo, st); if (k > kmin) kmin = k; }
        if (S.H != CL_POS_INF) { i128 k = c_fdiv((i128)S.H - lo, st); if (k < kmax) kmax = k; }
    }
    i128 cnt = 0, sum = 0;
    if (kmax >= kmin) {
        int Mk = 1; int64_t sm = c_gcd64(S.hasbm ? S.M : 1, st);
        if (S.hasbm) { Mk = S.M / (int)sm; if (K < 2 * (i128)S.M) return 0; }
        int jn = Mk; if ((i128)jn > kmax - kmin + 1) jn = (int)(kmax - kmin + 1);
        for (i128 jj = 0; jj < jn; jj++) {
            i128 j = (kmin / Mk) * Mk + jj;   /* класс по модулю Mk, начиная с kmin */
            /* перебираем остатки по модулю Mk: r = (kmin + jj) mod Mk */
            i128 r = c_fmod(kmin + jj, Mk);
            i128 xr = c_fmod((i128)lo + (i128)st * r, S.hasbm ? S.M : 1);
            if (S.hasbm && !S.bm[xr]) continue;
            (void)j;
            i128 t0 = c_cdiv(kmin - r, Mk), t1 = c_fdiv(kmax - r, Mk);
            if (t1 < t0) continue;
            i128 nt = t1 - t0 + 1;
            cnt = c_add(&cs, cnt, nt);
            if (isum) {
                /* x = lo + st*(r + Mk*t) = A + B*t ; элемент = P(x) = Q(t) */
                CPoly lin = cp_const(0); lin.d = 1; lin.c[0] = c_add(&cs, lo, c_mul(&cs, st, r)); lin.c[1] = c_mul(&cs, st, Mk);
                CPoly Q = cp_const(0); CPoly pw = cp_const(1);   /* Q = sum P.c[e] * lin^e */
                for (int e = 0; e <= cs.P.d && cs.ok; e++) { CPoly term = pw; for (int z = 0; z <= term.d; z++) term.c[z] = c_mul(&cs, term.c[z], cs.P.c[e]); Q = cp_op(&cs, OP_ADD, Q, term); if (e < cs.P.d) pw = cp_op(&cs, OP_MUL, pw, lin); }
                /* Σ_{t=t0}^{t1} t^e через F_e(n) = Σ_{t<n} t^e */
                for (int e = 0; e <= Q.d && cs.ok; e++) {
                    i128 hi1 = t1 + 1, lo1 = t0, F1, F0;
                    #define CL_F(nv, e, out) do { i128 nn = (nv); switch (e) { \
                        case 0: out = nn; break; \
                        case 1: out = c_mul(&cs, nn, nn - 1) / 2; break; \
                        case 2: { i128 u = c_mul(&cs, nn - 1, nn); u = c_mul(&cs, u, 2 * nn - 1); out = u / 6; break; } \
                        case 3: { i128 u = c_mul(&cs, nn, nn - 1) / 2; out = c_mul(&cs, u, u); break; } \
                        default: { i128 m_ = nn - 1, u = c_mul(&cs, m_, m_ + 1); u = c_mul(&cs, u, 2 * m_ + 1); out = c_mul(&cs, u, 3 * c_mul(&cs, m_, m_ + 1) - 1) / 30; break; } } } while (0)
                    CL_F(hi1, e, F1); CL_F(lo1, e, F0);
                    sum = c_add(&cs, sum, c_mul(&cs, Q.c[e], c_sub(&cs, F1, F0)));
                }
            }
        }
    }
    if (!cs.ok) return 0;
    *res = isum ? sum : cnt;
    return 1;
}
static int closed_term_try(VM *vm, Value src, const char *m, Value *a, int n, Value *out) {
    if (src.t != T_STREAM || !closed_on()) return 0;
    int isum = !strcmp(m, "sum"), icount = !strcmp(m, "count");
    if (!isum && !icount) return 0;
    if (n > 1 || (isum && n != 0) || (n == 1 && a[0].t != T_FN)) return 0;
    /* цепочка map/filter от range */
    Value chain[8], cur = src; int ns = 0;
    while (cur.t == T_STREAM && (cur.u.sm->kind == SK_MAP || cur.u.sm->kind == SK_FILTER)) {
        if (ns >= 7 || cur.u.sm->f.t != T_FN) return 0;
        chain[ns++] = cur; cur = cur.u.sm->up;
    }
    if (cur.t != T_STREAM || cur.u.sm->kind != SK_RANGE) return 0;
    Stream *rs = cur.u.sm;
    if (!rs->hasE || rs->st <= 0) return 0;
    int64_t lo = rs->s, hi = rs->e, st = rs->st;
    if (hi <= lo) return 0;   /* пусто: пусть считает обычный путь (дёшево) */
    i128 K = ((i128)hi - lo + st - 1) / st;
    if (K < 64) return 0;
    CS cs; memset(&cs, 0, sizeof cs); cs.vm = vm; cs.ok = 1; cs.P = cp_const(0); cs.P.d = 1; cs.P.c[1] = 1;
    CSet S; cs_all(&S);
    int tot = ns + (n == 1 ? 1 : 0);
    for (int q = 0; q < tot && cs.ok; q++) {
        Fn *f; int kind;
        if (q < ns) { Stream *sm = chain[ns - 1 - q].u.sm; f = sm->f.u.fn; kind = sm->kind; } else { f = a[0].u.fn; kind = SK_FILTER; }
        Clause *cl = c_fn_clause(f); if (!cl) return 0;
        cs.env = f->env; cs.pn = cl->params[0]->name;
        if (kind == SK_MAP) { CPoly np = c_poly(&cs, cl->expr); if (!cs.ok) return 0; cs.P = np; }
        else {
            CSet t = c_set(&cs, cl->expr); if (!cs.ok) return 0;
            /* S = S and t */
            if (S.L > S.H || t.L > t.H) { cs_empty(&S); continue; }
            if (t.L > S.L) S.L = t.L;
            if (t.H < S.H) S.H = t.H;
            if (t.hasbm) {
                int64_t g = c_gcd64(S.M, t.M); i128 l = (i128)S.M / g * t.M; if (l > CL_MAXM) return 0;
                CSet u = S; u.M = (int)l; u.hasbm = 1;
                for (int r = 0; r < u.M; r++) u.bm[r] = (uint8_t)((S.hasbm ? S.bm[r % S.M] : 1) && t.bm[r % t.M]);
                S = u;
            }
        }
    }
    if (!cs.ok) return 0;
    i128 resv;
    if (!c_reduce(&cs, lo, st, K, &S, &cs.P, isum, &resv)) return 0;
    if (!c_tovalue(resv, out)) return 0;
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[closed] %s over %lld elements\n", m, (long long)K);
    return 1;
}

/* цикл range(...)::i -> тело, где тело — только `v += E` / `v -= E` (E — многочлен от i), в том числе под `is условие -> … else -> none`.
   Все изменения считаются заранее и применяются, только если получилось всё. 1 — цикл выполнен целиком. */
typedef struct CAcc { Var *v; int sign; CPoly E; CSet S; int has; } CAcc;
static int closed_loop_try(VM *vm, Clause *c, Env *fenv, Iter *it);
static int closed_loop_nest(VM *vm, Clause *c, Env *fenv, Iter *it);
static int closed_loop_tri(VM *vm, Clause *c, Env *fenv, Iter *it);
static int closed_loop_rec(VM *vm, Clause *c, Env *fenv, Iter *it);
static int closed_loop_acc(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (!closed_on() || it->kind != SK_RANGE || !it->hasE || it->st <= 0 || vm->wid != 0) return 0;
    int64_t lo = it->i, hi = it->e, st = it->st;
    if (hi <= lo) return 0;
    i128 K = ((i128)hi - lo + st - 1) / st; if (K < 64) return 0;
    Node *body[8]; int nb = 0;
    if (c->isBlock) { if (c->nbody < 1 || c->nbody > 8) return 0; for (int i = 0; i < c->nbody; i++) body[nb++] = c->body[i]; }
    else if (c->expr) body[nb++] = c->expr; else return 0;
    CS cs; memset(&cs, 0, sizeof cs); cs.vm = vm; cs.env = fenv; cs.pn = c->params[0]->name; cs.ok = 1; cs.P = cp_const(0); cs.P.d = 1; cs.P.c[1] = 1;
    /* 1) цели присваиваний (имена, которые нельзя читать как константы) */
    struct { Node *asg; Node *cond; } items[8]; int ni = 0;
    for (int i = 0; i < nb; i++) {
        Node *st1 = body[i];
        if (st1->type == N_ASSIGN) { if (ni >= 8) return 0; items[ni].asg = st1; items[ni++].cond = NULL; }
        else if (st1->type == N_IS) {
            /* is условие -> присваивание [else -> none] */
            if (st1->n < 1 || st1->n > 2) return 0;
            Node *a0 = st1->list[0]; if (!a0->a) return 0;
            Node *as = a0->flag ? (a0->n == 1 ? a0->list[0] : NULL) : a0->b;   /* одна строка или блок из одной строки */
            if (!as || as->type != N_ASSIGN) return 0;
            if (st1->n == 2) { Node *a1 = st1->list[1]; Node *e1 = a1->flag ? (a1->n == 1 ? a1->list[0] : NULL) : a1->b; if (a1->a || !e1 || e1->type != N_NONE) return 0; }
            if (ni >= 8) return 0; items[ni].asg = as; items[ni++].cond = a0->a;
        } else return 0;
    }
    Var *vars[8]; int sg[8];
    for (int i = 0; i < ni; i++) {
        Node *a = items[i].asg;
        if ((a->op != 2 && a->op != 3) || a->a->type != N_IDENT || a->a->name == cs.pn) return 0;
        for (int j = 0; j < i; j++) if (vars[j]->name == a->a->name) return 0;
        int cr = 0; Var *v = env_find_o(fenv, a->a->name, &cr, vm->own);
        if (!v || v->v.t != T_INT || !v->mut || v->frozen || (cr & 1) || (v >= vm->globals->vars && v < vm->globals->vars + vm->globals->n)) return 0;
        vars[i] = v; sg[i] = a->op == 2 ? 1 : -1; cs.forbid[cs.nforbid++] = a->a->name;
    }
    /* 2) для каждого присваивания: условие → множество, правая часть → многочлен */
    i128 delta[8];
    for (int i = 0; i < ni; i++) {
        CSet S; cs_all(&S);
        if (items[i].cond) { S = c_set(&cs, items[i].cond); if (!cs.ok) return 0; }
        CPoly E = c_poly(&cs, items[i].asg->b); if (!cs.ok) return 0;
        CPoly X = cp_const(0); X.d = 1; X.c[1] = 1;
        i128 sm;
        if (S.L > S.H) sm = 0;
        else if (!c_reduce(&cs, lo, st, K, &S, &E, 1, &sm)) return 0;
        delta[i] = sg[i] > 0 ? sm : -sm; (void)X;
    }
    for (int i = 0; i < ni; i++) { i128 nv = (i128)vars[i]->v.u.i + delta[i]; if (nv > (i128)INT64_MAX || nv < (i128)INT64_MIN) return 0; }
    for (int i = 0; i < ni; i++) vars[i]->v = V_int((int64_t)((i128)vars[i]->v.u.i + delta[i]));
    it->done = 1;
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[closed] loop of %lld iterations, %d assignments\n", (long long)K, ni);
    return 1;
}

/* ---------------------------------------------------------------- автомемоизация чистых рекурсивных функций
   Функция подходит, если в ней >= 2 рекурсивных вызова себя (перекрывающиеся подзадачи), все аргументы — целые, а тело использует только
   параметры, локальные имена, числа, арифметику/сравнения/логику, is/return и abs/min/max/div/gcd/int. Результаты (целые/логические)
   запоминаются по набору аргументов; если за первые обращения повторов почти нет — память освобождается и функция вызывается как раньше. */
typedef struct MemoE { int64_t k[3]; Value v; uint8_t used; } MemoE;
typedef struct Memo { MemoE *e; size_t cap, n; uint64_t hits, miss; } Memo;
typedef struct MS { VM *vm; Fn *fn; Clause *c; Str *loc[16]; int nloc; int selfc; int ok; } MS;
static int ms_isloc(MS *s, Str *n) { for (int i = 0; i < s->c->np; i++) if (s->c->params[i]->name == n) return 1; for (int i = 0; i < s->nloc; i++) if (s->loc[i] == n) return 1; return 0; }
static void ms_scan(MS *s, Node *n) {
    if (!s->ok || !n) return;
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) s->ok = 0; return;
        case N_BOOL: case N_NONE: return;
        case N_IDENT: if (!ms_isloc(s, n->name)) s->ok = 0; return;
        case N_UN: ms_scan(s, n->a); return;
        case N_BIN:
            switch (n->op) { case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD: case OP_EQ: case OP_NE: case OP_LT: case OP_GT: case OP_LE: case OP_GE: case OP_AND: case OP_OR: case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR: break; default: s->ok = 0; return; }
            ms_scan(s, n->a); ms_scan(s, n->b); return;
        case N_RETURN: ms_scan(s, n->a); return;
        case N_ASSIGN:
            if (n->op != 1 || n->a->type != N_IDENT || s->nloc >= 16) { s->ok = 0; return; }
            { int cr = 0; Str *nm = n->a->name; if (!ms_isloc(s, nm) && env_find_o(s->fn->env, nm, &cr, s->vm->own)) { s->ok = 0; return; } if (!ms_isloc(s, nm)) s->loc[s->nloc++] = nm; }
            ms_scan(s, n->b); return;
        case N_IS:
            for (int i = 0; i < n->n && s->ok; i++) {
                Node *arm = n->list[i]; ms_scan(s, arm->a);
                if (arm->flag) { for (int j = 0; j < arm->n; j++) ms_scan(s, arm->list[j]); } else ms_scan(s, arm->b);
            }
            return;
        case N_CALL: {
            if (n->a->type != N_IDENT) { s->ok = 0; return; }
            Str *nm = n->a->name;
            if (!ms_isloc(s, nm)) {
                int cr = 0; Var *v = env_find_o(s->fn->env, nm, &cr, s->vm->own);
                if (!v) { s->ok = 0; return; }
                if (v->v.t == T_FN && v->v.u.fn == s->fn) { if (n->n != s->c->np) { s->ok = 0; return; } s->selfc++; }
                else if (v->v.t == T_NAT && NATNAMES[v->v.u.nat] && (!strcmp(NATNAMES[v->v.u.nat], "abs") || !strcmp(NATNAMES[v->v.u.nat], "min") || !strcmp(NATNAMES[v->v.u.nat], "max") || !strcmp(NATNAMES[v->v.u.nat], "div") || !strcmp(NATNAMES[v->v.u.nat], "gcd") || !strcmp(NATNAMES[v->v.u.nat], "int"))) { }
                else { s->ok = 0; return; }
            } else { s->ok = 0; return; }
            for (int i = 0; i < n->n; i++) ms_scan(s, n->list[i]);
            return;
        }
        default: s->ok = 0; return;
    }
}
static int memo_ok(VM *vm, Clause *c, Fn *fn) {
    if (c->mstate) return c->mstate == 1;
    c->mstate = 2;
    if (!closed_on() || c->async || c->simple != 1 || c->np < 1 || c->np > 3) return 0;
    MS s; memset(&s, 0, sizeof s); s.vm = vm; s.fn = fn; s.c = c; s.ok = 1;
    if (c->isBlock) { for (int i = 0; i < c->nbody; i++) ms_scan(&s, c->body[i]); } else ms_scan(&s, c->expr);
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[memo] %s: ok=%d selfcalls=%d\n", fn->name ? fn->name->s : "?", s.ok, s.selfc);
    if (!s.ok || s.selfc < 2) return 0;
    c->mstate = 1; return 1;
}
static uint64_t memo_hash(const int64_t *k, int np) { uint64_t h = 1469598103934665603ULL; for (int i = 0; i < np; i++) { h ^= (uint64_t)k[i] + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); h *= 1099511628211ULL; } h ^= h >> 29; return h; }
static Value memo_plain(VM *vm, Clause *c, Fn *fn, Value *av, int np) {
    if (!c->vmstate && vm->wid == 0) vm_try_compile(vm, c, fn->env);
    if (c->vmstate == 1 && VM_OK(c, 0)) {
        if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
        Value r = vm_exec(vm, c->code, fn->env, av, np, 0);
        vm->depth--; return r;
    }
    if (++vm->depth > vm->maxdepth) { vm->depth = 0; fail(vm, 0, "RecursionError: maximum recursion depth exceeded"); }
    Env *e2 = env_new(vm, fn->env, 0);
    for (int i = 0; i < np; i++) { Var *x = &e2->inl[i]; x->name = c->params[i]->name; MARK_MUT(x->name); x->v = av[i]; x->mut = 1; x->param = 1; x->frozen = 0; x->w = 0; }
    e2->n = np;
    Value result = run_clause(vm, c, e2);
    env_release(vm, e2); vm->depth--;
    return result;
}
#define MEMO_MAX (1u << 20)
static Value memo_call(VM *vm, Clause *c, Fn *fn, Value *av, int np) {
    int64_t k[3] = {0, 0, 0}; int keyed = 1;
    for (int i = 0; i < np; i++) { if (av[i].t != T_INT) keyed = 0; else k[i] = av[i].u.i; }
    Memo *m = (Memo *)c->memo;
    if (keyed) {
        if (!m) { m = (Memo *)calloc(1, sizeof *m); if (!m) return memo_plain(vm, c, fn, av, np); m->cap = 1024; m->e = (MemoE *)calloc(m->cap, sizeof(MemoE)); if (!m->e) { free(m); return memo_plain(vm, c, fn, av, np); } c->memo = m; }
        size_t i = memo_hash(k, np) & (m->cap - 1);
        while (m->e[i].used) {
            MemoE *e = &m->e[i];
            if (e->k[0] == k[0] && e->k[1] == k[1] && e->k[2] == k[2]) { m->hits++; return e->v; }
            i = (i + 1) & (m->cap - 1);
        }
        m->miss++;
    }
    Value r = memo_plain(vm, c, fn, av, np);
    if (keyed && !vm->ctl && r.t == T_BIG && r.u.big->n <= 64) {   /* большое число копируется из арены в постоянную память (не освобождается) */
        Big *src = r.u.big; Big *cp = (Big *)malloc(sizeof(Big) + sizeof(uint32_t) * (size_t)src->n);
        if (cp) { memcpy(cp, src, sizeof(Big) + sizeof(uint32_t) * (size_t)src->n); Value cv = r; cv.u.big = cp; r = cv; }
    }
    if (keyed && !vm->ctl && (r.t == T_INT || r.t == T_BOOL || r.t == T_BIG)) {
        m = (Memo *)c->memo;
        if (m && m->n < MEMO_MAX) {
            if ((m->n + 1) * 2 > m->cap) {   /* рост таблицы вдвое */
                size_t nc = m->cap * 2; MemoE *ne = (MemoE *)calloc(nc, sizeof(MemoE));
                if (ne) {
                    for (size_t q = 0; q < m->cap; q++) if (m->e[q].used) { size_t j = memo_hash(m->e[q].k, np) & (nc - 1); while (ne[j].used) j = (j + 1) & (nc - 1); ne[j] = m->e[q]; }
                    free(m->e); m->e = ne; m->cap = nc;
                }
            }
            if ((m->n + 1) * 2 <= m->cap) {
                size_t i = memo_hash(k, np) & (m->cap - 1);
                while (m->e[i].used) i = (i + 1) & (m->cap - 1);
                m->e[i].k[0] = k[0]; m->e[i].k[1] = k[1]; m->e[i].k[2] = k[2]; m->e[i].v = r; m->e[i].used = 1; m->n++;
            }
        }
        if (m && m->miss >= 20000 && m->hits * 8 < m->miss) { free(m->e); free(m); c->memo = NULL; c->mstate = 2; }   /* повторов почти нет — кэш не окупается */
    }
    return r;
}

/* ---------------------------------------------------------------- линейные рекуррентности
   range(n)::i -> тело из присваиваний `v := аффинное выражение от переменных-состояний` (временные имена внутри тела разрешены),
   если у всех присваиваний состояния один и тот же внешний `% M` — или его нет вообще. Итерация — матрица (k+1)x(k+1), n итераций — быстрое возведение в степень. */
#define CR_K 4
typedef struct CAff { i128 c[CR_K + 1]; } CAff;   /* коэффициенты при переменных состояния и свободный член (последний) */
typedef struct CRec { CS *cs; int k; Str *tn[8]; CAff tv[8]; int nt; Str *sn[CR_K]; CAff cur[CR_K]; } CRec;
static int cr_isconst(CRec *r, CAff *a) { for (int i = 0; i < r->k; i++) if (a->c[i]) return 0; return 1; }
static CAff cr_expr(CRec *r, Node *n) {
    CAff z; memset(&z, 0, sizeof z);
    CS *s = r->cs; if (!s->ok) return z;
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) { s->ok = 0; return z; } z.c[r->k] = n->v.u.i; return z;
        case N_IDENT:
            if (n->name == s->pn) { s->ok = 0; return z; }
            for (int i = 0; i < r->k; i++) if (r->sn[i] == n->name) return r->cur[i];
            for (int i = 0; i < r->nt; i++) if (r->tn[i] == n->name) return r->tv[i];
            z.c[r->k] = c_outer(s, n); return z;
        case N_UN: if (n->op != OP_NEG) { s->ok = 0; return z; } { CAff a = cr_expr(r, n->a); for (int i = 0; i <= r->k; i++) a.c[i] = c_sub(s, 0, a.c[i]); return a; }
        case N_BIN: {
            if (n->op != OP_ADD && n->op != OP_SUB && n->op != OP_MUL) { s->ok = 0; return z; }
            CAff a = cr_expr(r, n->a), b = cr_expr(r, n->b); if (!s->ok) return z;
            if (n->op == OP_MUL) {
                CAff *cst = cr_isconst(r, &a) ? &a : cr_isconst(r, &b) ? &b : NULL, *oth = cst == &a ? &b : &a;
                if (!cst) { s->ok = 0; return z; }
                for (int i = 0; i <= r->k; i++) z.c[i] = c_mul(s, cst->c[r->k], oth->c[i]);
                return z;
            }
            for (int i = 0; i <= r->k; i++) z.c[i] = n->op == OP_ADD ? c_add(s, a.c[i], b.c[i]) : c_sub(s, a.c[i], b.c[i]);
            return z;
        }
        default: s->ok = 0; return z;
    }
}
typedef struct CMat { i128 m[CR_K + 1][CR_K + 1]; } CMat;
static CMat cm_mul(CS *s, int d, CMat *a, CMat *b, i128 M) {
    CMat r; memset(&r, 0, sizeof r);
    for (int i = 0; i < d; i++) for (int j = 0; j < d; j++) {
        i128 acc = 0;
        for (int q = 0; q < d && s->ok; q++) { i128 t = c_mul(s, a->m[i][q], b->m[q][j]); acc = c_add(s, acc, M ? c_fmod(t, M) : t); }
        r.m[i][j] = M ? c_fmod(acc, M) : acc;
    }
    return r;
}
static int closed_loop_rec(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (it->kind != SK_RANGE || !it->hasE || it->st <= 0 || vm->wid != 0) return 0;
    Node **body; int nbody; Node *one;
    if (c->isBlock) { body = c->body; nbody = c->nbody; } else { one = c->expr; body = &one; nbody = 1; if (!one) return 0; }
    if (nbody < 1 || nbody > 8) return 0;
    int64_t lo = it->i, hi = it->e, st = it->st; if (hi <= lo) return 0;
    i128 K = ((i128)hi - lo + st - 1) / st; if (K < 64) return 0;
    CS cs; memset(&cs, 0, sizeof cs); cs.vm = vm; cs.env = fenv; cs.pn = c->params[0]->name; cs.ok = 1;
    CRec r; memset(&r, 0, sizeof r); r.cs = &cs;
    Var *sv[CR_K];
    /* какие имена присваиваются: внешние целые — состояние, остальные — временные */
    Str *seen[8]; int nseen = 0;
    for (int i = 0; i < nbody; i++) {
        Node *st1 = body[i];
        if (st1->type != N_ASSIGN || st1->op != 1 || st1->a->type != N_IDENT || st1->a->name == cs.pn) return 0;
        int dup = 0; for (int j = 0; j < nseen; j++) if (seen[j] == st1->a->name) dup = 1;
        if (dup) continue;
        seen[nseen++] = st1->a->name;
        int cr = 0; Var *v = env_find_o(fenv, st1->a->name, &cr, vm->own);
        if (v) {
            if (v->v.t != T_INT || !v->mut || v->frozen || (cr & 1) || (v >= vm->globals->vars && v < vm->globals->vars + vm->globals->n) || r.k >= CR_K) return 0;
            r.sn[r.k] = st1->a->name; sv[r.k] = v; r.k++;
        }
    }
    if (r.k == 0) return 0;
    for (int i = 0; i < r.k; i++) { memset(&r.cur[i], 0, sizeof(CAff)); r.cur[i].c[i] = 1; cs.forbid[cs.nforbid++] = r.sn[i]; }
    /* выражения состояния читают ТОЛЬКО r.sn / временные / внешние константы: c_outer запрещает имена из forbid, поэтому читаем их через r.cur */
    i128 M = 0, tmod = 0; int nmod = 0, nstate = 0;
    CAff next[CR_K]; int isstate_set[CR_K] = {0};
    for (int i = 0; i < nbody && cs.ok; i++) {
        Node *st1 = body[i], *rhs = st1->b; i128 mm = 0;
        int ti = -1; for (int j = 0; j < r.k; j++) if (r.sn[j] == st1->a->name) ti = j;
        if (rhs->type == N_BIN && rhs->op == OP_MOD) {
            CS probe = cs; mm = c_eval(&probe, rhs->b, 0);
            if (!probe.ok || c_period(&probe, rhs->b) != 1 || mm <= 0 || mm > ((i128)1 << 61)) return 0;
            rhs = rhs->a;
        }
        CAff a = cr_expr(&r, rhs); if (!cs.ok) return 0;
        if (ti >= 0) {
            nstate++; if (mm) { nmod++; if (M && M != mm) return 0; M = mm; }
            r.cur[ti] = a; isstate_set[ti] = 1; next[ti] = a;
        } else {
            if (mm) { if (tmod && tmod != mm) return 0; tmod = mm; }
            int q = -1; for (int j = 0; j < r.nt; j++) if (r.tn[j] == st1->a->name) q = j;
            if (q < 0) { if (r.nt >= 8) return 0; q = r.nt++; r.tn[q] = st1->a->name; }
            r.tv[q] = a;
        }
    }
    if (!cs.ok || (nmod && nmod != nstate) || (tmod && tmod != M)) return 0;
    int k = r.k, d = k + 1;
    CMat A; memset(&A, 0, sizeof A);
    for (int j = 0; j < k; j++) { for (int q = 0; q < d; q++) A.m[j][q] = M ? c_fmod(r.cur[j].c[q], M) : r.cur[j].c[q]; }
    A.m[k][k] = 1;
    CMat P; memset(&P, 0, sizeof P); for (int j = 0; j < d; j++) P.m[j][j] = 1;
    i128 e = K;
    while (e > 0 && cs.ok) { if (e & 1) P = cm_mul(&cs, d, &P, &A, M); e >>= 1; if (e) A = cm_mul(&cs, d, &A, &A, M); }
    if (!cs.ok) return 0;
    i128 out[CR_K];
    for (int j = 0; j < k; j++) {
        i128 acc = 0;
        for (int q = 0; q < d; q++) { i128 x0 = q < k ? (i128)sv[q]->v.u.i : 1; if (M && q < k) x0 = c_fmod(x0, M); i128 t = c_mul(&cs, P.m[j][q], x0); acc = c_add(&cs, acc, M ? c_fmod(t, M) : t); }
        out[j] = M ? c_fmod(acc, M) : acc;
        if (out[j] > (i128)INT64_MAX || out[j] < (i128)INT64_MIN) return 0;
    }
    if (!cs.ok) return 0;
    for (int j = 0; j < k; j++) sv[j]->v = V_int((int64_t)out[j]);
    it->done = 1;
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[closed] recurrence of %lld iterations, %d variables\n", (long long)K, k);
    return 1;
}
static int closed_loop_try(VM *vm, Clause *c, Env *fenv, Iter *it) {
    return closed_loop_acc(vm, c, fenv, it) || closed_loop_rec(vm, c, fenv, it) || closed_loop_nest(vm, c, fenv, it) || closed_loop_tri(vm, c, fenv, it);
}

/* ---------------------------------------------------------------- двойные циклы с независимыми границами (прямоугольник)
   range(a)::i -> range(b)::j -> [is условие ->] v += E(i, j), где границы не зависят от i; условие — сравнения i и j по отдельности
   (интервалы) и периодические части вида (…) % m ...; сумма считается по остаткам i mod M и j mod M. */
#define C2_M 64
typedef struct CP2 { i128 c[4][4]; } CP2;   /* коэффициент при i^p * j^q, p + q <= 3 */
typedef struct C2S { int64_t L[2], H[2]; int M; int hasbm; uint8_t bm[C2_M * C2_M]; } C2S;
typedef struct C2 { CS *s; Str *pn[2]; } C2;
static int c2_var(C2 *c, Node *n) { if (n->type != N_IDENT) return -1; return n->name == c->pn[0] ? 0 : n->name == c->pn[1] ? 1 : -1; }
static CP2 c2_poly(C2 *c, Node *n) {
    CP2 z; memset(&z, 0, sizeof z); CS *s = c->s; if (!s->ok) return z;
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) { s->ok = 0; return z; } z.c[0][0] = n->v.u.i; return z;
        case N_IDENT: { int v = c2_var(c, n); if (v == 0) { z.c[1][0] = 1; return z; } if (v == 1) { z.c[0][1] = 1; return z; } z.c[0][0] = c_outer(s, n); return z; }
        case N_UN: if (n->op != OP_NEG) { s->ok = 0; return z; } { CP2 a = c2_poly(c, n->a); for (int p = 0; p < 4; p++) for (int q = 0; q < 4; q++) a.c[p][q] = c_sub(s, 0, a.c[p][q]); return a; }
        case N_BIN: {
            if (n->op != OP_ADD && n->op != OP_SUB && n->op != OP_MUL) { s->ok = 0; return z; }
            CP2 a = c2_poly(c, n->a), b = c2_poly(c, n->b); if (!s->ok) return z;
            for (int p = 0; p < 4; p++) for (int q = 0; q < 4; q++) {
                if (n->op == OP_MUL) { for (int p2 = 0; p2 + p < 4; p2++) for (int q2 = 0; q2 + q < 4; q2++) { if (!a.c[p][q] || !b.c[p2][q2]) continue; if (p + p2 + q + q2 > 3) { s->ok = 0; return z; } z.c[p + p2][q + q2] = c_add(s, z.c[p + p2][q + q2], c_mul(s, a.c[p][q], b.c[p2][q2])); } }
                else z.c[p][q] = n->op == OP_ADD ? c_add(s, a.c[p][q], b.c[p][q]) : c_sub(s, a.c[p][q], b.c[p][q]);
            }
            return z;
        }
        default: s->ok = 0; return z;
    }
}
static i128 c2_eval(C2 *c, Node *n, i128 i, i128 j) {
    CS *s = c->s; if (!s->ok) return 0;
    switch (n->type) {
        case N_INT: if (n->v.t != T_INT) { s->ok = 0; return 0; } return n->v.u.i;
        case N_IDENT: { int v = c2_var(c, n); if (v == 0) return i; if (v == 1) return j; return c_outer(s, n); }
        case N_UN: if (n->op != OP_NEG) { s->ok = 0; return 0; } return c_sub(s, 0, c2_eval(c, n->a, i, j));
        case N_BIN: {
            i128 a = c2_eval(c, n->a, i, j), b = c2_eval(c, n->b, i, j); if (!s->ok) return 0;
            switch (n->op) { case OP_ADD: return c_add(s, a, b); case OP_SUB: return c_sub(s, a, b); case OP_MUL: return c_mul(s, a, b);
                case OP_MOD: if (b == 0) { s->ok = 0; return 0; } return c_fmod(a, b); default: s->ok = 0; return 0; }
        }
        default: s->ok = 0; return 0;
    }
}
/* i и j входят только под % (период определён), M = НОК модулей; 0 — не подходит */
static int64_t c2_moduli(C2 *c, Node *n, int under) {
    CS *s = c->s; if (!s->ok) return 1;
    switch (n->type) {
        case N_INT: return 1;
        case N_IDENT: if (c2_var(c, n) >= 0 && !under) { s->ok = 0; } return 1;
        case N_UN: return c2_moduli(c, n->a, under);
        case N_BIN: {
            if (n->op == OP_MOD) {
                i128 m = c2_eval(c, n->b, 0, 0); if (!s->ok || m <= 0 || m > C2_M) { s->ok = 0; return 1; }
                int64_t a = c2_moduli(c, n->a, 1); int64_t g = c_gcd64(a, (int64_t)m); return a / g * (int64_t)m;
            }
            int64_t a = c2_moduli(c, n->a, under), b = c2_moduli(c, n->b, under); int64_t g = c_gcd64(a, b); return a / g * b;
        }
        default: s->ok = 0; return 1;
    }
}
static void c2_all(C2S *t) { memset(t, 0, sizeof *t); t->L[0] = t->L[1] = CL_NEG_INF; t->H[0] = t->H[1] = CL_POS_INF; t->M = 1; }
static void c2_clip(C2S *t, int v, i128 lo, i128 hi) {
    if (lo > (i128)t->L[v]) t->L[v] = lo > (i128)CL_POS_INF ? CL_POS_INF : (int64_t)lo;
    if (hi < (i128)t->H[v]) t->H[v] = hi < (i128)CL_NEG_INF ? CL_NEG_INF : (int64_t)hi;
    if (lo > (i128)CL_POS_INF || hi < (i128)CL_NEG_INF) { t->L[v] = 1; t->H[v] = 0; }
}
static int c2_isempty(C2S *t) { return t->L[0] > t->H[0] || t->L[1] > t->H[1]; }
static C2S c2_set(C2 *c, Node *n) {
    C2S t; c2_all(&t); CS *s = c->s; if (!s->ok) return t;
    if (n->type == N_BOOL) { if (!n->v.u.b) t.L[0] = 1, t.H[0] = 0; return t; }
    if (n->type == N_UN && n->op == OP_NOT) {
        C2S a = c2_set(c, n->a); if (!s->ok) return t;
        if (c2_isempty(&a)) return t;
        int full = a.L[0] == CL_NEG_INF && a.H[0] == CL_POS_INF && a.L[1] == CL_NEG_INF && a.H[1] == CL_POS_INF;
        if (a.hasbm && full) { for (int r = 0; r < a.M * a.M; r++) a.bm[r] = !a.bm[r]; return a; }
        if (!a.hasbm && !full) {   /* одно ограничение по одной переменной с одной стороны: не A → дополнение */
            for (int v = 0; v < 2; v++) {
                int other = 1 - v; if (a.L[other] != CL_NEG_INF || a.H[other] != CL_POS_INF) continue;
                if (a.L[v] == CL_NEG_INF && a.H[v] != CL_POS_INF) { t.L[v] = a.H[v] + 1; return t; }
                if (a.H[v] == CL_POS_INF && a.L[v] != CL_NEG_INF) { t.H[v] = a.L[v] - 1; return t; }
            }
        }
        if (!a.hasbm && full) { t.L[0] = 1; t.H[0] = 0; return t; }
        s->ok = 0; return t;
    }
    if (n->type == N_BIN && (n->op == OP_AND || n->op == OP_OR)) {
        C2S a = c2_set(c, n->a), b = c2_set(c, n->b); if (!s->ok) return t;
        if (n->op == OP_AND) {
            for (int v = 0; v < 2; v++) { t.L[v] = a.L[v] > b.L[v] ? a.L[v] : b.L[v]; t.H[v] = a.H[v] < b.H[v] ? a.H[v] : b.H[v]; }
            if (a.hasbm || b.hasbm) {
                int g = (int)c_gcd64(a.M, b.M); int l = a.M / g * b.M; if (l > C2_M) { s->ok = 0; return t; }
                t.M = l; t.hasbm = 1;
                for (int x = 0; x < l; x++) for (int y = 0; y < l; y++)
                    t.bm[x * l + y] = (uint8_t)((a.hasbm ? a.bm[(x % a.M) * a.M + y % a.M] : 1) && (b.hasbm ? b.bm[(x % b.M) * b.M + y % b.M] : 1));
            }
            return t;
        }
        if (c2_isempty(&a)) return b;
        if (c2_isempty(&b)) return a;
        int same = a.L[0] == b.L[0] && a.H[0] == b.H[0] && a.L[1] == b.L[1] && a.H[1] == b.H[1];
        if (!same) { s->ok = 0; return t; }
        t = a;
        if (!a.hasbm || !b.hasbm) { t.hasbm = 0; t.M = 1; return t; }
        { int g = (int)c_gcd64(a.M, b.M); int l = a.M / g * b.M; if (l > C2_M) { s->ok = 0; return t; }
          t.M = l; t.hasbm = 1; for (int x = 0; x < l; x++) for (int y = 0; y < l; y++) t.bm[x * l + y] = (uint8_t)(a.bm[(x % a.M) * a.M + y % a.M] || b.bm[(x % b.M) * b.M + y % b.M]); }
        return t;
    }
    if (n->type == N_BIN && (n->op == OP_EQ || n->op == OP_NE || n->op == OP_LT || n->op == OP_GT || n->op == OP_LE || n->op == OP_GE)) {
        int op = n->op;
        CS s2 = *s; C2 c2 = *c; c2.s = &s2;
        CP2 pl = c2_poly(&c2, n->a), pr = c2_poly(&c2, n->b);
        if (s2.ok) {   /* без % : разность — константа или линейная по одной переменной */
            CP2 D; for (int p = 0; p < 4; p++) for (int q = 0; q < 4; q++) D.c[p][q] = c_sub(&s2, pl.c[p][q], pr.c[p][q]);
            if (!s2.ok) { s->ok = 0; return t; }
            for (int p = 0; p < 4; p++) for (int q = 0; q < 4; q++) if (D.c[p][q] && p + q > 1) { s->ok = 0; return t; }
            i128 a = D.c[1][0], b2 = D.c[0][1], b0 = D.c[0][0];
            if (a && b2) { s->ok = 0; return t; }
            if (!a && !b2) { if (!c_cmp_hold(op, b0, 0)) { t.L[0] = 1; t.H[0] = 0; } return t; }
            int v = a ? 0 : 1; i128 co = a ? a : b2;
            if (co < 0) { co = -co; b0 = -b0; op = c_flip(op); }
            i128 nb = -b0;
            switch (op) {
                case OP_LT: c2_clip(&t, v, CL_NEG_INF, c_fdiv(nb - 1, co)); break;
                case OP_LE: c2_clip(&t, v, CL_NEG_INF, c_fdiv(nb, co)); break;
                case OP_GT: c2_clip(&t, v, c_cdiv(nb + 1, co), CL_POS_INF); break;
                case OP_GE: c2_clip(&t, v, c_cdiv(nb, co), CL_POS_INF); break;
                case OP_EQ: if (c_fmod(nb, co) != 0) { t.L[0] = 1; t.H[0] = 0; } else c2_clip(&t, v, nb / co, nb / co); break;
                default: if (c_fmod(nb, co) != 0) break; s->ok = 0; break;
            }
            return t;
        }
        CS s3 = *s; s3.ok = 1; C2 c3 = *c; c3.s = &s3;
        int64_t ma = c2_moduli(&c3, n->a, 0), mb = c2_moduli(&c3, n->b, 0);
        if (!s3.ok) { s->ok = 0; return t; }
        int g = (int)c_gcd64(ma, mb); int64_t l = ma / g * mb; if (l > C2_M) { s->ok = 0; return t; }
        t.M = (int)l; t.hasbm = 1;
        for (int x = 0; x < t.M && s3.ok; x++) for (int y = 0; y < t.M && s3.ok; y++) t.bm[x * t.M + y] = (uint8_t)c_cmp_hold(op, c2_eval(&c3, n->a, x, y), c2_eval(&c3, n->b, x, y));
        if (!s3.ok) s->ok = 0;
        return t;
    }
    s->ok = 0; return t;
}
/* Σ_{t=t0}^{t1} (A + B t)^p (p = 0..3) */
static i128 c2_powsum(CS *cs, i128 A, i128 B, i128 t0, i128 t1, int p) {
    CPoly lin = cp_const(0); lin.d = 1; lin.c[0] = A; lin.c[1] = B;
    CPoly Q = cp_const(1); for (int e = 0; e < p; e++) Q = cp_op(cs, OP_MUL, Q, lin);
    i128 sum = 0;
    for (int e = 0; e <= Q.d && cs->ok; e++) {
        i128 F1, F0;
        #define CL_F2(nv, e, out) do { i128 nn = (nv); switch (e) { \
            case 0: out = nn; break; \
            case 1: out = c_mul(cs, nn, nn - 1) / 2; break; \
            case 2: { i128 u = c_mul(cs, nn - 1, nn); u = c_mul(cs, u, 2 * nn - 1); out = u / 6; break; } \
            case 3: { i128 u = c_mul(cs, nn, nn - 1) / 2; out = c_mul(cs, u, u); break; } \
            default: { i128 m_ = nn - 1, u = c_mul(cs, m_, m_ + 1); u = c_mul(cs, u, 2 * m_ + 1); out = c_mul(cs, u, 3 * c_mul(cs, m_, m_ + 1) - 1) / 30; break; } } } while (0)
        CL_F2(t1 + 1, e, F1); CL_F2(t0, e, F0);
        sum = c_add(cs, sum, c_mul(cs, Q.c[e], c_sub(cs, F1, F0)));
    }
    return sum;
}
/* для одной переменной: PS[p][r] — Σ x^p по x = lo + st*k из интервала [Lx, Hx] и x mod M == r */
static int c2_classes(CS *cs, int64_t lo, int64_t st, i128 K, int64_t Lx, int64_t Hx, int M, i128 PS[4][C2_M]) {
    i128 kmin = 0, kmax = K - 1;
    if (Lx != CL_NEG_INF) { i128 k = c_cdiv((i128)Lx - lo, st); if (k > kmin) kmin = k; }
    if (Hx != CL_POS_INF) { i128 k = c_fdiv((i128)Hx - lo, st); if (k < kmax) kmax = k; }
    for (int p = 0; p < 4; p++) for (int r = 0; r < C2_M; r++) PS[p][r] = 0;
    if (kmax < kmin) return 1;
    int64_t g = c_gcd64(M, st); int Mk = M / (int)g;
    i128 jn = Mk; if (jn > kmax - kmin + 1) jn = kmax - kmin + 1;
    for (i128 jj = 0; jj < jn; jj++) {
        i128 rk = c_fmod(kmin + jj, Mk);
        int r = (int)c_fmod((i128)lo + (i128)st * rk, M);
        i128 t0 = c_cdiv(kmin - rk, Mk), t1 = c_fdiv(kmax - rk, Mk);
        if (t1 < t0) continue;
        i128 A = c_add(cs, lo, c_mul(cs, st, rk)), B = c_mul(cs, st, Mk);
        for (int p = 0; p < 4; p++) PS[p][r] = c2_powsum(cs, A, B, t0, t1, p);
    }
    return cs->ok;
}
static int c2_range(CS *cs, Node *src, int64_t *lo, int64_t *hi, int64_t *st) {
    if (src->type != N_CALL || src->a->type != N_IDENT || src->n < 1 || src->n > 3) return 0;
    int cr = 0; Var *v = env_find_o(cs->env, src->a->name, &cr, cs->vm->own);
    if (!v || v->v.t != T_NAT || !NATNAMES[v->v.u.nat] || strcmp(NATNAMES[v->v.u.nat], "range")) return 0;
    i128 a[3]; for (int i = 0; i < src->n; i++) { a[i] = c_eval(cs, src->list[i], 0); if (!cs->ok || c_period(cs, src->list[i]) != 1) return 0; }
    if (src->n == 1) { *lo = 0; *hi = (int64_t)a[0]; *st = 1; } else { *lo = (int64_t)a[0]; *hi = (int64_t)a[1]; *st = src->n == 3 ? (int64_t)a[2] : 1; }
    for (int i = 0; i < src->n; i++) if (a[i] > (i128)INT64_MAX || a[i] < (i128)INT64_MIN) return 0;
    return *st > 0;
}
static int closed_loop_nest(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (!closed_on() || it->kind != SK_RANGE || !it->hasE || it->st <= 0 || vm->wid != 0) return 0;
    int64_t lo0 = it->i, hi0 = it->e, st0 = it->st; if (hi0 <= lo0) return 0;
    i128 K0 = ((i128)hi0 - lo0 + st0 - 1) / st0;
    Node *inner = NULL;
    if (c->isBlock) { if (c->nbody != 1) return 0; inner = c->body[0]; } else inner = c->expr;
    if (!inner || inner->type != N_FOREACH || !inner->b || inner->b->type != N_LAMBDA || inner->b->ncl != 1) return 0;
    Clause *ic = &inner->b->cl[0];
    if (ic->np != 1 || ic->async) return 0;
    CS cs; memset(&cs, 0, sizeof cs); cs.vm = vm; cs.env = fenv; cs.pn = c->params[0]->name; cs.ok = 1;
    cs.P = cp_const(0); cs.P.d = 1; cs.P.c[1] = 1;   /* внешняя переменная — не константа: c_period() отвергнет границы, которые от неё зависят */
    cs.forbid[cs.nforbid++] = cs.pn;   /* границы внутреннего цикла не должны читать внешнюю переменную цикла */
    int64_t lo1, hi1, st1; if (!c2_range(&cs, inner->a, &lo1, &hi1, &st1) || hi1 <= lo1) return 0;
    i128 K1 = ((i128)hi1 - lo1 + st1 - 1) / st1;
    if (K0 * K1 < 20000) return 0;
    cs.nforbid = 0;
    C2 c2; c2.s = &cs; c2.pn[0] = c->params[0]->name; c2.pn[1] = ic->params[0]->name; if (c2.pn[0] == c2.pn[1]) return 0;
    Node *body[8]; int nb = 0;
    if (ic->isBlock) { if (ic->nbody < 1 || ic->nbody > 8) return 0; for (int i = 0; i < ic->nbody; i++) body[nb++] = ic->body[i]; } else if (ic->expr) body[nb++] = ic->expr; else return 0;
    struct { Node *asg, *cond; } items[8]; int ni = 0;
    for (int i = 0; i < nb; i++) {
        Node *st = body[i];
        if (st->type == N_ASSIGN) { items[ni].asg = st; items[ni++].cond = NULL; }
        else if (st->type == N_IS) {
            if (st->n < 1 || st->n > 2) return 0;
            Node *a0 = st->list[0]; if (!a0->a) return 0;
            Node *as = a0->flag ? (a0->n == 1 ? a0->list[0] : NULL) : a0->b; if (!as || as->type != N_ASSIGN) return 0;
            if (st->n == 2) { Node *a1 = st->list[1]; Node *e1 = a1->flag ? (a1->n == 1 ? a1->list[0] : NULL) : a1->b; if (a1->a || !e1 || e1->type != N_NONE) return 0; }
            items[ni].asg = as; items[ni++].cond = a0->a;
        } else return 0;
    }
    Var *vars[8]; int sg[8];
    for (int i = 0; i < ni; i++) {
        Node *a = items[i].asg;
        if ((a->op != 2 && a->op != 3) || a->a->type != N_IDENT || a->a->name == c2.pn[0] || a->a->name == c2.pn[1]) return 0;
        for (int j = 0; j < i; j++) if (vars[j]->name == a->a->name) return 0;
        int cr = 0; Var *v = env_find_o(fenv, a->a->name, &cr, vm->own);
        if (!v || v->v.t != T_INT || !v->mut || v->frozen || (cr & 1) || (v >= vm->globals->vars && v < vm->globals->vars + vm->globals->n)) return 0;
        vars[i] = v; sg[i] = a->op == 2 ? 1 : -1; cs.forbid[cs.nforbid++] = a->a->name;
    }
    i128 delta[8];
    for (int q = 0; q < ni; q++) {
        C2S S; c2_all(&S);
        if (items[q].cond) { S = c2_set(&c2, items[q].cond); if (!cs.ok) return 0; }
        CP2 E = c2_poly(&c2, items[q].asg->b); if (!cs.ok) return 0;
        if (c2_isempty(&S)) { delta[q] = 0; continue; }
        int M = S.hasbm ? S.M : 1;
        static i128 PSi[4][C2_M], PSj[4][C2_M];
        if (!c2_classes(&cs, lo0, st0, K0, S.L[0], S.H[0], M, PSi) || !c2_classes(&cs, lo1, st1, K1, S.L[1], S.H[1], M, PSj)) return 0;
        i128 tot = 0;
        for (int x = 0; x < M && cs.ok; x++) for (int y = 0; y < M && cs.ok; y++) {
            if (S.hasbm && !S.bm[x * M + y]) continue;
            for (int p = 0; p < 4; p++) for (int qq = 0; qq + p < 4; qq++) if (E.c[p][qq])
                tot = c_add(&cs, tot, c_mul(&cs, E.c[p][qq], c_mul(&cs, PSi[p][x], PSj[qq][y])));
        }
        if (!cs.ok) return 0;
        delta[q] = sg[q] > 0 ? tot : -tot;
    }
    for (int i = 0; i < ni; i++) { i128 nv = (i128)vars[i]->v.u.i + delta[i]; if (nv > (i128)INT64_MAX || nv < (i128)INT64_MIN) return 0; }
    for (int i = 0; i < ni; i++) vars[i]->v = V_int((int64_t)((i128)vars[i]->v.u.i + delta[i]));
    it->done = 1;
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[closed] nested loops %lld x %lld, %d assignments\n", (long long)K0, (long long)K1, ni);
    return 1;
}

/* ---------------------------------------------------------------- треугольные двойные циклы
   range(a)::i -> range(L(i), H(i))::j -> [is условие_только_от_i ->] v += E(i, j), где L, H — линейные по i (или константы), шаг 1.
   Сумма по j берётся в виде многочлена от i (степени <= 4, знаменатель 12), потом сумма по i как обычно. */
static int closed_loop_tri(VM *vm, Clause *c, Env *fenv, Iter *it) {
    if (!closed_on() || it->kind != SK_RANGE || !it->hasE || it->st <= 0 || vm->wid != 0) return 0;
    int64_t lo0 = it->i, hi0 = it->e, st0 = it->st; if (hi0 <= lo0) return 0;
    i128 K0 = ((i128)hi0 - lo0 + st0 - 1) / st0; if (K0 < 64) return 0;
    Node *inner = NULL;
    if (c->isBlock) { if (c->nbody != 1) return 0; inner = c->body[0]; } else inner = c->expr;
    if (!inner || inner->type != N_FOREACH || !inner->b || inner->b->type != N_LAMBDA || inner->b->ncl != 1) return 0;
    Clause *ic = &inner->b->cl[0]; if (ic->np != 1 || ic->async) return 0;
    Node *src = inner->a;
    if (src->type != N_CALL || src->a->type != N_IDENT || src->n < 1 || src->n > 2) return 0;
    CS cs; memset(&cs, 0, sizeof cs); cs.vm = vm; cs.env = fenv; cs.pn = c->params[0]->name; cs.ok = 1; cs.P = cp_const(0); cs.P.d = 1; cs.P.c[1] = 1;
    Str *jn = ic->params[0]->name; if (jn == cs.pn) return 0;
    { int cr = 0; Var *v = env_find_o(fenv, src->a->name, &cr, vm->own);
      if (!v || v->v.t != T_NAT || !NATNAMES[v->v.u.nat] || strcmp(NATNAMES[v->v.u.nat], "range")) return 0; }
    cs.forbid[cs.nforbid++] = jn;   /* j не должна читаться как внешняя переменная */
    CPoly Lp = src->n == 2 ? c_poly(&cs, src->list[0]) : cp_const(0), Hp = c_poly(&cs, src->list[src->n - 1]);
    if (!cs.ok || Lp.d > 1 || Hp.d > 1) return 0;
    cs.nforbid = 0;
    Node *body[8]; int nb = 0;
    if (ic->isBlock) { if (ic->nbody < 1 || ic->nbody > 8) return 0; for (int i = 0; i < ic->nbody; i++) body[nb++] = ic->body[i]; } else if (ic->expr) body[nb++] = ic->expr; else return 0;
    struct { Node *asg, *cond; } items[8]; int ni = 0;
    for (int i = 0; i < nb; i++) {
        Node *st = body[i];
        if (st->type == N_ASSIGN) { items[ni].asg = st; items[ni++].cond = NULL; }
        else if (st->type == N_IS) {
            if (st->n < 1 || st->n > 2) return 0;
            Node *a0 = st->list[0]; if (!a0->a) return 0;
            Node *as = a0->flag ? (a0->n == 1 ? a0->list[0] : NULL) : a0->b; if (!as || as->type != N_ASSIGN) return 0;
            if (st->n == 2) { Node *a1 = st->list[1]; Node *e1 = a1->flag ? (a1->n == 1 ? a1->list[0] : NULL) : a1->b; if (a1->a || !e1 || e1->type != N_NONE) return 0; }
            items[ni].asg = as; items[ni++].cond = a0->a;
        } else return 0;
    }
    Var *vars[8]; int sg[8];
    for (int i = 0; i < ni; i++) {
        Node *a = items[i].asg;
        if ((a->op != 2 && a->op != 3) || a->a->type != N_IDENT || a->a->name == cs.pn || a->a->name == jn) return 0;
        for (int j = 0; j < i; j++) if (vars[j]->name == a->a->name) return 0;
        int cr = 0; Var *v = env_find_o(fenv, a->a->name, &cr, vm->own);
        if (!v || v->v.t != T_INT || !v->mut || v->frozen || (cr & 1) || (v >= vm->globals->vars && v < vm->globals->vars + vm->globals->n)) return 0;
        vars[i] = v; sg[i] = a->op == 2 ? 1 : -1;
    }
    for (int i = 0; i < ni; i++) cs.forbid[cs.nforbid++] = vars[i]->name;
    /* i, где внутренний цикл не пуст: H(i) - L(i) >= 0 */
    CPoly D = cp_op(&cs, OP_SUB, Hp, Lp); if (!cs.ok) return 0;
    CSet nonempty; cs_all(&nonempty);
    if (D.d == 0) { if (D.c[0] < 0) return 0; }
    else if (D.c[1] > 0) cs_clip(&nonempty, c_cdiv(-D.c[0], D.c[1]), CL_POS_INF);
    else cs_clip(&nonempty, CL_NEG_INF, c_fdiv(D.c[0], -D.c[1]));
    C2 c2; c2.s = &cs; c2.pn[0] = cs.pn; c2.pn[1] = jn;
    i128 delta[8];
    for (int q = 0; q < ni; q++) {
        CSet S = nonempty;
        if (items[q].cond) {
            CS cj = cs; cj.forbid[cj.nforbid++] = jn;
            CSet t = c_set(&cj, items[q].cond); if (!cj.ok) return 0;
            if (S.L > S.H || t.L > t.H) { cs_empty(&S); }
            else {
                if (t.L > S.L) S.L = t.L; if (t.H < S.H) S.H = t.H;
                if (t.hasbm) { CSet u = S; u.M = t.M; u.hasbm = 1; memcpy(u.bm, t.bm, sizeof u.bm); S = u; }
            }
        }
        CP2 E = c2_poly(&c2, items[q].asg->b); if (!cs.ok) return 0;
        if (S.L > S.H) { delta[q] = 0; continue; }
        /* T(i) * 12 = Σ_{p,q} E[p][q] * i^p * (F_q(H(i)) - F_q(L(i))) * 12 */
        static const i128 FC[4][5] = { {0, 12, 0, 0, 0}, {0, -6, 6, 0, 0}, {0, 2, -6, 4, 0}, {0, 0, 3, -6, 3} };   /* 12 * F_q(n) как многочлен от n: коэффициенты при n^0..n^4 */
        CPoly T = cp_const(0);
        for (int qq = 0; qq < 4 && cs.ok; qq++) {
            CPoly Fq = cp_const(0);
            for (int side = 0; side < 2; side++) {
                CPoly b = side ? Lp : Hp, pw = cp_const(1), acc = cp_const(0);
                for (int e = 0; e < 5 && cs.ok; e++) {
                    if (FC[qq][e]) { CPoly term = pw; for (int z = 0; z <= term.d; z++) term.c[z] = c_mul(&cs, term.c[z], FC[qq][e]); acc = cp_op(&cs, OP_ADD, acc, term); }
                    if (e < 4) pw = cp_op(&cs, OP_MUL, pw, b);
                }
                Fq = cp_op(&cs, side ? OP_SUB : OP_ADD, Fq, side ? acc : acc);
                if (side == 0) { /* Fq = acc(H) */ } 
            }
            for (int p = 0; p + qq < 4 && cs.ok; p++) if (E.c[p][qq]) {
                CPoly ip = cp_const(1); for (int e = 0; e < p; e++) { CPoly x = cp_const(0); x.d = 1; x.c[1] = 1; ip = cp_op(&cs, OP_MUL, ip, x); }
                CPoly term = cp_op(&cs, OP_MUL, ip, Fq); for (int z = 0; z <= term.d; z++) term.c[z] = c_mul(&cs, term.c[z], E.c[p][qq]);
                T = cp_op(&cs, OP_ADD, T, term);
            }
        }
        if (!cs.ok) return 0;
        i128 sm;
        if (!c_reduce(&cs, lo0, st0, K0, &S, &T, 1, &sm)) return 0;
        if (sm % 12 != 0) return 0;
        sm /= 12;
        delta[q] = sg[q] > 0 ? sm : -sm;
    }
    for (int i = 0; i < ni; i++) { i128 nv = (i128)vars[i]->v.u.i + delta[i]; if (nv > (i128)INT64_MAX || nv < (i128)INT64_MIN) return 0; }
    for (int i = 0; i < ni; i++) vars[i]->v = V_int((int64_t)((i128)vars[i]->v.u.i + delta[i]));
    it->done = 1;
    if (getenv("PRISM_CLOSEDDEBUG")) fprintf(stderr, "[closed] triangular loops %lld x ~, %d assignments\n", (long long)K0, ni);
    return 1;
}
#undef malloc
#undef calloc
#undef realloc
#undef free
/* ===== f_gc ===== */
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
/* ===== f_api ===== */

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
    { const char *g = getenv("PRISM_GC"); if (g) { vm->gc = atoi(g) > 0; vm->gc_stress = atoi(g) >= 2; } vm->gcnext = (size_t)8 << 20; }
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
void prism_free(PrismVM *p) { if (!p) return; free(p->vm.hl); free(p->vm.dead); free(p->vm.encbuf); if (p->vm.globals) free(p->vm.globals->bm); srv_close_all(&p->vm); free(p->vm.froot); free(p->vm.natdir); arena_free(&p->vm); free(p->vm.tab); free(p); }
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
        if (vm->ctl) { vm->ctl = 0; rt(vm, vm->ctlline, "`next`/`stop` are used outside a loop: they only work directly in the body of a `::` loop or of a stream stage (map, keep, ...)"); }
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
/* ===== f_embed ===== */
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
/* ===== g_check ===== */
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
