/* Derived from CPython, Copyright (c) 2001 Python Software Foundation; All Rights Reserved. Python Software
 * Foundation License Version 2: see THIRD_PARTY_NOTICES.md at the repository root, which also summarises the
 * changes made. */
/* Python 3.13's tokenizer and parser for ```algodown blocks, giving the tree and positions ast.parse() gives.
 * The grammar follows CPython's Grammar/python.gram rule by rule; a node spans the tokens its rule consumed. */
#include "pyast.h"

#include <errno.h>
#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------------------------------------ tokens */

typedef enum { T_NAME, T_NUMBER, T_STRING, T_OP, T_NEWLINE, T_INDENT, T_DEDENT, T_END } TokenType;

typedef struct {
    TokenType type;
    const char *text;           /* into the source */
    size_t size;
    int line, col, end_line, end_col;
    int level;                  /* how many brackets are open after this token */
} Token;

/* The deepest tree a program may have: see py_too_deep(). */
enum { TREE_LIMIT = 1000 };

typedef struct Parser Parser;

typedef struct {
    Parser *p;
    const char *s;
    size_t i, length;
    int line;
    size_t line_start;
} Lexer;

/* The tokenizer runs on demand, as CPython's does: the parser asks for tokens, so an error in the source comes
 * up when the parser reaches it, and a parse error earlier in the source wins. */
struct Parser {
    MdArena *arena;
    MD_VEC(Token *) tokens;     /* arena-allocated, so pointers to them stay valid as more are read */
    size_t pos, furthest;       /* the next token; the furthest token the parser has looked at */
    jmp_buf *fail;
    PySyntaxError *error;
    int line_base, col_base;
    Lexer lx;
    MD_VEC(int) indents;
    MD_VEC(Token) brackets;     /* the open brackets, as read (before the shift below) */
    bool at_line_start, continued, line_has_tokens, lexed_all;
    int shift_line, shift_col;  /* added to positions: where this text sits in a larger source (line 1 only for
                                   columns) */
    jmp_buf *checking;          /* set while reading the rest of the source after a parse error */
    bool in_fstring;            /* parsing an f-string replacement field */
    Parser *outer;              /* the parser of the source an f-string field sits in */
    int speculating;            /* inside speculate(): errors don't read the rest of the source */
    int nesting;                /* open prefix operators, powers, lambdas and `else` branches */
    int elifs;                  /* the `elif` branches being read */
    bool lex_failed;            /* the error being raised is the tokenizer's */
    bool generic_failure;       /* the error being raised is the generic "invalid syntax" (a rule not matching) */
};

MD_NORETURN static void syntax_error_at(Parser *p, int line, int col, const char *msg) {
    p->error->msg = msg;
    p->error->lineno = line + p->line_base;
    p->error->offset = col + 1;
    longjmp(*p->fail, 1);
}

static const char *const OPERATORS[] = {
    "**=", "//=", ">>=", "<<=", "...", "!=", "->", "**", "//", "<<", ">>", "<=", ">=", "==", "+=", "-=", "*=", "/=",
    "%=", "&=", "|=", "^=", "@=", ":=", "(", ")", "[", "]", "{", "}", ",", ":", ".", ";", "+", "-", "*", "/", "|",
    "&", "<", ">", "=", "%", "~", "^", "@", "!", NULL};

static bool name_start(unsigned char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' || ch >= 0x80;
}

static bool name_char(unsigned char ch) {
    return name_start(ch) || (ch >= '0' && ch <= '9');
}

static int lex_col(const Lexer *lx) {
    return (int)(lx->i - lx->line_start);
}

static void lex_newline(Lexer *lx) {
    ++lx->i;
    ++lx->line;
    lx->line_start = lx->i;
}

static void push_token(Parser *p, TokenType type, const char *text, size_t size, int line, int col, int end_line,
                       int end_col) {
    Token *token = md_alloc(p->arena, sizeof *token);
    *token = (Token){type, text, size, line + p->shift_line, col + (line == 1 ? p->shift_col : 0),
                     end_line + p->shift_line, end_col + (end_line == 1 ? p->shift_col : 0), (int)p->brackets.count};
    md_vec_push(&p->tokens, token);
}

/* A tokenizer error. `direct` errors are the ones CPython's tokenizer raises itself; they also win over an
 * earlier parse error when the rest of the source is read (see check_rest). The others (a bad unindent, a stray
 * backslash) are only reported when the parser reaches them. */
MD_NORETURN static void lex_error(Parser *p, bool direct, int line, int col, const char *msg) {
    if (line == 1) col += p->shift_col;
    line += p->shift_line;
    if (p->checking) {
        if (direct) {
            p->error->msg = msg;
            p->error->lineno = line + p->line_base;
            p->error->offset = col + 1;
        }
        longjmp(*p->checking, 1);
    }
    p->lex_failed = true;
    syntax_error_at(p, line, col, msg);
}

/* Decodes the UTF-8 character at `at`; returns its size in bytes. A malformed or truncated sequence (a stray
 * continuation byte, a lead byte not followed by enough continuation bytes, as at the end of the text) is one
 * byte, U+FFFD: the continuation bytes are checked before they are read, so the NUL ending the text stops it. */
static size_t utf8_char(const char *at, unsigned long *code) {
    unsigned char lead = (unsigned char)*at;
    size_t size = lead < 0x80 ? 1 : lead < 0xC0 ? 0 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : lead < 0xF8 ? 4 : 0;
    for (size_t i = 1; i < size; ++i) {
        if (((unsigned char)at[i] & 0xC0) != 0x80) size = 0;
    }
    if (size == 0) {
        *code = 0xFFFDul;
        return 1;
    }
    *code = lead;
    if (size == 2) *code = ((lead & 0x1Ful) << 6) | ((unsigned char)at[1] & 0x3Ful);
    else if (size == 3) *code = ((lead & 0x0Ful) << 12) | (((unsigned char)at[1] & 0x3Ful) << 6) | ((unsigned char)at[2] & 0x3Ful);
    else if (size == 4) *code = ((lead & 0x07ul) << 18) | (((unsigned char)at[1] & 0x3Ful) << 12) |
                                (((unsigned char)at[2] & 0x3Ful) << 6) | ((unsigned char)at[3] & 0x3Ful);
    return size;
}

/* The character at a position, as Python names it in errors: "invalid character '€' (U+20AC)". */
static const char *invalid_character(Parser *p, const char *at) {
    unsigned long code;
    size_t size = utf8_char(at, &code);
    if (!py_isprintable(code)) return md_format(p->arena, "invalid non-printable character U+%04lX", code);
    return md_format(p->arena, "invalid character '%.*s' (U+%04lX)", (int)size, at, code);
}

static bool string_prefix(const char *s, size_t length, size_t *prefix) {
    /* r u b br rb f fr rf, any case */
    static const char *const prefixes[] = {"br", "rb", "fr", "rf", "r", "u", "b", "f", NULL};
    for (const char *const *pre = prefixes; *pre; ++pre) {
        size_t n = strlen(*pre);
        if (n >= length) continue;
        bool match = true;
        for (size_t k = 0; k < n; ++k) match = match && md_lower(s[k]) == (*pre)[k];
        if (match && (s[n] == '\'' || s[n] == '"')) {
            *prefix = n;
            return true;
        }
    }
    return false;
}

/* Strings. F-strings are read as CPython 3.12+ reads them: a replacement field holds an expression (which may hold
 * strings, even in the same quotes), a format spec is text, and an error met inside an f-string never wins over an
 * earlier parse error (see check_rest). */
typedef struct {
    char quote;
    int size;               /* 1 or 3 */
    int line, col;          /* where the f-string starts */
} FString;

static bool skip_string(Lexer *lx, size_t prefix, int line, int col, const FString *enclosing);

MD_NORETURN static void unterminated(Lexer *lx, bool fstring, int size, int line, int col, const FString *enclosing,
                                     char quote) {
    Parser *p = lx->p;
    /* An unterminated string in a field, in the f-string's own quotes: the field's '}' is what's missing. */
    if (enclosing && enclosing->quote == quote && enclosing->size == size) {
        lex_error(p, false, line, col, "f-string: expecting '}'");
    }
    const char *kind = fstring ? "f-string" : "string";
    const char *msg = size == 3
        ? md_format(p->arena, "unterminated triple-quoted %s literal (detected at line %d)", kind,
                    lx->line > 1 && lx->i == lx->line_start ? lx->line - 1 : lx->line)
        : md_format(p->arena, "unterminated %s literal (detected at line %d)", kind, line);
    lex_error(p, !fstring && !enclosing, line, col, msg);
}

/* A replacement field from its '{' to its '}'. Returns true if the f-string's closing quote came first (in a format
 * spec), which ends the f-string there. */
static bool skip_field(Lexer *lx, const FString *fs, bool raw) {
    Parser *p = lx->p;
    const char *s = lx->s;
    char stack[200];
    int depth = 0;
    ++lx->i;    /* { */
    for (;;) {
        if (lx->i >= lx->length) unterminated(lx, true, fs->size, fs->line, fs->col, NULL, fs->quote);
        char ch = s[lx->i];
        int line = lx->line, col = lex_col(lx);
        if (ch == '\n') {
            if (fs->size == 1) unterminated(lx, true, 1, fs->line, fs->col, NULL, fs->quote);
            lex_newline(lx);
            continue;
        }
        size_t prefix = 0;
        if (ch == '\'' || ch == '"' || (name_start((unsigned char)ch) && (lx->i == 0 || !name_char((unsigned char)s[lx->i - 1])) &&
                                        string_prefix(s + lx->i, lx->length - lx->i, &prefix))) {
            skip_string(lx, prefix, line, col, fs);
            continue;
        }
        if (ch == '(' || ch == '[' || ch == '{') {
            if (depth == (int)sizeof stack) lex_error(p, true, line, col, "too many nested parentheses");
            stack[depth++] = ch;
            ++lx->i;
            continue;
        }
        if (ch == ')' || ch == ']' || (ch == '}' && depth > 0)) {
            if (!depth) lex_error(p, false, line, col, md_format(p->arena, "f-string: unmatched '%c'", ch));
            char open = stack[depth - 1];
            char expected = open == '(' ? ')' : open == '[' ? ']' : '}';
            if (ch != expected) {
                lex_error(p, false, line, col, md_format(p->arena, "closing parenthesis '%c' does not match opening "
                                                                   "parenthesis '%c'", ch, open));
            }
            --depth;
            ++lx->i;
            continue;
        }
        if (ch == '}') {
            ++lx->i;
            return false;
        }
        if (ch == '\\') lex_error(p, false, line, col + 1, "unexpected character after line continuation character");
        if (ch == ':' && depth == 0) {
            /* The format spec: text, with nested fields, up to the field's '}'. */
            ++lx->i;
            for (;;) {
                if (lx->i >= lx->length) unterminated(lx, true, fs->size, fs->line, fs->col, NULL, fs->quote);
                char c = s[lx->i];
                if (c == '\n') {
                    if (fs->size == 1) unterminated(lx, true, 1, fs->line, fs->col, NULL, fs->quote);
                    lex_newline(lx);
                    continue;
                }
                if (c == fs->quote && (fs->size == 1 || (s[lx->i + 1] == c && s[lx->i + 2] == c))) return true;
                if (c == '{') {
                    if (skip_field(lx, fs, raw)) return true;
                    continue;
                }
                if (c == '}') {
                    ++lx->i;
                    return false;
                }
                if (c == '\\' && !raw && lx->i + 1 < lx->length && s[lx->i + 1] != '\n') ++lx->i;
                ++lx->i;
            }
        }
        ++lx->i;
    }
}

/* Skips a string literal (with its prefix) from lx->i. Returns false. */
static bool skip_string(Lexer *lx, size_t prefix, int line, int col, const FString *enclosing) {
    const char *s = lx->s;
    size_t start = lx->i;
    bool raw = false, fstring = false;
    for (size_t k = 0; k < prefix; ++k) {
        raw = raw || md_lower(s[start + k]) == 'r';
        fstring = fstring || md_lower(s[start + k]) == 'f';
    }
    lx->i = start + prefix;
    char quote = s[lx->i];
    int size = lx->i + 2 < lx->length && s[lx->i + 1] == quote && s[lx->i + 2] == quote ? 3 : 1;
    lx->i += (size_t)size;
    FString fs = {quote, size, line, col};
    for (;;) {
        if (lx->i >= lx->length) unterminated(lx, fstring, size, line, col, enclosing, quote);
        char ch = s[lx->i];
        if (ch == '\\') {
            if (lx->i + 1 < lx->length && s[lx->i + 1] == '\n') {
                ++lx->i;
                lex_newline(lx);
            } else if (fstring && (s[lx->i + 1] == '{' || s[lx->i + 1] == '}')) {
                ++lx->i;    /* a backslash doesn't escape an f-string's braces */
            } else {
                lx->i += lx->i + 1 < lx->length ? 2 : 1;
            }
            continue;
        }
        if (ch == '\n') {
            if (size == 1) unterminated(lx, fstring, 1, line, col, enclosing, quote);
            lex_newline(lx);
            continue;
        }
        if (fstring && ch == '{') {
            if (s[lx->i + 1] == '{') {
                lx->i += 2;
                continue;
            }
            if (skip_field(lx, &fs, raw)) {
                lx->i += (size_t)size;
                return false;
            }
            continue;
        }
        if (fstring && ch == '}') {
            if (s[lx->i + 1] == '}') {
                lx->i += 2;
                continue;
            }
            lex_error(lx->p, false, lx->line, lex_col(lx), "f-string: single '}' is not allowed");
        }
        if (ch == quote && (size == 1 || (s[lx->i + 1] == quote && s[lx->i + 2] == quote))) {
            lx->i += (size_t)size;
            return false;
        }
        ++lx->i;
    }
}

static void lex_string(Lexer *lx, size_t start, int start_line, int start_col, size_t prefix) {
    lx->i = start;
    skip_string(lx, prefix, start_line, start_col, NULL);
    push_token(lx->p, T_STRING, lx->s + start, lx->i - start, start_line, start_col, lx->line, lex_col(lx));
}

static void lex_number(Lexer *lx, int line, int col) {
    Parser *p = lx->p;
    size_t start = lx->i;
    const char *s = lx->s;
    size_t i = lx->i;
    bool is_float = false;
    if (s[i] == '0' && i + 1 < lx->length && strchr("xXoObB", s[i + 1])) {
        char base = md_lower(s[i + 1]);
        i += 2;
        for (;;) {
            if (s[i] == '_') ++i;
            char c = s[i];
            bool ok = base == 'x' ? (md_digit(c) || (md_lower(c) >= 'a' && md_lower(c) <= 'f'))
                    : base == 'o' ? (c >= '0' && c <= '7') : (c == '0' || c == '1');
            if (!ok) break;
            while (i < lx->length) {
                c = s[i];
                ok = base == 'x' ? (md_digit(c) || (md_lower(c) >= 'a' && md_lower(c) <= 'f'))
                   : base == 'o' ? (c >= '0' && c <= '7') : (c == '0' || c == '1');
                if (!ok) break;
                ++i;
            }
            if (s[i] != '_') break;
        }
        if (i == start + 2 || s[i - 1] == '_') {
            const char *name = base == 'x' ? "hexadecimal" : base == 'o' ? "octal" : "binary";
            lex_error(p, true, line, col, md_format(p->arena, "invalid %s literal", name));
        }
    } else {
        while (i < lx->length && (md_digit(s[i]) || (s[i] == '_' && i + 1 < lx->length && md_digit(s[i + 1])))) ++i;
        if (s[i] == '.') {
            is_float = true;
            ++i;
            while (i < lx->length && (md_digit(s[i]) || (s[i] == '_' && i + 1 < lx->length && md_digit(s[i + 1])))) ++i;
        }
        if ((s[i] == 'e' || s[i] == 'E') &&
            (md_digit(s[i + 1]) || ((s[i + 1] == '+' || s[i + 1] == '-') && md_digit(s[i + 2])))) {
            is_float = true;
            i += 2;
            while (i < lx->length && (md_digit(s[i]) || (s[i] == '_' && i + 1 < lx->length && md_digit(s[i + 1])))) ++i;
        }
        if (s[i] == 'j' || s[i] == 'J') ++i;
        else if (!is_float && i - start > 1 && s[start] == '0') {
            bool zeros = true;
            for (size_t k = start; k < i; ++k) zeros = zeros && (s[k] == '0' || s[k] == '_');
            if (!zeros) {
                lex_error(p, true, line, col, "leading zeros in decimal integer literals are not permitted; use an 0o "
                                              "prefix for octal integers");
            }
        }
    }
    if (i < lx->length && name_char((unsigned char)s[i])) {
        lex_error(p, true, line, col + (int)(i - start), is_float ? "invalid decimal literal" : "invalid decimal literal");
    }
    lx->i = i;
    push_token(p, T_NUMBER, s + start, i - start, line, col, line, col + (int)(i - start));
}

static void lex_start(Parser *p, const char *source) {
    p->lx = (Lexer){p, source, 0, strlen(source), 1, 0};
    md_vec_push(&p->indents, 0);
    p->at_line_start = true;
}

/* The end of the source: the last NEWLINE, the DEDENTs and ENDMARKER, or the error for a bracket left open. */
static void lex_end(Parser *p) {
    Lexer *lx = &p->lx;
    if (p->brackets.count) {
        Token open = md_vec_last(&p->brackets);
        const char *msg = md_format(p->arena, "'%c' was never closed", open.text[0]);
        if (p->checking) {
            /* CPython reports it instead of the parse error only when the parse error is on a later line. */
            int line = open.line + p->shift_line + p->line_base;
            if (p->error->lineno > line) {
                p->error->msg = msg;
                p->error->lineno = line;
                p->error->offset = open.col + 1;
            }
            longjmp(*p->checking, 1);
        }
        lex_error(p, true, open.line, open.col, msg);
    }
    int col = lex_col(lx);
    /* ENDMARKER (and the last DEDENTs) sit on the last line: the line before the final newline, if any. */
    int end_line = lx->line > 1 && lx->i == lx->line_start ? lx->line - 1 : lx->line;
    if (p->line_has_tokens) push_token(p, T_NEWLINE, lx->s + lx->i, 0, lx->line, col, lx->line, col + 1);
    while (p->indents.count > 1) {
        --p->indents.count;
        push_token(p, T_DEDENT, lx->s + lx->i, 0, end_line, 0, end_line, 0);
    }
    push_token(p, T_END, lx->s + lx->i, 0, end_line, 0, end_line, 0);
    p->lexed_all = true;
}

/* Reads the source until there is at least one more token. */
static void lex_more(Parser *p) {
    Lexer *lx = &p->lx;
    size_t before = p->tokens.count;
    while (p->tokens.count == before) {
        if (lx->i >= lx->length) {
            lex_end(p);
            return;
        }
        if (p->at_line_start && p->brackets.count == 0 && !p->continued) {
            /* Indentation of a new logical line. */
            int column = 0;
            size_t k = lx->i;
            while (k < lx->length && (lx->s[k] == ' ' || lx->s[k] == '\t' || lx->s[k] == '\f')) {
                if (lx->s[k] == ' ') ++column;
                else if (lx->s[k] == '\t') column = (column / 8 + 1) * 8;
                else column = 0;
                ++k;
            }
            if (k >= lx->length || lx->s[k] == '\n' || lx->s[k] == '#' || (lx->s[k] == '\r')) {
                /* A blank or comment-only line makes no tokens. */
                while (k < lx->length && lx->s[k] != '\n') ++k;
                lx->i = k;
                if (lx->i < lx->length) lex_newline(lx);
                continue;
            }
            if (lx->s[k] == '\\' && k + 1 < lx->length && lx->s[k + 1] == '\n') {
                /* A continuation at the start of a line: indentation comes from the next line. */
            }
            lx->i = k;
            int col = lex_col(lx);
            if (column > md_vec_last(&p->indents)) {
                /* CPython allows 100 levels, and the generated code adds a few of its own. */
                if (p->indents.count > 90) lex_error(p, false, lx->line, col, "too many levels of indentation");
                md_vec_push(&p->indents, column);
                push_token(p, T_INDENT, lx->s + lx->i, 0, lx->line, 0, lx->line, col);
            } else {
                while (column < md_vec_last(&p->indents)) {
                    --p->indents.count;
                    push_token(p, T_DEDENT, lx->s + lx->i, 0, lx->line, col, lx->line, col);
                }
                if (column != md_vec_last(&p->indents)) {
                    lex_error(p, false, lx->line, col, "unindent does not match any outer indentation level");
                }
            }
            p->at_line_start = false;
        }
        p->continued = false;
        char ch = lx->s[lx->i];
        int line = lx->line, col = lex_col(lx);
        if (ch == ' ' || ch == '\t' || ch == '\f' || ch == '\r') {
            ++lx->i;
            continue;
        }
        if (ch == '#') {
            while (lx->i < lx->length && lx->s[lx->i] != '\n') ++lx->i;
            continue;
        }
        if (ch == '\\') {
            if (lx->i + 1 < lx->length && lx->s[lx->i + 1] == '\n') {
                ++lx->i;
                lex_newline(lx);
                p->continued = true;
                continue;
            }
            if (lx->i + 1 >= lx->length) lex_error(p, false, line, col, "unexpected EOF while parsing");
            lex_error(p, false, line, col + 1, "unexpected character after line continuation character");
        }
        if (ch == '\n') {
            if (p->brackets.count == 0 && p->line_has_tokens) {
                push_token(p, T_NEWLINE, lx->s + lx->i, 1, line, col, line, col + 1);
                p->line_has_tokens = false;
            }
            lex_newline(lx);
            p->at_line_start = p->brackets.count == 0;
            continue;
        }
        p->line_has_tokens = true;
        size_t prefix = 0;
        if (ch == '\'' || ch == '"' || (name_start((unsigned char)ch) && string_prefix(lx->s + lx->i, lx->length - lx->i, &prefix))) {
            lex_string(lx, lx->i, line, col, prefix);
            continue;
        }
        if (name_start((unsigned char)ch)) {
            size_t start = lx->i;
            while (lx->i < lx->length && name_char((unsigned char)lx->s[lx->i])) ++lx->i;
            /* Non-ASCII characters must be identifier characters, as Python checks after reading the name. */
            for (size_t k = start; k < lx->i;) {
                unsigned char b = (unsigned char)lx->s[k];
                if (b < 0x80) {
                    ++k;
                    continue;
                }
                unsigned long code;
                size_t n = utf8_char(lx->s + k, &code);
                if (!(k == start ? py_id_start(code) : py_id_continue(code))) {
                    lex_error(p, true, line, col + (int)(k - start), invalid_character(p, lx->s + k));
                }
                k += n;
            }
            push_token(p, T_NAME, lx->s + start, lx->i - start, line, col, line, lex_col(lx));
            continue;
        }
        if (md_digit(ch) || (ch == '.' && lx->i + 1 < lx->length && md_digit(lx->s[lx->i + 1]))) {
            lex_number(lx, line, col);
            continue;
        }
        const char *op = NULL;
        for (const char *const *candidate = OPERATORS; *candidate; ++candidate) {
            if (md_starts_with(lx->s + lx->i, *candidate)) {
                op = *candidate;
                break;
            }
        }
        if (!op) {
            /* '$', '?' and '`' are tokens no rule accepts (so "invalid syntax"); control characters are errors. */
            if ((unsigned char)ch < 0x20 || ch == 0x7F) lex_error(p, true, line, col, invalid_character(p, lx->s + lx->i));
            push_token(p, T_OP, lx->s + lx->i, 1, line, col, line, col + 1);
            ++lx->i;
            continue;
        }
        size_t size = strlen(op);
        if (size == 1 && strchr("([{", op[0])) {
            Token open = {T_OP, lx->s + lx->i, 1, line, col, line, col + 1, 0};
            md_vec_push(&p->brackets, open);
            push_token(p, T_OP, lx->s + lx->i, 1, line, col, line, col + 1);
            if (p->brackets.count >= 200) lex_error(p, true, line, col, "too many nested parentheses");
        } else if (size == 1 && strchr(")]}", op[0])) {
            if (!p->brackets.count) lex_error(p, true, line, col, md_format(p->arena, "unmatched '%c'", op[0]));
            Token open = md_vec_last(&p->brackets);
            char expected = open.text[0] == '(' ? ')' : open.text[0] == '[' ? ']' : '}';
            if (op[0] != expected) {
                if (open.line != line) {
                    lex_error(p, true, line, col,
                                    md_format(p->arena, "closing parenthesis '%c' does not match opening parenthesis "
                                                        "'%c' on line %d", op[0], open.text[0], open.line));
                }
                lex_error(p, true, line, col,
                                md_format(p->arena, "closing parenthesis '%c' does not match opening parenthesis '%c'",
                                          op[0], open.text[0]));
            }
            --p->brackets.count;
            push_token(p, T_OP, lx->s + lx->i, 1, line, col, line, col + 1);
        } else {
            push_token(p, T_OP, lx->s + lx->i, size, line, col, line, col + (int)size);
        }
        lx->i += size;
    }
}

/* ------------------------------------------------------------------------------------------------ helpers */

static Token *token_at(Parser *p, size_t i) {
    while (i >= p->tokens.count && !p->lexed_all) lex_more(p);
    if (i >= p->tokens.count) i = p->tokens.count - 1;
    if (i > p->furthest) p->furthest = i;
    return p->tokens.items[i];
}

static Token *tok(Parser *p) {
    return token_at(p, p->pos);
}

static Token *peek(Parser *p, size_t ahead) {
    return token_at(p, p->pos + ahead);
}

static Token *previous(Parser *p) {
    return p->tokens.items[p->pos ? p->pos - 1 : 0];
}

static bool tok_is(const Token *t, TokenType type, const char *text) {
    return t->type == type && (!text || (t->size == strlen(text) && memcmp(t->text, text, t->size) == 0));
}

static bool at_op(Parser *p, const char *op) {
    return tok_is(tok(p), T_OP, op);
}

static bool at_keyword(Parser *p, const char *word) {
    return tok_is(tok(p), T_NAME, word);
}

static Token *advance(Parser *p) {
    Token *t = tok(p);
    if (t->type != T_END) ++p->pos;
    return t;
}

static bool accept_op(Parser *p, const char *op) {
    if (!at_op(p, op)) return false;
    advance(p);
    return true;
}

static bool accept_keyword(Parser *p, const char *word) {
    if (!at_keyword(p, word)) return false;
    advance(p);
    return true;
}

/* After a parse error CPython reads the rest of the source, and an error its tokenizer raises there wins. */
static void check_rest(Parser *p) {
    if (p->in_fstring || p->lexed_all) return;
    jmp_buf here;
    p->checking = &here;
    if (setjmp(here) == 0) {
        while (!p->lexed_all) lex_more(p);
    }
    p->checking = NULL;
}

MD_NORETURN static void raise_parse_error(Parser *p, const Token *at, const char *msg, bool generic) {
    p->error->msg = msg;
    p->error->lineno = at->line + p->line_base;
    p->error->offset = at->col + 1;
    p->generic_failure = generic;
    if (!p->speculating) {
        check_rest(p);
        if (p->outer) check_rest(p->outer);
    }
    longjmp(*p->fail, 1);
}

/* A parse error at a token: one of CPython's specific messages (its invalid_* rules). */
MD_NORETURN static void syntax_error(Parser *p, const Token *at, const char *msg) {
    raise_parse_error(p, at, msg, false);
}

/* CPython's generic error, at the furthest token the parser looked at. */
MD_NORETURN static void invalid_syntax(Parser *p) {
    Token *t = p->tokens.items[p->furthest];
    if (!p->speculating && (t->type == T_INDENT || t->type == T_DEDENT)) {
        p->generic_failure = true;
        syntax_error_at(p, t->line, t->col, t->type == T_INDENT ? "unexpected indent" : "unexpected unindent");
    }
    raise_parse_error(p, t, "invalid syntax", true);
}

/* Runs a rule without committing to it, as a PEG alternative: true (positioned after it) if it matched. A rule that
 * doesn't match restores the position; a specific error or a tokenizer error inside it is still raised. */
static bool speculate(Parser *p, PyNode *(*rule)(Parser *), PyNode **result) {
    jmp_buf *outer = p->fail;
    jmp_buf here;
    PySyntaxError saved = *p->error;
    size_t pos = p->pos, furthest = p->furthest;
    int nesting = p->nesting;
    p->fail = &here;
    ++p->speculating;
    PyNode *volatile node = NULL;
    volatile bool matched = false;
    if (setjmp(here) == 0) {
        node = rule(p);
        matched = true;
    }
    p->fail = outer;
    p->nesting = nesting;
    --p->speculating;
    if (!matched) {
        if (p->lex_failed || !p->generic_failure) {
            if (!p->lex_failed && !p->speculating) {
                check_rest(p);
                if (p->outer) check_rest(p->outer);
            }
            longjmp(*p->fail, 1);
        }
        *p->error = saved;
        p->pos = pos;
    }
    p->furthest = furthest;
    if (result) *result = node;
    return matched;
}

/* The ':' ending a compound statement's header: CPython says "expected ':'" when the line ends there. */
static void expect_colon(Parser *p) {
    if (accept_op(p, ":")) return;
    if (tok(p)->type == T_NEWLINE) syntax_error(p, tok(p), "expected ':'");
    invalid_syntax(p);
}

/* A forced token (&&'x' in CPython's grammar): "expected 'x'" wherever it's missing. */
static void expect_forced(Parser *p, const char *op) {
    if (accept_op(p, op)) return;
    syntax_error(p, tok(p), md_format(p->arena, "expected '%s'", op));
}

static void expect_op(Parser *p, const char *op) {
    if (!accept_op(p, op)) invalid_syntax(p);
}

static const char *const KEYWORDS[] = {"False", "None", "True", "and", "as", "assert", "async", "await", "break",
                                       "class", "continue", "def", "del", "elif", "else", "except", "finally", "for",
                                       "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not", "or",
                                       "pass", "raise", "return", "try", "while", "with", "yield", NULL};

bool py_is_keyword(const char *word) {
    for (const char *const *k = KEYWORDS; *k; ++k)
        if (md_equal(*k, word)) return true;
    return false;
}

static bool is_keyword(const Token *t) {
    if (t->type != T_NAME) return false;
    for (const char *const *k = KEYWORDS; *k; ++k) {
        if (tok_is(t, T_NAME, *k)) return true;
    }
    return false;
}

static bool at_name(Parser *p) {
    return tok(p)->type == T_NAME && !is_keyword(tok(p));
}

static const char *token_text(Parser *p, const Token *t) {
    return md_strndup(p->arena, t->text, t->size);
}

static const char *expect_name(Parser *p) {
    if (!at_name(p)) invalid_syntax(p);
    return token_text(p, advance(p));
}

static PyNode *new_node(Parser *p, PyKind kind, const Token *start) {
    PyNode *node = md_alloc(p->arena, sizeof *node);
    node->kind = kind;
    node->lineno = start->line + p->line_base;
    node->col_offset = start->col + (start->line == 1 ? p->col_base : 0);
    return node;
}

/* Ends a node at the last token consumed. */
static PyNode *finish(Parser *p, PyNode *node) {
    const Token *last = previous(p);
    node->end_lineno = last->end_line + p->line_base;
    node->end_col_offset = last->end_col + (last->end_line == 1 ? p->col_base : 0);
    return node;
}

static void finish_at(PyNode *node, const PyNode *last) {
    node->end_lineno = last->end_lineno;
    node->end_col_offset = last->end_col_offset;
}

typedef MD_VEC(PyNode *) NodeVec;

static PyList to_list(Parser *p, NodeVec *vec) {
    PyList list = {md_alloc(p->arena, (vec->count + 1) * sizeof(PyNode *)), vec->count};
    if (vec->count) memcpy(list.items, vec->items, vec->count * sizeof(PyNode *));
    md_vec_free(vec);
    return list;
}

static PyList one(Parser *p, PyNode *node) {
    NodeVec vec = {0};
    md_vec_push(&vec, node);
    return to_list(p, &vec);
}

/* ------------------------------------------------------------------------------------------------ strings */

static void put_utf8(MdBuf *buf, unsigned long code) {
    if (code < 0x80) {
        md_buf_putc(buf, (char)code);
    } else if (code < 0x800) {
        md_buf_putc(buf, (char)(0xC0 | (code >> 6)));
        md_buf_putc(buf, (char)(0x80 | (code & 0x3F)));
    } else if (code < 0x10000) {
        md_buf_putc(buf, (char)(0xE0 | (code >> 12)));
        md_buf_putc(buf, (char)(0x80 | ((code >> 6) & 0x3F)));
        md_buf_putc(buf, (char)(0x80 | (code & 0x3F)));
    } else {
        md_buf_putc(buf, (char)(0xF0 | (code >> 18)));
        md_buf_putc(buf, (char)(0x80 | ((code >> 12) & 0x3F)));
        md_buf_putc(buf, (char)(0x80 | ((code >> 6) & 0x3F)));
        md_buf_putc(buf, (char)(0x80 | (code & 0x3F)));
    }
}

static int hex_value(char c) {
    if (md_digit(c)) return c - '0';
    c = md_lower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* Decodes the escapes of a (non-raw) literal body into `out`. */
static void decode_escapes(Parser *p, const Token *t, const char *s, size_t n, bool bytes, MdBuf *out) {
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        if (c != '\\' || i + 1 >= n) {
            md_buf_putc(out, c);
            continue;
        }
        char e = s[++i];
        switch (e) {
        case '\n': break;
        case '\\': md_buf_putc(out, '\\'); break;
        case '\'': md_buf_putc(out, '\''); break;
        case '"': md_buf_putc(out, '"'); break;
        case 'a': md_buf_putc(out, '\a'); break;
        case 'b': md_buf_putc(out, '\b'); break;
        case 'f': md_buf_putc(out, '\f'); break;
        case 'n': md_buf_putc(out, '\n'); break;
        case 'r': md_buf_putc(out, '\r'); break;
        case 't': md_buf_putc(out, '\t'); break;
        case 'v': md_buf_putc(out, '\v'); break;
        case 'x': {
            int a = i + 1 < n ? hex_value(s[i + 1]) : -1, b = i + 2 < n ? hex_value(s[i + 2]) : -1;
            if (a < 0 || b < 0) {
                syntax_error(p, t, md_format(p->arena, "(%s) can't decode bytes in position %zu-%zu: truncated \\xXX "
                                                       "escape", bytes ? "value error" : "unicode error", i - 1, i));
            }
            if (bytes) md_buf_putc(out, (char)(a * 16 + b));
            else put_utf8(out, (unsigned long)(a * 16 + b));
            i += 2;
            break;
        }
        case 'u':
        case 'U':
            if (!bytes) {
                int digits = e == 'u' ? 4 : 8;
                unsigned long code = 0;
                for (int k = 1; k <= digits; ++k) {
                    int v = i + (size_t)k < n ? hex_value(s[i + (size_t)k]) : -1;
                    if (v < 0) {
                        syntax_error(p, t, md_format(p->arena, "(unicode error) 'unicodeescape' codec can't decode "
                                                               "bytes in position %zu-%zu: truncated \\%cXXXX%s escape",
                                                     i - 1, i + (size_t)k - 1, e, e == 'U' ? "XXXX" : ""));
                    }
                    code = code * 16 + (unsigned long)v;
                }
                put_utf8(out, code);
                i += (size_t)digits;
                break;
            }
            md_buf_putc(out, '\\');
            md_buf_putc(out, e);
            break;
        default:
            if (e >= '0' && e <= '7') {
                unsigned long code = (unsigned long)(e - '0');
                for (int k = 0; k < 2 && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '7'; ++k) code = code * 8 + (unsigned long)(s[++i] - '0');
                if (bytes) md_buf_putc(out, (char)(code & 0xFF));
                else put_utf8(out, code);
            } else {
                md_buf_putc(out, '\\');
                md_buf_putc(out, e);
            }
        }
    }
}

typedef struct {
    bool raw, bytes, fstring, unicode;
    const char *body;       /* between the quotes */
    size_t size;
    int body_line, body_col;    /* where the body starts */
} StringPart;

static StringPart string_part(const Token *t) {
    StringPart part = {0};
    size_t k = 0;
    while (t->text[k] != '\'' && t->text[k] != '"') {
        char c = md_lower(t->text[k]);
        part.raw = part.raw || c == 'r';
        part.bytes = part.bytes || c == 'b';
        part.fstring = part.fstring || c == 'f';
        part.unicode = part.unicode || c == 'u';
        ++k;
    }
    char quote = t->text[k];
    size_t q = t->size - k >= 6 && t->text[k + 1] == quote && t->text[k + 2] == quote ? 3 : 1;
    part.body = t->text + k + q;
    part.size = t->size - k - 2 * q;
    part.body_line = t->line;
    part.body_col = t->col + (int)(k + q);
    return part;
}

static PyNode *parse_expression_text(Parser *p, const char *text, size_t size, int line, int col,
                                     const Token *where, bool allow_yield);

/* The (line, column) of byte `offset` in a string part's body. */
static void body_position(const StringPart *part, size_t offset, int *line, int *col) {
    *line = part->body_line;
    *col = part->body_col;
    for (size_t i = 0; i < offset; ++i) {
        if (part->body[i] == '\n') {
            ++*line;
            *col = 0;
        } else {
            ++*col;
        }
    }
}

static void set_body_span(Parser *p, PyNode *node, const StringPart *part, size_t from, size_t to) {
    int line, col;
    body_position(part, from, &line, &col);
    node->lineno = line + p->line_base;
    node->col_offset = col + (line == 1 ? p->col_base : 0);
    body_position(part, to, &line, &col);
    node->end_lineno = line + p->line_base;
    node->end_col_offset = col + (line == 1 ? p->col_base : 0);
}

static void add_constant_piece(Parser *p, NodeVec *values, MdBuf *text, const Token *t) {
    if (!text->length) return;
    PyNode *c = new_node(p, PY_Constant, t);
    c->u.Constant.kind = PY_C_STR;
    c->u.Constant.size = text->length;
    c->u.Constant.text = md_strndup(p->arena, text->data, text->length);
    c->end_lineno = t->end_line + p->line_base;
    c->end_col_offset = t->end_col;
    md_vec_push(values, c);
    md_buf_clear(text);
}

static size_t fstring_field(Parser *p, const Token *t, const StringPart *part, size_t i, NodeVec *values,
                            MdBuf *text, int depth);

/* The literal text and replacement fields of an f-string body from `i` up to `end`. */
static void fstring_body(Parser *p, const Token *t, const StringPart *part, size_t i, size_t end, NodeVec *values,
                         MdBuf *text, int depth) {
    while (i < end) {
        char c = part->body[i];
        if (c == '{') {
            if (i + 1 < end && part->body[i + 1] == '{') {
                md_buf_putc(text, '{');
                i += 2;
                continue;
            }
            i = fstring_field(p, t, part, i, values, text, depth);
            continue;
        }
        if (c == '}') {
            if (i + 1 < end && part->body[i + 1] == '}') {
                md_buf_putc(text, '}');
                i += 2;
                continue;
            }
            syntax_error(p, t, "f-string: single '}' is not allowed");
        }
        /* Literal text up to the next brace, with its escapes. */
        size_t j = i;
        while (j < end && part->body[j] != '{' && part->body[j] != '}') {
            if (part->body[j] == '\\' && !part->raw && j + 1 < end && part->body[j + 1] != '{' && part->body[j + 1] != '}') ++j;
            ++j;
        }
        if (part->raw) md_buf_putn(text, part->body + i, j - i);
        else decode_escapes(p, t, part->body + i, j - i, false, text);
        i = j;
    }
}

/* One replacement field `{expression[=][!conversion][:format spec]}` starting at the `{`. Returns the index after
 * its `}`. */
/* A syntax error at a byte of an f-string's body. */
MD_NORETURN static void fstring_error(Parser *p, const StringPart *part, size_t offset, const char *msg) {
    int line, col;
    body_position(part, offset, &line, &col);
    Token at = {T_STRING, NULL, 0, line, col, line, col, 0};
    syntax_error(p, &at, msg);
}

/* The index after a string literal inside a replacement field (at its quote, after any prefix). */
static size_t skip_field_string(const char *body, size_t k, size_t size) {
    char quote = body[k];
    bool triple = k + 2 < size && body[k + 1] == quote && body[k + 2] == quote;
    for (k += triple ? 3 : 1; k < size; ++k) {
        if (body[k] == '\\') {
            ++k;
            continue;
        }
        if (body[k] == quote && (!triple || (k + 2 < size && body[k + 1] == quote && body[k + 2] == quote))) {
            return k + (triple ? 3 : 1);
        }
    }
    return size;
}

static bool lambda_text(const char *text, size_t size) {
    size_t i = 0;
    while (i < size && md_space(text[i])) ++i;
    return size - i >= 6 && memcmp(text + i, "lambda", 6) == 0 && (size - i == 6 || !name_char((unsigned char)text[i + 6]));
}

static size_t fstring_field(Parser *p, const Token *t, const StringPart *part, size_t i, NodeVec *values,
                            MdBuf *text, int depth) {
    if (depth >= 150) syntax_error(p, t, "f-string: expressions nested too deeply");
    size_t start = i + 1, k = start;
    int nesting = 0;
    /* Find where the expression ends: '=', '!', ':' or '}' at nesting depth 0, outside strings. */
    while (k < part->size) {
        char c = part->body[k];
        size_t prefix = 0;
        if (c == '\'' || c == '"' || (name_start((unsigned char)c) && !name_char((unsigned char)part->body[k - 1]) &&
                                      string_prefix(part->body + k, part->size - k, &prefix))) {
            k = skip_field_string(part->body, k + prefix, part->size);
            continue;
        }
        if (c == '(' || c == '[' || c == '{') ++nesting;
        else if (c == ')' || c == ']' || (c == '}' && nesting > 0)) --nesting;
        else if (nesting == 0) {
            if (c == '}' || c == ':') break;
            if (c == '!' && k + 1 < part->size && part->body[k + 1] != '=') break;
            if (c == '=' && k + 1 < part->size && part->body[k + 1] != '=' && k > start &&
                !strchr("=!<>", part->body[k - 1])) {
                break;
            }
            if (c == '=' && k == start) break;
        }
        ++k;
    }
    if (k >= part->size) {
        if (lambda_text(part->body + start, k - start)) {
            fstring_error(p, part, start, "f-string: lambda expressions are not allowed without parentheses");
        }
        fstring_error(p, part, k, "f-string: expecting '}'");
    }
    size_t expr_end = k;
    bool all_space = true;
    for (size_t m = start; m < expr_end; ++m) all_space = all_space && md_space(part->body[m]);
    if (all_space) {
        fstring_error(p, part, k, md_format(p->arena, "f-string: valid expression required before '%c'", part->body[k]));
    }
    if (part->body[k] == ':' && lambda_text(part->body + start, expr_end - start)) {
        fstring_error(p, part, start, "f-string: lambda expressions are not allowed without parentheses");
    }
    int line, col;
    body_position(part, start, &line, &col);
    PyNode *value = parse_expression_text(p, part->body + start, expr_end - start, line, col, t, true);
    bool debug = false;
    if (part->body[k] == '=') {
        debug = true;
        ++k;
        while (k < part->size && md_space(part->body[k])) ++k;
        md_buf_putn(text, part->body + start, k - start);
        if (k >= part->size || !strchr("!:}", part->body[k])) {
            fstring_error(p, part, k, "f-string: expecting '!', or ':', or '}'");
        }
    }
    int conversion = -1;
    if (part->body[k] == '!') {
        size_t name = k + 1, name_end = name;
        if (name >= part->size || part->body[name] == ':' || part->body[name] == '}') {
            fstring_error(p, part, name, "f-string: missing conversion character");
        }
        while (name_end < part->size && name_char((unsigned char)part->body[name_end])) ++name_end;
        if (name_end == name || md_digit(part->body[name])) {
            fstring_error(p, part, name, "f-string: invalid conversion character");
        }
        if (name_end - name != 1 || !strchr("sra", part->body[name])) {
            fstring_error(p, part, name, md_format(p->arena, "f-string: invalid conversion character '%.*s': expected "
                                                             "'s', 'r', or 'a'", (int)(name_end - name),
                                                   part->body + name));
        }
        conversion = part->body[name];
        k = name_end;
        if (k >= part->size || (part->body[k] != ':' && part->body[k] != '}')) {
            fstring_error(p, part, k, "f-string: expecting ':' or '}'");
        }
    }
    PyNode *format_spec = NULL;
    size_t spec_colon = k;
    if (part->body[k] == ':') {
        size_t spec_start = ++k;
        int brace = 0;
        for (; k < part->size; ++k) {
            if (part->body[k] == '{') ++brace;
            else if (part->body[k] == '}') {
                if (!brace) break;
                --brace;
            }
        }
        if (k >= part->size) fstring_error(p, part, k, "f-string: expecting '}', or format specs");
        NodeVec spec_values = {0};
        MdBuf spec_text = {0};
        fstring_body(p, t, part, spec_start, k, &spec_values, &spec_text, depth + 1);
        add_constant_piece(p, &spec_values, &spec_text, t);
        md_buf_free(&spec_text);
        format_spec = new_node(p, PY_JoinedStr, t);
        format_spec->u.JoinedStr.values = to_list(p, &spec_values);
        format_spec->end_lineno = t->end_line + p->line_base;
        format_spec->end_col_offset = t->end_col;
    }
    if (k >= part->size || part->body[k] != '}') syntax_error(p, t, "f-string: expecting '}'");
    if (debug && conversion < 0 && !format_spec) conversion = 'r';
    PyNode *field = new_node(p, PY_FormattedValue, t);
    field->u.FormattedValue.value = value;
    field->u.FormattedValue.conversion = conversion;
    field->u.FormattedValue.format_spec = format_spec;
    /* CPython places a replacement field from its `{` to after its `}`, and a format spec from its `:` */
    set_body_span(p, field, part, start - 1, k + 1);
    if (format_spec) set_body_span(p, format_spec, part, spec_colon, k);
    add_constant_piece(p, values, text, t);
    md_vec_push(values, field);
    return k + 1;
}

/* Adjacent string literals: one Constant, or a JoinedStr when any part is an f-string. */
static PyNode *strings(Parser *p) {
    Token *first = tok(p);
    bool any_fstring = false, any_bytes = false, any_text = false, u_prefix = false;
    size_t start = p->pos;
    while (tok(p)->type == T_STRING) {
        StringPart part = string_part(tok(p));
        any_fstring = any_fstring || part.fstring;
        if (part.bytes) any_bytes = true;
        else any_text = true;
        if (p->pos == start) u_prefix = part.unicode;
        advance(p);
    }
    size_t past = p->pos;
    if (any_bytes && any_text) syntax_error(p, first, "cannot mix bytes and nonbytes literals");
    MdBuf text = {0};
    md_buf_reserve(&text, 0);
    if (!any_fstring) {
        for (size_t i = start; i < past; ++i) {
            Token *t = p->tokens.items[i];
            StringPart part = string_part(t);
            if (part.raw) md_buf_putn(&text, part.body, part.size);
            else decode_escapes(p, t, part.body, part.size, part.bytes, &text);
        }
        PyNode *node = new_node(p, PY_Constant, first);
        node->u.Constant.kind = any_bytes ? PY_C_BYTES : PY_C_STR;
        node->u.Constant.size = text.length;
        node->u.Constant.text = md_strndup(p->arena, text.data, text.length);
        node->u.Constant.string_kind = u_prefix ? "u" : NULL;
        md_buf_free(&text);
        return finish(p, node);
    }
    NodeVec values = {0};
    for (size_t i = start; i < past; ++i) {
        Token *t = p->tokens.items[i];
        StringPart part = string_part(t);
        if (part.fstring) {
            fstring_body(p, t, &part, 0, part.size, &values, &text, 0);
        } else if (part.raw) {
            md_buf_putn(&text, part.body, part.size);
        } else {
            decode_escapes(p, t, part.body, part.size, false, &text);
        }
    }
    add_constant_piece(p, &values, &text, p->tokens.items[past - 1]);
    md_buf_free(&text);
    PyNode *node = new_node(p, PY_JoinedStr, first);
    node->u.JoinedStr.values = to_list(p, &values);
    return finish(p, node);
}

/* ------------------------------------------------------------------------------------------------ numbers */

static PyNode *number(Parser *p) {
    Token *t = advance(p);
    PyNode *node = new_node(p, PY_Constant, t);
    finish(p, node);
    char *clean = md_alloc(p->arena, t->size + 1);
    size_t n = 0;
    for (size_t i = 0; i < t->size; ++i) {
        if (t->text[i] != '_') clean[n++] = t->text[i];
    }
    clean[n] = '\0';
    PyConst *c = &node->u.Constant;
    if (n && (clean[n - 1] == 'j' || clean[n - 1] == 'J')) {
        clean[n - 1] = '\0';
        c->kind = PY_C_COMPLEX;
        c->floating = strtod(clean, NULL);
        return node;
    }
    bool is_float = false;
    if (!(clean[0] == '0' && (md_lower(clean[1]) == 'x' || md_lower(clean[1]) == 'o' || md_lower(clean[1]) == 'b'))) {
        is_float = strchr(clean, '.') || strchr(clean, 'e') || strchr(clean, 'E');
    }
    if (is_float) {
        c->kind = PY_C_FLOAT;
        errno = 0;
        c->floating = strtod(clean, NULL);
        return node;
    }
    c->kind = PY_C_INT;
    unsigned base = 10;
    const char *digits = clean;
    if (clean[0] == '0' && clean[1]) {
        char b = md_lower(clean[1]);
        base = b == 'x' ? 16 : b == 'o' ? 8 : b == 'b' ? 2 : 10;
        if (base != 10) digits = clean + 2;
    }
    /* Decimal digits of the value, least significant first, for any size. */
    MD_VEC(unsigned char) dec = {0};
    md_vec_push(&dec, 0);
    for (const char *d = digits; *d; ++d) {
        unsigned carry = (unsigned)hex_value(*d);
        for (size_t k = 0; k < dec.count; ++k) {
            unsigned v = dec.items[k] * base + carry;
            dec.items[k] = (unsigned char)(v % 10);
            carry = v / 10;
        }
        while (carry) {
            md_vec_push(&dec, (unsigned char)(carry % 10));
            carry /= 10;
        }
    }
    while (dec.count > 1 && dec.items[dec.count - 1] == 0) --dec.count;
    char *text = md_alloc(p->arena, dec.count + 1);
    for (size_t k = 0; k < dec.count; ++k) text[k] = (char)('0' + dec.items[dec.count - 1 - k]);
    md_vec_free(&dec);
    c->digits = text;
    c->big = strlen(text) > 19 || (strlen(text) == 19 && strcmp(text, "9223372036854775807") > 0);
    c->integer = c->big ? 0 : (int64_t)strtoll(text, NULL, 10);
    return node;
}

/* ------------------------------------------------------------------------------------------------ expressions */

static PyNode *expression(Parser *p);
static PyNode *named_expression(Parser *p);
static PyNode *star_expressions(Parser *p);
static PyNode *star_named_expression(Parser *p);
static PyNode *disjunction(Parser *p);
static PyNode *bitwise_or(Parser *p);
static PyNode *primary(Parser *p);
static PyNode *yield_expression(Parser *p);
static PyNode *lambda_def(Parser *p);
static PyList for_if_clauses(Parser *p);
static PyNode *star_targets(Parser *p);
static void set_context(Parser *p, PyNode *node, PyCtx ctx, const char *what);

static bool at_comprehension(Parser *p) {
    return at_keyword(p, "for") || (at_keyword(p, "async") && tok_is(peek(p, 1), T_NAME, "for"));
}

static PyNode *comprehension_node(Parser *p, PyKind kind, const Token *start, PyNode *elt, const char *close) {
    PyNode *node = new_node(p, kind, start);
    node->u.ListComp.elt = elt;
    node->u.ListComp.generators = for_if_clauses(p);
    if (!accept_op(p, close)) invalid_syntax(p);
    return finish(p, node);
}

/* `( ... )`: a group, a tuple or a generator expression. */
static PyNode *paren_atom(Parser *p) {
    Token *start = advance(p);
    if (accept_op(p, ")")) {
        PyNode *node = new_node(p, PY_Tuple, start);
        node->u.List.ctx = PY_Load;
        return finish(p, node);
    }
    if (at_keyword(p, "yield")) {
        PyNode *y = yield_expression(p);
        expect_op(p, ")");
        return y;
    }
    PyNode *first = star_named_expression(p);
    if (at_comprehension(p)) {
        if (first->kind == PY_Starred) syntax_error(p, start, "iterable unpacking cannot be used in comprehension");
        return comprehension_node(p, PY_GeneratorExp, start, first, ")");
    }
    if (accept_op(p, ")")) {
        if (first->kind == PY_Starred) syntax_error(p, start, "cannot use starred expression here");
        return first;
    }
    NodeVec elts = {0};
    md_vec_push(&elts, first);
    while (accept_op(p, ",")) {
        if (at_op(p, ")")) break;
        md_vec_push(&elts, star_named_expression(p));
    }
    if (!accept_op(p, ")")) {
        if (!at_op(p, ",") && tok(p)->type != T_NEWLINE && !at_op(p, ")")) {
            invalid_syntax(p);
        }
        invalid_syntax(p);
    }
    PyNode *node = new_node(p, PY_Tuple, start);
    node->u.List.elts = to_list(p, &elts);
    node->u.List.ctx = PY_Load;
    return finish(p, node);
}

static PyNode *list_atom(Parser *p) {
    Token *start = advance(p);
    NodeVec elts = {0};
    if (!at_op(p, "]")) {
        PyNode *first = star_named_expression(p);
        if (at_comprehension(p)) {
            if (first->kind == PY_Starred) syntax_error(p, start, "iterable unpacking cannot be used in comprehension");
            return comprehension_node(p, PY_ListComp, start, first, "]");
        }
        md_vec_push(&elts, first);
        while (accept_op(p, ",")) {
            if (at_op(p, "]")) break;
            md_vec_push(&elts, star_named_expression(p));
        }
    }
    if (!accept_op(p, "]")) {
        if (!at_op(p, ",") && tok(p)->type != T_NEWLINE) {
            invalid_syntax(p);
        }
        invalid_syntax(p);
    }
    PyNode *node = new_node(p, PY_List, start);
    node->u.List.elts = to_list(p, &elts);
    node->u.List.ctx = PY_Load;
    return finish(p, node);
}

static PyNode *brace_atom(Parser *p) {
    Token *start = advance(p);
    if (accept_op(p, "}")) {
        PyNode *node = new_node(p, PY_Dict, start);
        return finish(p, node);
    }
    NodeVec keys = {0}, values = {0};
    if (at_op(p, "**")) {
        advance(p);
        md_vec_push(&keys, NULL);
        md_vec_push(&values, bitwise_or(p));
    } else {
        PyNode *first = star_named_expression(p);
        if (accept_op(p, ":")) {
            PyNode *value = expression(p);
            if (at_comprehension(p)) {
                PyNode *node = new_node(p, PY_DictComp, start);
                node->u.DictComp.key = first;
                node->u.DictComp.value = value;
                node->u.DictComp.generators = for_if_clauses(p);
                if (!accept_op(p, "}")) invalid_syntax(p);
                return finish(p, node);
            }
            md_vec_push(&keys, first);
            md_vec_push(&values, value);
        } else {
            /* A set. */
            if (at_comprehension(p)) return comprehension_node(p, PY_SetComp, start, first, "}");
            NodeVec elts = {0};
            md_vec_push(&elts, first);
            while (accept_op(p, ",")) {
                if (at_op(p, "}")) break;
                md_vec_push(&elts, star_named_expression(p));
            }
            if (!accept_op(p, "}")) invalid_syntax(p);
            PyNode *node = new_node(p, PY_Set, start);
            node->u.Set.elts = to_list(p, &elts);
            return finish(p, node);
        }
    }
    while (accept_op(p, ",")) {
        if (at_op(p, "}")) break;
        if (accept_op(p, "**")) {
            md_vec_push(&keys, NULL);
            md_vec_push(&values, bitwise_or(p));
            continue;
        }
        md_vec_push(&keys, expression(p));
        expect_op(p, ":");
        md_vec_push(&values, expression(p));
    }
    if (!accept_op(p, "}")) invalid_syntax(p);
    PyNode *node = new_node(p, PY_Dict, start);
    node->u.Dict.keys = to_list(p, &keys);
    node->u.Dict.values = to_list(p, &values);
    return finish(p, node);
}

static PyNode *atom(Parser *p) {
    Token *t = tok(p);
    if (t->type == T_NAME) {
        if (tok_is(t, T_NAME, "True") || tok_is(t, T_NAME, "False") || tok_is(t, T_NAME, "None")) {
            advance(p);
            PyNode *node = finish(p, new_node(p, PY_Constant, t));
            node->u.Constant.kind = t->text[0] == 'T' ? PY_C_TRUE : t->text[0] == 'F' ? PY_C_FALSE : PY_C_NONE;
            return node;
        }
        if (is_keyword(t)) invalid_syntax(p);
        advance(p);
        PyNode *node = finish(p, new_node(p, PY_Name, t));
        node->u.Name.id = token_text(p, t);
        node->u.Name.ctx = PY_Load;
        return node;
    }
    if (t->type == T_NUMBER) return number(p);
    if (t->type == T_STRING) return strings(p);
    if (tok_is(t, T_OP, "(")) return paren_atom(p);
    if (tok_is(t, T_OP, "[")) return list_atom(p);
    if (tok_is(t, T_OP, "{")) return brace_atom(p);
    if (tok_is(t, T_OP, "...")) {
        advance(p);
        PyNode *node = finish(p, new_node(p, PY_Constant, t));
        node->u.Constant.kind = PY_C_ELLIPSIS;
        return node;
    }
    invalid_syntax(p);
}

static PyNode *slice_item(Parser *p) {
    Token *start = tok(p);
    PyNode *lower = NULL;
    if (!at_op(p, ":")) {
        if (at_op(p, "*")) return star_named_expression(p);
        lower = named_expression(p);
        if (!at_op(p, ":")) return lower;
    }
    advance(p);
    PyNode *node = new_node(p, PY_Slice, start);
    node->u.Slice.lower = lower;
    if (!at_op(p, ":") && !at_op(p, "]") && !at_op(p, ",")) node->u.Slice.upper = expression(p);
    if (accept_op(p, ":")) {
        if (!at_op(p, "]") && !at_op(p, ",")) node->u.Slice.step = expression(p);
    }
    return finish(p, node);
}

/* Reads call arguments up to the ')'; returns whether the only argument is an unparenthesized generator
 * expression, which takes the call's parentheses as its own. */
static bool call_arguments(Parser *p, PyNode *call) {
    bool bare_generator = false;
    NodeVec args = {0}, keywords = {0};
    bool seen_keyword = false, seen_double_star = false;
    while (!at_op(p, ")")) {
        Token *start = tok(p);
        if (accept_op(p, "**")) {
            PyNode *kw = new_node(p, PY_keyword, start);
            kw->u.keyword.value = expression(p);
            md_vec_push(&keywords, finish(p, kw));
            seen_double_star = true;
        } else if (at_name(p) && tok_is(peek(p, 1), T_OP, "=")) {
            const char *name = token_text(p, advance(p));
            advance(p);
            PyNode *kw = new_node(p, PY_keyword, start);
            kw->u.keyword.arg = name;
            kw->u.keyword.value = expression(p);
            md_vec_push(&keywords, finish(p, kw));
            seen_keyword = true;
        } else if (at_op(p, "*")) {
            advance(p);
            PyNode *star = new_node(p, PY_Starred, start);
            star->u.Starred.value = expression(p);
            star->u.Starred.ctx = PY_Load;
            if (seen_double_star) syntax_error(p, start, "iterable argument unpacking follows keyword argument unpacking");
            md_vec_push(&args, finish(p, star));
        } else {
            PyNode *value = named_expression(p);
            if (at_comprehension(p)) {
                PyNode *gen = new_node(p, PY_GeneratorExp, start);
                gen->u.ListComp.elt = value;
                gen->u.ListComp.generators = for_if_clauses(p);
                finish(p, gen);
                if (args.count || keywords.count || at_op(p, ",")) {
                    syntax_error(p, start, "Generator expression must be parenthesized");
                }
                md_vec_push(&args, gen);
                bare_generator = true;
            } else {
                if (at_op(p, "=")) {
                    syntax_error(p, start, "expression cannot contain assignment, perhaps you meant \"==\"?");
                }
                if (seen_double_star) syntax_error(p, start, "positional argument follows keyword argument unpacking");
                if (seen_keyword) syntax_error(p, start, "positional argument follows keyword argument");
                md_vec_push(&args, value);
            }
        }
        if (!accept_op(p, ",")) break;
    }
    if (!accept_op(p, ")")) {
        if (tok(p)->type != T_NEWLINE && !at_op(p, ",")) {
            invalid_syntax(p);
        }
        invalid_syntax(p);
    }
    call->u.Call.args = to_list(p, &args);
    call->u.Call.keywords = to_list(p, &keywords);
    return bare_generator;
}

static PyNode *primary(Parser *p) {
    Token *start = tok(p);
    PyNode *node = atom(p);
    for (;;) {
        if (accept_op(p, ".")) {
            PyNode *attribute = new_node(p, PY_Attribute, start);
            attribute->u.Attribute.value = node;
            attribute->u.Attribute.attr = expect_name(p);
            attribute->u.Attribute.ctx = PY_Load;
            node = finish(p, attribute);
        } else if (at_op(p, "(")) {
            Token *open = advance(p);
            PyNode *call = new_node(p, PY_Call, start);
            call->u.Call.func = node;
            bool bare_generator = call_arguments(p, call);
            node = finish(p, call);
            /* A sole generator-expression argument spans the call's parentheses. */
            if (bare_generator) {
                PyNode *gen = call->u.Call.args.items[0];
                gen->lineno = open->line + p->line_base;
                gen->col_offset = open->col + (open->line == 1 ? p->col_base : 0);
                gen->end_lineno = call->end_lineno;
                gen->end_col_offset = call->end_col_offset;
            }
        } else if (accept_op(p, "[")) {
            PyNode *subscript = new_node(p, PY_Subscript, start);
            subscript->u.Subscript.value = node;
            Token *slice_start = tok(p);
            PyNode *first = slice_item(p);
            if (at_op(p, ",")) {
                NodeVec elts = {0};
                md_vec_push(&elts, first);
                while (accept_op(p, ",")) {
                    if (at_op(p, "]")) break;
                    md_vec_push(&elts, slice_item(p));
                }
                PyNode *tuple = new_node(p, PY_Tuple, slice_start);
                tuple->u.List.elts = to_list(p, &elts);
                tuple->u.List.ctx = PY_Load;
                first = finish(p, tuple);
            }
            subscript->u.Subscript.slice = first;
            subscript->u.Subscript.ctx = PY_Load;
            if (!accept_op(p, "]")) invalid_syntax(p);
            node = finish(p, subscript);
        } else {
            return node;
        }
    }
}

static PyNode *factor(Parser *p);

/* Reads an operand that nests without a bracket (`- - x`, `a ** b ** c`), as deep as brackets may go. */
static PyNode *nested(Parser *p, PyNode *(*rule)(Parser *)) {
    if (p->nesting >= 200) syntax_error(p, tok(p), "too many nested operators");
    ++p->nesting;
    PyNode *node = rule(p);
    --p->nesting;
    return node;
}

static PyNode *power(Parser *p) {
    Token *start = tok(p);
    PyNode *base;
    if (at_keyword(p, "await")) {
        advance(p);
        base = new_node(p, PY_Await, start);
        base->u.Await.value = primary(p);
        finish(p, base);
    } else {
        base = primary(p);
    }
    if (accept_op(p, "**")) {
        PyNode *node = new_node(p, PY_BinOp, start);
        node->u.BinOp.left = base;
        node->u.BinOp.op = PY_Pow;
        node->u.BinOp.right = nested(p, factor);
        return finish(p, node);
    }
    return base;
}

static PyNode *factor(Parser *p) {
    Token *start = tok(p);
    PyOp op;
    if (at_op(p, "-")) op = PY_USub;
    else if (at_op(p, "+")) op = PY_UAdd;
    else if (at_op(p, "~")) op = PY_Invert;
    else return power(p);
    advance(p);
    PyNode *node = new_node(p, PY_UnaryOp, start);
    node->u.UnaryOp.op = op;
    node->u.UnaryOp.operand = nested(p, factor);
    return finish(p, node);
}

typedef struct {
    const char *text;
    PyOp op;
} OpName;

static PyNode *binary_level(Parser *p, int level);

static const OpName LEVELS[][5] = {
    {{"|", PY_BitOr}, {NULL, 0}},
    {{"^", PY_BitXor}, {NULL, 0}},
    {{"&", PY_BitAnd}, {NULL, 0}},
    {{"<<", PY_LShift}, {">>", PY_RShift}, {NULL, 0}},
    {{"+", PY_Add}, {"-", PY_Sub}, {NULL, 0}},
    {{"*", PY_Mult}, {"/", PY_Div}, {"//", PY_FloorDiv}, {"%", PY_Mod}, {"@", PY_MatMult}},
};

static PyNode *binary_level(Parser *p, int level) {
    if (level >= 6) return factor(p);
    Token *start = tok(p);
    PyNode *left = binary_level(p, level + 1);
    for (;;) {
        const OpName *found = NULL;
        for (int i = 0; i < 5 && LEVELS[level][i].text; ++i) {
            if (at_op(p, LEVELS[level][i].text)) found = &LEVELS[level][i];
        }
        if (!found) return left;
        advance(p);
        PyNode *node = new_node(p, PY_BinOp, start);
        node->u.BinOp.left = left;
        node->u.BinOp.op = found->op;
        node->u.BinOp.right = binary_level(p, level + 1);
        left = finish(p, node);
    }
}

static PyNode *bitwise_or(Parser *p) {
    return binary_level(p, 0);
}

static bool compare_op(Parser *p, PyOp *op) {
    Token *t = tok(p);
    if (t->type == T_OP) {
        static const OpName ops[] = {{"==", PY_Eq}, {"!=", PY_NotEq}, {"<=", PY_LtE}, {">=", PY_GtE}, {"<", PY_Lt},
                                     {">", PY_Gt}};
        for (size_t i = 0; i < sizeof ops / sizeof *ops; ++i) {
            if (at_op(p, ops[i].text)) {
                advance(p);
                *op = ops[i].op;
                return true;
            }
        }
        return false;
    }
    if (at_keyword(p, "in")) {
        advance(p);
        *op = PY_In;
        return true;
    }
    if (at_keyword(p, "not") && tok_is(peek(p, 1), T_NAME, "in")) {
        advance(p);
        advance(p);
        *op = PY_NotIn;
        return true;
    }
    if (at_keyword(p, "is")) {
        advance(p);
        *op = accept_keyword(p, "not") ? PY_IsNot : PY_Is;
        return true;
    }
    return false;
}

static PyNode *comparison(Parser *p) {
    Token *start = tok(p);
    PyNode *left = bitwise_or(p);
    PyOp op;
    if (!compare_op(p, &op)) return left;
    PyNode *node = new_node(p, PY_Compare, start);
    MD_VEC(PyOp) ops = {0};
    NodeVec comparators = {0};
    do {
        md_vec_push(&ops, op);
        md_vec_push(&comparators, bitwise_or(p));
    } while (compare_op(p, &op));
    node->u.Compare.left = left;
    node->u.Compare.ops = md_alloc(p->arena, ops.count * sizeof(PyOp));
    memcpy(node->u.Compare.ops, ops.items, ops.count * sizeof(PyOp));
    md_vec_free(&ops);
    node->u.Compare.comparators = to_list(p, &comparators);
    return finish(p, node);
}

static PyNode *inversion(Parser *p) {
    Token *start = tok(p);
    if (accept_keyword(p, "not")) {
        PyNode *node = new_node(p, PY_UnaryOp, start);
        node->u.UnaryOp.op = PY_Not;
        node->u.UnaryOp.operand = nested(p, inversion);
        return finish(p, node);
    }
    return comparison(p);
}

static PyNode *bool_chain(Parser *p, const char *word, PyOp op, PyNode *(*operand)(Parser *)) {
    Token *start = tok(p);
    PyNode *first = operand(p);
    if (!at_keyword(p, word)) return first;
    NodeVec values = {0};
    md_vec_push(&values, first);
    while (accept_keyword(p, word)) md_vec_push(&values, operand(p));
    PyNode *node = new_node(p, PY_BoolOp, start);
    node->u.BoolOp.op = op;
    node->u.BoolOp.values = to_list(p, &values);
    return finish(p, node);
}

static PyNode *conjunction(Parser *p) {
    return bool_chain(p, "and", PY_And, inversion);
}

static PyNode *disjunction(Parser *p) {
    return bool_chain(p, "or", PY_Or, conjunction);
}

static bool expression_follows(Parser *p);

/* expression without CPython's invalid_* alternatives (expression_without_invalid). */
static PyNode *expression_without_invalid(Parser *p) {
    if (at_keyword(p, "lambda")) return lambda_def(p);
    Token *start = tok(p);
    PyNode *body = disjunction(p);
    if (!accept_keyword(p, "if")) return body;
    PyNode *node = new_node(p, PY_IfExp, start);
    node->u.IfExp.body = body;
    node->u.IfExp.test = disjunction(p);
    if (!accept_keyword(p, "else")) invalid_syntax(p);
    node->u.IfExp.orelse = nested(p, expression);
    return finish(p, node);
}

static bool soft_keyword(const Token *t) {
    return tok_is(t, T_NAME, "match") || tok_is(t, T_NAME, "case") || tok_is(t, T_NAME, "_") || tok_is(t, T_NAME, "type");
}

/* CPython's invalid_expression and invalid_legacy_expression: another expression right after the disjunction `a`
 * that starts an expression. Inside brackets that is a missing comma; after print or exec, a Python 2 statement. */
static void adjacent_expression(Parser *p, size_t start_index, const PyNode *a) {
    if (!expression_follows(p)) return;
    Token *first = p->tokens.items[start_index];
    const char *legacy = a->kind == PY_Name && (md_equal(a->u.Name.id, "print") || md_equal(a->u.Name.id, "exec"))
                       ? a->u.Name.id : NULL;
    size_t pos = p->pos;
    if (!legacy && !soft_keyword(first) && !(first->type == T_NAME && token_at(p, start_index + 1)->type == T_STRING)) {
        if (speculate(p, expression_without_invalid, NULL)) {
            bool inside = previous(p)->level > 0;
            p->pos = pos;
            if (inside) syntax_error(p, first, "invalid syntax. Perhaps you forgot a comma?");
        }
    }
    if (legacy && pos == start_index + 1 && speculate(p, star_expressions, NULL)) {
        p->pos = pos;
        syntax_error(p, first, md_format(p->arena, "Missing parentheses in call to '%s'. Did you mean %s(...)?", legacy,
                                         legacy));
    }
}

static PyNode *expression(Parser *p) {
    if (at_keyword(p, "lambda")) return lambda_def(p);
    size_t start_index = p->pos;
    Token *start = tok(p);
    PyNode *body = disjunction(p);
    adjacent_expression(p, start_index, body);
    if (!at_keyword(p, "if")) return body;
    advance(p);
    PyNode *node = new_node(p, PY_IfExp, start);
    node->u.IfExp.body = body;
    node->u.IfExp.test = disjunction(p);
    if (!accept_keyword(p, "else")) {
        if (at_op(p, ":")) invalid_syntax(p);
        syntax_error(p, start, "expected 'else' after 'if' expression");
    }
    node->u.IfExp.orelse = nested(p, expression);
    return finish(p, node);
}

static PyNode *named_expression(Parser *p) {
    if (at_name(p) && tok_is(peek(p, 1), T_OP, ":=")) {
        Token *start = tok(p);
        PyNode *target = new_node(p, PY_Name, start);
        target->u.Name.id = token_text(p, advance(p));
        target->u.Name.ctx = PY_Store;
        finish(p, target);
        advance(p);
        PyNode *node = new_node(p, PY_NamedExpr, start);
        node->u.NamedExpr.target = target;
        node->u.NamedExpr.value = expression(p);
        return finish(p, node);
    }
    return expression(p);
}

static PyNode *star_named_expression(Parser *p) {
    Token *start = tok(p);
    if (accept_op(p, "*")) {
        PyNode *node = new_node(p, PY_Starred, start);
        node->u.Starred.value = bitwise_or(p);
        node->u.Starred.ctx = PY_Load;
        return finish(p, node);
    }
    return named_expression(p);
}

static PyNode *star_expression(Parser *p) {
    Token *start = tok(p);
    if (accept_op(p, "*")) {
        PyNode *node = new_node(p, PY_Starred, start);
        node->u.Starred.value = bitwise_or(p);
        node->u.Starred.ctx = PY_Load;
        return finish(p, node);
    }
    return expression(p);
}

static bool expression_follows(Parser *p) {
    Token *t = tok(p);
    if (t->type == T_NAME) return !is_keyword(t) || tok_is(t, T_NAME, "True") || tok_is(t, T_NAME, "False") ||
                                  tok_is(t, T_NAME, "None") || tok_is(t, T_NAME, "not") || tok_is(t, T_NAME, "lambda") ||
                                  tok_is(t, T_NAME, "await");
    if (t->type == T_NUMBER || t->type == T_STRING) return true;
    if (t->type != T_OP) return false;
    return at_op(p, "(") || at_op(p, "[") || at_op(p, "{") || at_op(p, "-") || at_op(p, "+") || at_op(p, "~") ||
           at_op(p, "*") || at_op(p, "...");
}

static PyNode *star_expressions(Parser *p) {
    Token *start = tok(p);
    PyNode *first = star_expression(p);
    if (!at_op(p, ",")) return first;
    NodeVec elts = {0};
    md_vec_push(&elts, first);
    while (accept_op(p, ",")) {
        if (!expression_follows(p)) break;
        md_vec_push(&elts, star_expression(p));
    }
    PyNode *node = new_node(p, PY_Tuple, start);
    node->u.List.elts = to_list(p, &elts);
    node->u.List.ctx = PY_Load;
    return finish(p, node);
}

static PyNode *yield_expression(Parser *p) {
    Token *start = advance(p);
    if (accept_keyword(p, "from")) {
        PyNode *node = new_node(p, PY_YieldFrom, start);
        node->u.Yield.value = expression(p);
        return finish(p, node);
    }
    PyNode *node = new_node(p, PY_Yield, start);
    if (expression_follows(p)) node->u.Yield.value = star_expressions(p);
    return finish(p, node);
}

static PyList for_if_clauses(Parser *p) {
    NodeVec generators = {0};
    while (at_comprehension(p)) {
        bool is_async = accept_keyword(p, "async");
        advance(p);     /* for */
        PyNode *gen = md_alloc(p->arena, sizeof *gen);
        gen->kind = PY_comprehension;
        PyNode *target = star_targets(p);
        if (!accept_keyword(p, "in")) invalid_syntax(p);
        gen->u.comprehension.target = target;
        gen->u.comprehension.iter = disjunction(p);
        NodeVec ifs = {0};
        while (accept_keyword(p, "if")) md_vec_push(&ifs, disjunction(p));
        gen->u.comprehension.ifs = to_list(p, &ifs);
        gen->u.comprehension.is_async = is_async;
        md_vec_push(&generators, gen);
    }
    return to_list(p, &generators);
}

/* The target of a for loop or comprehension stops before `in`: read it without the comparison level. */
static PyNode *star_target(Parser *p) {
    Token *start = tok(p);
    if (accept_op(p, "*")) {
        PyNode *node = new_node(p, PY_Starred, start);
        node->u.Starred.value = star_target(p);
        node->u.Starred.ctx = PY_Store;
        return finish(p, node);
    }
    if (at_op(p, "(") || at_op(p, "[")) {
        /* A parenthesized or bracketed target list. */
        bool paren = at_op(p, "(");
        size_t save = p->pos;
        advance(p);
        NodeVec elts = {0};
        bool comma = false;
        while (!at_op(p, paren ? ")" : "]")) {
            md_vec_push(&elts, star_target(p));
            if (!accept_op(p, ",")) break;
            comma = true;
        }
        if (accept_op(p, paren ? ")" : "]")) {
            if (at_op(p, ".") || at_op(p, "(") || at_op(p, "[")) {
                /* It was the start of an expression such as (a).b: read it as one. */
                md_vec_free(&elts);
                p->pos = save;
            } else {
                if (paren && elts.count == 1 && !comma) {
                    PyNode *only = elts.items[0];
                    md_vec_free(&elts);
                    return only;
                }
                PyNode *node = new_node(p, paren ? PY_Tuple : PY_List, start);
                node->u.List.elts = to_list(p, &elts);
                node->u.List.ctx = PY_Store;
                return finish(p, node);
            }
        } else {
            md_vec_free(&elts);
            p->pos = save;
        }
    }
    PyNode *node = primary(p);
    set_context(p, node, PY_Store, "for");
    return node;
}

static PyNode *star_targets(Parser *p) {
    Token *start = tok(p);
    PyNode *first = star_target(p);
    if (!at_op(p, ",")) return first;
    NodeVec elts = {0};
    md_vec_push(&elts, first);
    while (accept_op(p, ",")) {
        if (at_keyword(p, "in") || at_op(p, "=")) break;
        md_vec_push(&elts, star_target(p));
    }
    PyNode *node = new_node(p, PY_Tuple, start);
    node->u.List.elts = to_list(p, &elts);
    node->u.List.ctx = PY_Store;
    return finish(p, node);
}

/* ------------------------------------------------------------------------------------------------ parameters */

static PyNode *parameter(Parser *p, bool annotations) {
    Token *start = tok(p);
    PyNode *arg = new_node(p, PY_arg, start);
    arg->u.arg.arg = expect_name(p);
    if (annotations && accept_op(p, ":")) {
        if (at_op(p, "*")) {
            Token *star = advance(p);
            PyNode *starred = new_node(p, PY_Starred, star);
            starred->u.Starred.value = expression(p);
            starred->u.Starred.ctx = PY_Load;
            arg->u.arg.annotation = finish(p, starred);
        } else {
            arg->u.arg.annotation = expression(p);
        }
    }
    return finish(p, arg);
}

/* Parameters up to `close` (")" for def, ":" for lambda). */
static PyNode *parameters(Parser *p, const char *close, bool annotations) {
    PyNode *args = md_alloc(p->arena, sizeof *args);
    args->kind = PY_arguments;
    NodeVec posonly = {0}, plain = {0}, kwonly = {0}, kw_defaults = {0}, defaults = {0};
    bool star = false, seen_default = false;
    while (!at_op(p, close)) {
        if (accept_op(p, "/")) {
            if (star) syntax_error(p, tok(p), "/ must be ahead of *");
            if (posonly.count) syntax_error(p, tok(p), "/ may appear only once");
            if (!plain.count) syntax_error(p, tok(p), "at least one argument must precede /");
            for (size_t i = 0; i < plain.count; ++i) md_vec_push(&posonly, plain.items[i]);
            plain.count = 0;
        } else if (at_op(p, "**")) {
            advance(p);
            args->u.arguments.kwarg = parameter(p, annotations);
            accept_op(p, ",");
            if (!at_op(p, close)) syntax_error(p, tok(p), "arguments cannot follow var-keyword argument");
            break;
        } else if (accept_op(p, "*")) {
            if (star) syntax_error(p, tok(p), "* argument may appear only once");
            star = true;
            if (at_name(p)) args->u.arguments.vararg = parameter(p, annotations);
            else if (!at_op(p, ",")) syntax_error(p, tok(p), "named arguments must follow bare *");
        } else {
            PyNode *param = parameter(p, annotations);
            PyNode *value = NULL;
            if (accept_op(p, "=")) value = expression(p);
            if (star) {
                md_vec_push(&kwonly, param);
                md_vec_push(&kw_defaults, value);
            } else {
                md_vec_push(&plain, param);
                if (value) {
                    md_vec_push(&defaults, value);
                    seen_default = true;
                } else if (seen_default) {
                    syntax_error(p, tok(p), "parameter without a default follows parameter with a default");
                }
            }
        }
        if (!accept_op(p, ",")) break;
    }
    args->u.arguments.posonlyargs = to_list(p, &posonly);
    args->u.arguments.args = to_list(p, &plain);
    args->u.arguments.kwonlyargs = to_list(p, &kwonly);
    args->u.arguments.kw_defaults = to_list(p, &kw_defaults);
    args->u.arguments.defaults = to_list(p, &defaults);
    return args;
}

static PyNode *lambda_def(Parser *p) {
    Token *start = advance(p);
    PyNode *node = new_node(p, PY_Lambda, start);
    node->u.Lambda.args = parameters(p, ":", false);
    expect_op(p, ":");
    node->u.Lambda.body = nested(p, expression);
    return finish(p, node);
}

static PyList type_params(Parser *p) {
    NodeVec params = {0};
    if (!accept_op(p, "[")) return to_list(p, &params);
    while (!at_op(p, "]")) {
        Token *start = tok(p);
        PyKind kind = PY_TypeVar;
        if (accept_op(p, "*")) kind = PY_TypeVarTuple;
        else if (accept_op(p, "**")) kind = PY_ParamSpec;
        PyNode *param = new_node(p, kind, start);
        param->u.TypeVar.name = expect_name(p);
        if (kind == PY_TypeVar && accept_op(p, ":")) param->u.TypeVar.bound = expression(p);
        if (accept_op(p, "=")) param->u.TypeVar.default_value = at_op(p, "*") ? star_expression(p) : expression(p);
        md_vec_push(&params, finish(p, param));
        if (!accept_op(p, ",")) break;
    }
    if (!params.count) syntax_error(p, tok(p), "Type parameter list cannot be empty");
    if (!accept_op(p, "]")) invalid_syntax(p);
    return to_list(p, &params);
}

/* ------------------------------------------------------------------------------------------------ targets */

static const char *expression_name(const PyNode *node) {
    switch (node->kind) {
    case PY_Call: return "function call";
    case PY_Constant:
        if (node->u.Constant.kind == PY_C_NONE) return "None";
        if (node->u.Constant.kind == PY_C_TRUE) return "True";
        if (node->u.Constant.kind == PY_C_FALSE) return "False";
        if (node->u.Constant.kind == PY_C_ELLIPSIS) return "ellipsis";
        return "literal";
    case PY_Compare: return "comparison";
    case PY_Lambda: return "lambda";
    case PY_IfExp: return "conditional expression";
    case PY_NamedExpr: return "named expression";
    case PY_Dict: return "dict literal";
    case PY_Set: return "set display";
    case PY_JoinedStr: case PY_FormattedValue: return "f-string expression";
    case PY_ListComp: return "list comprehension";
    case PY_SetComp: return "set comprehension";
    case PY_DictComp: return "dict comprehension";
    case PY_GeneratorExp: return "generator expression";
    case PY_Await: return "await expression";
    case PY_Yield: case PY_YieldFrom: return "yield expression";
    default: return "expression";
    }
}

static void set_context(Parser *p, PyNode *node, PyCtx ctx, const char *what) {
    switch (node->kind) {
    case PY_Name: node->u.Name.ctx = ctx; return;
    case PY_Attribute: node->u.Attribute.ctx = ctx; return;
    case PY_Subscript: node->u.Subscript.ctx = ctx; return;
    case PY_Starred:
        node->u.Starred.ctx = ctx;
        set_context(p, node->u.Starred.value, ctx, what);
        return;
    case PY_Tuple:
    case PY_List:
        node->u.List.ctx = ctx;
        for (size_t i = 0; i < node->u.List.elts.count; ++i) set_context(p, node->u.List.elts.items[i], ctx, what);
        return;
    default: break;
    }
    Token at = {T_OP, NULL, 0, node->lineno - p->line_base, node->col_offset, 0, 0, 0};
    const char *name = expression_name(node);
    if (md_equal(what, "assign")) {
        if (node->kind == PY_Call || node->kind == PY_Constant || node->kind == PY_BinOp || node->kind == PY_Compare ||
            node->kind == PY_UnaryOp || node->kind == PY_BoolOp) {
            syntax_error(p, &at, md_format(p->arena, "cannot assign to %s here. Maybe you meant '==' instead of '='?", name));
        }
        syntax_error(p, &at, md_format(p->arena, "cannot assign to %s", name));
    }
    if (md_equal(what, "delete")) syntax_error(p, &at, md_format(p->arena, "cannot delete %s", name));
    syntax_error(p, &at, md_format(p->arena, "cannot assign to %s", name));
}

/* ------------------------------------------------------------------------------------------------ statements */

static PyList block(Parser *p, const char *what, const Token *header);
static PyNode *statement(Parser *p, NodeVec *out);
static void statements_into(Parser *p, NodeVec *out);

static PyNode *last_statement(PyList body) {
    return body.count ? body.items[body.count - 1] : NULL;
}

static void end_with_body(PyNode *node, PyList body) {
    PyNode *last = last_statement(body);
    if (last) finish_at(node, last);
}

static PyNode *simple_statement(Parser *p) {
    Token *start = tok(p);
    if (at_keyword(p, "pass") || at_keyword(p, "break") || at_keyword(p, "continue")) {
        PyKind kind = at_keyword(p, "pass") ? PY_Pass : at_keyword(p, "break") ? PY_Break : PY_Continue;
        advance(p);
        return finish(p, new_node(p, kind, start));
    }
    if (accept_keyword(p, "return")) {
        PyNode *node = new_node(p, PY_Return, start);
        if (expression_follows(p)) node->u.Return.value = star_expressions(p);
        return finish(p, node);
    }
    if (accept_keyword(p, "raise")) {
        PyNode *node = new_node(p, PY_Raise, start);
        if (expression_follows(p)) {
            node->u.Raise.exc = expression(p);
            if (accept_keyword(p, "from")) node->u.Raise.cause = expression(p);
        }
        return finish(p, node);
    }
    if (at_keyword(p, "global") || at_keyword(p, "nonlocal")) {
        PyKind kind = at_keyword(p, "global") ? PY_Global : PY_Nonlocal;
        advance(p);
        MD_VEC(const char *) names = {0};
        do md_vec_push(&names, expect_name(p));
        while (accept_op(p, ","));
        PyNode *node = new_node(p, kind, start);
        node->u.Global.names.items = md_alloc(p->arena, (names.count + 1) * sizeof(char *));
        memcpy(node->u.Global.names.items, names.items, names.count * sizeof(char *));
        node->u.Global.names.count = names.count;
        md_vec_free(&names);
        return finish(p, node);
    }
    if (accept_keyword(p, "del")) {
        NodeVec targets = {0};
        do {
            if (tok(p)->type == T_NEWLINE || at_op(p, ";")) break;
            PyNode *target = primary(p);
            set_context(p, target, PY_Del, "delete");
            md_vec_push(&targets, target);
        } while (accept_op(p, ","));
        PyNode *node = new_node(p, PY_Delete, start);
        node->u.Delete.targets = to_list(p, &targets);
        return finish(p, node);
    }
    if (accept_keyword(p, "assert")) {
        PyNode *node = new_node(p, PY_Assert, start);
        node->u.Assert.test = expression(p);
        if (accept_op(p, ",")) node->u.Assert.msg = expression(p);
        return finish(p, node);
    }
    if (accept_keyword(p, "import")) {
        NodeVec names = {0};
        do {
            Token *name_start = tok(p);
            MdBuf dotted = {0};
            md_buf_put(&dotted, expect_name(p));
            while (accept_op(p, ".")) md_buf_printf(&dotted, ".%s", expect_name(p));
            PyNode *alias = new_node(p, PY_alias, name_start);
            alias->u.alias.name = md_buf_take(&dotted, p->arena);
            md_buf_free(&dotted);
            if (accept_keyword(p, "as")) alias->u.alias.asname = expect_name(p);
            md_vec_push(&names, finish(p, alias));
        } while (accept_op(p, ","));
        PyNode *node = new_node(p, PY_Import, start);
        node->u.Import.names = to_list(p, &names);
        return finish(p, node);
    }
    if (accept_keyword(p, "from")) {
        PyNode *node = new_node(p, PY_ImportFrom, start);
        int level = 0;
        for (;;) {
            if (accept_op(p, ".")) ++level;
            else if (accept_op(p, "...")) level += 3;
            else break;
        }
        if (!at_keyword(p, "import")) {
            MdBuf dotted = {0};
            md_buf_put(&dotted, expect_name(p));
            while (accept_op(p, ".")) md_buf_printf(&dotted, ".%s", expect_name(p));
            node->u.ImportFrom.module = md_buf_take(&dotted, p->arena);
            md_buf_free(&dotted);
        }
        if (!accept_keyword(p, "import")) syntax_error(p, tok(p), "invalid syntax");
        NodeVec names = {0};
        if (at_op(p, "*")) {
            Token *star = advance(p);
            PyNode *alias = new_node(p, PY_alias, star);
            alias->u.alias.name = "*";
            md_vec_push(&names, finish(p, alias));
        } else {
            bool paren = accept_op(p, "(");
            do {
                if (paren && at_op(p, ")")) break;
                Token *name_start = tok(p);
                PyNode *alias = new_node(p, PY_alias, name_start);
                alias->u.alias.name = expect_name(p);
                if (accept_keyword(p, "as")) alias->u.alias.asname = expect_name(p);
                md_vec_push(&names, finish(p, alias));
            } while (accept_op(p, ","));
            if (paren && !accept_op(p, ")")) invalid_syntax(p);
        }
        node->u.ImportFrom.names = to_list(p, &names);
        node->u.ImportFrom.level = level;
        return finish(p, node);
    }
    if (at_keyword(p, "type") && peek(p, 1)->type == T_NAME && !is_keyword(peek(p, 1)) &&
        (tok_is(peek(p, 2), T_OP, "=") || tok_is(peek(p, 2), T_OP, "["))) {
        advance(p);
        Token *name_token = tok(p);
        PyNode *name = new_node(p, PY_Name, name_token);
        name->u.Name.id = expect_name(p);
        name->u.Name.ctx = PY_Store;
        finish(p, name);
        PyNode *node = new_node(p, PY_TypeAlias, start);
        node->u.TypeAlias.name = name;
        node->u.TypeAlias.type_params = type_params(p);
        expect_op(p, "=");
        node->u.TypeAlias.value = expression(p);
        return finish(p, node);
    }
    /* Expression, assignment, annotated or augmented assignment. */
    PyNode *first = at_keyword(p, "yield") ? yield_expression(p) : star_expressions(p);
    if (at_op(p, "=")) {
        NodeVec targets = {0};
        PyNode *value = first;
        while (accept_op(p, "=")) {
            set_context(p, value, PY_Store, "assign");
            md_vec_push(&targets, value);
            value = at_keyword(p, "yield") ? yield_expression(p) : star_expressions(p);
        }
        PyNode *node = new_node(p, PY_Assign, start);
        node->u.Assign.targets = to_list(p, &targets);
        node->u.Assign.value = value;
        return finish(p, node);
    }
    if (at_op(p, ":")) {
        if (first->kind == PY_Tuple) {
            syntax_error(p, start, "only single target (not tuple) can be annotated");
        }
        if (first->kind == PY_List) syntax_error(p, start, "only single target (not list) can be annotated");
        if (first->kind != PY_Name && first->kind != PY_Attribute && first->kind != PY_Subscript) {
            syntax_error(p, start, "illegal target for annotation");
        }
        advance(p);
        PyNode *node = new_node(p, PY_AnnAssign, start);
        set_context(p, first, PY_Store, "assign");
        node->u.AnnAssign.target = first;
        node->u.AnnAssign.annotation = expression(p);
        node->u.AnnAssign.simple = first->kind == PY_Name && !tok_is(start, T_OP, "(");
        if (accept_op(p, "=")) node->u.AnnAssign.value = at_keyword(p, "yield") ? yield_expression(p) : star_expressions(p);
        return finish(p, node);
    }
    static const OpName augmented[] = {{"+=", PY_Add}, {"-=", PY_Sub}, {"*=", PY_Mult}, {"@=", PY_MatMult},
                                       {"/=", PY_Div}, {"%=", PY_Mod}, {"&=", PY_BitAnd}, {"|=", PY_BitOr},
                                       {"^=", PY_BitXor}, {"<<=", PY_LShift}, {">>=", PY_RShift},
                                       {"**=", PY_Pow}, {"//=", PY_FloorDiv}};
    for (size_t i = 0; i < sizeof augmented / sizeof *augmented; ++i) {
        if (!at_op(p, augmented[i].text)) continue;
        if (first->kind != PY_Name && first->kind != PY_Attribute && first->kind != PY_Subscript) {
            const char *name = first->kind == PY_Tuple ? "tuple" : first->kind == PY_List ? "list" : expression_name(first);
            syntax_error(p, start, md_format(p->arena, "'%s' is an illegal expression for augmented assignment", name));
        }
        advance(p);
        set_context(p, first, PY_Store, "assign");
        PyNode *node = new_node(p, PY_AugAssign, start);
        node->u.AugAssign.target = first;
        node->u.AugAssign.op = augmented[i].op;
        node->u.AugAssign.value = at_keyword(p, "yield") ? yield_expression(p) : star_expressions(p);
        return finish(p, node);
    }
    PyNode *node = new_node(p, PY_Expr, start);
    node->u.Expr.value = first;
    return finish(p, node);
}

static void simple_statements(Parser *p, NodeVec *out) {
    for (;;) {
        md_vec_push(out, simple_statement(p));
        if (!accept_op(p, ";")) break;
        if (tok(p)->type == T_NEWLINE) break;
    }
    if (tok(p)->type != T_NEWLINE) {
        Token *t = tok(p);
        if (t->type == T_NAME || t->type == T_NUMBER || t->type == T_STRING) {
            /* Two expressions side by side. */
            syntax_error(p, previous(p), "invalid syntax");
        }
        if (at_op(p, "=") ) syntax_error(p, t, "invalid syntax");
        invalid_syntax(p);
    }
    advance(p);
}

static PyList block(Parser *p, const char *what, const Token *header) {
    NodeVec body = {0};
    if (tok(p)->type == T_NEWLINE) {
        advance(p);
        if (tok(p)->type != T_INDENT) {
            syntax_error(p, tok(p), md_format(p->arena, "expected an indented block after %s on line %d", what,
                                              header->line + p->line_base));
        }
        advance(p);
        while (tok(p)->type != T_DEDENT && tok(p)->type != T_END) statements_into(p, &body);
        if (tok(p)->type == T_DEDENT) advance(p);
    } else {
        simple_statements(p, &body);
    }
    return to_list(p, &body);
}

static PyNode *if_statement(Parser *p, Token *start, bool elif) {
    advance(p);
    PyNode *node = new_node(p, PY_If, start);
    node->u.If.test = named_expression(p);
    expect_colon(p);
    /* CPython names the line of the condition (invalid_if_stmt binds `a` twice). */
    Token header = *start;
    if (!elif) header.line = node->u.If.test->lineno - p->line_base;
    node->u.If.body = block(p, elif ? "'elif' statement" : "'if' statement", &header);
    end_with_body(node, node->u.If.body);
    if (at_keyword(p, "elif")) {
        if (p->elifs >= TREE_LIMIT) syntax_error(p, tok(p), "too many `elif` branches");
        ++p->elifs;
        PyNode *next = if_statement(p, tok(p), true);
        --p->elifs;
        node->u.If.orelse = one(p, next);
        finish_at(node, next);
    } else if (at_keyword(p, "else")) {
        Token *else_token = advance(p);
        expect_forced(p, ":");
        node->u.If.orelse = block(p, "'else' statement", else_token);
        end_with_body(node, node->u.If.orelse);
    }
    return node;
}

static PyNode *function_def(Parser *p, Token *start, PyList decorators, bool is_async) {
    advance(p);     /* def */
    PyNode *node = new_node(p, is_async ? PY_AsyncFunctionDef : PY_FunctionDef, start);
    node->u.FunctionDef.name = expect_name(p);
    node->u.FunctionDef.type_params = type_params(p);
    expect_forced(p, "(");
    node->u.FunctionDef.args = parameters(p, ")", true);
    if (!accept_op(p, ")")) invalid_syntax(p);
    if (accept_op(p, "->")) node->u.FunctionDef.returns = expression(p);
    expect_forced(p, ":");
    node->u.FunctionDef.decorator_list = decorators;
    node->u.FunctionDef.body = block(p, md_format(p->arena, "function definition"), start);
    end_with_body(node, node->u.FunctionDef.body);
    return node;
}

static PyNode *class_def(Parser *p, Token *start, PyList decorators) {
    advance(p);
    PyNode *node = new_node(p, PY_ClassDef, start);
    node->u.ClassDef.name = expect_name(p);
    node->u.ClassDef.type_params = type_params(p);
    if (accept_op(p, "(")) {
        PyNode call = {0};
        call_arguments(p, &call);
        node->u.ClassDef.bases = call.u.Call.args;
        node->u.ClassDef.keywords = call.u.Call.keywords;
    }
    expect_colon(p);
    node->u.ClassDef.decorator_list = decorators;
    node->u.ClassDef.body = block(p, "class definition", start);
    end_with_body(node, node->u.ClassDef.body);
    return node;
}

/* ------------------------------------------------------------------------------------------------ match */

static PyNode *pattern(Parser *p);

static PyNode *value_pattern_expr(Parser *p) {
    /* A literal: signed number, complex, string, None/True/False; or a dotted name. */
    Token *start = tok(p);
    if (at_op(p, "-") || tok(p)->type == T_NUMBER) {
        PyNode *value = factor(p);
        if (at_op(p, "+") || at_op(p, "-")) {
            PyOp op = at_op(p, "+") ? PY_Add : PY_Sub;
            advance(p);
            PyNode *node = new_node(p, PY_BinOp, start);
            node->u.BinOp.left = value;
            node->u.BinOp.op = op;
            node->u.BinOp.right = number(p);
            value = finish(p, node);
        }
        return value;
    }
    if (tok(p)->type == T_STRING) return strings(p);
    return NULL;
}

static PyNode *closed_pattern(Parser *p) {
    Token *start = tok(p);
    if (at_keyword(p, "None") || at_keyword(p, "True") || at_keyword(p, "False")) {
        PyNode *constant = atom(p);
        PyNode *node = new_node(p, PY_MatchSingleton, start);
        node->u.MatchSingleton.value = constant->u.Constant;
        return finish(p, node);
    }
    PyNode *literal = value_pattern_expr(p);
    if (literal) {
        PyNode *node = new_node(p, PY_MatchValue, start);
        node->u.MatchValue.value = literal;
        return finish(p, node);
    }
    if (at_op(p, "*")) {
        advance(p);
        PyNode *node = new_node(p, PY_MatchStar, start);
        const char *name = expect_name(p);
        node->u.MatchStar.name = md_equal(name, "_") ? NULL : name;
        return finish(p, node);
    }
    if (at_op(p, "(") || at_op(p, "[")) {
        bool paren = at_op(p, "(");
        advance(p);
        NodeVec patterns = {0};
        bool comma = false;
        while (!at_op(p, paren ? ")" : "]")) {
            md_vec_push(&patterns, pattern(p));
            if (!accept_op(p, ",")) break;
            comma = true;
        }
        if (!accept_op(p, paren ? ")" : "]")) invalid_syntax(p);
        if (paren && patterns.count == 1 && !comma) {
            PyNode *only = patterns.items[0];
            md_vec_free(&patterns);
            return only;
        }
        PyNode *node = new_node(p, PY_MatchSequence, start);
        node->u.MatchSequence.patterns = to_list(p, &patterns);
        return finish(p, node);
    }
    if (at_op(p, "{")) {
        advance(p);
        PyNode *node = new_node(p, PY_MatchMapping, start);
        NodeVec keys = {0}, patterns = {0};
        while (!at_op(p, "}")) {
            if (accept_op(p, "**")) {
                node->u.MatchMapping.rest = expect_name(p);
                accept_op(p, ",");
                break;
            }
            PyNode *key = value_pattern_expr(p);
            if (!key) key = primary(p);
            md_vec_push(&keys, key);
            expect_op(p, ":");
            md_vec_push(&patterns, pattern(p));
            if (!accept_op(p, ",")) break;
        }
        if (!accept_op(p, "}")) invalid_syntax(p);
        node->u.MatchMapping.keys = to_list(p, &keys);
        node->u.MatchMapping.patterns = to_list(p, &patterns);
        return finish(p, node);
    }
    if (!at_name(p)) invalid_syntax(p);
    /* A capture, a wildcard, a value (dotted name) or a class pattern. */
    Token *name_token = advance(p);
    PyNode *name = finish(p, new_node(p, PY_Name, name_token));
    name->u.Name.id = token_text(p, name_token);
    name->u.Name.ctx = PY_Load;
    bool dotted = false;
    while (accept_op(p, ".")) {
        dotted = true;
        PyNode *attribute = new_node(p, PY_Attribute, start);
        attribute->u.Attribute.value = name;
        attribute->u.Attribute.attr = expect_name(p);
        attribute->u.Attribute.ctx = PY_Load;
        name = finish(p, attribute);
    }
    if (accept_op(p, "(")) {
        PyNode *node = new_node(p, PY_MatchClass, start);
        node->u.MatchClass.cls = name;
        NodeVec patterns = {0}, kwd_patterns = {0};
        MD_VEC(const char *) kwd_attrs = {0};
        while (!at_op(p, ")")) {
            if (at_name(p) && tok_is(peek(p, 1), T_OP, "=")) {
                md_vec_push(&kwd_attrs, token_text(p, advance(p)));
                advance(p);
                md_vec_push(&kwd_patterns, pattern(p));
            } else {
                md_vec_push(&patterns, pattern(p));
            }
            if (!accept_op(p, ",")) break;
        }
        if (!accept_op(p, ")")) invalid_syntax(p);
        node->u.MatchClass.patterns = to_list(p, &patterns);
        node->u.MatchClass.kwd_patterns = to_list(p, &kwd_patterns);
        node->u.MatchClass.kwd_attrs.items = md_alloc(p->arena, (kwd_attrs.count + 1) * sizeof(char *));
        if (kwd_attrs.count) memcpy(node->u.MatchClass.kwd_attrs.items, kwd_attrs.items, kwd_attrs.count * sizeof(char *));
        node->u.MatchClass.kwd_attrs.count = kwd_attrs.count;
        md_vec_free(&kwd_attrs);
        return finish(p, node);
    }
    if (dotted) {
        PyNode *node = new_node(p, PY_MatchValue, start);
        node->u.MatchValue.value = name;
        return finish(p, node);
    }
    PyNode *node = new_node(p, PY_MatchAs, start);
    node->u.MatchAs.name = md_equal(name->u.Name.id, "_") ? NULL : name->u.Name.id;
    return finish(p, node);
}

static PyNode *pattern(Parser *p) {
    Token *start = tok(p);
    PyNode *first = closed_pattern(p);
    if (at_op(p, "|")) {
        NodeVec patterns = {0};
        md_vec_push(&patterns, first);
        while (accept_op(p, "|")) md_vec_push(&patterns, closed_pattern(p));
        PyNode *node = new_node(p, PY_MatchOr, start);
        node->u.MatchOr.patterns = to_list(p, &patterns);
        first = finish(p, node);
    }
    if (accept_keyword(p, "as")) {
        PyNode *node = new_node(p, PY_MatchAs, start);
        node->u.MatchAs.pattern = first;
        node->u.MatchAs.name = expect_name(p);
        first = finish(p, node);
    }
    return first;
}

static PyNode *case_patterns(Parser *p) {
    Token *start = tok(p);
    PyNode *first = pattern(p);
    if (!at_op(p, ",")) return first;
    NodeVec patterns = {0};
    md_vec_push(&patterns, first);
    while (accept_op(p, ",")) {
        if (at_op(p, ":") || at_keyword(p, "if")) break;
        md_vec_push(&patterns, pattern(p));
    }
    PyNode *node = new_node(p, PY_MatchSequence, start);
    node->u.MatchSequence.patterns = to_list(p, &patterns);
    return finish(p, node);
}

static PyNode *match_subject(Parser *p) {
    advance(p);     /* match */
    Token *subject_start = tok(p);
    PyNode *subject = star_named_expression(p);
    if (at_op(p, ",")) {
        NodeVec elts = {0};
        md_vec_push(&elts, subject);
        while (accept_op(p, ",")) {
            if (at_op(p, ":")) break;
            md_vec_push(&elts, star_named_expression(p));
        }
        PyNode *tuple = new_node(p, PY_Tuple, subject_start);
        tuple->u.List.elts = to_list(p, &elts);
        tuple->u.List.ctx = PY_Load;
        subject = finish(p, tuple);
    }
    if (!at_op(p, ":") && tok(p)->type != T_NEWLINE) invalid_syntax(p);
    return subject;
}

static void simple_statements(Parser *p, NodeVec *out);

static PyNode *simple_line(Parser *p) {
    NodeVec statements = {0};
    simple_statements(p, &statements);
    md_vec_free(&statements);
    return NULL;
}

/* `match subject:` with cases, or NULL (and the position unchanged) if this line isn't a match statement. */
static PyNode *match_statement(Parser *p, Token *start) {
    size_t save = p->pos;
    PyNode *subject;
    if (!speculate(p, match_subject, &subject)) return NULL;
    if (tok(p)->type == T_NEWLINE) {
        /* `match x` without the ':' is CPython's "expected ':'" unless the line reads as a statement anyway. */
        size_t after = p->pos;
        p->pos = save;
        if (speculate(p, simple_line, NULL)) {
            p->pos = save;
            return NULL;
        }
        p->pos = after;
        syntax_error(p, tok(p), "expected ':'");
    }
    if (peek(p, 1)->type != T_NEWLINE) {
        p->pos = save;
        return NULL;
    }
    advance(p);     /* : */
    advance(p);     /* NEWLINE */
    if (tok(p)->type != T_INDENT) {
        syntax_error(p, tok(p), md_format(p->arena, "expected an indented block after 'match' statement on line %d",
                                          start->line + p->line_base));
    }
    advance(p);
    PyNode *node = new_node(p, PY_Match, start);
    node->u.Match.subject = subject;
    NodeVec cases = {0};
    while (at_keyword(p, "case") || tok_is(tok(p), T_NAME, "case")) {
        Token *case_token = advance(p);
        PyNode *mc = md_alloc(p->arena, sizeof *mc);
        mc->kind = PY_match_case;
        mc->u.match_case.pattern = case_patterns(p);
        if (accept_keyword(p, "if")) mc->u.match_case.guard = named_expression(p);
        expect_colon(p);
        mc->u.match_case.body = block(p, "'case' statement", case_token);
        md_vec_push(&cases, mc);
    }
    if (!cases.count) invalid_syntax(p);
    if (tok(p)->type == T_DEDENT) advance(p);
    node->u.Match.cases = to_list(p, &cases);
    PyNode *last_case = node->u.Match.cases.items[node->u.Match.cases.count - 1];
    end_with_body(node, last_case->u.match_case.body);
    return node;
}

/* ------------------------------------------------------------------------------------------------ compound */

static PyNode *compound_statement(Parser *p) {
    Token *start = tok(p);
    if (at_op(p, "@")) {
        NodeVec decorators = {0};
        while (accept_op(p, "@")) {
            md_vec_push(&decorators, named_expression(p));
            if (tok(p)->type != T_NEWLINE) invalid_syntax(p);
            advance(p);
        }
        PyList list = to_list(p, &decorators);
        Token *def_start = tok(p);
        if (at_keyword(p, "def")) return function_def(p, def_start, list, false);
        if (at_keyword(p, "async") && tok_is(peek(p, 1), T_NAME, "def")) {
            advance(p);
            PyNode *node = function_def(p, def_start, list, true);
            return node;
        }
        if (at_keyword(p, "class")) return class_def(p, def_start, list);
        invalid_syntax(p);
    }
    if (at_keyword(p, "def")) return function_def(p, start, (PyList){0}, false);
    if (at_keyword(p, "class")) return class_def(p, start, (PyList){0});
    if (at_keyword(p, "if")) return if_statement(p, start, false);
    bool is_async = false;
    if (at_keyword(p, "async") && (tok_is(peek(p, 1), T_NAME, "def") || tok_is(peek(p, 1), T_NAME, "for") ||
                                   tok_is(peek(p, 1), T_NAME, "with"))) {
        advance(p);
        is_async = true;
        if (at_keyword(p, "def")) return function_def(p, start, (PyList){0}, true);
    }
    if (at_keyword(p, "while")) {
        advance(p);
        PyNode *node = new_node(p, PY_While, start);
        node->u.While.test = named_expression(p);
        expect_colon(p);
        node->u.While.body = block(p, "'while' statement", start);
        end_with_body(node, node->u.While.body);
        if (at_keyword(p, "else")) {
            Token *else_token = advance(p);
            expect_forced(p, ":");
            node->u.While.orelse = block(p, "'else' statement", else_token);
            end_with_body(node, node->u.While.orelse);
        }
        return node;
    }
    if (at_keyword(p, "for")) {
        advance(p);
        PyNode *node = new_node(p, is_async ? PY_AsyncFor : PY_For, start);
        node->u.For.target = star_targets(p);
        if (!accept_keyword(p, "in")) invalid_syntax(p);
        node->u.For.iter = star_expressions(p);
        expect_colon(p);
        node->u.For.body = block(p, "'for' statement", start);
        end_with_body(node, node->u.For.body);
        if (at_keyword(p, "else")) {
            Token *else_token = advance(p);
            expect_forced(p, ":");
            node->u.For.orelse = block(p, "'else' statement", else_token);
            end_with_body(node, node->u.For.orelse);
        }
        return node;
    }
    if (at_keyword(p, "with")) {
        advance(p);
        PyNode *node = new_node(p, is_async ? PY_AsyncWith : PY_With, start);
        NodeVec items = {0};
        bool paren = false;
        if (at_op(p, "(")) {
            /* `with (a as b, c):` or `with (a, b) as c:` */
            size_t depth = 0, k = p->pos;
            for (;; ++k) {
                Token *t = token_at(p, k);
                if (t->type == T_END) break;
                if (tok_is(t, T_OP, "(")) ++depth;
                else if (tok_is(t, T_OP, ")") && --depth == 0) break;
            }
            /* In `with ():`, the empty tuple is the context expression. */
            paren = k > p->pos + 1 && tok_is(token_at(p, k + 1), T_OP, ":");
            if (paren) advance(p);
        }
        do {
            if (paren && at_op(p, ")")) break;
            PyNode *item = md_alloc(p->arena, sizeof *item);
            item->kind = PY_withitem;
            item->u.withitem.context_expr = expression(p);
            if (accept_keyword(p, "as")) item->u.withitem.optional_vars = star_target(p);
            md_vec_push(&items, item);
        } while (accept_op(p, ","));
        if (paren && !accept_op(p, ")")) invalid_syntax(p);
        node->u.With.items = to_list(p, &items);
        expect_colon(p);
        node->u.With.body = block(p, "'with' statement", start);
        end_with_body(node, node->u.With.body);
        return node;
    }
    if (at_keyword(p, "try")) {
        advance(p);
        expect_forced(p, ":");
        PyNode *node = new_node(p, PY_Try, start);
        node->u.Try.body = block(p, "'try' statement", start);
        end_with_body(node, node->u.Try.body);
        NodeVec handlers = {0};
        bool star = false;
        while (at_keyword(p, "except")) {
            Token *except = advance(p);
            if (accept_op(p, "*")) star = true;
            PyNode *handler = new_node(p, PY_ExceptHandler, except);
            if (!at_op(p, ":")) {
                handler->u.ExceptHandler.type = expression(p);
                if (at_op(p, ",")) {
                    syntax_error(p, tok(p), "multiple exception types must be parenthesized");
                }
                if (accept_keyword(p, "as")) handler->u.ExceptHandler.name = expect_name(p);
            }
            expect_colon(p);
            handler->u.ExceptHandler.body = block(p, star ? "'except*' statement" : "'except' statement", except);
            end_with_body(handler, handler->u.ExceptHandler.body);
            md_vec_push(&handlers, handler);
            finish_at(node, handler);
        }
        node->u.Try.handlers = to_list(p, &handlers);
        if (star) node->kind = PY_TryStar;
        if (at_keyword(p, "else")) {
            if (!node->u.Try.handlers.count) syntax_error(p, tok(p), "expected 'except' or 'finally' block");
            Token *else_token = advance(p);
            expect_forced(p, ":");
            node->u.Try.orelse = block(p, "'else' statement", else_token);
            end_with_body(node, node->u.Try.orelse);
        }
        if (at_keyword(p, "finally")) {
            Token *finally = advance(p);
            expect_forced(p, ":");
            node->u.Try.finalbody = block(p, "'finally' statement", finally);
            end_with_body(node, node->u.Try.finalbody);
        }
        if (!node->u.Try.handlers.count && !node->u.Try.finalbody.count) {
            syntax_error(p, tok(p), "expected 'except' or 'finally' block");
        }
        return node;
    }
    if (tok_is(tok(p), T_NAME, "match") && !tok_is(peek(p, 1), T_OP, "=") && !tok_is(peek(p, 1), T_OP, ".")) {
        PyNode *node = match_statement(p, start);
        if (node) return node;
    }
    return NULL;
}

static void statements_into(Parser *p, NodeVec *out) {
    Token *t = tok(p);
    if (t->type == T_INDENT) invalid_syntax(p);
    if (tok_is(t, T_NAME, "elif") || tok_is(t, T_NAME, "else") || tok_is(t, T_NAME, "except") ||
        tok_is(t, T_NAME, "finally")) {
        invalid_syntax(p);
    }
    PyNode *compound = compound_statement(p);
    if (compound) {
        md_vec_push(out, compound);
        return;
    }
    simple_statements(p, out);
}

static PyNode *statement(Parser *p, NodeVec *out) {
    statements_into(p, out);
    return out->count ? out->items[out->count - 1] : NULL;
}

/* ------------------------------------------------------------------------------------------------ entry points */

static void start_parse(Parser *p, MdArena *arena, const char *source, PySyntaxError *error, jmp_buf *jump) {
    memset(p, 0, sizeof *p);
    p->arena = arena;
    p->error = error;
    p->fail = jump;
    lex_start(p, source);
}

static void refuse_deep(Parser *p, const PyNode *tree) {
    const PyNode *deep = py_too_deep(tree);
    if (!deep) return;
    p->error->msg = "the code is nested too deeply, or has too many operators in a row";
    p->error->lineno = deep->lineno;
    p->error->offset = deep->col_offset + 1;
    longjmp(*p->fail, 1);
}

static void end_parse(Parser *p) {
    md_vec_free(&p->tokens);
    md_vec_free(&p->indents);
    md_vec_free(&p->brackets);
}

PyNode *py_parse(MdArena *arena, const char *source, PySyntaxError *error) {
    Parser *p = md_alloc(arena, sizeof *p);
    NodeVec *body = md_alloc(arena, sizeof *body);
    jmp_buf jump;
    start_parse(p, arena, source, error, &jump);
    if (setjmp(jump) != 0) {
        md_vec_free(body);
        end_parse(p);
        return NULL;
    }
    while (tok(p)->type != T_END) {
        if (tok(p)->type == T_DEDENT) {
            advance(p);
            continue;
        }
        statement(p, body);
    }
    PyNode *module = md_alloc(arena, sizeof *module);
    module->kind = PY_Module;
    module->u.Module.body = to_list(p, body);
    refuse_deep(p, module);
    end_parse(p);
    return module;
}

PyNode *py_parse_expression(MdArena *arena, const char *source, PySyntaxError *error) {
    Parser *p = md_alloc(arena, sizeof *p);
    jmp_buf jump;
    /* eval mode: leading whitespace is allowed; columns still count from the start of `source` */
    const char *text = source;
    while (*text == ' ' || *text == '\t') ++text;
    start_parse(p, arena, text, error, &jump);
    p->shift_col = (int)(text - source);
    if (setjmp(jump) != 0) {
        end_parse(p);
        return NULL;
    }
    PyNode *node = star_expressions(p);
    while (tok(p)->type == T_NEWLINE || tok(p)->type == T_DEDENT) advance(p);
    if (tok(p)->type != T_END) invalid_syntax(p);
    refuse_deep(p, node);
    end_parse(p);
    return node;
}

/* An expression inside an f-string: parsed on its own, positioned where it sits in the source. */
static PyNode *parse_expression_text(Parser *p, const char *text, size_t size, int line, int col,
                                     const Token *where, bool allow_yield) {
    (void)where;
    (void)allow_yield;
    /* Parenthesize so the expression may span lines, as Python reads it. */
    char *wrapped = md_alloc(p->arena, size + 3);
    wrapped[0] = '(';
    memcpy(wrapped + 1, text, size);
    wrapped[size + 1] = ')';
    wrapped[size + 2] = '\0';
    Parser *inner = md_alloc(p->arena, sizeof *inner);
    jmp_buf jump;
    start_parse(inner, p->arena, wrapped, p->error, &jump);
    if (setjmp(jump) != 0) {
        p->lex_failed = inner->lex_failed;
        p->generic_failure = inner->generic_failure;
        end_parse(inner);
        longjmp(*p->fail, 1);
    }
    /* Line 1 column c of the wrapped text is column col + c - 1 of `line`. */
    inner->shift_line = line - 1;
    inner->shift_col = col - 1;
    inner->line_base = p->line_base;
    inner->in_fstring = true;
    inner->outer = p;
    inner->speculating = p->speculating;
    inner->nesting = p->nesting;
    advance(inner);    /* ( */
    PyNode *node = at_keyword(inner, "yield") ? yield_expression(inner) : star_expressions(inner);
    if (!accept_op(inner, ")")) syntax_error(inner, tok(inner), "f-string: expecting '=', or '!', or ':', or '}'");
    end_parse(inner);
    return node;
}
/* ------------------------------------------------------------------------------------------------ names, walk */

const char *py_kind_name(PyKind kind) {
    static const char *const names[] = {
        "Module", "FunctionDef", "AsyncFunctionDef", "ClassDef", "Return", "Delete", "Assign", "TypeAlias",
        "AugAssign", "AnnAssign", "For", "AsyncFor", "While", "If", "With", "AsyncWith", "Match", "Raise", "Try",
        "TryStar", "Assert", "Import", "ImportFrom", "Global", "Nonlocal", "Expr", "Pass", "Break", "Continue",
        "BoolOp", "NamedExpr", "BinOp", "UnaryOp", "Lambda", "IfExp", "Dict", "Set", "ListComp", "SetComp",
        "DictComp", "GeneratorExp", "Await", "Yield", "YieldFrom", "Compare", "Call", "FormattedValue",
        "JoinedStr", "Constant", "Attribute", "Subscript", "Starred", "Name", "List", "Tuple", "Slice",
        "comprehension", "ExceptHandler", "arguments", "arg", "keyword", "alias", "withitem", "match_case",
        "MatchValue", "MatchSingleton", "MatchSequence", "MatchMapping", "MatchClass", "MatchStar", "MatchAs",
        "MatchOr", "TypeVar", "ParamSpec", "TypeVarTuple"};
    return kind < PY_KIND_COUNT ? names[kind] : "?";
}

const char *py_op_name(PyOp op) {
    static const char *const names[] = {"Add", "Sub", "Mult", "MatMult", "Div", "Mod", "Pow", "LShift", "RShift",
                                        "BitOr", "BitXor", "BitAnd", "FloorDiv", "And", "Or", "Invert", "Not",
                                        "UAdd", "USub", "Eq", "NotEq", "Lt", "LtE", "Gt", "GtE", "Is", "IsNot",
                                        "In", "NotIn"};
    return names[op];
}

static void push_list(PyNodeVec *queue, PyList list) {
    for (size_t i = 0; i < list.count; ++i) {
        if (list.items[i]) md_vec_push(queue, list.items[i]);
    }
}

static void push_node(PyNodeVec *queue, PyNode *node) {
    if (node) md_vec_push(queue, node);
}

/* The children of a node in ast.iter_child_nodes order (its _fields order). */
void py_children(const PyNode *n, PyNodeVec *q) {
    switch (n->kind) {
    case PY_Module: push_list(q, n->u.Module.body); break;
    case PY_FunctionDef:
    case PY_AsyncFunctionDef:
        push_node(q, n->u.FunctionDef.args);
        push_list(q, n->u.FunctionDef.body);
        push_list(q, n->u.FunctionDef.decorator_list);
        push_node(q, n->u.FunctionDef.returns);
        push_list(q, n->u.FunctionDef.type_params);
        break;
    case PY_ClassDef:
        push_list(q, n->u.ClassDef.bases);
        push_list(q, n->u.ClassDef.keywords);
        push_list(q, n->u.ClassDef.body);
        push_list(q, n->u.ClassDef.decorator_list);
        push_list(q, n->u.ClassDef.type_params);
        break;
    case PY_Return: push_node(q, n->u.Return.value); break;
    case PY_Delete: push_list(q, n->u.Delete.targets); break;
    case PY_Assign: push_list(q, n->u.Assign.targets); push_node(q, n->u.Assign.value); break;
    case PY_TypeAlias:
        push_node(q, n->u.TypeAlias.name);
        push_list(q, n->u.TypeAlias.type_params);
        push_node(q, n->u.TypeAlias.value);
        break;
    case PY_AugAssign: push_node(q, n->u.AugAssign.target); push_node(q, n->u.AugAssign.value); break;
    case PY_AnnAssign:
        push_node(q, n->u.AnnAssign.target);
        push_node(q, n->u.AnnAssign.annotation);
        push_node(q, n->u.AnnAssign.value);
        break;
    case PY_For:
    case PY_AsyncFor:
        push_node(q, n->u.For.target);
        push_node(q, n->u.For.iter);
        push_list(q, n->u.For.body);
        push_list(q, n->u.For.orelse);
        break;
    case PY_While: push_node(q, n->u.While.test); push_list(q, n->u.While.body); push_list(q, n->u.While.orelse); break;
    case PY_If: push_node(q, n->u.If.test); push_list(q, n->u.If.body); push_list(q, n->u.If.orelse); break;
    case PY_With:
    case PY_AsyncWith: push_list(q, n->u.With.items); push_list(q, n->u.With.body); break;
    case PY_Match: push_node(q, n->u.Match.subject); push_list(q, n->u.Match.cases); break;
    case PY_Raise: push_node(q, n->u.Raise.exc); push_node(q, n->u.Raise.cause); break;
    case PY_Try:
    case PY_TryStar:
        push_list(q, n->u.Try.body);
        push_list(q, n->u.Try.handlers);
        push_list(q, n->u.Try.orelse);
        push_list(q, n->u.Try.finalbody);
        break;
    case PY_Assert: push_node(q, n->u.Assert.test); push_node(q, n->u.Assert.msg); break;
    case PY_Import: push_list(q, n->u.Import.names); break;
    case PY_ImportFrom: push_list(q, n->u.ImportFrom.names); break;
    case PY_Expr: push_node(q, n->u.Expr.value); break;
    case PY_BoolOp: push_list(q, n->u.BoolOp.values); break;
    case PY_NamedExpr: push_node(q, n->u.NamedExpr.target); push_node(q, n->u.NamedExpr.value); break;
    case PY_BinOp: push_node(q, n->u.BinOp.left); push_node(q, n->u.BinOp.right); break;
    case PY_UnaryOp: push_node(q, n->u.UnaryOp.operand); break;
    case PY_Lambda: push_node(q, n->u.Lambda.args); push_node(q, n->u.Lambda.body); break;
    case PY_IfExp: push_node(q, n->u.IfExp.test); push_node(q, n->u.IfExp.body); push_node(q, n->u.IfExp.orelse); break;
    case PY_Dict: push_list(q, n->u.Dict.keys); push_list(q, n->u.Dict.values); break;
    case PY_Set: push_list(q, n->u.Set.elts); break;
    case PY_ListComp:
    case PY_SetComp:
    case PY_GeneratorExp: push_node(q, n->u.ListComp.elt); push_list(q, n->u.ListComp.generators); break;
    case PY_DictComp:
        push_node(q, n->u.DictComp.key);
        push_node(q, n->u.DictComp.value);
        push_list(q, n->u.DictComp.generators);
        break;
    case PY_Await: push_node(q, n->u.Await.value); break;
    case PY_Yield:
    case PY_YieldFrom: push_node(q, n->u.Yield.value); break;
    case PY_Compare: push_node(q, n->u.Compare.left); push_list(q, n->u.Compare.comparators); break;
    case PY_Call: push_node(q, n->u.Call.func); push_list(q, n->u.Call.args); push_list(q, n->u.Call.keywords); break;
    case PY_FormattedValue: push_node(q, n->u.FormattedValue.value); push_node(q, n->u.FormattedValue.format_spec); break;
    case PY_JoinedStr: push_list(q, n->u.JoinedStr.values); break;
    case PY_Attribute: push_node(q, n->u.Attribute.value); break;
    case PY_Subscript: push_node(q, n->u.Subscript.value); push_node(q, n->u.Subscript.slice); break;
    case PY_Starred: push_node(q, n->u.Starred.value); break;
    case PY_List:
    case PY_Tuple: push_list(q, n->u.List.elts); break;
    case PY_Slice: push_node(q, n->u.Slice.lower); push_node(q, n->u.Slice.upper); push_node(q, n->u.Slice.step); break;
    case PY_comprehension:
        push_node(q, n->u.comprehension.target);
        push_node(q, n->u.comprehension.iter);
        push_list(q, n->u.comprehension.ifs);
        break;
    case PY_ExceptHandler: push_node(q, n->u.ExceptHandler.type); push_list(q, n->u.ExceptHandler.body); break;
    case PY_arguments:
        push_list(q, n->u.arguments.posonlyargs);
        push_list(q, n->u.arguments.args);
        push_node(q, n->u.arguments.vararg);
        push_list(q, n->u.arguments.kwonlyargs);
        push_list(q, n->u.arguments.kw_defaults);
        push_node(q, n->u.arguments.kwarg);
        push_list(q, n->u.arguments.defaults);
        break;
    case PY_arg: push_node(q, n->u.arg.annotation); break;
    case PY_keyword: push_node(q, n->u.keyword.value); break;
    case PY_withitem: push_node(q, n->u.withitem.context_expr); push_node(q, n->u.withitem.optional_vars); break;
    case PY_match_case:
        push_node(q, n->u.match_case.pattern);
        push_node(q, n->u.match_case.guard);
        push_list(q, n->u.match_case.body);
        break;
    case PY_MatchValue: push_node(q, n->u.MatchValue.value); break;
    case PY_MatchSequence: push_list(q, n->u.MatchSequence.patterns); break;
    case PY_MatchMapping: push_list(q, n->u.MatchMapping.keys); push_list(q, n->u.MatchMapping.patterns); break;
    case PY_MatchClass:
        push_node(q, n->u.MatchClass.cls);
        push_list(q, n->u.MatchClass.patterns);
        push_list(q, n->u.MatchClass.kwd_patterns);
        break;
    case PY_MatchAs: push_node(q, n->u.MatchAs.pattern); break;
    case PY_MatchOr: push_list(q, n->u.MatchOr.patterns); break;
    case PY_TypeVar:
    case PY_ParamSpec:
    case PY_TypeVarTuple: push_node(q, n->u.TypeVar.bound); push_node(q, n->u.TypeVar.default_value); break;
    default: break;
    }
}

const PyNode *py_too_deep(const PyNode *node) {
    /* One level at a time, so that the check itself doesn't recurse. */
    PyNodeVec level = {0}, below = {0};
    md_vec_push(&level, (PyNode *)node);
    const PyNode *deep = NULL;
    for (int depth = 0; level.count && !deep; ++depth) {
        if (depth > TREE_LIMIT) deep = level.items[0];
        below.count = 0;
        for (size_t i = 0; i < level.count && !deep; ++i) py_children(level.items[i], &below);
        PyNodeVec swap = level;
        level = below;
        below = swap;
    }
    md_vec_free(&level);
    md_vec_free(&below);
    return deep;
}

void py_walk(const PyNode *node, PyNodeVec *out) {
    /* ast.walk: a deque, popleft, extend with iter_child_nodes. */
    size_t head = out->count;
    md_vec_push(out, (PyNode *)node);
    while (head < out->count) {
        const PyNode *current = out->items[head++];
        py_children(current, out);
    }
}
