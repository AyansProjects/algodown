/* The base of the dynamic-language generators (dynamic.h): a port of the reference compiler's core/dynamic.py. */
#include "dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#define A_ PREC_ATOM

/* ------------------------------------------------------------------------------------------------ helpers */

IrStrs dyn_strs(const char *const *items) {
    IrStrs out = {0};
    for (size_t i = 0; items[i]; ++i) md_vec_push(&out, items[i]);
    return out;
}

const char *dyn_rt_list(Dyn *d, const char *fn, const char *const *args) {
    IrStrs list = dyn_strs(args);
    const char *out = d->ops.rt(d, fn, &list);
    md_vec_free(&list);
    return out;
}

IrStrs dyn_exprs(Dyn *d, const IrList *xs) {
    IrStrs out = {0};
    for (size_t i = 0; i < xs->count; ++i) md_vec_push(&out, D0(d, xs->items[i]));
    return out;
}

IrNode *dyn_raw(Dyn *d, const IrType *ty, int line, const char *code, int prec) {
    IrNode *n = ir_node(d->A, IR_RAW, line, ty);
    n->code = code;
    n->prec = prec;
    return n;
}

const char *dyn_json_str(MdArena *arena, const char *s) {
    MdBuf out = {0};
    md_buf_putc(&out, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        switch (*p) {
        case '"': md_buf_put(&out, "\\\""); break;
        case '\\': md_buf_put(&out, "\\\\"); break;
        case '\n': md_buf_put(&out, "\\n"); break;
        case '\r': md_buf_put(&out, "\\r"); break;
        case '\t': md_buf_put(&out, "\\t"); break;
        case '\b': md_buf_put(&out, "\\b"); break;
        case '\f': md_buf_put(&out, "\\f"); break;
        default:
            if (*p < 0x20) md_buf_printf(&out, "\\u%04x", *p);
            else md_buf_putc(&out, (char)*p);
        }
    }
    md_buf_putc(&out, '"');
    char *text = md_buf_take(&out, arena);
    md_buf_free(&out);
    return text;
}

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }

MD_NORETURN void dyn_unimplemented(Dyn *d, const char *what) {
    bk_fail(d->fail, 0, DF(d, "internal compiler error: NotImplementedError: %s", what),
            "please report this with the spec that caused it");
}

bool dyn_reserved(const Dyn *d, const char *name) {
    for (size_t i = 0; d->reserved && d->reserved[i]; ++i)
        if (strcmp(d->reserved[i], name) == 0) return true;
    return false;
}

/* The functions of the C library and of POSIX. The headers a generated program includes declare many of them, and which
 * ones depends on the system. */
static const char *const C_LIBRARY[] = {
    "a64l", "abort", "abs", "access", "acct", "alarm", "aligned_alloc", "alloca", "annuity", "arc4random",
    "arc4random_uniform", "asctime", "asctime_r", "asprintf", "at_quick_exit", "atexit", "atof", "atoi", "atol",
    "atoll", "audit", "auditctl", "auditon", "basename", "bcmp", "bcopy", "brk", "bsearch", "btowc", "bzero",
    "calloc", "canonicalize_file_name", "catclose", "catgets", "catopen", "cfgetispeed", "cgetcap", "cgetclose",
    "cgetent", "cgetfirst", "cgetmatch", "cgetnext", "cgetnum", "cgetset", "cgetstr", "cgetustr", "chdir", "chmod",
    "chown", "chroot", "clearerr", "clock", "clock_getres", "clock_gettime", "clock_settime", "close", "closedir",
    "compound", "confstr", "creat", "crypt", "ctermid", "ctime", "ctime_r", "daemon", "dec2f", "dec2l", "dec2num",
    "dec2numl", "dec2s", "dec2str", "devname", "difftime", "digittoint", "dirfd", "dirname", "div", "dprintf",
    "drand48", "drem", "dtox80", "dup", "dup2", "dup3", "duplocale", "eaccess", "ecvt", "encrypt", "endpwent",
    "endusershell", "environ", "erand48", "euidaccess", "exchangedata", "execl", "execle", "execlp", "execv",
    "execve", "execvp", "exit", "exp10", "faccessat", "fchdir", "fchmod", "fchmodat", "fchown", "fchownat",
    "fclose", "fcntl", "fcvt", "fdatasync", "fdopen", "fdopendir", "feclearexcept", "fegetenv", "fegetexceptflag",
    "fegetround", "feholdexcept", "feof", "feraiseexcept", "ferror", "fesetenv", "fesetexceptflag", "fesetround",
    "fetestexcept", "feupdateenv", "fflagstostr", "fflush", "ffs", "ffsctl", "ffsl", "ffsll", "fgetattrlist",
    "fgetc", "fgetln", "fgetpos", "fgets", "fgetwc", "fgetwln", "fgetws", "fileno", "finite", "flock", "flockfile",
    "fls", "flsl", "flsll", "fmemopen", "fmtcheck", "fopen", "fork", "fpathconf", "fpclassify", "fpos_t", "fprintf",
    "fpurge", "fputc", "fputln", "fputs", "fputwc", "fputws", "fread", "freadlink", "free", "freelocale", "freopen",
    "fscanf", "fsctl", "fseek", "fseeko", "fsetattrlist", "fsetpos", "fstat", "fstatat", "fsync", "ftell", "ftello",
    "ftruncate", "ftrylockfile", "funlockfile", "funopen", "fwide", "fwprintf", "fwrite", "fwscanf", "gamma",
    "gcvt", "get_current_dir_name", "getattrlist", "getattrlistat", "getattrlistbulk", "getaudit", "getauid",
    "getbsize", "getc", "getc_unlocked", "getchar", "getchar_unlocked", "getcwd", "getdate", "getdelim",
    "getdirentriesattr", "getdomainname", "getdtablesize", "getegid", "getenv", "geteuid", "getgid", "getgrouplist",
    "getgroups", "gethostid", "gethostname", "gethostuuid", "getitimer", "getline", "getloadavg", "getlogin",
    "getmode", "getopt", "getpagesize", "getpass", "getpeereid", "getpgid", "getpgrp", "getpid", "getppid",
    "getpriority", "getprogname", "getrlimit", "getrusage", "gets", "getsid", "getsubopt", "gettid", "gettimeofday",
    "getuid", "getusershell", "getw", "getwc", "getwchar", "getwd", "gmtime", "gmtime_r", "grantpt", "heapsort",
    "imaxabs", "imaxdiv", "index", "initgroups", "initstate", "insque", "ioctl", "iruserok", "isalnum", "isalpha",
    "isascii", "isatty", "isblank", "iscntrl", "isdigit", "isfinite", "isgraph", "isgreater", "isgreaterequal",
    "ishexnumber", "isideogram", "isinf", "isless", "islessequal", "islessgreater", "islower", "isnan", "isnormal",
    "isnumber", "isphonogram", "isprint", "ispunct", "isrune", "issetugid", "isspace", "isspecial", "isunordered",
    "isupper", "iswalnum", "iswalpha", "iswascii", "iswblank", "iswcntrl", "iswctype", "iswdigit", "iswgraph",
    "iswhexnumber", "iswideogram", "iswlower", "iswnumber", "iswphonogram", "iswprint", "iswpunct", "iswrune",
    "iswspace", "iswspecial", "iswupper", "iswxdigit", "isxdigit", "j0", "j1", "jn", "jrand48",
    "kcfindapplesharepassword", "kcfindgenericpassword", "kcfindinternetpassword", "kcfindinternetpasswordwithpath",
    "kcgetkeychainname", "kill", "killpg", "l64a", "labs", "lchown", "lcong48", "ldiv", "ldtox80", "lfind", "link",
    "linkat", "llabs", "lldiv", "localeconv", "localtime", "localtime_r", "lockf", "longjmp", "longjmperror",
    "lrand48", "lsearch", "lseek", "lstat", "madvise", "major", "makedev", "malloc", "mblen", "mbrlen", "mbrtowc",
    "mbsinit", "mbsnrtowcs", "mbsrtowcs", "mbstowcs", "mbtowc", "memccpy", "memchr", "memcmp", "memcpy", "memfrob",
    "memmem", "memmove", "mempcpy", "memset", "mergesort", "mincore", "minherit", "minor", "mkdir", "mkdirat",
    "mkdtemp", "mkfifo", "mknod", "mkostemp", "mkostemps", "mkstemp", "mkstemps", "mktemp", "mktime", "mlock",
    "mlockall", "mmap", "mprotect", "mrand48", "msync", "munlock", "munlockall", "munmap", "nanosleep", "newlocale",
    "nextwctype", "nfssvc", "nice", "nrand48", "num2dec", "num2decl", "numtostring", "open", "open_memstream",
    "openat", "opendir", "panic", "pathconf", "pause", "pclose", "perror", "pipe", "pipe2", "poll", "popen",
    "posix2time", "posix_memalign", "pow10", "pread", "printf", "profil", "pselect", "psignal", "psort", "ptsname",
    "putc", "putc_unlocked", "putchar", "putchar_unlocked", "putenv", "putpwent", "puts", "putw", "putwc",
    "putwchar", "pwrite", "qsort", "qsort_r", "querylocale", "quick_exit", "radixsort", "raise", "rand", "rand_r",
    "random", "randomx", "rawmemchr", "rcmd", "read", "readdir", "readlink", "readlinkat", "readv", "realloc",
    "reallocf", "realpath", "reboot", "recv", "regcomp", "regexec", "relation", "relationl", "remove", "remque",
    "rename", "renameat", "revoke", "rewind", "rewinddir", "rindex", "rmdir", "rpmatch", "rresvport", "ruserok",
    "sbrk", "scalb", "scanf", "searchfs", "seed48", "seekdir", "select", "send", "setattrlist", "setattrlistat",
    "setaudit", "setauid", "setbuf", "setbuffer", "setdomainname", "setegid", "setenv", "seteuid", "setgid",
    "setgroups", "sethostid", "sethostname", "setitimer", "setjmp", "setkey", "setlinebuf", "setlocale", "setlogin",
    "setlogmask", "setmode", "setpgid", "setpgrp", "setpriority", "setprogname", "setregid", "setreuid", "setrgid",
    "setrlimit", "setruid", "setsid", "setstate", "setuid", "setusershell", "setvbuf", "shm_open", "shm_unlink",
    "sigaction", "sigaddset", "sigaltstack", "sigblock", "sigdelset", "sigemptyset", "sigfillset", "sighold",
    "sigignore", "siginterrupt", "sigismember", "siglongjmp", "signal", "signbit", "significand", "sigpause",
    "sigpending", "sigprocmask", "sigrelse", "sigset", "sigsetjmp", "sigsetmask", "sigsuspend", "sigtimedwait",
    "sigvec", "sigwait", "sincos", "sleep", "snprintf", "socket", "splice", "sprintf", "sradixsort", "srand",
    "srand48", "sranddev", "srandom", "srandomdev", "sscanf", "stat", "static_assert", "statvfs", "stime", "stpcpy",
    "stpncpy", "str2dec", "strcasecmp", "strcasestr", "strcat", "strchr", "strchrnul", "strcmp", "strcoll",
    "strcpy", "strcspn", "strdup", "strerror", "strerror_r", "strfmon", "strfry", "strftime", "strlcat", "strlcpy",
    "strlen", "strmode", "strncasecmp", "strncat", "strncmp", "strncpy", "strndup", "strnlen", "strnstr", "strpbrk",
    "strptime", "strrchr", "strsep", "strsignal", "strspn", "strstr", "strtod", "strtof", "strtofflags",
    "strtoimax", "strtok", "strtok_r", "strtol", "strtold", "strtoll", "strtonum", "strtoq", "strtoul", "strtoull",
    "strtoumax", "strtouq", "strxfrm", "swab", "swapon", "swprintf", "swscanf", "swtch", "symlink", "symlinkat",
    "sync", "syscall", "sysconf", "sysctl", "system", "tcgetpgrp", "tcsetpgrp", "tee", "telldir", "tempnam", "time",
    "time2posix", "timegm", "timelocal", "times", "timespec_get", "tmpfile", "tmpnam", "toascii", "tolower",
    "toupper", "towctrans", "towlower", "towupper", "truncate", "ttyname", "ttyslot", "tzset", "tzsetwall",
    "ualarm", "umask", "undelete", "ungetc", "ungetwc", "unlink", "unlinkat", "unlockpt", "unsetenv", "unwhiteout",
    "uselocale", "usleep", "utime", "utimes", "valloc", "vasprintf", "vdprintf", "vfork", "vfprintf", "vfscanf",
    "vfwprintf", "vfwscanf", "vprintf", "vscanf", "vsnprintf", "vsprintf", "vsscanf", "vswprintf", "vswscanf",
    "vwprintf", "vwscanf", "wait", "wait3", "wait4", "waitid", "waitpid", "wchar_t", "wcpcpy", "wcpncpy", "wcrtomb",
    "wcscasecmp", "wcscat", "wcschr", "wcscmp", "wcscoll", "wcscpy", "wcscspn", "wcsdup", "wcsftime", "wcslcat",
    "wcslcpy", "wcslen", "wcsncasecmp", "wcsncat", "wcsncmp", "wcsncpy", "wcsnlen", "wcsnrtombs", "wcspbrk",
    "wcsrchr", "wcsrtombs", "wcsspn", "wcsstr", "wcstod", "wcstof", "wcstoimax", "wcstok", "wcstol", "wcstold",
    "wcstoll", "wcstombs", "wcstoul", "wcstoull", "wcstoumax", "wcswidth", "wcsxfrm", "wctob", "wctomb", "wctrans",
    "wctype", "wcwidth", "wmemchr", "wmemcmp", "wmemcpy", "wmemmove", "wmemset", "wprintf", "write", "writev",
    "wscanf", "x80tod", "x80told", "y0", "y1", "yn", NULL};
/* The same from <math.h>, where each also has a `float` and a `long double` version: hypot, hypotf, hypotl. */
static const char *const C_MATH[] = {
    "acos", "acosh", "asin", "asinh", "atan", "atan2", "atanh", "cbrt", "ceil", "copysign", "cos", "cosh", "erf",
    "erfc", "exp", "exp2", "expm1", "fabs", "fdim", "floor", "fma", "fmax", "fmin", "fmod", "frexp", "hypot",
    "ilogb", "ldexp", "lgamma", "llrint", "llround", "log", "log10", "log1p", "log2", "logb", "lrint", "lround",
    "modf", "nan", "nearbyint", "nextafter", "nexttoward", "pow", "remainder", "remquo", "rint", "round", "scalbln",
    "scalbn", "sin", "sinh", "sqrt", "tan", "tanh", "tgamma", "trunc", NULL};

static bool own_function(const Dyn *d, const char *name) {
    const IrFunc *f = md_map_get(&d->m->funcs, name);
    return f && !f->native;
}

static bool listed(const char *const *names, const char *name) {
    for (size_t i = 0; names[i]; ++i)
        if (strcmp(names[i], name) == 0) return true;
    return false;
}

bool dyn_hides_function(const Dyn *d, const char *name, const char *const *names) {
    return own_function(d, name) && listed(names, name);
}

bool dyn_hides_type(const Dyn *d, const char *name, const char *const *names) {
    return listed(names, name) && !md_map_has(&d->m->classes, name) && !md_map_has(&d->m->enums, name) &&
           !md_map_has(&d->m->consts, name);
}

/* A function of the document with one of these names gets a trailing underscore. Its own name would not compile in C, and
 * in C++ a call could go to the library's function. */
bool dyn_c_library_name(const Dyn *d, const char *name) {
    if (!own_function(d, name)) return false;
    if (listed(C_LIBRARY, name)) return true;
    for (size_t i = 0; C_MATH[i]; ++i) {
        size_t n = strlen(C_MATH[i]);
        if (strncmp(C_MATH[i], name, n) == 0 && (!name[n] || ((name[n] == 'f' || name[n] == 'l') && !name[n + 1]))) return true;
    }
    return false;
}

static const char *const OPERATOR_METHODS[][2] = {
    {"__add__", "+"}, {"__sub__", "-"}, {"__mul__", "*"}, {"__truediv__", "/"}, {"__lt__", "<"},
    {"__le__", "<="}, {"__gt__", ">"}, {"__ge__", ">="}, {"__eq__", "=="},
};

const char *dyn_operator_method(const char *name) {
    for (size_t i = 0; i < sizeof OPERATOR_METHODS / sizeof *OPERATOR_METHODS; ++i)
        if (strcmp(OPERATOR_METHODS[i][0], name) == 0) return OPERATOR_METHODS[i][1];
    return NULL;
}

bool dyn_is_math(const char *name) {
    static const char *const MATH[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                       "sinh", "cosh", "tanh", "atan2"};
    for (size_t i = 0; i < sizeof MATH / sizeof *MATH; ++i)
        if (strcmp(MATH[i], name) == 0) return true;
    return false;
}

/* ------------------------------------------------------------------------------------------------ helpers over the IR */

void dyn_ctor_order(Dyn *d, const char *cname, IrFields *out) {
    IrFields fs = {0};
    ir_all_fields(d->m, cname, &fs);
    for (size_t i = 0; i < fs.count; ++i)
        if (!fs.items[i]->default_) md_vec_push(out, fs.items[i]);
    for (size_t i = 0; i < fs.count; ++i)
        if (fs.items[i]->default_) md_vec_push(out, fs.items[i]);
    md_vec_free(&fs);
}

void dyn_new_args(Dyn *d, const IrNode *x, IrList *out) {
    IrFields order = {0};
    dyn_ctor_order(d, x->cls, &order);
    for (size_t i = 0; i < x->args.count; ++i) md_vec_push(out, x->args.items[i]);
    for (size_t i = x->args.count; i < order.count; ++i) md_vec_push(out, order.items[i]->default_);
    md_vec_free(&order);
}

bool dyn_is_record(Dyn *d, const IrType *t) {
    if (t->kind != TY_NAMED) return false;
    IrClass *c = ir_class(d->m, t->name);
    return c && ir_is_record(c);
}

bool dyn_has_str(Dyn *d, const char *cname) {
    IrClass *owner = NULL;
    return ir_find_method(d->m, cname, "__str__", &owner, NULL) && !ir_is_interface(owner);
}

const char *dyn_bound(Dyn *d, const IrField *f, double value) {
    if (ir_teq(f->type, T_INT) && value == floor(value) && isfinite(value)) return d->ops.lit_int(d, (int64_t)value);
    return d->ops.lit_float(d, value);
}

/* ------------------------------------------------------------------------------------------------ names */

const char *dyn_base_ident(Dyn *d, const char *name) { return dyn_reserved(d, name) ? DF(d, "%s_", name) : name; }

const char *dyn_base_var(Dyn *d, const char *name) { return d->ops.ident(d, name); }

bool dyn_base_clash_with_methods(Dyn *d) {
    (void)d;
    return false;
}

void dyn_func_names(Dyn *d) {
    MdMap methods = {0};
    md_map_each(&d->m->classes, ce) {
        IrClass *c = ce->value;
        md_map_each(&c->methods, me) md_map_set(&methods, me->key, NULL);
    }
    md_map_each(&d->m->funcs, fe) {
        const char *n = d->ops.ident(d, fe->key);
        md_map_set(&d->func_names, fe->key,
                   (void *)(md_map_has(&methods, fe->key) && d->ops.clash_with_methods(d) ? DF(d, "%s_fn", n) : n));
    }
    md_map_free(&methods);
}

const char *dyn_base_fname(Dyn *d, const char *name) {
    if (md_map_has(&d->func_names, name)) return md_map_get(&d->func_names, name);
    return d->ops.ident(d, name);
}

const char *dyn_base_mname(Dyn *d, const char *name) { return d->ops.ident(d, name); }

const char *dyn_base_fresh(Dyn *d, const char *base) {
    d->tmp += 1;
    return DF(d, "%s%d_", base ? base : "t", d->tmp);
}

bool dyn_base_deep(Dyn *d, const IrType *t) {
    return ir_is_collection(t) || t->kind == TY_VAR || t->kind == TY_OPT || dyn_is_record(d, t);
}

void dyn_base_rules(Dyn *d, const IrClass *c, DynRules *out) {
    KitRules checks = {0};
    kit_rule_checks(d->A, c, &checks);
    for (size_t i = 0; i < checks.count; ++i) {
        IrField *f = checks.items[i].field;
        const char *kind = checks.items[i].kind;
        const char *v = d->ops.field(d, d->ops.self_ref_code(d), f->name);
        const char *cond;
        if (IS(kind, "required")) {
            cond = DF(d, "%s %s %s", v, d->ops.op_eq(d, T_STR), d->ops.lit_str(d, ""));
        } else if (IS(kind, "lo")) {
            cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", dyn_bound(d, f, f->lo));
        } else if (IS(kind, "hi")) {
            cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", dyn_bound(d, f, f->hi));
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j)
                md_vec_push(&parts, DF(d, "%s %s %s", v, d->ops.op_ne(d, T_STR), d->ops.lit_str(d, f->one_of.items[j])));
            cond = join(d, &parts, DF(d, " %s ", d->AND));
            md_vec_free(&parts);
        }
        md_vec_push(out, ((DynRule){f, cond, checks.items[i].message}));
    }
    md_vec_free(&checks);
}

const char *dyn_base_self_ref_code(Dyn *d) { return d->self_ref; }

/* ------------------------------------------------------------------------------------------------ literals */

const char *dyn_base_lit_int(Dyn *d, int64_t v) { return DF(d, "%lld", (long long)v); }

const char *dyn_base_lit_float(Dyn *d, double v) {
    if (isinf(v)) return v > 0 ? RT0(d, "inf") : DF(d, "-%s", RT0(d, "inf"));
    if (isnan(v)) return RT0(d, "nan");
    return kit_repr_float(d->A, v);
}

const char *dyn_base_lit_str(Dyn *d, const char *s) { return dyn_json_str(d->A, s); }

const char *dyn_base_op_eq(Dyn *d, const IrType *t) {
    (void)d;
    (void)t;
    return "==";
}

const char *dyn_base_op_ne(Dyn *d, const IrType *t) {
    (void)d;
    (void)t;
    return "!=";
}

/* ------------------------------------------------------------------------------------------------ calls */

const char *dyn_base_rt(Dyn *d, const char *fn, const IrStrs *args) { return DF(d, "Mdc.%s(%s)", fn, join(d, args, ", ")); }

const char *dyn_base_call(Dyn *d, const char *fn, const IrStrs *args) { return DF(d, "%s(%s)", fn, join(d, args, ", ")); }

const char *dyn_base_field(Dyn *d, const char *obj, const char *name) { return DF(d, "%s.%s", obj, name); }

const char *dyn_base_mcall(Dyn *d, const char *obj, const char *meth, const IrStrs *args) {
    return DF(d, "%s.%s(%s)", obj, meth, join(d, args, ", "));
}

const char *dyn_base_new_(Dyn *d, const char *cls, const IrStrs *args) {
    return DF(d, "%s.new(%s)", cls, join(d, args, ", "));
}

const char *dyn_base_static_call(Dyn *d, const char *cls, const char *meth, const IrStrs *args) {
    return DF(d, "%s.%s(%s)", cls, meth, join(d, args, ", "));
}

const char *dyn_base_enum_member(Dyn *d, const char *enum_, const char *member) { return DF(d, "%s.%s", enum_, member); }

const char *dyn_base_const_ref(Dyn *d, const char *name) {
    (void)d;
    return name;
}

/* ------------------------------------------------------------------------------------------------ statements */

void dyn_base_block(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    for (size_t i = 0; i < flat.count; ++i) {
        IrNode *s = flat.items[i];
        if (s->k == IR_MATCH) {
            IrList lowered = {0};
            kit_lower_match(d->A, s, &lowered);
            d->ops.block(d, &lowered);
            md_vec_free(&lowered);
        } else {
            d->ops.stmt(d, s);
        }
    }
    md_vec_free(&flat);
}

void dyn_base_line(Dyn *d, const char *code) { DW(d, DF(d, "%s%s", code, d->stmt_end)); }

void dyn_base_stmt(Dyn *d, const IrNode *s) {
    switch (s->k) {
    case IR_VARDECL: d->ops.line(d, d->ops.decl(d, s->name, D0(d, s->value), s)); break;
    case IR_ASSIGN: d->ops.assign(d, s->target, s->value); break;
    case IR_AUGASSIGN: d->ops.aug_assign(d, s); break;
    case IR_EXPRSTMT: d->ops.line(d, d->ops.expr_stmt(d, s->expr)); break;
    case IR_IF: d->ops.if_chain(d, s); break;
    case IR_WHILE: d->ops.loop(d, d->ops.while_open(d, D0(d, s->cond)), &s->body, NULL); break;
    case IR_FORRANGE: d->ops.loop(d, d->ops.for_range_open(d, s), &s->body, s); break;
    case IR_FOREACH: d->ops.loop(d, d->ops.foreach_open(d, s), &s->body, s); break;
    case IR_BREAK: d->ops.line(d, d->ops.break_(d)); break;
    case IR_CONTINUE: d->ops.line(d, d->ops.continue_(d)); break;
    case IR_RETURN: d->ops.line(d, d->ops.return_(d, s->value ? D0(d, s->value) : NULL)); break;
    case IR_ASSERT: {
        const char *msg = !s->msg ? d->ops.lit_str(d, "assertion failed")
                                  : d->ops.concat(d, d->ops.lit_str(d, "assertion failed: "), D0(d, s->msg));
        const char *cond = DF(d, "%s(%s)", d->NOT, D0(d, s->cond));
        d->ops.if_then(d, cond, RT(d, "panic", msg));
        break;
    }
    case IR_RAISE: d->ops.line(d, d->ops.raise_(d, D0(d, s->msg))); break;
    case IR_TRY: d->ops.try_(d, s); break;
    default: dyn_unimplemented(d, "statement");
    }
}

const char *dyn_base_expr_stmt(Dyn *d, const IrNode *x) { return D0(d, x); }

const char *dyn_base_decl(Dyn *d, const char *name, const char *value, const IrNode *s) {
    (void)s;
    return DF(d, "%s = %s", d->ops.var(d, name), value);
}

void dyn_base_assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX) {
        const char *obj = DE(d, target->obj, A_);
        const char *index = D0(d, target->index);
        const char *v = D0(d, value);
        d->ops.line(d, IS(target->recv, "dict") ? d->ops.dict_set(d, obj, index, v) : d->ops.list_set(d, obj, index, v));
    } else {
        const char *t = D0(d, target);
        d->ops.line(d, DF(d, "%s = %s", t, D0(d, value)));
    }
}

const char *dyn_base_dict_set(Dyn *d, const char *dict, const char *key, const char *value) {
    return DF(d, "%s[%s] = %s", dict, key, value);
}

const char *dyn_base_list_set(Dyn *d, const char *xs, const char *i, const char *value) {
    return RT(d, "set_at", xs, i, value);
}

void dyn_base_aug_assign(Dyn *d, const IrNode *s) {
    const IrNode *t = s->target;
    if (t->ty->kind == TY_LIST && IS(s->op, "+")) {
        const char *xs = DE(d, t, A_);
        d->ops.line(d, d->ops.list_extend(d, xs, D0(d, s->value)));
        return;
    }
    DEx v = d->ops.binop(d, s->op, t, s->value, t->ty);
    d->ops.assign(d, t, dyn_raw(d, t->ty, s->line, v.s, v.p));
}

void dyn_base_if_chain(Dyn *d, const IrNode *s) {
    DW(d, d->ops.if_open(d, D0(d, s->cond)));
    kw_in(d->w);
    d->ops.block(d, &s->then);
    kw_out(d->w);
    const IrList *rest = &s->orelse;
    while (rest->count == 1 && rest->items[0]->k == IR_IF) {
        if (d->source_comments) kw_source(d->w, d->comment, d->spec, rest->items[0]->line);
        DW(d, d->ops.elif_open(d, D0(d, rest->items[0]->cond)));
        kw_in(d->w);
        d->ops.block(d, &rest->items[0]->then);
        kw_out(d->w);
        rest = &rest->items[0]->orelse;
    }
    if (rest->count) {
        DW(d, d->ops.else_open(d));
        kw_in(d->w);
        d->ops.block(d, rest);
        kw_out(d->w);
    }
    d->ops.close(d);
}

void dyn_base_if_then(Dyn *d, const char *cond, const char *action) {
    DW(d, d->ops.if_open(d, cond));
    kw_in(d->w);
    d->ops.line(d, action);
    kw_out(d->w);
    d->ops.close(d);
}

void dyn_base_loop(Dyn *d, const char *head, const IrList *body, const IrNode *s) {
    DW(d, head);
    kw_in(d->w);
    d->ops.loop_body(d, body, s);
    kw_out(d->w);
    d->ops.close(d);
}

void dyn_loop_first(Dyn *d) {
    if (!d->loop_first) return;
    d->ops.line(d, d->loop_first);
    d->loop_first = NULL;
}

void dyn_base_loop_body(Dyn *d, const IrList *body, const IrNode *s) {
    (void)s;
    dyn_loop_first(d);
    d->ops.block(d, body);
}

void dyn_base_close(Dyn *d) { DW(d, "end"); }

void dyn_base_try_(Dyn *d, const IrNode *s) {
    (void)s;
    dyn_unimplemented(d, "try_");
}

const char *dyn_base_if_open(Dyn *d, const char *cond) { return DF(d, "if %s", cond); }
const char *dyn_base_elif_open(Dyn *d, const char *cond) { return DF(d, "elsif %s", cond); }
const char *dyn_base_else_open(Dyn *d) {
    (void)d;
    return "else";
}
const char *dyn_base_while_open(Dyn *d, const char *cond) { return DF(d, "while %s", cond); }

const char *dyn_base_for_range_open(Dyn *d, const IrNode *s) {
    (void)s;
    dyn_unimplemented(d, "for_range_open");
}

const char *dyn_base_foreach_open(Dyn *d, const IrNode *s) {
    (void)s;
    dyn_unimplemented(d, "foreach_open");
}

const char *dyn_base_break_(Dyn *d) {
    (void)d;
    return "break";
}

const char *dyn_base_continue_(Dyn *d) {
    (void)d;
    return "next";
}

const char *dyn_base_return_(Dyn *d, const char *value) { return value ? DF(d, "return %s", value) : "return"; }

const char *dyn_base_raise_(Dyn *d, const char *msg) { return RT(d, "raise_error", msg); }

/* ------------------------------------------------------------------------------------------------ expressions */

const char *dyn_base_e(Dyn *d, const IrNode *x, int prec) {
    DEx r = d->ops.e_(d, x);
    return r.p < prec ? DF(d, "(%s)", r.s) : r.s;
}

const char *dyn_base_concat(Dyn *d, const char *a, const char *b) { return DF(d, "%s + %s", a, b); }

static double const_number(const IrNode *c) {
    return c->cv == CV_FLOAT ? c->f : c->cv == CV_BOOL ? (c->b ? 1.0 : 0.0) : (double)c->i;
}

DEx dyn_base_binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    if (d->FOLD_FLOAT_CONSTANTS && ir_teq(ty, T_FLOAT) && (IS(op, "+") || IS(op, "-") || IS(op, "*")) &&
        left->k == IR_CONST && right->k == IR_CONST) {
        double a = const_number(left), b = const_number(right);
        double v = IS(op, "+") ? a + b : IS(op, "-") ? a - b : a * b;
        return d->ops.e_(d, ir_const_float(d->A, left->line, v));
    }
    const char *rt_fn = NULL;
    if (IS(op, "+") && ty->kind == TY_LIST) rt_fn = "concat";
    else if (IS(op, "+") && ir_teq(ty, T_STR)) {
        const char *l = DE(d, left, PREC_ADD);
        return (DEx){d->ops.concat(d, l, DE(d, right, PREC_ADD + 1)), PREC_ADD};
    } else if (IS(op, "*") && ir_teq(ty, T_STR)) rt_fn = "repeat";
    else if (IS(op, "/")) rt_fn = "div";
    else if (IS(op, "//")) rt_fn = ir_teq(ty, T_INT) ? "floordiv" : "floordiv_f";
    else if (IS(op, "%")) rt_fn = ir_teq(ty, T_INT) ? "mod" : "mod_f";
    else if (IS(op, "**")) {
        if (ir_teq(ty, T_INT)) rt_fn = "ipow";
        else {
            const char *l = DE(d, left, A_);
            return d->ops.fpow(d, l, DE(d, right, A_));
        }
    }
    if (rt_fn) {
        const char *l = D0(d, left);
        return (DEx){RT(d, rt_fn, l, D0(d, right)), A_};
    }
    int p = kit_prec(op);
    const char *native = IS(op, "+") ? d->op_plus : IS(op, "-") ? d->op_minus : IS(op, "*") ? d->op_times : NULL;
    if (!native) dyn_unimplemented(d, DF(d, "native_ops[%s]", op));
    const char *l = DE(d, left, p);
    return (DEx){DF(d, "%s %s %s", l, native, DE(d, right, p + 1)), p};
}

DEx dyn_base_fpow(Dyn *d, const char *a, const char *b) { return (DEx){DF(d, "%s ** %s", a, b), PREC_POW}; }

DEx dyn_base_compare(Dyn *d, const IrNode *x) {
    if (IS(x->op, "in") || IS(x->op, "not in")) {
        const IrType *rt = x->right->ty;
        const char *s;
        const char *r = (rt->kind == TY_DICT || rt->kind == TY_SET) ? DE(d, x->right, A_) : D0(d, x->right);
        const char *l = D0(d, x->left);
        if (rt->kind == TY_DICT) s = d->ops.has_key(d, r, l);
        else if (rt->kind == TY_SET) s = d->ops.set_has(d, r, l);
        else if (rt->kind == TY_LIST) s = RT(d, "contains", r, l);
        else s = RT(d, "str_contains", r, l);
        bool negate = IS(x->op, "not in");
        return (DEx){negate ? DF(d, "%s%s", d->NOT, s) : s, negate ? PREC_NOT : A_};
    }
    const IrType *lt = x->left->ty;
    if ((IS(x->op, "==") || IS(x->op, "!=")) && d->ops.deep(d, lt)) {
        const char *l = D0(d, x->left);
        const char *s = RT(d, "eq", l, D0(d, x->right));
        bool negate = IS(x->op, "!=");
        return (DEx){negate ? DF(d, "%s%s", d->NOT, s) : s, negate ? PREC_NOT : A_};
    }
    return d->ops.cmp_op(d, x->op, x->left, x->right);
}

DEx dyn_base_cmp_op(Dyn *d, const char *op, const IrNode *left, const IrNode *right) {
    int p = PREC_CMP;
    const char *o = IS(op, "==") ? d->ops.op_eq(d, left->ty) : IS(op, "!=") ? d->ops.op_ne(d, left->ty) : op;
    const char *l = DE(d, left, p + 1);
    return (DEx){DF(d, "%s %s %s", l, o, DE(d, right, p + 1)), p};
}

const char *dyn_base_has_key(Dyn *d, const char *dict, const char *key) { return RT(d, "has_key", dict, key); }
const char *dyn_base_set_has(Dyn *d, const char *set, const char *x) { return RT(d, "set_has", set, x); }

static bool float_is_neg_prec(double v) { return !(v >= 0) || isinf(v); }

DEx dyn_base_e_(Dyn *d, const IrNode *x) {
    switch (x->k) {
    case IR_RAW: return (DEx){x->code, x->prec};
    case IR_CONST:
        switch (x->cv) {
        case CV_NONE: return (DEx){d->NONE_LIT, A_};
        case CV_BOOL: return (DEx){x->b ? d->TRUE_ : d->FALSE_, A_};
        case CV_INT: return (DEx){d->ops.lit_int(d, x->i), x->i >= 0 ? A_ : PREC_NEG};
        case CV_FLOAT: return (DEx){d->ops.lit_float(d, x->f), float_is_neg_prec(x->f) ? PREC_NEG : A_};
        default: return (DEx){d->ops.lit_str(d, x->s), A_};
        }
    case IR_NAME:
        if (IS(x->kind, "self")) return (DEx){d->ops.self_ref_code(d), A_};
        if (IS(x->kind, "const")) return (DEx){d->ops.const_ref(d, x->id), A_};
        return (DEx){d->ops.var(d, x->id), A_};
    case IR_FIELDGET: return (DEx){d->ops.field(d, DE(d, x->obj, A_), x->name), A_};
    case IR_ENUMMEMBER: return (DEx){d->ops.enum_member(d, x->enum_, x->member), A_};
    case IR_NEW: {
        IrList args = {0};
        dyn_new_args(d, x, &args);
        IrStrs codes = dyn_exprs(d, &args);
        const char *s = d->ops.new_(d, x->cls, &codes);
        md_vec_free(&args);
        md_vec_free(&codes);
        return (DEx){s, A_};
    }
    case IR_CALL: {
        IrStrs codes = dyn_exprs(d, &x->args);
        const char *s = d->ops.call(d, d->ops.fname(d, x->func), &codes);
        md_vec_free(&codes);
        return (DEx){s, A_};
    }
    case IR_METHODCALL: return d->ops.method_call(d, x);
    case IR_STATICCALL: {
        IrStrs codes = dyn_exprs(d, &x->args);
        const char *s = d->ops.static_call(d, x->cls, d->ops.mname(d, x->method), &codes);
        md_vec_free(&codes);
        return (DEx){s, A_};
    }
    case IR_SUPERCALL: return (DEx){d->ops.super_call(d, x), A_};
    case IR_BUILTIN: return d->ops.builtin(d, x);
    case IR_BUILTINMETHOD: return d->ops.bmethod(d, x);
    case IR_BINOP: return d->ops.binop(d, x->op, x->left, x->right, x->ty);
    case IR_COMPARE: return d->ops.compare(d, x);
    case IR_BOOLOP: {
        int p = kit_prec(x->op);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->values.count; ++i) md_vec_push(&parts, DE(d, x->values.items[i], p + 1));
        const char *s = join(d, &parts, DF(d, " %s ", IS(x->op, "and") ? d->AND : d->OR));
        md_vec_free(&parts);
        return (DEx){s, p};
    }
    case IR_NOT: return (DEx){DF(d, "%s%s", d->NOT, DE(d, x->operand, A_)), PREC_NOT};
    case IR_NEG:
        if (ir_teq(x->ty, T_FLOAT) && d->NEG_FLOAT_BY_MULTIPLY)
            return (DEx){DF(d, "-1.0 * %s", DE(d, x->operand, PREC_MUL + 1)), PREC_MUL};
        return (DEx){DF(d, "-%s", DE(d, x->operand, A_)), PREC_NEG};
    case IR_IFEXP: {
        const char *c = DE(d, x->cond, 1);
        const char *a = DE(d, x->then_x, 1);
        return (DEx){d->ops.ifexp(d, c, a, DE(d, x->else_x, 1)), 0};
    }
    case IR_INDEX: {
        const char *obj = IS(x->recv, "str") ? D0(d, x->obj) : DE(d, x->obj, A_);
        const char *index = D0(d, x->index);
        if (IS(x->recv, "dict")) return (DEx){d->ops.dict_get(d, obj, index), A_};
        if (IS(x->recv, "str")) return (DEx){RT(d, "char_at", obj, index), A_};
        return (DEx){d->ops.list_get(d, obj, index), A_};
    }
    case IR_SLICE: {
        const char *lo = x->lo ? D0(d, x->lo) : d->NONE_LIT;
        const char *hi = x->hi ? D0(d, x->hi) : d->NONE_LIT;
        const char *obj = D0(d, x->obj);
        return (DEx){RT(d, IS(x->recv, "str") ? "slice_str" : "slice", obj, lo, hi), A_};
    }
    case IR_LISTLIT: {
        IrStrs codes = dyn_exprs(d, &x->elems);
        const char *s = d->ops.list_lit(d, &codes, x->ty);
        md_vec_free(&codes);
        return (DEx){s, A_};
    }
    case IR_SETLIT: {
        IrStrs codes = dyn_exprs(d, &x->elems);
        const char *s = d->ops.set_lit(d, &codes, x->ty);
        md_vec_free(&codes);
        return (DEx){s, A_};
    }
    case IR_DICTLIT: {
        IrStrs keys = {0}, values = {0};
        for (size_t i = 0; i < x->keys.count; ++i) {
            md_vec_push(&keys, D0(d, x->keys.items[i]));
            md_vec_push(&values, D0(d, x->values.items[i]));
        }
        const char *s = d->ops.dict_lit(d, &keys, &values, x->ty);
        md_vec_free(&keys);
        md_vec_free(&values);
        return (DEx){s, A_};
    }
    case IR_FSTRING: return (DEx){d->ops.fstring(d, x), A_};
    case IR_ISNONE: return (DEx){d->ops.is_none(d, DE(d, x->operand, PREC_CMP + 1), x->negate), PREC_CMP};
    case IR_UNWRAP:
    case IR_UPCAST: return d->ops.e_(d, x->operand);
    case IR_LISTCOMP: return (DEx){d->ops.listcomp(d, x), A_};
    case IR_LAMBDA: {
        if (x->ref) return (DEx){d->ops.func_ref(d, d->ops.fname(d, x->ref), x), A_};
        IrStrs params = {0};
        for (size_t i = 0; i < x->params.count; ++i) md_vec_push(&params, d->ops.var(d, x->params.items[i]->name));
        const char *s = d->ops.lambda_(d, &params, D0(d, x->lbody), x);
        md_vec_free(&params);
        return (DEx){s, PREC_TERNARY};
    }
    case IR_CALLVALUE: {
        IrStrs codes = dyn_exprs(d, &x->args);
        const char *callee = DE(d, x->callee, A_);
        const char *s = d->ops.call_value(d, callee, &codes);
        md_vec_free(&codes);
        return (DEx){s, A_};
    }
    case IR_ERRORMESSAGE: return (DEx){d->ops.error_message(d, d->ops.var(d, x->var)), A_};
    case IR_COPYOF: return (DEx){RT(d, "copy", D0(d, x->operand)), A_};
    default: dyn_unimplemented(d, "expression");
    }
}

DEx dyn_base_method_call(Dyn *d, const IrNode *x) {
    IrStrs args = dyn_exprs(d, &x->args);
    const char *op = dyn_operator_method(x->method);
    if (op && d->ops.operator_methods(d)) {
        int p = (IS(op, "<") || IS(op, "<=") || IS(op, ">") || IS(op, ">=") || IS(op, "==")) ? PREC_CMP : kit_prec(op);
        md_vec_free(&args);
        const char *obj = DE(d, x->obj, p);
        return (DEx){DF(d, "%s %s %s", obj, op, DE(d, x->args.items[0], p + 1)), p};
    }
    const char *obj = DE(d, x->obj, A_);
    const char *s = d->ops.mcall(d, obj, d->ops.mname(d, x->method), &args);
    md_vec_free(&args);
    return (DEx){s, A_};
}

bool dyn_base_operator_methods(Dyn *d) {
    (void)d;
    return false;
}

const char *dyn_base_is_none(Dyn *d, const char *v, bool negate) {
    return DF(d, "%s %s %s", v, negate ? "!=" : "==", d->NONE_LIT);
}

const char *dyn_base_ifexp(Dyn *d, const char *c, const char *a, const char *b) { return DF(d, "%s ? %s : %s", c, a, b); }

const char *dyn_base_dict_get(Dyn *d, const char *dict, const char *key) { return RT(d, "get_key", dict, key); }
const char *dyn_base_list_get(Dyn *d, const char *xs, const char *i) { return RT(d, "at", xs, i); }
const char *dyn_base_list_extend(Dyn *d, const char *xs, const char *ys) { return RT(d, "extend", xs, ys); }

const char *dyn_base_list_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    (void)ty;
    return DF(d, "[%s]", join(d, elems, ", "));
}

const char *dyn_base_set_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    return RT(d, "set_of", d->ops.list_lit(d, elems, ir_list_t(ty->elem)));
}

const char *dyn_base_dict_lit(Dyn *d, const IrStrs *keys, const IrStrs *values, const IrType *ty) {
    (void)ty;
    IrStrs parts = {0};
    for (size_t i = 0; i < keys->count; ++i) md_vec_push(&parts, DF(d, "%s => %s", keys->items[i], values->items[i]));
    const char *s = DF(d, "{%s}", join(d, &parts, ", "));
    md_vec_free(&parts);
    return s;
}

const char *dyn_base_error_message(Dyn *d, const char *v) { return DF(d, "%s.message", v); }

const char *dyn_base_func_ref(Dyn *d, const char *name, const IrNode *x) {
    IrStrs params = {0};
    for (size_t i = 0; i < x->params.count; ++i) md_vec_push(&params, d->ops.var(d, x->params.items[i]->name));
    const char *s = d->ops.lambda_(d, &params, d->ops.call(d, name, &params), x);
    md_vec_free(&params);
    return s;
}

const char *dyn_base_lambda_(Dyn *d, const IrStrs *params, const char *body, const IrNode *x) {
    (void)params;
    (void)body;
    (void)x;
    dyn_unimplemented(d, "lambda_");
}

const char *dyn_base_call_value(Dyn *d, const char *f, const IrStrs *args) {
    return DF(d, "%s.call(%s)", f, join(d, args, ", "));
}

const char *dyn_base_super_call(Dyn *d, const IrNode *x) {
    (void)x;
    dyn_unimplemented(d, "super_call");
}

const char *dyn_base_listcomp(Dyn *d, const IrNode *x) {
    const char *out = d->ops.comp_source(d, x);
    const char *v = d->ops.var(d, x->var);
    IrStrs params = DSTRS(v);
    if (x->cond) out = RT(d, "filter", out, d->ops.lambda_(d, &params, D0(d, x->cond), NULL));
    const char *s = RT(d, "map", out, d->ops.lambda_(d, &params, D0(d, x->elem), NULL));
    md_vec_free(&params);
    return s;
}

const char *dyn_base_comp_source(Dyn *d, const IrNode *x) {
    if (ir_teq(x->iter->ty, T_STR)) return RT(d, "chars", D0(d, x->iter));
    return D0(d, x->iter);
}

/* ------------------------------------------------------------------------------------------------ f-strings */

const char *dyn_base_fstring(Dyn *d, const IrNode *x) {
    IrStrs parts = {0};
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) md_vec_push(&parts, d->ops.lit_str(d, part->text));
        else md_vec_push(&parts, d->ops.fmt(d, part->expr, part->spec));
    }
    if (!parts.count) return d->ops.lit_str(d, "");
    const char *out = parts.items[0];
    for (size_t i = 1; i < parts.count; ++i) out = d->ops.concat(d, out, parts.items[i]);
    md_vec_free(&parts);
    return out;
}

/* int(spec[1:-1]) of a `.Nf` spec */
static int64_t spec_digits(const char *spec) {
    size_t n = strlen(spec);
    char digits[32] = {0};
    if (n >= 2 && n - 2 < sizeof digits) memcpy(digits, spec + 1, n - 2);
    return strtoll(digits, NULL, 10);
}

const char *dyn_base_fmt(Dyn *d, const IrNode *ex, const char *spec) {
    if (spec && *spec) {
        const char *v = D0(d, ex);
        return RT(d, "fixed", v, d->ops.lit_int(d, spec_digits(spec)));
    }
    if (ir_teq(ex->ty, T_STR)) return DE(d, ex, A_);
    return d->ops.to_str(d, ex);
}

const char *dyn_base_to_str(Dyn *d, const IrNode *ex) { return RT(d, "str", D0(d, ex)); }

/* ------------------------------------------------------------------------------------------------ built-ins */

static bool const_is_int(const IrNode *x) { return x->k == IR_CONST && (x->cv == CV_INT || x->cv == CV_BOOL); }

DEx dyn_base_builtin(Dyn *d, const IrNode *x) {
    const IrList *a = &x->args;
    const char *n = x->name;
    IrStrs args = dyn_exprs(d, a);
    const char *a0 = args.count > 0 ? args.items[0] : NULL;
    DEx out;
    if (IS(n, "print")) {
        out = (DEx){d->ops.print_(d, x), A_};
    } else if (IS(n, "len")) {
        const IrType *t = a->items[0]->ty;
        const char *kind = ir_teq(t, T_STR) ? "str" : t->kind == TY_DICT ? "dict" : t->kind == TY_SET ? "set" : "list";
        out = (DEx){d->ops.length(d, DE(d, a->items[0], A_), kind), A_};
    } else if (IS(n, "str")) {
        out = ir_teq(a->items[0]->ty, T_STR) ? (DEx){D0(d, a->items[0]), A_} : (DEx){d->ops.to_str(d, a->items[0]), A_};
    } else if (IS(n, "repr")) {
        out = (DEx){RT(d, "repr", a0), A_};
    } else if (IS(n, "int")) {
        const IrType *t = a->items[0]->ty;
        if (ir_teq(t, T_INT)) out = d->ops.e_(d, a->items[0]);
        else if (ir_teq(t, T_STR)) out = (DEx){RT(d, "parse_int", a0), A_};
        else if (ir_teq(t, T_BOOL))
            {
            const char *c = DE(d, a->items[0], 1);
            const char *one = d->ops.lit_int(d, 1);
            out = (DEx){d->ops.ifexp(d, c, one, d->ops.lit_int(d, 0)), 0};
        }
        else out = (DEx){RT(d, "to_int", a0), A_};
    } else if (IS(n, "float")) {
        if (ir_teq(a->items[0]->ty, T_STR)) out = (DEx){RT(d, "parse_float", a0), A_};
        else if (const_is_int(a->items[0])) out = (DEx){d->ops.lit_float(d, const_number(a->items[0])), A_};
        else out = (DEx){d->ops.to_float(d, a0), A_};
    } else if (IS(n, "abs")) {
        out = (DEx){RT(d, "abs", a0), A_};
    } else if (IS(n, "enum_name")) {
        out = (DEx){d->ops.field(d, DE(d, a->items[0], A_), "name"), A_};
    } else if (IS(n, "enum_value")) {
        out = (DEx){d->ops.field(d, DE(d, a->items[0], A_), "value"), A_};
    } else if (IS(n, "floor") || IS(n, "ceil")) {
        out = (DEx){RT(d, n, a0), A_};
    } else if (dyn_is_math(n)) {
        out = (DEx){d->ops.rt(d, n, &args), A_};
    } else if (IS(n, "min") || IS(n, "max")) {
        out = a->count == 1 ? (DEx){RT(d, DF(d, "%s_of", n), a0), A_} : (DEx){d->ops.rt(d, n, &args), A_};
    } else if (IS(n, "sum")) {
        out = (DEx){RT(d, ir_teq(x->ty, T_INT) ? "sum_int" : "sum_float", a0), A_};
    } else if (IS(n, "sorted_by")) {
        out = (DEx){d->ops.rt(d, "sorted_by", &args), A_};
    } else if (IS(n, "min_by") || IS(n, "max_by")) {
        out = (DEx){RT(d, n, a0, args.items[1]), A_};
    } else if (IS(n, "sorted")) {
        out = (DEx){RT(d, "sorted", a0), A_};
    } else if (IS(n, "round")) {
        out = (DEx){a->count == 2 ? d->ops.rt(d, "round_to", &args) : RT(d, "round_int", a0), A_};
    } else if (IS(n, "some")) {
        out = d->ops.e_(d, a->items[0]);
    } else if (IS(n, "range")) {
        out = (DEx){d->ops.rt(d, "range", &args), A_};
    } else if (IS(n, "set")) {
        out = (DEx){RT(d, "set_of", a0), A_};
    } else if (IS(n, "set_items")) {
        out = (DEx){RT(d, "set_items", a0), A_};
    } else if (IS(n, "read_line") || IS(n, "arguments") || IS(n, "read_text") || IS(n, "write_text") ||
               IS(n, "file_exists")) {
        out = (DEx){d->ops.rt(d, n, &args), A_};   /* input, arguments and files: the runtime's own */
    } else {
        dyn_unimplemented(d, n);
    }
    md_vec_free(&args);
    return out;
}

const char *dyn_base_to_float(Dyn *d, const char *v) { return RT(d, "to_float", v); }

const char *dyn_wrap(Dyn *d, const char *v) {
    bool bare = *v != 0;
    for (const char *p = v; bare && *p; ++p) bare = isalnum((unsigned char)*p) || *p == '_' || *p == '$';
    return bare ? v : DF(d, "(%s)", v);
}

const char *dyn_base_length(Dyn *d, const char *v, const char *kind) { return RT(d, IS(kind, "str") ? "str_len" : "len", v); }

const char *dyn_base_print_(Dyn *d, const IrNode *x) {
    IrStrs args = dyn_exprs(d, &x->args);
    const char *s = d->ops.rt(d, "print", &args);
    md_vec_free(&args);
    return s;
}

DEx dyn_base_bmethod(Dyn *d, const IrNode *x) {
    const IrNode *o = x->obj;
    IrStrs args = dyn_exprs(d, &x->args);
    IrStrs all = {0};
    md_vec_push(&all, D0(d, o));
    for (size_t i = 0; i < args.count; ++i) md_vec_push(&all, args.items[i]);
    const char *s;
    if (IS(x->name, "sort_by")) {
        s = d->ops.rt(d, "sort_by", &all);
    } else {
        const char *prefix = IS(x->recv, "str") ? "str_" : IS(x->recv, "list") ? "" : IS(x->recv, "dict") ? "dict_" : "set_";
        s = d->ops.rt(d, DF(d, "%s%s", prefix, x->name), &all);
    }
    md_vec_free(&args);
    md_vec_free(&all);
    return (DEx){s, A_};
}

/* ------------------------------------------------------------------------------------------------ setup */

void dyn_init(Dyn *d, MdArena *arena, const IrModule *m, const char *spec, BkFail *fail) {
    memset(d, 0, sizeof *d);
    d->A = arena;
    d->m = m;
    d->spec = spec;
    d->fail = fail;
    d->indent_unit = "  ";
    d->comment = "#";
    d->stmt_end = "";
    d->self_ref = "self";
    d->TRUE_ = "true";
    d->FALSE_ = "false";
    d->NONE_LIT = "nil";
    d->AND = "&&";
    d->OR = "||";
    d->NOT = "!";
    d->op_plus = "+";
    d->op_minus = "-";
    d->op_times = "*";
    DynOps *o = &d->ops;
#define BASE(hook) o->hook = dyn_base_##hook
    BASE(ident); BASE(var); BASE(clash_with_methods); BASE(fname); BASE(mname); BASE(fresh); BASE(deep);
    BASE(rules); BASE(self_ref_code); BASE(lit_int); BASE(lit_float); BASE(lit_str); BASE(op_eq); BASE(op_ne);
    BASE(rt); BASE(call); BASE(field); BASE(mcall); BASE(new_); BASE(static_call); BASE(enum_member);
    BASE(const_ref); BASE(block); BASE(line); BASE(stmt); BASE(expr_stmt); BASE(decl); BASE(assign);
    BASE(dict_set); BASE(list_set); BASE(aug_assign); BASE(if_chain); BASE(if_then); BASE(loop); BASE(loop_body);
    BASE(close); BASE(try_); BASE(if_open); BASE(elif_open); BASE(else_open); BASE(while_open);
    BASE(for_range_open); BASE(foreach_open); BASE(break_); BASE(continue_); BASE(return_); BASE(raise_); BASE(e);
    BASE(concat); BASE(binop); BASE(fpow); BASE(compare); BASE(cmp_op); BASE(has_key); BASE(set_has); BASE(e_);
    BASE(method_call); BASE(operator_methods); BASE(is_none); BASE(ifexp); BASE(dict_get); BASE(list_get);
    BASE(list_extend); BASE(list_lit); BASE(set_lit); BASE(dict_lit); BASE(error_message); BASE(func_ref);
    BASE(lambda_); BASE(call_value); BASE(super_call); BASE(listcomp); BASE(comp_source); BASE(fstring); BASE(fmt);
    BASE(to_str); BASE(builtin); BASE(to_float); BASE(length); BASE(print_); BASE(bmethod);
#undef BASE
}

/* ------------------------------------------------------------------------------------------------ pack helpers */

void dyn_doc(Dyn *d, const char *text, const char *style) {
    if (!text || !*text) return;
    IrStrs lines = {0};
    kit_doc_comment(d->A, text, style, &lines);
    for (size_t i = 0; i < lines.count; ++i) DW(d, lines.items[i]);
    md_vec_free(&lines);
}

const char *dyn_params(Dyn *d, const IrFunc *f) {
    IrStrs names = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&names, d->ops.var(d, f->params.items[i]->name));
    const char *s = join(d, &names, ", ");
    md_vec_free(&names);
    return s;
}

const char *dyn_rt_obj(Dyn *d, const char *name, const IrNode *o, const IrStrs *args) {
    IrStrs all = {0};
    md_vec_push(&all, D0(d, o));
    for (size_t i = 0; i < args->count; ++i) md_vec_push(&all, args->items[i]);
    const char *s = d->ops.rt(d, name, &all);
    md_vec_free(&all);
    return s;
}

void dyn_native_body(Dyn *d, const KitPack *pack, const char *comment) {
    IrStrs top = {0}, body = {0};
    kit_native_source(d->A, d->m, pack, d->spec, comment, NULL, false, &top, &body);
    for (size_t i = 0; i < body.count; ++i) DW(d, body.items[i]);
    md_vec_free(&top);
    md_vec_free(&body);
}

typedef struct {
    const IrModule *m;
    const char *spec;
    const MdFiles *out;
    DynSetup setup;
    void (*write)(Dyn *d, const MdFiles *out);
} EmitCtx;

static void emit_run(void *ctx, BkFail *fail) {
    EmitCtx *c = ctx;
    MdArena arena = {0};
    Dyn d;
    c->setup(&d, &arena, c->m, c->spec, fail);
    c->write(&d, c->out);
    md_arena_free(&arena);
}

bool dyn_emit(const IrModule *m, const char *spec, const MdFiles *out, DynSetup setup,
              void (*write)(Dyn *d, const MdFiles *out)) {
    EmitCtx c = {m, spec, out, setup, write};
    return bk_emit(out, emit_run, &c);
}

char *dyn_native_sig(const IrModule *m, const IrFunc *f, DynSetup setup, const char *(*sig)(Dyn *d, const IrFunc *f)) {
    MdArena arena = {0};
    BkFail fail;
    Dyn d;
    char *volatile out = NULL;
    ir_types_init();   /* the pack's own copy of the primitive types (emit_module sets it up through bk_emit) */
    if (setjmp(fail.jump) == 0) {
        setup(&d, &arena, m, "", &fail);
        out = bk_strdup(sig(&d, f));
    }
    md_arena_free(&arena);
    return out;
}

void dyn_runtime_file(const MdFiles *out, const BkRuntimeFile *files, size_t count, const char *path) {
    for (size_t i = 0; i < count; ++i)
        if (strcmp(files[i].path, path) == 0) {
            out->file(out->context, path, files[i].text, files[i].size);
            return;
        }
}
