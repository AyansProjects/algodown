#include "../../core/generator.h"
#include "../../core/util.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    MdWrite write;
    void *output;
    bool ok;
    size_t next_value;
    const bool *read_variables;
} Emitter;

static void put(Emitter *out, const char *text) {
    if (out->ok) out->ok = out->write(out->output, text, strlen(text));
}

static void identifier(Emitter *out, const MdVariable *variable) {
    put(out, "md_var_");
    put(out, variable->name);
}

static void integer(Emitter *out, int64_t value) {
    if (value == INT64_MIN) {
        put(out, "INT64_MIN");
        return;
    }
    char literal[48];
    if (value < 0) snprintf(literal, sizeof(literal), "(-INT64_C(%" PRId64 "))", -value);
    else snprintf(literal, sizeof(literal), "INT64_C(%" PRId64 ")", value);
    put(out, literal);
}

static void string(Emitter *out, const char *value) {
    put(out, "\"");
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
        switch (*p) {
        case '\\': put(out, "\\\\"); break;
        case '"': put(out, "\\\""); break;
        case '?': put(out, "\\?"); break;
        case '\n': put(out, "\\n"); break;
        case '\r': put(out, "\\r"); break;
        case '\t': put(out, "\\t"); break;
        default:
            if (*p >= 32 && *p < 127) {
                char byte[] = {(char)*p, '\0'};
                put(out, byte);
            } else {
                char escape[5];
                snprintf(escape, sizeof(escape), "\\%03o", (unsigned)*p);
                put(out, escape);
            }
        }
    }
    put(out, "\"");
}

typedef struct {
    size_t index;
    bool temporary;
} Value;

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "int64_t";
    case MD_FLOAT: return "double";
    case MD_BOOL: return "bool";
    case MD_TEXT: return "const char *";
    }
    return "void";
}

static void indent(Emitter *out, unsigned depth) {
    for (unsigned i = 0; i < depth; ++i) put(out, "    ");
}

static void number(Emitter *out, size_t index) {
    char text[32];
    snprintf(text, sizeof(text), "%zu", index);
    put(out, text);
}

static void temporary(Emitter *out, size_t index) {
    put(out, "md_value_");
    number(out, index);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

static void value(Emitter *out, const MdProgram *program, Value result) {
    if (result.temporary) {
        temporary(out, result.index);
        return;
    }
    const MdExpr *expr = &program->expressions[result.index];
    switch (expr->kind) {
    case MD_INTEGER: integer(out, expr->value.integer); break;
    case MD_FLOAT_LITERAL: {
        char literal[48];
        snprintf(literal, sizeof(literal), "%s", md_hex_float(expr->value.floating).text);
        put(out, literal);
        break;
    }
    case MD_BOOLEAN: put(out, expr->value.boolean ? "true" : "false"); break;
    case MD_STRING: string(out, expr->value.text); break;
    case MD_VARIABLE: identifier(out, &program->variables[expr->value.variable]); break;
    default: out->ok = false; break;
    }
}

static Value evaluate(Emitter *out, const MdProgram *program, size_t index, unsigned depth);

static Value *evaluate_arguments(Emitter *out, const MdProgram *program, size_t first,
                                 unsigned depth, size_t *count) {
    *count = 0;
    for (size_t i = first; i != SIZE_MAX; i = program->arguments[i].next) ++*count;
    if (!*count) return NULL;
    if (*count > SIZE_MAX / sizeof(Value)) {
        out->ok = false;
        return NULL;
    }
    Value *values = malloc(*count * sizeof(*values));
    if (!values) {
        out->ok = false;
        return NULL;
    }
    size_t at = first;
    for (size_t i = 0; i < *count; ++i) {
        values[i] = evaluate(out, program, program->arguments[at].expression, depth);
        at = program->arguments[at].next;
    }
    return values;
}

static void evaluate_binary(Emitter *out, const MdProgram *program, const MdExpr *expr,
                            Value left, Value right) {
    const char *op = NULL;
    switch (expr->kind) {
    case MD_ADD: op = " + "; break;
    case MD_SUBTRACT: op = " - "; break;
    case MD_MULTIPLY: op = " * "; break;
    default: break;
    }
    if (op) {
        if (expr->type == MD_INT) put(out, "md_signed((uint64_t)");
        value(out, program, left);
        put(out, op);
        if (expr->type == MD_INT) put(out, "(uint64_t)");
        value(out, program, right);
        if (expr->type == MD_INT) put(out, ")");
        return;
    }
    if (expr->kind == MD_DIVIDE || expr->kind == MD_FLOOR_DIVIDE || expr->kind == MD_MODULO || expr->kind == MD_POWER) {
        if (expr->kind == MD_DIVIDE) put(out, "md_float_divide(");
        else if (expr->kind == MD_FLOOR_DIVIDE) put(out, expr->type == MD_FLOAT ? "md_float_floor(" : "md_floor_divide(");
        else if (expr->kind == MD_MODULO) put(out, expr->type == MD_FLOAT ? "md_float_modulo(" : "md_modulo(");
        else put(out, "md_power(");
        value(out, program, left);
        put(out, ", ");
        value(out, program, right);
        put(out, ")");
        return;
    }
    if (expr->kind == MD_CONCAT || expr->kind == MD_REPEAT || expr->kind == MD_UTF8_BYTE) {
        put(out, expr->kind == MD_CONCAT ? "md_text_concat(" :
                 expr->kind == MD_REPEAT ? "md_text_repeat(" : "md_utf8_byte(");
        value(out, program, left);
        put(out, ", ");
        value(out, program, right);
        put(out, ")");
        return;
    }
    if (expr->kind == MD_MIN || expr->kind == MD_MAX) {
        value(out, program, right);
        put(out, expr->kind == MD_MIN ? " < " : " > ");
        value(out, program, left); put(out, " ? ");
        value(out, program, right); put(out, " : ");
        value(out, program, left);
        return;
    }
    if (expr->kind == MD_ROUND_TO) {
        put(out, "md_round_to(");
        value(out, program, left); put(out, ", ");
        value(out, program, right); put(out, ")");
        return;
    }
    switch (expr->kind) {
    case MD_EQUAL: op = " == "; break;
    case MD_NOT_EQUAL: op = " != "; break;
    case MD_LESS: op = " < "; break;
    case MD_LESS_EQUAL: op = " <= "; break;
    case MD_GREATER: op = " > "; break;
    case MD_GREATER_EQUAL: op = " >= "; break;
    default: out->ok = false; return;
    }
    if (program->expressions[expr->value.operands.left].type == MD_TEXT) {
        put(out, "strcmp(");
        value(out, program, left);
        put(out, ", ");
        value(out, program, right);
        put(out, ")");
        put(out, op);
        put(out, "0");
    } else {
        value(out, program, left);
        put(out, op);
        value(out, program, right);
    }
}

static void declare_value(Emitter *out, MdType type, size_t result, unsigned depth) {
    indent(out, depth);
    put(out, type_name(type));
    put(out, " ");
    temporary(out, result);
    put(out, " = ");
}

/* C does not specify the evaluation order of call arguments. Materialize
 * nontrivial operands in source order before emitting the enclosing operation. */
static Value evaluate(Emitter *out, const MdProgram *program, size_t index, unsigned depth) {
    const MdExpr *expr = &program->expressions[index];
    if (expr->kind == MD_INTEGER || expr->kind == MD_FLOAT_LITERAL || expr->kind == MD_BOOLEAN ||
        expr->kind == MD_STRING || expr->kind == MD_VARIABLE) return (Value){index, false};

    if (expr->kind == MD_BIND) {
        Value initial = evaluate(out, program, expr->value.binding.initializer, depth);
        const MdVariable *binding = &program->variables[expr->value.binding.variable];
        indent(out, depth);
        put(out, type_name(binding->type)); put(out, " ");
        identifier(out, binding); put(out, " = ");
        value(out, program, initial); put(out, ";\n");
        return evaluate(out, program, expr->value.binding.body, depth);
    }

    size_t result = out->next_value++;
    if (expr->kind == MD_CALL) {
        size_t count;
        Value *arguments = evaluate_arguments(out, program, expr->value.call.first_argument, depth, &count);
        if (!out->ok) {
            free(arguments);
            return (Value){result, true};
        }
        declare_value(out, expr->type, result, depth);
        function_name(out, &program->functions[expr->value.call.function]);
        put(out, "(");
        for (size_t i = 0; i < count; ++i) {
            if (i) put(out, ", ");
            value(out, program, arguments[i]);
        }
        put(out, ");\n");
        free(arguments);
        return (Value){result, true};
    }

    Value left = evaluate(out, program, expr->value.operands.left, depth);
    if (expr->kind == MD_ABS || expr->kind == MD_ROUND_INT) {
        declare_value(out, expr->type, result, depth);
        if (expr->kind == MD_ROUND_INT) put(out, "md_round_int(");
        else put(out, expr->type == MD_FLOAT ? "fabs(" : "md_int_abs(");
        value(out, program, left);
        put(out, ");\n");
    } else if (expr->kind == MD_FAILURE) {
        declare_value(out, MD_TEXT, result, depth);
        put(out, "(md_failure(");
        value(out, program, left);
        put(out, "), \"\");\n");
    } else if (expr->kind == MD_UTF8_CHAR) {
        declare_value(out, MD_TEXT, result, depth);
        put(out, "md_utf8_char(");
        value(out, program, left);
        put(out, ");\n");
    } else if (expr->kind == MD_TO_TEXT) {
        MdType from = program->expressions[expr->value.operands.left].type;
        declare_value(out, MD_TEXT, result, depth);
        if (from != MD_BOOL) put(out, from == MD_FLOAT ? "md_float_string(" : "md_int_string(");
        value(out, program, left);
        put(out, from == MD_BOOL ? " ? \"True\" : \"False\";\n" : ");\n");
    } else if (expr->kind == MD_NEGATE || expr->kind == MD_NOT || expr->kind == MD_LENGTH || expr->kind == MD_TO_FLOAT) {
        declare_value(out, expr->type, result, depth);
        bool wrapping_negate = expr->kind == MD_NEGATE && expr->type == MD_INT;
        if (wrapping_negate) put(out, "md_signed(UINT64_C(0) - (uint64_t)");
        else if (expr->kind == MD_NEGATE) put(out, "-(");
        else if (expr->kind == MD_LENGTH) put(out, "md_text_length(");
        else if (expr->kind == MD_TO_FLOAT) put(out, "(double)");
        else put(out, "!");
        value(out, program, left);
        if (expr->kind == MD_NEGATE || expr->kind == MD_LENGTH) put(out, ")");
        put(out, ";\n");
    } else if (expr->kind == MD_AND || expr->kind == MD_OR) {
        declare_value(out, expr->type, result, depth);
        value(out, program, left);
        put(out, ";\n");
        indent(out, depth);
        put(out, expr->kind == MD_AND ? "if (" : "if (!");
        temporary(out, result);
        put(out, ") {\n");
        Value right = evaluate(out, program, expr->value.operands.right, depth + 1);
        indent(out, depth + 1);
        temporary(out, result);
        put(out, " = ");
        value(out, program, right);
        put(out, ";\n");
        indent(out, depth);
        put(out, "}\n");
    } else {
        Value right = evaluate(out, program, expr->value.operands.right, depth);
        declare_value(out, expr->type, result, depth);
        evaluate_binary(out, program, expr, left, right);
        put(out, ";\n");
    }
    return (Value){result, true};
}

static void mark_unused(Emitter *out, const MdProgram *program, size_t index, unsigned depth) {
    if (index >= program->variable_count) {
        out->ok = false;
        return;
    }
    if (out->read_variables[index]) return;
    indent(out, depth);
    put(out, "(void)");
    identifier(out, &program->variables[index]);
    put(out, ";\n");
}

static void assignment(Emitter *out, const MdProgram *program, const MdStatement *statement, unsigned depth) {
    size_t index = statement->value.assignment.variable;
    const MdVariable *variable = &program->variables[index];
    Value assigned = evaluate(out, program, statement->value.assignment.expression, depth);
    indent(out, depth);
    if (statement->kind == MD_DECLARE) {
        put(out, type_name(variable->type));
        put(out, " ");
    }
    identifier(out, variable);
    put(out, " = ");
    value(out, program, assigned);
    put(out, ";\n");
    if (statement->kind == MD_DECLARE) mark_unused(out, program, index, depth);
}

static void print_statement(Emitter *out, const MdProgram *program, const MdStatement *statement, unsigned depth) {
    size_t count;
    Value *arguments = evaluate_arguments(out, program, statement->value.first_argument, depth, &count);
    if (!out->ok) {
        free(arguments);
        return;
    }
    size_t at = statement->value.first_argument;
    for (size_t i = 0; i < count; ++i) {
        if (i) {
            indent(out, depth);
            put(out, "putchar(' ');\n");
        }
        indent(out, depth);
        MdType type = program->expressions[program->arguments[at].expression].type;
        switch (type) {
        case MD_INT: put(out, "printf(\"%\" PRId64, "); break;
        case MD_FLOAT: put(out, "md_print_float("); break;
        case MD_BOOL: case MD_TEXT: put(out, "fputs("); break;
        }
        value(out, program, arguments[i]);
        switch (type) {
        case MD_INT: case MD_FLOAT: put(out, ");\n"); break;
        case MD_BOOL: put(out, " ? \"True\" : \"False\", stdout);\n"); break;
        case MD_TEXT: put(out, ", stdout);\n"); break;
        }
        at = program->arguments[at].next;
    }
    free(arguments);
    indent(out, depth);
    put(out, "putchar('\\n');\n");
}

/* The shader packs embed this writer behind their own validation and emit().
 * Only the standalone C pack may export a source-aware entry point. */
#if defined(ALGODOWN_C_EMBEDDED) || defined(ALGODOWN_EMIT_CPP) || defined(ALGODOWN_EMIT_OBJC)
#define emit_program emit
#define source_ref(out, program, line) ((void)0)
#else
#define MD_SOURCE_COMMENT "//"
#include "../../core/scalar_source.h"
#endif

static void block(Emitter *out, const MdProgram *program, MdBlock body, unsigned depth);

static void parallel_argument(Emitter *out, const MdProgram *program, const char *name,
                              size_t expression, unsigned depth) {
    Value initial = evaluate(out, program, expression, depth);
    indent(out, depth);
    put(out, "const int64_t "); put(out, name); put(out, " = ");
    value(out, program, initial); put(out, ";\n");
}

static void parallel_sum(Emitter *out, const MdProgram *program, const MdStatement *item, unsigned depth) {
    const MdParallelSum *sum = &item->value.parallel_sum;
    const MdVariable *accumulator = &program->variables[sum->accumulator];
    bool has_threads = sum->threads != SIZE_MAX;
    indent(out, depth); put(out, "{\n");
    ++depth;
    parallel_argument(out, program, "md_parallel_start", sum->start, depth);
    parallel_argument(out, program, "md_parallel_stop", sum->stop, depth);
    parallel_argument(out, program, "md_parallel_step", sum->step, depth);
    if (has_threads) {
        parallel_argument(out, program, "md_parallel_threads", sum->threads, depth);
        indent(out, depth);
        put(out, "if (md_parallel_threads < 1 || md_parallel_threads > INT_MAX)\n");
        indent(out, depth + 1);
        put(out, "md_failure(\"parallel_range threads must be between 1 and INT_MAX\");\n");
    }
    indent(out, depth);
    put(out, "const uint64_t md_parallel_count = md_range_size(md_parallel_start, md_parallel_stop, md_parallel_step);\n");
    indent(out, depth);
    put(out, "uint64_t md_parallel_total = (uint64_t)"); identifier(out, accumulator); put(out, ";\n");
    put(out, "#if defined(_OPENMP) && _OPENMP >= 200805\n");
    indent(out, depth);
    put(out, "const int md_parallel_requested = ");
    put(out, has_threads ? "(int)md_parallel_threads" : "omp_get_max_threads()");
    put(out, ";\n");
    indent(out, depth);
    put(out, "const int md_parallel_workers = md_parallel_count == 0 ? 1 :\n");
    indent(out, depth + 1);
    put(out, "(uint64_t)md_parallel_requested > md_parallel_count ? (int)md_parallel_count : md_parallel_requested;\n");
    put(out, "#pragma omp parallel for reduction(+: md_parallel_total) schedule(static) if(md_parallel_workers > 1)"
             " num_threads(md_parallel_workers)\n#endif\n");
    indent(out, depth);
    put(out, "for (uint64_t md_parallel_index = 0; md_parallel_index < md_parallel_count; ++md_parallel_index) {\n");
    indent(out, depth + 1);
    put(out, "const int64_t "); identifier(out, &program->variables[sum->variable]);
    put(out, " = md_signed((uint64_t)md_parallel_start + md_parallel_index * (uint64_t)md_parallel_step);\n");
    mark_unused(out, program, sum->variable, depth + 1);
    Value term = evaluate(out, program, sum->term, depth + 1);
#ifdef MD_SOURCE_COMMENT
    const size_t *updates = ((const SourceProgram *)program)->update_lines;
    if (updates) {
        indent(out, depth + 1);
        source_ref(out, program, updates[item - program->statements]);
    }
#endif
    indent(out, depth + 1);
    put(out, "md_parallel_total += (uint64_t)"); value(out, program, term); put(out, ";\n");
    indent(out, depth); put(out, "}\n");
    indent(out, depth); identifier(out, accumulator); put(out, " = md_signed(md_parallel_total);\n");
    indent(out, depth - 1); put(out, "}\n");
}

static void range_statement(Emitter *out, const MdProgram *program, const MdStatement *statement, unsigned depth) {
    Value start = evaluate(out, program, statement->value.range.start, depth);
    Value stop = evaluate(out, program, statement->value.range.stop, depth);
    Value step = evaluate(out, program, statement->value.range.step, depth);
    size_t loop = out->next_value++;
    indent(out, depth);
    put(out, "int64_t md_range_");
    number(out, loop);
    put(out, " = ");
    value(out, program, start);
    put(out, ";\n");
    indent(out, depth);
    put(out, "const int64_t md_stop_");
    number(out, loop);
    put(out, " = ");
    value(out, program, stop);
    put(out, ";\n");
    indent(out, depth);
    put(out, "const int64_t md_step_");
    number(out, loop);
    put(out, " = ");
    value(out, program, step);
    put(out, ";\n");
    indent(out, depth);
    put(out, "if (md_step_");
    number(out, loop);
    put(out, " == 0) md_failure(\"range() step must not be zero\");\n");
    indent(out, depth);
    put(out, "while (md_step_"); number(out, loop);
    put(out, " > 0 ? md_range_"); number(out, loop);
    put(out, " < md_stop_"); number(out, loop);
    put(out, " : md_range_"); number(out, loop);
    put(out, " > md_stop_"); number(out, loop);
    put(out, ") {\n");
    indent(out, depth + 1);
    put(out, "int64_t ");
    identifier(out, &program->variables[statement->value.range.variable]);
    put(out, " = md_range_"); number(out, loop);
    put(out, ";\n");
    mark_unused(out, program, statement->value.range.variable, depth + 1);
    indent(out, depth + 1);
    put(out, "md_range_"); number(out, loop);
    put(out, " = md_range_next(md_range_"); number(out, loop);
    put(out, ", md_step_"); number(out, loop);
    put(out, ", md_stop_"); number(out, loop);
    put(out, ");\n");
    block(out, program, statement->value.range.body, depth + 1);
    indent(out, depth);
    put(out, "}\n");
}

static void statement(Emitter *out, const MdProgram *program, const MdStatement *item, unsigned depth) {
    indent(out, depth);
#ifdef MD_SOURCE_COMMENT
    source_ref(out, program, item->line);
#else
    put(out, "/* Markdown spec line ");
    number(out, item->line);
    put(out, " */\n");
#endif

    switch (item->kind) {
    case MD_DECLARE: case MD_ASSIGN:
        assignment(out, program, item, depth);
        break;
    case MD_PRINT:
        print_statement(out, program, item, depth);
        break;
    case MD_IF: {
        Value test = evaluate(out, program, item->value.branch.condition, depth);
        indent(out, depth);
        put(out, "if (");
        value(out, program, test);
        put(out, ") {\n");
        block(out, program, item->value.branch.body, depth + 1);
        indent(out, depth);
        if (item->value.branch.alternate.first != item->value.branch.alternate.past) {
            put(out, "} else {\n");
            block(out, program, item->value.branch.alternate, depth + 1);
            indent(out, depth);
        }
        put(out, "}\n");
        break;
    }
    case MD_WHILE: {
        indent(out, depth);
        put(out, "for (;;) {\n");
        Value test = evaluate(out, program, item->value.branch.condition, depth + 1);
        indent(out, depth + 1);
        put(out, "if (!");
        value(out, program, test);
        put(out, ") break;\n");
        block(out, program, item->value.branch.body, depth + 1);
        indent(out, depth);
        put(out, "}\n");
        break;
    }
    case MD_RANGE:
        range_statement(out, program, item, depth);
        break;
    case MD_PARALLEL_SUM:
        parallel_sum(out, program, item, depth);
        break;
    case MD_RETURN: {
        Value result = evaluate(out, program, item->value.expression, depth);
        indent(out, depth);
        put(out, "return ");
        value(out, program, result);
        put(out, ";\n");
        break;
    }
    case MD_BREAK:
        indent(out, depth);
        put(out, "break;\n");
        break;
    case MD_CONTINUE:
        indent(out, depth);
        put(out, "continue;\n");
        break;
    case MD_PASS:
        indent(out, depth);
        put(out, ";\n");
        break;
    }
}

static void block(Emitter *out, const MdProgram *program, MdBlock body, unsigned depth) {
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        statement(out, program, &program->statements[i], depth);
    }
}

static void function_signature(Emitter *out, const MdProgram *program, const MdFunction *function) {
    put(out, type_name(function->type));
    put(out, " ");
    function_name(out, function);
    put(out, "(");
    if (!function->parameter_count) put(out, "void");
    for (size_t i = 0; i < function->parameter_count; ++i) {
        if (i) put(out, ", ");
        const MdVariable *variable = &program->variables[function->first_parameter + i];
        put(out, type_name(variable->type));
        put(out, " ");
        identifier(out, variable);
    }
    put(out, ")");
}

static void emit_float_text(Emitter *out) {
    put(out,
             "/* SPDX-License-Identifier: MIT. Copyright (c) 2026 The Algodown authors. */\n"
             "/* Moves the last digit of a \"%.*e\" string by step (+1 or -1), carrying; false if that leaves the form. */\n"
             "static bool md_nudge_digit(char *buf, int step) {\n"
             "    char *first = buf[0] == '-' ? buf + 1 : buf;\n"
             "    char *p = strchr(buf, 'e') - 1;\n"
             "    for (;;) {\n"
             "        if (p < first) return false;\n"
             "        if (*p == '.') --p;\n"
             "        if (p < first) return false;\n"
             "        int digit = *p - '0' + step;\n"
             "        if (digit >= 0 && digit <= 9) {\n"
             "            *p = (char)('0' + digit);\n"
             "            break;\n"
             "        }\n"
             "        *p = step > 0 ? '0' : '9';\n"
             "        --p;\n"
             "    }\n"
             "    return *first != '0';\n"
             "}\n\n"
             "/* Format the shortest decimal that rounds back to the same binary64 value. Next to a power of two the\n"
             " * correctly rounded digits can miss while their neighbour one unit away reads back. */\n"
             "static const char *md_float_text(char out[64], double v) {\n"
             "    if (isnan(v)) return \"nan\";\n"
             "    if (isinf(v)) return v > 0 ? \"inf\" : \"-inf\";\n"
             "    if (v == 0) return signbit(v) ? \"-0.0\" : \"0.0\";\n"
             "    char buf[64];\n"
             "    for (int p = 1; p <= 17; p++) {\n"
             "        snprintf(buf, sizeof buf, \"%.*e\", p - 1, v);\n"
             "        if (strtod(buf, NULL) == v) break;\n"
             "        char up[64], down[64];\n"
             "        memcpy(up, buf, sizeof buf);\n"
             "        memcpy(down, buf, sizeof buf);\n"
             "        if (md_nudge_digit(up, 1) && strtod(up, NULL) == v) {\n"
             "            memcpy(buf, up, sizeof buf);\n"
             "            break;\n"
             "        }\n"
             "        if (md_nudge_digit(down, -1) && strtod(down, NULL) == v) {\n"
             "            memcpy(buf, down, sizeof buf);\n"
             "            break;\n"
             "        }\n"
             "    }\n"
             "    const char* s = buf;\n"
             "    bool neg = *s == '-';\n"
             "    if (neg) s++;\n"
             "    char digits[32];\n"
             "    int n = 0;\n"
             "    const char* e = strchr(s, 'e');\n"
             "    for (const char* c = s; c < e; c++)\n"
             "        if (*c != '.') digits[n++] = *c;\n"
             "    while (n > 1 && digits[n - 1] == '0') n--;\n"
             "    int decpt = atoi(e + 1) + 1;\n"
             "    int k = 0;\n"
             "    if (neg) out[k++] = '-';\n"
             "    if (-4 < decpt && decpt <= 16) {\n"
             "        if (decpt <= 0) {\n"
             "            out[k++] = '0';\n"
             "            out[k++] = '.';\n"
             "            for (int i = 0; i < -decpt; i++) out[k++] = '0';\n"
             "            for (int i = 0; i < n; i++) out[k++] = digits[i];\n"
             "        } else if (decpt >= n) {\n"
             "            for (int i = 0; i < n; i++) out[k++] = digits[i];\n"
             "            for (int i = 0; i < decpt - n; i++) out[k++] = '0';\n"
             "            out[k++] = '.';\n"
             "            out[k++] = '0';\n"
             "        } else {\n"
             "            for (int i = 0; i < decpt; i++) out[k++] = digits[i];\n"
             "            out[k++] = '.';\n"
             "            for (int i = decpt; i < n; i++) out[k++] = digits[i];\n"
             "        }\n"
             "    } else {\n"
             "        out[k++] = digits[0];\n"
             "        if (n > 1) {\n"
             "            out[k++] = '.';\n"
             "            for (int i = 1; i < n; i++) out[k++] = digits[i];\n"
             "        }\n"
             "        int x = decpt - 1;\n"
             "        k += snprintf(out + k, 64 - (size_t)k, \"e%c%02d\", x < 0 ? '-' : '+', x < 0 ? -x : x);\n"
             "    }\n"
             "    out[k] = '\\0';\n"
             "    return out;\n"
             "}\n"
             "\n");
}

static void runtime(Emitter *out, const MdProgram *program) {
    bool signed_math = false, divide = false, modulo = false, range = false, parallel = false, failure = false;
    bool length = false, utf8_char = false, utf8_byte = false, concat = false, repeat = false, power = false;
    bool float_divide = false, float_floor = false, float_modulo = false, float_print = false;
    bool int_string = false, float_string = false, int_abs = false, round_int = false, round_to = false;
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        MdExprKind kind = expr->kind;
        signed_math |= expr->type == MD_INT &&
            (kind == MD_NEGATE || kind == MD_ADD || kind == MD_SUBTRACT || kind == MD_MULTIPLY);
        divide |= kind == MD_FLOOR_DIVIDE && expr->type == MD_INT;
        modulo |= kind == MD_MODULO && expr->type == MD_INT;
        float_divide |= kind == MD_DIVIDE;
        float_floor |= kind == MD_FLOOR_DIVIDE && expr->type == MD_FLOAT;
        float_modulo |= kind == MD_MODULO && expr->type == MD_FLOAT;
        length |= kind == MD_LENGTH;
        utf8_byte |= kind == MD_UTF8_BYTE;
        utf8_char |= kind == MD_UTF8_CHAR;
        failure |= kind == MD_FAILURE;
        concat |= kind == MD_CONCAT;
        repeat |= kind == MD_REPEAT;
        power |= kind == MD_POWER;
        int_abs |= kind == MD_ABS && expr->type == MD_INT;
        round_int |= kind == MD_ROUND_INT;
        round_to |= kind == MD_ROUND_TO;
        if (kind == MD_TO_TEXT) {
            MdType from = program->expressions[expr->value.operands.left].type;
            int_string |= from == MD_INT;
            float_string |= from == MD_FLOAT;
        }
    }
    for (size_t i = 0; i < program->statement_count; ++i) {
        const MdStatement *statement = &program->statements[i];
        range |= statement->kind == MD_RANGE;
        parallel |= statement->kind == MD_PARALLEL_SUM;
        if (statement->kind != MD_PRINT) continue;
        for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            float_print |= program->expressions[program->arguments[a].expression].type == MD_FLOAT;
        }
    }
    if (parallel) put(out, "#if defined(_OPENMP) && _OPENMP >= 200805\n#include <omp.h>\n#endif\n\n");
    if (signed_math || power || int_abs || parallel) {
        put(out, "/* Convert the wrapped unsigned result without signed overflow. */\n"
                  "static int64_t md_signed(uint64_t value) {\n"
                  "    if (value <= INT64_MAX) return (int64_t)value;\n"
                  "    return INT64_MIN + (int64_t)(value - (UINT64_C(1) << 63));\n"
                  "}\n\n");
    }
    bool allocate_text = concat || repeat || int_string || float_string || utf8_char;
    if (divide || modulo || range || parallel || allocate_text || power || float_divide || float_floor ||
        float_modulo || round_int || round_to || failure) {
#ifdef ALGODOWN_EMIT_CPP
        put(out, "[[noreturn]] static void md_failure(const char *message) {\n");
#else
        put(out, "static _Noreturn void md_failure(const char *message) {\n");
#endif
        put(out,
                  "    fprintf(stderr, \"error: %s\\n\", message);\n"
                  "    exit(EXIT_FAILURE);\n"
                  "}\n\n");
    }
    if (parallel) {
        put(out, "static uint64_t md_range_size(int64_t start, int64_t stop, int64_t step) {\n"
                 "    if (!step) md_failure(\"range() step must not be zero\");\n"
                 "    if (step > 0) {\n"
                 "        if (start >= stop) return 0;\n"
                 "        return 1 + ((uint64_t)stop - (uint64_t)start - 1) / (uint64_t)step;\n"
                 "    }\n"
                 "    if (start <= stop) return 0;\n"
                 "    return 1 + ((uint64_t)start - (uint64_t)stop - 1) / (UINT64_C(0) - (uint64_t)step);\n"
                 "}\n\n");
    }
    if (int_abs) {
        put(out, "static int64_t md_int_abs(int64_t value) {\n"
                 "    return value < 0 ? md_signed(UINT64_C(0) - (uint64_t)value) : value;\n"
                 "}\n\n");
    }
    if (round_int) {
        put(out, "static int64_t md_round_int(double value) {\n"
                 "    double rounded = nearbyint(value);\n"
                 "    if (!(rounded >= -0x1p63 && rounded < 0x1p63)) md_failure(\"cannot convert float to int\");\n"
                 "    return (int64_t)rounded;\n"
                 "}\n\n");
    }
    if (round_to) {
        put(out, "static double md_round_to(double value, int64_t digits) {\n"
                 "    if (digits < 0 || digits > 100) md_failure(\"round precision must be between 0 and 100\");\n"
                 "    if (!isfinite(value)) return value;\n"
                 "    char buffer[416];\n"
                 "    snprintf(buffer, sizeof(buffer), \"%.*f\", (int)digits, value);\n"
                 "    return strtod(buffer, NULL);\n"
                 "}\n\n");
    }
    if (divide) {
        put(out, "static int64_t md_floor_divide(int64_t a, int64_t b) {\n"
                  "    if (!b) md_failure(\"integer division by zero\");\n"
                  "    if (a == INT64_MIN && b == -1) return INT64_MIN;\n"
                  "    int64_t q = a / b, r = a % b;\n"
                  "    return r && (r < 0) != (b < 0) ? q - 1 : q;\n"
                  "}\n\n");
    }
    if (modulo) {
        put(out, "static int64_t md_modulo(int64_t a, int64_t b) {\n"
                  "    if (!b) md_failure(\"integer modulo by zero\");\n"
                  "    if (a == INT64_MIN && b == -1) return 0;\n"
                  "    int64_t r = a % b;\n"
                  "    return r && (r < 0) != (b < 0) ? r + b : r;\n"
                  "}\n\n");
    }
    if (float_divide) {
        put(out, "static double md_float_divide(double a, double b) {\n"
                 "    if (!b) md_failure(\"float division by zero\");\n"
                 "    return a / b;\n"
                 "}\n\n");
    }
    if (float_floor) {
        put(out, "static double md_float_floor(double a, double b) {\n"
                 "    if (!b) md_failure(\"float floor division by zero\");\n"
                 "    double remainder = fmod(a, b);\n"
                 "    double quotient = (a - remainder) / b;\n"
                 "    if (remainder && (remainder < 0) != (b < 0)) quotient -= 1;\n"
                 "    if (!quotient) return copysign(0.0, a / b);\n"
                 "    double result = floor(quotient);\n"
                 "    return quotient - result > 0.5 ? result + 1 : result;\n"
                 "}\n\n");
    }
    if (float_modulo) {
        put(out, "static double md_float_modulo(double a, double b) {\n"
                 "    if (!b) md_failure(\"float modulo by zero\");\n"
                 "    double remainder = fmod(a, b);\n"
                 "    if (!remainder) return copysign(0.0, b);\n"
                 "    return (remainder < 0) != (b < 0) ? remainder + b : remainder;\n"
                 "}\n\n");
    }
    if (float_print || float_string) emit_float_text(out);
    if (float_print) {
        put(out, "static void md_print_float(double value) {\n"
                 "    char buffer[64];\n"
                 "    fputs(md_float_text(buffer, value), stdout);\n"
                 "}\n\n");
    }
    if (range) {
        put(out, "static int64_t md_range_next(int64_t position, int64_t step, int64_t stop) {\n"
                  "    if ((step > 0 && position > INT64_MAX - step) ||\n"
                  "        (step < 0 && position < INT64_MIN - step)) return stop;\n"
                  "    return position + step;\n"
                  "}\n\n");
    }
    if (power) {
        put(out, "static int64_t md_power(int64_t base, int64_t exponent) {\n"
                 "    if (exponent < 0) md_failure(\"negative exponent for an int power\");\n"
                 "    uint64_t result = 1, factor = (uint64_t)base;\n"
                 "    while (exponent) {\n"
                 "        if (exponent & 1) result *= factor;\n"
                 "        exponent >>= 1;\n"
                 "        if (exponent) factor *= factor;\n"
                 "    }\n"
                 "    return md_signed(result);\n"
                 "}\n\n");
    }
    if (length) {
        put(out, "/* Input and generated text are UTF-8; continuation bytes do not start a character. */\n"
                 "static int64_t md_text_length(const char *text) {\n"
                 "    int64_t length = 0;\n"
                 "    for (; *text; ++text) if (((unsigned char)*text & 0xC0) != 0x80) ++length;\n"
                 "    return length;\n"
                 "}\n\n");
    }
    if (utf8_byte) {
        put(out, "static int64_t md_utf8_byte(const char *text, int64_t offset) {\n"
                 "    if (offset < 0 || (uint64_t)offset >= strlen(text)) return -1;\n"
                 "    return (unsigned char)text[offset];\n"
                 "}\n\n");
    }
    if (allocate_text) {
        put(out, "/* Keep immutable text alive until the generated program exits. */\n"
                 "typedef struct MdTextAllocation { struct MdTextAllocation *next; } MdTextAllocation;\n"
                 "static MdTextAllocation *md_text_allocations;\n"
                 "static void md_text_cleanup(void) {\n"
                 "    while (md_text_allocations) {\n"
                 "        MdTextAllocation *node = md_text_allocations;\n"
                 "        md_text_allocations = node->next;\n"
                 "        free(node);\n"
                 "    }\n"
                 "}\n"
                 "static char *md_text_allocate(size_t size) {\n"
                 "    if (size >= SIZE_MAX - sizeof(MdTextAllocation)) md_failure(\"text is too long\");\n"
                 "    if (!md_text_allocations && atexit(md_text_cleanup) != 0) md_failure(\"cannot register text cleanup\");\n"
                 "    MdTextAllocation *node = (MdTextAllocation *)malloc(sizeof(*node) + size + 1);\n"
                 "    if (!node) md_failure(\"out of memory\");\n"
                 "    node->next = md_text_allocations;\n"
                 "    md_text_allocations = node;\n"
                 "    return (char *)(node + 1);\n"
                 "}\n\n");
    }
    if (utf8_char) {
        put(out, "static const char *md_utf8_char(int64_t code) {\n"
                 "    if (code <= 0 || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return \"\";\n"
                 "    unsigned width = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;\n"
                 "    const unsigned prefix[] = {0, 0, 0xc0, 0xe0, 0xf0};\n"
                 "    char *text = md_text_allocate(width);\n"
                 "    text[width] = 0;\n"
                 "    for (unsigned i = width - 1; i > 0; --i) {\n"
                 "        text[i] = (char)(0x80 | (code & 63));\n"
                 "        code >>= 6;\n"
                 "    }\n"
                 "    text[0] = (char)(prefix[width] | (unsigned)code);\n"
                 "    return text;\n"
                 "}\n\n");
    }
    if (int_string) {
        put(out, "static const char *md_int_string(int64_t value) {\n"
                 "    char buffer[32];\n"
                 "    size_t size = (size_t)snprintf(buffer, sizeof(buffer), \"%\" PRId64, value);\n"
                 "    char *result = md_text_allocate(size);\n"
                 "    memcpy(result, buffer, size + 1);\n"
                 "    return result;\n"
                 "}\n\n");
    }
    if (float_string) {
        put(out, "static const char *md_float_string(double value) {\n"
                 "    char buffer[64];\n"
                 "    const char *text = md_float_text(buffer, value);\n"
                 "    size_t size = strlen(text);\n"
                 "    char *result = md_text_allocate(size);\n"
                 "    memcpy(result, text, size + 1);\n"
                 "    return result;\n"
                 "}\n\n");
    }
    if (concat) {
        put(out, "static const char *md_text_concat(const char *left, const char *right) {\n"
                 "    size_t a = strlen(left), b = strlen(right);\n"
                 "    if (b >= SIZE_MAX - a) md_failure(\"text is too long\");\n"
                 "    char *result = md_text_allocate(a + b);\n"
                 "    memcpy(result, left, a);\n"
                 "    memcpy(result + a, right, b + 1);\n"
                 "    return result;\n"
                 "}\n\n");
    }
    if (repeat) {
        put(out, "static const char *md_text_repeat(const char *text, int64_t count) {\n"
                 "    size_t width = strlen(text);\n"
                 "    if (count <= 0 || !width) return \"\";\n"
                 "    if ((uint64_t)count > (SIZE_MAX - 1) / width) md_failure(\"text is too long\");\n"
                 "    size_t size = width * (size_t)count;\n"
                 "    char *result = md_text_allocate(size);\n"
                 "    for (size_t i = 0; i < size; i += width) memcpy(result + i, text, width);\n"
                 "    result[size] = '\\0';\n"
                 "    return result;\n"
                 "}\n\n");
    }
}

static bool emit_program(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    size_t variables = program->variable_count ? program->variable_count : 1;
    bool *reads = calloc(variables, sizeof(*reads));
    if (!reads) return false;
    Emitter out = {.write = write, .output = output, .ok = true, .read_variables = reads};
    source_ref(&out, program, 0);
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        if (expr->kind == MD_VARIABLE) {
            if (expr->value.variable >= program->variable_count) {
                free(reads);
                return false;
            }
            reads[expr->value.variable] = true;
        }
    }
    put(&out, "/* Generated by Markdown Code. */\n");
#ifdef ALGODOWN_EMIT_OBJC
    put(&out, "#import <Foundation/Foundation.h>\n");
#endif
    put(&out, "#include <inttypes.h>\n#include <limits.h>\n#include <math.h>\n#include <stdbool.h>\n#include <stdio.h>\n"
              "#include <stdlib.h>\n#include <string.h>\n"
              "#if defined(_WIN32)\n#include <fcntl.h>\n#include <io.h>\n#endif\n\n");
    runtime(&out, program);
    for (size_t i = program->constants.first; i < program->constants.past; ++i) {
        source_ref(&out, program, program->statements[i].line);
        size_t index = program->statements[i].value.assignment.variable;
        const MdVariable *variable = &program->variables[index];
        put(&out, "static ");
        put(&out, type_name(variable->type));
        put(&out, " ");
        identifier(&out, variable);
        put(&out, ";\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        function_signature(&out, program, &program->functions[i]);
        put(&out, ";\n");
    }
    if (program->function_count) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        source_ref(&out, program, function->line);
        function_signature(&out, program, function);
        put(&out, " {\n");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            mark_unused(&out, program, function->first_parameter + j, 1);
        }
        block(&out, program, function->body, 1);
        put(&out, "}\n\n");
    }
    put(&out, "int main(void) {\n"
              "#if defined(_WIN32)\n    _setmode(_fileno(stdout), _O_BINARY);\n#endif\n");
#ifdef ALGODOWN_EMIT_OBJC
    /* Objective-C programs run inside an autorelease pool. */
    unsigned depth = 2;
    put(&out, "    @autoreleasepool {\n");
#else
    unsigned depth = 1;
#endif
    for (size_t i = program->constants.first; i < program->constants.past; ++i) {
        source_ref(&out, program, program->statements[i].line);
        MdStatement initialization = program->statements[i];
        initialization.kind = MD_ASSIGN;
        assignment(&out, program, &initialization, depth);
    }
    block(&out, program, program->main, depth);
#ifdef ALGODOWN_EMIT_OBJC
    put(&out, "    }\n");
#endif
    put(&out, "    return 0;\n}\n");
    free(reads);
    return out.ok;
}

/* shader.c includes this file for the C program beside its shaders and exports its own generator. */
#ifndef ALGODOWN_C_EMBEDDED
ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
#ifdef ALGODOWN_EMIT_CPP
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "cpp", ".cpp", emit, true, true};
#elif defined(ALGODOWN_EMIT_OBJC)
    /* clang ships without OpenMP on macOS, so Objective-C keeps parallel_range for C and C++. */
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "objc", ".m", emit, true, false};
#else
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "c", ".c", emit, true, true};
#endif
    return &generator;
}
#endif
