/* Algodown core -> Dart 3 on the Dart VM: `main.dart` plus the runtime `mdc.dart`, run with `dart run main.dart` (no
 * pub packages). A port of the reference compiler's languages/dart/backend.py.
 *
 * Classes are Dart classes, interfaces abstract classes (`implements`), records classes with `==` and `hashCode`,
 * enums enhanced enums, generics generics, optionals `T?`, lists `List`, dicts map literals (insertion ordered,
 * like Python's), sets set literals, function values `R Function(A)`. `int` is Dart's 64-bit `int`, `float`
 * `double`. Lists and dicts compare by value through `mdc.eq` (Dart's `==` on them is identity). Linked .dart
 * files sit next to the program. */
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
    "assert", "break", "case", "catch", "class", "const", "continue", "default", "do", "else", "enum", "extends",
    "false", "final", "finally", "for", "if", "in", "is", "new", "null", "rethrow", "return", "super", "switch",
    "this", "throw", "true", "try", "var", "void", "while", "with", "abstract", "as", "covariant", "deferred",
    "dynamic", "export", "extension", "external", "factory", "Function", "get", "implements", "import", "interface",
    "late", "library", "mixin", "operator", "part", "required", "set", "static", "typedef", "await", "yield", "async",
    "sync", "mdc", "hashCode", "runtimeType", "toString", "noSuchMethod", "main", "print",
    "int", "double", "bool", "num", "math", "stdout", "stderr", "stdin", "exit", NULL};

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

static const char *const TYPES[] = {"List", "Map", "Set", "String", "Object", "Function", "StringBuffer", NULL};

static const char *ident(Dyn *d, const char *n) {
    return in_list(KEYWORDS, n) || dyn_hides_type(d, n, TYPES) ? DF(d, "%s_", n) : n;
}

static const char *dstr(Dyn *d, const char *s) { return kit_replace(d->A, dyn_json_str(d->A, s), "$", "\\$"); }

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }

/* ------------------------------------------------------------------------------------------------ types */

static const char *t(Dyn *d, const IrType *ty) {
    if (ir_teq(ty, T_INT)) return "int";
    if (ir_teq(ty, T_FLOAT)) return "double";
    if (ir_teq(ty, T_BOOL)) return "bool";
    if (ir_teq(ty, T_STR)) return "String";
    if (ir_teq(ty, T_NONE)) return "void";
    switch (ty->kind) {
    case TY_LIST: return DF(d, "List<%s>", t(d, ty->elem));
    case TY_DICT: return DF(d, "Map<%s, %s>", t(d, ty->elem), t(d, ty->value));
    case TY_SET: return DF(d, "Set<%s>", t(d, ty->elem));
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
        const char *s = DF(d, "%s Function(%s)", t(d, ty->elem), join(d, &ps, ", "));
        md_vec_free(&ps);
        return s;
    }
    default: dyn_unimplemented(d, ty->text ? ty->text : "type");
    }
}

/* Does `==` on this type need mdc.eq (lists, dicts and sets compare by value in Python)? */
static bool deep(const IrType *ty) {
    if (ty->kind == TY_OPT) return deep(ty->elem);
    return ty->kind == TY_LIST || ty->kind == TY_DICT || ty->kind == TY_SET || ty->kind == TY_VAR;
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
    if (IS(op, "/")) return DF(d, "mdc.div(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "//")) return DF(d, "mdc.floordiv%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "%")) return DF(d, "mdc.mod%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "**")) return DF(d, is_int ? "mdc.ipow(%s, %s)" : "mdc.pow(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "+") && ty->kind == TY_LIST) {
        const char *l = e(d, left, A_);
        return DF(d, "<%s>[...%s, ...%s]", t(d, ty->elem), l, e(d, right, A_));
    }
    if (IS(op, "*") && ir_teq(ty, T_STR)) return DF(d, "mdc.repeat(%s, %s)", e(d, left, 0), e(d, right, 0));
    int p = kit_prec(op);
    return DF(d, "%s %s %s", e(d, left, p), op, e(d, right, p + 1));
}

/* A copy of a collection with its nested lists, dicts and sets copied too, keeping their Dart types. */
static const char *copy(Dyn *d, const char *code, const IrType *ty, int depth) {
    const char *v = depth == 0 ? "x" : DF(d, "x%d", depth);
    if (ty->kind == TY_LIST && ir_is_collection(ty->elem))
        return DF(d, "<%s>[for (final %s in %s) %s]", t(d, ty->elem), v, code, copy(d, v, ty->elem, depth + 1));
    if (ty->kind == TY_DICT && ir_is_collection(ty->value)) {
        const char *k = depth == 0 ? "k" : DF(d, "k%d", depth);
        return DF(d, "<%s, %s>{for (final MapEntry(key: %s, value: %s) in %s.entries) %s: %s}", t(d, ty->elem),
                  t(d, ty->value), k, v, code, k, copy(d, v, ty->value, depth + 1));
    }
    const char *kind = ty->kind == TY_LIST ? "List" : ty->kind == TY_SET ? "Set" : "Map";
    return DF(d, "%s.of(%s)", kind, code);
}

static DEx rt_call(Dyn *d, const char *n, const IrNode *o, const IrList *a) {
    IrStrs parts = {0};
    md_vec_push(&parts, e(d, o, 0));
    for (size_t i = 0; i < a->count; ++i) md_vec_push(&parts, e(d, a->items[i], 0));
    DEx r = dx(DF(d, "mdc.%s(%s)", n, join(d, &parts, ", ")), A_);
    md_vec_free(&parts);
    return r;
}

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "print")) return dx(DF(d, "mdc.print([%s])", args_of(d, a)), A_);
    if (IS(n, "read_line")) return dx("mdc.readLine()", A_);
    if (IS(n, "arguments")) return dx("mdc.arguments()", A_);
    if (IS(n, "read_text")) return dx(DF(d, "mdc.readText(%s)", args_of(d, a)), A_);
    if (IS(n, "write_text")) return dx(DF(d, "mdc.writeText(%s)", args_of(d, a)), A_);
    if (IS(n, "file_exists")) return dx(DF(d, "mdc.fileExists(%s)", args_of(d, a)), A_);
    if (IS(n, "len")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc.len(%s)", e(d, a0, 0)), A_);
        return dx(DF(d, "%s.length", e(d, a0, A_)), A_);
    }
    if (IS(n, "repr")) return dx(DF(d, "mdc.repr(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set")) return dx(DF(d, "%s.toSet()", e(d, a0, A_)), A_);
    if (IS(n, "set_items")) return dx(DF(d, "%s.toList()", e(d, a0, A_)), A_);
    if (IS(n, "str")) return dx(DF(d, "mdc.str(%s)", e(d, a0, 0)), A_);
    if (IS(n, "int")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc.parseInt(%s)", e(d, a0, 0)), A_);
        if (ir_teq(a0->ty, T_BOOL)) return dx(DF(d, "(%s ? 1 : 0)", e(d, a0, 1)), A_);
        if (ir_teq(a0->ty, T_INT)) return e_(d, a0);
        return dx(DF(d, "mdc.toInt(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "float")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc.parseFloat(%s)", e(d, a0, 0)), A_);
        if (a0->k == IR_CONST && (a0->cv == CV_INT || a0->cv == CV_BOOL))     /* bool is an int in Python */
            return dx(kit_repr_float(d->A, a0->cv == CV_BOOL ? (a0->b ? 1.0 : 0.0) : (double)a0->i), A_);
        if (ir_teq(a0->ty, T_FLOAT)) return e_(d, a0);
        return dx(DF(d, "%s.toDouble()", e(d, a0, A_)), A_);
    }
    if (IS(n, "abs")) return dx(DF(d, "%s.abs()", e(d, a0, A_)), A_);
    if (IS(n, "enum_name")) return dx(DF(d, "%s.name", e(d, a0, A_)), A_);
    if (IS(n, "enum_value")) return dx(DF(d, "%s.mdcValue", e(d, a0, A_)), A_);
    if (IS(n, "floor") || IS(n, "ceil")) return dx(DF(d, "%s.%s()", e(d, a0, A_), n), A_);
    if (in_list(MATH_FUNCS, n)) return dx(DF(d, "mdc.%s(%s)", n, args_of(d, a)), A_);
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return dx(DF(d, "%s.%s()", e(d, a0, A_), n), A_);
        return dx(DF(d, "<%s>[%s].%s()", t(d, x->ty), args_of(d, a), n), A_);
    }
    if (IS(n, "sum")) return dx(DF(d, "mdc.sum%s(%s)", ir_teq(x->ty, T_INT) ? "Int" : "Float", e(d, a0, 0)), A_);
    if (IS(n, "sorted_by")) {
        const char *s0 = e(d, a0, A_), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "%s.sortedBy(%s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
    }
    if (IS(n, "min_by") || IS(n, "max_by")) {
        const char *s0 = e(d, a0, A_);
        return dx(DF(d, "%s.%.3sBy(%s)", s0, n, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "sorted")) return dx(DF(d, "%s.sorted()", e(d, a0, A_)), A_);
    if (IS(n, "round")) {
        if (a->count == 2) {
            const char *s0 = e(d, a0, 0);
            return dx(DF(d, "mdc.roundTo(%s, %s)", s0, e(d, a->items[1], 0)), A_);
        }
        return dx(DF(d, "mdc.roundInt(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "some")) return e_(d, a0);
    if (IS(n, "range")) {
        const char *s0 = e(d, a0, 0), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "mdc.range(%s, %s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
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
        return dx(DF(d, "mdc.sortBy(%s, %s, %s)", so, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(x->recv, "str")) {
        static const char *const simple[][2] = {{"upper", "toUpperCase()"}, {"lower", "toLowerCase()"},
                                                {"strip", "trim()"}, {"lstrip", "trimLeft()"}, {"rstrip", "trimRight()"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) return dx(DF(d, "%s.%s", O, simple[i][1]), A_);
        if (IS(n, "startswith")) return dx(DF(d, "%s.startsWith(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "endswith")) return dx(DF(d, "%s.endsWith(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "find") || IS(n, "count") || IS(n, "isdigit") || IS(n, "isalpha") || IS(n, "isspace")) return rt_call(d, n, o, a);
        if (IS(n, "replace")) {
            const char *s0 = e(d, a0, 0);
            return dx(DF(d, "%s.replaceAll(%s, %s)", O, s0, e(d, a->items[1], 0)), A_);
        }
        if (IS(n, "split")) {
            if (!a0) return dx(DF(d, "mdc.splitWs(%s)", e(d, o, 0)), A_);
            const char *so = e(d, o, 0);
            return dx(DF(d, "mdc.split(%s, %s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "join")) {
            const char *s0 = e(d, a0, A_);
            return dx(DF(d, "%s.join(%s)", s0, e(d, o, 0)), A_);
        }
        dyn_unimplemented(d, DF(d, "str.%s", n));
    }
    if (IS(x->recv, "list")) {
        if (IS(n, "append")) return dx(DF(d, "%s.add(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "extend")) return dx(DF(d, "%s.addAll(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "clear")) return dx(DF(d, "%s.clear()", O), A_);
        if (IS(n, "count")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "mdc.countOf(%s, %s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "pop")) return dx(DF(d, "%s.pop(%s)", O, args_of(d, a)), A_);
        if (IS(n, "insert") || IS(n, "sort") || IS(n, "remove") || IS(n, "index") || IS(n, "reverse")) return rt_call(d, n, o, a);
        dyn_unimplemented(d, DF(d, "list.%s", n));
    }
    if (IS(x->recv, "set")) {
        static const char *const simple[][2] = {{"add", "add"}, {"discard", "remove"}, {"clear", "clear"},
                                                {"update", "addAll"}, {"union", "union"},
                                                {"intersection", "intersection"}, {"difference", "difference"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) return dx(DF(d, "%s.%s(%s)", O, simple[i][1], args_of(d, a)), A_);
        if (IS(n, "issubset")) {
            const char *s0 = e(d, a0, A_);
            return dx(DF(d, "%s.containsAll(%s)", s0, e(d, o, 0)), A_);
        }
        if (IS(n, "issuperset")) return dx(DF(d, "%s.containsAll(%s)", O, e(d, a0, 0)), A_);
        const char *so = e(d, o, 0);
        if (IS(n, "remove")) return dx(DF(d, "mdc.setRemove(%s, %s)", so, e(d, a0, 0)), A_);
        return dx(DF(d, "mdc.%s(%s, %s)", n, so, e(d, a0, 0)), A_);
    }
    if (IS(n, "get")) {
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "%s.getOr(%s, %s)", O, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "keys") || IS(n, "values")) return dx(DF(d, "%s.%s.toList()", O, n), A_);
    if (IS(n, "pop")) return dx(DF(d, "%s.popKey(%s)", O, e(d, a0, 0)), A_);
    if (IS(n, "clear")) return dx(DF(d, "%s.clear()", O), A_);
    dyn_unimplemented(d, DF(d, "dict.%s", n));
}

static const char *fstring(Dyn *d, const IrNode *x) {
    MdBuf out = {0};
    md_buf_put(&out, "\"");
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            const char *s = dstr(d, part->text);
            md_buf_putn(&out, s + 1, strlen(s) - 2);
        } else if (part->spec && *part->spec) {
            size_t len = strlen(part->spec);
            const char *digits = len >= 2 ? md_format(d->A, "%.*s", (int)(len - 2), part->spec + 1) : "";
            md_buf_put(&out, DF(d, "${mdc.fixed(%s, %s)}", e(d, part->expr, 0), digits));
        } else if (ir_teq(part->expr->ty, T_STR) || ir_teq(part->expr->ty, T_INT)) {
            md_buf_put(&out, DF(d, "${%s}", e(d, part->expr, 0)));
        } else {
            md_buf_put(&out, DF(d, "${mdc.str(%s)}", e(d, part->expr, 0)));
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
            if (!ir_teq(x->ty, T_FLOAT)) return dx(DF(d, "%lld", (long long)x->i), x->i >= 0 ? A_ : PREC_NEG);
            return dx(kit_repr_float(d->A, (double)x->i), x->i >= 0 ? A_ : PREC_NEG);
        case CV_FLOAT:
            if (isnan(x->f)) return dx("double.nan", A_);
            if (isinf(x->f)) return dx(x->f > 0 ? "double.infinity" : "double.negativeInfinity", A_);
            return dx(kit_repr_float(d->A, x->f), x->f >= 0 ? A_ : PREC_NEG);
        case CV_STR: return dx(dstr(d, x->s), A_);
        }
        break;
    case IR_NAME: return dx(IS(x->kind, "self") ? "this" : ident(d, x->id), A_);
    case IR_FIELDGET: return dx(DF(d, "%s.%s", e(d, x->obj, A_), ident(d, x->name)), A_);
    case IR_ENUMMEMBER: return dx(DF(d, "%s.%s", x->enum_, x->member), A_);
    case IR_NEW: {
        const char *targs = "";
        if (x->targs.count) {
            IrStrs ts = {0};
            for (size_t i = 0; i < x->targs.count; ++i) md_vec_push(&ts, t(d, x->targs.items[i]));
            targs = DF(d, "<%s>", join(d, &ts, ", "));
            md_vec_free(&ts);
        }
        return dx(DF(d, "%s%s(%s)", x->cls, targs, args_of(d, &x->args)), A_);
    }
    case IR_CALL: return dx(DF(d, "%s(%s)", ident(d, x->func), args_of(d, &x->args)), A_);
    case IR_METHODCALL: {
        const char *op = op_of(x->method);
        if (op) {
            int p = kit_prec(op) ? kit_prec(op) : PREC_CMP;
            const char *l = e(d, x->obj, p);
            return dx(DF(d, "%s %s %s", l, op, e(d, x->args.items[0], p + 1)), p);
        }
        if (IS(x->method, "__str__")) return dx(DF(d, "%s.toString()", e(d, x->obj, A_)), A_);
        const char *name = IS(x->method, "__eq__") ? "mdcEq" : ident(d, x->method);
        const char *o = e(d, x->obj, A_);
        return dx(DF(d, "%s.%s(%s)", o, name, args_of(d, &x->args)), A_);
    }
    case IR_STATICCALL: return dx(DF(d, "%s.%s(%s)", x->cls, ident(d, x->method), args_of(d, &x->args)), A_);
    case IR_SUPERCALL: {
        if (IS(x->method, "__str__")) return dx("super.toString()", A_);
        const char *op = op_of(x->method);
        if (op) return dx(DF(d, "super %s %s", op, e(d, x->args.items[0], A_)), PREC_CMP);
        const char *name = IS(x->method, "__eq__") ? "mdcEq" : ident(d, x->method);
        return dx(DF(d, "super.%s(%s)", name, args_of(d, &x->args)), A_);
    }
    case IR_BUILTIN: return builtin(d, x);
    case IR_BUILTINMETHOD: return bmethod(d, x);
    case IR_BINOP: {
        const char *s = binop(d, x->op, x->left, x->right, x->ty);
        bool simple = (IS(x->op, "+") || IS(x->op, "-") || IS(x->op, "*")) && !kit_one_call(s, "mdc.");
        return dx(s, simple ? kit_prec(x->op) : A_);
    }
    case IR_COMPARE: {
        const IrType *lt = x->left->ty, *rt = x->right->ty;
        int p = PREC_CMP;
        if (IS(x->op, "in") || IS(x->op, "not in")) {
            const char *s;
            if (rt->kind == TY_DICT) {
                const char *r = e(d, x->right, A_);
                s = DF(d, "%s.containsKey(%s)", r, e(d, x->left, 0));
            } else if (rt->kind == TY_LIST && deep(rt->elem)) {
                const char *r = e(d, x->right, 0);
                s = DF(d, "mdc.contains(%s, %s)", r, e(d, x->left, 0));
            } else {
                const char *r = e(d, x->right, A_);
                s = DF(d, "%s.contains(%s)", r, e(d, x->left, 0));
            }
            bool neg = IS(x->op, "not in");
            return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
        }
        if ((IS(x->op, "==") || IS(x->op, "!=")) && (deep(lt) || deep(rt))) {
            const char *l = e(d, x->left, 0);
            const char *s = DF(d, "mdc.eq(%s, %s)", l, e(d, x->right, 0));
            bool neg = IS(x->op, "!=");
            return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
        }
        if (ir_teq(lt, T_STR) && !IS(x->op, "==") && !IS(x->op, "!=")) {
            const char *l = e(d, x->left, 0);
            return dx(DF(d, "mdc.strCmp(%s, %s) %s 0", l, e(d, x->right, 0), x->op), p);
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
        const char *c = e(d, x->cond, 1), *a = e(d, x->then_x, 1);
        return dx(DF(d, "%s ? %s : %s", c, a, e(d, x->else_x, 1)), 0);
    }
    case IR_INDEX:
        if (IS(x->recv, "str")) {
            const char *o = e(d, x->obj, 0);
            return dx(DF(d, "mdc.charAt(%s, %s)", o, e(d, x->index, 0)), A_);
        } else {
            const char *o = e(d, x->obj, A_);
            return dx(DF(d, "%s.at(%s)", o, e(d, x->index, 0)), A_);
        }
    case IR_SLICE: {
        const char *lo = x->lo ? e(d, x->lo, 0) : "null";
        const char *hi = x->hi ? e(d, x->hi, 0) : "null";
        if (IS(x->recv, "str")) return dx(DF(d, "mdc.sliceStr(%s, %s, %s)", e(d, x->obj, 0), lo, hi), A_);
        return dx(DF(d, "%s.slice(%s, %s)", e(d, x->obj, A_), lo, hi), A_);
    }
    case IR_LISTLIT: return dx(DF(d, "<%s>[%s]", t(d, x->ty->elem), args_of(d, &x->elems)), A_);
    case IR_SETLIT: return dx(DF(d, "<%s>{%s}", t(d, x->ty->elem), args_of(d, &x->elems)), A_);
    case IR_DICTLIT: {
        const char *kt = t(d, x->ty->elem), *vt = t(d, x->ty->value);
        IrStrs pairs = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = e(d, x->keys.items[i], 0);
            md_vec_push(&pairs, DF(d, "%s: %s", k, e(d, x->values.items[i], 0)));
        }
        DEx r = dx(DF(d, "<%s, %s>{%s}", kt, vt, join(d, &pairs, ", ")), A_);
        md_vec_free(&pairs);
        return r;
    }
    case IR_FSTRING: return dx(fstring(d, x), A_);
    case IR_ISNONE: return dx(DF(d, "%s %s null", e(d, x->operand, PREC_CMP + 1), x->negate ? "!=" : "=="), PREC_CMP);
    case IR_UNWRAP: return dx(DF(d, "%s!", e(d, x->operand, A_)), A_);
    case IR_UPCAST: return e_(d, x->operand);
    case IR_LISTCOMP: {
        const char *src = ir_teq(x->iter->ty, T_STR) ? DF(d, "mdc.chars(%s)", e(d, x->iter, 0)) : e(d, x->iter, 0);
        const char *v = ident(d, x->var);
        const char *cond = x->cond ? DF(d, " if (%s)", e(d, x->cond, 0)) : "";
        return dx(DF(d, "<%s>[for (final %s in %s)%s %s]", t(d, x->ty->elem), v, src, cond, e(d, x->elem, 0)), A_);
    }
    case IR_LAMBDA: {
        if (x->ref) return dx(ident(d, x->ref), A_);
        IrStrs ps = {0};
        for (size_t i = 0; i < x->params.count; ++i)
            md_vec_push(&ps, DF(d, "%s %s", t(d, x->params.items[i]->type), ident(d, x->params.items[i]->name)));
        DEx r = dx(DF(d, "(%s) => %s", join(d, &ps, ", "), e(d, x->lbody, 0)), 0);
        md_vec_free(&ps);
        return r;
    }
    case IR_CALLVALUE: {
        const char *f = e(d, x->callee, A_);
        if (x->callee->k != IR_NAME) f = DF(d, "(%s)", f);
        return dx(DF(d, "%s(%s)", f, args_of(d, &x->args)), A_);
    }
    case IR_ERRORMESSAGE: return dx(DF(d, "%s.message", ident(d, x->var)), A_);
    case IR_COPYOF: return dx(copy(d, e(d, x->operand, 0), x->ty, 0), A_);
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
        DW(d, DF(d, "%s[%s] = %s;", o, i, e(d, value, 0)));
    } else if (target->k == IR_INDEX) {
        const char *o = e(d, target->obj, A_), *i = e(d, target->index, 0);
        DW(d, DF(d, "%s.setAt(%s, %s);", o, i, e(d, value, 0)));
    } else {
        const char *tg = e(d, target, 0);
        DW(d, DF(d, "%s = %s;", tg, e(d, value, 0)));
    }
}

static void stmt(Dyn *d, const IrNode *s) {
    KWriter *w = d->w;
    switch (s->k) {
    case IR_VARDECL:
        DW(d, DF(d, "%s%s %s = %s;", s->mutable_ ? "" : "final ", t(d, s->vtype), ident(d, s->name), e(d, s->value, 0)));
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
            DW(d, DF(d, "%s.addAll(%s);", l, e(d, s->value, 0)));
        } else if ((IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*")) && scalar) {
            const char *l = e(d, tg, 0);
            DW(d, DF(d, "%s %s= %s;", l, s->op, e(d, s->value, 0)));
        } else {
            const char *l = e(d, tg, 0);
            DW(d, DF(d, "%s = %s;", l, binop(d, s->op, tg, s->value, tg->ty)));
        }
        break;
    }
    case IR_EXPRSTMT: DW(d, DF(d, "%s;", e(d, s->expr, 0))); break;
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
        /* Python evaluates the bounds once; a new value given to the variable lasts until the next step. A step that
         * could pass the end of `int`, where `v += step` would wrap around, is guarded. */
        const char *v = IS(s->var, "_") ? "_i" : ident(d, s->var);
        int64_t k = s->step_const;
        bool hidden = kit_range_hidden(s);
        if (s->has_step_const) {
            const char *h = hidden ? DF(d, "mdc_%s", v) : v;
            const char *inc = k == 1 ? DF(d, "%s++", h)
                              : k == -1 ? DF(d, "%s--", h)
                              : k > 0 ? DF(d, "%s += %lld", h, (long long)k)
                                      : DF(d, "%s -= %llu", h, 0ULL - (unsigned long long)k);
            const char *a = e(d, s->start, 0), *b = e(d, s->stop, PREC_CMP + 1), *more = "";
            if (kit_range_stores(s, s->stop)) {
                more = DF(d, ", %s_stop = %s", h, e(d, s->stop, 0));
                b = DF(d, "%s_stop", h);
            }
            if (kit_range_wraps(s))
                inc = k > 0 ? DF(d, "%s = %s > 9223372036854775807 - %lld ? %s : %s + %lld", h, h, (long long)k, b, h,
                                 (long long)k)
                            : DF(d, "%s = %s < -9223372036854775808 + %llu ? %s : %s - %llu", h, h,
                                 0ULL - (unsigned long long)k, b, h, 0ULL - (unsigned long long)k);
            DW(d, DF(d, "for (var %s = %s%s; %s %s %s; %s) {", h, a, more, h, k > 0 ? "<" : ">", b, inc));
            kw_in(w);
            if (hidden) DW(d, DF(d, "var %s = %s;", v, h));
        } else {
            const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0);
            DW(d, DF(d, "for (%s %s in mdc.range(%s, %s, %s)) {", hidden ? "var" : "final", v, a, b, e(d, s->step, 0)));
            kw_in(w);
        }
        block(d, &s->body);
        kw_out(w);
        DW(d, "}");
        break;
    }
    case IR_FOREACH: {
        const char *it = e(d, s->iter, A_);
        if (IS(s->kind, "items")) {
            const char *k = ident(d, s->vars.items[0]);
            DW(d, DF(d, "for (final MapEntry(key: %s, value: %s) in %s.entries) {", k, ident(d, s->vars.items[1]), it));
        } else {
            const char *src = IS(s->kind, "str") ? DF(d, "mdc.chars(%s)", e(d, s->iter, 0))
                              : IS(s->kind, "keys") ? DF(d, "%s.keys", it)
                              : IS(s->kind, "values") ? DF(d, "%s.values", it) : it;
            DW(d, DF(d, "for (final %s in %s) {", ident(d, s->vars.items[0]), src));
        }
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_BREAK: DW(d, "break;"); break;
    case IR_CONTINUE: DW(d, "continue;"); break;
    case IR_RETURN: DW(d, s->value ? DF(d, "return %s;", e(d, s->value, 0)) : "return;"); break;
    case IR_ASSERT: {
        const char *msg = s->msg ? DF(d, "'assertion failed: ' + %s", e(d, s->msg, 0)) : "'assertion failed'";
        DW(d, DF(d, "if (!(%s)) throw MdcPanic(%s);", e(d, s->cond, 0), msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "throw MdcError(%s);", e(d, s->msg, 0))); break;
    case IR_TRY:
        DW(d, "try {");
        indented(d, &s->body);
        DW(d, DF(d, "} on MdcError%s {", s->var && *s->var ? DF(d, " catch (%s)", ident(d, s->var)) : ""));
        indented(d, &s->handler);
        DW(d, "}");
        break;
    case IR_MATCH: {
        if (kit_match_breaks(s)) {         /* `break` must leave the loop, not the switch */
            IrList lowered = {0};
            kit_lower_match(d->A, s, &lowered);
            block(d, &lowered);
            md_vec_free(&lowered);
            break;
        }
        DW(d, DF(d, "switch (%s) {", e(d, s->subject, 0)));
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
            DW(d, DF(d, "%s:", any ? "default" : DF(d, "case %s", join(d, &names, " || "))));
            md_vec_free(&names);
            kw_in(w);
            block(d, body);
            if (!body->count) DW(d, "break;");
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
            if (!same) {
                DW(d, "default:");
                DW(d, "  break;");
            }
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
    kit_doc_comment(d->A, text, "///", &lines);
    for (size_t i = 0; i < lines.count; ++i) DW(d, lines.items[i]);
    md_vec_free(&lines);
}

static const char *sig(Dyn *d, const IrFunc *f) {
    const char *tp = f->tparams.count ? DF(d, "<%s>", join(d, &f->tparams, ", ")) : "";
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i)
        md_vec_push(&ps, DF(d, "%s %s", t(d, f->params.items[i]->type), ident(d, f->params.items[i]->name)));
    const char *params = join(d, &ps, ", ");
    md_vec_free(&ps);
    if (IS(f->name, "__str__")) return "String toString()";
    const char *op = op_of(f->name);
    if (op) return DF(d, "%s operator %s(%s)", t(d, f->ret), op, params);
    const char *name = IS(f->name, "__eq__") ? "mdcEq" : ident(d, f->name);
    return DF(d, "%s%s %s%s(%s)", f->static_ ? "static " : "", t(d, f->ret), name, tp, params);
}

static void method(Dyn *d, const IrFunc *f) {
    kw_empty(d->w);
    doc(d, f->doc);
    if (IS(f->name, "__str__") || f->overrides) DW(d, "@override");
    if (f->abstract) {
        DW(d, DF(d, "%s;", sig(d, f)));
        return;
    }
    DW(d, DF(d, "%s {", sig(d, f)));
    indented(d, &f->body);
    DW(d, "}");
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

static void rules(Dyn *d, const IrClass *c) {
    KitRules rs = {0};
    kit_rule_checks(d->A, c, &rs);
    for (size_t i = 0; i < rs.count; ++i) {
        const IrField *f = rs.items[i].field;
        const char *kind = rs.items[i].kind;
        const char *v = DF(d, "this.%s", ident(d, f->name));
        const char *cond;
        if (IS(kind, "required")) {
            cond = DF(d, "%s.isEmpty", v);
        } else if (IS(kind, "lo")) {
            cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", kit_bound(d->A, f, f->lo));
        } else if (IS(kind, "hi")) {
            cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", kit_bound(d->A, f, f->hi));
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&parts, DF(d, "%s != %s", v, dstr(d, f->one_of.items[j])));
            cond = join(d, &parts, " && ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if (%s) throw MdcError(%s);", cond, dstr(d, rs.items[i].message)));
    }
    md_vec_free(&rs);
}

static void cls(Dyn *d, const IrClass *c) {
    KWriter *w = d->w;
    const char *tp = c->tparams.count ? DF(d, "<%s>", join(d, &c->tparams, ", ")) : "";
    doc(d, c->doc);
    if (ir_is_interface(c)) {
        IrStrs ifs = {0};
        for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&ifs, t(d, c->interfaces.items[i]));
        const char *ext = ifs.count ? DF(d, " implements %s", join(d, &ifs, ", ")) : "";
        md_vec_free(&ifs);
        DW(d, DF(d, "abstract class %s%s%s {", c->name, tp, ext));
        kw_in(w);
        md_map_each(&c->methods, me) DW(d, DF(d, "%s;", sig(d, me->value)));
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
        return;
    }
    bool record = ir_is_record(c);
    const char *ext = c->base ? DF(d, " extends %s", t(d, c->base)) : "";
    const char *impl = "";
    if (c->interfaces.count) {
        IrStrs ifs = {0};
        for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&ifs, t(d, c->interfaces.items[i]));
        impl = DF(d, " implements %s", join(d, &ifs, ", "));
        md_vec_free(&ifs);
    }
    DW(d, DF(d, "%sclass %s%s%s%s {", c->abstract ? "abstract " : "", c->name, tp, ext, impl));
    kw_in(w);
    const char *final = record && !c->post_init ? "final " : "";
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "%s%s %s;", final, t(d, c->fields.items[i]->type), ident(d, c->fields.items[i]->name)));
    kw_empty(w);
    /* constructor: own fields without a default are `this.x`; one with a default is an optional parameter (null: use
     * the default), so a default may be any expression, not only a constant */
    IrFields order = {0};
    ctor_order(d, c->name, &order);
    IrStrs req = {0}, opt = {0}, inits = {0};
    for (size_t i = 0; i < order.count; ++i) {
        const IrField *f = order.items[i];
        bool own = false;
        for (size_t j = 0; j < c->fields.count && !own; ++j) own = IS(c->fields.items[j]->name, f->name);
        const char *n = ident(d, f->name);
        if (!f->default_) {
            md_vec_push(&req, own ? DF(d, "this.%s", n) : DF(d, "%s %s", t(d, f->type), n));
        } else if (f->default_->k == IR_CONST && f->default_->cv == CV_NONE) {
            md_vec_push(&opt, own ? DF(d, "this.%s", n) : DF(d, "%s %s", t(d, f->type), n));
        } else {
            const char *ptype = f->type->kind == TY_OPT ? t(d, f->type) : DF(d, "%s?", t(d, f->type));
            md_vec_push(&opt, DF(d, "%s %s", ptype, n));
            if (own) md_vec_push(&inits, DF(d, "%s = %s ?? %s", n, n, e(d, f->default_, 0)));
        }
    }
    md_vec_free(&order);
    if (c->base) {
        IrFields border = {0};
        ctor_order(d, c->base->name, &border);
        IrStrs names = {0};
        for (size_t i = 0; i < border.count; ++i) md_vec_push(&names, ident(d, border.items[i]->name));
        md_vec_push(&inits, DF(d, "super(%s)", join(d, &names, ", ")));
        md_vec_free(&names);
        md_vec_free(&border);
    }
    const char *params = join(d, &req, ", ");
    if (opt.count) params = DF(d, "%s%s[%s]", params, req.count ? ", " : "", join(d, &opt, ", "));
    const char *head = DF(d, "%s(%s)%s", c->name, params, inits.count ? DF(d, " : %s", join(d, &inits, ", ")) : "");
    md_vec_free(&req);
    md_vec_free(&opt);
    md_vec_free(&inits);
    KitRules checks = {0};
    kit_rule_checks(d->A, c, &checks);
    if (checks.count || c->post_init) {
        DW(d, DF(d, "%s {", head));
        kw_in(w);
        rules(d, c);
        if (c->post_init) block(d, &c->post_init->body);
        kw_out(w);
        DW(d, "}");
    } else {
        DW(d, DF(d, "%s;", head));
    }
    md_vec_free(&checks);
    md_map_each(&c->methods, me) method(d, me->value);
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (record) {
        kw_empty(w);
        DW(d, "@override");
        if (md_map_has(&c->methods, "__eq__")) {
            DW(d, DF(d, "bool operator ==(Object other) => other is %s%s && mdcEq(other);", c->name, tp));
            kw_empty(w);
            DW(d, "@override");
            DW(d, "int get hashCode => 0;");
        } else {
            IrStrs parts = {0}, hashed = {0};
            for (size_t i = 0; i < fields.count; ++i) {
                const char *n = ident(d, fields.items[i]->name);
                md_vec_push(&parts, DF(d, "mdc.eq(%s, other.%s)", n, n));
                if (!ir_is_collection(fields.items[i]->type)) md_vec_push(&hashed, n);
            }
            const char *cond = parts.count ? DF(d, " && %s", join(d, &parts, " && ")) : "";
            DW(d, DF(d, "bool operator ==(Object other) => other is %s%s%s;", c->name, tp, cond));
            kw_empty(w);
            DW(d, "@override");
            DW(d, DF(d, "int get hashCode => Object.hashAll([%s]);", join(d, &hashed, ", ")));
            md_vec_free(&parts);
            md_vec_free(&hashed);
        }
    } else if (md_map_has(&c->methods, "__eq__")) {
        kw_empty(w);
        DW(d, "@override");
        DW(d, DF(d, "bool operator ==(Object other) => other is %s%s && mdcEq(other);", c->name, tp));
        kw_empty(w);
        DW(d, "@override");
        DW(d, "int get hashCode => 0;");
    }
    if (!md_map_has(&c->methods, "__str__") && !inherits_str(d, c)) {
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&parts, DF(d, "%s=${mdc.repr(%s)}", fields.items[i]->name, ident(d, fields.items[i]->name)));
        kw_empty(w);
        DW(d, "@override");
        DW(d, DF(d, "String toString() => '%s(%s)';", c->name, join(d, &parts, ", ")));
        md_vec_free(&parts);
    }
    md_vec_free(&fields);
    kw_out(w);
    DW(d, "}");
    kw_empty(w);
}

static bool ends_with(const char *s, const char *suffix) {
    size_t n = strlen(s), k = strlen(suffix);
    return n >= k && strcmp(s + n - k, suffix) == 0;
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i)
        if (ends_with(dests->items[i], ".dart")) md_vec_push(out, md_format(A, "import '%s';", dests->items[i]));
}

static const KitPack PACK = {"dart", false, glue};

static const char *module(Dyn *d) {
    const IrModule *m = d->m;
    KWriter *w = d->w;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, "// Run: dart run main.dart");
    DW(d, "// ignore_for_file: non_constant_identifier_names, unused_local_variable, prefer_function_declarations_over_variables");
    IrStrs imports = {0}, native = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "//", "import", false, &imports, &native);
    DW(d, "import 'dart:io';");
    DW(d, "import 'dart:math' as math;");
    kw_empty(w);
    DW(d, "import 'mdc.dart' as mdc;");
    DW(d, "import 'mdc.dart' show MdcError, MdcPanic;");
    for (size_t i = 0; i < imports.count; ++i) DW(d, imports.items[i]);
    kw_empty(w);
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        bool simple = ir_teq(k->type, T_INT) || ir_teq(k->type, T_FLOAT) || ir_teq(k->type, T_BOOL) || ir_teq(k->type, T_STR);
        const char *kw = simple && k->value->k == IR_CONST ? "const" : "final";
        DW(d, DF(d, "%s %s %s = %s;", kw, t(d, k->type), k->name, e(d, k->value, 0)));
    }
    if (m->consts.live) kw_empty(w);
    md_map_each(&m->enums, ee) {
        const IrEnum *en = ee->value;
        doc(d, en->doc);
        DW(d, DF(d, "enum %s {", en->name));
        kw_in(w);
        IrStrs members = {0};
        for (size_t i = 0; i < en->members.count; ++i)
            md_vec_push(&members, DF(d, "%s(%lld)", en->members.items[i].name, (long long)en->members.items[i].value));
        DW(d, DF(d, "%s;", join(d, &members, ", ")));
        md_vec_free(&members);
        kw_empty(w);
        DW(d, DF(d, "const %s(this.mdcValue);", en->name));
        kw_empty(w);
        DW(d, "final int mdcValue;");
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
        DW(d, DF(d, "%s {", sig(d, f)));
        indented(d, &f->body);
        DW(d, "}");
        kw_empty(w);
    }
    DW(d, "void run() {");
    indented(d, &m->main);
    DW(d, "}");
    kw_empty(w);
    bool args = ir_uses_builtin(d->m, "arguments");
    DW(d, args ? "void main(List<String> args) {" : "void main() {");
    kw_in(w);
    if (args) DW(d, "mdc.setArgs(args);");
    DW(d, "try {");
    DW(d, "  run();");
    DW(d, "} on MdcError catch (e) {");
    DW(d, "  stderr.writeln('error: ${e.message}');");
    DW(d, "  exitCode = 1;");
    DW(d, "} on MdcPanic catch (e) {");
    DW(d, "  stderr.writeln('error: ${e.message}');");
    DW(d, "  exitCode = 1;");
    DW(d, "}");
    kw_out(w);
    DW(d, "}");
    return kw_text(w);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "main.dart", module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.dart");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    d->indent_unit = "  ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *native_sig_text(Dyn *d, const IrFunc *f) { return sig(d, f); }

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, native_sig_text); }

static char *available(const MdHost *host) {
    char *dart = bk_find_tool(host, (const char *const[]){"dart", NULL}, NULL);
    if (!dart) return bk_strdup("no dart on PATH (install the Dart SDK)");
    free(dart);
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)project;
    (void)extra;
    bk_cmd_reset();
    char *dart = bk_find_tool(host, (const char *const[]){"dart", NULL}, NULL);
    const char *tool = bk_keep(dart ? dart : "dart");
    free(dart);
    return (MdRunCommands){NULL, NULL, bk_argv(tool, "run", bk_keepf("%s/main.dart", out_dir), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", "print", NULL};
static const char *const TAGS[] = {NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "dart", "Dart", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
