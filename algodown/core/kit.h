/* Helpers for writing a language pack's code generator: the reference compiler's core/kit.py. An indenting writer,
 * operator precedence, lowerings of `match` and tuple unpacking, field-rule texts, and the code of `## Native:`
 * sections. Every first-party generator uses them. */
#ifndef ALGODOWN_KIT_H
#define ALGODOWN_KIT_H

#include "ir.h"

/* ------------------------------------------------------------------------------------------------ Writer */

typedef struct {
    MdArena *arena;
    IrStrs lines;
    int level;
    const char *unit;
} KWriter;

KWriter *kw_new(MdArena *arena, const char *indent);
/* w(text): each line of `text` indented (an empty line stays empty); "" adds one empty line. */
void kw_put(KWriter *w, const char *text);
void kw(KWriter *w, const char *format, ...) MD_PRINTF(2, 3);
/* w(): an empty line. */
void kw_empty(KWriter *w);
void kw_source(KWriter *w, const char *comment, const char *spec, int line);
const char *kit_func_source(MdArena *arena, const IrFunc *f, const char *spec);
void kw_blank(KWriter *w);
#define kw_in(w) ((w)->level++)
#define kw_out(w) ((w)->level--)
/* text(): the lines joined, trailing whitespace stripped, at most two empty lines in a row. */
char *kw_text(KWriter *w);
/* A copy of the lines (out.lines.extend(...)). */
void kw_extend(KWriter *w, const IrStrs *lines);

/* ------------------------------------------------------------------------------------------------ text */

/* doc_comment(doc, style): style is "///", "//", a Javadoc opener (Java), "cs" (C# XML) or "py" (a docstring). */
void kit_doc_comment(MdArena *arena, const char *doc, const char *style, IrStrs *out);
/* str.splitlines() */
void kit_splitlines(MdArena *arena, const char *text, IrStrs *out);
/* Python's repr() of a str and of a float. */
const char *kit_repr_str(MdArena *arena, const char *text);
const char *kit_repr_float(MdArena *arena, double value);
/* repr(const.value) for any Const. */
const char *kit_repr_const(MdArena *arena, const IrNode *c);
/* str.replace(old, new) */
const char *kit_replace(MdArena *arena, const char *text, const char *old, const char *new_);
/* ", ".join(items) */
const char *kit_join(MdArena *arena, const IrStrs *items, const char *sep);
bool kit_has(const IrStrs *items, const char *item);
void kit_add(IrStrs *set, const char *item);       /* adds if missing (an ordered set) */
void kit_sort(IrStrs *items);
/* x == int(x) for a float written as int (_num): `3` or repr(x). */
const char *kit_num(MdArena *arena, double x);

/* ------------------------------------------------------------------------------------------------ lowerings */

/* lower_unpack(): `a, b = value` as its lowered statements. */
void kit_lower_unpack(const IrList *stmts, IrList *out);
bool kit_breaks(const IrList *body);
bool kit_match_breaks(const IrNode *match);
/* lower_match(): `match` as an if/else chain (statements appended to out). */
void kit_lower_match(MdArena *arena, const IrNode *match, IrList *out);

/* ------------------------------------------------------------------------------------------------ field rules */

typedef struct {
    IrField *field;
    const char *kind;            /* lo | hi | one_of | required */
    const char *message;
} KitRule;
typedef MD_VEC(KitRule) KitRules;
void kit_rule_checks(MdArena *arena, const IrClass *c, KitRules *out);
/* bound(): a rule bound written for the field's type (int fields get int literals). */
const char *kit_bound(MdArena *arena, const IrField *f, double value);

/* ------------------------------------------------------------------------------------------------ precedence */

enum {
    PREC_TERNARY = 0, PREC_OR = 1, PREC_AND = 2, PREC_NOT = 3, PREC_CMP = 4, PREC_ADD = 6, PREC_MUL = 7,
    PREC_NEG = 8, PREC_POW = 9, PREC_ATOM = 10
};
/* PREC[op] for "+", "-", "*", "/", "//", "%", "**", "or", "and", "not", "cmp", "neg", "atom", "ternary". */
int kit_prec(const char *op);
/* Is `code` one whole call that starts with `prefix` (`mdc.f(a, b)`), and not `mdc.f(a) * b`? Quotes ' and " are
 * skipped, so a ")" inside a string literal doesn't end the call. */
bool kit_one_call(const char *code, const char *prefix);

/* ------------------------------------------------------------------------------------------------ natives */

/* What native_code needs to know about the pack. */
typedef struct {
    const char *name;
    bool keeps_folders;
    /* Lines that make linked files' functions visible (NULL: none). */
    void (*native_glue)(MdArena *arena, const IrStrs *funcs, const IrStrs *dests, IrStrs *out);
} KitPack;

/* The spec's native blocks and linked files for one target, each under a comment naming its line in `spec`. `hoist`
 * is NULL or the word of import lines that must go to the top of the file (`import`, `using`); hoist_paren also
 * takes `import(` (Go). */
void kit_native_source(MdArena *arena, const IrModule *m, const KitPack *pack, const char *spec,
                       const char *comment, const char *hoist, bool hoist_paren, IrStrs *top, IrStrs *body);
const char *kit_native_dest(MdArena *arena, const KitPack *pack, const char *path);
typedef struct { int line; const char *path, *dest; } KitNativeFile;
typedef MD_VEC(KitNativeFile) KitNativeFiles;
void kit_native_files(MdArena *arena, const IrModule *m, const KitPack *pack, KitNativeFiles *out);

/* ------------------------------------------------------------------------------------------------ loops */

/* The statements (and those nested in them) give the local `name` a new value. A `range` loop whose body does this
 * must still take the range's next value at the next step, as Python does: a generator whose loop counts in the
 * variable itself (`for (i = a; i < b; i++)`) counts in a hidden variable instead and copies it into the variable at
 * the top of the body. */
bool kit_assigns(const IrList *stmts, const char *name);

/* The `range` loop `s` must count in a hidden variable: its body gives the loop variable a new value. */
bool kit_range_hidden(const IrNode *s);

/* A `range` bound of `s` that a loop testing it at each step must first store: evaluated once, as Python does. Not
 * a constant, and not a name the body leaves unchanged. Store start, stop and step in that order. */
bool kit_range_stores(const IrNode *s, const IrNode *bound);

/* A `range` loop with a constant step whose counting variable could pass the end of int64 on its last step: the step is
 * not 1 or -1 and the stop is not a constant, or a constant stop lies within one step of the end. Such a loop guards
 * its step (`i = i > INT64_MAX - 3 ? stop : i + 3`), since the value past the end is past the stop too. */
bool kit_range_wraps(const IrNode *s);

/* A range bound written as an int constant (or its negation): never the smallest or largest int, so `stop - 1` and
 * `stop + 1` on it cannot pass the end of int64. A generator that writes a range's last value as `stop - 1` (Lua,
 * Julia, MATLAB, Kotlin) goes through its runtime for any other stop, which is empty where Python's range is. */
bool kit_const_bound(const IrNode *x);

/* ------------------------------------------------------------------------------------------------ evaluation order */

/* What evaluating an expression can do that its place among the operands could show: read state that something else
 * could change, stop (a fault or a raised Error), or change state. 0: nothing. */
enum { KIT_FX_READ = 1, KIT_FX_FAULT = 2, KIT_FX_ACT = 4, KIT_FX_ALL = 7 };
int kit_fx(const IrModule *m, const IrNode *x);
/* kit_fx for a pack whose int `+`, `-`, `*` and negation are plain operators that never stop the program. */
int kit_fx_wrapping(const IrModule *m, const IrNode *x);
/* Two operands with these effects must be evaluated in source order: one changes state the other reads or
 * changes, or both may stop (they would report different failures). */
bool kit_fx_clash(int a, int b);

/* Rewrites the statements whose order or number of evaluations could show, so that every generator can write a target
 * twice (`xs[i] = xs[i] + v`) or before the value, and can pass or print a copy of a list:
 *   xs[next()] += v         becomes   at = next(); xs[at] += v
 *   xs[next()] = make()     becomes   to = make(); at = next(); xs[at] = to
 *   c.n += c.next()         becomes   was = c.n; c.n = was + c.next()     (when c.next() can change c.n)
 *   f(b.xs, b.grow())       becomes   op = b.grow(); f(b.xs, op)          (when b.grow() can change a list)
 * Python needs none of this. The compiler runs it before it calls the generator. Returns 0, or the line of a condition,
 * comprehension or lambda that has the last form inside it, which can't be split into statements. */
int kit_order_statements(MdArena *A, IrModule *m);

/* For a target that may read a field after a later call has changed it, or that writes calls that can raise as statements
 * of their own, ahead of the expression. The sets hold nodes (kit_marked).
 *   reads: an operand that reads state which a later operand of the same expression changes, as in `f(c.n, c.next())`:
 *          take the value, then go on.
 *   early: an operand whose place shows and that has a later operand which can raise: write it ahead of the expression too.
 *   shared: a list, dict or set in a field or item, with a later operand (or the body of the loop over it) that changes
 *          a field: for a target whose reference to it would lock the object.
 * Calls count by what the program's functions do, so an expression without such a change has no marks. */
typedef struct {
    MdMap reads, early, shared;
} KitOrder;
void kit_order(MdArena *A, const IrModule *m, KitOrder *out);
bool kit_marked(const MdMap *set, const IrNode *x);

#endif
