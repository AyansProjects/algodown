#include "../../core/pack.h"

static void expression(Emitter *out, size_t index);

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "long";
    case MD_FLOAT: return "double";
    case MD_BOOL: return "boolean";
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
        quoted(out, expr->value.text, NULL, ESCAPE_UTF16, "\\u%04X");
        break;
    case MD_VARIABLE:
        variable(out, expr->value.variable);
        break;
    case MD_BIND:
        put(out, "(mdLet("); variable(out, expr->value.binding.variable); put(out, " = ");
        expression(out, expr->value.binding.initializer); put(out, ") ? ");
        expression(out, expr->value.binding.body);
        static const char *const defaults[] = {"0L", "false", "\"\"", "0.0"};
        put(out, " : "); put(out, defaults[expr->type]); put(out, ")");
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
        put(out, from == MD_INT ? "Long.toString(" : from == MD_BOOL ? "mdBoolText(" : "mdFloatText(");
        out->bare = true; expression(out, expr->value.operands.left); put(out, ")");
        break;
    }
    case MD_FAILURE:
        put(out, "mdAbort(");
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
    case MD_TO_FLOAT: put(out, "((double) "); expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_ABS: put(out, "Math.abs("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_ROUND_INT: put(out, "mdRoundInt("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_NEGATE: case MD_NOT:
        put(out, paren ? "(" : ""); put(out, expr->kind == MD_NOT ? "!" : "-");
        expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    default: {
        size_t left = expr->value.operands.left, right = expr->value.operands.right;
        bool text = program->expressions[left].type == MD_TEXT;
        if (text && (expr->kind == MD_EQUAL || expr->kind == MD_NOT_EQUAL)) {
            put(out, expr->kind == MD_EQUAL ? "" : "!");
            expression(out, left); put(out, ".equals("); out->bare = true; expression(out, right); put(out, ")");
            break;
        }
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

static void declare_binding(Emitter *out, size_t index, unsigned depth) {
    size_t binding = out->program->expressions[index].value.binding.variable;
    indent_by(out, depth, "    ");
    put(out, depth == 1 ? "private static " : "");
    put(out, type_name(out->program->variables[binding].type)); put(out, " ");
    variable(out, binding); put(out, ";\n");
}

static void declare_bindings(Emitter *out, const MdStatement *statement, unsigned depth) {
    const MdProgram *program = out->program;
    statement_expressions(program, statement, declare_binding, out, depth);
    if (statement->kind != MD_IF) return;
    for (const MdStatement *next = else_if(program, statement->value.branch.alternate); next;
         next = else_if(program, next->value.branch.alternate)) {
        statement_expressions(program, next, declare_binding, out, depth);
    }
}

#define MD_SOURCE_COMMENT "//"
#include "../../core/scalar_source.h"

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
        source_ref(out, out->program, next->line);
        indent_by(out, depth, "    ");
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
    put(out, "for (long "); counter(out, statement, shape, index);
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
        indent_by(out, depth + 1, "    ");
        put(out, "long "); variable(out, statement->value.range.variable); putf(out, " = md_cursor_%zu;\n", index);
    }
    block(out, statement->value.range.body, depth + 1);
    indent_by(out, depth, "    "); put(out, "}\n");
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent_by(out, depth, "    ");
        source_ref(out, program, statement->line);
        declare_bindings(out, statement, depth);
        indent_by(out, depth, "    ");
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN: {
            size_t target = statement->value.assignment.variable;
            if (statement->kind == MD_DECLARE) {
                put(out, type_name(program->variables[target].type)); put(out, " ");
            }
            variable(out, target); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, ";\n");
            break;
        }
        case MD_PRINT:
            put(out, "mdPrint("); arguments(out, statement->value.first_argument); put(out, ");\n");
            break;
        case MD_IF:
            if_chain(out, statement, depth);
            break;
        case MD_WHILE: {
            const MdExpr *test = &program->expressions[statement->value.branch.condition];
            put(out, "while (");
            /* `while (false)` would make the body unreachable, which javac rejects. */
            if (test->kind == MD_BOOLEAN && !test->value.boolean) put(out, "Boolean.FALSE");
            else condition(out, statement->value.branch.condition);
            put(out, ") {\n");
            block(out, statement->value.branch.body, depth + 1);
            indent_by(out, depth, "    "); put(out, "}\n");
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

static void runtime(Emitter *out, const Usage *use) {
    bool failure = use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_REPEAT] || use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
    if (use->print) {
        put(out, "    private static final PrintStream MD_OUT =\n"
                 "        new PrintStream(new FileOutputStream(FileDescriptor.out), true, StandardCharsets.UTF_8);\n\n"
                 "    private static void mdPrint(Object... values) {\n"
                 "        StringBuilder line = new StringBuilder();\n"
                 "        for (int i = 0; i < values.length; i++) {\n"
                 "            if (i > 0) line.append(' ');\n"
                 "            Object value = values[i];\n"
                 "            if (value instanceof Boolean) line.append(mdBoolText((Boolean) value));\n");
        if (use->printed[MD_FLOAT]) {
            put(out, "            else if (value instanceof Double) line.append(mdFloatText((Double) value));\n");
        }
        put(out, "            else line.append(value);\n"
                 "        }\n"
                 "        MD_OUT.print(line.append('\\n'));\n"
                 "    }\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) {
        put(out, "    private static String mdBoolText(boolean value) {\n"
                 "        return value ? \"True\" : \"False\";\n"
                 "    }\n\n");
    }
    if (use->float_text) {
        put(out, "    /** Python's repr: the shortest decimal that reads back as the same double. */\n"
                 "    private static String mdFloatText(double value) {\n"
                 "        if (Double.isNaN(value)) return \"nan\";\n"
                 "        if (Double.isInfinite(value)) return value > 0 ? \"inf\" : \"-inf\";\n"
                 "        if (value == 0) return 1 / value < 0 ? \"-0.0\" : \"0.0\";\n"
                 "        BigDecimal exact = new BigDecimal(value), shortest = exact;\n"
                 "        for (int precision = 1; precision <= 17; precision++) {\n"
                 "            shortest = exact.round(new MathContext(precision, RoundingMode.HALF_EVEN));\n"
                 "            if (shortest.doubleValue() == value) break;\n"
                 "        }\n"
                 "        String digits = shortest.unscaledValue().abs().toString();\n"
                 "        int exponent = digits.length() - 1 - shortest.scale();\n"
                 "        digits = digits.replaceFirst(\"0+$\", \"\");\n"
                 "        String text;\n"
                 "        if (exponent < -4 || exponent >= 16) {\n"
                 "            String fraction = digits.length() > 1 ? digits.charAt(0) + \".\" + digits.substring(1) : digits;\n"
                 "            text = fraction + (exponent < 0 ? \"e-\" : \"e+\") + (Math.abs(exponent) < 10 ? \"0\" : \"\") + Math.abs(exponent);\n"
                 "        } else if (exponent < 0) {\n"
                 "            text = \"0.\" + \"0\".repeat(-exponent - 1) + digits;\n"
                 "        } else if (digits.length() <= exponent + 1) {\n"
                 "            text = digits + \"0\".repeat(exponent + 1 - digits.length()) + \".0\";\n"
                 "        } else {\n"
                 "            text = digits.substring(0, exponent + 1) + \".\" + digits.substring(exponent + 1);\n"
                 "        }\n"
                 "        return value < 0 ? \"-\" + text : text;\n"
                 "    }\n\n");
    }
    if (failure) {
        put(out, "    private static RuntimeException mdFailure(String message) {\n"
                 "        System.out.flush();\n"
                 "        System.err.println(\"error: \" + message);\n"
                 "        System.exit(1);\n"
                 "        return new IllegalStateException(message);\n"
                 "    }\n\n");
    }
    if (use->any[MD_BIND]) {
        put(out, "    /** Evaluates a binding's initializer before its body. */\n"
                 "    private static boolean mdLet(Object value) {\n"
                 "        return true;\n"
                 "    }\n\n");
    }
    if (use->any[MD_FAILURE]) {
        put(out, "    private static String mdAbort(String message) { throw mdFailure(message); }\n"
                 "\n");
    }
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "    static String mdUtf8Char(long code) {\n"
                 "        if (code <= 0 || code > 0x10ffffL || code >= 0xd800L && code <= 0xdfffL) return \"\";\n"
                 "        return new String(Character.toChars((int)code));\n"
                 "    }\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "    static long mdUtf8Byte(String text, long offset) {\n"
                 "        byte[] bytes = text.getBytes(java.nio.charset.StandardCharsets.UTF_8);\n"
                 "        return offset >= 0 && offset < bytes.length ? Byte.toUnsignedInt(bytes[(int) offset]) : -1;\n"
                 "    }\n"
                 "\n");
    }
    if (use->any[MD_LENGTH]) {
        put(out, "    private static long mdLength(String text) {\n"
                 "        return text.codePointCount(0, text.length());\n"
                 "    }\n\n");
    }
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "    private static long mdFloorDivide(long a, long b) {\n"
                 "        if (b == 0) throw mdFailure(\"integer division by zero\");\n"
                 "        return Math.floorDiv(a, b);\n"
                 "    }\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "    private static long mdModulo(long a, long b) {\n"
                 "        if (b == 0) throw mdFailure(\"integer modulo by zero\");\n"
                 "        return Math.floorMod(a, b);\n"
                 "    }\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "    private static double mdFloatDivide(double a, double b) {\n"
                 "        if (b == 0) throw mdFailure(\"float division by zero\");\n"
                 "        return a / b;\n"
                 "    }\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "    private static double mdFloatFloor(double a, double b) {\n"
                 "        if (b == 0) throw mdFailure(\"float floor division by zero\");\n"
                 "        double r = a % b;\n"
                 "        double q = (a - r) / b;\n"
                 "        if (r != 0 && (r < 0) != (b < 0)) q -= 1;\n"
                 "        if (q == 0) return Math.copySign(0.0, a / b);\n"
                 "        double floor = Math.floor(q);\n"
                 "        return q - floor > 0.5 ? floor + 1 : floor;\n"
                 "    }\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "    private static double mdFloatModulo(double a, double b) {\n"
                 "        if (b == 0) throw mdFailure(\"float modulo by zero\");\n"
                 "        double r = a % b;\n"
                 "        if (r == 0) return Math.copySign(0.0, b);\n"
                 "        return (r < 0) != (b < 0) ? r + b : r;\n"
                 "    }\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "    private static long mdPower(long base, long exponent) {\n"
                 "        if (exponent < 0) throw mdFailure(\"negative exponent for an int power\");\n"
                 "        long result = 1;\n"
                 "        while (exponent > 0) {\n"
                 "            if ((exponent & 1) != 0) result *= base;\n"
                 "            exponent >>= 1;\n"
                 "            if (exponent != 0) base *= base;\n"
                 "        }\n"
                 "        return result;\n"
                 "    }\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "    private static String mdRepeat(String text, long count) {\n"
                 "        if (count <= 0 || text.isEmpty()) return \"\";\n"
                 "        if (count > Integer.MAX_VALUE / text.length()) throw mdFailure(\"text is too long\");\n"
                 "        return text.repeat((int) count);\n"
                 "    }\n\n");
    }
    if (use->on_int[MD_MIN]) put(out, "    private static long mdMin(long a, long b) {\n        return b < a ? b : a;\n    }\n\n");
    if (use->on_float[MD_MIN]) put(out, "    private static double mdMin(double a, double b) {\n        return b < a ? b : a;\n    }\n\n");
    if (use->on_int[MD_MAX]) put(out, "    private static long mdMax(long a, long b) {\n        return b > a ? b : a;\n    }\n\n");
    if (use->on_float[MD_MAX]) put(out, "    private static double mdMax(double a, double b) {\n        return b > a ? b : a;\n    }\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "    private static long mdRoundInt(double value) {\n"
                 "        double rounded = Math.rint(value);\n"
                 "        if (!(rounded >= -0x1p63 && rounded < 0x1p63)) throw mdFailure(\"cannot convert float to int\");\n"
                 "        return (long) rounded;\n"
                 "    }\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "    /** Rounds the exact binary value to decimal places, ties to even, as Python does. */\n"
                 "    private static double mdRoundTo(double value, long digits) {\n"
                 "        if (digits < 0 || digits > 100) throw mdFailure(\"round precision must be between 0 and 100\");\n"
                 "        if (Double.isNaN(value) || Double.isInfinite(value) || value == 0) return value;\n"
                 "        double result = new BigDecimal(value).setScale((int) digits, RoundingMode.HALF_EVEN).doubleValue();\n"
                 "        return result == 0 ? Math.copySign(0.0, value) : result;\n"
                 "    }\n\n");
    }
    if (use->range) {
        put(out, "    private static long mdRangeStep(long step) {\n"
                 "        if (step == 0) throw mdFailure(\"range() step must not be zero\");\n"
                 "        return step;\n"
                 "    }\n\n"
                 "    private static long mdNextRange(long position, long step, long stop) {\n"
                 "        if (step > 0 ? position > Long.MAX_VALUE - step : position < Long.MIN_VALUE - step) return stop;\n"
                 "        return position + step;\n"
                 "    }\n\n");
    }
}

static bool emit_program(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    source_ref(&out, program, 0);
    Usage use = program_usage(program);
    bool decimal = use.float_text || use.any[MD_ROUND_TO];
    put(&out, "// Generated by Markdown Code.\n");
    if (use.print || decimal) put(&out, "\n");
    if (use.print) {
        put(&out, "import java.io.FileDescriptor;\nimport java.io.FileOutputStream;\nimport java.io.PrintStream;\n");
    }
    if (decimal) put(&out, "import java.math.BigDecimal;\n");
    if (use.float_text) put(&out, "import java.math.MathContext;\n");
    if (decimal) put(&out, "import java.math.RoundingMode;\n");
    if (use.print) put(&out, "import java.nio.charset.StandardCharsets;\n");
    put(&out, "\nfinal class "); pascal_case(&out, program->project); put(&out, " {\n");
    runtime(&out, &use);
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        source_ref(&out, program, program->statements[i].line);
        const MdStatement *statement = &program->statements[i];
        declare_bindings(&out, statement, 1);
        size_t target = statement->value.assignment.variable;
        put(&out, "    private static final "); put(&out, type_name(program->variables[target].type));
        put(&out, " "); variable(&out, target); put(&out, " = ");
        value(&out, statement->value.assignment.expression); put(&out, ";\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        source_ref(&out, program, function->line);
        put(&out, "    private static "); put(&out, type_name(function->type)); put(&out, " ");
        function_name(&out, function); put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (j) put(&out, ", ");
            put(&out, type_name(program->variables[parameter].type)); put(&out, " ");
            variable(&out, parameter);
        }
        put(&out, ") {\n");
        block(&out, function->body, 2);
        put(&out, "    }\n\n");
    }
    put(&out, "    public static void main(String[] args) {\n");
    block(&out, program->main, 2);
    put(&out, "    }\n}\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "java", ".java", emit, true, false};
    return &generator;
}
