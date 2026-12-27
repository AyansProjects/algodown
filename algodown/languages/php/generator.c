#include "../../core/pack.h"

static void expression(Emitter *out, size_t index);

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "int";
    case MD_FLOAT: return "float";
    case MD_BOOL: return "bool";
    case MD_TEXT: return "string";
    }
    return "mixed";
}

/* Constants become PHP constants (no $), so functions can read them. */
static void variable(Emitter *out, size_t index) {
    if (is_constant(out->program, index)) {
        numbered_name(out, "MD_", index);
        return;
    }
    put(out, "$");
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
    case MD_ADD: return " + ";
    case MD_CONCAT: return " . ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: return " * ";
    case MD_EQUAL: return " === ";
    case MD_NOT_EQUAL: return " !== ";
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
        if (expr->value.integer == INT64_MIN) put(out, "PHP_INT_MIN");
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
        put(out, "(mdLet("); variable(out, expr->value.binding.variable); put(out, " = ");
        expression(out, expr->value.binding.initializer); put(out, ") ? ");
        expression(out, expr->value.binding.body); put(out, " : null)");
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
        put(out, from == MD_INT ? "(string) " : from == MD_BOOL ? "mdBoolText(" : "mdFloatText(");
        out->bare = from != MD_INT; expression(out, expr->value.operands.left); put(out, from == MD_INT ? "" : ")");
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
    case MD_TO_FLOAT: put(out, "((float) "); expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_ABS: put(out, "abs("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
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

/* The loop counter: the loop variable itself, or a cursor when the body assigns the variable. */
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
    put(out, "for ("); counter(out, statement, shape, index);
    put(out, " = "); value(out, statement->value.range.start);
    if (!shape.literal_stop) {
        putf(out, ", $md_stop_%zu = ", index); value(out, statement->value.range.stop);
    }
    if (!shape.known_step) {
        putf(out, ", $md_step_%zu = mdRangeStep(", index); value(out, statement->value.range.step); put(out, ")");
    }
    put(out, "; ");
    if (shape.known_step) {
        counter(out, statement, shape, index); put(out, shape.ascending ? " < " : " > ");
        limit(out, statement, shape, index);
    } else {
        putf(out, "$md_step_%zu > 0 ? ", index);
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
        else putf(out, "$md_step_%zu", index);
        put(out, ", "); limit(out, statement, shape, index); put(out, ")");
    }
    put(out, ") {\n");
    if (shape.own_cursor) {
        indent_by(out, depth + 1, "    ");
        variable(out, statement->value.range.variable); putf(out, " = $md_cursor_%zu;\n", index);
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

static bool fails(const Usage *use) {
    return use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
}

static void runtime(Emitter *out, const Usage *use) {
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "function mdUtf8Char(int $code): string {\n"
                 "    if ($code <= 0 || $code > 0x10ffff || ($code >= 0xd800 && $code <= 0xdfff)) return \"\";\n"
                 "    if ($code < 0x80) return chr($code);\n"
                 "    if ($code < 0x800) return chr(0xc0 | ($code >> 6)) . chr(0x80 | ($code & 63));\n"
                 "    if ($code < 0x10000) return chr(0xe0 | ($code >> 12)) . chr(0x80 | (($code >> 6) & 63)) . chr(0x80 | ($code & 63));\n"
                 "    return chr(0xf0 | ($code >> 18)) . chr(0x80 | (($code >> 12) & 63)) . chr(0x80 | (($code >> 6) & 63)) . chr(0x80 | ($code & 63));\n"
                 "}\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "function mdUtf8Byte(string $text, int $offset): int {\n"
                 "    return $offset >= 0 && $offset < strlen($text) ? ord($text[$offset]) : -1;\n"
                 "}\n"
                 "\n");
    }
    if (use->print) {
        put(out, "function mdPrint(mixed ...$values): void\n"
                 "{\n"
                 "    $texts = [];\n"
                 "    foreach ($values as $value) {\n"
                 "        if (is_bool($value)) {\n"
                 "            $texts[] = mdBoolText($value);\n");
        if (use->printed[MD_FLOAT]) {
            put(out, "        } elseif (is_float($value)) {\n"
                     "            $texts[] = mdFloatText($value);\n");
        }
        put(out, "        } else {\n"
                 "            $texts[] = (string) $value;\n"
                 "        }\n"
                 "    }\n"
                 "    echo implode(' ', $texts), \"\\n\";\n"
                 "}\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) {
        put(out, "function mdBoolText(bool $value): string\n{\n    return $value ? 'True' : 'False';\n}\n\n");
    }
    if (use->float_text) {
        put(out, "/** Python's repr: the shortest decimal that reads back as the same float. */\n"
                 "function mdFloatText(float $value): string\n"
                 "{\n"
                 "    if (is_nan($value)) {\n"
                 "        return 'nan';\n"
                 "    }\n"
                 "    if (is_infinite($value)) {\n"
                 "        return $value > 0 ? 'inf' : '-inf';\n"
                 "    }\n"
                 "    if ($value == 0.0) {\n"
                 "        return fdiv(1.0, $value) < 0 ? '-0.0' : '0.0';\n"
                 "    }\n"
                 "    ini_set('serialize_precision', '-1');\n"
                 "    $shortest = var_export(abs($value), true);\n"
                 "    $parts = explode('E', strtoupper($shortest));\n"
                 "    $mantissa = $parts[0];\n"
                 "    $exponent = isset($parts[1]) ? (int) $parts[1] : 0;\n"
                 "    $point = strpos($mantissa, '.');\n"
                 "    $digits = str_replace('.', '', $mantissa);\n"
                 "    $exponent += ($point === false ? strlen($mantissa) : $point) - 1;\n"
                 "    while (strlen($digits) > 1 && $digits[0] === '0') {\n"
                 "        $digits = substr($digits, 1);\n"
                 "        $exponent--;\n"
                 "    }\n"
                 "    $digits = rtrim($digits, '0');\n"
                 "    if ($exponent < -4 || $exponent >= 16) {\n"
                 "        $fraction = strlen($digits) > 1 ? $digits[0] . '.' . substr($digits, 1) : $digits;\n"
                 "        $text = $fraction . ($exponent < 0 ? 'e-' : 'e+') . str_pad((string) abs($exponent), 2, '0', STR_PAD_LEFT);\n"
                 "    } elseif ($exponent < 0) {\n"
                 "        $text = '0.' . str_repeat('0', -$exponent - 1) . $digits;\n"
                 "    } elseif (strlen($digits) <= $exponent + 1) {\n"
                 "        $text = $digits . str_repeat('0', $exponent + 1 - strlen($digits)) . '.0';\n"
                 "    } else {\n"
                 "        $text = substr($digits, 0, $exponent + 1) . '.' . substr($digits, $exponent + 1);\n"
                 "    }\n"
                 "    return $value < 0 ? '-' . $text : $text;\n"
                 "}\n\n");
    }
    if (fails(use)) {
        put(out, "function mdFailure(string $message): never\n"
                 "{\n"
                 "    fwrite(STDERR, \"error: $message\\n\");\n"
                 "    exit(1);\n"
                 "}\n\n");
    }
    if (use->any[MD_BIND]) {
        put(out, "/** Lets a comparison chain evaluate each operand once: the assignment happens first. */\n"
                 "function mdLet(mixed $value): bool\n{\n    return true;\n}\n\n");
    }
    if (use->any[MD_LENGTH]) {
        put(out, "function mdLength(string $text): int\n{\n    return preg_match_all('/./su', $text);\n}\n\n");
    }
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "function mdFloorDivide(int $a, int $b): int\n"
                 "{\n"
                 "    if ($b === 0) {\n"
                 "        mdFailure('integer division by zero');\n"
                 "    }\n"
                 "    if ($b === -1) {\n"
                 "        return -$a;\n"
                 "    }\n"
                 "    $q = intdiv($a, $b);\n"
                 "    return $a % $b !== 0 && ($a < 0) !== ($b < 0) ? $q - 1 : $q;\n"
                 "}\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "function mdModulo(int $a, int $b): int\n"
                 "{\n"
                 "    if ($b === 0) {\n"
                 "        mdFailure('integer modulo by zero');\n"
                 "    }\n"
                 "    if ($b === -1) {\n"
                 "        return 0;\n"
                 "    }\n"
                 "    $r = $a % $b;\n"
                 "    return $r !== 0 && ($r < 0) !== ($b < 0) ? $r + $b : $r;\n"
                 "}\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "function mdFloatDivide(float $a, float $b): float\n"
                 "{\n"
                 "    if ($b == 0.0) {\n"
                 "        mdFailure('float division by zero');\n"
                 "    }\n"
                 "    return $a / $b;\n"
                 "}\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "function mdFloatFloor(float $a, float $b): float\n"
                 "{\n"
                 "    if ($b == 0.0) {\n"
                 "        mdFailure('float floor division by zero');\n"
                 "    }\n"
                 "    $r = fmod($a, $b);\n"
                 "    $q = ($a - $r) / $b;\n"
                 "    if ($r != 0.0 && ($r < 0) !== ($b < 0)) {\n"
                 "        $q -= 1.0;\n"
                 "    }\n"
                 "    if ($q == 0.0) {\n"
                 "        return fdiv($a, $b) < 0 || fdiv(1.0, fdiv($a, $b)) < 0 ? -0.0 : 0.0;\n"
                 "    }\n"
                 "    $floor = floor($q);\n"
                 "    return $q - $floor > 0.5 ? $floor + 1.0 : $floor;\n"
                 "}\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "function mdFloatModulo(float $a, float $b): float\n"
                 "{\n"
                 "    if ($b == 0.0) {\n"
                 "        mdFailure('float modulo by zero');\n"
                 "    }\n"
                 "    $r = fmod($a, $b);\n"
                 "    if ($r == 0.0) {\n"
                 "        return $b < 0 ? -0.0 : 0.0;\n"
                 "    }\n"
                 "    return ($r < 0) !== ($b < 0) ? $r + $b : $r;\n"
                 "}\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "function mdPower(int $base, int $exponent): int\n"
                 "{\n"
                 "    if ($exponent < 0) {\n"
                 "        mdFailure('negative exponent for an int power');\n"
                 "    }\n"
                 "    $result = 1;\n"
                 "    while ($exponent > 0) {\n"
                 "        if ($exponent & 1) {\n"
                 "            $result *= $base;\n"
                 "        }\n"
                 "        $exponent >>= 1;\n"
                 "        if ($exponent !== 0) {\n"
                 "            $base *= $base;\n"
                 "        }\n"
                 "    }\n"
                 "    return $result;\n"
                 "}\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "function mdRepeat(string $text, int $count): string\n{\n    return $count <= 0 ? '' : str_repeat($text, $count);\n}\n\n");
    }
    if (use->any[MD_MIN]) put(out, "function mdMin(int|float $a, int|float $b): int|float\n{\n    return $b < $a ? $b : $a;\n}\n\n");
    if (use->any[MD_MAX]) put(out, "function mdMax(int|float $a, int|float $b): int|float\n{\n    return $b > $a ? $b : $a;\n}\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "function mdRoundInt(float $value): int\n"
                 "{\n"
                 "    $rounded = round($value, 0, PHP_ROUND_HALF_EVEN);\n"
                 "    if (!($rounded >= -9.2233720368547758e18 && $rounded < 9.2233720368547758e18)) {\n"
                 "        mdFailure('cannot convert float to int');\n"
                 "    }\n"
                 "    return (int) $rounded;\n"
                 "}\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "/** Rounds the exact binary value to decimal places, ties to even, as Python does. */\n"
                 "function mdRoundTo(float $value, int $digits): float\n"
                 "{\n"
                 "    if ($digits < 0 || $digits > 100) {\n"
                 "        mdFailure('round precision must be between 0 and 100');\n"
                 "    }\n"
                 "    if (!is_finite($value) || $value == 0.0) {\n"
                 "        return $value;\n"
                 "    }\n"
                 "    if ($digits <= 53) {\n"
                 "        return (float) sprintf('%.' . $digits . 'F', $value);\n"
                 "    }\n"
                 "    // sprintf stops at 53 places; past them only tiny values change, so round to significant digits.\n"
                 "    $exponent = (int) explode('e', sprintf('%.16e', $value))[1];\n"
                 "    $significant = $digits + $exponent + 1;\n"
                 "    if ($significant >= 17) {\n"
                 "        return $value;\n"
                 "    }\n"
                 "    if ($significant <= 0) {\n"
                 "        $up = $significant === 0 && (int) sprintf('%.16e', abs($value))[0] >= 5;\n"
                 "        $result = $up ? (float) ('1e-' . $digits) : 0.0;\n"
                 "        return $value < 0 ? -$result : $result;\n"
                 "    }\n"
                 "    return (float) sprintf('%.' . ($significant - 1) . 'e', $value);\n"
                 "}\n\n");
    }
    if (use->range) {
        put(out, "function mdRangeStep(int $step): int\n"
                 "{\n"
                 "    if ($step === 0) {\n"
                 "        mdFailure('range() step must not be zero');\n"
                 "    }\n"
                 "    return $step;\n"
                 "}\n\n"
                 "function mdNextRange(int $position, int $step, int $stop): int\n"
                 "{\n"
                 "    if ($step > 0 ? $position > PHP_INT_MAX - $step : $position < PHP_INT_MIN - $step) {\n"
                 "        return $stop;\n"
                 "    }\n"
                 "    return $position + $step;\n"
                 "}\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    put(&out, "<?php\n// Generated by Markdown Code.\ndeclare(strict_types=1);\n\n");
    runtime(&out, &use);
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, "function "); function_name(&out, function); put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (j) put(&out, ", ");
            put(&out, type_name(program->variables[parameter].type)); put(&out, " ");
            variable(&out, parameter);
        }
        put(&out, "): "); put(&out, type_name(function->type)); put(&out, "\n{\n");
        block(&out, function->body, 1);
        put(&out, "}\n\n");
    }
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        put(&out, "define('"); variable(&out, statement->value.assignment.variable); put(&out, "', ");
        value(&out, statement->value.assignment.expression); put(&out, ");\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    put(&out, "function mdMain(): void\n{\n");
    block(&out, program->main, 1);
    put(&out, "}\n\nmdMain();\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "php", ".php", emit, true, false};
    return &generator;
}
