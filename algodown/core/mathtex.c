/* Maths in English steps: the `$...$` part of a sentence, in the LaTeX people write in papers. A port of the
 * reference compiler's core/mathtex.py.
 *
 *     $\lfloor \sqrt{n} \rfloor$          floor(sqrt(n))
 *     $\frac{a + b}{2}$                   (a + b) / 2
 *     $x^2 + 2xy + y^2$                   x ** 2 + 2 * x * y + y ** 2
 *     $x_i$                               x[i - 1]        (subscripts count from 1, like the rest of the language)
 *     $\mathit{total} \cdot r$            total * r
 *
 * Letters are names (one letter each, so `2xy` is 2 × x × y); longer names are written `\mathit{name}`, `\text{name}`
 * or `\mathrm{name}`, where a space or `\_` is an underscore, as in an italic name.
 * Functions: \sqrt, \exp, \ln (log), \log, \sin, \cos, \tan, \lfloor..\rfloor, \lceil..\rceil, |..|, \min, \max.
 * Comparisons: =, \ne, <, \le, >, \ge.
 *
 * Source 0.2 adds what the equation of a function needs: \dfrac and \tfrac, \sqrt[n]{x}, powers and bases of
 * functions (\sin^2 x, \log_{10} x), Greek letters as names, \pi, and \begin{cases} with \text{if} and
 * \text{otherwise}. */
#include "english.h"

#include <ctype.h>
#include <setjmp.h>
#include <string.h>

static const char *const FUNCS[][2] = {
    {"sqrt", "sqrt"}, {"exp", "exp"}, {"ln", "log"}, {"log", "log"}, {"sin", "sin"}, {"cos", "cos"}, {"tan", "tan"},
    {"arcsin", "asin"}, {"arccos", "acos"}, {"arctan", "atan"}, {"sinh", "sinh"}, {"cosh", "cosh"},
    {"tanh", "tanh"}, {"min", "min"}, {"max", "max"}};
static const char *const SPACING[] = {"\\,", "\\;", "\\!", "\\ ", "\\left", "\\right", "\\quad"};

static const char *const GREEK[] = {
    "alpha", "beta", "gamma", "delta", "epsilon", "varepsilon", "zeta", "eta", "theta", "vartheta", "iota", "kappa",
    "lambda", "mu", "nu", "xi", "rho", "sigma", "tau", "upsilon", "phi", "varphi", "chi", "psi", "omega", "Gamma",
    "Delta", "Theta", "Lambda", "Xi", "Sigma", "Upsilon", "Phi", "Psi", "Omega"};
#define CASES "\\begin{cases}"
#define END_CASES "\\end{cases}"
#define IF "\\text{if}"
#define OTHERWISE "\\text{otherwise}"

typedef struct {
    MdArena *A;
    bool modern;                /* the commands of source 0.2 */
    MD_VEC(const char *) t;
    size_t i;
    jmp_buf *fail;
    const char *error;          /* the SyntaxError's message */
    int depth;
    bool in_bars;               /* directly inside |...|, where the next `|` closes it */
} MathParser;

/* The limit pyparse.c and english.c put on nested values. */
enum { NESTING_LIMIT = 200 };

MD_NORETURN static void syntax(MathParser *p, const char *message) {
    p->error = message;
    longjmp(*p->fail, 1);
}

static const char *func_of(const char *tok) {
    if (tok[0] != '\\') return NULL;
    for (size_t i = 0; i < sizeof FUNCS / sizeof *FUNCS; ++i)
        if (strcmp(FUNCS[i][0], tok + 1) == 0) return FUNCS[i][1];
    return NULL;
}

static bool all_digits(const char *s) {
    if (!*s) return false;
    for (; *s; ++s)
        if (!isdigit((unsigned char)*s)) return false;
    return true;
}

static bool one_letter(const char *s) { return isalpha((unsigned char)s[0]) && !s[1]; }

/* `{max\ value}` after \mathit and the like, as the tokens `{`, `max_value` and `}`. Returns the length read, or 0. */
static size_t name_group(MathParser *p, const char *s) {
    size_t i = 0;
    while (s[i] && md_space(s[i])) ++i;
    if (s[i] != '{') return 0;
    size_t start = ++i;
    while (s[i] && s[i] != '}') ++i;
    if (!s[i]) syntax(p, "expected `}`");
    MdBuf words = {0};
    md_buf_reserve(&words, 0);
    for (size_t k = start; k < i; ++k)
        if (s[k] != '\\' || !strchr(" _", s[k + 1])) md_buf_putc(&words, s[k]);
    const char *written = md_buf_take(&words, p->A);
    md_buf_free(&words);
    const char *name = md_english_name(p->A, written);
    if (!name) syntax(p, md_format(p->A, "`%s` can't be a name", md_strip(p->A, written)));
    md_vec_push(&p->t, "{");
    md_vec_push(&p->t, name);
    md_vec_push(&p->t, "}");
    return i + 1;
}

/* `{cases}` after \begin or \end, and the words of its conditions, as one token. Returns the length read, or 0. */
static size_t word_group(MathParser *p, const char *tok, const char *s) {
    size_t i = strspn(s, " \t\r\n");
    size_t end = s[i] == '{' ? strcspn(s + i, "}") : 0;
    if (!end || !s[i + end]) return 0;
    const char *word = md_strip(p->A, md_strndup(p->A, s + i + 1, end - 1)), *token = NULL;
    if (strcmp(tok, "\\begin") == 0 && strcmp(word, "cases") == 0) token = CASES;
    else if (strcmp(tok, "\\end") == 0 && strcmp(word, "cases") == 0) token = END_CASES;
    else if (strcmp(tok, "\\text") == 0 && strcmp(word, "if") == 0) token = IF;
    else if (strcmp(tok, "\\text") == 0 && strcmp(word, "otherwise") == 0) token = OTHERWISE;
    if (!token) return 0;
    md_vec_push(&p->t, token);
    return i + end + 1;
}

static bool greek(const char *tok) {
    if (tok[0] != '\\') return false;
    for (size_t i = 0; i < sizeof GREEK / sizeof *GREEK; ++i)
        if (strcmp(GREEK[i], tok + 1) == 0) return true;
    return false;
}

static bool names(const char *tok) {
    return strcmp(tok, "\\mathit") == 0 || strcmp(tok, "\\text") == 0 || strcmp(tok, "\\mathrm") == 0 ||
           strcmp(tok, "\\operatorname") == 0;
}

static void tokenize(MathParser *p, const char *source) {
    const char *src = md_strip(p->A, source);
    size_t i = 0, n = strlen(src);
    while (i < n) {
        size_t j = i;
        while (j < n && md_space(src[j])) ++j;
        size_t k = j;
        char c = src[j];
        if (c == '\\' && isalpha((unsigned char)src[j + 1])) {
            k = j + 1;
            while (isalpha((unsigned char)src[k])) ++k;
        } else if (c == '\\' && src[j + 1] && (strchr("{}|,;! ", src[j + 1]) || (p->modern && src[j + 1] == '\\'))) {
            k = j + 2;
        } else if (isdigit((unsigned char)c)) {
            while (isdigit((unsigned char)src[k])) ++k;
            if (src[k] == '.' && isdigit((unsigned char)src[k + 1])) {
                ++k;
                while (isdigit((unsigned char)src[k])) ++k;
            }
        } else if (isalpha((unsigned char)c) || (c && strchr("-+*/^_=<>(){}[],|!", c)) || (p->modern && c == '&')) {
            k = j + 1;
        }
        if (k == j) {
            const char *rest = src + i;
            syntax(p, md_format(p->A, "don't understand `%s`", md_strip(p->A, md_strndup(p->A, rest, utf8_prefix(rest, 10)))));
        }
        const char *tok = md_strndup(p->A, src + j, k - j);
        size_t words = p->modern && c == '\\' ? word_group(p, tok, src + k) : 0;
        if (words) {
            i = k + words;
            continue;
        }
        bool spacing = false;
        for (size_t s = 0; s < sizeof SPACING / sizeof *SPACING; ++s) spacing = spacing || strcmp(SPACING[s], tok) == 0;
        if (!spacing) md_vec_push(&p->t, tok);
        i = k;
        if (names(tok)) i += name_group(p, src + i);
    }
}

static const char *peek(MathParser *p) { return p->i < p->t.count ? p->t.items[p->i] : ""; }

static const char *take(MathParser *p, const char *want) {
    const char *tok = peek(p);
    if (want && strcmp(tok, want) != 0)
        syntax(p, *tok ? md_format(p->A, "expected `%s`, not `%s`", want, tok) : md_format(p->A, "expected `%s`", want));
    p->i++;
    return tok;
}

static bool cmp_op(const char *tok, PyOp *op) {
    static const struct { const char *tok; PyOp op; } CMP[] = {
        {"=", PY_Eq}, {"\\ne", PY_NotEq}, {"\\neq", PY_NotEq}, {"<", PY_Lt}, {"\\le", PY_LtE}, {"\\leq", PY_LtE},
        {">", PY_Gt}, {"\\ge", PY_GtE}, {"\\geq", PY_GtE}};
    for (size_t i = 0; i < sizeof CMP / sizeof *CMP; ++i)
        if (strcmp(CMP[i].tok, tok) == 0) {
            *op = CMP[i].op;
            return true;
        }
    return false;
}

static PyNode *compare(MathParser *p);
static PyNode *sum(MathParser *p);
static PyNode *product_(MathParser *p);
static PyNode *unary(MathParser *p);
static PyNode *power(MathParser *p);
static PyNode *atom(MathParser *p);

static PyNode *call_list(MathParser *p, const char *name, PyNode *const *args, size_t n) {
    return md_py_call(p->A, md_py_name(p->A, name), args, n);
}

static PyNode *call1(MathParser *p, const char *name, PyNode *arg) { return call_list(p, name, &arg, 1); }

/* `(a, b, ...)` after a function's name. */
static PyNode *call_args(MathParser *p, const char *name) {
    take(p, "(");
    MD_VEC(PyNode *) args = {0};
    md_vec_push(&args, compare(p));
    while (strcmp(peek(p), ",") == 0) {
        take(p, NULL);
        md_vec_push(&args, compare(p));
    }
    take(p, ")");
    PyNode *out = call_list(p, name, args.items, args.count);
    md_vec_free(&args);
    return out;
}

static PyNode *compare(MathParser *p) {
    bool in_bars = p->in_bars;
    p->in_bars = false;
    PyNode *left = sum(p);
    MD_VEC(PyOp) ops = {0};
    MD_VEC(PyNode *) rights = {0};
    PyOp op;
    while (cmp_op(peek(p), &op)) {
        take(p, NULL);
        md_vec_push(&ops, op);
        md_vec_push(&rights, sum(p));
    }
    p->in_bars = in_bars;
    if (!ops.count) return left;
    PyNode *out = md_py_compare(p->A, left, ops.items, rights.items, ops.count);
    md_vec_free(&ops);
    md_vec_free(&rights);
    return out;
}

static PyNode *sum(MathParser *p) {
    PyNode *e = product_(p);
    while (strcmp(peek(p), "+") == 0 || strcmp(peek(p), "-") == 0) {
        PyOp op = strcmp(take(p, NULL), "+") == 0 ? PY_Add : PY_Sub;
        e = md_py_binop(p->A, e, op, product_(p));
    }
    return e;
}

/* Whether tok starts a factor. One written next to another (2x, 2(a + b), 2|x|) multiplies it. */
static bool starts_atom(const MathParser *p, const char *tok) {
    static const char *const COMMANDS[] = {"\\frac", "\\lfloor", "\\lceil"};
    if (isdigit((unsigned char)tok[0]) || one_letter(tok) || strcmp(tok, "(") == 0 || strcmp(tok, "{") == 0 ||
        func_of(tok) || names(tok) || (strcmp(tok, "|") == 0 && !p->in_bars)) return true;
    for (size_t i = 0; i < sizeof COMMANDS / sizeof *COMMANDS; ++i)
        if (strcmp(COMMANDS[i], tok) == 0) return true;
    return p->modern && (greek(tok) || strcmp(tok, "\\pi") == 0 || strcmp(tok, "\\dfrac") == 0 ||
                         strcmp(tok, "\\tfrac") == 0 || strcmp(tok, CASES) == 0);
}

static PyNode *product_(MathParser *p) {
    PyNode *e = unary(p);
    for (;;) {
        const char *tok = peek(p);
        if (strcmp(tok, "\\cdot") == 0 || strcmp(tok, "\\times") == 0 || strcmp(tok, "*") == 0) {
            take(p, NULL);
            e = md_py_binop(p->A, e, PY_Mult, unary(p));
        } else if (strcmp(tok, "/") == 0) {
            take(p, NULL);
            e = md_py_binop(p->A, e, PY_Div, unary(p));
        } else if (strcmp(tok, "\\bmod") == 0 || strcmp(tok, "\\mod") == 0) {
            take(p, NULL);
            e = md_py_binop(p->A, e, PY_Mod, unary(p));
        } else if (*tok && starts_atom(p, tok)) {
            e = md_py_binop(p->A, e, PY_Mult, power(p));
        } else {
            return e;
        }
    }
}

static void enter(MathParser *p) {
    if (p->depth >= NESTING_LIMIT) syntax(p, "the maths is nested too deeply");
    ++p->depth;
}

static PyNode *unary(MathParser *p) {
    if (strcmp(peek(p), "-") == 0) {
        take(p, NULL);
        enter(p);
        PyNode *e = unary(p);
        --p->depth;
        return md_py_unary(p->A, PY_USub, e);
    }
    if (strcmp(peek(p), "+") == 0) {
        while (strcmp(peek(p), "+") == 0) take(p, NULL);
        return unary(p);
    }
    return power(p);
}

static PyNode *group_or_atom(MathParser *p, bool allow_minus) {
    if (strcmp(peek(p), "{") == 0) {
        take(p, NULL);
        PyNode *e = compare(p);
        take(p, "}");
        return e;
    }
    if (allow_minus && strcmp(peek(p), "-") == 0) {
        take(p, NULL);
        return md_py_unary(p->A, PY_USub, atom(p));
    }
    return atom(p);
}

/* x_i is x[i - 1]: subscripts count from 1. */
static PyNode *postfix(MathParser *p, PyNode *e) {
    while (strcmp(peek(p), "_") == 0) {
        take(p, NULL);
        PyNode *idx = group_or_atom(p, false);
        if (md_english_below(idx, 1)) syntax(p, "subscripts count from 1");
        e = md_py_subscript(p->A, e, md_english_position(p->A, idx));
    }
    return e;
}

static PyNode *power(MathParser *p) {
    PyNode *base = postfix(p, atom(p));
    if (strcmp(peek(p), "^") == 0) {
        take(p, NULL);
        return md_py_binop(p->A, base, PY_Pow, group_or_atom(p, true));
    }
    return base;
}

/* The argument of \sin and the like without parentheses: `\sin x`. `\sin 2x` is refused, as it would be read as
 * \sin(2) times x. A root's bar covers one factor, so `\sqrt 2x` is clear. */
static PyNode *bare_argument(MathParser *p, const char *function) {
    PyNode *e = power(p);
    const char *next = peek(p);
    if (*next && strcmp(function, "\\sqrt") != 0 && starts_atom(p, next) && !func_of(next))
        syntax(p, md_format(p->A, "write what `%s` applies to in parentheses", function));
    return e;
}

static PyNode *atom_inner(MathParser *p);

static PyNode *atom(MathParser *p) {
    enter(p);
    PyNode *e = atom_inner(p);
    --p->depth;
    return e;
}

/* `\begin{cases} A & \text{if } C \\\\ B & \text{otherwise} \end{cases}` */
static PyNode *cases(MathParser *p) {
    PyNode *value = compare(p);
    if (strcmp(peek(p), ",") == 0) take(p, NULL);
    take(p, "&");
    if (strcmp(peek(p), OTHERWISE) == 0) {
        take(p, NULL);
        if (strcmp(peek(p), "\\\\") == 0) take(p, NULL);
        if (strcmp(peek(p), END_CASES) != 0) syntax(p, "`\\text{otherwise}` is the last case");
        take(p, NULL);
        return value;
    }
    if (strcmp(peek(p), IF) == 0) take(p, NULL);
    PyNode *test = compare(p);
    if (test->kind != PY_Compare) syntax(p, "a case needs a comparison after `&`");
    if (strcmp(peek(p), END_CASES) == 0) syntax(p, "the last case must be `& \\text{otherwise}`");
    take(p, "\\\\");
    if (strcmp(peek(p), END_CASES) == 0) syntax(p, "the last case must be `& \\text{otherwise}`");
    enter(p);
    PyNode *rest = cases(p);
    --p->depth;
    PyNode *n = md_alloc(p->A, sizeof *n);
    memset(n, 0, sizeof *n);
    n->kind = PY_IfExp;
    n->u.IfExp.test = test;
    n->u.IfExp.body = value;
    n->u.IfExp.orelse = rest;
    return n;
}

/* `\sin^2 x` is the square of \sin x, `\log_{10} x` a logarithm to that base and `\sqrt[3]{x}` a cube root.
 * Returns the function's name; *exponent and *root are NULL when there are none. */
static const char *decorated(MathParser *p, const char *fn, PyNode **exponent, PyNode **root) {
    *exponent = *root = NULL;
    if (strcmp(fn, "sqrt") == 0 && strcmp(peek(p), "[") == 0) {
        take(p, NULL);
        *root = sum(p);
        take(p, "]");
    }
    if (strcmp(fn, "log") == 0 && strcmp(peek(p), "_") == 0) {
        take(p, NULL);
        PyNode *base = group_or_atom(p, false);
        const char *digits = base->kind == PY_Constant && base->u.Constant.kind == PY_C_INT ? base->u.Constant.digits : "";
        if (strcmp(digits, "2") != 0 && strcmp(digits, "10") != 0)
            syntax(p, "logarithms have base 2 or 10, or \\ln for base e");
        fn = strcmp(digits, "2") == 0 ? "log2" : "log10";
    }
    if (strcmp(peek(p), "^") == 0) {
        take(p, NULL);
        *exponent = group_or_atom(p, true);
        if ((*exponent)->kind == PY_UnaryOp)
            syntax(p, "a negative power of a function could mean its inverse: write `\\arcsin` or a fraction");
    }
    return fn;
}

static PyNode *atom_inner(MathParser *p) {
    const char *tok = take(p, NULL);
    if (!*tok) syntax(p, "the maths ends too early");
    if (all_digits(tok) || (isdigit((unsigned char)tok[0]) && strchr(tok, '.'))) return md_py_number(p->A, tok);
    if (one_letter(tok)) return md_py_name(p->A, tok);
    if (strcmp(tok, "(") == 0 || strcmp(tok, "{") == 0) {
        PyNode *e = compare(p);
        take(p, strcmp(tok, "(") == 0 ? ")" : "}");
        return e;
    }
    if (strcmp(tok, "|") == 0) {
        bool in_bars = p->in_bars;
        p->in_bars = true;
        PyNode *e = sum(p);
        take(p, "|");
        p->in_bars = in_bars;
        return call1(p, "abs", e);
    }
    if (p->modern && strcmp(tok, CASES) == 0) return cases(p);
    if (p->modern && strcmp(tok, "\\pi") == 0) return md_py_number(p->A, "3.141592653589793");
    if (p->modern && greek(tok)) {
        const char *name = md_english_name(p->A, tok + 1);
        if (!name) syntax(p, md_format(p->A, "`%s` can't be a name here", tok));
        return md_py_name(p->A, name);
    }
    if (strcmp(tok, "\\frac") == 0 ||
        (p->modern && (strcmp(tok, "\\dfrac") == 0 || strcmp(tok, "\\tfrac") == 0))) {
        PyNode *num = group_or_atom(p, false);
        PyNode *den = group_or_atom(p, false);
        return md_py_binop(p->A, num, PY_Div, den);
    }
    if (strcmp(tok, "\\lfloor") == 0 || strcmp(tok, "\\lceil") == 0) {
        bool floor_ = strcmp(tok, "\\lfloor") == 0, in_bars = p->in_bars;
        p->in_bars = false;
        PyNode *e = sum(p);
        take(p, floor_ ? "\\rfloor" : "\\rceil");
        p->in_bars = in_bars;
        if (floor_ && e->kind == PY_BinOp && e->u.BinOp.op == PY_Div) {
            e->u.BinOp.op = PY_FloorDiv;
            return e;
        }
        return call1(p, floor_ ? "floor" : "ceil", e);
    }
    if (names(tok)) {
        take(p, "{");
        const char *name = take(p, NULL);
        take(p, "}");
        if (strcmp(tok, "\\operatorname") == 0 || strcmp(peek(p), "(") == 0) return call_args(p, name);
        return md_py_name(p->A, name);
    }
    const char *fn = func_of(tok);
    PyNode *exponent = NULL, *root = NULL;
    if (fn && p->modern) fn = decorated(p, fn, &exponent, &root);
    if (exponent || root) {
        PyNode *arg;
        if (strcmp(peek(p), "{") == 0) {
            arg = group_or_atom(p, false);
        } else if (strcmp(peek(p), "(") == 0) {
            take(p, NULL);
            arg = compare(p);
            take(p, ")");
        } else {
            arg = bare_argument(p, tok);
        }
        PyNode *value = root ? md_py_binop(p->A, arg, PY_Pow, md_py_binop(p->A, md_py_number(p->A, "1.0"), PY_Div, root))
                             : call1(p, fn, arg);
        return exponent ? md_py_binop(p->A, value, PY_Pow, exponent) : value;
    }
    if (fn) {
        if (strcmp(fn, "min") == 0 || strcmp(fn, "max") == 0) return call_args(p, fn);
        if (strcmp(fn, "sqrt") == 0 && strcmp(peek(p), "{") == 0) return call1(p, fn, group_or_atom(p, false));
        if (strcmp(peek(p), "(") == 0) {
            take(p, NULL);
            PyNode *e = compare(p);
            take(p, ")");
            return call1(p, fn, e);
        }
        return call1(p, fn, bare_argument(p, tok));
    }
    syntax(p, md_format(p->A, "don't understand `%s`", tok));
}

static PyNode *parse_math(MathParser *p, const char *source, const char **error) {
    if (setjmp(*p->fail) != 0) {
        *error = p->error;
        return NULL;
    }
    tokenize(p, source);
    PyNode *out = compare(p);
    if (*peek(p)) syntax(p, md_format(p->A, "didn't expect `%s`", peek(p)));
    *error = NULL;
    return out;
}

PyNode *md_parse_math(MdArena *arena, const char *source, bool modern, const char **error) {
    /* Keep mutable parser state valid for cleanup after a longjmp from parse_math. */
    jmp_buf fail;
    MathParser p = {.A = arena, .modern = modern, .fail = &fail};
    PyNode *out = parse_math(&p, source, error);
    md_vec_free(&p.t);
    return out;
}
