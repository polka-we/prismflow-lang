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
