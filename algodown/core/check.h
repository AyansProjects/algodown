/* The checker: a spec's general-purpose sections to the typed program (ir.h), with the rules that make one program
 * mean the same thing in every target language. A C port of the reference compiler's core/check.py. */
#ifndef ALGODOWN_CHECK_H
#define ALGODOWN_CHECK_H

#include "ir.h"
#include "spec.h"

/* check.build(): the module of `prog`'s core sections, or NULL if it has none. Errors go to `errors` (collecting or
 * raising, as the caller set it up). */
IrModule *md_check_module(MdArena *arena, MdSpec *prog, MdErrors *errors);

IrModule *md_check_data(MdArena *arena, MdSpec *prog, MdErrors *errors);

/* Reads a field rule such as `>= 0` or `one of a, b`. Raises when it is malformed or doesn't suit the type. */
IrField *md_field_rule(MdArena *arena, MdErrors *errors, const char *name, const IrType *type, const char *rule, size_t line);

/* Apply qualified numerical substitutions after type checking and library resolution. */
void md_select_fast_math(IrModule *module);

/* stdlib.with_library(): adds a `## Functions` section with the standard library functions `prog` needs. */
void md_with_library(MdArena *arena, MdSpec *prog, MdErrors *errors);
/* stdlib.where(): the module that has a function `name`, or NULL. */
/* The library function that compares two whole numbers in place of `name`, or NULL. */
const char *md_whole_comparison(const char *name);
const char *md_library_where(MdArena *arena, const char *name);
/* errors.did_you_mean(): "did you mean `x`?" for the closest of `options`, or NULL. */
const char *md_did_you_mean(MdArena *arena, const char *name, const char *const *options, size_t count);

#endif
