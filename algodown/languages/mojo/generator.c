#include "../../core/pack.h"

/* The Mojo runtime, piece by piece (each emitted only where the program uses it), in chunks that stay
 * under the 4095 characters C11 promises for a string literal. Adapted from the reference pack. */
static const char *const MOJO_FAILURE[] = {
        "def md_failure(message: String) -> Never:\n"
        "    print(end=\"\", flush=True)\n"
        "    print(\"error: \" + message, file=stderr, flush=True)\n"
        "    exit(1)\n"
        "    abort()\n",
        NULL};

static const char *const MOJO_BOOL_TEXT[] = {
        "def md_bool_text(value: Bool) -> String:\n"
        "    return \"True\" if value else \"False\"\n",
        NULL};

static const char *const MOJO_LET[] = {
        "# Store each binding before evaluating the expression that reads it.\n"
        "def md_let(mut slot: Int, value: Int) -> Bool:\n"
        "    slot = value\n"
        "    return True\n"
        "\n"
        "\n"
        "def md_let(mut slot: Float64, value: Float64) -> Bool:\n"
        "    slot = value\n"
        "    return True\n"
        "\n"
        "\n"
        "def md_let(mut slot: Bool, value: Bool) -> Bool:\n"
        "    slot = value\n"
        "    return True\n"
        "\n"
        "\n"
        "def md_let(mut slot: String, value: String) -> Bool:\n"
        "    slot = value.copy()\n"
        "    return True\n",
        NULL};

static const char *const MOJO_BIG[] = {
        "# Exact decimals of a double: its binary value as 32-bit limbs, least significant first.\n"
        "def md_big_multiply(mut limbs: List[Int], factor: Int):\n"
        "    var carry = 0\n"
        "    for i in range(len(limbs)):\n"
        "        var product = limbs[i] * factor + carry\n"
        "        limbs[i] = product & 0xFFFFFFFF\n"
        "        carry = product >> 32\n"
        "    while carry > 0:\n"
        "        limbs.append(carry & 0xFFFFFFFF)\n"
        "        carry >>= 32\n"
        "\n"
        "\n"
        "def md_big_bit(limbs: List[Int], k: Int) -> Int:\n"
        "    var limb = k >> 5\n"
        "    if limb >= len(limbs):\n"
        "        return 0\n"
        "    return (limbs[limb] >> (k & 31)) & 1\n"
        "\n"
        "\n"
        "def md_big_low_nonzero(limbs: List[Int], k: Int) -> Bool:\n"
        "    var full = k >> 5\n"
        "    for i in range(min(full, len(limbs))):\n"
        "        if limbs[i] != 0:\n"
        "            return True\n"
        "    var rest = k & 31\n"
        "    if rest > 0 and full < len(limbs):\n"
        "        return (limbs[full] & ((1 << rest) - 1)) != 0\n"
        "    return False\n"
        "\n"
        "\n"
        "def md_big_shift_right(limbs: List[Int], k: Int) -> List[Int]:\n"
        "    var result = List[Int]()\n"
        "    var limb = k >> 5\n"
        "    var bits = k & 31\n"
        "    for i in range(limb, len(limbs)):\n"
        "        var v = limbs[i] >> bits\n"
        "        if bits > 0 and i + 1 < len(limbs):\n"
        "            v |= (limbs[i + 1] << (32 - bits)) & 0xFFFFFFFF\n"
        "        result.append(v)\n"
        "    return result^\n"
        "\n"
        "\n"
        "def md_big_add_one(mut limbs: List[Int]):\n"
        "    for i in range(len(limbs)):\n"
        "        limbs[i] += 1\n"
        "        if limbs[i] <= 0xFFFFFFFF:\n"
        "            return\n"
        "        limbs[i] = 0\n"
        "    limbs.append(1)\n"
        "\n"
        "\n"
        "def md_big_decimal(var limbs: List[Int]) -> String:\n"
        "    var chunks = List[Int]()\n"
        "    while True:\n"
        "        var nonzero = False\n"
        "        for v in limbs:\n"
        "            if v != 0:\n"
        "                nonzero = True\n"
        "        if not nonzero:\n"
        "            break\n"
        "        var remainder = 0\n"
        "        var i = len(limbs) - 1\n"
        "        while i >= 0:\n"
        "            var current = (remainder << 32) | limbs[i]\n"
        "            limbs[i] = current // 1000000000\n"
        "            remainder = current % 1000000000\n"
        "            i -= 1\n"
        "        chunks.append(remainder)\n"
        "    if len(chunks) == 0:\n"
        "        return \"0\"\n"
        "    var text = String(chunks[len(chunks) - 1])\n"
        "    var j = len(chunks) - 2\n"
        "    while j >= 0:\n"
        "        var part = String(chunks[j])\n"
        "        text += String(\"0\") * (9 - part.byte_length()) + part\n"
        "        j -= 1\n"
        "    return text\n"
        "\n"
        "\n"
        "def md_byte_slice(text: String, start: Int, end: Int) -> String:\n"
        "    return String(StringSlice(unsafe_from_utf8=text.as_bytes()[start:end]))\n",
        NULL};

static const char *const MOJO_FLOAT_TEXT[] = {
        "# Python's repr: the shortest decimal that reads back as the same double.\n"
        "def md_float_text(value: Float64) -> String:\n"
        "    if isnan(value):\n"
        "        return \"nan\"\n"
        "    if isinf(value):\n"
        "        return \"inf\" if value > 0 else \"-inf\"\n"
        "    if value == 0:\n"
        "        return \"-0.0\" if (Int(bitcast[DType.uint64](value)) >> 63) & 1 == 1 else \"0.0\"\n"
        "    var bits = Int(bitcast[DType.uint64](value))\n"
        "    var exponent_bits = (bits >> 52) & 0x7FF\n"
        "    var mantissa = bits & 0xFFFFFFFFFFFFF\n"
        "    var exponent: Int\n"
        "    if exponent_bits == 0:\n"
        "        exponent = -1074\n"
        "    else:\n"
        "        mantissa |= 1 << 52\n"
        "        exponent = exponent_bits - 1075\n"
        "    var limbs = List[Int]()\n"
        "    limbs.append(mantissa & 0xFFFFFFFF)\n"
        "    limbs.append(mantissa >> 32)\n"
        "    var shift = 0\n"
        "    if exponent >= 0:\n"
        "        for _ in range(exponent):\n"
        "            md_big_multiply(limbs, 2)\n"
        "    else:\n"
        "        shift = -exponent\n"
        "        for _ in range(shift):\n"
        "            md_big_multiply(limbs, 5)\n"
        "    var all = md_big_decimal(limbs^)\n"
        "    var point = all.byte_length() - shift\n"
        "    var bytes = all.as_bytes()\n"
        "    var digits = String()\n"
        "    var decimal_point = point\n"
        "    for p in range(1, 18):\n"
        "        var kept = List[UInt8]()\n"
        "        for i in range(min(p, len(bytes))):\n"
        "            kept.append(bytes[i])\n"
        "        var kept_point = point\n"
        "        if p < len(bytes):\n"
        "            var next = bytes[p]\n"
        "            var rest = False\n"
        "            for i in range(p + 1, len(bytes)):\n"
        "                if bytes[i] != 48:\n"
        "                    rest = True\n"
        "            if next > 53 or (next == 53 and (rest or (kept[p - 1] - 48) % 2 == 1)):\n"
        "                var i = p - 1\n"
        "                while i >= 0 and kept[i] == 57:\n"
        "                    kept[i] = 48\n"
        "                    i -= 1\n"
        "                if i >= 0:\n"
        "                    kept[i] += 1\n"
        "                else:\n"
        "                    kept.insert(0, 49)\n"
        "                    _ = kept.pop()\n"
        "                    kept_point += 1\n"
        "        var text = String(StringSlice(unsafe_from_utf8=Span(kept)))\n"
        "        try:\n"
        "            if atof(String(\".\") + text + \"e\" + String(kept_point)) == abs(value):\n"
        "                digits = text\n"
        "                decimal_point = kept_point\n"
        "                break\n"
        "        except:\n"
        "            pass\n"
        "    var count = digits.byte_length()\n"
        "    while count > 1 and digits.as_bytes()[count - 1] == 48:\n"
        "        count -= 1\n"
        "    digits = md_byte_slice(digits, 0, count)\n"
        "    var result = String(\"-\") if value < 0 else String()\n"
        "    if -4 < decimal_point and decimal_point <= 16:\n"
        "        if decimal_point <= 0:\n"
        "            result += \"0.\" + String(\"0\") * (-decimal_point) + digits\n"
        "        elif decimal_point >= count:\n"
        "            result += digits + String(\"0\") * (decimal_point - count) + \".0\"\n"
        "        else:\n"
        "            result += md_byte_slice(digits, 0, decimal_point) + \".\" + md_byte_slice(digits, decimal_point, count)\n"
        "    else:\n"
        "        result += md_byte_slice(digits, 0, 1)\n"
        "        if count > 1:\n"
        "            result += \".\" + md_byte_slice(digits, 1, count)\n"
        "        var power = decimal_point - 1\n"
        "        var power_text = String(abs(power))\n"
        "        if power_text.byte_length() < 2:\n"
        "            power_text = \"0\" + power_text\n"
        "        result += (\"e-\" if power < 0 else \"e+\") + power_text\n"
        "    return result\n",
        NULL};

static const char *const MOJO_ROUND_TO[] = {
        "# round(x, n): the exact binary value rounded to n places, ties to even, read back as the nearest double.\n"
        "def md_round_to(value: Float64, digits: Int) -> Float64:\n"
        "    if digits < 0 or digits > 100:\n"
        "        md_failure(\"round precision must be between 0 and 100\")\n"
        "    if isnan(value) or isinf(value):\n"
        "        return value\n"
        "    var bits = Int(bitcast[DType.uint64](value))\n"
        "    var negative = (bits >> 63) & 1 == 1\n"
        "    var exponent_bits = (bits >> 52) & 0x7FF\n"
        "    var mantissa = bits & 0xFFFFFFFFFFFFF\n"
        "    var exponent: Int\n"
        "    if exponent_bits == 0:\n"
        "        exponent = -1074\n"
        "    else:\n"
        "        mantissa |= 1 << 52\n"
        "        exponent = exponent_bits - 1075\n"
        "    var limbs = List[Int]()\n"
        "    limbs.append(mantissa & 0xFFFFFFFF)\n"
        "    limbs.append(mantissa >> 32)\n"
        "    for _ in range(digits):\n"
        "        md_big_multiply(limbs, 10)\n"
        "    var units: List[Int]\n"
        "    if exponent >= 0:\n"
        "        for _ in range(exponent):\n"
        "            md_big_multiply(limbs, 2)\n"
        "        units = limbs^\n"
        "    else:\n"
        "        units = md_big_shift_right(limbs, -exponent)\n"
        "        if md_big_bit(limbs, -exponent - 1) == 1:\n"
        "            if md_big_low_nonzero(limbs, -exponent - 1) or (len(units) > 0 and units[0] & 1 == 1):\n"
        "                md_big_add_one(units)\n"
        "    var text = md_big_decimal(units^) + \"e-\" + String(digits)\n"
        "    try:\n"
        "        var result = atof(text)\n"
        "        return -result if negative else result\n"
        "    except:\n"
        "        md_failure(\"round: bad number\")\n",
        NULL};

typedef struct {
    Emitter base;
    bool *comptime; /* constants Mojo computes while compiling; the others are functions */
} MojoEmitter;

static void expression(Emitter *out, size_t index);
static void block(Emitter *out, MdBlock body, unsigned depth);

static void put_all(Emitter *out, const char *const *chunks) {
    for (; *chunks; ++chunks) put(out, *chunks);
    put(out, "\n\n\n");
}

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "Int";
    case MD_FLOAT: return "Float64";
    case MD_BOOL: return "Bool";
    case MD_TEXT: return "String";
    }
    return "Int";
}

static const char *zero_value(MdType type) {
    switch (type) {
    case MD_INT: return "0";
    case MD_FLOAT: return "0.0";
    case MD_BOOL: return "False";
    case MD_TEXT: return "String()";
    }
    return "0";
}

static void variable(Emitter *out, size_t index) {
    numbered_name(out, "md_var_", index);
    const MdProgram *program = out->program;
    if (index < program->variable_count && is_constant(program, index) && !((MojoEmitter *)out)->comptime[index]) {
        put(out, "()");
    }
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

static void value(Emitter *out, size_t index) {
    out->bare = true;
    expression(out, index);
}

static void arguments(Emitter *out, size_t first) {
    for (size_t a = first; a != SIZE_MAX; a = out->program->arguments[a].next) {
        if (a != first) put(out, ", ");
        value(out, out->program->arguments[a].expression);
    }
}

static void call1(Emitter *out, const char *name, size_t operand) {
    put(out, name); put(out, "("); value(out, operand); put(out, ")");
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
    case MD_AND: return " and ";
    case MD_OR: return " or ";
    default: return NULL;
    }
}

static const char *helper_name(const MdExpr *expr) {
    bool real = expr->type == MD_FLOAT;
    switch (expr->kind) {
    case MD_FLOOR_DIVIDE: return real ? "md_float_floor" : "md_floor_divide";
    case MD_MODULO: return real ? "md_float_modulo" : "md_modulo";
    case MD_DIVIDE: return "md_float_divide";
    case MD_POWER: return "md_power";
    case MD_REPEAT: return "md_repeat";
    case MD_MIN: return "min";
    case MD_MAX: return "max";
    case MD_ROUND_TO: return "md_round_to";
    default: return NULL;
    }
}

static bool literal(const MdProgram *program, size_t index) {
    int64_t ignored;
    const MdExpr *expr = &program->expressions[index];
    return expr->kind == MD_FLOAT_LITERAL || constant_int(program, index, &ignored) ||
        (expr->kind == MD_NEGATE && program->expressions[expr->value.operands.left].kind == MD_FLOAT_LITERAL);
}

static void expression(Emitter *out, size_t index) {
    const MdProgram *program = out->program;
    const MdExpr *expr = &program->expressions[index];
    bool paren = wrap(out);
    switch (expr->kind) {
    case MD_INTEGER:
        if (expr->value.integer == INT64_MIN) put(out, "Int(-9223372036854775807 - 1)");
        else putf(out, expr->value.integer < 0 && paren ? "(%" PRId64 ")" : "%" PRId64, expr->value.integer);
        break;
    case MD_FLOAT_LITERAL: float_literal(out, expr->value.floating); break;
    case MD_BOOLEAN: put(out, expr->value.boolean ? "True" : "False"); break;
    case MD_STRING: quoted(out, expr->value.text, NULL, ESCAPE_RAW, "\\x%02x"); break;
    case MD_VARIABLE: variable(out, expr->value.variable); break;
    case MD_BIND:
        put(out, "("); expression(out, expr->value.binding.body); put(out, " if md_let(");
        variable(out, expr->value.binding.variable); put(out, ", ");
        value(out, expr->value.binding.initializer); put(out, ") else ");
        put(out, zero_value(expr->type)); put(out, ")");
        break;
    case MD_CALL:
        function_name(out, &program->functions[expr->value.call.function]);
        put(out, "("); arguments(out, expr->value.call.first_argument); put(out, ")");
        break;
    case MD_TO_TEXT: {
        MdType from = program->expressions[expr->value.operands.left].type;
        if (from == MD_TEXT) {
            out->bare = !paren;
            expression(out, expr->value.operands.left);
        } else call1(out, from == MD_INT ? "String" : from == MD_BOOL ? "md_bool_text" : "md_float_text",
                     expr->value.operands.left);
        break;
    }
    case MD_FAILURE:
        put(out, "md_abort(");
        value(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "md_utf8_char(");
        value(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "md_utf8_byte(");
        value(out, expr->value.operands.left);
        put(out, ", ");
        value(out, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_LENGTH: call1(out, "md_length", expr->value.operands.left); break;
    case MD_TO_FLOAT: call1(out, "Float64", expr->value.operands.left); break;
    case MD_ABS: call1(out, expr->type == MD_INT ? "md_abs" : "abs", expr->value.operands.left); break;
    case MD_ROUND_INT: call1(out, "md_round_int", expr->value.operands.left); break;
    case MD_NOT:
        put(out, paren ? "(not " : "not "); expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    case MD_NEGATE: {
        const MdExpr *operand = &program->expressions[expr->value.operands.left];
        if (operand->kind == MD_FLOAT_LITERAL && operand->value.floating == 0) {
            put(out, "-Float64(0.0)"); /* a literal zero has no sign while compiling */
            break;
        }
        put(out, paren ? "(-" : "-"); expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    }
    default: {
        size_t left = expr->value.operands.left, right = expr->value.operands.right;
        const char *helper = helper_name(expr);
        if (helper) {
            put(out, helper); put(out, "(");
            value(out, left); put(out, ", "); value(out, right); put(out, ")");
            break;
        }
        const char *op = operator_token(expr->kind);
        if (!op) {
            out->ok = false;
            return;
        }
        if (paren) put(out, "(");
        bool arithmetic = expr->kind == MD_ADD || expr->kind == MD_SUBTRACT || expr->kind == MD_MULTIPLY;
        if (arithmetic && literal(program, left)) {
            /* Literals alone are computed exactly while compiling; typing one keeps 64-bit arithmetic. */
            put(out, expr->type == MD_INT ? "Int(" : "Float64(");
            value(out, left); put(out, ")");
        } else {
            out->bare = same_chain(program, expr, left);
            expression(out, left);
        }
        put(out, op); expression(out, right);
        if (paren) put(out, ")");
        break;
    }
    }
}

static void declare_binding(Emitter *out, size_t index, unsigned depth) {
    size_t target = out->program->expressions[index].value.binding.variable;
    MdType type = out->program->variables[target].type;
    indent_by(out, depth, "    ");
    put(out, "var "); variable(out, target); put(out, ": "); put(out, type_name(type));
    put(out, " = "); put(out, zero_value(type)); put(out, "\n");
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

static void body_block(Emitter *out, MdBlock body, unsigned depth) {
    if (empty_block(body)) {
        indent_by(out, depth, "    ");
        put(out, "pass\n");
    } else block(out, body, depth);
}

static void if_chain(Emitter *out, const MdStatement *statement, unsigned depth, bool elif) {
    put(out, elif ? "elif " : "if "); value(out, statement->value.branch.condition); put(out, ":\n");
    body_block(out, statement->value.branch.body, depth + 1);
    MdBlock alternate = statement->value.branch.alternate;
    const MdStatement *next = else_if(out->program, alternate);
    if (next) {
        indent_by(out, depth, "    ");
        if_chain(out, next, depth, true);
        return;
    }
    if (!empty_block(alternate)) {
        indent_by(out, depth, "    "); put(out, "else:\n");
        block(out, alternate, depth + 1);
    }
}

static void limit(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.literal_stop) value(out, statement->value.range.stop);
    else putf(out, "md_stop_%zu", index);
}

static void step_value(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.known_step) value(out, statement->value.range.step);
    else putf(out, "md_step_%zu", index);
}

static void advance(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index, bool cursor) {
    if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, statement->value.range.variable);
    if (shape.unit_step) {
        put(out, shape.ascending ? " += 1\n" : " -= 1\n");
        return;
    }
    put(out, " = md_next_range(");
    if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, statement->value.range.variable);
    put(out, ", "); step_value(out, statement, shape, index);
    put(out, ", "); limit(out, statement, shape, index); put(out, ")\n");
}

/* Ranges are while loops that cannot step past the largest int. When the body continues or assigns the loop
 * variable, a separate cursor advances first, so `continue` keeps the step. */
static void range_loop(Emitter *out, const MdStatement *statement, size_t index, unsigned depth) {
    const MdProgram *program = out->program;
    RangeShape shape = range_shape(program, statement);
    bool cursor = shape.own_cursor || loop_continues(program, statement->value.range.body);
    size_t target = statement->value.range.variable;
    put(out, "var ");
    if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
    put(out, ": Int = "); value(out, statement->value.range.start); put(out, "\n");
    if (!shape.literal_stop) {
        indent_by(out, depth, "    ");
        putf(out, "var md_stop_%zu: Int = ", index); value(out, statement->value.range.stop); put(out, "\n");
    }
    if (!shape.known_step) {
        indent_by(out, depth, "    ");
        putf(out, "var md_step_%zu: Int = md_range_step(", index); value(out, statement->value.range.step); put(out, ")\n");
    }
    indent_by(out, depth, "    ");
    put(out, "while ");
    if (shape.known_step) {
        if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
        put(out, shape.ascending ? " < " : " > "); limit(out, statement, shape, index);
    } else {
        for (int pass = 0; pass < 2; ++pass) {
            putf(out, pass ? " or (md_step_%zu < 0 and " : "(md_step_%zu > 0 and ", index);
            if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
            put(out, pass ? " > " : " < "); limit(out, statement, shape, index); put(out, ")");
        }
    }
    put(out, ":\n");
    if (cursor) {
        indent_by(out, depth + 1, "    ");
        put(out, "var "); variable(out, target); putf(out, ": Int = md_cursor_%zu\n", index);
        indent_by(out, depth + 1, "    ");
        advance(out, statement, shape, index, true);
        if (!empty_block(statement->value.range.body)) block(out, statement->value.range.body, depth + 1);
        return;
    }
    if (!empty_block(statement->value.range.body)) block(out, statement->value.range.body, depth + 1);
    if (!block_ends(program, statement->value.range.body)) {
        indent_by(out, depth + 1, "    ");
        advance(out, statement, shape, index, false);
    }
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        declare_bindings(out, statement, depth);
        indent_by(out, depth, "    ");
        switch (statement->kind) {
        case MD_DECLARE: {
            size_t target = statement->value.assignment.variable;
            put(out, "var "); variable(out, target); put(out, ": ");
            put(out, type_name(program->variables[target].type)); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, "\n");
            break;
        }
        case MD_ASSIGN:
            variable(out, statement->value.assignment.variable); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, "\n");
            break;
        case MD_PRINT:
            put(out, "print(");
            for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
                if (a != statement->value.first_argument) put(out, ", ");
                size_t argument = program->arguments[a].expression;
                if (program->expressions[argument].type == MD_FLOAT) call1(out, "md_float_text", argument);
                else value(out, argument);
            }
            put(out, ")\n");
            break;
        case MD_IF:
            if_chain(out, statement, depth, false);
            break;
        case MD_WHILE:
            put(out, "while "); value(out, statement->value.branch.condition); put(out, ":\n");
            body_block(out, statement->value.branch.body, depth + 1);
            break;
        case MD_RANGE:
            range_loop(out, statement, i, depth);
            break;
        case MD_RETURN:
            put(out, "return "); value(out, statement->value.expression); put(out, "\n");
            break;
        case MD_BREAK: put(out, "break\n"); break;
        case MD_CONTINUE: put(out, "continue\n"); break;
        case MD_PASS: put(out, "pass\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        }
        if (statement_ends(program, statement)) break;
    }
}

/* Whether Mojo can compute a constant while compiling: literals, other such constants and plain operators. */
static bool computable(const MdProgram *program, size_t index, const bool *comptime) {
    const MdExpr *expr = &program->expressions[index];
    switch (expr->kind) {
    case MD_INTEGER: case MD_BOOLEAN: case MD_STRING: case MD_FLOAT_LITERAL: return true;
    case MD_VARIABLE: return comptime[expr->value.variable];
    case MD_NEGATE: case MD_NOT: case MD_TO_FLOAT:
        return computable(program, expr->value.operands.left, comptime);
    case MD_ADD: case MD_SUBTRACT: case MD_MULTIPLY: case MD_AND: case MD_OR: case MD_CONCAT:
    case MD_LESS: case MD_LESS_EQUAL: case MD_GREATER: case MD_GREATER_EQUAL: case MD_EQUAL: case MD_NOT_EQUAL:
        return computable(program, expr->value.operands.left, comptime) &&
            computable(program, expr->value.operands.right, comptime);
    default: return false;
    }
}

static bool fails(const Usage *use) {
    return use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
}

static void runtime(Emitter *out, const Usage *use) {
    if (use->any[MD_FAILURE]) {
        put(out, "def md_abort(message: String) -> String:\n"
                 "    md_failure(message)\n"
                 "\n");
    }
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "def md_utf8_char(code: Int) -> String:\n"
                 "    if code <= 0 or code > 0x10ffff or (code >= 0xd800 and code <= 0xdfff):\n"
                 "        return \"\"\n"
                 "    return chr(code)\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "def md_utf8_byte(text: String, offset: Int) -> Int:\n"
                 "    var bytes = text.as_bytes()\n"
                 "    if offset < 0 or offset >= len(bytes):\n"
                 "        return -1\n"
                 "    return Int(bytes[offset])\n"
                 "\n"
                 "\n");
    }
    if (fails(use)) put_all(out, MOJO_FAILURE);
    if (use->text_of[MD_BOOL]) put_all(out, MOJO_BOOL_TEXT);
    if (use->any[MD_BIND]) put_all(out, MOJO_LET);
    if (use->float_text || use->any[MD_ROUND_TO]) put_all(out, MOJO_BIG);
    if (use->float_text) put_all(out, MOJO_FLOAT_TEXT);
    if (use->any[MD_ROUND_TO]) put_all(out, MOJO_ROUND_TO);
    if (use->any[MD_LENGTH]) {
        put(out, "# len(): code points, so count every byte that does not continue a UTF-8 sequence.\n"
                 "def md_length(text: String) -> Int:\n"
                 "    var count = 0\n"
                 "    for byte in text.as_bytes():\n"
                 "        if (byte & 0xC0) != 0x80:\n"
                 "            count += 1\n"
                 "    return count\n\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "def md_repeat(text: String, count: Int) -> String:\n"
                 "    if count <= 0:\n        return String()\n"
                 "    return text * count\n\n\n");
    }
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "def md_floor_divide(a: Int, b: Int) -> Int:\n"
                 "    if b == 0:\n        md_failure(\"integer division by zero\")\n"
                 "    if b == -1:\n        return 0 - a\n"
                 "    return a // b\n\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "def md_modulo(a: Int, b: Int) -> Int:\n"
                 "    if b == 0:\n        md_failure(\"integer modulo by zero\")\n"
                 "    if b == -1:\n        return 0\n"
                 "    return a % b\n\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "def md_float_divide(a: Float64, b: Float64) -> Float64:\n"
                 "    if b == 0:\n        md_failure(\"float division by zero\")\n"
                 "    return a / b\n\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO]) {
        put(out, "def md_fmod(a: Float64, b: Float64) -> Float64:\n"
                 "    return external_call[\"fmod\", Float64](a, b)\n\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "def md_float_floor(a: Float64, b: Float64) -> Float64:\n"
                 "    if b == 0:\n        md_failure(\"float floor division by zero\")\n"
                 "    var r = md_fmod(a, b)\n"
                 "    var q = (a - r) / b\n"
                 "    if r != 0 and (r < 0) != (b < 0):\n        q -= 1\n"
                 "    if q == 0:\n"
                 "        var quotient = a / b\n"
                 "        return -abs(q) if quotient < 0 or (quotient == 0 and 1.0 / quotient < 0) else abs(q)\n"
                 "    var whole = floor(q)\n"
                 "    return whole + 1 if q - whole > 0.5 else whole\n\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "def md_float_modulo(a: Float64, b: Float64) -> Float64:\n"
                 "    if b == 0:\n        md_failure(\"float modulo by zero\")\n"
                 "    var r = md_fmod(a, b)\n"
                 "    if r == 0:\n        return abs(r) if b > 0 else -abs(r)\n"
                 "    if (r < 0) != (b < 0):\n        r += b\n"
                 "    return r\n\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "def md_power(base: Int, exponent: Int) -> Int:\n"
                 "    if exponent < 0:\n        md_failure(\"negative exponent for an int power\")\n"
                 "    var result = 1\n    var factor = base\n    var remaining = exponent\n"
                 "    while remaining > 0:\n"
                 "        if remaining & 1 != 0:\n            result = result * factor\n"
                 "        remaining >>= 1\n"
                 "        if remaining != 0:\n            factor = factor * factor\n"
                 "    return result\n\n\n");
    }
    if (use->on_int[MD_ABS]) put(out, "def md_abs(value: Int) -> Int:\n    return 0 - value if value < 0 else value\n\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "# round(): ties go to the even neighbour, as in Python.\n"
                 "def md_round_int(value: Float64) -> Int:\n"
                 "    var whole = floor(value)\n"
                 "    var fraction = value - whole\n"
                 "    if fraction > 0.5 or (fraction == 0.5 and md_fmod(whole, 2.0) != 0):\n        whole += 1\n"
                 "    if not (whole >= -9223372036854775808.0 and whole < 9223372036854775808.0):\n"
                 "        md_failure(\"cannot convert float to int\")\n"
                 "    return Int(whole)\n\n\n");
    }
    if (use->range) {
        put(out, "def md_range_step(step: Int) -> Int:\n"
                 "    if step == 0:\n        md_failure(\"range() step must not be zero\")\n"
                 "    return step\n\n\n"
                 "# The next value of a range, or its stop when the step would pass the largest int.\n"
                 "def md_next_range(position: Int, step: Int, stop: Int) -> Int:\n"
                 "    if step > 0 and position > 9223372036854775807 - step:\n        return stop\n"
                 "    if step < 0 and position < (-9223372036854775807 - 1) - step:\n        return stop\n"
                 "    return position + step\n\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    bool *comptime = calloc(program->variable_count ? program->variable_count : 1, sizeof(bool));
    if (!comptime) return false;
    MojoEmitter mojo = {{write, output, program, true, false}, comptime};
    Emitter *out = &mojo.base;
    Usage use = program_usage(program);
    bool fmod_needed = use.on_float[MD_FLOOR_DIVIDE] || use.on_float[MD_MODULO] || use.any[MD_ROUND_INT];
    put(out, "# Generated by Markdown Code. Run with: mojo run <file>.mojo (Mojo 1.2+)\n");
    if (fails(&use)) put(out, "from std.sys import exit, stderr\nfrom std.os import abort\n");
    if (use.float_text || use.any[MD_ROUND_TO]) put(out, "from std.memory import bitcast\nfrom std.math import isnan, isinf\n");
    if (fmod_needed) put(out, "from std.ffi import external_call\n");
    if (use.on_float[MD_FLOOR_DIVIDE] || use.any[MD_ROUND_INT]) put(out, "from std.math import floor\n");
    put(out, "\n\n");
    runtime(out, &use);
    if (use.any[MD_ROUND_INT] && !(use.on_float[MD_FLOOR_DIVIDE] || use.on_float[MD_MODULO])) {
        put(out, "def md_fmod(a: Float64, b: Float64) -> Float64:\n"
                 "    return external_call[\"fmod\", Float64](a, b)\n\n\n");
    }
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        size_t target = statement->value.assignment.variable;
        const char *type = type_name(program->variables[target].type);
        if (computable(program, statement->value.assignment.expression, comptime)) {
            comptime[target] = true;
            put(out, "comptime "); variable(out, target); putf(out, ": %s = ", type);
            value(out, statement->value.assignment.expression); put(out, "\n\n\n");
        } else {
            put(out, "def "); variable(out, target); putf(out, " -> %s:  # a constant\n", type);
            declare_bindings(out, statement, 1);
            put(out, "    return "); value(out, statement->value.assignment.expression); put(out, "\n\n\n");
        }
    }
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(out, "def "); function_name(out, function); put(out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (j) put(out, ", ");
            if (block_assigns(program, function->body, parameter)) put(out, "var ");
            variable(out, parameter); put(out, ": "); put(out, type_name(program->variables[parameter].type));
        }
        put(out, ") -> "); put(out, type_name(function->type)); put(out, ":\n");
        body_block(out, function->body, 1);
        put(out, "\n\n");
    }
    put(out, "def main():\n");
    body_block(out, program->main, 1);
    bool ok = out->ok;
    free(comptime);
    return ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "mojo", ".mojo", emit, true, false};
    return &generator;
}
