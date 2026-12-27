/* Derived from CPython, Copyright (c) 2001 Python Software Foundation; All Rights Reserved. Python Software
 * Foundation License Version 2: see THIRD_PARTY_NOTICES.md at the repository root, which also summarises the
 * changes made. */
/* Python's abstract syntax tree, as the `ast` module defines it (Python 3.13), for the code in ```algodown blocks.
 * Field names follow `ast` so code ported from the reference compiler reads the same: `n.left` is n->left.
 * Positions are CPython's: 1-based lines, 0-based UTF-8 byte columns, the end exclusive. */
#ifndef ALGODOWN_PYAST_H
#define ALGODOWN_PYAST_H

#include "errors.h"

typedef enum {
    /* mod */
    PY_Module,
    /* stmt */
    PY_FunctionDef, PY_AsyncFunctionDef, PY_ClassDef, PY_Return, PY_Delete, PY_Assign, PY_TypeAlias, PY_AugAssign,
    PY_AnnAssign, PY_For, PY_AsyncFor, PY_While, PY_If, PY_With, PY_AsyncWith, PY_Match, PY_Raise, PY_Try,
    PY_TryStar, PY_Assert, PY_Import, PY_ImportFrom, PY_Global, PY_Nonlocal, PY_Expr, PY_Pass, PY_Break,
    PY_Continue,
    /* expr */
    PY_BoolOp, PY_NamedExpr, PY_BinOp, PY_UnaryOp, PY_Lambda, PY_IfExp, PY_Dict, PY_Set, PY_ListComp, PY_SetComp,
    PY_DictComp, PY_GeneratorExp, PY_Await, PY_Yield, PY_YieldFrom, PY_Compare, PY_Call, PY_FormattedValue,
    PY_JoinedStr, PY_Constant, PY_Attribute, PY_Subscript, PY_Starred, PY_Name, PY_List, PY_Tuple, PY_Slice,
    /* other */
    PY_comprehension, PY_ExceptHandler, PY_arguments, PY_arg, PY_keyword, PY_alias, PY_withitem, PY_match_case,
    PY_MatchValue, PY_MatchSingleton, PY_MatchSequence, PY_MatchMapping, PY_MatchClass, PY_MatchStar, PY_MatchAs,
    PY_MatchOr, PY_TypeVar, PY_ParamSpec, PY_TypeVarTuple,
    PY_KIND_COUNT
} PyKind;

/* operator, boolop, unaryop and cmpop, by their `ast` class names. */
typedef enum {
    PY_Add, PY_Sub, PY_Mult, PY_MatMult, PY_Div, PY_Mod, PY_Pow, PY_LShift, PY_RShift, PY_BitOr, PY_BitXor,
    PY_BitAnd, PY_FloorDiv,
    PY_And, PY_Or,
    PY_Invert, PY_Not, PY_UAdd, PY_USub,
    PY_Eq, PY_NotEq, PY_Lt, PY_LtE, PY_Gt, PY_GtE, PY_Is, PY_IsNot, PY_In, PY_NotIn
} PyOp;

typedef enum { PY_Load, PY_Store, PY_Del } PyCtx;

/* The value of a Constant. */
typedef enum { PY_C_NONE, PY_C_TRUE, PY_C_FALSE, PY_C_INT, PY_C_FLOAT, PY_C_COMPLEX, PY_C_STR, PY_C_BYTES,
               PY_C_ELLIPSIS } PyConstKind;

typedef struct PyNode PyNode;

typedef struct {
    PyNode **items;
    size_t count;
} PyList;

typedef struct {
    const char **items;
    size_t count;
} PyNames;

typedef struct {
    PyConstKind kind;
    int64_t integer;        /* PY_C_INT that fits */
    const char *digits;     /* PY_C_INT: the decimal value, for any size (a leading '-' never appears) */
    bool big;               /* PY_C_INT beyond int64 */
    double floating;        /* PY_C_FLOAT; PY_C_COMPLEX: the imaginary part */
    const char *text;       /* PY_C_STR (UTF-8), PY_C_BYTES (raw bytes) */
    size_t size;            /* length of text in bytes (it may contain NUL) */
    const char *string_kind;   /* Constant.kind: "u" for a u-prefixed string, else NULL */
} PyConst;

struct PyNode {
    PyKind kind;
    int lineno, col_offset, end_lineno, end_col_offset;
    union {
        struct { PyList body; } Module;
        /* FunctionDef and AsyncFunctionDef */
        struct { const char *name; PyNode *args; PyList body, decorator_list; PyNode *returns; PyList type_params; } FunctionDef;
        struct { const char *name; PyList bases, keywords, body, decorator_list, type_params; } ClassDef;
        struct { PyNode *value; } Return;
        struct { PyList targets; } Delete;
        struct { PyList targets; PyNode *value; } Assign;
        struct { PyNode *name; PyList type_params; PyNode *value; } TypeAlias;
        struct { PyNode *target; PyOp op; PyNode *value; } AugAssign;
        struct { PyNode *target, *annotation, *value; bool simple; } AnnAssign;
        /* For and AsyncFor */
        struct { PyNode *target, *iter; PyList body, orelse; } For;
        struct { PyNode *test; PyList body, orelse; } While;
        struct { PyNode *test; PyList body, orelse; } If;
        /* With and AsyncWith */
        struct { PyList items, body; } With;
        struct { PyNode *subject; PyList cases; } Match;
        struct { PyNode *exc, *cause; } Raise;
        /* Try and TryStar */
        struct { PyList body, handlers, orelse, finalbody; } Try;
        struct { PyNode *test, *msg; } Assert;
        struct { PyList names; } Import;
        struct { const char *module; PyList names; int level; } ImportFrom;
        struct { PyNames names; } Global;
        struct { PyNames names; } Nonlocal;
        struct { PyNode *value; } Expr;

        struct { PyOp op; PyList values; } BoolOp;
        struct { PyNode *target, *value; } NamedExpr;
        struct { PyNode *left; PyOp op; PyNode *right; } BinOp;
        struct { PyOp op; PyNode *operand; } UnaryOp;
        struct { PyNode *args, *body; } Lambda;
        struct { PyNode *test, *body, *orelse; } IfExp;
        struct { PyList keys, values; } Dict;      /* a key is NULL for `**d` */
        struct { PyList elts; } Set;
        /* ListComp, SetComp and GeneratorExp */
        struct { PyNode *elt; PyList generators; } ListComp;
        struct { PyNode *key, *value; PyList generators; } DictComp;
        struct { PyNode *value; } Await;
        /* Yield and YieldFrom */
        struct { PyNode *value; } Yield;
        struct { PyNode *left; PyOp *ops; PyList comparators; } Compare;
        struct { PyNode *func; PyList args, keywords; } Call;
        struct { PyNode *value; int conversion; PyNode *format_spec; } FormattedValue;
        struct { PyList values; } JoinedStr;
        PyConst Constant;
        struct { PyNode *value; const char *attr; PyCtx ctx; } Attribute;
        struct { PyNode *value, *slice; PyCtx ctx; } Subscript;
        struct { PyNode *value; PyCtx ctx; } Starred;
        struct { const char *id; PyCtx ctx; } Name;
        /* List and Tuple */
        struct { PyList elts; PyCtx ctx; } List;
        struct { PyNode *lower, *upper, *step; } Slice;

        struct { PyNode *target, *iter; PyList ifs; bool is_async; } comprehension;
        struct { PyNode *type; const char *name; PyList body; } ExceptHandler;
        struct { PyList posonlyargs, args; PyNode *vararg; PyList kwonlyargs, kw_defaults; PyNode *kwarg; PyList defaults; } arguments;
        struct { const char *arg; PyNode *annotation; } arg;
        struct { const char *arg; PyNode *value; } keyword;     /* arg is NULL for `**kwargs` */
        struct { const char *name, *asname; } alias;
        struct { PyNode *context_expr, *optional_vars; } withitem;
        struct { PyNode *pattern, *guard; PyList body; } match_case;
        struct { PyNode *value; } MatchValue;
        struct { PyConst value; } MatchSingleton;
        struct { PyList patterns; } MatchSequence;
        struct { PyList keys, patterns; const char *rest; } MatchMapping;
        struct { PyNode *cls; PyList patterns; PyNames kwd_attrs; PyList kwd_patterns; } MatchClass;
        struct { const char *name; } MatchStar;
        struct { PyNode *pattern; const char *name; } MatchAs;
        struct { PyList patterns; } MatchOr;
        /* TypeVar, ParamSpec and TypeVarTuple */
        struct { const char *name; PyNode *bound, *default_value; } TypeVar;
    } u;
};

/* The ast class name of a node kind ("BinOp") or operator ("Add"). */
const char *py_kind_name(PyKind kind);
const char *py_op_name(PyOp op);

/* A syntax error, as Python's SyntaxError: its message (e.msg) and 1-based line. */
typedef struct {
    const char *msg;
    int lineno, offset;
} PySyntaxError;

/* ast.parse(source) in "exec" mode: a Module, or NULL with *error set. */
PyNode *py_parse(MdArena *arena, const char *source, PySyntaxError *error);
/* ast.parse(source, mode="eval").body: one expression. */
PyNode *py_parse_expression(MdArena *arena, const char *source, PySyntaxError *error);

/* ast.unparse(node). */
char *py_unparse(MdArena *arena, const PyNode *node);
/* repr() of a float, as Python writes it ("0.1", "1e+16", "inf"). */
char *py_float_repr(MdArena *arena, double value);
/* repr() of a str (UTF-8). */
char *py_str_repr(MdArena *arena, const char *text, size_t size);

/* ast.walk(node): every node under `node`, itself first, breadth first as Python's walk. */
typedef MD_VEC(PyNode *) PyNodeVec;
void py_walk(const PyNode *node, PyNodeVec *out);
/* Unicode classes as Python 3.13 reads them (pyunicode.c): str.isprintable(), and identifier characters. */
bool py_isprintable(unsigned long code);
bool py_id_start(unsigned long code);
bool py_id_continue(unsigned long code);
/* keyword.iskeyword(): a word the language keeps for itself, such as `class`. */
bool py_is_keyword(const char *word);

/* The first node that sits more than 1000 levels down, or NULL. A long `a + b + c ...` or `elif` chain adds a level per
 * link, and the checker, the language packs and the target compilers all recurse into the tree. */
const PyNode *py_too_deep(const PyNode *node);

/* Appends a node's children in ast.iter_child_nodes order (operators and contexts are not nodes here). */
void py_children(const PyNode *node, PyNodeVec *out);

#endif
