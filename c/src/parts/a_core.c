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
