/* Algodown core -> Julia 1.9+: a port of the reference compiler's languages/julia/backend.py.
 *
 * `int` is Int (64-bit), `float` Float64, lists Vectors (the spec's 0-based indexes go through `Mdc.at`), dicts
 * `OrderedDict`s from the runtime (insertion ordered, like Python's), sets Sets, `None` `nothing`. Classes are
 * structs; methods are functions that dispatch on their first argument (`area(self::Circle)`), so a class that
 * has subclasses gets an abstract type (`AbstractAnimal`) for them to share. Interfaces are duck typed; enums
 * are `@enum`s in a module of their own (`Color.RED`); records get value `==` and `hash`. */
#include "../../core/dynamic.h"

#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const RESERVED[] = {
    "baremodule", "begin", "break", "catch", "const", "continue", "do", "else", "elseif", "end", "export", "false",
    "finally", "for", "function", "global", "if", "import", "let", "local", "macro", "module", "quote", "return",
    "struct", "true", "try", "using", "while", "abstract", "mutable", "primitive", "type", "where", "in", "isa",
    "outer", "length", "haskey", "get", "keys", "values", "collect", "copy", "println", "print", "string",
    "isnothing", "occursin", "startswith", "endswith", "uppercase", "lowercase", "strip", "lstrip", "rstrip", "join",
    "union", "intersect", "setdiff", "issubset", "isdisjoint", "abs", "floor", "ceil", "throw", "rethrow", "vcat",
    "invoke", "typeof", "hash", "nothing", "missing", "Inf", "NaN", "pi", "im", "Int", "Float64", "String", "Bool",
    "Set", "Vector", "Function", "Any", "Nothing", "Symbol", "Tuple", "Mdc", "MdcError", "OrderedDict", "main",
    "self", "eval", "include", NULL};

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i)
        if (md_ends_with(dests->items[i], ".jl")) md_vec_push(out, md_format(A, "include(\"%s\")", dests->items[i]));
}

static const KitPack PACK = {"julia", false, glue};

/* The pack's state: every method name (a local named like one would hide its function), and the type names
 * emitted so far (a struct's fields can only name those). */
typedef struct {
    MdMap methods, defined;
} Julia;

#define J(d) ((Julia *)(d)->lang)

static bool clash_with_methods(Dyn *d) {
    (void)d;
    return true;                                   /* methods are functions too */
}

static const char *var(Dyn *d, const char *name) {
    return md_map_has(&J(d)->methods, name) && !dyn_reserved(d, name) ? DF(d, "%s_", name) : d->ops.ident(d, name);
}

static const char *rt(Dyn *d, const char *fn, const IrStrs *args) {
    return DF(d, "Mdc.%s(%s)", fn, kit_join(d->A, args, ", "));
}

/* ------------------------------------------------------------------------------------------------ types */

static bool has_subclasses(Dyn *d, const IrClass *c) {
    md_map_each(&d->m->classes, ce) {
        const IrClass *o = ce->value;
        if (o->base && IS(o->base->name, c->name)) return true;
    }
    return false;
}

/* The type a class's methods dispatch on: its abstract type when it has subclasses. */
static const char *dispatch(Dyn *d, const char *name) {
    const IrClass *c = md_map_get(&d->m->classes, name);
    if (c->abstract || !has_subclasses(d, c)) return name;
    return DF(d, "Abstract%s", name);
}

/* A Julia type. `decl`: for a struct field, which can only name types already defined. */
static const char *jt(Dyn *d, const IrType *t, bool decl) {
    if (ir_teq(t, T_INT)) return "Int";
    if (ir_teq(t, T_FLOAT)) return "Float64";
    if (ir_teq(t, T_BOOL)) return "Bool";
    if (ir_teq(t, T_STR)) return "String";
    if (ir_teq(t, T_NONE)) return "Nothing";
    switch (t->kind) {
    case TY_LIST: return DF(d, "Vector{%s}", jt(d, t->elem, decl));
    case TY_DICT: {
        const char *k = jt(d, t->elem, decl);
        return DF(d, "OrderedDict{%s, %s}", k, jt(d, t->value, decl));
    }
    case TY_SET: return DF(d, "Set{%s}", jt(d, t->elem, decl));
    case TY_OPT: return DF(d, "Union{%s, Nothing}", jt(d, t->elem, decl));
    case TY_FUNC: return "Function";
    case TY_NAMED: {
        if (md_map_has(&d->m->enums, t->name)) return DF(d, "%s.T", t->name);
        const IrClass *c = md_map_get(&d->m->classes, t->name);
        if (!c || ir_is_interface(c) || (c->tparams.count && !decl)) return "Any";
        const char *dn = dispatch(d, t->name);
        return !decl || md_map_has(&J(d)->defined, dn) ? dn : "Any";
    }
    default: return "Any";
    }
}

/* Whether a type mentions a type variable, looking where the reference's walk over the dataclass fields
 * looks: a named type's arguments and a function type's parameters are tuples, which it doesn't enter. */
static bool has_var(const IrType *t) {
    switch (t->kind) {
    case TY_VAR: return true;
    case TY_LIST:
    case TY_SET:
    case TY_OPT:
    case TY_FUNC: return has_var(t->elem);
    case TY_DICT: return has_var(t->elem) || has_var(t->value);
    default: return false;
    }
}

static bool generic_field(const IrField *f, const IrClass *c) { return c->tparams.count && has_var(f->type); }

/* ------------------------------------------------------------------------------------------------ declarations */

static IrStrs params(Dyn *d, const IrFunc *f) {
    IrStrs out = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&out, d->ops.var(d, f->params.items[i]->name));
    return out;
}

static void func(Dyn *d, const IrFunc *f, const IrClass *owner) {
    dyn_doc(d, f->doc, "#");
    IrStrs ps = params(d, f);
    IrStrs all = {0};
    const char *name;
    if (!owner) {
        name = d->ops.fname(d, f->name);
    } else if (f->static_) {
        name = d->ops.mname(d, f->name);
        md_vec_push(&all, DF(d, "::Type{%s}", owner->name));
    } else {
        const char *op = dyn_operator_method(f->name);
        name = op && IS(op, "==") ? DF(d, "Base.:(%s)", op) : op ? DF(d, "Base.:%s", op)
             : IS(f->name, "__str__") ? "Base.string" : d->ops.mname(d, f->name);
        md_vec_push(&all, DF(d, "self::%s", dispatch(d, owner->name)));
    }
    for (size_t i = 0; i < ps.count; ++i) md_vec_push(&all, ps.items[i]);
    DW(d, DF(d, "function %s(%s)", name, kit_join(d->A, &all, ", ")));
    md_vec_free(&ps);
    md_vec_free(&all);
    kw_in(d->w);
    d->ops.block(d, &f->body);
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
    dyn_doc(d, c->doc, "#");
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!c->abstract) {
        const char *dn = dispatch(d, c->name);
        const char *parent = !IS(dn, c->name) ? dn : c->base ? dispatch(d, c->base->name) : NULL;
        const char *kind = ir_is_record(c) && !c->post_init ? "struct" : "mutable struct";
        DW(d, DF(d, "%s %s%s", kind, c->name, parent ? DF(d, " <: %s", parent) : ""));
        md_map_set(&J(d)->defined, c->name, NULL);
        kw_in(d->w);
        for (size_t i = 0; i < fields.count; ++i) {
            const IrField *f = fields.items[i];
            DW(d, DF(d, "%s::%s", d->ops.ident(d, f->name), generic_field(f, c) ? "Any" : jt(d, f->type, true)));
        }
        IrFields order = {0};
        dyn_ctor_order(d, c->name, &order);
        /* the fields are flattened, so the constructor runs the base classes' rules and __post_init__ first */
        MD_VEC(const IrClass *) chain = {0};
        for (const IrClass *cur = c; cur; cur = cur->base ? md_map_get(&d->m->classes, cur->base->name) : NULL)
            md_vec_push(&chain, cur);
        DynRules *rules = md_alloc(A, sizeof(DynRules) * (chain.count ? chain.count : 1));
        bool any = false;
        for (size_t i = chain.count; i-- > 0;) {
            size_t k = chain.count - 1 - i;
            rules[k] = (DynRules){0};
            d->ops.rules(d, chain.items[i], &rules[k]);
            if (rules[k].count || chain.items[i]->post_init) any = true;
        }
        bool same = order.count == fields.count;
        for (size_t i = 0; same && i < order.count; ++i)
            if (!IS(order.items[i]->name, fields.items[i]->name)) same = false;
        if (!same || any) {
            kw_empty(d->w);
            IrStrs on = {0}, fn = {0};
            for (size_t i = 0; i < order.count; ++i) md_vec_push(&on, d->ops.var(d, order.items[i]->name));
            for (size_t i = 0; i < fields.count; ++i) md_vec_push(&fn, d->ops.var(d, fields.items[i]->name));
            DW(d, DF(d, "function %s(%s)", c->name, kit_join(A, &on, ", ")));
            kw_in(d->w);
            DW(d, DF(d, "self = new(%s)", kit_join(A, &fn, ", ")));
            for (size_t k = 0; k < chain.count; ++k) {
                const IrClass *owner = chain.items[chain.count - 1 - k];
                for (size_t r = 0; r < rules[k].count; ++r)
                    DW(d, DF(d, "%s && throw(MdcError(%s))", rules[k].items[r].cond, d->ops.lit_str(d, rules[k].items[r].msg)));
                if (owner->post_init) d->ops.block(d, &owner->post_init->body);
            }
            DW(d, "return self");
            kw_out(d->w);
            DW(d, "end");
            md_vec_free(&on);
            md_vec_free(&fn);
        }
        for (size_t k = 0; k < chain.count; ++k) md_vec_free(&rules[k]);
        md_vec_free(&chain);
        md_vec_free(&order);
        kw_out(d->w);
        DW(d, "end");
        kw_empty(d->w);
    }
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (f->abstract) {
            IrStrs ps = params(d, f);
            MdBuf rest = {0};
            md_buf_put(&rest, "");
            for (size_t i = 0; i < ps.count; ++i) md_buf_printf(&rest, ", %s", ps.items[i]);
            DW(d, DF(d, "# abstract: %s(self%s)", d->ops.mname(d, f->name), rest.data));
            md_buf_free(&rest);
            md_vec_free(&ps);
            kw_empty(d->w);
            continue;
        }
        func(d, f, c);
    }
    if (!c->abstract && !dyn_has_str(d, c->name)) {
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&parts, DF(d, "%s=$(Mdc.repr(self.%s))", fields.items[i]->name, d->ops.ident(d, fields.items[i]->name)));
        DW(d, DF(d, "Base.string(self::%s) = \"%s(%s)\"", c->name, c->name, kit_join(A, &parts, ", ")));
        kw_empty(d->w);
        md_vec_free(&parts);
    }
    if (ir_is_record(c) && !c->abstract) {
        IrStrs names = {0};
        for (size_t i = 0; i < fields.count; ++i) md_vec_push(&names, d->ops.ident(d, fields.items[i]->name));
        if (!md_map_has(&c->methods, "__eq__")) {
            IrStrs conds = {0}, as = {0};
            for (size_t i = 0; i < names.count; ++i) {
                md_vec_push(&conds, DF(d, "a.%s == b.%s", names.items[i], names.items[i]));
                md_vec_push(&as, DF(d, "a.%s", names.items[i]));
            }
            DW(d, DF(d, "Base.:(==)(a::%s, b::%s) = %s", c->name, c->name, conds.count ? kit_join(A, &conds, " && ") : "true"));
            DW(d, DF(d, "Base.hash(a::%s, h::UInt) = hash((%s%s), h)", c->name, kit_join(A, &as, ", "),
                     names.count == 1 ? "," : ""));
            md_vec_free(&conds);
            md_vec_free(&as);
        } else {
            DW(d, DF(d, "Base.hash(a::%s, h::UInt) = h", c->name));
        }
        kw_empty(d->w);
        md_vec_free(&names);
    }
    md_vec_free(&fields);
}

/* ------------------------------------------------------------------------------------------------ names, calls */

static const char *self_ref_code(Dyn *d) {
    (void)d;
    return "self";
}

static const char *field(Dyn *d, const char *obj, const char *name) { return DF(d, "%s.%s", obj, d->ops.ident(d, name)); }

static const char *prepend_join(Dyn *d, const char *first, const IrStrs *rest) {
    IrStrs all = {0};
    md_vec_push(&all, first);
    for (size_t i = 0; i < rest->count; ++i) md_vec_push(&all, rest->items[i]);
    const char *s = kit_join(d->A, &all, ", ");
    md_vec_free(&all);
    return s;
}

static const char *mcall(Dyn *d, const char *obj, const char *meth, const IrStrs *args) {
    return DF(d, "%s(%s)", meth, prepend_join(d, obj, args));
}

static DEx method_call(Dyn *d, const IrNode *x) {
    if (IS(x->method, "__str__")) return (DEx){DF(d, "string(%s)", D0(d, x->obj)), A_};
    return dyn_base_method_call(d, x);
}

static bool operator_methods(Dyn *d) {
    (void)d;
    return true;
}

static const char *new_(Dyn *d, const char *cls, const IrStrs *args) {
    return DF(d, "%s(%s)", cls, kit_join(d->A, args, ", "));
}

static const char *static_call(Dyn *d, const char *cls, const char *meth, const IrStrs *args) {
    return DF(d, "%s(%s)", meth, prepend_join(d, cls, args));
}

static const char *enum_member(Dyn *d, const char *enum_, const char *member) { return DF(d, "%s.%s", enum_, member); }

static const char *const_ref(Dyn *d, const char *name) { return d->ops.ident(d, name); }

static const char *super_call(Dyn *d, const IrNode *x) {
    IrStrs args = dyn_exprs(d, &x->args);
    const char *op = dyn_operator_method(x->method);
    const char *fn = op ? DF(d, "(%s)", op) : IS(x->method, "__str__") ? "string" : d->ops.mname(d, x->method);
    MdBuf sig = {0};
    md_buf_put(&sig, dispatch(d, x->base));
    for (size_t i = 0; i < args.count; ++i) md_buf_put(&sig, ", Any");
    const char *s = DF(d, "invoke(%s, Tuple{%s}, %s)", fn, sig.data, prepend_join(d, "self", &args));
    md_buf_free(&sig);
    md_vec_free(&args);
    return s;
}

static const char *lambda_(Dyn *d, const IrStrs *ps, const char *body, const IrNode *x) {
    (void)x;
    if (ps->count == 1) return DF(d, "%s -> %s", ps->items[0], body);
    return DF(d, "(%s) -> %s", kit_join(d->A, ps, ", "), body);
}

static const char *func_ref(Dyn *d, const char *name, const IrNode *x) {
    (void)d;
    (void)x;
    return name;
}

static const char *call_value(Dyn *d, const char *f, const IrStrs *args) {
    return DF(d, "%s(%s)", f, kit_join(d->A, args, ", "));
}

/* ------------------------------------------------------------------------------------------------ statements */

static const char *if_open(Dyn *d, const char *c) { return DF(d, "if %s", c); }
static const char *elif_open(Dyn *d, const char *c) { return DF(d, "elseif %s", c); }

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *obj = DE(d, target->obj, A_);
        const char *index = D0(d, target->index);
        d->ops.line(d, DF(d, "%s[%s] = %s", obj, index, D0(d, value)));
    } else {
        dyn_base_assign(d, target, value);
    }
}

static void aug_assign(Dyn *d, const IrNode *s) {
    const IrNode *t = s->target;
    if (t->k != IR_INDEX) {
        if (IS(s->op, "+") && ir_teq(t->ty, T_STR)) {
            const char *target = D0(d, t);
            d->ops.line(d, DF(d, "%s *= %s", target, D0(d, s->value)));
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

static const char *list_extend(Dyn *d, const char *xs, const char *ys) { return DF(d, "append!(%s, %s)", xs, ys); }

static const char *for_range_open(Dyn *d, const IrNode *s) {
    const char *v = d->ops.var(d, s->var);
    const char *start = DE(d, s->start, PREC_ADD);
    const char *stop = DE(d, s->stop, PREC_ADD + 1);
    if (s->has_step_const) {
        /* stop-1 would wrap around at typemin(Int) (stop+1 at typemax): a stop that is not a constant goes through
         * Mdc.below (Mdc.above), which holds it there, and with a start that is not a constant either, which could
         * start there, the whole range goes through Mdc.until */
        int64_t k = s->step_const;
        if (!kit_const_bound(s->stop) && !kit_const_bound(s->start)) {
            const char *a = D0(d, s->start), *b = D0(d, s->stop);
            if (k == 1) return DF(d, "for %s in Mdc.until(%s, %s)", v, a, b);
            return DF(d, "for %s in Mdc.until(%s, %lld, %s)", v, a, (long long)k, b);
        }
        const char *last = kit_const_bound(s->stop) ? DF(d, "%s%s", stop, k > 0 ? "-1" : "+1")
                                                    : DF(d, "Mdc.%s(%s)", k > 0 ? "below" : "above", D0(d, s->stop));
        if (k == 1) return DF(d, "for %s in %s:%s", v, start, last);
        return DF(d, "for %s in %s:%lld:%s", v, start, (long long)k, last);
    }
    const char *a = D0(d, s->start);
    const char *b = D0(d, s->stop);
    return DF(d, "for %s in Mdc.range(%s, %s, %s)", v, a, b, D0(d, s->step));
}

static const char *foreach_open(Dyn *d, const IrNode *s) {
    const char *it = D0(d, s->iter);
    if (IS(s->kind, "items"))
        return DF(d, "for (%s, %s) in %s", d->ops.var(d, s->vars.items[0]), d->ops.var(d, s->vars.items[1]), it);
    const char *src = IS(s->kind, "list") ? it : IS(s->kind, "str") ? DF(d, "Mdc.chars(%s)", it)
                    : IS(s->kind, "keys") ? DF(d, "keys(%s)", it) : DF(d, "values(%s)", it);
    return DF(d, "for %s in %s", d->ops.var(d, s->vars.items[0]), src);
}

static const char *continue_(Dyn *d) {
    (void)d;
    return "continue";
}

static const char *raise_(Dyn *d, const char *msg) { return DF(d, "throw(MdcError(%s))", msg); }

static void try_(Dyn *d, const IrNode *s) {
    const char *v = s->var ? d->ops.var(d, s->var) : "e";
    DW(d, "try");
    kw_in(d->w);
    d->ops.block(d, &s->body);
    kw_out(d->w);
    DW(d, DF(d, "catch %s", v));
    kw_in(d->w);
    DW(d, DF(d, "%s isa MdcError || rethrow()", v));
    d->ops.block(d, &s->handler);
    kw_out(d->w);
    DW(d, "end");
}

/* ------------------------------------------------------------------------------------------------ expressions */

static const char *lit_str(Dyn *d, const char *s) { return kit_replace(d->A, dyn_base_lit_str(d, s), "$", "\\$"); }

static const char *lit_float(Dyn *d, double v) {
    if (isinf(v)) return v > 0 ? "Inf" : "-Inf";
    if (isnan(v)) return "NaN";
    return kit_repr_float(d->A, v);
}

static const char *concat(Dyn *d, const char *a, const char *b) { return DF(d, "%s * %s", a, b); }

static DEx fpow(Dyn *d, const char *a, const char *b) { return (DEx){DF(d, "%s^%s", a, b), PREC_POW}; }

static DEx binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    if (IS(op, "+") && ty->kind == TY_LIST) {
        const char *l = D0(d, left);
        return (DEx){DF(d, "vcat(%s, %s)", l, D0(d, right)), A_};
    }
    return dyn_base_binop(d, op, left, right, ty);
}

static DEx compare(Dyn *d, const IrNode *x) {
    bool not_in = IS(x->op, "not in");
    if (IS(x->op, "in") || not_in) {
        const IrType *rt_ = x->right->ty;
        const char *s;
        if (rt_->kind == TY_DICT) {
            const char *r = D0(d, x->right);
            s = DF(d, "haskey(%s, %s)", r, D0(d, x->left));
        } else if (rt_->kind == TY_SET || rt_->kind == TY_LIST) {
            const char *l = DE(d, x->left, PREC_CMP + 1);
            s = DF(d, "%s in %s", l, DE(d, x->right, PREC_CMP + 1));
            return not_in ? (DEx){DF(d, "!(%s)", s), PREC_NOT} : (DEx){s, PREC_CMP};
        } else {
            const char *l = D0(d, x->left);
            s = DF(d, "occursin(%s, %s)", l, D0(d, x->right));
        }
        return not_in ? (DEx){DF(d, "!%s", s), PREC_NOT} : (DEx){s, A_};
    }
    return d->ops.cmp_op(d, x->op, x->left, x->right);   /* Julia's == compares lists, dicts and sets by value */
}

static const char *is_none(Dyn *d, const char *v, bool negate) { return DF(d, "%sisnothing(%s)", negate ? "!" : "", v); }

static DEx e_(Dyn *d, const IrNode *x) {
    if (x->k == IR_ISNONE) return (DEx){d->ops.is_none(d, D0(d, x->operand), x->negate), x->negate ? PREC_NOT : A_};
    if (x->k == IR_COPYOF) {
        const IrType *inner = x->ty->kind == TY_LIST || x->ty->kind == TY_SET ? x->ty->elem : x->ty->value;
        if (ir_is_collection(inner)) return (DEx){RT(d, "copy", D0(d, x->operand)), A_};
        return (DEx){DF(d, "copy(%s)", D0(d, x->operand)), A_};
    }
    return dyn_base_e_(d, x);
}

static const char *dict_get(Dyn *d, const char *dict, const char *key) { return DF(d, "%s[%s]", dict, key); }
static const char *has_key(Dyn *d, const char *dict, const char *key) { return DF(d, "haskey(%s, %s)", dict, key); }

static const char *list_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    return DF(d, "%s[%s]", jt(d, ty->elem, false), kit_join(d->A, elems, ", "));
}

static const char *set_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    const char *items = elems->count ? DF(d, "[%s]", kit_join(d->A, elems, ", ")) : "";
    return DF(d, "Set{%s}(%s)", jt(d, ty->elem, false), items);
}

static const char *dict_lit(Dyn *d, const IrStrs *keys, const IrStrs *values, const IrType *ty) {
    IrStrs pairs = {0};
    for (size_t i = 0; i < keys->count; ++i) md_vec_push(&pairs, DF(d, "%s => %s", keys->items[i], values->items[i]));
    const char *k = jt(d, ty->elem, false);
    const char *s = DF(d, "OrderedDict{%s, %s}(%s)", k, jt(d, ty->value, false), kit_join(d->A, &pairs, ", "));
    md_vec_free(&pairs);
    return s;
}

static const char *error_message(Dyn *d, const char *v) { return DF(d, "%s.message", v); }

static const char *fstring(Dyn *d, const IrNode *x) {
    MdBuf out = {0};
    md_buf_putc(&out, '"');
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            const char *lit = d->ops.lit_str(d, part->text);
            md_buf_printf(&out, "%.*s", (int)(strlen(lit) - 2), lit + 1);
        } else {
            md_buf_printf(&out, "$(%s)", d->ops.fmt(d, part->expr, part->spec));
        }
    }
    md_buf_putc(&out, '"');
    char *s = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return s;
}

static const char *listcomp(Dyn *d, const IrNode *x) {
    const char *v = d->ops.var(d, x->var);
    const char *src = d->ops.comp_source(d, x);
    const char *cond = x->cond ? DF(d, " if %s", D0(d, x->cond)) : "";
    const char *elem = D0(d, x->elem);
    return DF(d, "%s[%s for %s in %s%s]", jt(d, x->ty->elem, false), elem, v, src, cond);
}

static const char *comp_source(Dyn *d, const IrNode *x) {
    if (ir_teq(x->iter->ty, T_STR)) return DF(d, "Mdc.chars(%s)", D0(d, x->iter));
    return D0(d, x->iter);
}

static const char *length(Dyn *d, const char *v, const char *kind) {
    (void)kind;
    return DF(d, "length(%s)", v);
}

static const char *print_(Dyn *d, const IrNode *x) {
    if (x->args.count == 1 && ir_teq(x->args.items[0]->ty, T_STR)) return DF(d, "println(%s)", D0(d, x->args.items[0]));
    return dyn_base_print_(d, x);
}

static const char *to_float(Dyn *d, const char *v) { return DF(d, "Float64(%s)", v); }

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    if (IS(n, "abs")) return (DEx){DF(d, "abs(%s)", D0(d, a->items[0])), A_};
    if (IS(n, "floor") || IS(n, "ceil")) return (DEx){DF(d, "%s(Int, %s)", n, D0(d, a->items[0])), A_};
    if (IS(n, "int") && ir_teq(a->items[0]->ty, T_BOOL)) return (DEx){DF(d, "Int(%s)", D0(d, a->items[0])), A_};
    if (IS(n, "enum_name")) return (DEx){DF(d, "String(Symbol(%s))", D0(d, a->items[0])), A_};
    if (IS(n, "enum_value")) return (DEx){DF(d, "Int(%s)", D0(d, a->items[0])), A_};
    if (IS(n, "set")) {
        const char *t = jt(d, x->ty->elem, false);
        return (DEx){DF(d, "Set{%s}(%s)", t, D0(d, a->items[0])), A_};
    }
    if (IS(n, "set_items")) return (DEx){DF(d, "collect(%s)", D0(d, a->items[0])), A_};
    if (IS(n, "range")) {
        IrStrs args = dyn_exprs(d, a);
        const char *s = d->ops.rt(d, "range", &args);
        md_vec_free(&args);
        return (DEx){s, A_};
    }
    return dyn_base_builtin(d, x);
}

static DEx bmethod(Dyn *d, const IrNode *x) {
    const IrNode *o = x->obj;
    const char *n = x->name;
    const IrList *a = &x->args;
    const char *O = D0(d, o);
    IrStrs args = dyn_exprs(d, a);
    const char *a0 = args.count ? args.items[0] : NULL;
    DEx out = {0};
    if (IS(x->recv, "str")) {
        if (IS(n, "upper")) out = (DEx){DF(d, "uppercase(%s)", O), A_};
        else if (IS(n, "lower")) out = (DEx){DF(d, "lowercase(%s)", O), A_};
        else if (IS(n, "strip") || IS(n, "lstrip") || IS(n, "rstrip")) out = (DEx){DF(d, "String(%s(%s))", n, O), A_};
        else if (IS(n, "startswith")) out = (DEx){DF(d, "startswith(%s, %s)", O, a0), A_};
        else if (IS(n, "endswith")) out = (DEx){DF(d, "endswith(%s, %s)", O, a0), A_};
        else if (IS(n, "join")) out = (DEx){DF(d, "join(%s, %s)", a0, O), A_};
        else if (IS(n, "split") && !a->count) out = (DEx){RT(d, "str_split_ws", O), A_};
        else {
            IrStrs all = {0};
            md_vec_push(&all, O);
            for (size_t i = 0; i < args.count; ++i) md_vec_push(&all, args.items[i]);
            out = (DEx){d->ops.rt(d, DF(d, "str_%s", n), &all), A_};
            md_vec_free(&all);
        }
    } else if (IS(x->recv, "list") || IS(x->recv, "set")) {
        static const char *const LIST[][2] = {{"append", "push!"}, {"extend", "append!"}, {"clear", "empty!"},
                                               {"reverse", "reverse!"}};
        static const char *const SET[][2] = {{"add", "push!"}, {"discard", "delete!"}, {"clear", "empty!"},
                                              {"update", "union!"}, {"union", "union"}, {"intersection", "intersect"},
                                              {"difference", "setdiff"}, {"issubset", "issubset"},
                                              {"isdisjoint", "isdisjoint"}};
        bool list = IS(x->recv, "list");
        const char *simple = NULL;
        size_t count = list ? sizeof LIST / sizeof *LIST : sizeof SET / sizeof *SET;
        for (size_t i = 0; i < count; ++i)
            if (IS((list ? LIST : SET)[i][0], n)) simple = (list ? LIST : SET)[i][1];
        IrStrs all = {0};
        md_vec_push(&all, O);
        for (size_t i = 0; i < args.count; ++i) md_vec_push(&all, args.items[i]);
        if (simple) out = (DEx){DF(d, "%s(%s)", simple, kit_join(d->A, &all, ", ")), A_};
        else if (list && IS(n, "count")) out = (DEx){d->ops.rt(d, "count_of", &all), A_};
        else if (list) out = (DEx){d->ops.rt(d, n, &all), A_};
        else if (IS(n, "issuperset")) out = (DEx){DF(d, "issubset(%s, %s)", a0, O), A_};
        else out = (DEx){d->ops.rt(d, DF(d, "set_%s", n), &all), A_};
        md_vec_free(&all);
    } else if (IS(n, "get")) {
        out = (DEx){DF(d, "get(%s, %s, %s)", O, a0, args.items[1]), A_};
    } else if (IS(n, "keys") || IS(n, "values")) {
        out = (DEx){DF(d, "%s(%s)", n, O), A_};
    } else if (IS(n, "clear")) {
        out = (DEx){DF(d, "empty!(%s)", O), A_};
    } else {
        IrStrs all = {0};
        md_vec_push(&all, O);
        for (size_t i = 0; i < args.count; ++i) md_vec_push(&all, args.items[i]);
        out = (DEx){d->ops.rt(d, DF(d, "dict_%s", n), &all), A_};
        md_vec_free(&all);
    }
    md_vec_free(&args);
    return out;
}

/* ------------------------------------------------------------------------------------------------ module */

static void write(Dyn *d, const MdFiles *out) {
    const IrModule *m = d->m;
    DW(d, DF(d, "# %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "# Run: julia %s.jl", m->name));
    DW(d, "include(\"mdc.jl\")");
    DW(d, "using .Mdc: MdcError, OrderedDict");
    kw_empty(d->w);
    md_map_each(&m->consts, ce) {
        IrConst *k = ce->value;
        const char *name = d->ops.ident(d, k->name);
        DW(d, DF(d, "const %s = %s", name, D0(d, k->value)));
    }
    if (m->consts.live) kw_empty(d->w);
    md_map_each(&m->enums, ee) {
        const IrEnum *e = ee->value;
        dyn_doc(d, e->doc, "#");
        DW(d, DF(d, "module %s", e->name));
        IrStrs members = {0};
        for (size_t i = 0; i < e->members.count; ++i)
            md_vec_push(&members, DF(d, "%s=%lld", e->members.items[i].name, (long long)e->members.items[i].value));
        DW(d, DF(d, "    @enum T %s", kit_join(d->A, &members, " ")));
        md_vec_free(&members);
        DW(d, "end");
        kw_empty(d->w);
    }
    /* abstract types first: a struct's fields and every method can then name them */
    IrClassVec order = {0};
    ir_class_order(m, &order);
    bool any_abstract = false;
    for (size_t i = 0; i < order.count; ++i) {
        const IrClass *c = order.items[i];
        if (ir_is_interface(c) || !(c->abstract || has_subclasses(d, c))) continue;
        const char *base = c->base ? DF(d, " <: %s", dispatch(d, c->base->name)) : "";
        DW(d, DF(d, "abstract type %s%s end", dispatch(d, c->name), base));
        md_map_set(&J(d)->defined, dispatch(d, c->name), NULL);
        any_abstract = true;
    }
    if (any_abstract) kw_empty(d->w);
    for (size_t i = 0; i < order.count; ++i) cls(d, order.items[i]);
    md_vec_free(&order);
    dyn_native_body(d, &PACK, "#");
    md_map_each(&m->funcs, fe) {
        IrFunc *f = fe->value;
        if (!f->native) func(d, f, NULL);
    }
    DW(d, "function main()");
    kw_in(d->w);
    d->ops.block(d, &m->main);
    kw_out(d->w);
    DW(d, "end");
    kw_empty(d->w);
    DW(d, "Mdc.run(main)");
    bk_file(out, DF(d, "%s.jl", m->name), kw_text(d->w));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.jl");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Julia *j = md_alloc(A, sizeof(Julia));
    memset(j, 0, sizeof *j);
    md_map_each(&m->classes, ce) {
        const IrClass *c = ce->value;
        md_map_each(&c->methods, me) md_map_set(&j->methods, me->key, NULL);
    }
    d->lang = j;
    d->indent_unit = "    ";
    d->reserved = RESERVED;
    d->NONE_LIT = "nothing";
    d->w = kw_new(A, d->indent_unit);
    DynOps *o = &d->ops;
    o->clash_with_methods = clash_with_methods;
    o->var = var;
    o->rt = rt;
    o->self_ref_code = self_ref_code;
    o->field = field;
    o->mcall = mcall;
    o->method_call = method_call;
    o->operator_methods = operator_methods;
    o->new_ = new_;
    o->static_call = static_call;
    o->enum_member = enum_member;
    o->const_ref = const_ref;
    o->super_call = super_call;
    o->lambda_ = lambda_;
    o->func_ref = func_ref;
    o->call_value = call_value;
    o->if_open = if_open;
    o->elif_open = elif_open;
    o->assign = assign;
    o->aug_assign = aug_assign;
    o->list_extend = list_extend;
    o->for_range_open = for_range_open;
    o->foreach_open = foreach_open;
    o->continue_ = continue_;
    o->raise_ = raise_;
    o->try_ = try_;
    o->lit_str = lit_str;
    o->lit_float = lit_float;
    o->concat = concat;
    o->fpow = fpow;
    o->binop = binop;
    o->compare = compare;
    o->is_none = is_none;
    o->e_ = e_;
    o->dict_get = dict_get;
    o->has_key = has_key;
    o->list_lit = list_lit;
    o->set_lit = set_lit;
    o->dict_lit = dict_lit;
    o->error_message = error_message;
    o->fstring = fstring;
    o->listcomp = listcomp;
    o->comp_source = comp_source;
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

static const char *sig(Dyn *d, const IrFunc *f) {
    IrStrs names = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&names, f->params.items[i]->name);
    const char *s = DF(d, "function %s(%s)", f->name, kit_join(d->A, &names, ", "));
    md_vec_free(&names);
    return s;
}

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, sig); }

static char *available(const MdHost *host) {
    char *jl = bk_find_tool(host, (const char *const[]){"julia", NULL}, NULL);
    if (!jl) return bk_strdup("no julia on PATH (install Julia 1.9+)");
    char *version = host->capture((const char *const[]){jl, "--startup-file=no", "-e", "print(VERSION)", NULL});
    free(jl);
    int major = 0, minor = 0;
    char buf[200];
    char *why = NULL;
    if (!version || sscanf(version, "%d.%d", &major, &minor) != 2) {
        snprintf(buf, sizeof buf, "can't tell the Julia version ('%s'); needs 1.9+", version ? version : "");
        why = bk_strdup(buf);
    } else if (major < 1 || (major == 1 && minor < 9)) {
        snprintf(buf, sizeof buf, "Julia %s is too old (needs 1.9+)", version);
        why = bk_strdup(buf);
    }
    free(version);
    return why;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *jl = bk_find_tool(host, (const char *const[]){"julia", NULL}, NULL);
    const char *tool = bk_keep(jl ? jl : "julia");
    free(jl);
    return (MdRunCommands){NULL, NULL, bk_argv(tool, "--startup-file=no", bk_keepf("%s/%s.jl", out_dir, project), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", NULL};
static const char *const TAGS[] = {"jl", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "julia", "Julia", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "#", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
