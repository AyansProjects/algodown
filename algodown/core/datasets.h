/* Included by driver.c. A Data section is read and checked with the document, and travels with the generated program as a
 * list of records. The ordinary record and function machinery owns field access, iteration and generation. */

#define SNAPSHOT_LIMIT ((size_t)256 << 10)     /* the generated literals of one dataset */
#define CHUNK_LIMIT ((size_t)8 << 10)          /* the literals of one generated function; some targets bound its size */

/* A column's type: the field types, in English or in code, that a cell can hold. */
static const IrType *data_type(MdArena *a, const char *v) {
    v = md_strip_chars(a, v, "` ");
    static const char *const OPTIONAL[] = {" or nothing", " | None"};
    for (size_t i = 0; i < 2; ++i)
        if (md_ends_with(v, OPTIONAL[i])) {
            const IrType *inner = data_type(a, md_strndup(a, v, strlen(v) - strlen(OPTIONAL[i])));
            return inner && inner->kind != TY_OPT ? ir_opt_t(inner) : NULL;
        }
    if (md_equal(v, "number") || md_equal(v, "float")) return T_FLOAT;
    if (md_equal(v, "whole number") || md_equal(v, "int")) return T_INT;
    if (md_equal(v, "text") || md_equal(v, "str")) return T_STR;
    if (md_equal(v, "true or false") || md_equal(v, "bool")) return T_BOOL;
    return NULL;
}

/* A column of a dataset: a field of its records. */
typedef struct {
    const char *name, *rule_text;
    const IrType *type;
    const IrField *rule;
    size_t at;                  /* the column in the rows */
} Column;

/* Below, at or above zero as `n` is below, at or above `bound`, which is a whole number or smaller than 2^53. */
static int whole_order(long long n, double bound) {
    if (bound == floor(bound)) return (n > (long long)bound) - (n < (long long)bound);
    return ((double)n > bound) - ((double)n < bound);
}

static bool meets_rule(const Column *c, const char *v) {
    const IrField *f = c->rule;
    if (!f) return true;
    if (!*v) return !f->required && (c->type->kind == TY_OPT || !f->one_of.count);
    if (ir_teq(c->type->kind == TY_OPT ? c->type->elem : c->type, T_INT) && (f->has_lo || f->has_hi)) {
        long long n = strtoll(v, NULL, 10);         /* a double would round it; the rule's own bounds are exact */
        int lo = f->has_lo ? whole_order(n, f->lo) : 1, hi = f->has_hi ? whole_order(n, f->hi) : -1;
        return (f->lo_strict ? lo > 0 : lo >= 0) && (f->hi_strict ? hi < 0 : hi <= 0);
    }
    double x = f->has_lo || f->has_hi ? strtod(v, NULL) : 0;
    if (f->has_lo && !(f->lo_strict ? x > f->lo : x >= f->lo)) return false;
    if (f->has_hi && !(f->hi_strict ? x < f->hi : x <= f->hi)) return false;
    for (size_t i = 0; i < f->one_of.count; ++i)
        if (md_equal(f->one_of.items[i], v)) return true;
    return !f->one_of.count;
}

static bool field_name(const char *s) {
    return ((*s >= 'a' && *s <= 'z') || *s == '_') && !s[strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789")];
}

/* The columns a schema table describes, matched with the data's header. */
static bool schema_columns(MdArena *a, MdErrors *e, const MdCoreSection *s, const MdTable *schema, const MdTable *t,
                           MdCoreSection *record, Column *columns) {
    MdCoreSection at = *s;
    at.resource = NULL;                 /* the schema's errors are in the document */
    size_t before = e->items.count;
    if (!usable_header(a, e, &at, schema)) return false;
    const MdRow *head = &schema->rows[0], *h = &t->rows[0];
    static const char *const PARTS[] = {"column", "type", "unit", "rule"};
    size_t part[4], known = 0;
    for (size_t k = 0; k < 4; ++k) known += (part[k] = column(a, head, PARTS[k])) != SIZE_MAX;
    if (part[0] == SIZE_MAX || part[1] == SIZE_MAX || known != head->count) {
        table_error(a, e, &at, schema, head, NULL, "a schema has the columns `column` and `type`, and may have `unit` and `rule`", NULL);
        return false;
    }
    bool *described = md_alloc(a, h->count * sizeof *described);
    memset(described, 0, h->count * sizeof *described);
    for (size_t r = 1; r < schema->row_count; ++r) {
        const MdRow *row = &schema->rows[r];
        Column *c = &columns[r - 1];
        const char *unit = part[2] == SIZE_MAX ? "" : md_strip(a, row->cells[part[2]]);
        *c = (Column){md_unit_name(a, row->cells[part[0]]), part[3] == SIZE_MAX ? "" : md_strip(a, row->cells[part[3]]), NULL, NULL, 0};
        c->type = data_type(a, row->cells[part[1]]);
        c->at = column(a, h, c->name);
        if (!field_name(c->name))
            table_error(a, e, &at, schema, row, NULL, md_format(a, "`%s` can't be a field's name", row->cells[part[0]]),
                        "name columns in lowercase words, such as `peak_force`, in the data too");
        else if (!c->type)
            table_error(a, e, &at, schema, row, c->name, md_format(a, "unknown type `%s`", row->cells[part[1]]),
                        "types: number, whole number, text, true or false, each with `or nothing` if it may be empty");
        else if (c->at == SIZE_MAX)
            table_error(a, e, s, t, h, NULL, md_format(a, "there is no column `%s`", c->name),
                        "the schema and the data must have the same columns");
        else if (described[c->at])
            table_error(a, e, &at, schema, row, c->name, "the schema describes this column twice", NULL);
        else {
            described[c->at] = true;
            const IrType *plain = c->type->kind == TY_OPT ? c->type->elem : c->type;
            if (*c->rule_text) c->rule = md_field_rule(a, e, c->name, plain, c->rule_text, row->line);
            if (*unit && !ir_teq(plain, T_FLOAT))
                table_error(a, e, &at, schema, row, c->name, "only a column of type number can have a unit", NULL);
            else if (*unit) md_map_set(&record->units, c->name, (void *)unit);
        }
    }
    for (size_t j = 0; j < h->count && e->items.count == before; ++j)
        if (!described[j])
            table_error(a, e, s, t, h, NULL, md_format(a, "the schema does not describe the column `%s`", h->cells[j]),
                        "add a row for it to the schema");
    return e->items.count == before;
}

static void dataset(MdArena *a, const char *path, MdSpec *spec, MdCoreSection *s, MdErrors *e) {
    ir_types_init();
    size_t before = e->items.count, sources = s->tables.count + (s->resource != NULL);
    MdTable none = {0};
    MdCoreSection at = *s;
    at.resource = NULL;
    const char *name = md_unit_name(a, s->header);
    if (!field_name(name))
        table_error(a, e, &at, &none, NULL, NULL, md_format(a, "`%s` can't be a dataset's name", s->header),
                    "name it in lowercase words, such as `Data: measurements`");
    else if (md_map_has(&spec->accessors, name))
        table_error(a, e, &at, &none, NULL, NULL, md_format(a, "there are two datasets called `%s`", name), "rename one of them");
    else if (!sources)
        table_error(a, e, &at, &none, NULL, NULL, md_format(a, "the dataset `%s` has no data", name),
                    "add From `file.csv`. or a table of rows");
    else if (sources > 2)
        table_error(a, e, &at, &none, NULL, NULL, "a dataset has one table or file of rows, and may have a schema table", NULL);
    if (e->items.count != before) return;
    bool typed = sources == 2;
    MdTable t = s->resource ? read_csv(a, path, s, e) : s->tables.items[typed];
    if (e->items.count != before || !usable_header(a, e, s, &t)) return;
    const MdRow *h = &t.rows[0];
    const MdTable *schema = &s->tables.items[0];
    if (!typed && !s->resource && column(a, h, "column") != SIZE_MAX && column(a, h, "type") != SIZE_MAX) {
        table_error(a, e, s, &t, NULL, NULL, "this is a schema without data", "add From `file.csv`. or a second table with the rows; a data pipeline stays in a 0.1 document");
        return;
    }
    MdCoreSection *record = md_alloc(a, sizeof *record), *functions = md_alloc(a, sizeof *functions);
    *record = *functions = (MdCoreSection){0};
    size_t count = typed && schema->row_count ? schema->row_count - 1 : h->count;
    Column *columns = md_alloc(a, (count + 1) * sizeof *columns);
    if (typed) {
        if (!schema_columns(a, e, s, schema, &t, record, columns)) return;
    } else {
        for (size_t j = 0; j < count; ++j) {
            columns[j] = (Column){md_unit_name(a, h->cells[j]), "", T_STR, NULL, j};
            if (field_name(columns[j].name)) continue;
            table_error(a, e, s, &t, h, NULL, md_format(a, "`%s` can't be a field's name", h->cells[j]),
                        "name columns in lowercase words, such as `peak_force`");
            return;
        }
    }
    const char *type = md_format(a, "%s%zu", s->document ? "FixtureRow" : "DataRow", s->line), *access = md_format(a, "load_%s", name);
    MdBuf code = {0}, all = {0};
    size_t chunk = 0, chunks = 0, total = 0;
    for (size_t r = 1; r < t.row_count && e->items.count < before + 20; ++r) {
        const MdRow *row = &t.rows[r];
        if (!chunk)
            md_buf_printf(&code, "def %s_%zu() -> list[%s]:\n    return [", access, ++chunks, type);
        size_t start = code.length;
        md_buf_printf(&code, "%s%s(", chunk ? ", " : "", type);
        for (size_t k = 0; k < count; ++k) {
            const Column *c = &columns[k];
            const char *raw = row->cells[c->at], *value = literal(a, c->type, raw);
            if (!value) cell_error(a, e, s, &t, row, c->name, c->type, raw);
            else if (!meets_rule(c, raw))
                table_error(a, e, s, &t, row, c->name,
                            md_format(a, "%s breaks the rule `%s`", *raw ? quoted_text(a, raw) : "an empty cell", c->rule_text),
                            "correct the value or the rule");
            md_buf_printf(&code, "%s%s", k ? ", " : "", value ? value : "");
        }
        md_buf_putc(&code, ')');
        chunk += code.length - start;
        total += code.length - start;
        if (total > SNAPSHOT_LIMIT) {
            table_error(a, e, s, &t, row, NULL, "the dataset is too large to be part of the program (more than 256 KiB of values)",
                        "load it when the program runs: `Let *rows* be the CSV data from \"file.csv\".`");
            break;
        }
        if (chunk > CHUNK_LIMIT || r + 1 == t.row_count) {
            md_buf_put(&code, "]\n\n");
            chunk = 0;
        }
    }
    if (e->items.count == before) {
        if (chunks == 1) {
            md_buf_printf(&all, "def %s() -> list[%s]:\n    return %s_1()\n", access, type, access);
        } else {
            md_buf_printf(&all, "def %s() -> list[%s]:\n    rows = %s_1()\n", access, type, access);
            for (size_t k = 2; k <= chunks; ++k) md_buf_printf(&all, "    rows.extend(%s_%zu())\n", access, k);
            md_buf_put(&all, "    return rows\n");
        }
        record->kind = "record";
        record->header = type;
        record->line = functions->line = s->line;
        MdTable fields = {s->line, count + 1, md_alloc(a, (count + 1) * sizeof(MdRow))};
        for (size_t j = 0; j <= count; ++j) {
            const char **cells = md_alloc(a, 2 * sizeof *cells);
            cells[0] = j ? columns[j - 1].name : "field";
            cells[1] = j ? columns[j - 1].type->text : "type";
            fields.rows[j] = (MdRow){2, cells, s->line};
        }
        md_vec_push(&record->tables, fields);
        functions->kind = "functions";
        functions->header = "";
        md_vec_push(&functions->code, ((MdCode){s->line, md_format(a, "%s%s", code.data, all.data)}));
        md_vec_push(&spec->core, record);
        md_vec_push(&spec->core, functions);
        md_map_set(&spec->accessors, name, (void *)access);
    }
    md_buf_free(&code);
    md_buf_free(&all);
}

/* Whether a test sees the fixture: it is in one of the Tests sections around the test. */
static bool fixture_visible(const MdCoreSection *fixture, const MdCoreSection *test) {
    for (size_t i = 0; test && i < test->scopes.count; ++i)
        if (test->scopes.items[i] == fixture->group) return true;
    return false;
}

/* The program's own datasets, or the fixtures of `from` that `test` sees. */
static void datasets(MdArena *a, const char *path, MdSpec *spec, const MdSpec *from, const MdCoreSection *test, MdErrors *e) {
    for (size_t i = 0; i < from->datasets.count; ++i) {
        MdCoreSection *s = from->datasets.items[i];
        if (test ? s->group && fixture_visible(s, test) : !s->group) dataset(a, path, spec, s, e);
    }
}
