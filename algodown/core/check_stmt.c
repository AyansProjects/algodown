/* Bodies and statements: the part of the reference's core/check.py from `body` to `_decl_of`. */
#include "check_internal.h"
#include "english.h"

#include <stdio.h>

/* Python's try/finally: runs `finally` whether or not `body` raises, then re-raises. A function that catches errors
 * is MD_NOINLINE when others call it with locals of their own: inlined, its setjmp could lose them. */
#define TRY_FINALLY(C, body, finally) do { \
        MdTry fr_; \
        MD_TRY((C)->errors, fr_) { \
            body; \
            md_try_end((C)->errors, &fr_); \
            finally; \
        } else { \
            finally; \
            md_raise((C)->errors, fr_.error); \
        } \
    } while (0)

int line_of(Checker *C, const PyNode *node) {
    return C->first + (node ? node->lineno : 1) - 1;
}

static MdMap *narrow_top(Checker *C) { return md_vec_last(&C->narrowed); }

static void push_narrowing(Checker *C, const MdMap *extra) {
    MdMap *next = md_alloc(C->A, sizeof *next);
    memset(next, 0, sizeof *next);
    if (C->narrowed.count) md_map_each(narrow_top(C), e) set_add(next, e->key);
    if (extra) md_map_each(extra, e) set_add(next, e->key);
    md_vec_push(&C->narrowed, next);
}

static void pop_narrowing(Checker *C) { --C->narrowed.count; }

static void forget_narrowing(Checker *C, const MdMap *names) {
    for (size_t i = 0; i < C->narrowed.count; ++i)
        md_map_each(names, e) md_map_remove(C->narrowed.items[i], e->key);
}

static void reset_narrowing(Checker *C) {
    C->narrowed.count = 0;
    push_narrowing(C, NULL);
}

/* _assigned_names: every plain name a statement (and anything nested in it) assigns. */
static void assigned_names(const PyNode *node, MdMap *out) {
    PyNodeVec all = {0};
    py_walk(node, &all);
    for (size_t i = 0; i < all.count; ++i) {
        const PyNode *sub = all.items[i];
        const PyNode *single = NULL;
        const PyList *targets = NULL;
        if (sub->kind == PY_Assign) targets = &sub->u.Assign.targets;
        else if (sub->kind == PY_AnnAssign) single = sub->u.AnnAssign.target;
        else if (sub->kind == PY_AugAssign) single = sub->u.AugAssign.target;
        else if (sub->kind == PY_For) single = sub->u.For.target;
        size_t n = targets ? targets->count : single ? 1 : 0;
        for (size_t k = 0; k < n; ++k) {
            const PyNode *t = targets ? targets->items[k] : single;
            if (t->kind == PY_Tuple) {
                for (size_t j = 0; j < t->u.List.elts.count; ++j)
                    if (t->u.List.elts.items[j]->kind == PY_Name) set_add(out, t->u.List.elts.items[j]->u.Name.id);
            } else if (t->kind == PY_Name) {
                set_add(out, t->u.Name.id);
            }
        }
    }
    md_vec_free(&all);
}

void narrowing(IrNode *cond, MdMap *then_names, MdMap *else_names) {
    if (cond->k == IR_ISNONE && cond->operand->k == IR_NAME) {
        set_add(cond->negate ? then_names : else_names, cond->operand->id);
        return;
    }
    if (cond->k == IR_BOOLOP && strcmp(cond->op, "and") == 0) {
        for (size_t i = 0; i < cond->values.count; ++i) {
            MdMap t = {0}, e = {0};
            narrowing(cond->values.items[i], &t, &e);
            md_map_each(&t, x) set_add(then_names, x->key);
            md_map_free(&t);
            md_map_free(&e);
        }
    }
}

/* ------------------------------------------------------------------------------------------------ bodies */

void check_body(Checker *C, IrFunc *f, IrClass *c) {
    C->fn = f;
    C->cls = c;
    (void)md_map_get(&C->calls, func_key(C, f));
    {
        MdMap *s = md_map_get(&C->calls, func_key(C, f));
        if (!s) {
            s = md_alloc(C->A, sizeof *s);
            memset(s, 0, sizeof *s);
            md_map_set(&C->calls, func_key(C, f), s);
        }
    }
    C->code_col = 0;
    C->try_depth = 0;
    reset_narrowing(C);
    Scope *scope = scope_new(C, NULL, false);
    if (c && !f->static_) scope_set(C, scope, "self", self_type(C, c), "self", NULL, false);
    for (size_t i = 0; i < f->params.count; ++i)
        scope_set(C, scope, f->params.items[i]->name, f->params.items[i]->type, "param", NULL, f->params.items[i]->mut);
    C->first = f->src_first;
    IrList body = {0};
    TRY_FINALLY(C, block(C, (const PyList *)f->src_body, scope, &body), check_captures(C));
    f->body = body;
    if (!ir_teq(f->ret, T_NONE) && !always_returns(&f->body))
        cerr(C, f->line, "add a `return` at the end (or `raise Error(...)`)", NULL, "`%s` must return %s on every path",
             f->name, a_type(C, f->ret));
}

static void test_begins(Checker *C, MdCoreSection *sec, Scope *scope, IrList *out);
static void test_ends(Checker *C, MdCoreSection *sec, Scope *scope, IrList *out);

/* The statements of Main, or of a test body: its blocks share one scope. */
static void check_statements(Checker *C, MdCoreSection *sec, IrFunc *fn, IrList *stmts) {
    C->fn = fn;
    C->cls = NULL;
    if (!md_map_has(&C->calls, cur_key(C))) {
        MdMap *s = md_alloc(C->A, sizeof *s);
        memset(s, 0, sizeof *s);
        md_map_set(&C->calls, cur_key(C), s);
    }
    Scope *scope = scope_new(C, NULL, false);
    C->try_depth = 0;
    reset_narrowing(C);
    if (sec->test) test_begins(C, sec, scope, stmts);
    for (size_t k = 0; k < sec->code.count; ++k) {
        int first = (int)sec->code.items[k].line;
        PyNode *tree = parse_code(C, sec->code.items[k].source, first);
        C->first = first;
        C->code_col = 0;
        for (size_t i = 0; i < tree->u.Module.body.count; ++i) {
            const PyNode *n = tree->u.Module.body.items[i];
            if (n->kind != PY_FunctionDef && n->kind != PY_ClassDef) continue;
            if (sec->test)
                cerr(C, first + n->lineno - 1, "move it to a Functions or type section", NULL,
                     "definitions go in their own sections; a test holds statements");
            cerr(C, first + n->lineno - 1, "move it to `## Functions` or a `## Class:` section", NULL,
                 "definitions go in their own sections; `## Main` holds statements");
        }
        TRY_FINALLY(C, block(C, &tree->u.Module.body, scope, stmts), check_captures(C));
    }
    if (sec->test) test_ends(C, sec, scope, stmts);
    C->fn = NULL;
}

void check_main(Checker *C, MdCoreSection *sec) {
    IrFunc *fn = md_alloc(C->A, sizeof *fn);
    memset(fn, 0, sizeof *fn);
    fn->name = "<main>";
    fn->ret = T_NONE;
    fn->line = (int)sec->line;
    C->m->main_line = (int)sec->line;
    IrList stmts = {0};
    check_statements(C, sec, fn, &stmts);
    C->m->main = stmts;
    C->m->has_main = true;
}

/* A test body that is one of several in a program: a function that the program's Main calls. */
void check_case(Checker *C, IrFunc *f, MdCoreSection *sec) {
    IrList stmts = {0};
    check_statements(C, sec, f, &stmts);
    f->body = stmts;
}

static IrNode *narrowing_stmt(Checker *C, const PyNode *n, Scope *scope);
static void check_mutate_and_read(Checker *C, IrNode *s, const PyNode *node);

MD_NOINLINE static IrNode *guarded_stmt(Checker *C, const PyNode *n, Scope *scope) {
    IrNode *volatile s = NULL;
    MdTry frame;
    MD_TRY(C->errors, frame) {
        s = narrowing_stmt(C, n, scope);
        if (s) check_mutate_and_read(C, s, n);
        md_try_end(C->errors, &frame);
    } else {
        if (frame.error.kind == STOP_KIND) md_raise(C->errors, frame.error);
        md_errors_add(C->errors, frame.error);
        MdError stop = {0};
        stop.kind = STOP_KIND;
        md_raise(C->errors, stop);
    }
    return s;
}

#include "testing.h"

void block(Checker *C, const PyList *nodes, Scope *scope, IrList *out) {
    for (size_t i = 0; i < nodes->count; ++i) {
        if (C->testing && nodes->items[i]->kind == PY_Assert) {
            test_check(C, nodes->items[i], scope, out);
            continue;
        }
        IrNode *s = guarded_stmt(C, nodes->items[i], scope);
        if (s) md_vec_push(out, s);
    }
}

static IrNode *stmt(Checker *C, const PyNode *n, Scope *scope);

/* A statement, keeping `x is not None` narrowing sound: assigning `x` forgets it, a loop forgets what its body
 * assigns (the next round may see the new value), and what a loop, `try` or `match` learns inside stays inside. */
MD_NOINLINE static IrNode *narrowing_stmt(Checker *C, const PyNode *n, Scope *scope) {
    if (n->kind == PY_For || n->kind == PY_While) {
        MdMap names = {0};
        assigned_names(n, &names);
        forget_narrowing(C, &names);
        md_map_free(&names);
    }
    if (n->kind == PY_For || n->kind == PY_While || n->kind == PY_Try || n->kind == PY_Match) {
        push_narrowing(C, NULL);
        IrNode *volatile s = NULL;
        TRY_FINALLY(C, s = stmt(C, n, scope), pop_narrowing(C));
        return s;
    }
    IrNode *s = stmt(C, n, scope);
    if (n->kind == PY_Assign || n->kind == PY_AnnAssign || n->kind == PY_AugAssign) {
        MdMap names = {0};
        assigned_names(n, &names);
        forget_narrowing(C, &names);
        md_map_free(&names);
    }
    return s;
}

MD_NOINLINE static void with_narrowing(Checker *C, const MdMap *names, const PyList *body, Scope *scope, IrList *out) {
    push_narrowing(C, names);
    TRY_FINALLY(C, block(C, body, scope_new(C, scope, false), out), pop_narrowing(C));
}

static void loop_body(Checker *C, const PyList *body, Scope *scope, IrList *out) {
    block(C, body, scope_new(C, scope, true), out);
}

IrNode *cond_expr(Checker *C, const PyNode *node, Scope *scope, int ln) {
    IrNode *c = expr(C, node, scope, T_BOOL);
    if (!ir_teq(c->ty, T_BOOL)) {
        const char *hint = NULL;
        const char *src = unparse(C, node);
        if (ir_is_collection(c->ty) || ir_teq(c->ty, T_STR)) hint = fmt(C, "write `len(%s) > 0`", src);
        else if (c->ty->kind == TY_OPT) hint = fmt(C, "write `%s is not None`", src);
        else if (ir_is_numeric(c->ty)) hint = fmt(C, "write `%s != 0`", src);
        cerr(C, ln, hint, node, "a condition must be a bool, not %s", c->ty->text);
    }
    return c;
}

static IrNode *declare_var(Checker *C, const char *name, const IrType *t, const PyNode *value_node, Scope *scope,
                           int ln, const PyNode *n) {
    if (scope_lookup(scope, name)) {
        if (t) cerr(C, ln, "assign without the type annotation", n, "`%s` is already defined", name);
        IrNode *target = place_name(C, name, scope, ln, NULL);
        IrNode *a = ir_node(C->A, IR_ASSIGN, ln, NULL);
        a->target = target;
        a->value = value_expr(C, value_node, scope, target->ty, ln);
        return a;
    }
    if (md_map_has(&C->m->consts, name) || md_map_has(&C->m->funcs, name) || md_map_has(&C->m->classes, name))
        cerr(C, ln, NULL, n, "`%s` is already the name of a constant, function or type", name);
    if (!fullmatch_ident(name, 1)) cerr(C, ln, NULL, n, "variable names are lowercase: `%s`", name);
    IrNode *v = value_expr(C, value_node, scope, t, ln);
    if (!t) {
        t = v->ty;
        if (ir_teq(t, T_NONE)) cerr(C, ln, NULL, n, "`%s = None` needs a type: `%s: T | None = None`", name, name);
        if (ir_has_unknown(t))
            cerr(C, ln, fmt(C, "e.g. `%s: list[int] = []`", name), n, "can't tell the type of `%s`; annotate it", name);
    }
    IrNode *decl = ir_node(C->A, IR_VARDECL, ln, NULL);
    decl->name = name;
    decl->vtype = t;
    decl->value = v;
    scope_set(C, scope, name, t, "local", decl, false);
    return decl;
}

/* An expression whose value is stored: checks the no-sharing rule for collections. */
IrNode *value_expr(Checker *C, const PyNode *node, Scope *scope, const IrType *expected, int ln) {
    IrNode *v = expr(C, node, scope, expected);
    bool handed_over = ptr_has(&C->handed_over, node) && v->k == IR_NAME && strcmp(v->kind, "local") == 0;
    if (ir_is_collection(v->ty) && is_place(v) && !handed_over) {
        const char *src = unparse(C, node);
        cerr_code(C, MD_DIAG_SHARING, ln, fmt(C, "write copy(%s) to store a copy", src), node,
             "`%s` is a %s; storing it here would share it", src, v->ty->text);
    }
    if (node->kind == PY_Name && strcmp(node->u.Name.id, "self") == 0)
        cerr(C, ln, NULL, node, "`self` can't be stored or passed");
    return expected ? coerce(C, v, expected, ln, node) : v;
}

static void loop_var(Checker *C, const char *nm, Scope *scope, int ln, const PyNode *node) {
    if (scope_lookup(scope, nm))
        cerr(C, ln,
             fmt(C, "use a new name (`for %s_i in ...`) and write `%s = %s_i` in the loop if you need the last value "
                    "after it", nm, nm, nm),
             node, "loop variable `%s` is already a variable here", nm);
}

static bool const_int(const IrNode *e, int64_t *out) {
    if (e->k == IR_CONST && e->cv == CV_INT) {
        *out = e->i;
        return true;
    }
    return false;
}

static IrNode *for_stmt(Checker *C, const PyNode *n, Scope *scope, int ln) {
    if (n->u.For.orelse.count) cerr(C, ln, NULL, n, "`for ... else` is not supported");
    const PyNode *it = n->u.For.iter;
    const PyNode *target = n->u.For.target;
    Scope *inner = scope_new(C, scope, true);
    if (it->kind == PY_Call && it->u.Call.func->kind == PY_Name && strcmp(it->u.Call.func->u.Name.id, "range") == 0) {
        if (target->kind != PY_Name) cerr(C, ln, NULL, n, "`for i in range(...)` needs one loop variable");
        IrList args = {0};
        for (size_t i = 0; i < it->u.Call.args.count; ++i)
            md_vec_push(&args, coerce_int(C, expr(C, it->u.Call.args.items[i], scope, NULL), ln, it->u.Call.args.items[i]));
        if (args.count < 1 || args.count > 3) cerr(C, ln, NULL, it, "range takes 1 to 3 arguments");
        IrNode *f = ir_node(C->A, IR_FORRANGE, ln, NULL);
        f->start = args.count > 1 ? args.items[0] : ir_const_int(C->A, ln, 0);
        f->stop = args.count > 1 ? args.items[1] : args.items[0];
        f->step = args.count == 3 ? args.items[2] : ir_const_int(C->A, ln, 1);
        f->has_step_const = const_int(f->step, &f->step_const);
        if (f->has_step_const && f->step_const == 0) cerr(C, ln, NULL, it, "range step can't be 0");
        loop_var(C, target->u.Name.id, scope, ln, n);
        scope_set(C, inner, target->u.Name.id, T_INT, "local", NULL, false);
        f->var = target->u.Name.id;
        block(C, &n->u.For.body, inner, &f->body);
        return f;
    }
    if (it->kind == PY_Call && it->u.Call.func->kind == PY_Attribute && !it->u.Call.args.count) {
        const char *attr = it->u.Call.func->u.Attribute.attr;
        if (strcmp(attr, "items") == 0 || strcmp(attr, "keys") == 0 || strcmp(attr, "values") == 0) {
            IrNode *d = expr(C, it->u.Call.func->u.Attribute.value, scope, NULL);
            if (d->ty->kind != TY_DICT) cerr(C, ln, NULL, it, "`.%s()` is for dicts", attr);
            IrNode *f = ir_node(C->A, IR_FOREACH, ln, NULL);
            f->kind = attr;
            if (strcmp(attr, "items") == 0) {
                bool ok = target->kind == PY_Tuple && target->u.List.elts.count == 2 &&
                          target->u.List.elts.items[0]->kind == PY_Name && target->u.List.elts.items[1]->kind == PY_Name;
                if (!ok) cerr(C, ln, NULL, n, "write `for key, value in d.items():`");
                md_vec_push(&f->vars, target->u.List.elts.items[0]->u.Name.id);
                md_vec_push(&f->vars, target->u.List.elts.items[1]->u.Name.id);
                md_vec_push(&f->var_types, d->ty->elem);
                md_vec_push(&f->var_types, d->ty->value);
            } else {
                if (target->kind != PY_Name) cerr(C, ln, NULL, n, "one loop variable");
                md_vec_push(&f->vars, target->u.Name.id);
                md_vec_push(&f->var_types, strcmp(attr, "keys") == 0 ? d->ty->elem : d->ty->value);
            }
            for (size_t i = 0; i < f->vars.count; ++i) {
                loop_var(C, f->vars.items[i], scope, ln, n);
                scope_set(C, inner, f->vars.items[i], f->var_types.items[i], "local", NULL, false);
            }
            f->iter = d;
            block(C, &n->u.For.body, inner, &f->body);
            return f;
        }
    }
    IrNode *coll = expr(C, it, scope, NULL);
    if (target->kind == PY_Tuple || target->kind == PY_List) {
        if (!(coll->ty->kind == TY_LIST && ir_is_tuple(coll->ty->elem)))
            cerr(C, ln, NULL, n, "`for a, b in ...` needs a list of tuples or `d.items()`, not %s", coll->ty->text);
        const char *temp = fresh_temp(C, scope);
        scope_set(C, inner, temp, coll->ty->elem, "local", NULL, false);
        IrNode *item = ir_node(C->A, IR_NAME, ln, coll->ty->elem);
        item->id = temp;
        item->kind = "local";
        IrNode *un = unpack(C, target, item, inner, ln, n, false, temp);
        IrNode *f = ir_node(C->A, IR_FOREACH, ln, NULL);
        md_vec_push(&f->vars, temp);
        f->iter = coll;
        f->kind = "list";
        md_vec_push(&f->body, un);
        block(C, &n->u.For.body, inner, &f->body);
        md_vec_push(&f->var_types, coll->ty->elem);
        for (size_t i = 0; i < un->names.count; ++i) md_vec_push(&f->unpack, un->names.items[i]);
        return f;
    }
    if (target->kind != PY_Name) cerr(C, ln, NULL, n, "one loop variable, or `for a, b in pairs:`");
    const char *kind;
    const IrType *t;
    if (coll->ty->kind == TY_LIST) kind = "list", t = coll->ty->elem;
    else if (ir_teq(coll->ty, T_STR)) kind = "str", t = T_STR;
    else if (coll->ty->kind == TY_DICT) kind = "keys", t = coll->ty->elem;
    else if (coll->ty->kind == TY_SET)
        cerr_code(C, MD_DIAG_ITERATE_SET, ln, fmt(C, "loop over `sorted(%s)`", unparse(C, it)), it, "a set has no order to loop in");
    else
        cerr(C, ln, "loop over a list, str, dict, or range(...)", it, "can't loop over %s", coll->ty->text);
    loop_var(C, target->u.Name.id, scope, ln, n);
    scope_set(C, inner, target->u.Name.id, t, "local", NULL, false);
    IrNode *f = ir_node(C->A, IR_FOREACH, ln, NULL);
    md_vec_push(&f->vars, target->u.Name.id);
    f->iter = coll;
    f->kind = kind;
    block(C, &n->u.For.body, inner, &f->body);
    md_vec_push(&f->var_types, t);
    return f;
}

static IrNode *match_stmt(Checker *C, const PyNode *n, Scope *scope, int ln) {
    IrNode *subj = expr(C, n->u.Match.subject, scope, NULL);
    if (!(subj->ty->kind == TY_NAMED && md_map_has(&C->m->enums, subj->ty->name)))
        cerr(C, ln, "use if/elif for other values", n, "`match` works on enums; this is %s", subj->ty->text);
    IrEnum *en = md_map_get(&C->m->enums, subj->ty->name);
    IrStrs members = {0};
    for (size_t i = 0; i < en->members.count; ++i) md_vec_push(&members, en->members.items[i].name);
    IrNode *out = ir_node(C->A, IR_MATCH, ln, NULL);
    out->subject = subj;
    out->enum_ = en->name;
    MdMap seen = {0};
    bool has_default = false;
    for (size_t k = 0; k < n->u.Match.cases.count; ++k) {
        const PyNode *c = n->u.Match.cases.items[k];
        const PyNode *p = c->u.match_case.pattern;
        int cl = line_of(C, p);
        if (c->u.match_case.guard) cerr(C, cl, NULL, p, "`case ... if` guards are not supported");
        IrStrs names = {0};
        const PyNode *const *pats = p->kind == PY_MatchOr ? (const PyNode *const *)p->u.MatchOr.patterns.items : &p;
        size_t npats = p->kind == PY_MatchOr ? p->u.MatchOr.patterns.count : 1;
        for (size_t i = 0; i < npats; ++i) {
            const PyNode *q = pats[i];
            if (q->kind == PY_MatchAs && !q->u.MatchAs.pattern && !q->u.MatchAs.name) {
                has_default = true;
                md_vec_push(&names, NULL);
            } else if (q->kind == PY_MatchValue && q->u.MatchValue.value->kind == PY_Attribute &&
                       q->u.MatchValue.value->u.Attribute.value->kind == PY_Name &&
                       strcmp(q->u.MatchValue.value->u.Attribute.value->u.Name.id, en->name) == 0) {
                const char *attr = q->u.MatchValue.value->u.Attribute.attr;
                bool known = false;
                for (size_t j = 0; j < members.count; ++j) known = known || strcmp(members.items[j], attr) == 0;
                if (!known)
                    cerr(C, cl, did_you_mean_strs(C, attr, &members), q, "%s has no member `%s`", en->name, attr);
                if (set_has(&seen, attr)) cerr(C, cl, NULL, q, "`%s.%s` is matched twice", en->name, attr);
                set_add(&seen, attr);
                md_vec_push(&names, attr);
            } else {
                cerr(C, cl, NULL, q, "case patterns are `%s.MEMBER` or `_`", en->name);
            }
        }
        IrList *body = md_alloc(C->A, sizeof *body);
        memset(body, 0, sizeof *body);
        block(C, &c->u.match_case.body, scope_new(C, scope, false), body);
        for (size_t i = 0; i < names.count; ++i) {
            IrCase cs = {names.items[i], body};
            md_vec_push(&out->cases, cs);
        }
    }
    MdBuf missing = {0};
    size_t nmissing = 0;
    for (size_t i = 0; i < members.count; ++i)
        if (!set_has(&seen, members.items[i]))
            md_buf_printf(&missing, "%s%s.%s", nmissing++ ? ", " : "", en->name, members.items[i]);
    if (nmissing && !has_default) {
        const char *list = md_buf_take(&missing, C->A);
        md_buf_free(&missing);
        cerr(C, ln, "add the cases or a `case _:`", n, "`match` doesn't cover %s", list);
    }
    md_buf_free(&missing);
    md_map_free(&seen);
    return out;
}

static bool contains_kind(const PyList *body, PyKind kinds[3], const PyNode **found) {
    for (size_t i = 0; i < body->count; ++i) {
        PyNodeVec all = {0};
        py_walk(body->items[i], &all);
        for (size_t j = 0; j < all.count; ++j)
            if (all.items[j]->kind == kinds[0] || all.items[j]->kind == kinds[1] || all.items[j]->kind == kinds[2]) {
                *found = all.items[j];
                md_vec_free(&all);
                return true;
            }
        md_vec_free(&all);
    }
    return false;
}

/* The value a `return` gives; the names handed over to a returned tuple count for this value only. */
MD_NOINLINE static IrNode *returned_value(Checker *C, const PyNode *value, Scope *scope, const IrType *ret) {
    IrNode *volatile v = NULL;
    TRY_FINALLY(C, v = expr(C, value, scope, ret), C->handed_over.count = 0);
    return v;
}

static IrNode *stmt(Checker *C, const PyNode *n, Scope *scope) {
    int ln = line_of(C, n);
    switch (n->kind) {
    case PY_Pass: return NULL;
    case PY_AnnAssign: {
        const PyNode *target = n->u.AnnAssign.target;
        if (target->kind != PY_Name) cerr(C, ln, NULL, n, "annotated assignment needs a plain name");
        IrStrs tps = {0};
        if (C->cls) for (size_t i = 0; i < C->cls->tparams.count; ++i) md_vec_push(&tps, C->cls->tparams.items[i]);
        if (C->fn) for (size_t i = 0; i < C->fn->tparams.count; ++i) md_vec_push(&tps, C->fn->tparams.items[i]);
        const IrType *t = type_of(C, n->u.AnnAssign.annotation, ln, &tps);
        if (!n->u.AnnAssign.value)
            cerr(C, ln, NULL, n, "`%s` needs a value: `%s: %s = ...`", target->u.Name.id, target->u.Name.id, t->text);
        return declare_var(C, target->u.Name.id, t, n->u.AnnAssign.value, scope, ln, n);
    }
    case PY_Assign: {
        const PyList *targets = &n->u.Assign.targets;
        if (targets->count == 1 && (targets->items[0]->kind == PY_Tuple || targets->items[0]->kind == PY_List)) {
            IrNode *v = expr(C, n->u.Assign.value, scope, NULL);
            return unpack(C, targets->items[0], v, scope, ln, n, is_place(v), NULL);
        }
        if (targets->count != 1) cerr(C, ln, NULL, n, "assign one target at a time (`a = 1` then `b = 2`)");
        const PyNode *t = targets->items[0];
        if (t->kind == PY_Name && !scope_lookup(scope, t->u.Name.id))
            return declare_var(C, t->u.Name.id, NULL, n->u.Assign.value, scope, ln, n);
        IrNode *target = place(C, t, scope, ln);
        IrNode *a = ir_node(C->A, IR_ASSIGN, ln, NULL);
        a->target = target;
        a->value = value_expr(C, n->u.Assign.value, scope, target->ty, ln);
        return a;
    }
    case PY_AugAssign: {
        IrNode *target = place(C, n->u.AugAssign.target, scope, ln);
        if (target->ty->kind == TY_SET)
            cerr(C, ln, "`s.update(t)` adds every item of t; or `s = s - t`, `s = s & t`", n,
                 "write set updates as method calls");
        const char *op = NULL;
        switch (n->u.AugAssign.op) {
        case PY_Add: op = "+"; break;
        case PY_Sub: op = "-"; break;
        case PY_Mult: op = "*"; break;
        case PY_Div: op = "/"; break;
        case PY_FloorDiv: op = "//"; break;
        case PY_Mod: op = "%"; break;
        case PY_Pow: op = "**"; break;
        default: cerr(C, ln, NULL, n, "unsupported operator");
        }
        IrNode *value = expr(C, n->u.AugAssign.value, scope, NULL);
        const IrType *res = binop_type(C, op, target->ty, value->ty, ln, n);
        if (!ir_teq(res, target->ty) && !(ir_teq(target->ty, T_FLOAT) && ir_teq(res, T_INT)))
            cerr(C, ln, NULL, n, "`%s=` would change `%s` from %s to %s", op, unparse(C, n->u.AugAssign.target),
                 target->ty->text, res->text);
        IrNode *a = ir_node(C->A, IR_AUGASSIGN, ln, NULL);
        a->target = target;
        a->op = op;
        a->value = coerce(C, value, ir_teq(target->ty, T_FLOAT) ? T_FLOAT : value->ty, ln, NULL);
        return a;
    }
    case PY_Expr: {
        const PyNode *v = n->u.Expr.value;
        if (v->kind == PY_Constant && v->u.Constant.kind == PY_C_STR) return NULL;   /* a docstring / comment string */
        IrNode *e = expr(C, v, scope, NULL);
        if (!(e->k == IR_CALL || e->k == IR_METHODCALL || e->k == IR_STATICCALL || e->k == IR_SUPERCALL ||
              e->k == IR_BUILTIN || e->k == IR_BUILTINMETHOD || e->k == IR_CALLVALUE))
            cerr(C, ln, "assign it or remove it", n, "`%s` does nothing", unparse(C, v));
        IrNode *s = ir_node(C->A, IR_EXPRSTMT, ln, NULL);
        s->expr = e;
        return s;
    }
    case PY_If: {
        IrNode *cond = cond_expr(C, n->u.If.test, scope, ln);
        MdMap narrow = {0}, narrow_else = {0};
        narrowing(cond, &narrow, &narrow_else);
        IrNode *s = ir_node(C->A, IR_IF, ln, NULL);
        s->cond = cond;
        with_narrowing(C, &narrow, &n->u.If.body, scope, &s->then);
        with_narrowing(C, &narrow_else, &n->u.If.orelse, scope, &s->orelse);
        if (narrow_else.live && always_exits(&s->then))
            md_map_each(&narrow_else, e) set_add(narrow_top(C), e->key);   /* `if x is None: return` narrows what follows */
        return s;
    }
    case PY_While: {
        if (n->u.While.orelse.count) cerr(C, ln, NULL, n, "`while ... else` is not supported");
        IrNode *cond = cond_expr(C, n->u.While.test, scope, ln);
        MdMap narrow = {0}, narrow_else = {0};
        narrowing(cond, &narrow, &narrow_else);
        md_map_each(&narrow, e) set_add(narrow_top(C), e->key);           /* `while x is not None:` narrows the body */
        IrNode *s = ir_node(C->A, IR_WHILE, ln, NULL);
        s->cond = cond;
        loop_body(C, &n->u.While.body, scope, &s->body);
        return s;
    }
    case PY_For: return for_stmt(C, n, scope, ln);
    case PY_Break: return ir_node(C->A, IR_BREAK, ln, NULL);
    case PY_Continue: return ir_node(C->A, IR_CONTINUE, ln, NULL);
    case PY_Return: {
        const PyNode *value = n->u.Return.value;
        IrNode *r = ir_node(C->A, IR_RETURN, ln, NULL);
        if (C->testing) cerr(C, ln, "use `if` around the later checks", n, "a test can't return: the checks after it would not run");
        if (!C->fn || strcmp(C->fn->name, "<main>") == 0) {
            if (value) cerr(C, ln, NULL, n, "`## Main` can't return a value");
            return r;
        }
        const IrType *ret = C->fn->ret;
        if (!value) {
            if (!ir_teq(ret, T_NONE)) cerr(C, ln, NULL, n, "`%s` must return %s", C->fn->name, a_type(C, ret));
            return r;
        }
        if (ir_teq(ret, T_NONE)) cerr(C, ln, NULL, n, "`%s` returns nothing; add `-> type` to its signature", C->fn->name);
        if (value->kind == PY_Name && strcmp(value->u.Name.id, "self") == 0)
            cerr(C, ln, "return a new object or a value derived from self", n, "`self` can't be returned");
        if (value->kind == PY_Tuple) {
            /* `return dist, previous`: the function ends, so its own lists and dicts can go into the tuple */
            const PyList *elts = &value->u.List.elts;
            C->handed_over.count = 0;
            for (size_t i = 0; i < elts->count; ++i) {
                if (elts->items[i]->kind != PY_Name) continue;
                size_t same = 0;
                for (size_t j = 0; j < elts->count; ++j)
                    if (elts->items[j]->kind == PY_Name && strcmp(elts->items[j]->u.Name.id, elts->items[i]->u.Name.id) == 0)
                        ++same;
                if (same == 1) ptr_add(&C->handed_over, elts->items[i]);
            }
        }
        IrNode *v = returned_value(C, value, scope, ret);
        if (ir_is_collection(v->ty) && is_place(v) && !(v->k == IR_NAME && strcmp(v->kind, "local") == 0)) {
            const char *src = unparse(C, value);
            cerr(C, ln, fmt(C, "return copy(%s)", src), n, "returning `%s` would share it with the caller", src);
        }
        r->value = coerce(C, v, ret, ln, n);
        return r;
    }
    case PY_Assert: {
        IrNode *s = ir_node(C->A, IR_ASSERT, ln, NULL);
        s->cond = cond_expr(C, n->u.Assert.test, scope, ln);
        s->msg = n->u.Assert.msg ? expr(C, n->u.Assert.msg, scope, NULL) : NULL;
        if (s->msg && !ir_teq(s->msg->ty, T_STR)) cerr(C, ln, NULL, n, "the assert message must be a str");
        return s;
    }
    case PY_Raise: {
        const PyNode *ex = n->u.Raise.exc;
        if (!(ex && ex->kind == PY_Call && ex->u.Call.func->kind == PY_Name &&
              strcmp(ex->u.Call.func->u.Name.id, "Error") == 0 && ex->u.Call.args.count == 1))
            cerr(C, ln, NULL, n, "raise errors as `raise Error(\"message\")`");
        IrNode *msg = expr(C, ex->u.Call.args.items[0], scope, NULL);
        if (!ir_teq(msg->ty, T_STR)) cerr(C, ln, NULL, n, "the error message must be a str");
        if (C->try_depth == 0 && C->fn) set_add(&C->raises, cur_key(C));
        IrNode *s = ir_node(C->A, IR_RAISE, ln, NULL);
        s->msg = msg;
        return s;
    }
    case PY_Try: {
        if (n->u.Try.orelse.count || n->u.Try.finalbody.count || n->u.Try.handlers.count != 1)
            cerr(C, ln, NULL, n, "write `try:` with exactly one `except Error as e:` (no else/finally)");
        const PyNode *h = n->u.Try.handlers.items[0];
        const PyNode *ht = h->u.ExceptHandler.type;
        if (!(ht && ht->kind == PY_Name && strcmp(ht->u.Name.id, "Error") == 0))
            cerr(C, line_of(C, h), NULL, h, "catch errors with `except Error as e:`");
        PyKind kinds[3] = {PY_Return, PY_Break, PY_Continue};
        const PyNode *sub = NULL;
        if (contains_kind(&n->u.Try.body, kinds, &sub))
            cerr(C, line_of(C, sub), "set a variable in the try block and act on it after", sub,
                 "`%s` inside `try` is not supported",
                 sub->kind == PY_Return ? "return" : sub->kind == PY_Break ? "break" : "continue");
        IrNode *s = ir_node(C->A, IR_TRY, ln, NULL);
        C->try_depth += 1;
        block(C, &n->u.Try.body, scope_new(C, scope, false), &s->body);
        C->try_depth -= 1;
        Scope *hs = scope_new(C, scope, false);
        if (h->u.ExceptHandler.name) scope_set(C, hs, h->u.ExceptHandler.name, T_ERROR, "error", NULL, false);
        s->var = h->u.ExceptHandler.name;
        block(C, &h->u.ExceptHandler.body, hs, &s->handler);
        return s;
    }
    case PY_Match: return match_stmt(C, n, scope, ln);
    case PY_FunctionDef: case PY_ClassDef:
        cerr(C, ln, "define it in its own section", n, "nested definitions are not supported");
    case PY_Import: case PY_ImportFrom:
        cerr(C, ln, "everything defined in the spec is visible", n, "imports are not needed in algodown blocks");
    case PY_With: cerr(C, ln, NULL, n, "`with` is not supported");
    case PY_Global: cerr(C, ln, NULL, n, "`global` is not supported");
    case PY_Nonlocal: cerr(C, ln, NULL, n, "`nonlocal` is not supported");
    case PY_Delete: cerr(C, ln, NULL, n, "`delete` is not supported");
    default: break;
    }
    const char *src = unparse(C, n);
    cerr(C, ln, NULL, n, "unsupported statement `%.*s`", (int)utf8_prefix(src, 60), src);
}

/* ------------------------------------------------------------------------------------------------ places */

const char *fresh_temp(Checker *C, Scope *scope) {
    C->temps += 1;
    const char *name = fmt(C, "_t%d", C->temps);
    while (scope_lookup(scope, name)) {
        C->temps += 1;
        name = fmt(C, "_t%d", C->temps);
    }
    return name;
}

/* `a, b = value` (and the names of `for a, b in pairs:`). */
IrNode *unpack(Checker *C, const PyNode *target, IrNode *v, Scope *scope, int ln, const PyNode *n, bool from_place,
               const char *temp) {
    const PyList *elts = &target->u.List.elts;
    for (size_t i = 0; i < elts->count; ++i)
        if (elts->items[i]->kind != PY_Name) cerr(C, ln, NULL, target, "unpack into plain names: `a, b = ...`");
    IrNode *out = ir_node(C->A, IR_UNPACK, ln, NULL);
    for (size_t i = 0; i < elts->count; ++i) {
        for (size_t j = 0; j < i; ++j)
            if (strcmp(elts->items[i]->u.Name.id, elts->items[j]->u.Name.id) == 0)
                cerr(C, ln, NULL, target, "a name appears twice on the left");
        md_vec_push(&out->names, elts->items[i]->u.Name.id);
    }
    if (!ir_is_tuple(v->ty)) cerr(C, ln, "only tuples unpack: `a, b = pair`", n, "can't unpack %s", v->ty->text);
    if (v->ty->nargs != out->names.count)
        cerr(C, ln, NULL, n, "%s has %zu items, not %zu", v->ty->text, v->ty->nargs, out->names.count);
    if (from_place)
        for (size_t i = 0; i < v->ty->nargs; ++i)
            if (ir_is_collection(v->ty->args[i]))
                cerr(C, ln, "read items one by one with copy: `a = copy(t[0])`", n,
                     "unpacking would share the lists or dicts in this tuple");
    if (!temp) {
        temp = fresh_temp(C, scope);
        IrNode *tdecl = ir_node(C->A, IR_VARDECL, ln, NULL);
        tdecl->name = temp;
        tdecl->vtype = v->ty;
        tdecl->value = v;
        scope_set(C, scope, temp, v->ty, "local", tdecl, false);
        md_vec_push(&out->lowered, tdecl);
    }
    for (size_t i = 0; i < out->names.count; ++i) {
        const char *nm = out->names.items[i];
        const IrType *et = v->ty->args[i];
        IrNode *holder = ir_node(C->A, IR_NAME, ln, v->ty);
        holder->id = temp;
        holder->kind = "local";
        IrNode *get = ir_node(C->A, IR_FIELDGET, ln, et);
        get->obj = holder;
        get->name = fmt(C, "v%zu", i);
        get->owner = v->ty->name;
        if (!scope_lookup(scope, nm)) {
            if (md_map_has(&C->m->consts, nm) || md_map_has(&C->m->funcs, nm) || md_map_has(&C->m->classes, nm))
                cerr(C, ln, NULL, target, "`%s` is already the name of a constant, function or type", nm);
            if (!fullmatch_ident(nm, 1)) cerr(C, ln, NULL, target, "variable names are lowercase: `%s`", nm);
            IrNode *d = ir_node(C->A, IR_VARDECL, ln, NULL);
            d->name = nm;
            d->vtype = et;
            d->value = get;
            scope_set(C, scope, nm, et, "local", d, false);
            md_vec_push(&out->lowered, d);
        } else {
            IrNode *pl = place_name(C, nm, scope, ln, NULL);
            if (!assignable(C, et, pl->ty)) cerr(C, ln, NULL, target, "`%s` is %s; item %zu is %s", nm, pl->ty->text, i, et->text);
            IrNode *a = ir_node(C->A, IR_ASSIGN, ln, NULL);
            a->target = pl;
            a->value = coerce(C, get, pl->ty, ln, n);
            md_vec_push(&out->lowered, a);
        }
    }
    out->value = v;
    return out;
}

static const char *base_name(IrNode *e) {
    while (e->k == IR_INDEX || e->k == IR_UNWRAP) e = e->k == IR_UNWRAP ? e->operand : e->obj;
    return e->k == IR_NAME && (strcmp(e->kind, "local") == 0 || strcmp(e->kind, "param") == 0) ? e->id : NULL;
}

static bool is_mutator(const IrNode *n) {
    static const char *const list_m[] = {"append", "pop", "insert", "clear", "extend", "reverse", "sort", "remove",
                                         "sort_by", NULL};
    static const char *const dict_m[] = {"pop", "clear", "update", "setdefault", NULL};
    static const char *const set_m[] = {"add", "remove", "discard", "clear", "update", NULL};
    const char *const *names = strcmp(n->recv, "list") == 0 ? list_m : strcmp(n->recv, "dict") == 0 ? dict_m
                               : strcmp(n->recv, "set") == 0 ? set_m : NULL;
    if (!names) return false;
    for (size_t i = 0; names[i]; ++i)
        if (strcmp(names[i], n->name) == 0) return true;
    return false;
}

/* A list or dict changed by a call can't also be read in the same statement: Python would show the changed value
 * where other languages show the earlier one (e.g. `print(xs, xs.pop())`). */
static void check_mutate_and_read(Checker *C, IrNode *s, const PyNode *node) {
    IrNode *exprs[4];
    size_t count = 0;
    IrNode *fields[] = {s->value, s->target, s->expr, s->cond, s->start, s->stop, s->step, s->iter, s->msg, s->subject};
    for (size_t i = 0; i < sizeof fields / sizeof *fields; ++i)
        if (fields[i] && count < 4) exprs[count++] = fields[i];
    if (!count) return;
    IrList nodes = {0};
    ir_walk(exprs, count, &nodes);
    MdMap mutated = {0};
    for (size_t i = 0; i < nodes.count; ++i) {
        IrNode *n = nodes.items[i];
        if (n->k == IR_BUILTINMETHOD && is_mutator(n)) {
            const char *b = base_name(n->obj);
            if (b) set_add(&mutated, b);
        }
        if (n->k == IR_CALL || n->k == IR_METHODCALL)
            for (size_t j = 0; j < n->mut_args.count; ++j) {
                const char *b = base_name(n->args.items[n->mut_args.items[j]]);
                if (b) set_add(&mutated, b);
            }
    }
    if (mutated.live) {
        MdMap reads = {0};
        for (size_t i = 0; i < nodes.count; ++i) {
            IrNode *n = nodes.items[i];
            if (n->k == IR_NAME && set_has(&mutated, n->id))
                md_map_set(&reads, n->id, (void *)((uintptr_t)md_map_get(&reads, n->id) + 1));
        }
        md_map_each(&reads, e) if ((uintptr_t)e->value > 1)
            cerr(C, line_of(C, node), fmt(C, "change `%s` in its own statement first, then use it", e->key), node,
                 "`%s` is changed and also read in this statement", e->key);
        md_map_free(&reads);
    }
    md_map_free(&mutated);
    md_vec_free(&nodes);
}

IrNode *place_name(Checker *C, const char *name, Scope *scope, int ln, const PyNode *node) {
    VarInfo *v = scope_lookup(scope, name);
    if (!v) cerr_code(C, MD_DIAG_NAME, ln, NULL, node, "unknown variable `%s`", name);
    if (strcmp(v->kind, "param") == 0) {
        if (ir_is_collection(v->type))
            cerr(C, ln, "copy it into a local variable: `items = copy(param)`", node,
                 "list/dict parameter `%s` can't be reassigned", name);
        if (C->fn) set_add(&C->fn->reassigned, name);
    }
    if (strcmp(v->kind, "self") == 0) cerr(C, ln, NULL, node, "`self` can't be reassigned");
    if (v->decl) {
        v->decl->mutable_ = true;
        ptr_add(&C->rebound, v->decl);
    }
    IrNode *n = ir_node(C->A, IR_NAME, ln, v->type);
    n->id = name;
    n->kind = v->kind;
    n->decl = v->decl;
    return n;
}

/* An assignment target: a variable, a field, or a list/dict element. */
IrNode *place(Checker *C, const PyNode *node, Scope *scope, int ln) {
    if (node->kind == PY_Name) return place_name(C, node->u.Name.id, scope, ln, node);
    if (node->kind == PY_Attribute) {
        IrNode *obj = expr(C, node->u.Attribute.value, scope, NULL);
        IrNode *fg = field_get(C, obj, node->u.Attribute.attr, ln, node);
        IrClass *owner = ir_class(C->m, fg->owner);
        if (owner && ir_is_record(owner))
            cerr(C, ln, "make a new record, or use a class", node, "records are immutable: can't change `%s`",
                 unparse(C, node));
        field_mutated(C, fg);
        mutating_use(C, obj, NULL);
        return fg;
    }
    if (node->kind == PY_Subscript) {
        if (node->u.Subscript.slice->kind == PY_Slice) cerr(C, ln, NULL, node, "slice assignment is not supported");
        IrNode *obj = expr(C, node->u.Subscript.value, scope, NULL);
        if (ir_is_tuple(obj->ty)) cerr(C, ln, "build a new tuple", node, "tuples can't be changed");
        IrNode *idx = expr(C, node->u.Subscript.slice, scope, NULL);
        if (obj->ty->kind == TY_LIST) {
            coerce_int(C, idx, ln, node->u.Subscript.slice);
            mutating_use(C, obj, node);
            IrNode *x = ir_node(C->A, IR_INDEX, ln, obj->ty->elem);
            x->obj = obj;
            x->index = idx;
            x->recv = "list";
            return x;
        }
        if (obj->ty->kind == TY_DICT) {
            coerce(C, idx, obj->ty->elem, ln, node->u.Subscript.slice);
            mutating_use(C, obj, node);
            IrNode *x = ir_node(C->A, IR_INDEX, ln, obj->ty->value);
            x->obj = obj;
            x->index = idx;
            x->recv = "dict";
            return x;
        }
        if (ir_teq(obj->ty, T_STR)) cerr(C, ln, NULL, node, "strings are immutable");
        cerr(C, ln, NULL, node, "can't assign into %s", obj->ty->text);
    }
    cerr(C, ln, NULL, node, "can't assign to `%s`", unparse(C, node));
}

/* `obj` is changed in place: allowed for locals, Mut params, fields; marks locals mutable. */
void mutating_use(Checker *C, IrNode *obj, const PyNode *node) {
    IrNode *base = obj;
    while (base->k == IR_INDEX || base->k == IR_UNWRAP) base = base->k == IR_UNWRAP ? base->operand : base->obj;
    /* `make().sort()`: nothing keeps the change, and targets that build the value twice would change another one */
    if (base->k != IR_NAME && base->k != IR_FIELDGET && ir_is_collection(obj->ty))
        cerr(C, base->line, "store it in a variable first, then change that", node,
             "only a %s in a variable or a field can be changed", obj->ty->kind == TY_LIST ? "list" : obj->ty->kind == TY_DICT ? "dict" : "set");
    if (base->k == IR_NAME) {
        if (strcmp(base->kind, "param") == 0 && ir_is_collection(base->ty) && !base->mut_param)
            cerr(C, base->line, fmt(C, "declare it `%s: Mut[%s]` to change the caller's %s", base->id, base->ty->text,
                                    base->ty->text),
                 node, "parameter `%s` is read-only", base->id);
        if (strcmp(base->kind, "const") == 0) cerr(C, base->line, NULL, node, "`%s` is a constant", base->id);
        if (strcmp(base->kind, "local") == 0 && ir_is_collection(base->ty) && base->has_decl && !base->decl)
            /* `for row in grid: row.reverse()`: Python changes grid's row, languages that copy the item wouldn't */
            cerr(C, base->line,
                 "loop over the indexes instead, `for i in range(len(xs)):`, and change `xs[i]`", node,
                 "`%s` is a loop variable: changing it wouldn't change the list it came from in every language", base->id);
        if (base->has_decl && base->decl) ((IrNode *)base->decl)->mutable_ = true;
    }
    if (base->k == IR_FIELDGET) field_mutated(C, base);
}

/* ------------------------------------------------------------------------------------------------ captures */

/* Lambdas capture by value in some languages and by reference in others; that is the same only if the variable
 * never changes, and isn't set anew each time round a loop. */
void check_captures(Checker *C) {
    CaptureChecks checks = C->capture_checks;
    memset(&C->capture_checks, 0, sizeof C->capture_checks);
    MdMap done = {0};
    for (size_t i = 0; i < checks.count; ++i) {
        CaptureCheck *c = &checks.items[i];
        const char *key = fmt(C, "%s@%d", c->name, c->line);
        if (set_has(&done, key)) continue;
        const char *msg = NULL, *hint = NULL;
        IrNode *d = c->decl;
        if (c->in_loop) {
            msg = fmt(C, "a lambda made in a loop can't use `%s`, which is set inside the loop", c->name);
            hint = fmt(C, "languages differ on which round's value it sees; make the lambda in a function that takes "
                          "`%s` as a parameter", c->name);
        } else if (strcmp(c->kind, "param") == 0 && C->fn && set_has(&C->fn->reassigned, c->name)) {
            msg = fmt(C, "`%s` changes, so a lambda can't use it", c->name);
            hint = fmt(C, "lambdas only use variables that never change; copy it first: `%s_now = %s`", c->name, c->name);
        } else if (strcmp(c->kind, "local") == 0 && d) {
            bool obj = c->type->kind == TY_NAMED && ir_class(C->m, c->type->name) &&
                       !ir_is_record(ir_class(C->m, c->type->name));
            if (obj ? ptr_has(&C->rebound, d) : d->mutable_) {
                if (ir_is_collection(c->type))
                    hint = fmt(C, "some languages give a lambda its own copy of a %s; keep it in an object, which lambdas "
                                  "share (`log.items.append(x)`), or copy it for the lambda: `%s_copy = copy(%s)`",
                               c->type->text, c->name, c->name);
                else
                    hint = fmt(C, "lambdas only use variables that never change; copy it for the lambda: `%s_now = %s`",
                               c->name, c->name);
                msg = fmt(C, "`%s` changes, so a lambda can't use it", c->name);
            }
        }
        if (msg) {
            set_add(&done, key);
            cerr_soft(C, c->line, hint, c->node, "%s", msg);
        }
    }
    md_map_free(&done);
    md_vec_free(&checks);
}
