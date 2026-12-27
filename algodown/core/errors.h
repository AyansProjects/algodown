/* Compile errors, as the reference compiler's errors.py: an error has a message, a spec line, an optional hint and
 * an optional column range. The reference raises them as exceptions; here md_raise() jumps to the innermost
 * MD_TRY, so code ported from Python keeps its try/except structure:
 *
 *     MdTry frame;
 *     MD_TRY(errors, frame) {
 *         ... md_raise(errors, error) ...
 *         md_try_end(errors, &frame);
 *     } else {
 *         ... frame.error is the caught error ...
 *     }
 *
 * A body must call md_try_end() on every path that leaves it normally (including return and break). Locals
 * that the body changes and the handler reads must be volatile. */
#ifndef ALGODOWN_ERRORS_H
#define ALGODOWN_ERRORS_H

#include "util.h"

#include <setjmp.h>

/* Public diagnostic categories. Never renumber or recycle a value in v2.
 * Code zero is internal until the driver supplies the phase category. */
typedef enum {
    MD_DIAG_UNSET = 0,
    MD_DIAG_INPUT = 1001,
    MD_DIAG_SCALAR = 1002,
    MD_DIAG_DOCUMENT = 1100,
    MD_DIAG_PROJECT = 1101,
    MD_DIAG_VERSION = 1102,
    MD_DIAG_PROFILE = 1103,
    MD_DIAG_FENCE = 1104,
    MD_DIAG_ENGLISH = 1200,
    MD_DIAG_SYNTAX = 1300,
    MD_DIAG_CHECK = 2000,
    MD_DIAG_NAME = 2001,
    MD_DIAG_OPERANDS = 2002,
    MD_DIAG_INTEGER = 2003,
    MD_DIAG_SHARING = 2004,
    MD_DIAG_PRINT_SET = 2005,
    MD_DIAG_ITERATE_SET = 2006,
    MD_DIAG_MAIN = 2007,
    MD_DIAG_TARGET = 3000,
    MD_DIAG_DATA = 3100,
    MD_DIAG_PLACEMENT = 3200,
} MdDiagnosticCode;

typedef struct {
    const char *message;
    size_t line;            /* 0: no line */
    const char *hint;       /* NULL: none */
    size_t col_start, col_end;  /* 1-based, end exclusive; 0: none */
    const char *token;
    const char *replacement;   /* proposed spelling for an exact occurrence of token */
    bool byte_columns;         /* offsets from the fenced-code lexer */
    int kind;               /* 0: CompileError; other values are internal signals such as the checker's _Stop */
    MdDiagnosticCode code;
} MdError;

typedef struct MdTry MdTry;
struct MdTry {
    jmp_buf jump;
    MdTry *outer;
    MdError error;
};

typedef struct {
    MdArena *arena;
    bool collect;
    MD_VEC(MdError) items;
    MdTry *top;
} MdErrors;

MdError md_error(const char *message, size_t line, const char *hint);
MdError md_error_span(const char *message, size_t line, const char *hint, size_t col_start, size_t col_end);
static inline MdError md_coded_error(MdDiagnosticCode code, const char *message, size_t line, const char *hint) {
    MdError error = md_error(message, line, hint);
    error.code = code;
    return error;
}
/* Python's `errors.add(e)`: records the error when collecting, otherwise raises it. */
void md_errors_add(MdErrors *errors, MdError error);
/* Python's `raise e`. Without an enclosing MD_TRY the program ends: that is a bug in the compiler. */
MD_NORETURN void md_raise(MdErrors *errors, MdError error);

void md_try_begin(MdErrors *errors, MdTry *frame);
void md_try_end(MdErrors *errors, MdTry *frame);

#define MD_TRY(errors, frame) \
    md_try_begin((errors), &(frame)); \
    if (setjmp((frame).jump) == 0)

/* "spec.md:LINE[:COL]: error: MESSAGE" and "\n  hint: HINT", as CompileError.format(). */
char *md_error_format(MdArena *arena, const MdError *error, const char *filename);

#endif
