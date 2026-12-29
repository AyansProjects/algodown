/* A port of the reference compiler's parser.py: Markdown to the spec's sections. */
#include "spec.h"
#include "check.h"
#include "source_version.h"
#include "english.h"

#include <stdint.h>
#include <string.h>

const char *const MD_FIRST_PARTY[] = {"python", "c", "cpp", "rust", "typescript", "javascript", "java", "go",
                                      "csharp", "swift", "ruby", "php", "lua", "perl", "kotlin", "scala", "dart",
                                      "asm", "julia", "powershell", "matlab", "gdscript", "bash", "objc", "zig",
                                      "mojo", "glsl", "hlsl", "r", NULL};

/* Each first-party pack's extra fence tags (its name is always one). */
static const char *const TAGS[][4] = {
    {"python", "py", NULL}, {"c", NULL}, {"cpp", "c++", "cxx", NULL}, {"rust", "rs", NULL},
    {"typescript", "ts", NULL}, {"javascript", "js", "mjs", NULL}, {"java", NULL}, {"go", "golang", NULL},
    {"csharp", "cs", "c#", NULL}, {"swift", NULL}, {"ruby", "rb", NULL}, {"php", NULL}, {"lua", NULL},
    {"perl", "pl", NULL}, {"kotlin", "kt", NULL}, {"scala", "sc", NULL}, {"dart", NULL},
    {"asm", "assembly", "s", NULL}, {"julia", "jl", NULL}, {"powershell", "ps1", "pwsh", "ps"},
    {"matlab", "octave", "m", NULL}, {"gdscript", "gd", "godot", NULL}, {"bash", "sh", "shell", NULL},
    {"objc", "objective-c", "objectivec", NULL}, {"zig", NULL}, {"mojo", NULL}, {"glsl", "comp", "vert", "frag"},
    {"hlsl", NULL}, {"r", "R", NULL}};

const char *md_native_tag(const char *tag) {
    for (size_t i = 0; i < sizeof TAGS / sizeof *TAGS; ++i) {
        for (size_t j = 0; j < 4 && TAGS[i][j]; ++j) {
            if (md_iequal(TAGS[i][j], tag)) return TAGS[i][0];
        }
    }
    return NULL;
}

const char **md_splitlines(MdArena *arena, const char *text, size_t *count) {
    MD_VEC(const char *) lines = {0};
    const char *start = text, *p = text;
    while (*p) {
        size_t width = 0;
        unsigned char ch = (unsigned char)*p;
        if (ch == '\n' || ch == '\v' || ch == '\f' || ch == 0x1c || ch == 0x1d || ch == 0x1e) width = 1;
        else if (ch == '\r') width = p[1] == '\n' ? 2 : 1;
        else if (ch == 0xc2 && (unsigned char)p[1] == 0x85) width = 2;
        else if (ch == 0xe2 && (unsigned char)p[1] == 0x80 && ((unsigned char)p[2] == 0xa8 || (unsigned char)p[2] == 0xa9)) width = 3;
        if (width) {
            md_vec_push(&lines, md_strndup(arena, start, (size_t)(p - start)));
            p += width;
            start = p;
        } else {
            ++p;
        }
    }
    if (p > start) md_vec_push(&lines, md_strndup(arena, start, (size_t)(p - start)));
    const char **result = md_alloc(arena, (lines.count + 1) * sizeof *result);
    if (lines.count) memcpy(result, lines.items, lines.count * sizeof *result);
    *count = lines.count;
    md_vec_free(&lines);
    return result;
}

bool md_col(MdArena *arena, const char **lines, size_t count, size_t line, const char *needle, bool last,
            size_t *column) {
    if (!line || line > count || !needle || !*needle) return false;
    const char *text = lines[line - 1];
    const char *quoted = md_format(arena, "`%s`", needle);
    const char *found = NULL;
    for (int pass = 0; pass < 2 && !found; ++pass) {
        const char *want = pass == 0 ? quoted : needle;
        for (const char *at = strstr(text, want); at; at = strstr(at + 1, want)) {
            found = at;
            if (!last) break;
        }
        if (found && pass == 0) {
            *column = md_chars(text, (size_t)(found - text)) + 1;
            return true;
        }
    }
    if (!found) return false;
    *column = md_chars(text, (size_t)(found - text));
    return true;
}

void md_span(MdArena *arena, const char **lines, size_t count, size_t line, const char *needle, bool last,
             MdError *error) {
    size_t column;
    if (!md_col(arena, lines, count, line, needle, last, &column)) return;
    error->col_start = column + 1;
    error->col_end = column + 1 + md_chars(needle, strlen(needle));
}

/* ------------------------------------------------------------------------------------------------ front matter */

static const char *strip_front_matter(MdArena *arena, const char *text, MdSpec *spec, MdErrors *errors) {
    MdMap *meta = &spec->meta;
    if (!md_starts_with(text, "---\n")) return text;
    const char *end = strstr(text + 4, "\n---");
    if (!end) return text;
    const char *block = text + 4;
    size_t duplicate_link = 0;
    size_t block_length = (size_t)(end - block);
    char *copy = md_strndup(arena, block, block_length);
    size_t line_count;
    const char **lines = md_splitlines(arena, copy, &line_count);
    for (size_t i = 0; i < line_count; ++i) {
        const char *colon = strchr(lines[i], ':');
        if (!colon) continue;
        char *key = md_strip(arena, md_strndup(arena, lines[i], (size_t)(colon - lines[i])));
        const char *value = colon + 1;
        const char *comment = strstr(value, " #");
        char *cut = comment ? md_strndup(arena, value, (size_t)(comment - value)) : md_strdup(arena, value);
        char *setting = md_strip(arena, cut);
        if (md_equal(key, "tests_for") && md_map_has(meta, key)) duplicate_link = i + 2;
        if (md_version_key(key)) {
            if (md_map_has(meta, "algodown"))
                md_errors_add(errors, md_error(MD_VERSION_REPEATED, i + 2, NULL));
            else if (!md_supported_version(setting))
                md_errors_add(errors, md_coded_error(MD_DIAG_VERSION, MD_VERSION_ERROR, i + 2, "use a compiler that supports this document version"));
        }
        if (md_equal(key, MD_OLD_NAME))
            md_errors_add(errors, md_coded_error(MD_DIAG_VERSION, MD_OLD_VERSION_KEY, i + 2, MD_OLD_VERSION_HINT));
        if ((md_equal(key, "runs on") || md_equal(key, "runs_on")) &&
            (md_map_has(meta, "runs on") || md_map_has(meta, "runs_on")))
            md_errors_add(errors, md_error("duplicate runs on setting", i + 2, NULL));
        if (md_equal(key, "profile")) {
            bool duplicate = md_map_has(meta, key);
            if (duplicate || (!md_equal(setting, "exact") && !md_equal(setting, "fast"))) {
                spec->invalid_profile = true;
                md_errors_add(errors, md_coded_error(MD_DIAG_PROFILE, duplicate ? "duplicate numerical profile" :
                    md_format(arena, "unknown numerical profile `%s`", setting), i + 2,
                    "write profile: exact or profile: fast"));
            }
        }
        md_map_set(meta, key, setting);
    }
    if (duplicate_link && md_map_has(meta, "algodown") &&
        md_equal(md_map_get(meta, "algodown"), MD_SOURCE_HIERARCHICAL))
        md_errors_add(errors, md_error("duplicate tests_for setting", duplicate_link, NULL));
    size_t consumed = (size_t)(end + 4 - text), newlines = 0;
    for (size_t i = 0; i < consumed; ++i) newlines += text[i] == '\n';
    MdBuf buf = {0};
    for (size_t i = 0; i < newlines; ++i) md_buf_putc(&buf, '\n');
    md_buf_put(&buf, end + 4);
    char *body = md_buf_take(&buf, arena);
    md_buf_free(&buf);
    return body;
}

static void front_matter_lines(MdArena *arena, const char *text, MdMap *out) {
    if (!md_starts_with(text, "---\n")) return;
    const char *line = strchr(text, '\n') + 1;
    for (uintptr_t number = 2; line; ++number) {
        const char *next = strchr(line, '\n');
        char *ln = next ? md_strndup(arena, line, (size_t)(next - line)) : md_strdup(arena, line);
        if (md_equal(md_strip(arena, ln), "---")) break;
        char *colon = strchr(ln, ':');
        if (colon) {
            char *key = md_strip(arena, md_strndup(arena, ln, (size_t)(colon - ln)));
            if (!md_map_has(out, key)) md_map_set(out, key, (void *)number);
        }
        line = next ? next + 1 : NULL;
    }
}

static bool valid_project(const char *name) {
    if (!(*name >= 'a' && *name <= 'z') && *name != '_') return false;
    for (const char *p = name + 1; *p; ++p) {
        if (!(*p >= 'a' && *p <= 'z') && !md_digit(*p) && *p != '_') return false;
    }
    return true;
}

/* ------------------------------------------------------------------------------------------------ headings */

static const char *skip_regex_space(const char *text) {
    while (md_space(*text)) ++text;
    return text;
}

/* SECTION: `^(data|model|webhook)\s*:\s*(\w+)\s*$|^(api|environment)\s*$`, ignoring case. */
static bool section_heading(MdArena *arena, const char *text, const char **kind, const char **name) {
    static const char *const named[] = {"data", "model", "webhook", NULL};
    for (const char *const *word = named; *word; ++word) {
        if (!md_istarts_with(text, *word)) continue;
        const char *p = skip_regex_space(text + strlen(*word));
        if (*p != ':') continue;
        p = skip_regex_space(p + 1);
        const char *start = p;
        while (*p && md_word(*p)) ++p;
        if (p == start) continue;
        const char *end = p;
        if (*skip_regex_space(p)) continue;
        *kind = *word;
        *name = md_strndup(arena, start, (size_t)(end - start));
        return true;
    }
    static const char *const bare[] = {"api", "environment", NULL};
    for (const char *const *word = bare; *word; ++word) {
        if (md_istarts_with(text, *word) && !*skip_regex_space(text + strlen(*word))) {
            *kind = *word;
            *name = NULL;
            return true;
        }
    }
    return false;
}

/* CORE_SECTION: `^(abstract\s+class|class|record|interface|enum|function|native)\s*:\s*(.+?)\s*$|
 * ^(functions|constants|main)\s*$`, ignoring case. Sets the kind (lowercase, single spaces) and header. */
static bool core_heading(MdArena *arena, const char *text, const char **kind, const char **header) {
    if (strchr(text, '\n')) return false;
    const char *p = NULL, *word = NULL;
    if (md_istarts_with(text, "abstract") && md_space(text[8])) {
        const char *q = skip_regex_space(text + 8);
        if (md_istarts_with(q, "class")) {
            p = q + 5;
            word = "abstract class";
        }
    }
    static const char *const named[] = {"class", "record", "interface", "enum", "function", "native", NULL};
    for (const char *const *w = named; !word && *w; ++w) {
        if (!md_istarts_with(text, *w)) continue;
        const char *q = skip_regex_space(text + strlen(*w));
        if (*q == ':') {
            p = text + strlen(*w);
            word = *w;
        }
    }
    if (word) {
        p = skip_regex_space(p);
        if (*p == ':') {
            const char *rest = p + 1;
            if (*rest) {
                *kind = word;
                *header = md_strip(arena, rest);
                return true;
            }
        }
    }
    static const char *const bare[] = {"functions", "host functions", "constants", "main", NULL};
    for (const char *const *w = bare; *w; ++w) {
        if (md_istarts_with(text, *w) && !*skip_regex_space(text + strlen(*w))) {
            *kind = *w;
            *header = "";
            return true;
        }
    }
    return false;
}

/* ------------------------------------------------------------------------------------------------ parse */

typedef struct {
    MdArena *arena;
    MdErrors *errors;
    MdSpec *spec;
    const char **lines;
    size_t line_count;
    /* current = [kind, obj, level, broken] */
    const char *kind;       /* NULL: no current section; "core", "skip", or a section kind */
    MdCoreSection *core;
    MdOtherSection *other;
    size_t level;
    bool broken;
    bool chunk;             /* chunk_start is not None */
    size_t chunk_start;
    /* (line, level) of every top-level heading, level 0 for one that starts a section */
    MD_VEC(size_t) heading_lines, heading_levels;
} Parser;

static void flush(Parser *p, size_t upto) {
    if (p->chunk) {
        MdBuf buf = {0};
        md_buf_reserve(&buf, 0);
        if (upto > p->line_count) upto = p->line_count;
        for (size_t i = p->chunk_start; i < upto; ++i) {
            if (i > p->chunk_start) md_buf_putc(&buf, '\n');
            md_buf_put(&buf, p->lines[i]);
        }
        char *raw = md_strip(p->arena, buf.data);
        md_buf_free(&buf);
        if (*raw) md_vec_push(&p->spec->blocks, ((MdDocBlock){"md", raw, 0}));
    }
    p->chunk = false;
}

static void close_section(Parser *p, size_t upto) {
    flush(p, upto);
    if (p->kind && (md_equal(p->kind, "data") || md_equal(p->kind, "model") || md_equal(p->kind, "api"))) {
        const char *name = p->other && p->other->name ? p->other->name : "api";
        md_vec_push(&p->spec->blocks, ((MdDocBlock){p->kind, name, 0}));
    }
    p->kind = NULL;
    p->core = NULL;
    p->other = NULL;
}

static void fail(Parser *p, MdError error) {
    md_errors_add(p->errors, error);
    if (p->kind) {
        p->broken = true;
        if (p->other) p->other->broken = true;
    }
}

static size_t node_line(const MdNode *node) {
    return node->has_map ? node->map[0] + 1 : 0;
}

/* Python's str.split() on whitespace: the first word, or NULL. */
static const char *first_word(MdArena *arena, const char *text, size_t *count) {
    const char *first = NULL;
    size_t words = 0;
    const char *p = text;
    while (*p) {
        while (md_space(*p)) ++p;
        if (!*p) break;
        const char *start = p;
        while (*p && !md_space(*p)) ++p;
        if (!words) first = md_strndup(arena, start, (size_t)(p - start));
        ++words;
    }
    if (count) *count = words;
    return first;
}

static bool has_word(MdArena *arena, const char *text, const char *word) {
    const char *p = text;
    while (*p) {
        while (md_space(*p)) ++p;
        if (!*p) break;
        const char *start = p;
        while (*p && !md_space(*p)) ++p;
        if (md_equal(md_strndup(arena, start, (size_t)(p - start)), word)) return true;
    }
    return false;
}

static bool notebook_fence(MdArena *arena, const MdNode *node) {
    if (node->type != MD_N_FENCE) return false;
    const char *info = node->info ? node->info : "";
    if (!has_word(arena, info, "notebook")) return false;
    const char *first = first_word(arena, info, NULL);
    return !first || md_equal(first, "python") || md_equal(first, "py") || md_equal(first, "notebook");
}

typedef MD_VEC(MdRow) Rows;

static void collect_rows(MdArena *arena, const MdNode *node, Rows *rows) {
    if (node->type == MD_N_TR) {
        MdRow row = {node->child_count, md_alloc(arena, (node->child_count + 1) * sizeof(char *)), node_line(node)};
        for (size_t i = 0; i < node->child_count; ++i) {
            const char *text = md_strip(arena, md_markdown_inline(node->children[i]));
            row.cells[i] = md_strip_chars(arena, text, "` ");
        }
        md_vec_push(rows, row);
    }
    for (size_t i = 0; i < node->child_count; ++i) collect_rows(arena, node->children[i], rows);
}

static void list_items(Parser *p, const MdNode *list, MdCoreSection *sec) {
    for (size_t i = 0; i < list->child_count; ++i) {
        const MdNode *item = list->children[i];
        const char *text = "";
        for (size_t j = 0; j < item->child_count; ++j) {
            const MdNode *child = item->children[j];
            if (child->type == MD_N_PARAGRAPH && !*text) text = md_strip(p->arena, md_markdown_inline(child));
        }
        md_vec_push(&sec->items, ((MdItem){text, node_line(item)}));
    }
}

static const char *pack_list_hint(MdArena *arena) {
    MdBuf buf = {0};
    md_buf_put(&buf, "tag native code with its language: ");
    for (size_t i = 0; MD_FIRST_PARTY[i]; ++i) md_buf_printf(&buf, "%s```%s", i ? ", " : "", MD_FIRST_PARTY[i]);
    char *text = md_buf_take(&buf, arena);
    md_buf_free(&buf);
    return text;
}

static void core_node(Parser *p, const MdNode *node, size_t start, size_t line) {
    MdCoreSection *sec = p->core;
    if (node->type == MD_N_FENCE) {
        const char *info = node->info ? node->info : "";
        const char *word = first_word(p->arena, info, NULL);
        const char *target = word ? md_native_tag(md_lowercase(p->arena, word)) : NULL;
        if (word && md_equal(word, "algodown")) {
            md_vec_push(&sec->code, ((MdCode){start + 2, node->content}));
        } else if (word && md_equal(word, MD_OLD_NAME)) {
            fail(p, md_coded_error(MD_DIAG_FENCE, MD_OLD_FENCE, line, MD_OLD_FENCE_HINT));
        } else if (word && md_equal(word, "weft")) {
            fail(p, md_coded_error(MD_DIAG_FENCE, "```weft is the old tag of code blocks", line, MD_OLD_FENCE_HINT));
        } else if (md_equal(sec->kind, "native") && target) {
            md_vec_push(&sec->native, ((MdNativeCode){target, start + 2, node->content}));
        } else if (md_equal(sec->kind, "native")) {
            const char *shown = md_strip(p->arena, info);
            fail(p, md_error(md_format(p->arena, "`%s` is not a target language", *shown ? shown : "an untagged block"),
                             line, pack_list_hint(p->arena)));
        } else {
            fail(p, md_coded_error(MD_DIAG_FENCE, md_format(p->arena, "code in a %s section goes in an ```algodown block", sec->kind), line,
                             "write ```algodown, or ```python notebook for notebook-only code"));
        }
    } else if (node->type == MD_N_TABLE) {
        Rows rows = {0};
        collect_rows(p->arena, node, &rows);
        MdTable table = {line, rows.count, md_alloc(p->arena, (rows.count + 1) * sizeof(MdRow))};
        if (rows.count) memcpy(table.rows, rows.items, rows.count * sizeof(MdRow));
        md_vec_free(&rows);
        md_vec_push(&sec->tables, table);
    } else if (node->type == MD_N_BULLET_LIST || node->type == MD_N_ORDERED_LIST) {
        list_items(p, node, sec);
    } else if (node->type == MD_N_PARAGRAPH) {
        md_vec_push(&sec->doc, md_strip(p->arena, md_markdown_inline(node)));
    }
}

static void heading_node(Parser *p, const MdNode *node, size_t start, size_t line) {
    size_t level = (size_t)node->level;
    const char *text = md_strip(p->arena, md_markdown_inline(node));
    const char *kind = NULL, *name = NULL, *core_kind = NULL, *header = NULL;
    bool section = section_heading(p->arena, text, &kind, &name);
    bool core = !section && core_heading(p->arena, text, &core_kind, &header);
    md_vec_push(&p->heading_lines, line);
    md_vec_push(&p->heading_levels, section || core ? 0 : level);
    if (section || core || (p->kind && level <= p->level)) close_section(p, start);
    if (core) {
        MdCoreSection *sec = md_alloc(p->arena, sizeof *sec);
        sec->kind = core_kind;
        sec->header = header;
        sec->line = line;
        sec->level = level;
        md_vec_push(&p->spec->core, sec);
        p->kind = "core";
        p->core = sec;
        p->level = level;
        p->broken = false;
    } else if (section) {
        const char *section_kind = kind;
        bool duplicate = false;
        if (md_equal(kind, "data") || md_equal(kind, "model")) {
            for (size_t i = 0; i < p->spec->other.count; ++i) {
                MdOtherSection *other = p->spec->other.items[i];
                if (md_equal(other->kind, kind) && md_equal(other->name, name)) duplicate = true;
            }
        }
        MdOtherSection *other = NULL;
        if (duplicate) {
            const char *title = md_equal(kind, "data") ? "Data" : "Model";
            const char *message = md_format(p->arena, "%s: %s is defined twice", title, name);
            MdError error = md_error(message, line, NULL);
            md_span(p->arena, p->lines, p->line_count, line, name, false, &error);
            fail(p, error);
            section_kind = "skip";
        } else {
            other = md_alloc(p->arena, sizeof *other);
            other->kind = kind;
            other->name = name;
            other->line = line;
            other->level = level;
            md_vec_push(&p->spec->other, other);
        }
        p->kind = section_kind;
        p->core = NULL;
        p->other = other;
        p->level = level;
        p->broken = false;
    }
    if (!p->chunk) {
        p->chunk = true;
        p->chunk_start = start;
    }
}

MD_NOINLINE static void lower_section(Parser *p, MdCoreSection *sec, size_t from, size_t to) {
    MdTry frame;
    MD_TRY(p->errors, frame) {
        md_english_lower_section(p->arena, p->errors, sec, p->lines + from, to - from, sec->line + 1);
        md_try_end(p->errors, &frame);
    } else {
        frame.error.code = MD_DIAG_ENGLISH;
        fail(p, frame.error);
    }
}

/* Core sections written as English steps (english.c) become code for the checker: parser.py's _lower_english. */
static void lower_english(Parser *p) {
    for (size_t s = 0; s < p->spec->core.count; ++s) {
        MdCoreSection *sec = p->spec->core.items[s];
        size_t end = p->line_count + 1;
        for (size_t h = 0; h < p->heading_lines.count; ++h)
            if (p->heading_lines.items[h] > sec->line && p->heading_levels.items[h] <= sec->level) {
                end = p->heading_lines.items[h];
                break;
            }
        /* lines[sec.line:end - 1] */
        size_t from = sec->line < p->line_count ? sec->line : p->line_count;
        size_t to = end - 1 < p->line_count ? end - 1 : p->line_count;
        if (to < from) to = from;
        lower_section(p, sec, from, to);
    }
}

static void spec_node(Parser *p, const MdNode *node) {
    size_t start = node->has_map ? node->map[0] : 0;
    size_t line = start + 1;
    if (node->type == MD_N_HEADING) {
        heading_node(p, node, start, line);
        return;
    }
    if (notebook_fence(p->arena, node)) {
        flush(p, start);
        const char *content = node->content ? node->content : "";
        size_t length = strlen(content);
        while (length && content[length - 1] == '\n') --length;
        md_vec_push(&p->spec->blocks, ((MdDocBlock){"code", md_strndup(p->arena, content, length), line}));
        p->chunk = node->has_map;
        p->chunk_start = node->map[1];
        return;
    }
    if (!p->chunk) {
        p->chunk = true;
        p->chunk_start = start;
    }
    if (!p->kind || md_equal(p->kind, "skip")) return;
    if (md_equal(p->kind, "core")) {
        core_node(p, node, start, line);
        return;
    }
    /* Data, model, API, webhook and environment sections: kept for the data pipeline. */
    MdOtherSection *other = p->other;
    if (other) {
        const MdNode **nodes = md_alloc(p->arena, (other->node_count + 1) * sizeof *nodes);
        if (other->node_count) memcpy(nodes, other->nodes, other->node_count * sizeof *nodes);
        nodes[other->node_count++] = node;
        other->nodes = nodes;
    }
}

#include "hierarchy.h"

MdSpec *md_parse_spec(MdArena *arena, const char *input, MdErrors *errors) {
    return md_parse_versioned(arena, input, errors, false);
}

MdSpec *md_parse_versioned(MdArena *arena, const char *input, MdErrors *errors, bool preview) {
    /* text.replace("\r\n", "\n").replace("\r", "\n") */
    char *text = md_strdup(arena, input), *out = text;
    for (const char *p = input; *p; ++p) {
        if (*p == '\r') {
            *out++ = '\n';
            if (p[1] == '\n') ++p;
        } else {
            *out++ = *p;
        }
    }
    *out = '\0';
    MdSpec *spec = md_alloc(arena, sizeof *spec);
    const char *body = strip_front_matter(arena, text, spec, errors);
    spec->lines = md_splitlines(arena, body, &spec->line_count);
    const char *project = md_map_get(&spec->meta, "project");
    if (!project || !valid_project(project)) {
        md_errors_add(errors, md_coded_error(MD_DIAG_PROJECT, "front matter needs `project: some_name` (lowercase, underscores)", 1,
                                       "start the file with:\n---\nproject: my_project\n---"));
        project = "project";
    }
    spec->project = project;
    front_matter_lines(arena, text, &spec->meta_lines);
    MdNode *root = md_markdown_parse(arena, body);
    Parser p = {0};
    p.arena = arena;
    p.errors = errors;
    p.spec = spec;
    p.lines = spec->lines;
    p.line_count = spec->line_count;
    const char *version = md_map_get(&spec->meta, "algodown");
    spec->hierarchical = preview || (version && md_equal(version, MD_SOURCE_HIERARCHICAL));
    if (spec->hierarchical) {
        hierarchy(&p, root);
        return spec;
    }
    bool output = false;
    for (size_t i = 0; i < root->child_count; ++i) {
        const MdNode *node = root->children[i];
        if (node->type == MD_N_HEADING && node->level <= 2)
            output = node->level == 2 && md_equal(md_lowercase(arena, md_strip(arena, md_markdown_inline(node))), "output");
        if (output && !spec->expected && node->type == MD_N_FENCE) {
            const char *tag = md_strip(arena, node->info ? node->info : "");
            if (!*tag || md_equal(tag, "text") || md_equal(tag, "output")) spec->expected = node->content ? node->content : "";
        }
        spec_node(&p, node);
    }
    close_section(&p, spec->line_count);
    lower_english(&p);
    md_vec_free(&p.heading_lines);
    md_vec_free(&p.heading_levels);
    return spec;
}
