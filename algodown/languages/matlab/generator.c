#include "../../core/pack.h"

/* MATLAB and GNU Octave: one function file named after the project, whose first function is the program.
 * Ints are int64 (exact, saturating at the ends), floats doubles, text char rows, bools logicals. Constants
 * are globals, set first, which every function that reads them declares. */

typedef struct {
    Emitter base;
    bool *read; /* scratch: the variables one function reads */
} MatlabEmitter;

static void expression(Emitter *out, size_t index);
#define MD_SOURCE_COMMENT "%"
#include "../../core/scalar_source.h"

static void block(Emitter *out, MdBlock body, unsigned depth);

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

static void call1(Emitter *out, const char *name, size_t operand) {
    put(out, name); put(out, "("); value(out, operand); put(out, ")");
}

static void integer(Emitter *out, int64_t value) {
    if (value == INT64_MIN) put(out, "intmin('int64')");
    else if (value > -9007199254740992LL && value < 9007199254740992LL) putf(out, "int64(%" PRId64 ")", value);
    else if (value < 0) putf(out, "-0x%016" PRIX64 "s64", (uint64_t)-value); /* a double would round it */
    else putf(out, "0x%016" PRIX64 "s64", (uint64_t)value);
}

/* A char row: quotes double, and control characters are joined in with char(). */
static void string(Emitter *out, const char *text) {
    bool controls = false;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) controls |= *p < 32 || *p == 127;
    if (!controls) {
        put(out, "'");
        for (const char *p = text; *p; ++p) put(out, *p == '\'' ? "''" : (char[]){*p, '\0'});
        put(out, "'");
        return;
    }
    put(out, "[");
    bool open = false, first = true;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        bool control = *p < 32 || *p == 127;
        if (control) {
            if (open) put(out, "'");
            open = false;
            putf(out, "%schar(%u)", first ? "" : ", ", (unsigned)*p);
        } else {
            if (!open) put(out, first ? "'" : ", '");
            open = true;
            put(out, *p == '\'' ? "''" : (char[]){(char)*p, '\0'});
        }
        first = false;
    }
    if (open) put(out, "'");
    put(out, "]");
}

static const char *operator_token(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: return " + ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: return " * ";
    case MD_EQUAL: return " == ";
    case MD_NOT_EQUAL: return " ~= ";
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

static void expression(Emitter *out, size_t index) {
    const MdProgram *program = out->program;
    const MdExpr *expr = &program->expressions[index];
    bool paren = wrap(out);
    switch (expr->kind) {
    case MD_INTEGER: integer(out, expr->value.integer); break;
    case MD_FLOAT_LITERAL: float_literal(out, expr->value.floating); break;
    case MD_BOOLEAN: put(out, expr->value.boolean ? "true" : "false"); break;
    case MD_STRING: string(out, expr->value.text); break;
    case MD_VARIABLE: variable(out, expr->value.variable); break;
    case MD_BIND:
        /* An anonymous function takes the bound value once, then evaluates the comparison that reads it. */
        put(out, "feval(@("); variable(out, expr->value.binding.variable); put(out, ") ");
        value(out, expr->value.binding.body); put(out, ", ");
        value(out, expr->value.binding.initializer); put(out, ")");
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
        } else call1(out, from == MD_INT ? "md_int_text" : from == MD_BOOL ? "md_bool_text" : "md_float_text",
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
    case MD_TO_FLOAT: call1(out, "double", expr->value.operands.left); break;
    case MD_ABS: call1(out, "abs", expr->value.operands.left); break;
    case MD_ROUND_INT: call1(out, "md_round_int", expr->value.operands.left); break;
    case MD_NOT:
        put(out, paren ? "(~" : "~"); expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    case MD_NEGATE: {
        const MdExpr *operand = &program->expressions[expr->value.operands.left];
        if (operand->kind == MD_INTEGER && operand->value.integer != INT64_MIN) {
            integer(out, -operand->value.integer);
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
        if (expr->kind == MD_CONCAT) {
            put(out, "["); value(out, left); put(out, ", "); value(out, right); put(out, "]");
            break;
        }
        if ((expr->kind == MD_EQUAL || expr->kind == MD_NOT_EQUAL) && program->expressions[left].type == MD_TEXT) {
            put(out, expr->kind == MD_EQUAL ? "strcmp(" : "~strcmp(");
            value(out, left); put(out, ", "); value(out, right); put(out, ")");
            break;
        }
        const char *op = operator_token(expr->kind);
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
    put(out, "if "); value(out, statement->value.branch.condition); put(out, "\n");
    block(out, statement->value.branch.body, depth + 1);
    MdBlock alternate = statement->value.branch.alternate;
    const MdStatement *next = else_if(out->program, alternate);
    if (next) {
        indent_by(out, depth, "    ");
        source_ref(out, out->program, next->line);
        indent_by(out, depth, "    ");
        put(out, "else");
        if_chain(out, next, depth);
        return;
    }
    if (!empty_block(alternate)) {
        indent_by(out, depth, "    "); put(out, "else\n");
        block(out, alternate, depth + 1);
    }
    indent_by(out, depth, "    "); put(out, "end\n");
}

static void limit(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.literal_stop) value(out, statement->value.range.stop);
    else putf(out, "md_stop_%zu", index);
}

static void step_value(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.known_step) value(out, statement->value.range.step);
    else putf(out, "md_step_%zu", index);
}

/* A while loop: int64 saturates rather than wrapping, so stepping past the last int stops the loop. When the
 * body continues or assigns the loop variable, a separate cursor advances first, so `continue` keeps the step. */
static void range_loop(Emitter *out, const MdStatement *statement, size_t index, unsigned depth) {
    const MdProgram *program = out->program;
    RangeShape shape = range_shape(program, statement);
    bool cursor = shape.own_cursor || loop_continues(program, statement->value.range.body);
    size_t target = statement->value.range.variable;
    if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
    put(out, " = "); value(out, statement->value.range.start); put(out, ";\n");
    if (!shape.literal_stop) {
        indent_by(out, depth, "    ");
        putf(out, "md_stop_%zu = ", index); value(out, statement->value.range.stop); put(out, ";\n");
    }
    if (!shape.known_step) {
        indent_by(out, depth, "    ");
        putf(out, "md_step_%zu = md_range_step(", index); value(out, statement->value.range.step); put(out, ");\n");
    }
    indent_by(out, depth, "    ");
    put(out, "while ");
    if (shape.known_step) {
        if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
        put(out, shape.ascending ? " < " : " > "); limit(out, statement, shape, index);
    } else {
        for (int pass = 0; pass < 2; ++pass) {
            putf(out, pass ? " || (md_step_%zu < 0 && " : "(md_step_%zu > 0 && ", index);
            if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
            put(out, pass ? " > " : " < "); limit(out, statement, shape, index); put(out, ")");
        }
    }
    put(out, "\n");
    if (cursor) {
        indent_by(out, depth + 1, "    ");
        variable(out, target); putf(out, " = md_cursor_%zu;\n", index);
        indent_by(out, depth + 1, "    ");
        putf(out, "md_cursor_%zu = md_cursor_%zu + ", index, index);
        step_value(out, statement, shape, index); put(out, ";\n");
    }
    block(out, statement->value.range.body, depth + 1);
    if (!cursor && !block_ends(program, statement->value.range.body)) {
        indent_by(out, depth + 1, "    ");
        variable(out, target); put(out, " = "); variable(out, target); put(out, " + ");
        step_value(out, statement, shape, index); put(out, ";\n");
    }
    indent_by(out, depth, "    "); put(out, "end\n");
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent_by(out, depth, "    ");
        source_ref(out, program, statement->line);
        indent_by(out, depth, "    ");
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN:
            variable(out, statement->value.assignment.variable); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, ";\n");
            break;
        case MD_PRINT:
            put(out, "md_print("); arguments(out, statement->value.first_argument); put(out, ");\n");
            break;
        case MD_IF:
            if_chain(out, statement, depth);
            break;
        case MD_WHILE:
            put(out, "while "); value(out, statement->value.branch.condition); put(out, "\n");
            block(out, statement->value.branch.body, depth + 1);
            indent_by(out, depth, "    "); put(out, "end\n");
            break;
        case MD_RANGE:
            range_loop(out, statement, i, depth);
            break;
        case MD_RETURN:
            put(out, "md_result = "); value(out, statement->value.expression); put(out, ";\n");
            if (depth > 1 || statement->next != body.past) {
                indent_by(out, depth, "    "); put(out, "return;\n");
            }
            break;
        case MD_BREAK: put(out, "break;\n"); break;
        case MD_CONTINUE: put(out, "continue;\n"); break;
        case MD_PASS: put(out, "% no operation\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        }
        if (statement_ends(program, statement)) break;
    }
}

/* ---------------------------------------------------------------- which constants a function reads */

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
            mark_reads(program, statement->value.range.start, read);
            mark_reads(program, statement->value.range.stop, read);
            mark_reads(program, statement->value.range.step, read);
            mark_block(program, statement->value.range.body, read);
            break;
        case MD_RETURN: mark_reads(program, statement->value.expression, read); break;
        default: break;
        }
    }
}

/* `global md_var_A md_var_B` for the constants a function reads. */
static void declare_globals(Emitter *out, MdBlock body, bool every) {
    const MdProgram *program = out->program;
    bool *read = ((MatlabEmitter *)out)->read;
    memset(read, 0, program->variable_count * sizeof(bool));
    mark_block(program, body, read);
    bool first = true;
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        size_t target = program->statements[i].value.assignment.variable;
        if (!every && !read[target]) continue;
        put(out, first ? "    global " : " ");
        variable(out, target);
        first = false;
    }
    if (!first) put(out, "\n");
}

/* ---------------------------------------------------------------- runtime */

static bool fails(const Usage *use) {
    return use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
}

static void runtime(Emitter *out, const Usage *use) {
    if (use->any[MD_FAILURE]) {
        put(out, "function text = md_abort(message)\n"
                 "  md_failure(message);\n"
                 "  text = '';\n"
                 "end\n"
                 "\n");
    }
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "function text = md_utf8_char(code)\n"
                 "  if code <= 0 || code > 1114111 || (code >= 55296 && code <= 57343)\n"
                 "    text = '';\n"
                 "    return;\n"
                 "  end\n"
                 "  if code < 128\n"
                 "    bytes = code;\n"
                 "  elseif code < 2048\n"
                 "    bytes = [192 + bitshift(code, -6), 128 + bitand(code, int64(63))];\n"
                 "  elseif code < 65536\n"
                 "    bytes = [224 + bitshift(code, -12), 128 + bitand(bitshift(code, -6), int64(63)), 128 + bitand(code, int64(63))];\n"
                 "  else\n"
                 "    bytes = [240 + bitshift(code, -18), 128 + bitand(bitshift(code, -12), int64(63)), 128 + bitand(bitshift(code, -6), int64(63)), 128 + bitand(code, int64(63))];\n"
                 "  end\n"
                 "  text = native2unicode(uint8(bytes), 'UTF-8');\n"
                 "end\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "function byte = md_utf8_byte(text, offset)\n"
                 "  bytes = unicode2native(text, 'UTF-8');\n"
                 "  byte = int64(-1);\n"
                 "  if offset >= 0 && offset < numel(bytes)\n"
                 "    byte = int64(bytes(double(offset) + 1));\n"
                 "  end\n"
                 "end\n"
                 "\n");
    }
    if (use->print) {
        put(out, "function md_print(varargin)\n"
                 "    parts = cellfun(@md_text, varargin, 'UniformOutput', false);\n"
                 "    fprintf('%s\\n', strjoin(parts, ' '));\n"
                 "end\n\n"
                 "function text = md_text(value)\n"
                 "    if ischar(value)\n"
                 "        text = value;\n"
                 "    elseif islogical(value)\n"
                 "        text = md_bool_text(value);\n"
                 "    elseif isinteger(value)\n"
                 "        text = md_int_text(value);\n");
        if (use->printed[MD_FLOAT]) put(out, "    else\n        text = md_float_text(value);\n");
        put(out, "    end\nend\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) {
        put(out, "function text = md_bool_text(value)\n"
                 "    if value\n        text = 'True';\n    else\n        text = 'False';\n    end\nend\n\n");
    }
    if (use->print || use->text_of[MD_INT]) {
        put(out, "function text = md_int_text(value)\n    text = sprintf('%d', value);\nend\n\n");
    }
    if (use->float_text) {
        put(out, "% The '%.*e' text one unit away in its last digit, carrying through the digits; '' if the carry\n"
                 "% leaves the form (out of the first digit, or a leading zero).\n"
                 "function moved = md_nudge_digit(text, step)\n"
                 "    k = find(text == 'e', 1);\n"
                 "    digits = text(1:k - 1);\n"
                 "    digits = digits(digits ~= '.');\n"
                 "    i = numel(digits);\n"
                 "    while i >= 1\n"
                 "        c = digits(i) - '0' + step;\n"
                 "        if c >= 0 && c <= 9\n"
                 "            digits(i) = char('0' + c);\n"
                 "            break;\n"
                 "        end\n"
                 "        if step > 0\n            digits(i) = '0';\n        else\n            digits(i) = '9';\n        end\n"
                 "        i = i - 1;\n"
                 "    end\n"
                 "    moved = '';\n"
                 "    if i < 1 || digits(1) == '0'\n        return;\n    end\n"
                 "    if numel(digits) > 1\n"
                 "        moved = [digits(1), '.', digits(2:end), text(k:end)];\n"
                 "    else\n"
                 "        moved = [digits, text(k:end)];\n"
                 "    end\n"
                 "end\n\n"
                 "% Python's repr: the shortest decimal that reads back as the same double. Next to a power of two the\n"
                 "% correctly rounded digits can miss while their neighbour one unit away reads back.\n"
                 "function text = md_float_text(value)\n"
                 "    if isnan(value)\n"
                 "        text = 'nan';\n"
                 "        return;\n"
                 "    elseif isinf(value)\n"
                 "        text = 'inf';\n"
                 "        if value < 0\n            text = '-inf';\n        end\n"
                 "        return;\n"
                 "    elseif value == 0\n"
                 "        text = '0.0';\n"
                 "        if 1 / value < 0\n            text = '-0.0';\n        end\n"
                 "        return;\n"
                 "    end\n"
                 "    magnitude = abs(value);\n"
                 "    for precision = 0:16\n"
                 "        scientific = sprintf('%.*e', precision, magnitude);\n"
                 "        if str2double(scientific) == magnitude\n"
                 "            break;\n"
                 "        end\n"
                 "        up = md_nudge_digit(scientific, 1);\n"
                 "        if ~isempty(up) && str2double(up) == magnitude\n"
                 "            scientific = up;\n"
                 "            break;\n"
                 "        end\n"
                 "        down = md_nudge_digit(scientific, -1);\n"
                 "        if ~isempty(down) && str2double(down) == magnitude\n"
                 "            scientific = down;\n"
                 "            break;\n"
                 "        end\n"
                 "    end\n"
                 "    parts = strsplit(scientific, 'e');\n"
                 "    digits = regexprep(strrep(parts{1}, '.', ''), '0+$', '');\n"
                 "    if isempty(digits)\n        digits = '0';\n    end\n"
                 "    exponent = str2double(parts{2});\n"
                 "    count = numel(digits);\n"
                 "    if exponent < -4 || exponent >= 16\n"
                 "        mantissa = digits;\n"
                 "        if count > 1\n            mantissa = [digits(1), '.', digits(2:end)];\n        end\n"
                 "        sign = '+';\n"
                 "        if exponent < 0\n            sign = '-';\n        end\n"
                 "        text = sprintf('%se%s%02d', mantissa, sign, abs(exponent));\n"
                 "    elseif exponent < 0\n"
                 "        text = ['0.', repmat('0', 1, -exponent - 1), digits];\n"
                 "    elseif count <= exponent + 1\n"
                 "        text = [digits, repmat('0', 1, exponent + 1 - count), '.0'];\n"
                 "    else\n"
                 "        text = [digits(1:exponent + 1), '.', digits(exponent + 2:end)];\n"
                 "    end\n"
                 "    if value < 0\n        text = ['-', text];\n    end\n"
                 "end\n\n");
    }
    if (fails(use)) {
        put(out, "function md_failure(message)\n"
                 "    if exist('OCTAVE_VERSION', 'builtin')\n        fflush(stdout);\n    end\n"
                 "    fprintf(2, 'error: %s\\n', message);\n"
                 "    exit(1);\n"
                 "end\n\n");
    }
    if (use->any[MD_LENGTH]) {
        put(out, "% len(): code points. Octave keeps text as UTF-8 bytes, MATLAB as UTF-16 code units.\n"
                 "function count = md_length(text)\n"
                 "    if exist('OCTAVE_VERSION', 'builtin')\n"
                 "        count = int64(sum(bitand(double(text), 192) ~= 128));\n"
                 "    else\n"
                 "        count = int64(numel(text) - sum(text >= 56320 & text <= 57343));\n"
                 "    end\n"
                 "end\n\n");
    }
    if (use->any[MD_REPEAT]) {
        put(out, "function text = md_repeat(text, count)\n"
                 "    if count <= 0\n        text = '';\n    else\n        text = repmat(text, 1, double(count));\n    end\n"
                 "end\n\n");
    }
    if (use->on_int[MD_FLOOR_DIVIDE]) {
        put(out, "function q = md_floor_divide(a, b)\n"
                 "    if b == 0\n        md_failure('integer division by zero');\n    end\n"
                 "    q = idivide(a, b, 'floor');\n"
                 "end\n\n");
    }
    if (use->on_int[MD_MODULO]) {
        put(out, "function r = md_modulo(a, b)\n"
                 "    if b == 0\n        md_failure('integer modulo by zero');\n    end\n"
                 "    r = mod(a, b);\n"
                 "end\n\n");
    }
    if (use->any[MD_DIVIDE]) {
        put(out, "function q = md_float_divide(a, b)\n"
                 "    if b == 0\n        md_failure('float division by zero');\n    end\n"
                 "    q = a / b;\n"
                 "end\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO]) {
        put(out, "% C's fmod, exactly: take away the largest doubling of b that fits, always an exact subtraction.\n"
                 "function r = md_fmod(a, b)\n"
                 "    if isnan(a) || isnan(b) || isinf(a)\n        r = NaN;\n        return;\n    end\n"
                 "    if isinf(b)\n        r = a;\n        return;\n    end\n"
                 "    r = abs(a);\n"
                 "    m = abs(b);\n"
                 "    while r >= m\n"
                 "        k = m * 2 ^ max(0, floor(log2(r)) - floor(log2(m)) - 1);\n"
                 "        while k > r\n            k = k / 2;\n        end\n"
                 "        while k * 2 <= r\n            k = k * 2;\n        end\n"
                 "        r = r - k;\n"
                 "    end\n"
                 "    if a < 0 || (a == 0 && 1 / a < 0)\n        r = -r;\n    end\n"
                 "end\n\n"
                 "function z = md_signed_zero(x)\n"
                 "    z = 0;\n"
                 "    if x < 0 || (x == 0 && 1 / x < 0)\n        z = -0;\n    end\n"
                 "end\n\n");
    }
    if (use->on_float[MD_FLOOR_DIVIDE]) {
        put(out, "function q = md_float_floor(a, b)\n"
                 "    if b == 0\n        md_failure('float floor division by zero');\n    end\n"
                 "    r = md_fmod(a, b);\n"
                 "    q = (a - r) / b;\n"
                 "    if isnan(r)\n        q = r;\n        return;\n    end\n"
                 "    if r ~= 0 && (r < 0) ~= (b < 0)\n        q = q - 1;\n    end\n"
                 "    if q == 0\n        q = md_signed_zero(a / b);\n        return;\n    end\n"
                 "    whole = floor(q);\n"
                 "    if q - whole > 0.5\n        whole = whole + 1;\n    end\n"
                 "    q = whole;\n"
                 "end\n\n");
    }
    if (use->on_float[MD_MODULO]) {
        put(out, "function r = md_float_modulo(a, b)\n"
                 "    if b == 0\n        md_failure('float modulo by zero');\n    end\n"
                 "    r = md_fmod(a, b);\n"
                 "    if r == 0\n        r = md_signed_zero(b);\n"
                 "    elseif (r < 0) ~= (b < 0)\n        r = r + b;\n    end\n"
                 "end\n\n");
    }
    if (use->any[MD_POWER]) {
        put(out, "function result = md_power(base, exponent)\n"
                 "    if exponent < 0\n        md_failure('negative exponent for an int power');\n    end\n"
                 "    result = int64(1);\n"
                 "    while exponent > 0\n"
                 "        if mod(exponent, 2) == 1\n            result = result * base;\n        end\n"
                 "        exponent = idivide(exponent, int64(2), 'floor');\n"
                 "        if exponent > 0\n            base = base * base;\n        end\n"
                 "    end\n"
                 "end\n\n");
    }
    if (use->any[MD_MIN]) {
        put(out, "function m = md_min(a, b)\n    m = a;\n    if b < a\n        m = b;\n    end\nend\n\n");
    }
    if (use->any[MD_MAX]) {
        put(out, "function m = md_max(a, b)\n    m = a;\n    if b > a\n        m = b;\n    end\nend\n\n");
    }
    if (use->any[MD_ROUND_INT]) {
        put(out, "% round(): ties go to the even neighbour, as in Python (MATLAB's round goes away from zero).\n"
                 "function result = md_round_int(value)\n"
                 "    rounded = round(value);\n"
                 "    if abs(rounded - value) == 0.5\n        rounded = 2 * round(value / 2);\n    end\n"
                 "    if ~(rounded >= -2 ^ 63 && rounded < 2 ^ 63)\n"
                 "        md_failure('cannot convert float to int');\n"
                 "    end\n"
                 "    result = int64(rounded);\n"
                 "end\n\n");
    }
    if (use->any[MD_ROUND_TO]) {
        put(out, "% sprintf rounds the exact binary value, ties to even, as Python does.\n"
                 "function result = md_round_to(value, digits)\n"
                 "    if digits < 0 || digits > 100\n"
                 "        md_failure('round precision must be between 0 and 100');\n"
                 "    end\n"
                 "    result = value;\n"
                 "    if isfinite(value)\n"
                 "        result = str2double(sprintf('%.*f', double(digits), value));\n"
                 "    end\n"
                 "end\n\n");
    }
    if (use->range) {
        put(out, "function step = md_range_step(step)\n"
                 "    if step == 0\n        md_failure('range() step must not be zero');\n    end\n"
                 "end\n\n");
    }
}

static bool emit_program(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    bool *read = calloc(program->variable_count ? program->variable_count : 1, sizeof(bool));
    if (!read) return false;
    MatlabEmitter matlab = {{write, output, program, true, false}, read};
    Emitter *out = &matlab.base;
    source_ref(out, program, 0);
    Usage use = program_usage(program);
    putf(out, "function %s()\n", program->project);
    putf(out, "%% Generated by Markdown Code. Run with: octave --no-gui --quiet %s.m (or matlab -batch %s)\n",
         program->project, program->project);
    if (program->constants.first != program->constants.past) {
        declare_globals(out, program->constants, true);
        block(out, program->constants, 1);
    }
    block(out, program->main, 1);
    put(out, "end\n\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        source_ref(out, program, function->line);
        put(out, "function md_result = "); function_name(out, function); put(out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            if (j) put(out, ", ");
            variable(out, function->first_parameter + j);
        }
        put(out, ")\n");
        declare_globals(out, function->body, false);
        block(out, function->body, 1);
        put(out, "end\n\n");
    }
    runtime(out, &use);
    bool ok = out->ok;
    free(read);
    return ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "matlab", ".m", emit, true, false};
    return &generator;
}
