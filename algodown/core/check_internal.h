/* Shared by check.c (driver, declarations, types, analyses), check_stmt.c (bodies and statements) and
 * check_expr.c (expressions and calls): the C port of the reference compiler's core/check.py. */
#ifndef ALGODOWN_CHECK_INTERNAL_H
#define ALGODOWN_CHECK_INTERNAL_H

#include "check.h"
#include "pyast.h"

#include <string.h>

#define STOP_KIND 1          /* the reference's _Stop: abort the current declaration after an error was recorded */

typedef struct {
    const IrType *type;
    const char *kind;        /* local | param | self | error | const */
    IrNode *decl;            /* the VarDecl of a local, NULL for loop variables and parameters */
    bool mut_param;
} VarInfo;

typedef struct Scope Scope;
struct Scope {
    Scope *parent;
    MdMap vars;              /* name -> VarInfo * */
    bool in_loop;
};

typedef MD_VEC(const void *) PtrSet;
typedef MD_VEC(MdMap *) MapVec;

typedef struct {
    Scope *scope;
    MdMap captures;          /* name -> VarInfo * (type and kind) */
    const char *key;
} LambdaFrame;

typedef struct {
    const char *name, *kind;
    IrNode *decl;
    bool in_loop;
    const IrType *type;
    int line;
    const PyNode *node;
} CaptureCheck;

typedef struct {
    const char *key;
    int line;
} KeyLine;

typedef MD_VEC(CaptureCheck) CaptureChecks;

typedef struct Checker {
    MdArena *A;
    MdErrors *errors;
    MdSpec *prog;
    IrModule *m;
    MdMap sections;          /* decl name -> MdCoreSection * */
    IrFunc *fn;
    IrClass *cls;
    MdMap calls;             /* function key -> MdMap * (a set of callee keys) */
    MdMap raises;            /* set */
    int try_depth;
    MD_VEC(MdMap *) narrowed;
    MD_VEC(size_t) english;  /* pairs: [first, past) lines of sections written in English */
    PtrSet handed_over;
    MD_VEC(LambdaFrame *) lambdas;
    CaptureChecks capture_checks;
    MD_VEC(KeyLine) lambda_keys;
    MD_VEC(KeyLine) func_refs;
    PtrSet rebound;
    int first;
    int code_col;            /* -1: None */
    int temps;
    MdCoreSection *testing;  /* the test body being checked, or NULL (testing.h) */
    const char *ran;         /* the variable that counts its checks */
    MdMap cases;             /* set: the functions that hold test bodies -> MdCoreSection * */
} Checker;

const IrType *tensor_annotation(Checker *C, const PyNode *n, int line);
void tensor_signature(Checker *C, IrFunc *f);
const IrType *tensor_result(Checker *C, IrFunc *f, IrList *args, int ln, const PyNode *node);
IrNode *tensor_coerce(Checker *C, IrNode *v, const IrType *type, int ln, const PyNode *node);
IrNode *tensor_call(Checker *C, const char *id, const PyNode *node, Scope *scope, int ln);
IrNode *tensor_as_list(Checker *C, IrNode *v, int ln);
void md_lower_tensors(Checker *C);

PyNode *parse_code(Checker *C, const char *src, int first);

/* errors */
MD_NORETURN void unknown_name(Checker *C, int line, const PyNode *node, const char *id, IrStrs *known);
MD_NORETURN void cerr_code(Checker *C, MdDiagnosticCode code, int line, const char *hint, const PyNode *node,
                           const char *fmt, ...) MD_PRINTF(6, 7);
#define cerr(C, ...) cerr_code((C), MD_DIAG_CHECK, __VA_ARGS__)
void cerr_soft(Checker *C, int line, const char *hint, const PyNode *node, const char *fmt, ...) MD_PRINTF(5, 6);
void cerr_add(Checker *C, int line, const char *hint, const char *fmt, ...) MD_PRINTF(4, 5);
MD_NORETURN void cerr_token(Checker *C, int line, const char *hint, const char *token, const char *fmt, ...)
    MD_PRINTF(5, 6);
const char *did_you_mean(Checker *C, const char *name, const char *const *options, size_t count);
const char *did_you_mean_strs(Checker *C, const char *name, const IrStrs *options);
const char *fmt(Checker *C, const char *format, ...) MD_PRINTF(2, 3);
const char *unparse(Checker *C, const PyNode *node);
bool fullmatch_ident(const char *s, int first_class);   /* 0: [A-Za-z_], 1: [a-z_], 2: [A-Z] */

/* sets of text */
void set_add(MdMap *set, const char *key);
bool set_has(const MdMap *set, const char *key);
bool ptr_has(const PtrSet *set, const void *p);
void ptr_add(PtrSet *set, const void *p);

/* scopes */
Scope *scope_new(Checker *C, Scope *parent, bool loop);
VarInfo *scope_lookup(Scope *s, const char *name);
VarInfo *scope_set(Checker *C, Scope *s, const char *name, const IrType *type, const char *kind, IrNode *decl,
                   bool mut_param);

/* check.c */
const IrType *type_of_src(Checker *C, const char *src, int line, const IrStrs *tparams);
const IrType *type_of(Checker *C, const PyNode *node, int line, const IrStrs *tparams);
void ensure_tuple(Checker *C, size_t n);
const char *func_key(Checker *C, const IrFunc *f);
bool is_place(const IrNode *e);
bool is_const_expr(const IrNode *e);
bool free_in(const IrType *t, const IrStrs *tparams);
const char *a_type(Checker *C, const IrType *t);
const char *none_hint(Checker *C, const PyNode *node);
void self_type_args(Checker *C, IrClass *c, const IrType **out);
const IrType *self_type(Checker *C, IrClass *c);
bool always_returns(const IrList *body);
bool always_exits(const IrList *body);
void base_env(Checker *C, IrClass *c, IrClass *target, const MdMap *env, MdMap *out);
void tparam_env(const IrStrs *tparams, const IrType *const *args, size_t nargs, MdMap *out);

/* check_stmt.c */
void check_body(Checker *C, IrFunc *f, IrClass *c);
void check_main(Checker *C, MdCoreSection *sec);
void check_case(Checker *C, IrFunc *f, MdCoreSection *sec);
void check_captures(Checker *C);
void block(Checker *C, const PyList *nodes, Scope *scope, IrList *out);
IrNode *value_expr(Checker *C, const PyNode *node, Scope *scope, const IrType *expected, int ln);
void mutating_use(Checker *C, IrNode *obj, const PyNode *node);
IrNode *place(Checker *C, const PyNode *node, Scope *scope, int ln);
IrNode *place_name(Checker *C, const char *name, Scope *scope, int ln, const PyNode *node);
IrNode *cond_expr(Checker *C, const PyNode *node, Scope *scope, int ln);
IrNode *unpack(Checker *C, const PyNode *target, IrNode *v, Scope *scope, int ln, const PyNode *n, bool from_place,
               const char *temp);
const char *fresh_temp(Checker *C, Scope *scope);
int line_of(Checker *C, const PyNode *node);

/* check_expr.c */
IrNode *expr(Checker *C, const PyNode *node, Scope *scope, const IrType *expected);
IrNode *expr_at(Checker *C, const PyNode *node, Scope *scope, const IrType *expected, int ln_base);
IrNode *coerce(Checker *C, IrNode *e, const IrType *t, int ln, const PyNode *node);
IrNode *coerce_int(Checker *C, IrNode *e, int ln, const PyNode *node);
bool assignable(Checker *C, const IrType *src, const IrType *dst);
const IrType *join(Checker *C, const IrType *a, const IrType *b, int ln, const PyNode *node);
const IrType *binop_type(Checker *C, const char *op, const IrType *lt, const IrType *rt, int ln, const PyNode *node);
IrNode *field_get(Checker *C, IrNode *obj, const char *name, int ln, const PyNode *node);
void field_mutated(Checker *C, IrNode *fg);
void edge(Checker *C, const char *callee);
const char *cur_key(Checker *C);
void set_elem_check(Checker *C, const IrType *t, int line, const PyNode *node);
IrNode *lambda_expr(Checker *C, const PyNode *node, Scope *scope, int ln, const IrType *expected,
                    const IrStrs *free_);
IrNode *store_value(Checker *C, const PyNode *src, IrNode *v, const IrType *t, int ln);
void printable(Checker *C, const IrType *t, int ln, const PyNode *node);

/* the reference's narrowing helpers */
void narrowing(IrNode *cond, MdMap *then_names, MdMap *else_names);

#endif
