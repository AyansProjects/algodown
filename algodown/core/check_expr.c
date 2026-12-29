/* Expressions and calls: the part of the reference's core/check.py from `expr` to `join`. */
#include "check_internal.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define NEW(k, ln, ty) ir_node(C->A, (k), (ln), (ty))

static const char *const MATH_APPROX[] = {"exp", "log", "log2", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                          "sinh", "cosh", "tanh", "atan2", NULL};
static const char *const STR_METHODS[] = {"upper", "lower", "strip", "lstrip", "rstrip", "startswith", "endswith",
                                          "find", "count", "replace", "split", "join"};
static const char *const SET_METHODS[] = {"add", "remove", "discard", "clear", "update", "union", "intersection",
                                          "difference", "issubset", "issuperset", "isdisjoint"};

static bool one_of(const char *s, const char *const *list) {
    for (size_t i = 0; list[i]; ++i)
        if (strcmp(s, list[i]) == 0) return true;
    return false;
}

#define IS(s, lit) (strcmp((s), (lit)) == 0)

bool md_is_builtin(const char *name);

/* ------------------------------------------------------------------------------------------------ helpers */

static IrClass *class_of(Checker *C, const IrType *t) {
    return t->kind == TY_NAMED ? ir_class(C->m, t->name) : NULL;
}

static bool inside(Checker *C, const char *cls) {
    return C->cls && ir_is_subtype(C->m, C->cls->name, cls);
}

static void no_keywords(Checker *C, const PyNode *node, const char *what, int ln) {
    if (node->u.Call.keywords.count) {
        const PyNode *k = node->u.Call.keywords.items[0];
        cerr(C, ln, fmt(C, "%s is a built-in: pass its arguments by position", what), k->u.keyword.value,
             "keyword arguments are not supported: `%s=`", k->u.keyword.arg);
    }
}

const char *cur_key(Checker *C) {
    if (C->lambdas.count) return md_vec_last(&C->lambdas)->key;
    if (!C->fn) return "<const>";
    if (IS(C->fn->name, "<main>")) return "main";
    return func_key(C, C->fn);
}

static MdMap *calls_set(Checker *C, const char *key) {
    MdMap *s = md_map_get(&C->calls, key);
    if (!s) {
        s = md_alloc(C->A, sizeof *s);
        memset(s, 0, sizeof *s);
        md_map_set(&C->calls, md_strdup(C->A, key), s);
    }
    return s;
}

/* Record a call for `fails` analysis (calls inside `try` are handled there). */
void edge(Checker *C, const char *callee) {
    MdMap *s = calls_set(C, cur_key(C));
    if (C->try_depth == 0) set_add(s, md_strdup(C->A, callee));
}

/* ------------------------------------------------------------------------------------------------ typing helpers */

static bool upcast_args(Checker *C, const IrType *src, const IrType *dst);

bool assignable(Checker *C, const IrType *src, const IrType *dst) {
    if (ir_teq(src, dst)) return true;
    if (ir_teq(src, T_INT) && ir_teq(dst, T_FLOAT)) return true;
    if (dst->kind == TY_OPT)
        return ir_teq(src, T_NONE) || assignable(C, src, dst->elem) ||
               (src->kind == TY_OPT && assignable(C, src->elem, dst->elem));
    if (src->kind == TY_LIST && dst->kind == TY_LIST && ir_teq(src->elem, T_UNKNOWN)) return true;
    if (src->kind == TY_DICT && dst->kind == TY_DICT && ir_teq(src->elem, T_UNKNOWN)) return true;
    if (src->kind == TY_SET && dst->kind == TY_SET && ir_teq(src->elem, T_UNKNOWN)) return true;
    if (src->kind == TY_NAMED && dst->kind == TY_NAMED && ir_class(C->m, src->name)) {
        if (IS(src->name, dst->name)) return ir_teq(src, dst);
        IrStrs anc = {0};
        ir_ancestors(C->m, src->name, &anc);
        bool found = false;
        for (size_t i = 0; i < anc.count; ++i) found = found || IS(anc.items[i], dst->name);
        md_vec_free(&anc);
        return found && upcast_args(C, src, dst);
    }
    return false;
}

/* t seen as the base class or interface `pattern` names, with type arguments filled in. */
static const IrType *as_ancestor(Checker *C, const IrType *t, const IrType *pattern) {
    if (!(t->kind == TY_NAMED && pattern->kind == TY_NAMED && ir_class(C->m, t->name))) return NULL;
    if (IS(t->name, pattern->name)) return t;
    IrClass *c = ir_class(C->m, t->name);
    MdMap env = {0};
    tparam_env(&c->tparams, t->args, t->nargs, &env);
    for (size_t i = 0; i <= c->interfaces.count; ++i) {
        const IrType *dep = i == 0 ? c->base : c->interfaces.items[i - 1];
        if (!dep) continue;
        const IrType *found = as_ancestor(C, ir_substitute(dep, &env), pattern);
        if (found) {
            md_map_free(&env);
            return found;
        }
    }
    md_map_free(&env);
    return NULL;
}

static bool upcast_args(Checker *C, const IrType *src, const IrType *dst) {
    IrClass *c = ir_class(C->m, src->name);
    MdMap env = {0};
    tparam_env(&c->tparams, src->args, src->nargs, &env);
    bool result = false;
    for (size_t i = 0; i <= c->interfaces.count; ++i) {
        const IrType *dep = i == 0 ? c->base : c->interfaces.items[i - 1];
        if (!dep) continue;
        const IrType *seen = ir_substitute(dep, &env);
        if (IS(seen->name, dst->name)) {
            result = ir_teq(seen, dst);
            break;
        }
        if (ir_class(C->m, seen->name) && upcast_args(C, seen, dst)) {
            result = true;
            break;
        }
    }
    md_map_free(&env);
    return result;
}

IrNode *coerce(Checker *C, IrNode *e, const IrType *t, int ln, const PyNode *node) {
    if (!t || ir_teq(e->ty, t)) return e;
    if (ir_is_tensor(t) && ir_is_tensor(e->ty)) return tensor_coerce(C, e, t, ln, node);
    if (!assignable(C, e->ty, t)) {
        const char *what = node ? unparse(C, node) : "the value";
        const char *hint = NULL;
        if (e->ty->kind == TY_OPT && assignable(C, e->ty->elem, t))
            hint = node ? none_hint(C, node) : "check that it is not None first";
        else if (ir_teq(e->ty, T_FLOAT) && ir_teq(t, T_INT))
            hint = "convert with int(...) or round(...)";
        cerr(C, ln, hint, node, "%s is %s, but %s is needed here", what, e->ty->text, t->text);
    }
    if (ir_teq(e->ty, T_INT) && ir_teq(t, T_FLOAT)) {
        if (e->k == IR_CONST) return ir_const_float(C->A, e->line, (double)e->i);
        IrNode *b = NEW(IR_BUILTIN, e->line, T_FLOAT);
        b->name = "float";
        md_vec_push(&b->args, e);
        return b;
    }
    if (t->kind == TY_OPT) {
        if (ir_teq(e->ty, T_NONE) || (e->k == IR_CONST && e->cv == CV_NONE)) return ir_const_none(C->A, e->line, t);
        if (e->ty->kind == TY_OPT) return e;
        IrNode *inner = coerce(C, e, t->elem, ln, node);
        IrNode *b = NEW(IR_BUILTIN, e->line, t);
        b->name = "some";
        md_vec_push(&b->args, inner);
        return b;
    }
    if (e->ty->kind == TY_LIST && ir_teq(e->ty->elem, T_UNKNOWN)) {
        e->ty = t;
        return e;
    }
    if (e->ty->kind == TY_DICT && ir_teq(e->ty->elem, T_UNKNOWN)) {
        e->ty = t;
        return e;
    }
    if (e->ty->kind == TY_SET && ir_teq(e->ty->elem, T_UNKNOWN) && t->kind == TY_SET) {
        e->ty = t;
        return e;
    }
    if (e->ty->kind == TY_NAMED && t->kind == TY_NAMED && !IS(e->ty->name, t->name)) {
        IrNode *u = NEW(IR_UPCAST, e->line, t);
        u->operand = e;
        return u;
    }
    return e;
}

IrNode *coerce_int(Checker *C, IrNode *e, int ln, const PyNode *node) {
    if (!ir_teq(e->ty, T_INT)) cerr(C, ln, NULL, node, "an index or count must be an int, not %s", e->ty->text);
    return e;
}

const IrType *join(Checker *C, const IrType *a, const IrType *b, int ln, const PyNode *node) {
    if (ir_teq(a, b)) return a;
    if ((ir_teq(a, T_INT) && ir_teq(b, T_FLOAT)) || (ir_teq(a, T_FLOAT) && ir_teq(b, T_INT))) return T_FLOAT;
    if (ir_teq(a, T_NONE)) return b->kind == TY_OPT ? b : ir_opt_t(b);
    if (ir_teq(b, T_NONE)) return a->kind == TY_OPT ? a : ir_opt_t(a);
    if (assignable(C, a, b)) return b;
    if (assignable(C, b, a)) return a;
    if (a->kind == TY_NAMED && b->kind == TY_NAMED) {
        IrStrs aa = {0}, bb = {0};
        ir_ancestors(C->m, a->name, &aa);
        ir_ancestors(C->m, b->name, &bb);
        for (size_t i = 0; i < aa.count; ++i)
            for (size_t j = 0; j < bb.count; ++j)
                if (IS(aa.items[i], bb.items[j])) return ir_named(aa.items[i], NULL, 0);
    }
    cerr(C, ln, "values in one list (or both branches) must have one type", node, "mixes %s and %s", a->text, b->text);
}

const IrType *binop_type(Checker *C, const char *op, const IrType *lt, const IrType *rt, int ln, const PyNode *node) {
    if (IS(op, "+") && ir_teq(lt, T_STR) && ir_teq(rt, T_STR)) return T_STR;
    if (IS(op, "+") && lt->kind == TY_LIST && ir_teq(lt, rt)) return lt;
    if (IS(op, "*") && ir_teq(lt, T_STR) && ir_teq(rt, T_INT)) return T_STR;
    if (!(ir_is_numeric(lt) && ir_is_numeric(rt)))
        cerr_code(C, MD_DIAG_OPERANDS, ln, (ir_teq(lt, T_STR) || ir_teq(rt, T_STR)) ? "convert with str(...)" : NULL, node,
             "`%s` needs numbers, got %s and %s", op, lt->text, rt->text);
    if (IS(op, "/")) return T_FLOAT;
    return ir_teq(lt, T_INT) && ir_teq(rt, T_INT) ? T_INT : T_FLOAT;
}

static IrNode *library_call(Checker *C, const char *name, IrList *args, int ln, const char *what) {
    bool own = false;
    for (size_t i = 0; i < C->prog->core.count; ++i) own = own || md_map_has(&C->prog->core.items[i]->library, name);
    if (!md_map_has(&C->m->funcs, name) || !own) {
        const char *hint = md_map_has(&C->m->funcs, name)
                               ? fmt(C, "rename your `%s`: the compiler uses that name for %s", name, what)
                               : "the standard library module `elementary` is missing from this installation";
        cerr(C, ln, hint, NULL, "%s needs the library function `%s`", what, name);
    }
    edge(C, name);
    IrNode *c = NEW(IR_CALL, ln, T_FLOAT);
    c->func = name;
    c->args = *args;
    return c;
}

/* ------------------------------------------------------------------------------------------------ sets */

void set_elem_check(Checker *C, const IrType *t, int line, const PyNode *node) {
    if (!ir_teq(t, T_INT) && !ir_teq(t, T_STR) && !ir_teq(t, T_BOOL) &&
        !(t->kind == TY_NAMED && md_map_has(&C->m->enums, t->name)) && !ir_teq(t, T_UNKNOWN))
        cerr(C, line, "use a list, or a dict keyed by a field", node, "set items must be int, str, bool or an enum, not %s",
             t->text);
}

static void all_subclasses(Checker *C, const char *name, IrStrs *out) {
    md_map_each(&C->m->classes, e) {
        IrStrs anc = {0};
        ir_ancestors(C->m, e->key, &anc);
        for (size_t i = 0; i < anc.count; ++i)
            if (IS(anc.items[i], name)) {
                md_vec_push(out, e->key);
                break;
            }
        md_vec_free(&anc);
    }
}

/* t holds a `kind` (TY_SET or TY_FUNC) anywhere, through fields of the classes it may be. */
static bool has_set(Checker *C, const IrType *t, MdMap *seen, IrTypeKind kind) {
    if (t->kind == kind) return true;
    if (t->kind == TY_LIST || t->kind == TY_SET) return has_set(C, t->elem, seen, kind);
    if (t->kind == TY_DICT) return has_set(C, t->value, seen, kind);
    if (t->kind == TY_OPT) return has_set(C, t->elem, seen, kind);
    if (!(t->kind == TY_NAMED && ir_class(C->m, t->name)) || set_has(seen, t->key)) return false;
    set_add(seen, t->key);
    IrStrs names = {0};
    md_vec_push(&names, t->name);
    all_subclasses(C, t->name, &names);
    for (size_t i = 0; i < names.count; ++i) {
        IrClass *c = ir_class(C->m, names.items[i]);
        if (!c->is_tuple && ir_find_method(C->m, names.items[i], "__str__", NULL, NULL)) continue;
        MdMap env = {0};
        if (IS(names.items[i], t->name)) tparam_env(&c->tparams, t->args, t->nargs, &env);
        if (!ir_is_interface(c)) {
            IrFields fields = {0};
            ir_all_fields(C->m, names.items[i], &fields);
            for (size_t j = 0; j < fields.count; ++j)
                if (has_set(C, ir_substitute(fields.items[j]->type, &env), seen, kind)) {
                    md_vec_free(&fields);
                    md_map_free(&env);
                    md_vec_free(&names);
                    return true;
                }
            md_vec_free(&fields);
        }
        md_map_free(&env);
    }
    md_vec_free(&names);
    return false;
}

/* Python prints a set in hash order, which differs from run to run; so a value that contains a set can't be printed
 * or turned into text. Functions have no printed form in common. */
void printable(Checker *C, const IrType *t, int ln, const PyNode *node) {
    MdMap seen = {0};
    if (ir_has_func(t) || has_set(C, t, &seen, TY_FUNC))
        cerr(C, ln, "print its other parts, or give the class a `__str__`", node,
             "`%s` is or holds a function, which can't be printed", unparse(C, node));
    md_map_free(&seen);
    if (t->kind == TY_SET) cerr_code(C, MD_DIAG_PRINT_SET, ln, fmt(C, "print `sorted(%s)`", unparse(C, node)), node, "a set prints in no fixed order");
    MdMap seen2 = {0};
    if (has_set(C, t, &seen2, TY_SET))
        cerr_code(C, MD_DIAG_PRINT_SET, ln, "print its parts (a set as `sorted(s)`), or give the class a `__str__`", node,
             "`%s` contains a set, which prints in no fixed order", unparse(C, node));
    md_map_free(&seen2);
}

static IrNode *set_literal(Checker *C, const PyNode *node, Scope *scope, int ln, const IrType *expected) {
    const IrType *et = expected && expected->kind == TY_SET ? expected->elem : NULL;
    IrList elems = {0};
    for (size_t i = 0; i < node->u.Set.elts.count; ++i) md_vec_push(&elems, expr(C, node->u.Set.elts.items[i], scope, et));
    if (!et) {
        et = elems.items[0]->ty;
        for (size_t i = 1; i < elems.count; ++i) et = join(C, et, elems.items[i]->ty, ln, node);
    }
    set_elem_check(C, et, ln, node);
    IrNode *s = NEW(IR_SETLIT, ln, ir_set_t(et));
    for (size_t i = 0; i < elems.count; ++i) md_vec_push(&s->elems, coerce(C, elems.items[i], et, ln, NULL));
    md_vec_free(&elems);
    return s;
}

static IrNode *set_call(Checker *C, const PyNode *node, Scope *scope, int ln, const IrType *expected) {
    if (!node->u.Call.args.count)
        return NEW(IR_SETLIT, ln, expected && expected->kind == TY_SET ? expected : ir_set_t(T_UNKNOWN));
    if (node->u.Call.args.count != 1) cerr(C, ln, NULL, node, "`set(xs)` takes one list");
    IrNode *v = expr(C, node->u.Call.args.items[0], scope, NULL);
    if (!(v->ty->kind == TY_LIST || v->ty->kind == TY_SET))
        cerr(C, ln, NULL, node, "`set(...)` needs a list or set, not %s", v->ty->text);
    set_elem_check(C, v->ty->elem, ln, node);
    IrNode *b = NEW(IR_BUILTIN, ln, ir_set_t(v->ty->elem));
    b->name = "set";
    md_vec_push(&b->args, v);
    return b;
}

static IrNode *builtin_method_node(Checker *C, const IrType *ty, int ln, IrNode *obj, const char *name, const char *recv) {
    IrNode *b = NEW(IR_BUILTINMETHOD, ln, ty);
    b->obj = obj;
    b->name = name;
    b->recv = recv;
    return b;
}

static IrNode *set_method(Checker *C, IrNode *obj, const IrType *t, const char *name, IrList *vals, const PyNode *node,
                          int ln) {
    size_t n = vals->count;
    bool known = false;
    for (size_t i = 0; i < sizeof SET_METHODS / sizeof *SET_METHODS; ++i) known = known || IS(name, SET_METHODS[i]);
    if (!known) {
        const char *hint = IS(name, "pop") ? "a set has no order, so no item comes first; use `sorted(s)[0]` or `min(s)`"
                                           : did_you_mean(C, name, SET_METHODS, sizeof SET_METHODS / sizeof *SET_METHODS);
        cerr(C, ln, hint, node, "set has no method `%s`", name);
    }
    if (IS(name, "add") || IS(name, "remove") || IS(name, "discard") || IS(name, "clear") || IS(name, "update"))
        mutating_use(C, obj, node);
    if (IS(name, "clear")) {
        if (n) cerr(C, ln, NULL, node, "`.clear()` takes no arguments");
        return builtin_method_node(C, T_NONE, ln, obj, name, "set");
    }
    if (n != 1) cerr(C, ln, NULL, node, "`.%s()` takes one argument", name);
    if (IS(name, "add") || IS(name, "remove") || IS(name, "discard")) {
        IrNode *b = builtin_method_node(C, T_NONE, ln, obj, name, "set");
        md_vec_push(&b->args, coerce(C, vals->items[0], t->elem, ln, NULL));
        return b;
    }
    IrNode *other = vals->items[0];
    if (other->ty->kind != TY_SET || !assignable(C, other->ty, t))
        cerr(C, ln, "make one with `set(xs)`", node, "`.%s()` needs a %s, not %s", name, t->text, other->ty->text);
    other = coerce(C, other, t, ln, NULL);
    const IrType *ret = IS(name, "update") ? T_NONE
                        : (IS(name, "issubset") || IS(name, "issuperset") || IS(name, "isdisjoint")) ? T_BOOL : t;
    IrNode *b = builtin_method_node(C, ret, ln, obj, name, "set");
    md_vec_push(&b->args, other);
    return b;
}

/* ------------------------------------------------------------------------------------------------ tuples */

static IrNode *tuple_literal(Checker *C, const PyNode *node, Scope *scope, int ln, const IrType *expected) {
    size_t n = node->u.List.elts.count;
    if (n < TUPLE_MIN || n > TUPLE_MAX)
        cerr(C, ln, "use a list, or a `## Record:` with named fields", node, "tuples have %d to %d items", TUPLE_MIN,
             TUPLE_MAX);
    if (expected && expected->kind == TY_OPT) expected = expected->elem;
    bool want = expected && ir_is_tuple(expected) && expected->nargs == n;
    IrList vals = {0};
    for (size_t i = 0; i < n; ++i) {
        const PyNode *e = node->u.List.elts.items[i];
        if (e->kind == PY_Starred) cerr(C, ln, NULL, e, "`*` unpacking is not supported");
        IrNode *v = value_expr(C, e, scope, want ? expected->args[i] : NULL, ln);
        if (ir_teq(v->ty, T_NONE) || ir_has_unknown(v->ty))
            cerr(C, ln, "annotate the variable: `t: tuple[int, int | None] = ...`", e,
                 "can't tell the type of `%s` in this tuple", unparse(C, e));
        md_vec_push(&vals, v);
    }
    for (size_t i = 0; i < n; ++i)
        if (ir_has_func(vals.items[i]->ty))
            cerr(C, ln, "use a list, or a class with function fields", node->u.List.elts.items[i], "tuples can't hold functions");
    ensure_tuple(C, n);
    const IrType *ts[TUPLE_MAX];
    for (size_t i = 0; i < n; ++i) ts[i] = vals.items[i]->ty;
    const IrType *tt = ir_tuple_t(ts, n);
    IrNode *out = NEW(IR_NEW, ln, tt);
    out->cls = tt->name;
    for (size_t i = 0; i < n; ++i) md_vec_push(&out->targs, ts[i]);
    out->args = vals;
    return out;
}

static IrNode *tuple_item(Checker *C, IrNode *obj, const PyNode *node, int ln) {
    const PyNode *s = node->u.Subscript.slice;
    bool ok = false;
    int64_t k = 0;
    if (s->kind == PY_Constant && s->u.Constant.kind == PY_C_INT && !s->u.Constant.big) {
        k = s->u.Constant.integer;
        ok = true;
    } else if (s->kind == PY_UnaryOp && s->u.UnaryOp.op == PY_USub && s->u.UnaryOp.operand->kind == PY_Constant &&
               s->u.UnaryOp.operand->u.Constant.kind == PY_C_INT && !s->u.UnaryOp.operand->u.Constant.big) {
        k = -s->u.UnaryOp.operand->u.Constant.integer;
        ok = true;
    }
    if (!ok)
        cerr(C, ln, "items can have different types, so the position must be known", node,
             "tuple items are read with a number: `t[0]`");
    int64_t n = (int64_t)obj->ty->nargs;
    int64_t i = k < 0 ? k + n : k;
    if (i < 0 || i >= n) cerr(C, ln, NULL, node, "index %lld is out of range for %s", (long long)k, obj->ty->text);
    IrNode *f = NEW(IR_FIELDGET, ln, obj->ty->args[i]);
    f->obj = obj;
    f->name = fmt(C, "v%lld", (long long)i);
    f->owner = obj->ty->name;
    return f;
}

/* ------------------------------------------------------------------------------------------------ fields */

void field_mutated(Checker *C, IrNode *fg) {
    IrClass *owner = ir_class(C->m, fg->owner);
    if (owner && owner->is_tuple)
        cerr(C, fg->line, "copy the item first: `items = copy(t[0])`", NULL,
             "tuples can't be changed, nor the lists and dicts in them");
    if (owner && ir_is_record(owner))
        cerr(C, fg->line, "use a class", NULL, "records are immutable: `%s` can't change", fg->name);
    if (fg->obj->k == IR_NAME && IS(fg->obj->kind, "self") && C->fn) C->fn->mutates_self = true;
}

IrNode *field_get(Checker *C, IrNode *obj, const char *name, int ln, const PyNode *node) {
    const PyNode *value = node->kind == PY_Attribute ? node->u.Attribute.value : node;
    if (ir_is_tuple(obj->ty))
        cerr(C, ln, NULL, node, "tuples have no fields; read items by position: `%s[0]`", unparse(C, value));
    if (obj->ty->kind == TY_OPT) cerr(C, ln, none_hint(C, value), node, "`%s` may be None", unparse(C, value));
    IrClass *c = class_of(C, obj->ty);
    if (!c) cerr(C, ln, NULL, node, "%s has no field `%s`", obj->ty->text, name);
    MdMap env = {0};
    tparam_env(&c->tparams, obj->ty->args, obj->ty->nargs, &env);
    for (IrClass *cur = c; cur; cur = cur->base ? ir_class(C->m, cur->base->name) : NULL) {
        for (size_t i = 0; i < cur->fields.count; ++i) {
            IrField *f = cur->fields.items[i];
            if (!IS(f->name, name)) continue;
            if (ir_field_private(f) && !inside(C, cur->name))
                cerr(C, ln, NULL, node, "`%s` is private to %s", name, cur->name);
            MdMap benv = {0};
            base_env(C, c, cur, &env, &benv);
            IrNode *g = NEW(IR_FIELDGET, ln, ir_substitute(f->type, &benv));
            g->obj = obj;
            g->name = name;
            g->owner = cur->name;
            md_map_free(&benv);
            md_map_free(&env);
            return g;
        }
    }
    if (ir_find_method(C->m, c->name, name, NULL, NULL)) {
        const char *src = unparse(C, node);
        cerr(C, ln, fmt(C, "to pass it as a value, wrap it: `lambda: %s()`", src), node,
             "`%s` is a method; call it: `%s()`", name, src);
    }
    IrStrs fields = {0};
    if (!ir_is_interface(c)) {
        IrFields all = {0};
        ir_all_fields(C->m, c->name, &all);
        for (size_t i = 0; i < all.count; ++i) md_vec_push(&fields, all.items[i]->name);
    }
    cerr(C, ln, did_you_mean_strs(C, name, &fields), node, "%s has no field `%s`", c->name, name);
}

/* ------------------------------------------------------------------------------------------------ names */

static IrNode *func_ref(Checker *C, const char *name, int ln, const PyNode *node);

static void capture(Checker *C, const char *name, VarInfo *v, Scope *scope, int ln, const PyNode *node) {
    MD_VEC(Scope *) chain = {0};
    Scope *s = scope;
    while (s && !md_map_has(&s->vars, name)) {
        md_vec_push(&chain, s);
        s = s->parent;
    }
    if (!s) {
        md_vec_free(&chain);
        return;
    }
    MD_VEC(LambdaFrame *) outer = {0};
    for (size_t i = 0; i < C->lambdas.count; ++i)
        for (size_t j = 0; j < chain.count; ++j)
            if (C->lambdas.items[i]->scope == chain.items[j]) {
                md_vec_push(&outer, C->lambdas.items[i]);
                break;
            }
    md_vec_free(&chain);
    if (!outer.count) return;
    if (IS(v->kind, "self"))
        cerr(C, ln, "copy what it needs into a variable first (`rate = self.rate`) and use that", node,
             "a lambda can't use `self`");
    if (IS(v->kind, "error"))
        cerr(C, ln, fmt(C, "copy the message first: `msg = %s.message`", name), node, "a lambda can't use the error `%s`",
             name);
    if (v->mut_param)
        cerr(C, ln, fmt(C, "copy it first: `%s_copy = copy(%s)`", name, name), node,
             "a lambda can't use the Mut parameter `%s`", name);
    VarInfo *seen = md_alloc(C->A, sizeof *seen);   /* the type and kind as they are now */
    *seen = *v;
    for (size_t i = 0; i < outer.count; ++i) md_map_set(&outer.items[i]->captures, name, seen);
    md_vec_free(&outer);
    CaptureCheck cc = {name, v->kind, v->decl, s->in_loop, v->type, ln, node};
    md_vec_push(&C->capture_checks, cc);
}

static IrNode *name_expr(Checker *C, const PyNode *node, Scope *scope, int ln, const IrType *expected) {
    (void)expected;
    const char *id = node->u.Name.id;
    VarInfo *v = scope_lookup(scope, id);
    if (v) {
        if (C->lambdas.count) capture(C, id, v, scope, ln, node);
        IrNode *n = NEW(IR_NAME, ln, v->type);
        n->id = id;
        n->kind = v->kind;
        n->mut_param = v->mut_param;
        n->decl = v->decl;
        n->has_decl = true;
        if (v->type->kind == TY_OPT && set_has(md_vec_last(&C->narrowed), id)) {
            IrNode *u = NEW(IR_UNWRAP, ln, v->type->elem);
            u->operand = n;
            return u;
        }
        if (IS(v->kind, "error")) cerr(C, ln, NULL, node, "use `%s.message` for the error text", id);
        return n;
    }
    const char *access = md_map_get(&C->prog->accessors,id);
    if (access) {
        IrFunc *fn = md_map_get(&C->m->funcs,access);
        if (fn) {
            edge(C,access);
            IrNode *call = NEW(IR_CALL,ln,fn->ret);
            call->func = access;
            return call;
        }
    }
    IrConst *k = md_map_get(&C->m->consts, id);
    if (k) {
        IrNode *n = NEW(IR_NAME, ln, k->type);
        n->id = id;
        n->kind = "const";
        return n;
    }
    /* the reference checks a synthetic ast.Constant, which has no line: line 1 of the block */
    if (IS(id, "True")) return ir_const_bool(C->A, C->first, true);
    if (IS(id, "False")) return ir_const_bool(C->A, C->first, false);
    if (IS(id, "None")) return ir_const_none(C->A, C->first, T_NONE);
    if (md_map_has(&C->m->funcs, id)) return func_ref(C, id, ln, node);
    if (md_is_builtin(id))
        cerr(C, ln, fmt(C, "to pass it as a value, wrap it: `lambda x: %s(x)`", id), node,
             "`%s` is a built-in function; call it", id);
    if (md_map_has(&C->m->classes, id) || md_map_has(&C->m->enums, id)) cerr(C, ln, NULL, node, "`%s` is a type, not a value", id);
    IrStrs known = {0};
    for (Scope *s = scope; s; s = s->parent) md_map_each(&s->vars, e) md_vec_push(&known, e->key);
    md_map_each(&C->m->consts, e) md_vec_push(&known, e->key);
    unknown_name(C, ln, node, id, &known);
}

static IrNode *attribute(Checker *C, const PyNode *node, Scope *scope, int ln) {
    const PyNode *value = node->u.Attribute.value;
    const char *attr = node->u.Attribute.attr;
    if (value->kind == PY_Name && md_map_has(&C->m->enums, value->u.Name.id) && !scope_lookup(scope, value->u.Name.id)) {
        IrEnum *e = md_map_get(&C->m->enums, value->u.Name.id);
        IrStrs members = {0};
        bool found = false;
        for (size_t i = 0; i < e->members.count; ++i) {
            md_vec_push(&members, e->members.items[i].name);
            found = found || IS(e->members.items[i].name, attr);
        }
        if (!found) cerr(C, ln, did_you_mean_strs(C, attr, &members), node, "%s has no member `%s`", e->name, attr);
        IrNode *m = NEW(IR_ENUMMEMBER, ln, ir_named(e->name, NULL, 0));
        m->enum_ = e->name;
        m->member = attr;
        return m;
    }
    if (value->kind == PY_Name) {
        VarInfo *v = scope_lookup(scope, value->u.Name.id);
        if (v && IS(v->kind, "error")) {
            if (!IS(attr, "message")) cerr(C, ln, NULL, node, "errors have one attribute: `message`");
            IrNode *m = NEW(IR_ERRORMESSAGE, ln, T_STR);
            m->var = value->u.Name.id;
            return m;
        }
    }
    IrNode *obj = expr(C, value, scope, NULL);
    if (obj->ty->kind == TY_NAMED && md_map_has(&C->m->enums, obj->ty->name)) {
        if (IS(attr, "name") || IS(attr, "value")) {
            IrNode *b = NEW(IR_BUILTIN, ln, IS(attr, "name") ? T_STR : T_INT);
            b->name = IS(attr, "name") ? "enum_name" : "enum_value";
            md_vec_push(&b->args, obj);
            return b;
        }
        cerr(C, ln, "`.name` is the member's name as text, `.value` its number", node,
             "an enum value has `.name` and `.value`, not `.%s`", attr);
    }
    return field_get(C, obj, attr, ln, node);
}

/* ------------------------------------------------------------------------------------------------ calls */

static IrNode *call_value(Checker *C, IrNode *fv, const PyNode *node, Scope *scope, int ln) {
    const PyNode *f = node->u.Call.func;
    const char *src = unparse(C, f);
    if (fv->ty->kind == TY_OPT && fv->ty->elem->kind == TY_FUNC)
        cerr(C, ln, none_hint(C, f), node, "`%s` may be None", src);
    if (fv->ty->kind != TY_FUNC) cerr(C, ln, NULL, f, "`%s` is %s, not a function", src, fv->ty->text);
    if (node->u.Call.keywords.count)
        cerr(C, ln, fmt(C, "`%s` is %s", src, fv->ty->text), node->u.Call.keywords.items[0]->u.keyword.value,
             "function values take their arguments by position");
    const IrType *t = fv->ty;
    if (node->u.Call.args.count != t->nargs)
        cerr(C, ln, fmt(C, "`%s` is %s", src, t->text), node, "`%s` takes %zu argument(s), got %zu", src, t->nargs,
             node->u.Call.args.count);
    IrNode *out = NEW(IR_CALLVALUE, ln, t->elem);
    out->callee = fv;
    for (size_t i = 0; i < t->nargs; ++i) {
        const PyNode *a = node->u.Call.args.items[i];
        if (a->kind == PY_Name && IS(a->u.Name.id, "self"))
            cerr(C, ln, "pass the values it needs instead", a, "`self` can't be passed to other functions");
        md_vec_push(&out->args, coerce(C, expr(C, a, scope, t->args[i]), t->args[i], ln, a));
    }
    return out;
}

typedef struct {
    const PyNode **slots;
    IrKws kw;
} Bound;

static bool contains_call(const PyNode *n) {
    PyNodeVec all = {0};
    py_walk(n, &all);
    bool found = false;
    for (size_t i = 0; i < all.count && !found; ++i) found = all.items[i]->kind == PY_Call;
    md_vec_free(&all);
    return found;
}

/* Match positional and keyword arguments to parameters: the ast (or NULL) per parameter, and the kw info. */
static Bound bind(Checker *C, const char *what, const IrStrs *names, const bool *has_default, const char *sig,
                  const PyNode *node, int ln) {
    size_t n = names->count;
    const PyList *pos = &node->u.Call.args, *kws = &node->u.Call.keywords;
    if (pos->count > n) cerr(C, ln, sig, node, "%s takes %zu argument(s), got %zu", what, n, pos->count);
    Bound b = {0};
    b.slots = md_alloc(C->A, (n + 1) * sizeof *b.slots);
    memset(b.slots, 0, (n + 1) * sizeof *b.slots);
    const char **how = md_alloc(C->A, (n + 1) * sizeof *how);
    MD_VEC(size_t) order = {0};
    for (size_t i = 0; i < n; ++i) how[i] = i < pos->count ? "pos" : "default";
    for (size_t i = 0; i < pos->count; ++i) {
        b.slots[i] = pos->items[i];
        md_vec_push(&order, i);
    }
    for (size_t k = 0; k < kws->count; ++k) {
        const PyNode *kw = kws->items[k];
        size_t i = n;
        for (size_t j = 0; j < n; ++j)
            if (IS(names->items[j], kw->u.keyword.arg)) {
                i = j;
                break;
            }
        if (i == n) {
            const char *hint = did_you_mean_strs(C, kw->u.keyword.arg, names);
            cerr(C, ln, hint ? hint : sig, kw->u.keyword.value, "%s has no parameter `%s`", what, kw->u.keyword.arg);
        }
        if (b.slots[i]) cerr(C, ln, sig, kw->u.keyword.value, "argument `%s` is given twice", kw->u.keyword.arg);
        b.slots[i] = kw->u.keyword.value;
        how[i] = "kw";
        md_vec_push(&order, i);
    }
    const char *missing = NULL;
    size_t required = 0;
    bool any_default = false;
    for (size_t i = 0; i < n; ++i) {
        if (!has_default[i]) ++required;
        else any_default = true;
        if (!b.slots[i] && !has_default[i] && !missing) missing = names->items[i];
    }
    if (missing) {
        size_t given = pos->count + kws->count;
        cerr(C, ln, sig, node, "%s takes %zu%s argument(s), got %zu%s", what, required,
             any_default ? fmt(C, " to %zu", n) : "", given,
             kws->count ? fmt(C, "; `%s` is missing", missing) : "");
    }
    bool sorted_order = true;
    for (size_t i = 1; i < order.count; ++i) sorted_order = sorted_order && order.items[i - 1] <= order.items[i];
    if (!sorted_order) {
        bool calls = false;
        for (size_t i = 0; i < order.count && !calls; ++i) calls = contains_call(b.slots[order.items[i]]);
        if (calls)
            cerr(C, ln, fmt(C, "languages evaluate arguments in different orders; order them as declared: %s", sig), node,
                 "keyword arguments that call functions must come in parameter order");
    }
    md_vec_free(&order);
    for (size_t i = 0; i < n; ++i) {
        IrKw k = {how[i], names->items[i]};
        md_vec_push(&b.kw, k);
    }
    return b;
}

static bool all_pos(const IrKws *kw) {
    for (size_t i = 0; i < kw->count; ++i)
        if (!IS(kw->items[i].how, "pos")) return false;
    return true;
}

typedef struct {
    IrList vals;
    IrTypes targs;
    IrIndexes mut;
    IrKws kw;
    IrList raw;                 /* the values before they took the parameters' types */
} Args;

static const char *signature(Checker *C, const IrFunc *fd) {
    MdBuf b = {0};
    md_buf_printf(&b, "%s(", fd->name);
    for (size_t i = 0; i < fd->params.count; ++i) {
        IrParam *p = fd->params.items[i];
        md_buf_printf(&b, "%s%s: %s%s", i ? ", " : "", p->name, p->type->text, p->default_ ? " = ..." : "");
    }
    md_buf_put(&b, ")");
    const char *out = md_buf_take(&b, C->A);
    md_buf_free(&b);
    return out;
}

static Args args_of(Checker *C, IrFunc *fd, const PyNode *node, Scope *scope, int ln, const MdMap *env) {
    IrStrs names = {0};
    bool *has_default = md_alloc(C->A, (fd->params.count + 1) * sizeof *has_default);
    for (size_t i = 0; i < fd->params.count; ++i) {
        md_vec_push(&names, fd->params.items[i]->name);
        has_default[i] = fd->params.items[i]->default_ != NULL || fd->params.items[i]->default_src != NULL;
    }
    const char *sig = signature(C, fd);
    Bound b = bind(C, fmt(C, "`%s`", fd->name), &names, has_default, sig, node, ln);
    Args out = {0};
    if (!all_pos(&b.kw)) out.kw = b.kw;
    MdMap u = {0};
    md_map_each(env, e) md_map_set(&u, e->key, e->value);
    MD_VEC(size_t) later = {0};
    for (size_t i = 0; i < fd->params.count; ++i) {
        IrParam *p = fd->params.items[i];
        const PyNode *a = b.slots[i];
        const IrType *pt = ir_substitute(p->type, &u);
        if (a && a->kind == PY_Lambda && fd->tparams.count && free_in(pt, &fd->tparams)) {
            md_vec_push(&out.raw, NULL);
            md_vec_push(&later, i);       /* its parameter types come from the other arguments */
            md_vec_push(&out.vals, NULL);
            continue;
        }
        if (!a) {
            md_vec_push(&out.raw, NULL);
            if (!p->default_)              /* only while constants are checked */
                cerr(C, ln, "pass every argument", node, "`%s` can't leave out `%s` here", fd->name, p->name);
            md_vec_push(&out.vals, ir_clone(C->A, p->default_));
            continue;
        }
        IrNode *v = expr(C, a, scope, !free_in(pt, &fd->tparams) ? pt : NULL);
        if (a->kind == PY_Name && IS(a->u.Name.id, "self"))
            cerr(C, ln, "pass the values it needs instead", a, "`self` can't be passed to other functions");
        if (fd->tparams.count && free_in(p->type, &fd->tparams)) {
            const IrType *seen_as = as_ancestor(C, v->ty, p->type);
            if (seen_as && !ir_teq(seen_as, v->ty)) ir_unify(&u, p->type, seen_as);   /* a Stack[int] passed as Container[T] */
            if (!ir_unify(&u, p->type, v->ty) && !assignable(C, v->ty, ir_substitute(p->type, &u)))
                cerr(C, ln, NULL, a, "argument `%s` of `%s` must be %s, not %s", p->name, fd->name,
                     ir_substitute(p->type, &u)->text, v->ty->text);
        }
        if (p->mut) {
            if (!is_place(v)) cerr(C, ln, NULL, a, "`%s` is Mut[...]: pass a variable or field, not a new value", p->name);
            mutating_use(C, v, a);
            md_vec_push(&out.mut, i);
        }
        md_vec_push(&out.raw, v);
        md_vec_push(&out.vals, ir_is_tensor(pt) ? v : coerce(C, v, ir_substitute(p->type, &u), ln, a));
    }
    for (size_t k = 0; k < later.count; ++k) {
        size_t i = later.items[k];
        IrParam *p = fd->params.items[i];
        IrNode *v = lambda_expr(C, b.slots[i], scope, ln, ir_substitute(p->type, &u), &fd->tparams);
        if (!ir_unify(&u, p->type, v->ty))
            cerr(C, ln, NULL, b.slots[i], "argument `%s` of `%s` must be %s, not %s", p->name, fd->name,
                 ir_substitute(p->type, &u)->text, v->ty->text);
        out.vals.items[i] = v;
    }
    md_vec_free(&later);
    MdBuf missing = {0};
    size_t nmissing = 0;
    for (size_t i = 0; i < fd->tparams.count; ++i) {
        const IrType *t = md_map_get(&u, fd->tparams.items[i]);
        md_vec_push(&out.targs, t);
        if (!t) md_buf_printf(&missing, "%s%s", nmissing++ ? ", " : "", fd->tparams.items[i]);
    }
    if (nmissing) {
        const char *list = md_buf_take(&missing, C->A);
        cerr(C, ln, "pass an argument that mentions it", node, "can't infer %s for `%s`", list, fd->name);
    }
    md_buf_free(&missing);
    for (size_t i = 0; i < fd->tparams.count; ++i)
        if (ir_has_func(out.targs.items[i]))
            cerr(C, ln, "write a version of the function for function values", node,
                 "a function type can't be a type argument (%s = %s in `%s`)", fd->tparams.items[i],
                 out.targs.items[i]->text, fd->name);
    md_map_free(&u);
    return out;
}

static IrNode *new_object(Checker *C, const char *name, const PyNode *node, Scope *scope, int ln,
                          const IrType *expected) {
    IrClass *c = ir_class(C->m, name);
    if (ir_is_interface(c))
        cerr(C, ln, "create a class that implements it", node, "%s is an interface and can't be created", name);
    if (c->abstract) cerr(C, ln, "create one of its subclasses", node, "%s is abstract and can't be created", name);
    IrFields fields = {0};
    ir_all_fields(C->m, name, &fields);
    IrFields order = {0};    /* fields without defaults come first in the constructor */
    for (size_t i = 0; i < fields.count; ++i)
        if (!fields.items[i]->default_ && !fields.items[i]->default_src) md_vec_push(&order, fields.items[i]);
    for (size_t i = 0; i < fields.count; ++i)
        if (fields.items[i]->default_ || fields.items[i]->default_src) md_vec_push(&order, fields.items[i]);
    MdBuf sb = {0};
    md_buf_printf(&sb, "%s(", name);
    IrStrs names = {0};
    bool *has_default = md_alloc(C->A, (order.count + 1) * sizeof *has_default);
    for (size_t i = 0; i < order.count; ++i) {
        IrField *f = order.items[i];
        bool d = f->default_ || f->default_src;
        md_buf_printf(&sb, "%s%s: %s%s", i ? ", " : "", f->name, f->type->text, d ? " = ..." : "");
        md_vec_push(&names, f->name);
        has_default[i] = d;
    }
    md_buf_put(&sb, ")");
    const char *sig = md_buf_take(&sb, C->A);
    md_buf_free(&sb);
    Bound b = bind(C, fmt(C, "`%s(...)`", name), &names, has_default, sig, node, ln);
    size_t nslots = order.count;
    while (nslots && !b.slots[nslots - 1]) --nslots;   /* trailing defaults: the constructor fills them in */
    IrKws kw = {0};
    if (!all_pos(&b.kw))
        for (size_t i = 0; i < nslots; ++i) md_vec_push(&kw, b.kw.items[i]);
    MdMap u = {0};
    if (c->tparams.count && expected && expected->kind == TY_NAMED && IS(expected->name, name))
        tparam_env(&c->tparams, expected->args, expected->nargs, &u);
    IrList args = {0};
    for (size_t i = 0; i < nslots; ++i) {
        const PyNode *a = b.slots[i];
        IrField *f = order.items[i];
        if (!a) {                        /* a default before an argument given by name */
            if (!f->default_)
                cerr(C, ln, "pass every argument", node, "`%s(...)` can't leave out `%s` here", name, f->name);
            md_vec_push(&args, ir_clone(C->A, f->default_));
            continue;
        }
        const IrType *ft = ir_substitute(f->type, &u);
        IrNode *v = value_expr(C, a, scope, free_in(ft, &c->tparams) ? NULL : ft, ln);
        if (c->tparams.count && free_in(f->type, &c->tparams)) {
            if (!ir_unify(&u, f->type, v->ty))
                cerr(C, ln, NULL, a, "`%s` must be %s, not %s", f->name, ir_substitute(f->type, &u)->text, v->ty->text);
        }
        md_vec_push(&args, coerce(C, v, ir_substitute(f->type, &u), ln, a));
    }
    IrNode *out = NEW(IR_NEW, ln, NULL);
    for (size_t i = 0; i < c->tparams.count; ++i) {
        const IrType *t = md_map_get(&u, c->tparams.items[i]);
        if (!t)
            cerr(C, ln, fmt(C, "annotate: `x: %s[...] = %s(...)`", name, name), node,
                 "can't infer the type arguments of %s", name);
        md_vec_push(&out->targs, t);
    }
    edge(C, fmt(C, "%s.__init__", name));
    out->ty = ir_named(name, out->targs.items, out->targs.count);
    out->cls = name;
    out->args = args;
    out->kw = kw;
    md_map_free(&u);
    return out;
}

static IrNode *builtin(Checker *C, const char *name, const PyNode *node, Scope *scope, int ln, const IrType *expected);
static IrNode *keyed(Checker *C, const char *name, const PyNode *node, Scope *scope, int ln, IrNode *obj);
static IrNode *builtin_method(Checker *C, IrNode *obj, const char *name, const PyNode *node, Scope *scope, int ln);

/* `A = E ± T` and `is within` compare two whole numbers as whole numbers: a float can't tell 2^53 from 2^53 + 1. */
static void whole_comparison(Checker *C, const IrFunc *fd, IrNode *c, const IrList *raw) {
    const char *name = md_whole_comparison(fd->name);
    if (!name || !ir_teq(raw->items[0]->ty, T_INT) || !ir_teq(raw->items[1]->ty, T_INT)) return;
    bool library = false;                       /* a document may have an `is_close` of its own */
    for (size_t i = 0; i < C->prog->core.count; ++i) {
        const MdMap *names = &C->prog->core.items[i]->library;
        library = library || (md_map_has(names, name) && md_map_has(names, fd->name));
    }
    if (!library) return;
    c->func = name;
    c->args.items[0] = raw->items[0];
    c->args.items[1] = raw->items[1];
    edge(C, name);
}

static IrNode *call(Checker *C, const PyNode *node, Scope *scope, int ln, const IrType *expected) {
    for (size_t i = 0; i < node->u.Call.keywords.count; ++i)
        if (!node->u.Call.keywords.items[i]->u.keyword.arg)
            cerr(C, ln, "pass each argument by name or position", node, "`**` arguments are not supported");
    const PyNode *f = node->u.Call.func;
    if (f->kind == PY_Name && scope_lookup(scope, f->u.Name.id)) return call_value(C, expr(C, f, scope, NULL), node, scope, ln);
    if (f->kind == PY_Name) {
        const char *id = f->u.Name.id;
        if (md_is_builtin(id) && !scope_lookup(scope, id)) return builtin(C, id, node, scope, ln, expected);
        IrFunc *fd = md_map_get(&C->m->funcs, id);
        if (fd) {
            MdMap env = {0};
            Args a = args_of(C, fd, node, scope, ln, &env);
            MdMap tenv = {0};
            tparam_env(&fd->tparams, a.targs.items, a.targs.count, &tenv);
            edge(C, fd->name);
            const IrType *shape = tensor_result(C, fd, &a.vals, ln, node);
            IrNode *c = NEW(IR_CALL, ln, shape ? shape : ir_substitute(fd->ret, &tenv));
            c->func = fd->name;
            c->args = a.vals;
            whole_comparison(C, fd, c, &a.raw);
            c->targs = a.targs;
            c->mut_args = a.mut;
            c->kw = a.kw;
            return c;
        }
        if (md_map_has(&C->m->classes, id)) return new_object(C, id, node, scope, ln, expected);
        IrNode *tensor = tensor_call(C, id, node, scope, ln);
        if (tensor) return tensor;
        if (IS(id, "Error")) cerr(C, ln, NULL, node, "`Error(...)` is used with `raise`");
        if (IS(id, "super")) cerr(C, ln, NULL, node, "call a base method as `super().method(...)`");
        const char *lib = md_library_where(C->A, id);
        const char *hint;
        if (lib) {
            hint = fmt(C, "`%s` is in the standard library: add `use: %s` to the front matter", id, lib);
        } else {
            IrStrs known = {0};
            md_map_each(&C->m->funcs, e) md_vec_push(&known, e->key);
            static const char *const BUILTIN_LIST[] = {"print", "len", "str", "repr", "int", "float", "abs", "min",
                                                       "max", "sum", "sorted", "copy", "range", "round", "set", "sqrt",
                                                       "exp", "log", "log2", "log10", "sin", "cos", "tan", "asin",
                                                       "acos", "atan", "sinh", "cosh", "tanh", "atan2", "floor", "ceil",
                                                       "read_line", "arguments", "read_text", "write_text",
                                                       "file_exists"};
            for (size_t i = 0; i < sizeof BUILTIN_LIST / sizeof *BUILTIN_LIST; ++i) md_vec_push(&known, BUILTIN_LIST[i]);
            hint = did_you_mean_strs(C, id, &known);
        }
        cerr(C, ln, hint, f, "unknown function `%s`", id);
    }
    if (f->kind == PY_Attribute) {
        const PyNode *fv = f->u.Attribute.value;
        const char *attr = f->u.Attribute.attr;
        /* super().m(...) */
        if (fv->kind == PY_Call && fv->u.Call.func->kind == PY_Name && IS(fv->u.Call.func->u.Name.id, "super")) {
            if (!C->cls || !C->cls->base) cerr(C, ln, NULL, node, "`super()` needs a base class");
            IrClass *owner = NULL;
            IrFunc *md = NULL;
            if (!ir_find_method(C->m, C->cls->base->name, attr, &owner, &md) || md->abstract)
                cerr(C, ln, NULL, node, "the base class has no `%s` to call", attr);
            MdMap selfenv = {0}, env = {0};
            for (size_t i = 0; i < C->cls->tparams.count; ++i)
                md_map_set(&selfenv, C->cls->tparams.items[i], (void *)ir_var_t(C->cls->tparams.items[i]));
            base_env(C, C->cls, owner, &selfenv, &env);
            Args a = args_of(C, md, node, scope, ln, &env);
            edge(C, func_key(C, md));
            if (C->fn && C->fn->owner) C->fn->calls_super = true;
            IrNode *s = NEW(IR_SUPERCALL, ln, ir_substitute(md->ret, &env));
            s->base = owner->name;
            s->method = attr;
            s->args = a.vals;
            s->kw = a.kw;
            return s;
        }
        /* Class.static(...) */
        if (fv->kind == PY_Name && md_map_has(&C->m->classes, fv->u.Name.id) && !scope_lookup(scope, fv->u.Name.id)) {
            IrClass *c = ir_class(C->m, fv->u.Name.id);
            IrFunc *md = ir_method(c, attr);
            if (!md || !md->static_) cerr(C, ln, NULL, node, "%s has no static method `%s`", c->name, attr);
            MdMap env = {0};
            Args a = args_of(C, md, node, scope, ln, &env);
            edge(C, func_key(C, md));
            IrNode *s = NEW(IR_STATICCALL, ln, md->ret);
            s->cls = c->name;
            s->method = attr;
            s->args = a.vals;
            s->kw = a.kw;
            return s;
        }
        IrNode *obj = expr(C, fv, scope, NULL);
        if (obj->ty->kind == TY_OPT) cerr(C, ln, none_hint(C, fv), node, "`%s` may be None", unparse(C, fv));
        if (obj->ty->kind == TY_LIST && IS(attr, "sort") && node->u.Call.keywords.count)
            return keyed(C, "sort", node, scope, ln, obj);
        if (ir_teq(obj->ty, T_STR) || obj->ty->kind == TY_LIST || obj->ty->kind == TY_DICT || obj->ty->kind == TY_SET) {
            no_keywords(C, node, fmt(C, "`.%s()`", attr), ln);
            return builtin_method(C, obj, attr, node, scope, ln);
        }
        IrClass *c = class_of(C, obj->ty);
        if (!c) cerr(C, ln, NULL, node, "%s has no method `%s`", obj->ty->text, attr);
        IrClass *owner = NULL;
        IrFunc *md = NULL;
        bool found = ir_find_method(C->m, c->name, attr, &owner, &md);
        if (!found && !ir_is_interface(c)) {
            IrFields all = {0};
            ir_all_fields(C->m, c->name, &all);
            for (size_t i = 0; i < all.count; ++i)
                if (IS(all.items[i]->name, attr)) return call_value(C, field_get(C, obj, attr, ln, f), node, scope, ln);
        }
        if (!found) {
            IrStrs names = {0};
            if (ir_class(C->m, c->name)) {
                IrStrs chain = {0};
                md_vec_push(&chain, c->name);
                ir_ancestors(C->m, c->name, &chain);
                for (size_t i = 0; i < chain.count; ++i)
                    md_map_each(&ir_class(C->m, chain.items[i])->methods, e) md_vec_push(&names, e->key);
            }
            cerr(C, ln, did_you_mean_strs(C, attr, &names), f, "%s has no method `%s`", c->name, attr);
        }
        if (ir_func_private(md) && !inside(C, owner->name)) cerr(C, ln, NULL, node, "`%s` is private to %s", attr, owner->name);
        if (md->static_) cerr(C, ln, NULL, node, "`%s` is static: call `%s.%s(...)`", attr, c->name, attr);
        MdMap cenv = {0}, env = {0};
        tparam_env(&c->tparams, obj->ty->args, obj->ty->nargs, &cenv);
        base_env(C, c, owner, &cenv, &env);
        Args a = args_of(C, md, node, scope, ln, &env);
        edge(C, func_key(C, md));
        tparam_env(&md->tparams, a.targs.items, a.targs.count, &env);
        IrNode *mc = NEW(IR_METHODCALL, ln, ir_substitute(md->ret, &env));
        mc->obj = obj;
        mc->cls = c->name;
        mc->method = attr;
        mc->args = a.vals;
        mc->decl_owner = owner->name;
        mc->mut_args = a.mut;
        mc->kw = a.kw;
        mc->targs = a.targs;
        if (obj->k == IR_NAME && IS(obj->kind, "self") && C->fn)
            md_map_set(&C->fn->self_calls, fmt(C, "%s.%s", owner->name, attr), (void *)owner->name);
        return mc;
    }
    return call_value(C, expr(C, f, scope, NULL), node, scope, ln);
}

/* ------------------------------------------------------------------------------------------------ lambdas */

IrNode *lambda_expr(Checker *C, const PyNode *node, Scope *scope, int ln, const IrType *expected, const IrStrs *free_) {
    const PyNode *a = node->u.Lambda.args;
    if (a->u.arguments.posonlyargs.count || a->u.arguments.vararg || a->u.arguments.kwonlyargs.count ||
        a->u.arguments.kwarg || a->u.arguments.defaults.count)
        cerr(C, ln, "no defaults, `*args` or keywords", node, "lambda parameters are plain names");
    if (expected && expected->kind == TY_OPT) expected = expected->elem;
    if (!expected || expected->kind != TY_FUNC)
        cerr(C, ln,
             "assign it to a typed variable (`f: Callable[[int], int] = lambda x: x + 1`) or pass it where a function "
             "is expected",
             node, "a lambda needs a known type here");
    const PyList *names = &a->u.arguments.args;
    if (names->count != expected->nargs)
        cerr(C, ln, NULL, node, "this lambda takes %zu parameter(s), but %s takes %zu", names->count, expected->text,
             expected->nargs);
    Scope *inner = scope_new(C, scope, false);
    IrNode *out = NEW(IR_LAMBDA, ln, NULL);
    for (size_t i = 0; i < names->count; ++i) {
        const char *nm = names->items[i]->u.arg.arg;
        const IrType *pt = expected->args[i];
        if (free_ && free_->count && free_in(pt, free_))
            cerr(C, ln, "pass the other arguments first, or store the lambda in a typed variable", node,
                 "can't tell the type of lambda parameter `%s`", nm);
        if (scope_lookup(scope, nm) || md_map_has(&C->m->consts, nm) || md_map_has(&C->m->funcs, nm))
            cerr(C, ln, "give it a name of its own", node, "lambda parameter `%s` hides another name", nm);
        if (!fullmatch_ident(nm, 1)) cerr(C, ln, NULL, node, "parameter names are lowercase: `%s`", nm);
        scope_set(C, inner, nm, pt, "param", NULL, false);
        IrParam *p = md_alloc(C->A, sizeof *p);
        memset(p, 0, sizeof *p);
        p->name = nm;
        p->type = pt;
        p->line = ln;
        md_vec_push(&out->params, p);
    }
    const char *key = fmt(C, "<lambda>%zu", C->lambda_keys.count);
    KeyLine kl = {key, ln};
    md_vec_push(&C->lambda_keys, kl);
    LambdaFrame *frame = md_alloc(C->A, sizeof *frame);
    memset(frame, 0, sizeof *frame);
    frame->scope = inner;
    frame->key = key;
    md_vec_push(&C->lambdas, frame);
    int saved_try = C->try_depth;
    C->try_depth = 0;                  /* the body runs later, outside any `try` here */
    const IrType *const *params = expected->args;
    size_t nparams = expected->nargs;
    const IrType *volatile ret = expected->elem;
    IrNode *volatile body = NULL;
    MdTry fr;
    MD_TRY(C->errors, fr) {
        if (ir_teq(ret, T_NONE)) {
            body = expr(C, node->u.Lambda.body, inner, NULL);
            IrKind k = body->k;
            if (!(k == IR_CALL || k == IR_METHODCALL || k == IR_STATICCALL || k == IR_CALLVALUE || k == IR_BUILTINMETHOD) &&
                !(k == IR_BUILTIN && IS(body->name, "print")))
                cerr(C, ln, "e.g. `lambda x: print(x)`; to return a value, declare the return type", node->u.Lambda.body,
                     "a lambda that returns None must be a call");
        } else if (free_ && free_->count && free_in(ret, free_)) {
            body = value_expr(C, node->u.Lambda.body, inner, NULL, ln);
            ret = body->ty;
            if (ir_teq(ret, T_NONE) || ir_has_unknown(ret))
                cerr(C, ln, NULL, node->u.Lambda.body, "can't tell what this lambda returns");
        } else {
            body = value_expr(C, node->u.Lambda.body, inner, ret, ln);
        }
        md_try_end(C->errors, &fr);
        --C->lambdas.count;
        C->try_depth = saved_try;
    } else {
        --C->lambdas.count;
        C->try_depth = saved_try;
        md_raise(C->errors, fr.error);
    }
    md_map_each(&frame->captures, e) {
        VarInfo *v = e->value;
        IrCapture cap = {e->key, v->type, v->kind};
        md_vec_push(&out->captures, cap);
    }
    out->ty = ir_func_t(params, nparams, ret);
    out->lbody = body;
    return out;
}

/* A top-level function used as a value: `apply(double, 3)`. */
static IrNode *func_ref(Checker *C, const char *name, int ln, const PyNode *node) {
    IrFunc *fd = md_map_get(&C->m->funcs, name);
    if (fd->tparams.count)
        cerr(C, ln, fmt(C, "wrap it in a lambda: `lambda x: %s(x)`", name), node,
             "generic function `%s` can't be used as a value", name);
    for (size_t i = 0; i < fd->params.count; ++i)
        if (fd->params.items[i]->mut) cerr(C, ln, NULL, node, "`%s` has a Mut parameter, so it can't be used as a value", name);
    if (fd->params.count > FUNC_MAX_PARAMS)
        cerr(C, ln, NULL, node, "function values take at most %d parameters", FUNC_MAX_PARAMS);
    const IrType *ps[FUNC_MAX_PARAMS];
    for (size_t i = 0; i < fd->params.count; ++i) ps[i] = fd->params.items[i]->type;
    IrNode *out = NEW(IR_LAMBDA, ln, ir_func_t(ps, fd->params.count, fd->ret));
    IrNode *body = NEW(IR_CALL, ln, fd->ret);
    body->func = name;
    for (size_t i = 0; i < fd->params.count; ++i) {
        IrParam *p = md_alloc(C->A, sizeof *p);
        memset(p, 0, sizeof *p);
        p->name = fd->params.items[i]->name;
        p->type = fd->params.items[i]->type;
        p->line = ln;
        md_vec_push(&out->params, p);
        IrNode *arg = NEW(IR_NAME, ln, p->type);
        arg->id = p->name;
        arg->kind = "param";
        md_vec_push(&body->args, arg);
    }
    KeyLine kl = {name, ln};
    md_vec_push(&C->func_refs, kl);
    out->lbody = body;
    out->ref = name;
    return out;
}

/* ------------------------------------------------------------------------------------------------ builtins */

static IrNode *builtin_node(Checker *C, const IrType *ty, int ln, const char *name) {
    IrNode *b = NEW(IR_BUILTIN, ln, ty);
    b->name = name;
    return b;
}

/* int("...") or float("...") of text that is no number in school mathematics stops at check time
 * (docs/semantics.md, "Numbers from text"); a run-time text gets the same rule from the runtime. */
static void number_literal(Checker *C, const IrNode *v, bool whole, int ln, const PyNode *node) {
    if (v->k != IR_CONST || v->cv != CV_STR) return;
    const char *hint = whole ? "write a whole number with the digits 0-9 and an optional sign, such as 42 or -7"
                             : "write digits with an optional sign, decimal point and exponent, such as 2.5, -7 or 3.5e2";
    if (!md_number_text(v->s, whole)) cerr(C, ln, hint, node, "'%s' is not a %s", v->s, whole ? "whole number" : "number");
    bool range;
    if (whole) {
        errno = 0;
        (void)strtoll(v->s, NULL, 10);
        range = errno == ERANGE;
    } else {
        range = !isfinite(strtod(v->s, NULL));   /* a tiny number rounds toward zero; only too large is an error */
    }
    if (range) cerr(C, ln, NULL, node, "'%s' is outside the range of a %s", v->s, whole ? "whole number (64 bits)" : "number (binary64)");
}

static IrNode *builtin(Checker *C, const char *name, const PyNode *node, Scope *scope, int ln, const IrType *expected) {
    if ((IS(name, "sorted") || IS(name, "min") || IS(name, "max")) && node->u.Call.keywords.count)
        return keyed(C, name, node, scope, ln, NULL);
    no_keywords(C, node, fmt(C, "`%s`", name), ln);
    const PyList *a = &node->u.Call.args;
    if (IS(name, "range")) cerr(C, ln, "use it as `for i in range(n):`", node, "`range(...)` is only for `for` loops");
    if (IS(name, "print")) {
        IrNode *b = builtin_node(C, T_NONE, ln, "print");
        for (size_t i = 0; i < a->count; ++i) {
            IrNode *v = expr(C, a->items[i], scope, NULL);
            if (ir_is_tensor(v->ty)) v = tensor_as_list(C, v, ln);
            md_vec_push(&b->args, v);
        }
        for (size_t i = 0; i < a->count; ++i) printable(C, b->args.items[i]->ty, ln, a->items[i]);
        return b;
    }
    if (IS(name, "set")) return set_call(C, node, scope, ln, expected);
    if (IS(name, "read_line") || IS(name, "arguments")) {
        /* Standard input, a line at a time (None at the end), and the words after the program's name. */
        if (a->count) cerr(C, ln, NULL, node, "`%s()` takes no arguments", name);
        return builtin_node(C, IS(name, "read_line") ? ir_opt_t(T_STR) : ir_list_t(T_STR), ln, name);
    }
    if (IS(name, "read_text") || IS(name, "file_exists") || IS(name, "write_text")) {
        size_t want = IS(name, "write_text") ? 2 : 1;
        if (a->count != want)
            cerr(C, ln, NULL, node, want == 2 ? "`write_text(path, text)` takes 2 arguments" : "`%s(path)` takes 1 argument",
                 name);
        IrNode *b = builtin_node(C, IS(name, "read_text") ? T_STR : IS(name, "file_exists") ? T_BOOL : T_NONE, ln, name);
        for (size_t i = 0; i < a->count; ++i) {
            IrNode *v = expr(C, a->items[i], scope, T_STR);
            if (!ir_teq(v->ty, T_STR))
                cerr(C, ln, NULL, a->items[i], "`%s` needs %s as str, not %s", name, i ? "the text" : "the path",
                     v->ty->text);
            md_vec_push(&b->args, v);
        }
        return b;
    }
    if (IS(name, "parallel_sum")) {
        if (a->count != 2)
            cerr(C, ln, "write parallel sum(*readings*, 4)", node, "parallel_sum() takes a list and a worker count");
        const IrType *numbers = ir_list_t(T_FLOAT);
        IrNode *xs = expr(C, a->items[0], scope, numbers);
        IrNode *workers = expr(C, a->items[1], scope, T_INT);
        if (!ir_teq(xs->ty, numbers))
            cerr(C, ln, "use a list of numbers such as [1.0, 2.0]", a->items[0], "parallel_sum() needs list[float]");
        if (!ir_teq(workers->ty, T_INT) || (workers->k == IR_CONST && workers->i <= 0))
            cerr(C, ln, "use 1 for the serial tree", a->items[1], "parallel_sum() needs a positive whole number of workers");
        IrNode *b = builtin_node(C, T_FLOAT, ln, "parallel_sum");
        md_vec_push(&b->args, xs);
        md_vec_push(&b->args, workers);
        return b;
    }
    static const char *const ONE[] = {"len", "str", "int", "float", "abs", "sum", "sorted", "copy", NULL};
    if (one_of(name, ONE) && a->count != 1) cerr(C, ln, NULL, node, "`%s` takes 1 argument", name);
    if (IS(name, "round") && a->count != 1 && a->count != 2) cerr(C, ln, NULL, node, "`round(x)` or `round(x, digits)`");
    IrList vals = {0};
    for (size_t i = 0; i < a->count; ++i) md_vec_push(&vals, expr(C, a->items[i], scope, NULL));
    IrNode *v = vals.count ? vals.items[0] : NULL;
    if (IS(name, "len")) {
        if (!(ir_teq(v->ty, T_STR) || ir_is_collection(v->ty)))
            cerr(C, ln, NULL, node, "len() needs a str, list or dict, not %s", v->ty->text);
        IrNode *b = builtin_node(C, T_INT, ln, "len");
        b->args = vals;
        return b;
    }
    if (IS(name, "str") || IS(name, "repr")) {
        if (IS(name, "repr") && vals.count != 1) cerr(C, ln, NULL, node, "`repr` takes 1 argument");
        if (ir_is_tensor(v->ty)) vals.items[0] = v = tensor_as_list(C, v, ln);
        printable(C, v->ty, ln, a->items[0]);
        IrNode *b = builtin_node(C, T_STR, ln, name);
        b->args = vals;
        return b;
    }
    if (IS(name, "int")) {
        if (!(ir_teq(v->ty, T_INT) || ir_teq(v->ty, T_FLOAT) || ir_teq(v->ty, T_STR) || ir_teq(v->ty, T_BOOL)))
            cerr(C, ln, NULL, node, "int() needs a number, bool or str, not %s", v->ty->text);
        number_literal(C, v, true, ln, node);
        IrNode *b = builtin_node(C, T_INT, ln, "int");
        b->args = vals;
        return b;
    }
    if (IS(name, "float")) {
        if (!(ir_teq(v->ty, T_INT) || ir_teq(v->ty, T_FLOAT) || ir_teq(v->ty, T_STR)))
            cerr(C, ln, NULL, node, "float() needs a number or str, not %s", v->ty->text);
        number_literal(C, v, false, ln, node);
        IrNode *b = builtin_node(C, T_FLOAT, ln, "float");
        b->args = vals;
        return b;
    }
    if (IS(name, "abs")) {
        if (!ir_is_numeric(v->ty)) cerr(C, ln, NULL, node, "abs() needs a number");
        IrNode *b = builtin_node(C, v->ty, ln, "abs");
        b->args = vals;
        return b;
    }
    bool approx = one_of(name, MATH_APPROX);
    if (approx || IS(name, "sqrt") || IS(name, "floor") || IS(name, "ceil")) {
        size_t want = IS(name, "atan2") ? 2 : 1;
        if (vals.count != want) cerr(C, ln, NULL, node, "%s() takes %zu number%s", name, want, want > 1 ? "s" : "");
        for (size_t i = 0; i < vals.count; ++i)
            if (!ir_is_numeric(vals.items[i]->ty)) cerr(C, ln, NULL, node, "%s() needs a number, not %s", name, vals.items[i]->ty->text);
        for (size_t i = 0; i < vals.count; ++i) vals.items[i] = coerce(C, vals.items[i], T_FLOAT, ln, NULL);
        if (approx) return library_call(C, fmt(C, "math_%s", name), &vals, ln, fmt(C, "%s()", name));
        IrNode *b = builtin_node(C, IS(name, "sqrt") ? T_FLOAT : T_INT, ln, name);
        b->args = vals;
        return b;
    }
    if (IS(name, "round")) {
        if (!ir_is_numeric(v->ty)) cerr(C, ln, NULL, node, "round() needs a number");
        if (vals.count == 2) {
            coerce_int(C, vals.items[1], ln, node);
            IrNode *b = builtin_node(C, T_FLOAT, ln, "round");
            md_vec_push(&b->args, coerce(C, v, T_FLOAT, ln, NULL));
            md_vec_push(&b->args, vals.items[1]);
            return b;
        }
        IrNode *b = builtin_node(C, T_INT, ln, "round");
        md_vec_push(&b->args, coerce(C, v, T_FLOAT, ln, NULL));
        return b;
    }
    if ((IS(name, "min") || IS(name, "max") || IS(name, "sum") || IS(name, "sorted")) && vals.count == 1 &&
        v->ty->kind == TY_SET) {
        IrNode *items = builtin_node(C, ir_list_t(v->ty->elem), ln, "set_items");
        md_vec_push(&items->args, v);
        v = vals.items[0] = items;
        if (IS(name, "sum") && !ir_teq(v->ty->elem, T_INT))
            cerr(C, ln, "float sums depend on the order; sum `sorted(s)`", node, "sum() of a set needs ints");
        if (IS(name, "sum")) {
            /* With checked addition, an intermediate overflow depends on order. */
            v = vals.items[0] = builtin_node(C, items->ty, ln, "sorted");
            md_vec_push(&v->args, items);
        }
    }
    if (IS(name, "min") || IS(name, "max")) {
        if (vals.count == 1) {
            if (!(v->ty->kind == TY_LIST && (ir_is_numeric(v->ty->elem) || ir_teq(v->ty->elem, T_STR))))
                cerr(C, ln, NULL, node, "%s() of one argument needs a list of numbers or str", name);
            IrNode *b = builtin_node(C, v->ty->elem, ln, name);
            b->args = vals;
            return b;
        }
        if (vals.count < 2) cerr(C, ln, NULL, node, "%s() needs a list or two or more values", name);
        const IrType *t = vals.items[0]->ty;
        for (size_t i = 1; i < vals.count; ++i) t = join(C, t, vals.items[i]->ty, ln, node);
        if (!(ir_is_numeric(t) || ir_teq(t, T_STR))) cerr(C, ln, NULL, node, "%s() compares numbers or str", name);
        IrNode *b = builtin_node(C, t, ln, name);
        for (size_t i = 0; i < vals.count; ++i) md_vec_push(&b->args, coerce(C, vals.items[i], t, ln, NULL));
        return b;
    }
    if (IS(name, "sum")) {
        if (!(v->ty->kind == TY_LIST && ir_is_numeric(v->ty->elem))) cerr(C, ln, NULL, node, "sum() needs a list of numbers");
        IrNode *b = builtin_node(C, v->ty->elem, ln, "sum");
        b->args = vals;
        return b;
    }
    if (IS(name, "sorted")) {
        if (!(v->ty->kind == TY_LIST && (ir_is_numeric(v->ty->elem) || ir_teq(v->ty->elem, T_STR))))
            cerr(C, ln, NULL, node, "sorted() sorts lists of numbers or str");
        IrNode *b = builtin_node(C, v->ty, ln, "sorted");
        b->args = vals;
        return b;
    }
    if (IS(name, "copy")) {
        if (!ir_is_collection(v->ty))
            cerr(C, ln, NULL, node, "copy() is for lists and dicts; %s values don't need it", v->ty->text);
        IrNode *c = NEW(IR_COPYOF, ln, v->ty);
        c->operand = v;
        return c;
    }
    cerr(C, ln, NULL, node, "unsupported built-in `%s`", name);
}

/* `sorted(xs, key=f, reverse=True)`, `min(xs, key=f)`, `max(xs, key=f)`, `xs.sort(key=f, reverse=True)`. Every target
 * computes each key once, in list order, then sorts stably (ties keep their order). */
static IrNode *keyed(Checker *C, const char *name, const PyNode *node, Scope *scope, int ln, IrNode *obj) {
    bool with_reverse = IS(name, "sorted") || IS(name, "sort");
    const char *what = IS(name, "sort") ? "`.sort()`" : fmt(C, "`%s`", name);
    const PyNode *key_node = NULL, *rev_node = NULL;
    for (size_t i = 0; i < node->u.Call.keywords.count; ++i) {
        const PyNode *k = node->u.Call.keywords.items[i];
        const char *arg = k->u.keyword.arg;
        if (IS(arg, "key")) key_node = k->u.keyword.value;
        else if (with_reverse && IS(arg, "reverse")) rev_node = k->u.keyword.value;
        else
            cerr(C, ln, NULL, k->u.keyword.value, "%s takes %s, not `%s=`", what,
                 with_reverse ? "`key=` and `reverse=`" : "`key=`", arg);
    }
    IrNode *xs;
    if (!obj) {
        if (node->u.Call.args.count != 1)
            cerr(C, ln, fmt(C, "e.g. `%s(items, key=lambda it: it.price)`", name), node, "`%s(..., key=...)` takes one list",
                 name);
        xs = expr(C, node->u.Call.args.items[0], scope, NULL);
    } else {
        if (node->u.Call.args.count) cerr(C, ln, NULL, node, "`.sort()` takes only `key=` and `reverse=`");
        xs = obj;
    }
    if (xs->ty->kind == TY_SET)
        cerr(C, ln, fmt(C, "sort it first: `%s(sorted(s), key=...)`", name), node,
             "a set has no order for %s to keep among equal keys", what);
    if (xs->ty->kind != TY_LIST) cerr(C, ln, NULL, node, "%s with `key=` needs a list, not %s", what, xs->ty->text);
    const IrType *elem = xs->ty->elem;
    if (ir_is_collection(elem) || ir_has_func(elem))
        cerr(C, ln, "sort a list of records or objects that hold them", node,
             "%s with `key=` sorts lists of numbers, str, enums, records or objects, not of %s", what, elem->text);
    IrNode *key;
    if (key_node) {
        if (key_node->kind == PY_Lambda) {
            IrStrs free_ = {0};
            md_vec_push(&free_, "__key");
            key = lambda_expr(C, key_node, scope, ln, ir_func_t(&elem, 1, ir_var_t("__key")), &free_);
        } else {
            key = expr(C, key_node, scope, NULL);
        }
        if (!(key->ty->kind == TY_FUNC && key->ty->nargs == 1 && ir_teq(key->ty->args[0], elem)))
            cerr(C, ln, NULL, key_node, "`key` must be a function of one %s, not %s", elem->text, key->ty->text);
        if (!(ir_teq(key->ty->elem, T_INT) || ir_teq(key->ty->elem, T_FLOAT) || ir_teq(key->ty->elem, T_STR)))
            cerr(C, ln, "for several keys, sort several times, the least important key first (sorting is stable)", key_node,
                 "a sort key must be an int, float or str, not %s", key->ty->elem->text);
    } else {
        if (!(ir_is_numeric(elem) || ir_teq(elem, T_STR)))
            cerr(C, ln, NULL, node, "%s sorts numbers or str; pass `key=` for %s", what, elem->text);
        key = NEW(IR_LAMBDA, ln, ir_func_t(&elem, 1, elem));
        IrParam *p = md_alloc(C->A, sizeof *p);
        memset(p, 0, sizeof *p);
        p->name = "item_";
        p->type = elem;
        p->line = ln;
        md_vec_push(&key->params, p);
        IrNode *body = NEW(IR_NAME, ln, elem);
        body->id = "item_";
        body->kind = "param";
        key->lbody = body;
    }
    IrNode *rev = ir_const_bool(C->A, ln, false);
    if (rev_node) {
        rev = expr(C, rev_node, scope, T_BOOL);
        if (!ir_teq(rev->ty, T_BOOL)) cerr(C, ln, NULL, rev_node, "`reverse` must be a bool, not %s", rev->ty->text);
    }
    IrKws kw = {0};
    if (key_node) {
        IrKw k = {"kw", "key"};
        md_vec_push(&kw, k);
    }
    if (rev_node) {
        IrKw k = {"kw", "reverse"};
        md_vec_push(&kw, k);
    }
    if (IS(name, "sort")) {
        mutating_use(C, xs, node);
        IrNode *b = builtin_method_node(C, T_NONE, ln, xs, "sort_by", "list");
        md_vec_push(&b->args, key);
        md_vec_push(&b->args, rev);
        b->kw = kw;
        return b;
    }
    IrNode *b = builtin_node(C, IS(name, "sorted") ? xs->ty : elem, ln, fmt(C, "%s_by", name));
    md_vec_push(&b->args, xs);
    md_vec_push(&b->args, key);
    md_vec_push(&b->args, rev);
    b->kw = kw;
    return b;
}

IrNode *store_value(Checker *C, const PyNode *src, IrNode *v, const IrType *t, int ln) {
    if (ir_is_collection(v->ty) && is_place(v)) {
        const char *s = unparse(C, src);
        cerr_code(C, MD_DIAG_SHARING, ln, fmt(C, "write copy(%s)", s), src, "storing `%s` would share it", s);
    }
    return coerce(C, v, t, ln, src);
}

static IrNode *builtin_method(Checker *C, IrNode *obj, const char *name, const PyNode *node, Scope *scope, int ln) {
    const IrType *t = obj->ty;
    const PyList *a = &node->u.Call.args;
    const IrType *want[2] = {NULL, NULL};    /* expected argument types (lambdas need them) */
    if (t->kind == TY_LIST) {
        if (IS(name, "append") || IS(name, "remove") || IS(name, "index") || IS(name, "count")) want[0] = t->elem;
        else if (IS(name, "insert")) want[0] = T_INT, want[1] = t->elem;
        else if (IS(name, "extend")) want[0] = t;
    } else if (t->kind == TY_DICT && (IS(name, "get") || IS(name, "pop") || IS(name, "setdefault"))) {
        want[0] = t->elem;
        want[1] = t->value;
    }
    IrList vals = {0};
    for (size_t i = 0; i < a->count; ++i) md_vec_push(&vals, expr(C, a->items[i], scope, i < 2 ? want[i] : NULL));
    size_t n = vals.count;
#define WANT(k, msg) do { if (n != (k)) cerr(C, ln, NULL, node, "`.%s()` takes %s", name, (msg)); } while (0)
    if (ir_teq(t, T_STR)) {
        static const char *const NONPORTABLE[][2] = {
            {"isdigit", "compare characters instead, e.g. `\"0\" <= c <= \"9\"`"},
            {"isnumeric", "compare characters instead, e.g. `\"0\" <= c <= \"9\"`"},
            {"isalpha", "compare characters instead, e.g. `\"a\" <= c.lower() <= \"z\"`"},
            {"isspace", "compare characters instead, e.g. `c == \" \"`, or use `s.strip() == \"\"`"},
            {"title", "write it out: `s[:1].upper() + s[1:].lower()` for each word of `s.split()`"},
            {"capitalize", "write it out: `s[:1].upper() + s[1:].lower()`"}};
        for (size_t i = 0; i < 6; ++i)
            if (IS(name, NONPORTABLE[i][0]))
                cerr(C, ln, NONPORTABLE[i][1], node, "`str.%s()` is not in the language: its Unicode rules differ between languages",
                     name);
        if (IS(name, "upper") || IS(name, "lower") || IS(name, "strip") || IS(name, "lstrip") || IS(name, "rstrip")) {
            WANT(0, "no arguments");
            IrNode *b = builtin_method_node(C, T_STR, ln, obj, name, "str");
            b->args = vals;
            return b;
        }
        if (IS(name, "startswith") || IS(name, "endswith") || IS(name, "find") || IS(name, "count")) {
            WANT(1, "one str");
            if (!ir_teq(vals.items[0]->ty, T_STR)) cerr(C, ln, NULL, node, "`.%s()` needs a str", name);
            IrNode *b = builtin_method_node(C, md_ends_with(name, "with") ? T_BOOL : T_INT, ln, obj, name, "str");
            b->args = vals;
            return b;
        }
        if (IS(name, "replace")) {
            WANT(2, "two str");
            IrNode *b = builtin_method_node(C, T_STR, ln, obj, name, "str");
            b->args = vals;
            return b;
        }
        if (IS(name, "split")) {
            if (n > 1 || (n == 1 && !ir_teq(vals.items[0]->ty, T_STR))) cerr(C, ln, NULL, node, "`.split()` or `.split(sep)`");
            IrNode *b = builtin_method_node(C, ir_list_t(T_STR), ln, obj, name, "str");
            b->args = vals;
            return b;
        }
        if (IS(name, "join")) {
            WANT(1, "a list[str]");
            if (!ir_teq(vals.items[0]->ty, ir_list_t(T_STR))) cerr(C, ln, NULL, node, "`sep.join(items)` needs a list[str]");
            IrNode *b = builtin_method_node(C, T_STR, ln, obj, name, "str");
            b->args = vals;
            return b;
        }
        cerr(C, ln, did_you_mean(C, name, STR_METHODS, sizeof STR_METHODS / sizeof *STR_METHODS), node,
             "str has no method `%s`", name);
    }
    if (t->kind == TY_LIST) {
        static const char *const MUT[] = {"append", "pop", "insert", "clear", "extend", "reverse", "sort", "remove", NULL};
        if (one_of(name, MUT)) mutating_use(C, obj, node);
        if (IS(name, "append")) {
            WANT(1, "one value");
            IrNode *b = builtin_method_node(C, T_NONE, ln, obj, name, "list");
            md_vec_push(&b->args, store_value(C, a->items[0], vals.items[0], t->elem, ln));
            return b;
        }
        if (IS(name, "extend")) {
            WANT(1, "a list");
            IrNode *b = builtin_method_node(C, T_NONE, ln, obj, name, "list");
            md_vec_push(&b->args, coerce(C, vals.items[0], t, ln, NULL));
            return b;
        }
        if (IS(name, "insert")) {
            WANT(2, "an index and a value");
            coerce_int(C, vals.items[0], ln, node);
            IrNode *b = builtin_method_node(C, T_NONE, ln, obj, name, "list");
            md_vec_push(&b->args, vals.items[0]);
            md_vec_push(&b->args, store_value(C, a->items[1], vals.items[1], t->elem, ln));
            return b;
        }
        if (IS(name, "pop")) {
            if (n > 1) cerr(C, ln, NULL, node, "`.pop()` or `.pop(index)`");
            if (n) coerce_int(C, vals.items[0], ln, node);
            IrNode *b = builtin_method_node(C, t->elem, ln, obj, name, "list");
            b->args = vals;
            return b;
        }
        if (IS(name, "clear") || IS(name, "reverse")) {
            WANT(0, "no arguments");
            IrNode *b = builtin_method_node(C, T_NONE, ln, obj, name, "list");
            b->args = vals;
            return b;
        }
        if (IS(name, "sort")) {
            WANT(0, "no arguments");
            if (!(ir_is_numeric(t->elem) || ir_teq(t->elem, T_STR))) cerr(C, ln, NULL, node, "`.sort()` sorts numbers or str");
            IrNode *b = builtin_method_node(C, T_NONE, ln, obj, name, "list");
            b->args = vals;
            return b;
        }
        if (IS(name, "index") || IS(name, "count") || IS(name, "remove")) {
            WANT(1, "one value");
            IrNode *b = builtin_method_node(C, IS(name, "remove") ? T_NONE : T_INT, ln, obj, name, "list");
            md_vec_push(&b->args, coerce(C, vals.items[0], t->elem, ln, NULL));
            return b;
        }
        static const char *const SORTED_LIST[] = {"append", "clear", "count", "extend", "index", "insert", "pop",
                                                  "remove", "reverse", "sort"};
        cerr(C, ln, did_you_mean(C, name, SORTED_LIST, 10), node, "list has no method `%s`", name);
    }
    if (t->kind == TY_SET) return set_method(C, obj, t, name, &vals, node, ln);
    if (t->kind == TY_DICT) {
        if (IS(name, "pop") || IS(name, "clear") || IS(name, "update") || IS(name, "setdefault")) mutating_use(C, obj, node);
        if (IS(name, "get")) {
            WANT(2, "a key and a default (`d.get(k, default)`)");
            IrNode *b = builtin_method_node(C, t->value, ln, obj, name, "dict");
            md_vec_push(&b->args, coerce(C, vals.items[0], t->elem, ln, NULL));
            md_vec_push(&b->args, coerce(C, vals.items[1], t->value, ln, NULL));
            return b;
        }
        if (IS(name, "keys") || IS(name, "values")) {
            WANT(0, "no arguments");
            return builtin_method_node(C, ir_list_t(IS(name, "keys") ? t->elem : t->value), ln, obj, name, "dict");
        }
        if (IS(name, "pop")) {
            WANT(1, "a key");
            IrNode *b = builtin_method_node(C, t->value, ln, obj, name, "dict");
            md_vec_push(&b->args, coerce(C, vals.items[0], t->elem, ln, NULL));
            return b;
        }
        if (IS(name, "clear")) {
            WANT(0, "no arguments");
            return builtin_method_node(C, T_NONE, ln, obj, name, "dict");
        }
        if (IS(name, "items")) cerr(C, ln, NULL, node, "`.items()` is for `for k, v in d.items():` loops");
        static const char *const DICT_LIST[] = {"get", "keys", "values", "pop", "clear"};
        cerr(C, ln, did_you_mean(C, name, DICT_LIST, 5), node, "dict has no method `%s`", name);
    }
#undef WANT
    cerr(C, ln, NULL, node, "%s has no method `%s`", t->text, name);
}

/* ------------------------------------------------------------------------------------------------ subscripts */

static IrNode *subscript(Checker *C, const PyNode *node, Scope *scope, int ln) {
    IrNode *obj = expr(C, node->u.Subscript.value, scope, NULL);
    const PyNode *sl = node->u.Subscript.slice;
    if (sl->kind == PY_Slice) {
        if (sl->u.Slice.step) cerr(C, ln, NULL, node, "slices with a step are not supported");
        if (!(obj->ty->kind == TY_LIST || ir_teq(obj->ty, T_STR))) cerr(C, ln, NULL, node, "can't slice %s", obj->ty->text);
        IrNode *s = NEW(IR_SLICE, ln, obj->ty);
        s->obj = obj;
        s->lo = sl->u.Slice.lower ? coerce_int(C, expr(C, sl->u.Slice.lower, scope, NULL), ln, sl->u.Slice.lower) : NULL;
        s->hi = sl->u.Slice.upper ? coerce_int(C, expr(C, sl->u.Slice.upper, scope, NULL), ln, sl->u.Slice.upper) : NULL;
        s->recv = ir_teq(obj->ty, T_STR) ? "str" : "list";
        return s;
    }
    if (ir_is_tuple(obj->ty)) return tuple_item(C, obj, node, ln);
    IrNode *idx = expr(C, sl, scope, NULL);
    IrNode *x = NEW(IR_INDEX, ln, NULL);
    x->obj = obj;
    if (obj->ty->kind == TY_LIST) {
        coerce_int(C, idx, ln, sl);
        x->ty = obj->ty->elem;
        x->index = idx;
        x->recv = "list";
        return x;
    }
    if (ir_teq(obj->ty, T_STR)) {
        coerce_int(C, idx, ln, sl);
        x->ty = T_STR;
        x->index = idx;
        x->recv = "str";
        return x;
    }
    if (obj->ty->kind == TY_DICT) {
        x->ty = obj->ty->value;
        x->index = coerce(C, idx, obj->ty->elem, ln, sl);
        x->recv = "dict";
        return x;
    }
    cerr(C, ln, NULL, node, "can't index %s", obj->ty->text);
}

/* ------------------------------------------------------------------------------------------------ comparisons */

static const char *const DUNDER[][2] = {{"+", "__add__"}, {"-", "__sub__"}, {"*", "__mul__"}, {"/", "__truediv__"},
                                        {"<", "__lt__"}, {"<=", "__le__"}, {">", "__gt__"}, {">=", "__ge__"},
                                        {"==", "__eq__"}};

static const char *dunder(const char *op) {
    for (size_t i = 0; i < sizeof DUNDER / sizeof *DUNDER; ++i)
        if (IS(op, DUNDER[i][0])) return DUNDER[i][1];
    return NULL;
}

/* `a + b` on objects calls `a.__add__(b)`; `a == b` calls `__eq__` if the class defines it. */
static IrNode *operator_method(Checker *C, const char *op, IrNode *left, IrNode *right, int ln, const PyNode *node) {
    IrClass *c = class_of(C, left->ty);
    const char *method = dunder(op);
    if (!c || !method) return NULL;
    IrClass *owner = NULL;
    IrFunc *md = NULL;
    if (!ir_find_method(C->m, c->name, method, &owner, &md)) {
        if (IS(op, "==")) return NULL;        /* records: structural; classes: identity */
        if (c->is_tuple)
            cerr(C, ln,
                 "compare items: `a[0] < b[0] or (a[0] == b[0] and a[1] < b[1])`, or use a record with `__lt__`", node,
                 "tuples only support `==` and `!=`, not `%s`", op);
        cerr(C, ln, fmt(C, "define `%s` in %s", method, c->name), node, "%s doesn't support `%s`", c->name, op);
    }
    MdMap cenv = {0}, env = {0};
    tparam_env(&c->tparams, left->ty->args, left->ty->nargs, &cenv);
    base_env(C, c, owner, &cenv, &env);
    const IrType *pt = ir_substitute(md->params.items[0]->type, &env);
    if (!assignable(C, right->ty, pt)) cerr(C, ln, NULL, node, "`%s` of %s takes %s, not %s", method, c->name, pt->text, right->ty->text);
    edge(C, func_key(C, md));
    IrNode *mc = NEW(IR_METHODCALL, ln, ir_substitute(md->ret, &env));
    mc->obj = left;
    mc->cls = c->name;
    mc->method = md->name;
    md_vec_push(&mc->args, coerce(C, right, pt, ln, NULL));
    mc->decl_owner = owner->name;
    return mc;
}

static IrNode *strip_unwrap(IrNode *e) { return e->k == IR_UNWRAP ? e->operand : e; }

/* ------------------------------------------------------------------------------------------------ chains
 *
 * `a < f() <= b` evaluates f() once, as Python does. A chain's middle operands are both sides of a comparison;
 * the IR shares them between the two Compare nodes, so a backend writes them twice. A middle operand that calls
 * something is bound once instead, in a one-item comprehension:
 *
 *     a < f() <= b    ->    [a < chain_value and chain_value <= b for chain_value in [f()]][0]
 *
 * The binding sits on the right of the `and` before it, so it is only evaluated when the comparisons before it
 * hold, and the first operand is bound first when it isn't a plain name or constant, so the operands still run
 * left to right. */

/* Whether evaluating the expression can do something: it calls a function or builds a function. */
static bool acts(const PyNode *e) {
    PyNodeVec all = {0};
    py_walk(e, &all);
    bool found = false;
    for (size_t i = 0; i < all.count && !found; ++i) {
        PyKind k = all.items[i]->kind;
        found = k == PY_Call || k == PY_Lambda || k == PY_ListComp || k == PY_SetComp || k == PY_DictComp ||
                k == PY_GeneratorExp;
    }
    md_vec_free(&all);
    return found;
}

static PyNode *chain_node(Checker *C, PyKind kind, const PyNode *at) {
    PyNode *n = md_alloc(C->A, sizeof *n);
    memset(n, 0, sizeof *n);
    n->kind = kind;
    n->lineno = at->lineno;
    n->col_offset = at->col_offset;
    n->end_lineno = at->end_lineno;
    n->end_col_offset = at->end_col_offset;
    return n;
}

static PyList chain_list(Checker *C, PyNode *const *items, size_t count) {
    PyList out = {md_alloc(C->A, (count ? count : 1) * sizeof(PyNode *)), count};
    if (count) memcpy(out.items, items, count * sizeof(PyNode *));
    return out;
}

/* A name for the bound value that no variable in scope and no earlier binding of this chain uses. */
static const char *chain_name(Checker *C, Scope *scope, unsigned *taken) {
    for (;;) {
        ++*taken;
        const char *name = *taken == 1 ? "chain_value" : fmt(C, "chain_value_%u", *taken);
        if (!scope_lookup(scope, name)) return name;
    }
}

/* [body for name in [value]][0] */
static PyNode *chain_bind(Checker *C, const PyNode *at, const char *name, PyNode *value, PyNode *body) {
    PyNode *target = chain_node(C, PY_Name, at);
    target->u.Name.id = name;
    target->u.Name.ctx = PY_Store;
    PyNode *one = chain_node(C, PY_List, at);
    one->u.List.elts = chain_list(C, &value, 1);
    one->u.List.ctx = PY_Load;
    PyNode *gen = chain_node(C, PY_comprehension, at);
    gen->u.comprehension.target = target;
    gen->u.comprehension.iter = one;
    PyNode *comp = chain_node(C, PY_ListComp, at);
    comp->u.ListComp.elt = body;
    comp->u.ListComp.generators = chain_list(C, &gen, 1);
    PyNode *zero = chain_node(C, PY_Constant, at);
    zero->u.Constant.kind = PY_C_INT;
    zero->u.Constant.digits = "0";
    PyNode *item = chain_node(C, PY_Subscript, at);
    item->u.Subscript.value = comp;
    item->u.Subscript.slice = zero;
    item->u.Subscript.ctx = PY_Load;
    return item;
}

static PyNode *chain_load(Checker *C, const PyNode *at, const char *name) {
    PyNode *n = chain_node(C, PY_Name, at);
    n->u.Name.id = name;
    n->u.Name.ctx = PY_Load;
    return n;
}

static bool plain_operand(const PyNode *node) {
    return node->kind == PY_Name || node->kind == PY_Constant;
}

/* Membership often emits the container as a method receiver. Bind a computed needle before
 * a computed container when either can call code, so receiver-first targets preserve the order. */
static bool order_membership(PyOp op, const PyNode *needle, const PyNode *container) {
    return (op == PY_In || op == PY_NotIn) && !plain_operand(needle) && !plain_operand(container) &&
           (acts(needle) || acts(container));
}

/* The comparisons from operand k on, with `left` as operand k's value. */
static PyNode *chain_from(Checker *C, const PyNode *node, Scope *scope, unsigned *taken, PyNode *left, size_t k) {
    const PyList *comps = &node->u.Compare.comparators;
    PyNode *right = comps->items[k];
    bool last = k + 1 == comps->count;
    const char *name = !last && acts(right) ? chain_name(C, scope, taken) : NULL;
    PyNode *first = chain_node(C, PY_Compare, node);
    PyNode *operand = name ? chain_load(C, node, name) : right;
    first->u.Compare.left = left;
    first->u.Compare.ops = md_alloc(C->A, sizeof(PyOp));
    first->u.Compare.ops[0] = node->u.Compare.ops[k];
    first->u.Compare.comparators = chain_list(C, &operand, 1);
    if (last) return first;
    PyNode *rest = chain_from(C, node, scope, taken, name ? chain_load(C, node, name) : right, k + 1);
    PyNode *both = chain_node(C, PY_BoolOp, node);
    both->u.BoolOp.op = PY_And;
    if (rest->kind == PY_BoolOp && rest->u.BoolOp.op == PY_And) {
        PyNode **items = md_alloc(C->A, (rest->u.BoolOp.values.count + 1) * sizeof *items);
        items[0] = first;
        memcpy(items + 1, rest->u.BoolOp.values.items, rest->u.BoolOp.values.count * sizeof *items);
        both->u.BoolOp.values = chain_list(C, items, rest->u.BoolOp.values.count + 1);
    } else {
        PyNode *pair[2] = {first, rest};
        both->u.BoolOp.values = chain_list(C, pair, 2);
    }
    return name ? chain_bind(C, node, name, right, both) : both;
}

/* A comparison with temporary bindings, or NULL when its operands can be emitted directly. */
static PyNode *chain_once(Checker *C, const PyNode *node, Scope *scope) {
    const PyList *comps = &node->u.Compare.comparators;
    PyNode *left = node->u.Compare.left;
    bool needed = comps->count && order_membership(node->u.Compare.ops[0], left, comps->items[0]);
    for (size_t k = 0; k + 1 < comps->count && !needed; ++k) needed = acts(comps->items[k]);
    if (!needed) return NULL;
    unsigned taken = 0;
    const char *first = plain_operand(left) ? NULL : chain_name(C, scope, &taken);
    PyNode *out = chain_from(C, node, scope, &taken, first ? chain_load(C, node, first) : left, 0);
    return first ? chain_bind(C, node, first, left, out) : out;
}

static IrNode *compare(Checker *C, const PyNode *node, Scope *scope, int ln) {
    PyNode *once = chain_once(C, node, scope);
    if (once) return expr(C, once, scope, NULL);
    IrList parts = {0};
    const PyNode *left_node = node->u.Compare.left;
    IrNode *left = expr(C, left_node, scope, NULL);
    for (size_t k = 0; k < node->u.Compare.comparators.count; ++k) {
        PyOp opn = node->u.Compare.ops[k];
        const PyNode *right_node = node->u.Compare.comparators.items[k];
        if (opn == PY_Is || opn == PY_IsNot) {
            if (!(right_node->kind == PY_Constant && right_node->u.Constant.kind == PY_C_NONE))
                cerr(C, ln, "use == to compare", node, "`is` is only for `x is None` / `x is not None`");
            if (left->ty->kind != TY_OPT)
                cerr(C, ln, NULL, left_node, "`%s` can't be None (it is %s)", unparse(C, left_node), left->ty->text);
            IrNode *is = NEW(IR_ISNONE, ln, T_BOOL);
            is->operand = strip_unwrap(left);
            is->negate = opn == PY_IsNot;
            md_vec_push(&parts, is);
            left = ir_const_none(C->A, ln, T_NONE);
            left_node = right_node;
            continue;
        }
        IrNode *right = expr(C, right_node, scope, !ir_teq(left->ty, T_NONE) ? left->ty : NULL);
        const char *op;
        switch (opn) {
        case PY_Eq: op = "=="; break;
        case PY_NotEq: op = "!="; break;
        case PY_Lt: op = "<"; break;
        case PY_LtE: op = "<="; break;
        case PY_Gt: op = ">"; break;
        case PY_GtE: op = ">="; break;
        case PY_In: op = "in"; break;
        default: op = "not in"; break;
        }
        if (ir_is_tensor(left->ty) || ir_is_tensor(right->ty))
            cerr(C, ln, "compare tensor_rows or tensor_values instead", node, "direct tensor comparison is unsupported");
        if (ir_has_func(left->ty) || ir_has_func(right->ty))
            cerr(C, ln, "compare the values they return", node, "functions can't be compared");
        if (IS(op, "in") || IS(op, "not in")) {
            if (right->ty->kind == TY_LIST) coerce(C, left, right->ty->elem, ln, left_node);
            else if (right->ty->kind == TY_DICT) coerce(C, left, right->ty->elem, ln, left_node);
            else if (right->ty->kind == TY_SET) left = coerce(C, left, right->ty->elem, ln, left_node);
            else if (ir_teq(right->ty, T_STR)) {
                if (!ir_teq(left->ty, T_STR)) cerr(C, ln, NULL, node, "`in` on a str looks for a substring");
            } else
                cerr(C, ln, NULL, node, "`in` needs a list, dict, set or str, not %s", right->ty->text);
            IrNode *cmp = NEW(IR_COMPARE, ln, T_BOOL);
            cmp->op = op;
            cmp->left = left;
            cmp->right = right;
            md_vec_push(&parts, cmp);
        } else {
            if (ir_teq(left->ty, T_NONE) || ir_teq(right->ty, T_NONE))
                cerr(C, ln, NULL, node, "compare with None using `is None` / `is not None`");
            IrNode *over = operator_method(C, IS(op, "!=") ? "==" : op, left, right, ln, node);
            if (over) {
                if (IS(op, "!=")) {
                    IrNode *no = NEW(IR_NOT, ln, T_BOOL);
                    no->operand = over;
                    over = no;
                }
                md_vec_push(&parts, over);
            } else {
                bool ordering = IS(op, "<") || IS(op, "<=") || IS(op, ">") || IS(op, ">=");
                if (ordering && !((ir_is_numeric(left->ty) && ir_is_numeric(right->ty)) ||
                                  (ir_teq(left->ty, T_STR) && ir_teq(right->ty, T_STR))))
                    cerr(C, ln, left->ty->kind == TY_NAMED ? "define `__lt__` on the class" : NULL, node,
                         "can't order %s and %s with `%s`", left->ty->text, right->ty->text, op);
                if ((IS(op, "==") || IS(op, "!=")) && !(assignable(C, left->ty, right->ty) || assignable(C, right->ty, left->ty)))
                    cerr(C, ln, NULL, node, "can't compare %s with %s", left->ty->text, right->ty->text);
                if (ir_is_numeric(left->ty) && ir_is_numeric(right->ty) && !ir_teq(left->ty, right->ty)) {
                    left = coerce(C, left, T_FLOAT, ln, NULL);
                    right = coerce(C, right, T_FLOAT, ln, NULL);
                }
                IrNode *cmp = NEW(IR_COMPARE, ln, T_BOOL);
                cmp->op = op;
                cmp->left = left;
                cmp->right = right;
                md_vec_push(&parts, cmp);
            }
        }
        left = right;
        left_node = right_node;
    }
    if (parts.count == 1) return parts.items[0];
    IrNode *b = NEW(IR_BOOLOP, ln, T_BOOL);
    b->op = "and";
    b->values = parts;
    return b;
}

/* ------------------------------------------------------------------------------------------------ expressions */

IrNode *expr_at(Checker *C, const PyNode *node, Scope *scope, const IrType *expected, int ln_base) {
    C->first = ln_base + 1;
    return expr(C, node, scope, expected);
}

static const char *binop_name(PyOp op) {
    switch (op) {
    case PY_Add: return "+";
    case PY_Sub: return "-";
    case PY_Mult: return "*";
    case PY_Div: return "/";
    case PY_FloorDiv: return "//";
    case PY_Mod: return "%";
    case PY_Pow: return "**";
    default: return NULL;
    }
}

static IrNode *range_list(Checker *C, const PyNode *it, Scope *scope, int ln) {
    IrList args = {0};
    for (size_t i = 0; i < it->u.Call.args.count; ++i)
        md_vec_push(&args, coerce_int(C, expr(C, it->u.Call.args.items[i], scope, NULL), ln, it->u.Call.args.items[i]));
    if (args.count < 1 || args.count > 3) cerr(C, ln, NULL, it, "range takes 1 to 3 arguments");
    if (args.count == 1) {
        IrNode *stop = args.items[0];
        args.count = 0;
        md_vec_push(&args, ir_const_int(C->A, ln, 0));
        md_vec_push(&args, stop);
    }
    if (args.count == 2) md_vec_push(&args, ir_const_int(C->A, ln, 1));
    if (args.items[2]->k == IR_CONST && args.items[2]->cv == CV_INT && args.items[2]->i == 0)
        cerr(C, ln, NULL, it, "range step can't be 0");
    IrNode *b = NEW(IR_BUILTIN, ln, ir_list_t(T_INT));
    b->name = "range";
    b->args = args;
    return b;
}

IrNode *expr(Checker *C, const PyNode *node, Scope *scope, const IrType *expected) {
    int ln = line_of(C, node);
    switch (node->kind) {
    case PY_Constant: {
        const PyConst *v = &node->u.Constant;
        switch (v->kind) {
        case PY_C_TRUE: return ir_const_bool(C->A, ln, true);
        case PY_C_FALSE: return ir_const_bool(C->A, ln, false);
        case PY_C_INT:
            if (v->big) cerr_code(C, MD_DIAG_INTEGER, ln, NULL, node, "%s doesn't fit in a 64-bit int", v->digits);
            return ir_const_int(C->A, ln, v->integer);
        case PY_C_FLOAT: return ir_const_float(C->A, ln, v->floating);
        case PY_C_STR: return ir_const_str(C->A, ln, v->text);
        case PY_C_NONE:
            return ir_const_none(C->A, ln, expected && expected->kind == TY_OPT ? expected : T_NONE);
        default: cerr(C, ln, NULL, node, "unsupported literal %s", unparse(C, node));
        }
    }
    case PY_Name:
        if (IS(node->u.Name.id, "_"))
            cerr(C, ln, "give the variable a name (`for i in ...`)", node,
                 "`_` stands for a value the code doesn't use, so it can't be read");
        return name_expr(C, node, scope, ln, expected);
    case PY_Attribute: return attribute(C, node, scope, ln);
    case PY_Call: return call(C, node, scope, ln, expected);
    case PY_BinOp: {
        PyOp pop = node->u.BinOp.op;
        if (pop == PY_BitOr || pop == PY_BitAnd || pop == PY_Sub) {
            IrNode *left = expr(C, node->u.BinOp.left, scope, NULL);
            if (left->ty->kind == TY_SET) {
                const char *sym = pop == PY_BitOr ? "|" : pop == PY_BitAnd ? "&" : "-";
                const char *meth = pop == PY_BitOr ? "union" : pop == PY_BitAnd ? "intersection" : "difference";
                IrNode *right = expr(C, node->u.BinOp.right, scope, NULL);
                if (!ir_teq(right->ty, left->ty) && !(right->ty->kind == TY_SET && ir_teq(right->ty->elem, T_UNKNOWN)))
                    cerr(C, ln, NULL, node, "`%s` needs two %s, got %s", sym, left->ty->text, right->ty->text);
                IrNode *b = builtin_method_node(C, left->ty, ln, left, meth, "set");
                md_vec_push(&b->args, coerce(C, right, left->ty, ln, NULL));
                b->op = sym;
                return b;
            }
        }
        const char *op = binop_name(pop);
        if (!op)
            cerr(C, ln, "bitwise operators are not in the language yet", node, "operator `%s` is not supported",
                 unparse(C, node));
        IrNode *left = expr(C, node->u.BinOp.left, scope, NULL);
        IrNode *right = expr(C, node->u.BinOp.right, scope, NULL);
        IrNode *over = operator_method(C, op, left, right, ln, node);
        if (over) return over;
        const IrType *t = binop_type(C, op, left->ty, right->ty, ln, node);
        if (ir_teq(t, T_FLOAT)) {
            left = coerce(C, left, T_FLOAT, ln, NULL);
            right = coerce(C, right, T_FLOAT, ln, NULL);
        }
        if (IS(op, "**") && ir_teq(t, T_FLOAT)) {
            bool two = right->k == IR_CONST && ((right->cv == CV_INT && right->i == 2) ||
                                                (right->cv == CV_FLOAT && right->f == 2.0));
            if (two && (left->k == IR_NAME || left->k == IR_CONST)) {
                IrNode *b = NEW(IR_BINOP, ln, t);   /* a correctly rounded square is exactly x * x */
                b->op = "*";
                b->left = left;
                b->right = left;
                return b;
            }
            IrList args = {0};
            md_vec_push(&args, left);
            md_vec_push(&args, right);
            return library_call(C, "math_pow", &args, ln, "`**` with a float");
        }
        IrNode *b = NEW(IR_BINOP, ln, t);
        b->op = op;
        b->left = left;
        b->right = right;
        return b;
    }
    case PY_UnaryOp: {
        const PyNode *least = node->u.UnaryOp.operand;
        if (node->u.UnaryOp.op == PY_USub && least->kind == PY_Constant && least->u.Constant.kind == PY_C_INT &&
            least->u.Constant.big && strcmp(least->u.Constant.digits, "9223372036854775808") == 0)
            return ir_const_int(C->A, ln, INT64_MIN);     /* the smallest int: 2^63 fits only when negated */
        IrNode *v = expr(C, node->u.UnaryOp.operand, scope, NULL);
        switch (node->u.UnaryOp.op) {
        case PY_Not: {
            if (!ir_teq(v->ty, T_BOOL)) cerr(C, ln, NULL, node, "`not` needs a bool, not %s", v->ty->text);
            IrNode *n = NEW(IR_NOT, ln, T_BOOL);
            n->operand = v;
            return n;
        }
        case PY_USub: {
            if (!ir_is_numeric(v->ty)) cerr(C, ln, NULL, node, "`-` needs a number, not %s", v->ty->text);
            if (v->k == IR_CONST) {
                IrNode *c = ir_node(C->A, IR_CONST, ln, v->ty);
                c->cv = v->cv;
                if (v->cv == CV_INT) c->i = (int64_t)(0 - (uint64_t)v->i);
                else if (v->cv == CV_FLOAT) c->f = -v->f;
                else if (v->cv == CV_BOOL) {     /* -True is -1 (an int in Python) */
                    c->cv = CV_INT;
                    c->i = v->b ? -1 : 0;
                }
                return c;
            }
            IrNode *n = NEW(IR_NEG, ln, v->ty);
            n->operand = v;
            return n;
        }
        case PY_UAdd: return v;
        default: cerr(C, ln, NULL, node, "`~` is not supported");
        }
    }
    case PY_BoolOp: {
        const char *op = node->u.BoolOp.op == PY_And ? "and" : "or";
        IrNode *b = NEW(IR_BOOLOP, ln, T_BOOL);
        b->op = op;
        for (size_t i = 0; i < node->u.BoolOp.values.count; ++i)
            md_vec_push(&b->values, expr(C, node->u.BoolOp.values.items[i], scope, NULL));
        for (size_t i = 0; i < b->values.count; ++i)
            if (!ir_teq(b->values.items[i]->ty, T_BOOL))
                cerr(C, ln, NULL, node->u.BoolOp.values.items[i], "`%s` needs bools; `%s` is %s", op,
                     unparse(C, node->u.BoolOp.values.items[i]), b->values.items[i]->ty->text);
        return b;
    }
    case PY_Compare: return compare(C, node, scope, ln);
    case PY_IfExp: {
        IrNode *c = cond_expr(C, node->u.IfExp.test, scope, ln);
        IrNode *a = expr(C, node->u.IfExp.body, scope, expected);
        IrNode *b = expr(C, node->u.IfExp.orelse, scope, expected);
        const IrType *t = join(C, a->ty, b->ty, ln, node);
        IrNode *out = NEW(IR_IFEXP, ln, t);
        out->cond = c;
        out->then_x = coerce(C, a, t, ln, NULL);
        out->else_x = coerce(C, b, t, ln, NULL);
        return out;
    }
    case PY_Subscript: return subscript(C, node, scope, ln);
    case PY_List: {
        const PyList *elts = &node->u.List.elts;
        const IrType *et = expected && expected->kind == TY_LIST ? expected->elem : NULL;
        bool lambdas = false;
        for (size_t i = 0; i < elts->count; ++i) lambdas = lambdas || elts->items[i]->kind == PY_Lambda;
        if (!et && lambdas) {
            /* lambdas take their type from the other items: [half, lambda x: x - 1] */
            for (size_t i = 0; i < elts->count; ++i)
                if (elts->items[i]->kind != PY_Lambda) {
                    IrNode *typed = value_expr(C, elts->items[i], scope, NULL, ln);
                    if (!et) et = typed->ty;
                }
        }
        IrList elems = {0};
        for (size_t i = 0; i < elts->count; ++i) md_vec_push(&elems, value_expr(C, elts->items[i], scope, et, ln));
        if (!et) {
            if (!elems.count) return NEW(IR_LISTLIT, ln, ir_list_t(T_UNKNOWN));
            et = elems.items[0]->ty;
            for (size_t i = 1; i < elems.count; ++i) et = join(C, et, elems.items[i]->ty, ln, node);
        }
        IrNode *out = NEW(IR_LISTLIT, ln, ir_list_t(et));
        for (size_t i = 0; i < elems.count; ++i) md_vec_push(&out->elems, coerce(C, elems.items[i], et, ln, NULL));
        md_vec_free(&elems);
        return out;
    }
    case PY_Dict: {
        const PyList *ks = &node->u.Dict.keys, *vs = &node->u.Dict.values;
        const IrType *kt = expected && expected->kind == TY_DICT ? expected->elem : NULL;
        const IrType *vt = expected && expected->kind == TY_DICT ? expected->value : NULL;
        for (size_t i = 0; i < ks->count; ++i)
            if (!ks->items[i]) cerr(C, ln, NULL, node, "`**` in dict literals is not supported");
        IrList keys = {0}, vals = {0};
        for (size_t i = 0; i < ks->count; ++i) md_vec_push(&keys, expr(C, ks->items[i], scope, kt));
        bool lambdas = false;
        for (size_t i = 0; i < vs->count; ++i) lambdas = lambdas || vs->items[i]->kind == PY_Lambda;
        if (!vt && lambdas)
            for (size_t i = 0; i < vs->count; ++i)
                if (vs->items[i]->kind != PY_Lambda) {
                    IrNode *typed = value_expr(C, vs->items[i], scope, NULL, ln);
                    if (!vt) vt = typed->ty;
                }
        for (size_t i = 0; i < vs->count; ++i) md_vec_push(&vals, value_expr(C, vs->items[i], scope, vt, ln));
        if (!kt) {
            if (!keys.count) return NEW(IR_DICTLIT, ln, ir_dict_t(T_UNKNOWN, T_UNKNOWN));
            kt = keys.items[0]->ty;
            vt = vals.items[0]->ty;
            for (size_t i = 1; i < vals.count; ++i) vt = join(C, vt, vals.items[i]->ty, ln, node);
        }
        IrNode *out = NEW(IR_DICTLIT, ln, ir_dict_t(kt, vt));
        for (size_t i = 0; i < keys.count; ++i) md_vec_push(&out->keys, coerce(C, keys.items[i], kt, ln, NULL));
        for (size_t i = 0; i < vals.count; ++i) md_vec_push(&out->values, coerce(C, vals.items[i], vt, ln, NULL));
        return out;
    }
    case PY_JoinedStr: {
        IrNode *out = NEW(IR_FSTRING, ln, T_STR);
        for (size_t i = 0; i < node->u.JoinedStr.values.count; ++i) {
            const PyNode *v = node->u.JoinedStr.values.items[i];
            if (v->kind == PY_Constant) {
                IrPart p = {v->u.Constant.text, NULL, NULL};
                md_vec_push(&out->parts, p);
            } else if (v->kind == PY_FormattedValue) {
                IrNode *e = expr(C, v->u.FormattedValue.value, scope, NULL);
                if (ir_is_tensor(e->ty)) e = tensor_as_list(C, e, ln);
                printable(C, e->ty, ln, v->u.FormattedValue.value);
                const char *spec = "";
                if (v->u.FormattedValue.format_spec) {
                    MdBuf b = {0};
                    const PyList *fs = &v->u.FormattedValue.format_spec->u.JoinedStr.values;
                    for (size_t j = 0; j < fs->count; ++j)
                        if (fs->items[j]->kind == PY_Constant) md_buf_put(&b, fs->items[j]->u.Constant.text);
                    spec = md_buf_take(&b, C->A);
                    md_buf_free(&b);
                    /* \.\d+f */
                    size_t len = strlen(spec);
                    bool ok = len >= 3 && spec[0] == '.' && spec[len - 1] == 'f';
                    for (size_t j = 1; ok && j + 1 < len; ++j) ok = md_digit(spec[j]);
                    if (!ok) cerr(C, ln, "use `.2f` style", v, "format `%s` is not supported", spec);
                    /* Dart prints no more than 20, and the C family formats into a fixed buffer. */
                    size_t zeros = 1 + strspn(spec + 1, "0");
                    if (len - 1 > zeros + 2 || strtol(spec + 1, NULL, 10) > 20)
                        cerr(C, ln, NULL, v, "`%s` asks for more than 20 decimal places", spec);
                    if (!ir_is_numeric(e->ty)) cerr(C, ln, NULL, v, "`:%s` needs a number", spec);
                    e = coerce(C, e, T_FLOAT, ln, NULL);
                }
                if (v->u.FormattedValue.conversion != -1)
                    cerr(C, ln, NULL, v, "`!r`/`!s` conversions are not supported");
                IrPart p = {NULL, e, spec};
                md_vec_push(&out->parts, p);
            }
        }
        return out;
    }
    case PY_ListComp: {
        const PyList *gens = &node->u.ListComp.generators;
        if (gens->count != 1 || gens->items[0]->u.comprehension.ifs.count > 1 || gens->items[0]->u.comprehension.is_async)
            cerr(C, ln, NULL, node, "list comprehensions take one `for` and at most one `if`");
        const PyNode *g = gens->items[0];
        if (g->u.comprehension.target->kind != PY_Name) cerr(C, ln, NULL, node, "one loop variable in comprehensions");
        const PyNode *it = g->u.comprehension.iter;
        IrNode *coll;
        if (it->kind == PY_Call && it->u.Call.func->kind == PY_Name && IS(it->u.Call.func->u.Name.id, "range"))
            coll = range_list(C, it, scope, ln);
        else
            coll = expr(C, it, scope, NULL);
        const IrType *vt = NULL;
        if (coll->ty->kind == TY_LIST) vt = coll->ty->elem;
        else if (ir_teq(coll->ty, T_STR)) vt = T_STR;
        else if (coll->ty->kind == TY_SET)
            cerr_code(C, MD_DIAG_ITERATE_SET, ln, fmt(C, "loop over `sorted(%s)`", unparse(C, it)), it, "a set has no order to loop in");
        else
            cerr(C, ln, NULL, it, "can't loop over %s in a comprehension", coll->ty->text);
        const char *nm = g->u.comprehension.target->u.Name.id;
        if (!IS(nm, "_") && scope_lookup(scope, nm))
            /* Python gives the comprehension its own scope; Java can't shadow a variable in a lambda */
            cerr(C, ln, fmt(C, "use a new name (`... for %s2 in ...`)", nm), g->u.comprehension.target,
                 "comprehension variable `%s` is already a variable here", nm);
        Scope *inner = scope_new(C, scope, true);
        scope_set(C, inner, nm, vt, "local", NULL, false);
        IrNode *c = g->u.comprehension.ifs.count ? cond_expr(C, g->u.comprehension.ifs.items[0], inner, ln) : NULL;
        IrNode *elem = expr(C, node->u.ListComp.elt, inner, NULL);
        IrNode *out = NEW(IR_LISTCOMP, ln, ir_list_t(elem->ty));
        out->elem = elem;
        out->var = nm;
        out->var_type = vt;
        out->iter = coll;
        out->cond = c;
        return out;
    }
    case PY_Lambda: return lambda_expr(C, node, scope, ln, expected, NULL);
    case PY_Tuple: return tuple_literal(C, node, scope, ln, expected);
    case PY_Set: return set_literal(C, node, scope, ln, expected);
    default: break;
    }
    const char *src = unparse(C, node);
    cerr(C, ln, NULL, node, "unsupported expression `%.*s`", (int)utf8_prefix(src, 60), src);
}
