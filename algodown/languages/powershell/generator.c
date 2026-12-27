#include "../../core/pack.h"

static void expression(Emitter *out, size_t index);
static void block(Emitter *out, MdBlock body, unsigned depth);

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "[long]";
    case MD_FLOAT: return "[double]";
    case MD_BOOL: return "[bool]";
    case MD_TEXT: return "[string]";
    }
    return "[object]";
}

static void variable(Emitter *out, size_t index) {
    put(out, "$");
    numbered_name(out, "md_var_", index);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

static void value(Emitter *out, size_t index) {
    out->bare = true;
    expression(out, index);
}

/* A double-quoted PowerShell string: the backtick escapes, and typographic double quotes also end strings. */
static void string(Emitter *out, const char *text) {
    put(out, "\"");
    for (const unsigned char *p = (const unsigned char *)text; *p;) {
        if (*p >= 0x80) {
            const unsigned char *start = p;
            uint32_t code = utf8_next(&p);
            if (code == 0x201C || code == 0x201D || code == 0x201E) put(out, "`");
            char bytes[5] = {0};
            memcpy(bytes, start, (size_t)(p - start));
            put(out, bytes);
            continue;
        }
        unsigned char c = *p++;
        switch (c) {
        case '`': put(out, "``"); break;
        case '"': put(out, "`\""); break;
        case '$': put(out, "`$"); break;
        case '\n': put(out, "`n"); break;
        case '\r': put(out, "`r"); break;
        case '\t': put(out, "`t"); break;
        case '\0': put(out, "`0"); break;
        default:
            if (c < 32 || c == 127) putf(out, "`u{%X}", (unsigned)c);
            else {
                char text_byte[2] = {(char)c, '\0'};
                put(out, text_byte);
            }
        }
    }
    put(out, "\"");
}

/* Arguments to a PowerShell command: a value that is not a single token goes in parentheses. */
static void call_argument(Emitter *out, size_t index);
static const char *helper_name(const MdExpr *expr);

/* Arguments to a PowerShell command: a value that is not a single token goes in parentheses. */
static void command_arguments(Emitter *out, size_t first) {
    const MdProgram *program = out->program;
    for (size_t a = first; a != SIZE_MAX; a = program->arguments[a].next) call_argument(out, program->arguments[a].expression);
}

static void call_argument(Emitter *out, size_t index) {
    const MdExpr *expr = &out->program->expressions[index];
    /* Number literals go in parentheses too: a typed parameter can bind 9L as the text "9L". */
    bool atom = expr->kind == MD_VARIABLE || expr->kind == MD_STRING || expr->kind == MD_BOOLEAN ||
        expr->kind == MD_CALL || expr->kind == MD_BIND || expr->kind == MD_LENGTH || expr->kind == MD_ROUND_INT ||
        helper_name(expr) != NULL;
    put(out, " ");
    if (!atom) put(out, "(");
    value(out, index);
    if (!atom) put(out, ")");
}

/* A helper command call; right is SIZE_MAX for a helper with one argument. */
static void call(Emitter *out, const char *name, size_t left, size_t right) {
    put(out, "("); put(out, name);
    call_argument(out, left);
    if (right != SIZE_MAX) call_argument(out, right);
    put(out, ")");
}

static const char *operator_token(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: case MD_CONCAT: return " + ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: return " * ";
    case MD_EQUAL: return " -eq ";
    case MD_NOT_EQUAL: return " -ne ";
    case MD_LESS: return " -lt ";
    case MD_LESS_EQUAL: return " -le ";
    case MD_GREATER: return " -gt ";
    case MD_GREATER_EQUAL: return " -ge ";
    case MD_AND: return " -and ";
    case MD_OR: return " -or ";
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
        if (expr->value.integer == INT64_MIN) put(out, "[long]::MinValue");
        else putf(out, expr->value.integer < 0 && paren ? "(%" PRId64 "L)" : "%" PRId64 "L", expr->value.integer);
        break;
    case MD_FLOAT_LITERAL: float_literal(out, expr->value.floating); break;
    case MD_BOOLEAN: put(out, expr->value.boolean ? "$true" : "$false"); break;
    case MD_STRING: string(out, expr->value.text); break;
    case MD_VARIABLE: variable(out, expr->value.variable); break;
    case MD_BIND:
        /* A script block evaluates the binding once, then the comparison that reads it. */
        put(out, "(& { "); variable(out, expr->value.binding.variable); put(out, " = ");
        value(out, expr->value.binding.initializer); put(out, "; ");
        value(out, expr->value.binding.body); put(out, " })");
        break;
    case MD_CALL:
        put(out, "("); function_name(out, &program->functions[expr->value.call.function]);
        command_arguments(out, expr->value.call.first_argument); put(out, ")");
        break;
    case MD_TO_TEXT: {
        MdType from = program->expressions[expr->value.operands.left].type;
        if (from == MD_TEXT) {
            out->bare = !paren;
            expression(out, expr->value.operands.left);
        } else if (from == MD_INT) {
            put(out, "([string]"); expression(out, expr->value.operands.left); put(out, ")");
        } else call(out, from == MD_BOOL ? "mdBoolText" : "mdFloatText", expr->value.operands.left, SIZE_MAX);
        break;
    }
    case MD_FAILURE: call(out, "mdFailure", expr->value.operands.left, SIZE_MAX); break;
    case MD_UTF8_CHAR: call(out, "mdUtf8Char", expr->value.operands.left, SIZE_MAX); break;
    case MD_UTF8_BYTE: call(out, "mdUtf8Byte", expr->value.operands.left, expr->value.operands.right); break;
    case MD_LENGTH: call(out, "mdLength", expr->value.operands.left, SIZE_MAX); break;
    case MD_TO_FLOAT: put(out, "([double]"); expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_ABS: put(out, "[Math]::Abs("); value(out, expr->value.operands.left); put(out, ")"); break;
    case MD_ROUND_INT: call(out, "mdRoundInt", expr->value.operands.left, SIZE_MAX); break;
    case MD_NEGATE: {
        const MdExpr *operand = &program->expressions[expr->value.operands.left];
        /* PowerShell's unary minus turns 0.0 into 0.0, not -0.0; multiplying keeps the sign. */
        bool zero_safe = expr->type != MD_FLOAT ||
            (operand->kind == MD_FLOAT_LITERAL && operand->value.floating != 0);
        put(out, paren ? "(" : "");
        put(out, zero_safe ? "-" : "-1.0 * ");
        expression(out, expr->value.operands.left);
        put(out, paren ? ")" : "");
        break;
    }
    case MD_NOT:
        put(out, paren ? "(-not " : "-not "); expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    default: {
        size_t left = expr->value.operands.left, right = expr->value.operands.right;
        if ((expr->kind == MD_EQUAL || expr->kind == MD_NOT_EQUAL) &&
            program->expressions[left].type == MD_TEXT) {
            if (paren) put(out, "(");
            if (expr->kind == MD_NOT_EQUAL) put(out, "-not ");
            put(out, "[string]::Equals(");
            value(out, left);
            put(out, ", ");
            value(out, right);
            put(out, ", [StringComparison]::Ordinal)");
            if (paren) put(out, ")");
            break;
        }
        const char *helper = helper_name(expr);
        const char *op = operator_token(expr->kind);
        if (helper) {
            call(out, helper, left, right);
            break;
        }
        if (!op) {
            out->ok = false;
            return;
        }
        if (paren) put(out, "(");
        out->bare = same_chain(program, expr, left);
        expression(out, left); put(out, op); expression(out, right);
        if (paren) put(out, ")");
        break;
    }
    }
}

static void if_chain(Emitter *out, const MdStatement *statement, unsigned depth) {
    put(out, "if ("); value(out, statement->value.branch.condition); put(out, ") {\n");
    block(out, statement->value.branch.body, depth + 1);
    indent_by(out, depth, "    ");
    MdBlock alternate = statement->value.branch.alternate;
    const MdStatement *next = else_if(out->program, alternate);
    if (next) {
        put(out, "} else");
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

static void counter(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.own_cursor) putf(out, "$md_cursor_%zu", index);
    else variable(out, statement->value.range.variable);
}

static void limit(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.literal_stop) expression(out, statement->value.range.stop);
    else putf(out, "$md_stop_%zu", index);
}

static void range_loop(Emitter *out, const MdStatement *statement, size_t index, unsigned depth) {
    RangeShape shape = range_shape(out->program, statement);
    put(out, "for (");
    counter(out, statement, shape, index);
    if (!shape.literal_stop) putf(out, ", $md_stop_%zu", index);
    if (!shape.known_step) putf(out, ", $md_step_%zu", index);
    put(out, " = ");
    out->bare = false; expression(out, statement->value.range.start);
    if (!shape.literal_stop) {
        put(out, ", "); out->bare = false; expression(out, statement->value.range.stop);
    }
    if (!shape.known_step) {
        put(out, ", "); call(out, "mdRangeStep", statement->value.range.step, SIZE_MAX);
    }
    put(out, "; ");
    if (shape.known_step) {
        counter(out, statement, shape, index); put(out, shape.ascending ? " -lt " : " -gt ");
        limit(out, statement, shape, index);
    } else {
        putf(out, "($md_step_%zu -gt 0 -and ", index);
        counter(out, statement, shape, index); put(out, " -lt "); limit(out, statement, shape, index);
        putf(out, ") -or ($md_step_%zu -lt 0 -and ", index);
        counter(out, statement, shape, index); put(out, " -gt "); limit(out, statement, shape, index);
        put(out, ")");
    }
    put(out, "; ");
    counter(out, statement, shape, index);
    if (shape.unit_step) put(out, shape.ascending ? "++" : "--");
    else {
        put(out, " = (mdNextRange "); counter(out, statement, shape, index); put(out, " ");
        if (shape.known_step) {
            out->bare = false; expression(out, statement->value.range.step);
        } else putf(out, "$md_step_%zu", index);
        put(out, " "); limit(out, statement, shape, index); put(out, ")");
    }
    put(out, ") {\n");
    if (shape.own_cursor) {
        indent_by(out, depth + 1, "    ");
        variable(out, statement->value.range.variable); putf(out, " = $md_cursor_%zu\n", index);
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
        case MD_DECLARE: case MD_ASSIGN:
            variable(out, statement->value.assignment.variable); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, "\n");
            break;
        case MD_PRINT:
            put(out, "mdPrint"); command_arguments(out, statement->value.first_argument); put(out, "\n");
            break;
        case MD_IF:
            if_chain(out, statement, depth);
            break;
        case MD_WHILE:
            put(out, "while ("); value(out, statement->value.branch.condition); put(out, ") {\n");
            block(out, statement->value.branch.body, depth + 1);
            indent_by(out, depth, "    "); put(out, "}\n");
            break;
        case MD_RANGE:
            range_loop(out, statement, i, depth);
            break;
        case MD_RETURN:
            put(out, "return "); value(out, statement->value.expression); put(out, "\n");
            break;
        case MD_BREAK: put(out, "break\n"); break;
        case MD_CONTINUE: put(out, "continue\n"); break;
        case MD_PASS: put(out, "# no operation\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        }
        if (statement_ends(program, statement)) break;
    }
}

static bool fails(const Usage *use) {
    return use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
}

static void runtime(Emitter *out, const Usage *use) {
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "function mdUtf8Char([long]$code) {\n"
                 "    if ($code -le 0 -or $code -gt 0x10ffff -or ($code -ge 0xd800 -and $code -le 0xdfff)) { return '' }\n"
                 "    return [char]::ConvertFromUtf32([int]$code)\n"
                 "}\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "function mdUtf8Byte([string]$text, [long]$offset) {\n"
                 "    $bytes = [System.Text.Encoding]::UTF8.GetBytes($text)\n"
                 "    if ($offset -lt 0 -or $offset -ge $bytes.LongLength) { return [long]-1 }\n"
                 "    return [long]$bytes[$offset]\n"
                 "}\n"
                 "\n");
    }
    if (use->print) {
        put(out, "[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)\n\n"
                 "function mdPrint {\n"
                 "    $texts = foreach ($value in $args) {\n"
                 "        if ($value -is [bool]) { mdBoolText $value }\n");
        if (use->printed[MD_FLOAT]) put(out, "        elseif ($value -is [double]) { mdFloatText $value }\n");
        put(out, "        else { [string]$value }\n"
                 "    }\n"
                 "    [Console]::Out.Write(($texts -join ' ') + \"`n\")\n"
                 "}\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) {
        put(out, "function mdBoolText([bool]$value) {\n    if ($value) { return 'True' }\n    return 'False'\n}\n\n");
    }
    if (use->float_text) {
        put(out, "# Python's repr: the shortest decimal that reads back as the same double.\n"
                 "function mdFloatText([double]$value) {\n"
                 "    if ([double]::IsNaN($value)) { return 'nan' }\n"
                 "    if ([double]::IsInfinity($value)) { if ($value -gt 0) { return 'inf' } else { return '-inf' } }\n"
                 "    if ($value -eq 0) { if ([double]::IsNegative($value)) { return '-0.0' } else { return '0.0' } }\n"
                 "    $shortest = [Math]::Abs($value).ToString('R', [cultureinfo]::InvariantCulture)\n"
                 "    $parts = $shortest -split 'E'\n"
                 "    $mantissa = $parts[0]\n"
                 "    $exponent = 0\n"
                 "    if ($parts.Count -gt 1) { $exponent = [int]$parts[1] }\n"
                 "    $point = $mantissa.IndexOf('.')\n"
                 "    $digits = $mantissa.Replace('.', '')\n"
                 "    if ($point -lt 0) { $exponent += $mantissa.Length - 1 } else { $exponent += $point - 1 }\n"
                 "    while ($digits.Length -gt 1 -and $digits[0] -eq '0') { $digits = $digits.Substring(1); $exponent-- }\n"
                 "    $digits = $digits.TrimEnd('0')\n"
                 "    if ($exponent -lt -4 -or $exponent -ge 16) {\n"
                 "        $fraction = $digits\n"
                 "        if ($digits.Length -gt 1) { $fraction = $digits.Substring(0, 1) + '.' + $digits.Substring(1) }\n"
                 "        $sign = if ($exponent -lt 0) { 'e-' } else { 'e+' }\n"
                 "        $text = $fraction + $sign + [Math]::Abs($exponent).ToString('00')\n"
                 "    } elseif ($exponent -lt 0) {\n"
                 "        $text = '0.' + ('0' * (-$exponent - 1)) + $digits\n"
                 "    } elseif ($digits.Length -le $exponent + 1) {\n"
                 "        $text = $digits + ('0' * ($exponent + 1 - $digits.Length)) + '.0'\n"
                 "    } else {\n"
                 "        $text = $digits.Substring(0, $exponent + 1) + '.' + $digits.Substring($exponent + 1)\n"
                 "    }\n"
                 "    if ($value -lt 0) { return '-' + $text }\n"
                 "    return $text\n"
                 "}\n\n");
    }
    if (fails(use)) {
        put(out, "function mdFailure([string]$message) {\n"
                 "    [Console]::Out.Flush()\n"
                 "    [Console]::Error.WriteLine(\"error: $message\")\n"
                 "    exit 1\n"
                 "}\n\n");
    }
    if (use->any[MD_LENGTH]) {
        put(out, "function mdLength([string]$text) {\n"
                 "    return [long]($text.Length - [regex]::Matches($text, '[\\uDC00-\\uDFFF]').Count)\n"
                 "}\n\n");
    }
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "function mdFloorDivide([long]$a, [long]$b) {\n"
                 "    if ($b -eq 0) { mdFailure 'integer division by zero' }\n"
                 "    if ($b -eq -1) { return -$a }\n"
                 "    $parts = [Math]::DivRem($a, $b)\n"
                 "    if ($parts.Item2 -ne 0 -and ($a -lt 0) -ne ($b -lt 0)) { return $parts.Item1 - 1 }\n"
                 "    return $parts.Item1\n"
                 "}\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "function mdModulo([long]$a, [long]$b) {\n"
                 "    if ($b -eq 0) { mdFailure 'integer modulo by zero' }\n"
                 "    if ($b -eq -1) { return 0L }\n"
                 "    $r = $a % $b\n"
                 "    if ($r -ne 0 -and ($r -lt 0) -ne ($b -lt 0)) { return $r + $b }\n"
                 "    return $r\n"
                 "}\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "function mdFloatDivide([double]$a, [double]$b) {\n"
                 "    if ($b -eq 0) { mdFailure 'float division by zero' }\n"
                 "    return $a / $b\n"
                 "}\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "function mdFloatFloor([double]$a, [double]$b) {\n"
                 "    if ($b -eq 0) { mdFailure 'float floor division by zero' }\n"
                 "    $r = $a % $b\n"
                 "    $q = ($a - $r) / $b\n"
                 "    if ($r -ne 0 -and ($r -lt 0) -ne ($b -lt 0)) { $q -= 1 }\n"
                 "    if ($q -eq 0) { return [Math]::CopySign(0.0, $a / $b) }\n"
                 "    $floor = [Math]::Floor($q)\n"
                 "    if ($q - $floor -gt 0.5) { return $floor + 1 }\n"
                 "    return $floor\n"
                 "}\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "function mdFloatModulo([double]$a, [double]$b) {\n"
                 "    if ($b -eq 0) { mdFailure 'float modulo by zero' }\n"
                 "    $r = $a % $b\n"
                 "    if ($r -eq 0) { return [Math]::CopySign(0.0, $b) }\n"
                 "    if (($r -lt 0) -ne ($b -lt 0)) { return $r + $b }\n"
                 "    return $r\n"
                 "}\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "function mdPower([long]$base, [long]$exponent) {\n"
                 "    if ($exponent -lt 0) { mdFailure 'negative exponent for an int power' }\n"
                 "    $result = 1L\n"
                 "    while ($exponent -gt 0) {\n"
                 "        if ($exponent -band 1) { $result *= $base }\n"
                 "        $exponent = $exponent -shr 1\n"
                 "        if ($exponent -ne 0) { $base *= $base }\n"
                 "    }\n"
                 "    return $result\n"
                 "}\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "function mdRepeat([string]$text, [long]$count) {\n"
                 "    if ($count -le 0) { return '' }\n"
                 "    return $text * $count\n"
                 "}\n\n");
    }
    if (use->any[MD_MIN]) put(out, "function mdMin($a, $b) {\n    if ($b -lt $a) { return $b }\n    return $a\n}\n\n");
    if (use->any[MD_MAX]) put(out, "function mdMax($a, $b) {\n    if ($b -gt $a) { return $b }\n    return $a\n}\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "function mdRoundInt([double]$value) {\n"
                 "    $rounded = [Math]::Round($value, [MidpointRounding]::ToEven)\n"
                 "    if (-not ($rounded -ge -9223372036854775808.0 -and $rounded -lt 9223372036854775808.0)) {\n"
                 "        mdFailure 'cannot convert float to int'\n"
                 "    }\n"
                 "    return [long]$rounded\n"
                 "}\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "# Rounds the exact binary value to decimal places, ties to even, as Python does.\n"
                 "function mdRoundTo([double]$value, [long]$digits) {\n"
                 "    if ($digits -lt 0 -or $digits -gt 100) { mdFailure 'round precision must be between 0 and 100' }\n"
                 "    if ([double]::IsNaN($value) -or [double]::IsInfinity($value) -or $value -eq 0) { return $value }\n"
                 "    $bits = [BitConverter]::DoubleToInt64Bits($value)\n"
                 "    $exponent = [int](($bits -shr 52) -band 0x7FF)\n"
                 "    $mantissa = $bits -band 0xFFFFFFFFFFFFFL\n"
                 "    if ($exponent -eq 0) { $exponent = 1 } else { $mantissa = $mantissa -bor (1L -shl 52) }\n"
                 "    $exponent -= 1075\n"
                 "    if ($exponent -ge 0) { return $value }\n"
                 "    $divisor = [System.Numerics.BigInteger]::Pow(2, -$exponent)\n"
                 "    $scaled = [System.Numerics.BigInteger]$mantissa * [System.Numerics.BigInteger]::Pow(10, [int]$digits)\n"
                 "    $units = [System.Numerics.BigInteger]::Divide($scaled, $divisor)\n"
                 "    $twice = ($scaled - $units * $divisor) * 2\n"
                 "    if ($twice -gt $divisor -or ($twice -eq $divisor -and -not $units.IsEven)) { $units += 1 }\n"
                 "    $result = [double]::Parse($units.ToString() + 'E-' + $digits, [cultureinfo]::InvariantCulture)\n"
                 "    return [Math]::CopySign($result, $value)\n"
                 "}\n\n");
    }
    if (use->range) {
        put(out, "function mdRangeStep([long]$step) {\n"
                 "    if ($step -eq 0) { mdFailure 'range() step must not be zero' }\n"
                 "    return $step\n"
                 "}\n\n"
                 "function mdNextRange([long]$position, [long]$step, [long]$stop) {\n"
                 "    if ($step -gt 0 -and $position -gt [long]::MaxValue - $step) { return $stop }\n"
                 "    if ($step -lt 0 -and $position -lt [long]::MinValue - $step) { return $stop }\n"
                 "    return $position + $step\n"
                 "}\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    put(&out, "# Generated by Markdown Code.\nSet-StrictMode -Version Latest\n$ErrorActionPreference = 'Stop'\n\n");
    runtime(&out, &use);
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, "function "); function_name(&out, function); put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (j) put(&out, ", ");
            put(&out, type_name(program->variables[parameter].type)); variable(&out, parameter);
        }
        put(&out, ") {\n");
        block(&out, function->body, 1);
        put(&out, "}\n\n");
    }
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        variable(&out, statement->value.assignment.variable); put(&out, " = ");
        value(&out, statement->value.assignment.expression); put(&out, "\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    put(&out, "function md_main {\n");
    block(&out, program->main, 1);
    put(&out, "}\n\nmd_main\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "powershell", ".ps1", emit, true, false};
    return &generator;
}
