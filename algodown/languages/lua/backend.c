/* Algodown core -> Lua 5.4+: a port of the reference compiler's languages/lua/backend.py.
 *
 * `int` is a Lua integer (64-bit), `float` a float; `//` and `%` already floor like Python. Lists are tables that
 * carry their length (`xs.n`, so they can hold nil) and are indexed from 0 through the runtime; dicts keep
 * insertion order. Classes are metatables (`Circle:area()`), `continue` is a `goto`, and `try` runs its body with
 * `pcall`, passing a `return`, `break` or `continue` inside it back out. */
#include "../../core/dynamic.h"

#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const KEYWORDS[] = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function",
                                       "goto", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then",
                                       "true", "until", "while", NULL};
static const char *const RESERVED[] = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function",
                                       "goto", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then",
                                       "true", "until", "while", "mdc", "self", "_ENV", NULL};
static const char *const NAMES[][2] = {
    {"new", "new_"}, {"_init", "_init_"},   /* the constructor's own */
    {"__add__", "op_add"}, {"__sub__", "op_sub"}, {"__mul__", "op_mul"}, {"__truediv__", "op_div"},
    {"__lt__", "op_lt"}, {"__le__", "op_le"}, {"__gt__", "op_gt"}, {"__ge__", "op_ge"}, {"__eq__", "mdc_eq"},
    {"__str__", "mdc_str"}};

static bool keyword(const char *name) {
    for (size_t i = 0; KEYWORDS[i]; ++i)
        if (IS(KEYWORDS[i], name)) return true;
    return false;
}

static bool ends_with(const char *s, const char *suffix) {
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcmp(s + a - b, suffix) == 0;
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    if (!dests->count || !ends_with(dests->items[0], ".lua")) return;
    for (size_t i = 0; i < dests->count; ++i) {
        const char *d = dests->items[i];
        if (!ends_with(d, ".lua")) continue;
        int n = (int)strlen(d) - 4;
        md_vec_push(out, md_format(A, "local %.*s_ = require(\"%.*s\")", n, d, n, d));
    }
    int n0 = (int)strlen(dests->items[0]) - 4;
    for (size_t i = 0; i < funcs->count; ++i)
        md_vec_push(out, md_format(A, "%s = %.*s_.%s", funcs->items[i], n0, dests->items[0], funcs->items[i]));
}

static const KitPack PACK = {"lua", false, glue};

/* The pack's own state. */
typedef struct {
    bool try_;
    int loops;
} Frame;

typedef struct {
    MD_VEC(Frame) frames;          /* one per function body or try body */
    IrStrs loop_labels;            /* the continue label of each enclosing loop (or NULL) */
    bool last;                     /* the statement being written ends its block */
} Lua;

#define L(d) ((Lua *)(d)->lang)
#define TOP(d) (&md_vec_last(&L(d)->frames))

/* A `break`/`continue` in body that leaves through it (not one belonging to a loop inside it). */
static bool escapes(const IrList *body, IrKind kind) {
    for (size_t i = 0; i < body->count; ++i) {
        const IrNode *s = body->items[i];
        if (s->k == kind) return true;
        if (s->k == IR_IF && (escapes(&s->then, kind) || escapes(&s->orelse, kind))) return true;
        if (s->k == IR_TRY && (escapes(&s->body, kind) || escapes(&s->handler, kind))) return true;
        if (s->k == IR_MATCH)
            for (size_t c = 0; c < s->cases.count; ++c)
                if (escapes(s->cases.items[c].body, kind)) return true;
    }
    return false;
}

static bool returns(const IrList *body) {
    for (size_t i = 0; i < body->count; ++i) {
        const IrNode *s = body->items[i];
        if (s->k == IR_RETURN) return true;
        /* the statements that have then, orelse, body or handler lists */
        bool lists = s->k == IR_IF || s->k == IR_WHILE || s->k == IR_FORRANGE || s->k == IR_FOREACH || s->k == IR_TRY;
        if (lists && (returns(&s->then) || returns(&s->orelse) || returns(&s->body) || returns(&s->handler))) return true;
        if (s->k == IR_MATCH)
            for (size_t c = 0; c < s->cases.count; ++c)
                if (returns(s->cases.items[c].body)) return true;
    }
    return false;
}

/* ------------------------------------------------------------------------------------------------ names and calls */

static const char *mname(Dyn *d, const char *name) {
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    return d->ops.ident(d, name);
}

static const char *const_ref(Dyn *d, const char *name) { return d->ops.ident(d, name); }

static const char *rt(Dyn *d, const char *fn, const IrStrs *args) {
    return DF(d, "mdc.%s%s(%s)", fn, keyword(fn) ? "_" : "", kit_join(d->A, args, ", "));
}

static const char *field(Dyn *d, const char *obj, const char *name) {
    return keyword(name) ? DF(d, "%s[\"%s\"]", obj, name) : DF(d, "%s.%s", obj, name);
}

static const char *mcall(Dyn *d, const char *obj, const char *meth, const IrStrs *args) {
    return DF(d, "%s:%s(%s)", obj, meth, kit_join(d->A, args, ", "));
}

static const char *new_(Dyn *d, const char *cls, const IrStrs *args) {
    return DF(d, "%s.new(%s)", cls, kit_join(d->A, args, ", "));
}

static const char *static_call(Dyn *d, const char *cls, const char *meth, const IrStrs *args) {
    return DF(d, "%s.%s(%s)", cls, meth, kit_join(d->A, args, ", "));
}

static const char *super_call(Dyn *d, const IrNode *x) {
    IrStrs args = {0};
    md_vec_push(&args, "self");
    for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&args, D0(d, x->args.items[i]));
    const char *s = DF(d, "%s.%s(%s)", x->base, d->ops.mname(d, x->method), kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return s;
}

static const char *lambda_(Dyn *d, const IrStrs *params, const char *body, const IrNode *x) {
    (void)x;
    return DF(d, "function(%s) return %s end", kit_join(d->A, params, ", "), body);
}

static const char *func_ref(Dyn *d, const char *name, const IrNode *x) {
    (void)d;
    (void)x;
    return name;
}

/* re.fullmatch(r"[\w.]+", f) (bytes of UTF-8 letters count as word characters) */
static bool word_dots(const char *f) {
    if (!*f) return false;
    for (const unsigned char *p = (const unsigned char *)f; *p; ++p)
        if (!(*p >= 0x80 || *p == '_' || *p == '.' || (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') ||
              (*p >= 'A' && *p <= 'Z')))
            return false;
    return true;
}

static const char *call_value(Dyn *d, const char *f, const IrStrs *args) {
    if (!word_dots(f)) f = DF(d, "(%s)", f);
    return DF(d, "%s(%s)", f, kit_join(d->A, args, ", "));
}

/* ------------------------------------------------------------------------------------------------ statements */

static void block(Dyn *d, const IrList *stmts) {
    IrList unpacked = {0}, flat = {0};
    kit_lower_unpack(stmts, &unpacked);
    for (size_t i = 0; i < unpacked.count; ++i) {
        if (unpacked.items[i]->k == IR_MATCH) kit_lower_match(d->A, unpacked.items[i], &flat);
        else md_vec_push(&flat, unpacked.items[i]);
    }
    for (size_t i = 0; i < flat.count; ++i) {
        L(d)->last = i == flat.count - 1;
        d->ops.stmt(d, flat.items[i]);
    }
    md_vec_free(&unpacked);
    md_vec_free(&flat);
}

/* `return`, `goto` and `break` written where Lua allows them (`return` must end its block). */
static void jump(Dyn *d, const char *code) {
    DW(d, L(d)->last || strncmp(code, "return", 6) != 0 ? code : DF(d, "do %s end", code));
}

static void body(Dyn *d, const IrList *stmts) {
    md_vec_push(&L(d)->frames, ((Frame){false, 0}));
    IrStrs labels = L(d)->loop_labels;
    L(d)->loop_labels = (IrStrs){0};
    d->ops.block(d, stmts);
    md_vec_free(&L(d)->loop_labels);
    L(d)->loop_labels = labels;
    L(d)->frames.count--;
}

static void stmt(Dyn *d, const IrNode *s) {
    if (s->k == IR_RETURN) {
        const char *v = s->value ? D0(d, s->value) : NULL;
        if (TOP(d)->try_) jump(d, v ? DF(d, "return \"r\", %s", v) : "return \"r\"");
        else jump(d, v ? DF(d, "return %s", v) : "return");
    } else if (s->k == IR_BREAK) {
        Frame *fr = TOP(d);
        jump(d, fr->try_ && fr->loops == 0 ? "return \"b\"" : "break");
    } else if (s->k == IR_CONTINUE) {
        Frame *fr = TOP(d);
        if (fr->try_ && fr->loops == 0) jump(d, "return \"c\"");
        else jump(d, DF(d, "goto %s", md_vec_last(&L(d)->loop_labels)));
    } else if (s->k == IR_VARDECL) {
        DW(d, DF(d, "local %s = %s", d->ops.var(d, s->name), D0(d, s->value)));
    } else {
        dyn_base_stmt(d, s);
    }
}

static void loop(Dyn *d, const char *head, const IrList *loop_body, const IrNode *s) {
    (void)s;
    const char *label = NULL;
    if (escapes(loop_body, IR_CONTINUE)) {
        d->tmp += 1;
        label = DF(d, "continue_%d", d->tmp);
    }
    DW(d, head);
    TOP(d)->loops += 1;
    md_vec_push(&L(d)->loop_labels, label);
    kw_in(d->w);
    dyn_loop_first(d);
    if (label) {
        DW(d, "do");
        kw_in(d->w);
        d->ops.block(d, loop_body);
        kw_out(d->w);
        DW(d, "end");
        DW(d, DF(d, "::%s::", label));
    } else {
        d->ops.block(d, loop_body);
    }
    kw_out(d->w);
    L(d)->loop_labels.count--;
    TOP(d)->loops -= 1;
    DW(d, "end");
}

typedef struct {
    const char *code;
    IrKind kind;
} Exit;

static void try_(Dyn *d, const IrNode *s) {
    d->tmp += 1;
    int n = d->tmp;
    const char *ok = DF(d, "ok_%d", n), *st = DF(d, "st_%d", n), *rv = DF(d, "rv_%d", n);
    DW(d, DF(d, "local %s, %s, %s = pcall(function()", ok, st, rv));
    md_vec_push(&L(d)->frames, ((Frame){true, 0}));
    kw_in(d->w);
    d->ops.block(d, &s->body);
    kw_out(d->w);
    L(d)->frames.count--;
    DW(d, "end)");
    DW(d, DF(d, "if not %s then", ok));
    kw_in(d->w);
    DW(d, DF(d, "if not mdc.is_error(%s) then error(%s, 0) end", st, st));
    if (s->var) DW(d, DF(d, "local %s = %s", d->ops.var(d, s->var), st));
    d->ops.block(d, &s->handler);
    kw_out(d->w);
    Exit exits[3];
    size_t count = 0;
    if (returns(&s->body)) exits[count++] = (Exit){"r", IR_RETURN};
    if (escapes(&s->body, IR_BREAK)) exits[count++] = (Exit){"b", IR_BREAK};
    if (escapes(&s->body, IR_CONTINUE)) exits[count++] = (Exit){"c", IR_CONTINUE};
    for (size_t i = 0; i < count; ++i) {
        DW(d, DF(d, "elseif %s == \"%s\" then", st, exits[i].code));
        kw_in(d->w);
        L(d)->last = true;
        if (exits[i].kind == IR_RETURN) {
            jump(d, TOP(d)->try_ ? DF(d, "return \"r\", %s", rv) : DF(d, "return %s", rv));
        } else {
            d->ops.stmt(d, ir_node(d->A, exits[i].kind, s->line, NULL));
        }
        kw_out(d->w);
    }
    DW(d, "end");
}

static void close_(Dyn *d) { DW(d, "end"); }
static const char *if_open(Dyn *d, const char *c) { return DF(d, "if %s then", c); }
static const char *elif_open(Dyn *d, const char *c) { return DF(d, "elseif %s then", c); }
static const char *while_open(Dyn *d, const char *c) { return DF(d, "while %s do", c); }
static void if_then(Dyn *d, const char *cond, const char *action) { DW(d, DF(d, "if %s then %s end", cond, action)); }

static const char *for_range_open(Dyn *d, const IrNode *s) {
    /* Lua 5.5 makes a for loop's variable read-only: when the body gives it a new value (which lasts until the next
     * step, as in Python), the loop names a hidden variable and the body starts with a local copy */
    const char *v = d->ops.var(d, s->var);
    if (kit_range_hidden(s)) {
        const char *h = d->ops.var(d, DF(d, "mdc_%s", s->var));
        d->loop_first = DF(d, "local %s = %s", v, h);
        v = h;
    }
    if (s->has_step_const && s->step_const != 0) {
        int64_t k = s->step_const;
        /* stop - 1 would wrap around at the smallest integer (stop + 1 at the largest): a stop that is not a constant
         * goes through mdc.below (mdc.above) */
        const char *stop = kit_const_bound(s->stop) ? DF(d, "%s %s 1", DE(d, s->stop, PREC_ADD), k > 0 ? "-" : "+")
                                                    : DF(d, "mdc.%s(%s)", k > 0 ? "below" : "above", D0(d, s->stop));
        const char *step = k == 1 ? "" : DF(d, ", %lld", (long long)k);
        const char *start = D0(d, s->start);
        if (kit_range_wraps(s)) {
            /* Lua 5.3 goes on past the largest integer, from the smallest one. */
            if (!kit_const_bound(s->start)) return DF(d, "for %s in mdc.steps(%s, %s, %lld) do", v, start, D0(d, s->stop), (long long)k);
            const char *check = DF(d, "if %s %s %s then break end", v, k > 0 ? "<" : ">", start);
            d->loop_first = d->loop_first ? DF(d, "%s\n%s", check, d->loop_first) : check;
        }
        return DF(d, "for %s = %s, %s%s do", v, start, stop, step);
    }
    const char *start = D0(d, s->start);
    const char *stop = D0(d, s->stop);
    return DF(d, "for _, %s in mdc.iter(mdc.range(%s, %s, %s)) do", v, start, stop, D0(d, s->step));
}

static const char *foreach_open(Dyn *d, const IrNode *s) {
    const char *it = D0(d, s->iter);
    IrStrs vs = {0};
    for (size_t i = 0; i < s->vars.count; ++i) md_vec_push(&vs, d->ops.var(d, s->vars.items[i]));
    const char *out;
    if (IS(s->kind, "items")) out = DF(d, "for %s, %s in mdc.items(%s) do", vs.items[0], vs.items[1], it);
    else if (IS(s->kind, "keys")) out = DF(d, "for %s in mdc.items(%s) do", vs.items[0], it);
    else if (IS(s->kind, "values")) out = DF(d, "for _, %s in mdc.items(%s) do", vs.items[0], it);
    else if (IS(s->kind, "str")) out = DF(d, "for _, %s in mdc.iter(mdc.chars(%s)) do", vs.items[0], it);
    else out = DF(d, "for _, %s in mdc.iter(%s) do", vs.items[0], it);
    md_vec_free(&vs);
    return out;
}

static const char *raise_(Dyn *d, const char *msg) { return DF(d, "mdc.raise_error(%s)", msg); }

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX) {
        const char *obj = D0(d, target->obj);
        const char *index = D0(d, target->index);
        const char *v = D0(d, value);
        d->ops.line(d, DF(d, "mdc.%s(%s, %s, %s)", IS(target->recv, "dict") ? "set_key" : "set_at", obj, index, v));
    } else {
        const char *t = D0(d, target);
        d->ops.line(d, DF(d, "%s = %s", t, D0(d, value)));
    }
}

static const char *expr_stmt(Dyn *d, const IrNode *x) {
    const char *code = D0(d, x);
    /* Lua only allows calls as statements */
    return ends_with(code, ")") ? code : DF(d, "local _ = %s", code);
}

/* ------------------------------------------------------------------------------------------------ expressions */

static DEx e_(Dyn *d, const IrNode *x) {
    if (x->k == IR_IFEXP) {
        const IrType *t = x->then_x->ty;
        bool safe = !ir_teq(t, T_BOOL) && !ir_teq(t, T_NONE) && t->kind != TY_OPT && t->kind != TY_VAR;
        const char *c = safe ? DE(d, x->cond, PREC_AND + 1) : D0(d, x->cond);
        const char *a = safe ? DE(d, x->then_x, PREC_AND + 1) : D0(d, x->then_x);
        const char *b = safe ? DE(d, x->else_x, PREC_OR + 1) : D0(d, x->else_x);
        if (safe) return (DEx){DF(d, "%s and %s or %s", c, a, b), PREC_OR};
        return (DEx){DF(d, "(function() if %s then return %s end return %s end)()", c, a, b), A_};
    }
    return dyn_base_e_(d, x);
}

static const char *lit_str(Dyn *d, const char *s) {
    MdBuf out = {0};
    md_buf_putc(&out, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        if (*p == '\\' || *p == '"') {
            md_buf_putc(&out, '\\');
            md_buf_putc(&out, (char)*p);
        } else if (*p == '\n') md_buf_put(&out, "\\n");
        else if (*p == '\t') md_buf_put(&out, "\\t");
        else if (*p == '\r') md_buf_put(&out, "\\r");
        else if (*p < 32 || *p == 127) md_buf_printf(&out, "\\%03d", *p);
        else md_buf_putc(&out, (char)*p);
    }
    md_buf_putc(&out, '"');
    char *text = md_buf_take(&out, d->A);
    md_buf_free(&out);
    return text;
}

static const char *lit_float(Dyn *d, double v) {
    if (isinf(v)) return v > 0 ? "math.huge" : "-math.huge";
    if (isnan(v)) return "(0 / 0)";
    return kit_repr_float(d->A, v);
}

static const char *lit_int(Dyn *d, int64_t v) {
    return v == INT64_MIN ? "math.mininteger" : DF(d, "%lld", (long long)v);
}

static const char *concat(Dyn *d, const char *a, const char *b) { return DF(d, "%s .. %s", a, b); }

static const char *op_ne(Dyn *d, const IrType *t) {
    (void)d;
    (void)t;
    return "~=";
}

static DEx binop(Dyn *d, const char *op, const IrNode *left, const IrNode *right, const IrType *ty) {
    if ((IS(op, "//") || IS(op, "%")) && ir_teq(ty, T_INT)) {
        int p = kit_prec(op);
        const char *l = DE(d, left, p);
        return (DEx){DF(d, "%s %s %s", l, op, DE(d, right, p + 1)), p};
    }
    if (IS(op, "+") && ir_teq(ty, T_STR)) {
        const char *l = DE(d, left, PREC_ADD + 1);
        return (DEx){DF(d, "%s .. %s", l, DE(d, right, PREC_ADD)), PREC_ADD};
    }
    return dyn_base_binop(d, op, left, right, ty);
}

static DEx fpow(Dyn *d, const char *a, const char *b) { return (DEx){DF(d, "%s ^ %s", a, b), PREC_POW}; }

static const char *is_none(Dyn *d, const char *v, bool negate) { return DF(d, "%s %s nil", v, negate ? "~=" : "=="); }
static const char *dict_get(Dyn *d, const char *dict, const char *key) { return DF(d, "mdc.get_key(%s, %s)", dict, key); }
static const char *list_get(Dyn *d, const char *xs, const char *i) { return DF(d, "mdc.at(%s, %s)", xs, i); }

static const char *list_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    (void)ty;
    return DF(d, "mdc.list(%s)", kit_join(d->A, elems, ", "));
}

static const char *set_lit(Dyn *d, const IrStrs *elems, const IrType *ty) {
    (void)ty;
    return DF(d, "mdc.set_of(mdc.list(%s))", kit_join(d->A, elems, ", "));
}

static const char *dict_lit(Dyn *d, const IrStrs *keys, const IrStrs *values, const IrType *ty) {
    (void)ty;
    IrStrs parts = {0};
    for (size_t i = 0; i < keys->count; ++i) md_vec_push(&parts, DF(d, "%s, %s", keys->items[i], values->items[i]));
    const char *s = DF(d, "mdc.dict_of(%s)", kit_join(d->A, &parts, ", "));
    md_vec_free(&parts);
    return s;
}

static const char *length(Dyn *d, const char *v, const char *kind) {
    if (IS(kind, "str")) return DF(d, "utf8.len(%s)", v);
    if (IS(kind, "list")) return DF(d, "%s.n", v);
    return DF(d, "mdc.len(%s)", v);
}

static const char *print_(Dyn *d, const IrNode *x) {
    if (x->args.count == 1 && ir_teq(x->args.items[0]->ty, T_STR)) return DF(d, "print(%s)", D0(d, x->args.items[0]));
    return dyn_base_print_(d, x);
}

static const char *to_float(Dyn *d, const char *v) { return DF(d, "%s + 0.0", v); }

static DEx builtin(Dyn *d, const IrNode *x) {
    if (IS(x->name, "float") && !ir_teq(x->args.items[0]->ty, T_STR))
        return (DEx){DF(d, "%s + 0.0", DE(d, x->args.items[0], PREC_ADD)), PREC_ADD};
    return dyn_base_builtin(d, x);
}

/* ------------------------------------------------------------------------------------------------ declarations */

static const char *params(Dyn *d, const IrFunc *f) {
    IrStrs names = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&names, d->ops.var(d, f->params.items[i]->name));
    const char *s = kit_join(d->A, &names, ", ");
    md_vec_free(&names);
    return s;
}

static void doc(Dyn *d, const char *text) {
    if (!text || !*text) return;
    IrStrs lines = {0};
    kit_doc_comment(d->A, text, "--", &lines);
    for (size_t i = 0; i < lines.count; ++i) DW(d, lines.items[i]);
    md_vec_free(&lines);
}

static void func(Dyn *d, const IrFunc *f, const IrClass *owner) {
    doc(d, f->doc);
    const char *head;
    if (!owner) head = DF(d, "function %s(%s)", d->ops.fname(d, f->name), params(d, f));
    else if (f->static_) head = DF(d, "function %s.%s(%s)", owner->name, d->ops.mname(d, f->name), params(d, f));
    else head = DF(d, "function %s:%s(%s)", owner->name, d->ops.mname(d, f->name), params(d, f));
    DW(d, head);
    kw_in(d->w);
    body(d, &f->body);
    kw_out(d->w);
    DW(d, "end");
    kw_empty(d->w);
}

static void cls(Dyn *d, const IrClass *c) {
    MdArena *A = d->A;
    if (ir_is_interface(c)) {
        IrStrs names = {0};
        md_map_each(&c->methods, me) md_vec_push(&names, me->key);
        DW(d, DF(d, "-- interface %s: %s (duck typed)", c->name, names.count ? kit_join(A, &names, ", ") : "no methods"));
        md_vec_free(&names);
        kw_empty(d->w);
        return;
    }
    doc(d, c->doc);
    DW(d, DF(d, "%s = mdc.class(%s)", c->name, c->base ? c->base->name : ""));
    if (ir_is_record(c)) DW(d, DF(d, "%s.mdc_record = true", c->name));
    IrFields ctor = {0};
    dyn_ctor_order(d, c->name, &ctor);
    IrStrs names = {0};
    for (size_t i = 0; i < ctor.count; ++i) md_vec_push(&names, d->ops.var(d, ctor.items[i]->name));
    const char *order = kit_join(A, &names, ", ");
    md_vec_free(&names);
    md_vec_free(&ctor);
    const char *more = *order ? DF(d, ", %s", order) : "";
    kw_empty(d->w);
    DW(d, DF(d, "function %s.new(%s)", c->name, order));
    DW(d, DF(d, "  local self = setmetatable({}, %s)", c->name));
    DW(d, DF(d, "  %s._init(self%s)", c->name, more));
    DW(d, "  return self");
    DW(d, "end");
    kw_empty(d->w);
    DW(d, DF(d, "function %s._init(self%s)", c->name, more));
    kw_in(d->w);
    if (c->base) {
        IrFields base_order = {0};
        dyn_ctor_order(d, c->base->name, &base_order);
        IrStrs base_names = {0};
        for (size_t i = 0; i < base_order.count; ++i) md_vec_push(&base_names, d->ops.var(d, base_order.items[i]->name));
        const char *base = kit_join(A, &base_names, ", ");
        DW(d, DF(d, "%s._init(self%s)", c->base->name, *base ? DF(d, ", %s", base) : ""));
        md_vec_free(&base_names);
        md_vec_free(&base_order);
    }
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "%s = %s", d->ops.field(d, "self", c->fields.items[i]->name), d->ops.var(d, c->fields.items[i]->name)));
    DynRules rules = {0};
    d->ops.rules(d, c, &rules);
    for (size_t i = 0; i < rules.count; ++i)
        DW(d, DF(d, "if %s then mdc.raise_error(%s) end", rules.items[i].cond, d->ops.lit_str(d, rules.items[i].msg)));
    md_vec_free(&rules);
    if (c->post_init) body(d, &c->post_init->body);
    kw_out(d->w);
    DW(d, "end");
    kw_empty(d->w);
    md_map_each(&c->methods, me) {
        IrFunc *f = me->value;
        if (!f->abstract) func(d, f, c);
    }
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!dyn_has_str(d, c->name)) {
        IrStrs parts = {0};
        md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s(", c->name)));
        for (size_t i = 0; i < fields.count; ++i) {
            md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s%s=", i == 0 ? "" : ", ", fields.items[i]->name)));
            md_vec_push(&parts, DF(d, "mdc.repr(%s)", d->ops.field(d, "self", fields.items[i]->name)));
        }
        md_vec_push(&parts, d->ops.lit_str(d, ")"));
        DW(d, DF(d, "function %s:mdc_str()", c->name));
        DW(d, DF(d, "  return %s", kit_join(A, &parts, " .. ")));
        DW(d, "end");
        kw_empty(d->w);
        md_vec_free(&parts);
    }
    if (ir_is_record(c) && !md_map_has(&c->methods, "__eq__")) {
        IrStrs conds = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&conds, DF(d, "mdc.eq(%s, %s)", d->ops.field(d, "self", fields.items[i]->name),
                                   d->ops.field(d, "other", fields.items[i]->name)));
        DW(d, DF(d, "function %s:mdc_eq(other)", c->name));
        DW(d, DF(d, "  return %s", conds.count ? kit_join(A, &conds, " and ") : "true"));
        DW(d, "end");
        kw_empty(d->w);
        md_vec_free(&conds);
    }
    md_vec_free(&fields);
}

static const char *module_text(Dyn *d) {
    const IrModule *m = d->m;
    MdArena *A = d->A;
    DW(d, DF(d, "-- %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, DF(d, "-- Run: lua %s.lua   (Lua 5.4+)", m->name));
    DW(d, "package.path = (arg and arg[0] and arg[0]:match(\"^(.*[/\\\\])\") or \"./\") .. \"?.lua;\" .. package.path");
    DW(d, "local mdc = require(\"mdc\")");
    kw_empty(d->w);
    IrClassVec order = {0};
    ir_class_order(m, &order);
    IrStrs names = {0};
    md_map_each(&m->enums, ee) md_vec_push(&names, ((IrEnum *)ee->value)->name);
    for (size_t i = 0; i < order.count; ++i)
        if (!ir_is_interface(order.items[i])) md_vec_push(&names, order.items[i]->name);
    md_map_each(&m->funcs, fe) md_vec_push(&names, d->ops.fname(d, fe->key));
    md_map_each(&m->consts, ce) md_vec_push(&names, d->ops.const_ref(d, ce->key));
    md_vec_push(&names, "main");
    for (size_t i = 0; i < names.count; i += 12) {
        IrStrs chunk = {names.items + i, names.count - i < 12 ? names.count - i : 12, 0};
        DW(d, DF(d, "local %s", kit_join(A, &chunk, ", ")));
    }
    md_vec_free(&names);
    kw_empty(d->w);
    md_map_each(&m->enums, ee) {
        IrEnum *e = ee->value;
        IrStrs members = {0};
        for (size_t i = 0; i < e->members.count; ++i)
            md_vec_push(&members, DF(d, "%s, %lld", d->ops.lit_str(d, e->members.items[i].name),
                                     (long long)e->members.items[i].value));
        DW(d, DF(d, "%s = mdc.enum(%s, %s)", e->name, d->ops.lit_str(d, e->name), kit_join(A, &members, ", ")));
        md_vec_free(&members);
    }
    if (m->enums.live) kw_empty(d->w);
    for (size_t i = 0; i < order.count; ++i) cls(d, order.items[i]);
    md_vec_free(&order);
    IrStrs top = {0}, native = {0};
    kit_native_source(A, m, &PACK, d->spec, "--", NULL, false, &top, &native);
    for (size_t i = 0; i < native.count; ++i) DW(d, native.items[i]);
    md_vec_free(&top);
    md_vec_free(&native);
    md_map_each(&m->funcs, fe) {
        IrFunc *f = fe->value;
        if (!f->native) func(d, f, NULL);
    }
    md_map_each(&m->consts, ce) {
        IrConst *k = ce->value;
        DW(d, DF(d, "%s = %s", d->ops.const_ref(d, k->name), D0(d, k->value)));
    }
    if (m->consts.live) kw_empty(d->w);
    DW(d, "function main()");
    kw_in(d->w);
    d->ops.block(d, &m->main);
    kw_out(d->w);
    DW(d, "end");
    kw_empty(d->w);
    DW(d, "mdc.run(main)");
    return kw_text(d->w);
}

static void setup(Dyn *d, Lua *lua, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    memset(lua, 0, sizeof *lua);
    md_vec_push(&lua->frames, ((Frame){false, 0}));
    d->lang = lua;
    d->comment = "--";
    d->reserved = RESERVED;
    d->AND = "and";
    d->OR = "or";
    d->NOT = "not ";
    d->w = kw_new(A, d->indent_unit);
    DynOps *o = &d->ops;
    o->mname = mname;
    o->const_ref = const_ref;
    o->rt = rt;
    o->field = field;
    o->mcall = mcall;
    o->new_ = new_;
    o->static_call = static_call;
    o->super_call = super_call;
    o->lambda_ = lambda_;
    o->func_ref = func_ref;
    o->call_value = call_value;
    o->block = block;
    o->stmt = stmt;
    o->loop = loop;
    o->try_ = try_;
    o->close = close_;
    o->if_open = if_open;
    o->elif_open = elif_open;
    o->while_open = while_open;
    o->if_then = if_then;
    o->for_range_open = for_range_open;
    o->foreach_open = foreach_open;
    o->raise_ = raise_;
    o->assign = assign;
    o->expr_stmt = expr_stmt;
    o->e_ = e_;
    o->lit_str = lit_str;
    o->lit_float = lit_float;
    o->lit_int = lit_int;
    o->concat = concat;
    o->op_ne = op_ne;
    o->binop = binop;
    o->fpow = fpow;
    o->is_none = is_none;
    o->dict_get = dict_get;
    o->list_get = list_get;
    o->list_lit = list_lit;
    o->set_lit = set_lit;
    o->dict_lit = dict_lit;
    o->length = length;
    o->print_ = print_;
    o->to_float = to_float;
    o->builtin = builtin;
    dyn_func_names(d);
}

/* ------------------------------------------------------------------------------------------------ the pack */

typedef struct {
    const IrModule *m;
    const char *spec;
    const MdFiles *out;
} EmitCtx;

static void run(void *ctx, BkFail *fail) {
    EmitCtx *c = ctx;
    MdArena A = {0};
    Dyn d;
    Lua lua;
    setup(&d, &lua, &A, c->m, c->spec, fail);
    bk_file(c->out, md_format(&A, "%s.lua", c->m->name), module_text(&d));
    for (size_t i = 0; i < MD_RUNTIME_FILE_COUNT; ++i) bk_file(c->out, md_runtime_files[i].path, md_runtime_files[i].text);
    md_vec_free(&lua.frames);
    md_arena_free(&A);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    EmitCtx c = {m, spec_name, out};
    return bk_emit(out, run, &c);
}

static char *native_sig(const IrModule *m, const IrFunc *f) {
    MdArena A = {0};
    BkFail fail;
    Dyn d;
    Lua lua;
    setup(&d, &lua, &A, m, "", &fail);
    char *out = bk_strdup(DF(&d, "function %s(%s)", f->name, params(&d, f)));
    md_vec_free(&lua.frames);
    md_arena_free(&A);
    return out;
}

static char *find_lua(const MdHost *host) {
    return bk_find_tool(host, (const char *const[]){"lua", "lua5.5", "lua5.4", "lua54", "lua5.3", "lua53", NULL}, NULL);
}

static char *available(const MdHost *host) {
    char *lua = find_lua(host);
    if (!lua) return bk_strdup("no lua on PATH (install Lua 5.3+)");
    char *out = host->capture((const char *const[]){lua, "-e", "io.write(_VERSION)", NULL});
    free(lua);
    const char *text = out ? out : "";
    /* out.split()[-1].split(".") */
    const char *last = text, *p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
        if (*p) last = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') ++p;
    }
    int major = 0, minor = 0, used = 0;
    char *why = NULL;
    MdArena A = {0};
    if (sscanf(last, "%d.%d%n", &major, &minor, &used) != 2 || (last[used] && last[used] != '\n' && last[used] != ' ')) {
        why = bk_strdup(md_format(&A, "can't tell the Lua version (%s); needs 5.3+", kit_repr_str(&A, text)));
    } else if (major < 5 || (major == 5 && minor < 3)) {
        why = bk_strdup(md_format(&A, "%s is too old (needs Lua 5.3+)", text));
    }
    md_arena_free(&A);
    free(out);
    return why;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
    char *lua = find_lua(host);
    const char *tool = bk_keep(lua ? lua : "lua");
    free(lua);
    return (MdRunCommands){NULL, NULL, bk_argv(tool, bk_keepf("%s/%s.lua", out_dir, project), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "lua", "Lua", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "--", NULL,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
