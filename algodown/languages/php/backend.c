/* Algodown core -> PHP 8.1+: a port of the reference compiler's languages/php/backend.py.
 *
 * `int` is a PHP int (64-bit), `float` a float, strings UTF-8 (indexed by code point through the runtime). Lists,
 * dicts and sets are runtime objects (`MdcList`, `MdcDict`, `MdcSet`) used with `[]`, `count()` and `foreach`;
 * they are shared by reference like Python's, and dict keys keep their type (`"5"` stays a string). Classes,
 * abstract classes and interfaces map one to one; enums are backed enums. The program lives in namespace
 * `Program`, so its function names never clash with PHP's own. */
#include "../../core/dynamic.h"

#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const NAMES[][2] = {
    {"__add__", "opAdd"}, {"__sub__", "opSub"}, {"__mul__", "opMul"}, {"__truediv__", "opDiv"}, {"__lt__", "opLt"},
    {"__le__", "opLe"}, {"__gt__", "opGt"}, {"__ge__", "opGe"}, {"__eq__", "mdcEq"}, {"__str__", "mdcStr"}};

/* words PHP doesn't allow as function or class names */
static const char *const RESERVED[] = {
    "abstract", "and", "array", "as", "break", "callable", "case", "catch", "class", "clone", "const", "continue",
    "declare", "default", "die", "do", "echo", "else", "elseif", "empty", "enddeclare", "endfor", "endforeach", "endif",
    "endswitch", "endwhile", "enum", "eval", "exit", "extends", "final", "finally", "fn", "for", "foreach",
    "function", "global", "goto", "if", "implements", "include", "instanceof", "insteadof", "interface", "isset",
    "let", "list", "match", "namespace", "new", "or", "print", "private", "protected", "public", "readonly", "require",
    "return", "static", "switch", "throw", "trait", "try", "unset", "use", "var", "while", "xor", "yield", "int",
    "float", "bool", "string", "mixed", "void", "never", "null", "true", "false", "object", "iterable", "parent",
    "self", "main", NULL};

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i)
        if (md_ends_with(dests->items[i], ".php")) md_vec_push(out, md_format(A, "require_once __DIR__ . '/%s';", dests->items[i]));
}

static const KitPack PACK = {"php", false, glue};

static const char *camel(Dyn *d, const char *name) {
    MdBuf out = {0};
    bool up = false, first = true;
    for (const char *p = name; *p; ++p) {
        if (*p == '_') {
            up = true;
            first = false;
            continue;
        }
        if (up && !first && *p >= 'a' && *p <= 'z') md_buf_putc(&out, (char)(*p - 'a' + 'A'));
        else md_buf_putc(&out, *p);
        up = false;
    }
    if (!out.data) md_buf_put(&out, "");
    char *s = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return s;
}

static bool reserved_lower(const char *name) {
    char lower[256];
    size_t n = strlen(name);
    if (n >= sizeof lower) return false;
    for (size_t i = 0; i <= n; ++i) lower[i] = md_lower(name[i]);
    for (size_t i = 0; RESERVED[i]; ++i)
        if (IS(RESERVED[i], lower)) return true;
    return false;
}

static const char *cname(Dyn *d, const char *name) { return reserved_lower(name) ? DF(d, "%s_", name) : name; }

/* ------------------------------------------------------------------------------------------------ names */

static const char *var(Dyn *d, const char *name) { return DF(d, "$%s", IS(name, "this") ? "this_" : name); }

static const char *mname(Dyn *d, const char *name) {
    (void)d;
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    return name;
}

static const char *const_ref(Dyn *d, const char *name) {
    IrConst *k = md_map_get(&d->m->consts, name);
    return k->value->k == IR_CONST ? cname(d, name) : DF(d, "%s()", cname(d, name));
}

/* ------------------------------------------------------------------------------------------------ calls */

static const char *rt(Dyn *d, const char *fn, const IrStrs *args) {
    if (IS(fn, "str_contains")) return DF(d, "str_contains(%s)", kit_join(d->A, args, ", "));
    return DF(d, "Mdc::%s(%s)", camel(d, fn), kit_join(d->A, args, ", "));
}

static const char *field(Dyn *d, const char *obj, const char *name) { return DF(d, "%s->%s", obj, name); }

static const char *mcall(Dyn *d, const char *obj, const char *meth, const IrStrs *args) {
    return DF(d, "%s->%s(%s)", obj, meth, kit_join(d->A, args, ", "));
}

static const char *new_(Dyn *d, const char *cls, const IrStrs *args) {
    return DF(d, "new %s(%s)", cls, kit_join(d->A, args, ", "));
}

static const char *static_call(Dyn *d, const char *cls, const char *meth, const IrStrs *args) {
    return DF(d, "%s::%s(%s)", cls, meth, kit_join(d->A, args, ", "));
}

static const char *enum_member(Dyn *d, const char *enum_, const char *member) { return DF(d, "%s::%s", enum_, member); }

static const char *super_call(Dyn *d, const IrNode *x) {
    IrStrs args = dyn_exprs(d, &x->args);
    const char *s = DF(d, "parent::%s(%s)", d->ops.mname(d, x->method), kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return s;
}

static const char *lambda_(Dyn *d, const IrStrs *params, const char *body, const IrNode *x) {
    (void)x;
    return DF(d, "fn(%s) => %s", kit_join(d->A, params, ", "), body);
}

static const char *func_ref(Dyn *d, const char *name, const IrNode *x) {
    (void)x;
    return DF(d, "%s(...)", name);
}

/* re.fullmatch(r"\$\w+", f) */
static bool dollar_word(const char *f) {
    if (f[0] != '$' || !f[1]) return false;
    for (const unsigned char *p = (const unsigned char *)f + 1; *p; ++p)
        if (!(*p >= 0x80 || *p == '_' || (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')))
            return false;
    return true;
}

static const char *call_value(Dyn *d, const char *f, const IrStrs *args) {
    if (!dollar_word(f)) f = DF(d, "(%s)", f);
    return DF(d, "%s(%s)", f, kit_join(d->A, args, ", "));
}

/* ------------------------------------------------------------------------------------------------ statements */

static void close_(Dyn *d) { DW(d, "}"); }
static const char *if_open(Dyn *d, const char *c) { return DF(d, "if (%s) {", c); }
static const char *elif_open(Dyn *d, const char *c) { return DF(d, "} elseif (%s) {", c); }
static const char *else_open(Dyn *d) {
    (void)d;
    return "} else {";
}
static const char *while_open(Dyn *d, const char *c) { return DF(d, "while (%s) {", c); }

static const char *for_range_open(Dyn *d, const IrNode *s) {
    /* Python evaluates the bounds once; a new value given to the variable lasts until the next step */
    const char *v = d->ops.var(d, s->var);
    if (s->has_step_const && s->step_const != 0) {
        int64_t k = s->step_const;
        const char *h = kit_range_hidden(s) ? d->ops.var(d, DF(d, "mdc_%s", s->var)) : v;
        if (h != v) d->loop_first = DF(d, "%s = %s", v, h);
        const char *cmp = k > 0 ? "<" : ">";
        const char *inc = k == 1 ? DF(d, "%s++", h) : k == -1 ? DF(d, "%s--", h)
                        : k > 0 ? DF(d, "%s += %lld", h, (long long)k) : DF(d, "%s -= %lld", h, (long long)-k);
        const char *start = D0(d, s->start), *stop = D0(d, s->stop), *more = "";
        if (kit_range_stores(s, s->stop)) {
            more = DF(d, ", %s_stop = %s", h, stop);
            stop = DF(d, "%s_stop", h);
        }
        return DF(d, "for (%s = %s%s; %s %s %s; %s) {", h, start, more, h, cmp, stop, inc);
    }
    const char *start = D0(d, s->start);
    const char *stop = D0(d, s->stop);
    return DF(d, "foreach (Mdc::range(%s, %s, %s) as %s) {", start, stop, D0(d, s->step), v);
}

static const char *foreach_open(Dyn *d, const IrNode *s) {
    const char *it = DE(d, s->iter, A_);
    IrStrs vs = {0};
    for (size_t i = 0; i < s->vars.count; ++i) md_vec_push(&vs, d->ops.var(d, s->vars.items[i]));
    const char *out;
    if (IS(s->kind, "items")) {
        out = DF(d, "foreach (%s as %s => %s) {", it, vs.items[0], vs.items[1]);
    } else {
        const char *chars = DF(d, "Mdc::chars(%s)", D0(d, s->iter));
        const char *src = IS(s->kind, "list") ? it : IS(s->kind, "str") ? chars
                        : IS(s->kind, "keys") ? DF(d, "%s->keys()", it) : DF(d, "%s->values()", it);
        out = DF(d, "foreach (%s as %s) {", src, vs.items[0]);
    }
    md_vec_free(&vs);
    return out;
}

static const char *break_(Dyn *d) {
    (void)d;
    return "break";
}

static const char *continue_(Dyn *d) {
    (void)d;
    return "continue";
}

static void try_(Dyn *d, const IrNode *s) {
    DW(d, "try {");
    kw_in(d->w);
    d->ops.block(d, &s->body);
    kw_out(d->w);
    DW(d, DF(d, "} catch (MdcError %s) {", d->ops.var(d, s->var ? s->var : "error")));
    kw_in(d->w);
    d->ops.block(d, &s->handler);
    kw_out(d->w);
    DW(d, "}");
}

static const char *raise_(Dyn *d, const char *msg) { return DF(d, "throw new MdcError(%s)", msg); }

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX) {
        const char *obj = DE(d, target->obj, A_);
        const char *index = D0(d, target->index);
        d->ops.line(d, DF(d, "%s[%s] = %s", obj, index, D0(d, value)));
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
        if ((IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*")) && (ir_teq(t->ty, T_INT) || ir_teq(t->ty, T_FLOAT))) {
            const char *target = D0(d, t);
            d->ops.line(d, DF(d, "%s %s= %s", target, s->op, D0(d, s->value)));
            return;
        }
    }
    dyn_base_aug_assign(d, s);
}

static const char *expr_stmt(Dyn *d, const IrNode *x) { return D0(d, x); }

/* ------------------------------------------------------------------------------------------------ expressions */

static const char *lit_str(Dyn *d, const char *s) {
    MdBuf out = {0};
    md_buf_putc(&out, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        if (*p == '\\' || *p == '"' || *p == '$') {
            md_buf_putc(&out, '\\');
            md_buf_putc(&out, (char)*p);
        } else if (*p == '\n') md_buf_put(&out, "\\n");
        else if (*p == '\t') md_buf_put(&out, "\\t");
        else if (*p == '\r') md_buf_put(&out, "\\r");
        else if (*p < 32 || *p == 127) md_buf_printf(&out, "\\u{%x}", *p);
        else md_buf_putc(&out, (char)*p);
    }
    md_buf_putc(&out, '"');
    char *text = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return text;
}

static const char *lit_float(Dyn *d, double v) {
    if (isinf(v)) return v > 0 ? "\\INF" : "-\\INF";
    if (isnan(v)) return "\\NAN";
    return kit_repr_float(d->A, v);
}

static const char *lit_int(Dyn *d, int64_t v) { return v == INT64_MIN ? "PHP_INT_MIN" : DF(d, "%lld", (long long)v); }

static const char *concat(Dyn *d, const char *a, const char *b) { return DF(d, "%s . %s", a, b); }

static DEx binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    if (IS(op, "+") && ir_teq(ty, T_STR)) {
        const char *l = DE(d, left, A_);
        return (DEx){DF(d, "%s . %s", l, DE(d, right, A_)), PREC_ADD};
    }
    return dyn_base_binop(d, op, left, right, ty);
}

static bool number(const IrType *t) { return ir_teq(t, T_INT) || ir_teq(t, T_FLOAT); }

static DEx cmp_op(Dyn *d, const char *op, const IrNode *left, const IrNode *right) {
    int p = PREC_CMP;
    const IrType *lt = left->ty, *rt_ = right->ty;
    const char *L = DE(d, left, p + 1);
    const char *R = DE(d, right, p + 1);
    if (ir_teq(lt, T_STR) && (IS(op, "<") || IS(op, "<=") || IS(op, ">") || IS(op, ">="))) {
        const char *l = D0(d, left);
        return (DEx){DF(d, "strcmp(%s, %s) %s 0", l, D0(d, right), op), p};
    }
    if (IS(op, "==") || IS(op, "!=")) {
        bool numeric = number(lt) && number(rt_) && !ir_teq(lt, rt_);
        const char *o = numeric ? (IS(op, "==") ? "==" : "!=") : (IS(op, "==") ? "===" : "!==");
        return (DEx){DF(d, "%s %s %s", L, o, R), p};
    }
    return (DEx){DF(d, "%s %s %s", L, op, R), p};
}

static const char *is_none(Dyn *d, const char *v, bool negate) { return DF(d, "%s %s null", v, negate ? "!==" : "==="); }
static const char *dict_get(Dyn *d, const char *dict, const char *key) { return DF(d, "%s[%s]", dict, key); }
static const char *list_get(Dyn *d, const char *xs, const char *i) { return DF(d, "%s[%s]", xs, i); }
static const char *has_key(Dyn *d, const char *dict, const char *key) { return DF(d, "%s->has(%s)", dict, key); }
static const char *set_has(Dyn *d, const char *set, const char *x) { return DF(d, "%s->has(%s)", set, x); }

static const char *list_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    (void)ty;
    return DF(d, "new MdcList([%s])", kit_join(d->A, elems, ", "));
}

static const char *set_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    (void)ty;
    return DF(d, "new MdcSet([%s])", kit_join(d->A, elems, ", "));
}

static const char *dict_lit(Dyn *d, const IrStrs *keys, const IrStrs *values, const IrType *ty) {
    (void)ty;
    IrStrs parts = {0};
    for (size_t i = 0; i < keys->count; ++i) md_vec_push(&parts, DF(d, "[%s, %s]", keys->items[i], values->items[i]));
    const char *s = DF(d, "new MdcDict([%s])", kit_join(d->A, &parts, ", "));
    md_vec_free(&parts);
    return s;
}

static const char *error_message(Dyn *d, const char *v) { return DF(d, "%s->getMessage()", v); }

static DEx fpow(Dyn *d, const char *a, const char *b) { return (DEx){DF(d, "%s ** %s", a, b), PREC_POW}; }

static const char *listcomp(Dyn *d, const IrNode *x) {
    const char *v = d->ops.var(d, x->var);
    const char *src = d->ops.comp_source(d, x);
    if (x->cond) src = DF(d, "Mdc::filter(%s, fn(%s) => %s)", src, v, D0(d, x->cond));
    return DF(d, "Mdc::map(%s, fn(%s) => %s)", src, v, D0(d, x->elem));
}

static const char *length(Dyn *d, const char *v, const char *kind) {
    return IS(kind, "str") ? DF(d, "Mdc::strLen(%s)", v) : DF(d, "count(%s)", v);
}

static const char *print_(Dyn *d, const IrNode *x) {
    if (x->args.count == 1 && ir_teq(x->args.items[0]->ty, T_STR)) return DF(d, "echo %s, \"\\n\"", D0(d, x->args.items[0]));
    return dyn_base_print_(d, x);
}

static const char *to_float(Dyn *d, const char *v) { return DF(d, "(float) %s", dyn_wrap(d, v)); }

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    IrStrs args = dyn_exprs(d, &x->args);
    const char *a0 = args.count ? args.items[0] : NULL;
    DEx out;
    bool done = true;
    if (IS(n, "abs")) out = (DEx){DF(d, "abs(%s)", a0), A_};
    else if (IS(n, "floor") || IS(n, "ceil")) out = (DEx){DF(d, "(int) %s(%s)", n, a0), PREC_NEG};
    else if (IS(n, "atan2")) out = (DEx){DF(d, "atan2(%s, %s)", a0, args.items[1]), A_};
    else if (dyn_is_math(n)) out = (DEx){DF(d, "Mdc::math(%s(%s))", n, a0), A_};
    else if (IS(n, "set")) out = (DEx){DF(d, "new MdcSet(%s)", a0), A_};
    else if (IS(n, "set_items")) out = (DEx){RT(d, "set_items", a0), A_};
    else if (IS(n, "range")) out = (DEx){d->ops.rt(d, "range", &args), A_};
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
    DEx out;
    if (IS(x->recv, "str")) {
        if (IS(n, "startswith")) {
            const char *obj = D0(d, o);
            out = (DEx){DF(d, "str_starts_with(%s, %s)", obj, a0), A_};
        } else if (IS(n, "endswith")) {
            const char *obj = D0(d, o);
            out = (DEx){DF(d, "str_ends_with(%s, %s)", obj, a0), A_};
        } else if (IS(n, "split") && !a->count) {
            out = (DEx){RT(d, "split_ws", D0(d, o)), A_};
        } else if (IS(n, "join")) {
            const char *obj = D0(d, o);
            out = (DEx){RT(d, "join", obj, a0), A_};
        } else if (IS(n, "count")) {
            out = (DEx){dyn_rt_obj(d, "count_str", o, &args), A_};
        } else {
            out = (DEx){dyn_rt_obj(d, n, o, &args), A_};
        }
    } else if (IS(x->recv, "list")) {
        if (IS(n, "append")) out = (DEx){DF(d, "%s[] = %s", O, a0), 0};
        else if (IS(n, "clear")) out = (DEx){DF(d, "%s->a = []", O), 0};
        else if (IS(n, "pop") && !a->count) out = (DEx){RT(d, "pop", D0(d, o)), A_};
        else out = (DEx){dyn_rt_obj(d, n, o, &args), A_};
    } else if (IS(x->recv, "set")) {
        out = (DEx){DF(d, "%s->%s(%s)", O, n, kit_join(d->A, &args, ", ")), A_};
    } else if (IS(n, "get") || IS(n, "pop") || IS(n, "keys") || IS(n, "values") || IS(n, "clear")) {
        out = (DEx){DF(d, "%s->%s(%s)", O, n, kit_join(d->A, &args, ", ")), A_};
    } else {
        dyn_unimplemented(d, DF(d, "dict.%s", n));
    }
    md_vec_free(&args);
    return out;
}

/* ------------------------------------------------------------------------------------------------ declarations */

static void doc(Dyn *d, const char *text) { dyn_doc(d, text, "/**"); }

static void func(Dyn *d, const IrFunc *f, const IrClass *owner) {
    doc(d, f->doc);
    if (!owner) {
        DW(d, DF(d, "function %s(%s)", d->ops.fname(d, f->name), dyn_params(d, f)));
    } else {
        const char *mods = DF(d, "public %s%s", f->static_ ? "static " : "", f->abstract ? "abstract " : "");
        const char *head = DF(d, "%sfunction %s(%s)", mods, d->ops.mname(d, f->name), dyn_params(d, f));
        if (f->abstract) {
            DW(d, DF(d, "%s;", head));
            kw_empty(d->w);
            return;
        }
        DW(d, head);
    }
    DW(d, "{");
    kw_in(d->w);
    d->ops.block(d, &f->body);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static const char *type_names(Dyn *d, const IrTypes *types) {
    IrStrs names = {0};
    for (size_t i = 0; i < types->count; ++i) md_vec_push(&names, types->items[i]->name);
    const char *s = kit_join(d->A, &names, ", ");
    md_vec_free(&names);
    return s;
}

static void cls(Dyn *d, const IrClass *c) {
    MdArena *A = d->A;
    doc(d, c->doc);
    if (ir_is_interface(c)) {
        DW(d, DF(d, "interface %s%s", c->name, c->interfaces.count ? DF(d, " extends %s", type_names(d, &c->interfaces)) : ""));
        DW(d, "{");
        kw_in(d->w);
        md_map_each(&c->methods, me) {
            IrFunc *f = me->value;
            DW(d, DF(d, "public function %s(%s);", d->ops.mname(d, f->name), dyn_params(d, f)));
        }
        kw_out(d->w);
        DW(d, "}");
        kw_empty(d->w);
        return;
    }
    bool abstract = c->abstract;
    md_map_each(&c->methods, me) if (((IrFunc *)me->value)->abstract) abstract = true;
    const char *head = DF(d, "%sclass %s", abstract ? "abstract " : "", c->name);
    if (c->base) head = DF(d, "%s extends %s", head, c->base->name);
    if (c->interfaces.count) head = DF(d, "%s implements %s", head, type_names(d, &c->interfaces));
    DW(d, head);
    DW(d, "{");
    kw_in(d->w);
    for (size_t i = 0; i < c->fields.count; ++i) DW(d, DF(d, "public mixed $%s;", c->fields.items[i]->name));
    if (c->fields.count) kw_empty(d->w);
    IrFields order = {0};
    dyn_ctor_order(d, c->name, &order);
    IrStrs names = {0};
    for (size_t i = 0; i < order.count; ++i) md_vec_push(&names, d->ops.var(d, order.items[i]->name));
    DW(d, DF(d, "public function __construct(%s)", kit_join(A, &names, ", ")));
    md_vec_free(&names);
    md_vec_free(&order);
    DW(d, "{");
    kw_in(d->w);
    if (c->base) {
        IrFields base_order = {0};
        dyn_ctor_order(d, c->base->name, &base_order);
        IrStrs base_names = {0};
        for (size_t i = 0; i < base_order.count; ++i) md_vec_push(&base_names, d->ops.var(d, base_order.items[i]->name));
        DW(d, DF(d, "parent::__construct(%s);", kit_join(A, &base_names, ", ")));
        md_vec_free(&base_names);
        md_vec_free(&base_order);
    }
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "$this->%s = %s;", c->fields.items[i]->name, d->ops.var(d, c->fields.items[i]->name)));
    DynRules rules = {0};
    d->ops.rules(d, c, &rules);
    for (size_t i = 0; i < rules.count; ++i)
        DW(d, DF(d, "if (%s) throw new MdcError(%s);", rules.items[i].cond, d->ops.lit_str(d, rules.items[i].msg)));
    md_vec_free(&rules);
    if (c->post_init) d->ops.block(d, &c->post_init->body);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    md_map_each(&c->methods, me) func(d, me->value, c);
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!dyn_has_str(d, c->name)) {
        IrStrs parts = {0};
        md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s(", c->name)));
        for (size_t i = 0; i < fields.count; ++i) {
            md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s%s=", i == 0 ? "" : ", ", fields.items[i]->name)));
            md_vec_push(&parts, DF(d, "Mdc::repr($this->%s)", fields.items[i]->name));
        }
        md_vec_push(&parts, d->ops.lit_str(d, ")"));
        DW(d, "public function mdcStr(): string");
        DW(d, "{");
        DW(d, DF(d, "    return %s;", kit_join(A, &parts, " . ")));
        DW(d, "}");
        kw_empty(d->w);
        md_vec_free(&parts);
    }
    if (ir_is_record(c) && !md_map_has(&c->methods, "__eq__")) {
        IrStrs conds = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&conds, DF(d, "Mdc::eq($this->%s, $other->%s)", fields.items[i]->name, fields.items[i]->name));
        DW(d, "public function mdcEq($other): bool");
        DW(d, "{");
        DW(d, DF(d, "    return %s;", conds.count ? kit_join(A, &conds, " && ") : "true"));
        DW(d, "}");
        kw_empty(d->w);
        md_vec_free(&conds);
    }
    md_vec_free(&fields);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static void enum_(Dyn *d, const IrEnum *e) {
    DW(d, DF(d, "enum %s: int", e->name));
    DW(d, "{");
    kw_in(d->w);
    for (size_t i = 0; i < e->members.count; ++i)
        DW(d, DF(d, "case %s = %lld;", e->members.items[i].name, (long long)e->members.items[i].value));
    kw_empty(d->w);
    DW(d, "public function mdcStr(): string");
    DW(d, "{");
    DW(d, DF(d, "    return %s . $this->name;", d->ops.lit_str(d, DF(d, "%s.", e->name))));
    DW(d, "}");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static void write(Dyn *d, const MdFiles *out) {
    const IrModule *m = d->m;
    DW(d, "<?php");
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "// Run: php %s.php   (PHP 8.1+)", m->name));
    kw_empty(d->w);
    DW(d, "namespace Program;");
    kw_empty(d->w);
    DW(d, "require_once __DIR__ . '/Mdc.php';");
    kw_empty(d->w);
    DW(d, "use Mdc\\{Mdc, MdcList, MdcDict, MdcSet, MdcError};");
    kw_empty(d->w);
    md_map_each(&m->consts, ce) {
        IrConst *k = ce->value;
        if (k->value->k == IR_CONST) DW(d, DF(d, "const %s = %s;", cname(d, k->name), D0(d, k->value)));
        else DW(d, DF(d, "function %s(): mixed { return %s; }", cname(d, k->name), D0(d, k->value)));
    }
    if (m->consts.live) kw_empty(d->w);
    md_map_each(&m->enums, ee) enum_(d, ee->value);
    IrClassVec order = {0};
    ir_class_order(m, &order);
    for (size_t i = 0; i < order.count; ++i) cls(d, order.items[i]);
    md_vec_free(&order);
    dyn_native_body(d, &PACK, "//");
    md_map_each(&m->funcs, fe) {
        IrFunc *f = fe->value;
        if (!f->native) func(d, f, NULL);
    }
    DW(d, "function main(): void");
    DW(d, "{");
    kw_in(d->w);
    d->ops.block(d, &m->main);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    DW(d, "Mdc::run(main(...));");
    bk_file(out, DF(d, "%s.php", m->name), kw_text(d->w));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "Mdc.php");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    d->indent_unit = "    ";
    d->comment = "//";
    d->stmt_end = ";";
    d->reserved = RESERVED;
    d->self_ref = "$this";
    d->NONE_LIT = "null";
    d->w = kw_new(A, d->indent_unit);
    DynOps *o = &d->ops;
    o->var = var;
    o->mname = mname;
    o->const_ref = const_ref;
    o->rt = rt;
    o->field = field;
    o->mcall = mcall;
    o->new_ = new_;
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
    o->for_range_open = for_range_open;
    o->foreach_open = foreach_open;
    o->break_ = break_;
    o->continue_ = continue_;
    o->try_ = try_;
    o->raise_ = raise_;
    o->assign = assign;
    o->aug_assign = aug_assign;
    o->expr_stmt = expr_stmt;
    o->lit_str = lit_str;
    o->lit_float = lit_float;
    o->lit_int = lit_int;
    o->concat = concat;
    o->binop = binop;
    o->cmp_op = cmp_op;
    o->is_none = is_none;
    o->dict_get = dict_get;
    o->list_get = list_get;
    o->has_key = has_key;
    o->set_has = set_has;
    o->list_lit = list_lit;
    o->set_lit = set_lit;
    o->dict_lit = dict_lit;
    o->error_message = error_message;
    o->fpow = fpow;
    o->listcomp = listcomp;
    o->length = length;
    o->print_ = print_;
    o->to_float = to_float;
    o->builtin = builtin;
    o->bmethod = bmethod;
    dyn_func_names(d);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *sig(Dyn *d, const IrFunc *f) { return DF(d, "function %s(%s)", f->name, dyn_params(d, f)); }

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, sig); }

static char *available(const MdHost *host) {
    char *php = bk_find_tool(host, (const char *const[]){"php", NULL}, NULL);
    if (!php) return bk_strdup("no php on PATH (install PHP 8.1+)");
    char *version = host->capture((const char *const[]){php, "-r", "echo PHP_VERSION;", NULL});
    free(php);
    int major = 0, minor = 0;
    char *why = NULL;
    if (!version || sscanf(version, "%d.%d", &major, &minor) != 2) {
        why = bk_strdup("could not read the PHP version");
    } else if (major < 8 || (major == 8 && minor < 1)) {
        char buf[160];
        snprintf(buf, sizeof buf, "PHP %s is too old (needs 8.1+)", version);
        why = bk_strdup(buf);
    }
    free(version);
    return why;
}

/* Where PHP's mbstring module is when PHP has it but has not loaded it: prints nothing (loaded, or not there), "="
 * (in the configured extension folder) or another folder. PHP's zip for Windows ships mbstring, but only a php.ini
 * turns it on, and without one PHP looks for extensions in C:\php\ext. */
static const char MBSTRING_PROBE[] =
    "if (extension_loaded('mbstring')) exit;"
    "$file = PHP_SHLIB_SUFFIX === 'dll' ? 'php_mbstring.dll' : 'mbstring.so';"
    "$dir = ini_get('extension_dir');"
    "if (is_dir($dir)) { if (is_file($dir . '/' . $file)) echo '='; exit; }"
    "$dir = dirname(PHP_BINARY) . DIRECTORY_SEPARATOR . 'ext';"
    "if (is_file($dir . '/' . $file)) echo $dir;";

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *php = bk_find_tool(host, (const char *const[]){"php", NULL}, NULL);
    const char *tool = bk_keep(php ? php : "php");
    char *where = php ? host->capture((const char *const[]){php, "-r", MBSTRING_PROBE, NULL}) : NULL;
    free(php);
    size_t n = where ? strlen(where) : 0;
    while (n && (where[n - 1] == '\n' || where[n - 1] == '\r' || where[n - 1] == ' ')) where[--n] = 0;
    const char *program = bk_keepf("%s/%s.php", out_dir, project);
    const char *const *run;
    if (n == 0) {
        run = bk_argv(tool, "-d", "display_errors=stderr", program, NULL);
    } else if (strcmp(where, "=") == 0) {
        run = bk_argv(tool, "-d", "display_errors=stderr", "-d", "extension=mbstring", program, NULL);
    } else {
        run = bk_argv(tool, "-d", "display_errors=stderr", "-d", bk_keepf("extension_dir=%s", where), "-d",
                      "extension=mbstring", program, NULL);
    }
    free(where);
    return (MdRunCommands){NULL, NULL, run, NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "php", "PHP", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", NULL,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
