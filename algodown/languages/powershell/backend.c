/* Algodown core -> Windows PowerShell 5.1 and PowerShell 7.5+: a port of the reference compiler's languages/powershell/backend.py.
 *
 * `int` is an Int64 (literals `5L`), `float` a Double, strings .NET strings (indexed by code point through the
 * runtime), lists `List[object]`, dicts `OrderedDictionary[object,object]` (insertion ordered), sets
 * `HashSet[object]`, `None` `$null`. Everything is a PowerShell class: user classes map one to one, enums are
 * PowerShell enums, and the free functions, constants and `main` are static members of `class Program`. Class
 * methods return only what `return` returns, so a list is never unrolled into the pipeline the way a function's
 * output would be. Lambdas are script blocks (`{ param($x) ... }.GetNewClosure()`), called with
 * `.InvokeReturnAsIs()`. Native code is plain PowerShell functions, called as commands. */
#include "../../core/dynamic.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const NAMES[][2] = {
    {"__add__", "opAdd"}, {"__sub__", "opSub"}, {"__mul__", "opMul"}, {"__truediv__", "opDiv"}, {"__lt__", "opLt"},
    {"__le__", "opLe"}, {"__gt__", "opGt"}, {"__ge__", "opGe"}, {"__eq__", "mdcEq"}, {"__str__", "ToString"}};

/* keywords, and names a class member must not take (it would override a .NET method by accident) */
static const char *const RESERVED[] = {
    "begin", "break", "catch", "class", "clean", "continue", "data", "define", "do", "dynamicparam", "else", "elseif",
    "end", "enum", "exit", "filter", "finally", "for", "foreach", "from", "function", "hidden", "if", "in",
    "inlinescript", "parallel", "param", "process", "return", "sequence", "static", "switch", "throw", "trap", "try",
    "until", "using", "var", "while", "workflow", "configuration", "base", "equals", "gethashcode", "gettype",
    "tostring", "memberwiseclone", "finalize", "referenceequals", "new", "program", "mdc", "mdcerror", "mdcpanic",
    "mdckeyorder", NULL};

/* PowerShell's automatic variables (names are case-insensitive) */
static const char *const AUTOMATIC[] = {
    "_", "args", "consolefilename", "enabledexperimentalfeatures", "error", "event", "eventargs", "eventsubscriber",
    "executioncontext", "false", "foreach", "home", "host", "input", "iscoreclr", "islinux", "ismacos", "iswindows",
    "lastexitcode", "matches", "myinvocation", "nestedpromptlevel", "null", "ofs", "pid", "profile",
    "psboundparameters", "pscmdlet", "pscommandpath", "psculture", "psdebugcontext", "psedition", "pshome", "psitem",
    "psscriptroot", "pssenderinfo", "psuiculture", "psversiontable", "pwd", "sender", "shellid", "stacktrace",
    "switch", "this", "true", "self_", NULL};

static const char *ps_cmp(const char *op) {
    return IS(op, "==") ? "eq" : IS(op, "!=") ? "ne" : IS(op, "<") ? "lt" : IS(op, "<=") ? "le" : IS(op, ">") ? "gt" : "ge";
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i)
        if (md_ends_with(dests->items[i], ".ps1")) md_vec_push(out, md_format(A, ". \"$PSScriptRoot/%s\"", dests->items[i]));
}

static const KitPack PACK = {"powershell", false, glue};

typedef struct {
    MdMap natives;              /* the native functions' names */
    int in_lambda;
    bool self_in_lambda;
    MdMap props;                /* properties of the class being written, lower case (a local can't share a name) */
    const char *item_var;
} Ps;

#define PS(d) ((Ps *)(d)->lang)

static const char *lower(Dyn *d, const char *s) {
    char *out = md_strdup(d->A, s);
    for (char *p = out; *p; ++p) *p = md_lower(*p);
    return out;
}

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

/* re.fullmatch(r"\$\w+", s) */
static bool simple_var(const char *s) {
    if (s[0] != '$' || !s[1]) return false;
    for (const unsigned char *p = (const unsigned char *)s + 1; *p; ++p)
        if (!(*p >= 0x80 || *p == '_' || (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')))
            return false;
    return true;
}

/* ------------------------------------------------------------------------------------------------ IR walks */

/* Does the block always end in return or raise? (PowerShell rejects a method whose end it can reach.) */
static bool ends(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    bool out = false;
    if (flat.count) {
        const IrNode *s = flat.items[flat.count - 1];
        if (s->k == IR_MATCH) {
            IrList lowered = {0};
            kit_lower_match(d->A, s, &lowered);
            out = ends(d, &lowered);
            md_vec_free(&lowered);
        } else if (s->k == IR_RETURN || s->k == IR_RAISE) {
            out = true;
        } else if (s->k == IR_IF) {
            out = s->orelse.count && ends(d, &s->then) && ends(d, &s->orelse);
        } else if (s->k == IR_TRY) {
            out = ends(d, &s->body) && ends(d, &s->handler);
        }
    }
    md_vec_free(&flat);
    return out;
}

/* Whether a Lambda or ListComp is under x (x included): any(... for n in _nodes(x)). An Unpack's children are its
 * lowered statements. */
static bool has_nested(const IrNode *x) {
    if (x->k == IR_LAMBDA || x->k == IR_LISTCOMP) return true;
    IrList kids = {0};
    if (x->k == IR_UNPACK) {
        for (size_t i = 0; i < x->lowered.count; ++i) md_vec_push(&kids, x->lowered.items[i]);
    } else {
        ir_children(x, &kids);
    }
    bool out = false;
    for (size_t i = 0; i < kids.count && !out; ++i) out = has_nested(kids.items[i]);
    md_vec_free(&kids);
    return out;
}

typedef MD_VEC(const char *) Names;

static bool names_has(const Names *xs, const char *s) {
    for (size_t i = 0; i < xs->count; ++i)
        if (IS(xs->items[i], s)) return true;
    return false;
}

static bool is_expr(const IrNode *n) { return n->k >= IR_CONST; }

/* The outer local variables and parameters an expression reads, in order of first use. */
static void free_visit(const IrNode *n, Names *bound, Names *out) {
    if (n->k == IR_LAMBDA) {
        size_t mark = bound->count;
        for (size_t i = 0; i < n->params.count; ++i) md_vec_push(bound, n->params.items[i]->name);
        free_visit(n->lbody, bound, out);
        bound->count = mark;
    } else if (n->k == IR_LISTCOMP) {
        free_visit(n->iter, bound, out);
        size_t mark = bound->count;
        md_vec_push(bound, n->var);
        free_visit(n->elem, bound, out);
        if (n->cond) free_visit(n->cond, bound, out);
        bound->count = mark;
    } else if (n->k == IR_NAME) {
        if ((IS(n->kind, "local") || IS(n->kind, "param")) && !names_has(bound, n->id) && !names_has(out, n->id))
            md_vec_push(out, n->id);
    } else if (is_expr(n)) {
        IrList kids = {0};
        ir_children(n, &kids);
        for (size_t i = 0; i < kids.count; ++i) free_visit(kids.items[i], bound, out);
        md_vec_free(&kids);
    }
}

/* ------------------------------------------------------------------------------------------------ names */

static const char *ident(Dyn *d, const char *name) {
    return in_list(RESERVED, lower(d, name)) ? DF(d, "%s_", name) : name;
}

static const char *var(Dyn *d, const char *name) {
    const char *l = lower(d, name);
    bool clash = in_list(AUTOMATIC, l) || md_map_has(&PS(d)->props, l);
    return DF(d, "$%s%s", name, clash ? "_" : "");
}

/* A field can't have the name of a method that .NET itself calls on the object. */
static const char *prop(Dyn *d, const char *name) {
    const char *l = lower(d, name);
    return IS(l, "finalize") || IS(l, "memberwiseclone") || IS(l, "tostring") ? DF(d, "%s_", name) : name;
}

static const char *mname(Dyn *d, const char *name) {
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    return d->ops.ident(d, name);
}

static const char *self_ref_code(Dyn *d) {
    if (PS(d)->in_lambda) {
        PS(d)->self_in_lambda = true;
        return "$self_";
    }
    return "$this";
}

/* The PowerShell type of a parameter, field or return value. */
static const char *pt(Dyn *d, const IrType *ty) {
    if (ir_teq(ty, T_INT)) return "[long]";
    if (ir_teq(ty, T_FLOAT)) return "[double]";
    if (ir_teq(ty, T_STR)) return "[string]";
    if (ir_teq(ty, T_BOOL)) return "[bool]";
    if (ir_teq(ty, T_NONE)) return "[void]";
    if (ty->kind == TY_NAMED) {
        if (md_map_has(&d->m->enums, ty->name)) return DF(d, "[%s]", ty->name);
        const IrClass *c = md_map_get(&d->m->classes, ty->name);
        if (c && !ir_is_interface(c)) return DF(d, "[%s]", d->ops.ident(d, ty->name));
    }
    return "[object]";
}

static const char *const_ref(Dyn *d, const char *name) { return DF(d, "[Program]::%s", d->ops.ident(d, name)); }

/* ------------------------------------------------------------------------------------------------ calls */

static const char *rt(Dyn *d, const char *fn, const IrStrs *args) {
    return DF(d, "[Mdc]::%s(%s)", fn, kit_join(d->A, args, ", "));
}

/* A PowerShell array of IR values (the comma binds tighter than any operator, so items are atoms). */
static const char *arr(Dyn *d, IrNode *const *xs, size_t n) {
    IrStrs items = {0};
    for (size_t i = 0; i < n; ++i) md_vec_push(&items, DE(d, xs[i], A_));
    const char *s = !items.count ? "@()" : items.count == 1 ? DF(d, "@(,%s)", items.items[0])
                                         : DF(d, "@(%s)", kit_join(d->A, &items, ", "));
    md_vec_free(&items);
    return s;
}

static const char *call(Dyn *d, const char *fn, const IrStrs *args) {
    if (md_map_has(&PS(d)->natives, fn)) {   /* a PowerShell function: called as a command */
        MdBuf b = {0};
        md_buf_printf(&b, "(%s", fn);
        for (size_t i = 0; i < args->count; ++i) {
            const char *a = args->items[i];
            if (simple_var(a)) md_buf_printf(&b, " %s", a);
            else md_buf_printf(&b, " (%s)", a);
        }
        md_buf_putc(&b, ')');
        char *s = md_buf_take(&b, d->A);
        md_buf_free(&b);
        return s;
    }
    return DF(d, "[Program]::%s(%s)", fn, kit_join(d->A, args, ", "));
}

static const char *fname(Dyn *d, const char *name) {
    return md_map_has(&PS(d)->natives, name) ? name : d->ops.ident(d, name);
}

static const char *field(Dyn *d, const char *obj, const char *name) { return DF(d, "%s.%s", obj, prop(d, name)); }

static const char *mcall(Dyn *d, const char *obj, const char *meth, const IrStrs *args) {
    return DF(d, "%s.%s(%s)", obj, meth, kit_join(d->A, args, ", "));
}

static const char *new_(Dyn *d, const char *cls, const IrStrs *args) {
    return DF(d, "[%s]::new(%s)", d->ops.ident(d, cls), kit_join(d->A, args, ", "));
}

static const char *static_call(Dyn *d, const char *cls, const char *meth, const IrStrs *args) {
    return DF(d, "[%s]::%s(%s)", d->ops.ident(d, cls), meth, kit_join(d->A, args, ", "));
}

static const char *enum_member(Dyn *d, const char *enum_, const char *member) {
    return DF(d, "[%s]::%s", d->ops.ident(d, enum_), member);
}

static const char *super_call(Dyn *d, const IrNode *x) {
    const char *head = DF(d, "([%s]%s).%s", d->ops.ident(d, x->base), d->ops.self_ref_code(d), d->ops.mname(d, x->method));
    IrStrs args = dyn_exprs(d, &x->args);
    const char *s = DF(d, "%s(%s)", head, kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return s;
}

static bool returns_collection(const IrType *ty) {
    return ty->kind == TY_LIST || ty->kind == TY_DICT || ty->kind == TY_SET || ty->kind == TY_VAR || ty->kind == TY_OPT;
}

/* A lambda as a script block. One that reads outer variables is a closure; one that also holds a nested lambda
 * copies them into its own scope first (a closure only sees the scope it was made in). */
static const char *script_block(Dyn *d, const IrStrs *params, const IrNode *body_ir, const IrType *ret) {
    IrStrs names = {0};
    for (size_t i = 0; i < params->count; ++i) md_vec_push(&names, d->ops.var(d, params->items[i]));
    PS(d)->in_lambda += 1;
    bool saved = PS(d)->self_in_lambda;
    PS(d)->self_in_lambda = false;
    const char *body = D0(d, body_ir);
    bool uses_self = PS(d)->self_in_lambda;
    PS(d)->in_lambda -= 1;
    PS(d)->self_in_lambda = saved || uses_self;
    if (returns_collection(ret ? ret : body_ir->ty)) body = DF(d, ",(%s)", body);   /* a list is one value, not a stream of its items */
    Names bound = {0}, free_ = {0};
    for (size_t i = 0; i < params->count; ++i) md_vec_push(&bound, params->items[i]);
    free_visit(body_ir, &bound, &free_);
    if (has_nested(body_ir)) {
        MdBuf pre = {0};
        md_buf_put(&pre, "");
        for (size_t i = 0; i < free_.count; ++i) {
            const char *v = d->ops.var(d, free_.items[i]);
            md_buf_printf(&pre, "%s = %s; ", v, v);
        }
        if (uses_self) md_buf_put(&pre, "$self_ = $self_; ");
        body = DF(d, "%s%s", pre.data, body);
        md_buf_free(&pre);
    }
    const char *head = names.count ? DF(d, "param(%s) ", kit_join(d->A, &names, ", ")) : "";
    const char *sb = DF(d, "{ %s%s }", head, body);
    bool closure = free_.count || uses_self;
    md_vec_free(&names);
    md_vec_free(&bound);
    md_vec_free(&free_);
    return closure ? DF(d, "%s.GetNewClosure()", sb) : sb;
}

static DEx e_(Dyn *d, const IrNode *x) {
    if (x->k == IR_LAMBDA) {
        IrStrs params = {0};
        for (size_t i = 0; i < x->params.count; ++i) md_vec_push(&params, x->params.items[i]->name);
        const IrType *ret = x->ty->kind == TY_FUNC ? x->ty->elem : T_NONE;
        const char *s;
        if (x->ref) {
            IrStrs vars = {0};
            for (size_t i = 0; i < params.count; ++i) md_vec_push(&vars, d->ops.var(d, params.items[i]));
            IrNode *raw = dyn_raw(d, ret, x->line, d->ops.call(d, d->ops.fname(d, x->ref), &vars), A_);
            md_vec_free(&vars);
            s = script_block(d, &params, raw, ret);
        } else {
            s = script_block(d, &params, x->lbody, ret);
        }
        md_vec_free(&params);
        return (DEx){s, A_};
    }
    if (x->k == IR_LISTLIT) return (DEx){DF(d, "[Mdc]::list(%s)", arr(d, x->elems.items, x->elems.count)), A_};
    if (x->k == IR_SETLIT) return (DEx){DF(d, "[Mdc]::set_of(%s)", arr(d, x->elems.items, x->elems.count)), A_};
    if (x->k == IR_DICTLIT) {
        IrList flat = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            md_vec_push(&flat, x->keys.items[i]);
            md_vec_push(&flat, x->values.items[i]);
        }
        const char *s = DF(d, "[Mdc]::dict(%s)", arr(d, flat.items, flat.count));
        md_vec_free(&flat);
        return (DEx){s, A_};
    }
    if (x->k == IR_BOOLOP) {
        const char *op = IS(x->op, "and") ? d->AND : d->OR;
        IrStrs parts = {0};
        for (size_t i = 0; i < x->values.count; ++i) md_vec_push(&parts, DE(d, x->values.items[i], PREC_AND + 1));
        const char *s = kit_join(d->A, &parts, DF(d, " %s ", op));   /* -and and -or have equal precedence */
        md_vec_free(&parts);
        return (DEx){s, PREC_OR};
    }
    return dyn_base_e_(d, x);
}

static const char *call_value(Dyn *d, const char *f, const IrStrs *args) {
    return DF(d, "%s.InvokeReturnAsIs(%s)", f, kit_join(d->A, args, ", "));
}

static const char *listcomp(Dyn *d, const IrNode *x) {
    const char *src = d->ops.comp_source(d, x);
    IrStrs params = {0};
    md_vec_push(&params, x->var);
    if (x->cond) src = DF(d, "[Mdc]::keep_if(%s, %s)", src, script_block(d, &params, x->cond, T_BOOL));
    const char *s = DF(d, "[Mdc]::map(%s, %s)", src, script_block(d, &params, x->elem, NULL));
    md_vec_free(&params);
    return s;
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
    const char *v = d->ops.var(d, s->var);
    if (s->has_step_const && s->step_const != 0) {
        /* Python evaluates the bounds once, in order; a new value given to the variable lasts until the next step */
        int64_t k = s->step_const;
        const char *h = kit_range_hidden(s) ? d->ops.var(d, d->ops.fresh(d, s->var)) : v;
        if (h != v) d->loop_first = DF(d, "%s = %s", v, h);
        const char *start = D0(d, s->start), *stop = D0(d, s->stop), *init = DF(d, "%s = %s", h, start);
        if (kit_range_stores(s, s->stop)) {
            const char *t = d->ops.var(d, d->ops.fresh(d, "stop"));
            d->ops.line(d, init);
            d->ops.line(d, DF(d, "%s = %s", t, stop));
            init = "";
            stop = t;
        }
        const char *cmp = k > 0 ? "-lt" : "-gt";
        const char *inc = k == 1 ? DF(d, "%s++", h) : k == -1 ? DF(d, "%s--", h)
                        : k > 0 ? DF(d, "%s += %s", h, d->ops.lit_int(d, k)) : DF(d, "%s -= %s", h, d->ops.lit_int(d, -k));
        return DF(d, "for (%s; %s %s %s; %s) {", init, h, cmp, stop, inc);
    }
    const char *start = D0(d, s->start);
    const char *stop = D0(d, s->stop);
    return DF(d, "foreach (%s in [Mdc]::range(%s, %s, %s)) {", v, start, stop, D0(d, s->step));
}

static const char *foreach_open(Dyn *d, const IrNode *s) {
    const char *it = D0(d, s->iter);
    if (IS(s->kind, "items")) {
        PS(d)->item_var = d->ops.var(d, d->ops.fresh(d, "kv"));
        return DF(d, "foreach (%s in [Mdc]::items(%s)) {", PS(d)->item_var, it);
    }
    const char *list = DE(d, s->iter, A_);
    const char *src = IS(s->kind, "list") ? list : IS(s->kind, "str") ? DF(d, "[Mdc]::chars(%s)", it)
                    : IS(s->kind, "keys") ? DF(d, "[Mdc]::keys(%s)", it) : DF(d, "[Mdc]::values(%s)", it);
    return DF(d, "foreach (%s in %s) {", d->ops.var(d, s->vars.items[0]), src);
}

static void loop_body(Dyn *d, const IrList *body, const IrNode *s) {
    dyn_loop_first(d);
    if (s && s->k == IR_FOREACH && IS(s->kind, "items")) {
        const char *kv = PS(d)->item_var;
        d->ops.line(d, DF(d, "%s = %s.Key", d->ops.var(d, s->vars.items[0]), kv));
        d->ops.line(d, DF(d, "%s = %s.Value", d->ops.var(d, s->vars.items[1]), kv));
    }
    d->ops.block(d, body);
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
    DW(d, "}");
    DW(d, "catch {");
    kw_in(d->w);
    /* the Error itself (one raised inside a script block arrives wrapped); anything else goes on up */
    DW(d, DF(d, "%s = [Mdc]::caught($_)", s->var ? d->ops.var(d, s->var) : "$null"));
    d->ops.block(d, &s->handler);
    kw_out(d->w);
    DW(d, "}");
}

static const char *raise_(Dyn *d, const char *msg) { return DF(d, "throw [MdcError]::new(%s)", msg); }

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *obj = DE(d, target->obj, A_);
        const char *index = D0(d, target->index);
        d->ops.line(d, DF(d, "%s[%s] = %s", obj, index, D0(d, value)));
    } else if (target->k == IR_INDEX) {
        const char *obj = D0(d, target->obj);
        const char *index = D0(d, target->index);
        d->ops.line(d, RT(d, "set_at", obj, index, D0(d, value)));
    } else {
        const char *t = D0(d, target);
        d->ops.line(d, DF(d, "%s = %s", t, D0(d, value)));
    }
}

static void aug_assign(Dyn *d, const IrNode *s) {
    const IrNode *t = s->target;
    if (t->k == IR_NAME || t->k == IR_FIELDGET) {
        if (IS(s->op, "+") && t->ty->kind == TY_LIST) {
            const char *target = DE(d, t, A_);
            d->ops.line(d, DF(d, "%s.AddRange(%s)", target, D0(d, s->value)));
            return;
        }
        if (((IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*")) && (ir_teq(t->ty, T_INT) || ir_teq(t->ty, T_FLOAT))) ||
            (IS(s->op, "+") && ir_teq(t->ty, T_STR))) {
            const char *target = D0(d, t);
            d->ops.line(d, DF(d, "%s %s= %s", target, s->op, D0(d, s->value)));
            return;
        }
    }
    dyn_base_aug_assign(d, s);
}

/* ------------------------------------------------------------------------------------------------ expressions */

static bool has_control(const char *s) {
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
        if (*p < 32 || *p == 127) return true;
    return false;
}

/* Whether the UTF-8 text at p starts with one of the (UTF-8) characters in `set`; *len gets its length. */
static bool starts_with_any(const char *p, const char *const *set, size_t *len) {
    for (size_t i = 0; set[i]; ++i) {
        size_t n = strlen(set[i]);
        if (strncmp(p, set[i], n) == 0) {
            *len = n;
            return true;
        }
    }
    return false;
}

static const char *const SINGLE_QUOTES[] = {"'", "\xe2\x80\x98", "\xe2\x80\x99", "\xe2\x80\x9a", "\xe2\x80\x9b", NULL};
static const char *const DOUBLE_SPECIAL[] = {"`", "\"", "$", "\xe2\x80\x9c", "\xe2\x80\x9d", "\xe2\x80\x9e", NULL};

/* s with every character of `set` doubled (doubled) or given a backtick before it */
static const char *escape_chars(Dyn *d, const char *s, const char *const *set, bool doubled) {
    MdBuf out = {0};
    md_buf_put(&out, "");
    for (const char *p = s; *p;) {
        size_t n;
        if (starts_with_any(p, set, &n)) {
            if (doubled) {
                md_buf_printf(&out, "%.*s%.*s", (int)n, p, (int)n, p);
            } else {
                md_buf_printf(&out, "`%.*s", (int)n, p);
            }
            p += n;
        } else {
            md_buf_putc(&out, *p++);
        }
    }
    char *r = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return r;
}

static const char *lit_str(Dyn *d, const char *s) {
    if (!has_control(s)) return DF(d, "'%s'", escape_chars(d, s, SINGLE_QUOTES, true));
    MdBuf out = {0};
    md_buf_putc(&out, '"');
    for (const char *p = s; *p;) {
        size_t n;
        unsigned char c = (unsigned char)*p;
        if (starts_with_any(p, DOUBLE_SPECIAL, &n)) {
            md_buf_printf(&out, "`%.*s", (int)n, p);
            p += n;
            continue;
        }
        if (c == '\n') md_buf_put(&out, "`n");
        else if (c == '\t') md_buf_put(&out, "`t");
        else if (c == '\r') md_buf_put(&out, "`r");
        else if (c < 32 || c == 127) md_buf_printf(&out, "$([char]0x%x)", c);   /* `u{...} needs PowerShell 6+ */
        else md_buf_putc(&out, (char)c);
        ++p;
    }
    md_buf_putc(&out, '"');
    char *text = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return text;
}

static const char *lit_int(Dyn *d, int64_t v) { return v == INT64_MIN ? "[long]::MinValue" : DF(d, "%lldL", (long long)v); }

/* Windows PowerShell 5.1 reads some decimal literals one unit in the last place off (.NET Framework's
 * double.Parse gets about 1 in 800 wrong, short ones such as 505.43947 included). It reads whole numbers
 * below 2^53 and the powers of ten up to 10^22 exactly, and IEEE division and multiplication round exactly, so
 * any other literal of up to 15 digits is written as a quotient or product of those: 3.14 as (314 / 100.0).
 * The rest are read by the runtime: [Mdc]::num('1e-300'). */
static const char *lit_float(Dyn *d, double v) {
    if (isinf(v)) return v > 0 ? "[double]::PositiveInfinity" : "[double]::NegativeInfinity";
    if (isnan(v)) return "[double]::NaN";
    const char *r = kit_repr_float(d->A, v);
    if (v == 0 || (fabs(v) < 9007199254740992.0 && v == floor(v) && !strchr(r, 'e'))) return r;
    char digits[40];
    size_t n = 0;
    int exp = 0;
    bool frac = false;
    const char *p = r + (*r == '-');
    for (; *p && *p != 'e'; ++p) {
        if (*p == '.') {
            frac = true;
            continue;
        }
        if (n + 1 < sizeof digits) digits[n++] = *p;
        if (frac) --exp;
    }
    if (*p == 'e') exp += atoi(p + 1);
    digits[n] = '\0';
    const char *lead = digits;
    while (*lead == '0' && lead[1]) ++lead, --n;
    while (n > 1 && lead[n - 1] == '0') --n, ++exp;
    int k = exp < 0 ? -exp : exp;
    if (n > 15 || k > 22 || exp == 0) return DF(d, "[Mdc]::num('%s')", r);
    if (n == 1 && *lead == '1' && exp > 0) return DF(d, "%s1e%d", *r == '-' ? "-" : "", exp);
    const char *ten = k <= 15 ? DF(d, "1%.*s.0", k, "000000000000000") : DF(d, "1e%d", k);
    return DF(d, "(%s%.*s %s %s)", *r == '-' ? "-" : "", (int)n, lead, exp < 0 ? "/" : "*", ten);
}

static const char *fstring(Dyn *d, const IrNode *x) {
    MdBuf out = {0};
    md_buf_putc(&out, '"');
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            const char *lit = d->ops.lit_str(d, part->text);
            if (lit[0] == '\'') lit = DF(d, "\"%s\"", escape_chars(d, part->text, DOUBLE_SPECIAL, false));
            md_buf_printf(&out, "%.*s", (int)(strlen(lit) - 2), lit + 1);
        } else {
            const char *code = d->ops.fmt(d, part->expr, part->spec);
            if (simple_var(code)) md_buf_printf(&out, "${%s}", code + 1);
            else md_buf_printf(&out, "$(%s)", code);
        }
    }
    md_buf_putc(&out, '"');
    char *s = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return s;
}

static DEx fpow(Dyn *d, const char *a, const char *b) { return (DEx){DF(d, "[Math]::Pow(%s, %s)", a, b), A_}; }

static bool small_scalar(const IrType *t) { return ir_teq(t, T_INT) || ir_teq(t, T_FLOAT) || ir_teq(t, T_BOOL); }

static DEx cmp_op(Dyn *d, const char *op, const IrNode *left, const IrNode *right) {
    int p = PREC_CMP;
    const char *L = DE(d, left, p + 1);
    const char *R = DE(d, right, p + 1);
    if (ir_teq(left->ty, T_STR) && ir_teq(right->ty, T_STR)) {
        const char *l = D0(d, left);
        const char *r = D0(d, right);
        if (IS(op, "==") || IS(op, "!=")) {
            const char *s = DF(d, "[string]::Equals(%s, %s)", l, r);
            return IS(op, "!=") ? (DEx){DF(d, "-not %s", s), PREC_NOT} : (DEx){s, A_};
        }
        return (DEx){DF(d, "[Mdc]::text_cmp(%s, %s) -%s 0", l, r, ps_cmp(op)), p};
    }
    if (!IS(op, "==") && !IS(op, "!=") && !(small_scalar(left->ty) && small_scalar(right->ty)) &&
        left->ty->kind != TY_NAMED) {
        /* a type parameter may be a string, and -lt compares strings ignoring case */
        const char *l = D0(d, left);
        return (DEx){DF(d, "[Mdc]::cmp(%s, %s) -%s 0", l, D0(d, right), ps_cmp(op)), p};
    }
    return (DEx){DF(d, "%s -%s %s", L, ps_cmp(op), R), p};
}

static const char *op_eq(Dyn *d, const IrType *t) {
    (void)d;
    return ir_teq(t, T_STR) ? "-ceq" : "-eq";
}

static const char *op_ne(Dyn *d, const IrType *t) {
    (void)d;
    return ir_teq(t, T_STR) ? "-cne" : "-ne";
}

/* re.sub(r" (<=|>=|<|>) ", " -le ", cond) and so on */
static const char *ps_ops(Dyn *d, const char *cond) {
    MdBuf out = {0};
    md_buf_put(&out, "");
    for (const char *p = cond; *p;) {
        if (*p == ' ') {
            const char *ops[] = {"<=", ">=", "<", ">"};
            bool done = false;
            for (size_t i = 0; i < 4 && !done; ++i) {
                size_t n = strlen(ops[i]);
                if (strncmp(p + 1, ops[i], n) == 0 && p[1 + n] == ' ') {
                    md_buf_printf(&out, " -%s ", ps_cmp(ops[i]));
                    p += n + 2;
                    done = true;
                }
            }
            if (done) continue;
        }
        md_buf_putc(&out, *p++);
    }
    char *s = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return s;
}

static void rules(Dyn *d, const IrClass *c, DynRules *out) {
    dyn_base_rules(d, c, out);
    for (size_t i = 0; i < out->count; ++i) out->items[i].cond = ps_ops(d, out->items[i].cond);
}

static DEx compare(Dyn *d, const IrNode *x) {
    if (IS(x->op, "in") || IS(x->op, "not in")) {
        const IrType *rt_ = x->right->ty;
        const char *r = DE(d, x->right, A_);
        const char *v = D0(d, x->left);
        const char *s;
        if (rt_->kind == TY_DICT) s = DF(d, "%s.Contains(%s)", r, v);
        else if (rt_->kind == TY_SET) s = DF(d, "%s.Contains(%s)", r, v);
        else if (rt_->kind == TY_LIST) s = RT(d, "contains", D0(d, x->right), v);
        else s = DF(d, "%s.Contains(%s)", r, v);
        return IS(x->op, "not in") ? (DEx){DF(d, "-not %s", s), PREC_NOT} : (DEx){s, A_};
    }
    return dyn_base_compare(d, x);
}

static const char *is_none(Dyn *d, const char *v, bool negate) { return DF(d, "$null %s %s", negate ? "-ne" : "-eq", v); }
/* `c ? a : b` needs PowerShell 7; the comma keeps a list from being enumerated into the subexpression's output */
static const char *ifexp(Dyn *d, const char *c, const char *a, const char *b) {
    return DF(d, "$(if (%s) { ,(%s) } else { ,(%s) })", c, a, b);
}
static const char *dict_get(Dyn *d, const char *dict, const char *key) { return RT(d, "get_key", dict, key); }
static const char *list_get(Dyn *d, const char *xs, const char *i) { return RT(d, "at", xs, i); }
static const char *error_message(Dyn *d, const char *v) { return DF(d, "%s.Message", v); }

static const char *length(Dyn *d, const char *v, const char *kind) {
    (void)kind;
    return RT(d, "len", v);
}

static const char *print_(Dyn *d, const IrNode *x) { return RT(d, "print", arr(d, x->args.items, x->args.count)); }

static const char *to_float(Dyn *d, const char *v) { return DF(d, "[double]%s", dyn_wrap(d, v)); }

static const char *to_str(Dyn *d, const IrNode *ex) { return RT(d, "str", D0(d, ex)); }

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "float") && !ir_teq(a0->ty, T_STR) && !(a0->k == IR_CONST && (a0->cv == CV_INT || a0->cv == CV_BOOL)))
        return (DEx){DF(d, "[double]%s", DE(d, a0, A_)), PREC_NEG};
    if (IS(n, "abs")) return (DEx){DF(d, "[Math]::Abs(%s)", D0(d, a0)), A_};
    if (IS(n, "enum_name")) return (DEx){DF(d, "%s.ToString()", DE(d, a0, A_)), A_};
    if (IS(n, "enum_value")) return (DEx){DF(d, "[long]%s", DE(d, a0, A_)), PREC_NEG};
    if ((IS(n, "min") || IS(n, "max")) && a->count > 1) return (DEx){RT(d, n, arr(d, a->items, a->count)), A_};
    if (IS(n, "sorted_by")) {
        IrStrs args = dyn_exprs(d, a);
        const char *s = d->ops.rt(d, "sorted_by", &args);
        md_vec_free(&args);
        return (DEx){s, A_};
    }
    return dyn_base_builtin(d, x);
}

static DEx bmethod(Dyn *d, const IrNode *x) {
    const IrNode *o = x->obj;
    const char *n = x->name;
    const IrList *a = &x->args;
    const char *O = DE(d, o, A_);
    IrStrs args = dyn_exprs(d, a);
    const char *a0 = args.count ? args.items[0] : NULL;
    const char *J = kit_join(d->A, &args, ", ");
    DEx out;
    if (IS(n, "sort_by")) {
        out = (DEx){dyn_rt_obj(d, "sort_by", o, &args), A_};
    } else if (IS(x->recv, "str")) {
        static const char *const SIMPLE[][2] = {{"upper", "ToUpperInvariant"}, {"lower", "ToLowerInvariant"},
                                                 {"strip", "Trim"}, {"lstrip", "TrimStart"}, {"rstrip", "TrimEnd"}};
        const char *simple = NULL;
        for (size_t i = 0; i < sizeof SIMPLE / sizeof *SIMPLE; ++i)
            if (IS(SIMPLE[i][0], n)) simple = SIMPLE[i][1];
        if (simple) out = (DEx){DF(d, "%s.%s()", O, simple), A_};
        else if (IS(n, "startswith") || IS(n, "endswith"))
            out = (DEx){DF(d, "%s.%s(%s, [StringComparison]::Ordinal)", O, IS(n, "startswith") ? "StartsWith" : "EndsWith", a0), A_};
        else if (IS(n, "split") && !a->count) out = (DEx){RT(d, "str_split_ws", D0(d, o)), A_};
        else if (IS(n, "join")) {
            const char *obj = D0(d, o);
            out = (DEx){RT(d, "str_join", obj, a0), A_};
        } else out = (DEx){dyn_rt_obj(d, DF(d, "str_%s", n), o, &args), A_};
    } else if (IS(x->recv, "list")) {
        static const char *const SIMPLE[][2] = {{"append", "Add"}, {"extend", "AddRange"}, {"clear", "Clear"},
                                                 {"reverse", "Reverse"}};
        const char *simple = NULL;
        for (size_t i = 0; i < sizeof SIMPLE / sizeof *SIMPLE; ++i)
            if (IS(SIMPLE[i][0], n)) simple = SIMPLE[i][1];
        if (simple) out = (DEx){DF(d, "%s.%s(%s)", O, simple, J), A_};
        else out = (DEx){dyn_rt_obj(d, n, o, &args), A_};
    } else if (IS(x->recv, "set")) {
        static const char *const SIMPLE[][2] = {{"add", "Add"}, {"discard", "Remove"}, {"clear", "Clear"},
                                                 {"update", "UnionWith"}, {"issubset", "IsSubsetOf"},
                                                 {"issuperset", "IsSupersetOf"}};
        const char *simple = NULL;
        for (size_t i = 0; i < sizeof SIMPLE / sizeof *SIMPLE; ++i)
            if (IS(SIMPLE[i][0], n)) simple = SIMPLE[i][1];
        if (simple) out = (DEx){DF(d, "%s.%s(%s)", O, simple, J), A_};
        else if (IS(n, "isdisjoint")) out = (DEx){DF(d, "-not %s.Overlaps(%s)", O, a0), PREC_NOT};
        else if (IS(n, "remove")) out = (DEx){dyn_rt_obj(d, "set_remove", o, &args), A_};
        else out = (DEx){dyn_rt_obj(d, n, o, &args), A_};
    } else if (IS(n, "get")) {
        out = (DEx){dyn_rt_obj(d, "dict_get", o, &args), A_};
    } else if (IS(n, "keys") || IS(n, "values")) {
        out = (DEx){RT(d, n, D0(d, o)), A_};
    } else if (IS(n, "pop")) {
        out = (DEx){dyn_rt_obj(d, "dict_pop", o, &args), A_};
    } else if (IS(n, "clear")) {
        out = (DEx){DF(d, "%s.Clear()", O), A_};
    } else {
        dyn_unimplemented(d, DF(d, "dict.%s", n));
    }
    md_vec_free(&args);
    return out;
}

/* ------------------------------------------------------------------------------------------------ declarations */

static void doc(Dyn *d, const char *text) { dyn_doc(d, text, "#"); }

static const char *params(Dyn *d, const IrFunc *f, const IrFunc *root) {
    const IrParams *ps = &(root ? root : f)->params;
    IrStrs parts = {0};
    for (size_t i = 0; i < ps->count && i < f->params.count; ++i)
        md_vec_push(&parts, DF(d, "%s%s", pt(d, ps->items[i]->type), d->ops.var(d, f->params.items[i]->name)));
    const char *s = kit_join(d->A, &parts, ", ");
    md_vec_free(&parts);
    return s;
}

/* The first declaration of a method up the class chain: an override must repeat its exact signature, or
 * PowerShell adds an overload instead of overriding. */
static const IrFunc *root_decl(Dyn *d, const char *owner, const IrFunc *f) {
    const IrFunc *root = f;
    const IrClass *c = md_map_get(&d->m->classes, owner);
    while (c->base) {
        c = md_map_get(&d->m->classes, c->base->name);
        const IrFunc *g = md_map_get(&c->methods, f->name);
        if (g) root = g;
    }
    return root;
}

/* A method body; a method that returns a value must not be able to run off its end. */
static void body(Dyn *d, const IrList *stmts, const IrType *ret) {
    size_t start = d->w->lines.count;
    int level = d->w->level;
    PS(d)->self_in_lambda = false;
    d->ops.block(d, stmts);
    if (!ir_teq(ret, T_NONE) && !ends(d, stmts))
        DW(d, "throw [MdcPanic]::new(\"unreachable: the function ended without return\")");
    if (PS(d)->self_in_lambda) {
        MdBuf b = {0};
        for (int i = 0; i < level; ++i) md_buf_put(&b, d->w->unit);
        md_buf_put(&b, "$self_ = $this   # script blocks don't see $this");
        const char *line = md_buf_take(&b, d->A);
        md_buf_free(&b);
        md_vec_push(&d->w->lines, NULL);
        memmove(&d->w->lines.items[start + 1], &d->w->lines.items[start],
                (d->w->lines.count - 1 - start) * sizeof *d->w->lines.items);
        d->w->lines.items[start] = line;
    }
}

static void func(Dyn *d, const IrFunc *f, const IrClass *owner) {
    doc(d, f->doc);
    if (!owner) {
        DW(d, DF(d, "static %s %s(%s) {", pt(d, f->ret), d->ops.ident(d, f->name), params(d, f, NULL)));
    } else {
        const IrFunc *root = f->static_ ? f : root_decl(d, owner->name, f);
        const char *ret = IS(f->name, "__str__") ? "[string]" : pt(d, root->ret);
        const char *head = DF(d, "%s%s %s(%s)", f->static_ ? "static " : "", ret, d->ops.mname(d, f->name), params(d, f, root));
        if (f->abstract) {
            DW(d, DF(d, "%s {", head));
            DW(d, DF(d, "    throw [MdcPanic]::new(\"abstract method %s is not implemented\")", f->name));
            DW(d, "}");
            kw_empty(d->w);
            return;
        }
        DW(d, DF(d, "%s {", head));
    }
    kw_in(d->w);
    body(d, &f->body, f->ret);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static void set_props(Dyn *d, const IrStrs *names) {
    md_map_free(&PS(d)->props);
    PS(d)->props = (MdMap){0};
    for (size_t i = 0; i < names->count; ++i) md_map_set(&PS(d)->props, lower(d, names->items[i]), NULL);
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
    const char *name = d->ops.ident(d, c->name);
    const char *head = DF(d, "class %s%s", name, c->base ? DF(d, " : %s", d->ops.ident(d, c->base->name)) : "");
    if (c->interfaces.count) {
        IrStrs names = {0};
        for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&names, c->interfaces.items[i]->name);
        DW(d, DF(d, "# implements %s", kit_join(A, &names, ", ")));
        md_vec_free(&names);
    }
    DW(d, DF(d, "%s {", head));
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    IrStrs field_names = {0};
    for (size_t i = 0; i < fields.count; ++i) md_vec_push(&field_names, fields.items[i]->name);
    set_props(d, &field_names);
    md_vec_free(&field_names);
    kw_in(d->w);
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "%s$%s", pt(d, c->fields.items[i]->type), prop(d, c->fields.items[i]->name)));
    if (c->fields.count) kw_empty(d->w);
    IrFields order = {0};
    dyn_ctor_order(d, c->name, &order);
    IrStrs sig = {0};
    for (size_t i = 0; i < order.count; ++i)
        md_vec_push(&sig, DF(d, "%s%s", pt(d, order.items[i]->type), d->ops.var(d, order.items[i]->name)));
    const char *base = "";
    if (c->base) {
        IrFields base_order = {0};
        dyn_ctor_order(d, c->base->name, &base_order);
        IrStrs names = {0};
        for (size_t i = 0; i < base_order.count; ++i) md_vec_push(&names, d->ops.var(d, base_order.items[i]->name));
        base = DF(d, " : base(%s)", kit_join(A, &names, ", "));
        md_vec_free(&names);
        md_vec_free(&base_order);
    }
    DW(d, DF(d, "%s(%s)%s {", name, kit_join(A, &sig, ", "), base));
    md_vec_free(&sig);
    md_vec_free(&order);
    kw_in(d->w);
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "$this.%s = %s", prop(d, c->fields.items[i]->name), d->ops.var(d, c->fields.items[i]->name)));
    DynRules rs = {0};
    d->ops.rules(d, c, &rs);
    for (size_t i = 0; i < rs.count; ++i)
        DW(d, DF(d, "if (%s) { throw [MdcError]::new(%s) }", rs.items[i].cond, d->ops.lit_str(d, rs.items[i].msg)));
    md_vec_free(&rs);
    if (c->post_init) body(d, &c->post_init->body, T_NONE);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    md_map_each(&c->methods, me) func(d, me->value, c);
    if (!dyn_has_str(d, c->name)) {
        IrStrs parts = {0};
        md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s(", c->name)));
        for (size_t i = 0; i < fields.count; ++i) {
            md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s%s=", i == 0 ? "" : ", ", fields.items[i]->name)));
            md_vec_push(&parts, DF(d, "[Mdc]::repr($this.%s)", prop(d, fields.items[i]->name)));
        }
        md_vec_push(&parts, d->ops.lit_str(d, ")"));
        DW(d, "[string] ToString() {");
        DW(d, DF(d, "    return %s", kit_join(A, &parts, " + ")));
        DW(d, "}");
        kw_empty(d->w);
        md_vec_free(&parts);
    }
    if (md_map_has(&c->methods, "__eq__")) {
        DW(d, "[bool] Equals([object]$other) {");
        DW(d, DF(d, "    return $other -is [%s] -and $this.mdcEq($other)", name));
        DW(d, "}");
        kw_empty(d->w);
    } else if (ir_is_record(c)) {
        IrStrs conds = {0}, refs = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            md_vec_push(&conds, DF(d, "[Mdc]::eq($this.%s, $other.%s)", prop(d, fields.items[i]->name),
                                   prop(d, fields.items[i]->name)));
            md_vec_push(&refs, DF(d, "$this.%s", prop(d, fields.items[i]->name)));
        }
        DW(d, "[bool] Equals([object]$other) {");
        DW(d, DF(d, "    return $other -is [%s]%s", name, conds.count ? DF(d, " -and %s", kit_join(A, &conds, " -and ")) : ""));
        DW(d, "}");
        kw_empty(d->w);
        DW(d, "[int] GetHashCode() {");
        if (fields.count != 1) DW(d, DF(d, "    return [Mdc]::hash(@(%s))", kit_join(A, &refs, ", ")));
        else DW(d, DF(d, "    return [Mdc]::hash(@(,$this.%s))", prop(d, fields.items[0]->name)));
        DW(d, "}");
        kw_empty(d->w);
        md_vec_free(&conds);
        md_vec_free(&refs);
    }
    md_vec_free(&fields);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static void enum_(Dyn *d, const IrEnum *e) {
    doc(d, e->doc);
    DW(d, DF(d, "enum %s {", d->ops.ident(d, e->name)));
    kw_in(d->w);
    for (size_t i = 0; i < e->members.count; ++i)
        DW(d, DF(d, "%s = %lld", e->members.items[i].name, (long long)e->members.items[i].value));
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static void write(Dyn *d, const MdFiles *out) {
    const IrModule *m = d->m;
    DW(d, DF(d, "# %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "# Run: pwsh -NoProfile -File %s.ps1   (PowerShell 7.5+)", m->name));
    DW(d, DF(d, "#  or: powershell -NoProfile -ExecutionPolicy Bypass -File %s.ps1   (Windows PowerShell 5.1)", m->name));
    DW(d, "# The Algodown runtime follows the program, in this file: Windows PowerShell 5.1 would look for a");
    DW(d, "# separate module relative to the working directory rather than to this file.");
    /* the runtime's `using namespace` lines, which must come before any other statement */
    const char *runtime = bk_runtime(md_runtime_files, MD_RUNTIME_FILE_COUNT, "Mdc.psm1");
    const char *uses = strstr(runtime, "\nusing namespace ");
    const char *classes = uses;
    while (classes && strncmp(classes, "\nusing namespace ", 17) == 0) classes = strchr(classes + 1, '\n');
    if (!uses || !classes) dyn_unimplemented(d, "the PowerShell runtime's using lines");
    for (const char *line = uses + 1; line < classes;) {
        const char *end = strchr(line, '\n');
        DW(d, DF(d, "%.*s", (int)(end - line), line));
        line = end + 1;
    }
    kw_empty(d->w);
    md_map_each(&m->enums, ee) enum_(d, ee->value);
    IrClassVec order = {0};
    ir_class_order(m, &order);
    for (size_t i = 0; i < order.count; ++i) cls(d, order.items[i]);
    md_vec_free(&order);
    DW(d, "class Program {");
    IrStrs consts = {0};
    md_map_each(&m->consts, ce) md_vec_push(&consts, ce->key);
    set_props(d, &consts);
    md_vec_free(&consts);
    kw_in(d->w);
    md_map_each(&m->consts, ce) {
        IrConst *k = ce->value;
        const char *t = pt(d, k->type);
        const char *name = d->ops.ident(d, k->name);
        DW(d, DF(d, "static %s$%s = %s", t, name, D0(d, k->value)));
    }
    if (m->consts.live) kw_empty(d->w);
    md_map_each(&m->funcs, fe) {
        IrFunc *f = fe->value;
        if (!f->native) func(d, f, NULL);
    }
    DW(d, "static [void] main() {");
    kw_in(d->w);
    body(d, &m->main, T_NONE);
    kw_out(d->w);
    DW(d, "}");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    dyn_native_body(d, &PACK, "#");
    DW(d, "$ErrorActionPreference = 'Stop'");
    if (ir_uses_builtin(m, "arguments")) DW(d, "[Mdc]::set_args($args)");
    DW(d, "exit [Mdc]::run({ [Program]::main() })");
    kw_empty(d->w);
    /* PowerShell defines a script's classes before it runs the first statement, so the runtime can follow */
    const char *program = kw_text(d->w);
    /* With no byte order mark Windows PowerShell 5.1 reads a script in the ANSI code page, not UTF-8 */
    bk_file(out, DF(d, "%s.ps1", m->name),
            DF(d, "\xEF\xBB\xBF%s%.*s%s", program, (int)(uses + 1 - runtime), runtime, classes + 1));
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Ps *ps = md_alloc(A, sizeof(Ps));
    memset(ps, 0, sizeof *ps);
    md_map_each(&m->funcs, fe) if (((IrFunc *)fe->value)->native) md_map_set(&ps->natives, fe->key, NULL);
    d->lang = ps;
    d->NEG_FLOAT_BY_MULTIPLY = true;      /* PowerShell's `-$x` of 0.0 is 0.0 */
    d->indent_unit = "    ";
    d->comment = "#";
    d->reserved = RESERVED;
    d->self_ref = "$this";
    d->TRUE_ = "$true";
    d->FALSE_ = "$false";
    d->NONE_LIT = "$null";
    d->AND = "-and";
    d->OR = "-or";
    d->NOT = "-not ";
    d->w = kw_new(A, d->indent_unit);
    DynOps *o = &d->ops;
    o->ident = ident;
    o->var = var;
    o->mname = mname;
    o->self_ref_code = self_ref_code;
    o->const_ref = const_ref;
    o->rt = rt;
    o->call = call;
    o->fname = fname;
    o->field = field;
    o->mcall = mcall;
    o->new_ = new_;
    o->static_call = static_call;
    o->enum_member = enum_member;
    o->super_call = super_call;
    o->e_ = e_;
    o->call_value = call_value;
    o->listcomp = listcomp;
    o->close = close_;
    o->if_open = if_open;
    o->elif_open = elif_open;
    o->else_open = else_open;
    o->while_open = while_open;
    o->for_range_open = for_range_open;
    o->foreach_open = foreach_open;
    o->loop_body = loop_body;
    o->continue_ = continue_;
    o->try_ = try_;
    o->raise_ = raise_;
    o->assign = assign;
    o->aug_assign = aug_assign;
    o->lit_str = lit_str;
    o->lit_int = lit_int;
    o->lit_float = lit_float;
    o->fstring = fstring;
    o->fpow = fpow;
    o->cmp_op = cmp_op;
    o->op_eq = op_eq;
    o->op_ne = op_ne;
    o->rules = rules;
    o->compare = compare;
    o->is_none = is_none;
    o->ifexp = ifexp;
    o->dict_get = dict_get;
    o->list_get = list_get;
    o->error_message = error_message;
    o->length = length;
    o->print_ = print_;
    o->to_float = to_float;
    o->to_str = to_str;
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
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&names, d->ops.var(d, f->params.items[i]->name));
    const char *s = DF(d, "function %s(%s)", f->name, kit_join(d->A, &names, ", "));
    md_vec_free(&names);
    return s;
}

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, sig); }

/* The version PowerShell `tool` reports, as major and minor, or an explanation in *why. */
static bool ps_version(const MdHost *host, const char *tool, int *major, int *minor, char **why) {
    char *version = host->capture((const char *const[]){tool, "-NoProfile", "-NonInteractive", "-Command",
                                                         "$PSVersionTable.PSVersion.ToString()", NULL});
    bool ok = version && sscanf(version, "%d.%d", major, minor) == 2;
    if (!ok) {
        char buf[200];
        snprintf(buf, sizeof buf, "could not read the PowerShell version ('%s')", version ? version : "");
        free(*why);
        *why = bk_strdup(buf);
    }
    free(version);
    return ok;
}

/* PowerShell 7.5+ (pwsh) where it is installed and, on Windows, otherwise the Windows PowerShell 5.1 that
 * comes with Windows (*desktop). NULL, with the reason in *why, when neither is there. */
static char *pick(const MdHost *host, bool *desktop, char **why) {
    *desktop = false;
    *why = NULL;
    int major = 0, minor = 0;
    char *pwsh = bk_find_tool(host, (const char *const[]){"pwsh", NULL}, NULL);
    if (pwsh && ps_version(host, pwsh, &major, &minor, why)) {
        if (major > 7 || (major == 7 && minor >= 5)) return pwsh;
        char buf[200];
        snprintf(buf, sizeof buf, "PowerShell %d.%d is too old (needs 7.5+)", major, minor);
        *why = bk_strdup(buf);
    }
    free(pwsh);
#if defined(_WIN32)
    char *windows = bk_find_tool(host, (const char *const[]){"powershell", NULL}, NULL);
    if (windows && ps_version(host, windows, &major, &minor, why) && major == 5 && minor >= 1) {
        free(*why);
        *why = NULL;
        *desktop = true;
        return windows;
    }
    free(windows);
    if (!*why) *why = bk_strdup("no pwsh or powershell on PATH (Windows PowerShell 5.1 comes with Windows)");
#else
    if (!*why) *why = bk_strdup("no pwsh on PATH (install PowerShell 7.5+)");
#endif
    return NULL;
}

static char *available(const MdHost *host) {
    bool desktop;
    char *why;
    free(pick(host, &desktop, &why));
    return why;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    bool desktop;
    char *why;
    char *found = pick(host, &desktop, &why);
    free(why);
    const char *tool = bk_keep(found ? found : "pwsh");
    free(found);
    const char *script = bk_keepf("%s/%s.ps1", out_dir, project);
    /* Windows PowerShell's default policy (Restricted) runs no script files; this applies to this run only */
    const char *const *argv = desktop ? bk_argv(tool, "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", script, NULL)
                                      : bk_argv(tool, "-NoProfile", "-NonInteractive", "-File", script, NULL);
    return (MdRunCommands){NULL, NULL, argv, NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", NULL};
static const char *const TAGS[] = {"ps1", "pwsh", "ps", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "powershell", "PowerShell", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "#", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
