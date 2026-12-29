/* Algodown core -> Ruby 3.2+: a port of the reference compiler's languages/ruby/backend.py.
 *
 * `int` is an Integer (exact and unbounded, like Python), `float` a Float, lists Arrays, dicts Hashes (insertion
 * ordered), sets Sets, `None` nil. Classes are Ruby classes with `attr_accessor` fields, interfaces are duck
 * typed, records get value equality (`==`, `eql?`, `hash`), enums are classes with one constant per member. */
#include "../../core/dynamic.h"

#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const RESERVED[] = {
    "alias", "and", "begin", "break", "case", "class", "def", "defined", "do", "else", "elsif", "end", "ensure",
    "false", "for", "if", "in", "module", "next", "nil", "not", "or", "redo", "rescue", "retry", "return", "self",
    "super", "then", "true", "undef", "unless", "until", "when", "while", "yield", "__method__", "puts", "print",
    "p", "format", "loop", "raise", "require", "lambda", "proc", "rand", "sleep", "exit", "catch", "throw", "send",
    "method", "fail", "include", "private", "public", "using", NULL};

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i) {
        const char *d = dests->items[i];
        size_t n = strlen(d);
        if (n >= 3 && strcmp(d + n - 3, ".rb") == 0) md_vec_push(out, md_format(A, "require_relative \"%.*s\"", (int)(n - 3), d));
    }
}

static const KitPack PACK = {"ruby", false, glue};

/* ------------------------------------------------------------------------------------------------ names, calls */

static bool clash_with_methods(Dyn *d) {
    (void)d;
    return true;
}

/* Methods that Ruby itself calls on every object. A function, method or field with such a name gets an underscore. */
static const char *own(Dyn *d, const char *name) {
    static const char *const CALLED[] = {"hash", "initialize", "inspect", "method_missing", "object_id", "to_s", NULL};
    for (size_t i = 0; CALLED[i]; ++i)
        if (IS(CALLED[i], name)) return DF(d, "%s_", name);
    return name;
}

static const char *mname(Dyn *d, const char *name) { return IS(name, "__str__") ? "mdc_str" : d->ops.ident(d, own(d, name)); }

static const char *fname(Dyn *d, const char *name) {
    const IrFunc *f = md_map_get(&d->m->funcs, name);
    return dyn_base_fname(d, f && f->native ? name : own(d, name));
}

/* Ruby reads a name that starts with a capital letter as a constant, so a parameter `N` becomes `_N`. */
static const char *var(Dyn *d, const char *name) {
    return *name >= 'A' && *name <= 'Z' ? DF(d, "_%s", name) : d->ops.ident(d, name);
}

static bool operator_methods(Dyn *d) {
    (void)d;
    return true;
}

static const char *const_ref(Dyn *d, const char *name) {
    return (name[0] >= 'A' && name[0] <= 'Z') ? name : DF(d, "K_%s", name);
}

static const char *field(Dyn *d, const char *obj, const char *name) {
    return IS(obj, "self") ? DF(d, "@%s", own(d, name)) : DF(d, "%s.%s", obj, own(d, name));
}

static const char *new_(Dyn *d, const char *cls, const IrStrs *args) {
    return DF(d, "%s.new(%s)", cls, kit_join(d->A, args, ", "));
}

static const char *enum_member(Dyn *d, const char *enum_, const char *member) { return DF(d, "%s::%s", enum_, member); }

static const char *super_call(Dyn *d, const IrNode *x) {
    IrStrs args = dyn_exprs(d, &x->args);
    const char *s = DF(d, "super(%s)", kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return s;
}

static const char *lambda_(Dyn *d, const IrStrs *params, const char *body, const IrNode *x) {
    (void)x;
    return DF(d, "->(%s) { %s }", kit_join(d->A, params, ", "), body);
}

static const char *func_ref(Dyn *d, const char *name, const IrNode *x) {
    (void)x;
    return DF(d, "method(:%s)", name);
}

static const char *call_value(Dyn *d, const char *f, const IrStrs *args) {
    return DF(d, "%s.call(%s)", f, kit_join(d->A, args, ", "));
}

static const char *rt(Dyn *d, const char *fn, const IrStrs *args) {
    return DF(d, "Mdc.%s(%s)", fn, kit_join(d->A, args, ", "));
}

/* ------------------------------------------------------------------------------------------------ statements */

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *obj = DE(d, target->obj, A_);
        const char *index = D0(d, target->index);
        d->ops.line(d, DF(d, "%s[%s] = %s", obj, index, D0(d, value)));
    } else if (target->k == IR_INDEX) {
        const char *obj = D0(d, target->obj);
        const char *index = D0(d, target->index);
        d->ops.line(d, RT(d, "set_at", obj, index, D0(d, value)));
    } else if (target->k == IR_FIELDGET && !(target->obj->k == IR_NAME && IS(target->obj->kind, "self"))) {
        const char *obj = DE(d, target->obj, A_);
        d->ops.line(d, DF(d, "%s.%s = %s", obj, own(d, target->name), D0(d, value)));
    } else {
        const char *t = D0(d, target);
        d->ops.line(d, DF(d, "%s = %s", t, D0(d, value)));
    }
}

static void aug_assign(Dyn *d, const IrNode *s) {
    const IrNode *t = s->target;
    bool simple_op = IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*");
    if ((simple_op && t->k != IR_INDEX && t->ty->kind != TY_LIST && !ir_teq(t->ty, T_STR)) ||
        (IS(s->op, "+") && ir_teq(t->ty, T_STR) && t->k != IR_INDEX)) {
        const char *target = D0(d, t);
        d->ops.line(d, DF(d, "%s %s= %s", target, s->op, D0(d, s->value)));
        return;
    }
    dyn_base_aug_assign(d, s);
}

static const char *for_range_open(Dyn *d, const IrNode *s) {
    const char *v = d->ops.var(d, s->var);
    const char *start = D0(d, s->start);
    const char *stop = D0(d, s->stop);
    if (s->has_step_const && s->step_const == 1) return DF(d, "(%s...%s).each do |%s|", start, stop, v);
    if (s->has_step_const && s->step_const > 0)
        return DF(d, "(%s...%s).step(%lld).each do |%s|", start, stop, (long long)s->step_const, v);
    return DF(d, "Mdc.range(%s, %s, %s).each do |%s|", start, stop, D0(d, s->step), v);
}

static const char *foreach_open(Dyn *d, const IrNode *s) {
    const char *it = DE(d, s->iter, A_);
    if (IS(s->kind, "items"))
        return DF(d, "%s.each do |%s, %s|", it, d->ops.var(d, s->vars.items[0]), d->ops.var(d, s->vars.items[1]));
    const char *src = IS(s->kind, "list") ? it : IS(s->kind, "str") ? DF(d, "%s.each_char", it)
                    : IS(s->kind, "keys") ? DF(d, "%s.each_key", it) : DF(d, "%s.each_value", it);
    if (IS(s->kind, "list")) return DF(d, "%s.each do |%s|", src, d->ops.var(d, s->vars.items[0]));
    return DF(d, "%s do |%s|", src, d->ops.var(d, s->vars.items[0]));
}

static void try_(Dyn *d, const IrNode *s) {
    DW(d, "begin");
    kw_in(d->w);
    d->ops.block(d, &s->body);
    kw_out(d->w);
    DW(d, DF(d, "rescue Mdc::Error => %s", d->ops.var(d, s->var ? s->var : "error")));
    kw_in(d->w);
    d->ops.block(d, &s->handler);
    kw_out(d->w);
    DW(d, "end");
}

static const char *raise_(Dyn *d, const char *msg) { return DF(d, "raise Mdc::Error, %s", msg); }

/* ------------------------------------------------------------------------------------------------ expressions */

static const char *is_none(Dyn *d, const char *v, bool negate) { return DF(d, "%s%s.nil?", negate ? "!" : "", v); }

static const char *dict_get(Dyn *d, const char *dict, const char *key) { return DF(d, "%s.fetch(%s)", dict, key); }
static const char *list_get(Dyn *d, const char *xs, const char *i) { return DF(d, "%s.fetch(%s)", xs, i); }
static const char *has_key(Dyn *d, const char *dict, const char *key) { return DF(d, "%s.key?(%s)", dict, key); }
static const char *set_has(Dyn *d, const char *set, const char *x) { return DF(d, "%s.include?(%s)", set, x); }

static const char *list_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    (void)ty;
    return DF(d, "[%s]", kit_join(d->A, elems, ", "));
}

static const char *set_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    (void)ty;
    return DF(d, "Set[%s]", kit_join(d->A, elems, ", "));
}

static const char *dict_lit(Dyn *d, const IrStrs *keys, const IrStrs *values, const IrType *ty) {
    (void)ty;
    if (!keys->count) return "{}";
    IrStrs parts = {0};
    for (size_t i = 0; i < keys->count; ++i) md_vec_push(&parts, DF(d, "%s => %s", keys->items[i], values->items[i]));
    const char *s = DF(d, "{ %s }", kit_join(d->A, &parts, ", "));
    md_vec_free(&parts);
    return s;
}

static const char *lit_str(Dyn *d, const char *s) {
    const char *out = kit_replace(d->A, s, "\\", "\\\\");
    out = kit_replace(d->A, out, "\"", "\\\"");
    out = kit_replace(d->A, out, "#", "\\#");
    out = kit_replace(d->A, out, "\n", "\\n");
    out = kit_replace(d->A, out, "\r", "\\r");
    out = kit_replace(d->A, out, "\t", "\\t");
    return DF(d, "\"%s\"", out);
}

static const char *lit_float(Dyn *d, double v) {
    if (isinf(v)) return v > 0 ? "Float::INFINITY" : "-Float::INFINITY";
    if (isnan(v)) return "Float::NAN";
    return kit_repr_float(d->A, v);
}

static const char *fstring(Dyn *d, const IrNode *x) {
    MdBuf out = {0};
    md_buf_putc(&out, '"');
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            const char *lit = d->ops.lit_str(d, part->text);
            md_buf_putn(&out, lit + 1, strlen(lit) - 2);
        } else {
            md_buf_printf(&out, "#{%s}", d->ops.fmt(d, part->expr, part->spec));
        }
    }
    md_buf_putc(&out, '"');
    char *s = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return s;
}

static DEx fpow(Dyn *d, const char *a, const char *b) { return (DEx){DF(d, "%s**%s", a, b), PREC_POW}; }

static DEx binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    if (IS(op, "//") && ir_teq(ty, T_INT)) {
        const char *l = D0(d, left);
        return (DEx){RT(d, "floordiv", l, D0(d, right)), A_};
    }
    return dyn_base_binop(d, op, left, right, ty);
}

static const char *listcomp(Dyn *d, const IrNode *x) {
    const char *v = d->ops.var(d, x->var);
    const char *src;
    if (x->iter->k == IR_BUILTIN && IS(x->iter->name, "range")) src = D0(d, x->iter);
    else if (ir_teq(x->iter->ty, T_STR)) src = DF(d, "%s.chars", DE(d, x->iter, A_));
    else src = DE(d, x->iter, A_);
    if (x->cond) src = DF(d, "%s.select { |%s| %s }", src, v, D0(d, x->cond));
    return DF(d, "%s.map { |%s| %s }", src, v, D0(d, x->elem));
}

static const char *length(Dyn *d, const char *v, const char *kind) {
    return (IS(kind, "str") || IS(kind, "list")) ? DF(d, "%s.length", v) : DF(d, "%s.size", v);
}

static const char *print_(Dyn *d, const IrNode *x) {
    if (x->args.count == 1 && ir_teq(x->args.items[0]->ty, T_STR)) return DF(d, "print %s, \"\\n\"", D0(d, x->args.items[0]));   /* puts adds no newline after one */
    IrStrs args = dyn_exprs(d, &x->args);
    const char *s = d->ops.rt(d, "print", &args);
    md_vec_free(&args);
    return s;
}

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    if (IS(n, "abs")) return (DEx){DF(d, "%s.abs", DE(d, a->items[0], A_)), A_};
    if (IS(n, "floor") || IS(n, "ceil")) return (DEx){DF(d, "%s.%s", DE(d, a->items[0], A_), n), A_};
    if (IS(n, "set")) return (DEx){DF(d, "Set.new(%s)", D0(d, a->items[0])), A_};
    if (IS(n, "set_items")) return (DEx){DF(d, "%s.to_a", DE(d, a->items[0], A_)), A_};
    return dyn_base_builtin(d, x);
}

/* self.rt(name, e(o), *args) */
static const char *rt_obj(Dyn *d, const char *name, const IrNode *o, const IrStrs *args) {
    IrStrs all = {0};
    md_vec_push(&all, D0(d, o));
    for (size_t i = 0; i < args->count; ++i) md_vec_push(&all, args->items[i]);
    const char *s = d->ops.rt(d, name, &all);
    md_vec_free(&all);
    return s;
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
        static const char *const simple[][2] = {{"upper", "upcase"}, {"lower", "downcase"}, {"lstrip", "lstrip"},
                                                {"rstrip", "rstrip"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) {
                out = (DEx){DF(d, "%s.%s", O, simple[i][1]), A_};
                goto done;
            }
        if (IS(n, "startswith")) out = (DEx){DF(d, "%s.start_with?(%s)", O, a0), A_};
        else if (IS(n, "endswith")) out = (DEx){DF(d, "%s.end_with?(%s)", O, a0), A_};
        else if (IS(n, "join")) out = (DEx){DF(d, "%s.join(%s)", DE(d, a->items[0], A_), O), A_};
        else if (IS(n, "split") && !a->count) out = (DEx){DF(d, "%s.split", O), A_};
        else out = (DEx){rt_obj(d, DF(d, "str_%s", n), o, &args), A_};
    } else if (IS(x->recv, "list")) {
        if (IS(n, "append")) out = (DEx){DF(d, "%s << %s", O, a0), PREC_CMP};
        else if (IS(n, "extend")) {
            const char *obj = D0(d, o);
            out = (DEx){RT(d, "extend", obj, a0), A_};
        } else if (IS(n, "clear")) out = (DEx){DF(d, "%s.clear", O), A_};
        else if (IS(n, "reverse")) out = (DEx){DF(d, "%s.reverse!", O), A_};
        else if (IS(n, "sort_by")) out = (DEx){rt_obj(d, "sort_by", o, &args), A_};
        else if (IS(n, "pop") && !a->count) out = (DEx){RT(d, "pop", D0(d, o)), A_};
        else out = (DEx){rt_obj(d, n, o, &args), A_};
    } else if (IS(x->recv, "set")) {
        if (IS(n, "add")) out = (DEx){DF(d, "%s.add(%s)", O, a0), A_};
        else if (IS(n, "discard")) out = (DEx){DF(d, "%s.delete(%s)", O, a0), A_};
        else if (IS(n, "clear")) out = (DEx){DF(d, "%s.clear", O), A_};
        else if (IS(n, "update")) out = (DEx){DF(d, "%s.merge(%s)", O, a0), A_};
        else if (IS(n, "union") || IS(n, "intersection") || IS(n, "difference")) {
            const char *op = IS(n, "union") ? "|" : IS(n, "intersection") ? "&" : "-";
            out = (DEx){DF(d, "(%s %s %s)", O, op, DE(d, a->items[0], A_)), A_};
        } else if (IS(n, "issubset") || IS(n, "issuperset") || IS(n, "isdisjoint")) {
            const char *m = IS(n, "issubset") ? "subset?" : IS(n, "issuperset") ? "superset?" : "disjoint?";
            out = (DEx){DF(d, "%s.%s(%s)", O, m, a0), A_};
        } else out = (DEx){rt_obj(d, DF(d, "set_%s", n), o, &args), A_};
    } else if (IS(n, "get")) {
        out = (DEx){DF(d, "%s.fetch(%s, %s)", O, a0, args.items[1]), A_};
    } else if (IS(n, "keys") || IS(n, "values")) {
        out = (DEx){DF(d, "%s.%s", O, n), A_};
    } else if (IS(n, "clear")) {
        out = (DEx){DF(d, "%s.clear", O), A_};
    } else {
        out = (DEx){rt_obj(d, DF(d, "dict_%s", n), o, &args), A_};
    }
done:
    md_vec_free(&args);
    return out;
}

static const char *to_float(Dyn *d, const char *v) { return DF(d, "%s.to_f", dyn_wrap(d, v)); }

/* ------------------------------------------------------------------------------------------------ declarations */

static const char *params(Dyn *d, const IrFunc *f) {
    IrStrs names = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&names, d->ops.var(d, f->params.items[i]->name));
    const char *s = kit_join(d->A, &names, ", ");
    md_vec_free(&names);
    return s;
}

static void doc(Dyn *d, const char *text) {
    if (!text || !*text) return;
    IrStrs lines = {0};
    kit_doc_comment(d->A, text, "#", &lines);
    for (size_t i = 0; i < lines.count; ++i) DW(d, lines.items[i]);
    md_vec_free(&lines);
}

static void func(Dyn *d, const IrFunc *f, const IrClass *owner) {
    doc(d, f->doc);
    const char *op = dyn_operator_method(f->name);
    const char *name = op ? op : owner ? d->ops.mname(d, f->name) : d->ops.fname(d, f->name);
    if (f->static_) name = DF(d, "self.%s", name);
    DW(d, DF(d, "def %s(%s)", name, params(d, f)));
    kw_in(d->w);
    d->ops.block(d, &f->body);
    kw_out(d->w);
    DW(d, "end");
    kw_empty(d->w);
}

/* A method of one expression. (`def name = expression` needs Ruby 3.0.) */
static void define(Dyn *d, const char *signature, const char *expression) {
    DW(d, DF(d, "def %s", signature));
    DW(d, DF(d, "  %s", expression));
    DW(d, "end");
}

static void enum_(Dyn *d, const IrEnum *e) {
    DW(d, DF(d, "class %s", e->name));
    kw_in(d->w);
    DW(d, "attr_reader :name, :value");
    kw_empty(d->w);
    DW(d, "def initialize(name, value)");
    DW(d, "  @name = name");
    DW(d, "  @value = value");
    DW(d, "end");
    kw_empty(d->w);
    for (size_t i = 0; i < e->members.count; ++i)
        DW(d, DF(d, "%s = new(%s, %lld)", e->members.items[i].name, d->ops.lit_str(d, e->members.items[i].name),
                 (long long)e->members.items[i].value));
    kw_empty(d->w);
    define(d, "mdc_str", DF(d, "\"%s.#{@name}\"", e->name));
    kw_out(d->w);
    DW(d, "end");
    kw_empty(d->w);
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
    doc(d, c->doc);
    DW(d, DF(d, "class %s%s", c->name, c->base ? DF(d, " < %s", c->base->name) : ""));
    kw_in(d->w);
    if (c->fields.count) {
        IrStrs names = {0};
        for (size_t i = 0; i < c->fields.count; ++i) md_vec_push(&names, DF(d, ":%s", own(d, c->fields.items[i]->name)));
        DW(d, DF(d, "%s%s", ir_is_record(c) ? "attr_reader " : "attr_accessor ", kit_join(A, &names, ", ")));
        md_vec_free(&names);
        kw_empty(d->w);
    }
    IrFields order = {0};
    dyn_ctor_order(d, c->name, &order);
    IrStrs names = {0};
    for (size_t i = 0; i < order.count; ++i) md_vec_push(&names, d->ops.var(d, order.items[i]->name));
    DW(d, DF(d, "def initialize(%s)", kit_join(A, &names, ", ")));
    md_vec_free(&names);
    md_vec_free(&order);
    kw_in(d->w);
    if (c->base) {
        IrFields base_order = {0};
        dyn_ctor_order(d, c->base->name, &base_order);
        IrStrs base_names = {0};
        for (size_t i = 0; i < base_order.count; ++i) md_vec_push(&base_names, d->ops.var(d, base_order.items[i]->name));
        DW(d, DF(d, "super(%s)", kit_join(A, &base_names, ", ")));
        md_vec_free(&base_names);
        md_vec_free(&base_order);
    }
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "@%s = %s", own(d, c->fields.items[i]->name), d->ops.var(d, c->fields.items[i]->name)));
    DynRules rules = {0};
    d->ops.rules(d, c, &rules);
    for (size_t i = 0; i < rules.count; ++i)
        DW(d, DF(d, "Mdc.raise_error(%s) if %s", d->ops.lit_str(d, rules.items[i].msg), rules.items[i].cond));
    md_vec_free(&rules);
    if (c->post_init) d->ops.block(d, &c->post_init->body);
    kw_out(d->w);
    DW(d, "end");
    kw_empty(d->w);
    md_map_each(&c->methods, me) {
        IrFunc *f = me->value;
        if (f->abstract) {
            DW(d, DF(d, "# abstract: %s(%s)", d->ops.mname(d, f->name), params(d, f)));
            kw_empty(d->w);
            continue;
        }
        func(d, f, c);
    }
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!dyn_has_str(d, c->name)) {
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&parts, DF(d, "%s=#{Mdc.repr(@%s)}", fields.items[i]->name, own(d, fields.items[i]->name)));
        define(d, "mdc_str", DF(d, "\"%s(%s)\"", c->name, kit_join(A, &parts, ", ")));
        md_vec_free(&parts);
        kw_empty(d->w);
    }
    if (ir_is_record(c) && !md_map_has(&c->methods, "__eq__")) {
        IrStrs conds = {0}, ats = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            md_vec_push(&conds, DF(d, "Mdc.eq(@%s, other.%s)", own(d, fields.items[i]->name), own(d, fields.items[i]->name)));
            md_vec_push(&ats, DF(d, "@%s", own(d, fields.items[i]->name)));
        }
        define(d, "==(other)",
               DF(d, "other.is_a?(%s) && %s", c->name, conds.count ? kit_join(A, &conds, " && ") : "true"));
        DW(d, "alias eql? ==");
        kw_empty(d->w);
        define(d, "hash", DF(d, "[%s].hash", kit_join(A, &ats, ", ")));
        kw_empty(d->w);
        md_vec_free(&conds);
        md_vec_free(&ats);
    }
    md_vec_free(&fields);
    kw_out(d->w);
    DW(d, "end");
    kw_empty(d->w);
}

static const char *module_text(Dyn *d) {
    const IrModule *m = d->m;
    DW(d, DF(d, "# %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "# Run: ruby %s.rb", m->name));
    DW(d, "require_relative \"mdc\"");
    kw_empty(d->w);
    md_map_each(&m->consts, ce) {
        IrConst *k = ce->value;
        DW(d, DF(d, "%s = %s", d->ops.const_ref(d, k->name), D0(d, k->value)));
    }
    if (m->consts.live) kw_empty(d->w);
    md_map_each(&m->enums, ee) enum_(d, ee->value);
    IrClassVec order = {0};
    ir_class_order(m, &order);
    for (size_t i = 0; i < order.count; ++i) cls(d, order.items[i]);
    md_vec_free(&order);
    IrStrs top = {0}, body = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "#", NULL, false, &top, &body);
    for (size_t i = 0; i < body.count; ++i) DW(d, body.items[i]);
    md_vec_free(&top);
    md_vec_free(&body);
    md_map_each(&m->funcs, fe) {
        IrFunc *f = fe->value;
        if (!f->native) func(d, f, NULL);
    }
    DW(d, "def main");
    kw_in(d->w);
    d->ops.block(d, &m->main);
    kw_out(d->w);
    DW(d, "end");
    kw_empty(d->w);
    DW(d, "Mdc.run { main }");
    return kw_text(d->w);
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    d->reserved = RESERVED;
    d->w = kw_new(A, d->indent_unit);
    DynOps *o = &d->ops;
    o->clash_with_methods = clash_with_methods;
    o->mname = mname;
    o->var = var;
    o->operator_methods = operator_methods;
    o->const_ref = const_ref;
    o->field = field;
    o->new_ = new_;
    o->enum_member = enum_member;
    o->super_call = super_call;
    o->lambda_ = lambda_;
    o->func_ref = func_ref;
    o->call_value = call_value;
    o->rt = rt;
    o->assign = assign;
    o->aug_assign = aug_assign;
    o->for_range_open = for_range_open;
    o->foreach_open = foreach_open;
    o->try_ = try_;
    o->raise_ = raise_;
    o->is_none = is_none;
    o->dict_get = dict_get;
    o->list_get = list_get;
    o->has_key = has_key;
    o->set_has = set_has;
    o->list_lit = list_lit;
    o->set_lit = set_lit;
    o->dict_lit = dict_lit;
    o->lit_str = lit_str;
    o->lit_float = lit_float;
    o->fstring = fstring;
    o->fname = fname;
    o->fpow = fpow;
    o->binop = binop;
    o->listcomp = listcomp;
    o->length = length;
    o->print_ = print_;
    o->builtin = builtin;
    o->bmethod = bmethod;
    o->to_float = to_float;
    dyn_func_names(d);
}

/* ------------------------------------------------------------------------------------------------ the pack */

typedef struct {
    const IrModule *m;
    const char *spec;
    const MdFiles *out;
} EmitCtx;

static void run(void *ctx, BkFail *fail) {
    EmitCtx *c = ctx;
    MdArena A = {0};
    Dyn d;
    setup(&d, &A, c->m, c->spec, fail);
    bk_file(c->out, md_format(&A, "%s.rb", c->m->name), module_text(&d));
    for (size_t i = 0; i < MD_RUNTIME_FILE_COUNT; ++i) bk_file(c->out, md_runtime_files[i].path, md_runtime_files[i].text);
    md_arena_free(&A);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    EmitCtx c = {m, spec_name, out};
    return bk_emit(out, run, &c);
}

static char *native_sig(const IrModule *m, const IrFunc *f) {
    MdArena A = {0};
    BkFail fail;
    Dyn d;
    setup(&d, &A, m, "", &fail);
    char *out = bk_strdup(DF(&d, "def %s(%s)", f->name, params(&d, f)));
    md_arena_free(&A);
    return out;
}

static char *available(const MdHost *host) {
    char *ruby = bk_find_tool(host, (const char *const[]){"ruby", NULL}, NULL);
    if (!ruby) return bk_strdup("no ruby on PATH (install Ruby 2.6+)");
    char *version = host->capture((const char *const[]){ruby, "-e", "print RUBY_VERSION", NULL});
    free(ruby);
    int major = 0, minor = 0;
    if (!version || sscanf(version, "%d.%d", &major, &minor) != 2) {
        free(version);
        return bk_strdup("could not read the Ruby version");
    }
    char *why = NULL;
    if (major < 2 || (major == 2 && minor < 6)) {
        char buf[128];
        snprintf(buf, sizeof buf, "Ruby %s is too old (needs 2.6+)", version);
        why = bk_strdup(buf);
    }
    free(version);
    return why;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *ruby = bk_find_tool(host, (const char *const[]){"ruby", NULL}, NULL);
    const char *tool = bk_keep(ruby ? ruby : "ruby");
    free(ruby);
    return (MdRunCommands){NULL, NULL, bk_argv(tool, bk_keepf("%s/%s.rb", out_dir, project), NULL), NULL};
}

static const char *const TAGS[] = {"rb", NULL};
static const char *const RESERVED_ENTRY[] = {"main", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "ruby", "Ruby", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "#", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
