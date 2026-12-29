/* Included by driver.c. Tables of data: a Markdown table or a CSV file is read into the same rows, and a cell becomes a
 * typed literal or an error that says where it is. A cell is never read as code. */
#include "english.h"
#include <math.h>

#define RESOURCE_LIMIT ((size_t)16 << 20)      /* the largest CSV file read while checking */

/* An error in a table: at the row's own line, or for a CSV file at the section that names it, with the place in the file
 * in the message. `row` is NULL when the error isn't about one row. */
static void table_error(MdArena *a, MdErrors *e, const MdCoreSection *s, const MdTable *t, const MdRow *row,
                        const char *column, const char *why, const char *hint) {
    const char *where = "";
    if (s->resource && row) {
        size_t record = 0;
        while (record < t->row_count && t->rows[record].line != row->line) ++record;
        /* The value's own line: quoted fields before it may hold line ends. */
        size_t line = row->line, at = 0;
        while (column && at < t->rows[0].count && !md_equal(t->rows[0].cells[at], column)) ++at;
        for (size_t i = 0; column && at < row->count && i < at; ++i)
            for (const char *p = row->cells[i]; *p; ++p) line += *p == '\n';
        where = md_format(a, "%s:%zu: record %zu%s: ", s->resource, line, record,
                          column ? md_format(a, ", column `%s`", column) : "");
    } else if (s->resource) {
        where = md_format(a, "%s: ", s->resource);
    } else if (column) {
        where = md_format(a, "column `%s`: ", column);
    }
    size_t line = s->resource || !row ? s->line : row->line;
    md_errors_add(e, md_coded_error(MD_DIAG_DATA, md_format(a, "%s%s", where, why), line, hint));
}

/* The text of a file that a document names, from the document's own folder. NULL with a reason when it can't be used. */
static const char *resource_read(MdArena *a, const char *spec, const char *name, const char **why) {
    *why = "the file's name must be a relative path inside the document's folder, with `/` between folders";
    if (!name || !*name || *name == '/' || strpbrk(name, "\\:\r\n")) return NULL;
    for (const char *p = name; p; p = strchr(p, '/'), p = p ? p + 1 : NULL)
        if (!strncmp(p, "..", 2) && (!p[2] || p[2] == '/')) return NULL;
    char *dir = dir_of(spec);
    bool outside = false;
    char *file = dir ? md_host_resolve_inside(dir, name, &outside) : NULL;
    free(dir);
    *why = outside ? "the file is a link to a place outside the document's folder" : "the file was not found next to the document";
    if (outside || !file || !md_host_regular_file(file)) {
        free(file);
        return NULL;
    }
    size_t n = 0;
    char *bytes = read_all(file, true, &n);
    free(file);
    const char *result = NULL;
    if (!bytes) *why = "the file can't be read";
    else if (n > RESOURCE_LIMIT) *why = "the file is larger than 16 MiB, the limit for a file read while checking";
    else if (n != strlen(bytes) || md_invalid_utf8((unsigned char *)bytes, n) != SIZE_MAX) *why = "the file is not UTF-8 text";
    else result = md_strndup(a, bytes, n);
    free(bytes);
    return result;
}

static const char *resource_text(MdArena *a, const char *spec, const char *name) {
    const char *why;
    return resource_read(a, spec, name, &why);
}

/* A CSV file (RFC 4180) as rows of cells, with the line each record starts on. The rules are those of read_csv() in
 * stdlib/science.md: a quote opens a field only at its start, blank records may only end the file, and every record has
 * as many fields as the header. */
static MdTable read_csv(MdArena *a, const char *path, const MdCoreSection *s, MdErrors *e) {
    MdTable t = {s->line, 0, NULL};
    const char *why = NULL, *p = resource_read(a, path, s->resource, &why);
    if (!p) {
        table_error(a, e, s, &t, NULL, NULL, why, NULL);
        return t;
    }
    if (md_starts_with(p, "\xEF\xBB\xBF")) p += 3;
    MD_VEC(MdRow) rows = {0};
    IrStrs cells = {0};
    MdBuf field = {0};
    size_t line = 1, blank = 0, bad = 0;
    const char *problem = NULL, *hint = NULL;
    while (*p && !problem) {
        size_t start = line;
        cells.count = 0;
        if (*p == '\r' || *p == '\n') {
            if (!blank) blank = line;
            p += *p == '\r' && p[1] == '\n' ? 2 : 1;
            ++line;
            continue;
        }
        if (blank) {
            bad = blank, problem = "a blank record", hint = "remove the empty line, or write the record's commas";
            break;
        }
        for (;;) {
            md_buf_clear(&field);
            bool quoted = *p == '"';
            size_t opened = line;
            if (quoted) {
                for (++p; *p && (*p != '"' || p[1] == '"'); ++p) {
                    if (*p == '"') ++p;
                    if (*p == '\n' || (*p == '\r' && p[1] != '\n')) ++line;
                    md_buf_putc(&field, *p);
                }
                if (!*p) bad = opened, problem = "a quoted field is never closed", hint = "end the field with `\"`";
                else if (*++p && !strchr(",\r\n", *p))
                    bad = line, problem = "text after a closing quote", hint = "write a quote inside a field as `\"\"`";
            } else {
                size_t n = strcspn(p, ",\r\n\"");
                md_buf_putn(&field, p, n);
                p += n;
                if (*p == '"')
                    bad = line, problem = "a quote inside a field that doesn't start with one",
                    hint = "quote the whole field and write the quote as `\"\"`";
            }
            if (problem) break;
            md_buf_put(&field, "");
            md_vec_push(&cells, md_buf_take(&field, a));
            if (*p != ',') break;
            ++p;
        }
        if (problem) break;
        MdRow row = {cells.count, md_alloc(a, cells.count * sizeof(char *)), start};
        memcpy(row.cells, cells.items, cells.count * sizeof(char *));
        md_vec_push(&rows, row);
        if (rows.count > 1 && cells.count != rows.items[0].count) {
            bad = start;
            problem = md_format(a, "expected %zu fields, found %zu", rows.items[0].count, cells.count);
            hint = "every record needs one field for each column; quote a field that contains a comma";
            break;
        }
        if (*p == '\r') ++p;
        if (*p == '\n') ++p;
        ++line;
    }
    if (problem)
        md_errors_add(e, md_coded_error(MD_DIAG_DATA, md_format(a, "%s:%zu: %s", s->resource, bad, problem), s->line, hint));
    else if (!rows.count)
        table_error(a, e, s, &t, NULL, NULL, "the file is empty", "the first record names the columns");
    t.row_count = rows.count;
    t.rows = md_alloc(a, (rows.count + 1) * sizeof(MdRow));
    if (rows.count) memcpy(t.rows, rows.items, rows.count * sizeof(MdRow));
    md_vec_free(&rows);
    md_vec_free(&cells);
    md_buf_free(&field);
    return t;
}

static const char *quoted_text(MdArena *a, const char *v) {
    MdBuf b = {0};
    md_buf_putc(&b, '"');
    for (; *v; ++v) {
        if (*v == '\n') md_buf_put(&b, "\\n");
        else if (*v == '\r') md_buf_put(&b, "\\r");
        else if (*v == '\t') md_buf_put(&b, "\\t");
        else if ((unsigned char)*v < 0x20 || *v == 0x7F) md_buf_printf(&b, "\\x%02x", (unsigned)*v);
        else {
            if (*v == '"' || *v == '\\') md_buf_putc(&b, '\\');
            md_buf_putc(&b, *v);
        }
    }
    md_buf_putc(&b, '"');
    const char *result = md_buf_take(&b, a);
    md_buf_free(&b);
    return result;
}

/* Digits, a point and an exponent, as in `-1.5e3`; without the last two for a whole number. */
static bool decimal_text(const char *v, bool whole) {
    if (*v == '+' || *v == '-') ++v;
    size_t digits = strspn(v, "0123456789");
    v += digits;
    if (whole) return digits && !*v;
    if (*v == '.') {
        size_t more = strspn(++v, "0123456789");
        digits += more;
        v += more;
    }
    if (!digits) return false;
    if (*v == 'e' || *v == 'E') {
        ++v;
        if (*v == '+' || *v == '-') ++v;
        size_t exponent = strspn(v, "0123456789");
        if (!exponent) return false;
        v += exponent;
    }
    return !*v;
}

/* What a table can hold, in the words of the documentation. NULL for a type that needs a named test. */
static const char *cell_kind(const IrType *type) {
    if (type->kind == TY_OPT) type = type->elem;
    return ir_teq(type, T_STR) ? "text" : ir_teq(type, T_BOOL) ? "true or false" : ir_teq(type, T_INT) ? "a whole number"
         : ir_teq(type, T_FLOAT) ? "a number" : NULL;
}

/* A cell as a literal of `type`, or NULL. An empty cell of an optional type is None. */
static const char *literal(MdArena *a, const IrType *type, const char *v) {
    if (type->kind == TY_OPT) {
        if (!*v) return "None";
        type = type->elem;
    }
    if (ir_teq(type, T_STR)) return quoted_text(a, v);
    if (ir_teq(type, T_BOOL)) return md_equal(v, "true") ? "True" : md_equal(v, "false") ? "False" : NULL;
    if (!ir_is_numeric(type) || !decimal_text(v, ir_teq(type, T_INT))) return NULL;
    errno = 0;
    if (ir_teq(type, T_INT)) {
        long long n = strtoll(v, NULL, 10);
        if (errno) return NULL;
        return n == INT64_MIN ? "(-9223372036854775807 - 1)" : md_format(a, "%lld", n);
    }
    if (!isfinite(strtod(v, NULL))) return NULL;
    if (*v == '+') ++v;
    const char *sign = *v == '-' ? "-" : "";
    v += *sign != 0;
    while (*v == '0' && md_digit(v[1])) ++v;
    return md_format(a, "%s%s%s%s", sign, *v == '.' ? "0" : "", v, strpbrk(v, ".eE") ? "" : ".0");
}

/* Why a cell isn't a literal of `type`, and what to write. */
static void cell_error(MdArena *a, MdErrors *e, const MdCoreSection *s, const MdTable *t, const MdRow *row,
                       const char *column, const IrType *type, const char *v) {
    const char *hint = NULL, *kind = cell_kind(type), *low = md_lowercase(a, v);
    if (type->kind == TY_OPT) type = type->elem;
    if (!*v) hint = "an empty cell is only allowed for text and optional values";
    else if (ir_teq(type, T_BOOL)) hint = "write `true` or `false`";
    else if (md_equal(low, "nan") || strstr(low, "inf")) hint = "a table holds finite numbers; test other values in a named test";
    else if (ir_teq(type, T_INT) && decimal_text(v, true)) hint = "whole numbers have 64 bits";
    else if (ir_teq(type, T_INT) && decimal_text(v, false)) hint = "write it without a decimal point or exponent";
    else if (ir_is_numeric(type) && strchr(v, ',')) hint = "write a decimal point, and no separators between thousands";
    else if (ir_is_numeric(type) && decimal_text(md_strip(a, v), false)) hint = "remove the spaces around the number";
    else if (decimal_text(v, false)) hint = "the number is too large";
    else hint = "write digits, as in `-1.5` or `2e3`; a unit belongs in the schema";
    table_error(a, e, s, t, row, column, md_format(a, "expected %s, found %s", kind, *v ? quoted_text(a, v) : "an empty cell"),
                hint);
}

/* The column called `name`, or SIZE_MAX. A heading of several words is a name with underscores. */
static size_t column(MdArena *a, const MdRow *header, const char *name) {
    for (size_t j = 0; j < header->count; ++j)
        if (md_equal(header->cells[j], name) || md_equal(md_unit_name(a, header->cells[j]), name)) return j;
    return SIZE_MAX;
}

static bool usable_header(MdArena *a, MdErrors *e, const MdCoreSection *s, const MdTable *t) {
    if (!t->row_count) {
        if (!e->items.count) table_error(a, e, s, t, NULL, NULL, "the table is empty", NULL);
        return false;
    }
    const MdRow *h = &t->rows[0];
    for (size_t i = 0; i < h->count; ++i) {
        const char *name = md_unit_name(a, h->cells[i]);
        if (!*h->cells[i]) {
            table_error(a, e, s, t, h, NULL, md_format(a, "column %zu has no name", i + 1), "name every column");
            return false;
        }
        if (column(a, h, name) < i) {
            table_error(a, e, s, t, h, NULL, md_format(a, "column `%s` appears twice", name), "give each column its own name");
            return false;
        }
    }
    if (t->row_count < 2) {
        table_error(a, e, s, t, NULL, NULL, "the table has a header and no rows", "add at least one row");
        return false;
    }
    return true;
}

/* ------------------------------------------------------------------------------------------------ tests from a table */

/* The columns with a meaning of their own. A parameter with one of these names is written `input.NAME`. */
enum { COL_EXPECTED, COL_ERROR, COL_CASE, COL_TOLERANCE, COL_RELATIVE, COL_COUNT };
static const char *const RESERVED[COL_COUNT] = {"expected", "error", "case", "tolerance", "relative_tolerance"};

/* What a table tests: a function, or a method of a value built from the `self.FIELD` columns. */
typedef struct {
    const char *callee;         /* `f`, `Shape.unit` or `area` */
    const char *cls;            /* the type to construct, or NULL */
    IrFunc *fn;
} Subject;

static bool find_subject(MdArena *a, const IrModule *m, const char *name, Subject *out) {
    *out = (Subject){name, NULL, name ? md_map_get(&m->funcs, name) : NULL};
    if (out->fn) return true;
    const char *dot = name ? strchr(name, '.') : NULL;
    if (!dot) return false;
    const char *cls = md_strndup(a, name, (size_t)(dot - name));
    if (!ir_find_method(m, cls, dot + 1, NULL, &out->fn)) return false;
    if (!out->fn->static_) {
        out->cls = cls;
        out->callee = dot + 1;
    }
    return true;
}

typedef struct {
    const char *name, *shown;   /* the argument, and its column */
    const IrType *type;
    size_t column;
    bool field;                 /* a field of the value under test */
} Input;

static void expand_table(MdArena *a, MdSpec *out, MdCoreSection *s, MdTable t, const Subject *subject, const IrModule *m,
                         MdErrors *e) {
    if (!usable_header(a, e, s, &t)) return;
    const MdRow *h = &t.rows[0];
    IrFunc *fn = subject->fn;
    size_t cols[COL_COUNT];
    MdMap used = {0};
    for (size_t k = 0; k < COL_COUNT; ++k) {
        cols[k] = column(a, h, RESERVED[k]);
        if (cols[k] != SIZE_MAX) md_map_set(&used, md_format(a, "%zu", cols[k]), s);
    }
    size_t before = e->items.count;
    MD_VEC(Input) inputs = {0};
    IrStrs known = {0};
    IrFields fields = {0};
    if (subject->cls) {
        const IrClass *cls = ir_class(m, subject->cls);
        if (cls->abstract || ir_is_interface(cls) || cls->tparams.count)
            table_error(a, e, s, &t, NULL, NULL, md_format(a, "a table can't build a value of `%s`", subject->cls),
                        "write named tests with `Check that` steps");
        else ir_all_fields(m, subject->cls, &fields);
    }
    for (size_t k = 0; k < fields.count + fn->params.count; ++k) {
        IrField *f = k < fields.count ? fields.items[k] : NULL;
        IrParam *param = f ? NULL : fn->params.items[k - fields.count];
        const char *name = f ? f->name : param->name;
        const char *shown = f ? md_format(a, "self.%s", name) : name;
        size_t c = f ? SIZE_MAX : column(a, h, md_format(a, "input.%s", name));
        if (c == SIZE_MAX) c = column(a, h, shown);
        for (size_t r = 0; !f && r < COL_COUNT; ++r)
            if (c != SIZE_MAX && c == cols[r]) c = SIZE_MAX, shown = md_format(a, "input.%s", name);
        md_vec_push(&known, shown);
        const IrType *type = f ? f->type : param->type;
        if (param && param->mut) {
            table_error(a, e, s, &t, NULL, NULL, md_format(a, "`%s` changes its input `%s`, so a table can't test it", fn->name, name),
                        "write a named test that checks the input afterwards");
        } else if (c == SIZE_MAX) {
            if (f ? f->default_ || f->default_src : param->default_ || param->default_src) continue;
            table_error(a, e, s, &t, h, NULL, md_format(a, "there is no column for the input `%s`", shown),
                        md_format(a, "add a column `%s`", shown));
        } else if (!cell_kind(type)) {
            table_error(a, e, s, &t, h, shown, md_format(a, "a cell can't hold %s", type->text),
                        "tables hold numbers, text and true or false; write a named test for other values");
        } else {
            md_map_set(&used, md_format(a, "%zu", c), s);
            md_vec_push(&inputs, ((Input){name, shown, type, c, f != NULL}));
        }
    }
    for (size_t j = 0; j < h->count; ++j) {
        if (md_map_has(&used, md_format(a, "%zu", j))) continue;
        for (size_t k = 0; k < COL_COUNT; ++k) md_vec_push(&known, RESERVED[k]);
        const char *near = md_did_you_mean(a, h->cells[j], known.items, known.count);
        table_error(a, e, s, &t, h, NULL, md_format(a, "`%s` is not an input of `%s`", h->cells[j], fn->name),
                    near ? near : "remove the column, or describe the case in a `case` column");
    }
    size_t want = cols[COL_EXPECTED], error = cols[COL_ERROR];
    bool bounds = cols[COL_TOLERANCE] != SIZE_MAX || cols[COL_RELATIVE] != SIZE_MAX;
    if (want == SIZE_MAX && error == SIZE_MAX)
        table_error(a, e, s, &t, h, NULL, "the table has no `expected` or `error` column", "add the result each row should give");
    if (want != SIZE_MAX && ir_teq(fn->ret, T_NONE))
        table_error(a, e, s, &t, h, "expected", md_format(a, "`%s` gives no result", fn->name),
                    "use an `error` column, or a named test that checks its effect");
    else if (want != SIZE_MAX && !cell_kind(fn->ret))
        table_error(a, e, s, &t, h, "expected", md_format(a, "a cell can't hold %s", fn->ret->text),
                    "write a named test, such as `Check that f(1) = [1, 2].`");
    if (bounds && (want == SIZE_MAX || !ir_is_numeric(fn->ret)))
        table_error(a, e, s, &t, h, NULL, "a tolerance needs an `expected` column of numbers", NULL);
    size_t rows = e->items.count == before ? t.row_count : 0;
    for (size_t r = 1; r < rows && e->items.count < before + 20; ++r) {
        const MdRow *row = &t.rows[r];
        MdBuf call = {0}, value = {0}, shown = {0};
        md_buf_reserve(&shown, 0);
        size_t errors = e->items.count, arguments = 0, parts = 0;
        for (size_t k = 0; k < inputs.count; ++k) {
            const Input *in = &inputs.items[k];
            const char *cell = row->cells[in->column], *v = literal(a, in->type, cell);
            if (!v) {
                cell_error(a, e, s, &t, row, in->shown, in->type, cell);
                continue;
            }
            size_t *n = in->field ? &parts : &arguments;
            md_buf_printf(in->field ? &value : &call, "%s%s=%s", (*n)++ ? ", " : "", in->name, v);
            md_buf_printf(&shown, "%s%s = %s", k ? ", " : "", in->shown, v);
        }
        const char *target = subject->cls ? md_format(a, "%s(%s).%s", subject->cls, value.data ? value.data : "", subject->callee)
                                          : subject->callee;
        const char *code = md_format(a, "%s(%s)", target, call.data ? call.data : "");
        const char *message = error == SIZE_MAX ? "" : row->cells[error], *result = want == SIZE_MAX ? "" : row->cells[want];
        const char *test_shown = *message ? message : result;
        double limit[2] = {0, 0};
        const char *limits[2] = {"0.0", "0.0"};
        for (size_t k = 0; k < 2; ++k) {
            size_t c = cols[COL_TOLERANCE + k];
            if (c == SIZE_MAX || !*row->cells[c]) continue;
            limits[k] = literal(a, T_FLOAT, row->cells[c]);
            if (!limits[k]) cell_error(a, e, s, &t, row, RESERVED[COL_TOLERANCE + k], T_FLOAT, row->cells[c]);
            else if ((limit[k] = strtod(limits[k], NULL)) < 0)
                table_error(a, e, s, &t, row, RESERVED[COL_TOLERANCE + k], "a tolerance can't be negative", NULL);
        }
        if (*message) {
            if (*result || limit[0] != 0 || limit[1] != 0)
                table_error(a, e, s, &t, row, "error", "a row expects a result or an error, not both", "leave the other cells empty");
            code = md_format(a, "assert raises(%s, %s)", code, quoted_text(a, message));
        } else if (want == SIZE_MAX) {
            table_error(a, e, s, &t, row, "error", "the row expects neither a result nor an error", "write the error's message");
        } else {
            const char *v = literal(a, fn->ret, result);
            if (!v) cell_error(a, e, s, &t, row, "expected", fn->ret, result);
            else if (bounds && limit[1] != 0) code = md_format(a, "assert checked_match(%s, %s, %s, %s)", code, v, limits[0], limits[1]);
            else if (bounds && limit[0] != 0) code = md_format(a, "assert checked_close(%s, %s, %s)", code, v, limits[0]);
            else if (md_equal(v, "None")) code = md_format(a, "assert %s is None", code);
            else code = md_format(a, "assert %s == %s", code, v);
        }
        if (e->items.count == errors) {
            MdCoreSection *test = md_alloc(a, sizeof *test);
            const char *label = cols[COL_CASE] == SIZE_MAX ? "" : md_strip(a, row->cells[cols[COL_CASE]]);
            size_t line = row->line ? row->line : s->line;
            *test = (MdCoreSection){0};
            test->kind = "test";
            test->modern = test->test = true;
            test->association = s->association;
            test->document = s->document;
            test->group = s->group;
            test->scopes = s->scopes;
            test->line = s->resource ? s->line : line;
            test->row_line = line;
            test->inputs = md_strdup(a, shown.data);
            test->want = test_shown;
            test->origin = s->resource;
            test->header = *label ? label : md_format(a, "%s%srow %zu", s->resource ? s->resource : "", s->resource ? " " : "", line);
            if (*s->header) test->header = md_format(a, "%s / %s", s->header, test->header);
            md_vec_push(&test->code, ((MdCode){test->line, code}));
            md_vec_push(&out->tests, test);
        }
        md_buf_free(&call);
        md_buf_free(&value);
        md_buf_free(&shown);
    }
    md_vec_free(&inputs);
    md_vec_free(&known);
    md_vec_free(&fields);
    md_map_free(&used);
}

/* Replaces each table of cases by its rows, one test each. */
static void expand_cases(MdArena *a, const char *path, MdSpec *spec, const IrModule *prod, MdErrors *e) {
    MdSpec out = {0};
    for (size_t i = 0; i < spec->tests.count; ++i) {
        MdCoreSection *s = spec->tests.items[i];
        if (!s->resource && !s->tables.count) {
            md_vec_push(&out.tests, s);
            continue;
        }
        if (s->code.count || s->tables.count + (s->resource != NULL) != 1) {
            table_error(a, e, s, &(MdTable){0}, NULL, NULL, "a test has one table, one file or its own steps, not several of them",
                        "use a section for each");
            continue;
        }
        size_t before = e->items.count;
        Subject subject;
        if (!s->association) {
            table_error(a, e, s, &(MdTable){0}, NULL, NULL, "nothing says which function this table tests",
                        "write `Tests: function`, or put the section under the function");
            continue;
        }
        if (!find_subject(a, prod, s->association, &subject)) {
            MdCoreSection at = *s;
            at.resource = NULL;
            IrStrs names = {0};
            md_map_each(&prod->funcs, f) if (!((IrFunc *)f->value)->library) md_vec_push(&names, f->key);
            bool type = ir_class(prod, s->association) != NULL;
            const char *near = md_did_you_mean(a, s->association, names.items, names.count);
            table_error(a, e, &at, &(MdTable){0}, NULL, NULL,
                        md_format(a, type ? "a table tests a function or method, and `%s` is a type" : "there is no function `%s` to test",
                                  s->association),
                        type ? md_format(a, "write `Tests: %s.method`, or put the table under the method", s->association) : near);
            md_vec_free(&names);
            continue;
        }
        MdTable t = s->resource ? read_csv(a, path, s, e) : s->tables.items[0];
        if (e->items.count == before) expand_table(a, &out, s, t, &subject, prod, e);
    }
    md_vec_free(&spec->tests);
    spec->tests.items = out.tests.items;
    spec->tests.count = out.tests.count;
    spec->tests.capacity = out.tests.capacity;
}
