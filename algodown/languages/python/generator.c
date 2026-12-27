#include "../../core/generator.h"
#include "../../core/util.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    MdWrite write;
    void *output;
    bool ok;
} Emitter;

static void put(Emitter *out, const char *text) {
    if (out->ok) out->ok = out->write(out->output, text, strlen(text));
}

static void indent(Emitter *out, unsigned depth) {
    for (unsigned i = 0; i < depth; ++i) put(out, "    ");
}

static void identifier(Emitter *out, const MdProgram *program, size_t index) {
    char suffix[32];
    snprintf(suffix, sizeof(suffix), "_%zu", index);
    put(out, "md_var_");
    put(out, program->variables[index].name);
    put(out, suffix);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

static void string(Emitter *out, const char *value) {
    put(out, "\"");
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
        switch (*p) {
        case '\\': put(out, "\\\\"); break;
        case '"': put(out, "\\\""); break;
        case '\n': put(out, "\\n"); break;
        case '\r': put(out, "\\r"); break;
        case '\t': put(out, "\\t"); break;
        default:
            if (*p >= 32 && *p != 127) {
                char byte[] = {(char)*p, '\0'};
                put(out, byte);
            } else {
                char escape[5];
                snprintf(escape, sizeof(escape), "\\x%02x", (unsigned)*p);
                put(out, escape);
            }
        }
    }
    put(out, "\"");
}

static void expression(Emitter *out, const MdProgram *program, size_t index);

static void arguments(Emitter *out, const MdProgram *program, size_t first) {
    for (size_t i = first; i != SIZE_MAX; i = program->arguments[i].next) {
        if (i != first) put(out, ", ");
        expression(out, program, program->arguments[i].expression);
    }
}

static const char *binary_operator(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: case MD_CONCAT: return " + ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: case MD_REPEAT: return " * ";
    case MD_FLOOR_DIVIDE: return " // ";
    case MD_DIVIDE: return " / ";
    case MD_MODULO: return " % ";
    case MD_EQUAL: return " == ";
    case MD_NOT_EQUAL: return " != ";
    case MD_LESS: return " < ";
    case MD_LESS_EQUAL: return " <= ";
    case MD_GREATER: return " > ";
    case MD_GREATER_EQUAL: return " >= ";
    case MD_AND: return " and ";
    case MD_OR: return " or ";
    default: return NULL;
    }
}

static void expression(Emitter *out, const MdProgram *program, size_t index) {
    const MdExpr *expr = &program->expressions[index];
    switch (expr->kind) {
    case MD_BIND:
        put(out, "(lambda ");
        identifier(out, program, expr->value.binding.variable);
        put(out, ": ");
        expression(out, program, expr->value.binding.body);
        put(out, ")(");
        expression(out, program, expr->value.binding.initializer);
        put(out, ")");
        break;
    case MD_INTEGER: {
        char literal[32];
        snprintf(literal, sizeof(literal), "%" PRId64, expr->value.integer);
        put(out, literal);
        break;
    }
    case MD_FLOAT_LITERAL: {
        char literal[80];
        snprintf(literal, sizeof(literal), "float.fromhex(\"%s\")", md_hex_float(expr->value.floating).text);
        put(out, literal);
        break;
    }
    case MD_TO_FLOAT: case MD_TO_TEXT:
        put(out, expr->kind == MD_TO_FLOAT ? "float(" : "str(");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_BOOLEAN:
        put(out, expr->value.boolean ? "True" : "False");
        break;
    case MD_STRING:
        string(out, expr->value.text);
        break;
    case MD_VARIABLE:
        identifier(out, program, expr->value.variable);
        break;
    case MD_CALL:
        function_name(out, &program->functions[expr->value.call.function]);
        put(out, "(");
        arguments(out, program, expr->value.call.first_argument);
        put(out, ")");
        break;
    case MD_FAILURE:
        put(out, "mdAbort(");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "md_utf8_char(");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "md_utf8_byte(");
        expression(out, program, expr->value.operands.left);
        put(out, ", ");
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_LENGTH:
        put(out, "len(");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_ABS: case MD_ROUND_INT:
        put(out, expr->kind == MD_ABS ? "abs(" : "md_round_int(");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_MIN: case MD_MAX: case MD_ROUND_TO:
        if (expr->kind == MD_MIN) put(out, "min(");
        else put(out, expr->kind == MD_MAX ? "max(" : "md_round_to(");
        expression(out, program, expr->value.operands.left);
        put(out, ", ");
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_POWER:
        put(out, "md_power(");
        expression(out, program, expr->value.operands.left);
        put(out, ", ");
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_NEGATE: case MD_NOT:
        put(out, expr->kind == MD_NEGATE ? "(-" : "(not ");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    default: {
        const char *op = binary_operator(expr->kind);
        if (!op) {
            out->ok = false;
            return;
        }
        put(out, "(");
        expression(out, program, expr->value.operands.left);
        put(out, op);
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    }
    }
}

#define MD_SOURCE_COMMENT "#"
#include "../../core/scalar_source.h"

static void block(Emitter *out, const MdProgram *program, MdBlock body, unsigned depth) {
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent(out, depth);
        source_ref(out, program, statement->line);
        indent(out, depth);
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN:
            identifier(out, program, statement->value.assignment.variable);
            put(out, " = ");
            expression(out, program, statement->value.assignment.expression);
            put(out, "\n");
            break;
        case MD_PRINT:
            put(out, "print(");
            arguments(out, program, statement->value.first_argument);
            put(out, ")\n");
            break;
        case MD_IF: case MD_WHILE:
            put(out, statement->kind == MD_IF ? "if " : "while ");
            expression(out, program, statement->value.branch.condition);
            put(out, ":\n");
            block(out, program, statement->value.branch.body, depth + 1);
            if (statement->value.branch.alternate.first != statement->value.branch.alternate.past) {
                indent(out, depth);
                put(out, "else:\n");
                block(out, program, statement->value.branch.alternate, depth + 1);
            }
            break;
        case MD_RANGE:
            put(out, "for ");
            identifier(out, program, statement->value.range.variable);
            put(out, " in range(");
            expression(out, program, statement->value.range.start);
            put(out, ", ");
            expression(out, program, statement->value.range.stop);
            put(out, ", ");
            expression(out, program, statement->value.range.step);
            put(out, "):\n");
            block(out, program, statement->value.range.body, depth + 1);
            break;
        case MD_RETURN:
            put(out, "return ");
            expression(out, program, statement->value.expression);
            put(out, "\n");
            break;
        case MD_BREAK: put(out, "break\n"); break;
        case MD_CONTINUE: put(out, "continue\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        case MD_PASS: put(out, "pass\n"); break;
        }
    }
}

static bool emit_program(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, true};
    source_ref(&out, program, 0);
    put(&out, "# Generated by Markdown Code.\n\n");
    bool failure_expr = false, utf8_char = false, utf8_byte = false, power = false, round_int = false, round_to = false;
    for (size_t i = 0; i < program->expression_count; ++i) {
        utf8_byte |= program->expressions[i].kind == MD_UTF8_BYTE;
        utf8_char |= program->expressions[i].kind == MD_UTF8_CHAR;
        failure_expr |= program->expressions[i].kind == MD_FAILURE;
        power |= program->expressions[i].kind == MD_POWER;
        round_int |= program->expressions[i].kind == MD_ROUND_INT;
        round_to |= program->expressions[i].kind == MD_ROUND_TO;
    }
    if (failure_expr) {
        put(&out, "def mdAbort(message):\n"
                 "    raise SystemExit(message)\n"
                 "\n");
    }
    if (utf8_char) {
        put(&out, "def md_utf8_char(code):\n"
                 "    return chr(code) if 0 < code <= 0x10ffff and not 0xd800 <= code <= 0xdfff else \"\"\n"
                 "\n");
    }
    if (utf8_byte) {
        put(&out, "def md_utf8_byte(text, offset):\n"
                 "    data = text.encode(\"utf-8\")\n"
                 "    return data[offset] if 0 <= offset < len(data) else -1\n"
                 "\n");
    }
    if (power) {
        put(&out, "def md_power(base, exponent):\n"
                  "    if exponent < 0:\n"
                  "        raise ValueError(\"negative exponent for an int power\")\n"
                  "    return base ** exponent\n\n");
    }
    if (round_int) {
        put(&out, "def md_round_int(value):\n"
                  "    if not -(1 << 63) <= value < (1 << 63):\n"
                  "        raise ValueError(\"cannot convert float to int\")\n"
                  "    return round(value)\n\n");
    }
    if (round_to) {
        put(&out, "def md_round_to(value, digits):\n"
                  "    if not 0 <= digits <= 100:\n"
                  "        raise ValueError(\"round precision must be between 0 and 100\")\n"
                  "    return round(value, digits)\n\n");
    }
    block(&out, program, program->constants, 0);
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        source_ref(&out, program, function->line);
        put(&out, "def ");
        function_name(&out, function);
        put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            if (j) put(&out, ", ");
            identifier(&out, program, function->first_parameter + j);
        }
        put(&out, "):\n");
        block(&out, program, function->body, 1);
        put(&out, "\n");
    }
    put(&out, "def main():\n");
    block(&out, program, program->main, 1);
    put(&out, "\nif __name__ == \"__main__\":\n"
              "    try:\n"
              "        main()\n"
              "    except (ArithmeticError, ValueError) as error:\n"
              "        raise SystemExit(f\"error: {error}\") from None\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "python", ".py", emit, true, false};
    return &generator;
}
