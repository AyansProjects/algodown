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
        if (expr->value.integer == INT64_MIN) put(out, "Long.MinValue");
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
        quoted(out, expr->value.text, NULL, ESCAPE_RAW, "\\u%04X");
        break;
    case MD_VARIABLE:
        variable(out, expr->value.variable);
        break;
    case MD_BIND:
        put(out, "{ val "); variable(out, expr->value.binding.variable); put(out, " = ");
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
            expression(out, expr->value.operands.left); put(out, ".toString");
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
    case MD_TO_FLOAT: expression(out, expr->value.operands.left); put(out, ".toDouble"); break;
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

static void block(Emitter *out, MdBlock body, unsigned depth, size_t loop);

static void condition(Emitter *out, size_t index) {
    out->bare = true;
    expression(out, index);
}

static void value(Emitter *out, size_t index) {
    out->bare = true;
    expression(out, index);
}

static void if_chain(Emitter *out, const MdStatement *statement, unsigned depth, size_t loop) {
    put(out, "if ("); condition(out, statement->value.branch.condition); put(out, ") {\n");
    block(out, statement->value.branch.body, depth + 1, loop);
    indent_by(out, depth, "  ");
    MdBlock alternate = statement->value.branch.alternate;
    const MdStatement *next = else_if(out->program, alternate);
    if (next) {
        put(out, "} else ");
        if_chain(out, next, depth, loop);
        return;
    }
    if (!empty_block(alternate)) {
        put(out, "} else {\n");
        block(out, alternate, depth + 1, loop);
        indent_by(out, depth, "  ");
    }
    put(out, "}\n");
}

/* Scala has no break or continue: a labelled boundary around the loop or around its body stands in. */
static void loop_body(Emitter *out, const MdStatement *statement, MdBlock body, size_t index, unsigned depth) {
    bool continues = loop_continues(out->program, body);
    if (continues) {
        indent_by(out, depth + 1, "  ");
        putf(out, "boundary { (md_continue_%zu: boundary.Label[Unit]) ?=>\n", index);
    }
    if (statement->kind == MD_RANGE) {
        RangeShape shape = range_shape(out->program, statement);
        indent_by(out, depth + 1 + continues, "  ");
        put(out, shape.own_cursor ? "var " : "val "); variable(out, statement->value.range.variable);
        putf(out, " = md_cursor_%zu\n", index);
        indent_by(out, depth + 1 + continues, "  ");
        if (shape.unit_step) putf(out, "md_cursor_%zu %s= 1\n", index, shape.ascending ? "+" : "-");
        else {
            putf(out, "md_cursor_%zu = mdNextRange(md_cursor_%zu, ", index, index);
            if (shape.known_step) expression(out, statement->value.range.step); else putf(out, "md_step_%zu", index);
            put(out, ", ");
            if (shape.literal_stop) expression(out, statement->value.range.stop); else putf(out, "md_stop_%zu", index);
            put(out, ")\n");
        }
    }
    block(out, body, depth + 1 + continues, index);
    if (continues) {
        indent_by(out, depth + 1, "  "); put(out, "}\n");
    }
}

static void loop(Emitter *out, const MdStatement *statement, size_t index, unsigned depth) {
    MdBlock body = statement->kind == MD_RANGE ? statement->value.range.body : statement->value.branch.body;
    bool breaks = loop_breaks(out->program, body);
    if (statement->kind == MD_RANGE) {
        RangeShape shape = range_shape(out->program, statement);
        putf(out, "var md_cursor_%zu = ", index); value(out, statement->value.range.start); put(out, "\n");
        if (!shape.literal_stop) {
            indent_by(out, depth, "  ");
            putf(out, "val md_stop_%zu = ", index); value(out, statement->value.range.stop); put(out, "\n");
        }
        if (!shape.known_step) {
            indent_by(out, depth, "  ");
            putf(out, "val md_step_%zu = mdRangeStep(", index); value(out, statement->value.range.step); put(out, ")\n");
        }
        indent_by(out, depth, "  ");
    }
    if (breaks) {
        putf(out, "boundary { (md_break_%zu: boundary.Label[Unit]) ?=>\n", index);
        indent_by(out, ++depth, "  ");
    }
    put(out, "while (");
    if (statement->kind == MD_WHILE) condition(out, statement->value.branch.condition);
    else {
        RangeShape shape = range_shape(out->program, statement);
        char stop[48];
        if (shape.literal_stop) {
            int64_t limit = 0;
            constant_int(out->program, statement->value.range.stop, &limit);
            if (limit == INT64_MIN) snprintf(stop, sizeof(stop), "Long.MinValue");
            else snprintf(stop, sizeof(stop), "%" PRId64 "L", limit);
        } else snprintf(stop, sizeof(stop), "md_stop_%zu", index);
        if (shape.known_step) putf(out, "md_cursor_%zu %s %s", index, shape.ascending ? "<" : ">", stop);
        else putf(out, "if (md_step_%zu > 0) md_cursor_%zu < %s else md_cursor_%zu > %s", index, index, stop, index, stop);
    }
    put(out, ") {\n");
    loop_body(out, statement, body, index, depth);
    indent_by(out, depth, "  "); put(out, "}\n");
    if (breaks) {
        indent_by(out, depth - 1, "  "); put(out, "}\n");
    }
}

static void block_with_storage(Emitter *out, MdBlock body, unsigned depth, size_t loop_index, bool fields) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent_by(out, depth, "  ");
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN: {
            size_t target = statement->value.assignment.variable;
            bool declare = statement->kind == MD_DECLARE && !fields;
            if (declare) put(out, reassigned(program, target) ? "var " : "val ");
            variable(out, target);
            if (declare) {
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
            if_chain(out, statement, depth, loop_index);
            break;
        case MD_WHILE: case MD_RANGE:
            loop(out, statement, i, depth);
            break;
        case MD_RETURN:
            put(out, "return "); value(out, statement->value.expression); put(out, "\n");
            break;
        case MD_BREAK: putf(out, "break()(using md_break_%zu)\n", loop_index); break;
        case MD_CONTINUE: putf(out, "break()(using md_continue_%zu)\n", loop_index); break;
        case MD_PASS: put(out, "// no operation\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        }
        if (statement_ends(program, statement)) break;
    }
}

static void block(Emitter *out, MdBlock body, unsigned depth, size_t loop_index) {
    block_with_storage(out, body, depth, loop_index, false);
}

static bool fails(const Usage *use) {
    return use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_REPEAT] || use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
}

static void runtime(Emitter *out, const Usage *use) {
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "  def mdUtf8Char(code: Long): String =\n"
                 "    if code <= 0 || code > 0x10ffffL || (code >= 0xd800L && code <= 0xdfffL) then \"\"\n"
                 "    else new String(Character.toChars(code.toInt))\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "  def mdUtf8Byte(text: String, offset: Long): Long =\n"
                 "    val bytes = text.getBytes(java.nio.charset.StandardCharsets.UTF_8)\n"
                 "    if offset >= 0 && offset < bytes.length then (bytes(offset.toInt) & 255).toLong else -1L\n"
                 "\n");
    }
    if (use->print) {
        put(out, "  private val mdOut = new PrintStream(new FileOutputStream(FileDescriptor.out), true, \"UTF-8\")\n\n"
                 "  def mdPrint(values: Any*): Unit = {\n"
                 "    val texts = values.map {\n"
                 "      case flag: Boolean => mdBoolText(flag)\n");
        if (use->printed[MD_FLOAT]) put(out, "      case number: Double => mdFloatText(number)\n");
        put(out, "      case other => other.toString\n"
                 "    }\n"
                 "    mdOut.print(texts.mkString(\"\", \" \", \"\\n\"))\n"
                 "  }\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) {
        put(out, "  def mdBoolText(value: Boolean): String = if (value) \"True\" else \"False\"\n\n");
    }
    if (use->float_text) {
        put(out, "  /** Python's repr: the shortest decimal that reads back as the same double. */\n"
                 "  def mdFloatText(value: Double): String = {\n"
                 "    if (value.isNaN) return \"nan\"\n"
                 "    if (value.isInfinite) return if (value > 0) \"inf\" else \"-inf\"\n"
                 "    if (value == 0) return if (1 / value < 0) \"-0.0\" else \"0.0\"\n"
                 "    val exact = new BigDecimal(value)\n"
                 "    var shortest = exact\n"
                 "    var precision = 1\n"
                 "    shortest = exact.round(new MathContext(precision, RoundingMode.HALF_EVEN))\n"
                 "    while (shortest.doubleValue != value && precision < 17) {\n"
                 "      precision += 1\n"
                 "      shortest = exact.round(new MathContext(precision, RoundingMode.HALF_EVEN))\n"
                 "    }\n"
                 "    var digits = shortest.unscaledValue.abs.toString\n"
                 "    val exponent = digits.length - 1 - shortest.scale\n"
                 "    digits = digits.reverse.dropWhile(_ == '0').reverse\n"
                 "    val text =\n"
                 "      if (exponent < -4 || exponent >= 16) {\n"
                 "        val fraction = if (digits.length > 1) s\"${digits.head}.${digits.tail}\" else digits\n"
                 "        fraction + (if (exponent < 0) \"e-\" else \"e+\") + f\"${Math.abs(exponent)}%02d\"\n"
                 "      } else if (exponent < 0) \"0.\" + \"0\" * (-exponent - 1) + digits\n"
                 "      else if (digits.length <= exponent + 1) digits + \"0\" * (exponent + 1 - digits.length) + \".0\"\n"
                 "      else digits.substring(0, exponent + 1) + \".\" + digits.substring(exponent + 1)\n"
                 "    if (value < 0) \"-\" + text else text\n"
                 "  }\n\n");
    }
    if (fails(use)) {
        put(out, "  def mdFailure(message: String): Nothing = {\n"
                 "    System.out.flush()\n"
                 "    System.err.println(\"error: \" + message)\n"
                 "    sys.exit(1)\n"
                 "  }\n\n");
    }
    if (use->any[MD_LENGTH]) put(out, "  def mdLength(text: String): Long = text.codePointCount(0, text.length).toLong\n\n");
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "  def mdFloorDivide(a: Long, b: Long): Long = {\n"
                 "    if (b == 0) mdFailure(\"integer division by zero\")\n"
                 "    Math.floorDiv(a, b)\n"
                 "  }\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "  def mdModulo(a: Long, b: Long): Long = {\n"
                 "    if (b == 0) mdFailure(\"integer modulo by zero\")\n"
                 "    Math.floorMod(a, b)\n"
                 "  }\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "  def mdFloatDivide(a: Double, b: Double): Double = {\n"
                 "    if (b == 0) mdFailure(\"float division by zero\")\n"
                 "    a / b\n"
                 "  }\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "  def mdFloatFloor(a: Double, b: Double): Double = {\n"
                 "    if (b == 0) mdFailure(\"float floor division by zero\")\n"
                 "    val r = a % b\n"
                 "    var q = (a - r) / b\n"
                 "    if (r != 0 && (r < 0) != (b < 0)) q -= 1\n"
                 "    if (q == 0) return Math.copySign(0.0, a / b)\n"
                 "    val floor = Math.floor(q)\n"
                 "    if (q - floor > 0.5) floor + 1 else floor\n"
                 "  }\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "  def mdFloatModulo(a: Double, b: Double): Double = {\n"
                 "    if (b == 0) mdFailure(\"float modulo by zero\")\n"
                 "    val r = a % b\n"
                 "    if (r == 0) Math.copySign(0.0, b)\n"
                 "    else if ((r < 0) != (b < 0)) r + b\n"
                 "    else r\n"
                 "  }\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "  def mdPower(base: Long, exponent: Long): Long = {\n"
                 "    if (exponent < 0) mdFailure(\"negative exponent for an int power\")\n"
                 "    var result = 1L\n"
                 "    var factor = base\n"
                 "    var remaining = exponent\n"
                 "    while (remaining > 0) {\n"
                 "      if ((remaining & 1L) != 0) result *= factor\n"
                 "      remaining >>= 1\n"
                 "      if (remaining != 0) factor *= factor\n"
                 "    }\n"
                 "    result\n"
                 "  }\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "  def mdRepeat(text: String, count: Long): String = {\n"
                 "    if (count <= 0 || text.isEmpty) return \"\"\n"
                 "    if (count > Int.MaxValue / text.length) mdFailure(\"text is too long\")\n"
                 "    text * count.toInt\n"
                 "  }\n\n");
    }
    if (use->on_int[MD_MIN]) put(out, "  def mdMin(a: Long, b: Long): Long = if (b < a) b else a\n\n");
    if (use->on_float[MD_MIN]) put(out, "  def mdMin(a: Double, b: Double): Double = if (b < a) b else a\n\n");
    if (use->on_int[MD_MAX]) put(out, "  def mdMax(a: Long, b: Long): Long = if (b > a) b else a\n\n");
    if (use->on_float[MD_MAX]) put(out, "  def mdMax(a: Double, b: Double): Double = if (b > a) b else a\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "  def mdRoundInt(value: Double): Long = {\n"
                 "    val rounded = Math.rint(value)\n"
                 "    if (!(rounded >= -9.223372036854775808e18 && rounded < 9.223372036854775808e18)) {\n"
                 "      mdFailure(\"cannot convert float to int\")\n"
                 "    }\n"
                 "    rounded.toLong\n"
                 "  }\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "  /** Rounds the exact binary value to decimal places, ties to even, as Python does. */\n"
                 "  def mdRoundTo(value: Double, digits: Long): Double = {\n"
                 "    if (digits < 0 || digits > 100) mdFailure(\"round precision must be between 0 and 100\")\n"
                 "    if (value.isNaN || value.isInfinite || value == 0) return value\n"
                 "    val result = new BigDecimal(value).setScale(digits.toInt, RoundingMode.HALF_EVEN).doubleValue\n"
                 "    if (result == 0) Math.copySign(0.0, value) else result\n"
                 "  }\n\n");
    }
    if (use->range) {
        put(out, "  def mdRangeStep(step: Long): Long = {\n"
                 "    if (step == 0) mdFailure(\"range() step must not be zero\")\n"
                 "    step\n"
                 "  }\n\n"
                 "  def mdNextRange(position: Long, step: Long, stop: Long): Long =\n"
                 "    if (if (step > 0) position > Long.MaxValue - step else position < Long.MinValue - step) stop\n"
                 "    else position + step\n\n");
    }
}

static bool uses_boundary(const MdProgram *program) {
    for (size_t i = 0; i < program->statement_count; ++i) {
        const MdStatement *statement = &program->statements[i];
        if (statement->kind == MD_BREAK || statement->kind == MD_CONTINUE) return true;
    }
    return false;
}

static void main_function(Emitter *out) {
    const MdProgram *program = out->program;
    MdBlock main = program->main;
    /* Leave room for Scala's boxing and varargs beneath the JVM method limit. */
    const size_t chunk_limit = 128;
    if (main.past - main.first <= chunk_limit) {
        put(out, "  def main(args: Array[String]): Unit = {\n");
        block(out, main, 2, SIZE_MAX);
        put(out, "  }\n");
        return;
    }

    put(out, "  private final class MdMain {\n");
    for (size_t i = main.first; i < main.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        if (statement->kind != MD_DECLARE) continue;
        size_t target = statement->value.assignment.variable;
        MdType type = program->variables[target].type;
        static const char *const initial[] = {"0L", "false", "\"\"", "0.0"};
        put(out, "    private var "); variable(out, target);
        putf(out, ": %s = %s\n", type_name(type), initial[type]);
    }
    size_t count = 0;
    for (size_t first = main.first; first < main.past;) {
        size_t past = program->statements[first].next;
        while (past < main.past && program->statements[past].next - first <= chunk_limit) {
            past = program->statements[past].next;
        }
        putf(out, "\n    private def part%zu(): Unit = {\n", count++);
        block_with_storage(out, (MdBlock){first, past}, 3, SIZE_MAX, true);
        put(out, "    }\n");
        first = past;
    }
    put(out, "\n    def run(): Unit = {\n");
    for (size_t i = 0; i < count; ++i) putf(out, "      part%zu()\n", i);
    put(out, "    }\n  }\n\n"
             "  def main(args: Array[String]): Unit = new MdMain().run()\n");
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    bool decimal = use.float_text || use.any[MD_ROUND_TO];
    put(&out, "// Generated by Markdown Code.\n");
    if (use.print) put(&out, "import java.io.{FileDescriptor, FileOutputStream, PrintStream}\n");
    if (decimal) put(&out, "import java.math.{BigDecimal, MathContext, RoundingMode}\n");
    if (uses_boundary(program)) put(&out, "import scala.util.boundary\nimport scala.util.boundary.break\n");
    put(&out, "\nobject "); pascal_case(&out, program->project); put(&out, " {\n");
    runtime(&out, &use);
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        size_t target = statement->value.assignment.variable;
        put(&out, "  val "); variable(&out, target); put(&out, ": ");
        put(&out, type_name(program->variables[target].type)); put(&out, " = ");
        value(&out, statement->value.assignment.expression); put(&out, "\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, "  def "); function_name(&out, function); put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (j) put(&out, ", ");
            numbered_name(&out, block_assigns(program, function->body, parameter) ? "md_arg_" : "md_var_", parameter);
            put(&out, ": "); put(&out, type_name(program->variables[parameter].type));
        }
        put(&out, "): "); put(&out, type_name(function->type)); put(&out, " = {\n");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (!block_assigns(program, function->body, parameter)) continue;
            put(&out, "    var "); variable(&out, parameter); put(&out, " = ");
            numbered_name(&out, "md_arg_", parameter); put(&out, "\n");
        }
        block(&out, function->body, 2, SIZE_MAX);
        put(&out, "  }\n\n");
    }
    main_function(&out);
    put(&out, "}\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "scala", ".scala", emit, true, false};
    return &generator;
}
