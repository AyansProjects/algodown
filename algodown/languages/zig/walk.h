/* The Zig pack's walk over the typed IR, shared with the Mojo pack (which builds on it, as the reference's
 * MojoBackend subclasses ZigBackend): a port of the reference compiler's languages/zig/backend.py.
 *
 * - Classes are structs. A root class starts with the object header (`obj: mdc.Obj`, a pointer to the class
 *   descriptor); a subclass starts with its base (`base: Shape`), so `&circle.base` is the circle as a Shape and
 *   `Circle.fromObj(header)` finds the circle again (`@fieldParentPtr`). Interfaces are `extern struct`s that are
 *   just the header. Calls through a base class or interface go through the method table of the object's class.
 * - Values are `i64`, `f64`, `bool`, `[]const u8`, optionals (`?i64`, `null`) and pointers to structs. Inside
 *   lists, dicts, sets and generic code they are `mdc.Val`, a tagged union (`mdc.box(x)`, `item.int`).
 * - Errors are Zig errors: a function that can raise returns `mdc.Error!T` and its callers `try` it. A `try:`
 *   block is a labeled block: inside it a failing call is `f(x) catch break :body`, and the handler follows.
 * - Lambdas become functions that read their captured values from the `mdc.Fn` they belong to; list
 *   comprehensions are labeled blocks that build the list.
 *
 * Zig rejects unused locals, `var`s that never change and names that shadow other names, so a pre-pass
 * (zig_analyse) gives every local its Zig name and knows how each one is used before the code is written.
 *
 * Every hook the Mojo pack replaces goes through Zg.ops, so the shared walk uses Mojo's version there. */
#ifndef ALGODOWN_ZIG_WALK_H
#define ALGODOWN_ZIG_WALK_H

#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

/* every function: static inline, so a pack that leaves some unused still builds without warnings */
#define ZF static inline

#define ZA PREC_ATOM
#define ZUNARY PREC_NEG
#define ZLOW 0
#define ZVAL "mdc.Val"

/* ------------------------------------------------------------------------------------------------ pre-pass state */

/* One local variable: its Zig name and how the function uses it. */
typedef struct ZRec {
    const char *name, *zig;
    bool reassigned, referenced;
} ZRec;
typedef MD_VEC(ZRec *) ZRecs;

typedef struct ZFn ZFn;
/* A lambda's captured name: (name, type, kind: local | param | self | error, the outer variable). */
typedef struct {
    const char *name;
    const IrType *ty;
    const char *kind;
    ZRec *rec;
} ZCap;
typedef MD_VEC(ZCap) ZCaps;
typedef struct {
    ZCaps caps;
    ZFn *sub;
} ZLam;
typedef struct {
    ZRec *rec;
    bool is_assign;
} ZDecl;

/* What the pre-pass learned about one function (or lambda). Node maps are keyed by the node's address. */
struct ZFn {
    MdMap *taken;                /* container-level names locals can't shadow */
    MdMap decl;                  /* VarDecl -> ZDecl * */
    MdMap ref;                   /* Name / ErrorMessage -> ZRec * */
    MdMap loop;                  /* ForRange / ForEach / ListComp -> ZRecs * */
    MdMap try_var;               /* Try -> ZRec * */
    ZRecs params;
    ZRec *self_rec;
    MdMap lambdas;               /* Lambda -> ZLam * */
    MdMap used;                  /* every Zig name chosen in the function */
    MdMap used_fresh;            /* names made up by the backend (labels, loop captures) */
};

/* The hooks the Mojo pack replaces. */
typedef struct {
    const char *(*idn)(Dyn *d, const char *name);
    const char *(*mname)(Dyn *d, const char *name);
    const char *(*fieldname)(Dyn *d, const char *name);
    const char *(*zt)(Dyn *d, const IrType *t);
    DEx (*e_)(Dyn *d, const IrNode *x);
    DEx (*const_)(Dyn *d, const IrNode *x);
    DEx (*method_call)(Dyn *d, const IrNode *x);
    DEx (*builtin)(Dyn *d, const IrNode *x);
    DEx (*bmethod)(Dyn *d, const IrNode *x);
    DEx (*binop)(Dyn *d, const IrNode *x);
    DEx (*compare)(Dyn *d, const IrNode *x);
    const char *(*listcomp)(Dyn *d, const IrNode *x);
    const char *(*lambda_)(Dyn *d, const IrNode *x);
    const char *(*conv)(Dyn *d, const char *code, const IrType *src, const IrType *dst);
    DEx (*guard)(Dyn *d, const char *code, bool fails);
} ZOps;

typedef MD_VEC(IrStrs *) ZLines;

typedef struct {
    ZOps ops;
    MdMap fnames;                /* free function -> Zig name */
    MdMap top;                   /* container-level names */
    MdMap matches;               /* Match -> its lowered statements */
    ZLines lifted;               /* lambdas, written at the end of the file */
    MdMap refs;                  /* functions used as values -> wrapper name */
    int n_lambda;
    ZFn *info;
    const char *raise_to;        /* NULL: `try`; a label: `catch break :label` */
    MdMap *labels_used;
    const IrType *ret_t;
    bool fails;
    const IrClass *cls_now;
    void *ext;                   /* the Mojo pack's own state */
} Zg;

#define ZG(d) ((Zg *)(d)->lang)
#define ZT(d, t) (ZG(d)->ops.zt((d), (t)))
#define ZCONV(d, code, src, dst) (ZG(d)->ops.conv((d), (code), (src), (dst)))

ZF DEx zdx(const char *s, int p) { return (DEx){s, p}; }

ZF const char *zpk(Dyn *d, const void *p) { return DF(d, "%p", p); }

ZF void zset_add(MdMap *s, const char *k) {
    if (!md_map_has(s, k)) md_map_set(s, k, (void *)1);
}

ZF MdMap *zset_copy(const MdMap *s) {
    MdMap *out = calloc(1, sizeof *out);
    md_map_each(s, e) zset_add(out, e->key);
    return out;
}

ZF bool zin(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

ZF bool zstarts(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

static const char *const Z_KEYWORDS[] = {
    "addrspace", "align", "allowzero", "and", "anyframe", "anytype", "asm", "async", "await", "break", "callconv",
    "catch", "comptime", "const", "continue", "defer", "else", "enum", "errdefer", "error", "export", "extern", "fn",
    "for", "if", "inline", "linksection", "noalias", "noinline", "nosuspend", "opaque", "or", "orelse", "packed",
    "pub", "resume", "return", "struct", "suspend", "switch", "test", "threadlocal", "try", "union", "unreachable",
    "usingnamespace", "var", "volatile", "while", "true", "false", "null", "undefined", "bool", "void", "type",
    "anyerror", "anyopaque", "noreturn", "comptime_int", "comptime_float", "isize", "usize", "f16", "f32", "f64",
    "f80", "f128", "c_char", "c_short", "c_ushort", "c_int", "c_uint", "c_long", "c_ulong", "c_longlong",
    "c_ulonglong", "c_longdouble", "std", "mdc", "main", "run", "self", NULL};

/* `^[iu]\d+$` */
ZF bool z_primitive(const char *s) {
    if (s[0] != 'i' && s[0] != 'u') return false;
    if (!isdigit((unsigned char)s[1])) return false;
    for (const char *p = s + 1; *p; ++p)
        if (!isdigit((unsigned char)*p)) return false;
    return true;
}

static const char *const Z_OPS[][2] = {
    {"__add__", "op_add"}, {"__sub__", "op_sub"}, {"__mul__", "op_mul"}, {"__truediv__", "op_div"}, {"__lt__", "op_lt"},
    {"__le__", "op_le"}, {"__gt__", "op_gt"}, {"__ge__", "op_ge"}, {"__eq__", "op_eq"}, {"__str__", "op_str"}};

ZF const char *z_op_name(const char *name) {
    for (size_t i = 0; i < sizeof Z_OPS / sizeof *Z_OPS; ++i)
        if (IS(Z_OPS[i][0], name)) return Z_OPS[i][1];
    return NULL;
}

/* declarations every class struct has: fields and methods can't take these names */
static const char *const Z_GENERATED[] = {"new", "init", "fromObj", "header", "class", "iface", "Methods", "mdcStr",
                                          "mdcEq", "obj", "base", NULL};

ZF const char *zig_ident(Dyn *d, const char *name) {
    if (zin(Z_KEYWORDS, name) || z_primitive(name) || zstarts(name, "mdc")) return DF(d, "%s_", name);
    return name;
}

ZF const char *zig_str(Dyn *d, const char *s) {
    MdBuf b = {0};
    md_buf_putc(&b, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        unsigned char c = *p;
        if (c == '\\') md_buf_put(&b, "\\\\");
        else if (c == '"') md_buf_put(&b, "\\\"");
        else if (c == '\n') md_buf_put(&b, "\\n");
        else if (c == '\t') md_buf_put(&b, "\\t");
        else if (c == '\r') md_buf_put(&b, "\\r");
        else if (c < 0x20 || c == 0x7f) md_buf_printf(&b, "\\x%02x", c);
        else md_buf_putc(&b, (char)c);
    }
    md_buf_putc(&b, '"');
    char *r = md_buf_take(&b, d->A);
    md_buf_free(&b);
    return r;
}

/* ------------------------------------------------------------------------------------------------ free names */

typedef struct ZBound {
    const char *name;
    const struct ZBound *next;
} ZBound;

ZF bool zbound_has(const ZBound *b, const char *name) {
    for (; b; b = b->next)
        if (IS(b->name, name)) return true;
    return false;
}

ZF const ZBound *zbound(Dyn *d, const ZBound *next, const char *name) {
    ZBound *b = md_alloc(d->A, sizeof *b);
    b->name = name;
    b->next = next;
    return b;
}

typedef struct {
    const IrType *ty;
    const char *kind;
} ZFree;

ZF void zfree_set(Dyn *d, MdMap *out, const char *name, const IrType *ty, const char *kind) {
    if (md_map_has(out, name)) return;
    ZFree *f = md_alloc(d->A, sizeof *f);
    f->ty = ty;
    f->kind = kind;
    md_map_set(out, name, f);
}

ZF void zfree_walk(Dyn *d, const IrNode *n, const ZBound *bnd, MdMap *out) {
    if (!n) return;
    if (n->k == IR_NAME) {
        if ((IS(n->kind, "local") || IS(n->kind, "param") || IS(n->kind, "self")) && !zbound_has(bnd, n->id))
            zfree_set(d, out, n->id, n->ty, n->kind);
        return;
    }
    if (n->k == IR_ERRORMESSAGE) {
        if (!zbound_has(bnd, n->var)) zfree_set(d, out, n->var, NULL, "error");
        return;
    }
    if (n->k == IR_SUPERCALL && !zbound_has(bnd, "self")) zfree_set(d, out, "self", NULL, "self");
    if (n->k == IR_LISTCOMP) {
        zfree_walk(d, n->iter, bnd, out);
        const ZBound *b2 = zbound(d, bnd, n->var);
        zfree_walk(d, n->elem, b2, out);
        zfree_walk(d, n->cond, b2, out);
        return;
    }
    if (n->k == IR_LAMBDA) {
        const ZBound *b2 = bnd;
        for (size_t i = 0; i < n->params.count; ++i) b2 = zbound(d, b2, n->params.items[i]->name);
        zfree_walk(d, n->lbody, b2, out);
        return;
    }
    IrList kids = {0};
    ir_children(n, &kids);
    for (size_t i = 0; i < kids.count; ++i) zfree_walk(d, kids.items[i], bnd, out);
    md_vec_free(&kids);
}

/* Outer names a lambda reads: {name: (type, kind)} (kind: local | param | self | error). */
ZF void zig_free_names(Dyn *d, const IrNode *x, MdMap *out) {
    const ZBound *bnd = NULL;
    for (size_t i = 0; i < x->params.count; ++i) bnd = zbound(d, bnd, x->params.items[i]->name);
    zfree_walk(d, x->lbody, bnd, out);
}

/* A `break` that leaves this loop (not one inside a nested loop). */
ZF bool zig_has_break(const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    bool out = false;
    for (size_t i = 0; i < flat.count && !out; ++i) {
        const IrNode *s = flat.items[i];
        if (s->k == IR_BREAK) out = true;
        else if (s->k == IR_IF) out = zig_has_break(&s->then) || zig_has_break(&s->orelse);
        else if (s->k == IR_TRY) out = zig_has_break(&s->body) || zig_has_break(&s->handler);
        else if (s->k == IR_MATCH)
            for (size_t j = 0; j < s->cases.count && !out; ++j) out = zig_has_break(s->cases.items[j].body);
    }
    md_vec_free(&flat);
    return out;
}

/* ------------------------------------------------------------------------------------------------ names and types */

ZF const char *zig_tname(Dyn *d, const char *name) { return ZG(d)->ops.idn(d, name); }

ZF const char *zig_mname(Dyn *d, const char *name) {
    const char *op = z_op_name(name);
    if (op) return op;
    const char *n = ZG(d)->ops.idn(d, name);
    return zin(Z_GENERATED, n) ? DF(d, "%s_", n) : n;
}

ZF const char *zig_fieldname(Dyn *d, const char *name) {
    const char *n = ZG(d)->ops.idn(d, name);
    return zin(Z_GENERATED, n) ? DF(d, "%s_", n) : n;
}

ZF bool zig_poly(Dyn *d, const char *name) { return ir_is_polymorphic(d->m, name); }

/* Zig name of a method's body (a polymorphic class keeps its name for the dispatcher). */
ZF const char *zig_impl(Dyn *d, const char *owner, const IrFunc *f) {
    const char *n = ZG(d)->ops.mname(d, f->name);
    return zig_poly(d, owner) && !f->static_ ? DF(d, "%s_impl", n) : n;
}

ZF bool zig_is_enum(Dyn *d, const IrType *t) {
    return t && t->kind == TY_NAMED && md_map_has(&d->m->enums, t->name);
}

ZF bool zig_is_iface(Dyn *d, const char *name) {
    const IrClass *c = md_map_get(&d->m->classes, name);
    return c && ir_is_interface(c);
}

ZF const char *zig_zt(Dyn *d, const IrType *t) {
    if (!t) return ZVAL;
    if (ir_teq(t, T_INT)) return "i64";
    if (ir_teq(t, T_FLOAT)) return "f64";
    if (ir_teq(t, T_BOOL)) return "bool";
    if (ir_teq(t, T_STR)) return "[]const u8";
    if (ir_teq(t, T_NONE)) return "void";
    switch (t->kind) {
    case TY_LIST: return "*mdc.List";
    case TY_DICT: return "*mdc.Dict";
    case TY_SET: return "*mdc.Set";
    case TY_FUNC: return "*mdc.Fn";
    case TY_OPT: {
        const char *inner = ZT(d, t->elem);
        return IS(inner, ZVAL) || IS(inner, "void") ? ZVAL : DF(d, "?%s", inner);
    }
    case TY_NAMED:
        if (zig_is_enum(d, t)) return zig_tname(d, t->name);
        if (md_map_has(&d->m->classes, t->name)) return DF(d, "*%s", zig_tname(d, t->name));
        return ZVAL;
    default: return ZVAL;
    }
}

ZF const char *zig_rt(Dyn *d, const IrType *t, bool fails) {
    const char *z = ZT(d, t);
    return fails ? DF(d, "mdc.Error!%s", z) : z;
}

ZF bool zig_ctor_fails(Dyn *d, const char *cname) {
    const IrClass *c = md_map_get(&d->m->classes, cname);
    return c->ctor_fails || (c->post_init && c->post_init->fails) ||
           (c->base && md_map_has(&d->m->classes, c->base->name) && zig_ctor_fails(d, c->base->name));
}

/* How many `.base` steps lead from cname's struct to owner's. */
ZF int zig_depth(Dyn *d, const char *cname, const char *owner) {
    int n = 0;
    const IrClass *c = md_map_get(&d->m->classes, cname);
    while (c && !IS(c->name, owner) && c->base) {
        ++n;
        c = md_map_get(&d->m->classes, c->base->name);
    }
    return n;
}

ZF const char *zig_bases(Dyn *d, int n) {
    MdBuf b = {0};
    for (int i = 0; i < n; ++i) md_buf_put(&b, ".base");
    const char *s = b.data ? md_buf_take(&b, d->A) : "";
    md_buf_free(&b);
    return s;
}

ZF const char *zig_header_path(Dyn *d, const char *cname) {
    const IrClass *c = md_map_get(&d->m->classes, cname);
    MdBuf b = {0};
    while (c->base) {
        md_buf_put(&b, "base.");
        c = md_map_get(&d->m->classes, c->base->name);
    }
    md_buf_put(&b, "obj");
    const char *s = md_buf_take(&b, d->A);
    md_buf_free(&b);
    return s;
}

ZF void zig_poly_ancestors(Dyn *d, const IrClass *c, IrClassVec *out) {
    IrStrs names = {0};
    if (zig_poly(d, c->name)) md_vec_push(&names, c->name);
    IrStrs anc = {0};
    ir_ancestors(d->m, c->name, &anc);
    for (size_t i = 0; i < anc.count; ++i)
        if (zig_poly(d, anc.items[i])) md_vec_push(&names, anc.items[i]);
    for (size_t i = 0; i < names.count; ++i) {
        IrClass *p = md_map_get(&d->m->classes, names.items[i]);
        if (p) md_vec_push(out, p);
    }
    md_vec_free(&names);
    md_vec_free(&anc);
}

typedef MD_VEC(const IrFunc *) ZFuncs;

ZF void zig_table_methods(const IrClass *p, ZFuncs *out) {
    md_map_each(&p->methods, e) {
        const IrFunc *f = e->value;
        if (!f->static_ && !IS(f->name, "__post_init__")) md_vec_push(out, f);
    }
}

/* The class's own declarations, as a set. */
ZF void zig_struct_decls(Dyn *d, const IrClass *c, MdMap *names) {
    for (size_t i = 0; Z_GENERATED[i]; ++i) zset_add(names, Z_GENERATED[i]);
    md_map_each(&c->methods, e) {
        const IrFunc *f = e->value;
        zset_add(names, ZG(d)->ops.mname(d, f->name));
        zset_add(names, zig_impl(d, c->name, f));
    }
    IrClassVec ps = {0};
    zig_poly_ancestors(d, c, &ps);
    for (size_t i = 0; i < ps.count; ++i) {
        const char *pn = zig_tname(d, ps.items[i]->name);
        zset_add(names, DF(d, "as_%s", pn));
        ZFuncs fs = {0};
        zig_table_methods(ps.items[i], &fs);
        for (size_t j = 0; j < fs.count; ++j) zset_add(names, DF(d, "as_%s_%s", pn, ZG(d)->ops.mname(d, fs.items[j]->name)));
        md_vec_free(&fs);
    }
    md_vec_free(&ps);
}

ZF const IrList *zig_lowered_match(Dyn *d, const IrNode *s) {
    const char *k = zpk(d, s);
    IrList *got = md_map_get(&ZG(d)->matches, k);
    if (got) return got;
    IrList *out = md_alloc(d->A, sizeof *out);
    memset(out, 0, sizeof *out);
    kit_lower_match(d->A, s, out);
    md_map_set(&ZG(d)->matches, k, out);
    return out;
}

/* ------------------------------------------------------------------------------------------------ the pre-pass */

typedef struct {
    Dyn *d;
    ZFn *info;
    MD_VEC(MdMap *) scopes;
    const char *self_cls;
} ZAn;

ZF ZRec *zrec(Dyn *d, const char *name, const char *zig) {
    ZRec *r = md_alloc(d->A, sizeof *r);
    memset(r, 0, sizeof *r);
    r->name = name;
    r->zig = zig;
    return r;
}

ZF ZFn *zfn_new(Dyn *d, MdMap *taken) {
    ZFn *f = md_alloc(d->A, sizeof *f);
    memset(f, 0, sizeof *f);
    f->taken = taken;
    return f;
}

ZF bool zan_visible(ZAn *an, const char *z) {
    for (size_t i = 0; i < an->scopes.count; ++i)
        md_map_each(an->scopes.items[i], e) if (IS(((ZRec *)e->value)->zig, z)) return true;
    return false;
}

ZF ZRec *zan_declare(ZAn *an, const char *name) {
    Dyn *d = an->d;
    ZFn *info = an->info;
    ZRec *rec;
    if (IS(name, "_")) {
        rec = zrec(d, name, "_");
    } else {
        const char *z = ZG(d)->ops.idn(d, name);
        while (md_map_has(info->taken, z) || zan_visible(an, z) || md_map_has(&info->used_fresh, z)) z = DF(d, "%s_", z);
        rec = zrec(d, name, z);
        zset_add(&info->used, z);
    }
    md_map_set(md_vec_last(&an->scopes), name, rec);
    return rec;
}

ZF ZRec *zan_resolve(ZAn *an, const char *name) {
    for (size_t i = an->scopes.count; i-- > 0;) {
        ZRec *r = md_map_get(an->scopes.items[i], name);
        if (r) return r;
    }
    return NULL;
}

ZF void zan_push(ZAn *an) {
    MdMap *m = md_alloc(an->d->A, sizeof *m);
    memset(m, 0, sizeof *m);
    md_vec_push(&an->scopes, m);
}

ZF void zan_pop(ZAn *an) { an->scopes.count -= 1; }

ZF ZRecs *zrecs(Dyn *d) {
    ZRecs *r = md_alloc(d->A, sizeof *r);
    memset(r, 0, sizeof *r);
    return r;
}

ZF void zan_stmts(ZAn *an, const IrList *ss);
ZF void zan_expr(ZAn *an, const IrNode *x);
ZF ZAn *zan_begin(Dyn *d, const IrStrs *params, const IrList *body, MdMap *taken, const char *self_cls,
                      const IrStrs *extra);

ZF void zan_block(ZAn *an, const IrList *ss) {
    zan_push(an);
    zan_stmts(an, ss);
    zan_pop(an);
}

ZF void zan_target(ZAn *an, const IrNode *t, bool read) {
    if (t->k == IR_NAME && (IS(t->kind, "local") || IS(t->kind, "param"))) {
        ZRec *rec = zan_resolve(an, t->id);
        if (rec) {
            rec->reassigned = true;
            rec->referenced = rec->referenced || read;
            md_map_set(&an->info->ref, zpk(an->d, t), rec);
        }
    } else {
        zan_expr(an, t);
    }
}

ZF void zan_stmt(ZAn *an, const IrNode *s) {
    Dyn *d = an->d;
    ZFn *info = an->info;
    switch (s->k) {
    case IR_VARDECL: {
        zan_expr(an, s->value);
        ZDecl *dc = md_alloc(d->A, sizeof *dc);
        MdMap *top = md_vec_last(&an->scopes);
        if (md_map_has(top, s->name) && !IS(s->name, "_")) {
            ZRec *rec = md_map_get(top, s->name);
            rec->reassigned = true;
            *dc = (ZDecl){rec, true};
        } else {
            *dc = (ZDecl){zan_declare(an, s->name), false};
        }
        md_map_set(&info->decl, zpk(d, s), dc);
        break;
    }
    case IR_ASSIGN:
        zan_expr(an, s->value);
        zan_target(an, s->target, false);
        break;
    case IR_AUGASSIGN:
        zan_expr(an, s->value);
        zan_target(an, s->target, true);
        break;
    case IR_EXPRSTMT: zan_expr(an, s->expr); break;
    case IR_IF:
        zan_expr(an, s->cond);
        zan_block(an, &s->then);
        zan_block(an, &s->orelse);
        break;
    case IR_WHILE:
        zan_expr(an, s->cond);
        zan_block(an, &s->body);
        break;
    case IR_FORRANGE: {
        zan_expr(an, s->start);
        zan_expr(an, s->stop);
        zan_expr(an, s->step);
        zan_push(an);
        ZRec *rec = zan_declare(an, !IS(s->var, "_") ? s->var : "i");
        rec->reassigned = rec->referenced = true;
        ZRecs *recs = zrecs(d);
        md_vec_push(recs, rec);
        md_map_set(&info->loop, zpk(d, s), recs);
        zan_block(an, &s->body);
        zan_pop(an);
        break;
    }
    case IR_FOREACH: {
        zan_expr(an, s->iter);
        zan_push(an);
        ZRecs *recs = zrecs(d);
        for (size_t i = 0; i < s->vars.count; ++i) md_vec_push(recs, zan_declare(an, s->vars.items[i]));
        zan_stmts(an, &s->body);
        zan_pop(an);
        md_map_set(&info->loop, zpk(d, s), recs);
        break;
    }
    case IR_RETURN: zan_expr(an, s->value); break;
    case IR_ASSERT:
        zan_expr(an, s->cond);
        zan_expr(an, s->msg);
        break;
    case IR_RAISE: zan_expr(an, s->msg); break;
    case IR_TRY: {
        zan_block(an, &s->body);
        zan_push(an);
        ZRec *rec = s->var && *s->var ? zan_declare(an, s->var) : NULL;
        zan_stmts(an, &s->handler);
        zan_pop(an);
        if (rec) md_map_set(&info->try_var, zpk(d, s), rec);
        break;
    }
    case IR_MATCH: zan_stmts(an, zig_lowered_match(d, s)); break;
    default: break;
    }
}

ZF void zan_stmts(ZAn *an, const IrList *ss) {
    IrList flat = {0};
    kit_lower_unpack(ss, &flat);
    for (size_t i = 0; i < flat.count; ++i) zan_stmt(an, flat.items[i]);
    md_vec_free(&flat);
}

ZF void zan_expr(ZAn *an, const IrNode *x) {
    if (!x) return;
    Dyn *d = an->d;
    ZFn *info = an->info;
    switch (x->k) {
    case IR_NAME:
        if (IS(x->kind, "self")) {
            if (info->self_rec) info->self_rec->referenced = true;
        } else if (IS(x->kind, "local") || IS(x->kind, "param")) {
            ZRec *rec = zan_resolve(an, x->id);
            if (rec) {
                rec->referenced = true;
                md_map_set(&info->ref, zpk(d, x), rec);
            }
        }
        return;
    case IR_ERRORMESSAGE: {
        ZRec *rec = zan_resolve(an, x->var);
        if (rec) {
            rec->referenced = true;
            md_map_set(&info->ref, zpk(d, x), rec);
        }
        return;
    }
    case IR_LISTCOMP: {
        zan_expr(an, x->iter);
        zan_push(an);
        ZRecs *recs = zrecs(d);
        md_vec_push(recs, zan_declare(an, x->var));
        md_map_set(&info->loop, zpk(d, x), recs);
        zan_expr(an, x->elem);
        zan_expr(an, x->cond);
        zan_pop(an);
        return;
    }
    case IR_LAMBDA: {
        if (x->ref) return;
        ZLam *lam = md_alloc(d->A, sizeof *lam);
        memset(lam, 0, sizeof *lam);
        MdMap free_ = {0};
        zig_free_names(d, x, &free_);
        IrStrs extra = {0};
        md_map_each(&free_, fe) {
            const ZFree *fr = fe->value;
            if (IS(fr->kind, "self")) {
                if (info->self_rec) info->self_rec->referenced = true;
                const IrType *st = an->self_cls ? ir_named(an->self_cls, NULL, 0) : fr->ty;
                md_vec_push(&lam->caps, ((ZCap){fe->key, st, "self", NULL}));
            } else {
                ZRec *rec = zan_resolve(an, fe->key);
                if (rec) rec->referenced = true;
                md_vec_push(&lam->caps, ((ZCap){fe->key, fr->ty, fr->kind, rec}));
            }
            md_vec_push(&extra, fe->key);
        }
        md_map_free(&free_);
        IrStrs params = {0};
        for (size_t i = 0; i < x->params.count; ++i) md_vec_push(&params, x->params.items[i]->name);
        ZAn *sub = zan_begin(d, &params, NULL, &ZG(d)->top, an->self_cls, &extra);
        zan_expr(sub, x->lbody);
        lam->sub = sub->info;
        md_map_set(&info->lambdas, zpk(d, x), lam);
        md_vec_free(&params);
        md_vec_free(&extra);
        return;
    }
    case IR_NEW: {
        IrList args = {0};
        dyn_new_args(d, x, &args);
        for (size_t i = 0; i < args.count; ++i) zan_expr(an, args.items[i]);
        md_vec_free(&args);
        return;
    }
    default: break;
    }
    if (x->k == IR_SUPERCALL && info->self_rec) info->self_rec->referenced = true;
    IrList kids = {0};
    ir_children(x, &kids);
    for (size_t i = 0; i < kids.count; ++i) zan_expr(an, kids.items[i]);
    md_vec_free(&kids);
}

ZF void zig_all_names(Dyn *d, const IrList *body, MdMap *out) {
    IrList all = {0};
    ir_walk(body->items, body->count, &all);
    for (size_t i = 0; i < all.count; ++i) {
        const IrNode *n = all.items[i];
        if (n->k == IR_NAME) zset_add(out, ZG(d)->ops.idn(d, n->id));
        if (n->k == IR_VARDECL) zset_add(out, ZG(d)->ops.idn(d, n->name));
        if (n->k == IR_FORRANGE) zset_add(out, ZG(d)->ops.idn(d, n->var));
        if (n->k == IR_FOREACH)
            for (size_t j = 0; j < n->vars.count; ++j) zset_add(out, ZG(d)->ops.idn(d, n->vars.items[j]));
        if (n->k == IR_LISTCOMP) zset_add(out, ZG(d)->ops.idn(d, n->var));
    }
    md_vec_free(&all);
}

ZF void zan_param(ZAn *an, const char *name) {
    if (IS(name, "self") && an->self_cls) {   /* the object, not a variable of a function */
        an->info->self_rec = zrec(an->d, "self", "self");
        md_map_set(md_vec_last(&an->scopes), "self", an->info->self_rec);
    } else {
        md_vec_push(&an->info->params, zan_declare(an, name));
    }
}

/* params: the Algodown names; extra: names declared before the body (a lambda's captures). */
ZF ZAn *zan_begin(Dyn *d, const IrStrs *params, const IrList *body, MdMap *taken, const char *self_cls,
                      const IrStrs *extra) {
    ZAn *an = md_alloc(d->A, sizeof *an);
    memset(an, 0, sizeof *an);
    an->d = d;
    an->info = zfn_new(d, taken);
    an->self_cls = self_cls;
    if (body) zig_all_names(d, body, &an->info->used);
    zan_push(an);
    for (size_t i = 0; params && i < params->count; ++i) zan_param(an, params->items[i]);
    for (size_t i = 0; extra && i < extra->count; ++i) zan_param(an, extra->items[i]);
    if (body) zan_stmts(an, body);
    return an;
}

ZF ZFn *zig_analyse(Dyn *d, const IrStrs *params, const IrList *body, MdMap *taken, const char *self_cls) {
    return zan_begin(d, params, body, taken, self_cls, NULL)->info;
}

ZF const char *zig_fresh(Dyn *d, const char *base) {
    ZFn *info = ZG(d)->info;
    int n = 1;
    const char *name = base;
    while (md_map_has(&info->used, name) || md_map_has(info->taken, name)) {
        ++n;
        name = DF(d, "%s%d", base, n);
    }
    zset_add(&info->used, name);
    zset_add(&info->used_fresh, name);
    return name;
}

ZF void zig_begin(Dyn *d, ZFn *info, const IrType *ret, bool fails) {
    Zg *z = ZG(d);
    z->info = info;
    z->ret_t = ret;
    z->fails = fails;
    z->raise_to = NULL;
    z->labels_used = calloc(1, sizeof(MdMap));
}

/* ------------------------------------------------------------------------------------------------ shared expression helpers */

ZF const char *zig_e(Dyn *d, const IrNode *x, int prec) {
    DEx r = ZG(d)->ops.e_(d, x);
    return r.p < prec ? DF(d, "(%s)", r.s) : r.s;
}

/* Expression x where a dst is expected. */
ZF const char *zig_cv(Dyn *d, const IrNode *x, const IrType *dst, int prec) {
    if (ir_teq(dst, T_FLOAT) && ir_teq(x->ty, T_INT) && x->k == IR_CONST && x->cv == CV_INT)
        return kit_repr_float(d->A, (double)x->i);
    if (IS(ZT(d, x->ty), ZT(d, dst)) || ir_teq(dst, T_NONE)) return zig_e(d, x, prec);
    const char *code = zig_e(d, x, ZA);
    return ZCONV(d, code, x->ty, dst);
}

ZF const char *zig_args(Dyn *d, const IrParams *params, const IrList *args) {
    IrStrs out = {0};
    for (size_t i = 0; i < params->count && i < args->count; ++i) md_vec_push(&out, zig_cv(d, args->items[i], params->items[i]->type, 0));
    const char *s = kit_join(d->A, &out, ", ");
    md_vec_free(&out);
    return s;
}

ZF DEx zig_conv_p(Dyn *d, const char *code, int p, const IrType *src, const IrType *dst) {
    if (IS(ZT(d, src), ZT(d, dst))) return zdx(code, p);
    return zdx(ZCONV(d, p >= ZA ? code : DF(d, "(%s)", code), src, dst), ZA);
}

ZF const IrType *zig_field_type(Dyn *d, const IrNode *x) {
    IrFields fs = {0};
    ir_all_fields(d->m, x->owner, &fs);
    const IrType *t = x->ty;
    for (size_t i = 0; i < fs.count; ++i)
        if (IS(fs.items[i]->name, x->name)) {
            t = fs.items[i]->type;
            break;
        }
    md_vec_free(&fs);
    return t;
}

ZF const char *zig_fpath(Dyn *d, const IrNode *x) {
    const IrType *ot = x->obj->ty;
    const char *cname = ot && ot->kind == TY_NAMED && md_map_has(&d->m->classes, ot->name) ? ot->name : x->owner;
    int n = zig_depth(d, cname, x->owner);
    MdBuf b = {0};
    for (int i = 0; i < n; ++i) md_buf_put(&b, "base.");
    md_buf_put(&b, ZG(d)->ops.fieldname(d, x->name));
    const char *s = md_buf_take(&b, d->A);
    md_buf_free(&b);
    return s;
}

ZF const char *zig_owner_of(Dyn *d, const char *cname, const IrField *f) {
    const IrClass *c = md_map_get(&d->m->classes, cname);
    while (c) {
        for (size_t i = 0; i < c->fields.count; ++i)
            if (c->fields.items[i] == f) return c->name;
        c = c->base ? md_map_get(&d->m->classes, c->base->name) : NULL;
    }
    return cname;
}

ZF const char *zig_field_path(Dyn *d, const char *cname, const IrField *f) {
    const char *owner = zig_owner_of(d, cname, f);
    int n = zig_depth(d, cname, owner);
    MdBuf b = {0};
    for (int i = 0; i < n; ++i) md_buf_put(&b, "base.");
    md_buf_put(&b, ZG(d)->ops.fieldname(d, f->name));
    const char *s = md_buf_take(&b, d->A);
    md_buf_free(&b);
    return s;
}

ZF IrStrs zig_safe_names(Dyn *d, const IrStrs *names, const MdMap *taken, const char *also) {
    IrStrs out = {0};
    for (size_t i = 0; i < names->count; ++i) {
        const char *z = !IS(names->items[i], "_") ? ZG(d)->ops.idn(d, names->items[i]) : "arg";
        for (;;) {
            bool clash = md_map_has(taken, z) || (also && IS(z, also));
            for (size_t j = 0; j < out.count && !clash; ++j) clash = IS(out.items[j], z);
            if (!clash) break;
            z = DF(d, "%s_", z);
        }
        md_vec_push(&out, z);
    }
    return out;
}

ZF IrStrs zig_ctor_params(Dyn *d, const IrClass *c, const MdMap *taken, IrFields *order) {
    dyn_ctor_order(d, c->name, order);
    IrStrs names = {0};
    for (size_t i = 0; i < order->count; ++i) md_vec_push(&names, order->items[i]->name);
    IrStrs out = zig_safe_names(d, &names, taken, "self");
    md_vec_free(&names);
    return out;
}

ZF IrStrs zig_capture_end(Dyn *d, KWriter *saved) {
    IrStrs lines = d->w->lines;
    d->w = saved;
    return lines;
}

ZF KWriter *zig_capture_begin(Dyn *d) {
    KWriter *saved = d->w;
    d->w = kw_new(d->A, d->indent_unit);
    return saved;
}

ZF const char *zig_indent_tail(Dyn *d, const char *text, const char *unit) {
    MdBuf b = {0};
    const char *p = text;
    bool first = true;
    for (;;) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (!first) md_buf_putc(&b, '\n');
        if (!first && n) md_buf_put(&b, unit);
        md_buf_putn(&b, p, n);
        first = false;
        if (!nl) break;
        p = nl + 1;
    }
    const char *s = b.data ? md_buf_take(&b, d->A) : "";
    md_buf_free(&b);
    return s;
}

/* ------------------------------------------------------------------------------------------------ conversions */

ZF const char *zig_box(Dyn *d, const char *code, const IrType *t) {
    return IS(ZT(d, t), ZVAL) ? code : DF(d, "mdc.box(%s)", code);
}

/* x stored where a value of type t is kept (a list item, a dict entry, a generic argument). */
ZF const char *zig_boxed(Dyn *d, const IrNode *x, const IrType *t) {
    if (!IS(ZT(d, t), ZVAL)) return zig_box(d, zig_cv(d, x, t, 0), t);
    return zig_box(d, zig_e(d, x, 0), x->ty);
}

/* A Val (an atom) as a value of type t. */
ZF const char *zig_unbox(Dyn *d, const char *code, const IrType *t) {
    const char *z = ZT(d, t);
    if (IS(z, ZVAL)) return code;
    static const char *const fields[][2] = {{"i64", "int"}, {"f64", "float"}, {"bool", "bool"}, {"[]const u8", "str"},
                                            {"*mdc.List", "list"}, {"*mdc.Dict", "dict"}, {"*mdc.Set", "set"},
                                            {"*mdc.Fn", "func"}};
    for (size_t i = 0; i < sizeof fields / sizeof *fields; ++i)
        if (IS(fields[i][0], z)) return DF(d, "%s.%s", code, fields[i][1]);
    if (t && t->kind == TY_NAMED && md_map_has(&d->m->classes, t->name))
        return DF(d, "%s.fromObj(%s.obj)", zig_tname(d, t->name), code);
    return DF(d, "mdc.unbox(%s, %s)", z, code);
}

ZF const char *zig_upcast(Dyn *d, const char *code, const char *src, const char *dst) {
    if (IS(src, dst)) return code;
    if (zig_is_iface(d, dst)) return DF(d, "%s.fromObj(%s.header())", zig_tname(d, dst), code);
    return DF(d, "&%s%s", code, zig_bases(d, zig_depth(d, src, dst)));
}

/* Code (an atom) of type src used where a dst is expected. */
ZF const char *zig_conv(Dyn *d, const char *code, const IrType *src, const IrType *dst) {
    const char *a = ZT(d, src), *b = ZT(d, dst);
    if (IS(a, b) || ir_teq(dst, T_NONE)) return code;
    if (IS(a, ZVAL)) return zig_unbox(d, code, dst);
    if (IS(b, ZVAL)) return DF(d, "mdc.box(%s)", code);
    if (ir_teq(src, T_INT) && ir_teq(dst, T_FLOAT)) return DF(d, "@as(f64, @floatFromInt(%s))", code);
    if (src && dst && src->kind == TY_NAMED && dst->kind == TY_NAMED) return zig_upcast(d, code, src->name, dst->name);
    if (src && src->kind == TY_OPT && !(dst && dst->kind == TY_OPT)) return zig_conv(d, DF(d, "%s.?", code), src->elem, dst);
    if (dst && dst->kind == TY_OPT && !(src && src->kind == TY_OPT)) return zig_conv(d, code, src, dst->elem);
    return code;
}

/* A call that can raise: `try` it, or leave the try block on an error. */
ZF DEx zig_guard(Dyn *d, const char *code, bool fails) {
    Zg *z = ZG(d);
    if (!fails) return zdx(code, ZA);
    if (!z->raise_to) return zdx(DF(d, "try %s", code), ZUNARY);
    zset_add(z->labels_used, z->raise_to);
    return zdx(DF(d, "(%s catch break :%s)", code, z->raise_to), ZA);
}

/* An element of a literal (boxed by the runtime): converted to the element type first. */
ZF const char *zig_item(Dyn *d, const IrNode *x, const IrType *t) {
    if (IS(ZT(d, t), ZVAL)) return zig_e(d, x, 0);
    return zig_cv(d, x, t, 0);
}

ZF const char *zig_items(Dyn *d, const IrList *xs, const IrType *t) {
    IrStrs parts = {0};
    for (size_t i = 0; i < xs->count; ++i) md_vec_push(&parts, zig_item(d, xs->items[i], t));
    const char *s = kit_join(d->A, &parts, ", ");
    md_vec_free(&parts);
    return s;
}

/* ------------------------------------------------------------------------------------------------ expressions */

ZF DEx zig_const(Dyn *d, const IrNode *x) {
    switch (x->cv) {
    case CV_NONE: return zdx(IS(ZT(d, x->ty), ZVAL) ? "@as(mdc.Val, .none)" : "null", ZA);
    case CV_BOOL: return zdx(x->b ? "true" : "false", ZA);
    case CV_INT:
        if (ir_teq(x->ty, T_FLOAT)) return zdx(kit_repr_float(d->A, (double)x->i), x->i < 0 ? ZUNARY : ZA);
        if (x->i == INT64_MIN) return zdx("std.math.minInt(i64)", ZA);
        return zdx(DF(d, "%lld", (long long)x->i), x->i < 0 ? ZUNARY : ZA);
    case CV_FLOAT: {
        if (isinf(x->f)) return x->f > 0 ? zdx("std.math.inf(f64)", ZA) : zdx("-std.math.inf(f64)", ZUNARY);
        if (isnan(x->f)) return zdx("std.math.nan(f64)", ZA);
        const char *r = kit_repr_float(d->A, x->f);
        if (!strchr(r, '.') && !strchr(r, 'e')) r = DF(d, "%s.0", r);
        return zdx(r, r[0] == '-' ? ZUNARY : ZA);
    }
    case CV_STR: return zdx(zig_str(d, x->s), ZA);
    }
    return zdx("null", ZA);
}

ZF DEx zig_method_call(Dyn *d, const IrNode *x) {
    IrClass *owner = NULL;
    IrFunc *f = NULL;
    ir_find_method(d->m, x->cls, x->method, &owner, &f);
    const char *recv_t = x->obj->ty && x->obj->ty->kind == TY_NAMED ? x->obj->ty->name : x->cls;
    const char *obj = zig_e(d, x->obj, ZA);
    const char *recv, *name;
    if (ir_is_interface(owner)) {
        recv = zig_upcast(d, obj, recv_t, owner->name);
        name = ZG(d)->ops.mname(d, f->name);
    } else {
        recv = DF(d, "%s%s", obj, zig_bases(d, zig_depth(d, recv_t, owner->name)));
        name = zig_poly(d, x->cls) ? ZG(d)->ops.mname(d, f->name) : zig_impl(d, owner->name, f);
    }
    const char *args = zig_args(d, &f->params, &x->args);
    DEx g = ZG(d)->ops.guard(d, DF(d, "%s.%s(%s)", recv, name, args), x->fails);
    return zig_conv_p(d, g.s, g.p, f->ret, x->ty);
}

ZF void zig_flat_concat(const IrNode *n, IrList *out) {
    if (n->k == IR_BINOP && ir_teq(n->ty, T_STR) && IS(n->op, "+")) {
        zig_flat_concat(n->left, out);
        zig_flat_concat(n->right, out);
    } else {
        md_vec_push(out, (IrNode *)n);
    }
}

ZF DEx zig_binop(Dyn *d, const IrNode *x) {
    const char *op = x->op;
    const IrType *ty = x->ty;
    if (ir_teq(ty, T_STR)) {
        if (IS(op, "+")) {
            IrList parts = {0};
            zig_flat_concat(x, &parts);
            IrStrs codes = {0};
            for (size_t i = 0; i < parts.count; ++i) md_vec_push(&codes, zig_e(d, parts.items[i], 0));
            const char *s = codes.count == 2 ? DF(d, "mdc.concat(%s, %s)", codes.items[0], codes.items[1])
                                             : DF(d, "mdc.cat(.{ %s })", kit_join(d->A, &codes, ", "));
            md_vec_free(&parts);
            md_vec_free(&codes);
            return zdx(s, ZA);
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
        const char *zop = is_int ? DF(d, "%s%%", op) : op;
        const char *left = zig_cv(d, x->left, t, p);
        if ((is_int || ir_teq(t, T_FLOAT)) && x->left->k == IR_CONST)
            left = DF(d, "@as(%s, %s)", ZT(d, t), left);   /* sized: literals alone are computed exactly, at compile time */
        return zdx(DF(d, "%s %s %s", left, zop, zig_cv(d, x->right, t, p + 1)), p);
    }
    const char *a = zig_cv(d, x->left, t, 0);
    const char *b = zig_cv(d, x->right, t, 0);
    if (IS(op, "/")) return zdx(DF(d, "mdc.div(%s, %s)", a, b), ZA);
    if (IS(op, "//")) return zdx(DF(d, "mdc.%s(%s, %s)", is_int ? "floorDiv" : "floorDivF", a, b), ZA);
    if (IS(op, "%")) return zdx(DF(d, "mdc.%s(%s, %s)", is_int ? "mod" : "modF", a, b), ZA);
    if (IS(op, "**")) return zdx(is_int ? DF(d, "mdc.ipow(%s, %s)", a, b) : DF(d, "mdc.pow(%s, %s)", a, b), ZA);
    dyn_unimplemented(d, op);
}

ZF bool zig_is_num(const IrType *t) { return ir_teq(t, T_INT) || ir_teq(t, T_FLOAT) || ir_teq(t, T_BOOL); }

ZF const char *zig_order(const char *op) {
    return IS(op, "<") ? ".lt" : IS(op, ">") ? ".gt" : IS(op, "<=") ? ".gt" : ".lt";
}

ZF DEx zig_compare(Dyn *d, const IrNode *x) {
    const char *op = x->op;
    const IrType *lt = x->left->ty, *rt_ = x->right->ty;
    int p = PREC_CMP;
    const IrType *var_t = ir_var_t("T");
    if (IS(op, "in") || IS(op, "not in")) {
        bool neg = IS(op, "not in");
        const char *code;
        if (ir_teq(rt_, T_STR)) {
            const char *r = zig_e(d, x->right, 0);
            code = DF(d, "mdc.contains(%s, %s)", r, zig_e(d, x->left, 0));
        } else if (rt_->kind == TY_DICT) {
            const char *r = zig_e(d, x->right, ZA);
            code = DF(d, "%s.has(%s)", r, zig_boxed(d, x->left, rt_->elem));
        } else {
            const char *r = zig_e(d, x->right, ZA);
            code = DF(d, "%s.%s(%s)", r, rt_->kind == TY_SET ? "has" : "contains", zig_boxed(d, x->left, rt_->elem));
        }
        return neg ? zdx(DF(d, "!%s", code), ZUNARY) : zdx(code, ZA);
    }
    if ((IS(op, "==") || IS(op, "!=")) && (d->ops.deep(d, lt) || d->ops.deep(d, rt_))) {
        const char *a = zig_boxed(d, x->left, var_t);
        const char *b = zig_boxed(d, x->right, var_t);
        return zdx(DF(d, "%smdc.eq(%s, %s)", IS(op, "!=") ? "!" : "", a, b), IS(op, "!=") ? ZUNARY : ZA);
    }
    if (zig_is_num(lt) && zig_is_num(rt_)) {
        const IrType *t = ir_teq(lt, T_FLOAT) || ir_teq(rt_, T_FLOAT) ? T_FLOAT : lt;
        const char *a = zig_cv(d, x->left, t, p + 1);
        return zdx(DF(d, "%s %s %s", a, op, zig_cv(d, x->right, t, p + 1)), p);
    }
    if (ir_teq(lt, T_STR) && ir_teq(rt_, T_STR)) {
        const char *a = zig_e(d, x->left, 0);
        const char *b = zig_e(d, x->right, 0);
        if (IS(op, "==")) return zdx(DF(d, "std.mem.eql(u8, %s, %s)", a, b), ZA);
        if (IS(op, "!=")) return zdx(DF(d, "!std.mem.eql(u8, %s, %s)", a, b), ZUNARY);
        const char *want = IS(op, "<") || IS(op, ">") ? "==" : "!=";
        return zdx(DF(d, "std.mem.order(u8, %s, %s) %s %s", a, b, want, zig_order(op)), p);
    }
    if (zig_is_enum(d, lt) && zig_is_enum(d, rt_)) {
        if (IS(op, "==") || IS(op, "!=")) {
            const char *a = zig_e(d, x->left, p + 1);
            return zdx(DF(d, "%s %s %s", a, op, zig_e(d, x->right, p + 1)), p);
        }
        const char *a = zig_e(d, x->left, 0);
        return zdx(DF(d, "@intFromEnum(%s) %s @intFromEnum(%s)", a, op, zig_e(d, x->right, 0)), p);
    }
    if (IS(op, "==") || IS(op, "!=")) {
        if (lt && rt_ && lt->kind == TY_NAMED && rt_->kind == TY_NAMED && !IS(ZT(d, lt), ZT(d, rt_))) {
            const char *a = zig_e(d, x->left, ZA);
            return zdx(DF(d, "%s.header() %s %s.header()", a, op, zig_e(d, x->right, ZA)), p);
        }
        const char *a = zig_e(d, x->left, p + 1);
        return zdx(DF(d, "%s %s %s", a, op, zig_e(d, x->right, p + 1)), p);
    }
    dyn_unimplemented(d, DF(d, "compare %s", op));
}

ZF const char *zig_fstring(Dyn *d, const IrParts *parts) {
    IrStrs out = {0};
    size_t real = 0;
    const IrPart *only = NULL;
    for (size_t i = 0; i < parts->count; ++i) {
        const IrPart *part = &parts->items[i];
        if (part->text) {
            if (*part->text) {
                md_vec_push(&out, zig_str(d, part->text));
                ++real;
                only = part;
            }
            continue;
        }
        ++real;
        only = part;
        if (part->spec && *part->spec) {
            const char *v = zig_cv(d, part->expr, T_FLOAT, 0);
            md_vec_push(&out, DF(d, "mdc.fixed(%s, %d)", v, atoi(part->spec + 1)));
        } else {
            md_vec_push(&out, zig_e(d, part->expr, 0));
        }
    }
    const char *s;
    if (!out.count) s = "\"\"";
    else if (real == 1 && (only->text || (ir_teq(only->expr->ty, T_STR) && !(only->spec && *only->spec)))) s = out.items[0];
    else s = DF(d, "mdc.cat(.{ %s })", kit_join(d->A, &out, ", "));
    md_vec_free(&out);
    return s;
}

ZF const char *zig_to_str(Dyn *d, const IrNode *x) {
    const IrType *t = x->ty;
    if (ir_teq(t, T_STR)) return zig_e(d, x, 0);
    if (ir_teq(t, T_INT)) return DF(d, "mdc.intStr(%s)", zig_e(d, x, 0));
    if (ir_teq(t, T_FLOAT)) return DF(d, "mdc.floatStr(%s)", zig_e(d, x, 0));
    if (ir_teq(t, T_BOOL)) return DF(d, "mdc.boolStr(%s)", zig_e(d, x, 0));
    return DF(d, "mdc.toStr(%s)", zig_boxed(d, x, ir_var_t("T")));
}

/* The slice of values a loop or comprehension goes over. */
ZF const char *zig_source(Dyn *d, const IrNode *it) {
    const IrType *t = it->ty;
    if (ir_teq(t, T_STR)) return DF(d, "mdc.chars(%s).items", zig_e(d, it, 0));
    if (t->kind == TY_SET) return DF(d, "%s.itemSlice()", zig_e(d, it, ZA));
    if (t->kind == TY_DICT) return DF(d, "%s.keyItems()", zig_e(d, it, ZA));
    return DF(d, "%s.items", zig_e(d, it, ZA));
}

ZF const char *zig_listcomp(Dyn *d, const IrNode *x) {
    const char *u = d->indent_unit;
    const char *label = zig_fresh(d, "comp");
    const char *out = zig_fresh(d, "out");
    ZRecs *recs = md_map_get(&ZG(d)->info->loop, zpk(d, x));
    ZRec *rec = recs->items[0];
    const IrType *it = x->iter->ty;
    const IrType *elem_t = x->var_type ? x->var_type : (it->kind == TY_LIST || it->kind == TY_SET) ? it->elem : T_STR;
    const char *src = zig_source(d, x->iter);
    const char *pre = NULL, *cap;
    if (IS(rec->zig, "_") || !rec->referenced) {   /* Zig rejects a capture or constant nothing reads */
        cap = "_";
    } else if (IS(ZT(d, elem_t), ZVAL)) {
        cap = rec->zig;
    } else {
        cap = zig_fresh(d, "item");
        pre = DF(d, "const %s = %s;", rec->zig, zig_unbox(d, cap, elem_t));
    }
    const char *add = DF(d, "%s.append(%s);", out, zig_boxed(d, x->elem, x->ty->elem));
    const char *u2 = DF(d, "%s%s", u, u);
    MdBuf b = {0};
    md_buf_printf(&b, "%s: {\n%sconst %s = mdc.List.new();\n%sfor (%s) |%s| {", label, u, out, u, zig_indent_tail(d, src, u), cap);
    if (pre) md_buf_printf(&b, "\n%s%s", u2, pre);
    if (x->cond) {
        const char *c = zig_e(d, x->cond, 0);
        md_buf_printf(&b, "\n%s%s", u2, zig_indent_tail(d, DF(d, "if (%s) %s", c, add), u2));
    } else {
        md_buf_printf(&b, "\n%s%s", u2, zig_indent_tail(d, add, u2));
    }
    md_buf_printf(&b, "\n%s}\n%sbreak :%s %s;\n}", u, u, label, out);
    const char *s = md_buf_take(&b, d->A);
    md_buf_free(&b);
    return s;
}

ZF const char *zig_func_ref(Dyn *d, const IrNode *x) {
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
        md_vec_push(&args, zig_conv(d, zig_unbox(d, DF(d, "args[%zu]", i), pt), pt, f->params.items[i]->type));
    }
    const char *call = DF(d, "%s(%s)", fname, kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    IrStrs *lines = md_alloc(d->A, sizeof *lines);
    memset(lines, 0, sizeof *lines);
    md_vec_push(lines, DF(d, "// %s used as a value", x->ref));
    md_vec_push(lines, DF(d, "fn %s(_: *const mdc.Fn, %s: []const mdc.Val) mdc.Val {", name, f->params.count ? "args" : "_"));
    if (ir_teq(f->ret, T_NONE)) {
        md_vec_push(lines, DF(d, "    %s;", call));
        md_vec_push(lines, "    return .none;");
    } else {
        md_vec_push(lines, DF(d, "    return %s;", zig_box(d, zig_conv(d, call, f->ret, x->ty->elem), x->ty->elem)));
    }
    md_vec_push(lines, "}");
    md_vec_push(&z->lifted, lines);
    return name;
}

ZF const char *zig_lambda(Dyn *d, const IrNode *x) {
    Zg *z = ZG(d);
    if (x->ref) return DF(d, "mdc.func(%s, .{})", zig_func_ref(d, x));
    ZLam *lam = md_map_get(&z->info->lambdas, zpk(d, x));
    ZCaps *caps = &lam->caps;
    ZFn *sub = lam->sub;
    z->n_lambda += 1;
    const char *name = DF(d, "lambda%d", z->n_lambda);
    while (md_map_has(&z->top, name)) name = DF(d, "%s_", name);
    zset_add(&z->top, name);
    IrStrs env = {0};
    for (size_t i = 0; i < caps->count; ++i) {
        const ZCap *c = &caps->items[i];
        if (IS(c->kind, "self")) md_vec_push(&env, "self");
        else if (IS(c->kind, "error")) md_vec_push(&env, DF(d, "%s.message", c->rec ? c->rec->zig : z->ops.idn(d, c->name)));
        else md_vec_push(&env, c->rec ? c->rec->zig : z->ops.idn(d, c->name));
    }
    KWriter *saved_w = d->w;
    ZFn *saved_info = z->info;
    const IrType *saved_ret = z->ret_t;
    bool saved_fails = z->fails;
    const char *saved_raise = z->raise_to;
    MdMap *saved_labels = z->labels_used;
    d->w = kw_new(d->A, d->indent_unit);
    zig_begin(d, sub, x->ty->elem, false);
    KWriter *w = d->w;
    size_t n_params = x->params.count;
    const char *f_name = caps->count ? zig_fresh(d, "closure") : "_";
    const char *a_name = n_params ? zig_fresh(d, "args") : "_";
    kw_put(w, DF(d, "// %s:%d: a lambda", d->spec, x->line));
    kw_put(w, DF(d, "fn %s(%s: *const mdc.Fn, %s: []const mdc.Val) mdc.Val {", name, f_name, a_name));
    kw_in(w);
    size_t i = 0;
    for (size_t j = 0; j < caps->count; ++j) {
        const ZCap *c = &caps->items[j];
        if (IS(c->kind, "self")) continue;
        if (n_params + i >= sub->params.count) break;
        ZRec *rec = sub->params.items[n_params + i];
        const IrType *t = IS(c->kind, "error") ? T_STR : c->ty;
        kw_put(w, DF(d, "const %s = %s;", rec->zig, zig_unbox(d, DF(d, "%s.env[%zu]", f_name, i), t)));
        if (!rec->referenced) kw_put(w, DF(d, "_ = %s;", rec->zig));
        ++i;
    }
    for (size_t j = 0; j < caps->count; ++j)
        if (IS(caps->items[j].kind, "self")) {
            kw_put(w, DF(d, "const self = %s;", zig_unbox(d, DF(d, "%s.env[%zu]", f_name, j), caps->items[j].ty)));
            break;
        }
    for (size_t j = 0; j < n_params && j < sub->params.count; ++j) {
        ZRec *rec = sub->params.items[j];
        if (IS(rec->zig, "_") || !rec->referenced) continue;
        kw_put(w, DF(d, "const %s = %s;", rec->zig, zig_unbox(d, DF(d, "%s[%zu]", a_name, j), x->params.items[j]->type)));
    }
    if (ir_teq(x->ty->elem, T_NONE)) {
        const char *code = zig_e(d, x->lbody, 0);
        kw_put(w, DF(d, "%s%s;", !ir_teq(x->lbody->ty, T_NONE) ? "_ = " : "", code));
        kw_put(w, "return .none;");
    } else {
        kw_put(w, DF(d, "return %s;", zig_boxed(d, x->lbody, x->ty->elem)));
    }
    kw_out(w);
    kw_put(w, "}");
    IrStrs *lines = md_alloc(d->A, sizeof *lines);
    *lines = w->lines;
    md_vec_push(&z->lifted, lines);
    d->w = saved_w;
    z->info = saved_info;
    z->ret_t = saved_ret;
    z->fails = saved_fails;
    z->raise_to = saved_raise;
    z->labels_used = saved_labels;
    const char *s = env.count ? DF(d, "mdc.func(%s, .{ %s })", name, kit_join(d->A, &env, ", ")) : DF(d, "mdc.func(%s, .{})", name);
    md_vec_free(&env);
    return s;
}

ZF const char *zig_joined(Dyn *d, const IrList *xs) {
    IrStrs parts = {0};
    for (size_t i = 0; i < xs->count; ++i) md_vec_push(&parts, zig_e(d, xs->items[i], 0));
    const char *s = kit_join(d->A, &parts, ", ");
    md_vec_free(&parts);
    return s;
}

ZF DEx zig_builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "print")) {
        if (!a->count) return zdx("mdc.println(\"\")", ZA);
        if (a->count == 1 && ir_teq(a0->ty, T_STR)) return zdx(DF(d, "mdc.println(%s)", zig_e(d, a0, 0)), ZA);
        return zdx(DF(d, "mdc.print(.{ %s })", zig_joined(d, a)), ZA);
    }
    if (IS(n, "read_line")) return zdx("mdc.readLine()", ZA);
    if (IS(n, "arguments")) return zdx("mdc.arguments()", ZA);
    if (IS(n, "read_text")) return zdx(DF(d, "mdc.readText(%s)", zig_e(d, a0, 0)), ZA);
    if (IS(n, "write_text")) return zdx(DF(d, "mdc.writeText(%s, %s)", zig_e(d, a0, 0), zig_e(d, a->items[1], 0)), ZA);
    if (IS(n, "file_exists")) return zdx(DF(d, "mdc.fileExists(%s)", zig_e(d, a0, 0)), ZA);
    if (IS(n, "len")) {
        if (ir_teq(a0->ty, T_STR)) return zdx(DF(d, "mdc.strLen(%s)", zig_e(d, a0, 0)), ZA);
        return zdx(DF(d, "%s.len()", zig_e(d, a0, ZA)), ZA);
    }
    if (IS(n, "repr")) return zdx(DF(d, "mdc.repr(%s)", zig_boxed(d, a0, ir_var_t("T"))), ZA);
    if (IS(n, "str")) return zdx(zig_to_str(d, a0), ZA);
    if (IS(n, "int")) {
        const IrType *t = a0->ty;
        if (ir_teq(t, T_INT)) return ZG(d)->ops.e_(d, a0);
        if (ir_teq(t, T_STR)) return zdx(DF(d, "mdc.parseInt(%s)", zig_e(d, a0, 0)), ZA);
        if (ir_teq(t, T_BOOL)) return zdx(DF(d, "@as(i64, @intFromBool(%s))", zig_e(d, a0, 0)), ZA);
        return zdx(DF(d, "mdc.toInt(%s)", zig_e(d, a0, 0)), ZA);
    }
    if (IS(n, "float")) {
        const IrType *t = a0->ty;
        if (ir_teq(t, T_STR)) return zdx(DF(d, "mdc.parseFloat(%s)", zig_e(d, a0, 0)), ZA);
        if (ir_teq(t, T_BOOL)) return zdx(DF(d, "@as(f64, @floatFromInt(@intFromBool(%s)))", zig_e(d, a0, 0)), ZA);
        return zdx(zig_cv(d, a0, T_FLOAT, ZA), ZA);
    }
    if (IS(n, "abs")) {
        if (ir_teq(x->ty, T_INT)) return zdx(DF(d, "mdc.absInt(%s)", zig_e(d, a0, 0)), ZA);
        return zdx(DF(d, "@abs(%s)", zig_cv(d, a0, T_FLOAT, 0)), ZA);
    }
    if (IS(n, "enum_name")) return zdx(DF(d, "@tagName(%s)", zig_e(d, a0, 0)), ZA);
    if (IS(n, "enum_value")) return zdx(DF(d, "@intFromEnum(%s)", zig_e(d, a0, 0)), ZA);
    if (IS(n, "floor") || IS(n, "ceil")) {
        if (ir_teq(a0->ty, T_INT)) return ZG(d)->ops.e_(d, a0);
        return zdx(DF(d, "mdc.%s(%s)", n, zig_e(d, a0, 0)), ZA);
    }
    if (IS(n, "sqrt")) return zdx(DF(d, "mdc.math(@sqrt(%s))", zig_cv(d, a0, T_FLOAT, 0)), ZA);
    if (dyn_is_math(n)) {
        IrStrs vs = {0};
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&vs, zig_cv(d, a->items[i], T_FLOAT, 0));
        DEx r = zdx(DF(d, "mdc.math(mdc.%s(%s))", n, kit_join(d->A, &vs, ", ")), ZA);
        md_vec_free(&vs);
        return r;
    }
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return zdx(zig_unbox(d, DF(d, "mdc.%sOf(%s)", n, zig_e(d, a0, 0)), x->ty), ZA);
        if (ir_teq(x->ty, T_STR)) {
            const char *code = zig_e(d, a0, 0);
            for (size_t i = 1; i < a->count; ++i) code = DF(d, "mdc.%sStr(%s, %s)", n, code, zig_e(d, a->items[i], 0));
            return zdx(code, ZA);
        }
        if (ir_teq(x->ty, T_FLOAT)) {
            /* @min and @max give the other operand for NaN and put -0.0 below 0.0; Python keeps the first of equals */
            const char *code = zig_cv(d, a0, T_FLOAT, 0);
            for (size_t i = 1; i < a->count; ++i)
                code = DF(d, "mdc.%sFloat(%s, %s)", n, code, zig_cv(d, a->items[i], T_FLOAT, 0));
            return zdx(code, ZA);
        }
        IrStrs vs = {0};
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&vs, zig_cv(d, a->items[i], x->ty, 0));
        DEx r = zdx(DF(d, "@%s(%s)", n, kit_join(d->A, &vs, ", ")), ZA);
        md_vec_free(&vs);
        return r;
    }
    if (IS(n, "sum")) return zdx(DF(d, "mdc.%s(%s)", ir_teq(x->ty, T_INT) ? "sumInt" : "sumFloat", zig_e(d, a0, 0)), ZA);
    if (IS(n, "set")) {
        if (!a->count) return zdx("mdc.Set.new()", ZA);
        if (a0->ty->kind == TY_SET) return zdx(DF(d, "%s.copy()", zig_e(d, a0, ZA)), ZA);
        return zdx(DF(d, "mdc.Set.fromList(%s)", zig_e(d, a0, 0)), ZA);
    }
    if (IS(n, "set_items")) return zdx(DF(d, "%s.toList()", zig_e(d, a0, ZA)), ZA);
    if (IS(n, "sorted_by")) {
        const char *rev = a->count > 2 ? zig_e(d, a->items[2], 0) : "false";
        const char *o = zig_e(d, a0, 0);
        return zdx(DF(d, "mdc.sortedBy(%s, %s, %s)", o, zig_e(d, a->items[1], 0), rev), ZA);
    }
    if (IS(n, "min_by") || IS(n, "max_by")) {
        const char *fn = IS(n, "min_by") ? "minBy" : "maxBy";
        const char *o = zig_e(d, a0, 0);
        return zdx(zig_unbox(d, DF(d, "mdc.%s(%s, %s)", fn, o, zig_e(d, a->items[1], 0)), x->ty), ZA);
    }
    if (IS(n, "sorted")) return zdx(DF(d, "mdc.sorted(%s)", zig_e(d, a0, 0)), ZA);
    if (IS(n, "round")) {
        if (a->count == 2) {
            const char *v = zig_cv(d, a0, T_FLOAT, 0);
            return zdx(DF(d, "mdc.roundTo(%s, %s)", v, zig_e(d, a->items[1], 0)), ZA);
        }
        return zdx(DF(d, "mdc.roundInt(%s)", zig_cv(d, a0, T_FLOAT, 0)), ZA);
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
        DEx r = zdx(DF(d, "mdc.range(%s)", kit_join(d->A, &vals, ", ")), ZA);
        md_vec_free(&vals);
        return r;
    }
    dyn_unimplemented(d, n);
}

ZF DEx zig_bmethod(Dyn *d, const IrNode *x) {
    const char *n = x->name, *recv = x->recv;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(recv, "str")) {
        const char *s = zig_e(d, x->obj, 0);
        if (IS(n, "split")) return zdx(a0 ? DF(d, "mdc.split(%s, %s)", s, zig_e(d, a0, 0)) : DF(d, "mdc.splitWhitespace(%s)", s), ZA);
        if (IS(n, "join")) return zdx(DF(d, "mdc.join(%s, %s)", s, zig_e(d, a0, 0)), ZA);
        const char *name = IS(n, "startswith") ? "startsWith" : IS(n, "endswith") ? "endsWith" : n;
        IrStrs parts = {0};
        md_vec_push(&parts, s);
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&parts, zig_e(d, a->items[i], 0));
        DEx r = zdx(DF(d, "mdc.%s(%s)", name, kit_join(d->A, &parts, ", ")), ZA);
        md_vec_free(&parts);
        return r;
    }
    const char *o = zig_e(d, x->obj, ZA);
    const IrType *t = x->obj->ty;
    if (IS(recv, "list")) {
        if (IS(n, "append")) return zdx(DF(d, "%s.append(%s)", o, zig_boxed(d, a0, t->elem)), ZA);
        if (IS(n, "insert")) {
            const char *i = zig_e(d, a0, 0);
            return zdx(DF(d, "%s.insert(%s, %s)", o, i, zig_boxed(d, a->items[1], t->elem)), ZA);
        }
        if (IS(n, "pop")) {
            const char *call = a0 ? DF(d, "%s.popAt(%s)", o, zig_e(d, a0, 0)) : DF(d, "%s.pop()", o);
            return zdx(zig_unbox(d, call, x->ty), ZA);
        }
        if (IS(n, "index") || IS(n, "count") || IS(n, "remove")) return zdx(DF(d, "%s.%s(%s)", o, n, zig_boxed(d, a0, t->elem)), ZA);
        if (IS(n, "sort_by")) {
            const char *rev = a->count > 1 ? zig_e(d, a->items[1], 0) : "false";
            return zdx(DF(d, "%s.sortBy(%s, %s)", o, zig_e(d, a0, 0), rev), ZA);
        }
        return zdx(DF(d, "%s.%s(%s)", o, n, zig_joined(d, a)), ZA);
    }
    if (IS(recv, "dict")) {
        if (IS(n, "get")) {
            const char *dflt = a->count > 1 ? zig_boxed(d, a->items[1], t->value) : "@as(mdc.Val, .none)";
            return zdx(zig_unbox(d, DF(d, "%s.getOr(%s, %s)", o, zig_boxed(d, a0, t->elem), dflt), x->ty), ZA);
        }
        if (IS(n, "pop")) return zdx(zig_unbox(d, DF(d, "%s.pop(%s)", o, zig_boxed(d, a0, t->elem)), x->ty), ZA);
        return zdx(DF(d, "%s.%s()", o, n), ZA);
    }
    if (IS(recv, "set")) {
        if (IS(n, "add") || IS(n, "remove") || IS(n, "discard")) return zdx(DF(d, "%s.%s(%s)", o, n, zig_boxed(d, a0, t->elem)), ZA);
        return zdx(DF(d, "%s.%s(%s)", o, IS(n, "union") ? "union_" : n, zig_joined(d, a)), ZA);
    }
    if (IS(n, "sort_by")) {
        const char *rev = a->count > 1 ? zig_e(d, a->items[1], 0) : "false";
        return zdx(DF(d, "%s.sortBy(%s, %s)", o, zig_e(d, a0, 0), rev), ZA);
    }
    dyn_unimplemented(d, DF(d, "%s.%s", recv, n));
}

ZF DEx zig_e_(Dyn *d, const IrNode *x) {
    Zg *z = ZG(d);
    switch (x->k) {
    case IR_CONST: return z->ops.const_(d, x);
    case IR_NAME: {
        if (IS(x->kind, "self")) return zdx("self", ZA);
        if (IS(x->kind, "const")) return zdx(z->ops.idn(d, x->id), ZA);
        ZRec *rec = md_map_get(&z->info->ref, zpk(d, x));
        return zdx(rec ? rec->zig : z->ops.idn(d, x->id), ZA);
    }
    case IR_FIELDGET: {
        const char *o = zig_e(d, x->obj, ZA);
        return zdx(ZCONV(d, DF(d, "%s.%s", o, zig_fpath(d, x)), zig_field_type(d, x), x->ty), ZA);
    }
    case IR_ENUMMEMBER: {
        const char *m = !zin(Z_KEYWORDS, x->member) && !z_primitive(x->member) ? x->member : DF(d, "@%s", zig_str(d, x->member));
        return zdx(DF(d, "%s.%s", zig_tname(d, x->enum_), m), ZA);
    }
    case IR_NEW: {
        IrFields order = {0};
        dyn_ctor_order(d, x->cls, &order);
        IrList nargs = {0};
        dyn_new_args(d, x, &nargs);
        IrStrs args = {0};
        for (size_t i = 0; i < nargs.count && i < order.count; ++i) md_vec_push(&args, zig_cv(d, nargs.items[i], order.items[i]->type, 0));
        DEx r = z->ops.guard(d, DF(d, "%s.new(%s)", zig_tname(d, x->cls), kit_join(d->A, &args, ", ")), zig_ctor_fails(d, x->cls));
        md_vec_free(&order);
        md_vec_free(&nargs);
        md_vec_free(&args);
        return r;
    }
    case IR_CALL: {
        const IrFunc *f = md_map_get(&d->m->funcs, x->func);
        const char *args = zig_args(d, &f->params, &x->args);
        DEx g = z->ops.guard(d, DF(d, "%s(%s)", (const char *)md_map_get(&z->fnames, x->func), args), x->fails);
        return zig_conv_p(d, g.s, g.p, f->ret, x->ty);
    }
    case IR_METHODCALL: return z->ops.method_call(d, x);
    case IR_STATICCALL: {
        IrClass *owner = NULL;
        IrFunc *f = NULL;
        ir_find_method(d->m, x->cls, x->method, &owner, &f);
        const char *args = zig_args(d, &f->params, &x->args);
        DEx g = z->ops.guard(d, DF(d, "%s.%s(%s)", zig_tname(d, owner->name), z->ops.mname(d, x->method), args), x->fails);
        return zig_conv_p(d, g.s, g.p, f->ret, x->ty);
    }
    case IR_SUPERCALL: {
        IrClass *owner = NULL;
        IrFunc *f = NULL;
        ir_find_method(d->m, x->base, x->method, &owner, &f);
        const char *recv = DF(d, "self%s", zig_bases(d, zig_depth(d, z->cls_now->name, owner->name)));
        const char *args = zig_args(d, &f->params, &x->args);
        DEx g = z->ops.guard(d, DF(d, "%s.%s(%s)", recv, zig_impl(d, owner->name, f), args), x->fails);
        return zig_conv_p(d, g.s, g.p, f->ret, x->ty);
    }
    case IR_BUILTIN: return z->ops.builtin(d, x);
    case IR_BUILTINMETHOD: return z->ops.bmethod(d, x);
    case IR_BINOP: return z->ops.binop(d, x);
    case IR_COMPARE: return z->ops.compare(d, x);
    case IR_BOOLOP: {
        int p = kit_prec(x->op);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->values.count; ++i) md_vec_push(&parts, zig_e(d, x->values.items[i], p + 1));
        DEx r = zdx(kit_join(d->A, &parts, DF(d, " %s ", x->op)), p);
        md_vec_free(&parts);
        return r;
    }
    case IR_NOT: return zdx(DF(d, "!%s", zig_e(d, x->operand, ZA)), ZUNARY);
    case IR_NEG: {
        const IrNode *o = x->operand;
        if (o->k == IR_CONST && (o->cv == CV_INT || o->cv == CV_FLOAT)) {
            IrNode *c = ir_node(d->A, IR_CONST, x->line, x->ty);
            c->cv = o->cv;
            c->i = (int64_t)(0 - (uint64_t)o->i);
            c->f = -o->f;
            return z->ops.const_(d, c);
        }
        return zdx(DF(d, "%s%s", ir_teq(x->ty, T_INT) ? "-%" : "-", zig_cv(d, o, x->ty, ZA)), ZUNARY);
    }
    case IR_ISNONE: {
        const char *op = x->negate ? "!=" : "==";
        if (IS(ZT(d, x->operand->ty), ZVAL)) return zdx(DF(d, "%s %s .none", zig_e(d, x->operand, ZA), op), PREC_CMP);
        return zdx(DF(d, "%s %s null", zig_e(d, x->operand, PREC_CMP + 1), op), PREC_CMP);
    }
    case IR_IFEXP: {
        const char *c = zig_e(d, x->cond, 0);
        const char *a = zig_cv(d, x->then_x, x->ty, 1);
        const char *b = zig_cv(d, x->else_x, x->ty, 1);
        const char *code = DF(d, "if (%s) %s else %s", c, a, b);
        if (x->then_x->k == IR_CONST || x->else_x->k == IR_CONST) return zdx(DF(d, "@as(%s, %s)", ZT(d, x->ty), code), ZA);
        return zdx(code, ZLOW);
    }
    case IR_INDEX: {
        const char *o = zig_e(d, x->obj, ZA);
        if (IS(x->recv, "str")) return zdx(DF(d, "mdc.charAt(%s, %s)", o, zig_e(d, x->index, 0)), ZA);
        if (IS(x->recv, "dict")) return zdx(zig_unbox(d, DF(d, "%s.get(%s)", o, zig_boxed(d, x->index, x->obj->ty->elem)), x->ty), ZA);
        return zdx(zig_unbox(d, DF(d, "%s.get(%s)", o, zig_e(d, x->index, 0)), x->ty), ZA);
    }
    case IR_SLICE: {
        const char *lo = x->lo ? zig_e(d, x->lo, 0) : "0";
        const char *hi = x->hi ? zig_e(d, x->hi, 0) : "mdc.end";
        if (IS(x->recv, "str")) return zdx(DF(d, "mdc.sliceStr(%s, %s, %s)", zig_e(d, x->obj, 0), lo, hi), ZA);
        return zdx(DF(d, "%s.slice(%s, %s)", zig_e(d, x->obj, ZA), lo, hi), ZA);
    }
    case IR_LISTLIT:
        if (!x->elems.count) return zdx("mdc.List.new()", ZA);
        return zdx(DF(d, "mdc.listOf(.{ %s })", zig_items(d, &x->elems, x->ty->elem)), ZA);
    case IR_SETLIT:
        if (!x->elems.count) return zdx("mdc.Set.new()", ZA);
        return zdx(DF(d, "mdc.setOf(.{ %s })", zig_items(d, &x->elems, x->ty->elem)), ZA);
    case IR_DICTLIT: {
        if (!x->keys.count) return zdx("mdc.Dict.new()", ZA);
        IrStrs kv = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = zig_item(d, x->keys.items[i], x->ty->elem);
            md_vec_push(&kv, DF(d, "%s, %s", k, zig_item(d, x->values.items[i], x->ty->value)));
        }
        DEx r = zdx(DF(d, "mdc.dictOf(.{ %s })", kit_join(d->A, &kv, ", ")), ZA);
        md_vec_free(&kv);
        return r;
    }
    case IR_FSTRING: return zdx(zig_fstring(d, &x->parts), ZA);
    case IR_UNWRAP:
    case IR_UPCAST: return zdx(ZCONV(d, zig_e(d, x->operand, ZA), x->operand->ty, x->ty), ZA);
    case IR_LISTCOMP: return zdx(z->ops.listcomp(d, x), ZA);
    case IR_LAMBDA: return zdx(z->ops.lambda_(d, x), ZA);
    case IR_CALLVALUE: {
        const char *f = zig_e(d, x->callee, ZA);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->args.count && i < x->callee->ty->nargs; ++i)
            md_vec_push(&parts, zig_item(d, x->args.items[i], x->callee->ty->args[i]));
        const char *call = DF(d, "%s.call(.{ %s })", f, kit_join(d->A, &parts, ", "));
        md_vec_free(&parts);
        return zdx(!ir_teq(x->ty, T_NONE) ? zig_unbox(d, call, x->ty) : call, ZA);
    }
    case IR_ERRORMESSAGE: {
        ZRec *rec = md_map_get(&z->info->ref, zpk(d, x));
        return zdx(DF(d, "%s.message", rec ? rec->zig : z->ops.idn(d, x->var)), ZA);
    }
    case IR_COPYOF: {
        const IrType *t = x->ty;
        bool deep = (t->kind == TY_LIST && ir_is_collection(t->elem)) || (t->kind == TY_DICT && ir_is_collection(t->value));
        return zdx(DF(d, "%s.%s()", zig_e(d, x->operand, ZA), deep ? "deepCopy" : "copy"), ZA);
    }
    default: break;
    }
    dyn_unimplemented(d, "expression");
}

/* ------------------------------------------------------------------------------------------------ statements */

ZF void zig_block(Dyn *d, const IrList *stmts);

/* Zig sees that the block never reaches its end (so nothing may follow it). */
ZF bool zig_ends(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    bool out = false;
    if (flat.count) {
        const IrNode *s = flat.items[flat.count - 1];
        if (s->k == IR_MATCH) out = zig_ends(d, zig_lowered_match(d, s));
        else if (s->k == IR_RETURN || s->k == IR_RAISE) out = true;
        else if (s->k == IR_IF) out = s->orelse.count && zig_ends(d, &s->then) && zig_ends(d, &s->orelse);
        else if (s->k == IR_WHILE) out = s->cond->k == IR_CONST && s->cond->cv == CV_BOOL && s->cond->b && !zig_has_break(&s->body);
        else if (s->k == IR_TRY) out = zig_ends(d, &s->body) && zig_ends(d, &s->handler);
    }
    md_vec_free(&flat);
    return out;
}

ZF const char *zig_place(Dyn *d, const IrNode *t) {
    Zg *z = ZG(d);
    if (t->k == IR_NAME) {
        if (IS(t->kind, "const")) return z->ops.idn(d, t->id);
        ZRec *rec = md_map_get(&z->info->ref, zpk(d, t));
        return rec ? rec->zig : z->ops.idn(d, t->id);
    }
    if (t->k == IR_FIELDGET) {
        const char *o = zig_e(d, t->obj, ZA);
        return DF(d, "%s.%s", o, zig_fpath(d, t));
    }
    dyn_unimplemented(d, "assignment target");
}

ZF void zig_assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX) {
        const char *o = zig_e(d, target->obj, ZA);
        const IrType *ot = target->obj->ty;
        if (IS(target->recv, "dict")) {
            const char *k = zig_boxed(d, target->index, ot->elem);
            DW(d, DF(d, "%s.put(%s, %s);", o, k, zig_boxed(d, value, ot->value)));
        } else {
            const char *i = zig_e(d, target->index, 0);
            DW(d, DF(d, "%s.set(%s, %s);", o, i, zig_boxed(d, value, ot->elem)));
        }
        return;
    }
    const IrType *t = target->k == IR_FIELDGET ? zig_field_type(d, target) : target->ty;
    const char *p = zig_place(d, target);
    DW(d, DF(d, "%s = %s;", p, zig_cv(d, value, t, 0)));
}

ZF IrNode *zig_binop_node(Dyn *d, const IrNode *s) {
    IrNode *b = ir_node(d->A, IR_BINOP, s->line, s->target->ty);
    b->op = s->op;
    b->left = s->target;
    b->right = s->value;
    return b;
}

ZF void zig_aug_assign(Dyn *d, const IrNode *s) {
    const IrNode *t = s->target;
    if (t->ty->kind == TY_LIST && IS(s->op, "+")) {
        const char *o = zig_e(d, t, ZA);
        DW(d, DF(d, "%s.extend(%s);", o, zig_e(d, s->value, 0)));
        return;
    }
    if (t->k == IR_INDEX) {
        zig_assign(d, t, zig_binop_node(d, s));
        return;
    }
    const IrType *declared = t->k == IR_FIELDGET ? zig_field_type(d, t) : t->ty;
    if (ir_teq(declared, t->ty) && (ir_teq(t->ty, T_INT) || ir_teq(t->ty, T_FLOAT)) &&
        (IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*"))) {
        const char *op = ir_teq(t->ty, T_INT) ? DF(d, "%s%%", s->op) : s->op;
        const char *p = zig_place(d, t);
        DW(d, DF(d, "%s %s= %s;", p, op, zig_cv(d, s->value, t->ty, 0)));
        return;
    }
    zig_assign(d, t, zig_binop_node(d, s));
}

ZF bool zig_assigned(Dyn *d, const IrList *body, const char *name) {
    IrList flat = {0};
    kit_lower_unpack(body, &flat);
    bool found = false;
    for (size_t i = 0; i < flat.count; ++i) {
        const IrNode *s = flat.items[i];
        if ((s->k == IR_ASSIGN || s->k == IR_AUGASSIGN) && s->target->k == IR_NAME && IS(s->target->id, name)) found = true;
        const IrList *lists[] = {&s->then, &s->orelse, &s->body, &s->handler};
        for (size_t j = 0; j < 4; ++j)
            if (zig_assigned(d, lists[j], name)) found = true;
        if (s->k == IR_MATCH && zig_assigned(d, zig_lowered_match(d, s), name)) found = true;
    }
    md_vec_free(&flat);
    return found;
}

ZF void zig_for_range(Dyn *d, const IrNode *s) {
    /* Python evaluates the bounds once, in order. A new value given to the variable lasts until the next step: then
     * the loop counts in a hidden variable and copies it into the variable at the top of the body. */
    KWriter *w = d->w;
    ZRecs *recs = md_map_get(&ZG(d)->info->loop, zpk(d, s));
    const ZRec *rec = recs->items[0];
    const char *v = rec->zig;
    bool hidden = kit_range_hidden(s);
    const char *h = hidden ? zig_fresh(d, DF(d, "mdc_%s", v)) : v;
    const IrNode *stop_x = s->stop;
    DW(d, "{");
    kw_in(w);
    DW(d, DF(d, "var %s: i64 = %s;", h, zig_cv(d, s->start, T_INT, 0)));
    const char *stop;
    if (stop_x->k == IR_CONST ||
        (stop_x->k == IR_NAME && (IS(stop_x->kind, "const") || IS(stop_x->kind, "param") || IS(stop_x->kind, "local")) &&
         !zig_assigned(d, &s->body, stop_x->id))) {
        stop = zig_e(d, stop_x, PREC_CMP + 1);
    } else {
        stop = zig_fresh(d, DF(d, "%s_end", v));
        DW(d, DF(d, "const %s: i64 = %s;", stop, zig_cv(d, stop_x, T_INT, 0)));
    }
    int64_t k = s->has_step_const ? s->step_const : 0;
    if (k) {
        /* a step that would go past the int limit stops the loop instead (Zig's safe builds panic on overflow) */
        const char *step = kit_range_wraps(s) ? DF(d, "%s = std.math.add(i64, %s, %lld) catch break", h, h, (long long)k)
                         : k > 0 ? DF(d, "%s += %lld", h, (long long)k) : DF(d, "%s -= %lld", h, (long long)-k);
        DW(d, DF(d, "while (%s %s %s) : (%s) {", h, k > 0 ? "<" : ">", stop, step));
    } else {
        const char *st = zig_fresh(d, DF(d, "%s_step", v));
        DW(d, DF(d, "const %s: i64 = %s;", st, zig_cv(d, s->step, T_INT, 0)));
        DW(d, DF(d, "if (%s == 0) mdc.panic(\"range() step must not be zero\");", st));
        DW(d, DF(d, "while (if (%s > 0) %s < %s else %s > %s) : (%s = std.math.add(i64, %s, %s) catch break) {", st, h,
                 stop, h, stop, h, h, st));
    }
    kw_in(w);
    if (hidden) {
        DW(d, DF(d, "var %s: i64 = %s;", v, h));
        if (!rec->referenced) DW(d, DF(d, "_ = &%s;", v));
    }
    zig_block(d, &s->body);
    kw_out(w);
    DW(d, "}");
    kw_out(w);
    DW(d, "}");
}

ZF const char *zig_loop_var(Dyn *d, const ZRec *rec, const char *cap, const IrType *t) {
    const char *line = DF(d, "%s %s", rec->reassigned ? "var" : "const", rec->zig);
    line = rec->reassigned ? DF(d, "%s: %s = %s;", line, ZT(d, t), zig_unbox(d, cap, t)) : DF(d, "%s = %s;", line, zig_unbox(d, cap, t));
    if (!rec->referenced && !rec->reassigned) line = DF(d, "%s _ = %s;", line, rec->zig);
    return line;
}

ZF void zig_for_each(Dyn *d, const IrNode *s) {
    KWriter *w = d->w;
    ZRecs *recs = md_map_get(&ZG(d)->info->loop, zpk(d, s));
    IrStrs lines = {0};
    const IrType *t0 = s->var_types.count > 0 ? s->var_types.items[0] : NULL;
    if (IS(s->kind, "items")) {
        const char *dv = zig_e(d, s->iter, ZA);
        IrStrs caps = {0};
        for (size_t i = 0; i < recs->count && i < 2; ++i) {
            ZRec *rec = recs->items[i];
            const IrType *t = s->var_types.count > i ? s->var_types.items[i] : NULL;
            if (IS(rec->zig, "_")) {
                md_vec_push(&caps, "_");
            } else if (IS(ZT(d, t), ZVAL) && !rec->reassigned) {
                md_vec_push(&caps, rec->zig);
            } else {
                const char *c = zig_fresh(d, !caps.count ? "key" : "value");
                md_vec_push(&caps, c);
                md_vec_push(&lines, zig_loop_var(d, rec, c, t));
            }
        }
        DW(d, DF(d, "for (%s.keyItems(), %s.valueItems()) |%s, %s| {", dv, dv, caps.items[0], caps.items[1]));
        md_vec_free(&caps);
    } else {
        const char *keys = DF(d, "%s.keyItems()", zig_e(d, s->iter, ZA));
        const char *values = DF(d, "%s.valueItems()", zig_e(d, s->iter, ZA));
        const char *src = IS(s->kind, "keys") ? keys : IS(s->kind, "values") ? values : zig_source(d, s->iter);
        ZRec *rec = recs->items[0];
        const IrType *it = s->iter->ty;
        const IrType *t = t0 ? t0 : (it->kind == TY_LIST || it->kind == TY_SET) ? it->elem : T_STR;
        const char *cap;
        if (IS(rec->zig, "_")) {
            cap = "_";
        } else if (IS(ZT(d, t), ZVAL) && !rec->reassigned) {
            cap = rec->zig;
        } else {
            cap = zig_fresh(d, "item");
            md_vec_push(&lines, zig_loop_var(d, rec, cap, t));
        }
        DW(d, DF(d, "for (%s) |%s| {", src, cap));
    }
    kw_in(w);
    for (size_t i = 0; i < lines.count; ++i) DW(d, lines.items[i]);
    zig_block(d, &s->body);
    kw_out(w);
    DW(d, "}");
    md_vec_free(&lines);
}

ZF void zig_try(Dyn *d, const IrNode *s) {
    Zg *z = ZG(d);
    const char *body_label = zig_fresh(d, "body");
    const char *saved = z->raise_to;
    z->raise_to = body_label;
    KWriter *sw = zig_capture_begin(d);
    zig_block(d, &s->body);
    IrStrs lines = zig_capture_end(d, sw);
    z->raise_to = saved;
    KWriter *w = d->w;
    ZRec *rec = md_map_get(&z->info->try_var, zpk(d, s));
    if (!md_map_has(z->labels_used, body_label)) {
        DW(d, DF(d, "{ // try (%s:%d): nothing here can raise an error", d->spec, s->line));
        kw_in(w);
        for (size_t i = 0; i < lines.count; ++i) DW(d, lines.items[i]);
        kw_out(w);
        DW(d, "}");
        if (!s->handler.count || zig_ends(d, &s->body)) return;
        /* Zig rejects a variable that nothing uses or changes, and the handler may be the only place that does. */
        DW(d, "if (false) { // the handler");
        kw_in(w);
        if (rec && rec->referenced) DW(d, DF(d, "const %s = mdc.caught();", rec->zig));
        zig_block(d, &s->handler);
        kw_out(w);
        DW(d, "}");
        return;
    }
    bool ends = zig_ends(d, &s->body);
    const char *done = ends ? NULL : zig_fresh(d, "handled");
    DW(d, DF(d, "%s{ // try (%s:%d)", done ? DF(d, "%s: ", done) : "", d->spec, s->line));
    kw_in(w);
    DW(d, DF(d, "%s: {", body_label));
    kw_in(w);
    for (size_t i = 0; i < lines.count; ++i) DW(d, lines.items[i]);
    if (done) DW(d, DF(d, "break :%s;", done));
    kw_out(w);
    DW(d, "}");
    if (rec && rec->referenced) DW(d, DF(d, "const %s = mdc.caught();", rec->zig));
    zig_block(d, &s->handler);
    kw_out(w);
    DW(d, "}");
}

ZF void zig_stmt(Dyn *d, const IrNode *s) {
    Zg *z = ZG(d);
    KWriter *w = d->w;
    switch (s->k) {
    case IR_VARDECL: {
        ZDecl *dc = md_map_get(&z->info->decl, zpk(d, s));
        const char *value = zig_cv(d, s->value, s->vtype, 0);
        if (IS(dc->rec->zig, "_")) {
            DW(d, DF(d, "_ = %s;", value));
        } else if (dc->is_assign) {
            DW(d, DF(d, "%s = %s;", dc->rec->zig, value));
        } else {
            DW(d, DF(d, "%s %s: %s = %s;", dc->rec->reassigned ? "var" : "const", dc->rec->zig, ZT(d, s->vtype), value));
            if (!dc->rec->referenced && !dc->rec->reassigned) DW(d, DF(d, "_ = %s;", dc->rec->zig));
        }
        break;
    }
    case IR_ASSIGN: zig_assign(d, s->target, s->value); break;
    case IR_AUGASSIGN: zig_aug_assign(d, s); break;
    case IR_EXPRSTMT: {
        const char *code = zig_e(d, s->expr, 0);
        bool discard = !ir_teq(s->expr->ty, T_NONE) || s->expr->k == IR_CALLVALUE;
        DW(d, DF(d, "%s%s;", discard ? "_ = " : "", code));
        break;
    }
    case IR_IF: {
        DW(d, DF(d, "if (%s) {", zig_e(d, s->cond, 0)));
        kw_in(w);
        zig_block(d, &s->then);
        kw_out(w);
        const IrList *rest = &s->orelse;
        while (rest->count == 1 && rest->items[0]->k == IR_IF) {
            DW(d, DF(d, "} else if (%s) {", zig_e(d, rest->items[0]->cond, 0)));
            kw_in(w);
            zig_block(d, &rest->items[0]->then);
            kw_out(w);
            rest = &rest->items[0]->orelse;
        }
        if (rest->count) {
            DW(d, "} else {");
            kw_in(w);
            zig_block(d, rest);
            kw_out(w);
        }
        DW(d, "}");
        break;
    }
    case IR_WHILE:
        DW(d, DF(d, "while (%s) {", zig_e(d, s->cond, 0)));
        kw_in(w);
        zig_block(d, &s->body);
        kw_out(w);
        DW(d, "}");
        break;
    case IR_FORRANGE: zig_for_range(d, s); break;
    case IR_FOREACH: zig_for_each(d, s); break;
    case IR_BREAK: DW(d, "break;"); break;
    case IR_CONTINUE: DW(d, "continue;"); break;
    case IR_RETURN:
        if (!s->value || ir_teq(z->ret_t, T_NONE)) DW(d, "return;");
        else DW(d, DF(d, "return %s;", zig_cv(d, s->value, z->ret_t, 0)));
        break;
    case IR_ASSERT: {
        const char *msg = s->msg ? zig_e(d, s->msg, 0) : "null";
        DW(d, DF(d, "if (!%s) mdc.assertFailed(%s);", zig_e(d, s->cond, ZA), msg));
        break;
    }
    case IR_RAISE: {
        const char *msg = zig_e(d, s->msg, 0);
        if (!z->raise_to) {
            DW(d, DF(d, "try mdc.raise(%s);", msg));
        } else {
            zset_add(z->labels_used, z->raise_to);
            DW(d, DF(d, "mdc.raise(%s) catch break :%s;", msg, z->raise_to));
        }
        break;
    }
    case IR_TRY: zig_try(d, s); break;
    default: dyn_unimplemented(d, "statement");
    }
}

ZF void zig_block(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    for (size_t i = 0; i < flat.count; ++i) {
        if (flat.items[i]->k == IR_MATCH) zig_block(d, zig_lowered_match(d, flat.items[i]));
        else zig_stmt(d, flat.items[i]);
    }
    md_vec_free(&flat);
}

/* ------------------------------------------------------------------------------------------------ declarations */

ZF void zig_doc(Dyn *d, const char *text) {
    if (text && *text) dyn_doc(d, text, "///");
}

ZF const char *zig_param_list(Dyn *d, const ZFn *info, const IrParams *params, const char *with_self) {
    IrStrs ps = {0};
    if (with_self) md_vec_push(&ps, DF(d, "self: %s", with_self));
    for (size_t i = 0; i < info->params.count && i < params->count; ++i) {
        const ZRec *rec = info->params.items[i];
        md_vec_push(&ps, DF(d, "%s: %s", rec->reassigned ? DF(d, "%s_in", rec->zig) : rec->zig, ZT(d, params->items[i]->type)));
    }
    const char *s = kit_join(d->A, &ps, ", ");
    md_vec_free(&ps);
    return s;
}

/* Parameters the body changes are copied into variables; unused ones are discarded. */
ZF void zig_prologue(Dyn *d, const ZFn *info, const IrParams *params) {
    if (info->self_rec && !info->self_rec->referenced) DW(d, "_ = self;");
    for (size_t i = 0; i < info->params.count && i < params->count; ++i) {
        const ZRec *rec = info->params.items[i];
        if (rec->reassigned) DW(d, DF(d, "var %s: %s = %s_in;", rec->zig, ZT(d, params->items[i]->type), rec->zig));
        else if (!rec->referenced) DW(d, DF(d, "_ = %s;", rec->zig));
    }
}

ZF void zig_fn_body(Dyn *d, const IrList *body) {
    zig_block(d, body);
    if (!ir_teq(ZG(d)->ret_t, T_NONE) && !zig_ends(d, body)) DW(d, "mdc.panic(\"the function ended without returning a value\");");
}

ZF IrStrs zig_param_names(const IrParams *params) {
    IrStrs out = {0};
    for (size_t i = 0; i < params->count; ++i) md_vec_push(&out, params->items[i]->name);
    return out;
}

ZF void zig_function(Dyn *d, const IrFunc *f) {
    Zg *z = ZG(d);
    IrStrs names = zig_param_names(&f->params);
    ZFn *info = zig_analyse(d, &names, &f->body, &z->top, NULL);
    md_vec_free(&names);
    zig_begin(d, info, f->ret, f->fails);
    zig_doc(d, f->doc);
    DW(d, DF(d, "fn %s(%s) %s {  // %s:%d", (const char *)md_map_get(&z->fnames, f->name), zig_param_list(d, info, &f->params, NULL),
             zig_rt(d, f->ret, f->fails), d->spec, f->line));
    kw_in(d->w);
    zig_prologue(d, info, &f->params);
    zig_fn_body(d, &f->body);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

ZF void zig_enum(Dyn *d, const IrEnum *e) {
    zig_doc(d, e->doc);
    DW(d, DF(d, "const %s = enum(i64) {", zig_tname(d, e->name)));
    kw_in(d->w);
    for (size_t i = 0; i < e->members.count; ++i) {
        const char *n = e->members.items[i].name;
        const char *m = !zin(Z_KEYWORDS, n) && !z_primitive(n) ? n : DF(d, "@%s", zig_str(d, n));
        DW(d, DF(d, "%s = %lld,", m, (long long)e->members.items[i].value));
    }
    kw_empty(d->w);
    DW(d, DF(d, "pub const mdc_type = %s;", zig_str(d, e->name)));
    kw_out(d->w);
    DW(d, "};");
    kw_empty(d->w);
}

ZF bool zig_eq_needed(Dyn *d, const IrClass *c) {
    IrClass *owner = NULL;
    IrFunc *f = NULL;
    return ir_is_record(c) || ir_find_method(d->m, c->name, "__eq__", &owner, &f);
}

ZF void zig_descriptor(Dyn *d, const IrClass *c) {
    IrClassVec ps = {0};
    zig_poly_ancestors(d, c, &ps);
    IrStrs tables = {0}, parts = {0};
    for (size_t i = 0; i < ps.count; ++i) {
        const char *pn = zig_tname(d, ps.items[i]->name);
        md_vec_push(&tables, DF(d, ".{ .iface = &%s.iface, .methods = &as_%s }", pn, pn));
    }
    md_vec_push(&parts, DF(d, ".name = %s", zig_str(d, c->name)));
    md_vec_push(&parts, ".str = mdcStr");
    if (zig_eq_needed(d, c)) md_vec_push(&parts, ".eq = mdcEq");
    if (tables.count) md_vec_push(&parts, DF(d, ".tables = &.{ %s }", kit_join(d->A, &tables, ", ")));
    DW(d, DF(d, "pub const class = mdc.Class{ %s };", kit_join(d->A, &parts, ", ")));
    md_vec_free(&ps);
    md_vec_free(&tables);
    md_vec_free(&parts);
}

ZF const char *zig_fn_type(Dyn *d, const IrFunc *f) {
    IrStrs ps = {0};
    md_vec_push(&ps, "*mdc.Obj");
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&ps, ZT(d, f->params.items[i]->type));
    const char *s = DF(d, "*const fn (%s) %s", kit_join(d->A, &ps, ", "), zig_rt(d, f->ret, f->fails));
    md_vec_free(&ps);
    return s;
}

ZF void zig_methods_struct(Dyn *d, const IrClass *c) {
    ZFuncs fs = {0};
    zig_table_methods(c, &fs);
    if (!fs.count) {
        DW(d, "pub const Methods = struct {};");
        return;
    }
    DW(d, "pub const Methods = struct {");
    kw_in(d->w);
    for (size_t i = 0; i < fs.count; ++i) DW(d, DF(d, "%s: %s,", ZG(d)->ops.mname(d, fs.items[i]->name), zig_fn_type(d, fs.items[i])));
    kw_out(d->w);
    DW(d, "};");
    md_vec_free(&fs);
}

ZF void zig_dispatcher(Dyn *d, const IrClass *c, const IrFunc *f, const MdMap *taken) {
    const char *n = zig_tname(d, c->name);
    IrStrs pn = zig_param_names(&f->params);
    IrStrs names = zig_safe_names(d, &pn, taken, "self");
    IrStrs ps = {0}, args = {0};
    md_vec_push(&ps, DF(d, "self: *%s", n));
    md_vec_push(&args, "self.header()");
    for (size_t i = 0; i < names.count; ++i) {
        md_vec_push(&ps, DF(d, "%s: %s", names.items[i], ZT(d, f->params.items[i]->type)));
        md_vec_push(&args, names.items[i]);
    }
    const char *m = ZG(d)->ops.mname(d, f->name);
    kw_empty(d->w);
    DW(d, DF(d, "/// %s.%s: runs the method of the object's own class.", c->name, f->name));
    DW(d, DF(d, "pub fn %s(%s) %s {", m, kit_join(d->A, &ps, ", "), zig_rt(d, f->ret, f->fails)));
    DW(d, DF(d, "    return self.header().methods(%s).%s(%s);", n, m, kit_join(d->A, &args, ", ")));
    DW(d, "}");
    md_vec_free(&pn);
    md_vec_free(&names);
    md_vec_free(&ps);
    md_vec_free(&args);
}

/* c's method table for base class or interface p: functions that call c's own methods. */
ZF void zig_table(Dyn *d, const IrClass *c, const IrClass *p) {
    const char *pn = zig_tname(d, p->name);
    ZFuncs fs = {0};
    zig_table_methods(p, &fs);
    kw_empty(d->w);
    if (!fs.count) {
        DW(d, DF(d, "const as_%s = %s.Methods{};", pn, pn));
        return;
    }
    IrStrs entries = {0};
    for (size_t i = 0; i < fs.count; ++i) {
        const IrFunc *f = fs.items[i];
        IrClass *owner = NULL;
        IrFunc *impl = NULL;
        ir_find_method(d->m, c->name, f->name, &owner, &impl);
        const char *m = ZG(d)->ops.mname(d, f->name);
        const char *fname = DF(d, "as_%s_%s", pn, m);
        md_vec_push(&entries, DF(d, ".%s = %s", m, fname));
        IrStrs ps = {0}, args = {0};
        md_vec_push(&ps, "o: *mdc.Obj");
        for (size_t j = 0; j < f->params.count; ++j) {
            const char *a = DF(d, "a%zu", j);
            md_vec_push(&ps, DF(d, "%s: %s", a, ZT(d, f->params.items[j]->type)));
            if (j < impl->params.count) md_vec_push(&args, ZCONV(d, a, f->params.items[j]->type, impl->params.items[j]->type));
        }
        const char *recv = DF(d, "fromObj(o)%s", zig_bases(d, zig_depth(d, c->name, owner->name)));
        const char *call = DF(d, "%s.%s(%s)", recv, zig_impl(d, owner->name, impl), kit_join(d->A, &args, ", "));
        DW(d, DF(d, "fn %s(%s) %s {", fname, kit_join(d->A, &ps, ", "), zig_rt(d, f->ret, f->fails)));
        if (ir_teq(f->ret, T_NONE)) DW(d, DF(d, "    return %s;", call));
        else if (impl->fails) DW(d, DF(d, "    return %s;", ZCONV(d, DF(d, "(try %s)", call), impl->ret, f->ret)));
        else DW(d, DF(d, "    return %s;", ZCONV(d, call, impl->ret, f->ret)));
        DW(d, "}");
        md_vec_free(&ps);
        md_vec_free(&args);
    }
    DW(d, DF(d, "const as_%s = %s.Methods{ %s };", pn, pn, kit_join(d->A, &entries, ", ")));
    md_vec_free(&entries);
    md_vec_free(&fs);
}

ZF void zig_str_fn(Dyn *d, const IrClass *c) {
    kw_empty(d->w);
    IrClass *owner = NULL;
    IrFunc *f = NULL;
    if (ir_find_method(d->m, c->name, "__str__", &owner, &f) && !f->abstract) {
        const char *call = DF(d, "fromObj(o)%s.%s()", zig_bases(d, zig_depth(d, c->name, owner->name)), zig_impl(d, owner->name, f));
        DW(d, "fn mdcStr(o: *mdc.Obj) []const u8 {");
        DW(d, DF(d, "    return %s%s;", call, f->fails ? " catch mdc.uncaught()" : ""));
        DW(d, "}");
        return;
    }
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!fields.count) {
        DW(d, "fn mdcStr(_: *mdc.Obj) []const u8 {");
        DW(d, DF(d, "    return %s;", zig_str(d, DF(d, "%s()", c->name))));
        DW(d, "}");
        return;
    }
    IrStrs names = {0}, vals = {0};
    for (size_t i = 0; i < fields.count; ++i) {
        md_vec_push(&names, zig_str(d, fields.items[i]->name));
        md_vec_push(&vals, DF(d, "mdc.box(self.%s)", zig_field_path(d, c->name, fields.items[i])));
    }
    DW(d, "fn mdcStr(o: *mdc.Obj) []const u8 {");
    DW(d, "    const self = fromObj(o);");
    DW(d, DF(d, "    return mdc.objRepr(%s, &.{ %s }, &.{ %s });", zig_str(d, c->name), kit_join(d->A, &names, ", "),
             kit_join(d->A, &vals, ", ")));
    DW(d, "}");
    md_vec_free(&fields);
    md_vec_free(&names);
    md_vec_free(&vals);
}

ZF const char *zig_eq_code(Dyn *d, const char *a, const char *b, const IrType *t) {
    if (zig_is_num(t) || zig_is_enum(d, t)) return DF(d, "%s == %s", a, b);
    if (ir_teq(t, T_STR)) return DF(d, "std.mem.eql(u8, %s, %s)", a, b);
    return DF(d, "mdc.eq(mdc.box(%s), mdc.box(%s))", a, b);
}

ZF void zig_eq_fn(Dyn *d, const IrClass *c) {
    kw_empty(d->w);
    IrClass *owner = NULL;
    IrFunc *f = NULL;
    bool found = ir_find_method(d->m, c->name, "__eq__", &owner, &f);
    DW(d, "fn mdcEq(a: *mdc.Obj, b: *mdc.Obj) bool {");
    kw_in(d->w);
    if (found && !f->abstract) {
        const IrType *pt = f->params.items[0]->type;
        const char *other = pt && pt->kind == TY_NAMED && md_map_has(&d->m->classes, pt->name)
                                ? DF(d, "%s.fromObj(b)", zig_tname(d, pt->name))
                                : "mdc.Val{ .obj = b }";
        const char *call = DF(d, "fromObj(a)%s.%s(%s)", zig_bases(d, zig_depth(d, c->name, owner->name)), zig_impl(d, owner->name, f), other);
        DW(d, DF(d, "return %s%s;", call, f->fails ? " catch mdc.uncaught()" : ""));
    } else {
        IrFields fields = {0};
        ir_all_fields(d->m, c->name, &fields);
        if (!fields.count) {
            DW(d, "_ = a;");
            DW(d, "_ = b;");
            DW(d, "return true;");
        } else {
            DW(d, "const self = fromObj(a);");
            DW(d, "const other = fromObj(b);");
            IrStrs parts = {0};
            for (size_t i = 0; i < fields.count; ++i) {
                const char *fp = zig_field_path(d, c->name, fields.items[i]);
                md_vec_push(&parts, zig_eq_code(d, DF(d, "self.%s", fp), DF(d, "other.%s", fp), fields.items[i]->type));
            }
            DW(d, DF(d, "return %s;", kit_join(d->A, &parts, " and ")));
            md_vec_free(&parts);
        }
        md_vec_free(&fields);
    }
    kw_out(d->w);
    DW(d, "}");
}

ZF void zig_new(Dyn *d, const IrClass *c, const MdMap *taken) {
    const char *n = zig_tname(d, c->name);
    IrFields order = {0};
    IrStrs names = zig_ctor_params(d, c, taken, &order);
    bool fails = zig_ctor_fails(d, c->name);
    IrStrs ps = {0};
    for (size_t i = 0; i < names.count; ++i) md_vec_push(&ps, DF(d, "%s: %s", names.items[i], ZT(d, order.items[i]->type)));
    DW(d, DF(d, "pub fn new(%s) %s*%s {", kit_join(d->A, &ps, ", "), fails ? "mdc.Error!" : "", n));
    kw_in(d->w);
    DW(d, DF(d, "const self = mdc.create(%s);", n));
    DW(d, DF(d, "self.%s = .{ .cls = &class };", zig_header_path(d, c->name)));
    DW(d, DF(d, "%sself.init(%s);", fails ? "try " : "", kit_join(d->A, &names, ", ")));
    DW(d, "return self;");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    md_vec_free(&order);
    md_vec_free(&names);
    md_vec_free(&ps);
}

/* Sets the fields (the base class's first), checks the rules, runs __post_init__. */
ZF void zig_init(Dyn *d, const IrClass *c, const MdMap *taken) {
    const char *n = zig_tname(d, c->name);
    IrFields order = {0};
    IrStrs names = zig_ctor_params(d, c, taken, &order);
    bool fails = zig_ctor_fails(d, c->name);
    MdMap by_field = {0};
    for (size_t i = 0; i < names.count; ++i) md_map_set(&by_field, order.items[i]->name, (void *)names.items[i]);
    static const IrList empty = {0};
    const IrList *body = c->post_init && c->post_init->body.count ? &c->post_init->body : &empty;
    MdMap *init_taken = zset_copy(taken);
    for (size_t i = 0; i < names.count; ++i) zset_add(init_taken, names.items[i]);
    IrStrs self_only = {0};
    md_vec_push(&self_only, "self");
    ZFn *info = zig_analyse(d, &self_only, body, init_taken, c->name);
    md_vec_free(&self_only);
    for (size_t i = 0; i < names.count; ++i) zset_add(&info->used, names.items[i]);
    zig_begin(d, info, T_NONE, fails);
    IrStrs ps = {0};
    md_vec_push(&ps, DF(d, "self: *%s", n));
    for (size_t i = 0; i < names.count; ++i) md_vec_push(&ps, DF(d, "%s: %s", names.items[i], ZT(d, order.items[i]->type)));
    DW(d, DF(d, "pub fn init(%s) %s {  // %s:%d", kit_join(d->A, &ps, ", "), fails ? "mdc.Error!void" : "void", d->spec, c->line));
    kw_in(d->w);
    if (c->base) {
        IrFields border = {0};
        dyn_ctor_order(d, c->base->name, &border);
        IrStrs args = {0};
        for (size_t i = 0; i < border.count; ++i) md_vec_push(&args, (const char *)md_map_get(&by_field, border.items[i]->name));
        DW(d, DF(d, "%sself.base.init(%s);", zig_ctor_fails(d, c->base->name) ? "try " : "", kit_join(d->A, &args, ", ")));
        md_vec_free(&border);
        md_vec_free(&args);
    }
    KitRules rules = {0};
    kit_rule_checks(d->A, c, &rules);
    if (!(c->base || c->fields.count || rules.count || info->self_rec->referenced)) DW(d, "_ = self;");
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "self.%s = %s;", ZG(d)->ops.fieldname(d, c->fields.items[i]->name),
                 (const char *)md_map_get(&by_field, c->fields.items[i]->name)));
    for (size_t i = 0; i < rules.count; ++i) {
        const IrField *f = rules.items[i].field;
        const char *kind = rules.items[i].kind;
        const char *v = DF(d, "self.%s", ZG(d)->ops.fieldname(d, f->name));
        const char *cond;
        if (IS(kind, "required")) {
            cond = DF(d, "mdc.strLen(%s) == 0", v);
        } else if (IS(kind, "lo") || IS(kind, "hi")) {
            bool lo = IS(kind, "lo");
            double bound = lo ? f->lo : f->hi;
            bool strict = lo ? f->lo_strict : f->hi_strict;
            const char *op = lo ? (strict ? "<=" : "<") : (strict ? ">=" : ">");
            const char *b = ir_teq(f->type, T_INT) && bound == floor(bound) && isfinite(bound) ? DF(d, "%lld", (long long)bound)
                                                                                               : kit_repr_float(d->A, bound);
            cond = DF(d, "%s %s %s", v, op, b);
        } else {
            IrStrs parts = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&parts, DF(d, "!std.mem.eql(u8, %s, %s)", v, zig_str(d, f->one_of.items[j])));
            cond = kit_join(d->A, &parts, " and ");
            md_vec_free(&parts);
        }
        DW(d, DF(d, "if (%s) try mdc.raise(%s);", cond, zig_str(d, rules.items[i].message)));
    }
    zig_block(d, body);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    md_vec_free(&rules);
    md_map_free(&by_field);
    md_vec_free(&order);
    md_vec_free(&names);
    md_vec_free(&ps);
}

ZF void zig_method(Dyn *d, const IrClass *c, const IrFunc *f, MdMap *taken) {
    const char *n = zig_tname(d, c->name);
    IrStrs params = {0};
    if (!f->static_) md_vec_push(&params, "self");
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&params, f->params.items[i]->name);
    ZFn *info = zig_analyse(d, &params, &f->body, taken, f->static_ ? NULL : c->name);
    md_vec_free(&params);
    zig_begin(d, info, f->ret, f->fails);
    kw_empty(d->w);
    zig_doc(d, f->doc);
    const char *ps = zig_param_list(d, info, &f->params, f->static_ ? NULL : DF(d, "*%s", n));
    DW(d, DF(d, "pub fn %s(%s) %s {  // %s:%d", zig_impl(d, c->name, f), ps, zig_rt(d, f->ret, f->fails), d->spec, f->line));
    kw_in(d->w);
    zig_prologue(d, info, &f->params);
    zig_fn_body(d, &f->body);
    kw_out(d->w);
    DW(d, "}");
}

ZF void zig_cls(Dyn *d, const IrClass *c) {
    Zg *z = ZG(d);
    const char *n = zig_tname(d, c->name);
    z->cls_now = c;
    MdMap *taken = zset_copy(&z->top);
    zig_struct_decls(d, c, taken);
    zig_doc(d, c->doc);
    if (ir_is_interface(c)) {
        DW(d, DF(d, "const %s = extern struct {", n));
        kw_in(d->w);
        DW(d, "obj: mdc.Obj,");
        kw_empty(d->w);
        DW(d, DF(d, "pub const iface = mdc.Iface{ .name = %s };", zig_str(d, c->name)));
        zig_methods_struct(d, c);
        kw_empty(d->w);
        DW(d, DF(d, "pub fn fromObj(o: *mdc.Obj) *%s {", n));
        DW(d, "    return @ptrCast(o);");
        DW(d, "}");
        kw_empty(d->w);
        DW(d, DF(d, "pub fn header(self: *%s) *mdc.Obj {", n));
        DW(d, "    return &self.obj;");
        DW(d, "}");
        ZFuncs fs = {0};
        zig_table_methods(c, &fs);
        for (size_t i = 0; i < fs.count; ++i) zig_dispatcher(d, c, fs.items[i], taken);
        md_vec_free(&fs);
        kw_out(d->w);
        DW(d, "};");
        kw_empty(d->w);
        z->cls_now = NULL;
        return;
    }
    DW(d, DF(d, "const %s = struct {", n));
    kw_in(d->w);
    if (c->base) DW(d, DF(d, "base: %s,", zig_tname(d, c->base->name)));
    else DW(d, "obj: mdc.Obj,");
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "%s: %s,", z->ops.fieldname(d, c->fields.items[i]->name), ZT(d, c->fields.items[i]->type)));
    kw_empty(d->w);
    bool concrete = !c->abstract;
    bool poly = zig_poly(d, c->name);
    if (concrete) zig_descriptor(d, c);
    if (poly) {
        DW(d, DF(d, "pub const iface = mdc.Iface{ .name = %s };", zig_str(d, c->name)));
        zig_methods_struct(d, c);
    }
    if (concrete || poly) kw_empty(d->w);
    if (concrete) zig_new(d, c, taken);
    zig_init(d, c, taken);
    DW(d, DF(d, "pub fn fromObj(o: *mdc.Obj) *%s {", n));
    if (c->base) DW(d, DF(d, "    return @fieldParentPtr(\"base\", %s.fromObj(o));", zig_tname(d, c->base->name)));
    else DW(d, "    return @fieldParentPtr(\"obj\", o);");
    DW(d, "}");
    kw_empty(d->w);
    DW(d, DF(d, "pub fn header(self: *%s) *mdc.Obj {", n));
    DW(d, DF(d, "    return &self.%s;", zig_header_path(d, c->name)));
    DW(d, "}");
    if (poly) {
        ZFuncs fs = {0};
        zig_table_methods(c, &fs);
        for (size_t i = 0; i < fs.count; ++i) zig_dispatcher(d, c, fs.items[i], taken);
        md_vec_free(&fs);
    }
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (!f->abstract && !IS(f->name, "__post_init__")) zig_method(d, c, f, taken);
    }
    if (concrete) {
        IrClassVec ps = {0};
        zig_poly_ancestors(d, c, &ps);
        for (size_t i = 0; i < ps.count; ++i) zig_table(d, c, ps.items[i]);
        md_vec_free(&ps);
        zig_str_fn(d, c);
        if (zig_eq_needed(d, c)) zig_eq_fn(d, c);
    }
    kw_out(d->w);
    DW(d, "};");
    kw_empty(d->w);
    z->cls_now = NULL;
}

ZF bool zig_simple_const(const IrConst *k) {
    return k->value->k == IR_CONST && k->value->cv != CV_NONE &&
           (ir_teq(k->type, T_INT) || ir_teq(k->type, T_FLOAT) || ir_teq(k->type, T_BOOL) || ir_teq(k->type, T_STR));
}

ZF void zig_constants(Dyn *d) {
    Zg *z = ZG(d);
    z->info = zfn_new(d, &z->top);
    md_map_each(&d->m->consts, ce) {
        const IrConst *k = ce->value;
        const char *t = ZT(d, k->type);
        if (zig_simple_const(k)) DW(d, DF(d, "const %s: %s = %s;", z->ops.idn(d, k->name), t, zig_cv(d, k->value, k->type, 0)));
        else DW(d, DF(d, "var %s: %s = undefined;", z->ops.idn(d, k->name), t));
    }
    if (d->m->consts.count) kw_empty(d->w);
}

ZF void zig_main_fn(Dyn *d) {
    Zg *z = ZG(d);
    const IrModule *m = d->m;
    bool later = false;
    md_map_each(&m->consts, ce) if (!zig_simple_const(ce->value)) later = true;
    bool args = ir_uses_builtin(m, "arguments");
    if (args) DW(d, "pub const main = mdc.MainWithArguments(mainBody).main;");
    DW(d, args ? "fn mainBody() void {" : "pub fn main() void {");
    kw_in(d->w);
    DW(d, m->main_fails ? "run() catch mdc.uncaught();" : "run();");
    DW(d, "mdc.flush();");
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
    if (later) {
        DW(d, "fn initConstants() void {");
        kw_in(d->w);
        zig_begin(d, zfn_new(d, &z->top), T_NONE, false);
        md_map_each(&m->consts, ce) {
            const IrConst *k = ce->value;
            if (!zig_simple_const(k)) DW(d, DF(d, "%s = %s;", z->ops.idn(d, k->name), zig_cv(d, k->value, k->type, 0)));
        }
        kw_out(d->w);
        DW(d, "}");
        kw_empty(d->w);
    }
    ZFn *info = zig_analyse(d, NULL, &m->main, &z->top, NULL);
    zig_begin(d, info, T_NONE, m->main_fails);
    DW(d, DF(d, "fn run() %s {", m->main_fails ? "mdc.Error!void" : "void"));
    kw_in(d->w);
    if (later) DW(d, "initConstants();");
    zig_block(d, &m->main);
    kw_out(d->w);
    DW(d, "}");
}

ZF void zig_glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    for (size_t i = 0; i < dests->count; ++i) {
        const char *dst = dests->items[i];
        if (!md_ends_with(dst, ".zig")) continue;
        const char *base = strrchr(dst, '/') ? strrchr(dst, '/') + 1 : dst;
        char *mod = md_strndup(A, base, strlen(base) - 4);
        for (char *p = mod; *p; ++p)
            if (*p == '-' || *p == '.') *p = '_';
        md_vec_push(out, md_format(A, "const %s = @import(\"%s\");", mod, dst));
        for (size_t j = 0; j < funcs->count; ++j) md_vec_push(out, md_format(A, "const %s = %s.%s;", funcs->items[j], mod, funcs->items[j]));
    }
}

ZF const char *zig_module(Dyn *d, const KitPack *pack) {
    Zg *z = ZG(d);
    const IrModule *m = d->m;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "// Build: zig build-exe main.zig -lc -O ReleaseSafe --name %s", m->name));
    DW(d, "const std = @import(\"std\");");
    DW(d, "const mdc = @import(\"mdc.zig\");");
    kw_empty(d->w);
    IrStrs top = {0}, body = {0};
    kit_native_source(d->A, m, pack, d->spec, "//", NULL, false, &top, &body);
    for (size_t i = 0; i < top.count; ++i) DW(d, top.items[i]);
    if (top.count) kw_empty(d->w);
    md_map_each(&m->enums, ee) zig_enum(d, ee->value);
    IrClassVec classes = {0};
    ir_class_order(m, &classes);
    for (size_t i = 0; i < classes.count; ++i) zig_cls(d, classes.items[i]);
    md_vec_free(&classes);
    zig_constants(d);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (!f->native) zig_function(d, f);
    }
    for (size_t i = 0; i < body.count; ++i) DW(d, body.items[i]);
    if (body.count) kw_empty(d->w);
    zig_main_fn(d);
    for (size_t i = 0; i < z->lifted.count; ++i) {
        kw_empty(d->w);
        for (size_t j = 0; j < z->lifted.items[i]->count; ++j) DW(d, z->lifted.items[i]->items[j]);
    }
    md_vec_free(&top);
    md_vec_free(&body);
    return kw_text(d->w);
}

/* ------------------------------------------------------------------------------------------------ setup */

/* The Zig hooks; a pack then replaces its own and calls zig_names(). */
ZF void zig_state(Dyn *d) {
    Zg *z = md_alloc(d->A, sizeof *z);
    memset(z, 0, sizeof *z);
    z->ops = (ZOps){zig_ident, zig_mname, zig_fieldname, zig_zt, zig_e_, zig_const, zig_method_call, zig_builtin,
                    zig_bmethod, zig_binop, zig_compare, zig_listcomp, zig_lambda, zig_conv, zig_guard};
    z->ret_t = T_NONE;
    d->lang = z;
}

/* The free-function and container-level names (the reference's __init__, run with the pack's own hooks). */
ZF void zig_names(Dyn *d) {
    Zg *z = ZG(d);
    const IrModule *m = d->m;
    md_map_each(&m->funcs, fe) {
        const char *n = z->ops.idn(d, fe->key);
        md_map_set(&z->fnames, fe->key, (void *)n);
        zset_add(&z->top, n);
    }
    md_map_each(&m->classes, ce) zset_add(&z->top, zig_tname(d, ce->key));
    md_map_each(&m->enums, ee) zset_add(&z->top, zig_tname(d, ee->key));
    md_map_each(&m->consts, ke) zset_add(&z->top, z->ops.idn(d, ke->key));
    static const char *const extra[] = {"std", "mdc", "main", "run", "initConstants", NULL};
    for (size_t i = 0; extra[i]; ++i) zset_add(&z->top, extra[i]);
}

#endif
