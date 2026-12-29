/* A spec's sections, as the reference parser.py reads them: front matter, the general-purpose (core) sections
 * with their code blocks, lists, tables and prose, and the document blocks a notebook is built from. */
#ifndef ALGODOWN_SPEC_H
#define ALGODOWN_SPEC_H

#include "errors.h"
#include "markdown.h"

typedef struct {
    size_t line;            /* the line of the first code line */
    const char *source;
} MdCode;

typedef struct {
    const char *text;
    size_t line;
} MdItem;

typedef struct {
    size_t count;
    const char **cells;
    size_t line;
} MdRow;

typedef struct {
    size_t line;
    size_t row_count;
    MdRow *rows;            /* the first row is the header */
} MdTable;

typedef struct {
    const char *target;
    size_t line;
    const char *source;
} MdNativeCode;

typedef struct {
    const char *kind;       /* class | abstract class | record | interface | enum | function | functions |
                               constants | main | native */
    const char *header;     /* the text after "Kind:" */
    size_t line, level;
    MD_VEC(MdTable) tables;
    MD_VEC(MdCode) code;
    MD_VEC(MdItem) items;
    MD_VEC(const char *) doc;
    MD_VEC(MdNativeCode) native;
    MdMap units;
    MdMap library;          /* function name -> standard library module (const char *) */
    /* source 0.2 */
    bool modern, test;      /* read with the 0.2 clauses; a test body, which may also use `raises` */
    const char *association;    /* the function, class or `Class.method` a test belongs to */
    const char *resource;   /* the CSV file named by From `file.csv`. */
    const char *origin;     /* the CSV file a row came from, as the document names it */
    const char *document;   /* the companion file the section is in; NULL for the document itself */
    const char *inputs, *want;  /* a table row's inputs and expected cell, for reports */
    size_t row_line, group; /* the row's line; the line of the Tests section a fixture belongs to */
    MD_VEC(size_t) scopes;  /* the lines of the Tests sections around a test, outermost first */
    size_t assertions;      /* the checks the checker found in a test body */
    bool english;
    size_t english_first, english_past;
} MdCoreSection;

typedef struct {
    const char *kind;       /* md | code | data | model | api */
    const char *payload;
    size_t line;            /* 0: none */
} MdDocBlock;

/* A data, model, webhook, API or environment section, kept as written until the data pipeline reads it. */
typedef struct {
    const char *kind, *name;
    size_t line, level;
    const MdNode **nodes;
    size_t node_count;
    bool broken;
} MdOtherSection;

/* Starts each line that a test program prints for the runner. A document can't contain it. */
#define MD_TEST_MARK "@algodown:"

/* One check in a test body. The generated program prints its number and the values when it fails. */
typedef struct {
    size_t line;
    const char *kind;       /* compare | close | percent | raises | condition */
    const char *source;     /* the check as code */
    const char *op;         /* the comparison of a `compare` check */
} MdCheckInfo;

typedef struct {
    bool hierarchical;
    bool test_entry;        /* a test program: its core sections include `test` bodies and a dispatcher */
    const char **body_lines;                /* 0.2: `lines` as the sections were read, without their documentation */
    MD_VEC(MdCheckInfo) checks;
    MdMap accessors;        /* dataset name -> the function that returns its rows */
    MD_VEC(MdCoreSection *) datasets;
    MD_VEC(MdCoreSection *) tests; /* independent bodies, checked as isolated entry points */
    const char *project;
    const char *expected;   /* text fence in the Output section, including its final newline */
    int tensor_line;        /* first shape or operation, for target diagnostics after lowering */
    bool invalid_profile;   /* a scalar fallback must not bypass a malformed selection */
    MdMap meta;             /* key -> value (const char *) */
    MdMap meta_lines;       /* key -> line (uintptr_t) */
    MD_VEC(MdCoreSection *) core;
    MD_VEC(MdDocBlock) blocks;
    MD_VEC(MdOtherSection *) other;
    const char **lines;     /* the body's lines, front matter blanked */
    size_t line_count;
} MdSpec;

/* A first-party target's name for a fence tag (lowercase), or NULL. */
const char *md_native_tag(const char *tag);
/* The first-party targets in `algodown targets` order, NULL-terminated. */
extern const char *const MD_FIRST_PARTY[];

/* parser.parse(): reads `text` (any line endings). Errors go to `errors` (raised unless it collects). */
MdSpec *md_parse_spec(MdArena *arena, const char *text, MdErrors *errors);
/* Migration checking keeps the original text and source positions. */
MdSpec *md_parse_versioned(MdArena *arena, const char *text, MdErrors *errors, bool preview);

/* parser._Src.col(): the 0-based character column of `needle` on `line` (pointing inside backticks if it appears that
 * way), searching from the end when `last`. False if it isn't there. */
bool md_col(MdArena *arena, const char **lines, size_t count, size_t line, const char *needle, bool last,
            size_t *column);
/* parser._Src.span(): sets the error's column range to `needle` on `line`, if found. */
void md_span(MdArena *arena, const char **lines, size_t count, size_t line, const char *needle, bool last,
             MdError *error);

/* Python's str.splitlines() into the arena. */
const char **md_splitlines(MdArena *arena, const char *text, size_t *count);

#endif
