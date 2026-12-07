/* A native module in C.   Build: cc -shared -fPIC -O2 -I../../../include cdemo.c -o cdemo.so
 * Run:   prismflow --native . program.pr      (program.pr:  m = from("cdemo");  print(m.add(2, 3)) ) */
#include <stdlib.h>
#include <string.h>
#include "prism_ext.h"

static PrismV add(PrismCtx *c, int n, const PrismV *a) {
    if (n != 2) return prism_error(c, "add(a, b) takes two arguments");
    return prism_int(c, prism_get_int(c, a[0]) + prism_get_int(c, a[1]));
}
/* sum of a numeric array, fast path through read_floats */
static PrismV sum(PrismCtx *c, int n, const PrismV *a) {
    if (n != 1) return prism_error(c, "sum(array) takes one argument");
    size_t len = prism_length(c, a[0]);
    double *buf = (double *)malloc((len ? len : 1) * sizeof(double));
    prism_read_floats(c, a[0], buf, len);
    double s = 0; for (size_t i = 0; i < len; i++) s += buf[i];
    free(buf);
    return prism_float(c, s);
}
static PrismV scale(PrismCtx *c, int n, const PrismV *a) {   /* scale(array, k) -> new array */
    if (n != 2) return prism_error(c, "scale(array, k) takes two arguments");
    size_t len = prism_length(c, a[0]);
    double k = prism_get_float(c, a[1]);
    double *buf = (double *)malloc((len ? len : 1) * sizeof(double));
    prism_read_floats(c, a[0], buf, len);
    for (size_t i = 0; i < len; i++) buf[i] *= k;
    PrismV r = prism_floats(c, buf, len);
    free(buf);
    return r;
}
static PrismV squares(PrismCtx *c, int n, const PrismV *a) {
    (void)n;   /* squares(n) -> [0, 1, 4, ...] */
    int64_t m = prism_get_int(c, a[0]);
    if (m < 0 || m > 10000000) return prism_error(c, "squares(n): n must be in 0..10000000");
    int64_t *buf = (int64_t *)malloc((size_t)(m ? m : 1) * sizeof(int64_t));
    for (int64_t i = 0; i < m; i++) buf[i] = i * i;
    PrismV r = prism_ints(c, buf, (size_t)m);
    free(buf);
    return r;
}
static PrismV greet(PrismCtx *c, int n, const PrismV *a) {
    (void)n;
    size_t len; const char *s = prism_get_str(c, a[0], &len);
    char *out = (char *)malloc(len + 16);
    memcpy(out, "Hello, ", 7); memcpy(out + 7, s, len); out[7 + len] = '!';
    PrismV r = prism_str(c, out, len + 8);
    free(out);
    return r;
}
static PrismV keys(PrismCtx *c, int n, const PrismV *a) {
    (void)n;   /* keys(object) -> array of key strings */
    size_t m = prism_length(c, a[0]);
    PrismV r = prism_array(c, m);
    for (size_t i = 0; i < m; i++) { size_t kl; const char *k = prism_key_at(c, a[0], i, &kl); prism_push(c, r, prism_str(c, k, kl)); }
    return r;
}
static PrismV point(PrismCtx *c, int n, const PrismV *a) {
    (void)n;   /* point(x, y) -> [x:, y:, len:] */
    double x = prism_get_float(c, a[0]), y = prism_get_float(c, a[1]);
    PrismV o = prism_object(c);
    prism_set_field(c, o, "x", prism_float(c, x));
    prism_set_field(c, o, "y", prism_float(c, y));
    prism_set_field(c, o, "norm", prism_float(c, x * x + y * y));
    return o;
}
static PrismV get_x(PrismCtx *c, int n, const PrismV *a) { (void)n; return prism_field(c, a[0], "x"); }

/* xor_bytes(data, key): bytes in, bytes out */
static PrismV xor_bytes(PrismCtx *c, int n, const PrismV *a) {
    size_t dl = 0, kl = 0; const unsigned char *d = (const unsigned char *)prism_get_bytes(c, a[0], &dl); const unsigned char *k = (const unsigned char *)prism_get_bytes(c, a[1], &kl);
    if (!kl) return prism_error(c, "xor_bytes: empty key");
    unsigned char *o = (unsigned char *)malloc(dl + 1); size_t i;
    for (i = 0; i < dl; i++) o[i] = d[i] ^ k[i % kl];
    PrismV r = prism_bytes(c, o, dl); free(o); return r;
}
static void init(PrismReg *r) {
    prism_add(r, "add", add); prism_add(r, "sum", sum); prism_add(r, "scale", scale); prism_add(r, "squares", squares);
    prism_add(r, "greet", greet); prism_add(r, "keys", keys); prism_add(r, "point", point); prism_add(r, "get_x", get_x); prism_add(r, "xor_bytes", xor_bytes);
    prism_add_int(r, "ANSWER", 42); prism_add_float(r, "HALF", 0.5); prism_add_str(r, "NAME", "cdemo");
}
PRISM_MODULE(init)
