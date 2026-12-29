/* Algodown core -> Mojo 1.2+: `main.mojo` plus the runtime `mdc.mojo`, built with `mojo build`. A port of the
 * reference compiler's languages/mojo, which builds on the Zig pack's walk (../zig/walk.h): the pre-pass, names and
 * the expression kinds both write alike come from there, through the hooks in Zg.ops.
 *
 * - Classes are structs that live on the heap; a variable holds a pointer to one (`comptime CircleRef =
 *   Pointer[Circle, mdc.Heap]`), so `c[].radius` reads a field and `c[].area()` calls a method. A root class starts
 *   with the object header (`obj: mdc.Obj`: its class number and how to print and compare it); a subclass starts
 *   with its base (`base: Shape`), so a pointer to a circle is also a pointer to its Shape part. Calls through a
 *   base class or interface pick the method of the object's own class by its class number.
 * - Values are `Int`, `Float64`, `Bool`, `String`, enums (structs with `comptime` members) and pointers to
 *   structs. Inside lists, dicts, sets, optionals and generic code they are `mdc.Val` (`box(x)`, `item.int()`).
 * - Errors are Mojo errors: a function that can raise is `raises`, `raise Error(...)` and `try`/`except` work
 *   as in Python. Bugs (index out of range, ...) stop the program with `error: ...` and exit status 1.
 * - Lambdas become functions that read their captured values from the `mdc.Fn` they belong to; list
 *   comprehensions become functions that take the values they read.
 *
 * Mojo has no global variables: constants are `comptime` values, or functions when they hold a list.
 *
 * Mojo comes with pixi (`pixi add mojo`), conda or pip; Algodown finds `mojo` on PATH, under $MOJO_HOME or
 * $CONDA_PREFIX, or in a pixi environment in your home folder (~/<folder>/.pixi/envs/<env>). Linked .mojo files are
 * imported; their functions are the native functions. */
#include "../zig/walk.h"

#include "runtime_files.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

static const char *const M_KEYWORDS[] = {
    "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del",
    "elif", "else", "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal",
    "not", "or", "pass", "raise", "return", "try", "while", "with", "yield", "var", "ref", "mut", "out", "owned",
    "deinit", "inout", "fn", "struct", "trait", "alias", "comptime", "raises", "capturing", "read", "Self", "self",
    "match", "case", "type", "print", "len", "range", "min", "max", "abs", "String", "Int", "Float64", "Bool", "List",
    "Dict", "Pointer", "Error", "Never", "Tuple", "Span", "StringSlice", "Optional", "atof", "mdc", "box", "main",
    "run", "object", "int", "float", "str", "bool", "std", NULL};

/* members every class struct has: fields and methods can't take these names */
static const char *const M_GENERATED[] = {"ID", "new", "setup", "ptr", "obj", "base", "mdc_str", "mdc_eq", NULL};
static const char *const M_ENUM_GENERATED[] = {"value", "name", "to_val", NULL};

typedef struct {
    MdMap refnames;              /* class -> its pointer type's name */
    MdMap list_consts;           /* constants that are functions (they hold a list) */
    const char *self_var;        /* NULL: `self` is the struct (a method); else a pointer variable */
    int n_comp;
} Mj;

#define MJ(d) ((Mj *)ZG(d)->ext)

/* ------------------------------------------------------------------------------------------------ names and types */

static const char *mj_ident(Dyn *d, const char *name) {
    if (zin(M_KEYWORDS, name) || zstarts(name, "mdc") || zstarts(name, "__")) return DF(d, "%s_", name);
    return name;
}

static const char *mojo_str(Dyn *d, const char *s) { return zig_str(d, s); }

static const char *mj_mname(Dyn *d, const char *name) {
    const char *op = z_op_name(name);
    if (op) return op;
    const char *n = mj_ident(d, name);
    return zin(M_GENERATED, n) ? DF(d, "%s_", n) : n;
}

static const char *mj_fieldname(Dyn *d, const char *name) {
    const char *n = mj_ident(d, name);
    return zin(M_GENERATED, n) ? DF(d, "%s_", n) : n;
}

static const char *mj_member(Dyn *d, const char *name) {
    const char *n = mj_ident(d, name);
    return zin(M_ENUM_GENERATED, n) ? DF(d, "%s_", n) : n;
}

static const char *mj_ref(Dyn *d, const char *cname) { return md_map_get(&MJ(d)->refnames, cname); }

static const char *mj_zt(Dyn *d, const IrType *t) {
    if (!t) return ZVAL;
    if (ir_teq(t, T_INT)) return "Int";
    if (ir_teq(t, T_FLOAT)) return "Float64";
    if (ir_teq(t, T_BOOL)) return "Bool";
    if (ir_teq(t, T_STR)) return "String";
    if (ir_teq(t, T_NONE)) return "None";
    switch (t->kind) {
    case TY_LIST: return "mdc.MdcList";
    case TY_DICT: return "mdc.MdcDict";
    case TY_SET: return "mdc.MdcSet";
    case TY_FUNC: return "mdc.Fn";
    case TY_NAMED:
        if (zig_is_enum(d, t)) return zig_tname(d, t->name);
        if (md_map_has(&d->m->classes, t->name)) return mj_ref(d, t->name);
        return ZVAL;
    default: return ZVAL;
    }
}

static bool mj_comptime_ok(Dyn *d, const IrType *t) {
    return ir_teq(t, T_INT) || ir_teq(t, T_FLOAT) || ir_teq(t, T_BOOL) || ir_teq(t, T_STR) || zig_is_enum(d, t);
}

static const char *mj_sig(Dyn *d, const IrStrs *params, const IrType *ret, bool fails) {
    const char *r = ir_teq(ret, T_NONE) ? "" : DF(d, " -> %s", mj_zt(d, ret));
    return DF(d, "(%s)%s%s", kit_join(d->A, params, ", "), fails ? " raises" : "", r);
}

static IrStrs mj_param_decls(Dyn *d, const ZFn *info, const IrParams *params) {
    IrStrs out = {0};
    for (size_t i = 0; i < info->params.count && i < params->count; ++i) {
        const ZRec *rec = info->params.items[i];
        md_vec_push(&out, DF(d, "%s%s: %s", rec->reassigned ? "var " : "", rec->zig, mj_zt(d, params->items[i]->type)));
    }
    return out;
}

/* Something in expression x can raise an error. */
static bool mj_fails(const IrNode *x) {
    if (!x) return false;
    if (x->fails) return true;
    if (x->k == IR_LAMBDA) return false;
    IrList kids = {0};
    ir_children(x, &kids);
    bool out = false;
    for (size_t i = 0; i < kids.count && !out; ++i) out = mj_fails(kids.items[i]);
    md_vec_free(&kids);
    return out;
}

static DEx mj_guard(Dyn *d, const char *code, bool fails) {
    (void)d;
    (void)fails;
    return zdx(code, ZA);
}

/* ------------------------------------------------------------------------------------------------ conversions */

static const char *mj_box(Dyn *d, const char *code, const IrType *t) {
    const char *z = mj_zt(d, t);
    if (IS(z, ZVAL)) return code;
    if (zig_is_enum(d, t)) return DF(d, "%s.to_val()", code);
    if (t && t->kind == TY_NAMED && md_map_has(&d->m->classes, t->name)) return DF(d, "mdc.box_obj(%s)", code);
    return DF(d, "box(%s)", code);
}

static const char *mj_boxed(Dyn *d, const IrNode *x, const IrType *t) {
    if (!IS(mj_zt(d, t), ZVAL)) return mj_box(d, zig_cv(d, x, t, 0), t);
    return mj_box(d, zig_e(d, x, 0), x->ty);
}

static const char *mj_unbox(Dyn *d, const char *code, const IrType *t) {
    const char *z = mj_zt(d, t);
    if (IS(z, ZVAL)) return code;
    static const char *const fields[][2] = {{"Int", "int"}, {"Float64", "float"}, {"Bool", "bool"}, {"String", "str"},
                                            {"mdc.MdcList", "list"}, {"mdc.MdcDict", "dict"}, {"mdc.MdcSet", "set"},
                                            {"mdc.Fn", "fn"}};
    for (size_t i = 0; i < sizeof fields / sizeof *fields; ++i)
        if (IS(fields[i][0], z)) return DF(d, "%s.%s()", code, fields[i][1]);
    if (zig_is_enum(d, t)) return DF(d, "%s(%s.int())", zig_tname(d, t->name), code);
    if (t && t->kind == TY_NAMED && md_map_has(&d->m->classes, t->name)) return DF(d, "%s.obj[%s]()", code, zig_tname(d, t->name));
    return code;
}

static const char *mj_upcast(Dyn *d, const char *code, const char *src, const char *dst) {
    if (IS(src, dst)) return code;
    return DF(d, "%s.unsafe_bitcast[%s]()", code, zig_tname(d, dst));
}

static const char *mj_conv(Dyn *d, const char *code, const IrType *src, const IrType *dst) {
    const char *a = mj_zt(d, src), *b = mj_zt(d, dst);
    if (IS(a, b) || ir_teq(dst, T_NONE)) return code;
    if (IS(a, ZVAL)) return mj_unbox(d, code, dst);
    if (IS(b, ZVAL)) return mj_box(d, code, src);
    if (ir_teq(src, T_INT) && ir_teq(dst, T_FLOAT)) return DF(d, "Float64(%s)", code);
    if (src && dst && src->kind == TY_NAMED && dst->kind == TY_NAMED) return mj_upcast(d, code, src->name, dst->name);
    return code;
}

/* The struct an object expression points to. */
static const char *mj_deref(Dyn *d, const IrNode *x) {
    if (x->k == IR_NAME && IS(x->kind, "self")) return !MJ(d)->self_var ? "self" : DF(d, "%s[]", MJ(d)->self_var);
    return DF(d, "%s[]", zig_e(d, x, ZA));
}

/* ------------------------------------------------------------------------------------------------ expressions */

static DEx mj_const(Dyn *d, const IrNode *x) {
    switch (x->cv) {
    case CV_NONE: return zdx("mdc.Val()", ZA);
    case CV_BOOL: return zdx(x->b ? "True" : "False", ZA);
    case CV_INT:
        if (ir_teq(x->ty, T_FLOAT)) return zdx(kit_repr_float(d->A, (double)x->i), x->i < 0 ? ZUNARY : ZA);
        if (x->i == INT64_MIN) return zdx("mdc.INT_MIN", ZA);
        return zdx(DF(d, "%lld", (long long)x->i), x->i < 0 ? ZUNARY : ZA);
    case CV_FLOAT: {
        if (isinf(x->f)) return x->f > 0 ? zdx("mdc.inf()", ZA) : zdx("-mdc.inf()", ZUNARY);
        if (isnan(x->f)) return zdx("mdc.nan()", ZA);
        const char *r = kit_repr_float(d->A, x->f);
        if (!strchr(r, '.') && !strchr(r, 'e')) r = DF(d, "%s.0", r);
        return zdx(r, r[0] == '-' ? ZUNARY : ZA);
    }
    case CV_STR: return zdx(mojo_str(d, x->s), ZA);
    }
    return zdx("mdc.Val()", ZA);
}

static DEx mj_method_call(Dyn *d, const IrNode *x) {
    IrClass *owner = NULL;
    IrFunc *f = NULL;
    ir_find_method(d->m, x->cls, x->method, &owner, &f);
    const char *recv_t = x->obj->ty && x->obj->ty->kind == TY_NAMED ? x->obj->ty->name : x->cls;
    const char *recv, *name;
    if (ir_is_interface(owner)) {
        if (IS(recv_t, owner->name)) recv = mj_deref(d, x->obj);
        else recv = DF(d, "%s[]", mj_upcast(d, zig_e(d, x->obj, ZA), recv_t, owner->name));
        name = mj_mname(d, f->name);
    } else {
        recv = DF(d, "%s%s", mj_deref(d, x->obj), zig_bases(d, zig_depth(d, recv_t, owner->name)));
        name = zig_poly(d, x->cls) ? mj_mname(d, f->name) : zig_impl(d, owner->name, f);
    }
    const char *code = DF(d, "%s.%s(%s)", recv, name, zig_args(d, &f->params, &x->args));
    return zig_conv_p(d, code, ZA, f->ret, x->ty);
}

static DEx mj_binop(Dyn *d, const IrNode *x) {
    const char *op = x->op;
    const IrType *ty = x->ty;
    if (ir_teq(ty, T_STR)) {
        if (IS(op, "+")) {
            int p = PREC_ADD;
            const char *a = zig_e(d, x->left, p);
            return zdx(DF(d, "%s + %s", a, zig_e(d, x->right, p + 1)), p);
        }
        const IrNode *s = ir_teq(x->left->ty, T_STR) ? x->left : x->right;
        const IrNode *n = ir_teq(x->left->ty, T_STR) ? x->right : x->left;
        const char *sc = zig_e(d, s, 0);
        return zdx(DF(d, "mdc.repeat(%s, %s)", sc, zig_e(d, n, 0)), ZA);
    }
    if (ty->kind == TY_LIST) {
        const char *a = zig_e(d, x->left, ZA);
        return zdx(DF(d, "%s.concat(%s)", a, zig_e(d, x->right, 0)), ZA);
    }
    const IrType *t = ir_teq(ty, T_FLOAT) || IS(op, "/") ? T_FLOAT : ir_teq(ty, T_INT) ? T_INT : ty;
    bool is_int = ir_teq(t, T_INT);
    if (IS(op, "+") || IS(op, "-") || IS(op, "*")) {
        int p = kit_prec(op);
        const char *left = zig_cv(d, x->left, t, p);
        if ((is_int || ir_teq(t, T_FLOAT)) && x->left->k == IR_CONST)
            left = DF(d, "%s(%s)", mj_zt(d, t), left);   /* typed: literals alone are computed exactly, at compile time */
        return zdx(DF(d, "%s %s %s", left, op, zig_cv(d, x->right, t, p + 1)), p);
    }
    const char *a = zig_cv(d, x->left, t, 0);
    const char *b = zig_cv(d, x->right, t, 0);
    if (IS(op, "/")) return zdx(DF(d, "mdc.div(%s, %s)", a, b), ZA);
    if (IS(op, "//")) return zdx(DF(d, "mdc.%s(%s, %s)", is_int ? "floor_div" : "floor_div_float", a, b), ZA);
    if (IS(op, "%")) return zdx(DF(d, "mdc.%s(%s, %s)", is_int ? "mod" : "mod_float", a, b), ZA);
    if (IS(op, "**")) return zdx(is_int ? DF(d, "mdc.ipow(%s, %s)", a, b) : DF(d, "mdc.pow(%s, %s)", a, b), ZA);
    dyn_unimplemented(d, op);
}

static DEx mj_deep_eq(Dyn *d, const IrNode *x, const char *op) {
    const IrType *var_t = ir_var_t("T");
    const char *a = mj_boxed(d, x->left, var_t);
    const char *b = mj_boxed(d, x->right, var_t);
    return zdx(DF(d, "%smdc.eq(%s, %s)", IS(op, "!=") ? "not " : "", a, b), IS(op, "!=") ? PREC_NOT : ZA);
}

static DEx mj_compare(Dyn *d, const IrNode *x) {
    const char *op = x->op;
    const IrType *lt = x->left->ty, *rt_ = x->right->ty;
    int p = PREC_CMP;
    if (IS(op, "in") || IS(op, "not in")) {
        bool neg = IS(op, "not in");
        const char *code;
        if (ir_teq(rt_, T_STR)) {
            const char *r = zig_e(d, x->right, 0);
            code = DF(d, "mdc.contains(%s, %s)", r, zig_e(d, x->left, 0));
        } else if (rt_->kind == TY_DICT) {
            const char *r = zig_e(d, x->right, ZA);
            code = DF(d, "%s.has(%s)", r, mj_boxed(d, x->left, rt_->elem));
        } else {
            const char *r = zig_e(d, x->right, ZA);
            code = DF(d, "%s.%s(%s)", r, rt_->kind == TY_SET ? "has" : "contains", mj_boxed(d, x->left, rt_->elem));
        }
        return neg ? zdx(DF(d, "not %s", code), PREC_NOT) : zdx(code, ZA);
    }
    if ((IS(op, "==") || IS(op, "!=")) && (d->ops.deep(d, lt) || d->ops.deep(d, rt_))) return mj_deep_eq(d, x, op);
    if (zig_is_num(lt) && zig_is_num(rt_)) {
        const IrType *t = ir_teq(lt, T_FLOAT) || ir_teq(rt_, T_FLOAT) ? T_FLOAT : lt;
        const char *a = zig_cv(d, x->left, t, p + 1);
        return zdx(DF(d, "%s %s %s", a, op, zig_cv(d, x->right, t, p + 1)), p);
    }
    if (ir_teq(lt, T_STR) && ir_teq(rt_, T_STR)) {
        const char *a = zig_e(d, x->left, p + 1);
        return zdx(DF(d, "%s %s %s", a, op, zig_e(d, x->right, p + 1)), p);
    }
    if (zig_is_enum(d, lt) && zig_is_enum(d, rt_)) {
        if (IS(op, "==") || IS(op, "!=")) {
            const char *a = zig_e(d, x->left, p + 1);
            return zdx(DF(d, "%s %s %s", a, op, zig_e(d, x->right, p + 1)), p);
        }
        const char *a = zig_e(d, x->left, ZA);
        return zdx(DF(d, "%s.value %s %s.value", a, op, zig_e(d, x->right, ZA)), p);
    }
    if (IS(op, "==") || IS(op, "!=")) {
        if (IS(mj_zt(d, lt), ZVAL) || IS(mj_zt(d, rt_), ZVAL)) return mj_deep_eq(d, x, op);
        const char *a = zig_e(d, x->left, 0);
        return zdx(DF(d, "Int(%s) %s Int(%s)", a, op, zig_e(d, x->right, 0)), p);
    }
    dyn_unimplemented(d, DF(d, "compare %s", op));
}

static const char *mj_to_str(Dyn *d, const IrNode *x) {
    const IrType *t = x->ty;
    if (ir_teq(t, T_STR)) return zig_e(d, x, PREC_ADD + 1);
    if (ir_teq(t, T_INT)) return DF(d, "String(%s)", zig_e(d, x, 0));
    if (ir_teq(t, T_FLOAT)) return DF(d, "mdc.float_str(%s)", zig_e(d, x, 0));
    if (ir_teq(t, T_BOOL)) return DF(d, "mdc.bool_str(%s)", zig_e(d, x, 0));
    return DF(d, "mdc.str_(%s)", mj_boxed(d, x, ir_var_t("T")));
}

static const char *mj_fstring(Dyn *d, const IrParts *parts) {
    IrStrs out = {0};
    for (size_t i = 0; i < parts->count; ++i) {
        const IrPart *part = &parts->items[i];
        if (part->text) {
            if (*part->text) md_vec_push(&out, mojo_str(d, part->text));
        } else if (part->spec && *part->spec) {
            const char *v = zig_cv(d, part->expr, T_FLOAT, 0);
            md_vec_push(&out, DF(d, "mdc.fixed(%s, %d)", v, atoi(part->spec + 1)));
        } else {
            md_vec_push(&out, mj_to_str(d, part->expr));
        }
    }
    const char *s = out.count ? kit_join(d->A, &out, " + ") : "\"\"";
    md_vec_free(&out);
    return s;
}

static const char *mj_print_arg(Dyn *d, const IrNode *x) {
    if (ir_teq(x->ty, T_INT) || ir_teq(x->ty, T_BOOL) || ir_teq(x->ty, T_STR)) return zig_e(d, x, 0);
    return mj_to_str(d, x);
}

/* ------------------------------------------------------------------------------------------------ comprehensions and lambdas */

typedef struct {
    const char *pname;
    const IrType *ty;
    const char *value, *kind;
} MjCap;
typedef MD_VEC(MjCap) MjCaps;

static ZRec *mj_find_walk(Dyn *d, const IrNode *n, const char *name) {
    if (!n) return NULL;
    if ((n->k == IR_NAME && IS(n->id, name)) || (n->k == IR_ERRORMESSAGE && IS(n->var, name))) {
        ZRec *rec = md_map_get(&ZG(d)->info->ref, zpk(d, n));
        if (rec) return rec;
    }
    IrList kids = {0};
    ir_children(n, &kids);
    ZRec *found = NULL;
    for (size_t i = 0; i < kids.count && !found; ++i) found = mj_find_walk(d, kids.items[i], name);
    md_vec_free(&kids);
    return found;
}

/* (param name, type, value, kind) for the outer values a comprehension reads. */
static void mj_captured(Dyn *d, const IrNode *x, MjCaps *out) {
    MdMap free_ = {0};
    zfree_walk(d, x, NULL, &free_);
    MdMap seen = {0};
    md_map_each(&free_, fe) {
        const ZFree *fr = fe->value;
        if (IS(fr->kind, "self")) {
            const IrClass *now = ZG(d)->cls_now;
            const char *pname = zig_fresh(d, "this");
            const char *value = !MJ(d)->self_var ? "self.ptr()" : MJ(d)->self_var;
            md_vec_push(out, ((MjCap){pname, now ? ir_named(now->name, NULL, 0) : fr->ty, value, "self"}));
            continue;
        }
        ZRec *rec = mj_find_walk(d, x, fe->key);
        const char *pname = rec ? rec->zig : mj_ident(d, fe->key);
        if (md_map_has(&seen, pname)) continue;
        zset_add(&seen, pname);
        if (IS(fr->kind, "error")) md_vec_push(out, ((MjCap){pname, T_STR, DF(d, "String(%s)", pname), "error"}));
        else md_vec_push(out, ((MjCap){pname, fr->ty, pname, fr->kind}));
    }
    md_map_free(&free_);
    md_map_free(&seen);
}

/* The values a loop or comprehension goes over (a copy: the loop sees the items as they were). */
static const char *mj_source(Dyn *d, const IrNode *it) {
    const IrType *t = it->ty;
    if (ir_teq(t, T_STR)) return DF(d, "mdc.chars(%s).snapshot()", zig_e(d, it, 0));
    if (t->kind == TY_DICT) return DF(d, "%s.key_items()", zig_e(d, it, ZA));
    return DF(d, "%s.snapshot()", zig_e(d, it, ZA));
}

static const char *mj_listcomp(Dyn *d, const IrNode *x) {
    Zg *z = ZG(d);
    Mj *mj = MJ(d);
    mj->n_comp += 1;
    const char *name = DF(d, "comprehension%d", mj->n_comp);
    while (md_map_has(&z->top, name)) name = DF(d, "%s_", name);
    zset_add(&z->top, name);
    MjCaps caps = {0};
    mj_captured(d, x, &caps);
    ZRecs *recs = md_map_get(&z->info->loop, zpk(d, x));
    ZRec *rec = recs->items[0];
    const IrType *it = x->iter->ty;
    const IrType *elem_t = x->var_type ? x->var_type : (it->kind == TY_LIST || it->kind == TY_SET) ? it->elem : T_STR;
    KWriter *saved_w = d->w;
    const char *saved_self = mj->self_var;
    d->w = kw_new(d->A, d->indent_unit);
    KWriter *w = d->w;
    for (size_t i = 0; i < caps.count; ++i)
        if (IS(caps.items[i].kind, "self")) {
            mj->self_var = caps.items[i].pname;
            break;
        }
    IrStrs params = {0}, values = {0};
    for (size_t i = 0; i < caps.count; ++i) {
        const MjCap *c = &caps.items[i];
        md_vec_push(&params, DF(d, "%s: %s", c->pname, !IS(c->kind, "self") ? mj_zt(d, c->ty) : mj_ref(d, c->ty->name)));
        md_vec_push(&values, c->value);
    }
    bool fails = mj_fails(x->iter) || mj_fails(x->elem) || (x->cond && mj_fails(x->cond));
    const char *out = zig_fresh(d, "out");
    const char *item = zig_fresh(d, "item");
    kw_put(w, DF(d, "def %s(%s)%s -> mdc.MdcList:  # %s:%d: a list comprehension", name, kit_join(d->A, &params, ", "),
                 fails ? " raises" : "", d->spec, x->line));
    kw_in(w);
    kw_put(w, DF(d, "var %s = mdc.MdcList()", out));
    kw_put(w, DF(d, "for %s in %s:", item, mj_source(d, x->iter)));
    kw_in(w);
    if (!IS(rec->zig, "_")) kw_put(w, DF(d, "var %s = %s", rec->zig, mj_unbox(d, item, elem_t)));
    const char *add = DF(d, "%s.append(%s)", out, mj_boxed(d, x->elem, x->ty->elem));
    if (x->cond) {
        kw_put(w, DF(d, "if %s:", zig_e(d, x->cond, 0)));
        kw_put(w, DF(d, "    %s", add));
    } else {
        kw_put(w, add);
    }
    kw_out(w);
    kw_put(w, DF(d, "return %s", out));
    kw_out(w);
    IrStrs *lines = md_alloc(d->A, sizeof *lines);
    *lines = w->lines;
    md_vec_push(&z->lifted, lines);
    d->w = saved_w;
    mj->self_var = saved_self;
    const char *s = DF(d, "%s(%s)", name, kit_join(d->A, &values, ", "));
    md_vec_free(&caps);
    md_vec_free(&params);
    md_vec_free(&values);
    return s;
}

static const char *mj_func_ref(Dyn *d, const IrNode *x) {
    Zg *z = ZG(d);
    const IrFunc *f = md_map_get(&d->m->funcs, x->ref);
    const char *have = md_map_get(&z->refs, x->ref);
    if (have) return have;
    const char *fname = md_map_get(&z->fnames, x->ref);
    const char *name = DF(d, "%s_value", fname);
    while (md_map_has(&z->top, name)) name = DF(d, "%s_", name);
    zset_add(&z->top, name);
    md_map_set(&z->refs, x->ref, (void *)name);
    IrStrs args = {0};
    for (size_t i = 0; i < x->ty->nargs && i < f->params.count; ++i) {
        const IrType *pt = x->ty->args[i];
        md_vec_push(&args, mj_conv(d, mj_unbox(d, DF(d, "args[%zu]", i), pt), pt, f->params.items[i]->type));
    }
    const char *call = DF(d, "%s(%s)", fname, kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    IrStrs body = {0};
    if (ir_teq(f->ret, T_NONE)) {
        md_vec_push(&body, call);
        md_vec_push(&body, "return mdc.Val()");
    } else {
        md_vec_push(&body, DF(d, "return %s", mj_box(d, mj_conv(d, call, f->ret, x->ty->elem), x->ty->elem)));
    }
    IrStrs *lines = md_alloc(d->A, sizeof *lines);
    memset(lines, 0, sizeof *lines);
    md_vec_push(lines, DF(d, "def %s(env: List[mdc.Val], args: List[mdc.Val]) -> mdc.Val:  # %s used as a value", name, x->ref));
    if (f->fails) {
        md_vec_push(lines, "    try:");
        for (size_t i = 0; i < body.count; ++i) md_vec_push(lines, DF(d, "        %s", body.items[i]));
        md_vec_push(lines, "    except e:");
        md_vec_push(lines, "        mdc.panic(String(e))");
    } else {
        for (size_t i = 0; i < body.count; ++i) md_vec_push(lines, DF(d, "    %s", body.items[i]));
    }
    md_vec_free(&body);
    md_vec_push(&z->lifted, lines);
    return name;
}

static const char *mj_lambda(Dyn *d, const IrNode *x) {
    Zg *z = ZG(d);
    Mj *mj = MJ(d);
    if (x->ref) return DF(d, "mdc.Fn(%s)", mj_func_ref(d, x));
    ZLam *lam = md_map_get(&z->info->lambdas, zpk(d, x));
    ZCaps *caps = &lam->caps;
    ZFn *sub = lam->sub;
    z->n_lambda += 1;
    const char *name = DF(d, "lambda%d", z->n_lambda);
    while (md_map_has(&z->top, name)) name = DF(d, "%s_", name);
    zset_add(&z->top, name);
    IrStrs env = {0};
    md_vec_push(&env, name);
    for (size_t i = 0; i < caps->count; ++i) {
        const ZCap *c = &caps->items[i];
        if (IS(c->kind, "self")) md_vec_push(&env, mj_box(d, !mj->self_var ? "self.ptr()" : mj->self_var, c->ty));
        else if (IS(c->kind, "error")) md_vec_push(&env, DF(d, "box(String(%s))", c->rec ? c->rec->zig : mj_ident(d, c->name)));
        else md_vec_push(&env, mj_box(d, c->rec ? c->rec->zig : mj_ident(d, c->name), c->ty));
    }
    KWriter *saved_w = d->w;
    ZFn *saved_info = z->info;
    const IrType *saved_ret = z->ret_t;
    bool saved_fails = z->fails;
    const char *saved_raise = z->raise_to;
    MdMap *saved_labels = z->labels_used;
    const char *saved_self = mj->self_var;
    d->w = kw_new(d->A, d->indent_unit);
    zig_begin(d, sub, x->ty->elem, false);
    KWriter *w = d->w;
    size_t n_params = x->params.count;
    const char *env_name = zig_fresh(d, "env");
    const char *args_name = zig_fresh(d, "args");
    kw_put(w, DF(d, "def %s(%s: List[mdc.Val], %s: List[mdc.Val]) -> mdc.Val:  # %s:%d: a lambda", name, env_name, args_name,
                 d->spec, x->line));
    kw_in(w);
    size_t next = n_params;
    for (size_t i = 0; i < caps->count; ++i) {
        const ZCap *c = &caps->items[i];
        if (IS(c->kind, "self")) {
            mj->self_var = zig_fresh(d, "this");
            kw_put(w, DF(d, "var %s = %s", mj->self_var, mj_unbox(d, DF(d, "%s[%zu]", env_name, i), c->ty)));
            continue;
        }
        if (next >= sub->params.count) break;
        ZRec *r = sub->params.items[next++];
        const IrType *t = IS(c->kind, "error") ? T_STR : c->ty;
        kw_put(w, DF(d, "var %s = %s", r->zig, mj_unbox(d, DF(d, "%s[%zu]", env_name, i), t)));
    }
    for (size_t i = 0; i < n_params && i < sub->params.count; ++i) {
        ZRec *r = sub->params.items[i];
        if (IS(r->zig, "_")) continue;
        kw_put(w, DF(d, "var %s = %s", r->zig, mj_unbox(d, DF(d, "%s[%zu]", args_name, i), x->params.items[i]->type)));
    }
    if (ir_teq(x->ty->elem, T_NONE)) {
        const char *code = zig_e(d, x->lbody, 0);
        kw_put(w, DF(d, "%s%s", !ir_teq(x->lbody->ty, T_NONE) ? "_ = " : "", code));
        kw_put(w, "return mdc.Val()");
    } else {
        kw_put(w, DF(d, "return %s", mj_boxed(d, x->lbody, x->ty->elem)));
    }
    kw_out(w);
    IrStrs *lines = md_alloc(d->A, sizeof *lines);
    *lines = w->lines;
    md_vec_push(&z->lifted, lines);
    d->w = saved_w;
    z->info = saved_info;
    z->ret_t = saved_ret;
    z->fails = saved_fails;
    z->raise_to = saved_raise;
    z->labels_used = saved_labels;
    mj->self_var = saved_self;
    const char *s = DF(d, "mdc.Fn(%s)", kit_join(d->A, &env, ", "));
    md_vec_free(&env);
    return s;
}

/* ------------------------------------------------------------------------------------------------ built-ins */

static const char *mj_joined(Dyn *d, const IrList *xs) {
    IrStrs parts = {0};
    for (size_t i = 0; i < xs->count; ++i) md_vec_push(&parts, zig_e(d, xs->items[i], 0));
    const char *s = kit_join(d->A, &parts, ", ");
    md_vec_free(&parts);
    return s;
}

static DEx mj_builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "print")) {
        IrStrs parts = {0};
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&parts, mj_print_arg(d, a->items[i]));
        DEx r = zdx(DF(d, "print(%s)", kit_join(d->A, &parts, ", ")), ZA);
        md_vec_free(&parts);
        return r;
    }
    if (IS(n, "read_line")) return zdx("mdc.read_line()", ZA);
    if (IS(n, "arguments")) return zdx("mdc.arguments()", ZA);
    if (IS(n, "read_text")) return zdx(DF(d, "mdc.read_text(%s)", zig_e(d, a0, 0)), ZA);
    if (IS(n, "write_text")) return zdx(DF(d, "mdc.write_text(%s, %s)", zig_e(d, a0, 0), zig_e(d, a->items[1], 0)), ZA);
    if (IS(n, "file_exists")) return zdx(DF(d, "mdc.file_exists(%s)", zig_e(d, a0, 0)), ZA);
    if (IS(n, "len")) {
        if (ir_teq(a0->ty, T_STR)) return zdx(DF(d, "mdc.str_len(%s)", zig_e(d, a0, 0)), ZA);
        return zdx(DF(d, "%s.len()", zig_e(d, a0, ZA)), ZA);
    }
    if (IS(n, "repr")) return zdx(DF(d, "mdc.repr(%s)", mj_boxed(d, a0, ir_var_t("T"))), ZA);
    if (IS(n, "str")) return zdx(mj_to_str(d, a0), ir_teq(a0->ty, T_STR) ? PREC_ADD : ZA);
    if (IS(n, "int")) {
        const IrType *t = a0->ty;
        if (ir_teq(t, T_INT)) return ZG(d)->ops.e_(d, a0);
        if (ir_teq(t, T_STR)) return zdx(DF(d, "mdc.parse_int(%s)", zig_e(d, a0, 0)), ZA);
        if (ir_teq(t, T_BOOL)) return zdx(DF(d, "Int(%s)", zig_e(d, a0, 0)), ZA);
        return zdx(DF(d, "mdc.to_int(%s)", zig_e(d, a0, 0)), ZA);
    }
    if (IS(n, "float")) {
        const IrType *t = a0->ty;
        if (ir_teq(t, T_STR)) return zdx(DF(d, "mdc.parse_float(%s)", zig_e(d, a0, 0)), ZA);
        if (ir_teq(t, T_BOOL)) return zdx(DF(d, "Float64(Int(%s))", zig_e(d, a0, 0)), ZA);
        return zdx(zig_cv(d, a0, T_FLOAT, ZA), ZA);
    }
    if (IS(n, "abs")) {
        if (ir_teq(x->ty, T_INT)) return zdx(DF(d, "mdc.abs_int(%s)", zig_e(d, a0, 0)), ZA);
        return zdx(DF(d, "abs(%s)", zig_cv(d, a0, T_FLOAT, 0)), ZA);
    }
    if (IS(n, "enum_name")) return zdx(DF(d, "%s.name()", zig_e(d, a0, ZA)), ZA);
    if (IS(n, "enum_value")) return zdx(DF(d, "%s.value", zig_e(d, a0, ZA)), ZA);
    if (IS(n, "floor") || IS(n, "ceil")) {
        if (ir_teq(a0->ty, T_INT)) return ZG(d)->ops.e_(d, a0);
        return zdx(DF(d, "mdc.%s(%s)", n, zig_e(d, a0, 0)), ZA);
    }
    if (IS(n, "sqrt") || dyn_is_math(n)) {
        IrStrs vs = {0};
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&vs, zig_cv(d, a->items[i], T_FLOAT, 0));
        DEx r = zdx(DF(d, "mdc.%s(%s)", n, kit_join(d->A, &vs, ", ")), ZA);
        md_vec_free(&vs);
        return r;
    }
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return zdx(mj_unbox(d, DF(d, "mdc.%s_of(%s)", n, zig_e(d, a0, 0)), x->ty), ZA);
        if (ir_teq(x->ty, T_STR)) {
            const char *code = zig_e(d, a0, 0);
            for (size_t i = 1; i < a->count; ++i) code = DF(d, "mdc.%s_str(%s, %s)", n, code, zig_e(d, a->items[i], 0));
            return zdx(code, ZA);
        }
        const char *code = zig_cv(d, a0, x->ty, 0);
        for (size_t i = 1; i < a->count; ++i) code = DF(d, "%s(%s, %s)", n, code, zig_cv(d, a->items[i], x->ty, 0));
        return zdx(code, ZA);
    }
    if (IS(n, "sum")) return zdx(DF(d, "mdc.%s(%s)", ir_teq(x->ty, T_INT) ? "sum_int" : "sum_float", zig_e(d, a0, 0)), ZA);
    if (IS(n, "set")) {
        if (!a->count) return zdx("mdc.MdcSet()", ZA);
        if (a0->ty->kind == TY_SET) return zdx(DF(d, "%s.copy()", zig_e(d, a0, ZA)), ZA);
        return zdx(DF(d, "mdc.MdcSet.from_list(%s)", zig_e(d, a0, 0)), ZA);
    }
    if (IS(n, "set_items")) return zdx(DF(d, "%s.to_list()", zig_e(d, a0, ZA)), ZA);
    if (IS(n, "sorted_by")) {
        const char *rev = a->count > 2 ? zig_e(d, a->items[2], 0) : "False";
        const char *o = zig_e(d, a0, 0);
        return zdx(DF(d, "mdc.sorted_by(%s, %s, %s)", o, zig_e(d, a->items[1], 0), rev), ZA);
    }
    if (IS(n, "min_by") || IS(n, "max_by")) {
        const char *o = zig_e(d, a0, 0);
        return zdx(mj_unbox(d, DF(d, "mdc.%s(%s, %s)", n, o, zig_e(d, a->items[1], 0)), x->ty), ZA);
    }
    if (IS(n, "sorted")) return zdx(DF(d, "mdc.sorted(%s)", zig_e(d, a0, 0)), ZA);
    if (IS(n, "round")) {
        if (a->count == 2) {
            const char *v = zig_cv(d, a0, T_FLOAT, 0);
            return zdx(DF(d, "mdc.round_to(%s, %s)", v, zig_e(d, a->items[1], 0)), ZA);
        }
        return zdx(DF(d, "mdc.round_int(%s)", zig_cv(d, a0, T_FLOAT, 0)), ZA);
    }
    if (IS(n, "some")) return zdx(zig_cv(d, a0, x->ty, ZA), ZA);
    if (IS(n, "range")) {
        IrStrs vals = {0};
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&vals, zig_e(d, a->items[i], 0));
        if (vals.count == 1) {
            const char *only = vals.items[0];
            vals.count = 0;
            md_vec_push(&vals, "0");
            md_vec_push(&vals, only);
        }
        if (vals.count == 2) md_vec_push(&vals, "1");
        DEx r = zdx(DF(d, "mdc.range_list(%s)", kit_join(d->A, &vals, ", ")), ZA);
        md_vec_free(&vals);
        return r;
    }
    dyn_unimplemented(d, n);
}

static DEx mj_bmethod(Dyn *d, const IrNode *x) {
    const char *n = x->name, *recv = x->recv;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(recv, "str")) {
        const char *s = zig_e(d, x->obj, 0);
        if (IS(n, "split")) return zdx(a0 ? DF(d, "mdc.split(%s, %s)", s, zig_e(d, a0, 0)) : DF(d, "mdc.split_whitespace(%s)", s), ZA);
        if (IS(n, "join")) return zdx(DF(d, "mdc.join(%s, %s)", s, zig_e(d, a0, 0)), ZA);
        IrStrs parts = {0};
        md_vec_push(&parts, s);
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&parts, zig_e(d, a->items[i], 0));
        DEx r = zdx(DF(d, "mdc.%s(%s)", n, kit_join(d->A, &parts, ", ")), ZA);
        md_vec_free(&parts);
        return r;
    }
    const char *o = zig_e(d, x->obj, ZA);
    const IrType *t = x->obj->ty;
    if (IS(recv, "list")) {
        if (IS(n, "append")) return zdx(DF(d, "%s.append(%s)", o, mj_boxed(d, a0, t->elem)), ZA);
        if (IS(n, "insert")) {
            const char *i = zig_e(d, a0, 0);
            return zdx(DF(d, "%s.insert(%s, %s)", o, i, mj_boxed(d, a->items[1], t->elem)), ZA);
        }
        if (IS(n, "pop")) return zdx(mj_unbox(d, DF(d, "%s.pop(%s)", o, a0 ? zig_e(d, a0, 0) : ""), x->ty), ZA);
        if (IS(n, "index") || IS(n, "count") || IS(n, "remove")) return zdx(DF(d, "%s.%s(%s)", o, n, mj_boxed(d, a0, t->elem)), ZA);
        if (IS(n, "sort_by")) {
            const char *rev = a->count > 1 ? zig_e(d, a->items[1], 0) : "False";
            return zdx(DF(d, "%s.sort_by(%s, %s)", o, zig_e(d, a0, 0), rev), ZA);
        }
        return zdx(DF(d, "%s.%s(%s)", o, n, mj_joined(d, a)), ZA);
    }
    if (IS(recv, "dict")) {
        if (IS(n, "get")) {
            const char *dflt = a->count > 1 ? mj_boxed(d, a->items[1], t->value) : "mdc.Val()";
            return zdx(mj_unbox(d, DF(d, "%s.get(%s, %s)", o, mj_boxed(d, a0, t->elem), dflt), x->ty), ZA);
        }
        if (IS(n, "pop")) return zdx(mj_unbox(d, DF(d, "%s.pop(%s)", o, mj_boxed(d, a0, t->elem)), x->ty), ZA);
        return zdx(DF(d, "%s.%s()", o, n), ZA);
    }
    if (IS(recv, "set")) {
        if (IS(n, "add") || IS(n, "remove") || IS(n, "discard")) return zdx(DF(d, "%s.%s(%s)", o, n, mj_boxed(d, a0, t->elem)), ZA);
        return zdx(DF(d, "%s.%s(%s)", o, n, mj_joined(d, a)), ZA);
    }
    if (IS(n, "sort_by")) {
        const char *rev = a->count > 1 ? zig_e(d, a->items[1], 0) : "False";
        return zdx(DF(d, "%s.sort_by(%s, %s)", o, zig_e(d, a0, 0), rev), ZA);
    }
    dyn_unimplemented(d, DF(d, "%s.%s", recv, n));
}

static DEx mj_e_plain(Dyn *d, const IrNode *x) {
    Zg *z = ZG(d);
    Mj *mj = MJ(d);
    switch (x->k) {
    case IR_NAME: {
        if (IS(x->kind, "self")) return zdx(!mj->self_var ? "self.ptr()" : mj->self_var, ZA);
        if (IS(x->kind, "const")) return zdx(DF(d, "%s%s", mj_ident(d, x->id), md_map_has(&mj->list_consts, x->id) ? "()" : ""), ZA);
        ZRec *rec = md_map_get(&z->info->ref, zpk(d, x));
        return zdx(rec ? rec->zig : mj_ident(d, x->id), ZA);
    }
    case IR_FIELDGET: {
        const char *o = mj_deref(d, x->obj);
        return zdx(mj_conv(d, DF(d, "%s.%s", o, zig_fpath(d, x)), zig_field_type(d, x), x->ty), ZA);
    }
    case IR_ENUMMEMBER: return zdx(DF(d, "%s.%s", zig_tname(d, x->enum_), mj_member(d, x->member)), ZA);
    case IR_NEW: {
        IrFields order = {0};
        dyn_ctor_order(d, x->cls, &order);
        IrList nargs = {0};
        dyn_new_args(d, x, &nargs);
        IrStrs args = {0};
        for (size_t i = 0; i < nargs.count && i < order.count; ++i) md_vec_push(&args, zig_cv(d, nargs.items[i], order.items[i]->type, 0));
        DEx r = zdx(DF(d, "%s.new(%s)", zig_tname(d, x->cls), kit_join(d->A, &args, ", ")), ZA);
        md_vec_free(&order);
        md_vec_free(&nargs);
        md_vec_free(&args);
        return r;
    }
    case IR_SUPERCALL: {
        IrClass *owner = NULL;
        IrFunc *f = NULL;
        ir_find_method(d->m, x->base, x->method, &owner, &f);
        const char *recv = DF(d, "self%s", zig_bases(d, zig_depth(d, z->cls_now->name, owner->name)));
        const char *code = DF(d, "%s.%s(%s)", recv, zig_impl(d, owner->name, f), zig_args(d, &f->params, &x->args));
        return zig_conv_p(d, code, ZA, f->ret, x->ty);
    }
    case IR_NOT: return zdx(DF(d, "not %s", zig_e(d, x->operand, PREC_NOT)), PREC_NOT);
    case IR_NEG: {
        const IrNode *o = x->operand;
        if (o->k == IR_CONST && (o->cv == CV_INT || o->cv == CV_FLOAT)) {
            IrNode *c = ir_node(d->A, IR_CONST, x->line, x->ty);
            c->cv = o->cv;
            c->i = (int64_t)(0 - (uint64_t)o->i);
            c->f = -o->f;
            return mj_const(d, c);
        }
        return zdx(DF(d, "-%s", zig_cv(d, o, x->ty, ZUNARY)), ZUNARY);
    }
    case IR_ISNONE:
        return zdx(DF(d, "%s%s.is_none()", x->negate ? "not " : "", zig_e(d, x->operand, ZA)), x->negate ? PREC_NOT : ZA);
    case IR_IFEXP: {
        const char *a = zig_cv(d, x->then_x, x->ty, 1);
        const char *c = zig_e(d, x->cond, 1);
        return zdx(DF(d, "%s if %s else %s", a, c, zig_cv(d, x->else_x, x->ty, 1)), ZLOW);
    }
    case IR_INDEX: {
        const char *o = zig_e(d, x->obj, ZA);
        if (IS(x->recv, "str")) return zdx(DF(d, "mdc.char_at(%s, %s)", o, zig_e(d, x->index, 0)), ZA);
        if (IS(x->recv, "dict")) return zdx(mj_unbox(d, DF(d, "%s.get(%s)", o, mj_boxed(d, x->index, x->obj->ty->elem)), x->ty), ZA);
        return zdx(mj_unbox(d, DF(d, "%s.get(%s)", o, zig_e(d, x->index, 0)), x->ty), ZA);
    }
    case IR_SLICE: {
        const char *lo = x->lo ? zig_e(d, x->lo, 0) : "0";
        const char *hi = x->hi ? zig_e(d, x->hi, 0) : "mdc.END";
        if (IS(x->recv, "str")) return zdx(DF(d, "mdc.slice_str(%s, %s, %s)", zig_e(d, x->obj, 0), lo, hi), ZA);
        return zdx(DF(d, "%s.slice(%s, %s)", zig_e(d, x->obj, ZA), lo, hi), ZA);
    }
    case IR_LISTLIT:
    case IR_SETLIT: {
        bool list = x->k == IR_LISTLIT;
        if (!x->elems.count) return zdx(list ? "mdc.MdcList()" : "mdc.MdcSet()", ZA);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->elems.count; ++i) md_vec_push(&parts, mj_boxed(d, x->elems.items[i], x->ty->elem));
        DEx r = zdx(DF(d, "mdc.%s(%s)", list ? "list_of" : "set_of", kit_join(d->A, &parts, ", ")), ZA);
        md_vec_free(&parts);
        return r;
    }
    case IR_DICTLIT: {
        if (!x->keys.count) return zdx("mdc.MdcDict()", ZA);
        IrStrs kv = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = mj_boxed(d, x->keys.items[i], x->ty->elem);
            md_vec_push(&kv, DF(d, "%s, %s", k, mj_boxed(d, x->values.items[i], x->ty->value)));
        }
        DEx r = zdx(DF(d, "mdc.dict_of(%s)", kit_join(d->A, &kv, ", ")), ZA);
        md_vec_free(&kv);
        return r;
    }
    case IR_CALLVALUE: {
        const char *f = zig_e(d, x->callee, ZA);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->args.count && i < x->callee->ty->nargs; ++i)
            md_vec_push(&parts, mj_boxed(d, x->args.items[i], x->callee->ty->args[i]));
        const char *call = DF(d, "%s.call(%s)", f, kit_join(d->A, &parts, ", "));
        md_vec_free(&parts);
        return zdx(!ir_teq(x->ty, T_NONE) ? mj_unbox(d, call, x->ty) : call, ZA);
    }
    case IR_ERRORMESSAGE: {
        ZRec *rec = md_map_get(&z->info->ref, zpk(d, x));
        return zdx(DF(d, "String(%s)", rec ? rec->zig : mj_ident(d, x->var)), ZA);
    }
    case IR_COPYOF: {
        const IrType *t = x->ty;
        bool deep = (t->kind == TY_LIST && ir_is_collection(t->elem)) || (t->kind == TY_DICT && ir_is_collection(t->value));
        return zdx(DF(d, "%s.%s()", zig_e(d, x->operand, ZA), deep ? "deep_copy" : "copy"), ZA);
    }
    case IR_FSTRING: {
        const char *code = mj_fstring(d, &x->parts);
        return zdx(code, strstr(code, " + ") ? PREC_ADD : ZA);
    }
    case IR_BOOLOP: {
        int p = kit_prec(x->op);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->values.count; ++i) md_vec_push(&parts, zig_e(d, x->values.items[i], p + 1));
        DEx r = zdx(kit_join(d->A, &parts, DF(d, " %s ", x->op)), p);
        md_vec_free(&parts);
        return r;
    }
    default: return zig_e_(d, x);
    }
}

/* Mojo passes a reference to a field, so a later call that changes the field would show: `f(c[].n, c[].next())`. */
static DEx mj_e_(Dyn *d, const IrNode *x) {
    DEx r = mj_e_plain(d, x);
    return kit_marked(&d->order.reads, x) ? zdx(DF(d, "mdc.value_now(%s)", r.s), ZA) : r;
}

/* ------------------------------------------------------------------------------------------------ statements */

static void mj_block(Dyn *d, const IrList *stmts);

static bool mj_ends(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    bool out = false;
    if (flat.count) {
        const IrNode *s = flat.items[flat.count - 1];
        if (s->k == IR_MATCH) out = mj_ends(d, zig_lowered_match(d, s));
        else if (s->k == IR_RETURN || s->k == IR_RAISE) out = true;
        else if (s->k == IR_IF) out = s->orelse.count && mj_ends(d, &s->then) && mj_ends(d, &s->orelse);
    }
    md_vec_free(&flat);
    return out;
}

static const char *mj_place(Dyn *d, const IrNode *t) {
    if (t->k == IR_NAME) {
        if (IS(t->kind, "const")) return mj_ident(d, t->id);
        ZRec *rec = md_map_get(&ZG(d)->info->ref, zpk(d, t));
        return rec ? rec->zig : mj_ident(d, t->id);
    }
    if (t->k == IR_FIELDGET) {
        const char *o = mj_deref(d, t->obj);
        return DF(d, "%s.%s", o, zig_fpath(d, t));
    }
    dyn_unimplemented(d, "assignment target");
}

static void mj_assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX) {
        const char *o = zig_e(d, target->obj, ZA);
        const IrType *ot = target->obj->ty;
        if (IS(target->recv, "dict")) {
            const char *k = mj_boxed(d, target->index, ot->elem);
            DW(d, DF(d, "%s.put(%s, %s)", o, k, mj_boxed(d, value, ot->value)));
        } else {
            const char *i = zig_e(d, target->index, 0);
            DW(d, DF(d, "%s.set(%s, %s)", o, i, mj_boxed(d, value, ot->elem)));
        }
        return;
    }
    const IrType *t = target->k == IR_FIELDGET ? zig_field_type(d, target) : target->ty;
    const char *p = mj_place(d, target);
    DW(d, DF(d, "%s = %s", p, zig_cv(d, value, t, 0)));
}

static void mj_aug_assign(Dyn *d, const IrNode *s) {
    const IrNode *t = s->target;
    if (t->ty->kind == TY_LIST && IS(s->op, "+")) {
        const char *o = zig_e(d, t, ZA);
        DW(d, DF(d, "%s.extend(%s)", o, zig_e(d, s->value, 0)));
        return;
    }
    if (t->k == IR_INDEX) {
        mj_assign(d, t, zig_binop_node(d, s));
        return;
    }
    const IrType *declared = t->k == IR_FIELDGET ? zig_field_type(d, t) : t->ty;
    bool arith = (ir_teq(t->ty, T_INT) || ir_teq(t->ty, T_FLOAT)) && (IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*"));
    if (ir_teq(declared, t->ty) && (arith || (ir_teq(t->ty, T_STR) && IS(s->op, "+")))) {
        const char *p = mj_place(d, t);
        DW(d, DF(d, "%s %s= %s", p, s->op, zig_cv(d, s->value, t->ty, 0)));
        return;
    }
    mj_assign(d, t, zig_binop_node(d, s));
}

static bool mj_assigns(Dyn *d, const IrList *body, const char *name) {
    IrList flat = {0};
    kit_lower_unpack(body, &flat);
    bool found = false;
    for (size_t i = 0; i < flat.count; ++i) {
        const IrNode *s = flat.items[i];
        if ((s->k == IR_ASSIGN || s->k == IR_AUGASSIGN) && s->target->k == IR_NAME && IS(s->target->id, name)) found = true;
        if (s->k == IR_VARDECL && IS(s->name, name)) found = true;
        const IrList *lists[] = {&s->then, &s->orelse, &s->body, &s->handler};
        for (size_t j = 0; j < 4; ++j)
            if (mj_assigns(d, lists[j], name)) found = true;
        if (s->k == IR_MATCH && mj_assigns(d, zig_lowered_match(d, s), name)) found = true;
    }
    md_vec_free(&flat);
    return found;
}

static void mj_loop_body(Dyn *d, const IrList *body, const char *first) {
    kw_in(d->w);
    if (first) DW(d, first);
    mj_block(d, body);
    kw_out(d->w);
}

static void mj_for_range(Dyn *d, const IrNode *s) {
    ZRecs *recs = md_map_get(&ZG(d)->info->loop, zpk(d, s));
    ZRec *rec = recs->items[0];
    if (!s->has_step_const || kit_range_wraps(s)) {
        /* range() does not report a zero step, and its steps could wrap around past the end of Int: the runtime's
         * range does both */
        const char *src = DF(d, "mdc.range_list(%s, %s, %s).snapshot()", zig_cv(d, s->start, T_INT, 0),
                             zig_cv(d, s->stop, T_INT, 0),
                             s->step ? zig_cv(d, s->step, T_INT, 0) : DF(d, "%lld", (long long)s->step_const));
        if (IS(s->var, "_")) {
            DW(d, DF(d, "for _ in %s:", src));
            mj_loop_body(d, &s->body, NULL);
            return;
        }
        const char *item = zig_fresh(d, "item");
        DW(d, DF(d, "for %s in %s:", item, src));
        mj_loop_body(d, &s->body, DF(d, "var %s = %s", rec->zig, mj_unbox(d, item, T_INT)));
        return;
    }
    IrStrs args = {0};
    md_vec_push(&args, zig_cv(d, s->start, T_INT, 0));
    md_vec_push(&args, zig_cv(d, s->stop, T_INT, 0));
    if (s->step && !(s->has_step_const && s->step_const == 1)) md_vec_push(&args, zig_cv(d, s->step, T_INT, 0));
    const char *joined = args.count == 2 && IS(args.items[0], "0") ? args.items[1] : kit_join(d->A, &args, ", ");
    md_vec_free(&args);
    if (IS(s->var, "_")) {
        DW(d, DF(d, "for _ in range(%s):", joined));
        mj_loop_body(d, &s->body, NULL);
        return;
    }
    if (mj_assigns(d, &s->body, s->var)) {
        const char *it = zig_fresh(d, DF(d, "%s_", rec->zig));
        DW(d, DF(d, "for %s in range(%s):", it, joined));
        mj_loop_body(d, &s->body, DF(d, "var %s = %s", rec->zig, it));
        return;
    }
    DW(d, DF(d, "for %s in range(%s):", rec->zig, joined));
    mj_loop_body(d, &s->body, NULL);
}

static void mj_for_each(Dyn *d, const IrNode *s) {
    ZRecs *recs = md_map_get(&ZG(d)->info->loop, zpk(d, s));
    const IrType *t0 = s->var_types.count > 0 ? s->var_types.items[0] : NULL;
    if (IS(s->kind, "items")) {
        const char *dv = zig_e(d, s->iter, ZA);
        const char *keys = zig_fresh(d, "keys");
        const char *vals = zig_fresh(d, "values");
        const char *i = zig_fresh(d, "i");
        DW(d, DF(d, "var %s = %s.key_items()", keys, dv));
        DW(d, DF(d, "var %s = %s.value_items()", vals, dv));
        DW(d, DF(d, "for %s in range(len(%s)):", i, keys));
        kw_in(d->w);
        const char *srcs[] = {keys, vals};
        for (size_t j = 0; j < recs->count && j < 2; ++j) {
            ZRec *rec = recs->items[j];
            const IrType *t = s->var_types.count > j ? s->var_types.items[j] : NULL;
            if (!IS(rec->zig, "_")) DW(d, DF(d, "var %s = %s", rec->zig, mj_unbox(d, DF(d, "%s[%s]", srcs[j], i), t)));
        }
        mj_block(d, &s->body);
        kw_out(d->w);
        return;
    }
    const char *keys = DF(d, "%s.key_items()", zig_e(d, s->iter, ZA));
    const char *values = DF(d, "%s.value_items()", zig_e(d, s->iter, ZA));
    const char *src = IS(s->kind, "keys") ? keys : IS(s->kind, "values") ? values : mj_source(d, s->iter);
    ZRec *rec = recs->items[0];
    const IrType *it = s->iter->ty;
    const IrType *t = t0 ? t0 : (it->kind == TY_LIST || it->kind == TY_SET) ? it->elem : T_STR;
    if (IS(rec->zig, "_")) {
        DW(d, DF(d, "for _ in %s:", src));
        mj_loop_body(d, &s->body, NULL);
        return;
    }
    const char *item = zig_fresh(d, "item");
    DW(d, DF(d, "for %s in %s:", item, src));
    mj_loop_body(d, &s->body, DF(d, "var %s = %s", rec->zig, mj_unbox(d, item, t)));
}

static void mj_try(Dyn *d, const IrNode *s) {
    DW(d, DF(d, "try:  # %s:%d", d->spec, s->line));
    kw_in(d->w);
    mj_block(d, &s->body);
    kw_out(d->w);
    ZRec *rec = md_map_get(&ZG(d)->info->try_var, zpk(d, s));
    DW(d, rec && !IS(rec->zig, "_") ? DF(d, "except %s:", rec->zig) : "except:");
    kw_in(d->w);
    mj_block(d, &s->handler);
    kw_out(d->w);
}

static void mj_stmt(Dyn *d, const IrNode *s) {
    Zg *z = ZG(d);
    KWriter *w = d->w;
    switch (s->k) {
    case IR_VARDECL: {
        ZDecl *dc = md_map_get(&z->info->decl, zpk(d, s));
        const char *value = zig_cv(d, s->value, s->vtype, 0);
        if (IS(dc->rec->zig, "_")) DW(d, DF(d, "_ = %s", value));
        else if (dc->is_assign) DW(d, DF(d, "%s = %s", dc->rec->zig, value));
        else DW(d, DF(d, "var %s: %s = %s", dc->rec->zig, mj_zt(d, s->vtype), value));
        break;
    }
    case IR_ASSIGN: mj_assign(d, s->target, s->value); break;
    case IR_AUGASSIGN: mj_aug_assign(d, s); break;
    case IR_EXPRSTMT: {
        const char *code = zig_e(d, s->expr, 0);
        bool discard = !ir_teq(s->expr->ty, T_NONE) || s->expr->k == IR_CALLVALUE;
        DW(d, DF(d, "%s%s", discard ? "_ = " : "", code));
        break;
    }
    case IR_IF: {
        DW(d, DF(d, "if %s:", zig_e(d, s->cond, 0)));
        kw_in(w);
        mj_block(d, &s->then);
        kw_out(w);
        const IrList *rest = &s->orelse;
        while (rest->count == 1 && rest->items[0]->k == IR_IF) {
            DW(d, DF(d, "elif %s:", zig_e(d, rest->items[0]->cond, 0)));
            kw_in(w);
            mj_block(d, &rest->items[0]->then);
            kw_out(w);
            rest = &rest->items[0]->orelse;
        }
        if (rest->count) {
            DW(d, "else:");
            kw_in(w);
            mj_block(d, rest);
            kw_out(w);
        }
        break;
    }
    case IR_WHILE:
        DW(d, DF(d, "while %s:", zig_e(d, s->cond, 0)));
        kw_in(w);
        mj_block(d, &s->body);
        kw_out(w);
        break;
    case IR_FORRANGE: mj_for_range(d, s); break;
    case IR_FOREACH: mj_for_each(d, s); break;
    case IR_BREAK: DW(d, "break"); break;
    case IR_CONTINUE: DW(d, "continue"); break;
    case IR_RETURN:
        if (!s->value || ir_teq(z->ret_t, T_NONE)) DW(d, "return");
        else DW(d, DF(d, "return %s", zig_cv(d, s->value, z->ret_t, 0)));
        break;
    case IR_ASSERT: {
        const char *msg = s->msg ? zig_e(d, s->msg, 0) : "";
        DW(d, DF(d, "if not %s:", zig_e(d, s->cond, PREC_NOT + 1)));
        DW(d, DF(d, "    mdc.assert_failed(%s)", msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "raise Error(%s)", zig_e(d, s->msg, 0))); break;
    case IR_TRY: mj_try(d, s); break;
    default: dyn_unimplemented(d, "statement");
    }
}

static void mj_block(Dyn *d, const IrList *stmts) {
    size_t start = d->w->lines.count;
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    for (size_t i = 0; i < flat.count; ++i) {
        if (flat.items[i]->k == IR_MATCH) mj_block(d, zig_lowered_match(d, flat.items[i]));
        else mj_stmt(d, flat.items[i]);
    }
    md_vec_free(&flat);
    if (d->w->lines.count == start) DW(d, "pass");
}

/* ------------------------------------------------------------------------------------------------ declarations */

static void mj_doc(Dyn *d, const char *text) {
    if (!text || !*text) return;
    const char *p = text;
    while (*p) {
        size_t n = strcspn(p, "\r\n");
        const char *line = DF(d, "# %.*s", (int)n, p);
        size_t len = strlen(line);
        while (len && isspace((unsigned char)line[len - 1])) --len;
        DW(d, md_strndup(d->A, line, len));
        p += n;
        if (*p == '\r' && p[1] == '\n') p += 2;
        else if (*p) p += 1;
    }
}

static void mj_fn_body(Dyn *d, const IrList *body) {
    mj_block(d, body);
    if (!ir_teq(ZG(d)->ret_t, T_NONE) && !mj_ends(d, body)) DW(d, "mdc.panic(\"the function ended without returning a value\")");
}

static void mj_function(Dyn *d, const IrFunc *f) {
    Zg *z = ZG(d);
    IrStrs names = zig_param_names(&f->params);
    ZFn *info = zig_analyse(d, &names, &f->body, &z->top, NULL);
    md_vec_free(&names);
    zig_begin(d, info, f->ret, f->fails);
    MJ(d)->self_var = NULL;
    mj_doc(d, f->doc);
    IrStrs ps = mj_param_decls(d, info, &f->params);
    DW(d, DF(d, "def %s%s:  # %s:%d", (const char *)md_map_get(&z->fnames, f->name), mj_sig(d, &ps, f->ret, f->fails), d->spec, f->line));
    md_vec_free(&ps);
    kw_in(d->w);
    mj_fn_body(d, &f->body);
    kw_out(d->w);
    kw_empty(d->w);
    kw_empty(d->w);
}

static void mj_enum(Dyn *d, const IrEnum *e) {
    KWriter *w = d->w;
    const char *n = zig_tname(d, e->name);
    mj_doc(d, e->doc);
    DW(d, "@fieldwise_init");
    DW(d, DF(d, "struct %s(ImplicitlyCopyable, Movable, Equatable):", n));
    kw_in(w);
    DW(d, "var value: Int");
    for (size_t i = 0; i < e->members.count; ++i)
        DW(d, DF(d, "comptime %s = %s(%lld)", mj_member(d, e->members.items[i].name), n, (long long)e->members.items[i].value));
    kw_empty(w);
    DW(d, "def __eq__(self, other: Self) -> Bool:");
    DW(d, "    return self.value == other.value");
    kw_empty(w);
    DW(d, "def __ne__(self, other: Self) -> Bool:");
    DW(d, "    return self.value != other.value");
    kw_empty(w);
    DW(d, "def name(self) -> String:");
    kw_in(w);
    for (size_t i = 0; i < e->members.count; ++i) {
        bool seen = false;
        for (size_t j = 0; j < i && !seen; ++j) seen = e->members.items[j].value == e->members.items[i].value;
        if (seen) continue;
        DW(d, DF(d, "if self.value == %lld:", (long long)e->members.items[i].value));
        DW(d, DF(d, "    return %s", mojo_str(d, e->members.items[i].name)));
    }
    DW(d, "return \"?\"");
    kw_out(w);
    kw_empty(w);
    DW(d, "def to_val(self) -> mdc.Val:");
    DW(d, DF(d, "    return mdc.Val.member(%s + self.name(), self.value)", mojo_str(d, DF(d, "%s.", e->name))));
    kw_out(w);
    kw_empty(w);
    kw_empty(w);
}

static void mj_constants(Dyn *d) {
    Zg *z = ZG(d);
    z->info = zfn_new(d, &z->top);
    zig_begin(d, z->info, T_NONE, false);
    md_map_each(&d->m->consts, ce) {
        const IrConst *k = ce->value;
        if (md_map_has(&MJ(d)->list_consts, k->name)) {
            DW(d, DF(d, "def %s() -> %s:  # a constant", mj_ident(d, k->name), mj_zt(d, k->type)));
            DW(d, DF(d, "    return %s", zig_cv(d, k->value, k->type, 0)));
            kw_empty(d->w);
            kw_empty(d->w);
        } else {
            DW(d, DF(d, "comptime %s: %s = %s", mj_ident(d, k->name), mj_zt(d, k->type), zig_cv(d, k->value, k->type, 0)));
        }
    }
    if (d->m->consts.live) {
        kw_empty(d->w);
        kw_empty(d->w);
    }
}

static void mj_main_fn(Dyn *d) {
    Zg *z = ZG(d);
    const IrModule *m = d->m;
    ZFn *info = zig_analyse(d, NULL, &m->main, &z->top, NULL);
    zig_begin(d, info, T_NONE, m->main_fails);
    if (m->main_fails) {
        DW(d, "def main():");
        DW(d, "    try:");
        DW(d, "        run()");
        DW(d, "    except e:");
        DW(d, "        mdc.panic(String(e))");
        kw_empty(d->w);
        kw_empty(d->w);
        DW(d, "def run() raises:");
    } else {
        DW(d, "def main():");
    }
    kw_in(d->w);
    mj_block(d, &m->main);
    kw_out(d->w);
}

/* Concrete classes whose objects can be seen as a p. */
static void mj_family(Dyn *d, const IrClass *p, IrClassVec *out) {
    IrClassVec all = {0};
    ir_class_order(d->m, &all);
    for (size_t i = 0; i < all.count; ++i) {
        IrClass *c = all.items[i];
        if (c->abstract || ir_is_interface(c)) continue;
        bool in = IS(c->name, p->name);
        if (!in) {
            IrStrs anc = {0};
            ir_ancestors(d->m, c->name, &anc);
            for (size_t j = 0; j < anc.count && !in; ++j) in = IS(anc.items[j], p->name);
            md_vec_free(&anc);
        }
        if (in) md_vec_push(out, c);
    }
    md_vec_free(&all);
}

static bool mj_needs_setup(Dyn *d, const IrClass *c) {
    KitRules rules = {0};
    kit_rule_checks(d->A, c, &rules);
    bool has = rules.count > 0;
    md_vec_free(&rules);
    if (has || (c->post_init && c->post_init->body.count)) return true;
    return c->base && md_map_has(&d->m->classes, c->base->name) && mj_needs_setup(d, md_map_get(&d->m->classes, c->base->name));
}

static void mj_ptr_fn(Dyn *d, const IrClass *c) {
    kw_empty(d->w);
    DW(d, DF(d, "def ptr(mut self) -> %s:", mj_ref(d, c->name)));
    DW(d, "    # through the address: a pointer made from `self` would only reach this struct's own fields");
    DW(d, DF(d, "    return mdc.at[%s](Int(Pointer(to=self)))", zig_tname(d, c->name)));
}

static const char *mj_struct_value(Dyn *d, const char *cname, const MdMap *by_field, const char *header) {
    const IrClass *c = md_map_get(&d->m->classes, cname);
    IrStrs parts = {0};
    md_vec_push(&parts, c->base ? mj_struct_value(d, c->base->name, by_field, header) : header);
    for (size_t i = 0; i < c->fields.count; ++i) md_vec_push(&parts, (const char *)md_map_get(by_field, c->fields.items[i]->name));
    const char *s = DF(d, "%s(%s)", zig_tname(d, cname), kit_join(d->A, &parts, ", "));
    md_vec_free(&parts);
    return s;
}

static void mj_new(Dyn *d, const IrClass *c, const MdMap *taken) {
    const char *n = zig_tname(d, c->name);
    MdMap *t2 = zset_copy(taken);
    zset_add(t2, "p");
    IrFields order = {0};
    IrStrs names = zig_ctor_params(d, c, t2, &order);
    bool fails = zig_ctor_fails(d, c->name);
    IrStrs ps = {0}, fns = {0};
    MdMap by_field = {0};
    for (size_t i = 0; i < names.count; ++i) {
        md_vec_push(&ps, DF(d, "%s: %s", names.items[i], mj_zt(d, order.items[i]->type)));
        md_map_set(&by_field, order.items[i]->name, (void *)names.items[i]);
    }
    md_vec_push(&fns, DF(d, "%s.ID", n));
    md_vec_push(&fns, DF(d, "%s.mdc_str", n));
    if (zig_eq_needed(d, c)) md_vec_push(&fns, DF(d, "%s.mdc_eq", n));
    const char *header = DF(d, "mdc.Obj(%s)", kit_join(d->A, &fns, ", "));
    const char *value = mj_struct_value(d, c->name, &by_field, header);
    kw_empty(d->w);
    DW(d, "@staticmethod");
    DW(d, DF(d, "def new%s:  # %s:%d", mj_sig(d, &ps, ir_named(c->name, NULL, 0), fails), d->spec, c->line));
    kw_in(d->w);
    DW(d, DF(d, "var p = mdc.new_ptr(%s)", value));
    if (mj_needs_setup(d, c)) DW(d, "p[].setup()");
    DW(d, "return p");
    kw_out(d->w);
    md_map_free(&by_field);
    md_vec_free(&order);
    md_vec_free(&names);
    md_vec_free(&ps);
    md_vec_free(&fns);
}

/* Checks the field rules and runs __post_init__ (the base class's first). */
static void mj_setup_fn(Dyn *d, const IrClass *c, MdMap *taken) {
    static const IrList empty = {0};
    const IrList *body = c->post_init && c->post_init->body.count ? &c->post_init->body : &empty;
    IrStrs self_only = {0};
    md_vec_push(&self_only, "self");
    ZFn *info = zig_analyse(d, &self_only, body, taken, c->name);
    md_vec_free(&self_only);
    bool fails = zig_ctor_fails(d, c->name);
    zig_begin(d, info, T_NONE, fails);
    MJ(d)->self_var = NULL;
    kw_empty(d->w);
    DW(d, DF(d, "def setup(mut self)%s:  # %s:%d: rules and __post_init__", fails ? " raises" : "", d->spec, c->line));
    kw_in(d->w);
    size_t start = d->w->lines.count;
    if (c->base && mj_needs_setup(d, md_map_get(&d->m->classes, c->base->name))) DW(d, "self.base.setup()");
    KitRules rules = {0};
    kit_rule_checks(d->A, c, &rules);
    for (size_t i = 0; i < rules.count; ++i) {
        const IrField *f = rules.items[i].field;
        const char *kind = rules.items[i].kind;
        const char *v = DF(d, "self.%s", mj_fieldname(d, f->name));
        const char *cond;
        if (IS(kind, "required")) {
            cond = DF(d, "mdc.str_len(%s) == 0", v);
        } else if (IS(kind, "lo") || IS(kind, "hi")) {
            bool lo = IS(kind, "lo");
            double bound = lo ? f->lo : f->hi;
            bool strict = lo ? f->lo_strict : f->hi_strict;
            const char *op = lo ? (strict ? "<=" : "<") : (strict ? ">=" : ">");
            const char *b = ir_teq(f->type, T_INT) && isfinite(bound) && bound == floor(bound) ? DF(d, "%lld", (long long)bound)
                                                                                               : kit_repr_float(d->A, bound);
            cond = DF(d, "%s %s %s", v, op, b);
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&parts, DF(d, "%s != %s", v, mojo_str(d, f->one_of.items[j])));
            cond = kit_join(d->A, &parts, " and ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if %s:", cond));
        DW(d, DF(d, "    raise Error(%s)", mojo_str(d, rules.items[i].message)));
    }
    md_vec_free(&rules);
    mj_block(d, body);
    if (d->w->lines.count == start) DW(d, "pass");
    kw_out(d->w);
}

static void mj_dispatcher(Dyn *d, const IrClass *c, const IrFunc *f, const MdMap *taken) {
    IrStrs pn = zig_param_names(&f->params);
    IrStrs names = zig_safe_names(d, &pn, taken, "self");
    IrStrs ps = {0};
    md_vec_push(&ps, "mut self");
    for (size_t i = 0; i < names.count; ++i) md_vec_push(&ps, DF(d, "%s: %s", names.items[i], mj_zt(d, f->params.items[i]->type)));
    kw_empty(d->w);
    DW(d, DF(d, "# %s.%s: runs the method of the object's own class.", c->name, f->name));
    DW(d, DF(d, "def %s%s:", mj_mname(d, f->name), mj_sig(d, &ps, f->ret, f->fails)));
    kw_in(d->w);
    const char *cls = DF(d, "self.%s.cls", !ir_is_interface(c) ? zig_header_path(d, c->name) : "obj");
    IrClassVec fam = {0};
    mj_family(d, c, &fam);
    for (size_t i = 0; i < fam.count; ++i) {
        const IrClass *k = fam.items[i];
        IrClass *owner = NULL;
        IrFunc *impl = NULL;
        if (!ir_find_method(d->m, k->name, f->name, &owner, &impl) || impl->abstract) continue;
        IrStrs args = {0};
        for (size_t j = 0; j < names.count && j < impl->params.count; ++j)
            md_vec_push(&args, mj_conv(d, names.items[j], f->params.items[j]->type, impl->params.items[j]->type));
        const char *call = DF(d, "self.ptr().unsafe_bitcast[%s]()[].%s(%s)", zig_tname(d, owner->name), zig_impl(d, owner->name, impl),
                              kit_join(d->A, &args, ", "));
        md_vec_free(&args);
        DW(d, DF(d, "if %s == %s.ID:", cls, zig_tname(d, k->name)));
        if (ir_teq(f->ret, T_NONE)) {
            DW(d, DF(d, "    %s", call));
            DW(d, "    return");
        } else {
            DW(d, DF(d, "    return %s", mj_conv(d, call, impl->ret, f->ret)));
        }
    }
    DW(d, DF(d, "mdc.panic(\"%s.%s: no method for this object\")", c->name, f->name));
    kw_out(d->w);
    md_vec_free(&fam);
    md_vec_free(&pn);
    md_vec_free(&names);
    md_vec_free(&ps);
}

static void mj_call_or_panic(Dyn *d, const char *call, bool fails) {
    if (fails) {
        DW(d, "try:");
        DW(d, DF(d, "    return %s", call));
        DW(d, "except e:");
        DW(d, "    mdc.panic(String(e))");
    } else {
        DW(d, DF(d, "return %s", call));
    }
}

static void mj_str_fn(Dyn *d, const IrClass *c) {
    const char *n = zig_tname(d, c->name);
    kw_empty(d->w);
    DW(d, "@staticmethod");
    DW(d, "def mdc_str(addr: Int) -> String:");
    kw_in(d->w);
    IrClass *owner = NULL;
    IrFunc *f = NULL;
    if (ir_find_method(d->m, c->name, "__str__", &owner, &f) && !f->abstract) {
        mj_call_or_panic(d, DF(d, "mdc.at[%s](addr)[].%s()", zig_tname(d, owner->name), zig_impl(d, owner->name, f)), f->fails);
        kw_out(d->w);
        return;
    }
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!fields.count) {
        DW(d, DF(d, "return %s", mojo_str(d, DF(d, "%s()", c->name))));
    } else {
        DW(d, DF(d, "var self = mdc.at[%s](addr)", n));
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            const char *label = DF(d, "%s%s=", i ? ", " : "", fields.items[i]->name);
            const char *v = mj_box(d, DF(d, "self[].%s", zig_field_path(d, c->name, fields.items[i])), fields.items[i]->type);
            md_vec_push(&parts, DF(d, "%s + mdc.repr(%s)", mojo_str(d, label), v));
        }
        DW(d, DF(d, "return %s + %s + \")\"", mojo_str(d, DF(d, "%s(", c->name)), kit_join(d->A, &parts, " + ")));
        md_vec_free(&parts);
    }
    md_vec_free(&fields);
    kw_out(d->w);
}

static const char *mj_eq_code(Dyn *d, const char *a, const char *b, const IrType *t) {
    if (zig_is_num(t) || ir_teq(t, T_STR) || zig_is_enum(d, t)) return DF(d, "%s == %s", a, b);
    return DF(d, "mdc.eq(%s, %s)", mj_box(d, a, t), mj_box(d, b, t));
}

static void mj_eq_fn(Dyn *d, const IrClass *c) {
    const char *n = zig_tname(d, c->name);
    kw_empty(d->w);
    DW(d, "@staticmethod");
    DW(d, "def mdc_eq(a: Int, b: Int) -> Bool:");
    kw_in(d->w);
    IrClass *owner = NULL;
    IrFunc *f = NULL;
    if (ir_find_method(d->m, c->name, "__eq__", &owner, &f) && !f->abstract) {
        const IrType *pt = f->params.items[0]->type;
        const char *other = pt && pt->kind == TY_NAMED && md_map_has(&d->m->classes, pt->name) ? DF(d, "mdc.at[%s](b)", zig_tname(d, pt->name))
                                                                                             : "mdc.Val(mdc.OBJ, b, 0.0, String())";
        mj_call_or_panic(d, DF(d, "mdc.at[%s](a)[].%s(%s)", zig_tname(d, owner->name), zig_impl(d, owner->name, f), other), f->fails);
        kw_out(d->w);
        return;
    }
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!fields.count) {
        DW(d, "return True");
    } else {
        DW(d, DF(d, "var self = mdc.at[%s](a)", n));
        DW(d, DF(d, "var other = mdc.at[%s](b)", n));
        IrStrs parts = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            const char *fp = zig_field_path(d, c->name, fields.items[i]);
            md_vec_push(&parts, mj_eq_code(d, DF(d, "self[].%s", fp), DF(d, "other[].%s", fp), fields.items[i]->type));
        }
        DW(d, DF(d, "return %s", kit_join(d->A, &parts, " and ")));
        md_vec_free(&parts);
    }
    md_vec_free(&fields);
    kw_out(d->w);
}

static void mj_method(Dyn *d, const IrClass *c, const IrFunc *f, MdMap *taken) {
    IrStrs params = {0};
    if (!f->static_) md_vec_push(&params, "self");
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&params, f->params.items[i]->name);
    ZFn *info = zig_analyse(d, &params, &f->body, taken, f->static_ ? NULL : c->name);
    md_vec_free(&params);
    zig_begin(d, info, f->ret, f->fails);
    MJ(d)->self_var = NULL;
    kw_empty(d->w);
    mj_doc(d, f->doc);
    IrStrs ps = {0};
    if (!f->static_) md_vec_push(&ps, "mut self");
    IrStrs decls = mj_param_decls(d, info, &f->params);
    for (size_t i = 0; i < decls.count; ++i) md_vec_push(&ps, decls.items[i]);
    md_vec_free(&decls);
    if (f->static_) DW(d, "@staticmethod");
    DW(d, DF(d, "def %s%s:  # %s:%d", zig_impl(d, c->name, f), mj_sig(d, &ps, f->ret, f->fails), d->spec, f->line));
    md_vec_free(&ps);
    kw_in(d->w);
    mj_fn_body(d, &f->body);
    kw_out(d->w);
}

static void mj_cls(Dyn *d, const IrClass *c, int number) {
    Zg *z = ZG(d);
    const char *n = zig_tname(d, c->name);
    z->cls_now = c;
    MdMap *taken = zset_copy(&z->top);
    zig_struct_decls(d, c, taken);
    mj_doc(d, c->doc);
    if (!ir_is_interface(c)) DW(d, "@fieldwise_init");
    DW(d, DF(d, "struct %s(Movable):", n));
    kw_in(d->w);
    ZFuncs fs = {0};
    if (ir_is_interface(c)) {
        DW(d, "var obj: mdc.Obj");
        mj_ptr_fn(d, c);
        zig_table_methods(c, &fs);
        for (size_t i = 0; i < fs.count; ++i) mj_dispatcher(d, c, fs.items[i], taken);
        md_vec_free(&fs);
        kw_empty(d->w);
        kw_empty(d->w);
        kw_out(d->w);
        z->cls_now = NULL;
        return;
    }
    DW(d, DF(d, "comptime ID = %d", number));
    if (c->base) DW(d, DF(d, "var base: %s", zig_tname(d, c->base->name)));
    else DW(d, "var obj: mdc.Obj");
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "var %s: %s", mj_fieldname(d, c->fields.items[i]->name), mj_zt(d, c->fields.items[i]->type)));
    if (!c->abstract) mj_new(d, c, taken);
    if (mj_needs_setup(d, c)) mj_setup_fn(d, c, taken);
    mj_ptr_fn(d, c);
    if (zig_poly(d, c->name)) {
        zig_table_methods(c, &fs);
        for (size_t i = 0; i < fs.count; ++i) mj_dispatcher(d, c, fs.items[i], taken);
        md_vec_free(&fs);
    }
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (!f->abstract && !IS(f->name, "__post_init__")) mj_method(d, c, f, taken);
    }
    if (!c->abstract) {
        mj_str_fn(d, c);
        if (zig_eq_needed(d, c)) mj_eq_fn(d, c);
    }
    kw_out(d->w);
    kw_empty(d->w);
    kw_empty(d->w);
    z->cls_now = NULL;
}

static void mj_glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    for (size_t i = 0; i < dests->count; ++i) {
        const char *dst = dests->items[i];
        if (!md_ends_with(dst, ".mojo")) continue;
        const char *base = strrchr(dst, '/') ? strrchr(dst, '/') + 1 : dst;
        char *mod = md_strndup(A, base, strlen(base) - 5);
        for (char *p = mod; *p; ++p)
            if (*p == '-' || *p == '.') *p = '_';
        md_vec_push(out, md_format(A, "from %s import %s", mod, kit_join(A, funcs, ", ")));
    }
}

static const KitPack PACK = {"mojo", false, mj_glue};

static const char *mj_module(Dyn *d) {
    Zg *z = ZG(d);
    const IrModule *m = d->m;
    DW(d, DF(d, "# %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "# Build: mojo build --fp-mode contract=off main.mojo -I . -o %s", m->name));
    DW(d, "from std.memory import Pointer");
    DW(d, "import mdc");
    DW(d, "from mdc import box");
    kw_empty(d->w);
    IrStrs top = {0}, body = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "#", NULL, false, &top, &body);
    for (size_t i = 0; i < top.count; ++i) DW(d, top.items[i]);
    if (top.count) kw_empty(d->w);
    md_map_each(&m->enums, ee) mj_enum(d, ee->value);
    IrClassVec classes = {0};
    ir_class_order(m, &classes);
    if (m->classes.live) {
        for (size_t i = 0; i < classes.count; ++i)
            DW(d, DF(d, "comptime %s = Pointer[%s, mdc.Heap]", mj_ref(d, classes.items[i]->name), zig_tname(d, classes.items[i]->name)));
        kw_empty(d->w);
        kw_empty(d->w);
    }
    for (size_t i = 0; i < classes.count; ++i) mj_cls(d, classes.items[i], (int)i + 1);
    md_vec_free(&classes);
    mj_constants(d);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (!f->native) mj_function(d, f);
    }
    for (size_t i = 0; i < body.count; ++i) DW(d, body.items[i]);
    if (body.count) {
        kw_empty(d->w);
        kw_empty(d->w);
    }
    mj_main_fn(d);
    for (size_t i = 0; i < z->lifted.count; ++i) {
        kw_empty(d->w);
        kw_empty(d->w);
        for (size_t j = 0; j < z->lifted.items[i]->count; ++j) DW(d, z->lifted.items[i]->items[j]);
    }
    md_vec_free(&top);
    md_vec_free(&body);
    return kw_text(d->w);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "main.mojo", mj_module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.mojo");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    d->indent_unit = "    ";
    d->comment = "#";
    d->w = kw_new(A, d->indent_unit);
    zig_state(d);
    Zg *z = ZG(d);
    z->ops.idn = mj_ident;
    z->ops.mname = mj_mname;
    z->ops.fieldname = mj_fieldname;
    z->ops.zt = mj_zt;
    z->ops.e_ = mj_e_;
    z->ops.const_ = mj_const;
    z->ops.method_call = mj_method_call;
    z->ops.builtin = mj_builtin;
    z->ops.bmethod = mj_bmethod;
    z->ops.binop = mj_binop;
    z->ops.compare = mj_compare;
    z->ops.listcomp = mj_listcomp;
    z->ops.lambda_ = mj_lambda;
    z->ops.conv = mj_conv;
    z->ops.guard = mj_guard;
    Mj *mj = md_alloc(A, sizeof *mj);
    memset(mj, 0, sizeof *mj);
    z->ext = mj;
    zig_names(d);
    md_map_each(&m->classes, ce) {
        const char *r = DF(d, "%sRef", zig_tname(d, ce->key));
        while (md_map_has(&z->top, r)) r = DF(d, "%s_", r);
        md_map_set(&mj->refnames, ce->key, (void *)r);
        zset_add(&z->top, r);
    }
    zset_add(&z->top, "box");
    zset_add(&z->top, "Pointer");
    zset_add(&z->top, "comptime");
    md_map_each(&m->consts, ke) {
        const IrConst *k = ke->value;
        if (!mj_comptime_ok(d, k->type)) zset_add(&mj->list_consts, k->name);
    }
    dyn_func_names(d);
    kit_order(A, m, &d->order);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

/* The folders in dir (sorted), or none. */
static void subdirs(const char *dir, IrStrs *out) {
    for (const char *const *names = bk_list(dir, true, ""); *names; ++names) md_vec_push(out, bk_keepf("%s/%s", dir, *names));
}

static bool is_dir(const char *path) {
#if defined(_WIN32)
    DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return !stat(path, &st) && S_ISDIR(st.st_mode);
#endif
}

/* mojo on PATH, under $MOJO_HOME or $CONDA_PREFIX, or in a pixi environment in the home folder (NULL if none). */
static char *find_mojo(const MdHost *host) {
    char *found = bk_find_tool(host, (const char *const[]){"mojo", NULL}, (const char *const[]){"MOJO_HOME", "CONDA_PREFIX", NULL});
    if (found) return found;
    char *home = host->environment("HOME");
    if (!home || !*home) {
        free(home);
        home = host->environment("USERPROFILE");
    }
    if (!home || !*home) {
        free(home);
        return NULL;
    }
    IrStrs homes = {0};
    IrStrs top = {0};
    subdirs(home, &top);
    for (size_t i = 0; i < top.count; ++i) subdirs(bk_keepf("%s/.pixi/envs", top.items[i]), &homes);
    subdirs(bk_keepf("%s/.pixi/envs", home), &homes);
    subdirs(bk_keepf("%s/.modular/pkg", home), &homes);
    free(home);
    for (size_t i = 0; i < homes.count && !found; ++i) {
        const char *path = bk_keepf("%s/bin/mojo", homes.items[i]);
        if (host->is_file(path)) found = bk_strdup(path);
#if defined(_WIN32)
        path = bk_keepf("%s/bin/mojo.exe", homes.items[i]);
        if (!found && host->is_file(path)) found = bk_strdup(path);
#endif
    }
    md_vec_free(&top);
    md_vec_free(&homes);
    return found;
}

static char *available(const MdHost *host) {
    bk_cmd_reset();
    char *mojo = find_mojo(host);
    if (!mojo) return bk_strdup("no mojo found (install it with pixi, conda or pip, or set MOJO_HOME)");
    free(mojo);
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
    char *mojo = find_mojo(host);
    const char *tool = bk_keep(mojo ? mojo : "mojo");
    free(mojo);
    const char *const *env = NULL;
    char *modular = host->environment("MODULAR_HOME");
    if (!modular || !*modular) {
        /* <home>/bin/mojo -> <home>/share/max */
        char *home = malloc(strlen(tool) + 1);
        if (!home) return (MdRunCommands){0};
        memcpy(home, tool, strlen(tool) + 1);
        for (int up = 0; up < 2; ++up) {
            char *slash = strrchr(home, '/');
#if defined(_WIN32)
            char *back = strrchr(home, '\\');
            if (back > slash) slash = back;
#endif
            if (slash) *slash = 0;
        }
        const char *max = bk_keepf("%s/share/max", home);
        if (is_dir(max)) env = bk_argv(bk_keepf("MODULAR_HOME=%s", max), NULL);
        free(home);
    }
    free(modular);
    return (MdRunCommands){NULL, bk_argv(tool, "build", "--disable-warnings", "--fp-mode", "contract=off", "-I", ".", "main.mojo", "-o", exe, NULL),
                           bk_argv(bk_keepf("%s/%s", out_dir, exe), NULL), env};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "mojo", "Mojo", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "#", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, NULL, NULL, available, commands, NULL};
    return &backend;
}
