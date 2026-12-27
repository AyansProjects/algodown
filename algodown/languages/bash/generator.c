#include "../../core/generator.h"
#include "../../core/backend.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime_files.h"

typedef struct {
    MdWrite write;
    void *output;
    size_t next_temp;
    bool ok;
} Emitter;

typedef struct {
    size_t index;
    bool temporary;
} Value;

static void put(Emitter *out, const char *text) {
    if (out->ok) out->ok = out->write(out->output, text, strlen(text));
}

static void indent(Emitter *out, unsigned depth) {
    for (unsigned i = 0; i < depth; ++i) put(out, "    ");
}

static void number(Emitter *out, size_t index) {
    char text[32];
    snprintf(text, sizeof(text), "%zu", index);
    put(out, text);
}

static void named_temp(Emitter *out, const char *prefix, size_t index) {
    put(out, prefix);
    number(out, index);
}

static void variable(Emitter *out, const MdProgram *program, size_t index) {
    put(out, "md_var_");
    put(out, program->variables[index].name);
    put(out, "_");
    number(out, index);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

static void integer(Emitter *out, int64_t value) {
    char text[32];
    snprintf(text, sizeof(text), "%" PRId64, value);
    put(out, text);
}

static void string(Emitter *out, const char *value) {
    put(out, "'");
    for (const char *p = value; *p; ++p) {
        if (*p == '\'') put(out, "'\\''");
        else if (out->ok) out->ok = out->write(out->output, p, 1);
    }
    put(out, "'");
}

static void value(Emitter *out, const MdProgram *program, Value result, bool arithmetic) {
    if (result.temporary) {
        if (!arithmetic) put(out, "\"${");
        named_temp(out, "md_value_", result.index);
        if (!arithmetic) put(out, "}\"");
        return;
    }
    const MdExpr *expr = &program->expressions[result.index];
    switch (expr->kind) {
    case MD_INTEGER: integer(out, expr->value.integer); break;
    case MD_BOOLEAN: put(out, expr->value.boolean ? "1" : "0"); break;
    case MD_STRING: string(out, expr->value.text); break;
    case MD_VARIABLE:
        if (!arithmetic) put(out, "\"${");
        variable(out, program, expr->value.variable);
        if (!arithmetic) put(out, "}\"");
        break;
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

static const char *arithmetic_operator(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: return " + ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: return " * ";
    case MD_EQUAL: return " == ";
    case MD_NOT_EQUAL: return " != ";
    case MD_LESS: return " < ";
    case MD_LESS_EQUAL: return " <= ";
    case MD_GREATER: return " > ";
    case MD_GREATER_EQUAL: return " >= ";
    default: return NULL;
    }
}

static const char *float_operator(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: return "+";
    case MD_SUBTRACT: return "-";
    case MD_MULTIPLY: return "*";
    case MD_DIVIDE: return "/";
    case MD_FLOOR_DIVIDE: return "//";
    case MD_MODULO: return "%";
    case MD_EQUAL: return "==";
    case MD_NOT_EQUAL: return "!=";
    case MD_LESS: return "<";
    case MD_LESS_EQUAL: return "<=";
    case MD_GREATER: return ">";
    case MD_GREATER_EQUAL: return ">=";
    default: return NULL;
    }
}

static void local_value(Emitter *out, size_t result, unsigned depth) {
    indent(out, depth);
    put(out, "local ");
    named_temp(out, "md_value_", result);
    put(out, "=");
}

static void save_return(Emitter *out, size_t result, unsigned depth) {
    local_value(out, result, depth);
    put(out, "\"$md_return\"\n");
}

static void binary_value(Emitter *out, const MdProgram *program, const MdExpr *expr,
                         Value left, Value right, size_t result, unsigned depth) {
    bool floats = program->expressions[expr->value.operands.left].type == MD_FLOAT;
    if (expr->kind == MD_UTF8_BYTE) {
        indent(out, depth);
        put(out, "md_utf8_byte ");
        value(out, program, left, false); put(out, " ");
        value(out, program, right, false); put(out, "\n");
        save_return(out, result, depth);
    } else if (expr->kind == MD_MIN || expr->kind == MD_MAX) {
        bool min = expr->kind == MD_MIN;
        local_value(out, result, depth);
        value(out, program, left, false); put(out, "\n");
        indent(out, depth);
        if (floats) {
            put(out, min ? "md_float '<' " : "md_float '>' ");
            value(out, program, right, false); put(out, " ");
            value(out, program, left, false); put(out, "\n");
            indent(out, depth); put(out, "if (( md_return )); then ");
        } else {
            put(out, "if (( ");
            value(out, program, right, true); put(out, min ? " < " : " > ");
            value(out, program, left, true); put(out, " )); then ");
        }
        named_temp(out, "md_value_", result); put(out, "=");
        value(out, program, right, false); put(out, "; fi\n");
    } else if (expr->kind == MD_ROUND_TO) {
        indent(out, depth);
        put(out, "md_round_to ");
        value(out, program, left, false); put(out, " ");
        value(out, program, right, false); put(out, "\n");
        save_return(out, result, depth);
    } else if (floats) {
        const char *op = float_operator(expr->kind);
        if (!op) {
            out->ok = false;
            return;
        }
        indent(out, depth);
        put(out, "md_float "); string(out, op); put(out, " ");
        value(out, program, left, false); put(out, " ");
        value(out, program, right, false); put(out, "\n");
        save_return(out, result, depth);
    } else if (expr->kind == MD_CONCAT) {
        local_value(out, result, depth);
        value(out, program, left, false);
        value(out, program, right, false);
        put(out, "\n");
    } else if (expr->kind == MD_FLOOR_DIVIDE || expr->kind == MD_MODULO ||
               expr->kind == MD_REPEAT || expr->kind == MD_POWER) {
        indent(out, depth);
        if (expr->kind == MD_FLOOR_DIVIDE) put(out, "md_floor_divide ");
        else if (expr->kind == MD_MODULO) put(out, "md_modulo ");
        else if (expr->kind == MD_REPEAT) put(out, "md_text_repeat ");
        else put(out, "md_power ");
        value(out, program, left, false);
        put(out, " ");
        value(out, program, right, false);
        put(out, "\n");
        save_return(out, result, depth);
    } else if (program->expressions[expr->value.operands.left].type == MD_TEXT) {
        local_value(out, result, depth);
        put(out, "0\n");
        indent(out, depth);
        put(out, "if [[ ");
        value(out, program, left, false);
        put(out, expr->kind == MD_EQUAL ? " == " : " != ");
        value(out, program, right, false);
        put(out, " ]]; then ");
        named_temp(out, "md_value_", result);
        put(out, "=1; fi\n");
    } else {
        const char *operator = arithmetic_operator(expr->kind);
        if (!operator) {
            out->ok = false;
            return;
        }
        local_value(out, result, depth);
        put(out, "$((");
        value(out, program, left, true);
        put(out, operator);
        value(out, program, right, true);
        put(out, "))\n");
    }
}

/* A called function writes its result into md_return. Read it immediately
 * so nested calls and recursion can leave stdout available for print. */
static Value evaluate(Emitter *out, const MdProgram *program, size_t index, unsigned depth) {
    const MdExpr *expr = &program->expressions[index];
    if (expr->kind == MD_INTEGER || expr->kind == MD_BOOLEAN ||
        expr->kind == MD_STRING || expr->kind == MD_VARIABLE) return (Value){index, false};

    if (expr->kind == MD_BIND) {
        Value initial = evaluate(out, program, expr->value.binding.initializer, depth);
        indent(out, depth);
        put(out, "local "); variable(out, program, expr->value.binding.variable); put(out, "=");
        value(out, program, initial, false); put(out, "\n");
        return evaluate(out, program, expr->value.binding.body, depth);
    }

    size_t result = out->next_temp++;
    if (expr->kind == MD_FLOAT_LITERAL) {
        char literal[40];
        snprintf(literal, sizeof(literal), "%.17g", expr->value.floating);
        indent(out, depth);
        put(out, "md_float repr ");
        string(out, literal);
        put(out, "\n");
        save_return(out, result, depth);
        return (Value){result, true};
    }
    if (expr->kind == MD_CALL) {
        size_t count;
        Value *arguments = evaluate_arguments(out, program, expr->value.call.first_argument, depth, &count);
        if (!out->ok) {
            free(arguments);
            return (Value){result, true};
        }
        indent(out, depth);
        function_name(out, &program->functions[expr->value.call.function]);
        for (size_t i = 0; i < count; ++i) {
            put(out, " ");
            value(out, program, arguments[i], false);
        }
        put(out, "\n");
        save_return(out, result, depth);
        free(arguments);
        return (Value){result, true};
    }

    Value left = evaluate(out, program, expr->value.operands.left, depth);
    if (expr->kind == MD_TO_TEXT) {
        if (program->expressions[expr->value.operands.left].type != MD_BOOL) return left;
        local_value(out, result, depth); put(out, "False\n");
        indent(out, depth); put(out, "if (( ");
        value(out, program, left, true); put(out, " )); then ");
        named_temp(out, "md_value_", result); put(out, "=True; fi\n");
    } else if (expr->kind == MD_UTF8_CHAR || expr->kind == MD_FAILURE) {
        indent(out, depth);
        put(out, expr->kind == MD_FAILURE ? "md_failure " : "md_utf8_char ");
        value(out, program, left, false);
        put(out, "\n");
        save_return(out, result, depth);
    } else if (expr->kind == MD_LENGTH) {
        indent(out, depth);
        put(out, "md_text_length ");
        value(out, program, left, false);
        put(out, "\n");
        save_return(out, result, depth);
    } else if (expr->kind == MD_TO_FLOAT || expr->kind == MD_ROUND_INT ||
               (expr->type == MD_FLOAT && (expr->kind == MD_NEGATE || expr->kind == MD_ABS))) {
        indent(out, depth);
        if (expr->kind == MD_TO_FLOAT) put(out, "md_float repr ");
        else if (expr->kind == MD_ROUND_INT) put(out, "md_float round ");
        else put(out, expr->kind == MD_ABS ? "md_float abs " : "md_float neg ");
        value(out, program, left, false);
        put(out, "\n");
        save_return(out, result, depth);
    } else if (expr->kind == MD_ABS) {
        local_value(out, result, depth); put(out, "\"$((");
        value(out, program, left, true); put(out, " < 0 ? 0 - (");
        value(out, program, left, true); put(out, ") : ");
        value(out, program, left, true); put(out, "))\"\n");
    } else if (expr->kind == MD_NEGATE || expr->kind == MD_NOT) {
        local_value(out, result, depth);
        put(out, expr->kind == MD_NEGATE ? "$((0 - " : "$((!");
        value(out, program, left, true);
        put(out, "))\n");
    } else if (expr->kind == MD_AND || expr->kind == MD_OR) {
        local_value(out, result, depth);
        value(out, program, left, false);
        put(out, "\n");
        indent(out, depth);
        put(out, expr->kind == MD_AND ? "if (( " : "if ! (( ");
        named_temp(out, "md_value_", result);
        put(out, " )); then\n");
        Value right = evaluate(out, program, expr->value.operands.right, depth + 1);
        indent(out, depth + 1);
        named_temp(out, "md_value_", result);
        put(out, "=");
        value(out, program, right, false);
        put(out, "\n");
        indent(out, depth);
        put(out, "fi\n");
    } else {
        Value right = evaluate(out, program, expr->value.operands.right, depth);
        binary_value(out, program, expr, left, right, result, depth);
    }
    return (Value){result, true};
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
        indent(out, depth);
        if (i) {
            put(out, "printf ' '\n");
            indent(out, depth);
        }
        if (program->expressions[program->arguments[at].expression].type == MD_BOOL) {
            put(out, "if (( ");
            value(out, program, arguments[i], true);
            put(out, " )); then printf True; else printf False; fi\n");
        } else {
            put(out, "printf '%s' ");
            value(out, program, arguments[i], false);
            put(out, "\n");
        }
        at = program->arguments[at].next;
    }
    free(arguments);
    indent(out, depth);
    put(out, "printf '\\n'\n");
}

static void block(Emitter *out, const MdProgram *program, MdBlock body, unsigned depth);

static void range_statement(Emitter *out, const MdProgram *program, const MdStatement *statement, unsigned depth) {
    Value start = evaluate(out, program, statement->value.range.start, depth);
    Value stop = evaluate(out, program, statement->value.range.stop, depth);
    Value step = evaluate(out, program, statement->value.range.step, depth);
    size_t index = out->next_temp++;

    indent(out, depth);
    put(out, "local ");
    named_temp(out, "md_range_", index);
    put(out, "=");
    value(out, program, start, false);
    put(out, " ");
    named_temp(out, "md_stop_", index);
    put(out, "=");
    value(out, program, stop, false);
    put(out, " ");
    named_temp(out, "md_step_", index);
    put(out, "=");
    value(out, program, step, false);
    put(out, "\n");
    indent(out, depth);
    put(out, "if (( ");
    named_temp(out, "md_step_", index);
    put(out, " == 0 )); then md_failure 'range() step must not be zero'; fi\n");
    indent(out, depth);
    put(out, "while (( "); named_temp(out, "md_step_", index);
    put(out, " > 0 ? "); named_temp(out, "md_range_", index);
    put(out, " < "); named_temp(out, "md_stop_", index);
    put(out, " : "); named_temp(out, "md_range_", index);
    put(out, " > "); named_temp(out, "md_stop_", index);
    put(out, " )); do\n");
    indent(out, depth + 1);
    put(out, "local ");
    variable(out, program, statement->value.range.variable);
    put(out, "=\"$"); named_temp(out, "md_range_", index);
    put(out, "\"\n");
    indent(out, depth + 1);
    put(out, "md_range_next \"$"); named_temp(out, "md_range_", index);
    put(out, "\" \"$"); named_temp(out, "md_step_", index);
    put(out, "\" \"$"); named_temp(out, "md_stop_", index);
    put(out, "\"\n");
    indent(out, depth + 1);
    named_temp(out, "md_range_", index);
    put(out, "=\"$md_return\"\n");
    block(out, program, statement->value.range.body, depth + 1);
    indent(out, depth);
    put(out, "done\n");
}

static void statement(Emitter *out, const MdProgram *program, const MdStatement *item, unsigned depth) {
    switch (item->kind) {
    case MD_DECLARE: case MD_ASSIGN: {
        Value assigned = evaluate(out, program, item->value.assignment.expression, depth);
        indent(out, depth);
        if (item->kind == MD_DECLARE) put(out, "local ");
        variable(out, program, item->value.assignment.variable);
        put(out, "=");
        value(out, program, assigned, false);
        put(out, "\n");
        break;
    }
    case MD_PRINT:
        print_statement(out, program, item, depth);
        break;
    case MD_IF: {
        Value test = evaluate(out, program, item->value.branch.condition, depth);
        indent(out, depth);
        put(out, "if (( ");
        value(out, program, test, true);
        put(out, " )); then\n");
        block(out, program, item->value.branch.body, depth + 1);
        if (item->value.branch.alternate.first != item->value.branch.alternate.past) {
            indent(out, depth);
            put(out, "else\n");
            block(out, program, item->value.branch.alternate, depth + 1);
        }
        indent(out, depth);
        put(out, "fi\n");
        break;
    }
    case MD_WHILE: {
        indent(out, depth);
        put(out, "while :; do\n");
        Value test = evaluate(out, program, item->value.branch.condition, depth + 1);
        indent(out, depth + 1);
        put(out, "if ! (( ");
        value(out, program, test, true);
        put(out, " )); then break; fi\n");
        block(out, program, item->value.branch.body, depth + 1);
        indent(out, depth);
        put(out, "done\n");
        break;
    }
    case MD_RANGE:
        range_statement(out, program, item, depth);
        break;
    case MD_RETURN: {
        Value result = evaluate(out, program, item->value.expression, depth);
        indent(out, depth);
        put(out, "md_return=");
        value(out, program, result, false);
        put(out, "\n");
        indent(out, depth);
        put(out, "return 0\n");
        break;
    }
    case MD_PARALLEL_SUM: out->ok = false; break;
    case MD_BREAK: case MD_CONTINUE: case MD_PASS:
        indent(out, depth);
        put(out, item->kind == MD_BREAK ? "break\n" : item->kind == MD_CONTINUE ? "continue\n" : ":\n");
        break;
    }
}

static void block(Emitter *out, const MdProgram *program, MdBlock body, unsigned depth) {
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        statement(out, program, &program->statements[i], depth);
    }
}

/* The runtime's modules (runtime/mdc_bash_<major>_<minor>.sh). As in mdc.sh, the program uses each one that is not
 * newer than its Bash, oldest first; it is one file, so it carries them all. */
static void modules(Emitter *out) {
    BkModule module;
    for (const BkModule *last = NULL;
         bk_next_module(md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc_bash_", ".sh", last, &module); last = &module) {
        char test[96];
        snprintf(test, sizeof test, "if (( BASH_VERSINFO[0] * 1000 + BASH_VERSINFO[1] >= %d )); then\n",
                 module.major * 1000 + module.minor);
        put(out, test);
        put(out, module.file->text);
        put(out, "fi\n\n");
    }
}

static void runtime(Emitter *out, const MdProgram *program) {
    bool divide = false, modulo = false, range = false, failure = false;
    bool length = false, utf8_byte = false, utf8_char = false, repeat = false, power = false, floats = false, round_to = false;
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        divide |= expr->kind == MD_FLOOR_DIVIDE && expr->type == MD_INT;
        modulo |= expr->kind == MD_MODULO && expr->type == MD_INT;
        length |= expr->kind == MD_LENGTH;
        utf8_byte |= expr->kind == MD_UTF8_BYTE;
        utf8_char |= expr->kind == MD_UTF8_CHAR;
        failure |= expr->kind == MD_FAILURE;
        repeat |= expr->kind == MD_REPEAT;
        power |= expr->kind == MD_POWER;
        floats |= expr->type == MD_FLOAT;
        round_to |= expr->kind == MD_ROUND_TO;
    }
    for (size_t i = 0; i < program->statement_count; ++i) range |= program->statements[i].kind == MD_RANGE;
    if (divide || modulo || range || power || floats || failure) {
        put(out, "md_failure() {\n"
                  "    printf 'error: %s\\n' \"$1\" >&2\n"
                  "    exit 1\n"
                  "}\n\n");
    }
    if (floats) {
        modules(out);
        put(out, "md_float_start() {\n"
                 "    local -x LC_ALL=C\n"
                 "    local -a md_awk=(awk)\n"
                 "    command -v awk >/dev/null || md_failure 'awk is required for floating point'\n"
                 "    if [[ $(awk -W version 2>&1 </dev/null) == *mawk* ]]; then md_awk+=(-W interactive); fi\n"
                 "    _mdc_channel \"${md_awk[@]}\" ");
        string(out, bk_runtime(md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc_float.awk"));
        put(out, " || md_failure 'cannot start awk'\n"
                 "}\n\n"
                 "md_float() {\n"
                 "    [[ -n ${MDC_TO-} ]] || md_float_start\n"
                 "    printf '%s\\n' \"$*\" >&\"$MDC_TO\" || md_failure 'cannot reach awk'\n"
                 "    IFS= read -r md_return <&\"$MDC_FROM\" || md_failure 'the float helper (awk) stopped'\n"
                 "    if [[ $md_return == 'E '* ]]; then md_failure \"${md_return:2}\"; fi\n"
                 "}\n\n");
    }
    if (round_to) {
        put(out, "md_round_to() {\n"
                 "    local digits=\"$2\"\n"
                 "    if (( digits < 0 || digits > 100 )); then md_failure 'round precision must be between 0 and 100'; fi\n"
                 "    md_float roundto \"$1\" \"$2\"\n"
                 "}\n\n");
    }
    if (divide) {
        put(out, "md_floor_divide() {\n"
                  "    local a=\"$1\" b=\"$2\"\n"
                  "    if (( b == 0 )); then md_failure 'integer division by zero'; fi\n"
                  "    if (( a == -9223372036854775807 - 1 && b == -1 )); then md_return=$a; return; fi\n"
                  "    local q=$((a / b)) r=$((a % b))\n"
                  "    md_return=$((r && (r < 0) != (b < 0) ? q - 1 : q))\n"
                  "}\n\n");
    }
    if (modulo) {
        put(out, "md_modulo() {\n"
                  "    local a=\"$1\" b=\"$2\"\n"
                  "    if (( b == 0 )); then md_failure 'integer modulo by zero'; fi\n"
                  "    if (( a == -9223372036854775807 - 1 && b == -1 )); then md_return=0; return; fi\n"
                  "    local r=$((a % b))\n"
                  "    md_return=$((r && (r < 0) != (b < 0) ? r + b : r))\n"
                  "}\n\n");
    }
    if (range) {
        put(out, "md_range_next() {\n"
                  "    local position=\"$1\" step=\"$2\" stop=\"$3\"\n"
                  "    if (( (step > 0 && position > 9223372036854775807 - step) ||\n"
                  "          (step < 0 && position < -9223372036854775807 - 1 - step) )); then\n"
                  "        md_return=$stop\n"
                  "    else\n"
                  "        md_return=$((position + step))\n"
                  "    fi\n"
                  "}\n\n");
    }
    if (power) {
        put(out, "md_power() {\n"
                  "    local base=\"$1\" exponent=\"$2\"\n"
                  "    if (( exponent < 0 )); then md_failure 'negative exponent for an int power'; fi\n"
                  "    md_return=$((base ** exponent))\n"
                  "}\n\n");
    }
    if (utf8_char) {
        put(out, "md_utf8_char() {\n"
                 "    local LC_ALL=C code=\"$1\" width prefix suffix='' byte\n"
                 "    if (( code <= 0 || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff) )); then md_return=''; return; fi\n"
                 "    if (( code < 0x80 )); then width=1; prefix=0\n"
                 "    elif (( code < 0x800 )); then width=2; prefix=0xc0\n"
                 "    elif (( code < 0x10000 )); then width=3; prefix=0xe0\n"
                 "    else width=4; prefix=0xf0; fi\n"
                 "    while (( width > 1 )); do\n"
                 "        printf -v byte '\\\\x%02x' \"$((128 | (code & 63)))\"\n"
                 "        suffix=\"$byte$suffix\"\n"
                 "        code=$((code >> 6)); width=$((width - 1))\n"
                 "    done\n"
                 "    printf -v byte '\\\\x%02x' \"$((prefix | code))\"\n"
                 "    printf -v md_return '%b' \"$byte$suffix\"\n"
                 "}\n\n");
    }
    if (utf8_byte) {
        put(out, "md_utf8_byte() {\n"
                 "    local LC_ALL=C text=\"$1\" offset=\"$2\"\n"
                 "    if (( offset < 0 || offset >= ${#text} )); then md_return=-1; return; fi\n"
                 "    printf -v md_return '%d' \"'${text:offset:1}\"\n"
                 "    md_return=$((md_return & 255))\n"
                 "}\n\n");
    }
    if (length) {
        put(out, "md_text_length() {\n"
                 "    local LC_ALL=C text=\"$1\" count=0 byte i\n"
                 "    for ((i = 0; i < ${#text}; ++i)); do\n"
                 "        printf -v byte '%d' \"'${text:i:1}\"\n"
                 "        if (( (byte & 192) != 128 )); then count=$((count + 1)); fi\n"
                 "    done\n"
                 "    md_return=$count\n"
                 "}\n\n");
    }
    if (repeat) {
        put(out, "md_text_repeat() {\n"
                 "    local text=\"$1\" count=\"$2\"\n"
                 "    md_return=''\n"
                 "    while (( count > 0 )); do\n"
                 "        if (( count & 1 )); then md_return+=\"$text\"; fi\n"
                 "        count=$((count >> 1))\n"
                 "        if (( count > 0 )); then text+=\"$text\"; fi\n"
                 "    done\n"
                 "}\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {.write = write, .output = output, .ok = true};
    put(&out, "#!/usr/bin/env bash\n# Generated by Markdown Code.\nset -u\n\n");
    runtime(&out, program);
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        function_name(&out, function);
        put(&out, "() {\n");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            put(&out, "    local ");
            variable(&out, program, function->first_parameter + j);
            put(&out, "=\"${");
            number(&out, j + 1);
            put(&out, "}\"\n");
        }
        block(&out, program, function->body, 1);
        put(&out, "}\n\n");
    }
    put(&out, "md_main() {\n");
    block(&out, program, program->constants, 1);
    block(&out, program, program->main, 1);
    put(&out, "}\n\nmd_main \"$@\"\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "bash", ".sh", emit, true, false};
    return &generator;
}
