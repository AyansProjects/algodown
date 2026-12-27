/* The Markdown reader (markdown.c): parse, then visit every node as the spec reader does. */
#include "harness.h"
#include "../../../core/markdown.h"

static size_t visit(const MdNode *node) {
    size_t total = strlen(md_markdown_inline(node));
    if (node->content) total += strlen(node->content);
    if (node->info) total += strlen(node->info);
    for (size_t i = 0; i < node->child_count; ++i) total += visit(node->children[i]);
    return total;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char *text = fuzz_text(data, size);
    if (!text) return 0;
    MdArena arena = {0};
    MdNode *root = md_markdown_parse(&arena, text);
    if (root) (void)visit(root);
    md_arena_free(&arena);
    free(text);
    return 0;
}
