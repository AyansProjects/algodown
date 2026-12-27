#include "../../core/pack.h"

static void expression(Emitter *out, size_t index);
static void value(Emitter *out, size_t index);

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "Int";
    case MD_FLOAT: return "Double";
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
        if (expr->value.integer == INT64_MIN) put(out, "Int.min");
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
        quoted(out, expr->value.text, NULL, ESCAPE_RAW, "\\u{%X}");
        break;
    case MD_VARIABLE:
        variable(out, expr->value.variable);
        break;
    case MD_BIND:
        put(out, "{ () -> "); put(out, type_name(expr->type)); put(out, " in let ");
        variable(out, expr->value.binding.variable); put(out, " = ");
        value(out, expr->value.binding.initializer); put(out, "; return ");
        value(out, expr->value.binding.body); put(out, " }()");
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
        put(out, from == MD_INT ? "String(" : from == MD_BOOL ? "mdBoolText(" : "mdFloatText(");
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
    case MD_LENGTH: expression(out, expr->value.operands.left); put(out, ".unicodeScalars.count"); break;
    case MD_TO_FLOAT: put(out, "Double("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_ABS: put(out, "abs("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_ROUND_INT: put(out, "mdRoundInt("); out->bare = true; expression(out, expr->value.operands.left); put(out, ")"); break;
    case MD_NEGATE: case MD_NOT: {
        /* Swift traps on overflow; `0 &- x` wraps like the other targets. */
        bool wrapping = expr->kind == MD_NEGATE && expr->type == MD_INT &&
            program->expressions[expr->value.operands.left].kind != MD_INTEGER;
        put(out, paren ? "(" : "");
        put(out, expr->kind == MD_NOT ? "!" : wrapping ? "0 &- " : "-");
        expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    }
    default: {
        size_t left = expr->value.operands.left, right = expr->value.operands.right;
        if ((expr->kind == MD_EQUAL || expr->kind == MD_NOT_EQUAL) &&
            program->expressions[left].type == MD_TEXT) {
            if (paren) put(out, "(");
            if (expr->kind == MD_NOT_EQUAL) put(out, "!");
            expression(out, left);
            put(out, ".utf8.elementsEqual(");
            expression(out, right);
            put(out, ".utf8)");
            if (paren) put(out, ")");
            break;
        }
        const char *helper = helper_name(expr);
        const char *op = operator_token(expr->kind);
        if (expr->type == MD_INT) {
            if (expr->kind == MD_ADD) op = " &+ ";
            else if (expr->kind == MD_SUBTRACT) op = " &- ";
            else if (expr->kind == MD_MULTIPLY) op = " &* ";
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
    put(out, "if "); condition(out, statement->value.branch.condition); put(out, " {\n");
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
    put(out, "for ");
    if (shape.own_cursor) putf(out, "md_cursor_%zu", index); else variable(out, statement->value.range.variable);
    put(out, " in stride(from: "); value(out, statement->value.range.start);
    put(out, ", to: "); value(out, statement->value.range.stop);
    put(out, ", by: ");
    if (shape.known_step) value(out, statement->value.range.step);
    else {
        put(out, "mdRangeStep("); value(out, statement->value.range.step); put(out, ")");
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
            if (statement->kind == MD_DECLARE) put(out, reassigned(program, target) ? "var " : "let ");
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
            put(out, "while ");
            condition(out, statement->value.branch.condition);
            put(out, " {\n");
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

static bool fails(const Usage *use) {
    return use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_REPEAT] || use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
}

static void runtime(Emitter *out, const Usage *use) {
    if (use->any[MD_FAILURE]) {
        put(out, "func mdAbort(_ message: String) -> String { mdFailure(message) }\n"
                 "\n");
    }
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "func mdUtf8Char(_ code: Int) -> String {\n"
                 "    guard code > 0, let scalar = UnicodeScalar(code) else { return \"\" }\n"
                 "    return String(scalar)\n"
                 "}\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "func mdUtf8Byte(_ text: String, _ offset: Int) -> Int {\n"
                 "    let bytes = text.utf8\n"
                 "    guard offset >= 0, offset < bytes.count else { return -1 }\n"
                 "    return Int(bytes[bytes.index(bytes.startIndex, offsetBy: offset)])\n"
                 "}\n"
                 "\n");
    }
    if (use->print) {
        put(out, "func mdPrint(_ values: Any...) {\n"
                 "    print(values.map { value -> String in\n"
                 "        switch value {\n"
                 "        case let flag as Bool: return mdBoolText(flag)\n");
        if (use->printed[MD_FLOAT]) put(out, "        case let number as Double: return mdFloatText(number)\n");
        put(out, "        default: return \"\\(value)\"\n"
                 "        }\n"
                 "    }.joined(separator: \" \"))\n"
                 "}\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) {
        put(out, "func mdBoolText(_ value: Bool) -> String {\n    return value ? \"True\" : \"False\"\n}\n\n");
    }
    if (use->float_text) {
        put(out, "/// Python's repr: the shortest decimal that reads back as the same double.\n"
                 "func mdFloatText(_ value: Double) -> String {\n"
                 "    if value.isNaN { return \"nan\" }\n"
                 "    if value.isInfinite { return value > 0 ? \"inf\" : \"-inf\" }\n"
                 "    if value == 0 { return value.sign == .minus ? \"-0.0\" : \"0.0\" }\n"
                 "    let shortest = Swift.abs(value).description\n"
                 "    let parts = shortest.split(separator: \"e\")\n"
                 "    let mantissa = String(parts[0])\n"
                 "    var exponent = parts.count > 1 ? Int(parts[1])! : 0\n"
                 "    let point = mantissa.firstIndex(of: \".\")\n"
                 "    var digits = mantissa.replacingOccurrences(of: \".\", with: \"\")\n"
                 "    exponent += (point.map { mantissa.distance(from: mantissa.startIndex, to: $0) } ?? mantissa.count) - 1\n"
                 "    while digits.count > 1 && digits.hasPrefix(\"0\") { digits.removeFirst(); exponent -= 1 }\n"
                 "    while digits.count > 1 && digits.hasSuffix(\"0\") { digits.removeLast() }\n"
                 "    let text: String\n"
                 "    if exponent < -4 || exponent >= 16 {\n"
                 "        let fraction = digits.count > 1 ? String(digits.prefix(1)) + \".\" + digits.dropFirst() : digits\n"
                 "        text = fraction + (exponent < 0 ? \"e-\" : \"e+\") + (Swift.abs(exponent) < 10 ? \"0\" : \"\") + String(Swift.abs(exponent))\n"
                 "    } else if exponent < 0 {\n"
                 "        text = \"0.\" + String(repeating: \"0\", count: -exponent - 1) + digits\n"
                 "    } else if digits.count <= exponent + 1 {\n"
                 "        text = digits + String(repeating: \"0\", count: exponent + 1 - digits.count) + \".0\"\n"
                 "    } else {\n"
                 "        text = String(digits.prefix(exponent + 1)) + \".\" + digits.dropFirst(exponent + 1)\n"
                 "    }\n"
                 "    return value < 0 ? \"-\" + text : text\n"
                 "}\n\n");
    }
    if (fails(use)) {
        put(out, "func mdFailure(_ message: String) -> Never {\n"
                 "    fflush(stdout)\n"
                 "    fputs(\"error: \\(message)\\n\", stderr)\n"
                 "    exit(1)\n"
                 "}\n\n");
    }
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "func mdFloorDivide(_ a: Int, _ b: Int) -> Int {\n"
                 "    if b == 0 { mdFailure(\"integer division by zero\") }\n"
                 "    if b == -1 { return 0 &- a }\n"
                 "    let q = a / b\n"
                 "    return a % b != 0 && (a < 0) != (b < 0) ? q - 1 : q\n"
                 "}\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "func mdModulo(_ a: Int, _ b: Int) -> Int {\n"
                 "    if b == 0 { mdFailure(\"integer modulo by zero\") }\n"
                 "    if b == -1 { return 0 }\n"
                 "    let r = a % b\n"
                 "    return r != 0 && (r < 0) != (b < 0) ? r + b : r\n"
                 "}\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "func mdFloatDivide(_ a: Double, _ b: Double) -> Double {\n"
                 "    if b == 0 { mdFailure(\"float division by zero\") }\n"
                 "    return a / b\n"
                 "}\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "func mdFloatFloor(_ a: Double, _ b: Double) -> Double {\n"
                 "    if b == 0 { mdFailure(\"float floor division by zero\") }\n"
                 "    let r = a.truncatingRemainder(dividingBy: b)\n"
                 "    var q = (a - r) / b\n"
                 "    if r != 0 && (r < 0) != (b < 0) { q -= 1 }\n"
                 "    if q == 0 { return (a / b).sign == .minus ? -0.0 : 0.0 }\n"
                 "    let floor = q.rounded(.down)\n"
                 "    return q - floor > 0.5 ? floor + 1 : floor\n"
                 "}\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "func mdFloatModulo(_ a: Double, _ b: Double) -> Double {\n"
                 "    if b == 0 { mdFailure(\"float modulo by zero\") }\n"
                 "    let r = a.truncatingRemainder(dividingBy: b)\n"
                 "    if r == 0 { return b.sign == .minus ? -0.0 : 0.0 }\n"
                 "    return (r < 0) != (b < 0) ? r + b : r\n"
                 "}\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "func mdPower(_ base: Int, _ exponent: Int) -> Int {\n"
                 "    if exponent < 0 { mdFailure(\"negative exponent for an int power\") }\n"
                 "    var result = 1, factor = base, remaining = exponent\n"
                 "    while remaining > 0 {\n"
                 "        if remaining & 1 != 0 { result = result &* factor }\n"
                 "        remaining >>= 1\n"
                 "        if remaining != 0 { factor = factor &* factor }\n"
                 "    }\n"
                 "    return result\n"
                 "}\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "func mdRepeat(_ text: String, _ count: Int) -> String {\n"
                 "    return count <= 0 ? \"\" : String(repeating: text, count: count)\n"
                 "}\n\n");
    }
    if (use->on_int[MD_MIN]) put(out, "func mdMin(_ a: Int, _ b: Int) -> Int { return b < a ? b : a }\n\n");
    if (use->on_float[MD_MIN]) put(out, "func mdMin(_ a: Double, _ b: Double) -> Double { return b < a ? b : a }\n\n");
    if (use->on_int[MD_MAX]) put(out, "func mdMax(_ a: Int, _ b: Int) -> Int { return b > a ? b : a }\n\n");
    if (use->on_float[MD_MAX]) put(out, "func mdMax(_ a: Double, _ b: Double) -> Double { return b > a ? b : a }\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "func mdRoundInt(_ value: Double) -> Int {\n"
                 "    let rounded = value.rounded(.toNearestOrEven)\n"
                 "    guard rounded >= -0x1p63 && rounded < 0x1p63 else { mdFailure(\"cannot convert float to int\") }\n"
                 "    return Int(rounded)\n"
                 "}\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "/// Rounds the exact binary value to decimal places, ties to even (C's printf), as Python does.\n"
                 "func mdRoundTo(_ value: Double, _ digits: Int) -> Double {\n"
                 "    if digits < 0 || digits > 100 { mdFailure(\"round precision must be between 0 and 100\") }\n"
                 "    if !value.isFinite { return value }\n"
                 "    return Double(String(format: \"%.*f\", Int32(digits), value))!\n"
                 "}\n\n");
    }
    if (use->range) {
        put(out, "func mdRangeStep(_ step: Int) -> Int {\n"
                 "    if step == 0 { mdFailure(\"range() step must not be zero\") }\n"
                 "    return step\n"
                 "}\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    put(&out, "// Generated by Markdown Code.\n");
    if (fails(&use)) put(&out, "import Foundation\n");
    put(&out, "\n");
    runtime(&out, &use);
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        size_t target = statement->value.assignment.variable;
        put(&out, "let "); variable(&out, target); put(&out, ": ");
        put(&out, type_name(program->variables[target].type)); put(&out, " = ");
        value(&out, statement->value.assignment.expression); put(&out, "\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, "func "); function_name(&out, function); put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (j) put(&out, ", ");
            put(&out, "_ "); variable(&out, parameter);
            put(&out, ": "); put(&out, type_name(program->variables[parameter].type));
        }
        put(&out, ") -> "); put(&out, type_name(function->type)); put(&out, " {\n");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (!block_assigns(program, function->body, parameter)) continue;
            put(&out, "    var "); variable(&out, parameter); put(&out, " = "); variable(&out, parameter); put(&out, "\n");
        }
        block(&out, function->body, 1);
        put(&out, "}\n\n");
    }
    put(&out, "func main() {\n");
    block(&out, program->main, 1);
    put(&out, "}\n\nmain()\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "swift", ".swift", emit, true, false};
    return &generator;
}
