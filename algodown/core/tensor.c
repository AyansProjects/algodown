/* Binary64 vectors and matrices. Keep shapes until the complete module has
 * been checked, then expand the operations into the portable loop library. */
#include "check_internal.h"
#include "tensor_source.h"

#include <stdlib.h>

#define IS(a,b) (strcmp((a),(b)) == 0)

static void mark(Checker *C, int ln) {
    if (!C->prog->tensor_line || ln < C->prog->tensor_line) C->prog->tensor_line = ln;
}

static bool fixed(const IrType *d) { return d->name[0] >= '0' && d->name[0] <= '9'; }
static bool dynamic(const IrType *d) { return IS(d->name, "*"); }
static int extent(const IrType *d) { return atoi(d->name); }

static const IrType *size_type(Checker *C, int64_t n, int ln, const PyNode *node) {
    if (n < 0 || n > INT32_MAX)
        cerr(C, ln, NULL, node, "a tensor dimension must be between 0 and 2147483647");
    return ir_prim(fmt(C, "%d", (int)n));
}

static const IrType *shape(Checker *C, const IrType *a, const IrType *b, int ln, const PyNode *node) {
    if (b && fixed(a) && fixed(b) && extent(b) && extent(a) > INT32_MAX / extent(b))
        cerr(C, ln, "use at most 2147483647 elements", node, "tensor size overflow for %s by %s", a->name, b->name);
    return ir_tensor(a, b);
}

const IrType *tensor_annotation(Checker *C, const PyNode *n, int ln) {
    if (n->kind != PY_Subscript || n->u.Subscript.value->kind != PY_Name) return NULL;
    const char *name = n->u.Subscript.value->u.Name.id;
    if ((!IS(name, "Matrix") && !IS(name, "Vector")) || ir_class(C->m, name)) return NULL;
    mark(C, ln);
    const PyNode *sl = n->u.Subscript.slice;
    size_t rank = IS(name, "Matrix") ? 2 : 1;
    if ((sl->kind == PY_Tuple ? sl->u.List.elts.count : 1) != rank)
        cerr(C, ln, NULL, n, "%s needs %d dimension%s", name, (int)rank, rank == 1 ? "" : "s");
    const IrType *d[2] = {0};
    for (size_t i = 0; i < rank; ++i) {
        const PyNode *x = sl->kind == PY_Tuple ? sl->u.List.elts.items[i] : sl;
        if (x->kind == PY_Name) d[i] = ir_prim(x->u.Name.id);
        else if (x->kind == PY_Constant && x->u.Constant.kind == PY_C_INT && !x->u.Constant.big)
            d[i] = size_type(C, x->u.Constant.integer, ln, x);
        else cerr(C, ln, NULL, x, "use a name or a nonnegative whole number for each dimension");
    }
    return shape(C, d[0], d[1], ln, n);
}

/* Find the first input carrying this dimension, including a previous axis
 * of the same matrix. Bindings belong to one signature, never to the module. */
static IrParam *binding(IrFunc *f, const IrType *d, size_t *index, size_t *axis) {
    if (!f || fixed(d) || dynamic(d)) return NULL;
    for (size_t i = 0; i < f->params.count; ++i) {
        IrParam *p = f->params.items[i];
        if (!ir_is_tensor(p->type)) continue;
        for (size_t j = 0; j < p->type->nargs; ++j)
            if (ir_teq(p->type->args[j], d)) { *index = i; *axis = j; return p; }
    }
    return NULL;
}

void tensor_signature(Checker *C, IrFunc *f) {
    bool used = ir_is_tensor(f->ret);
    for (size_t i = 0; i < f->params.count; ++i) {
        IrParam *p = f->params.items[i];
        if (!ir_is_tensor(p->type)) continue;
        used = true;
        if (p->default_src) cerr(C, p->line, NULL, NULL, "pass tensor inputs explicitly");
    }
    if (!used) return;
    if (f->owner || f->abstract || f->tparams.count)
        cerr(C, f->line, NULL, NULL, "use a standalone function with named dimensions for tensor inputs and results");
    if (ir_is_tensor(f->ret)) {
        for (size_t i = 0; i < f->ret->nargs; ++i) {
            const IrType *d = f->ret->args[i];
            size_t index, axis;
            if (!fixed(d) && !binding(f, d, &index, &axis))
                cerr(C, f->line, NULL, NULL, "result dimension `%s` does not appear in any input", d->name);
        }
    }
}

static bool conflict(const IrType *a, const IrType *b) {
    return fixed(a) && fixed(b) && !ir_teq(a, b);
}

const IrType *tensor_result(Checker *C, IrFunc *f, IrList *args, int ln, const PyNode *node) {
    for (size_t i = 0; i < f->params.count; ++i) {
        IrParam *p = f->params.items[i];
        if (!ir_is_tensor(p->type)) continue;
        const IrType *actual = args->items[i]->ty;
        if (!ir_is_tensor(actual) || p->type->nargs != actual->nargs)
            cerr(C, ln, "construct a vector or matrix explicitly", node, "`%s` needs %s, got %s",
                 p->name, p->type->text, actual->text);
        for (size_t j = 0; j < actual->nargs; ++j) {
            const IrType *d = p->type->args[j], *got = actual->args[j];
            size_t k, axis;
            IrParam *prev = binding(f, d, &k, &axis);
            if (prev) {
                const IrType *first = args->items[k]->ty->args[axis];
                if (conflict(first, got))
                    cerr(C, ln, "use the same size for a repeated dimension", node,
                         "dimension `%s` is %s in `%s` and %s in `%s`", d->name, first->name, prev->name, got->name, p->name);
            } else if (conflict(d, got))
                cerr(C, ln, NULL, node, "`%s` needs %s, got %s", p->name, p->type->text, actual->text);
        }
    }
    if (!ir_is_tensor(f->ret)) return NULL;
    const IrType *dims[2] = {0};
    for (size_t j = 0; j < f->ret->nargs; ++j) {
        const IrType *d = f->ret->args[j];
        size_t k, axis;
        dims[j] = binding(f, d, &k, &axis) ? args->items[k]->ty->args[axis] : d;
    }
    return shape(C, dims[0], dims[1], ln, node);
}

/* The result axes are the independent axes. A reduce carries the removed
 * axis as an integer operand. Product contracts left[1] against right[0]. */
static IrNode *operation(Checker *C, int ln, const char *op, const IrType *type, IrNode *a, IrNode *b) {
    IrNode *n = ir_node(C->A, IR_BUILTIN, ln, type);
    n->name = "tensor";
    n->op = op;
    md_vec_push(&n->args, a);
    if (b) md_vec_push(&n->args, b);
    return n;
}

static IrNode *physical_axis(Checker *C, int ln, const IrType *t, size_t j) {
    return ir_const_int(C->A, ln, t->nargs == 1 ? 1 : (int)j);
}

static IrNode *param_size(Checker *C, int ln, IrParam *p, size_t j) {
    IrNode *v = ir_node(C->A, IR_NAME, ln, p->type);
    v->id = p->name;
    v->kind = "param";
    return operation(C, ln, "size", T_INT, v, physical_axis(C, ln, p->type, j));
}

IrNode *tensor_coerce(Checker *C, IrNode *v, const IrType *type, int ln, const PyNode *node) {
    const IrType *src = v->ty;
    if (src->nargs != type->nargs) cerr(C, ln, NULL, node, "expected %s, got %s", type->text, src->text);
    for (size_t j = 0; j < type->nargs; ++j) {
        const IrType *d = type->args[j];
        if (ir_teq(d, src->args[j]) || dynamic(d)) continue;
        if (conflict(d, src->args[j]))
            cerr(C, ln, NULL, node, "expected %s, got %s", type->text, src->text);
        size_t i, axis;
        IrParam *p = binding(C->fn, d, &i, &axis);
        if (!p && !fixed(d)) cerr(C, ln, NULL, node, "unbound dimension `%s`", d->name);
        IrNode *want = p ? param_size(C, ln, p, axis) : ir_const_int(C->A, ln, extent(d));
        v = operation(C, ln, "require", type, v, physical_axis(C, ln, type, j));
        md_vec_push(&v->args, want);
        md_vec_push(&v->args, ir_const_str(C->A, ln, fmt(C, "expected %s", type->text)));
    }
    return v;
}

static void input_guards(Checker *C, IrFunc *f) {
    IrList body = {0};
    for (size_t i = 0; i < f->params.count; ++i) {
        IrParam *p = f->params.items[i];
        if (!ir_is_tensor(p->type)) continue;
        for (size_t j = 0; j < p->type->nargs; ++j) {
            const IrType *d = p->type->args[j];
            size_t k, axis;
            IrParam *prev = binding(f, d, &k, &axis);
            if (prev == p && j == axis) continue;
            int ln = p->line;
            IrNode *test = ir_node(C->A, IR_COMPARE, ln, T_BOOL);
            test->op = "==";
            test->left = param_size(C, ln, p, j);
            test->right = prev ? param_size(C, ln, prev, axis) : ir_const_int(C->A, ln, extent(d));
            IrNode *guard = ir_node(C->A, IR_ASSERT, ln, NULL);
            guard->cond = test;
            guard->msg = ir_const_str(C->A, ln, prev
                ? fmt(C, "dimension %s must agree in %s and %s", d->name, prev->name, p->name)
                : fmt(C, "%s needs %s", p->name, p->type->text));
            md_vec_push(&body, guard);
        }
    }
    if (!body.count) return;
    for (size_t i = 0; i < f->body.count; ++i) md_vec_push(&body, f->body.items[i]);
    md_vec_free(&f->body);
    f->body = body;
}

static IrNode *construct(Checker *C, const PyNode *x, Scope *scope, int ln, bool matrix) {
    const IrType *list = ir_list_t(T_FLOAT);
    if (matrix) list = ir_list_t(list);
    IrNode *v = coerce(C, expr(C, x, scope, list), list, ln, x);
    const IrType *height = ir_prim("*"), *width = NULL;
    if (x->kind == PY_List) {
        const PyList *rows = &x->u.List.elts;
        height = size_type(C, (int64_t)rows->count, ln, x);
        if (matrix && !rows->count) width = ir_prim("0");
        for (size_t i = 0; matrix && i < rows->count; ++i) {
            const PyNode *row = rows->items[i];
            if (row->kind != PY_List) continue;
            const IrType *n = size_type(C, (int64_t)row->u.List.elts.count, ln, row);
            if (width && conflict(width, n))
                cerr(C, ln, "give every row the same length", row, "ragged matrix: row %d has %s entries, expected %s",
                     (int)i + 1, n->name, width->name);
            width = n;
        }
    }
    if (matrix && !width) width = ir_prim("*");
    return operation(C, ln, matrix ? "matrix" : "vector", shape(C, height, width, ln, x), v, NULL);
}

static int reduction_axis(Checker *C, const PyNode *x, const IrType *t, int ln) {
    int rank = (int)t->nargs;
    if (x->kind == PY_Constant && x->u.Constant.kind == PY_C_STR) {
        int found = -1;
        for (int j = 0; j < rank; ++j) {
            const IrType *d = t->args[j];
            if (fixed(d) || dynamic(d) || !IS(d->name, x->u.Constant.text)) continue;
            if (found >= 0) cerr(C, ln, "choose rows or columns", x, "ambiguous axis `%s`", d->name);
            found = j;
        }
        if (found < 0) cerr(C, ln, NULL, x, "unknown axis `%s` for %s", x->u.Constant.text, t->text);
        return found;
    }
    bool neg = x->kind == PY_UnaryOp && x->u.UnaryOp.op == PY_USub;
    if (neg) x = x->u.UnaryOp.operand;
    if (x->kind == PY_Constant && x->u.Constant.kind == PY_C_INT && !x->u.Constant.big) {
        int64_t k = x->u.Constant.integer;
        if (neg) k = -k;
        if (k >= -rank && k < rank) return (int)(k < 0 ? k + rank : k);
    }
    cerr(C, ln, NULL, x, "use a named axis or an integer from %d to %d for %s", -rank, rank - 1, t->text);
}

IrNode *tensor_as_list(Checker *C, IrNode *v, int ln) {
    const IrType *list = ir_list_t(T_FLOAT);
    return v->ty->nargs == 1 ? operation(C, ln, "values", list, v, NULL)
                             : operation(C, ln, "rows", ir_list_t(list), v, NULL);
}

IrNode *tensor_call(Checker *C, const char *id, const PyNode *node, Scope *scope, int ln) {
    const PyList *args = &node->u.Call.args;
    bool sum = IS(id, "tensor_sum"), map = IS(id, "map_each"), zeros = IS(id, "zero_matrix");
    bool product = IS(id, "matrix_product"), matrix = IS(id, "matrix"), vector = IS(id, "vector");
    bool rows = IS(id, "tensor_rows"), values = IS(id, "tensor_values");
    if (!sum && !map && !zeros && !product && !matrix && !vector && !rows && !values) return NULL;
    mark(C, ln);
    size_t count = (zeros || map || product) ? 2 : 1;
    if (node->u.Call.keywords.count || (args->count != count && !(sum && args->count == 2)))
        cerr(C, ln, NULL, node, "`%s` needs %s", id, sum ? "one or two positional arguments" :
             count == 2 ? "two positional arguments" : "one positional argument");
    if (matrix || vector) return construct(C, args->items[0], scope, ln, matrix);
    if (zeros) {
        IrNode *sizes[2];
        const IrType *dims[2];
        for (size_t i = 0; i < 2; ++i) {
            const PyNode *x = args->items[i];
            sizes[i] = coerce(C, expr(C, x, scope, T_INT), T_INT, ln, x);
            dims[i] = sizes[i]->k == IR_CONST ? size_type(C, sizes[i]->i, ln, x) : ir_prim("*");
        }
        return operation(C, ln, "zeros", shape(C, dims[0], dims[1], ln, node), sizes[0], sizes[1]);
    }
    IrNode *a = expr(C, args->items[0], scope, NULL);
    const IrType *t = a->ty;
    if (!ir_is_tensor(t))
        cerr(C, ln, C->prog->hierarchical && md_equal(id, "tensor_sum") && t->kind == TY_LIST ? "for a list, write `sum(*values*)`" : "construct a vector or matrix explicitly",
             node, "`%s` needs a tensor, got %s", id, t->text);
    if (values || rows) {
        if (t->nargs != (rows ? 2u : 1u)) cerr(C, ln, NULL, node, "`%s` needs a %s", id, rows ? "matrix" : "vector");
        return tensor_as_list(C, a, ln);
    }
    if (sum) {
        if (args->count == 1) return operation(C, ln, "total", T_FLOAT, a, NULL);
        int axis = reduction_axis(C, args->items[1], t, ln);
        if (t->nargs == 1) return operation(C, ln, "total", T_FLOAT, a, NULL);
        return operation(C, ln, "reduce", ir_tensor(t->args[1-axis], NULL), a, ir_const_int(C->A, ln, axis));
    }
    const PyNode *x = args->items[1];
    if (map) {
        if (x->kind != PY_Lambda) cerr(C, ln, NULL, x, "map each needs an inline function of one number");
        const IrType *fn = ir_func_t(&T_FLOAT, 1, T_FLOAT);
        IrNode *lambda = coerce(C, expr(C, x, scope, fn), fn, ln, x);
        IrList nodes = {0};
        ir_walk(&lambda->lbody, 1, &nodes);
        for (size_t i = 0; i < nodes.count; ++i) {
            IrNode *e = nodes.items[i];
            if (e->k != IR_CONST && e->k != IR_NAME && e->k != IR_BINOP && e->k != IR_NEG &&
                e->k != IR_COMPARE && e->k != IR_IFEXP && e->k != IR_BOOLOP && e->k != IR_NOT &&
                !(e->k == IR_BUILTIN && (IS(e->name, "float") || IS(e->name, "abs"))))
                cerr(C, ln, NULL, x, "map each needs a pure scalar expression");
        }
        md_vec_free(&nodes);
        return operation(C, ln, "map", t, a, lambda);
    }
    IrNode *b = expr(C, x, scope, NULL);
    if (t->nargs != 2 || !ir_is_tensor(b->ty) || b->ty->nargs != 2)
        cerr(C, ln, NULL, node, "matrix product needs two matrices");
    const IrType *k = t->args[1], *other = b->ty->args[0];
    if (conflict(k, other))
        cerr(C, ln, "the shared dimensions must agree", node,
             "matrix product has %s columns on the left and %s rows on the right", k->name, other->name);
    return operation(C, ln, "product", shape(C, t->args[0], b->ty->args[1], ln, node), a, b);
}

static bool nested(const IrType *t) {
    if (!t) return false;
    if (ir_is_tensor(t) || nested(t->elem) || nested(t->value)) return true;
    for (size_t j = 0; j < t->nargs; ++j) if (nested(t->args[j])) return true;
    return false;
}

static const IrType *storage(Checker *C, const IrType *t, int ln) {
    if (ir_is_tensor(t)) return ir_named("MdTensorStorage", NULL, 0);
    if (nested(t)) cerr_add(C, ln, "use tensor_rows or tensor_values first", "nested tensor type %s is unsupported", t->text);
    return t;
}

void md_lower_tensors(Checker *C) {
    IrModule *m = C->m;
    MdSpec *lib = md_parse_spec(C->A, (const char *)md_tensor_source, C->errors);
    if (!lib || C->errors->items.count) return;
    IrModule *loops = md_check_module(C->A, lib, C->errors);
    if (!loops || C->errors->items.count) return;
    IrClass *cls = ir_class(loops, "MdTensorStorage");
    if (ir_class(m, cls->name)) {
        cerr_add(C, C->prog->tensor_line, NULL, "the tensor runtime uses the class name %s", cls->name);
        return;
    }
    md_map_each(&m->classes, e) {
        IrClass *c = e->value;
        for (size_t i = 0; i < c->fields.count; ++i)
            if (nested(c->fields.items[i]->type)) cerr_add(C, c->fields.items[i]->line, NULL, "tensor fields are unsupported");
    }
    md_map_each(&m->funcs, e) {
        IrFunc *f = e->value;
        input_guards(C, f);
        f->ret = storage(C, f->ret, f->line);
        for (size_t i = 0; i < f->params.count; ++i) {
            IrParam *p = f->params.items[i];
            p->type = storage(C, p->type, p->line);
        }
    }
    IrList nodes = {0};
    MdMap origins = {0};
    ir_walk_module(m, &nodes);
    for (size_t i = 0; i < nodes.count; ++i) {
        IrNode *n = nodes.items[i];
        if (n->k == IR_BUILTIN && IS(n->name, "tensor")) {
            n->k = IR_CALL;
            n->func = fmt(C, "md_tensor_%s", n->op);
            if (!md_map_has(&origins, n->func)) md_map_set(&origins, n->func, n);
            n->op = n->name = NULL;
        }
        n->ty = storage(C, n->ty, n->line);
        n->vtype = storage(C, n->vtype, n->line);
        n->var_type = storage(C, n->var_type, n->line);
        for (size_t j = 0; j < n->captures.count; ++j)
            n->captures.items[j].type = storage(C, n->captures.items[j].type, n->line);
        for (size_t j = 0; j < n->targs.count; ++j)
            n->targs.items[j] = storage(C, n->targs.items[j], n->line);
    }
    md_vec_free(&nodes);
    cls->line = C->prog->tensor_line;
    md_map_set(&m->classes, cls->name, cls);
    md_map_each(&loops->funcs, e) {
        IrFunc *f = e->value;
        if (md_map_has(&m->funcs, e->key)) {
            cerr_add(C, C->prog->tensor_line, NULL, "the tensor runtime uses the function name %s", e->key);
            continue;
        }
        IrNode *origin = md_map_get(&origins, e->key);
        f->line = origin ? origin->line : C->prog->tensor_line;
        f->library = "tensor";
        md_map_set(&m->funcs, e->key, f);
    }
    md_map_free(&origins);
}
