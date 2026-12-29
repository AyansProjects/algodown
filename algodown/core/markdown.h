/* Derived from markdown-it-py, Copyright (c) 2020 ExecutableBookProject, and markdown-it, Copyright (c) 2014
 * Vitaly Puzrin, Alex Kocharin. MIT License: see THIRD_PARTY_NOTICES.md at the repository root. */
/* CommonMark block structure with GFM tables: a C port of markdown-it's block rules (the "commonmark" preset with
 * "table" enabled), giving the same tree as markdown-it's SyntaxTreeNode. Inline markup is not parsed: an inline
 * node carries its raw source text, which is all the compiler reads. */
#ifndef ALGODOWN_MARKDOWN_H
#define ALGODOWN_MARKDOWN_H

#include "util.h"

typedef enum {
    MD_N_ROOT, MD_N_HEADING, MD_N_PARAGRAPH, MD_N_INLINE, MD_N_FENCE, MD_N_CODE_BLOCK, MD_N_HTML_BLOCK, MD_N_HR,
    MD_N_BLOCKQUOTE, MD_N_BULLET_LIST, MD_N_ORDERED_LIST, MD_N_LIST_ITEM,
    MD_N_TABLE, MD_N_THEAD, MD_N_TBODY, MD_N_TR, MD_N_TH, MD_N_TD
} MdNodeType;

typedef struct MdNode MdNode;
struct MdNode {
    MdNodeType type;
    int level;                 /* heading: 1 to 6 */
    bool row_mismatch; /* Markdown padded or truncated this table row. */
    bool has_map;
    size_t map[2];             /* 0-based source lines [first, past) */
    const char *info;          /* fence: the text after the opening marker; ordered list item: its number */
    const char *content;       /* inline, fence, code block, HTML block */
    char marker;               /* list: the bullet or delimiter */
    MdNode **children;
    size_t child_count;
};

/* Parses `text` (with "\n" line endings) into a tree allocated in `arena`. */
MdNode *md_markdown_parse(MdArena *arena, const char *text);

/* The trimmed content of the first inline node under `node` (parser.py's _inline), or "". */
const char *md_markdown_inline(const MdNode *node);

#endif
