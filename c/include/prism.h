/*
 * Prism — встраиваемое ядро языка (версия 0.1, тестовая).
 * Один заголовок + один файл prism.c, без зависимостей кроме стандартной библиотеки C99.
 */
#ifndef PRISM_H
#define PRISM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PRISM_VERSION "0.26.0"

typedef struct PrismVM PrismVM;

/* Вывод программы (print). Вызывается с кусками UTF-8 текста. */
typedef void (*PrismWriteFn)(const char *text, size_t len, void *user);
/* Ввод (request.line / request.lines). Записывает строку без перевода строки в buf,
 * возвращает её длину или -1 при конце ввода. */
typedef int (*PrismReadFn)(char *buf, size_t cap, void *user);

/* HTTP: хост выполняет запрос (TLS и сеть — на его стороне). Возвращает 0 при успехе (заполнить status, body, headers),
 * иначе ненулевое значение и error. Строки body/headers/error выделяются malloc, освобождает ядро.
 * headers — запрос: "name: value\n...", ответ — так же. */
typedef struct PrismHttpResponse { int status; char *body; size_t blen; char *headers; char *error; } PrismHttpResponse;
typedef int (*PrismHttpFn)(const char *method, const char *url, const char *headers, const char *body, size_t body_len,
                           int timeout_ms, PrismHttpResponse *resp, void *user);

/* A host function passed into the program (Python callable). Return 0 and put the encoded result into *out,
 * or non-zero with an error message in *out. *out must come from prism_alloc; the engine frees it. */
typedef int (*PrismHostFn)(void *user, uint32_t id, const unsigned char *args, size_t alen, unsigned char **out, size_t *olen);

typedef struct PrismResult {
    int ok;               /* 1 - программа выполнена, 0 - ошибка */
    int line;             /* строка ошибки (0 - неизвестна) */
    char message[512];    /* текст ошибки по-русски, пустой при успехе */
} PrismResult;

PrismVM *prism_new(void);
void prism_free(PrismVM *vm);

/* Файлы: file.* работает только внутри папки dir (пути вне неё и абсолютные отклоняются). NULL — выключить (по умолчанию). */
void prism_set_file_root(PrismVM *vm, const char *dir);
/* Сеть: http.* вызывает fn. NULL — выключить (по умолчанию). */
void prism_set_http_handler(PrismVM *vm, PrismHttpFn fn, void *user);
/* HTTP-сервер и WebSocket (http.listen / http.serve): 1 — разрешить, 0 — запретить (по умолчанию запрещено). Слушает только 127.0.0.1, пока программа не укажет host. */
void prism_set_server(PrismVM *vm, int enable);
void prism_set_output(PrismVM *vm, PrismWriteFn fn, void *user);
void prism_set_input(PrismVM *vm, PrismReadFn fn, void *user);
/* необязательно: fn(user) != 0, если чтение не заблокируется; тогда request.* не вешает задачи (time.wait) в ожидании ввода */
void prism_set_input_ready(PrismVM *vm, int (*fn)(void *), void *user);
/* Лимит памяти арены в байтах (по умолчанию 256 МБ). */
void prism_set_gc(PrismVM *vm, int on);   /* сборщик больших чисел в куче: только для обычного запуска (по умолчанию выключен) */
void prism_set_memory_limit(PrismVM *vm, size_t bytes);
/* JIT для горячих числовых циклов `range(..):: i ...`. 0 — выключен (по умолчанию), 1 — переносимый исполнитель,
 * 2 — машинный код (x86-64 и AArch64; на других платформах работает как 1). При любой неожиданности итерация
 * выполняется обычным интерпретатором, результат не меняется. Начальное значение можно задать переменной PRISM_JIT. */
void prism_set_jit(PrismVM *vm, int mode);

/* Выполнить исходный текст. Состояние (переменные верхнего уровня) сохраняется
 * между вызовами одной ВМ; память освобождается при prism_free. */
PrismResult prism_run(PrismVM *vm, const char *source);

/* Удобная обёртка для Android/JNI: выполняет программу в новой ВМ и собирает вывод в буфер.
 * Возвращает 0 при успехе, иначе 1; при ошибке текст ошибки записан в err. */
int prism_run_to_buffer(const char *source, char *out, size_t outcap, char *err, size_t errcap);

/* depth limit of nested calls (default 1200); the calling thread needs a large enough stack */
void prism_set_max_depth(PrismVM *vm, int depth);
/* Modules for from("name"): registered sources are searched first, then <dir>/name.prism|.pr, then the working directory. */
void prism_add_module(PrismVM *vm, const char *name, const char *source);
void prism_set_module_dir(PrismVM *vm, const char *dir);
/* Number of threads for ::par (default: number of CPUs, at most 8; 1 = sequential). */
void prism_set_threads(PrismVM *vm, int n);
/* Native modules (.so, see prism_ext.h): from("name") loads <dir>/name.so. NULL = off (default). Native code is NOT sandboxed. */
void prism_set_native_dir(PrismVM *vm, const char *dir);
void prism_set_sandbox(PrismVM *vm);   /* irreversible: no files, http, server, native or file modules, JIT, ::par threads */
void prism_set_trace(PrismVM *vm, int mode, const char *only, int all);   /* 0 off, 1 trace calls to stderr, 2 profile */
char *prism_docs(const char *source);   /* Markdown from /// comments, malloc'ed */
char *prism_profile_report(PrismVM *vm);   /* malloc'ed text, free() it */
const char *prism_version(void);

/* Calling functions of the program from the host (used by the Python module). Run the source with prism_run first.
 * Values are exchanged as a compact byte string, see src/parts/f_embed.c. args: u32 count, values, u32 count of named ones, then (u32 length, name, value) for each.
 * *out is malloc'ed (free it with prism_release). */
PrismResult prism_call(PrismVM *vm, const char *name, const void *args, size_t alen, unsigned char **out, size_t *olen);
PrismResult prism_get(PrismVM *vm, const char *name, unsigned char **out, size_t *olen);
char *prism_names(PrismVM *vm);   /* top-level names, one per line, malloc'ed */
void prism_release(void *ptr);
void *prism_alloc(size_t n);
/* functions: a Prism function returned to the host has a number; call it, then drop it when no longer needed */
PrismResult prism_call_value(PrismVM *vm, uint32_t fn, const void *args, size_t alen, unsigned char **out, size_t *olen);
void prism_drop(PrismVM *vm, uint32_t fn);
void prism_set_host_handler(PrismVM *vm, PrismHostFn fn, void *user);
int prism_host_dead(PrismVM *vm, uint32_t *ids, int max);   /* host function numbers the program no longer references */

/* Static checker (no execution): syntax, undeclared names, wrong calls, constant reassignment, unused names...
 * Fills out[0..max) and returns the number of diagnostics. severity: 2 = error, 1 = warning. col is 1-based,
 * 0 if unknown. Used by the prismcheck tool; the interpreter itself never calls it. */
typedef struct PrismDiag { int line, col, severity; char name[64]; char message[240]; } PrismDiag;
int prism_check(const char *source, PrismDiag *out, int max);

#ifdef __cplusplus
}
#endif
#endif
