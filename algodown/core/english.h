/* Specs written in English: the reference compiler's core/english.py (and core/mathtex.py, in mathtex.c). */
#ifndef ALGODOWN_ENGLISH_H
#define ALGODOWN_ENGLISH_H

#include "errors.h"
#include "pyast.h"
#include "spec.h"
const char *md_unit_name(MdArena *arena, const char *heading);

/* looks_english(): a type written in words (`whole number`, `list of text`), not as code (`int`, `list[str]`). */
bool md_english_looks(const char *text);
/* parse_type(): an English type -> the annotation the checker reads (`list of whole numbers` -> `list[int]`).
 * Raises "don't understand the type" (with `where` after it) if it can't. */
const char *md_english_parse_type(MdArena *arena, MdErrors *errors, const char *text, int line, const char *where);

/* lower_section(): an English core section (a function, Main, a class's methods ...) -> code for the checker,
 * appended to sec->code. `lines`: the section's lines after its heading; first_line: the line of lines[0]. Raises
 * a CompileError for a step it can't read. False when the section isn't written in English. */
bool md_english_lower_section(MdArena *arena, MdErrors *errors, MdCoreSection *sec, const char *const *lines,
                              size_t count, size_t first_line);

/* Canonical list markers and indentation, limited to steps in a checked section. */
void md_format_steps(MdArena *arena, const MdCoreSection *section, const char **lines);

/* Syntax trees, as english.py builds them with the `ast` module (mathtex.c uses them too). */
PyNode *md_py_name(MdArena *arena, const char *id);
/* A number from its digits: "12", "0.5", "1e3" (a leading zero is fine: int("007") is 7). */
PyNode *md_py_number(MdArena *arena, const char *text);
PyNode *md_py_binop(MdArena *arena, PyNode *left, PyOp op, PyNode *right);
PyNode *md_py_unary(MdArena *arena, PyOp op, PyNode *operand);
PyNode *md_py_call(MdArena *arena, PyNode *func, PyNode *const *args, size_t count);
PyNode *md_py_subscript(MdArena *arena, PyNode *value, PyNode *slice);
PyNode *md_py_compare(MdArena *arena, PyNode *left, const PyOp *ops, PyNode *const *rights, size_t count);
/* shift(): e + d, folded: `(i + 1) - 1` is `i`, `3 - 1` is `2`. */
PyNode *md_english_shift(MdArena *arena, PyNode *e, int64_t d);
/* An int literal below `least`, such as position 0 in a list that counts from 1. */
bool md_english_below(const PyNode *e, int64_t least);
/* The subscript for position e, which counts from 1. A written position is shifted here, and a computed one becomes a
 * call to the library's checked_position, which the checker replaces with `e - 1` where e can't be below 1. */
PyNode *md_english_position(MdArena *arena, PyNode *e);
/* `max value` -> `max_value`, or NULL when the words don't make a name. */
const char *md_english_name(MdArena *arena, const char *words);

/* mathtex.c: LaTeX maths -> a Python expression tree, or NULL with *error (the SyntaxError's message). `modern` adds
 * the commands of source 0.2. */
PyNode *md_parse_math(MdArena *arena, const char *source, bool modern, const char **error);

#endif
