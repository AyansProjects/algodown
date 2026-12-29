/* Algodown core -> C++20: `{name}.cpp` plus the header-only runtime `mdc.hpp`. A port of the reference compiler's
 * languages/cpp/backend.py.
 *
 * Classes are reference types (`std::shared_ptr`, virtual methods); records are value `struct`s; interfaces are
 * pure-virtual bases; generics are templates; enums are `enum class`; errors are `mdc::Error` exceptions. Methods
 * that don't change `self` are `const`. The small runtime in `mdc.hpp` provides Python-identical printing, floor
 * division, ordered dicts and bounds-checked indexing. Linked .cpp/.cc/.cxx files compile with the program. */
#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const MATH_FUNCS[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                         "sinh", "cosh", "tanh", "atan2", NULL};
static const char *const REC_OPS[][2] = {{"__add__", "+"}, {"__sub__", "-"}, {"__mul__", "*"}, {"__truediv__", "/"},
                                         {"__lt__", "<"}, {"__le__", "<="}, {"__gt__", ">"}, {"__ge__", ">="},
                                         {"__eq__", "=="}};
static const char *const CLASS_OPS[][2] = {
    {"__add__", "op_add"}, {"__sub__", "op_sub"}, {"__mul__", "op_mul"}, {"__truediv__", "op_div"},
    {"__lt__", "op_lt"}, {"__le__", "op_le"}, {"__gt__", "op_gt"}, {"__ge__", "op_ge"}, {"__eq__", "op_eq"},
    {"__str__", "mdc_str"}};
static const char *const CPP_KEYWORDS[] = {
    "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "case", "catch", "char",
    "char8_t", "char16_t", "char32_t", "class", "compl", "concept", "const", "consteval", "constexpr", "constinit",
    "const_cast", "co_await", "co_return", "co_yield", "decltype", "default", "delete", "do", "double",
    "dynamic_cast", "enum", "explicit", "export", "extern", "float", "friend", "goto", "inline", "int", "long",
    "mutable", "namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq", "private",
    "protected", "public", "register", "reinterpret_cast", "requires", "short", "signed", "sizeof", "static",
    "static_assert", "static_cast", "struct", "switch", "template", "this", "thread_local", "throw", "typedef",
    "typeid", "typename", "union", "unsigned", "using", "virtual", "void", "volatile", "wchar_t", "xor", "xor_eq",
    "main", "std", "mdc", "true", "false", "out", "final", "override",
    /* macros of the C headers the program includes: a variable or constant can't have these names */
    "NULL", "EOF", "INFINITY", "NAN", "HUGE_VAL", "INT64_MIN", "INT64_MAX", "UINT64_MAX", "SIZE_MAX", "INT_MIN",
    "INT_MAX", "CHAR_BIT", "RAND_MAX", "BUFSIZ", "EXIT_SUCCESS", "EXIT_FAILURE", "M_PI", "M_E", "assert", "errno",
    "stdin", "stdout", "stderr", NULL};
static const char *const HEADERS[] = {"h", "hpp", "hh", "hxx", NULL};

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

static const char *rec_op(const char *name) {
    for (size_t i = 0; i < sizeof REC_OPS / sizeof *REC_OPS; ++i)
        if (IS(REC_OPS[i][0], name)) return REC_OPS[i][1];
    return NULL;
}

static const char *class_op(const char *name) {
    for (size_t i = 0; i < sizeof CLASS_OPS / sizeof *CLASS_OPS; ++i)
        if (IS(CLASS_OPS[i][0], name)) return CLASS_OPS[i][1];
    return NULL;
}

/* C++ keywords (and names the generated code uses) get a trailing underscore: `double` -> `double_`. */
static const char *ident(Dyn *d, const char *n) { return in_list(CPP_KEYWORDS, n) || dyn_c_library_name(d, n) ? DF(d, "%s_", n) : n; }

static const char *cstr(Dyn *d, const char *s) { return kit_replace(d->A, dyn_json_str(d->A, s), "\\u007f", "\\x7f"); }

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }


/* ------------------------------------------------------------------------------------------------ types */

static const IrClass *class_of(Dyn *d, const char *name) { return md_map_get(&d->m->classes, name); }

/* `Name<args>`: a named type as written in C++ before any shared_ptr */
static const char *t(Dyn *d, const IrType *ty);

static const char *bare(Dyn *d, const IrType *ty) {
    if (!ty->nargs) return ty->name;
    IrStrs args = {0};
    for (size_t i = 0; i < ty->nargs; ++i) md_vec_push(&args, t(d, ty->args[i]));
    const char *s = DF(d, "%s<%s>", ty->name, join(d, &args, ", "));
    md_vec_free(&args);
    return s;
}

static const char *t(Dyn *d, const IrType *ty) {
    if (ir_teq(ty, T_INT)) return "int64_t";
    if (ir_teq(ty, T_FLOAT)) return "double";
    if (ir_teq(ty, T_BOOL)) return "bool";
    if (ir_teq(ty, T_STR)) return "std::string";
    if (ir_teq(ty, T_NONE)) return "void";
    switch (ty->kind) {
    case TY_LIST: return DF(d, "std::vector<%s>", t(d, ty->elem));
    case TY_DICT: return DF(d, "mdc::Dict<%s, %s>", t(d, ty->elem), t(d, ty->value));
    case TY_SET: return DF(d, "std::set<%s>", t(d, ty->elem));
    case TY_OPT: return DF(d, "std::optional<%s>", t(d, ty->elem));
    case TY_VAR: return ty->name;
    case TY_NAMED: {
        if (md_map_has(&d->m->enums, ty->name)) return ty->name;
        const char *name = bare(d, ty);
        const IrClass *c = class_of(d, ty->name);
        if (c && ir_is_record(c)) return name;
        return DF(d, "std::shared_ptr<%s>", name);
    }
    case TY_FUNC: {
        IrStrs ps = {0};
        for (size_t i = 0; i < ty->nargs; ++i) md_vec_push(&ps, t(d, ty->args[i]));
        const char *s = DF(d, "std::function<%s(%s)>", t(d, ty->elem), join(d, &ps, ", "));
        md_vec_free(&ps);
        return s;
    }
    default: dyn_unimplemented(d, ty->text ? ty->text : "type");
    }
}

/* t(ty)[len("std::shared_ptr<"):-1] */
static const char *unshared(Dyn *d, const IrType *ty) {
    const char *s = t(d, ty);
    size_t n = strlen(s), k = strlen("std::shared_ptr<");
    return n > k ? md_format(d->A, "%.*s", (int)(n - k - 1), s + k) : "";
}

static bool is_record_t(Dyn *d, const IrType *ty) {
    if (ty->kind != TY_NAMED) return false;
    const IrClass *c = class_of(d, ty->name);
    return c && ir_is_record(c);
}

static bool is_object_t(Dyn *d, const IrType *ty) {
    if (ty->kind != TY_NAMED) return false;
    const IrClass *c = class_of(d, ty->name);
    return c && !ir_is_record(c);
}

static const char *param_t(Dyn *d, const IrParam *p, bool by_value) {
    const IrType *ty = p->type;
    if (p->mut) return DF(d, "%s&", t(d, ty));
    if (by_value) return t(d, ty);         /* the body gives it a new value: a const& can't be assigned */
    if (ir_teq(ty, T_STR) || ir_is_collection(ty) || ty->kind == TY_VAR || ty->kind == TY_OPT || ty->kind == TY_FUNC ||
        is_record_t(d, ty))
        return DF(d, "const %s&", t(d, ty));
    return t(d, ty);
}

static const char *template_of(Dyn *d, const IrStrs *tparams) {
    if (!tparams->count) return "";
    IrStrs ps = {0};
    for (size_t i = 0; i < tparams->count; ++i) md_vec_push(&ps, DF(d, "typename %s", tparams->items[i]));
    const char *s = DF(d, "template <%s>\n", join(d, &ps, ", "));
    md_vec_free(&ps);
    return s;
}

static const char *cname(Dyn *d, const IrClass *c) {
    return c->tparams.count ? DF(d, "%s<%s>", c->name, join(d, &c->tparams, ", ")) : c->name;
}

static const char *method_name(Dyn *d, const IrClass *c, const char *name) {
    const char *op = rec_op(name);
    if (ir_is_record(c) && op) return DF(d, "operator%s", op);
    const char *mapped = class_op(name);
    return mapped ? mapped : ident(d, name);
}

/* ------------------------------------------------------------------------------------------------ expressions */

static DEx e_(Dyn *d, const IrNode *x);

static const char *e(Dyn *d, const IrNode *x, int prec) {
    DEx r = e_(d, x);
    return r.p < prec ? DF(d, "(%s)", r.s) : r.s;
}

static DEx dx(const char *s, int p) { return (DEx){s, p}; }

/* ------------------------------------------------------------------------------------------------ evaluation order */

/* Algodown evaluates operands and arguments from left to right, once each (docs/semantics.md). C++ leaves the order of
 * a call's arguments and of most operators' operands unspecified (C++17 orders `a.f(b)`, `a[b]`, `&&`, `?:` and braced
 * lists, and `a = b` from the right). Where the order could show, the earlier operands are stored first, in source
 * order, in a lambda called at once: `[&] { auto mdc_t1 = f(1); return g(mdc_t1, f(2)); }()`. A list, dict or set
 * held in a variable or field is bound by reference, as Python passes the object itself. Operands whose order cannot
 * show stay in place. */

typedef struct {
    bool outside;                /* a constant or a default argument: a lambda there captures nothing */
} CppLang;

/* An operand: its node (NULL: code the backend wrote, which does nothing) and code. */
typedef struct {
    const IrNode *x;
    const char *code;
} POp;
typedef MD_VEC(POp) POps;

static void pop_add(POps *ops, const IrNode *x, const char *code) { md_vec_push(ops, ((POp){x, code})); }

/* int `+`, `-`, `*` are plain C++ operators here: they never stop the program, so their order cannot show */
static int fx(Dyn *d, const IrNode *x) { return kit_fx_wrapping(d->m, x); }

/* A variable, a field, or an item of one: storage that outlives the statement. */
static bool place(const IrNode *x) {
    if (x->k == IR_NAME || x->k == IR_RAW) return true;
    return (x->k == IR_FIELDGET || x->k == IR_INDEX) && place(x->obj);
}

/* A list, dict or set in a place is bound by reference: Python passes the object itself. */
static bool by_ref(const IrNode *x) {
    const IrType *ty = x->ty;
    return (ty->kind == TY_LIST || ty->kind == TY_DICT || ty->kind == TY_SET) && place(x);
}

/* Whether the value belongs to a variable, and so outlives the statement that names it. */
static bool lasting(const IrNode *x) {
    switch (x->k) {
    case IR_NAME: return true;
    case IR_FIELDGET: case IR_INDEX: return lasting(x->obj);
    case IR_UNWRAP: case IR_UPCAST: return lasting(x->operand);
    case IR_IFEXP: return lasting(x->then_x) && lasting(x->else_x);
    default: return false;
    }
}

/* Before C++23, `for (x : make().keys())` destroys make()'s result before the first step. `part`: the loop asks the value
 * for a part of itself. A new value that the loop uses whole does live as long as the loop. */
static bool dangles(const IrNode *x, bool part) {
    bool inside = x->k == IR_FIELDGET || x->k == IR_INDEX || x->k == IR_UNWRAP || x->k == IR_UPCAST || x->k == IR_IFEXP;
    return !lasting(x) && (part || inside);
}

/* `auto mdc_tN = code;` (`auto&&` for by_ref), and the name. */
static const char *store(Dyn *d, const IrNode *x, const char *code, const char **decl) {
    const char *name = DF(d, "mdc_t%d", ++d->tmp);
    *decl = DF(d, "%s %s = %s;", by_ref(x) ? "auto&&" : "auto", name, code);
    return name;
}

/* Stores each operand that must be evaluated before a later one and replaces its code by the stored name. Returns the
 * declarations, in order. */
static void order_ops(Dyn *d, POps *ops, IrStrs *decls) {
    if (ops->count < 2) return;
    int *f = md_alloc(d->A, sizeof *f * ops->count);
    for (size_t i = 0; i < ops->count; ++i) f[i] = fx(d, ops->items[i].x);
    for (size_t i = 0; i + 1 < ops->count; ++i) {
        bool clash = false;
        for (size_t j = i + 1; j < ops->count && !clash; ++j) clash = kit_fx_clash(f[i], f[j]);
        const IrNode *x = ops->items[i].x;
        if (!clash || ir_teq(x->ty, T_NONE)) continue;
        const char *decl;
        ops->items[i].code = store(d, x, ops->items[i].code, &decl);
        md_vec_push(decls, decl);
    }
}

/* order_ops for an expression: the declarations on one line ("" for none). */
static const char *order(Dyn *d, POps *ops) {
    IrStrs decls = {0};
    order_ops(d, ops, &decls);
    const char *s = join(d, &decls, " ");
    md_vec_free(&decls);
    return s;
}

/* r after the declarations in decls. */
static DEx in_order(Dyn *d, const char *decls, DEx r) {
    if (!*decls) return r;
    const CppLang *L = d->lang;
    return dx(DF(d, "[%s] { %s return %s; }()", L->outside ? "" : "&", decls, r.s), A_);
}

static const char *ops_join(Dyn *d, const POps *ops, size_t from) {
    IrStrs codes = {0};
    for (size_t i = from; i < ops->count; ++i) md_vec_push(&codes, ops->items[i].code);
    const char *s = join(d, &codes, ", ");
    md_vec_free(&codes);
    return s;
}

static void args_add(Dyn *d, POps *ops, const IrList *xs) {
    for (size_t i = 0; i < xs->count; ++i) pop_add(ops, xs->items[i], e(d, xs->items[i], 0));
}

/* fn(operands) with the operands in order; frees ops. */
static DEx call_ops(Dyn *d, const char *fn, POps *ops) {
    const char *decls = order(d, ops);
    DEx r = dx(DF(d, "%s(%s)", fn, ops_join(d, ops, 0)), A_);
    md_vec_free(ops);
    return in_order(d, decls, r);
}

static DEx call_args(Dyn *d, const char *fn, const IrList *xs) {
    POps ops = {0};
    args_add(d, &ops, xs);
    return call_ops(d, fn, &ops);
}

/* fn(o, xs...) */
static DEx call_on(Dyn *d, const char *fn, const IrNode *o, const IrList *xs) {
    POps ops = {0};
    pop_add(&ops, o, e(d, o, 0));
    args_add(d, &ops, xs);
    return call_ops(d, fn, &ops);
}

/* `l op r` (a operator or a runtime function) with l before r. */
static DEx binop_ops(Dyn *d, const char *op, const IrNode *left, const char *lcode, const IrNode *right, const IrType *ty);

static const char *args_of(Dyn *d, const IrList *xs) {
    IrStrs out = {0};
    for (size_t i = 0; i < xs->count; ++i) md_vec_push(&out, e(d, xs->items[i], 0));
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

/* An expression used where a value of a type is needed (None for optionals). */
static const char *value(Dyn *d, const IrNode *x) {
    if (x->k == IR_CONST && x->cv == CV_NONE) return "std::nullopt";
    return e(d, x, 0);
}

/* `a->` for objects, `a.` for values, `this->` for self. */
static const char *obj(Dyn *d, const IrNode *x) {
    if (x->k == IR_NAME && IS(x->kind, "self")) return "this->";
    return DF(d, "%s%s", e(d, x, A_), is_object_t(d, x->ty) ? "->" : ".");
}

/* lcode: the left operand's code when it is not e(left) (a stored target), else NULL. */
static DEx binop_ops(Dyn *d, const char *op, const IrNode *left, const char *lcode, const IrNode *right, const IrType *ty) {
    bool is_int = ir_teq(ty, T_INT);
    const char *fn = IS(op, "/")                            ? "mdc::div"
                     : IS(op, "//")                         ? (is_int ? "mdc::floordiv" : "mdc::floordiv_f")
                     : IS(op, "%")                          ? (is_int ? "mdc::mod" : "mdc::mod_f")
                     : IS(op, "**")                         ? (is_int ? "mdc::ipow" : "std::pow")
                     : IS(op, "+") && ty->kind == TY_LIST   ? "mdc::concat"
                     : IS(op, "*") && ir_teq(ty, T_STR)     ? "mdc::repeat"
                                                            : NULL;
    int p = fn ? 0 : kit_prec(op);
    POps ops = {0};
    pop_add(&ops, left, lcode ? lcode : e(d, left, p));
    pop_add(&ops, right, e(d, right, fn ? 0 : p + 1));
    if (fn) return call_ops(d, fn, &ops);
    const char *decls = order(d, &ops);
    DEx r = dx(DF(d, "%s %s %s", ops.items[0].code, op, ops.items[1].code), p);
    md_vec_free(&ops);
    return in_order(d, decls, r);
}

static DEx rt_call(Dyn *d, const char *n, const IrNode *o, const IrList *a) { return call_on(d, DF(d, "mdc::%s", n), o, a); }

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "print")) return call_args(d, "mdc::print", a);
    if (IS(n, "read_line") || IS(n, "arguments") || IS(n, "read_text") || IS(n, "write_text") || IS(n, "file_exists"))
        return call_args(d, DF(d, "mdc::%s", n), a);
    if (IS(n, "len")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc::len(%s)", e(d, a0, 0)), A_);
        return dx(DF(d, "static_cast<int64_t>(%s.size())", e(d, a0, A_)), A_);
    }
    if (IS(n, "repr")) return dx(DF(d, "mdc::repr(%s)", e(d, a0, 0)), A_);
    if (IS(n, "str")) return dx(DF(d, "mdc::str(%s)", e(d, a0, 0)), A_);
    if (IS(n, "int")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc::parse_int(%s)", e(d, a0, 0)), A_);
        return dx(DF(d, "static_cast<int64_t>(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "float")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc::parse_float(%s)", e(d, a0, 0)), A_);
        if (a0->k == IR_CONST) {
            double v = a0->cv == CV_FLOAT ? a0->f : a0->cv == CV_BOOL ? (a0->b ? 1.0 : 0.0) : (double)a0->i;
            return dx(kit_repr_float(d->A, v), A_);
        }
        return dx(DF(d, "static_cast<double>(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "abs")) return dx(DF(d, "std::abs(%s)", e(d, a0, 0)), A_);
    if (IS(n, "enum_name")) return dx(DF(d, "mdc_name(%s)", e(d, a0, 0)), A_);
    if (IS(n, "enum_value")) return dx(DF(d, "((int64_t)%s)", e(d, a0, 0)), A_);
    if (IS(n, "floor") || IS(n, "ceil")) return dx(DF(d, "((int64_t)std::%s(%s))", n, e(d, a0, 0)), A_);
    if (in_list(MATH_FUNCS, n)) return dx(DF(d, "mdc::math(%s)", call_args(d, DF(d, "std::%s", n), a).s), A_);
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return dx(DF(d, "mdc::%s(%s)", n, e(d, a0, 0)), A_);
        /* std::min<T>: a plain literal (an `int`) beside an int64_t would leave T ambiguous */
        IrStrs items = {0};
        for (size_t i = 0; i < a->count; ++i) {
            const IrNode *v = a->items[i];
            md_vec_push(&items, ir_teq(v->ty, x->ty) ? e(d, v, 0) : DF(d, "static_cast<%s>(%s)", t(d, x->ty), e(d, v, 0)));
        }
        const char *s = DF(d, "std::%s<%s>({%s})", n, t(d, x->ty), kit_join(d->A, &items, ", "));
        md_vec_free(&items);
        return dx(s, A_);
    }
    if (IS(n, "parallel_sum") || IS(n, "fast_fma")) return call_args(d, DF(d, "mdc::%s", n), a);
    if (IS(n, "sum")) return dx(DF(d, "mdc::sum(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set")) return dx(DF(d, "mdc::to_set(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set_items")) return dx(DF(d, "mdc::items(%s)", e(d, a0, 0)), A_);
    if (IS(n, "sorted_by")) return call_args(d, "mdc::sorted_by", a);
    if (IS(n, "min_by") || IS(n, "max_by")) {
        /* the list and the key; the runtime takes no third argument */
        IrList two = {a->items, a->count < 2 ? a->count : 2, 0};
        return call_args(d, DF(d, "mdc::%s", n), &two);
    }
    if (IS(n, "sorted")) return dx(DF(d, "mdc::sorted(%s)", e(d, a0, 0)), A_);
    if (IS(n, "round")) {
        if (a->count == 2) return call_args(d, "mdc::round_to", a);
        return dx(DF(d, "mdc::round_int(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "some")) return dx(DF(d, "%s(%s)", t(d, x->ty), e(d, a0, 0)), A_);
    if (IS(n, "range")) return call_args(d, "mdc::range", a);
    dyn_unimplemented(d, n);
}

static DEx bmethod(Dyn *d, const IrNode *x) {
    const IrNode *o = x->obj;
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "sort_by")) return call_on(d, "mdc::sort_by", o, a);
    if (IS(x->recv, "str")) {
        if (IS(n, "join")) return call_on(d, "mdc::join", o, a);
        if (IS(n, "isdigit") || IS(n, "isalpha") || IS(n, "isspace") || IS(n, "title"))
            dyn_unimplemented(d, DF(d, "str.%s on C++", n));
        return rt_call(d, n, o, a);
    }
    if (IS(x->recv, "list")) {
        if (IS(n, "append")) {
            const char *so = e(d, o, A_);
            return dx(DF(d, "%s.push_back(%s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "clear")) return dx(DF(d, "%s.clear()", e(d, o, A_)), A_);
        if (IS(n, "reverse")) {
            const char *so = e(d, o, A_);
            return dx(DF(d, "std::reverse(%s.begin(), %s.end())", so, so), A_);
        }
        if (IS(n, "sort")) {
            const char *so = e(d, o, A_);
            return dx(DF(d, "std::stable_sort(%s.begin(), %s.end())", so, so), A_);
        }
        return rt_call(d, n, o, a);
    }
    if (IS(x->recv, "set")) {
        if (IS(n, "add")) {
            const char *so = e(d, o, A_);
            return dx(DF(d, "%s.insert(%s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "discard")) {
            const char *so = e(d, o, A_);
            return dx(DF(d, "%s.erase(%s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "clear")) return dx(DF(d, "%s.clear()", e(d, o, A_)), A_);
        return rt_call(d, DF(d, "set_%s", n), o, a);
    }
    if (IS(n, "keys") || IS(n, "values")) return dx(DF(d, "%s.%s()", e(d, o, A_), n), A_);
    POps ops = {0};
    pop_add(&ops, o, e(d, o, A_));
    args_add(d, &ops, a);
    const char *decls = order(d, &ops);
    DEx r = dx(DF(d, "%s.%s(%s)", ops.items[0].code, n, ops_join(d, &ops, 1)), A_);
    md_vec_free(&ops);
    return in_order(d, decls, r);
}

static DEx fstring(Dyn *d, const IrNode *x) {
    POps parts = {0};                    /* a part stores its text: `mdc::str(e)` is no later than e */
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            if (*part->text) pop_add(&parts, NULL, DF(d, "std::string(%s)", cstr(d, part->text)));
        } else if (part->spec && *part->spec) {
            size_t len = strlen(part->spec);
            const char *digits = len >= 2 ? md_format(d->A, "%.*s", (int)(len - 2), part->spec + 1) : "";
            pop_add(&parts, part->expr, DF(d, "mdc::fixed(%s, %s)", e(d, part->expr, 0), digits));
        } else if (ir_teq(part->expr->ty, T_STR)) {
            pop_add(&parts, part->expr, e(d, part->expr, PREC_ADD + 1));
        } else {
            pop_add(&parts, part->expr, DF(d, "mdc::str(%s)", e(d, part->expr, 0)));
        }
    }
    if (!parts.count) return dx("std::string(\"\")", A_);
    const char *decls = order(d, &parts);
    IrStrs codes = {0};
    for (size_t i = 0; i < parts.count; ++i) md_vec_push(&codes, parts.items[i].code);
    DEx r = dx(join(d, &codes, " + "), PREC_ADD);
    md_vec_free(&codes);
    md_vec_free(&parts);
    return in_order(d, decls, r);
}

static const char *targs_of(Dyn *d, const IrTypes *targs) {
    if (!targs->count) return "";
    IrStrs ts = {0};
    for (size_t i = 0; i < targs->count; ++i) md_vec_push(&ts, t(d, targs->items[i]));
    const char *s = join(d, &ts, ", ");
    md_vec_free(&ts);
    return s;
}

static DEx e_(Dyn *d, const IrNode *x) {
    switch (x->k) {
    case IR_RAW: return dx(x->code, A_);
    case IR_CONST:
        switch (x->cv) {
        case CV_NONE: return dx("std::nullopt", A_);
        case CV_BOOL: return dx(x->b ? "true" : "false", A_);
        case CV_INT:
            if (x->i > -2147483648LL && x->i < 2147483648LL) return dx(DF(d, "%lld", (long long)x->i), A_);
            /* 2^63 has no signed literal to negate */
            return dx(x->i == INT64_MIN ? "INT64_MIN" : DF(d, "INT64_C(%lld)", (long long)x->i), A_);
        case CV_FLOAT:
            if (isnan(x->f)) return dx("NAN", A_);
            if (isinf(x->f)) return dx(x->f > 0 ? "INFINITY" : "-INFINITY", A_);
            return dx(kit_repr_float(d->A, x->f), A_);
        case CV_STR: return dx(DF(d, "std::string(%s)", cstr(d, x->s)), A_);
        }
        break;
    case IR_NAME: return dx(IS(x->kind, "self") ? "(*this)" : ident(d, x->id), A_);
    case IR_FIELDGET: return dx(DF(d, "%s%s", obj(d, x->obj), ident(d, x->name)), A_);
    case IR_ENUMMEMBER: return dx(DF(d, "%s::%s", x->enum_, x->member), A_);
    case IR_NEW: {
        const IrClass *c = class_of(d, x->cls);
        const char *name = x->targs.count ? DF(d, "%s<%s>", x->cls, targs_of(d, &x->targs)) : x->cls;
        return call_args(d, c && ir_is_record(c) ? name : DF(d, "std::make_shared<%s>", name), &x->args);
    }
    case IR_CALL: {
        /* explicit template arguments: C++ deduces `T` from every argument separately, so `first(xs, 0)` with `xs` a
         * vector<int64_t> and `0` an int, or a lambda, or a derived class, would not compile */
        const char *targs = x->targs.count ? DF(d, "<%s>", targs_of(d, &x->targs)) : "";
        return call_args(d, DF(d, "%s%s", ident(d, x->func), targs), &x->args);
    }
    case IR_METHODCALL: {
        const IrClass *c = class_of(d, x->cls);
        const char *op = rec_op(x->method);
        if (c && ir_is_record(c) && op) {
            bool cmp = IS(op, "==") || IS(op, "<") || IS(op, "<=") || IS(op, ">") || IS(op, ">=");
            int p = cmp ? PREC_CMP : kit_prec(op);
            POps ops = {0};
            pop_add(&ops, x->obj, e(d, x->obj, p));
            pop_add(&ops, x->args.items[0], e(d, x->args.items[0], p + 1));
            const char *decls = order(d, &ops);
            DEx r = dx(DF(d, "%s %s %s", ops.items[0].code, op, ops.items[1].code), p);
            md_vec_free(&ops);
            return in_order(d, decls, r);
        }
        const char *name = method_name(d, c, x->method);
        if (x->targs.count && ir_find_method(d->m, x->cls, x->method, NULL, NULL))
            /* explicit, as for functions; `template` because the object's type may depend on a parameter */
            name = DF(d, "template %s<%s>", name, targs_of(d, &x->targs));
        bool self = x->obj->k == IR_NAME && IS(x->obj->kind, "self");
        POps ops = {0};
        pop_add(&ops, x->obj, self ? "this" : e(d, x->obj, A_));
        args_add(d, &ops, &x->args);
        const char *decls = order(d, &ops);
        const char *arrow = self || is_object_t(d, x->obj->ty) ? "->" : ".";
        DEx r = dx(DF(d, "%s%s%s(%s)", ops.items[0].code, arrow, name, ops_join(d, &ops, 1)), A_);
        md_vec_free(&ops);
        return in_order(d, decls, r);
    }
    case IR_STATICCALL: return call_args(d, DF(d, "%s::%s", x->cls, ident(d, x->method)), &x->args);
    case IR_SUPERCALL: return call_args(d, DF(d, "%s::%s", x->base, ident(d, x->method)), &x->args);
    case IR_BUILTIN: return builtin(d, x);
    case IR_BUILTINMETHOD: return bmethod(d, x);
    case IR_BINOP: return binop_ops(d, x->op, x->left, NULL, x->right, x->ty);
    case IR_COMPARE: {
        if (IS(x->op, "in") || IS(x->op, "not in")) {
            const IrType *rt = x->right->ty;
            bool member = rt->kind == TY_DICT || rt->kind == TY_SET;
            POps ops = {0};
            pop_add(&ops, x->left, e(d, x->left, 0));
            pop_add(&ops, x->right, e(d, x->right, member ? A_ : 0));
            const char *decls = order(d, &ops);
            const char *l = ops.items[0].code, *r = ops.items[1].code;
            md_vec_free(&ops);
            const char *s = member ? DF(d, "%s.contains(%s)", r, l) : DF(d, "mdc::contains(%s, %s)", r, l);
            bool neg = IS(x->op, "not in");
            return in_order(d, decls, dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_));
        }
        int p = PREC_CMP;
        POps ops = {0};
        pop_add(&ops, x->left, e(d, x->left, p + 1));
        pop_add(&ops, x->right, e(d, x->right, p + 1));
        const char *decls = order(d, &ops);
        DEx r = dx(DF(d, "%s %s %s", ops.items[0].code, x->op, ops.items[1].code), p);
        md_vec_free(&ops);
        return in_order(d, decls, r);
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
        const char *c = e(d, x->cond, 1), *a = value(d, x->then_x);
        return dx(DF(d, "%s ? %s : %s", c, a, value(d, x->else_x)), 0);
    }
    case IR_INDEX:
        if (IS(x->recv, "dict")) {
            const char *o = e(d, x->obj, A_);
            return dx(DF(d, "%s.at(%s)", o, e(d, x->index, 0)), A_);
        } else {
            POps ops = {0};
            pop_add(&ops, x->obj, e(d, x->obj, 0));
            pop_add(&ops, x->index, e(d, x->index, 0));
            return call_ops(d, "mdc::at", &ops);
        }
    case IR_SLICE: {
        POps ops = {0};
        pop_add(&ops, x->obj, e(d, x->obj, 0));
        pop_add(&ops, x->lo, x->lo ? e(d, x->lo, 0) : "std::nullopt");
        pop_add(&ops, x->hi, x->hi ? e(d, x->hi, 0) : "std::nullopt");
        return call_ops(d, "mdc::slice", &ops);
    }
    case IR_LISTLIT: {
        IrStrs vs = {0};
        for (size_t i = 0; i < x->elems.count; ++i) md_vec_push(&vs, value(d, x->elems.items[i]));
        DEx r = dx(DF(d, "%s{%s}", t(d, x->ty), join(d, &vs, ", ")), A_);
        md_vec_free(&vs);
        return r;
    }
    case IR_SETLIT: return dx(DF(d, "%s{%s}", t(d, x->ty), args_of(d, &x->elems)), A_);
    case IR_DICTLIT: {
        IrStrs items = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const IrNode *key = x->keys.items[i];
            const char *k = e(d, key, 0);
            /* a pair takes references: copy a key that the value's calls can change */
            if (kit_fx_clash(fx(d, key), fx(d, x->values.items[i])) && place(key)) k = DF(d, "%s(%s)", t(d, key->ty), k);
            md_vec_push(&items, DF(d, "{%s, %s}", k, value(d, x->values.items[i])));
        }
        DEx r = dx(DF(d, "%s{%s}", t(d, x->ty), join(d, &items, ", ")), A_);
        md_vec_free(&items);
        return r;
    }
    case IR_FSTRING: return fstring(d, x);
    case IR_ISNONE:
        if (x->negate) return dx(DF(d, "%s.has_value()", e(d, x->operand, A_)), A_);
        return dx(DF(d, "!%s.has_value()", e(d, x->operand, A_)), PREC_NOT);
    case IR_UNWRAP: return dx(DF(d, "(*%s)", e(d, x->operand, A_)), A_);
    case IR_UPCAST: {
        const IrType *src = x->operand->ty;
        if (is_record_t(d, src)) return dx(DF(d, "std::make_shared<%s>(%s)", t(d, src), e(d, x->operand, 0)), A_);
        return e_(d, x->operand);
    }
    case IR_LISTCOMP: {
        const char *it = ir_teq(x->iter->ty, T_STR) ? DF(d, "mdc::chars(%s)", e(d, x->iter, 0)) : e(d, x->iter, 0);
        const char *kept = "";
        if (!ir_teq(x->iter->ty, T_STR) && dangles(x->iter, false)) {
            kept = DF(d, "const auto mdc_kept = %s; ", it);
            it = "mdc_kept";
        }
        const char *cond = x->cond ? DF(d, "if (%s) ", e(d, x->cond, 0)) : "";
        return dx(DF(d, "[&] { %s out; for (%sconst auto& %s : %s) %sout.push_back(%s); return out; }()", t(d, x->ty),
                     kept, ident(d, x->var), it, cond, e(d, x->elem, 0)),
                  A_);
    }
    case IR_LAMBDA: {
        if (x->ref) return dx(ident(d, x->ref), A_);
        IrStrs ps = {0};
        for (size_t i = 0; i < x->params.count; ++i)
            md_vec_push(&ps, DF(d, "%s %s", t(d, x->params.items[i]->type), ident(d, x->params.items[i]->name)));
        const char *params = join(d, &ps, ", ");
        md_vec_free(&ps);
        const char *body = ir_teq(x->ty->elem, T_NONE) ? DF(d, "%s;", e(d, x->lbody, 0)) : DF(d, "return %s;", e(d, x->lbody, 0));
        return dx(DF(d, "[=](%s) -> %s { %s }", params, t(d, x->ty->elem), body), A_);
    }
    case IR_CALLVALUE: {
        POps ops = {0};
        pop_add(&ops, x->callee, e(d, x->callee, A_));
        args_add(d, &ops, &x->args);
        const char *decls = order(d, &ops);
        DEx r = dx(DF(d, "%s(%s)", ops.items[0].code, ops_join(d, &ops, 1)), A_);
        md_vec_free(&ops);
        return in_order(d, decls, r);
    }
    case IR_ERRORMESSAGE: return dx(DF(d, "%s.message", ident(d, x->var)), A_);
    case IR_COPYOF: return dx(DF(d, "%s(%s)", t(d, x->ty), e(d, x->operand, 0)), A_);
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

/* A constant stop so near the end of int64_t that `v += step` would overflow: such a loop runs on mdc::range. */
/* A node standing for code already written (a stored value). */
static IrNode *raw_of(Dyn *d, const IrNode *x, const char *code) {
    IrNode *n = ir_node(d->A, IR_RAW, x->line, x->ty);
    n->code = code;
    n->prec = A_;
    return n;
}

/* x, stored first by a statement when it clashes with what is evaluated after it (later), or when it acts and the
 * statement evaluates it twice. */
static IrNode *held(Dyn *d, IrNode *x, int later, bool twice) {
    int f = fx(d, x);
    if (!kit_fx_clash(f, later) && !(twice && (f & KIT_FX_ACT))) return x;
    const char *decl;
    const char *name = store(d, x, e(d, x, 0), &decl);
    DW(d, decl);
    return raw_of(d, x, name);
}

/* The target of an assignment, its object and index held as `held` says; value: what the statement evaluates after
 * them. */
static const IrNode *target_held(Dyn *d, const IrNode *tg, const IrNode *value, bool twice) {
    if (tg->k != IR_INDEX && tg->k != IR_FIELDGET) return tg;
    if (tg->k == IR_FIELDGET && tg->obj->k == IR_NAME && IS(tg->obj->kind, "self")) return tg;
    IrNode *copy = md_alloc(d->A, sizeof *copy);
    *copy = *tg;
    int vfx = fx(d, value);
    if (tg->k == IR_INDEX) {
        copy->obj = held(d, tg->obj, fx(d, tg->index) | vfx, twice);
        copy->index = held(d, tg->index, vfx, twice);
    } else {
        copy->obj = held(d, tg->obj, vfx, twice);
    }
    return copy;
}

static void stmt(Dyn *d, const IrNode *s) {
    KWriter *w = d->w;
    switch (s->k) {
    case IR_VARDECL: DW(d, DF(d, "%s %s = %s;", t(d, s->vtype), ident(d, s->name), value(d, s->value))); break;
    case IR_ASSIGN: {
        /* the target's object and index, then the value (C++ evaluates the value of `=` first) */
        const IrNode *tg = target_held(d, s->target, s->value, false);
        if (tg->k == IR_INDEX && IS(tg->recv, "dict")) {
            const char *o = e(d, tg->obj, A_), *i = e(d, tg->index, 0);
            DW(d, DF(d, "%s.set(%s, %s);", o, i, value(d, s->value)));
        } else {
            DW(d, DF(d, "%s = %s;", e(d, tg, 0), value(d, s->value)));
        }
        break;
    }
    case IR_AUGASSIGN: {
        /* Python reads the target, then evaluates the value: C++'s `a op= b` evaluates b first, so a target whose
         * value the value could change is read first. The object and index are evaluated once. */
        const IrNode *tg = target_held(d, s->target, s->value, true);
        const char *cur = e(d, tg, 0);
        bool is_str = ir_teq(tg->ty, T_STR);
        bool simple = IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*");
        bool extend = IS(s->op, "+") && tg->ty->kind == TY_LIST;
        bool dict = tg->k == IR_INDEX && IS(tg->recv, "dict");
        bool read_first = !extend && kit_fx_clash(fx(d, tg), fx(d, s->value));
        const char *lcode = NULL;
        if (read_first) {
            const char *decl;
            lcode = store(d, tg, cur, &decl);
            DW(d, decl);
        }
        if (extend) {
            DW(d, DF(d, "mdc::extend(%s, %s);", cur, e(d, s->value, 0)));
        } else if (dict) {
            const char *o = e(d, tg->obj, A_), *i = e(d, tg->index, 0);
            DW(d, DF(d, "%s.set(%s, %s);", o, i, binop_ops(d, s->op, tg, lcode, s->value, tg->ty).s));
        } else if (!read_first && ((simple && tg->ty->kind != TY_LIST && !is_str) || (IS(s->op, "+") && is_str))) {
            DW(d, DF(d, "%s %s= %s;", cur, s->op, e(d, s->value, 0)));
        } else {
            DW(d, DF(d, "%s = %s;", cur, binop_ops(d, s->op, tg, lcode, s->value, tg->ty).s));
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
        /* Python evaluates the bounds once, in order. A new value given to the variable in the body lasts until the
         * next step, which takes the range's next value: then the loop counts in a hidden variable. A step known only
         * at run time goes through mdc::range, which stops on a zero step and at the end of int64. A constant step
         * that could pass the end of int64 is guarded. */
        const char *var = ident(d, s->var);
        int64_t k = s->step_const;
        if (!s->has_step_const) {
            POps ops = {0};
            pop_add(&ops, s->start, e(d, s->start, 0));
            pop_add(&ops, s->stop, e(d, s->stop, 0));
            pop_add(&ops, s->step, s->has_step_const ? DF(d, "INT64_C(%lld)", (long long)k) : e(d, s->step, 0));
            DW(d, DF(d, "for (int64_t %s : %s) {", var, call_ops(d, "mdc::range", &ops).s));
            indented(d, &s->body);
            DW(d, "}");
            break;
        }
        bool hidden = kit_range_hidden(s);
        const char *v = hidden ? DF(d, "mdc_%s", var) : var;
        const char *stop = e(d, s->stop, 0), *more = "";
        if (kit_range_stores(s, s->stop)) {
            more = DF(d, ", %s_stop = %s", v, stop);
            stop = DF(d, "%s_stop", v);
        }
        const char *inc = k == 1    ? DF(d, "++%s", v)
                          : k == -1 ? DF(d, "--%s", v)
                          : k > 0   ? DF(d, "%s += %lld", v, (long long)k)
                                    : DF(d, "%s -= %llu", v, 0ULL - (unsigned long long)k);
        if (kit_range_wraps(s))
            inc = k > 0 ? DF(d, "%s = %s > INT64_MAX - %lld ? %s : %s + %lld", v, v, (long long)k, stop, v, (long long)k)
                        : DF(d, "%s = %s < INT64_MIN + %llu ? %s : %s - %llu", v, v, 0ULL - (unsigned long long)k, stop,
                             v, 0ULL - (unsigned long long)k);
        DW(d, DF(d, "for (int64_t %s = %s%s; %s %s %s; %s) {", v, e(d, s->start, 0), more, v, k > 0 ? "<" : ">", stop, inc));
        if (hidden) DW(d, DF(d, "    int64_t %s = %s;", var, v));
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_FOREACH: {
        const char *it = e(d, s->iter, A_), *kept = "";
        if (!IS(s->kind, "str") && !IS(s->kind, "items") && dangles(s->iter, !IS(s->kind, "list"))) {
            kept = DF(d, "const auto mdc_kept = %s; ", it);
            it = "mdc_kept";
        }
        const char *src = IS(s->kind, "list") ? it
                          : IS(s->kind, "str") ? DF(d, "mdc::chars(%s)", e(d, s->iter, 0))
                          : IS(s->kind, "keys") ? DF(d, "%s.keys()", it)
                          : IS(s->kind, "values") ? DF(d, "%s.values()", it) : DF(d, "%s.items()", it);
        const char *target;
        if (IS(s->kind, "items")) {
            IrStrs vs = {0};
            for (size_t i = 0; i < s->vars.count; ++i) md_vec_push(&vs, ident(d, s->vars.items[i]));
            target = DF(d, "[%s]", join(d, &vs, ", "));
            md_vec_free(&vs);
        } else {
            target = ident(d, s->vars.items[0]);
        }
        DW(d, DF(d, "for (%sconst auto& %s : %s) {", kept, target, src));
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_BREAK: DW(d, "break;"); break;
    case IR_CONTINUE: DW(d, "continue;"); break;
    case IR_RETURN: DW(d, s->value ? DF(d, "return %s;", value(d, s->value)) : "return;"); break;
    case IR_ASSERT: {
        const char *msg = s->msg ? DF(d, "\"assertion failed: \" + %s", e(d, s->msg, 0)) : "\"assertion failed\"";
        DW(d, DF(d, "if (!(%s)) mdc::panic(%s);", e(d, s->cond, 0), msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "throw mdc::Error{%s};", e(d, s->msg, 0))); break;
    case IR_TRY:
        DW(d, "try {");
        indented(d, &s->body);
        DW(d, DF(d, "} catch (const mdc::Error& %s) {", s->var && *s->var ? ident(d, s->var) : "mdc_error"));
        indented(d, &s->handler);
        DW(d, "}");
        break;
    case IR_MATCH: {
        if (kit_match_breaks(s)) {         /* `break` must leave the loop, not a switch */
            IrList lowered = {0};
            kit_lower_match(d->A, s, &lowered);
            block(d, &lowered);
            md_vec_free(&lowered);
            break;
        }
        DW(d, DF(d, "switch (%s) {", e(d, s->subject, 0)));
        for (size_t i = 0; i < s->cases.count; ++i) {
            const IrList *body = s->cases.items[i].body;
            bool seen = false;
            for (size_t j = 0; j < i && !seen; ++j) seen = s->cases.items[j].body == body;
            if (seen) continue;
            for (size_t j = 0; j < s->cases.count; ++j) {
                if (s->cases.items[j].body != body) continue;
                const char *n = s->cases.items[j].name;
                DW(d, n ? DF(d, "case %s::%s:", s->enum_, n) : "default:");
            }
            DW(d, "{");
            kw_in(w);
            block(d, body);
            const IrNode *last = body->count ? body->items[body->count - 1] : NULL;
            if (!(last && (last->k == IR_RETURN || last->k == IR_RAISE))) DW(d, "break;");
            kw_out(w);
            DW(d, "}");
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

static void ctor_order(Dyn *d, const char *cname_, IrFields *out) {
    IrFields fs = {0};
    ir_all_fields(d->m, cname_, &fs);
    for (size_t i = 0; i < fs.count; ++i)
        if (!fs.items[i]->default_) md_vec_push(out, fs.items[i]);
    for (size_t i = 0; i < fs.count; ++i)
        if (fs.items[i]->default_) md_vec_push(out, fs.items[i]);
    md_vec_free(&fs);
}

/* The class or one of its base classes defines __str__ (an inherited one must not be hidden). */
static bool has_str(Dyn *d, const IrClass *c) {
    IrClass *owner = NULL;
    return ir_find_method(d->m, c->name, "__str__", &owner, NULL) && !ir_is_interface(owner);
}

static const char *field_default(Dyn *d, const IrField *f) {
    const IrNode *x = f->default_;
    if ((x->k == IR_LISTLIT || x->k == IR_SETLIT) && !x->elems.count) return "{}";
    if (x->k == IR_DICTLIT && !x->keys.count) return "{}";
    CppLang *L = d->lang;
    L->outside = true;
    const char *s = e(d, x, 0);
    L->outside = false;
    return s;
}

static const char *method_sig(Dyn *d, const IrClass *c, const IrFunc *f, bool decl) {
    const char *name = method_name(d, c, f->name);
    IrStrs ps = {0};
    bool cmp = IS(f->name, "__eq__") || IS(f->name, "__lt__") || IS(f->name, "__le__") || IS(f->name, "__gt__") ||
               IS(f->name, "__ge__");
    for (size_t i = 0; i < f->params.count; ++i) {
        const IrParam *p = f->params.items[i];
        if (cmp && ir_is_record(c)) md_vec_push(&ps, DF(d, "const %s& %s", t(d, p->type), ident(d, p->name)));
        else md_vec_push(&ps, DF(d, "%s %s", param_t(d, p, false), ident(d, p->name)));
    }
    const char *params = join(d, &ps, ", ");
    md_vec_free(&ps);
    const char *ret = IS(f->name, "__str__") ? "std::string" : t(d, f->ret);
    const char *konst = f->mutates_self || f->static_ ? "" : " const";
    if (!decl) {
        const char *head = DF(d, "%s%s", template_of(d, &c->tparams), template_of(d, &f->tparams));
        return DF(d, "%s%s %s::%s(%s)%s", head, ret, cname(d, c), name, params, konst);
    }
    const char *tp = template_of(d, &f->tparams);
    if (f->static_) return DF(d, "%sstatic %s %s(%s)", tp, ret, name, params);
    bool parents = c->base || c->interfaces.count;
    const char *virt = (ir_is_record(c) && !c->interfaces.count) || f->tparams.count ? "" : (!f->overrides ? "virtual " : "");
    const char *over = f->overrides || (IS(name, "mdc_str") && parents) ? " override" : "";
    if (IS(name, "mdc_str") && !parents) virt = ir_is_record(c) ? "" : "virtual ";
    return DF(d, "%s%s%s %s(%s)%s%s%s", tp, virt, ret, name, params, konst, over, f->abstract ? " = 0" : "");
}

static void class_decl(Dyn *d, const IrClass *c) {
    KWriter *w = d->w;
    IrStrs bases = {0};
    if (c->base) md_vec_push(&bases, unshared(d, c->base));
    IrStrs inherited = {0};
    if (c->base) {
        ir_ancestors(d->m, c->base->name, &inherited);
        md_vec_push(&inherited, c->base->name);
    }
    for (size_t i = 0; i < c->interfaces.count; ++i) {
        const IrType *iface = c->interfaces.items[i];
        bool seen = false;
        for (size_t j = 0; j < inherited.count && !seen; ++j) seen = IS(inherited.items[j], iface->name);
        if (!seen) md_vec_push(&bases, unshared(d, iface));
    }
    md_vec_free(&inherited);
    const char *ext = "";
    if (bases.count) {
        IrStrs pub = {0};
        for (size_t i = 0; i < bases.count; ++i) md_vec_push(&pub, DF(d, "public %s", bases.items[i]));
        ext = DF(d, " : %s", join(d, &pub, ", "));
        md_vec_free(&pub);
    }
    md_vec_free(&bases);
    bool record = ir_is_record(c);
    DW(d, DF(d, "%s%s %s%s {", template_of(d, &c->tparams), record ? "struct" : "class", c->name, ext));
    DW(d, "public:");
    kw_in(w);
    bool root = !c->base && !record;
    if (ir_is_interface(c)) {
        DW(d, DF(d, "virtual ~%s() = default;", c->name));
        DW(d, "virtual std::string mdc_str() const = 0;");
    }
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "%s %s;", t(d, c->fields.items[i]->type), ident(d, c->fields.items[i]->name)));
    if (!ir_is_interface(c)) {
        IrFields order = {0};
        ctor_order(d, c->name, &order);
        IrStrs params = {0};
        for (size_t i = 0; i < order.count; ++i) {
            const IrField *f = order.items[i];
            const char *dflt = f->default_ ? DF(d, " = %s", field_default(d, f)) : "";
            md_vec_push(&params, DF(d, "%s %s%s", t(d, f->type), ident(d, f->name), dflt));
        }
        DW(d, DF(d, "%s%s(%s);", params.count == 1 ? "explicit " : "", c->name, join(d, &params, ", ")));
        md_vec_free(&params);
        md_vec_free(&order);
        if (root) DW(d, DF(d, "virtual ~%s() = default;", c->name));
    }
    md_map_each(&c->methods, me) DW(d, DF(d, "%s;", method_sig(d, c, me->value, true)));
    if (!ir_is_interface(c) && !has_str(d, c)) {
        bool parents = c->base || c->interfaces.count;
        const char *virt = record && !c->interfaces.count ? "" : "virtual ";
        DW(d, DF(d, "%sstd::string mdc_str() const%s;", parents ? "" : virt, parents ? " override" : ""));
    }
    if (record && !md_map_has(&c->methods, "__eq__")) DW(d, DF(d, "bool operator==(const %s&) const = default;", c->name));
    kw_out(w);
    DW(d, "};");
    kw_empty(w);
}

static void class_defs(Dyn *d, const IrClass *c) {
    KWriter *w = d->w;
    if (ir_is_interface(c)) return;
    /* constructor */
    IrFields order = {0};
    ctor_order(d, c->name, &order);
    IrStrs ps = {0}, inits = {0};
    for (size_t i = 0; i < order.count; ++i)
        md_vec_push(&ps, DF(d, "%s %s", t(d, order.items[i]->type), ident(d, order.items[i]->name)));
    md_vec_free(&order);
    if (c->base) {
        IrFields bf = {0};
        ctor_order(d, c->base->name, &bf);
        IrStrs names = {0};
        for (size_t i = 0; i < bf.count; ++i) md_vec_push(&names, ident(d, bf.items[i]->name));
        md_vec_push(&inits, DF(d, "%s(%s)", unshared(d, c->base), join(d, &names, ", ")));
        md_vec_free(&names);
        md_vec_free(&bf);
    }
    for (size_t i = 0; i < c->fields.count; ++i) {
        const IrField *f = c->fields.items[i];
        const char *n = ident(d, f->name);
        bool move = ir_teq(f->type, T_STR) || ir_is_collection(f->type) || f->type->kind == TY_VAR;
        md_vec_push(&inits, DF(d, "%s(%s)", n, move ? DF(d, "std::move(%s)", n) : n));
    }
    DW(d, DF(d, "%s%s::%s(%s)%s {", template_of(d, &c->tparams), cname(d, c), c->name, join(d, &ps, ", "),
             inits.count ? DF(d, " : %s", join(d, &inits, ", ")) : ""));
    md_vec_free(&ps);
    md_vec_free(&inits);
    kw_in(w);
    KitRules rs = {0};
    kit_rule_checks(d->A, c, &rs);
    for (size_t i = 0; i < rs.count; ++i) {
        const IrField *f = rs.items[i].field;
        const char *k = rs.items[i].kind;
        const char *v = DF(d, "this->%s", ident(d, f->name));
        const char *cond;
        if (IS(k, "required")) {
            cond = DF(d, "%s.empty()", v);
        } else if (IS(k, "lo")) {
            cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", kit_bound(d->A, f, f->lo));
        } else if (IS(k, "hi")) {
            cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", kit_bound(d->A, f, f->hi));
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&parts, DF(d, "%s != %s", v, cstr(d, f->one_of.items[j])));
            cond = join(d, &parts, " && ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if (%s) throw mdc::Error{%s};", cond, cstr(d, rs.items[i].message)));
    }
    md_vec_free(&rs);
    if (c->post_init) block(d, &c->post_init->body);
    kw_out(w);
    DW(d, "}");
    kw_empty(w);
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (f->abstract) continue;
        DW(d, DF(d, "%s {", method_sig(d, c, f, false)));
        indented(d, &f->body);
        DW(d, "}");
        kw_empty(w);
    }
    if (!has_str(d, c)) {
        IrFields fields = {0};
        ir_all_fields(d->m, c->name, &fields);
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&parts, DF(d, "\"%s=\" + mdc::repr(this->%s)", fields.items[i]->name, ident(d, fields.items[i]->name)));
        DW(d, DF(d, "%sstd::string %s::mdc_str() const {", template_of(d, &c->tparams), cname(d, c)));
        if (fields.count) DW(d, DF(d, "    return std::string(\"%s(\") + %s + \")\";", c->name, join(d, &parts, " + \", \" + ")));
        else DW(d, DF(d, "    return \"%s()\";", c->name));
        DW(d, "}");
        kw_empty(w);
        md_vec_free(&parts);
        md_vec_free(&fields);
    }
}

static const char *sig(Dyn *d, const IrFunc *f) {
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i) {
        const IrParam *p = f->params.items[i];
        md_vec_push(&ps, DF(d, "%s %s", param_t(d, p, md_map_has(&f->reassigned, p->name)), ident(d, p->name)));
    }
    const char *s = DF(d, "%s %s(%s)", t(d, f->ret), ident(d, f->name), join(d, &ps, ", "));
    md_vec_free(&ps);
    return s;
}

static bool ext_in(const char *path, const char *const *exts) {
    const char *dot = strrchr(path, '.');
    return in_list(exts, dot ? dot + 1 : path);
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i)
        if (ext_in(dests->items[i], HEADERS)) md_vec_push(out, md_format(A, "#include \"%s\"", dests->items[i]));
}

static const KitPack PACK = {"cpp", false, glue};

static const char *module(Dyn *d) {
    const IrModule *m = d->m;
    KWriter *w = d->w;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "// Numerical profile: %s", m->fast ? "fast" : "exact"));
    DW(d, DF(d, "// Build: c++ -std=c++20 %s -ffp-contract=off %s.cpp -o %s", m->fast ? "-O3" : "-O1", m->name, m->name));
    DW(d, "#include \"mdc.hpp\"");
    kw_empty(w);
    md_map_each(&m->enums, ee) {
        const IrEnum *en = ee->value;
        IrStrs members = {0};
        for (size_t i = 0; i < en->members.count; ++i)
            md_vec_push(&members, DF(d, "%s = %lld", en->members.items[i].name, (long long)en->members.items[i].value));
        DW(d, DF(d, "enum class %s { %s };", en->name, join(d, &members, ", ")));
        md_vec_free(&members);
        kw_empty(w);
        DW(d, DF(d, "inline std::string mdc_name(%s v) {", en->name));
        kw_in(w);
        DW(d, "switch (v) {");
        for (size_t i = 0; i < en->members.count; ++i)
            DW(d, DF(d, "    case %s::%s: return \"%s\";", en->name, en->members.items[i].name, en->members.items[i].name));
        DW(d, "}");
        DW(d, "return \"?\";");
        kw_out(w);
        DW(d, "}");
        DW(d, DF(d, "inline std::string mdc_str(%s v) {", en->name));
        kw_in(w);
        DW(d, "switch (v) {");
        for (size_t i = 0; i < en->members.count; ++i)
            DW(d, DF(d, "    case %s::%s: return \"%s.%s\";", en->name, en->members.items[i].name, en->name,
                     en->members.items[i].name));
        DW(d, "}");
        DW(d, "return \"?\";");
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
    }
    IrClassVec classes = {0};
    ir_class_order(m, &classes);
    for (size_t i = 0; i < classes.count; ++i) {
        const IrClass *c = classes.items[i];
        DW(d, DF(d, "%s%s %s;", template_of(d, &c->tparams), ir_is_record(c) ? "struct" : "class", c->name));
    }
    if (classes.count) kw_empty(w);
    CppLang *L = d->lang;
    L->outside = true;
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        DW(d, DF(d, "const %s %s = %s;", t(d, k->type), ident(d, k->name), e(d, k->value, 0)));
    }
    L->outside = false;
    if (m->consts.live) kw_empty(w);
    for (size_t i = 0; i < classes.count; ++i) class_decl(d, classes.items[i]);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        DW(d, DF(d, "%s%s;", template_of(d, &f->tparams), sig(d, f)));
    }
    if (m->funcs.live) kw_empty(w);
    for (size_t i = 0; i < classes.count; ++i) class_defs(d, classes.items[i]);
    md_vec_free(&classes);
    IrStrs top = {0}, native = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "//", NULL, false, &top, &native);
    for (size_t i = 0; i < native.count; ++i) DW(d, native.items[i]);
    md_vec_free(&top);
    md_vec_free(&native);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (f->native) continue;
        DW(d, DF(d, "%s%s {", template_of(d, &f->tparams), sig(d, f)));
        if (f->kernel) {
            const char *x = ident(d, f->params.items[0]->name);
            DW(d, DF(d, "    if (%s >= %s && %s <= %s) return std::%s(%s);", x, f->kernel->lower,
                     x, f->kernel->upper, f->kernel->name, x));
        }
        indented(d, &f->body);
        DW(d, "}");
        kw_empty(w);
    }
    if (m->has_main) {
        bool args = ir_uses_builtin(m, "arguments");
        DW(d, args ? "int main(int argc, char** argv) {" : "int main() {");
        kw_in(w);
        if (args) DW(d, "mdc::set_args(argc, argv);");
        DW(d, "try {");
        indented(d, &m->main);
        DW(d, "} catch (const mdc::Error& e) {");
        DW(d, "    std::cout.flush();");
        DW(d, "    std::cerr << \"error: \" << e.message << \"\\n\";");
        DW(d, "    return 1;");
        DW(d, "}");
        DW(d, "return 0;");
        kw_out(w);
        DW(d, "}");
    }
    return kw_text(w);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, DF(d, "%s.cpp", d->m->name), module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.hpp");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    d->lang = md_alloc(A, sizeof(CppLang));
    d->indent_unit = "    ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *native_sig_text(Dyn *d, const IrFunc *f) { return sig(d, f); }

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, native_sig_text); }

static const char *const COMPILERS[] = {"c++", "clang++", "g++", NULL};

static char *available(const MdHost *host) {
    char *cxx = bk_find_tool(host, COMPILERS, NULL);
    if (!cxx) return bk_strdup("no cpp toolchain on PATH");
    free(cxx);
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    bk_cmd_reset();
#if defined(_WIN32)
    const char *exe = bk_keepf("%s.exe", project);
#else
    const char *exe = bk_keep(project);
#endif
    char *cxx = bk_find_tool(host, COMPILERS, NULL);
    const char *tool = bk_keep(cxx ? cxx : "c++");
    free(cxx);
    const char *const *argv =
        bk_argv(tool, "-std=c++20", host->fast ? "-O3" : "-O1", "-w", "-ffp-contract=off", bk_keepf("%s.cpp", project), NULL);
    argv = bk_parallel_flags(host, argv);
    argv = bk_argv_concat(argv, extra);
    argv = bk_argv_concat(argv, bk_argv("-o", exe, NULL));
    return (MdRunCommands){NULL, argv, bk_argv(bk_keepf("%s/%s", out_dir, exe), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {"c++", "cxx", NULL};
static const char *const COMPILED_WITH[] = {".cpp", ".cc", ".cxx", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "cpp", "C++", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives,fast,parallel_sum", "//", TAGS,
        RESERVED_ENTRY, NULL, COMPILED_WITH, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
