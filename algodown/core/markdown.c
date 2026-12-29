/* Derived from markdown-it-py, Copyright (c) 2020 ExecutableBookProject, and markdown-it, Copyright (c) 2014
 * Vitaly Puzrin, Alex Kocharin. MIT License: see THIRD_PARTY_NOTICES.md at the repository root. */
/* A port of markdown-it-py 4.x's block parser (rules_block/), keeping its names and structure so the two can be
 * compared rule by rule. Positions are byte offsets: every span the rules measure is ASCII. */
#include "markdown.h"

#include <stdlib.h>
#include <string.h>

typedef enum { PARENT_ROOT, PARENT_PARAGRAPH, PARENT_LIST, PARENT_BLOCKQUOTE, PARENT_TABLE } ParentType;

typedef struct {
    MdNodeType type;
    int nesting;               /* 1 open, -1 close, 0 leaf */
    int level;
    bool has_map;
    long map[2];
    const char *info, *content;
    char marker;
    int heading;
    bool row_mismatch;
} Token;

typedef struct {
    MdArena *arena;
    const char *src;
    long length;
    long *bMarks, *eMarks, *tShift, *sCount, *bsCount;
    long blkIndent, line, lineMax, listIndent, level;
    bool tight;
    ParentType parentType;
    MD_VEC(Token) tokens;
} State;

typedef bool (*Rule)(State *, long, long, bool);

static int char_at(const State *state, long pos) {
    return pos >= 0 && pos < state->length ? (unsigned char)state->src[pos] : -1;
}

static bool str_space(int ch) {
    return ch == ' ' || ch == '\t';
}

static Token *push(State *state, MdNodeType type, int nesting) {
    Token token = {0};
    token.type = type;
    token.nesting = nesting;
    if (nesting < 0) --state->level;
    token.level = (int)state->level;
    if (nesting > 0) ++state->level;
    md_vec_push(&state->tokens, token);
    return &md_vec_last(&state->tokens);
}

static void set_map(Token *token, long first, long past) {
    token->has_map = true;
    token->map[0] = first;
    token->map[1] = past;
}

static bool is_empty(const State *state, long line) {
    return state->bMarks[line] + state->tShift[line] >= state->eMarks[line];
}

static long skip_empty_lines(const State *state, long from) {
    for (; from < state->lineMax; ++from) {
        if (state->bMarks[from] + state->tShift[from] < state->eMarks[from]) break;
    }
    return from;
}

static long skip_spaces(const State *state, long pos) {
    while (str_space(char_at(state, pos))) ++pos;
    return pos;
}

static long skip_spaces_back(const State *state, long pos, long minimum) {
    if (pos <= minimum) return pos;
    while (pos > minimum) {
        if (!str_space(char_at(state, --pos))) return pos + 1;
    }
    return pos;
}

static long skip_chars(const State *state, long pos, int ch) {
    while (char_at(state, pos) == ch) ++pos;
    return pos;
}

static long skip_chars_back(const State *state, long pos, int ch, long minimum) {
    if (pos <= minimum) return pos;
    while (pos > minimum) {
        if (char_at(state, --pos) != ch) return pos + 1;
    }
    return pos;
}

static bool is_code_block(const State *state, long line) {
    return state->sCount[line] - state->blkIndent >= 4;
}

static char *get_lines(const State *state, long begin, long end, long indent, bool keepLastLF) {
    MdBuf buf = {0};
    md_buf_reserve(&buf, 0);
    for (long line = begin; line < end; ++line) {
        long lineIndent = 0, lineStart = state->bMarks[line], first = lineStart;
        long last = line + 1 < end || keepLastLF ? state->eMarks[line] + 1 : state->eMarks[line];
        if (last > state->length) last = state->length;
        while (first < last && lineIndent < indent) {
            int ch = char_at(state, first);
            if (str_space(ch)) {
                if (ch == '\t') lineIndent += 4 - (lineIndent + state->bsCount[line]) % 4;
                else ++lineIndent;
            } else if (first - lineStart < state->tShift[line]) {
                ++lineIndent;
            } else {
                break;
            }
            ++first;
        }
        for (long i = indent; i < lineIndent; ++i) md_buf_putc(&buf, ' ');
        if (last > first) md_buf_putn(&buf, state->src + first, (size_t)(last - first));
    }
    char *text = md_buf_take(&buf, state->arena);
    md_buf_free(&buf);
    return text;
}

/* mdTrim: strip the CommonMark whitespace set (ASCII and Unicode spaces) from both ends. */
static size_t trim_char(const char *text, size_t length, bool back) {
    static const unsigned long spaces[] = {0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x20, 0xA0, 0x1680, 0x2000, 0x2001,
                                           0x2002, 0x2003, 0x2004, 0x2005, 0x2006, 0x2007, 0x2008, 0x2009,
                                           0x200A, 0x202F, 0x205F, 0x3000};
    if (!length) return 0;
    size_t start = 0, size = 1;
    if (back) {
        start = length - 1;
        while (start > 0 && ((unsigned char)text[start] & 0xC0) == 0x80) --start;
        size = length - start;
    } else {
        unsigned char lead = (unsigned char)text[0];
        size = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        if (size > length) size = length;
    }
    const unsigned char *p = (const unsigned char *)text + start;
    unsigned long code = p[0];
    if (size == 2) code = ((code & 0x1F) << 6) | (p[1] & 0x3F);
    else if (size == 3) code = ((code & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    else if (size == 4) return 0;
    for (size_t i = 0; i < sizeof spaces / sizeof *spaces; ++i) {
        if (spaces[i] == code) return size;
    }
    return 0;
}

static char *md_trim_n(MdArena *arena, const char *text, size_t length) {
    size_t cut;
    while ((cut = trim_char(text, length, false)) > 0) text += cut, length -= cut;
    while ((cut = trim_char(text, length, true)) > 0) length -= cut;
    return md_strndup(arena, text, length);
}

static char *md_trim(MdArena *arena, const char *text) {
    return md_trim_n(arena, text, strlen(text));
}

static char *slice(const State *state, long from, long to) {
    if (to < from) to = from;
    return md_strndup(state->arena, state->src + from, (size_t)(to - from));
}

static bool rule_table(State *, long, long, bool);
static bool rule_code(State *, long, long, bool);
static bool rule_fence(State *, long, long, bool);
static bool rule_blockquote(State *, long, long, bool);
static bool rule_hr(State *, long, long, bool);
static bool rule_list(State *, long, long, bool);
static bool rule_reference(State *, long, long, bool);
static bool rule_html_block(State *, long, long, bool);
static bool rule_heading(State *, long, long, bool);
static bool rule_lheading(State *, long, long, bool);
static bool rule_paragraph(State *, long, long, bool);

static const Rule ALL_RULES[] = {rule_table, rule_code, rule_fence, rule_blockquote, rule_hr, rule_list,
                                 rule_reference, rule_html_block, rule_heading, rule_lheading, rule_paragraph,
                                 NULL};
/* The rules that may end a paragraph, a blockquote or a list (markdown-it's `alt` lists). */
static const Rule PARAGRAPH_TERMINATORS[] = {rule_table, rule_fence, rule_blockquote, rule_hr, rule_list,
                                             rule_html_block, rule_heading, NULL};
static const Rule BLOCKQUOTE_TERMINATORS[] = {rule_fence, rule_blockquote, rule_hr, rule_list, rule_html_block,
                                              rule_heading, NULL};
static const Rule LIST_TERMINATORS[] = {rule_fence, rule_blockquote, rule_hr, NULL};

static bool terminates(State *state, const Rule *rules, long line, long endLine) {
    for (; *rules; ++rules) {
        if ((*rules)(state, line, endLine, true)) return true;
    }
    return false;
}

static void tokenize(State *state, long startLine, long endLine) {
    long line = startLine;
    bool hasEmptyLines = false;
    while (line < endLine) {
        state->line = line = skip_empty_lines(state, line);
        if (line >= endLine) break;
        if (state->sCount[line] < state->blkIndent) break;
        if (state->level >= 20) {
            state->line = endLine;
            break;
        }
        for (const Rule *rule = ALL_RULES; *rule; ++rule) {
            if ((*rule)(state, line, endLine, false)) break;
        }
        state->tight = !hasEmptyLines;
        line = state->line;
        if (line - 1 < endLine && is_empty(state, line - 1)) hasEmptyLines = true;
        if (line < endLine && is_empty(state, line)) {
            hasEmptyLines = true;
            ++line;
            state->line = line;
        }
    }
}

/* ------------------------------------------------------------------------------------------------ table */

static char *get_line(State *state, long line) {
    return slice(state, state->bMarks[line] + state->tShift[line], state->eMarks[line]);
}

typedef MD_VEC(char *) Cells;

static void escaped_split(MdArena *arena, const char *text, Cells *result) {
    MdBuf current = {0};
    size_t pos = 0, lastPos = 0, max = strlen(text);
    bool isEscaped = false;
    for (; pos < max; ++pos) {
        char ch = text[pos];
        if (ch == '|') {
            if (!isEscaped) {
                md_buf_putn(&current, text + lastPos, pos - lastPos);
                md_vec_push(result, md_buf_take(&current, arena));
                md_buf_clear(&current);
                lastPos = pos + 1;
            } else {
                md_buf_putn(&current, text + lastPos, pos - 1 - lastPos);
                lastPos = pos;
            }
        }
        isEscaped = ch == '\\';
    }
    md_buf_putn(&current, text + lastPos, max - lastPos);
    md_vec_push(result, md_buf_take(&current, arena));
    md_buf_free(&current);
}

static void drop_enclosing_empty(Cells *columns) {
    if (columns->count && !columns->items[0][0]) {
        memmove(columns->items, columns->items + 1, (columns->count - 1) * sizeof *columns->items);
        --columns->count;
    }
    if (columns->count && !columns->items[columns->count - 1][0]) --columns->count;
}

static bool header_cell(const char *t) {
    /* ^:?-+:?$ */
    if (*t == ':') ++t;
    if (*t != '-') return false;
    while (*t == '-') ++t;
    if (*t == ':') ++t;
    return !*t;
}

static bool rule_table(State *state, long startLine, long endLine, bool silent) {
    if (startLine + 2 > endLine) return false;
    long nextLine = startLine + 1;
    if (state->sCount[nextLine] < state->blkIndent) return false;
    if (is_code_block(state, nextLine)) return false;
    long pos = state->bMarks[nextLine] + state->tShift[nextLine];
    if (pos >= state->eMarks[nextLine]) return false;
    int first_ch = char_at(state, pos++);
    if (first_ch != '|' && first_ch != '-' && first_ch != ':') return false;
    if (pos >= state->eMarks[nextLine]) return false;
    int second_ch = char_at(state, pos++);
    if (second_ch != '|' && second_ch != '-' && second_ch != ':' && !str_space(second_ch)) return false;
    if (first_ch == '-' && str_space(second_ch)) return false;
    for (; pos < state->eMarks[nextLine]; ++pos) {
        int ch = char_at(state, pos);
        if (ch != '|' && ch != '-' && ch != ':' && !str_space(ch)) return false;
    }
    char *lineText = get_line(state, startLine + 1);
    size_t alignCount = 0;
    {
        /* lineText.split("|") */
        size_t pieces = 1;
        for (const char *p = lineText; *p; ++p) pieces += *p == '|';
        const char *start = lineText;
        for (size_t i = 0; i < pieces; ++i) {
            const char *end = strchr(start, '|');
            if (!end) end = start + strlen(start);
            char *t = md_trim_n(state->arena, start, (size_t)(end - start));
            if (!*t) {
                if (i == 0 || i == pieces - 1) {
                    start = *end ? end + 1 : end;
                    continue;
                }
                return false;
            }
            if (!header_cell(t)) return false;
            ++alignCount;
            start = *end ? end + 1 : end;
        }
    }
    lineText = md_trim(state->arena, get_line(state, startLine));
    if (!strchr(lineText, '|')) return false;
    if (is_code_block(state, startLine)) return false;
    Cells columns = {0};
    escaped_split(state->arena, lineText, &columns);
    drop_enclosing_empty(&columns);
    size_t columnCount = columns.count;
    if (columnCount == 0 || columnCount != alignCount) {
        md_vec_free(&columns);
        return false;
    }
    if (silent) {
        md_vec_free(&columns);
        return true;
    }
    ParentType oldParentType = state->parentType;
    state->parentType = PARENT_TABLE;
    size_t table_open = state->tokens.count;
    set_map(push(state, MD_N_TABLE, 1), startLine, 0);
    set_map(push(state, MD_N_THEAD, 1), startLine, startLine + 1);
    set_map(push(state, MD_N_TR, 1), startLine, startLine + 1);
    for (size_t i = 0; i < columns.count; ++i) {
        push(state, MD_N_TH, 1);
        Token *token = push(state, MD_N_INLINE, 0);
        set_map(token, startLine, startLine + 1);
        token->content = md_trim(state->arena, columns.items[i]);
        push(state, MD_N_TH, -1);
    }
    push(state, MD_N_TR, -1);
    push(state, MD_N_THEAD, -1);
    long autocompleted = 0;
    size_t tbody_open = SIZE_MAX;
    for (nextLine = startLine + 2; nextLine < endLine; ++nextLine) {
        if (state->sCount[nextLine] < state->blkIndent) break;
        if (terminates(state, BLOCKQUOTE_TERMINATORS, nextLine, endLine)) break;
        lineText = md_trim(state->arena, get_line(state, nextLine));
        if (!*lineText) break;
        if (is_code_block(state, nextLine)) break;
        columns.count = 0;
        escaped_split(state->arena, lineText, &columns);
        drop_enclosing_empty(&columns);
        autocompleted += (long)columnCount - (long)columns.count;
        if (autocompleted > 0x10000) break;
        if (nextLine == startLine + 2) {
            tbody_open = state->tokens.count;
            set_map(push(state, MD_N_TBODY, 1), startLine + 2, 0);
        }
        Token *row = push(state, MD_N_TR, 1);
        set_map(row, nextLine, nextLine + 1);
        row->row_mismatch = columns.count != columnCount;
        for (size_t i = 0; i < columnCount; ++i) {
            push(state, MD_N_TD, 1);
            Token *token = push(state, MD_N_INLINE, 0);
            set_map(token, nextLine, nextLine + 1);
            token->content = i < columns.count && columns.items[i][0] ? md_trim(state->arena, columns.items[i]) : "";
            push(state, MD_N_TD, -1);
        }
        push(state, MD_N_TR, -1);
    }
    md_vec_free(&columns);
    if (tbody_open != SIZE_MAX) {
        push(state, MD_N_TBODY, -1);
        state->tokens.items[tbody_open].map[1] = nextLine;
    }
    push(state, MD_N_TABLE, -1);
    state->tokens.items[table_open].map[1] = nextLine;
    state->parentType = oldParentType;
    state->line = nextLine;
    return true;
}

/* ------------------------------------------------------------------------------------------------ code, fence */

static bool rule_code(State *state, long startLine, long endLine, bool silent) {
    (void)silent;
    if (!is_code_block(state, startLine)) return false;
    long last = startLine + 1, nextLine = startLine + 1;
    while (nextLine < endLine) {
        if (is_empty(state, nextLine)) {
            ++nextLine;
            continue;
        }
        if (is_code_block(state, nextLine)) {
            ++nextLine;
            last = nextLine;
            continue;
        }
        break;
    }
    state->line = last;
    Token *token = push(state, MD_N_CODE_BLOCK, 0);
    MdBuf buf = {0};
    md_buf_put(&buf, get_lines(state, startLine, last, 4 + state->blkIndent, false));
    md_buf_putc(&buf, '\n');
    token->content = md_buf_take(&buf, state->arena);
    md_buf_free(&buf);
    set_map(token, startLine, state->line);
    return true;
}

static bool rule_fence(State *state, long startLine, long endLine, bool silent) {
    bool haveEndMarker = false;
    long pos = state->bMarks[startLine] + state->tShift[startLine];
    long maximum = state->eMarks[startLine];
    if (is_code_block(state, startLine)) return false;
    if (pos + 3 > maximum) return false;
    int marker = char_at(state, pos);
    if (marker != '~' && marker != '`') return false;
    long mem = pos;
    pos = skip_chars(state, pos, marker);
    long length = pos - mem;
    if (length < 3) return false;
    char *params = slice(state, pos, maximum);
    if (marker == '`' && strchr(params, '`')) return false;
    if (silent) return true;
    long nextLine = startLine;
    for (;;) {
        ++nextLine;
        if (nextLine >= endLine) break;
        pos = mem = state->bMarks[nextLine] + state->tShift[nextLine];
        maximum = state->eMarks[nextLine];
        if (pos < maximum && state->sCount[nextLine] < state->blkIndent) break;
        int ch = char_at(state, pos);
        if (ch < 0) break;
        if (ch != marker) continue;
        if (is_code_block(state, nextLine)) continue;
        pos = skip_chars(state, pos, marker);
        if (pos - mem < length) continue;
        pos = skip_spaces(state, pos);
        if (pos < maximum) continue;
        haveEndMarker = true;
        break;
    }
    long indent = state->sCount[startLine];
    state->line = nextLine + (haveEndMarker ? 1 : 0);
    Token *token = push(state, MD_N_FENCE, 0);
    token->info = params;
    token->content = get_lines(state, startLine + 1, nextLine, indent, true);
    set_map(token, startLine, state->line);
    return true;
}

/* ------------------------------------------------------------------------------------------------ blockquote */

typedef struct {
    long bMark, tShift, sCount, bsCount;
} SavedLine;

static bool rule_blockquote(State *state, long startLine, long endLine, bool silent) {
    long oldLineMax = state->lineMax;
    long pos = state->bMarks[startLine] + state->tShift[startLine];
    long max = state->eMarks[startLine];
    if (is_code_block(state, startLine)) return false;
    if (char_at(state, pos) != '>') return false;
    ++pos;
    if (silent) return true;
    MD_VEC(SavedLine) saved = {0};
    long initial, offset;
    bool adjustTab = false, spaceAfterMarker, lastLineEmpty;
    long nextLine = startLine;
    ParentType oldParentType = state->parentType;
    state->parentType = PARENT_BLOCKQUOTE;
    for (;;) {
        /* The first line, and each later line that starts with '>'. */
        initial = offset = state->sCount[nextLine] + 1;
        int next_char = char_at(state, pos);
        if (next_char == ' ') {
            ++pos, ++initial, ++offset;
            adjustTab = false;
            spaceAfterMarker = true;
        } else if (next_char == '\t') {
            spaceAfterMarker = true;
            if ((state->bsCount[nextLine] + offset) % 4 == 3) {
                ++pos, ++initial, ++offset;
                adjustTab = false;
            } else {
                adjustTab = true;
            }
        } else {
            spaceAfterMarker = false;
        }
        SavedLine old = {state->bMarks[nextLine], state->tShift[nextLine], state->sCount[nextLine],
                         state->bsCount[nextLine]};
        md_vec_push(&saved, old);
        state->bMarks[nextLine] = pos;
        while (pos < max) {
            int ch = char_at(state, pos);
            if (!str_space(ch)) break;
            if (ch == '\t') offset += 4 - (offset + state->bsCount[nextLine] + (adjustTab ? 1 : 0)) % 4;
            else ++offset;
            ++pos;
        }
        lastLineEmpty = pos >= max;
        state->bsCount[nextLine] = state->sCount[nextLine] + 1 + (spaceAfterMarker ? 1 : 0);
        state->sCount[nextLine] = offset - initial;
        state->tShift[nextLine] = pos - state->bMarks[nextLine];
        ++nextLine;
        /* Find the next line that continues the quote with a marker, handling lazy lines on the way. */
        bool more = false;
        while (nextLine < endLine) {
            bool isOutdented = state->sCount[nextLine] < state->blkIndent;
            pos = state->bMarks[nextLine] + state->tShift[nextLine];
            max = state->eMarks[nextLine];
            if (pos >= max) break;
            bool evaluatesTrue = char_at(state, pos) == '>' && !isOutdented;
            ++pos;
            if (evaluatesTrue) {
                more = true;
                break;
            }
            if (lastLineEmpty) break;
            if (terminates(state, BLOCKQUOTE_TERMINATORS, nextLine, endLine)) {
                state->lineMax = nextLine;
                if (state->blkIndent != 0) {
                    SavedLine keep = {state->bMarks[nextLine], state->tShift[nextLine], state->sCount[nextLine],
                                      state->bsCount[nextLine]};
                    md_vec_push(&saved, keep);
                    state->sCount[nextLine] -= state->blkIndent;
                }
                break;
            }
            SavedLine lazy = {state->bMarks[nextLine], state->tShift[nextLine], state->sCount[nextLine],
                              state->bsCount[nextLine]};
            md_vec_push(&saved, lazy);
            state->sCount[nextLine] = -1;
            ++nextLine;
        }
        if (!more) break;
    }
    long oldIndent = state->blkIndent;
    state->blkIndent = 0;
    size_t open = state->tokens.count;
    set_map(push(state, MD_N_BLOCKQUOTE, 1), startLine, 0);
    tokenize(state, startLine, nextLine);
    push(state, MD_N_BLOCKQUOTE, -1);
    state->lineMax = oldLineMax;
    state->parentType = oldParentType;
    state->tokens.items[open].map[1] = state->line;
    for (size_t i = 0; i < saved.count; ++i) {
        long line = startLine + (long)i;
        state->bMarks[line] = saved.items[i].bMark;
        state->tShift[line] = saved.items[i].tShift;
        state->sCount[line] = saved.items[i].sCount;
        state->bsCount[line] = saved.items[i].bsCount;
    }
    md_vec_free(&saved);
    state->blkIndent = oldIndent;
    return true;
}

/* ------------------------------------------------------------------------------------------------ hr, list */

static bool rule_hr(State *state, long startLine, long endLine, bool silent) {
    (void)endLine;
    long pos = state->bMarks[startLine] + state->tShift[startLine];
    long maximum = state->eMarks[startLine];
    if (is_code_block(state, startLine)) return false;
    int marker = char_at(state, pos);
    if (marker < 0) return false;
    ++pos;
    if (marker != '*' && marker != '-' && marker != '_') return false;
    int count = 1;
    while (pos < maximum) {
        int ch = char_at(state, pos++);
        if (ch != marker && !str_space(ch)) return false;
        if (ch == marker) ++count;
    }
    if (count < 3) return false;
    if (silent) return true;
    state->line = startLine + 1;
    set_map(push(state, MD_N_HR, 0), startLine, state->line);
    return true;
}

static long skip_bullet_marker(const State *state, long startLine) {
    long pos = state->bMarks[startLine] + state->tShift[startLine];
    long maximum = state->eMarks[startLine];
    int marker = char_at(state, pos);
    if (marker < 0) return -1;
    ++pos;
    if (marker != '*' && marker != '-' && marker != '+') return -1;
    if (pos < maximum && !str_space(char_at(state, pos))) return -1;
    return pos;
}

static long skip_ordered_marker(const State *state, long startLine) {
    long start = state->bMarks[startLine] + state->tShift[startLine], pos = start;
    long maximum = state->eMarks[startLine];
    if (pos + 1 >= maximum) return -1;
    int ch = char_at(state, pos++);
    if (ch < '0' || ch > '9') return -1;
    for (;;) {
        if (pos >= maximum) return -1;
        ch = char_at(state, pos++);
        if (ch >= '0' && ch <= '9') {
            if (pos - start >= 10) return -1;
            continue;
        }
        if (ch == ')' || ch == '.') break;
        return -1;
    }
    if (pos < maximum && !str_space(char_at(state, pos))) return -1;
    return pos;
}

static bool rule_list(State *state, long startLine, long endLine, bool silent) {
    bool isTerminatingParagraph = false, isOrdered;
    if (is_code_block(state, startLine)) return false;
    if (state->listIndent >= 0 && state->sCount[startLine] - state->listIndent >= 4 &&
        state->sCount[startLine] < state->blkIndent) {
        return false;
    }
    if (silent && state->parentType == PARENT_PARAGRAPH && state->sCount[startLine] >= state->blkIndent) {
        isTerminatingParagraph = true;
    }
    long start = 0, markerValue = 0;
    long posAfterMarker = skip_ordered_marker(state, startLine);
    if (posAfterMarker >= 0) {
        isOrdered = true;
        start = state->bMarks[startLine] + state->tShift[startLine];
        markerValue = strtol(state->src + start, NULL, 10);
        if (isTerminatingParagraph && markerValue != 1) return false;
    } else {
        posAfterMarker = skip_bullet_marker(state, startLine);
        if (posAfterMarker < 0) return false;
        isOrdered = false;
    }
    if (isTerminatingParagraph && skip_spaces(state, posAfterMarker) >= state->eMarks[startLine]) return false;
    char markerChar = (char)char_at(state, posAfterMarker - 1);
    if (silent) return true;
    size_t listTokIdx = state->tokens.count;
    Token *list = push(state, isOrdered ? MD_N_ORDERED_LIST : MD_N_BULLET_LIST, 1);
    set_map(list, startLine, 0);
    list->marker = markerChar;
    long nextLine = startLine;
    bool prevEmptyEnd = false, tight = true;
    ParentType oldParentType = state->parentType;
    state->parentType = PARENT_LIST;
    while (nextLine < endLine) {
        long pos = posAfterMarker;
        long maximum = state->eMarks[nextLine];
        long initial = state->sCount[nextLine] + posAfterMarker - (state->bMarks[startLine] + state->tShift[startLine]);
        long offset = initial;
        while (pos < maximum) {
            int ch = char_at(state, pos);
            if (ch == '\t') offset += 4 - (offset + state->bsCount[nextLine]) % 4;
            else if (ch == ' ') ++offset;
            else break;
            ++pos;
        }
        long contentStart = pos;
        long indentAfterMarker = contentStart >= maximum ? 1 : offset - initial;
        if (indentAfterMarker > 4) indentAfterMarker = 1;
        long indent = initial + indentAfterMarker;
        size_t item = state->tokens.count;
        Token *token = push(state, MD_N_LIST_ITEM, 1);
        token->marker = markerChar;
        set_map(token, startLine, 0);
        if (isOrdered) token->info = slice(state, start, posAfterMarker - 1);
        bool oldTight = state->tight;
        long oldTShift = state->tShift[startLine], oldSCount = state->sCount[startLine];
        long oldListIndent = state->listIndent;
        state->listIndent = state->blkIndent;
        state->blkIndent = indent;
        state->tight = true;
        state->tShift[startLine] = contentStart - state->bMarks[startLine];
        state->sCount[startLine] = offset;
        if (contentStart >= maximum && is_empty(state, startLine + 1)) {
            state->line = state->line + 2 < endLine ? state->line + 2 : endLine;
        } else {
            tokenize(state, startLine, endLine);
        }
        if (!state->tight || prevEmptyEnd) tight = false;
        prevEmptyEnd = state->line - startLine > 1 && is_empty(state, state->line - 1);
        state->blkIndent = state->listIndent;
        state->listIndent = oldListIndent;
        state->tShift[startLine] = oldTShift;
        state->sCount[startLine] = oldSCount;
        state->tight = oldTight;
        push(state, MD_N_LIST_ITEM, -1)->marker = markerChar;
        nextLine = startLine = state->line;
        state->tokens.items[item].map[1] = nextLine;
        if (nextLine >= endLine) break;
        if (state->sCount[nextLine] < state->blkIndent) break;
        if (is_code_block(state, startLine)) break;
        if (terminates(state, LIST_TERMINATORS, nextLine, endLine)) break;
        if (isOrdered) {
            posAfterMarker = skip_ordered_marker(state, nextLine);
            if (posAfterMarker < 0) break;
            start = state->bMarks[nextLine] + state->tShift[nextLine];
        } else {
            posAfterMarker = skip_bullet_marker(state, nextLine);
            if (posAfterMarker < 0) break;
        }
        if (markerChar != (char)char_at(state, posAfterMarker - 1)) break;
    }
    (void)tight;
    push(state, isOrdered ? MD_N_ORDERED_LIST : MD_N_BULLET_LIST, -1)->marker = markerChar;
    state->tokens.items[listTokIdx].map[1] = nextLine;
    state->line = nextLine;
    state->parentType = oldParentType;
    return true;
}

/* ------------------------------------------------------------------------------------------------ reference */

/* Link reference definitions produce no node. No spec uses them, so this recognizes the one-line form
 * `[label]: destination "title"` only. */
static bool rule_reference(State *state, long startLine, long endLine, bool silent) {
    (void)endLine;
    long pos = state->bMarks[startLine] + state->tShift[startLine];
    long maximum = state->eMarks[startLine];
    if (is_code_block(state, startLine)) return false;
    if (char_at(state, pos) != '[') return false;
    long label = pos + 1, p = label;
    while (p < maximum && char_at(state, p) != ']') {
        if (char_at(state, p) == '[') return false;
        if (char_at(state, p) == '\\') ++p;
        ++p;
    }
    if (p >= maximum || p == label || char_at(state, p + 1) != ':') return false;
    p = skip_spaces(state, p + 2);
    if (p >= maximum) return false;
    if (char_at(state, p) == '<') {
        while (p < maximum && char_at(state, p) != '>') ++p;
        if (p >= maximum) return false;
        ++p;
    } else {
        while (p < maximum && !str_space(char_at(state, p))) ++p;
    }
    p = skip_spaces(state, p);
    if (p < maximum) {
        int open = char_at(state, p), close = open == '(' ? ')' : open;
        if (open != '"' && open != '\'' && open != '(') return false;
        ++p;
        while (p < maximum && char_at(state, p) != close) ++p;
        if (p >= maximum) return false;
        p = skip_spaces(state, p + 1);
        if (p < maximum) return false;
    }
    if (silent) return true;
    state->line = startLine + 1;
    return true;
}

/* ------------------------------------------------------------------------------------------------ html */

static const char *const BLOCK_NAMES[] = {
    "address", "article", "aside", "base", "basefont", "blockquote", "body", "caption", "center", "col",
    "colgroup", "dd", "details", "dialog", "dir", "div", "dl", "dt", "fieldset", "figcaption", "figure", "footer",
    "form", "frame", "frameset", "h1", "h2", "h3", "h4", "h5", "h6", "head", "header", "hr", "html", "iframe",
    "legend", "li", "link", "main", "menu", "menuitem", "nav", "noframes", "ol", "optgroup", "option", "p",
    "param", "search", "section", "summary", "table", "tbody", "td", "tfoot", "th", "thead", "title", "tr",
    "track", "ul", NULL};

static bool regex_space(char ch) {
    return md_space(ch) || ch == '\x1c' || ch == '\x1d' || ch == '\x1e' || ch == '\x1f';
}

/* `name` at `text` (case-insensitive) followed by what the lookahead allows. */
static bool tag_name(const char *text, const char *name, bool slash_close) {
    size_t length = strlen(name);
    for (size_t i = 0; i < length; ++i) {
        if (md_lower(text[i]) != name[i]) return false;
    }
    char next = text[length];
    if (!next || regex_space(next) || next == '>') return true;
    return slash_close && next == '/' && text[length + 1] == '>';
}

static bool contains_ci(const char *text, const char *needle) {
    size_t size = strlen(needle);
    for (; *text; ++text) {
        size_t i = 0;
        while (i < size && md_lower(text[i]) == needle[i]) ++i;
        if (i == size) return true;
    }
    return false;
}

static bool attr_name_start(char ch) {
    return md_alpha(ch) || ch == '_' || ch == ':';
}

static bool attr_name_part(char ch) {
    return md_alpha(ch) || md_digit(ch) || ch == ':' || ch == '.' || ch == '_' || ch == '-';
}

/* ^(?:open_tag|close_tag)\s*$ from markdown-it's html_re. */
static bool open_close_tag_line(const char *t) {
    if (*t++ != '<') return false;
    if (*t == '/') {
        ++t;
        if (!md_alpha(*t)) return false;
        while (md_alpha(*t) || md_digit(*t) || *t == '-') ++t;
        while (regex_space(*t)) ++t;
        if (*t++ != '>') return false;
    } else {
        if (!md_alpha(*t)) return false;
        while (md_alpha(*t) || md_digit(*t) || *t == '-') ++t;
        for (;;) {
            const char *save = t;
            if (!regex_space(*t)) break;
            while (regex_space(*t)) ++t;
            if (!attr_name_start(*t)) {
                t = save;
                break;
            }
            while (attr_name_part(*t)) ++t;
            const char *after_name = t;
            while (regex_space(*t)) ++t;
            if (*t != '=') {
                t = after_name;
                continue;
            }
            ++t;
            while (regex_space(*t)) ++t;
            if (*t == '"' || *t == '\'') {
                char quote = *t++;
                while (*t && *t != quote) ++t;
                if (!*t) {
                    t = after_name;
                    continue;
                }
                ++t;
            } else {
                const char *value = t;
                while (*t && !strchr("\"'=<>`", *t) && (unsigned char)*t > 0x20) ++t;
                if (t == value) {
                    t = after_name;
                    continue;
                }
            }
        }
        while (regex_space(*t)) ++t;
        if (*t == '/') ++t;
        if (*t++ != '>') return false;
    }
    while (regex_space(*t)) ++t;
    return !*t;
}

/* Which of markdown-it's seven HTML block kinds starts this line (1 to 7), or 0. */
static int html_kind(const char *text) {
    if (text[0] != '<') return 0;
    static const char *const raw[] = {"script", "pre", "style", "textarea", NULL};
    for (const char *const *name = raw; *name; ++name) {
        if (tag_name(text + 1, *name, false)) return 1;
    }
    if (md_starts_with(text, "<!--")) return 2;
    if (md_starts_with(text, "<?")) return 3;
    if (text[1] == '!' && md_alpha(text[2])) return 4;
    if (md_starts_with(text, "<![CDATA[")) return 5;
    const char *name_start = text + 1 + (text[1] == '/');
    for (const char *const *name = BLOCK_NAMES; *name; ++name) {
        if (tag_name(name_start, *name, true)) return 6;
    }
    if (open_close_tag_line(text)) return 7;
    return 0;
}

static bool html_ends(int kind, const char *text) {
    switch (kind) {
    case 1: {
        static const char *const ends[] = {"</script>", "</pre>", "</style>", "</textarea>", NULL};
        for (const char *const *end = ends; *end; ++end) {
            if (contains_ci(text, *end)) return true;
        }
        return false;
    }
    case 2: return strstr(text, "-->") != NULL;
    case 3: return strstr(text, "?>") != NULL;
    case 4: return strchr(text, '>') != NULL;
    case 5: return strstr(text, "]]>") != NULL;
    default: return !*text;
    }
}

static bool rule_html_block(State *state, long startLine, long endLine, bool silent) {
    long pos = state->bMarks[startLine] + state->tShift[startLine];
    long maximum = state->eMarks[startLine];
    if (is_code_block(state, startLine)) return false;
    if (char_at(state, pos) != '<') return false;
    char *lineText = slice(state, pos, maximum);
    int kind = html_kind(lineText);
    if (!kind) return false;
    if (silent) return kind != 7;
    long nextLine = startLine + 1;
    bool endsOnBlankLine = kind >= 6;
    if (!html_ends(kind, lineText)) {
        while (nextLine < endLine) {
            if (state->sCount[nextLine] < state->blkIndent && (endsOnBlankLine || !is_empty(state, nextLine))) break;
            pos = state->bMarks[nextLine] + state->tShift[nextLine];
            maximum = state->eMarks[nextLine];
            lineText = slice(state, pos, maximum);
            if (html_ends(kind, lineText)) {
                if (*lineText) ++nextLine;
                break;
            }
            ++nextLine;
        }
    }
    state->line = nextLine;
    Token *token = push(state, MD_N_HTML_BLOCK, 0);
    set_map(token, startLine, nextLine);
    token->content = get_lines(state, startLine, nextLine, state->blkIndent, true);
    return true;
}

/* ------------------------------------------------------------------------------------------------ headings */

static bool rule_heading(State *state, long startLine, long endLine, bool silent) {
    (void)endLine;
    long pos = state->bMarks[startLine] + state->tShift[startLine];
    long maximum = state->eMarks[startLine];
    if (is_code_block(state, startLine)) return false;
    int ch = char_at(state, pos);
    if (ch != '#' || pos >= maximum) return false;
    int level = 1;
    ch = char_at(state, ++pos);
    while (ch == '#' && pos < maximum && level <= 6) {
        ++level;
        ch = char_at(state, ++pos);
    }
    if (level > 6 || (pos < maximum && !str_space(ch))) return false;
    if (silent) return true;
    maximum = skip_spaces_back(state, maximum, pos);
    long tmp = skip_chars_back(state, maximum, '#', pos);
    if (tmp > pos && str_space(char_at(state, tmp - 1))) maximum = tmp;
    state->line = startLine + 1;
    Token *open = push(state, MD_N_HEADING, 1);
    open->heading = level;
    set_map(open, startLine, state->line);
    Token *token = push(state, MD_N_INLINE, 0);
    token->content = md_trim(state->arena, slice(state, pos, maximum));
    set_map(token, startLine, state->line);
    push(state, MD_N_HEADING, -1);
    return true;
}

static bool rule_lheading(State *state, long startLine, long endLine, bool silent) {
    (void)silent;
    int level = 0;
    long nextLine = startLine + 1;
    if (is_code_block(state, startLine)) return false;
    ParentType oldParentType = state->parentType;
    state->parentType = PARENT_PARAGRAPH;
    while (nextLine < endLine && !is_empty(state, nextLine)) {
        if (state->sCount[nextLine] - state->blkIndent > 3) {
            ++nextLine;
            continue;
        }
        if (state->sCount[nextLine] >= state->blkIndent) {
            long pos = state->bMarks[nextLine] + state->tShift[nextLine];
            long maximum = state->eMarks[nextLine];
            if (pos < maximum) {
                int marker = char_at(state, pos);
                if (marker == '-' || marker == '=') {
                    pos = skip_chars(state, pos, marker);
                    pos = skip_spaces(state, pos);
                    if (pos >= maximum) {
                        level = marker == '=' ? 1 : 2;
                        break;
                    }
                }
            }
        }
        if (state->sCount[nextLine] < 0) {
            ++nextLine;
            continue;
        }
        if (terminates(state, PARAGRAPH_TERMINATORS, nextLine, endLine)) break;
        ++nextLine;
    }
    /* markdown-it returns here without restoring parentType; the quirk is kept. */
    if (!level) return false;
    char *content = md_trim(state->arena, get_lines(state, startLine, nextLine, state->blkIndent, false));
    state->line = nextLine + 1;
    Token *open = push(state, MD_N_HEADING, 1);
    open->heading = level;
    set_map(open, startLine, state->line);
    Token *token = push(state, MD_N_INLINE, 0);
    token->content = content;
    set_map(token, startLine, state->line - 1);
    push(state, MD_N_HEADING, -1);
    state->parentType = oldParentType;
    return true;
}

static bool rule_paragraph(State *state, long startLine, long endLine, bool silent) {
    (void)silent;
    long nextLine = startLine + 1;
    endLine = state->lineMax;
    ParentType oldParentType = state->parentType;
    state->parentType = PARENT_PARAGRAPH;
    while (nextLine < endLine) {
        if (is_empty(state, nextLine)) break;
        if (state->sCount[nextLine] - state->blkIndent > 3) {
            ++nextLine;
            continue;
        }
        if (state->sCount[nextLine] < 0) {
            ++nextLine;
            continue;
        }
        if (terminates(state, PARAGRAPH_TERMINATORS, nextLine, endLine)) break;
        ++nextLine;
    }
    char *content = md_trim(state->arena, get_lines(state, startLine, nextLine, state->blkIndent, false));
    state->line = nextLine;
    set_map(push(state, MD_N_PARAGRAPH, 1), startLine, state->line);
    Token *token = push(state, MD_N_INLINE, 0);
    token->content = content;
    set_map(token, startLine, state->line);
    push(state, MD_N_PARAGRAPH, -1);
    state->parentType = oldParentType;
    return true;
}

/* ------------------------------------------------------------------------------------------------ tree */

typedef MD_VEC(MdNode *) NodeList;

static MdNode *node_from(MdArena *arena, const Token *token) {
    MdNode *node = md_alloc(arena, sizeof *node);
    node->type = token->type;
    node->row_mismatch = token->row_mismatch;
    node->level = token->heading;
    node->has_map = token->has_map;
    node->map[0] = token->has_map ? (size_t)token->map[0] : 0;
    node->map[1] = token->has_map ? (size_t)token->map[1] : 0;
    node->info = token->info;
    node->content = token->content;
    node->marker = token->marker;
    return node;
}

static void finish_children(MdArena *arena, MdNode *node, NodeList *children) {
    node->child_count = children->count;
    node->children = md_alloc(arena, (children->count ? children->count : 1) * sizeof *node->children);
    if (children->count) memcpy(node->children, children->items, children->count * sizeof *node->children);
    md_vec_free(children);
}

static MdNode *build_tree(MdArena *arena, const Token *tokens, size_t count, size_t *index, MdNode *parent) {
    NodeList children = {0};
    while (*index < count) {
        const Token *token = &tokens[(*index)++];
        if (token->nesting < 0) break;
        MdNode *node = node_from(arena, token);
        if (token->nesting > 0) build_tree(arena, tokens, count, index, node);
        else finish_children(arena, node, &(NodeList){0});
        md_vec_push(&children, node);
    }
    finish_children(arena, parent, &children);
    return parent;
}

MdNode *md_markdown_parse(MdArena *arena, const char *text) {
    State state = {0};
    state.arena = arena;
    state.src = text;
    state.length = (long)strlen(text);
    state.listIndent = -1;
    state.parentType = PARENT_ROOT;
    MD_VEC(long) b = {0}, e = {0}, t = {0}, s = {0};
    long start = 0, length = state.length;
    while (start < length) {
        const char *newline = memchr(text + start, '\n', (size_t)(length - start));
        long end = newline ? (long)(newline - text) : length;
        long indent = 0, offset = 0, pos = start;
        while (pos < end) {
            char ch = text[pos];
            if (ch != ' ' && ch != '\t') break;
            ++indent;
            offset += ch == '\t' ? 4 - offset % 4 : 1;
            ++pos;
        }
        if (pos == end && end == length) break;
        md_vec_push(&b, start);
        md_vec_push(&e, end);
        md_vec_push(&t, indent);
        md_vec_push(&s, offset);
        start = end < length ? end + 1 : length;
    }
    md_vec_push(&b, length);
    md_vec_push(&e, length);
    md_vec_push(&t, 0);
    md_vec_push(&s, 0);
    state.bMarks = b.items;
    state.eMarks = e.items;
    state.tShift = t.items;
    state.sCount = s.items;
    state.bsCount = md_xcalloc(b.count, sizeof *state.bsCount);
    state.lineMax = (long)b.count - 1;
    if (length) tokenize(&state, 0, state.lineMax);
    MdNode *root = md_alloc(arena, sizeof *root);
    root->type = MD_N_ROOT;
    size_t index = 0;
    build_tree(arena, state.tokens.items, state.tokens.count, &index, root);
    md_vec_free(&b);
    md_vec_free(&e);
    md_vec_free(&t);
    md_vec_free(&s);
    free(state.bsCount);
    md_vec_free(&state.tokens);
    return root;
}

static const MdNode *first_inline(const MdNode *node) {
    if (node->type == MD_N_INLINE) return node;
    for (size_t i = 0; i < node->child_count; ++i) {
        const MdNode *found = first_inline(node->children[i]);
        if (found) return found;
    }
    return NULL;
}

const char *md_markdown_inline(const MdNode *node) {
    const MdNode *found = first_inline(node);
    return found && found->content ? found->content : "";
}
