/* Algodown core -> Rust (2021 edition, std only): main.rs plus the runtime module mdc.rs, built with rustc alone (no
 * Cargo, no crates). A port of the reference compiler's languages/rust/backend.py.
 *
 * How the object model maps:
 * - class instances are shared and mutable: `Rc<RefCell<Struct>>`; inherited fields are flattened into each
 *   struct; a class with subclasses (or an abstract class, or an interface) is a trait, and values of that type are
 *   `Rc<RefCell<dyn Trait>>` with dynamic dispatch. Field access through a trait goes via generated accessors
 *   (`label()` / `label_mut()`);
 * - records are plain structs with value semantics (`Clone`); enums are `Copy` enums;
 * - generics are type parameters bounded by `mdc::Value` (printable, comparable, clonable);
 * - functions that can raise return `Result<T, mdc::Error>` and use `?`; `try` becomes an immediately called closure
 *   whose `Err` runs the handler;
 * - reading a non-Copy value out of a variable or field clones it (strings, lists, records) or bumps a reference count
 *   (objects), so the program never relies on implicit sharing. */
#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const MATH_FUNCS[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                         "sinh", "cosh", "tanh", "atan2", NULL};
/* dunder -> (trait, method, operator) */
static const char *const OPS_TRAIT[][4] = {{"__add__", "Add", "add", "+"}, {"__sub__", "Sub", "sub", "-"},
                                           {"__mul__", "Mul", "mul", "*"}, {"__truediv__", "Div", "div", "/"}};
static const char *const METHOD_NAMES[][2] = {
    {"new", "new_"}, /* the constructor is `new` */
    {"__add__", "op_add"}, {"__sub__", "op_sub"}, {"__mul__", "op_mul"}, {"__truediv__", "op_div"},
    {"__lt__", "op_lt"}, {"__le__", "op_le"}, {"__gt__", "op_gt"}, {"__ge__", "op_ge"}, {"__eq__", "op_eq"},
    {"__str__", "mdc_str_user"}};
static const char *const KEYWORDS[] = {
    "as", "break", "const", "continue", "crate", "else", "enum", "extern", "false", "fn", "for", "if", "impl", "in",
    "let", "loop", "match", "mod", "move", "mut", "pub", "ref", "return", "self", "Self", "static", "struct", "super",
    "trait", "true", "type", "unsafe", "use", "where", "while", "async", "await", "dyn", "abstract", "become", "box",
    "do", "final", "macro", "override", "priv", "typeof", "unsized", "virtual", "yield", "try", NULL};

typedef struct {
    MdMap env;                   /* type parameter substitution when copying inherited bodies */
    MdMap byref;                 /* parameters passed by reference */
    MdMap mutparams;             /* Mut[...] parameters (&mut) */
    MdMap refvars;               /* loop variables bound to references */
    bool failing;                /* inside a function returning Result */
    const IrClass *self_cls;
    bool isolate;                /* end each object borrow immediately (statement mutates objects) */
} Rs;

#define RS(d) ((Rs *)(d)->lang)

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

static const char *method_name(const char *name) {
    for (size_t i = 0; i < sizeof METHOD_NAMES / sizeof *METHOD_NAMES; ++i)
        if (IS(METHOD_NAMES[i][0], name)) return METHOD_NAMES[i][1];
    return name;
}

static const char *const *ops_trait(const char *name) {
    for (size_t i = 0; i < sizeof OPS_TRAIT / sizeof *OPS_TRAIT; ++i)
        if (IS(OPS_TRAIT[i][0], name)) return OPS_TRAIT[i];
    return NULL;
}

static const char *rs_str(Dyn *d, const char *s) { return dyn_json_str(d->A, s); }

static const char *ident(Dyn *d, const char *n) {
    /* The keywords that can't be raw identifiers. */
    if (IS(n, "crate") || IS(n, "self") || IS(n, "Self") || IS(n, "super")) return DF(d, "%s_", n);
    return in_list(KEYWORDS, n) ? DF(d, "r#%s", n) : n;
}

static const char *join(Dyn *d, const IrStrs *items, const char *sep) { return kit_join(d->A, items, sep); }

static bool has(const MdMap *set, const char *name) { return md_map_has(set, name); }

static void add(MdMap *set, const char *name) {
    if (!md_map_has(set, name)) md_map_set(set, name, NULL);
}

static MdMap copy_set(const MdMap *from) {
    MdMap out = {0};
    md_map_each(from, e) md_map_set(&out, e->key, e->value);
    return out;
}

/* ------------------------------------------------------------------------------------------------ classes */

static IrClass *cls(Dyn *d, const char *name) { return md_map_get(&d->m->classes, name); }

static bool is_poly(Dyn *d, const char *name) { return ir_is_polymorphic(d->m, name); }

static const char *trait_name(Dyn *d, const char *name) {
    const IrClass *c = cls(d, name);
    return ir_is_interface(c) || c->abstract ? name : DF(d, "%sDyn", name);
}

static bool is_copy(Dyn *d, const IrType *t) {
    return ir_teq(t, T_INT) || ir_teq(t, T_FLOAT) || ir_teq(t, T_BOOL) ||
           (t->kind == TY_NAMED && md_map_has(&d->m->enums, t->name));
}

static bool is_object(Dyn *d, const IrType *t) {
    if (!t || t->kind != TY_NAMED) return false;
    const IrClass *c = cls(d, t->name);
    return c && !ir_is_record(c);
}

static bool is_record_t(Dyn *d, const IrType *t) {
    if (!t || t->kind != TY_NAMED) return false;
    const IrClass *c = cls(d, t->name);
    return c && ir_is_record(c);
}

/* Passed and stored as an `Rc` (objects and function values): cloning shares it. */
static bool is_shared(Dyn *d, const IrType *t) {
    if (is_object(d, t)) return true;
    const IrType *s = RS(d)->env.live ? ir_substitute(t, &RS(d)->env) : t;
    return s->kind == TY_FUNC;
}

/* ------------------------------------------------------------------------------------------------ types */

static const char *t(Dyn *d, const IrType *ty);

static const char *type_list(Dyn *d, const IrType *const *ts, size_t n) {
    IrStrs out = {0};
    for (size_t i = 0; i < n; ++i) md_vec_push(&out, t(d, ts[i]));
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

static const char *fn_t(Dyn *d, const IrType *ty) {
    const char *ret = ir_teq(ty->elem, T_NONE) ? "" : DF(d, " -> %s", t(d, ty->elem));
    return DF(d, "Rc<dyn Fn(%s)%s>", type_list(d, ty->args, ty->nargs), ret);
}

static const char *t(Dyn *d, const IrType *ty) {
    if (RS(d)->env.live) ty = ir_substitute(ty, &RS(d)->env);
    if (ir_teq(ty, T_INT)) return "i64";
    if (ir_teq(ty, T_FLOAT)) return "f64";
    if (ir_teq(ty, T_BOOL)) return "bool";
    if (ir_teq(ty, T_STR)) return "String";
    if (ir_teq(ty, T_NONE)) return "()";
    switch (ty->kind) {
    case TY_LIST: return DF(d, "Vec<%s>", t(d, ty->elem));
    case TY_DICT: return DF(d, "mdc::Dict<%s, %s>", t(d, ty->elem), t(d, ty->value));
    case TY_SET: return DF(d, "mdc::Set<%s>", t(d, ty->elem));
    case TY_OPT: return DF(d, "Option<%s>", t(d, ty->elem));
    case TY_VAR: return ty->name;
    case TY_FUNC: return fn_t(d, ty);
    case TY_NAMED: {
        if (md_map_has(&d->m->enums, ty->name)) return ty->name;
        const char *args = ty->nargs ? DF(d, "<%s>", type_list(d, ty->args, ty->nargs)) : "";
        const IrClass *c = cls(d, ty->name);
        if (!c) dyn_unimplemented(d, ty->text ? ty->text : ty->name);
        if (ir_is_record(c)) return DF(d, "%s%s", ty->name, args);
        if (is_poly(d, ty->name)) return DF(d, "Rc<RefCell<dyn %s%s>>", trait_name(d, ty->name), args);
        return DF(d, "Rc<RefCell<%s%s>>", ty->name, args);
    }
    default: dyn_unimplemented(d, ty->text ? ty->text : "type");
    }
}

static const char *param_t(Dyn *d, const IrParam *p) {
    const IrType *ty = p->type;
    if (p->mut) return DF(d, "&mut %s", t(d, ty));
    if (is_copy(d, ty) || is_shared(d, ty)) return t(d, ty);
    if (ir_teq(ty, T_STR)) return "&str";
    if (ty->kind == TY_LIST) return DF(d, "&[%s]", t(d, ty->elem));
    return DF(d, "&%s", t(d, ty));
}

static const char *pmut(Dyn *d, const IrFunc *f, const IrParam *p) {
    return md_map_has(&f->reassigned, p->name) && (is_copy(d, p->type) || is_shared(d, p->type)) ? "mut " : "";
}

/* A reassigned parameter received by reference becomes an owned local. */
static void shadow_params(Dyn *d, const IrFunc *f) {
    Rs *r = RS(d);
    for (size_t i = 0; i < f->params.count; ++i) {
        const IrParam *p = f->params.items[i];
        if (md_map_has(&f->reassigned, p->name) && has(&r->byref, p->name)) {
            const char *conv = ir_teq(p->type, T_STR) ? ".to_string()" : ".clone()";
            DW(d, DF(d, "let mut %s: %s = %s%s;", ident(d, p->name), t(d, p->type), ident(d, p->name), conv));
            md_map_remove(&r->byref, p->name);
        }
    }
}

static const char *ret_t(Dyn *d, const IrFunc *f) {
    const char *r = ir_teq(f->ret, T_NONE) ? "()" : t(d, f->ret);
    if (f->fails) return DF(d, " -> Result<%s, mdc::Error>", r);
    return ir_teq(f->ret, T_NONE) ? "" : DF(d, " -> %s", r);
}

static const char *generics(Dyn *d, const IrStrs *tparams) {
    if (!tparams->count) return "";
    IrStrs out = {0};
    for (size_t i = 0; i < tparams->count; ++i) md_vec_push(&out, DF(d, "%s: mdc::Value", tparams->items[i]));
    const char *s = DF(d, "<%s>", join(d, &out, ", "));
    md_vec_free(&out);
    return s;
}

static const char *gnames_of(Dyn *d, const IrClass *c) {
    return c->tparams.count ? DF(d, "<%s>", join(d, &c->tparams, ", ")) : "";
}

/* ------------------------------------------------------------------------------------------------ places and values */

static DEx e_(Dyn *d, IrNode *x);
static const char *own(Dyn *d, IrNode *x);
static const char *ref_(Dyn *d, IrNode *x, bool bare);
static const char *sref(Dyn *d, IrNode *x);
static const char *borrowed(Dyn *d, IrNode *x);

static const char *e(Dyn *d, IrNode *x, int prec) {
    DEx r = e_(d, x);
    return r.p < prec ? DF(d, "(%s)", r.s) : r.s;
}

static DEx dx(const char *s, int p) { return (DEx){s, p}; }

static bool is_self(const IrNode *x) { return x->k == IR_NAME && IS(x->kind, "self"); }

/* A mutable place. */
static const char *lval(Dyn *d, IrNode *x) {
    Rs *r = RS(d);
    if (x->k == IR_NAME) {
        if (has(&r->mutparams, x->id)) return DF(d, "(*%s)", ident(d, x->id));
        return ident(d, x->id);
    }
    if (x->k == IR_FIELDGET) {
        IrNode *o = x->obj;
        if (is_self(o)) return DF(d, "self.%s", ident(d, x->name));
        if (is_record_t(d, o->ty)) return DF(d, "%s.%s", lval(d, o), ident(d, x->name));
        if (is_poly(d, o->ty->name)) return DF(d, "(*%s.borrow_mut().%s_mut())", e(d, o, A_), x->name);
        return DF(d, "%s.borrow_mut().%s", e(d, o, A_), ident(d, x->name));
    }
    if (x->k == IR_INDEX) {
        if (IS(x->recv, "dict")) {
            const char *o = lval(d, x->obj);
            return DF(d, "(*%s.at_mut(%s))", o, borrowed(d, x->index));
        }
        const char *o = lval(d, x->obj);
        return DF(d, "(*mdc::at_mut(&mut %s, %s))", o, own(d, x->index));
    }
    if (x->k == IR_UNWRAP) return DF(d, "%s.as_mut().unwrap()", lval(d, x->operand));
    dyn_unimplemented(d, "assign to this expression");
}

/* (code, is_reference) for readable places; false if x is not a place. */
static bool place(Dyn *d, IrNode *x, const char **code, bool *is_ref) {
    Rs *r = RS(d);
    if (x->k == IR_NAME) {
        if (IS(x->kind, "self")) {
            *code = "self";
            *is_ref = true;
            return true;
        }
        *code = ident(d, x->id);
        *is_ref = has(&r->byref, x->id) || has(&r->refvars, x->id) || has(&r->mutparams, x->id);
        return true;
    }
    if (x->k == IR_FIELDGET) {
        IrNode *o = x->obj;
        if (is_self(o)) {
            *code = DF(d, "self.%s", ident(d, x->name));
            *is_ref = false;
            return true;
        }
        if (is_record_t(d, o->ty)) {
            const char *base;
            bool br;
            if (!place(d, o, &base, &br)) base = e(d, o, A_);
            *code = DF(d, "%s.%s", base, ident(d, x->name));
            *is_ref = false;
            return true;
        }
        if (is_poly(d, o->ty->name)) {
            *code = DF(d, "%s.borrow().%s()", e(d, o, A_), x->name);
            *is_ref = true;
            return true;
        }
        *code = DF(d, "%s.borrow().%s", e(d, o, A_), ident(d, x->name));
        *is_ref = false;
        return true;
    }
    if (x->k == IR_INDEX) {
        if (IS(x->recv, "dict")) {
            const char *o = ref_(d, x->obj, true);
            *code = DF(d, "%s.at(%s)", o, borrowed(d, x->index));
            *is_ref = true;
            return true;
        }
        if (IS(x->recv, "list")) {
            const char *o = ref_(d, x->obj, false);
            /* A list inside a list: before Rust 1.100, the element type is not inferred where a slice is expected. */
            const char *element = x->ty->kind == TY_LIST ? DF(d, "::<%s>", t(d, x->ty)) : "";
            *code = DF(d, "mdc::at%s(%s, %s)", element, o, own(d, x->index));
            *is_ref = true;
            return true;
        }
    }
    return false;
}

/* Whether a later operand's call changes what x reads: x is then copied, and its borrow ends, before that call. */
static bool taken(Dyn *d, const IrNode *x) {
    return kit_marked(&d->order.reads, x) || kit_marked(&d->order.shared, x);
}

/* Whether code is one `{ let v = ...; v }`. */
static bool one_block(const char *code) {
    if (!md_starts_with(code, "{ let v = ")) return false;
    int depth = 0;
    bool text = false;
    for (const char *p = code; *p; ++p) {
        if (*p == '\\' && p[1]) ++p;
        else if (*p == '"') text = !text;
        else if (!text && *p == '{') ++depth;
        else if (!text && *p == '}' && --depth == 0) return !p[1];
    }
    return false;
}

static const char *own_(Dyn *d, IrNode *x);

/* An owned value of x's type (clones out of places). */
static const char *own(Dyn *d, IrNode *x) {
    const char *code = own_(d, x);
    return taken(d, x) && !one_block(code) ? DF(d, "{ let v = %s; v }", code) : code;
}

static const char *own_(Dyn *d, IrNode *x) {
    Rs *r = RS(d);
    if (x->k == IR_CONST && x->cv == CV_NONE) return "None";
    if (x->k == IR_CONST && x->cv == CV_STR) return DF(d, "%s.to_string()", rs_str(d, x->s));
    const char *code;
    bool is_ref;
    bool p = place(d, x, &code, &is_ref);
    if (p && r->isolate && x->k == IR_FIELDGET && is_object(d, x->obj->ty) && !is_self(x->obj)) {
        const char *val = is_copy(d, x->ty) ? (is_ref ? DF(d, "*%s", code) : code) : DF(d, "%s.clone()", code);
        return DF(d, "{ let v = %s; v }", val);
    }
    if (p) {
        if (is_copy(d, x->ty)) return is_ref ? DF(d, "*%s", code) : code;
        if (x->k == IR_NAME && has(&r->byref, x->id)) {
            if (ir_teq(x->ty, T_STR)) return DF(d, "%s.to_string()", code);
            if (x->ty->kind == TY_LIST) return DF(d, "%s.to_vec()", code);
        }
        return DF(d, "%s.clone()", code);
    }
    if (x->k == IR_UNWRAP) {
        const char *base;
        bool br;
        if (!place(d, x->operand, &base, &br)) base = e(d, x->operand, A_);
        return is_copy(d, x->ty) ? DF(d, "%s.unwrap()", base) : DF(d, "%s.clone().unwrap()", base);
    }
    return e(d, x, 0);
}

/* `&value` of an owned copy of x, parenthesized when x is an operation (`&(a * b + c)`). */
static const char *borrowed(Dyn *d, IrNode *x) {
    const char *code = own(d, x);
    IrKind k = x->k;
    if (k == IR_BINOP || k == IR_COMPARE || k == IR_BOOLOP || k == IR_NOT || k == IR_NEG || k == IR_IFEXP || *code == '*')
        code = DF(d, "(%s)", code);
    return DF(d, "&%s", code);
}

/* A shared reference to x (`&value`), or the place itself when bare (for method receivers). */
static const char *ref_(Dyn *d, IrNode *x, bool bare) {
    if (taken(d, x)) return DF(d, "%s%s", bare ? "" : "&", own(d, x));
    const char *code;
    bool is_ref;
    if (place(d, x, &code, &is_ref)) {
        if (is_ref) return code;
        return bare ? code : DF(d, "&%s", code);
    }
    if (x->k == IR_CONST && x->cv == CV_STR) return rs_str(d, x->s);
    if (x->k == IR_UNWRAP) {
        const char *base;
        bool br;
        if (!place(d, x->operand, &base, &br)) base = e(d, x->operand, A_);
        return DF(d, "%s.as_ref().unwrap()", base);
    }
    code = e(d, x, A_);
    return bare ? code : DF(d, "&%s", code);
}

/* A &str for a str expression. */
static const char *sref(Dyn *d, IrNode *x) {
    if (x->k == IR_CONST && x->cv == CV_STR) return rs_str(d, x->s);
    if (x->k == IR_NAME && IS(x->kind, "const")) return ident(d, x->id);
    if (taken(d, x)) return DF(d, "%s.as_str()", own(d, x));
    const char *code;
    bool is_ref;
    if (place(d, x, &code, &is_ref)) {
        if (x->k == IR_NAME && has(&RS(d)->byref, x->id)) return code;
        return DF(d, "%s.as_str()", code);
    }
    return DF(d, "%s.as_str()", e(d, x, A_));
}

static const char *arg(Dyn *d, IrNode *x, const IrParam *p) {
    Rs *r = RS(d);
    if (p->mut) {
        if (x->k == IR_NAME && has(&r->mutparams, x->id)) return ident(d, x->id);
        return DF(d, "&mut %s", lval(d, x));
    }
    if (is_copy(d, p->type) || is_shared(d, p->type)) return own(d, x);
    if (ir_teq(p->type, T_STR)) return sref(d, x);
    if (p->type->kind == TY_VAR && ir_teq(x->ty, T_STR) &&
        !(x->k == IR_NAME && (IS(x->kind, "local") || IS(x->kind, "param")) && !has(&r->byref, x->id)))
        return borrowed(d, x);           /* a generic `&T` with T = String needs a &String, not a &str */
    return ref_(d, x, false);
}

static const char *args_for(Dyn *d, const IrList *args, const IrParams *params) {
    IrStrs out = {0};
    for (size_t i = 0; i < args->count && i < params->count; ++i) md_vec_push(&out, arg(d, args->items[i], params->items[i]));
    const char *s = join(d, &out, ", ");
    md_vec_free(&out);
    return s;
}

/* ------------------------------------------------------------------------------------------------ expressions */

static const char *q(bool fails) { return fails ? "?" : ""; }

static const char *wrap(Dyn *d, const char *code, IrNode *x, int prec) {
    /* a leading `*` (a deref own() added) or `-` binds no tighter than a negation; `-1.0 + x` is still a sum */
    int p = e_(d, x).p;
    if ((*code == '*' || *code == '-') && p > PREC_NEG) p = PREC_NEG;
    return p < prec ? DF(d, "(%s)", code) : code;
}

static const char *binop(Dyn *d, const char *op, IrNode *left, IrNode *right, const IrType *ty) {
    bool is_int = ir_teq(ty, T_INT);
    if (is_int && (IS(op, "+") || IS(op, "-") || IS(op, "*"))) {
        const char *fn = IS(op, "+") ? "iadd" : IS(op, "-") ? "isub" : "imul";
        const char *l = own(d, left);
        return DF(d, "mdc::%s(%s, %s)", fn, l, own(d, right));
    }
    if (IS(op, "/")) {
        const char *l = own(d, left);
        return DF(d, "mdc::div(%s, %s)", l, own(d, right));
    }
    if (IS(op, "//")) {
        const char *l = own(d, left);
        return DF(d, "mdc::floordiv%s(%s, %s)", is_int ? "" : "_f", l, own(d, right));
    }
    if (IS(op, "%")) {
        const char *l = own(d, left);
        return DF(d, "mdc::modulo%s(%s, %s)", is_int ? "" : "_f", l, own(d, right));
    }
    if (IS(op, "**")) {
        const char *l = own(d, left);
        return DF(d, is_int ? "mdc::ipow(%s, %s)" : "f64::powf(%s, %s)", l, own(d, right));  /* also for 2.0_f64 */
    }
    if (IS(op, "+") && ir_teq(ty, T_STR)) {
        const char *l = sref(d, left);
        return DF(d, "format!(\"{}{}\", %s, %s)", l, sref(d, right));
    }
    if (IS(op, "+") && ty->kind == TY_LIST) {
        const char *l = ref_(d, left, false);
        return DF(d, "mdc::concat(%s, %s)", l, ref_(d, right, false));
    }
    if (IS(op, "*") && ir_teq(ty, T_STR)) {
        const char *l = sref(d, left);
        return DF(d, "mdc::repeat(%s, %s)", l, own(d, right));
    }
    int p = kit_prec(op);
    const char *l = wrap(d, own(d, left), left, p);
    return DF(d, "%s %s %s", l, op, wrap(d, own(d, right), right, p + 1));
}

/* (fmt, args) of format!() for f-string parts */
static void format_parts(Dyn *d, const IrParts *parts, MdBuf *fmt, IrStrs *args) {
    for (size_t i = 0; i < parts->count; ++i) {
        const IrPart *part = &parts->items[i];
        if (part->text) {
            for (const char *p = part->text; *p; ++p) {
                if (*p == '{') md_buf_put(fmt, "{{");
                else if (*p == '}') md_buf_put(fmt, "}}");
                else md_buf_putc(fmt, *p);
            }
            continue;
        }
        IrNode *ex = part->expr;
        if (part->spec && *part->spec) {
            md_buf_put(fmt, DF(d, "{:%.*s}", (int)strlen(part->spec) - 1, part->spec));
            md_vec_push(args, own(d, ex));
        } else if (ir_teq(ex->ty, T_STR)) {
            md_buf_put(fmt, "{}");
            md_vec_push(args, sref(d, ex));
        } else if (ir_teq(ex->ty, T_INT)) {
            md_buf_put(fmt, "{}");
            md_vec_push(args, own(d, ex));
        } else {
            md_buf_put(fmt, "{}");
            md_vec_push(args, DF(d, "mdc::str(%s)", ref_(d, ex, false)));
        }
    }
}

static const char *args_tail(Dyn *d, const IrStrs *args) {
    MdBuf b = {0};
    for (size_t i = 0; i < args->count; ++i) {
        md_buf_put(&b, ", ");
        md_buf_put(&b, args->items[i]);
    }
    char *s = md_buf_detach(&b);
    const char *out = md_format(d->A, "%s", s ? s : "");
    free(s);
    return out;
}

static const char *format_call(Dyn *d, const char *macro, const IrParts *parts) {
    MdBuf fmt = {0};
    IrStrs args = {0};
    format_parts(d, parts, &fmt, &args);
    char *f = md_buf_detach(&fmt);
    const char *s = DF(d, "%s!(%s%s)", macro, rs_str(d, f ? f : ""), args_tail(d, &args));
    free(f);
    md_vec_free(&args);
    return s;
}

static DEx builtin(Dyn *d, IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "print")) {
        IrParts parts = {0};
        for (size_t i = 0; i < a->count; ++i) {
            if (a->items[i] != a0) md_vec_push(&parts, ((IrPart){" ", NULL, NULL}));
            md_vec_push(&parts, ((IrPart){NULL, a->items[i], ""}));
        }
        const char *s = format_call(d, "println", &parts);
        md_vec_free(&parts);
        return dx(s, A_);
    }
    if (IS(n, "read_line") || IS(n, "arguments")) return dx(DF(d, "mdc::%s()", n), A_);
    if (IS(n, "read_text") || IS(n, "file_exists")) return dx(DF(d, "mdc::%s(%s)", n, sref(d, a0)), A_);
    if (IS(n, "write_text")) return dx(DF(d, "mdc::write_text(%s, %s)", sref(d, a0), sref(d, a->items[1])), A_);
    if (IS(n, "len")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc::len(%s)", sref(d, a0)), A_);
        if (a0->ty->kind == TY_DICT) return dx(DF(d, "%s.len()", ref_(d, a0, true)), A_);
        return dx(DF(d, "(%s.len() as i64)", ref_(d, a0, true)), A_);
    }
    if (IS(n, "set")) {
        if (a0->ty->kind == TY_SET) return dx(own(d, a0), A_);
        return dx(DF(d, "mdc::to_set(%s)", ref_(d, a0, false)), A_);
    }
    if (IS(n, "set_items")) return dx(DF(d, "mdc::set_items(%s)", ref_(d, a0, false)), A_);
    if (IS(n, "repr")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc::repr_string(%s)", sref(d, a0)), A_);
        return dx(DF(d, "mdc::repr(%s)", ref_(d, a0, false)), A_);
    }
    if (IS(n, "str")) {
        if (ir_teq(a0->ty, T_STR)) return dx(own(d, a0), A_);
        if (ir_teq(a0->ty, T_INT)) return dx(DF(d, "%s.to_string()", e(d, a0, A_)), A_);
        return dx(DF(d, "mdc::str(%s)", ref_(d, a0, false)), A_);
    }
    if (IS(n, "int")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc::parse_int(%s)", sref(d, a0)), A_);
        return dx(DF(d, "(%s as i64)", wrap(d, own(d, a0), a0, A_)), A_);
    }
    if (IS(n, "float")) {
        if (ir_teq(a0->ty, T_STR)) return dx(DF(d, "mdc::parse_float(%s)", sref(d, a0)), A_);
        if (a0->k == IR_CONST) {
            double v = a0->cv == CV_FLOAT ? a0->f : a0->cv == CV_BOOL ? (a0->b ? 1.0 : 0.0) : (double)a0->i;
            return dx(kit_repr_float(d->A, v), A_);
        }
        return dx(DF(d, "(%s as f64)", wrap(d, own(d, a0), a0, A_)), A_);
    }
    if (IS(n, "abs")) /* the type named: `7.abs()` on a literal doesn't compile */
        return dx(DF(d, ir_teq(a0->ty, T_FLOAT) ? "f64::abs(%s)" : "mdc::iabs(%s)", own(d, a0)), A_);
    if (IS(n, "enum_name")) return dx(DF(d, "format!(\"{:?}\", %s)", own(d, a0)), A_);
    if (IS(n, "enum_value")) return dx(DF(d, "(%s as i64)", wrap(d, own(d, a0), a0, A_)), A_);
    if (IS(n, "floor") || IS(n, "ceil")) return dx(DF(d, "(f64::%s(%s) as i64)", n, own(d, a0)), A_);
    if (in_list(MATH_FUNCS, n)) {
        IrStrs vs = {0};
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&vs, own(d, a->items[i]));
        DEx r = dx(DF(d, "mdc::math(f64::%s(%s))", IS(n, "log") ? "ln" : n, join(d, &vs, ", ")), A_);
        md_vec_free(&vs);
        return r;
    }
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return dx(DF(d, "mdc::%s_of(%s)", n, ref_(d, a0, false)), A_);
        const char *out = own(d, a0);
        for (size_t i = 1; i < a->count; ++i) out = DF(d, "mdc::%s2(%s, %s)", n, out, own(d, a->items[i]));
        return dx(out, A_);
    }
    if (IS(n, "sum") && ir_teq(x->ty, T_INT))
        return dx(DF(d, "%s.iter().copied().fold(0, mdc::iadd)", ref_(d, a0, true)), A_);
    if (IS(n, "sum"))
        return dx(DF(d, "%s.iter().fold(0.0_f64, |total, &x| total + x)", ref_(d, a0, true)), A_);
    if (IS(n, "sorted_by")) {
        const char *s0 = ref_(d, a0, false), *s1 = e(d, a->items[1], 0);
        return dx(DF(d, "mdc::sorted_by(%s, %s, %s)", s0, s1, e(d, a->items[2], 0)), A_);
    }
    if (IS(n, "min_by") || IS(n, "max_by")) {
        const char *s0 = ref_(d, a0, false);
        return dx(DF(d, "mdc::%s(%s, %s)", n, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(n, "sorted")) return dx(DF(d, "mdc::sorted(%s)", ref_(d, a0, false)), A_);
    if (IS(n, "round")) {
        if (a->count == 2) {
            const char *s0 = own(d, a0);
            return dx(DF(d, "mdc::round_to(%s, %s)", s0, own(d, a->items[1])), A_);
        }
        return dx(DF(d, "mdc::round_int(%s)", own(d, a0)), A_);
    }
    if (IS(n, "some")) return dx(DF(d, "Some(%s)", own(d, a0)), A_);
    if (IS(n, "range")) {
        IrNode *st = a->items[2];
        const char *s0 = own(d, a0), *s1 = own(d, a->items[1]);
        if (st->k == IR_CONST && ((st->cv == CV_INT && st->i == 1) || (st->cv == CV_BOOL && st->b) ||
                                  (st->cv == CV_FLOAT && st->f == 1.0)))
            return dx(DF(d, "(%s..%s).collect::<Vec<i64>>()", s0, s1), A_);
        return dx(DF(d, "mdc::range(%s, %s, %s)", s0, s1, own(d, st)), A_);
    }
    dyn_unimplemented(d, n);
}

static const char *mref_of(Dyn *d, IrNode *o, const char *L) {
    return o->k == IR_NAME && has(&RS(d)->mutparams, o->id) ? ident(d, o->id) : DF(d, "&mut %s", L);
}

static DEx bmethod(Dyn *d, IrNode *x) {
    IrNode *o = x->obj;
    const char *n = x->name;
    const IrList *a = &x->args;
    IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "sort_by")) {
        const char *mref = mref_of(d, o, o->k == IR_NAME && has(&RS(d)->mutparams, o->id) ? "" : lval(d, o));
        const char *s0 = e(d, a0, 0);
        return dx(DF(d, "mdc::sort_by(%s, %s, %s)", mref, s0, e(d, a->items[1], 0)), A_);
    }
    if (IS(x->recv, "str")) {
        const char *s = sref(d, o);
        if (IS(n, "upper")) return dx(DF(d, "%s.to_uppercase()", s), A_);
        if (IS(n, "lower")) return dx(DF(d, "%s.to_lowercase()", s), A_);
        if (IS(n, "strip")) return dx(DF(d, "%s.trim().to_string()", s), A_);
        if (IS(n, "lstrip")) return dx(DF(d, "%s.trim_start().to_string()", s), A_);
        if (IS(n, "rstrip")) return dx(DF(d, "%s.trim_end().to_string()", s), A_);
        if (IS(n, "startswith")) return dx(DF(d, "%s.starts_with(%s)", s, sref(d, a0)), A_);
        if (IS(n, "endswith")) return dx(DF(d, "%s.ends_with(%s)", s, sref(d, a0)), A_);
        if (IS(n, "find") || IS(n, "count")) return dx(DF(d, "mdc::%s(%s, %s)", n, s, sref(d, a0)), A_);
        if (IS(n, "replace")) {
            const char *s0 = sref(d, a0);
            return dx(DF(d, "%s.replace(%s, %s)", s, s0, sref(d, a->items[1])), A_);
        }
        if (IS(n, "split")) return dx(a0 ? DF(d, "mdc::split(%s, %s)", s, sref(d, a0)) : DF(d, "mdc::split_ws(%s)", s), A_);
        if (IS(n, "join")) return dx(DF(d, "%s.join(%s)", ref_(d, a0, true), s), A_);
        if (IS(n, "isdigit")) return dx(DF(d, "(!%s.is_empty() && %s.chars().all(|c| c.is_ascii_digit()))", s, s), A_);
        if (IS(n, "isalpha")) return dx(DF(d, "(!%s.is_empty() && %s.chars().all(|c| c.is_alphabetic()))", s, s), A_);
        if (IS(n, "isspace")) return dx(DF(d, "(!%s.is_empty() && %s.chars().all(|c| c.is_whitespace()))", s, s), A_);
        dyn_unimplemented(d, DF(d, "str.%s", n));
    }
    if (IS(x->recv, "list")) {
        static const char *const MUTATING[] = {"append", "extend", "insert", "pop", "clear", "reverse", "sort",
                                               "remove", NULL};
        const char *L = in_list(MUTATING, n) ? lval(d, o) : NULL;
        const char *mref = L ? mref_of(d, o, L) : NULL;
        if (IS(n, "append")) return dx(DF(d, "%s.push(%s)", L, own(d, a0)), A_);
        if (IS(n, "extend")) return dx(DF(d, "%s.extend(%s)", L, own(d, a0)), A_);
        if (IS(n, "insert")) {
            const char *s0 = own(d, a0);
            return dx(DF(d, "mdc::insert(%s, %s, %s)", mref, s0, own(d, a->items[1])), A_);
        }
        if (IS(n, "pop")) return dx(a0 ? DF(d, "mdc::pop_at(%s, %s)", mref, own(d, a0)) : DF(d, "mdc::pop(%s)", mref), A_);
        if (IS(n, "clear")) return dx(DF(d, "%s.clear()", L), A_);
        if (IS(n, "reverse")) return dx(DF(d, "%s.reverse()", L), A_);
        if (IS(n, "sort")) return dx(DF(d, "mdc::sort(%s)", mref), A_);
        if (IS(n, "remove")) return dx(DF(d, "mdc::remove(%s, %s)", mref, borrowed(d, a0)), A_);
        if (IS(n, "index")) {
            const char *so = ref_(d, o, false);
            return dx(DF(d, "mdc::index(%s, %s)", so, borrowed(d, a0)), A_);
        }
        if (IS(n, "count")) {
            const char *so = ref_(d, o, false);
            return dx(DF(d, "mdc::count_of(%s, %s)", so, borrowed(d, a0)), A_);
        }
        dyn_unimplemented(d, DF(d, "list.%s", n));
    }
    if (IS(x->recv, "set")) {
        if (IS(n, "add") || IS(n, "remove") || IS(n, "discard") || IS(n, "clear") || IS(n, "update")) {
            const char *L = lval(d, o);
            const char *mref = mref_of(d, o, L);
            if (IS(n, "add")) return dx(DF(d, "%s.insert(%s)", L, own(d, a0)), A_);
            if (IS(n, "discard")) return dx(DF(d, "%s.remove(%s)", L, borrowed(d, a0)), A_);
            if (IS(n, "clear")) return dx(DF(d, "%s.clear()", L), A_);
            if (IS(n, "remove")) return dx(DF(d, "mdc::set_remove(%s, %s)", mref, borrowed(d, a0)), A_);
            return dx(DF(d, "mdc::set_update(%s, %s)", mref, ref_(d, a0, false)), A_);
        }
        const char *S = ref_(d, o, true);
        if (IS(n, "issubset") || IS(n, "issuperset") || IS(n, "isdisjoint"))
            return dx(DF(d, "%s.is_%s(%s)", S, n + 2, ref_(d, a0, false)), A_);
        const char *so = ref_(d, o, false);
        return dx(DF(d, "mdc::set_%s(%s, %s)", n, so, ref_(d, a0, false)), A_);
    }
    const char *D = ref_(d, o, true);
    if (IS(n, "get")) {
        const char *s0 = borrowed(d, a0);
        return dx(DF(d, "%s.get(%s, %s)", D, s0, own(d, a->items[1])), A_);
    }
    if (IS(n, "keys") || IS(n, "values")) return dx(DF(d, "%s.%s()", D, n), A_);
    if (IS(n, "pop")) {
        const char *L = lval(d, o);
        return dx(DF(d, "%s.pop(%s)", L, borrowed(d, a0)), A_);
    }
    if (IS(n, "clear")) return dx(DF(d, "%s.clear()", lval(d, o)), A_);
    dyn_unimplemented(d, DF(d, "dict.%s", n));
}

/* `Rc::new(move |x: i64| -> i64 { ... }) as Rc<dyn Fn(i64) -> i64>`; captured values are cloned into the closure
 * first (they never change, so a copy means the same as Python's shared variable). */
static const char *closure(Dyn *d, IrNode *x) {
    Rs *r = RS(d);
    IrStrs ps = {0};
    for (size_t i = 0; i < x->params.count; ++i)
        md_vec_push(&ps, DF(d, "%s: %s", ident(d, x->params.items[i]->name), t(d, x->params.items[i]->type)));
    const char *params = join(d, &ps, ", ");
    md_vec_free(&ps);
    const char *ret = ir_teq(x->ty->elem, T_NONE) ? "" : DF(d, " -> %s", t(d, x->ty->elem));
    MdMap saved_byref = r->byref, saved_refvars = r->refvars;
    bool saved_failing = r->failing, saved_isolate = r->isolate;
    MdBuf pre = {0};
    for (size_t i = 0; i < x->captures.count; ++i) {
        const IrCapture *c = &x->captures.items[i];
        if (is_copy(d, c->type)) continue;
        IrNode *name = ir_node(d->A, IR_NAME, x->line, c->type);
        name->id = c->name;
        name->kind = c->kind;
        md_buf_put(&pre, DF(d, "let %s = %s; ", ident(d, c->name), own(d, name)));
    }
    MdMap byref = copy_set(&saved_byref), refvars = copy_set(&saved_refvars);
    for (size_t i = 0; i < x->params.count; ++i) {
        md_map_remove(&byref, x->params.items[i]->name);
        md_map_remove(&refvars, x->params.items[i]->name);
    }
    for (size_t i = 0; i < x->captures.count; ++i) {
        md_map_remove(&byref, x->captures.items[i].name);
        md_map_remove(&refvars, x->captures.items[i].name);
    }
    r->byref = byref;
    r->refvars = refvars;
    r->failing = false;
    r->isolate = false;
    const char *body = ir_teq(x->ty->elem, T_NONE) ? DF(d, "%s;", e(d, x->lbody, 0)) : own(d, x->lbody);
    md_map_free(&r->byref);
    md_map_free(&r->refvars);
    r->byref = saved_byref;
    r->refvars = saved_refvars;
    r->failing = saved_failing;
    r->isolate = saved_isolate;
    const char *code = DF(d, "Rc::new(%s|%s|%s { %s }) as %s", x->captures.count ? "move " : "", params, ret, body,
                          fn_t(d, x->ty));
    char *p = md_buf_detach(&pre);
    const char *out = p && *p ? DF(d, "{ %s%s }", p, code) : code;
    free(p);
    return out;
}

static DEx method_call(Dyn *d, IrNode *x) {
    Rs *r = RS(d);
    const IrClass *c = cls(d, x->cls);
    IrFunc *f = NULL;
    ir_find_method(d->m, x->cls, x->method, NULL, &f);
    IrStrs args = {0};
    for (size_t i = 0; i < x->args.count && i < f->params.count; ++i)
        md_vec_push(&args, arg(d, x->args.items[i], f->params.items[i]));
    const char *qq = q(x->fails);
    const char *name = ident(d, method_name(x->method));
    if (ir_is_record(c)) {
        const char *const *op = ops_trait(x->method);
        if (op && !f->fails) {
            int p = kit_prec(op[3]);
            const char *l = wrap(d, own(d, x->obj), x->obj, p);
            IrNode *a0 = x->args.items[0];
            DEx out = dx(DF(d, "%s %s %s", l, op[3], wrap(d, own(d, a0), a0, p + 1)), p);
            md_vec_free(&args);
            return out;
        }
        const char *recv = ref_(d, x->obj, true);
        DEx out = dx(DF(d, "%s.%s(%s)%s", recv, name, join(d, &args, ", "), qq), A_);
        md_vec_free(&args);
        return out;
    }
    if (is_self(x->obj)) {
        DEx out = dx(DF(d, "self.%s(%s)%s", name, join(d, &args, ", "), qq), A_);
        md_vec_free(&args);
        return out;
    }
    IrKind ok = x->obj->k;
    const char *recv = ok == IR_NAME || ok == IR_FIELDGET || ok == IR_INDEX ? ref_(d, x->obj, true) : e(d, x->obj, A_);
    const char *borrow = x->mutates ? "borrow_mut" : "borrow";
    bool computed = false;
    for (size_t i = 0; i < x->args.count && !computed; ++i)
        computed = x->args.items[i]->k != IR_CONST && x->args.items[i]->k != IR_NAME;
    if (r->isolate || (x->mutates && computed)) {
        /* evaluate the arguments before borrowing the receiver; a computed str is kept in its own variable
         * (`format!(..).as_str()` alone would be dropped while borrowed) */
        IrStrs lets = {0}, names = {0};
        for (size_t i = 0; i < x->args.count && i < f->params.count && i < args.count; ++i) {
            IrNode *a = x->args.items[i];
            const IrParam *p = f->params.items[i];
            const char *code = args.items[i];
            const char *pc;
            bool pr;
            if (ir_teq(p->type, T_STR) && !p->mut && md_ends_with(code, ".as_str()") && (taken(d, a) || !place(d, a, &pc, &pr))) {
                md_vec_push(&lets, DF(d, "let a%zu = %s;", i, own(d, a)));
                md_vec_push(&names, DF(d, "a%zu.as_str()", i));
            } else {
                md_vec_push(&lets, DF(d, "let a%zu = %s;", i, code));
                md_vec_push(&names, DF(d, "a%zu", i));
            }
        }
        const char *lets_s = join(d, &lets, " "), *names_s = join(d, &names, ", ");
        md_vec_free(&lets);
        md_vec_free(&names);
        md_vec_free(&args);
        if (r->isolate)
            return dx(DF(d, "{ %s%slet r = %s.%s().%s(%s)%s; r }", lets_s, *lets_s ? " " : "", recv, borrow, name, names_s,
                         qq),
                      A_);
        return dx(DF(d, "{ %s %s.%s().%s(%s)%s }", lets_s, recv, borrow, name, names_s, qq), A_);
    }
    DEx out = dx(DF(d, "%s.%s().%s(%s)%s", recv, borrow, name, join(d, &args, ", "), qq), A_);
    md_vec_free(&args);
    return out;
}

static DEx compare(Dyn *d, IrNode *x) {
    const IrType *lt = x->left->ty, *rt = x->right->ty;
    if (IS(x->op, "in") || IS(x->op, "not in")) {
        const char *s;
        if (rt->kind == TY_DICT || rt->kind == TY_SET) {
            const char *r = ref_(d, x->right, true);
            s = DF(d, "%s.contains(%s)", r, borrowed(d, x->left));
        } else if (rt->kind == TY_LIST) {
            const char *r = ref_(d, x->right, false);
            s = DF(d, "mdc::contains(%s, %s)", r, borrowed(d, x->left));
        } else {
            const char *r = sref(d, x->right);
            s = DF(d, "%s.contains(%s)", r, sref(d, x->left));
        }
        bool neg = IS(x->op, "not in");
        return dx(neg ? DF(d, "!%s", s) : s, neg ? PREC_NOT : A_);
    }
    int p = PREC_CMP;
    if (ir_teq(lt, T_STR) && ir_teq(rt, T_STR)) {
        const char *l = sref(d, x->left);
        return dx(DF(d, "%s %s %s", l, x->op, sref(d, x->right)), p);
    }
    if (is_copy(d, lt) && is_copy(d, rt)) {
        const char *l = wrap(d, own(d, x->left), x->left, p + 1);
        return dx(DF(d, "%s %s %s", l, x->op, wrap(d, own(d, x->right), x->right, p + 1)), p);
    }
    const char *l = ref_(d, x->left, false);
    const char *s = DF(d, "mdc::eq(%s, %s)", l, ref_(d, x->right, false));
    if (IS(x->op, "!=")) return dx(DF(d, "!%s", s), PREC_NOT);
    if (!IS(x->op, "==")) {
        const char *lo = own(d, x->left);
        return dx(DF(d, "%s %s %s", lo, x->op, own(d, x->right)), p);
    }
    return dx(s, A_);
}

static const char *float_lit(Dyn *d, double v, int *prec) {
    const char *r = kit_repr_float(d->A, v);
    const char *ex = strchr(r, 'e');
    if (ex) {
        bool dot = false;
        for (const char *p = r; p < ex; ++p) dot = dot || *p == '.';
        if (!dot) r = kit_replace(d->A, r, "e", ".0e");
    }
    if (!strchr(r, '.') && !strchr(r, 'e')) r = DF(d, "%s.0", r);
    bool neg = *r == '-';
    *prec = neg ? PREC_NEG : A_;
    return neg ? DF(d, "%s_f64", r) : r;
}

static DEx e_plain(Dyn *d, IrNode *x) {
    Rs *r = RS(d);
    switch (x->k) {
    case IR_RAW: return dx(x->code, A_);
    case IR_CONST:
        switch (x->cv) {
        case CV_NONE: return dx("None", A_);
        case CV_BOOL: return dx(x->b ? "true" : "false", A_);
        case CV_INT:
            if (x->i < 0) return dx(DF(d, "%lld_i64", (long long)x->i), PREC_NEG);
            return dx(DF(d, "%lld", (long long)x->i), A_);
        case CV_FLOAT: {
            if (isnan(x->f)) return dx("f64::NAN", A_);
            if (isinf(x->f)) return dx(x->f > 0 ? "f64::INFINITY" : "f64::NEG_INFINITY", A_);
            int p;
            const char *s = float_lit(d, x->f, &p);
            return dx(s, p);
        }
        case CV_STR: return dx(DF(d, "%s.to_string()", rs_str(d, x->s)), A_);
        }
        break;
    case IR_INDEX:
        if (IS(x->recv, "str")) {
            const char *o = sref(d, x->obj);
            return dx(DF(d, "mdc::char_at(%s, %s)", o, own(d, x->index)), A_);
        }
        /* fall through */
    case IR_NAME:
    case IR_FIELDGET: {
        const char *code = own(d, x);
        /* `*v` binds looser than a method call: `(*v).to_string()`, not `*v.to_string()` */
        return dx(code, *code == '*' ? PREC_NEG : A_);
    }
    case IR_ENUMMEMBER: return dx(DF(d, "%s::%s", x->enum_, x->member), A_);
    case IR_NEW: {
        const IrClass *c = cls(d, x->cls);
        const char *targs = x->targs.count ? DF(d, "::<%s>", type_list(d, x->targs.items, x->targs.count)) : "";
        IrFields order = {0};
        IrFields fs = {0};
        ir_all_fields(d->m, c->name, &fs);
        for (size_t i = 0; i < fs.count; ++i)
            if (!fs.items[i]->default_) md_vec_push(&order, fs.items[i]);
        for (size_t i = 0; i < fs.count; ++i)
            if (fs.items[i]->default_) md_vec_push(&order, fs.items[i]);
        md_vec_free(&fs);
        IrStrs args = {0};
        for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&args, own(d, x->args.items[i]));
        for (size_t i = x->args.count; i < order.count; ++i) md_vec_push(&args, own(d, order.items[i]->default_));
        md_vec_free(&order);
        DEx out = dx(DF(d, "%s%s::new(%s)%s", x->cls, targs, join(d, &args, ", "), q(x->fails)), A_);
        md_vec_free(&args);
        return out;
    }
    case IR_CALL: {
        const IrFunc *f = md_map_get(&d->m->funcs, x->func);
        return dx(DF(d, "%s(%s)%s", ident(d, x->func), args_for(d, &x->args, &f->params), q(x->fails)), A_);
    }
    case IR_METHODCALL: return method_call(d, x);
    case IR_STATICCALL: {
        const IrClass *c = cls(d, x->cls);
        const IrFunc *f = md_map_get(&c->methods, x->method);
        const char *args = args_for(d, &x->args, &f->params);
        const char *owner = c->abstract ? DF(d, "<dyn %s>", trait_name(d, c->name)) : x->cls;
        return dx(DF(d, "%s::%s(%s)%s", owner, ident(d, method_name(x->method)), args, q(x->fails)), A_);
    }
    case IR_SUPERCALL: {
        IrClass *owner = NULL;
        IrFunc *f = NULL;
        ir_find_method(d->m, x->base, x->method, &owner, &f);
        const char *args = args_for(d, &x->args, &f->params);
        return dx(DF(d, "self.super_%s_%s(%s)%s", owner->name, x->method, args, q(x->fails)), A_);
    }
    case IR_BUILTIN: return builtin(d, x);
    case IR_BUILTINMETHOD: return bmethod(d, x);
    case IR_BINOP: {
        const char *s = binop(d, x->op, x->left, x->right, x->ty);
        bool simple = (IS(x->op, "+") || IS(x->op, "-") || IS(x->op, "*")) && !kit_one_call(s, "mdc::") &&
                      !kit_one_call(s, "format!");
        return dx(s, simple ? kit_prec(x->op) : A_);
    }
    case IR_COMPARE: return compare(d, x);
    case IR_BOOLOP: {
        int p = kit_prec(x->op);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->values.count; ++i) md_vec_push(&parts, e(d, x->values.items[i], p + 1));
        DEx out = dx(join(d, &parts, IS(x->op, "and") ? " && " : " || "), p);
        md_vec_free(&parts);
        return out;
    }
    case IR_NOT: return dx(DF(d, "!%s", e(d, x->operand, A_)), PREC_NOT);
    case IR_NEG:
        if (ir_teq(x->ty, T_INT)) return dx(DF(d, "mdc::isub(0, %s)", own(d, x->operand)), A_);
        return dx(DF(d, "-%s", wrap(d, own(d, x->operand), x->operand, A_)), PREC_NEG);
    case IR_IFEXP: {
        const char *c = e(d, x->cond, 0), *a = own(d, x->then_x);
        return dx(DF(d, "if %s { %s } else { %s }", c, a, own(d, x->else_x)), A_);
    }
    case IR_SLICE: {
        const char *lo = x->lo ? DF(d, "Some(%s)", own(d, x->lo)) : "None";
        const char *hi = x->hi ? DF(d, "Some(%s)", own(d, x->hi)) : "None";
        if (IS(x->recv, "str")) return dx(DF(d, "mdc::slice_str(%s, %s, %s)", sref(d, x->obj), lo, hi), A_);
        return dx(DF(d, "mdc::slice(%s, %s, %s)", ref_(d, x->obj, false), lo, hi), A_);
    }
    case IR_LISTLIT: {
        if (!x->elems.count) return dx("Vec::new()", A_);
        IrStrs vs = {0};
        for (size_t i = 0; i < x->elems.count; ++i) md_vec_push(&vs, own(d, x->elems.items[i]));
        DEx out = dx(DF(d, "vec![%s]", join(d, &vs, ", ")), A_);
        md_vec_free(&vs);
        return out;
    }
    case IR_SETLIT: {
        if (!x->elems.count) return dx("mdc::Set::new()", A_);
        IrStrs vs = {0};
        for (size_t i = 0; i < x->elems.count; ++i) md_vec_push(&vs, own(d, x->elems.items[i]));
        DEx out = dx(DF(d, "mdc::Set::from([%s])", join(d, &vs, ", ")), A_);
        md_vec_free(&vs);
        return out;
    }
    case IR_DICTLIT: {
        if (!x->keys.count) return dx("mdc::Dict::new()", A_);
        IrStrs pairs = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = own(d, x->keys.items[i]);
            md_vec_push(&pairs, DF(d, "(%s, %s)", k, own(d, x->values.items[i])));
        }
        DEx out = dx(DF(d, "mdc::Dict::from(vec![%s])", join(d, &pairs, ", ")), A_);
        md_vec_free(&pairs);
        return out;
    }
    case IR_FSTRING: return dx(format_call(d, "format", &x->parts), A_);
    case IR_ISNONE: return dx(DF(d, "%s.%s()", ref_(d, x->operand, true), x->negate ? "is_some" : "is_none"), A_);
    case IR_UNWRAP: return dx(own(d, x), A_);
    case IR_UPCAST: {
        const IrType *src = x->operand->ty;
        const char *target = t(d, x->ty);
        if (is_record_t(d, src)) return dx(DF(d, "(Rc::new(RefCell::new(%s)) as %s)", own(d, x->operand), target), A_);
        return dx(DF(d, "(%s as %s)", own(d, x->operand), target), A_);
    }
    case IR_LISTCOMP: {
        bool str = ir_teq(x->iter->ty, T_STR);
        const char *it = str ? DF(d, "%s.chars().map(|c| c.to_string())", sref(d, x->iter))
                             : DF(d, "%s.iter()", ref_(d, x->iter, true));
        if (!str) add(&r->refvars, x->var);
        const char *cond = x->cond ? e(d, x->cond, 0) : NULL;
        const char *elem = own(d, x->elem);
        md_map_remove(&r->refvars, x->var);
        const char *body = DF(d, "out.push(%s);", elem);
        if (cond && *cond) body = DF(d, "if %s { %s }", cond, body);
        return dx(DF(d, "{ let mut out: %s = Vec::new(); for %s in %s { %s } out }", t(d, x->ty), ident(d, x->var), it,
                     body),
                  A_);
    }
    case IR_ERRORMESSAGE: return dx(DF(d, "%s.message.clone()", ident(d, x->var)), A_);
    case IR_LAMBDA: return dx(closure(d, x), A_);
    case IR_CALLVALUE: {
        IrStrs as = {0};
        for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&as, own(d, x->args.items[i]));
        const char *args = join(d, &as, ", ");
        md_vec_free(&as);
        IrNode *fn = x->callee;
        if (fn->k == IR_NAME) return dx(DF(d, "%s(%s)", ident(d, fn->id), args), A_);
        if (fn->k == IR_FIELDGET && is_self(fn->obj)) return dx(DF(d, "(self.%s)(%s)", ident(d, fn->name), args), A_);
        /* take the function out first, so no borrow of its object is held while it runs */
        return dx(DF(d, "({ let f = %s; f })(%s)", own(d, fn), args), A_);
    }
    case IR_COPYOF: return dx(own(d, x->operand), A_);
    default: break;
    }
    dyn_unimplemented(d, "expression");
}

static DEx e_(Dyn *d, IrNode *x) {
    DEx r = e_plain(d, x);
    return taken(d, x) && !one_block(r.s) ? dx(DF(d, "{ let v = %s; v }", r.s), A_) : r;
}

/* ------------------------------------------------------------------------------------------------ statements */

static void block(Dyn *d, const IrList *stmts);

static void indented(Dyn *d, const IrList *body) {
    kw_in(d->w);
    block(d, body);
    kw_out(d->w);
}

/* Does this statement (not its nested blocks) borrow an object mutably? */
static bool mutates_objects(Dyn *d, IrNode *s) {
    IrNode *exprs[3];
    size_t n = 0;
    switch (s->k) {
    case IR_VARDECL: exprs[n++] = s->value; break;
    case IR_ASSIGN:
    case IR_AUGASSIGN: exprs[n++] = s->target; exprs[n++] = s->value; break;
    case IR_UNPACK: exprs[n++] = s->value; break;
    case IR_EXPRSTMT: exprs[n++] = s->expr; break;
    case IR_IF:
    case IR_WHILE: exprs[n++] = s->cond; break;
    case IR_FORRANGE: exprs[n++] = s->start; exprs[n++] = s->stop; exprs[n++] = s->step; break;
    case IR_FOREACH: exprs[n++] = s->iter; break;
    case IR_RETURN: exprs[n++] = s->value; break;
    case IR_ASSERT: exprs[n++] = s->cond; exprs[n++] = s->msg; break;
    case IR_RAISE: exprs[n++] = s->msg; break;
    case IR_MATCH: exprs[n++] = s->subject; break;
    default: break;
    }
    IrList nodes = {0};
    ir_walk(exprs, n, &nodes);
    int count = 0;
    for (size_t i = 0; i < nodes.count; ++i) {
        IrNode *x = nodes.items[i];
        if (x->k == IR_METHODCALL && x->mutates && is_object(d, x->obj->ty) && !is_self(x->obj)) ++count;
        if ((x->k == IR_METHODCALL || x->k == IR_FIELDGET) && is_object(d, x->obj->ty)) ++count;
    }
    md_vec_free(&nodes);
    return count > 1;
}

static void assign(Dyn *d, IrNode *target, const char *value) {
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *o = lval(d, target->obj);
        bool shared = strstr(o, ".borrow_mut()") && strstr(value, ".borrow");
        if (shared) {                                  /* the value first: it may borrow the object being changed */
            DW(d, "{");
            DW(d, DF(d, "    let mdc_value = %s;", value));
            DW(d, DF(d, "    %s.set(%s, mdc_value);", o, own(d, target->index)));
            DW(d, "}");
        } else {
            DW(d, DF(d, "%s.set(%s, %s);", o, own(d, target->index), value));
        }
        return;
    }
    const char *place_ = lval(d, target);
    if (strstr(place_, ".borrow_mut()") && strstr(value, ".borrow")) {
        /* the value borrows an object until the statement ends, which may be the one being changed
         * (`node.left = insert(node.left, k)`): compute it first */
        DW(d, "{");
        DW(d, DF(d, "    let mdc_value = %s;", value));
        DW(d, DF(d, "    %s = mdc_value;", place_));
        DW(d, "}");
    } else {
        DW(d, DF(d, "%s = %s;", place_, value));
    }
}

/* The target with every index that reads an object put in a variable first: the object being changed is borrowed while
 * the index is evaluated. */
static IrNode *settled(Dyn *d, IrNode *x, bool *open) {
    if (x->k != IR_INDEX && x->k != IR_FIELDGET) return x;
    IrNode *obj = settled(d, x->obj, open), *index = x->index;
    if (index && strstr(own(d, index), ".borrow")) {
        if (!*open) {
            DW(d, "{");
            kw_in(d->w);
            *open = true;
        }
        const char *name = DF(d, "mdc_at%zu", d->w->lines.count);
        DW(d, DF(d, "let %s = %s;", name, own(d, x->index)));
        index = ir_node(d->A, IR_NAME, x->line, x->index->ty);
        index->id = name;
        index->kind = "local";
    }
    if (obj == x->obj && index == x->index) return x;
    IrNode *now = ir_clone(d->A, x);
    now->obj = obj;
    now->index = index;
    return now;
}

/* A loop over a field of self whose body calls nothing: Rust sees that the fields it changes are other ones. */
static bool own_loop(const IrNode *s) {
    if (s->iter->k != IR_FIELDGET || !is_self(s->iter->obj)) return false;
    IrList nodes = {0};
    ir_walk(s->body.items, s->body.count, &nodes);
    bool calls = false;
    for (size_t i = 0; i < nodes.count && !calls; ++i) {
        IrKind k = nodes.items[i]->k;
        calls = k == IR_CALL || k == IR_METHODCALL || k == IR_STATICCALL || k == IR_SUPERCALL || k == IR_CALLVALUE;
    }
    md_vec_free(&nodes);
    return !calls;
}

static void stmt_(Dyn *d, IrNode *s) {
    Rs *r = RS(d);
    if ((s->k == IR_ASSIGN || s->k == IR_AUGASSIGN) && s->target->k != IR_NAME) {
        bool open = false;
        IrNode *target = settled(d, s->target, &open);
        if (open) {
            IrNode *now = md_alloc(d->A, sizeof *now);
            *now = *s;
            now->target = target;
            stmt_(d, now);
            kw_out(d->w);
            DW(d, "}");
            return;
        }
    }
    switch (s->k) {
    case IR_VARDECL:
        DW(d, DF(d, "let %s%s: %s = %s;", s->mutable_ ? "mut " : "", ident(d, s->name), t(d, s->vtype), own(d, s->value)));
        break;
    case IR_ASSIGN: assign(d, s->target, own(d, s->value)); break;
    case IR_AUGASSIGN: {
        IrNode *tg = s->target;
        bool simple = IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*");
        if (simple && !ir_teq(tg->ty, T_INT) && is_copy(d, tg->ty)) {
            const char *l = lval(d, tg);
            DW(d, DF(d, "%s %s= %s;", l, s->op, own(d, s->value)));
        } else if (IS(s->op, "+") && ir_teq(tg->ty, T_STR)) {
            const char *l = lval(d, tg), *more = sref(d, s->value);
            if (strstr(l, ".borrow_mut()") && strstr(more, ".borrow")) {
                DW(d, "{");
                DW(d, DF(d, "    let mdc_value = %s;", own(d, s->value)));
                DW(d, DF(d, "    %s.push_str(mdc_value.as_str());", l));
                DW(d, "}");
            } else {
                DW(d, DF(d, "%s.push_str(%s);", l, more));
            }
        } else if (IS(s->op, "+") && tg->ty->kind == TY_LIST) {
            const char *l = lval(d, tg), *more = own(d, s->value);
            if (strstr(l, ".borrow_mut()") && strstr(more, ".borrow")) {
                DW(d, "{");
                DW(d, DF(d, "    let mdc_value = %s;", more));
                DW(d, DF(d, "    %s.extend(mdc_value);", l));
                DW(d, "}");
            } else {
                DW(d, DF(d, "%s.extend(%s);", l, more));
            }
        } else {
            assign(d, tg, binop(d, s->op, tg, s->value, tg->ty));
        }
        break;
    }
    case IR_EXPRSTMT: DW(d, DF(d, "%s;", e(d, s->expr, 0))); break;
    case IR_IF: {
        DW(d, DF(d, "if %s {", e(d, s->cond, 0)));
        indented(d, &s->then);
        const IrList *rest = &s->orelse;
        while (rest->count == 1 && rest->items[0]->k == IR_IF) {
            kw_source(d->w, "//", d->spec, rest->items[0]->line);
            DW(d, DF(d, "} else if %s {", e(d, rest->items[0]->cond, 0)));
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
    case IR_WHILE: {
        bool forever = s->cond->k == IR_CONST && s->cond->cv == CV_BOOL && s->cond->b;
        DW(d, forever ? "loop {" : DF(d, "while %s {", e(d, s->cond, 0)));
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_FORRANGE: {
        const char *v = ident(d, s->var);
        const char *a = own(d, s->start), *b = own(d, s->stop);
        /* literal ends alone would make Rust infer i32: a start past it says i64 */
        if (s->start->k == IR_CONST && s->start->cv == CV_INT && s->start->i > INT32_MAX) a = DF(d, "%s_i64", a);
        const char *head;
        if (s->has_step_const && s->step_const == 1) head = DF(d, "%s..%s", a, b);
        else if (s->has_step_const && s->step_const > 0) head = DF(d, "(%s..%s).step_by(%lld)", a, b, (long long)s->step_const);
        else head = DF(d, "mdc::range(%s, %s, %s)", a, b, own(d, s->step));
        /* `mut`: a new value given to the variable lasts until the next step, as in Python */
        DW(d, DF(d, "for %s%s in %s {", kit_range_hidden(s) ? "mut " : "", v, head));
        indented(d, &s->body);
        DW(d, "}");
        break;
    }
    case IR_FOREACH: {
        const char *v0 = ident(d, s->vars.items[0]);
        if (own_loop(s)) md_map_remove(&d->order.shared, DF(d, "%p", (const void *)s->iter));
        if (IS(s->kind, "list")) {
            DW(d, DF(d, "for %s in %s.iter() {", v0, ref_(d, s->iter, true)));
            add(&r->refvars, s->vars.items[0]);
        } else if (IS(s->kind, "str")) {
            DW(d, DF(d, "for %s in %s.chars().map(|c| c.to_string()) {", v0, sref(d, s->iter)));
        } else if (IS(s->kind, "keys")) {
            DW(d, DF(d, "for %s in %s.keys() {", v0, ref_(d, s->iter, true)));
        } else if (IS(s->kind, "values")) {
            DW(d, DF(d, "for %s in %s.values() {", v0, ref_(d, s->iter, true)));
        } else {
            DW(d, DF(d, "for (%s, %s) in %s.items() {", v0, ident(d, s->vars.items[1]), ref_(d, s->iter, true)));
        }
        indented(d, &s->body);
        if (IS(s->kind, "list")) md_map_remove(&r->refvars, s->vars.items[0]);
        DW(d, "}");
        break;
    }
    case IR_BREAK: DW(d, "break;"); break;
    case IR_CONTINUE: DW(d, "continue;"); break;
    case IR_RETURN:
        if (!s->value) {
            DW(d, r->failing ? "return Ok(());" : "return;");
        } else {
            IrNode *v = s->value;
            const char *val = v->k == IR_NAME && IS(v->kind, "local") ? ident(d, v->id) : own(d, v);
            DW(d, DF(d, r->failing ? "return Ok(%s);" : "return %s;", val));
        }
        break;
    case IR_ASSERT:
        if (s->msg) {
            const char *c = e(d, s->cond, 0);
            DW(d, DF(d, "assert!(%s, \"assertion failed: {}\", %s);", c, own(d, s->msg)));
        } else {
            DW(d, DF(d, "assert!(%s, \"assertion failed\");", e(d, s->cond, 0)));
        }
        break;
    case IR_RAISE: DW(d, DF(d, "return Err(mdc::Error::new(%s));", own(d, s->msg))); break;
    case IR_TRY: {
        DW(d, "let attempt: Result<(), mdc::Error> = (|| -> Result<(), mdc::Error> {");
        kw_in(d->w);
        bool prev = r->failing;
        r->failing = true;
        block(d, &s->body);
        r->failing = prev;
        DW(d, "Ok(())");
        kw_out(d->w);
        DW(d, "})();");
        DW(d, DF(d, "if let Err(%s) = attempt {", s->var && *s->var ? ident(d, s->var) : "_"));
        indented(d, &s->handler);
        DW(d, "}");
        break;
    }
    case IR_MATCH: {
        DW(d, DF(d, "match %s {", own(d, s->subject)));
        for (size_t i = 0; i < s->cases.count; ++i) {
            const IrList *body = s->cases.items[i].body;
            bool seen = false;
            for (size_t j = 0; j < i && !seen; ++j) seen = s->cases.items[j].body == body;
            if (seen) continue;
            IrStrs pats = {0};
            for (size_t j = 0; j < s->cases.count; ++j) {
                if (s->cases.items[j].body != body) continue;
                const char *n = s->cases.items[j].name;
                md_vec_push(&pats, n ? DF(d, "%s::%s", s->enum_, n) : "_");
            }
            DW(d, DF(d, "%s => {", join(d, &pats, " | ")));
            md_vec_free(&pats);
            indented(d, body);
            DW(d, "}");
        }
        DW(d, "}");
        break;
    }
    default: dyn_unimplemented(d, "statement");
    }
}

static void stmt(Dyn *d, IrNode *s) {
    kw_source(d->w, "//", d->spec, s->line);
    Rs *r = RS(d);
    bool prev = r->isolate;
    r->isolate = mutates_objects(d, s);
    stmt_(d, s);
    r->isolate = prev;
}

static void block(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    for (size_t i = 0; i < flat.count; ++i) stmt(d, flat.items[i]);
    md_vec_free(&flat);
}

/* ------------------------------------------------------------------------------------------------ declarations */

static const char *method_sig(Dyn *d, const IrFunc *f, bool trait) {
    const char *name = method_name(f->name);
    IrStrs params = {0};
    if (!f->static_) md_vec_push(&params, f->mutates_self ? "&mut self" : "&self");
    for (size_t i = 0; i < f->params.count; ++i) {
        const IrParam *p = f->params.items[i];
        md_vec_push(&params, DF(d, "%s%s: %s", pmut(d, f, p), ident(d, p->name), param_t(d, p)));
    }
    const char *s = DF(d, "%sfn %s%s(%s)%s", trait ? "" : "pub ", ident(d, name), generics(d, &f->tparams),
                       join(d, &params, ", "), ret_t(d, f));
    md_vec_free(&params);
    return s;
}

/* Root base class first, c last. */
static void chain(Dyn *d, const IrClass *c, IrClassVec *out) {
    IrClassVec rev = {0};
    for (const IrClass *cur = c; cur; cur = cur->base ? cls(d, cur->base->name) : NULL) md_vec_push(&rev, (IrClass *)cur);
    for (size_t i = rev.count; i-- > 0;) md_vec_push(out, rev.items[i]);
    md_vec_free(&rev);
}

typedef struct { IrClass *owner; IrFunc *f; } Resolved;

/* Every method with a body that instances of c run: most-derived wins. */
static void resolved_methods(Dyn *d, const IrClass *c, MdMap *out) {
    IrClassVec ch = {0};
    chain(d, c, &ch);
    for (size_t i = 0; i < ch.count; ++i) {
        md_map_each(&ch.items[i]->methods, me) {
            IrFunc *f = me->value;
            if (!f->abstract || !md_map_has(out, f->name)) {
                Resolved *r = md_alloc(d->A, sizeof *r);
                r->owner = ch.items[i];
                r->f = f;
                md_map_set(out, f->name, r);
            }
        }
    }
    md_vec_free(&ch);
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

static void base_env(Dyn *d, const IrClass *c, const IrClass *target, MdMap *out) {
    MdMap env = {0};
    const IrClass *cur = c;
    while (cur && !IS(cur->name, target->name) && cur->base) {
        const IrClass *b = cls(d, cur->base->name);
        MdMap next = {0};
        for (size_t i = 0; i < b->tparams.count && i < cur->base->nargs; ++i)
            md_map_set(&next, b->tparams.items[i], (void *)ir_substitute(cur->base->args[i], &env));
        md_map_free(&env);
        env = next;
        cur = b;
    }
    *out = env;
}

static bool ends_with_return(const IrList *body) {
    if (!body->count) return false;
    IrKind k = body->items[body->count - 1]->k;
    return k == IR_RETURN || k == IR_RAISE;
}

static void set_params(Dyn *d, const IrFunc *f) {
    Rs *r = RS(d);
    memset(&r->byref, 0, sizeof r->byref);
    memset(&r->mutparams, 0, sizeof r->mutparams);
    memset(&r->refvars, 0, sizeof r->refvars);
    for (size_t i = 0; i < f->params.count; ++i) {
        const IrParam *p = f->params.items[i];
        if (!p->mut && !(is_copy(d, p->type) || is_shared(d, p->type))) add(&r->byref, p->name);
        if (p->mut) add(&r->mutparams, p->name);
    }
}

static void method_body(Dyn *d, const IrClass *c, const IrClass *owner, const IrFunc *f, const char *rename) {
    Rs *r = RS(d);
    /* copying an inherited body: map the base's type parameters to what c passes it */
    MdMap env = {0};
    if (!IS(owner->name, c->name) && owner->tparams.count) base_env(d, c, owner, &env);
    MdMap old_env = r->env, old_byref = r->byref, old_mut = r->mutparams, old_refvars = r->refvars;
    bool old_failing = r->failing;
    const IrClass *old_self = r->self_cls;
    r->env = env;
    r->self_cls = c;
    set_params(d, f);
    r->failing = f->fails;
    const char *sig = method_sig(d, f, false);
    if (rename) {
        const char *from = DF(d, "fn %s", ident(d, method_name(f->name)));
        const char *at = strstr(sig, from);
        if (at) sig = DF(d, "%.*sfn %s%s", (int)(at - sig), sig, rename, at + strlen(from));
    }
    if (IS(f->name, "__post_init__")) sig = kit_replace(d->A, sig, "&self", "&mut self");
    DW(d, DF(d, "%s {", sig));
    kw_in(d->w);
    shadow_params(d, f);
    block(d, &f->body);
    if (f->fails && ir_teq(f->ret, T_NONE) && !ends_with_return(&f->body)) DW(d, "Ok(())");
    kw_out(d->w);
    DW(d, "}");
    md_map_free(&r->env);
    md_map_free(&r->byref);
    md_map_free(&r->mutparams);
    md_map_free(&r->refvars);
    r->env = old_env;
    r->byref = old_byref;
    r->mutparams = old_mut;
    r->refvars = old_refvars;
    r->failing = old_failing;
    r->self_cls = old_self;
}

static void doc_lines(Dyn *d, const char *doc) {
    if (!doc) return;
    IrStrs lines = {0};
    kit_splitlines(d->A, doc, &lines);
    for (size_t i = 0; i < lines.count; ++i) DW(d, DF(d, "/// %s", lines.items[i]));
    md_vec_free(&lines);
}

/* `Container<T>`: a trait with its type arguments. */
static const char *trait_ref(Dyn *d, const IrType *ty) {
    const char *args = ty->nargs ? DF(d, "<%s>", type_list(d, ty->args, ty->nargs)) : "";
    return DF(d, "%s%s", trait_name(d, ty->name), args);
}

static void trait(Dyn *d, const IrClass *c) {
    IrStrs supers = {0};
    if (c->base) md_vec_push(&supers, trait_ref(d, c->base));
    for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&supers, trait_ref(d, c->interfaces.items[i]));
    if (!supers.count) md_vec_push(&supers, "mdc::Object");
    DW(d, DF(d, "pub trait %s%s: %s {", trait_name(d, c->name), generics(d, &c->tparams), join(d, &supers, " + ")));
    md_vec_free(&supers);
    kw_in(d->w);
    if (!ir_is_interface(c))
        for (size_t i = 0; i < c->fields.count; ++i) {
            const IrField *f = c->fields.items[i];
            DW(d, DF(d, "fn %s(&self) -> &%s;", f->name, t(d, f->type)));
            DW(d, DF(d, "fn %s_mut(&mut self) -> &mut %s;", f->name, t(d, f->type)));
        }
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (f->static_ || f->overrides || IS(f->name, "__str__")) continue;
        DW(d, DF(d, "%s;", method_sig(d, f, true)));
    }
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

/* The ancestor `name` of c, with type arguments in c's terms (IntStack seen as Container[int]). */
static const IrType *seen_walk(Dyn *d, const IrType *ty, const char *name) {
    if (IS(ty->name, name)) return ty;
    const IrClass *k = cls(d, ty->name);
    if (!k) return NULL;
    MdMap env = {0};
    for (size_t i = 0; i < k->tparams.count && i < ty->nargs; ++i) md_map_set(&env, k->tparams.items[i], (void *)ty->args[i]);
    const IrType *found = NULL;
    if (k->base) found = seen_walk(d, ir_substitute(k->base, &env), name);
    for (size_t i = 0; i < k->interfaces.count && !found; ++i)
        found = seen_walk(d, ir_substitute(k->interfaces.items[i], &env), name);
    md_map_free(&env);
    return found;
}

static const IrType *seen_as(Dyn *d, const IrClass *c, const char *name) {
    IrTypes args = {0};
    for (size_t i = 0; i < c->tparams.count; ++i) md_vec_push(&args, ir_var_t(c->tparams.items[i]));
    const IrType *self = ir_named(c->name, args.items, args.count);
    md_vec_free(&args);
    return seen_walk(d, self, name);
}

static const IrFunc *effective(Dyn *d, const IrClass *c, const IrFunc *f) {
    IrFunc *found = NULL;
    if (ir_find_method(d->m, c->name, f->name, NULL, &found) && !found->abstract) return found;
    return f;
}

/* impl Trait for Struct, for every polymorphic ancestor (and itself) and every interface. */
static void trait_impls(Dyn *d, const IrClass *c, const char *g, const char *gnames) {
    Rs *r = RS(d);
    IrStrs names = {0}, targets = {0};
    md_vec_push(&names, c->name);
    ir_ancestors(d->m, c->name, &names);
    for (size_t i = 0; i < names.count; ++i) {
        const IrClass *k = cls(d, names.items[i]);
        bool dup = false;
        for (size_t j = 0; j < targets.count && !dup; ++j) dup = IS(targets.items[j], names.items[i]);
        if (k && (ir_is_interface(k) || is_poly(d, names.items[i])) && !dup) md_vec_push(&targets, names.items[i]);
    }
    md_vec_free(&names);
    for (size_t ti = 0; ti < targets.count; ++ti) {
        const IrClass *k = cls(d, targets.items[ti]);
        const IrType *seen = seen_as(d, c, k->name);     /* Container<T> (or Container<i64>) as c implements it */
        MdMap saved = r->env, env = copy_set(&saved);
        for (size_t i = 0; i < k->tparams.count && i < seen->nargs; ++i)
            md_map_set(&env, k->tparams.items[i], (void *)seen->args[i]);
        r->env = env;
        DW(d, DF(d, "impl%s %s for %s%s {", g, trait_ref(d, seen), c->name, gnames));
        kw_in(d->w);
        if (!ir_is_interface(k))
            for (size_t i = 0; i < k->fields.count; ++i) {
                const IrField *f = k->fields.items[i];
                const char *ft = t(d, f->type), *n = ident(d, f->name);
                DW(d, DF(d, "fn %s(&self) -> &%s { &self.%s }", f->name, ft, n));
                DW(d, DF(d, "fn %s_mut(&mut self) -> &mut %s { &mut self.%s }", f->name, ft, n));
            }
        md_map_each(&k->methods, me) {
            const IrFunc *f = me->value;
            if (f->static_ || f->overrides || IS(f->name, "__str__")) continue;
            const char *sig = method_sig(d, effective(d, c, f), true);
            IrStrs as = {0};
            for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&as, ident(d, f->params.items[i]->name));
            const char *args = join(d, &as, ", ");
            md_vec_free(&as);
            DW(d, DF(d, "%s { %s::%s(self%s%s) }", sig, c->name, ident(d, method_name(f->name)), *args ? ", " : "", args));
        }
        kw_out(d->w);
        DW(d, "}");
        kw_empty(d->w);
        md_map_free(&r->env);
        r->env = saved;
    }
    md_vec_free(&targets);
}

static void object_impl(Dyn *d, const IrClass *c, const char *g, const char *gnames, const IrFields *fields) {
    DW(d, DF(d, "impl%s mdc::Object for %s%s {", g, c->name, gnames));
    kw_in(d->w);
    DW(d, "fn mdc_str(&self) -> String {");
    kw_in(d->w);
    if (ir_find_method(d->m, c->name, "__str__", NULL, NULL)) {
        DW(d, "self.mdc_str_user()");
    } else {
        IrStrs parts = {0}, args = {0};
        for (size_t i = 0; i < fields->count; ++i) {
            md_vec_push(&parts, DF(d, "%s={}", fields->items[i]->name));
            md_vec_push(&args, DF(d, "mdc::repr(&self.%s)", ident(d, fields->items[i]->name)));
        }
        const char *a = join(d, &args, ", ");
        DW(d, DF(d, "format!(\"%s(%s)\"%s%s)", c->name, join(d, &parts, ", "), *a ? ", " : "", a));
        md_vec_free(&parts);
        md_vec_free(&args);
    }
    kw_out(d->w);
    DW(d, "}");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

typedef struct { const char *owner, *method; } SuperTarget;
typedef MD_VEC(SuperTarget) SuperTargets;

static int super_cmp(const void *a, const void *b) {
    const SuperTarget *x = a, *y = b;
    int c = strcmp(x->owner, y->owner);
    return c ? c : strcmp(x->method, y->method);
}

/* (owner, method) of base implementations reached through super() from methods c runs. */
static void super_targets(Dyn *d, const IrClass *c, SuperTargets *out) {
    MdMap res = {0};
    resolved_methods(d, c, &res);
    MD_VEC(IrFunc *) todo = {0};
    MD_VEC(IrFunc *) seen = {0};
    md_map_each(&res, re) {
        Resolved *r = re->value;
        if (!r->f->abstract) md_vec_push(&todo, r->f);
    }
    md_map_free(&res);
    if (c->post_init) md_vec_push(&todo, c->post_init);
    while (todo.count) {
        IrFunc *f = todo.items[--todo.count];
        bool was = false;
        for (size_t i = 0; i < seen.count && !was; ++i) was = seen.items[i] == f;
        if (was) continue;
        md_vec_push(&seen, f);
        IrList nodes = {0};
        ir_walk(f->body.items, f->body.count, &nodes);
        for (size_t i = 0; i < nodes.count; ++i) {
            IrNode *n = nodes.items[i];
            if (n->k != IR_SUPERCALL) continue;
            IrClass *owner = NULL;
            IrFunc *m = NULL;
            if (!ir_find_method(d->m, n->base, n->method, &owner, &m)) continue;
            bool have = false;
            for (size_t j = 0; j < out->count && !have; ++j)
                have = IS(out->items[j].owner, owner->name) && IS(out->items[j].method, n->method);
            if (!have) md_vec_push(out, ((SuperTarget){owner->name, n->method}));
            md_vec_push(&todo, m);
        }
        md_vec_free(&nodes);
    }
    md_vec_free(&todo);
    md_vec_free(&seen);
    if (out->count) qsort(out->items, out->count, sizeof *out->items, super_cmp);
}

static const char *bound_of(Dyn *d, const IrField *f, double v) {
    const char *b = kit_bound(d->A, f, v);
    return ir_teq(f->type, T_INT) || strchr(b, '.') || strchr(b, 'e') ? b : DF(d, "%s.0", b);
}

static void constructor(Dyn *d, const IrClass *c, bool shared) {
    Rs *r = RS(d);
    IrFields order = {0};
    ctor_order(d, c, &order);
    IrStrs ps = {0};
    for (size_t i = 0; i < order.count; ++i)
        md_vec_push(&ps, DF(d, "%s: %s", ident(d, order.items[i]->name), t(d, order.items[i]->type)));
    md_vec_free(&order);
    const char *gnames = gnames_of(d, c);
    const char *made = shared ? DF(d, "Rc<RefCell<%s%s>>", c->name, gnames) : DF(d, "%s%s", c->name, gnames);
    const char *ret = c->ctor_fails ? DF(d, "Result<%s, mdc::Error>", made) : made;
    DW(d, DF(d, "pub fn new(%s) -> %s {", join(d, &ps, ", "), ret));
    md_vec_free(&ps);
    kw_in(d->w);
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    IrClassVec ch = {0};
    chain(d, c, &ch);
    bool post = false;
    for (size_t i = 0; i < ch.count; ++i) post = post || ch.items[i]->post_init;
    IrStrs names = {0};
    for (size_t i = 0; i < fields.count; ++i) md_vec_push(&names, ident(d, fields.items[i]->name));
    DW(d, DF(d, "let %sthis = %s { %s };", post ? "mut " : "", c->name, join(d, &names, ", ")));
    md_vec_free(&names);
    md_vec_free(&fields);
    bool prev_fail = r->failing;
    r->failing = c->ctor_fails;
    for (size_t k = 0; k < ch.count; ++k) {
        KitRules rs = {0};
        kit_rule_checks(d->A, ch.items[k], &rs);
        for (size_t i = 0; i < rs.count; ++i) {
            const IrField *f = rs.items[i].field;
            const char *kind = rs.items[i].kind;
            const char *v = DF(d, "this.%s", ident(d, f->name));
            const char *cond;
            if (IS(kind, "required")) cond = DF(d, "%s.is_empty()", v);
            else if (IS(kind, "lo")) cond = DF(d, "%s %s %s", v, f->lo_strict ? "<=" : "<", bound_of(d, f, f->lo));
            else if (IS(kind, "hi")) cond = DF(d, "%s %s %s", v, f->hi_strict ? ">=" : ">", bound_of(d, f, f->hi));
            else {
                IrStrs parts = {0};
                for (size_t j = 0; j < f->one_of.count; ++j)
                    md_vec_push(&parts, DF(d, "%s != %s", v, rs_str(d, f->one_of.items[j])));
                cond = join(d, &parts, " && ");
                md_vec_free(&parts);
            }
            DW(d, DF(d, "if %s {", cond));
            DW(d, DF(d, "    return Err(mdc::Error::new(%s));", rs_str(d, rs.items[i].message)));
            DW(d, "}");
        }
        md_vec_free(&rs);
    }
    for (size_t k = 0; k < ch.count; ++k)
        if (ch.items[k]->post_init)
            DW(d, DF(d, "this.post_init_%s()%s", ch.items[k]->name, ch.items[k]->post_init->fails ? "?;" : ";"));
    r->failing = prev_fail;
    const char *out = shared ? "Rc::new(RefCell::new(this))" : "this";
    DW(d, c->ctor_fails ? DF(d, "Ok(%s)", out) : out);
    kw_out(d->w);
    DW(d, "}");
    for (size_t k = 0; k < ch.count; ++k)
        if (ch.items[k]->post_init) {
            kw_empty(d->w);
            method_body(d, c, ch.items[k], ch.items[k]->post_init, DF(d, "post_init_%s", ch.items[k]->name));
        }
    md_vec_free(&ch);
}

static void struct_(Dyn *d, const IrClass *c) {
    const char *g = generics(d, &c->tparams), *gnames = gnames_of(d, c);
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    doc_lines(d, c->doc);
    DW(d, DF(d, "pub struct %s%s {", c->name, g));
    for (size_t i = 0; i < fields.count; ++i)
        DW(d, DF(d, "    pub %s: %s,", ident(d, fields.items[i]->name), t(d, fields.items[i]->type)));
    DW(d, "}");
    kw_empty(d->w);
    object_impl(d, c, g, gnames, &fields);
    /* constructor + methods */
    DW(d, DF(d, "impl%s %s%s {", g, c->name, gnames));
    kw_in(d->w);
    constructor(d, c, true);
    MdMap res = {0};
    resolved_methods(d, c, &res);
    md_map_each(&res, re) {
        Resolved *r = re->value;
        if (r->f->abstract) continue;
        kw_empty(d->w);
        method_body(d, c, r->owner, r->f, NULL);
    }
    md_map_free(&res);
    SuperTargets supers = {0};
    super_targets(d, c, &supers);
    for (size_t i = 0; i < supers.count; ++i) {
        const IrClass *owner = cls(d, supers.items[i].owner);
        kw_empty(d->w);
        method_body(d, c, owner, md_map_get(&owner->methods, supers.items[i].method),
                    DF(d, "super_%s_%s", supers.items[i].owner, supers.items[i].method));
    }
    md_vec_free(&supers);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    trait_impls(d, c, g, gnames);
    md_vec_free(&fields);
}

static void abstract_statics(Dyn *d, const IrClass *c) {
    const char *g = generics(d, &c->tparams), *gnames = gnames_of(d, c);
    DW(d, DF(d, "impl%s dyn %s%s {", g, trait_name(d, c->name), gnames));
    kw_in(d->w);
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (f->static_) method_body(d, c, c, f, NULL);
    }
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static void record(Dyn *d, const IrClass *c) {
    const char *g = generics(d, &c->tparams), *gnames = gnames_of(d, c);
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    doc_lines(d, c->doc);
    DW(d, "#[derive(Clone, Debug)]");
    DW(d, DF(d, "pub struct %s%s {", c->name, g));
    for (size_t i = 0; i < fields.count; ++i)
        DW(d, DF(d, "    pub %s: %s,", ident(d, fields.items[i]->name), t(d, fields.items[i]->type)));
    DW(d, "}");
    kw_empty(d->w);
    object_impl(d, c, g, gnames, &fields);
    DW(d, DF(d, "impl%s mdc::Value for %s%s {", g, c->name, gnames));
    DW(d, "    fn repr(&self) -> String {");
    DW(d, "        mdc::Object::mdc_str(self)");
    DW(d, "    }");
    DW(d, "    fn mdc_eq(&self, other: &Self) -> bool {");
    if (md_map_has(&c->methods, "__eq__")) {
        DW(d, "        self.op_eq(other)");
    } else if (fields.count) {
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            const char *n = ident(d, fields.items[i]->name);
            md_vec_push(&parts, DF(d, "mdc::eq(&self.%s, &other.%s)", n, n));
        }
        DW(d, DF(d, "        %s", join(d, &parts, " && ")));
        md_vec_free(&parts);
    } else {
        DW(d, "        true");
    }
    DW(d, "    }");
    DW(d, "}");
    kw_empty(d->w);
    DW(d, DF(d, "impl%s %s%s {", g, c->name, gnames));
    kw_in(d->w);
    constructor(d, c, false);
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (!IS(f->name, "__str__") && f->abstract) continue;
        kw_empty(d->w);
        method_body(d, c, c, f, NULL);
    }
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    for (size_t i = 0; i < sizeof OPS_TRAIT / sizeof *OPS_TRAIT; ++i) {
        const IrFunc *f = md_map_get(&c->methods, OPS_TRAIT[i][0]);
        if (!f || f->fails) continue;
        /* an operator that can fail is called as a method (`a.op_add(&b)?`): `impl Add` can't return a Result */
        const char *other = t(d, f->params.items[0]->type), *rt = t(d, f->ret);
        DW(d, DF(d, "impl%s std::ops::%s<%s> for %s%s {", g, OPS_TRAIT[i][1], other, c->name, gnames));
        DW(d, DF(d, "    type Output = %s;", rt));
        DW(d, DF(d, "    fn %s(self, other: %s) -> %s {", OPS_TRAIT[i][2], other, rt));
        DW(d, DF(d, "        self.%s(&other)", method_name(OPS_TRAIT[i][0])));
        DW(d, "    }");
        DW(d, "}");
        kw_empty(d->w);
    }
    trait_impls(d, c, g, gnames);
    md_vec_free(&fields);
}

static void func(Dyn *d, const IrFunc *f) {
    Rs *r = RS(d);
    md_map_free(&r->byref);
    md_map_free(&r->mutparams);
    md_map_free(&r->refvars);
    set_params(d, f);
    r->failing = f->fails;
    r->self_cls = NULL;
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i) {
        const IrParam *p = f->params.items[i];
        md_vec_push(&ps, DF(d, "%s%s: %s", pmut(d, f, p), ident(d, p->name), param_t(d, p)));
    }
    doc_lines(d, f->doc);
    DW(d, DF(d, "pub fn %s%s(%s)%s {", ident(d, f->name), generics(d, &f->tparams), join(d, &ps, ", "), ret_t(d, f)));
    md_vec_free(&ps);
    kw_in(d->w);
    shadow_params(d, f);
    block(d, &f->body);
    if (f->fails && ir_teq(f->ret, T_NONE) && !ends_with_return(&f->body)) DW(d, "Ok(())");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    for (size_t i = 0; i < dests->count; ++i) {
        const char *dest = dests->items[i];
        if (!md_ends_with(dest, ".rs")) continue;
        const char *slash = strrchr(dest, '/');
        const char *base = slash ? slash + 1 : dest;
        const char *stem = md_format(A, "%.*s", (int)strlen(base) - 3, base);
        md_vec_push(out, md_format(A, "mod %s;", stem));
        if (i == 0) md_vec_push(out, md_format(A, "use %s::{%s};", stem, kit_join(A, funcs, ", ")));
    }
}

static const KitPack PACK = {"rust", false, glue};

/* RefCell and Rc hold shared class instances. A module that uses neither leaves its import out: rustc warns about
 * an unused import, and the library build has no `allow` for it. */
static const char *trim_imports(Dyn *d, const char *text) {
    static const char *const imports[][3] = {{"use std::cell::RefCell;\n", "RefCell<", "RefCell::"},
                                             {"use std::rc::Rc;\n", "Rc<", "Rc::"}};
    for (size_t i = 0; i < 2; ++i) {
        const char *at = strstr(text, imports[i][0]);
        if (!at) continue;
        const char *rest = at + strlen(imports[i][0]);
        if (strstr(rest, imports[i][1]) || strstr(rest, imports[i][2])) continue;
        text = DF(d, "%.*s%s", (int)(at - text), text, rest);
    }
    const char *gap = strstr(text, "mod mdc;\n\n\n");   /* both left out: one blank line, not two */
    if (gap) text = DF(d, "%.*s%s", (int)(gap - text) + 10, text, gap + 11);
    return text;
}

static const char *module(Dyn *d, bool library) {
    const IrModule *m = d->m;
    Rs *r = RS(d);
    KWriter *w = d->w;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    if (!library) DW(d, DF(d, "// Build: rustc --edition 2021 -O main.rs -o %s", m->name));
    DW(d, "#![allow(non_camel_case_types, non_snake_case, dead_code, unused_mut, unused_variables, unused_parens, "
          "clippy::all)]");
    kw_empty(w);
    DW(d, library ? "pub mod mdc;" : "mod mdc;");
    kw_empty(w);
    DW(d, "use std::cell::RefCell;");
    DW(d, "use std::rc::Rc;");
    kw_empty(w);
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        kw_source(d->w, "//", d->spec, k->line);
        if (ir_teq(k->type, T_STR)) DW(d, DF(d, "const %s: &str = %s;", k->name, rs_str(d, k->value->s)));
        else if (is_copy(d, k->type)) DW(d, DF(d, "const %s: %s = %s;", k->name, t(d, k->type), e(d, k->value, 0)));
        else DW(d, DF(d, "fn %s() -> %s { %s }", k->name, t(d, k->type), own(d, k->value)));
    }
    if (m->consts.live) kw_empty(w);
    md_map_each(&m->enums, ee) {
        const IrEnum *en = ee->value;
        DW(d, "#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]");
        DW(d, DF(d, "pub enum %s {", en->name));
        for (size_t i = 0; i < en->members.count; ++i)
            DW(d, DF(d, "    %s = %lld,", en->members.items[i].name, (long long)en->members.items[i].value));
        DW(d, "}");
        kw_empty(w);
        DW(d, DF(d, "impl mdc::Value for %s {", en->name));
        DW(d, "    fn repr(&self) -> String {");
        DW(d, DF(d, "        format!(\"%s.{:?}\", self)", en->name));
        DW(d, "    }");
        DW(d, "    fn mdc_eq(&self, other: &Self) -> bool {");
        DW(d, "        self == other");
        DW(d, "    }");
        DW(d, "}");
        kw_empty(w);
    }
    IrClassVec order = {0};
    ir_class_order(m, &order);
    for (size_t i = 0; i < order.count; ++i)
        if (ir_is_interface(order.items[i]) || is_poly(d, order.items[i]->name)) trait(d, order.items[i]);
    for (size_t i = 0; i < order.count; ++i) {
        const IrClass *c = order.items[i];
        if (ir_is_interface(c)) continue;
        if (ir_is_record(c)) {
            record(d, c);
        } else if (!c->abstract) {
            struct_(d, c);
        } else {
            bool statics = false;
            md_map_each(&c->methods, me) statics = statics || ((IrFunc *)me->value)->static_;
            if (statics) abstract_statics(d, c);
        }
    }
    md_vec_free(&order);
    IrStrs top = {0}, native = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "//", NULL, false, &top, &native);
    for (size_t i = 0; i < native.count; ++i) DW(d, native.items[i]);
    md_vec_free(&top);
    md_vec_free(&native);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (f->native) continue;
        const char *saved_spec = d->spec;
        d->spec = kit_func_source(d->A, f, saved_spec);
        kw_source(d->w, "//", d->spec, f->line);
        func(d, f);
        d->spec = saved_spec;
    }
    if (library) return trim_imports(d, kw_text(w));
    DW(d, "fn run() -> Result<(), mdc::Error> {");
    kw_in(w);
    r->failing = true;
    md_map_free(&r->byref);
    md_map_free(&r->mutparams);
    md_map_free(&r->refvars);
    memset(&r->byref, 0, sizeof r->byref);
    memset(&r->mutparams, 0, sizeof r->mutparams);
    memset(&r->refvars, 0, sizeof r->refvars);
    block(d, &m->main);
    DW(d, "Ok(())");
    kw_out(w);
    DW(d, "}");
    kw_empty(w);
    DW(d, "fn main() {");
    kw_in(w);
    DW(d, "mdc::install_panic_hook();");
    DW(d, "if let Err(e) = run() {");
    DW(d, "    eprintln!(\"error: {}\", e.message);");
    DW(d, "    std::process::exit(1);");
    DW(d, "}");
    kw_out(w);
    DW(d, "}");
    return trim_imports(d, kw_text(w));
}

/* ------------------------------------------------------------------------------------------------ the pack */

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "main.rs", module(d, false));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.rs");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Rs *r = md_alloc(A, sizeof *r);
    memset(r, 0, sizeof *r);
    d->lang = r;
    d->indent_unit = "    ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
    kit_order(A, m, &d->order);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static void write_library(Dyn *d, const MdFiles *out) {
    bk_file(out, "lib.rs", module(d, true));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.rs");
}

ALGODOWN_GENERATOR_EXPORT bool ALGODOWN_LIBRARY_SYMBOL(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write_library);
}

static const char *native_sig_text(Dyn *d, const IrFunc *f) {
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i)
        md_vec_push(&ps, DF(d, "%s: %s", ident(d, f->params.items[i]->name), param_t(d, f->params.items[i])));
    const char *s = DF(d, "pub fn %s(%s)%s", ident(d, f->name), join(d, &ps, ", "), ret_t(d, f));
    md_vec_free(&ps);
    return s;
}

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, native_sig_text); }

static const char *const RUSTC[] = {"rustc", NULL};

static char *available(const MdHost *host) {
    char *rustc = bk_find_tool(host, RUSTC, NULL);
    if (!rustc) return bk_strdup("no rust toolchain on PATH");
    free(rustc);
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
    char *rustc = bk_find_tool(host, RUSTC, NULL);
    const char *tool = bk_keep(rustc ? rustc : "rustc");
    free(rustc);
    return (MdRunCommands){NULL,
                           bk_argv(tool, "--edition", "2021", "-O", "-A", "warnings", "main.rs", "-o", exe, NULL),
                           bk_argv(bk_keepf("%s/%s", out_dir, exe), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {"rs", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "rust", "Rust", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
