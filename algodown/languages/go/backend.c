/* Algodown core -> Go 1.18+: one package `main` (main.go, the runtime mdc.go and go.mod). A port of the reference
 * compiler's languages/go/backend.py.
 *
 * Go has no inheritance, so: a class's struct holds its inherited fields too, every class runs its inherited methods
 * (copied), and a class with subclasses, an abstract class or an interface becomes a Go interface (fields reached
 * through generated accessors). Records are value structs, enums typed int constants with `String()`, optionals
 * `Option[T]`, dicts an insertion-ordered `*Dict[K, V]`, `Mut[...]` parameters pointers. Functions that can raise
 * return `(T, error)`; a call that can fail is hoisted into `v, err := ...; if err != nil { return ..., err }` right
 * before the statement that uses it.
 *
 * The reference hoists by rewriting (a copy of) the IR in place. Here the IR stays as the checker made it: a hoisted
 * expression is recorded in a table (node -> the temporary that replaced it) that every later read of the IR goes
 * through, so methods printed again for each subclass see what the reference sees. */
#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const MATH_FUNCS[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                         "sinh", "cosh", "tanh", "atan2", NULL};
static const char *const NAMES[][2] = {
    {"__add__", "op_add"}, {"__sub__", "op_sub"}, {"__mul__", "op_mul"}, {"__truediv__", "op_div"},
    {"__lt__", "op_lt"}, {"__le__", "op_le"}, {"__gt__", "op_gt"}, {"__ge__", "op_ge"}, {"__eq__", "MdcEq"},
    {"__str__", "String"}};
static const char *const KEYWORDS[] = {
    "_", "break", "default", "func", "interface", "select", "case", "defer", "go", "map", "struct", "chan", "else",
    "goto", "package", "switch", "const", "fallthrough", "if", "range", "type", "continue", "for", "import", "return",
    "var", "len", "cap", "append", "copy", "new", "make", "string", "int", "error", "true", "false", "nil", "print",
    "println", "panic", "close", "delete", "any", "bool", "float64", "int64", "recover", "uint64", "out",
    "fmt", "os", "math", /* the packages main.go imports */
    NULL};
/* The packages and Go's own names that mdc.go uses: a function can't have one of these names, a variable can. */
static const char *const RUNTIME_NAMES[] = {"big", "bufio", "byte", "clear", "complex", "imag", "init", "max", "min", "real",
                                            "reflect", "rune", "sort", "strconv", "strings", "uint8", "unicode", "utf8", NULL};

typedef struct {
    MdMap runtime_names;         /* mdc.go is in the same package as the generated code: its top-level names */
    MdMap repl;                  /* "%p" of a hoisted node -> the Raw node that replaced it */
    MdMap env;                   /* type parameter -> const IrType * (inherited methods of generic bases) */
    MdMap mutparams, used, read;
    const IrClass *self_cls;
    const char *err_return;      /* how a failing call propagates in the current function */
    bool fails;
    const IrType *ret_type;
    int tmp;
    bool uses_math;
    bool uses_now;               /* the program needs mdcNow() */
} Go;

#define GO(d) ((Go *)(d)->lang)

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

static const char *go_name(const char *name) {
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    return name;
}

static const char *ident(Dyn *d, const char *n) {
    /* Keep the predeclared recover visible to main's panic handler, while
     * placing recover, recover_, and later names in distinct slots. */
    if (md_starts_with(n, "recover")) {
        const char *suffix = n + sizeof "recover" - 1;
        if (suffix[strspn(suffix, "_")] == '\0') return DF(d, "%s_", n);
    }
    bool taken = in_list(KEYWORDS, n) || md_map_has(&GO(d)->runtime_names, n) || dyn_hides_function(d, n, RUNTIME_NAMES);
    return taken ? DF(d, "%s_", n) : n;
}

static const char *gs(Dyn *d, const char *s) { return dyn_json_str(d->A, s); }

/* n[:1].upper() + n[1:] */
static const char *cap(Dyn *d, const char *n) {
    char *s = md_format(d->A, "%s", n);
    if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 'a' + 'A');
    return s;
}

/* str.capitalize() (ASCII names) */
static const char *capitalize(Dyn *d, const char *n) {
    char *s = md_format(d->A, "%s", n);
    for (char *p = s; *p; ++p) *p = (char)tolower((unsigned char)*p);
    if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 'a' + 'A');
    return s;
}

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }

static void set_add(MdMap *set, const char *name) {
    if (!md_map_has(set, name)) md_map_set(set, name, NULL);
}

static void set_clear(MdMap *set) {
    md_map_free(set);
    memset(set, 0, sizeof *set);
}

/* ------------------------------------------------------------------------------------------------ the IR as rewritten */

static const char *key_of(Dyn *d, const IrNode *x) { return DF(d, "%p", (const void *)x); }

/* The node as it now stands: a hoisted expression reads as its temporary. */
static IrNode *R(Dyn *d, IrNode *x) {
    if (!x) return NULL;
    IrNode *r = md_map_get(&GO(d)->repl, key_of(d, x));
    return r ? r : x;
}

static void replace(Dyn *d, IrNode *slot, IrNode *now) {
    if (slot && now != R(d, slot)) md_map_set(&GO(d)->repl, key_of(d, slot), now);
}

static void walk_into(Dyn *d, IrNode *x, IrList *out) {
    x = R(d, x);
    if (!x) return;
    md_vec_push(out, x);
    if (x->k == IR_RAW) return;
    IrList kids = {0};
    ir_children(x, &kids);
    for (size_t i = 0; i < kids.count; ++i) walk_into(d, kids.items[i], out);
    md_vec_free(&kids);
}

/* check.walk over the rewritten IR */
static void walk(Dyn *d, IrNode *const *nodes, size_t count, IrList *out) {
    for (size_t i = 0; i < count; ++i) walk_into(d, nodes[i], out);
}

static void names_used(Dyn *d, const IrList *stmts, MdMap *out) {
    IrList nodes = {0};
    walk(d, stmts->items, stmts->count, &nodes);
    for (size_t i = 0; i < nodes.count; ++i) {
        if (nodes.items[i]->k == IR_NAME) set_add(out, nodes.items[i]->id);
        if (nodes.items[i]->k == IR_ERRORMESSAGE) set_add(out, nodes.items[i]->var);
    }
    md_vec_free(&nodes);
}

/* Like names_used, but a name that is only ever assigned (`x = ...`) doesn't count: Go says "declared and not used"
 * for it. */
static void names_read(Dyn *d, const IrList *stmts, MdMap *out) {
    IrList nodes = {0};
    walk(d, stmts->items, stmts->count, &nodes);
    IrList targets = {0};
    for (size_t i = 0; i < nodes.count; ++i)
        if (nodes.items[i]->k == IR_ASSIGN && nodes.items[i]->target->k == IR_NAME)
            md_vec_push(&targets, nodes.items[i]->target);
    for (size_t i = 0; i < nodes.count; ++i) {
        IrNode *n = nodes.items[i];
        if (n->k == IR_NAME) {
            bool target = false;
            for (size_t j = 0; j < targets.count && !target; ++j) target = targets.items[j] == n;
            if (!target) set_add(out, n->id);
        }
        if (n->k == IR_ERRORMESSAGE) set_add(out, n->var);
    }
    md_vec_free(&targets);
    md_vec_free(&nodes);
}

static bool ends(const IrList *body) {
    if (!body->count) return false;
    IrKind k = body->items[body->count - 1]->k;
    return k == IR_RETURN || k == IR_RAISE;
}

static bool all_return(const IrNode *m) {
    for (size_t i = 0; i < m->cases.count; ++i)
        if (!ends(m->cases.items[i].body)) return false;
    return true;
}

/* ------------------------------------------------------------------------------------------------ classes & types */

static IrClass *cls(Dyn *d, const char *name) { return md_map_get(&d->m->classes, name); }

static bool is_poly(Dyn *d, const char *name) { return ir_is_polymorphic(d->m, name); }

static const char *iface_name(Dyn *d, const char *name) {
    const IrClass *c = cls(d, name);
    return ir_is_interface(c) || c->abstract ? name : DF(d, "%sLike", name);
}

static bool is_object(Dyn *d, const IrType *t) {
    if (t->kind != TY_NAMED) return false;
    const IrClass *c = cls(d, t->name);
    return c && !ir_is_record(c);
}

static bool is_record_t(Dyn *d, const IrType *t) {
    if (t->kind != TY_NAMED) return false;
    const IrClass *c = cls(d, t->name);
    return c && ir_is_record(c);
}

static bool is_prim(Dyn *d, const IrType *t) {
    return ir_teq(t, T_INT) || ir_teq(t, T_FLOAT) || ir_teq(t, T_BOOL) || ir_teq(t, T_STR) ||
           (t->kind == TY_NAMED && md_map_has(&d->m->enums, t->name));
}

static const char *t(Dyn *d, const IrType *ty);

static const char *type_list(Dyn *d, const IrType *const *ts, size_t n) {
    IrStrs out = {0};
    for (size_t i = 0; i < n; ++i) md_vec_push(&out, t(d, ts[i]));
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

static const char *t(Dyn *d, const IrType *ty) {
    if (GO(d)->env.live) ty = ir_substitute(ty, &GO(d)->env);
    if (ir_teq(ty, T_INT)) return "int64";
    if (ir_teq(ty, T_FLOAT)) return "float64";
    if (ir_teq(ty, T_BOOL)) return "bool";
    if (ir_teq(ty, T_STR)) return "string";
    switch (ty->kind) {
    case TY_LIST: return DF(d, "[]%s", t(d, ty->elem));
    case TY_DICT: return DF(d, "*Dict[%s, %s]", t(d, ty->elem), t(d, ty->value));
    case TY_SET: return DF(d, "*Set[%s]", t(d, ty->elem));
    case TY_OPT: return DF(d, "Option[%s]", t(d, ty->elem));
    case TY_VAR: return ty->name;
    case TY_FUNC: {
        const char *ret = ir_teq(ty->elem, T_NONE) ? "" : DF(d, " %s", t(d, ty->elem));
        return DF(d, "func(%s)%s", type_list(d, ty->args, ty->nargs), ret);
    }
    case TY_NAMED: {
        if (md_map_has(&d->m->enums, ty->name)) return ty->name;
        const char *args = ty->nargs ? DF(d, "[%s]", type_list(d, ty->args, ty->nargs)) : "";
        const IrClass *c = cls(d, ty->name);
        if (!c) dyn_unimplemented(d, ty->text ? ty->text : ty->name);
        if (ir_is_record(c)) return DF(d, "%s%s", ty->name, args);
        if (is_poly(d, ty->name)) return DF(d, "%s%s", iface_name(d, ty->name), args);
        return DF(d, "*%s%s", ty->name, args);
    }
    default: dyn_unimplemented(d, ty->text ? ty->text : "type");
    }
}

static const char *tparams_of(Dyn *d, const IrStrs *tps) {
    if (!tps->count) return "";
    IrStrs out = {0};
    for (size_t i = 0; i < tps->count; ++i) md_vec_push(&out, DF(d, "%s any", tps->items[i]));
    const char *s = DF(d, "[%s]", join(d, &out, ", "));
    md_vec_free(&out);
    return s;
}

static const char *tparams2(Dyn *d, const IrStrs *a, const IrStrs *b) {
    IrStrs all = {0};
    for (size_t i = 0; i < a->count; ++i) md_vec_push(&all, a->items[i]);
    for (size_t i = 0; i < b->count; ++i) md_vec_push(&all, b->items[i]);
    const char *s = tparams_of(d, &all);
    md_vec_free(&all);
    return s;
}

/* the class and its bases, root first */
static void chain(Dyn *d, const IrClass *c, IrClassVec *out) {
    IrClassVec rev = {0};
    for (const IrClass *cur = c; cur; cur = cur->base ? cls(d, cur->base->name) : NULL) md_vec_push(&rev, (IrClass *)cur);
    for (size_t i = rev.count; i-- > 0;) md_vec_push(out, rev.items[i]);
    md_vec_free(&rev);
}

typedef struct { IrClass *owner; IrFunc *f; } Resolved;

/* name -> Resolved *: the methods a class runs, its own or inherited */
static void resolved(Dyn *d, const IrClass *c, MdMap *out) {
    IrClassVec ch = {0};
    chain(d, c, &ch);
    for (size_t i = 0; i < ch.count; ++i) {
        md_map_each(&ch.items[i]->methods, me) {
            IrFunc *f = me->value;
            if (!f->abstract || !md_map_has(out, f->name)) {
                Resolved *r = md_alloc(d->A, sizeof *r);
                r->owner = ch.items[i];
                r->f = f;
                md_map_set(out, f->name, r);
            }
        }
    }
    md_vec_free(&ch);
    IrStrs anc = {0};
    ir_ancestors(d->m, c->name, &anc);
    for (size_t i = 0; i < anc.count; ++i) {
        IrClass *a = cls(d, anc.items[i]);
        if (!a || !ir_is_interface(a)) continue;
        md_map_each(&a->methods, me) {
            IrFunc *f = me->value;
            if (md_map_has(out, f->name)) continue;
            Resolved *r = md_alloc(d->A, sizeof *r);
            r->owner = a;
            r->f = f;
            md_map_set(out, f->name, r);
        }
    }
    md_vec_free(&anc);
}

static void ctor_order(Dyn *d, const IrClass *c, IrFields *out) {
    IrFields fs = {0};
    ir_all_fields(d->m, c->name, &fs);
    for (size_t i = 0; i < fs.count; ++i)
        if (!fs.items[i]->default_) md_vec_push(out, fs.items[i]);
    for (size_t i = 0; i < fs.count; ++i)
        if (fs.items[i]->default_) md_vec_push(out, fs.items[i]);
    md_vec_free(&fs);
}

/* ret: the Go type, "" for None */
static const char *ret_sig_s(Dyn *d, const char *r, bool fails) {
    if (fails) return *r ? DF(d, " (%s, error)", r) : " error";
    return *r ? DF(d, " %s", r) : "";
}

static const char *ret_sig(Dyn *d, const IrType *ret, bool fails) {
    return ret_sig_s(d, ir_teq(ret, T_NONE) ? "" : t(d, ret), fails);
}

static const char *params_of(Dyn *d, const IrParams *ps, bool ptrs) {
    IrStrs out = {0};
    for (size_t i = 0; i < ps->count; ++i) {
        const IrParam *p = ps->items[i];
        md_vec_push(&out, DF(d, "%s %s%s", ident(d, p->name), ptrs && p->mut ? "*" : "", t(d, p->type)));
    }
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

static const char *method_sig(Dyn *d, const IrFunc *f, const char *name) {
    const char *n = name ? name : ident(d, go_name(f->name));
    return DF(d, "%s(%s)%s", n, params_of(d, &f->params, true), ret_sig(d, f->ret, f->fails));
}

/* ------------------------------------------------------------------------------------------------ expressions */

static DEx e_(Dyn *d, IrNode *x);

static const char *e(Dyn *d, IrNode *x, int prec) {
    DEx r = e_(d, x);
    return r.p < prec ? DF(d, "(%s)", r.s) : r.s;
}

static DEx dx(const char *s, int p) { return (DEx){s, p}; }

static const char *args_of(Dyn *d, const IrList *xs) {
    IrStrs out = {0};
    for (size_t i = 0; i < xs->count; ++i) md_vec_push(&out, e(d, xs->items[i], 0));
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

/* Would Go treat this as a compile-time constant expression? */
static bool go_const(Dyn *d, IrNode *x) {
    x = R(d, x);
    switch (x->k) {
    case IR_CONST: return true;
    case IR_NAME: return IS(x->kind, "const");
    case IR_NEG: return go_const(d, x->operand);
    case IR_BINOP:
        return (IS(x->op, "+") || IS(x->op, "-") || IS(x->op, "*")) && go_const(d, x->left) && go_const(d, x->right);
    case IR_BUILTIN: return IS(x->name, "float") && go_const(d, x->args.items[0]);
    default: return false;
    }
}

static const char *lval(Dyn *d, IrNode *x);

static const char *binop(Dyn *d, const char *op, IrNode *left, IrNode *right, const IrType *ty) {
    bool is_int = ir_teq(ty, T_INT);
    if (is_int && (IS(op, "+") || IS(op, "-") || IS(op, "*"))) {
        const char *fn = IS(op, "+") ? "Add" : IS(op, "-") ? "Sub" : "Mul";
        const char *l = e(d, left, 0);
        return DF(d, "I%s(%s, %s)", fn, l, e(d, right, 0));
    }
    if (IS(op, "/")) return DF(d, "Div(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "//")) return DF(d, "FloorDiv%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "%")) return DF(d, "Mod%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "**")) return DF(d, is_int ? "IPow(%s, %s)" : "math_Pow(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "+") && ty->kind == TY_LIST) return DF(d, "Concat(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "*") && ir_teq(ty, T_STR)) return DF(d, "Repeat(%s, %s)", e(d, left, 0), e(d, right, 0));
    int p = kit_prec(op);
    const char *out;
    if (ir_teq(ty, T_FLOAT) && go_const(d, left) && go_const(d, right)) {
        /* Go folds constant expressions exactly at compile time; Python (and IEEE) rounds each step */
        const char *l = e(d, left, 0);
        out = DF(d, "Fv(%s) %s %s", l, op, e(d, right, p + 1));
    } else {
        const char *l = e(d, left, p);
        out = DF(d, "%s %s %s", l, op, e(d, right, p + 1));
    }
    /* Go may fuse `x*y + z` into one rounding (even across statements); a conversion stops it */
    if (ir_teq(ty, T_FLOAT) && IS(op, "*")) return DF(d, "float64(%s)", out);
    return out;
}

/* A pointer to a list place (for Pop/Insert/Remove). */
static const char *ptr(Dyn *d, IrNode *x) {
    x = R(d, x);
    if (x->k == IR_NAME && md_map_has(&GO(d)->mutparams, x->id)) return ident(d, x->id);
    if (x->k == IR_INDEX && IS(x->recv, "list")) {
        const char *o = e(d, x->obj, 0);
        return DF(d, "AtRef(%s, %s)", o, e(d, x->index, 0));
    }
    return DF(d, "&%s", lval(d, x));
}

static const char *lval(Dyn *d, IrNode *x) {
    x = R(d, x);
    if (x->k == IR_NAME) {
        if (md_map_has(&GO(d)->mutparams, x->id)) return DF(d, "(*%s)", ident(d, x->id));
        return IS(x->kind, "self") ? "self" : ident(d, x->id);
    }
    if (x->k == IR_FIELDGET) {
        IrNode *o = R(d, x->obj);
        if (o->k == IR_NAME && IS(o->kind, "self")) return DF(d, "self.%s", ident(d, x->name));
        if (is_object(d, o->ty) && is_poly(d, o->ty->name)) return DF(d, "(*%s.Ref%s())", e(d, o, A_), cap(d, x->name));
        return DF(d, "%s.%s", e(d, o, A_), ident(d, x->name));
    }
    if (x->k == IR_UNWRAP) return DF(d, "%s.V", lval(d, x->operand));
    if (x->k == IR_INDEX && IS(x->recv, "list")) {
        const char *o = e(d, x->obj, 0);
        return DF(d, "(*AtRef(%s, %s))", o, e(d, x->index, 0));
    }
    dyn_unimplemented(d, "assign to this expression");
}

static const char *call_args(Dyn *d, const IrList *args, const IrParams *params) {
    IrStrs out = {0};
    for (size_t i = 0; i < args->count && i < params->count; ++i)
        md_vec_push(&out, params->items[i]->mut ? ptr(d, args->items[i]) : e(d, args->items[i], 0));
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

static const char *call_code(Dyn *d, IrNode *x) {
    switch (x->k) {
    case IR_CALL: {
        const IrFunc *f = md_map_get(&d->m->funcs, x->func);
        return DF(d, "%s(%s)", ident(d, x->func), call_args(d, &x->args, &f->params));
    }
    case IR_METHODCALL: {
        IrFunc *f = NULL;
        ir_find_method(d->m, x->cls, x->method, NULL, &f);
        const char *args = call_args(d, &x->args, &f->params);
        if (f->tparams.count) {
            IrNode *o = R(d, x->obj);
            IrTypes targs = {0};
            if (o->ty->kind == TY_NAMED)
                for (size_t i = 0; i < o->ty->nargs; ++i) md_vec_push(&targs, o->ty->args[i]);
            for (size_t i = 0; i < x->targs.count; ++i) md_vec_push(&targs, x->targs.items[i]);
            const char *ts = type_list(d, targs.items, targs.count);
            md_vec_free(&targs);
            const char *os = e(d, x->obj, 0);
            return DF(d, "%s_%s[%s](%s%s%s)", x->cls, f->name, ts, os, *args ? ", " : "", args);
        }
        const char *os = e(d, x->obj, A_);
        return DF(d, "%s.%s(%s)", os, ident(d, go_name(x->method)), args);
    }
    case IR_STATICCALL: return DF(d, "%s_%s(%s)", x->cls, x->method, args_of(d, &x->args));
    case IR_SUPERCALL: {
        IrClass *owner = NULL;
        ir_find_method(d->m, x->base, x->method, &owner, NULL);
        return DF(d, "self.super_%s_%s(%s)", owner->name, x->method, args_of(d, &x->args));
    }
    case IR_NEW: {
        const IrClass *c = cls(d, x->cls);
        IrFields order = {0};
        ctor_order(d, c, &order);
        IrStrs args = {0};
        for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&args, e(d, x->args.items[i], 0));
        Go *g = GO(d);
        MdMap saved = g->env, env = {0};
        md_map_each(&saved, ee) md_map_set(&env, ee->key, ee->value);
        for (size_t i = 0; i < c->tparams.count && i < x->targs.count; ++i)
            md_map_set(&env, c->tparams.items[i], (void *)x->targs.items[i]);
        g->env = env;
        for (size_t i = x->args.count; i < order.count; ++i) md_vec_push(&args, e(d, order.items[i]->default_, 0));
        g->env = saved;
        md_map_free(&env);
        md_vec_free(&order);
        const char *targs = x->targs.count ? DF(d, "[%s]", type_list(d, x->targs.items, x->targs.count)) : "";
        const char *s = DF(d, "New%s%s(%s)", x->cls, targs, join(d, &args, ", "));
        md_vec_free(&args);
        return s;
    }
    default: dyn_unimplemented(d, "call");
    }
}

static bool is_call(const IrNode *x) {
    return x->k == IR_CALL || x->k == IR_METHODCALL || x->k == IR_STATICCALL || x->k == IR_SUPERCALL ||
           x->k == IR_NEW;
}

static DEx builtin(Dyn *d, IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    IrNode *a0 = a->count ? a->items[0] : NULL;
    const IrType *t0 = a0 ? R(d, a0)->ty : NULL;
    if (IS(n, "print")) return dx(DF(d, "Print(%s)", args_of(d, a)), A_);
    if (IS(n, "read_line")) return dx("ReadLine()", A_);
    if (IS(n, "arguments")) return dx("Arguments()", A_);
    if (IS(n, "read_text")) return dx(DF(d, "ReadText(%s)", args_of(d, a)), A_);
    if (IS(n, "write_text")) return dx(DF(d, "WriteText(%s)", args_of(d, a)), A_);
    if (IS(n, "file_exists")) return dx(DF(d, "FileExists(%s)", args_of(d, a)), A_);
    if (IS(n, "len")) {
        if (ir_teq(t0, T_STR)) return dx(DF(d, "Len(%s)", e(d, a0, 0)), A_);
        if (t0->kind == TY_DICT || t0->kind == TY_SET) return dx(DF(d, "%s.Len()", e(d, a0, A_)), A_);
        return dx(DF(d, "int64(len(%s))", e(d, a0, 0)), A_);
    }
    if (IS(n, "repr")) return dx(DF(d, "Repr(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set")) {
        if (t0->kind == TY_SET) return dx(DF(d, "%s.Clone()", e(d, a0, A_)), A_);
        return dx(DF(d, "ToSet(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "set_items")) return dx(DF(d, "%s.Items()", e(d, a0, A_)), A_);
    if (IS(n, "str")) return dx(DF(d, "Str(%s)", e(d, a0, 0)), A_);
    if (IS(n, "int")) {
        if (ir_teq(t0, T_STR)) return dx(DF(d, "ParseInt(%s)", e(d, a0, 0)), A_);
        if (ir_teq(t0, T_BOOL)) return dx(DF(d, "BoolInt(%s)", e(d, a0, 0)), A_);
        if (ir_teq(t0, T_FLOAT) && go_const(d, a0))     /* Go rejects converting a fractional constant */
            return dx(DF(d, "int64(Fv(%s))", e(d, a0, 0)), A_);
        return dx(DF(d, "int64(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "float")) {
        if (ir_teq(t0, T_STR)) return dx(DF(d, "ParseFloat(%s)", e(d, a0, 0)), A_);
        return dx(DF(d, "float64(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "abs")) return dx(DF(d, ir_teq(t0, T_INT) ? "AbsInt(%s)" : "math_Abs(%s)", e(d, a0, 0)), A_);
    if (IS(n, "enum_name")) {
        size_t chars = 0;
        for (const char *p = t0->name; *p; ++p) chars += ((unsigned char)*p & 0xC0) != 0x80;
        return dx(DF(d, "%s.String()[%zu:]", e(d, a0, 0), chars + 1), A_);
    }
    if (IS(n, "enum_value")) return dx(DF(d, "int64(%s)", e(d, a0, 0)), A_);
    if (IS(n, "floor") || IS(n, "ceil")) {
        GO(d)->uses_math = true;
        return dx(DF(d, "int64(math.%s(%s))", capitalize(d, n), e(d, a0, 0)), A_);
    }
    if (in_list(MATH_FUNCS, n)) {
        GO(d)->uses_math = true;
        const char *fn = IS(n, "log10") ? "Log10" : IS(n, "atan2") ? "Atan2" : capitalize(d, n);
        return dx(DF(d, "MathOk(math.%s(%s))", fn, args_of(d, a)), A_);
    }
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return dx(DF(d, "%sOf(%s)", capitalize(d, n), e(d, a0, 0)), A_);
        /* Go's own min and max need Go 1.21, and for floats give NaN if any argument is NaN and put -0.0 below 0.0;
         * Python keeps the first of equals. */
        return dx(DF(d, "%sOf([]%s{%s})", capitalize(d, n), t(d, x->ty), args_of(d, a)), A_);
    }
    if (IS(n, "sum")) return dx(DF(d, ir_teq(x->ty, T_INT) ? "SumInt(%s)" : "Sum(%s)", e(d, a0, 0)), A_);
    if (IS(n, "sorted_by")) {
        const char *s0 = e(d, a0, 0), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "SortedBy(%s, %s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
    }
    if (IS(n, "min_by") || IS(n, "max_by")) {
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "%sBy(%s, %s)", IS(n, "min_by") ? "Min" : "Max", s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "sorted")) return dx(DF(d, "Sorted(%s)", e(d, a0, 0)), A_);
    if (IS(n, "round")) {
        if (a->count == 2) {
            const char *s0 = e(d, a0, 0);
            return dx(DF(d, "RoundTo(%s, %s)", s0, e(d, a->items[1], 0)), A_);
        }
        return dx(DF(d, "RoundInt(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "some")) return dx(DF(d, "Some[%s](%s)", t(d, x->ty->elem), e(d, a0, 0)), A_);
    if (IS(n, "range")) {
        const char *s0 = e(d, a0, 0), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "Range(%s, %s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
    }
    dyn_unimplemented(d, n);
}

/* Change a list held in a dict (`d[k].append(x)`): Go map values can't be changed in place, so take the list out,
 * change it, and put it back. */
static const char *dict_item_change(Dyn *d, IrNode *o, const char *n, const IrList *a, const IrType *ty) {
    const char *D = e(d, o->obj, A_), *K = e(d, o->index, 0);
    const char *T = t(d, o->ty);
    IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "pop")) {
        const char *r = a0 ? DF(d, "PopAt(&v, %s)", e(d, a0, 0)) : "Pop(&v)";
        return DF(d, "func() %s { v := %s.Get(%s); r := %s; %s.Set(%s, v); return r }()", t(d, ty), D, K, r, D, K);
    }
    const char *change;
    if (IS(n, "append")) change = a0 ? DF(d, "v = append(v, %s)", e(d, a0, 0)) : "";
    else if (IS(n, "extend")) change = a0 ? DF(d, "v = append(v, %s...)", e(d, a0, 0)) : "";
    else if (IS(n, "clear")) change = "v = v[:0]";
    else if (IS(n, "reverse")) change = "Reverse(v)";
    else if (IS(n, "sort")) change = "Sort(v)";
    else if (IS(n, "insert")) {
        if (a->count == 2) {
            const char *s0 = e(d, a0, 0);
            change = DF(d, "Insert(&v, %s, %s)", s0, e(d, a->items[1], 0));
        } else {
            change = "";
        }
    } else if (IS(n, "remove")) change = a0 ? DF(d, "Remove(&v, %s)", e(d, a0, 0)) : "";
    else dyn_unimplemented(d, DF(d, "list.%s", n));
    return DF(d, "func() { var v %s = %s.Get(%s); %s; %s.Set(%s, v) }()", T, D, K, change, D, K);
}

static DEx bmethod(Dyn *d, IrNode *x) {
    IrNode *o = R(d, x->obj);
    const char *n = x->name;
    const IrList *a = &x->args;
    IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "sort_by")) {
        const char *so = e(d, o, 0), *s0 = e(d, a0, 0);
        return dx(DF(d, "SortBy(%s, %s, %s)", so, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(x->recv, "str")) {
        if (IS(n, "upper")) return dx(DF(d, "strings_ToUpper(%s)", e(d, o, 0)), A_);
        if (IS(n, "lower")) return dx(DF(d, "strings_ToLower(%s)", e(d, o, 0)), A_);
        if (IS(n, "strip")) return dx(DF(d, "strings_TrimSpace(%s)", e(d, o, 0)), A_);
        if (IS(n, "lstrip")) return dx(DF(d, "strings_TrimLeftSpace(%s)", e(d, o, 0)), A_);
        if (IS(n, "rstrip")) return dx(DF(d, "strings_TrimRightSpace(%s)", e(d, o, 0)), A_);
        const char *so = e(d, o, 0);
        if (IS(n, "startswith")) return dx(DF(d, "strings_HasPrefix(%s, %s)", so, e(d, a0, 0)), A_);
        if (IS(n, "endswith")) return dx(DF(d, "strings_HasSuffix(%s, %s)", so, e(d, a0, 0)), A_);
        if (IS(n, "find") || IS(n, "count")) return dx(DF(d, "%s(%s, %s)", capitalize(d, n), so, e(d, a0, 0)), A_);
        if (IS(n, "replace")) {
            const char *s0 = e(d, a0, 0);
            return dx(DF(d, "strings_ReplaceAll(%s, %s, %s)", so, s0, e(d, a->items[1], 0)), A_);
        }
        if (IS(n, "split")) return dx(a0 ? DF(d, "Split(%s, %s)", so, e(d, a0, 0)) : DF(d, "strings_Fields(%s)", so), A_);
        if (IS(n, "join")) return dx(DF(d, "strings_Join(%s, %s)", e(d, a0, 0), so), A_);
        dyn_unimplemented(d, DF(d, "str.%s", n));
    }
    if (IS(x->recv, "list")) {
        if (o->k == IR_INDEX && IS(o->recv, "dict") && !IS(n, "index") && !IS(n, "count"))
            return dx(dict_item_change(d, o, n, a, x->ty), A_);
        const char *L = o->k == IR_NAME || o->k == IR_FIELDGET || (o->k == IR_INDEX && IS(o->recv, "list"))
                            ? lval(d, o) : "None";
        if (IS(n, "append")) return dx(DF(d, "%s = append(%s, %s)", L, L, e(d, a0, 0)), A_);
        if (IS(n, "extend")) return dx(DF(d, "%s = append(%s, %s...)", L, L, e(d, a0, 0)), A_);
        if (IS(n, "clear")) return dx(DF(d, "%s = %s[:0]", L, L), A_);
        if (IS(n, "reverse")) return dx(DF(d, "Reverse(%s)", e(d, o, 0)), A_);
        if (IS(n, "sort")) return dx(DF(d, "Sort(%s)", e(d, o, 0)), A_);
        if (IS(n, "pop")) {
            const char *p = ptr(d, o);
            return dx(a0 ? DF(d, "PopAt(%s, %s)", p, e(d, a0, 0)) : DF(d, "Pop(%s)", p), A_);
        }
        if (IS(n, "insert")) {
            const char *p = ptr(d, o), *s0 = e(d, a0, 0);
            return dx(DF(d, "Insert(%s, %s, %s)", p, s0, e(d, a->items[1], 0)), A_);
        }
        if (IS(n, "remove")) {
            const char *p = ptr(d, o);
            return dx(DF(d, "Remove(%s, %s)", p, e(d, a0, 0)), A_);
        }
        if (IS(n, "index")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "Index(%s, %s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "count")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "CountOf(%s, %s)", so, e(d, a0, 0)), A_);
        }
        dyn_unimplemented(d, DF(d, "list.%s", n));
    }
    if (IS(x->recv, "set")) {
        const char *name = IS(n, "issubset") ? "IsSubset" : IS(n, "issuperset") ? "IsSuperset"
                           : IS(n, "isdisjoint") ? "IsDisjoint" : capitalize(d, n);
        const char *so = e(d, o, A_);
        return dx(DF(d, "%s.%s(%s)", so, name, args_of(d, a)), A_);
    }
    const char *D = e(d, o, A_);
    if (IS(n, "get")) {
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "%s.GetOr(%s, %s)", D, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "keys") || IS(n, "values")) return dx(DF(d, "%s.%s()", D, capitalize(d, n)), A_);
    if (IS(n, "pop")) return dx(DF(d, "%s.Pop(%s)", D, e(d, a0, 0)), A_);
    if (IS(n, "clear")) return dx(DF(d, "%s.Clear()", D), A_);
    dyn_unimplemented(d, DF(d, "dict.%s", n));
}

/* The loop variable of a comprehension, or `_` when Go would refuse it as never read. */
static const char *comp_var(Dyn *d, IrNode *x) {
    IrNode *roots[2] = {x->elem, x->cond};
    IrList nodes = {0};
    walk(d, roots, x->cond ? 2 : 1, &nodes);
    bool used = false;
    for (size_t i = 0; i < nodes.count && !used; ++i) used = nodes.items[i]->k == IR_NAME && IS(nodes.items[i]->id, x->var);
    md_vec_free(&nodes);
    return used ? ident(d, x->var) : "_";
}

static DEx e_plain(Dyn *d, IrNode *x) {
    switch (x->k) {
    case IR_RAW: return dx(x->code, A_);
    case IR_CONST:
        switch (x->cv) {
        case CV_NONE: return dx(x->ty->kind == TY_OPT ? DF(d, "None[%s]()", t(d, x->ty->elem)) : "nil", A_);
        case CV_BOOL: return dx(x->b ? "true" : "false", A_);
        case CV_INT: return dx(DF(d, "%lld", (long long)x->i), x->i >= 0 ? A_ : PREC_NEG);
        case CV_FLOAT:
            if (isnan(x->f)) return dx("math_NaN()", A_);
            if (isinf(x->f)) return dx(x->f > 0 ? "math_Inf(1)" : "math_Inf(-1)", A_);
            if (x->f == 0 && signbit(x->f)) return dx("math_Copysign(0, -1)", A_);   /* Go constants have no -0 */
            return dx(kit_repr_float(d->A, x->f), x->f >= 0 ? A_ : PREC_NEG);
        case CV_STR: return dx(gs(d, x->s), A_);
        }
        break;
    case IR_NAME:
        if (IS(x->kind, "self")) return dx("self", A_);
        if (md_map_has(&GO(d)->mutparams, x->id)) return dx(DF(d, "(*%s)", ident(d, x->id)), A_);
        return dx(ident(d, x->id), A_);
    case IR_FIELDGET: {
        IrNode *o = R(d, x->obj);
        if (o->k == IR_NAME && IS(o->kind, "self")) return dx(DF(d, "self.%s", ident(d, x->name)), A_);
        if (is_object(d, o->ty) && is_poly(d, o->ty->name)) return dx(DF(d, "%s.%s()", e(d, o, A_), cap(d, x->name)), A_);
        return dx(DF(d, "%s.%s", e(d, o, A_), ident(d, x->name)), A_);
    }
    case IR_ENUMMEMBER: return dx(DF(d, "%s%s", x->enum_, x->member), A_);
    case IR_CALL:
    case IR_METHODCALL:
    case IR_STATICCALL:
    case IR_SUPERCALL:
    case IR_NEW:
        if (x->k == IR_METHODCALL && IS(x->method, "__str__")) return dx(DF(d, "%s.String()", e(d, x->obj, A_)), A_);
        return dx(call_code(d, x), A_);
    case IR_BUILTIN: return builtin(d, x);
    case IR_BUILTINMETHOD: return bmethod(d, x);
    case IR_BINOP: {
        const char *s = binop(d, x->op, x->left, x->right, x->ty);
        /* infix unless binop() made a call (Concat, Repeat); `f(a) + f(b)` is infix even though it starts with a call */
        bool simple = (IS(x->op, "+") || IS(x->op, "-") || IS(x->op, "*")) &&
                      !(IS(x->op, "+") && x->ty->kind == TY_LIST) && !(IS(x->op, "*") && ir_teq(x->ty, T_STR));
        return dx(s, simple ? kit_prec(x->op) : A_);
    }
    case IR_COMPARE: {
        const IrType *lt = R(d, x->left)->ty, *rt = R(d, x->right)->ty;
        if (IS(x->op, "in") || IS(x->op, "not in")) {
            const char *s;
            if (rt->kind == TY_DICT || rt->kind == TY_SET) {
                const char *r = e(d, x->right, A_);
                s = DF(d, "%s.Contains(%s)", r, e(d, x->left, 0));
            } else {
                const char *r = e(d, x->right, 0);
                s = DF(d, rt->kind == TY_LIST ? "Contains(%s, %s)" : "strings_Contains(%s, %s)", r, e(d, x->left, 0));
            }
            bool neg = IS(x->op, "not in");
            return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
        }
        int p = PREC_CMP;
        if ((is_prim(d, lt) && is_prim(d, rt)) || is_object(d, lt) || !(IS(x->op, "==") || IS(x->op, "!="))) {
            const char *l = e(d, x->left, p + 1);
            return dx(DF(d, "%s %s %s", l, x->op, e(d, x->right, p + 1)), p);
        }
        const char *l = e(d, x->left, 0);
        const char *s = DF(d, "Eq(%s, %s)", l, e(d, x->right, 0));
        bool neg = IS(x->op, "!=");
        return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
    }
    case IR_BOOLOP: {
        int p = kit_prec(x->op);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->values.count; ++i) md_vec_push(&parts, e(d, x->values.items[i], p + 1));
        DEx r = dx(join(d, &parts, IS(x->op, "and") ? " && " : " || "), p);
        md_vec_free(&parts);
        return r;
    }
    case IR_NOT: return dx(DF(d, "!%s", e(d, x->operand, A_)), PREC_NOT);
    case IR_NEG:
        if (ir_teq(x->ty, T_INT)) return dx(DF(d, "ISub(0, %s)", e(d, x->operand, 0)), A_);
        return dx(DF(d, "-%s", e(d, x->operand, A_)), PREC_NEG);
    case IR_IFEXP: {
        const char *ty = t(d, x->ty), *c = e(d, x->cond, 0), *a = e(d, x->then_x, 0);
        return dx(DF(d, "func() %s { if %s { return %s }; return %s }()", ty, c, a, e(d, x->else_x, 0)), A_);
    }
    case IR_INDEX: {
        if (IS(x->recv, "dict")) {
            const char *o = e(d, x->obj, A_);
            return dx(DF(d, "%s.Get(%s)", o, e(d, x->index, 0)), A_);
        }
        const char *o = e(d, x->obj, 0);
        return dx(DF(d, IS(x->recv, "str") ? "CharAt(%s, %s)" : "At(%s, %s)", o, e(d, x->index, 0)), A_);
    }
    case IR_SLICE: {
        const char *lo = x->lo ? DF(d, "Some[int64](%s)", e(d, x->lo, 0)) : "None[int64]()";
        const char *hi = x->hi ? DF(d, "Some[int64](%s)", e(d, x->hi, 0)) : "None[int64]()";
        return dx(DF(d, "Slice%s(%s, %s, %s)", IS(x->recv, "str") ? "Str" : "", e(d, x->obj, 0), lo, hi), A_);
    }
    case IR_LISTLIT: return dx(DF(d, "%s{%s}", t(d, x->ty), args_of(d, &x->elems)), A_);
    case IR_SETLIT: return dx(DF(d, "NewSet[%s](%s)", t(d, x->ty->elem), args_of(d, &x->elems)), A_);
    case IR_DICTLIT: {
        const char *kt = t(d, x->ty->elem), *vt = t(d, x->ty->value);
        IrStrs pairs = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = e(d, x->keys.items[i], 0);
            md_vec_push(&pairs, DF(d, "KV[%s, %s]{%s, %s}", kt, vt, k, e(d, x->values.items[i], 0)));
        }
        DEx r = dx(DF(d, "NewDict[%s, %s](%s)", kt, vt, join(d, &pairs, ", ")), A_);
        md_vec_free(&pairs);
        return r;
    }
    case IR_FSTRING: {
        IrStrs parts = {0};
        for (size_t i = 0; i < x->parts.count; ++i) {
            const IrPart *part = &x->parts.items[i];
            if (part->text) {
                if (*part->text) md_vec_push(&parts, gs(d, part->text));
            } else if (part->spec && *part->spec) {
                size_t len = strlen(part->spec);
                const char *digits = len >= 2 ? md_format(d->A, "%.*s", (int)(len - 2), part->spec + 1) : "";
                md_vec_push(&parts, DF(d, "Fixed(%s, %s)", e(d, part->expr, 0), digits));
            } else if (ir_teq(R(d, part->expr)->ty, T_STR)) {
                md_vec_push(&parts, e(d, part->expr, PREC_ADD + 1));
            } else {
                md_vec_push(&parts, DF(d, "Str(%s)", e(d, part->expr, 0)));
            }
        }
        DEx r = dx(parts.count ? join(d, &parts, " + ") : "\"\"", PREC_ADD);
        md_vec_free(&parts);
        return r;
    }
    case IR_ISNONE:
        if (x->negate) return dx(DF(d, "%s.Ok", e(d, x->operand, A_)), A_);
        return dx(DF(d, "!%s.Ok", e(d, x->operand, A_)), PREC_NOT);
    case IR_UNWRAP: return dx(DF(d, "%s.V", e(d, x->operand, A_)), A_);
    case IR_UPCAST: {
        IrNode *op = R(d, x->operand);
        if (is_record_t(d, op->ty) || is_object(d, x->ty)) return dx(DF(d, "%s(%s)", t(d, x->ty), e(d, op, 0)), A_);
        return e_(d, op);
    }
    case IR_LISTCOMP: {
        IrNode *iter = R(d, x->iter);
        const char *it = ir_teq(iter->ty, T_STR) ? DF(d, "Chars(%s)", e(d, iter, 0)) : e(d, iter, 0);
        const char *ty = t(d, x->ty);
        const char *var = comp_var(d, x);         /* Go refuses a variable that is never read */
        const char *cond = x->cond ? DF(d, "if !(%s) { continue }; ", e(d, x->cond, 0)) : "";
        return dx(DF(d, "func() %s { out := %s{}; for _, %s := range %s { %sout = append(out, %s) }; return out }()", ty,
                     ty, var, it, cond, e(d, x->elem, 0)),
                  A_);
    }
    case IR_ERRORMESSAGE: return dx(DF(d, "%s.Message", ident(d, x->var)), A_);
    case IR_LAMBDA: {
        if (x->ref) return dx(ident(d, x->ref), A_);
        IrStrs ps = {0};
        for (size_t i = 0; i < x->params.count; ++i)
            md_vec_push(&ps, DF(d, "%s %s", ident(d, x->params.items[i]->name), t(d, x->params.items[i]->type)));
        const char *params = join(d, &ps, ", ");
        md_vec_free(&ps);
        if (ir_teq(x->ty->elem, T_NONE)) return dx(DF(d, "func(%s) { %s }", params, e(d, x->lbody, 0)), A_);
        const char *rt = t(d, x->ty->elem);
        return dx(DF(d, "func(%s) %s { return %s }", params, rt, e(d, x->lbody, 0)), A_);
    }
    case IR_CALLVALUE: {
        const char *f = e(d, x->callee, A_);
        return dx(DF(d, "%s(%s)", f, args_of(d, &x->args)), A_);
    }
    case IR_COPYOF: {
        const IrType *ty = x->ty;
        if (ty->kind != TY_SET && ir_is_collection(ty->kind == TY_LIST ? ty->elem : ty->value))
            return dx(DF(d, "DeepCopy(%s)", e(d, x->operand, 0)), A_);
        if (ty->kind == TY_DICT || ty->kind == TY_SET) return dx(DF(d, "%s.Clone()", e(d, x->operand, A_)), A_);
        return dx(DF(d, "CopyList(%s)", e(d, x->operand, 0)), A_);
    }
    default: break;
    }
    dyn_unimplemented(d, "expression");
}

/* Go calls functions from left to right but may read a variable or field after them (`f(c.N, c.Next())`), so a read that
 * a later call changes is passed through a call of its own. */
static DEx e_(Dyn *d, IrNode *x) {
    IrNode *now = R(d, x);
    DEx r = e_plain(d, now);
    if (now != x || !kit_marked(&d->order.reads, x)) return r;
    GO(d)->uses_now = true;
    return dx(DF(d, "mdcNow(%s)", r.s), A_);
}

/* ------------------------------------------------------------------------------------------------ hoisting calls that can fail */

static IrNode *hoist(Dyn *d, IrNode *x);

static IrNode *raw(Dyn *d, const IrType *ty, int line, const char *code) { return dyn_raw(d, ty, line, code, A_); }

static void hoist_children(Dyn *d, IrNode *x) {
    if (x->k == IR_FSTRING) return;           /* its parts are (expression, spec) pairs, not expression fields */
    IrList kids = {0};
    ir_children(x, &kids);
    for (size_t i = 0; i < kids.count; ++i) replace(d, kids.items[i], hoist(d, kids.items[i]));
    md_vec_free(&kids);
}

/* `a and f()`, `f() if c else g()` and comprehensions that call something that can fail: spelled out as statements,
 * so the error check stays where Python would evaluate the call (or not). */
static IrNode *lower_failing(Dyn *d, IrNode *x) {
    Go *g = GO(d);
    const char *name = DF(d, "v%d", ++g->tmp);
    KWriter *w = d->w;
    if (x->k == IR_BOOLOP) {
        DW(d, DF(d, "%s := %s", name, e(d, hoist(d, x->values.items[0]), 0)));
        for (size_t i = 1; i < x->values.count; ++i) {
            DW(d, DF(d, "if %s%s {", IS(x->op, "and") ? "" : "!", name));
            kw_in(w);
            DW(d, DF(d, "%s = %s", name, e(d, hoist(d, x->values.items[i]), 0)));
            kw_out(w);
            DW(d, "}");
        }
        return raw(d, T_BOOL, x->line, name);
    }
    if (x->k == IR_IFEXP) {
        DW(d, DF(d, "var %s %s", name, t(d, x->ty)));
        IrNode *cond = hoist(d, x->cond);
        DW(d, DF(d, "if %s {", e(d, cond, 0)));
        kw_in(w);
        DW(d, DF(d, "%s = %s", name, e(d, hoist(d, x->then_x), 0)));
        kw_out(w);
        DW(d, "} else {");
        kw_in(w);
        DW(d, DF(d, "%s = %s", name, e(d, hoist(d, x->else_x), 0)));
        kw_out(w);
        DW(d, "}");
        return raw(d, x->ty, x->line, name);
    }
    /* a list comprehension */
    IrNode *it = hoist(d, x->iter);
    const char *src = ir_teq(R(d, x->iter)->ty, T_STR) ? DF(d, "Chars(%s)", e(d, it, 0)) : e(d, it, 0);
    const char *var = comp_var(d, x);
    DW(d, DF(d, "%s := %s{}", name, t(d, x->ty)));
    DW(d, DF(d, "for _, %s := range %s {", var, src));
    kw_in(w);
    if (x->cond) {
        DW(d, DF(d, "if !(%s) {", e(d, hoist(d, x->cond), 0)));
        DW(d, "\tcontinue");
        DW(d, "}");
    }
    DW(d, DF(d, "%s = append(%s, %s)", name, name, e(d, hoist(d, x->elem), 0)));
    kw_out(w);
    DW(d, "}");
    return raw(d, x->ty, x->line, name);
}

static IrNode *hoist_failing(Dyn *d, IrNode *x);

/* hoist_failing, and x itself in a temporary when it must happen before a later call that can fail. */
static IrNode *hoist(Dyn *d, IrNode *x) {
    if (!x || R(d, x) != x || !kit_marked(&d->order.early, x)) return hoist_failing(d, x);
    IrNode *now = hoist_failing(d, x);
    if (now->k == IR_RAW) return now;
    const char *name = DF(d, "v%d", ++GO(d)->tmp);
    DW(d, DF(d, "%s := %s", name, e(d, now, 0)));
    return raw(d, x->ty, x->line, name);
}

/* Emit failing calls inside x as statements first; returns x with those calls replaced by temporaries. */
static IrNode *hoist_failing(Dyn *d, IrNode *x) {
    x = R(d, x);
    if (!x || x->k == IR_RAW) return x;
    if (x->k == IR_BOOLOP || x->k == IR_IFEXP || x->k == IR_LISTCOMP) {
        IrList nodes = {0};
        walk(d, &x, 1, &nodes);
        bool fails = false;
        for (size_t i = 1; i < nodes.count && !fails; ++i) fails = nodes.items[i]->fails;
        md_vec_free(&nodes);
        return fails ? lower_failing(d, x) : x;
    }
    hoist_children(d, x);
    if (x->fails && is_call(x)) {
        Go *g = GO(d);
        const char *code = call_code(d, x);
        if (ir_teq(x->ty, T_NONE)) {
            DW(d, DF(d, "if err := %s; err != nil {", code));
            DW(d, DF(d, "\t%s", g->err_return));
            DW(d, "}");
            return raw(d, T_NONE, x->line, "");
        }
        const char *name = DF(d, "v%d", ++g->tmp);
        DW(d, DF(d, "%s, err := %s", name, code));
        DW(d, "if err != nil {");
        DW(d, DF(d, "\t%s", g->err_return));
        DW(d, "}");
        return raw(d, x->ty, x->line, name);
    }
    return x;
}

/* Hoist failing calls out of an assignment target's indexes, keeping the target a place. */
static void hoist_place(Dyn *d, IrNode *t_) {
    IrNode *x = R(d, t_);
    if (x->k == IR_INDEX) {
        hoist_place(d, x->obj);
        replace(d, x->index, hoist(d, x->index));
    } else if (x->k == IR_FIELDGET) {
        hoist_place(d, x->obj);
    }
}

/* ------------------------------------------------------------------------------------------------ statements */

static void block(Dyn *d, const IrList *stmts);

static void indented(Dyn *d, const IrList *body) {
    kw_in(d->w);
    block(d, body);
    kw_out(d->w);
}

static void begin(Dyn *d, const IrType *ret, bool fails, const char *err_return) {
    Go *g = GO(d);
    g->ret_type = ret;
    g->fails = fails;
    g->err_return = err_return;
    g->tmp = 0;
}

static const char *zero(Dyn *d, const IrType *ty) { return DF(d, "*new(%s)", t(d, ty)); }

static const char *zero_err(Dyn *d) {
    const IrType *ret = GO(d)->ret_type;
    if (ir_teq(ret, T_NONE)) return "return err";
    return DF(d, "return %s, err", zero(d, ret));
}

static void assign(Dyn *d, IrNode *target, const char *value) {
    target = R(d, target);
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *o = e(d, target->obj, A_), *i = e(d, target->index, 0);
        DW(d, DF(d, "%s.Set(%s, %s)", o, i, value));
    } else if (target->k == IR_INDEX) {
        const char *o = e(d, target->obj, 0), *i = e(d, target->index, 0);
        DW(d, DF(d, "SetAt(%s, %s, %s)", o, i, value));
    } else {
        DW(d, DF(d, "%s = %s", lval(d, target), value));
    }
}

/* `int64(code)`, unless code is already one conversion to int64 (`int64(len(xs))`). */
static const char *as_i64(Dyn *d, const char *code) {
    if (md_starts_with(code, "int64(")) {
        int depth = 0;
        const char *p = code + sizeof "int64" - 1;
        for (; *p; ++p) {
            if (*p == '(') ++depth;
            else if (*p == ')' && --depth == 0) break;
        }
        if (*p == ')' && p[1] == '\0') return code;
    }
    return DF(d, "int64(%s)", code);
}

/* The statement's own expression fields, in the reference's dataclass order (bodies excluded). */
static void stmt_exprs(IrNode *s, IrNode **out, size_t *n) {
    *n = 0;
    switch (s->k) {
    case IR_VARDECL: out[(*n)++] = s->value; break;
    case IR_AUGASSIGN: out[(*n)++] = s->value; break;
    case IR_EXPRSTMT: out[(*n)++] = s->expr; break;
    case IR_IF: out[(*n)++] = s->cond; break;
    case IR_FORRANGE: out[(*n)++] = s->start; out[(*n)++] = s->stop; out[(*n)++] = s->step; break;
    case IR_FOREACH: out[(*n)++] = s->iter; break;
    case IR_RETURN: out[(*n)++] = s->value; break;
    case IR_ASSERT: out[(*n)++] = s->cond; out[(*n)++] = s->msg; break;
    case IR_RAISE: out[(*n)++] = s->msg; break;
    case IR_MATCH: out[(*n)++] = s->subject; break;
    default: break;
    }
}

static void stmt(Dyn *d, IrNode *s) {
    kw_source(d->w, "//", d->spec, s->line);
    Go *g = GO(d);
    KWriter *w = d->w;
    IrNode *x = s->k == IR_EXPRSTMT ? R(d, s->expr) : NULL;
    if (x && x->fails && !ir_teq(x->ty, T_NONE) && is_call(x)) {
        /* a call that can fail, whose value is dropped: Go needs `_, err :=`, not a bare temporary */
        hoist_children(d, x);
        DW(d, DF(d, "if _, err := %s; err != nil {", call_code(d, x)));
        DW(d, DF(d, "\t%s", g->err_return));
        DW(d, "}");
        return;
    }
    IrNode *fields[3];
    size_t nf;
    stmt_exprs(s, fields, &nf);
    for (size_t i = 0; i < nf; ++i)
        if (fields[i]) replace(d, fields[i], hoist(d, fields[i]));
    if (s->k == IR_ASSIGN) replace(d, s->value, hoist(d, s->value));
    if (s->k == IR_ASSIGN || s->k == IR_AUGASSIGN) hoist_place(d, s->target);   /* `out[stack.pop()] = x` */
    if (s->k == IR_WHILE) {
        IrList nodes = {0};
        walk(d, &s->cond, 1, &nodes);
        bool fails = false;
        for (size_t i = 0; i < nodes.count && !fails; ++i) fails = nodes.items[i]->fails;
        md_vec_free(&nodes);
        if (fails) {                           /* the condition can fail: check it at the top of each round */
            DW(d, "for {");
            kw_in(w);
            DW(d, DF(d, "if !(%s) {", e(d, hoist(d, s->cond), 0)));
            DW(d, "\tbreak");
            DW(d, "}");
            block(d, &s->body);
            kw_out(w);
            DW(d, "}");
            return;
        }
    }
    switch (s->k) {
    case IR_VARDECL:
        DW(d, DF(d, "var %s %s = %s", ident(d, s->name), t(d, s->vtype), e(d, s->value, 0)));
        /* only assigned; `read` covers the whole function, where another loop may read its own variable of that name */
        if (!md_map_has(&g->read, s->name) || (s->value->k == IR_NAME && md_starts_with(s->value->id, "each_")))
            DW(d, DF(d, "_ = %s", ident(d, s->name)));
        break;
    case IR_ASSIGN: assign(d, s->target, e(d, s->value, 0)); break;
    case IR_AUGASSIGN: {
        IrNode *tg = R(d, s->target);
        bool simple = IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*");
        if (simple && !ir_teq(tg->ty, T_INT) && tg->ty->kind != TY_LIST && !(tg->k == IR_INDEX && IS(tg->recv, "dict"))) {
            if (tg->k == IR_INDEX) assign(d, tg, binop(d, s->op, tg, s->value, tg->ty));
            else {
                const char *l = lval(d, tg);
                DW(d, DF(d, "%s %s= %s", l, s->op, e(d, s->value, 0)));
            }
        } else if (IS(s->op, "+") && tg->ty->kind == TY_LIST) {
            const char *l = lval(d, tg);
            DW(d, DF(d, "%s = append(%s, %s...)", l, l, e(d, s->value, 0)));
        } else {
            assign(d, tg, binop(d, s->op, tg, s->value, tg->ty));
        }
        break;
    }
    case IR_EXPRSTMT: {
        const char *code = e(d, s->expr, 0);
        if (*code) DW(d, code);
        break;
    }
    case IR_IF:
        DW(d, DF(d, "if %s {", e(d, s->cond, 0)));
        indented(d, &s->then);
        if (s->orelse.count) {
            DW(d, "} else {");
            indented(d, &s->orelse);
        }
        DW(d, "}");
        break;
    case IR_WHILE: {
        IrNode *c = R(d, s->cond);
        bool forever = c->k == IR_CONST && c->cv == CV_BOOL && c->b;
        DW(d, forever ? "for {" : DF(d, "for %s {", e(d, c, 0)));
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_FORRANGE: {
        /* Python evaluates the bounds once; a new value given to the variable lasts until the next step. A step that
         * could pass the end of int64, where `v += step` would wrap around, goes through RangeNext. */
        const char *v = ident(d, s->var);
        MdMap used = {0}, read = {0};                  /* in this loop: another one may use the same name */
        names_used(d, &s->body, &used);
        names_read(d, &s->body, &read);
        const char *name = md_map_has(&used, s->var) ? v : "_";
        int64_t k = s->step_const;
        if (s->has_step_const) {
            bool hidden = kit_range_hidden(s);
            const char *h = hidden ? DF(d, "mdc_%s", v) : v;
            const char *inc = k == 1 ? DF(d, "%s++", h) : k == -1 ? DF(d, "%s--", h)
                              : k > 0 ? DF(d, "%s += %lld", h, (long long)k)
                                      : DF(d, "%s -= %llu", h, 0ULL - (unsigned long long)k);
            const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0);
            bool stored = kit_range_stores(s, s->stop);
            if (kit_range_wraps(s))
                inc = DF(d, "%s = RangeNext(%s, %lld, %s)", h, h, (long long)k, stored ? DF(d, "%s_stop", h) : b);
            if (stored)
                DW(d, DF(d, "for %s, %s_stop := %s, %s; %s %s %s_stop; %s {", h, h, as_i64(d, a), as_i64(d, b), h,
                         k > 0 ? "<" : ">", h, inc));
            else
                DW(d, DF(d, "for %s := %s; %s %s %s; %s {", h, as_i64(d, a), h, k > 0 ? "<" : ">", b, inc));
            kw_in(w);
            if (hidden) DW(d, DF(d, "%s := %s", v, h));
        } else {
            const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0);
            const char *st = s->step ? e(d, s->step, 0) : DF(d, "%lld", (long long)k);
            DW(d, DF(d, "for _, %s := range Range(%s, %s, %s) {", name, a, b, st));
            kw_in(w);
        }
        if (kit_range_hidden(s) && !md_map_has(&read, s->var)) DW(d, DF(d, "_ = %s", v));   /* only assigned */
        md_map_free(&used);
        md_map_free(&read);
        block(d, &s->body);
        kw_out(w);
        DW(d, "}");
        break;
    }
    case IR_FOREACH: {
        IrStrs names = {0}, assigned = {0};
        MdMap used = {0}, read = {0};                  /* in this loop: another one may use the same name */
        names_used(d, &s->body, &used);
        names_read(d, &s->body, &read);
        for (size_t i = 0; i < s->vars.count; ++i) {
            const char *v = md_map_has(&used, s->vars.items[i]) ? ident(d, s->vars.items[i]) : "_";
            md_vec_push(&names, v);
            if (!IS(v, "_") && !md_map_has(&read, s->vars.items[i])) md_vec_push(&assigned, v);
        }
        md_map_free(&used);
        md_map_free(&read);
        const char *it = e(d, s->iter, A_);
        if (IS(s->kind, "list")) DW(d, DF(d, "for _, %s := range %s {", names.items[0], it));
        else if (IS(s->kind, "str")) DW(d, DF(d, "for _, %s := range Chars(%s) {", names.items[0], e(d, s->iter, 0)));
        else if (IS(s->kind, "keys")) DW(d, DF(d, "for _, %s := range %s.Keys() {", names.items[0], it));
        else if (IS(s->kind, "values")) DW(d, DF(d, "for _, %s := range %s.Values() {", names.items[0], it));
        else if (IS(names.items[0], "_") && IS(names.items[1], "_")) {
            DW(d, DF(d, "for range %s.Items() {", it));  /* Go rejects a `kv` nothing reads */
        } else {
            DW(d, DF(d, "for _, kv := range %s.Items() {", it));
            kw_in(w);
            if (!IS(names.items[0], "_")) DW(d, DF(d, "%s := kv.Key", names.items[0]));
            if (!IS(names.items[1], "_")) DW(d, DF(d, "%s := kv.Value", names.items[1]));
            kw_out(w);
        }
        md_vec_free(&names);
        for (size_t i = 0; i < assigned.count; ++i) DW(d, DF(d, "\t_ = %s", assigned.items[i]));
        md_vec_free(&assigned);
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_BREAK: DW(d, "break"); break;
    case IR_CONTINUE: DW(d, "continue"); break;
    case IR_RETURN:
        if (!s->value) DW(d, g->fails ? "return nil" : "return");
        else DW(d, DF(d, g->fails ? "return %s, nil" : "return %s", e(d, s->value, 0)));
        break;
    case IR_ASSERT: {
        const char *msg = s->msg ? DF(d, "\"assertion failed: \" + %s", e(d, s->msg, 0)) : "\"assertion failed\"";
        DW(d, DF(d, "if !(%s) {", e(d, s->cond, 0)));
        DW(d, DF(d, "\tpanic(%s)", msg));
        DW(d, "}");
        break;
    }
    case IR_RAISE: {
        const char *err = DF(d, "NewError(%s)", e(d, s->msg, 0));
        if (ir_teq(g->ret_type, T_NONE) || !g->fails) DW(d, DF(d, "return %s", err));
        else DW(d, DF(d, "return %s, %s", zero(d, g->ret_type), err));
        break;
    }
    case IR_TRY: {
        const IrType *sr = g->ret_type;
        bool sf = g->fails;
        const char *se = g->err_return;
        DW(d, "if err := func() error {");
        kw_in(w);
        g->ret_type = T_NONE;
        g->fails = true;
        g->err_return = "return err";
        block(d, &s->body);
        DW(d, "return nil");
        kw_out(w);
        DW(d, "}(); err != nil {");
        kw_in(w);
        g->ret_type = sr;
        g->fails = sf;
        g->err_return = se;
        if (s->var && *s->var) {
            DW(d, DF(d, "%s := err.(*MdcError)", ident(d, s->var)));
            MdMap hu = {0};
            names_used(d, &s->handler, &hu);
            bool used = md_map_has(&hu, s->var);
            md_map_free(&hu);
            if (!used) {
                IrList nodes = {0};
                walk(d, s->handler.items, s->handler.count, &nodes);
                for (size_t i = 0; i < nodes.count && !used; ++i)
                    used = nodes.items[i]->k == IR_ERRORMESSAGE && IS(nodes.items[i]->var, s->var);
                md_vec_free(&nodes);
            }
            if (!used) DW(d, DF(d, "_ = %s", ident(d, s->var)));
        }
        block(d, &s->handler);
        kw_out(w);
        DW(d, "}");
        break;
    }
    case IR_MATCH: {
        if (kit_match_breaks(s)) {         /* `break` must leave the loop, not a switch */
            IrList lowered = {0};
            kit_lower_match(d->A, s, &lowered);
            block(d, &lowered);
            md_vec_free(&lowered);
            break;
        }
        DW(d, DF(d, "switch %s {", e(d, s->subject, 0)));
        bool all_named = true;
        for (size_t i = 0; i < s->cases.count; ++i) {
            const IrList *body = s->cases.items[i].body;
            if (!s->cases.items[i].name) all_named = false;
            bool seen = false;
            for (size_t j = 0; j < i && !seen; ++j) seen = s->cases.items[j].body == body;
            if (seen) continue;
            IrStrs names = {0};
            bool dflt = false;
            for (size_t j = 0; j < s->cases.count; ++j) {
                if (s->cases.items[j].body != body) continue;
                if (!s->cases.items[j].name) dflt = true;
                else md_vec_push(&names, DF(d, "%s%s", s->enum_, s->cases.items[j].name));
            }
            DW(d, dflt ? "default:" : DF(d, "case %s:", join(d, &names, ", ")));
            md_vec_free(&names);
            indented(d, body);
        }
        DW(d, "}");
        if (all_named && !ir_teq(g->ret_type, T_NONE) && all_return(s)) DW(d, "panic(\"unreachable\")");
        break;
    }
    default: dyn_unimplemented(d, "statement");
    }
}

static void block(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    for (size_t i = 0; i < flat.count; ++i) stmt(d, flat.items[i]);
    md_vec_free(&flat);
}

/* ------------------------------------------------------------------------------------------------ declarations */

static void set_mutparams(Dyn *d, const IrFunc *f) {
    Go *g = GO(d);
    set_clear(&g->mutparams);
    for (size_t i = 0; i < f->params.count; ++i)
        if (f->params.items[i]->mut) set_add(&g->mutparams, f->params.items[i]->name);
}

static void set_names(Dyn *d, const IrList *body) {
    Go *g = GO(d);
    set_clear(&g->used);
    set_clear(&g->read);
    names_used(d, body, &g->used);
    names_read(d, body, &g->read);
}

static void finish_body(Dyn *d, const IrFunc *f) {
    block(d, &f->body);
    if (f->fails && ir_teq(f->ret, T_NONE) && !ends(&f->body)) DW(d, "return nil");
}

static void base_env(Dyn *d, const IrClass *c, const IrClass *target, MdMap *out) {
    MdMap env = {0};
    const IrClass *cur = c;
    while (cur && !IS(cur->name, target->name) && cur->base) {
        const IrClass *b = cls(d, cur->base->name);
        MdMap next = {0};
        for (size_t i = 0; i < b->tparams.count && i < cur->base->nargs; ++i)
            md_map_set(&next, b->tparams.items[i], (void *)ir_substitute(cur->base->args[i], &env));
        md_map_free(&env);
        env = next;
        cur = b;
    }
    *out = env;
}

static void method_body(Dyn *d, const IrClass *c, const IrClass *owner, const IrFunc *f, const char *rec,
                        const char *name) {
    Go *g = GO(d);
    MdMap old_env = g->env, old_mut = g->mutparams;
    const IrClass *old_self = g->self_cls;
    MdMap env = {0};
    if (!IS(owner->name, c->name) && owner->tparams.count) base_env(d, c, owner, &env);
    g->env = env;
    memset(&g->mutparams, 0, sizeof g->mutparams);
    set_mutparams(d, f);
    g->self_cls = c;
    begin(d, f->ret, f->fails, "");
    g->err_return = zero_err(d);
    set_names(d, &f->body);
    if (f->tparams.count) {
        /* Go methods can't have type parameters: a generic method is a function taking the object first */
        const char *sig = method_sig(d, f, DF(d, "%s_%s", c->name, name ? name : f->name));
        const char *paren = strchr(sig, '(');
        const char *head = md_format(d->A, "%.*s", (int)(paren - sig), sig), *rest = paren + 1;
        const char *params = *rest == ')' ? rest : DF(d, ", %s", rest);
        DW(d, DF(d, "func %s%s(%s%s {", head, tparams2(d, &c->tparams, &f->tparams), rec, params));
    } else {
        DW(d, DF(d, "func (%s) %s {", rec, method_sig(d, f, name)));
    }
    kw_in(d->w);
    finish_body(d, f);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    md_map_free(&g->env);
    md_map_free(&g->mutparams);
    g->env = old_env;
    g->mutparams = old_mut;
    g->self_cls = old_self;
}

static void static_method(Dyn *d, const IrClass *c, const IrFunc *f) {
    Go *g = GO(d);
    set_mutparams(d, f);
    begin(d, f->ret, f->fails, "");
    g->err_return = zero_err(d);
    set_names(d, &f->body);
    const char *sig = method_sig(d, f, f->name);
    const char *paren = strchr(sig, '(');
    DW(d, DF(d, "func %s_%.*s%s%s {", c->name, (int)(paren - sig), sig, tparams2(d, &c->tparams, &f->tparams), paren));
    kw_in(d->w);
    finish_body(d, f);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static void func(Dyn *d, const IrFunc *f) {
    Go *g = GO(d);
    set_mutparams(d, f);
    g->self_cls = NULL;
    begin(d, f->ret, f->fails, "");
    g->err_return = zero_err(d);
    set_names(d, &f->body);
    if (f->doc) {
        IrStrs lines = {0};
        kit_splitlines(d->A, f->doc, &lines);
        for (size_t i = 0; i < lines.count; ++i) DW(d, DF(d, "// %s", lines.items[i]));
        md_vec_free(&lines);
    }
    DW(d, DF(d, "func %s%s(%s)%s {", ident(d, f->name), tparams_of(d, &f->tparams), params_of(d, &f->params, true),
             ret_sig(d, f->ret, f->fails)));
    kw_in(d->w);
    finish_body(d, f);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static void interface(Dyn *d, const IrClass *c) {
    KWriter *w = d->w;
    DW(d, DF(d, "type %s%s interface {", iface_name(d, c->name), tparams_of(d, &c->tparams)));
    kw_in(w);
    IrStrs embeds = {0};
    const IrType *deps[64];
    size_t nd = 0;
    if (c->base) deps[nd++] = c->base;
    for (size_t i = 0; i < c->interfaces.count && nd < 64; ++i) deps[nd++] = c->interfaces.items[i];
    for (size_t i = 0; i < nd; ++i) {
        const char *args = deps[i]->nargs ? DF(d, "[%s]", type_list(d, deps[i]->args, deps[i]->nargs)) : "";
        md_vec_push(&embeds, DF(d, "%s%s", iface_name(d, deps[i]->name), args));
    }
    for (size_t i = 0; i < embeds.count; ++i) DW(d, embeds.items[i]);
    if (!embeds.count) DW(d, "String() string");
    md_vec_free(&embeds);
    if (!ir_is_interface(c))
        for (size_t i = 0; i < c->fields.count; ++i) {
            const IrField *f = c->fields.items[i];
            DW(d, DF(d, "%s() %s", cap(d, f->name), t(d, f->type)));
            DW(d, DF(d, "Ref%s() *%s", cap(d, f->name), t(d, f->type)));
        }
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (f->static_ || f->overrides || IS(f->name, "__str__")) continue;
        DW(d, method_sig(d, f, NULL));
    }
    kw_out(w);
    DW(d, "}");
    kw_empty(w);
}

typedef struct { const char *owner, *method; } SuperTarget;
typedef MD_VEC(SuperTarget) SuperTargets;

static int super_cmp(const void *a, const void *b) {
    const SuperTarget *x = a, *y = b;
    int c = strcmp(x->owner, y->owner);
    return c ? c : strcmp(x->method, y->method);
}

static void super_targets(Dyn *d, const MdMap *res, SuperTargets *out) {
    MD_VEC(IrFunc *) todo = {0};
    MD_VEC(IrFunc *) seen = {0};
    md_map_each(res, re) {
        Resolved *r = re->value;
        if (!r->f->abstract) md_vec_push(&todo, r->f);
    }
    while (todo.count) {
        IrFunc *f = todo.items[--todo.count];
        bool was = false;
        for (size_t i = 0; i < seen.count && !was; ++i) was = seen.items[i] == f;
        if (was) continue;
        md_vec_push(&seen, f);
        IrList nodes = {0};
        walk(d, f->body.items, f->body.count, &nodes);
        for (size_t i = 0; i < nodes.count; ++i) {
            IrNode *n = nodes.items[i];
            if (n->k != IR_SUPERCALL) continue;
            IrClass *owner = NULL;
            IrFunc *m = NULL;
            if (!ir_find_method(d->m, n->base, n->method, &owner, &m)) continue;
            bool have = false;
            for (size_t j = 0; j < out->count && !have; ++j)
                have = IS(out->items[j].owner, owner->name) && IS(out->items[j].method, n->method);
            if (!have) md_vec_push(out, ((SuperTarget){owner->name, n->method}));
            md_vec_push(&todo, m);
        }
        md_vec_free(&nodes);
    }
    md_vec_free(&todo);
    md_vec_free(&seen);
    if (out->count) qsort(out->items, out->count, sizeof *out->items, super_cmp);
}

static void struct_(Dyn *d, const IrClass *c, bool library) {
    KWriter *w = d->w;
    const char *tp = tparams_of(d, &c->tparams);
    const char *tn = c->tparams.count ? DF(d, "[%s]", join(d, &c->tparams, ", ")) : "";
    bool record = ir_is_record(c);
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (c->doc) {
        IrStrs lines = {0};
        kit_splitlines(d->A, c->doc, &lines);
        for (size_t i = 0; i < lines.count; ++i) DW(d, DF(d, "// %s", lines.items[i]));
        md_vec_free(&lines);
    }
    DW(d, DF(d, "type %s%s struct {", c->name, tp));
    for (size_t i = 0; i < fields.count; ++i)
        DW(d, DF(d, "\t%s %s", ident(d, fields.items[i]->name), t(d, fields.items[i]->type)));
    DW(d, "}");
    kw_empty(w);
    /* constructor */
    const char *made = record ? DF(d, "%s%s", c->name, tn) : DF(d, "*%s%s", c->name, tn);
    IrFields order = {0};
    ctor_order(d, c, &order);
    IrStrs ps = {0};
    for (size_t i = 0; i < order.count; ++i)
        md_vec_push(&ps, DF(d, "%s %s", ident(d, order.items[i]->name), t(d, order.items[i]->type)));
    md_vec_free(&order);
    DW(d, DF(d, "func New%s%s(%s)%s {", c->name, tp, join(d, &ps, ", "), ret_sig_s(d, made, c->ctor_fails)));
    md_vec_free(&ps);
    kw_in(w);
    IrStrs inits = {0};
    for (size_t i = 0; i < fields.count; ++i) {
        const char *n = ident(d, fields.items[i]->name);
        md_vec_push(&inits, DF(d, "%s: %s", n, n));
    }
    DW(d, DF(d, "self := %s%s%s{%s}", record ? "" : "&", c->name, tn, join(d, &inits, ", ")));
    md_vec_free(&inits);
    const char *zero_ = record ? DF(d, "%s%s{}", c->name, tn) : "nil";
    IrClassVec ch = {0};
    chain(d, c, &ch);
    for (size_t k = 0; k < ch.count; ++k) {
        KitRules rs = {0};
        kit_rule_checks(d->A, ch.items[k], &rs);
        for (size_t i = 0; i < rs.count; ++i) {
            const IrField *f = rs.items[i].field;
            const char *kind = rs.items[i].kind;
            const char *v = DF(d, "self.%s", ident(d, f->name));
            const char *cond;
            if (IS(kind, "required")) cond = DF(d, "%s == \"\"", v);
            else if (IS(kind, "lo")) cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", kit_bound(d->A, f, f->lo));
            else if (IS(kind, "hi")) cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", kit_bound(d->A, f, f->hi));
            else {
                IrStrs parts = {0};
                for (size_t j = 0; j < f->one_of.count; ++j)
                    md_vec_push(&parts, DF(d, "%s != %s", v, gs(d, f->one_of.items[j])));
                cond = join(d, &parts, " && ");
                md_vec_free(&parts);
            }
            DW(d, DF(d, "if %s {", cond));
            DW(d, DF(d, "\treturn %s, NewError(%s)", zero_, gs(d, rs.items[i].message)));
            DW(d, "}");
        }
        md_vec_free(&rs);
    }
    for (size_t k = 0; k < ch.count; ++k) {
        const IrClass *kc = ch.items[k];
        if (!kc->post_init) continue;
        const char *call = DF(d, "self.post_init_%s()", kc->name);
        if (kc->post_init->fails) {
            DW(d, DF(d, "if err := %s; err != nil {", call));
            DW(d, DF(d, "\treturn %s, err", zero_));
            DW(d, "}");
        } else {
            DW(d, call);
        }
    }
    DW(d, c->ctor_fails ? "return self, nil" : "return self");
    kw_out(w);
    DW(d, "}");
    kw_empty(w);
    const char *rec = record ? DF(d, "self %s%s", c->name, tn) : DF(d, "self *%s%s", c->name, tn);
    for (size_t k = 0; k < ch.count; ++k)
        if (ch.items[k]->post_init)
            method_body(d, c, ch.items[k], ch.items[k]->post_init, rec, DF(d, "post_init_%s", ch.items[k]->name));
    md_vec_free(&ch);
    MdMap res = {0};
    resolved(d, c, &res);
    md_map_each(&res, re) {
        Resolved *r = re->value;
        if (r->f->abstract || r->f->static_) continue;
        method_body(d, c, r->owner, r->f, rec, NULL);
    }
    SuperTargets supers = {0};
    super_targets(d, &res, &supers);
    for (size_t i = 0; i < supers.count; ++i) {
        IrClass *owner = cls(d, supers.items[i].owner);
        method_body(d, c, owner, md_map_get(&owner->methods, supers.items[i].method), rec,
                    DF(d, "super_%s_%s", supers.items[i].owner, supers.items[i].method));
    }
    md_vec_free(&supers);
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (f->static_) static_method(d, c, f);
    }
    /* accessors (for use through interfaces) */
    bool poly = is_poly(d, c->name);
    IrStrs anc = {0};
    ir_ancestors(d->m, c->name, &anc);
    for (size_t i = 0; i < anc.count && !poly; ++i) poly = is_poly(d, anc.items[i]);
    md_vec_free(&anc);
    if (poly || (library && c->is_tuple)) {
        for (size_t i = 0; i < fields.count; ++i) {
            const IrField *f = fields.items[i];
            const char *ft = t(d, f->type), *n = ident(d, f->name), *C = cap(d, f->name);
            DW(d, DF(d, "func (%s) %s() %s { return self.%s }", rec, C, ft, n));
            if (poly) DW(d, DF(d, "func (%s) Ref%s() *%s { return &self.%s }", rec, C, ft, n));
        }
        kw_empty(w);
    }
    if (record && !md_map_has(&c->methods, "__eq__")) {
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            const char *n = ident(d, fields.items[i]->name);
            md_vec_push(&parts, DF(d, "Eq(self.%s, other.%s)", n, n));
        }
        DW(d, DF(d, "func (%s) MdcEq(other %s%s) bool { return %s }", rec, c->name, tn,
                 parts.count ? join(d, &parts, " && ") : "true"));
        md_vec_free(&parts);
        kw_empty(w);
    }
    if (!md_map_has(&res, "__str__")) {
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&parts, DF(d, "\"%s=\" + Repr(self.%s)", fields.items[i]->name, ident(d, fields.items[i]->name)));
        const char *body = fields.count ? DF(d, "\"%s(\" + %s + \")\"", c->name, join(d, &parts, " + \", \" + "))
                                        : DF(d, "\"%s()\"", c->name);
        md_vec_free(&parts);
        DW(d, DF(d, "func (%s) String() string { return %s }", rec, body));
        kw_empty(w);
    }
    md_map_free(&res);
    md_vec_free(&fields);
}

/* ------------------------------------------------------------------------------------------------ module */

/* `\s*(import\s*)?\(?\s*"(fmt|os)"\s*\)?\s*`: an import of a package main.go imports already */
static bool imports_own(const char *s) {
    while (md_space(*s)) ++s;
    if (md_starts_with(s, "import")) {
        s += 6;
        while (md_space(*s)) ++s;
    }
    if (*s == '(') ++s;
    while (md_space(*s)) ++s;
    if (md_starts_with(s, "\"fmt\"")) s += 5;
    else if (md_starts_with(s, "\"os\"")) s += 4;
    else return false;
    while (md_space(*s)) ++s;
    if (*s == ')') ++s;
    while (md_space(*s)) ++s;
    return *s == 0;
}

static bool word_at(const char *line, size_t i, size_t len) {
    if (i > 0 && md_word(line[i - 1])) return false;
    return !md_word(line[i + len]);
}

/* `[0.0 for _ in range(n)]`: the variable `_` is `__` in Go, and Go rejects it if the body doesn't use it. */
static const char *drop_unused_underscore(Dyn *d, const char *line) {
    const char *decl = "for _, __ := range ";
    if (!strstr(line, decl)) return line;
    const char *rest = kit_replace(d->A, line, decl, "");
    for (const char *p = strstr(rest, "__"); p; p = strstr(p + 1, "__"))
        if (word_at(rest, (size_t)(p - rest), 2)) return line;
    return kit_replace(d->A, line, decl, "for range ");
}

static bool has_math_import(const char *text) {
    for (const char *p = text; p; p = strchr(p, '\n')) {
        if (*p == '\n') ++p;
        if (md_starts_with(p, "\t\"math\"") && (p[7] == '\n' || p[7] == 0)) return true;
        if (md_starts_with(p, "import")) {
            const char *q = p + 6;
            if (!md_space(*q)) continue;
            while (md_space(*q)) ++q;
            if (md_starts_with(q, "\"math\"")) return true;
        }
    }
    return false;
}

static void no_glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)A, (void)funcs, (void)dests, (void)out;
}

static const KitPack PACK = {"go", false, no_glue};

static const char *module(Dyn *d, bool library) {
    const IrModule *m = d->m;
    Go *g = GO(d);
    KWriter *w = d->w;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    if (library) {
        DW(d, DF(d, "package algodown_%s", m->name));
    } else {
        DW(d, DF(d, "// Build: go build . && ./%s", m->name));
        DW(d, "package main");
        kw_empty(w);
        DW(d, "import (\n\t\"fmt\"\n\t\"os\"\n)");
    }
    IrStrs imports = {0}, native = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "//", "import", true, &imports, &native);
    for (size_t i = 0; i < imports.count; ++i)
        if (!imports_own(imports.items[i])) DW(d, imports.items[i]);
    kw_empty(w);
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        kw_source(d->w, "//", d->spec, k->line);
        /* a Go constant must be a constant expression: computed values (`PI * 2`) are package variables */
        const IrNode *v = k->value;
        bool literal = v->k == IR_CONST && !(v->cv == CV_FLOAT && (isnan(v->f) || isinf(v->f) || (v->f == 0 && signbit(v->f))));
        const char *kw = literal && is_prim(d, k->type) && k->type->kind != TY_NAMED ? "const" : "var";
        DW(d, DF(d, "%s %s %s = %s", kw, k->name, t(d, k->type), e(d, k->value, 0)));
    }
    if (m->consts.live) kw_empty(w);
    md_map_each(&m->enums, ee) {
        const IrEnum *en = ee->value;
        DW(d, DF(d, "type %s int", en->name));
        kw_empty(w);
        DW(d, "const (");
        for (size_t i = 0; i < en->members.count; ++i)
            DW(d, DF(d, "\t%s%s %s = %lld", en->name, en->members.items[i].name, en->name,
                     (long long)en->members.items[i].value));
        DW(d, ")");
        kw_empty(w);
        DW(d, DF(d, "func (v %s) String() string {", en->name));
        DW(d, "\tswitch v {");
        for (size_t i = 0; i < en->members.count; ++i) {
            DW(d, DF(d, "\tcase %s%s:", en->name, en->members.items[i].name));
            DW(d, DF(d, "\t\treturn \"%s.%s\"", en->name, en->members.items[i].name));
        }
        DW(d, "\t}");
        DW(d, "\treturn \"?\"");
        DW(d, "}");
        kw_empty(w);
    }
    IrClassVec order = {0};
    ir_class_order(m, &order);
    for (size_t i = 0; i < order.count; ++i)
        if (ir_is_interface(order.items[i]) || is_poly(d, order.items[i]->name)) interface(d, order.items[i]);
    for (size_t i = 0; i < order.count; ++i) {
        const IrClass *c = order.items[i];
        if (ir_is_interface(c) || (c->abstract && !ir_is_record(c))) {
            md_map_each(&c->methods, me) {
                const IrFunc *f = me->value;
                if (f->static_) static_method(d, c, f);
            }
            continue;
        }
        struct_(d, c, library);
    }
    md_vec_free(&order);
    for (size_t i = 0; i < native.count; ++i) DW(d, native.items[i]);
    md_vec_free(&imports);
    md_vec_free(&native);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (f->native) continue;
        const char *saved_spec = d->spec;
        d->spec = kit_func_source(d->A, f, saved_spec);
        kw_source(d->w, "//", d->spec, f->line);
        func(d, f);
        d->spec = saved_spec;
    }
    if (!library) {
        DW(d, "func run() error {");
        kw_in(w);
        begin(d, T_NONE, true, "return err");
        set_clear(&g->mutparams);
        g->self_cls = NULL;
        set_names(d, &m->main);
        block(d, &m->main);
        DW(d, "return nil");
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
        DW(d, "func main() {");
        kw_in(w);
        DW(d, "defer func() {");
        DW(d, "\tif r := recover(); r != nil {");
        DW(d, "\t\tfmt.Fprintln(os.Stderr, \"error:\", r)");
        DW(d, "\t\tos.Exit(1)");
        DW(d, "\t}");
        DW(d, "}()");
        DW(d, "if err := run(); err != nil {");
        DW(d, "\tfmt.Fprintln(os.Stderr, \"error: \"+err.Error())");
        DW(d, "\tos.Exit(1)");
        DW(d, "}");
        kw_out(w);
        DW(d, "}");
    }
    if (g->uses_now) {
        kw_empty(w);
        DW(d, "// mdcNow returns v. As a call, it runs before the calls after it, which may change what v was read from.");
        DW(d, "func mdcNow[T any](v T) T { return v }");
    }
    const char *text = kit_replace(d->A, kw_text(w), "for _, _ := range ", "for range ");  /* a loop variable unused */
    IrStrs lines = {0};
    for (const char *p = text;;) {
        const char *nl = strchr(p, '\n');
        const char *line = nl ? md_format(d->A, "%.*s", (int)(nl - p), p) : p;
        md_vec_push(&lines, drop_unused_underscore(d, line));
        if (!nl) break;
        p = nl + 1;
    }
    text = join(d, &lines, "\n");
    md_vec_free(&lines);
    if (library && g->uses_math)
        return kit_replace(d->A, text, DF(d, "package algodown_%s\n", m->name),
                           DF(d, "package algodown_%s\n\nimport \"math\"\n", m->name));
    if (g->uses_math && !has_math_import(text)) {
        const char *from = "import (\n\t\"fmt\"\n";
        const char *at = strstr(text, from);
        if (at)
            text = DF(d, "%.*simport (\n\t\"fmt\"\n\t\"math\"\n%s", (int)(at - text), text, at + strlen(from));
    }
    return text;
}

/* ------------------------------------------------------------------------------------------------ the pack */

/* The oldest Go whose rules the program follows. What is written here needs 1.18, for generics. Go code in the spec may
 * use what came later, and gets the rules it has always had here. */
static const char *language(const IrModule *m) { return m->natives.count ? "1.22" : "1.18"; }

/* mdc.go and the version modules, runtime/mdc_go_<major>_<minor>.go. Go itself picks the modules: each starts with the
 * build constraint `//go:build go<major>.<minor>`. */
static void runtime(Dyn *d, const MdFiles *out, const char *package) {
    for (size_t i = 0; i < MD_RUNTIME_FILE_COUNT; ++i)
        bk_file(out, md_runtime_files[i].path, kit_replace(d->A, md_runtime_files[i].text, "package main", package));
}

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "main.go", module(d, false));
    runtime(d, out, "package main");
    bk_file(out, "go.mod", DF(d, "module algodown_%s\n\ngo %s\n", d->m->name, language(d->m)));
}

/* The top-level names of mdc.go (`^(?:func|type|var|const) (\w+)`). */
static void runtime_names(Dyn *d, MdMap *out) {
    const char *text = bk_runtime(md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.go");
    static const char *const heads[] = {"func ", "type ", "var ", "const ", NULL};
    for (const char *p = text; p && *p;) {
        for (size_t i = 0; heads[i]; ++i) {
            if (!md_starts_with(p, heads[i])) continue;
            const char *s = p + strlen(heads[i]), *q = s;
            while (md_word(*q)) ++q;
            if (q > s) set_add(out, md_format(d->A, "%.*s", (int)(q - s), s));
            break;
        }
        p = strchr(p, '\n');
        if (p) ++p;
    }
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Go *g = md_alloc(A, sizeof *g);
    memset(g, 0, sizeof *g);
    g->ret_type = T_NONE;
    g->err_return = "return err";
    d->lang = g;
    runtime_names(d, &g->runtime_names);
    d->indent_unit = "\t";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
    kit_order(A, m, &d->order);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static void write_library(Dyn *d, const MdFiles *out) {
    bk_file(out, "library.go", module(d, true));
    runtime(d, out, DF(d, "package algodown_%s", d->m->name));
    bk_file(out, "go.mod",
            DF(d, "module algodown-%s\n\ngo %s\n", kit_replace(d->A, d->m->name, "_", "-"), language(d->m)));
}

ALGODOWN_GENERATOR_EXPORT bool ALGODOWN_LIBRARY_SYMBOL(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write_library);
}

static const char *native_sig_text(Dyn *d, const IrFunc *f) {
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i)
        md_vec_push(&ps, DF(d, "%s %s", ident(d, f->params.items[i]->name), t(d, f->params.items[i]->type)));
    const char *s = DF(d, "func %s(%s)%s", ident(d, f->name), join(d, &ps, ", "), ret_sig(d, f->ret, false));
    md_vec_free(&ps);
    return s;
}

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, native_sig_text); }

static const char *const GO_TOOLS[] = {"go", NULL};

static char *available(const MdHost *host) {
    char *go = bk_find_tool(host, GO_TOOLS, NULL);
    if (!go) return bk_strdup("no go toolchain on PATH");
    char *version = host->capture((const char *const[]){go, "version", NULL});
    free(go);
    const char *text = version ? strstr(version, " go") : NULL;
    int major = 0, minor = 0;
    char *why = NULL;
    if (text && sscanf(text, " go%d.%d", &major, &minor) == 2 && (major < 1 || (major == 1 && minor < 18))) {
        char buf[96];
        snprintf(buf, sizeof buf, "Go %d.%d is too old (needs 1.18+)", major, minor);
        why = bk_strdup(buf);
    }
    free(version);
    return why;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
#if defined(_WIN32)
    const char *exe = bk_keepf("%s.exe", project);
#else
    const char *exe = bk_keep(project);
#endif
    char *go = bk_find_tool(host, GO_TOOLS, NULL);
    const char *tool = bk_keep(go ? go : "go");
    free(go);
    return (MdRunCommands){NULL, bk_argv(tool, "build", "-o", exe, ".", NULL),
                           bk_argv(bk_keepf("%s/%s", out_dir, exe), NULL), bk_argv("GOFLAGS=-mod=mod", NULL)};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {"golang", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "go", "Go", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
