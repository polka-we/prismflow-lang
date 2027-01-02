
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
