/* Helpers for writing a language pack's code generator: the reference compiler's core/kit.py. */
#include "kit.h"
#include "pyast.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------------------------------ Writer */

KWriter *kw_new(MdArena *arena, const char *indent) {
    KWriter *w = md_alloc(arena, sizeof *w);
    memset(w, 0, sizeof *w);
    w->arena = arena;
    w->unit = indent ? indent : "    ";
    return w;
}

void kw_source(KWriter *w, const char *comment, const char *spec, int line) {
    if (line > 0) kw(w, "%s %s:%d", comment, spec, line);
}

const char *kit_func_source(MdArena *arena, const IrFunc *f, const char *spec) {
    if (!f->library) return spec;
    if (!strcmp(f->library, "tensor")) return "tensors.md";
    return md_format(arena, "%s.md", f->library);
}

void kw_put(KWriter *w, const char *text) {
    if (!*text) {
        md_vec_push(&w->lines, "");
        return;
    }
    const char *p = text;
    for (;;) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (!n) {
            md_vec_push(&w->lines, "");
        } else {
            MdBuf b = {0};
            for (int i = 0; i < w->level; ++i) md_buf_put(&b, w->unit);
            md_buf_putn(&b, p, n);
            md_vec_push(&w->lines, md_buf_take(&b, w->arena));
            md_buf_free(&b);
        }
        if (!nl) break;
        p = nl + 1;
    }
}

void kw(KWriter *w, const char *format, ...) {
    MdBuf b = {0};
    va_list args;
    va_start(args, format);
    md_buf_vprintf(&b, format, args);
    va_end(args);
    kw_put(w, b.data ? b.data : "");
    md_buf_free(&b);
}

void kw_empty(KWriter *w) { md_vec_push(&w->lines, ""); }

void kw_blank(KWriter *w) {
    if (w->lines.count && *md_vec_last(&w->lines)) md_vec_push(&w->lines, "");
}

void kw_extend(KWriter *w, const IrStrs *lines) {
    for (size_t i = 0; i < lines->count; ++i) md_vec_push(&w->lines, lines->items[i]);
}

static bool py_space(unsigned char c) { return c == ' ' || (c >= '\t' && c <= '\r') || (c >= 0x1c && c <= 0x1f); }

char *kw_text(KWriter *w) {
    MdBuf b = {0};
    for (size_t i = 0; i < w->lines.count; ++i) {
        if (i) md_buf_putc(&b, '\n');
        md_buf_put(&b, w->lines.items[i]);
    }
    size_t n = b.length;
    while (n && py_space((unsigned char)b.data[n - 1])) --n;
    /* "\n".join(...).rstrip() + "\n", then no run of more than two empty lines */
    MdBuf out = {0};
    size_t newlines = 0;
    for (size_t i = 0; i < n; ++i) {
        char c = b.data[i];
        if (c == '\n') {
            if (++newlines > 3) continue;
        } else {
            newlines = 0;
        }
        md_buf_putc(&out, c);
    }
    md_buf_putc(&out, '\n');
    char *text = md_buf_take(&out, w->arena);
    md_buf_free(&out);
    md_buf_free(&b);
    return text;
}

/* ------------------------------------------------------------------------------------------------ text */

void kit_splitlines(MdArena *arena, const char *text, IrStrs *out) {
    const unsigned char *s = (const unsigned char *)text;
    size_t start = 0, i = 0;
    while (s[i]) {
        size_t brk = 0;
        unsigned char c = s[i];
        if (c == '\r' && s[i + 1] == '\n') brk = 2;
        else if (c == '\n' || c == '\r' || c == '\v' || c == '\f' || c == 0x1c || c == 0x1d || c == 0x1e) brk = 1;
        else if (c == 0xC2 && s[i + 1] == 0x85) brk = 2;
        else if (c == 0xE2 && s[i + 1] == 0x80 && (s[i + 2] == 0xA8 || s[i + 2] == 0xA9)) brk = 3;
        if (brk) {
            md_vec_push(out, md_strndup(arena, text + start, i - start));
            i += brk;
            start = i;
        } else {
            ++i;
        }
    }
    if (i > start) md_vec_push(out, md_strndup(arena, text + start, i - start));
}

const char *kit_replace(MdArena *arena, const char *text, const char *old, const char *new_) {
    size_t n = strlen(old);
    if (!n || !strstr(text, old)) return text;
    MdBuf b = {0};
    for (const char *p = text;;) {
        const char *q = strstr(p, old);
        if (!q) {
            md_buf_put(&b, p);
            break;
        }
        md_buf_putn(&b, p, (size_t)(q - p));
        md_buf_put(&b, new_);
        p = q + n;
    }
    char *out = md_buf_take(&b, arena);
    md_buf_free(&b);
    return out;
}

static const char *rstrip(MdArena *arena, const char *s) {
    size_t n = strlen(s);
    while (n && py_space((unsigned char)s[n - 1])) --n;
    return md_strndup(arena, s, n);
}

void kit_doc_comment(MdArena *A, const char *doc, const char *style, IrStrs *out) {
    IrStrs lines = {0};
    kit_splitlines(A, doc ? doc : "", &lines);
    if (!lines.count) md_vec_push(&lines, "");
    if (strcmp(style, "/**") == 0) {
        for (size_t i = 0; i < lines.count; ++i) lines.items[i] = kit_replace(A, lines.items[i], "*/", "* /");
        if (lines.count == 1) {
            md_vec_push(out, md_format(A, "/** %s */", lines.items[0]));
        } else {
            md_vec_push(out, "/**");
            for (size_t i = 0; i < lines.count; ++i) md_vec_push(out, rstrip(A, md_format(A, " * %s", lines.items[i])));
            md_vec_push(out, " */");
        }
    } else if (strcmp(style, "cs") == 0) {
        for (size_t i = 0; i < lines.count; ++i) {
            const char *e = kit_replace(A, lines.items[i], "&", "&amp;");
            e = kit_replace(A, e, "<", "&lt;");
            lines.items[i] = kit_replace(A, e, ">", "&gt;");
        }
        if (lines.count == 1) {
            md_vec_push(out, md_format(A, "/// <summary>%s</summary>", lines.items[0]));
        } else {
            md_vec_push(out, "/// <summary>");
            for (size_t i = 0; i < lines.count; ++i) md_vec_push(out, rstrip(A, md_format(A, "/// %s", lines.items[i])));
            md_vec_push(out, "/// </summary>");
        }
    } else if (strcmp(style, "py") == 0) {
        for (size_t i = 0; i < lines.count; ++i) {
            const char *e = kit_replace(A, lines.items[i], "\\", "\\\\");
            lines.items[i] = kit_replace(A, e, "\"\"\"", "\\\"\\\"\\\"");
        }
        const char *last = lines.items[lines.count - 1];
        size_t n = strlen(last);
        if (n && last[n - 1] == '"') lines.items[lines.count - 1] = md_format(A, "%.*s\\\"", (int)(n - 1), last);
        if (lines.count == 1) {
            md_vec_push(out, md_format(A, "\"\"\"%s\"\"\"", lines.items[0]));
        } else {
            md_vec_push(out, md_format(A, "\"\"\"%s", lines.items[0]));
            for (size_t i = 1; i < lines.count; ++i) md_vec_push(out, lines.items[i]);
            md_vec_push(out, "\"\"\"");
        }
    } else {
        for (size_t i = 0; i < lines.count; ++i) md_vec_push(out, rstrip(A, md_format(A, "%s %s", style, lines.items[i])));
    }
    md_vec_free(&lines);
}

const char *kit_repr_str(MdArena *arena, const char *text) { return py_str_repr(arena, text, strlen(text)); }

const char *kit_repr_float(MdArena *arena, double value) { return py_float_repr(arena, value); }

const char *kit_repr_const(MdArena *arena, const IrNode *c) {
    switch (c->cv) {
    case CV_NONE: return "None";
    case CV_BOOL: return c->b ? "True" : "False";
    case CV_INT: return md_format(arena, "%lld", (long long)c->i);
    case CV_FLOAT: return kit_repr_float(arena, c->f);
    case CV_STR: return kit_repr_str(arena, c->s);
    }
    return "None";
}

const char *kit_join(MdArena *arena, const IrStrs *items, const char *sep) {
    MdBuf b = {0};
    for (size_t i = 0; i < items->count; ++i) {
        if (i) md_buf_put(&b, sep);
        md_buf_put(&b, items->items[i]);
    }
    char *out = md_buf_take(&b, arena);
    md_buf_free(&b);
    return out ? out : "";
}

bool kit_has(const IrStrs *items, const char *item) {
    for (size_t i = 0; i < items->count; ++i)
        if (strcmp(items->items[i], item) == 0) return true;
    return false;
}

void kit_add(IrStrs *set, const char *item) {
    if (!kit_has(set, item)) md_vec_push(set, item);
}

static int compare_strs(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

void kit_sort(IrStrs *items) {
    if (items->count > 1) qsort(items->items, items->count, sizeof *items->items, compare_strs);
}

const char *kit_num(MdArena *arena, double x) {
    if (isfinite(x) && x == floor(x)) {
        if (fabs(x) < 9.2e18) return md_format(arena, "%lld", (long long)x);
        return md_format(arena, "%.0f", x);
    }
    return kit_repr_float(arena, x);
}

/* ------------------------------------------------------------------------------------------------ lowerings */

void kit_lower_unpack(const IrList *stmts, IrList *out) {
    for (size_t i = 0; i < stmts->count; ++i) {
        IrNode *s = stmts->items[i];
        if (s->k == IR_UNPACK) {
            for (size_t j = 0; j < s->lowered.count; ++j) md_vec_push(out, s->lowered.items[j]);
        } else {
            md_vec_push(out, s);
        }
    }
}

bool kit_breaks(const IrList *body) {
    for (size_t i = 0; i < body->count; ++i) {
        IrNode *s = body->items[i];
        if (s->k == IR_BREAK) return true;
        if (s->k == IR_IF && (kit_breaks(&s->then) || kit_breaks(&s->orelse))) return true;
        if (s->k == IR_MATCH && kit_match_breaks(s)) return true;
        if (s->k == IR_TRY && (kit_breaks(&s->body) || kit_breaks(&s->handler))) return true;
    }
    return false;
}

bool kit_match_breaks(const IrNode *s) {
    for (size_t i = 0; i < s->cases.count; ++i)
        if (kit_breaks(s->cases.items[i].body)) return true;
    return false;
}

typedef struct {
    IrStrs names;
    IrList *body;
} Group;

void kit_lower_match(MdArena *A, const IrNode *s, IrList *out) {
    IrNode *subj = s->subject;
    if (subj->k != IR_NAME) {
        const char *temp = md_format(A, "match_%d_", s->line);
        IrNode *decl = ir_node(A, IR_VARDECL, s->line, NULL);
        decl->name = temp;
        decl->vtype = subj->ty;
        decl->value = subj;
        md_vec_push(out, decl);
        subj = ir_node(A, IR_NAME, s->line, subj->ty);
        subj->id = temp;
        subj->kind = "local";
    }
    MD_VEC(Group) groups = {0};
    IrList *def = NULL;
    bool has_def = false;
    for (size_t i = 0; i < s->cases.count; ++i) {
        const IrCase *c = &s->cases.items[i];
        if (!c->name) {
            def = c->body;
            has_def = true;
            continue;
        }
        bool found = false;
        for (size_t g = 0; g < groups.count && !found; ++g)
            if (groups.items[g].body == c->body) {
                md_vec_push(&groups.items[g].names, c->name);
                found = true;
            }
        if (!found) {
            Group g = {{0}, c->body};
            md_vec_push(&g.names, c->name);
            md_vec_push(&groups, g);
        }
    }
    if (!has_def && groups.count) def = groups.items[--groups.count].body;
    IrList chain = {0};
    if (def)
        for (size_t i = 0; i < def->count; ++i) md_vec_push(&chain, def->items[i]);
    for (size_t g = groups.count; g-- > 0;) {
        IrList tests = {0};
        for (size_t i = 0; i < groups.items[g].names.count; ++i) {
            IrNode *cmp = ir_node(A, IR_COMPARE, s->line, T_BOOL);
            cmp->op = "==";
            cmp->left = subj;
            IrNode *member = ir_node(A, IR_ENUMMEMBER, s->line, subj->ty);
            member->enum_ = s->enum_;
            member->member = groups.items[g].names.items[i];
            cmp->right = member;
            md_vec_push(&tests, cmp);
        }
        IrNode *cond;
        if (tests.count == 1) {
            cond = tests.items[0];
            md_vec_free(&tests);
        } else {
            cond = ir_node(A, IR_BOOLOP, s->line, T_BOOL);
            cond->op = "or";
            cond->values = tests;
        }
        IrNode *branch = ir_node(A, IR_IF, s->line, NULL);
        branch->cond = cond;
        branch->then = *groups.items[g].body;
        branch->orelse = chain;
        chain = (IrList){0};
        md_vec_push(&chain, branch);
    }
    for (size_t i = 0; i < chain.count; ++i) md_vec_push(out, chain.items[i]);
}

/* ------------------------------------------------------------------------------------------------ field rules */

void kit_rule_checks(MdArena *A, const IrClass *c, KitRules *out) {
    for (size_t i = 0; i < c->fields.count; ++i) {
        IrField *f = c->fields.items[i];
        if (f->required && ir_teq(f->type, T_STR)) {
            KitRule r = {f, "required", md_format(A, "%s: %s is required", c->name, f->name)};
            md_vec_push(out, r);
        }
        if (f->has_lo) {
            KitRule r = {f, "lo", md_format(A, "%s: %s must be %s %s", c->name, f->name, f->lo_strict ? ">" : ">=",
                                            kit_num(A, f->lo))};
            md_vec_push(out, r);
        }
        if (f->has_hi) {
            KitRule r = {f, "hi", md_format(A, "%s: %s must be %s %s", c->name, f->name, f->hi_strict ? "<" : "<=",
                                            kit_num(A, f->hi))};
            md_vec_push(out, r);
        }
        if (f->one_of.count) {
            KitRule r = {f, "one_of", md_format(A, "%s: %s must be one of %s", c->name, f->name,
                                                kit_join(A, &f->one_of, ", "))};
            md_vec_push(out, r);
        }
    }
}

const char *kit_bound(MdArena *A, const IrField *f, double value) {
    if (ir_teq(f->type, T_INT) && isfinite(value) && value == floor(value)) return kit_num(A, value);
    return kit_repr_float(A, value);
}

bool kit_one_call(const char *code, const char *prefix) {
    size_t n = strlen(code), np = strlen(prefix);
    if (strncmp(code, prefix, np) != 0 || !n || code[n - 1] != ')') return false;
    int depth = 0;
    char quote = 0;
    bool escaped = false;
    for (size_t i = 0; i < n; ++i) {
        char ch = code[i];
        if (quote) {
            if (escaped) escaped = false;
            else {
                escaped = ch == '\\';
                if (ch == quote) quote = 0;
            }
            continue;
        }
        if (ch == '\'' || ch == '"') quote = ch;
        else if (ch == '(') depth += 1;
        else if (ch == ')') {
            depth -= 1;
            if (depth == 0) return i == n - 1;
        }
    }
    return false;
}

int kit_prec(const char *op) {
    static const struct { const char *op; int prec; } table[] = {
        {"or", 1}, {"and", 2}, {"not", 3}, {"cmp", 4}, {"+", 6}, {"-", 6}, {"*", 7}, {"/", 7}, {"//", 7}, {"%", 7},
        {"neg", 8}, {"**", 9}, {"atom", 10}, {"ternary", 0}};
    for (size_t i = 0; i < sizeof table / sizeof *table; ++i)
        if (strcmp(table[i].op, op) == 0) return table[i].prec;
    return 0;
}

/* ------------------------------------------------------------------------------------------------ natives */

const char *kit_native_dest(MdArena *A, const KitPack *pack, const char *path) {
    (void)A;
    if (pack->keeps_folders) return path;
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static bool hoisted(const char *line, const char *word, bool paren) {
    while (py_space((unsigned char)*line)) ++line;
    size_t n = strlen(word);
    if (strncmp(line, word, n) != 0) return false;
    unsigned char c = (unsigned char)line[n];
    return py_space(c) || (paren && c == '(');
}

static const char *strip(MdArena *A, const char *s) {
    while (py_space((unsigned char)*s)) ++s;
    return rstrip(A, s);
}

void kit_native_source(MdArena *A, const IrModule *m, const KitPack *pack, const char *spec,
                       const char *comment, const char *hoist, bool hoist_paren, IrStrs *top, IrStrs *body) {
    if (!comment) comment = "//";
    md_map_each(&m->natives, e) {
        IrNative *nd = e->value;
        IrLineTexts *blocks = md_map_get(&nd->code, pack->name);
        if (blocks && blocks->count) {
            for (size_t b = 0; b < blocks->count; ++b) {
                md_vec_push(body, md_format(A, "%s %s:%d: Native: %s (%s)", comment, spec, blocks->items[b].line, nd->name,
                                            pack->name));
                const char *src = blocks->items[b].text;
                size_t n = strlen(src);
                while (n && src[n - 1] == '\n') --n;
                IrStrs lines = {0};
                const char *p = src, *end = src + n;
                for (;;) {
                    const char *nl = memchr(p, '\n', (size_t)(end - p));
                    md_vec_push(&lines, md_strndup(A, p, nl ? (size_t)(nl - p) : (size_t)(end - p)));
                    if (!nl) break;
                    p = nl + 1;
                }
                if (hoist) {
                    IrStrs rest = {0};
                    bool in_block = false;
                    for (size_t i = 0; i < lines.count; ++i) {
                        const char *ln = lines.items[i];
                        if (in_block) {
                            md_vec_push(top, ln);
                            in_block = strip(A, ln)[0] != ')';
                        } else if (hoisted(ln, hoist, hoist_paren)) {
                            md_vec_push(top, ln);
                            const char *r = rstrip(A, ln);
                            size_t rn = strlen(r);
                            in_block = rn && r[rn - 1] == '(';
                        } else {
                            md_vec_push(&rest, ln);
                        }
                    }
                    md_vec_free(&lines);
                    lines = rest;
                }
                for (size_t i = 0; i < lines.count; ++i) md_vec_push(body, lines.items[i]);
                md_vec_push(body, "");
                md_vec_free(&lines);
            }
        } else {
            IrStrs glue = {0};
            IrLineTexts *files = md_map_get(&nd->files, pack->name);
            if (pack->native_glue) {
                IrStrs dests = {0};
                for (size_t i = 0; files && i < files->count; ++i)
                    md_vec_push(&dests, kit_native_dest(A, pack, files->items[i].text));
                pack->native_glue(A, &nd->funcs, &dests, &glue);
            }
            if (glue.count) {
                md_vec_push(body, md_format(A, "%s %s:%d: Native: %s (%s, linked files)", comment, spec, nd->line, nd->name,
                                            pack->name));
                for (size_t i = 0; i < glue.count; ++i) md_vec_push(body, glue.items[i]);
                md_vec_push(body, "");
            }
            md_vec_free(&glue);
        }
    }
}

void kit_native_files(MdArena *A, const IrModule *m, const KitPack *pack, KitNativeFiles *out) {
    md_map_each(&m->natives, e) {
        IrNative *nd = e->value;
        IrLineTexts *files = md_map_get(&nd->files, pack->name);
        for (size_t i = 0; files && i < files->count; ++i) {
            KitNativeFile f = {files->items[i].line, files->items[i].text, kit_native_dest(A, pack, files->items[i].text)};
            md_vec_push(out, f);
        }
    }
}

/* ------------------------------------------------------------------------------------------------ loops */

bool kit_assigns(const IrList *stmts, const char *name) {
    for (size_t i = 0; i < stmts->count; ++i) {
        const IrNode *s = stmts->items[i];
        if ((s->k == IR_ASSIGN || s->k == IR_AUGASSIGN) && s->target->k == IR_NAME && md_equal(s->target->id, name))
            return true;
        if (s->k == IR_UNPACK)
            for (size_t j = 0; j < s->names.count; ++j)
                if (md_equal(s->names.items[j], name)) return true;
        bool nested = false;
        switch (s->k) {
        case IR_IF: nested = kit_assigns(&s->then, name) || kit_assigns(&s->orelse, name); break;
        case IR_WHILE:
        case IR_FORRANGE:
        case IR_FOREACH: nested = kit_assigns(&s->body, name); break;
        case IR_TRY: nested = kit_assigns(&s->body, name) || kit_assigns(&s->handler, name); break;
        case IR_MATCH:
            for (size_t j = 0; j < s->cases.count && !nested; ++j) nested = kit_assigns(s->cases.items[j].body, name);
            break;
        case IR_UNPACK: nested = kit_assigns(&s->lowered, name); break;
        default: break;
        }
        if (nested) return true;
    }
    return false;
}

bool kit_range_hidden(const IrNode *s) { return kit_assigns(&s->body, s->var); }

bool kit_range_stores(const IrNode *s, const IrNode *bound) {
    if (bound->k == IR_CONST || (bound->k == IR_NEG && bound->operand->k == IR_CONST)) return false;
    if (bound->k == IR_NAME) return kit_assigns(&s->body, bound->id);
    return true;
}

bool kit_const_bound(const IrNode *x) {
    bool neg = x->k == IR_NEG;
    if (neg) x = x->operand;
    if (x->k != IR_CONST || x->cv != CV_INT || x->i == INT64_MIN) return false;
    int64_t v = neg ? -x->i : x->i;
    return v != INT64_MIN && v != INT64_MAX;
}

bool kit_range_wraps(const IrNode *s) {
    if (!s->has_step_const) return false;
    int64_t k = s->step_const, v;
    const IrNode *stop = s->stop;
    if (stop->k == IR_CONST && stop->cv == CV_INT) v = stop->i;
    else if (stop->k == IR_NEG && stop->operand->k == IR_CONST && stop->operand->cv == CV_INT) v = -stop->operand->i;
    else return k > 1 || k < -1;
    return k > 0 ? v > INT64_MAX - k + 1 : v < INT64_MIN - k - 1;
}

/* ------------------------------------------------------------------------------------------------ evaluation order */

/* Algodown evaluates operands and arguments from left to right, once each (docs/semantics.md). Where a target leaves
 * that order open (C's call arguments and most operators), a generator stores the operands that must come first in
 * temporaries. kit_fx says which: what evaluating an expression can do that its place in the order could show.
 * IR_RAW counts as nothing: a generator writes it for such a temporary. */

#define FX_READ KIT_FX_READ
#define FX_FAULT KIT_FX_FAULT
#define FX_ACT KIT_FX_ACT
#define FX_ALL KIT_FX_ALL

static bool fx_enum(const IrModule *m, const IrType *t) { return t && t->kind == TY_NAMED && md_map_has(&m->enums, t->name); }

/* int, float, bool or an enum: compared and printed without the program's own methods. */
static bool fx_simple(const IrModule *m, const IrType *t) {
    return ir_teq(t, T_INT) || ir_teq(t, T_FLOAT) || ir_teq(t, T_BOOL) || fx_enum(m, t);
}

static bool fx_in(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (md_equal(list[i], s)) return true;
    return false;
}

static bool fx_math(const char *name) {
    static const char *const MATH[] = {"sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan",
                                       "sinh", "cosh", "tanh", "atan2", NULL};
    return fx_in(MATH, name);
}

/* Comparing or printing a value of type t may run the program's own methods (__eq__, __str__, ...). */
static bool user_code(const IrModule *m, const IrType *t) {
    if (!t) return true;
    switch (t->kind) {
    case TY_LIST:
    case TY_SET:
    case TY_OPT: return user_code(m, t->elem);
    case TY_DICT: return user_code(m, t->elem) || user_code(m, t->value);
    case TY_VAR: return true;
    case TY_NAMED:
        if (fx_enum(m, t)) return false;
        if (!ir_is_tuple(t)) return true;
        for (size_t i = 0; i < t->nargs; ++i)
            if (user_code(m, t->args[i])) return true;
        return false;
    default: return false;
    }
}

static bool fx_mutator(const IrNode *x) {
    static const char *const list_m[] = {"append", "pop", "insert", "clear", "extend", "reverse", "sort", "remove",
                                         "sort_by", NULL};
    static const char *const dict_m[] = {"pop", "clear", "update", "setdefault", NULL};
    static const char *const set_m[] = {"add", "remove", "discard", "clear", "update", NULL};
    const char *const *names = md_equal(x->recv, "list")   ? list_m
                               : md_equal(x->recv, "dict") ? dict_m
                               : md_equal(x->recv, "set")  ? set_m
                                                           : NULL;
    return names && fx_in(names, x->name);
}

/* What evaluating a built-in function does, besides evaluating its arguments. */
static int fx_builtin(const IrModule *m, const IrNode *x) {
    const char *n = x->name;
    const IrType *t0 = x->args.count ? x->args.items[0]->ty : NULL;
    static const char *const NOTHING[] = {"arguments", "enum_name", "enum_value", "some", "floor", "ceil", "fast_fma",
                                          NULL};
    static const char *const READ_STOP[] = {"sum", "parallel_sum", "set", "set_items", NULL};
    if (fx_in(NOTHING, n)) return 0;
    if (md_equal(n, "file_exists")) return FX_READ;
    if (md_equal(n, "read_text")) return FX_READ | FX_FAULT;
    if (md_equal(n, "len")) return ir_teq(t0, T_STR) ? 0 : FX_READ;
    if (md_equal(n, "str") || md_equal(n, "repr"))
        return fx_simple(m, t0) || ir_teq(t0, T_STR) ? 0 : user_code(m, t0) ? FX_ALL : FX_READ;
    if (md_equal(n, "int") || md_equal(n, "float")) return ir_teq(t0, T_STR) ? FX_FAULT : 0;
    if (md_equal(n, "abs")) return ir_teq(x->ty, T_INT) ? FX_FAULT : 0;
    if (md_equal(n, "min") || md_equal(n, "max")) return x->args.count == 1 ? FX_READ | FX_FAULT : 0;
    if (fx_in(READ_STOP, n)) return FX_READ | FX_FAULT;
    if (md_equal(n, "sorted")) return user_code(m, t0) ? FX_ALL : FX_READ;
    if (md_equal(n, "round") || md_equal(n, "range") || fx_math(n)) return FX_FAULT;
    return FX_ALL;                                     /* print, read_line, write_text, the *_by functions, ... */
}

/* What evaluating x itself does (its operands aside). */
/* wraps: the pack writes int `+`, `-`, `*` and negation as plain operators that never stop the program. */
static int fx_own(const IrModule *m, const IrNode *x, bool wraps) {
    switch (x->k) {
    case IR_RAW:                                       /* a temporary (raw_of) */
    case IR_CONST:
    case IR_NAME:
    case IR_ENUMMEMBER:
    case IR_ERRORMESSAGE:
    case IR_LAMBDA:
    case IR_NOT:
    case IR_BOOLOP:
    case IR_IFEXP:
    case IR_ISNONE:
    case IR_UNWRAP:
    case IR_UPCAST:
    case IR_LISTLIT: return 0;
    case IR_FIELDGET:
    case IR_SLICE:
    case IR_LISTCOMP:
    case IR_COPYOF: return FX_READ;
    case IR_INDEX: return FX_READ | FX_FAULT;
    case IR_SETLIT:
    case IR_DICTLIT: return user_code(m, x->ty->elem) ? FX_ALL : 0;   /* the elem of a dict type is its key */
    case IR_NEG: return ir_teq(x->ty, T_INT) && !wraps ? FX_FAULT : 0;
    case IR_BINOP:
        if (ir_teq(x->ty, T_FLOAT) && (md_equal(x->op, "+") || md_equal(x->op, "-") || md_equal(x->op, "*")))
            return 0;
        if (md_equal(x->op, "+") && ir_teq(x->ty, T_STR)) return 0;
        if (md_equal(x->op, "+") && x->ty->kind == TY_LIST) return FX_READ;
        if (wraps && ir_teq(x->ty, T_INT) && (md_equal(x->op, "+") || md_equal(x->op, "-") || md_equal(x->op, "*")))
            return 0;
        return FX_FAULT;
    case IR_COMPARE: {
        const IrType *lt = x->left->ty, *rt = x->right->ty;
        if (md_equal(x->op, "in") || md_equal(x->op, "not in"))
            return ir_teq(rt, T_STR) ? 0 : FX_READ | (user_code(m, lt) ? FX_ALL : 0);
        if ((fx_simple(m, lt) && fx_simple(m, rt)) || (ir_teq(lt, T_STR) && ir_teq(rt, T_STR))) return 0;
        return FX_READ | (user_code(m, lt) || user_code(m, rt) ? FX_ALL : 0);
    }
    case IR_FSTRING: {
        int f = 0;
        for (size_t i = 0; i < x->parts.count; ++i) {
            const IrNode *e = x->parts.items[i].expr;
            if (e && !fx_simple(m, e->ty) && !ir_teq(e->ty, T_STR)) f |= user_code(m, e->ty) ? FX_ALL : FX_READ;
        }
        return f;
    }
    case IR_BUILTIN: return fx_builtin(m, x);
    case IR_BUILTINMETHOD:
        if (md_equal(x->name, "sort_by") || fx_mutator(x)) return FX_ALL;
        if (md_equal(x->recv, "str")) return FX_FAULT;
        return FX_READ | FX_FAULT | (user_code(m, x->obj->ty->elem) ? FX_ALL : 0);
    default: return FX_ALL;                            /* calls and `new` */
    }
}

static int fx_walk(const IrModule *m, const IrNode *x, bool wraps);

static int fx_list(const IrModule *m, const IrList *xs, bool wraps) {
    int f = 0;
    for (size_t i = 0; i < xs->count; ++i) f |= fx_walk(m, xs->items[i], wraps);
    return f;
}

static int fx_walk(const IrModule *m, const IrNode *x, bool wraps) {
    if (!x) return 0;
    int f = fx_own(m, x, wraps);
    if (x->k == IR_LAMBDA) return f;                   /* the body runs when the function is called */
    IrNode *const kids[] = {x->value, x->target, x->expr, x->cond, x->start, x->stop, x->step, x->iter, x->msg,
                            x->subject, x->obj, x->left, x->right, x->operand, x->index, x->lo, x->hi, x->elem,
                            x->callee, x->then_x, x->else_x};
    for (size_t i = 0; i < sizeof kids / sizeof *kids; ++i) f |= fx_walk(m, kids[i], wraps);
    f |= fx_list(m, &x->args, wraps) | fx_list(m, &x->values, wraps) | fx_list(m, &x->elems, wraps) |
         fx_list(m, &x->keys, wraps);
    for (size_t i = 0; i < x->parts.count; ++i) f |= fx_walk(m, x->parts.items[i].expr, wraps);
    return f;
}

int kit_fx(const IrModule *m, const IrNode *x) { return fx_walk(m, x, false); }

int kit_fx_wrapping(const IrModule *m, const IrNode *x) { return fx_walk(m, x, true); }

/* Operands whose relative order can show: one changes state the other reads or changes, or both may stop. */
bool kit_fx_clash(int a, int b) {
    return ((a & FX_ACT) && b) || ((b & FX_ACT) && a) || ((a & FX_FAULT) && (b & FX_FAULT));
}
