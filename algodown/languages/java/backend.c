/* Algodown core -> Java 17+: `Main.java` plus the runtime `Mdc.java`, built with javac (no Maven or Gradle). A port of
 * the reference compiler's languages/java/backend.py.
 *
 * Classes become static nested classes of `Main` (abstract classes and interfaces map one to one), records become
 * Java records (with validation in the compact constructor), enums Java enums, generics Java generics.
 * `int`/`float`/`bool` are primitives except inside generics and optionals (boxed, `null` for None). `toString()`
 * carries Algodown's printing format; `MdcError` is an unchecked exception. Linked .java files compile with the
 * folder. */
#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const MATH_FUNCS[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                         "sinh", "cosh", "tanh", "atan2", NULL};
static const char *const NAMES[][2] = {
    {"__add__", "opAdd"}, {"__sub__", "opSub"}, {"__mul__", "opMul"}, {"__truediv__", "opDiv"}, {"__lt__", "opLt"},
    {"__le__", "opLe"}, {"__gt__", "opGt"}, {"__ge__", "opGe"}, {"__eq__", "mdcEq"}, {"__str__", "toString"}};
static const char *const KEYWORDS[] = {
    "_", "abstract", "assert", "boolean", "break", "byte", "case", "catch", "char", "class", "const", "continue",
    "default", "do", "double", "else", "enum", "extends", "final", "finally", "float", "for", "goto", "if",
    "implements", "import", "instanceof", "int", "interface", "long", "native", "new", "package", "private",
    "protected", "public", "return", "short", "static", "strictfp", "super", "switch", "synchronized", "this",
    "throw", "throws", "transient", "try", "void", "volatile", "while", "var", "record", "yield", "true", "false", "null",
    NULL};
/* Methods that every class inherits: a function, method or field with one of these names gets a trailing underscore. */
static const char *const OBJECT_METHODS[] = {"clone", "equals", "finalize", "getClass", "hashCode", "notify", "notifyAll",
                                             "toString", "wait", NULL};
static const char *const TYPES[] = {"Mdc", "Math", "String", "List", "Map", "Set", "Long", "Double", "Boolean", NULL};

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

typedef struct {
    const IrClass *in_compact;   /* the record whose compact constructor is being written */
    int unused_depth;            /* nested comprehensions over `_` */
    int comp_depth;              /* nested comprehensions written as loops */
    MdMap changing;              /* variables that aren't "effectively final" somewhere (a set) */
} Jv;

#define JV(d) ((Jv *)(d)->lang)

static const char *ident(Dyn *d, const char *n) {
    bool taken = in_list(KEYWORDS, n) || in_list(OBJECT_METHODS, n) || dyn_hides_type(d, n, TYPES);
    return taken ? DF(d, "%s_", n) : n;
}

/* The method of an operator or of `str()` has its own name: `__str__` is the inherited `toString`. */
static const char *method_name(Dyn *d, const char *name) {
    const char *n = mapped(name);
    return n == name ? ident(d, name) : n;
}

static const char *jstr(Dyn *d, const char *s) { return dyn_json_str(d->A, s); }

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }


/* ------------------------------------------------------------------------------------------------ types */

static const char *t(Dyn *d, const IrType *ty, bool boxed) {
    if (ir_teq(ty, T_INT)) return boxed ? "Long" : "long";
    if (ir_teq(ty, T_FLOAT)) return boxed ? "Double" : "double";
    if (ir_teq(ty, T_BOOL)) return boxed ? "Boolean" : "boolean";
    if (ir_teq(ty, T_STR)) return "String";
    if (ir_teq(ty, T_NONE)) return boxed ? "Void" : "void";
    switch (ty->kind) {
    case TY_LIST: return DF(d, "ArrayList<%s>", t(d, ty->elem, true));
    case TY_DICT: return DF(d, "LinkedHashMap<%s, %s>", t(d, ty->elem, true), t(d, ty->value, true));
    case TY_SET: return DF(d, "HashSet<%s>", t(d, ty->elem, true));
    case TY_OPT: return t(d, ty->elem, true);
    case TY_VAR: return ty->name;
    case TY_NAMED: {
        if (!ty->nargs) return ty->name;
        IrStrs args = {0};
        for (size_t i = 0; i < ty->nargs; ++i) md_vec_push(&args, t(d, ty->args[i], true));
        const char *s = DF(d, "%s<%s>", ty->name, join(d, &args, ", "));
        md_vec_free(&args);
        return s;
    }
    case TY_FUNC: {     /* Mdc.F0 ... Mdc.F6: one `call` method, boxed types */
        IrStrs args = {0};
        for (size_t i = 0; i < ty->nargs; ++i) md_vec_push(&args, t(d, ty->args[i], true));
        md_vec_push(&args, t(d, ty->elem, true));
        const char *s = DF(d, "Mdc.F%zu<%s>", ty->nargs, join(d, &args, ", "));
        md_vec_free(&args);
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

static bool is_object(Dyn *d, const IrType *ty) {
    if (ty->kind != TY_NAMED) return false;
    const IrClass *c = md_map_get(&d->m->classes, ty->name);
    return c && !ir_is_record(c);
}

static bool is_scalar(const IrType *ty) { return ir_teq(ty, T_INT) || ir_teq(ty, T_FLOAT) || ir_teq(ty, T_BOOL); }

static bool is_prim(Dyn *d, const IrType *ty) {
    return is_scalar(ty) || (ty->kind == TY_NAMED && md_map_has(&d->m->enums, ty->name));
}

/* Might this int/float/bool expression be a boxed Long/Double/Boolean in Java? */
static bool maybe_boxed(const IrNode *x) {
    switch (x->k) {
    case IR_CONST: case IR_NAME: case IR_BINOP: case IR_NEG: case IR_NOT: case IR_COMPARE: case IR_BOOLOP:
    case IR_CALLVALUE: return false;
    case IR_BUILTIN:
        return !(IS(x->name, "len") || IS(x->name, "int") || IS(x->name, "float") || IS(x->name, "abs") ||
                 IS(x->name, "round"));
    default: return true;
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
        return DF(d, "Mdc.%s(%s, %s)", fn, l, e(d, right, 0));
    }
    if (IS(op, "/")) return DF(d, "Mdc.div(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "//")) return DF(d, "Mdc.floordiv%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "%")) return DF(d, "Mdc.mod%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "**")) return DF(d, is_int ? "Mdc.ipow(%s, %s)" : "Math.pow(%s, %s)", e(d, left, 0), e(d, right, 0));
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
        return dx(DF(d, "(long) %s.size()", e(d, a0, A_)), PREC_NEG);
    }
    if (IS(n, "repr")) return dx(DF(d, "Mdc.repr(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set")) return dx(DF(d, "new HashSet<>(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set_items")) return dx(DF(d, "new ArrayList<>(%s)", e(d, a0, 0)), A_);
    if (IS(n, "str")) return dx(DF(d, "Mdc.str(%s)", e(d, a0, 0)), A_);
    if (IS(n, "int")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.parseInt(%s)", e(d, a0, 0)), A_);
        if (ir_teq(a0->ty, T_BOOL)) return dx(DF(d, "(%s ? 1L : 0L)", e(d, a0, A_)), A_);
        return dx(DF(d, "(long) %s", e(d, a0, A_)), PREC_NEG);
    }
    if (IS(n, "float")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.parseFloat(%s)", e(d, a0, 0)), A_);
        if (a0->k == IR_CONST && (a0->cv == CV_INT || a0->cv == CV_BOOL))     /* bool is an int in Python */
            return dx(kit_repr_float(d->A, a0->cv == CV_BOOL ? (a0->b ? 1.0 : 0.0) : (double)a0->i), A_);
        return dx(DF(d, "(double) %s", e(d, a0, A_)), PREC_NEG);
    }
    if (IS(n, "abs")) return dx(DF(d, ir_teq(a0->ty, T_INT) ? "Mdc.iabs(%s)" : "Math.abs(%s)", e(d, a0, 0)), A_);
    if (IS(n, "enum_name")) return dx(DF(d, "%s.name()", e(d, a0, 0)), A_);
    if (IS(n, "enum_value")) return dx(DF(d, "%s.mdcValue", e(d, a0, 0)), A_);
    if (IS(n, "floor") || IS(n, "ceil")) return dx(DF(d, "((long) StrictMath.%s(%s))", n, e(d, a0, 0)), A_);
    if (in_list(MATH_FUNCS, n)) return dx(DF(d, "Mdc.math(StrictMath.%s(%s))", n, args_of(d, a)), A_);
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return dx(DF(d, "Mdc.%sOf(%s)", n, e(d, a0, 0)), A_);
        return dx(DF(d, "Mdc.%s(%s)", n, args_of(d, a)), A_);
    }
    if (IS(n, "sum")) return dx(DF(d, "Mdc.sum%s(%s)", ir_teq(x->ty, T_INT) ? "Int" : "Float", e(d, a0, 0)), A_);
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
        static const char *const simple[][2] = {
            {"upper", "toUpperCase(java.util.Locale.ROOT)"}, {"lower", "toLowerCase(java.util.Locale.ROOT)"},
            {"strip", "strip()"}, {"lstrip", "stripLeading()"}, {"rstrip", "stripTrailing()"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) return dx(DF(d, "%s.%s", O, simple[i][1]), A_);
        if (IS(n, "startswith")) return dx(DF(d, "%s.startsWith(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "endswith")) return dx(DF(d, "%s.endsWith(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "find") || IS(n, "count")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "Mdc.%s(%s, %s)", n, so, e(d, a0, 0)), A_);
        }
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
            const char *so = e(d, o, 0);
            return dx(DF(d, "String.join(%s, %s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "isdigit")) return dx(DF(d, "%s.matches(\"\\\\d+\")", O), A_);
        if (IS(n, "isalpha")) return dx(DF(d, "%s.matches(\"\\\\p{L}+\")", O), A_);
        if (IS(n, "isspace")) return dx(DF(d, "%s.matches(\"\\\\s+\")", O), A_);
        dyn_unimplemented(d, DF(d, "str.%s", n));
    }
    if (IS(x->recv, "list")) {
        if (IS(n, "append")) return dx(DF(d, "%s.add(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "extend")) return dx(DF(d, "%s.addAll(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "clear")) return dx(DF(d, "%s.clear()", O), A_);
        if (IS(n, "reverse")) return dx(DF(d, "java.util.Collections.reverse(%s)", e(d, o, 0)), A_);
        if (IS(n, "insert") || IS(n, "pop") || IS(n, "sort") || IS(n, "remove") || IS(n, "index") || IS(n, "count")) {
            IrStrs parts = {0};
            md_vec_push(&parts, e(d, o, 0));
            for (size_t i = 0; i < a->count; ++i) md_vec_push(&parts, e(d, a->items[i], 0));
            DEx r = dx(DF(d, "Mdc.%s(%s)", n, join(d, &parts, ", ")), A_);
            md_vec_free(&parts);
            return r;
        }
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
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "%s.getOrDefault(%s, %s)", O, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "keys") || IS(n, "values")) return dx(DF(d, "new ArrayList<>(%s.%s())", O, IS(n, "keys") ? "keySet" : "values"), A_);
    if (IS(n, "pop")) {
        const char *so = e(d, o, 0);
        return dx(DF(d, "Mdc.popKey(%s, %s)", so, e(d, a0, 0)), A_);
    }
    if (IS(n, "clear")) return dx(DF(d, "%s.clear()", O), A_);
    dyn_unimplemented(d, DF(d, "dict.%s", n));
}

static const char *listcomp(Dyn *d, const IrNode *x) {
    Jv *jv = JV(d);
    const char *src;
    bool over_range = x->iter->k == IR_BUILTIN && IS(x->iter->name, "range");
    if (over_range) src = e(d, x->iter, 0);
    else if (ir_teq(x->iter->ty, T_STR)) src = DF(d, "Mdc.chars(%s)", e(d, x->iter, 0));
    else src = e(d, x->iter, A_);
    /* `_` (never read) becomes `__`, `___`, ... by nesting depth: a lambda can't reuse an enclosing name */
    bool unused = IS(x->var, "_");
    jv->unused_depth += unused;
    const char *var;
    if (unused) {
        char *u = md_alloc(d->A, (size_t)jv->unused_depth + 2);
        memset(u, '_', (size_t)jv->unused_depth + 1);
        u[jv->unused_depth + 1] = 0;
        var = u;
    } else {
        var = ident(d, x->var);
    }
    IrNode *roots[] = {x->elem, x->cond, x->iter};
    IrList nodes = {0};
    ir_walk(roots, 3, &nodes);
    bool changes = false;
    for (size_t i = 0; i < nodes.count && !changes; ++i) {
        const IrNode *n = nodes.items[i];
        if (n->k == IR_NAME && (IS(n->kind, "local") || IS(n->kind, "param")) && !IS(n->id, x->var))
            changes = md_map_has(&jv->changing, n->id);
    }
    md_vec_free(&nodes);
    const char *out;
    if (changes) {
        /* a stream's lambdas can only read variables that never change: a loop in a switch block can */
        jv->comp_depth += 1;
        const char *out_name = jv->comp_depth > 1 ? DF(d, "mdcOut%d", jv->comp_depth) : "mdcOut";
        /* unboxed, as everywhere else: `==` on two Longs would compare references */
        const char *elem_t = ir_teq(x->iter->ty, T_STR) ? "String"
                             : x->iter->ty->kind == TY_LIST ? t(d, x->iter->ty->elem, false)
                             : over_range ? "long" : "var";
        const char *add = DF(d, "%s.add(%s);", out_name, e(d, x->elem, 0));
        if (x->cond) add = DF(d, "if (%s) %s", e(d, x->cond, 0), add);
        out = DF(d, "(switch (0) { default -> { var %s = new %s(); for (%s %s : %s) { %s } yield %s; } })", out_name,
                 t(d, x->ty, false), elem_t, var, src, add, out_name);
        jv->comp_depth -= 1;
        jv->unused_depth -= unused;
        return out;
    }
    out = DF(d, "%s.stream()", src);
    if (x->cond) out = DF(d, "%s.filter(%s -> %s)", out, var, e(d, x->cond, 0));
    out = DF(d, "%s.map(%s -> %s)", out, var, e(d, x->elem, 0));
    jv->unused_depth -= unused;
    return DF(d, "%s.collect(Collectors.toCollection(ArrayList::new))", out);
}

static const char *fstring(Dyn *d, const IrNode *x) {
    IrStrs parts = {0};
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            if (*part->text) md_vec_push(&parts, jstr(d, part->text));
        } else if (part->spec && *part->spec) {
            size_t len = strlen(part->spec);
            const char *digits = len >= 2 ? md_format(d->A, "%.*s", (int)(len - 2), part->spec + 1) : "";
            md_vec_push(&parts, DF(d, "Mdc.fixed(%s, %s)", e(d, part->expr, 0), digits));
        } else if (ir_teq(part->expr->ty, T_STR)) {
            md_vec_push(&parts, e(d, part->expr, PREC_ADD + 1));
        } else {
            md_vec_push(&parts, DF(d, "Mdc.str(%s)", e(d, part->expr, 0)));
        }
    }
    if (!parts.count || parts.items[0][0] != '"') {
        md_vec_push(&parts, NULL);
        memmove(parts.items + 1, parts.items, (parts.count - 1) * sizeof *parts.items);
        parts.items[0] = "\"\"";
    }
    const char *s = join(d, &parts, " + ");
    md_vec_free(&parts);
    return s;
}

static DEx e_(Dyn *d, const IrNode *x) {
    Jv *jv = JV(d);
    switch (x->k) {
    case IR_RAW: return dx(x->code, A_);
    case IR_CONST:
        switch (x->cv) {
        case CV_NONE: return dx("null", A_);
        case CV_BOOL: return dx(x->b ? "true" : "false", A_);
        case CV_INT: return dx(DF(d, "%lldL", (long long)x->i), x->i >= 0 ? A_ : PREC_NEG);
        case CV_FLOAT:
            if (isnan(x->f)) return dx("Double.NaN", A_);
            if (isinf(x->f)) return dx(x->f > 0 ? "Double.POSITIVE_INFINITY" : "Double.NEGATIVE_INFINITY", A_);
            return dx(kit_repr_float(d->A, x->f), x->f >= 0 ? A_ : PREC_NEG);
        case CV_STR: return dx(jstr(d, x->s), A_);
        }
        break;
    case IR_NAME: return dx(IS(x->kind, "self") ? "this" : ident(d, x->id), A_);
    case IR_FIELDGET: {
        bool self_ = x->obj->k == IR_NAME && IS(x->obj->kind, "self");
        if (jv->in_compact && self_) return dx(ident(d, x->name), A_);
        if (is_record_t(d, x->obj->ty) && !self_) return dx(DF(d, "%s.%s()", e(d, x->obj, A_), ident(d, x->name)), A_);
        return dx(DF(d, "%s.%s", e(d, x->obj, A_), ident(d, x->name)), A_);
    }
    case IR_ENUMMEMBER: return dx(DF(d, "%s.%s", x->enum_, x->member), A_);
    case IR_NEW: {
        IrFields order = {0};
        ctor_order(d, x->cls, &order);
        IrStrs args = {0};
        for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&args, e(d, x->args.items[i], 0));
        for (size_t i = x->args.count; i < order.count; ++i) md_vec_push(&args, e(d, order.items[i]->default_, 0));
        const char *targs = "";
        if (x->targs.count) {
            IrStrs ts = {0};
            for (size_t i = 0; i < x->targs.count; ++i) md_vec_push(&ts, t(d, x->targs.items[i], true));
            targs = DF(d, "<%s>", join(d, &ts, ", "));
            md_vec_free(&ts);
        }
        DEx r = dx(DF(d, "new %s%s(%s)", x->cls, targs, join(d, &args, ", ")), A_);
        md_vec_free(&args);
        md_vec_free(&order);
        return r;
    }
    case IR_CALL: return dx(DF(d, "%s(%s)", ident(d, x->func), args_of(d, &x->args)), A_);
    case IR_METHODCALL: {
        const char *o = e(d, x->obj, A_);
        return dx(DF(d, "%s.%s(%s)", o, method_name(d, x->method), args_of(d, &x->args)), A_);
    }
    case IR_STATICCALL: return dx(DF(d, "%s.%s(%s)", x->cls, method_name(d, x->method), args_of(d, &x->args)), A_);
    case IR_SUPERCALL: return dx(DF(d, "super.%s(%s)", method_name(d, x->method), args_of(d, &x->args)), A_);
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
            const char *r = e(d, x->right, A_);
            const char *s = DF(d, "%s.%s(%s)", r, rt->kind == TY_DICT ? "containsKey" : "contains", e(d, x->left, 0));
            bool neg = IS(x->op, "not in");
            return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
        }
        int p = PREC_CMP;
        bool eq = IS(x->op, "==") || IS(x->op, "!=");
        if (eq && is_scalar(lt) && is_scalar(rt) && maybe_boxed(x->left) && maybe_boxed(x->right)) {
            /* both sides may be boxed (a list item, a generic result): `==` on two Longs compares references */
            const char *l = e(d, x->left, A_);
            return dx(DF(d, "(%s) %s %s %s", t(d, lt, false), l, x->op, e(d, x->right, p + 1)), p);
        }
        if ((is_prim(d, lt) && is_prim(d, rt)) || is_object(d, lt)) {
            const char *l = e(d, x->left, p + 1);
            return dx(DF(d, "%s %s %s", l, x->op, e(d, x->right, p + 1)), p);
        }
        if (ir_teq(lt, T_STR) && !eq) {
            const char *l = e(d, x->left, A_);
            return dx(DF(d, "Mdc.compareText(%s, %s) %s 0", l, e(d, x->right, 0), x->op), p);
        }
        const char *l = e(d, x->left, 0);
        const char *s = DF(d, "Objects.equals(%s, %s)", l, e(d, x->right, 0));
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
    case IR_NEG:
        if (ir_teq(x->ty, T_INT)) return dx(DF(d, "Mdc.isub(0, %s)", e(d, x->operand, 0)), A_);
        return dx(DF(d, "-%s", e(d, x->operand, A_)), PREC_NEG);
    case IR_IFEXP: {
        const char *c = e(d, x->cond, 1), *a = e(d, x->then_x, 1);
        return dx(DF(d, "%s ? %s : %s", c, a, e(d, x->else_x, 1)), 0);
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
        if (!x->elems.count) return dx("new ArrayList<>()", A_);
        return dx(DF(d, "Mdc.<%s>list(%s)", t(d, x->ty->elem, true), args_of(d, &x->elems)), A_);
    case IR_SETLIT:
        if (!x->elems.count) return dx("new HashSet<>()", A_);
        return dx(DF(d, "Mdc.<%s>set(%s)", t(d, x->ty->elem, true), args_of(d, &x->elems)), A_);
    case IR_DICTLIT: {
        const char *kt = t(d, x->ty->elem, true), *vt = t(d, x->ty->value, true);
        if (!x->keys.count) return dx("new LinkedHashMap<>()", A_);
        IrStrs pairs = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = e(d, x->keys.items[i], 0);
            md_vec_push(&pairs, DF(d, "Mdc.entry(%s, %s)", k, e(d, x->values.items[i], 0)));
        }
        DEx r = dx(DF(d, "Mdc.<%s, %s>dict(%s)", kt, vt, join(d, &pairs, ", ")), A_);
        md_vec_free(&pairs);
        return r;
    }
    case IR_FSTRING: return dx(fstring(d, x), PREC_ADD);
    case IR_ISNONE: return dx(DF(d, "%s %s null", e(d, x->operand, PREC_CMP + 1), x->negate ? "!=" : "=="), PREC_CMP);
    case IR_UNWRAP:
    case IR_UPCAST: return e_(d, x->operand);
    case IR_LISTCOMP: return dx(listcomp(d, x), A_);
    case IR_LAMBDA: {
        if (x->ref) return dx(DF(d, "Main::%s", ident(d, x->ref)), A_);
        bool any_prim = false;
        for (size_t i = 0; i < x->params.count; ++i) any_prim = any_prim || is_scalar(x->params.items[i]->type);
        bool returns_none = ir_teq(x->ty->elem, T_NONE);
        IrStrs ps = {0};
        if (!any_prim && !returns_none) {
            for (size_t i = 0; i < x->params.count; ++i)
                md_vec_push(&ps, DF(d, "%s %s", t(d, x->params.items[i]->type, true), ident(d, x->params.items[i]->name)));
            DEx r = dx(DF(d, "(%s) -> %s", join(d, &ps, ", "), e(d, x->lbody, 0)), 0);
            md_vec_free(&ps);
            return r;
        }
        /* a block body: numbers arrive boxed (Long), so they are unboxed first (== on two Longs compares
         * references); a lambda returning None returns null (its type is Void) */
        MdBuf unbox = {0};
        for (size_t i = 0; i < x->params.count; ++i) {
            const IrParam *p = x->params.items[i];
            bool prim = is_scalar(p->type);
            md_vec_push(&ps, DF(d, "%s %s%s", t(d, p->type, true), ident(d, p->name), prim ? "_" : ""));
            if (prim) md_buf_printf(&unbox, "%s %s = %s_; ", t(d, p->type, false), ident(d, p->name), ident(d, p->name));
        }
        const char *body = returns_none ? DF(d, "%s; return null;", e(d, x->lbody, 0)) : DF(d, "return %s;", e(d, x->lbody, 0));
        DEx r = dx(DF(d, "(%s) -> { %s%s }", join(d, &ps, ", "), unbox.data ? unbox.data : "", body), 0);
        md_buf_free(&unbox);
        md_vec_free(&ps);
        return r;
    }
    case IR_CALLVALUE: {
        const char *f = e(d, x->callee, A_);
        const char *call = DF(d, "%s.call(%s)", f, args_of(d, &x->args));
        const char *unbox = ir_teq(x->ty, T_INT) ? "longValue" : ir_teq(x->ty, T_FLOAT) ? "doubleValue"
                            : ir_teq(x->ty, T_BOOL) ? "booleanValue" : NULL;
        return dx(unbox ? DF(d, "%s.%s()", call, unbox) : call, A_);
    }
    case IR_ERRORMESSAGE: return dx(DF(d, "%s.getMessage()", ident(d, x->var)), A_);
    case IR_COPYOF: {
        if (x->ty->kind == TY_SET) return dx(DF(d, "new HashSet<>(%s)", e(d, x->operand, 0)), A_);
        const IrType *inner = x->ty->kind == TY_LIST ? x->ty->elem : x->ty->value;
        if (ir_is_collection(inner)) return dx(DF(d, "Mdc.copy(%s)", e(d, x->operand, 0)), A_);
        return dx(DF(d, "new %s(%s)", t(d, x->ty, false), e(d, x->operand, 0)), A_);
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
        DW(d, DF(d, "%s.put(%s, %s);", o, i, e(d, value, 0)));
    } else if (target->k == IR_INDEX) {
        const char *o = e(d, target->obj, 0), *i = e(d, target->index, 0);
        DW(d, DF(d, "Mdc.setAt(%s, %s, %s);", o, i, e(d, value, 0)));
    } else {
        const char *tg = e(d, target, 0);
        DW(d, DF(d, "%s = %s;", tg, e(d, value, 0)));
    }
}

static void stmt(Dyn *d, const IrNode *s) {
    kw_source(d->w, "//", d->spec, s->line);
    KWriter *w = d->w;
    switch (s->k) {
    case IR_VARDECL: DW(d, DF(d, "%s %s = %s;", t(d, s->vtype, false), ident(d, s->name), e(d, s->value, 0))); break;
    case IR_ASSIGN: assign(d, s->target, s->value); break;
    case IR_AUGASSIGN: {
        const IrNode *tg = s->target;
        bool plain = IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*");
        if (tg->k == IR_INDEX) {
            IrNode *raw = ir_node(d->A, IR_RAW, s->line, tg->ty);
            raw->code = binop(d, s->op, tg, s->value, tg->ty);
            raw->prec = A_;
            assign(d, tg, raw);
        } else if (plain && !ir_teq(tg->ty, T_INT) && tg->ty->kind != TY_LIST) {
            const char *l = e(d, tg, 0);
            DW(d, DF(d, "%s %s= %s;", l, s->op, e(d, s->value, 0)));
        } else if (IS(s->op, "+") && tg->ty->kind == TY_LIST) {
            const char *l = e(d, tg, A_);
            DW(d, DF(d, "%s.addAll(%s);", l, e(d, s->value, 0)));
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
        /* Python evaluates the bounds once; a new value given to the variable lasts until the next step. A step that
         * could pass the largest (or smallest) long, where it would wrap around, is guarded. */
        const char *v = ident(d, s->var);
        bool counting = s->has_step_const;
        if (counting) {
            int64_t k = s->step_const;
            bool hidden = kit_range_hidden(s);
            const char *h = hidden ? DF(d, "mdc_%s", v) : v;
            const char *inc = k == 1 ? DF(d, "%s++", h) : k == -1 ? DF(d, "%s--", h)
                              : k > 0 ? DF(d, "%s += %lld", h, (long long)k)
                                      : DF(d, "%s -= %llu", h, 0ULL - (unsigned long long)k);
            const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0), *more = "";
            if (kit_range_stores(s, s->stop)) {
                more = DF(d, ", %s_stop = %s", h, b);
                b = DF(d, "%s_stop", h);
            }
            if (kit_range_wraps(s))
                inc = k > 0 ? DF(d, "%s = %s > Long.MAX_VALUE - %lld ? %s : %s + %lld", h, h, (long long)k, b, h, (long long)k)
                            : DF(d, "%s = %s < Long.MIN_VALUE + %llu ? %s : %s - %llu", h, h, 0ULL - (unsigned long long)k,
                                 b, h, 0ULL - (unsigned long long)k);
            DW(d, DF(d, "for (long %s = %s%s; %s %s %s; %s) {", h, a, more, h, k > 0 ? "<" : ">", b, inc));
            kw_in(w);
            if (hidden) DW(d, DF(d, "long %s = %s;", v, h));
        } else {
            const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0);
            DW(d, DF(d, "for (long %s : Mdc.range(%s, %s, %s)) {", v, a, b, e(d, s->step, 0)));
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
            DW(d, DF(d, "for (var mdcEntry : %s.entrySet()) {", it));
            kw_in(w);
            DW(d, DF(d, "%s %s = mdcEntry.getKey();", t(d, s->var_types.items[0], false), ident(d, s->vars.items[0])));
            DW(d, DF(d, "%s %s = mdcEntry.getValue();", t(d, s->var_types.items[1], false), ident(d, s->vars.items[1])));
            block(d, &s->body);
            kw_out(w);
            DW(d, "}");
            break;
        }
        const char *src = IS(s->kind, "str") ? DF(d, "Mdc.chars(%s)", e(d, s->iter, 0))
                          : IS(s->kind, "keys") ? DF(d, "%s.keySet()", it)
                          : IS(s->kind, "values") ? DF(d, "%s.values()", it) : it;
        DW(d, DF(d, "for (%s %s : %s) {", t(d, s->var_types.items[0], false), ident(d, s->vars.items[0]), src));
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_BREAK: DW(d, "break;"); break;
    case IR_CONTINUE: DW(d, "continue;"); break;
    case IR_RETURN: DW(d, s->value ? DF(d, "return %s;", e(d, s->value, 0)) : "return;"); break;
    case IR_ASSERT: {
        const char *msg = s->msg ? DF(d, "\"assertion failed: \" + %s", e(d, s->msg, 0)) : "\"assertion failed\"";
        DW(d, DF(d, "if (!(%s)) throw Mdc.panic(%s);", e(d, s->cond, 0), msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "throw new MdcError(%s);", e(d, s->msg, 0))); break;
    case IR_TRY:
        DW(d, "try {");
        indented(d, &s->body);
        DW(d, DF(d, "} catch (MdcError %s) {", ident(d, s->var && *s->var ? s->var : "mdcError")));
        indented(d, &s->handler);
        DW(d, "}");
        break;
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
        bool all_named = true;
        for (size_t i = 0; i < s->cases.count; ++i) all_named = all_named && s->cases.items[i].name;
        for (size_t i = 0; i < s->cases.count; ++i) {
            const IrList *body = s->cases.items[i].body;
            bool seen = false;
            for (size_t j = 0; j < i && !seen; ++j) seen = s->cases.items[j].body == body;
            if (seen) continue;
            IrStrs names = {0};
            bool has_default = false;
            for (size_t j = 0; j < s->cases.count; ++j) {
                if (s->cases.items[j].body != body) continue;
                if (s->cases.items[j].name) md_vec_push(&names, s->cases.items[j].name);
                else has_default = true;
            }
            DW(d, DF(d, "%s -> {", has_default ? "default" : DF(d, "case %s", join(d, &names, ", "))));
            md_vec_free(&names);
            indented(d, body);
            DW(d, "}");
        }
        if (all_named) DW(d, "default -> throw Mdc.panic(\"unreachable\");");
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

static const char *params_of(Dyn *d, const IrParams *ps) {
    IrStrs out = {0};
    for (size_t i = 0; i < ps->count; ++i) md_vec_push(&out, DF(d, "%s %s", t(d, ps->items[i]->type, false), ident(d, ps->items[i]->name)));
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

static const char *tparams_of(Dyn *d, const IrStrs *tparams, const char *after) {
    return tparams->count ? DF(d, "<%s>%s", join(d, tparams, ", "), after) : "";
}

static const char *sig(Dyn *d, const IrFunc *f) {
    const char *ret = IS(f->name, "__str__") ? "String" : t(d, f->ret, false);
    return DF(d, "%s%s %s(%s)", tparams_of(d, &f->tparams, " "), ret, method_name(d, f->name), params_of(d, &f->params));
}

static const char *types_of(Dyn *d, const IrTypes *ts) {
    IrStrs out = {0};
    for (size_t i = 0; i < ts->count; ++i) md_vec_push(&out, t(d, ts->items[i], false));
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

static const char *bound(Dyn *d, const IrField *f, double v) {
    const char *b = kit_bound(d->A, f, v);
    return ir_teq(f->type, T_INT) ? DF(d, "%sL", b) : b;
}

static void rules(Dyn *d, const IrClass *c, const char *prefix) {
    KitRules rs = {0};
    kit_rule_checks(d->A, c, &rs);
    for (size_t i = 0; i < rs.count; ++i) {
        const IrField *f = rs.items[i].field;
        const char *kind = rs.items[i].kind;
        const char *v = DF(d, "%s%s", prefix, ident(d, f->name));
        const char *cond;
        if (IS(kind, "required")) {
            cond = DF(d, "%s.isEmpty()", v);
        } else if (IS(kind, "lo")) {
            cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", bound(d, f, f->lo));
        } else if (IS(kind, "hi")) {
            cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", bound(d, f, f->hi));
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&parts, DF(d, "!%s.equals(%s)", v, jstr(d, f->one_of.items[j])));
            cond = join(d, &parts, " && ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if (%s) throw new MdcError(%s);", cond, jstr(d, rs.items[i].message)));
    }
    md_vec_free(&rs);
}

static bool inherits_str(Dyn *d, const IrClass *c) {
    IrClass *owner = NULL;
    return ir_find_method(d->m, c->name, "__str__", &owner, NULL) && !IS(owner->name, c->name);
}

static void members(Dyn *d, const IrClass *c) {
    KWriter *w = d->w;
    bool record = ir_is_record(c);
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        kw_empty(w);
        doc(d, f->doc);
        if (IS(f->name, "__str__") || f->overrides) DW(d, "@Override");
        if (f->abstract) {
            DW(d, DF(d, "public abstract %s;", sig(d, f)));
            continue;
        }
        DW(d, DF(d, "public %s%s {", f->static_ ? "static " : "", sig(d, f)));
        indented(d, &f->body);
        DW(d, "}");
        if (IS(f->name, "__eq__") && record) {
            kw_empty(w);
            DW(d, "@Override");
            DW(d, "public boolean equals(Object o) {");
            DW(d, DF(d, "    return o instanceof %s other && mdcEq(other);", c->name));
            DW(d, "}");
            kw_empty(w);
            DW(d, "@Override");
            DW(d, "public int hashCode() {");
            DW(d, "    return 0;");
            DW(d, "}");
        }
    }
    if (!md_map_has(&c->methods, "__str__") && !inherits_str(d, c)) {
        IrFields fields = {0};
        ir_all_fields(d->m, c->name, &fields);
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            const char *name = ident(d, fields.items[i]->name);
            const char *acc = record ? name : DF(d, "this.%s", name);
            md_vec_push(&parts, DF(d, "\"%s=\" + Mdc.repr(%s)", fields.items[i]->name, acc));
        }
        kw_empty(w);
        DW(d, "@Override");
        DW(d, "public String toString() {");
        if (fields.count) DW(d, DF(d, "    return \"%s(\" + %s + \")\";", c->name, join(d, &parts, " + \", \" + ")));
        else DW(d, DF(d, "    return \"%s()\";", c->name));
        DW(d, "}");
        md_vec_free(&parts);
        md_vec_free(&fields);
    }
}

static void cls(Dyn *d, const IrClass *c) {
    KWriter *w = d->w;
    const char *tp = tparams_of(d, &c->tparams, "");
    doc(d, c->doc);
    if (ir_is_interface(c)) {
        const char *ext = c->interfaces.count ? DF(d, " extends %s", types_of(d, &c->interfaces)) : "";
        DW(d, DF(d, "interface %s%s%s {", c->name, tp, ext));
        kw_in(w);
        md_map_each(&c->methods, me) DW(d, DF(d, "%s;", sig(d, me->value)));
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
        return;
    }
    const char *impl = c->interfaces.count ? DF(d, " implements %s", types_of(d, &c->interfaces)) : "";
    IrFields order = {0};
    ctor_order(d, c->name, &order);
    IrStrs comps = {0};
    for (size_t i = 0; i < order.count; ++i)
        md_vec_push(&comps, DF(d, "%s %s", t(d, order.items[i]->type, false), ident(d, order.items[i]->name)));
    const char *params = join(d, &comps, ", ");
    md_vec_free(&comps);
    md_vec_free(&order);
    if (ir_is_record(c)) {
        DW(d, DF(d, "record %s%s(%s)%s {", c->name, tp, params, impl));
        kw_in(w);
        KitRules checks = {0};
        kit_rule_checks(d->A, c, &checks);
        if (checks.count || c->post_init) {
            DW(d, DF(d, "%s {", c->name));
            kw_in(w);
            rules(d, c, "");
            if (c->post_init) {
                JV(d)->in_compact = c;
                block(d, &c->post_init->body);
                JV(d)->in_compact = NULL;
            }
            kw_out(w);
            DW(d, "}");
        }
        md_vec_free(&checks);
        members(d, c);
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
        return;
    }
    const char *ext = c->base ? DF(d, " extends %s", t(d, c->base, false)) : "";
    DW(d, DF(d, "%sstatic class %s%s%s%s {", c->abstract ? "abstract " : "", c->name, tp, ext, impl));
    kw_in(w);
    for (size_t i = 0; i < c->fields.count; ++i) {
        const IrField *f = c->fields.items[i];
        DW(d, DF(d, "%s%s %s;", ir_field_private(f) ? "protected " : "", t(d, f->type, false), ident(d, f->name)));
    }
    kw_empty(w);
    DW(d, DF(d, "%s(%s) {", c->name, params));
    kw_in(w);
    if (c->base) {
        IrFields base = {0};
        ctor_order(d, c->base->name, &base);
        IrStrs names = {0};
        for (size_t i = 0; i < base.count; ++i) md_vec_push(&names, ident(d, base.items[i]->name));
        DW(d, DF(d, "super(%s);", join(d, &names, ", ")));
        md_vec_free(&names);
        md_vec_free(&base);
    }
    for (size_t i = 0; i < c->fields.count; ++i) {
        const char *n = ident(d, c->fields.items[i]->name);
        DW(d, DF(d, "this.%s = %s;", n, n));
    }
    rules(d, c, "this.");
    if (c->post_init) block(d, &c->post_init->body);
    kw_out(w);
    DW(d, "}");
    members(d, c);
    kw_out(w);
    DW(d, "}");
    kw_empty(w);
}

/* Names of variables that some function assigns after declaring them, or counts with a classic `for`: Java lambdas
 * can't read those. */
static void changing_names(const IrModule *m, MdMap *out) {
    IrList all = {0};
    ir_walk(m->main.items, m->main.count, &all);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        ir_walk(f->body.items, f->body.count, &all);
    }
    md_map_each(&m->classes, ce) {
        const IrClass *c = ce->value;
        md_map_each(&c->methods, me) {
            const IrFunc *f = me->value;
            ir_walk(f->body.items, f->body.count, &all);
        }
    }
    for (size_t i = 0; i < all.count; ++i) {
        const IrNode *n = all.items[i];
        if ((n->k == IR_ASSIGN || n->k == IR_AUGASSIGN) && n->target->k == IR_NAME) md_map_set(out, n->target->id, NULL);
        else if (n->k == IR_UNPACK)
            for (size_t j = 0; j < n->names.count; ++j) md_map_set(out, n->names.items[j], NULL);
        else if (n->k == IR_FORRANGE) md_map_set(out, n->var, NULL);
    }
    md_vec_free(&all);
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)A;
    (void)funcs;
    (void)dests;
    (void)out;
}

static const KitPack PACK = {"java", false, glue};

static const char *module(Dyn *d) {
    const IrModule *m = d->m;
    KWriter *w = d->w;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, "// Build: javac *.java && java Main");
    DW(d, "import java.util.ArrayList;");
    DW(d, "import java.util.HashSet;");
    DW(d, "import java.util.LinkedHashMap;");
    DW(d, "import java.util.Objects;");
    DW(d, "import java.util.stream.Collectors;");
    IrStrs imports = {0}, native = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "//", "import", false, &imports, &native);
    for (size_t i = 0; i < imports.count; ++i) DW(d, imports.items[i]);
    kw_empty(w);
    DW(d, "public class Main {");
    kw_in(w);
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        kw_source(d->w, "//", d->spec, k->line);
        DW(d, DF(d, "static final %s %s = %s;", t(d, k->type, false), k->name, e(d, k->value, 0)));
    }
    if (m->consts.live) kw_empty(w);
    md_map_each(&m->enums, ee) {
        const IrEnum *en = ee->value;
        DW(d, DF(d, "enum %s {", en->name));
        kw_in(w);
        IrStrs members = {0};
        for (size_t i = 0; i < en->members.count; ++i)
            md_vec_push(&members, DF(d, "%s(%lldL)", en->members.items[i].name, (long long)en->members.items[i].value));
        DW(d, DF(d, "%s;", join(d, &members, ", ")));
        md_vec_free(&members);
        kw_empty(w);
        DW(d, "final long mdcValue;");
        kw_empty(w);
        DW(d, DF(d, "%s(long value) {", en->name));
        DW(d, "    mdcValue = value;");
        DW(d, "}");
        kw_empty(w);
        DW(d, "@Override");
        DW(d, "public String toString() {");
        DW(d, DF(d, "    return \"%s.\" + name();", en->name));
        DW(d, "}");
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
        const char *saved_spec = d->spec;
        d->spec = kit_func_source(d->A, f, saved_spec);
        kw_source(w, "//", d->spec, f->line);
        doc(d, f->doc);
        DW(d, DF(d, "static %s%s %s(%s) {", tparams_of(d, &f->tparams, " "), t(d, f->ret, false), ident(d, f->name),
                 params_of(d, &f->params)));
        indented(d, &f->body);
        DW(d, "}");
        kw_empty(w);
        d->spec = saved_spec;
    }
    DW(d, "static void run() {");
    indented(d, &m->main);
    DW(d, "}");
    kw_empty(w);
    DW(d, "public static void main(String[] args) {");
    kw_in(w);
    if (ir_uses_builtin(m, "arguments")) DW(d, "Mdc.setArgs(args);");
    DW(d, "try {");
    DW(d, "    run();");
    DW(d, "} catch (MdcError | MdcPanic e) {");
    DW(d, "    System.out.flush();");
    DW(d, "    System.err.println(\"error: \" + e.getMessage());");
    DW(d, "    System.exit(1);");
    DW(d, "}");
    kw_out(w);
    DW(d, "}");
    kw_out(w);
    DW(d, "}");
    return kw_text(w);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "Main.java", module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "Mdc.java");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Jv *jv = md_alloc(A, sizeof *jv);
    memset(jv, 0, sizeof *jv);
    changing_names(m, &jv->changing);
    d->lang = jv;
    d->indent_unit = "    ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *native_sig_text(Dyn *d, const IrFunc *f) {
    return DF(d, "static %s %s(%s)", t(d, f->ret, false), ident(d, f->name), params_of(d, &f->params));
}

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, native_sig_text); }

/* macOS puts a `java` stub on PATH that only says "install a JDK": look in the usual JDK homes too */
static const char *const HOMES[] = {"JAVA_HOME", "/opt/homebrew/opt/openjdk@21", "/opt/homebrew/opt/openjdk", NULL};

static char *available(const MdHost *host) {
    char *javac = bk_find_tool(host, (const char *const[]){"javac", NULL}, HOMES);
    char *java = bk_find_tool(host, (const char *const[]){"java", NULL}, HOMES);
    bool found = javac && java;
    free(javac);
    if (!found) {
        free(java);
        return bk_strdup("no java toolchain on PATH");
    }
    char *version = host->capture((const char *const[]){java, "-version", NULL});
    free(java);
    if (!version) return bk_strdup("no working Java runtime (macOS has a `java` stub until a JDK is installed; set JAVA_HOME)");
    free(version);
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)project;
    (void)extra;
    bk_cmd_reset();
    char *javac = bk_find_tool(host, (const char *const[]){"javac", NULL}, HOMES);
    char *java = bk_find_tool(host, (const char *const[]){"java", NULL}, HOMES);
    const char *javac_ = bk_keep(javac ? javac : "javac");
    const char *java_ = bk_keep(java ? java : "java");
    free(javac);
    free(java);
    const char *const *build = bk_argv_concat(bk_argv(javac_, "-nowarn", "-d", "classes", NULL), bk_list(out_dir, false, ".java"));
    return (MdRunCommands){NULL, build, bk_argv(java_, "-cp", bk_keepf("%s/classes", out_dir), "Main", NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "java", "Java", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
