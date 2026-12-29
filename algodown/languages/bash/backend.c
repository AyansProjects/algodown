/* Algodown core -> Bash (a script plus the files of runtime/ next to it): a port of the reference compiler's
 * languages/bash/backend.py. What is written here must mean the same to every Bash since 3.2. The runtime's core,
 * mdc.sh, loads the modules mdc_bash_<major>_<minor>.sh that serve the Bash running it. One added to runtime/ needs no
 * change here.
 *
 * Every value is one string with a one-letter type tag (`i42`, `f2.5`, `shello`, `b1`, `n`, `h7`, `eColor.RED`;
 * see runtime/mdc.sh). Bash can't nest a call inside an expression, so expressions are written out as a run of
 * statements: each call leaves its result in REPLY and the next line keeps it (`t1=$REPLY`); what bash can say in
 * one word (int arithmetic, string joins, field reads) stays one word: `"i$(( ${a:1} + 1 ))"`, `"s${name:1}!"`.
 * Floats go through the awk helper (`mdc_f + "$a" "$b"`), since bash has no floats.
 *
 * Functions return their value in REPLY and their status says whether they raised: `f "$x" || return 1` passes an
 * Error on; a `try` is a loop run once that an Error leaves with `break N`, followed by the handler (the checker
 * forbids return/break/continue inside `try`, so every `break` there is ours).
 *
 * The reference walks the IR with its own e() (a word for an expression, with an optional destination for a
 * call's REPLY) rather than the dynamic base's; it shares the base's helpers over the IR. */
#include "../../core/dynamic.h"

#include <stdio.h>

#include "runtime_files.h"

static const char *const RESERVED[] = {
    /* keywords */
    "if", "then", "else", "elif", "fi", "case", "esac", "for", "select", "while", "until", "do", "done", "in",
    "function", "time", "coproc",
    /* builtins */
    "alias", "bg", "bind", "break", "builtin", "caller", "cd", "command", "compgen", "complete", "compopt",
    "continue", "declare", "dirs", "disown", "echo", "enable", "eval", "exec", "exit", "export", "false", "fc", "fg",
    "getopts", "hash", "help", "history", "jobs", "kill", "let", "local", "logout", "mapfile", "popd", "printf",
    "pushd", "pwd", "read", "readarray", "readonly", "return", "set", "shift", "shopt", "source", "suspend", "test",
    "times", "trap", "true", "type", "typeset", "ulimit", "umask", "unalias", "unset", "wait", "awk", "main", NULL};

static const char *const SPECIAL[] = {
    "BASH", "BASHOPTS", "BASHPID", "BASH_ALIASES", "BASH_ARGC", "BASH_ARGV", "BASH_ARGV0", "BASH_CMDS",
    "BASH_COMMAND", "BASH_LINENO", "BASH_SOURCE", "BASH_SUBSHELL", "BASH_VERSINFO", "BASH_VERSION", "COLUMNS",
    "COMP_CWORD", "DIRSTACK", "EPOCHREALTIME", "EPOCHSECONDS", "EUID", "FUNCNAME", "GROUPS", "HISTCMD", "HISTFILE",
    "HOME", "HOSTNAME", "HOSTTYPE", "IFS", "LANG", "LINENO", "LINES", "MACHTYPE", "OLDPWD", "OPTARG", "OPTERR",
    "OPTIND", "OSTYPE", "PATH", "PIPESTATUS", "PPID", "PS1", "PS2", "PS3", "PS4", "PWD", "RANDOM", "READLINE_LINE",
    "REPLY", "SECONDS", "SHELL", "SHELLOPTS", "SHLVL", "SRANDOM", "TERM", "TMPDIR", "UID", "LC_ALL", "LC_CTYPE",
    "LC_COLLATE", "self", "clo", NULL};

static const char *const NAMES[][2] = {
    {"new", "new_"}, {"init", "init_"},   /* the constructor's own */
    {"__add__", "op_add"}, {"__sub__", "op_sub"}, {"__mul__", "op_mul"}, {"__truediv__", "op_div"}, {"__lt__", "op_lt"},
    {"__le__", "op_le"}, {"__gt__", "op_gt"}, {"__ge__", "op_ge"}, {"__eq__", "op_eq"}, {"__str__", "mdc_str"}};

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

static bool starts(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i)
        if (md_ends_with(dests->items[i], ".sh"))
            md_vec_push(out, md_format(A, "source \"${BASH_SOURCE[0]%%/*}/%s\"", dests->items[i]));
}

static const KitPack PACK = {"bash", false, glue};

/* One bash function being written: its locals, temporaries, and how deep in loops and `try`s we are. */
typedef struct {
    MdMap locals;                /* name -> NULL, in order */
    int n, loops;
    MD_VEC(int) trys;
    MdMap renames;               /* name -> const char * */
} Frame;

typedef struct {
    Frame *frame;
    MdMap const_names;
    MdMap payloads;              /* word -> what it holds, without the tag, as text inside "..." */
    MD_VEC(IrStrs) lambdas;
    int nlambda;
} Bs;

#define BS(d) ((Bs *)(d)->lang)

static Frame *frame_new(Dyn *d) {
    Frame *f = md_alloc(d->A, sizeof(Frame));
    memset(f, 0, sizeof *f);
    return f;
}

static void frame_free(Frame *f) {
    md_map_free(&f->locals);
    md_map_free(&f->renames);
    md_vec_free(&f->trys);
}

/* ------------------------------------------------------------------------------------------------ text */

/* Text as it goes inside double quotes. */
static const char *dq(Dyn *d, const char *text) {
    MdBuf b = {0};
    for (const char *p = text; *p; ++p) {
        if (*p == '\\' || *p == '"' || *p == '$' || *p == '`') md_buf_putc(&b, '\\');
        md_buf_putc(&b, *p);
    }
    char *r = md_buf_take(&b, d->A);
    md_buf_free(&b);
    return r ? r : "";
}

static bool safe_char(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || strchr("_.,:+=@%/^-", c);
}

/* A shell word that stands for exactly `text`. */
static const char *quote(Dyn *d, const char *text) {
    bool safe = *text != 0;
    bool plain = !strchr(text, '\'');
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (!safe_char(*p)) safe = false;
        if (*p < 32 || *p == 127) plain = false;
    }
    if (safe) return text;
    if (plain) return DF(d, "'%s'", text);
    MdBuf b = {0};
    md_buf_put(&b, "$'");
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        unsigned char c = *p;
        if (c == '\\' || c == '\'') {
            md_buf_putc(&b, '\\');
            md_buf_putc(&b, (char)c);
        } else if (c == '\n') md_buf_put(&b, "\\n");
        else if (c == '\t') md_buf_put(&b, "\\t");
        else if (c == '\r') md_buf_put(&b, "\\r");
        else if (c < 32 || c == 127) md_buf_printf(&b, "\\x%02x", c);
        else md_buf_putc(&b, (char)c);
    }
    md_buf_putc(&b, '\'');
    char *r = md_buf_take(&b, d->A);
    md_buf_free(&b);
    return r;
}

static bool word_char(unsigned char c) {
    return c >= 0x80 || c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

/* VAR_WORD.fullmatch(w): `"$name"`; the name, or NULL. */
static const char *var_word_name(Dyn *d, const char *w) {
    size_t n = strlen(w);
    if (n < 4 || w[0] != '"' || w[1] != '$' || w[n - 1] != '"') return NULL;
    for (size_t i = 2; i < n - 1; ++i)
        if (!word_char((unsigned char)w[i])) return NULL;
    return md_strndup(d->A, w + 2, n - 3);
}

/* LAZY: `${MDC_OBJ[...]}` or `${MDC_OBJ[...]:1}` at s; the match's length (0: none), its key and whether :1. */
static size_t lazy_at(const char *s, const char **key, size_t *key_len, bool *one) {
    static const char head[] = "${MDC_OBJ[";
    if (strncmp(s, head, sizeof head - 1)) return 0;
    const char *k = s + sizeof head - 1;
    const char *close = strchr(k, ']');
    if (!close || close == k) return 0;
    *key = k;
    *key_len = (size_t)(close - k);
    if (close[1] == ':' && close[2] == '1' && close[3] == '}') {
        *one = true;
        return (size_t)(close + 4 - s);
    }
    if (close[1] == '}') {
        *one = false;
        return (size_t)(close + 2 - s);
    }
    return 0;
}

static bool lazy_search(const char *s) {
    const char *k;
    size_t kl;
    bool one;
    for (; *s; ++s)
        if (lazy_at(s, &k, &kl, &one)) return true;
    return false;
}

/* ------------------------------------------------------------------------------------------------ names */

static const char *ident(Dyn *d, const char *name) {
    if (in_list(RESERVED, name) || starts(name, "mdc_") || starts(name, "MDC_") || starts(name, "_mdc"))
        return DF(d, "%s_fn", name);
    return name;
}

static const char *var(Dyn *d, const char *name) {
    const char *r = md_map_get(&BS(d)->frame->renames, name);
    if (r) return r;
    if (IS(name, "_")) return "_v";
    if (in_list(SPECIAL, name) || starts(name, "MDC_") || starts(name, "_mdc") || md_map_has(&BS(d)->const_names, name))
        return DF(d, "%s_", name);
    return name;
}

static const char *const_ref(Dyn *d, const char *name) {
    return in_list(SPECIAL, name) || starts(name, "MDC_") ? DF(d, "%s_", name) : name;
}

static const char *mname(Dyn *d, const char *name) {
    (void)d;
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    return name;
}

static const char *fname(Dyn *d, const char *name) { return ident(d, name); }

static const char *fresh(Dyn *d, const char *base) {
    Frame *f = BS(d)->frame;
    f->n += 1;
    const char *name = DF(d, "%s%d", base ? base : "t", f->n);
    md_map_set(&f->locals, name, NULL);
    return name;
}

static const char *local(Dyn *d, const char *name) {
    md_map_set(&BS(d)->frame->locals, name, NULL);
    return name;
}

static const char *var_field(Dyn *d, const char *name) {
    return in_list(SPECIAL, name) || IS(name, "self") || starts(name, "MDC_") ? DF(d, "%s_", name) : name;
}

/* ------------------------------------------------------------------------------------------------ words */

/* A double-quoted word for a value written as its tag and the text of its payload. */
static const char *word(Dyn *d, const char *tag, const char *payload) {
    const char *w = DF(d, "\"%s%s\"", tag, payload);
    md_map_set(&BS(d)->payloads, w, (void *)payload);
    return w;
}

static const char *lit(Dyn *d, const char *tagged) {
    const char *w = quote(d, tagged);
    md_map_set(&BS(d)->payloads, w, (void *)dq(d, tagged + 1));
    return w;
}

static const char *var_word(Dyn *d, const char *name) { return DF(d, "\"$%s\"", name); }

/* A variable holding the value of the word w. */
static const char *var_of(Dyn *d, const char *w) {
    const char *m = var_word_name(d, w);
    if (m) return m;
    const char *t = fresh(d, NULL);
    DW(d, DF(d, "%s=%s", t, w));
    return t;
}

/* The value of the word w without its tag, as text inside double quotes. */
static const char *payload(Dyn *d, const char *w) {
    if (md_map_has(&BS(d)->payloads, w)) return md_map_get(&BS(d)->payloads, w);
    const char *m = var_word_name(d, w);
    if (m) return DF(d, "${%s:1}", m);
    size_t n = strlen(w);
    size_t quotes = 0;
    for (const char *p = w; *p; ++p) quotes += *p == '"';
    if (starts(w, "\"${") && n >= 5 && w[n - 2] == '}' && w[n - 1] == '"' && quotes == 2)
        return DF(d, "%.*s:1}", (int)(n - 3), w + 1);
    return DF(d, "${%s:1}", var_of(d, w));
}

/* Read the object fields in `code` now, into temporaries (a call that follows may change them). */
static const char *settle(Dyn *d, const char *code) {
    MdBuf b = {0};
    for (const char *s = code; *s;) {
        const char *key;
        size_t kl;
        bool one;
        size_t n = lazy_at(s, &key, &kl, &one);
        if (n) {
            const char *t = fresh(d, NULL);
            DW(d, DF(d, "%s=\"${MDC_OBJ[%.*s]}\"", t, (int)kl, key));
            md_buf_printf(&b, "${%s%s}", t, one ? ":1" : "");
            s += n;
        } else {
            md_buf_putc(&b, *s++);
        }
    }
    char *r = md_buf_take(&b, d->A);
    md_buf_free(&b);
    return r ? r : "";
}

/* ------------------------------------------------------------------------------------------------ capturing */

typedef struct {
    IrStrs lines;
    int level;
} Saved;

static Saved cap_begin(Dyn *d) {
    Saved s = {d->w->lines, d->w->level};
    d->w->lines = (IrStrs){0};
    d->w->level = 0;
    return s;
}

static IrStrs cap_end(Dyn *d, Saved s) {
    IrStrs got = d->w->lines;
    d->w->lines = s.lines;
    d->w->level = s.level;
    return got;
}

static void emit(Dyn *d, const IrStrs *lines) {
    for (size_t i = 0; i < lines->count; ++i) {
        const char *ln = lines->items[i];
        if (!*ln) {
            md_vec_push(&d->w->lines, "");
            continue;
        }
        MdBuf b = {0};
        for (int k = 0; k < d->w->level; ++k) md_buf_put(&b, d->w->unit);
        md_buf_put(&b, ln);
        md_vec_push(&d->w->lines, md_buf_take(&b, d->A));
        md_buf_free(&b);
    }
}

/* The thunks seq() evaluates. */
typedef enum { TH_E, TH_PL, TH_NUM, TH_TEXT, TH_FMT, TH_E_OR_N } ThKind;
typedef struct {
    ThKind k;
    const IrNode *x;
    int prec;
    const char *spec;
} Th;

static const char *E(Dyn *d, const IrNode *x, const char *dest);
static const char *pl(Dyn *d, const IrNode *x);
static const char *num(Dyn *d, const IrNode *x, int prec);
static const char *text(Dyn *d, const IrNode *x);
static const char *fmt_part(Dyn *d, const IrNode *ex, const char *spec);
static const char *cond(Dyn *d, const IrNode *x);
static void block(Dyn *d, const IrList *stmts);

static const char *th_run(Dyn *d, const Th *t) {
    switch (t->k) {
    case TH_E: return E(d, t->x, NULL);
    case TH_PL: return pl(d, t->x);
    case TH_NUM: return num(d, t->x, t->prec);
    case TH_TEXT: return text(d, t->x);
    case TH_FMT: return t->x ? fmt_part(d, t->x, t->spec) : dq(d, t->spec);
    case TH_E_OR_N: return t->x ? E(d, t->x, NULL) : "n";
    }
    return "";
}

/* Evaluate in order, keeping Python's order: a field read before a call is taken before the call. */
static IrStrs seq(Dyn *d, const Th *ths, size_t n) {
    IrStrs codes = {0};
    for (size_t i = 0; i < n; ++i) {
        Saved s = cap_begin(d);
        const char *code = th_run(d, &ths[i]);
        IrStrs lines = cap_end(d, s);
        if (lines.count) {
            bool lazy = false;
            for (size_t j = 0; j < codes.count && !lazy; ++j) lazy = lazy_search(codes.items[j]);
            if (lazy)
                for (size_t j = 0; j < codes.count; ++j) codes.items[j] = settle(d, codes.items[j]);
        }
        emit(d, &lines);
        md_vec_free(&lines);
        md_vec_push(&codes, code);
    }
    return codes;
}

static IrStrs words(Dyn *d, const IrList *xs) {
    Th *ths = md_alloc(d->A, sizeof(Th) * (xs->count + 1));
    for (size_t i = 0; i < xs->count; ++i) ths[i] = (Th){TH_E, xs->items[i], 0, NULL};
    return seq(d, ths, xs->count);
}

static IrStrs words2(Dyn *d, const IrNode *a, const IrNode *b) {
    Th ths[2] = {{TH_E, a, 0, NULL}, {TH_E, b, 0, NULL}};
    return seq(d, ths, 2);
}

static IrStrs words_with(Dyn *d, const IrNode *first, const IrList *rest) {
    IrList all = {0};
    md_vec_push(&all, (IrNode *)first);
    for (size_t i = 0; i < rest->count; ++i) md_vec_push(&all, rest->items[i]);
    IrStrs out = words(d, &all);
    md_vec_free(&all);
    return out;
}

/* ------------------------------------------------------------------------------------------------ errors */

static const char *exit_stmt(Dyn *d) {
    Frame *f = BS(d)->frame;
    if (f->trys.count) return DF(d, "break %d", f->loops - md_vec_last(&f->trys) + 1);
    return "return 1";
}

/* Write a command whose result is in REPLY; the word for that result (dest: where to keep it, "": drop it). */
static const char *run(Dyn *d, const char *cmd, bool fails, const char *dest) {
    DW(d, fails ? DF(d, "%s || %s", cmd, exit_stmt(d)) : cmd);
    if (dest && !*dest) return "";
    if (dest && IS(dest, "REPLY")) return "\"$REPLY\"";
    const char *t = dest ? dest : fresh(d, NULL);
    DW(d, DF(d, "%s=$REPLY", t));
    return var_word(d, t);
}

static const char *cmd_of(Dyn *d, const char *head, const IrStrs *args) {
    MdBuf b = {0};
    md_buf_put(&b, head);
    for (size_t i = 0; i < args->count; ++i) {
        md_buf_putc(&b, ' ');
        md_buf_put(&b, args->items[i]);
    }
    char *r = md_buf_take(&b, d->A);
    md_buf_free(&b);
    return r;
}

static const char *rt_name(const char *fn) {
    if (IS(fn, "dict_clear") || IS(fn, "set_clear")) return "clear";
    return fn;
}

static const char *rtv(Dyn *d, const char *fn, const IrStrs *args, const char *dest) {
    return run(d, cmd_of(d, DF(d, "mdc_%s", rt_name(fn)), args), false, dest);
}

static const char *rt1(Dyn *d, const char *fn, const char *a, const char *dest) {
    IrStrs args = {0};
    if (a) md_vec_push(&args, a);
    const char *r = rtv(d, fn, &args, dest);
    md_vec_free(&args);
    return r;
}

static const char *rt2(Dyn *d, const char *fn, const char *a, const char *b, const char *dest) {
    IrStrs args = {0};
    md_vec_push(&args, a);
    md_vec_push(&args, b);
    const char *r = rtv(d, fn, &args, dest);
    md_vec_free(&args);
    return r;
}

/* ------------------------------------------------------------------------------------------------ classes */

static bool ctor_can_fail(Dyn *d, const IrClass *c) {
    while (c) {
        KitRules rules = {0};
        kit_rule_checks(d->A, c, &rules);
        bool any = rules.count != 0;
        md_vec_free(&rules);
        if (c->ctor_fails || any || c->post_init) return true;
        c = c->base ? md_map_get(&d->m->classes, c->base->name) : NULL;
    }
    return false;
}

/* The bash functions class c defines itself (`C.<name>`). */
static void provided(Dyn *d, const IrClass *c, MdMap *out) {
    md_map_each(&c->methods, me) md_map_set(out, mname(d, me->key), NULL);
    if (!dyn_has_str(d, c->name)) md_map_set(out, "mdc_str", NULL);
    if (ir_is_record(c) && !md_map_has(&c->methods, "__eq__")) md_map_set(out, "mdc_eq", NULL);
}

static void doc(Dyn *d, const char *text_) { dyn_doc(d, text_, "#"); }

typedef bool (*BodyFn)(Dyn *d, void *arg);

/* A bash function: `name() { local <params>; local <the rest>; <body>; return 0; }`. */
static void func_body(Dyn *d, const char *name, const IrStrs *params, const IrFunc *decl, BodyFn body_fn, void *arg,
                      int line, const IrStrs *pre) {
    Bs *bs = BS(d);
    Frame *saved = bs->frame;
    bs->frame = frame_new(d);
    if (decl)
        for (size_t i = 0; i < decl->params.count; ++i)
            md_map_set(&bs->frame->renames, decl->params.items[i]->name, (void *)var(d, decl->params.items[i]->name));
    Saved s = cap_begin(d);
    bool ends = body_fn(d, arg);
    IrStrs lines = cap_end(d, s);
    const char *where = line ? DF(d, "  # %s:%d", d->spec, line) : "";
    DW(d, DF(d, "%s() {%s", name, where));
    kw_in(d->w);
    if (pre)
        for (size_t i = 0; i < pre->count; ++i) DW(d, pre->items[i]);
    if (params->count) {
        IrStrs parts = {0};
        for (size_t i = 0; i < params->count; ++i) md_vec_push(&parts, DF(d, "%s=$%zu", params->items[i], i + 1));
        DW(d, DF(d, "local %s", kit_join(d->A, &parts, " ")));
        md_vec_free(&parts);
    }
    IrStrs rest = {0};
    md_map_each(&bs->frame->locals, le) {
        bool param = false;
        for (size_t i = 0; i < params->count && !param; ++i) param = IS(params->items[i], le->key);
        if (!param) md_vec_push(&rest, le->key);
    }
    for (size_t i = 0; i < rest.count; i += 12) {
        IrStrs chunk = {0};
        for (size_t j = i; j < rest.count && j < i + 12; ++j) md_vec_push(&chunk, rest.items[j]);
        DW(d, DF(d, "local %s", kit_join(d->A, &chunk, " ")));
        md_vec_free(&chunk);
    }
    md_vec_free(&rest);
    emit(d, &lines);
    md_vec_free(&lines);
    if (!ends) DW(d, "return 0");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    frame_free(bs->frame);
    bs->frame = saved;
}

static bool ends_(const IrList *stmts) {
    return stmts->count && (md_vec_last(stmts)->k == IR_RETURN || md_vec_last(stmts)->k == IR_RAISE);
}

static bool func_block(Dyn *d, void *arg) {
    const IrFunc *f = arg;
    block(d, &f->body);
    return ends_(&f->body);
}

static void func(Dyn *d, const char *name, const IrFunc *f, const IrClass *owner) {
    doc(d, f->doc);
    IrStrs params = {0};
    if (owner && !f->static_) md_vec_push(&params, "self");
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&params, var(d, f->params.items[i]->name));
    if (f->abstract) {
        DW(d, DF(d, "%s() { mdc_panic \"%s.%s is abstract\"; }", name, owner ? owner->name : "", f->name));
        kw_empty(d->w);
    } else {
        func_body(d, name, &params, f, func_block, (void *)f, f->line, NULL);
    }
    md_vec_free(&params);
}

static void rule(Dyn *d, const IrField *f, const char *kind, const char *msg) {
    const char *v = DF(d, "\"${MDC_OBJ[MDC_${self}_%s]}\"", f->name);
    const char *p = DF(d, "${MDC_OBJ[MDC_${self}_%s]:1}", f->name);
    const char *c;
    if (IS(kind, "required")) {
        c = DF(d, "[[ %s == s ]]", v);
    } else if (IS(kind, "lo") || IS(kind, "hi")) {
        bool lo = IS(kind, "lo");
        double bound = lo ? f->lo : f->hi;
        bool strict = lo ? f->lo_strict : f->hi_strict;
        const char *op = lo ? (strict ? "<=" : "<") : (strict ? ">=" : ">");
        if (ir_teq(f->type, T_INT) && bound == (double)(long long)bound)
            c = DF(d, "(( %s %s %lld ))", p, op, (long long)bound);
        else
            c = DF(d, "mdc_fcmp '%s' %s %s", op, v, lit(d, DF(d, "f%s", kit_repr_float(d->A, bound))));
    } else {
        IrStrs parts = {0};
        for (size_t i = 0; i < f->one_of.count; ++i)
            md_vec_push(&parts, DF(d, "[[ %s != %s ]]", v, lit(d, DF(d, "s%s", f->one_of.items[i]))));
        c = kit_join(d->A, &parts, " && ");
        md_vec_free(&parts);
    }
    DW(d, DF(d, "if %s; then MDC_ERR=%s; return 1; fi", c, lit(d, DF(d, "s%s", msg))));
}

static bool init_body(Dyn *d, void *arg) {
    const IrClass *c = arg;
    if (c->base) {
        IrFields order = {0};
        dyn_ctor_order(d, c->base->name, &order);
        MdBuf b = {0};
        md_buf_printf(&b, "%s.init \"$self\"", c->base->name);
        for (size_t i = 0; i < order.count; ++i) md_buf_printf(&b, " \"$%s\"", var_field(d, order.items[i]->name));
        if (ctor_can_fail(d, md_map_get(&d->m->classes, c->base->name))) md_buf_put(&b, " || return 1");
        DW(d, md_buf_take(&b, d->A));
        md_buf_free(&b);
        md_vec_free(&order);
    }
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "MDC_OBJ[MDC_${self}_%s]=$%s", c->fields.items[i]->name, var_field(d, c->fields.items[i]->name)));
    KitRules rules = {0};
    kit_rule_checks(d->A, c, &rules);
    for (size_t i = 0; i < rules.count; ++i) rule(d, rules.items[i].field, rules.items[i].kind, rules.items[i].message);
    md_vec_free(&rules);
    if (c->post_init) block(d, &c->post_init->body);
    return false;
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

static void cls(Dyn *d, const IrClass *c) {
    MdArena *A = d->A;
    if (ir_is_interface(c)) {
        IrStrs names = {0};
        md_map_each(&c->methods, me) md_vec_push(&names, me->key);
        DW(d, DF(d, "# interface %s: %s (duck typed)", c->name, names.count ? kit_join(A, &names, ", ") : "no methods"));
        md_vec_free(&names);
        kw_empty(d->w);
        return;
    }
    doc(d, c->doc);
    bool record = ir_is_record(c);
    DW(d, DF(d, "# %s %s%s", record ? "record" : "class", c->name, c->base ? DF(d, " extends %s", c->base->name) : ""));
    if (record) DW(d, DF(d, "mdc_record %s", c->name));
    IrFields order_f = {0};
    dyn_ctor_order(d, c->name, &order_f);
    IrStrs params = {0};
    md_vec_push(&params, "self");
    for (size_t i = 0; i < order_f.count; ++i) md_vec_push(&params, var_field(d, order_f.items[i]->name));
    md_vec_free(&order_f);
    DW(d, DF(d, "%s.new() {", c->name));
    kw_in(d->w);
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    MdBuf made = {0};
    md_buf_printf(&made, "mdc_new %s", c->name);
    for (size_t i = 0; i < fields.count; ++i) md_buf_printf(&made, " %s", fields.items[i]->name);
    DW(d, md_buf_take(&made, A));
    md_buf_free(&made);
    DW(d, "local self=$REPLY");
    DW(d, DF(d, "%s.init \"$self\" \"$@\"%s", c->name, ctor_can_fail(d, c) ? " || return 1" : ""));
    DW(d, "REPLY=$self");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    func_body(d, DF(d, "%s.init", c->name), &params, NULL, init_body, (void *)c, c->line, NULL);
    md_vec_free(&params);
    md_map_each(&c->methods, me) func(d, DF(d, "%s.%s", c->name, mname(d, me->key)), me->value, c);
    if (!dyn_has_str(d, c->name)) {
        DW(d, DF(d, "%s.mdc_str() {", c->name));
        kw_in(d->w);
        DW(d, "local self=$1");
        MdBuf t = {0};
        md_buf_put(&t, dq(d, DF(d, "%s(", c->name)));
        for (size_t i = 0; i < fields.count; ++i) {
            DW(d, DF(d, "_mdc_repr \"${MDC_OBJ[MDC_${self}_%s]}\"", fields.items[i]->name));
            DW(d, DF(d, "local f%zu=$REPLY", i));
            md_buf_put(&t, dq(d, DF(d, "%s%s=", i == 0 ? "" : ", ", fields.items[i]->name)));
            md_buf_printf(&t, "$f%zu", i);
        }
        DW(d, DF(d, "REPLY=\"s%s)\"", md_buf_take(&t, A)));
        md_buf_free(&t);
        kw_out(d->w);
        DW(d, "}");
        kw_empty(d->w);
    }
    if (record && !md_map_has(&c->methods, "__eq__")) {
        DW(d, DF(d, "%s.mdc_eq() {", c->name));
        kw_in(d->w);
        IrStrs checks = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&checks, DF(d, "mdc_eq \"${MDC_OBJ[MDC_${1}_%s]}\" \"${MDC_OBJ[MDC_${2}_%s]}\"", fields.items[i]->name,
                                    fields.items[i]->name));
        DW(d, checks.count ? kit_join(A, &checks, " && ") : "return 0");
        md_vec_free(&checks);
        kw_out(d->w);
        DW(d, "}");
        kw_empty(d->w);
    }
    md_vec_free(&fields);
    /* methods this class inherits: a function that hands the call to the class that has it */
    MdMap seen = {0};
    provided(d, c, &seen);
    const IrClass *a = c->base ? md_map_get(&d->m->classes, c->base->name) : NULL;
    IrStrs fwd = {0};
    while (a) {
        MdMap mine = {0};
        provided(d, a, &mine);
        IrStrs names = {0};
        md_map_each(&mine, pe) if (!md_map_has(&seen, pe->key)) md_vec_push(&names, pe->key);
        if (names.count) qsort(names.items, names.count, sizeof *names.items, cmp_str);
        for (size_t i = 0; i < names.count; ++i) {
            md_vec_push(&fwd, DF(d, "%s.%s() { %s.%s \"$@\"; }", c->name, names.items[i], a->name, names.items[i]));
            md_map_set(&seen, names.items[i], NULL);
        }
        md_vec_free(&names);
        md_map_free(&mine);
        a = a->base ? md_map_get(&d->m->classes, a->base->name) : NULL;
    }
    for (size_t i = 0; i < fwd.count; ++i) DW(d, fwd.items[i]);
    if (fwd.count) kw_empty(d->w);
    md_vec_free(&fwd);
    md_map_free(&seen);
}

/* ------------------------------------------------------------------------------------------------ statements */

static void stmt(Dyn *d, const IrNode *s);

static void block(Dyn *d, const IrList *stmts) {
    IrList flat = {0}, unpacked = {0};
    kit_lower_unpack(stmts, &unpacked);
    for (size_t i = 0; i < unpacked.count; ++i) {
        if (unpacked.items[i]->k == IR_MATCH) kit_lower_match(d->A, unpacked.items[i], &flat);
        else md_vec_push(&flat, unpacked.items[i]);
    }
    if (!flat.count) DW(d, ":");
    for (size_t i = 0; i < flat.count; ++i) stmt(d, flat.items[i]);
    md_vec_free(&flat);
    md_vec_free(&unpacked);
}

static void assign_name(Dyn *d, const char *name, const IrNode *value) {
    const char *v = E(d, value, name);
    if (!IS(v, var_word(d, name))) DW(d, DF(d, "%s=%s", name, v));
}

static bool is_result(const IrNode *x) {
    switch (x->k) {
    case IR_CALL: case IR_METHODCALL: case IR_NEW: case IR_STATICCALL: case IR_SUPERCALL: case IR_BUILTINMETHOD:
    case IR_INDEX: case IR_SLICE: case IR_LISTLIT: case IR_SETLIT: case IR_DICTLIT: case IR_COPYOF: case IR_CALLVALUE:
        return true;
    default:
        return false;
    }
}

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_NAME) {
        const char *name = IS(target->kind, "const") ? const_ref(d, target->id) : var(d, target->id);
        assign_name(d, name, value);
    } else if (target->k == IR_FIELDGET) {
        if (target->obj->k == IR_NAME && is_result(value)) {   /* the call's REPLY goes straight in */
            const char *slot = DF(d, "MDC_OBJ[MDC_${%s}_%s]", var_of(d, E(d, target->obj, NULL)), target->name);
            const char *v = E(d, value, slot);
            if (!IS(v, var_word(d, slot))) DW(d, DF(d, "%s=%s", slot, v));
            return;
        }
        const char *v = E(d, value, NULL);
        const char *o = var_of(d, E(d, target->obj, NULL));
        DW(d, DF(d, "MDC_OBJ[MDC_${%s}_%s]=%s", o, target->name, v));
    } else if (target->k == IR_INDEX) {
        const char *v = E(d, value, NULL);
        IrStrs oi = words2(d, target->obj, target->index);
        DW(d, DF(d, "mdc_%s %s %s %s", IS(target->recv, "dict") ? "set_key" : "set_at", oi.items[0], oi.items[1], v));
        md_vec_free(&oi);
    } else {
        dyn_unimplemented(d, "assignment target");
    }
}

static const char *group(Dyn *d, const char *c) {
    return strstr(c, " && ") || strstr(c, " || ") ? DF(d, "{ %s; }", c) : c;
}

/* The opposite of a condition. Bash 3.2 reads `! ! x` as a syntax error. */
static const char *opposite(Dyn *d, const char *c) {
    c = group(d, c);
    return c[0] == '!' && c[1] == ' ' ? c + 2 : DF(d, "! %s", c);
}

static void if_chain(Dyn *d, const IrNode *s) {
    KWriter *w = d->w;
    const char *c = cond(d, s->cond);
    DW(d, DF(d, "if %s; then", c));
    kw_in(w);
    block(d, &s->then);
    kw_out(w);
    const IrList *rest = &s->orelse;
    int closes = 1;
    while (rest->count == 1 && rest->items[0]->k == IR_IF) {
        Saved sv = cap_begin(d);
        const char *c2 = cond(d, rest->items[0]->cond);
        IrStrs lines = cap_end(d, sv);
        if (lines.count) {
            DW(d, "else");
            closes += 1;
            w->level += 1;
            emit(d, &lines);
            DW(d, DF(d, "if %s; then", c2));
        } else {
            DW(d, DF(d, "elif %s; then", c2));
        }
        md_vec_free(&lines);
        kw_in(w);
        block(d, &rest->items[0]->then);
        kw_out(w);
        rest = &rest->items[0]->orelse;
    }
    if (rest->count) {
        DW(d, "else");
        kw_in(w);
        block(d, rest);
        kw_out(w);
    }
    for (int i = 0; i < closes; ++i) {
        if (i) w->level -= 1;
        DW(d, "fi");
    }
}

static void loop_body(Dyn *d, const IrList *body) {
    BS(d)->frame->loops += 1;
    kw_in(d->w);
    block(d, body);
    kw_out(d->w);
    BS(d)->frame->loops -= 1;
}

static void while_(Dyn *d, const IrNode *s) {
    BS(d)->frame->loops += 1;
    Saved sv = cap_begin(d);
    const char *c = cond(d, s->cond);
    IrStrs lines = cap_end(d, sv);
    BS(d)->frame->loops -= 1;
    if (!lines.count) {
        DW(d, DF(d, "while %s; do", c));
    } else {
        DW(d, "while :; do");
        kw_in(d->w);
        emit(d, &lines);
        DW(d, DF(d, "%s || break", group(d, c)));
        kw_out(d->w);
    }
    md_vec_free(&lines);
    loop_body(d, &s->body);
    DW(d, "done");
}

static void for_range(Dyn *d, const IrNode *s) {
    const char *v = local(d, var(d, s->var));
    if (s->has_step_const && s->step_const) {
        int64_t k = s->step_const;
        const char *n = fresh(d, DF(d, "%s_", v));
        const char *start = num(d, s->start, 0);
        const char *end;
        if (s->stop->k == IR_CONST) {
            end = DF(d, "%lld", (long long)s->stop->i);
        } else {
            const char *e = fresh(d, "stop");
            DW(d, DF(d, "%s=$(( %s ))", e, num(d, s->stop, 0)));
            end = DF(d, "$%s", e);
        }
        const char *step = k == 1 ? DF(d, "%s++", n) : k == -1 ? DF(d, "%s--", n) : DF(d, "%s += %lld", n, (long long)k);
        /* a step that could pass the end of the shell's integers, where it would wrap around, ends at the stop */
        if (kit_range_wraps(s))
            step = DF(d, "%s = %s %s %lld ? %s : %s + %lld", n, n, k > 0 ? ">" : "<",
                      k > 0 ? (long long)(INT64_MAX - k) : (long long)(INT64_MIN - k), end, n, (long long)k);
        DW(d, DF(d, "for ((%s = %s; %s %s %s; %s)); do", n, start, n, k > 0 ? "<" : ">", end, step));
        kw_in(d->w);
        DW(d, DF(d, "%s=i$%s", v, n));
        kw_out(d->w);
    } else {
        Th ths[3] = {{TH_E, s->start, 0, NULL}, {TH_E, s->stop, 0, NULL}, {TH_E, s->step, 0, NULL}};
        IrStrs abc = seq(d, ths, 3);
        const char *r = rtv(d, "range", &abc, NULL);
        md_vec_free(&abc);
        const char *items = fresh(d, "items");
        DW(d, DF(d, "mdc_items_into %s %s", r, items));
        DW(d, DF(d, "for %s in \"${%s[@]}\"; do", v, items));
    }
    loop_body(d, &s->body);
    DW(d, "done");
}

static void for_each(Dyn *d, const IrNode *s) {
    IrStrs vs = {0};
    for (size_t i = 0; i < s->vars.count; ++i) md_vec_push(&vs, local(d, var(d, s->vars.items[i])));
    const char *it = E(d, s->iter, NULL);
    if (IS(s->kind, "items")) {
        const char *ks = fresh(d, "keys");
        const char *vals = fresh(d, "values");
        const char *i = fresh(d, "i");
        DW(d, DF(d, "mdc_keys_into %s %s", it, ks));
        DW(d, DF(d, "mdc_values_into %s %s", it, vals));
        DW(d, DF(d, "for %s in \"${!%s[@]}\"; do", i, ks));
        kw_in(d->w);
        DW(d, DF(d, "%s=${%s[%s]}", vs.items[0], ks, i));
        DW(d, DF(d, "%s=${%s[%s]}", vs.items[1], vals, i));
        kw_out(d->w);
    } else {
        const char *items = fresh(d, IS(s->kind, "str") ? "chars" : "items");
        const IrType *ty = s->iter->ty;
        if (IS(s->kind, "str")) DW(d, DF(d, "mdc_chars_into %s %s", it, items));
        else if (IS(s->kind, "values")) DW(d, DF(d, "mdc_values_into %s %s", it, items));
        else if (IS(s->kind, "keys") || ty->kind == TY_SET || ty->kind == TY_DICT) DW(d, DF(d, "mdc_keys_into %s %s", it, items));
        else DW(d, DF(d, "mdc_items_into %s %s", it, items));
        DW(d, DF(d, "for %s in \"${%s[@]}\"; do", vs.items[0], items));
    }
    md_vec_free(&vs);
    loop_body(d, &s->body);
    DW(d, "done");
}

static void try_(Dyn *d, const IrNode *s) {
    Frame *f = BS(d)->frame;
    DW(d, "while :; do  # try");
    f->loops += 1;
    md_vec_push(&f->trys, f->loops);
    kw_in(d->w);
    block(d, &s->body);
    DW(d, "break");
    kw_out(d->w);
    f->trys.count -= 1;
    f->loops -= 1;
    DW(d, "done");
    DW(d, s->var ? DF(d, "if [[ -n $MDC_ERR ]]; then  # except Error as %s", s->var) : "if [[ -n $MDC_ERR ]]; then  # except Error");
    kw_in(d->w);
    if (s->var) DW(d, DF(d, "%s=$MDC_ERR", local(d, var(d, s->var))));
    DW(d, "MDC_ERR=");
    block(d, &s->handler);
    kw_out(d->w);
    DW(d, "fi");
}

static IrNode *binop_node(Dyn *d, const IrNode *s) {
    IrNode *b = ir_node(d->A, IR_BINOP, s->line, s->target->ty);
    b->op = s->op;
    b->left = s->target;
    b->right = s->value;
    return b;
}

static void stmt(Dyn *d, const IrNode *s) {
    switch (s->k) {
    case IR_VARDECL: assign_name(d, local(d, var(d, s->name)), s->value); break;
    case IR_ASSIGN: assign(d, s->target, s->value); break;
    case IR_AUGASSIGN:
        if (s->target->ty->kind == TY_LIST && IS(s->op, "+")) {
            IrStrs ab = words2(d, s->target, s->value);
            DW(d, DF(d, "mdc_extend %s %s", ab.items[0], ab.items[1]));
            md_vec_free(&ab);
        } else {
            assign(d, s->target, binop_node(d, s));
        }
        break;
    case IR_EXPRSTMT: E(d, s->expr, ""); break;
    case IR_IF: if_chain(d, s); break;
    case IR_WHILE: while_(d, s); break;
    case IR_FORRANGE: for_range(d, s); break;
    case IR_FOREACH: for_each(d, s); break;
    case IR_BREAK: DW(d, "break"); break;
    case IR_CONTINUE: DW(d, "continue"); break;
    case IR_RETURN:
        if (s->value) {
            const char *v = E(d, s->value, "REPLY");
            if (!IS(v, "\"$REPLY\"")) DW(d, DF(d, "REPLY=%s", v));
        }
        DW(d, "return 0");
        break;
    case IR_ASSERT: {
        const char *c = cond(d, s->cond);
        const char *msg = s->msg ? DF(d, "\"assertion failed: %s\"", pl(d, s->msg)) : quote(d, "assertion failed");
        DW(d, DF(d, "if %s; then mdc_panic %s; fi", opposite(d, c), msg));
        break;
    }
    case IR_RAISE: {
        const char *v = E(d, s->msg, NULL);
        DW(d, DF(d, "MDC_ERR=%s", v));
        DW(d, exit_stmt(d));
        break;
    }
    case IR_TRY: try_(d, s); break;
    default: dyn_unimplemented(d, "statement");
    }
}

/* ------------------------------------------------------------------------------------------------ conditions */

static const char *cmp_cond(Dyn *d, const IrNode *x);

static bool numeric(const IrType *t) { return ir_teq(t, T_INT) || ir_teq(t, T_BOOL); }

typedef struct {
    IrStrs lines;
    const char *c;
} Captured;

static const char *boolop_value(Dyn *d, const char *first, const Captured *rest, size_t nrest, const char *op) {
    KWriter *w = d->w;
    const char *t = fresh(d, NULL);
    bool and_ = IS(op, "and");
    const char *yes = and_ ? "b1" : "b0", *no = and_ ? "b0" : "b1";
    DW(d, DF(d, "%s=%s", t, no));
    size_t n = nrest + 1;
    int depth = 0;
    for (size_t i = 0; i < n; ++i) {
        const char *c = i == 0 ? first : rest[i - 1].c;
        if (i) emit(d, &rest[i - 1].lines);
        const char *test = and_ ? c : opposite(d, c);
        if (i == n - 1) {
            DW(d, DF(d, "if %s; then %s=%s; fi", test, t, yes));
        } else {
            DW(d, DF(d, "if %s; then", test));
            w->level += 1;
            depth += 1;
        }
    }
    for (int i = 0; i < depth; ++i) {
        w->level -= 1;
        DW(d, "fi");
    }
    return var_word(d, t);
}

static Captured *capture_conds(Dyn *d, const IrList *values, bool *simple) {
    Captured *out = md_alloc(d->A, sizeof(Captured) * (values->count + 1));
    *simple = true;
    for (size_t i = 1; i < values->count; ++i) {
        Saved sv = cap_begin(d);
        out[i - 1].c = cond(d, values->items[i]);
        out[i - 1].lines = cap_end(d, sv);
        *simple = *simple && !out[i - 1].lines.count;
    }
    return out;
}

/* A bash test for the bool expression x (the lines it needs are written first). */
static const char *cond(Dyn *d, const IrNode *x) {
    if (x->k == IR_CONST && x->cv == CV_BOOL) return x->b ? "true" : "false";
    if (x->k == IR_COMPARE) return cmp_cond(d, x);
    if (x->k == IR_NOT) return opposite(d, cond(d, x->operand));
    if (x->k == IR_BOOLOP) {
        const char *first = cond(d, x->values.items[0]);
        bool simple;
        Captured *rest = capture_conds(d, &x->values, &simple);
        size_t nrest = x->values.count - 1;
        const char *out;
        if (simple) {
            IrStrs parts = {0};
            md_vec_push(&parts, group(d, first));
            for (size_t i = 0; i < nrest; ++i) md_vec_push(&parts, group(d, rest[i].c));
            out = kit_join(d->A, &parts, IS(x->op, "and") ? " && " : " || ");
            md_vec_free(&parts);
        } else {
            out = DF(d, "[[ %s == b1 ]]", boolop_value(d, first, rest, nrest, x->op));
        }
        for (size_t i = 0; i < nrest; ++i) md_vec_free(&rest[i].lines);
        return out;
    }
    if (x->k == IR_ISNONE) return DF(d, "[[ %s %s n ]]", E(d, x->operand, NULL), x->negate ? "!=" : "==");
    if (x->k == IR_UNWRAP || x->k == IR_UPCAST) return cond(d, x->operand);
    return DF(d, "[[ %s == b1 ]]", E(d, x, NULL));
}

static const char *cmp_cond(Dyn *d, const IrNode *x) {
    const char *op = x->op;
    const IrType *lt = x->left->ty, *rt_ = x->right->ty;
    if (IS(op, "in") || IS(op, "not in")) {
        const char *neg = IS(op, "not in") ? "! " : "";
        IrStrs ab = words2(d, x->left, x->right);
        const char *fn = rt_->kind == TY_DICT ? "has_key" : rt_->kind == TY_SET ? "set_has"
                       : ir_teq(rt_, T_STR) ? "str_contains" : "contains";
        const char *s = DF(d, "%smdc_%s %s %s", neg, fn, ab.items[1], ab.items[0]);
        md_vec_free(&ab);
        return s;
    }
    if ((IS(op, "==") || IS(op, "!=")) && (d->ops.deep(d, lt) || d->ops.deep(d, rt_))) {
        IrStrs ab = words2(d, x->left, x->right);
        const char *s = DF(d, "%smdc_eq %s %s", IS(op, "!=") ? "! " : "", ab.items[0], ab.items[1]);
        md_vec_free(&ab);
        return s;
    }
    if (ir_teq(lt, T_FLOAT) || ir_teq(rt_, T_FLOAT)) {
        IrStrs ab = words2(d, x->left, x->right);
        const char *s = DF(d, "mdc_fcmp '%s' %s %s", op, ab.items[0], ab.items[1]);
        md_vec_free(&ab);
        return s;
    }
    if (numeric(lt) && numeric(rt_)) {
        Th ths[2] = {{TH_NUM, x->left, 0, NULL}, {TH_NUM, x->right, 0, NULL}};
        IrStrs ab = seq(d, ths, 2);
        const char *s = DF(d, "(( %s %s %s ))", ab.items[0], op, ab.items[1]);
        md_vec_free(&ab);
        return s;
    }
    IrStrs ab = words2(d, x->left, x->right);
    const char *a = ab.items[0], *b = ab.items[1];
    md_vec_free(&ab);
    if (IS(op, "==") || IS(op, "!=")) return DF(d, "[[ %s %s %s ]]", a, op, b);
    if (ir_teq(lt, T_STR)) {
        if (IS(op, "<")) return DF(d, "[[ %s < %s ]]", a, b);
        if (IS(op, ">")) return DF(d, "[[ %s > %s ]]", a, b);
        if (IS(op, "<=")) return DF(d, "! [[ %s > %s ]]", a, b);
        return DF(d, "! [[ %s < %s ]]", a, b);
    }
    const char *t = rt2(d, "cmp", a, b, NULL);   /* REPLY: -1, 0 or 1 */
    return DF(d, "(( %s %s 0 ))", var_of(d, t), op);
}

/* A word for the bool expression x. */
static const char *bval(Dyn *d, const IrNode *x) {
    if (x->k == IR_COMPARE && !IS(x->op, "in") && !IS(x->op, "not in") && numeric(x->left->ty) && numeric(x->right->ty) &&
        !(d->ops.deep(d, x->left->ty) || d->ops.deep(d, x->right->ty))) {
        Th ths[2] = {{TH_NUM, x->left, 0, NULL}, {TH_NUM, x->right, 0, NULL}};
        IrStrs ab = seq(d, ths, 2);
        const char *s = word(d, "b", DF(d, "$(( %s %s %s ))", ab.items[0], x->op, ab.items[1]));
        md_vec_free(&ab);
        return s;
    }
    if (x->k == IR_BOOLOP) {
        const char *first = cond(d, x->values.items[0]);
        bool simple;
        Captured *rest = capture_conds(d, &x->values, &simple);
        const char *s = boolop_value(d, first, rest, x->values.count - 1, x->op);
        for (size_t i = 0; i + 1 < x->values.count; ++i) md_vec_free(&rest[i].lines);
        return s;
    }
    const char *c = cond(d, x);
    const char *t = fresh(d, NULL);
    DW(d, DF(d, "%s && %s=b1 || %s=b0", group(d, c), t, t));
    return var_word(d, t);
}

/* ------------------------------------------------------------------------------------------------ int arithmetic */

static bool const_int(const IrNode *x) { return x->k == IR_CONST && x->cv == CV_INT; }

static bool inline_int(const IrNode *x) {
    if (IS(x->op, "+") || IS(x->op, "-") || IS(x->op, "*")) return true;
    if (IS(x->op, "//") || IS(x->op, "%"))
        return const_int(x->right) && x->right->i > 0 && (x->left->k == IR_NAME || x->left->k == IR_FIELDGET);
    if (IS(x->op, "**")) return (const_int(x->right) && x->right->i >= 0) || (x->right->k == IR_CONST && x->right->cv == CV_BOOL);
    return false;
}

/* Bash arithmetic for the int (or bool) expression x. */
static const char *num(Dyn *d, const IrNode *x, int prec) {
    if (x->k == IR_CONST && x->cv == CV_BOOL) return x->b ? "1" : "0";
    if (const_int(x)) return x->i >= 0 ? DF(d, "%lld", (long long)x->i) : DF(d, "(%lld)", (long long)x->i);
    if (x->k == IR_UNWRAP || x->k == IR_UPCAST) return num(d, x->operand, prec);
    if (x->k == IR_BINOP && ir_teq(x->ty, T_INT) && inline_int(x)) {
        const char *op = x->op;
        int p = IS(op, "+") || IS(op, "-") ? 6 : IS(op, "**") ? 9 : 7;
        const char *out;
        if (IS(op, "//") || IS(op, "%")) {
            long long b = (long long)x->right->i;
            Th th = {TH_NUM, x->left, 7, NULL};
            IrStrs as = seq(d, &th, 1);
            const char *a = as.items[0];
            md_vec_free(&as);
            /* Rounded down, without a step that passes the end of the whole numbers. */
            out = IS(op, "%") ? DF(d, "%s %% %lld + (%s %% %lld < 0 ? %lld : 0)", a, b, a, b, b)
                              : DF(d, "%s / %lld - (%s %% %lld < 0)", a, b, a, b);
            p = 0;
        } else {
            Th ths[2] = {{TH_NUM, x->left, p, NULL}, {TH_NUM, x->right, p + 1, NULL}};
            IrStrs ab = seq(d, ths, 2);
            out = DF(d, "%s %s %s", ab.items[0], op, ab.items[1]);
            md_vec_free(&ab);
        }
        return p < prec ? DF(d, "(%s)", out) : out;
    }
    if (x->k == IR_NEG && ir_teq(x->ty, T_INT)) {
        const char *inner = num(d, x->operand, 10);
        bool digits = *inner != 0;
        for (const char *p = inner; *p; ++p) digits = digits && *p >= '0' && *p <= '9';
        return inner[0] == '(' || digits ? DF(d, "-%s", inner) : DF(d, "-(%s)", inner);
    }
    return payload(d, E(d, x, NULL));
}

/* ------------------------------------------------------------------------------------------------ text */

/* The text of the str expression x, inside double quotes. */
static const char *pl(Dyn *d, const IrNode *x) {
    if (x->k == IR_CONST && x->cv == CV_STR) return dq(d, x->s);
    if (x->k == IR_BINOP && ir_teq(x->ty, T_STR) && IS(x->op, "+")) {
        Th ths[2] = {{TH_PL, x->left, 0, NULL}, {TH_PL, x->right, 0, NULL}};
        IrStrs ab = seq(d, ths, 2);
        const char *s = DF(d, "%s%s", ab.items[0], ab.items[1]);
        md_vec_free(&ab);
        return s;
    }
    if (x->k == IR_FSTRING) {
        Th *ths = md_alloc(d->A, sizeof(Th) * (x->parts.count + 1));
        for (size_t i = 0; i < x->parts.count; ++i) {
            const IrPart *p = &x->parts.items[i];
            ths[i] = p->text ? (Th){TH_FMT, NULL, 0, p->text} : (Th){TH_FMT, p->expr, 0, p->spec};
        }
        IrStrs parts = seq(d, ths, x->parts.count);
        const char *s = kit_join(d->A, &parts, "");
        md_vec_free(&parts);
        return s;
    }
    if (x->k == IR_BUILTIN && IS(x->name, "str")) return text(d, x->args.items[0]);
    if (x->k == IR_UNWRAP || x->k == IR_UPCAST) return pl(d, x->operand);
    return payload(d, E(d, x, NULL));
}

static const char *fmt_part(Dyn *d, const IrNode *ex, const char *spec) {
    if (spec && *spec) {
        const char *v = E(d, ex, NULL);
        int digits = atoi(spec + 1);
        return payload(d, rt2(d, "fixed", v, lit(d, DF(d, "i%d", digits)), NULL));
    }
    return text(d, ex);
}

static bool is_enum(Dyn *d, const IrType *t) { return t->kind == TY_NAMED && md_map_has(&d->m->enums, t->name); }

/* str(x), inside double quotes. */
static const char *text(Dyn *d, const IrNode *x) {
    const IrType *t = x->ty;
    if (ir_teq(t, T_STR)) return pl(d, x);
    if (ir_teq(t, T_INT) || ir_teq(t, T_FLOAT) || is_enum(d, t)) return payload(d, E(d, x, NULL));
    return payload(d, rt1(d, "str", E(d, x, NULL), NULL));
}

/* ------------------------------------------------------------------------------------------------ expressions */

/* A call whose result is None keeps nothing. */
static const char *dest_for(const IrNode *x, const char *dest) { return ir_teq(x->ty, T_NONE) && !dest ? "" : dest; }

static const char *method_call(Dyn *d, const IrNode *x, const char *dest) {
    IrStrs ws = words_with(d, x->obj, &x->args);
    const char *m = mname(d, x->method);
    const IrClass *c = md_map_get(&d->m->classes, x->cls);
    const char *fn;
    if (c && !ir_is_interface(c) && !c->subclasses.count) {
        IrClass *owner = NULL;
        IrFunc *method = NULL;
        bool found = ir_find_method(d->m, x->cls, x->method, &owner, &method);
        fn = found && !ir_is_interface(owner) ? DF(d, "%s.%s", owner->name, m) : DF(d, "%s.%s", x->cls, m);
    } else {
        const char *o = var_of(d, ws.items[0]);
        ws.items[0] = DF(d, "\"$%s\"", o);
        fn = DF(d, "\"${MDC_CLASS[MDC_$%s]}.%s\"", o, m);
    }
    const char *r = run(d, cmd_of(d, fn, &ws), x->fails, dest_for(x, dest));
    md_vec_free(&ws);
    return r;
}

static const char *binop_word(Dyn *d, const IrNode *x, const char *dest) {
    const char *op = x->op;
    const IrType *ty = x->ty;
    if (ir_teq(ty, T_INT)) {
        if (inline_int(x)) return word(d, "i", DF(d, "$(( %s ))", num(d, x, 0)));
        IrStrs ab = words2(d, x->left, x->right);
        const char *fn = IS(op, "//") ? "floordiv" : IS(op, "%") ? "mod" : "ipow";
        const char *r = rtv(d, fn, &ab, dest);
        md_vec_free(&ab);
        return r;
    }
    if (ir_teq(ty, T_STR)) {
        if (IS(op, "+")) return word(d, "s", pl(d, x));
        IrStrs ab = words2(d, x->left, x->right);
        const char *r = rtv(d, "repeat", &ab, dest);
        md_vec_free(&ab);
        return r;
    }
    IrStrs ab = words2(d, x->left, x->right);
    const char *r = ty->kind == TY_LIST ? rtv(d, "concat", &ab, dest)
                                        : run(d, DF(d, "mdc_f '%s' %s %s", op, ab.items[0], ab.items[1]), false, dest);
    md_vec_free(&ab);
    return r;
}

static const char *builtin(Dyn *d, const IrNode *x, const char *dest) {
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "print")) {
        Th *ths = md_alloc(d->A, sizeof(Th) * (a->count + 1));
        for (size_t i = 0; i < a->count; ++i) ths[i] = (Th){TH_TEXT, a->items[i], 0, NULL};
        IrStrs texts = seq(d, ths, a->count);
        DW(d, texts.count ? DF(d, "printf '%%s\\n' \"%s\"", kit_join(d->A, &texts, " ")) : "printf '\\n'");
        md_vec_free(&texts);
        return "";
    }
    if (IS(n, "len")) return rt1(d, ir_teq(a0->ty, T_STR) ? "str_len" : "len", E(d, a0, NULL), dest);
    if (IS(n, "read_line") || IS(n, "arguments") || IS(n, "read_text") || IS(n, "write_text") ||
        IS(n, "file_exists")) {
        IrStrs ws = words(d, a);
        const char *r = rtv(d, n, &ws, dest);
        md_vec_free(&ws);
        return r;
    }
    if (IS(n, "str")) return word(d, "s", text(d, a0));
    if (IS(n, "repr")) return rt1(d, "repr", E(d, a0, NULL), dest);
    if (IS(n, "int")) {
        const IrType *t = a0->ty;
        if (ir_teq(t, T_INT)) return E(d, a0, dest);
        if (ir_teq(t, T_STR)) return rt1(d, "parse_int", E(d, a0, NULL), dest);
        if (ir_teq(t, T_BOOL)) return word(d, "i", payload(d, E(d, a0, NULL)));
        return run(d, DF(d, "mdc_fint int %s", E(d, a0, NULL)), false, dest);
    }
    if (IS(n, "float")) {
        const IrType *t = a0->ty;
        if (ir_teq(t, T_STR)) return rt1(d, "parse_float", E(d, a0, NULL), dest);
        if (const_int(a0)) return lit(d, DF(d, "f%s", kit_repr_float(d->A, (double)a0->i)));
        if (ir_teq(t, T_FLOAT)) return E(d, a0, dest);
        if (ir_teq(t, T_BOOL)) return word(d, "f", DF(d, "%s.0", payload(d, E(d, a0, NULL))));
        return rt1(d, "to_float", E(d, a0, NULL), dest);
    }
    if (IS(n, "abs")) {
        if (ir_teq(a0->ty, T_INT)) {
            const char *v = num(d, a0, 10);
            return word(d, "i", DF(d, "$(( %s < 0 ? -%s : %s ))", v, v, v));
        }
        return run(d, DF(d, "mdc_f abs %s", E(d, a0, NULL)), false, dest);
    }
    if (IS(n, "enum_name")) {
        const char *v = var_of(d, E(d, a0, NULL));
        return word(d, "s", DF(d, "${%s#*.}", v));
    }
    if (IS(n, "enum_value")) return rt1(d, "enum_value", E(d, a0, NULL), dest);
    if (IS(n, "floor") || IS(n, "ceil")) {
        if (ir_teq(a0->ty, T_INT)) return E(d, a0, dest);
        return run(d, DF(d, "mdc_fint %s %s", n, E(d, a0, NULL)), false, dest);
    }
    if (dyn_is_math(n)) {
        IrStrs ws = words(d, a);
        const char *r = run(d, cmd_of(d, DF(d, "mdc_f %s", n), &ws), false, dest);
        md_vec_free(&ws);
        return r;
    }
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return rt1(d, DF(d, "%s_of", n), E(d, a0, NULL), dest);
        IrStrs ws = words(d, a);
        const char *r = rtv(d, n, &ws, dest);
        md_vec_free(&ws);
        return r;
    }
    if (IS(n, "sum")) return rt1(d, ir_teq(x->ty, T_INT) ? "sum_int" : "sum_float", E(d, a0, NULL), dest);
    if (IS(n, "sorted_by") || IS(n, "min_by") || IS(n, "max_by")) {
        IrStrs ws = words(d, a);
        const char *r = rtv(d, n, &ws, dest);
        md_vec_free(&ws);
        return r;
    }
    if (IS(n, "sorted")) return rt1(d, "sorted", E(d, a0, NULL), dest);
    if (IS(n, "round")) {
        if (a->count == 2) {
            IrStrs ws = words(d, a);
            const char *r = rtv(d, "round_to", &ws, dest);
            md_vec_free(&ws);
            return r;
        }
        return run(d, DF(d, "mdc_fint round %s", E(d, a0, NULL)), false, dest);
    }
    if (IS(n, "some")) return E(d, a0, dest);
    if (IS(n, "range")) {
        IrStrs ws = words(d, a);
        if (ws.count == 1) {
            const char *only = ws.items[0];
            ws.count = 0;
            md_vec_push(&ws, "i0");
            md_vec_push(&ws, only);
        }
        const char *r = rtv(d, "range", &ws, dest);
        md_vec_free(&ws);
        return r;
    }
    if (IS(n, "set")) {
        if (!a->count) return rt1(d, "set", NULL, dest);
        return rt1(d, "set_of", E(d, a0, NULL), dest);
    }
    if (IS(n, "set_items")) return rt1(d, "set_items", E(d, a0, NULL), dest);
    dyn_unimplemented(d, n);
}

static const char *bmethod(Dyn *d, const IrNode *x, const char *dest) {
    const char *n = x->name;
    IrStrs ws = words_with(d, x->obj, &x->args);
    const char *r;
    if (IS(n, "sort_by")) {
        r = rtv(d, "sort_by", &ws, dest_for(x, dest));
    } else {
        if (IS(x->recv, "dict") && IS(n, "get") && ws.count == 2) md_vec_push(&ws, "n");
        const char *prefix = IS(x->recv, "str") ? "str_" : IS(x->recv, "list") ? "" : IS(x->recv, "dict") ? "dict_" : "set_";
        r = rtv(d, DF(d, "%s%s", prefix, n), &ws, dest_for(x, dest));
    }
    md_vec_free(&ws);
    return r;
}

/* ------------------------------------------------------------------------------------------------ comprehensions */

static const char *listcomp(Dyn *d, const IrNode *x) {
    const char *src = E(d, x->iter, NULL);
    const char *out = fresh(d, "out");
    DW(d, "mdc_list");
    DW(d, DF(d, "%s=$REPLY", out));
    Frame *f = BS(d)->frame;
    const char *prev = md_map_get(&f->renames, x->var);
    if (prev) md_map_remove(&f->renames, x->var);
    const char *v = var(d, x->var);
    if (md_map_has(&f->locals, v)) v = fresh(d, DF(d, "%s_", v));
    md_map_set(&f->renames, x->var, (void *)local(d, v));
    const char *items = fresh(d, ir_teq(x->iter->ty, T_STR) ? "chars" : "items");
    if (ir_teq(x->iter->ty, T_STR)) DW(d, DF(d, "mdc_chars_into %s %s", src, items));
    else if (x->iter->ty->kind == TY_SET || x->iter->ty->kind == TY_DICT) DW(d, DF(d, "mdc_keys_into %s %s", src, items));
    else DW(d, DF(d, "mdc_items_into %s %s", src, items));
    DW(d, DF(d, "for %s in \"${%s[@]}\"; do", v, items));
    f->loops += 1;
    kw_in(d->w);
    if (x->cond) {
        const char *c = cond(d, x->cond);
        DW(d, DF(d, "%s || continue", group(d, c)));
    }
    const char *el = E(d, x->elem, NULL);
    DW(d, DF(d, "mdc_append \"$%s\" %s", out, el));
    f->loops -= 1;
    kw_out(d->w);
    DW(d, "done");
    md_map_remove(&f->renames, x->var);
    if (prev) md_map_set(&f->renames, x->var, (void *)prev);
    return var_word(d, out);
}

/* (name, kind) of the variables of the enclosing function that x reads. */
static void walk_free(const IrNode *n, MdMap *bound, MdMap *out) {
    if (!n) return;
    if (n->k == IR_NAME) {
        if (IS(n->kind, "self")) md_map_set(out, "self", "self");
        else if ((IS(n->kind, "local") || IS(n->kind, "param")) && !md_map_has(bound, n->id))
            md_map_set(out, n->id, (void *)n->kind);
        return;
    }
    if (n->k == IR_ERRORMESSAGE) {
        if (!md_map_has(bound, n->var)) md_map_set(out, n->var, "local");
        return;
    }
    if (n->k == IR_LAMBDA) {
        MdMap inner = {0};
        md_map_each(bound, be) md_map_set(&inner, be->key, NULL);
        for (size_t i = 0; i < n->params.count; ++i) md_map_set(&inner, n->params.items[i]->name, NULL);
        walk_free(n->lbody, &inner, out);
        md_map_free(&inner);
        return;
    }
    if (n->k == IR_LISTCOMP) {
        walk_free(n->iter, bound, out);
        MdMap inner = {0};
        md_map_each(bound, be) md_map_set(&inner, be->key, NULL);
        md_map_set(&inner, n->var, NULL);
        walk_free(n->elem, &inner, out);
        if (n->cond) walk_free(n->cond, &inner, out);
        md_map_free(&inner);
        return;
    }
    IrList kids = {0};
    ir_children(n, &kids);
    for (size_t i = 0; i < kids.count; ++i) walk_free(kids.items[i], bound, out);
    md_vec_free(&kids);
}

typedef struct {
    const IrNode *x;
    MdMap *free, *outer;
    const IrStrs *params;
} LambdaArg;

static bool lambda_body(Dyn *d, void *arg) {
    LambdaArg *la = arg;
    Frame *f = BS(d)->frame;
    md_map_each(la->free, fe) if (!IS(fe->key, "self")) md_map_set(&f->renames, fe->key, md_map_get(la->outer, fe->key));
    IrStrs pnames = {0};
    for (size_t i = 0; i < la->params->count; ++i) md_vec_push(&pnames, var(d, la->params->items[i]));
    for (size_t i = 0; i < la->params->count; ++i) md_map_set(&f->renames, la->params->items[i], (void *)pnames.items[i]);
    md_vec_free(&pnames);
    const IrNode *b = la->x->lbody;
    const char *r = !ir_teq(b->ty, T_NONE) ? E(d, b, "REPLY") : E(d, b, "");
    if (*r && !IS(r, "\"$REPLY\"")) DW(d, DF(d, "REPLY=%s", r));
    return false;
}

static const char *lambda_value(Dyn *d, const IrNode *x, const char *dest) {
    Bs *bs = BS(d);
    if (x->ref) return run(d, DF(d, "mdc_fn %s", fname(d, x->ref)), false, dest);
    bs->nlambda += 1;
    const char *name = DF(d, "lambda_%d", bs->nlambda);
    IrStrs params = {0};
    MdMap bound = {0}, free_ = {0}, outer = {0};
    for (size_t i = 0; i < x->params.count; ++i) {
        md_vec_push(&params, x->params.items[i]->name);
        md_map_set(&bound, x->params.items[i]->name, NULL);
    }
    walk_free(x->lbody, &bound, &free_);
    md_map_each(&free_, fe) md_map_set(&outer, fe->key, (void *)(IS(fe->value, "self") ? "self" : var(d, fe->key)));
    KWriter *saved_w = d->w;
    d->w = kw_new(d->A, d->indent_unit);
    IrStrs pre = {0};
    md_vec_push(&pre, "local clo=$MDC_CLO");
    md_map_each(&free_, fe)
        md_vec_push(&pre, DF(d, "local %s=${MDC_OBJ[MDC_${clo}_%s]}", IS(fe->key, "self") ? "self" : (const char *)md_map_get(&outer, fe->key),
                             fe->key));
    IrStrs pnames = {0};
    for (size_t i = 0; i < params.count; ++i) md_vec_push(&pnames, var(d, params.items[i]));
    LambdaArg la = {x, &free_, &outer, &params};
    func_body(d, name, &pnames, NULL, lambda_body, &la, x->line, &pre);
    md_vec_push(&bs->lambdas, d->w->lines);
    d->w = saved_w;
    MdBuf made = {0};
    md_buf_printf(&made, "mdc_fn %s", name);
    md_map_each(&free_, fe) md_buf_printf(&made, " %s", fe->key);
    const char *t = run(d, md_buf_take(&made, d->A), false, dest);
    md_buf_free(&made);
    size_t tl = strlen(t);
    const char *inner = tl >= 3 ? md_strndup(d->A, t + 2, tl - 3) : "";   /* t is "$name" */
    md_map_each(&free_, fe) {
        const char *src = IS(fe->key, "self") ? "\"$self\"" : var_word(d, md_map_get(&outer, fe->key));
        DW(d, DF(d, "MDC_OBJ[MDC_${%s}_%s]=%s", inner, fe->key, src));
    }
    md_vec_free(&params);
    md_vec_free(&pnames);
    md_vec_free(&pre);
    md_map_free(&bound);
    md_map_free(&free_);
    md_map_free(&outer);
    return t;
}

/* The word for x; dest: the variable to put a call's result in ("" when it isn't used). */
static const char *E(Dyn *d, const IrNode *x, const char *dest) {
    if (dest && IS(dest, "REPLY") &&
        (x->k == IR_IFEXP || x->k == IR_COMPARE || x->k == IR_BOOLOP || x->k == IR_NOT || x->k == IR_ISNONE ||
         x->k == IR_LISTCOMP))
        dest = NULL;   /* they run calls after the first assignment to dest */
    switch (x->k) {
    case IR_CONST:
        switch (x->cv) {
        case CV_NONE: return lit(d, "n");
        case CV_BOOL: return lit(d, x->b ? "b1" : "b0");
        case CV_INT: return lit(d, DF(d, "i%lld", (long long)x->i));
        case CV_FLOAT: return lit(d, DF(d, "f%s", kit_repr_float(d->A, x->f)));
        case CV_STR: return lit(d, DF(d, "s%s", x->s));
        }
        break;
    case IR_NAME:
        if (IS(x->kind, "self")) return "\"$self\"";
        if (IS(x->kind, "const")) return var_word(d, const_ref(d, x->id));
        return var_word(d, var(d, x->id));
    case IR_FIELDGET: {
        const char *o = var_of(d, E(d, x->obj, NULL));
        return DF(d, "\"${MDC_OBJ[MDC_${%s}_%s]}\"", o, x->name);
    }
    case IR_ENUMMEMBER: return lit(d, DF(d, "e%s.%s", x->enum_, x->member));
    case IR_NEW: {
        IrList args = {0};
        dyn_new_args(d, x, &args);
        IrStrs ws = words(d, &args);
        bool fails = x->fails || ctor_can_fail(d, md_map_get(&d->m->classes, x->cls));
        const char *r = run(d, cmd_of(d, DF(d, "%s.new", x->cls), &ws), fails, dest);
        md_vec_free(&ws);
        md_vec_free(&args);
        return r;
    }
    case IR_CALL: {
        IrStrs ws = words(d, &x->args);
        const char *r = run(d, cmd_of(d, fname(d, x->func), &ws), x->fails, dest_for(x, dest));
        md_vec_free(&ws);
        return r;
    }
    case IR_METHODCALL: return method_call(d, x, dest);
    case IR_STATICCALL: {
        IrStrs ws = words(d, &x->args);
        const char *r = run(d, cmd_of(d, DF(d, "%s.%s", x->cls, mname(d, x->method)), &ws), x->fails, dest_for(x, dest));
        md_vec_free(&ws);
        return r;
    }
    case IR_SUPERCALL: {
        IrStrs ws = words(d, &x->args);
        IrStrs all = {0};
        md_vec_push(&all, "\"$self\"");
        for (size_t i = 0; i < ws.count; ++i) md_vec_push(&all, ws.items[i]);
        const char *r = run(d, cmd_of(d, DF(d, "%s.%s", x->base, mname(d, x->method)), &all), x->fails, dest_for(x, dest));
        md_vec_free(&ws);
        md_vec_free(&all);
        return r;
    }
    case IR_BUILTIN: return builtin(d, x, dest);
    case IR_BUILTINMETHOD: return bmethod(d, x, dest);
    case IR_BINOP: return binop_word(d, x, dest);
    case IR_COMPARE: case IR_BOOLOP: case IR_NOT: case IR_ISNONE: return bval(d, x);
    case IR_NEG:
        if (ir_teq(x->ty, T_INT)) return word(d, "i", DF(d, "$(( %s ))", num(d, x, 0)));
        return rt2(d, "f", "neg", E(d, x->operand, NULL), dest);
    case IR_IFEXP: {
        const char *t = dest && *dest ? dest : fresh(d, NULL);
        const char *c = cond(d, x->cond);
        DW(d, DF(d, "if %s; then", c));
        kw_in(d->w);
        assign_name(d, t, x->then_x);
        kw_out(d->w);
        DW(d, "else");
        kw_in(d->w);
        assign_name(d, t, x->else_x);
        kw_out(d->w);
        DW(d, "fi");
        return var_word(d, t);
    }
    case IR_INDEX: {
        IrStrs oi = words2(d, x->obj, x->index);
        const char *fn = IS(x->recv, "dict") ? "get_key" : IS(x->recv, "str") ? "char_at" : "at";
        const char *r = rtv(d, fn, &oi, dest);
        md_vec_free(&oi);
        return r;
    }
    case IR_SLICE: {
        Th ths[3] = {{TH_E, x->obj, 0, NULL}, {TH_E_OR_N, x->lo, 0, NULL}, {TH_E_OR_N, x->hi, 0, NULL}};
        IrStrs ws = seq(d, ths, 3);
        const char *r = rtv(d, IS(x->recv, "str") ? "slice_str" : "slice", &ws, dest);
        md_vec_free(&ws);
        return r;
    }
    case IR_LISTLIT: case IR_SETLIT: {
        IrStrs ws = words(d, &x->elems);
        const char *r = rtv(d, x->k == IR_LISTLIT ? "list" : "set", &ws, dest);
        md_vec_free(&ws);
        return r;
    }
    case IR_DICTLIT: {
        IrList kv = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            md_vec_push(&kv, x->keys.items[i]);
            md_vec_push(&kv, x->values.items[i]);
        }
        IrStrs ws = words(d, &kv);
        const char *r = rtv(d, "dict", &ws, dest);
        md_vec_free(&ws);
        md_vec_free(&kv);
        return r;
    }
    case IR_FSTRING: return word(d, "s", pl(d, x));
    case IR_UNWRAP: case IR_UPCAST: return E(d, x->operand, dest);
    case IR_LISTCOMP: return listcomp(d, x);
    case IR_LAMBDA: return lambda_value(d, x, dest);
    case IR_CALLVALUE: {
        IrStrs ws = words_with(d, x->callee, &x->args);
        const char *r = run(d, cmd_of(d, "mdc_call", &ws), false, dest_for(x, dest));
        md_vec_free(&ws);
        return r;
    }
    case IR_ERRORMESSAGE: return var_word(d, var(d, x->var));
    case IR_COPYOF: return rt1(d, "copy", E(d, x->operand, NULL), dest);
    default: break;
    }
    dyn_unimplemented(d, "expression");
}

/* ------------------------------------------------------------------------------------------------ module */

static bool consts_body(Dyn *d, void *arg) {
    (void)arg;
    md_map_each(&d->m->consts, ce) {
        const IrConst *k = ce->value;
        assign_name(d, const_ref(d, k->name), k->value);
    }
    return false;
}

static bool main_body(Dyn *d, void *arg) {
    (void)arg;
    block(d, &d->m->main);
    return false;
}

static const char *module(Dyn *d) {
    const IrModule *m = d->m;
    DW(d, "#!/usr/bin/env bash");
    DW(d, DF(d, "# %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "# Run: bash %s.sh   (the files named mdc* must be next to it)", m->name));
    DW(d, "here=${BASH_SOURCE[0]%/*}; [[ $here == \"${BASH_SOURCE[0]}\" ]] && here=.");
    DW(d, "source \"$here/mdc.sh\"");
    kw_empty(d->w);
    md_map_each(&m->enums, ee) {
        const IrEnum *e = ee->value;
        doc(d, e->doc);
        DW(d, DF(d, "# enum %s", e->name));
        for (size_t i = 0; i < e->members.count; ++i)
            DW(d, DF(d, "mdc_enum %s %s %lld", e->name, e->members.items[i].name, (long long)e->members.items[i].value));
        kw_empty(d->w);
    }
    IrClassVec order = {0};
    ir_class_order(m, &order);
    for (size_t i = 0; i < order.count; ++i) cls(d, order.items[i]);
    md_vec_free(&order);
    IrStrs top = {0}, body = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "#", NULL, false, &top, &body);
    for (size_t i = 0; i < top.count; ++i) DW(d, top.items[i]);
    for (size_t i = 0; i < body.count; ++i) DW(d, body.items[i]);
    if (body.count) kw_empty(d->w);
    md_vec_free(&top);
    md_vec_free(&body);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (!f->native) func(d, fname(d, f->name), f, NULL);
    }
    IrStrs none = {0};
    if (m->consts.live) func_body(d, "mdc_constants", &none, NULL, consts_body, NULL, 0, NULL);
    func_body(d, "main", &none, NULL, main_body, NULL, m->main_line, NULL);
    for (size_t i = 0; i < BS(d)->lambdas.count; ++i) {
        IrStrs *lines = &BS(d)->lambdas.items[i];
        for (size_t j = 0; j < lines->count; ++j) DW(d, lines->items[j]);
        kw_empty(d->w);
        md_vec_free(lines);
    }
    if (m->consts.live) DW(d, "mdc_constants");
    DW(d, "main || mdc_uncaught");
    return kw_text(d->w);
}

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, DF(d, "%s.sh", d->m->name), module(d));
    for (size_t i = 0; i < MD_RUNTIME_FILE_COUNT; ++i)
        out->file(out->context, md_runtime_files[i].path, md_runtime_files[i].text, md_runtime_files[i].size);
    md_map_free(&BS(d)->payloads);
    md_map_free(&BS(d)->const_names);
    md_vec_free(&BS(d)->lambdas);
    frame_free(BS(d)->frame);
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Bs *bs = md_alloc(A, sizeof(Bs));
    memset(bs, 0, sizeof *bs);
    d->lang = bs;
    d->indent_unit = "  ";
    d->comment = "#";
    d->reserved = RESERVED;
    d->w = kw_new(A, d->indent_unit);
    d->ops.ident = ident;
    d->ops.var = var;
    d->ops.mname = mname;
    d->ops.fname = fname;
    d->ops.fresh = fresh;
    d->ops.const_ref = const_ref;
    bs->frame = frame_new(d);
    md_map_each(&m->consts, ce) md_map_set(&bs->const_names, ident(d, ce->key), NULL);
    dyn_func_names(d);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *sig(Dyn *d, const IrFunc *f) {
    IrStrs parts = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&parts, DF(d, "%s=$%zu", f->params.items[i]->name, i + 1));
    const char *s = DF(d, "%s() { local %s; ... }", f->name, kit_join(d->A, &parts, " "));
    md_vec_free(&parts);
    return s;
}

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, sig); }

static char *available(const MdHost *host) {
    char *bash = bk_find_tool(host, (const char *const[]){"bash", NULL}, NULL);
    if (!bash) return bk_strdup("no bash on PATH");
    char *awk = bk_find_tool(host, (const char *const[]){"awk", NULL}, NULL);
    if (!awk) {
        free(bash);
        return bk_strdup("no awk on PATH (the runtime does float arithmetic with it)");
    }
    free(awk);
    char *out = host->capture((const char *const[]){bash, "-c", "echo $BASH_VERSION", NULL});
    free(bash);
    const char *v = out ? out : "";
    while (*v == ' ' || *v == '\n' || *v == '\t' || *v == '\r') ++v;
    char text[128];
    snprintf(text, sizeof text, "%s", v);
    size_t n = strlen(text);
    while (n && (text[n - 1] == ' ' || text[n - 1] == '\n' || text[n - 1] == '\t' || text[n - 1] == '\r')) text[--n] = 0;
    free(out);
    char buf[256];
    int major, minor, used = 0;
    if (sscanf(text, "%d.%d%n", &major, &minor, &used) < 2 || text[0] < '0' || text[0] > '9') {
        snprintf(buf, sizeof buf, "can't tell the Bash version ('%s')", text);
        return bk_strdup(buf);
    }
    /* The oldest module says how far back the runtime goes. */
    BkModule oldest = {0, 0, NULL};
    bk_next_module(md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc_bash_", ".sh", NULL, &oldest);
    if (major < oldest.major || (major == oldest.major && minor < oldest.minor)) {
        snprintf(buf, sizeof buf, "Bash %s is too old (needs %d.%d or later)", text, oldest.major, oldest.minor);
        return bk_strdup(buf);
    }
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *bash = bk_find_tool(host, (const char *const[]){"bash", NULL}, NULL);
    const char *tool = bk_keep(bash ? bash : "bash");
    free(bash);
    char script[512];
    snprintf(script, sizeof script, "%s/%s.sh", out_dir, project);
    return (MdRunCommands){NULL, NULL, bk_argv(tool, bk_keep(script), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", NULL};
static const char *const TAGS[] = {"sh", "shell", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "bash", "Bash", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "#", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
