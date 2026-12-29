/* Included by driver.c. Runs a 0.2 document's tests. Many cases share one generated program, whose Main runs the cases
 * from its first argument to its second. A failure ends the process, and the next process starts at the case after it.
 * A program has no state that outlives a call, so cases that share a process can't affect each other. Where that is not
 * certain (native code, arguments, standard input), each case has a process of its own. testing.h describes what the
 * program prints. */

#define BATCH 100               /* cases in one program */
#define SHOWN_ERRORS 20         /* errors reported before the runner stops looking for more */

typedef struct {
    MdCoreSection *body;
    const char *name;           /* as reported and filtered */
} TestCase;

/* The cases of one program. */
typedef struct TestRun {
    const TestCase *items;
    size_t count;
    bool single;                /* the program is the one case; it takes no argument */
    bool alone;                 /* each case needs its own process */
    bool built;                 /* the program was generated and compiled */
    bool unavailable;           /* the target can't run here */
    bool failed;
    const MdSpec *spec;         /* the checked program's document, with its list of checks */
} TestRun;

typedef struct {
    const char *path, *text;
    MdSpec *spec;               /* the companion file, or NULL */
} Companion;

/* ------------------------------------------------------------------------------------------------ reports */

/* Adds an error to the report. False when the report has it: a document's own errors are the same for every target. */
static bool note_error(const MdDriverRequest *req, const char *path, size_t line, size_t column, const char *message,
                       const char *hint, const char *target) {
    MdReport *r = req->report;
    if (!r) return true;
    for (size_t i = 0; !target && i < r->errors.count; ++i) {
        const MdReportError *old = &r->errors.items[i];
        if (!old->target && old->line == line && old->column == column && md_equal(old->path, path) && md_equal(old->message, message))
            return false;
    }
    MdReportError e = {md_strdup(&r->arena, path), md_strdup(&r->arena, message), hint ? md_strdup(&r->arena, hint) : NULL,
                       target ? md_strdup(&r->arena, target) : NULL, line, column};
    md_vec_push(&r->errors, e);
    return true;
}

static void show_errors(MdArena *a, const MdDriverRequest *req, const char *path, const char *text, MdErrors *errors,
                        MdDiagnosticCode code) {
    categorize(errors, code);
    if (req->command == MD_COMMAND_TEST && req->report) {
        IrStrs lines = {0};
        bool fresh = false;
        split_lines(a, text, &lines);
        for (size_t i = 0; i < errors->items.count; ++i) {
            const MdError *e = &errors->items.items[i];
            fresh = note_error(req, path, e->line ? e->line : 1, column_of(&lines, e), e->message, e->hint, NULL) || fresh;
        }
        md_vec_free(&lines);
        if (!fresh) return;                     /* an earlier target already showed them */
    }
    print_diagnostics(a, path, text, errors, req->json_version);
}

static MdReportTarget *report_target(MdReport *r, const char *target) {
    for (size_t i = 0; i < r->targets.count; ++i)
        if (md_equal(r->targets.items[i].name, target)) return &r->targets.items[i];
    md_vec_push(&r->targets, ((MdReportTarget){md_strdup(&r->arena, target), 0, 0}));
    return &r->targets.items[r->targets.count - 1];
}

/* How a case went. The texts are the program's own; NULL when there are none. */
typedef struct {
    const char *status, *category, *message;    /* category: assertion | error | incomplete | output | build */
    const char *check, *expected, *actual, *difference, *tolerance, *output;
    size_t check_line;
} Outcome;

static void json_member(const char *name, const char *text) {
    printf(",\"%s\":", name);
    json_string(text);
}

static void detail(const char *label, const char *text) {
    if (!text || !*text) return;
    printf("  %s: ", label);
    for (const char *p = text; *p; ++p) {
        putchar(*p);
        if (*p == '\n' && p[1]) fputs("    ", stdout);
    }
    if (text[strlen(text) - 1] != '\n') putchar('\n');
}

/* `path` and `line` are where the case is written: a row of a CSV file is at its line of that file. */
static void report_case(const MdDriverRequest *req, const char *target, const char *name, const MdCoreSection *body,
                        const char *path, size_t line, const Outcome *o) {
    MdReport *r = req->report;
    bool failed = md_equal(o->status, "failed");
    r->listed = req->test_list;
    MdReportTarget *t = report_target(r, target);
    ++t->total;
    if (failed) ++t->failed, ++r->failed;
    if (!req->test_json) {
        ++r->total;
        printf("%s:%zu (%s) %s: %s\n", path, line, target, name, o->status);
        if (!failed) return;
        char label[48] = "check";
        if (body && !body->origin && o->check_line != line) snprintf(label, sizeof label, "check on line %zu", o->check_line);
        detail(label, o->check);
        detail("inputs", body ? body->inputs : NULL);
        detail("expected", o->expected);
        detail("actual", o->actual);
        detail("difference", o->difference);
        detail("tolerance", o->tolerance);
        detail("message", o->message);
        detail("output", o->output);
        return;
    }
    if (r->total++) putchar(',');
    fputs("{\"source\":", stdout);
    json_string(path);
    printf(",\"line\":%zu", line);
    json_member("target", target);
    json_member("name", name);
    json_member("group", body ? body->association : NULL);
    printf(",\"row\":%zu", body ? body->row_line : 0);
    json_member("status", o->status);
    json_member("category", o->category);
    json_member("inputs", body ? body->inputs : NULL);
    json_member("check", o->check);
    printf(",\"check_line\":%zu", o->check_line);
    json_member("expected", o->expected ? o->expected : body ? body->want : NULL);
    json_member("actual", o->actual);
    json_member("difference", o->difference);
    json_member("tolerance", o->tolerance);
    json_member("message", o->message);
    json_member("output", o->output);
    puts("}");
}

static const char *case_path(MdArena *a, const MdDriverRequest *req, const MdCoreSection *body) {
    const char *document = body->document ? body->document : req->spec_path;
    if (!body->origin) return document;
    const char *base = base_name(document);
    return md_format(a, "%s%s", md_strndup(a, document, (size_t)(base - document)), body->origin);
}

static void report_run(MdArena *a, const MdDriverRequest *req, const char *target, const TestCase *c, const Outcome *o) {
    report_case(req, target, c->name, c->body, case_path(a, req, c->body), c->body->row_line ? c->body->row_line : c->body->line, o);
}

/* A stream as text, up to 64 MiB. */
static char *stream_text(MdArena *a, FILE *f) {
    MdBuf b = {0};
    md_buf_reserve(&b, 0);
    char chunk[4096];
    size_t n;
    rewind(f);
    while (b.length < ((size_t)64 << 20) && (n = fread(chunk, 1, sizeof chunk, f)) > 0)
        for (size_t i = 0; i < n; ++i)
            if (chunk[i] && chunk[i] != '\r') md_buf_putc(&b, chunk[i]);
    char *text = md_strdup(a, b.data);
    md_buf_free(&b);
    return text;
}

/* The runner's lines, taken out of the program's output. */
typedef struct {
    const char *actual, *expected, *tolerance, *relative, *done, *rest;
} Marks;

static Marks read_marks(MdArena *a, const char *output) {
    Marks m = {0};
    MdBuf rest = {0};
    md_buf_reserve(&rest, 0);
    while (*output) {
        size_t n = strcspn(output, "\n");
        const char *line = md_strndup(a, output, n), *mark = strstr(line, MD_TEST_MARK);
        output += n + (output[n] == '\n');
        if (!mark) {
            md_buf_printf(&rest, "%s\n", line);
            continue;
        }
        if (mark != line) md_buf_printf(&rest, "%s\n", md_strndup(a, line, (size_t)(mark - line)));
        mark += strlen(MD_TEST_MARK);
        const char *value = strchr(mark, ' ');
        if (!value) continue;
        const char *key = md_strndup(a, mark, (size_t)(value++ - mark));
        if (md_equal(key, "actual")) m.actual = value;
        else if (md_equal(key, "expected")) m.expected = value;
        else if (md_equal(key, "tolerance")) m.tolerance = value;
        else if (md_equal(key, "relative")) m.relative = value;
        else if (md_equal(key, "done")) m.done = value;
    }
    if (rest.length > 4096) {
        size_t cut = 4096;
        while (cut && ((unsigned char)rest.data[cut] & 0xC0) == 0x80) --cut;
        m.rest = md_format(a, "%s\n(%zu more bytes)", md_strndup(a, rest.data, cut), rest.length - cut);
    } else if (rest.length) {
        m.rest = md_strdup(a, rest.data);
    }
    md_buf_free(&rest);
    return m;
}

static bool number_text(const char *s, double *out) {
    if (!s || !*s) return false;
    char *end;
    *out = strtod(s, &end);
    return !*end;
}

/* The difference of two numbers: exact for whole ones, which can be 2^64 - 1 apart. */
static const char *whole_difference(MdArena *a, const char *x, const char *y, double rounded) {
    char *x_end, *y_end;
    errno = 0;
    long long m = strtoll(x, &x_end, 10), n = strtoll(y, &y_end, 10);
    if (errno || *x_end || *y_end) return md_format(a, "%.6g", rounded);
    return md_format(a, "%llu", m > n ? (unsigned long long)m - (unsigned long long)n : (unsigned long long)n - (unsigned long long)m);
}

/* What a case's output says about it. `code` and `errors` are the process's, and 0 and "" when it went on to the next case. */
static Outcome judge(MdArena *a, const TestRun *run, int code, const char *output, const char *errors) {
    Outcome o = {0};
    Marks m = read_marks(a, output);
    static const char FAIL[] = "error: assertion failed: " MD_TEST_MARK "fail ";     /* not a quoted line of the program */
    const char *fail = strstr(errors, FAIL);
    o.output = m.rest;
    o.status = "failed";
    if (code == 0 && m.done && strtol(m.done, NULL, 10) > 0) {
        o.status = "passed";
        return o;
    }
    if (code == 0) {
        o.category = "incomplete";
        o.message = m.done ? "none of the test's checks ran" : "the program ended before the test did";
    } else if (fail) {
        char *own;
        size_t number = (size_t)strtoul(fail + sizeof FAIL - 1, &own, 10);
        const MdCheckInfo *c = number && number <= run->spec->checks.count ? &run->spec->checks.items[number - 1] : NULL;
        size_t n = strcspn(own, "\n");
        o.category = "assertion";
        o.message = *own == ' ' && n > 1 ? md_strndup(a, own + 1, n - 1) : NULL;
        if (!c) return o;
        o.check = c->source;
        o.check_line = c->line;
        if (md_equal(c->kind, "condition")) return o;
        o.expected = c->op && !md_equal(c->op, "==") && m.expected ? md_format(a, "%s %s", c->op, m.expected) : m.expected;
        o.actual = m.actual;
        double x, y;
        if ((!c->op || md_equal(c->op, "==")) && !md_equal(c->kind, "raises") && number_text(m.actual, &x) &&
            number_text(m.expected, &y))
            o.difference = whole_difference(a, m.actual, m.expected, fabs(x - y));
        if (md_equal(c->kind, "percent")) o.tolerance = md_format(a, "%s%% of the expected value", m.tolerance ? m.tolerance : "?");
        else if (m.relative && !(number_text(m.tolerance, &x) && x == 0)) o.tolerance = md_format(a, "%s, or %s of the larger value", m.tolerance, m.relative);
        else if (m.relative) o.tolerance = md_format(a, "%s of the larger value", m.relative);
        else o.tolerance = m.tolerance;
    } else {
        o.category = "error";
        o.message = *errors ? errors : md_format(a, "the program ended with status %d", code);
    }
    return o;
}

/* Where the output of case `number` starts, after its own line, or NULL. */
static char *case_output(MdArena *a, char *text, size_t number) {
    const char *mark = md_format(a, MD_TEST_MARK "case %zu\n", number);
    char *at = strstr(text, mark);
    if (!at) return NULL;
    *at = '\0';                         /* ends the output of the case before it */
    return at + strlen(mark);
}

/* Runs the cases of a built program. generate() calls this with the command that starts it. */
static int run_cases(const MdDriverRequest *req, TestRun *run, const char *target, IrStrs *argv, const char *const *env) {
    run->built = true;
    size_t base = argv->count - 1;              /* the last one is the NULL that ends the list */
    for (size_t i = 0; i < run->count;) {
        MdArena a = {0};
        size_t last = run->alone ? i + 1 : run->count;
        argv->count = base;
        if (!run->single) {
            md_vec_push(argv, md_format(&a, "%zu", i + 1));
            md_vec_push(argv, md_format(&a, "%zu", last));
        }
        md_vec_push(argv, NULL);
        FILE *out = tmpfile(), *err = tmpfile();
        int code = out && err ? md_host_run_program(argv->items, NULL, env, out, err) : -1;
        const char *problem = code < 0 ? md_format(&a, "could not run %s: %s", argv->items[0], strerror(errno)) : NULL;
        char *text = out ? stream_text(&a, out) : (char *)"";
        const char *errors = err ? md_strip(&a, stream_text(&a, err)) : "";
        if (out) fclose(out);
        if (err) fclose(err);
        char *own = run->single || problem ? text : case_output(&a, text, i + 1);
        if (!own) own = text;                   /* it ended before the case began */
        for (bool more = true; more; ++i) {
            char *next = run->single || problem || i + 1 >= last ? NULL : case_output(&a, own, i + 2);
            Outcome o = {.status = "failed", .category = "error", .message = problem};
            if (!problem) o = next ? judge(&a, run, 0, own, "") : judge(&a, run, code, own, errors);
            if (md_equal(o.status, "failed")) run->failed = true;
            report_run(&a, req, target, &run->items[i], &o);
            more = next != NULL;
            own = next;
        }
        fflush(stdout);
        md_arena_free(&a);
    }
    return 0;
}

/* ------------------------------------------------------------------------------------------------ programs */

/* A start for the names a test program adds, which neither document contains. */
static const char *free_name(MdArena *a, const char *text, const char *other) {
    const char *name = "test_case";
    while (strstr(text, name) || (other && strstr(other, name))) name = md_format(a, "%s_", name);
    return name;
}

/* The program for some cases: the document without its Main, the fixtures the cases see, and the cases. */
static IrModule *check_cases(MdArena *a, const MdDriverRequest *req, const char *text, const Companion *other,
                             const TestCase *cases, size_t count, bool single, MdSpec **out, MdErrors *errors) {
    MdTry frame;
    IrModule *volatile m = NULL;
    MD_TRY(errors, frame) {
        MdSpec *spec = *out = md_parse_versioned(a, text, errors, req->preview);
        datasets(a, req->spec_path, spec, spec, NULL, errors);
        const MdCoreSection *first = cases[0].body;
        datasets(a, req->spec_path, spec, first->document ? other->spec : spec, first, errors);
        size_t kept = 0;
        for (size_t j = 0; j < spec->core.count; ++j)
            if (!md_equal(spec->core.items[j]->kind, "main")) spec->core.items[kept++] = spec->core.items[j];
        spec->core.count = kept;
        spec->test_entry = true;
        const char *name = free_name(a, text, other->text);
        MdBuf dispatch = {0};
        md_buf_printf(&dispatch, "%s_first = int(arguments()[0])\n%s_last = int(arguments()[1])\n", name, name);
        for (size_t i = 0; i < count; ++i) {
            MdCoreSection *entry = md_alloc(a, sizeof *entry);
            *entry = *cases[i].body;
            entry->assertions = 0;
            entry->kind = single ? "main" : "test";
            entry->header = md_format(a, "%s_%zu", name, i + 1);
            for (size_t j = 0; j < entry->code.count; ++j)
                if (strstr(entry->code.items[j].source, MD_TEST_MARK))
                    md_errors_add(errors, md_error("`" MD_TEST_MARK "` marks the test runner's own output", entry->line,
                                                   "write other text in the test"));
            md_vec_push(&spec->core, entry);
            md_buf_printf(&dispatch, "if %s_first <= %zu and %s_last >= %zu:\n    print(\"" MD_TEST_MARK "case %zu\")\n    %s()\n",
                          name, i + 1, name, i + 1, i + 1, entry->header);
        }
        if (!single) {
            MdCoreSection *entry = md_alloc(a, sizeof *entry);
            *entry = (MdCoreSection){0};
            entry->kind = "main";
            entry->header = "";
            entry->line = first->line;
            md_vec_push(&entry->code, ((MdCode){1, md_strdup(a, dispatch.data)}));
            md_vec_push(&spec->core, entry);
        }
        md_buf_free(&dispatch);
        m = md_check_module(a, spec, errors);
        md_try_end(errors, &frame);
    } else {
        md_vec_push(&errors->items, frame.error);
    }
    return m;
}

/* Whether a program uses the built-in `name`. */
static bool uses_builtin(const IrModule *m, const char *name) {
    IrList nodes = {0};
    ir_walk_module(m, &nodes);
    bool found = false;
    for (size_t i = 0; i < nodes.count; ++i)
        found = found || (nodes.items[i]->k == IR_BUILTIN && md_equal(nodes.items[i]->name, name));
    md_vec_free(&nodes);
    return found;
}

static bool same_scopes(const MdCoreSection *x, const MdCoreSection *y) {
    if ((x->document != NULL) != (y->document != NULL) || x->scopes.count != y->scopes.count) return false;
    return !x->scopes.count || !memcmp(x->scopes.items, y->scopes.items, x->scopes.count * sizeof *x->scopes.items);
}

/* Whether a test reads the program's arguments. The runner uses them too, unless the test has a program to itself. */
static bool wants_arguments(const TestCase *c) {
    for (size_t i = 0; i < c->body->code.count; ++i)
        if (strstr(c->body->code.items[i].source, "arguments(")) return true;
    return false;
}

/* The cases from `i` that can share a program: they see the same fixtures. */
static size_t batch_end(const TestCase *cases, size_t count, size_t i, bool fixtures) {
    size_t end = i + 1;
    if (wants_arguments(&cases[i])) return end;
    while (end < count && end - i < BATCH && !wants_arguments(&cases[end]) && (!fixtures || same_scopes(cases[i].body, cases[end].body)) &&
           (cases[i].body->document != NULL) == (cases[end].body->document != NULL))
        ++end;
    return end;
}

/* Checks every case. An error names its case and is shown against the file the case is in. */
static size_t check_suite(MdArena *a, const MdDriverRequest *req, const char *text, const Companion *other,
                          const TestCase *cases, size_t count, bool fixtures) {
    MdErrors found[2] = {{a, true, {0}, NULL}, {a, true, {0}, NULL}};
    size_t total = 0;
    for (size_t i = 0, end; i < count && total < SHOWN_ERRORS; i = end) {
        end = batch_end(cases, count, i, fixtures);
        MdArena scratch = {0};
        MdErrors errors = {&scratch, true, {0}, NULL};
        MdSpec *spec = NULL;
        IrModule *m = check_cases(&scratch, req, text, other, cases + i, end - i, false, &spec, &errors);
        bool bad = !m || errors.items.count;
        md_vec_free(&errors.items);
        md_arena_free(&scratch);
        for (size_t k = i; bad && k < end && total < SHOWN_ERRORS; ++k) {
            const MdCoreSection *body = cases[k].body;
            MdErrors one = {&scratch, true, {0}, NULL};
            check_cases(&scratch, req, text, other, cases + k, 1, true, &spec, &one);
            for (size_t j = 0; j < one.items.count; ++j, ++total) {
                MdError e = one.items.items[j];
                e.message = md_format(a, "%s: %s", cases[k].name, e.message);
                e.hint = e.hint ? md_strdup(a, e.hint) : NULL;
                e.token = e.token ? md_strdup(a, e.token) : NULL;
                e.replacement = e.replacement ? md_strdup(a, e.replacement) : NULL;
                md_errors_add(&found[body->document != NULL], e);
            }
            md_vec_free(&one.items);
            md_arena_free(&scratch);
        }
    }
    if (found[0].items.count) show_errors(a, req, req->spec_path, text, &found[0], MD_DIAG_CHECK);
    if (found[1].items.count && !(req->json_version && found[0].items.count))
        show_errors(a, req, other->path, other->text, &found[1], MD_DIAG_CHECK);
    md_vec_free(&found[0].items);
    md_vec_free(&found[1].items);
    return total;
}

/* ------------------------------------------------------------------------------------------------ the suite */

/* NAME.test.md beside NAME.md may add tests and their fixtures, and nothing else. Its errors are its own. */
static bool read_companion(MdArena *a, const MdDriverRequest *req, MdSpec *spec, const IrModule *prod, Companion *out) {
    const char *path = req->spec_path, *base = base_name(path), *dot = strrchr(base, '.');
    if (!spec->hierarchical || !dot || !md_equal(dot, ".md") || md_map_has(&spec->meta, "tests_for")) return true;
    const char *file = md_format(a, "%s.test.md", md_strndup(a, base, (size_t)(dot - base))), *why = NULL;
    out->path = md_format(a, "%s%s", md_strndup(a, path, (size_t)(base - path)), file);
    if (!md_host_regular_file(out->path) && md_host_path_kind(out->path) == MD_PATH_ERROR) return true;
    MdErrors errors = {a, true, {0}, NULL};
    out->text = resource_read(a, path, file, &why);
    MdTry frame;
    if (!out->text) {
        out->text = "";
        md_errors_add(&errors, md_error(md_format(a, "%s: %s", file, why), 1, NULL));
        goto failed;
    }
    MD_TRY(&errors, frame) {
        MdSpec *other = out->spec = md_parse_spec(a, out->text, &errors);
        const char *link = md_map_get(&other->meta, "tests_for");
        size_t at = (size_t)(uintptr_t)md_map_get(&other->meta_lines, "tests_for");
        if (!other->hierarchical)
            md_errors_add(&errors, md_error("a companion test file is a 0.2 document", 1, "add `algodown: 0.2` to its front matter"));
        else if (!link || !md_equal(link, base))
            md_errors_add(&errors, md_error(md_format(a, "this file must say that it tests %s", base), at ? at : 1,
                                            md_format(a, "add `tests_for: %s` to its front matter", base)));
        else if (other->core.count || other->expected || other->other.count)
            md_errors_add(&errors, md_error("a companion test file holds only tests and their data",
                                            other->core.count ? other->core.items[0]->line : 1,
                                            md_format(a, "move other sections to %s", base)));
        else if (!other->tests.count && !errors.items.count)
            md_errors_add(&errors, md_error("this companion file has no tests", 1, "add a `Test:` or `Tests:` section"));
        static const char *const KEYS[] = {"language", "profile", "use"};
        for (size_t j = 0; j < 3; ++j) {
            const char *v = md_map_get(&other->meta, KEYS[j]), *p = md_map_get(&spec->meta, KEYS[j]);
            if (v && (!p || !md_equal(v, p)))
                md_errors_add(&errors, md_error(md_format(a, "`%s` differs from %s", KEYS[j], base),
                                                (size_t)(uintptr_t)md_map_get(&other->meta_lines, KEYS[j]),
                                                "remove it: the tested file sets it"));
        }
        for (size_t i = 0; i < other->datasets.count; ++i) {
            other->datasets.items[i]->document = out->path;
            if (!other->datasets.items[i]->group)
                md_errors_add(&errors, md_error("data in a companion file is a fixture of its tests", other->datasets.items[i]->line,
                                                "put it inside a Tests section"));
        }
        for (size_t i = 0; i < other->tests.count; ++i) other->tests.items[i]->document = out->path;
        if (!errors.items.count) expand_cases(a, out->path, other, prod, &errors);
        md_try_end(&errors, &frame);
    } else {
        md_vec_push(&errors.items, frame.error);
    }
    if (!errors.items.count) {
        for (size_t i = 0; i < out->spec->tests.count; ++i) md_vec_push(&spec->tests, out->spec->tests.items[i]);
        return true;
    }
failed:
    show_errors(a, req, out->path, out->text, &errors, MD_DIAG_DOCUMENT);
    md_vec_free(&errors.items);
    return false;
}

/* The cases with their full names: the function or type a test belongs to, then its own. */
static size_t name_cases(MdArena *a, const MdDriverRequest *req, const MdSpec *spec, const IrModule *prod, const Companion *other,
                         const char *text, TestCase *cases) {
    MdErrors errors[2] = {{a, true, {0}, NULL}, {a, true, {0}, NULL}};
    MdMap names = {0};
    for (size_t i = 0; i < spec->tests.count; ++i) {
        MdCoreSection *body = spec->tests.items[i];
        MdErrors *e = &errors[body->document != NULL];
        const char *name = body->header, *owner = body->association;
        if (owner && !md_equal(name, owner)) name = md_format(a, "%s / %s", owner, name);
        cases[i] = (TestCase){body, name};
        const TestCase *same = md_map_get(&names, name);
        if (md_equal(name, "Output"))
            md_errors_add(e, md_error("`Output` names the check of the program's output", body->line, "give the test another name"));
        else if (same)
            md_errors_add(e, md_error(md_format(a, "there are two tests called `%s`", name), body->line,
                                      md_format(a, "the other is on line %zu%s; give each its own name",
                                                same->body->row_line ? same->body->row_line : same->body->line,
                                                same->body->document && !body->document ? " of the companion file" : "")));
        md_map_set(&names, name, &cases[i]);
        Subject subject;
        if (owner && !body->row_line && !find_subject(a, prod, owner, &subject) && !ir_class(prod, owner) &&
            !md_map_has(&prod->enums, owner)) {
            IrStrs known = {0};
            md_map_each(&prod->funcs, f) if (!((IrFunc *)f->value)->library) md_vec_push(&known, f->key);
            md_map_each(&prod->classes, c) md_vec_push(&known, c->key);
            md_errors_add(e, md_error(md_format(a, "there is no function or type `%s` to test", owner), body->line,
                                      md_did_you_mean(a, owner, known.items, known.count)));
            md_vec_free(&known);
        }
    }
    md_map_free(&names);
    size_t count = errors[0].items.count + errors[1].items.count;
    if (errors[0].items.count) show_errors(a, req, req->spec_path, text, &errors[0], MD_DIAG_DOCUMENT);
    if (errors[1].items.count && !(req->json_version && errors[0].items.count))
        show_errors(a, req, other->path, other->text, &errors[1], MD_DIAG_DOCUMENT);
    md_vec_free(&errors[0].items);
    md_vec_free(&errors[1].items);
    return count;
}

/* The arguments that generate() needs besides the program. */
typedef struct {
    const char *target;
    bool fast;
    size_t selection, reduction;
    MdPlacement place;
} Generation;

/* Builds and runs some cases that share a program. False when they could not all be built. */
static bool run_batch(MdArena *a, const MdDriverRequest *req, const char *text, const Companion *other, const TestCase *cases,
                      size_t count, bool single, const Generation *g, bool *failed, bool *unavailable) {
    MdErrors errors = {a, true, {0}, NULL};
    TestRun run = {.items = cases, .count = count, .single = single};
    MdSpec *spec = NULL;
    IrModule *m = check_cases(a, req, text, other, cases, count, single, &spec, &errors);
    if (!m || errors.items.count) {
        md_vec_free(&errors.items);
        return false;
    }
    run.spec = spec;
    run.alone = m->natives.live || uses_builtin(m, "read_line");
    generate(a, req, spec, m, g->target, g->fast, g->selection, g->reduction, g->place, &run);
    *failed = *failed || run.failed;
    *unavailable = run.unavailable;
    return run.built;
}

static int run_suite(MdArena *a, const MdDriverRequest *req, const char *text, MdSpec *spec, IrModule *prod,
                     const Generation *g) {
    bool check = req->command == MD_COMMAND_CHECK, failed = false, unavailable = false, fixtures = false;
    const char *target = g->target ? g->target : "c";
    Companion other = {0};
    MdErrors errors = {a, true, {0}, NULL};
    expand_cases(a, req->spec_path, spec, prod, &errors);
    if (errors.items.count) {
        show_errors(a, req, req->spec_path, text, &errors, MD_DIAG_DOCUMENT);
        md_vec_free(&errors.items);
        return 1;
    }
    if (!read_companion(a, req, spec, prod, &other)) return 1;
    size_t count = spec->tests.count, chosen = 0;
    TestCase *cases = md_alloc(a, (count + 1) * sizeof *cases);
    if (name_cases(a, req, spec, prod, &other, text, cases)) return 1;
    for (size_t i = 0; i < spec->datasets.count; ++i) fixtures = fixtures || spec->datasets.items[i]->group;
    for (size_t i = 0; other.spec && i < other.spec->datasets.count; ++i) fixtures = true;
    /* A fixture that no test sees would otherwise go unread. */
    if (check_suite(a, req, text, &other, cases, count, fixtures)) return 1;
    if (check) return 0;
    for (size_t i = 0; i < count; ++i)
        if (!req->filter || strstr(cases[i].name, req->filter)) cases[chosen++] = cases[i];
    if (req->test_list) {
        const Outcome listed = {.status = "listed"};
        for (size_t i = 0; i < chosen; ++i) report_run(a, req, target, &cases[i], &listed);
    }
    bool arguments = uses_builtin(prod, "arguments");
    for (size_t i = 0, end; !req->test_list && i < chosen && !unavailable; i = end) {
        bool single = arguments || wants_arguments(&cases[i]);
        end = single ? i + 1 : batch_end(cases, chosen, i, fixtures);
        MdArena scratch = {0};
        bool built = run_batch(&scratch, req, text, &other, cases + i, end - i, single, g, &failed, &unavailable);
        md_arena_free(&scratch);
        if (built) continue;
        failed = true;
        if (unavailable) {
            note_error(req, req->spec_path, 0, 0, "the target's tools are not available, so no test ran", NULL, target);
            break;
        }
        /* One case may be what the target refuses: build the others without it. */
        if (end - i > 1) fprintf(stderr, "%s (%s): building these tests one at a time\n", req->spec_path, target);
        for (size_t k = i; k < end; ++k) {
            const Outcome lost = {.status = "failed", .category = "build", .message = "the test's program could not be built"};
            built = end - i > 1 && run_batch(&scratch, req, text, &other, cases + k, 1, true, g, &failed, &unavailable);
            if (!built) report_run(&scratch, req, target, &cases[k], &lost);
            md_arena_free(&scratch);
        }
    }
    const char *path = req->spec_path, *dot = strrchr(base_name(path), '.');
    const char *stem = dot && dot != base_name(path) ? md_strndup(a, path, (size_t)(dot - path)) : path;
    size_t matched = chosen;
    if (!unavailable && (spec->expected || md_host_regular_file(md_format(a, "%s.txt", stem))) &&
        (!req->filter || strstr("Output", req->filter))) {
        ++matched;
        if (!prod->has_main && spec->hierarchical) {
            md_errors_add(&errors, md_error("the expected output needs a Main section that prints it", 1,
                                            "add `## Main`, or check functions with tests"));
            show_errors(a, req, path, text, &errors, MD_DIAG_DOCUMENT);
            md_vec_free(&errors.items);
            return 1;
        }
        Outcome o = {.status = "listed"};
        req->report->suite = true;
        req->report->failure = req->report->expected = req->report->actual = NULL;
        if (!req->test_list) {
            int code = generate(a, req, spec, prod, g->target, g->fast, g->selection, g->reduction, g->place, NULL);
            o.status = code ? "failed" : "passed";
            if (code) {
                failed = true;
                o.category = req->report->failure ? "output" : "build";
                o.message = req->report->failure ? req->report->failure : "the program could not be built";
                o.expected = req->report->expected;
                o.actual = req->report->actual;
            }
        }
        report_case(req, target, "Output", NULL, path, (size_t)prod->main_line, &o);
    }
    if (!matched) {
        const char *message = req->filter ? md_format(a, "no test matches `%s`", req->filter) : "the document has no tests";
        const char *hint = req->filter ? "see the names with --list" : "add a Test section, or an Output section after Main";
        fprintf(stderr, "%s: error: %s\n  hint: %s\n", path, message, hint);
        note_error(req, path, 0, 0, message, hint, target);
        return 1;
    }
    return failed;
}
