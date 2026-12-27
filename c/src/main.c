#define _POSIX_C_SOURCE 200809L
/* Консольная программа Prismflow: prismflow файл.pr | prismflow -e "код" | prismflow < файл.pr */
#include "prism.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __unix__
#include <unistd.h>
#include <poll.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <sys/time.h>
#include <sys/resource.h>
static int g_test = 0;   /* --test: выполнить блоки test "имя": и вывести итог */
static int g_sandbox = 0; static double g_time = 5; static long g_maxout = 1024;   /* --sandbox, --time SEC, --max-output KB */
static long g_mem = 0;   /* --mem MB: лимит памяти (по умолчанию 256) */
static int g_trace = 0, g_trace_all = 0; static const char *g_trace_only = NULL;
static int g_jit = -1;   /* --jit N / --no-jit; -1 — как решит PRISM_JIT (по умолчанию машинный код, где он есть) */
#endif

static void out_cb(const char *t, size_t n, void *u) { (void)u; fwrite(t, 1, n, stdout); if (n && t[n - 1] != '\n') fflush(stdout); }   /* неполная строка (write) сразу на экран */
/* песочница: свой маленький буфер, чтобы сигнал (лимит времени/вывода) мог сбросить вывод и выйти */
static char sb_buf[8192]; static size_t sb_n = 0, sb_total = 0;
static void sb_flush(void) { size_t o = 0; while (o < sb_n) { ssize_t w = write(1, sb_buf + o, sb_n - o); if (w <= 0) break; o += (size_t)w; } sb_n = 0; }
static void sb_msg(const char *m) { size_t l = strlen(m); ssize_t r = write(2, m, l); (void)r; }
static void sb_out_cb(const char *t, size_t n, void *u) {
    (void)u;
    if (sb_total + n > (size_t)g_maxout * 1024) { n = (size_t)g_maxout * 1024 - sb_total; if (n) { size_t k = n > sizeof sb_buf - sb_n ? sizeof sb_buf - sb_n : n; memcpy(sb_buf + sb_n, t, k); sb_n += k; } sb_flush(); sb_msg("OutputLimit: the program printed more than the allowed output\n"); _exit(125); }
    sb_total += n;
    while (n) { size_t k = n > sizeof sb_buf - sb_n ? sizeof sb_buf - sb_n : n; memcpy(sb_buf + sb_n, t, k); sb_n += k; t += k; n -= k; if (sb_n == sizeof sb_buf) sb_flush(); }
}
static void sb_alarm(int sig) { (void)sig; sb_flush(); sb_msg("TimeLimit: the program ran longer than the allowed time\n"); _exit(124); }
/* свой буфер stdin: можно спросить, есть ли данные, не блокируясь (нужно, чтобы фоновые задачи шли, пока ждём ввод) */
static char in_buf[65536]; static size_t in_pos = 0, in_len = 0; static int in_eof = 0;
static int in_fill(void) {
    if (in_pos < in_len) return 1;
    if (in_eof) return 0;
    ssize_t k;
    do k = read(0, in_buf, sizeof in_buf); while (k < 0 && errno == EINTR);
    if (k <= 0) { in_eof = 1; return 0; }
    in_pos = 0; in_len = (size_t)k; return 1;
}
static int in_ready_cb(void *u) {
    (void)u;
    if (in_pos < in_len || in_eof) return 1;
    struct pollfd p; p.fd = 0; p.events = POLLIN; p.revents = 0;
    return poll(&p, 1, 0) != 0;
}
static int in_cb(char *buf, size_t cap, void *u) {
    (void)u; size_t n = 0;
    if (cap < 2) return 0;
    while (n + 1 < cap) {
        if (!in_fill()) break;
        char c = in_buf[in_pos++]; buf[n++] = c;
        if (c == '\n') break;
    }
    buf[n] = 0;
    return n ? (int)n : -1;
}

static char *read_all(FILE *f) {
    size_t cap = 4096, n = 0; char *b = (char *)malloc(cap);
    if (!b) return NULL;
    for (;;) {
        size_t k = fread(b + n, 1, cap - n - 1, f);
        n += k;
        if (n + 1 < cap) break;
        cap *= 2; char *nb = (char *)realloc(b, cap);
        if (!nb) { free(b); return NULL; }
        b = nb;
    }
    b[n] = 0; return b;
}

static const char *g_files = NULL, *g_native = NULL; static int g_http = 0, g_serve = 0;
static void shq(char *dst, size_t cap, const char *s) {   /* строка в одинарных кавычках для sh */
    size_t n = 0; dst[n++] = '\'';
    for (; *s && n + 5 < cap; s++) { if (*s == '\'') { memcpy(dst + n, "'\\''", 4); n += 4; } else dst[n++] = *s; }
    dst[n++] = '\''; dst[n] = 0;
}
/* временный файл для тела запроса: не фиксированный /tmp (в Termux его нет): $TMPDIR, $PREFIX/tmp, /tmp, $HOME, текущая папка */
static FILE *make_tmp(char *path, size_t cap) {
    const char *pre = getenv("PREFIX"); char pt[400] = "";
    if (pre && *pre) snprintf(pt, sizeof pt, "%s/tmp", pre);
    const char *dirs[] = { getenv("TMPDIR"), pt[0] ? pt : NULL, "/data/data/com.termux/files/usr/tmp", "/tmp", getenv("HOME"), ".", NULL };
    static unsigned ctr = 0;
    for (int i = 0; dirs[i] || i < 5; i++) {
        const char *d = dirs[i]; if (!d || !*d) continue;
        for (int k = 0; k < 20; k++) {
            snprintf(path, cap, "%s/prismflow_%d_%u.body", d, (int)getpid(), ctr++);
            int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
            if (fd < 0) { if (errno == EEXIST) continue; break; }
            FILE *f = fdopen(fd, "wb"); if (f) return f;
            close(fd); remove(path); break;
        }
    }
    path[0] = 0; return NULL;
}
/* HTTP через curl (Termux/Linux/macOS): prismflow --http */
static int curl_http(const char *method, const char *url, const char *headers, const char *body, size_t blen,
                     int timeout_ms, PrismHttpResponse *rs, void *u) {
    (void)u;
    if (strncmp(url, "http://", 7) && strncmp(url, "https://", 8)) { rs->error = strdup("url must start with http:// or https://"); return 1; }
    char tmp[600] = ""; size_t cap = 4096 + strlen(url) * 4 + strlen(headers) * 4; char *cmd = (char *)malloc(cap);
    if (!cmd) return 1;
    char q[8192]; int n = snprintf(cmd, cap, "curl -sS -i -L --max-redirs 5 --proto '=http,https' --max-time %d -X ", (timeout_ms + 999) / 1000);
    shq(q, sizeof q, method); n += snprintf(cmd + n, cap - (size_t)n, "%s", q);
    for (const char *p = headers; *p;) {
        const char *e = strchr(p, '\n'); if (!e) e = p + strlen(p);
        if (e > p) { char h[2048]; size_t l = (size_t)(e - p); if (l > 2000) l = 2000; memcpy(h, p, l); h[l] = 0; shq(q, sizeof q, h); n += snprintf(cmd + n, cap - (size_t)n, " -H %s", q); }
        p = *e ? e + 1 : e;
    }
    if (blen) {
        FILE *f = make_tmp(tmp, sizeof tmp);
        if (!f) { free(cmd); rs->error = strdup("cannot create a temporary file (set TMPDIR to a writable folder)"); return 1; }
        fwrite(body, 1, blen, f); fclose(f);
        shq(q, sizeof q, tmp); n += snprintf(cmd + n, cap - (size_t)n, " --data-binary @%s", q);
    }
    shq(q, sizeof q, url); n += snprintf(cmd + n, cap - (size_t)n, " %s 2>&1", q);
    FILE *p = popen(cmd, "r"); free(cmd);
    if (!p) { if (tmp[0]) remove(tmp); rs->error = strdup("cannot run curl"); return 1; }
    char *out = read_all(p); int rc = pclose(p); if (tmp[0]) remove(tmp);
    if (!out) return 1;
    /* curl запущен через sh с 2>&1: предупреждения динамического загрузчика Android ("linker: ...", бывает без /proc) попадают
       в начало вывода. Отбрасываем такие строки, чтобы не принять их за ответ или за текст ошибки. */
    { char *w = out, *r = out;
      while (*r) {
          char *e = strchr(r, '\n'); size_t ln = e ? (size_t)(e - r) + 1 : strlen(r);
          int noise = !strncmp(r, "linker:", 7) || !strncmp(r, "WARNING: linker:", 16) || !strncmp(r, "CANNOT LINK EXECUTABLE", 22);
          if (!noise) { if (w != r) memmove(w, r, ln); w += ln; }
          r += ln;
      }
      *w = 0; }
    size_t L = strlen(out);
    if (strncmp(out, "HTTP/", 5)) { while (L && (out[L - 1] == '\n' || out[L - 1] == '\r')) out[--L] = 0; rs->error = strdup(out[0] ? out : (rc ? "curl failed (is curl installed?)" : "empty response")); free(out); return 1; }
    /* последний блок заголовков (после редиректов) */
    char *hb = out;
    for (;;) { char *sep = strstr(hb, "\r\n\r\n"); if (!sep) break; char *nx = sep + 4; if (!strncmp(nx, "HTTP/", 5)) hb = nx; else { *sep = 0; rs->body = strdup(nx); rs->blen = L - (size_t)(nx - out); break; } }
    if (!rs->body) { rs->body = strdup(""); rs->blen = 0; }
    rs->status = atoi(hb + 9);
    char *nl = strchr(hb, '\n'); rs->headers = strdup(nl ? nl + 1 : "");
    /* curl с -sS при ошибке вывода нет, тело содержит только ответ */
    free(out); return 0;
}

typedef struct Job { const char *src; const char *dir; int rc, depth; } Job;
static void *run_job(void *arg) {
    Job *j = (Job *)arg;
    PrismVM *vm = prism_new();
    if (g_jit >= 0) prism_set_jit(vm, g_jit);
    if (!vm) { fprintf(stderr, "cannot create VM\n"); j->rc = 2; return NULL; }
    prism_set_gc(vm, 1);
    if (g_mem > 0) prism_set_memory_limit(vm, (size_t)g_mem << 20);
    if (!vm) { fprintf(stderr, "cannot create VM\n"); j->rc = 2; return NULL; }
    if (j->depth > 0) prism_set_max_depth(vm, j->depth);
    if (getenv("PRISM_DEPTH")) prism_set_max_depth(vm, atoi(getenv("PRISM_DEPTH")));
    if (g_sandbox) prism_set_sandbox(vm);
    prism_set_output(vm, g_sandbox ? sb_out_cb : out_cb, NULL);
    prism_set_input(vm, in_cb, NULL); prism_set_input_ready(vm, in_ready_cb, NULL);
    if (j->dir) prism_set_module_dir(vm, j->dir);
    if (g_files) prism_set_file_root(vm, g_files);
    if (g_native) prism_set_native_dir(vm, g_native);
    if (g_http) prism_set_http_handler(vm, curl_http, NULL);
    if (g_serve) prism_set_server(vm, 1);
    if (g_trace) prism_set_trace(vm, g_trace, g_trace_only, g_trace_all);
    PrismResult r = prism_run(vm, j->src);
    if (g_sandbox) sb_flush();
    fflush(stdout);
    if (g_trace == 2) { char *rep = prism_profile_report(vm); if (rep) { fputs(rep, stderr); free(rep); } }
    if (!r.ok) { fprintf(stderr, "%s\n", r.message); j->rc = 1; }
    prism_free(vm);
    return NULL;
}

int main(int argc, char **argv) {
    const char *src = NULL; char *owned = NULL;
    for (int i = 1; i < argc;) {   /* флаги доступа: --files DIR, --http */
        if (!strcmp(argv[i], "--native") && i + 1 < argc) { g_native = argv[i + 1]; memmove(argv + i, argv + i + 2, sizeof(char *) * (size_t)(argc - i - 1)); argc -= 2; }
        else if (!strcmp(argv[i], "--files") && i + 1 < argc) { g_files = argv[i + 1]; memmove(argv + i, argv + i + 2, sizeof(char *) * (size_t)(argc - i - 1)); argc -= 2; }
        else if (!strcmp(argv[i], "--jit") && i + 1 < argc) { g_jit = atoi(argv[i + 1]); memmove(argv + i, argv + i + 2, sizeof(char *) * (size_t)(argc - i - 1)); argc -= 2; }
        else if (!strcmp(argv[i], "--mem") && i + 1 < argc) { g_mem = atol(argv[i + 1]); memmove(argv + i, argv + i + 2, sizeof(char *) * (size_t)(argc - i - 1)); argc -= 2; }
        else if (!strcmp(argv[i], "--no-closed")) { setenv("PRISM_CLOSED", "0", 1); memmove(argv + i, argv + i + 1, sizeof(char *) * (size_t)(argc - i)); argc -= 1; }
        else if (!strcmp(argv[i], "--trace-only") && i + 1 < argc) { g_trace = 1; g_trace_only = argv[i + 1]; memmove(argv + i, argv + i + 2, sizeof(char *) * (size_t)(argc - i - 1)); argc -= 2; }
        else if (!strcmp(argv[i], "--trace-all")) { g_trace = 1; g_trace_all = 1; memmove(argv + i, argv + i + 1, sizeof(char *) * (size_t)(argc - i)); argc -= 1; }
        else if (!strcmp(argv[i], "--trace")) { g_trace = 1; memmove(argv + i, argv + i + 1, sizeof(char *) * (size_t)(argc - i)); argc -= 1; }
        else if (!strcmp(argv[i], "--profile")) { g_trace = 2; memmove(argv + i, argv + i + 1, sizeof(char *) * (size_t)(argc - i)); argc -= 1; }
        else if (!strcmp(argv[i], "--sandbox")) { g_sandbox = 1; memmove(argv + i, argv + i + 1, sizeof(char *) * (size_t)(argc - i)); argc -= 1; }
        else if (!strcmp(argv[i], "--time") && i + 1 < argc) { g_time = atof(argv[i + 1]); memmove(argv + i, argv + i + 2, sizeof(char *) * (size_t)(argc - i - 1)); argc -= 2; }
        else if (!strcmp(argv[i], "--max-output") && i + 1 < argc) { g_maxout = atol(argv[i + 1]); memmove(argv + i, argv + i + 2, sizeof(char *) * (size_t)(argc - i - 1)); argc -= 2; }
        else if (!strcmp(argv[i], "--test")) { g_test = 1; setenv("PRISM_TEST", "1", 1); memmove(argv + i, argv + i + 1, sizeof(char *) * (size_t)(argc - i)); argc -= 1; }
        else if (!strcmp(argv[i], "--jit-dump") && i + 1 < argc) {
            mkdir(argv[i + 1], 0755); setenv("PRISM_JITDUMPDIR", argv[i + 1], 1);
            memmove(argv + i, argv + i + 2, sizeof(char *) * (size_t)(argc - i - 1)); argc -= 2; }
        else if (!strcmp(argv[i], "--jit-why")) { setenv("PRISM_JITWHY", "1", 1); memmove(argv + i, argv + i + 1, sizeof(char *) * (size_t)(argc - i)); argc -= 1; }
        else if (!strcmp(argv[i], "--no-jit")) { g_jit = 0; memmove(argv + i, argv + i + 1, sizeof(char *) * (size_t)(argc - i)); argc -= 1; }
        else if (!strcmp(argv[i], "--serve")) { g_serve = 1; memmove(argv + i, argv + i + 1, sizeof(char *) * (size_t)(argc - i)); argc -= 1; }
        else if (!strcmp(argv[i], "--http")) { g_http = 1; memmove(argv + i, argv + i + 1, sizeof(char *) * (size_t)(argc - i)); argc -= 1; }
        else if (!strcmp(argv[i], "-e")) break;
        else i++;
    }
    if (g_sandbox) {
        if (g_files || g_native || g_http || g_serve) { fprintf(stderr, "--sandbox cannot be combined with --files, --native, --http or --serve\n"); return 2; }
        if (g_time <= 0 || g_maxout <= 0) { fprintf(stderr, "--time and --max-output must be positive\n"); return 2; }
        if (g_mem <= 0) g_mem = 64;
        g_jit = 0; setenv("PRISM_JIT", "0", 1);
#ifdef __unix__
        struct rlimit rl; rl.rlim_cur = rl.rlim_max = 0; setrlimit(RLIMIT_CORE, &rl);
        rl.rlim_cur = (rlim_t)g_time + 2; rl.rlim_max = rl.rlim_cur + 1; setrlimit(RLIMIT_CPU, &rl);
        signal(SIGALRM, sb_alarm); signal(SIGXCPU, sb_alarm);
        struct itimerval it; it.it_value.tv_sec = (time_t)g_time; it.it_value.tv_usec = (suseconds_t)((g_time - (double)(time_t)g_time) * 1e6); it.it_interval.tv_sec = 0; it.it_interval.tv_usec = 0;
        setitimer(ITIMER_REAL, &it, NULL);
#endif
    }
    if (g_trace) { setenv("PRISM_CLOSED", "0", 1); g_jit = 0; }
    if (g_files) {   /* --files ждёт папку; частая ошибка — указать после него файл программы */
        struct stat sb;
        if (stat(g_files, &sb) == 0 && !S_ISDIR(sb.st_mode)) {
            fprintf(stderr, "--files needs a folder (the folder the program may read and write), but \"%s\" is a file.\nExample: prismflow --files . --http %s\n", g_files, g_files);
            return 2;
        }
    }
    if (argc >= 2 && (!strcmp(argv[1], "--version") || !strcmp(argv[1], "-v"))) { printf("Prismflow %s\n", prism_version()); return 0; }
    if (argc >= 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        printf("Prismflow %s\nUsage:\n  prismflow file.pr      run a file\n  prismflow -e \"code\"    run a string\n  prismflow              read the program from stdin (use a file for request.line())\n  flags (before the file): --files DIR  allow file.* inside DIR;  --http  allow http.* (needs curl);  --native DIR  allow native modules (DIR/name.so, see include/prism_ext.h; native code is not sandboxed);  --serve  allow http.listen / http.serve (a web server, 127.0.0.1 unless the program sets host);  --jit N  JIT: 0 off, 1 portable, 2 native machine code (default on x86-64 and ARM64);  --no-jit;  --jit-dump DIR  save the generated machine code, one .bin per loop or function;  --jit-why  print which loops are compiled and why others are not;  --sandbox  run untrusted code: no files/http/server/native, no JIT; limits: --time SEC (default 5, exit 124), --max-output KB (default 1024, exit 125), --mem MB (default 64);  --test  run the test blocks (test \"name\":) of the file and print a summary;  --doc FILE  print Markdown from /// comments;  --trace  print every user function call and return to stderr  (--trace-only f,g  only those;  --trace-all  lambdas too);  --profile  per-function call counts and time to stderr;  --no-closed  (no closed-form shortcuts for sums, recurrences, memoization);  --mem MB  memory limit (default 256)\n", prism_version());
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "--doc")) {   /* --doc FILE: Markdown из комментариев /// */
        FILE *f = fopen(argv[2], "rb"); if (!f) { fprintf(stderr, "cannot open %s\n", argv[2]); return 2; }
        char *t = read_all(f); fclose(f); if (!t) return 2;
        char *md = prism_docs(t); fputs(md ? md : "", stdout); free(md); free(t); return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "-e")) src = argv[2];
    else if (argc >= 2) {
        FILE *f = fopen(argv[1], "rb");
        if (!f) { fprintf(stderr, "cannot open %s\n", argv[1]); return 2; }
        owned = read_all(f); fclose(f); src = owned;
    } else { owned = read_all(stdin); src = owned; }
    if (!src) { fprintf(stderr, "out of memory\n"); return 2; }
    if (g_test) {   /* итог печатает _test_report из стандартной библиотеки; при провалах программа завершается ошибкой */
        size_t l = strlen(src); char *t = (char *)malloc(l + 32); if (!t) return 2;
        memcpy(t, src, l); strcpy(t + l, "\n_test_report(0)\n"); free(owned); owned = t; src = t;
    }
    char *dir = NULL;
    if (argc >= 2 && strcmp(argv[1], "-e")) { const char *sl = strrchr(argv[1], '/'); if (sl) { size_t l = (size_t)(sl - argv[1]); dir = (char *)malloc(l + 2); memcpy(dir, argv[1], l ? l : 1); dir[l ? l : 1] = 0; if (!l) { dir[0] = '/'; dir[1] = 0; } } }
    Job job = { src, dir, 0, 0 };
#ifdef __unix__
    /* Интерпретатор рекурсивен: запускаем его в потоке с большим стеком (64 МБ). */
    pthread_attr_t at; pthread_t th;
    size_t mb[] = { 1024, 256, 64, 0 }; int started = 0;
    for (int i = 0; mb[i] && !started; i++) {
        pthread_attr_init(&at); pthread_attr_setstacksize(&at, mb[i] << 20);
        job.depth = (int)(mb[i] * 100);   /* ~10 КБ стека на уровень вызова с запасом */
        if (pthread_create(&th, &at, run_job, &job) == 0) { pthread_join(th, NULL); started = 1; }
        pthread_attr_destroy(&at);
    }
    if (!started) { job.depth = 0; run_job(&job); }
#else
    run_job(&job);
#endif
    free(owned);
    return job.rc;
}
