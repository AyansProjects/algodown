/* Algodown core -> Kotlin 1.9+ (JVM): `Main.kt` plus the runtime `Mdc.kt`, built with kotlinc (no Gradle). A port of the
 * reference compiler's languages/kotlin/backend.py.
 *
 * Classes are Kotlin classes (`open` when something extends them), interfaces interfaces, records data classes,
 * enums enum classes, generics generics, optionals `T?`, lists `MutableList`, dicts `MutableMap` (insertion ordered,
 * like Python's), sets `MutableSet`, function values Kotlin function types. `int` is `Long`, `float` `Double`.
 * `toString()` carries Algodown's printing format; `MdcError` is an unchecked exception. Linked .kt files compile
 * with the folder. */
#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const MATH_FUNCS[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                         "sinh", "cosh", "tanh", "atan2", NULL};
/* operator methods: the Kotlin operator function and its symbol */
static const char *const OPS[][3] = {
    {"__add__", "plus", "+"}, {"__sub__", "minus", "-"}, {"__mul__", "times", "*"}, {"__truediv__", "div", "/"}};
static const char *const NAMES[][2] = {{"__lt__", "opLt"}, {"__le__", "opLe"}, {"__gt__", "opGt"}, {"__ge__", "opGe"},
                                       {"__eq__", "mdcEq"}, {"__str__", "toString"}};
static const char *const KEYWORDS[] = {
    "as", "break", "class", "continue", "do", "else", "false", "for", "fun", "if", "in", "interface", "is", "null",
    "object", "package", "return", "super", "this", "throw", "true", "try", "typealias", "typeof", "val", "var",
    "when", "while", "it", "Mdc", "hashCode", "toString", NULL};

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

/* OPS[name]: its row, or -1 */
static int op_row(const char *name) {
    for (int i = 0; i < (int)(sizeof OPS / sizeof *OPS); ++i)
        if (IS(OPS[i][0], name)) return i;
    return -1;
}

static const char *mapped(const char *name) {
    int r = op_row(name);
    if (r >= 0) return OPS[r][1];
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    return name;
}

typedef struct {
    MdMap open_classes;          /* classes something extends (a set) */
    MdMap overridden;            /* "Class\tmethod": methods some subclass redefines (those must be `open`) */
} Kt;

#define KT(d) ((Kt *)(d)->lang)

static const char *const TYPES[] = {"Math", "String", "List", "Map", "Set", "Long", "Double", NULL};

static const char *ident(Dyn *d, const char *n) {
    return in_list(KEYWORDS, n) || dyn_hides_type(d, n, TYPES) ? DF(d, "%s_", n) : n;
}

/* A method that every class has keeps its own name for `__str__` alone. */
static const char *method_name(Dyn *d, const char *name) {
    const char *n = mapped(name);
    return n == name ? ident(d, name) : n;
}

/* A Kotlin string literal (`$` starts a template; Kotlin has no `\f`). */
static const char *kstr(Dyn *d, const char *s) {
    const char *out = dyn_json_str(d->A, s);
    out = kit_replace(d->A, out, "$", "\\$");
    return kit_replace(d->A, out, "\\f", "\\u000C");
}

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }


/* ------------------------------------------------------------------------------------------------ types */

static const char *t(Dyn *d, const IrType *ty) {
    if (ir_teq(ty, T_INT)) return "Long";
    if (ir_teq(ty, T_FLOAT)) return "Double";
    if (ir_teq(ty, T_BOOL)) return "Boolean";
    if (ir_teq(ty, T_STR)) return "String";
    if (ir_teq(ty, T_NONE)) return "Unit";
    switch (ty->kind) {
    case TY_LIST: return DF(d, "MutableList<%s>", t(d, ty->elem));
    case TY_DICT: return DF(d, "MutableMap<%s, %s>", t(d, ty->elem), t(d, ty->value));
    case TY_SET: return DF(d, "MutableSet<%s>", t(d, ty->elem));
    case TY_OPT: return ty->elem->kind == TY_FUNC ? DF(d, "(%s)?", t(d, ty->elem)) : DF(d, "%s?", t(d, ty->elem));
    case TY_VAR: return ty->name;
    case TY_NAMED: {
        if (!ty->nargs) return ty->name;
        IrStrs args = {0};
        for (size_t i = 0; i < ty->nargs; ++i) md_vec_push(&args, t(d, ty->args[i]));
        const char *s = DF(d, "%s<%s>", ty->name, join(d, &args, ", "));
        md_vec_free(&args);
        return s;
    }
    case TY_FUNC: {
        IrStrs ps = {0};
        for (size_t i = 0; i < ty->nargs; ++i) md_vec_push(&ps, t(d, ty->args[i]));
        const char *s = DF(d, "(%s) -> %s", join(d, &ps, ", "), t(d, ty->elem));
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

static bool is_object(Dyn *d, const IrType *ty) { return ty->kind == TY_NAMED && md_map_has(&d->m->classes, ty->name); }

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

/* A float argument: an int one is converted (Kotlin never converts implicitly). */
static const char *dbl(Dyn *d, const IrNode *x) {
    if (ir_teq(x->ty, T_INT)) {
        if (x->k == IR_CONST) return kit_repr_float(d->A, x->cv == CV_BOOL ? (x->b ? 1.0 : 0.0) : (double)x->i);
        return DF(d, "%s.toDouble()", e(d, x, A_));
    }
    return e(d, x, 0);
}

/* x where a value of type `want` is expected: an int literal for a float is written as a float. */
static const char *arg(Dyn *d, const IrNode *x, const IrType *want) {
    if (want && ir_teq(want, T_FLOAT) && ir_teq(x->ty, T_INT)) return dbl(d, x);
    return e(d, x, 0);
}

static const char *binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    bool is_int = ir_teq(ty, T_INT);
    if (IS(op, "/")) {
        const char *a = dbl(d, left);
        return DF(d, "Mdc.div(%s, %s)", a, dbl(d, right));
    }
    if (IS(op, "//")) {
        if (is_int) return DF(d, "Mdc.floordiv(%s, %s)", e(d, left, 0), e(d, right, 0));
        const char *a = dbl(d, left);
        return DF(d, "Mdc.floordivF(%s, %s)", a, dbl(d, right));
    }
    if (IS(op, "%")) {
        if (is_int) return DF(d, "Mdc.mod(%s, %s)", e(d, left, 0), e(d, right, 0));
        const char *a = dbl(d, left);
        return DF(d, "Mdc.modF(%s, %s)", a, dbl(d, right));
    }
    if (IS(op, "**")) {
        if (is_int) return DF(d, "Mdc.ipow(%s, %s)", e(d, left, 0), e(d, right, 0));
        const char *a = dbl(d, left);
        return DF(d, "Math.pow(%s, %s)", a, dbl(d, right));
    }
    if (IS(op, "+") && ty->kind == TY_LIST) return DF(d, "Mdc.concat(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "*") && ir_teq(ty, T_STR)) return DF(d, "Mdc.repeat(%s, %s)", e(d, left, 0), e(d, right, 0));
    int p = kit_prec(op);
    return DF(d, "%s %s %s", e(d, left, p), op, e(d, right, p + 1));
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

/* Mdc.<n>(o, *a) */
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
        return dx(DF(d, "%s.size.toLong()", e(d, a0, A_)), A_);
    }
    if (IS(n, "repr")) return dx(DF(d, "Mdc.repr(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set")) return dx(DF(d, "%s.toMutableSet()", e(d, a0, A_)), A_);
    if (IS(n, "set_items")) return dx(DF(d, "%s.toMutableList()", e(d, a0, A_)), A_);
    if (IS(n, "str")) return dx(DF(d, "Mdc.str(%s)", e(d, a0, 0)), A_);
    if (IS(n, "int")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.parseInt(%s)", e(d, a0, 0)), A_);
        if (ir_teq(a0->ty, T_BOOL)) return dx(DF(d, "(if (%s) 1L else 0L)", e(d, a0, 0)), A_);
        if (ir_teq(a0->ty, T_INT)) return e_(d, a0);
        return dx(DF(d, "%s.toLong()", e(d, a0, A_)), A_);
    }
    if (IS(n, "float")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.parseFloat(%s)", e(d, a0, 0)), A_);
        if (a0->k == IR_CONST && (a0->cv == CV_INT || a0->cv == CV_BOOL))     /* bool is an int in Python */
            return dx(kit_repr_float(d->A, a0->cv == CV_BOOL ? (a0->b ? 1.0 : 0.0) : (double)a0->i), A_);
        if (ir_teq(a0->ty, T_FLOAT)) return e_(d, a0);
        return dx(DF(d, "%s.toDouble()", e(d, a0, A_)), A_);
    }
    if (IS(n, "abs")) return dx(DF(d, "Math.abs(%s)", e(d, a0, 0)), A_);
    if (IS(n, "enum_name")) return dx(DF(d, "%s.name", e(d, a0, A_)), A_);
    if (IS(n, "enum_value")) return dx(DF(d, "%s.mdcValue", e(d, a0, A_)), A_);
    if (IS(n, "floor") || IS(n, "ceil")) return dx(DF(d, "%s(%s).toLong()", n, dbl(d, a0)), A_);
    if (in_list(MATH_FUNCS, n)) {
        IrStrs vs = {0};
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&vs, dbl(d, a->items[i]));
        DEx r = dx(DF(d, "Mdc.%s(%s)", n, join(d, &vs, ", ")), A_);
        md_vec_free(&vs);
        return r;
    }
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return dx(DF(d, "Mdc.%sOf(%s)", n, e(d, a0, 0)), A_);
        IrStrs vs = {0};
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&vs, arg(d, a->items[i], x->ty));
        DEx r = dx(DF(d, "Mdc.%s(%s)", n, join(d, &vs, ", ")), A_);
        md_vec_free(&vs);
        return r;
    }
    if (IS(n, "sum")) return dx(DF(d, "%s.sum()", e(d, a0, A_)), A_);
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
            const char *s0 = dbl(d, a0);
            return dx(DF(d, "Mdc.roundTo(%s, %s)", s0, e(d, a->items[1], 0)), A_);
        }
        return dx(DF(d, "Mdc.roundInt(%s)", dbl(d, a0)), A_);
    }
    if (IS(n, "some")) return e_(d, a0);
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
        static const char *const simple[][2] = {{"upper", "uppercase()"}, {"lower", "lowercase()"}, {"strip", "trim()"},
                                                {"lstrip", "trimStart()"}, {"rstrip", "trimEnd()"}};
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
            return dx(DF(d, "%s.joinToString(%s)", s0, e(d, o, 0)), A_);
        }
        dyn_unimplemented(d, DF(d, "str.%s", n));
    }
    if (IS(x->recv, "list")) {
        if (IS(n, "append")) return dx(DF(d, "%s.add(%s)", O, arg(d, a0, o->ty->elem)), A_);
        if (IS(n, "extend")) return dx(DF(d, "%s.addAll(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "clear") || IS(n, "reverse")) return dx(DF(d, "%s.%s()", O, n), A_);
        if (IS(n, "insert") || IS(n, "pop") || IS(n, "sort") || IS(n, "remove") || IS(n, "index") || IS(n, "count"))
            return rt_call(d, n, o, a);
        dyn_unimplemented(d, DF(d, "list.%s", n));
    }
    if (IS(x->recv, "set")) {
        static const char *const simple[][2] = {{"add", "add"}, {"discard", "remove"}, {"clear", "clear"}, {"update", "addAll"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) return dx(DF(d, "%s.%s(%s)", O, simple[i][1], args_of(d, a)), A_);
        if (IS(n, "issubset")) {
            const char *s0 = e(d, a0, A_);
            return dx(DF(d, "%s.containsAll(%s)", s0, e(d, o, 0)), A_);
        }
        if (IS(n, "issuperset")) return dx(DF(d, "%s.containsAll(%s)", O, e(d, a0, 0)), A_);
        const char *so = e(d, o, 0);
        if (IS(n, "remove")) return dx(DF(d, "Mdc.setRemove(%s, %s)", so, e(d, a0, 0)), A_);
        return dx(DF(d, "Mdc.%s(%s, %s)", n, so, e(d, a0, 0)), A_);
    }
    if (IS(n, "get")) {
        const char *so = e(d, o, 0), *s0 = e(d, a0, 0);
        return dx(DF(d, "Mdc.getOr(%s, %s, %s)", so, s0, arg(d, a->items[1], o->ty->value)), A_);
    }
    if (IS(n, "keys")) return dx(DF(d, "%s.keys.toMutableList()", O), A_);
    if (IS(n, "values")) return dx(DF(d, "%s.values.toMutableList()", O), A_);
    if (IS(n, "pop")) {
        const char *so = e(d, o, 0);
        return dx(DF(d, "Mdc.popKey(%s, %s)", so, e(d, a0, 0)), A_);
    }
    if (IS(n, "clear")) return dx(DF(d, "%s.clear()", O), A_);
    dyn_unimplemented(d, DF(d, "dict.%s", n));
}

static const char *fstring(Dyn *d, const IrNode *x) {
    MdBuf out = {0};
    md_buf_put(&out, "\"");
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            const char *s = kstr(d, part->text);
            md_buf_putn(&out, s + 1, strlen(s) - 2);
        } else if (part->spec && *part->spec) {
            size_t len = strlen(part->spec);
            const char *digits = len >= 2 ? md_format(d->A, "%.*s", (int)(len - 2), part->spec + 1) : "";
            md_buf_put(&out, DF(d, "${Mdc.fixed(%s, %s)}", dbl(d, part->expr), digits));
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
        case CV_NONE: return dx("null", A_);
        case CV_BOOL: return dx(x->b ? "true" : "false", A_);
        case CV_INT:
            if (!ir_teq(x->ty, T_FLOAT) && x->i == INT64_MIN) return dx("Long.MIN_VALUE", A_);     /* no such literal */
            if (!ir_teq(x->ty, T_FLOAT)) return dx(DF(d, "%lldL", (long long)x->i), x->i >= 0 ? A_ : PREC_NEG);
            return dx(kit_repr_float(d->A, (double)x->i), x->i >= 0 ? A_ : PREC_NEG);
        case CV_FLOAT:
            if (isnan(x->f)) return dx("Double.NaN", A_);
            if (isinf(x->f)) return dx(x->f > 0 ? "Double.POSITIVE_INFINITY" : "Double.NEGATIVE_INFINITY", A_);
            return dx(kit_repr_float(d->A, x->f), x->f >= 0 ? A_ : PREC_NEG);
        case CV_STR: return dx(kstr(d, x->s), A_);
        }
        break;
    case IR_NAME: return dx(IS(x->kind, "self") ? "this" : ident(d, x->id), A_);
    case IR_FIELDGET: return dx(DF(d, "%s.%s", e(d, x->obj, A_), ident(d, x->name)), A_);
    case IR_ENUMMEMBER: return dx(DF(d, "%s.%s", x->enum_, x->member), A_);
    case IR_NEW: {
        IrFields order = {0};
        ctor_order(d, x->cls, &order);
        IrStrs args = {0};      /* the rest: Kotlin default arguments */
        for (size_t i = 0; i < x->args.count && i < order.count; ++i) md_vec_push(&args, arg(d, x->args.items[i], order.items[i]->type));
        const char *targs = "";
        if (x->targs.count) {
            IrStrs ts = {0};
            for (size_t i = 0; i < x->targs.count; ++i) md_vec_push(&ts, t(d, x->targs.items[i]));
            targs = DF(d, "<%s>", join(d, &ts, ", "));
            md_vec_free(&ts);
        }
        DEx r = dx(DF(d, "%s%s(%s)", x->cls, targs, join(d, &args, ", ")), A_);
        md_vec_free(&args);
        md_vec_free(&order);
        return r;
    }
    case IR_CALL: {
        const IrFunc *f = md_map_get(&d->m->funcs, x->func);
        IrStrs args = {0};
        for (size_t i = 0; i < x->args.count; ++i) {
            if (f && i >= f->params.count) break;
            md_vec_push(&args, arg(d, x->args.items[i], f ? f->params.items[i]->type : NULL));
        }
        DEx r = dx(DF(d, "%s(%s)", ident(d, x->func), join(d, &args, ", ")), A_);
        md_vec_free(&args);
        return r;
    }
    case IR_METHODCALL: {
        int r = op_row(x->method);
        if (r >= 0) {
            const char *op = OPS[r][2];
            int p = kit_prec(op);
            const char *l = e(d, x->obj, p);
            return dx(DF(d, "%s %s %s", l, op, e(d, x->args.items[0], p + 1)), p);
        }
        if (IS(x->method, "__str__")) return dx(DF(d, "%s.toString()", e(d, x->obj, A_)), A_);
        const char *o = e(d, x->obj, A_);
        return dx(DF(d, "%s.%s(%s)", o, method_name(d, x->method), args_of(d, &x->args)), A_);
    }
    case IR_STATICCALL: return dx(DF(d, "%s.%s(%s)", x->cls, ident(d, x->method), args_of(d, &x->args)), A_);
    case IR_SUPERCALL:
        if (IS(x->method, "__str__")) return dx("super.toString()", A_);
        return dx(DF(d, "super.%s(%s)", method_name(d, x->method), args_of(d, &x->args)), A_);
    case IR_BUILTIN: return builtin(d, x);
    case IR_BUILTINMETHOD: return bmethod(d, x);
    case IR_BINOP: {
        const char *s = binop(d, x->op, x->left, x->right, x->ty);
        bool simple = (IS(x->op, "+") || IS(x->op, "-") || IS(x->op, "*")) && !kit_one_call(s, "Mdc.");
        return dx(s, simple ? kit_prec(x->op) : A_);
    }
    case IR_COMPARE: {
        const IrType *lt = x->left->ty, *rt = x->right->ty;
        int p = PREC_CMP;
        if (IS(x->op, "in") || IS(x->op, "not in")) {
            const char *l = e(d, x->left, p + 1);
            return dx(DF(d, "%s %s %s", l, IS(x->op, "in") ? "in" : "!in", e(d, x->right, p + 1)), p);
        }
        bool li = ir_teq(lt, T_INT), lf = ir_teq(lt, T_FLOAT), ri = ir_teq(rt, T_INT), rf = ir_teq(rt, T_FLOAT);
        if ((li && rf) || (lf && ri)) {
            const char *l = li ? dbl(d, x->left) : e(d, x->left, p + 1);
            return dx(DF(d, "%s %s %s", l, x->op, ri ? dbl(d, x->right) : e(d, x->right, p + 1)), p);
        }
        if ((IS(x->op, "==") || IS(x->op, "!=")) && is_object(d, lt) && !is_record_t(d, lt)) {
            const char *l = e(d, x->left, p + 1);
            return dx(DF(d, "%s %s %s", l, IS(x->op, "==") ? "===" : "!==", e(d, x->right, p + 1)), p);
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
        const char *lo = x->lo ? e(d, x->lo, 0) : "null";
        const char *hi = x->hi ? e(d, x->hi, 0) : "null";
        return dx(DF(d, "Mdc.slice%s(%s, %s, %s)", IS(x->recv, "str") ? "Str" : "", e(d, x->obj, 0), lo, hi), A_);
    }
    case IR_LISTLIT:
    case IR_SETLIT: {
        IrStrs vs = {0};
        for (size_t i = 0; i < x->elems.count; ++i) md_vec_push(&vs, arg(d, x->elems.items[i], x->ty->elem));
        DEx r = dx(DF(d, "%s<%s>(%s)", x->k == IR_LISTLIT ? "mutableListOf" : "mutableSetOf", t(d, x->ty->elem), join(d, &vs, ", ")), A_);
        md_vec_free(&vs);
        return r;
    }
    case IR_DICTLIT: {
        const char *kt = t(d, x->ty->elem), *vt = t(d, x->ty->value);
        IrStrs pairs = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            /* `to` is an infix call: it binds tighter than comparisons, `&&` and `||`, so those go in parentheses */
            const IrNode *kx = x->keys.items[i], *vx = x->values.items[i];
            const char *k = arg(d, kx, x->ty->elem), *v = arg(d, vx, x->ty->value);
            if (e_(d, kx).p < PREC_ADD) k = DF(d, "(%s)", k);
            if (e_(d, vx).p < PREC_ADD) v = DF(d, "(%s)", v);
            md_vec_push(&pairs, DF(d, "%s to %s", k, v));
        }
        DEx r = dx(DF(d, "mutableMapOf<%s, %s>(%s)", kt, vt, join(d, &pairs, ", ")), A_);
        md_vec_free(&pairs);
        return r;
    }
    case IR_FSTRING: return dx(fstring(d, x), A_);
    case IR_ISNONE: return dx(DF(d, "%s %s null", e(d, x->operand, PREC_CMP + 1), x->negate ? "!=" : "=="), PREC_CMP);
    case IR_UNWRAP: return dx(DF(d, "%s!!", e(d, x->operand, A_)), A_);
    case IR_UPCAST: return e_(d, x->operand);
    case IR_LISTCOMP: {
        const char *src;
        if (x->iter->k == IR_BUILTIN && IS(x->iter->name, "range")) src = e(d, x->iter, 0);
        else if (ir_teq(x->iter->ty, T_STR)) src = DF(d, "Mdc.chars(%s)", e(d, x->iter, 0));
        else src = e(d, x->iter, A_);
        const char *v = ident(d, x->var);
        const char *out = src;
        if (x->cond) out = DF(d, "%s.filter { %s -> %s }", out, v, e(d, x->cond, 0));
        return dx(DF(d, "%s.map { %s -> %s }.toMutableList()", out, v, arg(d, x->elem, x->ty->elem)), A_);
    }
    case IR_LAMBDA: {
        if (x->ref) return dx(DF(d, "::%s", ident(d, x->ref)), A_);
        IrStrs ps = {0};
        for (size_t i = 0; i < x->params.count; ++i)
            md_vec_push(&ps, DF(d, "%s: %s", ident(d, x->params.items[i]->name), t(d, x->params.items[i]->type)));
        const char *params = join(d, &ps, ", ");
        md_vec_free(&ps);
        const char *body = !ir_teq(x->ty->elem, T_NONE) ? arg(d, x->lbody, x->ty->elem) : e(d, x->lbody, 0);
        return dx(*params ? DF(d, "{ %s -> %s }", params, body) : DF(d, "{ %s }", body), A_);
    }
    case IR_CALLVALUE: {
        const char *f = x->callee->k == IR_NAME ? e(d, x->callee, A_) : DF(d, "(%s)", e(d, x->callee, 0));
        return dx(DF(d, "%s(%s)", f, args_of(d, &x->args)), A_);
    }
    case IR_ERRORMESSAGE: return dx(DF(d, "%s.message", ident(d, x->var)), A_);
    case IR_COPYOF: {
        if (x->ty->kind == TY_SET) return dx(DF(d, "%s.toMutableSet()", e(d, x->operand, A_)), A_);
        const IrType *inner = x->ty->kind == TY_LIST ? x->ty->elem : x->ty->value;
        if (ir_is_collection(inner)) return dx(DF(d, "Mdc.copy(%s)", e(d, x->operand, 0)), A_);
        return dx(DF(d, "%s.%s()", e(d, x->operand, A_), x->ty->kind == TY_LIST ? "toMutableList" : "toMutableMap"), A_);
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

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *o = e(d, target->obj, A_), *i = e(d, target->index, 0);
        DW(d, DF(d, "%s[%s] = %s", o, i, e(d, value, 0)));
    } else if (target->k == IR_INDEX) {
        const char *o = e(d, target->obj, 0), *i = e(d, target->index, 0);
        DW(d, DF(d, "Mdc.setAt(%s, %s, %s)", o, i, e(d, value, 0)));
    } else {
        const char *tg = e(d, target, 0);
        DW(d, DF(d, "%s = %s", tg, e(d, value, 0)));
    }
}

static void stmt(Dyn *d, const IrNode *s) {
    KWriter *w = d->w;
    switch (s->k) {
    case IR_VARDECL:
        DW(d, DF(d, "%s %s: %s = %s", s->mutable_ ? "var" : "val", ident(d, s->name), t(d, s->vtype), e(d, s->value, 0)));
        break;
    case IR_ASSIGN: assign(d, s->target, s->value); break;
    case IR_AUGASSIGN: {
        const IrNode *tg = s->target;
        if (tg->k == IR_INDEX) {
            IrNode *raw = ir_node(d->A, IR_RAW, s->line, tg->ty);
            raw->code = binop(d, s->op, tg, s->value, tg->ty);
            raw->prec = A_;
            assign(d, tg, raw);
        } else if (IS(s->op, "+") && tg->ty->kind == TY_LIST) {
            const char *l = e(d, tg, A_);
            DW(d, DF(d, "%s.addAll(%s)", l, e(d, s->value, 0)));
        } else if (IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*")) {
            const char *l = e(d, tg, 0);
            DW(d, DF(d, "%s %s= %s", l, s->op, e(d, s->value, 0)));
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
    case IR_WHILE:
        DW(d, DF(d, "while (%s) {", e(d, s->cond, 0)));
        indented(d, &s->body);
        DW(d, "}");
        break;
    case IR_FORRANGE: {
        /* Kotlin's loop variable is a val: when the body gives it a new value, the loop names a hidden variable and
         * the body starts with a var copy (that value lasts until the next step, as in Python) */
        const char *var = ident(d, s->var);
        bool hidden = kit_range_hidden(s);
        const char *v = hidden ? DF(d, "mdc_%s", var) : var;
        int64_t k = s->step_const;
        if (s->has_step_const && k > 0) {
            const char *step = k == 1 ? "" : DF(d, " step %lld", (long long)k);
            const char *a = e(d, s->start, PREC_ADD);
            DW(d, DF(d, "for (%s in %s until %s%s) {", v, a, e(d, s->stop, PREC_ADD), step));
        } else if (s->has_step_const) {
            /* `until` is empty at Long.MIN_VALUE, but stop + 1 would wrap around at Long.MAX_VALUE: a stop that is not
             * a constant goes through Mdc.downUntil */
            const char *step = k == -1 ? "" : DF(d, " step %llu", 0ULL - (unsigned long long)k);
            if (kit_const_bound(s->stop)) {
                const char *a = e(d, s->start, PREC_ADD), *last;
                if (s->stop->k == IR_CONST) last = DF(d, "%lldL", (long long)s->stop->i + 1);
                else last = DF(d, "%s + 1", e(d, s->stop, PREC_ADD));
                DW(d, DF(d, "for (%s in %s downTo %s%s) {", v, a, last, step));
            } else {
                const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0);
                DW(d, DF(d, "for (%s in Mdc.downUntil(%s, %s)%s) {", v, a, b, step));
            }
        } else {
            const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0);
            DW(d, DF(d, "for (%s in Mdc.range(%s, %s, %s)) {", v, a, b, e(d, s->step, 0)));
        }
        kw_in(w);
        if (hidden) DW(d, DF(d, "var %s = %s", var, v));
        block(d, &s->body);
        kw_out(w);
        DW(d, "}");
        break;
    }
    case IR_FOREACH: {
        const char *it = e(d, s->iter, A_);
        if (IS(s->kind, "items")) {
            DW(d, DF(d, "for ((%s, %s) in %s) {", ident(d, s->vars.items[0]), ident(d, s->vars.items[1]), it));
        } else {
            const char *src = IS(s->kind, "str") ? DF(d, "Mdc.chars(%s)", e(d, s->iter, 0))
                              : IS(s->kind, "keys") ? DF(d, "%s.keys", it)
                              : IS(s->kind, "values") ? DF(d, "%s.values", it) : it;
            DW(d, DF(d, "for (%s in %s) {", ident(d, s->vars.items[0]), src));
        }
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_BREAK: DW(d, "break"); break;
    case IR_CONTINUE: DW(d, "continue"); break;
    case IR_RETURN: DW(d, s->value ? DF(d, "return %s", e(d, s->value, 0)) : "return"); break;
    case IR_ASSERT: {
        const char *msg = s->msg ? DF(d, "\"assertion failed: \" + %s", e(d, s->msg, 0)) : "\"assertion failed\"";
        DW(d, DF(d, "if (!(%s)) Mdc.panic(%s)", e(d, s->cond, 0), msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "throw MdcError(%s)", e(d, s->msg, 0))); break;
    case IR_TRY:
        DW(d, "try {");
        indented(d, &s->body);
        DW(d, DF(d, "} catch (%s: MdcError) {", ident(d, s->var && *s->var ? s->var : "mdcError")));
        indented(d, &s->handler);
        DW(d, "}");
        break;
    case IR_MATCH: {
        DW(d, DF(d, "when (%s) {", e(d, s->subject, 0)));
        kw_in(w);
        bool has_else = false;
        for (size_t i = 0; i < s->cases.count; ++i) {
            if (!s->cases.items[i].name) has_else = true;
            const IrList *body = s->cases.items[i].body;
            bool seen = false;
            for (size_t j = 0; j < i && !seen; ++j) seen = s->cases.items[j].body == body;
            if (seen) continue;
            IrStrs names = {0};
            bool is_else = false;
            for (size_t j = 0; j < s->cases.count; ++j) {
                if (s->cases.items[j].body != body) continue;
                if (s->cases.items[j].name) md_vec_push(&names, DF(d, "%s.%s", s->enum_, s->cases.items[j].name));
                else is_else = true;
            }
            DW(d, DF(d, "%s -> {", is_else ? "else" : join(d, &names, ", ")));
            md_vec_free(&names);
            indented(d, body);
            DW(d, "}");
        }
        if (!has_else) {
            /* the cases cover every member, or there is an `else -> {}` */
            const IrEnum *en = md_map_get(&d->m->enums, s->enum_);
            bool all = true;
            for (size_t i = 0; en && i < en->members.count && all; ++i) {
                bool found = false;
                for (size_t j = 0; j < s->cases.count && !found; ++j) found = IS(s->cases.items[j].name, en->members.items[i].name);
                all = found;
            }
            for (size_t j = 0; en && j < s->cases.count && all; ++j) {
                bool found = false;
                for (size_t i = 0; i < en->members.count && !found; ++i) found = IS(s->cases.items[j].name, en->members.items[i].name);
                all = found;
            }
            if (!all) DW(d, "else -> {}");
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

static const char *sig(Dyn *d, const IrFunc *f, const IrClass *owner) {
    const char *tp = f->tparams.count ? DF(d, "<%s> ", join(d, &f->tparams, ", ")) : "";
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i)
        md_vec_push(&ps, DF(d, "%s: %s", ident(d, f->params.items[i]->name), t(d, f->params.items[i]->type)));
    const char *params = join(d, &ps, ", ");
    md_vec_free(&ps);
    const char *ret = IS(f->name, "__str__") ? "String" : t(d, f->ret);
    const char *mods = owner && op_row(f->name) >= 0 ? "operator " : "";
    return DF(d, "%sfun %s%s(%s)%s", mods, tp, method_name(d, f->name), params, IS(ret, "Unit") ? "" : DF(d, ": %s", ret));
}

/* Kotlin parameters are read-only: one the body reassigns gets a local copy. */
static void prologue(Dyn *d, const IrFunc *f) {
    for (size_t i = 0; i < f->params.count; ++i) {
        const char *n = f->params.items[i]->name;
        if (md_map_has(&f->reassigned, n)) DW(d, DF(d, "var %s = %s", ident(d, n), ident(d, n)));
    }
}

static bool overridden(Dyn *d, const char *cls, const char *method) {
    return md_map_has(&KT(d)->overridden, DF(d, "%s\t%s", cls, method));
}

static void method(Dyn *d, const IrClass *c, const IrFunc *f, bool first) {
    if (!first) kw_empty(d->w);
    doc(d, f->doc);
    const char *mods = "";
    if (f->abstract) mods = "abstract ";
    else if (IS(f->name, "__str__") || f->overrides) mods = "override ";
    else if (overridden(d, c->name, f->name)) mods = "open ";
    if (f->abstract) {
        DW(d, DF(d, "%s%s", mods, sig(d, f, c)));
        return;
    }
    DW(d, DF(d, "%s%s {", mods, sig(d, f, c)));
    kw_in(d->w);
    prologue(d, f);
    block(d, &f->body);
    kw_out(d->w);
    DW(d, "}");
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
            cond = DF(d, "%s.isEmpty()", v);
        } else if (IS(kind, "lo")) {
            cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", bound(d, f, f->lo));
        } else if (IS(kind, "hi")) {
            cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", bound(d, f, f->hi));
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&parts, DF(d, "%s != %s", v, kstr(d, f->one_of.items[j])));
            cond = join(d, &parts, " && ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if (%s) throw MdcError(%s)", cond, kstr(d, rs.items[i].message)));
    }
    md_vec_free(&rs);
}

static bool inherits_str(Dyn *d, const IrClass *c) {
    IrClass *owner = NULL;
    return ir_find_method(d->m, c->name, "__str__", &owner, NULL) && !IS(owner->name, c->name);
}

static void cls(Dyn *d, const IrClass *c) {
    KWriter *w = d->w;
    const char *tp = c->tparams.count ? DF(d, "<%s>", join(d, &c->tparams, ", ")) : "";
    doc(d, c->doc);
    if (ir_is_interface(c)) {
        IrStrs ifs = {0};
        for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&ifs, t(d, c->interfaces.items[i]));
        const char *ext = ifs.count ? DF(d, " : %s", join(d, &ifs, ", ")) : "";
        md_vec_free(&ifs);
        DW(d, DF(d, "interface %s%s%s {", c->name, tp, ext));
        kw_in(w);
        md_map_each(&c->methods, me) DW(d, sig(d, me->value, c));
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
        return;
    }
    bool record = ir_is_record(c);
    bool assigned = c->post_init != NULL;
    IrFields order = {0};
    ctor_order(d, c->name, &order);
    IrStrs params = {0};
    for (size_t i = 0; i < order.count; ++i) {
        const IrField *f = order.items[i];
        bool own = false;
        for (size_t j = 0; j < c->fields.count && !own; ++j) own = IS(c->fields.items[j]->name, f->name);
        const char *kw = own ? (assigned || !record ? "var " : "val ") : "";
        const char *dflt = f->default_ ? DF(d, " = %s", arg(d, f->default_, f->type)) : "";
        md_vec_push(&params, DF(d, "%s%s: %s%s", kw, ident(d, f->name), t(d, f->type), dflt));
    }
    md_vec_free(&order);
    IrStrs supers = {0};
    if (c->base) {
        IrFields base = {0};
        ctor_order(d, c->base->name, &base);
        IrStrs names = {0};
        for (size_t i = 0; i < base.count; ++i) md_vec_push(&names, ident(d, base.items[i]->name));
        md_vec_push(&supers, DF(d, "%s(%s)", t(d, c->base), join(d, &names, ", ")));
        md_vec_free(&names);
        md_vec_free(&base);
    }
    for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&supers, t(d, c->interfaces.items[i]));
    const char *ext = supers.count ? DF(d, " : %s", join(d, &supers, ", ")) : "";
    md_vec_free(&supers);
    const char *kind = record && params.count ? "data class"
                       : c->abstract ? "abstract class"
                       : md_map_has(&KT(d)->open_classes, c->name) ? "open class" : "class";
    DW(d, DF(d, "%s %s%s(%s)%s {", kind, c->name, tp, join(d, &params, ", "), ext));
    md_vec_free(&params);
    kw_in(w);
    KitRules checks = {0};
    kit_rule_checks(d->A, c, &checks);
    if (checks.count || c->post_init) {
        DW(d, "init {");
        kw_in(w);
        rules(d, c);
        if (c->post_init) block(d, &c->post_init->body);
        kw_out(w);
        DW(d, "}");
    }
    md_vec_free(&checks);
    bool any_static = false;
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (f->static_) any_static = true;
        else method(d, c, f, false);
    }
    if (md_map_has(&c->methods, "__eq__")) {
        kw_empty(w);
        DW(d, DF(d, "override fun equals(other: Any?) = other is %s%s && mdcEq(other%s)", c->name, c->tparams.count ? "<*>" : "",
                 c->tparams.count ? DF(d, " as %s%s", c->name, tp) : ""));
        kw_empty(w);
        DW(d, "override fun hashCode() = 0");
    }
    if (!md_map_has(&c->methods, "__str__") && !inherits_str(d, c)) {
        IrFields fields = {0};
        ir_all_fields(d->m, c->name, &fields);
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&parts, DF(d, "\"%s=\" + Mdc.repr(%s)", fields.items[i]->name, ident(d, fields.items[i]->name)));
        kw_empty(w);
        if (fields.count) DW(d, DF(d, "override fun toString() = \"%s(\" + %s + \")\"", c->name, join(d, &parts, " + \", \" + ")));
        else DW(d, DF(d, "override fun toString() = \"%s()\"", c->name));
        md_vec_free(&parts);
        md_vec_free(&fields);
    }
    if (any_static) {
        kw_empty(w);
        DW(d, "companion object {");
        kw_in(w);
        bool first = true;
        md_map_each(&c->methods, me) {
            const IrFunc *f = me->value;
            if (!f->static_) continue;
            if (!first) kw_empty(w);
            method(d, c, f, true);
            first = false;
        }
        kw_out(w);
        DW(d, "}");
    }
    kw_out(w);
    DW(d, "}");
    kw_empty(w);
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)A;
    (void)funcs;
    (void)dests;
    (void)out;
}

static const KitPack PACK = {"kotlin", false, glue};

static const char *module(Dyn *d) {
    const IrModule *m = d->m;
    KWriter *w = d->w;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "// Build: kotlinc Main.kt Mdc.kt -include-runtime -d %s.jar && java -jar %s.jar", m->name, m->name));
    DW(d, "@file:Suppress(\"NAME_SHADOWING\", \"UNUSED_VARIABLE\", \"UNUSED_PARAMETER\", \"UNUSED_EXPRESSION\")");
    kw_empty(w);
    IrStrs imports = {0}, native = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "//", "import", false, &imports, &native);
    DW(d, "import kotlin.math.floor");
    DW(d, "import kotlin.math.ceil");
    for (size_t i = 0; i < imports.count; ++i) DW(d, imports.items[i]);
    kw_empty(w);
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        bool simple = ir_teq(k->type, T_INT) || ir_teq(k->type, T_FLOAT) || ir_teq(k->type, T_BOOL) || ir_teq(k->type, T_STR);
        const char *konst = simple && k->value->k == IR_CONST ? "const " : "";
        DW(d, DF(d, "%sval %s: %s = %s", konst, k->name, t(d, k->type), e(d, k->value, 0)));
    }
    if (m->consts.live) kw_empty(w);
    md_map_each(&m->enums, ee) {
        const IrEnum *en = ee->value;
        doc(d, en->doc);
        DW(d, DF(d, "enum class %s(val mdcValue: Long) {", en->name));
        kw_in(w);
        IrStrs members = {0};
        for (size_t i = 0; i < en->members.count; ++i)
            md_vec_push(&members, DF(d, "%s(%lldL)", en->members.items[i].name, (long long)en->members.items[i].value));
        DW(d, DF(d, "%s;", join(d, &members, ", ")));
        md_vec_free(&members);
        kw_empty(w);
        DW(d, DF(d, "override fun toString() = \"%s.\" + name", en->name));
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
        DW(d, DF(d, "%s {", sig(d, f, NULL)));
        kw_in(w);
        prologue(d, f);
        block(d, &f->body);
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
    }
    DW(d, "fun run() {");
    indented(d, &m->main);
    DW(d, "}");
    kw_empty(w);
    bool args = ir_uses_builtin(d->m, "arguments");
    DW(d, args ? "fun main(args: Array<String>) {" : "fun main() {");
    kw_in(w);
    if (args) DW(d, "Mdc.setArgs(args)");
    DW(d, "try {");
    DW(d, "    run()");
    DW(d, "} catch (e: MdcError) {");
    DW(d, "    System.out.flush()");
    DW(d, "    System.err.println(\"error: \" + e.message)");
    DW(d, "    kotlin.system.exitProcess(1)");
    DW(d, "} catch (e: MdcPanic) {");
    DW(d, "    System.out.flush()");
    DW(d, "    System.err.println(\"error: \" + e.message)");
    DW(d, "    kotlin.system.exitProcess(1)");
    DW(d, "}");
    kw_out(w);
    DW(d, "}");
    return kw_text(w);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "Main.kt", module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "Mdc.kt");
}

/* Methods some subclass redefines: those must be `open` (up the whole chain of bases). */
static void find_overridden(Dyn *d, Kt *kt) {
    const IrModule *m = d->m;
    md_map_each(&m->classes, ce) {
        const IrClass *c = ce->value;
        if (!c->base) continue;
        md_map_set(&kt->open_classes, c->base->name, NULL);
        md_map_each(&c->methods, me) md_map_set(&kt->overridden, DF(d, "%s\t%s", c->base->name, me->key), NULL);
    }
    bool changed = true;
    while (changed) {
        changed = false;
        md_map_each(&m->classes, ce) {
            const IrClass *c = ce->value;
            const IrClass *cur = c;
            while (cur->base) {
                const IrClass *base = md_map_get(&m->classes, cur->base->name);
                if (!base) break;
                md_map_each(&c->methods, me) {
                    const char *key = DF(d, "%s\t%s", base->name, me->key);
                    if (md_map_has(&base->methods, me->key) && !md_map_has(&kt->overridden, key)) {
                        md_map_set(&kt->overridden, key, NULL);
                        changed = true;
                    }
                }
                cur = base;
            }
        }
    }
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Kt *kt = md_alloc(A, sizeof *kt);
    memset(kt, 0, sizeof *kt);
    d->lang = kt;
    find_overridden(d, kt);
    d->indent_unit = "    ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *native_sig_text(Dyn *d, const IrFunc *f) { return sig(d, f, NULL); }

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, native_sig_text); }

/* the Java pack's JDK homes (macOS puts a `java` stub on PATH that only says "install a JDK") */
static const char *const HOMES[] = {"JAVA_HOME", "/opt/homebrew/opt/openjdk@21", "/opt/homebrew/opt/openjdk", NULL};

static char *available(const MdHost *host) {
    char *kotlinc = bk_find_tool(host, (const char *const[]){"kotlinc", NULL}, NULL);
    if (!kotlinc) return bk_strdup("no kotlinc on PATH (install Kotlin)");
    free(kotlinc);
    char *java = bk_find_tool(host, (const char *const[]){"java", NULL}, HOMES);
    char *version = java ? host->capture((const char *const[]){java, "-version", NULL}) : NULL;
    free(java);
    if (!version) return bk_strdup("no working Java runtime (Kotlin needs a JDK; set JAVA_HOME)");
    free(version);
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *kotlinc = bk_find_tool(host, (const char *const[]){"kotlinc", NULL}, NULL);
    char *java = bk_find_tool(host, (const char *const[]){"java", NULL}, HOMES);
    const char *kotlinc_ = bk_keep(kotlinc ? kotlinc : "kotlinc");
    const char *java_ = bk_keep(java ? java : "java");
    free(kotlinc);
    free(java);
    const char *jar = bk_keepf("%s.jar", project);
    const char *const *build = bk_argv_concat(bk_argv(kotlinc_, "-nowarn", "-include-runtime", "-d", jar, NULL),
                                              bk_list(out_dir, false, ".kt"));
    return (MdRunCommands){NULL, build, bk_argv(java_, "-jar", bk_keepf("%s/%s", out_dir, jar), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {"kt", NULL};
static const char *const COMPILED_WITH[] = {".kt", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "kotlin", "Kotlin", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, COMPILED_WITH, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
