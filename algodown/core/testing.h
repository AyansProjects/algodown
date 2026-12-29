/* Included by check_stmt.c. A test body is ordinary code whose checks also report: when one fails, the program prints
 * the values it compared, then stops with the check's number in the assertion's message. An assertion is fatal, so no
 * handler in the test can hide it. The last line of a case says how many checks ran. test_runner.h reads these lines;
 * MD_TEST_MARK (spec.h) starts each of them. */

/* `source` as statements at `line`. The snippets here are the compiler's own, so they always parse. */
static void snippet(Checker *C, const char *source, int line, Scope *scope, IrList *out) {
    PySyntaxError error = {0};
    PyNode *tree = py_parse(C->A, source, &error);
    if (!tree) cerr(C, line, NULL, NULL, "this check could not be read: %s", error.msg);
    PyNodeVec all = {0};
    py_walk(tree, &all);
    for (size_t i = 0; i < all.count; ++i) all.items[i]->lineno = 1;
    md_vec_free(&all);
    int first = C->first, column = C->code_col;
    MdCoreSection *testing = C->testing;
    C->first = line;
    C->testing = NULL;              /* its own assertions are not checks of the test */
    TRY_FINALLY(C, block(C, &tree->u.Module.body, scope, out),
                (C->first = first, C->code_col = column, C->testing = testing));
}

/* Whether a failing check can print a value of this type. */
static bool reportable(Checker *C, const IrType *t) {
    if (ir_is_tuple(t)) {
        for (size_t i = 0; i < t->nargs; ++i)
            if (!reportable(C, t->args[i])) return false;
        return true;
    }
    switch (t->kind) {
    case TY_PRIM: return !ir_teq(t, T_NONE);
    case TY_NAMED: return md_map_has(&C->m->enums, t->name);
    case TY_LIST: case TY_OPT: return reportable(C, t->elem);
    case TY_DICT: return reportable(C, t->elem) && reportable(C, t->value);
    default: return false;
    }
}

static IrNode *kept_name(Checker *C, const char *name, Scope *scope, int line) {
    PyNode *node = md_py_name(C->A, name);
    node->lineno = line - C->first + 1;
    return expr(C, node, scope, NULL);
}

/* Keeps an operand in a variable, so that it is evaluated once and can be printed. A value compared with the one in
 * `like` is kept in its unit (units.h). */
static IrNode *keep(Checker *C, IrNode **slot, IrNode *like, Scope *scope, int line, IrList *out) {
    const char *name = fresh_temp(C, scope);
    IrNode *value = *slot, *decl = ir_node(C->A, IR_VARDECL, line, NULL);
    if (ir_is_collection(value->ty) && is_place(value)) {
        IrNode *copied = ir_node(C->A, IR_COPYOF, line, value->ty);
        copied->operand = value;
        value = copied;
    }
    decl->name = name;
    decl->vtype = value->ty;
    decl->value = value;
    decl->decl = like;
    md_vec_push(out, decl);
    scope_set(C, scope, name, value->ty, "local", decl, false);
    *slot = kept_name(C, name, scope, line);
    return decl;
}

static size_t note_check(Checker *C, int line, const char *kind, const char *source, const char *op) {
    md_vec_push(&C->prog->checks, ((MdCheckInfo){(size_t)line, kind, source, op}));
    ++C->testing->assertions;
    return C->prog->checks.count;
}

/* The assertion's message: the check's number, then the author's own message. */
static PyNode *numbered_message(Checker *C, size_t number, const PyNode *check) {
    PyNode *own = check->u.Assert.msg, *mark = md_alloc(C->A, sizeof *mark);
    memset(mark, 0, sizeof *mark);
    mark->kind = PY_Constant;
    mark->lineno = check->lineno;
    mark->u.Constant.kind = PY_C_STR;
    mark->u.Constant.text = fmt(C, MD_TEST_MARK "fail %zu%s", number, own ? " " : "");
    mark->u.Constant.size = strlen(mark->u.Constant.text);
    if (own) mark = md_py_binop(C->A, mark, PY_Add, own);
    mark->lineno = check->lineno;
    return mark;
}

/* `assert raises(CALL, MESSAGE)`: CALL stops with an Error whose message is MESSAGE. */
static void raises_check(Checker *C, const PyNode *n, const PyNode *call, Scope *scope, IrList *out) {
    int line = line_of(C, n);
    const PyList *args = &call->u.Call.args;
    if (args->count != 2 || call->u.Call.keywords.count || args->items[0]->kind != PY_Call)
        cerr(C, line, "write `assert raises(f(0), \"message\")`", n, "raises() needs a call and the message it stops with");
    const char *source = fmt(C, "%s raises %s", unparse(C, args->items[0]), unparse(C, args->items[1]));
    size_t number = note_check(C, line, "raises", source, NULL);
    const char *caught = fresh_temp(C, scope), *message = fresh_temp(C, scope), *want = fresh_temp(C, scope);
    const char *error = fresh_temp(C, scope), *own = n->u.Assert.msg ? unparse(C, n->u.Assert.msg) : NULL;
    snippet(C, fmt(C,
                   "%s: str = %s\n%s = False\n%s = \"\"\n"
                   "try:\n    %s\nexcept Error as %s:\n    %s = True\n    %s = %s.message\n"
                   "if not (%s and %s == %s):\n"
                   "    print(\"" MD_TEST_MARK "expected\", repr(%s))\n"
                   "    if %s:\n        print(\"" MD_TEST_MARK "actual\", repr(%s))\n"
                   "    else:\n        print(\"" MD_TEST_MARK "actual no error\")\n"
                   "assert %s and %s == %s, \"" MD_TEST_MARK "fail %zu%s\"%s%s%s\n",
                   want, unparse(C, args->items[1]), caught, message, unparse(C, args->items[0]), error, caught, message,
                   error, caught, message, want, want, caught, message, caught, message, want, number, own ? " " : "",
                   own ? " + (" : "", own ? own : "", own ? ")" : ""),
            line, scope, out);
}

static bool call_of(const PyNode *n, const char *name) {
    return n->kind == PY_Call && n->u.Call.func->kind == PY_Name && md_equal(n->u.Call.func->u.Name.id, name);
}

/* Whether a call of `name` reaches the standard library, not a function of the document with the same name. */
static bool library_function(Checker *C, const char *name) {
    for (size_t i = 0; i < C->prog->core.count; ++i)
        if (md_map_has(&C->prog->core.items[i]->library, name)) return true;
    return false;
}

/* One `assert` of a test body. */
static void test_check(Checker *C, const PyNode *n, Scope *scope, IrList *out) {
    const PyNode *test = n->u.Assert.test;
    int line = line_of(C, n);
    if (call_of(test, "raises")) {
        raises_check(C, n, test, scope, out);
    } else {
        size_t number = note_check(C, line, "condition", unparse(C, test), NULL);
        PyNode reporting = *n;
        reporting.u.Assert.msg = numbered_message(C, number, n);
        IrNode *s = guarded_stmt(C, &reporting, scope), *cond = s->cond;
        MdCheckInfo *info = &C->prog->checks.items[number - 1];
        const char *compared = cond->k == IR_CALL ? cond->func : "";            /* as the document calls it */
        if (md_ends_with(compared, "_whole")) compared = md_strndup(C->A, compared, strlen(compared) - 6);
        IrNode *actual = NULL, *expected = NULL, *tolerance = NULL, *relative = NULL;
        if (cond->k == IR_COMPARE && reportable(C, cond->left->ty) && reportable(C, cond->right->ty)) {
            info->kind = "compare";
            info->op = cond->op;
            actual = keep(C, &cond->left, NULL, scope, line, out);
            expected = keep(C, &cond->right, actual, scope, line, out);
        } else if (cond->k == IR_CALL && cond->args.count >= 3 &&
                   (md_whole_comparison(compared) || (md_equal(cond->func, "is_close") && cond->args.count == 4 && library_function(C, "is_close")))) {
            info->kind = md_equal(compared, "checked_percent") ? "percent" : "close";
            if (call_of(test, compared) && !md_equal(compared, "is_close") && test->u.Call.args.count >= 3) {
                const PyList *args = &test->u.Call.args;            /* as the document writes it */
                bool percent = md_equal(info->kind, "percent"), match = md_equal(compared, "checked_match");
                info->source = fmt(C, match ? "%s = %s" : percent ? "%s is within %s%% of %s" : "%s = %s ± %s", unparse(C, args->items[0]),
                                   unparse(C, args->items[percent ? 2 : 1]), unparse(C, args->items[percent ? 1 : 2]));
            }
            actual = keep(C, &cond->args.items[0], NULL, scope, line, out);
            expected = keep(C, &cond->args.items[1], actual, scope, line, out);
            tolerance = keep(C, &cond->args.items[2], md_equal(info->kind, "close") ? actual : NULL, scope, line, out);
            if (cond->args.count == 4) relative = keep(C, &cond->args.items[3], NULL, scope, line, out);
        }
        if (actual) {
            keep(C, &s->cond, NULL, scope, line, out);
            IrNode *branch = ir_node(C->A, IR_IF, line, NULL);
            IrNode *failed = ir_node(C->A, IR_NOT, line, T_BOOL);
            failed->operand = s->cond;
            branch->cond = failed;
            Scope *inner = scope_new(C, scope, false);
            snippet(C, fmt(C, "print(\"" MD_TEST_MARK "expected\", repr(%s))\nprint(\"" MD_TEST_MARK "actual\", repr(%s))\n",
                           expected->name, actual->name), line, inner, &branch->then);
            if (tolerance)
                snippet(C, fmt(C, "print(\"" MD_TEST_MARK "tolerance\", repr(%s))\n", tolerance->name), line, inner, &branch->then);
            if (relative)
                snippet(C, fmt(C, "print(\"" MD_TEST_MARK "relative\", repr(%s))\n", relative->name), line, inner, &branch->then);
            md_vec_push(out, branch);
        }
        md_vec_push(out, s);
    }
    snippet(C, fmt(C, "%s += 1\n", C->ran), line, scope, out);
}

/* A test's statements between the lines that count its checks. */
static void test_begins(Checker *C, MdCoreSection *sec, Scope *scope, IrList *out) {
    C->ran = fresh_temp(C, scope);
    snippet(C, fmt(C, "%s = 0\n", C->ran), (int)sec->line, scope, out);
    C->testing = sec;
}

static void test_ends(Checker *C, MdCoreSection *sec, Scope *scope, IrList *out) {
    C->testing = NULL;
    snippet(C, fmt(C, "print(\"" MD_TEST_MARK "done\", %s)\n", C->ran), (int)sec->line, scope, out);
    if (!sec->assertions && !C->errors->items.count)
        cerr(C, (int)sec->line, "add a step such as `1. Check that ...`", NULL, "this test contains no checks");
}
