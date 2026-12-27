#include "../../core/generator.h"
#include "../../core/scalar_stop.h"
#include "../../core/backend.h"
#include "../../core/util.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "runtime_files.h"

typedef struct {
    MdWrite write;
    void *output;
    const MdProgram *program;
    bool ok;
} Emitter;

static void put(Emitter *out, const char *text) {
    if (out->ok) out->ok = out->write(out->output, text, strlen(text));
}

static void indent(Emitter *out, unsigned depth) {
    for (unsigned i = 0; i < depth; ++i) put(out, "  ");
}

static void indexed(Emitter *out, const char *prefix, size_t index) {
    char text[32];
    snprintf(text, sizeof(text), "%zu", index);
    put(out, prefix);
    put(out, text);
}

static void variable(Emitter *out, size_t index) {
    put(out, "md_var_");
    put(out, out->program->variables[index].name);
    indexed(out, "_", index);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_functions.fn_");
    put(out, function->name);
}

static void string(Emitter *out, const char *value) {
    put(out, "\"");
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
        switch (*p) {
        case '\\': put(out, "\\\\"); break;
        case '"': put(out, "\\\""); break;
        case '\n': put(out, "\\n"); break;
        case '\r': put(out, "\\r"); break;
        case '\t': put(out, "\\t"); break;
        default:
            if (*p < 32 || *p == 127) {
                char escape[5];
                snprintf(escape, sizeof(escape), "\\x%02x", (unsigned)*p);
                put(out, escape);
            } else {
                char byte[] = {(char)*p, '\0'};
                put(out, byte);
            }
        }
    }
    put(out, "\"");
}

static void expression(Emitter *out, size_t index);

static void arguments(Emitter *out, size_t first) {
    for (size_t arg = first; arg != SIZE_MAX; arg = out->program->arguments[arg].next) {
        if (arg != first) put(out, ", ");
        expression(out, out->program->arguments[arg].expression);
    }
}

static const char *operator_token(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: return " + ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: return " * ";
    case MD_CONCAT: return " .. ";
    case MD_FLOOR_DIVIDE: return " // ";
    case MD_MODULO: return " % ";
    case MD_EQUAL: return " == ";
    case MD_NOT_EQUAL: return " ~= ";
    case MD_LESS: return " < ";
    case MD_LESS_EQUAL: return " <= ";
    case MD_GREATER: return " > ";
    case MD_GREATER_EQUAL: return " >= ";
    case MD_AND: return " and ";
    case MD_OR: return " or ";
    default: return NULL;
    }
}

static const char *binary_helper(const MdExpr *expr) {
    switch (expr->kind) {
    case MD_FLOOR_DIVIDE: return expr->type == MD_FLOAT ? "md_float_floor" : NULL;
    case MD_MODULO: return expr->type == MD_FLOAT ? "md_float_modulo" : NULL;
    case MD_DIVIDE: return "mdc.div";
    case MD_MIN: return "md_min";
    case MD_MAX: return "md_max";
    case MD_POWER: return "md_int_power";
    case MD_REPEAT: return "string.rep";
    case MD_ROUND_TO: return "md_round_to";
    default: return NULL;
    }
}

static void expression(Emitter *out, size_t index) {
    const MdExpr *expr = &out->program->expressions[index];
    switch (expr->kind) {
    case MD_INTEGER: {
        char literal[40];
        if (expr->value.integer == INT64_MIN) put(out, "math.mininteger");
        else {
            snprintf(literal, sizeof(literal), "(%" PRId64 ")", expr->value.integer);
            put(out, literal);
        }
        break;
    }
    case MD_FLOAT_LITERAL: {
        char literal[48];
        snprintf(literal, sizeof(literal), "(%s)", md_hex_float(expr->value.floating).text);
        put(out, literal);
        break;
    }
    case MD_BOOLEAN:
        put(out, expr->value.boolean ? "true" : "false");
        break;
    case MD_STRING:
        string(out, expr->value.text);
        break;
    case MD_VARIABLE:
        variable(out, expr->value.variable);
        break;
    case MD_BIND:
        put(out, "(function("); variable(out, expr->value.binding.variable);
        put(out, ") return "); expression(out, expr->value.binding.body);
        put(out, " end)("); expression(out, expr->value.binding.initializer); put(out, ")");
        break;
    case MD_CALL:
        function_name(out, &out->program->functions[expr->value.call.function]); put(out, "(");
        arguments(out, expr->value.call.first_argument); put(out, ")");
        break;
    case MD_FAILURE:
        put(out, "error(");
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
    case MD_TO_TEXT: case MD_TO_FLOAT: case MD_NOT: case MD_NEGATE: case MD_LENGTH: case MD_ABS: case MD_ROUND_INT:
        if (expr->kind == MD_TO_TEXT) put(out, "mdc.str");
        else if (expr->kind == MD_LENGTH) put(out, "mdc.str_len");
        else if (expr->kind == MD_ABS) put(out, "mdc.abs");
        else if (expr->kind == MD_ROUND_INT) put(out, "md_round_int");
        put(out, "(");
        if (expr->kind == MD_NOT) put(out, "not ");
        if (expr->kind == MD_NEGATE) put(out, "-");
        expression(out, expr->value.operands.left);
        put(out, expr->kind == MD_TO_FLOAT ? " + 0.0)" : ")");
        break;
    default: {
        const char *helper = binary_helper(expr);
        const char *op = operator_token(expr->kind);
        if (!helper && !op) {
            out->ok = false;
            return;
        }
        if (helper) put(out, helper);
        put(out, "(");
        expression(out, expr->value.operands.left);
        put(out, helper ? ", " : op);
        expression(out, expr->value.operands.right);
        put(out, ")");
        break;
    }
    }
}

static void block(Emitter *out, MdBlock body, unsigned depth, size_t loop);

/* Whether a block assigns a variable: Lua 5.5 makes a for loop's variable read-only. */
static bool assigns(const MdProgram *program, MdBlock body, size_t variable) {
    for (size_t i = body.first; i < body.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        if (statement->kind == MD_ASSIGN && statement->value.assignment.variable == variable) return true;
        if ((statement->kind == MD_IF || statement->kind == MD_WHILE) &&
            (assigns(program, statement->value.branch.body, variable) ||
             assigns(program, statement->value.branch.alternate, variable))) return true;
        if (statement->kind == MD_RANGE && assigns(program, statement->value.range.body, variable)) return true;
    }
    return false;
}

static void loop_body(Emitter *out, MdBlock body, unsigned depth, size_t loop) {
    indent(out, depth); put(out, "do\n");
    block(out, body, depth + 1, loop);
    indent(out, depth); put(out, "end\n");
    indent(out, depth); put(out, "::");
    indexed(out, "md_continue_", loop); put(out, "::\n");
    indent(out, depth - 1); put(out, "end\n");
}

static void block(Emitter *out, MdBlock body, unsigned depth, size_t loop) {
    for (size_t i = body.first; i < body.past && out->ok; i = out->program->statements[i].next) {
        const MdStatement *statement = &out->program->statements[i];
        indent(out, depth);
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN:
            if (statement->kind == MD_DECLARE) put(out, "local ");
            variable(out, statement->value.assignment.variable); put(out, " = ");
            expression(out, statement->value.assignment.expression); put(out, "\n");
            break;
        case MD_PRINT:
            put(out, "mdc.print("); arguments(out, statement->value.first_argument); put(out, ")\n");
            break;
        case MD_IF:
            put(out, "if "); expression(out, statement->value.branch.condition); put(out, " then\n");
            block(out, statement->value.branch.body, depth + 1, loop);
            if (statement->value.branch.alternate.first != statement->value.branch.alternate.past) {
                indent(out, depth); put(out, "else\n");
                block(out, statement->value.branch.alternate, depth + 1, loop);
            }
            indent(out, depth); put(out, "end\n");
            break;
        case MD_WHILE:
            put(out, "while "); expression(out, statement->value.branch.condition); put(out, " do\n");
            loop_body(out, statement->value.branch.body, depth + 1, i);
            break;
        case MD_RANGE: {
            /* A body that assigns the loop variable works on a copy: the next step comes from the range. */
            bool copy = assigns(out->program, statement->value.range.body, statement->value.range.variable);
            put(out, "for ");
            if (copy) indexed(out, "md_cursor_", i); else variable(out, statement->value.range.variable);
            put(out, " in md_range("); expression(out, statement->value.range.start);
            put(out, ", "); expression(out, statement->value.range.stop);
            put(out, ", "); expression(out, statement->value.range.step);
            put(out, ") do\n");
            if (copy) {
                indent(out, depth + 1); put(out, "local "); variable(out, statement->value.range.variable);
                put(out, " = "); indexed(out, "md_cursor_", i); put(out, "\n");
            }
            loop_body(out, statement->value.range.body, depth + 1, i);
            break;
        }
        case MD_RETURN:
            put(out, "do return "); expression(out, statement->value.expression); put(out, " end\n");
            break;
        case MD_BREAK: put(out, "break\n"); break;
        case MD_CONTINUE: put(out, "goto "); indexed(out, "md_continue_", loop); put(out, "\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        case MD_PASS: put(out, "-- no operation\n"); break;
        }
    }
}

static void runtime(Emitter *out) {
    bool used[MD_FAILURE + 1] = {false};
    bool float_floor = false, float_modulo = false, range = false;
    const MdProgram *program = out->program;
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        used[expr->kind] = true;
        float_floor |= expr->kind == MD_FLOOR_DIVIDE && expr->type == MD_FLOAT;
        float_modulo |= expr->kind == MD_MODULO && expr->type == MD_FLOAT;
    }
    for (size_t i = 0; i < program->statement_count; ++i) range |= program->statements[i].kind == MD_RANGE;
    put(out, "local mdc = (function(...)\n");
    put(out, bk_runtime(md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.lua"));
    put(out, "\nend)()\n\n");
    BkModule module;
    for (const BkModule *last = NULL;
         bk_next_module(md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc_lua_", ".lua", last, &module); last = &module) {
        char test[96];
        snprintf(test, sizeof test, "if tonumber(_VERSION:match(\"%%d+\")) * 1000 + tonumber(_VERSION:match(\"%%.(%%d+)\")) >= %d then\n",
                 module.major * 1000 + module.minor);
        put(out, test);
        put(out, "  (function()\n");
        put(out, module.file->text);
        put(out, "\n  end)()(mdc)\nend\n\n");
    }
    if (used[MD_UTF8_CHAR]) {
        put(out, "local function md_utf8_char(code)\n"
                 "  if code <= 0 or code > 0x10ffff or (code >= 0xd800 and code <= 0xdfff) then return \"\" end\n"
                 "  return utf8.char(code)\n"
                 "end\n"
                 "\n");
    }
    if (used[MD_UTF8_BYTE]) {
        put(out, "local function md_utf8_byte(text, offset)\n"
                 "  if offset < 0 or offset >= #text then return -1 end\n"
                 "  return string.byte(text, offset + 1)\n"
                 "end\n"
                 "\n");
    }
    if (range) {
        put(out, "local function md_range(current, stop, step)\n"
                 "  if step == 0 then error('range() step must not be zero') end\n"
                 "  return function()\n"
                 "    if (step > 0 and current >= stop) or (step < 0 and current <= stop) then return nil end\n"
                 "    local result = current\n"
                 "    if (step > 0 and current > math.maxinteger - step) or\n"
                 "       (step < 0 and current < math.mininteger - step) then current = stop\n"
                 "    else current = current + step end\n"
                 "    return result\n"
                 "  end\n"
                 "end\n\n");
    }
    if (float_floor) {
        put(out, "local function md_float_floor(a, b)\n"
                 "  if b == 0 then error('float floor division by zero') end\n"
                 "  local r = math.fmod(a, b)\n"
                 "  local q = (a - r) / b\n"
                 "  if r ~= 0 and (r < 0) ~= (b < 0) then q = q - 1.0 end\n"
                 "  if q == 0 then return (a < 0 or 1.0/a < 0) ~= (b < 0) and -0.0 or 0.0 end\n"
                 "  local f = math.floor(q) + 0.0\n"
                 "  if q - f > 0.5 then return f + 1.0 end\n"
                 "  return f\n"
                 "end\n\n");
    }
    if (float_modulo) {
        put(out, "local function md_float_modulo(a, b)\n"
                 "  if b == 0 then error('float modulo by zero') end\n"
                 "  local r = math.fmod(a, b)\n"
                 "  if r == 0 then return b < 0 and -0.0 or 0.0 end\n"
                 "  if (r < 0) ~= (b < 0) then return r + b end\n"
                 "  return r\n"
                 "end\n\n");
    }
    if (used[MD_POWER]) {
        put(out, "local function md_int_power(base, exponent)\n"
                 "  if exponent < 0 then error('negative exponent for an int power') end\n"
                 "  local result = 1\n"
                 "  while exponent > 0 do\n"
                 "    if exponent & 1 ~= 0 then result = result * base end\n"
                 "    exponent = exponent >> 1\n"
                 "    if exponent ~= 0 then base = base * base end\n"
                 "  end\n"
                 "  return result\n"
                 "end\n\n");
    }
    if (used[MD_MIN]) put(out, "local function md_min(a, b) if b < a then return b end return a end\n\n");
    if (used[MD_MAX]) put(out, "local function md_max(a, b) if b > a then return b end return a end\n\n");
    if (used[MD_ROUND_INT]) {
        put(out, "local function md_round_int(value)\n"
                 "  if not (value >= -0x1p63 and value < 0x1p63) then error('cannot convert float to int') end\n"
                 "  return mdc.round_int(value)\n"
                 "end\n\n");
    }
    if (used[MD_ROUND_TO]) {
        put(out, "local function md_round_to(value, digits)\n"
                 "  if digits < 0 or digits > 100 then error('round precision must be between 0 and 100') end\n"
                 "  if value ~= value or math.abs(value) == math.huge then return value end\n"
                 "  local fixed = mdc.fixed(value, digits)\n"
                 "  if digits == 0 then fixed = fixed .. '.0' end\n"
                 "  return tonumber(fixed)\n"
                 "end\n\n");
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true};
    put(&out, "-- Generated by Markdown Code.\n");
    runtime(&out);
    block(&out, program->constants, 0, SIZE_MAX);
    if (program->constants.first != program->constants.past) put(&out, "\n");
    /* A table supports forward calls without spending a Lua local on each function. */
    if (program->function_count) put(&out, "local md_functions = {}\n\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        function_name(&out, function); put(&out, " = function(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            if (j) put(&out, ", ");
            variable(&out, function->first_parameter + j);
        }
        put(&out, ")\n"); block(&out, function->body, 1, SIZE_MAX); put(&out, "end\n\n");
    }
    put(&out, "local function md_main()\n");
    block(&out, program->main, 1, SIZE_MAX);
    put(&out, "end\n\n");
    if (!md_can_stop(program)) {
        put(&out, "md_main()\n");
        return out.ok;
    }
    put(&out, "local ok, message = pcall(md_main)\n"
              "if not ok then\n"
              "  message = tostring(message):gsub('^.-:%d+: ', '')   -- without the position in this file\n"
              "  if message:find(\"'n//0'\", 1, true) then message = 'integer division by zero' end\n"
              "  if message:find(\"'n%\", 1, true) then message = 'integer modulo by zero' end\n"
              "  io.stdout:flush()\n"
              "  io.stderr:write('error: ', message, '\\n')\n"
              "  os.exit(1)\n"
              "end\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "lua", ".lua", emit, true, false};
    return &generator;
}
