#include "errors.h"

#include <stdio.h>
#include <stdlib.h>

MdError md_error(const char *message, size_t line, const char *hint) {
    MdError error = {0};
    error.message = message;
    error.line = line;
    error.hint = hint;
    return error;
}

MdError md_error_span(const char *message, size_t line, const char *hint, size_t col_start, size_t col_end) {
    MdError error = md_error(message, line, hint);
    error.col_start = col_start;
    error.col_end = col_end;
    return error;
}

void md_try_begin(MdErrors *errors, MdTry *frame) {
    frame->outer = errors->top;
    frame->error = (MdError){0};
    errors->top = frame;
}

void md_try_end(MdErrors *errors, MdTry *frame) {
    errors->top = frame->outer;
}

void md_raise(MdErrors *errors, MdError error) {
    MdTry *frame = errors->top;
    if (!frame) {
        fprintf(stderr, "internal error: uncaught compile error: %s\n", error.message);
        abort();
    }
    errors->top = frame->outer;
    frame->error = error;
    longjmp(frame->jump, 1);
}

void md_errors_add(MdErrors *errors, MdError error) {
    if (!errors->collect) md_raise(errors, error);
    md_vec_push(&errors->items, error);
}

char *md_error_format(MdArena *arena, const MdError *error, const char *filename) {
    MdBuf buf = {0};
    md_buf_put(&buf, filename);
    if (error->line) {
        md_buf_printf(&buf, ":%zu", error->line);
        if (error->col_start) md_buf_printf(&buf, ":%zu", error->col_start);
    }
    md_buf_printf(&buf, ": error: %s", error->message);
    if (error->hint) md_buf_printf(&buf, "\n  hint: %s", error->hint);
    char *text = md_buf_take(&buf, arena);
    md_buf_free(&buf);
    return text;
}
