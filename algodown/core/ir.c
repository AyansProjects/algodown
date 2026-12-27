#include "ir.h"
#include "pyast.h"

#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------------------------------------ types */

static MdArena type_arena;
static MdMap type_table;     /* key -> IrType * */

const IrType *T_INT, *T_FLOAT, *T_BOOL, *T_STR, *T_NONE, *T_UNKNOWN, *T_ERROR;

static const IrType *intern(IrType *t) {
    IrType *found = md_map_get(&type_table, t->key);
    if (found) return found;
    IrType *copy = md_alloc(&type_arena, sizeof *copy);
    *copy = *t;
    if (t->nargs) {
        const IrType **args = md_alloc(&type_arena, t->nargs * sizeof *args);
        memcpy(args, t->args, t->nargs * sizeof *args);
        copy->args = args;
    }
    md_map_set(&type_table, copy->key, copy);
    return copy;
}

static char *joined(const IrType *const *ts, size_t n, bool keys) {
    MdBuf b = {0};
    for (size_t i = 0; i < n; ++i) {
        if (i) md_buf_put(&b, keys ? "," : ", ");
        md_buf_put(&b, keys ? ts[i]->key : ts[i]->text);
    }
    char *out = md_buf_take(&b, &type_arena);
    md_buf_free(&b);
    return out;
}

const IrType *ir_prim(const char *name) {
    IrType t = {TY_PRIM, name, NULL, NULL, NULL, 0, name, md_format(&type_arena, "P:%s", name)};
    t.name = md_strdup(&type_arena, name);
    t.text = t.name;
    return intern(&t);
}

const IrType *ir_list_t(const IrType *elem) {
    IrType t = {TY_LIST, NULL, elem, NULL, NULL, 0, md_format(&type_arena, "list[%s]", elem->text),
                md_format(&type_arena, "L(%s)", elem->key)};
    return intern(&t);
}

const IrType *ir_set_t(const IrType *elem) {
    IrType t = {TY_SET, NULL, elem, NULL, NULL, 0, md_format(&type_arena, "set[%s]", elem->text),
                md_format(&type_arena, "S(%s)", elem->key)};
    return intern(&t);
}

const IrType *ir_dict_t(const IrType *key, const IrType *value) {
    IrType t = {TY_DICT, NULL, key, value, NULL, 0, md_format(&type_arena, "dict[%s, %s]", key->text, value->text),
                md_format(&type_arena, "D(%s,%s)", key->key, value->key)};
    return intern(&t);
}

const IrType *ir_opt_t(const IrType *inner) {
    IrType t = {TY_OPT, NULL, inner, NULL, NULL, 0, md_format(&type_arena, "%s | None", inner->text),
                md_format(&type_arena, "O(%s)", inner->key)};
    return intern(&t);
}

bool ir_is_tuple_name(const char *name) {
    return name && strncmp(name, "Tuple", 5) == 0 && name[5] >= '0' + TUPLE_MIN && name[5] <= '0' + TUPLE_MAX &&
           name[6] == 0;
}

/* Shape arguments are interned extents, dimension names or "*" for a runtime size.
 * The internal constructor cannot collide with a source identifier. */
const IrType *ir_tensor(const IrType *first, const IrType *second) {
    const IrType *dims[] = {first, second};
    size_t rank = second ? 2 : 1;
    IrType t = {TY_NAMED, "@tensor", NULL, NULL, dims, rank,
                md_format(&type_arena, "%s[%s]", second ? "Matrix" : "Vector", joined(dims, rank, false)),
                md_format(&type_arena, "tensor:%s", joined(dims, rank, true))};
    return intern(&t);
}

bool ir_is_tensor(const IrType *t) {
    return t && t->kind == TY_NAMED && strcmp(t->name, "@tensor") == 0;
}

const IrType *ir_named(const char *name, const IrType *const *args, size_t nargs) {
    IrType t = {TY_NAMED, md_strdup(&type_arena, name), NULL, NULL, args, nargs, NULL, NULL};
    if (ir_is_tuple_name(name))
        t.text = md_format(&type_arena, "tuple[%s]", joined(args, nargs, false));
    else if (nargs)
        t.text = md_format(&type_arena, "%s[%s]", name, joined(args, nargs, false));
    else
        t.text = t.name;
    t.key = md_format(&type_arena, "N:%s[%s]", name, joined(args, nargs, true));
    return intern(&t);
}

const IrType *ir_var_t(const char *name) {
    IrType t = {TY_VAR, md_strdup(&type_arena, name), NULL, NULL, NULL, 0, NULL, md_format(&type_arena, "V:%s", name)};
    t.text = t.name;
    return intern(&t);
}

const IrType *ir_func_t(const IrType *const *params, size_t nparams, const IrType *ret) {
    IrType t = {TY_FUNC, NULL, ret, NULL, params, nparams,
                md_format(&type_arena, "Callable[[%s], %s]", joined(params, nparams, false), ret->text),
                md_format(&type_arena, "F(%s)->%s", joined(params, nparams, true), ret->key)};
    return intern(&t);
}

const IrType *ir_error_t(void) {
    IrType t = {TY_ERROR, "Error", NULL, NULL, NULL, 0, "Error", "E"};
    return intern(&t);
}

void ir_types_init(void) {
    if (T_INT) return;
    T_INT = ir_prim("int");
    T_FLOAT = ir_prim("float");
    T_BOOL = ir_prim("bool");
    T_STR = ir_prim("str");
    T_NONE = ir_prim("None");
    T_UNKNOWN = ir_prim("?");
    T_ERROR = ir_error_t();
}

bool ir_teq(const IrType *a, const IrType *b) {
    if (a == b) return true;
    if (!a || !b) return false;
    return strcmp(a->key, b->key) == 0;
}

const IrType *ir_tuple_t(const IrType *const *elems, size_t n) {
    char name[8];
    snprintf(name, sizeof name, "Tuple%zu", n);
    return ir_named(name, elems, n);
}

bool ir_is_tuple(const IrType *t) {
    return t && t->kind == TY_NAMED && ir_is_tuple_name(t->name);
}

bool ir_is_numeric(const IrType *t) {
    return ir_teq(t, T_INT) || ir_teq(t, T_FLOAT);
}

bool ir_is_collection(const IrType *t) {
    return t && (t->kind == TY_LIST || t->kind == TY_DICT || t->kind == TY_SET);
}

bool ir_has_func(const IrType *t) {
    switch (t->kind) {
    case TY_FUNC: return true;
    case TY_LIST: case TY_SET: case TY_OPT: return ir_has_func(t->elem);
    case TY_DICT: return ir_has_func(t->elem) || ir_has_func(t->value);
    case TY_NAMED:
        for (size_t i = 0; i < t->nargs; ++i)
            if (ir_has_func(t->args[i])) return true;
        return false;
    default: return false;
    }
}

bool ir_has_unknown(const IrType *t) {
    switch (t->kind) {
    case TY_PRIM: return ir_teq(t, T_UNKNOWN);
    case TY_LIST: case TY_SET: case TY_OPT: return ir_has_unknown(t->elem);
    case TY_DICT: return ir_has_unknown(t->elem) || ir_has_unknown(t->value);
    default: return false;
    }
}

const IrType *ir_substitute(const IrType *t, const MdMap *env) {
    if (ir_is_tensor(t)) return t;
    switch (t->kind) {
    case TY_VAR: {
        const IrType *found = md_map_get(env, t->name);
        return found ? found : t;
    }
    case TY_LIST: return ir_list_t(ir_substitute(t->elem, env));
    case TY_SET: return ir_set_t(ir_substitute(t->elem, env));
    case TY_OPT: return ir_opt_t(ir_substitute(t->elem, env));
    case TY_DICT: return ir_dict_t(ir_substitute(t->elem, env), ir_substitute(t->value, env));
    case TY_NAMED: case TY_FUNC: {
        const IrType *args[16];
        const IrType **many = t->nargs > 16 ? md_xmalloc(t->nargs * sizeof *many) : (const IrType **)args;
        for (size_t i = 0; i < t->nargs; ++i) many[i] = ir_substitute(t->args[i], env);
        const IrType *out = t->kind == TY_NAMED ? ir_named(t->name, many, t->nargs)
                                                : ir_func_t(many, t->nargs, ir_substitute(t->elem, env));
        if (many != (const IrType **)args) free(many);
        return out;
    }
    default: return t;
    }
}

void ir_type_vars(const IrType *t, MdMap *out) {
    switch (t->kind) {
    case TY_VAR: md_map_set(out, t->name, NULL); break;
    case TY_LIST: case TY_SET: case TY_OPT: ir_type_vars(t->elem, out); break;
    case TY_DICT: ir_type_vars(t->elem, out); ir_type_vars(t->value, out); break;
    case TY_NAMED:
        for (size_t i = 0; i < t->nargs; ++i) ir_type_vars(t->args[i], out);
        break;
    case TY_FUNC:
        ir_type_vars(t->elem, out);
        for (size_t i = 0; i < t->nargs; ++i) ir_type_vars(t->args[i], out);
        break;
    default: break;
    }
}

bool ir_unify(MdMap *env, const IrType *pattern, const IrType *actual) {
    if (pattern->kind == TY_VAR) {
        if (md_map_has(env, pattern->name)) return ir_teq(md_map_get(env, pattern->name), actual);
        md_map_set(env, pattern->name, (void *)actual);
        return true;
    }
    if (pattern->kind != actual->kind) return false;
    switch (pattern->kind) {
    case TY_LIST: case TY_SET: case TY_OPT: return ir_unify(env, pattern->elem, actual->elem);
    case TY_DICT: return ir_unify(env, pattern->elem, actual->elem) && ir_unify(env, pattern->value, actual->value);
    case TY_NAMED:
        if (strcmp(pattern->name, actual->name) != 0 || pattern->nargs != actual->nargs) return false;
        for (size_t i = 0; i < pattern->nargs; ++i)
            if (!ir_unify(env, pattern->args[i], actual->args[i])) return false;
        return true;
    case TY_FUNC:
        if (pattern->nargs != actual->nargs) return false;
        for (size_t i = 0; i < pattern->nargs; ++i)
            if (!ir_unify(env, pattern->args[i], actual->args[i])) return false;
        return ir_unify(env, pattern->elem, actual->elem);
    default: return ir_teq(pattern, actual);
    }
}

/* ------------------------------------------------------------------------------------------------ declarations */

bool ir_field_private(const IrField *f) { return f->name[0] == '_'; }

bool ir_field_has_rule(const IrField *f) {
    return f->has_lo || f->has_hi || f->one_of.count || f->required;
}

bool ir_func_private(const IrFunc *f) { return f->name[0] == '_' && f->name[1] != '_'; }

bool ir_is_record(const IrClass *c) { return strcmp(c->kind, "record") == 0; }
bool ir_is_interface(const IrClass *c) { return strcmp(c->kind, "interface") == 0; }

IrClass *ir_class(const IrModule *m, const char *name) { return name ? md_map_get(&m->classes, name) : NULL; }
IrFunc *ir_method(const IrClass *c, const char *name) { return md_map_get(&c->methods, name); }

static bool has_str(const IrStrs *v, const char *s) {
    for (size_t i = 0; i < v->count; ++i)
        if (strcmp(v->items[i], s) == 0) return true;
    return false;
}

static void order_visit(const IrModule *m, IrClass *c, MdMap *seen, IrClassVec *out) {
    if (md_map_has(seen, c->name)) return;
    md_map_set(seen, c->name, NULL);
    if (c->base && ir_class(m, c->base->name)) order_visit(m, ir_class(m, c->base->name), seen, out);
    for (size_t i = 0; i < c->interfaces.count; ++i)
        if (ir_class(m, c->interfaces.items[i]->name))
            order_visit(m, ir_class(m, c->interfaces.items[i]->name), seen, out);
    md_vec_push(out, c);
}

void ir_class_order(const IrModule *m, IrClassVec *out) {
    MdMap seen = {0};
    md_map_each(&m->classes, e) order_visit(m, e->value, &seen, out);
    md_map_free(&seen);
}

void ir_ancestors(const IrModule *m, const char *name, IrStrs *out) {
    IrStrs stack = {0};
    md_vec_push(&stack, name);
    while (stack.count) {
        const char *top = stack.items[--stack.count];
        IrClass *c = ir_class(m, top);
        if (!c) continue;
        size_t n = c->interfaces.count + 1;
        for (size_t i = 0; i < n; ++i) {
            const IrType *dep = i == 0 ? c->base : c->interfaces.items[i - 1];
            if (dep && !has_str(out, dep->name)) {
                md_vec_push(out, dep->name);
                md_vec_push(&stack, dep->name);
            }
        }
    }
    md_vec_free(&stack);
}

bool ir_is_subtype(const IrModule *m, const char *sub, const char *sup) {
    if (strcmp(sub, sup) == 0) return true;
    IrStrs anc = {0};
    ir_ancestors(m, sub, &anc);
    bool found = has_str(&anc, sup);
    md_vec_free(&anc);
    return found;
}

void ir_all_fields(const IrModule *m, const char *name, IrFields *out) {
    IrClass *c = ir_class(m, name);
    if (!c) return;
    if (c->base && ir_class(m, c->base->name)) ir_all_fields(m, c->base->name, out);
    for (size_t i = 0; i < c->fields.count; ++i) md_vec_push(out, c->fields.items[i]);
}

bool ir_find_method(const IrModule *m, const char *cls, const char *name, IrClass **owner, IrFunc **method) {
    IrClass *c = ir_class(m, cls);
    while (c) {
        IrFunc *f = ir_method(c, name);
        if (f) {
            if (owner) *owner = c;
            if (method) *method = f;
            return true;
        }
        c = c->base ? ir_class(m, c->base->name) : NULL;
    }
    IrStrs anc = {0};
    ir_ancestors(m, cls, &anc);
    for (size_t i = 0; i < anc.count; ++i) {
        IrClass *a = ir_class(m, anc.items[i]);
        if (a && ir_is_interface(a) && ir_method(a, name)) {
            if (owner) *owner = a;
            if (method) *method = ir_method(a, name);
            md_vec_free(&anc);
            return true;
        }
    }
    md_vec_free(&anc);
    return false;
}

bool ir_is_polymorphic(const IrModule *m, const char *name) {
    IrClass *c = ir_class(m, name);
    return c && (ir_is_interface(c) || c->abstract || c->subclasses.count);
}

/* ------------------------------------------------------------------------------------------------ walk */

static void push_children(IrNode *n, IrList *stack) {
    IrNode *singles[] = {n->value, n->target, n->expr, n->cond, n->start, n->stop, n->step, n->iter, n->msg,
                         n->subject, n->obj, n->left, n->right, n->operand, n->index, n->lo, n->hi, n->elem,
                         n->lbody, n->callee, n->then_x, n->else_x};
    for (size_t i = 0; i < sizeof singles / sizeof *singles; ++i)
        if (singles[i]) md_vec_push(stack, singles[i]);
    const IrList *lists[] = {&n->then, &n->orelse, &n->body, &n->handler, &n->lowered, &n->args, &n->values,
                             &n->elems, &n->keys};
    for (size_t i = 0; i < sizeof lists / sizeof *lists; ++i)
        for (size_t j = 0; j < lists[i]->count; ++j) md_vec_push(stack, lists[i]->items[j]);
    for (size_t i = 0; i < n->parts.count; ++i)
        if (n->parts.items[i].expr) md_vec_push(stack, n->parts.items[i].expr);
    for (size_t i = 0; i < n->cases.count; ++i)
        for (size_t j = 0; j < n->cases.items[i].body->count; ++j) md_vec_push(stack, n->cases.items[i].body->items[j]);
}

static void push_one(IrList *out, IrNode *n) {
    if (n) md_vec_push(out, n);
}

static void push_all(IrList *out, const IrList *xs) {
    for (size_t i = 0; i < xs->count; ++i) push_one(out, xs->items[i]);
}

void ir_children(const IrNode *n, IrList *out) {
    switch (n->k) {
    case IR_VARDECL: push_one(out, n->value); break;
    case IR_ASSIGN:
    case IR_AUGASSIGN: push_one(out, n->target); push_one(out, n->value); break;
    case IR_UNPACK: push_one(out, n->value); push_all(out, &n->lowered); break;
    case IR_EXPRSTMT: push_one(out, n->expr); break;
    case IR_IF: push_one(out, n->cond); push_all(out, &n->then); push_all(out, &n->orelse); break;
    case IR_WHILE: push_one(out, n->cond); push_all(out, &n->body); break;
    case IR_FORRANGE:
        push_one(out, n->start); push_one(out, n->stop); push_one(out, n->step); push_all(out, &n->body);
        break;
    case IR_FOREACH: push_one(out, n->iter); push_all(out, &n->body); break;
    case IR_RETURN: push_one(out, n->value); break;
    case IR_ASSERT: push_one(out, n->cond); push_one(out, n->msg); break;
    case IR_RAISE: push_one(out, n->msg); break;
    case IR_TRY: push_all(out, &n->body); push_all(out, &n->handler); break;
    case IR_MATCH:
        push_one(out, n->subject);
        for (size_t i = 0; i < n->cases.count; ++i) push_all(out, n->cases.items[i].body);
        break;
    case IR_FIELDGET: push_one(out, n->obj); break;
    case IR_NEW:
    case IR_CALL:
    case IR_STATICCALL:
    case IR_SUPERCALL:
    case IR_BUILTIN: push_all(out, &n->args); break;
    case IR_METHODCALL:
    case IR_BUILTINMETHOD: push_one(out, n->obj); push_all(out, &n->args); break;
    case IR_BINOP:
    case IR_COMPARE: push_one(out, n->left); push_one(out, n->right); break;
    case IR_BOOLOP: push_all(out, &n->values); break;
    case IR_NOT:
    case IR_NEG:
    case IR_ISNONE:
    case IR_UNWRAP:
    case IR_UPCAST:
    case IR_COPYOF: push_one(out, n->operand); break;
    case IR_IFEXP: push_one(out, n->cond); push_one(out, n->then_x); push_one(out, n->else_x); break;
    case IR_INDEX: push_one(out, n->obj); push_one(out, n->index); break;
    case IR_SLICE: push_one(out, n->obj); push_one(out, n->lo); push_one(out, n->hi); break;
    case IR_LISTLIT:
    case IR_SETLIT: push_all(out, &n->elems); break;
    case IR_DICTLIT: push_all(out, &n->keys); push_all(out, &n->values); break;
    case IR_FSTRING:
        for (size_t i = 0; i < n->parts.count; ++i) push_one(out, n->parts.items[i].expr);
        break;
    case IR_LISTCOMP: push_one(out, n->elem); push_one(out, n->iter); push_one(out, n->cond); break;
    case IR_LAMBDA: push_one(out, n->lbody); break;
    case IR_CALLVALUE: push_one(out, n->callee); push_all(out, &n->args); break;
    default: break;
    }
}

void ir_walk(IrNode *const *nodes, size_t count, IrList *out) {
    IrList stack = {0};
    for (size_t i = 0; i < count; ++i) md_vec_push(&stack, nodes[i]);
    while (stack.count) {
        IrNode *n = stack.items[--stack.count];
        if (!n) continue;
        md_vec_push(out, n);
        push_children(n, &stack);
    }
    md_vec_free(&stack);
}

void ir_walk_module(const IrModule *m, IrList *out) {
    md_map_each(&m->classes, e) {
        IrClass *c = e->value;
        md_map_each(&c->methods, f) {
            IrFunc *fn = f->value;
            if (fn->body.count) ir_walk(fn->body.items, fn->body.count, out);
        }
    }
    md_map_each(&m->classes, e) {
        IrClass *c = e->value;
        if (c->post_init && c->post_init->body.count) ir_walk(c->post_init->body.items, c->post_init->body.count, out);
    }
    md_map_each(&m->funcs, e) {
        IrFunc *fn = e->value;
        if (fn->body.count) ir_walk(fn->body.items, fn->body.count, out);
    }
    if (m->main.count) ir_walk(m->main.items, m->main.count, out);
    md_map_each(&m->consts, e) {
        IrConst *c = e->value;
        ir_walk(&c->value, 1, out);
    }
}

bool ir_uses_builtin(const IrModule *m, const char *name) {
    IrList all = {0};
    ir_walk_module(m, &all);
    bool found = false;
    for (size_t i = 0; i < all.count && !found; ++i)
        found = all.items[i]->k == IR_BUILTIN && all.items[i]->name && strcmp(all.items[i]->name, name) == 0;
    md_vec_free(&all);
    return found;
}

/* ------------------------------------------------------------------------------------------------ nodes */

IrNode *ir_node(MdArena *arena, IrKind k, int line, const IrType *ty) {
    IrNode *n = md_alloc(arena, sizeof *n);
    memset(n, 0, sizeof *n);
    n->k = k;
    n->line = line;
    n->ty = ty;
    return n;
}

IrNode *ir_const_int(MdArena *arena, int line, int64_t v) {
    IrNode *n = ir_node(arena, IR_CONST, line, T_INT);
    n->cv = CV_INT;
    n->i = v;
    return n;
}

IrNode *ir_const_float(MdArena *arena, int line, double v) {
    IrNode *n = ir_node(arena, IR_CONST, line, T_FLOAT);
    n->cv = CV_FLOAT;
    n->f = v;
    return n;
}

IrNode *ir_const_bool(MdArena *arena, int line, bool v) {
    IrNode *n = ir_node(arena, IR_CONST, line, T_BOOL);
    n->cv = CV_BOOL;
    n->b = v;
    return n;
}

IrNode *ir_const_str(MdArena *arena, int line, const char *v) {
    IrNode *n = ir_node(arena, IR_CONST, line, T_STR);
    n->cv = CV_STR;
    n->s = v;
    return n;
}

IrNode *ir_const_none(MdArena *arena, int line, const IrType *ty) {
    IrNode *n = ir_node(arena, IR_CONST, line, ty);
    n->cv = CV_NONE;
    return n;
}

#define CLONE_LIST(field) do { \
        out->field.items = NULL; out->field.count = out->field.capacity = 0; \
        for (size_t i = 0; i < n->field.count; ++i) md_vec_push(&out->field, ir_clone(arena, n->field.items[i])); \
    } while (0)
#define COPY_VEC(field) do { \
        out->field.items = NULL; out->field.count = out->field.capacity = 0; \
        for (size_t i = 0; i < n->field.count; ++i) md_vec_push(&out->field, n->field.items[i]); \
    } while (0)

IrNode *ir_clone(MdArena *arena, const IrNode *n) {
    if (!n) return NULL;
    IrNode *out = md_alloc(arena, sizeof *out);
    *out = *n;
    IrNode **singles[] = {&out->value, &out->target, &out->expr, &out->cond, &out->start, &out->stop, &out->step,
                          &out->iter, &out->msg, &out->subject, &out->obj, &out->left, &out->right, &out->operand,
                          &out->index, &out->lo, &out->hi, &out->elem, &out->lbody, &out->callee, &out->then_x,
                          &out->else_x};
    for (size_t i = 0; i < sizeof singles / sizeof *singles; ++i) *singles[i] = ir_clone(arena, *singles[i]);
    CLONE_LIST(then);
    CLONE_LIST(orelse);
    CLONE_LIST(body);
    CLONE_LIST(handler);
    CLONE_LIST(lowered);
    CLONE_LIST(args);
    CLONE_LIST(values);
    CLONE_LIST(elems);
    CLONE_LIST(keys);
    COPY_VEC(names);
    COPY_VEC(vars);
    COPY_VEC(unpack);
    COPY_VEC(var_types);
    COPY_VEC(targs);
    COPY_VEC(kw);
    COPY_VEC(mut_args);
    COPY_VEC(params);
    COPY_VEC(captures);
    out->parts.items = NULL;
    out->parts.count = out->parts.capacity = 0;
    for (size_t i = 0; i < n->parts.count; ++i) {
        IrPart p = n->parts.items[i];
        p.expr = ir_clone(arena, p.expr);
        md_vec_push(&out->parts, p);
    }
    out->cases.items = NULL;
    out->cases.count = out->cases.capacity = 0;
    for (size_t i = 0; i < n->cases.count; ++i) {
        IrCase c = n->cases.items[i];
        IrList *body = md_alloc(arena, sizeof *body);
        memset(body, 0, sizeof *body);
        for (size_t j = 0; j < c.body->count; ++j) md_vec_push(body, ir_clone(arena, c.body->items[j]));
        c.body = body;
        md_vec_push(&out->cases, c);
    }
    return out;
}

/* ------------------------------------------------------------------------------------------------ dump */

static const char *const KIND_NAMES[IR_KIND_COUNT] = {
    "VarDecl", "Assign", "AugAssign", "Unpack", "ExprStmt", "If", "While", "ForRange", "ForEach", "Break",
    "Continue", "Return", "Assert", "Raise", "Try", "Match",
    "Const", "Name", "FieldGet", "EnumMember", "New", "Call", "MethodCall", "StaticCall", "SuperCall", "Builtin",
    "BuiltinMethod", "BinOp", "Compare", "BoolOp", "Not", "Neg", "IfExp", "Index", "Slice", "ListLit", "SetLit",
    "DictLit", "FString", "IsNone", "Unwrap", "Upcast", "ListComp", "Lambda", "CallValue", "ErrorMessage", "CopyOf",
    "Raw"};

typedef struct {
    MdBuf *b;
    MdArena *arena;
} Dump;

static void dump_node(Dump *d, const IrNode *n, int depth);

static void indent(Dump *d, int depth) {
    for (int i = 0; i < depth; ++i) md_buf_put(d->b, "  ");
}

static void dump_list(Dump *d, const char *label, const IrList *l, int depth) {
    indent(d, depth);
    md_buf_printf(d->b, "%s:\n", label);
    for (size_t i = 0; i < l->count; ++i) dump_node(d, l->items[i], depth + 1);
}

static void dump_child(Dump *d, const char *label, const IrNode *n, int depth) {
    if (!n) return;
    indent(d, depth);
    md_buf_printf(d->b, "%s=\n", label);
    dump_node(d, n, depth + 1);
}

static void dump_strs(Dump *d, const char *label, const IrStrs *v) {
    md_buf_printf(d->b, " %s=[", label);
    for (size_t i = 0; i < v->count; ++i) md_buf_printf(d->b, "%s%s", i ? "," : "", v->items[i]);
    md_buf_put(d->b, "]");
}

static void dump_types(Dump *d, const char *label, const IrTypes *v) {
    md_buf_printf(d->b, " %s=[", label);
    for (size_t i = 0; i < v->count; ++i) md_buf_printf(d->b, "%s%s", i ? "," : "", v->items[i] ? v->items[i]->text : "-");
    md_buf_put(d->b, "]");
}

static void dump_const(Dump *d, const IrNode *n) {
    switch (n->cv) {
    case CV_NONE: md_buf_put(d->b, " None"); break;
    case CV_BOOL: md_buf_put(d->b, n->b ? " True" : " False"); break;
    case CV_INT: md_buf_printf(d->b, " %lld", (long long)n->i); break;
    case CV_FLOAT: md_buf_printf(d->b, " %s", py_float_repr(d->arena, n->f)); break;
    case CV_STR: md_buf_printf(d->b, " %s", py_str_repr(d->arena, n->s, strlen(n->s))); break;
    }
}

static void dump_node(Dump *d, const IrNode *n, int depth) {
    indent(d, depth);
    md_buf_printf(d->b, "%s@%d", KIND_NAMES[n->k], n->line);
    if (!IR_IS_STMT(n)) md_buf_printf(d->b, " :%s", n->ty ? n->ty->text : "-");
    if (n->k == IR_CONST) dump_const(d, n);
    const char *strs[][2] = {{"name", n->name}, {"id", n->id}, {"var", n->var}, {"kind", n->kind}, {"op", n->op},
                             {"owner", n->owner}, {"enum", n->enum_}, {"member", n->member}, {"cls", n->cls},
                             {"func", n->func}, {"method", n->method}, {"decl_owner", n->decl_owner},
                             {"base", n->base}, {"recv", n->recv}, {"ref", n->ref}};
    for (size_t i = 0; i < sizeof strs / sizeof *strs; ++i)
        if (strs[i][1] && *strs[i][1]) md_buf_printf(d->b, " %s=%s", strs[i][0], strs[i][1]);
    if (n->vtype) md_buf_printf(d->b, " type=%s", n->vtype->text);
    if (n->var_type) md_buf_printf(d->b, " var_type=%s", n->var_type->text);
    if (n->mutable_) md_buf_put(d->b, " mutable");
    if (n->mut_param) md_buf_put(d->b, " mut_param");
    if (n->fails) md_buf_put(d->b, " fails");
    if (n->mutates) md_buf_put(d->b, " mutates");
    if (n->negate) md_buf_put(d->b, " negate");
    if (n->has_step_const) md_buf_printf(d->b, " step_const=%lld", (long long)n->step_const);
    if (n->names.count) dump_strs(d, "names", &n->names);
    if (n->vars.count) dump_strs(d, "vars", &n->vars);
    if (n->unpack.count) dump_strs(d, "unpack", &n->unpack);
    if (n->var_types.count) dump_types(d, "var_types", &n->var_types);
    if (n->targs.count) dump_types(d, "targs", &n->targs);
    if (n->kw.count) {
        md_buf_put(d->b, " kw=[");
        for (size_t i = 0; i < n->kw.count; ++i)
            md_buf_printf(d->b, "%s%s:%s", i ? "," : "", n->kw.items[i].how, n->kw.items[i].name);
        md_buf_put(d->b, "]");
    }
    if (n->mut_args.count) {
        md_buf_put(d->b, " mut_args=[");
        for (size_t i = 0; i < n->mut_args.count; ++i) md_buf_printf(d->b, "%s%zu", i ? "," : "", n->mut_args.items[i]);
        md_buf_put(d->b, "]");
    }
    if (n->k == IR_LAMBDA) {
        md_buf_put(d->b, " params=[");
        for (size_t i = 0; i < n->params.count; ++i)
            md_buf_printf(d->b, "%s%s:%s", i ? "," : "", n->params.items[i]->name, n->params.items[i]->type->text);
        md_buf_put(d->b, "] captures=[");
        for (size_t i = 0; i < n->captures.count; ++i)
            md_buf_printf(d->b, "%s%s:%s:%s", i ? "," : "", n->captures.items[i].name, n->captures.items[i].type->text,
                          n->captures.items[i].kind);
        md_buf_put(d->b, "]");
    }
    md_buf_put(d->b, "\n");
    const IrNode *const singles[] = {n->value, n->target, n->expr, n->cond, n->start, n->stop, n->step, n->iter,
                                     n->msg, n->subject, n->obj, n->left, n->right, n->operand, n->index, n->lo,
                                     n->hi, n->elem, n->lbody, n->callee, n->then_x, n->else_x};
    const char *const labels[] = {"value", "target", "expr", "cond", "start", "stop", "step", "iter", "msg",
                                  "subject", "obj", "left", "right", "operand", "index", "lo", "hi", "elem", "body",
                                  "func", "then", "orelse"};
    for (size_t i = 0; i < sizeof singles / sizeof *singles; ++i) dump_child(d, labels[i], singles[i], depth + 1);
    const IrList *lists[] = {&n->then, &n->orelse, &n->body, &n->handler, &n->lowered, &n->args, &n->values,
                             &n->elems, &n->keys};
    const char *const list_labels[] = {"then", "orelse", "body", "handler", "lowered", "args", "values", "elems",
                                       "keys"};
    for (size_t i = 0; i < sizeof lists / sizeof *lists; ++i)
        if (lists[i]->count) dump_list(d, list_labels[i], lists[i], depth + 1);
    if (n->parts.count) {
        indent(d, depth + 1);
        md_buf_put(d->b, "parts:\n");
        for (size_t i = 0; i < n->parts.count; ++i) {
            const IrPart *p = &n->parts.items[i];
            if (p->text) {
                indent(d, depth + 2);
                md_buf_printf(d->b, "%s\n", py_str_repr(d->arena, p->text, strlen(p->text)));
            } else {
                indent(d, depth + 2);
                md_buf_printf(d->b, "spec=%s\n", py_str_repr(d->arena, p->spec, strlen(p->spec)));
                dump_node(d, p->expr, depth + 3);
            }
        }
    }
    for (size_t i = 0; i < n->cases.count; ++i) {
        indent(d, depth + 1);
        md_buf_printf(d->b, "case %s:\n", n->cases.items[i].name ? n->cases.items[i].name : "_");
        for (size_t j = 0; j < n->cases.items[i].body->count; ++j)
            dump_node(d, n->cases.items[i].body->items[j], depth + 2);
    }
}

static void dump_func(Dump *d, const IrFunc *f, int depth) {
    indent(d, depth);
    md_buf_printf(d->b, "def %s@%d(", f->name, f->line);
    for (size_t i = 0; i < f->params.count; ++i) {
        const IrParam *p = f->params.items[i];
        md_buf_printf(d->b, "%s%s%s: %s", i ? ", " : "", p->mut ? "mut " : "", p->name, p->type->text);
    }
    md_buf_printf(d->b, ") -> %s", f->ret->text);
    if (f->tparams.count) dump_strs(d, "tparams", &f->tparams);
    if (f->owner) md_buf_printf(d->b, " owner=%s", f->owner);
    if (f->static_) md_buf_put(d->b, " static");
    if (f->mutates_self) md_buf_put(d->b, " mutates_self");
    if (f->fails) md_buf_put(d->b, " fails");
    if (f->overrides) md_buf_put(d->b, " overrides");
    if (f->abstract) md_buf_put(d->b, " abstract");
    if (f->native) md_buf_printf(d->b, " native=%s", f->native);
    if (f->library) md_buf_printf(d->b, " library=%s", f->library);
    if (f->doc && *f->doc) md_buf_printf(d->b, " doc=%s", py_str_repr(d->arena, f->doc, strlen(f->doc)));
    md_buf_put(d->b, "\n");
    for (size_t i = 0; i < f->params.count; ++i)
        if (f->params.items[i]->default_) {
            indent(d, depth + 1);
            md_buf_printf(d->b, "default %s=\n", f->params.items[i]->name);
            dump_node(d, f->params.items[i]->default_, depth + 2);
        }
    for (size_t i = 0; i < f->body.count; ++i) dump_node(d, f->body.items[i], depth + 1);
}

char *ir_dump(MdArena *arena, const IrModule *m) {
    MdBuf b = {0};
    Dump d = {&b, arena};
    md_buf_printf(&b, "module %s\n", m->name);
    md_map_each(&m->enums, e) {
        IrEnum *en = e->value;
        md_buf_printf(&b, "enum %s@%d:", en->name, en->line);
        for (size_t i = 0; i < en->members.count; ++i)
            md_buf_printf(&b, " %s=%lld", en->members.items[i].name, (long long)en->members.items[i].value);
        md_buf_put(&b, "\n");
    }
    md_map_each(&m->classes, e) {
        IrClass *c = e->value;
        md_buf_printf(&b, "%s %s@%d", c->kind, c->name, c->line);
        if (c->tparams.count) dump_strs(&d, "tparams", &c->tparams);
        if (c->base) md_buf_printf(&b, " base=%s", c->base->text);
        if (c->interfaces.count) dump_types(&d, "interfaces", &c->interfaces);
        if (c->abstract) md_buf_put(&b, " abstract");
        if (c->ctor_fails) md_buf_put(&b, " ctor_fails");
        if (c->is_tuple) md_buf_put(&b, " tuple");
        if (c->subclasses.count) dump_strs(&d, "subclasses", &c->subclasses);
        md_buf_put(&b, "\n");
        for (size_t i = 0; i < c->fields.count; ++i) {
            IrField *f = c->fields.items[i];
            md_buf_printf(&b, "  field %s@%d: %s", f->name, f->line, f->type->text);
            if (f->has_lo) md_buf_printf(&b, " lo=%s%s", py_float_repr(arena, f->lo), f->lo_strict ? "!" : "");
            if (f->has_hi) md_buf_printf(&b, " hi=%s%s", py_float_repr(arena, f->hi), f->hi_strict ? "!" : "");
            if (f->required) md_buf_put(&b, " required");
            if (f->one_of.count) dump_strs(&d, "one_of", &f->one_of);
            md_buf_put(&b, "\n");
            if (f->default_) dump_node(&d, f->default_, 2);
        }
        if (c->post_init) dump_func(&d, c->post_init, 1);
        md_map_each(&c->methods, f) dump_func(&d, f->value, 1);
    }
    md_map_each(&m->consts, e) {
        IrConst *c = e->value;
        md_buf_printf(&b, "const %s@%d: %s\n", c->name, c->line, c->type->text);
        dump_node(&d, c->value, 1);
    }
    md_map_each(&m->natives, e) {
        IrNative *nd = e->value;
        md_buf_printf(&b, "native %s@%d", nd->name, nd->line);
        dump_strs(&d, "funcs", &nd->funcs);
        md_buf_put(&b, "\n");
    }
    md_map_each(&m->funcs, e) dump_func(&d, e->value, 0);
    if (m->has_main) {
        md_buf_printf(&b, "main@%d%s\n", m->main_line, m->main_fails ? " fails" : "");
        for (size_t i = 0; i < m->main.count; ++i) dump_node(&d, m->main.items[i], 1);
    }
    char *out = md_buf_take(&b, arena);
    md_buf_free(&b);
    return out;
}
