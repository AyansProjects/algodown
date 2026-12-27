#include "../../core/pack.h"

static void expression(Emitter *out, size_t index);
static void block(Emitter *out, MdBlock body, unsigned depth);

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "Int";
    case MD_FLOAT: return "Float64";
    case MD_BOOL: return "Bool";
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

static const char *operator_token(const MdExpr *expr) {
    switch (expr->kind) {
    case MD_ADD: return " + ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: return " * ";
    case MD_CONCAT: return " * ";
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
    case MD_FLOOR_DIVIDE: return real ? "md_float_floor" : "md_floor_divide";
    case MD_MODULO: return real ? "md_float_modulo" : "md_modulo";
    case MD_DIVIDE: return "md_float_divide";
    case MD_POWER: return "md_power";
    case MD_REPEAT: return "md_repeat";
    case MD_MIN: return "md_min";
    case MD_MAX: return "md_max";
    case MD_ROUND_TO: return "md_round_to";
    default: return NULL;
    }
}

static void unary_call(Emitter *out, const char *name, size_t operand) {
    put(out, name); put(out, "("); value(out, operand); put(out, ")");
}

static void expression(Emitter *out, size_t index) {
    const MdProgram *program = out->program;
    const MdExpr *expr = &program->expressions[index];
    bool paren = wrap(out);
    switch (expr->kind) {
    case MD_INTEGER:
        if (expr->value.integer == INT64_MIN) put(out, "typemin(Int)");
        else putf(out, expr->value.integer < 0 && paren ? "(%" PRId64 ")" : "%" PRId64, expr->value.integer);
        break;
    case MD_FLOAT_LITERAL: float_literal(out, expr->value.floating); break;
    case MD_BOOLEAN: put(out, expr->value.boolean ? "true" : "false"); break;
    case MD_STRING: quoted(out, expr->value.text, "$", ESCAPE_RAW, "\\x%02x"); break;
    case MD_VARIABLE: variable(out, expr->value.variable); break;
    case MD_BIND:
        put(out, "let "); variable(out, expr->value.binding.variable); put(out, " = ");
        value(out, expr->value.binding.initializer); put(out, "; ");
        value(out, expr->value.binding.body); put(out, " end");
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
        } else unary_call(out, from == MD_INT ? "string" : from == MD_BOOL ? "md_bool_text" : "md_float_text",
                          expr->value.operands.left);
        break;
    }
    case MD_FAILURE:
        put(out, "md_failure(");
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
    case MD_LENGTH: unary_call(out, "length", expr->value.operands.left); break;
    case MD_TO_FLOAT: unary_call(out, "Float64", expr->value.operands.left); break;
    case MD_ABS: unary_call(out, "abs", expr->value.operands.left); break;
    case MD_ROUND_INT: unary_call(out, "md_round_int", expr->value.operands.left); break;
    case MD_NEGATE: case MD_NOT:
        put(out, paren ? "(" : ""); put(out, expr->kind == MD_NOT ? "!" : "-");
        expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    default: {
        size_t left = expr->value.operands.left, right = expr->value.operands.right;
        const char *helper = helper_name(expr);
        const char *op = operator_token(expr);
        if (helper) {
            put(out, helper); put(out, "(");
            value(out, left); put(out, ", "); value(out, right); put(out, ")");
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

static void if_chain(Emitter *out, const MdStatement *statement, unsigned depth, bool first) {
    put(out, first ? "if " : "elseif ");
    value(out, statement->value.branch.condition); put(out, "\n");
    block(out, statement->value.branch.body, depth + 1);
    MdBlock alternate = statement->value.branch.alternate;
    const MdStatement *next = else_if(out->program, alternate);
    indent_by(out, depth, "    ");
    if (next) {
        if_chain(out, next, depth, false);
        return;
    }
    if (!empty_block(alternate)) {
        put(out, "else\n");
        block(out, alternate, depth + 1);
        indent_by(out, depth, "    ");
    }
    put(out, "end\n");
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent_by(out, depth, "    ");
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN: {
            size_t target = statement->value.assignment.variable;
            if (statement->kind == MD_DECLARE) put(out, "local ");
            variable(out, target);
            if (statement->kind == MD_DECLARE) {
                put(out, "::"); put(out, type_name(program->variables[target].type));
            }
            put(out, " = "); value(out, statement->value.assignment.expression); put(out, "\n");
            break;
        }
        case MD_PRINT:
            put(out, "md_print("); arguments(out, statement->value.first_argument); put(out, ")\n");
            break;
        case MD_IF:
            if_chain(out, statement, depth, true);
            break;
        case MD_WHILE:
            put(out, "while "); value(out, statement->value.branch.condition); put(out, "\n");
            block(out, statement->value.branch.body, depth + 1);
            indent_by(out, depth, "    "); put(out, "end\n");
            break;
        case MD_RANGE: {
            /* A Julia for loop gives each iteration a fresh variable, so assigning it never changes the range. */
            int64_t step = 0;
            put(out, "for "); variable(out, statement->value.range.variable); put(out, " in ");
            if (constant_int(program, statement->value.range.step, &step) && step == 1 &&
                program->expressions[statement->value.range.start].kind == MD_INTEGER &&
                program->expressions[statement->value.range.start].value.integer == 0) {
                put(out, "md_range("); value(out, statement->value.range.stop); put(out, ")");
            } else {
                put(out, "md_range("); value(out, statement->value.range.start);
                put(out, ", "); value(out, statement->value.range.stop);
                put(out, ", "); value(out, statement->value.range.step); put(out, ")");
            }
            put(out, "\n");
            block(out, statement->value.range.body, depth + 1);
            indent_by(out, depth, "    "); put(out, "end\n");
            break;
        }
        case MD_RETURN:
            put(out, "return "); value(out, statement->value.expression); put(out, "\n");
            break;
        case MD_BREAK: put(out, "break\n"); break;
        case MD_CONTINUE: put(out, "continue\n"); break;
        case MD_PASS: put(out, "nothing  # no operation\n"); break;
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
        put(out, "function md_utf8_char(code)\n"
                 "    if code <= 0 || code > 0x10ffff || 0xd800 <= code <= 0xdfff\n"
                 "        return \"\"\n"
                 "    end\n"
                 "    return string(Char(code))\n"
                 "end\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "md_utf8_byte(text, offset) = 0 <= offset < ncodeunits(text) ? Int64(codeunit(text, Int(offset) + 1)) : Int64(-1)\n"
                 "\n");
    }
    if (use->print) {
        put(out, "md_text(value) = string(value)\n");
        put(out, "md_text(value::Bool) = md_bool_text(value)\n");
        if (use->printed[MD_FLOAT]) put(out, "md_text(value::Float64) = md_float_text(value)\n");
        put(out, "md_print(values...) = println(join(map(md_text, values), \" \"))\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) put(out, "md_bool_text(value::Bool) = value ? \"True\" : \"False\"\n\n");
    if (use->float_text) {
        put(out, "# Python's repr: the shortest decimal that reads back as the same float.\n"
                 "function md_float_text(value::Float64)\n"
                 "    isnan(value) && return \"nan\"\n"
                 "    isinf(value) && return value > 0 ? \"inf\" : \"-inf\"\n"
                 "    value == 0 && return signbit(value) ? \"-0.0\" : \"0.0\"\n"
                 "    shortest = string(abs(value))\n"
                 "    parts = split(shortest, 'e')\n"
                 "    mantissa = parts[1]\n"
                 "    exponent = length(parts) > 1 ? parse(Int, parts[2]) : 0\n"
                 "    point = findfirst('.', mantissa)\n"
                 "    digits = replace(mantissa, \".\" => \"\")\n"
                 "    exponent += (point === nothing ? length(mantissa) : point - 1) - 1\n"
                 "    while length(digits) > 1 && startswith(digits, \"0\")\n"
                 "        digits = digits[2:end]\n"
                 "        exponent -= 1\n"
                 "    end\n"
                 "    digits = rstrip(digits, '0')\n"
                 "    text = if exponent < -4 || exponent >= 16\n"
                 "        fraction = length(digits) > 1 ? digits[1:1] * \".\" * digits[2:end] : digits\n"
                 "        fraction * (exponent < 0 ? \"e-\" : \"e+\") * lpad(string(abs(exponent)), 2, '0')\n"
                 "    elseif exponent < 0\n"
                 "        \"0.\" * \"0\"^(-exponent - 1) * digits\n"
                 "    elseif length(digits) <= exponent + 1\n"
                 "        digits * \"0\"^(exponent + 1 - length(digits)) * \".0\"\n"
                 "    else\n"
                 "        digits[1:exponent + 1] * \".\" * digits[exponent + 2:end]\n"
                 "    end\n"
                 "    return value < 0 ? \"-\" * text : text\n"
                 "end\n\n");
    }
    if (fails(use)) {
        put(out, "function md_failure(message)\n"
                 "    flush(stdout)\n"
                 "    println(stderr, \"error: \", message)\n"
                 "    exit(1)\n"
                 "end\n\n");
    }
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "function md_floor_divide(a::Int, b::Int)\n"
                 "    b == 0 && md_failure(\"integer division by zero\")\n"
                 "    return b == -1 ? -a : fld(a, b)\n"
                 "end\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "function md_modulo(a::Int, b::Int)\n"
                 "    b == 0 && md_failure(\"integer modulo by zero\")\n"
                 "    return mod(a, b)\n"
                 "end\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "function md_float_divide(a::Float64, b::Float64)\n"
                 "    b == 0 && md_failure(\"float division by zero\")\n"
                 "    return a / b\n"
                 "end\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "function md_float_floor(a::Float64, b::Float64)\n"
                 "    b == 0 && md_failure(\"float floor division by zero\")\n"
                 "    r = rem(a, b)\n"
                 "    q = (a - r) / b\n"
                 "    if r != 0 && (r < 0) != (b < 0)\n"
                 "        q -= 1\n"
                 "    end\n"
                 "    q == 0 && return copysign(0.0, a / b)\n"
                 "    f = floor(q)\n"
                 "    return q - f > 0.5 ? f + 1 : f\n"
                 "end\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "function md_float_modulo(a::Float64, b::Float64)\n"
                 "    b == 0 && md_failure(\"float modulo by zero\")\n"
                 "    r = rem(a, b)\n"
                 "    r == 0 && return copysign(0.0, b)\n"
                 "    return (r < 0) != (b < 0) ? r + b : r\n"
                 "end\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "function md_power(base::Int, exponent::Int)\n"
                 "    exponent < 0 && md_failure(\"negative exponent for an int power\")\n"
                 "    return base^exponent\n"
                 "end\n\n");
    }
    if (use->any[MD_REPEAT]) put(out, "md_repeat(text::String, count::Int) = count <= 0 ? \"\" : text^count\n\n");
    if (use->any[MD_MIN]) put(out, "md_min(a, b) = b < a ? b : a\n\n");
    if (use->any[MD_MAX]) put(out, "md_max(a, b) = b > a ? b : a\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "function md_round_int(value::Float64)\n"
                 "    rounded = round(value)\n"
                 "    -0x1p63 <= rounded < 0x1p63 || md_failure(\"cannot convert float to int\")\n"
                 "    return Int(rounded)\n"
                 "end\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "# Rounds the exact binary value to decimal places, ties to even, as Python does.\n"
                 "function md_round_to(value::Float64, digits::Int)\n"
                 "    0 <= digits <= 100 || md_failure(\"round precision must be between 0 and 100\")\n"
                 "    (isfinite(value) && value != 0) || return value\n"
                 "    units = round(BigInt, Rational{BigInt}(value) * big(10)^digits, RoundNearest)\n"
                 "    result = parse(Float64, string(abs(units), \"e-\", digits))\n"
                 "    return value < 0 ? -result : result\n"
                 "end\n\n");
    }
    if (use->range) {
        put(out, "# Python's range(start, stop, step) as a Julia range.\n"
                 "function md_range(start::Int, stop::Int, step::Int = 1)\n"
                 "    step == 0 && md_failure(\"range() step must not be zero\")\n"
                 "    (step > 0 ? start < stop : start > stop) || return start:step:start - step\n"
                 "    return start:step:(step > 0 ? stop - 1 : stop + 1)\n"
                 "end\n"
                 "md_range(stop::Int) = md_range(0, stop, 1)\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    put(&out, "# Generated by Markdown Code.\n\n");
    runtime(&out, &use);
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        put(&out, "const "); variable(&out, statement->value.assignment.variable); put(&out, " = ");
        value(&out, statement->value.assignment.expression); put(&out, "\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, "function "); function_name(&out, function); put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (j) put(&out, ", ");
            variable(&out, parameter); put(&out, "::"); put(&out, type_name(program->variables[parameter].type));
        }
        put(&out, ")::"); put(&out, type_name(function->type)); put(&out, "\n");
        block(&out, function->body, 1);
        put(&out, "end\n\n");
    }
    put(&out, "function main()\n");
    block(&out, program->main, 1);
    put(&out, "end\n\nmain()\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "julia", ".jl", emit, true, false};
    return &generator;
}
