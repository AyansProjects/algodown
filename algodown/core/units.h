/* Included by check.c. Physical units, checked and converted before generation, so that no target needs units at run time.
 *
 * Every number in a document that states units is one of three things. A plain number (a literal, a whole number, or what
 * is computed from them alone) takes the unit of the place it is used in. A number with a unit has a dimension and a
 * scale. Any other number, such as an input whose unit the document doesn't give, is unstated: it may be used freely
 * until it meets a unit, and is an error there, because nothing shows that the two agree. */
#include <limits.h>
#include <math.h>
#include <stdint.h>

typedef struct {
    int power[7];               /* length, mass, time, current, temperature, amount, intensity */
    double num, den;            /* the scale to SI base units, as a fraction so that whole factors stay exact */
    const char *text;           /* as declared; NULL for a computed unit */
} Dimension;

typedef enum { UNIT_PLAIN, UNIT_STATED, UNIT_UNSTATED } UnitState;

typedef struct {
    UnitState state;
    Dimension dim;              /* UNIT_STATED */
    const char *why;            /* UNIT_UNSTATED: what has no unit */
} Unit;

typedef struct {
    const char *name;
    Unit unit;
} UnitName;

typedef struct {
    MdArena *a;
    MdErrors *errors;
    IrModule *m;
    MdMap signatures;           /* "function.input", "Type.field", "const.NAME", "function.return" ... -> Dimension * */
    MdMap inferred;             /* "function.return" of a function that doesn't state its unit -> Unit * */
    MdMap locals;               /* a variable's declaration -> Unit * */
    MdMap seen;                 /* expression -> Unit *: a node may be shared, and must be converted once */
    MD_VEC(UnitName) names;     /* loop and lambda variables, innermost last */
    const char *function;       /* the key of the function being read; "" in Main */
    bool final;                 /* the pass that reports errors and converts; the others only infer */
    bool changed;
} UnitCheck;

static const Unit PLAIN = {UNIT_PLAIN, {{0}, 1, 1, NULL}, NULL};

static Unit unstated(const char *why) { return (Unit){UNIT_UNSTATED, {{0}, 1, 1, NULL}, why}; }
static Unit stated(Dimension d) { return (Unit){UNIT_STATED, d, NULL}; }

/* ------------------------------------------------------------------------------------------------ dimensions */

static bool same_dimension(const Dimension *a, const Dimension *b) { return !memcmp(a->power, b->power, sizeof a->power); }

/* The fraction in its lowest terms while both parts are whole numbers that a double holds exactly. */
static void reduce_scale(Dimension *d) {
    const double exact = 9007199254740992.0;
    double x = d->num, y = d->den;
    if (!(x >= 1 && y >= 1 && x <= exact && y <= exact && floor(x) == x && floor(y) == y)) return;
    while (y != 0) {
        double r = fmod(x, y);
        x = y;
        y = r;
    }
    d->num /= x;
    d->den /= x;
}

static Dimension combine(const Dimension *a, const Dimension *b, int sign) {
    Dimension d = {{0}, a->num * (sign > 0 ? b->num : b->den), a->den * (sign > 0 ? b->den : b->num), NULL};
    for (size_t i = 0; i < 7; ++i) {
        /* Nested parenthesized powers can overflow before usable() checks the result.
         * A zero scale stays invalid even if later factors cancel this dimension. */
        int64_t exponent = (int64_t)a->power[i] + (int64_t)sign * b->power[i];
        if (exponent < -INT_MAX || exponent > INT_MAX) return (Dimension){0};
        d.power[i] = (int)exponent;
    }
    reduce_scale(&d);
    return d;
}

static bool usable(const Dimension *d) {
    for (size_t i = 0; i < 7; ++i)
        if (d->power[i] > 99 || d->power[i] < -99) return false;
    return isfinite(d->num) && isfinite(d->den) && d->num > 0 && d->den > 0;
}

/* The unit as declared, or in base units with its scale. */
static const char *unit_text(MdArena *a, const Dimension *d) {
    static const char *const BASE[] = {"m", "kg", "s", "A", "K", "mol", "cd"};
    static const size_t ORDER[] = {1, 0, 2, 3, 4, 5, 6};
    if (d->text) return d->text;
    MdBuf b = {0};
    md_buf_reserve(&b, 0);
    for (int side = 1; side >= -1; side -= 2)
        for (size_t k = 0; k < 7; ++k) {
            size_t i = ORDER[k];
            int p = d->power[i] * side;
            if (p <= 0) continue;
            md_buf_printf(&b, "%s%s", side < 0 ? "/" : b.length ? "*" : "", BASE[i]);
            if (p > 1) md_buf_printf(&b, "^%d", p);
        }
    if (!b.length || b.data[0] == '/') {
        const char *rest = md_strdup(a, b.data);
        md_buf_clear(&b);
        md_buf_printf(&b, "1%s", rest);
    }
    if (d->num != d->den) md_buf_printf(&b, " times %.6g", d->num / d->den);
    const char *text = md_buf_take(&b, a);
    md_buf_free(&b);
    return text;
}

static const struct {
    const char *name;
    int power[7];
    double num, den;
    bool prefix;                /* takes a prefix such as k */
} UNITS[] = {
    {"m", {1}, 1, 1, true}, {"g", {0, 1}, 1, 1000, true}, {"s", {0, 0, 1}, 1, 1, true}, {"A", {0, 0, 0, 1}, 1, 1, true},
    {"K", {0, 0, 0, 0, 1}, 1, 1, true}, {"mol", {0, 0, 0, 0, 0, 1}, 1, 1, true}, {"cd", {0, 0, 0, 0, 0, 0, 1}, 1, 1, true},
    {"Hz", {0, 0, -1}, 1, 1, true}, {"N", {1, 1, -2}, 1, 1, true}, {"Pa", {-1, 1, -2}, 1, 1, true},
    {"J", {2, 1, -2}, 1, 1, true}, {"W", {2, 1, -3}, 1, 1, true}, {"C", {0, 0, 1, 1}, 1, 1, true},
    {"V", {2, 1, -3, -1}, 1, 1, true}, {"F", {-2, -1, 4, 2}, 1, 1, true}, {"ohm", {2, 1, -3, -2}, 1, 1, true},
    {"Ω", {2, 1, -3, -2}, 1, 1, true}, {"S", {-2, -1, 3, 2}, 1, 1, true}, {"Wb", {2, 1, -2, -1}, 1, 1, true},
    {"T", {0, 1, -2, -1}, 1, 1, true}, {"H", {2, 1, -2, -2}, 1, 1, true}, {"L", {3}, 1, 1000, true},
    {"bar", {-1, 1, -2}, 100000, 1, true}, {"min", {0, 0, 1}, 60, 1, false}, {"h", {0, 0, 1}, 3600, 1, false},
    {"d", {0, 0, 1}, 86400, 1, false}, {"t", {0, 1}, 1000, 1, false}, {"rad", {0}, 1, 1, true},
    {"deg", {0}, 3.141592653589793, 180, false}, {"%", {0}, 1, 100, false}, {"1", {0}, 1, 1, false}};

static const struct {
    const char *name;
    double num, den;
} PREFIXES[] = {{"", 1, 1}, {"k", 1e3, 1}, {"m", 1, 1e3}, {"c", 1, 1e2}, {"d", 1, 10}, {"h", 100, 1}, {"M", 1e6, 1},
                {"G", 1e9, 1}, {"T", 1e12, 1}, {"µ", 1, 1e6}, {"μ", 1, 1e6}, {"u", 1, 1e6}, {"n", 1, 1e9}, {"p", 1, 1e12}};

static bool unit_symbol(const char *s, size_t n, Dimension *out) {
    for (size_t i = 0; i < sizeof PREFIXES / sizeof *PREFIXES; ++i) {
        size_t k = strlen(PREFIXES[i].name);
        if (k >= n || strncmp(s, PREFIXES[i].name, k)) continue;
        for (size_t j = 0; j < sizeof UNITS / sizeof *UNITS; ++j) {
            if ((k && !UNITS[j].prefix) || strlen(UNITS[j].name) != n - k || strncmp(s + k, UNITS[j].name, n - k)) continue;
            memcpy(out->power, UNITS[j].power, sizeof out->power);
            out->num = UNITS[j].num * PREFIXES[i].num;
            out->den = UNITS[j].den * PREFIXES[i].den;
            out->text = NULL;
            reduce_scale(out);
            return true;
        }
    }
    return false;
}

/* `^2`, `^-1`, `²` or `⁻¹`; 1 when there is none and 0 when it is malformed. */
static int unit_power(const char **at) {
    static const char *const SUPERSCRIPTS[] = {"⁰", "¹", "²", "³", "⁴", "⁵", "⁶", "⁷", "⁸", "⁹"};
    const char *p = *at;
    if (*p == '^') {
        char *end;
        long power = strtol(p + 1, &end, 10);
        *at = end;
        return end == p + 1 || power > 12 || power < -12 ? 0 : (int)power;
    }
    int sign = 1, power = 0;
    bool any = false;
    if (md_starts_with(p, "⁻")) sign = -1, p += strlen("⁻");
    for (bool more = true; more;) {
        more = false;
        for (int i = 0; i < 10 && !more; ++i)
            if (md_starts_with(p, SUPERSCRIPTS[i])) {
                p += strlen(SUPERSCRIPTS[i]);
                power = power * 10 + i;
                any = more = true;
            }
        if (power > 12) return 0;
    }
    if (!any) return sign < 0 ? 0 : 1;
    *at = p;
    return sign * power;
}

/* Products and quotients read from left to right; a parenthesis groups, as in `J/(kg*K)`. */
static bool unit_product(const char **at, Dimension *out, int depth) {
    static const char *const TIMES[] = {"*", "·", "⋅", "×"};
    Dimension d = {{0}, 1, 1, NULL};
    int sign = 1;
    for (const char *p = *at;;) {
        Dimension part;
        while (*p == ' ') ++p;
        if (*p == '(') {
            ++p;
            if (depth > 8 || !unit_product(&p, &part, depth + 1) || *p != ')') return false;
            ++p;
        } else {
            size_t best = 0;                        /* the longest symbol: `min`, not `m` */
            Dimension symbol;
            for (size_t k = 1; k <= 12 && p[k - 1]; ++k)
                if (unit_symbol(p, k, &symbol)) part = symbol, best = k;
            if (!best) return false;
            p += best;
        }
        int power = unit_power(&p);
        if (!power) return false;
        for (int i = 0; i < abs(power); ++i) d = combine(&d, &part, power > 0 ? sign : -sign);
        while (*p == ' ') ++p;
        sign = 0;
        if (*p == '/') ++p, sign = -1;
        for (size_t i = 0; !sign && i < 4; ++i)
            if (md_starts_with(p, TIMES[i])) p += strlen(TIMES[i]), sign = 1;
        if (!sign) {
            *at = p;
            *out = d;
            return true;
        }
    }
}

static bool parse_unit(MdArena *a, MdErrors *e, const char *text, size_t line, Dimension *out) {
    const char *p = md_strip_chars(a, text, "` ");
    out->text = NULL;
    if (unit_product(&p, out, 0) && !*p && usable(out)) {
        out->text = md_strip_chars(a, text, "` ");
        return true;
    }
    bool celsius = strstr(text, "°C") || strstr(text, "°F");
    md_errors_add(e, md_coded_error(MD_DIAG_CHECK, md_format(a, "unknown unit `%s`", text), line,
                                    celsius ? "temperatures with an offset can't be converted by a factor: use K"
                                            : "write SI units such as kg, m/s^2 or J/(kg*K), and 1 for a plain number"));
    return false;
}

/* ------------------------------------------------------------------------------------------------ values */

static bool holds(const IrType *t, const IrType *number) {
    if (!t) return false;
    if (t->kind == TY_LIST || t->kind == TY_OPT || t->kind == TY_SET) return holds(t->elem, number);
    if (t->kind == TY_DICT) return holds(t->value, number);
    return ir_teq(t, number);
}

static void unit_error(UnitCheck *c, int line, const char *message, const char *hint) {
    if (c->final) md_errors_add(c->errors, md_coded_error(MD_DIAG_CHECK, message, (size_t)line, hint));
}

static Dimension *signature(UnitCheck *c, const char *owner, const char *name) {
    return md_map_get(&c->signatures, md_format(c->a, "%s.%s", owner, name));
}

/* The stated unit, or that `name` has none. Only a number with a fraction can have one that matters. */
static Unit declared(UnitCheck *c, const char *owner, const char *name, const IrType *type, const char *what) {
    Dimension *d = signature(c, owner, name);
    if (d) return stated(*d);
    return holds(type, T_FLOAT) ? unstated(md_format(c->a, "the %s `%s`", what, name)) : PLAIN;
}

/* Multiplies *slot by from/to. */
static void convert(UnitCheck *c, IrNode **slot, const Dimension *from, const Dimension *to) {
    IrNode *v = *slot;
    Dimension k = combine(from, to, -1);
    if (k.num == k.den || !c->final) return;
    if (v->k == IR_BUILTIN && v->args.count == 1 && md_equal(v->name, "some")) {       /* a value where nothing is allowed */
        convert(c, &v->args.items[0], from, to);
        return;
    }
    if (!ir_teq(v->ty, T_FLOAT)) {
        const char *hint = ir_teq(v->ty, T_INT) ? "make it a number, not a whole number"
                           : v->ty->kind == TY_OPT ? "first check that it is not nothing"
                                                   : "convert each number, for example in a list comprehension";
        unit_error(c, v->line, md_format(c->a, "can't convert %s from %s to %s", v->ty->text, unit_text(c->a, from),
                                         unit_text(c->a, to)), hint);
        return;
    }
    if (k.num != 1 && k.den != 1 && (floor(k.num) != k.num || floor(k.den) != k.den)) {
        k.num /= k.den;
        k.den = 1;
    }
    if (!usable(&k)) {
        unit_error(c, v->line, "the scale between these units is out of range", NULL);
        return;
    }
    for (int side = 0; side < 2; ++side) {
        double factor = side ? k.den : k.num;
        if (factor == 1) continue;
        IrNode *scaled = ir_node(c->a, IR_BINOP, v->line, T_FLOAT);
        scaled->op = side ? "/" : "*";
        scaled->left = v;
        scaled->right = ir_const_float(c->a, v->line, factor);
        v = scaled;
    }
    *slot = v;
}

/* A value reaches a place with a unit of its own. `where` names the place. */
static void expect(UnitCheck *c, IrNode **slot, Unit from, Unit to, const char *where) {
    if (to.state != UNIT_STATED || from.state == UNIT_PLAIN || !*slot) return;
    if (from.state == UNIT_UNSTATED)
        unit_error(c, (*slot)->line, md_format(c->a, "%s needs %s, but %s has no stated unit", where, unit_text(c->a, &to.dim), from.why),
                   "state its unit in the `unit` column or after `in`; write 1 for a plain number");
    else if (!same_dimension(&from.dim, &to.dim))
        unit_error(c, (*slot)->line, md_format(c->a, "incompatible physical dimensions: %s needs %s, but this is in %s", where,
                                               unit_text(c->a, &to.dim), unit_text(c->a, &from.dim)),
                   "check the formula and the units of its inputs");
    else convert(c, slot, &from.dim, &to.dim);
}

/* Two values that are added, compared or chosen between must agree. The right one is converted. */
static Unit agree(UnitCheck *c, Unit left, IrNode **slot, Unit right, const char *what) {
    if (left.state == UNIT_PLAIN) return right;
    if (right.state == UNIT_PLAIN) return left;
    if (left.state == UNIT_STATED && right.state == UNIT_STATED) {
        if (!same_dimension(&left.dim, &right.dim))
            unit_error(c, (*slot)->line, md_format(c->a, "incompatible physical dimensions: can't %s %s and %s", what,
                                                   unit_text(c->a, &left.dim), unit_text(c->a, &right.dim)),
                       "check the formula and the units of its inputs");
        else convert(c, slot, &right.dim, &left.dim);
        return left;
    }
    Unit known = left.state == UNIT_STATED ? left : right, other = left.state == UNIT_STATED ? right : left;
    if (known.state == UNIT_STATED)
        unit_error(c, (*slot)->line, md_format(c->a, "can't %s a value in %s and %s, which has no stated unit", what,
                                               unit_text(c->a, &known.dim), other.why),
                   "state its unit in the `unit` column or after `in`; write 1 for a plain number");
    return known;
}

static Unit times(UnitCheck *c, Unit l, Unit r, int sign, int line) {
    if (l.state == UNIT_UNSTATED) return l;
    if (r.state == UNIT_UNSTATED) return r;
    if (l.state == UNIT_PLAIN && r.state == UNIT_PLAIN) return PLAIN;
    Unit u = stated(combine(&l.dim, &r.dim, sign));
    if (usable(&u.dim)) return u;
    unit_error(c, line, "the unit of this product is out of range", NULL);
    return unstated("this product");            /* so that a power can't grow until it overflows */
}

/* x ** p for a constant p, such as 2, -1 or 0.5. */
static Unit power(UnitCheck *c, Unit x, double p, int line) {
    if (x.state != UNIT_STATED) return x;
    Dimension d = {{0}, pow(p < 0 ? x.dim.den : x.dim.num, fabs(p)), pow(p < 0 ? x.dim.num : x.dim.den, fabs(p)), NULL};
    for (size_t i = 0; i < 7; ++i) {
        double q = x.dim.power[i] * p;
        /* Enforce usable()'s limit while the exponent is still a double. */
        if (!isfinite(q) || fabs(round(q)) > 99) {
            unit_error(c, line, "the unit of this power is out of range", NULL);
            return unstated("this power");
        }
        if (fabs(q - round(q)) > 1e-9) {
            unit_error(c, line, md_format(c->a, "%s to the power %g is not a unit", unit_text(c->a, &x.dim), p), "check the formula");
            return unstated("this power");
        }
        d.power[i] = (int)round(q);
    }
    reduce_scale(&d);
    if (usable(&d)) return stated(d);
    unit_error(c, line, "the unit of this power is out of range", NULL);
    return unstated("this power");
}

/* A number written in the document: `2`, `-0.5` or `1/3`. */
static bool constant_value(const IrNode *v, double *out) {
    double x, y;
    if (v->k == IR_CONST && (v->cv == CV_INT || v->cv == CV_FLOAT)) *out = v->cv == CV_INT ? (double)v->i : v->f;
    else if (v->k == IR_NEG && constant_value(v->operand, &x)) *out = -x;
    else if (v->k == IR_UPCAST) return constant_value(v->operand, out);
    else if (v->k == IR_BINOP && md_equal(v->op, "/") && constant_value(v->left, &x) && constant_value(v->right, &y) && y != 0)
        *out = x / y;
    else return false;
    return true;
}

/* ------------------------------------------------------------------------------------------------ inference */

static Unit unit_of(UnitCheck *c, IrNode *v);

static void unit_body(UnitCheck *c, IrList *body) {
    for (size_t i = 0; i < body->count; ++i) unit_of(c, body->items[i]);
}

/* A variable's unit is that of the first value with one that is stored in it, wherever in the function that is. */
static Unit *remember(UnitCheck *c, MdMap *map, const char *key, Unit u) {
    Unit *known = md_map_get(map, key);
    if (!known) {
        known = md_alloc(c->a, sizeof *known);
        *known = u;
        md_map_set(map, key, known);
        c->changed = c->changed || u.state != UNIT_PLAIN;
    } else if ((known->state == UNIT_PLAIN && u.state != UNIT_PLAIN) || (known->state == UNIT_UNSTATED && u.state == UNIT_STATED)) {
        *known = u;
        c->changed = true;
    }
    return known;
}

static const char *node_key(UnitCheck *c, const void *p) { return md_format(c->a, "%p", p); }

/* The variable that a place is part of, or NULL for a field or an input. */
static IrNode *root_variable(IrNode *place) {
    while (place->k == IR_INDEX || place->k == IR_UNWRAP) place = place->k == IR_INDEX ? place->obj : place->operand;
    return place->k == IR_NAME && place->decl ? place->decl : NULL;
}

static void store(UnitCheck *c, IrNode *place, IrNode **slot, Unit from) {
    IrNode *variable = root_variable(place);
    Unit to = variable ? *remember(c, &c->locals, node_key(c, variable), from) : unit_of(c, place);
    const char *name = place->k == IR_NAME ? place->id : place->k == IR_FIELDGET ? place->name : NULL;
    expect(c, slot, from, to, name ? md_format(c->a, "`%s`", name) : "this place");
}

/* The arguments of a call, against the inputs' stated units. */
static void unit_args(UnitCheck *c, IrNode *call, const char *owner, const IrFunc *fn) {
    for (size_t i = 0; i < call->args.count; ++i) {
        Unit u = unit_of(c, call->args.items[i]);
        if (i >= fn->params.count) continue;
        const IrParam *p = fn->params.items[i];
        expect(c, &call->args.items[i], u, declared(c, owner, p->name, p->type, "input"),
               md_format(c->a, "the input `%s` of `%s`", p->name, fn->name));
    }
}

static Unit call_result(UnitCheck *c, const char *owner, const IrFunc *fn) {
    Dimension *d = signature(c, owner, "return");
    if (d) return stated(*d);
    Unit *u = md_map_get(&c->inferred, owner);
    if (u) return *u;
    return holds(fn->ret, T_FLOAT) ? unstated(md_format(c->a, "the result of `%s`", fn->name)) : PLAIN;
}

/* What the standard library's functions do to units: S keeps them, A needs its inputs to agree, P multiplies, Q divides,
 * R divides the second by the first, 1 needs plain numbers. The number is how many inputs take part. */
static const struct {
    const char *name;
    char rule;
    size_t inputs;
} LIBRARY[] = {
    {"mean", 'S', 1}, {"norm", 'S', 1}, {"vneg", 'S', 1}, {"cumsum", 'S', 1}, {"column", 'S', 1}, {"transpose", 'S', 1},
    {"mround", 'S', 1}, {"linspace", 'A', 2}, {"colon", 'A', 3}, {"rem", 'A', 2}, {"vadd", 'A', 2}, {"vsub", 'A', 2},
    {"vshift", 'A', 2}, {"madd", 'A', 2}, {"msub", 'A', 2}, {"checked_close", 'C', 3}, {"is_close", 'C', 3},
    {"checked_percent", 'C', 2}, {"checked_close_whole", 'C', 3}, {"checked_percent_whole", 'C', 2}, {"math_atan2", 'C', 2}, {"vmul", 'P', 2}, {"mmul", 'P', 2}, {"vscale", 'P', 2},
    {"mscale", 'P', 2}, {"dot", 'P', 2}, {"matvec", 'P', 2}, {"vecmat", 'P', 2}, {"matmul", 'P', 2}, {"outer", 'P', 2},
    {"vdiv", 'Q', 2}, {"solve", 'R', 2}, {"math_exp", '1', 1}, {"math_log", '1', 1}, {"math_log2", '1', 1},
    {"math_log10", '1', 1}, {"math_sin", '1', 1}, {"math_cos", '1', 1}, {"math_tan", '1', 1}, {"math_asin", '1', 1},
    {"math_acos", '1', 1}, {"math_atan", '1', 1}, {"math_sinh", '1', 1}, {"math_cosh", '1', 1}, {"math_tanh", '1', 1}};

static Unit library_unit(UnitCheck *c, IrNode *v, const char *name) {
    static const Dimension one = {{0}, 1, 1, "1"};
    size_t n = v->args.count;
    Unit *u = md_alloc(c->a, (n + 1) * sizeof *u);
    for (size_t i = 0; i < n; ++i) u[i] = unit_of(c, v->args.items[i]);
    if (md_equal(name, "math_pow") && n == 2) {
        double p;
        expect(c, &v->args.items[1], u[1], stated(one), "an exponent");
        if (constant_value(v->args.items[1], &p)) return power(c, u[0], p, v->line);
        expect(c, &v->args.items[0], u[0], stated(one), "the base of a power that is computed");
        return u[0].state == UNIT_STATED ? stated(one) : u[0];
    }
    for (size_t k = 0; k < sizeof LIBRARY / sizeof *LIBRARY; ++k) {
        if (!md_equal(LIBRARY[k].name, name) || n < LIBRARY[k].inputs) continue;
        const char *shown = md_starts_with(name, "math_") ? name + 5 : name;
        switch (LIBRARY[k].rule) {
        case 'S': return u[0];
        case 'A': case 'C': {
            Unit all = u[0];
            for (size_t i = 1; i < LIBRARY[k].inputs; ++i) all = agree(c, all, &v->args.items[i], u[i], "compare or combine");
            if (LIBRARY[k].rule == 'A') return all;
            for (size_t i = LIBRARY[k].inputs; i < n; ++i) expect(c, &v->args.items[i], u[i], stated(one), "a relative tolerance");
            return md_equal(name, "math_atan2") ? stated(one) : PLAIN;
        }
        case 'P': return times(c, u[0], u[1], 1, v->line);
        case 'Q': return times(c, u[0], u[1], -1, v->line);
        case 'R': return times(c, u[1], u[0], -1, v->line);
        default:
            expect(c, &v->args.items[0], u[0], stated(one), md_format(c->a, "%s()", shown));
            return stated(one);
        }
    }
    return holds(v->ty, T_FLOAT) ? unstated(md_format(c->a, "the result of `%s`", name)) : PLAIN;
}

static Unit builtin_unit(UnitCheck *c, IrNode *v) {
    static const Dimension one = {{0}, 1, 1, "1"};
    static const char *const SAME[] = {"abs", "round", "floor", "ceil", "int", "float", "sum", "sorted", "min", "max", "parallel_sum",
                                       "some", "set", "set_items", "min_by", "max_by", "sorted_by"};
    static const char *const PURE[] = {"exp", "log", "log2", "log10", "sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh"};
    size_t n = v->args.count;
    Unit first = PLAIN;
    bool joins = md_equal(v->name, "min") || md_equal(v->name, "max") || md_equal(v->name, "atan2");
    for (size_t i = 0; i < n; ++i) {
        Unit u = unit_of(c, v->args.items[i]);
        if (!i) first = u;
        else if (joins) first = agree(c, first, &v->args.items[i], u, "compare");
    }
    if (!n) return PLAIN;
    if (md_equal(v->name, "sqrt")) return power(c, first, 0.5, v->line);
    if (md_equal(v->name, "atan2")) return stated(one);
    for (size_t i = 0; i < sizeof SAME / sizeof *SAME; ++i)
        if (md_equal(v->name, SAME[i])) return ir_teq(v->args.items[0]->ty, T_STR) ? unstated("a number read from text") : first;
    for (size_t i = 0; i < sizeof PURE / sizeof *PURE; ++i)
        if (md_equal(v->name, PURE[i])) {
            expect(c, &v->args.items[0], first, stated(one), md_format(c->a, "%s()", v->name));
            return stated(one);
        }
    return holds(v->ty, T_FLOAT) ? unstated(md_format(c->a, "the result of %s()", v->name)) : PLAIN;
}

/* A method of a list, dict, set or str. */
static Unit builtin_method_unit(UnitCheck *c, IrNode *v) {
    Unit own = unit_of(c, v->obj);
    static const char *const STORES[] = {"append", "insert", "extend", "remove", "index", "count"};
    for (size_t i = 0; i < v->args.count; ++i) {
        Unit u = unit_of(c, v->args.items[i]);
        if (!holds(v->args.items[i]->ty, T_FLOAT) || !holds(v->obj->ty, T_FLOAT)) continue;
        bool stores = false;
        for (size_t k = 0; k < sizeof STORES / sizeof *STORES; ++k) stores = stores || (v->name && md_equal(v->name, STORES[k]));
        if (stores) store(c, v->obj, &v->args.items[i], u);
        else own = agree(c, own, &v->args.items[i], u, "combine");
    }
    return holds(v->ty, T_FLOAT) ? own : PLAIN;
}

static size_t bind(UnitCheck *c, const char *name, Unit u) {
    md_vec_push(&c->names, ((UnitName){name, u}));
    return c->names.count - 1;
}

static Unit compute(UnitCheck *c, IrNode *v) {
    size_t depth = c->names.count;
    Unit u = PLAIN, r;
    switch (v->k) {
    case IR_NAME:
        for (size_t i = c->names.count; i > 0; --i)
            if (md_equal(c->names.items[i - 1].name, v->id) && !v->decl) return c->names.items[i - 1].unit;
        if (v->decl) {
            Unit *known = md_map_get(&c->locals, node_key(c, v->decl));
            return known ? *known : PLAIN;
        }
        if (md_equal(v->kind, "param")) return declared(c, c->function, v->id, v->ty, "input");
        if (md_equal(v->kind, "const")) {
            Dimension *d = signature(c, "const", v->id);
            return d ? stated(*d) : PLAIN;
        }
        return unstated(md_format(c->a, "`%s`", v->id));
    case IR_FIELDGET:
        unit_of(c, v->obj);
        if (ir_is_tuple(v->obj->ty)) return unstated("an item of a tuple");
        return declared(c, v->owner ? v->owner : "", v->name, v->ty, "field");
    case IR_VARDECL: {
        u = unit_of(c, v->value);
        IrNode *like = v->decl;                 /* a test keeps what it compares in one unit (testing.h) */
        Unit *known = like ? md_map_get(&c->locals, node_key(c, like)) : NULL;
        if (known) u = agree(c, *known, &v->value, u, "compare");
        remember(c, &c->locals, node_key(c, v), u);
        expect(c, &v->value, known ? *known : u, *(Unit *)md_map_get(&c->locals, node_key(c, v)), md_format(c->a, "`%s`", v->name));
        return PLAIN;
    }
    case IR_ASSIGN:
        unit_of(c, v->target);
        store(c, v->target, &v->value, unit_of(c, v->value));
        return PLAIN;
    case IR_AUGASSIGN:
        u = unit_of(c, v->target);
        r = unit_of(c, v->value);
        if (md_equal(v->op, "*") || md_equal(v->op, "/")) {
            Unit result = times(c, u, r, md_equal(v->op, "*") ? 1 : -1, v->line);
            IrNode *none = v->value;
            store(c, v->target, &none, result);
            if (none != v->value)
                unit_error(c, v->line, "this step changes the scale of the variable's unit", "use a new variable for the result");
        } else store(c, v->target, &v->value, r);
        return PLAIN;
    case IR_UNPACK:
        unit_of(c, v->value);
        return PLAIN;
    case IR_FORRANGE:
        unit_of(c, v->start), unit_of(c, v->stop), unit_of(c, v->step);
        bind(c, v->var, PLAIN);
        unit_body(c, &v->body);
        break;
    case IR_FOREACH:
        u = unit_of(c, v->iter);
        for (size_t i = 0; i < v->vars.count; ++i) {
            bool item = i + 1 == v->vars.count && !md_equal(v->kind, "keys") && !md_equal(v->kind, "str");
            const IrType *t = i < v->var_types.count ? v->var_types.items[i] : NULL;
            bind(c, v->vars.items[i], item ? u : holds(t, T_FLOAT) ? unstated("a dictionary's key") : PLAIN);
        }
        for (size_t i = 0; i < v->unpack.count; ++i) bind(c, v->unpack.items[i], unstated(md_format(c->a, "`%s`, an item of a tuple", v->unpack.items[i])));
        unit_body(c, &v->body);
        u = PLAIN;
        break;
    case IR_RETURN: {
        if (!v->value) return PLAIN;
        u = unit_of(c, v->value);
        Dimension *d = signature(c, c->function, "return");
        Unit to = d ? stated(*d) : *remember(c, &c->inferred, c->function, u);
        expect(c, &v->value, u, to, "the result");
        return PLAIN;
    }
    case IR_NEG: case IR_UPCAST: case IR_COPYOF: case IR_UNWRAP:
        return unit_of(c, v->operand);
    case IR_COMPARE:
        u = unit_of(c, v->left);
        r = unit_of(c, v->right);
        if (holds(v->left->ty, T_FLOAT) || holds(v->right->ty, T_FLOAT)) agree(c, u, &v->right, r, "compare");
        return PLAIN;
    case IR_BINOP: {
        u = unit_of(c, v->left);
        r = unit_of(c, v->right);
        if (ir_teq(v->ty, T_STR)) return PLAIN;
        double p;
        if (md_equal(v->op, "*")) return times(c, u, r, 1, v->line);
        if (md_equal(v->op, "/")) return times(c, u, r, -1, v->line);
        if (md_equal(v->op, "**")) {
            if (constant_value(v->right, &p)) return power(c, u, p, v->line);
            if (u.state == UNIT_STATED && !same_dimension(&u.dim, &PLAIN.dim))
                unit_error(c, v->line, "the unit of a power needs an exponent that is written as a number", NULL);
            return u;
        }
        if (md_equal(v->op, "//")) {
            agree(c, u, &v->right, r, "divide");
            return PLAIN;
        }
        return agree(c, u, &v->right, r, md_equal(v->op, "-") ? "subtract" : md_equal(v->op, "%") ? "take the remainder of" : "add");
    }
    case IR_IFEXP:
        unit_of(c, v->cond);
        u = unit_of(c, v->then_x);
        r = unit_of(c, v->else_x);
        if (u.state != UNIT_STATED && r.state == UNIT_STATED) {
            agree(c, r, &v->then_x, u, "choose between");
            return r;
        }
        return agree(c, u, &v->else_x, r, "choose between");
    case IR_INDEX:
        u = unit_of(c, v->obj);
        unit_of(c, v->index);
        return u;
    case IR_SLICE:
        if (v->lo) unit_of(c, v->lo);
        if (v->hi) unit_of(c, v->hi);
        return unit_of(c, v->obj);
    case IR_LISTLIT: case IR_SETLIT:
        for (size_t i = 0; i < v->elems.count; ++i) u = agree(c, u, &v->elems.items[i], unit_of(c, v->elems.items[i]), "put in one list");
        return u;
    case IR_DICTLIT:
        for (size_t i = 0; i < v->keys.count; ++i) unit_of(c, v->keys.items[i]);
        for (size_t i = 0; i < v->values.count; ++i)
            u = agree(c, u, &v->values.items[i], unit_of(c, v->values.items[i]), "put in one dictionary");
        return u;
    case IR_LISTCOMP:
        u = unit_of(c, v->iter);
        for (size_t i = 0; i < v->unpack.count; ++i) bind(c, v->unpack.items[i], unstated("an item of a tuple"));
        for (size_t i = 0; i < v->vars.count; ++i) bind(c, v->vars.items[i], u);
        if (v->var) bind(c, v->var, v->iter && v->iter->ty && v->iter->ty->kind == TY_LIST ? u : PLAIN);
        if (v->cond) unit_of(c, v->cond);
        u = unit_of(c, v->elem);
        break;
    case IR_LAMBDA:
        for (size_t i = 0; i < v->params.count; ++i)
            bind(c, v->params.items[i]->name, holds(v->params.items[i]->type, T_FLOAT)
                                                  ? unstated(md_format(c->a, "`%s`", v->params.items[i]->name)) : PLAIN);
        if (v->lbody) unit_of(c, v->lbody);
        u = unstated("the result of a function value");
        break;
    case IR_CALLVALUE:
        unit_of(c, v->callee);
        for (size_t i = 0; i < v->args.count; ++i) unit_of(c, v->args.items[i]);
        return unstated("the result of a function value");
    case IR_NEW: {
        IrFields fields = {0};
        if (!ir_is_tuple(v->ty)) ir_all_fields(c->m, v->cls, &fields);
        for (size_t i = 0; i < v->args.count; ++i) {
            u = unit_of(c, v->args.items[i]);
            if (i >= fields.count) continue;
            const IrField *f = fields.items[i];
            const char *owner = v->cls;
            for (const IrClass *k = ir_class(c->m, v->cls); k; k = k->base ? ir_class(c->m, k->base->name) : NULL)
                for (size_t j = 0; j < k->fields.count; ++j)
                    if (k->fields.items[j] == f) owner = k->name;
            expect(c, &v->args.items[i], u, declared(c, owner, f->name, f->type, "field"),
                   md_format(c->a, "the field `%s` of `%s`", f->name, v->cls));
        }
        md_vec_free(&fields);
        return PLAIN;
    }
    case IR_CALL: {
        IrFunc *fn = md_map_get(&c->m->funcs, v->func);
        if (!fn) break;
        if (fn->library) return library_unit(c, v, fn->name);
        unit_args(c, v, fn->name, fn);
        return call_result(c, fn->name, fn);
    }
    case IR_METHODCALL: case IR_STATICCALL: case IR_SUPERCALL: {
        IrClass *owner = NULL;
        IrFunc *fn = NULL;
        if (v->obj) unit_of(c, v->obj);
        if (!ir_find_method(c->m, v->k == IR_SUPERCALL ? v->base : v->cls, v->method, &owner, &fn) || !fn || !owner) {
            for (size_t i = 0; i < v->args.count; ++i) unit_of(c, v->args.items[i]);
            return holds(v->ty, T_FLOAT) ? unstated(md_format(c->a, "the result of `%s`", v->method)) : PLAIN;
        }
        const char *key = md_format(c->a, "%s.%s", owner->name, fn->name);
        unit_args(c, v, key, fn);
        return call_result(c, key, fn);
    }
    case IR_BUILTIN: return builtin_unit(c, v);
    case IR_BUILTINMETHOD: return builtin_method_unit(c, v);
    default: {
        IrList parts = {0};
        ir_children(v, &parts);
        for (size_t i = 0; i < parts.count; ++i) unit_of(c, parts.items[i]);
        md_vec_free(&parts);
        if (!IR_IS_STMT(v) && v->k != IR_CONST && holds(v->ty, T_FLOAT)) u = unstated("this value");
    }
    }
    c->names.count = depth;
    return u;
}

static Unit unit_of(UnitCheck *c, IrNode *v) {
    if (!v) return PLAIN;
    const char *key = c->final && !IR_IS_STMT(v) ? node_key(c, v) : NULL;
    Unit *known = key ? md_map_get(&c->seen, key) : NULL;
    if (known) return *known;
    Unit u = compute(c, v);
    if (u.state == UNIT_UNSTATED && !IR_IS_STMT(v) && !holds(v->ty, T_FLOAT) && !(v->ty && v->ty->kind == TY_FUNC)) u = PLAIN;
    if (key) {
        known = md_alloc(c->a, sizeof *known);
        *known = u;
        md_map_set(&c->seen, key, known);
    }
    return u;
}

/* ------------------------------------------------------------------------------------------------ declarations */

/* The type that a unit's key names: an input, a result, a field or a constant. */
static const IrType *unit_place(const IrModule *m, const char *key, MdArena *a) {
    const char *dot = strrchr(key, '.');
    const char *owner = md_strndup(a, key, (size_t)(dot - key)), *name = dot + 1;
    if (md_equal(owner, "const")) {
        IrConst *k = md_map_get(&m->consts, name);
        return k ? k->type : NULL;
    }
    IrFunc *fn = md_map_get(&m->funcs, owner);
    const char *inner = strchr(owner, '.');
    if (!fn && inner) {
        IrClass *c = ir_class(m, md_strndup(a, owner, (size_t)(inner - owner)));
        fn = c ? ir_method(c, inner + 1) : NULL;
    }
    if (fn) {
        if (md_equal(name, "return")) return fn->ret;
        for (size_t i = 0; i < fn->params.count; ++i)
            if (md_equal(fn->params.items[i]->name, name)) return fn->params.items[i]->type;
        return NULL;
    }
    IrClass *c = ir_class(m, owner);
    for (size_t i = 0; c && i < c->fields.count; ++i)
        if (md_equal(c->fields.items[i]->name, name)) return c->fields.items[i]->type;
    return NULL;
}

static void unit_function(UnitCheck *c, const char *key, IrFunc *f) {
    if (f->library || f->native) return;
    c->function = key;
    unit_body(c, &f->body);
}

static void unit_pass(UnitCheck *c) {
    c->changed = false;
    c->names.count = 0;
    md_map_each(&c->m->funcs, it) unit_function(c, it->key, it->value);
    md_map_each(&c->m->classes, it) {
        IrClass *k = it->value;
        if (k->is_tuple) continue;
        md_map_each(&k->methods, me) unit_function(c, md_format(c->a, "%s.%s", k->name, me->key), me->value);
        if (k->post_init) unit_function(c, md_format(c->a, "%s.__post_init__", k->name), k->post_init);
    }
    c->function = "";
    unit_body(c, &c->m->main);
}

/* Adds the stated units to a description, for whoever calls the generated code. */
static const char *with_units(UnitCheck *c, const char *doc, const char *owner, const IrFunc *f, const IrClass *k) {
    MdBuf b = {0};
    size_t n = f ? f->params.count + 1 : k->fields.count;
    for (size_t i = 0; i < n; ++i) {
        const char *name = !f ? k->fields.items[i]->name : i < f->params.count ? f->params.items[i]->name : "return";
        const Dimension *d = signature(c, owner, name);
        if (d && !md_equal(d->text, "1")) md_buf_printf(&b, "%s%s in %s", b.length ? ", " : "", f && i + 1 == n ? "result" : name, d->text);
    }
    if (b.length) doc = md_format(c->a, "%s%sUnits: %s.", doc ? doc : "", doc && *doc ? "\n\n" : "", b.data);
    md_buf_free(&b);
    return doc;
}

static void check_units(MdArena *a, MdSpec *spec, IrModule *m, MdErrors *e) {
    UnitCheck c = {.a = a, .errors = e, .m = m, .function = ""};
    for (size_t i = 0; i < spec->core.count; ++i) {
        MdCoreSection *s = spec->core.items[i];
        const char *owner = s->header;
        size_t n = 0;
        while (md_word(owner[n]) || (n && owner[n] == ' ' && md_equal(s->kind, "function"))) ++n;
        owner = md_equal(s->kind, "constants") ? "const" : md_unit_name(a, md_strndup(a, owner, n));
        md_map_each(&s->units, it) {
            const char *key = md_format(a, "%s.%s", owner, it->key);
            Dimension *d = md_alloc(a, sizeof *d);
            if (!parse_unit(a, e, it->value, s->line, d)) continue;
            const IrType *type = unit_place(m, key, a);
            if (type && !holds(type, T_FLOAT) && !holds(type, T_INT))
                md_errors_add(e, md_coded_error(MD_DIAG_CHECK, md_format(a, "`%s` is %s, so it can't have the unit %s",
                                                                         strrchr(key, '.') + 1, type->text, d->text), s->line,
                                                "only numbers and lists of numbers have units"));
            md_map_set(&c.signatures, key, d);
        }
    }
    if (c.signatures.live && !e->items.count) {
        for (int pass = 0; pass < 12; ++pass) {
            unit_pass(&c);
            if (!c.changed) break;
        }
        c.final = true;
        unit_pass(&c);
        md_map_each(&m->funcs, it) ((IrFunc *)it->value)->doc = with_units(&c, ((IrFunc *)it->value)->doc, it->key, it->value, NULL);
        md_map_each(&m->classes, it) {
            IrClass *k = it->value;
            k->doc = with_units(&c, k->doc, k->name, NULL, k);
            md_map_each(&k->methods, me) {
                IrFunc *f = me->value;
                f->doc = with_units(&c, f->doc, md_format(a, "%s.%s", k->name, me->key), f, NULL);
            }
        }
    }
    md_map_free(&c.signatures);
    md_map_free(&c.inferred);
    md_map_free(&c.locals);
    md_map_free(&c.seen);
    md_vec_free(&c.names);
}
