/* Algodown core -> TypeScript (runs directly on Node 22.18+, which strips the types). A port of the reference compiler's
 * languages/typescript/backend.py; with ALGODOWN_JS defined it is the JavaScript pack (languages/javascript): the
 * same code without the types.
 *
 * `int` is a bigint (exact and unbounded, like Python), `float` a number, `dict` a Map (insertion ordered),
 * optionals `T | null`, enums classes with one static instance per member. Classes, abstract classes, interfaces
 * and generics map one to one. Only type syntax Node can erase is used. */
#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#if defined(ALGODOWN_JS)
#define TYPED false
#define EXT "js"
#define PACK_NAME "javascript"
#else
#define TYPED true
#define EXT "ts"
#define PACK_NAME "typescript"
#endif

#define A_ PREC_ATOM

static const char *const MATH_FUNCS[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                         "sinh", "cosh", "tanh", "atan2", NULL};
static const char *const NAMES[][2] = {
    {"__add__", "opAdd"}, {"__sub__", "opSub"}, {"__mul__", "opMul"}, {"__truediv__", "opDiv"}, {"__lt__", "opLt"},
    {"__le__", "opLe"}, {"__gt__", "opGt"}, {"__ge__", "opGe"}, {"__eq__", "mdcEq"}, {"__str__", "mdcStr"}};

/* A class can't have a field or another method called `constructor`. */
static const char *member(const char *name) { return IS(name, "constructor") ? "constructor_" : name; }

static const char *mname(const char *name) {
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    return member(name);
}

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

/* What strict-mode modules reserve, the two names they can't bind, and the runtime's name. */
static const char *const KEYWORDS[] = {
    "arguments", "await", "break", "case", "catch", "class", "const", "continue", "debugger", "default", "delete", "do",
    "else", "enum", "eval", "export", "extends", "false", "finally", "for", "function", "if", "implements", "import", "in",
    "instanceof", "interface", "let", "mdc", "new", "null", "package", "private", "protected", "public", "return", "static", "super",
    "switch", "this", "throw", "true", "try", "typeof", "var", "void", "while", "with", "yield", NULL};

/* A variable or function with such a name gets a trailing underscore: `case` -> `case_`. Fields and methods keep theirs. */
static const char *const TYPES[] = {"Array", "BigInt", "Error", "Map", "Math", "Number", "Object", "Set", "String", NULL};

static const char *ident(Dyn *d, const char *n) {
    return in_list(KEYWORDS, n) || dyn_hides_type(d, n, TYPES) ? DF(d, "%s_", n) : n;
}

static const char *js(Dyn *d, const char *s) { return dyn_json_str(d->A, s); }

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }

/* ------------------------------------------------------------------------------------------------ types */

static const char *t(Dyn *d, const IrType *ty);

/* `: type` after a name (nothing in JavaScript). */
static const char *ann(Dyn *d, const IrType *ty) {
    (void)d, (void)ty;   /* unused in JavaScript, where TYPED is 0 */
    return TYPED ? DF(d, ": %s", t(d, ty)) : "";
}

/* `<T, U>` after a generic name (nothing in JavaScript). */
static const char *tps(Dyn *d, const IrStrs *names) {
    (void)d;
    return names->count && TYPED ? DF(d, "<%s>", join(d, names, ", ")) : "";
}

static const char *t(Dyn *d, const IrType *ty) {
    if (ir_teq(ty, T_INT)) return "bigint";
    if (ir_teq(ty, T_FLOAT)) return "number";
    if (ir_teq(ty, T_BOOL)) return "boolean";
    if (ir_teq(ty, T_STR)) return "string";
    if (ir_teq(ty, T_NONE)) return "void";
    switch (ty->kind) {
    case TY_LIST: return ty->elem->kind != TY_OPT ? DF(d, "%s[]", t(d, ty->elem)) : DF(d, "Array<%s>", t(d, ty->elem));
    case TY_DICT: return DF(d, "Map<%s, %s>", t(d, ty->elem), t(d, ty->value));
    case TY_SET: return DF(d, "Set<%s>", t(d, ty->elem));
    case TY_OPT: return DF(d, "%s | null", t(d, ty->elem));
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
        for (size_t i = 0; i < ty->nargs; ++i) md_vec_push(&ps, DF(d, "p%zu: %s", i, t(d, ty->args[i])));
        const char *s = DF(d, "((%s) => %s)", join(d, &ps, ", "), t(d, ty->elem));
        md_vec_free(&ps);
        return s;
    }
    default: dyn_unimplemented(d, ty->text ? ty->text : "type");
    }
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
    if (is_int && (IS(op, "+") || IS(op, "-") || IS(op, "*"))) {
        const char *fn = IS(op, "+") ? "iadd" : IS(op, "-") ? "isub" : "imul";
        const char *l = e(d, left, 0);
        return DF(d, "mdc.%s(%s, %s)", fn, l, e(d, right, 0));
    }
    if (IS(op, "/")) return DF(d, "mdc.div(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "//")) return DF(d, "mdc.floordiv%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "%")) return DF(d, "mdc.mod%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "**")) {
        if (is_int) return DF(d, "mdc.ipow(%s, %s)", e(d, left, 0), e(d, right, 0));
        return DF(d, "%s ** %s", e(d, left, A_), e(d, right, A_));
    }
    if (IS(op, "+") && ty->kind == TY_LIST) return DF(d, "[...%s, ...%s]", e(d, left, A_), e(d, right, A_));
    if (IS(op, "*") && ir_teq(ty, T_STR)) return DF(d, "mdc.repeat(%s, %s)", e(d, left, 0), e(d, right, 0));
    int p = kit_prec(op);
    return DF(d, "%s %s %s", e(d, left, p), op, e(d, right, p + 1));
}

static bool starts(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

static bool is_record_t(Dyn *d, const IrType *ty) {
    if (ty->kind != TY_NAMED) return false;
    const IrClass *c = md_map_get(&d->m->classes, ty->name);
    return c && ir_is_record(c);
}

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "print")) return dx(DF(d, "mdc.print(%s)", args_of(d, a)), A_);
    if (IS(n, "read_line")) return dx("mdc.readLine()", A_);
    if (IS(n, "arguments")) return dx("mdc.programArguments()", A_);
    if (IS(n, "read_text")) return dx(DF(d, "mdc.readText(%s)", args_of(d, a)), A_);
    if (IS(n, "write_text")) return dx(DF(d, "mdc.writeText(%s)", args_of(d, a)), A_);
    if (IS(n, "file_exists")) return dx(DF(d, "mdc.fileExists(%s)", args_of(d, a)), A_);
    if (IS(n, "len")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc.len(%s)", e(d, a0, 0)), A_);
        if (a0->ty->kind == TY_DICT || a0->ty->kind == TY_SET) return dx(DF(d, "BigInt(%s.size)", e(d, a0, A_)), A_);
        return dx(DF(d, "BigInt(%s.length)", e(d, a0, A_)), A_);
    }
    if (IS(n, "repr")) return dx(DF(d, "mdc.repr(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set")) return dx(DF(d, "new Set(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set_items")) return dx(DF(d, "[...%s]", e(d, a0, A_)), A_);
    if (IS(n, "str")) return dx(DF(d, "mdc.str(%s)", e(d, a0, 0)), A_);
    if (IS(n, "int")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc.parseInt(%s)", e(d, a0, 0)), A_);
        if (ir_teq(a0->ty, T_BOOL)) return dx(DF(d, "(%s ? 1n : 0n)", e(d, a0, A_)), A_);
        if (ir_teq(a0->ty, T_INT)) return dx(e(d, a0, 0), A_);
        return dx(DF(d, "mdc.toInt(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "float")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc.parseFloat(%s)", e(d, a0, 0)), A_);
        if (a0->k == IR_CONST && (a0->cv == CV_INT || a0->cv == CV_BOOL))     /* bool is an int in Python */
            return dx(kit_repr_float(d->A, a0->cv == CV_BOOL ? (a0->b ? 1.0 : 0.0) : (double)a0->i), A_);
        return dx(DF(d, "Number(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "abs")) return dx(DF(d, ir_teq(a0->ty, T_INT) ? "mdc.abs(%s)" : "Math.abs(%s)", e(d, a0, 0)), A_);
    if (IS(n, "enum_name")) return dx(DF(d, "%s.name", e(d, a0, 0)), A_);
    if (IS(n, "enum_value")) return dx(DF(d, "%s.value", e(d, a0, 0)), A_);
    if (IS(n, "floor") || IS(n, "ceil")) return dx(DF(d, "BigInt(Math.%s(%s))", n, e(d, a0, 0)), A_);
    if (in_list(MATH_FUNCS, n)) return dx(DF(d, "mdc.math(Math.%s(%s))", n, args_of(d, a)), A_);
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return dx(DF(d, "mdc.%sOf(%s)", n, e(d, a0, 0)), A_);
        return dx(DF(d, "mdc.%s(%s)", n, args_of(d, a)), A_);
    }
    if (IS(n, "sum")) return dx(DF(d, "mdc.sum%s(%s)", ir_teq(x->ty, T_INT) ? "Int" : "Float", e(d, a0, 0)), A_);
    if (IS(n, "sorted_by")) {
        const char *s0 = e(d, a0, 0), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "mdc.sortedBy(%s, %s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
    }
    if (IS(n, "min_by") || IS(n, "max_by")) {
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "mdc.%.3sBy(%s, %s)", n, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "sorted")) return dx(DF(d, "mdc.sorted(%s)", e(d, a0, 0)), A_);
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
    if (IS(n, "sort_by")) {
        const char *so = e(d, o, 0), *s0 = e(d, a0, 0);
        return dx(DF(d, "mdc.sortBy(%s, %s, %s)", so, s0, e(d, a->items[1], 0)), A_);
    }
    const char *O = e(d, o, A_);
    if (IS(x->recv, "str")) {
        static const char *const simple[][2] = {
            {"upper", "toUpperCase()"}, {"lower", "toLowerCase()"}, {"lstrip", "trimStart()"}, {"rstrip", "trimEnd()"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) return dx(DF(d, "%s.%s", O, simple[i][1]), A_);
        if (IS(n, "strip")) return dx(DF(d, "mdc.strip(%s)", e(d, o, 0)), A_);
        if (IS(n, "startswith")) return dx(DF(d, "%s.startsWith(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "endswith")) return dx(DF(d, "%s.endsWith(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "find") || IS(n, "count")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "mdc.%s(%s, %s)", n, so, e(d, a0, 0)), A_);
        }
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
        if (IS(n, "isdigit")) return dx(DF(d, "/^\\d+$/.test(%s)", e(d, o, 0)), A_);
        if (IS(n, "isalpha")) return dx(DF(d, "/^\\p{L}+$/u.test(%s)", e(d, o, 0)), A_);
        if (IS(n, "isspace")) return dx(DF(d, "/^\\s+$/.test(%s)", e(d, o, 0)), A_);
        dyn_unimplemented(d, DF(d, "str.%s", n));
    }
    if (IS(x->recv, "list")) {
        if (IS(n, "append")) return dx(DF(d, "%s.push(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "extend")) return dx(DF(d, "%s.push(...%s)", O, e(d, a0, A_)), A_);
        if (IS(n, "clear")) return dx(DF(d, "%s.length = 0", O), A_);
        if (IS(n, "reverse")) return dx(DF(d, "%s.reverse()", O), A_);
        if (IS(n, "insert") || IS(n, "pop") || IS(n, "sort") || IS(n, "remove") || IS(n, "index")) {
            IrStrs parts = {0};
            md_vec_push(&parts, e(d, o, 0));
            for (size_t i = 0; i < a->count; ++i) md_vec_push(&parts, e(d, a->items[i], 0));
            DEx r = dx(DF(d, "mdc.%s(%s)", n, join(d, &parts, ", ")), A_);
            md_vec_free(&parts);
            return r;
        }
        if (IS(n, "count")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "mdc.countOf(%s, %s)", so, e(d, a0, 0)), A_);
        }
        dyn_unimplemented(d, DF(d, "list.%s", n));
    }
    if (IS(x->recv, "set")) {
        static const char *const simple[][2] = {{"add", "add"}, {"discard", "delete"}, {"clear", "clear"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) return dx(DF(d, "%s.%s(%s)", O, simple[i][1], args_of(d, a)), A_);
        /* n.capitalize() */
        char *cap = md_format(d->A, "%s", n);
        for (char *p = cap; *p; ++p) *p = (char)(p == cap ? toupper((unsigned char)*p) : tolower((unsigned char)*p));
        const char *so = e(d, o, 0);
        return dx(DF(d, "mdc.set%s(%s, %s)", cap, so, e(d, a0, 0)), A_);
    }
    if (IS(n, "get")) {
        const char *so = e(d, o, 0), *s0 = e(d, a0, 0);
        return dx(DF(d, "mdc.getOr(%s, %s, %s)", so, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "keys") || IS(n, "values")) return dx(DF(d, "[...%s.%s()]", O, n), A_);
    if (IS(n, "pop")) {
        const char *so = e(d, o, 0);
        return dx(DF(d, "mdc.popKey(%s, %s)", so, e(d, a0, 0)), A_);
    }
    if (IS(n, "clear")) return dx(DF(d, "%s.clear()", O), A_);
    dyn_unimplemented(d, DF(d, "dict.%s", n));
}

static const char *fstring(Dyn *d, const IrNode *x) {
    MdBuf out = {0};
    md_buf_put(&out, "`");
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            const char *s = kit_replace(d->A, part->text, "\\", "\\\\");
            s = kit_replace(d->A, s, "`", "\\`");
            s = kit_replace(d->A, s, "${", "\\${");
            md_buf_put(&out, s);
        } else if (part->spec && *part->spec) {
            size_t len = strlen(part->spec);
            const char *digits = len >= 2 ? md_format(d->A, "%.*s", (int)(len - 2), part->spec + 1) : "";
            md_buf_put(&out, DF(d, "${mdc.fixed(%s, %sn)}", e(d, part->expr, 0), digits));
        } else if (ir_teq(part->expr->ty, T_STR)) {
            md_buf_put(&out, DF(d, "${%s}", e(d, part->expr, 0)));
        } else {
            md_buf_put(&out, DF(d, "${mdc.str(%s)}", e(d, part->expr, 0)));
        }
    }
    md_buf_put(&out, "`");
    return md_buf_take(&out, d->A);
}

static DEx e_(Dyn *d, const IrNode *x) {
    switch (x->k) {
    case IR_RAW: return dx(x->code, A_);
    case IR_CONST:
        switch (x->cv) {
        case CV_NONE: return dx("null", A_);
        case CV_BOOL: return dx(x->b ? "true" : "false", A_);
        case CV_INT: return dx(DF(d, "%lldn", (long long)x->i), x->i >= 0 ? A_ : PREC_NEG);
        case CV_FLOAT: {
            if (isinf(x->f)) return dx(x->f > 0 ? "Infinity" : "-Infinity", A_);
            if (isnan(x->f)) return dx("NaN", A_);
            return dx(kit_repr_float(d->A, x->f), x->f >= 0 ? A_ : PREC_NEG);
        }
        case CV_STR: return dx(js(d, x->s), A_);
        }
        break;
    case IR_NAME: return dx(IS(x->kind, "self") ? "this" : ident(d, x->id), A_);
    case IR_FIELDGET: return dx(DF(d, "%s.%s", e(d, x->obj, A_), member(x->name)), A_);
    case IR_ENUMMEMBER: return dx(DF(d, "%s.%s", x->enum_, x->member), A_);
    case IR_NEW: {
        const char *targs = "";
        if (x->targs.count && TYPED) {
            IrStrs ts = {0};
            for (size_t i = 0; i < x->targs.count; ++i) md_vec_push(&ts, t(d, x->targs.items[i]));
            targs = DF(d, "<%s>", join(d, &ts, ", "));
            md_vec_free(&ts);
        }
        return dx(DF(d, "new %s%s(%s)", x->cls, targs, args_of(d, &x->args)), A_);
    }
    case IR_CALL: return dx(DF(d, "%s(%s)", ident(d, x->func), args_of(d, &x->args)), A_);
    case IR_METHODCALL: {
        const char *o = e(d, x->obj, A_);
        return dx(DF(d, "%s.%s(%s)", o, mname(x->method), args_of(d, &x->args)), A_);
    }
    case IR_STATICCALL: return dx(DF(d, "%s.%s(%s)", x->cls, x->method, args_of(d, &x->args)), A_);
    case IR_SUPERCALL: return dx(DF(d, "super.%s(%s)", mname(x->method), args_of(d, &x->args)), A_);
    case IR_BUILTIN: return builtin(d, x);
    case IR_BUILTINMETHOD: return bmethod(d, x);
    case IR_BINOP: {
        const char *s = binop(d, x->op, x->left, x->right, x->ty);
        bool simple = (IS(x->op, "+") || IS(x->op, "-") || IS(x->op, "*")) && !kit_one_call(s, "mdc.") && !starts(s, "[");
        int p = simple ? kit_prec(x->op) : (IS(x->op, "**") && !ir_teq(x->ty, T_INT)) ? PREC_POW : A_;
        return dx(s, p);
    }
    case IR_COMPARE: {
        const IrType *lt = x->left->ty;
        if (IS(x->op, "in") || IS(x->op, "not in")) {
            const IrType *rt = x->right->ty;
            const char *s;
            if (rt->kind == TY_DICT || rt->kind == TY_SET) {
                const char *r = e(d, x->right, A_);
                s = DF(d, "%s.has(%s)", r, e(d, x->left, 0));
            } else if (rt->kind == TY_LIST) {
                const char *r = e(d, x->right, 0);
                s = DF(d, "mdc.contains(%s, %s)", r, e(d, x->left, 0));
            } else {
                const char *r = e(d, x->right, A_);
                s = DF(d, "%s.includes(%s)", r, e(d, x->left, 0));
            }
            bool neg = IS(x->op, "not in");
            return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
        }
        int p = PREC_CMP;
        bool deep = ir_is_collection(lt) || lt->kind == TY_VAR || lt->kind == TY_OPT || is_record_t(d, lt);
        if ((IS(x->op, "==") || IS(x->op, "!=")) && deep) {
            const char *l = e(d, x->left, 0);
            const char *s = DF(d, "mdc.eq(%s, %s)", l, e(d, x->right, 0));
            bool neg = IS(x->op, "!=");
            return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
        }
        if (ir_teq(lt, T_STR) && !IS(x->op, "==") && !IS(x->op, "!=")) {
            const char *l = e(d, x->left, 0);
            return dx(DF(d, "mdc.compareText(%s, %s) %s 0", l, e(d, x->right, 0), x->op), p);
        }
        const char *op = IS(x->op, "==") ? "===" : IS(x->op, "!=") ? "!==" : x->op;
        const char *l = e(d, x->left, p + 1);
        /* TypeScript can narrow scalar values to distinct literals, even when Algodown allows their comparison. */
        if (TYPED && (IS(op, "===") || IS(op, "!==")) &&
            (ir_teq(lt, T_INT) || ir_teq(lt, T_FLOAT) || ir_teq(lt, T_BOOL) || ir_teq(lt, T_STR)))
            l = DF(d, "(%s as %s)", l, t(d, lt));
        return dx(DF(d, "%s %s %s", l, op, e(d, x->right, p + 1)), p);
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
        if (ir_teq(x->ty, T_INT)) return dx(DF(d, "mdc.isub(0n, %s)", e(d, x->operand, 0)), A_);
        return dx(DF(d, "-%s", e(d, x->operand, A_)), PREC_NEG);
    case IR_IFEXP: {
        const char *c = e(d, x->cond, 1), *a = e(d, x->then_x, 1);
        return dx(DF(d, "%s ? %s : %s", c, a, e(d, x->else_x, 1)), 0);
    }
    case IR_INDEX: {
        const char *o = e(d, x->obj, 0);
        const char *fn = IS(x->recv, "dict") ? "mdc.getKey" : IS(x->recv, "str") ? "mdc.charAt" : "mdc.at";
        return dx(DF(d, "%s(%s, %s)", fn, o, e(d, x->index, 0)), A_);
    }
    case IR_SLICE: {
        const char *o = e(d, x->obj, 0);
        const char *lo = x->lo ? e(d, x->lo, 0) : "null";
        const char *hi = x->hi ? e(d, x->hi, 0) : "null";
        return dx(DF(d, "mdc.slice%s(%s, %s, %s)", IS(x->recv, "str") ? "Str" : "", o, lo, hi), A_);
    }
    case IR_LISTLIT: return dx(x->elems.count ? DF(d, "[%s]", args_of(d, &x->elems)) : "[]", A_);
    case IR_SETLIT: {
        IrStrs one = {0};
        md_vec_push(&one, t(d, x->ty->elem));
        const char *tp = tps(d, &one);
        md_vec_free(&one);
        return dx(DF(d, "new Set%s(%s)", tp, x->elems.count ? DF(d, "[%s]", args_of(d, &x->elems)) : ""), A_);
    }
    case IR_DICTLIT: {
        IrStrs two = {0};
        md_vec_push(&two, t(d, x->ty->elem));
        md_vec_push(&two, t(d, x->ty->value));
        const char *tp = tps(d, &two);
        md_vec_free(&two);
        if (!x->keys.count) return dx(DF(d, "new Map%s()", tp), A_);
        IrStrs pairs = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = e(d, x->keys.items[i], 0);
            md_vec_push(&pairs, DF(d, "[%s, %s]", k, e(d, x->values.items[i], 0)));
        }
        DEx r = dx(DF(d, "new Map%s([%s])", tp, join(d, &pairs, ", ")), A_);
        md_vec_free(&pairs);
        return r;
    }
    case IR_FSTRING: return dx(fstring(d, x), A_);
    case IR_ISNONE: return dx(DF(d, "%s %s null", e(d, x->operand, PREC_CMP + 1), x->negate ? "!==" : "==="), PREC_CMP);
    case IR_UNWRAP: return dx(TYPED ? DF(d, "%s!", e(d, x->operand, A_)) : e(d, x->operand, A_), A_);
    case IR_UPCAST: return e_(d, x->operand);
    case IR_LISTCOMP: {
        const char *src;
        if (x->iter->k == IR_BUILTIN && IS(x->iter->name, "range")) src = e(d, x->iter, 0);
        else if (ir_teq(x->iter->ty, T_STR)) src = DF(d, "[...%s]", e(d, x->iter, A_));
        else src = e(d, x->iter, A_);
        const char *out = src;
        if (x->cond) out = DF(d, "%s.filter((%s) => %s)", out, ident(d, x->var), e(d, x->cond, 0));
        out = DF(d, "%s.map((%s) => %s)", out, ident(d, x->var), e(d, x->elem, 0));
        return dx(out, A_);
    }
    case IR_LAMBDA: {
        if (x->ref) return dx(ident(d, x->ref), A_);
        IrStrs ps = {0};
        for (size_t i = 0; i < x->params.count; ++i)
            md_vec_push(&ps, DF(d, "%s%s", ident(d, x->params.items[i]->name), ann(d, x->params.items[i]->type)));
        const char *head = DF(d, "(%s)%s", join(d, &ps, ", "), ann(d, x->ty->elem));
        md_vec_free(&ps);
        return dx(DF(d, "%s => %s", head, e(d, x->lbody, 0)), PREC_TERNARY);
    }
    case IR_CALLVALUE: {
        const char *f = e(d, x->callee, A_);
        return dx(DF(d, "%s(%s)", f, args_of(d, &x->args)), A_);
    }
    case IR_ERRORMESSAGE: return dx(DF(d, "%s.message", ident(d, x->var)), A_);
    case IR_COPYOF: {
        if (x->ty->kind == TY_SET) return dx(DF(d, "new Set(%s)", e(d, x->operand, 0)), A_);
        const IrType *inner = x->ty->kind == TY_LIST ? x->ty->elem : x->ty->value;
        if (ir_is_collection(inner)) return dx(DF(d, "mdc.copy(%s)", e(d, x->operand, 0)), A_);
        if (x->ty->kind == TY_LIST) return dx(DF(d, "[...%s]", e(d, x->operand, A_)), A_);
        return dx(DF(d, "new Map(%s)", e(d, x->operand, 0)), A_);
    }
    default: break;
    }
    dyn_unimplemented(d, "expression");
}

/* ------------------------------------------------------------------------------------------------ statements */

static void block(Dyn *d, const IrList *stmts);

static void stmt(Dyn *d, const IrNode *s);

static void indented(Dyn *d, const IrList *body) {
    kw_in(d->w);
    block(d, body);
    kw_out(d->w);
}

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *o = e(d, target->obj, A_), *i = e(d, target->index, 0);
        DW(d, DF(d, "%s.set(%s, %s);", o, i, e(d, value, 0)));
    } else if (target->k == IR_INDEX) {
        const char *o = e(d, target->obj, 0), *i = e(d, target->index, 0);
        DW(d, DF(d, "mdc.setAt(%s, %s, %s);", o, i, e(d, value, 0)));
    } else {
        const char *tg = e(d, target, 0);
        DW(d, DF(d, "%s = %s;", tg, e(d, value, 0)));
    }
}

static void stmt(Dyn *d, const IrNode *s) {
    kw_source(d->w, "//", d->spec, s->line);
    KWriter *w = d->w;
    switch (s->k) {
    case IR_VARDECL:
        DW(d, DF(d, "%s %s%s = %s;", s->mutable_ ? "let" : "const", ident(d, s->name), ann(d, s->vtype), e(d, s->value, 0)));
        break;
    case IR_ASSIGN: assign(d, s->target, s->value); break;
    case IR_AUGASSIGN: {
        const IrNode *tg = s->target;
        const char *new_ = binop(d, s->op, tg, s->value, tg->ty);
        bool plain = IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*");
        if (tg->k == IR_INDEX) {
            IrNode *raw = ir_node(d->A, IR_RAW, s->line, tg->ty);
            raw->code = new_;
            raw->prec = A_;
            assign(d, tg, raw);
        } else if (plain && !ir_teq(tg->ty, T_INT) && tg->ty->kind != TY_LIST) {
            const char *l = e(d, tg, 0);
            DW(d, DF(d, "%s %s= %s;", l, s->op, e(d, s->value, 0)));
        } else if (IS(s->op, "+") && tg->ty->kind == TY_LIST) {
            const char *l = e(d, tg, A_);
            DW(d, DF(d, "%s.push(...%s);", l, e(d, s->value, A_)));
        } else {
            DW(d, DF(d, "%s = %s;", e(d, tg, 0), new_));
        }
        break;
    }
    case IR_EXPRSTMT: DW(d, DF(d, "%s;", e(d, s->expr, 0))); break;
    case IR_IF: {
        DW(d, DF(d, "if (%s) {", e(d, s->cond, 0)));
        indented(d, &s->then);
        const IrList *rest = &s->orelse;
        while (rest->count == 1 && rest->items[0]->k == IR_IF) {
            kw_source(d->w, "//", d->spec, rest->items[0]->line);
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
        /* Python evaluates the bounds once; a new value given to the variable lasts until the next step */
        const char *v = ident(d, s->var);
        bool hidden = kit_range_hidden(s);
        const char *h = hidden ? DF(d, "mdc_%s", v) : v;
        if (s->has_step_const) {
            bool up = s->step_const > 0;
            unsigned long long by = up ? (unsigned long long)s->step_const : 0ULL - (unsigned long long)s->step_const;
            const char *inc = by == 1 ? DF(d, "%s%s", h, up ? "++" : "--") : DF(d, "%s %s= %llun", h, up ? "+" : "-", by);
            const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0), *more = "";
            if (kit_range_stores(s, s->stop)) {
                more = DF(d, ", %s_stop = %s", h, b);
                b = DF(d, "%s_stop", h);
            }
            DW(d, DF(d, "for (let %s = %s%s; %s %s %s; %s) {", h, a, more, h, up ? "<" : ">", b, inc));
            kw_in(w);
            if (hidden) DW(d, DF(d, "let %s = %s;", v, h));
        } else {
            const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0);
            DW(d, DF(d, "for (%s %s of mdc.range(%s, %s, %s)) {", hidden ? "let" : "const", v, a, b, e(d, s->step, 0)));
            kw_in(w);
        }
        block(d, &s->body);
        kw_out(w);
        DW(d, "}");
        break;
    }
    case IR_FOREACH: {
        const char *it = e(d, s->iter, A_);
        const char *src = IS(s->kind, "keys") ? DF(d, "%s.keys()", it) : IS(s->kind, "values") ? DF(d, "%s.values()", it) : it;
        const char *target = ident(d, s->vars.items[0]);
        if (IS(s->kind, "items")) target = DF(d, "[%s, %s]", target, ident(d, s->vars.items[1]));
        DW(d, DF(d, "for (const %s of %s) {", target, src));
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_BREAK: DW(d, "break;"); break;
    case IR_CONTINUE: DW(d, "continue;"); break;
    case IR_RETURN: DW(d, s->value ? DF(d, "return %s;", e(d, s->value, 0)) : "return;"); break;
    case IR_ASSERT: {
        const char *msg = s->msg ? DF(d, "\"assertion failed: \" + %s", e(d, s->msg, 0)) : "\"assertion failed\"";
        DW(d, DF(d, "if (!(%s)) mdc.panic(%s);", e(d, s->cond, 0), msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "throw new mdc.MdcError(%s);", e(d, s->msg, 0))); break;
    case IR_TRY: {
        const char *var = s->var && *s->var ? ident(d, s->var) : "error";
        DW(d, "try {");
        indented(d, &s->body);
        DW(d, DF(d, "} catch (%s) {", var));
        kw_in(w);
        DW(d, DF(d, "if (!(%s instanceof mdc.MdcError)) throw %s;", var, var));
        block(d, &s->handler);
        kw_out(w);
        DW(d, "}");
        break;
    }
    case IR_MATCH: {
        if (kit_match_breaks(s)) {           /* `break` must leave the loop, not a switch */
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
            const IrList *body = s->cases.items[i].body;
            bool seen = false;
            for (size_t j = 0; j < i && !seen; ++j) seen = s->cases.items[j].body == body;
            if (seen) continue;
            for (size_t j = 0; j < s->cases.count; ++j) {
                if (s->cases.items[j].body != body) continue;
                const char *n = s->cases.items[j].name;
                if (!n) has_default = true;
                DW(d, n ? DF(d, "case %s.%s:", s->enum_, n) : "default:");
            }
            DW(d, "{");
            kw_in(w);
            block(d, body);
            const IrNode *last = body->count ? body->items[body->count - 1] : NULL;
            if (!(last && (last->k == IR_RETURN || last->k == IR_RAISE))) DW(d, "break;");
            kw_out(w);
            DW(d, "}");
        }
        /* The checker requires exhaustive matches. TypeScript doesn't know the enum's instances are exhaustive. */
        if (TYPED && !has_default) DW(d, "default: throw new mdc.Panic(\"invalid enum value\");");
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

static const char *params_of(Dyn *d, const IrParams *ps) {
    IrStrs out = {0};
    for (size_t i = 0; i < ps->count; ++i) md_vec_push(&out, DF(d, "%s%s", ident(d, ps->items[i]->name), ann(d, ps->items[i]->type)));
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

static const char *sig(Dyn *d, const IrFunc *f) {
    return DF(d, "%s%s(%s)%s", mname(f->name), tps(d, &f->tparams), params_of(d, &f->params), ann(d, f->ret));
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

static const char *bound(Dyn *d, const IrField *f, double v) {
    const char *b = kit_bound(d->A, f, v);
    return ir_teq(f->type, T_INT) ? DF(d, "%sn", b) : b;
}

static void doc_line(Dyn *d, const char *doc) {
    if (doc && *doc) DW(d, DF(d, "/** %s */", doc));
}

static void method(Dyn *d, const IrFunc *f) {
    if (f->abstract && !TYPED) return;   /* an abstract method: subclasses define it */
    const char *mods = DF(d, "%s%s%s", f->static_ ? "static " : "", f->abstract ? "abstract " : "",
                          ir_func_private(f) && TYPED ? "protected " : "");
    doc_line(d, f->doc);
    if (f->abstract) {
        DW(d, DF(d, "%s%s;", mods, sig(d, f)));
        return;
    }
    DW(d, DF(d, "%s%s {", mods, sig(d, f)));
    indented(d, &f->body);
    DW(d, "}");
}

static const char *types_of(Dyn *d, const IrTypes *ts) {
    IrStrs out = {0};
    for (size_t i = 0; i < ts->count; ++i) md_vec_push(&out, t(d, ts->items[i]));
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

static void cls(Dyn *d, const IrClass *c) {
    KWriter *w = d->w;
    const char *tp = tps(d, &c->tparams);
    if (ir_is_interface(c) && !TYPED) {   /* JavaScript has no interfaces: objects just have the methods */
        IrStrs names = {0};
        md_map_each(&c->methods, me) md_vec_push(&names, me->key);
        DW(d, DF(d, "// interface %s: %s", c->name, names.count ? join(d, &names, ", ") : "no methods"));
        md_vec_free(&names);
        kw_empty(w);
        return;
    }
    if (ir_is_interface(c)) {
        const char *ext = c->interfaces.count ? DF(d, " extends %s", types_of(d, &c->interfaces)) : "";
        DW(d, DF(d, "interface %s%s%s {", c->name, tp, ext));
        kw_in(w);
        DW(d, "mdcStr(): string;");
        md_map_each(&c->methods, me) DW(d, DF(d, "%s;", sig(d, me->value)));
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
        return;
    }
    const char *head = DF(d, "%sclass %s%s", c->abstract && TYPED ? "abstract " : "", c->name, tp);
    if (c->base) head = DF(d, "%s extends %s", head, TYPED ? t(d, c->base) : c->base->name);
    if (c->interfaces.count && TYPED) head = DF(d, "%s implements %s", head, types_of(d, &c->interfaces));
    doc_line(d, c->doc);
    DW(d, DF(d, "%s {", head));
    kw_in(w);
    bool record = ir_is_record(c);
    if (TYPED)
        for (size_t i = 0; i < c->fields.count; ++i) {
            const IrField *f = c->fields.items[i];
            DW(d, DF(d, "%s%s%s: %s;", ir_field_private(f) ? "protected " : "", record ? "readonly " : "", member(f->name), t(d, f->type)));
        }
    IrFields order = {0};
    ctor_order(d, c->name, &order);
    IrStrs params = {0};
    for (size_t i = 0; i < order.count; ++i) {
        const IrField *f = order.items[i];
        const char *dflt = f->default_ ? DF(d, " = %s", e(d, f->default_, 0)) : "";
        md_vec_push(&params, DF(d, "%s%s%s", ident(d, f->name), ann(d, f->type), dflt));
    }
    md_vec_free(&order);
    DW(d, DF(d, "constructor(%s) {", join(d, &params, ", ")));
    md_vec_free(&params);
    kw_in(w);
    if (c->base) {
        IrFields base_fields = {0};
        ctor_order(d, c->base->name, &base_fields);
        IrStrs names = {0};
        for (size_t i = 0; i < base_fields.count; ++i) md_vec_push(&names, ident(d, base_fields.items[i]->name));
        DW(d, DF(d, "super(%s);", join(d, &names, ", ")));
        md_vec_free(&names);
        md_vec_free(&base_fields);
    }
    for (size_t i = 0; i < c->fields.count; ++i) DW(d, DF(d, "this.%s = %s;", member(c->fields.items[i]->name), ident(d, c->fields.items[i]->name)));
    KitRules rules = {0};
    kit_rule_checks(d->A, c, &rules);
    for (size_t i = 0; i < rules.count; ++i) {
        const IrField *f = rules.items[i].field;
        const char *kind = rules.items[i].kind;
        const char *v = DF(d, "this.%s", member(f->name));
        const char *cond;
        if (IS(kind, "required")) {
            cond = DF(d, "%s === \"\"", v);
        } else if (IS(kind, "lo")) {
            cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", bound(d, f, f->lo));
        } else if (IS(kind, "hi")) {
            cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", bound(d, f, f->hi));
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&parts, DF(d, "%s !== %s", v, js(d, f->one_of.items[j])));
            cond = join(d, &parts, " && ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if (%s) throw new mdc.MdcError(%s);", cond, js(d, rules.items[i].message)));
    }
    md_vec_free(&rules);
    if (c->post_init) block(d, &c->post_init->body);
    kw_out(w);
    DW(d, "}");
    md_map_each(&c->methods, me) {
        kw_empty(w);
        method(d, me->value);
    }
    IrClass *owner = NULL;
    IrFunc *found = NULL;
    if (!ir_find_method(d->m, c->name, "__str__", &owner, &found) || ir_is_interface(owner)) {
        /* an inherited __str__ must not be hidden */
        IrFields fields = {0};
        ir_all_fields(d->m, c->name, &fields);
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&parts, DF(d, "%s=${mdc.repr(this.%s)}", fields.items[i]->name, member(fields.items[i]->name)));
        kw_empty(w);
        DW(d, DF(d, "mdcStr()%s {", ann(d, T_STR)));
        DW(d, DF(d, "  return `%s(%s)`;", c->name, join(d, &parts, ", ")));
        DW(d, "}");
        md_vec_free(&parts);
        md_vec_free(&fields);
    }
    if (record && !md_map_has(&c->methods, "__eq__")) {
        IrFields fields = {0};
        ir_all_fields(d->m, c->name, &fields);
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&parts, DF(d, "mdc.eq(this.%s, other.%s)", member(fields.items[i]->name), member(fields.items[i]->name)));
        kw_empty(w);
        DW(d, DF(d, "mdcEq(other%s)%s {", TYPED ? DF(d, ": %s%s", c->name, tp) : "", ann(d, T_BOOL)));
        DW(d, DF(d, "  return %s;", parts.count ? join(d, &parts, " && ") : "true"));
        DW(d, "}");
        md_vec_free(&parts);
        md_vec_free(&fields);
    }
    kw_out(w);
    DW(d, "}");
    kw_empty(w);
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    if (!dests->count) return;
    const char *dst = dests->items[0];
#if defined(ALGODOWN_JS)
    bool ok = md_ends_with(dst, ".js") || md_ends_with(dst, ".mjs");
#else
    bool ok = md_ends_with(dst, ".ts");
#endif
    if (ok) md_vec_push(out, md_format(A, "import { %s } from \"./%s\";", kit_join(A, funcs, ", "), dst));
}

static const KitPack PACK = {PACK_NAME, false, glue};

static const char *module(Dyn *d, bool library) {
    const IrModule *m = d->m;
    KWriter *w = d->w;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    if (!library) DW(d, DF(d, "// Run: node %s.%s%s", m->name, EXT, TYPED ? "   (Node 22.18+)" : ""));
    DW(d, "import * as mdc from \"./mdc." EXT "\";");
    kw_empty(w);
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        kw_source(d->w, "//", d->spec, k->line);
        DW(d, DF(d, "const %s%s = %s;", k->name, ann(d, k->type), e(d, k->value, 0)));
    }
    if (m->consts.live) kw_empty(w);
    md_map_each(&m->enums, ee) {
        const IrEnum *en = ee->value;
        DW(d, DF(d, "class %s {", en->name));
        kw_in(w);
        const char *ro = TYPED ? "readonly " : "";
        for (size_t i = 0; i < en->members.count; ++i) {
            const IrMember *mb = &en->members.items[i];
            DW(d, DF(d, "static %s%s = new %s(%s, %lldn);", ro, mb->name, en->name, js(d, mb->name), (long long)mb->value));
        }
        if (TYPED) {
            DW(d, "readonly name: string;");
            DW(d, "readonly value: bigint;");
            DW(d, "private constructor(name: string, value: bigint) {");
        } else {
            DW(d, "constructor(name, value) {");
        }
        DW(d, "  this.name = name;");
        DW(d, "  this.value = value;");
        DW(d, "}");
        DW(d, DF(d, "mdcStr()%s {", ann(d, T_STR)));
        DW(d, DF(d, "  return `%s.${this.name}`;", en->name));
        DW(d, "}");
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
    }
    IrClassVec classes = {0};
    ir_class_order(m, &classes);
    for (size_t i = 0; i < classes.count; ++i) cls(d, classes.items[i]);
    md_vec_free(&classes);
    IrStrs top = {0}, body = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "//", NULL, false, &top, &body);
    for (size_t i = 0; i < body.count; ++i) DW(d, body.items[i]);
    md_vec_free(&top);
    md_vec_free(&body);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (f->native) continue;
        const char *saved_spec = d->spec;
        d->spec = kit_func_source(d->A, f, saved_spec);
        kw_source(w, "//", d->spec, f->line);
        doc_line(d, f->doc);
        DW(d, DF(d, "%sfunction %s%s(%s)%s {", library && !f->library ? "export " : "", ident(d, f->name), tps(d, &f->tparams), params_of(d, &f->params), ann(d, f->ret)));
        indented(d, &f->body);
        DW(d, "}");
        kw_empty(w);
        d->spec = saved_spec;
    }
    if (library) {
        md_map_each(&m->funcs, fe) {                  /* callers import the name in the document */
            const IrFunc *f = fe->value;
            if (!f->native && !f->library && dyn_hides_type(d, f->name, TYPES)) DW(d, DF(d, "export { %s as %s };", ident(d, f->name), f->name));
        }
        return kw_text(w);
    }
    DW(d, DF(d, "function main()%s {", ann(d, T_NONE)));
    indented(d, &m->main);
    DW(d, "}");
    kw_empty(w);
    DW(d, "mdc.run(main);");
    return kw_text(w);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, DF(d, "%s.%s", d->m->name, EXT), module(d, false));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc." EXT);
    bk_file(out, "package.json", "{\n  \"type\": \"module\",\n  \"private\": true\n}\n");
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

#ifndef ALGODOWN_JS
static void write_library(Dyn *d, const MdFiles *out) {
    bk_file(out, DF(d, "%s.ts", d->m->name), module(d, true));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.ts");
}

ALGODOWN_GENERATOR_EXPORT bool ALGODOWN_LIBRARY_SYMBOL(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write_library);
}
#endif

static const char *native_sig_text(Dyn *d, const IrFunc *f) { return DF(d, "function %s", sig(d, f)); }

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, native_sig_text); }

#if defined(ALGODOWN_JS)
#define NO_NODE "no JavaScript runtime on PATH (install Node.js 18+)"
#define OLD_NODE "JavaScript needs Node 18+"
#define NODE_RUNS(major, minor) ((major) >= 18)
#else
#define NO_NODE "no typescript toolchain on PATH"
#define OLD_NODE "TypeScript needs Node 22.18+ (runs .ts directly)"
/* Node runs .ts files without a flag from 22.18 on, and in version 23 from 23.6 on. */
#define NODE_RUNS(major, minor) ((major) > 23 || ((major) == 23 && (minor) >= 6) || ((major) == 22 && (minor) >= 18))
#endif

static char *available(const MdHost *host) {
    char *node = bk_find_tool(host, (const char *const[]){"node", NULL}, NULL);
    if (!node) return bk_strdup(NO_NODE);
    char *version = host->capture((const char *const[]){node, "--version", NULL});
    free(node);
    const char *v = version ? version : "";
    while (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n') ++v;
    if (*v == 'v') ++v;
    int major = 0, minor = 0;
    bool runs = sscanf(v, "%d.%d", &major, &minor) == 2 && NODE_RUNS(major, minor);
    free(version);
    return runs ? NULL : bk_strdup(OLD_NODE);
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *node = bk_find_tool(host, (const char *const[]){"node", NULL}, NULL);
    const char *tool = bk_keep(node ? node : "node");
    free(node);
    const char *file = bk_keepf("%s/%s." EXT, out_dir, project);
#if defined(ALGODOWN_JS)
    return (MdRunCommands){NULL, NULL, bk_argv(tool, file, NULL), NULL};
#else
    return (MdRunCommands){NULL, NULL, bk_argv(tool, "--no-warnings", file, NULL), NULL};
#endif
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
#if defined(ALGODOWN_JS)
static const char *const TAGS[] = {"js", "mjs", NULL};
#define TITLE "JavaScript"
#else
static const char *const TAGS[] = {"ts", NULL};
#define TITLE "TypeScript"
#endif

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, PACK_NAME, TITLE, "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
