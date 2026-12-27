#include "../../core/pack.h"

/* Zig rejects unused locals, `var`s that never change, shadowing and unreachable code, and it computes
 * literal-only arithmetic at compile time with arbitrary precision. The generator tracks which variables
 * are read and gives literals a type (`@as(i64, 2)`) wherever their arithmetic must happen in 64 bits. */

typedef struct {
    Emitter base;
    bool *read;      /* variables some live statement reads */
    bool *comptime;  /* constants whose value Zig can compute while compiling */
} ZigEmitter;

static void expression(Emitter *out, size_t index);
static void block(Emitter *out, MdBlock body, unsigned depth);

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "i64";
    case MD_FLOAT: return "f64";
    case MD_BOOL: return "bool";
    case MD_TEXT: return "[]const u8";
    }
    return "void";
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
    bool integer = expr->type == MD_INT;
    switch (expr->kind) {
    case MD_ADD: return integer ? " +% " : " + ";
    case MD_SUBTRACT: return integer ? " -% " : " - ";
    case MD_MULTIPLY: return integer ? " *% " : " * ";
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
    case MD_FLOOR_DIVIDE: return real ? "mdFloatFloor" : "mdFloorDivide";
    case MD_MODULO: return real ? "mdFloatModulo" : "mdModulo";
    case MD_DIVIDE: return "mdFloatDivide";
    case MD_POWER: return "mdPower";
    case MD_REPEAT: return "mdRepeat";
    case MD_CONCAT: return "mdConcat";
    case MD_MIN: return real ? "mdMinFloat" : "mdMinInt";
    case MD_MAX: return real ? "mdMaxFloat" : "mdMaxInt";
    case MD_ROUND_TO: return "mdRoundTo";
    default: return NULL;
    }
}

static bool literal(const MdProgram *program, size_t index) {
    int64_t ignored;
    MdExprKind kind = program->expressions[index].kind;
    return kind == MD_FLOAT_LITERAL || constant_int(program, index, &ignored) ||
        (kind == MD_NEGATE && program->expressions[program->expressions[index].value.operands.left].kind ==
            MD_FLOAT_LITERAL);
}

static void call1(Emitter *out, const char *name, size_t operand) {
    put(out, name); put(out, "("); value(out, operand); put(out, ")");
}

static void expression(Emitter *out, size_t index) {
    const MdProgram *program = out->program;
    const MdExpr *expr = &program->expressions[index];
    bool paren = wrap(out);
    switch (expr->kind) {
    case MD_INTEGER:
        if (expr->value.integer == INT64_MIN) put(out, "std.math.minInt(i64)");
        else putf(out, expr->value.integer < 0 && paren ? "(%" PRId64 ")" : "%" PRId64, expr->value.integer);
        break;
    case MD_FLOAT_LITERAL: float_literal(out, expr->value.floating); break;
    case MD_BOOLEAN: put(out, expr->value.boolean ? "true" : "false"); break;
    case MD_STRING: quoted(out, expr->value.text, NULL, ESCAPE_RAW, "\\x%02x"); break;
    case MD_VARIABLE: variable(out, expr->value.variable); break;
    case MD_BIND: {
        /* A labelled block evaluates the binding once, then the comparison that reads it. */
        size_t target = expr->value.binding.variable;
        putf(out, "md_bind_%zu: { const ", index); variable(out, target); put(out, ": ");
        put(out, type_name(program->variables[target].type)); put(out, " = ");
        value(out, expr->value.binding.initializer);
        putf(out, "; break :md_bind_%zu ", index);
        value(out, expr->value.binding.body); put(out, "; }");
        break;
    }
    case MD_CALL:
        function_name(out, &program->functions[expr->value.call.function]);
        put(out, "("); arguments(out, expr->value.call.first_argument); put(out, ")");
        break;
    case MD_TO_TEXT: {
        MdType from = program->expressions[expr->value.operands.left].type;
        if (from == MD_TEXT) {
            out->bare = !paren;
            expression(out, expr->value.operands.left);
        } else call1(out, from == MD_INT ? "mdIntText" : from == MD_BOOL ? "mdBoolText" : "mdFloatText",
                     expr->value.operands.left);
        break;
    }
    case MD_FAILURE:
        put(out, "mdFailure(");
        value(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "mdUtf8Char(");
        value(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "mdUtf8Byte(");
        value(out, expr->value.operands.left);
        put(out, ", ");
        value(out, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_LENGTH: call1(out, "mdLength", expr->value.operands.left); break;
    case MD_TO_FLOAT: put(out, "@as(f64, @floatFromInt("); value(out, expr->value.operands.left); put(out, "))"); break;
    case MD_ABS:
        if (expr->type == MD_INT) call1(out, "mdAbs", expr->value.operands.left);
        else call1(out, "@abs", expr->value.operands.left);
        break;
    case MD_ROUND_INT: call1(out, "mdRoundInt", expr->value.operands.left); break;
    case MD_NOT:
        put(out, "!"); expression(out, expr->value.operands.left);
        break;
    case MD_NEGATE: {
        size_t operand = expr->value.operands.left;
        const MdExpr *inner = &program->expressions[operand];
        if (inner->kind == MD_FLOAT_LITERAL && inner->value.floating == 0) {
            put(out, "-@as(f64, 0.0)"); /* a compile-time zero would lose its sign */
            break;
        }
        put(out, paren ? "(" : "");
        put(out, expr->type == MD_INT && inner->kind != MD_INTEGER ? "-%" : "-");
        expression(out, operand);
        put(out, paren ? ")" : "");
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
        if ((expr->kind == MD_EQUAL || expr->kind == MD_NOT_EQUAL) && program->expressions[left].type == MD_TEXT) {
            put(out, expr->kind == MD_EQUAL ? "std.mem.eql(u8, " : "!std.mem.eql(u8, ");
            value(out, left); put(out, ", "); value(out, right); put(out, ")");
            break;
        }
        const char *op = operator_token(expr);
        if (!op) {
            out->ok = false;
            return;
        }
        if (paren) put(out, "(");
        bool arithmetic = expr->kind == MD_ADD || expr->kind == MD_SUBTRACT || expr->kind == MD_MULTIPLY;
        if (arithmetic && literal(program, left)) {
            /* A literal alone is computed exactly while compiling; typing it keeps 64-bit arithmetic. */
            put(out, expr->type == MD_INT ? "@as(i64, " : "@as(f64, ");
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

static void if_chain(Emitter *out, const MdStatement *statement, unsigned depth) {
    put(out, "if ("); value(out, statement->value.branch.condition); put(out, ") {\n");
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

static void counter(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.own_cursor) putf(out, "md_cursor_%zu", index);
    else variable(out, statement->value.range.variable);
}

static void limit(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.literal_stop) value(out, statement->value.range.stop);
    else putf(out, "md_stop_%zu", index);
}

static void range_loop(Emitter *out, const MdStatement *statement, size_t index, unsigned depth) {
    RangeShape shape = range_shape(out->program, statement);
    put(out, "var "); counter(out, statement, shape, index); put(out, ": i64 = ");
    value(out, statement->value.range.start); put(out, ";\n");
    if (!shape.literal_stop) {
        indent_by(out, depth, "    ");
        putf(out, "const md_stop_%zu: i64 = ", index); value(out, statement->value.range.stop); put(out, ";\n");
    }
    if (!shape.known_step) {
        indent_by(out, depth, "    ");
        putf(out, "const md_step_%zu = mdRangeStep(", index); value(out, statement->value.range.step); put(out, ");\n");
    }
    indent_by(out, depth, "    ");
    put(out, "while (");
    if (shape.known_step) {
        counter(out, statement, shape, index); put(out, shape.ascending ? " < " : " > ");
        limit(out, statement, shape, index);
    } else {
        putf(out, "(md_step_%zu > 0 and ", index);
        counter(out, statement, shape, index); put(out, " < "); limit(out, statement, shape, index);
        putf(out, ") or (md_step_%zu < 0 and ", index);
        counter(out, statement, shape, index); put(out, " > "); limit(out, statement, shape, index);
        put(out, ")");
    }
    put(out, ") : (");
    counter(out, statement, shape, index);
    if (shape.unit_step) put(out, shape.ascending ? " += 1" : " -= 1");
    else {
        put(out, " = mdNextRange("); counter(out, statement, shape, index); put(out, ", ");
        if (shape.known_step) value(out, statement->value.range.step);
        else putf(out, "md_step_%zu", index);
        put(out, ", "); limit(out, statement, shape, index); put(out, ")");
    }
    put(out, ") {\n");
    if (shape.own_cursor) {
        indent_by(out, depth + 1, "    ");
        put(out, "var "); variable(out, statement->value.range.variable); putf(out, ": i64 = md_cursor_%zu;\n", index);
    }
    block(out, statement->value.range.body, depth + 1);
    indent_by(out, depth, "    "); put(out, "}\n");
}

/* Zig rejects a local nobody reads: `_ = name;` says the value is deliberately unused. */
static void discard_unread(Emitter *out, size_t target, unsigned depth) {
    if (((ZigEmitter *)out)->read[target] || reassigned(out->program, target)) return;
    indent_by(out, depth, "    ");
    put(out, "_ = "); variable(out, target); put(out, ";\n");
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent_by(out, depth, "    ");
        switch (statement->kind) {
        case MD_DECLARE: {
            size_t target = statement->value.assignment.variable;
            put(out, reassigned(program, target) ? "var " : "const ");
            variable(out, target); put(out, ": "); put(out, type_name(program->variables[target].type));
            put(out, " = "); value(out, statement->value.assignment.expression); put(out, ";\n");
            discard_unread(out, target, depth);
            break;
        }
        case MD_ASSIGN:
            variable(out, statement->value.assignment.variable); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, ";\n");
            break;
        case MD_PRINT:
            put(out, "mdPrint(.{");
            if (statement->value.first_argument != SIZE_MAX) {
                put(out, " "); arguments(out, statement->value.first_argument); put(out, " ");
            }
            put(out, "});\n");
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

/* ---------------------------------------------------------------- which variables live code reads */

static void mark_reads(const MdProgram *program, size_t index, bool *read) {
    const MdExpr *expr = &program->expressions[index];
    switch (expr->kind) {
    case MD_VARIABLE: read[expr->value.variable] = true; break;
    case MD_INTEGER: case MD_BOOLEAN: case MD_STRING: case MD_FLOAT_LITERAL: break;
    case MD_BIND:
        mark_reads(program, expr->value.binding.initializer, read);
        mark_reads(program, expr->value.binding.body, read);
        break;
    case MD_CALL:
        for (size_t a = expr->value.call.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            mark_reads(program, program->arguments[a].expression, read);
        }
        break;
    case MD_NEGATE: case MD_NOT: case MD_LENGTH: case MD_TO_FLOAT: case MD_TO_TEXT: case MD_ABS:
    case MD_ROUND_INT:
        mark_reads(program, expr->value.operands.left, read);
        break;
    default:
        mark_reads(program, expr->value.operands.left, read);
        mark_reads(program, expr->value.operands.right, read);
        break;
    }
}

static void mark_block(const MdProgram *program, MdBlock body, bool *read) {
    for (size_t i = body.first; i < body.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN: mark_reads(program, statement->value.assignment.expression, read); break;
        case MD_PRINT:
            for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
                mark_reads(program, program->arguments[a].expression, read);
            }
            break;
        case MD_IF: case MD_WHILE:
            mark_reads(program, statement->value.branch.condition, read);
            mark_block(program, statement->value.branch.body, read);
            mark_block(program, statement->value.branch.alternate, read);
            break;
        case MD_RANGE:
            read[statement->value.range.variable] = true; /* the loop condition reads it */
            mark_reads(program, statement->value.range.start, read);
            mark_reads(program, statement->value.range.stop, read);
            mark_reads(program, statement->value.range.step, read);
            mark_block(program, statement->value.range.body, read);
            break;
        case MD_RETURN: mark_reads(program, statement->value.expression, read); break;
        default: break;
        }
        if (statement_ends(program, statement)) break;
    }
}

/* Whether Zig can compute a constant while compiling: literals, other such constants and plain operators. */
static bool computable(const MdProgram *program, size_t index, const bool *comptime) {
    const MdExpr *expr = &program->expressions[index];
    switch (expr->kind) {
    case MD_INTEGER: case MD_BOOLEAN: case MD_STRING: case MD_FLOAT_LITERAL: return true;
    case MD_VARIABLE: return comptime[expr->value.variable];
    case MD_NEGATE: case MD_NOT: case MD_TO_FLOAT:
        return computable(program, expr->value.operands.left, comptime);
    case MD_ADD: case MD_SUBTRACT: case MD_MULTIPLY: case MD_AND: case MD_OR:
    case MD_LESS: case MD_LESS_EQUAL: case MD_GREATER: case MD_GREATER_EQUAL:
        return computable(program, expr->value.operands.left, comptime) &&
            computable(program, expr->value.operands.right, comptime);
    case MD_EQUAL: case MD_NOT_EQUAL:
        return program->expressions[expr->value.operands.left].type != MD_TEXT &&
            computable(program, expr->value.operands.left, comptime) &&
            computable(program, expr->value.operands.right, comptime);
    default: return false;
    }
}

/* ---------------------------------------------------------------- runtime */

static bool fails(const Usage *use) {
    return use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
}

static bool allocates(const Usage *use) {
    if (use->any[MD_UTF8_CHAR]) return true;
    return use->any[MD_CONCAT] || use->any[MD_REPEAT] || use->text_of[MD_INT] || use->float_text;
}

static void runtime(Emitter *out, const Usage *use) {
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "fn mdUtf8Char(code: i64) []const u8 {\n"
                 "    if (code <= 0 or code > 0x10ffff or (code >= 0xd800 and code <= 0xdfff)) return \"\";\n"
                 "    var bytes: [4]u8 = undefined;\n"
                 "    const size = std.unicode.utf8Encode(@intCast(code), &bytes) catch unreachable;\n"
                 "    return mdCopy(bytes[0..size]);\n"
                 "}\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "fn mdUtf8Byte(text: []const u8, offset: i64) i64 {\n"
                 "    if (offset < 0 or @as(u64, @intCast(offset)) >= text.len) return -1;\n"
                 "    return text[@intCast(offset)];\n"
                 "}\n"
                 "\n");
    }
    bool formats = use->float_text || use->text_of[MD_INT] || use->any[MD_ROUND_TO] || use->printed[MD_INT];
    put(out, "// The C library (Zig brings one for every target) writes output and formats numbers like C and Python.\n"
             "extern \"c\" fn write(fd: c_int, bytes: [*]const u8, count: usize) isize;\n");
    if (fails(use) || allocates(use)) put(out, "extern \"c\" fn exit(code: c_int) noreturn;\n");
    if (formats) {
        put(out, "extern \"c\" fn snprintf(buffer: [*]u8, size: usize, format: [*:0]const u8, ...) c_int;\n");
    }
    if (use->float_text || use->any[MD_ROUND_TO]) put(out, "extern \"c\" fn strtod(text: [*:0]const u8, end: ?*[*:0]u8) f64;\n");
    if (use->any[MD_ROUND_INT]) put(out, "extern \"c\" fn nearbyint(value: f64) f64;\n");
    put(out, "\n"
             "var md_output: [4096]u8 = undefined;\n"
             "var md_output_length: usize = 0;\n\n"
             "fn mdWriteAll(fd: c_int, bytes: []const u8) void {\n"
             "    var rest = bytes;\n"
             "    while (rest.len > 0) {\n"
             "        const written = write(fd, rest.ptr, rest.len);\n"
             "        if (written <= 0) return;\n"
             "        rest = rest[@intCast(written)..];\n"
             "    }\n"
             "}\n\n"
             "fn mdFlush() void {\n"
             "    mdWriteAll(1, md_output[0..md_output_length]);\n"
             "    md_output_length = 0;\n"
             "}\n\n"
             "fn mdWrite(bytes: []const u8) void {\n"
             "    if (md_output_length + bytes.len > md_output.len) mdFlush();\n"
             "    if (bytes.len > md_output.len) return mdWriteAll(1, bytes);\n"
             "    @memcpy(md_output[md_output_length..][0..bytes.len], bytes);\n"
             "    md_output_length += bytes.len;\n"
             "}\n\n");
    if (fails(use) || allocates(use)) {
        put(out, "fn mdFailure(message: []const u8) noreturn {\n"
                 "    mdFlush();\n"
                 "    mdWriteAll(2, \"error: \");\n"
                 "    mdWriteAll(2, message);\n"
                 "    mdWriteAll(2, \"\\n\");\n"
                 "    exit(1);\n"
                 "}\n\n");
    }
    if (allocates(use)) {
        put(out, "/// Text lives until the program exits, as in the other languages' garbage-collected strings.\n"
                 "fn mdCopy(bytes: []const u8) []const u8 {\n"
                 "    const copy = std.heap.c_allocator.alloc(u8, bytes.len) catch mdFailure(\"out of memory\");\n"
                 "    @memcpy(copy, bytes);\n"
                 "    return copy;\n"
                 "}\n\n");
    }
    if (use->print) {
        put(out, "fn mdPrint(values: anytype) void {\n"
                 "    inline for (values, 0..) |value, position| {\n"
                 "        if (position > 0) mdWrite(\" \");\n"
                 "        const T = @TypeOf(value);\n"
                 "        if (T == bool) {\n"
                 "            mdWrite(mdBoolText(value));\n");
        if (use->printed[MD_FLOAT]) {
            put(out, "        } else if (T == f64 or T == comptime_float) {\n"
                     "            mdWrite(mdFloatText(value));\n");
        }
        if (use->printed[MD_INT]) {
            put(out, "        } else if (T == i64 or T == comptime_int) {\n"
                     "            var digits: [24]u8 = undefined;\n"
                     "            const count = snprintf(&digits, digits.len, \"%lld\", @as(c_longlong, value));\n"
                     "            mdWrite(digits[0..@intCast(count)]);\n");
        }
        put(out, "        } else {\n"
                 "            mdWrite(value);\n"
                 "        }\n"
                 "    }\n"
                 "    mdWrite(\"\\n\");\n"
                 "}\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) {
        put(out, "fn mdBoolText(value: bool) []const u8 {\n    return if (value) \"True\" else \"False\";\n}\n\n");
    }
    if (use->text_of[MD_INT]) {
        put(out, "fn mdIntText(value: i64) []const u8 {\n"
                 "    var digits: [24]u8 = undefined;\n"
                 "    const count = snprintf(&digits, digits.len, \"%lld\", @as(c_longlong, value));\n"
                 "    return mdCopy(digits[0..@intCast(count)]);\n"
                 "}\n\n");
    }
    if (use->float_text) {
        put(out, "/// Moves the last digit of a \"%.*e\" string by `step` (+1 or -1), carrying; false if that leaves the form.\n"
                 "fn mdNudgeDigit(buf: *[40]u8, step: i16) bool {\n"
                 "    const text = std.mem.sliceTo(buf, 0);\n"
                 "    var p: isize = @as(isize, @intCast(std.mem.indexOfScalar(u8, text, 'e').?)) - 1;\n"
                 "    while (true) {\n"
                 "        if (p < 0) return false;\n"
                 "        if (buf[@intCast(p)] == '.') p -= 1;\n"
                 "        if (p < 0) return false;\n"
                 "        const i: usize = @intCast(p);\n"
                 "        const digit: i16 = @as(i16, buf[i] - '0') + step;\n"
                 "        if (digit >= 0 and digit <= 9) {\n"
                 "            buf[i] = @intCast('0' + digit);\n"
                 "            break;\n"
                 "        }\n"
                 "        buf[i] = if (step > 0) '0' else '9';\n"
                 "        p -= 1;\n"
                 "    }\n"
                 "    return buf[0] != '0';\n"
                 "}\n\n"
                 "/// Python's repr: the shortest decimal that reads back as the same double. Next to a power of two the\n"
                 "/// correctly rounded digits can miss while their neighbour one unit away reads back.\n"
                 "fn mdFloatText(value: f64) []const u8 {\n"
                 "    if (std.math.isNan(value)) return \"nan\";\n"
                 "    if (std.math.isInf(value)) return if (value > 0) \"inf\" else \"-inf\";\n"
                 "    if (value == 0) return if (std.math.signbit(value)) \"-0.0\" else \"0.0\";\n"
                 "    const magnitude = @abs(value);\n"
                 "    var scientific: [40]u8 = undefined;\n"
                 "    var precision: c_int = 0;\n"
                 "    while (precision < 17) : (precision += 1) {\n"
                 "        _ = snprintf(&scientific, scientific.len, \"%.*e\", precision, magnitude);\n"
                 "        if (strtod(@ptrCast(&scientific), null) == magnitude) break;\n"
                 "        var up = scientific;\n"
                 "        var down = scientific;\n"
                 "        if (mdNudgeDigit(&up, 1) and strtod(@ptrCast(&up), null) == magnitude) {\n"
                 "            scientific = up;\n"
                 "            break;\n"
                 "        }\n"
                 "        if (mdNudgeDigit(&down, -1) and strtod(@ptrCast(&down), null) == magnitude) {\n"
                 "            scientific = down;\n"
                 "            break;\n"
                 "        }\n"
                 "    }\n"
                 "    const text = std.mem.sliceTo(&scientific, 0);\n"
                 "    const e = std.mem.indexOfScalar(u8, text, 'e').?;\n"
                 "    var digits: [24]u8 = undefined;\n"
                 "    var count: usize = 0;\n"
                 "    for (text[0..e]) |c| {\n"
                 "        if (c != '.') {\n"
                 "            digits[count] = c;\n"
                 "            count += 1;\n"
                 "        }\n"
                 "    }\n"
                 "    while (count > 1 and digits[count - 1] == '0') count -= 1;\n"
                 "    const exponent = std.fmt.parseInt(i32, text[e + 1 ..], 10) catch unreachable;\n"
                 "    const length: i32 = @intCast(count);\n"
                 "    var result: [64]u8 = undefined;\n"
                 "    var size: usize = 0;\n"
                 "    if (value < 0) {\n"
                 "        result[0] = '-';\n"
                 "        size = 1;\n"
                 "    }\n"
                 "    if (exponent < -4 or exponent >= 16) {\n"
                 "        result[size] = digits[0];\n"
                 "        size += 1;\n"
                 "        if (count > 1) {\n"
                 "            result[size] = '.';\n"
                 "            @memcpy(result[size + 1 ..][0 .. count - 1], digits[1..count]);\n"
                 "            size += count;\n"
                 "        }\n"
                 "        const sign: c_int = if (exponent < 0) '-' else '+';\n"
                 "        const written = snprintf(result[size..].ptr, result.len - size, \"e%c%02d\", sign, @as(c_int, @intCast(@abs(exponent))));\n"
                 "        size += @intCast(written);\n"
                 "    } else if (exponent < 0) {\n"
                 "        const zeros: usize = @intCast(-exponent - 1);\n"
                 "        @memcpy(result[size..][0..2], \"0.\");\n"
                 "        @memset(result[size + 2 ..][0..zeros], '0');\n"
                 "        size += 2 + zeros;\n"
                 "        @memcpy(result[size..][0..count], digits[0..count]);\n"
                 "        size += count;\n"
                 "    } else if (length <= exponent + 1) {\n"
                 "        const zeros: usize = @intCast(exponent + 1 - length);\n"
                 "        @memcpy(result[size..][0..count], digits[0..count]);\n"
                 "        @memset(result[size + count ..][0..zeros], '0');\n"
                 "        size += count + zeros;\n"
                 "        @memcpy(result[size..][0..2], \".0\");\n"
                 "        size += 2;\n"
                 "    } else {\n"
                 "        const whole: usize = @intCast(exponent + 1);\n"
                 "        @memcpy(result[size..][0..whole], digits[0..whole]);\n"
                 "        result[size + whole] = '.';\n"
                 "        @memcpy(result[size + whole + 1 ..][0 .. count - whole], digits[whole..count]);\n"
                 "        size += count + 1;\n"
                 "    }\n"
                 "    return mdCopy(result[0..size]);\n"
                 "}\n\n");
    }
    if (use->any[MD_CONCAT]) {
        put(out, "fn mdConcat(left: []const u8, right: []const u8) []const u8 {\n"
                 "    const joined = std.heap.c_allocator.alloc(u8, left.len + right.len) catch mdFailure(\"out of memory\");\n"
                 "    @memcpy(joined[0..left.len], left);\n"
                 "    @memcpy(joined[left.len..], right);\n"
                 "    return joined;\n"
                 "}\n\n");
    }
    if (use->any[MD_LENGTH]) {
        put(out, "/// len(): code points, so count every byte that does not continue a UTF-8 sequence.\n"
                 "fn mdLength(text: []const u8) i64 {\n"
                 "    var count: i64 = 0;\n"
                 "    for (text) |byte| {\n"
                 "        if (byte & 0xC0 != 0x80) count += 1;\n"
                 "    }\n"
                 "    return count;\n"
                 "}\n\n");
    }
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "fn mdFloorDivide(a: i64, b: i64) i64 {\n"
                 "    if (b == 0) mdFailure(\"integer division by zero\");\n"
                 "    if (b == -1) return 0 -% a;\n"
                 "    const q = @divTrunc(a, b);\n"
                 "    return if (@rem(a, b) != 0 and (a < 0) != (b < 0)) q - 1 else q;\n"
                 "}\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "fn mdModulo(a: i64, b: i64) i64 {\n"
                 "    if (b == 0) mdFailure(\"integer modulo by zero\");\n"
                 "    if (b == -1) return 0;\n"
                 "    const r = @rem(a, b);\n"
                 "    return if (r != 0 and (r < 0) != (b < 0)) r + b else r;\n"
                 "}\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "fn mdFloatDivide(a: f64, b: f64) f64 {\n"
                 "    if (b == 0) mdFailure(\"float division by zero\");\n"
                 "    return a / b;\n"
                 "}\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "fn mdFloatFloor(a: f64, b: f64) f64 {\n"
                 "    if (b == 0) mdFailure(\"float floor division by zero\");\n"
                 "    const r = @rem(a, b);\n"
                 "    var q = (a - r) / b;\n"
                 "    if (r != 0 and (r < 0) != (b < 0)) q -= 1;\n"
                 "    if (q == 0) return std.math.copysign(@as(f64, 0.0), a / b);\n"
                 "    const floor = @floor(q);\n"
                 "    return if (q - floor > 0.5) floor + 1 else floor;\n"
                 "}\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "fn mdFloatModulo(a: f64, b: f64) f64 {\n"
                 "    if (b == 0) mdFailure(\"float modulo by zero\");\n"
                 "    const r = @rem(a, b);\n"
                 "    if (r == 0) return std.math.copysign(@as(f64, 0.0), b);\n"
                 "    return if ((r < 0) != (b < 0)) r + b else r;\n"
                 "}\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "fn mdPower(base: i64, exponent: i64) i64 {\n"
                 "    if (exponent < 0) mdFailure(\"negative exponent for an int power\");\n"
                 "    var result: i64 = 1;\n"
                 "    var factor = base;\n"
                 "    var remaining = exponent;\n"
                 "    while (remaining > 0) {\n"
                 "        if (remaining & 1 != 0) result *%= factor;\n"
                 "        remaining >>= 1;\n"
                 "        if (remaining != 0) factor *%= factor;\n"
                 "    }\n"
                 "    return result;\n"
                 "}\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "fn mdRepeat(text: []const u8, count: i64) []const u8 {\n"
                 "    if (count <= 0) return \"\";\n"
                 "    const times: usize = @intCast(count);\n"
                 "    const repeated = std.heap.c_allocator.alloc(u8, text.len * times) catch mdFailure(\"out of memory\");\n"
                 "    for (0..times) |i| @memcpy(repeated[i * text.len ..][0..text.len], text);\n"
                 "    return repeated;\n"
                 "}\n\n");
    }
    if (use->on_int[MD_ABS]) put(out, "fn mdAbs(value: i64) i64 {\n    return if (value < 0) 0 -% value else value;\n}\n\n");
    if (use->on_int[MD_MIN]) put(out, "fn mdMinInt(a: i64, b: i64) i64 {\n    return if (b < a) b else a;\n}\n\n");
    if (use->on_float[MD_MIN]) put(out, "fn mdMinFloat(a: f64, b: f64) f64 {\n    return if (b < a) b else a;\n}\n\n");
    if (use->on_int[MD_MAX]) put(out, "fn mdMaxInt(a: i64, b: i64) i64 {\n    return if (b > a) b else a;\n}\n\n");
    if (use->on_float[MD_MAX]) put(out, "fn mdMaxFloat(a: f64, b: f64) f64 {\n    return if (b > a) b else a;\n}\n\n");
    if (use->any[MD_ROUND_INT]) {
        put(out, "/// round(): ties go to the even neighbour, as in Python.\n"
                 "fn mdRoundInt(value: f64) i64 {\n"
                 "    const rounded = nearbyint(value);\n"
                 "    if (!(rounded >= -9223372036854775808.0 and rounded < 9223372036854775808.0)) {\n"
                 "        mdFailure(\"cannot convert float to int\");\n"
                 "    }\n"
                 "    return @intFromFloat(rounded);\n"
                 "}\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "/// Rounds the exact binary value to decimal places, ties to even (C's printf), as Python does.\n"
                 "fn mdRoundTo(value: f64, digits: i64) f64 {\n"
                 "    if (digits < 0 or digits > 100) mdFailure(\"round precision must be between 0 and 100\");\n"
                 "    if (std.math.isNan(value) or std.math.isInf(value)) return value;\n"
                 "    var text: [512]u8 = undefined;\n"
                 "    _ = snprintf(&text, text.len, \"%.*f\", @as(c_int, @intCast(digits)), value);\n"
                 "    return strtod(@ptrCast(&text), null);\n"
                 "}\n\n");
    }
    if (use->range) {
        put(out, "fn mdRangeStep(step: i64) i64 {\n"
                 "    if (step == 0) mdFailure(\"range() step must not be zero\");\n"
                 "    return step;\n"
                 "}\n\n"
                 "/// The next value of a range, or its stop when the step would pass the largest int.\n"
                 "fn mdNextRange(position: i64, step: i64, stop: i64) i64 {\n"
                 "    if (step > 0 and position > std.math.maxInt(i64) - step) return stop;\n"
                 "    if (step < 0 and position < std.math.minInt(i64) - step) return stop;\n"
                 "    return position + step;\n"
                 "}\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    size_t count = program->variable_count ? program->variable_count : 1;
    bool *read = calloc(count, sizeof(bool));
    bool *comptime = calloc(count, sizeof(bool));
    if (!read || !comptime) {
        free(read);
        free(comptime);
        return false;
    }
    ZigEmitter zig = {{write, output, program, true, false}, read, comptime};
    Emitter *out = &zig.base;
    Usage use = program_usage(program);
    mark_block(program, program->main, read);
    for (size_t i = 0; i < program->function_count; ++i) mark_block(program, program->functions[i].body, read);

    put(out, "// Generated by Markdown Code.\n// Build: zig run <file>.zig -lc\nconst std = @import(\"std\");\n\n");
    runtime(out, &use);

    /* Constants Zig can compute while compiling are `const`; the rest are set when main starts. */
    bool runtime_constants = false;
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        size_t target = statement->value.assignment.variable;
        comptime[target] = computable(program, statement->value.assignment.expression, comptime);
        const char *type = type_name(program->variables[target].type);
        put(out, comptime[target] ? "const " : "var "); variable(out, target); put(out, ": "); put(out, type);
        if (comptime[target]) {
            put(out, " = "); value(out, statement->value.assignment.expression); put(out, ";\n");
        } else {
            put(out, " = undefined;\n");
            runtime_constants = true;
        }
    }
    if (program->constants.first != program->constants.past) put(out, "\n");

    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(out, "fn "); function_name(out, function); put(out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (j) put(out, ", ");
            if (block_assigns(program, function->body, parameter)) numbered_name(out, "md_arg_", parameter);
            else variable(out, parameter);
            put(out, ": "); put(out, type_name(program->variables[parameter].type));
        }
        put(out, ") "); put(out, type_name(function->type)); put(out, " {\n");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (block_assigns(program, function->body, parameter)) {
                /* Parameters are read-only in Zig, and a local may not shadow them. */
                put(out, "    var "); variable(out, parameter); put(out, ": ");
                put(out, type_name(program->variables[parameter].type)); put(out, " = ");
                numbered_name(out, "md_arg_", parameter); put(out, ";\n");
            } else if (!read[parameter]) {
                put(out, "    _ = "); variable(out, parameter); put(out, ";\n");
            }
        }
        block(out, function->body, 1);
        put(out, "}\n\n");
    }

    put(out, "pub fn main() void {\n");
    if (runtime_constants) {
        for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
            const MdStatement *statement = &program->statements[i];
            size_t target = statement->value.assignment.variable;
            if (comptime[target]) continue;
            put(out, "    "); variable(out, target); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, ";\n");
        }
    }
    block(out, program->main, 1);
    if (!block_ends(program, program->main)) put(out, "    mdFlush();\n");
    put(out, "}\n");
    bool ok = out->ok;
    free(read);
    free(comptime);
    return ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "zig", ".zig", emit, true, false};
    return &generator;
}
