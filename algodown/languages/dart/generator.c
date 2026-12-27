#include "../../core/pack.h"

static void expression(Emitter *out, size_t index);
static void value(Emitter *out, size_t index);

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "int";
    case MD_FLOAT: return "double";
    case MD_BOOL: return "bool";
    case MD_TEXT: return "String";
    }
    return "Object";
}

static void variable(Emitter *out, size_t index) {
    numbered_name(out, "md_var_", index);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

static void arguments(Emitter *out, size_t first) {
    for (size_t a = first; a != SIZE_MAX; a = out->program->arguments[a].next) {
        if (a != first) put(out, ", ");
        out->bare = true;
        expression(out, out->program->arguments[a].expression);
    }
}

static const char *operator_token(MdExprKind kind) {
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

static const char *helper_name(const MdExpr *expr) {
    bool real = expr->type == MD_FLOAT;
    switch (expr->kind) {
    case MD_FLOOR_DIVIDE: return real ? "mdFloatFloor" : "mdFloorDivide";
    case MD_MODULO: return real ? "mdFloatModulo" : "mdModulo";
    case MD_DIVIDE: return "mdFloatDivide";
    case MD_POWER: return "mdPower";
    case MD_REPEAT: return "mdRepeat";
    case MD_MIN: return "mdMin";
    case MD_MAX: return "mdMax";
    case MD_ROUND_TO: return "mdRoundTo";
    default: return NULL;
    }
}

static void expression(Emitter *out, size_t index) {
    const MdProgram *program = out->program;
    const MdExpr *expr = &program->expressions[index];
    bool paren = wrap(out);
    switch (expr->kind) {
    case MD_INTEGER:
        if (expr->value.integer == INT64_MIN) put(out, "(-9223372036854775807 - 1)");
        else if (expr->value.integer < 0) putf(out, paren ? "(%" PRId64 ")" : "%" PRId64, expr->value.integer);
        else putf(out, "%" PRId64, expr->value.integer);
        break;
    case MD_FLOAT_LITERAL:
        float_literal(out, expr->value.floating);
        break;
    case MD_BOOLEAN:
        put(out, expr->value.boolean ? "true" : "false");
        break;
    case MD_STRING:
        quoted(out, expr->value.text, "$", ESCAPE_RAW, "\\x%02X");
        break;
    case MD_VARIABLE:
        variable(out, expr->value.variable);
        break;
    case MD_BIND:
        put(out, "(() { final "); variable(out, expr->value.binding.variable); put(out, " = ");
        value(out, expr->value.binding.initializer); put(out, "; return ");
        value(out, expr->value.binding.body); put(out, "; })()");
        break;
    case MD_CALL:
        function_name(out, &program->functions[expr->value.call.function]);
        put(out, "("); arguments(out, expr->value.call.first_argument); put(out, ")");
        break;
    case MD_TO_TEXT: {
        MdType from = program->expressions[expr->value.operands.left].type;
        if (from == MD_TEXT) {
            expression(out, expr->value.operands.left);
            break;
        }
        if (from == MD_INT) {
            expression(out, expr->value.operands.left); put(out, ".toString()");
            break;
        }
        put(out, from == MD_BOOL ? "mdBoolText(" : "mdFloatText(");
        out->bare = true; expression(out, expr->value.operands.left); put(out, ")");
        break;
    }
    case MD_FAILURE:
        put(out, "mdFailure(");
        value(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "mdUtf8Char(");
        value(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "mdUtf8Byte(");
        value(out, expr->value.operands.left);
        put(out, ", ");
        value(out, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_LENGTH: expression(out, expr->value.operands.left); put(out, ".runes.length"); break;
    case MD_TO_FLOAT: expression(out, expr->value.operands.left); put(out, ".toDouble()"); break;
    case MD_ABS: expression(out, expr->value.operands.left); put(out, ".abs()"); break;
    case MD_ROUND_INT: put(out, "mdRoundInt("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_NEGATE: case MD_NOT:
        put(out, paren ? "(" : ""); put(out, expr->kind == MD_NOT ? "!" : "-");
        expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    default: {
        size_t left = expr->value.operands.left, right = expr->value.operands.right;
        const char *helper = helper_name(expr);
        const char *op = operator_token(expr->kind);
        if (!helper && !op) {
            out->ok = false;
            return;
        }
        if (helper) {
            put(out, helper); put(out, "(");
            out->bare = true; expression(out, left); put(out, ", ");
            out->bare = true; expression(out, right); put(out, ")");
            break;
        }
        if (paren) put(out, "(");
        out->bare = same_chain(program, expr, left);
        expression(out, left); put(out, op); expression(out, right);
        if (paren) put(out, ")");
        break;
    }
    }
}

static void block(Emitter *out, MdBlock body, unsigned depth);

static void condition(Emitter *out, size_t index) {
    out->bare = true;
    expression(out, index);
}

static void value(Emitter *out, size_t index) {
    out->bare = true;
    expression(out, index);
}

static void if_chain(Emitter *out, const MdStatement *statement, unsigned depth) {
    put(out, "if ("); condition(out, statement->value.branch.condition); put(out, ") {\n");
    block(out, statement->value.branch.body, depth + 1);
    indent_by(out, depth, "  ");
    MdBlock alternate = statement->value.branch.alternate;
    const MdStatement *next = else_if(out->program, alternate);
    if (next) {
        put(out, "} else ");
        if_chain(out, next, depth);
        return;
    }
    if (!empty_block(alternate)) {
        put(out, "} else {\n");
        block(out, alternate, depth + 1);
        indent_by(out, depth, "  ");
    }
    put(out, "}\n");
}

/* The loop counter: the loop variable itself, or a cursor when the body assigns the variable. */
static void counter(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.own_cursor) putf(out, "md_cursor_%zu", index);
    else variable(out, statement->value.range.variable);
}

static void limit(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.literal_stop) expression(out, statement->value.range.stop);
    else putf(out, "md_stop_%zu", index);
}

static void range_loop(Emitter *out, const MdStatement *statement, size_t index, unsigned depth) {
    RangeShape shape = range_shape(out->program, statement);
    put(out, "for (int "); counter(out, statement, shape, index);
    put(out, " = "); value(out, statement->value.range.start);
    if (!shape.literal_stop) {
        putf(out, ", md_stop_%zu = ", index); value(out, statement->value.range.stop);
    }
    if (!shape.known_step) {
        putf(out, ", md_step_%zu = mdRangeStep(", index); value(out, statement->value.range.step); put(out, ")");
    }
    put(out, "; ");
    if (shape.known_step) {
        counter(out, statement, shape, index); put(out, shape.ascending ? " < " : " > ");
        limit(out, statement, shape, index);
    } else {
        putf(out, "md_step_%zu > 0 ? ", index);
        counter(out, statement, shape, index); put(out, " < "); limit(out, statement, shape, index);
        put(out, " : ");
        counter(out, statement, shape, index); put(out, " > "); limit(out, statement, shape, index);
    }
    put(out, "; ");
    counter(out, statement, shape, index);
    if (shape.unit_step) put(out, shape.ascending ? "++" : "--");
    else {
        put(out, " = mdNextRange("); counter(out, statement, shape, index); put(out, ", ");
        if (shape.known_step) expression(out, statement->value.range.step);
        else putf(out, "md_step_%zu", index);
        put(out, ", "); limit(out, statement, shape, index); put(out, ")");
    }
    put(out, ") {\n");
    if (shape.own_cursor) {
        indent_by(out, depth + 1, "  ");
        put(out, "int "); variable(out, statement->value.range.variable); putf(out, " = md_cursor_%zu;\n", index);
    }
    block(out, statement->value.range.body, depth + 1);
    indent_by(out, depth, "  "); put(out, "}\n");
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent_by(out, depth, "  ");
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN: {
            size_t target = statement->value.assignment.variable;
            if (statement->kind == MD_DECLARE) {
                put(out, reassigned(program, target) ? "" : "final ");
                put(out, type_name(program->variables[target].type)); put(out, " ");
            }
            variable(out, target); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, ";\n");
            break;
        }
        case MD_PRINT:
            put(out, "mdPrint(["); arguments(out, statement->value.first_argument); put(out, "]);\n");
            break;
        case MD_IF:
            if_chain(out, statement, depth);
            break;
        case MD_WHILE: {
            put(out, "while (");
            condition(out, statement->value.branch.condition);
            put(out, ") {\n");
            block(out, statement->value.branch.body, depth + 1);
            indent_by(out, depth, "  "); put(out, "}\n");
            break;
        }
        case MD_RANGE:
            range_loop(out, statement, i, depth);
            break;
        case MD_RETURN:
            put(out, "return "); value(out, statement->value.expression); put(out, ";\n");
            break;
        case MD_BREAK: put(out, "break;\n"); break;
        case MD_CONTINUE: put(out, "continue;\n"); break;
        case MD_PASS: put(out, "// no operation\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        }
        if (statement_ends(program, statement)) break;
    }
}

static bool fails(const Usage *use) {
    return use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_REPEAT] || use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
}

static void runtime(Emitter *out, const Usage *use) {
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "String mdUtf8Char(int code) {\n"
                 "  if (code <= 0 || code > 0x10ffff || code >= 0xd800 && code <= 0xdfff) return '';\n"
                 "  return String.fromCharCode(code);\n"
                 "}\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "int mdUtf8Byte(String text, int offset) {\n"
                 "  final bytes = utf8.encode(text);\n"
                 "  return offset >= 0 && offset < bytes.length ? bytes[offset] : -1;\n"
                 "}\n"
                 "\n");
    }
    if (use->print) {
        put(out, "void mdPrint(List<Object> values) {\n"
                 "  stdout.writeln(values.map((value) {\n"
                 "    if (value is bool) return mdBoolText(value);\n");
        if (use->printed[MD_FLOAT]) put(out, "    if (value is double) return mdFloatText(value);\n");
        put(out, "    return value.toString();\n"
                 "  }).join(' '));\n"
                 "}\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) put(out, "String mdBoolText(bool value) => value ? 'True' : 'False';\n\n");
    if (use->float_text) {
        put(out, "/// Python's repr: the shortest decimal that reads back as the same double.\n"
                 "String mdFloatText(double value) {\n"
                 "  if (value.isNaN) return 'nan';\n"
                 "  if (value.isInfinite) return value > 0 ? 'inf' : '-inf';\n"
                 "  if (value == 0) return value.isNegative ? '-0.0' : '0.0';\n"
                 "  final shortest = value.abs().toString();\n"
                 "  final mark = shortest.indexOf('e');\n"
                 "  final mantissa = mark < 0 ? shortest : shortest.substring(0, mark);\n"
                 "  var exponent = mark < 0 ? 0 : int.parse(shortest.substring(mark + 1));\n"
                 "  final point = mantissa.indexOf('.');\n"
                 "  var digits = mantissa.replaceAll('.', '');\n"
                 "  exponent += (point < 0 ? mantissa.length : point) - 1;\n"
                 "  while (digits.length > 1 && digits.startsWith('0')) {\n"
                 "    digits = digits.substring(1);\n"
                 "    exponent--;\n"
                 "  }\n"
                 "  digits = digits.replaceFirst(RegExp(r'0+$'), '');\n"
                 "  String text;\n"
                 "  if (exponent < -4 || exponent >= 16) {\n"
                 "    final fraction = digits.length > 1 ? '${digits[0]}.${digits.substring(1)}' : digits;\n"
                 "    text = '$fraction${exponent < 0 ? 'e-' : 'e+'}${exponent.abs().toString().padLeft(2, '0')}';\n"
                 "  } else if (exponent < 0) {\n"
                 "    text = '0.${'0' * (-exponent - 1)}$digits';\n"
                 "  } else if (digits.length <= exponent + 1) {\n"
                 "    text = '$digits${'0' * (exponent + 1 - digits.length)}.0';\n"
                 "  } else {\n"
                 "    text = '${digits.substring(0, exponent + 1)}.${digits.substring(exponent + 1)}';\n"
                 "  }\n"
                 "  return value < 0 ? '-$text' : text;\n"
                 "}\n\n");
    }
    if (fails(use)) {
        put(out, "Never mdFailure(String message) {\n"
                 "  stderr.writeln('error: $message');\n"
                 "  exit(1);\n"
                 "}\n\n");
    }
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "int mdFloorDivide(int a, int b) {\n"
                 "  if (b == 0) mdFailure('integer division by zero');\n"
                 "  if (b == -1) return -a;\n"
                 "  final q = a ~/ b;\n"
                 "  return a.remainder(b) != 0 && (a < 0) != (b < 0) ? q - 1 : q;\n"
                 "}\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "int mdModulo(int a, int b) {\n"
                 "  if (b == 0) mdFailure('integer modulo by zero');\n"
                 "  if (b == -1) return 0;\n"
                 "  final r = a.remainder(b);\n"
                 "  return r != 0 && (r < 0) != (b < 0) ? r + b : r;\n"
                 "}\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "double mdFloatDivide(double a, double b) {\n"
                 "  if (b == 0) mdFailure('float division by zero');\n"
                 "  return a / b;\n"
                 "}\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "double mdFloatFloor(double a, double b) {\n"
                 "  if (b == 0) mdFailure('float floor division by zero');\n"
                 "  final r = a.remainder(b);\n"
                 "  var q = (a - r) / b;\n"
                 "  if (r != 0 && (r < 0) != (b < 0)) q -= 1;\n"
                 "  if (q == 0) return (a / b).isNegative ? -0.0 : 0.0;\n"
                 "  final floor = q.floorToDouble();\n"
                 "  return q - floor > 0.5 ? floor + 1 : floor;\n"
                 "}\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "double mdFloatModulo(double a, double b) {\n"
                 "  if (b == 0) mdFailure('float modulo by zero');\n"
                 "  final r = a.remainder(b);\n"
                 "  if (r == 0) return b.isNegative ? -0.0 : 0.0;\n"
                 "  return (r < 0) != (b < 0) ? r + b : r;\n"
                 "}\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "int mdPower(int base, int exponent) {\n"
                 "  if (exponent < 0) mdFailure('negative exponent for an int power');\n"
                 "  var result = 1;\n"
                 "  while (exponent > 0) {\n"
                 "    if (exponent & 1 != 0) result *= base;\n"
                 "    exponent >>= 1;\n"
                 "    if (exponent != 0) base *= base;\n"
                 "  }\n"
                 "  return result;\n"
                 "}\n\n");
    }
    if (use->any[MD_REPEAT]) put(out, "String mdRepeat(String text, int count) => count <= 0 ? '' : text * count;\n\n");
    if (use->on_int[MD_MIN]) put(out, "int mdMin(int a, int b) => b < a ? b : a;\n\n");
    if (use->on_float[MD_MIN]) put(out, "double mdMin(double a, double b) => b < a ? b : a;\n\n");
    if (use->on_int[MD_MAX]) put(out, "int mdMax(int a, int b) => b > a ? b : a;\n\n");
    if (use->on_float[MD_MAX]) put(out, "double mdMax(double a, double b) => b > a ? b : a;\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "int mdRoundInt(double value) {\n"
                 "  var rounded = value.roundToDouble();\n"
                 "  if ((rounded - value).abs() == 0.5) rounded = 2.0 * (value / 2.0).roundToDouble();\n"
                 "  if (!(rounded >= -9223372036854775808.0 && rounded < 9223372036854775808.0)) {\n"
                 "    mdFailure('cannot convert float to int');\n"
                 "  }\n"
                 "  return rounded.toInt();\n"
                 "}\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "/// Rounds the exact binary value to decimal places, ties to even, as Python does.\n"
                 "double mdRoundTo(double value, int digits) {\n"
                 "  if (digits < 0 || digits > 100) mdFailure('round precision must be between 0 and 100');\n"
                 "  if (!value.isFinite || value == 0) return value;\n"
                 "  final bits = (ByteData(8)..setFloat64(0, value)).getInt64(0);\n"
                 "  var exponent = (bits >> 52) & 0x7FF;\n"
                 "  var mantissa = bits & 0xFFFFFFFFFFFFF;\n"
                 "  if (exponent == 0) {\n"
                 "    exponent = 1;\n"
                 "  } else {\n"
                 "    mantissa |= 1 << 52;\n"
                 "  }\n"
                 "  exponent -= 1075;\n"
                 "  if (exponent >= 0) return value;\n"
                 "  final divisor = BigInt.one << -exponent;\n"
                 "  final scaled = BigInt.from(mantissa) * BigInt.from(10).pow(digits);\n"
                 "  var units = scaled ~/ divisor;\n"
                 "  final twice = (scaled - units * divisor) * BigInt.two;\n"
                 "  if (twice > divisor || (twice == divisor && units.isOdd)) units += BigInt.one;\n"
                 "  final result = double.parse('${units}e-$digits');\n"
                 "  return value < 0 ? -result : result;\n"
                 "}\n\n");
    }
    if (use->range) {
        put(out, "int mdRangeStep(int step) {\n"
                 "  if (step == 0) mdFailure('range() step must not be zero');\n"
                 "  return step;\n"
                 "}\n\n"
                 "int mdNextRange(int position, int step, int stop) {\n"
                 "  if (step > 0 ? position > 9223372036854775807 - step : position < -9223372036854775807 - 1 - step) {\n"
                 "    return stop;\n"
                 "  }\n"
                 "  return position + step;\n"
                 "}\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    put(&out, "// Generated by Markdown Code.\n");
    if (use.any[MD_UTF8_BYTE]) put(&out, "import 'dart:convert';\n");
    if (use.print || fails(&use)) put(&out, "import 'dart:io';\n");
    if (use.any[MD_ROUND_TO]) put(&out, "import 'dart:typed_data';\n");
    put(&out, "\n");
    runtime(&out, &use);
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        size_t target = statement->value.assignment.variable;
        put(&out, "final "); put(&out, type_name(program->variables[target].type));
        put(&out, " "); variable(&out, target); put(&out, " = ");
        value(&out, statement->value.assignment.expression); put(&out, ";\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, type_name(function->type)); put(&out, " ");
        function_name(&out, function); put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (j) put(&out, ", ");
            put(&out, type_name(program->variables[parameter].type)); put(&out, " ");
            variable(&out, parameter);
        }
        put(&out, ") {\n");
        block(&out, function->body, 1);
        put(&out, "}\n\n");
    }
    put(&out, "void main() {\n");
    block(&out, program->main, 1);
    put(&out, "}\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "dart", ".dart", emit, true, false};
    return &generator;
}
