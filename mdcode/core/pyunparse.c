/* Derived from CPython, Copyright (c) 2001 Python Software Foundation; All Rights Reserved. Python Software
 * Foundation License Version 2: see THIRD_PARTY_NOTICES.md at the repository root, which also summarises the
 * changes made. */
/* ast.unparse() and the reprs it uses, ported from CPython 3.13's Lib/ast.py (_Unparser). */
#include "pyast.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------------------------------------ reprs */

/* The shortest digits that read back as `value` (positive and finite), and the decimal point position: the value
 * is 0.DIGITS x 10^decpt. */
/* Moves the last digit of a "%.*e" string by `step` (+1 or -1), carrying; false if that leaves the form. */
static bool nudge(char *buf, int step) {
    char *e = strchr(buf, 'e');
    char *p = e - 1;
    for (;;) {
        /* Check the bound before reading: a carry out of the first digit leaves p one byte before buf. */
        if (p < buf) return false;
        if (*p == '.') --p;
        if (p < buf) return false;
        int digit = *p - '0' + step;
        if (digit >= 0 && digit <= 9) {
            *p = (char)('0' + digit);
            break;
        }
        *p = step > 0 ? '0' : '9';
        --p;
    }
    return buf[0] != '0';
}

static void shortest_digits(double value, char *digits, int *decpt) {
    char buf[64];
    for (int precision = 1; precision <= 17; ++precision) {
        snprintf(buf, sizeof buf, "%.*e", precision - 1, value);
        if (strtod(buf, NULL) == value) break;
        /* Next to a power of two the round-trip interval is lopsided: the correctly rounded digits may miss it
         * while their neighbour, one unit away, lands inside. */
        char up[64], down[64];
        memcpy(up, buf, sizeof buf);
        memcpy(down, buf, sizeof buf);
        bool up_ok = nudge(up, 1) && strtod(up, NULL) == value;
        bool down_ok = nudge(down, -1) && strtod(down, NULL) == value;
        if (up_ok || down_ok) {
            memcpy(buf, up_ok ? up : down, sizeof buf);
            break;
        }
    }
    /* buf is d[.ddd]e[+-]xx */
    size_t n = 0;
    const char *p = buf;
    for (; *p && *p != 'e'; ++p) {
        if (*p != '.') digits[n++] = *p;
    }
    while (n > 1 && digits[n - 1] == '0') --n;
    digits[n] = '\0';
    *decpt = atoi(p + 1) + 1;
}

/* repr(float), with `dot_zero` (Py_DTSF_ADD_DOT_0) as float repr; without it as complex repr's parts. */
static char *float_repr(MdArena *arena, double value, bool dot_zero) {
    if (isnan(value)) return md_strdup(arena, "nan");
    if (isinf(value)) return md_strdup(arena, value < 0 ? "-inf" : "inf");
    MdBuf buf = {0};
    if (signbit(value)) {
        md_buf_putc(&buf, '-');
        value = -value;
    }
    if (value == 0) {
        md_buf_put(&buf, dot_zero ? "0.0" : "0");
    } else {
        char digits[32];
        int decpt;
        shortest_digits(value, digits, &decpt);
        int count = (int)strlen(digits);
        if (decpt <= -4 || decpt > 16) {
            md_buf_putc(&buf, digits[0]);
            if (count > 1) {
                md_buf_putc(&buf, '.');
                md_buf_put(&buf, digits + 1);
            }
            int exponent = decpt - 1;
            md_buf_printf(&buf, "e%c%02d", exponent < 0 ? '-' : '+', exponent < 0 ? -exponent : exponent);
        } else if (decpt <= 0) {
            md_buf_put(&buf, "0.");
            for (int i = 0; i < -decpt; ++i) md_buf_putc(&buf, '0');
            md_buf_put(&buf, digits);
        } else if (decpt < count) {
            md_buf_putn(&buf, digits, (size_t)decpt);
            md_buf_putc(&buf, '.');
            md_buf_put(&buf, digits + decpt);
        } else {
            md_buf_put(&buf, digits);
            for (int i = count; i < decpt; ++i) md_buf_putc(&buf, '0');
            if (dot_zero) md_buf_put(&buf, ".0");
        }
    }
    char *text = md_buf_take(&buf, arena);
    md_buf_free(&buf);
    return text;
}

char *py_float_repr(MdArena *arena, double value) {
    return float_repr(arena, value, true);
}

/* Decodes one UTF-8 character; returns its size. A byte that doesn't start a whole, well-formed sequence is one
 * character, U+FFFD, as the parser reads it: the text is written back byte for byte, never past its end. */
static size_t utf8_decode(const char *s, size_t size, unsigned long *code) {
    unsigned char lead = (unsigned char)s[0];
    size_t n = lead < 0x80 ? 1 : lead < 0xC0 ? 0 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : lead < 0xF8 ? 4 : 0;
    if (n > size) n = 0;
    for (size_t i = 1; i < n; ++i) {
        if (((unsigned char)s[i] & 0xC0) != 0x80) n = 0;
    }
    if (n == 0) {
        *code = 0xFFFDul;
        return 1;
    }
    *code = lead;
    if (n == 2) *code = ((lead & 0x1Ful) << 6) | ((unsigned char)s[1] & 0x3Ful);
    else if (n == 3) *code = ((lead & 0x0Ful) << 12) | (((unsigned char)s[1] & 0x3Ful) << 6) | ((unsigned char)s[2] & 0x3Ful);
    else if (n == 4) *code = ((lead & 0x07ul) << 18) | (((unsigned char)s[1] & 0x3Ful) << 12) |
                             (((unsigned char)s[2] & 0x3Ful) << 6) | ((unsigned char)s[3] & 0x3Ful);
    return n;
}

static bool printable(unsigned long c) {
    return py_isprintable(c);
}

/* c.encode("unicode_escape").decode("ascii") */
static void unicode_escape(MdBuf *buf, unsigned long c) {
    if (c == '\\') md_buf_put(buf, "\\\\");
    else if (c == '\t') md_buf_put(buf, "\\t");
    else if (c == '\n') md_buf_put(buf, "\\n");
    else if (c == '\r') md_buf_put(buf, "\\r");
    else if (c < 0x20 || (c >= 0x7F && c < 0x100)) md_buf_printf(buf, "\\x%02lx", c);
    else if (c < 0x80) md_buf_putc(buf, (char)c);
    else if (c < 0x10000) md_buf_printf(buf, "\\u%04lx", c);
    else md_buf_printf(buf, "\\U%08lx", c);
}

char *py_str_repr(MdArena *arena, const char *text, size_t size) {
    bool single = memchr(text, '\'', size) != NULL, dbl = memchr(text, '"', size) != NULL;
    char quote = single && !dbl ? '"' : '\'';
    MdBuf buf = {0};
    md_buf_putc(&buf, quote);
    for (size_t i = 0; i < size;) {
        unsigned long c;
        size_t n = utf8_decode(text + i, size - i, &c);
        if (c == (unsigned long)quote || c == '\\') {
            md_buf_putc(&buf, '\\');
            md_buf_putc(&buf, (char)c);
        } else if (c == '\t' || c == '\n' || c == '\r' || !printable(c)) {
            unicode_escape(&buf, c);
        } else {
            md_buf_putn(&buf, text + i, n);
        }
        i += n;
    }
    md_buf_putc(&buf, quote);
    char *result = md_buf_take(&buf, arena);
    md_buf_free(&buf);
    return result;
}

static char *bytes_repr(MdArena *arena, const char *text, size_t size) {
    bool single = memchr(text, '\'', size) != NULL, dbl = memchr(text, '"', size) != NULL;
    char quote = single && !dbl ? '"' : '\'';
    MdBuf buf = {0};
    md_buf_putc(&buf, 'b');
    md_buf_putc(&buf, quote);
    for (size_t i = 0; i < size; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c == quote || c == '\\') {
            md_buf_putc(&buf, '\\');
            md_buf_putc(&buf, (char)c);
        } else if (c == '\t') md_buf_put(&buf, "\\t");
        else if (c == '\n') md_buf_put(&buf, "\\n");
        else if (c == '\r') md_buf_put(&buf, "\\r");
        else if (c < 0x20 || c >= 0x7F) md_buf_printf(&buf, "\\x%02x", c);
        else md_buf_putc(&buf, (char)c);
    }
    md_buf_putc(&buf, quote);
    char *result = md_buf_take(&buf, arena);
    md_buf_free(&buf);
    return result;
}

/* ------------------------------------------------------------------------------------------------ unparser */

enum {
    P_NAMED_EXPR = 1, P_TUPLE, P_YIELD, P_TEST, P_OR, P_AND, P_NOT, P_CMP, P_EXPR, P_BOR = P_EXPR, P_BXOR, P_BAND,
    P_SHIFT, P_ARITH, P_TERM, P_FACTOR, P_POWER, P_AWAIT, P_ATOM
};

static int next_precedence(int precedence) {
    return precedence < P_ATOM ? precedence + 1 : precedence;
}

typedef struct {
    const PyNode *node;
    int precedence;
} PrecedenceSlot;

typedef struct {
    MdArena *arena;
    MdBuf out;
    MD_VEC(PrecedenceSlot) precedences;
    int indent;
    bool in_try_star;
} Unparser;

static void traverse(Unparser *u, const PyNode *node);

static void write(Unparser *u, const char *text) {
    md_buf_put(&u->out, text);
}

static int get_precedence(Unparser *u, const PyNode *node) {
    for (size_t i = u->precedences.count; i-- > 0;) {
        if (u->precedences.items[i].node == node) return u->precedences.items[i].precedence;
    }
    return P_TEST;
}

static void set_precedence(Unparser *u, int precedence, const PyNode *node) {
    if (!node) return;
    for (size_t i = 0; i < u->precedences.count; ++i) {
        if (u->precedences.items[i].node == node) {
            u->precedences.items[i].precedence = precedence;
            return;
        }
    }
    md_vec_push(&u->precedences, ((PrecedenceSlot){node, precedence}));
}

static void maybe_newline(Unparser *u) {
    if (u->out.length) write(u, "\n");
}

static void fill(Unparser *u, const char *text) {
    maybe_newline(u);
    for (int i = 0; i < u->indent; ++i) write(u, "    ");
    write(u, text);
}

static void traverse_list(Unparser *u, PyList list) {
    for (size_t i = 0; i < list.count; ++i) traverse(u, list.items[i]);
}

static void interleave(Unparser *u, const char *between, PyList list) {
    for (size_t i = 0; i < list.count; ++i) {
        if (i) write(u, between);
        traverse(u, list.items[i]);
    }
}

static void items_view(Unparser *u, PyList list) {
    if (list.count == 1) {
        traverse(u, list.items[0]);
        write(u, ",");
    } else {
        interleave(u, ", ", list);
    }
}

static void block_body(Unparser *u, PyList body, const char *extra) {
    write(u, ":");
    if (extra) write(u, extra);
    ++u->indent;
    traverse_list(u, body);
    --u->indent;
}

static bool open_parens(Unparser *u, int precedence, const PyNode *node) {
    bool need = get_precedence(u, node) > precedence;
    if (need) write(u, "(");
    return need;
}

static void close_parens(Unparser *u, bool opened) {
    if (opened) write(u, ")");
}

static const char *binop_text(PyOp op) {
    switch (op) {
    case PY_Add: return "+";
    case PY_Sub: return "-";
    case PY_Mult: return "*";
    case PY_MatMult: return "@";
    case PY_Div: return "/";
    case PY_Mod: return "%";
    case PY_LShift: return "<<";
    case PY_RShift: return ">>";
    case PY_BitOr: return "|";
    case PY_BitXor: return "^";
    case PY_BitAnd: return "&";
    case PY_FloorDiv: return "//";
    case PY_Pow: return "**";
    default: return "?";
    }
}

static int binop_precedence(PyOp op) {
    switch (op) {
    case PY_Add: case PY_Sub: return P_ARITH;
    case PY_Mult: case PY_MatMult: case PY_Div: case PY_Mod: case PY_FloorDiv: return P_TERM;
    case PY_LShift: case PY_RShift: return P_SHIFT;
    case PY_BitOr: return P_BOR;
    case PY_BitXor: return P_BXOR;
    case PY_BitAnd: return P_BAND;
    case PY_Pow: return P_POWER;
    default: return P_TEST;
    }
}

static const char *cmpop_text(PyOp op) {
    switch (op) {
    case PY_Eq: return "==";
    case PY_NotEq: return "!=";
    case PY_Lt: return "<";
    case PY_LtE: return "<=";
    case PY_Gt: return ">";
    case PY_GtE: return ">=";
    case PY_Is: return "is";
    case PY_IsNot: return "is not";
    case PY_In: return "in";
    case PY_NotIn: return "not in";
    default: return "?";
    }
}

static const char *const ALL_QUOTES[] = {"'", "\"", "\"\"\"", "'''"};
static const char *const MULTI_QUOTES[] = {"\"\"\"", "'''"};

typedef struct {
    const char *items[4];
    size_t count;
} Quotes;

static Quotes quotes_of(const char *const *list, size_t count) {
    Quotes q = {{0}, count};
    for (size_t i = 0; i < count; ++i) q.items[i] = list[i];
    return q;
}

static bool multi_quote(const char *q) {
    return strlen(q) == 3;
}

/* _str_literal_helper: the escaped text and the quotes it can be written in. */
static char *str_literal_helper(Unparser *u, const char *text, size_t size, Quotes quote_types,
                                bool escape_special_whitespace, Quotes *possible) {
    MdBuf escaped = {0};
    md_buf_reserve(&escaped, 0);
    for (size_t i = 0; i < size;) {
        unsigned long c;
        size_t n = utf8_decode(text + i, size - i, &c);
        if (!escape_special_whitespace && (c == '\n' || c == '\t')) md_buf_putc(&escaped, (char)c);
        else if (c == '\\' || !printable(c)) unicode_escape(&escaped, c);
        else md_buf_putn(&escaped, text + i, n);
        i += n;
    }
    Quotes candidates = {{0}, 0};
    bool newline = strchr(escaped.data, '\n') != NULL;
    for (size_t i = 0; i < quote_types.count; ++i) {
        const char *q = quote_types.items[i];
        if (newline && !multi_quote(q)) continue;
        if (strstr(escaped.data, q)) continue;
        candidates.items[candidates.count++] = q;
    }
    if (!candidates.count) {
        md_buf_free(&escaped);
        char *repr = py_str_repr(u->arena, text, size);
        char first = repr[0];
        const char *quote = NULL;
        for (size_t i = 0; i < quote_types.count && !quote; ++i) {
            if (strchr(quote_types.items[i], first)) quote = quote_types.items[i];
        }
        possible->count = 1;
        possible->items[0] = quote ? quote : (first == '"' ? "\"" : "'");
        size_t length = strlen(repr);
        return md_strndup(u->arena, repr + 1, length - 2);
    }
    if (escaped.length) {
        /* possible_quotes.sort(key=lambda q: q[0] == escaped_string[-1]): a stable sort, False first */
        char last = escaped.data[escaped.length - 1];
        Quotes sorted = {{0}, 0};
        for (int pass = 0; pass < 2; ++pass) {
            for (size_t i = 0; i < candidates.count; ++i) {
                bool clash = candidates.items[i][0] == last;
                if (clash == (pass == 1)) sorted.items[sorted.count++] = candidates.items[i];
            }
        }
        candidates = sorted;
        if (candidates.items[0][0] == last) {
            escaped.data[escaped.length - 1] = '\\';
            md_buf_putc(&escaped, last);
        }
    }
    *possible = candidates;
    char *result = md_buf_take(&escaped, u->arena);
    md_buf_free(&escaped);
    return result;
}

static void write_str_avoiding_backslashes(Unparser *u, const char *text, size_t size, Quotes quote_types) {
    Quotes possible;
    char *escaped = str_literal_helper(u, text, size, quote_types, false, &possible);
    write(u, possible.items[0]);
    write(u, escaped);
    write(u, possible.items[0]);
}

static void write_constant(Unparser *u, const PyConst *c) {
    switch (c->kind) {
    case PY_C_NONE: write(u, "None"); break;
    case PY_C_TRUE: write(u, "True"); break;
    case PY_C_FALSE: write(u, "False"); break;
    case PY_C_ELLIPSIS: write(u, "Ellipsis"); break;
    case PY_C_INT: write(u, c->digits ? c->digits : md_format(u->arena, "%lld", (long long)c->integer)); break;
    case PY_C_FLOAT:
    case PY_C_COMPLEX: {
        char *repr = c->kind == PY_C_FLOAT ? py_float_repr(u->arena, c->floating)
                                           : md_format(u->arena, "%sj", float_repr(u->arena, c->floating, false));
        /* .replace("inf", "1e309").replace("nan", "(1e309-1e309)") */
        MdBuf buf = {0};
        for (const char *p = repr; *p;) {
            if (md_starts_with(p, "inf")) {
                md_buf_put(&buf, "1e309");
                p += 3;
            } else if (md_starts_with(p, "nan")) {
                md_buf_put(&buf, "(1e309-1e309)");
                p += 3;
            } else {
                md_buf_putc(&buf, *p++);
            }
        }
        md_buf_reserve(&buf, 0);
        write(u, buf.data);
        md_buf_free(&buf);
        break;
    }
    case PY_C_STR: write(u, py_str_repr(u->arena, c->text, c->size)); break;
    case PY_C_BYTES: write(u, bytes_repr(u->arena, c->text, c->size)); break;
    }
}

static void unparse_arguments(Unparser *u, const PyNode *n) {
    bool first = true;
    size_t posonly = n->u.arguments.posonlyargs.count, plain = n->u.arguments.args.count;
    size_t total = posonly + plain, defaults = n->u.arguments.defaults.count;
    for (size_t index = 1; index <= total; ++index) {
        const PyNode *a = index <= posonly ? n->u.arguments.posonlyargs.items[index - 1]
                                           : n->u.arguments.args.items[index - 1 - posonly];
        const PyNode *d = index - 1 >= total - defaults ? n->u.arguments.defaults.items[index - 1 - (total - defaults)] : NULL;
        if (first) first = false;
        else write(u, ", ");
        traverse(u, a);
        if (d) {
            write(u, "=");
            traverse(u, d);
        }
        if (index == posonly) write(u, ", /");
    }
    if (n->u.arguments.vararg || n->u.arguments.kwonlyargs.count) {
        if (first) first = false;
        else write(u, ", ");
        write(u, "*");
        if (n->u.arguments.vararg) {
            write(u, n->u.arguments.vararg->u.arg.arg);
            if (n->u.arguments.vararg->u.arg.annotation) {
                write(u, ": ");
                traverse(u, n->u.arguments.vararg->u.arg.annotation);
            }
        }
    }
    for (size_t i = 0; i < n->u.arguments.kwonlyargs.count; ++i) {
        write(u, ", ");
        traverse(u, n->u.arguments.kwonlyargs.items[i]);
        const PyNode *d = i < n->u.arguments.kw_defaults.count ? n->u.arguments.kw_defaults.items[i] : NULL;
        if (d) {
            write(u, "=");
            traverse(u, d);
        }
    }
    if (n->u.arguments.kwarg) {
        if (!first) write(u, ", ");
        write(u, "**");
        write(u, n->u.arguments.kwarg->u.arg.arg);
        if (n->u.arguments.kwarg->u.arg.annotation) {
            write(u, ": ");
            traverse(u, n->u.arguments.kwarg->u.arg.annotation);
        }
    }
}

static const PyNode *raw_docstring(const PyNode *node, PyList body) {
    (void)node;
    if (!body.count) return NULL;
    const PyNode *first = body.items[0];
    if (first->kind != PY_Expr) return NULL;
    const PyNode *value = first->u.Expr.value;
    if (value->kind == PY_Constant && value->u.Constant.kind == PY_C_STR) return value;
    return NULL;
}

static void docstring_and_body(Unparser *u, const PyNode *node, PyList body) {
    const PyNode *doc = raw_docstring(node, body);
    if (doc) {
        fill(u, "");
        if (doc->u.Constant.string_kind) write(u, "u");
        write_str_avoiding_backslashes(u, doc->u.Constant.text, doc->u.Constant.size, quotes_of(MULTI_QUOTES, 2));
        PyList rest = {body.items + 1, body.count - 1};
        traverse_list(u, rest);
    } else {
        traverse_list(u, body);
    }
}

static void type_params(Unparser *u, PyList params) {
    if (!params.count) return;
    write(u, "[");
    interleave(u, ", ", params);
    write(u, "]");
}

static void fstring_inner(Unparser *u, const PyNode *node, bool is_format_spec);

static char *unparse_inner(Unparser *u, const PyNode *inner) {
    Unparser nested = {0};
    nested.arena = u->arena;
    set_precedence(&nested, next_precedence(P_TEST), inner);
    traverse(&nested, inner);
    md_buf_reserve(&nested.out, 0);
    char *text = md_buf_take(&nested.out, u->arena);
    md_buf_free(&nested.out);
    md_vec_free(&nested.precedences);
    return text;
}

static void formatted_value(Unparser *u, const PyNode *n) {
    write(u, "{");
    char *expr = unparse_inner(u, n->u.FormattedValue.value);
    if (expr[0] == '{') write(u, " ");
    write(u, expr);
    if (n->u.FormattedValue.conversion != -1) {
        char conversion[3] = {'!', (char)n->u.FormattedValue.conversion, 0};
        write(u, conversion);
    }
    if (n->u.FormattedValue.format_spec) {
        write(u, ":");
        fstring_inner(u, n->u.FormattedValue.format_spec, true);
    }
    write(u, "}");
}

static void fstring_inner(Unparser *u, const PyNode *node, bool is_format_spec) {
    if (node->kind == PY_JoinedStr) {
        for (size_t i = 0; i < node->u.JoinedStr.values.count; ++i) fstring_inner(u, node->u.JoinedStr.values.items[i], is_format_spec);
    } else if (node->kind == PY_Constant && node->u.Constant.kind == PY_C_STR) {
        MdBuf buf = {0};
        md_buf_reserve(&buf, 0);
        for (size_t i = 0; i < node->u.Constant.size; ++i) {
            char c = node->u.Constant.text[i];
            if (c == '{') md_buf_put(&buf, "{{");
            else if (c == '}') md_buf_put(&buf, "}}");
            else if (is_format_spec && c == '\\') md_buf_put(&buf, "\\\\");
            else if (is_format_spec && c == '\'') md_buf_put(&buf, "\\'");
            else if (is_format_spec && c == '"') md_buf_put(&buf, "\\\"");
            else if (is_format_spec && c == '\n') md_buf_put(&buf, "\\n");
            else md_buf_putc(&buf, c);
        }
        write(u, buf.data);
        md_buf_free(&buf);
    } else if (node->kind == PY_FormattedValue) {
        formatted_value(u, node);
    }
}

static void joined_str(Unparser *u, const PyNode *n) {
    write(u, "f");
    size_t count = n->u.JoinedStr.values.count;
    char **parts = md_alloc(u->arena, (count + 1) * sizeof *parts);
    bool *constant = md_alloc(u->arena, (count + 1) * sizeof *constant);
    for (size_t i = 0; i < count; ++i) {
        const PyNode *value = n->u.JoinedStr.values.items[i];
        Unparser buffered = *u;
        buffered.out = (MdBuf){0};
        md_buf_reserve(&buffered.out, 0);
        fstring_inner(&buffered, value, false);
        parts[i] = md_buf_take(&buffered.out, u->arena);
        md_buf_free(&buffered.out);
        u->precedences = buffered.precedences;
        constant[i] = value->kind == PY_Constant;
    }
    Quotes quote_types = quotes_of(ALL_QUOTES, 4);
    bool fallback_to_repr = false;
    char **written = md_alloc(u->arena, (count + 1) * sizeof *written);
    for (size_t i = 0; i < count; ++i) {
        char *value = parts[i];
        if (constant[i]) {
            Quotes new_types;
            value = str_literal_helper(u, value, strlen(value), quote_types, true, &new_types);
            bool disjoint = true;
            for (size_t a = 0; a < new_types.count; ++a) {
                for (size_t b = 0; b < quote_types.count; ++b) disjoint = disjoint && !md_equal(new_types.items[a], quote_types.items[b]);
            }
            if (disjoint) {
                fallback_to_repr = true;
                break;
            }
            quote_types = new_types;
        } else {
            if (strchr(value, '\n')) {
                Quotes multi = {{0}, 0};
                for (size_t k = 0; k < quote_types.count; ++k) {
                    if (multi_quote(quote_types.items[k])) multi.items[multi.count++] = quote_types.items[k];
                }
                quote_types = multi;
            }
            Quotes kept = {{0}, 0};
            for (size_t k = 0; k < quote_types.count; ++k) {
                if (!strstr(value, quote_types.items[k])) kept.items[kept.count++] = quote_types.items[k];
            }
            if (kept.count) quote_types = kept;
        }
        written[i] = value;
    }
    if (fallback_to_repr) {
        quote_types.count = 1;
        quote_types.items[0] = "'''";
        for (size_t i = 0; i < count; ++i) {
            if (constant[i]) {
                char *quoted = md_format(u->arena, "\"%s", parts[i]);
                char *repr = py_str_repr(u->arena, quoted, strlen(quoted));
                size_t length = strlen(repr);
                written[i] = md_strndup(u->arena, repr + 2, length - 3);
            } else {
                written[i] = parts[i];
            }
        }
    }
    write(u, quote_types.items[0]);
    for (size_t i = 0; i < count; ++i) write(u, written[i]);
    write(u, quote_types.items[0]);
}

static void function_helper(Unparser *u, const PyNode *n, const char *keyword) {
    maybe_newline(u);
    for (size_t i = 0; i < n->u.FunctionDef.decorator_list.count; ++i) {
        fill(u, "@");
        traverse(u, n->u.FunctionDef.decorator_list.items[i]);
    }
    fill(u, md_format(u->arena, "%s %s", keyword, n->u.FunctionDef.name));
    type_params(u, n->u.FunctionDef.type_params);
    write(u, "(");
    traverse(u, n->u.FunctionDef.args);
    write(u, ")");
    if (n->u.FunctionDef.returns) {
        write(u, " -> ");
        traverse(u, n->u.FunctionDef.returns);
    }
    write(u, ":");
    ++u->indent;
    docstring_and_body(u, n, n->u.FunctionDef.body);
    --u->indent;
}

static void try_helper(Unparser *u, const PyNode *n, bool star) {
    bool previous = u->in_try_star;
    u->in_try_star = star;
    fill(u, "try");
    block_body(u, n->u.Try.body, NULL);
    traverse_list(u, n->u.Try.handlers);
    if (n->u.Try.orelse.count) {
        fill(u, "else");
        block_body(u, n->u.Try.orelse, NULL);
    }
    if (n->u.Try.finalbody.count) {
        fill(u, "finally");
        block_body(u, n->u.Try.finalbody, NULL);
    }
    u->in_try_star = previous;
}

static void comprehension_tail(Unparser *u, PyList generators) {
    traverse_list(u, generators);
}

static void traverse(Unparser *u, const PyNode *n) {
    if (!n) return;
    switch (n->kind) {
    case PY_Module: docstring_and_body(u, n, n->u.Module.body); break;
    case PY_Expr:
        fill(u, "");
        set_precedence(u, P_YIELD, n->u.Expr.value);
        traverse(u, n->u.Expr.value);
        break;
    case PY_NamedExpr: {
        bool opened = open_parens(u, P_NAMED_EXPR, n);
        set_precedence(u, P_ATOM, n->u.NamedExpr.target);
        set_precedence(u, P_ATOM, n->u.NamedExpr.value);
        traverse(u, n->u.NamedExpr.target);
        write(u, " := ");
        traverse(u, n->u.NamedExpr.value);
        close_parens(u, opened);
        break;
    }
    case PY_Import:
        fill(u, "import ");
        interleave(u, ", ", n->u.Import.names);
        break;
    case PY_ImportFrom:
        fill(u, "from ");
        for (int i = 0; i < n->u.ImportFrom.level; ++i) write(u, ".");
        if (n->u.ImportFrom.module) write(u, n->u.ImportFrom.module);
        write(u, " import ");
        interleave(u, ", ", n->u.ImportFrom.names);
        break;
    case PY_Assign:
        fill(u, "");
        for (size_t i = 0; i < n->u.Assign.targets.count; ++i) {
            set_precedence(u, P_TUPLE, n->u.Assign.targets.items[i]);
            traverse(u, n->u.Assign.targets.items[i]);
            write(u, " = ");
        }
        traverse(u, n->u.Assign.value);
        break;
    case PY_AugAssign:
        fill(u, "");
        traverse(u, n->u.AugAssign.target);
        write(u, md_format(u->arena, " %s= ", binop_text(n->u.AugAssign.op)));
        traverse(u, n->u.AugAssign.value);
        break;
    case PY_AnnAssign: {
        fill(u, "");
        bool parens = !n->u.AnnAssign.simple && n->u.AnnAssign.target->kind == PY_Name;
        if (parens) write(u, "(");
        traverse(u, n->u.AnnAssign.target);
        if (parens) write(u, ")");
        write(u, ": ");
        traverse(u, n->u.AnnAssign.annotation);
        if (n->u.AnnAssign.value) {
            write(u, " = ");
            traverse(u, n->u.AnnAssign.value);
        }
        break;
    }
    case PY_Return:
        fill(u, "return");
        if (n->u.Return.value) {
            write(u, " ");
            traverse(u, n->u.Return.value);
        }
        break;
    case PY_Pass: fill(u, "pass"); break;
    case PY_Break: fill(u, "break"); break;
    case PY_Continue: fill(u, "continue"); break;
    case PY_Delete:
        fill(u, "del ");
        interleave(u, ", ", n->u.Delete.targets);
        break;
    case PY_Assert:
        fill(u, "assert ");
        traverse(u, n->u.Assert.test);
        if (n->u.Assert.msg) {
            write(u, ", ");
            traverse(u, n->u.Assert.msg);
        }
        break;
    case PY_Global:
    case PY_Nonlocal:
        fill(u, n->kind == PY_Global ? "global " : "nonlocal ");
        for (size_t i = 0; i < n->u.Global.names.count; ++i) {
            if (i) write(u, ", ");
            write(u, n->u.Global.names.items[i]);
        }
        break;
    case PY_Await: {
        bool opened = open_parens(u, P_AWAIT, n);
        write(u, "await");
        if (n->u.Await.value) {
            write(u, " ");
            set_precedence(u, P_ATOM, n->u.Await.value);
            traverse(u, n->u.Await.value);
        }
        close_parens(u, opened);
        break;
    }
    case PY_Yield: {
        bool opened = open_parens(u, P_YIELD, n);
        write(u, "yield");
        if (n->u.Yield.value) {
            write(u, " ");
            set_precedence(u, P_ATOM, n->u.Yield.value);
            traverse(u, n->u.Yield.value);
        }
        close_parens(u, opened);
        break;
    }
    case PY_YieldFrom: {
        bool opened = open_parens(u, P_YIELD, n);
        write(u, "yield from ");
        set_precedence(u, P_ATOM, n->u.Yield.value);
        traverse(u, n->u.Yield.value);
        close_parens(u, opened);
        break;
    }
    case PY_Raise:
        fill(u, "raise");
        if (!n->u.Raise.exc) break;
        write(u, " ");
        traverse(u, n->u.Raise.exc);
        if (n->u.Raise.cause) {
            write(u, " from ");
            traverse(u, n->u.Raise.cause);
        }
        break;
    case PY_Try: try_helper(u, n, false); break;
    case PY_TryStar: try_helper(u, n, true); break;
    case PY_ExceptHandler:
        fill(u, u->in_try_star ? "except*" : "except");
        if (n->u.ExceptHandler.type) {
            write(u, " ");
            traverse(u, n->u.ExceptHandler.type);
        }
        if (n->u.ExceptHandler.name) {
            write(u, " as ");
            write(u, n->u.ExceptHandler.name);
        }
        block_body(u, n->u.ExceptHandler.body, NULL);
        break;
    case PY_ClassDef: {
        maybe_newline(u);
        for (size_t i = 0; i < n->u.ClassDef.decorator_list.count; ++i) {
            fill(u, "@");
            traverse(u, n->u.ClassDef.decorator_list.items[i]);
        }
        fill(u, md_format(u->arena, "class %s", n->u.ClassDef.name));
        type_params(u, n->u.ClassDef.type_params);
        bool parens = n->u.ClassDef.bases.count || n->u.ClassDef.keywords.count;
        if (parens) write(u, "(");
        bool comma = false;
        for (size_t i = 0; i < n->u.ClassDef.bases.count; ++i) {
            if (comma) write(u, ", ");
            comma = true;
            traverse(u, n->u.ClassDef.bases.items[i]);
        }
        for (size_t i = 0; i < n->u.ClassDef.keywords.count; ++i) {
            if (comma) write(u, ", ");
            comma = true;
            traverse(u, n->u.ClassDef.keywords.items[i]);
        }
        if (parens) write(u, ")");
        write(u, ":");
        ++u->indent;
        docstring_and_body(u, n, n->u.ClassDef.body);
        --u->indent;
        break;
    }
    case PY_FunctionDef: function_helper(u, n, "def"); break;
    case PY_AsyncFunctionDef: function_helper(u, n, "async def"); break;
    case PY_TypeVar:
    case PY_TypeVarTuple:
    case PY_ParamSpec:
        write(u, n->kind == PY_TypeVarTuple ? md_format(u->arena, "*%s", n->u.TypeVar.name)
                 : n->kind == PY_ParamSpec ? md_format(u->arena, "**%s", n->u.TypeVar.name) : n->u.TypeVar.name);
        if (n->u.TypeVar.bound) {
            write(u, ": ");
            traverse(u, n->u.TypeVar.bound);
        }
        if (n->u.TypeVar.default_value) {
            write(u, " = ");
            traverse(u, n->u.TypeVar.default_value);
        }
        break;
    case PY_TypeAlias:
        fill(u, "type ");
        traverse(u, n->u.TypeAlias.name);
        type_params(u, n->u.TypeAlias.type_params);
        write(u, " = ");
        traverse(u, n->u.TypeAlias.value);
        break;
    case PY_For:
    case PY_AsyncFor:
        fill(u, n->kind == PY_For ? "for " : "async for ");
        set_precedence(u, P_TUPLE, n->u.For.target);
        traverse(u, n->u.For.target);
        write(u, " in ");
        traverse(u, n->u.For.iter);
        block_body(u, n->u.For.body, NULL);
        if (n->u.For.orelse.count) {
            fill(u, "else");
            block_body(u, n->u.For.orelse, NULL);
        }
        break;
    case PY_If: {
        fill(u, "if ");
        traverse(u, n->u.If.test);
        block_body(u, n->u.If.body, NULL);
        const PyNode *node = n;
        while (node->u.If.orelse.count == 1 && node->u.If.orelse.items[0]->kind == PY_If) {
            node = node->u.If.orelse.items[0];
            fill(u, "elif ");
            traverse(u, node->u.If.test);
            block_body(u, node->u.If.body, NULL);
        }
        if (node->u.If.orelse.count) {
            fill(u, "else");
            block_body(u, node->u.If.orelse, NULL);
        }
        break;
    }
    case PY_While:
        fill(u, "while ");
        traverse(u, n->u.While.test);
        block_body(u, n->u.While.body, NULL);
        if (n->u.While.orelse.count) {
            fill(u, "else");
            block_body(u, n->u.While.orelse, NULL);
        }
        break;
    case PY_With:
    case PY_AsyncWith:
        fill(u, n->kind == PY_With ? "with " : "async with ");
        interleave(u, ", ", n->u.With.items);
        block_body(u, n->u.With.body, NULL);
        break;
    case PY_JoinedStr: joined_str(u, n); break;
    case PY_FormattedValue: formatted_value(u, n); break;
    case PY_Name: write(u, n->u.Name.id); break;
    case PY_Constant:
        if (n->u.Constant.kind == PY_C_ELLIPSIS) {
            write(u, "...");
            break;
        }
        if (n->u.Constant.string_kind) write(u, "u");
        write_constant(u, &n->u.Constant);
        break;
    case PY_List:
        write(u, "[");
        interleave(u, ", ", n->u.List.elts);
        write(u, "]");
        break;
    case PY_ListComp:
    case PY_GeneratorExp:
    case PY_SetComp: {
        const char *open = n->kind == PY_ListComp ? "[" : n->kind == PY_GeneratorExp ? "(" : "{";
        const char *close = n->kind == PY_ListComp ? "]" : n->kind == PY_GeneratorExp ? ")" : "}";
        write(u, open);
        traverse(u, n->u.ListComp.elt);
        comprehension_tail(u, n->u.ListComp.generators);
        write(u, close);
        break;
    }
    case PY_DictComp:
        write(u, "{");
        traverse(u, n->u.DictComp.key);
        write(u, ": ");
        traverse(u, n->u.DictComp.value);
        comprehension_tail(u, n->u.DictComp.generators);
        write(u, "}");
        break;
    case PY_comprehension:
        write(u, n->u.comprehension.is_async ? " async for " : " for ");
        set_precedence(u, P_TUPLE, n->u.comprehension.target);
        traverse(u, n->u.comprehension.target);
        write(u, " in ");
        set_precedence(u, next_precedence(P_TEST), n->u.comprehension.iter);
        for (size_t i = 0; i < n->u.comprehension.ifs.count; ++i) {
            set_precedence(u, next_precedence(P_TEST), n->u.comprehension.ifs.items[i]);
        }
        traverse(u, n->u.comprehension.iter);
        for (size_t i = 0; i < n->u.comprehension.ifs.count; ++i) {
            write(u, " if ");
            traverse(u, n->u.comprehension.ifs.items[i]);
        }
        break;
    case PY_IfExp: {
        bool opened = open_parens(u, P_TEST, n);
        set_precedence(u, next_precedence(P_TEST), n->u.IfExp.body);
        set_precedence(u, next_precedence(P_TEST), n->u.IfExp.test);
        traverse(u, n->u.IfExp.body);
        write(u, " if ");
        traverse(u, n->u.IfExp.test);
        write(u, " else ");
        set_precedence(u, P_TEST, n->u.IfExp.orelse);
        traverse(u, n->u.IfExp.orelse);
        close_parens(u, opened);
        break;
    }
    case PY_Set:
        if (n->u.Set.elts.count) {
            write(u, "{");
            interleave(u, ", ", n->u.Set.elts);
            write(u, "}");
        } else {
            write(u, "{*()}");
        }
        break;
    case PY_Dict:
        write(u, "{");
        for (size_t i = 0; i < n->u.Dict.values.count; ++i) {
            if (i) write(u, ", ");
            const PyNode *k = i < n->u.Dict.keys.count ? n->u.Dict.keys.items[i] : NULL;
            if (!k) {
                write(u, "**");
                set_precedence(u, P_EXPR, n->u.Dict.values.items[i]);
                traverse(u, n->u.Dict.values.items[i]);
            } else {
                traverse(u, k);
                write(u, ": ");
                traverse(u, n->u.Dict.values.items[i]);
            }
        }
        write(u, "}");
        break;
    case PY_Tuple: {
        bool parens = n->u.List.elts.count == 0 || get_precedence(u, n) > P_TUPLE;
        if (parens) write(u, "(");
        items_view(u, n->u.List.elts);
        if (parens) write(u, ")");
        break;
    }
    case PY_UnaryOp: {
        const char *op = n->u.UnaryOp.op == PY_Invert ? "~" : n->u.UnaryOp.op == PY_Not ? "not"
                       : n->u.UnaryOp.op == PY_UAdd ? "+" : "-";
        int precedence = n->u.UnaryOp.op == PY_Not ? P_NOT : P_FACTOR;
        bool opened = open_parens(u, precedence, n);
        write(u, op);
        if (precedence != P_FACTOR) write(u, " ");
        set_precedence(u, precedence, n->u.UnaryOp.operand);
        traverse(u, n->u.UnaryOp.operand);
        close_parens(u, opened);
        break;
    }
    case PY_BinOp: {
        int precedence = binop_precedence(n->u.BinOp.op);
        bool opened = open_parens(u, precedence, n);
        bool right_assoc = n->u.BinOp.op == PY_Pow;
        set_precedence(u, right_assoc ? next_precedence(precedence) : precedence, n->u.BinOp.left);
        traverse(u, n->u.BinOp.left);
        write(u, md_format(u->arena, " %s ", binop_text(n->u.BinOp.op)));
        set_precedence(u, right_assoc ? precedence : next_precedence(precedence), n->u.BinOp.right);
        traverse(u, n->u.BinOp.right);
        close_parens(u, opened);
        break;
    }
    case PY_Compare: {
        bool opened = open_parens(u, P_CMP, n);
        set_precedence(u, next_precedence(P_CMP), n->u.Compare.left);
        for (size_t i = 0; i < n->u.Compare.comparators.count; ++i) {
            set_precedence(u, next_precedence(P_CMP), n->u.Compare.comparators.items[i]);
        }
        traverse(u, n->u.Compare.left);
        for (size_t i = 0; i < n->u.Compare.comparators.count; ++i) {
            write(u, md_format(u->arena, " %s ", cmpop_text(n->u.Compare.ops[i])));
            traverse(u, n->u.Compare.comparators.items[i]);
        }
        close_parens(u, opened);
        break;
    }
    case PY_BoolOp: {
        int precedence = n->u.BoolOp.op == PY_And ? P_AND : P_OR;
        bool opened = open_parens(u, precedence, n);
        const char *between = n->u.BoolOp.op == PY_And ? " and " : " or ";
        for (size_t i = 0; i < n->u.BoolOp.values.count; ++i) {
            if (i) write(u, between);
            precedence = next_precedence(precedence);
            set_precedence(u, precedence, n->u.BoolOp.values.items[i]);
            traverse(u, n->u.BoolOp.values.items[i]);
        }
        close_parens(u, opened);
        break;
    }
    case PY_Attribute:
        set_precedence(u, P_ATOM, n->u.Attribute.value);
        traverse(u, n->u.Attribute.value);
        if (n->u.Attribute.value->kind == PY_Constant &&
            (n->u.Attribute.value->u.Constant.kind == PY_C_INT || n->u.Attribute.value->u.Constant.kind == PY_C_TRUE ||
             n->u.Attribute.value->u.Constant.kind == PY_C_FALSE)) {
            write(u, " ");
        }
        write(u, ".");
        write(u, n->u.Attribute.attr);
        break;
    case PY_Call: {
        set_precedence(u, P_ATOM, n->u.Call.func);
        traverse(u, n->u.Call.func);
        write(u, "(");
        bool comma = false;
        for (size_t i = 0; i < n->u.Call.args.count; ++i) {
            if (comma) write(u, ", ");
            comma = true;
            traverse(u, n->u.Call.args.items[i]);
        }
        for (size_t i = 0; i < n->u.Call.keywords.count; ++i) {
            if (comma) write(u, ", ");
            comma = true;
            traverse(u, n->u.Call.keywords.items[i]);
        }
        write(u, ")");
        break;
    }
    case PY_Subscript:
        set_precedence(u, P_ATOM, n->u.Subscript.value);
        traverse(u, n->u.Subscript.value);
        write(u, "[");
        if (n->u.Subscript.slice->kind == PY_Tuple && n->u.Subscript.slice->u.List.elts.count) {
            items_view(u, n->u.Subscript.slice->u.List.elts);
        } else {
            traverse(u, n->u.Subscript.slice);
        }
        write(u, "]");
        break;
    case PY_Starred:
        write(u, "*");
        set_precedence(u, P_EXPR, n->u.Starred.value);
        traverse(u, n->u.Starred.value);
        break;
    case PY_Slice:
        if (n->u.Slice.lower) traverse(u, n->u.Slice.lower);
        write(u, ":");
        if (n->u.Slice.upper) traverse(u, n->u.Slice.upper);
        if (n->u.Slice.step) {
            write(u, ":");
            traverse(u, n->u.Slice.step);
        }
        break;
    case PY_Match:
        fill(u, "match ");
        traverse(u, n->u.Match.subject);
        write(u, ":");
        ++u->indent;
        traverse_list(u, n->u.Match.cases);
        --u->indent;
        break;
    case PY_arg:
        write(u, n->u.arg.arg);
        if (n->u.arg.annotation) {
            write(u, ": ");
            traverse(u, n->u.arg.annotation);
        }
        break;
    case PY_arguments: unparse_arguments(u, n); break;
    case PY_keyword:
        if (!n->u.keyword.arg) {
            write(u, "**");
        } else {
            write(u, n->u.keyword.arg);
            write(u, "=");
        }
        traverse(u, n->u.keyword.value);
        break;
    case PY_Lambda: {
        bool opened = open_parens(u, P_TEST, n);
        write(u, "lambda");
        size_t before = u->out.length;
        write(u, " ");
        size_t after_space = u->out.length;
        traverse(u, n->u.Lambda.args);
        if (u->out.length == after_space) {
            u->out.length = before;
            u->out.data[before] = '\0';
        }
        write(u, ": ");
        set_precedence(u, P_TEST, n->u.Lambda.body);
        traverse(u, n->u.Lambda.body);
        close_parens(u, opened);
        break;
    }
    case PY_alias:
        write(u, n->u.alias.name);
        if (n->u.alias.asname) {
            write(u, " as ");
            write(u, n->u.alias.asname);
        }
        break;
    case PY_withitem:
        traverse(u, n->u.withitem.context_expr);
        if (n->u.withitem.optional_vars) {
            write(u, " as ");
            traverse(u, n->u.withitem.optional_vars);
        }
        break;
    case PY_match_case:
        fill(u, "case ");
        traverse(u, n->u.match_case.pattern);
        if (n->u.match_case.guard) {
            write(u, " if ");
            traverse(u, n->u.match_case.guard);
        }
        block_body(u, n->u.match_case.body, NULL);
        break;
    case PY_MatchValue: traverse(u, n->u.MatchValue.value); break;
    case PY_MatchSingleton: write_constant(u, &n->u.MatchSingleton.value); break;
    case PY_MatchSequence:
        write(u, "[");
        interleave(u, ", ", n->u.MatchSequence.patterns);
        write(u, "]");
        break;
    case PY_MatchStar:
        write(u, md_format(u->arena, "*%s", n->u.MatchStar.name ? n->u.MatchStar.name : "_"));
        break;
    case PY_MatchMapping:
        write(u, "{");
        for (size_t i = 0; i < n->u.MatchMapping.keys.count; ++i) {
            if (i) write(u, ", ");
            traverse(u, n->u.MatchMapping.keys.items[i]);
            write(u, ": ");
            traverse(u, n->u.MatchMapping.patterns.items[i]);
        }
        if (n->u.MatchMapping.rest) {
            if (n->u.MatchMapping.keys.count) write(u, ", ");
            write(u, md_format(u->arena, "**%s", n->u.MatchMapping.rest));
        }
        write(u, "}");
        break;
    case PY_MatchClass:
        set_precedence(u, P_ATOM, n->u.MatchClass.cls);
        traverse(u, n->u.MatchClass.cls);
        write(u, "(");
        interleave(u, ", ", n->u.MatchClass.patterns);
        if (n->u.MatchClass.kwd_attrs.count) {
            if (n->u.MatchClass.patterns.count) write(u, ", ");
            for (size_t i = 0; i < n->u.MatchClass.kwd_attrs.count; ++i) {
                if (i) write(u, ", ");
                write(u, md_format(u->arena, "%s=", n->u.MatchClass.kwd_attrs.items[i]));
                traverse(u, n->u.MatchClass.kwd_patterns.items[i]);
            }
        }
        write(u, ")");
        break;
    case PY_MatchAs:
        if (!n->u.MatchAs.name) {
            write(u, "_");
        } else if (!n->u.MatchAs.pattern) {
            write(u, n->u.MatchAs.name);
        } else {
            bool opened = open_parens(u, P_TEST, n);
            set_precedence(u, P_BOR, n->u.MatchAs.pattern);
            traverse(u, n->u.MatchAs.pattern);
            write(u, md_format(u->arena, " as %s", n->u.MatchAs.name));
            close_parens(u, opened);
        }
        break;
    case PY_MatchOr: {
        bool opened = open_parens(u, P_BOR, n);
        for (size_t i = 0; i < n->u.MatchOr.patterns.count; ++i) {
            set_precedence(u, next_precedence(P_BOR), n->u.MatchOr.patterns.items[i]);
        }
        interleave(u, " | ", n->u.MatchOr.patterns);
        close_parens(u, opened);
        break;
    }
    default: break;
    }
}

char *py_unparse(MdArena *arena, const PyNode *node) {
    Unparser u = {0};
    u.arena = arena;
    md_buf_reserve(&u.out, 0);
    traverse(&u, node);
    char *text = md_buf_take(&u.out, arena);
    md_buf_free(&u.out);
    md_vec_free(&u.precedences);
    return text;
}
