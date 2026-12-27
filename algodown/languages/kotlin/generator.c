#include "../../core/pack.h"

static void expression(Emitter *out, size_t index);
static void value(Emitter *out, size_t index);

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "Long";
    case MD_FLOAT: return "Double";
    case MD_BOOL: return "Boolean";
    case MD_TEXT: return "String";
    }
    return "Any";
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
        if (expr->value.integer == INT64_MIN) put(out, "Long.MIN_VALUE");
        else if (expr->value.integer < 0) putf(out, paren ? "(%" PRId64 "L)" : "%" PRId64 "L", expr->value.integer);
        else putf(out, "%" PRId64 "L", expr->value.integer);
        break;
    case MD_FLOAT_LITERAL:
        float_literal(out, expr->value.floating);
        break;
    case MD_BOOLEAN:
        put(out, expr->value.boolean ? "true" : "false");
        break;
    case MD_STRING:
        quoted(out, expr->value.text, "$", ESCAPE_RAW, "\\u%04X");
        break;
    case MD_VARIABLE:
        variable(out, expr->value.variable);
        break;
    case MD_BIND:
        put(out, "run { val "); variable(out, expr->value.binding.variable); put(out, " = ");
        value(out, expr->value.binding.initializer); put(out, "; ");
        value(out, expr->value.binding.body); put(out, " }");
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
        expression(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "mdUtf8Char(");
        expression(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "mdUtf8Byte(");
        expression(out, expr->value.operands.left);
        put(out, ", ");
        expression(out, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_LENGTH: put(out, "mdLength("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_TO_FLOAT: expression(out, expr->value.operands.left); put(out, ".toDouble()"); break;
    case MD_ABS: put(out, "Math.abs("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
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
    indent_by(out, depth, "    ");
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
        indent_by(out, depth, "    ");
    }
    put(out, "}\n");
}

static void range_loop(Emitter *out, const MdStatement *statement, size_t index, unsigned depth) {
    RangeShape shape = range_shape(out->program, statement);
    int64_t step = 0;
    put(out, "for (");
    if (shape.own_cursor) putf(out, "md_cursor_%zu", index); else variable(out, statement->value.range.variable);
    put(out, " in ");
    if (shape.known_step && shape.ascending) {
        constant_int(out->program, statement->value.range.step, &step);
        expression(out, statement->value.range.start); put(out, " until ");
        expression(out, statement->value.range.stop);
        if (step != 1) putf(out, " step %" PRId64 "L", step);
    } else {
        put(out, "mdRange("); value(out, statement->value.range.start); put(out, ", ");
        value(out, statement->value.range.stop); put(out, ", "); value(out, statement->value.range.step); put(out, ")");
    }
    put(out, ") {\n");
    if (shape.own_cursor) {
        indent_by(out, depth + 1, "    ");
        put(out, "var "); variable(out, statement->value.range.variable); putf(out, " = md_cursor_%zu\n", index);
    }
    block(out, statement->value.range.body, depth + 1);
    indent_by(out, depth, "    "); put(out, "}\n");
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent_by(out, depth, "    ");
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN: {
            size_t target = statement->value.assignment.variable;
            if (statement->kind == MD_DECLARE) put(out, reassigned(program, target) ? "var " : "val ");
            variable(out, target);
            if (statement->kind == MD_DECLARE) {
                put(out, ": "); put(out, type_name(program->variables[target].type));
            }
            put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, "\n");
            break;
        }
        case MD_PRINT:
            put(out, "mdPrint("); arguments(out, statement->value.first_argument); put(out, ")\n");
            break;
        case MD_IF:
            if_chain(out, statement, depth);
            break;
        case MD_WHILE: {
            put(out, "while (");
            condition(out, statement->value.branch.condition);
            put(out, ") {\n");
            block(out, statement->value.branch.body, depth + 1);
            indent_by(out, depth, "    "); put(out, "}\n");
            break;
        }
        case MD_RANGE:
            range_loop(out, statement, i, depth);
            break;
        case MD_RETURN:
            put(out, "return "); value(out, statement->value.expression); put(out, "\n");
            break;
        case MD_BREAK: put(out, "break\n"); break;
        case MD_CONTINUE: put(out, "continue\n"); break;
        case MD_PASS: put(out, "// no operation\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        }
        if (statement_ends(program, statement)) break;
    }
}

static void runtime(Emitter *out, const Usage *use) {
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "fun mdUtf8Char(code: Long): String {\n"
                 "    if (code <= 0L || code > 0x10ffffL || code in 0xd800L..0xdfffL) return \"\"\n"
                 "    return String(Character.toChars(code.toInt()))\n"
                 "}\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "fun mdUtf8Byte(text: String, offset: Long): Long {\n"
                 "    val bytes = text.toByteArray(Charsets.UTF_8)\n"
                 "    return if (offset >= 0 && offset < bytes.size) (bytes[offset.toInt()].toInt() and 255).toLong() else -1L\n"
                 "}\n"
                 "\n");
    }
    bool failure = use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_REPEAT] || use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
    if (use->print) {
        put(out, "private val mdOut = PrintStream(FileOutputStream(FileDescriptor.out), true, \"UTF-8\")\n\n"
                 "fun mdPrint(vararg values: Any) {\n"
                 "    mdOut.print(values.joinToString(\" \", postfix = \"\\n\") { value ->\n"
                 "        when (value) {\n"
                 "            is Boolean -> mdBoolText(value)\n");
        if (use->printed[MD_FLOAT]) put(out, "            is Double -> mdFloatText(value)\n");
        put(out, "            else -> value.toString()\n"
                 "        }\n"
                 "    })\n"
                 "}\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) {
        put(out, "fun mdBoolText(value: Boolean): String = if (value) \"True\" else \"False\"\n\n");
    }
    if (use->float_text) {
        put(out, "/** Python's repr: the shortest decimal that reads back as the same double. */\n"
                 "fun mdFloatText(value: Double): String {\n"
                 "    if (value.isNaN()) return \"nan\"\n"
                 "    if (value.isInfinite()) return if (value > 0) \"inf\" else \"-inf\"\n"
                 "    if (value == 0.0) return if (1 / value < 0) \"-0.0\" else \"0.0\"\n"
                 "    val exact = BigDecimal(value)\n"
                 "    var shortest = exact\n"
                 "    for (precision in 1..17) {\n"
                 "        shortest = exact.round(MathContext(precision, RoundingMode.HALF_EVEN))\n"
                 "        if (shortest.toDouble() == value) break\n"
                 "    }\n"
                 "    var digits = shortest.unscaledValue().abs().toString()\n"
                 "    val exponent = digits.length - 1 - shortest.scale()\n"
                 "    digits = digits.trimEnd('0')\n"
                 "    val text = when {\n"
                 "        exponent < -4 || exponent >= 16 -> {\n"
                 "            val fraction = if (digits.length > 1) digits[0] + \".\" + digits.substring(1) else digits\n"
                 "            fraction + (if (exponent < 0) \"e-\" else \"e+\") + Math.abs(exponent).toString().padStart(2, '0')\n"
                 "        }\n"
                 "        exponent < 0 -> \"0.\" + \"0\".repeat(-exponent - 1) + digits\n"
                 "        digits.length <= exponent + 1 -> digits + \"0\".repeat(exponent + 1 - digits.length) + \".0\"\n"
                 "        else -> digits.substring(0, exponent + 1) + \".\" + digits.substring(exponent + 1)\n"
                 "    }\n"
                 "    return if (value < 0) \"-\" + text else text\n"
                 "}\n\n");
    }
    if (failure) {
        put(out, "fun mdFailure(message: String): Nothing {\n"
                 "    System.out.flush()\n"
                 "    System.err.println(\"error: \" + message)\n"
                 "    exitProcess(1)\n"
                 "}\n\n");
    }
    if (use->any[MD_LENGTH]) put(out, "fun mdLength(text: String): Long = text.codePointCount(0, text.length).toLong()\n\n");
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "fun mdFloorDivide(a: Long, b: Long): Long {\n"
                 "    if (b == 0L) mdFailure(\"integer division by zero\")\n"
                 "    return Math.floorDiv(a, b)\n"
                 "}\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "fun mdModulo(a: Long, b: Long): Long {\n"
                 "    if (b == 0L) mdFailure(\"integer modulo by zero\")\n"
                 "    return Math.floorMod(a, b)\n"
                 "}\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "fun mdFloatDivide(a: Double, b: Double): Double {\n"
                 "    if (b == 0.0) mdFailure(\"float division by zero\")\n"
                 "    return a / b\n"
                 "}\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "fun mdFloatFloor(a: Double, b: Double): Double {\n"
                 "    if (b == 0.0) mdFailure(\"float floor division by zero\")\n"
                 "    val r = a % b\n"
                 "    var q = (a - r) / b\n"
                 "    if (r != 0.0 && (r < 0) != (b < 0)) q -= 1\n"
                 "    if (q == 0.0) return Math.copySign(0.0, a / b)\n"
                 "    val floor = Math.floor(q)\n"
                 "    return if (q - floor > 0.5) floor + 1 else floor\n"
                 "}\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "fun mdFloatModulo(a: Double, b: Double): Double {\n"
                 "    if (b == 0.0) mdFailure(\"float modulo by zero\")\n"
                 "    val r = a % b\n"
                 "    if (r == 0.0) return Math.copySign(0.0, b)\n"
                 "    return if ((r < 0) != (b < 0)) r + b else r\n"
                 "}\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "fun mdPower(base: Long, exponent: Long): Long {\n"
                 "    if (exponent < 0) mdFailure(\"negative exponent for an int power\")\n"
                 "    var result = 1L\n"
                 "    var factor = base\n"
                 "    var remaining = exponent\n"
                 "    while (remaining > 0) {\n"
                 "        if (remaining and 1L != 0L) result *= factor\n"
                 "        remaining = remaining shr 1\n"
                 "        if (remaining != 0L) factor *= factor\n"
                 "    }\n"
                 "    return result\n"
                 "}\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "fun mdRepeat(text: String, count: Long): String {\n"
                 "    if (count <= 0 || text.isEmpty()) return \"\"\n"
                 "    if (count > Int.MAX_VALUE / text.length) mdFailure(\"text is too long\")\n"
                 "    return text.repeat(count.toInt())\n"
                 "}\n\n");
    }
    if (use->on_int[MD_MIN]) put(out, "fun mdMin(a: Long, b: Long): Long = if (b < a) b else a\n\n");
    if (use->on_float[MD_MIN]) put(out, "fun mdMin(a: Double, b: Double): Double = if (b < a) b else a\n\n");
    if (use->on_int[MD_MAX]) put(out, "fun mdMax(a: Long, b: Long): Long = if (b > a) b else a\n\n");
    if (use->on_float[MD_MAX]) put(out, "fun mdMax(a: Double, b: Double): Double = if (b > a) b else a\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "fun mdRoundInt(value: Double): Long {\n"
                 "    val rounded = Math.rint(value)\n"
                 "    if (!(rounded >= -9.223372036854775808E18 && rounded < 9.223372036854775808E18)) {\n"
                 "        mdFailure(\"cannot convert float to int\")\n"
                 "    }\n"
                 "    return rounded.toLong()\n"
                 "}\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "/** Rounds the exact binary value to decimal places, ties to even, as Python does. */\n"
                 "fun mdRoundTo(value: Double, digits: Long): Double {\n"
                 "    if (digits < 0 || digits > 100) mdFailure(\"round precision must be between 0 and 100\")\n"
                 "    if (value.isNaN() || value.isInfinite() || value == 0.0) return value\n"
                 "    val result = BigDecimal(value).setScale(digits.toInt(), RoundingMode.HALF_EVEN).toDouble()\n"
                 "    return if (result == 0.0) Math.copySign(0.0, value) else result\n"
                 "}\n\n");
    }
    if (use->range) {
        put(out, "/** Python's range(start, stop, step) as a Kotlin progression. */\n"
                 "fun mdRange(start: Long, stop: Long, step: Long): LongProgression {\n"
                 "    if (step == 0L) mdFailure(\"range() step must not be zero\")\n"
                 "    if (if (step > 0) start >= stop else start <= stop) return LongRange.EMPTY\n"
                 "    return LongProgression.fromClosedRange(start, if (step > 0) stop - 1 else stop + 1, step)\n"
                 "}\n\n");
    }
}

static void parameters(Emitter *out, const MdFunction *function, bool copies) {
    const MdProgram *program = out->program;
    for (size_t j = 0; j < function->parameter_count; ++j) {
        size_t parameter = function->first_parameter + j;
        bool assigned = block_assigns(program, function->body, parameter);
        if (copies) {
            if (!assigned) continue;
            put(out, "    var "); variable(out, parameter); put(out, " = ");
            numbered_name(out, "md_arg_", parameter); put(out, "\n");
            continue;
        }
        if (j) put(out, ", ");
        numbered_name(out, assigned ? "md_arg_" : "md_var_", parameter);
        put(out, ": "); put(out, type_name(program->variables[parameter].type));
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    bool decimal = use.float_text || use.any[MD_ROUND_TO];
    bool failure = use.any[MD_FAILURE] || use.on_int[MD_FLOOR_DIVIDE] || use.on_int[MD_MODULO] || use.any[MD_DIVIDE] ||
        use.on_float[MD_FLOOR_DIVIDE] || use.on_float[MD_MODULO] || use.any[MD_POWER] ||
        use.any[MD_REPEAT] || use.any[MD_ROUND_INT] || use.any[MD_ROUND_TO] || use.range;
    put(&out, "// Generated by Markdown Code.\n");
    if (use.print || decimal || failure) put(&out, "\n");
    if (use.print) put(&out, "import java.io.FileDescriptor\nimport java.io.FileOutputStream\nimport java.io.PrintStream\n");
    if (decimal) put(&out, "import java.math.BigDecimal\n");
    if (use.float_text) put(&out, "import java.math.MathContext\n");
    if (decimal) put(&out, "import java.math.RoundingMode\n");
    if (failure) put(&out, "import kotlin.system.exitProcess\n");
    put(&out, "\n");
    runtime(&out, &use);
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        size_t target = statement->value.assignment.variable;
        put(&out, "val "); variable(&out, target); put(&out, ": ");
        put(&out, type_name(program->variables[target].type)); put(&out, " = ");
        value(&out, statement->value.assignment.expression); put(&out, "\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, "fun "); function_name(&out, function); put(&out, "(");
        parameters(&out, function, false);
        put(&out, "): "); put(&out, type_name(function->type)); put(&out, " {\n");
        parameters(&out, function, true);
        block(&out, function->body, 1);
        put(&out, "}\n\n");
    }
    put(&out, "fun main() {\n");
    block(&out, program->main, 1);
    put(&out, "}\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "kotlin", ".kt", emit, true, false};
    return &generator;
}
