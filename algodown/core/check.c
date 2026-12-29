/* Algodown core: Markdown sections + ```algodown blocks -> typed IR, with the checks that make one program mean the
 * same thing in every target language. A C port of the reference compiler's core/check.py: the driver, the
 * declarations, types, class rules and the whole-program analyses. Statements are in check_stmt.c and expressions
 * in check_expr.c.
 *
 * Rules that exist for cross-language parity (each is a compile error with a hint):
 * - conditions are `bool` (no truthiness), `/` is float division, `//` and `%` floor like Python;
 * - lists and dicts are values: using an existing one where it would be shared needs `copy(x)`;
 *   a function changes a caller's collection only through a `Mut[...]` parameter;
 * - `self` doesn't escape a method (no `return self`, no passing or storing it);
 * - `match` on an enum covers every member or has `case _`;
 * - functions that return a value do so on every path. */
#include "check_internal.h"
#include "english.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>

/* ------------------------------------------------------------------------------------------------ errors */

static bool in_english(Checker *C, int line) {
    for (size_t i = 0; i + 1 < C->english.count; i += 2)
        if ((size_t)line >= C->english.items[i] && (size_t)line < C->english.items[i + 1]) return true;
    return false;
}

static MdError make_error(Checker *C, int line, const char *hint, const char *token, const PyNode *node,
                          const char *msg) {
    if (line > 0 && in_english(C, line)) node = NULL, token = NULL;
    MdError e = md_error(msg, line > 0 ? (size_t)line : 0, hint);
    e.token = token;
    if (node && C->code_col >= 0) {
        e.byte_columns = true;
        e.col_start = (size_t)(C->code_col + node->col_offset + 1);
        int end = node->end_col_offset ? node->end_col_offset : node->col_offset + 1;
        e.col_end = (size_t)(C->code_col + end + 1);
    }
    return e;
}

static const char *vformat(Checker *C, const char *format, va_list args) {
    MdBuf b = {0};
    md_buf_vprintf(&b, format, args);
    char *out = md_buf_take(&b, C->A);
    md_buf_free(&b);
    return out;
}

const char *fmt(Checker *C, const char *format, ...) {
    va_list args;
    va_start(args, format);
    const char *out = vformat(C, format, args);
    va_end(args);
    return out;
}

void cerr_code(Checker *C, MdDiagnosticCode code, int line, const char *hint, const PyNode *node,
               const char *format, ...) {
    va_list args;
    va_start(args, format);
    const char *msg = vformat(C, format, args);
    va_end(args);
    MdError error = make_error(C, line, hint, NULL, node, msg);
    error.code = code;
    md_raise(C->errors, error);
}

void cerr_token(Checker *C, int line, const char *hint, const char *token, const char *format, ...) {
    va_list args;
    va_start(args, format);
    const char *msg = vformat(C, format, args);
    va_end(args);
    md_raise(C->errors, make_error(C, line, hint, token, NULL, msg));
}

void cerr_soft(Checker *C, int line, const char *hint, const PyNode *node, const char *format, ...) {
    va_list args;
    va_start(args, format);
    const char *msg = vformat(C, format, args);
    va_end(args);
    md_errors_add(C->errors, make_error(C, line, hint, NULL, node, msg));
}

/* errors.add(CompileError(...)): not fatal, no column. */
void cerr_add(Checker *C, int line, const char *hint, const char *format, ...) {
    va_list args;
    va_start(args, format);
    const char *msg = vformat(C, format, args);
    va_end(args);
    md_errors_add(C->errors, md_error(msg, line > 0 ? (size_t)line : 0, hint));
}

static void cerr_add_token(Checker *C, int line, const char *hint, const char *token, const char *msg) {
    MdError e = md_error(msg, line > 0 ? (size_t)line : 0, hint);
    e.token = token;
    md_errors_add(C->errors, e);
}

/* The code of a step without the calls that check its positions, which the reader never wrote:
 * `xs[checked_position(k)]` is shown as `xs[k - 1]`. */
static const char *without_checks(MdArena *A, const char *code) {
    static const struct { const char *call, *before, *after; } CHECKS[] = {
        {"checked_position(", "", " - 1"}, {"checked_from_end(", "-", ""}, {"checked_amount(", "", ""},
        {"checked_last(", "-", ""},
    };
    if (!strstr(code, "checked_")) return code;
    MdBuf out = {0};
    for (const char *at = code; *at;) {
        bool inner = at > code && (isalnum((unsigned char)at[-1]) || at[-1] == '_');   /* part of a longer name */
        size_t i = inner ? sizeof CHECKS / sizeof *CHECKS : 0;
        while (i < sizeof CHECKS / sizeof *CHECKS && strncmp(at, CHECKS[i].call, strlen(CHECKS[i].call)) != 0) ++i;
        if (i == sizeof CHECKS / sizeof *CHECKS) {
            md_buf_putc(&out, *at++);
            continue;
        }
        const char *inside = at + strlen(CHECKS[i].call), *end = inside;
        char quote = 0;
        for (int depth = 1; *end; ++end) {
            if (quote) {
                if (*end == '\\' && end[1]) ++end;
                else if (*end == quote) quote = 0;
            } else if (*end == '\'' || *end == '"') quote = *end;
            else if (*end == '(') ++depth;
            else if (*end == ')' && --depth == 0) break;
        }
        const char *amount = without_checks(A, md_format(A, "%.*s", (int)(end - inside), inside));
        bool group = *CHECKS[i].before && strchr(amount, ' ');
        md_buf_printf(&out, group ? "%s(%s)%s" : "%s%s%s", CHECKS[i].before, amount, CHECKS[i].after);
        at = *end ? end + 1 : end;
    }
    return md_buf_take(&out, A);
}

const char *unparse(Checker *C, const PyNode *node) {
    return node ? without_checks(C->A, py_unparse(C->A, node)) : "";
}

/* difflib.get_close_matches(name, options, n=1, cutoff=0.6), on bytes. */
static size_t longest(const char *a, size_t alo, size_t ahi, const char *b, size_t blo, size_t bhi, size_t *bi,
                      size_t *bj) {
    size_t besti = alo, bestj = blo, bestsize = 0;
    size_t lb = strlen(b) + 1;
    size_t *j2len = calloc(lb, sizeof *j2len), *next = calloc(lb, sizeof *next);
    if (!j2len || !next) md_out_of_memory();
    for (size_t i = alo; i < ahi; ++i) {
        memset(next, 0, lb * sizeof *next);
        for (size_t j = blo; j < bhi; ++j) {
            if (b[j] != a[i]) continue;
            size_t k = next[j + 1] = (j > 0 ? j2len[j] : 0) + 1;
            if (k > bestsize) {
                besti = i - k + 1;
                bestj = j - k + 1;
                bestsize = k;
            }
        }
        size_t *t = j2len;
        j2len = next;
        next = t;
    }
    free(j2len);
    free(next);
    while (besti > alo && bestj > blo && a[besti - 1] == b[bestj - 1]) --besti, --bestj, ++bestsize;
    while (besti + bestsize < ahi && bestj + bestsize < bhi && a[besti + bestsize] == b[bestj + bestsize]) ++bestsize;
    *bi = besti;
    *bj = bestj;
    return bestsize;
}

static size_t matches(const char *a, size_t alo, size_t ahi, const char *b, size_t blo, size_t bhi) {
    if (alo >= ahi || blo >= bhi) return 0;
    size_t i, j, k = longest(a, alo, ahi, b, blo, bhi, &i, &j);
    if (!k) return 0;
    return k + matches(a, alo, i, b, blo, j) + matches(a, i + k, ahi, b, j + k, bhi);
}

static double ratio(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    if (la + lb == 0) return 1.0;
    return 2.0 * (double)matches(a, 0, la, b, 0, lb) / (double)(la + lb);
}

static const char *suggestion(MdArena *arena, const char *name, const char *const *options, size_t count,
                              const char **replacement) {
    const char *best = NULL;
    bool tied = false;
    double best_ratio = 0;
    for (size_t i = 0; i < count; ++i) {
        double r = ratio(options[i], name);
        if (r < 0.6) continue;
        if (best && r == best_ratio && strcmp(options[i], best) != 0) tied = true;
        if (!best || r > best_ratio || (r == best_ratio && strcmp(options[i], best) > 0)) {
            if (r > best_ratio) tied = false;
            best = options[i];
            best_ratio = r;
        }
    }
    if (!best) return NULL;
    if (replacement && !tied) *replacement = best;
    MdBuf b = {0};
    md_buf_printf(&b, "did you mean `%s`?", best);
    const char *out = md_buf_take(&b, arena);
    md_buf_free(&b);
    return out;
}

const char *md_did_you_mean(MdArena *arena, const char *name, const char *const *options, size_t count) {
    return suggestion(arena, name, options, count, NULL);
}

void unknown_name(Checker *C, int line, const PyNode *node, const char *id, IrStrs *known) {
    const char *replacement = NULL;
    const char *hint = suggestion(C->A, id, known->items, known->count, &replacement);
    md_vec_free(known);
    MdError error = make_error(C, line, hint, NULL, node, fmt(C, "unknown name `%s`", id));
    error.token = id;
    error.code = MD_DIAG_NAME;
    error.replacement = replacement;
    md_raise(C->errors, error);
}

const char *did_you_mean(Checker *C, const char *name, const char *const *options, size_t count) {
    return md_did_you_mean(C->A, name, options, count);
}

const char *did_you_mean_strs(Checker *C, const char *name, const IrStrs *options) {
    return did_you_mean(C, name, options->items, options->count);
}

/* re.fullmatch(r"[a-z_]\w*") and friends. */
bool fullmatch_ident(const char *s, int first_class) {
    unsigned char c = (unsigned char)s[0];
    if (!c) return false;
    switch (first_class) {
    case 0: if (!(isalpha(c) || c == '_' || c >= 0x80)) return false; break;
    case 1: if (!((c >= 'a' && c <= 'z') || c == '_')) return false; break;
    case 2: if (!(c >= 'A' && c <= 'Z')) return false; break;
    default: break;
    }
    for (const char *p = s + 1; *p; ++p)
        if (!md_word(*p)) return false;
    return true;
}

/* ------------------------------------------------------------------------------------------------ small sets */

void set_add(MdMap *set, const char *key) {
    if (!md_map_has(set, key)) md_map_set(set, key, NULL);
}

bool set_has(const MdMap *set, const char *key) { return md_map_has(set, key); }

bool ptr_has(const PtrSet *set, const void *p) {
    for (size_t i = 0; i < set->count; ++i)
        if (set->items[i] == p) return true;
    return false;
}

void ptr_add(PtrSet *set, const void *p) {
    if (!ptr_has(set, p)) md_vec_push(set, p);
}

static MdMap *calls_of(Checker *C, const char *key) {
    MdMap *s = md_map_get(&C->calls, key);
    if (!s) {
        s = md_alloc(C->A, sizeof *s);
        memset(s, 0, sizeof *s);
        md_map_set(&C->calls, md_strdup(C->A, key), s);
    }
    return s;
}

/* ------------------------------------------------------------------------------------------------ scopes */

Scope *scope_new(Checker *C, Scope *parent, bool loop) {
    Scope *s = md_alloc(C->A, sizeof *s);
    memset(s, 0, sizeof *s);
    s->parent = parent;
    s->in_loop = loop || (parent && parent->in_loop);
    return s;
}

VarInfo *scope_lookup(Scope *s, const char *name) {
    for (; s; s = s->parent) {
        VarInfo *v = md_map_get(&s->vars, name);
        if (v) return v;
    }
    return NULL;
}

VarInfo *scope_set(Checker *C, Scope *s, const char *name, const IrType *type, const char *kind, IrNode *decl,
                   bool mut_param) {
    VarInfo *v = md_alloc(C->A, sizeof *v);
    v->type = type;
    v->kind = kind;
    v->decl = decl;
    v->mut_param = mut_param;
    md_map_set(&s->vars, name, v);
    return v;
}

/* ------------------------------------------------------------------------------------------------ helpers */

const char *func_key(Checker *C, const IrFunc *f) {
    return f->owner ? fmt(C, "%s.%s", f->owner, f->name) : f->name;
}

bool is_place(const IrNode *e) {
    while (e->k == IR_UNWRAP) e = e->operand;
    if (e->k == IR_INDEX) {
        const IrNode *base = e->obj;
        while (base->k == IR_INDEX || base->k == IR_UNWRAP) base = base->k == IR_INDEX ? base->obj : base->operand;
        if (base->k == IR_CALL || base->k == IR_METHODCALL || base->k == IR_STATICCALL || base->k == IR_CALLVALUE)
            return false;
    }
    return e->k == IR_NAME || e->k == IR_FIELDGET || e->k == IR_INDEX;
}

bool is_const_expr(const IrNode *e) {
    switch (e->k) {
    case IR_CONST: case IR_ENUMMEMBER: return true;
    case IR_NAME: return strcmp(e->kind, "const") == 0;
    case IR_BINOP: return is_const_expr(e->left) && is_const_expr(e->right);
    case IR_BUILTIN:
        if (strcmp(e->name, "float") != 0 && strcmp(e->name, "some") != 0) return false;
        for (size_t i = 0; i < e->args.count; ++i)
            if (!is_const_expr(e->args.items[i])) return false;
        return true;
    case IR_LISTLIT:
        for (size_t i = 0; i < e->elems.count; ++i)
            if (!is_const_expr(e->elems.items[i])) return false;
        return true;
    case IR_NEG: return is_const_expr(e->operand);
    default: return false;
    }
}

bool free_in(const IrType *t, const IrStrs *tparams) {
    MdMap vars = {0};
    ir_type_vars(t, &vars);
    bool found = false;
    for (size_t i = 0; i < tparams->count && !found; ++i) found = md_map_has(&vars, tparams->items[i]);
    md_map_free(&vars);
    return found;
}

const char *a_type(Checker *C, const IrType *t) {
    char c = (char)tolower((unsigned char)t->text[0]);
    return fmt(C, "%s %s", strchr("aeiou", c) && c ? "an" : "a", t->text);
}

const char *none_hint(Checker *C, const PyNode *node) {
    const char *src = unparse(C, node);
    if (node->kind == PY_Name) return fmt(C, "check `if %s is not None:` first", src);
    const char *name = node->kind == PY_Attribute ? node->u.Attribute.attr : "value";
    return fmt(C, "only variables are narrowed by a check: `%s = %s`, then `if %s is not None:`", name, src, name);
}

void tparam_env(const IrStrs *tparams, const IrType *const *args, size_t nargs, MdMap *out) {
    for (size_t i = 0; i < tparams->count && i < nargs; ++i) md_map_set(out, tparams->items[i], (void *)args[i]);
}

const IrType *self_type(Checker *C, IrClass *c) {
    (void)C;
    const IrType *args[16];
    for (size_t i = 0; i < c->tparams.count && i < 16; ++i) args[i] = ir_var_t(c->tparams.items[i]);
    return ir_named(c->name, args, c->tparams.count);
}

/* Type arguments seen from a base class: `class IntBox extends Box[int]` gives T = int in Box. */
void base_env(Checker *C, IrClass *c, IrClass *target, const MdMap *env, MdMap *out) {
    md_map_each(env, e) md_map_set(out, e->key, e->value);
    IrClass *cur = c;
    while (cur && strcmp(cur->name, target->name) != 0) {
        if (!cur->base) break;
        IrClass *b = ir_class(C->m, cur->base->name);
        if (b) {
            MdMap next = {0};
            for (size_t i = 0; i < b->tparams.count && i < cur->base->nargs; ++i)
                md_map_set(&next, b->tparams.items[i], (void *)ir_substitute(cur->base->args[i], out));
            md_map_free(out);
            *out = next;
        }
        cur = b;
    }
}

static bool breaks(const IrList *body) {
    for (size_t i = 0; i < body->count; ++i) {
        const IrNode *s = body->items[i];
        if (s->k == IR_BREAK) return true;
        if (s->k == IR_IF && (breaks(&s->then) || breaks(&s->orelse))) return true;
        if (s->k == IR_MATCH)
            for (size_t j = 0; j < s->cases.count; ++j)
                if (breaks(s->cases.items[j].body)) return true;
        if (s->k == IR_TRY && (breaks(&s->body) || breaks(&s->handler))) return true;
    }
    return false;
}

bool always_exits(const IrList *body) {
    if (!body->count) return false;
    IrKind k = md_vec_last(body)->k;
    return k == IR_RETURN || k == IR_RAISE || k == IR_BREAK || k == IR_CONTINUE;
}

bool always_returns(const IrList *body) {
    if (!body->count) return false;
    const IrNode *last = md_vec_last(body);
    switch (last->k) {
    case IR_RETURN: case IR_RAISE: return true;
    case IR_IF: return always_returns(&last->then) && always_returns(&last->orelse);
    case IR_MATCH:
        for (size_t i = 0; i < last->cases.count; ++i)
            if (!always_returns(last->cases.items[i].body)) return false;
        return true;
    case IR_TRY: return always_returns(&last->body) && always_returns(&last->handler);
    case IR_WHILE:
        if (last->cond->k == IR_CONST && last->cond->cv == CV_BOOL && last->cond->b) return !breaks(&last->body);
        return false;
    default: return false;
    }
}

/* _split_top: split on commas outside brackets. */
static void split_top(Checker *C, const char *s, IrStrs *out) {
    MdBuf cur = {0};
    int depth = 0;
    for (const char *p = s; *p; ++p) {
        if (*p == '[') ++depth;
        else if (*p == ']') --depth;
        if (*p == ',' && depth == 0) {
            md_vec_push(out, md_strdup(C->A, cur.data ? cur.data : ""));
            md_buf_clear(&cur);
        } else {
            md_buf_putc(&cur, *p);
        }
    }
    const char *rest = cur.data ? cur.data : "";
    if (*md_strip(C->A, rest)) md_vec_push(out, md_strdup(C->A, rest));
    md_buf_free(&cur);
}

/* errors.rule_parts: split a rule on commas, keeping `one of a, b, c` (which must come last) in one piece. */
static void rule_parts(Checker *C, const char *rule, IrStrs *out) {
    rule = md_strip(C->A, rule);
    const char *at = NULL;
    for (const char *p = rule; *p; ++p) {
        bool boundary = p == rule || !md_word(p[-1]);
        if (boundary && md_istarts_with(p, "one") && md_space(p[3])) {
            const char *q = p + 3;
            while (md_space(*q)) ++q;
            if (md_istarts_with(q, "of") && !md_word(q[2])) {
                at = p;
                break;
            }
        }
    }
    const char *head = at ? md_strndup(C->A, rule, (size_t)(at - rule)) : rule;
    const char *tail = at ? at : "";
    IrStrs parts = {0};
    const char *start = head;
    for (const char *p = head;; ++p) {
        if (*p == ',' || !*p) {
            const char *part = md_strip(C->A, md_strndup(C->A, start, (size_t)(p - start)));
            if (*part) md_vec_push(out, part);
            if (!*p) break;
            start = p + 1;
        }
    }
    md_vec_free(&parts);
    if (*md_strip(C->A, tail)) md_vec_push(out, md_strip(C->A, tail));
}

/* ------------------------------------------------------------------------------------------------ header */

typedef struct {
    const char *name, *tparams, *extends_, *implements_;   /* NULL when absent */
} Header;

static const char *skip_space(const char *p) {
    while (md_space(*p)) ++p;
    return p;
}

/* HEADER = r"^(\w+)\s*(?:\[([^\]]*)\])?\s*(?:extends\s+(.+?))?\s*(?:implements\s+(.+?))?\s*$" (re.I) */
static bool header_match(Checker *C, const char *text, Header *h) {
    memset(h, 0, sizeof *h);
    const char *p = text;
    const char *start = p;
    while (md_word(*p)) ++p;
    if (p == start) return false;
    h->name = md_strndup(C->A, start, (size_t)(p - start));
    p = skip_space(p);
    if (*p == '[') {
        const char *close = strchr(p, ']');
        if (!close) return false;
        h->tparams = md_strndup(C->A, p + 1, (size_t)(close - p - 1));
        p = skip_space(close + 1);
    }
    /* the rest: optional `extends X`, then optional `implements Y` (non-greedy, so `implements` ends extends) */
    const char *rest = p;
    const char *impl = NULL;
    if (md_istarts_with(rest, "extends") && md_space(rest[7])) {
        const char *x = skip_space(rest + 7);
        if (!*x) return false;
        /* find the first `implements` preceded by whitespace (or at x) that is followed by whitespace */
        const char *scan = x + 1;
        for (; *scan; ++scan) {
            if (md_istarts_with(scan, "implements") && md_space(scan[10])) {
                const char *y = skip_space(scan + 10);
                if (*y) {
                    impl = scan;
                    break;
                }
            }
        }
        const char *end = impl ? impl : x + strlen(x);
        h->extends_ = md_strip(C->A, md_strndup(C->A, x, (size_t)(end - x)));
        if (!*h->extends_) return false;
        rest = impl ? impl : end;
    }
    rest = skip_space(rest);
    if (md_istarts_with(rest, "implements") && md_space(rest[10])) {
        const char *y = skip_space(rest + 10);
        if (!*y) return false;
        h->implements_ = md_strip(C->A, y);
        return true;
    }
    return *rest == 0;
}

/* ------------------------------------------------------------------------------------------------ parse code */

/* Positions in English steps (english.c). `item *i* of *xs*` arrives as xs[checked_position(i)]. Where `i` can't be
 * below 1, such as a loop from 1, the subscript is written as i - 1 without the check. */
typedef struct {
    const PyNode *name;
    int64_t least;
} NameBound;

typedef MD_VEC(NameBound) NameBounds;

#define BOUND_MAX (INT64_C(1) << 31)       /* sums and products of two bounds can't overflow */

static bool literal_int(const PyNode *n, int64_t *out) {
    bool negative = n->kind == PY_UnaryOp && n->u.UnaryOp.op == PY_USub;
    if (negative) n = n->u.UnaryOp.operand;
    if (n->kind != PY_Constant || n->u.Constant.kind != PY_C_INT || n->u.Constant.big) return false;
    *out = negative ? -n->u.Constant.integer : n->u.Constant.integer;
    return true;
}

static bool bounded(int64_t value, int64_t *out) {
    if (value < -BOUND_MAX) return false;
    *out = value < BOUND_MAX ? value : BOUND_MAX;
    return true;
}

/* A number that the int `n` is never below, when one is known. Overflow stops the program in every target. */
static bool lower_bound(const NameBounds *known, const PyNode *n, int64_t *out) {
    int64_t a, b;
    if (literal_int(n, &a)) return bounded(a, out);
    if (n->kind == PY_Name) {
        for (size_t i = 0; i < known->count; ++i)
            if (known->items[i].name == n) {
                *out = known->items[i].least;
                return true;
            }
        return false;
    }
    if (n->kind != PY_BinOp || !lower_bound(known, n->u.BinOp.left, &a)) return false;
    if (n->u.BinOp.op == PY_Sub) return literal_int(n->u.BinOp.right, &b) && b >= 0 && b <= BOUND_MAX && bounded(a - b, out);
    if (!lower_bound(known, n->u.BinOp.right, &b)) return false;
    if (n->u.BinOp.op == PY_Add) return bounded(a + b, out);
    return n->u.BinOp.op == PY_Mult && a >= 0 && b >= 0 && bounded(a * b, out);
}

/* The least value of a loop over range(...). */
static bool range_bound(const NameBounds *known, const PyNode *iter, int64_t *out) {
    if (iter->kind != PY_Call || iter->u.Call.func->kind != PY_Name || strcmp(iter->u.Call.func->u.Name.id, "range") != 0)
        return false;
    const PyList *args = &iter->u.Call.args;
    int64_t step = 1, stop;
    if (args->count == 1) return bounded(0, out);
    if (args->count == 3 && !literal_int(args->items[2], &step)) return false;
    if (args->count < 2 || args->count > 3 || step == 0) return false;
    if (step > 0) return lower_bound(known, args->items[0], out);
    return lower_bound(known, args->items[1], &stop) && bounded(stop + 1, out);
}

/* Something in the loop gives its variable another value. */
static bool set_again(const PyNodeVec *all, const char *name) {
    for (size_t i = 0; i < all->count; ++i) {
        const PyNode *n = all->items[i];
        const char *set = n->kind == PY_Name && n->u.Name.ctx != PY_Load ? n->u.Name.id
                          : n->kind == PY_arg ? n->u.arg.arg
                          : n->kind == PY_MatchAs ? n->u.MatchAs.name
                          : n->kind == PY_MatchStar ? n->u.MatchStar.name
                          : n->kind == PY_ExceptHandler ? n->u.ExceptHandler.name : NULL;
        if (set && strcmp(set, name) == 0) return true;
    }
    return false;
}

/* The uses of a loop variable in the loop's body, or in a comprehension's item and filters. */
static void loop_bounds(NameBounds *known, const PyNode *target, const PyNode *iter, const PyList *parts, const PyNode *item) {
    int64_t least;
    if (target->kind != PY_Name || !range_bound(known, iter, &least)) return;
    PyNodeVec all = {0};
    if (item) py_walk(item, &all);
    for (size_t i = 0; i < parts->count; ++i) py_walk(parts->items[i], &all);
    if (!set_again(&all, target->u.Name.id))
        for (size_t i = 0; i < all.count; ++i)
            if (all.items[i]->kind == PY_Name && strcmp(all.items[i]->u.Name.id, target->u.Name.id) == 0) {
                NameBound use = {all.items[i], least};
                md_vec_push(known, use);
            }
    md_vec_free(&all);
}

static void check_positions(Checker *C, PyNode *tree) {
    static const char *const CHECKS[] = {"checked_position", "checked_from_end", "checked_amount", "checked_last"};
    PyNodeVec all = {0};
    NameBounds known = {0};
    py_walk(tree, &all);                /* outer loops come before the loops in them */
    for (size_t i = 0; i < all.count; ++i) {
        const PyNode *n = all.items[i];
        if (n->kind == PY_For) {
            loop_bounds(&known, n->u.For.target, n->u.For.iter, &n->u.For.body, NULL);
        } else if (n->kind == PY_ListComp && n->u.ListComp.generators.count == 1) {
            const PyNode *gen = n->u.ListComp.generators.items[0];
            loop_bounds(&known, gen->u.comprehension.target, gen->u.comprehension.iter, &gen->u.comprehension.ifs,
                        n->u.ListComp.elt);
        }
    }
    for (size_t i = all.count; i-- > 0;) {                  /* the innermost first */
        PyNode *n = (PyNode *)all.items[i];
        if (n->kind != PY_Call || n->u.Call.func->kind != PY_Name || n->u.Call.args.count != 1) continue;
        size_t k = 0;
        while (k < 4 && strcmp(n->u.Call.func->u.Name.id, CHECKS[k]) != 0) ++k;
        if (k == 4) continue;
        PyNode *value = n->u.Call.args.items[0];
        int64_t least;
        if (!lower_bound(&known, value, &least) || least < (k == 2 ? 0 : 1)) continue;
        PyNode *plain = k == 0 ? md_english_shift(C->A, value, -1) : k == 2 ? value : md_py_unary(C->A, PY_USub, value);
        PyNode where = *n;
        *n = *plain;
        n->lineno = where.lineno, n->end_lineno = where.end_lineno;
        n->col_offset = where.col_offset, n->end_col_offset = where.end_col_offset;
    }
    md_vec_free(&known);
    md_vec_free(&all);
}

PyNode *parse_code(Checker *C, const char *src, int first) {
    PySyntaxError e = {0};
    PyNode *tree = py_parse(C->A, src, &e);
    if (!tree)
        cerr_code(C, MD_DIAG_SYNTAX, first + (e.lineno ? e.lineno : 1) - 1,
                  "algodown blocks use Python syntax with type annotations", NULL, "syntax error: %s", e.msg);
    if (in_english(C, first)) check_positions(C, tree);
    return tree;
}

/* ------------------------------------------------------------------------------------------------ types */

static bool in_strs(const IrStrs *v, const char *s) {
    for (size_t i = 0; i < v->count; ++i)
        if (strcmp(v->items[i], s) == 0) return true;
    return false;
}

static const char *const PRIM_NAMES[] = {"int", "float", "bool", "str", "None"};

static const IrType *prim_named(const char *name) {
    for (size_t i = 0; i < 5; ++i)
        if (strcmp(name, PRIM_NAMES[i]) == 0) return ir_prim(name);
    return NULL;
}

void ensure_tuple(Checker *C, size_t n) {
    const char *name = fmt(C, "Tuple%zu", n);
    if (ir_class(C->m, name)) return;
    IrClass *c = md_alloc(C->A, sizeof *c);
    memset(c, 0, sizeof *c);
    c->kind = "record";
    c->name = name;
    c->is_tuple = true;
    MdBuf doc = {0};
    md_buf_put(&doc, "tuple[");
    const IrType *vars[TUPLE_MAX];
    for (size_t i = 0; i < n; ++i) {
        const char *tp = fmt(C, "T%zu", i);
        md_vec_push(&c->tparams, tp);
        vars[i] = ir_var_t(tp);
        IrField *f = md_alloc(C->A, sizeof *f);
        memset(f, 0, sizeof *f);
        f->name = fmt(C, "v%zu", i);
        f->type = vars[i];
        md_vec_push(&c->fields, f);
        md_buf_printf(&doc, "%s%s", i ? ", " : "", tp);
    }
    md_buf_put(&doc, "]: added by Algodown for tuples");
    c->doc = md_buf_take(&doc, C->A);
    md_buf_free(&doc);
    const IrType *selft = ir_named(name, vars, n);
    IrNode *me = ir_node(C->A, IR_NAME, 0, selft);
    me->id = "self";
    me->kind = "self";
    IrList parts = {0};
    md_vec_push(&parts, ir_const_str(C->A, 0, "("));
    for (size_t i = 0; i < n; ++i) {
        if (i) md_vec_push(&parts, ir_const_str(C->A, 0, ", "));
        IrNode *get = ir_node(C->A, IR_FIELDGET, 0, vars[i]);
        get->obj = me;
        get->name = fmt(C, "v%zu", i);
        get->owner = name;
        IrNode *r = ir_node(C->A, IR_BUILTIN, 0, T_STR);
        r->name = "repr";
        md_vec_push(&r->args, get);
        md_vec_push(&parts, r);
    }
    md_vec_push(&parts, ir_const_str(C->A, 0, ")"));
    IrNode *text = parts.items[0];
    for (size_t i = 1; i < parts.count; ++i) {
        IrNode *b = ir_node(C->A, IR_BINOP, 0, T_STR);
        b->op = "+";
        b->left = text;
        b->right = parts.items[i];
        text = b;
    }
    md_vec_free(&parts);
    IrFunc *str = md_alloc(C->A, sizeof *str);
    memset(str, 0, sizeof *str);
    str->name = "__str__";
    str->ret = T_STR;
    str->owner = name;
    str->doc = "";
    IrNode *ret = ir_node(C->A, IR_RETURN, 0, NULL);
    ret->value = text;
    md_vec_push(&str->body, ret);
    md_map_set(&c->methods, "__str__", str);
    MdMap rest = C->m->classes;
    memset(&C->m->classes, 0, sizeof C->m->classes);
    md_map_set(&C->m->classes, name, c);           /* first: user types may hold tuples */
    md_map_each(&rest, e) md_map_set(&C->m->classes, e->key, e->value);
    md_map_free(&rest);
    calls_of(C, fmt(C, "%s.__init__", name));
    calls_of(C, fmt(C, "%s.__str__", name));
}

static const IrType *type_node(Checker *C, const PyNode *n, int line, const IrStrs *tparams);

static void set_elem(Checker *C, const IrType *t, int line) {
    set_elem_check(C, t, line, NULL);
}

static const IrType *type_node(Checker *C, const PyNode *n, int line, const IrStrs *tparams) {
    const IrType *shape = tensor_annotation(C, n, line);
    if (shape) return shape;
    if (n->kind == PY_Constant && n->u.Constant.kind == PY_C_NONE) return T_NONE;
    if (n->kind == PY_Name) {
        const char *id = n->u.Name.id;
        const IrType *p = prim_named(id);
        if (p) return p;
        if (in_strs(tparams, id)) return ir_var_t(id);
        if (md_map_has(&C->m->enums, id)) return ir_named(id, NULL, 0);
        IrClass *c = ir_class(C->m, id);
        if (c) {
            if (c->tparams.count) {
                MdBuf b = {0};
                for (size_t i = 0; i < c->tparams.count; ++i) md_buf_printf(&b, "%s%s", i ? ", " : "", c->tparams.items[i]);
                const char *list = md_buf_take(&b, C->A);
                md_buf_free(&b);
                cerr_token(C, line, NULL, id, "`%s` needs type arguments: `%s[%s]`", id, id, list);
            }
            return ir_named(id, NULL, 0);
        }
        if (strcmp(id, "Error") == 0) return T_ERROR;
        if (strcmp(id, "Optional") == 0) cerr(C, line, NULL, NULL, "write `T | None`");
        if (strcmp(id, "List") == 0) cerr(C, line, NULL, NULL, "write `list[T]`");
        if (strcmp(id, "Dict") == 0) cerr(C, line, NULL, NULL, "write `dict[K, V]`");
        IrStrs known = {0};
        for (size_t i = 0; i < 5; ++i) md_vec_push(&known, PRIM_NAMES[i]);
        md_map_each(&C->m->classes, e) md_vec_push(&known, e->key);
        md_map_each(&C->m->enums, e) md_vec_push(&known, e->key);
        for (size_t i = 0; i < tparams->count; ++i) md_vec_push(&known, tparams->items[i]);
        cerr_token(C, line, did_you_mean_strs(C, id, &known), id, "unknown type `%s`", id);
    }
    if (n->kind == PY_BinOp && n->u.BinOp.op == PY_BitOr) {
        const IrType *left = type_node(C, n->u.BinOp.left, line, tparams);
        const IrType *right = type_node(C, n->u.BinOp.right, line, tparams);
        if (ir_teq(right, T_NONE) && !ir_teq(left, T_NONE)) return left->kind == TY_OPT ? left : ir_opt_t(left);
        if (ir_teq(left, T_NONE) && !ir_teq(right, T_NONE)) return ir_opt_t(right);
        cerr(C, line, "use an interface or an enum for alternatives", NULL,
             "unions other than `T | None` are not supported");
    }
    if (n->kind == PY_Subscript && n->u.Subscript.value->kind == PY_Name &&
        strcmp(n->u.Subscript.value->u.Name.id, "Callable") == 0) {
        const PyNode *sl = n->u.Subscript.slice;
        if (!(sl->kind == PY_Tuple && sl->u.List.elts.count == 2 && sl->u.List.elts.items[0]->kind == PY_List))
            cerr(C, line, "e.g. `Callable[[int], bool]`; `Callable[[], None]` takes nothing and returns nothing", NULL,
                 "write a function type as `Callable[[A, B], R]`");
        const PyList *ps = &sl->u.List.elts.items[0]->u.List.elts;
        const IrType *params[64];
        if (ps->count > 64) cerr(C, line, NULL, NULL, "function types take at most %d parameters", FUNC_MAX_PARAMS);
        for (size_t i = 0; i < ps->count; ++i) params[i] = type_node(C, ps->items[i], line, tparams);
        if (ps->count > FUNC_MAX_PARAMS)
            cerr(C, line, "pass a record or class that groups them", NULL, "function types take at most %d parameters",
                 FUNC_MAX_PARAMS);
        return ir_func_t(params, ps->count, type_node(C, sl->u.List.elts.items[1], line, tparams));
    }
    if (n->kind == PY_Name && strcmp(n->u.Name.id, "Callable") == 0)
        cerr(C, line, "e.g. `Callable[[int], bool]`", NULL, "`Callable` needs its parameter and return types");
    if (n->kind == PY_Subscript && n->u.Subscript.value->kind == PY_Name) {
        const PyNode *sl = n->u.Subscript.slice;
        const PyNode *const *argn = sl->kind == PY_Tuple ? (const PyNode *const *)sl->u.List.elts.items : &sl;
        size_t nargs = sl->kind == PY_Tuple ? sl->u.List.elts.count : 1;
        const IrType *ts[64];
        if (nargs > 64) nargs = 64;
        for (size_t i = 0; i < nargs; ++i) ts[i] = type_node(C, argn[i], line, tparams);
        const char *name = n->u.Subscript.value->u.Name.id;
        if (strcmp(name, "list") == 0 && nargs == 1) return ir_list_t(ts[0]);
        if (strcmp(name, "set") == 0 && nargs == 1) {
            set_elem(C, ts[0], line);
            return ir_set_t(ts[0]);
        }
        if (ir_class(C->m, name) || strcmp(name, "tuple") == 0) {
            for (size_t i = 0; i < nargs; ++i)
                if (ir_has_func(ts[i]))
                    cerr(C, line, "keep functions in a class field, a list or a dict", NULL,
                         "a function type can't be a type argument: %s[...%s...]", name, ts[i]->text);
        }
        if (strcmp(name, "tuple") == 0) {
            if (nargs < TUPLE_MIN || nargs > TUPLE_MAX)
                cerr(C, line, "use a list, or a `## Record:` with named fields", NULL, "tuples have %d to %d items",
                     TUPLE_MIN, TUPLE_MAX);
            ensure_tuple(C, nargs);
            return ir_tuple_t(ts, nargs);
        }
        if (strcmp(name, "dict") == 0 && nargs == 2) {
            if (!ir_teq(ts[0], T_INT) && !ir_teq(ts[0], T_STR) && !ir_teq(ts[0], T_BOOL) &&
                !(ts[0]->kind == TY_NAMED && md_map_has(&C->m->enums, ts[0]->name)))
                cerr(C, line, NULL, NULL, "dict keys must be int, str, bool or an enum, not %s", ts[0]->text);
            return ir_dict_t(ts[0], ts[1]);
        }
        IrClass *c = ir_class(C->m, name);
        if (c) {
            if (nargs != c->tparams.count)
                cerr_token(C, line, NULL, name, "`%s` takes %zu type argument(s)", name, c->tparams.count);
            return ir_named(name, ts, nargs);
        }
        if (strcmp(name, "Mut") == 0) cerr(C, line, NULL, NULL, "`Mut[...]` is only for parameters");
        cerr_token(C, line, NULL, name, "unknown generic type `%s`", name);
    }
    cerr(C, line, NULL, NULL, "can't read the type `%s`", unparse(C, n));
}

const IrType *type_of(Checker *C, const PyNode *node, int line, const IrStrs *tparams) {
    return type_node(C, node, line, tparams);
}


const IrType *type_of_src(Checker *C, const char *src, int line, const IrStrs *tparams) {
    if (md_english_looks(src)) src = md_english_parse_type(C->A, C->errors, src, line, NULL);
    const char *text = md_strip_chars(C->A, md_strip(C->A, src), "`");
    PySyntaxError e = {0};
    PyNode *node = py_parse_expression(C->A, text, &e);
    if (!node)
        cerr(C, line, "types: int, float, bool, str, list[T], dict[K, V], Name | None, class names", NULL,
             "can't read the type `%s`", src);
    return type_node(C, node, line, tparams);
}

/* ------------------------------------------------------------------------------------------------ declarations */

static const char *join_doc(Checker *C, const MdCoreSection *sec) {
    MdBuf b = {0};
    for (size_t i = 0; i < sec->doc.count; ++i) md_buf_printf(&b, "%s%s", i ? "\n\n" : "", sec->doc.items[i]);
    const char *out = md_buf_take(&b, C->A);
    md_buf_free(&b);
    return out;
}

static bool is_kind(const MdCoreSection *sec, const char *kind) { return strcmp(sec->kind, kind) == 0; }

static void declare(Checker *C, MdCoreSection *sec) {
    if (is_kind(sec, "functions") || is_kind(sec, "host functions") || is_kind(sec, "constants") || is_kind(sec, "main")) {
        if (is_kind(sec, "main")) {
            for (size_t i = 0; i < C->prog->core.count; ++i) {
                MdCoreSection *s = C->prog->core.items[i];
                if (s != sec && is_kind(s, "main") && s->line < sec->line)
                    cerr_code(C, MD_DIAG_MAIN, (int)sec->line, NULL, NULL, "there can be only one `## Main` section");
            }
        }
        md_map_set(&C->sections, fmt(C, "%s@%zu", sec->kind, sec->line), sec);
        return;
    }
    if (is_kind(sec, "test")) return;
    Header h;
    if (!header_match(C, sec->header, &h))
        cerr(C, (int)sec->line, "write e.g. `## Class: Circle extends Shape implements Drawable` or `## Record: Point[T]`",
             NULL, "can't read the header `%s`", sec->header);
    const char *name = h.name;
    if (is_kind(sec, "native")) {
        if (!fullmatch_ident(name, 0))
            cerr(C, (int)sec->line, NULL, NULL, "`## Native: %s` needs a plain name, e.g. `## Native: legacy`", name);
        if (md_map_has(&C->m->natives, name))
            cerr_token(C, (int)sec->line, NULL, name, "Native: %s is defined twice", name);
        IrNative *nd = md_alloc(C->A, sizeof *nd);
        memset(nd, 0, sizeof *nd);
        nd->name = name;
        nd->line = (int)sec->line;
        nd->doc = join_doc(C, sec);
        md_map_set(&C->m->natives, name, nd);
        md_map_set(&C->sections, fmt(C, "native@%zu", sec->line), sec);
        return;
    }
    if (is_kind(sec, "function")) {
        md_map_set(&C->sections, fmt(C, "function@%zu", sec->line), sec);
        return;
    }
    if (!isupper((unsigned char)name[0])) {
        /* str.capitalize(): the first character upper, the rest lower */
        char *cap = md_strdup(C->A, name);
        cap[0] = (char)toupper((unsigned char)cap[0]);
        for (char *p = cap + 1; *p; ++p) *p = (char)tolower((unsigned char)*p);
        cerr_token(C, (int)sec->line, fmt(C, "call it `%s`", cap), name, "type names start with a capital letter: `%s`",
                   name);
    }
    if (ir_is_tuple_name(name))
        cerr_token(C, (int)sec->line, "choose another name", name, "`%s` is reserved for tuples", name);
    if (ir_class(C->m, name) || md_map_has(&C->m->enums, name) || prim_named(name) || strcmp(name, "Error") == 0 ||
        strcmp(name, "Mut") == 0)
        cerr_token(C, (int)sec->line, NULL, name, "`%s` is defined twice (or is a built-in name)", name);
    const char *doc = join_doc(C, sec);
    if (is_kind(sec, "enum")) {
        if (h.tparams || h.extends_ || h.implements_)
            cerr(C, (int)sec->line, NULL, NULL, "enums have no type parameters, base or interfaces");
        IrEnum *en = md_alloc(C->A, sizeof *en);
        memset(en, 0, sizeof *en);
        en->name = name;
        en->line = (int)sec->line;
        en->doc = doc;
        for (size_t i = 0; i < sec->items.count; ++i) {
            const char *text = md_strip(C->A, sec->items.items[i].text);
            int ln = (int)sec->items.items[i].line;
            /* `?([A-Za-z_]\w*)`?(?:\s*=\s*(-?\d+))? */
            const char *p = text;
            bool tick = *p == '`';
            if (tick) ++p;
            const char *start = p;
            if (!(isalpha((unsigned char)*p) || *p == '_' || (unsigned char)*p >= 0x80))
                cerr(C, ln, NULL, NULL, "enum member `%s` must be a name, optionally `= number`", sec->items.items[i].text);
            while (md_word(*p)) ++p;
            const char *member = md_strndup(C->A, start, (size_t)(p - start));
            if (*p == '`') ++p;
            const char *q = skip_space(p);
            bool has_value = false;
            int64_t value = 0;
            if (*q == '=') {
                q = skip_space(q + 1);
                const char *num = q;
                if (*q == '-') ++q;
                if (!md_digit(*q)) cerr(C, ln, NULL, NULL, "enum member `%s` must be a name, optionally `= number`", sec->items.items[i].text);
                while (md_digit(*q)) ++q;
                value = strtoll(num, NULL, 10);
                has_value = true;
                p = q;
            }
            if (*p) cerr(C, ln, NULL, NULL, "enum member `%s` must be a name, optionally `= number`", sec->items.items[i].text);
            for (size_t j = 0; j < en->members.count; ++j)
                if (strcmp(en->members.items[j].name, member) == 0)
                    cerr_token(C, ln, NULL, member, "enum member `%s` is listed twice", member);
            IrMember mem = {member, has_value ? value : (en->members.count ? md_vec_last(&en->members).value + 1 : 0)};
            md_vec_push(&en->members, mem);
        }
        if (!en->members.count)
            cerr(C, (int)sec->line, NULL, NULL, "Enum: %s needs members as list items, e.g. `- RED`", name);
        md_map_set(&C->m->enums, name, en);
        md_map_set(&C->sections, name, sec);
        return;
    }
    const char *kind = (is_kind(sec, "class") || is_kind(sec, "abstract class")) ? "class" : sec->kind;
    IrClass *c = md_alloc(C->A, sizeof *c);
    memset(c, 0, sizeof *c);
    c->kind = kind;
    c->name = name;
    if (h.tparams) {
        IrStrs parts = {0};
        const char *start = h.tparams;
        for (const char *p = h.tparams;; ++p) {
            if (*p == ',' || !*p) {
                const char *t = md_strip(C->A, md_strndup(C->A, start, (size_t)(p - start)));
                if (*t) md_vec_push(&c->tparams, t);
                if (!*p) break;
                start = p + 1;
            }
        }
        md_vec_free(&parts);
    }
    for (size_t i = 0; i < c->tparams.count; ++i)
        if (!fullmatch_ident(c->tparams.items[i], 2))
            cerr_token(C, (int)sec->line, NULL, c->tparams.items[i], "type parameter `%s` must be a capitalised name like `T`",
                       c->tparams.items[i]);
    c->abstract = is_kind(sec, "abstract class") || strcmp(kind, "interface") == 0;
    c->line = (int)sec->line;
    c->doc = doc;
    c->extends_ = h.extends_;
    c->implements_ = h.implements_;
    md_map_set(&C->m->classes, name, c);
    md_map_set(&C->sections, name, sec);
}

static IrFunc *func_decl(Checker *C, const PyNode *node, int first, IrClass *c, const char *native);

static void methods_block(Checker *C, IrClass *c, int first, const char *src, bool from_item) {
    (void)from_item;
    PyNode *tree = parse_code(C, src, first);
    const PyList *body = &tree->u.Module.body;
    for (size_t i = 0; i < body->count; ++i) {
        const PyNode *node = body->items[i];
        int ln = first + node->lineno - 1;
        if (node->kind != PY_FunctionDef)
            cerr(C, ln, "put statements in `## Main` or in a function", NULL,
                 "only method definitions (`def`) go in a %s block", c->kind);
        IrFunc *f = func_decl(C, node, first, c, NULL);
        if (ir_method(c, f->name) || (strcmp(f->name, "__post_init__") == 0 && c->post_init))
            cerr_token(C, f->line, NULL, f->name, "method `%s` is defined twice in %s", f->name, c->name);
        if (strcmp(f->name, "__post_init__") == 0) {
            if (f->params.count || !ir_teq(f->ret, T_NONE))
                cerr(C, f->line, NULL, NULL, "`__post_init__(self)` takes no parameters and returns nothing");
            c->post_init = f;
            continue;
        }
        if (ir_is_interface(c) && !f->abstract)
            cerr(C, f->line, "shared code goes in an abstract class", NULL,
                 "interface methods have no body: write `def %s(...) -> ...: ...`", f->name);
        if (f->abstract && strcmp(c->kind, "class") == 0 && !c->abstract)
            cerr(C, f->line, NULL, NULL, "`%s` has no body, so %s must be an `## Abstract class`", f->name, c->name);
        if (f->static_ && ir_is_interface(c)) cerr(C, f->line, NULL, NULL, "interfaces have no static methods");
        md_map_set(&c->methods, f->name, f);
    }
}

static void fields_table(Checker *C, IrClass *c, int line, const MdTable *rows);

static void signatures(Checker *C, MdCoreSection *sec) {
    if (is_kind(sec, "enum")) return;
    /* sec.header.split("[")[0].split()[0] */
    const char *h = sec->header;
    const char *br = strchr(h, '[');
    const char *head = br ? md_strndup(C->A, h, (size_t)(br - h)) : h;
    head = skip_space(head);
    const char *end = head;
    while (*end && !md_space(*end)) ++end;
    IrClass *c = ir_class(C->m, md_strndup(C->A, head, (size_t)(end - head)));
    if (!c) return;
    C->cls = c;
    if (c->extends_) {
        IrStrs parts = {0};
        split_top(C, c->extends_, &parts);
        if (ir_is_interface(c)) {
            for (size_t i = 0; i < parts.count; ++i)
                md_vec_push(&c->interfaces, type_of_src(C, md_strip(C->A, parts.items[i]), (int)sec->line, &c->tparams));
        } else {
            if (parts.count > 1)
                cerr(C, (int)sec->line, "e.g. `## Class: Dog extends Animal implements Pet, Named`", NULL,
                     "a class extends one base class; use `implements` for interfaces");
            c->base = type_of_src(C, md_strip(C->A, parts.items[0]), (int)sec->line, &c->tparams);
        }
    }
    if (c->implements_) {
        if (ir_is_interface(c)) cerr(C, (int)sec->line, NULL, NULL, "interfaces `extend` other interfaces");
        IrStrs parts = {0};
        split_top(C, c->implements_, &parts);
        for (size_t i = 0; i < parts.count; ++i)
            md_vec_push(&c->interfaces, type_of_src(C, md_strip(C->A, parts.items[i]), (int)sec->line, &c->tparams));
    }
    for (size_t i = 0; i < sec->tables.count; ++i) fields_table(C, c, (int)sec->tables.items[i].line, &sec->tables.items[i]);
    for (size_t i = 0; i < sec->code.count; ++i)
        methods_block(C, c, (int)sec->code.items[i].line, sec->code.items[i].source, false);
    if (sec->items.count && !ir_is_interface(c)) {
        char *k = md_strdup(C->A, c->kind);
        k[0] = (char)toupper((unsigned char)k[0]);
        cerr(C, (int)sec->items.items[0].line,
             "fields go in a table (field | type | default | rule), methods in an ```algodown block", NULL,
             "don't understand `%s` in %s: %s", sec->items.items[0].text, k, c->name);
    }
    if (sec->items.count && ir_is_interface(c)) {
        for (size_t i = 0; i < sec->items.count; ++i) {   /* `- area() -> float`: `self` is implied */
            const char *sig = md_strip_chars(C->A, sec->items.items[i].text, "` ");
            const char *paren = strchr(sig, '(');
            bool has_self = false;
            if (paren) {
                /* re.match(r"\w+\s*\(\s*self\b", sig) */
                const char *p = sig;
                while (md_word(*p)) ++p;
                if (p > sig) {
                    p = skip_space(p);
                    if (*p == '(') {
                        p = skip_space(p + 1);
                        if (strncmp(p, "self", 4) == 0 && !md_word(p[4])) has_self = true;
                    }
                }
            }
            if (paren && !has_self) {
                const char *head2 = md_strndup(C->A, sig, (size_t)(paren - sig));
                const char *rest = paren + 1;
                bool empty = *md_strip(C->A, rest) == ')';
                sig = fmt(C, "%s(self%s%s", head2, empty ? "" : ", ", rest);
            }
            methods_block(C, c, (int)sec->items.items[i].line, fmt(C, "def %s: ...", sig), true);
        }
    }
}

static bool float_text(const char *s, double *out) {
    /* -?[\d.]+ */
    const char *p = s;
    if (*p == '-') ++p;
    if (!*p) return false;
    for (const char *q = p; *q; ++q)
        if (!md_digit(*q) && *q != '.') return false;
    char *end;
    *out = strtod(s, &end);
    return *end == 0 && end != s;
}

/* A bound is kept as a double. For a whole number it must be the number that the document says, or the rule moves. False for
 * the largest whole number as an upper bound, which rules nothing out. `text` is what float_text() read. */
static bool whole_bound(Checker *C, const IrField *f, const char *text, bool upper, const char *rule, int line) {
    errno = 0;
    long long n = strtoll(text, NULL, 10);
    double x = strtod(text, NULL);
    const char *dot = strchr(text, '.');
    bool past = errno == ERANGE, fraction = dot && dot[1 + strspn(dot + 1, "0")];
    if (upper && !past && !fraction && n == LLONG_MAX) return false;
    if (past || x >= 9223372036854775808.0 || x < -9223372036854775808.0)
        cerr(C, line, "leave out that side of the range", NULL, "the rule `%s` for `%s` passes the end of the whole numbers", rule, f->name);
    if (fraction && x == floor(x))
        cerr(C, line, "use a whole number", NULL, "the bound %s of `%s` would be rounded to a whole number", text, f->name);
    if (!fraction && (long long)x != n)
        cerr(C, line, fmt(C, "use %lld or a %s bound", x > 0 ? 9007199254740992LL : -9007199254740992LL, x > 0 ? "smaller" : "larger"), NULL,
             "the bound %lld of `%s` is too large to be exact", n, f->name);
    return true;
}

static void field_rule(Checker *C, IrField *f, const char *rule, int line) {
    IrStrs parts = {0};
    rule_parts(C, rule, &parts);
    for (size_t i = 0; i < parts.count; ++i) {
        const char *part = parts.items[i];
        const char *dots = strstr(part, ".."), *low = NULL, *high = NULL;
        double a, b;
        bool done = false;
        if (md_iequal(part, "required")) {
            f->required = true;
            done = true;
        } else if (dots) {
            const char *l = md_strip(C->A, md_strndup(C->A, part, (size_t)(dots - part)));
            const char *r = md_strip(C->A, dots + 2);
            /* (-?[\d.]+)\s*\.\.\s*(-?[\d.]+): the first group is greedy over [\d.] */
            if (float_text(l, &a) && float_text(r, &b) && !md_space(part[strlen(part) - 1])) {
                f->has_lo = f->has_hi = true;
                f->lo = a;
                f->hi = b;
                low = l;
                high = r;
                done = true;
            }
        }
        if (!done && (part[0] == '>' || part[0] == '<')) {
            const char *op = part[1] == '=' ? md_strndup(C->A, part, 2) : md_strndup(C->A, part, 1);
            const char *num = skip_space(part + strlen(op));
            if (float_text(num, &a)) {
                if (op[0] == '>') {
                    f->has_lo = true;
                    f->lo = a;
                    f->lo_strict = strcmp(op, ">") == 0;
                    low = num;
                } else {
                    f->has_hi = true;
                    f->hi = a;
                    f->hi_strict = strcmp(op, "<") == 0;
                    high = num;
                }
                done = true;
            }
        }
        if (!done && md_istarts_with(part, "one") && md_space(part[3])) {
            const char *q = skip_space(part + 3);
            if (md_istarts_with(q, "of") && md_space(q[2])) {
                const char *list = skip_space(q + 2);
                if (*list) {
                    const char *start = list;
                    for (const char *p = list;; ++p) {
                        if (*p == ',' || !*p) {
                            const char *item = md_strndup(C->A, start, (size_t)(p - start));
                            item = md_strip_chars(C->A, md_strip(C->A, item), "`'\"");
                            md_vec_push(&f->one_of, item);
                            if (!*p) break;
                            start = p + 1;
                        }
                    }
                    done = true;
                }
            }
        }
        if (!done)
            cerr(C, line, "rules: required, 0..100, >= 0, one of a, b", NULL, "unknown rule `%s` for field `%s`", part,
                 f->name);
        if ((f->has_lo || f->has_hi) && !ir_is_numeric(f->type))
            cerr(C, line, NULL, NULL, "a range rule needs a number field; `%s` is %s", f->name, f->type->text);
        if (ir_teq(f->type->kind == TY_OPT ? f->type->elem : f->type, T_INT)) {
            if (low) whole_bound(C, f, low, false, part, line);
            if (high) f->has_hi = whole_bound(C, f, high, !f->hi_strict, part, line);
        }
        if (f->one_of.count && !ir_teq(f->type, T_STR))
            cerr(C, line, NULL, NULL, "`one of` needs a str field; `%s` is %s", f->name, f->type->text);
    }
}

/* A rule read outside a type's field table: the columns of a dataset have the same rules. */
IrField *md_field_rule(MdArena *arena, MdErrors *errors, const char *name, const IrType *type, const char *rule, size_t line) {
    Checker *C = md_alloc(arena, sizeof *C);
    memset(C, 0, sizeof *C);
    C->A = arena;
    C->errors = errors;
    C->code_col = -1;
    IrField *f = md_alloc(arena, sizeof *f);
    memset(f, 0, sizeof *f);
    f->name = name;
    f->type = type;
    field_rule(C, f, rule, (int)line);
    return f;
}

static void fields_table(Checker *C, IrClass *c, int line, const MdTable *table) {
    if (ir_is_interface(c)) cerr(C, line, NULL, NULL, "interfaces have no fields; use methods");
    const MdRow *head = &table->rows[0];
    int ni = -1, ti = -1, di = -1, ri = -1;
    for (size_t i = 0; i < head->count; ++i) {
        const char *h = md_lowercase(C->A, head->cells[i]);
        if (strcmp(h, "type") == 0 && ti < 0) ti = (int)i;
        if (strcmp(h, "default") == 0 && di < 0) di = (int)i;
        if (strcmp(h, "rule") == 0 && ri < 0) ri = (int)i;
    }
    const char *names[] = {"field", "name", "column"};
    for (size_t k = 0; k < 3 && ni < 0; ++k)
        for (size_t i = 0; i < head->count; ++i)
            if (strcmp(md_lowercase(C->A, head->cells[i]), names[k]) == 0) {
                ni = (int)i;
                break;
            }
    if (ti < 0 || ni < 0)
        cerr(C, line, "| field | type | default | rule |", NULL, "a field table needs `field` and `type` columns");
    for (size_t k = 1; k < table->row_count; ++k) {
        const MdRow *row = &table->rows[k];
        int ln = line + (int)k + 1;
        const char *cell_n = (size_t)ni < row->count ? row->cells[ni] : "";
        const char *cell_t = (size_t)ti < row->count ? row->cells[ti] : "";
        const char *name = md_strip_chars(C->A, cell_n, "` ");
        if (!fullmatch_ident(name, 1)) cerr_token(C, ln, NULL, name, "field `%s` must be a lowercase name", name);
        for (size_t i = 0; i < c->fields.count; ++i)
            if (strcmp(c->fields.items[i]->name, name) == 0)
                cerr_token(C, ln, NULL, name, "field `%s` is listed twice", name);
        IrField *f = md_alloc(C->A, sizeof *f);
        memset(f, 0, sizeof *f);
        f->name = name;
        f->type = type_of_src(C, cell_t, ln, &c->tparams);
        f->line = ln;
        if (ir_is_record(c) && ir_has_func(f->type))
            cerr_token(C, ln, "use a `## Class:`", name,
                       "records can't hold functions (`%s`): records are compared and printed by value", name);
        const char *cell_d = di >= 0 && (size_t)di < row->count ? row->cells[di] : "";
        if (di >= 0 && *md_strip(C->A, cell_d)) {
            PySyntaxError e = {0};
            const PyNode *d = py_parse_expression(C->A, md_strip(C->A, cell_d), &e);
            if (!d) cerr_token(C, ln, NULL, md_strip(C->A, cell_d), "default `%s` is not an expression", cell_d);
            f->default_src = d;
        }
        const char *cell_r = ri >= 0 && (size_t)ri < row->count ? row->cells[ri] : "";
        if (ri >= 0 && *md_strip(C->A, cell_r)) field_rule(C, f, cell_r, ln);
        md_vec_push(&c->fields, f);
    }
}

static bool is_decorator(const char *d, const char *a, const char *b) { return strcmp(d, a) == 0 || strcmp(d, b) == 0; }

static IrFunc *func_decl(Checker *C, const PyNode *node, int first, IrClass *c, const char *native) {
    int ln = first + node->lineno - 1;
    const PyList *decos = &node->u.FunctionDef.decorator_list;
    bool static_ = false, abstract = false;
    for (size_t i = 0; i < decos->count; ++i) {
        const PyNode *d = decos->items[i];
        const char *name = d->kind == PY_Name ? d->u.Name.id : unparse(C, d);
        if (is_decorator(name, "staticmethod", "static")) static_ = true;
        else if (is_decorator(name, "abstract", "abstractmethod")) abstract = true;
        else cerr(C, ln, "decorators: @static, @abstract", NULL, "unknown decorator `@%s`", name);
    }
    if (!c && (static_ || abstract)) cerr(C, ln, NULL, NULL, "@static and @abstract are for methods");
    IrStrs tparams = {0};
    const PyList *tps = &node->u.FunctionDef.type_params;
    for (size_t i = 0; i < tps->count; ++i) md_vec_push(&tparams, tps->items[i]->u.TypeVar.name);
    IrStrs all_tp = {0};
    if (c)
        for (size_t i = 0; i < c->tparams.count; ++i) md_vec_push(&all_tp, c->tparams.items[i]);
    for (size_t i = 0; i < tparams.count; ++i) md_vec_push(&all_tp, tparams.items[i]);
    const PyNode *args = node->u.FunctionDef.args;
    if (args->u.arguments.vararg || args->u.arguments.kwarg || args->u.arguments.kwonlyargs.count ||
        args->u.arguments.posonlyargs.count)
        cerr(C, ln, "pass a list for a variable number of values", NULL,
             "parameters are `name: type` or `name: type = default` (no *args, **kwargs, `*` or `/`)");
    const PyList *params = &args->u.arguments.args;
    const PyList *defaults = &args->u.arguments.defaults;
    size_t first_default = params->count - defaults->count;
    size_t start = 0;
    if (c && !static_) {
        if (!params->count || strcmp(params->items[0]->u.arg.arg, "self") != 0)
            cerr(C, ln, NULL, NULL, "method `%s` needs `self` as its first parameter (or @static)",
                 node->u.FunctionDef.name);
        start = 1;
    }
    IrFunc *f = md_alloc(C->A, sizeof *f);
    memset(f, 0, sizeof *f);
    for (size_t i = start; i < params->count; ++i) {
        const PyNode *a = params->items[i];
        const char *name = a->u.arg.arg;
        int pl = first + a->lineno - 1;
        const PyNode *ann = a->u.arg.annotation;
        if (!ann) cerr_token(C, pl, NULL, name, "parameter `%s` needs a type: `%s: int`", name, name);
        bool mut = ann->kind == PY_Subscript && ann->u.Subscript.value->kind == PY_Name &&
                   strcmp(ann->u.Subscript.value->u.Name.id, "Mut") == 0;
        const PyNode *t_node = mut ? ann->u.Subscript.slice : ann;
        const IrType *t = type_of(C, t_node, pl, &all_tp);
        if (mut && !ir_is_collection(t))
            cerr(C, pl, "objects of a class can always be changed through their methods", NULL,
                 "`Mut[...]` is for lists and dicts; `%s` is %s", name, t->text);
        /* defaults = dict(zip(names of the last len(defaults) params, defaults)) */
        const PyNode *d = NULL;
        for (size_t j = first_default; j < params->count; ++j)
            if (strcmp(params->items[j]->u.arg.arg, name) == 0) d = defaults->items[j - first_default];
        if (d && mut)
            cerr_token(C, pl, "the caller must pass the list or dict to change", name, "`%s` is Mut[...] and can't have a default",
                       name);
        IrParam *p = md_alloc(C->A, sizeof *p);
        memset(p, 0, sizeof *p);
        p->name = name;
        p->type = t;
        p->mut = mut;
        p->line = pl;
        p->default_src = d;
        p->default_first = first;
        md_vec_push(&f->params, p);
    }
    const IrType *ret = node->u.FunctionDef.returns ? type_of(C, node->u.FunctionDef.returns, ln, &all_tp) : T_NONE;
    const PyList *body = &node->u.FunctionDef.body;
    PyList *rest = md_alloc(C->A, sizeof *rest);
    *rest = *body;
    const char *doc = "";
    if (body->count && body->items[0]->kind == PY_Expr && body->items[0]->u.Expr.value->kind == PY_Constant &&
        body->items[0]->u.Expr.value->u.Constant.kind == PY_C_STR) {
        doc = md_strip(C->A, body->items[0]->u.Expr.value->u.Constant.text);
        rest->items = body->items + 1;
        rest->count = body->count - 1;
    }
    bool is_stub = (rest->count == 1 && rest->items[0]->kind == PY_Expr &&
                    rest->items[0]->u.Expr.value->kind == PY_Constant &&
                    rest->items[0]->u.Expr.value->u.Constant.kind == PY_C_ELLIPSIS) ||
                   (!rest->count && *doc);
    const char *fname = node->u.FunctionDef.name;
    if (abstract && !is_stub) cerr(C, ln, NULL, NULL, "@abstract method `%s` must not have a body (write `...`)", fname);
    if (!c && is_stub && !native) 
        cerr(C, ln, C->prog->hierarchical ? fmt(C, "add numbered steps, `Defined by ...` or an equation `$$%s(...) = ...$$`", fname) : NULL,
             NULL, "function `%s` has no body", fname);
    if (native && !is_stub)
        cerr(C, ln,
             fmt(C, "write `def %s(...) -> ...: ...` in the algodown block, and the body in a ```python (```rust, ...) "
                    "block of this section", fname),
             NULL, "native function `%s` is declared here and implemented in the target language", fname);
    static const char *const SPECIAL[] = {"__add__", "__sub__", "__mul__", "__truediv__", "__lt__", "__le__",
                                          "__gt__", "__ge__", "__eq__", "__str__", "__post_init__"};
    if (strncmp(fname, "__", 2) == 0) {
        bool ok = false;
        for (size_t i = 0; i < sizeof SPECIAL / sizeof *SPECIAL; ++i) ok = ok || strcmp(fname, SPECIAL[i]) == 0;
        if (!ok)
            cerr(C, ln,
                 "special methods: __str__, __eq__, __lt__, __le__, __gt__, __ge__, __add__, __sub__, __mul__, "
                 "__truediv__, __post_init__",
                 NULL, "`%s` is not a supported special method", fname);
    }
    f->name = fname;
    f->ret = ret;
    f->tparams = tparams;
    f->abstract = is_stub;
    f->line = ln;
    f->owner = c ? c->name : NULL;
    f->static_ = static_;
    f->doc = doc;
    f->src = node;
    f->src_body = rest;
    f->src_first = first;
    tensor_signature(C, f);
    if (strcmp(fname, "__str__") == 0 && (f->params.count || !ir_teq(ret, T_STR)))
        cerr(C, ln, NULL, NULL, "`__str__(self) -> str` takes no parameters");
    if (strcmp(fname, "__eq__") == 0 && (f->params.count != 1 || !ir_teq(ret, T_BOOL)))
        cerr(C, ln, NULL, NULL, "`__eq__(self, other: T) -> bool`");
    return f;
}

static bool is_builtin_name(const char *name);

static void function_sigs(Checker *C, MdCoreSection *sec) {
    for (size_t k = 0; k < sec->code.count; ++k) {
        int first = (int)sec->code.items[k].line;
        PyNode *tree = parse_code(C, sec->code.items[k].source, first);
        for (size_t i = 0; i < tree->u.Module.body.count; ++i) {
            const PyNode *node = tree->u.Module.body.items[i];
            int ln = first + node->lineno - 1;
            if (node->kind != PY_FunctionDef)
                cerr(C, ln, "put statements in `## Main`", NULL, "only function definitions (`def`) go in a Functions block");
            IrFunc *f = func_decl(C, node, first, NULL, NULL);
            f->host_only = is_kind(sec, "host functions");
            if (md_map_has(&C->m->funcs, f->name) || is_builtin_name(f->name))
                cerr_token(C, ln, NULL, f->name, "function `%s` is defined twice (or is a built-in)", f->name);
            md_map_set(&C->m->funcs, f->name, f);
        }
    }
    if (is_kind(sec, "function")) {
        Header h;
        /* A header that doesn't read was reported when the section was declared. */
        if (!header_match(C, sec->header, &h)) return;
        if (!md_map_has(&C->m->funcs, h.name))
            cerr(C, (int)sec->line, NULL, NULL, "`## Function: %s` needs an ```algodown block with `def %s(...)`", h.name,
                 h.name);
    }
}

static bool native_type(const IrType *t) {
    switch (t->kind) {
    case TY_FUNC: case TY_VAR: return false;
    case TY_LIST: case TY_SET: case TY_OPT: return native_type(t->elem);
    case TY_DICT: return native_type(t->elem) && native_type(t->value);
    case TY_NAMED:
        for (size_t i = 0; i < t->nargs; ++i)
            if (!native_type(t->args[i])) return false;
        return true;
    default: return true;
    }
}

static IrLineTexts *line_texts(Checker *C, MdMap *map, const char *target) {
    IrLineTexts *v = md_map_get(map, target);
    if (!v) {
        v = md_alloc(C->A, sizeof *v);
        memset(v, 0, sizeof *v);
        md_map_set(map, target, v);
    }
    return v;
}

static void native_sigs(Checker *C, MdCoreSection *sec) {
    Header h;
    /* A header that doesn't read, or a name that isn't plain, was reported when the section was declared. */
    if (!header_match(C, sec->header, &h)) return;
    IrNative *nd = md_map_get(&C->m->natives, h.name);
    if (!nd) return;
    for (size_t k = 0; k < sec->code.count; ++k) {
        int first = (int)sec->code.items[k].line;
        PyNode *tree = parse_code(C, sec->code.items[k].source, first);
        for (size_t i = 0; i < tree->u.Module.body.count; ++i) {
            const PyNode *node = tree->u.Module.body.items[i];
            int ln = first + node->lineno - 1;
            if (node->kind != PY_FunctionDef)
                cerr(C, ln, "the implementation goes in a ```python (```rust, ...) block of this section", NULL,
                     "a Native section declares functions: `def name(x: int) -> str: ...`");
            IrFunc *f = func_decl(C, node, first, NULL, nd->name);
            if (md_map_has(&C->m->funcs, f->name) || is_builtin_name(f->name))
                cerr_token(C, ln, NULL, f->name, "function `%s` is defined twice (or is a built-in)", f->name);
            if (f->tparams.count)
                cerr(C, ln, "declare one native function per element type", NULL, "native function `%s` can't be generic",
                     f->name);
            for (size_t j = 0; j < f->params.count; ++j) {
                IrParam *p = f->params.items[j];
                if (p->mut)
                    cerr(C, p->line, "return the new list instead", NULL, "native function `%s`: `%s` can't be Mut[...]",
                         f->name, p->name);
                if (p->default_src)
                    cerr(C, p->line, NULL, NULL, "native function `%s`: `%s` can't have a default", f->name, p->name);
            }
            for (size_t j = 0; j <= f->params.count; ++j) {
                const IrType *t = j < f->params.count ? f->params.items[j]->type : f->ret;
                int lt = j < f->params.count ? f->params.items[j]->line : ln;
                if (!native_type(t))
                    cerr(C, lt, "call the function in the spec and pass its result", NULL,
                         "native function `%s` uses %s; native functions can't take or return function values", f->name,
                         t->text);
            }
            f->native = nd->name;
            md_map_set(&C->m->funcs, f->name, f);
            md_vec_push(&nd->funcs, f->name);
        }
    }
    if (!nd->funcs.count)
        cerr(C, (int)sec->line, "add an ```algodown block with e.g. `def checksum(text: str) -> int: ...`", NULL,
             "Native: %s declares no functions", nd->name);
    for (size_t i = 0; i < sec->native.count; ++i) {
        IrLineText lt = {(int)sec->native.items[i].line, sec->native.items[i].source};
        md_vec_push(line_texts(C, &nd->code, sec->native.items[i].target), lt);
    }
    for (size_t i = 0; i < sec->items.count; ++i) {
        const char *text = md_strip(C->A, sec->items.items[i].text);
        int ln = (int)sec->items.items[i].line;
        /* (\w[\w+#]*)\s*(?:file)?\s*:\s*`([^`]+)` */
        const char *p = text;
        const char *lang_start = p;
        bool ok = md_word(*p);
        if (ok) {
            ++p;
            while (md_word(*p) || *p == '+' || *p == '#') ++p;
        }
        const char *lang = md_strndup(C->A, lang_start, (size_t)(p - lang_start));
        const char *path = NULL;
        if (ok) {
            const char *q = skip_space(p);
            if (strncmp(q, "file", 4) == 0) {
                const char *r = skip_space(q + 4);
                if (*r == ':') q = r;
            }
            q = skip_space(q);
            if (*q == ':') {
                q = skip_space(q + 1);
                if (*q == '`') {
                    const char *close = strchr(q + 1, '`');
                    if (close && close > q + 1 && close[1] == 0) path = md_strndup(C->A, q + 1, (size_t)(close - q - 1));
                }
            }
        }
        const char *tag = ok && path ? md_native_tag(md_lowercase(C->A, lang)) : NULL;
        if (!tag)
            cerr(C, ln, "link a file with `- python: `legacy/pricing.py`` (the language, then the path)", NULL,
                 "don't understand `%s` in Native: %s", sec->items.items[i].text, nd->name);
        path = md_strip(C->A, path);
        bool bad = path[0] == '/' || (isalpha((unsigned char)path[0]) && path[1] == ':' && (path[2] == '\\' || path[2] == '/'));
        const char *start = path;
        for (const char *q = path;; ++q) {
            if (*q == '/' || *q == '\\' || !*q) {
                if (q - start == 2 && start[0] == '.' && start[1] == '.') bad = true;
                if (!*q) break;
                start = q + 1;
            }
        }
        if (bad)
            cerr(C, ln, "copy the file into the spec's folder", NULL, "`%s`: native files are paths inside the spec's folder",
                 path);
        char *norm = md_strdup(C->A, path);
        for (char *q = norm; *q; ++q)
            if (*q == '\\') *q = '/';
        IrLineText lt = {ln, norm};
        md_vec_push(line_texts(C, &nd->files, tag), lt);
    }
    if (!nd->code.live && !nd->files.live) {
        MdBuf b = {0};
        for (size_t i = 0; i < nd->funcs.count; ++i) md_buf_printf(&b, "%s`%s`", i ? ", " : "", nd->funcs.items[i]);
        const char *names = md_buf_take(&b, C->A);
        md_buf_free(&b);
        cerr(C, (int)sec->line,
             fmt(C, "add a ```python block (or ```rust, ```cpp, ...) defining %s, or link a file: `- python: `path.py``",
                 names),
             NULL, "Native: %s has no implementation", nd->name);
    }
}

static void constants(Checker *C, MdCoreSection *sec) {
    for (size_t i = 0; i < sec->items.count; ++i) {
        const char *text = sec->items.items[i].text;
        int ln = (int)sec->items.items[i].line;
        PySyntaxError e = {0};
        PyNode *tree = py_parse(C->A, md_strip_chars(C->A, text, "` "), &e);
        const PyNode *node = tree && tree->u.Module.body.count ? tree->u.Module.body.items[0] : NULL;
        if (!node || node->kind != PY_AnnAssign || node->u.AnnAssign.target->kind != PY_Name || !node->u.AnnAssign.value)
            cerr(C, ln, "e.g. - PI: float = 3.14159", NULL, "constant `%s`: write `NAME: type = value`", text);
        const char *name = node->u.AnnAssign.target->u.Name.id;
        bool upper = name[0] >= 'A' && name[0] <= 'Z';
        for (const char *p = name; *p && upper; ++p)
            upper = (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_';
        if (!upper) cerr_token(C, ln, NULL, name, "constants are UPPER_CASE: `%s`", name);
        if (C->prog->hierarchical) {   /* in 0.1 documents the last constant counts */
            const IrConst *same = md_map_get(&C->m->consts, name);
            const IrClass *cls = ir_class(C->m, name);
            const IrEnum *en = md_map_get(&C->m->enums, name);
            if (same) cerr_token(C, ln, NULL, name, "constant `%s` is defined twice (first on line %d)", name, same->line);
            if (cls || en)
                cerr_token(C, ln, "give one of them another name", name, "`%s` is already the name of %s on line %d", name,
                           cls ? "a class" : "an enum", cls ? cls->line : en->line);
        }
        IrStrs none = {0};
        const IrType *t = type_of(C, node->u.AnnAssign.annotation, ln, &none);
        C->code_col = -1;
        C->fn = NULL;
        IrNode *v = coerce(C, expr_at(C, node->u.AnnAssign.value, scope_new(C, NULL, false), t, ln - 1), t, ln, NULL);
        if (!is_const_expr(v))
            cerr(C, ln, NULL, NULL, "constant `%s` must be a literal or built from other constants", name);
        IrConst *c = md_alloc(C->A, sizeof *c);
        c->name = name;
        c->type = t;
        c->value = v;
        c->line = ln;
        md_map_set(&C->m->consts, name, c);
    }
}

/* ------------------------------------------------------------------------------------------------ class rules */

static IrFunc *inherited_method(Checker *C, IrClass *c, const char *name) {
    IrStrs anc = {0};
    ir_ancestors(C->m, c->name, &anc);
    IrFunc *found = NULL;
    for (size_t i = 0; i < anc.count && !found; ++i) {
        IrClass *a = ir_class(C->m, anc.items[i]);
        if (a && ir_method(a, name)) found = ir_method(a, name);
    }
    md_vec_free(&anc);
    return found;
}

static int strcmp_ptr(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void unimplemented(Checker *C, IrClass *c, IrStrs *out) {
    MdMap needed = {0};
    IrStrs chain = {0};
    md_vec_push(&chain, c->name);
    ir_ancestors(C->m, c->name, &chain);
    for (size_t i = chain.count; i-- > 0;) {
        IrClass *a = ir_class(C->m, chain.items[i]);
        if (!a) continue;
        md_map_each(&a->methods, e) {
            IrFunc *f = e->value;
            if (f->abstract && !md_map_has(&needed, f->name)) md_map_set(&needed, f->name, (void *)a->name);
        }
    }
    MdMap have = {0};
    for (IrClass *cur = c; cur; cur = cur->base ? ir_class(C->m, cur->base->name) : NULL)
        md_map_each(&cur->methods, e) if (!((IrFunc *)e->value)->abstract) set_add(&have, e->key);
    md_map_each(&needed, e) if (!set_has(&have, e->key)) md_vec_push(out, e->key);
    if (out->count) qsort(out->items, out->count, sizeof *out->items, strcmp_ptr);
    md_map_free(&needed);
    md_map_free(&have);
    md_vec_free(&chain);
}

static const char *default_key(Checker *C, const IrParam *p) {
    if (p->default_src) return unparse(C, p->default_src);
    return NULL;
}

static bool same_param_types(const IrFunc *a, const IrFunc *b) {
    if (a->params.count != b->params.count) return false;
    for (size_t i = 0; i < a->params.count; ++i)
        if (!ir_teq(a->params.items[i]->type, b->params.items[i]->type)) return false;
    return true;
}

static bool same_defaults(Checker *C, const IrFunc *a, const IrFunc *b) {
    if (a->params.count != b->params.count) return false;
    for (size_t i = 0; i < a->params.count; ++i) {
        const char *x = default_key(C, a->params.items[i]), *y = default_key(C, b->params.items[i]);
        if ((x == NULL) != (y == NULL) || (x && strcmp(x, y) != 0)) return false;
    }
    return true;
}

static void class_rules(Checker *C) {
    IrModule *m = C->m;
    md_map_each(&m->classes, e) {
        IrClass *c = e->value;
        if (c->base) {
            IrClass *b = ir_class(m, c->base->name);
            if (ir_is_record(c)) {
                cerr_add(C, c->line, NULL, "records can't extend other types; Record: %s can `implement` interfaces", c->name);
            } else if (!b || strcmp(b->kind, "class") != 0) {
                cerr_add(C, c->line, NULL, "%s can only extend a class; `%s` is %s", c->name, c->base->text,
                         b && ir_is_interface(b) ? "an interface (use implements)" : "not a class");
            } else {
                md_vec_push(&b->subclasses, c->name);
            }
        }
        for (size_t i = 0; i < c->interfaces.count; ++i) {
            IrClass *d = ir_class(m, c->interfaces.items[i]->name);
            if (!d || !ir_is_interface(d))
                cerr_add_token(C, c->line, NULL, c->interfaces.items[i]->name,
                               fmt(C, "`%s` is not an interface", c->interfaces.items[i]->text));
        }
        MdMap seen = {0};
        set_add(&seen, c->name);
        IrClass *cur = c;
        while (cur->base && ir_class(m, cur->base->name)) {
            if (set_has(&seen, cur->base->name)) {
                cerr_add(C, c->line, NULL, "%s inherits from itself", c->name);
                cur->base = NULL;
                break;
            }
            set_add(&seen, cur->base->name);
            cur = ir_class(m, cur->base->name);
        }
        md_map_free(&seen);
    }
    md_map_each(&m->classes, e) {
        IrClass *c = e->value;
        MdMap names = {0};
        IrFields all = {0};
        if (!ir_is_interface(c)) {
            ir_all_fields(m, c->name, &all);
            for (size_t i = 0; i < all.count; ++i) set_add(&names, all.items[i]->name);
            if (names.live != all.count) cerr_add(C, c->line, NULL, "%s redefines a field of its base class", c->name);
        }
        md_map_each(&c->methods, me) {
            IrFunc *f = me->value;
            if (set_has(&names, f->name))
                cerr_add_token(C, f->line, NULL, f->name, fmt(C, "method `%s` has the same name as a field", f->name));
            IrFunc *inherited = inherited_method(C, c, f->name);
            bool has_sub = false;
            md_map_each(&m->classes, o) {
                IrClass *oc = o->value;
                if (oc->base && strcmp(oc->base->name, c->name) == 0) has_sub = true;
            }
            if (f->tparams.count && (inherited || ir_is_interface(c) || c->abstract || has_sub)) {
                const char *where = inherited ? "overrides a method" : ir_is_interface(c) ? "is in an interface"
                                    : c->abstract ? "is in an abstract class" : "is in a class with subclasses";
                MdBuf b = {0};
                for (size_t i = 0; i < f->tparams.count; ++i) md_buf_printf(&b, "%s%s", i ? ", " : "", f->tparams.items[i]);
                const char *tps = md_buf_take(&b, C->A);
                md_buf_free(&b);
                cerr_add_token(C, f->line,
                               fmt(C, "make it a function, `def %s[%s](x: %s, ...)`, or put the type parameter on the class "
                                      "(`%s[%s]`)", f->name, tps, c->name, c->name, f->tparams.items[0]),
                               f->name,
                               fmt(C, "generic method `%s.%s` %s: C++, Rust and Go can't call generic methods through a "
                                      "base type", c->name, f->name, where));
            }
            if (inherited) {
                f->overrides = true;
                if (f->static_ || inherited->static_) {
                    cerr_add(C, f->line, NULL, "static method `%s` can't override", f->name);
                } else if (same_param_types(f, inherited) && ir_teq(f->ret, inherited->ret) &&
                           !same_defaults(C, f, inherited)) {
                    MdBuf b = {0};
                    for (size_t i = 0; i < inherited->params.count; ++i) {
                        IrParam *p = inherited->params.items[i];
                        if (i) md_buf_put(&b, ", ");
                        if (p->default_src) md_buf_printf(&b, "%s = %s", p->name, unparse(C, p->default_src));
                        else md_buf_put(&b, p->name);
                    }
                    const char *list = md_buf_take(&b, C->A);
                    md_buf_free(&b);
                    cerr_add(C, f->line,
                             fmt(C, "a call's defaults come from the declared type, so overrides can't change them: %s", list),
                             "`%s.%s` must have the same default values as `%s.%s`", c->name, f->name, inherited->owner,
                             f->name);
                } else if (!same_param_types(f, inherited) || !ir_teq(f->ret, inherited->ret)) {
                    MdBuf b = {0};
                    for (size_t i = 0; i < inherited->params.count; ++i)
                        md_buf_printf(&b, "%s%s", i ? ", " : "", inherited->params.items[i]->type->text);
                    const char *list = md_buf_take(&b, C->A);
                    md_buf_free(&b);
                    cerr_add(C, f->line, fmt(C, "expected (%s) -> %s", list, inherited->ret->text),
                             "`%s.%s` must have the same parameters and return type as `%s.%s`", c->name, f->name,
                             inherited->owner, f->name);
                }
            }
        }
        if (strcmp(c->kind, "class") == 0 && !c->abstract) {
            IrStrs missing = {0};
            unimplemented(C, c, &missing);
            if (missing.count) {
                MdBuf b = {0};
                for (size_t i = 0; i < missing.count; ++i) md_buf_printf(&b, "%s`%s`", i ? ", " : "", missing.items[i]);
                const char *list = md_buf_take(&b, C->A);
                md_buf_free(&b);
                cerr_add(C, c->line, fmt(C, "add the method(s), or make it `## Abstract class: %s`", c->name),
                         "%s doesn't implement %s", c->name, list);
            }
        }
        if (ir_is_record(c)) {
            IrStrs missing = {0};
            unimplemented(C, c, &missing);
            if (missing.count) {
                MdBuf b = {0};
                for (size_t i = 0; i < missing.count; ++i) md_buf_printf(&b, "%s%s", i ? ", " : "", missing.items[i]);
                const char *list = md_buf_take(&b, C->A);
                md_buf_free(&b);
                cerr_add(C, c->line, NULL, "%s doesn't implement %s", c->name, list);
            }
            md_map_each(&c->methods, me) if (((IrFunc *)me->value)->abstract)
                cerr_add(C, ((IrFunc *)me->value)->line, NULL, "record methods need a body");
        }
        md_map_free(&names);
        md_vec_free(&all);
    }
}

/* A function can't share its name with a constant, class or enum (0.1 documents: most targets fail to build). */
static void one_meaning(Checker *C, IrFunc *f) {
    if (f->owner) return;
    const IrConst *c = md_map_get(&C->m->consts, f->name);
    const IrClass *cls = ir_class(C->m, f->name);
    const IrEnum *en = md_map_get(&C->m->enums, f->name);
    if (!c && !cls && !en) return;
    cerr_token(C, f->line, "give one of them another name", f->name, "`%s` is already the name of %s on line %d", f->name,
               c ? "a constant" : cls ? "a class" : "an enum", c ? c->line : cls ? cls->line : en->line);
}

static void param_defaults(Checker *C, IrFunc *f) {
    C->fn = NULL;
    C->cls = NULL;
    C->code_col = -1;
    for (size_t i = 0; i < f->params.count; ++i) {
        IrParam *p = f->params.items[i];
        if (!p->default_src || p->default_) continue;
        const PyNode *node = p->default_src;
        IrNode *v = expr_at(C, node, scope_new(C, NULL, false), p->type, p->default_first - 1);
        if (ir_is_collection(v->ty) || !is_const_expr(v))
            cerr_token(C, p->line,
                       ir_is_collection(v->ty)
                           ? fmt(C, "for a list, dict or set, write `%s: %s | None = None` and create it inside", p->name,
                                 p->type->text)
                           : NULL,
                       p->name, "the default of `%s` must be a literal, a constant or an enum member", p->name);
        IrStrs tps = {0};
        for (size_t j = 0; j < f->tparams.count; ++j) md_vec_push(&tps, f->tparams.items[j]);
        IrClass *owner = ir_class(C->m, f->owner);
        if (owner)
            for (size_t j = 0; j < owner->tparams.count; ++j) md_vec_push(&tps, owner->tparams.items[j]);
        if (free_in(p->type, &tps) && !(v->k == IR_CONST && v->cv == CV_NONE))
            cerr_token(C, p->line, NULL, p->name, "`%s` has a generic type; its only possible default is None", p->name);
        p->default_ = coerce(C, v, p->type, p->line, node);
    }
}

static void field_defaults(Checker *C, IrClass *c) {
    C->fn = NULL;
    C->cls = c;
    C->code_col = -1;
    for (size_t i = 0; i < c->fields.count; ++i) {
        IrField *f = c->fields.items[i];
        if (!f->default_src || f->default_) continue;
        IrNode *v = expr_at(C, f->default_src, scope_new(C, NULL, false), f->type, f->line - 1);
        if (ir_is_collection(v->ty) && is_place(v))
            cerr(C, f->line, NULL, NULL, "a default can't share a constant list; write the literal");
        f->default_ = coerce(C, v, f->type, f->line, f->default_src);
        IrKind k = f->default_->k;
        if (!is_const_expr(f->default_) && k != IR_LISTLIT && k != IR_DICTLIT && k != IR_SETLIT)
            cerr(C, f->line, NULL, NULL, "the default of `%s` must be a literal or a constant", f->name);
    }
}

/* ------------------------------------------------------------------------------------------------ analyses */

static const char *root_key(Checker *C, IrClass *c, const char *name) {
    const char *root = fmt(C, "%s.%s", c->name, name);
    IrStrs anc = {0};
    ir_ancestors(C->m, c->name, &anc);
    for (size_t i = 0; i < anc.count; ++i) {
        IrClass *a = ir_class(C->m, anc.items[i]);
        if (a && ir_method(a, name)) root = fmt(C, "%s.%s", a->name, name);
    }
    md_vec_free(&anc);
    return root;
}

static void override_groups(Checker *C, MapVec *out) {
    MdMap groups = {0};
    md_map_each(&C->m->classes, e) {
        IrClass *c = e->value;
        md_map_each(&c->methods, me) {
            IrFunc *f = me->value;
            const char *root = root_key(C, c, f->name);
            MdMap *g = md_map_get(&groups, root);
            if (!g) {
                g = md_alloc(C->A, sizeof *g);
                memset(g, 0, sizeof *g);
                md_map_set(&groups, root, g);
            }
            set_add(g, func_key(C, f));
        }
    }
    md_map_each(&groups, e) if (((MdMap *)e->value)->live > 1) md_vec_push(out, e->value);
    md_map_free(&groups);
}

static IrFunc *by_key(Checker *C, const char *k) {
    const char *dot = strchr(k, '.');
    if (dot) {
        IrClass *c = ir_class(C->m, md_strndup(C->A, k, (size_t)(dot - k)));
        return c ? ir_method(c, dot + 1) : NULL;
    }
    return md_map_get(&C->m->funcs, k);
}

static void analyse(Checker *C) {
    IrModule *m = C->m;
    MdMap fails = {0};
    md_map_each(&C->raises, e) set_add(&fails, e->key);
    MapVec groups = {0};
    override_groups(C, &groups);
    bool changed = true;
    while (changed) {
        changed = false;
        md_map_each(&C->calls, e) {
            if (set_has(&fails, e->key)) continue;
            md_map_each((MdMap *)e->value, callee) {
                if (set_has(&fails, callee->key)) {
                    set_add(&fails, e->key);
                    changed = true;
                    break;
                }
            }
        }
        for (size_t i = 0; i < groups.count; ++i) {
            bool any = false, all = true;
            md_map_each(groups.items[i], k) {
                bool f = set_has(&fails, k->key);
                any = any || f;
                all = all && f;
            }
            if (any && !all) {
                md_map_each(groups.items[i], k) set_add(&fails, k->key);
                changed = true;
            }
        }
    }
    md_map_each(&m->classes, e) {
        IrClass *c = e->value;
        c->ctor_fails = set_has(&fails, fmt(C, "%s.__init__", c->name));
        md_map_each(&c->methods, me) {
            IrFunc *f = me->value;
            f->fails = set_has(&fails, func_key(C, f));
        }
        if (c->post_init) c->post_init->fails = set_has(&fails, func_key(C, c->post_init));
    }
    md_map_each(&m->funcs, e) {
        IrFunc *f = e->value;
        f->fails = set_has(&fails, f->name);
    }
    m->main_fails = set_has(&fails, "main");
    for (size_t i = 0; i < C->lambda_keys.count; ++i) {
        const char *key = C->lambda_keys.items[i].key;
        if (!set_has(&fails, key)) continue;
        const char *bad = "a function";
        MdMap *callees = md_map_get(&C->calls, key);
        if (callees) {
            md_map_each(callees, c) if (set_has(&fails, c->key)) {
                bad = c->key;
                break;
            }
        }
        /* bad.replace('.__init__', '') */
        const char *init = strstr(bad, ".__init__");
        if (init) bad = fmt(C, "%.*s%s", (int)(init - bad), bad, init + 9);
        cerr_add(C, C->lambda_keys.items[i].line,
                 "function values must not raise; check the input before the call, or call it outside the lambda",
                 "a lambda can't call `%s`, which can raise an error", bad);
    }
    for (size_t i = 0; i < C->func_refs.count; ++i)
        if (set_has(&fails, C->func_refs.items[i].key))
            cerr_add(C, C->func_refs.items[i].line, "function values must not raise; catch the error inside it",
                     "`%s` can raise an error, so it can't be used as a value", C->func_refs.items[i].key);
    /* self mutation propagates through calls on self and across overrides */
    changed = true;
    while (changed) {
        changed = false;
        md_map_each(&m->classes, e) {
            IrClass *c = e->value;
            md_map_each(&c->methods, me) {
                IrFunc *f = me->value;
                if (f->mutates_self) continue;
                md_map_each(&f->self_calls, sc) {
                    const char *name = strchr(sc->key, '.') + 1;
                    IrFunc *found = NULL;
                    if (ir_find_method(m, c->name, name, NULL, &found) && found->mutates_self) {
                        f->mutates_self = true;
                        changed = true;
                    }
                }
            }
        }
        for (size_t i = 0; i < groups.count; ++i) {
            bool any = false, all = true;
            md_map_each(groups.items[i], k) {
                IrFunc *x = by_key(C, k->key);
                if (!x) continue;
                any = any || x->mutates_self;
                all = all && x->mutates_self;
            }
            if (any && !all) {
                md_map_each(groups.items[i], k) {
                    IrFunc *x = by_key(C, k->key);
                    if (x) x->mutates_self = true;
                }
                changed = true;
            }
        }
    }
    /* annotate call sites */
    IrList nodes = {0};
    ir_walk_module(m, &nodes);
    for (size_t i = 0; i < nodes.count; ++i) {
        IrNode *n = nodes.items[i];
        IrFunc *found = NULL;
        switch (n->k) {
        case IR_CALL: n->fails = ((IrFunc *)md_map_get(&m->funcs, n->func))->fails; break;
        case IR_METHODCALL:
            if (ir_find_method(m, n->cls, n->method, NULL, &found)) {
                n->fails = found->fails;
                n->mutates = found->mutates_self;
            }
            break;
        case IR_NEW: n->fails = ir_class(m, n->cls)->ctor_fails; break;
        case IR_STATICCALL: n->fails = ir_method(ir_class(m, n->cls), n->method)->fails; break;
        case IR_SUPERCALL:
            if (ir_find_method(m, n->base, n->method, NULL, &found)) n->fails = found->fails;
            break;
        default: break;
        }
    }
    md_vec_free(&nodes);
    md_vec_free(&groups);
    md_map_free(&fails);
}

static void rename_entry_clashes(Checker *C) {
    const char *olds[] = {"main", "run"};
    for (size_t k = 0; k < 2; ++k) {
        const char *old = olds[k];
        IrFunc *f = md_map_get(&C->m->funcs, old);
        if (!f || f->native) continue;
        const char *new_ = fmt(C, "%s_", old);
        while (md_map_has(&C->m->funcs, new_)) new_ = fmt(C, "%s_", new_);
        f->name = new_;
        MdMap funcs = {0};
        md_map_each(&C->m->funcs, e) md_map_set(&funcs, strcmp(e->key, old) == 0 ? new_ : e->key, e->value);
        md_map_free(&C->m->funcs);
        C->m->funcs = funcs;
        IrList nodes = {0};
        ir_walk_module(C->m, &nodes);
        for (size_t i = 0; i < nodes.count; ++i) {
            IrNode *n = nodes.items[i];
            if (n->k == IR_CALL && strcmp(n->func, old) == 0) n->func = new_;
            else if (n->k == IR_LAMBDA && n->ref && strcmp(n->ref, old) == 0) n->ref = new_;
        }
        md_vec_free(&nodes);
    }
}

/* ------------------------------------------------------------------------------------------------ driver */

typedef void (*SectionStep)(Checker *, MdCoreSection *);

/* A test body's function. Its name is the section's header, given by the test runner. */
static void case_sig(Checker *C, MdCoreSection *sec) {
    if (md_map_has(&C->m->funcs, sec->header))
        cerr_token(C, (int)sec->line, "rename it", sec->header, "`%s` is a name of the test program", sec->header);
    IrFunc *f = md_alloc(C->A, sizeof *f);
    memset(f, 0, sizeof *f);
    f->name = sec->header;
    f->ret = T_NONE;
    f->line = (int)sec->line;
    f->doc = "";
    md_map_set(&C->m->funcs, f->name, f);
    md_map_set(&C->cases, f->name, sec);
}

static void case_body(Checker *C, MdCoreSection *sec) { check_case(C, md_map_get(&C->m->funcs, sec->header), sec); }

static void guarded_section(Checker *C, SectionStep step, MdCoreSection *sec) {
    MdTry frame;
    MD_TRY(C->errors, frame) {
        step(C, sec);
        md_try_end(C->errors, &frame);
    } else if (frame.error.kind != STOP_KIND) {
        md_errors_add(C->errors, frame.error);
    }
}

static void guarded_func(Checker *C, void (*step)(Checker *, IrFunc *), IrFunc *f) {
    MdTry frame;
    MD_TRY(C->errors, frame) {
        step(C, f);
        md_try_end(C->errors, &frame);
    } else if (frame.error.kind != STOP_KIND) {
        md_errors_add(C->errors, frame.error);
    }
}

static void guarded_class(Checker *C, void (*step)(Checker *, IrClass *), IrClass *c) {
    MdTry frame;
    MD_TRY(C->errors, frame) {
        step(C, c);
        md_try_end(C->errors, &frame);
    } else if (frame.error.kind != STOP_KIND) {
        md_errors_add(C->errors, frame.error);
    }
}

static void guarded_body(Checker *C, IrFunc *f, IrClass *c) {
    MdTry frame;
    MD_TRY(C->errors, frame) {
        check_body(C, f, c);
        md_try_end(C->errors, &frame);
    } else if (frame.error.kind != STOP_KIND) {
        md_errors_add(C->errors, frame.error);
    }
}

static void class_rules_step(Checker *C, MdCoreSection *sec) {
    (void)sec;
    class_rules(C);
}

static const char *const BUILTINS[] = {"print", "len", "str", "repr", "int", "float", "abs", "min", "max", "sum",
                                       "parallel_sum",
                                       "sorted", "copy", "range", "round", "set", "sqrt", "exp", "log", "log2", "log10",
                                       "sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "atan2",
                                       "floor", "ceil", "read_line", "arguments", "read_text", "write_text",
                                       "file_exists"};

static bool is_builtin_name(const char *name) {
    for (size_t i = 0; i < sizeof BUILTINS / sizeof *BUILTINS; ++i)
        if (strcmp(BUILTINS[i], name) == 0) return true;
    return false;
}

bool md_is_builtin(const char *name) { return is_builtin_name(name); }

static void run(Checker *C) {
    MdSpec *prog = C->prog;
    for (size_t i = 0; i < prog->core.count; ++i) guarded_section(C, declare, prog->core.items[i]);
    MD_VEC(MdCoreSection *) secs = {0};
    md_map_each(&C->sections, e) md_vec_push(&secs, e->value);
    for (size_t i = 0; i < secs.count; ++i) {
        MdCoreSection *sec = secs.items[i];
        if (!is_kind(sec, "functions") && !is_kind(sec, "host functions") && !is_kind(sec, "constants") && !is_kind(sec, "main") && !is_kind(sec, "native"))
            guarded_section(C, signatures, sec);
    }
    md_vec_free(&secs);
    for (size_t i = 0; i < prog->core.count; ++i) {
        MdCoreSection *sec = prog->core.items[i];
        if (is_kind(sec, "function") || is_kind(sec, "functions") || is_kind(sec, "host functions"))
            guarded_section(C, function_sigs, sec);
        else if (is_kind(sec, "native")) guarded_section(C, native_sigs, sec);
    }
    for (size_t i = 0; i < prog->core.count; ++i)
        if (is_kind(prog->core.items[i], "test")) guarded_section(C, case_sig, prog->core.items[i]);
    for (size_t i = 0; i < prog->core.count; ++i)
        if (is_kind(prog->core.items[i], "constants")) guarded_section(C, constants, prog->core.items[i]);
    guarded_section(C, class_rules_step, NULL);
    md_map_each(&C->m->classes, e) {
        IrClass *c = e->value;
        const char *key = fmt(C, "%s.__init__", c->name);
        MdMap *calls = calls_of(C, key);
        bool rule = false;
        for (size_t i = 0; i < c->fields.count; ++i) rule = rule || ir_field_has_rule(c->fields.items[i]);
        if (rule) set_add(&C->raises, key);
        if (c->post_init) set_add(calls, fmt(C, "%s.__post_init__", c->name));
        if (c->base) set_add(calls, fmt(C, "%s.__init__", c->base->name));
    }
    MD_VEC(IrClass *) classes = {0};
    md_map_each(&C->m->classes, e) md_vec_push(&classes, e->value);
    for (size_t i = 0; i < classes.count; ++i) guarded_class(C, field_defaults, classes.items[i]);
    MD_VEC(IrFunc *) all = {0};
    md_map_each(&C->m->funcs, e) md_vec_push(&all, e->value);
    md_map_each(&C->m->classes, e) md_map_each(&((IrClass *)e->value)->methods, me) md_vec_push(&all, me->value);
    for (size_t i = 0; i < all.count; ++i) guarded_func(C, param_defaults, all.items[i]);
    if (C->prog->hierarchical)
        for (size_t i = 0; i < all.count; ++i) guarded_func(C, one_meaning, all.items[i]);
    md_vec_free(&all);
    classes.count = 0;
    md_map_each(&C->m->classes, e) md_vec_push(&classes, e->value);
    for (size_t i = 0; i < classes.count; ++i) {
        IrClass *c = classes.items[i];
        if (c->is_tuple) continue;      /* compiler-made: its body is already IR */
        md_map_each(&c->methods, me) {
            IrFunc *f = me->value;
            if (!f->abstract) guarded_body(C, f, c);
        }
        if (c->post_init) guarded_body(C, c->post_init, c);
    }
    md_vec_free(&classes);
    md_map_each(&C->m->funcs, e) {
        IrFunc *f = e->value;
        if (md_map_has(&C->cases, e->key)) guarded_section(C, case_body, md_map_get(&C->cases, e->key));
        else if (!f->native) guarded_body(C, f, NULL);
    }
    for (size_t i = 0; i < prog->core.count; ++i)
        if (is_kind(prog->core.items[i], "main")) guarded_section(C, check_main, prog->core.items[i]);
    analyse(C);
    rename_entry_clashes(C);
}

/* _drop_unused_library: library functions nothing reaches. */
static void callees(IrNode *const *nodes, size_t count, MdMap *out) {
    IrList all = {0};
    ir_walk(nodes, count, &all);
    for (size_t i = 0; i < all.count; ++i) {
        IrNode *n = all.items[i];
        if (n->k == IR_CALL) set_add(out, n->func);
        else if (n->k == IR_LAMBDA && n->ref) set_add(out, n->ref);
    }
    md_vec_free(&all);
}

static void drop_unused_library(IrModule *m) {
    MdMap lib = {0};
    md_map_each(&m->funcs, e) if (((IrFunc *)e->value)->library) set_add(&lib, e->key);
    if (!lib.live) return;
    MdMap reached = {0};
    md_map_each(&m->classes, e) {
        IrClass *c = e->value;
        md_map_each(&c->methods, me) {
            IrFunc *f = me->value;
            callees(f->body.items, f->body.count, &reached);
        }
        if (c->post_init) callees(c->post_init->body.items, c->post_init->body.count, &reached);
    }
    md_map_each(&m->funcs, e) {
        IrFunc *f = e->value;
        if (!f->library) callees(f->body.items, f->body.count, &reached);
        for (size_t i = 0; i < f->params.count; ++i)
            if (f->params.items[i]->default_) callees(&f->params.items[i]->default_, 1, &reached);
    }
    callees(m->main.items, m->main.count, &reached);
    md_map_each(&m->consts, e) callees(&((IrConst *)e->value)->value, 1, &reached);
    IrStrs todo = {0};
    md_map_each(&reached, e) if (set_has(&lib, e->key)) md_vec_push(&todo, e->key);
    MdMap seen = {0};
    while (todo.count) {
        const char *n = todo.items[--todo.count];
        if (set_has(&seen, n)) continue;
        set_add(&seen, n);
        IrFunc *f = md_map_get(&m->funcs, n);
        MdMap more = {0};
        callees(f->body.items, f->body.count, &more);
        md_map_each(&more, e) if (set_has(&lib, e->key) && !set_has(&seen, e->key)) md_vec_push(&todo, e->key);
        md_map_free(&more);
    }
    md_map_each(&lib, e) if (!set_has(&seen, e->key)) md_map_remove(&m->funcs, e->key);
    md_map_free(&lib);
    md_map_free(&reached);
    md_map_free(&seen);
    md_vec_free(&todo);
}

#include "units.h"

IrModule *md_check_module(MdArena *arena, MdSpec *prog, MdErrors *errors) {
    if (!prog->core.count) return NULL;
    ir_types_init();
    MdTry frame;
    MD_TRY(errors, frame) {
        md_with_library(arena, prog, errors);
        md_try_end(errors, &frame);
    } else {
        if (!errors->collect) md_raise(errors, frame.error);
        md_errors_add(errors, frame.error);
    }
    Checker *C = md_alloc(arena, sizeof *C);
    memset(C, 0, sizeof *C);
    C->A = arena;
    C->errors = errors;
    C->prog = prog;
    C->code_col = -1;
    IrModule *m = md_alloc(arena, sizeof *m);
    memset(m, 0, sizeof *m);
    m->name = prog->project;
    m->doc = "";
    C->m = m;
    for (size_t i = 0; i < prog->core.count; ++i) {
        MdCoreSection *sec = prog->core.items[i];
        if (sec->english) {
            /* A 0.2 function's code starts at its own heading. 0.1 output stays as it was. */
            md_vec_push(&C->english, sec->english_first - (prog->hierarchical && sec->english_first > 1));
            md_vec_push(&C->english, sec->english_past);
        }
    }
    run(C);
    for (size_t i = 0; i < prog->core.count; ++i) {
        MdCoreSection *sec = prog->core.items[i];
        md_map_each(&sec->library, e) {
            IrFunc *f = md_map_get(&m->funcs, e->key);
            if (f) f->library = e->value;
        }
    }
    if (prog->tensor_line && !errors->items.count) md_lower_tensors(C);
    drop_unused_library(m);
    if (prog->hierarchical && !errors->items.count) check_units(arena,prog,m,errors);
    return m;
}

/* Keep the precise elementary implementations intact: their split products depend on
 * separate roundings. Only contract simple binary64 operands in application code. */
static bool simple_number(const IrNode *x) {
    return ir_teq(x->ty, T_FLOAT) && (x->k == IR_NAME || x->k == IR_CONST);
}

static void contract_products(const IrList *body) {
    IrList nodes = {0};
    ir_walk(body->items, body->count, &nodes);
    for (size_t i = 0; i < nodes.count; ++i) {
        IrNode *n = nodes.items[i];
        if (n->k != IR_BINOP || !md_equal(n->op, "+") || !ir_teq(n->ty, T_FLOAT)) continue;
        IrNode *product = n->left;
        if (product->k != IR_BINOP || !md_equal(product->op, "*") || !simple_number(product->left) ||
            !simple_number(product->right) || !simple_number(n->right)) continue;
        n->k = IR_BUILTIN;
        n->name = "fast_fma";
        md_vec_push(&n->args, product->left);
        md_vec_push(&n->args, product->right);
        md_vec_push(&n->args, n->right);
        n->left = n->right = NULL;
        n->op = NULL;
    }
    md_vec_free(&nodes);
}

void md_select_fast_math(IrModule *m) {
    static const IrMathKernel kernels[] = {
        {"sin", "-1.0", "1.0"}, {"cos", "-1.0", "1.0"},
        {"exp", "-700.0", "700.0"}, {"log", "0.5", "2.0"}
    };
    m->fast = true;
    contract_products(&m->main);
    md_map_each(&m->classes, ce) {
        IrClass *cls = ce->value;
        md_map_each(&cls->methods, me) contract_products(&((IrFunc *)me->value)->body);
        if (cls->post_init) contract_products(&cls->post_init->body);
    }
    md_map_each(&m->funcs, fe) {
        IrFunc *f = fe->value;
        if (!f->library) contract_products(&f->body);
        else if (md_equal(f->library, "elementary") && md_starts_with(f->name, "math_")) {
            for (size_t k = 0; k < sizeof kernels / sizeof *kernels; ++k)
                if (md_equal(f->name + 5, kernels[k].name)) f->kernel = &kernels[k];
        }
    }
}
