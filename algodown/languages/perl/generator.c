#include "../../core/pack.h"

static void expression(Emitter *out, size_t index);
static void value(Emitter *out, size_t index);

static void variable(Emitter *out, size_t index) {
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
    case MD_REPEAT: return NULL;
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
        put(out, expr->value.boolean ? "1" : "0");
        break;
    case MD_STRING:
        quoted(out, expr->value.text, "$@", ESCAPE_RAW, "\\x{%X}");
        break;
    case MD_VARIABLE:
        variable(out, expr->value.variable);
        break;
    case MD_BIND:
        put(out, "do { my "); variable(out, expr->value.binding.variable); put(out, " = ");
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
            /* Perl writes an integer as its decimal digits wherever text is expected. */
            out->bare = !paren;
            expression(out, expr->value.operands.left);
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
    case MD_LENGTH: put(out, "length("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_TO_FLOAT: out->bare = !paren; expression(out, expr->value.operands.left); break;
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
        if (program->expressions[left].type == MD_TEXT) {
            if (expr->kind == MD_EQUAL) op = " eq ";
            else if (expr->kind == MD_NOT_EQUAL) op = " ne ";
        }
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
        put(out, "} els");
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
    put(out, "for (my (");
    counter(out, statement, shape, index);
    if (!shape.literal_stop) putf(out, ", $md_stop_%zu", index);
    if (!shape.known_step) putf(out, ", $md_step_%zu", index);
    put(out, ") = (");
    value(out, statement->value.range.start);
    if (!shape.literal_stop) {
        put(out, ", "); value(out, statement->value.range.stop);
    }
    if (!shape.known_step) {
        put(out, ", mdRangeStep("); value(out, statement->value.range.step); put(out, ")");
    }
    put(out, "); ");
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
        put(out, "my "); variable(out, statement->value.range.variable); putf(out, " = $md_cursor_%zu;\n", index);
    }
    block(out, statement->value.range.body, depth + 1);
    indent_by(out, depth, "    "); put(out, "}\n");
}

/* Perl values do not remember their type, so printing converts each value by its static type. */
static void print_value(Emitter *out, size_t index) {
    MdType type = out->program->expressions[index].type;
    if (type == MD_BOOL || type == MD_FLOAT) {
        put(out, type == MD_BOOL ? "mdBoolText(" : "mdFloatText(");
        value(out, index); put(out, ")");
    } else value(out, index);
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent_by(out, depth, "    ");
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN: {
            size_t target = statement->value.assignment.variable;
            if (statement->kind == MD_DECLARE) put(out, "my ");
            variable(out, target); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, ";\n");
            break;
        }
        case MD_PRINT: {
            size_t first = statement->value.first_argument;
            if (first == SIZE_MAX) {
                put(out, "say '';\n");
                break;
            }
            bool many = program->arguments[first].next != SIZE_MAX;
            put(out, many ? "say join(' ', " : "say(");
            for (size_t a = first; a != SIZE_MAX; a = program->arguments[a].next) {
                if (a != first) put(out, ", ");
                print_value(out, program->arguments[a].expression);
            }
            put(out, ");\n");
            break;
        }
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
        case MD_BREAK: put(out, "last;\n"); break;
        case MD_CONTINUE: put(out, "next;\n"); break;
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
        put(out, "sub md_utf8_char {\n"
                 "    my ($code) = @_;\n"
                 "    return \"\" if $code <= 0 || $code > 0x10ffff || ($code >= 0xd800 && $code <= 0xdfff);\n"
                 "    return chr($code);\n"
                 "}\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "sub md_utf8_byte {\n"
                 "    my ($text, $offset) = @_;\n"
                 "    utf8::encode($text);\n"
                 "    return $offset >= 0 && $offset < length($text) ? ord(substr($text, $offset, 1)) : -1;\n"
                 "}\n"
                 "\n");
    }
    if (use->printed[MD_BOOL] || use->text_of[MD_BOOL]) {
        put(out, "sub mdBoolText {\n    my ($value) = @_;\n    return $value ? 'True' : 'False';\n}\n\n");
    }
    if (use->float_text) {
        put(out, "# The '%.*e' text one unit away in its last digit, or undef if the carry leaves the form (a digit more,\n"
                 "# or a leading zero). 17 digits fit in Perl's 64-bit integers, so the sum is exact.\n"
                 "sub mdNudgeDigit {\n"
                 "    my ($text, $step) = @_;\n"
                 "    my ($mantissa, $exponent) = split /e/, $text;\n"
                 "    (my $digits = $mantissa) =~ s/\\.//;\n"
                 "    my $moved = sprintf('%d', $digits + $step);\n"
                 "    return undef if $moved <= 0 || length($moved) != length($digits);\n"
                 "    return substr($moved, 0, 1) . (length($moved) > 1 ? '.' . substr($moved, 1) : '') . 'e' . $exponent;\n"
                 "}\n\n"
                 "# Python's repr: the shortest decimal that reads back as the same float. Next to a power of two the\n"
                 "# correctly rounded digits can miss while their neighbour one unit away reads back.\n"
                 "sub mdFloatText {\n"
                 "    my ($value) = @_;\n"
                 "    return 'nan' if POSIX::isnan($value);\n"
                 "    return $value > 0 ? 'inf' : '-inf' if POSIX::isinf($value);\n"
                 "    return sprintf('%g', $value) =~ /^-/ ? '-0.0' : '0.0' if $value == 0;\n"
                 "    my $magnitude = abs($value);\n"
                 "    my $shortest;\n"
                 "    for my $precision (0 .. 16) {\n"
                 "        $shortest = sprintf('%.*e', $precision, $magnitude);\n"
                 "        last if POSIX::strtod($shortest) == $magnitude;\n"
                 "        my $up = mdNudgeDigit($shortest, 1);\n"
                 "        if (defined $up && POSIX::strtod($up) == $magnitude) { $shortest = $up; last }\n"
                 "        my $down = mdNudgeDigit($shortest, -1);\n"
                 "        if (defined $down && POSIX::strtod($down) == $magnitude) { $shortest = $down; last }\n"
                 "    }\n"
                 "    my ($mantissa, $exponent) = split /e/, $shortest;\n"
                 "    $exponent += 0;\n"
                 "    (my $digits = $mantissa) =~ s/\\.//;\n"
                 "    $digits =~ s/0+$//;\n"
                 "    my $text;\n"
                 "    if ($exponent < -4 || $exponent >= 16) {\n"
                 "        my $fraction = length($digits) > 1 ? substr($digits, 0, 1) . '.' . substr($digits, 1) : $digits;\n"
                 "        $text = $fraction . ($exponent < 0 ? 'e-' : 'e+') . sprintf('%02d', abs($exponent));\n"
                 "    } elsif ($exponent < 0) {\n"
                 "        $text = '0.' . ('0' x (-$exponent - 1)) . $digits;\n"
                 "    } elsif (length($digits) <= $exponent + 1) {\n"
                 "        $text = $digits . ('0' x ($exponent + 1 - length($digits))) . '.0';\n"
                 "    } else {\n"
                 "        $text = substr($digits, 0, $exponent + 1) . '.' . substr($digits, $exponent + 1);\n"
                 "    }\n"
                 "    return $value < 0 ? \"-$text\" : $text;\n"
                 "}\n\n");
    }
    if (fails(use)) {
        put(out, "sub mdFailure {\n"
                 "    my ($message) = @_;\n"
                 "    print STDERR \"error: $message\\n\";\n"
                 "    exit 1;\n"
                 "}\n\n");
    }
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "sub mdFloorDivide {\n"
                 "    my ($x, $y) = @_;\n"
                 "    mdFailure('integer division by zero') if $y == 0;\n"
                 "    return -$x if $y == -1;\n"
                 "    use integer;\n"
                 "    my $q = $x / $y;\n"
                 "    $q -= 1 if $x % $y != 0 && ($x < 0) != ($y < 0);\n"
                 "    return $q;\n"
                 "}\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "sub mdModulo {\n"
                 "    my ($x, $y) = @_;\n"
                 "    mdFailure('integer modulo by zero') if $y == 0;\n"
                 "    return 0 if $y == -1;\n"
                 "    use integer;\n"
                 "    my $r = $x % $y;\n"
                 "    return $r != 0 && ($r < 0) != ($y < 0) ? $r + $y : $r;\n"
                 "}\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "sub mdFloatDivide {\n"
                 "    my ($x, $y) = @_;\n"
                 "    mdFailure('float division by zero') if $y == 0;\n"
                 "    return $x / $y;\n"
                 "}\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "sub mdFloatFloor {\n"
                 "    my ($x, $y) = @_;\n"
                 "    mdFailure('float floor division by zero') if $y == 0;\n"
                 "    my $r = POSIX::fmod($x, $y);\n"
                 "    my $q = ($x - $r) / $y;\n"
                 "    $q -= 1 if $r != 0 && ($r < 0) != ($y < 0);\n"
                 "    if ($q == 0) {\n"
                 "        my $sign = $x / $y;\n"
                 "        return $sign < 0 || ($sign == 0 && sprintf('%g', $sign) =~ /^-/) ? -0.0 : 0.0;\n"
                 "    }\n"
                 "    my $floor = POSIX::floor($q);\n"
                 "    return $q - $floor > 0.5 ? $floor + 1 : $floor;\n"
                 "}\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "sub mdFloatModulo {\n"
                 "    my ($x, $y) = @_;\n"
                 "    mdFailure('float modulo by zero') if $y == 0;\n"
                 "    my $r = POSIX::fmod($x, $y);\n"
                 "    return $y < 0 ? -0.0 : 0.0 if $r == 0;\n"
                 "    return ($r < 0) != ($y < 0) ? $r + $y : $r;\n"
                 "}\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "sub mdPower {\n"
                 "    my ($base, $exponent) = @_;\n"
                 "    mdFailure('negative exponent for an int power') if $exponent < 0;\n"
                 "    my $result = 1;\n"
                 "    while ($exponent > 0) {\n"
                 "        $result *= $base if $exponent & 1;\n"
                 "        $exponent >>= 1;\n"
                 "        $base *= $base if $exponent;\n"
                 "    }\n"
                 "    return $result;\n"
                 "}\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "sub mdRepeat {\n    my ($text, $count) = @_;\n    return $count > 0 ? $text x $count : '';\n}\n\n");
    }
    if (use->any[MD_MIN]) put(out, "sub mdMin {\n    my ($x, $y) = @_;\n    return $y < $x ? $y : $x;\n}\n\n");
    if (use->any[MD_MAX]) put(out, "sub mdMax {\n    my ($x, $y) = @_;\n    return $y > $x ? $y : $x;\n}\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "sub mdRoundInt {\n"
                 "    my ($value) = @_;\n"
                 "    my $rounded = POSIX::floor($value);\n"
                 "    my $rest = $value - $rounded;\n"
                 "    $rounded += 1 if $rest > 0.5 || ($rest == 0.5 && POSIX::fmod($rounded, 2) != 0);\n"
                 "    mdFailure('cannot convert float to int')\n"
                 "        unless $rounded >= -9.2233720368547758e18 && $rounded < 9.2233720368547758e18;\n"
                 "    return int($rounded);\n"
                 "}\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "# Rounds the exact binary value to decimal places, ties to even (C's printf), as Python does.\n"
                 "sub mdRoundTo {\n"
                 "    my ($value, $digits) = @_;\n"
                 "    mdFailure('round precision must be between 0 and 100') if $digits < 0 || $digits > 100;\n"
                 "    return $value if POSIX::isnan($value) || POSIX::isinf($value);\n"
                 "    return scalar POSIX::strtod(sprintf('%.*f', $digits, $value));\n"
                 "}\n\n");
    }
    if (use->range) {
        put(out, "sub mdRangeStep {\n"
                 "    my ($step) = @_;\n"
                 "    mdFailure('range() step must not be zero') if $step == 0;\n"
                 "    return $step;\n"
                 "}\n\n"
                 "sub mdNextRange {\n"
                 "    my ($position, $step, $stop) = @_;\n"
                 "    return $stop if $step > 0 ? $position > 9223372036854775807 - $step\n"
                 "                              : $position < -9223372036854775807 - 1 - $step;\n"
                 "    return $position + $step;\n"
                 "}\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    bool posix = use.float_text || use.on_float[MD_FLOOR_DIVIDE] || use.on_float[MD_MODULO] ||
        use.any[MD_ROUND_INT] || use.any[MD_ROUND_TO];
    put(&out, "#!/usr/bin/env perl\n# Generated by Markdown Code.\nuse strict;\nuse warnings;\nuse utf8;\n");
    if (use.print) put(&out, "use feature 'say';\n");
    if (posix) put(&out, "use POSIX ();\n");
    if (use.print) put(&out, "\nbinmode(STDOUT, ':encoding(UTF-8)');\n");
    put(&out, "\n");
    runtime(&out, &use);
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        put(&out, "my "); variable(&out, statement->value.assignment.variable); put(&out, " = ");
        value(&out, statement->value.assignment.expression); put(&out, ";\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, "sub "); function_name(&out, function); put(&out, " {\n");
        if (function->parameter_count) {
            put(&out, "    my (");
            for (size_t j = 0; j < function->parameter_count; ++j) {
                if (j) put(&out, ", ");
                variable(&out, function->first_parameter + j);
            }
            put(&out, ") = @_;\n");
        }
        block(&out, function->body, 1);
        put(&out, "}\n\n");
    }
    put(&out, "sub md_main {\n");
    block(&out, program->main, 1);
    put(&out, "}\n\nmd_main();\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "perl", ".pl", emit, true, false};
    return &generator;
}
