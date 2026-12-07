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
    if (n != 1 || a[0].t != T_STR) rt(vm, 0, "hex_decode(text): text must be a string of hex digits (spaces are ignored)");
    const char *s = a[0].u.s->s; int L = a[0].u.s->len; unsigned char *z = (unsigned char *)malloc((size_t)L / 2 + 2); int nd = 0, hi = -1;
    for (int i = 0; i < L; i++) {
        char c = s[i]; if (c == ' ' || c == '\n' || c == '\t' || c == '\r') continue;
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) { free(z); return V_err(vm, "hex_decode: not a hex digit"); }
        if (hi < 0) hi = d; else { z[nd++] = (unsigned char)(hi * 16 + d); hi = -1; }
    }
    if (hi >= 0) { free(z); return V_err(vm, "hex_decode: odd number of hex digits"); }
    Value r = bytes_make(vm, z, (size_t)nd); free(z); return r;
}
static Value nat_base64_decode(VM *vm, Value *a, int n) {
    if (n != 1 || a[0].t != T_STR) rt(vm, 0, "base64_decode(text): text must be a string");
    const char *s = a[0].u.s->s; int L = a[0].u.s->len; unsigned char *z = (unsigned char *)malloc((size_t)L + 3); int nd = 0, bits = 0; unsigned acc = 0, pad = 0;
    for (int i = 0; i < L; i++) {
        char c = s[i]; if (c == ' ' || c == '\n' || c == '\t' || c == '\r') continue;
        if (c == '=') { pad++; continue; }
        if (pad) { free(z); return V_err(vm, "base64_decode: invalid character"); }
        if (c == '-') c = '+'; else if (c == '_') c = '/';
        const char *p = c ? strchr(B64A, c) : NULL; if (!p) { free(z); return V_err(vm, "base64_decode: invalid character"); }
        acc = (acc << 6) | (unsigned)(p - B64A); bits += 6;
        if (bits >= 8) { bits -= 8; z[nd++] = (unsigned char)((acc >> bits) & 0xFF); }
    }
    if (pad > 2) { free(z); return V_err(vm, "base64_decode: invalid character"); }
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
