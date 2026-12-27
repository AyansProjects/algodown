/* Number functions for GPU languages (GLSL, HLSL), with `## Main` run on the CPU in C. A port of the reference
 * compiler's languages/glsl/shader.py; glsl/backend.c and hlsl/backend.c include it after defining LANGUAGE.
 * (shader.c beside it is the scalar generator of both packs.)
 *
 * A shader can't print, allocate or recurse, so these packs take the part of a program a GPU can run: every
 * function outside `## Host Functions` must take and return `int`, `float` or `bool`, and use only arithmetic, comparisons,
 * `if`/`while`/`for ... in range(...)`, calls to the other functions and literal number constants. Each function
 * is written once per dialect from the same IR, in the subset that GLSL, HLSL and C share:
 *
 * - `int` is `int64_t`, `float` is `double`, `bool` is `bool` (GLSL needs GL_ARB_gpu_shader_int64 and fp64);
 * - Python's operators that GPUs leave undefined (`//` and `%` of negative numbers, `/` of ints) are small helper
 *   functions at the top of the file (`mdc_floordiv`, `mdc_mod`, `mdc_div`, ...);
 * - functions come callees first, so no prototypes are needed.
 *
 * `## Main` runs on the CPU: the C pack's code, with the C version of the same functions `#include`d, so
 * `algodown run` prints what the functions compute. The shader files are checked with the shader compiler
 * (`glslangValidator`, or `dxc` for HLSL) before the C program is built.
 *
 * What a GPU does differently, and the CPU check can't show: integer division by zero gives an unspecified value
 * instead of an error, and a GPU may round `double` division in the last bit.
 *
 * The pack embeds the C pack's runtime (build.sh and build.ps1 take it from languages/c/runtime). */
#ifndef LANGUAGE
#error "define LANGUAGE (\"GLSL\" or \"HLSL\") before including gpu.c"
#endif

#define C_BACKEND_AS_LIBRARY
#include "../c/backend.c"

#include "runtime_files.h"

typedef MD_VEC(IrFunc *) IrFuncs;
typedef MD_VEC(IrConst *) IrConstVec;

static const char *const GPU_BUILTINS[] = {"abs", "min", "max", "int", "float", NULL};

/* Names the two shading languages keep for themselves (keywords, types and built-in functions). */
static const char *const SHADER_RESERVED[] = {
    "attribute", "buffer", "centroid", "coherent", "const", "discard", "dmat2", "double", "dvec2", "flat", "highp",
    "in", "inout", "invariant", "layout", "lowp", "mat2", "mat3", "mat4", "mediump", "noperspective", "out", "patch",
    "precise", "precision", "readonly", "restrict", "sample", "sampler", "shared", "smooth", "struct", "subroutine",
    "uniform", "varying", "vec2", "vec3", "vec4", "ivec2", "volatile", "writeonly", "input", "output", "filter",
    "sizeof", "cast", "namespace", "using", "public", "external", "interface", "long", "short", "half", "fixed",
    "unsigned", "superp", "image", "texture", "common", "partition", "active", "asm", "class", "union", "enum",
    "typedef", "template", "this", "goto", "inline", "noinline", "static", "extern", "switch", "default", "case",
    "do", "matrix", "vector", "string", "register", "packoffset", "groupshared", "nointerpolation", "linear",
    "row_major", "column_major", "snorm", "unorm", "cbuffer", "tbuffer", "technique", "pass", "compile", "point",
    "line", "triangle", "uint", "dword", "min16float", "min16int", "float2", "float3", "float4", "int2", "int3",
    "int4", "bool2", "true", "false", "sampler1D", "abs", "acos", "all", "any", "asin", "atan", "ceil", "clamp", "cos",
    "cosh", "cross", "degrees", "determinant", "distance", "dot", "exp", "exp2", "faceforward", "floor", "fma",
    "fract", "frac", "frexp", "inverse", "isinf", "isnan", "ldexp", "length", "lerp", "log", "log2", "max", "min",
    "mix", "mod", "modf", "normalize", "pow", "radians", "reflect", "refract", "round", "rsqrt", "saturate", "sign",
    "sin", "sinh", "smoothstep", "sqrt", "step", "tan", "tanh", "transpose", "trunc", "barrier", "rcp", "clip",
    "ddx", "ddy", "fwidth", "main", "int64_t", "uint64_t", "int32_t", "uint32_t", "float64_t", "bool", "int",
    "float", "void", "return", NULL};

/* Helpers for the operators GPUs leave undefined or don't have, in the order they are written. `{Z}`, `{O}`, `{T}`:
 * the int literals 0, 1 and 2; `{DZ}`: the double 0. */
typedef struct {
    const char *name;
    const char *text;
    const char *needs;           /* a helper it calls, or NULL */
} GpuHelper;

static const GpuHelper HELPERS[] = {
    {"mdc_abs_int", "int64_t mdc_abs_int(int64_t x) { return x < {Z} ? -x : x; }", NULL},
    {"mdc_abs_float", "double mdc_abs_float(double x) { return x < {DZ} ? -x : x; }", NULL},
    {"mdc_min_int", "int64_t mdc_min_int(int64_t a, int64_t b) { return b < a ? b : a; }", NULL},
    {"mdc_max_int", "int64_t mdc_max_int(int64_t a, int64_t b) { return b > a ? b : a; }", NULL},
    {"mdc_min_float", "double mdc_min_float(double a, double b) { return b < a ? b : a; }", NULL},
    {"mdc_max_float", "double mdc_max_float(double a, double b) { return b > a ? b : a; }", NULL},
    {"mdc_div", "double mdc_div(double a, double b) { return a / b; }", NULL},
    {"mdc_floordiv",
     "// Python's a // b (rounds down); GPU `/` and `%` of negative numbers are left to the hardware\n"
     "int64_t mdc_floordiv(int64_t a, int64_t b) {\n"
     "    int64_t q = mdc_abs_int(a) / mdc_abs_int(b);\n"
     "    if ((a < {Z}) == (b < {Z})) {\n"
     "        return q;\n"
     "    }\n"
     "    return q * mdc_abs_int(b) == mdc_abs_int(a) ? -q : -q - {O};\n"
     "}",
     "mdc_abs_int"},
    {"mdc_mod",
     "// Python's a % b (takes the sign of b)\n"
     "int64_t mdc_mod(int64_t a, int64_t b) { return a - mdc_floordiv(a, b) * b; }",
     "mdc_floordiv"},
    {"mdc_ipow",
     "int64_t mdc_ipow(int64_t base, int64_t power) {\n"
     "    int64_t r = {O};\n"
     "    int64_t b = base;\n"
     "    int64_t n = power;\n"
     "    while (n > {Z}) {\n"
     "        if (n - (n / {T}) * {T} == {O}) {\n"
     "            r *= b;\n"
     "        }\n"
     "        b *= b;\n"
     "        n /= {T};\n"
     "    }\n"
     "    return r;\n"
     "}",
     NULL},
};
#define HELPER_COUNT (sizeof HELPERS / sizeof *HELPERS)

/* The reference's IR class names, for messages. */
static const char *const KIND_NAMES[] = {
    "VarDecl", "Assign", "AugAssign", "Unpack", "ExprStmt", "If", "While", "ForRange", "ForEach", "Break",
    "Continue", "Return", "Assert", "Raise", "Try", "Match", "Const", "Name", "FieldGet", "EnumMember", "New", "Call",
    "MethodCall", "StaticCall", "SuperCall", "Builtin", "BuiltinMethod", "BinOp", "Compare", "BoolOp", "Not", "Neg",
    "IfExp", "Index", "Slice", "ListLit", "SetLit", "DictLit", "FString", "IsNone", "Unwrap", "Upcast", "ListComp",
    "Lambda", "CallValue", "ErrorMessage", "CopyOf", "Raw"};

static bool is_number(const IrType *t) {
    return t && (ir_teq(t, T_INT) || ir_teq(t, T_FLOAT) || ir_teq(t, T_BOOL));
}

/* Names that GLSL, HLSL or C keep for themselves get a trailing underscore: `lerp` -> `lerp_`. */
static const char *shader_ident(Dyn *d, const char *name) {
    const char *c = c_ident(d, name);
    return c_in_list(SHADER_RESERVED, c) ? DF(d, "%s_", c) : c;
}

/* ------------------------------------------------------------------------------------------------ the module */

static void body_nodes(const IrFunc *f, IrList *out) {
    if (f->body.count) ir_walk(f->body.items, f->body.count, out);
}

/* The functions f calls, in the order the walk meets them. */
static void calls_of(const IrFunc *f, IrStrs *out) {
    IrList nodes = {0};
    body_nodes(f, &nodes);
    for (size_t i = 0; i < nodes.count; ++i) {
        const IrNode *n = nodes.items[i];
        if (n->k != IR_CALL) continue;
        bool seen = false;
        for (size_t j = 0; j < out->count && !seen; ++j) seen = IS(out->items[j], n->func);
        if (!seen) md_vec_push(out, n->func);
    }
    md_vec_free(&nodes);
}

static const IrFunc *gpu_func(const IrModule *m, const char *name) {
    const IrFunc *f = md_map_get(&m->funcs, name);
    return f && !f->native && !f->host_only ? f : NULL;
}

/* A call cycle through name, into cycle; state: name -> 1 (on the path) or 2 (done). */
static bool find_cycle(const IrModule *m, MdMap *state, const char *name, IrStrs *path, IrStrs *cycle) {
    intptr_t st = (intptr_t)md_map_get(state, name);
    const IrFunc *f = gpu_func(m, name);
    if (st == 2 || !f) return false;
    if (st == 1) {
        size_t from = 0;
        while (!IS(path->items[from], name)) ++from;
        for (size_t i = from; i < path->count; ++i) md_vec_push(cycle, path->items[i]);
        md_vec_push(cycle, name);
        return true;
    }
    md_map_set(state, name, (void *)(intptr_t)1);
    md_vec_push(path, name);
    IrStrs calls = {0};
    calls_of(f, &calls);
    bool found = false;
    for (size_t i = 0; i < calls.count && !found; ++i) found = find_cycle(m, state, calls.items[i], path, cycle);
    md_vec_free(&calls);
    if (found) return true;
    path->count--;
    md_map_set(state, name, (void *)(intptr_t)2);
    return false;
}

static bool recursion(const IrModule *m, IrStrs *cycle) {
    MdMap state = {0};
    bool found = false;
    md_map_each(&m->funcs, fe) {
        IrStrs path = {0};
        found = find_cycle(m, &state, fe->key, &path, cycle);
        md_vec_free(&path);
        if (found) break;
    }
    md_map_free(&state);
    return found;
}

static void visit_callees(const IrModule *m, const char *name, MdMap *done, IrFuncs *out) {
    const IrFunc *f = gpu_func(m, name);
    if (md_map_has(done, name) || !f) return;
    IrStrs calls = {0};
    calls_of(f, &calls);
    for (size_t i = 0; i < calls.count; ++i) visit_callees(m, calls.items[i], done, out);
    md_vec_free(&calls);
    if (!md_map_has(done, name)) {
        md_map_set(done, name, NULL);
        md_vec_push(out, (IrFunc *)f);
    }
}

/* The module's functions, each after the functions it calls. */
static void callee_order(const IrModule *m, IrFuncs *out) {
    MdMap done = {0};
    md_map_each(&m->funcs, fe) visit_callees(m, fe->key, &done, out);
    md_map_free(&done);
}

/* The constants the functions use, in the module's order. */
static void used_constants(const IrModule *m, IrConstVec *out) {
    MdMap names = {0};
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (f->native || f->host_only) continue;
        IrList nodes = {0};
        body_nodes(f, &nodes);
        for (size_t i = 0; i < nodes.count; ++i)
            if (nodes.items[i]->k == IR_NAME && IS(nodes.items[i]->kind, "const")) md_map_set(&names, nodes.items[i]->id, NULL);
        md_vec_free(&nodes);
    }
    md_map_each(&m->consts, ke) {
        IrConst *k = ke->value;
        if (md_map_has(&names, k->name)) md_vec_push(out, k);
    }
    md_map_free(&names);
}

/* ------------------------------------------------------------------------------------------------ what a GPU can't run */

typedef struct {
    const char *message, *hint;  /* hint NULL: the general advice */
} GpuWhy;

static bool node_problem(MdArena *A, const IrModule *m, const IrNode *n, GpuWhy *why) {
    why->hint = NULL;
    if (n->k <= IR_MATCH) {
        switch (n->k) {
        case IR_VARDECL: case IR_IF: case IR_WHILE: case IR_FORRANGE: case IR_BREAK: case IR_CONTINUE: case IR_RETURN:
            return false;
        case IR_ASSIGN:
        case IR_AUGASSIGN:
            if (n->target->k == IR_NAME) return false;
            why->message = "only local variables can be assigned";
            return true;
        case IR_EXPRSTMT:
            if (n->expr->k == IR_CALL) return false;
            break;
        default: break;
        }
        const char *what = n->k == IR_ASSERT ? "`assert`" : n->k == IR_RAISE ? "`raise`" : n->k == IR_TRY ? "`try`"
                         : n->k == IR_MATCH ? "`match`" : n->k == IR_FOREACH ? "a `for` over a collection"
                         : n->k == IR_UNPACK ? "unpacking" : KIND_NAMES[n->k];
        why->message = md_format(A, "%s can't run on a GPU (%s functions)", what, LANGUAGE);
        return true;
    }
    if (n->k == IR_CALL) {
        const IrFunc *callee = md_map_get(&m->funcs, n->func);
        if (callee && callee->host_only) {
            why->message = md_format(A, "GPU function cannot call host function `%s`", n->func);
            return true;
        }
    }
    if (!is_number(n->ty)) {
        why->message = md_format(A, "a value of type %s can't be used in a %s function (numbers and bools only)",
                                 n->ty ? n->ty->text : "?", LANGUAGE);
        return true;
    }
    switch (n->k) {
    case IR_CONST:
        if (n->cv == CV_FLOAT && (isnan(n->f) || isinf(n->f))) {
            why->message = "inf and nan have no literal in GLSL or HLSL";
            why->hint = "compute them, or keep them on the CPU (`## Main`)";
            return true;
        }
        return false;
    case IR_NAME:
        if (IS(n->kind, "const")) {
            const IrConst *k = md_map_get(&m->consts, n->id);
            if (!k || k->value->k != IR_CONST) {
                why->message = md_format(A, "constant `%s` isn't a literal number; a %s function can only use those",
                                         n->id, LANGUAGE);
                why->hint = md_format(A, "write `%s` as a number, or pass it in as an argument", n->id);
                return true;
            }
        }
        return false;
    case IR_BINOP:
        if (ir_teq(n->ty, T_FLOAT) && (IS(n->op, "//") || IS(n->op, "%") || IS(n->op, "**"))) {
            why->message = md_format(A, "`%s` of floats has no exact equivalent for doubles in GLSL and HLSL", n->op);
            why->hint = "use int operands, or do it in `## Main`";
            return true;
        }
        return false;
    case IR_COMPARE:
        if (!IS(n->op, "in") && !IS(n->op, "not in")) return false;
        why->message = md_format(A, "`%s` needs a collection", n->op);
        return true;
    case IR_BUILTIN:
        if (!c_in_list(GPU_BUILTINS, n->name) || ((IS(n->name, "min") || IS(n->name, "max")) && n->args.count < 2)) {
            why->message = md_format(A, "`%s()` isn't available in %s functions", n->name, LANGUAGE);
            why->hint = "use arithmetic, abs, min, max, int() and float() there; call the rest from `## Main`";
            return true;
        }
        return false;
    case IR_CALL: case IR_BOOLOP: case IR_NOT: case IR_NEG: case IR_IFEXP:
        return false;
    default:
        why->message = md_format(A, "this expression (%s) can't run on a GPU", KIND_NAMES[n->k]);
        return true;
    }
}

/* Why the module's functions can't run on a GPU; false when they can. */
static bool shader_problem(MdArena *A, const IrModule *m, const char **message, int *line, const char **hint) {
    const char *move =
        md_format(A, "keep the %s functions to numbers, or build this program for a CPU target (`--target c`)", LANGUAGE);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (f->native || f->host_only) continue;
        *line = f->line;
        *hint = move;
        if (f->tparams.count) {
            *message = md_format(A, "`%s` has type parameters; %s functions take numbers only", f->name, LANGUAGE);
            return true;
        }
        for (size_t i = 0; i < f->params.count; ++i) {
            const IrParam *p = f->params.items[i];
            if (is_number(p->type)) continue;
            *message = md_format(A, "`%s` takes `%s: %s`; %s functions take and return int, float or bool only",
                                 f->name, p->name, p->type->text, LANGUAGE);
            return true;
        }
        if (!is_number(f->ret)) {
            *message = md_format(A, "`%s` returns %s; %s functions take and return int, float or bool only", f->name,
                                 f->ret->text, LANGUAGE);
            return true;
        }
        IrStrs names = {0};
        md_vec_push(&names, f->name);
        for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&names, f->params.items[i]->name);
        IrList nodes = {0};
        body_nodes(f, &nodes);
        bool found = false;
        for (size_t i = 0; i < nodes.count && !found; ++i) {
            const IrNode *n = nodes.items[i];
            GpuWhy why;
            if (node_problem(A, m, n, &why)) {
                *message = why.message;
                *line = n->line ? n->line : f->line;
                *hint = why.hint ? why.hint : move;
                found = true;
            } else if (n->k == IR_VARDECL) {
                md_vec_push(&names, n->name);
            } else if (n->k == IR_FORRANGE) {
                md_vec_push(&names, n->var);
            }
        }
        md_vec_free(&nodes);
        for (size_t i = 0; i < names.count && !found; ++i) {
            const char *name = names.items[i];
            if (strncmp(name, "gl_", 3) != 0 && !strstr(name, "__")) continue;
            *message = md_format(A, "`%s`: GLSL keeps names that start with `gl_` or contain `__` for itself", name);
            *line = f->line;
            const char *stripped = md_strip_chars(A, name, "_");
            *hint = md_format(A, "give it another name, e.g. `%s_value`", kit_replace(A, stripped, "__", "_"));
            found = true;
        }
        md_vec_free(&names);
        if (found) return true;
    }
    IrStrs cycle = {0};
    bool cyclic = recursion(m, &cycle);
    if (cyclic) {
        const IrFunc *f = md_map_get(&m->funcs, cycle.items[0]);
        *message = md_format(A, "`%s` calls itself (through %s); GPUs have no recursion", cycle.items[0],
                             kit_join(A, &cycle, " -> "));
        *line = f->line;
        *hint = "write it as a loop";
    }
    md_vec_free(&cycle);
    return cyclic;
}

static bool rejects(const IrModule *m, char **message, size_t *line, char **hint) {
    MdArena arena = {0};
    ir_types_init();
    const char *msg = NULL, *h = NULL;
    int at = 0;
    bool found = shader_problem(&arena, m, &msg, &at, &h);
    if (found) {
        *message = bk_strdup(msg);
        *line = (size_t)at;
        *hint = h ? bk_strdup(h) : NULL;
    }
    md_arena_free(&arena);
    return found;
}

/* ------------------------------------------------------------------------------------------------ the functions */

/* The number functions in one dialect: "glsl", "hlsl" or "c" (the CPU copy `## Main` calls). */
static const char *dialect(Dyn *d) { return CB(d)->ext; }

static IrNode *as_float(Dyn *d, IrNode *x) {
    if (!ir_teq(x->ty, T_INT) && !ir_teq(x->ty, T_BOOL)) return x;
    IrNode *n = ir_node(d->A, IR_BUILTIN, x->line, T_FLOAT);
    n->name = "float";
    md_vec_push(&n->args, x);
    return n;
}

static IrNode *copy_node(Dyn *d, const IrNode *x) {
    IrNode *n = md_alloc(d->A, sizeof *n);
    *n = *x;
    return n;
}

static const char *to_float(Dyn *d, const char *code) {
    return IS(dialect(d), "glsl") ? DF(d, "double(%s)", code) : DF(d, "(double)(%s)", code);
}

static const char *to_int(Dyn *d, const char *code) {
    return IS(dialect(d), "glsl") ? DF(d, "int64_t(%s)", code) : DF(d, "(int64_t)(%s)", code);
}

static const char *text_sig(Dyn *d, const IrFunc *f) {
    if (IS(dialect(d), "c")) return NULL;
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&ps, cdecl_(d, f->params.items[i]->type, f->params.items[i]->name));
    const char *sig = DF(d, "%s %s(%s)", ct(d, f->ret), idn(d, f->name), cjoin(d, &ps, ", "));
    md_vec_free(&ps);
    return sig;
}

static bool text_const(Dyn *d, IrNode *x, DEx *out) {
    bool glsl = IS(dialect(d), "glsl");
    if (IS(dialect(d), "c") || x->cv == CV_NONE || x->cv == CV_BOOL || x->cv == CV_STR) return false;
    if (x->cv == CV_INT) {
        int64_t v = x->i;
        if (v == INT64_MIN) {
            *out = cdx(glsl ? "(-9223372036854775807l - 1l)" : "(-9223372036854775807L - 1L)", A_);
            return true;
        }
        const char *s;
        if (glsl) s = DF(d, "%lldl", (long long)v);
        else if (v > -2147483648LL && v < 2147483648LL) s = DF(d, "%lld", (long long)v);
        else s = DF(d, "%lldL", (long long)v);
        *out = cdx(s, v < 0 ? UNARY : A_);
        return true;
    }
    const char *r = kit_repr_float(d->A, x->f);
    if (!strchr(r, '.') && !strchr(r, 'e')) r = DF(d, "%s.0", r);
    *out = cdx(DF(d, "%s%s", r, glsl ? "lf" : "L"), *r == '-' ? UNARY : A_);
    return true;
}

static bool text_cv(Dyn *d, IrNode *x, const IrType *dst, int prec, const char **out) {
    if (!ir_teq(dst, T_FLOAT) || ir_teq(x->ty, T_FLOAT)) return false;
    *out = ce(d, as_float(d, x), prec);
    return true;
}

/* int -> float written out, where the C backend leaves it to the compiler. */
static IrNode *text_rewrite(Dyn *d, IrNode *x) {
    if (x->k == IR_BINOP && (ir_teq(x->ty, T_FLOAT) || IS(x->op, "/"))) {
        IrNode *n = copy_node(d, x);
        n->left = as_float(d, x->left);
        n->right = as_float(d, x->right);
        return n;
    }
    if (x->k == IR_COMPARE && (ir_teq(x->left->ty, T_FLOAT) || ir_teq(x->right->ty, T_FLOAT))) {
        IrNode *n = copy_node(d, x);
        n->left = as_float(d, x->left);
        n->right = as_float(d, x->right);
        return n;
    }
    if (x->k == IR_BUILTIN && (IS(x->name, "min") || IS(x->name, "max")) && ir_teq(x->ty, T_FLOAT)) {
        IrNode *n = copy_node(d, x);
        memset(&n->args, 0, sizeof n->args);
        for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&n->args, as_float(d, x->args.items[i]));
        return n;
    }
    return x;
}

static bool text_builtin(Dyn *d, IrNode *x, DEx *out) {
    IrNode *a0 = x->args.count ? x->args.items[0] : NULL;
    if (IS(x->name, "float")) {
        if (a0->k == IR_CONST && a0->cv != CV_BOOL) {
            IrNode tmp = *a0;
            tmp.cv = CV_FLOAT;
            tmp.f = a0->cv == CV_FLOAT ? a0->f : (double)a0->i;
            tmp.ty = T_FLOAT;
            tmp.line = x->line;
            *out = cconst(d, &tmp);
            return true;
        }
        *out = cdx(ir_teq(a0->ty, T_FLOAT) ? ce(d, a0, 0) : to_float(d, ce(d, a0, 0)), A_);
        return true;
    }
    if (IS(x->name, "int")) {
        *out = cdx(ir_teq(a0->ty, T_INT) ? ce(d, a0, 0) : to_int(d, ce(d, a0, 0)), A_);
        return true;
    }
    return false;
}

static IrNode *text_aug_assign(Dyn *d, IrNode *s) {
    if (!ir_teq(s->target->ty, T_FLOAT) || ir_teq(s->value->ty, T_FLOAT)) return s;
    IrNode *n = copy_node(d, s);
    n->value = as_float(d, s->value);
    return n;
}

static const CHooks TEXT_HOOKS = {shader_ident, text_const, text_cv, text_rewrite, text_builtin, text_aug_assign,
                                  text_sig, NULL, NULL, NULL};

/* The helpers the code calls, each after the helpers it needs. */
static void add_helper(size_t i, bool *need, size_t *order, size_t *count) {
    if (HELPERS[i].needs)
        for (size_t j = 0; j < HELPER_COUNT; ++j)
            if (IS(HELPERS[j].name, HELPERS[i].needs)) add_helper(j, need, order, count);
    if (!need[i]) {
        need[i] = true;
        order[(*count)++] = i;
    }
}

static void helpers(Dyn *d, const char *code, IrStrs *out) {
    bool need[HELPER_COUNT] = {0};
    size_t order[HELPER_COUNT], count = 0;
    for (size_t i = 0; i < HELPER_COUNT; ++i)
        if (strstr(code, DF(d, "%s(", HELPERS[i].name))) add_helper(i, need, order, &count);
    bool glsl = IS(dialect(d), "glsl");
    for (size_t i = 0; i < count; ++i) {
        const char *text = HELPERS[order[i]].text;
        text = kit_replace(d->A, text, "{Z}", glsl ? "0l" : "0");
        text = kit_replace(d->A, text, "{O}", glsl ? "1l" : "1");
        text = kit_replace(d->A, text, "{T}", glsl ? "2l" : "2");
        text = kit_replace(d->A, text, "{DZ}", glsl ? "0.0lf" : "0.0L");
        kit_splitlines(d->A, text, out);
    }
    if (count) md_vec_push(out, "");
}

/* The number functions as one file of the dialect, after the header lines. */
static const char *shader_text(Dyn *host, const char *dialect_name, const IrStrs *header) {
    Dyn sd;
    c_setup(&sd, host->A, host->m, host->spec, host->fail);
    CB(&sd)->hooks = &TEXT_HOOKS;
    CB(&sd)->ext = (void *)dialect_name;
    CB(&sd)->unordered = true;           /* number functions: no effects, and a GPU stops on no fault */
    Dyn *d = &sd;
    KWriter *body = d->w;
    IrFuncs order = {0};
    callee_order(d->m, &order);
    for (size_t i = 0; i < order.count; ++i) function(d, order.items[i]);
    md_vec_free(&order);
    IrStrs consts = {0};
    IrConstVec used = {0};
    used_constants(d->m, &used);
    for (size_t i = 0; i < used.count; ++i) {
        const IrConst *k = used.items[i];
        const char *qual = IS(dialect_name, "glsl") ? "const" : "static const";
        const char *value = cv(d, k->value, k->type, 0);
        md_vec_push(&consts, DF(d, "%s %s %s = %s;   // %s:%d", qual, ct(d, k->type), idn(d, k->name), value, d->spec,
                                k->line));
    }
    md_vec_free(&used);
    const char *code = cjoin(d, &body->lines, "\n");
    IrStrs lines = {0};
    for (size_t i = 0; i < header->count; ++i) md_vec_push(&lines, header->items[i]);
    if (!IS(dialect_name, "c")) helpers(d, code, &lines);
    if (consts.count) {
        for (size_t i = 0; i < consts.count; ++i) md_vec_push(&lines, consts.items[i]);
        md_vec_push(&lines, "");
    }
    size_t len = strlen(code);
    while (len && code[len - 1] == '\n') --len;
    const char *text = DF(d, "%s\n%.*s\n", cjoin(d, &lines, "\n"), (int)len, code);
    md_vec_free(&lines);
    md_vec_free(&consts);
    return text;
}

/* ------------------------------------------------------------------------------------------------ `## Main` in C */

/* `## Main` in C for the CPU; the number functions come from `<name>_shader.h`, the C copy of the shader functions. */
typedef struct {
    MdMap shared;                /* constants <name>_shader.h defines */
} GpuHost;

static bool host_skip_const(Dyn *d, const IrConst *k) { return md_map_has(&((GpuHost *)CB(d)->ext)->shared, k->name); }

static void host_before_lifted(Dyn *d, KWriter *out) {
    IrStrs lines = {0};
    md_vec_push(&lines, DF(d, "#include \"%s_shader.h\"", d->m->name));
    md_vec_push(&lines, "");
    kw_extend(out, &lines);
    md_vec_free(&lines);
}

static bool host_skip_function(const IrFunc *f) { return !f->host_only; }

static const CHooks HOST_HOOKS = {shader_ident, NULL, NULL, NULL, NULL, NULL, NULL, host_skip_function, host_before_lifted,
                                  host_skip_const};

static void gpu_setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    c_setup(d, A, m, spec, fail);
    GpuHost *h = md_alloc(A, sizeof *h);
    memset(h, 0, sizeof *h);
    IrConstVec used = {0};
    used_constants(m, &used);
    for (size_t i = 0; i < used.count; ++i) md_map_set(&h->shared, used.items[i]->name, NULL);
    md_vec_free(&used);
    CB(d)->hooks = &HOST_HOOKS;
    CB(d)->ext = h;
}

/* The C files: the program, the C copy of the functions and the runtime. */
static void c_files(Dyn *d, const MdFiles *out) {
    const char *n = d->m->name;
    IrStrs head = {0};
    md_vec_push(&head, DF(d, "// %s: the %s functions of %s in C, for `## Main` on the CPU.", n, LANGUAGE, d->spec));
    md_vec_push(&head, "// Generated by Algodown. Do not edit: change the spec and rebuild.");
    md_vec_push(&head, "");
    bk_file(out, DF(d, "%s.c", n), c_module(d));
    bk_file(out, DF(d, "%s_shader.h", n), shader_text(d, "c", &head));
    md_vec_free(&head);
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.h");
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.c");
    md_map_free(&((GpuHost *)CB(d)->ext)->shared);
}

static void write(Dyn *d, const MdFiles *out);

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, gpu_setup, write);
}

static const char *gpu_native_sig_text(Dyn *d, const IrFunc *f) { return func_sig(d, f); }

static char *gpu_native_sig(const IrModule *m, const IrFunc *f) {
    return dyn_native_sig(m, f, gpu_setup, gpu_native_sig_text);
}

static const char *const GLSLANG[] = {"glslangValidator", NULL};
static const char *const RESERVED_ENTRY[] = {"main", NULL};
#define GPU_FEATURES "lists,dicts,sets,tuples,optionals,lambdas,errors"
