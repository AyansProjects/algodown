/* The typed program every generator reads: a C port of the reference compiler's core/typesys.py and core/ir.py.
 * The checker (check.c) builds it from a spec's sections and ```algodown blocks; each language's generator prints it.
 *
 * Field names follow the reference so generators ported from Python read the same (`e.left` is e->left). Where a
 * Python name is used for two things, the C name says which: IrNode.k is the node's class, IrNode.kind the
 * reference's `kind` field (Name.kind, ForEach.kind); an IfExp's branches are then_x and else_x; a Lambda's body
 * expression is lbody; CallValue's function expression is callee. */
#ifndef ALGODOWN_IR_H
#define ALGODOWN_IR_H

#include "util.h"

/* ------------------------------------------------------------------------------------------------ types */

typedef enum { TY_PRIM, TY_LIST, TY_DICT, TY_SET, TY_OPT, TY_NAMED, TY_VAR, TY_FUNC, TY_ERROR } IrTypeKind;

typedef struct IrType IrType;
struct IrType {
    IrTypeKind kind;
    const char *name;            /* prim: int, float, bool, str, None or ?; named: the class or enum; var */
    const IrType *elem;          /* list and set: the item; opt: the inner type; dict: the key; func: the result */
    const IrType *value;         /* dict: the value */
    const IrType *const *args;   /* named: type arguments; func: parameter types */
    size_t nargs;
    const char *text;            /* str(t): `list[int]`, `Shape | None` */
    const char *key;             /* a unique spelling: two types are equal when their keys are */
};

typedef MD_VEC(const IrType *) IrTypes;
typedef MD_VEC(const char *) IrStrs;

/* Types are made once and shared (interned): use ir_teq to compare. */
const IrType *ir_prim(const char *name);
const IrType *ir_list_t(const IrType *elem);
const IrType *ir_set_t(const IrType *elem);
const IrType *ir_dict_t(const IrType *key, const IrType *value);
const IrType *ir_opt_t(const IrType *inner);
const IrType *ir_tensor(const IrType *first, const IrType *second);
bool ir_is_tensor(const IrType *t);
const IrType *ir_named(const char *name, const IrType *const *args, size_t nargs);
const IrType *ir_var_t(const char *name);
const IrType *ir_func_t(const IrType *const *params, size_t nparams, const IrType *ret);
const IrType *ir_error_t(void);
extern const IrType *T_INT, *T_FLOAT, *T_BOOL, *T_STR, *T_NONE, *T_UNKNOWN, *T_ERROR;
void ir_types_init(void);

bool ir_teq(const IrType *a, const IrType *b);
#define TUPLE_MIN 2
#define TUPLE_MAX 6
#define FUNC_MAX_PARAMS 6
const IrType *ir_tuple_t(const IrType *const *elems, size_t n);
bool ir_is_tuple(const IrType *t);
bool ir_is_tuple_name(const char *name);
bool ir_is_numeric(const IrType *t);
bool ir_is_collection(const IrType *t);
bool ir_has_func(const IrType *t);
bool ir_has_unknown(const IrType *t);
/* substitute(t, env): env maps type parameter names to types (MdMap of const IrType *). */
const IrType *ir_substitute(const IrType *t, const MdMap *env);
/* type_vars(t) into out (a set: MdMap with NULL values). */
void ir_type_vars(const IrType *t, MdMap *out);
/* Unifier.unify. */
bool ir_unify(MdMap *env, const IrType *pattern, const IrType *actual);

/* ------------------------------------------------------------------------------------------------ nodes */

typedef enum {
    /* statements */
    IR_VARDECL, IR_ASSIGN, IR_AUGASSIGN, IR_UNPACK, IR_EXPRSTMT, IR_IF, IR_WHILE, IR_FORRANGE, IR_FOREACH,
    IR_BREAK, IR_CONTINUE, IR_RETURN, IR_ASSERT, IR_RAISE, IR_TRY, IR_MATCH,
    /* expressions */
    IR_CONST, IR_NAME, IR_FIELDGET, IR_ENUMMEMBER, IR_NEW, IR_CALL, IR_METHODCALL, IR_STATICCALL, IR_SUPERCALL,
    IR_BUILTIN, IR_BUILTINMETHOD, IR_BINOP, IR_COMPARE, IR_BOOLOP, IR_NOT, IR_NEG, IR_IFEXP, IR_INDEX, IR_SLICE,
    IR_LISTLIT, IR_SETLIT, IR_DICTLIT, IR_FSTRING, IR_ISNONE, IR_UNWRAP, IR_UPCAST, IR_LISTCOMP, IR_LAMBDA,
    IR_CALLVALUE, IR_ERRORMESSAGE, IR_COPYOF,
    /* written by a generator: code already in the target language (dynamic.py's Raw) */
    IR_RAW,
    IR_KIND_COUNT
} IrKind;

#define IR_IS_STMT(n) ((n)->k <= IR_MATCH)

typedef struct IrNode IrNode;
typedef MD_VEC(IrNode *) IrList;

typedef enum { CV_NONE, CV_BOOL, CV_INT, CV_FLOAT, CV_STR } IrConstKind;

typedef struct {
    const char *name;
    const IrType *type;
    bool mut;
    int line;
    IrNode *default_;            /* a constant; calls that leave the argument out get it filled in */
    /* checker input: the default's source, before it is checked */
    const struct PyNode *default_src;
    int default_first;
} IrParam;
typedef MD_VEC(IrParam *) IrParams;

typedef struct { const char *name; IrList *body; } IrCase;   /* name NULL: `case _` */
typedef MD_VEC(IrCase) IrCases;
typedef struct { const char *how, *name; } IrKw;            /* how: pos | kw | default */
typedef MD_VEC(IrKw) IrKws;
typedef struct { const char *name; const IrType *type; const char *kind; } IrCapture;
typedef MD_VEC(IrCapture) IrCaptures;
/* An f-string part: text, or an expression with its format spec. */
typedef struct { const char *text; IrNode *expr; const char *spec; } IrPart;
typedef MD_VEC(IrPart) IrParts;
typedef MD_VEC(size_t) IrIndexes;

struct IrNode {
    IrKind k;
    int line;
    const IrType *ty;            /* expressions */

    /* Const */
    IrConstKind cv;
    bool b;
    int64_t i;
    double f;
    const char *s;

    /* names: VarDecl.name, FieldGet.name, Builtin.name, BuiltinMethod.name, Name.id, ForRange.var, Try.var,
     * ErrorMessage.var, ListComp.var */
    const char *name;
    const char *id;
    const char *var;
    const char *kind;            /* Name.kind: local | param | const | self; ForEach.kind: list | str | keys | values | items */
    const char *op;              /* AugAssign, BinOp, Compare, BoolOp, BuiltinMethod (set operators) */
    const char *owner;           /* FieldGet: the class that declares the field */
    const char *enum_;           /* EnumMember, Match */
    const char *member;
    const char *cls;             /* New, MethodCall, StaticCall */
    const char *func;            /* Call */
    const char *method;          /* MethodCall, StaticCall, SuperCall */
    const char *decl_owner;
    const char *base;            /* SuperCall */
    const char *recv;            /* BuiltinMethod, Index, Slice: str | list | dict | set */
    const char *ref;             /* Lambda */
    const char *code;            /* Raw */
    int prec;                    /* Raw */

    const IrType *vtype;         /* VarDecl.type */
    const IrType *var_type;      /* ListComp */
    bool mutable_, mut_param, fails, mutates, negate, has_step_const;
    int64_t step_const;

    IrNode *value, *target, *expr, *cond, *start, *stop, *step, *iter, *msg, *subject;
    IrNode *obj, *left, *right, *operand, *index, *lo, *hi, *elem, *lbody, *callee, *then_x, *else_x;

    IrList then, orelse, body, handler, lowered, args, values, elems, keys;
    IrStrs names, vars, unpack;
    IrTypes var_types, targs;
    IrCases cases;
    IrKws kw;
    IrIndexes mut_args;
    IrParams params;
    IrCaptures captures;
    IrParts parts;

    /* checker-private */
    void *decl;                  /* Name: the VarDecl of a local (NULL for loop variables) */
    bool has_decl;
};

/* ------------------------------------------------------------------------------------------------ declarations */

typedef struct {
    const char *name;
    const IrType *type;
    IrNode *default_;
    bool has_lo, has_hi;
    double lo, hi;
    bool lo_strict, hi_strict;
    IrStrs one_of;
    bool required;
    int line;
    const struct PyNode *default_src;    /* checker input */
} IrField;
typedef MD_VEC(IrField *) IrFields;

bool ir_field_private(const IrField *f);
bool ir_field_has_rule(const IrField *f);

typedef struct IrFunc IrFunc;
typedef struct {
    const char *name;
    const char *lower, *upper;  /* inclusive binary64 limits written as decimal literals */
} IrMathKernel;
struct IrFunc {
    const char *name;
    IrParams params;
    const IrType *ret;
    IrStrs tparams;
    IrList body;
    bool abstract;               /* no body: an abstract or interface method (or a native function) */
    int line;
    const char *owner;           /* class name for methods */
    bool static_, mutates_self, fails, overrides;
    const char *doc;
    MdMap reassigned;            /* parameters given a new value in the body */
    const char *native;          /* the ## Native: section that implements it */
    const char *library;         /* the standard library module it came from */
    const IrMathKernel *kernel;  /* optional bounded native path for an elementary routine */
    /* checker input and bookkeeping */
    const struct PyNode *src;
    const void *src_body;        /* the body's statements (a PyList), docstring removed */
    int src_first;
    bool calls_super;
    bool host_only;              /* runs in the CPU program on shader targets */
    MdMap self_calls;            /* "Owner.method" -> owner */
};

bool ir_func_private(const IrFunc *f);

typedef struct IrClass IrClass;
struct IrClass {
    const char *kind;            /* class | record | interface */
    const char *name;
    IrStrs tparams;
    const IrType *base;
    IrTypes interfaces;
    IrFields fields;
    MdMap methods;               /* name -> IrFunc * */
    bool abstract;
    int line;
    const char *doc;
    IrStrs subclasses;
    IrFunc *post_init;
    bool ctor_fails;
    bool is_tuple;
    const char *extends_, *implements_;   /* checker input */
};

bool ir_is_record(const IrClass *c);
bool ir_is_interface(const IrClass *c);

typedef struct { const char *name; int64_t value; } IrMember;
typedef struct {
    const char *name;
    MD_VEC(IrMember) members;
    int line;
    const char *doc;
} IrEnum;

typedef struct {
    const char *name;
    const IrType *type;
    IrNode *value;
    int line;
} IrConst;

typedef struct { int line; const char *text; } IrLineText;
typedef MD_VEC(IrLineText) IrLineTexts;
typedef struct {
    const char *name;
    int line;
    IrStrs funcs;
    MdMap code;                  /* target -> IrLineTexts * (line, source) */
    MdMap files;                 /* target -> IrLineTexts * (line, path relative to the spec) */
    const char *doc;
} IrNative;

/* A data pipeline is a sequence of typed operations in document order.
 * Only literal and column leaves carry a value. No source text is evaluated. */
typedef struct IrDataExpr {
    const char *op, *type, *value;
    struct IrDataExpr *args[3];
} IrDataExpr;

typedef struct IrDataStep {
    size_t line;
    const char *op, *name;
    IrDataExpr *expr;
    struct IrDataStep *next;
} IrDataStep;

typedef struct IrData {
    const char *name, *source;
    size_t line, source_line;
    IrDataStep *steps;
    struct IrData *next;
} IrData;

typedef struct IrModule {
    const char *name;
    bool fast;
    MdMap classes;               /* name -> IrClass *, in declaration order */
    MdMap enums;                 /* name -> IrEnum * */
    MdMap funcs;                 /* name -> IrFunc * */
    MdMap consts;                /* name -> IrConst * */
    MdMap natives;               /* name -> IrNative * */
    IrList main;
    bool has_main;
    bool main_fails;
    int main_line;
    const char *doc;
    IrData *data;
} IrModule;

/* Module helpers (ir.py's Module methods). Lists are allocated in `arena`. */
typedef MD_VEC(IrClass *) IrClassVec;
void ir_class_order(const IrModule *m, IrClassVec *out);
void ir_ancestors(const IrModule *m, const char *name, IrStrs *out);
bool ir_is_subtype(const IrModule *m, const char *sub, const char *sup);
void ir_all_fields(const IrModule *m, const char *name, IrFields *out);
/* find_method: the class that declares it and the method, or false. */
bool ir_find_method(const IrModule *m, const char *cls, const char *name, IrClass **owner, IrFunc **method);
bool ir_is_polymorphic(const IrModule *m, const char *name);
IrClass *ir_class(const IrModule *m, const char *name);
IrFunc *ir_method(const IrClass *c, const char *name);

/* Every node under `nodes`, depth first (check.walk); appended to out. */
void ir_walk(IrNode *const *nodes, size_t count, IrList *out);
void ir_walk_module(const IrModule *m, IrList *out);
/* Whether any function, method, constant or `## Main` calls the built-in `name` (read_line, arguments, ...). */
bool ir_uses_builtin(const IrModule *m, const char *name);
/* A node's child nodes in the order of the reference's dataclass fields (what a walk over
 * dataclasses.fields(n) meets): Match case bodies and f-string expressions included. Appended to out. */
void ir_children(const IrNode *n, IrList *out);

/* Node construction, in an arena the checker owns. */
IrNode *ir_node(MdArena *arena, IrKind k, int line, const IrType *ty);
IrNode *ir_const_int(MdArena *arena, int line, int64_t v);
IrNode *ir_const_float(MdArena *arena, int line, double v);
IrNode *ir_const_bool(MdArena *arena, int line, bool v);
IrNode *ir_const_str(MdArena *arena, int line, const char *v);
IrNode *ir_const_none(MdArena *arena, int line, const IrType *ty);
/* copy.deepcopy of an expression (defaults filled into calls). */
IrNode *ir_clone(MdArena *arena, const IrNode *n);

/* A readable dump of the module, for comparing the checker against the reference. */
char *ir_dump(MdArena *arena, const IrModule *m);

#endif
