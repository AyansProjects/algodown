/* Algodown core -> C# (.NET 9+): `Program.cs`, the runtime `Mdc.cs` and a `{name}.csproj`, built with `dotnet build`.
 * A port of the reference compiler's languages/csharp/backend.py.
 *
 * Classes, abstract classes, interfaces and generics map one to one (methods are `virtual`/`override`), records
 * become `sealed record` classes with value equality, enums C# enums, dicts `OrderedDictionary` (insertion ordered),
 * optionals `Maybe<T>` (works for any T, including generic ones), errors `MdcError`. Linked .cs files compile with
 * the project. */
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
    {"__le__", "opLe"}, {"__gt__", "opGt"}, {"__ge__", "opGe"}, {"__eq__", "mdcEq"}, {"__str__", "ToString"}};
static const char *const KEYWORDS[] = {
    "abstract", "as", "base", "bool", "break", "byte", "case", "catch", "char", "checked", "class", "const",
    "continue", "decimal", "default", "delegate", "do", "double", "else", "enum", "event", "explicit", "extern",
    "false", "finally", "fixed", "float", "for", "foreach", "goto", "if", "implicit", "in", "int", "interface",
    "internal", "is", "lock", "long", "namespace", "new", "null", "object", "operator", "out", "override", "params",
    "private", "protected", "public", "readonly", "ref", "return", "sbyte", "sealed", "short", "sizeof",
    "stackalloc", "static", "string", "struct", "switch", "this", "throw", "true", "try", "typeof", "uint", "ulong",
    "unchecked", "unsafe", "ushort", "using", "virtual", "void", "volatile", "while", NULL};

static const char *const CSPROJ =
    "<Project Sdk=\"Microsoft.NET.Sdk\">\n"
    "  <PropertyGroup>\n"
    "    <OutputType>Exe</OutputType>\n"
    "    <TargetFramework>net$(BundledNETCoreAppTargetFrameworkVersion)</TargetFramework>\n"
    "    <ImplicitUsings>enable</ImplicitUsings>\n"
    "    <Nullable>disable</Nullable>\n"
    "    <AssemblyName>%s</AssemblyName>\n"
    "    <InvariantGlobalization>true</InvariantGlobalization>\n"
    "    <NoWarn>CS0659;CS0660;CS0661;CS8981;CS0108;CS0114</NoWarn>\n"
    "  </PropertyGroup>\n"
    "</Project>\n";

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

/* C# forbids a nested block from declaring a name that its enclosing blocks declare anywhere (CS0136), which
 * Python allows; such a nested declaration gets a new name (`k` -> `k__1`) inside its block. */
typedef MD_VEC(MdMap *) MapStack;

typedef struct {
    MapStack scopes;             /* the names each enclosing block declares (sets) */
    MapStack renames;            /* what each enclosing block calls them */
    int renamed;
} Cs;

#define CS(d) ((Cs *)(d)->lang)

static const char *const TYPES[] = {"Mdc", "Math", "String", "List", "Dictionary", "HashSet", "Console", "System", NULL};

static const char *ident(Dyn *d, const char *n) {
    if (dyn_hides_type(d, n, TYPES)) return DF(d, "%s_", n);
    return in_list(KEYWORDS, n) ? DF(d, "@%s", n) : n;
}

static const char *cs(Dyn *d, const char *s) { return dyn_json_str(d->A, s); }

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }


/* Whether C# takes the constant's value as a compile-time constant (`const`). A value that calls something, such
 * as `2 ** 3` (Mdc.Ipow), or that reads a `static readonly` constant is `static readonly` itself. */
static bool cs_constant(const IrNode *v, const MdMap *readonly) {
    switch (v->k) {
    case IR_CONST: return true;
    case IR_NAME: return v->kind && strcmp(v->kind, "const") == 0 && !md_map_has(readonly, v->id);
    case IR_BINOP: return cs_constant(v->left, readonly) && cs_constant(v->right, readonly);
    case IR_COMPARE: return cs_constant(v->left, readonly) && cs_constant(v->right, readonly);
    case IR_NEG: case IR_NOT: case IR_UPCAST: return cs_constant(v->operand, readonly);
    case IR_BOOLOP:
        for (size_t i = 0; i < v->values.count; ++i)
            if (!cs_constant(v->values.items[i], readonly)) return false;
        return true;
    default: return false;
    }
}

/* str.capitalize(): the first letter upper case, the rest lower */
static const char *capitalize(Dyn *d, const char *s) {
    char *out = (char *)md_format(d->A, "%s", s);
    for (char *p = out; *p; ++p) *p = (char)(p == out ? toupper((unsigned char)*p) : tolower((unsigned char)*p));
    return out;
}

static MdMap *new_map(Dyn *d) {
    MdMap *m = md_alloc(d->A, sizeof *m);
    memset(m, 0, sizeof *m);
    return m;
}

/* ------------------------------------------------------------------------------------------------ scopes */

typedef struct {
    MapStack scopes, renames;
} Saved;

static Saved fn_scope_enter(Dyn *d, const IrStrs *params) {
    Cs *c = CS(d);
    Saved saved = {c->scopes, c->renames};
    memset(&c->scopes, 0, sizeof c->scopes);
    memset(&c->renames, 0, sizeof c->renames);
    MdMap *scope = new_map(d);
    for (size_t i = 0; params && i < params->count; ++i) md_map_set(scope, params->items[i], NULL);
    md_vec_push(&c->scopes, scope);
    md_vec_push(&c->renames, new_map(d));
    return saved;
}

static void fn_scope_leave(Dyn *d, Saved saved) {
    Cs *c = CS(d);
    md_vec_free(&c->scopes);
    md_vec_free(&c->renames);
    c->scopes = saved.scopes;
    c->renames = saved.renames;
}

static void params_of(const IrFunc *f, IrStrs *out) {
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(out, f->params.items[i]->name);
}

static void declare_push(Dyn *d, const IrStrs *names) {
    Cs *c = CS(d);
    MdMap *scope = new_map(d), *ren = new_map(d);
    for (size_t i = 0; i < names->count; ++i) {
        const char *n = names->items[i];
        if (!n || !*n) continue;
        bool outer = false;
        for (size_t j = 0; j < c->scopes.count && !outer; ++j) outer = md_map_has(c->scopes.items[j], n);
        if (outer) {
            c->renamed += 1;
            md_map_set(ren, n, (void *)DF(d, "%s__%d", n, c->renamed));
        } else {
            md_map_set(ren, n, (void *)n);
        }
        md_map_set(scope, n, NULL);
    }
    md_vec_push(&c->scopes, scope);
    md_vec_push(&c->renames, ren);
}

static void declare_pop(Dyn *d) {
    CS(d)->scopes.count -= 1;
    CS(d)->renames.count -= 1;
}

static void declare1_push(Dyn *d, const char *name) {
    IrStrs names = {0};
    md_vec_push(&names, name);
    declare_push(d, &names);
    md_vec_free(&names);
}

/* Lambda parameters and comprehension variables keep their names (C# lets them shadow). */
static void bound_push(Dyn *d, const IrStrs *names) {
    MdMap *ren = new_map(d);
    for (size_t i = 0; i < names->count; ++i) md_map_set(ren, names->items[i], (void *)names->items[i]);
    md_vec_push(&CS(d)->renames, ren);
}

static void bound_pop(Dyn *d) { CS(d)->renames.count -= 1; }

static const char *local(Dyn *d, const char *name) {
    Cs *c = CS(d);
    for (size_t i = c->renames.count; i-- > 0;)
        if (md_map_has(c->renames.items[i], name)) return ident(d, md_map_get(c->renames.items[i], name));
    return ident(d, name);
}

/* ------------------------------------------------------------------------------------------------ types */

static const char *t(Dyn *d, const IrType *ty) {
    if (ir_teq(ty, T_INT)) return "long";
    if (ir_teq(ty, T_FLOAT)) return "double";
    if (ir_teq(ty, T_BOOL)) return "bool";
    if (ir_teq(ty, T_STR)) return "string";
    if (ir_teq(ty, T_NONE)) return "void";
    switch (ty->kind) {
    case TY_LIST: return DF(d, "List<%s>", t(d, ty->elem));
    case TY_DICT: return DF(d, "OrderedDictionary<%s, %s>", t(d, ty->elem), t(d, ty->value));
    case TY_SET: return DF(d, "HashSet<%s>", t(d, ty->elem));
    case TY_OPT: return DF(d, "Maybe<%s>", t(d, ty->elem));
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
        const char *s;
        if (ir_teq(ty->elem, T_NONE)) {
            s = ps.count ? DF(d, "Action<%s>", join(d, &ps, ", ")) : "Action";
        } else {
            md_vec_push(&ps, t(d, ty->elem));
            s = DF(d, "Func<%s>", join(d, &ps, ", "));
        }
        md_vec_free(&ps);
        return s;
    }
    default: dyn_unimplemented(d, ty->text ? ty->text : "type");
    }
}

static bool is_object(Dyn *d, const IrType *ty) {
    if (ty->kind != TY_NAMED) return false;
    const IrClass *c = md_map_get(&d->m->classes, ty->name);
    return c && !ir_is_record(c);
}

static bool is_prim(Dyn *d, const IrType *ty) {
    return ir_teq(ty, T_INT) || ir_teq(ty, T_FLOAT) || ir_teq(ty, T_BOOL) || ir_teq(ty, T_STR) ||
           (ty->kind == TY_NAMED && md_map_has(&d->m->enums, ty->name));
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

/* A field's default at a constructor call: empty collections are target-typed (`new()`). */
static const char *default_arg(Dyn *d, const IrField *f) {
    const IrNode *x = f->default_;
    if (((x->k == IR_LISTLIT || x->k == IR_SETLIT) && !x->elems.count) || (x->k == IR_DICTLIT && !x->keys.count)) return "new()";
    return e(d, x, 0);
}

static const char *binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    bool is_int = ir_teq(ty, T_INT);
    if (IS(op, "/")) return DF(d, "Mdc.Div(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "//")) return DF(d, "Mdc.FloorDiv%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "%")) return DF(d, "Mdc.Mod%s(%s, %s)", is_int ? "" : "F", e(d, left, 0), e(d, right, 0));
    if (IS(op, "**")) return DF(d, is_int ? "Mdc.IPow(%s, %s)" : "Math.Pow(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "+") && ty->kind == TY_LIST) return DF(d, "Mdc.Concat(%s, %s)", e(d, left, 0), e(d, right, 0));
    if (IS(op, "*") && ir_teq(ty, T_STR)) return DF(d, "Mdc.Repeat(%s, %s)", e(d, left, 0), e(d, right, 0));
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
    if (IS(n, "print")) return dx(DF(d, "Mdc.Print(%s)", args_of(d, a)), A_);
    if (IS(n, "read_line")) return dx("Mdc.ReadLine()", A_);
    if (IS(n, "arguments")) return dx("Mdc.Arguments()", A_);
    if (IS(n, "read_text")) return dx(DF(d, "Mdc.ReadText(%s)", args_of(d, a)), A_);
    if (IS(n, "write_text")) return dx(DF(d, "Mdc.WriteText(%s)", args_of(d, a)), A_);
    if (IS(n, "file_exists")) return dx(DF(d, "Mdc.FileExists(%s)", args_of(d, a)), A_);
    if (IS(n, "len")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.Len(%s)", e(d, a0, 0)), A_);
        return dx(DF(d, "(long)%s.Count", e(d, a0, A_)), PREC_NEG);
    }
    if (IS(n, "repr")) return dx(DF(d, "Mdc.Repr(%s)", e(d, a0, 0)), A_);
    if (IS(n, "set")) return dx(DF(d, "new %s(%s)", t(d, x->ty), e(d, a0, 0)), A_);
    if (IS(n, "set_items")) return dx(DF(d, "%s.ToList()", e(d, a0, A_)), A_);
    if (IS(n, "str")) return dx(DF(d, "Mdc.Str(%s)", e(d, a0, 0)), A_);
    if (IS(n, "int")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.ParseInt(%s)", e(d, a0, 0)), A_);
        if (ir_teq(a0->ty, T_BOOL)) return dx(DF(d, "(%s ? 1L : 0L)", e(d, a0, A_)), A_);
        return dx(DF(d, "(long)%s", e(d, a0, A_)), PREC_NEG);
    }
    if (IS(n, "float")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "Mdc.ParseFloat(%s)", e(d, a0, 0)), A_);
        if (a0->k == IR_CONST && (a0->cv == CV_INT || a0->cv == CV_BOOL))     /* bool is an int in Python */
            return dx(kit_repr_float(d->A, a0->cv == CV_BOOL ? (a0->b ? 1.0 : 0.0) : (double)a0->i), A_);
        return dx(DF(d, "(double)%s", e(d, a0, A_)), PREC_NEG);
    }
    if (IS(n, "abs")) return dx(DF(d, "Math.Abs(%s)", e(d, a0, 0)), A_);
    if (IS(n, "enum_name")) return dx(DF(d, "%s.ToString()", e(d, a0, 0)), A_);
    if (IS(n, "enum_value")) return dx(DF(d, "((long)%s)", e(d, a0, 0)), A_);
    if (IS(n, "floor") || IS(n, "ceil"))
        return dx(DF(d, "((long)Math.%s(%s))", IS(n, "floor") ? "Floor" : "Ceiling", e(d, a0, 0)), A_);
    if (in_list(MATH_FUNCS, n)) {
        const char *fn = IS(n, "log10") ? "Log10" : IS(n, "atan2") ? "Atan2" : capitalize(d, n);
        return dx(DF(d, "Mdc.MathOk(Math.%s(%s))", fn, args_of(d, a)), A_);
    }
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return dx(DF(d, "Mdc.%sOf(%s)", capitalize(d, n), e(d, a0, 0)), A_);
        return dx(DF(d, "Mdc.%s(%s)", capitalize(d, n), args_of(d, a)), A_);
    }
    if (IS(n, "sum")) return dx(DF(d, "%s.Sum()", e(d, a0, A_)), A_);
    if (IS(n, "sorted_by")) {
        const char *s0 = e(d, a0, 0), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "Mdc.SortedBy(%s, %s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
    }
    if (IS(n, "min_by") || IS(n, "max_by")) {
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "Mdc.%sBy(%s, %s)", IS(n, "min_by") ? "Min" : "Max", s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "sorted")) return dx(DF(d, "Mdc.Sorted(%s)", e(d, a0, 0)), A_);
    if (IS(n, "round")) {
        if (a->count == 2) {
            const char *s0 = e(d, a0, 0);
            return dx(DF(d, "Mdc.RoundTo(%s, %s)", s0, e(d, a->items[1], 0)), A_);
        }
        return dx(DF(d, "Mdc.RoundInt(%s)", e(d, a0, 0)), A_);
    }
    if (IS(n, "some")) return dx(DF(d, "new %s(true, %s)", t(d, x->ty), e(d, a0, 0)), A_);
    if (IS(n, "range")) {
        const char *s0 = e(d, a0, 0), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "Mdc.Range(%s, %s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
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
        return dx(DF(d, "Mdc.SortBy(%s, %s, %s)", so, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(x->recv, "str")) {
        static const char *const simple[][2] = {{"upper", "ToUpperInvariant()"}, {"lower", "ToLowerInvariant()"},
                                                {"strip", "Trim()"}, {"lstrip", "TrimStart()"}, {"rstrip", "TrimEnd()"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) return dx(DF(d, "%s.%s", O, simple[i][1]), A_);
        if (IS(n, "startswith")) return dx(DF(d, "%s.StartsWith(%s, StringComparison.Ordinal)", O, e(d, a0, 0)), A_);
        if (IS(n, "endswith")) return dx(DF(d, "%s.EndsWith(%s, StringComparison.Ordinal)", O, e(d, a0, 0)), A_);
        if (IS(n, "find") || IS(n, "count")) return rt_call(d, capitalize(d, n), o, a);
        if (IS(n, "replace")) {
            const char *s0 = e(d, a0, 0);
            return dx(DF(d, "%s.Replace(%s, %s)", O, s0, e(d, a->items[1], 0)), A_);
        }
        if (IS(n, "split")) {
            if (!a0) return dx(DF(d, "Mdc.SplitWs(%s)", e(d, o, 0)), A_);
            const char *so = e(d, o, 0);
            return dx(DF(d, "Mdc.Split(%s, %s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "join")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "string.Join(%s, %s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "isdigit")) return dx(DF(d, "(%s.Length > 0 && %s.All(char.IsDigit))", O, O), A_);
        if (IS(n, "isalpha")) return dx(DF(d, "(%s.Length > 0 && %s.All(char.IsLetter))", O, O), A_);
        if (IS(n, "isspace")) return dx(DF(d, "(%s.Length > 0 && %s.All(char.IsWhiteSpace))", O, O), A_);
        dyn_unimplemented(d, DF(d, "str.%s", n));
    }
    if (IS(x->recv, "list")) {
        if (IS(n, "append")) return dx(DF(d, "%s.Add(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "extend")) return dx(DF(d, "%s.AddRange(%s)", O, e(d, a0, 0)), A_);
        if (IS(n, "clear")) return dx(DF(d, "%s.Clear()", O), A_);
        if (IS(n, "reverse")) return dx(DF(d, "%s.Reverse()", O), A_);
        if (IS(n, "count")) {
            const char *so = e(d, o, 0);
            return dx(DF(d, "Mdc.CountOf(%s, %s)", so, e(d, a0, 0)), A_);
        }
        if (IS(n, "insert") || IS(n, "pop") || IS(n, "sort") || IS(n, "remove") || IS(n, "index"))
            return rt_call(d, capitalize(d, n), o, a);
        dyn_unimplemented(d, DF(d, "list.%s", n));
    }
    if (IS(x->recv, "set")) {
        static const char *const simple[][2] = {{"add", "Add"}, {"discard", "Remove"}, {"clear", "Clear"},
                                                {"update", "UnionWith"}, {"issubset", "IsSubsetOf"},
                                                {"issuperset", "IsSupersetOf"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple; ++i)
            if (IS(n, simple[i][0])) return dx(DF(d, "%s.%s(%s)", O, simple[i][1], args_of(d, a)), A_);
        if (IS(n, "isdisjoint")) return dx(DF(d, "!%s.Overlaps(%s)", O, e(d, a0, 0)), PREC_NOT);
        const char *so = e(d, o, 0);
        if (IS(n, "remove")) return dx(DF(d, "Mdc.SetRemove(%s, %s)", so, e(d, a0, 0)), A_);
        return dx(DF(d, "Mdc.%s(%s, %s)", capitalize(d, n), so, e(d, a0, 0)), A_);
    }
    if (IS(n, "get")) {
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "%s.GetValueOrDefault(%s, %s)", O, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "keys") || IS(n, "values")) return dx(DF(d, "%s.%s.ToList()", O, capitalize(d, n)), A_);
    if (IS(n, "pop")) {
        const char *so = e(d, o, 0);
        return dx(DF(d, "Mdc.PopKey(%s, %s)", so, e(d, a0, 0)), A_);
    }
    if (IS(n, "clear")) return dx(DF(d, "%s.Clear()", O), A_);
    dyn_unimplemented(d, DF(d, "dict.%s", n));
}

static const char *fstring(Dyn *d, const IrNode *x) {
    MdBuf out = {0};
    md_buf_put(&out, "$\"");
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            const char *s = cs(d, part->text);
            s = md_format(d->A, "%.*s", (int)(strlen(s) - 2), s + 1);
            s = kit_replace(d->A, s, "{", "{{");
            md_buf_put(&out, kit_replace(d->A, s, "}", "}}"));
        } else if (part->spec && *part->spec) {
            size_t len = strlen(part->spec);
            const char *digits = len >= 2 ? md_format(d->A, "%.*s", (int)(len - 2), part->spec + 1) : "";
            md_buf_put(&out, DF(d, "{Mdc.Fixed(%s, %s)}", e(d, part->expr, 0), digits));
        } else if (ir_teq(part->expr->ty, T_STR)) {
            md_buf_put(&out, DF(d, "{%s}", e(d, part->expr, 0)));
        } else {
            md_buf_put(&out, DF(d, "{Mdc.Str(%s)}", e(d, part->expr, 0)));
        }
    }
    md_buf_put(&out, "\"");
    return md_buf_take(&out, d->A);
}

static const char *list_comp(Dyn *d, const IrNode *x) {
    const char *out;
    if (x->iter->k == IR_BUILTIN && IS(x->iter->name, "range")) out = e(d, x->iter, 0);
    else if (ir_teq(x->iter->ty, T_STR)) out = DF(d, "Mdc.Chars(%s)", e(d, x->iter, 0));
    else out = e(d, x->iter, A_);
    IrStrs names = {0};
    md_vec_push(&names, x->var);
    bound_push(d, &names);
    md_vec_free(&names);
    const char *v = ident(d, x->var);
    if (x->cond) out = DF(d, "%s.Where(%s => %s)", out, v, e(d, x->cond, 0));
    out = DF(d, "%s.Select(%s => %s).ToList()", out, v, e(d, x->elem, 0));
    bound_pop(d);
    return out;
}

static DEx e_(Dyn *d, const IrNode *x) {
    switch (x->k) {
    case IR_RAW: return dx(x->code, A_);
    case IR_CONST:
        switch (x->cv) {
        case CV_NONE: return dx("default", A_);
        case CV_BOOL: return dx(x->b ? "true" : "false", A_);
        case CV_INT: return dx(DF(d, "%lldL", (long long)x->i), x->i >= 0 ? A_ : PREC_NEG);
        case CV_FLOAT:
            if (isnan(x->f)) return dx("double.NaN", A_);
            if (isinf(x->f)) return dx(x->f > 0 ? "double.PositiveInfinity" : "double.NegativeInfinity", A_);
            return dx(kit_repr_float(d->A, x->f), x->f >= 0 ? A_ : PREC_NEG);
        case CV_STR: return dx(cs(d, x->s), A_);
        }
        break;
    case IR_NAME: return dx(IS(x->kind, "self") ? "this" : local(d, x->id), A_);
    case IR_FIELDGET: return dx(DF(d, "%s.%s", e(d, x->obj, A_), ident(d, x->name)), A_);
    case IR_ENUMMEMBER: return dx(DF(d, "%s.%s", x->enum_, x->member), A_);
    case IR_NEW: {
        IrFields order = {0};
        ctor_order(d, x->cls, &order);
        IrStrs args = {0};
        for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&args, e(d, x->args.items[i], 0));
        for (size_t i = x->args.count; i < order.count; ++i) md_vec_push(&args, default_arg(d, order.items[i]));
        const char *targs = "";
        if (x->targs.count) {
            IrStrs ts = {0};
            for (size_t i = 0; i < x->targs.count; ++i) md_vec_push(&ts, t(d, x->targs.items[i]));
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
        return dx(DF(d, "%s.%s(%s)", o, ident(d, mapped(x->method)), args_of(d, &x->args)), A_);
    }
    case IR_STATICCALL: return dx(DF(d, "%s.%s(%s)", x->cls, ident(d, x->method), args_of(d, &x->args)), A_);
    case IR_SUPERCALL: return dx(DF(d, "base.%s(%s)", ident(d, mapped(x->method)), args_of(d, &x->args)), A_);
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
            if (rt->kind == TY_DICT) {
                const char *r = e(d, x->right, A_);
                s = DF(d, "%s.ContainsKey(%s)", r, e(d, x->left, 0));
            } else if (rt->kind == TY_SET) {
                const char *r = e(d, x->right, A_);
                s = DF(d, "%s.Contains(%s)", r, e(d, x->left, 0));
            } else if (rt->kind == TY_LIST) {
                const char *r = e(d, x->right, 0);
                s = DF(d, "Mdc.Contains(%s, %s)", r, e(d, x->left, 0));
            } else {
                const char *r = e(d, x->right, A_);
                s = DF(d, "%s.Contains(%s, StringComparison.Ordinal)", r, e(d, x->left, 0));
            }
            bool neg = IS(x->op, "not in");
            return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
        }
        int p = PREC_CMP;
        if (ir_teq(lt, T_STR) && !IS(x->op, "==") && !IS(x->op, "!=")) {
            const char *l = e(d, x->left, 0);
            return dx(DF(d, "Mdc.TextCmp(%s, %s) %s 0", l, e(d, x->right, 0), x->op), p);
        }
        if ((is_prim(d, lt) && is_prim(d, rt)) || is_object(d, lt)) {
            const char *l = e(d, x->left, p + 1);
            return dx(DF(d, "%s %s %s", l, x->op, e(d, x->right, p + 1)), p);
        }
        const char *l = e(d, x->left, 0);
        const char *s = DF(d, "Mdc.Eq(%s, %s)", l, e(d, x->right, 0));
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
    case IR_INDEX: {
        const char *o = e(d, x->obj, 0);
        const char *fn = IS(x->recv, "dict") ? "Mdc.GetKey" : IS(x->recv, "str") ? "Mdc.CharAt" : "Mdc.At";
        return dx(DF(d, "%s(%s, %s)", fn, o, e(d, x->index, 0)), A_);
    }
    case IR_SLICE: {
        const char *lo = x->lo ? e(d, x->lo, 0) : "null";
        const char *hi = x->hi ? e(d, x->hi, 0) : "null";
        return dx(DF(d, "Mdc.Slice%s(%s, %s, %s)", IS(x->recv, "str") ? "Str" : "", e(d, x->obj, 0), lo, hi), A_);
    }
    case IR_LISTLIT:
    case IR_SETLIT:
        if (!x->elems.count) return dx(DF(d, "new %s()", t(d, x->ty)), A_);
        return dx(DF(d, "new %s { %s }", t(d, x->ty), args_of(d, &x->elems)), A_);
    case IR_DICTLIT: {
        if (!x->keys.count) return dx(DF(d, "new %s()", t(d, x->ty)), A_);
        IrStrs pairs = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = e(d, x->keys.items[i], 0);
            md_vec_push(&pairs, DF(d, "(%s, %s)", k, e(d, x->values.items[i], 0)));
        }
        const char *kt = t(d, x->ty->elem), *vt = t(d, x->ty->value);
        DEx r = dx(DF(d, "Mdc.Dict<%s, %s>(%s)", kt, vt, join(d, &pairs, ", ")), A_);
        md_vec_free(&pairs);
        return r;
    }
    case IR_FSTRING: return dx(fstring(d, x), A_);
    case IR_ISNONE:
        if (x->negate) return dx(DF(d, "%s.HasValue", e(d, x->operand, A_)), A_);
        return dx(DF(d, "!%s.HasValue", e(d, x->operand, A_)), PREC_NOT);
    case IR_UNWRAP: return dx(DF(d, "%s.Value", e(d, x->operand, A_)), A_);
    case IR_UPCAST: return dx(DF(d, "(%s)%s", t(d, x->ty), e(d, x->operand, A_)), PREC_NEG);
    case IR_LISTCOMP: return dx(list_comp(d, x), A_);
    case IR_LAMBDA: {
        if (x->ref) return dx(DF(d, "new %s(%s)", t(d, x->ty), ident(d, x->ref)), A_);
        IrStrs names = {0}, ps = {0};
        for (size_t i = 0; i < x->params.count; ++i) {
            md_vec_push(&names, x->params.items[i]->name);
            md_vec_push(&ps, DF(d, "%s %s", t(d, x->params.items[i]->type), ident(d, x->params.items[i]->name)));
        }
        bound_push(d, &names);
        DEx r = dx(DF(d, "(%s) => %s", join(d, &ps, ", "), e(d, x->lbody, 0)), 0);
        bound_pop(d);
        md_vec_free(&names);
        md_vec_free(&ps);
        return r;
    }
    case IR_CALLVALUE: {
        const char *f = e(d, x->callee, A_);
        return dx(DF(d, "%s(%s)", f, args_of(d, &x->args)), A_);
    }
    case IR_ERRORMESSAGE: return dx(DF(d, "%s.Message", local(d, x->var)), A_);
    case IR_COPYOF: {
        if (x->ty->kind == TY_SET) return dx(DF(d, "new %s(%s)", t(d, x->ty), e(d, x->operand, 0)), A_);
        const IrType *inner = x->ty->kind == TY_LIST ? x->ty->elem : x->ty->value;
        if (ir_is_collection(inner)) return dx(DF(d, "Mdc.Copy(%s)", e(d, x->operand, 0)), A_);
        return dx(DF(d, "new %s(%s)", t(d, x->ty), e(d, x->operand, 0)), A_);
    }
    default: break;
    }
    dyn_unimplemented(d, "expression");
}

/* ------------------------------------------------------------------------------------------------ statements */

static void block(Dyn *d, const IrList *stmts);

static void braced(Dyn *d, const IrList *body) {
    DW(d, "{");
    kw_in(d->w);
    block(d, body);
    kw_out(d->w);
    DW(d, "}");
}

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *o = e(d, target->obj, A_), *i = e(d, target->index, 0);
        DW(d, DF(d, "%s[%s] = %s;", o, i, e(d, value, 0)));
    } else if (target->k == IR_INDEX) {
        const char *o = e(d, target->obj, 0), *i = e(d, target->index, 0);
        DW(d, DF(d, "Mdc.SetAt(%s, %s, %s);", o, i, e(d, value, 0)));
    } else {
        const char *tg = e(d, target, 0);
        DW(d, DF(d, "%s = %s;", tg, e(d, value, 0)));
    }
}

static void for_range(Dyn *d, const IrNode *s) {
    /* Python evaluates the bounds once; a new value given to the variable lasts until the next step. C# refuses an
     * assignment to a foreach variable, so the loop then counts in a hidden variable too. A step that could pass the
     * end of `long`, where `v += step` would wrap around, is guarded. */
    const char *v = local(d, s->var);
    bool hidden = kit_range_hidden(s);
    const char *h = hidden ? DF(d, "mdc_%s", v) : v;
    int64_t k = s->step_const;
    if (s->has_step_const) {
        const char *inc = k == 1 ? DF(d, "%s++", h) : k == -1 ? DF(d, "%s--", h)
                          : k > 0 ? DF(d, "%s += %lld", h, (long long)k)
                                  : DF(d, "%s -= %llu", h, 0ULL - (unsigned long long)k);
        const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0), *more = "";
        if (kit_range_stores(s, s->stop)) {
            more = DF(d, ", %s_stop = %s", h, b);
            b = DF(d, "%s_stop", h);
        }
        if (kit_range_wraps(s))
            inc = k > 0 ? DF(d, "%s = %s > long.MaxValue - %lld ? %s : %s + %lld", h, h, (long long)k, b, h, (long long)k)
                        : DF(d, "%s = %s < long.MinValue + %llu ? %s : %s - %llu", h, h, 0ULL - (unsigned long long)k, b, h,
                             0ULL - (unsigned long long)k);
        DW(d, DF(d, "for (long %s = %s%s; %s %s %s; %s)", h, a, more, h, k > 0 ? "<" : ">", b, inc));
    } else {
        const char *a = e(d, s->start, 0), *b = e(d, s->stop, 0);
        DW(d, DF(d, "foreach (long %s in Mdc.Range(%s, %s, %s))", h, a, b, e(d, s->step, 0)));
    }
    DW(d, "{");
    kw_in(d->w);
    if (hidden) DW(d, DF(d, "long %s = %s;", v, h));
    block(d, &s->body);
    kw_out(d->w);
    DW(d, "}");
}

static void for_each(Dyn *d, const IrNode *s) {
    const char *it = e(d, s->iter, A_);
    if (IS(s->kind, "items")) {
        const char *k = local(d, s->vars.items[0]);
        DW(d, DF(d, "foreach (var (%s, %s) in %s)", k, local(d, s->vars.items[1]), it));
    } else {
        const char *src = IS(s->kind, "str") ? DF(d, "Mdc.Chars(%s)", e(d, s->iter, 0))
                          : IS(s->kind, "keys") ? DF(d, "%s.Keys", it)
                          : IS(s->kind, "values") ? DF(d, "%s.Values", it) : it;
        DW(d, DF(d, "foreach (%s %s in %s)", t(d, s->var_types.items[0]), local(d, s->vars.items[0]), src));
    }
    braced(d, &s->body);
}

static void match(Dyn *d, const IrNode *s) {
    KWriter *w = d->w;
    DW(d, DF(d, "switch (%s)", e(d, s->subject, 0)));
    DW(d, "{");
    kw_in(w);
    bool all_named = true;
    for (size_t i = 0; i < s->cases.count; ++i) {
        if (!s->cases.items[i].name) all_named = false;
        const IrList *body = s->cases.items[i].body;
        bool seen = false;
        for (size_t j = 0; j < i && !seen; ++j) seen = s->cases.items[j].body == body;
        if (seen) continue;
        for (size_t j = 0; j < s->cases.count; ++j) {
            if (s->cases.items[j].body != body) continue;
            const char *n = s->cases.items[j].name;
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
    if (all_named) DW(d, "default: throw Mdc.Panic(\"unreachable\");");
    kw_out(w);
    DW(d, "}");
}

static void stmt(Dyn *d, const IrNode *s) {
    switch (s->k) {
    case IR_VARDECL: DW(d, DF(d, "%s %s = %s;", t(d, s->vtype), local(d, s->name), e(d, s->value, 0))); break;
    case IR_ASSIGN: assign(d, s->target, s->value); break;
    case IR_AUGASSIGN: {
        const IrNode *tg = s->target;
        if (tg->k == IR_INDEX) {
            IrNode *raw = ir_node(d->A, IR_RAW, s->line, tg->ty);
            raw->code = binop(d, s->op, tg, s->value, tg->ty);
            raw->prec = A_;
            assign(d, tg, raw);
        } else if ((IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*")) && tg->ty->kind != TY_LIST) {
            const char *l = e(d, tg, 0);
            DW(d, DF(d, "%s %s= %s;", l, s->op, e(d, s->value, 0)));
        } else if (IS(s->op, "+") && tg->ty->kind == TY_LIST) {
            const char *l = e(d, tg, A_);
            DW(d, DF(d, "%s.AddRange(%s);", l, e(d, s->value, 0)));
        } else {
            const char *l = e(d, tg, 0);
            DW(d, DF(d, "%s = %s;", l, binop(d, s->op, tg, s->value, tg->ty)));
        }
        break;
    }
    case IR_EXPRSTMT: DW(d, DF(d, "%s;", e(d, s->expr, 0))); break;
    case IR_IF: {
        DW(d, DF(d, "if (%s)", e(d, s->cond, 0)));
        braced(d, &s->then);
        const IrList *rest = &s->orelse;
        while (rest->count == 1 && rest->items[0]->k == IR_IF) {
            DW(d, DF(d, "else if (%s)", e(d, rest->items[0]->cond, 0)));
            braced(d, &rest->items[0]->then);
            rest = &rest->items[0]->orelse;
        }
        if (rest->count) {
            DW(d, "else");
            braced(d, rest);
        }
        break;
    }
    case IR_WHILE:
        DW(d, DF(d, "while (%s)", e(d, s->cond, 0)));
        braced(d, &s->body);
        break;
    case IR_FORRANGE:
        declare1_push(d, s->var);
        for_range(d, s);
        declare_pop(d);
        break;
    case IR_FOREACH:
        declare_push(d, &s->vars);
        for_each(d, s);
        declare_pop(d);
        break;
    case IR_BREAK: DW(d, "break;"); break;
    case IR_CONTINUE: DW(d, "continue;"); break;
    case IR_RETURN: DW(d, s->value ? DF(d, "return %s;", e(d, s->value, 0)) : "return;"); break;
    case IR_ASSERT: {
        const char *msg = s->msg ? DF(d, "\"assertion failed: \" + %s", e(d, s->msg, 0)) : "\"assertion failed\"";
        DW(d, DF(d, "if (!(%s)) throw Mdc.Panic(%s);", e(d, s->cond, 0), msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "throw new MdcError(%s);", e(d, s->msg, 0))); break;
    case IR_TRY: {
        DW(d, "try");
        braced(d, &s->body);
        const char *var = s->var && *s->var ? s->var : "mdcError";
        declare1_push(d, var);
        DW(d, DF(d, "catch (MdcError %s)", local(d, var)));
        braced(d, &s->handler);
        declare_pop(d);
        break;
    }
    case IR_MATCH:
        if (kit_match_breaks(s)) {         /* `break` must leave the loop, not a switch */
            IrList lowered = {0};
            kit_lower_match(d->A, s, &lowered);
            block(d, &lowered);
            md_vec_free(&lowered);
        } else {
            match(d, s);
        }
        break;
    default: dyn_unimplemented(d, "statement");
    }
}

static void block(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    IrStrs names = {0};
    for (size_t i = 0; i < flat.count; ++i)
        if (flat.items[i]->k == IR_VARDECL) md_vec_push(&names, flat.items[i]->name);
    declare_push(d, &names);
    md_vec_free(&names);
    for (size_t i = 0; i < flat.count; ++i) stmt(d, flat.items[i]);
    declare_pop(d);
    md_vec_free(&flat);
}

/* ------------------------------------------------------------------------------------------------ declarations */

static void doc(Dyn *d, const char *text) {
    if (!text || !*text) return;
    IrStrs lines = {0};
    kit_doc_comment(d->A, text, "cs", &lines);
    for (size_t i = 0; i < lines.count; ++i) DW(d, lines.items[i]);
    md_vec_free(&lines);
}

static const char *params_text(Dyn *d, const IrFunc *f) {
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i)
        md_vec_push(&ps, DF(d, "%s %s", t(d, f->params.items[i]->type), ident(d, f->params.items[i]->name)));
    const char *s = join(d, &ps, ", ");
    md_vec_free(&ps);
    return s;
}

static const char *sig(Dyn *d, const IrFunc *f) {
    const char *tp = f->tparams.count ? DF(d, "<%s>", join(d, &f->tparams, ", ")) : "";
    const char *ret = IS(f->name, "__str__") ? "string" : t(d, f->ret);
    return DF(d, "%s %s%s(%s)", ret, ident(d, mapped(f->name)), tp, params_text(d, f));
}

static bool overrides_class_method(Dyn *d, const IrClass *c, const char *name) {
    const IrClass *cur = c->base ? md_map_get(&d->m->classes, c->base->name) : NULL;
    while (cur) {
        if (md_map_has(&cur->methods, name)) return true;
        cur = cur->base ? md_map_get(&d->m->classes, cur->base->name) : NULL;
    }
    return false;
}

static void method(Dyn *d, const IrClass *c, const IrFunc *f) {
    doc(d, f->doc);
    const char *mod;
    if (IS(f->name, "__str__")) mod = "override";
    else if (f->static_) mod = "static";
    else if (f->abstract) mod = "abstract";
    else if (f->overrides && overrides_class_method(d, c, f->name)) mod = "override";
    else if (ir_is_record(c)) mod = "";
    else mod = "virtual";
    const char *head = kit_replace(d->A, DF(d, "public %s %s", mod, sig(d, f)), "  ", " ");
    if (f->abstract) {
        DW(d, DF(d, "%s;", head));
        return;
    }
    DW(d, head);
    DW(d, "{");
    kw_in(d->w);
    IrStrs params = {0};
    params_of(f, &params);
    Saved saved = fn_scope_enter(d, &params);
    md_vec_free(&params);
    block(d, &f->body);
    fn_scope_leave(d, saved);
    kw_out(d->w);
    DW(d, "}");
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
        DW(d, DF(d, "public interface %s%s%s", c->name, tp, ext));
        DW(d, "{");
        kw_in(w);
        md_map_each(&c->methods, me) DW(d, DF(d, "%s;", sig(d, me->value)));
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
        return;
    }
    bool record = ir_is_record(c);
    IrStrs bases = {0};
    if (c->base) md_vec_push(&bases, t(d, c->base));
    for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&bases, t(d, c->interfaces.items[i]));
    const char *kind = record ? "sealed record" : c->abstract ? "abstract class" : "class";
    DW(d, DF(d, "public %s %s%s%s", kind, c->name, tp, bases.count ? DF(d, " : %s", join(d, &bases, ", ")) : ""));
    md_vec_free(&bases);
    DW(d, "{");
    kw_in(w);
    for (size_t i = 0; i < c->fields.count; ++i) {
        const IrField *f = c->fields.items[i];
        if (record) DW(d, DF(d, "public %s %s { get; }", t(d, f->type), ident(d, f->name)));
        else DW(d, DF(d, "%s %s %s;", ir_field_private(f) ? "protected" : "public", t(d, f->type), ident(d, f->name)));
    }
    IrFields order = {0};
    ctor_order(d, c->name, &order);
    IrStrs ps = {0}, ctor_names = {0};
    for (size_t i = 0; i < order.count; ++i) {
        md_vec_push(&ps, DF(d, "%s %s", t(d, order.items[i]->type), ident(d, order.items[i]->name)));
        md_vec_push(&ctor_names, order.items[i]->name);
    }
    kw_empty(w);
    const char *base = "";
    if (c->base) {
        IrFields border = {0};
        ctor_order(d, c->base->name, &border);
        IrStrs names = {0};
        for (size_t i = 0; i < border.count; ++i) md_vec_push(&names, ident(d, border.items[i]->name));
        base = DF(d, " : base(%s)", join(d, &names, ", "));
        md_vec_free(&names);
        md_vec_free(&border);
    }
    DW(d, DF(d, "public %s(%s)%s", c->name, join(d, &ps, ", "), base));
    md_vec_free(&ps);
    md_vec_free(&order);
    DW(d, "{");
    kw_in(w);
    for (size_t i = 0; i < c->fields.count; ++i) {
        const char *n = ident(d, c->fields.items[i]->name);
        DW(d, DF(d, "this.%s = %s;", n, n));
    }
    KitRules rs = {0};
    kit_rule_checks(d->A, c, &rs);
    for (size_t i = 0; i < rs.count; ++i) {
        const IrField *f = rs.items[i].field;
        const char *k = rs.items[i].kind;
        const char *v = DF(d, "this.%s", ident(d, f->name));
        const char *cond;
        if (IS(k, "required")) {
            cond = DF(d, "%s == \"\"", v);
        } else if (IS(k, "lo")) {
            cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", kit_bound(d->A, f, f->lo));
        } else if (IS(k, "hi")) {
            cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", kit_bound(d->A, f, f->hi));
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&parts, DF(d, "%s != %s", v, cs(d, f->one_of.items[j])));
            cond = join(d, &parts, " && ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if (%s) throw new MdcError(%s);", cond, cs(d, rs.items[i].message)));
    }
    md_vec_free(&rs);
    if (c->post_init) {
        Saved saved = fn_scope_enter(d, &ctor_names);
        block(d, &c->post_init->body);
        fn_scope_leave(d, saved);
    }
    md_vec_free(&ctor_names);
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
            md_vec_push(&parts, DF(d, "\"%s=\" + Mdc.Repr(this.%s)", fields.items[i]->name, ident(d, fields.items[i]->name)));
        kw_empty(w);
        if (fields.count)
            DW(d, DF(d, "public override string ToString() => \"%s(\" + %s + \")\";", c->name, join(d, &parts, " + \", \" + ")));
        else
            DW(d, DF(d, "public override string ToString() => \"%s()\";", c->name));
        md_vec_free(&parts);
    }
    if (record) {
        kw_empty(w);
        if (md_map_has(&c->methods, "__eq__")) {
            DW(d, DF(d, "public bool Equals(%s%s other) => other is not null && mdcEq(other);", c->name, tp));
        } else {
            IrStrs parts = {0};
            for (size_t i = 0; i < fields.count; ++i) {
                const char *n = ident(d, fields.items[i]->name);
                md_vec_push(&parts, DF(d, "Mdc.Eq(this.%s, other.%s)", n, n));
            }
            const char *cond = parts.count ? join(d, &parts, " && ") : "true";
            DW(d, DF(d, "public bool Equals(%s%s other) => other is not null && %s;", c->name, tp, cond));
            md_vec_free(&parts);
        }
        DW(d, "public override int GetHashCode() => 0;");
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

static const KitPack PACK = {"csharp", false, glue};

static const char *module(Dyn *d) {
    const IrModule *m = d->m;
    KWriter *w = d->w;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, "// Build: dotnet run");
    DW(d, "using static Program;");
    IrStrs imports = {0}, native = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "//", "using", false, &imports, &native);
    for (size_t i = 0; i < imports.count; ++i) DW(d, imports.items[i]);
    kw_empty(w);
    md_map_each(&m->enums, ee) {
        const IrEnum *en = ee->value;
        IrStrs members = {0};
        for (size_t i = 0; i < en->members.count; ++i)
            md_vec_push(&members, DF(d, "%s = %lld", en->members.items[i].name, (long long)en->members.items[i].value));
        DW(d, DF(d, "public enum %s { %s }", en->name, join(d, &members, ", ")));
        md_vec_free(&members);
        kw_empty(w);
    }
    IrClassVec classes = {0};
    ir_class_order(m, &classes);
    for (size_t i = 0; i < classes.count; ++i) cls(d, classes.items[i]);
    md_vec_free(&classes);
    DW(d, "public static class Program");
    DW(d, "{");
    kw_in(w);
    MdMap readonly = {0};
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        const char *value = e(d, k->value, 0);
        bool constant = is_prim(d, k->type) && k->type->kind != TY_NAMED && cs_constant(k->value, &readonly) &&
                        !strstr(value, "Mdc.");
        if (!constant) md_map_set(&readonly, k->name, NULL);
        DW(d, DF(d, "public %s %s %s = %s;", constant ? "const" : "static readonly", t(d, k->type), k->name, value));
    }
    md_map_free(&readonly);
    if (m->consts.live) kw_empty(w);
    for (size_t i = 0; i < native.count; ++i) DW(d, native.items[i]);
    md_vec_free(&imports);
    md_vec_free(&native);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (f->native) continue;
        const char *tp = f->tparams.count ? DF(d, "<%s>", join(d, &f->tparams, ", ")) : "";
        doc(d, f->doc);
        DW(d, DF(d, "public static %s %s%s(%s)", t(d, f->ret), ident(d, f->name), tp, params_text(d, f)));
        DW(d, "{");
        kw_in(w);
        IrStrs params = {0};
        params_of(f, &params);
        Saved saved = fn_scope_enter(d, &params);
        md_vec_free(&params);
        block(d, &f->body);
        fn_scope_leave(d, saved);
        kw_out(w);
        DW(d, "}");
        kw_empty(w);
    }
    DW(d, "static void Run()");
    DW(d, "{");
    kw_in(w);
    Saved saved = fn_scope_enter(d, NULL);
    block(d, &m->main);
    fn_scope_leave(d, saved);
    kw_out(w);
    DW(d, "}");
    kw_empty(w);
    bool args = ir_uses_builtin(m, "arguments");
    DW(d, args ? "public static void Main(string[] args)" : "public static void Main()");
    DW(d, "{");
    kw_in(w);
    if (args) DW(d, "Mdc.SetArgs(args);");
    DW(d, "try");
    DW(d, "{");
    DW(d, "    Run();");
    DW(d, "}");
    DW(d, "catch (Exception e) when (e is MdcError || e is MdcPanic)");
    DW(d, "{");
    DW(d, "    Console.Out.Flush();");
    DW(d, "    Console.Error.WriteLine(\"error: \" + e.Message);");
    DW(d, "    Environment.Exit(1);");
    DW(d, "}");
    kw_out(w);
    DW(d, "}");
    kw_out(w);
    DW(d, "}");
    return kw_text(w);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "Program.cs", module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "Mdc.cs");
    bk_file(out, DF(d, "%s.csproj", d->m->name), DF(d, CSPROJ, d->m->name));
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Cs *c = md_alloc(A, sizeof *c);
    memset(c, 0, sizeof *c);
    d->lang = c;
    d->indent_unit = "    ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *native_sig_text(Dyn *d, const IrFunc *f) {
    return DF(d, "public static %s %s(%s)", t(d, f->ret), ident(d, f->name), params_text(d, f));
}

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, native_sig_text); }

static char *available(const MdHost *host) {
    char *dotnet = bk_find_tool(host, (const char *const[]){"dotnet", NULL}, NULL);
    if (!dotnet) return bk_strdup("no csharp toolchain on PATH");
    free(dotnet);
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *dotnet = bk_find_tool(host, (const char *const[]){"dotnet", NULL}, NULL);
    const char *tool = bk_keep(dotnet ? dotnet : "dotnet");
    free(dotnet);
    /* named: the folder may hold other specs' projects */
    const char *const *build = bk_argv(tool, "build", bk_keepf("%s.csproj", project), "-c", "Release", "-o", "bin",
                                       "--nologo", "-v", "q", NULL);
    const char *const *run = bk_argv(tool, bk_keepf("%s/bin/%s.dll", out_dir, project), NULL);
    const char *const *env = bk_argv("DOTNET_CLI_TELEMETRY_OPTOUT=1", "DOTNET_NOLOGO=1", NULL);
    return (MdRunCommands){NULL, build, run, env};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {"cs", "c#", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "csharp", "C#", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
