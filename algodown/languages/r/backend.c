/* Algodown core -> R 4.1+ (base R only): a port of the reference compiler's languages/r/backend.py.
 *
 * `int` is a whole double, exact past 2^53 through the runtime's `mdc_big` (int `+ - *` are written `mdc_add(a, b)`
 * and friends, which stay on plain doubles while the result fits); `float` a double; strings R strings (lengths and
 * indexes count code points); lists, dicts and sets runtime containers (environments, so they are shared by
 * reference like Python's); `None` is NULL. Classes are S3: an object is an environment with a class vector
 * (`c("Square", "Shape", "mdc_obj")`), a method `area` is the generic `area()` and the function `area.Square`,
 * and a constructor is the function `Square()`. Errors are R conditions: `stop()` and `tryCatch()`.
 *
 * A double doesn't remember whether it is 3 or 3.0, so the generated code passes a type descriptor (`"Lf"` is
 * list[float]) to the runtime wherever printing, comparing or sorting depends on it. Generic classes keep the
 * descriptors of their type arguments (`self$mdc_t_T`), generic functions get them as extra arguments.
 *
 * R evaluates arguments lazily; every function forces its parameters first, so arguments are evaluated once, left
 * to right, before the body runs, as in Python. */
#include "../../core/dynamic.h"

#include <float.h>
#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const NAMES[][2] = {
    {"__add__", "mdc_op_add"}, {"__sub__", "mdc_op_sub"}, {"__mul__", "mdc_op_mul"}, {"__truediv__", "mdc_op_div"},
    {"__lt__", "mdc_op_lt"}, {"__le__", "mdc_op_le"}, {"__gt__", "mdc_op_gt"}, {"__ge__", "mdc_op_ge"},
    {"__eq__", "mdc_op_eq"}, {"__str__", "mdc_show"}};

/* keywords; base R functions the generated code calls (a user function of that name would hide them), and the
 * generated program's own names */
static const char *const RESERVED[] = {
    "if", "else", "repeat", "while", "function", "for", "next", "break", "TRUE", "FALSE", "NULL", "Inf", "NaN", "NA",
    "NA_integer_", "NA_real_", "NA_character_", "NA_complex_", "in",
    "T", "F", "c", "cat", "paste", "paste0", "force", "return", "invisible", "is.null", "identical", "toupper",
    "tolower", "startsWith", "endsWith", "grepl", "conditionMessage", "tryCatch", "list", "local", "sys.source",
    "file.path", "dirname", "sub", "gsub", "grep", "commandArgs", "new.env", "ls", "get", "assign", "globalenv",
    "baseenv", "length", "nchar", "UseMethod", "source", "Recall", "quit", "stop", "main", "self", NULL};

static const char *mapped_name(const char *name) {
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    return NULL;
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i)
        if (md_ends_with(dests->items[i], ".R") || md_ends_with(dests->items[i], ".r"))
            md_vec_push(out, md_format(A, "source(file.path(mdc_here, \"%s\"))", dests->items[i]));
}

static const KitPack PACK = {"r", false, glue};

typedef struct {
    IrStrs tv_names, tv_codes;  /* type variable -> R expression of its descriptor (later entries win) */
} R;

#define RS(d) ((R *)(d)->lang)

typedef struct {
    IrStrs names, codes;
} TVars;

static TVars tv_save(Dyn *d) {
    TVars t = {0};
    for (size_t i = 0; i < RS(d)->tv_names.count; ++i) {
        md_vec_push(&t.names, RS(d)->tv_names.items[i]);
        md_vec_push(&t.codes, RS(d)->tv_codes.items[i]);
    }
    return t;
}

static void tv_restore(Dyn *d, TVars *t) {
    md_vec_free(&RS(d)->tv_names);
    md_vec_free(&RS(d)->tv_codes);
    RS(d)->tv_names = t->names;
    RS(d)->tv_codes = t->codes;
}

static void tv_clear(Dyn *d) {
    RS(d)->tv_names.count = 0;
    RS(d)->tv_codes.count = 0;
}

static void tv_set(Dyn *d, const char *name, const char *code) {
    md_vec_push(&RS(d)->tv_names, name);
    md_vec_push(&RS(d)->tv_codes, code);
}

static const char *tv_get(Dyn *d, const char *name) {
    for (size_t i = RS(d)->tv_names.count; i-- > 0;)
        if (IS(RS(d)->tv_names.items[i], name)) return RS(d)->tv_codes.items[i];
    return "\"?\"";
}

/* re.fullmatch(r'"(?:[^"\\]|\\.)*"', s) */
static bool str_lit(const char *s) {
    if (*s != '"') return false;
    const char *p = s + 1;
    while (*p && *p != '"') {
        if (*p == '\\') {
            if (!p[1]) return false;
            p += 2;
        } else {
            ++p;
        }
    }
    return *p == '"' && p[1] == '\0';
}

/* paste0(...) of the parts, adjacent string literals joined into one. */
static const char *paste0(Dyn *d, const IrStrs *parts) {
    IrStrs out = {0};
    for (size_t i = 0; i < parts->count; ++i) {
        const char *p = parts->items[i];
        if (out.count && str_lit(p) && str_lit(out.items[out.count - 1])) {
            const char *last = out.items[out.count - 1];
            out.items[out.count - 1] = DF(d, "%.*s%s", (int)(strlen(last) - 1), last, p + 1);
        } else {
            md_vec_push(&out, p);
        }
    }
    IrStrs kept = {0};
    for (size_t i = 0; i < out.count; ++i)
        if (!IS(out.items[i], "\"\"")) md_vec_push(&kept, out.items[i]);
    if (!kept.count) md_vec_push(&kept, "\"\"");
    const char *s = kept.count == 1 && str_lit(kept.items[0]) ? kept.items[0] : DF(d, "paste0(%s)", kit_join(d->A, &kept, ", "));
    md_vec_free(&out);
    md_vec_free(&kept);
    return s;
}

/* ------------------------------------------------------------------------------------------------ names */

static const char *ident(Dyn *d, const char *name) {
    if (name[0] == '_') return DF(d, ".%s", name);   /* R names can't start with _; .x is a plain (hidden) name */
    if (strlen(name) >= 4 && md_lower(name[0]) == 'm' && md_lower(name[1]) == 'd' && md_lower(name[2]) == 'c' && name[3] == '_')
        return DF(d, "u_%s", name);                  /* the runtime's prefix */
    return dyn_reserved(d, name) ? DF(d, "%s_", name) : name;
}

static bool clash_with_methods(Dyn *d) {
    (void)d;
    return true;                                     /* a method `area` is the generic function area() */
}

static const char *mname(Dyn *d, const char *name) {
    const char *n = mapped_name(name);
    return n ? n : d->ops.ident(d, name);
}

/* ------------------------------------------------------------------------------------------------ descriptors */

typedef struct {
    MdBuf lit;
    IrStrs out;
} DescParts;

static void desc_flush(Dyn *d, DescParts *p) {
    if (p->lit.length) {
        md_vec_push(&p->out, DF(d, "\"%.*s\"", (int)p->lit.length, p->lit.data));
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

/* The descriptor of `t` as an R expression ("Lf", or paste0("L", self$mdc_t_T) inside a generic class). */
static const char *desc(Dyn *d, const IrType *t) {
    DescParts p = {0};
    desc_go(d, t, &p);
    desc_flush(d, &p);
    md_buf_free(&p.lit);
    const char *s = p.out.count > 1 ? DF(d, "paste0(%s)", kit_join(d->A, &p.out, ", ")) : p.out.items[0];
    md_vec_free(&p.out);
    return s;
}

static void push_targs(Dyn *d, const IrTypes *targs, IrStrs *out) {
    for (size_t i = 0; i < targs->count; ++i) md_vec_push(out, desc(d, targs->items[i]));
}

static const char *desc_in_ctor(Dyn *d, const IrType *t, const IrClass *c) {
    TVars saved = tv_save(d);
    tv_clear(d);
    for (size_t i = 0; i < c->tparams.count; ++i) tv_set(d, c->tparams.items[i], DF(d, "mdc_t_%s", c->tparams.items[i]));
    const char *s = desc(d, t);
    tv_restore(d, &saved);
    return s;
}

/* ------------------------------------------------------------------------------------------------ declarations */

static const char *const_ref(Dyn *d, const char *name) { return d->ops.ident(d, name); }

static void doc(Dyn *d, const char *text, int line, const char *what) {
    if (line) DW(d, DF(d, "# %s:%d%s", d->spec, line, what && *what ? DF(d, ": %s", what) : ""));
    dyn_doc(d, text, "#");
}

static void generics(Dyn *d, IrStrs *names) {
    md_map_each(&d->m->classes, ce) {
        const IrClass *c = ce->value;
        md_map_each(&c->methods, me) {
            const IrFunc *f = me->value;
            const char *n = d->ops.mname(d, f->name);
            bool seen = false;
            for (size_t i = 0; i < names->count; ++i)
                if (IS(names->items[i], n)) seen = true;
            if (!f->static_ && !mapped_name(f->name) && !seen) md_vec_push(names, n);
        }
    }
}

static void enum_(Dyn *d, const IrEnum *e) {
    doc(d, e->doc, e->line, DF(d, "enum %s", e->name));
    DW(d, DF(d, "%s <- list(", e->name));
    kw_in(d->w);
    for (size_t i = 0; i < e->members.count; ++i) {
        const IrMember *mb = &e->members.items[i];
        DW(d, DF(d, "%s = mdc_enum_member(\"%s\", %s, %s)%s", d->ops.ident(d, mb->name), e->name,
                 d->ops.lit_str(d, mb->name), d->ops.lit_int(d, mb->value), i < e->members.count - 1 ? "," : ""));
    }
    kw_out(d->w);
    DW(d, ")");
    DW(d, DF(d, "mdc_show.%s <- function(self) paste0(\"%s.\", self$name)", e->name, e->name));
    kw_empty(d->w);
}

/* R passes arguments as promises; evaluate them now, left to right, like Python. */
static void force_params(Dyn *d, const IrStrs *names) {
    if (!names->count) return;
    IrStrs parts = {0};
    for (size_t i = 0; i < names->count; ++i) md_vec_push(&parts, DF(d, "force(%s)", names->items[i]));
    DW(d, kit_join(d->A, &parts, "; "));
    md_vec_free(&parts);
}

static void func(Dyn *d, const IrFunc *f, const IrClass *owner) {
    const char *name = !owner ? d->ops.fname(d, f->name)
                     : f->static_ ? DF(d, "%s_%s", owner->name, d->ops.ident(d, f->name))
                     : DF(d, "%s.%s", d->ops.mname(d, f->name), owner->name);
    doc(d, f->doc, f->line, NULL);
    TVars saved = tv_save(d);
    IrStrs params = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&params, d->ops.var(d, f->params.items[i]->name));
    for (size_t i = 0; i < f->tparams.count; ++i) {
        const char *t = f->tparams.items[i];
        tv_set(d, t, DF(d, "mdc_t_%s", t));
        md_vec_push(&params, DF(d, "mdc_t_%s", t));
    }
    IrStrs all = {0};
    if (owner && !f->static_) md_vec_push(&all, "self");
    for (size_t i = 0; i < params.count; ++i) md_vec_push(&all, params.items[i]);
    DW(d, DF(d, "%s <- function(%s) {", name, kit_join(d->A, &all, ", ")));
    kw_in(d->w);
    force_params(d, &params);
    d->ops.block(d, &f->body);
    kw_out(d->w);
    tv_restore(d, &saved);
    DW(d, "}");
    kw_empty(d->w);
    md_vec_free(&params);
    md_vec_free(&all);
}

static void chain(Dyn *d, const IrClass *c, IrStrs *out) {
    for (const IrClass *x = c; x; x = x->base ? md_map_get(&d->m->classes, x->base->name) : NULL) md_vec_push(out, x->name);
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
    TVars saved = tv_save(d);
    IrFields ctor = {0};
    dyn_ctor_order(d, c->name, &ctor);
    IrStrs order = {0};
    for (size_t i = 0; i < ctor.count; ++i) md_vec_push(&order, d->ops.var(d, ctor.items[i]->name));
    for (size_t i = 0; i < c->tparams.count; ++i) md_vec_push(&order, DF(d, "mdc_t_%s", c->tparams.items[i]));
    md_vec_free(&ctor);
    IrStrs classes = {0};
    chain(d, c, &classes);
    if (ir_is_record(c)) md_vec_push(&classes, "mdc_record");
    for (size_t i = 0; i < classes.count; ++i) classes.items[i] = d->ops.lit_str(d, classes.items[i]);
    doc(d, c->doc, c->line, DF(d, "%s %s", ir_is_record(c) ? "record" : "class", c->name));
    IrStrs with_self = {0};
    md_vec_push(&with_self, "self");
    for (size_t i = 0; i < order.count; ++i) md_vec_push(&with_self, order.items[i]);
    DW(d, DF(d, "%s <- function(%s) {", c->name, kit_join(A, &order, ", ")));
    kw_in(d->w);
    force_params(d, &order);
    DW(d, DF(d, "self <- mdc_object(c(%s))", kit_join(A, &classes, ", ")));
    DW(d, DF(d, "%s_init(%s)", c->name, kit_join(A, &with_self, ", ")));
    DW(d, "self");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    tv_clear(d);
    for (size_t i = 0; i < c->tparams.count; ++i)
        tv_set(d, c->tparams.items[i], DF(d, "self$mdc_t_%s", c->tparams.items[i]));
    DW(d, DF(d, "%s_init <- function(%s) {", c->name, kit_join(A, &with_self, ", ")));
    kw_in(d->w);
    for (size_t i = 0; i < c->tparams.count; ++i)
        DW(d, DF(d, "self$mdc_t_%s <- mdc_t_%s", c->tparams.items[i], c->tparams.items[i]));
    if (c->base) {
        IrFields base_order = {0};
        dyn_ctor_order(d, c->base->name, &base_order);
        IrStrs base_args = {0};
        md_vec_push(&base_args, "self");
        for (size_t i = 0; i < base_order.count; ++i) md_vec_push(&base_args, d->ops.var(d, base_order.items[i]->name));
        for (size_t i = 0; i < c->base->nargs; ++i) md_vec_push(&base_args, desc_in_ctor(d, c->base->args[i], c));
        DW(d, DF(d, "%s_init(%s)", c->base->name, kit_join(A, &base_args, ", ")));
        md_vec_free(&base_args);
        md_vec_free(&base_order);
    }
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "self$%s <- %s", d->ops.ident(d, c->fields.items[i]->name), d->ops.var(d, c->fields.items[i]->name)));
    DynRules rules = {0};
    d->ops.rules(d, c, &rules);
    for (size_t i = 0; i < rules.count; ++i)
        DW(d, DF(d, "if (%s) mdc_raise_error(%s)", rules.items[i].cond, d->ops.lit_str(d, rules.items[i].msg)));
    md_vec_free(&rules);
    if (c->post_init) d->ops.block(d, &c->post_init->body);
    DW(d, "invisible(self)");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (!f->abstract) func(d, f, c);
    }
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!dyn_has_str(d, c->name)) {
        IrStrs parts = {0};
        md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s(", c->name)));
        for (size_t i = 0; i < fields.count; ++i) {
            const IrField *f = fields.items[i];
            md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s%s=", i == 0 ? "" : ", ", f->name)));
            md_vec_push(&parts, DF(d, "mdc_repr(self$%s, %s)", d->ops.ident(d, f->name), desc(d, f->type)));
        }
        md_vec_push(&parts, d->ops.lit_str(d, ")"));
        DW(d, DF(d, "mdc_show.%s <- function(self) %s", c->name, paste0(d, &parts)));
        kw_empty(d->w);
        md_vec_free(&parts);
    }
    if (ir_is_record(c) && !md_map_has(&c->methods, "__eq__")) {
        IrStrs conds = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            const IrField *f = fields.items[i];
            const char *n = d->ops.ident(d, f->name);
            md_vec_push(&conds, DF(d, "mdc_eq(self$%s, other$%s, %s)", n, n, desc(d, f->type)));
        }
        DW(d, DF(d, "mdc_op_eq.%s <- function(self, other) %s", c->name, conds.count ? kit_join(A, &conds, " && ") : "TRUE"));
        kw_empty(d->w);
        md_vec_free(&conds);
    }
    md_vec_free(&fields);
    md_vec_free(&order);
    md_vec_free(&with_self);
    md_vec_free(&classes);
    tv_restore(d, &saved);
}

/* ------------------------------------------------------------------------------------------------ calls */

static const char *rt(Dyn *d, const char *fn, const IrStrs *args) { return DF(d, "mdc_%s(%s)", fn, kit_join(d->A, args, ", ")); }

static const char *field(Dyn *d, const char *obj, const char *name) { return DF(d, "%s$%s", obj, d->ops.ident(d, name)); }

static DEx method_call(Dyn *d, const IrNode *x) {
    IrStrs args = {0};
    md_vec_push(&args, D0(d, x->obj));
    for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&args, D0(d, x->args.items[i]));
    push_targs(d, &x->targs, &args);
    const char *s = DF(d, "%s(%s)", d->ops.mname(d, x->method), kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return (DEx){s, A_};
}

static const char *static_call(Dyn *d, const char *cls, const char *meth, const IrStrs *args) {
    return DF(d, "%s_%s(%s)", cls, meth, kit_join(d->A, args, ", "));
}

static const char *enum_member(Dyn *d, const char *enum_, const char *member) {
    return DF(d, "%s$%s", enum_, d->ops.ident(d, member));
}

static const char *super_call(Dyn *d, const IrNode *x) {
    IrClass *owner_c = NULL;
    const char *owner = ir_find_method(d->m, x->base, x->method, &owner_c, NULL) ? owner_c->name : x->base;
    IrStrs args = {0};
    md_vec_push(&args, "self");
    for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&args, D0(d, x->args.items[i]));
    const char *s = DF(d, "%s.%s(%s)", d->ops.mname(d, x->method), owner, kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return s;
}

static const char *lambda_(Dyn *d, const IrStrs *params, const char *body, const IrNode *x) {
    (void)x;
    return DF(d, "function(%s) %s", kit_join(d->A, params, ", "), body);
}

static const char *func_ref(Dyn *d, const char *name, const IrNode *x) {
    (void)d;
    (void)x;
    return name;
}

static const char *call_value(Dyn *d, const char *f, const IrStrs *args) {
    return DF(d, "%s(%s)", f, kit_join(d->A, args, ", "));
}

static DEx e_(Dyn *d, const IrNode *x) {
    switch (x->k) {
    case IR_NEW: {
        IrList fields = {0};
        dyn_new_args(d, x, &fields);
        IrStrs args = dyn_exprs(d, &fields);
        push_targs(d, &x->targs, &args);
        const char *s = DF(d, "%s(%s)", x->cls, kit_join(d->A, &args, ", "));
        md_vec_free(&fields);
        md_vec_free(&args);
        return (DEx){s, A_};
    }
    case IR_CALL: {
        IrStrs args = dyn_exprs(d, &x->args);
        push_targs(d, &x->targs, &args);
        const char *s = DF(d, "%s(%s)", d->ops.fname(d, x->func), kit_join(d->A, &args, ", "));
        md_vec_free(&args);
        return (DEx){s, A_};
    }
    case IR_STATICCALL: {
        IrStrs args = dyn_exprs(d, &x->args);
        const char *s = d->ops.static_call(d, x->cls, d->ops.ident(d, x->method), &args);
        md_vec_free(&args);
        return (DEx){s, A_};
    }
    case IR_IFEXP: {
        const char *c = D0(d, x->cond);
        const char *a = D0(d, x->then_x);
        return (DEx){DF(d, "(if (%s) %s else %s)", c, a, D0(d, x->else_x)), A_};
    }
    case IR_ISNONE: {
        const char *v = D0(d, x->operand);
        return x->negate ? (DEx){DF(d, "!is.null(%s)", v), PREC_NOT} : (DEx){DF(d, "is.null(%s)", v), A_};
    }
    case IR_NEG:
        if (ir_teq(x->ty, T_INT)) return (DEx){DF(d, "mdc_neg(%s)", D0(d, x->operand)), A_};
        break;
    case IR_INDEX: {
        const char *obj = D0(d, x->obj);
        const char *index = D0(d, x->index);
        const char *fn = IS(x->recv, "dict") ? "mdc_dict_get" : IS(x->recv, "str") ? "mdc_char_at" : "mdc_at";
        return (DEx){DF(d, "%s(%s, %s)", fn, obj, index), A_};
    }
    default: break;
    }
    return dyn_base_e_(d, x);
}

/* ------------------------------------------------------------------------------------------------ statements */

static void close_(Dyn *d) { DW(d, "}"); }
static const char *if_open(Dyn *d, const char *c) { return DF(d, "if (%s) {", c); }
static const char *elif_open(Dyn *d, const char *c) { return DF(d, "} else if (%s) {", c); }
static const char *else_open(Dyn *d) {
    (void)d;
    return "} else {";
}
static const char *while_open(Dyn *d, const char *c) { return DF(d, "while (%s) {", c); }

static const char *decl(Dyn *d, const char *name, const char *value, const IrNode *s) {
    (void)s;
    return DF(d, "%s <- %s", d->ops.var(d, name), value);
}

static const char *for_range_open(Dyn *d, const IrNode *s) {
    const char *v = d->ops.var(d, s->var);
    IrStrs args = {0};
    md_vec_push(&args, D0(d, s->start));
    md_vec_push(&args, D0(d, s->stop));
    if (!(s->has_step_const && s->step_const == 1)) md_vec_push(&args, D0(d, s->step));
    const char *out = DF(d, "for (%s in mdc_range(%s)) {", v, kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return out;
}

static void loop(Dyn *d, const char *head, const IrList *body, const IrNode *s) {
    DW(d, head);
    kw_in(d->w);
    if (s && s->k == IR_FOREACH && IS(s->kind, "items")) {
        DW(d, DF(d, "%s <- kv_[[1]]", d->ops.var(d, s->vars.items[0])));
        DW(d, DF(d, "%s <- kv_[[2]]", d->ops.var(d, s->vars.items[1])));
    }
    d->ops.block(d, body);
    kw_out(d->w);
    DW(d, "}");
}

static const char *foreach_open(Dyn *d, const IrNode *s) {
    const char *it = D0(d, s->iter);
    const char *v = d->ops.var(d, s->vars.items[0]);
    if (IS(s->kind, "items")) return DF(d, "for (kv_ in mdc_pairs_of(%s)) {", it);
    if (IS(s->kind, "str")) return DF(d, "for (%s in mdc_chars(%s)) {", v, it);
    if (IS(s->kind, "keys")) return DF(d, "for (%s in mdc_keys_of(%s)) {", v, it);
    if (IS(s->kind, "values")) return DF(d, "for (%s in mdc_values_of(%s)) {", v, it);
    return DF(d, "for (%s in mdc_items(%s)) {", v, it);
}

static const char *break_(Dyn *d) {
    (void)d;
    return "break";
}

static const char *continue_(Dyn *d) {
    (void)d;
    return "next";
}

static const char *return_(Dyn *d, const char *v) { return v ? DF(d, "return(%s)", v) : "return(invisible(NULL))"; }

static const char *raise_(Dyn *d, const char *msg) { return DF(d, "mdc_raise_error(%s)", msg); }

static void try_(Dyn *d, const IrNode *s) {
    const char *err = d->ops.fresh(d, "err");
    DW(d, DF(d, "%s <- tryCatch({", err));
    kw_in(d->w);
    d->ops.block(d, &s->body);
    DW(d, "NULL");
    kw_out(d->w);
    DW(d, "}, mdc_error = function(e) e)");
    DW(d, DF(d, "if (!is.null(%s)) {", err));
    kw_in(d->w);
    if (s->var) DW(d, DF(d, "%s <- %s", d->ops.var(d, s->var), err));
    d->ops.block(d, &s->handler);
    kw_out(d->w);
    DW(d, "}");
}

static bool rooted(const IrNode *x) {
    while (x->k == IR_FIELDGET || x->k == IR_UNWRAP || x->k == IR_UPCAST) x = x->k == IR_FIELDGET ? x->obj : x->operand;
    return x->k == IR_NAME;
}

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX) {
        const char *obj = D0(d, target->obj);
        const char *index = D0(d, target->index);
        const char *fn = IS(target->recv, "dict") ? "mdc_dict_set" : "mdc_set_at";
        d->ops.line(d, DF(d, "%s(%s, %s, %s)", fn, obj, index, D0(d, value)));
    } else if (target->k == IR_FIELDGET && !rooted(target->obj)) {
        const char *obj = d->ops.fresh(d, "obj");   /* R assigns to a field of a variable, not of a call's value */
        d->ops.line(d, DF(d, "%s <- %s", obj, D0(d, target->obj)));
        d->ops.line(d, DF(d, "%s$%s <- %s", obj, d->ops.ident(d, target->name), D0(d, value)));
    } else {
        const char *t = D0(d, target);
        d->ops.line(d, DF(d, "%s <- %s", t, D0(d, value)));
    }
}

/* ------------------------------------------------------------------------------------------------ expressions */

static const char *lit_int(Dyn *d, int64_t v) {
    const int64_t two53 = (int64_t)1 << 53;
    bool small = v > -two53 && v < two53;
    return small ? DF(d, "%lld", (long long)v) : DF(d, "mdc_big(\"%lld\")", (long long)v);
}

/* Python's float.hex() */
static const char *float_hex(Dyn *d, double x) {
    if (x == 0) return signbit(x) ? "-0x0.0p+0" : "0x0.0p+0";
    int e;
    double m = frexp(fabs(x), &e);
    int shift = 1 - (DBL_MIN_EXP - e > 0 ? DBL_MIN_EXP - e : 0);
    m = ldexp(m, shift);
    e -= shift;
    static const char HEX[] = "0123456789abcdef";
    char s[32];
    int si = 0;
    s[si++] = HEX[(int)m];
    m -= (int)m;
    s[si++] = '.';
    for (int i = 0; i < 13; ++i) {
        m *= 16.0;
        s[si++] = HEX[(int)m];
        m -= (int)m;
    }
    s[si] = '\0';
    char esign = e < 0 ? '-' : '+';
    if (e < 0) e = -e;
    return DF(d, "%s0x%sp%c%d", x < 0 ? "-" : "", s, esign, e);
}

static const char *lit_float(Dyn *d, double v) {
    if (isinf(v)) return v > 0 ? "Inf" : "-Inf";
    if (isnan(v)) return "NaN";
    const char *r = kit_repr_float(d->A, v);
    const char *epos = strchr(r, 'e');
    size_t mlen = epos ? (size_t)(epos - r) : strlen(r);
    int exp = epos ? atoi(epos + 1) : 0;
    const char *mant = r[0] == '-' ? r + 1 : r;
    size_t mant_len = mlen - (size_t)(mant - r);
    const char *dot = memchr(mant, '.', mant_len);
    size_t whole_len = dot ? (size_t)(dot - mant) : mant_len;
    size_t frac_len = dot ? mant_len - whole_len - 1 : 0;
    MdBuf digits = {0};
    md_buf_put(&digits, "");
    bool leading = true;
    for (size_t i = 0; i < mant_len; ++i) {
        if (mant[i] == '.') continue;
        if (leading && mant[i] == '0') continue;
        leading = false;
        md_buf_putc(&digits, mant[i]);
    }
    size_t ndigits = digits.length;
    md_buf_free(&digits);
    long shift = (long)exp - (long)frac_len;
    if (ndigits <= 15 && labs(shift) <= 22) return r;   /* R reads it exactly: one rounding of an exact integer */
    if (v != 0 && fabs(v) < 2.2250738585072014e-308) return DF(d, "(%s * 0x1p-100)", float_hex(d, v * ldexp(1.0, 100)));
    return float_hex(d, v);                              /* R's decimal reader isn't exact for long ones; hex is */
}

static const char *lit_str(Dyn *d, const char *s) {
    MdBuf out = {0};
    md_buf_putc(&out, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        unsigned c = *p;
        if (c == '\\' || c == '"') {
            md_buf_putc(&out, '\\');
            md_buf_putc(&out, (char)c);
            ++p;
        } else if (c == '\n') {
            md_buf_put(&out, "\\n");
            ++p;
        } else if (c == '\t') {
            md_buf_put(&out, "\\t");
            ++p;
        } else if (c == '\r') {
            md_buf_put(&out, "\\r");
            ++p;
        } else if (c < 32 || c == 127) {
            md_buf_printf(&out, "\\x%02x", c);
            ++p;
        } else if (c < 128) {
            md_buf_putc(&out, (char)c);
            ++p;
        } else {
            /* decode one UTF-8 character */
            unsigned cp;
            int n;
            if (c >= 0xF0) cp = c & 0x07, n = 3;
            else if (c >= 0xE0) cp = c & 0x0F, n = 2;
            else cp = c & 0x1F, n = 1;
            ++p;
            for (int i = 0; i < n && *p; ++i, ++p) cp = (cp << 6) | (*p & 0x3F);
            if (cp > 0xFFFF) md_buf_printf(&out, "\\U{%x}", cp);
            else md_buf_printf(&out, "\\u{%04x}", cp);
        }
    }
    md_buf_putc(&out, '"');
    char *text = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return text;
}

static const char *concat(Dyn *d, const char *a, const char *b) { return DF(d, "paste0(%s, %s)", a, b); }

static void str_parts(Dyn *d, const IrNode *x, IrStrs *out) {
    if (x->k == IR_BINOP && IS(x->op, "+") && ir_teq(x->ty, T_STR)) {
        str_parts(d, x->left, out);
        str_parts(d, x->right, out);
        return;
    }
    md_vec_push(out, D0(d, x));
}

static DEx binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    if (ir_teq(ty, T_INT) && (IS(op, "+") || IS(op, "-") || IS(op, "*"))) {
        const char *fn = IS(op, "+") ? "mdc_add" : IS(op, "-") ? "mdc_sub" : "mdc_mul";
        const char *l = D0(d, left);
        return (DEx){DF(d, "%s(%s, %s)", fn, l, D0(d, right)), A_};
    }
    if (IS(op, "+") && ir_teq(ty, T_STR)) {
        IrStrs parts = {0};
        str_parts(d, left, &parts);
        str_parts(d, right, &parts);
        const char *s = paste0(d, &parts);
        md_vec_free(&parts);
        return (DEx){s, A_};
    }
    return dyn_base_binop(d, op, left, right, ty);
}

static DEx fpow(Dyn *d, const char *a, const char *b) { return (DEx){DF(d, "%s^%s", a, b), PREC_POW}; }

static bool is_float(const IrType *t) { return t && t->kind == TY_PRIM && strcmp(t->name, "float") == 0; }

static DEx compare(Dyn *d, const IrNode *x) {
    bool not_in = IS(x->op, "not in");
    if (IS(x->op, "in") || not_in) {
        const IrType *rt_ = x->right->ty;
        const char *s;
        if (rt_->kind == TY_DICT) {
            const char *r = D0(d, x->right);
            s = DF(d, "mdc_dict_has(%s, %s)", r, D0(d, x->left));
        } else if (rt_->kind == TY_SET) {
            const char *r = D0(d, x->right);
            s = DF(d, "mdc_set_has(%s, %s)", r, D0(d, x->left));
        } else if (rt_->kind == TY_LIST) {
            const char *r = D0(d, x->right);
            const char *l = D0(d, x->left);
            s = DF(d, "mdc_contains(%s, %s, %s)", r, l, desc(d, rt_->elem));
        } else {
            const char *l = D0(d, x->left);
            s = DF(d, "grepl(%s, %s, fixed = TRUE)", l, D0(d, x->right));
        }
        return not_in ? (DEx){DF(d, "!%s", s), PREC_NOT} : (DEx){s, A_};
    }
    const IrType *lt = x->left->ty;
    if (IS(x->op, "==") || IS(x->op, "!=")) {
        const char *s = NULL;
        if (d->ops.deep(d, lt)) {
            const char *l = D0(d, x->left);
            const char *r = D0(d, x->right);
            s = DF(d, "mdc_eq(%s, %s, %s)", l, r, desc(d, lt));
        } else if (lt->kind == TY_NAMED) {
            const char *l = D0(d, x->left);
            s = DF(d, "identical(%s, %s)", l, D0(d, x->right));
        }
        if (s) return IS(x->op, "!=") ? (DEx){DF(d, "!%s", s), PREC_NOT} : (DEx){s, A_};
    }
    bool ordering = IS(x->op, "<") || IS(x->op, "<=") || IS(x->op, ">") || IS(x->op, ">=");
    if ((ordering || IS(x->op, "==") || IS(x->op, "!=")) && (is_float(lt) || is_float(x->right->ty))) {
        /* A comparison with NaN is NA in R, which `if` and printing reject; Python says False (True for !=). */
        const char *l = D0(d, x->left);
        const char *s = DF(d, "isTRUE(%s %s %s)", l, IS(x->op, "!=") ? "==" : x->op, D0(d, x->right));
        return IS(x->op, "!=") ? (DEx){DF(d, "!%s", s), PREC_NOT} : (DEx){s, A_};
    }
    int p = PREC_CMP;
    const char *l = DE(d, x->left, p + 1);
    return (DEx){DF(d, "%s %s %s", l, x->op, DE(d, x->right, p + 1)), p};
}

static const char *is_none(Dyn *d, const char *v, bool negate) { return DF(d, negate ? "!is.null(%s)" : "is.null(%s)", v); }

static const char *list_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    (void)ty;
    return DF(d, "mdc_list(%s)", kit_join(d->A, elems, ", "));
}

static const char *set_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    (void)ty;
    return DF(d, "mdc_set(%s)", kit_join(d->A, elems, ", "));
}

static const char *dict_lit(Dyn *d, const IrStrs *keys, const IrStrs *values, const IrType *ty) {
    (void)ty;
    IrStrs pairs = {0};
    for (size_t i = 0; i < keys->count; ++i) md_vec_push(&pairs, DF(d, "%s, %s", keys->items[i], values->items[i]));
    const char *s = DF(d, "mdc_dict(%s)", kit_join(d->A, &pairs, ", "));
    md_vec_free(&pairs);
    return s;
}

static const char *list_extend(Dyn *d, const char *xs, const char *ys) { return DF(d, "mdc_extend(%s, %s)", xs, ys); }
static const char *error_message(Dyn *d, const char *v) { return DF(d, "conditionMessage(%s)", v); }

static const char *listcomp(Dyn *d, const IrNode *x) {
    const char *v = d->ops.var(d, x->var);
    const char *src;
    if (x->iter->k == IR_BUILTIN && IS(x->iter->name, "range")) {
        IrStrs args = dyn_exprs(d, &x->iter->args);
        src = DF(d, "mdc_range(%s)", kit_join(d->A, &args, ", "));
        md_vec_free(&args);
    } else if (ir_teq(x->iter->ty, T_STR)) {
        src = DF(d, "mdc_chars(%s)", D0(d, x->iter));
    } else {
        src = DF(d, "mdc_items(%s)", D0(d, x->iter));
    }
    IrStrs args = {0};
    md_vec_push(&args, src);
    md_vec_push(&args, DF(d, "function(%s) %s", v, D0(d, x->elem)));
    if (x->cond) md_vec_push(&args, DF(d, "function(%s) %s", v, D0(d, x->cond)));
    const char *s = DF(d, "mdc_comp(%s)", kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return s;
}

static const char *length(Dyn *d, const char *v, const char *kind) {
    return IS(kind, "str") ? DF(d, "mdc_str_len(%s)", v) : DF(d, "mdc_len(%s)", v);
}

static const char *str_of(Dyn *d, const IrNode *ex) {
    if (ir_teq(ex->ty, T_STR)) return D0(d, ex);
    const char *code = D0(d, ex);
    return DF(d, "mdc_str(%s, %s)", code, desc(d, ex->ty));
}

static const char *to_str(Dyn *d, const IrNode *ex) {
    const char *code = D0(d, ex);
    return DF(d, "mdc_str(%s, %s)", code, desc(d, ex->ty));
}

static const char *print_(Dyn *d, const IrNode *x) {
    IrStrs parts = {0};
    for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&parts, str_of(d, x->args.items[i]));
    const char *s;
    if (!parts.count) s = "cat(\"\\n\")";
    else {
        const char *text = parts.count == 1 ? parts.items[0] : DF(d, "paste(%s)", kit_join(d->A, &parts, ", "));
        s = DF(d, "cat(%s, \"\\n\", sep = \"\")", text);
    }
    md_vec_free(&parts);
    return s;
}

static const char *fstring(Dyn *d, const IrNode *x) {
    IrStrs parts = {0};
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) md_vec_push(&parts, d->ops.lit_str(d, part->text));
        else md_vec_push(&parts, d->ops.fmt(d, part->expr, part->spec));
    }
    const char *s;
    if (parts.count == 1 && !x->parts.items[0].text && ir_teq(x->parts.items[0].expr->ty, T_STR)) s = parts.items[0];
    else s = paste0(d, &parts);
    md_vec_free(&parts);
    return s;
}

static const char *fmt(Dyn *d, const IrNode *ex, const char *spec) {
    if (spec && *spec) {
        const char *code = D0(d, ex);
        return DF(d, "mdc_fixed(%s, %d)", code, atoi(spec + 1));
    }
    return str_of(d, ex);
}

static const char *to_float(Dyn *d, const char *v) { return DF(d, "mdc_float(%s)", v); }
static const char *ifexp(Dyn *d, const char *c, const char *a, const char *b) { return DF(d, "(if (%s) %s else %s)", c, a, b); }

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    IrStrs args = dyn_exprs(d, a);
    const char *a0 = args.count ? args.items[0] : NULL;
    const IrType *t0 = a->count ? a->items[0]->ty : NULL;
    const char *J = kit_join(d->A, &args, ", ");
    DEx out;
    bool done = true;
    if (IS(n, "repr")) out = (DEx){DF(d, "mdc_repr(%s, %s)", a0, desc(d, t0)), A_};
    else if (IS(n, "str") && !ir_teq(t0, T_STR)) out = (DEx){d->ops.to_str(d, a->items[0]), A_};
    else if (IS(n, "int") && ir_teq(t0, T_BOOL)) out = (DEx){DF(d, "(if (%s) 1 else 0)", a0), A_};
    else if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) out = (DEx){DF(d, "mdc_%s_of(%s, %s)", n, a0, desc(d, t0->elem)), A_};
        else out = (DEx){DF(d, "mdc_%s(%s, %s)", n, desc(d, x->ty), J), A_};
    } else if (IS(n, "sorted")) out = (DEx){DF(d, "mdc_sorted(%s, %s)", a0, desc(d, t0->elem)), A_};
    else if (IS(n, "sorted_by")) out = (DEx){DF(d, "mdc_sorted_by(%s, %s)", J, desc(d, a->items[1]->ty->elem)), A_};
    else if (IS(n, "min_by") || IS(n, "max_by"))
        out = (DEx){DF(d, "mdc_%s(%s, %s, %s)", n, a0, args.items[1], desc(d, a->items[1]->ty->elem)), A_};
    else if (IS(n, "range")) out = (DEx){DF(d, "mdc_range_list(%s)", J), A_};
    else done = false;
    md_vec_free(&args);
    return done ? out : dyn_base_builtin(d, x);
}

static DEx bmethod(Dyn *d, const IrNode *x) {
    const IrNode *o = x->obj;
    const char *n = x->name;
    const IrList *a = &x->args;
    IrStrs args = dyn_exprs(d, a);
    const char *a0 = args.count ? args.items[0] : NULL;
    /* [e(o), *args], e(o) computed after the arguments as in the reference's f-strings */
    const char *obj = D0(d, o);
    IrStrs with = {0};
    md_vec_push(&with, obj);
    for (size_t i = 0; i < args.count; ++i) md_vec_push(&with, args.items[i]);
    const char *W = kit_join(d->A, &with, ", ");
    DEx out;
    if (IS(x->recv, "str")) {
        static const char *const SIMPLE[][2] = {{"upper", "toupper"}, {"lower", "tolower"}, {"startswith", "startsWith"},
                                                 {"endswith", "endsWith"}};
        const char *simple = NULL;
        for (size_t i = 0; i < sizeof SIMPLE / sizeof *SIMPLE; ++i)
            if (IS(SIMPLE[i][0], n)) simple = SIMPLE[i][1];
        if (simple) out = (DEx){DF(d, "%s(%s)", simple, W), A_};
        else if (IS(n, "join")) out = (DEx){DF(d, "mdc_str_join(%s, %s)", obj, a0), A_};
        else out = (DEx){DF(d, "mdc_str_%s(%s)", n, W), A_};
    } else if (IS(x->recv, "list")) {
        const char *elem = o->ty->kind == TY_LIST ? desc(d, o->ty->elem) : "\"?\"";
        if (IS(n, "sort")) out = (DEx){DF(d, "mdc_sort(%s, %s)", obj, elem), A_};
        else if (IS(n, "sort_by")) out = (DEx){DF(d, "mdc_sort_by(%s, %s)", W, desc(d, a->items[0]->ty->elem)), A_};
        else if (IS(n, "index") || IS(n, "count") || IS(n, "remove"))
            out = (DEx){DF(d, "mdc_%s(%s, %s, %s)", n, obj, a0, elem), A_};
        else out = (DEx){DF(d, "mdc_%s(%s)", n, W), A_};
    } else if (IS(x->recv, "set")) {
        out = (DEx){DF(d, "mdc_set_%s(%s)", n, W), A_};
    } else if (IS(n, "get")) {
        out = (DEx){DF(d, "mdc_dict_get_or(%s)", W), A_};
    } else {
        out = (DEx){DF(d, "mdc_dict_%s(%s)", n, W), A_};
    }
    md_vec_free(&args);
    md_vec_free(&with);
    return out;
}

/* ------------------------------------------------------------------------------------------------ module */

static void write(Dyn *d, const MdFiles *out) {
    const IrModule *m = d->m;
    DW(d, DF(d, "# %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "# Run: Rscript %s.R   (R 4.1+, base R only)", m->name));
    kw_empty(d->w);
    DW(d, "# the runtime (mdc.R, next to this file) in its own environment; its mdc_* functions are visible here");
    DW(d, "local({");
    kw_in(d->w);
    DW(d, "file <- sub(\"^--file=\", \"\", grep(\"^--file=\", commandArgs(FALSE), value = TRUE))");
    DW(d, "here <- if (length(file) > 0) dirname(gsub(\"~+~\", \" \", file[1], fixed = TRUE)) else \".\"");
    DW(d, "rt <- new.env(parent = baseenv())");
    DW(d, "sys.source(file.path(here, \"mdc.R\"), envir = rt, keep.source = FALSE)");
    DW(d, "for (name in ls(rt)) assign(name, get(name, envir = rt), envir = globalenv())");
    DW(d, "assign(\"mdc_here\", here, envir = globalenv())");
    kw_out(d->w);
    DW(d, "})");
    kw_empty(d->w);
    md_map_each(&m->enums, ee) enum_(d, ee->value);
    IrStrs gens = {0};
    generics(d, &gens);
    if (gens.count) {
        DW(d, "# methods: each is a generic function, defined per class as name.Class");
        for (size_t i = 0; i < gens.count; ++i)
            DW(d, DF(d, "%s <- function(self, ...) UseMethod(\"%s\")", gens.items[i], gens.items[i]));
        kw_empty(d->w);
    }
    md_vec_free(&gens);
    IrClassVec order = {0};
    ir_class_order(m, &order);
    for (size_t i = 0; i < order.count; ++i) cls(d, order.items[i]);
    md_vec_free(&order);
    dyn_native_body(d, &PACK, "#");
    md_map_each(&m->funcs, fe) {
        IrFunc *f = fe->value;
        if (!f->native) func(d, f, NULL);
    }
    md_map_each(&m->consts, ce) {
        IrConst *k = ce->value;
        const char *name = d->ops.const_ref(d, k->name);
        DW(d, DF(d, "%s <- %s", name, D0(d, k->value)));
    }
    if (m->consts.live) kw_empty(d->w);
    DW(d, "main <- function() {");
    kw_in(d->w);
    d->ops.block(d, &m->main);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    DW(d, "mdc_run(main)");
    bk_file(out, DF(d, "%s.R", m->name), kw_text(d->w));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.R");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    d->lang = md_alloc(A, sizeof(R));
    memset(d->lang, 0, sizeof(R));
    d->indent_unit = "  ";
    d->reserved = RESERVED;
    d->self_ref = "self";
    d->TRUE_ = "TRUE";
    d->FALSE_ = "FALSE";
    d->NONE_LIT = "NULL";
    d->AND = "&&";
    d->OR = "||";
    d->NOT = "!";
    d->w = kw_new(A, d->indent_unit);
    DynOps *o = &d->ops;
    o->ident = ident;
    o->clash_with_methods = clash_with_methods;
    o->mname = mname;
    o->const_ref = const_ref;
    o->rt = rt;
    o->field = field;
    o->method_call = method_call;
    o->static_call = static_call;
    o->enum_member = enum_member;
    o->super_call = super_call;
    o->lambda_ = lambda_;
    o->func_ref = func_ref;
    o->call_value = call_value;
    o->e_ = e_;
    o->close = close_;
    o->if_open = if_open;
    o->elif_open = elif_open;
    o->else_open = else_open;
    o->while_open = while_open;
    o->decl = decl;
    o->for_range_open = for_range_open;
    o->loop = loop;
    o->foreach_open = foreach_open;
    o->break_ = break_;
    o->continue_ = continue_;
    o->return_ = return_;
    o->raise_ = raise_;
    o->try_ = try_;
    o->assign = assign;
    o->lit_int = lit_int;
    o->lit_float = lit_float;
    o->lit_str = lit_str;
    o->concat = concat;
    o->binop = binop;
    o->fpow = fpow;
    o->compare = compare;
    o->is_none = is_none;
    o->list_lit = list_lit;
    o->set_lit = set_lit;
    o->dict_lit = dict_lit;
    o->list_extend = list_extend;
    o->error_message = error_message;
    o->listcomp = listcomp;
    o->length = length;
    o->to_str = to_str;
    o->print_ = print_;
    o->fstring = fstring;
    o->fmt = fmt;
    o->to_float = to_float;
    o->ifexp = ifexp;
    o->builtin = builtin;
    o->bmethod = bmethod;
    dyn_func_names(d);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *sig(Dyn *d, const IrFunc *f) { return DF(d, "%s <- function(%s) { ... }", f->name, dyn_params(d, f)); }

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, sig); }

static char *available(const MdHost *host) {
    char *rs = bk_find_tool(host, (const char *const[]){"Rscript", NULL}, NULL);
    if (!rs) return bk_strdup("no Rscript on PATH (install R 4.1+)");
    char *version = host->capture((const char *const[]){rs, "--vanilla", "-e", "cat(as.character(getRversion()))", NULL});
    free(rs);
    int major = 0, minor = 0;
    char buf[200];
    char *why = NULL;
    if (!version || sscanf(version, "%d.%d", &major, &minor) != 2) {
        snprintf(buf, sizeof buf, "can't tell the R version ('%s'); needs 4.1+", version ? version : "");
        why = bk_strdup(buf);
    } else if (major < 4 || (major == 4 && minor < 1)) {
        snprintf(buf, sizeof buf, "R %s is too old (needs 4.1+)", version);
        why = bk_strdup(buf);
    }
    free(version);
    return why;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *rs = bk_find_tool(host, (const char *const[]){"Rscript", NULL}, NULL);
    const char *tool = bk_keep(rs ? rs : "Rscript");
    free(rs);
    return (MdRunCommands){NULL, NULL, bk_argv(tool, "--vanilla", bk_keepf("%s/%s.R", out_dir, project), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", NULL};
static const char *const TAGS[] = {"R", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "r", "R", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "#", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
