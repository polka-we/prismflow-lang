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
