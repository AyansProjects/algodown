/* Check the table and each instruction before any engine sees the pipeline. */
#include "check.h"
#include "pyast.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    MdArena *a;
    MdErrors *errors;
    IrData *data;
    IrDataStep **tail;
    size_t line, width;
} Data;

static MD_NORETURN void problem(Data *d, const char *reason) {
    md_raise(d->errors, md_error(reason, d->line, "Data documents are not in this release; algodown/schema/grammar.md shows the form"));
}

static bool numeric(const char *kind) {
    return md_equal(kind, "int") || md_equal(kind, "number");
}

static const char *common(Data *d, const char *a, const char *b) {
    if (md_equal(a, b)) return a;
    if (numeric(a) && numeric(b)) return "number";
    problem(d, md_format(d->a, "incompatible data types %s and %s", a, b));
}

static IrDataExpr *node(Data *d, const char *op, const char *type, const char *value,
                        IrDataExpr *x, IrDataExpr *y, IrDataExpr *z) {
    IrDataExpr *e = md_alloc(d->a, sizeof *e);
    *e = (IrDataExpr){op, type, value, {x, y, z}};
    return e;
}

static void step(Data *d, const char *op, const char *name, IrDataExpr *expr) {
    IrDataStep *s = md_alloc(d->a, sizeof *s);
    *s = (IrDataStep){d->line, op, name, expr, NULL};
    *d->tail = s;
    d->tail = &s->next;
}

/* Reconstruct the visible schema in order. A dropped column is no longer in scope. */
static const char *lookup(Data *d, const char *name) {
    const char *type = NULL;
    for (IrDataStep *s = d->data->steps; s; s = s->next) {
        if (!md_equal(name, s->name)) continue;
        if (md_equal(s->op, "column") || md_equal(s->op, "add")) type = s->expr->type;
        if (md_equal(s->op, "remove")) type = NULL;
    }
    return type;
}

static void declare(Data *d, const char *name) {
    if (md_equal(name, "True") || md_equal(name, "False") || md_equal(name, "None"))
        problem(d, "a column name cannot be a literal");
    if (!*name || (*name >= '0' && *name <= '9') ||
        strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") != strlen(name))
        problem(d, md_format(d->a, "expected a column identifier, got `%s`", name));
    if (lookup(d, name)) problem(d, md_format(d->a, "column `%s` already exists", name));
    ++d->width;
}

static IrDataExpr *column(Data *d, const char *name) {
    const char *type = lookup(d, name);
    if (!type) problem(d, md_format(d->a, "unknown column `%s`", name));
    return node(d, "col", type, name, NULL, NULL, NULL);
}

static IrDataExpr *literal(Data *d, const char *type, const char *value) {
    return node(d, "lit", type, value, NULL, NULL, NULL);
}

static IrDataExpr *convert(Data *d, IrDataExpr *e, const char *type) {
    if (md_equal(e->type, type)) return e;
    if (md_equal(type, "number") && md_equal(e->type, "int"))
        return node(d, "float", type, NULL, e, NULL, NULL);
    problem(d, md_format(d->a, "expected %s, got %s", type, e->type));
}

static IrDataExpr *binary(Data *d, PyOp op, IrDataExpr *x, IrDataExpr *y) {
    static const char *const ops[] = {
        [PY_Add] = "+", [PY_Sub] = "-", [PY_Mult] = "*", [PY_Div] = "/", [PY_Mod] = "%", [PY_Pow] = "**",
        [PY_And] = "and", [PY_Or] = "or", [PY_Eq] = "==", [PY_NotEq] = "!=", [PY_Lt] = "<",
        [PY_LtE] = "<=", [PY_Gt] = ">", [PY_GtE] = ">="
    };
    if ((size_t)op >= sizeof ops / sizeof *ops || !ops[op]) problem(d, "unsupported data operator");
    const char *type = common(d, x->type, y->type);
    bool comparison = op >= PY_Eq;
    if (op == PY_And || op == PY_Or) {
        if (!md_equal(type, "bool")) problem(d, "logical operators require bool operands");
    } else if (!comparison && !numeric(type)) problem(d, "arithmetic requires numbers");
    if (op == PY_Div || op == PY_Pow) type = "number";
    IrDataExpr *left = convert(d, x, type), *right = convert(d, y, type);
    return node(d, ops[op], comparison ? "bool" : type, NULL, left, right, NULL);
}

static IrDataExpr *expression(Data *d, PyNode *n, unsigned depth) {
    if (depth > 48) problem(d, "data expression is nested too deeply");
    if (n->kind == PY_Name) return column(d, n->u.Name.id);
    if (n->kind == PY_Constant) {
        PyConst c = n->u.Constant;
        if (c.kind == PY_C_INT && !c.big) return literal(d, "int", c.digits);
        if (c.kind == PY_C_FLOAT && isfinite(c.floating)) return literal(d, "number", py_float_repr(d->a, c.floating));
        if (c.kind == PY_C_STR && strlen(c.text) == c.size) return literal(d, "text", c.text);
        if (c.kind == PY_C_TRUE || c.kind == PY_C_FALSE) return literal(d, "bool", c.kind == PY_C_TRUE ? "True" : "False");
        problem(d, "expected a finite number, signed 64-bit integer, text or boolean");
    }
    if (n->kind == PY_UnaryOp) {
        PyOp op = n->u.UnaryOp.op;
        PyNode *operand = n->u.UnaryOp.operand;
        if (op == PY_USub && operand->kind == PY_Constant && operand->u.Constant.kind == PY_C_INT &&
            md_equal(operand->u.Constant.digits, "9223372036854775808")) return literal(d, "int", "-9223372036854775808");
        IrDataExpr *x = expression(d, operand, depth + 1);
        if (op == PY_Not) return node(d, "not", "bool", NULL, convert(d, x, "bool"), NULL, NULL);
        if (!numeric(x->type) || (op != PY_USub && op != PY_UAdd)) problem(d, "expected a numeric sign");
        if (op == PY_UAdd) return x;
        if (md_equal(x->op, "lit") && *x->value != '-') return literal(d, x->type, md_format(d->a, "-%s", x->value));
        return node(d, "neg", x->type, NULL, x, NULL, NULL);
    }
    if (n->kind == PY_BinOp) {
        IrDataExpr *x = expression(d, n->u.BinOp.left, depth + 1);
        return binary(d, n->u.BinOp.op, x, expression(d, n->u.BinOp.right, depth + 1));
    }
    if (n->kind == PY_BoolOp || n->kind == PY_Compare) {
        bool cmp = n->kind == PY_Compare;
        PyList list = cmp ? n->u.Compare.comparators : n->u.BoolOp.values;
        if (list.count > 24) problem(d, "split this condition into shorter steps");
        IrDataExpr *x = expression(d, cmp ? n->u.Compare.left : list.items[0], depth + 1);
        IrDataExpr *result = cmp ? NULL : x;
        for (size_t i = cmp ? 0 : 1; i < list.count; ++i) {
            IrDataExpr *y = expression(d, list.items[i], depth + 1);
            IrDataExpr *test = cmp ? binary(d, n->u.Compare.ops[i], x, y) : y;
            result = result ? binary(d, cmp ? PY_And : n->u.BoolOp.op, result, test) : test;
            x = y;
        }
        return result;
    }
    if (n->kind == PY_Call && n->u.Call.func->kind == PY_Name && !n->u.Call.keywords.count) {
        const char *fn = n->u.Call.func->u.Name.id;
        PyList args = n->u.Call.args;
        size_t arity = md_equal(fn, "clip") || md_equal(fn, "if_else") ? 3 : md_equal(fn, "round") ? 2 : 1;
        if (args.count != arity) problem(d, md_format(d->a, "%s expects %zu arguments", fn, arity));
        IrDataExpr *x = expression(d, args.items[0], depth + 1);
        IrDataExpr *y = arity > 1 ? expression(d, args.items[1], depth + 1) : NULL;
        IrDataExpr *z = arity > 2 ? expression(d, args.items[2], depth + 1) : NULL;
        const char *type = x->type;
        if (md_equal(fn, "is_null")) type = "bool";
        else if (md_equal(fn, "if_else")) {
            convert(d, x, "bool");
            type = common(d, y->type, z->type);
            y = convert(d, y, type);
            z = convert(d, z, type);
        } else if (md_equal(fn, "hour") || md_equal(fn, "weekday")) {
            convert(d, x, "time");
            type = "int";
        } else if (md_equal(fn, "round") || md_equal(fn, "clip") || md_equal(fn, "abs")) {
            if (!numeric(type)) problem(d, "expected a number");
            if (md_equal(fn, "round")) {
                if (!md_equal(y->op, "lit") || !md_equal(y->type, "int") ||
                    strtol(y->value, NULL, 10) < -15 || strtol(y->value, NULL, 10) > 15)
                    problem(d, "round requires a whole number of places from -15 to 15");
                type = "number";
            } else if (md_equal(fn, "clip")) {
                type = common(d, type, common(d, y->type, z->type));
                y = convert(d, y, type);
                z = convert(d, z, type);
            }
            x = convert(d, x, type);
        } else problem(d, md_format(d->a, "unsupported data function `%s`", fn));
        return node(d, fn, type, NULL, x, y, z);
    }
    problem(d, "unsupported data expression");
}

static IrDataExpr *parse(Data *d, const char *text) {
    PySyntaxError error = {0};
    PyNode *n = py_parse_expression(d->a, text, &error);
    if (!n) problem(d, md_format(d->a, "invalid data expression: %s", error.msg));
    return expression(d, n, 0);
}

/* A bound in the column table is a number as school mathematics writes it (docs/semantics.md, "Numbers from text"). */
static IrDataExpr *bound(Data *d, IrDataExpr *col, PyOp op, const char *value) {
    const char *text = md_strip(d->a, value);
    if (!md_number_text(text, false))
        md_raise(d->errors, md_error(md_format(d->a, "bound `%s` is not a number", text), d->line,
                                     "write digits with an optional sign, decimal point and exponent, such as 0, -40 or 2.5"));
    bool whole = !strpbrk(text, ".eE");
    errno = 0;
    if (whole) (void)strtoll(text, NULL, 10);
    if (whole ? errno == ERANGE : !isfinite(strtod(text, NULL)))
        problem(d, md_format(d->a, "bound `%s` is outside the range of a %s", text,
                             whole ? "whole number (64 bits)" : "number (binary64)"));
    IrDataExpr *n = parse(d, text);
    if (!numeric(n->type) || !md_equal(n->op, "lit")) problem(d, "expected a numeric bound");
    return binary(d, op, col, n);
}

static void rules(Data *d, const char *name, const char *text) {
    IrDataExpr *col = column(d, name);
    IrDataExpr *missing = node(d, "is_null", "bool", NULL, col, NULL, NULL);
    while (*text) {
        const char *comma = strchr(text, ',');
        const char *r = md_strip(d->a, comma ? md_strndup(d->a, text, (size_t)(comma - text)) : text);
        const char *range = strstr(r, "..");
        IrDataExpr *test = NULL;
        if (md_equal(r, "required")) {
            step(d, "rule", name, node(d, "not", "bool", NULL, missing, NULL, NULL));
        } else {
            if (md_starts_with(r, "one of ") && md_equal(col->type, "text")) {
                const char *p = text + 7;
                size_t choices = 0;
                do {
                    if (++choices > 32) problem(d, "one of accepts up to 32 choices");
                    comma = strchr(p, ',');
                    const char *item = md_strip(d->a, comma ? md_strndup(d->a, p, (size_t)(comma - p)) : p);
                    if (!*item) problem(d, "empty one of choice");
                    IrDataExpr *eq = binary(d, PY_Eq, col, literal(d, "text", item));
                    test = test ? binary(d, PY_Or, test, eq) : eq;
                    if (comma) p = comma + 1;
                } while (comma);
            } else if (range) {
                IrDataExpr *low = bound(d, col, PY_GtE, md_strndup(d->a, r, (size_t)(range - r)));
                IrDataExpr *high = bound(d, col, PY_LtE, range + 2);
                test = binary(d, PY_And, low, high);
            } else if (*r == '<' || *r == '>') {
                bool inclusive = r[1] == '=';
                PyOp op = *r == '<' ? (inclusive ? PY_LtE : PY_Lt) : (inclusive ? PY_GtE : PY_Gt);
                test = bound(d, col, op, r + 1 + inclusive);
            } else problem(d, md_format(d->a, "unsupported data rule `%s`", r));
            step(d, "rule", name, binary(d, PY_Or, missing, test));
        }
        if (!comma) break;
        text = md_strip(d->a, comma + 1);
        if (!*text) problem(d, "missing rule after comma");
    }
}

static void table(Data *d, const MdNode *t) {
    if (d->width || t->child_count != 2) problem(d, "expected one nonempty column table");
    const MdNode *head = t->children[0]->children[0], *body = t->children[1];
    if ((head->child_count != 2 && head->child_count != 3) ||
        !md_equal(md_markdown_inline(head->children[0]), "column") ||
        !md_equal(md_markdown_inline(head->children[1]), "type") ||
        (head->child_count == 3 && !md_equal(md_markdown_inline(head->children[2]), "rule")))
        problem(d, "expected column, type and optionally rule in the header");
    for (size_t i = 0; i < body->child_count; ++i) {
        const MdNode *r = body->children[i];
        d->line = r->map[0] + 1;
        const char *name = md_markdown_inline(r->children[0]);
        const char *type = md_markdown_inline(r->children[1]);
        declare(d, name);
        if (!numeric(type) && !md_equal(type, "text") && !md_equal(type, "time") && !md_equal(type, "bool"))
            problem(d, md_format(d->a, "unsupported column type `%s`", type));
        step(d, "column", name, node(d, "col", type, name, NULL, NULL, NULL));
        if (r->child_count == 3) rules(d, name, md_markdown_inline(r->children[2]));
    }
}

static const char *take(Data *d, const char **text) {
    const char *p = *text;
    const char *end = *p == '`' ? strchr(p + 1, '`') : NULL;
    if (!end || end == p + 1) problem(d, "enclose the name or expression in backticks");
    *text = end + 1;
    return md_strndup(d->a, p + 1, (size_t)(end - p - 1));
}

static void instruction(Data *d, const char *text) {
    const char *p = text;
    if (md_istarts_with(p, "source: ")) {
        if (d->data->source) problem(d, "duplicate data source");
        p += 8;
        const char *path = take(d, &p);
        if (!md_ends_with(path, ".csv") || *path == '/' || strchr(path, ':') || strchr(path, '\\'))
            problem(d, "expected a local relative CSV path");
        d->data->source = path;
        d->data->source_line = d->line;
    } else if (md_istarts_with(p, "source on ")) {
        problem(d, "remote sources are unsupported here, use a local CSV source");
    } else if (!d->width) {
        problem(d, "supply a column table before data instructions");
    } else if (md_istarts_with(p, "keep rows where ") || md_istarts_with(p, "drop rows where ")) {
        bool keep = md_istarts_with(p, "keep");
        p += 16;
        step(d, keep ? "keep" : "drop", "", convert(d, parse(d, take(d, &p)), "bool"));
    } else if (md_istarts_with(p, "add ")) {
        p += 4;
        const char *name = take(d, &p);
        declare(d, name);
        if (!md_starts_with(p, " = ")) problem(d, "expected = after the new column name");
        p += 3;
        step(d, "add", name, parse(d, take(d, &p)));
    } else if (md_istarts_with(p, "fill ")) {
        p += 5;
        const char *name = take(d, &p);
        IrDataExpr *col = column(d, name);
        if (!md_starts_with(p, " with ")) problem(d, "expected with after the column name");
        p += 6;
        IrDataExpr *value = parse(d, take(d, &p));
        if (!md_equal(value->op, "lit")) problem(d, "fill requires a literal value");
        step(d, "fill", name, node(d, "fill", col->type, NULL, col, convert(d, value, col->type), NULL));
    } else if (md_istarts_with(p, "drop columns ")) {
        p += 13;
        for (;;) {
            const char *name = take(d, &p);
            step(d, "remove", name, column(d, name));
            if (!--d->width) problem(d, "keep at least one column");
            if (!md_starts_with(p, ", ")) break;
            p += 2;
        }
    } else problem(d, md_format(d->a, "unsupported data instruction `%s`", text));
    if (*p && !md_equal(p, ".")) problem(d, "unexpected text after data instruction");
}

IrModule *md_check_data(MdArena *arena, MdSpec *prog, MdErrors *errors) {
    IrModule *module = md_alloc(arena, sizeof *module);
    module->name = prog->project;
    IrData **next = &module->data;
    if (prog->core.count) md_raise(errors, md_error("keep Data and program sections in separate documents",
                                                    prog->core.items[0]->line, NULL));
    for (size_t i = 0; i < prog->other.count; ++i) {
        MdOtherSection *section = prog->other.items[i];
        if (!md_equal(section->kind, "data"))
            md_raise(errors, md_error(md_format(arena, "unsupported section `%s`", section->kind), section->line,
                                      "use a document with only Data sections"));
        IrData *data = md_alloc(arena, sizeof *data);
        *next = data;
        next = &data->next;
        data->name = section->name;
        data->line = section->line;
        Data d = {arena, errors, data, &data->steps, section->line, 0};
        for (size_t j = 0; j < section->node_count; ++j) {
            const MdNode *n = section->nodes[j];
            d.line = n->map[0] + 1;
            if (n->type == MD_N_TABLE) table(&d, n);
            else if (n->type == MD_N_BULLET_LIST || n->type == MD_N_ORDERED_LIST) {
                for (size_t k = 0; k < n->child_count; ++k) {
                    const MdNode *item = n->children[k];
                    d.line = item->map[0] + 1;
                    if (item->child_count != 1) problem(&d, "write one data instruction per item");
                    instruction(&d, md_markdown_inline(item));
                }
            } else if (n->type != MD_N_PARAGRAPH && n->type != MD_N_HEADING)
                problem(&d, "expected a data table or list of steps");
        }
        d.line = section->line;
        if (!data->source || !d.width) problem(&d, "each Data section needs a local CSV source and column table");
    }
    return module;
}
