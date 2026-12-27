#ifndef ALGODOWN_NATIVE_FRONTEND_H
#define ALGODOWN_NATIVE_FRONTEND_H

#include "generator.h"
#include <stdio.h>

typedef enum { MD_PARAM_EITHER, MD_PARAM_POSITIONAL, MD_PARAM_KEYWORD } MdParameterKind;

typedef struct {
    size_t fallback;
    MdParameterKind kind;
} MdParameter;

typedef struct MdTupleType MdTupleType;

typedef struct {
    char *project, *target;
    MdVariable *variables;
    size_t variable_count, variable_capacity;
    MdParameter *parameters;
    size_t parameter_capacity;
    MdTupleType **tuples;
    size_t tuple_count, tuple_capacity;
    MdExpr *expressions;
    size_t expression_count, expression_capacity;
    MdStatement *statements;
    size_t statement_count, statement_capacity;
    size_t *update_lines, update_capacity; /* indexed by MD_PARALLEL_SUM statement */
    MdArgument *arguments;
    size_t argument_count, argument_capacity;
    MdFunction *functions;
    size_t function_count, function_capacity;
    MdBlock constants, main;
    size_t constant_count;
} MdSource;

bool md_check(FILE *input, const char *path, MdSource *source, bool (*recognizes_target)(const char *));
typedef struct {
    size_t line, column;
    const char *message;
} MdCheckError;

/* Collect the first diagnostic for an unpublished spec, without printing it. */
bool md_check_candidate(FILE *input, MdSource *source, MdCheckError *error);
/* The same, accepting `language:` values that recognizes_target knows. */
bool md_check_candidate_for(FILE *input, MdSource *source, MdCheckError *error, bool (*recognizes_target)(const char *));
size_t md_invalid_utf8(const unsigned char *text, size_t length);
void md_free_source(MdSource *source);

#endif
