/* Algodown core -> Perl 5.34+: a port of the reference compiler's languages/perl/backend.py.
 *
 * `int` and `float` are Perl numbers, strings Perl strings (`use utf8`, so lengths and indexes count code points),
 * lists array refs, dicts `Mdc::Dict` objects (insertion ordered), sets `Mdc::Set`, `None` undef. Classes are
 * packages with `bless`ed hashes and `use parent`; errors are `die` with an `Mdc::Error` and `try`/`catch`.
 *
 * A Perl number doesn't remember whether it is 3 or 3.0, so the generated code passes a type descriptor (`'Lf'`
 * is list[float]) to the runtime wherever printing, comparing or sorting depends on it. Generic classes keep the
 * descriptors of their type arguments (`$self->{__T}`), generic functions get them as extra arguments. */
#include "../../core/dynamic.h"

#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const NAMES[][2] = {
    {"new", "new_"}, {"can", "can_"}, {"isa", "isa_"}, {"_init", "_init_"},   /* the constructor's own */
    {"__add__", "op_add"}, {"__sub__", "op_sub"}, {"__mul__", "op_mul"}, {"__truediv__", "op_div"}, {"__lt__", "op_lt"},
    {"__le__", "op_le"}, {"__gt__", "op_gt"}, {"__ge__", "op_ge"}, {"__eq__", "mdc_eq"}, {"__str__", "mdc_str"}};

/* Perl's built-in functions (a sub with one of these names would never be called), and names Perl keeps */
static const char *const RESERVED[] = {
    "abs", "accept", "alarm", "atan2", "bind", "binmode", "bless", "caller", "chdir", "chmod", "chomp", "chop",
    "chown", "chr", "chroot", "close", "closedir", "connect", "cos", "crypt", "dbmclose", "defined", "delete", "die",
    "do", "dump", "each", "eof", "eval", "exec", "exists", "exit", "exp", "fcntl", "fileno", "flock", "fork",
    "format", "formline", "getc", "glob", "gmtime", "goto", "grep", "hex", "index", "int", "ioctl", "join", "keys",
    "kill", "last", "lc", "lcfirst", "length", "link", "listen", "local", "localtime", "log", "lstat", "map", "mkdir",
    "msgctl", "msgget", "msgrcv", "msgsnd", "my", "next", "no", "oct", "open", "opendir", "ord", "our", "pack",
    "package", "pipe", "pop", "pos", "print", "printf", "prototype", "push", "quotemeta", "rand", "read", "readdir", "readline",
    "readlink", "readpipe", "recv", "redo", "ref", "rename", "require", "reset", "return", "reverse", "rewinddir",
    "rindex", "rmdir", "say", "scalar", "seek", "seekdir", "select", "semctl", "semget", "semop", "send", "setpgrp",
    "shift", "shmctl", "shmget", "shmread", "shmwrite", "shutdown", "sin", "sleep", "socket", "socketpair", "sort",
    "splice", "split", "sprintf", "sqrt", "srand", "stat", "state", "study", "sub", "substr", "symlink", "syscall",
    "sysopen", "sysread", "sysseek", "system", "syswrite", "tell", "telldir", "tie", "tied", "time", "times",
    "truncate", "uc", "ucfirst", "umask", "undef", "unlink", "unpack", "unshift", "untie", "use", "utime", "values",
    "vec", "wait", "waitpid", "wantarray", "warn", "write", "if", "unless", "else", "elsif", "while", "until", "for",
    "foreach", "and", "or", "not", "xor", "eq", "ne", "lt", "gt", "le", "ge", "cmp", "x", "y", "q", "qq", "qw", "qr",
    "qx", "m", "s", "tr", "main", "new", "try", "catch",
    "endgrent", "endhostent", "endnetent", "endprotoent", "endpwent", "endservent", "evalbytes", "fc",
    "getgrent", "getgrgid", "getgrnam", "gethostbyaddr", "gethostbyname", "gethostent", "getlogin",
    "getnetbyaddr", "getnetbyname", "getnetent", "getpeername", "getpgrp", "getppid", "getpriority",
    "getprotobyname", "getprotobynumber", "getprotoent", "getpwent", "getpwnam", "getpwuid", "getservbyname",
    "getservbyport", "getservent", "getsockname", "getsockopt", "lock", "setgrent", "sethostent", "setnetent",
    "setpriority", "setprotoent", "setpwent", "setservent", "setsockopt", "dbmopen", "isa",
    "a", "b", "self", "_", "ARGV", "ENV", "INC", "STDIN", "STDOUT", "STDERR", NULL};

/* float + - * go through the runtime, which rounds the way IEEE 754 says (see Mdc::fmul) */
static const char *float_op(const char *op) {
    return IS(op, "+") ? "fadd" : IS(op, "-") ? "fsub" : IS(op, "*") ? "fmul" : NULL;
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i)
        if (md_ends_with(dests->items[i], ".pl") || md_ends_with(dests->items[i], ".pm"))
            md_vec_push(out, md_format(A, "require \"%s\";", dests->items[i]));
}

static const KitPack PACK = {"perl", false, glue};

/* The pack's state: type variable -> Perl expression of its descriptor (later entries win), and whether the
 * code is inside a class's package (free functions are then main::f). */
typedef struct {
    IrStrs tv_names, tv_codes;
    bool in_class;
} Perl;

#define P(d) ((Perl *)(d)->lang)

typedef struct {
    IrStrs names, codes;
} TVars;

static TVars tv_save(Dyn *d) {
    TVars t = {0};
    for (size_t i = 0; i < P(d)->tv_names.count; ++i) {
        md_vec_push(&t.names, P(d)->tv_names.items[i]);
        md_vec_push(&t.codes, P(d)->tv_codes.items[i]);
    }
    return t;
}

static void tv_restore(Dyn *d, TVars *t) {
    md_vec_free(&P(d)->tv_names);
    md_vec_free(&P(d)->tv_codes);
    P(d)->tv_names = t->names;
    P(d)->tv_codes = t->codes;
}

static void tv_clear(Dyn *d) {
    P(d)->tv_names.count = 0;
    P(d)->tv_codes.count = 0;
}

static void tv_set(Dyn *d, const char *name, const char *code) {
    md_vec_push(&P(d)->tv_names, name);
    md_vec_push(&P(d)->tv_codes, code);
}

static const char *tv_get(Dyn *d, const char *name) {
    for (size_t i = P(d)->tv_names.count; i-- > 0;)
        if (IS(P(d)->tv_names.items[i], name)) return P(d)->tv_codes.items[i];
    return "'?'";
}

/* ------------------------------------------------------------------------------------------------ descriptors */

typedef struct {
    MdBuf lit;
    IrStrs out;
} DescParts;

static void desc_flush(Dyn *d, DescParts *p) {
    if (p->lit.length) {
        md_vec_push(&p->out, DF(d, "'%.*s'", (int)p->lit.length, p->lit.data));
        p->lit.length = 0;
    }
}

static void desc_go(Dyn *d, const IrType *t, DescParts *p) {
    if (ir_teq(t, T_INT)) md_buf_putc(&p->lit, 'i');
    else if (ir_teq(t, T_FLOAT)) md_buf_putc(&p->lit, 'f');
    else if (ir_teq(t, T_STR)) md_buf_putc(&p->lit, 's');
    else if (ir_teq(t, T_BOOL)) md_buf_putc(&p->lit, 'b');
    else if (ir_teq(t, T_NONE)) md_buf_putc(&p->lit, 'n');
    else if (t->kind == TY_LIST) {
        md_buf_putc(&p->lit, 'L');
        desc_go(d, t->elem, p);
    } else if (t->kind == TY_SET) {
        md_buf_putc(&p->lit, 'S');
        desc_go(d, t->elem, p);
    } else if (t->kind == TY_DICT) {
        md_buf_putc(&p->lit, 'D');
        desc_go(d, t->elem, p);
        desc_go(d, t->value, p);
    } else if (t->kind == TY_OPT) {
        md_buf_putc(&p->lit, 'O');
        desc_go(d, t->elem, p);
    } else if (t->kind == TY_VAR) {
        desc_flush(d, p);
        md_vec_push(&p->out, tv_get(d, t->name));
    } else if (t->kind == TY_FUNC) {
        md_buf_putc(&p->lit, 'F');
    } else {
        md_buf_putc(&p->lit, 'o');
    }
}

/* The descriptor of `t` as a Perl expression ('Lf', or 'L' . $self->{__T} inside a generic class). */
static const char *desc(Dyn *d, const IrType *t) {
    DescParts p = {0};
    desc_go(d, t, &p);
    desc_flush(d, &p);
    md_buf_free(&p.lit);
    const char *s = p.out.count > 1 ? kit_join(d->A, &p.out, " . ") : p.out.items[0];
    md_vec_free(&p.out);
    return s;
}

static void push_targs(Dyn *d, const IrTypes *targs, IrStrs *out) {
    for (size_t i = 0; i < targs->count; ++i) md_vec_push(out, desc(d, targs->items[i]));
}

/* ------------------------------------------------------------------------------------------------ names */

static const char *fname(Dyn *d, const char *name) {
    const char *n = dyn_base_fname(d, name);
    return P(d)->in_class ? DF(d, "main::%s", n) : n;
}

static const char *var(Dyn *d, const char *name) { return DF(d, "$%s", d->ops.ident(d, name)); }

static const char *mname(Dyn *d, const char *name) {
    (void)d;
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    return name;
}

static const char *const_ref(Dyn *d, const char *name) {
    const char *n = dyn_reserved(d, name) ? DF(d, "%s_", name) : name;
    return P(d)->in_class ? DF(d, "main::%s()", n) : n;
}

/* ------------------------------------------------------------------------------------------------ calls */

static const char *rt(Dyn *d, const char *fn, const IrStrs *args) {
    static const char *const RENAMED[] = {"sqrt", "log", "exp", "sin", "cos", "atan2", "pop", "index", "sort", NULL};
    for (size_t i = 0; RENAMED[i]; ++i)
        if (IS(RENAMED[i], fn)) {
            fn = DF(d, "%s_", fn);
            break;
        }
    return DF(d, "Mdc::%s(%s)", fn, kit_join(d->A, args, ", "));
}

static const char *field(Dyn *d, const char *obj, const char *name) { return DF(d, "%s->{%s}", obj, name); }

static const char *mcall(Dyn *d, const char *obj, const char *meth, const IrStrs *args) {
    return DF(d, "%s->%s(%s)", obj, meth, kit_join(d->A, args, ", "));
}

static DEx method_call(Dyn *d, const IrNode *x) {
    IrStrs args = dyn_exprs(d, &x->args);
    push_targs(d, &x->targs, &args);
    const char *obj = DE(d, x->obj, A_);
    const char *s = d->ops.mcall(d, obj, d->ops.mname(d, x->method), &args);
    md_vec_free(&args);
    return (DEx){s, A_};
}

static const char *new_(Dyn *d, const char *cls, const IrStrs *args) {
    return DF(d, "%s->new(%s)", cls, kit_join(d->A, args, ", "));
}

static DEx e_plain(Dyn *d, const IrNode *x) {
    if (x->k == IR_NEW) {
        IrList fields = {0};
        dyn_new_args(d, x, &fields);
        IrStrs args = dyn_exprs(d, &fields);
        push_targs(d, &x->targs, &args);
        const char *s = d->ops.new_(d, x->cls, &args);
        md_vec_free(&fields);
        md_vec_free(&args);
        return (DEx){s, A_};
    }
    if (x->k == IR_CALL) {
        IrStrs args = dyn_exprs(d, &x->args);
        push_targs(d, &x->targs, &args);
        const char *s = DF(d, "%s(%s)", d->ops.fname(d, x->func), kit_join(d->A, &args, ", "));
        md_vec_free(&args);
        return (DEx){s, A_};
    }
    if (x->k == IR_IFEXP) {
        const char *c = DE(d, x->cond, 1);
        const char *a = DE(d, x->then_x, 1);
        return (DEx){DF(d, "%s ? %s : %s", c, a, DE(d, x->else_x, 1)), 0};
    }
    if (x->k == IR_NEG && ir_teq(x->ty, T_FLOAT) && x->operand->k != IR_CONST)
        return (DEx){RT(d, "fneg", D0(d, x->operand)), A_};   /* `-$x` gives 0 for 0.0 once Perl has seen it as an int */
    return dyn_base_e_(d, x);
}

/* Perl passes and joins the variable itself, so a later call that changes it would show: `f($c->{n}, $c->next())`. */
static DEx e_(Dyn *d, const IrNode *x) {
    DEx r = e_plain(d, x);
    return kit_marked(&d->order.reads, x) ? (DEx){RT(d, "value_now", r.s), A_} : r;
}

static const char *static_call(Dyn *d, const char *cls, const char *meth, const IrStrs *args) {
    return DF(d, "%s::%s(%s)", cls, meth, kit_join(d->A, args, ", "));
}

static const char *enum_member(Dyn *d, const char *enum_, const char *member) { return DF(d, "$%s::%s", enum_, member); }

static const char *super_call(Dyn *d, const IrNode *x) {
    IrStrs args = dyn_exprs(d, &x->args);
    const char *s = DF(d, "$self->SUPER::%s(%s)", d->ops.mname(d, x->method), kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return s;
}

static const char *lambda_(Dyn *d, const IrStrs *params, const char *body, const IrNode *x) {
    (void)x;
    const char *args = params->count ? DF(d, "my (%s) = @_; ", kit_join(d->A, params, ", ")) : "";
    return DF(d, "sub { %sreturn %s }", args, body);
}

static const char *func_ref(Dyn *d, const char *name, const IrNode *x) {
    (void)x;
    return DF(d, "\\&%s", name);
}

static const char *call_value(Dyn *d, const char *f, const IrStrs *args) {
    return DF(d, "%s->(%s)", f, kit_join(d->A, args, ", "));
}

/* ------------------------------------------------------------------------------------------------ statements */

static void close_(Dyn *d) { DW(d, "}"); }
static const char *if_open(Dyn *d, const char *c) { return DF(d, "if (%s) {", c); }
static const char *elif_open(Dyn *d, const char *c) { return DF(d, "} elsif (%s) {", c); }
static const char *else_open(Dyn *d) {
    (void)d;
    return "} else {";
}
static const char *while_open(Dyn *d, const char *c) { return DF(d, "while (%s) {", c); }

static void if_then(Dyn *d, const char *cond, const char *action) {
    size_t n = strlen(d->NOT);
    const char *c = strncmp(cond, d->NOT, n) == 0 && cond[n] == '(' ? cond + n : DF(d, "!%s", cond);
    d->ops.line(d, DF(d, "%s unless %s", action, c));
}

static const char *decl(Dyn *d, const char *name, const char *value, const IrNode *s) {
    (void)s;
    return DF(d, "my %s = %s", d->ops.var(d, name), value);
}

static const char *for_range_open(Dyn *d, const IrNode *s) {
    const char *v = d->ops.var(d, s->var);
    /* `..` stops the program when an end is outside the integer range, as stop - 1 is at the smallest int: only a
     * constant stop uses it */
    if (s->has_step_const && s->step_const == 1 && kit_const_bound(s->stop)) {
        const char *start = D0(d, s->start);
        return DF(d, "for my %s (%s .. %s - 1) {", v, start, DE(d, s->stop, PREC_ADD));
    }
    if (s->has_step_const && s->step_const != 0) {
        /* Python evaluates the bounds once; a new value given to the variable lasts until the next step */
        int64_t k = s->step_const;
        const char *h = kit_range_hidden(s) ? d->ops.var(d, DF(d, "mdc_%s", s->var)) : v;
        if (h != v) d->loop_first = DF(d, "my %s = %s", v, h);
        const char *cmp = k > 0 ? "<" : ">";
        const char *inc = k == 1 ? DF(d, "%s++", h) : k > 0 ? DF(d, "%s += %lld", h, (long long)k)
                                                            : DF(d, "%s -= %lld", h, (long long)-k);
        const char *start = D0(d, s->start), *stop = D0(d, s->stop), *more = "";
        if (kit_range_stores(s, s->stop)) {
            more = DF(d, ", my %s_stop = %s", h, stop);
            stop = DF(d, "%s_stop", h);
        }
        return DF(d, "for (my %s = %s%s; %s %s %s; %s) {", h, start, more, h, cmp, stop, inc);
    }
    const char *start = D0(d, s->start);
    const char *stop = D0(d, s->stop);
    return DF(d, "for my %s (@{Mdc::range(%s, %s, %s)}) {", v, start, stop, D0(d, s->step));
}

static void loop(Dyn *d, const char *head, const IrList *body, const IrNode *s) {
    DW(d, head);
    kw_in(d->w);
    dyn_loop_first(d);
    if (s && s->k == IR_FOREACH && IS(s->kind, "items"))
        DW(d, DF(d, "my (%s, %s) = @$kv_;", d->ops.var(d, s->vars.items[0]), d->ops.var(d, s->vars.items[1])));
    d->ops.block(d, body);
    kw_out(d->w);
    DW(d, "}");
}

static const char *foreach_open(Dyn *d, const IrNode *s) {
    const char *it = DE(d, s->iter, A_);
    const char *v = d->ops.var(d, s->vars.items[0]);
    if (IS(s->kind, "items")) return DF(d, "for my $kv_ (@{%s->items}) {", it);
    if (IS(s->kind, "str")) return DF(d, "for my %s (split //, %s) {", v, D0(d, s->iter));
    if (IS(s->kind, "keys")) return DF(d, "for my %s (@{%s->keys}) {", v, it);
    if (IS(s->kind, "values")) return DF(d, "for my %s (@{%s->values}) {", v, it);
    return DF(d, "for my %s (@{%s}) {", v, D0(d, s->iter));
}

static const char *break_(Dyn *d) {
    (void)d;
    return "last";
}

static const char *continue_(Dyn *d) {
    (void)d;
    return "next";
}

static void try_(Dyn *d, const IrNode *s) {
    const char *v = d->ops.var(d, s->var ? s->var : "error");
    DW(d, "try {");
    kw_in(d->w);
    d->ops.block(d, &s->body);
    kw_out(d->w);
    DW(d, "}");
    DW(d, DF(d, "catch (%s) {", v));
    kw_in(d->w);
    DW(d, DF(d, "die %s unless Mdc::is_error(%s);", v, v));
    d->ops.block(d, &s->handler);
    kw_out(d->w);
    DW(d, "}");
}

static const char *raise_(Dyn *d, const char *msg) { return DF(d, "die Mdc::Error->new(%s)", msg); }

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *obj = DE(d, target->obj, A_);
        const char *index = D0(d, target->index);
        d->ops.line(d, DF(d, "%s->set(%s, %s)", obj, index, D0(d, value)));
    } else if (target->k == IR_INDEX) {
        const char *obj = D0(d, target->obj);
        const char *index = D0(d, target->index);
        d->ops.line(d, DF(d, "Mdc::set_at(%s, %s, %s)", obj, index, D0(d, value)));
    } else {
        const char *t = D0(d, target);
        d->ops.line(d, DF(d, "%s = %s", t, D0(d, value)));
    }
}

static void aug_assign(Dyn *d, const IrNode *s) {
    const IrNode *t = s->target;
    if (t->k == IR_NAME || t->k == IR_FIELDGET) {
        if (ir_teq(t->ty, T_STR) && IS(s->op, "+")) {
            const char *target = D0(d, t);
            d->ops.line(d, DF(d, "%s .= %s", target, D0(d, s->value)));
            return;
        }
        if ((IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*")) && ir_teq(t->ty, T_INT)) {
            const char *target = D0(d, t);
            d->ops.line(d, DF(d, "%s %s= %s", target, s->op, D0(d, s->value)));
            return;
        }
    }
    dyn_base_aug_assign(d, s);
}

static const char *return_(Dyn *d, const char *v) { return v ? DF(d, "return %s", v) : "return"; }

/* ------------------------------------------------------------------------------------------------ expressions */

static const char *lit_str(Dyn *d, const char *s) {
    MdBuf out = {0};
    md_buf_putc(&out, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        if (*p == '\\' || *p == '"' || *p == '$' || *p == '@') {
            md_buf_putc(&out, '\\');
            md_buf_putc(&out, (char)*p);
        } else if (*p == '\n') md_buf_put(&out, "\\n");
        else if (*p == '\t') md_buf_put(&out, "\\t");
        else if (*p == '\r') md_buf_put(&out, "\\r");
        else if (*p < 32 || *p == 127) md_buf_printf(&out, "\\x{%x}", *p);
        else md_buf_putc(&out, (char)*p);
    }
    md_buf_putc(&out, '"');
    char *text = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return text;
}

static const char *lit_float(Dyn *d, double v) {
    if (isinf(v)) return v > 0 ? "Mdc::INF()" : "-Mdc::INF()";
    if (isnan(v)) return "Mdc::NAN()";
    return kit_repr_float(d->A, v);
}

static const char *concat(Dyn *d, const char *a, const char *b) { return DF(d, "%s . %s", a, b); }

static DEx binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    if (IS(op, "+") && ir_teq(ty, T_STR)) {
        const char *l = DE(d, left, PREC_ADD);
        return (DEx){DF(d, "%s . %s", l, DE(d, right, PREC_ADD + 1)), PREC_ADD};
    }
    if (IS(op, "*") && ir_teq(ty, T_STR)) {
        const char *l = D0(d, left);
        return (DEx){RT(d, "repeat", l, D0(d, right)), A_};
    }
    if (float_op(op) && ir_teq(ty, T_FLOAT)) {
        /* Perl's own + - * work on whole numbers as integers: `0.0 * -1.0` would be 0, not -0.0 */
        const char *l = D0(d, left);
        return (DEx){RT(d, float_op(op), l, D0(d, right)), A_};
    }
    return dyn_base_binop(d, op, left, right, ty);
}

static DEx compare(Dyn *d, const IrNode *x) {
    bool not_in = IS(x->op, "not in");
    if (IS(x->op, "in") || not_in) {
        const IrType *rt_ = x->right->ty;
        const char *s;
        if (rt_->kind == TY_DICT || rt_->kind == TY_SET) {
            const char *r = DE(d, x->right, A_);
            s = DF(d, "%s->has(%s)", r, D0(d, x->left));
        } else if (rt_->kind == TY_LIST) {
            const char *r = D0(d, x->right);
            const char *l = D0(d, x->left);
            s = DF(d, "Mdc::contains(%s, %s, %s)", r, l, desc(d, rt_->elem));
        } else {
            const char *r = D0(d, x->right);
            s = DF(d, "index(%s, %s) >= 0", r, D0(d, x->left));
            return not_in ? (DEx){DF(d, "!(%s)", s), PREC_NOT} : (DEx){s, PREC_CMP};
        }
        return not_in ? (DEx){DF(d, "!%s", s), PREC_NOT} : (DEx){s, A_};
    }
    const IrType *lt = x->left->ty;
    if ((IS(x->op, "==") || IS(x->op, "!=")) && d->ops.deep(d, lt)) {
        const char *l = D0(d, x->left);
        const char *r = D0(d, x->right);
        const char *s = DF(d, "Mdc::eq(%s, %s, %s)", l, r, desc(d, lt));
        return IS(x->op, "!=") ? (DEx){DF(d, "!%s", s), PREC_NOT} : (DEx){s, A_};
    }
    int p = PREC_CMP;
    const char *op = x->op;
    if (ir_teq(lt, T_STR)) {
        op = IS(op, "==") ? "eq" : IS(op, "!=") ? "ne" : IS(op, "<") ? "lt" : IS(op, "<=") ? "le" : IS(op, ">") ? "gt" : "ge";
    }
    const char *l = DE(d, x->left, p + 1);
    return (DEx){DF(d, "%s %s %s", l, op, DE(d, x->right, p + 1)), p};
}

static DEx fpow(Dyn *d, const char *a, const char *b) { return (DEx){DF(d, "%s ** %s", a, b), PREC_POW}; }

static const char *op_eq(Dyn *d, const IrType *t) {
    (void)d;
    return ir_teq(t, T_STR) ? "eq" : "==";
}

static const char *op_ne(Dyn *d, const IrType *t) {
    (void)d;
    return ir_teq(t, T_STR) ? "ne" : "!=";
}

static const char *is_none(Dyn *d, const char *v, bool negate) { return DF(d, "%sdefined(%s)", negate ? "" : "!", v); }
static const char *dict_get(Dyn *d, const char *dict, const char *key) { return DF(d, "%s->get(%s)", dict, key); }
static const char *list_get(Dyn *d, const char *xs, const char *i) { return DF(d, "Mdc::at(%s, %s)", xs, i); }
static const char *list_extend(Dyn *d, const char *xs, const char *ys) { return DF(d, "push(@{%s}, @{%s})", xs, ys); }

static const char *list_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    (void)ty;
    return DF(d, "[%s]", kit_join(d->A, elems, ", "));
}

static const char *set_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    IrStrs items = {0};
    md_vec_push(&items, desc(d, ty->elem));
    for (size_t i = 0; i < elems->count; ++i) md_vec_push(&items, elems->items[i]);
    const char *s = DF(d, "Mdc::Set->new(%s)", kit_join(d->A, &items, ", "));
    md_vec_free(&items);
    return s;
}

static const char *dict_lit(Dyn *d, const IrStrs *keys, const IrStrs *values, const IrType *ty) {
    IrStrs items = {0};
    md_vec_push(&items, desc(d, ty->elem));
    for (size_t i = 0; i < keys->count; ++i) md_vec_push(&items, DF(d, "%s => %s", keys->items[i], values->items[i]));
    const char *s = DF(d, "Mdc::Dict->new(%s)", kit_join(d->A, &items, ", "));
    md_vec_free(&items);
    return s;
}

static const char *error_message(Dyn *d, const char *v) { return DF(d, "%s->message", v); }

static const char *listcomp(Dyn *d, const IrNode *x) {
    const char *v = d->ops.var(d, x->var);
    const char *src;
    if (x->iter->k == IR_BUILTIN && IS(x->iter->name, "range")) src = DF(d, "@{%s}", D0(d, x->iter));
    else if (ir_teq(x->iter->ty, T_STR)) src = DF(d, "split(//, %s)", D0(d, x->iter));
    else src = DF(d, "@{%s}", D0(d, x->iter));
    if (x->cond) src = DF(d, "grep { my %s = $_; %s } %s", v, D0(d, x->cond), src);
    return DF(d, "[map { my %s = $_; %s } %s]", v, D0(d, x->elem), src);
}

static const char *length(Dyn *d, const char *v, const char *kind) {
    if (IS(kind, "str")) return DF(d, "length(%s)", v);
    if (IS(kind, "list")) return DF(d, "scalar(@{%s})", v);
    return DF(d, "%s->len", v);
}

static const char *str_of(Dyn *d, const IrNode *ex) {
    if (ir_teq(ex->ty, T_STR)) return DE(d, ex, PREC_ADD + 1);
    if (ir_teq(ex->ty, T_INT))
        return ex->k == IR_NAME || ex->k == IR_CONST || ex->k == IR_FIELDGET ? DE(d, ex, PREC_ADD + 1)
                                                                              : DF(d, "Mdc::str(%s, 'i')", D0(d, ex));
    const char *code = D0(d, ex);
    return DF(d, "Mdc::str(%s, %s)", code, desc(d, ex->ty));
}

static const char *to_str(Dyn *d, const IrNode *ex) {
    const char *code = D0(d, ex);
    return DF(d, "Mdc::str(%s, %s)", code, desc(d, ex->ty));
}

static const char *print_(Dyn *d, const IrNode *x) {
    IrStrs parts = {0};
    for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&parts, str_of(d, x->args.items[i]));
    const char *s = parts.count == 1 ? DF(d, "print(%s, \"\\n\")", parts.items[0])
                                     : DF(d, "print(join(\" \", %s), \"\\n\")", kit_join(d->A, &parts, ", "));
    md_vec_free(&parts);
    return s;
}

static const char *fmt(Dyn *d, const IrNode *ex, const char *spec) {
    if (spec && *spec) {
        const char *code = D0(d, ex);
        return DF(d, "Mdc::fixed(%s, %d)", code, atoi(spec + 1));
    }
    return !ir_teq(ex->ty, T_STR) ? str_of(d, ex) : DE(d, ex, PREC_ADD + 1);
}

static const char *to_float(Dyn *d, const char *v) { return DF(d, "(0.0 + %s)", v); }

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    IrStrs args = dyn_exprs(d, a);
    const char *a0 = args.count ? args.items[0] : NULL;
    const IrType *t0 = a->count ? a->items[0]->ty : NULL;
    DEx out;
    bool done = true;
    if (IS(n, "repr")) out = (DEx){DF(d, "Mdc::repr(%s, %s)", a0, desc(d, t0)), A_};
    else if (IS(n, "str") && !ir_teq(t0, T_STR)) out = (DEx){d->ops.to_str(d, a->items[0]), A_};
    else if (IS(n, "abs")) out = (DEx){DF(d, "abs(%s)", a0), A_};
    else if (IS(n, "int") && ir_teq(t0, T_BOOL)) out = (DEx){DF(d, "(%s ? 1 : 0)", a0), A_};
    else if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) out = (DEx){DF(d, "Mdc::%s_of(%s, %s)", n, a0, desc(d, t0->elem)), A_};
        else out = (DEx){DF(d, "Mdc::%s_of([%s], %s)", n, kit_join(d->A, &args, ", "), desc(d, x->ty)), A_};
    } else if (IS(n, "sorted")) out = (DEx){DF(d, "Mdc::sorted(%s, %s)", a0, desc(d, t0->elem)), A_};
    else if (IS(n, "sorted_by"))
        out = (DEx){DF(d, "Mdc::sorted_by(%s, %s)", kit_join(d->A, &args, ", "), desc(d, a->items[1]->ty->elem)), A_};
    else if (IS(n, "min_by") || IS(n, "max_by"))
        out = (DEx){DF(d, "Mdc::%s(%s, %s, %s)", n, a0, args.items[1], desc(d, a->items[1]->ty->elem)), A_};
    else if (IS(n, "set")) out = (DEx){DF(d, "Mdc::Set->new(%s, @{%s})", desc(d, t0->elem), a0), A_};
    else if (IS(n, "set_items")) out = (DEx){DF(d, "%s->items", DE(d, a->items[0], A_)), A_};
    else done = false;
    md_vec_free(&args);
    return done ? out : dyn_base_builtin(d, x);
}

static DEx bmethod(Dyn *d, const IrNode *x) {
    const IrNode *o = x->obj;
    const char *n = x->name;
    const IrList *a = &x->args;
    const char *O = DE(d, o, A_);
    IrStrs args = dyn_exprs(d, a);
    const char *a0 = args.count ? args.items[0] : NULL;
    const char *J = kit_join(d->A, &args, ", ");
    DEx out;
    if (IS(x->recv, "str")) {
        if (IS(n, "upper")) out = (DEx){DF(d, "uc(%s)", D0(d, o)), A_};
        else if (IS(n, "lower")) out = (DEx){DF(d, "lc(%s)", D0(d, o)), A_};
        else if (IS(n, "find")) {
            const char *obj = D0(d, o);
            out = (DEx){DF(d, "index(%s, %s)", obj, a0), A_};
        } else if (IS(n, "join")) {
            const char *obj = D0(d, o);
            out = (DEx){DF(d, "join(%s, @{%s})", obj, a0), A_};
        } else if (IS(n, "split") && !a->count) out = (DEx){DF(d, "[split(' ', %s)]", D0(d, o)), A_};
        else out = (DEx){dyn_rt_obj(d, DF(d, "str_%s", n), o, &args), A_};
    } else if (IS(x->recv, "list")) {
        const char *elem = o->ty->kind == TY_LIST ? desc(d, o->ty->elem) : "'?'";
        if (IS(n, "append")) {
            const char *obj = D0(d, o);
            out = (DEx){DF(d, "push(@{%s}, %s)", obj, a0), A_};
        } else if (IS(n, "extend")) {
            const char *obj = D0(d, o);
            out = (DEx){DF(d, "push(@{%s}, @{%s})", obj, a0), A_};
        } else if (IS(n, "clear")) out = (DEx){DF(d, "@{%s} = ()", D0(d, o)), 0};
        else if (IS(n, "reverse")) {
            const char *first = D0(d, o);
            out = (DEx){DF(d, "@{%s} = reverse(@{%s})", first, D0(d, o)), 0};
        } else if (IS(n, "sort")) out = (DEx){DF(d, "Mdc::sort_(%s, %s)", D0(d, o), elem), A_};
        else if (IS(n, "sort_by")) {
            const char *obj = D0(d, o);
            out = (DEx){DF(d, "Mdc::sort_by(%s, %s, %s)", obj, J, desc(d, a->items[0]->ty->elem)), A_};
        } else if (IS(n, "index") || IS(n, "count") || IS(n, "remove")) {
            IrStrs all = {0};
            for (size_t i = 0; i < args.count; ++i) md_vec_push(&all, args.items[i]);
            md_vec_push(&all, elem);
            out = (DEx){dyn_rt_obj(d, n, o, &all), A_};
            md_vec_free(&all);
        } else out = (DEx){dyn_rt_obj(d, n, o, &args), A_};
    } else if (IS(x->recv, "set")) {
        out = (DEx){DF(d, "%s->%s(%s)", O, n, J), A_};
    } else if (IS(n, "get")) {
        out = (DEx){DF(d, "%s->get_or(%s)", O, J), A_};
    } else {
        out = (DEx){DF(d, "%s->%s(%s)", O, n, J), A_};
    }
    md_vec_free(&args);
    return out;
}

/* ------------------------------------------------------------------------------------------------ declarations */

static void unpack_args(Dyn *d, const IrStrs *names) {
    if (names->count) DW(d, DF(d, "my (%s) = @_;", kit_join(d->A, names, ", ")));
}

static void func(Dyn *d, const IrFunc *f, const IrClass *owner) {
    dyn_doc(d, f->doc, "#");
    const char *name = owner ? d->ops.mname(d, f->name) : d->ops.fname(d, f->name);
    if (strncmp(name, "main::", 6) == 0) name += 6;
    DW(d, DF(d, "sub %s {", name));
    TVars saved = tv_save(d);
    kw_in(d->w);
    IrStrs names = {0};
    if (owner && !f->static_) md_vec_push(&names, "$self");
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&names, d->ops.var(d, f->params.items[i]->name));
    for (size_t i = 0; i < f->tparams.count; ++i) {
        const char *t = f->tparams.items[i];
        tv_set(d, t, DF(d, "$t_%s", t));
        md_vec_push(&names, DF(d, "$t_%s", t));
    }
    unpack_args(d, &names);
    md_vec_free(&names);
    d->ops.block(d, &f->body);
    kw_out(d->w);
    tv_restore(d, &saved);
    DW(d, "}");
    kw_empty(d->w);
}

static const char *desc_in_ctor(Dyn *d, const IrType *t, const IrClass *c) {
    TVars saved = tv_save(d);
    tv_clear(d);
    for (size_t i = 0; i < c->tparams.count; ++i) tv_set(d, c->tparams.items[i], DF(d, "$t_%s", c->tparams.items[i]));
    const char *s = desc(d, t);
    tv_restore(d, &saved);
    return s;
}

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
    dyn_doc(d, c->doc, "#");
    DW(d, DF(d, "package %s {", c->name));
    P(d)->in_class = true;
    TVars saved = tv_save(d);
    tv_clear(d);
    for (size_t i = 0; i < c->tparams.count; ++i)
        tv_set(d, c->tparams.items[i], DF(d, "$self->{__%s}", c->tparams.items[i]));
    kw_in(d->w);
    if (c->base) {
        DW(d, DF(d, "use parent -norequire, '%s';", c->base->name));
        kw_empty(d->w);
    }
    IrFields ctor = {0};
    dyn_ctor_order(d, c->name, &ctor);
    IrStrs order = {0};
    for (size_t i = 0; i < ctor.count; ++i) md_vec_push(&order, d->ops.var(d, ctor.items[i]->name));
    for (size_t i = 0; i < c->tparams.count; ++i) md_vec_push(&order, DF(d, "$t_%s", c->tparams.items[i]));
    md_vec_free(&ctor);
    IrStrs with_class = {0}, with_self = {0};
    md_vec_push(&with_class, "$class");
    md_vec_push(&with_self, "$self");
    for (size_t i = 0; i < order.count; ++i) {
        md_vec_push(&with_class, order.items[i]);
        md_vec_push(&with_self, order.items[i]);
    }
    DW(d, "sub new {");
    kw_in(d->w);
    unpack_args(d, &with_class);
    DW(d, "my $self = bless {}, $class;");
    DW(d, DF(d, "$self->%s::_init(%s);", c->name, kit_join(A, &order, ", ")));
    DW(d, "return $self;");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    DW(d, "sub _init {");
    kw_in(d->w);
    unpack_args(d, &with_self);
    for (size_t i = 0; i < c->tparams.count; ++i)
        DW(d, DF(d, "$self->{__%s} = $t_%s;", c->tparams.items[i], c->tparams.items[i]));
    if (c->base) {
        IrFields base_order = {0};
        dyn_ctor_order(d, c->base->name, &base_order);
        IrStrs base_args = {0};
        for (size_t i = 0; i < base_order.count; ++i) md_vec_push(&base_args, d->ops.var(d, base_order.items[i]->name));
        for (size_t i = 0; i < c->base->nargs; ++i) md_vec_push(&base_args, desc_in_ctor(d, c->base->args[i], c));
        DW(d, DF(d, "$self->%s::_init(%s);", c->base->name, kit_join(A, &base_args, ", ")));
        md_vec_free(&base_args);
        md_vec_free(&base_order);
    }
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "$self->{%s} = %s;", c->fields.items[i]->name, d->ops.var(d, c->fields.items[i]->name)));
    DynRules rules = {0};
    d->ops.rules(d, c, &rules);
    for (size_t i = 0; i < rules.count; ++i)
        DW(d, DF(d, "Mdc::raise_error(%s) if %s;", d->ops.lit_str(d, rules.items[i].msg), rules.items[i].cond));
    md_vec_free(&rules);
    if (c->post_init) d->ops.block(d, &c->post_init->body);
    DW(d, "return;");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    md_vec_free(&order);
    md_vec_free(&with_class);
    md_vec_free(&with_self);
    md_map_each(&c->methods, me) {
        IrFunc *f = me->value;
        if (!f->abstract) func(d, f, c);
    }
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!dyn_has_str(d, c->name)) {
        IrStrs parts = {0};
        md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s(", c->name)));
        for (size_t i = 0; i < fields.count; ++i) {
            md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s%s=", i == 0 ? "" : ", ", fields.items[i]->name)));
            md_vec_push(&parts, DF(d, "Mdc::repr($self->{%s}, %s)", fields.items[i]->name, desc(d, fields.items[i]->type)));
        }
        md_vec_push(&parts, d->ops.lit_str(d, ")"));
        DW(d, "sub mdc_str {");
        DW(d, "    my ($self) = @_;");
        DW(d, DF(d, "    return %s;", kit_join(A, &parts, " . ")));
        DW(d, "}");
        kw_empty(d->w);
        md_vec_free(&parts);
    }
    if (ir_is_record(c) && !md_map_has(&c->methods, "__eq__")) {
        IrStrs conds = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&conds, DF(d, "Mdc::eq($self->{%s}, $other->{%s}, %s)", fields.items[i]->name,
                                   fields.items[i]->name, desc(d, fields.items[i]->type)));
        DW(d, "sub mdc_eq {");
        DW(d, "    my ($self, $other) = @_;");
        DW(d, DF(d, "    return %s;", conds.count ? kit_join(A, &conds, " && ") : "1"));
        DW(d, "}");
        md_vec_free(&conds);
    }
    md_vec_free(&fields);
    kw_out(d->w);
    tv_restore(d, &saved);
    P(d)->in_class = false;
    DW(d, "}");
    kw_empty(d->w);
}

static void enum_(Dyn *d, const IrEnum *e) {
    DW(d, DF(d, "package %s {", e->name));
    kw_in(d->w);
    for (size_t i = 0; i < e->members.count; ++i) {
        const IrMember *mb = &e->members.items[i];
        DW(d, DF(d, "our $%s = bless { name => %s, value => %lld }, '%s';", mb->name, d->ops.lit_str(d, mb->name),
                 (long long)mb->value, e->name));
    }
    DW(d, DF(d, "sub mdc_str { return %s . $_[0]{name} }", d->ops.lit_str(d, DF(d, "%s.", e->name))));
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static void write(Dyn *d, const MdFiles *out) {
    const IrModule *m = d->m;
    DW(d, "#!/usr/bin/env perl");
    DW(d, DF(d, "# %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "# Run: perl %s.pl   (Perl 5.34+)", m->name));
    DW(d, "use strict;");
    DW(d, "use warnings;");
    DW(d, "use utf8;");
    DW(d, "use feature qw(try);");
    DW(d, "no warnings qw(experimental::try);");
    /* `use FindBin; use lib ...` is the usual way, but Fedora installs Perl without either module. */
    DW(d, "use File::Basename ();");
    DW(d, "BEGIN { unshift @INC, File::Basename::dirname(__FILE__) }");
    DW(d, "use Mdc;");
    kw_empty(d->w);
    DW(d, "binmode(STDOUT, ':encoding(UTF-8)');");
    DW(d, "binmode(STDERR, ':encoding(UTF-8)');");
    kw_empty(d->w);
    md_map_each(&m->enums, ee) enum_(d, ee->value);
    IrClassVec order = {0};
    ir_class_order(m, &order);
    for (size_t i = 0; i < order.count; ++i) cls(d, order.items[i]);
    md_vec_free(&order);
    DW(d, "package main;");
    kw_empty(d->w);
    md_map_each(&m->consts, ce) {
        IrConst *k = ce->value;
        const char *name = d->ops.const_ref(d, k->name);
        DW(d, DF(d, "use constant %s => %s;", name, D0(d, k->value)));
    }
    if (m->consts.live) kw_empty(d->w);
    dyn_native_body(d, &PACK, "#");
    md_map_each(&m->funcs, fe) {
        IrFunc *f = fe->value;
        if (!f->native) func(d, f, NULL);
    }
    DW(d, "sub main {");
    kw_in(d->w);
    d->ops.block(d, &m->main);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    DW(d, "Mdc::run(\\&main);");
    bk_file(out, DF(d, "%s.pl", m->name), kw_text(d->w));
    for (size_t i = 0; i < MD_RUNTIME_FILE_COUNT; ++i) bk_file(out, md_runtime_files[i].path, md_runtime_files[i].text);
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    d->lang = md_alloc(A, sizeof(Perl));
    memset(d->lang, 0, sizeof(Perl));
    d->indent_unit = "    ";
    d->stmt_end = ";";
    d->reserved = RESERVED;
    d->self_ref = "$self";
    d->TRUE_ = "1";
    d->FALSE_ = "0";
    d->NONE_LIT = "undef";
    d->AND = "&&";
    d->OR = "||";
    d->NOT = "!";
    d->w = kw_new(A, d->indent_unit);
    DynOps *o = &d->ops;
    o->fname = fname;
    o->var = var;
    o->mname = mname;
    o->const_ref = const_ref;
    o->rt = rt;
    o->field = field;
    o->mcall = mcall;
    o->method_call = method_call;
    o->new_ = new_;
    o->e_ = e_;
    o->static_call = static_call;
    o->enum_member = enum_member;
    o->super_call = super_call;
    o->lambda_ = lambda_;
    o->func_ref = func_ref;
    o->call_value = call_value;
    o->close = close_;
    o->if_open = if_open;
    o->elif_open = elif_open;
    o->else_open = else_open;
    o->while_open = while_open;
    o->if_then = if_then;
    o->decl = decl;
    o->for_range_open = for_range_open;
    o->loop = loop;
    o->foreach_open = foreach_open;
    o->break_ = break_;
    o->continue_ = continue_;
    o->try_ = try_;
    o->raise_ = raise_;
    o->assign = assign;
    o->aug_assign = aug_assign;
    o->return_ = return_;
    o->lit_str = lit_str;
    o->lit_float = lit_float;
    o->concat = concat;
    o->binop = binop;
    o->compare = compare;
    o->fpow = fpow;
    o->op_eq = op_eq;
    o->op_ne = op_ne;
    o->is_none = is_none;
    o->dict_get = dict_get;
    o->list_get = list_get;
    o->list_extend = list_extend;
    o->list_lit = list_lit;
    o->set_lit = set_lit;
    o->dict_lit = dict_lit;
    o->error_message = error_message;
    o->listcomp = listcomp;
    o->length = length;
    o->to_str = to_str;
    o->print_ = print_;
    o->fmt = fmt;
    o->to_float = to_float;
    o->builtin = builtin;
    o->bmethod = bmethod;
    dyn_func_names(d);
    kit_order(A, m, &d->order);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *sig(Dyn *d, const IrFunc *f) {
    return DF(d, "sub %s { my (%s) = @_; ... }", f->name, dyn_params(d, f));
}

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, sig); }

static char *available(const MdHost *host) {
    char *perl = bk_find_tool(host, (const char *const[]){"perl", NULL}, NULL);
    if (!perl) return bk_strdup("no perl on PATH (install Perl 5.34+)");
    char *version = host->capture((const char *const[]){perl, "-e", "print $]", NULL});
    free(perl);
    char *why = NULL;
    double v = version ? strtod(version, NULL) : 0;
    if (v < 5.034) {
        char buf[160];
        snprintf(buf, sizeof buf, "Perl %s is too old (needs 5.34+ for try/catch)", version ? version : "");
        why = bk_strdup(buf);
    }
    free(version);
    return why;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *perl = bk_find_tool(host, (const char *const[]){"perl", NULL}, NULL);
    const char *tool = bk_keep(perl ? perl : "perl");
    free(perl);
    return (MdRunCommands){NULL, NULL, bk_argv(tool, bk_keepf("%s/%s.pl", out_dir, project), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", NULL};
static const char *const TAGS[] = {"pl", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "perl", "Perl", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "#", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
