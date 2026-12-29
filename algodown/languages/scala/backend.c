/* Algodown core -> Scala 3: `Main.scala` plus the runtime `Mdc.scala`, built with scalac and run with the `scala`
 * runner (no sbt). A port of the reference compiler's languages/scala/backend.py.
 *
 * Classes are Scala classes, interfaces traits, records case classes, enums Scala 3 enums, generics generics,
 * optionals `Option[T]`, lists `mutable.ArrayBuffer`, dicts `mutable.LinkedHashMap` (insertion ordered, like
 * Python's), sets `mutable.HashSet`, function values Scala function types. `int` is `Long`, `float` `Double`.
 * Scala has no `break` or `continue`: loops that use them run inside `scala.util.boundary` labels. Linked .scala
 * files compile with the folder. */
#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const MATH_FUNCS[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                         "sinh", "cosh", "tanh", "atan2", NULL};
static const char *const OPS[][2] = {{"__add__", "+"}, {"__sub__", "-"}, {"__mul__", "*"}, {"__truediv__", "/"},
                                     {"__lt__", "<"}, {"__le__", "<="}, {"__gt__", ">"}, {"__ge__", ">="}};
static const char *const KEYWORDS[] = {
    "abstract", "case", "catch", "class", "def", "do", "else", "enum", "export", "extends", "false", "final",
    "finally", "for", "given", "if", "implicit", "import", "lazy", "match", "new", "null", "object", "override",
    "package", "private", "protected", "return", "sealed", "super", "then", "this", "throw", "trait", "true", "try",
    "type", "val", "var", "while", "with", "yield", "Mdc", "boundary", "break", "mutable", "math", "inline", "macro",
    "using", NULL};
/* Methods that every class inherits: a function, method or field with one of these names gets a trailing underscore. */
static const char *const OBJECT_METHODS[] = {"clone", "equals", "finalize", "getClass", "hashCode", "notify", "notifyAll",
                                             "toString", "wait", NULL};
/* Names Scala's standard library gives to types that every program uses (`Unit` is the type of a method that
 * returns nothing): a class or enum of the spec with one of them gets a trailing underscore in the code. Its
 * printed name stays the same. */
static const char *const SCALA_TYPES[] = {
    "Unit", "Int", "Long", "Double", "Float", "Boolean", "Char", "Byte", "Short", "String", "Any", "AnyRef",
    "AnyVal", "Nothing", "Null", "Option", "Some", "None", "List", "Map", "Set", "Seq", "Array", "Vector",
    "Iterator", "Iterable", "Either", "Left", "Right", "BigInt", "BigDecimal", "Range", "Ordering", "Ordered",
    "Product", "Serializable", "Equals", "Function", "Console", "Predef", "StringBuilder", "Exception", "Throwable",
    "Mdc", "MdcError", "Main", NULL};

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

static const char *op_of(const char *name) {
    for (size_t i = 0; i < sizeof OPS / sizeof *OPS; ++i)
        if (IS(OPS[i][0], name)) return OPS[i][1];
    return NULL;
}

typedef struct {
    const char *brk, *cont;      /* NULL: the loop has none */
} Labels;

typedef struct {
    bool ret_label;              /* returns leave through `boundary` label `ret` (they happen inside a loop label) */
    MD_VEC(Labels) labels;       /* (break label, continue label) of enclosing loops */
    int label_n;
} Sc;

#define SC(d) ((Sc *)(d)->lang)

static const char *ident(Dyn *d, const char *n) {
    /* `item_: Long` would read as the operator name `item_:` */
    size_t len = strlen(n);
    /* Backticks don't help where the generated code needs the name itself: `math.sqrt`, `Mdc.str`. */
    if (IS(n, "math") || IS(n, "sys") || IS(n, "java") || IS(n, "scala") || dyn_hides_type(d, n, (const char *const[]){"Mdc", NULL}) || in_list(OBJECT_METHODS, n))
        return DF(d, "`%s_`", n);
    bool trailing = len && n[len - 1] == '_' && !IS(n, "_");
    return in_list(KEYWORDS, n) || trailing ? DF(d, "`%s`", n) : n;
}

/* A class or enum name in Scala code. */
static const char *tn(Dyn *d, const char *name) { return in_list(SCALA_TYPES, name) ? DF(d, "%s_", name) : name; }

static const char *sstr(Dyn *d, const char *s) { return dyn_json_str(d->A, s); }

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }


/* ------------------------------------------------------------------------------------------------ analysis */

/* (break, continue) used by this loop itself, not by loops nested in it. */
static void loop_jumps_visit(const IrList *stmts, bool *brk, bool *cont) {
    for (size_t i = 0; i < stmts->count; ++i) {
        const IrNode *s = stmts->items[i];
        if (s->k == IR_BREAK) *brk = true;
        else if (s->k == IR_CONTINUE) *cont = true;
        else if (s->k == IR_IF) {
            loop_jumps_visit(&s->then, brk, cont);
            loop_jumps_visit(&s->orelse, brk, cont);
        } else if (s->k == IR_TRY) {
            loop_jumps_visit(&s->body, brk, cont);
            loop_jumps_visit(&s->handler, brk, cont);
        } else if (s->k == IR_MATCH) {
            for (size_t j = 0; j < s->cases.count; ++j) loop_jumps_visit(s->cases.items[j].body, brk, cont);
        }
    }
}

static void loop_jumps(const IrList *body, bool *brk, bool *cont) {
    *brk = *cont = false;
    loop_jumps_visit(body, brk, cont);
}

/* Does this block always end in return or raise (so Scala types it Nothing)? */
static bool ends(const IrList *stmts) {
    if (!stmts->count) return false;
    const IrNode *s = stmts->items[stmts->count - 1];
    if (s->k == IR_RETURN || s->k == IR_RAISE) return true;
    if (s->k == IR_IF) return s->orelse.count && ends(&s->then) && ends(&s->orelse);
    if (s->k == IR_TRY) return ends(&s->body) && ends(&s->handler);
    return false;
}

static bool returns_visit(const IrList *stmts, bool inside) {
    for (size_t i = 0; i < stmts->count; ++i) {
        const IrNode *s = stmts->items[i];
        if (s->k == IR_RETURN && inside) return true;
        if (s->k == IR_WHILE || s->k == IR_FORRANGE || s->k == IR_FOREACH) {
            bool b, c;
            loop_jumps(&s->body, &b, &c);
            if (returns_visit(&s->body, inside || b || c)) return true;
        } else if (s->k == IR_IF) {
            if (returns_visit(&s->then, inside) || returns_visit(&s->orelse, inside)) return true;
        } else if (s->k == IR_TRY) {
            if (returns_visit(&s->body, inside) || returns_visit(&s->handler, inside)) return true;
        } else if (s->k == IR_MATCH) {
            for (size_t j = 0; j < s->cases.count; ++j)
                if (returns_visit(s->cases.items[j].body, inside)) return true;
        }
    }
    return false;
}

static bool returns_in_label(const IrList *body) {
    IrList flat = {0};
    kit_lower_unpack(body, &flat);
    bool out = returns_visit(&flat, false);
    md_vec_free(&flat);
    return out;
}

/* ------------------------------------------------------------------------------------------------ types */

static const char *t(Dyn *d, const IrType *ty) {
    if (ir_teq(ty, T_INT)) return "Long";
    if (ir_teq(ty, T_FLOAT)) return "Double";
    if (ir_teq(ty, T_BOOL)) return "Boolean";
    if (ir_teq(ty, T_STR)) return "String";
    if (ir_teq(ty, T_NONE)) return "Unit";
    switch (ty->kind) {
    case TY_LIST: return DF(d, "mutable.ArrayBuffer[%s]", t(d, ty->elem));
    case TY_DICT: return DF(d, "mutable.LinkedHashMap[%s, %s]", t(d, ty->elem), t(d, ty->value));
    case TY_SET: return DF(d, "mutable.HashSet[%s]", t(d, ty->elem));
    case TY_OPT: return DF(d, "Option[%s]", t(d, ty->elem));
    case TY_VAR: return ty->name;
    case TY_NAMED: {
        if (!ty->nargs) return tn(d, ty->name);
        IrStrs args = {0};
        for (size_t i = 0; i < ty->nargs; ++i) md_vec_push(&args, t(d, ty->args[i]));
        const char *s = DF(d, "%s[%s]", tn(d, ty->name), join(d, &args, ", "));
        md_vec_free(&args);
        return s;
    }
    case TY_FUNC: {
        IrStrs ps = {0};
        for (size_t i = 0; i < ty->nargs; ++i) md_vec_push(&ps, t(d, ty->args[i]));
        const char *s = DF(d, "(%s) => %s", join(d, &ps, ", "), t(d, ty->elem));
        md_vec_free(&ps);
        return s;
    }
    default: dyn_unimplemented(d, ty->text ? ty->text : "type");
    }
}

static bool is_record_t(Dyn *d, const IrType *ty) {
    if (ty->kind != TY_NAMED) return false;
    const IrClass *c = md_map_get(&d->m->classes, ty->name);
    return c && ir_is_record(c);
}

/* ------------------------------------------------------------------------------------------------ expressions */

static DEx e_(Dyn *d, const IrNode *x);

static const char *e(Dyn *d, const IrNode *x, int prec) {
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

static const char *binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    bool is_int = ir_teq(ty, T_INT);
    if (IS(op, "/")) return DF(d, "Mdc.div(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "//")) return DF(d, "Mdc.floordiv%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "%")) return DF(d, "Mdc.mod%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "**")) return DF(d, is_int ? "Mdc.ipow(%s, %s)" : "math.pow(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "+") && ty->kind == TY_LIST) return DF(d, "Mdc.concat(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "*") && ir_teq(ty, T_STR)) return DF(d, "Mdc.repeat(%s, %s)", e(d, left, 0), e(d, right, 0));
    int p = kit_prec(op);
    return DF(d, "%s %s %s", e(d, left, p), op, e(d, right, p + 1));
}

static DEx rt_call(Dyn *d, const char *n, const IrNode *o, const IrList *a) {
    IrStrs parts = {0};
    md_vec_push(&parts, e(d, o, 0));
    for (size_t i = 0; i < a->count; ++i) md_vec_push(&parts, e(d, a->items[i], 0));
    DEx r = dx(DF(d, "Mdc.%s(%s)", n, join(d, &parts, ", ")), A_);
    md_vec_free(&parts);
    return r;
}

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "print")) return dx(DF(d, "Mdc.print(%s)", args_of(d, a)), A_);
    if (IS(n, "read_line")) return dx("Mdc.readLine()", A_);
    if (IS(n, "arguments")) return dx("Mdc.arguments()", A_);
    if (IS(n, "read_text")) return dx(DF(d, "Mdc.readText(%s)", args_of(d, a)), A_);
    if (IS(n, "write_text")) return dx(DF(d, "Mdc.writeText(%s)", args_of(d, a)), A_);
    if (IS(n, "file_exists")) return dx(DF(d, "Mdc.fileExists(%s)", args_of(d, a)), A_);
    if (IS(n, "len")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.len(%s)", e(d, a0, 0)), A_);
        return dx(DF(d, "%s.size.toLong", e(d, a0, A_)), A_);
    }
    if (IS(n, "repr")) return dx(DF(d, "Mdc.repr(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set")) return dx(DF(d, "mutable.HashSet.from(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set_items")) return dx(DF(d, "mutable.ArrayBuffer.from(%s)", e(d, a0, 0)), A_);
    if (IS(n, "str")) return dx(DF(d, "Mdc.str(%s)", e(d, a0, 0)), A_);
    if (IS(n, "int")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.parseInt(%s)", e(d, a0, 0)), A_);
        if (ir_teq(a0->ty, T_BOOL)) return dx(DF(d, "(if (%s) 1L else 0L)", e(d, a0, 0)), A_);
        if (ir_teq(a0->ty, T_INT)) return e_(d, a0);
        return dx(DF(d, "%s.toLong", e(d, a0, A_)), A_);
    }
    if (IS(n, "float")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.parseFloat(%s)", e(d, a0, 0)), A_);
        if (a0->k == IR_CONST && (a0->cv == CV_INT || a0->cv == CV_BOOL))     /* bool is an int in Python */
            return dx(kit_repr_float(d->A, a0->cv == CV_BOOL ? (a0->b ? 1.0 : 0.0) : (double)a0->i), A_);
        if (ir_teq(a0->ty, T_FLOAT)) return e_(d, a0);
        return dx(DF(d, "%s.toDouble", e(d, a0, A_)), A_);
    }
    if (IS(n, "abs")) return dx(DF(d, "math.abs(%s)", e(d, a0, 0)), A_);
    if (IS(n, "enum_name")) return dx(DF(d, "%s.productPrefix", e(d, a0, A_)), A_);
    if (IS(n, "enum_value")) return dx(DF(d, "%s.mdcValue", e(d, a0, A_)), A_);
    if (IS(n, "floor") || IS(n, "ceil")) return dx(DF(d, "math.%s(%s).toLong", n, e(d, a0, 0)), A_);
    if (in_list(MATH_FUNCS, n)) return dx(DF(d, "Mdc.%s(%s)", n, args_of(d, a)), A_);
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return dx(DF(d, "Mdc.%sOf(%s)", n, e(d, a0, 0)), A_);
        return dx(DF(d, "Mdc.%s(%s)", n, args_of(d, a)), A_);
    }
    if (IS(n, "sum")) return dx(DF(d, "%s.sum", e(d, a0, A_)), A_);
    if (IS(n, "sorted_by")) {
        const char *s0 = e(d, a0, 0), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "Mdc.sortedBy(%s, %s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
    }
    if (IS(n, "min_by") || IS(n, "max_by")) {
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "Mdc.%.3sBy(%s, %s)", n, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "sorted")) return dx(DF(d, "Mdc.sorted(%s)", e(d, a0, 0)), A_);
    if (IS(n, "round")) {
        if (a->count == 2) {
            const char *s0 = e(d, a0, 0);
            return dx(DF(d, "Mdc.roundTo(%s, %s)", s0, e(d, a->items[1], 0)), A_);
        }
        return dx(DF(d, "Mdc.roundInt(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "some")) return dx(DF(d, "Some(%s)", e(d, a0, 0)), A_);
    if (IS(n, "range")) {
        const char *s0 = e(d, a0, 0), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "Mdc.range(%s, %s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
    }
    dyn_unimplemented(d, n);
}

static DEx bmethod(Dyn *d, const IrNode *x) {
    const IrNode *o = x->obj;
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    const char *O = e(d, o, A_);
    if (IS(n, "sort_by")) {
        const char *so = e(d, o, 0), *s0 = e(d, a0, 0);
        return dx(DF(d, "Mdc.sortBy(%s, %s, %s)", so, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(x->recv, "str")) {
        static const char *const simple[][2] = {
            {"upper", "toUpperCase(Locale.ROOT)"}, {"lower", "toLowerCase(Locale.ROOT)"}, {"strip", "strip()"},
            {"lstrip", "stripLeading()"}, {"rstrip", "stripTrailing()"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) return dx(DF(d, "%s.%s", O, simple[i][1]), A_);
        if (IS(n, "startswith")) return dx(DF(d, "%s.startsWith(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "endswith")) return dx(DF(d, "%s.endsWith(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "find") || IS(n, "count") || IS(n, "isdigit") || IS(n, "isalpha") || IS(n, "isspace")) return rt_call(d, n, o, a);
        if (IS(n, "replace")) {
            const char *s0 = e(d, a0, 0);
            return dx(DF(d, "%s.replace(%s, %s)", O, s0, e(d, a->items[1], 0)), A_);
        }
        if (IS(n, "split")) {
            if (!a0) return dx(DF(d, "Mdc.splitWs(%s)", e(d, o, 0)), A_);
            const char *so = e(d, o, 0);
            return dx(DF(d, "Mdc.split(%s, %s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "join")) {
            const char *s0 = e(d, a0, A_);
            return dx(DF(d, "%s.mkString(%s)", s0, e(d, o, 0)), A_);
        }
        dyn_unimplemented(d, DF(d, "str.%s", n));
    }
    if (IS(x->recv, "list")) {
        if (IS(n, "append")) return dx(DF(d, "%s.append(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "extend")) return dx(DF(d, "%s.appendAll(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "clear")) return dx(DF(d, "%s.clear()", O), A_);
        if (IS(n, "insert") || IS(n, "pop") || IS(n, "sort") || IS(n, "remove") || IS(n, "index") || IS(n, "count") ||
            IS(n, "reverse"))
            return rt_call(d, n, o, a);
        dyn_unimplemented(d, DF(d, "list.%s", n));
    }
    if (IS(x->recv, "set")) {
        static const char *const simple[][2] = {{"add", "add"}, {"discard", "remove"}, {"clear", "clear"}, {"update", "addAll"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) return dx(DF(d, "%s.%s(%s)", O, simple[i][1], args_of(d, a)), A_);
        if (IS(n, "issubset")) return dx(DF(d, "%s.subsetOf(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "issuperset")) {
            const char *s0 = e(d, a0, A_);
            return dx(DF(d, "%s.subsetOf(%s)", s0, e(d, o, 0)), A_);
        }
        const char *so = e(d, o, 0);
        if (IS(n, "remove")) return dx(DF(d, "Mdc.setRemove(%s, %s)", so, e(d, a0, 0)), A_);
        return dx(DF(d, "Mdc.%s(%s, %s)", n, so, e(d, a0, 0)), A_);
    }
    if (IS(n, "get")) {
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "%s.getOrElse(%s, %s)", O, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "keys")) return dx(DF(d, "mutable.ArrayBuffer.from(%s.keys)", O), A_);
    if (IS(n, "values")) return dx(DF(d, "mutable.ArrayBuffer.from(%s.values)", O), A_);
    if (IS(n, "pop")) {
        const char *so = e(d, o, 0);
        return dx(DF(d, "Mdc.popKey(%s, %s)", so, e(d, a0, 0)), A_);
    }
    if (IS(n, "clear")) return dx(DF(d, "%s.clear()", O), A_);
    dyn_unimplemented(d, DF(d, "dict.%s", n));
}

static const char *fstring(Dyn *d, const IrNode *x) {
    MdBuf out = {0};
    md_buf_put(&out, "s\"");
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            const char *s = sstr(d, part->text);
            s = md_format(d->A, "%.*s", (int)(strlen(s) - 2), s + 1);
            s = kit_replace(d->A, s, "$", "$$");
            md_buf_put(&out, kit_replace(d->A, s, "\\\"", "$\""));
        } else if (part->spec && *part->spec) {
            size_t len = strlen(part->spec);
            const char *digits = len >= 2 ? md_format(d->A, "%.*s", (int)(len - 2), part->spec + 1) : "";
            md_buf_put(&out, DF(d, "${Mdc.fixed(%s, %s)}", e(d, part->expr, 0), digits));
        } else if (ir_teq(part->expr->ty, T_STR) || ir_teq(part->expr->ty, T_INT)) {
            md_buf_put(&out, DF(d, "${%s}", e(d, part->expr, 0)));
        } else {
            md_buf_put(&out, DF(d, "${Mdc.str(%s)}", e(d, part->expr, 0)));
        }
    }
    md_buf_put(&out, "\"");
    return md_buf_take(&out, d->A);
}

static DEx e_(Dyn *d, const IrNode *x) {
    switch (x->k) {
    case IR_RAW: return dx(x->code, A_);
    case IR_CONST:
        switch (x->cv) {
        case CV_NONE: return dx("None", A_);
        case CV_BOOL: return dx(x->b ? "true" : "false", A_);
        case CV_INT:
            if (!ir_teq(x->ty, T_FLOAT)) return dx(DF(d, "%lldL", (long long)x->i), x->i >= 0 ? A_ : PREC_NEG);
            return dx(kit_repr_float(d->A, (double)x->i), x->i >= 0 ? A_ : PREC_NEG);
        case CV_FLOAT:
            if (isnan(x->f)) return dx("Double.NaN", A_);
            if (isinf(x->f)) return dx(x->f > 0 ? "Double.PositiveInfinity" : "Double.NegativeInfinity", A_);
            return dx(kit_repr_float(d->A, x->f), x->f >= 0 ? A_ : PREC_NEG);
        case CV_STR: return dx(sstr(d, x->s), A_);
        }
        break;
    case IR_NAME: return dx(IS(x->kind, "self") ? "this" : ident(d, x->id), A_);
    case IR_FIELDGET: return dx(DF(d, "%s.%s", e(d, x->obj, A_), ident(d, x->name)), A_);
    case IR_ENUMMEMBER: return dx(DF(d, "%s.%s", tn(d, x->enum_), x->member), A_);
    case IR_NEW: {
        const char *targs = "";
        if (x->targs.count) {
            IrStrs ts = {0};
            for (size_t i = 0; i < x->targs.count; ++i) md_vec_push(&ts, t(d, x->targs.items[i]));
            targs = DF(d, "[%s]", join(d, &ts, ", "));
            md_vec_free(&ts);
        }
        /* With a method `apply`, Scala reads `Name().apply(1)` as a call on the companion object. */
        bool applies = false;
        for (const IrClass *c = md_map_get(&d->m->classes, x->cls); c && !applies;
             c = c->base ? md_map_get(&d->m->classes, c->base->name) : NULL)
            applies = md_map_has(&c->methods, "apply");
        return dx(DF(d, "%s%s%s(%s)", applies ? "new " : "", tn(d, x->cls), targs, args_of(d, &x->args)), A_);
    }
    case IR_CALL: return dx(DF(d, "%s(%s)", ident(d, x->func), args_of(d, &x->args)), A_);
    case IR_METHODCALL: {
        const char *op = op_of(x->method);
        if (op) {
            int p = kit_prec(op) ? kit_prec(op) : PREC_CMP;
            const char *l = e(d, x->obj, p);
            return dx(DF(d, "%s %s %s", l, op, e(d, x->args.items[0], p + 1)), p);
        }
        if (IS(x->method, "__str__")) return dx(DF(d, "%s.toString", e(d, x->obj, A_)), A_);
        const char *name = IS(x->method, "__eq__") ? "mdcEq" : ident(d, x->method);
        const char *o = e(d, x->obj, A_);
        return dx(DF(d, "%s.%s(%s)", o, name, args_of(d, &x->args)), A_);
    }
    case IR_STATICCALL: return dx(DF(d, "%s.%s(%s)", tn(d, x->cls), ident(d, x->method), args_of(d, &x->args)), A_);
    case IR_SUPERCALL: {
        if (IS(x->method, "__str__")) return dx("super.toString", A_);
        const char *op = op_of(x->method);
        const char *name = op ? op : IS(x->method, "__eq__") ? "mdcEq" : ident(d, x->method);
        return dx(DF(d, "super.%s(%s)", name, args_of(d, &x->args)), A_);
    }
    case IR_BUILTIN: return builtin(d, x);
    case IR_BUILTINMETHOD: return bmethod(d, x);
    case IR_BINOP: {
        const char *s = binop(d, x->op, x->left, x->right, x->ty);
        bool simple = (IS(x->op, "+") || IS(x->op, "-") || IS(x->op, "*")) && !kit_one_call(s, "Mdc.");
        return dx(s, simple ? kit_prec(x->op) : A_);
    }
    case IR_COMPARE: {
        int p = PREC_CMP;
        if (IS(x->op, "in") || IS(x->op, "not in")) {
            const char *r = e(d, x->right, A_);
            const char *s = DF(d, "%s.contains(%s)", r, e(d, x->left, 0));
            bool neg = IS(x->op, "not in");
            return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
        }
        const IrType *lt = x->left->ty;
        if ((IS(x->op, "==") || IS(x->op, "!=")) && lt->kind == TY_NAMED && md_map_has(&d->m->classes, lt->name) &&
            !is_record_t(d, lt)) {
            const char *l = e(d, x->left, p + 1);
            return dx(DF(d, "%s %s %s", l, IS(x->op, "==") ? "eq" : "ne", e(d, x->right, p + 1)), p);
        }
        if (ir_teq(lt, T_STR) && !IS(x->op, "==") && !IS(x->op, "!=")) {
            const char *l = e(d, x->left, 0);
            return dx(DF(d, "Mdc.compareText(%s, %s) %s 0", l, e(d, x->right, 0), x->op), p);
        }
        const char *l = e(d, x->left, p + 1);
        return dx(DF(d, "%s %s %s", l, x->op, e(d, x->right, p + 1)), p);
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
    case IR_NEG: return dx(DF(d, "-%s", e(d, x->operand, A_)), PREC_NEG);
    case IR_IFEXP: {
        const char *c = e(d, x->cond, 0), *a = e(d, x->then_x, 0);
        return dx(DF(d, "if (%s) %s else %s", c, a, e(d, x->else_x, 0)), 0);
    }
    case IR_INDEX: {
        const char *o = e(d, x->obj, 0);
        const char *fn = IS(x->recv, "dict") ? "Mdc.getKey" : IS(x->recv, "str") ? "Mdc.charAt" : "Mdc.at";
        return dx(DF(d, "%s(%s, %s)", fn, o, e(d, x->index, 0)), A_);
    }
    case IR_SLICE: {
        const char *lo = x->lo ? DF(d, "Some(%s)", e(d, x->lo, 0)) : "None";
        const char *hi = x->hi ? DF(d, "Some(%s)", e(d, x->hi, 0)) : "None";
        return dx(DF(d, "Mdc.slice%s(%s, %s, %s)", IS(x->recv, "str") ? "Str" : "", e(d, x->obj, 0), lo, hi), A_);
    }
    case IR_LISTLIT: return dx(DF(d, "mutable.ArrayBuffer[%s](%s)", t(d, x->ty->elem), args_of(d, &x->elems)), A_);
    case IR_SETLIT: return dx(DF(d, "mutable.HashSet[%s](%s)", t(d, x->ty->elem), args_of(d, &x->elems)), A_);
    case IR_DICTLIT: {
        const char *kt = t(d, x->ty->elem), *vt = t(d, x->ty->value);
        IrStrs pairs = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            /* `->` binds like `-` (its first character), so `"b" -> 12L - 14L` would be `("b" -> 12L) - 14L` */
            const char *k = e(d, x->keys.items[i], PREC_MUL);
            md_vec_push(&pairs, DF(d, "%s -> %s", k, e(d, x->values.items[i], PREC_MUL)));
        }
        DEx r = dx(DF(d, "mutable.LinkedHashMap[%s, %s](%s)", kt, vt, join(d, &pairs, ", ")), A_);
        md_vec_free(&pairs);
        return r;
    }
    case IR_FSTRING: return dx(fstring(d, x), A_);
    case IR_ISNONE: return dx(DF(d, "%s.%s", e(d, x->operand, A_), x->negate ? "isDefined" : "isEmpty"), A_);
    case IR_UNWRAP: return dx(DF(d, "%s.get", e(d, x->operand, A_)), A_);
    case IR_UPCAST: return e_(d, x->operand);
    case IR_LISTCOMP: {
        const char *src;
        if (x->iter->k == IR_BUILTIN && IS(x->iter->name, "range")) src = e(d, x->iter, 0);
        else if (ir_teq(x->iter->ty, T_STR)) src = DF(d, "Mdc.chars(%s)", e(d, x->iter, 0));
        else src = e(d, x->iter, A_);
        const char *v = ident(d, x->var);
        const char *out = src;
        if (x->cond) out = DF(d, "%s.filter(%s => %s)", out, v, e(d, x->cond, 0));
        return dx(DF(d, "%s.map(%s => %s)", out, v, e(d, x->elem, 0)), A_);
    }
    case IR_LAMBDA: {
        if (x->ref) return dx(x->ty->nargs ? ident(d, x->ref) : DF(d, "() => %s()", ident(d, x->ref)), A_);
        IrStrs ps = {0};
        for (size_t i = 0; i < x->params.count; ++i)
            md_vec_push(&ps, DF(d, "%s: %s", ident(d, x->params.items[i]->name), t(d, x->params.items[i]->type)));
        DEx r = dx(DF(d, "(%s) => %s", join(d, &ps, ", "), e(d, x->lbody, 0)), 0);
        md_vec_free(&ps);
        return r;
    }
    case IR_CALLVALUE: {
        const char *f = e(d, x->callee, A_);
        return dx(DF(d, "%s(%s)", f, args_of(d, &x->args)), A_);
    }
    case IR_ERRORMESSAGE: return dx(DF(d, "%s.message", ident(d, x->var)), A_);
    case IR_COPYOF: {
        const IrType *inner = x->ty->kind == TY_LIST || x->ty->kind == TY_SET ? x->ty->elem : x->ty->value;
        if (ir_is_collection(inner)) return dx(DF(d, "Mdc.copy(%s)", e(d, x->operand, 0)), A_);
        return dx(DF(d, "%s.clone()", e(d, x->operand, A_)), A_);
    }
    default: break;
    }
    dyn_unimplemented(d, "expression");
}

/* ------------------------------------------------------------------------------------------------ statements */

static void block(Dyn *d, const IrList *stmts);

static void indented(Dyn *d, const IrList *body) {
    kw_in(d->w);
    block(d, body);
    kw_out(d->w);
}

/* A loop; with `break`, it runs in a label `doneN`, with `continue` its body runs in a label `nextN`. */
/* first: a line the body starts with, or NULL. */
static void loop(Dyn *d, const char *head, const char *first, const IrList *body) {
    Sc *sc = SC(d);
    KWriter *w = d->w;
    bool brk, cont;
    loop_jumps(body, &brk, &cont);
    sc->label_n += 1;
    int n = sc->label_n;
    const char *done = brk ? DF(d, "done%d", n) : NULL;
    const char *nxt = cont ? DF(d, "next%d", n) : NULL;
    if (done) {
        DW(d, DF(d, "boundary { %s ?=>", done));
        kw_in(w);
    }
    DW(d, DF(d, "%s {", head));
    kw_in(w);
    if (first) DW(d, first);
    md_vec_push(&sc->labels, ((Labels){done, nxt}));
    if (nxt) {
        DW(d, DF(d, "boundary { %s ?=>", nxt));
        indented(d, body);
        DW(d, "}");
    } else {
        block(d, body);
    }
    sc->labels.count -= 1;
    kw_out(w);
    DW(d, "}");
    if (done) {
        kw_out(w);
        DW(d, "}");
    }
}

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *o = e(d, target->obj, A_), *i = e(d, target->index, 0);
        DW(d, DF(d, "%s(%s) = %s", o, i, e(d, value, 0)));
    } else if (target->k == IR_INDEX) {
        const char *o = e(d, target->obj, 0), *i = e(d, target->index, 0);
        DW(d, DF(d, "Mdc.setAt(%s, %s, %s)", o, i, e(d, value, 0)));
    } else {
        const char *tg = e(d, target, 0);
        DW(d, DF(d, "%s = %s", tg, e(d, value, 0)));
    }
}

static void stmt(Dyn *d, const IrNode *s) {
    Sc *sc = SC(d);
    KWriter *w = d->w;
    switch (s->k) {
    case IR_VARDECL:
        DW(d, DF(d, "%s %s: %s = %s", s->mutable_ ? "var" : "val", ident(d, s->name), t(d, s->vtype), e(d, s->value, 0)));
        break;
    case IR_ASSIGN: assign(d, s->target, s->value); break;
    case IR_AUGASSIGN: {
        const IrNode *tg = s->target;
        bool scalar = ir_teq(tg->ty, T_INT) || ir_teq(tg->ty, T_FLOAT) || ir_teq(tg->ty, T_STR);
        if (tg->k == IR_INDEX) {
            IrNode *raw = ir_node(d->A, IR_RAW, s->line, tg->ty);
            raw->code = binop(d, s->op, tg, s->value, tg->ty);
            raw->prec = A_;
            assign(d, tg, raw);
        } else if (IS(s->op, "+") && tg->ty->kind == TY_LIST) {
            const char *l = e(d, tg, A_);
            DW(d, DF(d, "%s ++= %s", l, e(d, s->value, 0)));
        } else if ((IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*")) && scalar) {
            const char *l = e(d, tg, 0);
            DW(d, DF(d, "%s %s= %s", l, s->op, e(d, s->value, 1)));
        } else {
            const char *l = e(d, tg, 0);
            DW(d, DF(d, "%s = %s", l, binop(d, s->op, tg, s->value, tg->ty)));
        }
        break;
    }
    case IR_EXPRSTMT: DW(d, e(d, s->expr, 0)); break;
    case IR_IF: {
        DW(d, DF(d, "if (%s) {", e(d, s->cond, 0)));
        indented(d, &s->then);
        const IrList *rest = &s->orelse;
        while (rest->count == 1 && rest->items[0]->k == IR_IF) {
            DW(d, DF(d, "} else if (%s) {", e(d, rest->items[0]->cond, 0)));
            indented(d, &rest->items[0]->then);
            rest = &rest->items[0]->orelse;
        }
        if (rest->count) {
            DW(d, "} else {");
            indented(d, rest);
        }
        DW(d, "}");
        break;
    }
    case IR_WHILE: loop(d, DF(d, "while (%s)", e(d, s->cond, 0)), NULL, &s->body); break;
    case IR_FORRANGE: {
        /* Scala's loop variable is a val: when the body gives it a new value, the loop names a hidden variable and
         * the body starts with a var copy (that value lasts until the next step, as in Python) */
        const char *var = ident(d, s->var);
        bool hidden = kit_range_hidden(s) || *var == '`';   /* `for` can't declare a name in backticks */
        const char *v = hidden ? DF(d, "mdc_%s", s->var) : var;
        const char *first = hidden ? DF(d, "var %s = %s", var, v) : NULL;
        if (s->has_step_const) {
            const char *step = s->step_const == 1 ? "" : DF(d, " by %lldL", (long long)s->step_const);
            const char *a = e(d, s->start, PREC_ADD);
            loop(d, DF(d, "for (%s <- %s until %s%s)", v, a, e(d, s->stop, PREC_ADD), step), first, &s->body);
        } else {
            const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0);
            loop(d, DF(d, "for (%s <- Mdc.range(%s, %s, %s))", v, a, b, e(d, s->step, 0)), first, &s->body);
        }
        break;
    }
    case IR_FOREACH: {
        const char *it = e(d, s->iter, A_);
        const char *head, *first = NULL;
        const char *a = ident(d, s->vars.items[0]);
        if (IS(s->kind, "items")) {
            const char *b = ident(d, s->vars.items[1]);
            head = DF(d, "for ((%s, %s) <- %s)", a, b, it);
            /* In a pattern, a name in backticks or with a capital letter is a value to compare with, not a new variable. */
            bool value = *a == '`' || *b == '`' || (*a >= 'A' && *a <= 'Z') || (*b >= 'A' && *b <= 'Z');
            if (value) {
                head = DF(d, "for (mdc_item <- %s)", it);
                first = DF(d, "val %s = mdc_item._1; val %s = mdc_item._2", a, b);
            }
        } else {
            const char *src = IS(s->kind, "str") ? DF(d, "Mdc.chars(%s)", e(d, s->iter, 0))
                              : IS(s->kind, "keys") ? DF(d, "%s.keys", it)
                              : IS(s->kind, "values") ? DF(d, "%s.values", it) : it;
            head = DF(d, "for (%s <- %s)", *a == '`' ? "mdc_item" : a, src);
            if (*a == '`') first = DF(d, "val %s = mdc_item", a);
        }
        loop(d, head, first, &s->body);
        break;
    }
    case IR_BREAK: DW(d, DF(d, "break()(using %s)", sc->labels.items[sc->labels.count - 1].brk)); break;
    case IR_CONTINUE: DW(d, DF(d, "break()(using %s)", sc->labels.items[sc->labels.count - 1].cont)); break;
    case IR_RETURN:
        if (sc->ret_label) DW(d, s->value ? DF(d, "break(%s)(using ret)", e(d, s->value, 0)) : "break()(using ret)");
        else DW(d, s->value ? DF(d, "return %s", e(d, s->value, 0)) : "return");
        break;
    case IR_ASSERT: {
        const char *msg = s->msg ? DF(d, "\"assertion failed: \" + %s", e(d, s->msg, 0)) : "\"assertion failed\"";
        DW(d, DF(d, "if (!(%s)) Mdc.panic(%s)", e(d, s->cond, 0), msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "throw MdcError(%s)", e(d, s->msg, 0))); break;
    case IR_TRY:
        DW(d, "try {");
        indented(d, &s->body);
        DW(d, "} catch {");
        kw_in(w);
        DW(d, DF(d, "case %s: MdcError =>", s->var && *s->var ? ident(d, s->var) : "_"));
        kw_in(w);
        block(d, &s->handler);
        if (!s->handler.count) DW(d, "()");
        kw_out(w);
        kw_out(w);
        DW(d, "}");
        break;
    case IR_MATCH: {
        DW(d, DF(d, "%s match {", e(d, s->subject, A_)));
        kw_in(w);
        bool has_default = false;
        for (size_t i = 0; i < s->cases.count; ++i) {
            if (!s->cases.items[i].name) has_default = true;
            const IrList *body = s->cases.items[i].body;
            bool seen = false;
            for (size_t j = 0; j < i && !seen; ++j) seen = s->cases.items[j].body == body;
            if (seen) continue;
            IrStrs names = {0};
            bool any = false;
            for (size_t j = 0; j < s->cases.count; ++j) {
                if (s->cases.items[j].body != body) continue;
                if (s->cases.items[j].name) md_vec_push(&names, DF(d, "%s.%s", s->enum_, s->cases.items[j].name));
                else any = true;
            }
            DW(d, DF(d, "case %s =>", any ? "_" : join(d, &names, " | ")));
            md_vec_free(&names);
            kw_in(w);
            block(d, body);
            if (!body->count) DW(d, "()");
            kw_out(w);
        }
        if (!has_default) {
            const IrEnum *en = md_map_get(&d->m->enums, s->enum_);
            bool same = true;
            for (size_t i = 0; en && i < en->members.count && same; ++i) {
                bool found = false;
                for (size_t j = 0; j < s->cases.count && !found; ++j) found = IS(s->cases.items[j].name, en->members.items[i].name);
                same = found;
            }
            for (size_t j = 0; en && j < s->cases.count && same; ++j) {
                bool found = false;
                for (size_t i = 0; i < en->members.count && !found; ++i) found = IS(s->cases.items[j].name, en->members.items[i].name);
                same = found;
            }
            if (!same) DW(d, "case _ => ()");
        }
        kw_out(w);
        DW(d, "}");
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

static void doc(Dyn *d, const char *text) {
    if (!text || !*text) return;
    IrStrs lines = {0};
    kit_doc_comment(d->A, text, "/**", &lines);
    for (size_t i = 0; i < lines.count; ++i) DW(d, lines.items[i]);
    md_vec_free(&lines);
}

/* `head = { body }`; a body that returns from inside a loop label runs in a `ret` label of its own. */
static void func_body(Dyn *d, const char *head, const IrParams *params, const MdMap *reassigned, const IrList *body,
                      const IrType *ret) {
    Sc *sc = SC(d);
    bool needs = returns_in_label(body);
    bool saved_ret = sc->ret_label;
    size_t saved_count = sc->labels.count;
    Labels *saved_items = sc->labels.items;
    size_t saved_cap = sc->labels.capacity;
    sc->ret_label = needs;
    sc->labels.items = NULL;
    sc->labels.count = sc->labels.capacity = 0;
    DW(d, DF(d, "%s = %s", head, needs ? "boundary { ret ?=>" : "{"));
    kw_in(d->w);
    for (size_t i = 0; params && i < params->count; ++i) {
        const char *n = params->items[i]->name;
        if (md_map_has(reassigned, n)) DW(d, DF(d, "var %s = %s0", ident(d, n), ident(d, n)));
    }
    block(d, body);
    if (!ir_teq(ret, T_NONE) && !ends(body)) DW(d, "Mdc.unreachable()");
    kw_out(d->w);
    DW(d, "}");
    md_vec_free(&sc->labels);
    sc->ret_label = saved_ret;
    sc->labels.items = saved_items;
    sc->labels.count = saved_count;
    sc->labels.capacity = saved_cap;
}

static const char *sig(Dyn *d, const IrFunc *f) {
    if (IS(f->name, "__str__")) return "def toString: String";
    const char *tp = f->tparams.count ? DF(d, "[%s]", join(d, &f->tparams, ", ")) : "";
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i) {
        const IrParam *p = f->params.items[i];
        md_vec_push(&ps, DF(d, "%s%s: %s", ident(d, p->name), md_map_has(&f->reassigned, p->name) ? "0" : "", t(d, p->type)));
    }
    const char *params = join(d, &ps, ", ");
    md_vec_free(&ps);
    const char *op = op_of(f->name);
    const char *name = op ? op : IS(f->name, "__eq__") ? "mdcEq" : ident(d, f->name);
    return DF(d, "def %s%s(%s): %s", name, tp, params, t(d, f->ret));
}

static void method(Dyn *d, const IrFunc *f, bool first) {
    if (!first) kw_empty(d->w);
    doc(d, f->doc);
    const char *mods = IS(f->name, "__str__") || (f->overrides && !f->abstract) ? "override " : "";
    if (f->abstract) {
        DW(d, sig(d, f));
        return;
    }
    func_body(d, DF(d, "%s%s", mods, sig(d, f)), &f->params, &f->reassigned, &f->body, f->ret);
}

static const char *bound(Dyn *d, const IrField *f, double v) {
    const char *b = kit_bound(d->A, f, v);
    return ir_teq(f->type, T_INT) ? DF(d, "%sL", b) : b;
}

static void rules(Dyn *d, const IrClass *c) {
    KitRules rs = {0};
    kit_rule_checks(d->A, c, &rs);
    for (size_t i = 0; i < rs.count; ++i) {
        const IrField *f = rs.items[i].field;
        const char *kind = rs.items[i].kind;
        const char *v = ident(d, f->name);
        const char *cond;
        if (IS(kind, "required")) {
            cond = DF(d, "%s.isEmpty", v);
        } else if (IS(kind, "lo")) {
            cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", bound(d, f, f->lo));
        } else if (IS(kind, "hi")) {
            cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", bound(d, f, f->hi));
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&parts, DF(d, "%s != %s", v, sstr(d, f->one_of.items[j])));
            cond = join(d, &parts, " && ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if (%s) throw MdcError(%s)", cond, sstr(d, rs.items[i].message)));
    }
    md_vec_free(&rs);
}

static bool inherits_str(Dyn *d, const IrClass *c) {
    IrClass *owner = NULL;
    return ir_find_method(d->m, c->name, "__str__", &owner, NULL) && !IS(owner->name, c->name);
}

static void ctor_order(Dyn *d, const char *cname, IrFields *out) {
    IrFields fs = {0};
    ir_all_fields(d->m, cname, &fs);
    for (size_t i = 0; i < fs.count; ++i)
        if (!fs.items[i]->default_) md_vec_push(out, fs.items[i]);
    for (size_t i = 0; i < fs.count; ++i)
        if (fs.items[i]->default_) md_vec_push(out, fs.items[i]);
    md_vec_free(&fs);
}

static void cls(Dyn *d, const IrClass *c) {
    Sc *sc = SC(d);
    KWriter *w = d->w;
    const char *tp = c->tparams.count ? DF(d, "[%s]", join(d, &c->tparams, ", ")) : "";
    doc(d, c->doc);
    if (ir_is_interface(c)) {
        IrStrs ifs = {0};
        for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&ifs, t(d, c->interfaces.items[i]));
        const char *ext = ifs.count ? DF(d, " extends %s", join(d, &ifs, " with ")) : "";
        md_vec_free(&ifs);
        DW(d, DF(d, "trait %s%s%s {", tn(d, c->name), tp, ext));
        kw_in(w);
        md_map_each(&c->methods, me) DW(d, sig(d, me->value));
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
        return;
    }
    bool record = ir_is_record(c);
    IrFields order = {0};
    ctor_order(d, c->name, &order);
    IrStrs params = {0};
    for (size_t i = 0; i < order.count; ++i) {
        const IrField *f = order.items[i];
        bool own = false;
        for (size_t j = 0; j < c->fields.count && !own; ++j) own = IS(c->fields.items[j]->name, f->name);
        /* case class parameters are vals already */
        const char *kw = !own ? "" : record && !c->post_init ? "" : "var ";
        const char *dflt = f->default_ ? DF(d, " = %s", e(d, f->default_, 0)) : "";
        /* an inherited field's parameter gets another name: one called `balance` would shadow the base class's
         * `var balance`, and `this.balance` would then read the value it had at construction */
        const char *name = own ? ident(d, f->name) : DF(d, "%s0", f->name);
        md_vec_push(&params, DF(d, "%s%s: %s%s", kw, name, t(d, f->type), dflt));
    }
    md_vec_free(&order);
    IrStrs supers = {0};
    if (c->base) {
        IrFields base = {0};
        ctor_order(d, c->base->name, &base);
        IrStrs names = {0};
        for (size_t i = 0; i < base.count; ++i) md_vec_push(&names, DF(d, "%s0", base.items[i]->name));
        md_vec_push(&supers, DF(d, "%s(%s)", t(d, c->base), join(d, &names, ", ")));
        md_vec_free(&names);
        md_vec_free(&base);
    }
    for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&supers, t(d, c->interfaces.items[i]));
    const char *ext = supers.count ? DF(d, " extends %s", join(d, &supers, " with ")) : "";
    md_vec_free(&supers);
    const char *kind = record ? "case class" : c->abstract ? "abstract class" : "class";
    DW(d, DF(d, "%s %s%s(%s)%s {", kind, tn(d, c->name), tp, join(d, &params, ", "), ext));
    md_vec_free(&params);
    kw_in(w);
    rules(d, c);
    if (c->post_init) {
        sc->labels.count = 0;
        sc->ret_label = false;
        block(d, &c->post_init->body);
    }
    bool any_static = false;
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (f->static_) any_static = true;
        else method(d, f, false);
    }
    if (md_map_has(&c->methods, "__eq__")) {
        kw_empty(w);
        DW(d, "override def equals(other: Any): Boolean = other match {");
        if (c->tparams.count) {
            IrStrs qs = {0};
            for (size_t i = 0; i < c->tparams.count; ++i) md_vec_push(&qs, "?");
            DW(d, DF(d, "  case o: %s[%s] => mdcEq(o.asInstanceOf[%s%s])", tn(d, c->name), join(d, &qs, ", "), tn(d, c->name), tp));
            md_vec_free(&qs);
        } else {
            DW(d, DF(d, "  case o: %s => mdcEq(o)", tn(d, c->name)));
        }
        DW(d, "  case _ => false");
        DW(d, "}");
        kw_empty(w);
        DW(d, "override def hashCode: Int = 0");
    }
    if (!md_map_has(&c->methods, "__str__") && !inherits_str(d, c)) {
        IrFields fields = {0};
        ir_all_fields(d->m, c->name, &fields);
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&parts, DF(d, "%s=${Mdc.repr(%s)}", fields.items[i]->name, ident(d, fields.items[i]->name)));
        kw_empty(w);
        DW(d, DF(d, "override def toString: String = s\"%s(%s)\"", c->name, join(d, &parts, ", ")));
        md_vec_free(&parts);
        md_vec_free(&fields);
    }
    kw_out(w);
    DW(d, "}");
    kw_empty(w);
    if (any_static) {
        DW(d, DF(d, "object %s {", tn(d, c->name)));
        kw_in(w);
        bool first = true;
        md_map_each(&c->methods, me) {
            const IrFunc *f = me->value;
            if (!f->static_) continue;
            method(d, f, first);
            first = false;
        }
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
    }
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)A;
    (void)funcs;
    (void)dests;
    (void)out;
}

static const KitPack PACK = {"scala", false, glue};

static const char *module(Dyn *d) {
    const IrModule *m = d->m;
    KWriter *w = d->w;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "// Build: scalac -d %s.jar Main.scala Mdc.scala && scala run -cp %s.jar --main-class Main", m->name, m->name));
    IrStrs imports = {0}, native = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "//", "import", false, &imports, &native);
    DW(d, "import java.util.Locale");
    DW(d, "import scala.collection.mutable");
    DW(d, "import scala.util.boundary");
    DW(d, "import scala.util.boundary.break");
    for (size_t i = 0; i < imports.count; ++i) DW(d, imports.items[i]);
    kw_empty(w);
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        DW(d, DF(d, "val %s: %s = %s", k->name, t(d, k->type), e(d, k->value, 0)));
    }
    if (m->consts.live) kw_empty(w);
    md_map_each(&m->enums, ee) {
        const IrEnum *en = ee->value;
        doc(d, en->doc);
        DW(d, DF(d, "enum %s(val mdcValue: Long) {", tn(d, en->name)));
        kw_in(w);
        for (size_t i = 0; i < en->members.count; ++i)
            DW(d, DF(d, "case %s extends %s(%lldL)", en->members.items[i].name, tn(d, en->name), (long long)en->members.items[i].value));
        kw_empty(w);
        DW(d, DF(d, "override def toString: String = \"%s.\" + productPrefix", en->name));
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
    }
    IrClassVec classes = {0};
    ir_class_order(m, &classes);
    for (size_t i = 0; i < classes.count; ++i) cls(d, classes.items[i]);
    md_vec_free(&classes);
    for (size_t i = 0; i < native.count; ++i) DW(d, native.items[i]);
    md_vec_free(&imports);
    md_vec_free(&native);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (f->native) continue;
        doc(d, f->doc);
        func_body(d, sig(d, f), &f->params, &f->reassigned, &f->body, f->ret);
        kw_empty(w);
    }
    MdMap none = {0};
    func_body(d, "def run(): Unit", NULL, &none, &m->main, T_NONE);
    kw_empty(w);
    DW(d, "object Main {");
    kw_in(w);
    DW(d, "def main(args: Array[String]): Unit = {");
    kw_in(w);
    if (ir_uses_builtin(m, "arguments")) DW(d, "Mdc.setArgs(args)");
    DW(d, "try run()");
    DW(d, "catch {");
    DW(d, "  case e: (MdcError | MdcPanic) =>");
    DW(d, "    System.out.flush()");
    DW(d, "    System.err.println(\"error: \" + e.getMessage)");
    DW(d, "    sys.exit(1)");
    DW(d, "}");
    kw_out(w);
    DW(d, "}");
    kw_out(w);
    DW(d, "}");
    return kw_text(w);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "Main.scala", module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "Mdc.scala");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Sc *sc = md_alloc(A, sizeof *sc);
    memset(sc, 0, sizeof *sc);
    d->lang = sc;
    d->indent_unit = "  ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *native_sig_text(Dyn *d, const IrFunc *f) { return sig(d, f); }

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, native_sig_text); }

/* the Java pack's JDK homes (macOS puts a `java` stub on PATH that only says "install a JDK") */
static const char *const HOMES[] = {"JAVA_HOME", "/opt/homebrew/opt/openjdk@21", "/opt/homebrew/opt/openjdk", NULL};

static char *available(const MdHost *host) {
    char *scalac = bk_find_tool(host, (const char *const[]){"scalac", NULL}, NULL);
    char *scala = bk_find_tool(host, (const char *const[]){"scala", NULL}, NULL);
    bool found = scalac && scala;
    free(scalac);
    free(scala);
    if (!found) return bk_strdup("no scalac/scala on PATH (install Scala 3)");
    char *java = bk_find_tool(host, (const char *const[]){"java", NULL}, HOMES);
    char *version = java ? host->capture((const char *const[]){java, "-version", NULL}) : NULL;
    free(java);
    if (!version) return bk_strdup("no working Java runtime (Scala needs a JDK; set JAVA_HOME)");
    free(version);
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *scalac = bk_find_tool(host, (const char *const[]){"scalac", NULL}, NULL);
    char *scala = bk_find_tool(host, (const char *const[]){"scala", NULL}, NULL);
    const char *scalac_ = bk_keep(scalac ? scalac : "scalac");
    const char *scala_ = bk_keep(scala ? scala : "scala");
    free(scalac);
    free(scala);
    const char *jar = bk_keepf("%s.jar", project);
    const char *jar_path = bk_keepf("%s/%s", out_dir, jar);
    const char *const *build = bk_argv_concat(bk_argv(scalac_, "-nowarn", "-d", jar, NULL), bk_list(out_dir, false, ".scala"));
    /* The program runs with the java command Scala CLI (the `scala` command) reports, one argument per line, rather
     * than through Scala CLI itself: on Windows its native launcher garbles non-ASCII program arguments. Its
     * workspace (.bsp, .scala-build) goes in the program's folder, not the current one. */
    char *reported = host->capture((const char *const[]){scala_, "run", "--server=false", "-q", "--workspace", out_dir,
                                                         "--command", "-cp", jar_path, "--main-class", "Main", NULL});
    const char *const *run = NULL;
    const char *last = NULL;
    for (char *line = reported, *next; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        else next = line + strlen(line);
        size_t n = strlen(line);
        if (n && line[n - 1] == '\r') line[--n] = 0;
        if (!n) continue;
        last = bk_keep(line);
        run = run ? bk_argv_concat(run, bk_argv(last, NULL)) : bk_argv(last, NULL);
    }
    free(reported);
    if (!last || strcmp(last, "Main") != 0) {
        run = bk_argv(scala_, "run", "--server=false", "-q", "--workspace", out_dir, "-cp", jar_path, "--main-class",
                      "Main", "--", NULL);
    }
    return (MdRunCommands){NULL, build, run, NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", "Main", NULL};
static const char *const TAGS[] = {"sc", NULL};
static const char *const COMPILED_WITH[] = {".scala", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "scala", "Scala", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, COMPILED_WITH, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
