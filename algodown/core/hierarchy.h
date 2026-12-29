/* Included by spec.c. Source 0.2 reads a document as a tree of sections: a heading owns everything up to the next
 * heading of its own depth or a shallower one, and its text and its parent decide what it means. Only the document's
 * own blocks count, so a heading in a quotation, list or code block is part of that block. */

typedef MD_VEC(const char *) Names;

typedef enum {
    ROLE_DOCUMENT, ROLE_PROSE, ROLE_FUNCTIONS, ROLE_FUNCTION, ROLE_TYPE, ROLE_METHOD, ROLE_TESTS, ROLE_TEST, ROLE_DATA,
    ROLE_MAIN, ROLE_CONSTANTS, ROLE_ENUM, ROLE_NATIVE, ROLE_HOST, ROLE_OUTPUT, ROLE_COUNT
} Role;

#define BIT(role) (1u << (role))
#define ANY_TEST (BIT(ROLE_TESTS) | BIT(ROLE_TEST))

/* What a section may contain, and what a child whose heading isn't a keyword stands for. docs/algodown-0.2.md has the
 * same table for authors. */
static const struct {
    const char *title;
    unsigned allows;
    Role plain;
} OWNERS[ROLE_COUNT] = {
    [ROLE_DOCUMENT] = {"document", ~0u, ROLE_PROSE},
    [ROLE_PROSE] = {"documentation section", ~0u, ROLE_PROSE},
    [ROLE_FUNCTIONS] = {"Functions", BIT(ROLE_FUNCTION) | ANY_TEST, ROLE_FUNCTION},
    [ROLE_FUNCTION] = {"function", ANY_TEST, ROLE_PROSE},
    [ROLE_TYPE] = {"type", ANY_TEST, ROLE_METHOD},
    [ROLE_METHOD] = {"method", ANY_TEST, ROLE_PROSE},
    [ROLE_TESTS] = {"Tests", ANY_TEST | BIT(ROLE_DATA), ROLE_TEST},
    [ROLE_TEST] = {"test", 0, ROLE_PROSE},
    [ROLE_DATA] = {"Data", 0, ROLE_PROSE},
    [ROLE_MAIN] = {"Main", 0, ROLE_PROSE},
    [ROLE_CONSTANTS] = {"Constants", 0, ROLE_PROSE},
    [ROLE_ENUM] = {"enum", 0, ROLE_PROSE},
    [ROLE_NATIVE] = {"external function", ANY_TEST, ROLE_PROSE},
    [ROLE_HOST] = {"Host Functions", 0, ROLE_PROSE},
    [ROLE_OUTPUT] = {"Output", 0, ROLE_PROSE},
};

typedef struct {
    Role role;
    const char *kind;           /* the section kind the checker reads; NULL for prose */
    const char *name;           /* as written; "" for a bare keyword */
    bool external;
} Heading;

typedef struct {
    Role role;
    bool inside;                /* the section or one around it is executable */
    const char *name;           /* for messages */
    const char *association;    /* what tests here belong to */
    MdCoreSection *body;
    bool tested;                /* a test, or documentation inside one */
} Owner;

static void structure_error(Parser *p, size_t line, const char *message, const char *hint) {
    md_errors_add(p->errors, md_coded_error(MD_DIAG_DOCUMENT, message, line, hint));
}

/* The text after `word:` in a heading, or NULL. */
static const char *named_part(MdArena *a, const char *text, const char *word) {
    if (!md_istarts_with(text, word)) return NULL;
    const char *at = skip_regex_space(text + strlen(word));
    return *at == ':' ? md_strip(a, at + 1) : NULL;
}

static const char *heading_text(MdArena *a, const MdNode *heading) { return md_strip(a, md_markdown_inline(heading)); }

/* A heading that is a declaration wherever it stands. False for a plain one. */
static bool declaration(MdArena *a, const char *title, Heading *out) {
    *out = (Heading){ROLE_PROSE, NULL, "", false};
    const char *text;
    if ((text = named_part(a, title, "tests"))) *out = (Heading){ROLE_TESTS, "test", text, false};
    else if ((text = named_part(a, title, "test"))) *out = (Heading){ROLE_TEST, "test", text, false};
    else if ((text = named_part(a, title, "external"))) *out = (Heading){ROLE_NATIVE, "native", text, true};
    else if (md_iequal(title, "tests")) *out = (Heading){ROLE_TESTS, "test", "", false};
    else if (md_iequal(title, "output")) *out = (Heading){ROLE_OUTPUT, "output", "", false};
    else if ((text = named_part(a, title, "data"))) *out = (Heading){ROLE_DATA, "data", text, false};
    else {
        const char *kind, *name;
        if (!core_heading(a, title, &kind, &name)) return false;
        Role role = md_equal(kind, "function") ? ROLE_FUNCTION : md_equal(kind, "functions") ? ROLE_FUNCTIONS
                  : md_equal(kind, "main") ? ROLE_MAIN : md_equal(kind, "constants") ? ROLE_CONSTANTS
                  : md_equal(kind, "enum") ? ROLE_ENUM : md_equal(kind, "native") ? ROLE_NATIVE
                  : md_equal(kind, "host functions") ? ROLE_HOST : ROLE_TYPE;
        *out = (Heading){role, kind, name, false};
    }
    return true;
}

static bool algodown_fence(MdArena *a, const MdNode *n) {
    const char *word = n->type == MD_N_FENCE ? first_word(a, n->info ? n->info : "", NULL) : NULL;
    return word && md_equal(word, "algodown");
}

static bool input_table(MdArena *a, const MdNode *n) {
    if (n->type != MD_N_TABLE) return false;
    Rows rows = {0};
    collect_rows(a, n, &rows);
    bool inputs = rows.count && rows.items[0].count &&
                  (md_iequal(rows.items[0].cells[0], "input") || md_iequal(rows.items[0].cells[0], "inputs"));
    md_vec_free(&rows);
    return inputs;
}

/* The line's text when it starts with `word`, in any case. */
static bool line_starts(const char *line, const char *word) { return md_istarts_with(skip_regex_space(line), word); }

static size_t past_of(const Parser *p, const MdNode *n) {
    return n->map[1] < p->line_count ? n->map[1] : p->line_count;
}

/* Whether a plain heading in a Functions section or a type declares a member: its own blocks define something. */
static bool defines_member(Parser *p, const MdNode *root, size_t i) {
    static const char *const CLAUSES[] = {"gives ", "defined by ", "changes ", "for any type", "it is static",
                                          "it is abstract", "$$"};
    size_t level = (size_t)root->children[i]->level;
    for (++i; i < root->child_count && root->children[i]->type != MD_N_HEADING; ++i) {
        const MdNode *n = root->children[i];
        if (n->type == MD_N_ORDERED_LIST || algodown_fence(p->arena, n) || input_table(p->arena, n)) return true;
        if (n->type != MD_N_PARAGRAPH) continue;
        for (size_t k = n->map[0]; k < past_of(p, n); ++k)
            for (size_t c = 0; c < sizeof CLAUSES / sizeof *CLAUSES; ++c)
                if (line_starts(p->lines[k], CLAUSES[c])) return true;
    }
    for (; i < root->child_count; ++i) {
        const MdNode *n = root->children[i];
        if (n->type != MD_N_HEADING) continue;
        Heading child;
        if ((size_t)n->level <= level) break;
        if (declaration(p->arena, heading_text(p->arena, n), &child) && (BIT(child.role) & ANY_TEST)) return true;
    }
    return false;
}

/* A level-one heading such as `# Tests` or `# Functions` is the document's title when it is the only one, has no
 * content of its own kind and contains a declaration that can't belong to it. A plain child that could be a member in
 * one reading and prose in the other makes the document ambiguous. */
static bool keyword_title(Parser *p, const MdNode *root, size_t i, const Heading *h) {
    MdArena *a = p->arena;
    if (root->children[i]->level != 1 || *h->name) return false;
    for (size_t k = 0; k < root->child_count; ++k) {
        const MdNode *n = root->children[k];
        if (k != i && n->type == MD_N_HEADING && (k < i || n->level == 1)) return false;
    }
    size_t k = i + 1;
    for (; k < root->child_count && root->children[k]->type != MD_N_HEADING; ++k) {
        const MdNode *n = root->children[k];
        if (n->type == MD_N_FENCE || n->type == MD_N_TABLE || n->type == MD_N_ORDERED_LIST ||
            (n->type == MD_N_BULLET_LIST && h->role == ROLE_CONSTANTS) ||
            (n->type == MD_N_PARAGRAPH && (line_starts(p->lines[n->map[0]], "check that ") ||
                                           line_starts(p->lines[n->map[0]], "from `"))))
            return false;
    }
    bool foreign = false;
    size_t plain = 0;
    int direct = 0;
    for (; k < root->child_count; ++k) {
        const MdNode *n = root->children[k];
        if (n->type != MD_N_HEADING) continue;
        if (!direct || n->level < direct) direct = n->level;
        if (n->level > direct) continue;
        Heading child;
        if (declaration(a, heading_text(a, n), &child)) foreign = foreign || !(OWNERS[h->role].allows & BIT(child.role));
        else if (!plain && OWNERS[h->role].plain != ROLE_PROSE && defines_member(p, root, k)) plain = node_line(n);
    }
    if (foreign && plain)
        structure_error(p, plain, md_format(a, "`# %s` could be the document's title or a group that owns this heading",
                                            heading_text(a, root->children[i])),
                        "give the document another title, or name the declaration in full, such as `## Function: name`");
    return foreign;
}

/* A check written where only prose is read. A document whose test looks checked but isn't must not pass. */
static bool starts_check(const char *text) {
    text = skip_regex_space(text);
    size_t d = strspn(text, "0123456789");
    if (d && (text[d] == '.' || text[d] == ')')) text = skip_regex_space(text + d + 1);
    return md_istarts_with(text, "check that ") || md_starts_with(text, "assert ") || md_starts_with(text, "assert(");
}

/* Past what a reader sees as space or as a mark: `**`, a tag, an entity such as `&nbsp;`, and the spaces of Unicode. */
static const char *skip_marks(const char *text) {
    static const char *const SPACES[] = {"\xC2\xA0", "\xE2\x80\xAF", "\xE2\x81\x9F", "\xE2\x81\xA0", "\xE3\x80\x80", "\xEF\xBB\xBF"};
    for (;;) {
        const char *from = text;
        while (md_space(*text) || (*text && strchr("*_~`\\", *text))) ++text;
        if (*text == '<' || *text == '&') {
            size_t n = strcspn(text, *text == '<' ? ">\n" : "; \n");
            if (text[n] == '>' || text[n] == ';') text += n + 1;
        }
        for (size_t i = 0; i < sizeof SPACES / sizeof *SPACES; ++i)
            if (md_starts_with(text, SPACES[i])) text += strlen(SPACES[i]);
        if (md_starts_with(text, "\xE2\x80") && (unsigned char)text[2] >= 0x80 && (unsigned char)text[2] <= 0x8D) text += 3;     /* U+2000 to U+200D */
        if (text == from) return text;
    }
}

/* The length of `a)`, `iii)` or `a. `, which count as numbers do. */
static size_t counter(const char *text) {
    size_t n = 0;
    while (md_alpha(text[n])) ++n;
    return n && n < 5 && (text[n] == ')' || (n == 1 && text[n] == '.' && md_space(text[2]))) ? n + 1 : 0;
}

/* The same words in prose, whatever stands around them: `- [x] **Check that** ...`, or a line break after `Check`. */
static bool reads_as_check(const char *text) {
    text += counter(text);
    while (*text && !md_alpha(*text)) {
        size_t d = strspn(text, "0123456789");
        if (*text == '\n') return false;
        if (d) --d;
        if (text[0] == '[' && text[1] && strchr(" xX", text[1]) && text[2] == ']') d = 2;
        if (text[0] == '<') {
            d = strcspn(text, ">\n");
            if (text[d] != '>') return false;
        }
        if (text[0] == '&' && text[strcspn(text, "; \n")] == ';') d = strcspn(text, ";");
        if (text[0] == '!' && text[1] == '[' && strchr(text, ')')) d = (size_t)(strchr(text, ')') - text);
        text += d + 1;
        text += counter(text);
    }
    bool check = md_istarts_with(text, "check"), assertion = md_istarts_with(text, "assert");
    if (!check && !assertion) return false;
    const char *rest = text + (check ? 5 : 6), *next = skip_marks(rest);
    if (next != rest && md_istarts_with(next, "that") && !md_alpha(next[4])) return true;
    bool apart = *next == '(';                  /* `**assert** 1 == 2`, but not the name `assert_close` */
    for (const char *c = rest; c < next; ++c) apart = apart || md_space(*c) || (unsigned char)*c >= 0x80 || *c == '&';
    return md_starts_with(text, "assert") && *next && apart;
}

/* The first line of `text` that starts a check, counted from one, or 0. An HTML comment may hold one. */
static size_t check_line(const char *text) {
    size_t line = 1;
    while (*text) {
        if (md_space(*text)) {
            line += *text++ == '\n';
        } else if (md_starts_with(text, "<!--")) {
            const char *close = strstr(text, "-->");
            if (!close) return 0;
            while (text < close + 3) line += *text++ == '\n';
        } else if (reads_as_check(text)) {
            return line;
        } else {
            text += strcspn(text, "\n");
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------------------------------ definitions */

static void blank_lines(Parser *p, size_t from, size_t to) {
    for (size_t k = from; k < to && k < p->line_count; ++k) p->lines[k] = "";
}

/* The lines [from, to) as one line of text. */
static const char *joined_lines(Parser *p, size_t from, size_t to) {
    MdBuf text = {0};
    md_buf_reserve(&text, 0);
    for (size_t k = from; k < to; ++k) md_buf_printf(&text, "%s%s", k > from ? " " : "", md_strip(p->arena, p->lines[k]));
    const char *all = md_strip(p->arena, md_buf_take(&text, p->arena));
    md_buf_free(&text);
    return all;
}

/* A name in an equation: `x`, `max\_value`, `\mathit{max value}`, `\text{square}` or `*x*`. */
static const char *equation_name(MdArena *a, const char *text) {
    static const char *const COMMANDS[] = {"\\mathit", "\\mathrm", "\\text", "\\operatorname"};
    text = md_strip(a, text);
    for (size_t i = 0; i < sizeof COMMANDS / sizeof *COMMANDS; ++i) {
        size_t n = strlen(COMMANDS[i]), end = strlen(text);
        if (md_starts_with(text, COMMANDS[i]) && *skip_regex_space(text + n) == '{' && text[end - 1] == '}') {
            const char *open = skip_regex_space(text + n);
            text = md_strndup(a, open + 1, (size_t)(text + end - open) - 2);
            break;
        }
    }
    MdBuf plain = {0};
    md_buf_reserve(&plain, 0);
    if (*text == '\\' && md_alpha(text[1])) ++text;      /* \theta */
    for (const char *c = text; *c; ++c)
        if (*c != '\\') md_buf_putc(&plain, *c);
    const char *name = md_english_name(a, md_strip_chars(a, plain.data, "* "));
    md_buf_free(&plain);
    return name;
}

/* `name(a, b)` on the left of an equation. Returns NULL when it isn't a call, so the equation is only prose. */
static const char *equation_call(MdArena *a, const char *left, Names *args) {
    size_t n = strlen(left);
    const char *open = NULL;
    int braces = 0;
    for (const char *c = left; *c && !open; ++c) {
        if (*c == '{') ++braces;
        else if (*c == '}') --braces;
        else if (*c == '(' && !braces) open = c;
    }
    if (!open || !n || left[n - 1] != ')') return NULL;
    const char *callee = md_strip(a, md_strndup(a, left, (size_t)(open - left)));
    size_t c = strlen(callee);
    if (md_ends_with(callee, "\\left")) callee = md_strndup(a, callee, c - 5);
    const char *inside = md_strndup(a, open + 1, (size_t)(left + n - open) - 2);
    if (md_ends_with(md_strip(a, inside), "\\right")) {
        inside = md_strip(a, inside);
        inside = md_strndup(a, inside, strlen(inside) - 6);
    }
    if (*skip_regex_space(inside))
        for (const char *at = inside;;) {
            size_t w = strcspn(at, ",");
            const char *arg = equation_name(a, md_strndup(a, at, w));
            if (!arg) return NULL;
            md_vec_push(args, arg);
            if (!at[w]) break;
            at += w + 1;
        }
    return equation_name(a, callee);
}

static void function_inputs(Parser *p, const MdNode *root, size_t from, size_t to, Names *names) {
    for (size_t i = from; i < to; ++i) {
        if (!input_table(p->arena, root->children[i])) continue;
        Rows rows = {0};
        collect_rows(p->arena, root->children[i], &rows);
        for (size_t r = 1; r < rows.count; ++r)
            if (rows.items[r].count) md_vec_push(names, md_unit_name(p->arena, rows.items[r].cells[0]));
        md_vec_free(&rows);
    }
}

/* `$$name(inputs) = expression$$`: the step it stands for. NULL when the equation is prose. */
static const char *equation_step(Parser *p, const char *function, const Names *inputs, const char *text, size_t line) {
    MdArena *a = p->arena;
    const char *close = strstr(text + 2, "$$");
    if (!close) {
        structure_error(p, line, "this equation has no closing `$$`", "keep the equation in one paragraph, without blank lines");
        return NULL;
    }
    const char *body = md_strip(a, md_strndup(a, text + 2, (size_t)(close - text) - 2));
    const char *equals = strchr(body, '=');
    if (!equals) return NULL;
    Names args = {0};
    const char *name = equation_call(a, md_strip(a, md_strndup(a, body, (size_t)(equals - body))), &args);
    const char *step = NULL;
    if (name && md_equal(name, function)) {
        bool same = args.count == inputs->count;
        for (size_t i = 0; same && i < args.count; ++i) same = md_equal(args.items[i], inputs->items[i]);
        size_t n = strlen(equals + 1);
        while (n && (md_space(equals[n]) || strchr(".,;", equals[n]))) --n;
        if (!same) {
            MdBuf want = {0};
            md_buf_printf(&want, "%s(", function);
            for (size_t i = 0; i < inputs->count; ++i) md_buf_printf(&want, "%s%s", i ? ", " : "", inputs->items[i]);
            structure_error(p, line, md_format(a, "the equation must define %s)", want.data),
                            "list the inputs in the order of the table");
            md_buf_free(&want);
        } else if (*skip_regex_space(close + 2) && !md_equal(skip_regex_space(close + 2), ".")) {
            structure_error(p, line, "put text after the equation in its own paragraph", NULL);
        }
        step = md_format(a, "1. Return $%s$.", md_strndup(a, equals + 1, n));
    }
    md_vec_free(&args);
    return step;
}

/* `Gives a number in m/s.`: records the unit and leaves `Gives a number.` for the English reader. */
static void result_unit(Parser *p, MdCoreSection *sec, const char *key, size_t k) {
    MdArena *a = p->arena;
    const char *line = md_strip(a, p->lines[k]), *in = NULL;
    for (const char *at = line; (at = strstr(at, " in ")); ++at) in = at;
    if (!in || !md_ends_with(line, ".")) return;
    const char *unit = md_strip_chars(a, md_strndup(a, in + 4, strlen(in) - 5), "` ");
    if (!*unit) structure_error(p, k + 1, "expected a unit after `in`", "for example `Gives a number in m/s.`");
    md_map_set(&sec->units, key, (void *)unit);
    p->lines[k] = md_format(a, "%s.", md_strndup(a, line, (size_t)(in - line)));
}

/* The clauses of a function's or method's paragraph. True when it defined the function. */
static bool function_text(Parser *p, MdCoreSection *sec, const char *function, const char *unit_key,
                          const Names *inputs, const MdNode *n) {
    size_t past = past_of(p, n);
    for (size_t k = n->map[0]; k < past; ++k) {
        const char *step = NULL;
        if (line_starts(p->lines[k], "gives ")) {
            result_unit(p, sec, unit_key, k);
        } else if (line_starts(p->lines[k], "defined by ")) {
            step = md_format(p->arena, "1. Return %s", skip_regex_space(joined_lines(p, k, past) + 11));
        } else if (line_starts(p->lines[k], "$$")) {
            step = equation_step(p, function, inputs, joined_lines(p, k, past), k + 1);
            if (!step) return false;
        } else if (reads_as_check(p->lines[k])) {
            structure_error(p, k + 1, "this check is not a step, so it would never run",
                            "number it: `1. Check that ...`, or put it in a Test section");
        }
        if (!step) continue;
        blank_lines(p, k, past);
        p->lines[k] = step;
        return true;
    }
    return false;
}

/* The unit column of a table of inputs, fields or constants. */
static void table_units(Parser *p, MdCoreSection *sec, const MdTable *table, const char *prefix) {
    if (!table->row_count) return;
    MdRow header = table->rows[0];
    size_t unit = header.count;
    for (size_t k = 1; k < header.count; ++k)
        if (md_iequal(header.cells[k], "unit")) unit = k;
    if (unit == header.count) return;
    for (size_t r = 1; r < table->row_count; ++r) {
        const char *text = table->rows[r].cells[unit];
        if (*text)
            md_map_set(&sec->units, md_format(p->arena, "%s%s", prefix, md_unit_name(p->arena, table->rows[r].cells[0])),
                       (void *)text);
    }
}

/* ------------------------------------------------------------------------------------------------ tests */

static void unread_checks(Parser *p, const MdNode *n, const char *where) {
    if (n->type == MD_N_FENCE || n->type == MD_N_CODE_BLOCK) {
        size_t count;
        const char **lines = md_splitlines(p->arena, n->content ? n->content : "", &count);
        for (size_t k = 0; k < count; ++k)
            if (starts_check(lines[k])) {
                structure_error(p, n->map[0] + k + (n->type == MD_N_FENCE ? 2 : 1),
                                "this check is in a block that isn't run", "use an ```algodown block or numbered steps");
                return;
            }
    } else if (n->type == MD_N_PARAGRAPH || n->type == MD_N_HEADING || n->type == MD_N_HTML_BLOCK) {
        size_t at = check_line(n->type == MD_N_HTML_BLOCK ? n->content ? n->content : "" : md_markdown_inline(n));
        if (at)
            structure_error(p, node_line(n) + at - 1, md_format(p->arena, "this check is in %s, so it would never run", where),
                            "write the test's checks as numbered steps");
    } else {
        for (size_t i = 0; i < n->child_count; ++i) unread_checks(p, n->children[i], where);
    }
}

/* The reader of steps goes on with a line that starts with spaces and reaches the text of the step. Markdown also shows
 * other lines as a part of the step, and those would be dropped. */
static void step_lines(Parser *p, const MdNode *n) {
    size_t text_at = 0;
    for (size_t k = n->map[0]; k < past_of(p, n); ++k) {
        const char *line = p->lines[k], *text = line;
        size_t column = 0;
        for (; md_space(*text); ++text) column = *text == '\t' ? (column / 4 + 1) * 4 : column + 1;
        size_t d = strspn(text, "0123456789");
        if (!*text) continue;
        if (d && (text[d] == '.' || text[d] == ')')) text_at = column + d + 2;
        else if (*line != ' ' || (size_t)(text - line) < text_at) {
            structure_error(p, k + 1, "this line looks like a part of the step above it, but would be ignored",
                            md_format(p->arena, "start it with %zu spaces, or leave a line empty before a note", text_at));
            return;
        }
    }
}

/* `From `file.csv`.` */
static bool from_line(Parser *p, MdCoreSection *sec, const MdNode *n) {
    const char *s = md_strip(p->arena, md_markdown_inline(n));
    if (!md_istarts_with(s, "from `")) return false;
    const char *quote = strchr(s + 6, '`');
    if (!quote || quote == s + 6 || strcmp(quote + 1, "."))
        structure_error(p, node_line(n), "expected one file: From `file.csv`.", NULL);
    else if (sec->resource)
        structure_error(p, node_line(n), "this section already names a file", "use one section for each file");
    else
        sec->resource = md_strndup(p->arena, s + 6, (size_t)(quote - s) - 6);
    return true;
}

/* A heading such as `Tets: square` over a table of expected values: a misspelled declaration, not prose. */
static void misspelled_tests(Parser *p, const MdNode *root, size_t i, const char *title) {
    static const char *const WORDS[] = {"tests", "test"};
    const char *colon = strchr(title, ':');
    if (!colon) return;
    const char *word = md_lowercase(p->arena, md_strip(p->arena, md_strndup(p->arena, title, (size_t)(colon - title))));
    if (strchr(word, ' ') || !md_did_you_mean(p->arena, word, WORDS, 2)) return;
    for (size_t k = i + 1; k < root->child_count && root->children[k]->type != MD_N_HEADING; ++k) {
        const MdNode *n = root->children[k];
        bool check = n->type == MD_N_PARAGRAPH && reads_as_check(md_markdown_inline(n));
        if (n->type == MD_N_ORDERED_LIST && n->child_count && n->children[0]->child_count &&
            n->children[0]->children[0]->type == MD_N_PARAGRAPH)
            check = reads_as_check(md_markdown_inline(n->children[0]->children[0]));
        if (n->type == MD_N_TABLE) {
            Rows rows = {0};
            collect_rows(p->arena, n, &rows);
            for (size_t c = 0; rows.count && c < rows.items[0].count; ++c)
                check = check || md_iequal(rows.items[0].cells[c], "expected") || md_iequal(rows.items[0].cells[c], "error");
            md_vec_free(&rows);
        }
        if (!check) continue;
        structure_error(p, node_line(root->children[i]), md_format(p->arena, "`%s` is not a section keyword, so these checks "
                        "would never run", word), "write `Test: name` or `Tests: function`");
        return;
    }
}

/* ------------------------------------------------------------------------------------------------ sections */

static void check_rows(Parser *p, const MdNode *table) {
    for (size_t j = 0; j < table->child_count; ++j)
        for (size_t r = 0; r < table->children[j]->child_count; ++r)
            if (table->children[j]->children[r]->row_mismatch)
                structure_error(p, node_line(table->children[j]->children[r]),
                                "this row has more or fewer cells than the table's header",
                                "write `\\|` for a bar inside a cell");
}

/* `square[T]` and `Dog(Animal)` are declarations of `square` and `Dog`. */
static const char *declared_name(MdArena *a, const char *header) {
    header = md_strip_chars(a, header, "*` ");
    return md_unit_name(a, md_strndup(a, header, strcspn(header, "[(")));
}

static const char *describe(MdArena *a, const Owner *owner) {
    bool shown = owner->role == ROLE_FUNCTION || owner->role == ROLE_TYPE || owner->role == ROLE_METHOD ||
                 owner->role == ROLE_TEST || owner->role == ROLE_ENUM || owner->role == ROLE_NATIVE;
    if (owner->role == ROLE_PROSE) return "the documentation of an executable section";
    return shown && *owner->name ? md_format(a, "%s %s", OWNERS[owner->role].title, owner->name) : OWNERS[owner->role].title;
}

/* The table of a Constants section, as the items of its list form: `| name | value |`, with a type or a unit. */
static void constant_items(Parser *p, MdCoreSection *sec) {
    MdArena *a = p->arena;
    for (size_t j = 0; j < sec->tables.count; ++j) {
        const MdTable *t = &sec->tables.items[j];
        size_t at[4] = {SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX}, known = 0;
        static const char *const COLUMNS[] = {"name", "value", "type", "unit"};
        for (size_t c = 0; t->row_count && c < t->rows[0].count; ++c)
            for (size_t k = 0; k < 4; ++k)
                if (md_iequal(t->rows[0].cells[c], COLUMNS[k]) && at[k] == SIZE_MAX) at[k] = c, ++known;
        if (at[0] == SIZE_MAX || at[1] == SIZE_MAX || known != t->rows[0].count) {
            structure_error(p, t->line, "a table of constants has the columns `name` and `value`, and may have `type` and `unit`", NULL);
            continue;
        }
        for (size_t r = 1; r < t->row_count; ++r) {
            const MdRow *row = &t->rows[r];
            if (row->count != t->rows[0].count) continue;
            const char *type = at[2] == SIZE_MAX ? "" : row->cells[at[2]], *value = row->cells[at[1]];
            bool text = md_iequal(type, "text") || md_equal(type, "str"), yes = md_iequal(value, "true"), no = md_iequal(value, "false");
            if (text && *value != '"') {
                MdBuf quoted = {0};
                md_buf_putc(&quoted, '"');
                for (const char *c = value; *c; ++c) md_buf_printf(&quoted, "%s%c", *c == '"' || *c == '\\' ? "\\" : "", *c);
                md_buf_putc(&quoted, '"');
                value = md_buf_take(&quoted, a);
                md_buf_free(&quoted);
            } else if (!text && (yes || no)) value = yes ? "True" : "False";
            const char *kind = text ? "str" : yes || no ? "bool" : md_iequal(type, "whole number") || md_equal(type, "int") ? "int" : "float";
            if (*type && !text && !md_iequal(type, "number") && !md_equal(type, "float") && !md_equal(kind, "int") && !md_equal(kind, "bool"))
                structure_error(p, row->line, md_format(a, "unknown type `%s` for a constant", type), "types: number, whole number, text, true or false");
            else
                md_vec_push(&sec->items, ((MdItem){md_format(a, "%s: %s = %s", md_unit_name(a, row->cells[at[0]]), kind, value), row->line}));
        }
    }
}

/* The English mapping table of an External section, as the items of a Native one. */
static void external_files(Parser *p, MdCoreSection *sec) {
    for (size_t j = 0; j < sec->tables.count; ++j) {
        MdTable t = sec->tables.items[j];
        if (!t.row_count || t.rows[0].count != 2 || !md_iequal(t.rows[0].cells[0], "language") ||
            !md_iequal(t.rows[0].cells[1], "implementation"))
            continue;
        for (size_t r = 1; r < t.row_count; ++r) {
            const char *item = md_format(p->arena, "%s: `%s`", t.rows[r].cells[0], t.rows[r].cells[1]);
            md_vec_push(&sec->items, ((MdItem){item, t.rows[r].line}));
        }
    }
}

/* What a section's own blocks held. */
typedef struct {
    bool steps, defined;
} Content;

static Content read_blocks(Parser *p, const MdNode *root, size_t from, size_t to, const Heading *h, MdCoreSection *sec,
                           const char *member) {
    MdArena *a = p->arena;
    Content found = {false, false};
    bool testing = h->role == ROLE_TESTS || h->role == ROLE_TEST;
    bool callable = h->role == ROLE_FUNCTION || h->role == ROLE_METHOD;
    const char *function = member ? member : declared_name(a, h->name);
    const char *unit_key = member ? md_format(a, "%s.return", member) : "return";
    Names inputs = {0};
    if (callable) function_inputs(p, root, from, to, &inputs);
    size_t single = 0;
    for (size_t i = from; i < to; ++i) {
        const MdNode *n = root->children[i];
        size_t at = n->map[0];
        const char *info = n->type == MD_N_FENCE ? md_strip(a, n->info ? n->info : "") : "";
        if (h->role == ROLE_OUTPUT) {
            if (n->type != MD_N_FENCE || (*info && !md_equal(info, "text") && !md_equal(info, "output"))) continue;
            if (p->spec->expected) structure_error(p, at + 1, "the document already has expected output", NULL);
            p->spec->expected = n->content ? n->content : "";
            continue;
        }
        bool foreign_fence = n->type == MD_N_FENCE && h->role != ROLE_NATIVE && !algodown_fence(a, n) &&
                             !md_starts_with(info, MD_OLD_NAME) && !md_starts_with(info, "weft");
        if (n->type == MD_N_BLOCKQUOTE && callable) {       /* a quotation is the function's description */
            for (size_t k = at; k < past_of(p, n); ++k)
                if (*md_strip(a, p->lines[k]) != '>') p->lines[k] = "";
            continue;
        }
        if (foreign_fence || n->type == MD_N_CODE_BLOCK || n->type == MD_N_HTML_BLOCK || n->type == MD_N_BLOCKQUOTE) {
            if (testing)
                unread_checks(p, n, n->type == MD_N_BLOCKQUOTE ? "a quotation" : "a block of HTML");
            blank_lines(p, at, past_of(p, n));
            continue;
        }
        if (testing && n->type == MD_N_BULLET_LIST) unread_checks(p, n, "a bulleted list");
        if (n->type == MD_N_TABLE) check_rows(p, n);
        if (n->type == MD_N_ORDERED_LIST) {
            found.steps = true;
            if (callable || testing || h->role == ROLE_MAIN) step_lines(p, n);
        }
        if (n->type == MD_N_PARAGRAPH) {
            if (callable || h->external) {
                if (function_text(p, sec, function, unit_key, &inputs, n)) {
                    if (found.defined) structure_error(p, at + 1, "this function is already defined", "keep one definition");
                    found.defined = true;
                    continue;
                }
            } else if (h->role == ROLE_MAIN && reads_as_check(md_markdown_inline(n))) {
                structure_error(p, at + 1, "this check is not a step, so it would never run", "number it: `1. Check that ...`");
            } else if (testing && line_starts(p->lines[at], "check that ")) {
                if (single) {
                    structure_error(p, at + 1, "number the steps when a test has more than one check",
                                    "`1. Check that ...`, then `2. Check that ...`");
                    continue;
                }
                single = at + 1;
                const char *step = md_format(a, "1. %s", joined_lines(p, at, past_of(p, n)));
                blank_lines(p, at, past_of(p, n));
                p->lines[at] = step;
                continue;
            } else if (testing) {
                size_t inside = check_line(md_markdown_inline(n));
                if (inside)
                    structure_error(p, at + inside, "this check is inside a paragraph or has marks around it, so it would never run",
                                    "number it, without the marks: `1. Check that ...`");
            }
            if ((testing || h->role == ROLE_DATA) && from_line(p, sec, n)) continue;
        }
        p->core = sec;
        core_node(p, n, at, at + 1);
    }
    if (single && found.steps)
        structure_error(p, single, "number this check like the test's other steps", "`1. Check that ...`");
    found.steps = found.steps || single;
    md_vec_free(&inputs);
    return found;
}

static size_t read_heading(Parser *p, const MdNode *root, size_t i, const Owner *parent) {
    MdArena *a = p->arena;
    MdSpec *spec = p->spec;
    const MdNode *node = root->children[i];
    size_t line = node_line(node), first = i + 1, end = first;
    while (end < root->child_count && root->children[end]->type != MD_N_HEADING) ++end;
    size_t past = end < root->child_count ? root->children[end]->map[0] : p->line_count;
    const char *title = heading_text(a, node);

    Heading h;
    bool declared = declaration(a, title, &h);
    if (declared && keyword_title(p, root, i, &h)) {
        h = (Heading){ROLE_PROSE, NULL, "", false};
        declared = false;
    } else if (declared && parent->inside && !(OWNERS[parent->role].allows & BIT(h.role) && parent->role != ROLE_PROSE)) {
        const char *what = *h.name ? title : OWNERS[h.role].title;
        structure_error(p, line, md_format(a, "%s cannot be declared inside %s", what, describe(a, parent)),
                        md_format(a, "move it outside that section, or write the heading as `%.*s `%s`` if it is prose",
                                  node->level, "######", title));
    } else if (!declared) {
        static const char *const NAMED[] = {"function", "class", "abstract class", "interface", "record", "enum", "native"};
        for (size_t k = 0; k < sizeof NAMED / sizeof *NAMED; ++k)
            if (named_part(a, title, NAMED[k]))
                structure_error(p, line, md_format(a, "this %s has no name", NAMED[k]), "write the name after the colon");
        static const char *const UNSUPPORTED[] = {"model", "webhook"};
        for (size_t k = 0; !parent->inside && k < 2; ++k)
            if (named_part(a, title, UNSUPPORTED[k]))
                structure_error(p, line, md_format(a, "source 0.2 does not read `%s:` sections", UNSUPPORTED[k]),
                                "keep data pipelines and services in a 0.1 document");
        Role plain = parent->inside ? OWNERS[parent->role].plain : ROLE_PROSE;
        if ((plain == ROLE_FUNCTION || plain == ROLE_METHOD) && !defines_member(p, root, i)) plain = ROLE_PROSE;
        if (plain == ROLE_FUNCTION) h = (Heading){plain, "function", md_unit_name(a, title), false};
        else if (plain == ROLE_METHOD) h = (Heading){plain, NULL, md_unit_name(a, title), false};
        else if (plain == ROLE_TEST) h = (Heading){plain, "test", title, false};
        else if (!parent->inside) misspelled_tests(p, root, i, title);
    }
    bool prose = h.role == ROLE_PROSE, member = h.role == ROLE_METHOD;
    if (prose && !parent->tested && p->spec->tests.count && reads_as_check(title))
        structure_error(p, line, "this check is a heading, so it would never run", "write it as a step of the test, or give the heading other words");
    bool testing = h.role == ROLE_TESTS || h.role == ROLE_TEST;
    if (declared && !*h.name && (h.role == ROLE_TEST || h.role == ROLE_DATA || h.external ||
                                 (h.role == ROLE_TESTS && strchr(title, ':'))))
        structure_error(p, line, md_format(a, "`%s` has no name", title), "write the name after the colon");

    MdCoreSection *sec = member ? parent->body : md_alloc(a, sizeof *sec);
    if (!member) {
        sec->modern = true;
        sec->test = testing;
        sec->line = line;
        sec->level = (size_t)node->level;
        sec->kind = h.kind ? h.kind : "";
        sec->header = h.name;
    }
    if ((h.role == ROLE_FUNCTION || h.role == ROLE_NATIVE) && !md_equal(sec->kind, "functions"))
        sec->header = md_format(a, "%s%s", declared_name(a, h.name), md_strip_chars(a, h.name, "*` ") + strcspn(md_strip_chars(a, h.name, "*` "), "[("));
    Owner current = {h.role, parent->inside || !prose, h.role == ROLE_PROSE ? "" : h.name, NULL, sec,
                     h.role == ROLE_TEST || (prose && parent->tested)};
    if (h.role == ROLE_FUNCTION || h.role == ROLE_NATIVE) current.association = declared_name(a, h.name);
    else if (h.role == ROLE_TYPE) {
        const char *word = first_word(a, h.name, NULL);
        current.association = declared_name(a, word ? word : "");
    }
    else if (member) current.association = md_format(a, "%s.%s", parent->association, h.name);
    else if (testing) {
        const char *own = h.role == ROLE_TESTS && *h.name ? md_strip_chars(a, h.name, "` ") : NULL;
        const char *dot = own ? strchr(own, '.') : NULL;
        if (dot) own = md_format(a, "%s.%s", declared_name(a, md_strndup(a, own, (size_t)(dot - own))), declared_name(a, dot + 1));
        else if (own) own = declared_name(a, own);
        current.association = sec->association = own ? own : parent->association;
        if (parent->role == ROLE_TESTS)
            for (size_t k = 0; k < parent->body->scopes.count; ++k) md_vec_push(&sec->scopes, parent->body->scopes.items[k]);
        if (h.role == ROLE_TESTS) md_vec_push(&sec->scopes, line);
        sec->header = h.role == ROLE_TEST ? h.name : "";
    } else if (h.role == ROLE_DATA && parent->role == ROLE_TESTS) {
        sec->group = parent->body->line;
    }

    Content found = {false, false};
    size_t tables = sec->tables.count, errors = p->errors->items.count;
    if (!prose) found = read_blocks(p, root, first, end, &h, sec, member ? h.name : NULL);
    for (size_t k = i; current.tested && prose && k < end; ++k)
        unread_checks(p, root->children[k], k == i ? "a heading" : "the documentation of a test");
    if (member) p->lines[line - 1] = md_format(a, "### %s", title);
    bool fenced = !member && sec->code.count;
    if (found.defined && (found.steps || fenced))
        structure_error(p, line, md_format(a, "`%s` has two definitions", h.name),
                        "keep the expression, the numbered steps or the code block");
    else if (found.steps && fenced && (h.role == ROLE_FUNCTION || h.role == ROLE_MAIN || testing))
        structure_error(p, line, "this section has numbered steps and a code block",
                        "keep one of them, or move the explanation to a subsection");
    for (size_t j = tables; !prose && j < sec->tables.count; ++j) {
        const MdTable *t = &sec->tables.items[j];
        const char *head = t->row_count && t->rows[0].count ? t->rows[0].cells[0] : "";
        if (md_iequal(head, "input") || md_iequal(head, "inputs"))
            table_units(p, sec, t, member ? md_format(a, "%s.", h.name) : "");
        else if ((h.role == ROLE_TYPE && md_iequal(head, "field")) || (h.role == ROLE_CONSTANTS && md_iequal(head, "name")))
            table_units(p, sec, t, "");
    }
    if (h.role == ROLE_CONSTANTS) constant_items(p, sec);
    if (h.external) {
        sec->kind = "function";
        external_files(p, sec);
    }
    if (!prose && h.role != ROLE_OUTPUT && h.role != ROLE_TYPE && !member) lower_section(p, sec, line, past);
    if (h.external) {
        sec->kind = "native";
        if (!sec->code.count)
            structure_error(p, line, "an external function needs a typed signature", "add a table of inputs or a `Gives ...` line");
    }

    if (h.role == ROLE_MAIN && !sec->code.count && p->errors->items.count == errors)
        structure_error(p, line, "Main has nothing to run", "write numbered steps or an ```algodown block");
    size_t cases = spec->tests.count;
    if (testing) {
        if (h.role == ROLE_TEST || sec->code.count || sec->tables.count || sec->resource) md_vec_push(&spec->tests, sec);
        if (h.role == ROLE_TEST && !sec->code.count && !sec->tables.count && !sec->resource && p->errors->items.count == errors)
            structure_error(p, line, md_format(a, "test `%s` checks nothing", h.name),
                            "add `Check that ...`, a table of cases or From `file.csv`.");
    } else if (h.role == ROLE_DATA) {
        md_vec_push(&spec->datasets, sec);
    } else if (h.role == ROLE_OUTPUT) {
        if (!spec->expected) structure_error(p, line, "Output needs a text block", "put the expected output in a ```text block");
    } else if (!prose && !member) {
        for (size_t k = 0; h.role == ROLE_MAIN && k < spec->core.count; ++k)
            if (md_equal(spec->core.items[k]->kind, "main"))
                structure_error(p, line, md_format(a, "Main is already defined on line %zu", spec->core.items[k]->line),
                                "a program has one Main section");
        md_vec_push(&spec->core, sec);
    }

    i = end;
    while (i < root->child_count && root->children[i]->level > node->level) i = read_heading(p, root, i, &current);
    size_t last = i < root->child_count ? root->children[i]->map[0] : p->line_count;
    if (h.role == ROLE_TYPE) lower_section(p, sec, line, last);
    if (h.role == ROLE_TESTS && cases == spec->tests.count)
        structure_error(p, line, "this Tests section has no tests", "add a table of cases or a `Test: name` section");
    /* A type is read as a whole after its children, so only its members' own lines may remain. */
    if ((parent->role == ROLE_TYPE && !member) || parent->role == ROLE_METHOD) blank_lines(p, line - 1, last);
    return i;
}

static void hierarchy(Parser *p, const MdNode *root) {
    const Owner document = {ROLE_DOCUMENT, false, "", NULL, NULL, false};
    const char **copy = md_alloc(p->arena, (p->line_count + 1) * sizeof *copy);
    if (p->line_count) memcpy(copy, p->lines, p->line_count * sizeof *copy);
    p->lines = p->spec->body_lines = copy;
    for (size_t i = 0; i < root->child_count;) {
        if (root->children[i]->type == MD_N_HEADING) i = read_heading(p, root, i, &document);
        else ++i;
    }
}
