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
    for (unsigned i = 0; i < depth; ++i) put(out, "\t");
}

static void indexed(Emitter *out, const char *prefix, size_t index) {
    char text[32];
    snprintf(text, sizeof(text), "%zu", index);
    put(out, prefix);
    put(out, text);
}

static void variable(Emitter *out, const MdProgram *program, size_t index) {
    put(out, "md_var_");
    put(out, program->variables[index].name);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

static void type(Emitter *out, MdType type) {
    switch (type) {
    case MD_INT: put(out, "int64"); break;
    case MD_FLOAT: put(out, "float64"); break;
    case MD_BOOL: put(out, "bool"); break;
    case MD_TEXT: put(out, "string"); break;
    }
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
    case MD_CONCAT: return " + ";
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

static const char *numeric_function(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: return "mdAdd";
    case MD_SUBTRACT: return "mdSubtract";
    case MD_MULTIPLY: return "mdMultiply";
    case MD_FLOOR_DIVIDE: return "mdFloorDivide";
    case MD_MODULO: return "mdModulo";
    case MD_POWER: return "mdPower";
    case MD_REPEAT: return "mdTextRepeat";
    default: return NULL;
    }
}

static const char *float_operator(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: return " + ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: return " * ";
    default: return NULL;
    }
}

static void expression(Emitter *out, const MdProgram *program, size_t index) {
    const MdExpr *expr = &program->expressions[index];
    switch (expr->kind) {
    case MD_BIND:
        put(out, "func() "); type(out, expr->type);
        put(out, " { ");
        variable(out, program, expr->value.binding.variable);
        put(out, " := ");
        expression(out, program, expr->value.binding.initializer);
        put(out, "; return ");
        expression(out, program, expr->value.binding.body);
        put(out, " }()");
        break;
    case MD_INTEGER: {
        char literal[40];
        snprintf(literal, sizeof(literal), "int64(%" PRId64 ")", expr->value.integer);
        put(out, literal);
        break;
    }
    case MD_FLOAT_LITERAL: {
        char literal[64];
        snprintf(literal, sizeof(literal), "mdFloat(%s)", md_hex_float(expr->value.floating).text);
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
        variable(out, program, expr->value.variable);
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
        put(out, "mdUtf8Char(");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "mdUtf8Byte(");
        expression(out, program, expr->value.operands.left);
        put(out, ", ");
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_LENGTH:
        put(out, "int64(utf8.RuneCountInString(");
        expression(out, program, expr->value.operands.left);
        put(out, "))");
        break;
    case MD_TO_TEXT: {
        MdType from = program->expressions[expr->value.operands.left].type;
        if (from == MD_BOOL) put(out, "mdBoolText(");
        else put(out, from == MD_FLOAT ? "mdFloatText(" : "strconv.FormatInt(");
        expression(out, program, expr->value.operands.left);
        put(out, from == MD_INT ? ", 10)" : ")");
        break;
    }
    case MD_ABS: case MD_ROUND_INT:
        if (expr->kind == MD_ROUND_INT) put(out, "mdRoundInt(");
        else put(out, expr->type == MD_FLOAT ? "math.Abs(" : "mdIntAbs(");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_MIN: case MD_MAX: case MD_ROUND_TO:
        if (expr->kind == MD_MIN) put(out, "mdMin(");
        else put(out, expr->kind == MD_MAX ? "mdMax(" : "mdRoundTo(");
        expression(out, program, expr->value.operands.left);
        put(out, ", ");
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_TO_FLOAT: case MD_NEGATE: case MD_NOT:
        if (expr->kind == MD_TO_FLOAT) put(out, "mdFloat(float64(");
        else if (expr->kind == MD_NOT) put(out, "(!");
        else put(out, expr->type == MD_FLOAT ? "(-" : "mdNegate(");
        expression(out, program, expr->value.operands.left);
        put(out, expr->kind == MD_TO_FLOAT ? "))" : ")");
        break;
    default: {
        const char *numeric = NULL;
        const char *op = binary_operator(expr->kind);
        bool round = false;
        if (expr->type == MD_FLOAT) {
            if (expr->kind == MD_DIVIDE) numeric = "mdFloatDivide";
            else if (expr->kind == MD_FLOOR_DIVIDE) numeric = "mdFloatFloor";
            else if (expr->kind == MD_MODULO) numeric = "mdFloatModulo";
            else {
                op = float_operator(expr->kind);
                round = true;
            }
        } else {
            numeric = numeric_function(expr->kind);
        }
        if (!numeric && !op) {
            out->ok = false;
            return;
        }
        if (numeric) put(out, numeric);
        if (round) put(out, "float64");
        put(out, "(");
        expression(out, program, expr->value.operands.left);
        put(out, numeric ? ", " : op);
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    }
    }
}

#define MD_SOURCE_COMMENT "//"
#include "../../core/scalar_source.h"

static void block(Emitter *out, const MdProgram *program, MdBlock body, unsigned depth);

static void range_statement(Emitter *out, const MdProgram *program, const MdStatement *statement,
                            size_t index, unsigned depth) {
    const char *cursor = "md_cursor_", *stop = "md_stop_", *step = "md_step_";
    indexed(out, cursor, index); put(out, ", ");
    indexed(out, stop, index); put(out, ", ");
    indexed(out, step, index); put(out, " := ");
    expression(out, program, statement->value.range.start); put(out, ", ");
    expression(out, program, statement->value.range.stop); put(out, ", ");
    expression(out, program, statement->value.range.step); put(out, "\n");
    indent(out, depth);
    put(out, "if "); indexed(out, step, index);
    put(out, " == 0 { mdFailure(\"range() step must not be zero\") }\n");
    indent(out, depth);
    put(out, "for ; ("); indexed(out, step, index);
    put(out, " > 0 && "); indexed(out, cursor, index);
    put(out, " < "); indexed(out, stop, index);
    put(out, ") || ("); indexed(out, step, index);
    put(out, " < 0 && "); indexed(out, cursor, index);
    put(out, " > "); indexed(out, stop, index);
    put(out, "); "); indexed(out, cursor, index);
    put(out, " = mdNextRange("); indexed(out, cursor, index); put(out, ", ");
    indexed(out, step, index); put(out, ", ");
    indexed(out, stop, index); put(out, ") {\n");
    indent(out, depth + 1);
    variable(out, program, statement->value.range.variable);
    put(out, " := "); indexed(out, cursor, index); put(out, "\n");
    indent(out, depth + 1);
    put(out, "_ = "); variable(out, program, statement->value.range.variable); put(out, "\n");
    block(out, program, statement->value.range.body, depth + 1);
    indent(out, depth);
    put(out, "}\n");
}

static void block(Emitter *out, const MdProgram *program, MdBlock body, unsigned depth) {
    for (size_t index = body.first; index < body.past && out->ok; index = program->statements[index].next) {
        const MdStatement *statement = &program->statements[index];
        indent(out, depth);
        source_ref(out, program, statement->line);
        indent(out, depth);
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN:
            variable(out, program, statement->value.assignment.variable);
            put(out, statement->kind == MD_DECLARE ? " := " : " = ");
            expression(out, program, statement->value.assignment.expression);
            put(out, "\n");
            if (statement->kind == MD_DECLARE) {
                indent(out, depth);
                put(out, "_ = ");
                variable(out, program, statement->value.assignment.variable);
                put(out, "\n");
            }
            break;
        case MD_PRINT:
            put(out, "mdPrint(");
            arguments(out, program, statement->value.first_argument);
            put(out, ")\n");
            break;
        case MD_IF: case MD_WHILE:
            put(out, statement->kind == MD_IF ? "if " : "for ");
            expression(out, program, statement->value.branch.condition);
            put(out, " {\n");
            block(out, program, statement->value.branch.body, depth + 1);
            indent(out, depth);
            if (statement->value.branch.alternate.first != statement->value.branch.alternate.past) {
                put(out, "} else {\n");
                block(out, program, statement->value.branch.alternate, depth + 1);
                indent(out, depth);
            }
            put(out, "}\n");
            break;
        case MD_RANGE:
            range_statement(out, program, statement, index, depth);
            break;
        case MD_RETURN:
            put(out, "return ");
            expression(out, program, statement->value.expression);
            put(out, "\n");
            break;
        case MD_BREAK: put(out, "break\n"); break;
        case MD_CONTINUE: put(out, "continue\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        case MD_PASS: put(out, "// no operation\n"); break;
        }
    }
}

static void runtime(Emitter *out, const MdProgram *program) {
    bool negate = false, add = false, subtract = false, multiply = false, divide = false, modulo = false;
    bool failure_expr = false, utf8_char = false, utf8_byte = false, range = false, print = false, length = false, repeat = false, power = false;
    bool float_value = false, float_divide = false, float_floor = false, float_modulo = false, float_print = false;
    bool int_text = false, bool_text = false, float_text = false;
    bool int_abs = false, float_abs = false, min = false, max = false, round_int = false, round_to = false;
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        MdExprKind kind = expr->kind;
        negate |= kind == MD_NEGATE && expr->type == MD_INT;
        add |= kind == MD_ADD && expr->type == MD_INT;
        subtract |= kind == MD_SUBTRACT && expr->type == MD_INT;
        multiply |= kind == MD_MULTIPLY && expr->type == MD_INT;
        divide |= kind == MD_FLOOR_DIVIDE && expr->type == MD_INT;
        modulo |= kind == MD_MODULO && expr->type == MD_INT;
        float_value |= kind == MD_FLOAT_LITERAL || kind == MD_TO_FLOAT;
        float_divide |= kind == MD_DIVIDE;
        float_floor |= kind == MD_FLOOR_DIVIDE && expr->type == MD_FLOAT;
        float_modulo |= kind == MD_MODULO && expr->type == MD_FLOAT;
        utf8_byte |= kind == MD_UTF8_BYTE;
        utf8_char |= kind == MD_UTF8_CHAR;
        failure_expr |= kind == MD_FAILURE;
        length |= kind == MD_LENGTH;
        repeat |= kind == MD_REPEAT;
        power |= kind == MD_POWER;
        int_abs |= kind == MD_ABS && expr->type == MD_INT;
        float_abs |= kind == MD_ABS && expr->type == MD_FLOAT;
        min |= kind == MD_MIN;
        max |= kind == MD_MAX;
        round_int |= kind == MD_ROUND_INT;
        round_to |= kind == MD_ROUND_TO;
        if (kind == MD_TO_TEXT) {
            MdType from = program->expressions[expr->value.operands.left].type;
            int_text |= from == MD_INT;
            bool_text |= from == MD_BOOL;
            float_text |= from == MD_FLOAT;
        }
    }
    for (size_t i = 0; i < program->statement_count; ++i) {
        const MdStatement *statement = &program->statements[i];
        range |= statement->kind == MD_RANGE;
        if (statement->kind != MD_PRINT) continue;
        print = true;
        for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            float_print |= program->expressions[program->arguments[a].expression].type == MD_FLOAT;
        }
    }
    bool failure = failure_expr || divide || modulo || range || repeat || power || float_divide || float_floor ||
                   float_modulo || round_int || round_to;
    bool math = float_print || float_text || float_floor || float_modulo || float_abs || round_int || round_to;
    if (print || failure || length || int_text || math) {
        put(out, "import (\n");
        if (print || failure) put(out, "\t\"fmt\"\n");
        if (math) put(out, "\t\"math\"\n");
        if (failure) put(out, "\t\"os\"\n");
        if (float_print || float_text || int_text || round_to) put(out, "\t\"strconv\"\n");
        if (repeat || float_print || float_text) put(out, "\t\"strings\"\n");
        if (length) put(out, "\t\"unicode/utf8\"\n");
        put(out, ")\n\n");
    }
    if (print) {
        put(out, "func mdPrint(values ...any) {\n"
                 "\tfor i, v := range values {\n"
                 "\t\tif b, ok := v.(bool); ok {\n"
                 "\t\t\tif b { values[i] = \"True\" } else { values[i] = \"False\" }\n");
        if (float_print) {
            put(out, "\t\t} else if f, ok := v.(float64); ok {\n"
                     "\t\t\tvalues[i] = mdFloatText(f)\n");
        }
        put(out, "\t\t}\n"
                 "\t}\n"
                 "\tfmt.Println(values...)\n"
                 "}\n\n");
    }
    if (bool_text) put(out, "func mdBoolText(v bool) string { if v { return \"True\" }; return \"False\" }\n\n");
    if (float_print || float_text) {
        put(out, "func mdFloatText(v float64) string {\n"
                 "\tif math.IsNaN(v) { return \"nan\" }\n"
                 "\tif math.IsInf(v, 1) { return \"inf\" }\n"
                 "\tif math.IsInf(v, -1) { return \"-inf\" }\n"
                 "\tscientific := strconv.FormatFloat(v, 'e', -1, 64)\n"
                 "\t_, exponent, _ := strings.Cut(scientific, \"e\")\n"
                 "\te, _ := strconv.Atoi(exponent)\n"
                 "\tif e < -4 || e >= 16 { return scientific }\n"
                 "\tfixed := strconv.FormatFloat(v, 'f', -1, 64)\n"
                 "\tif !strings.Contains(fixed, \".\") { return fixed + \".0\" }\n"
                 "\treturn fixed\n"
                 "}\n\n");
    }
    if (failure) {
        put(out, "func mdFailure(message string) {\n"
                 "\tfmt.Fprintln(os.Stderr, \"error:\", message)\n"
                 "\tos.Exit(1)\n"
                 "}\n\n");
    }
    if (int_abs) put(out, "func mdIntAbs(v int64) int64 { if v < 0 { return -v }; return v }\n\n");
    if (min) put(out, "func mdMin[T int64 | float64](a, b T) T { if b < a { return b }; return a }\n\n");
    if (max) put(out, "func mdMax[T int64 | float64](a, b T) T { if b > a { return b }; return a }\n\n");
    if (failure_expr) {
        put(out, "func mdAbort(message string) string {\n"
                 "    mdFailure(message)\n"
                 "    return \"\"\n"
                 "}\n"
                 "\n");
    }
    if (utf8_char) {
        put(out, "func mdUtf8Char(code int64) string {\n"
                 "    if code <= 0 || code > 0x10ffff || code >= 0xd800 && code <= 0xdfff { return \"\" }\n"
                 "    return string(rune(code))\n"
                 "}\n"
                 "\n");
    }
    if (utf8_byte) {
        put(out, "func mdUtf8Byte(text string, offset int64) int64 {\n"
                 "    if offset < 0 || offset >= int64(len(text)) { return -1 }\n"
                 "    return int64(text[offset])\n"
                 "}\n"
                 "\n");
    }
    if (round_int) {
        put(out, "func mdRoundInt(value float64) int64 {\n"
                 "\trounded := math.RoundToEven(value)\n"
                 "\tif !(rounded >= -0x1p63 && rounded < 0x1p63) { mdFailure(\"cannot convert float to int\") }\n"
                 "\treturn int64(rounded)\n"
                 "}\n\n");
    }
    if (round_to) {
        put(out, "func mdRoundTo(value float64, digits int64) float64 {\n"
                 "\tif digits < 0 || digits > 100 { mdFailure(\"round precision must be between 0 and 100\") }\n"
                 "\tif math.IsNaN(value) || math.IsInf(value, 0) { return value }\n"
                 "\tresult, _ := strconv.ParseFloat(strconv.FormatFloat(value, 'f', int(digits), 64), 64)\n"
                 "\treturn result\n"
                 "}\n\n");
    }
    if (negate) put(out, "func mdNegate(value int64) int64 { return -value }\n\n");
    if (add) put(out, "func mdAdd(a, b int64) int64 { return a + b }\n\n");
    if (subtract) put(out, "func mdSubtract(a, b int64) int64 { return a - b }\n\n");
    if (multiply) put(out, "func mdMultiply(a, b int64) int64 { return a * b }\n\n");
    if (divide) {
        put(out, "func mdFloorDivide(a, b int64) int64 {\n"
                 "\tif b == 0 { mdFailure(\"integer division by zero\") }\n"
                 "\tq, r := a / b, a % b\n"
                 "\tif r != 0 && (r < 0) != (b < 0) { return q - 1 }\n"
                 "\treturn q\n"
                 "}\n\n");
    }
    if (modulo) {
        put(out, "func mdModulo(a, b int64) int64 {\n"
                 "\tif b == 0 { mdFailure(\"integer modulo by zero\") }\n"
                 "\tr := a % b\n"
                 "\tif r != 0 && (r < 0) != (b < 0) { return r + b }\n"
                 "\treturn r\n"
                 "}\n\n");
    }
    if (float_value) put(out, "func mdFloat(value float64) float64 { return value }\n\n");
    if (float_divide) {
        put(out, "func mdFloatDivide(a, b float64) float64 {\n"
                 "\tif b == 0 { mdFailure(\"float division by zero\") }\n"
                 "\treturn a / b\n"
                 "}\n\n");
    }
    if (float_floor) {
        put(out, "func mdFloatFloor(a, b float64) float64 {\n"
                 "\tif b == 0 { mdFailure(\"float floor division by zero\") }\n"
                 "\tr := math.Mod(a, b)\n"
                 "\tq := (a - r) / b\n"
                 "\tif r != 0 && (r < 0) != (b < 0) { q-- }\n"
                 "\tif q == 0 { return math.Copysign(0, a / b) }\n"
                 "\tfloor := math.Floor(q)\n"
                 "\tif q - floor > 0.5 { return floor + 1 }\n"
                 "\treturn floor\n"
                 "}\n\n");
    }
    if (float_modulo) {
        put(out, "func mdFloatModulo(a, b float64) float64 {\n"
                 "\tif b == 0 { mdFailure(\"float modulo by zero\") }\n"
                 "\tr := math.Mod(a, b)\n"
                 "\tif r == 0 { return math.Copysign(0, b) }\n"
                 "\tif (r < 0) != (b < 0) { return r + b }\n"
                 "\treturn r\n"
                 "}\n\n");
    }
    if (range) {
        put(out, "func mdNextRange(position, step, stop int64) int64 {\n"
                 "\tif (step > 0 && position > 9223372036854775807 - step) ||\n"
                 "\t\t(step < 0 && position < -9223372036854775808 - step) { return stop }\n"
                 "\treturn position + step\n"
                 "}\n\n");
    }
    if (power) {
        put(out, "func mdPower(base, exponent int64) int64 {\n"
                 "\tif exponent < 0 { mdFailure(\"negative exponent for an int power\") }\n"
                 "\tresult := int64(1)\n"
                 "\tfor exponent > 0 {\n"
                 "\t\tif exponent & 1 != 0 { result *= base }\n"
                 "\t\texponent >>= 1\n"
                 "\t\tif exponent != 0 { base *= base }\n"
                 "\t}\n"
                 "\treturn result\n"
                 "}\n\n");
    }
    if (repeat) {
        put(out, "func mdTextRepeat(text string, count int64) string {\n"
                 "\tif count <= 0 || text == \"\" { return \"\" }\n"
                 "\tif count > int64(int(^uint(0) >> 1) / len(text)) { mdFailure(\"text is too long\") }\n"
                 "\treturn strings.Repeat(text, int(count))\n"
                 "}\n\n");
    }
}

static bool emit_program(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, true};
    source_ref(&out, program, 0);
    put(&out, "// Generated by Markdown Code.\npackage main\n\n");
    runtime(&out, program);
    for (size_t i = program->constants.first; i < program->constants.past; ++i) {
        source_ref(&out, program, program->statements[i].line);
        const MdStatement *statement = &program->statements[i];
        put(&out, "var ");
        variable(&out, program, statement->value.assignment.variable);
        put(&out, " = ");
        expression(&out, program, statement->value.assignment.expression);
        put(&out, "\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        source_ref(&out, program, function->line);
        put(&out, "func ");
        function_name(&out, function);
        put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            if (j) put(&out, ", ");
            size_t parameter = function->first_parameter + j;
            variable(&out, program, parameter);
            put(&out, " ");
            type(&out, program->variables[parameter].type);
        }
        put(&out, ") ");
        type(&out, function->type);
        put(&out, " {\n");
        block(&out, program, function->body, 1);
        put(&out, "}\n\n");
    }
    put(&out, "func main() {\n");
    block(&out, program, program->main, 1);
    put(&out, "}\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "go", ".go", emit, true, false};
    return &generator;
}
