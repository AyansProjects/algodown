/* A base for the code generators of dynamically typed languages (Ruby, PHP, Lua, Perl, PowerShell, Julia, R,
 * MATLAB, GDScript, ...): the reference compiler's core/dynamic.py. The walk over the typed IR, operator
 * precedence, and the lowerings every one of them needs.
 *
 * A pack fills a Dyn: dyn_init() sets every hook in `ops` to the base version (dyn_base_*), and the pack then
 * replaces the hooks whose syntax differs. A replaced hook calls dyn_base_<hook> where the reference calls
 * super(). Everything the reference reads through `self.` goes through d->ops, so a pack's hook is used by the
 * base walk too.
 *
 * Values: `int` and `float` are the language's own numbers, strings its strings, lists, dicts and sets reference
 * containers, objects references, `None` the language's null. The semantics that differ from Python (index
 * checks, floor division, number formatting, ...) live in the pack's runtime library, called through rt(). */
#ifndef ALGODOWN_DYNAMIC_H
#define ALGODOWN_DYNAMIC_H

#include "backend.h"

/* An expression's code and precedence (the reference's (str, prec) pairs). */
typedef struct {
    const char *s;
    int p;
} DEx;

typedef struct Dyn Dyn;

/* rules(): a field rule as (field, the condition that breaks it, message), in target syntax. */
typedef struct {
    IrField *field;
    const char *cond, *msg;
} DynRule;
typedef MD_VEC(DynRule) DynRules;

typedef struct {
    /* names */
    const char *(*ident)(Dyn *d, const char *name);
    const char *(*var)(Dyn *d, const char *name);
    bool (*clash_with_methods)(Dyn *d);
    const char *(*fname)(Dyn *d, const char *name);
    const char *(*mname)(Dyn *d, const char *name);
    const char *(*fresh)(Dyn *d, const char *base);
    bool (*deep)(Dyn *d, const IrType *t);
    void (*rules)(Dyn *d, const IrClass *c, DynRules *out);
    const char *(*self_ref_code)(Dyn *d);
    /* literals */
    const char *(*lit_int)(Dyn *d, int64_t v);
    const char *(*lit_float)(Dyn *d, double v);
    const char *(*lit_str)(Dyn *d, const char *s);
    const char *(*op_eq)(Dyn *d, const IrType *t);
    const char *(*op_ne)(Dyn *d, const IrType *t);
    /* code for calls */
    const char *(*rt)(Dyn *d, const char *fn, const IrStrs *args);
    const char *(*call)(Dyn *d, const char *fn, const IrStrs *args);
    const char *(*field)(Dyn *d, const char *obj, const char *name);
    const char *(*mcall)(Dyn *d, const char *obj, const char *meth, const IrStrs *args);
    const char *(*new_)(Dyn *d, const char *cls, const IrStrs *args);
    const char *(*static_call)(Dyn *d, const char *cls, const char *meth, const IrStrs *args);
    const char *(*enum_member)(Dyn *d, const char *enum_, const char *member);
    const char *(*const_ref)(Dyn *d, const char *name);
    /* statements */
    void (*block)(Dyn *d, const IrList *stmts);
    void (*line)(Dyn *d, const char *code);
    void (*stmt)(Dyn *d, const IrNode *s);
    const char *(*expr_stmt)(Dyn *d, const IrNode *x);
    const char *(*decl)(Dyn *d, const char *name, const char *value, const IrNode *s);
    void (*assign)(Dyn *d, const IrNode *target, const IrNode *value);
    const char *(*dict_set)(Dyn *d, const char *dict, const char *key, const char *value);
    const char *(*list_set)(Dyn *d, const char *xs, const char *i, const char *value);
    void (*aug_assign)(Dyn *d, const IrNode *s);
    void (*if_chain)(Dyn *d, const IrNode *s);
    void (*if_then)(Dyn *d, const char *cond, const char *action);
    void (*loop)(Dyn *d, const char *head, const IrList *body, const IrNode *s);
    void (*loop_body)(Dyn *d, const IrList *body, const IrNode *s);
    void (*close)(Dyn *d);
    void (*try_)(Dyn *d, const IrNode *s);
    const char *(*if_open)(Dyn *d, const char *cond);
    const char *(*elif_open)(Dyn *d, const char *cond);
    const char *(*else_open)(Dyn *d);
    const char *(*while_open)(Dyn *d, const char *cond);
    const char *(*for_range_open)(Dyn *d, const IrNode *s);
    const char *(*foreach_open)(Dyn *d, const IrNode *s);
    const char *(*break_)(Dyn *d);
    const char *(*continue_)(Dyn *d);
    const char *(*return_)(Dyn *d, const char *value);   /* value NULL: a bare return */
    const char *(*raise_)(Dyn *d, const char *msg);
    /* expressions */
    const char *(*e)(Dyn *d, const IrNode *x, int prec);
    const char *(*concat)(Dyn *d, const char *a, const char *b);
    DEx (*binop)(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty);
    DEx (*fpow)(Dyn *d, const char *a, const char *b);
    DEx (*compare)(Dyn *d, const IrNode *x);
    DEx (*cmp_op)(Dyn *d, const char *op, const IrNode *left, const IrNode *right);
    const char *(*has_key)(Dyn *d, const char *dict, const char *key);
    const char *(*set_has)(Dyn *d, const char *set, const char *x);
    DEx (*e_)(Dyn *d, const IrNode *x);
    DEx (*method_call)(Dyn *d, const IrNode *x);
    bool (*operator_methods)(Dyn *d);
    const char *(*is_none)(Dyn *d, const char *v, bool negate);
    const char *(*ifexp)(Dyn *d, const char *c, const char *a, const char *b);
    const char *(*dict_get)(Dyn *d, const char *dict, const char *key);
    const char *(*list_get)(Dyn *d, const char *xs, const char *i);
    const char *(*list_extend)(Dyn *d, const char *xs, const char *ys);
    const char *(*list_lit)(Dyn *d, const IrStrs *elems, const IrType *ty);
    const char *(*set_lit)(Dyn *d, const IrStrs *elems, const IrType *ty);
    const char *(*dict_lit)(Dyn *d, const IrStrs *keys, const IrStrs *values, const IrType *ty);
    const char *(*error_message)(Dyn *d, const char *v);
    const char *(*func_ref)(Dyn *d, const char *name, const IrNode *x);
    /* x is NULL for the lambdas of a lowered list comprehension */
    const char *(*lambda_)(Dyn *d, const IrStrs *params, const char *body, const IrNode *x);
    const char *(*call_value)(Dyn *d, const char *f, const IrStrs *args);
    const char *(*super_call)(Dyn *d, const IrNode *x);
    const char *(*listcomp)(Dyn *d, const IrNode *x);
    const char *(*comp_source)(Dyn *d, const IrNode *x);
    /* f-strings, printing */
    const char *(*fstring)(Dyn *d, const IrNode *x);
    const char *(*fmt)(Dyn *d, const IrNode *ex, const char *spec);
    const char *(*to_str)(Dyn *d, const IrNode *ex);
    /* built-in functions and methods */
    DEx (*builtin)(Dyn *d, const IrNode *x);
    const char *(*to_float)(Dyn *d, const char *v);
    const char *(*length)(Dyn *d, const char *v, const char *kind);
    const char *(*print_)(Dyn *d, const IrNode *x);
    DEx (*bmethod)(Dyn *d, const IrNode *x);
} DynOps;

struct Dyn {
    MdArena *A;
    const IrModule *m;
    const char *spec;
    KWriter *w;
    KitOrder order;              /* set by a pack that calls kit_order() in its setup */
    int tmp;
    MdMap func_names;            /* name -> const char * */
    DynOps ops;
    BkFail *fail;
    void *lang;                  /* the pack's own state */
    /* the reference's class attributes */
    const char *indent_unit, *comment, *stmt_end;
    bool source_comments;
    const char *const *reserved; /* NULL-terminated */
    const char *self_ref;
    const char *TRUE_, *FALSE_, *NONE_LIT, *AND, *OR, *NOT;
    const char *op_plus, *op_minus, *op_times;   /* native_ops */
    bool NEG_FLOAT_BY_MULTIPLY, FOLD_FLOAT_CONSTANTS;
    /* A line the next loop body starts with: for_range_open sets it when the loop counts in a hidden variable, to
     * copy that into the loop variable (kit_range_hidden). */
    const char *loop_first;
};

/* Sets the base hooks and class attributes; a pack sets its own after. */
void dyn_init(Dyn *d, MdArena *arena, const IrModule *m, const char *spec, BkFail *fail);
/* The free-function names (renamed where they clash with a method or a reserved word): call once the pack's hooks
 * and attributes are set (the reference's __init__ does this last). */
void dyn_func_names(Dyn *d);

/* Writes d->loop_first, if set, and clears it: a pack's own loop body calls this first. */
void dyn_loop_first(Dyn *d);

/* Shorthand for building code. */
#define DF(d, ...) md_format((d)->A, __VA_ARGS__)
/* A NULL-terminated array of strings as an IrStrs. */
IrStrs dyn_strs(const char *const *items);
#define DSTRS(...) dyn_strs((const char *const[]){__VA_ARGS__, NULL})
/* self.rt("fn", a, b): RT(d, "fn", a, b); RT0(d, "fn") with no arguments. */
const char *dyn_rt_list(Dyn *d, const char *fn, const char *const *args);
#define RT(d, fn, ...) dyn_rt_list((d), (fn), (const char *const[]){__VA_ARGS__, NULL})
#define RT0(d, fn) dyn_rt_list((d), (fn), (const char *const[]){NULL})
/* self.e(x, prec) and self.e(x). */
#define DE(d, x, prec) ((d)->ops.e((d), (x), (prec)))
#define D0(d, x) ((d)->ops.e((d), (x), 0))
/* [e(a) for a in xs] */
IrStrs dyn_exprs(Dyn *d, const IrList *xs);
/* The writer: w(code), with w.indent(). */
#define DW(d, code) kw_put((d)->w, (code))

/* Raw: code already written in the target language, as an expression node. */
IrNode *dyn_raw(Dyn *d, const IrType *ty, int line, const char *code, int prec);
/* json.dumps(s, ensure_ascii=False) */
const char *dyn_json_str(MdArena *arena, const char *s);
/* ctor_order(cname), new_args(x), is_record(t), has_str(cname), bound(f, value) */
void dyn_ctor_order(Dyn *d, const char *cname, IrFields *out);
void dyn_new_args(Dyn *d, const IrNode *x, IrList *out);
bool dyn_is_record(Dyn *d, const IrType *t);
bool dyn_has_str(Dyn *d, const char *cname);
const char *dyn_bound(Dyn *d, const IrField *f, double value);
/* OPERATOR_METHODS.get(name) */
const char *dyn_operator_method(const char *name);
/* MATH: the maths functions called through rt() under their own names */
bool dyn_is_math(const char *name);
bool dyn_reserved(const Dyn *d, const char *name);
/* Whether name is a function of the document that the C library also has (for the C, C++, Objective-C and Swift packs). */
bool dyn_c_library_name(const Dyn *d, const char *name);
/* Whether name is a function of the document (not a native one) and in names. */
bool dyn_hides_function(const Dyn *d, const char *name, const char *const *names);
/* Whether name is in names, the target's types that generated code uses, and is a variable or a function here: a class,
 * enum or constant of the document keeps its name. */
bool dyn_hides_type(const Dyn *d, const char *name, const char *const *names);

/* The base hooks, for packs that extend them (the reference's super() calls). */
const char *dyn_base_ident(Dyn *d, const char *name);
const char *dyn_base_var(Dyn *d, const char *name);
bool dyn_base_clash_with_methods(Dyn *d);
const char *dyn_base_fname(Dyn *d, const char *name);
const char *dyn_base_mname(Dyn *d, const char *name);
const char *dyn_base_fresh(Dyn *d, const char *base);
bool dyn_base_deep(Dyn *d, const IrType *t);
void dyn_base_rules(Dyn *d, const IrClass *c, DynRules *out);
const char *dyn_base_self_ref_code(Dyn *d);
const char *dyn_base_lit_int(Dyn *d, int64_t v);
const char *dyn_base_lit_float(Dyn *d, double v);
const char *dyn_base_lit_str(Dyn *d, const char *s);
const char *dyn_base_op_eq(Dyn *d, const IrType *t);
const char *dyn_base_op_ne(Dyn *d, const IrType *t);
const char *dyn_base_rt(Dyn *d, const char *fn, const IrStrs *args);
const char *dyn_base_call(Dyn *d, const char *fn, const IrStrs *args);
const char *dyn_base_field(Dyn *d, const char *obj, const char *name);
const char *dyn_base_mcall(Dyn *d, const char *obj, const char *meth, const IrStrs *args);
const char *dyn_base_new_(Dyn *d, const char *cls, const IrStrs *args);
const char *dyn_base_static_call(Dyn *d, const char *cls, const char *meth, const IrStrs *args);
const char *dyn_base_enum_member(Dyn *d, const char *enum_, const char *member);
const char *dyn_base_const_ref(Dyn *d, const char *name);
void dyn_base_block(Dyn *d, const IrList *stmts);
void dyn_base_line(Dyn *d, const char *code);
void dyn_base_stmt(Dyn *d, const IrNode *s);
const char *dyn_base_expr_stmt(Dyn *d, const IrNode *x);
const char *dyn_base_decl(Dyn *d, const char *name, const char *value, const IrNode *s);
void dyn_base_assign(Dyn *d, const IrNode *target, const IrNode *value);
const char *dyn_base_dict_set(Dyn *d, const char *dict, const char *key, const char *value);
const char *dyn_base_list_set(Dyn *d, const char *xs, const char *i, const char *value);
void dyn_base_aug_assign(Dyn *d, const IrNode *s);
void dyn_base_if_chain(Dyn *d, const IrNode *s);
void dyn_base_if_then(Dyn *d, const char *cond, const char *action);
void dyn_base_loop(Dyn *d, const char *head, const IrList *body, const IrNode *s);
void dyn_base_loop_body(Dyn *d, const IrList *body, const IrNode *s);
void dyn_base_close(Dyn *d);
void dyn_base_try_(Dyn *d, const IrNode *s);
const char *dyn_base_if_open(Dyn *d, const char *cond);
const char *dyn_base_elif_open(Dyn *d, const char *cond);
const char *dyn_base_else_open(Dyn *d);
const char *dyn_base_while_open(Dyn *d, const char *cond);
const char *dyn_base_for_range_open(Dyn *d, const IrNode *s);
const char *dyn_base_foreach_open(Dyn *d, const IrNode *s);
const char *dyn_base_break_(Dyn *d);
const char *dyn_base_continue_(Dyn *d);
const char *dyn_base_return_(Dyn *d, const char *value);
const char *dyn_base_raise_(Dyn *d, const char *msg);
const char *dyn_base_e(Dyn *d, const IrNode *x, int prec);
const char *dyn_base_concat(Dyn *d, const char *a, const char *b);
DEx dyn_base_binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty);
DEx dyn_base_fpow(Dyn *d, const char *a, const char *b);
DEx dyn_base_compare(Dyn *d, const IrNode *x);
DEx dyn_base_cmp_op(Dyn *d, const char *op, const IrNode *left, const IrNode *right);
const char *dyn_base_has_key(Dyn *d, const char *dict, const char *key);
const char *dyn_base_set_has(Dyn *d, const char *set, const char *x);
DEx dyn_base_e_(Dyn *d, const IrNode *x);
DEx dyn_base_method_call(Dyn *d, const IrNode *x);
bool dyn_base_operator_methods(Dyn *d);
const char *dyn_base_is_none(Dyn *d, const char *v, bool negate);
const char *dyn_base_ifexp(Dyn *d, const char *c, const char *a, const char *b);
const char *dyn_base_dict_get(Dyn *d, const char *dict, const char *key);
const char *dyn_base_list_get(Dyn *d, const char *xs, const char *i);
const char *dyn_base_list_extend(Dyn *d, const char *xs, const char *ys);
const char *dyn_base_list_lit(Dyn *d, const IrStrs *elems, const IrType *ty);
const char *dyn_base_set_lit(Dyn *d, const IrStrs *elems, const IrType *ty);
const char *dyn_base_dict_lit(Dyn *d, const IrStrs *keys, const IrStrs *values, const IrType *ty);
const char *dyn_base_error_message(Dyn *d, const char *v);
const char *dyn_base_func_ref(Dyn *d, const char *name, const IrNode *x);
const char *dyn_base_lambda_(Dyn *d, const IrStrs *params, const char *body, const IrNode *x);
const char *dyn_base_call_value(Dyn *d, const char *f, const IrStrs *args);
const char *dyn_base_super_call(Dyn *d, const IrNode *x);
const char *dyn_base_listcomp(Dyn *d, const IrNode *x);
const char *dyn_base_comp_source(Dyn *d, const IrNode *x);
const char *dyn_base_fstring(Dyn *d, const IrNode *x);
const char *dyn_base_fmt(Dyn *d, const IrNode *ex, const char *spec);
const char *dyn_base_to_str(Dyn *d, const IrNode *ex);
DEx dyn_base_builtin(Dyn *d, const IrNode *x);
const char *dyn_base_to_float(Dyn *d, const char *v);
/* v unchanged if it is a bare name or number, else in parentheses: for a prefix cast or a postfix call on v */
const char *dyn_wrap(Dyn *d, const char *v);
const char *dyn_base_length(Dyn *d, const char *v, const char *kind);
const char *dyn_base_print_(Dyn *d, const IrNode *x);
DEx dyn_base_bmethod(Dyn *d, const IrNode *x);

/* Helpers the packs share. */
/* Writes doc_comment(text, style) when text is not empty. */
void dyn_doc(Dyn *d, const char *text, const char *style);
/* ", ".join(self.var(p.name) for p in f.params) */
const char *dyn_params(Dyn *d, const IrFunc *f);
/* self.rt(name, e(o), *args) */
const char *dyn_rt_obj(Dyn *d, const char *name, const IrNode *o, const IrStrs *args);
/* The lines of native_code(m, pack, comment)[1]. */
void dyn_native_body(Dyn *d, const KitPack *pack, const char *comment);
/* A pack's setup: dyn_init, the pack's hooks and state (allocated in the arena), then dyn_func_names. */
typedef void (*DynSetup)(Dyn *d, MdArena *arena, const IrModule *m, const char *spec, BkFail *fail);
/* files(): calls write(d, out) inside bk_emit with a fresh arena. */
bool dyn_emit(const IrModule *m, const char *spec, const MdFiles *out, DynSetup setup,
              void (*write)(Dyn *d, const MdFiles *out));
/* native_sig(f): sig(d, f) with a set-up Dyn, as a malloc'd string. */
char *dyn_native_sig(const IrModule *m, const IrFunc *f, DynSetup setup, const char *(*sig)(Dyn *d, const IrFunc *f));
/* Writes `path` from the pack's embedded runtime files. */
void dyn_runtime_file(const MdFiles *out, const BkRuntimeFile *files, size_t count, const char *path);

/* A hook the base leaves to the pack (the reference raises NotImplementedError). */
MD_NORETURN void dyn_unimplemented(Dyn *d, const char *what);

#endif
