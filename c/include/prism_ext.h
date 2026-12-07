/*
 * prism_ext.h - native modules for Prismflow (C engine only).
 *
 * A native module is a shared library (.so / .dylib) written in C, C++, Rust or anything that can export a C
 * function. The program loads it with  from("name")  and calls its functions like ordinary ones:
 *
 *     m = from("mylib")          # finds <native dir>/mylib.so (or libmylib.so)
 *     print(m.add(2, 3))
 *
 * Native code is OFF by default: run  prismflow --native DIR program.pr  (or prism_set_native_dir()).
 * Native code runs with the full rights of the process: load only libraries you trust.
 *
 * ABI rules (version 1):
 *   - The library exports ONE function:  int prism_module_init(const PrismHost *host, PrismReg *reg).
 *     It registers functions with host->add_fn(reg, "name", fn) and returns 0 (non-zero = refuse to load).
 *   - Every function has the type PrismFn: PrismV f(PrismCtx *ctx, int argc, const PrismV *argv).
 *   - PrismV is a handle valid ONLY during the call; 0 is none. Never keep handles or string pointers after returning.
 *   - Strings are UTF-8 bytes with a length; they are NOT guaranteed to end with a zero byte.
 *   - A wrong type / index is not a crash: the call fails with a Prismflow RuntimeError (the first problem wins).
 *     To report an error as a value, return prism_error(ctx, "message").
 *   - Functions must not be re-entered from other threads and are refused inside ::par.
 *   - The host struct only grows at the end; check host->size before using a newer function.
 *
 * C:    #include "prism_ext.h"
 *       static PrismV add(PrismCtx *c, int n, const PrismV *a) { return prism_int(c, prism_get_int(c, a[0]) + prism_get_int(c, a[1])); }
 *       static void init(PrismReg *r) { prism_add(r, "add", add); }
 *       PRISM_MODULE(init)
 */
#ifndef PRISM_EXT_H
#define PRISM_EXT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PRISM_ABI 1

#if defined(_WIN32)
#define PRISM_EXPORT __declspec(dllexport)
#else
#define PRISM_EXPORT __attribute__((visibility("default")))
#endif

typedef struct PrismCtx PrismCtx;   /* one call; opaque */
typedef struct PrismReg PrismReg;   /* module registration; opaque */
typedef int32_t PrismV;             /* handle of a value; 0 = none */
typedef PrismV (*PrismFn)(PrismCtx *ctx, int argc, const PrismV *argv);

enum { PRISM_K_NONE = 0, PRISM_K_BOOL, PRISM_K_INT, PRISM_K_FLOAT, PRISM_K_STR, PRISM_K_ARRAY, PRISM_K_OBJECT, PRISM_K_ERROR, PRISM_K_OTHER, PRISM_K_BYTES };

typedef struct PrismHost {
    uint32_t abi;     /* PRISM_ABI */
    uint32_t size;    /* sizeof(PrismHost) of the host */
    /* registration */
    int (*add_fn)(PrismReg *reg, const char *name, PrismFn fn);
    int (*add_int)(PrismReg *reg, const char *name, int64_t v);
    int (*add_float)(PrismReg *reg, const char *name, double v);
    int (*add_str)(PrismReg *reg, const char *name, const char *s);
    /* reading */
    int (*kind)(PrismCtx *c, PrismV v);
    int (*get_bool)(PrismCtx *c, PrismV v);
    int64_t (*get_int)(PrismCtx *c, PrismV v);
    double (*get_float)(PrismCtx *c, PrismV v);          /* accepts int and float */
    const char *(*get_str)(PrismCtx *c, PrismV v, size_t *len);
    size_t (*length)(PrismCtx *c, PrismV v);             /* array items, object fields, string bytes */
    PrismV (*index)(PrismCtx *c, PrismV arr, size_t i);
    PrismV (*field)(PrismCtx *c, PrismV obj, const char *name);   /* 0 (none) if there is no such field */
    const char *(*key_at)(PrismCtx *c, PrismV obj, size_t i, size_t *len);
    PrismV (*value_at)(PrismCtx *c, PrismV obj, size_t i);
    size_t (*read_floats)(PrismCtx *c, PrismV arr, double *buf, size_t cap);    /* copies up to cap numbers; returns count */
    size_t (*read_ints)(PrismCtx *c, PrismV arr, int64_t *buf, size_t cap);
    /* creating */
    PrismV (*mk_bool)(PrismCtx *c, int b);
    PrismV (*mk_int)(PrismCtx *c, int64_t v);
    PrismV (*mk_float)(PrismCtx *c, double v);
    PrismV (*mk_str)(PrismCtx *c, const char *s, size_t len);
    PrismV (*mk_array)(PrismCtx *c, size_t cap);
    PrismV (*mk_object)(PrismCtx *c);
    PrismV (*mk_error)(PrismCtx *c, const char *msg);
    PrismV (*mk_floats)(PrismCtx *c, const double *buf, size_t n);
    PrismV (*mk_ints)(PrismCtx *c, const int64_t *buf, size_t n);
    int (*push)(PrismCtx *c, PrismV arr, PrismV v);
    int (*set_field)(PrismCtx *c, PrismV obj, const char *name, PrismV v);
    void (*fail)(PrismCtx *c, const char *msg);          /* make the call a RuntimeError with this message */
    /* added in 0.13 (check host->size before use): bytes. get_str also reads bytes. */
    PrismV (*mk_bytes)(PrismCtx *c, const void *data, size_t len);
    const void *(*get_bytes)(PrismCtx *c, PrismV v, size_t *len);   /* accepts bytes (and strings) */
} PrismHost;

extern const PrismHost *prism_host;   /* defined by PRISM_MODULE */

/* Defines the exported entry point. init is `void init(PrismReg *reg)`. */
#ifdef __cplusplus
#define PRISM_EXTERN_C extern "C"
#else
#define PRISM_EXTERN_C
#endif
#define PRISM_MODULE(init_fn) \
    const PrismHost *prism_host = 0; \
    PRISM_EXTERN_C PRISM_EXPORT int prism_module_init(const PrismHost *h, PrismReg *r) { \
        if (!h || h->abi != PRISM_ABI) { return 1; } \
        prism_host = h; \
        init_fn(r); \
        return 0; \
    }

static inline int prism_add(PrismReg *r, const char *name, PrismFn fn) { return prism_host->add_fn(r, name, fn); }
static inline int prism_add_int(PrismReg *r, const char *name, int64_t v) { return prism_host->add_int(r, name, v); }
static inline int prism_add_float(PrismReg *r, const char *name, double v) { return prism_host->add_float(r, name, v); }
static inline int prism_add_str(PrismReg *r, const char *name, const char *s) { return prism_host->add_str(r, name, s); }

static inline int prism_kind(PrismCtx *c, PrismV v) { return prism_host->kind(c, v); }
static inline int prism_get_bool(PrismCtx *c, PrismV v) { return prism_host->get_bool(c, v); }
static inline int64_t prism_get_int(PrismCtx *c, PrismV v) { return prism_host->get_int(c, v); }
static inline double prism_get_float(PrismCtx *c, PrismV v) { return prism_host->get_float(c, v); }
static inline const char *prism_get_str(PrismCtx *c, PrismV v, size_t *len) { return prism_host->get_str(c, v, len); }
static inline size_t prism_length(PrismCtx *c, PrismV v) { return prism_host->length(c, v); }
static inline PrismV prism_index(PrismCtx *c, PrismV a, size_t i) { return prism_host->index(c, a, i); }
static inline PrismV prism_field(PrismCtx *c, PrismV o, const char *name) { return prism_host->field(c, o, name); }
static inline const char *prism_key_at(PrismCtx *c, PrismV o, size_t i, size_t *len) { return prism_host->key_at(c, o, i, len); }
static inline PrismV prism_value_at(PrismCtx *c, PrismV o, size_t i) { return prism_host->value_at(c, o, i); }
static inline size_t prism_read_floats(PrismCtx *c, PrismV a, double *buf, size_t cap) { return prism_host->read_floats(c, a, buf, cap); }
static inline size_t prism_read_ints(PrismCtx *c, PrismV a, int64_t *buf, size_t cap) { return prism_host->read_ints(c, a, buf, cap); }

static inline PrismV prism_none(PrismCtx *c) { (void)c; return 0; }
static inline PrismV prism_bool(PrismCtx *c, int b) { return prism_host->mk_bool(c, b); }
static inline PrismV prism_int(PrismCtx *c, int64_t v) { return prism_host->mk_int(c, v); }
static inline PrismV prism_float(PrismCtx *c, double v) { return prism_host->mk_float(c, v); }
static inline PrismV prism_str(PrismCtx *c, const char *s, size_t len) { return prism_host->mk_str(c, s, len); }
static inline PrismV prism_array(PrismCtx *c, size_t cap) { return prism_host->mk_array(c, cap); }
static inline PrismV prism_object(PrismCtx *c) { return prism_host->mk_object(c); }
static inline PrismV prism_error(PrismCtx *c, const char *msg) { return prism_host->mk_error(c, msg); }
static inline PrismV prism_floats(PrismCtx *c, const double *buf, size_t n) { return prism_host->mk_floats(c, buf, n); }
static inline PrismV prism_ints(PrismCtx *c, const int64_t *buf, size_t n) { return prism_host->mk_ints(c, buf, n); }
static inline int prism_push(PrismCtx *c, PrismV a, PrismV v) { return prism_host->push(c, a, v); }
static inline int prism_set_field(PrismCtx *c, PrismV o, const char *name, PrismV v) { return prism_host->set_field(c, o, name, v); }
static inline PrismV prism_bytes(PrismCtx *c, const void *data, size_t len) { return prism_host->mk_bytes(c, data, len); }
static inline const void *prism_get_bytes(PrismCtx *c, PrismV v, size_t *len) { return prism_host->get_bytes(c, v, len); }
static inline void prism_fail(PrismCtx *c, const char *msg) { prism_host->fail(c, msg); }

#ifdef __cplusplus
}
#endif
#endif
