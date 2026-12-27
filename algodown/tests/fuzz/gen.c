/* The differential fuzzer's program generator (algodown/tests/fuzz/differential.sh).
 *
 *   gen SEED DIRECTORY [--drop ID,ID,...]
 *
 * From SEED it builds one random, well-typed program in the subset Algodown supports, and writes it three ways:
 *
 *   DIRECTORY/english.md   the spec written in English steps (the form Algodown is meant to be read in)
 *   DIRECTORY/code.md      the same spec with fenced algodown blocks
 *   DIRECTORY/oracle.py    the fenced code as plain Python, after a prelude that defines Algodown's own names
 *
 * CPython runs oracle.py; it doesn't share Algodown's checker, so it is an independent reference. Both specs must
 * print exactly what CPython prints, on every target. It prints the number of statements in Main (their IDs are
 * 0 to N - 1, in document order); --drop leaves those statements out, and with them every later statement that
 * reads a variable one of them declared, which is how the shrinker makes a failing program small.
 *
 * Generated programs stay inside defined behaviour: every int that is stored is below 1000 in magnitude (the
 * generator tracks a bound on each expression and wraps with `% 1000` before storing), divisors are never zero,
 * indexes are reduced modulo the length of a list that is known to be non-empty, loops are bounded, `sqrt` takes
 * an absolute value, and nothing uses the transcendental functions (Algodown's `elementary` module, not CPython's
 * `math`, is the reference for those). Uncaught errors happen only on purpose, as the last statement. */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- utilities */

static uint64_t rng_state;

static uint64_t next_random(void) { /* splitmix64 */
    uint64_t z = (rng_state += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

static int rnd(int n) { return n <= 1 ? 0 : (int)(next_random() % (uint64_t)n); }
static bool chance(int percent) { return rnd(100) < percent; }

static char *sf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    char *text = malloc((size_t)n + 1);
    if (!text) exit(3);
    vsnprintf(text, (size_t)n + 1, format, args);
    va_end(args);
    return text;
}

typedef struct {
    char *data;
    size_t length, capacity;
} Buf;

static void put(Buf *b, const char *text) {
    size_t n = strlen(text);
    if (b->length + n + 1 > b->capacity) {
        b->capacity = (b->length + n + 1) * 2;
        b->data = realloc(b->data, b->capacity);
        if (!b->data) exit(3);
    }
    memcpy(b->data + b->length, text, n + 1);
    b->length += n;
}

static void putf(Buf *b, const char *format, ...) {
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    char *text = malloc((size_t)n + 1);
    if (!text) exit(3);
    vsnprintf(text, (size_t)n + 1, format, args);
    va_end(args);
    put(b, text);
    free(text);
}

/* ---------------------------------------------------------------- types and variables */

typedef enum {
    T_INT, T_FLOAT, T_BOOL, T_STR, T_LINT, T_LSTR, T_DICT, T_SET, T_OPT, T_POINT, T_COUNTER, T_MODE, T_FN, T_PAIR,
    T_COUNT
} Type;

static const char *const PY_TYPE[T_COUNT] = {
    "int", "float", "bool", "str", "list[int]", "list[str]", "dict[str, int]", "set[int]", "int | None", "Point",
    "Counter", "Mode", "Callable[[int], int]", "tuple[int, str]"};
static const char *const EN_TYPE[T_COUNT] = {
    "whole number", "number", "true or false", "text", "list of whole numbers", "list of text",
    "table from text to whole number", "set of whole numbers", "whole number or nothing", "Point", "Counter", "Mode",
    "function from whole number to whole number", "pair of whole number and text"};

typedef struct {
    char name[16];
    Type type;
    bool alive;
    bool frozen;         /* never assigned again */
    bool nonempty;       /* a list or text known to have an item */
} Var;

#define MAX_VARS 4096
static Var vars[MAX_VARS];
static int var_count;

static int name_counter;

static int new_var(Type type) {
    if (var_count == MAX_VARS) exit(3);
    Var *v = &vars[var_count];
    memset(v, 0, sizeof *v);
    snprintf(v->name, sizeof v->name, "v%d", ++name_counter);
    v->type = type;
    v->alive = true;
    return var_count++;
}

static char *fresh_name(void) { return sf("v%d", ++name_counter); }

/* A live variable of the type, or -1. With `mutable`, only one that may be assigned. */
static int pick_var(Type type, bool mutable) {
    int found[MAX_VARS], n = 0;
    for (int i = 0; i < var_count; ++i) {
        if (vars[i].alive && vars[i].type == type && (!mutable || !vars[i].frozen)) found[n++] = i;
    }
    return n ? found[rnd(n)] : -1;
}

/* ---------------------------------------------------------------- expressions */

/* An expression in both forms, with an upper bound on its magnitude (ints and floats) and the variables it reads. */
typedef struct {
    char *py, *en;
    double bound;
    int uses[64];
    int use_count;
} Ex;

static void use_var(Ex *e, int v) {
    if (e->use_count < 64) e->uses[e->use_count++] = v;
}

static void merge_uses(Ex *into, const Ex *from) {
    for (int i = 0; i < from->use_count; ++i) use_var(into, from->uses[i]);
}

static Ex ex(char *py, char *en, double bound) {
    Ex e;
    memset(&e, 0, sizeof e);
    e.py = py;
    e.en = en;
    e.bound = bound;
    return e;
}

static Ex ex_var(int v) {
    Ex e = ex(sf("%s", vars[v].name), sf("*%s*", vars[v].name), vars[v].type == T_FLOAT ? 1e6 : 1000);
    use_var(&e, v);
    return e;
}

static Ex ex1(char *py, char *en, double bound, const Ex *a) {
    Ex e = ex(py, en, bound);
    merge_uses(&e, a);
    return e;
}

static Ex ex2(char *py, char *en, double bound, const Ex *a, const Ex *b) {
    Ex e = ex1(py, en, bound, a);
    merge_uses(&e, b);
    return e;
}

/* Generation context: what the current position allows. */
typedef struct {
    bool in_try;         /* calls that can raise are allowed */
    bool in_function;    /* inside a function body (no uncaught errors there) */
} Ctx;

#define INT_LIMIT 1e15   /* keep every intermediate int far below 2^63 */
#define FLOAT_LIMIT 1e12

static Ex gen_int(Ctx *c, int depth);
static Ex gen_float(Ctx *c, int depth);
static Ex gen_bool(Ctx *c, int depth);
static Ex gen_str(Ctx *c, int depth);
static Ex gen_lint(Ctx *c, int depth);
static Ex gen_lstr(Ctx *c, int depth);
static Ex gen(Ctx *c, Type type, int depth);

static const char *const WORDS[] = {"a", "b", "ab", "Zz", "é", "Ωx", "жук", "日本", " pad ", "x-y", "", "aaa", "Ba"};
#define WORD_COUNT (int)(sizeof WORDS / sizeof WORDS[0])

static Ex int_literal(void) {
    int n = rnd(41) - 20;
    if (n < 0) return ex(sf("(%d)", n), sf("(%d)", n), -n);
    return ex(sf("%d", n), sf("%d", n), n);
}

/* An int at most `limit` in magnitude, for storing: wraps with `% 1000` when the bound is larger. */
static Ex stored_int(Ctx *c, int depth) {
    Ex e = gen_int(c, depth);
    if (e.bound < 1000) return e;
    return ex1(sf("(%s %% 1000)", e.py), sf("(%s mod 1000)", e.en), 999, &e);
}

/* A positive divisor from 1 to 7, or a non-zero literal. */
static Ex divisor(Ctx *c, int depth) {
    if (chance(50)) {
        int n = rnd(9) + 1;
        if (chance(30)) n = -n;
        if (n < 0) return ex(sf("(%d)", n), sf("(%d)", n), -n);
        return ex(sf("%d", n), sf("%d", n), n);
    }
    Ex e = gen_int(c, depth);
    return ex1(sf("(abs(%s) %% 7 + 1)", e.py), sf("(abs(%s) mod 7 + 1)", e.en), 7, &e);
}

static Ex gen_int(Ctx *c, int depth) {
    for (;;) {
        int k = depth <= 0 ? rnd(3) : rnd(24);
        switch (k) {
        case 0: case 1: return int_literal();
        case 2: {
            int v = pick_var(T_INT, false);
            if (v >= 0) return ex_var(v);
            return int_literal();
        }
        case 3: case 4: case 5: {  /* + - * */
            Ex a = gen_int(c, depth - 1), b = gen_int(c, depth - 1);
            static const char *const PY[] = {"+", "-", "*"}, *const EN[] = {"+", "-", "×"};
            int op = k - 3;
            double bound = op == 2 ? a.bound * b.bound : a.bound + b.bound;
            if (bound > INT_LIMIT) continue;
            return ex2(sf("(%s %s %s)", a.py, PY[op], b.py), sf("(%s %s %s)", a.en, EN[op], b.en), bound, &a, &b);
        }
        case 6: {  /* // */
            Ex a = gen_int(c, depth - 1), b = divisor(c, depth - 1);
            return ex2(sf("(%s // %s)", a.py, b.py), sf("⌊%s / %s⌋", a.en, b.en), a.bound, &a, &b);
        }
        case 7: {  /* % */
            Ex a = gen_int(c, depth - 1), b = divisor(c, depth - 1);
            return ex2(sf("(%s %% %s)", a.py, b.py), sf("(%s mod %s)", a.en, b.en), b.bound, &a, &b);
        }
        case 8: {
            Ex a = gen_int(c, depth - 1);
            if (chance(50)) return ex1(sf("abs(%s)", a.py), sf("abs(%s)", a.en), a.bound, &a);
            return ex1(sf("(-%s)", a.py), sf("(-%s)", a.en), a.bound, &a);
        }
        case 9: {
            Ex a = gen_int(c, depth - 1), b = gen_int(c, depth - 1);
            const char *f = chance(50) ? "min" : "max";
            return ex2(sf("%s(%s, %s)", f, a.py, b.py), sf("%s(%s, %s)", f, a.en, b.en),
                       a.bound > b.bound ? a.bound : b.bound, &a, &b);
        }
        case 10: {
            Ex s = gen_str(c, depth - 1);
            return ex1(sf("len(%s)", s.py), sf("(the length of %s)", s.en), 1e4, &s);
        }
        case 11: {
            Ex f = gen_float(c, depth - 1);
            if (chance(50)) return ex1(sf("int(%s)", f.py), sf("(%s as a whole number)", f.en), f.bound + 1, &f);
            static const char *const R[] = {"round", "floor", "ceil"};
            const char *r = R[rnd(3)];
            return ex1(sf("%s(%s)", r, f.py), sf("%s(%s)", r, f.en), f.bound + 1, &f);
        }
        case 12: {
            Ex cnd = gen_bool(c, depth - 1), a = gen_int(c, depth - 1), b = gen_int(c, depth - 1);
            Ex e = ex2(sf("(%s if %s else %s)", a.py, cnd.py, b.py), sf("(%s if %s, otherwise %s)", a.en, cnd.en, b.en),
                       a.bound > b.bound ? a.bound : b.bound, &a, &b);
            merge_uses(&e, &cnd);
            return e;
        }
        case 13: {
            Ex a = gen_int(c, depth - 1);
            return ex1(sf("tick(%s)", a.py), sf("tick(%s)", a.en), a.bound, &a);
        }
        case 14: {
            if (c->in_function) continue;   /* combine's own body would call itself forever */
            Ex a = stored_int(c, depth - 1), b = stored_int(c, depth - 1);
            return ex2(sf("combine(%s, %s)", a.py, b.py), sf("combine(%s, %s)", a.en, b.en), 1e7, &a, &b);
        }
        case 15: {
            if (!c->in_try) continue;
            Ex a = stored_int(c, depth - 1);
            return ex1(sf("check(%s)", a.py), sf("check(%s)", a.en), 2000, &a);
        }
        case 16: {
            Ex xs = gen_lint(c, depth - 1);
            if (chance(50)) return ex1(sf("sum(%s)", xs.py), sf("sum(%s)", xs.en), 1e6, &xs);
            Ex v = gen_int(c, 0);
            return ex2(sf("%s.count(%s)", xs.py, v.py), sf("%s.count(%s)", xs.en, v.en), 1e4, &xs, &v);
        }
        case 17: {  /* an item of a list, made non-empty by adding one */
            Ex xs = gen_lint(c, depth - 1), i = gen_int(c, depth - 1), extra = stored_int(c, 0);
            Ex e = ex2(sf("(%s + [%s])[%s %% (len(%s) + 1)]", xs.py, extra.py, i.py, xs.py),
                       sf("(item (%s mod ((the length of %s) + 1)) + 1 of (%s + [%s]))", i.en, xs.en, xs.en, extra.en),
                       1000, &xs, &i);
            merge_uses(&e, &extra);
            return e;
        }
        case 18: {
            int d = pick_var(T_DICT, false);
            if (d < 0) continue;
            Ex dv = ex_var(d);
            const char *key = WORDS[rnd(4)];
            int fallback = rnd(5);
            return ex1(sf("%s.get(\"%s\", %d)", dv.py, key, fallback),
                       sf("%s.get(\"%s\", %d)", dv.en, key, fallback), 1000, &dv);
        }
        case 19: {
            int p = pick_var(T_POINT, false);
            if (p < 0) continue;
            Ex pv = ex_var(p);
            if (chance(50)) return ex1(sf("%s.norm1()", pv.py), sf("%s.norm1()", pv.en), 2000, &pv);
            const char *f = chance(50) ? "x" : "y";
            return ex1(sf("%s.%s", pv.py, f), sf("(the *%s* of %s)", f, pv.en), 1000, &pv);
        }
        case 20: {
            int f = pick_var(T_FN, false);
            if (f < 0) continue;
            Ex fv = ex_var(f), a = stored_int(c, depth - 1);
            if (chance(50)) return ex2(sf("%s(%s)", fv.py, a.py), sf("%s(%s)", fv.en, a.en), 2000, &fv, &a);
            return ex2(sf("twice(%s, %s)", fv.py, a.py), sf("twice(%s, %s)", fv.en, a.en), 3000, &fv, &a);
        }
        case 21: {
            Ex a = stored_int(c, depth - 1);
            return ex1(sf("steps(abs(%s) %% 9)", a.py), sf("steps(abs(%s) mod 9)", a.en), 1e4, &a);
        }
        case 22: {
            Ex a = gen_int(c, 0);
            int k = rnd(4);
            if (a.bound > 1000) continue;
            double bound = 1;
            for (int i = 0; i < k; ++i) bound *= a.bound > 1 ? a.bound : 1;
            return ex1(sf("(%s ** %d)", a.py, k), sf("(%s ^ %d)", a.en, k), bound + 1, &a);
        }
        case 23: {
            Ex s = gen_str(c, depth - 1);
            const char *w = WORDS[rnd(5)];
            if (chance(50)) return ex1(sf("%s.find(\"%s\")", s.py, w), sf("%s.find(\"%s\")", s.en, w), 1e4, &s);
            return ex1(sf("%s.count(\"%s\")", s.py, w), sf("%s.count(\"%s\")", s.en, w), 1e4, &s);
        }
        }
    }
}

static const char *const FLOATS[] = {"0.1", "0.5", "2.5", "1.25", "3.0", "0.001", "100.0", "0.2", "7.75", "0.3"};

static Ex gen_float(Ctx *c, int depth) {
    for (;;) {
        int k = depth <= 0 ? rnd(3) : rnd(12);
        switch (k) {
        case 0: case 1: {
            const char *f = FLOATS[rnd(10)];
            if (chance(25)) return ex(sf("(-%s)", f), sf("(-%s)", f), 100.0);
            return ex(sf("%s", f), sf("%s", f), 100.0);
        }
        case 2: {
            int v = pick_var(T_FLOAT, false);
            if (v >= 0) return ex_var(v);
            continue;
        }
        case 3: case 4: case 5: {
            Ex a = gen_float(c, depth - 1), b = gen_float(c, depth - 1);
            static const char *const PY[] = {"+", "-", "*"}, *const EN[] = {"+", "-", "×"};
            int op = k - 3;
            double bound = op == 2 ? a.bound * b.bound : a.bound + b.bound;
            if (bound > FLOAT_LIMIT) continue;
            return ex2(sf("(%s %s %s)", a.py, PY[op], b.py), sf("(%s %s %s)", a.en, EN[op], b.en), bound, &a, &b);
        }
        case 6: {
            Ex a = gen_float(c, depth - 1), b = gen_float(c, depth - 1);
            return ex2(sf("(%s / (abs(%s) + 1.0))", a.py, b.py), sf("(%s / (abs(%s) + 1.0))", a.en, b.en), a.bound,
                       &a, &b);
        }
        case 7: {
            Ex a = gen_int(c, depth - 1);
            if (a.bound > FLOAT_LIMIT) continue;
            return ex1(sf("float(%s)", a.py), sf("(%s as a number)", a.en), a.bound, &a);
        }
        case 8: {
            Ex a = gen_float(c, depth - 1);
            return ex1(sf("sqrt(abs(%s))", a.py), sf("sqrt(abs(%s))", a.en), a.bound + 1, &a);
        }
        case 9: {
            Ex a = gen_float(c, depth - 1);
            int n = rnd(4);
            return ex1(sf("round(%s, %d)", a.py, n), sf("round(%s, %d)", a.en, n), a.bound + 1, &a);
        }
        case 10: {
            Ex a = gen_int(c, depth - 1), b = divisor(c, depth - 1);
            return ex2(sf("(%s / %s)", a.py, b.py), sf("(%s / %s)", a.en, b.en), a.bound, &a, &b);
        }
        case 11: {
            Ex cnd = gen_bool(c, depth - 1), a = gen_float(c, depth - 1), b = gen_float(c, depth - 1);
            Ex e = ex2(sf("(%s if %s else %s)", a.py, cnd.py, b.py), sf("(%s if %s, otherwise %s)", a.en, cnd.en, b.en),
                       a.bound > b.bound ? a.bound : b.bound, &a, &b);
            merge_uses(&e, &cnd);
            return e;
        }
        }
    }
}

static const char *const PY_CMP[] = {"<", "<=", ">", ">=", "==", "!="};
static const char *const EN_CMP[] = {"<", "≤", ">", "≥", "=", "≠"};

static Ex gen_bool(Ctx *c, int depth) {
    for (;;) {
        int k = depth <= 0 ? rnd(2) : rnd(14);
        switch (k) {
        case 0: return chance(50) ? ex(sf("True"), sf("true"), 1) : ex(sf("False"), sf("false"), 1);
        case 1: {
            int v = pick_var(T_BOOL, false);
            if (v >= 0) return ex_var(v);
            continue;
        }
        case 2: case 3: {  /* a comparison, or a chain of two with a call in the middle (evaluated once) */
            Ex a = gen_int(c, depth - 1), b = gen_int(c, depth - 1);
            int op = rnd(6);
            if (k == 3) {
                Ex m = gen_int(c, depth - 1);
                int op2 = rnd(4);
                Ex e = ex2(sf("(%s %s tick(%s) %s %s)", a.py, PY_CMP[op2], m.py, PY_CMP[op], b.py),
                           sf("(%s %s tick(%s) %s %s)", a.en, EN_CMP[op2], m.en, EN_CMP[op], b.en), 1, &a, &b);
                merge_uses(&e, &m);
                return e;
            }
            return ex2(sf("(%s %s %s)", a.py, PY_CMP[op], b.py), sf("(%s %s %s)", a.en, EN_CMP[op], b.en), 1, &a, &b);
        }
        case 4: {
            Ex a = gen_float(c, depth - 1), b = gen_float(c, depth - 1);
            int op = rnd(4);
            return ex2(sf("(%s %s %s)", a.py, PY_CMP[op], b.py), sf("(%s %s %s)", a.en, EN_CMP[op], b.en), 1, &a, &b);
        }
        case 5: case 6: {  /* short-circuit: the right side prints when it runs */
            Ex a = gen_bool(c, depth - 1), b = gen_bool(c, depth - 1);
            const char *op = k == 5 ? "and" : "or";
            if (chance(40)) {
                Ex t = gen_int(c, 0);
                Ex e = ex2(sf("(%s %s (tick(%s) > 0))", a.py, op, t.py), sf("(%s %s (tick(%s) > 0))", a.en, op, t.en),
                           1, &a, &t);
                return e;
            }
            return ex2(sf("(%s %s %s)", a.py, op, b.py), sf("(%s %s %s)", a.en, op, b.en), 1, &a, &b);
        }
        case 7: {
            Ex a = gen_bool(c, depth - 1);
            return ex1(sf("(not %s)", a.py), sf("(not %s)", a.en), 1, &a);
        }
        case 8: {
            Ex a = gen_str(c, depth - 1), b = gen_str(c, depth - 1);
            int op = rnd(6);
            return ex2(sf("(%s %s %s)", a.py, PY_CMP[op], b.py), sf("(%s %s %s)", a.en, EN_CMP[op], b.en), 1, &a, &b);
        }
        case 9: {
            Ex a = gen_int(c, depth - 1), xs = gen_lint(c, depth - 1);
            bool neg = chance(30);
            return ex2(sf("(%s %s %s)", a.py, neg ? "not in" : "in", xs.py),
                       sf("(%s %s %s)", a.en, neg ? "is not in" : "is in", xs.en), 1, &a, &xs);
        }
        case 10: {
            Ex s = gen_str(c, depth - 1);
            const char *w = WORDS[rnd(WORD_COUNT)];
            if (chance(50)) return ex1(sf("(\"%s\" in %s)", w, s.py), sf("(\"%s\" is in %s)", w, s.en), 1, &s);
            const char *m = chance(50) ? "startswith" : "endswith";
            return ex1(sf("%s.%s(\"%s\")", s.py, m, w), sf("%s.%s(\"%s\")", s.en, m, w), 1, &s);
        }
        case 11: {
            int d = pick_var(T_DICT, false);
            if (d < 0) continue;
            Ex dv = ex_var(d);
            const char *w = WORDS[rnd(4)];
            return ex1(sf("(\"%s\" in %s)", w, dv.py), sf("(\"%s\" is in %s)", w, dv.en), 1, &dv);
        }
        case 12: {
            int s = pick_var(T_SET, false);
            if (s < 0) continue;
            Ex sv = ex_var(s), a = gen_int(c, 0);
            return ex2(sf("(%s in %s)", a.py, sv.py), sf("(%s is in %s)", a.en, sv.en), 1, &a, &sv);
        }
        case 13: {
            int o = pick_var(T_OPT, false);
            if (o < 0) continue;
            Ex ov = ex_var(o);
            if (chance(50)) return ex1(sf("(%s is None)", ov.py), sf("(%s is nothing)", ov.en), 1, &ov);
            return ex1(sf("(%s is not None)", ov.py), sf("(%s is not nothing)", ov.en), 1, &ov);
        }
        }
    }
}

static Ex str_literal(void) {
    const char *w = WORDS[rnd(WORD_COUNT)];
    return ex(sf("\"%s\"", w), sf("\"%s\"", w), 1);
}

static Ex gen_str(Ctx *c, int depth) {
    for (;;) {
        int k = depth <= 0 ? rnd(3) : rnd(15);
        switch (k) {
        case 0: case 1: return str_literal();
        case 2: {
            int v = pick_var(T_STR, false);
            if (v >= 0) return ex_var(v);
            return str_literal();
        }
        case 3: {
            Ex a = gen_str(c, depth - 1), b = gen_str(c, depth - 1);
            return ex2(sf("(%s + %s)", a.py, b.py), sf("(%s + %s)", a.en, b.en), 1, &a, &b);
        }
        case 4: {
            Ex a = gen_str(c, depth - 1);
            int n = rnd(4);
            return ex1(sf("(%s * %d)", a.py, n), sf("(%s × %d)", a.en, n), 1, &a);
        }
        case 5: {  /* a slice: characters from a + 1 to b */
            Ex a = gen_str(c, depth - 1);
            int lo = rnd(4), hi = lo + 1 + rnd(4);
            return ex1(sf("%s[%d:%d]", a.py, lo, hi), sf("(characters %d to %d of %s)", lo + 1, hi, a.en), 1, &a);
        }
        case 6: {
            Ex a = gen_str(c, depth - 1);
            static const char *const M[] = {"upper", "lower", "strip", "lstrip", "rstrip"};
            const char *m = M[rnd(5)];
            return ex1(sf("%s.%s()", a.py, m), sf("%s.%s()", a.en, m), 1, &a);
        }
        case 7: {
            Ex a = gen_str(c, depth - 1);
            const char *o = WORDS[rnd(5)], *n = WORDS[rnd(WORD_COUNT)];
            if (!*o) o = "a";
            return ex1(sf("%s.replace(\"%s\", \"%s\")", a.py, o, n), sf("%s.replace(\"%s\", \"%s\")", a.en, o, n), 1,
                       &a);
        }
        case 8: {
            int t = rnd(3);
            Ex a = t == 0 ? gen_int(c, depth - 1) : t == 1 ? gen_float(c, depth - 1) : gen_bool(c, depth - 1);
            return ex1(sf("str(%s)", a.py), sf("(%s as text)", a.en), 1, &a);
        }
        case 9: {  /* an f-string over names, so the target languages see plain interpolation */
            int iv = pick_var(T_INT, false), fv = pick_var(T_FLOAT, false), sv = pick_var(T_STR, false);
            Buf py = {0}, en = {0};
            Ex e = ex(NULL, NULL, 1);
            put(&py, "f\"");
            put(&en, "\"");
            int parts = 1 + rnd(3);
            for (int i = 0; i < parts; ++i) {
                const char *w = WORDS[rnd(4)];
                put(&py, w);
                put(&en, w);
                put(&py, " ");
                put(&en, " ");
                int which = rnd(3);
                if (which == 0 && iv >= 0) {
                    putf(&py, "{%s}", vars[iv].name);
                    putf(&en, "{*%s*}", vars[iv].name);
                    use_var(&e, iv);
                } else if (which == 1 && fv >= 0) {
                    int d = rnd(4);
                    putf(&py, "{%s:.%df}", vars[fv].name, d);
                    putf(&en, "{*%s* to %d decimal place%s}", vars[fv].name, d, d == 1 ? "" : "s");
                    use_var(&e, fv);
                } else if (sv >= 0) {
                    putf(&py, "{%s}", vars[sv].name);
                    putf(&en, "{*%s*}", vars[sv].name);
                    use_var(&e, sv);
                }
            }
            put(&py, "\"");
            put(&en, "\"");
            e.py = py.data;
            e.en = en.data;
            return e;
        }
        case 10: {
            Ex xs = gen_lstr(c, depth - 1);
            const char *sep = chance(50) ? ", " : "-";
            return ex1(sf("\"%s\".join(%s)", sep, xs.py), sf("\"%s\".join(%s)", sep, xs.en), 1, &xs);
        }
        case 11: {
            Ex cnd = gen_bool(c, depth - 1), a = gen_str(c, depth - 1), b = gen_str(c, depth - 1);
            Ex e = ex2(sf("(%s if %s else %s)", a.py, cnd.py, b.py), sf("(%s if %s, otherwise %s)", a.en, cnd.en, b.en),
                       1, &a, &b);
            merge_uses(&e, &cnd);
            return e;
        }
        case 12: {
            Ex a = gen_str(c, depth - 1), n = stored_int(c, depth - 1);
            return ex2(sf("label(%s, %s)", a.py, n.py), sf("label(%s, %s)", a.en, n.en), 1, &a, &n);
        }
        case 13: {
            int p = pick_var(T_POINT, false);
            if (p < 0) continue;
            Ex pv = ex_var(p);
            return ex1(sf("str(%s)", pv.py), sf("(%s as text)", pv.en), 1, &pv);
        }
        case 14: {
            int m = pick_var(T_MODE, false);
            if (m < 0) continue;
            Ex mv = ex_var(m);
            return ex1(sf("describe(%s)", mv.py), sf("describe(%s)", mv.en), 1, &mv);
        }
        }
    }
}

static Ex int_list_literal(Ctx *c) {
    Buf py = {0}, en = {0};
    Ex e = ex(NULL, NULL, 1);
    put(&py, "[");
    put(&en, "[");
    int n = 1 + rnd(4);   /* `[]` alone has no item type: only a typed declaration makes an empty list */
    for (int i = 0; i < n; ++i) {
        Ex x = stored_int(c, 1);
        merge_uses(&e, &x);
        putf(&py, "%s%s", i ? ", " : "", x.py);
        putf(&en, "%s%s", i ? ", " : "", x.en);
    }
    put(&py, "]");
    put(&en, "]");
    e.py = py.data;
    e.en = en.data;
    return e;
}

static Ex gen_lint(Ctx *c, int depth) {
    for (;;) {
        int k = depth <= 0 ? rnd(2) : rnd(8);
        switch (k) {
        case 0: return int_list_literal(c);
        case 1: {
            int v = pick_var(T_LINT, false);
            if (v >= 0) return ex_var(v);
            return int_list_literal(c);
        }
        case 2: {
            Ex a = gen_lint(c, depth - 1), b = gen_lint(c, depth - 1);
            return ex2(sf("(%s + %s)", a.py, b.py), sf("(%s + %s)", a.en, b.en), 1, &a, &b);
        }
        case 3: {
            Ex a = gen_lint(c, depth - 1);
            if (chance(50)) return ex1(sf("sorted(%s)", a.py), sf("sorted(%s)", a.en), 1, &a);
            return ex1(sf("sorted(%s, reverse=True)", a.py), sf("sorted(%s, reverse=true)", a.en), 1, &a);
        }
        case 4: case 5: {  /* a comprehension over a range or a list */
            char *x = fresh_name();
            int v = new_var(T_INT);
            strcpy(vars[v].name, x);
            Ex body, cond;
            bool filter = chance(50);
            Ex e = ex(NULL, NULL, 1);
            if (k == 4) {
                int lo = rnd(4), hi = lo + rnd(6);
                body = stored_int(c, depth - 1);
                cond = gen_bool(c, depth - 1);
                if (filter) {
                    e.py = sf("[%s for %s in range(%d, %d) if %s]", body.py, x, lo, hi, cond.py);
                    e.en = sf("(the list of %s for each *%s* from %d to %d where %s)", body.en, x, lo, hi - 1, cond.en);
                } else {
                    e.py = sf("[%s for %s in range(%d, %d)]", body.py, x, lo, hi);
                    e.en = sf("(the list of %s for each *%s* from %d to %d)", body.en, x, lo, hi - 1);
                }
            } else {
                vars[v].alive = false;
                Ex src = gen_lint(c, depth - 1);
                vars[v].alive = true;
                body = stored_int(c, depth - 1);
                cond = gen_bool(c, depth - 1);
                merge_uses(&e, &src);
                if (filter) {
                    e.py = sf("[%s for %s in %s if %s]", body.py, x, src.py, cond.py);
                    e.en = sf("(the list of %s for each *%s* in %s where %s)", body.en, x, src.en, cond.en);
                } else {
                    e.py = sf("[%s for %s in %s]", body.py, x, src.py);
                    e.en = sf("(the list of %s for each *%s* in %s)", body.en, x, src.en);
                }
            }
            vars[v].alive = false;
            for (int i = 0; i < body.use_count; ++i) if (body.uses[i] != v) use_var(&e, body.uses[i]);
            if (filter) for (int i = 0; i < cond.use_count; ++i) if (cond.uses[i] != v) use_var(&e, cond.uses[i]);
            return e;
        }
        case 6: {
            Ex a = gen_lint(c, depth - 1);
            int lo = rnd(3), hi = lo + 1 + rnd(3);
            return ex1(sf("%s[%d:%d]", a.py, lo, hi), sf("(items %d to %d of %s)", lo + 1, hi, a.en), 1, &a);
        }
        case 7: {
            int d = pick_var(T_DICT, false);
            if (d < 0) continue;
            Ex dv = ex_var(d);
            return ex1(sf("[%s[k] for k in sorted(%s.keys())]", dv.py, dv.py),
                       sf("`[%s[k] for k in sorted(%s.keys())]`", dv.py, dv.py), 1, &dv);
        }
        }
    }
}

static Ex gen_lstr(Ctx *c, int depth) {
    for (;;) {
        int k = depth <= 0 ? rnd(2) : rnd(5);
        switch (k) {
        case 0: {
            Buf py = {0};
            put(&py, "[");
            int n = 1 + rnd(4);
            for (int i = 0; i < n; ++i) putf(&py, "%s\"%s\"", i ? ", " : "", WORDS[rnd(WORD_COUNT)]);
            put(&py, "]");
            return ex(py.data, sf("%s", py.data), 1);
        }
        case 1: {
            int v = pick_var(T_LSTR, false);
            if (v >= 0) return ex_var(v);
            continue;
        }
        case 2: {
            Ex s = gen_str(c, depth - 1);
            const char *sep = chance(50) ? "-" : "a";
            if (chance(50)) return ex1(sf("%s.split()", s.py), sf("%s.split()", s.en), 1, &s);
            return ex1(sf("%s.split(\"%s\")", s.py, sep), sf("%s.split(\"%s\")", s.en, sep), 1, &s);
        }
        case 3: {
            Ex a = gen_lstr(c, depth - 1);
            if (chance(50)) return ex1(sf("sorted(%s)", a.py), sf("sorted(%s)", a.en), 1, &a);
            char *w = fresh_name();
            return ex1(sf("sorted(%s, key=lambda %s: len(%s))", a.py, w, w),
                       sf("sorted(%s, key=the function that maps *%s* to the length of *%s*)", a.en, w, w), 1, &a);
        }
        case 4: {
            int d = pick_var(T_DICT, false);
            if (d < 0) continue;
            Ex dv = ex_var(d);
            return ex1(sf("sorted(%s.keys())", dv.py), sf("sorted(%s.keys())", dv.en), 1, &dv);
        }
        }
    }
}

static Ex gen_dict(Ctx *c) {
    Buf py = {0}, en = {0};
    Ex e = ex(NULL, NULL, 1);
    put(&py, "{");
    put(&en, "{");
    int n = rnd(4);
    bool used[4] = {false, false, false, false};
    for (int i = 0; i < n; ++i) {
        int w = rnd(4);
        if (used[w]) continue;
        used[w] = true;
        Ex x = stored_int(c, 1);
        merge_uses(&e, &x);
        putf(&py, "%s\"%s\": %s", py.length > 1 ? ", " : "", WORDS[w], x.py);
        putf(&en, "%s\"%s\" ↦ %s", en.length > 1 ? ", " : "", WORDS[w], x.en);
    }
    put(&py, "}");
    put(&en, "}");
    e.py = py.data;
    e.en = en.data;
    return e;
}

static Ex gen_set(Ctx *c) {
    if (chance(20)) return ex(sf("set()"), sf("set()"), 1);
    Buf py = {0};
    put(&py, "{");
    int n = 1 + rnd(4);
    for (int i = 0; i < n; ++i) putf(&py, "%s%d", i ? ", " : "", rnd(10));
    put(&py, "}");
    Ex e = ex(py.data, sf("%s", py.data), 1);
    int s = pick_var(T_SET, false);
    if (s >= 0 && chance(50)) {
        Ex sv = ex_var(s);
        static const char *const OP[] = {"|", "&", "-"};
        const char *op = OP[rnd(3)];
        /* Sets have no English operators yet: the code escape. */
        return ex2(sf("(%s %s %s)", sv.py, op, e.py), sf("`(%s %s %s)`", sv.py, op, e.py), 1, &sv, &e);
    }
    (void)c;
    return e;
}

static Ex gen(Ctx *c, Type type, int depth) {
    switch (type) {
    case T_INT: return stored_int(c, depth);
    case T_FLOAT: return gen_float(c, depth);
    case T_BOOL: return gen_bool(c, depth);
    case T_STR: return gen_str(c, depth);
    case T_LINT: return gen_lint(c, depth);
    case T_LSTR: return gen_lstr(c, depth);
    case T_DICT: return gen_dict(c);
    case T_SET: return gen_set(c);
    case T_OPT: {
        if (chance(40)) return ex(sf("None"), sf("nothing"), 1);
        return stored_int(c, depth);
    }
    case T_POINT: {
        Ex a = stored_int(c, depth), b = stored_int(c, depth);
        return ex2(sf("Point(%s, %s)", a.py, b.py), sf("Point(%s, %s)", a.en, b.en), 1, &a, &b);
    }
    case T_COUNTER: return ex(sf("Counter()"), sf("Counter()"), 1);
    case T_MODE: {
        static const char *const M[] = {"Mode.FAST", "Mode.SLOW", "Mode.OFF"};
        const char *m = M[rnd(3)];
        return ex(sf("%s", m), sf("%s", m), 1);
    }
    case T_FN: {
        Ex a = stored_int(c, 0);
        return ex1(sf("adder(%s)", a.py), sf("adder(%s)", a.en), 1, &a);
    }
    case T_PAIR: {
        Ex a = stored_int(c, depth);
        return ex1(sf("split_pair(%s)", a.py), sf("split pair(%s)", a.en), 1, &a);
    }
    default: break;
    }
    exit(3);
}

/* ---------------------------------------------------------------- statements */

/* A statement: one or more clauses (if / elif / else, try / except), each a head line and a body. */
typedef struct Stmt Stmt;
typedef struct {
    char *py, *en;   /* the head; a clause with a body ends in ':' */
    Stmt **body;
    int body_count, body_capacity;
    bool block;
    Stmt **tail;     /* statements that always end the body (a while loop's step), never dropped */
    int tail_count;
} Clause;

struct Stmt {
    int id;
    Clause clauses[4];
    int clause_count;
    int defs[4], def_count;
    int uses[128], use_count;
};

#define MAX_STMTS 8192
static Stmt *all_stmts[MAX_STMTS];
static int stmt_count;

static Stmt *new_stmt(void) {
    Stmt *s = calloc(1, sizeof *s);
    if (!s || stmt_count == MAX_STMTS) exit(3);
    s->id = -1;
    all_stmts[stmt_count++] = s;
    return s;
}

static void stmt_uses(Stmt *s, const Ex *e) {
    for (int i = 0; i < e->use_count; ++i) {
        if (s->use_count < 128) s->uses[s->use_count++] = e->uses[i];
    }
}

static Clause *add_clause(Stmt *s, char *py, char *en, bool block) {
    Clause *c = &s->clauses[s->clause_count++];
    c->py = py;
    c->en = en;
    c->block = block;
    return c;
}

static Stmt *simple(char *py, char *en) {
    Stmt *s = new_stmt();
    add_clause(s, py, en, false);
    return s;
}

static void add_body(Clause *c, Stmt *s) {
    if (c->body_count == c->body_capacity) {
        c->body_capacity = c->body_capacity ? c->body_capacity * 2 : 8;
        c->body = realloc(c->body, sizeof *c->body * (size_t)c->body_capacity);
        if (!c->body) exit(3);
    }
    c->body[c->body_count++] = s;
}

typedef struct {
    Ctx ctx;
    int loop;            /* 0: none, 1: a for loop (continue allowed), 2: a while loop (break only) */
    const char *loop_var;
    bool no_jump;        /* inside a try body: no return, break or continue */
    Type returns;        /* in a function: its return type, or T_COUNT for none */
    int depth;
} Where;

static int budget;

static void gen_block(Where *w, Clause *into, int count);

/* Marks variables declared from `mark` on as out of scope. */
static void scope_end(int mark) {
    for (int i = mark; i < var_count; ++i) vars[i].alive = false;
}

static Stmt *declare(Where *w) {
    static const Type DECLARABLE[] = {T_INT, T_INT, T_INT, T_FLOAT, T_FLOAT, T_BOOL, T_STR, T_STR, T_LINT, T_LINT,
                                      T_LSTR, T_DICT, T_SET, T_OPT, T_POINT, T_COUNTER, T_MODE, T_FN, T_PAIR};
    Type t = DECLARABLE[rnd((int)(sizeof DECLARABLE / sizeof DECLARABLE[0]))];
    if (t == T_PAIR) {  /* unpacking */
        Ex e = gen(&w->ctx, T_PAIR, 2);
        int a = new_var(T_INT), b = new_var(T_STR);
        Stmt *s = simple(sf("%s, %s = %s", vars[a].name, vars[b].name, e.py),
                         sf("Let *%s*, *%s* be %s.", vars[a].name, vars[b].name, e.en));
        stmt_uses(s, &e);
        s->defs[s->def_count++] = a;
        s->defs[s->def_count++] = b;
        return s;
    }
    Ex e = gen(&w->ctx, t, 2);
    if ((t == T_LINT || t == T_LSTR) && chance(15)) e = ex(sf("[]"), sf("[]"), 1);
    if ((t == T_LINT || t == T_LSTR || t == T_DICT || t == T_SET) && e.use_count == 1 &&
        strcmp(e.py, vars[e.uses[0]].name) == 0) {
        /* Storing an existing collection needs copy(): Algodown never shares one implicitly. */
        e.py = sf("copy(%s)", e.py);
        e.en = sf("(a copy of %s)", e.en);
    }
    int v = new_var(t);
    vars[v].frozen = chance(30) || t == T_FN || t == T_POINT || t == T_MODE;
    bool typed = t == T_OPT || t == T_SET || t == T_DICT || t == T_LINT || t == T_LSTR || chance(15);
    Stmt *s;
    if (typed) {
        s = simple(sf("%s: %s = %s", vars[v].name, PY_TYPE[t], e.py),
                   sf("Let *%s*, %s, be %s.", vars[v].name, EN_TYPE[t], e.en));
    } else {
        s = simple(sf("%s = %s", vars[v].name, e.py), sf("Let *%s* be %s.", vars[v].name, e.en));
    }
    stmt_uses(s, &e);
    s->defs[s->def_count++] = v;
    return s;
}

static Stmt *print_stmt(Where *w) {
    static const Type PRINTABLE[] = {T_INT, T_INT, T_FLOAT, T_FLOAT, T_BOOL, T_STR, T_STR, T_LINT, T_LSTR};
    Buf py = {0}, en = {0};
    Stmt *s = new_stmt();
    int n = 1 + rnd(3);
    put(&py, "print(");
    put(&en, "Print ");
    for (int i = 0; i < n; ++i) {
        Ex e;
        int pick = rnd(10);
        int v = -1;
        if (pick == 0) v = pick_var(T_DICT, false);
        if (pick == 1) v = pick_var(T_OPT, false);
        if (pick == 2) v = pick_var(T_POINT, false);
        if (pick == 3) v = pick_var(T_COUNTER, false);
        if (pick == 4) v = pick_var(T_MODE, false);
        if (v >= 0) e = ex_var(v);
        else e = gen(&w->ctx, PRINTABLE[rnd((int)(sizeof PRINTABLE / sizeof PRINTABLE[0]))], 2);
        putf(&py, "%s%s", i ? ", " : "", e.py);
        putf(&en, "%s%s", i ? ", " : "", e.en);
        stmt_uses(s, &e);
    }
    put(&py, ")");
    put(&en, ".");
    add_clause(s, py.data, en.data, false);
    return s;
}

static Stmt *assign(Where *w) {
    int k = rnd(10);
    if (k < 4) {
        int v = pick_var(T_INT, true);
        if (v < 0) return NULL;
        Ex cur = ex_var(v);
        if (chance(40)) {
            Ex e = gen_int(&w->ctx, 1);
            if (e.bound > 1000) return NULL;
            Stmt *s = simple(sf("%s = (%s + %s) %% 1000", vars[v].name, vars[v].name, e.py),
                             sf("Set *%s* to (*%s* + %s) mod 1000.", vars[v].name, vars[v].name, e.en));
            stmt_uses(s, &e);
            stmt_uses(s, &cur);
            return s;
        }
        Ex e = stored_int(&w->ctx, 2);
        Stmt *s = simple(sf("%s = %s", vars[v].name, e.py), sf("Set *%s* to %s.", vars[v].name, e.en));
        stmt_uses(s, &e);
        stmt_uses(s, &cur);
        return s;
    }
    if (k == 4) {  /* augmented, then wrapped */
        int v = pick_var(T_INT, true);
        if (v < 0) return NULL;
        Ex cur = ex_var(v);
        int n = rnd(9) + 1;
        Stmt *s = new_stmt();
        if (chance(50)) {
            add_clause(s, sf("%s += %d", vars[v].name, n), sf("Increase *%s* by %d.", vars[v].name, n), false);
        } else {
            add_clause(s, sf("%s *= %d", vars[v].name, n), sf("Multiply *%s* by %d.", vars[v].name, n), false);
        }
        stmt_uses(s, &cur);
        Stmt *wrap = simple(sf("%s %%= 1000", vars[v].name), sf("Reduce *%s* mod 1000.", vars[v].name));
        (void)wrap;
        /* Keep both as one statement: the second line is the first clause's tail. */
        Clause *c = &s->clauses[0];
        c->tail = malloc(sizeof *c->tail);
        c->tail[0] = wrap;
        c->tail_count = 1;
        return s;
    }
    if (k == 5) {
        int v = pick_var(T_FLOAT, true);
        if (v < 0) return NULL;
        Ex cur = ex_var(v), e = gen_float(&w->ctx, 2);
        Stmt *s = simple(sf("%s = %s", vars[v].name, e.py), sf("Set *%s* to %s.", vars[v].name, e.en));
        stmt_uses(s, &e);
        stmt_uses(s, &cur);
        return s;
    }
    if (k == 6) {
        int v = pick_var(T_STR, true);
        if (v < 0) return NULL;
        Ex cur = ex_var(v), e = gen_str(&w->ctx, 2);
        Stmt *s = simple(sf("%s = (%s + %s)[:12]", vars[v].name, vars[v].name, e.py),
                         sf("Set *%s* to `(%s + %s)[:12]`.", vars[v].name, vars[v].name, e.py));
        /* The English names the code form here: there is no English for an open-ended slice of an expression. */
        stmt_uses(s, &e);
        stmt_uses(s, &cur);
        if (strchr(e.py, '`')) return NULL;
        return s;
    }
    if (k == 7) {
        int v = pick_var(T_OPT, true);
        if (v < 0) return NULL;
        Ex cur = ex_var(v), e = gen(&w->ctx, T_OPT, 2);
        Stmt *s = simple(sf("%s = %s", vars[v].name, e.py), sf("Set *%s* to %s.", vars[v].name, e.en));
        stmt_uses(s, &e);
        stmt_uses(s, &cur);
        return s;
    }
    if (k == 8) {
        int v = pick_var(T_DICT, true);
        if (v < 0) return NULL;
        Ex cur = ex_var(v), e = stored_int(&w->ctx, 2);
        const char *key = WORDS[rnd(4)];
        Stmt *s = simple(sf("%s[\"%s\"] = %s", vars[v].name, key, e.py),
                         sf("Set the value for \"%s\" in *%s* to %s.", key, vars[v].name, e.en));
        stmt_uses(s, &e);
        stmt_uses(s, &cur);
        return s;
    }
    int v = pick_var(T_BOOL, true);
    if (v < 0) return NULL;
    Ex cur = ex_var(v), e = gen_bool(&w->ctx, 2);
    Stmt *s = simple(sf("%s = %s", vars[v].name, e.py), sf("Set *%s* to %s.", vars[v].name, e.en));
    stmt_uses(s, &e);
    stmt_uses(s, &cur);
    return s;
}

static Stmt *collection_op(Where *w) {
    int k = rnd(9);
    if (k <= 4) {
        int v = pick_var(T_LINT, true);
        if (v < 0) return NULL;
        Ex cur = ex_var(v);
        vars[v].alive = false;   /* a list a call changes can't be read in the same statement */
        Stmt *s;
        if (k <= 1) {
            Ex e = stored_int(&w->ctx, 2);
            s = simple(sf("%s.append(%s)", vars[v].name, e.py), sf("Append %s to *%s*.", e.en, vars[v].name));
            stmt_uses(s, &e);
        } else if (k == 2) {
            s = chance(50) ? simple(sf("%s.sort()", vars[v].name), sf("Sort *%s*.", vars[v].name))
                           : simple(sf("%s.reverse()", vars[v].name), sf("Reverse *%s*.", vars[v].name));
        } else if (k == 3) {
            Ex e = stored_int(&w->ctx, 1);
            int at = rnd(3);
            s = simple(sf("%s.insert(%d, %s)", vars[v].name, at, e.py),
                       sf("Insert %s into *%s* at position %d.", e.en, vars[v].name, at + 1));
            stmt_uses(s, &e);
        } else {  /* pop, guarded */
            s = new_stmt();
            Clause *c = add_clause(s, sf("if len(%s) > 0:", vars[v].name),
                                   sf("If the length of *%s* > 0:", vars[v].name), true);
            Stmt *pop = simple(sf("print(\"popped\", %s.pop())", vars[v].name),
                               sf("Print \"popped\", *%s*.pop().", vars[v].name));
            pop->use_count = 0;
            c->tail = malloc(sizeof *c->tail);
            c->tail[0] = pop;
            c->tail_count = 1;
        }
        vars[v].alive = true;
        stmt_uses(s, &cur);
        return s;
    }
    if (k == 5) {
        int v = pick_var(T_LSTR, true);
        if (v < 0) return NULL;
        Ex cur = ex_var(v);
        const char *word = WORDS[rnd(WORD_COUNT)];
        Stmt *s = simple(sf("%s.append(\"%s\")", vars[v].name, word), sf("Append \"%s\" to *%s*.", word, vars[v].name));
        stmt_uses(s, &cur);
        return s;
    }
    if (k == 6) {
        int v = pick_var(T_SET, true);
        if (v < 0) return NULL;
        Ex cur = ex_var(v);
        int x = rnd(10);
        Stmt *s = chance(70) ? simple(sf("%s.add(%d)", vars[v].name, x), sf("Add %d to *%s*.", x, vars[v].name))
                             : simple(sf("%s.discard(%d)", vars[v].name, x), sf("Discard %d from *%s*.", x, vars[v].name));
        stmt_uses(s, &cur);
        return s;
    }
    if (k == 7) {
        int v = pick_var(T_COUNTER, false);
        if (v < 0) return NULL;
        vars[v].alive = false;
        Ex cur = ex_var(v), e = gen_str(&w->ctx, 1);
        vars[v].alive = true;
        Stmt *s = simple(sf("%s.add(%s)", vars[v].name, e.py), sf("Call *%s*.add(%s).", vars[v].name, e.en));
        stmt_uses(s, &e);
        stmt_uses(s, &cur);
        return s;
    }
    int v = pick_var(T_LINT, true);
    if (v < 0) return NULL;
    vars[v].alive = false;
    Ex cur = ex_var(v), e = stored_int(&w->ctx, 1);
    vars[v].alive = true;
    Stmt *s = simple(sf("fill(%s, %s)", vars[v].name, e.py), sf("Call fill(*%s*, %s).", vars[v].name, e.en));
    stmt_uses(s, &e);
    stmt_uses(s, &cur);
    return s;
}

static Stmt *if_stmt(Where *w) {
    Stmt *s = new_stmt();
    Ex c0 = gen_bool(&w->ctx, 2);
    stmt_uses(s, &c0);
    Clause *c = add_clause(s, sf("if %s:", c0.py), sf("If %s:", c0.en), true);
    int mark = var_count;
    gen_block(w, c, 1 + rnd(3));
    scope_end(mark);
    int more = rnd(3);
    for (int i = 0; i < more && s->clause_count < 3; ++i) {
        Ex ci = gen_bool(&w->ctx, 2);
        stmt_uses(s, &ci);
        c = add_clause(s, sf("elif %s:", ci.py), sf("Otherwise, if %s:", ci.en), true);
        mark = var_count;
        gen_block(w, c, 1 + rnd(2));
        scope_end(mark);
    }
    if (chance(50)) {
        c = add_clause(s, sf("else:"), sf("Otherwise:"), true);
        mark = var_count;
        gen_block(w, c, 1 + rnd(2));
        scope_end(mark);
    }
    return s;
}

static Stmt *for_stmt(Where *w) {
    Stmt *s = new_stmt();
    int k = rnd(5);
    int mark = var_count;
    Clause *c;
    Where inner = *w;
    inner.loop = 1;
    if (k <= 1) {
        int v = new_var(T_INT);
        vars[v].frozen = true;
        int lo = rnd(5) - 2, n = rnd(6), step = 1 + (chance(30) ? rnd(3) : 0);
        bool down = chance(25);
        if (down) {
            int hi = lo + n;
            c = add_clause(s, sf("for %s in range(%d, %d, -%d):", vars[v].name, hi, lo - 1, step),
                           step == 1 ? sf("For *%s* from %d down to %d:", vars[v].name, hi, lo)
                                     : sf("For *%s* from %d down to %d in steps of %d:", vars[v].name, hi, lo, step),
                           true);
        } else {
            c = add_clause(s, sf("for %s in range(%d, %d, %d):", vars[v].name, lo, lo + n, step),
                           step == 1 ? sf("For *%s* from %d to %d:", vars[v].name, lo, lo + n - 1)
                                     : sf("For *%s* from %d to %d in steps of %d:", vars[v].name, lo, lo + n - 1, step),
                           true);
        }
        inner.loop_var = vars[v].name;
    } else if (k == 2) {
        Ex src = gen_lint(&w->ctx, 1);
        int v = new_var(T_INT);
        vars[v].frozen = true;
        stmt_uses(s, &src);
        c = add_clause(s, sf("for %s in %s:", vars[v].name, src.py), sf("For each *%s* in %s:", vars[v].name, src.en),
                       true);
        inner.loop_var = vars[v].name;
    } else if (k == 3) {
        Ex src = gen_str(&w->ctx, 1);
        int v = new_var(T_STR);
        vars[v].frozen = true;
        stmt_uses(s, &src);
        c = add_clause(s, sf("for %s in %s:", vars[v].name, src.py), sf("For each *%s* in %s:", vars[v].name, src.en),
                       true);
        inner.loop_var = vars[v].name;
    } else {
        int d = pick_var(T_DICT, false);
        if (d < 0) return NULL;
        Ex dv = ex_var(d);
        stmt_uses(s, &dv);
        int kv = new_var(T_STR), vv = new_var(T_INT);
        vars[kv].frozen = vars[vv].frozen = true;
        vars[d].alive = false;   /* not changed while it is looped over */
        c = add_clause(s, sf("for %s, %s in %s.items():", vars[kv].name, vars[vv].name, vars[d].name),
                       sf("For each *%s*, *%s* in *%s*.items():", vars[kv].name, vars[vv].name, vars[d].name), true);
        inner.loop_var = NULL;
        inner.loop = 3;
        gen_block(&inner, c, 1 + rnd(3));
        vars[d].alive = true;
        scope_end(mark);
        return s;
    }
    gen_block(&inner, c, 1 + rnd(3));
    scope_end(mark);
    return s;
}

static Stmt *while_stmt(Where *w) {
    /* A counter declared just before, and a step that always ends the body: the loop ends. */
    int counter = new_var(T_INT);
    Stmt *decl = simple(sf("%s = 0", vars[counter].name), sf("Let *%s* be 0.", vars[counter].name));
    decl->defs[decl->def_count++] = counter;
    vars[counter].frozen = true;   /* only the loop's own step changes it */
    Stmt *s = new_stmt();
    Ex cond = gen_bool(&w->ctx, 1);
    int limit = 1 + rnd(5);
    s->uses[s->use_count++] = counter;
    stmt_uses(s, &cond);
    Clause *c = add_clause(s, sf("while %s < %d and %s:", vars[counter].name, limit, cond.py),
                           sf("While *%s* < %d and %s:", vars[counter].name, limit, cond.en), true);
    c->tail = malloc(sizeof *c->tail);
    c->tail[0] = simple(sf("%s += 1", vars[counter].name), sf("Increase *%s* by 1.", vars[counter].name));
    c->tail_count = 1;
    Where inner = *w;
    inner.loop = 2;
    int mark = var_count;
    gen_block(&inner, c, 1 + rnd(3));
    scope_end(mark);
    /* The declaration and the loop are one statement to the shrinker. */
    Stmt *both = new_stmt();
    Clause *first = add_clause(both, decl->clauses[0].py, decl->clauses[0].en, false);
    first->tail = malloc(sizeof *first->tail);
    first->tail[0] = s;
    first->tail_count = 1;
    both->defs[both->def_count++] = counter;
    for (int i = 0; i < s->use_count; ++i)
        if (s->uses[i] != counter) both->uses[both->use_count++] = s->uses[i];
    return both;
}

static Stmt *try_stmt(Where *w) {
    Stmt *s = new_stmt();
    Clause *body = add_clause(s, sf("try:"), sf("Try:"), true);
    Where inner = *w;
    inner.ctx.in_try = true;
    inner.no_jump = true;
    int mark = var_count;
    gen_block(&inner, body, 1 + rnd(3));
    if (chance(50)) {
        Ex c = gen_bool(&inner.ctx, 1);
        Ex v = stored_int(&inner.ctx, 0);
        Stmt *raise = new_stmt();
        stmt_uses(raise, &c);
        stmt_uses(raise, &v);
        Clause *rc = add_clause(raise, sf("if %s:", c.py), sf("If %s:", c.en), true);
        rc->tail = malloc(sizeof *rc->tail);
        int t = new_var(T_INT);
        rc->tail[0] = simple(sf("raise Error(f\"stopped at {%s}\")", vars[t].name),
                             sf("Stop with the error \"stopped at {*%s*}\".", vars[t].name));
        /* Name the value first: an f-string interpolates names. */
        Stmt *name = simple(sf("%s = %s", vars[t].name, v.py), sf("Let *%s* be %s.", vars[t].name, v.en));
        Stmt **tail = malloc(sizeof *tail * 2);
        tail[0] = name;
        tail[1] = rc->tail[0];
        rc->tail = tail;
        rc->tail_count = 2;
        vars[t].alive = false;
        add_body(body, raise);
    }
    scope_end(mark);
    int e = new_var(T_STR);
    Clause *handler = add_clause(s, sf("except Error as %s:", vars[e].name),
                                 sf("If that fails with error *%s*:", vars[e].name), true);
    handler->tail = malloc(sizeof *handler->tail);
    handler->tail[0] = simple(sf("print(\"caught:\", %s.message)", vars[e].name),
                              sf("Print \"caught:\", the *message* of *%s*.", vars[e].name));
    handler->tail_count = 1;
    vars[e].alive = false;
    return s;
}

static Stmt *match_stmt(Where *w) {
    int m = pick_var(T_MODE, false);
    if (m < 0) return NULL;
    Ex mv = ex_var(m);
    Stmt *s = new_stmt();
    stmt_uses(s, &mv);
    Clause *head = add_clause(s, sf("match %s:", vars[m].name), sf("Depending on *%s*:", vars[m].name), true);
    /* The cases are the head's fixed body. */
    static const char *const M[] = {"Mode.FAST", "Mode.SLOW", "Mode.OFF"};
    int cases = 2 + rnd(2);
    head->tail = malloc(sizeof *head->tail * 4);
    for (int i = 0; i < cases; ++i) {
        bool last = i == cases - 1;
        Stmt *cs = new_stmt();
        Clause *cc = add_clause(cs, last && cases < 3 ? sf("case _:") : sf("case %s:", M[i]),
                                last && cases < 3 ? sf("In case anything else:") : sf("In case %s:", M[i]), true);
        Where inner = *w;
        int mark = var_count;
        gen_block(&inner, cc, 1);
        scope_end(mark);
        head->tail[head->tail_count++] = cs;
    }
    return s;
}

static Stmt *jump(Where *w) {
    if (w->no_jump || !w->loop) return NULL;
    Ex c = gen_bool(&w->ctx, 1);
    Stmt *s = new_stmt();
    stmt_uses(s, &c);
    Clause *cl = add_clause(s, sf("if %s:", c.py), sf("If %s:", c.en), true);
    cl->tail = malloc(sizeof *cl->tail);
    if (w->loop == 1 && w->loop_var && chance(50)) {
        cl->tail[0] = simple(sf("continue"), sf("Go on to the next *%s*.", w->loop_var));
    } else {
        cl->tail[0] = simple(sf("break"), sf("Stop the loop."));
    }
    cl->tail_count = 1;
    return s;
}

static Stmt *gen_stmt(Where *w) {
    for (int attempt = 0; attempt < 20; ++attempt) {
        int k = rnd(100);
        Stmt *s = NULL;
        bool nest = w->depth < 3 && budget > 0;
        if (k < 22) s = declare(w);
        else if (k < 42) s = print_stmt(w);
        else if (k < 55) s = assign(w);
        else if (k < 65) s = collection_op(w);
        else if (k < 72 && nest) { w->depth++; budget -= 4; s = if_stmt(w); w->depth--; }
        else if (k < 79 && nest) { w->depth++; budget -= 4; s = for_stmt(w); w->depth--; }
        else if (k < 83 && nest) { w->depth++; budget -= 4; s = while_stmt(w); w->depth--; }
        else if (k < 88 && nest && !w->ctx.in_try) { w->depth++; budget -= 4; s = try_stmt(w); w->depth--; }
        else if (k < 91 && nest) { w->depth++; budget -= 3; s = match_stmt(w); w->depth--; }
        else if (k < 95) s = jump(w);
        if (s) {
            budget--;
            return s;
        }
    }
    return print_stmt(w);
}

static void gen_block(Where *w, Clause *into, int count) {
    for (int i = 0; i < count; ++i) add_body(into, gen_stmt(w));
}

/* ---------------------------------------------------------------- dropping (for the shrinker) */

static bool *dropped;

static void number_stmts(Stmt *s, int *next);

static void number_clause(Clause *c, int *next) {
    for (int i = 0; i < c->body_count; ++i) number_stmts(c->body[i], next);
    for (int i = 0; i < c->tail_count; ++i) {
        Stmt *t = c->tail[i];
        for (int j = 0; j < t->clause_count; ++j) number_clause(&t->clauses[j], next);
    }
}

static void number_stmts(Stmt *s, int *next) {
    s->id = (*next)++;
    for (int i = 0; i < s->clause_count; ++i) number_clause(&s->clauses[i], next);
}

/* Drops every statement that reads a variable a dropped statement declared, until nothing changes. */
static void close_drops(Stmt **order, int count) {
    bool *dead_var = calloc((size_t)var_count + 1, 1);
    bool changed = true;
    while (changed) {
        changed = false;
        for (int i = 0; i < count; ++i) {
            Stmt *s = order[i];
            if (dropped[s->id]) {
                for (int d = 0; d < s->def_count; ++d) {
                    if (!dead_var[s->defs[d]]) {
                        dead_var[s->defs[d]] = true;
                        changed = true;
                    }
                }
                continue;
            }
            for (int u = 0; u < s->use_count; ++u) {
                if (dead_var[s->uses[u]]) {
                    dropped[s->id] = true;
                    changed = true;
                    break;
                }
            }
        }
    }
    free(dead_var);
}

static void collect(Stmt *s, Stmt **order, int *count);

static void collect_clause(Clause *c, Stmt **order, int *count) {
    for (int i = 0; i < c->body_count; ++i) collect(c->body[i], order, count);
    for (int i = 0; i < c->tail_count; ++i) {
        Stmt *t = c->tail[i];
        for (int j = 0; j < t->clause_count; ++j) collect_clause(&t->clauses[j], order, count);
    }
}

static void collect(Stmt *s, Stmt **order, int *count) {
    order[(*count)++] = s;
    for (int i = 0; i < s->clause_count; ++i) collect_clause(&s->clauses[i], order, count);
}

/* ---------------------------------------------------------------- rendering */

static void render_py(Buf *b, Stmt *s, int indent);
static void render_en(Buf *b, Stmt *s, int indent, int *number);

static void render_py_body(Buf *b, Clause *c, int indent) {
    size_t before = b->length;
    for (int i = 0; i < c->body_count; ++i) render_py(b, c->body[i], indent);
    for (int i = 0; i < c->tail_count; ++i) render_py(b, c->tail[i], indent);
    if (b->length == before) putf(b, "%*spass\n", indent, "");
}

static void render_py(Buf *b, Stmt *s, int indent) {
    if (s->id >= 0 && dropped[s->id]) return;
    for (int i = 0; i < s->clause_count; ++i) {
        Clause *c = &s->clauses[i];
        putf(b, "%*s%s\n", indent, "", c->py);
        if (c->block) {
            render_py_body(b, c, indent + 4);
        } else {
            for (int t = 0; t < c->tail_count; ++t) render_py(b, c->tail[t], indent);
        }
    }
}

static void render_en_body(Buf *b, Clause *c, int indent) {
    int number = 1;
    size_t before = b->length;
    for (int i = 0; i < c->body_count; ++i) render_en(b, c->body[i], indent, &number);
    for (int i = 0; i < c->tail_count; ++i) render_en(b, c->tail[i], indent, &number);
    if (b->length == before) putf(b, "%*s1. Do nothing.\n", indent, "");
}

static int number_width(int n) { return n >= 10 ? 4 : 3; }

static void render_en(Buf *b, Stmt *s, int indent, int *number) {
    if (s->id >= 0 && dropped[s->id]) return;
    for (int i = 0; i < s->clause_count; ++i) {
        Clause *c = &s->clauses[i];
        int n = (*number)++;
        putf(b, "%*s%d. %s\n", indent, "", n, c->en);
        if (c->block) {
            render_en_body(b, c, indent + number_width(n));
        } else {
            for (int t = 0; t < c->tail_count; ++t) render_en(b, c->tail[t], indent, number);
        }
    }
}

/* ---------------------------------------------------------------- the fixed parts: functions and types */

typedef struct {
    const char *py_head;     /* def line */
    Type params[3];
    const char *names[3];
    int param_count;
    Type returns;            /* T_COUNT: None */
    bool mutates_first;
    const char *en_name;
    const char *en_returns;
} FuncShape;

static const FuncShape FUNCS[] = {
    {"def tick(x: int) -> int:", {T_INT}, {"x"}, 1, T_INT, false, "tick", "Gives a whole number."},
    {"def combine(a: int, b: int) -> int:", {T_INT, T_INT}, {"a", "b"}, 2, T_INT, false, "combine",
     "Gives a whole number."},
    {"def check(x: int) -> int:", {T_INT}, {"x"}, 1, T_INT, false, "check", "Gives a whole number."},
    {"def label(s: str, n: int) -> str:", {T_STR, T_INT}, {"s", "n"}, 2, T_STR, false, "label", "Gives text."},
    {"def adder(n: int) -> Callable[[int], int]:", {T_INT}, {"n"}, 1, T_FN, false, "adder",
     "Gives a function from whole number to whole number."},
    {"def twice(f: Callable[[int], int], x: int) -> int:", {T_FN, T_INT}, {"f", "x"}, 2, T_INT, false, "twice",
     "Gives a whole number."},
    {"def fill(xs: Mut[list[int]], k: int) -> None:", {T_LINT, T_INT}, {"xs", "k"}, 2, T_COUNT, true, "fill",
     "Gives nothing."},
    {"def steps(n: int) -> int:", {T_INT}, {"n"}, 1, T_INT, false, "steps", "Gives a whole number."},
    {"def split_pair(n: int) -> tuple[int, str]:", {T_INT}, {"n"}, 1, T_PAIR, false, "split pair",
     "Gives a pair of whole number and text."},
    {"def describe(m: Mode) -> str:", {T_MODE}, {"m"}, 1, T_STR, false, "describe", "Gives text."},
};
#define FUNC_COUNT (int)(sizeof FUNCS / sizeof FUNCS[0])

typedef struct {
    Stmt *body[64];
    int count;
} FuncBody;

static FuncBody func_bodies[FUNC_COUNT];

/* The fixed statements of a function, with a random middle where the shape allows one. */
static void gen_function(int f) {
    FuncBody *fb = &func_bodies[f];
    int mark = var_count;
    int p[3];
    for (int i = 0; i < FUNCS[f].param_count; ++i) {
        p[i] = new_var(FUNCS[f].params[i]);
        strcpy(vars[p[i]].name, FUNCS[f].names[i]);
        vars[p[i]].frozen = FUNCS[f].params[i] != T_INT;
    }
    Where w;
    memset(&w, 0, sizeof w);
    w.ctx.in_function = true;
    w.returns = FUNCS[f].returns;
    const char *name = FUNCS[f].names[0];
    (void)name;
    switch (f) {
    case 0:   /* tick: prints, so the order and count of calls shows */
        fb->body[fb->count++] = simple(sf("print(\"tick\", x)"), sf("Print \"tick\", *x*."));
        fb->body[fb->count++] = simple(sf("return x"), sf("Return *x*."));
        break;
    case 1: { /* combine: a random int expression of a and b */
        budget = 6;
        int extra = rnd(3);
        for (int i = 0; i < extra; ++i) fb->body[fb->count++] = gen_stmt(&w);
        Ex e = stored_int(&w.ctx, 3);
        fb->body[fb->count++] = simple(sf("return %s", e.py), sf("Return %s.", e.en));
        break;
    }
    case 2: { /* check: raises above a limit */
        int limit = rnd(800);
        Stmt *s = new_stmt();
        Clause *c = add_clause(s, sf("if x > %d:", limit), sf("If *x* > %d:", limit), true);
        c->tail = malloc(sizeof *c->tail);
        c->tail[0] = simple(sf("raise Error(f\"too big: {x}\")"), sf("Stop with the error \"too big: {*x*}\"."));
        c->tail_count = 1;
        fb->body[fb->count++] = s;
        fb->body[fb->count++] = simple(sf("return x * 2"), sf("Return *x* × 2."));
        break;
    }
    case 3: { /* label: text work with a loop */
        int r = new_var(T_STR);
        strcpy(vars[r].name, "out");
        fb->body[fb->count++] = simple(sf("out = \"\""), sf("Let *out* be \"\"."));
        Stmt *loop = new_stmt();
        int i = new_var(T_INT);
        strcpy(vars[i].name, "i");
        Clause *c = add_clause(loop, sf("for i in range(n %% 4):"), sf("For *i* from 0 to (*n* mod 4) - 1:"), true);
        c->tail = malloc(sizeof *c->tail);
        c->tail[0] = simple(sf("out = out + s[i:i + 2] + str(i)"),
                            sf("Set *out* to *out* + `s[i:i + 2]` + (*i* as text)."));
        c->tail_count = 1;
        fb->body[fb->count++] = loop;
        fb->body[fb->count++] = simple(sf("return out + \"/\" + s.upper()"), sf("Return *out* + \"/\" + *s*.upper()."));
        break;
    }
    case 4:   /* adder: a closure over its parameter */
        fb->body[fb->count++] = simple(sf("return lambda y: y + n"),
                                       sf("Return the function that maps *y* to *y* + *n*."));
        break;
    case 5:   /* twice: calls a function value */
        fb->body[fb->count++] = simple(sf("return f(f(x))"), sf("Return f(f(*x*))."));
        break;
    case 6: { /* fill: changes the caller's list */
        Stmt *loop = new_stmt();
        int j = new_var(T_INT);
        strcpy(vars[j].name, "j");
        Clause *c = add_clause(loop, sf("for j in range(k %% 3 + 1):"), sf("For *j* from 0 to *k* mod 3:"), true);
        c->tail = malloc(sizeof *c->tail);
        c->tail[0] = simple(sf("xs.append((k * (j + 1)) %% 1000)"), sf("Append (*k* × (*j* + 1)) mod 1000 to *xs*."));
        c->tail_count = 1;
        fb->body[fb->count++] = loop;
        break;
    }
    case 7: { /* steps: recursion */
        Stmt *s = new_stmt();
        Clause *c = add_clause(s, sf("if n <= 1:"), sf("If *n* ≤ 1:"), true);
        c->tail = malloc(sizeof *c->tail);
        c->tail[0] = simple(sf("return n"), sf("Return *n*."));
        c->tail_count = 1;
        fb->body[fb->count++] = s;
        int a = rnd(3) + 1;
        fb->body[fb->count++] = simple(sf("return steps(n - 1) + steps(n - 2) + %d", a),
                                       sf("Return steps(*n* - 1) + steps(*n* - 2) + %d.", a));
        break;
    }
    case 8:   /* split_pair: a tuple */
        fb->body[fb->count++] = simple(sf("return (n // 10, str(n %% 10) + \"!\")"),
                                       sf("Return (⌊*n* / 10⌋, ((*n* mod 10) as text) + \"!\")."));
        break;
    case 9: { /* describe: match on an enum */
        Stmt *s = new_stmt();
        Clause *c = add_clause(s, sf("match m:"), sf("Depending on *m*:"), true);
        static const char *const M[] = {"FAST", "SLOW", "OFF"};
        c->tail = malloc(sizeof *c->tail * 3);
        for (int i = 0; i < 3; ++i) {
            Stmt *cs = new_stmt();
            Clause *cc = add_clause(cs, sf("case Mode.%s:", M[i]), sf("In case Mode.%s:", M[i]), true);
            cc->tail = malloc(sizeof *cc->tail);
            const char *word = WORDS[rnd(WORD_COUNT)];
            cc->tail[0] = simple(sf("return \"%s\"", word), sf("Return \"%s\".", word));
            cc->tail_count = 1;
            c->tail[c->tail_count++] = cs;
        }
        fb->body[fb->count++] = s;
        break;
    }
    }
    scope_end(mark);
}

static void write_file(const char *dir, const char *name, const char *text) {
    char *path = sf("%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0) {
        fprintf(stderr, "gen: can't write %s\n", path);
        exit(2);
    }
    free(path);
}

static void render_function_py(Buf *b, int f, int indent) {
    putf(b, "%*s%s\n", indent, "", FUNCS[f].py_head);
    size_t before = b->length;
    for (int i = 0; i < func_bodies[f].count; ++i) render_py(b, func_bodies[f].body[i], indent + 4);
    if (b->length == before) putf(b, "%*spass\n", indent + 4, "");
}

static void render_function_en(Buf *b, int f) {
    putf(b, "### %s\n\n| input | type |\n|-------|------|\n", FUNCS[f].en_name);
    for (int i = 0; i < FUNCS[f].param_count; ++i) putf(b, "| %s | %s |\n", FUNCS[f].names[i], EN_TYPE[FUNCS[f].params[i]]);
    put(b, "\n");
    if (FUNCS[f].mutates_first) putf(b, "Changes *%s*.\n\n", FUNCS[f].names[0]);
    putf(b, "%s\n\n", FUNCS[f].en_returns);
    int number = 1;
    for (int i = 0; i < func_bodies[f].count; ++i) render_en(b, func_bodies[f].body[i], 0, &number);
    put(b, "\n");
}

static const char *const PRELUDE =
    "# The oracle: the fenced algodown as Python, after a prelude for Algodown's own names.\n"
    "import math\n"
    "import sys\n"
    "from dataclasses import dataclass, field\n"
    "from enum import Enum\n"
    "from typing import Callable\n"
    "\n"
    "class Error(Exception):\n"
    "    def __init__(self, message):\n"
    "        super().__init__(message)\n"
    "        self.message = message\n"
    "\n"
    "class _Mut:\n"
    "    def __getitem__(self, item):\n"
    "        return item\n"
    "\n"
    "Mut = _Mut()\n"
    "sqrt, floor, ceil = math.sqrt, math.floor, math.ceil\n"
    "\n"
    "def copy(value):\n"
    "    if isinstance(value, list):\n"
    "        return [copy(v) for v in value]\n"
    "    if isinstance(value, dict):\n"
    "        return {k: copy(v) for k, v in value.items()}\n"
    "    if isinstance(value, set):\n"
    "        return set(value)\n"
    "    return value\n"
    "\n"
    "class Mode(Enum):\n"
    "    FAST = 1\n"
    "    SLOW = 2\n"
    "    OFF = 3\n"
    "\n"
    "    def __repr__(self):\n"
    "        return f\"Mode.{self.name}\"\n"
    "\n"
    "    __str__ = __repr__\n"
    "\n"
    "@dataclass\n"
    "class Point:\n"
    "    x: int\n"
    "    y: int\n"
    "\n"
    "    def norm1(self) -> int:\n"
    "        return abs(self.x) + abs(self.y)\n"
    "\n"
    "@dataclass\n"
    "class Counter:\n"
    "    total: int = 0\n"
    "    items: list[str] = field(default_factory=list)\n"
    "\n"
    "    def add(self, s: str) -> None:\n"
    "        self.items.append(s[:3])\n"
    "        self.total = (self.total + len(s)) % 1000\n"
    "\n";

static const char *const TYPES_CODE =
    "## Enum: Mode\n\n- FAST\n- SLOW\n- OFF\n\n"
    "## Record: Point\n\n| field | type |\n|-------|------|\n| x | int |\n| y | int |\n\n"
    "```algodown\ndef norm1(self) -> int:\n    return abs(self.x) + abs(self.y)\n```\n\n"
    "## Class: Counter\n\n| field | type | default |\n|-------|------|---------|\n| total | int | 0 |\n"
    "| items | list[str] | [] |\n\n"
    "```algodown\ndef add(self, s: str) -> None:\n    self.items.append(s[:3])\n"
    "    self.total = (self.total + len(s)) % 1000\n```\n\n";

static const char *const TYPES_ENGLISH =
    "## Enum: Mode\n\n- FAST\n- SLOW\n- OFF\n\n"
    "## Record: Point\n\n| field | type |\n|-------|------|\n| x | whole number |\n| y | whole number |\n\n"
    "### norm1\n\nGives a whole number.\n\n1. Return |the *x* of *self*| + |the *y* of *self*|.\n\n"
    "## Class: Counter\n\n| field | type | default |\n|-------|------|---------|\n| total | whole number | 0 |\n"
    "| items | list of text | [] |\n\n"
    "### add\n\n| input | type |\n|-------|------|\n| s | text |\n\nGives nothing.\n\n"
    "1. Append the first 3 items of *s* to the *items* of *self*.\n"
    "2. Set the *total* of *self* to (the *total* of *self* + the length of *s*) mod 1000.\n\n";

int main(int argc, char **argv) {
    if (argc != 3 && !(argc == 5 && strcmp(argv[3], "--drop") == 0)) {
        fprintf(stderr, "usage: gen SEED DIRECTORY [--drop ID,ID,...]\n");
        return 2;
    }
    uint64_t seed = strtoull(argv[1], NULL, 10);
    rng_state = seed * 0x2545F4914F6CDD1Dull + 1;
    const char *dir = argv[2];

    for (int f = 0; f < FUNC_COUNT; ++f) gen_function(f);

    Where w;
    memset(&w, 0, sizeof w);
    w.returns = T_COUNT;
    Stmt main_holder;
    memset(&main_holder, 0, sizeof main_holder);
    Clause *main_clause = add_clause(&main_holder, sf("main"), sf("main"), true);
    budget = 30 + rnd(40);
    while (budget > 0) add_body(main_clause, gen_stmt(&w));
    if (chance(10)) {   /* end on an error nothing catches: the output so far must still appear */
        Ex v = stored_int(&w.ctx, 1);
        Stmt *s = simple(sf("print(\"last\", check(%s + 1000))", v.py), sf("Print \"last\", check(%s + 1000).", v.en));
        stmt_uses(s, &v);
        add_body(main_clause, s);
    }

    int next = 0;
    for (int i = 0; i < main_clause->body_count; ++i) number_stmts(main_clause->body[i], &next);
    dropped = calloc((size_t)next + 1, 1);
    if (argc == 5) {
        for (char *p = argv[4]; *p;) {
            long id = strtol(p, &p, 10);
            if (id >= 0 && id < next) dropped[id] = true;
            while (*p == ',') ++p;
        }
        Stmt **order = malloc(sizeof *order * (size_t)(next + 1));
        int count = 0;
        for (int i = 0; i < main_clause->body_count; ++i) collect(main_clause->body[i], order, &count);
        close_drops(order, count);
        free(order);
    }

    char *project = sf("fuzz_%llu", (unsigned long long)seed);
    Buf code = {0}, english = {0}, py = {0};

    /* The fenced spec. */
    putf(&code, "---\nproject: %s\n---\n\n# Fuzz program %llu\n\n%s## Functions\n\n```algodown\n", project,
         (unsigned long long)seed, TYPES_CODE);
    for (int f = 0; f < FUNC_COUNT; ++f) {
        if (f) put(&code, "\n");
        render_function_py(&code, f, 0);
    }
    put(&code, "```\n\n## Main\n\n```algodown\n");
    render_py_body(&code, main_clause, 0);
    put(&code, "```\n");

    /* The English spec. */
    putf(&english, "---\nproject: %s\n---\n\n# Fuzz program %llu\n\n%s## Functions\n\n", project,
         (unsigned long long)seed, TYPES_ENGLISH);
    for (int f = 0; f < FUNC_COUNT; ++f) render_function_en(&english, f);
    put(&english, "## Main\n\n");
    render_en_body(&english, main_clause, 0);

    /* The oracle. */
    put(&py, PRELUDE);
    for (int f = 0; f < FUNC_COUNT; ++f) {
        render_function_py(&py, f, 0);
        put(&py, "\n");
    }
    put(&py, "def main():\n");
    render_py_body(&py, main_clause, 4);
    /* An uncaught Error ends the program as Algodown's do; anything else is the oracle's own failure (exit 3). */
    put(&py, "\ntry:\n    main()\nexcept Error as error:\n    sys.stdout.flush()\n"
             "    print(\"error: \" + error.message, file=sys.stderr)\n    sys.exit(1)\n"
             "except Exception as error:\n    sys.stdout.flush()\n"
             "    print(\"oracle failed:\", repr(error), file=sys.stderr)\n    sys.exit(3)\n");

    write_file(dir, "code.md", code.data);
    write_file(dir, "english.md", english.data);
    write_file(dir, "oracle.py", py.data);
    printf("%d\n", next);
    return 0;
}
