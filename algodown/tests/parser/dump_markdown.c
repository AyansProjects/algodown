/* Prints algodown/core/markdown.c's block tree in dump_markdown.py's format. */
#include "../../core/markdown.h"

#include <stdio.h>
#include <string.h>

static const char *const NAMES[] = {"root", "heading", "paragraph", "inline", "fence", "code_block", "html_block",
                                    "hr", "blockquote", "bullet_list", "ordered_list", "list_item", "table", "thead",
                                    "tbody", "tr", "th", "td"};

static void json(const char *text) {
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

static void dump(const MdNode *node, int depth) {
    for (int i = 0; i < depth; ++i) fputs("  ", stdout);
    fputs(NAMES[node->type], stdout);
    if (node->type == MD_N_HEADING) printf(" h%d", node->level);
    if (node->has_map && node->type != MD_N_ROOT) printf(" %zu-%zu", node->map[0], node->map[1]);
    if (node->type == MD_N_FENCE) putchar(' '), json(node->info ? node->info : "");
    if (node->type == MD_N_INLINE || node->type == MD_N_FENCE || node->type == MD_N_CODE_BLOCK ||
        node->type == MD_N_HTML_BLOCK) {
        putchar(' '), json(node->content ? node->content : "");
    }
    if (node->type == MD_N_LIST_ITEM && node->info && *node->info) putchar(' '), json(node->info);
    putchar('\n');
    if (node->type != MD_N_INLINE) {
        for (size_t i = 0; i < node->child_count; ++i) dump(node->children[i], depth + 1);
    }
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    char *text = md_read_file(argv[1], NULL);
    if (!text) return 1;
    /* \r\n and \r to \n, as the compiler does */
    char *out = text;
    for (char *p = text; *p; ++p) {
        if (*p == '\r') {
            *out++ = '\n';
            if (p[1] == '\n') ++p;
        } else {
            *out++ = *p;
        }
    }
    *out = '\0';
    MdArena arena = {0};
    dump(md_markdown_parse(&arena, text), 0);
    md_arena_free(&arena);
    free(text);
    return 0;
}
