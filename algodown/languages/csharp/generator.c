#include "../../core/pack.h"

static void expression(Emitter *out, size_t index);

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "long";
    case MD_FLOAT: return "double";
    case MD_BOOL: return "bool";
    case MD_TEXT: return "string";
    }
    return "object";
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
    case MD_FLOOR_DIVIDE: return real ? "MdFloatFloor" : "MdFloorDivide";
    case MD_MODULO: return real ? "MdFloatModulo" : "MdModulo";
    case MD_DIVIDE: return "MdFloatDivide";
    case MD_POWER: return "MdPower";
    case MD_REPEAT: return "MdRepeat";
    case MD_MIN: return "MdMin";
    case MD_MAX: return "MdMax";
    case MD_ROUND_TO: return "MdRoundTo";
    default: return NULL;
    }
}

static void expression(Emitter *out, size_t index) {
    const MdProgram *program = out->program;
    const MdExpr *expr = &program->expressions[index];
    bool paren = wrap(out);
    switch (expr->kind) {
    case MD_INTEGER:
        if (expr->value.integer == INT64_MIN) put(out, "long.MinValue");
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
        put(out, "(MdLet("); variable(out, expr->value.binding.variable); put(out, " = ");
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
        put(out, from == MD_INT ? "" : from == MD_BOOL ? "MdBoolText(" : "MdFloatText(");
        out->bare = from != MD_INT; expression(out, expr->value.operands.left);
        put(out, from == MD_INT ? ".ToString(CultureInfo.InvariantCulture)" : ")");
        break;
    }
    case MD_FAILURE:
        put(out, "MdAbort(");
        expression(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "MdUtf8Char(");
        expression(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "MdUtf8Byte(");
        expression(out, expr->value.operands.left);
        put(out, ", ");
        expression(out, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_LENGTH: put(out, "MdLength("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_TO_FLOAT: put(out, "((double) "); expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_ABS: put(out, expr->type == MD_INT ? "MdAbs(" : "Math.Abs("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_ROUND_INT: put(out, "MdRoundInt("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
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

static void declare_binding(Emitter *out, size_t index, unsigned depth) {
    size_t binding = out->program->expressions[index].value.binding.variable;
    indent_by(out, depth, "    ");
    put(out, depth == 1 ? "static " : "");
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
        putf(out, ", md_step_%zu = MdRangeStep(", index); value(out, statement->value.range.step); put(out, ")");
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
        put(out, " = MdNextRange("); counter(out, statement, shape, index); put(out, ", ");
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
            put(out, "MdPrint("); arguments(out, statement->value.first_argument); put(out, ");\n");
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
    if (use->any[MD_FAILURE]) {
        put(out, "    static string MdAbort(string message) { throw MdFailure(message); }\n"
                 "\n");
    }
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "    static string MdUtf8Char(long code) {\n"
                 "        if (code <= 0 || code > 0x10ffff || code >= 0xd800 && code <= 0xdfff) return \"\";\n"
                 "        return char.ConvertFromUtf32((int)code);\n"
                 "    }\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "static long MdUtf8Byte(string text, long offset)\n"
                 "{\n"
                 "    byte[] bytes = System.Text.Encoding.UTF8.GetBytes(text);\n"
                 "    return offset >= 0 && offset < bytes.LongLength ? bytes[(int)offset] : -1;\n"
                 "}\n"
                 "\n");
    }
    bool failure = use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_REPEAT] || use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
    if (use->print) {
        put(out, "    static readonly TextWriter MdOut =\n"
                 "        new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true, NewLine = \"\\n\" };\n\n"
                 "    static void MdPrint(params object[] values) {\n"
                 "        var line = new StringBuilder();\n"
                 "        for (int i = 0; i < values.Length; i++) {\n"
                 "            if (i > 0) line.Append(' ');\n"
                 "            line.Append(values[i] switch {\n"
                 "                bool flag => MdBoolText(flag),\n");
        if (use->printed[MD_FLOAT]) put(out, "                double number => MdFloatText(number),\n");
        put(out, "                long whole => whole.ToString(CultureInfo.InvariantCulture),\n"
                 "                var other => other,\n"
                 "            });\n"
                 "        }\n"
                 "        MdOut.WriteLine(line.ToString());\n"
                 "    }\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) {
        put(out, "    static string MdBoolText(bool value) => value ? \"True\" : \"False\";\n\n");
    }
    if (use->float_text) {
        put(out, "    /// <summary>Python's repr: the shortest decimal that reads back as the same double.</summary>\n"
                 "    static string MdFloatText(double value) {\n"
                 "        if (double.IsNaN(value)) return \"nan\";\n"
                 "        if (double.IsInfinity(value)) return value > 0 ? \"inf\" : \"-inf\";\n"
                 "        if (value == 0) return double.IsNegative(value) ? \"-0.0\" : \"0.0\";\n"
                 "        string shortest = Math.Abs(value).ToString(\"R\", CultureInfo.InvariantCulture);\n"
                 "        int mark = shortest.IndexOf('E');\n"
                 "        string mantissa = mark < 0 ? shortest : shortest.Substring(0, mark);\n"
                 "        int exponent = mark < 0 ? 0 : int.Parse(shortest.Substring(mark + 1), CultureInfo.InvariantCulture);\n"
                 "        int point = mantissa.IndexOf('.');\n"
                 "        string digits = point < 0 ? mantissa : mantissa.Remove(point, 1);\n"
                 "        exponent += (point < 0 ? mantissa.Length : point) - 1;\n"
                 "        int lead = 0;\n"
                 "        while (lead < digits.Length - 1 && digits[lead] == '0') { lead++; exponent--; }\n"
                 "        digits = digits.Substring(lead).TrimEnd('0');\n"
                 "        string text;\n"
                 "        if (exponent < -4 || exponent >= 16) {\n"
                 "            string fraction = digits.Length > 1 ? digits[0] + \".\" + digits.Substring(1) : digits;\n"
                 "            text = fraction + (exponent < 0 ? \"e-\" : \"e+\") + Math.Abs(exponent).ToString(\"00\", CultureInfo.InvariantCulture);\n"
                 "        } else if (exponent < 0) {\n"
                 "            text = \"0.\" + new string('0', -exponent - 1) + digits;\n"
                 "        } else if (digits.Length <= exponent + 1) {\n"
                 "            text = digits + new string('0', exponent + 1 - digits.Length) + \".0\";\n"
                 "        } else {\n"
                 "            text = digits.Substring(0, exponent + 1) + \".\" + digits.Substring(exponent + 1);\n"
                 "        }\n"
                 "        return value < 0 ? \"-\" + text : text;\n"
                 "    }\n\n");
    }
    if (failure) {
        put(out, "    static Exception MdFailure(string message) {\n"
                 "        Console.Out.Flush();\n"
                 "        Console.Error.WriteLine(\"error: \" + message);\n"
                 "        Environment.Exit(1);\n"
                 "        return new InvalidOperationException(message);\n"
                 "    }\n\n");
    }
    if (use->any[MD_BIND]) {
        put(out, "    /// <summary>Evaluates a binding's initializer before its body.</summary>\n"
                 "    static bool MdLet<T>(T value) => true;\n\n");
    }
    if (use->any[MD_LENGTH]) {
        put(out, "    static long MdLength(string text) {\n"
                 "        long count = 0;\n"
                 "        foreach (char unit in text) if (!char.IsLowSurrogate(unit)) count++;\n"
                 "        return count;\n"
                 "    }\n\n");
    }
    if (use->on_int[MD_ABS]) put(out, "    static long MdAbs(long value) => value < 0 ? -value : value;\n\n");
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "    static long MdFloorDivide(long a, long b) {\n"
                 "        if (b == 0) throw MdFailure(\"integer division by zero\");\n"
                 "        if (b == -1) return -a;\n"
                 "        long q = a / b;\n"
                 "        return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;\n"
                 "    }\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "    static long MdModulo(long a, long b) {\n"
                 "        if (b == 0) throw MdFailure(\"integer modulo by zero\");\n"
                 "        if (b == -1) return 0;\n"
                 "        long r = a % b;\n"
                 "        return (r != 0 && (r < 0) != (b < 0)) ? r + b : r;\n"
                 "    }\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "    static double MdFloatDivide(double a, double b) {\n"
                 "        if (b == 0) throw MdFailure(\"float division by zero\");\n"
                 "        return a / b;\n"
                 "    }\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "    static double MdFloatFloor(double a, double b) {\n"
                 "        if (b == 0) throw MdFailure(\"float floor division by zero\");\n"
                 "        double r = a % b;\n"
                 "        double q = (a - r) / b;\n"
                 "        if (r != 0 && (r < 0) != (b < 0)) q -= 1;\n"
                 "        if (q == 0) return Math.CopySign(0.0, a / b);\n"
                 "        double floor = Math.Floor(q);\n"
                 "        return q - floor > 0.5 ? floor + 1 : floor;\n"
                 "    }\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "    static double MdFloatModulo(double a, double b) {\n"
                 "        if (b == 0) throw MdFailure(\"float modulo by zero\");\n"
                 "        double r = a % b;\n"
                 "        if (r == 0) return Math.CopySign(0.0, b);\n"
                 "        return (r < 0) != (b < 0) ? r + b : r;\n"
                 "    }\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "    static long MdPower(long b, long exponent) {\n"
                 "        if (exponent < 0) throw MdFailure(\"negative exponent for an int power\");\n"
                 "        long result = 1;\n"
                 "        while (exponent > 0) {\n"
                 "            if ((exponent & 1) != 0) result *= b;\n"
                 "            exponent >>= 1;\n"
                 "            if (exponent != 0) b *= b;\n"
                 "        }\n"
                 "        return result;\n"
                 "    }\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "    static string MdRepeat(string text, long count) {\n"
                 "        if (count <= 0 || text.Length == 0) return \"\";\n"
                 "        if (count > int.MaxValue / text.Length) throw MdFailure(\"text is too long\");\n"
                 "        return new StringBuilder(text.Length * (int)count).Insert(0, text, (int)count).ToString();\n"
                 "    }\n\n");
    }
    if (use->on_int[MD_MIN]) put(out, "    static long MdMin(long a, long b) => b < a ? b : a;\n\n");
    if (use->on_float[MD_MIN]) put(out, "    static double MdMin(double a, double b) => b < a ? b : a;\n\n");
    if (use->on_int[MD_MAX]) put(out, "    static long MdMax(long a, long b) => b > a ? b : a;\n\n");
    if (use->on_float[MD_MAX]) put(out, "    static double MdMax(double a, double b) => b > a ? b : a;\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "    static long MdRoundInt(double value) {\n"
                 "        double rounded = Math.Round(value, MidpointRounding.ToEven);\n"
                 "        if (!(rounded >= -9223372036854775808.0 && rounded < 9223372036854775808.0)) {\n"
                 "            throw MdFailure(\"cannot convert float to int\");\n"
                 "        }\n"
                 "        return (long)rounded;\n"
                 "    }\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "    /// <summary>Rounds the exact binary value to decimal places, ties to even, as Python does.</summary>\n"
                 "    static double MdRoundTo(double value, long digits) {\n"
                 "        if (digits < 0 || digits > 100) throw MdFailure(\"round precision must be between 0 and 100\");\n"
                 "        if (!double.IsFinite(value) || value == 0) return value;\n"
                 "        long bits = BitConverter.DoubleToInt64Bits(value);\n"
                 "        int exponent = (int)((bits >> 52) & 0x7FF);\n"
                 "        long mantissa = bits & 0xFFFFFFFFFFFFFL;\n"
                 "        if (exponent == 0) exponent = 1; else mantissa |= 1L << 52;\n"
                 "        exponent -= 1075;\n"
                 "        if (exponent >= 0) return value;\n"
                 "        BigInteger divisor = BigInteger.One << -exponent;\n"
                 "        BigInteger units = BigInteger.DivRem(mantissa * BigInteger.Pow(10, (int)digits), divisor, out BigInteger rest);\n"
                 "        BigInteger twice = rest * 2;\n"
                 "        if (twice > divisor || (twice == divisor && !units.IsEven)) units += 1;\n"
                 "        double result = double.Parse(units.ToString() + \"E-\" + digits, CultureInfo.InvariantCulture);\n"
                 "        return value < 0 ? -result : result;\n"
                 "    }\n\n");
    }
    if (use->range) {
        put(out, "    static long MdRangeStep(long step) {\n"
                 "        if (step == 0) throw MdFailure(\"range() step must not be zero\");\n"
                 "        return step;\n"
                 "    }\n\n"
                 "    static long MdNextRange(long position, long step, long stop) {\n"
                 "        if (step > 0 ? position > long.MaxValue - step : position < long.MinValue - step) return stop;\n"
                 "        return position + step;\n"
                 "    }\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    put(&out, "// Generated by Markdown Code.\nusing System;\n");
    if (use.print || use.float_text || use.text_of[MD_INT] || use.any[MD_ROUND_TO]) put(&out, "using System.Globalization;\n");
    if (use.print) put(&out, "using System.IO;\n");
    if (use.any[MD_ROUND_TO]) put(&out, "using System.Numerics;\n");
    if (use.print || use.any[MD_REPEAT]) put(&out, "using System.Text;\n");
    put(&out, "\nstatic class "); pascal_case(&out, program->project); put(&out, " {\n");
    runtime(&out, &use);
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        declare_bindings(&out, statement, 1);
        size_t target = statement->value.assignment.variable;
        put(&out, "    static readonly "); put(&out, type_name(program->variables[target].type));
        put(&out, " "); variable(&out, target); put(&out, " = ");
        value(&out, statement->value.assignment.expression); put(&out, ";\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, "    static "); put(&out, type_name(function->type)); put(&out, " ");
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
    put(&out, "    static void Main() {\n");
    block(&out, program->main, 2);
    put(&out, "    }\n}\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "csharp", ".cs", emit, true, false};
    return &generator;
}
