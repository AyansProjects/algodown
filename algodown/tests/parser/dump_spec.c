/* Prints algodown/core/spec.c's reading of a spec in dump_spec.py's format. */
#include "../../core/spec.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void json(const char *text) {
    if (!text) {
        fputs("null", stdout);
        return;
    }
    putchar('"');
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p == '"') fputs("\\\"", stdout);
        else if (*p == '\\') fputs("\\\\", stdout);
        else if (*p == '\n') fputs("\\n", stdout);
        else if (*p == '\t') fputs("\\t", stdout);
        else if (*p == '\r') fputs("\\r", stdout);
        else if (*p == '\b') fputs("\\b", stdout);
        else if (*p == '\f') fputs("\\f", stdout);
        else if (*p < 0x20 || *p == 0x7f) printf("\\u%04x", *p);
        else putchar(*p);
    }
    putchar('"');
}

static void none_or_number(size_t value) {
    if (value) printf("%zu", value);
    else fputs("None", stdout);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    char *text = md_read_file(argv[1], NULL);
    if (!text) return 1;
    MdArena arena = {0};
    MdErrors errors = {0};
    errors.arena = &arena;
    MdTry frame;
    MdSpec *volatile spec = NULL;
    MD_TRY(&errors, frame) {
        spec = md_parse_spec(&arena, text, &errors);
        md_try_end(&errors, &frame);
    } else {
        printf("error %zu ", frame.error.line);
        none_or_number(frame.error.col_start);
        putchar(' ');
        none_or_number(frame.error.col_end);
        putchar(' ');
        json(frame.error.message);
        putchar(' ');
        json(frame.error.hint);
        putchar('\n');
        return 0;
    }
    fputs("project ", stdout), json(spec->project), putchar('\n');
    md_map_each(&spec->meta, entry) {
        fputs("meta ", stdout), json(entry->key), putchar(' '), json(entry->value), putchar('\n');
    }
    md_map_each(&spec->meta_lines, entry) {
        fputs("meta_line ", stdout), json(entry->key), printf(" %zu\n", (size_t)(uintptr_t)entry->value);
    }
    for (size_t i = 0; i < spec->core.count; ++i) {
        MdCoreSection *s = spec->core.items[i];
        printf("section %s ", s->kind), json(s->header), printf(" %zu %zu", s->line, s->level);
        if (s->english) {
            fputs(" english\n", stdout);
            continue;
        }
        putchar('\n');
        for (size_t k = 0; k < s->code.count; ++k) printf(" code %zu ", s->code.items[k].line), json(s->code.items[k].source), putchar('\n');
        for (size_t k = 0; k < s->items.count; ++k) printf(" item %zu ", s->items.items[k].line), json(s->items.items[k].text), putchar('\n');
        for (size_t k = 0; k < s->tables.count; ++k) {
            MdTable *t = &s->tables.items[k];
            printf(" table %zu\n", t->line);
            for (size_t r = 0; r < t->row_count; ++r) {
                fputs("  row", stdout);
                for (size_t c = 0; c < t->rows[r].count; ++c) putchar(' '), json(t->rows[r].cells[c]);
                putchar('\n');
            }
        }
        for (size_t k = 0; k < s->doc.count; ++k) fputs(" doc ", stdout), json(s->doc.items[k]), putchar('\n');
        for (size_t k = 0; k < s->native.count; ++k) {
            printf(" native %s %zu ", s->native.items[k].target, s->native.items[k].line);
            json(s->native.items[k].source), putchar('\n');
        }
    }
    for (size_t i = 0; i < spec->blocks.count; ++i) {
        MdDocBlock *b = &spec->blocks.items[i];
        printf("block %s ", b->kind), json(b->payload);
        if (b->line) printf(" %zu\n", b->line);
        else fputs(" -\n", stdout);
    }
    md_arena_free(&arena);
    free(text);
    return 0;
}
