#include "../../core/generator.h"
#include "../../core/scalar_stop.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    MdWrite write;
    void *output;
    const MdProgram *program;
    bool ok;
} Emitter;

static void put(Emitter *out, const char *text) {
    if (out->ok) out->ok = out->write(out->output, text, strlen(text));
}

static void indent(Emitter *out, unsigned depth) {
    for (unsigned i = 0; i < depth; ++i) put(out, "  ");
}

static void variable(Emitter *out, size_t index) {
    char suffix[32];
    bool constant = out->program->constants.first != out->program->constants.past &&
        index >= out->program->statements[out->program->constants.first].value.assignment.variable &&
        index <= out->program->statements[out->program->constants.past - 1].value.assignment.variable;
    snprintf(suffix, sizeof(suffix), "_%zu", index);
    put(out, constant ? "MdConstant_" : "md_var_");
    put(out, out->program->variables[index].name);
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
        case '#': put(out, "\\#"); break;
        case '\n': put(out, "\\n"); break;
        case '\r': put(out, "\\r"); break;
        case '\t': put(out, "\\t"); break;
        default:
            if (*p < 32 || *p == 127) {
                char escape[5];
                snprintf(escape, sizeof(escape), "\\x%02x", (unsigned)*p);
                put(out, escape);
            } else {
                char byte[] = {(char)*p, '\0'};
                put(out, byte);
            }
        }
    }
    put(out, "\"");
}

static void expression(Emitter *out, size_t index);

static void text_expression(Emitter *out, size_t index) {
    switch (out->program->expressions[index].type) {
    case MD_INT: put(out, "("); expression(out, index); put(out, ").to_s"); break;
    case MD_FLOAT: put(out, "md_float_text("); expression(out, index); put(out, ")"); break;
    case MD_BOOL: put(out, "("); expression(out, index); put(out, " ? \"True\" : \"False\")"); break;
    case MD_TEXT: expression(out, index); break;
    }
}

static const char *binary_operator(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: case MD_CONCAT: return " + ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: return " * ";
    case MD_EQUAL: return " == ";
    case MD_NOT_EQUAL: return " != ";
    case MD_LESS: return " < ";
    case MD_LESS_EQUAL: return " <= ";
    case MD_GREATER: return " > ";
    case MD_GREATER_EQUAL: return " >= ";
    case MD_AND: return " && ";
    case MD_OR: return " || ";
    default: return NULL;
    }
}

static const char *binary_helper(const MdExpr *expr) {
    switch (expr->kind) {
    case MD_FLOOR_DIVIDE: return expr->type == MD_FLOAT ? "md_float_floor" : "md_int_floor";
    case MD_MODULO: return expr->type == MD_FLOAT ? "md_float_modulo" : "md_int_modulo";
    case MD_DIVIDE: return "md_float_divide";
    case MD_MIN: return "md_min";
    case MD_MAX: return "md_max";
    case MD_POWER: return "md_int_power";
    case MD_REPEAT: return "md_text_repeat";
    case MD_ROUND_TO: return "md_round_to";
    default: return NULL;
    }
}

static void expression(Emitter *out, size_t index) {
    const MdExpr *expr = &out->program->expressions[index];
    switch (expr->kind) {
    case MD_INTEGER: {
        char literal[40];
        snprintf(literal, sizeof(literal), "(%" PRId64 ")", expr->value.integer);
        put(out, literal);
        break;
    }
    case MD_FLOAT_LITERAL: {
        char literal[64];
        snprintf(literal, sizeof(literal), "(\"%.17g\".to_f)", expr->value.floating);
        put(out, literal);
        break;
    }
    case MD_BOOLEAN:
        put(out, expr->value.boolean ? "true" : "false");
        break;
    case MD_STRING:
        string(out, expr->value.text);
        break;
    case MD_VARIABLE:
        variable(out, expr->value.variable);
        break;
    case MD_BIND:
        put(out, "(begin "); variable(out, expr->value.binding.variable);
        put(out, " = "); expression(out, expr->value.binding.initializer);
        put(out, "; "); expression(out, expr->value.binding.body); put(out, "; end)");
        break;
    case MD_CALL: {
        function_name(out, &out->program->functions[expr->value.call.function]); put(out, "(");
        size_t first = expr->value.call.first_argument;
        for (size_t arg = first; arg != SIZE_MAX; arg = out->program->arguments[arg].next) {
            if (arg != first) put(out, ", ");
            expression(out, out->program->arguments[arg].expression);
        }
        put(out, ")");
        break;
    }
    case MD_TO_TEXT:
        text_expression(out, expr->value.operands.left);
        break;
    case MD_FAILURE:
        put(out, "abort(");
        expression(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "md_utf8_char(");
        expression(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "md_utf8_byte(");
        expression(out, expr->value.operands.left);
        put(out, ", ");
        expression(out, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_NEGATE: case MD_NOT: case MD_LENGTH: case MD_TO_FLOAT: case MD_ABS: case MD_ROUND_INT:
        if (expr->kind == MD_ROUND_INT) put(out, "md_round_int");
        put(out, "(");
        if (expr->kind == MD_NOT) put(out, "!");
        if (expr->kind == MD_NEGATE) put(out, "-");
        expression(out, expr->value.operands.left);
        if (expr->kind == MD_LENGTH) put(out, ").length");
        else if (expr->kind == MD_TO_FLOAT) put(out, ").to_f");
        else if (expr->kind == MD_ABS) put(out, ").abs");
        else put(out, ")");
        break;
    default: {
        const char *helper = binary_helper(expr);
        const char *op = binary_operator(expr->kind);
        if (!helper && !op) {
            out->ok = false;
            return;
        }
        if (helper) put(out, helper);
        put(out, "("); expression(out, expr->value.operands.left);
        put(out, helper ? ", " : op); expression(out, expr->value.operands.right); put(out, ")");
        break;
    }
    }
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    for (size_t i = body.first; i < body.past && out->ok; i = out->program->statements[i].next) {
        const MdStatement *statement = &out->program->statements[i];
        indent(out, depth);
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN:
            variable(out, statement->value.assignment.variable); put(out, " = ");
            expression(out, statement->value.assignment.expression); put(out, "\n");
            break;
        case MD_PRINT:
            put(out, "$stdout.write([");
            for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = out->program->arguments[a].next) {
                if (a != statement->value.first_argument) put(out, ", ");
                text_expression(out, out->program->arguments[a].expression);
            }
            put(out, "].join(\" \") + \"\\n\")\n");
            break;
        case MD_IF: case MD_WHILE:
            put(out, statement->kind == MD_IF ? "if " : "while ");
            expression(out, statement->value.branch.condition); put(out, "\n");
            block(out, statement->value.branch.body, depth + 1);
            if (statement->value.branch.alternate.first != statement->value.branch.alternate.past) {
                indent(out, depth); put(out, "else\n");
                block(out, statement->value.branch.alternate, depth + 1);
            }
            indent(out, depth); put(out, "end\n");
            break;
        case MD_RANGE:
            put(out, "md_range("); expression(out, statement->value.range.start);
            put(out, ", "); expression(out, statement->value.range.stop);
            put(out, ", "); expression(out, statement->value.range.step);
            put(out, ") do |"); variable(out, statement->value.range.variable); put(out, "|\n");
            block(out, statement->value.range.body, depth + 1);
            indent(out, depth); put(out, "end\n");
            break;
        case MD_RETURN:
            put(out, "return "); expression(out, statement->value.expression); put(out, "\n");
            break;
        case MD_BREAK: put(out, "break\n"); break;
        case MD_CONTINUE: put(out, "next\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        case MD_PASS: put(out, "# no operation\n"); break;
        }
    }
}

static void runtime(Emitter *out) {
    bool used[MD_FAILURE + 1] = {false};
    bool int_floor = false, int_modulo = false, float_floor = false, float_modulo = false, float_text = false;
    const MdProgram *program = out->program;
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        used[expr->kind] = true;
        int_floor |= expr->kind == MD_FLOOR_DIVIDE && expr->type == MD_INT;
        int_modulo |= expr->kind == MD_MODULO && expr->type == MD_INT;
        float_floor |= expr->kind == MD_FLOOR_DIVIDE && expr->type == MD_FLOAT;
        float_modulo |= expr->kind == MD_MODULO && expr->type == MD_FLOAT;
        float_text |= expr->kind == MD_TO_TEXT && program->expressions[expr->value.operands.left].type == MD_FLOAT;
    }
    bool range = false;
    for (size_t i = 0; i < program->statement_count; ++i) {
        const MdStatement *statement = &program->statements[i];
        range |= statement->kind == MD_RANGE;
        if (statement->kind != MD_PRINT) continue;
        for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            float_text |= program->expressions[program->arguments[a].expression].type == MD_FLOAT;
        }
    }
    if (range) {
        put(out, "def md_range(current, stop, step)\n"
                 "  raise ArgumentError, 'range() step must not be zero' if step == 0\n"
                 "  while step > 0 ? current < stop : current > stop\n"
                 "    yield current\n"
                 "    current += step\n"
                 "  end\n"
                 "end\n\n");
    }
    if (float_text) {
        put(out, "# Float formatting adapted from the Markdown Code runtime (MIT License).\n"
                 "# The '%.*e' text one unit away in its last digit, or nil if the carry leaves the form (a digit more, or a\n"
                 "# leading zero).\n"
                 "def md_nudge_digit(text, step)\n"
                 "  mantissa, exponent = text.split('e')\n"
                 "  digits = mantissa.delete('-.')\n"
                 "  moved = (digits.to_i + step).to_s\n"
                 "  return nil if moved.to_i <= 0 || moved.length != digits.length\n"
                 "  (mantissa.start_with?('-') ? '-' : '') + moved[0] + (moved.length > 1 ? '.' + moved[1..-1] : '') + 'e' + exponent\n"
                 "end\n\n"
                 "# Next to a power of two the correctly rounded digits can miss while their neighbour one unit away reads back.\n"
                 "def md_float_text(v)\n"
                 "  return 'nan' if v.nan?\n"
                 "  return (v > 0 ? 'inf' : '-inf') if v.infinite?\n"
                 "  return (1.0 / v < 0 ? '-0.0' : '0.0') if v.zero?\n"
                 "  scientific = ''\n"
                 "  (0..16).each do |precision|\n"
                 "    scientific = format('%.*e', precision, v)\n"
                 "    break if scientific.to_f == v\n"
                 "    up = md_nudge_digit(scientific, 1)\n"
                 "    down = md_nudge_digit(scientific, -1)\n"
                 "    if up && up.to_f == v\n"
                 "      scientific = up\n"
                 "      break\n"
                 "    end\n"
                 "    if down && down.to_f == v\n"
                 "      scientific = down\n"
                 "      break\n"
                 "    end\n"
                 "  end\n"
                 "  mantissa, exponent = scientific.split('e')\n"
                 "  digits = mantissa.delete('-.').sub(/0+\\z/, '')\n"
                 "  e = exponent.to_i\n"
                 "  point = e + 1\n"
                 "  result = if e < -4 || e >= 16\n"
                 "    fraction = digits.length == 1 ? digits : digits[0] + '.' + digits[1..-1]\n"
                 "    format('%se%+03d', fraction, e)\n"
                 "  elsif point <= 0\n"
                 "    '0.' + '0' * -point + digits\n"
                 "  elsif point >= digits.length\n"
                 "    digits + '0' * (point - digits.length) + '.0'\n"
                 "  else\n"
                 "    digits[0, point] + '.' + digits[point..-1]\n"
                 "  end\n"
                 "  v < 0 ? '-' + result : result\n"
                 "end\n\n");
    }
    if (int_floor) put(out, "def md_int_floor(a, b)\n"
                 "  raise ZeroDivisionError, 'integer division by zero' if b.zero?\n"
                 "  a.div(b)\n"
                 "end\n\n");
    if (int_modulo) put(out, "def md_int_modulo(a, b)\n  a % b\nend\n\n");
    if (used[MD_DIVIDE]) {
        put(out, "def md_float_divide(a, b)\n"
                 "  raise ZeroDivisionError, 'float division by zero' if b.zero?\n"
                 "  a / b\n"
                 "end\n\n");
    }
    if (float_floor) {
        put(out, "def md_float_floor(a, b)\n"
                 "  raise ZeroDivisionError, 'float floor division by zero' if b.zero?\n"
                 "  return Float::NAN if !a.finite? || b.nan?\n"
                 "  r = a.remainder(b)\n"
                 "  q = (a - r) / b\n"
                 "  q -= 1.0 if !r.zero? && (r < 0) != (b < 0)\n"
                 "  return a / b < 0 || 1.0 / (a / b) < 0 ? -0.0 : 0.0 if q.zero?\n"
                 "  return q unless q.finite?\n"
                 "  floor = q.floor.to_f\n"
                 "  q - floor > 0.5 ? floor + 1.0 : floor\n"
                 "end\n\n");
    }
    if (float_modulo) {
        put(out, "def md_float_modulo(a, b)\n"
                 "  raise ZeroDivisionError, 'float modulo by zero' if b.zero?\n"
                 "  return Float::NAN if !a.finite? || b.nan?\n"
                 "  r = a.remainder(b)\n"
                 "  return b < 0 ? -0.0 : 0.0 if r.zero?\n"
                 "  (r < 0) != (b < 0) ? r + b : r\n"
                 "end\n\n");
    }
    if (used[MD_POWER]) {
        put(out, "def md_int_power(a, b)\n"
                 "  raise ArgumentError, 'negative exponent for an int power' if b < 0\n"
                 "  a ** b\n"
                 "end\n\n");
    }
    if (used[MD_REPEAT]) put(out, "def md_text_repeat(value, count)\n  count <= 0 ? '' : value * count\nend\n\n");
    if (used[MD_MIN]) put(out, "def md_min(a, b)\n  b < a ? b : a\nend\n\n");
    if (used[MD_MAX]) put(out, "def md_max(a, b)\n  b > a ? b : a\nend\n\n");
    if (used[MD_ROUND_INT]) {
        put(out, "def md_round_int(value)\n"
                 "  raise RangeError, 'cannot convert float to int' unless value >= -(1 << 63) && value < (1 << 63)\n"
                 "  value.round(half: :even)\n"
                 "end\n\n");
    }
    if (used[MD_ROUND_TO]) {
        put(out, "# Decimal rounding adapted from the Markdown Code runtime (MIT License).\n"
                 "def md_round_to(value, digits)\n"
                 "  raise RangeError, 'round precision must be between 0 and 100' unless (0..100).cover?(digits)\n"
                 "  return value unless value.finite? && !value.zero?\n"
                 "  scaled = value.to_r * 10**digits\n"
                 "  units = scaled.round(half: :even)\n"
                 "  return -0.0 if units.zero? && value < 0\n"
                 "  Rational(units, 10**digits).to_f\n"
                 "end\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true};
    put(&out, "# encoding: utf-8\n# Generated by Markdown Code.\n\n");
    bool utf8_char = false, utf8_byte = false;
    for (size_t i = 0; i < program->expression_count; ++i) {
        utf8_byte |= program->expressions[i].kind == MD_UTF8_BYTE;
        utf8_char |= program->expressions[i].kind == MD_UTF8_CHAR;
    }
    if (utf8_char) {
        put(&out, "def md_utf8_char(code)\n"
                 "  return \"\" if code <= 0 || code > 0x10ffff || (0xd800..0xdfff).cover?(code)\n"
                 "  code.chr(Encoding::UTF_8)\n"
                 "end\n"
                 "\n");
    }
    if (utf8_byte) {
        put(&out, "def md_utf8_byte(text, offset)\n"
                 "  offset < 0 ? -1 : (text.getbyte(offset) || -1)\n"
                 "end\n"
                 "\n");
    }
    runtime(&out);
    block(&out, program->constants, 0);
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, "def "); function_name(&out, function); put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            if (j) put(&out, ", ");
            variable(&out, function->first_parameter + j);
        }
        put(&out, ")\n"); block(&out, function->body, 1); put(&out, "end\n\n");
    }
    put(&out, "def md_main\n");
    block(&out, program->main, 1);
    put(&out, "end\n\n");
    put(&out, md_can_stop(program) ? "begin\n"
                                     "  md_main\n"
                                     "rescue ZeroDivisionError, ArgumentError, RangeError => e\n"
                                     "  abort \"error: #{e.message}\"\n"
                                     "end\n"
                                   : "md_main\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "ruby", ".rb", emit, true, false};
    return &generator;
}
