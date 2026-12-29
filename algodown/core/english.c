/* Specs written in English: the reference compiler's core/english.py.
 *
 * A function, method or `## Main` can be written without code:
 *
 *     ## Function: gcd
 *
 *     | input | type         |
 *     |-------|--------------|
 *     | a     | whole number |
 *     | b     | whole number |
 *
 *     Gives a whole number.
 *
 *     1. While *b* ≠ 0:
 *        1. Let *r* be *a* mod *b*.
 *        2. Set *a* to *b*.
 *        3. Set *b* to *r*.
 *     2. Return *a*.
 *
 * This file turns such a section into the same syntax tree an ```algodown block gives, and hands it to the checker as
 * code whose statements sit on the lines of their steps, so every error points at the sentence it is about. The
 * checker, the IR and every language pack are unchanged.
 *
 * The sentence forms (see docs/language.md):
 *
 * - names are in italics (`*max value*` is `max_value`); built-in words are plain;
 * - `Let *x* be E.`, `Set T to E.`, `Increase T by E.`, `If C:` / `Otherwise, if C:` / `Otherwise:`, `While C:`,
 *   `For each *x* in E:`, `For *i* from A to B:` (both ends included), `Return E.`, `Print E, F.`,
 *   `Stop the loop.`, `Go on to the next *x*.`, `Check that C.`, `Stop with the error E.`, `Try:` with
 *   `If that fails with error *e*:`, `Depending on E:` with `In case Color.RED:`, `Append E to T.`, `Call E.`;
 * - items count from 1: `item 1 of *xs*` is the first, `items 2 to 4 of *xs*` includes both ends;
 * - maths in `$...$` (see mathtex.c).
 *
 * The first part reads types written in words (`list of whole numbers` -> `list[int]`). */
#include "english.h"

#include <ctype.h>
#include <setjmp.h>
#include <string.h>

static const char *const TYPE_WORDS[][2] = {
    {"whole number", "int"}, {"whole numbers", "int"}, {"integer", "int"}, {"integers", "int"},
    {"number", "float"}, {"numbers", "float"}, {"real number", "float"}, {"real numbers", "float"},
    {"decimal", "float"}, {"decimals", "float"},
    {"true or false", "bool"}, {"boolean", "bool"}, {"booleans", "bool"}, {"yes/no", "bool"},
    {"text", "str"}, {"texts", "str"}, {"string", "str"}, {"strings", "str"},
    {"nothing", "None"},
};

static const char *type_word(const char *t) {
    for (size_t i = 0; i < sizeof TYPE_WORDS / sizeof *TYPE_WORDS; ++i)
        if (strcmp(TYPE_WORDS[i][0], t) == 0) return TYPE_WORDS[i][1];
    return NULL;
}

static bool space(unsigned char c) { return c == ' ' || (c >= '\t' && c <= '\r') || (c >= 0x1c && c <= 0x1f); }

/* str.strip() */
static char *strip(MdArena *A, const char *s, size_t n) {
    size_t a = 0, b = n;
    while (a < b && space((unsigned char)s[a])) ++a;
    while (b > a && space((unsigned char)s[b - 1])) --b;
    return md_strndup(A, s + a, b - a);
}

bool md_english_looks(const char *text) {
    MdArena A = {0};
    const char *t = strip(&A, text, strlen(text));
    bool out = !strchr(t, '[') && !strchr(t, '|') && (type_word(t) || strchr(t, ' '));
    md_arena_free(&A);
    return out;
}

typedef struct {
    MdArena *A;
    jmp_buf *fail;              /* the reference's ValueError */
    int depth;
} TypeReader;

/* How deeply types and values may nest: the limit pyparse.c and CPython put on brackets. */
enum { NESTING_LIMIT = 200 };

typedef MD_VEC(const char *) Strs;

static void split_top(TypeReader *R, const char *s, const char *sep, Strs *out) {
    size_t n = strlen(s), seplen = strlen(sep), start = 0;
    int depth = 0;
    MdBuf cur = {0};
    for (size_t i = 0; i < n;) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')') --depth;
        if (depth == 0 && strncmp(s + i, sep, seplen) == 0) {
            const char *piece = md_buf_take(&cur, R->A);
            md_vec_push(out, strip(R->A, piece, strlen(piece)));
            md_buf_clear(&cur);
            i += seplen;
            continue;
        }
        md_buf_putc(&cur, s[i]);
        ++i;
    }
    (void)start;
    const char *piece = md_buf_take(&cur, R->A);
    md_vec_push(out, strip(R->A, piece, strlen(piece)));
    md_buf_free(&cur);
}

static void and_list(TypeReader *R, const char *s, Strs *out) {
    Strs head = {0}, last = {0};
    split_top(R, s, ", ", &head);
    split_top(R, head.items[head.count - 1], " and ", &last);
    for (size_t i = 0; i + 1 < head.count; ++i)
        if (*head.items[i]) md_vec_push(out, head.items[i]);
    for (size_t i = 0; i < last.count; ++i)
        if (*last.items[i]) md_vec_push(out, last.items[i]);
    md_vec_free(&head);
    md_vec_free(&last);
}

static bool balanced(const char *s, size_t n) {
    int d = 0;
    for (size_t i = 0; i < n; ++i) {
        d += s[i] == '(';
        d -= s[i] == ')';
        if (d < 0) return false;
    }
    return d == 0;
}

static bool starts(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

static bool word(unsigned char c) { return isalnum(c) || c == '_' || c >= 0x80; }

static const char *type_text(TypeReader *R, const char *text);

static const char *joined(TypeReader *R, const Strs *parts) {
    MdBuf b = {0};
    for (size_t i = 0; i < parts->count; ++i) md_buf_printf(&b, "%s%s", i ? ", " : "", type_text(R, parts->items[i]));
    const char *out = md_buf_take(&b, R->A);
    md_buf_free(&b);
    return out;
}

static const char *dimension(TypeReader *R, const char *start, const char *end) {
    if (end - start >= 2 && *start == '*' && end[-1] == '*') { ++start; --end; }
    if (start >= end) longjmp(*R->fail, 1);
    for (const char *s = start; s < end; ++s)
        if (!word((unsigned char)*s)) longjmp(*R->fail, 1);
    return md_strndup(R->A, start, (size_t)(end - start));
}

static const char *type_inner(TypeReader *R, const char *text) {
    MdArena *A = R->A;
    const char *t = strip(A, text, strlen(text));
    /* re.sub(r"^(?:a|an)\s+", "", t, flags=re.I) */
    {
        size_t k = 0;
        if (tolower((unsigned char)t[0]) == 'a') {
            k = 1;
            if (tolower((unsigned char)t[1]) == 'n' && space((unsigned char)t[2])) k = 2;
            if (!space((unsigned char)t[k])) k = 0;
        }
        if (k) {
            while (space((unsigned char)t[k])) ++k;
            t += k;
        }
    }
    size_t n = strlen(t);
    if (n >= 2 && t[0] == '(' && t[n - 1] == ')' && balanced(t + 1, n - 2)) return type_text(R, md_strndup(A, t + 1, n - 2));
    char *low = md_strdup(A, t);
    for (char *p = low; *p; ++p) *p = (char)tolower((unsigned char)*p);
    const char *matrix = "matrix of numbers with ";
    if (starts(low, matrix)) {
        const char *rows = t + strlen(matrix);
        const char *sep = strstr(rows, " rows and ");
        const char *cols = sep ? sep + strlen(" rows and ") : NULL;
        const char *end = cols ? strstr(cols, " columns") : NULL;
        if (end && !end[strlen(" columns")]) {
            const char *height = dimension(R, rows, sep), *width = dimension(R, cols, end);
            return md_format(A, "Matrix[%s, %s]", height, width);
        }
    }
    if (starts(low, "vector of ")) {
        const char *size = t + strlen("vector of ");
        const char *end = strstr(size, " numbers");
        if (end && !end[strlen(" numbers")]) return md_format(A, "Vector[%s]", dimension(R, size, end));
    }
    const char *w = type_word(low);
    if (w) return w;
    Strs parts = {0};
    split_top(R, t, " or nothing", &parts);
    if (parts.count == 2 && !*parts.items[1]) return md_format(A, "%s | None", type_text(R, parts.items[0]));
    static const char *const LISTS[][2] = {{"lists of ", "list"}, {"list of ", "list"}, {"sets of ", "set"},
                                           {"set of ", "set"}};
    for (size_t i = 0; i < 4; ++i)
        if (starts(t, LISTS[i][0])) return md_format(A, "%s[%s]", LISTS[i][1], type_text(R, t + strlen(LISTS[i][0])));
    static const char *const TABLES[] = {"tables from ", "table from "};
    for (size_t i = 0; i < 2; ++i)
        if (starts(t, TABLES[i])) {
            Strs kv = {0};
            split_top(R, t + strlen(TABLES[i]), " to ", &kv);
            if (kv.count != 2) longjmp(*R->fail, 1);
            const char *key = type_text(R, kv.items[0]), *value = type_text(R, kv.items[1]);
            return md_format(A, "dict[%s, %s]", key, value);
        }
    static const char *const TUPLES[] = {"pairs of ", "pair of ", "triples of ", "triple of ", "tuples of ", "tuple of "};
    for (size_t i = 0; i < 6; ++i)
        if (starts(t, TUPLES[i])) {
            Strs items = {0};
            and_list(R, t + strlen(TUPLES[i]), &items);
            return md_format(A, "tuple[%s]", joined(R, &items));
        }
    static const char *const FUNCS[] = {"functions from ", "function from "};
    for (size_t i = 0; i < 2; ++i)
        if (starts(t, FUNCS[i])) {
            Strs ar = {0};
            split_top(R, t + strlen(FUNCS[i]), " to ", &ar);
            if (ar.count != 2) longjmp(*R->fail, 1);
            char *first = md_strdup(A, ar.items[0]);
            for (char *p = first; *p; ++p) *p = (char)tolower((unsigned char)*p);
            const char *args = "";
            if (strcmp(first, "nothing") != 0) {
                Strs items = {0};
                and_list(R, ar.items[0], &items);
                args = joined(R, &items);
            }
            return md_format(A, "Callable[[%s], %s]", args, type_text(R, ar.items[1]));
        }
    /* re.fullmatch(r"([A-Z]\w*)(?: of (.+))?", t) */
    if (t[0] >= 'A' && t[0] <= 'Z') {
        size_t k = 1;
        while (t[k] && word((unsigned char)t[k])) ++k;
        if (!t[k]) return t;
        if (starts(t + k, " of ") && t[k + 4] && !strchr(t + k + 4, '\n')) {
            Strs items = {0};
            and_list(R, t + k + 4, &items);
            return md_format(A, "%s[%s]", md_strndup(A, t, k), joined(R, &items));
        }
    }
    longjmp(*R->fail, 1);
}

static const char *type_text(TypeReader *R, const char *text) {
    if (R->depth >= NESTING_LIMIT) longjmp(*R->fail, 1);
    ++R->depth;
    const char *out = type_inner(R, text);
    --R->depth;
    return out;
}

const char *md_english_parse_type(MdArena *arena, MdErrors *errors, const char *text, int line, const char *where) {
    size_t n = strlen(text);
    const char *t = strip(arena, text, n);
    size_t m = strlen(t);
    while (m && t[m - 1] == '.') --m;
    t = md_strndup(arena, t, m);
    jmp_buf fail;
    TypeReader R = {arena, &fail, 0};
    if (setjmp(fail) == 0) return type_text(&R, t);
    const char *msg = md_format(arena, "don't understand the type `%s`%s", strip(arena, text, n), where ? where : "");
    md_raise(errors, md_error(msg, line > 0 ? (size_t)line : 0,
                              "types: whole number, number, true or false, text, list of T, set of T, table from K "
                              "to V, pair of A and B, T or nothing, function from A to R, or a type's name"));
}

/* ------------------------------------------------------------------------------------------------ syntax trees */

static PyNode *node(MdArena *A, PyKind kind) {
    PyNode *n = md_alloc(A, sizeof *n);
    memset(n, 0, sizeof *n);
    n->kind = kind;
    return n;
}

typedef MD_VEC(PyNode *) Nodes;

static PyList plist(MdArena *A, PyNode *const *items, size_t count) {
    PyList out = {NULL, count};
    if (count) {
        out.items = md_alloc(A, count * sizeof *out.items);
        memcpy(out.items, items, count * sizeof *out.items);
    }
    return out;
}

static PyList plist_of(MdArena *A, Nodes *v) {
    PyList out = plist(A, v->items, v->count);
    md_vec_free(v);
    return out;
}

static PyNode *name_ctx(MdArena *A, const char *id, PyCtx ctx) {
    PyNode *n = node(A, PY_Name);
    n->u.Name.id = id;
    n->u.Name.ctx = ctx;
    return n;
}

PyNode *md_py_name(MdArena *arena, const char *id) { return name_ctx(arena, id, PY_Load); }

static PyNode *const_int(MdArena *A, int64_t v) {      /* v >= 0 */
    PyNode *n = node(A, PY_Constant);
    n->u.Constant.kind = PY_C_INT;
    n->u.Constant.integer = v;
    n->u.Constant.digits = md_format(A, "%lld", (long long)v);
    return n;
}

static PyNode *const_str(MdArena *A, const char *text) {
    PyNode *n = node(A, PY_Constant);
    n->u.Constant.kind = PY_C_STR;
    n->u.Constant.text = text;
    n->u.Constant.size = strlen(text);
    return n;
}

static PyNode *const_kind(MdArena *A, PyConstKind kind) {
    PyNode *n = node(A, PY_Constant);
    n->u.Constant.kind = kind;
    return n;
}

PyNode *md_py_number(MdArena *arena, const char *text) {
    const char *t = text;
    if (!strpbrk(t, ".eE")) {
        while (t[0] == '0' && t[1]) ++t;
    }
    PySyntaxError error;
    PyNode *n = py_parse_expression(arena, t, &error);
    return n ? n : const_int(arena, 0);
}

PyNode *md_py_binop(MdArena *arena, PyNode *left, PyOp op, PyNode *right) {
    PyNode *n = node(arena, PY_BinOp);
    n->u.BinOp.left = left;
    n->u.BinOp.op = op;
    n->u.BinOp.right = right;
    return n;
}

PyNode *md_py_unary(MdArena *arena, PyOp op, PyNode *operand) {
    PyNode *n = node(arena, PY_UnaryOp);
    n->u.UnaryOp.op = op;
    n->u.UnaryOp.operand = operand;
    return n;
}

PyNode *md_py_call(MdArena *arena, PyNode *func, PyNode *const *args, size_t count) {
    PyNode *n = node(arena, PY_Call);
    n->u.Call.func = func;
    n->u.Call.args = plist(arena, args, count);
    return n;
}

static PyNode *call_name(MdArena *A, const char *fn, PyNode *arg) { return md_py_call(A, md_py_name(A, fn), &arg, 1); }

PyNode *md_py_subscript(MdArena *arena, PyNode *value, PyNode *slice) {
    PyNode *n = node(arena, PY_Subscript);
    n->u.Subscript.value = value;
    n->u.Subscript.slice = slice;
    n->u.Subscript.ctx = PY_Load;
    return n;
}

PyNode *md_py_compare(MdArena *arena, PyNode *left, const PyOp *ops, PyNode *const *rights, size_t count) {
    PyNode *n = node(arena, PY_Compare);
    n->u.Compare.left = left;
    n->u.Compare.ops = md_alloc(arena, (count ? count : 1) * sizeof *ops);
    memcpy(n->u.Compare.ops, ops, count * sizeof *ops);
    n->u.Compare.comparators = plist(arena, rights, count);
    return n;
}

static PyNode *slice_of(MdArena *A, PyNode *lower, PyNode *upper) {
    PyNode *n = node(A, PY_Slice);
    n->u.Slice.lower = lower;
    n->u.Slice.upper = upper;
    return n;
}

static PyNode *attribute(MdArena *A, PyNode *value, const char *attr) {
    PyNode *n = node(A, PY_Attribute);
    n->u.Attribute.value = value;
    n->u.Attribute.attr = attr;
    n->u.Attribute.ctx = PY_Load;
    return n;
}

static PyNode *sequence(MdArena *A, PyKind kind, Nodes *items, PyCtx ctx) {    /* Tuple or List */
    PyNode *n = node(A, kind);
    n->u.List.elts = plist_of(A, items);
    n->u.List.ctx = ctx;
    return n;
}

static PyNode *list_comp(MdArena *A, PyNode *elt, PyNode *target, PyNode *iter, PyNode *cond) {
    PyNode *gen = node(A, PY_comprehension);
    gen->u.comprehension.target = target;
    gen->u.comprehension.iter = iter;
    if (cond) gen->u.comprehension.ifs = plist(A, &cond, 1);
    PyNode *n = node(A, PY_ListComp);
    n->u.ListComp.elt = elt;
    n->u.ListComp.generators = plist(A, &gen, 1);
    return n;
}

static char *unparse(MdArena *A, const PyNode *n) { return py_unparse(A, n); }

/* _int_literal(): the int a literal (or a negated one) stands for. */
static bool int_literal(const PyNode *e, int64_t *out) {
    if (e->kind == PY_Constant && e->u.Constant.kind == PY_C_INT && !e->u.Constant.big) {
        *out = e->u.Constant.integer;
        return true;
    }
    if (e->kind == PY_UnaryOp && e->u.UnaryOp.op == PY_USub) {
        const PyNode *o = e->u.UnaryOp.operand;
        if (o->kind == PY_Constant && o->u.Constant.kind == PY_C_INT && !o->u.Constant.big) {
            *out = -o->u.Constant.integer;
            return true;
        }
    }
    return false;
}

/* 2^63, one past the largest int. The checker reports it unless it is negated. */
static PyNode *past_int(MdArena *A) {
    PyNode *n = const_int(A, 0);
    n->u.Constant.digits = "9223372036854775808";
    n->u.Constant.big = true;
    return n;
}

/* _num(): an int literal, negated when below zero. */
static PyNode *num(MdArena *A, int64_t v) {
    if (v >= 0) return const_int(A, v);
    return md_py_unary(A, PY_USub, v == INT64_MIN ? past_int(A) : const_int(A, -v));
}

PyNode *md_english_shift(MdArena *arena, PyNode *e, int64_t d) {
    int64_t k;
    if (int_literal(e, &k)) return d > 0 && k > INT64_MAX - d ? past_int(arena) : num(arena, k + d);
    if (e->kind == PY_BinOp) {
        const PyNode *r = e->u.BinOp.right;
        int64_t magnitude = d < 0 ? -d : d;
        if (r->kind == PY_Constant && r->u.Constant.kind == PY_C_INT && !r->u.Constant.big &&
            r->u.Constant.integer == magnitude && e->u.BinOp.op == (d < 0 ? PY_Add : PY_Sub))
            return e->u.BinOp.left;
    }
    return md_py_binop(arena, e, d > 0 ? PY_Add : PY_Sub, const_int(arena, d < 0 ? -d : d));
}

bool md_english_below(const PyNode *e, int64_t least) {
    int64_t k;
    return int_literal(e, &k) && k < least;
}

PyNode *md_english_position(MdArena *arena, PyNode *e) {
    int64_t k;
    return int_literal(e, &k) ? md_english_shift(arena, e, -1) : call_name(arena, "checked_position", e);
}

/* The same for an amount of items, and for one counted from the end: `xs[-k:]` is the whole list when k is 0. */
static PyNode *checked_amount(MdArena *A, PyNode *k) {
    int64_t n;
    return int_literal(k, &n) ? k : call_name(A, "checked_amount", k);
}

static PyNode *checked_last(MdArena *A, PyNode *k) {
    int64_t n;
    return int_literal(k, &n) ? md_py_unary(A, PY_USub, k) : call_name(A, "checked_last", k);
}

/* ------------------------------------------------------------------------------------------------ text */

/* The code point at s and its length in bytes. */
static unsigned long decode(const char *s, size_t *len) {
    const unsigned char *u = (const unsigned char *)s;
    if (u[0] < 0x80) {
        *len = u[0] ? 1 : 0;
        return u[0];
    }
    size_t n = u[0] >= 0xF0 ? 4 : u[0] >= 0xE0 ? 3 : u[0] >= 0xC0 ? 2 : 1;
    unsigned long c = n == 4 ? u[0] & 0x07 : n == 3 ? u[0] & 0x0F : n == 2 ? u[0] & 0x1F : u[0];
    for (size_t i = 1; i < n; ++i) {
        if ((u[i] & 0xC0) != 0x80) {
            *len = i;
            return 0xFFFD;
        }
        c = (c << 6) | (u[i] & 0x3F);
    }
    *len = n;
    return c;
}

static size_t char_len(const char *s) {
    size_t n;
    decode(s, &n);
    return n ? n : 1;
}

/* The length of the whitespace character at s (Python's \s and str.isspace()), or 0. */
static size_t uspace(const char *s) {
    size_t n;
    unsigned long c = decode(s, &n);
    if (c < 0x80) return space((unsigned char)c) ? 1 : 0;
    bool yes = c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 ||
               c == 0x202F || c == 0x205F || c == 0x3000;
    return yes ? n : 0;
}

/* str.strip() for any whitespace. */
static const char *ustrip(MdArena *A, const char *s) {
    size_t a = 0, n = strlen(s);
    for (size_t k; a < n && (k = uspace(s + a)); a += k) {}
    size_t b = a, end = a;
    while (b < n) {
        size_t k = uspace(s + b);
        if (k) {
            b += k;
        } else {
            b += char_len(s + b);
            end = b;
        }
    }
    return md_strndup(A, s + a, end - a);
}

/* text[:chars] */
static const char *prefix(MdArena *A, const char *text, size_t chars) {
    return md_strndup(A, text, utf8_prefix(text, chars));
}

static const char *lower_ascii(MdArena *A, const char *s) {
    char *out = md_strdup(A, s);
    for (char *p = out; *p; ++p) *p = (char)tolower((unsigned char)*p);
    return out;
}

static bool istarts(const char *s, const char *prefix_) {
    size_t n = strlen(prefix_);
    for (size_t i = 0; i < n; ++i)
        if (!s[i] || tolower((unsigned char)s[i]) != prefix_[i]) return false;
    return true;
}

static bool iequal(const char *a, const char *b) { return strlen(a) == strlen(b) && istarts(a, b); }

/* `rest[:1].upper() + rest[1:]` */
static const char *capitalized(MdArena *A, const char *s) {
    char *out = md_strdup(A, s);
    out[0] = (char)toupper((unsigned char)out[0]);
    return out;
}

/* ident(): `max value` -> `max_value`. */
static const char *ident(MdArena *A, const char *words) {
    const char *s = ustrip(A, words);
    MdBuf b = {0};
    md_buf_reserve(&b, 0);
    for (size_t i = 0; s[i];) {
        size_t k = uspace(s + i);
        if (k) {
            while ((k = uspace(s + i))) i += k;
            md_buf_putc(&b, '_');
            continue;
        }
        size_t n = char_len(s + i);
        md_buf_putn(&b, s + i, n);
        i += n;
    }
    const char *out = md_buf_take(&b, A);
    md_buf_free(&b);
    return out;
}

/* ------------------------------------------------------------------------------------------------ tokens */

typedef enum { TK_MATH, TK_CODE, TK_ITALIC, TK_STR, TK_NUM, TK_WORD, TK_OP, TK_END } TokKind;

typedef struct {
    TokKind kind;
    const char *text;
    size_t pos;                 /* byte offset in the sentence */
} Tok;

static const char *const OPS2[] = {"!=", "<=", ">=", "==", "->"};
static const char *const OPS1[] = {"-", "+", "−", "×", "·", "/", "^", "=", "≠", "<", "≤", ">", "≥", "(", ")", "[",
                                   "]", "{", "}", ",", ".", ";", ":", "↦", "|", "⌊", "⌋", "∪", "∩", "∖", "▷", "&",
                                   "'"};

static size_t digits(const char *s) {
    size_t n = 0;
    while (isdigit((unsigned char)s[n])) ++n;
    return n;
}

/* The length of an exponent `[eE][-+]?\d+` at s, or 0. */
static size_t exponent(const char *s) {
    if (s[0] != 'e' && s[0] != 'E') return 0;
    size_t k = 1;
    if (s[k] == '-' || s[k] == '+') ++k;
    size_t d = digits(s + k);
    return d ? k + d : 0;
}

/* A quoted string at s with escapes (`"(?:\\.|[^"\\])*"`), or 0. */
static size_t quoted(const char *s, char quote) {
    if (s[0] != quote) return 0;
    size_t i = 1;
    for (;;) {
        if (!s[i]) return 0;
        if (s[i] == quote) return i + 1;
        if (s[i] == '\\') {
            if (!s[i + 1] || s[i + 1] == '\n') return 0;
            i += 1 + char_len(s + i + 1);
            continue;
        }
        i += char_len(s + i);
    }
}

static size_t token_at(const char *s, TokKind *kind) {
    if (s[0] == '$') {
        size_t j = 1;
        while (s[j] && s[j] != '$') ++j;
        if (s[j] == '$' && j > 1) {
            *kind = TK_MATH;
            return j + 1;
        }
    }
    if (s[0] == '`') {
        if (s[1] == '`') {               /* ``.+?`` */
            for (size_t j = 2; s[j] && s[j] != '\n'; ++j)
                if (j > 2 && s[j] == '`' && s[j + 1] == '`') {
                    *kind = TK_CODE;
                    return j + 2;
                }
        }
        size_t j = 1;                    /* `[^`]+` */
        while (s[j] && s[j] != '`') ++j;
        if (s[j] == '`' && j > 1) {
            *kind = TK_CODE;
            return j + 1;
        }
    }
    if (s[0] == '*' && s[1] && s[1] != '*' && s[1] != '\n' && !uspace(s + 1)) {
        size_t j = 1;
        while (s[j] && s[j] != '*' && s[j] != '\n') ++j;
        if (s[j] == '*') {
            *kind = TK_ITALIC;
            return j + 1;
        }
    }
    size_t q = quoted(s, '"');
    if (!q && strncmp(s, "“", 3) == 0) {
        const char *close = strstr(s + 3, "”");
        if (close) q = (size_t)(close - s) + 3;
    }
    if (!q) q = quoted(s, '\'');
    if (q) {
        *kind = TK_STR;
        return q;
    }
    size_t d = digits(s);
    if (d) {
        size_t k = d;
        while (s[k] == '_' && digits(s + k + 1)) k += 1 + digits(s + k + 1);
        if (s[k] == '.') k += 1 + digits(s + k + 1);
        k += exponent(s + k);
        *kind = TK_NUM;
        return k;
    }
    if (s[0] == '.' && digits(s + 1)) {
        size_t k = 1 + digits(s + 1);
        k += exponent(s + k);
        *kind = TK_NUM;
        return k;
    }
    if (isalpha((unsigned char)s[0]) || s[0] == '_') {
        size_t k = 1;
        while (isalnum((unsigned char)s[k]) || s[k] == '_') ++k;
        *kind = TK_WORD;
        return k;
    }
    *kind = TK_OP;
    for (size_t i = 0; i < sizeof OPS2 / sizeof *OPS2; ++i)
        if (strncmp(s, OPS2[i], 2) == 0) return 2;
    for (size_t i = 0; i < sizeof OPS1 / sizeof *OPS1; ++i)
        if (strncmp(s, OPS1[i], strlen(OPS1[i])) == 0) return strlen(OPS1[i]);
    return 0;
}

/* The length of the string, code span, italic name or maths at s, or 0: text whose words and punctuation don't
 * divide a step. */
static size_t literal_at(const char *s) {
    if (!s[0] || (!strchr("\"'`$*", s[0]) && strncmp(s, "“", 3) != 0)) return 0;
    TokKind kind;
    size_t n = token_at(s, &kind);
    return kind <= TK_STR ? n : 0;
}

/* ------------------------------------------------------------------------------------------------ expressions */

enum { P_LAMBDA, P_COND, P_OR, P_AND, P_NOT, P_CMP, P_BOR, P_BAND, P_ADD, P_MUL, P_UNARY, P_POW, P_AS, P_PHRASE,
       P_POSTFIX, P_ATOM };

typedef struct {
    MdArena *A;
    MdErrors *errors;
    bool modern, test;          /* a section of a source 0.2 document; one of its test bodies */
} En;

MD_NORETURN static void raise_at(En *en, int line, const char *message, const char *hint) {
    md_raise(en->errors, md_error(message, line > 0 ? (size_t)line : 0, hint));
}

/* A precedence-climbing parser over one sentence's tokens. */
typedef struct {
    En *en;
    MdArena *A;
    const char *text;
    int line;
    MD_VEC(Tok) toks;
    size_t i;
    int depth;
} Parser;

static void parser_init(Parser *p, En *en, const char *text, int line) {
    memset(p, 0, sizeof *p);
    p->en = en;
    p->A = en->A;
    p->text = text;
    p->line = line;
    for (size_t i = 0; text[i];) {
        size_t k = uspace(text + i);
        if (k) {
            i += k;
            continue;
        }
        TokKind kind;
        size_t n = token_at(text + i, &kind);
        /* `±` and `%` mean something in the numerical comparisons of 0.2 only */
        if (!n && en->modern) n = text[i] == '%' ? 1 : starts(text + i, "±") ? strlen("±") : 0;
        if (!n)
            raise_at(en, line, md_format(en->A, "don't understand `%s`", prefix(en->A, text + i, 12)),
                     en->modern && text[i] == '*' ? "write × to multiply and ^ for a power; *x* in italics is a variable" : NULL);
        md_vec_push(&p->toks, ((Tok){kind, md_strndup(en->A, text + i, n), i}));
        i += n;
    }
    md_vec_push(&p->toks, ((Tok){TK_END, "", strlen(text)}));
}

static const Tok *tok(Parser *p) { return &p->toks.items[p->i]; }

static const Tok *peek_tok(Parser *p, size_t k) {
    size_t at = p->i + k;
    return &p->toks.items[at < p->toks.count ? at : p->toks.count - 1];
}

static bool at(Parser *p, const char *text) {
    const Tok *t = tok(p);
    return (t->kind == TK_WORD || t->kind == TK_OP) && strcmp(t->text, text) == 0;
}

/* The words, NULL-terminated, come next (in any case). */
static bool at_words_v(Parser *p, const char *const *words) {
    for (size_t k = 0; words[k]; ++k) {
        const Tok *t = peek_tok(p, k);
        if (t->kind != TK_WORD || !iequal(t->text, words[k])) return false;
    }
    return true;
}
#define AT_WORDS(p, ...) at_words_v((p), (const char *const[]){__VA_ARGS__, NULL})

static size_t word_count(const char *const *words) {
    size_t n = 0;
    while (words[n]) ++n;
    return n;
}

MD_NORETURN static void pfail(Parser *p, const char *message, const char *hint) {
    const char *shown = prefix(p->A, ustrip(p->A, p->text), 80);
    raise_at(p->en, p->line, md_format(p->A, "in \"%s\": %s", shown, message), hint);
}

static const Tok *take(Parser *p, const char *text) {
    const Tok *t = tok(p);
    if (text && strcmp(t->text, text) != 0)
        pfail(p, *t->text ? md_format(p->A, "expected `%s` here, not `%s`", text, t->text)
                          : md_format(p->A, "expected `%s` here", text), NULL);
    p->i++;
    return t;
}

static void take_words_v(Parser *p, const char *const *words) {
    for (size_t k = 0; words[k]; ++k) {
        const Tok *t = tok(p);
        if (!(t->kind == TK_WORD && iequal(t->text, words[k]))) {
            MdBuf b = {0};
            for (size_t j = 0; words[j]; ++j) md_buf_printf(&b, "%s%s", j ? " " : "", words[j]);
            const char *all = md_buf_take(&b, p->A);
            md_buf_free(&b);
            pfail(p, md_format(p->A, "expected `%s`", all), NULL);
        }
        p->i++;
    }
}
#define TAKE_WORDS(p, ...) take_words_v((p), (const char *const[]){__VA_ARGS__, NULL})

static bool done(Parser *p) { return tok(p)->kind == TK_END; }

static const char *rest(Parser *p) { return p->text + tok(p)->pos; }

static PyNode *expression(Parser *p, int prec);
static PyNode *postfix(Parser *p, PyNode *e);
static PyNode *string_value(Parser *p, const char *raw);

static bool upper_start(const char *w) { return isupper((unsigned char)w[0]) != 0; }

/* `[A-Za-z_]\w*` */
static bool is_name(const char *s) {
    if (!(isalpha((unsigned char)s[0]) || s[0] == '_')) return false;
    for (size_t i = 1; s[i];) {
        size_t n;
        unsigned long c = decode(s + i, &n);
        if (!n || !(c == '_' || (c < 0x80 ? isalnum((int)c) : py_id_continue(c)))) return false;
        i += n;
    }
    return true;
}

/* What is wrong with a name (after ident()), or NULL. The checker reads the lowered code as text, so anything else
 * between the asterisks would be read as code. */
static const char *name_problem(MdArena *A, const char *name, const char *shown) {
    if (!is_name(name)) return md_format(A, "`%s` can't be a name", shown);
    if (py_is_keyword(name)) return md_format(A, "`%s` is a reserved word, not a name", shown);
    return NULL;
}

static const char *name_hint(const char *name) {
    return is_name(name) ? "choose another name" : "a name starts with a letter and holds letters, digits and spaces";
}

static const char *checked_name(Parser *p, const char *name, const char *shown) {
    const char *problem = name_problem(p->A, name, shown);
    if (problem) pfail(p, problem, name_hint(name));
    return name;
}

static const char *name_in(Parser *p, const Tok *t) {
    return checked_name(p, ident(p->A, md_strndup(p->A, t->text + 1, strlen(t->text) - 2)), t->text);
}

const char *md_english_name(MdArena *arena, const char *words) {
    const char *name = ident(arena, words);
    return name_problem(arena, name, name) ? NULL : name;
}

static PyNode *operand(Parser *p) { return expression(p, P_POSTFIX); }

static PyNode *full(Parser *p) {
    PyNode *e = expression(p, 0);
    if (at(p, ",")) {
        Nodes items = {0};
        md_vec_push(&items, e);
        while (at(p, ",")) {
            p->i++;
            md_vec_push(&items, expression(p, 0));
        }
        e = sequence(p->A, PY_Tuple, &items, PY_Load);
    }
    if (!done(p)) pfail(p, md_format(p->A, "didn't expect `%s`", prefix(p->A, rest(p), 30)), NULL);
    return e;
}

static PyNode *parse_expr(En *en, const char *text, int line) {
    Parser p;
    parser_init(&p, en, text, line);
    PyNode *e = full(&p);
    md_vec_free(&p.toks);
    return e;
}

static const char *expr_code(En *en, const char *text, int line) { return unparse(en->A, parse_expr(en, text, line)); }

static void items_until(Parser *p, const char *close, Nodes *items) {
    while (!at(p, close)) {
        md_vec_push(items, expression(p, 0));
        if (!at(p, close)) take(p, ",");
    }
    take(p, close);
}

static PyNode *name_of(Parser *p) {
    const Tok *t = tok(p);
    if (t->kind != TK_ITALIC)
        pfail(p, *t->text ? md_format(p->A, "expected a name in italics, not `%s`", t->text) : "expected a name in italics",
              "write names in italics: *x*");
    p->i++;
    return name_ctx(p->A, name_in(p, t), PY_Store);
}

static PyNode *loop_target(Parser *p) {
    Nodes names = {0};
    md_vec_push(&names, name_of(p));
    while (at(p, ",") || AT_WORDS(p, "and")) {
        p->i++;
        md_vec_push(&names, name_of(p));
    }
    if (names.count == 1) {
        PyNode *one = names.items[0];
        md_vec_free(&names);
        return one;
    }
    return sequence(p->A, PY_Tuple, &names, PY_Store);
}

/* `A to B`, `A down to B`, `... in steps of S` (after `from`): range(...), both ends included. */
static PyNode *range_call(Parser *p) {
    PyNode *start = expression(p, 0);
    bool down = false;
    if (AT_WORDS(p, "down", "to")) {
        p->i += 2;
        down = true;
    } else {
        TAKE_WORDS(p, "to");
    }
    PyNode *end = expression(p, 0);
    PyNode *step = NULL;
    if (at(p, ",") && strcmp(peek_tok(p, 1)->text, "in") == 0) p->i++;
    if (AT_WORDS(p, "in", "steps", "of")) {
        p->i += 3;
        step = expression(p, 0);
    }
    PyNode *r = md_py_name(p->A, "range");
    if (down) {
        PyNode *st = step ? step : const_int(p->A, 1);
        int64_t k;
        PyNode *neg = int_literal(st, &k) ? num(p->A, -k) : md_py_unary(p->A, PY_USub, st);
        PyNode *args[3] = {start, md_english_shift(p->A, end, -1), neg};
        return md_py_call(p->A, r, args, 3);
    }
    PyNode *stop = md_english_shift(p->A, end, 1);
    if (step) {
        PyNode *args[3] = {start, stop, step};
        return md_py_call(p->A, r, args, 3);
    }
    int64_t k;
    if (int_literal(start, &k) && k == 0) return md_py_call(p->A, r, &stop, 1);
    PyNode *args[2] = {start, stop};
    return md_py_call(p->A, r, args, 2);
}

static PyNode *comprehension(Parser *p) {
    PyNode *elt = expression(p, 0);
    TAKE_WORDS(p, "for", "each");
    PyNode *target = loop_target(p);
    PyNode *it;
    if (AT_WORDS(p, "from")) {
        p->i++;
        it = range_call(p);
    } else {
        TAKE_WORDS(p, "in");
        it = expression(p, P_COND + 1);
    }
    PyNode *cond = NULL;
    if (AT_WORDS(p, "where")) {
        p->i++;
        cond = expression(p, P_COND + 1);
    }
    return list_comp(p->A, elt, target, it, cond);
}

static PyNode *lambda_(Parser *p) {
    Nodes params = {0};
    if (AT_WORDS(p, "gives")) {
        p->i++;
    } else {
        TAKE_WORDS(p, "maps");
        for (;;) {
            PyNode *a = node(p->A, PY_arg);
            a->u.arg.arg = name_of(p)->u.Name.id;
            md_vec_push(&params, a);
            if (!(at(p, ",") || AT_WORDS(p, "and"))) break;
            p->i++;
        }
        TAKE_WORDS(p, "to");
    }
    PyNode *body = expression(p, 0);
    PyNode *args = node(p->A, PY_arguments);
    args->u.arguments.args = plist_of(p->A, &params);
    PyNode *n = node(p->A, PY_Lambda);
    n->u.Lambda.args = args;
    n->u.Lambda.body = body;
    return n;
}

static void at_least(Parser *p, const PyNode *e, int64_t least);

/* The amount in `the last 2 items of`; the words after it are taken too. *none: it is a written 0, which has no
 * negative subscript to stand for it. */
static PyNode *amount(Parser *p, bool *none) {
    PyNode *k = expression(p, P_PHRASE);
    at_least(p, k, 0);
    *none = md_english_below(k, 1);
    if (AT_WORDS(p, "items")) TAKE_WORDS(p, "items", "of");
    else TAKE_WORDS(p, "characters", "of");
    return k;
}

/* Words, then `(`: a call such as `all pairs(3)`. */
static bool at_call(Parser *p) {
    size_t k = 0;
    while (peek_tok(p, k)->kind == TK_WORD) ++k;
    return k && peek_tok(p, k)->kind == TK_OP && strcmp(peek_tok(p, k)->text, "(") == 0;
}

/* A phrase that starts with `the`, or NULL for a call whose name does. */
static PyNode *the_phrase(Parser *p) {
    if (AT_WORDS(p, "the", "matrix", "product", "of")) {
        p->i += 4;
        PyNode *args[2];
        args[0] = operand(p);
        TAKE_WORDS(p, "and");
        args[1] = operand(p);
        return md_py_call(p->A, md_py_name(p->A, "matrix_product"), args, 2);
    }
    if (AT_WORDS(p, "the", "matrix") || AT_WORDS(p, "the", "vector")) {
        const char *name = AT_WORDS(p, "the", "matrix") ? "matrix" : "vector";
        p->i += 2;
        return call_name(p->A, name, operand(p));
    }
    if (AT_WORDS(p, "the", "sum", "of")) {
        p->i += 3;
        PyNode *args[2] = {operand(p), NULL};
        if (AT_WORDS(p, "over")) {
            ++p->i;
            if (AT_WORDS(p, "rows")) { args[1] = num(p->A, 0); ++p->i; }
            else if (AT_WORDS(p, "columns")) { args[1] = num(p->A, 1); ++p->i; }
            else if (tok(p)->kind == TK_ITALIC) args[1] = const_str(p->A, name_in(p, take(p, NULL)));
            else pfail(p, "expected a dimension after over", "write rows, columns or a name in italics");
        }
        return md_py_call(p->A, md_py_name(p->A, "tensor_sum"), args, args[1] ? 2 : 1);
    }
    /* input, arguments and files (docs/language.md) */
    if (AT_WORDS(p, "the", "next", "line", "of", "input")) {
        p->i += 5;
        return md_py_call(p->A, md_py_name(p->A, "read_line"), NULL, 0);
    }
    if (AT_WORDS(p, "the", "program", "arguments")) {
        p->i += 3;
        return md_py_call(p->A, md_py_name(p->A, "arguments"), NULL, 0);
    }
    if (AT_WORDS(p, "the", "text", "of", "the", "file")) {
        p->i += 5;
        return call_name(p->A, "read_text", operand(p));
    }
    if (p->en->modern && AT_WORDS(p, "the", "csv", "data", "from")) {
        p->i += 4;
        return call_name(p->A, "read_csv", operand(p));
    }
    if (AT_WORDS(p, "the", "file")) {
        p->i += 2;
        PyNode *path = operand(p);
        if (AT_WORDS(p, "does", "not", "exist")) {
            p->i += 3;
            return md_py_unary(p->A, PY_Not, call_name(p->A, "file_exists", path));
        }
        TAKE_WORDS(p, "exists");
        return call_name(p->A, "file_exists", path);
    }
    if (AT_WORDS(p, "the", "length", "of")) {
        p->i += 3;
        return call_name(p->A, "len", operand(p));
    }
    if (AT_WORDS(p, "the", "list", "of")) {
        p->i += 3;
        return comprehension(p);
    }
    if (AT_WORDS(p, "the", "function", "that")) {
        p->i += 3;
        return lambda_(p);
    }
    if (AT_WORDS(p, "the", "value", "for")) {
        p->i += 3;
        PyNode *key = expression(p, 0);
        TAKE_WORDS(p, "in");
        return md_py_subscript(p->A, operand(p), key);
    }
    if (AT_WORDS(p, "the", "last", "item", "of") || AT_WORDS(p, "the", "last", "character", "of")) {
        p->i += 4;
        return md_py_subscript(p->A, operand(p), num(p->A, -1));
    }
    if (AT_WORDS(p, "the", "last")) {
        p->i += 2;
        bool none;
        PyNode *k = amount(p, &none);
        return md_py_subscript(p->A, operand(p), none ? slice_of(p->A, NULL, k)
                                                      : slice_of(p->A, checked_last(p->A, k), NULL));
    }
    if (AT_WORDS(p, "the", "first")) {
        p->i += 2;
        bool none;
        PyNode *k = amount(p, &none);
        return md_py_subscript(p->A, operand(p), slice_of(p->A, NULL, checked_amount(p->A, k)));
    }
    if (peek_tok(p, 1)->kind == TK_ITALIC && peek_tok(p, 2)->kind == TK_WORD && strcmp(peek_tok(p, 2)->text, "of") == 0) {
        p->i++;
        const char *field = name_in(p, take(p, NULL));
        p->i++;
        return attribute(p->A, operand(p), field);
    }
    if (at_call(p)) return NULL;
    pfail(p, md_format(p->A, "don't understand `%s`", prefix(p->A, rest(p), 30)),
          "fields are written `the *name* of *x*` (the field's name in italics)");
}

/* Positions count from 1 and amounts from 0. A smaller number written in the step is an error here, and a
 * computed one stops the program: a subscript would read it from the other end of the list. */
static void at_least(Parser *p, const PyNode *e, int64_t least) {
    if (md_english_below(e, least))
        pfail(p, md_format(p->A, least ? "`%s` isn't a position: they count from 1" : "`%s` isn't an amount of items",
                           unparse(p->A, e)), NULL);
}

static PyNode *item_phrase(Parser *p) {
    p->i++;
    PyNode *idx = expression(p, 0);
    at_least(p, idx, 1);
    if (AT_WORDS(p, "from", "the", "end", "of")) {
        p->i += 4;
        int64_t k;
        PyNode *at_ = int_literal(idx, &k) ? num(p->A, -k) : call_name(p->A, "checked_from_end", idx);
        return md_py_subscript(p->A, operand(p), at_);
    }
    TAKE_WORDS(p, "of");
    return md_py_subscript(p->A, operand(p), md_english_position(p->A, idx));
}

static PyNode *items_phrase(Parser *p) {
    p->i++;
    PyNode *lo = expression(p, 0);
    at_least(p, lo, 1);
    TAKE_WORDS(p, "to");
    if (AT_WORDS(p, "the", "end", "of")) {
        p->i += 3;
        return md_py_subscript(p->A, operand(p), slice_of(p->A, md_english_position(p->A, lo), NULL));
    }
    PyNode *hi = expression(p, 0);
    at_least(p, hi, 0);
    TAKE_WORDS(p, "of");
    return md_py_subscript(p->A, operand(p), slice_of(p->A, md_english_position(p->A, lo), checked_amount(p->A, hi)));
}

/* The same for `all`. */
static PyNode *all_phrase(Parser *p) {
    if (AT_WORDS(p, "all", "but", "the", "last")) {
        p->i += 4;
        bool none;
        PyNode *k = amount(p, &none);
        return md_py_subscript(p->A, operand(p), slice_of(p->A, NULL, none ? NULL : checked_last(p->A, k)));
    }
    if (AT_WORDS(p, "all", "items", "of")) {
        p->i += 3;
        return md_py_subscript(p->A, operand(p), slice_of(p->A, NULL, NULL));
    }
    if (at_call(p)) return NULL;
    pfail(p, md_format(p->A, "don't understand `%s`", prefix(p->A, rest(p), 30)), NULL);
}

static PyNode *prefix_word(Parser *p, const Tok *t) {
    const char *w = t->text;
    const char *lw = lower_ascii(p->A, w);
    const Tok *next = peek_tok(p, 1);
    if (next->kind == TK_OP && (strcmp(next->text, "(") == 0 || strcmp(next->text, ".") == 0) && upper_start(w)) {
        p->i++;                          /* Item(...), Color.RED: a class, not a phrase */
        return postfix(p, md_py_name(p->A, w));
    }
    if (strcmp(lw, "true") == 0 || strcmp(lw, "false") == 0) {
        p->i++;
        return const_kind(p->A, strcmp(lw, "true") == 0 ? PY_C_TRUE : PY_C_FALSE);
    }
    if (strcmp(lw, "nothing") == 0) {
        p->i++;
        return const_kind(p->A, PY_C_NONE);
    }
    if (strcmp(lw, "not") == 0) {
        p->i++;
        return md_py_unary(p->A, PY_Not, expression(p, P_NOT));
    }
    if (strcmp(lw, "the") == 0 || strcmp(lw, "all") == 0) {
        PyNode *phrase = strcmp(lw, "the") == 0 ? the_phrase(p) : all_phrase(p);
        if (phrase) return phrase;
    }
    if (strcmp(lw, "item") == 0 || strcmp(lw, "character") == 0) return item_phrase(p);
    if (strcmp(lw, "items") == 0 || strcmp(lw, "characters") == 0) return items_phrase(p);
    if ((strcmp(lw, "a") == 0 || strcmp(lw, "an") == 0) && AT_WORDS(p, lw, "copy", "of")) {
        p->i += 3;
        return call_name(p->A, "copy", operand(p));
    }
    /* a call (`gcd(84, 36)`, `is prime(*n*)`), a class member (`Color.RED`) or a class name */
    size_t j = p->i;
    MdBuf joined = {0};
    md_buf_reserve(&joined, 0);
    size_t words = 0;
    while (p->toks.items[j].kind == TK_WORD) {
        md_buf_printf(&joined, "%s%s", words ? "_" : "", p->toks.items[j].text);
        ++words;
        ++j;
        const Tok *o = &p->toks.items[j];
        if (o->kind == TK_OP && (strcmp(o->text, "(") == 0 || strcmp(o->text, ".") == 0)) break;
    }
    const char *callee = md_buf_take(&joined, p->A);
    md_buf_free(&joined);
    const Tok *nxt = &p->toks.items[j];
    if (nxt->kind == TK_OP && strcmp(nxt->text, "(") == 0) {
        p->i = j;
        return postfix(p, md_py_name(p->A, checked_name(p, callee, callee)));
    }
    if (nxt->kind == TK_OP && strcmp(nxt->text, ".") == 0 && words == 1) {
        p->i = j;
        return postfix(p, md_py_name(p->A, w));
    }
    if (upper_start(w) && words >= 1) {
        p->i++;
        return postfix(p, md_py_name(p->A, w));
    }
    pfail(p, md_format(p->A, "don't understand `%s`", w),
          md_format(p->A, "names of variables are written in italics: *%s*", w));
}

static PyNode *prefix_op(Parser *p, const Tok *t) {
    const char *s = t->text;
    if (strcmp(s, "(") == 0) {
        p->i++;
        if (at(p, ")")) {
            p->i++;
            Nodes none = {0};
            return postfix(p, sequence(p->A, PY_Tuple, &none, PY_Load));
        }
        PyNode *first = expression(p, 0);
        if (at(p, ",")) {
            Nodes items = {0};
            md_vec_push(&items, first);
            while (at(p, ",")) {
                p->i++;
                if (at(p, ")")) break;
                md_vec_push(&items, expression(p, 0));
            }
            take(p, ")");
            return postfix(p, sequence(p->A, PY_Tuple, &items, PY_Load));
        }
        take(p, ")");
        return postfix(p, first);
    }
    if (strcmp(s, "[") == 0) {
        p->i++;
        Nodes items = {0};
        items_until(p, "]", &items);
        return postfix(p, sequence(p->A, PY_List, &items, PY_Load));
    }
    if (strcmp(s, "{") == 0) {
        p->i++;
        PyNode *n;
        if (at(p, "}")) {
            p->i++;
            return node(p->A, PY_Dict);
        }
        PyNode *first = expression(p, 0);
        if (at(p, "↦")) {
            p->i++;
            Nodes keys = {0}, values = {0};
            md_vec_push(&keys, first);
            md_vec_push(&values, expression(p, 0));
            while (at(p, ",")) {
                p->i++;
                md_vec_push(&keys, expression(p, 0));
                take(p, "↦");
                md_vec_push(&values, expression(p, 0));
            }
            take(p, "}");
            n = node(p->A, PY_Dict);
            n->u.Dict.keys = plist_of(p->A, &keys);
            n->u.Dict.values = plist_of(p->A, &values);
            return n;
        }
        Nodes items = {0};
        md_vec_push(&items, first);
        while (at(p, ",")) {
            p->i++;
            md_vec_push(&items, expression(p, 0));
        }
        take(p, "}");
        n = node(p->A, PY_Set);
        n->u.Set.elts = plist_of(p->A, &items);
        return n;
    }
    if (strcmp(s, "|") == 0) {
        p->i++;
        PyNode *inner = expression(p, P_BOR + 1);
        take(p, "|");
        return postfix(p, call_name(p->A, "abs", inner));
    }
    if (strcmp(s, "⌊") == 0) {
        p->i++;
        PyNode *inner = expression(p, 0);
        take(p, "⌋");
        if (!(inner->kind == PY_BinOp && inner->u.BinOp.op == PY_Div)) return call_name(p->A, "floor", inner);
        inner->u.BinOp.op = PY_FloorDiv;
        return inner;
    }
    if (strcmp(s, "-") == 0 || strcmp(s, "−") == 0) {
        p->i++;
        return md_py_unary(p->A, PY_USub, expression(p, P_UNARY));
    }
    if (strcmp(s, "+") == 0) {
        p->i++;
        return md_py_unary(p->A, PY_UAdd, expression(p, P_UNARY));
    }
    pfail(p, md_format(p->A, "didn't expect `%s` here", s), NULL);
}

static PyNode *prefix_(Parser *p) {
    const Tok *t = tok(p);
    switch (t->kind) {
    case TK_ITALIC: {
        p->i++;
        return postfix(p, md_py_name(p->A, name_in(p, t)));
    }
    case TK_NUM: {
        p->i++;
        MdBuf b = {0};
        md_buf_reserve(&b, 0);
        for (const char *c = t->text; *c; ++c)
            if (*c != '_') md_buf_putc(&b, *c);
        const char *text = md_buf_take(&b, p->A);
        md_buf_free(&b);
        return postfix(p, md_py_number(p->A, text));
    }
    case TK_STR:
        p->i++;
        return postfix(p, string_value(p, t->text));
    case TK_CODE: {
        p->i++;
        const char *code = md_strip(p->A, md_strip_chars(p->A, t->text, "`"));
        PySyntaxError error;
        PyNode *e = py_parse_expression(p->A, code, &error);
        if (!e) pfail(p, md_format(p->A, "the code `%s` has a syntax error", code), NULL);
        return postfix(p, e);
    }
    case TK_MATH: {
        p->i++;
        const char *error = NULL;
        PyNode *e = md_parse_math(p->A, md_strndup(p->A, t->text + 1, strlen(t->text) - 2), p->en->modern, &error);
        if (!e) pfail(p, md_format(p->A, "in the maths `%s`: %s", t->text, error), NULL);
        return postfix(p, e);
    }
    case TK_OP: return prefix_op(p, t);
    case TK_WORD: return prefix_word(p, t);
    default: break;
    }
    pfail(p, *t->text ? md_format(p->A, "expected a value, not `%s`", t->text) : "expected a value here", NULL);
}

static void call_args(Parser *p, Nodes *args, Nodes *kws) {
    while (!at(p, ")")) {
        size_t j = p->i;
        MdBuf joined = {0};
        md_buf_reserve(&joined, 0);
        size_t words = 0;
        while (p->toks.items[j].kind == TK_WORD) {
            md_buf_printf(&joined, "%s%s", words ? "_" : "", p->toks.items[j].text);
            ++words;
            ++j;
        }
        const char *key = md_buf_take(&joined, p->A);
        md_buf_free(&joined);
        const Tok *o = &p->toks.items[j];
        if (words && o->kind == TK_OP && strcmp(o->text, "=") == 0) {
            p->i = j + 1;
            PyNode *kw = node(p->A, PY_keyword);
            kw->u.keyword.arg = checked_name(p, key, key);
            kw->u.keyword.value = expression(p, 0);
            md_vec_push(kws, kw);
        } else {
            if (kws->count) pfail(p, "arguments given by name come last", NULL);
            md_vec_push(args, expression(p, 0));
        }
        if (!at(p, ")")) take(p, ",");
    }
    take(p, ")");
}

static PyNode *postfix(Parser *p, PyNode *e) {
    for (;;) {
        if (at(p, "(")) {
            p->i++;
            Nodes args = {0}, kws = {0};
            call_args(p, &args, &kws);
            PyNode *c = node(p->A, PY_Call);
            c->u.Call.func = e;
            c->u.Call.args = plist_of(p->A, &args);
            c->u.Call.keywords = plist_of(p->A, &kws);
            e = c;
        } else if (at(p, ".") && peek_tok(p, 1)->kind == TK_WORD) {
            p->i++;
            const char *attr = take(p, NULL)->text;
            e = attribute(p->A, e, checked_name(p, attr, attr));
        } else {
            return e;
        }
    }
}

/* (operator, tokens it takes) when a comparison comes next. */
static bool comparison_op(Parser *p, PyOp *op, size_t *n) {
    static const struct { const char *text; PyOp op; } CMP[] = {
        {"=", PY_Eq}, {"==", PY_Eq}, {"≠", PY_NotEq}, {"!=", PY_NotEq}, {"<", PY_Lt}, {"≤", PY_LtE}, {"<=", PY_LtE},
        {">", PY_Gt}, {"≥", PY_GtE}, {">=", PY_GtE}};
    const Tok *t = tok(p);
    if (t->kind == TK_OP)
        for (size_t i = 0; i < sizeof CMP / sizeof *CMP; ++i)
            if (strcmp(CMP[i].text, t->text) == 0) {
                *op = CMP[i].op;
                *n = 1;
                return true;
            }
    if (t->kind == TK_WORD && strcmp(t->text, "is") == 0) {
        if (AT_WORDS(p, "is", "not", "in")) *op = PY_NotIn, *n = 3;
        else if (AT_WORDS(p, "is", "in")) *op = PY_In, *n = 2;
        else if (AT_WORDS(p, "is", "not", "nothing")) *op = PY_IsNot, *n = 3;
        else if (AT_WORDS(p, "is", "nothing")) *op = PY_Is, *n = 2;
        else
            pfail(p, "after `is`: `is in`, `is not in`, `is nothing` or `is not nothing`",
                  "compare values with =, ≠, <, ≤, >, ≥");
        return true;
    }
    return false;
}

/* The tolerance of a numerical comparison. One written with a minus can never hold. */
static PyNode *tolerance(Parser *p) {
    PyNode *e = expression(p, P_CMP + 1);
    if (e->kind == PY_UnaryOp && e->u.UnaryOp.op == PY_USub && e->u.UnaryOp.operand->kind == PY_Constant)
        pfail(p, "a tolerance can't be negative", "write how far apart the values may be, such as `± 0.01`");
    return e;
}

/* `A is within T of E` and `A is within P% of E` (source 0.2). */
static PyNode *within(Parser *p, PyNode *actual) {
    p->i += 2;
    PyNode *t = tolerance(p);
    bool percent = at(p, "%");
    if (percent) p->i++;
    TAKE_WORDS(p, "of");
    PyNode *args[] = {actual, expression(p, P_CMP + 1), t};
    return md_py_call(p->A, md_py_name(p->A, percent ? "checked_percent" : "checked_close"), args, 3);
}

static PyNode *infix(Parser *p, PyNode *left, int prec) {
    for (;;) {
        const Tok *t = tok(p);
        const char *s = t->text;
        const char *lw = t->kind == TK_WORD ? lower_ascii(p->A, s) : s;
        if (t->kind == TK_WORD && strcmp(lw, "if") == 0 && prec <= P_COND) {
            p->i++;
            PyNode *test = expression(p, P_COND + 1);
            if (at(p, ",")) p->i++;
            TAKE_WORDS(p, "otherwise");
            PyNode *orelse = expression(p, P_COND);
            PyNode *n = node(p->A, PY_IfExp);
            n->u.IfExp.test = test;
            n->u.IfExp.body = left;
            n->u.IfExp.orelse = orelse;
            left = n;
            continue;
        }
        if (t->kind == TK_WORD && strcmp(lw, "copies") == 0 && strcmp(peek_tok(p, 1)->text, "of") == 0 && prec <= P_COND) {
            p->i += 2;
            PyNode *elt = expression(p, 0);
            left = list_comp(p->A, elt, name_ctx(p->A, "_", PY_Store), call_name(p->A, "range", left), NULL);
            continue;
        }
        if (t->kind == TK_WORD && (strcmp(lw, "or") == 0 || strcmp(lw, "and") == 0)) {
            int pr = strcmp(lw, "or") == 0 ? P_OR : P_AND;
            if (pr < prec) return left;
            p->i++;
            PyNode *right = expression(p, pr + 1);
            PyOp op = pr == P_OR ? PY_Or : PY_And;
            if (left->kind == PY_BoolOp && left->u.BoolOp.op == op) {
                PyList *vals = &left->u.BoolOp.values;
                PyNode **items = md_alloc(p->A, (vals->count + 1) * sizeof *items);
                memcpy(items, vals->items, vals->count * sizeof *items);
                items[vals->count] = right;
                vals->items = items;
                vals->count++;
            } else {
                PyNode *n = node(p->A, PY_BoolOp);
                PyNode *pair[2] = {left, right};
                n->u.BoolOp.op = op;
                n->u.BoolOp.values = plist(p->A, pair, 2);
                left = n;
            }
            continue;
        }
        PyOp op;
        size_t n;
        if (p->en->modern && AT_WORDS(p, "is", "within")) {
            if (P_CMP < prec) return left;
            left = within(p, left);
            continue;
        }
        if (comparison_op(p, &op, &n)) {
            if (P_CMP < prec) return left;
            MD_VEC(PyOp) ops = {0};
            Nodes comparators = {0};
            do {
                p->i += n;
                md_vec_push(&ops, op);
                md_vec_push(&comparators, op == PY_Is || op == PY_IsNot ? const_kind(p->A, PY_C_NONE)
                                                                        : expression(p, P_CMP + 1));
            } while (comparison_op(p, &op, &n));
            if (p->en->modern && at(p, "±")) {
                /* `A = E ± T`: A lies from E - T to E + T */
                if (ops.count != 1 || ops.items[0] != PY_Eq)
                    pfail(p, "`±` follows one `=` comparison", "write `Check that *a* = 9.81 ± 0.01.`");
                p->i++;
                PyNode *args[] = {left, comparators.items[0], tolerance(p)};
                left = md_py_call(p->A, md_py_name(p->A, "checked_close"), args, 3);
            } else {
                left = md_py_compare(p->A, left, ops.items, comparators.items, ops.count);
            }
            md_vec_free(&ops);
            md_vec_free(&comparators);
            continue;
        }
        if (t->kind == TK_OP && (strcmp(s, "∪") == 0 || strcmp(s, "∩") == 0)) {
            bool bor = strcmp(s, "∪") == 0;
            int pr = bor ? P_BOR : P_BAND;
            if (pr < prec) return left;
            p->i++;
            left = md_py_binop(p->A, left, bor ? PY_BitOr : PY_BitAnd, expression(p, pr + 1));
            continue;
        }
        if (t->kind == TK_OP && (strcmp(s, "+") == 0 || strcmp(s, "-") == 0 || strcmp(s, "−") == 0 || strcmp(s, "∖") == 0)) {
            if (P_ADD < prec) return left;
            p->i++;
            left = md_py_binop(p->A, left, strcmp(s, "+") == 0 ? PY_Add : PY_Sub, expression(p, P_ADD + 1));
            continue;
        }
        bool mul_op = t->kind == TK_OP && (strcmp(s, "×") == 0 || strcmp(s, "·") == 0 || strcmp(s, "/") == 0);
        if (mul_op || (t->kind == TK_WORD && strcmp(lw, "mod") == 0)) {
            if (P_MUL < prec) return left;
            p->i++;
            PyOp mop = strcmp(lw, "mod") == 0 ? PY_Mod : strcmp(s, "/") == 0 ? PY_Div : PY_Mult;
            left = md_py_binop(p->A, left, mop, expression(p, P_MUL + 1));
            continue;
        }
        if (t->kind == TK_OP && strcmp(s, "^") == 0) {
            if (P_POW < prec) return left;
            p->i++;
            left = md_py_binop(p->A, left, PY_Pow, expression(p, P_UNARY));
            continue;
        }
        if (t->kind == TK_WORD && strcmp(lw, "as") == 0 && P_AS >= prec) {
            static const char *const TEXT[] = {"as", "text", NULL}, *const INT[] = {"as", "a", "whole", "number", NULL},
                                     *const FLOAT[] = {"as", "a", "number", NULL};
            static const struct { const char *const *words; const char *fn; } CONVERSIONS[] = {
                {TEXT, "str"}, {INT, "int"}, {FLOAT, "float"}};
            size_t k = 0;
            while (k < 3 && !at_words_v(p, CONVERSIONS[k].words)) ++k;
            if (k == 3) pfail(p, "`as` converts: `as text`, `as a whole number`, `as a number`", NULL);
            p->i += word_count(CONVERSIONS[k].words);
            left = call_name(p->A, CONVERSIONS[k].fn, left);
            continue;
        }
        return left;
    }
}

static PyNode *expression(Parser *p, int prec) {
    if (p->depth >= NESTING_LIMIT) pfail(p, "the value is nested too deeply", "name a part of it with `Let` first");
    ++p->depth;
    PyNode *left = infix(p, prefix_(p), prec);
    if (!--p->depth && py_too_deep(left))
        pfail(p, "the value has too many operators in a row", "name a part of it with `Let` first");
    return left;
}

/* A placeholder `{...}` in text: a value, optionally `to 2 decimal places`. */
static PyNode *placeholder(Parser *outer, const char *inner) {
    Parser p;
    parser_init(&p, outer->en, inner, outer->line);
    p.depth = outer->depth;
    PyNode *e = expression(&p, 0);
    PyNode *spec = NULL;
    if (AT_WORDS(&p, "to") && peek_tok(&p, 1)->kind == TK_NUM &&
        (strcmp(peek_tok(&p, 2)->text, "decimal") == 0 || strcmp(peek_tok(&p, 2)->text, "decimals") == 0)) {
        p.i++;
        const char *places = take(&p, NULL)->text;
        if (places[digits(places)])
            pfail(&p, md_format(p.A, "`%s` isn't a number of decimal places", places), "write a whole number");
        take(&p, NULL);
        if (AT_WORDS(&p, "places") || AT_WORDS(&p, "place")) p.i++;
        PyNode *part = const_str(p.A, md_format(p.A, ".%sf", places));
        spec = node(p.A, PY_JoinedStr);
        spec->u.JoinedStr.values = plist(p.A, &part, 1);
    }
    if (!done(&p))
        pfail(&p, md_format(p.A, "didn't expect `%s` in a placeholder", prefix(p.A, rest(&p), 30)),
              "placeholders hold a value, optionally `to 2 decimal places`");
    md_vec_free(&p.toks);
    PyNode *n = node(outer->A, PY_FormattedValue);
    n->u.FormattedValue.value = e;
    n->u.FormattedValue.conversion = -1;
    n->u.FormattedValue.format_spec = spec;
    return n;
}

/* Text in quotes, with `{placeholders}`: a str constant, or an f-string when it has placeholders. */
static PyNode *string_value(Parser *p, const char *raw) {
    size_t open = strncmp(raw, "“", 3) == 0 ? 3 : 1;
    size_t close = open == 3 ? 3 : 1;
    const char *body = md_strndup(p->A, raw + open, strlen(raw) - open - close);
    Nodes parts = {0};
    MdBuf buf = {0};
    md_buf_reserve(&buf, 0);
    bool formatted = false;
    size_t n = strlen(body);
    for (size_t i = 0; i < n;) {
        char c = body[i];
        if (c == '\\' && i + 1 < n) {
            char e = body[i + 1];
            const char *mapped = e == 'n' ? "\n" : e == 'r' ? "\r" : e == 't' ? "\t" : e == '\\' ? "\\" : e == '"' ? "\"" : e == '\'' ? "'"
                               : e == '{' ? "{" : e == '}' ? "}" : NULL;
            size_t len = char_len(body + i + 1);
            if (mapped) {
                md_buf_put(&buf, mapped);
            } else {
                md_buf_putc(&buf, '\\');
                md_buf_putn(&buf, body + i + 1, len);
            }
            i += 1 + len;
            continue;
        }
        if ((c == '{' || c == '}') && body[i + 1] == c) {
            md_buf_putc(&buf, c);
            i += 2;
            continue;
        }
        if (c == '{') {
            int depth = 1;
            size_t j = i + 1;
            char inq = 0;
            while (j < n && depth) {
                char ch = body[j];
                if (inq) {
                    if (ch == '\\') ++j;
                    else if (ch == inq) inq = 0;
                } else if (ch == '\'' || ch == '"') {
                    inq = ch;
                } else if (ch == '{') {
                    ++depth;
                } else if (ch == '}') {
                    --depth;
                }
                ++j;
            }
            if (depth) pfail(p, "a `{` in the text has no `}`", "write {{ for a brace in the text");
            if (buf.length) {
                md_vec_push(&parts, const_str(p->A, md_buf_take(&buf, p->A)));
                md_buf_clear(&buf);
            }
            md_vec_push(&parts, placeholder(p, md_strndup(p->A, body + i + 1, j - 1 - (i + 1))));
            formatted = true;
            i = j;
            continue;
        }
        size_t len = char_len(body + i);
        md_buf_putn(&buf, body + i, len);
        i += len;
    }
    if (buf.length) md_vec_push(&parts, const_str(p->A, md_buf_take(&buf, p->A)));
    md_buf_free(&buf);
    if (!formatted) {
        MdBuf all = {0};
        md_buf_reserve(&all, 0);
        for (size_t i = 0; i < parts.count; ++i) md_buf_put(&all, parts.items[i]->u.Constant.text);
        md_vec_free(&parts);
        const char *text = md_buf_take(&all, p->A);
        md_buf_free(&all);
        return const_str(p->A, text);
    }
    PyNode *j = node(p->A, PY_JoinedStr);
    j->u.JoinedStr.values = plist_of(p->A, &parts);
    return j;
}

/* ------------------------------------------------------------------------------------------------ statements */

/* A numbered step: its line, its text and the steps under it. */
typedef struct Step Step;
typedef MD_VEC(Step *) Steps_;
struct Step {
    size_t line, last_line;
    const char *text;
    Steps_ kids;
    size_t indent, content;
};

typedef struct {
    size_t line, depth;
    const char *text;
} Frag;

/* Numbered steps -> Python lines on the steps' own line numbers. */
typedef struct {
    En *en;
    size_t first;               /* the line of the generated code's line 1 */
    MD_VEC(Frag) frags;
} Lines;

static void add(Lines *s, size_t line, size_t depth, const char *text) { md_vec_push(&s->frags, ((Frag){line, depth, text})); }

MD_NORETURN static void step_error(Lines *s, size_t line, const char *message, const char *hint) {
    raise_at(s->en, (int)line, message, hint);
}

/* A step without its comment (`▷ ...`, to the end of the step). */
static const char *strip_comment(MdArena *A, const char *text) {
    for (size_t i = 0; text[i];) {
        if (strncmp(text + i, "▷", 3) == 0) return ustrip(A, md_strndup(A, text, i));
        size_t n = text[i] == '*' || text[i] == '$' ? 0 : literal_at(text + i);
        i += n ? n : char_len(text + i);
    }
    return ustrip(A, text);
}

/* Splits at the word `word` outside brackets, quotes, italics and maths: (before, after). */
static bool split_word(MdArena *A, const char *text, const char *word, bool last, const char **before, const char **after) {
    size_t n = strlen(word), len = strlen(text);
    long found = -1;
    int depth = 0;
    for (size_t i = 0; i < len;) {
        char c = text[i];
        size_t literal = literal_at(text + i);
        if (literal) {
            i += literal;
            continue;
        }
        if (c == '(' || c == '[' || c == '{') {
            ++depth;
        } else if (c == ')' || c == ']' || c == '}') {
            --depth;
        } else if (depth == 0 && i + n <= len && istarts(text + i, word) && (i == 0 || text[i - 1] == ' ') &&
                   (i + n == len || text[i + n] == ' ')) {
            /* `item 1 from the end of *xs*` is one value */
            bool from_the_end = strcmp(word, "from") == 0 && istarts(text + i + n, " the end of ");
            if (!from_the_end && (found < 0 || last)) found = (long)i;
        }
        i += char_len(text + i);
    }
    if (found < 0) return false;
    *before = ustrip(A, md_strndup(A, text, (size_t)found));
    *after = ustrip(A, text + found + n);
    return true;
}

static const char *receiver(En *en, const PyNode *e) {
    const char *s = unparse(en->A, e);
    bool plain = e->kind == PY_Name || e->kind == PY_Attribute || e->kind == PY_Subscript || e->kind == PY_Call;
    return plain ? s : md_format(en->A, "(%s)", s);
}

static const char *simple(Lines *s, const char *body, size_t line);
static void block(Lines *s, const Steps_ *items, size_t depth);

/* `Let *x*, *y* be ...`: the names. */
static const char *let_names(Lines *s, const char *text, size_t line) {
    MdArena *A = s->en->A;
    PyNode *t = parse_expr(s->en, text, (int)line);
    const PyList *names = NULL;
    if (t->kind == PY_Tuple) {
        names = &t->u.List.elts;
        for (size_t i = 0; i < names->count; ++i)
            if (names->items[i]->kind != PY_Name) step_error(s, line, "`Let` names new variables", NULL);
    } else if (t->kind == PY_BoolOp && t->u.BoolOp.op == PY_And) {
        bool all = true;
        for (size_t i = 0; i < t->u.BoolOp.values.count; ++i) all = all && t->u.BoolOp.values.items[i]->kind == PY_Name;
        if (all) names = &t->u.BoolOp.values;
    }
    if (names) {
        MdBuf b = {0};
        for (size_t i = 0; i < names->count; ++i) md_buf_printf(&b, "%s%s", i ? ", " : "", names->items[i]->u.Name.id);
        const char *out = md_buf_take(&b, A);
        md_buf_free(&b);
        return out;
    }
    if (t->kind != PY_Name)
        step_error(s, line, md_format(A, "`Let` names a new variable: `%s` isn't a name in italics", ustrip(A, text)),
                   "use `Set ... to ...` to change a field or an item");
    return t->u.Name.id;
}

static const char *place_code(Lines *s, const char *body, const PyNode *t, const char *shown, size_t line) {
    MdArena *A = s->en->A;
    if (t->kind != PY_Name && t->kind != PY_Attribute && t->kind != PY_Subscript)
        step_error(s, line, md_format(A, "in \"%s\": `%s` can't be set", prefix(A, body, 60), shown),
                   "set a name (*x*), a field (the *f* of *x*) or an item (item 1 of *xs*)");
    return unparse(A, t);
}

/* What `Set`, `Increase` and the rest change: a name, a field, an item, or (for `Set`) several. */
static const char *target_code(Lines *s, const char *body, const char *text, size_t line, bool several) {
    MdArena *A = s->en->A;
    PyNode *t = parse_expr(s->en, text, (int)line);
    if (t->kind != PY_Tuple) return place_code(s, body, t, ustrip(A, text), line);
    if (!several)
        step_error(s, line, md_format(A, "in \"%s\": this step changes one thing, not `%s`", prefix(A, body, 60),
                                      ustrip(A, text)), "write a step for each");
    MdBuf b = {0};
    for (size_t i = 0; i < t->u.List.elts.count; ++i) {
        const PyNode *e = t->u.List.elts.items[i];
        md_buf_printf(&b, "%s%s", i ? ", " : "", place_code(s, body, e, unparse(A, e), line));
    }
    const char *out = md_buf_take(&b, A);
    md_buf_free(&b);
    return out;
}

/* `C, S` after `If`: the condition and the statement. */
static const char *inline_if(Lines *s, const char *text, size_t line, const char **stmt) {
    MdArena *A = s->en->A;
    Parser p;
    parser_init(&p, s->en, text, (int)line);
    PyNode *cond = expression(&p, 0);
    if (!at(&p, ","))
        step_error(s, line, md_format(A, "in \"If %s\": expected `,` and then what to do", prefix(A, text, 60)),
                   "e.g. `If *x* < 0, return 0.` or end with `:` and put the steps under it");
    p.i++;
    const char *r = ustrip(A, rest(&p));
    md_vec_free(&p.toks);
    *stmt = simple(s, capitalized(A, r), line);
    return unparse(A, cond);
}

/* The parts of a `Let *x*, T, be E` step (case ignored), or false. Commas inside values and brackets don't count. */
static bool let_typed(MdArena *A, const char *body, const char **name, const char **type, const char **value) {
    size_t n = strlen(body), comma = 0;
    int depth = 0;
    for (size_t i = 4; i < n;) {                    /* after `let ` */
        size_t literal = literal_at(body + i);
        if (literal) {
            i += literal;
            continue;
        }
        char c = body[i];
        depth += c == '(' || c == '[' || c == '{';
        depth -= c == ')' || c == ']' || c == '}';
        if (depth == 0 && c == ',' && body[i + 1] == ' ') {
            if (!comma) {
                if (i == 4) return false;
                comma = i;
            } else if (i > comma + 2 && istarts(body + i + 2, "be ") && body[i + 5]) {
                *name = md_strndup(A, body + 4, comma - 4);
                *type = md_strndup(A, body + comma + 2, i - comma - 2);
                *value = md_strdup(A, body + i + 5);
                return true;
            }
        }
        i += char_len(body + i);
    }
    return false;
}

static const char *const AUG[][3] = {{"increase", "+=", "by"}, {"decrease", "-=", "by"}, {"multiply", "*=", "by"},
                                     {"divide", "/=", "by"}, {"reduce", "%=", "mod"}, {"raise", "**=", "to the power"}};
static const char *const VERBS[][3] = {{"append", "append", "to"}, {"add", "add", "to"}, {"remove", "remove", "from"},
                                       {"discard", "discard", "from"}};

/* `"(?:\\.|[^"\\])*"` matches the whole text. */
static bool whole_string(const char *s) {
    size_t q = quoted(s, '"');
    return q && !s[q];
}

/* The label after `Go on to the next`: words and names that say what comes next. It has no effect, so a condition or
 * a second action written there is an error rather than text to skip. */
static void next_label(Lines *s, const char *body, const char *label, size_t line) {
    static const char *const JOINS[] = {"if", "when", "unless", "while", "until", "and", "or", "then", "otherwise"};
    Parser p;
    parser_init(&p, s->en, label, (int)line);
    bool ok = !*label || uspace(label);
    for (; ok && !done(&p); ++p.i) {
        ok = tok(&p)->kind == TK_WORD || tok(&p)->kind == TK_ITALIC;
        for (size_t i = 0; ok && i < sizeof JOINS / sizeof *JOINS; ++i) ok = !iequal(tok(&p)->text, JOINS[i]);
    }
    md_vec_free(&p.toks);
    if (!ok)
        step_error(s, line, md_format(s->en->A, "in \"%s\": only a name follows `the next`", prefix(s->en->A, body, 60)),
                   "put a condition first: `If *i* = 2, go on to the next *i*.`");
}

/* One sentence without its final period -> one line of code. */
/* The condition of a `Check that` step. A test may also state the error a call stops with:
 * `Check that f(0) raises "message".` */
static const char *checked(En *en, const char *text, int line) {
    if (!en->modern) return expr_code(en, text, line);
    MdArena *A = en->A;
    Parser p;
    parser_init(&p, en, text, line);
    PyNode *e = expression(&p, 0);
    if (AT_WORDS(&p, "raises")) {
        if (!en->test) pfail(&p, "`raises` is for tests", "use `Try:` and `If that fails with error *e*:` in a program");
        if (e->kind != PY_Call) pfail(&p, "only a call can raise an error", "write `Check that f(0) raises \"message\".`");
        p.i++;
        PyNode *args[] = {e, expression(&p, 0)};
        e = md_py_call(A, md_py_name(A, "raises"), args, 2);
    }
    if (!done(&p)) pfail(&p, md_format(A, "didn't expect `%s`", prefix(A, rest(&p), 30)), NULL);
    const char *code = unparse(A, e);
    md_vec_free(&p.toks);
    return code;
}

static const char *simple(Lines *s, const char *body, size_t line) {
    En *en = s->en;
    MdArena *A = en->A;
    int ln = (int)line;
    const char *low = lower_ascii(A, body);
    const char *a, *b, *c;
    /* Each part is read in a statement of its own, in the order of the sentence, so the first mistake is the one
     * reported. As arguments of one call, their order would depend on the C compiler. */
    const char *to, *value;
    if (en->modern && istarts(low, "raise \"")) return md_format(A, "raise Error(%s)", expr_code(en, body + 6, ln));
    if (istarts(body, "let ")) {
        if (let_typed(A, body, &a, &b, &c)) {
            to = target_code(s, body, a, line, false);
            const char *type = md_english_parse_type(A, en->errors, b, ln, NULL);
            value = expr_code(en, c, ln);
            return md_format(A, "%s: %s = %s", to, type, value);
        }
        if (!split_word(A, body + 4, "be", false, &a, &b))
            step_error(s, line, md_format(A, "in \"%s\": write `Let *x* be ...`", prefix(A, body, 60)), NULL);
        to = let_names(s, a, line);
        value = expr_code(en, b, ln);
        return md_format(A, "%s = %s", to, value);
    }
    if (istarts(body, "set ")) {
        if (!split_word(A, body + 4, "to", false, &a, &b))
            step_error(s, line, md_format(A, "in \"%s\": write `Set *x* to ...`", prefix(A, body, 60)), NULL);
        to = target_code(s, body, a, line, true);
        value = expr_code(en, b, ln);
        return md_format(A, "%s = %s", to, value);
    }
    if (istarts(body, "write ")) {
        /* `Write E to the file F.` -> write_text(F, E) */
        if (!split_word(A, body + 6, "to the file", true, &a, &b))
            step_error(s, line, md_format(A, "in \"%s\": write `Write *text* to the file *path*.`", prefix(A, body, 60)),
                       NULL);
        value = expr_code(en, a, ln);
        to = expr_code(en, b, ln);
        return md_format(A, "write_text(%s, %s)", to, value);
    }
    const char *space_at = strchr(low, ' ');
    const char *first = space_at ? md_strndup(A, low, (size_t)(space_at - low)) : low;
    for (size_t i = 0; i < sizeof AUG / sizeof *AUG; ++i) {
        if (strcmp(first, AUG[i][0]) != 0) continue;
        const char *op = AUG[i][1], *word = AUG[i][2];
        const char *rest_ = body + strlen(first);
        if (strcmp(first, "divide") == 0) {
            /* `,\s*rounding down$` */
            size_t n = strlen(rest_);
            if (n >= 13 && iequal(rest_ + n - 13, "rounding down")) {
                size_t k = n - 13;
                while (k && space((unsigned char)rest_[k - 1])) --k;
                if (k && rest_[k - 1] == ',') {
                    rest_ = md_strndup(A, rest_, k - 1);
                    op = "//=";
                }
            }
        }
        if (!split_word(A, rest_, word, false, &a, &b))
            step_error(s, line, md_format(A, "in \"%s\": write `%s *x* %s ...`", prefix(A, body, 60),
                                          capitalized(A, first), word), NULL);
        to = target_code(s, body, a, line, false);
        value = expr_code(en, b, ln);
        return md_format(A, "%s %s %s", to, op, value);
    }
    if (strcmp(first, "extend") == 0) {
        if (!split_word(A, body + strlen(first), "with", false, &a, &b))
            step_error(s, line, "write `Extend *xs* with *more*`", NULL);
        to = receiver(en, parse_expr(en, a, ln));
        value = expr_code(en, b, ln);
        return md_format(A, "%s.extend(%s)", to, value);
    }
    for (size_t i = 0; i < sizeof VERBS / sizeof *VERBS; ++i) {
        if (strcmp(first, VERBS[i][0]) != 0) continue;
        if (!split_word(A, body + strlen(first), VERBS[i][2], true, &a, &b))
            step_error(s, line, md_format(A, "in \"%s\": write `%s ... %s *x*`", prefix(A, body, 60),
                                          capitalized(A, first), VERBS[i][2]), NULL);
        value = expr_code(en, a, ln);
        to = receiver(en, parse_expr(en, b, ln));
        return md_format(A, "%s.%s(%s)", to, VERBS[i][1], value);
    }
    if (strcmp(first, "insert") == 0) {
        /* `insert (.+) into (.+) at position (.+)`, greedy */
        size_t n = strlen(body);
        long into = -1, pos = -1;
        for (size_t i = n; i-- > 8 && into < 0;) {
            if (!istarts(body + i, " into ")) continue;
            for (size_t j = n; j-- > i + 7;) {
                if (istarts(body + j, " at position ") && j + 13 < n) {
                    into = (long)i;
                    pos = (long)j;
                    break;
                }
            }
        }
        if (into < 0 || !istarts(body, "insert "))
            step_error(s, line, md_format(A, "in \"%s\": write `Insert ... into *xs* at position 1`", prefix(A, body, 60)),
                       NULL);
        const char *item = md_strndup(A, body + 7, (size_t)into - 7);
        const char *list = md_strndup(A, body + into + 6, (size_t)(pos - into - 6));
        value = expr_code(en, item, ln);
        to = receiver(en, parse_expr(en, list, ln));
        PyNode *place = parse_expr(en, body + pos + 13, ln);
        if (md_english_below(place, 1))
            step_error(s, line, md_format(A, "in \"%s\": `%s` isn't a position: they count from 1", prefix(A, body, 60),
                                          unparse(A, place)), NULL);
        PyNode *at_ = md_english_position(A, place);
        return md_format(A, "%s.insert(%s, %s)", to, unparse(A, at_), value);
    }
    if (istarts(low, "clear ") || istarts(low, "sort ") || istarts(low, "reverse "))
        return md_format(A, "%s.%s()", receiver(en, parse_expr(en, body + strlen(first) + 1, ln)), first);
    if (istarts(low, "return") && !word((unsigned char)low[6])) {
        const char *r = ustrip(A, body + 6);
        return *r ? md_format(A, "return %s", expr_code(en, r, ln)) : "return";
    }
    if (strcmp(low, "print an empty line") == 0) return "print()";
    if (istarts(low, "print ")) {
        Parser p;
        parser_init(&p, en, body + 6, ln);
        MdBuf args = {0};
        md_buf_put(&args, unparse(A, expression(&p, 0)));
        while (at(&p, ",")) {
            p.i++;
            md_buf_printf(&args, ", %s", unparse(A, expression(&p, 0)));
        }
        if (!done(&p))
            pfail(&p, md_format(A, "didn't expect `%s`", prefix(A, rest(&p), 30)), "separate the values with commas");
        md_vec_free(&p.toks);
        const char *out = md_format(A, "print(%s)", args.data);
        md_buf_free(&args);
        return out;
    }
    if (strcmp(low, "stop the loop") == 0) return "break";
    if (istarts(low, "go on to the next") || istarts(low, "skip to the next")) {
        next_label(s, body, body + (low[0] == 'g' ? 17 : 16), line);
        return "continue";
    }
    if (strcmp(low, "do nothing") == 0) return "pass";
    if (istarts(low, "check that ")) {
        const char *r = body + 11;
        /* `(.+);\s*otherwise stop with (.+)$`, greedy */
        size_t n = strlen(r);
        for (size_t i = n; i-- > 1;) {
            if (r[i] != ';') continue;
            size_t k = i + 1;
            for (size_t w; (w = uspace(r + k));) k += w;
            if (istarts(r + k, "otherwise stop with ") && r[k + 20]) {
                const char *test = checked(en, md_strndup(A, r, i), ln);
                value = expr_code(en, r + k + 20, ln);
                return md_format(A, "assert %s, %s", test, value);
            }
        }
        return md_format(A, "assert %s", checked(en, r, ln));
    }
    if (istarts(low, "stop with the error ")) return md_format(A, "raise Error(%s)", expr_code(en, body + 20, ln));
    if (istarts(low, "stop with ")) return md_format(A, "raise %s", expr_code(en, body + 10, ln));
    if (istarts(low, "call ")) {
        PyNode *call = parse_expr(en, body + 5, ln);
        if (call->kind != PY_Call)
            step_error(s, line, md_format(A, "in \"%s\": `Call` is followed by a call, like `Call *b*.reset()`",
                                          prefix(A, body, 60)), NULL);
        return unparse(A, call);
    }
    size_t n = strlen(body), ticks = 0;
    for (size_t i = 0; i < n; ++i) ticks += body[i] == '`';
    if (n >= 2 && body[0] == '`' && body[n - 1] == '`' && ticks == 2) {
        const char *code = md_strndup(A, body + 1, n - 2);
        PySyntaxError error;
        if (!py_parse(A, code, &error)) step_error(s, line, md_format(A, "the code `%s` has a syntax error", code), NULL);
        if (strchr(code, '\n')) step_error(s, line, "code in a step is one line", NULL);
        return code;
    }
    if (whole_string(ustrip(A, body))) return expr_code(en, body, ln);
    step_error(s, line, md_format(A, "don't understand the step \"%s.\"", prefix(A, body, 70)),
               "steps start with Let, Set, Increase, If, While, For, Return, Print, Append, Call, ... "
               "(see the English reference)");
}

/* `if that fails(?: with (?:an |the )?error \*([^*]+)\*)?`: false when it doesn't match; *name is NULL without
 * a variable. */
static bool if_that_fails(MdArena *A, const char *text, const char **name) {
    *name = NULL;
    if (!istarts(text, "if that fails")) return false;
    const char *r = text + 13;
    if (!*r) return true;
    if (!istarts(r, " with ")) return false;
    r += 6;
    if (istarts(r, "an ")) r += 3;
    else if (istarts(r, "the ")) r += 4;
    if (!istarts(r, "error *")) return false;
    r += 7;
    const char *end = strchr(r, '*');
    if (!end || end == r || end[1]) return false;
    *name = md_strndup(A, r, (size_t)(end - r));
    return true;
}

/* Whether any of the steps is more than a comment. */
static bool has_action(MdArena *A, const Steps_ *steps) {
    for (size_t i = 0; i < steps->count; ++i)
        if (*strip_comment(A, steps->items[i]->text)) return true;
    return false;
}

/* What a step leaves open for the next one: `Otherwise` after an `If`, `If that fails` after a `Try`. */
typedef enum { OPEN_NOTHING, OPEN_IF, OPEN_TRY } Open;

static Open opener(Lines *s, size_t line, const char *text, const Step *it, size_t depth, Open open) {
    En *en = s->en;
    MdArena *A = en->A;
    int ln = (int)line;
    const Steps_ *kids = &it->kids;
    if (!has_action(A, kids))
        step_error(s, line, md_format(A, "in \"%s:\": the steps that belong to it go under it, indented", prefix(A, text, 60)),
                   istarts(text, "depending on") ? "its cases are `In case Color.RED:` or `In case anything else:`" : NULL);
    if (istarts(text, "otherwise")) {
        if (open != OPEN_IF) step_error(s, line, "`Otherwise` follows an `If` step", NULL);
        const char *r = text + 9;
        while (*r == ',' || *r == ' ') ++r;
        r = ustrip(A, r);
        if (istarts(r, "if ")) {
            add(s, line, depth, md_format(A, "elif %s:", expr_code(en, r + 3, ln)));
            block(s, kids, depth + 1);
            return OPEN_IF;
        }
        if (*r) step_error(s, line, md_format(A, "in \"%s\": write `Otherwise:` or `Otherwise, if ...:`", text), NULL);
        add(s, line, depth, "else:");
        block(s, kids, depth + 1);
        return OPEN_NOTHING;
    }
    if (istarts(text, "if that fails")) {
        const char *name;
        if (open != OPEN_TRY) step_error(s, line, "`If that fails` follows a `Try` step", NULL);
        if (!if_that_fails(A, text, &name))
            step_error(s, line, md_format(A, "in \"%s\": write `If that fails:` or `If that fails with error *e*:`", text),
                       NULL);
        const char *problem = name ? name_problem(A, ident(A, name), name) : NULL;
        if (problem) step_error(s, line, problem, name_hint(ident(A, name)));
        add(s, line, depth, name ? md_format(A, "except Error as %s:", ident(A, name)) : "except Error:");
        block(s, kids, depth + 1);
        return OPEN_NOTHING;
    }
    if (istarts(text, "if ")) {
        add(s, line, depth, md_format(A, "if %s:", expr_code(en, text + 3, ln)));
        block(s, kids, depth + 1);
        return OPEN_IF;
    }
    if (istarts(text, "while ")) {
        add(s, line, depth, md_format(A, "while %s:", expr_code(en, text + 6, ln)));
        block(s, kids, depth + 1);
        return OPEN_NOTHING;
    }
    if (istarts(text, "for ")) {
        Parser p;
        parser_init(&p, en, text + 4, ln);
        if (AT_WORDS(&p, "each")) p.i++;
        PyNode *target = loop_target(&p);
        PyNode *iter;
        if (AT_WORDS(&p, "from")) {
            p.i++;
            iter = range_call(&p);
        } else {
            TAKE_WORDS(&p, "in");
            iter = expression(&p, 0);
        }
        if (!done(&p)) pfail(&p, md_format(A, "didn't expect `%s`", prefix(A, rest(&p), 30)), NULL);
        md_vec_free(&p.toks);
        add(s, line, depth, md_format(A, "for %s in %s:", unparse(A, target), unparse(A, iter)));
        block(s, kids, depth + 1);
        return OPEN_NOTHING;
    }
    size_t n = strlen(text);
    if (istarts(text, "repeat ") && n > 13 && iequal(text + n - 6, " times")) {
        const char *count = md_strndup(A, text + 7, n - 13);
        add(s, line, depth, md_format(A, "for _ in range(%s):", expr_code(en, count, ln)));
        block(s, kids, depth + 1);
        return OPEN_NOTHING;
    }
    if (iequal(text, "try")) {
        add(s, line, depth, "try:");
        block(s, kids, depth + 1);
        return OPEN_TRY;
    }
    if (istarts(text, "depending on ")) {
        add(s, line, depth, md_format(A, "match %s:", expr_code(en, text + 13, ln)));
        for (size_t i = 0; i < kids->count; ++i) {
            const Step *k = kids->items[i];
            const char *kt = strip_comment(A, k->text);
            if (!*kt) continue;
            size_t kn = strlen(kt);
            if (!(istarts(kt, "in case ") && kn > 9 && kt[kn - 1] == ':'))
                step_error(s, k->line, md_format(A, "in \"%s\": the cases of `Depending on` are `In case ...:` steps",
                                                 prefix(A, kt, 60)), "e.g. `In case Color.RED:` or `In case anything else:`");
            const char *pat = ustrip(A, md_strndup(A, kt + 8, kn - 9));
            const char *pt;
            if (iequal(pat, "anything else")) {
                pt = "_";
            } else {
                /* re.split(r"\s+or\s+|,\s*", pat) */
                MdBuf alts = {0};
                md_buf_reserve(&alts, 0);
                size_t start = 0, count = 0, pn = strlen(pat);
                for (size_t j = 0; j <= pn;) {
                    size_t cut = 0, skip = 0;
                    if (j == pn) {
                        cut = 1;
                    } else if (pat[j] == ',') {
                        cut = 1, skip = 1;
                        while (pat[j + skip] && uspace(pat + j + skip)) skip += uspace(pat + j + skip);
                    } else if (uspace(pat + j)) {
                        size_t w = j;
                        while (pat[w] && uspace(pat + w)) w += uspace(pat + w);
                        if (strncmp(pat + w, "or", 2) == 0 && uspace(pat + w + 2)) {
                            size_t e = w + 2;
                            while (pat[e] && uspace(pat + e)) e += uspace(pat + e);
                            cut = 1, skip = e - j;
                        }
                    }
                    if (cut) {
                        if (j > start) {
                            md_buf_printf(&alts, "%s%s", count ? " | " : "",
                                          expr_code(en, md_strndup(A, pat + start, j - start), (int)k->line));
                            ++count;
                        }
                        if (j == pn) break;
                        j += skip;
                        start = j;
                        continue;
                    }
                    j += char_len(pat + j);
                }
                pt = md_buf_take(&alts, A);
                md_buf_free(&alts);
            }
            add(s, k->line, depth + 1, md_format(A, "case %s:", pt));
            if (!has_action(A, &k->kids))
                step_error(s, k->line, md_format(A, "in \"%s\": the steps for this case go under it", kt), NULL);
            block(s, &k->kids, depth + 2);
        }
        return OPEN_NOTHING;
    }
    step_error(s, line, md_format(A, "don't understand the step \"%s:\"", prefix(A, text, 60)),
               "steps with their own steps: If ...:, Otherwise:, While ...:, For each *x* in ...:, "
               "For *i* from A to B:, Try:, If that fails:, Depending on ...:");
}

static Open step(Lines *s, const Step *it, size_t depth, Open open) {
    MdArena *A = s->en->A;
    size_t line = it->line;
    const char *text = strip_comment(A, it->text);
    if (!*text) return open;          /* a comment */
    size_t n = strlen(text);
    if (text[n - 1] == ':') return opener(s, line, ustrip(A, md_strndup(A, text, n - 1)), it, depth, open);
    if (it->kids.count)
        step_error(s, line, md_format(A, "in \"%s\": only a step that ends with `:` has steps under it", prefix(A, text, 60)),
                   "end the step with a colon, or move the nested steps out");
    if (text[n - 1] != '.')
        step_error(s, line, md_format(A, "in \"%s\": a step ends with `.` (or `:` before its own steps)", prefix(A, text, 60)),
                   NULL);
    const char *body = ustrip(A, md_strndup(A, text, n - 1));
    const char *stmt;
    if (istarts(body, "otherwise, ")) {
        if (open != OPEN_IF) step_error(s, line, "`Otherwise` follows an `If` step", NULL);
        const char *r = body + 11;
        if (istarts(r, "if ")) {
            const char *cond = inline_if(s, r + 3, line, &stmt);
            add(s, line, depth, md_format(A, "elif %s: %s", cond, stmt));
            return OPEN_IF;
        }
        add(s, line, depth, md_format(A, "else: %s", simple(s, capitalized(A, r), line)));
        return OPEN_NOTHING;
    }
    if (istarts(body, "if ") && !istarts(body, "if that fails")) {
        const char *cond = inline_if(s, body + 3, line, &stmt);
        add(s, line, depth, md_format(A, "if %s: %s", cond, stmt));
        return OPEN_IF;
    }
    add(s, line, depth, simple(s, body, line));
    return OPEN_NOTHING;
}

static void block(Lines *s, const Steps_ *items, size_t depth) {
    if (depth > NESTING_LIMIT) step_error(s, items->items[0]->line, "the steps are nested too deeply", "move some into a function");
    MdArena *A = s->en->A;
    Open open = OPEN_NOTHING;
    for (size_t i = 0; i < items->count; ++i) {
        const Step *it = items->items[i];
        open = step(s, it, depth, open);
        if (open != OPEN_TRY || !*strip_comment(A, it->text)) continue;
        size_t next = i + 1;
        while (next < items->count && !*strip_comment(A, items->items[next]->text)) ++next;
        if (next == items->count || !istarts(strip_comment(A, items->items[next]->text), "if that fails"))
            step_error(s, it->line, "`Try` needs an `If that fails` step after it", NULL);
    }
}

static const char *lines_code(Lines *s) {
    MdArena *A = s->en->A;
    MD_VEC(const char *) out = {0};
    for (size_t f = 0; f < s->frags.count; ++f) {
        const Frag *fr = &s->frags.items[f];
        size_t idx = fr->line - s->first;
        MdBuf b = {0};
        md_buf_reserve(&b, 0);
        for (size_t d = 0; d < fr->depth; ++d) md_buf_put(&b, "    ");
        md_buf_put(&b, fr->text);
        const char *text = md_buf_take(&b, A);
        md_buf_free(&b);
        if (idx < out.count) {
            if (idx == out.count - 1 && !*ustrip(A, out.items[out.count - 1])) {
                out.items[out.count - 1] = text;
                continue;
            }
            raise_at(s->en, (int)fr->line, "two statements on one line", "put each step on its own line");
        }
        while (out.count < idx) md_vec_push(&out, "");
        md_vec_push(&out, text);
    }
    MdBuf b = {0};
    md_buf_reserve(&b, 0);
    for (size_t i = 0; i < out.count; ++i) md_buf_printf(&b, "%s%s", i ? "\n" : "", out.items[i]);
    md_buf_putc(&b, '\n');
    const char *code = md_buf_take(&b, A);
    md_buf_free(&b);
    md_vec_free(&out);
    return code;
}

/* ------------------------------------------------------------------------------------------------ sections */

/* `^(\s*)(\d+)[.)]\s+(.*)$`: the step's indent (tabs to 4), its number's length and its text. */
static bool step_line(MdArena *A, const char *raw, size_t *indent, size_t *number, const char **text) {
    size_t i = 0, col = 0;
    for (size_t k; (k = uspace(raw + i));) {
        col = raw[i] == '\t' ? (col / 4 + 1) * 4 : col + 1;
        i += k;
    }
    size_t d = digits(raw + i);
    if (!d || (raw[i + d] != '.' && raw[i + d] != ')')) return false;
    size_t j = i + d + 1;
    if (!uspace(raw + j)) return false;
    while (uspace(raw + j)) j += uspace(raw + j);
    if (strchr(raw + j, '\n')) return false;
    *indent = col;
    *number = d;
    *text = md_strdup(A, raw + j);
    return true;
}

/* `^(#{1,6})\s+(.*?)\s*#*\s*$`: the number of #s and the heading's text. */
static bool heading_line(MdArena *A, const char *raw, size_t *level, const char **text) {
    size_t h = 0;
    while (raw[h] == '#') ++h;
    if (h < 1 || h > 6 || !uspace(raw + h)) return false;
    size_t i = h;
    while (uspace(raw + i)) i += uspace(raw + i);
    const char *t = ustrip(A, raw + i);
    size_t n = strlen(t);
    while (n && t[n - 1] == '#') --n;
    *level = h;
    *text = ustrip(A, md_strndup(A, t, n));
    return true;
}

/* The width of the line's leading whitespace, in characters (`len(raw) - len(raw.lstrip())`). */
static size_t leading(const char *raw) {
    size_t n = 0;
    for (size_t i = 0, k; (k = uspace(raw + i)); i += k) ++n;
    return n;
}

static bool blank(const char *raw) {
    for (size_t i = 0; raw[i];) {
        size_t k = uspace(raw + i);
        if (!k) return false;
        i += k;
    }
    return true;
}

/* The numbered list starting at lines[start] -> its steps; *after: the index after it. */
static void parse_steps(MdArena *A, const char *const *lines, size_t count, size_t start, size_t first_line, Steps_ *items,
                        size_t *after) {
    typedef struct { long indent; Steps_ *kids; } Level;
    MD_VEC(Level) stack = {0};
    md_vec_push(&stack, ((Level){-1, items}));
    size_t i = start;
    Step *last = NULL;
    while (i < count) {
        const char *raw = lines[i];
        size_t ind, number;
        const char *text;
        if (step_line(A, raw, &ind, &number, &text)) {
            Step *nd = md_alloc(A, sizeof *nd);
            memset(nd, 0, sizeof *nd);
            nd->line = nd->last_line = first_line + i;
            nd->text = text;
            nd->indent = ind;
            nd->content = ind + number + 2;
            while (stack.count && stack.items[stack.count - 1].indent >= (long)ind) stack.count--;
            if (!stack.count) md_vec_push(&stack, ((Level){-1, items}));
            md_vec_push(stack.items[stack.count - 1].kids, nd);
            md_vec_push(&stack, ((Level){(long)ind, &nd->kids}));
            last = nd;
            ++i;
            continue;
        }
        if (blank(raw)) {
            size_t j = i + 1;
            while (j < count && blank(lines[j])) ++j;
            const char *nxt = j < count ? lines[j] : "";
            size_t ni, nn;
            const char *nt;
            if (items->count && (step_line(A, nxt, &ni, &nn, &nt) ||
                                 (last && nxt[0] == ' ' && leading(nxt) >= last->content))) {
                i = j;
                continue;
            }
            break;
        }
        if (last && raw[0] == ' ' && leading(raw) >= last->content) {
            last->last_line = first_line + i;
            last->text = md_format(A, "%s %s", last->text, ustrip(A, raw));     /* a step continued on the next line */
            ++i;
            continue;
        }
        break;
    }
    md_vec_free(&stack);
    *after = i;
}

typedef struct {
    const char *name, *type, *default_;
    size_t line;
} Param;

/* A function, method or Main written in English. */
typedef struct {
    const char *name;           /* NULL: Main */
    size_t line;                /* its heading */
    MD_VEC(Param) params;
    const char *ret;
    size_t ret_line;
    MdMap changes;
    MD_VEC(const char *) tparams;
    bool static_, abstract;
    MD_VEC(MdItem) doc;         /* (text, line) */
    Steps_ steps;
    MD_VEC(size_t) consumed_tables;
    MD_VEC(const char *) consumed_text;
} Unit;

typedef MD_VEC(Unit *) Units;

static Unit *new_unit(MdArena *A, const char *name, size_t line) {
    Unit *u = md_alloc(A, sizeof *u);
    memset(u, 0, sizeof *u);
    u->name = name;
    u->line = line;
    return u;
}

const char *md_unit_name(MdArena *A, const char *heading) {
    const char *h = md_strip_chars(A, ustrip(A, heading), "*` ");
    return h[0] == '_' ? h : ident(A, h);
}

/* `^\s*\|?\s*:?-{2,}` */
static bool table_rule(const char *s) {
    size_t i = 0;
    while (uspace(s + i)) i += uspace(s + i);
    if (s[i] == '|') ++i;
    while (uspace(s + i)) i += uspace(s + i);
    if (s[i] == ':') ++i;
    return s[i] == '-' && s[i + 1] == '-';
}

/* The cells of a table row: `s.strip("|").split("|")`, each stripped. */
static void cells_of(MdArena *A, const char *row, Strs *out, bool lower) {
    const char *t = md_strip_chars(A, ustrip(A, row), "|");
    for (const char *p = t;;) {
        const char *bar = strchr(p, '|');
        const char *cell = ustrip(A, bar ? md_strndup(A, p, (size_t)(bar - p)) : p);
        md_vec_push(out, lower ? lower_ascii(A, cell) : cell);
        if (!bar) break;
        p = bar + 1;
    }
}

/* `<word> (.+?)\.?` matches the whole line (case ignored): the part after the word, without one final period. */
static const char *after_word(MdArena *A, const char *s, const char *word) {
    size_t w = strlen(word), n = strlen(s);
    if (!istarts(s, word) || n <= w) return NULL;
    size_t end = n;
    if (s[end - 1] == '.' && end - 1 > w) --end;
    if (strchr(s + w, '\n')) return NULL;
    return md_strndup(A, s + w, end - w);
}

/* `it is static\b.*` (case ignored) */
static bool it_is(const char *s, const char *word) {
    size_t n = strlen(word);
    return istarts(s, word) && !(isalnum((unsigned char)s[n]) || s[n] == '_') && !strchr(s, '\n');
}

/* `2.Print 3.`: a step whose number has no space after it. */
static bool glued_marker(const char *raw) {
    size_t d = digits(raw);
    return d && (raw[d] == '.' || raw[d] == ')') && (isupper((unsigned char)raw[d + 1]) || raw[d + 1] == '*');
}

/* Whether the line before lines[i] is at the left margin and isn't a bullet, so an indented number after it starts
 * a list of its own (Markdown shows it as one up to three spaces in). */
static bool after_margin(const char *const *lines, size_t i) {
    while (i && blank(lines[i - 1])) --i;
    if (!i) return true;
    const char *before = lines[i - 1];
    return !uspace(before) && !(strchr("-*+", before[0]) && uspace(before + 1));
}

/* The English units of a section (en: NULL when the section was read before; lines: the section without its heading; first_line: the line of lines[0]).
 * False when the section isn't written in English. */
static bool read_units(En *en, MdArena *A, const char *const *lines, size_t count, size_t first_line, const char *kind,
                       const char *header_name, Units *units) {
    bool english = false;
    for (size_t i = 0; i < count && !english; ++i) {
        size_t a, b;
        const char *t;
        english = step_line(A, lines[i], &a, &b, &t) || heading_line(A, lines[i], &a, &t) ||
                  istarts(lower_ascii(A, ustrip(A, lines[i])), "gives ");
    }
    if (!english) return false;
    Unit *cur = NULL;
    bool function = strcmp(kind, "function") == 0, main_ = strcmp(kind, "main") == 0 || strcmp(kind, "test") == 0;
    if (function || main_) {
        cur = new_unit(A, function ? header_name : NULL, first_line - 1);
        md_vec_push(units, cur);
    }
    const char *fence = NULL;
    for (size_t i = 0; i < count;) {
        const char *raw = lines[i];
        size_t ln = first_line + i;
        const char *s = ustrip(A, raw);
        if (fence) {
            if (md_starts_with(s, fence)) fence = NULL;
            ++i;
            continue;
        }
        if (md_starts_with(s, "```") || md_starts_with(s, "~~~")) {
            fence = md_strndup(A, s, 3);
            ++i;
            continue;
        }
        size_t level;
        const char *htext;
        if (heading_line(A, raw, &level, &htext) && level >= 3 && !main_) {
            cur = new_unit(A, md_unit_name(A, htext), ln);
            md_vec_push(units, cur);
            ++i;
            continue;
        }
        if (!cur) {
            ++i;
            continue;
        }
        if (s[0] == '|' && i + 1 < count && table_rule(lines[i + 1])) {
            Strs header = {0};
            cells_of(A, s, &header, true);
            if (header.count && (strcmp(header.items[0], "input") == 0 || strcmp(header.items[0], "inputs") == 0)) {
                size_t j = i + 2;
                md_vec_push(&cur->consumed_tables, ln);
                while (j < count && ustrip(A, lines[j])[0] == '|') {
                    Strs cells = {0};
                    cells_of(A, lines[j], &cells, false);
                    const char *input = NULL, *inputs = NULL, *type = "", *default_ = "";
                    for (size_t c = 0; c < header.count && c < cells.count; ++c) {
                        const char *h = header.items[c];
                        if (strcmp(h, "input") == 0) input = cells.items[c];
                        else if (strcmp(h, "inputs") == 0) inputs = cells.items[c];
                        else if (strcmp(h, "type") == 0) type = cells.items[c];
                        else if (strcmp(h, "default") == 0) default_ = cells.items[c];
                    }
                    const char *name = md_strip_chars(A, input ? input : inputs ? inputs : "", "*` ");
                    md_vec_push(&cur->params, ((Param){ident(A, name), type, default_, first_line + j}));
                    md_vec_free(&cells);
                    ++j;
                }
                md_vec_free(&header);
                i = j;
                continue;
            }
            md_vec_free(&header);
            ++i;
            continue;
        }
        const char *m;
        if ((m = after_word(A, s, "gives "))) {
            cur->ret = m;
            cur->ret_line = ln;
            md_vec_push(&cur->consumed_text, s);
            ++i;
            continue;
        }
        if ((m = after_word(A, s, "changes "))) {
            for (const char *p = m; (p = strchr(p, '*'));) {          /* \*([^*]+)\* */
                const char *end = strchr(p + 1, '*');
                if (!end) break;
                if (end > p + 1) md_map_set(&cur->changes, ident(A, md_strndup(A, p + 1, (size_t)(end - p - 1))), NULL);
                p = end + 1;
            }
            md_vec_push(&cur->consumed_text, s);
            ++i;
            continue;
        }
        if ((m = after_word(A, s, "for any types ")) || (m = after_word(A, s, "for any type "))) {
            /* re.split(r"\s*,\s*|\s+and\s+", m) */
            size_t n = strlen(m), start = 0;
            for (size_t j = 0; j <= n;) {
                size_t cut_at = 0, skip = 0;
                bool cut = false;
                if (j == n) {
                    cut = true, cut_at = j;
                } else {
                    size_t w = j;
                    while (uspace(m + w)) w += uspace(m + w);
                    if (m[w] == ',') {
                        size_t e = w + 1;
                        while (uspace(m + e)) e += uspace(m + e);
                        cut = true, cut_at = j, skip = e - j;
                    } else if (w > j && strncmp(m + w, "and", 3) == 0 && uspace(m + w + 3)) {
                        size_t e = w + 3;
                        while (uspace(m + e)) e += uspace(m + e);
                        cut = true, cut_at = j, skip = e - j;
                    }
                }
                if (cut) {
                    if (cut_at > start) md_vec_push(&cur->tparams, md_strndup(A, m + start, cut_at - start));
                    if (j == n) break;
                    j += skip;
                    start = j;
                    continue;
                }
                j += char_len(m + j);
            }
            md_vec_push(&cur->consumed_text, s);
            ++i;
            continue;
        }
        if (it_is(s, "it is static")) {
            cur->static_ = true;
            md_vec_push(&cur->consumed_text, s);
            ++i;
            continue;
        }
        if (it_is(s, "it is abstract")) {
            cur->abstract = true;
            md_vec_push(&cur->consumed_text, s);
            ++i;
            continue;
        }
        if (s[0] == '>') {
            size_t j = i;
            MdBuf text = {0};
            md_buf_reserve(&text, 0);
            while (j < count && ustrip(A, lines[j])[0] == '>') {
                md_buf_printf(&text, "%s%s", j > i ? "\n" : "", ustrip(A, ustrip(A, lines[j]) + 1));
                ++j;
            }
            md_vec_push(&cur->doc, ((MdItem){md_buf_take(&text, A), ln}));
            md_buf_free(&text);
            i = j;
            continue;
        }
        size_t a, b;
        const char *t;
        if (step_line(A, raw, &a, &b, &t) && raw[0] != ' ') {
            size_t j;
            parse_steps(A, lines, count, i, first_line, &cur->steps, &j);
            i = j;
            continue;
        }
        if (en && raw[0] == ' ' && step_line(A, raw, &a, &b, &t) && a < 4 && after_margin(lines, i))
            raise_at(en, (int)ln, "start the numbered steps at the left margin", NULL);
        if (en && cur->steps.count && glued_marker(raw))
            raise_at(en, (int)ln, "put a space after the step's number", NULL);
        ++i;
    }
    return true;
}

/* The code of one unit; *first: the line of its line 1. */
static const char *unit_code(En *en, Unit *u, bool method, size_t *first) {
    MdArena *A = en->A;
    if (!u->name) {                      /* Main: statements only */
        *first = u->steps.count ? u->steps.items[0]->line : u->line + 1;
        Lines s = {en, *first, {0}};
        block(&s, &u->steps, 0);
        return lines_code(&s);
    }
    *first = u->line;
    Lines s = {en, u->line, {0}};
    size_t decos = (u->static_ ? 1 : 0) + (u->abstract ? 1 : 0);
    size_t def_line = u->line + (decos ? 1 : 0);
    if (u->static_) add(&s, u->line, 0, "@static");
    if (u->abstract) add(&s, u->line, 0, "@abstract");
    MdBuf params = {0};
    md_buf_reserve(&params, 0);
    size_t count = 0;
    if (method && !u->static_) md_buf_put(&params, "self"), ++count;
    for (size_t i = 0; i < u->params.count; ++i) {
        const Param *p = &u->params.items[i];
        const char *problem = name_problem(A, p->name, p->name);
        if (problem) raise_at(en, (int)p->line, problem, name_hint(p->name));
        const char *t = md_english_parse_type(A, en->errors, p->type, (int)p->line,
                                              md_format(A, " of input `%s`", p->name));
        if (md_map_has(&u->changes, p->name)) t = md_format(A, "Mut[%s]", t);
        md_buf_printf(&params, "%s%s: %s", count++ ? ", " : "", p->name, t);
        if (*ustrip(A, p->default_))
            md_buf_printf(&params, " = %s", expr_code(en, md_strip_chars(A, p->default_, "` "), (int)p->line));
    }
    /* `Changes *x*` names an input */
    const char *unknown = NULL;
    md_map_each(&u->changes, ce) {
        bool known = false;
        for (size_t i = 0; i < u->params.count && !known; ++i) known = strcmp(u->params.items[i].name, ce->key) == 0;
        if (!known && (!unknown || strcmp(ce->key, unknown) < 0)) unknown = ce->key;
    }
    if (unknown) raise_at(en, (int)u->line, md_format(A, "`Changes *%s*`: no input of that name", unknown), NULL);
    const char *ret = u->ret ? md_english_parse_type(A, en->errors, u->ret, (int)u->ret_line, NULL) : "None";
    MdBuf tp = {0};
    md_buf_reserve(&tp, 0);
    if (u->tparams.count) {
        md_buf_putc(&tp, '[');
        for (size_t i = 0; i < u->tparams.count; ++i) md_buf_printf(&tp, "%s%s", i ? ", " : "", u->tparams.items[i]);
        md_buf_putc(&tp, ']');
    }
    size_t lowest = 0;
    bool any = false;
    for (size_t i = 0; i < u->steps.count; ++i)
        if (!any || u->steps.items[i]->line < lowest) lowest = u->steps.items[i]->line, any = true;
    for (size_t i = 0; i < u->doc.count; ++i)
        if (!any || u->doc.items[i].line < lowest) lowest = u->doc.items[i].line, any = true;
    bool stub = !has_action(A, &u->steps);
    const char *header = md_format(A, "def %s%s(%s) -> %s:%s", u->name, tp.data, params.data, ret,
                                   stub && !u->doc.count ? " ..." : "");
    md_buf_free(&tp);
    md_buf_free(&params);
    if (any && lowest <= def_line) raise_at(en, (int)u->line, "leave a blank line after the heading", NULL);
    add(&s, def_line, 0, header);
    for (size_t i = 0; i < u->doc.count; ++i) add(&s, u->doc.items[i].line, 1, unparse(A, const_str(A, u->doc.items[i].text)));
    block(&s, &u->steps, 1);
    return lines_code(&s);
}

static void format_list(MdArena *A, const Steps_ *steps, const char **lines, size_t indent) {
    for (size_t i = 0; i < steps->count; ++i) {
        const Step *s = steps->items[i];
        const char *body;
        size_t old_indent, digits_count;
        if (!step_line(A, lines[s->line - 1], &old_indent, &digits_count, &body)) continue;
        const char *prefix = md_format(A, "%*s%zu. ", (int)indent, "", i + 1);
        lines[s->line - 1] = md_format(A, "%s%s", prefix, ustrip(A, body));
        size_t next = strlen(prefix);
        for (size_t j = s->line; j < s->last_line; ++j)
            if (!blank(lines[j])) lines[j] = md_format(A, "%*s%s", (int)next, "", ustrip(A, lines[j]));
        format_list(A, &s->kids, lines, next);
    }
}

void md_format_steps(MdArena *A, const MdCoreSection *sec, const char **lines) {
    if (!sec->english) return;
    Units units = {0};
    size_t start = sec->english_first;
    read_units(NULL, A, lines + start - 1, sec->english_past - start, start, sec->kind, sec->header, &units);
    for (size_t i = 0; i < units.count; ++i) format_list(A, &units.items[i]->steps, lines, 0);
    md_vec_free(&units);
}

bool md_english_lower_section(MdArena *arena, MdErrors *errors, MdCoreSection *sec, const char *const *lines,
                              size_t count, size_t first_line) {
    static const char *const KINDS[] = {"function", "functions", "main", "class", "abstract class", "record",
                                        "interface", "native", "test", NULL};
    bool kind_ok = false;
    for (size_t i = 0; KINDS[i]; ++i) kind_ok = kind_ok || strcmp(KINDS[i], sec->kind) == 0;
    if (!kind_ok || sec->code.count) return false;
    En en = {arena, errors, sec->modern, sec->test};
    MdArena *A = arena;
    const char *header_name = NULL;
    if (strcmp(sec->kind, "function") == 0) {
        const char *h = sec->header ? sec->header : "";
        size_t cut = strcspn(h, "[");
        h = md_strndup(A, h, cut);
        cut = strcspn(h, "(");
        header_name = ident(A, md_strndup(A, h, cut));
    }
    Units all = {0}, units = {0};
    if (!read_units(&en, A, lines, count, first_line, sec->kind, header_name, &all)) return false;
    for (size_t i = 0; i < all.count; ++i) {
        Unit *u = all.items[i];
        if (u->steps.count || u->params.count || u->ret || u->static_ || u->abstract || u->changes.live)
            md_vec_push(&units, u);
    }
    md_vec_free(&all);
    if (!units.count) return false;
    bool method = strcmp(sec->kind, "class") == 0 || strcmp(sec->kind, "abstract class") == 0 ||
                  strcmp(sec->kind, "record") == 0 || strcmp(sec->kind, "interface") == 0;
    MdMap tables = {0}, text = {0}, step_lines = {0};
    for (size_t i = 0; i < units.count; ++i) {
        Unit *u = units.items[i];
        size_t first;
        const char *code = unit_code(&en, u, method, &first);
        md_vec_push(&sec->code, ((MdCode){first, code}));
        for (size_t k = 0; k < u->consumed_tables.count; ++k)
            md_map_set(&tables, md_format(A, "%zu", u->consumed_tables.items[k]), NULL);
        for (size_t k = 0; k < u->consumed_text.count; ++k) md_map_set(&text, u->consumed_text.items[k], NULL);
        for (size_t k = 0; k < u->steps.count; ++k) md_map_set(&step_lines, md_format(A, "%zu", u->steps.items[k]->line), NULL);
    }
    sec->english = true;
    sec->english_first = first_line;
    sec->english_past = first_line + count;
    size_t keep = 0;
    for (size_t i = 0; i < sec->items.count; ++i)
        if (!md_map_has(&step_lines, md_format(A, "%zu", sec->items.items[i].line))) sec->items.items[keep++] = sec->items.items[i];
    sec->items.count = keep;
    keep = 0;
    for (size_t i = 0; i < sec->tables.count; ++i)
        if (!md_map_has(&tables, md_format(A, "%zu", sec->tables.items[i].line))) sec->tables.items[keep++] = sec->tables.items[i];
    sec->tables.count = keep;
    /* a paragraph goes when all its lines were read as `Gives ...`, `Changes ...` and the like */
    keep = 0;
    for (size_t i = 0; i < sec->doc.count; ++i) {
        const char *d = ustrip(A, sec->doc.items[i]);
        bool consumed = true;
        for (const char *at_ = d; *at_ && consumed;) {
            size_t len = strcspn(at_, "\r\n");
            consumed = md_map_has(&text, md_strndup(A, at_, len));
            at_ += len;
            if (at_[0] == '\r' && at_[1] == '\n') ++at_;
            if (*at_) ++at_;
        }
        if (!consumed) sec->doc.items[keep++] = sec->doc.items[i];
    }
    sec->doc.count = keep;
    md_map_free(&tables);
    md_map_free(&text);
    md_map_free(&step_lines);
    md_vec_free(&units);
    return true;
}
