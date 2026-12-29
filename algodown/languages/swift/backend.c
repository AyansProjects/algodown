/* Algodown core -> Swift 5.9+: `main.swift` plus the runtime `mdc.swift`, built with swiftc. A port of the reference
 * compiler's languages/swift/backend.py.
 *
 * Classes are Swift classes (inheritance, `override`), interfaces protocols, records structs, enums enums, generics
 * generics, optionals `T?`, lists arrays (copy-on-write values, exactly Algodown's list semantics), dicts an
 * insertion-ordered `MdcDict` value, `Mut[...]` parameters `inout`, and functions that can raise `throws` (call
 * sites use `try`). Linked .swift files compile with the folder. */
#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const MATH_FUNCS[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                         "sinh", "cosh", "tanh", "atan2", NULL};
static const char *const NAMES[][2] = {
    {"__add__", "op_add"}, {"__sub__", "op_sub"}, {"__mul__", "op_mul"}, {"__truediv__", "op_div"},
    {"__lt__", "op_lt"}, {"__le__", "op_le"}, {"__gt__", "op_gt"}, {"__ge__", "op_ge"}, {"__eq__", "mdcEqual"},
    {"__str__", "description"}};
static const char *const OPS[][2] = {{"__add__", "+"}, {"__sub__", "-"}, {"__mul__", "*"}, {"__truediv__", "/"}};
static const char *const KEYWORDS[] = {
    "associatedtype", "class", "deinit", "enum", "extension", "fileprivate", "func", "import", "init", "inout",
    "internal", "let", "open", "operator", "precedencegroup", "private", "protocol", "public", "rethrows", "static", "struct",
    "subscript", "typealias", "var", "break", "case", "continue", "default", "defer", "do", "else", "fallthrough",
    "for", "guard", "if", "in", "repeat", "return", "switch", "where", "while", "as", "Any", "catch", "false", "is",
    "nil", "super", "self", "Self", "throw", "throws", "true", "try", NULL};

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

static const char *mapped(const char *name) {
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    return name;
}

static const char *op_of(const char *name) {
    for (size_t i = 0; i < sizeof OPS / sizeof *OPS; ++i)
        if (IS(OPS[i][0], name)) return OPS[i][1];
    return NULL;
}

static const char *const TYPES[] = {"Array", "Bool", "Dictionary", "Double", "Foundation", "Int", "Mdc", "Set", "String", NULL};

static const char *ident(Dyn *d, const char *n) {
    /* The runtime is in the same module: a function named `exit` would replace the one it calls. */
    if (dyn_c_library_name(d, n) || dyn_hides_type(d, n, TYPES)) return DF(d, "%s_", n);
    if (IS(n, "description")) return "description_";   /* every class and struct has one: its text */
    return in_list(KEYWORDS, n) ? DF(d, "`%s`", n) : n;
}

static const char *sw(Dyn *d, const char *s) { return dyn_json_str(d->A, s); }

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }

static bool starts(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

/* ------------------------------------------------------------------------------------------------ types */

static const char *t(Dyn *d, const IrType *ty) {
    if (ir_teq(ty, T_INT)) return "Int";
    if (ir_teq(ty, T_FLOAT)) return "Double";
    if (ir_teq(ty, T_BOOL)) return "Bool";
    if (ir_teq(ty, T_STR)) return "String";
    if (ir_teq(ty, T_NONE)) return "Void";
    switch (ty->kind) {
    case TY_LIST: return DF(d, "[%s]", t(d, ty->elem));
    case TY_DICT: return DF(d, "MdcDict<%s, %s>", t(d, ty->elem), t(d, ty->value));
    case TY_SET: return DF(d, "Set<%s>", t(d, ty->elem));
    case TY_OPT: {
        const char *inner = t(d, ty->elem);
        return starts(inner, "any ") || starts(inner, "(") ? DF(d, "(%s)?", inner) : DF(d, "%s?", inner);
    }
    case TY_VAR: return ty->name;
    case TY_NAMED: {
        const char *name = ty->name;
        if (ty->nargs) {
            IrStrs args = {0};
            for (size_t i = 0; i < ty->nargs; ++i) md_vec_push(&args, t(d, ty->args[i]));
            name = DF(d, "%s<%s>", ty->name, join(d, &args, ", "));
            md_vec_free(&args);
        }
        const IrClass *c = md_map_get(&d->m->classes, ty->name);
        return c && ir_is_interface(c) ? DF(d, "any %s", name) : name;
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

typedef struct {
    const char *name, *type;
} Binding;
typedef MD_VEC(Binding) Bindings;

/* Associated types of the generic interfaces c implements that its own type parameters don't fill by name:
 * `class IntBox: Container` with `Container[int]` needs `typealias T = Int`. */
static void bindings(Dyn *d, const IrClass *c, Bindings *out) {
    for (size_t i = 0; i < c->interfaces.count; ++i) {
        const IrType *iface = c->interfaces.items[i];
        const IrClass *decl = md_map_get(&d->m->classes, iface->name);
        if (!decl) continue;
        for (size_t j = 0; j < decl->tparams.count && j < iface->nargs; ++j) {
            const char *tp = decl->tparams.items[j];
            const IrType *arg = iface->args[j];
            if (!(arg->kind == TY_VAR && IS(arg->name, tp))) md_vec_push(out, ((Binding){tp, t(d, arg)}));
        }
    }
}

/* A parameter type: closures passed in may be stored, so they are `@escaping`. */
static const char *pt(Dyn *d, const IrType *ty) { return ty->kind == TY_FUNC ? DF(d, "@escaping %s", t(d, ty)) : t(d, ty); }

static bool is_object(Dyn *d, const IrType *ty) {
    if (ty->kind != TY_NAMED) return false;
    const IrClass *c = md_map_get(&d->m->classes, ty->name);
    return c && !ir_is_record(c);
}

static bool is_prim(Dyn *d, const IrType *ty) {
    return ir_teq(ty, T_INT) || ir_teq(ty, T_FLOAT) || ir_teq(ty, T_BOOL) || ir_teq(ty, T_STR) ||
           (ty->kind == TY_NAMED && md_map_has(&d->m->enums, ty->name));
}

static bool throws_in(IrNode *const *nodes, size_t count) {
    IrList all = {0};
    ir_walk(nodes, count, &all);
    bool out = false;
    for (size_t i = 0; i < all.count && !out; ++i) {
        const IrNode *n = all.items[i];
        bool call = n->k == IR_CALL || n->k == IR_METHODCALL || n->k == IR_STATICCALL || n->k == IR_SUPERCALL || n->k == IR_NEW;
        out = call && n->fails;
    }
    md_vec_free(&all);
    return out;
}

/* `try ` when the expression calls something that can throw. */
static const char *tr(const IrNode *x) {
    if (!x) return "";
    IrNode *one = (IrNode *)x;
    return throws_in(&one, 1) ? "try " : "";
}

static const char *tr2(const IrNode *a, const IrNode *b) {
    IrNode *both[2] = {(IrNode *)a, (IrNode *)b};
    return throws_in(both, 2) ? "try " : "";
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

static const char *lval(Dyn *d, const IrNode *x) {
    if (x->k == IR_NAME) return IS(x->kind, "self") ? "self" : ident(d, x->id);
    if (x->k == IR_FIELDGET) {
        const char *o = x->obj->k == IR_NAME || x->obj->k == IR_FIELDGET ? lval(d, x->obj) : e(d, x->obj, A_);
        return DF(d, "%s.%s", o, ident(d, x->name));
    }
    if (x->k == IR_INDEX) {
        if (IS(x->recv, "dict")) {
            const char *o = lval(d, x->obj);
            return DF(d, "%s[%s]", o, e(d, x->index, 0));
        }
        const char *o = lval(d, x->obj);
        const char *i = e(d, x->index, 0);
        return DF(d, "%s[Mdc.norm(%s, %s.count, \"list\")]", o, i, lval(d, x->obj));
    }
    if (x->k == IR_UNWRAP) return DF(d, "%s!", lval(d, x->operand));
    return e(d, x, A_);
}

static const char *call_args(Dyn *d, const IrList *args, const IrIndexes *mut) {
    IrStrs out = {0};
    for (size_t i = 0; i < args->count; ++i) {
        bool m = false;
        for (size_t j = 0; j < mut->count && !m; ++j) m = mut->items[j] == i;
        md_vec_push(&out, m ? DF(d, "&%s", lval(d, args->items[i])) : e(d, args->items[i], 0));
    }
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

static const char *binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    if (IS(op, "/")) return DF(d, "Mdc.div(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "//")) return DF(d, "Mdc.floordiv(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "%")) return DF(d, "Mdc.mod(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "**")) return DF(d, ir_teq(ty, T_INT) ? "Mdc.ipow(%s, %s)" : "pow(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "*") && ir_teq(ty, T_STR)) return DF(d, "Mdc.repeating(%s, %s)", e(d, left, 0), e(d, right, 0));
    int p = kit_prec(op);
    return DF(d, "%s %s %s", e(d, left, p), op, e(d, right, p + 1));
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
        return dx(DF(d, "%s.count", e(d, a0, A_)), A_);
    }
    if (IS(n, "repr")) return dx(DF(d, "Mdc.repr(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set")) return dx(DF(d, "%s(%s)", t(d, x->ty), e(d, a0, 0)), A_);
    if (IS(n, "set_items")) return dx(DF(d, "Array(%s)", e(d, a0, 0)), A_);
    if (IS(n, "str")) return dx(DF(d, "Mdc.str(%s)", e(d, a0, 0)), A_);
    if (IS(n, "int")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.parseInt(%s)", e(d, a0, 0)), A_);
        if (ir_teq(a0->ty, T_BOOL)) return dx(DF(d, "(%s ? 1 : 0)", e(d, a0, A_)), A_);
        return dx(DF(d, "Int(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "float")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.parseFloat(%s)", e(d, a0, 0)), A_);
        if (a0->k == IR_CONST && (a0->cv == CV_INT || a0->cv == CV_BOOL))     /* bool is an int in Python */
            return dx(kit_repr_float(d->A, a0->cv == CV_BOOL ? (a0->b ? 1.0 : 0.0) : (double)a0->i), A_);
        return dx(DF(d, "Double(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "abs")) return dx(DF(d, "abs(%s)", e(d, a0, 0)), A_);
    if (IS(n, "enum_name")) return dx(DF(d, "%s.mdcName", e(d, a0, 0)), A_);
    if (IS(n, "enum_value")) return dx(DF(d, "%s.rawValue", e(d, a0, 0)), A_);
    if (IS(n, "floor") || IS(n, "ceil")) return dx(DF(d, "Int(Foundation.%s(%s))", n, e(d, a0, 0)), A_);
    if (in_list(MATH_FUNCS, n)) return dx(DF(d, "Mdc.math(Foundation.%s(%s))", n, args_of(d, a)), A_);
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return dx(DF(d, "Mdc.%sOf(%s)", n, e(d, a0, 0)), A_);
        /* max(18, -2) of bare literals matches several types (`-max(...)` can't choose), so name the type */
        bool literals = ir_teq(x->ty, T_INT) || ir_teq(x->ty, T_FLOAT);
        for (size_t i = 0; i < a->count && literals; ++i) {
            const IrNode *v = a->items[i];
            literals = v->k == IR_CONST || (v->k == IR_NEG && v->operand->k == IR_CONST);
        }
        if (literals) {
            const char *rest = a->count > 1 ? DF(d, ", %s", args_of(d, &(IrList){a->items + 1, a->count - 1, 0})) : "";
            return dx(DF(d, "%s(%s as %s%s)", n, e(d, a0, 0), ir_teq(x->ty, T_INT) ? "Int" : "Double", rest), A_);
        }
        return dx(DF(d, "%s(%s)", n, args_of(d, a)), A_);
    }
    if (IS(n, "sum")) return dx(DF(d, "%s.reduce(%s, +)", e(d, a0, A_), ir_teq(x->ty, T_INT) ? "0" : "0.0"), A_);
    if (IS(n, "sorted_by")) {
        const char *s0 = e(d, a0, 0), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "Mdc.sortedBy(%s, %s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
    }
    if (IS(n, "min_by") || IS(n, "max_by")) {
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "Mdc.%.3sBy(%s, %s)", n, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "sorted")) return dx(DF(d, "%s.sorted()", e(d, a0, A_)), A_);
    if (IS(n, "round")) {
        if (a->count == 2) {
            const char *s0 = e(d, a0, 0);
            return dx(DF(d, "Mdc.roundTo(%s, %s)", s0, e(d, a->items[1], 0)), A_);
        }
        return dx(DF(d, "Mdc.roundInt(%s)", e(d, a0, 0)), A_);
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
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "Mdc.sortBy(&%s, %s, %s)", O, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(x->recv, "str")) {
        if (IS(n, "upper")) return dx(DF(d, "%s.uppercased()", O), A_);
        if (IS(n, "lower")) return dx(DF(d, "%s.lowercased()", O), A_);
        if (IS(n, "strip") || IS(n, "lstrip") || IS(n, "rstrip")) return dx(DF(d, "Mdc.%s(%s)", n, e(d, o, 0)), A_);
        if (IS(n, "startswith") || IS(n, "endswith")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "Mdc.%s(%s, %s)", IS(n, "startswith") ? "startsWith" : "endsWith", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "find") || IS(n, "count")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "Mdc.%s(%s, %s)", n, so, e(d, a0, 0)), A_);
        }
        if (IS(n, "replace")) {
            const char *so = e(d, o, 0), *s0 = e(d, a0, 0);
            return dx(DF(d, "Mdc.replace(%s, %s, %s)", so, s0, e(d, a->items[1], 0)), A_);
        }
        if (IS(n, "split")) {
            if (!a0) return dx(DF(d, "Mdc.splitWs(%s)", e(d, o, 0)), A_);
            const char *so = e(d, o, 0);
            return dx(DF(d, "Mdc.split(%s, %s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "join")) {
            const char *s0 = e(d, a0, A_);
            return dx(DF(d, "%s.joined(separator: %s)", s0, e(d, o, 0)), A_);
        }
        if (IS(n, "isdigit")) return dx(DF(d, "(!%s.isEmpty && %s.allSatisfy { $0.isNumber })", O, O), A_);
        if (IS(n, "isalpha")) return dx(DF(d, "(!%s.isEmpty && %s.allSatisfy { $0.isLetter })", O, O), A_);
        if (IS(n, "isspace")) return dx(DF(d, "(!%s.isEmpty && %s.allSatisfy { $0.isWhitespace })", O, O), A_);
        dyn_unimplemented(d, DF(d, "str.%s", n));
    }
    const char *L = lval(d, o);
    if (IS(x->recv, "list")) {
        if (IS(n, "append")) return dx(DF(d, "%s.append(%s)", L, e(d, a0, 0)), A_);
        if (IS(n, "extend")) return dx(DF(d, "%s.append(contentsOf: %s)", L, e(d, a0, 0)), A_);
        if (IS(n, "clear")) return dx(DF(d, "%s.removeAll()", L), A_);
        if (IS(n, "reverse")) return dx(DF(d, "%s.reverse()", L), A_);
        if (IS(n, "sort")) return dx(DF(d, "%s.sort()", L), A_);
        if (IS(n, "insert") || IS(n, "pop") || IS(n, "remove")) {
            MdBuf out = {0};
            md_buf_printf(&out, "Mdc.%s(&%s", n, L);
            for (size_t i = 0; i < a->count; ++i) md_buf_printf(&out, ", %s", e(d, a->items[i], 0));
            md_buf_put(&out, ")");
            return dx(md_buf_take(&out, d->A), A_);
        }
        if (IS(n, "index")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "Mdc.index(%s, %s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "count")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "Mdc.countOf(%s, %s)", so, e(d, a0, 0)), A_);
        }
        dyn_unimplemented(d, DF(d, "list.%s", n));
    }
    if (IS(x->recv, "set")) {
        if (IS(n, "add")) return dx(DF(d, "%s.insert(%s)", L, e(d, a0, 0)), A_);
        if (IS(n, "discard")) return dx(DF(d, "%s.remove(%s)", L, e(d, a0, 0)), A_);
        if (IS(n, "clear")) return dx(DF(d, "%s.removeAll()", L), A_);
        if (IS(n, "update")) return dx(DF(d, "%s.formUnion(%s)", L, e(d, a0, 0)), A_);
        if (IS(n, "remove")) return dx(DF(d, "Mdc.setRemove(&%s, %s)", L, e(d, a0, 0)), A_);
        static const char *const names[][2] = {
            {"issubset", "isSubset(of: "}, {"issuperset", "isSuperset(of: "}, {"isdisjoint", "isDisjoint(with: "},
            {"union", "union("}, {"intersection", "intersection("}, {"difference", "subtracting("}};
        for (size_t i = 0; i < sizeof names / sizeof *names; ++i)
            if (IS(n, names[i][0])) return dx(DF(d, "%s.%s%s)", O, names[i][1], e(d, a0, 0)), A_);
        dyn_unimplemented(d, DF(d, "set.%s", n));
    }
    if (IS(n, "get")) {
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "%s.get(%s, %s)", O, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "keys") || IS(n, "values")) return dx(DF(d, "%s.%s", O, n), A_);
    if (IS(n, "pop")) return dx(DF(d, "%s.pop(%s)", L, e(d, a0, 0)), A_);
    if (IS(n, "clear")) return dx(DF(d, "%s.clear()", L), A_);
    dyn_unimplemented(d, DF(d, "dict.%s", n));
}

static const char *fstring(Dyn *d, const IrNode *x) {
    MdBuf out = {0};
    md_buf_put(&out, "\"");
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            const char *s = sw(d, part->text);
            s = md_format(d->A, "%.*s", (int)(strlen(s) - 2), s + 1);
            md_buf_put(&out, kit_replace(d->A, s, "\\(", "\\\\("));
        } else if (part->spec && *part->spec) {
            size_t len = strlen(part->spec);
            const char *digits = len >= 2 ? md_format(d->A, "%.*s", (int)(len - 2), part->spec + 1) : "";
            md_buf_put(&out, DF(d, "\\(Mdc.fixed(%s, %s))", e(d, part->expr, 0), digits));
        } else if (ir_teq(part->expr->ty, T_STR) || ir_teq(part->expr->ty, T_INT)) {
            md_buf_put(&out, DF(d, "\\(%s)", e(d, part->expr, 0)));
        } else {
            md_buf_put(&out, DF(d, "\\(Mdc.str(%s))", e(d, part->expr, 0)));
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
        case CV_NONE: return dx("nil", A_);
        case CV_BOOL: return dx(x->b ? "true" : "false", A_);
        case CV_INT: return dx(DF(d, "%lld", (long long)x->i), x->i >= 0 ? A_ : PREC_NEG);
        case CV_FLOAT:
            if (isnan(x->f)) return dx("Double.nan", A_);
            if (isinf(x->f)) return dx(x->f > 0 ? "Double.infinity" : "-Double.infinity", A_);
            return dx(kit_repr_float(d->A, x->f), x->f >= 0 ? A_ : PREC_NEG);
        case CV_STR: return dx(sw(d, x->s), A_);
        }
        break;
    case IR_NAME: return dx(IS(x->kind, "self") ? "self" : ident(d, x->id), A_);
    case IR_FIELDGET: return dx(DF(d, "%s.%s", e(d, x->obj, A_), ident(d, x->name)), A_);
    case IR_ENUMMEMBER: return dx(DF(d, "%s.%s", x->enum_, ident(d, x->member)), A_);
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
    case IR_CALL: return dx(DF(d, "%s(%s)", ident(d, x->func), call_args(d, &x->args, &x->mut_args)), A_);
    case IR_METHODCALL: {
        const IrClass *c = md_map_get(&d->m->classes, x->cls);
        const char *op = op_of(x->method);
        if (c && ir_is_record(c) && op) {
            int p = kit_prec(op);
            const char *l = e(d, x->obj, p);
            return dx(DF(d, "%s %s %s", l, op, e(d, x->args.items[0], p + 1)), p);
        }
        if (IS(x->method, "__str__")) return dx(DF(d, "%s.description", e(d, x->obj, A_)), A_);
        const char *o = e(d, x->obj, A_);
        return dx(DF(d, "%s.%s(%s)", o, ident(d, mapped(x->method)), call_args(d, &x->args, &x->mut_args)), A_);
    }
    case IR_STATICCALL: return dx(DF(d, "%s.%s(%s)", x->cls, ident(d, x->method), args_of(d, &x->args)), A_);
    case IR_SUPERCALL: return dx(DF(d, "super.%s(%s)", ident(d, mapped(x->method)), args_of(d, &x->args)), A_);
    case IR_BUILTIN: return builtin(d, x);
    case IR_BUILTINMETHOD: return bmethod(d, x);
    case IR_BINOP: {
        const char *s = binop(d, x->op, x->left, x->right, x->ty);
        bool simple = (IS(x->op, "+") || IS(x->op, "-") || IS(x->op, "*")) && !kit_one_call(s, "Mdc.");
        return dx(s, simple ? kit_prec(x->op) : A_);
    }
    case IR_COMPARE: {
        const IrType *lt = x->left->ty, *rt = x->right->ty;
        if (IS(x->op, "in") || IS(x->op, "not in")) {
            const char *s;
            if (rt->kind == TY_LIST) {
                const char *r = e(d, x->right, 0);
                s = DF(d, "Mdc.contains(%s, %s)", r, e(d, x->left, 0));
            } else if (ir_teq(rt, T_STR)) {
                s = DF(d, "Mdc.strContains(%s, %s)", e(d, x->right, 0), e(d, x->left, 0));
            } else {
                const char *r = e(d, x->right, A_);
                s = DF(d, "%s.contains(%s)", r, e(d, x->left, 0));
            }
            bool neg = IS(x->op, "not in");
            return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
        }
        int p = PREC_CMP;
        bool eq = IS(x->op, "==") || IS(x->op, "!=");
        if (is_object(d, lt) && eq) {
            const char *l = e(d, x->left, p + 1);
            return dx(DF(d, "%s %s %s", l, IS(x->op, "==") ? "===" : "!==", e(d, x->right, p + 1)), p);
        }
        if ((is_prim(d, lt) && is_prim(d, rt)) || !eq) {
            const char *l = e(d, x->left, p + 1);
            /* `0.2 < 0.1`: two bare literals match several `<` (Foundation adds some), so name the type */
            if (x->left->k == IR_CONST && x->right->k == IR_CONST && (ir_teq(lt, T_INT) || ir_teq(lt, T_FLOAT)))
                l = DF(d, "(%s as %s)", e(d, x->left, 0), ir_teq(lt, T_INT) ? "Int" : "Double");
            return dx(DF(d, "%s %s %s", l, x->op, e(d, x->right, p + 1)), p);
        }
        const char *l = e(d, x->left, 0);
        const char *s = DF(d, "Mdc.eq(%s, %s)", l, e(d, x->right, 0));
        bool neg = IS(x->op, "!=");
        return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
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
        if (IS(x->recv, "dict")) {
            const char *o = e(d, x->obj, A_);
            return dx(DF(d, "%s[%s]", o, e(d, x->index, 0)), A_);
        } else {
            const char *o = e(d, x->obj, 0);
            return dx(DF(d, "Mdc.%s(%s, %s)", IS(x->recv, "str") ? "charAt" : "at", o, e(d, x->index, 0)), A_);
        }
    case IR_SLICE: {
        const char *lo = x->lo ? e(d, x->lo, 0) : "nil";
        const char *hi = x->hi ? e(d, x->hi, 0) : "nil";
        return dx(DF(d, "Mdc.slice(%s, %s, %s)", e(d, x->obj, 0), lo, hi), A_);
    }
    case IR_LISTLIT:
        if (!x->elems.count) return dx(DF(d, "%s()", t(d, x->ty)), A_);
        return dx(DF(d, "[%s]", args_of(d, &x->elems)), A_);
    case IR_SETLIT:
        if (!x->elems.count) return dx(DF(d, "%s()", t(d, x->ty)), A_);
        return dx(DF(d, "%s([%s])", t(d, x->ty), args_of(d, &x->elems)), A_);
    case IR_DICTLIT: {
        if (!x->keys.count) return dx(DF(d, "%s()", t(d, x->ty)), A_);
        IrStrs pairs = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = e(d, x->keys.items[i], 0);
            md_vec_push(&pairs, DF(d, "(%s, %s)", k, e(d, x->values.items[i], 0)));
        }
        DEx r = dx(DF(d, "%s([%s])", t(d, x->ty), join(d, &pairs, ", ")), A_);
        md_vec_free(&pairs);
        return r;
    }
    case IR_FSTRING: return dx(fstring(d, x), A_);
    case IR_ISNONE: return dx(DF(d, "%s %s nil", e(d, x->operand, PREC_CMP + 1), x->negate ? "!=" : "=="), PREC_CMP);
    case IR_UNWRAP: return dx(DF(d, "%s!", e(d, x->operand, A_)), A_);
    case IR_UPCAST: return e_(d, x->operand);
    case IR_LISTCOMP: {
        const char *src;
        if (x->iter->k == IR_BUILTIN && IS(x->iter->name, "range")) src = e(d, x->iter, 0);
        else if (ir_teq(x->iter->ty, T_STR)) src = DF(d, "Mdc.chars(%s)", e(d, x->iter, 0));
        else src = e(d, x->iter, A_);
        const char *v = ident(d, x->var);
        const char *out = src;
        /* a closure that calls a throwing function needs its own `try` (filter and map rethrow) */
        if (x->cond) out = DF(d, "%s.filter { %s in %s%s }", out, v, tr(x->cond), e(d, x->cond, 0));
        return dx(DF(d, "%s.map { %s in %s%s }", out, v, tr(x->elem), e(d, x->elem, 0)), A_);
    }
    case IR_LAMBDA: {
        if (x->ref) return dx(ident(d, x->ref), A_);
        IrStrs ps = {0};
        for (size_t i = 0; i < x->params.count; ++i)
            md_vec_push(&ps, DF(d, "%s: %s", ident(d, x->params.items[i]->name), t(d, x->params.items[i]->type)));
        const char *body = e(d, x->lbody, 0);
        if (ir_teq(x->ty->elem, T_NONE) && !ir_teq(x->lbody->ty, T_NONE)) body = DF(d, "_ = %s", body);
        DEx r = dx(DF(d, "{ (%s) -> %s in %s }", join(d, &ps, ", "), t(d, x->ty->elem), body), A_);
        md_vec_free(&ps);
        return r;
    }
    case IR_CALLVALUE: {
        const char *f = e(d, x->callee, A_);
        return dx(DF(d, "%s(%s)", f, args_of(d, &x->args)), A_);
    }
    case IR_ERRORMESSAGE: return dx(DF(d, "%s.message", ident(d, x->var)), A_);
    case IR_COPYOF: return e_(d, x->operand);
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

static void stmt(Dyn *d, const IrNode *s) {
    switch (s->k) {
    case IR_VARDECL:
        DW(d, DF(d, "%s %s: %s = %s%s", s->mutable_ ? "var" : "let", ident(d, s->name), t(d, s->vtype), tr(s->value),
                 e(d, s->value, 0)));
        break;
    case IR_ASSIGN: {
        const IrNode *tg = s->target;
        const char *try_ = tr2(s->value, tg);
        if (tg->k == IR_INDEX && IS(tg->recv, "list")) {
            const char *o = lval(d, tg->obj), *i = e(d, tg->index, 0);
            DW(d, DF(d, "%sMdc.setAt(&%s, %s, %s)", try_, o, i, e(d, s->value, 0)));
        } else if (tg->k == IR_INDEX) {
            const char *o = lval(d, tg->obj), *i = e(d, tg->index, 0);
            DW(d, DF(d, "%s[%s] = %s%s", o, i, try_, e(d, s->value, 0)));
        } else {
            const char *l = lval(d, tg);
            DW(d, DF(d, "%s = %s%s", l, try_, e(d, s->value, 0)));
        }
        break;
    }
    case IR_AUGASSIGN: {
        const IrNode *tg = s->target;
        const char *try_ = tr(s->value);
        bool simple_op = IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*");
        if (tg->k == IR_INDEX || !simple_op || tg->ty->kind == TY_LIST) {
            const char *nv = binop(d, s->op, tg, s->value, tg->ty);
            if (tg->k == IR_INDEX && IS(tg->recv, "list")) {
                const char *o = lval(d, tg->obj), *i = e(d, tg->index, 0);
                DW(d, DF(d, "%sMdc.setAt(&%s, %s, %s)", try_, o, i, nv));
            } else if (tg->k == IR_INDEX) {
                const char *o = lval(d, tg->obj), *i = e(d, tg->index, 0);
                DW(d, DF(d, "%s[%s] = %s%s", o, i, try_, nv));
            } else if (IS(s->op, "+") && tg->ty->kind == TY_LIST) {
                const char *l = lval(d, tg);
                DW(d, DF(d, "%s.append(contentsOf: %s%s)", l, try_, e(d, s->value, 0)));
            } else {
                DW(d, DF(d, "%s = %s%s", lval(d, tg), try_, nv));
            }
        } else {
            const char *l = lval(d, tg);
            DW(d, DF(d, "%s %s= %s%s", l, s->op, try_, e(d, s->value, 0)));
        }
        break;
    }
    case IR_EXPRSTMT: {
        const IrNode *x = s->expr;
        const char *prefix = tr(x);
        const char *code = e(d, x, 0);
        bool call = x->k == IR_CALL || x->k == IR_METHODCALL || x->k == IR_STATICCALL || x->k == IR_SUPERCALL;
        if (call && !ir_teq(x->ty, T_NONE)) {
            code = DF(d, "_ = %s%s", prefix, code);
            prefix = "";
        }
        DW(d, DF(d, "%s%s", prefix, code));
        break;
    }
    case IR_IF: {
        DW(d, DF(d, "if %s%s {", tr(s->cond), e(d, s->cond, 0)));
        indented(d, &s->then);
        const IrList *rest = &s->orelse;
        while (rest->count == 1 && rest->items[0]->k == IR_IF) {
            DW(d, DF(d, "} else if %s%s {", tr(rest->items[0]->cond), e(d, rest->items[0]->cond, 0)));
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
        DW(d, DF(d, "while %s%s {", tr(s->cond), e(d, s->cond, 0)));
        indented(d, &s->body);
        DW(d, "}");
        break;
    case IR_FORRANGE: {
        const char *step = s->has_step_const ? DF(d, "%lld", (long long)s->step_const) : e(d, s->step, 0);
        const char *a = e(d, s->start, 0);
        /* `var`: a new value given to the variable lasts until the next step, as in Python. stride traps on a zero
         * step and past the end of Int: a step known only at run time, or one that could get there, uses Mdc.steps. */
        bool own = !s->has_step_const || kit_range_wraps(s);
        DW(d, DF(d, own ? "for %s%s in Mdc.steps(%s, %s, %s) {" : "for %s%s in stride(from: %s, to: %s, by: %s) {",
                 kit_range_hidden(s) ? "var " : "", ident(d, s->var), a, e(d, s->stop, 0), step));
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_FOREACH: {
        const char *it = e(d, s->iter, A_);
        const char *src = IS(s->kind, "str") ? DF(d, "Mdc.chars(%s)", e(d, s->iter, 0))
                          : IS(s->kind, "keys") ? DF(d, "%s.keys", it)
                          : IS(s->kind, "values") ? DF(d, "%s.values", it)
                          : IS(s->kind, "items") ? DF(d, "%s.items", it) : it;
        const char *target;
        if (IS(s->kind, "items")) {
            IrStrs vs = {0};
            for (size_t i = 0; i < s->vars.count; ++i) md_vec_push(&vs, ident(d, s->vars.items[i]));
            target = DF(d, "(%s)", join(d, &vs, ", "));
            md_vec_free(&vs);
        } else {
            target = ident(d, s->vars.items[0]);
        }
        DW(d, DF(d, "for %s in %s%s {", target, tr(s->iter), src));
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_BREAK: DW(d, "break"); break;
    case IR_CONTINUE: DW(d, "continue"); break;
    case IR_RETURN: DW(d, s->value ? DF(d, "return %s%s", tr(s->value), e(d, s->value, 0)) : "return"); break;
    case IR_ASSERT: {
        const char *msg = s->msg ? DF(d, "\"assertion failed: \" + %s", e(d, s->msg, 0)) : "\"assertion failed\"";
        DW(d, DF(d, "if !(%s) { mdcPanic(%s) }", e(d, s->cond, 0), msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "throw MdcError(message: %s%s)", tr(s->msg), e(d, s->msg, 0))); break;
    case IR_TRY: {
        const char *var = ident(d, s->var && *s->var ? s->var : "mdcError");
        DW(d, "do {");
        indented(d, &s->body);
        DW(d, DF(d, "} catch let %s as MdcError {", var));
        kw_in(d->w);
        block(d, &s->handler);
        if (!s->handler.count) DW(d, DF(d, "_ = %s", var));
        kw_out(d->w);
        DW(d, "} catch {");
        DW(d, "    mdcPanic(\"\\(error)\")");
        DW(d, "}");
        break;
    }
    case IR_MATCH: {
        if (kit_match_breaks(s)) {         /* `break` must leave the loop, not a switch */
            IrList lowered = {0};
            kit_lower_match(d->A, s, &lowered);
            block(d, &lowered);
            md_vec_free(&lowered);
            break;
        }
        DW(d, DF(d, "switch %s {", e(d, s->subject, 0)));
        for (size_t i = 0; i < s->cases.count; ++i) {
            const IrList *body = s->cases.items[i].body;
            bool seen = false;
            for (size_t j = 0; j < i && !seen; ++j) seen = s->cases.items[j].body == body;
            if (seen) continue;
            IrStrs names = {0};
            bool any = false;
            for (size_t j = 0; j < s->cases.count; ++j) {
                if (s->cases.items[j].body != body) continue;
                if (s->cases.items[j].name) md_vec_push(&names, DF(d, ".%s", ident(d, s->cases.items[j].name)));
                else any = true;
            }
            DW(d, DF(d, "%s:", any ? "default" : DF(d, "case %s", join(d, &names, ", "))));
            md_vec_free(&names);
            kw_in(d->w);
            block(d, body);
            if (!body->count) DW(d, "break");
            kw_out(d->w);
        }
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
    for (size_t i = 0; i < f->params.count; ++i) {
        const IrParam *p = f->params.items[i];
        md_vec_push(&ps, DF(d, "_ %s: %s%s", ident(d, p->name), p->mut ? "inout " : "", pt(d, p->type)));
    }
    const char *params = join(d, &ps, ", ");
    md_vec_free(&ps);
    const char *ret = ir_teq(f->ret, T_NONE) ? "" : DF(d, " -> %s", t(d, f->ret));
    return DF(d, "func %s%s(%s)%s%s", ident(d, mapped(f->name)), tp, params, f->fails ? " throws" : "", ret);
}

static bool overrides_class(Dyn *d, const IrClass *c, const char *name) {
    const IrClass *cur = c->base ? md_map_get(&d->m->classes, c->base->name) : NULL;
    while (cur) {
        if (md_map_has(&cur->methods, name)) return true;
        cur = cur->base ? md_map_get(&d->m->classes, cur->base->name) : NULL;
    }
    return false;
}

static void prologue(Dyn *d, const IrFunc *f) {
    for (size_t i = 0; i < f->params.count; ++i) {
        const char *n = f->params.items[i]->name;
        if (md_map_has(&f->reassigned, n)) DW(d, DF(d, "var %s = %s", ident(d, n), ident(d, n)));
    }
}

static void method(Dyn *d, const IrClass *c, const IrFunc *f) {
    doc(d, f->doc);
    if (IS(f->name, "__str__")) {
        DW(d, DF(d, "%svar description: String {", c->base && !ir_is_record(c) ? "override " : ""));
        indented(d, &f->body);
        DW(d, "}");
        return;
    }
    const char *mods = DF(d, "%s%s", f->static_ ? "static " : "", overrides_class(d, c, f->name) ? "override " : "");
    DW(d, DF(d, "%s%s {", mods, sig(d, f)));
    kw_in(d->w);
    if (f->abstract) {
        DW(d, DF(d, "fatalError(\"%s.%s is abstract\")", c->name, f->name));
    } else {
        prologue(d, f);
        block(d, &f->body);
    }
    kw_out(d->w);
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

static void cls(Dyn *d, const IrClass *c) {
    KWriter *w = d->w;
    const char *tp = c->tparams.count ? DF(d, "<%s>", join(d, &c->tparams, ", ")) : "";
    doc(d, c->doc);
    Bindings binds = {0};
    bindings(d, c, &binds);
    if (ir_is_interface(c)) {
        /* a generic interface is a protocol with primary associated types: `protocol Container<T>` */
        IrStrs parents = {0}, where = {0};
        for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&parents, c->interfaces.items[i]->name);
        if (!parents.count) md_vec_push(&parents, "CustomStringConvertible");
        for (size_t i = 0; i < binds.count; ++i) md_vec_push(&where, DF(d, "%s == %s", binds.items[i].name, binds.items[i].type));
        DW(d, DF(d, "protocol %s%s: %s%s {", c->name, tp, join(d, &parents, ", "),
                 where.count ? DF(d, " where %s", join(d, &where, ", ")) : ""));
        md_vec_free(&parents);
        md_vec_free(&where);
        kw_in(w);
        for (size_t i = 0; i < c->tparams.count; ++i) DW(d, DF(d, "associatedtype %s", c->tparams.items[i]));
        md_map_each(&c->methods, me) DW(d, sig(d, me->value));
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
        md_vec_free(&binds);
        return;
    }
    bool record = ir_is_record(c);
    IrStrs conforms = {0};
    if (c->base) md_vec_push(&conforms, t(d, c->base));
    for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&conforms, c->interfaces.items[i]->name);
    if (!c->base) md_vec_push(&conforms, "CustomStringConvertible");
    if (record) md_vec_push(&conforms, "MdcValue");
    DW(d, DF(d, "%s %s%s: %s {", record ? "struct" : "class", c->name, tp, join(d, &conforms, ", ")));
    md_vec_free(&conforms);
    kw_in(w);
    for (size_t i = 0; i < binds.count; ++i) DW(d, DF(d, "typealias %s = %s", binds.items[i].name, binds.items[i].type));
    md_vec_free(&binds);
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "%s %s: %s", record ? "let" : "var", ident(d, c->fields.items[i]->name), t(d, c->fields.items[i]->type)));
    kw_empty(w);
    IrFields order = {0};
    ctor_order(d, c->name, &order);
    IrStrs params = {0};
    for (size_t i = 0; i < order.count; ++i) {
        const IrField *f = order.items[i];
        const char *dflt = f->default_ ? DF(d, " = %s", e(d, f->default_, 0)) : "";
        md_vec_push(&params, DF(d, "_ %s: %s%s", ident(d, f->name), pt(d, f->type), dflt));
    }
    md_vec_free(&order);
    const char *override = c->base && !c->fields.count ? "override " : "";
    DW(d, DF(d, "%sinit(%s)%s {", override, join(d, &params, ", "), c->ctor_fails ? " throws" : ""));
    md_vec_free(&params);
    kw_in(w);
    for (size_t i = 0; i < c->fields.count; ++i) {
        const char *n = ident(d, c->fields.items[i]->name);
        DW(d, DF(d, "self.%s = %s", n, n));
    }
    if (c->base) {
        const IrClass *base = md_map_get(&d->m->classes, c->base->name);
        IrFields border = {0};
        ctor_order(d, c->base->name, &border);
        IrStrs names = {0};
        for (size_t i = 0; i < border.count; ++i) md_vec_push(&names, ident(d, border.items[i]->name));
        DW(d, DF(d, "%ssuper.init(%s)", base && base->ctor_fails ? "try " : "", join(d, &names, ", ")));
        md_vec_free(&names);
        md_vec_free(&border);
    }
    KitRules rs = {0};
    kit_rule_checks(d->A, c, &rs);
    for (size_t i = 0; i < rs.count; ++i) {
        const IrField *f = rs.items[i].field;
        const char *k = rs.items[i].kind;
        const char *v = DF(d, "self.%s", ident(d, f->name));
        const char *cond;
        if (IS(k, "required")) {
            cond = DF(d, "%s.isEmpty", v);
        } else if (IS(k, "lo")) {
            cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", kit_bound(d->A, f, f->lo));
        } else if (IS(k, "hi")) {
            cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", kit_bound(d->A, f, f->hi));
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&parts, DF(d, "%s != %s", v, sw(d, f->one_of.items[j])));
            cond = join(d, &parts, " && ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if %s { throw MdcError(message: %s) }", cond, sw(d, rs.items[i].message)));
    }
    md_vec_free(&rs);
    if (c->post_init) block(d, &c->post_init->body);
    kw_out(w);
    DW(d, "}");
    md_map_each(&c->methods, me) {
        kw_empty(w);
        method(d, c, me->value);
    }
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!md_map_has(&c->methods, "__str__") && !inherits_str(d, c)) {
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&parts, DF(d, "\"%s=\" + Mdc.repr(self.%s)", fields.items[i]->name, ident(d, fields.items[i]->name)));
        kw_empty(w);
        const char *body = fields.count ? DF(d, "\"%s(\" + %s + \")\"", c->name, join(d, &parts, " + \", \" + "))
                                        : DF(d, "\"%s()\"", c->name);
        DW(d, DF(d, "%svar description: String { %s }", c->base ? "override " : "", body));
        md_vec_free(&parts);
    }
    if (record) {
        kw_empty(w);
        DW(d, "func mdcEq(_ other: Any) -> Bool {");
        kw_in(w);
        DW(d, DF(d, "guard let o = other as? %s%s else { return false }", c->name, tp));
        if (md_map_has(&c->methods, "__eq__")) {
            DW(d, "return self.mdcEqual(o)");
        } else {
            IrStrs parts = {0};
            for (size_t i = 0; i < fields.count; ++i) {
                const char *n = ident(d, fields.items[i]->name);
                md_vec_push(&parts, DF(d, "Mdc.eq(self.%s, o.%s)", n, n));
            }
            DW(d, DF(d, "return %s", parts.count ? join(d, &parts, " && ") : "true"));
            md_vec_free(&parts);
        }
        kw_out(w);
        DW(d, "}");
        for (size_t i = 0; i < sizeof OPS / sizeof *OPS; ++i) {
            const IrFunc *f = md_map_get(&c->methods, OPS[i][0]);
            if (!f) continue;
            kw_empty(w);
            DW(d, DF(d, "static func %s (lhs: %s%s, rhs: %s)%s -> %s {", OPS[i][1], c->name, tp,
                     t(d, f->params.items[0]->type), f->fails ? " throws" : "", t(d, f->ret)));
            DW(d, DF(d, "    %slhs.%s(rhs)", f->fails ? "try " : "", mapped(OPS[i][0])));
            DW(d, "}");
        }
    }
    md_vec_free(&fields);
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

static const KitPack PACK = {"swift", false, glue};

static const char *module(Dyn *d) {
    const IrModule *m = d->m;
    KWriter *w = d->w;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "// Build: swiftc -O main.swift mdc.swift -o %s", m->name));
    DW(d, "import Foundation");
    kw_empty(w);
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        DW(d, DF(d, "let %s: %s = %s", k->name, t(d, k->type), e(d, k->value, 0)));
    }
    if (m->consts.live) kw_empty(w);
    md_map_each(&m->enums, ee) {
        const IrEnum *en = ee->value;
        DW(d, DF(d, "enum %s: Int, CustomStringConvertible {", en->name));
        kw_in(w);
        for (size_t i = 0; i < en->members.count; ++i)
            DW(d, DF(d, "case %s = %lld", ident(d, en->members.items[i].name), (long long)en->members.items[i].value));
        kw_empty(w);
        DW(d, "var mdcName: String {");
        kw_in(w);
        DW(d, "switch self {");
        for (size_t i = 0; i < en->members.count; ++i)
            DW(d, DF(d, "case .%s: return \"%s\"", ident(d, en->members.items[i].name), en->members.items[i].name));
        DW(d, "}");
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
        DW(d, "var description: String {");
        kw_in(w);
        DW(d, "switch self {");
        for (size_t i = 0; i < en->members.count; ++i)
            DW(d, DF(d, "case .%s: return \"%s.%s\"", ident(d, en->members.items[i].name), en->name, en->members.items[i].name));
        DW(d, "}");
        kw_out(w);
        DW(d, "}");
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
    }
    IrClassVec classes = {0};
    ir_class_order(m, &classes);
    for (size_t i = 0; i < classes.count; ++i) cls(d, classes.items[i]);
    md_vec_free(&classes);
    IrStrs top = {0}, native = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "//", NULL, false, &top, &native);
    for (size_t i = 0; i < native.count; ++i) DW(d, native.items[i]);
    md_vec_free(&top);
    md_vec_free(&native);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (f->native) continue;
        doc(d, f->doc);
        DW(d, DF(d, "%s {", sig(d, f)));
        kw_in(w);
        prologue(d, f);
        block(d, &f->body);
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
    }
    DW(d, "func run() throws {");
    indented(d, &m->main);
    DW(d, "}");
    kw_empty(w);
    DW(d, "do {");
    DW(d, "    try run()");
    DW(d, "} catch let e as MdcError {");
    DW(d, "    FileHandle.standardError.write((\"error: \" + e.message + \"\\n\").data(using: .utf8)!)");
    DW(d, "    exit(1)");
    DW(d, "}");
    return kw_text(w);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "main.swift", module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.swift");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    d->indent_unit = "    ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *native_sig_text(Dyn *d, const IrFunc *f) { return sig(d, f); }

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, native_sig_text); }

static char *available(const MdHost *host) {
    char *swiftc = bk_find_tool(host, (const char *const[]){"swiftc", NULL}, NULL);
    if (!swiftc) return bk_strdup("no swift toolchain on PATH");
    free(swiftc);
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
#if defined(_WIN32)
    const char *exe = bk_keepf("%s.exe", project);
#else
    const char *exe = bk_keep(project);
#endif
    char *swiftc = bk_find_tool(host, (const char *const[]){"swiftc", NULL}, NULL);
    const char *tool = bk_keep(swiftc ? swiftc : "swiftc");
    free(swiftc);
    const char *const *build = bk_argv_concat(bk_argv(tool, "-O", "-o", exe, NULL), bk_list(out_dir, false, ".swift"));
    return (MdRunCommands){NULL, build, bk_argv(bk_keepf("%s/%s", out_dir, exe), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "swift", "Swift", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
