#define _POSIX_C_SOURCE 200809L
/* prismcheck — статический анализатор Prismflow: проверяет файлы, ничего не выполняя.
 *   prismcheck файл.pr [ещё.pr ...]   prismcheck -e "код"   prismcheck - < файл.pr
 *   --json   вывод в JSON      --no-warn   только ошибки      -q   только код возврата
 * Код возврата: 0 — ошибок нет, 1 — есть ошибки, 2 — не удалось прочитать файл. */
#include "prism.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static char *read_all(FILE *f) {
    size_t cap = 4096, n = 0; char *b = (char *)malloc(cap);
    for (;;) { size_t k = fread(b + n, 1, cap - n - 1, f); n += k; if (n + 1 < cap) break; cap *= 2; b = (char *)realloc(b, cap); }
    b[n] = 0; return b;
}
static const char *line_at(const char *s, int line, size_t *len) {
    int l = 1; while (l < line && *s) { if (*s == '\n') l++; s++; }
    const char *e = s; while (*e && *e != '\n') e++;
    *len = (size_t)(e - s); return s;
}
static int find_col(const char *ln, size_t len, const char *name) {   /* 1-based позиция имени как целого слова */
    size_t nl = strlen(name); if (!nl) return 0;
    for (size_t i = 0; i + nl <= len; i++) {
        if (memcmp(ln + i, name, nl)) continue;
        int b = i == 0 || !(isalnum((unsigned char)ln[i - 1]) || ln[i - 1] == '_');
        int a = i + nl == len || !(isalnum((unsigned char)ln[i + nl]) || ln[i + nl] == '_');
        if (b && a) return (int)i + 1;
    }
    return 0;
}
static void jstr(const char *s) {
    putchar('"');
    for (; *s; s++) { if (*s == '"' || *s == '\\') { putchar('\\'); putchar(*s); } else if (*s == '\n') fputs("\\n", stdout); else if ((unsigned char)*s < 32) printf("\\u%04x", *s); else putchar(*s); }
    putchar('"');
}

int main(int argc, char **argv) {
    int json = 0, nowarn = 0, quiet = 0, nfiles = 0, errors = 0, warnings = 0, first = 1, bad = 0;
    const char *files[256]; const char *ecode = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--json")) json = 1;
        else if (!strcmp(argv[i], "--no-warn")) nowarn = 1;
        else if (!strcmp(argv[i], "-q")) quiet = 1;
        else if (!strcmp(argv[i], "-e") && i + 1 < argc) ecode = argv[++i];
        else if (!strcmp(argv[i], "--version")) { printf("prismcheck %s\n", prism_version()); return 0; }
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            puts("usage: prismcheck [--json] [--no-warn] [-q] file.pr ...\n       prismcheck -e \"code\"\n       prismcheck - < file.pr\n"
                 "Checks syntax, undeclared names, wrong calls, constant reassignment, unused variables, unreachable code.\n"
                 "Nothing is executed. Exit code: 0 no errors, 1 errors found, 2 unreadable input."); return 0; }
        else if (nfiles < 256) files[nfiles++] = argv[i];
    }
    if (ecode) { files[nfiles++] = "-e"; }
    if (!nfiles) { fprintf(stderr, "prismcheck: no input (see --help)\n"); return 2; }
    if (json) printf("[");
    for (int fi = 0; fi < nfiles; fi++) {
        const char *name = files[fi]; char *src = NULL;
        if (!strcmp(name, "-e") && ecode) { src = strdup(ecode); name = "<-e>"; }
        else if (!strcmp(name, "-")) { src = read_all(stdin); name = "<stdin>"; }
        else { FILE *f = fopen(name, "rb"); if (!f) { fprintf(stderr, "prismcheck: cannot open %s\n", name); bad = 1; continue; } src = read_all(f); fclose(f); }
        PrismDiag *d = (PrismDiag *)calloc(1000, sizeof *d);
        int n = prism_check(src, d, 1000);
        for (int i = 0; i < n; i++) {
            if (d[i].severity < 2) { warnings++; if (nowarn) continue; } else errors++;
            size_t ll = 0; const char *ln = line_at(src, d[i].line, &ll);
            int col = d[i].col; if (!col && d[i].name[0]) col = find_col(ln, ll, d[i].name);
            if (quiet) continue;
            if (json) {
                printf("%s{\"file\":", first ? "" : ","); jstr(name); first = 0;
                printf(",\"line\":%d,\"col\":%d,\"severity\":\"%s\",\"message\":", d[i].line, col, d[i].severity >= 2 ? "error" : "warning"); jstr(d[i].message); putchar('}');
            } else {
                if (col) printf("%s:%d:%d: %s: %s\n", name, d[i].line, col, d[i].severity >= 2 ? "error" : "warning", d[i].message);
                else printf("%s:%d: %s: %s\n", name, d[i].line, d[i].severity >= 2 ? "error" : "warning", d[i].message);
                if (d[i].line > 0 && ll) { printf("    %.*s\n", (int)ll, ln); if (col) printf("    %*s^\n", col - 1, ""); }
            }
        }
        free(d); free(src);
    }
    if (json) printf("]\n");
    else if (!quiet) { if (errors || warnings) printf("%d error%s, %d warning%s\n", errors, errors == 1 ? "" : "s", warnings, warnings == 1 ? "" : "s"); else printf("ok\n"); }
    return bad ? 2 : errors ? 1 : 0;
}
