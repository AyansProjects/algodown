/* Algodown core -> C11: `{name}.c` plus the runtime mdc.h and mdc.c. A port of the reference compiler's
 * languages/c/backend.py.
 *
 * C has no classes, generics or exceptions, so the generated code spells them out:
 *
 * - Classes are structs that start with a `mdc_obj` header (a pointer to the class descriptor); a subclass struct
 *   starts with its base struct (`Sq { Shape base; ... }`), so a `Sq*` can be used as a `Shape*`. Records are the
 *   same, immutable. Objects live on the heap and are never freed.
 * - Methods are functions taking `self` first: `Sq_area(Sq* self)`. A call through a base class or interface goes
 *   through a dispatcher (`Shape_area(s)`) that finds the object's method table.
 * - Generics are erased: a value of type `T` is a `mdc_val` (a tagged union), as is every item of a list, dict or
 *   set. Concrete values are boxed (`mdc_int(3)`) and unboxed (`v.i`) where they meet generic code.
 * - Errors use `setjmp`/`longjmp`: `try` pushes a handler, `raise` jumps to it. Locals that a `try` block assigns
 *   are `volatile`, so their values survive the jump.
 * - Lambdas and list comprehensions become small static functions; a lambda's captured values travel in its
 *   `mdc_fn` environment.
 *
 * The runtime gives Python-identical printing, floor division, insertion-ordered dicts, code-point strings and
 * bounds checks. The Assembly pack includes this file and compiles its program with `cc -S`
 * (C_BACKEND_AS_LIBRARY leaves out the pack's own entry points). */
#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#ifndef C_BACKEND_AS_LIBRARY
#include "runtime_files.h"
#endif

#define A_ PREC_ATOM
#define UNARY PREC_NEG

static const char *const OP_NAMES[][2] = {
    {"__add__", "op_add"}, {"__sub__", "op_sub"}, {"__mul__", "op_mul"}, {"__truediv__", "op_div"},
    {"__lt__", "op_lt"}, {"__le__", "op_le"}, {"__gt__", "op_gt"}, {"__ge__", "op_ge"}, {"__eq__", "op_eq"},
    {"__str__", "op_str"}};
static const char *const MATH_FUNCS[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                         "sinh", "cosh", "tanh", "atan2", NULL};
static const char *const C_RESERVED[] = {
    "log10", "asin", "acos", "atan", "atan2", "sinh", "cosh", "tanh", "ceil", "floor", "auto", "break", "case", "char",
    "const", "continue", "default", "do", "double", "else", "enum", "extern", "float", "for", "goto", "if", "inline",
    "int", "long", "register", "restrict", "return", "short", "signed", "sizeof", "static", "struct", "switch",
    "typedef", "union", "unsigned", "void", "volatile", "while", "bool", "true", "false", "main", "self", "setjmp",
    "longjmp", "jmp_buf", "abs", "exit", "free", "malloc", "calloc", "realloc", "printf", "puts", "time", "rand",
    "system", "signal", "raise", "remove", "rename", "index", "round", "pow", "sqrt", "exp", "log", "sin", "cos",
    "tan", "fabs", "fmod", "trunc", "isnan", "isinf", "y0", "y1", "j0", "j1", "NULL", "EOF", "INT64_MIN", "INT64_MAX",
    "UINT64_MAX", "SIZE_MAX", "INFINITY", "NAN", "out", "HUGE_VAL", "INT_MIN", "INT_MAX", "CHAR_BIT", "RAND_MAX",
    "BUFSIZ", "EXIT_SUCCESS", "EXIT_FAILURE", "M_PI", "M_E", "assert", "errno", "stdin", "stdout", "stderr", NULL};
static const char *const C_HEADERS[] = {"h", "hpp", "hh", "hxx", NULL};

typedef struct { const IrType *type; const char *kind; } CFree;   /* type NULL: an error variable */

/* What a pack built on this one changes (the GLSL and HLSL packs, which subclass the reference's CBackend):
 * a NULL member keeps the C behaviour. */
typedef struct {
    const char *(*idn)(Dyn *d, const char *name);
    /* A constant written its own way; false leaves it to C. */
    bool (*cconst)(Dyn *d, IrNode *x, DEx *out);
    /* x used where dst is declared; false leaves it to C. */
    bool (*cv)(Dyn *d, IrNode *x, const IrType *dst, int prec, const char **out);
    /* x as it is written (before C looks at it). */
    IrNode *(*rewrite)(Dyn *d, IrNode *x);
    /* A built-in call written its own way; false leaves it to C. */
    bool (*builtin)(Dyn *d, IrNode *x, DEx *out);
    /* The augmented assignment to write in place of s. */
    IrNode *(*aug_assign)(Dyn *d, IrNode *s);
    /* A function's signature (NULL: C's). */
    const char *(*func_sig)(Dyn *d, const IrFunc *f);
    /* A function whose definition comes from another file. */
    bool (*skip_function)(const IrFunc *f);
    /* Lines before the lifted functions (NULL: none). */
    void (*before_lifted)(Dyn *d, KWriter *out);
    /* A constant the module leaves out (another file defines it). */
    bool (*skip_const)(Dyn *d, const IrConst *k);
} CHooks;

typedef struct {
    KWriter *top;                /* the head of the file: types, prototypes, descriptors */
    IrStrs lifted;               /* definitions of lambdas and comprehensions */
    IrStrs protos;               /* their prototypes */
    MdMap refs;                  /* top-level functions used as values (wrappers made) */
    int counter;
    const char *scope;           /* name of the function being written (for lifted names) */
    MdMap volatile_;             /* names a try block assigns */
    MD_VEC(const char *) ctx;    /* enclosing loops and trys: NULL for a loop, else the try's variable */
    const IrType *ret;
    bool in_main;
    bool later_consts;
    IrStrs temps;                /* declarations of the temporaries of the function being written */
    int temp_count;
    bool temps_on;               /* inside a function body, where temporaries can be declared */
    bool unordered;              /* shader number functions: nothing in them can show the order */
    const CHooks *hooks;         /* NULL: plain C */
    void *ext;                   /* the state of the pack built on this one */
} Cb;

#define CB(d) ((Cb *)(d)->lang)

static bool c_in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

static bool lower_starts_mdc(const char *s) {
    return tolower((unsigned char)s[0]) == 'm' && tolower((unsigned char)s[1]) == 'd' &&
           tolower((unsigned char)s[2]) == 'c' && s[3] == '_';
}

#define HOOK(d, name) (CB(d)->hooks && CB(d)->hooks->name)

/* Names C or the runtime already use get a trailing underscore: `double` -> `double_`. */
static const char *c_ident(Dyn *d, const char *name) {
    return c_in_list(C_RESERVED, name) || lower_starts_mdc(name) || dyn_c_library_name(d, name) ? DF(d, "%s_", name) : name;
}

/* A name in the generated code (packs built on this one rename more). */
static const char *idn(Dyn *d, const char *name) {
    return HOOK(d, idn) ? CB(d)->hooks->idn(d, name) : c_ident(d, name);
}

static const char *cjoin(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }

/* A C string literal (UTF-8 bytes as they are; control characters escaped; no trigraphs). */
static const char *c_string(Dyn *d, const char *s) {
    MdBuf b = {0};
    md_buf_putc(&b, '"');
    char prev = 0;
    for (const char *p = s; *p; ++p) {
        unsigned char ch = (unsigned char)*p;
        if (ch == '\\') md_buf_put(&b, "\\\\");
        else if (ch == '"') md_buf_put(&b, "\\\"");
        else if (ch == '\n') md_buf_put(&b, "\\n");
        else if (ch == '\t') md_buf_put(&b, "\\t");
        else if (ch == '\r') md_buf_put(&b, "\\r");
        else if (ch < 0x20 || ch == 0x7F) md_buf_printf(&b, "\\%03o", ch);
        else if (ch == '?' && prev == '?') md_buf_put(&b, "\\?");
        else md_buf_putc(&b, (char)ch);
        prev = (char)ch;
    }
    md_buf_putc(&b, '"');
    return md_buf_take(&b, d->A);
}

/* ------------------------------------------------------------------------------------------------ free names */

static void free_walk(IrNode *n, MdMap *bound, MdArena *A, MdMap *out) {
    if (!n) return;
    if (n->k == IR_NAME) {
        if ((IS(n->kind, "local") || IS(n->kind, "param") || IS(n->kind, "self")) && !md_map_has(bound, n->id) &&
            !md_map_has(out, n->id)) {
            CFree *f = md_alloc(A, sizeof *f);
            f->type = n->ty;
            f->kind = n->kind;
            md_map_set(out, n->id, f);
        }
        return;
    }
    if (n->k == IR_ERRORMESSAGE) {
        if (!md_map_has(bound, n->var) && !md_map_has(out, n->var)) {
            CFree *f = md_alloc(A, sizeof *f);
            f->type = NULL;
            f->kind = "error";
            md_map_set(out, n->var, f);
        }
        return;
    }
    if (n->k == IR_LISTCOMP) {
        free_walk(n->iter, bound, A, out);
        bool had = md_map_has(bound, n->var);
        if (!had) md_map_set(bound, n->var, NULL);
        free_walk(n->elem, bound, A, out);
        free_walk(n->cond, bound, A, out);
        if (!had) md_map_remove(bound, n->var);
        return;
    }
    if (n->k == IR_LAMBDA) {
        MdMap inner = {0};
        md_map_each(bound, e) md_map_set(&inner, e->key, NULL);
        for (size_t i = 0; i < n->params.count; ++i) md_map_set(&inner, n->params.items[i]->name, NULL);
        free_walk(n->lbody, &inner, A, out);
        md_map_free(&inner);
        return;
    }
    IrList kids = {0};
    ir_children(n, &kids);
    for (size_t i = 0; i < kids.count; ++i) free_walk(kids.items[i], bound, A, out);
    md_vec_free(&kids);
}

/* Outer names an expression reads: name -> CFree (kind: local | param | self | error), in the order met. */
static void free_names(Dyn *d, IrNode *x, MdMap *out) {
    MdMap bound = {0};
    free_walk(x, &bound, d->A, out);
    md_map_free(&bound);
}

/* Names given a new value inside a `try` block: they must be `volatile` to survive longjmp. */
static void assigned_in_try(const IrList *stmts, bool inside, MdMap *out) {
    for (size_t i = 0; i < stmts->count; ++i) {
        const IrNode *s = stmts->items[i];
        if (inside) {
            if ((s->k == IR_ASSIGN || s->k == IR_AUGASSIGN) && s->target->k == IR_NAME) {
                if (!md_map_has(out, s->target->id)) md_map_set(out, s->target->id, NULL);
            } else if (s->k == IR_UNPACK) {
                for (size_t j = 0; j < s->names.count; ++j)
                    if (!md_map_has(out, s->names.items[j])) md_map_set(out, s->names.items[j], NULL);
            }
        }
        if (s->k == IR_TRY) {
            assigned_in_try(&s->body, true, out);
            assigned_in_try(&s->handler, inside, out);
        } else if (s->k == IR_IF) {
            assigned_in_try(&s->then, inside, out);
            assigned_in_try(&s->orelse, inside, out);
        } else if (s->k == IR_WHILE || s->k == IR_FORRANGE || s->k == IR_FOREACH) {
            assigned_in_try(&s->body, inside, out);
        } else if (s->k == IR_MATCH) {
            for (size_t j = 0; j < s->cases.count; ++j) assigned_in_try(s->cases.items[j].body, inside, out);
        } else if (s->k == IR_UNPACK) {
            assigned_in_try(&s->lowered, inside, out);
        }
    }
}

static void set_volatile(Dyn *d, const IrList *body) {
    Cb *c = CB(d);
    md_map_free(&c->volatile_);
    memset(&c->volatile_, 0, sizeof c->volatile_);
    if (body) assigned_in_try(body, false, &c->volatile_);
}

/* ------------------------------------------------------------------------------------------------ types */

static IrClass *ccls(Dyn *d, const char *name) { return md_map_get(&d->m->classes, name); }

static bool is_enum(Dyn *d, const IrType *t) { return t && t->kind == TY_NAMED && md_map_has(&d->m->enums, t->name); }

static bool is_ptr(Dyn *d, const IrType *t) {
    return ir_teq(t, T_STR) || t->kind == TY_LIST || t->kind == TY_DICT || t->kind == TY_SET || t->kind == TY_FUNC ||
           (t->kind == TY_NAMED && !is_enum(d, t));
}

static const char *ct(Dyn *d, const IrType *t) {
    if (!t) return "mdc_val";
    if (ir_teq(t, T_INT)) return "int64_t";
    if (ir_teq(t, T_FLOAT)) return "double";
    if (ir_teq(t, T_BOOL)) return "bool";
    if (ir_teq(t, T_STR)) return "mdc_str*";
    if (ir_teq(t, T_NONE)) return "void";
    switch (t->kind) {
    case TY_LIST: return "mdc_list*";
    case TY_DICT: return "mdc_dict*";
    case TY_SET: return "mdc_set*";
    case TY_FUNC: return "mdc_fn*";
    case TY_OPT: return is_ptr(d, t->elem) ? ct(d, t->elem) : "mdc_val";
    case TY_VAR: return "mdc_val";
    case TY_NAMED: return is_enum(d, t) ? t->name : DF(d, "%s*", t->name);
    default: return "mdc_val";
    }
}

static bool is_val(Dyn *d, const IrType *t) { return IS(ct(d, t), "mdc_val"); }

static const char *cdecl_(Dyn *d, const IrType *t, const char *name) {
    const char *vol = md_map_has(&CB(d)->volatile_, name) ? " volatile" : "";
    return DF(d, "%s%s %s", ct(d, t), vol, idn(d, name));
}

/* A value of type t as a mdc_val. */
static const char *box(Dyn *d, const char *code, const IrType *t) {
    if (is_val(d, t)) return code;
    if (t->kind == TY_OPT) return box(d, code, t->elem);
    if (ir_teq(t, T_INT)) return DF(d, "mdc_int(%s)", code);
    if (ir_teq(t, T_FLOAT)) return DF(d, "mdc_float(%s)", code);
    if (ir_teq(t, T_BOOL)) return DF(d, "mdc_bool(%s)", code);
    if (ir_teq(t, T_STR)) return DF(d, "mdc_strv(%s)", code);
    if (t->kind == TY_LIST) return DF(d, "mdc_listv(%s)", code);
    if (t->kind == TY_DICT) return DF(d, "mdc_dictv(%s)", code);
    if (t->kind == TY_SET) return DF(d, "mdc_setv(%s)", code);
    if (t->kind == TY_FUNC) return DF(d, "mdc_fnv(%s)", code);
    if (is_enum(d, t)) return DF(d, "%s_val(%s)", t->name, code);
    return DF(d, "mdc_objv(%s)", code);
}

/* A mdc_val (code, already an atom) as a value of type t. */
static const char *unbox(Dyn *d, const char *code, const IrType *t) {
    const char *c = ct(d, t);
    if (IS(c, "mdc_val")) return code;
    if (ir_teq(t, T_INT)) return DF(d, "%s.i", code);
    if (ir_teq(t, T_FLOAT)) return DF(d, "%s.f", code);
    if (ir_teq(t, T_BOOL)) return DF(d, "%s.b", code);
    if (is_enum(d, t)) return DF(d, "%s_of(%s)", t->name, code);
    return DF(d, "((%s)%s.p)", c, code);
}

/* Code of type src (an atom) used where dst is declared (generic code meets concrete code). */
static const char *conv(Dyn *d, const char *code, const IrType *src, const IrType *dst) {
    const char *a = ct(d, src), *b = ct(d, dst);
    if (IS(a, b) || ir_teq(dst, T_NONE)) return code;
    if (IS(a, "mdc_val")) return unbox(d, code, dst);
    if (IS(b, "mdc_val")) return box(d, code, src);
    if (md_ends_with(a, "*") && md_ends_with(b, "*")) return DF(d, "((%s)%s)", b, code);
    return code;
}

static DEx ce_(Dyn *d, IrNode *x);

static const char *ce(Dyn *d, IrNode *x, int prec) {
    DEx r = ce_(d, x);
    return r.p < prec ? DF(d, "(%s)", r.s) : r.s;
}

static DEx cdx(const char *s, int p) { return (DEx){s, p}; }

/* Expression x used where a dst is declared. */
static const char *cv(Dyn *d, IrNode *x, const IrType *dst, int prec) {
    const char *hooked;
    if (HOOK(d, cv) && CB(d)->hooks->cv(d, x, dst, prec, &hooked)) return hooked;
    if (IS(ct(d, x->ty), ct(d, dst)) || ir_teq(dst, T_NONE)) return ce(d, x, prec);
    return conv(d, ce(d, x, A_), x->ty, dst);
}

/* Expression x as a mdc_val. */
static const char *bx(Dyn *d, IrNode *x) {
    if (is_val(d, x->ty)) return ce(d, x, 0);
    return box(d, ce(d, x, 0), x->ty);
}

/* ------------------------------------------------------------------------------------------------ classes */

static bool poly(Dyn *d, const char *name) { return ir_is_polymorphic(d->m, name); }

static const char *mname(Dyn *d, const char *name) {
    for (size_t i = 0; i < sizeof OP_NAMES / sizeof *OP_NAMES; ++i)
        if (IS(OP_NAMES[i][0], name)) return OP_NAMES[i][1];
    if (IS(name, "new") || IS(name, "init") || lower_starts_mdc(name)) return DF(d, "%s_", name);
    return name;
}

/* C name of the method's body. */
static const char *impl(Dyn *d, const char *owner, const IrFunc *f) {
    const char *base = DF(d, "%s_%s", owner, mname(d, f->name));
    return poly(d, owner) && !f->static_ ? DF(d, "%s_impl", base) : base;
}

/* `base.base.` from an object of cls_name to a field declared in owner. */
static const char *fields_path(Dyn *d, const char *cls_name, const char *owner) {
    const char *path = "";
    for (const IrClass *c = ccls(d, cls_name); c && !IS(c->name, owner) && c->base; c = ccls(d, c->base->name))
        path = DF(d, "%sbase.", path);
    return path;
}

static const IrField *field_decl(Dyn *d, const char *owner, const char *name) {
    IrFields fs = {0};
    ir_all_fields(d->m, owner, &fs);
    const IrField *out = NULL;
    for (size_t i = 0; i < fs.count && !out; ++i)
        if (IS(fs.items[i]->name, name)) out = fs.items[i];
    md_vec_free(&fs);
    if (!out) dyn_unimplemented(d, DF(d, "field %s", name));
    return out;
}

static void ctor_order(Dyn *d, const IrClass *c, IrFields *out) {
    IrFields fs = {0};
    ir_all_fields(d->m, c->name, &fs);
    for (size_t i = 0; i < fs.count; ++i)
        if (!fs.items[i]->default_) md_vec_push(out, fs.items[i]);
    for (size_t i = 0; i < fs.count; ++i)
        if (fs.items[i]->default_) md_vec_push(out, fs.items[i]);
    md_vec_free(&fs);
}

/* The class itself (if used polymorphically) and its polymorphic bases and interfaces. */
static void poly_ancestors(Dyn *d, const IrClass *c, IrClassVec *out) {
    if (poly(d, c->name)) md_vec_push(out, (IrClass *)c);
    IrStrs anc = {0};
    ir_ancestors(d->m, c->name, &anc);
    for (size_t i = 0; i < anc.count; ++i) {
        IrClass *a = ccls(d, anc.items[i]);
        if (a && poly(d, a->name)) md_vec_push(out, a);
    }
    md_vec_free(&anc);
}

typedef MD_VEC(IrFunc *) CFuncs;

static void table_methods(const IrClass *p, CFuncs *out) {
    md_map_each(&p->methods, me) {
        IrFunc *f = me->value;
        if (!f->static_ && !IS(f->name, "__post_init__")) md_vec_push(out, f);
    }
}

/* ------------------------------------------------------------------------------------------------ evaluation order */

/* Algodown evaluates operands and arguments from left to right, once each (docs/semantics.md). C leaves the order of a
 * call's arguments, of an initializer list's items and of most operators' operands unspecified: MSVC goes right to
 * left. Where the order could show, the earlier operands are stored in temporaries first, in source order, with the
 * comma operator: `(mdc_t1 = f(1), g(mdc_t1, f(2)))`. Operands whose order cannot show are left in place, so most code
 * reads as before. */

#define FX_ACT KIT_FX_ACT

static int fx(Dyn *d, const IrNode *x) { return kit_fx(d->m, x); }
static bool fx_clash(int a, int b) { return kit_fx_clash(a, b); }

/* An operand of a C construct: its node (NULL: code the backend wrote, which does nothing), code and C type. */
typedef struct {
    const IrNode *x;
    const char *code;
    const char *type;
} COp;
typedef MD_VEC(COp) COps;

static void op_add(COps *ops, const IrNode *x, const char *code, const char *type) {
    md_vec_push(ops, ((COp){x, code, type}));
}

static const char *ops_join(Dyn *d, const COps *ops, size_t from) {
    IrStrs codes = {0};
    for (size_t i = from; i < ops->count; ++i) md_vec_push(&codes, ops->items[i].code);
    const char *s = cjoin(d, &codes, ", ");
    md_vec_free(&codes);
    return s;
}

/* Stores in a temporary each operand that must be evaluated before a later one, and replaces its code by the
 * temporary's name. Returns the assignments, in order (each `mdc_tN = code`). An operand clashing with a later one
 * is stored; the rest stay in place, evaluated after every stored one, in whatever order C picks. */
static void order_ops(Dyn *d, COps *ops, IrStrs *assigns) {
    Cb *c = CB(d);
    if (c->unordered || !c->temps_on || ops->count < 2) return;
    int *f = md_alloc(d->A, sizeof *f * ops->count);
    for (size_t i = 0; i < ops->count; ++i) f[i] = fx(d, ops->items[i].x);
    for (size_t i = 0; i + 1 < ops->count; ++i) {
        bool store = false;
        for (size_t j = i + 1; j < ops->count && !store; ++j) store = fx_clash(f[i], f[j]);
        if (!store || IS(ops->items[i].type, "void")) continue;
        const char *name = DF(d, "mdc_t%d", ++c->temp_count);
        md_vec_push(&c->temps, DF(d, "%s %s;", ops->items[i].type, name));
        md_vec_push(assigns, DF(d, "%s = %s", name, ops->items[i].code));
        ops->items[i].code = name;
    }
}

/* order_ops for an expression: the assignments as a prefix for the comma operator ("" when there are none). */
static const char *order_expr(Dyn *d, COps *ops) {
    IrStrs assigns = {0};
    order_ops(d, ops, &assigns);
    const char *pre = assigns.count ? DF(d, "%s, ", cjoin(d, &assigns, ", ")) : "";
    md_vec_free(&assigns);
    return pre;
}

/* order_ops for a statement: the assignments written as statements before it. */
static void order_stmt(Dyn *d, COps *ops) {
    IrStrs assigns = {0};
    order_ops(d, ops, &assigns);
    for (size_t i = 0; i < assigns.count; ++i) DW(d, DF(d, "%s;", assigns.items[i]));
    md_vec_free(&assigns);
}

/* r after the assignments in pre. */
static DEx seq(Dyn *d, const char *pre, DEx r) { return *pre ? (DEx){DF(d, "(%s%s)", pre, r.s), A_} : r; }

/* fn(operands) with the operands in order; frees ops. */
static DEx call_ops(Dyn *d, const char *fn, COps *ops) {
    const char *pre = order_expr(d, ops);
    DEx r = {DF(d, "%s(%s)", fn, ops_join(d, ops, 0)), A_};
    md_vec_free(ops);
    return seq(d, pre, r);
}

/* A node standing for code already written (a temporary holding x's value). */
static IrNode *raw_of(Dyn *d, const IrNode *x, const char *code) {
    IrNode *n = ir_node(d->A, IR_RAW, x->line, x->ty);
    n->code = code;
    n->prec = A_;
    return n;
}

/* Temporaries are declared at the top of the function being written: call after its `{`, and temps_end before its
 * `}` with what this returned. */
static size_t temps_begin(Dyn *d) {
    Cb *c = CB(d);
    c->temps.count = 0;
    c->temp_count = 0;
    c->temps_on = true;
    return d->w->lines.count;
}

static void temps_end(Dyn *d, size_t at) {
    Cb *c = CB(d);
    KWriter *w = d->w;
    if (c->temps.count) {
        KWriter *decls = kw_new(d->A, w->unit);
        decls->level = w->level;
        for (size_t i = 0; i < c->temps.count; ++i) kw_put(decls, c->temps.items[i]);
        size_t n = decls->lines.count, tail = w->lines.count - at;
        for (size_t i = 0; i < n; ++i) md_vec_push(&w->lines, "");
        memmove(&w->lines.items[at + n], &w->lines.items[at], tail * sizeof *w->lines.items);
        for (size_t i = 0; i < n; ++i) w->lines.items[at + i] = decls->lines.items[i];
    }
    c->temps.count = 0;
    c->temps_on = false;
}

/* ------------------------------------------------------------------------------------------------ expressions */

static const char *field_place(Dyn *d, IrNode *x) {
    const char *obj = x->obj->k == IR_NAME && IS(x->obj->kind, "self") ? "self" : ce(d, x->obj, A_);
    const char *cls_name = x->obj->ty->kind == TY_NAMED ? x->obj->ty->name : x->owner;
    return DF(d, "%s->%s%s", obj, fields_path(d, cls_name, x->owner), idn(d, x->name));
}

static const char *none_of(Dyn *d, const IrType *t) { return is_val(d, t) ? "mdc_none()" : "NULL"; }

static void args_ops(Dyn *d, const IrParams *params, const IrList *args, COps *ops) {
    for (size_t i = 0; i < params->count && i < args->count; ++i)
        op_add(ops, args->items[i], cv(d, args->items[i], params->items[i]->type, 0), ct(d, params->items[i]->type));
}

/* fn(operands) as a value of type ty, where fn returns ret; frees ops. */
static DEx call_conv(Dyn *d, const char *fn, COps *ops, const IrType *ret, const IrType *ty) {
    const char *pre = order_expr(d, ops);
    DEx r = cdx(conv(d, DF(d, "%s(%s)", fn, ops_join(d, ops, 0)), ret, ty), A_);
    md_vec_free(ops);
    return seq(d, pre, r);
}

/* Object code (an atom) of node x as a pointer to cls_name. */
static const char *obj_as(const IrNode *x, Dyn *d, const char *code, const char *cls_name) {
    if (x->ty->kind == TY_NAMED && !IS(x->ty->name, cls_name)) return DF(d, "(%s*)%s", cls_name, code);
    return code;
}

/* `left op right`, where left (node `left`) is already code with its precedence. */
static DEx binop_code(Dyn *d, const char *op, IrNode *left, const char *lcode, int lprec, IrNode *right,
                      const IrType *ty) {
    bool is_int = ir_teq(ty, T_INT);
    const char *fn = NULL;
    if (is_int && IS(op, "+")) fn = "mdc_iadd";
    else if (is_int && IS(op, "-")) fn = "mdc_isub";
    else if (is_int && IS(op, "*")) fn = "mdc_imul";
    else if (IS(op, "/")) fn = "mdc_div";
    else if (IS(op, "//")) fn = is_int ? "mdc_floordiv" : "mdc_floordiv_f";
    else if (IS(op, "%")) fn = is_int ? "mdc_mod" : "mdc_mod_f";
    else if (IS(op, "**")) fn = is_int ? "mdc_ipow" : "mdc_pow";
    else if (IS(op, "+") && ty->kind == TY_LIST) fn = "mdc_list_concat";
    else if (IS(op, "+") && ir_teq(ty, T_STR)) fn = "mdc_concat";
    else if (IS(op, "*") && ir_teq(ty, T_STR)) fn = "mdc_str_repeat";
    COps ops = {0};
    if (fn) {
        op_add(&ops, left, lcode, ct(d, left->ty));
        op_add(&ops, right, ce(d, right, 0), ct(d, right->ty));
        return call_ops(d, fn, &ops);
    }
    int p = kit_prec(op);
    op_add(&ops, left, lprec >= p ? lcode : DF(d, "(%s)", lcode), ct(d, left->ty));
    op_add(&ops, right, ce(d, right, p + 1), ct(d, right->ty));
    const char *pre = order_expr(d, &ops);
    DEx r = cdx(DF(d, "%s %s %s", ops.items[0].code, op, ops.items[1].code), p);
    md_vec_free(&ops);
    return seq(d, pre, r);
}

/* Code with precedence r.p as an atom. */
static const char *atom(Dyn *d, DEx r) { return r.p < A_ ? DF(d, "(%s)", r.s) : r.s; }

static DEx cconst(Dyn *d, IrNode *x) {
    DEx hooked;
    if (HOOK(d, cconst) && CB(d)->hooks->cconst(d, x, &hooked)) return hooked;
    switch (x->cv) {
    case CV_NONE: return cdx(none_of(d, x->ty), A_);
    case CV_BOOL: return cdx(x->b ? "true" : "false", A_);
    case CV_INT: {
        int64_t v = x->i;
        if (v == INT64_MIN) return cdx("INT64_MIN", A_);
        const char *s = v > -2147483648LL && v < 2147483648LL ? DF(d, "%lld", (long long)v)
                                                              : DF(d, "INT64_C(%lld)", (long long)v);
        return cdx(s, v < 0 ? UNARY : A_);
    }
    case CV_FLOAT: {
        double v = x->f;
        if (isnan(v)) return cdx("mdc_nan()", A_);
        if (isinf(v)) return v > 0 ? cdx("mdc_inf()", A_) : cdx("-mdc_inf()", UNARY);
        const char *r = kit_repr_float(d->A, v);
        if (!strchr(r, '.') && !strchr(r, 'e')) r = DF(d, "%s.0", r);
        return cdx(r, v < 0 || *r == '-' ? UNARY : A_);
    }
    case CV_STR: return cdx(DF(d, "mdc_s(%s)", c_string(d, x->s)), A_);
    }
    return cdx("0", A_);
}

static const char *const_str(Dyn *d, const char *s) { return DF(d, "mdc_s(%s)", c_string(d, s)); }

static DEx method_call(Dyn *d, IrNode *x) {
    IrClass *owner = NULL;
    IrFunc *f = NULL;
    ir_find_method(d->m, x->cls, x->method, &owner, &f);
    const char *name = mname(d, x->method);
    /* the object's class decides: dispatch */
    const char *fn = poly(d, x->cls) ? DF(d, "%s_%s", owner->name, name) : impl(d, owner->name, f);
    COps ops = {0};
    op_add(&ops, x->obj, ce(d, x->obj, A_), ct(d, x->obj->ty));
    args_ops(d, &f->params, &x->args, &ops);
    const char *pre = order_expr(d, &ops);
    ops.items[0].code = obj_as(x->obj, d, ops.items[0].code, owner->name);
    DEx r = cdx(conv(d, DF(d, "%s(%s)", fn, ops_join(d, &ops, 0)), f->ret, x->ty), A_);
    md_vec_free(&ops);
    return seq(d, pre, r);
}

static bool simple_t(Dyn *d, const IrType *t) {
    return ir_teq(t, T_INT) || ir_teq(t, T_FLOAT) || ir_teq(t, T_BOOL) || is_enum(d, t);
}

static DEx compare(Dyn *d, IrNode *x) {
    const IrType *lt = x->left->ty, *rt = x->right->ty;
    COps ops = {0};
    const char *pre = "", *l, *r;
    DEx out = {"", A_};
    int p = PREC_CMP;
    if (IS(x->op, "in") || IS(x->op, "not in")) {
        const char *fn = rt->kind == TY_DICT ? "mdc_dict_has" : rt->kind == TY_SET ? "mdc_set_has"
                         : ir_teq(rt, T_STR) ? "mdc_str_contains" : "mdc_list_contains";
        if (ir_teq(rt, T_STR)) op_add(&ops, x->left, ce(d, x->left, 0), ct(d, lt));
        else op_add(&ops, x->left, bx(d, x->left), "mdc_val");
        op_add(&ops, x->right, ce(d, x->right, 0), ct(d, rt));
        pre = order_expr(d, &ops);
        const char *s = DF(d, "%s(%s, %s)", fn, ops.items[1].code, ops.items[0].code);
        bool neg = IS(x->op, "not in");
        out = cdx(neg ? DF(d, "!%s", s) : s, neg ? UNARY : A_);
    } else if (simple_t(d, lt) && simple_t(d, rt)) {
        op_add(&ops, x->left, ce(d, x->left, p + 1), ct(d, lt));
        op_add(&ops, x->right, ce(d, x->right, p + 1), ct(d, rt));
        pre = order_expr(d, &ops);
        out = cdx(DF(d, "%s %s %s", ops.items[0].code, x->op, ops.items[1].code), p);
    } else if (ir_teq(lt, T_STR) && ir_teq(rt, T_STR)) {
        op_add(&ops, x->left, ce(d, x->left, 0), "mdc_str*");
        op_add(&ops, x->right, ce(d, x->right, 0), "mdc_str*");
        pre = order_expr(d, &ops);
        l = ops.items[0].code, r = ops.items[1].code;
        if (IS(x->op, "==")) out = cdx(DF(d, "mdc_str_eq(%s, %s)", l, r), A_);
        else if (IS(x->op, "!=")) out = cdx(DF(d, "!mdc_str_eq(%s, %s)", l, r), UNARY);
        else out = cdx(DF(d, "mdc_str_cmp(%s, %s) %s 0", l, r, x->op), p);
    } else if (IS(x->op, "==") || IS(x->op, "!=")) {
        op_add(&ops, x->left, bx(d, x->left), "mdc_val");
        op_add(&ops, x->right, bx(d, x->right), "mdc_val");
        pre = order_expr(d, &ops);
        const char *s = DF(d, "mdc_eq(%s, %s)", ops.items[0].code, ops.items[1].code);
        out = IS(x->op, "==") ? cdx(s, A_) : cdx(DF(d, "!%s", s), UNARY);
    } else {
        dyn_unimplemented(d, DF(d, "compare %s %s %s", lt->text, x->op, rt->text));
    }
    md_vec_free(&ops);
    return seq(d, pre, out);
}

static const char *to_str(Dyn *d, IrNode *x) {
    const IrType *t = x->ty;
    if (ir_teq(t, T_STR)) return ce(d, x, 0);
    if (ir_teq(t, T_INT)) return DF(d, "mdc_int_str(%s)", ce(d, x, 0));
    if (ir_teq(t, T_FLOAT)) return DF(d, "mdc_float_str(%s)", ce(d, x, 0));
    if (ir_teq(t, T_BOOL)) return DF(d, "mdc_bool_str(%s)", ce(d, x, 0));
    return DF(d, "mdc_to_str(%s)", bx(d, x));
}

static DEx fstring(Dyn *d, IrNode *x) {
    COps parts = {0};
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            if (*part->text) op_add(&parts, NULL, const_str(d, part->text), "mdc_str*");
        } else if (part->spec && *part->spec) {
            size_t len = strlen(part->spec);
            const char *digits = len >= 2 ? md_format(d->A, "%.*s", (int)(len - 2), part->spec + 1) : "";
            op_add(&parts, part->expr, DF(d, "mdc_fixed(%s, %s)", ce(d, part->expr, 0), digits), "mdc_str*");
        } else {
            op_add(&parts, part->expr, to_str(d, part->expr), "mdc_str*");
        }
    }
    if (!parts.count) return cdx("mdc_s(\"\")", A_);
    if (parts.count == 1) {
        DEx r = cdx(parts.items[0].code, A_);
        md_vec_free(&parts);
        return r;
    }
    return call_ops(d, "MDC_CAT", &parts);
}

/* ------------------------------------------------------------------------------------------------ lifted code */

static void lifted_params(Dyn *d, const MdMap *free_, IrStrs *params, IrStrs *args) {
    md_map_each(free_, fe) {
        const CFree *f = fe->value;
        if (IS(f->kind, "self")) {
            md_vec_push(params, DF(d, "%s self", ct(d, f->type)));
            md_vec_push(args, "self");
        } else if (IS(f->kind, "error")) {
            md_vec_push(params, DF(d, "mdc_error %s", idn(d, fe->key)));
            md_vec_push(args, idn(d, fe->key));
        } else {
            md_vec_push(params, DF(d, "%s %s", ct(d, f->type), idn(d, fe->key)));
            md_vec_push(args, idn(d, fe->key));
        }
    }
}

typedef struct {
    KWriter *w;
    MdMap volatile_;
    MD_VEC(const char *) ctx;
    const IrType *ret;
    bool in_main;
    IrStrs temps;
    int temp_count;
    bool temps_on;
} CSaved;

/* Save the state of the function being written (lifted code is written in between). */
static CSaved sub_begin(Dyn *d) {
    Cb *c = CB(d);
    CSaved s = {d->w, c->volatile_, {0}, c->ret, c->in_main, {0}, c->temp_count, c->temps_on};
    s.ctx.items = c->ctx.items;
    s.ctx.count = c->ctx.count;
    s.ctx.capacity = c->ctx.capacity;
    s.temps.items = c->temps.items;
    s.temps.count = c->temps.count;
    s.temps.capacity = c->temps.capacity;
    d->w = kw_new(d->A, d->indent_unit);
    memset(&c->volatile_, 0, sizeof c->volatile_);
    memset(&c->ctx, 0, sizeof c->ctx);
    memset(&c->temps, 0, sizeof c->temps);
    c->temps_on = false;
    c->in_main = false;
    return s;
}

static void sub_end(Dyn *d, CSaved *s) {
    Cb *c = CB(d);
    md_map_free(&c->volatile_);
    md_vec_free(&c->ctx);
    md_vec_free(&c->temps);
    c->temps.items = s->temps.items;
    c->temps.count = s->temps.count;
    c->temps.capacity = s->temps.capacity;
    c->temp_count = s->temp_count;
    c->temps_on = s->temps_on;
    d->w = s->w;
    c->volatile_ = s->volatile_;
    c->ctx.items = s->ctx.items;
    c->ctx.count = s->ctx.count;
    c->ctx.capacity = s->ctx.capacity;
    c->ret = s->ret;
    c->in_main = s->in_main;
}

static const char *writer_lines(Dyn *d, const KWriter *w) { return cjoin(d, &w->lines, "\n"); }

static const char *list_comp(Dyn *d, IrNode *x) {
    Cb *c = CB(d);
    MdMap free_ = {0};
    free_names(d, x, &free_);
    IrStrs params = {0}, args = {0};
    lifted_params(d, &free_, &params, &args);
    md_map_free(&free_);
    const char *name = DF(d, "%s_mdc_comp%d", c->scope, ++c->counter);
    const char *sig = DF(d, "static mdc_list* %s(%s)", name, params.count ? cjoin(d, &params, ", ") : "void");
    CSaved saved = sub_begin(d);
    KWriter *w = d->w;
    DW(d, DF(d, "// %s:%d: a list comprehension", d->spec, x->line));
    DW(d, DF(d, "%s {", sig));
    kw_in(w);
    size_t at = temps_begin(d);
    DW(d, "mdc_list* mdc_out = mdc_list_new();");
    const IrType *elem_t;
    if (ir_teq(x->iter->ty, T_STR)) {
        DW(d, DF(d, "mdc_list* mdc_items = mdc_str_chars(%s);", ce(d, x->iter, 0)));
        elem_t = T_STR;
    } else {
        DW(d, DF(d, "mdc_list* mdc_items = %s;", ce(d, x->iter, 0)));
        elem_t = x->iter->ty->elem;
    }
    DW(d, "for (int64_t mdc_i = 0; mdc_i < mdc_items->len; mdc_i++) {");
    kw_in(w);
    const IrType *vt = x->var_type ? x->var_type : elem_t;
    DW(d, DF(d, "%s %s = %s;", ct(d, vt), idn(d, x->var), unbox(d, "mdc_items->items[mdc_i]", vt)));
    const char *add = DF(d, "mdc_list_append(mdc_out, %s);", bx(d, x->elem));
    if (x->cond) DW(d, DF(d, "if (%s) %s", ce(d, x->cond, 0), add));
    else DW(d, add);
    kw_out(w);
    DW(d, "}");
    DW(d, "return mdc_out;");
    temps_end(d, at);
    kw_out(w);
    DW(d, "}");
    const char *text = writer_lines(d, w);
    sub_end(d, &saved);
    md_vec_push(&c->protos, DF(d, "%s;", sig));
    md_vec_push(&c->lifted, text);
    const char *call = DF(d, "%s(%s)", name, cjoin(d, &args, ", "));
    md_vec_free(&params);
    md_vec_free(&args);
    return call;
}

static const char *func_ref(Dyn *d, IrNode *x) {
    Cb *c = CB(d);
    const IrFunc *f = md_map_get(&d->m->funcs, x->ref);
    const char *name = DF(d, "%s_mdc_ref", idn(d, x->ref));
    if (!md_map_has(&c->refs, x->ref)) {
        md_map_set(&c->refs, x->ref, NULL);
        const char *sig = DF(d, "static mdc_val %s(mdc_fn* mdc_self, const mdc_val* mdc_args)", name);
        IrStrs as = {0};
        for (size_t i = 0; i < x->ty->nargs && i < f->params.count; ++i) {
            const IrType *pt = x->ty->args[i];
            md_vec_push(&as, conv(d, unbox(d, DF(d, "mdc_args[%zu]", i), pt), pt, f->params.items[i]->type));
        }
        const char *call = DF(d, "%s(%s)", idn(d, x->ref), cjoin(d, &as, ", "));
        md_vec_free(&as);
        const char *body = ir_teq(f->ret, T_NONE)
                               ? DF(d, "    %s;\n    return mdc_none();", call)
                               : DF(d, "    return %s;", box(d, conv(d, call, f->ret, x->ty->elem), x->ty->elem));
        md_vec_push(&c->protos, DF(d, "%s;", sig));
        md_vec_push(&c->lifted, DF(d, "// %s used as a value\n%s {\n%s\n}", x->ref, sig, body));
    }
    return DF(d, "mdc_fn_new(%s, 0, NULL)", name);
}

static const char *lambda_expr(Dyn *d, IrNode *x) {
    Cb *c = CB(d);
    if (x->ref) return func_ref(d, x);
    MdMap free_ = {0};
    free_names(d, x, &free_);
    const char *name = DF(d, "%s_mdc_lambda%d", c->scope, ++c->counter);
    const char *sig = DF(d, "static mdc_val %s(mdc_fn* mdc_self, const mdc_val* mdc_args)", name);
    CSaved saved = sub_begin(d);
    KWriter *w = d->w;
    DW(d, DF(d, "// %s:%d: a lambda", d->spec, x->line));
    DW(d, DF(d, "%s {", sig));
    kw_in(w);
    size_t at = temps_begin(d);
    for (size_t i = 0; i < x->params.count; ++i) {
        const IrParam *p = x->params.items[i];
        DW(d, DF(d, "%s %s = %s;", ct(d, p->type), idn(d, p->name), unbox(d, DF(d, "mdc_args[%zu]", i), p->type)));
    }
    size_t i = 0;
    md_map_each(&free_, fe) {
        const CFree *f = fe->value;
        DW(d, DF(d, "%s %s = %s;", ct(d, f->type), idn(d, fe->key), unbox(d, DF(d, "mdc_self->env[%zu]", i), f->type)));
        ++i;
    }
    if (ir_teq(x->ty->elem, T_NONE)) {
        DW(d, DF(d, "%s;", ce(d, x->lbody, 0)));
        DW(d, "return mdc_none();");
    } else {
        DW(d, DF(d, "return %s;", box(d, cv(d, x->lbody, x->ty->elem, 0), x->ty->elem)));
    }
    temps_end(d, at);
    kw_out(w);
    DW(d, "}");
    const char *text = writer_lines(d, w);
    sub_end(d, &saved);
    md_vec_push(&c->protos, DF(d, "%s;", sig));
    md_vec_push(&c->lifted, text);
    const char *out;
    if (!free_.live) {
        out = DF(d, "mdc_fn_new(%s, 0, NULL)", name);
    } else {
        IrStrs env = {0};
        md_map_each(&free_, fe) md_vec_push(&env, box(d, idn(d, fe->key), ((const CFree *)fe->value)->type));
        out = DF(d, "MDC_FN(%s, %s)", name, cjoin(d, &env, ", "));
        md_vec_free(&env);
    }
    md_map_free(&free_);
    return out;
}

/* ------------------------------------------------------------------------------------------------ built-ins */

static void e_op(Dyn *d, COps *ops, IrNode *x) { op_add(ops, x, ce(d, x, 0), ct(d, x->ty)); }
static void bx_op(Dyn *d, COps *ops, IrNode *x) { op_add(ops, x, bx(d, x), "mdc_val"); }

/* fn(first, *rest), in order. */
static DEx each_call(Dyn *d, const char *fn, IrNode *first, const IrList *rest) {
    COps ops = {0};
    if (first) e_op(d, &ops, first);
    for (size_t i = 0; i < rest->count; ++i) e_op(d, &ops, rest->items[i]);
    return call_ops(d, fn, &ops);
}

/* fn(operands) unboxed to x's type, in order; frees ops. */
static DEx unbox_call(Dyn *d, const char *fn, COps *ops, const IrType *ty) {
    const char *pre = order_expr(d, ops);
    DEx r = cdx(unbox(d, DF(d, "%s(%s)", fn, ops_join(d, ops, 0)), ty), A_);
    md_vec_free(ops);
    return seq(d, pre, r);
}

static DEx builtin(Dyn *d, IrNode *x) {
    DEx hooked;
    if (HOOK(d, builtin) && CB(d)->hooks->builtin(d, x, &hooked)) return hooked;
    const char *n = x->name;
    const IrList *a = &x->args;
    IrNode *a0 = a->count ? a->items[0] : NULL;
    COps ops = {0};
    if (IS(n, "print")) {
        if (!a->count) return cdx("mdc_print(0, NULL)", A_);
        for (size_t i = 0; i < a->count; ++i) bx_op(d, &ops, a->items[i]);
        return call_ops(d, "MDC_PRINT", &ops);
    }
    if (IS(n, "read_line")) return cdx("mdc_read_line()", A_);
    if (IS(n, "arguments")) return cdx("mdc_arguments()", A_);
    if (IS(n, "read_text") || IS(n, "file_exists")) return cdx(DF(d, "mdc_%s(%s)", n, ce(d, a0, 0)), A_);
    if (IS(n, "write_text")) return each_call(d, "mdc_write_text", NULL, a);
    if (IS(n, "len")) {
        if (ir_teq(a0->ty, T_STR)) return cdx(DF(d, "mdc_str_len(%s)", ce(d, a0, 0)), A_);
        return cdx(DF(d, "%s->len", ce(d, a0, A_)), A_);
    }
    if (IS(n, "repr")) return cdx(DF(d, "mdc_repr(%s)", bx(d, a0)), A_);
    if (IS(n, "str")) return cdx(to_str(d, a0), A_);
    if (IS(n, "int")) {
        if (ir_teq(a0->ty, T_STR)) return cdx(DF(d, "mdc_parse_int(%s)", ce(d, a0, 0)), A_);
        if (ir_teq(a0->ty, T_INT)) return cdx(ce(d, a0, 0), A_);
        return cdx(DF(d, "(int64_t)%s", ce(d, a0, A_)), UNARY);
    }
    if (IS(n, "float")) {
        if (ir_teq(a0->ty, T_STR)) return cdx(DF(d, "mdc_parse_float(%s)", ce(d, a0, 0)), A_);
        if (a0->k == IR_CONST) {
            IrNode tmp = *a0;
            tmp.cv = CV_FLOAT;
            tmp.f = a0->cv == CV_FLOAT ? a0->f : a0->cv == CV_BOOL ? (a0->b ? 1.0 : 0.0) : (double)a0->i;
            tmp.ty = T_FLOAT;
            return cconst(d, &tmp);
        }
        return cdx(DF(d, "(double)%s", ce(d, a0, A_)), UNARY);
    }
    if (IS(n, "abs")) return cdx(DF(d, "mdc_abs_%s(%s)", ir_teq(x->ty, T_INT) ? "int" : "float", ce(d, a0, 0)), A_);
    if (IS(n, "enum_name"))
        return cdx(DF(d, "mdc_s(((const mdc_member*)%s_val(%s).p)->name)", a0->ty->name, ce(d, a0, 0)), A_);
    if (IS(n, "enum_value")) return cdx(DF(d, "((int64_t)%s)", ce(d, a0, 0)), A_);
    if (IS(n, "floor") || IS(n, "ceil")) return cdx(DF(d, "((int64_t)%s(%s))", n, ce(d, a0, 0)), A_);
    if (c_in_list(MATH_FUNCS, n)) {
        DEx r = each_call(d, n, NULL, a);
        return cdx(DF(d, "mdc_math(%s)", r.s), A_);
    }
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return cdx(unbox(d, DF(d, "mdc_list_%s(%s)", n, ce(d, a0, 0)), x->ty), A_);
        const char *kind = ir_teq(x->ty, T_INT) ? "int" : ir_teq(x->ty, T_FLOAT) ? "float" : "str";
        for (size_t i = 0; i < a->count; ++i) e_op(d, &ops, a->items[i]);
        const char *pre = order_expr(d, &ops);
        const char *code = ops.items[0].code;
        for (size_t i = 1; i < ops.count; ++i) code = DF(d, "mdc_%s_%s(%s, %s)", n, kind, code, ops.items[i].code);
        md_vec_free(&ops);
        return seq(d, pre, cdx(code, A_));
    }
    if (IS(n, "parallel_sum") || IS(n, "fast_fma")) return each_call(d, DF(d, "mdc_%s", n), NULL, a);
    if (IS(n, "sum")) return cdx(DF(d, "mdc_list_sum_%s(%s)", ir_teq(x->ty, T_INT) ? "int" : "float", ce(d, a0, 0)), A_);
    if (IS(n, "set")) {
        if (a0->ty->kind == TY_SET) return cdx(DF(d, "mdc_set_copy(%s)", ce(d, a0, 0)), A_);
        return cdx(DF(d, "mdc_set_of_list(%s)", ce(d, a0, 0)), A_);
    }
    if (IS(n, "set_items")) return cdx(DF(d, "mdc_set_items(%s)", ce(d, a0, 0)), A_);
    if (IS(n, "sorted_by")) return each_call(d, "mdc_list_sorted_by", NULL, a);
    if (IS(n, "min_by") || IS(n, "max_by")) {
        /* the list and the key; the runtime takes no third argument */
        for (size_t i = 0; i < a->count && i < 2; ++i) e_op(d, &ops, a->items[i]);
        return unbox_call(d, DF(d, "mdc_list_%s", n), &ops, x->ty);
    }
    if (IS(n, "sorted")) return cdx(DF(d, "mdc_list_sorted(%s)", ce(d, a0, 0)), A_);
    if (IS(n, "round")) {
        if (a->count == 2) return each_call(d, "mdc_round_to", NULL, a);
        return cdx(DF(d, "mdc_round_int(%s)", ce(d, a0, 0)), A_);
    }
    if (IS(n, "some")) return cdx(cv(d, a0, x->ty, A_), A_);
    if (IS(n, "range")) return each_call(d, "mdc_range", NULL, a);
    dyn_unimplemented(d, n);
}

static DEx bmethod(Dyn *d, IrNode *x) {
    IrNode *o = x->obj;
    const char *n = x->name;
    const IrList *a = &x->args;
    IrNode *a0 = a->count ? a->items[0] : NULL;
    COps ops = {0};
    if (IS(n, "sort_by")) return each_call(d, "mdc_list_sort_by", o, a);
    if (IS(x->recv, "str")) {
        if (IS(n, "split") && !a->count) return cdx(DF(d, "mdc_str_split_ws(%s)", ce(d, o, 0)), A_);
        return each_call(d, DF(d, "mdc_str_%s", n), o, a);
    }
    if (IS(x->recv, "list")) {
        if (IS(n, "pop")) {
            e_op(d, &ops, o);
            if (a0) e_op(d, &ops, a0);
            return unbox_call(d, a0 ? "mdc_list_pop_at" : "mdc_list_pop", &ops, x->ty);
        }
        if (IS(n, "insert")) {
            e_op(d, &ops, o);
            e_op(d, &ops, a0);
            bx_op(d, &ops, a->items[1]);
            return call_ops(d, "mdc_list_insert", &ops);
        }
        if (IS(n, "append") || IS(n, "index") || IS(n, "count") || IS(n, "remove")) {
            e_op(d, &ops, o);
            bx_op(d, &ops, a0);
            return call_ops(d, DF(d, "mdc_list_%s", n), &ops);
        }
        return each_call(d, DF(d, "mdc_list_%s", n), o, a);
    }
    if (IS(x->recv, "set")) {
        if (IS(n, "add") || IS(n, "remove") || IS(n, "discard")) {
            e_op(d, &ops, o);
            bx_op(d, &ops, a0);
            return call_ops(d, DF(d, "mdc_set_%s", n), &ops);
        }
        return each_call(d, DF(d, "mdc_set_%s", n), o, a);
    }
    if (IS(n, "get")) {
        e_op(d, &ops, o);
        bx_op(d, &ops, a0);
        bx_op(d, &ops, a->items[1]);
        return unbox_call(d, "mdc_dict_get_or", &ops, x->ty);
    }
    if (IS(n, "pop")) {
        e_op(d, &ops, o);
        bx_op(d, &ops, a0);
        return unbox_call(d, "mdc_dict_pop", &ops, x->ty);
    }
    return each_call(d, DF(d, "mdc_dict_%s", n), o, a);
}

static DEx ce_(Dyn *d, IrNode *x) {
    if (HOOK(d, rewrite)) x = CB(d)->hooks->rewrite(d, x);
    switch (x->k) {
    case IR_RAW: return cdx(x->code, A_);
    case IR_CONST: return cconst(d, x);
    case IR_NAME: return cdx(IS(x->kind, "self") ? "self" : idn(d, x->id), A_);
    case IR_FIELDGET: {
        const IrField *f = field_decl(d, x->owner, x->name);
        return cdx(conv(d, field_place(d, x), f->type, x->ty), A_);
    }
    case IR_ENUMMEMBER: return cdx(DF(d, "%s_%s", x->enum_, x->member), A_);
    case IR_NEW: {
        const IrClass *c = ccls(d, x->cls);
        IrFields order = {0};
        ctor_order(d, c, &order);
        COps ops = {0};
        for (size_t i = 0; i < order.count && i < x->args.count; ++i)
            op_add(&ops, x->args.items[i], cv(d, x->args.items[i], order.items[i]->type, 0), ct(d, order.items[i]->type));
        for (size_t i = x->args.count; i < order.count; ++i)     /* fields left out: defaults */
            op_add(&ops, NULL, cv(d, order.items[i]->default_, order.items[i]->type, 0), ct(d, order.items[i]->type));
        md_vec_free(&order);
        return call_ops(d, DF(d, "%s_new", x->cls), &ops);
    }
    case IR_CALL: {
        const IrFunc *f = md_map_get(&d->m->funcs, x->func);
        COps ops = {0};
        args_ops(d, &f->params, &x->args, &ops);
        return call_conv(d, idn(d, x->func), &ops, f->ret, x->ty);
    }
    case IR_METHODCALL: return method_call(d, x);
    case IR_STATICCALL: {
        IrClass *owner = NULL;
        IrFunc *f = NULL;
        ir_find_method(d->m, x->cls, x->method, &owner, &f);
        COps ops = {0};
        args_ops(d, &f->params, &x->args, &ops);
        return call_conv(d, DF(d, "%s_%s", owner->name, mname(d, x->method)), &ops, f->ret, x->ty);
    }
    case IR_SUPERCALL: {
        IrClass *owner = NULL;
        IrFunc *f = NULL;
        ir_find_method(d->m, x->base, x->method, &owner, &f);
        COps ops = {0};
        op_add(&ops, NULL, DF(d, "(%s*)self", owner->name), DF(d, "%s*", owner->name));
        args_ops(d, &f->params, &x->args, &ops);
        return call_conv(d, impl(d, owner->name, f), &ops, f->ret, x->ty);
    }
    case IR_BUILTIN: return builtin(d, x);
    case IR_BUILTINMETHOD: return bmethod(d, x);
    case IR_BINOP: {
        bool arith = (IS(x->op, "+") || IS(x->op, "-") || IS(x->op, "*")) &&
                     ir_teq(x->ty, T_FLOAT);
        if (!arith) return binop_code(d, x->op, x->left, ce(d, x->left, A_), A_, x->right, x->ty);
        int p = kit_prec(x->op);
        COps ops = {0};
        op_add(&ops, x->left, ce(d, x->left, p), ct(d, x->left->ty));
        op_add(&ops, x->right, ce(d, x->right, p + 1), ct(d, x->right->ty));
        const char *pre = order_expr(d, &ops);
        DEx r = cdx(DF(d, "%s %s %s", ops.items[0].code, x->op, ops.items[1].code), p);
        md_vec_free(&ops);
        return seq(d, pre, r);
    }
    case IR_COMPARE: return compare(d, x);
    case IR_BOOLOP: {
        int p = kit_prec(x->op);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->values.count; ++i) md_vec_push(&parts, ce(d, x->values.items[i], p + 1));
        DEx r = cdx(cjoin(d, &parts, IS(x->op, "and") ? " && " : " || "), p);
        md_vec_free(&parts);
        return r;
    }
    case IR_NOT: return cdx(DF(d, "!%s", ce(d, x->operand, A_)), UNARY);
    case IR_NEG:
        if (ir_teq(x->ty, T_INT)) return cdx(DF(d, "mdc_isub(0, %s)", ce(d, x->operand, 0)), A_);
        return cdx(DF(d, "-%s", ce(d, x->operand, A_)), UNARY);
    case IR_IFEXP: {
        const char *c = ce(d, x->cond, 1), *a = cv(d, x->then_x, x->ty, 1);
        return cdx(DF(d, "%s ? %s : %s", c, a, cv(d, x->else_x, x->ty, 0)), 0);
    }
    case IR_INDEX: {
        COps ops = {0};
        e_op(d, &ops, x->obj);
        if (IS(x->recv, "dict")) {
            bx_op(d, &ops, x->index);
            return unbox_call(d, "mdc_dict_get", &ops, x->ty);
        }
        e_op(d, &ops, x->index);
        if (IS(x->recv, "str")) return call_ops(d, "mdc_str_at", &ops);
        return unbox_call(d, "mdc_list_get", &ops, x->ty);
    }
    case IR_SLICE: {
        COps ops = {0};
        e_op(d, &ops, x->obj);
        if (x->lo) e_op(d, &ops, x->lo);
        else op_add(&ops, NULL, "0", "int64_t");
        if (x->hi) e_op(d, &ops, x->hi);
        else op_add(&ops, NULL, "MDC_END", "int64_t");
        return call_ops(d, IS(x->recv, "str") ? "mdc_str_slice" : "mdc_list_slice", &ops);
    }
    case IR_LISTLIT:
    case IR_SETLIT: {
        bool list = x->k == IR_LISTLIT;
        if (!x->elems.count) return cdx(list ? "mdc_list_new()" : "mdc_set_new()", A_);
        COps ops = {0};
        for (size_t i = 0; i < x->elems.count; ++i) bx_op(d, &ops, x->elems.items[i]);
        return call_ops(d, list ? "MDC_LIST" : "MDC_SET", &ops);
    }
    case IR_DICTLIT: {
        if (!x->keys.count) return cdx("mdc_dict_new()", A_);
        COps ops = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            bx_op(d, &ops, x->keys.items[i]);
            bx_op(d, &ops, x->values.items[i]);
        }
        return call_ops(d, "MDC_DICT", &ops);
    }
    case IR_FSTRING: return fstring(d, x);
    case IR_ISNONE:
        if (is_val(d, x->operand->ty))
            return cdx(DF(d, "%s.tag %s MDC_NONE", ce(d, x->operand, A_), x->negate ? "!=" : "=="), PREC_CMP);
        return cdx(DF(d, "%s %s NULL", ce(d, x->operand, PREC_CMP + 1), x->negate ? "!=" : "=="), PREC_CMP);
    case IR_UNWRAP:
    case IR_UPCAST: return cdx(conv(d, ce(d, x->operand, A_), x->operand->ty, x->ty), A_);
    case IR_LISTCOMP: return cdx(list_comp(d, x), A_);
    case IR_LAMBDA: return cdx(lambda_expr(d, x), A_);
    case IR_CALLVALUE: {
        COps ops = {0};
        e_op(d, &ops, x->callee);
        for (size_t i = 0; i < x->args.count; ++i) bx_op(d, &ops, x->args.items[i]);
        const char *fn = DF(d, "mdc_call%zu", x->args.count);
        if (ir_teq(x->ty, T_NONE)) return call_ops(d, fn, &ops);
        return unbox_call(d, fn, &ops, x->ty);
    }
    case IR_ERRORMESSAGE: return cdx(DF(d, "%s.message", idn(d, x->var)), A_);
    case IR_COPYOF: {
        const char *kind = x->ty->kind == TY_LIST ? "list" : x->ty->kind == TY_DICT ? "dict" : "set";
        bool deep = !IS(kind, "set") && ir_is_collection(IS(kind, "list") ? x->ty->elem : x->ty->value);
        return cdx(DF(d, "mdc_%s_%s(%s)", kind, deep ? "deepcopy" : "copy", ce(d, x->operand, 0)), A_);
    }
    default: break;
    }
    dyn_unimplemented(d, "expression");
}

/* ------------------------------------------------------------------------------------------------ statements */

static void cblock(Dyn *d, const IrList *stmts);

static const char *tmp(Dyn *d, const char *base) { return DF(d, "mdc_%s%d", base, ++CB(d)->counter); }

static void loop_body(Dyn *d, const IrList *body) {
    Cb *c = CB(d);
    md_vec_push(&c->ctx, NULL);
    kw_in(d->w);
    cblock(d, body);
    kw_out(d->w);
    c->ctx.count--;
}

/* x, or a temporary holding its value (assigned in a statement written now) when evaluating it before operands that
 * do `later` (FX_* flags), or evaluating it twice (`twice`), could show. */
static IrNode *held(Dyn *d, IrNode *x, int later, bool twice) {
    Cb *c = CB(d);
    int f = fx(d, x);
    if (c->unordered || !c->temps_on || !(fx_clash(f, later) || (twice && (f & FX_ACT)))) return x;
    const char *name = DF(d, "mdc_t%d", ++c->temp_count);
    md_vec_push(&c->temps, DF(d, "%s %s;", ct(d, x->ty), name));
    DW(d, DF(d, "%s = %s;", name, ce(d, x, 0)));
    return raw_of(d, x, name);
}

static IrNode *c_copy(Dyn *d, const IrNode *x) {
    IrNode *n = md_alloc(d->A, sizeof *n);
    *n = *x;
    return n;
}

/* `target = value`: the target's object and index are evaluated before the value, left to right. */
static void cassign(Dyn *d, IrNode *target, IrNode *value) {
    if (target->k == IR_INDEX) {
        COps ops = {0};
        e_op(d, &ops, target->obj);
        bool dict = IS(target->recv, "dict");
        if (dict) bx_op(d, &ops, target->index);
        else e_op(d, &ops, target->index);
        bx_op(d, &ops, value);
        order_stmt(d, &ops);
        DW(d, DF(d, "mdc_%s_set(%s);", dict ? "dict" : "list", ops_join(d, &ops, 0)));
        md_vec_free(&ops);
    } else if (target->k == IR_FIELDGET) {
        const IrField *f = field_decl(d, target->owner, target->name);
        target = c_copy(d, target);
        target->obj = held(d, target->obj, fx(d, value), false);
        const char *place = field_place(d, target);
        DW(d, DF(d, "%s = %s;", place, cv(d, value, f->type, 0)));
    } else {
        const char *place = ce(d, target, 0);
        DW(d, DF(d, "%s = %s;", place, cv(d, value, target->ty, 0)));
    }
}

/* `target op= value`: the target's object and index are evaluated once, then the target's value, then the value. */
static void aug_assign(Dyn *d, IrNode *s) {
    if (HOOK(d, aug_assign)) s = CB(d)->hooks->aug_assign(d, s);
    IrNode *t = s->target;
    if (t->k == IR_INDEX) {
        t = c_copy(d, t);
        t->obj = held(d, t->obj, fx(d, t->index) | fx(d, s->value), true);
        t->index = held(d, t->index, fx(d, s->value), true);
        const char *nv = binop_code(d, s->op, t, ce(d, t, A_), A_, s->value, t->ty).s;
        const char *o = ce(d, t->obj, 0);
        if (IS(t->recv, "dict")) {
            const char *k = bx(d, t->index);
            DW(d, DF(d, "mdc_dict_set(%s, %s, %s);", o, k, box(d, nv, t->ty)));
        } else {
            const char *i = ce(d, t->index, 0);
            DW(d, DF(d, "mdc_list_set(%s, %s, %s);", o, i, box(d, nv, t->ty)));
        }
        return;
    }
    if (t->k == IR_FIELDGET) {
        t = c_copy(d, t);
        t->obj = held(d, t->obj, fx(d, s->value), true);
    }
    const char *place = t->k == IR_FIELDGET ? field_place(d, t) : ce(d, t, 0);
    if (t->k == IR_FIELDGET) {
        const IrField *f = field_decl(d, t->owner, t->name);
        if (!IS(ct(d, f->type), ct(d, t->ty))) {
            const char *cur = ce(d, t, A_);
            DEx nv = binop_code(d, s->op, t, cur, A_, s->value, t->ty);
            DW(d, DF(d, "%s = %s;", place, conv(d, atom(d, nv), t->ty, f->type)));
            return;
        }
    }
    /* `place op= value` leaves the order of reading place and evaluating value open */
    bool open_order = !CB(d)->unordered && fx_clash(fx(d, t), fx(d, s->value));
    bool num = ir_teq(t->ty, T_FLOAT);
    if (num && !open_order && (IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*")))
        DW(d, DF(d, "%s %s= %s;", place, s->op, ce(d, s->value, 0)));
    else if (IS(s->op, "+") && t->ty->kind == TY_LIST) {
        COps ops = {0};
        op_add(&ops, t, place, ct(d, t->ty));
        e_op(d, &ops, s->value);
        order_stmt(d, &ops);
        DW(d, DF(d, "mdc_list_extend(%s);", ops_join(d, &ops, 0)));
        md_vec_free(&ops);
    } else
        DW(d, DF(d, "%s = %s;", place, binop_code(d, s->op, t, place, A_, s->value, t->ty).s));
}

static void for_range(Dyn *d, IrNode *s) {
    /* Python evaluates the bounds once, in order. A new value given to the variable in the body lasts until the next
     * step, which takes the range's next value: then the loop counts in a hidden variable and copies it into the
     * variable at the top of the body. A step known only at run time goes through mdc_range, which stops on a zero
     * step and at the end of int64. A constant step that could pass the end of int64 is guarded. Shader text has
     * neither check, so it keeps the plain loop. */
    bool listed = !s->has_step_const && !CB(d)->unordered;
    bool guard = kit_range_wraps(s) && !CB(d)->unordered;
    bool hidden = kit_range_hidden(s) && !listed;
    const char *v = hidden ? tmp(d, "k") : idn(d, s->var);
    int64_t k = s->step_const;
    if (listed) {
        const char *it = tmp(d, "it"), *i = tmp(d, "i");
        COps ops = {0};
        op_add(&ops, s->start, ce(d, s->start, 0), "int64_t");
        op_add(&ops, s->stop, ce(d, s->stop, 0), "int64_t");
        op_add(&ops, s->step, s->has_step_const ? DF(d, "%lld", (long long)k) : ce(d, s->step, 0), "int64_t");
        const char *call = call_ops(d, "mdc_range", &ops).s;
        DW(d, DF(d, "mdc_list* %s = %s;", it, call));
        DW(d, DF(d, "for (int64_t %s = 0; %s < %s->len; %s++) {", i, i, it, i));
        DW(d, DF(d, "    int64_t %s = %s->items[%s].i;", v, it, i));
        loop_body(d, &s->body);
        DW(d, "}");
        return;
    }
    const char *start = ce(d, s->start, 0), *stop = ce(d, s->stop, 0);
    const char *extra = "";
    if (kit_range_stores(s, s->stop)) {
        const char *lim = tmp(d, "stop");
        extra = DF(d, ", %s = %s", lim, stop);
        stop = lim;
    }
    if (s->has_step_const && k > 0) {
        const char *inc = k == 1 ? DF(d, "%s++", v) : DF(d, "%s += %lld", v, (long long)k);
        if (guard) inc = DF(d, "%s = %s > INT64_MAX - %lld ? %s : %s + %lld", v, v, (long long)k, stop, v, (long long)k);
        DW(d, DF(d, "for (int64_t %s = %s%s; %s < %s; %s) {", v, start, extra, v, stop, inc));
    } else if (s->has_step_const) {
        unsigned long long m = 0ULL - (unsigned long long)k;
        const char *inc = k == -1 ? DF(d, "%s--", v) : DF(d, "%s -= %llu", v, m);
        if (guard) inc = DF(d, "%s = %s < INT64_MIN + %llu ? %s : %s - %llu", v, v, m, stop, v, m);
        DW(d, DF(d, "for (int64_t %s = %s%s; %s > %s; %s) {", v, start, extra, v, stop, inc));
    } else {                             /* shader text: no faults */
        const char *step = tmp(d, "step");
        DW(d, DF(d, "for (int64_t %s = %s%s, %s = %s; %s > 0 ? %s < %s : %s > %s; %s += %s) {", v, start, extra, step,
                 ce(d, s->step, 0), step, v, stop, v, stop, v, step));
    }
    if (hidden) DW(d, DF(d, "    %s = %s;", cdecl_(d, T_INT, s->var), v));
    loop_body(d, &s->body);
    DW(d, "}");
}

static void for_each(Dyn *d, IrNode *s) {
    const IrType *it_t = s->iter->ty;
    const char *src, *kind;
    if (IS(s->kind, "str")) {
        src = DF(d, "mdc_str_chars(%s)", ce(d, s->iter, 0));
        kind = "list";
        it_t = ir_list_t(T_STR);
    } else {
        src = ce(d, s->iter, A_);
        kind = s->kind;
    }
    const char *it;
    if ((s->iter->k == IR_NAME || s->iter->k == IR_FIELDGET) && !IS(s->kind, "str")) {
        it = src;
    } else {
        it = tmp(d, "it");
        bool dict = IS(kind, "keys") || IS(kind, "values") || IS(kind, "items");
        DW(d, DF(d, "%s %s = %s;", dict ? "mdc_dict*" : "mdc_list*", it, src));
    }
    const char *i = tmp(d, "i");
    const IrType *types[2] = {NULL, NULL};
    if (s->var_types.count) {
        types[0] = s->var_types.items[0];
        if (s->var_types.count > 1) types[1] = s->var_types.items[1];
    } else if (it_t->kind == TY_LIST) {
        types[0] = it_t->elem;
    }
    DW(d, DF(d, "for (int64_t %s = 0; %s < %s->len; %s++) {", i, i, it, i));
    kw_in(d->w);
    const char *v0 = s->vars.items[0];
    if (IS(kind, "list")) {
        DW(d, DF(d, "%s = %s;", cdecl_(d, types[0], v0), unbox(d, DF(d, "%s->items[%s]", it, i), types[0])));
    } else if (IS(kind, "keys")) {
        DW(d, DF(d, "%s = %s;", cdecl_(d, types[0], v0), unbox(d, DF(d, "%s->keys[%s]", it, i), types[0])));
    } else if (IS(kind, "values")) {
        DW(d, DF(d, "%s = %s;", cdecl_(d, types[0], v0), unbox(d, DF(d, "%s->values[%s]", it, i), types[0])));
    } else {
        DW(d, DF(d, "%s = %s;", cdecl_(d, types[0], v0), unbox(d, DF(d, "%s->keys[%s]", it, i), types[0])));
        DW(d, DF(d, "%s = %s;", cdecl_(d, types[1], s->vars.items[1]), unbox(d, DF(d, "%s->values[%s]", it, i), types[1])));
    }
    kw_out(d->w);
    loop_body(d, &s->body);
    DW(d, "}");
}

static void try_stmt(Dyn *d, IrNode *s) {
    Cb *c = CB(d);
    const char *t = tmp(d, "try");
    DW(d, DF(d, "mdc_try %s;", t));
    DW(d, DF(d, "mdc_try_push(&%s);", t));
    DW(d, DF(d, "if (setjmp(%s.jump) == 0) {", t));
    md_vec_push(&c->ctx, t);
    kw_in(d->w);
    cblock(d, &s->body);
    const IrNode *last = s->body.count ? s->body.items[s->body.count - 1] : NULL;
    if (!(last && (last->k == IR_RAISE || last->k == IR_BREAK || last->k == IR_CONTINUE)))
        DW(d, DF(d, "mdc_try_pop(&%s);", t));
    kw_out(d->w);
    c->ctx.count--;
    DW(d, "} else {");
    kw_in(d->w);
    if (s->var && *s->var) DW(d, DF(d, "mdc_error %s = %s.error;", idn(d, s->var), t));
    cblock(d, &s->handler);
    kw_out(d->w);
    DW(d, "}");
}

static void cmatch(Dyn *d, IrNode *s) {
    if (kit_match_breaks(s)) {           /* `break` must leave the loop, not a switch */
        IrList lowered = {0};
        kit_lower_match(d->A, s, &lowered);
        cblock(d, &lowered);
        md_vec_free(&lowered);
        return;
    }
    const char *subj = ce(d, s->subject, 0);
    DW(d, DF(d, "switch (%s) {", subj));
    for (size_t i = 0; i < s->cases.count; ++i) {
        const IrList *body = s->cases.items[i].body;
        bool seen = false;
        for (size_t j = 0; j < i && !seen; ++j) seen = s->cases.items[j].body == body;
        if (seen) continue;
        for (size_t j = i; j < s->cases.count; ++j) {
            if (s->cases.items[j].body != body) continue;
            const char *n = s->cases.items[j].name;
            DW(d, n ? DF(d, "case %s_%s:", s->enum_, n) : "default:");
        }
        DW(d, "{");
        kw_in(d->w);
        cblock(d, body);
        const IrNode *last = body->count ? body->items[body->count - 1] : NULL;
        if (!(last && (last->k == IR_RETURN || last->k == IR_RAISE))) DW(d, "break;");
        kw_out(d->w);
        DW(d, "}");
    }
    DW(d, "}");
}

static void cstmt(Dyn *d, IrNode *s) {
    kw_source(d->w, "//", d->spec, s->line);
    Cb *c = CB(d);
    switch (s->k) {
    case IR_VARDECL: {
        const char *decl = cdecl_(d, s->vtype, s->name);
        DW(d, DF(d, "%s = %s;", decl, cv(d, s->value, s->vtype, 0)));
        break;
    }
    case IR_ASSIGN: cassign(d, s->target, s->value); break;
    case IR_AUGASSIGN: aug_assign(d, s); break;
    case IR_EXPRSTMT: DW(d, DF(d, "%s;", ce(d, s->expr, 0))); break;
    case IR_IF: {
        DW(d, DF(d, "if (%s) {", ce(d, s->cond, 0)));
        kw_in(d->w);
        cblock(d, &s->then);
        kw_out(d->w);
        const IrList *rest = &s->orelse;
        while (rest->count == 1 && rest->items[0]->k == IR_IF) {
            kw_source(d->w, "//", d->spec, rest->items[0]->line);
            DW(d, DF(d, "} else if (%s) {", ce(d, rest->items[0]->cond, 0)));
            kw_in(d->w);
            cblock(d, &rest->items[0]->then);
            kw_out(d->w);
            rest = &rest->items[0]->orelse;
        }
        if (rest->count) {
            DW(d, "} else {");
            kw_in(d->w);
            cblock(d, rest);
            kw_out(d->w);
        }
        DW(d, "}");
        break;
    }
    case IR_WHILE: {
        bool forever = s->cond->k == IR_CONST && s->cond->cv == CV_BOOL && s->cond->b;
        DW(d, forever ? "for (;;) {" : DF(d, "while (%s) {", ce(d, s->cond, 0)));
        loop_body(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_FORRANGE: for_range(d, s); break;
    case IR_FOREACH: for_each(d, s); break;
    case IR_BREAK:
    case IR_CONTINUE:
        for (size_t i = c->ctx.count; i-- > 0;) {
            if (!c->ctx.items[i]) break;
            DW(d, DF(d, "mdc_try_pop(&%s);", c->ctx.items[i]));
        }
        DW(d, s->k == IR_BREAK ? "break;" : "continue;");
        break;
    case IR_RETURN:
        if (c->in_main) DW(d, "return 0;");
        else if (!s->value) DW(d, "return;");
        else DW(d, DF(d, "return %s;", cv(d, s->value, c->ret, 0)));
        break;
    case IR_ASSERT: {
        const char *msg = s->msg ? ce(d, s->msg, 0) : "NULL";
        DW(d, DF(d, "if (!%s) mdc_assert_failed(%s);", ce(d, s->cond, A_), msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "mdc_raise(%s);", ce(d, s->msg, 0))); break;
    case IR_TRY: try_stmt(d, s); break;
    case IR_MATCH: cmatch(d, s); break;
    default: dyn_unimplemented(d, "statement");
    }
}

static void cblock(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    for (size_t i = 0; i < flat.count; ++i) cstmt(d, flat.items[i]);
    md_vec_free(&flat);
}

/* ------------------------------------------------------------------------------------------------ functions */

static void begin_fn(Dyn *d, const IrList *body, const IrType *ret, const char *scope) {
    Cb *c = CB(d);
    c->scope = scope;
    set_volatile(d, body);
    c->ctx.count = 0;
    c->ret = ret;
    c->in_main = false;
    c->counter = 0;
}

static void comment(Dyn *d, const IrFunc *f) {
    if (f->doc) {
        IrStrs lines = {0};
        kit_splitlines(d->A, f->doc, &lines);
        for (size_t i = 0; i < lines.count; ++i) DW(d, DF(d, "// %s", lines.items[i]));
        md_vec_free(&lines);
    }
    if (f->line) DW(d, DF(d, "// %s:%d", d->spec, f->line));
}

static const char *params_of(Dyn *d, const IrFunc *f, const char *self_param) {
    IrStrs ps = {0};
    if (self_param) md_vec_push(&ps, self_param);
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&ps, cdecl_(d, f->params.items[i]->type, f->params.items[i]->name));
    const char *s = ps.count ? cjoin(d, &ps, ", ") : "void";
    md_vec_free(&ps);
    return s;
}

/* A native definition in another translation unit needs external linkage.
 * Fenced definitions and header-only helpers can still be static. */
static bool c_separate_definition(const IrModule *m, const IrFunc *f) {
    const IrNative *native = f->native ? md_map_get(&m->natives, f->native) : NULL;
    if (!native || md_map_has(&native->code, "c")) return false;
    const IrLineTexts *files = md_map_get(&native->files, "c");
    for (size_t i = 0; files && i < files->count; ++i) {
        const char *ext = strrchr(files->items[i].text, '.');
        if (ext && !strcmp(ext, ".c")) return true;
    }
    return false;
}

static const char *func_sig(Dyn *d, const IrFunc *f) {
    if (HOOK(d, func_sig)) {
        const char *sig = CB(d)->hooks->func_sig(d, f);
        if (sig) return sig;
    }
    set_volatile(d, &f->body);
    const char *sig = DF(d, "%s%s %s(%s)", c_separate_definition(d->m, f) ? "" : "static ",
                         ct(d, f->ret), idn(d, f->name), params_of(d, f, NULL));
    set_volatile(d, NULL);
    return sig;
}

static void function(Dyn *d, const IrFunc *f) {
    if (HOOK(d, skip_function) && CB(d)->hooks->skip_function(f)) return;
    const char *sig = func_sig(d, f);
    begin_fn(d, &f->body, f->ret, idn(d, f->name));
    comment(d, f);
    DW(d, DF(d, "%s {", sig));
    kw_in(d->w);
    size_t at = temps_begin(d);
    if (f->kernel) {
        const char *x = idn(d, f->params.items[0]->name);
        DW(d, DF(d, "if (%s >= %s && %s <= %s) return %s(%s);", x, f->kernel->lower,
                 x, f->kernel->upper, f->kernel->name, x));
    }
    cblock(d, &f->body);
    temps_end(d, at);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    set_volatile(d, NULL);
}

static const char *method_sig(Dyn *d, const IrClass *c, const IrFunc *f) {
    const char *self = f->static_ ? NULL : DF(d, "%s* self", c->name);
    return DF(d, "static %s %s(%s)", ct(d, f->ret), impl(d, c->name, f), params_of(d, f, self));
}

static void method(Dyn *d, const IrClass *c, const IrFunc *f) {
    begin_fn(d, &f->body, f->ret, DF(d, "%s_%s", c->name, mname(d, f->name)));
    comment(d, f);
    DW(d, DF(d, "%s {", method_sig(d, c, f)));
    kw_in(d->w);
    size_t at = temps_begin(d);
    cblock(d, &f->body);
    temps_end(d, at);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    set_volatile(d, NULL);
}

static const char *dispatcher_sig(Dyn *d, const IrClass *c, const IrFunc *f) {
    IrStrs ps = {0};
    md_vec_push(&ps, DF(d, "%s* self", c->name));
    for (size_t i = 0; i < f->params.count; ++i)
        md_vec_push(&ps, DF(d, "%s %s", ct(d, f->params.items[i]->type), idn(d, f->params.items[i]->name)));
    const char *s = DF(d, "static %s %s_%s(%s)", ct(d, f->ret), c->name, mname(d, f->name), cjoin(d, &ps, ", "));
    md_vec_free(&ps);
    return s;
}

static void dispatcher(Dyn *d, const IrClass *c, const IrFunc *f) {
    IrStrs as = {0};
    md_vec_push(&as, "self");
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&as, idn(d, f->params.items[i]->name));
    const char *call = DF(d, "((const %s_mdc_methods*)mdc_methods(self, &%s_mdc_iface))->%s(%s)", c->name, c->name,
                          mname(d, f->name), cjoin(d, &as, ", "));
    md_vec_free(&as);
    DW(d, DF(d, "// %s.%s: runs the method of the object's own class", c->name, f->name));
    DW(d, DF(d, "%s {", dispatcher_sig(d, c, f)));
    DW(d, DF(d, "    %s%s;", ir_teq(f->ret, T_NONE) ? "" : "return ", call));
    DW(d, "}");
    kw_empty(d->w);
}

static const char *thunk_name(Dyn *d, const IrClass *c, const IrClass *p, const IrFunc *f) {
    return DF(d, "%s_mdc_%s_%s", c->name, p->name, mname(d, f->name));
}

static const char *thunk_sig(Dyn *d, const IrClass *c, const IrClass *p, const IrFunc *f) {
    IrStrs ps = {0};
    md_vec_push(&ps, "void* self");
    for (size_t i = 0; i < f->params.count; ++i)
        md_vec_push(&ps, DF(d, "%s %s", ct(d, f->params.items[i]->type), idn(d, f->params.items[i]->name)));
    const char *s = DF(d, "static %s %s(%s)", ct(d, f->ret), thunk_name(d, c, p, f), cjoin(d, &ps, ", "));
    md_vec_free(&ps);
    return s;
}

/* The entry in c's method table for p's method f: calls c's implementation. */
static void thunk(Dyn *d, const IrClass *c, const IrClass *p, const IrFunc *f) {
    IrClass *owner = NULL;
    IrFunc *im = NULL;
    ir_find_method(d->m, c->name, f->name, &owner, &im);
    if (ir_is_interface(owner)) dyn_unimplemented(d, DF(d, "%s doesn't implement %s", c->name, f->name));
    IrStrs as = {0};
    md_vec_push(&as, DF(d, "(%s*)self", owner->name));
    for (size_t i = 0; i < f->params.count && i < im->params.count; ++i)
        md_vec_push(&as, conv(d, idn(d, f->params.items[i]->name), f->params.items[i]->type, im->params.items[i]->type));
    const char *call = DF(d, "%s(%s)", impl(d, owner->name, im), cjoin(d, &as, ", "));
    md_vec_free(&as);
    DW(d, DF(d, "%s {", thunk_sig(d, c, p, f)));
    if (ir_teq(f->ret, T_NONE)) DW(d, DF(d, "    %s;", call));
    else DW(d, DF(d, "    return %s;", conv(d, call, im->ret, f->ret)));
    DW(d, "}");
    kw_empty(d->w);
}

static bool eq_needed(Dyn *d, const IrClass *c) {
    return ir_is_record(c) || ir_find_method(d->m, c->name, "__eq__", NULL, NULL);
}

static const char *owner_of(Dyn *d, const IrClass *c, const IrField *f) {
    for (const IrClass *cur = c; cur; cur = cur->base ? ccls(d, cur->base->name) : NULL)
        for (size_t i = 0; i < cur->fields.count; ++i)
            if (cur->fields.items[i] == f) return cur->name;
    return c->name;
}

static void descriptor(Dyn *d, const IrClass *c) {
    KWriter *saved = d->w;
    d->w = CB(d)->top;
    IrStrs tables = {0};
    IrClassVec ps = {0};
    poly_ancestors(d, c, &ps);
    for (size_t i = 0; i < ps.count; ++i) {
        const IrClass *p = ps.items[i];
        CFuncs fs = {0};
        table_methods(p, &fs);
        if (fs.count) {
            IrStrs names = {0};
            for (size_t j = 0; j < fs.count; ++j) md_vec_push(&names, thunk_name(d, c, p, fs.items[j]));
            DW(d, DF(d, "static const %s_mdc_methods %s_mdc_as_%s = {%s};", p->name, c->name, p->name,
                     cjoin(d, &names, ", ")));
            md_vec_free(&names);
            md_vec_push(&tables, DF(d, "{&%s_mdc_iface, &%s_mdc_as_%s}", p->name, c->name, p->name));
        } else {
            md_vec_push(&tables, DF(d, "{&%s_mdc_iface, NULL}", p->name));
        }
        md_vec_free(&fs);
    }
    md_vec_free(&ps);
    if (tables.count) DW(d, DF(d, "static const mdc_table %s_mdc_tables[] = {%s};", c->name, cjoin(d, &tables, ", ")));
    const char *eq = eq_needed(d, c) ? DF(d, "%s_mdc_eq", c->name) : "NULL";
    const char *tab = tables.count ? DF(d, "%zu, %s_mdc_tables", tables.count, c->name) : "0, NULL";
    DW(d, DF(d, "static const mdc_class %s_mdc_class = {\"%s\", %s_mdc_str, %s, %s};", c->name, c->name, c->name, eq,
             tab));
    kw_empty(d->w);
    md_vec_free(&tables);
    d->w = saved;
}

static void str_fn(Dyn *d, const IrClass *c) {
    IrClass *owner = NULL;
    IrFunc *f = NULL;
    bool found = ir_find_method(d->m, c->name, "__str__", &owner, &f);
    DW(d, DF(d, "static mdc_str* %s_mdc_str(void* self) {", c->name));
    if (found && !f->abstract) {
        DW(d, DF(d, "    return %s((%s*)self);", impl(d, owner->name, f), owner->name));
    } else {
        IrFields fields = {0};
        ir_all_fields(d->m, c->name, &fields);
        if (fields.count) {
            DW(d, DF(d, "    %s* o = self;", c->name));
            IrStrs names = {0}, vals = {0};
            for (size_t i = 0; i < fields.count; ++i) {
                const IrField *fd = fields.items[i];
                md_vec_push(&names, DF(d, "\"%s\"", fd->name));
                md_vec_push(&vals, box(d, DF(d, "o->%s%s", fields_path(d, c->name, owner_of(d, c, fd)), idn(d, fd->name)),
                                       fd->type));
            }
            DW(d, DF(d, "    return mdc_obj_repr(\"%s\", %zu, (const char*[]){%s}, (mdc_val[]){%s});", c->name,
                     fields.count, cjoin(d, &names, ", "), cjoin(d, &vals, ", ")));
            md_vec_free(&names);
            md_vec_free(&vals);
        } else {
            DW(d, DF(d, "    return mdc_obj_repr(\"%s\", 0, NULL, NULL);", c->name));
        }
        md_vec_free(&fields);
    }
    DW(d, "}");
    kw_empty(d->w);
}

static const char *eq_code(Dyn *d, const char *a, const char *b, const IrType *t) {
    if (simple_t(d, t)) return DF(d, "%s == %s", a, b);
    if (ir_teq(t, T_STR)) return DF(d, "mdc_str_eq(%s, %s)", a, b);
    const char *ba = box(d, a, t);
    return DF(d, "mdc_eq(%s, %s)", ba, box(d, b, t));
}

static void eq_fn(Dyn *d, const IrClass *c) {
    IrClass *owner = NULL;
    IrFunc *f = NULL;
    bool found = ir_find_method(d->m, c->name, "__eq__", &owner, &f);
    DW(d, DF(d, "static bool %s_mdc_eq(void* a, void* b) {", c->name));
    if (found && !f->abstract) {
        const IrType *pt = f->params.items[0]->type;
        if (pt->kind == TY_NAMED)
            DW(d, DF(d, "    return %s((%s*)a, (%s*)b);", impl(d, owner->name, f), owner->name, pt->name));
        else
            DW(d, DF(d, "    return %s(a, b);", impl(d, owner->name, f)));
    } else {
        DW(d, DF(d, "    %s* x = a;", c->name));
        DW(d, DF(d, "    %s* y = b;", c->name));
        IrFields fields = {0};
        ir_all_fields(d->m, c->name, &fields);
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            const IrField *fd = fields.items[i];
            const char *path = DF(d, "%s%s", fields_path(d, c->name, owner_of(d, c, fd)), idn(d, fd->name));
            md_vec_push(&parts, eq_code(d, DF(d, "x->%s", path), DF(d, "y->%s", path), fd->type));
        }
        DW(d, DF(d, "    return %s;", parts.count ? cjoin(d, &parts, " && ") : "true"));
        md_vec_free(&parts);
        md_vec_free(&fields);
    }
    DW(d, "}");
    kw_empty(d->w);
}

static const char *ctor_params(Dyn *d, const IrClass *c) {
    IrFields order = {0};
    ctor_order(d, c, &order);
    IrStrs ps = {0};
    for (size_t i = 0; i < order.count; ++i)
        md_vec_push(&ps, DF(d, "%s %s", ct(d, order.items[i]->type), idn(d, order.items[i]->name)));
    const char *s = cjoin(d, &ps, ", ");
    md_vec_free(&ps);
    md_vec_free(&order);
    return s;
}

static const char *ctor_args(Dyn *d, const IrClass *c, const char *first) {
    IrFields order = {0};
    ctor_order(d, c, &order);
    IrStrs as = {0};
    md_vec_push(&as, first);
    for (size_t i = 0; i < order.count; ++i) md_vec_push(&as, idn(d, order.items[i]->name));
    const char *s = cjoin(d, &as, ", ");
    md_vec_free(&as);
    md_vec_free(&order);
    return s;
}

static const char *init_sig(Dyn *d, const IrClass *c) {
    const char *ps = ctor_params(d, c);
    return DF(d, "static void %s_init(%s* self%s%s)", c->name, c->name, *ps ? ", " : "", ps);
}

static const char *new_sig(Dyn *d, const IrClass *c) {
    const char *ps = ctor_params(d, c);
    return DF(d, "static %s* %s_new(%s)", c->name, c->name, *ps ? ps : "void");
}

/* Sets the fields (the base class's first), checks the rules, runs __post_init__. */
static void init(Dyn *d, const IrClass *c) {
    static const IrList empty = {0};
    begin_fn(d, c->post_init ? &c->post_init->body : &empty, c->post_init ? c->post_init->ret : T_NONE,
             DF(d, "%s_init", c->name));
    DW(d, DF(d, "%s {", init_sig(d, c)));
    kw_in(d->w);
    if (c->base) {
        const IrClass *b = ccls(d, c->base->name);
        DW(d, DF(d, "%s_init(%s);", b->name, ctor_args(d, b, "&self->base")));
    }
    for (size_t i = 0; i < c->fields.count; ++i) {
        const char *n = idn(d, c->fields.items[i]->name);
        DW(d, DF(d, "self->%s = %s;", n, n));
    }
    KitRules rs = {0};
    kit_rule_checks(d->A, c, &rs);
    for (size_t i = 0; i < rs.count; ++i) {
        const IrField *f = rs.items[i].field;
        const char *kind = rs.items[i].kind;
        const char *v = DF(d, "self->%s", idn(d, f->name));
        const char *cond;
        if (IS(kind, "required")) cond = DF(d, "mdc_str_len(%s) == 0", v);
        else if (IS(kind, "lo")) cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", kit_bound(d->A, f, f->lo));
        else if (IS(kind, "hi")) cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", kit_bound(d->A, f, f->hi));
        else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j)
                md_vec_push(&parts, DF(d, "!mdc_str_eq(%s, mdc_s(%s))", v, c_string(d, f->one_of.items[j])));
            cond = cjoin(d, &parts, " && ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if (%s) mdc_raise(mdc_s(%s));", cond, c_string(d, rs.items[i].message)));
    }
    md_vec_free(&rs);
    if (c->post_init && c->post_init->body.count) {
        size_t at = temps_begin(d);
        cblock(d, &c->post_init->body);
        temps_end(d, at);
    }
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    set_volatile(d, NULL);
}

static void new_fn(Dyn *d, const IrClass *c) {
    DW(d, DF(d, "%s {", new_sig(d, c)));
    DW(d, DF(d, "    %s* self = mdc_new(sizeof(%s), &%s_mdc_class);", c->name, c->name, c->name));
    DW(d, DF(d, "    %s_init(%s);", c->name, ctor_args(d, c, "self")));
    DW(d, "    return self;");
    DW(d, "}");
    kw_empty(d->w);
}

static void class_code(Dyn *d, const IrClass *c, IrStrs *protos) {
    if (ir_is_interface(c) || poly(d, c->name)) {
        CFuncs fs = {0};
        table_methods(c, &fs);
        for (size_t i = 0; i < fs.count; ++i) {
            md_vec_push(protos, DF(d, "%s;", dispatcher_sig(d, c, fs.items[i])));
            dispatcher(d, c, fs.items[i]);
        }
        md_vec_free(&fs);
        if (ir_is_interface(c)) return;
    }
    /* constructor */
    md_vec_push(protos, DF(d, "%s;", init_sig(d, c)));
    init(d, c);
    if (!c->abstract) {
        md_vec_push(protos, DF(d, "%s;", new_sig(d, c)));
        new_fn(d, c);
    }
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (f->abstract || IS(f->name, "__post_init__")) continue;
        md_vec_push(protos, DF(d, "%s;", method_sig(d, c, f)));
        method(d, c, f);
    }
    if (c->abstract) return;
    IrClassVec ps = {0};
    poly_ancestors(d, c, &ps);
    for (size_t i = 0; i < ps.count; ++i) {
        CFuncs fs = {0};
        table_methods(ps.items[i], &fs);
        for (size_t j = 0; j < fs.count; ++j) {
            md_vec_push(protos, DF(d, "%s;", thunk_sig(d, c, ps.items[i], fs.items[j])));
            thunk(d, c, ps.items[i], fs.items[j]);
        }
        md_vec_free(&fs);
    }
    md_vec_free(&ps);
    md_vec_push(protos, DF(d, "static mdc_str* %s_mdc_str(void* self);", c->name));
    str_fn(d, c);
    if (eq_needed(d, c)) {
        md_vec_push(protos, DF(d, "static bool %s_mdc_eq(void* a, void* b);", c->name));
        eq_fn(d, c);
    }
}

/* ------------------------------------------------------------------------------------------------ module */

static void enum_code(Dyn *d, const IrEnum *e) {
    IrStrs ms = {0}, rows = {0};
    for (size_t i = 0; i < e->members.count; ++i) {
        const char *n = e->members.items[i].name;
        long long v = (long long)e->members.items[i].value;
        md_vec_push(&ms, DF(d, "%s_%s = %lld", e->name, n, v));
        md_vec_push(&rows, DF(d, "{\"%s\", \"%s\", %lld}", e->name, n, v));
    }
    DW(d, DF(d, "typedef enum %s { %s } %s;", e->name, cjoin(d, &ms, ", "), e->name));
    DW(d, DF(d, "static const mdc_member %s_members[] = {%s};", e->name, cjoin(d, &rows, ", ")));
    md_vec_free(&ms);
    md_vec_free(&rows);
    DW(d, DF(d, "static mdc_val %s_val(%s v) {", e->name, e->name));
    DW(d, "    switch (v) {");
    for (size_t i = 0; i < e->members.count; ++i)
        DW(d, DF(d, "        case %s_%s: return mdc_enumv(&%s_members[%zu]);", e->name, e->members.items[i].name, e->name, i));
    DW(d, "    }");
    DW(d, "    return mdc_none();");
    DW(d, "}");
    DW(d, DF(d, "static %s %s_of(mdc_val v) { return (%s)mdc_enum_value(v); }", e->name, e->name, e->name));
    kw_empty(d->w);
}

static void cstruct(Dyn *d, const IrClass *c) {
    if (c->doc) {
        IrStrs lines = {0};
        kit_splitlines(d->A, c->doc, &lines);
        for (size_t i = 0; i < lines.count; ++i) DW(d, DF(d, "// %s", lines.items[i]));
        md_vec_free(&lines);
    }
    DW(d, DF(d, "struct %s {", c->name));
    DW(d, c->base ? DF(d, "    %s base;", c->base->name) : "    mdc_obj hdr;");
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "    %s %s;", ct(d, c->fields.items[i]->type), idn(d, c->fields.items[i]->name)));
    DW(d, "};");
    kw_empty(d->w);
}

static void methods_struct(Dyn *d, const IrClass *c) {
    DW(d, DF(d, "static const mdc_iface %s_mdc_iface = {\"%s\"};", c->name, c->name));
    CFuncs fs = {0};
    table_methods(c, &fs);
    if (fs.count) {
        DW(d, DF(d, "typedef struct %s_mdc_methods {", c->name));
        for (size_t i = 0; i < fs.count; ++i) {
            const IrFunc *f = fs.items[i];
            IrStrs ps = {0};
            md_vec_push(&ps, "void* self");
            for (size_t j = 0; j < f->params.count; ++j) md_vec_push(&ps, ct(d, f->params.items[j]->type));
            DW(d, DF(d, "    %s (*%s)(%s);", ct(d, f->ret), mname(d, f->name), cjoin(d, &ps, ", ")));
            md_vec_free(&ps);
        }
        DW(d, DF(d, "} %s_mdc_methods;", c->name));
    }
    md_vec_free(&fs);
    kw_empty(d->w);
}

static bool skip_const(Dyn *d, const IrConst *k) { return HOOK(d, skip_const) && CB(d)->hooks->skip_const(d, k); }

static bool literal_const(const IrConst *k) {
    return k->value->k == IR_CONST && (ir_teq(k->type, T_INT) || ir_teq(k->type, T_FLOAT) || ir_teq(k->type, T_BOOL));
}

/* Constants: literals are `static const`; others are set by mdc_init_constants() at start. Writes to the top;
 * returns the writer of mdc_init_constants or NULL. */
static KWriter *constants(Dyn *d) {
    const IrModule *m = d->m;
    KWriter *saved = d->w;
    d->w = CB(d)->top;
    IrConst **later = md_alloc(d->A, sizeof *later * (m->consts.live + 1));
    size_t n = 0;
    size_t shown = 0;
    md_map_each(&m->consts, ke) {
        IrConst *k = ke->value;
        if (skip_const(d, k)) continue;
        kw_source(d->w, "//", d->spec, k->line);
        ++shown;
        if (literal_const(k)) {
            DW(d, DF(d, "static const %s %s = %s;", ct(d, k->type), idn(d, k->name), ce(d, k->value, 0)));
        } else {
            DW(d, DF(d, "static %s %s;", ct(d, k->type), idn(d, k->name)));
            later[n++] = k;
        }
    }
    if (shown) kw_empty(d->w);
    d->w = saved;
    if (!n) return NULL;
    KWriter *out = kw_new(d->A, d->indent_unit);
    d->w = out;
    DW(d, "static void mdc_init_constants(void) {");
    kw_in(d->w);
    size_t at = temps_begin(d);
    for (size_t i = 0; i < n; ++i) {
        kw_source(d->w, "//", d->spec, later[i]->line);
        DW(d, DF(d, "%s = %s;", idn(d, later[i]->name), cv(d, later[i]->value, later[i]->type, 0)));
    }
    temps_end(d, at);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    d->w = saved;
    return out;
}

static void main_code(Dyn *d) {
    Cb *c = CB(d);
    begin_fn(d, &d->m->main, T_NONE, "main");
    c->in_main = true;
    bool args = ir_uses_builtin(d->m, "arguments");
    DW(d, args ? "int main(int argc, char** argv) {" : "int main(void) {");
    kw_in(d->w);
    size_t at = temps_begin(d);
    if (args) DW(d, "mdc_set_args(argc, argv);");
    if (c->later_consts) DW(d, "mdc_init_constants();");
    cblock(d, &d->m->main);
    temps_end(d, at);
    DW(d, "return 0;");
    kw_out(d->w);
    DW(d, "}");
}

static bool c_ext_in(const char *path, const char *const *exts) {
    const char *dot = strrchr(path, '.');
    return c_in_list(exts, dot ? dot + 1 : path);
}

static void c_glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i)
        if (c_ext_in(dests->items[i], C_HEADERS)) md_vec_push(out, md_format(A, "#include \"%s\"", dests->items[i]));
}

static const KitPack C_PACK = {"c", false, c_glue};

static const char *c_module(Dyn *d) {
    const IrModule *m = d->m;
    Cb *c = CB(d);
    IrClassVec classes = {0};
    ir_class_order(m, &classes);
    KWriter *out = kw_new(d->A, d->indent_unit);
    c->top = out;
    md_map_each(&m->consts, ke) c->later_consts = c->later_consts || (!literal_const(ke->value) && !skip_const(d, ke->value));
    KWriter *body = kw_new(d->A, d->indent_unit);
    d->w = body;
    IrStrs protos = {0};
    /* functions, methods, constructors (written first: they produce the lifted functions) */
    for (size_t i = 0; i < classes.count; ++i) class_code(d, classes.items[i], &protos);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        md_vec_push(&protos, DF(d, "%s;", func_sig(d, f)));
        if (f->native) continue;
        const char *saved_spec = d->spec;
        d->spec = kit_func_source(d->A, f, saved_spec);
        function(d, f);
        d->spec = saved_spec;
    }
    KWriter *main_w = kw_new(d->A, d->indent_unit);
    if (m->has_main) {
        d->w = main_w;
        main_code(d);
    }
    d->w = out;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "// Numerical profile: %s", m->fast ? "fast" : "exact"));
    DW(d, DF(d, "// Build: cc -std=c11 %s -fwrapv -ffp-contract=off %s.c mdc.c -lm -o %s",
             m->fast ? "-O3" : "-O1", m->name, m->name));
    DW(d, "#include \"mdc.h\"");
    kw_empty(out);
    md_map_each(&m->enums, ee) enum_code(d, ee->value);
    if (classes.count) {
        for (size_t i = 0; i < classes.count; ++i) DW(d, DF(d, "typedef struct %s %s;", classes.items[i]->name, classes.items[i]->name));
        kw_empty(out);
    }
    for (size_t i = 0; i < classes.count; ++i) cstruct(d, classes.items[i]);
    for (size_t i = 0; i < classes.count; ++i)
        if (poly(d, classes.items[i]->name)) methods_struct(d, classes.items[i]);
    for (size_t i = 0; i < protos.count; ++i) DW(d, protos.items[i]);
    for (size_t i = 0; i < c->protos.count; ++i) DW(d, c->protos.items[i]);
    kw_empty(out);
    d->w = body;                         /* constants' expressions write lifted code as from the last function */
    KWriter *consts = constants(d);
    d->w = out;
    for (size_t i = 0; i < classes.count; ++i)
        if (!ir_is_interface(classes.items[i]) && !classes.items[i]->abstract) descriptor(d, classes.items[i]);
    IrStrs top = {0}, native = {0};
    kit_native_source(d->A, m, &C_PACK, d->spec, "//", NULL, false, &top, &native);
    kw_extend(out, &native);
    md_vec_free(&top);
    md_vec_free(&native);
    if (HOOK(d, before_lifted)) c->hooks->before_lifted(d, out);
    for (size_t i = 0; i < c->lifted.count; ++i) {
        IrStrs lines = {0};
        const char *text = c->lifted.items[i];
        size_t len = strlen(text);
        while (len && text[len - 1] == '\n') --len;
        const char *p = text, *end = text + len;
        for (;;) {
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            md_vec_push(&lines, md_format(d->A, "%.*s", (int)((nl ? nl : end) - p), p));
            if (!nl) break;
            p = nl + 1;
        }
        md_vec_push(&lines, "");
        kw_extend(out, &lines);
        md_vec_free(&lines);
    }
    kw_extend(out, &body->lines);
    if (consts) kw_extend(out, &consts->lines);
    kw_extend(out, &main_w->lines);
    md_vec_free(&protos);
    md_vec_free(&classes);
    return kw_text(out);
}

static void c_setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Cb *c = md_alloc(A, sizeof *c);
    memset(c, 0, sizeof *c);
    c->scope = "main";
    c->ret = T_NONE;
    d->lang = c;
    d->indent_unit = "    ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
}

static const char *c_native_sig_text(Dyn *d, const IrFunc *f) { return func_sig(d, f); }

static inline char *c_native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, c_setup, c_native_sig_text); }

static const char *const C_COMPILERS[] = {"cc", "gcc", "clang", NULL};
#if defined(_WIN32)
/* On Windows, MSVC's cl.exe (from a Visual Studio developer shell) when no GCC-style compiler is on PATH. */
static const char *const C_RUN_COMPILERS[] = {"cc", "gcc", "clang", "cl", NULL};
#define C_TOOLCHAIN_HINT "no C compiler on PATH (cc, gcc, clang, or cl.exe from an x64 Visual Studio developer shell)"
#else
#define C_RUN_COMPILERS C_COMPILERS
#define C_TOOLCHAIN_HINT "no c toolchain on PATH"
#endif

/* Whether C can be built here, and the commands that build and run the program (the shader packs build their
 * `## Main` the same way). */
static inline char *c_available(const MdHost *host) {
    char *cc = bk_find_tool(host, C_RUN_COMPILERS, NULL);
    if (!cc) return bk_strdup(C_TOOLCHAIN_HINT);
    free(cc);
    return NULL;
}

#if defined(_WIN32)
/* Whether path names MSVC's cl.exe (any folder, any letter case). */
static inline bool c_is_msvc(const char *path) {
    const char *base = path;
    for (const char *p = path; *p; ++p)
        if (*p == '/' || *p == '\\') base = p + 1;
    const char *name = "cl.exe";
    size_t i = 0;
    for (; base[i] && name[i]; ++i)
        if ((base[i] | 0x20) != name[i]) break;   /* ASCII lower case; '.' is unchanged */
    return name[i] == '\0' && base[i] == '\0';
}

/* The same program with MSVC: C11 with UTF-8 source, strict IEEE evaluation (/fp:precise, which neither contracts
 * nor reassociates, like -ffp-contract=off), and optimisation by profile. MSVC has no -fwrapv; the generated code
 * does wrapping arithmetic in uint64_t and checks signed overflow before it can happen, so it does not rely on it. */
static inline const char *const *c_msvc_build(const MdHost *host, const char *tool, const char *project,
                                               const char *exe, const char *const *extra) {
    const char *const *argv = bk_argv(tool, "/nologo", "/std:c11", "/utf-8", host->fast ? "/O2" : "/O1", "/fp:precise",
                                      "/w", "/D_CRT_SECURE_NO_WARNINGS", bk_keepf("/Fe:%s", exe),
                                      bk_keepf("%s.c", project), "mdc.c", NULL);
    if (host->parallel_sum) {
        char *value = host->environment("ALGODOWN_OPENMP");
        if (value && strcmp(value, "1") == 0) argv = bk_argv_concat(argv, bk_argv("/openmp", NULL));
        free(value);
    }
    return bk_argv_concat(argv, extra);
}
#endif

static inline MdRunCommands c_commands(const MdHost *host, const char *out_dir, const char *project,
                                       const char *const *extra) {
    bk_cmd_reset();
#if defined(_WIN32)
    const char *exe = bk_keepf("%s.exe", project);
#else
    const char *exe = bk_keep(project);
#endif
    char *cc = bk_find_tool(host, C_RUN_COMPILERS, NULL);
    const char *tool = bk_keep(cc ? cc : "cc");
    free(cc);
#if defined(_WIN32)
    if (c_is_msvc(tool))
        return (MdRunCommands){NULL, c_msvc_build(host, tool, project, exe, extra),
                               bk_argv(bk_keepf("%s/%s", out_dir, exe), NULL), NULL};
#endif
    const char *const *argv =
        bk_argv(tool, "-std=c11", host->fast ? "-O3" : "-O1", "-w", "-fwrapv", "-ffp-contract=off",
                bk_keepf("%s.c", project), "mdc.c", NULL);
    argv = bk_parallel_flags(host, argv);
    argv = bk_argv_concat(argv, extra);
    argv = bk_argv_concat(argv, bk_argv("-lm", "-o", exe, NULL));
    return (MdRunCommands){NULL, argv, bk_argv(bk_keepf("%s/%s", out_dir, exe), NULL), NULL};
}

/* ------------------------------------------------------------------------------------------------ the pack */

#ifndef C_BACKEND_AS_LIBRARY
static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, DF(d, "%s.c", d->m->name), c_module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.h");
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.c");
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, c_setup, write);
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {NULL};
static const char *const COMPILED_WITH[] = {".c", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "c", "C", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives,fast,parallel_sum", "//", TAGS,
        RESERVED_ENTRY, NULL, COMPILED_WITH, false, emit_module, c_native_sig, NULL, c_available, c_commands, NULL};
    return &backend;
}
#endif
