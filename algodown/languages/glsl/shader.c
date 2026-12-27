/* GLSL and HLSL: the program's functions as GPU code, with `## Main` run on the CPU in C.
 *
 * Built twice: with ALGODOWN_EMIT_GLSL it writes <project>.glsl (the functions, to include in your shaders),
 * <project>.comp (a compute shader that includes them, so glslangValidator can check them) and <project>.c;
 * with ALGODOWN_EMIT_HLSL it writes <project>.hlsli, <project>.hlsl (checked with dxc) and <project>.c.
 * <project>.c is the C generator's program, so `## Main` prints what the same functions compute.
 *
 * A shader can't print, allocate or recurse, so every function must take and return int, float or bool and use
 * only arithmetic, comparisons, if/while/range loops, abs, min, max, float(), calls to the other functions and
 * literal number constants. Anything else is a compile error at its spec line. int is int64_t and float is
 * double (GLSL: GL_ARB_gpu_shader_int64 and fp64; HLSL: Shader Model 6.0). What a GPU does differently, and
 * the CPU run can't show: integer division by zero and a range step of zero give unspecified results instead
 * of an error, and a GPU may round double division in the last bit. */
#define ALGODOWN_C_EMBEDDED
#include "../c/generator.c"

#include <math.h>
#include <stdarg.h>

#if defined(ALGODOWN_EMIT_GLSL)
#define LANGUAGE "GLSL"
#define ARTICLE "a GLSL"
#elif defined(ALGODOWN_EMIT_HLSL)
#define LANGUAGE "HLSL"
#define ARTICLE "an HLSL"
#else
#error "build shader.c with ALGODOWN_EMIT_GLSL or ALGODOWN_EMIT_HLSL"
#endif

typedef struct {
    Emitter base;
    const MdProgram *program;
    const MdOutput *output;
    bool *constant;     /* the variables Constants defines */
    bool *in_function;  /* the constants a function reads */
    bool *needs;        /* the helper functions the shader calls, by Helper */
    bool bare;          /* the next expression stands alone and needs no parentheses */
} Shader;

typedef enum {
    HELP_ABS_INT, HELP_ABS_FLOAT, HELP_MIN_INT, HELP_MAX_INT, HELP_MIN_FLOAT, HELP_MAX_FLOAT,
    HELP_DIVIDE, HELP_FLOOR_DIVIDE, HELP_MODULO, HELP_POWER, HELP_NEXT_RANGE, HELP_COUNT
} Helper;

static void gpu_putf(Emitter *out, const char *format, ...) {
    char buffer[128];
    va_list arguments;
    va_start(arguments, format);
    int size = vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    if (size < 0 || (size_t)size >= sizeof(buffer)) out->ok = false;
    else put(out, buffer);
}

/* ---------------------------------------------------------------- what a GPU can run */

static const char *const MOVE_HINT =
    "keep the " LANGUAGE " functions to numbers, or build this program for a CPU target (--target c)";

static bool reject(Shader *shader, size_t line, const char *message, const char *hint) {
    shader->output->error(shader->output->context, line, message, hint);
    return false;
}

static const char *type_word(MdType type) {
    switch (type) {
    case MD_INT: return "int";
    case MD_FLOAT: return "float";
    case MD_BOOL: return "bool";
    case MD_TEXT: return "str";
    }
    return "?";
}

/* GLSL keeps names that contain `__` for itself; the generated names put `md_var_` in front of the spec's. */
static bool usable_name(Shader *shader, const char *name, size_t line) {
    if (name[0] != '_' && !strstr(name, "__")) return true;
    char message[160], hint[160];
    snprintf(message, sizeof(message), "`%.60s`: " LANGUAGE " keeps names that contain `__` for itself", name);
    snprintf(hint, sizeof(hint), "give it a name that doesn't start with `_` or contain `__`");
    return reject(shader, line, message, hint);
}

static bool literal_number(const MdProgram *program, size_t index) {
    const MdExpr *expr = &program->expressions[index];
    if (expr->kind == MD_NEGATE) expr = &program->expressions[expr->value.operands.left];
    return expr->kind == MD_INTEGER || expr->kind == MD_FLOAT_LITERAL || expr->kind == MD_BOOLEAN;
}

static size_t constant_value(const MdProgram *program, size_t variable) {
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        if (program->statements[i].value.assignment.variable == variable) {
            return program->statements[i].value.assignment.expression;
        }
    }
    return SIZE_MAX;
}

static bool check_expression(Shader *shader, size_t index, size_t line) {
    const MdProgram *program = shader->program;
    const MdExpr *expr = &program->expressions[index];
    char message[200], hint[160];
    if (expr->type == MD_TEXT) {
        return reject(shader, line, "a value of type str can't be used in " ARTICLE " function "
                      "(numbers and bools only)", MOVE_HINT);
    }
    switch (expr->kind) {
    case MD_INTEGER: case MD_BOOLEAN: return true;
    case MD_FLOAT_LITERAL:
        if (isfinite(expr->value.floating)) return true;
        return reject(shader, line, "inf and nan have no literal in GLSL or HLSL",
                      "compute them, or keep them on the CPU (`## Main`)");
    case MD_VARIABLE: {
        size_t variable = expr->value.variable;
        if (!shader->constant[variable]) return true;
        const char *name = program->variables[variable].name;
        if (!literal_number(program, constant_value(program, variable))) {
            snprintf(message, sizeof(message),
                     "constant `%.60s` isn't a literal number; " ARTICLE " function can only use those", name);
            snprintf(hint, sizeof(hint), "write `%.60s` as a number, or pass it in as an argument", name);
            return reject(shader, line, message, hint);
        }
        shader->in_function[variable] = true;
        return usable_name(shader, name, line);
    }
    case MD_ROUND_INT: case MD_ROUND_TO:
        return reject(shader, line, "`round()` isn't available in " LANGUAGE " functions",
                      "use arithmetic, abs, min, max and float() there; call the rest from `## Main`");
    case MD_CALL: {
        const MdFunction *callee = &program->functions[expr->value.call.function];
        if (callee->host_only) {
            snprintf(message, sizeof(message), "GPU function cannot call host function `%.60s`", callee->name);
            return reject(shader, line, message, "move the caller to `## Host Functions`");
        }
        for (size_t a = expr->value.call.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            if (!check_expression(shader, program->arguments[a].expression, line)) return false;
        }
        return true;
    }
    case MD_BIND:
        return check_expression(shader, expr->value.binding.initializer, line) &&
            check_expression(shader, expr->value.binding.body, line);
    case MD_NEGATE: case MD_NOT: case MD_TO_FLOAT: case MD_ABS: case MD_LENGTH: case MD_TO_TEXT:
        return check_expression(shader, expr->value.operands.left, line);
    default:
        if (expr->type == MD_FLOAT &&
            (expr->kind == MD_FLOOR_DIVIDE || expr->kind == MD_MODULO || expr->kind == MD_POWER)) {
            snprintf(message, sizeof(message), "`%s` of floats has no exact equivalent for doubles in GLSL and HLSL",
                     expr->kind == MD_FLOOR_DIVIDE ? "//" : expr->kind == MD_MODULO ? "%" : "**");
            return reject(shader, line, message, "use int operands, or do it in `## Main`");
        }
        return check_expression(shader, expr->value.operands.left, line) &&
            check_expression(shader, expr->value.operands.right, line);
    }
}

static bool check_block(Shader *shader, MdBlock body) {
    const MdProgram *program = shader->program;
    for (size_t i = body.first; i < body.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        size_t line = statement->line;
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN:
            if (!usable_name(shader, program->variables[statement->value.assignment.variable].name, line) ||
                !check_expression(shader, statement->value.assignment.expression, line)) return false;
            break;
        case MD_RETURN:
            if (!check_expression(shader, statement->value.expression, line)) return false;
            break;
        case MD_IF: case MD_WHILE:
            if (!check_expression(shader, statement->value.branch.condition, line) ||
                !check_block(shader, statement->value.branch.body) ||
                !check_block(shader, statement->value.branch.alternate)) return false;
            break;
        case MD_RANGE:
            if (!usable_name(shader, program->variables[statement->value.range.variable].name, line) ||
                !check_expression(shader, statement->value.range.start, line) ||
                !check_expression(shader, statement->value.range.stop, line) ||
                !check_expression(shader, statement->value.range.step, line) ||
                !check_block(shader, statement->value.range.body)) return false;
            break;
        case MD_PRINT:
            return reject(shader, line, "print can't run on a GPU (" LANGUAGE " functions)",
                          "return the value and print it from `## Main`, which runs on the CPU");
        case MD_PARALLEL_SUM:
            return reject(shader, line, "parallel_range can't run in " ARTICLE " function", MOVE_HINT);
        case MD_BREAK: case MD_CONTINUE: case MD_PASS:
            break;
        }
    }
    return true;
}

/* ---------------------------------------------------------------- calls between functions */

static void expression_calls(const MdProgram *program, size_t index, bool *calls) {
    const MdExpr *expr = &program->expressions[index];
    switch (expr->kind) {
    case MD_INTEGER: case MD_BOOLEAN: case MD_STRING: case MD_VARIABLE: case MD_FLOAT_LITERAL: return;
    case MD_CALL:
        calls[expr->value.call.function] = true;
        for (size_t a = expr->value.call.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            expression_calls(program, program->arguments[a].expression, calls);
        }
        return;
    case MD_BIND:
        expression_calls(program, expr->value.binding.initializer, calls);
        expression_calls(program, expr->value.binding.body, calls);
        return;
    case MD_NEGATE: case MD_NOT: case MD_TO_FLOAT: case MD_ABS: case MD_LENGTH: case MD_TO_TEXT:
    case MD_ROUND_INT:
        expression_calls(program, expr->value.operands.left, calls);
        return;
    default:
        expression_calls(program, expr->value.operands.left, calls);
        expression_calls(program, expr->value.operands.right, calls);
        return;
    }
}

static void block_calls(const MdProgram *program, MdBlock body, bool *calls) {
    for (size_t i = body.first; i < body.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN:
            expression_calls(program, statement->value.assignment.expression, calls);
            break;
        case MD_RETURN:
            expression_calls(program, statement->value.expression, calls);
            break;
        case MD_IF: case MD_WHILE:
            expression_calls(program, statement->value.branch.condition, calls);
            block_calls(program, statement->value.branch.body, calls);
            block_calls(program, statement->value.branch.alternate, calls);
            break;
        case MD_RANGE:
            expression_calls(program, statement->value.range.start, calls);
            expression_calls(program, statement->value.range.stop, calls);
            expression_calls(program, statement->value.range.step, calls);
            block_calls(program, statement->value.range.body, calls);
            break;
        default:
            break;
        }
    }
}

/* Orders the functions callees first (shaders need a function before its first call) and finds recursion:
 * state is 0 unvisited, 1 on the current path, 2 placed. Returns the function that closes a cycle, or SIZE_MAX. */
static size_t place(const MdProgram *program, size_t function, unsigned char *state, size_t *order,
                    size_t *placed, size_t *path, size_t depth, size_t *closing) {
    if (state[function] == 2) return SIZE_MAX;
    path[depth] = function;
    *closing = depth;
    if (state[function] == 1) return function;
    state[function] = 1;
    bool *calls = calloc(program->function_count, sizeof(*calls));
    if (!calls) return function;
    block_calls(program, program->functions[function].body, calls);
    for (size_t callee = 0; callee < program->function_count; ++callee) {
        if (!calls[callee]) continue;
        size_t cycle = place(program, callee, state, order, placed, path, depth + 1, closing);
        if (cycle != SIZE_MAX) {
            free(calls);
            return cycle;
        }
    }
    free(calls);
    state[function] = 2;
    order[(*placed)++] = function;
    return SIZE_MAX;
}

static bool recursion_error(Shader *shader, const size_t *path, size_t depth, size_t cycle) {
    const MdProgram *program = shader->program;
    size_t start = 0;
    while (path[start] != cycle) ++start;
    char message[400];
    size_t used = (size_t)snprintf(message, sizeof(message), "`%.40s` calls itself (through ",
                                   program->functions[cycle].name);
    for (size_t i = start; i <= depth && used < sizeof(message); ++i) {
        used += (size_t)snprintf(message + used, sizeof(message) - used, "%s%.40s", i > start ? " -> " : "",
                                 program->functions[path[i]].name);
    }
    if (used < sizeof(message)) snprintf(message + used, sizeof(message) - used, "); GPUs have no recursion");
    return reject(shader, program->functions[cycle].line, message, "write it as a loop");
}

/* ---------------------------------------------------------------- the shader text */

static const char *gpu_type(MdType type) {
    switch (type) {
    case MD_INT: return "int64_t";
    case MD_FLOAT: return "double";
    case MD_BOOL: return "bool";
    case MD_TEXT: return "void";
    }
    return "void";
}

static void gpu_integer(Emitter *out, int64_t value) {
#ifdef ALGODOWN_EMIT_GLSL
    if (value == INT64_MIN) put(out, "(-9223372036854775807l - 1l)");
    else gpu_putf(out, value < 0 ? "(%" PRId64 "l)" : "%" PRId64 "l", value);
#else
    bool wide = value <= -2147483647 - 1 || value > 2147483647;
    if (value == INT64_MIN) put(out, "(-9223372036854775807L - 1L)");
    else gpu_putf(out, value < 0 ? (wide ? "(%" PRId64 "L)" : "(%" PRId64 ")") : (wide ? "%" PRId64 "L" : "%" PRId64),
                  value);
#endif
}

/* The shortest decimal that reads back as the same double, with the double suffix. */
static void gpu_float(Emitter *out, double value) {
    char text[40];
    for (int precision = 1; precision <= 17; ++precision) {
        snprintf(text, sizeof(text), "%.*g", precision, value);
        if (strtod(text, NULL) == value) break;
    }
    bool negative = text[0] == '-';
    if (negative) put(out, "(");
    put(out, text);
    if (!strpbrk(text, ".e")) put(out, ".0");
#ifdef ALGODOWN_EMIT_GLSL
    put(out, "lf");
#else
    put(out, "L");
#endif
    if (negative) put(out, ")");
}

static void gpu_expression(Shader *shader, size_t index);
static void gpu_value(Shader *shader, size_t index, MdType type);

static void bare(Shader *shader, size_t index) {
    shader->bare = true;
    gpu_expression(shader, index);
}

/* A float operand: an int one is converted, and keeps parentheses unless it stands alone or is converted. */
static void as_float(Shader *shader, size_t index) {
    const MdExpr *expr = &shader->program->expressions[index];
    if (expr->type == MD_FLOAT) {
        gpu_expression(shader, index);
    } else if (expr->kind == MD_INTEGER) {
        shader->bare = false;
        gpu_float(&shader->base, (double)expr->value.integer);
    } else {
        shader->bare = false;
        put(&shader->base, "double(");
        bare(shader, index);
        put(&shader->base, ")");
    }
}

static void helper_call(Shader *shader, Helper helper, const char *name, size_t left, size_t right, bool real) {
    shader->needs[helper] = true;
    if (helper == HELP_FLOOR_DIVIDE || helper == HELP_MODULO) shader->needs[HELP_ABS_INT] = true;
    if (helper == HELP_MODULO) shader->needs[HELP_FLOOR_DIVIDE] = true;
    put(&shader->base, name);
    put(&shader->base, "(");
    shader->bare = true;
    if (real) as_float(shader, left); else gpu_expression(shader, left);
    if (right != SIZE_MAX) {
        put(&shader->base, ", ");
        shader->bare = true;
        if (real) as_float(shader, right); else gpu_expression(shader, right);
    }
    put(&shader->base, ")");
}

static const char *gpu_operator(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: return " + ";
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

/* Every compound expression is parenthesized, so the three dialects read it the same way. */
static void gpu_expression(Shader *shader, size_t index) {
    Emitter *out = &shader->base;
    const MdProgram *program = shader->program;
    const MdExpr *expr = &program->expressions[index];
    size_t left = expr->value.operands.left, right = expr->value.operands.right;
    bool alone = shader->bare;
    shader->bare = false;
    switch (expr->kind) {
    case MD_INTEGER: gpu_integer(out, expr->value.integer); return;
    case MD_FLOAT_LITERAL: gpu_float(out, expr->value.floating); return;
    case MD_BOOLEAN: put(out, expr->value.boolean ? "true" : "false"); return;
    case MD_VARIABLE: identifier(out, &program->variables[expr->value.variable]); return;
    case MD_CALL:
        function_name(out, &program->functions[expr->value.call.function]);
        put(out, "(");
        size_t parameter = program->functions[expr->value.call.function].first_parameter;
        for (size_t a = expr->value.call.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            if (a != expr->value.call.first_argument) put(out, ", ");
            gpu_value(shader, program->arguments[a].expression, program->variables[parameter++].type);
        }
        put(out, ")");
        return;
    case MD_BIND:
        /* The middle value of a chained comparison, kept in a variable declared before the statement. */
        put(out, "(");
        identifier(out, &program->variables[expr->value.binding.variable]);
        put(out, " = ");
        bare(shader, expr->value.binding.initializer);
        put(out, ", ");
        bare(shader, expr->value.binding.body);
        put(out, ")");
        return;
    case MD_TO_FLOAT: shader->bare = alone; as_float(shader, left); return;
    case MD_NEGATE: put(out, "(-"); gpu_expression(shader, left); put(out, ")"); return;
    case MD_NOT: put(out, "(!"); gpu_expression(shader, left); put(out, ")"); return;
    case MD_ABS:
        if (expr->type == MD_INT) helper_call(shader, HELP_ABS_INT, "md_abs_int", left, SIZE_MAX, false);
        else helper_call(shader, HELP_ABS_FLOAT, "md_abs_float", left, SIZE_MAX, true);
        return;
    case MD_MIN: case MD_MAX: {
        bool real = expr->type == MD_FLOAT, low = expr->kind == MD_MIN;
        Helper helper = real ? (low ? HELP_MIN_FLOAT : HELP_MAX_FLOAT) : (low ? HELP_MIN_INT : HELP_MAX_INT);
        helper_call(shader, helper, real ? (low ? "md_min_float" : "md_max_float") : (low ? "md_min_int" : "md_max_int"),
                    left, right, real);
        return;
    }
    case MD_DIVIDE: helper_call(shader, HELP_DIVIDE, "md_divide", left, right, true); return;
    case MD_FLOOR_DIVIDE: helper_call(shader, HELP_FLOOR_DIVIDE, "md_floor_divide", left, right, false); return;
    case MD_MODULO: helper_call(shader, HELP_MODULO, "md_modulo", left, right, false); return;
    case MD_POWER: helper_call(shader, HELP_POWER, "md_power", left, right, false); return;
    default: {
        const char *op = gpu_operator(expr->kind);
        if (!op) {
            out->ok = false;
            return;
        }
        bool real = program->expressions[left].type == MD_FLOAT || program->expressions[right].type == MD_FLOAT;
        if (!alone) put(out, "(");
        if (real) as_float(shader, left); else gpu_expression(shader, left);
        put(out, op);
        if (real) as_float(shader, right); else gpu_expression(shader, right);
        if (!alone) put(out, ")");
        return;
    }
    }
}

/* A value for a variable or parameter of the given type: ints widen to double where a float is expected. */
static void gpu_value(Shader *shader, size_t index, MdType type) {
    shader->bare = true;
    if (type == MD_FLOAT) as_float(shader, index);
    else gpu_expression(shader, index);
}

static void declare_binds(Shader *shader, size_t index, unsigned depth) {
    const MdProgram *program = shader->program;
    const MdExpr *expr = &program->expressions[index];
    switch (expr->kind) {
    case MD_INTEGER: case MD_BOOLEAN: case MD_STRING: case MD_VARIABLE: case MD_FLOAT_LITERAL: return;
    case MD_CALL:
        for (size_t a = expr->value.call.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            declare_binds(shader, program->arguments[a].expression, depth);
        }
        return;
    case MD_BIND: {
        const MdVariable *variable = &program->variables[expr->value.binding.variable];
        indent(&shader->base, depth);
        put(&shader->base, gpu_type(variable->type));
        put(&shader->base, " ");
        identifier(&shader->base, variable);
        put(&shader->base, variable->type == MD_FLOAT ? " = 0.0" : variable->type == MD_BOOL ? " = false" : " = ");
        if (variable->type == MD_FLOAT) {
#ifdef ALGODOWN_EMIT_GLSL
            put(&shader->base, "lf");
#else
            put(&shader->base, "L");
#endif
        } else if (variable->type == MD_INT) {
            gpu_integer(&shader->base, 0);
        }
        put(&shader->base, ";\n");
        declare_binds(shader, expr->value.binding.initializer, depth);
        declare_binds(shader, expr->value.binding.body, depth);
        return;
    }
    case MD_NEGATE: case MD_NOT: case MD_TO_FLOAT: case MD_ABS: case MD_LENGTH: case MD_TO_TEXT:
    case MD_ROUND_INT:
        declare_binds(shader, expr->value.operands.left, depth);
        return;
    default:
        declare_binds(shader, expr->value.operands.left, depth);
        declare_binds(shader, expr->value.operands.right, depth);
        return;
    }
}

static void gpu_block(Shader *shader, MdBlock body, unsigned depth, MdType result);

static bool assigns(const MdProgram *program, MdBlock body, size_t variable) {
    for (size_t i = body.first; i < body.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        switch (statement->kind) {
        case MD_ASSIGN:
            if (statement->value.assignment.variable == variable) return true;
            break;
        case MD_IF: case MD_WHILE:
            if (assigns(program, statement->value.branch.body, variable) ||
                assigns(program, statement->value.branch.alternate, variable)) return true;
            break;
        case MD_RANGE:
            if (assigns(program, statement->value.range.body, variable)) return true;
            break;
        default:
            break;
        }
    }
    return false;
}

static bool known_step(const MdProgram *program, size_t index, int64_t *step) {
    const MdExpr *expr = &program->expressions[index];
    bool negative = false;
    if (expr->kind == MD_NEGATE) {
        negative = true;
        expr = &program->expressions[expr->value.operands.left];
    }
    if (expr->kind != MD_INTEGER || expr->value.integer == 0 || expr->value.integer == INT64_MIN) return false;
    *step = negative ? -expr->value.integer : expr->value.integer;
    return true;
}

/* range(start, stop, step) as a for loop. Steps other than 1 and -1 advance with md_next_range, which stops
 * instead of wrapping past the largest int. A body that assigns the loop variable gets its own copy. */
static void gpu_range(Shader *shader, const MdStatement *statement, size_t index, unsigned depth) {
    Emitter *out = &shader->base;
    const MdProgram *program = shader->program;
    size_t target = statement->value.range.variable;
    const MdVariable *variable = &program->variables[target];
    bool copy = assigns(program, statement->value.range.body, target);
    int64_t step = 0;
    bool known = known_step(program, statement->value.range.step, &step);
    char cursor[48];
    snprintf(cursor, sizeof(cursor), "md_cursor_%zu", index);
    put(out, "for (int64_t ");
    if (copy) put(out, cursor); else identifier(out, variable);
    put(out, " = ");
    gpu_expression(shader, statement->value.range.start);
    put(out, "; ");
    for (int pass = known ? (step > 0 ? 0 : 1) : 0; pass < (known ? (step > 0 ? 1 : 2) : 2); ++pass) {
        if (!known) {
            put(out, pass ? " || (" : "(");
            gpu_expression(shader, statement->value.range.step);
            put(out, pass ? " < " : " > ");
            gpu_integer(out, 0);
            put(out, " && ");
        }
        if (copy) put(out, cursor); else identifier(out, variable);
        put(out, pass ? " > " : " < ");
        gpu_expression(shader, statement->value.range.stop);
        if (!known) put(out, ")");
    }
    put(out, "; ");
    if (copy) put(out, cursor); else identifier(out, variable);
    if (known && (step == 1 || step == -1)) {
        put(out, step == 1 ? "++" : "--");
    } else {
        shader->needs[HELP_NEXT_RANGE] = true;
        put(out, " = md_next_range(");
        if (copy) put(out, cursor); else identifier(out, variable);
        put(out, ", ");
        gpu_expression(shader, statement->value.range.step);
        put(out, ", ");
        gpu_expression(shader, statement->value.range.stop);
        put(out, ")");
    }
    put(out, ") {\n");
    if (copy) {
        indent(out, depth + 1);
        put(out, "int64_t ");
        identifier(out, variable);
        put(out, " = ");
        put(out, cursor);
        put(out, ";\n");
    }
    gpu_block(shader, statement->value.range.body, depth + 1, MD_INT);
    indent(out, depth);
    put(out, "}\n");
}

static void statement_binds(Shader *shader, const MdStatement *statement, unsigned depth) {
    switch (statement->kind) {
    case MD_DECLARE: case MD_ASSIGN: declare_binds(shader, statement->value.assignment.expression, depth); break;
    case MD_RETURN: declare_binds(shader, statement->value.expression, depth); break;
    case MD_IF: case MD_WHILE: declare_binds(shader, statement->value.branch.condition, depth); break;
    case MD_RANGE:
        declare_binds(shader, statement->value.range.start, depth);
        declare_binds(shader, statement->value.range.stop, depth);
        declare_binds(shader, statement->value.range.step, depth);
        break;
    default: break;
    }
}

static void gpu_block(Shader *shader, MdBlock body, unsigned depth, MdType result) {
    Emitter *out = &shader->base;
    const MdProgram *program = shader->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        statement_binds(shader, statement, depth);
        indent(out, depth);
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN: {
            const MdVariable *variable = &program->variables[statement->value.assignment.variable];
            if (statement->kind == MD_DECLARE) {
                put(out, gpu_type(variable->type));
                put(out, " ");
            }
            identifier(out, variable);
            put(out, " = ");
            gpu_value(shader, statement->value.assignment.expression, variable->type);
            put(out, ";\n");
            break;
        }
        case MD_RETURN:
            put(out, "return ");
            gpu_value(shader, statement->value.expression, result);
            put(out, ";\n");
            break;
        case MD_IF:
            put(out, "if (");
            bare(shader, statement->value.branch.condition);
            put(out, ") {\n");
            gpu_block(shader, statement->value.branch.body, depth + 1, result);
            if (statement->value.branch.alternate.first != statement->value.branch.alternate.past) {
                indent(out, depth);
                put(out, "} else {\n");
                gpu_block(shader, statement->value.branch.alternate, depth + 1, result);
            }
            indent(out, depth);
            put(out, "}\n");
            break;
        case MD_WHILE:
            put(out, "while (");
            bare(shader, statement->value.branch.condition);
            put(out, ") {\n");
            gpu_block(shader, statement->value.branch.body, depth + 1, result);
            indent(out, depth);
            put(out, "}\n");
            break;
        case MD_RANGE: gpu_range(shader, statement, i, depth); break;
        case MD_BREAK: put(out, "break;\n"); break;
        case MD_CONTINUE: put(out, "continue;\n"); break;
        case MD_PASS: put(out, ";\n"); break;
        case MD_PRINT: case MD_PARALLEL_SUM: out->ok = false; break;
        }
    }
}

static void gpu_function(Shader *shader, const MdFunction *function) {
    Emitter *out = &shader->base;
    const MdProgram *program = shader->program;
    put(out, "// Markdown spec line ");
    number(out, function->line);
    put(out, "\n");
    put(out, gpu_type(function->type));
    put(out, " ");
    function_name(out, function);
    put(out, "(");
    for (size_t i = 0; i < function->parameter_count; ++i) {
        const MdVariable *variable = &program->variables[function->first_parameter + i];
        if (i) put(out, ", ");
        put(out, gpu_type(variable->type));
        put(out, " ");
        identifier(out, variable);
    }
    put(out, ") {\n");
    gpu_block(shader, function->body, 1, function->type);
    put(out, "}\n\n");
}

/* The helpers for what GPUs leave undefined (`/` and `%` of negative ints) or don't have. */
static void helpers(Shader *shader) {
    Emitter *out = &shader->base;
#ifdef ALGODOWN_EMIT_GLSL
#define I(text) text "l"
#define D(text) text "lf"
#else
#define I(text) text
#define D(text) text "L"
#endif
    static const char *const text[HELP_COUNT] = {
        [HELP_ABS_INT] = "int64_t md_abs_int(int64_t x) { return x < " I("0") " ? -x : x; }\n",
        [HELP_ABS_FLOAT] = "double md_abs_float(double x) { return x < " D("0.0") " ? -x : x; }\n",
        [HELP_MIN_INT] = "int64_t md_min_int(int64_t a, int64_t b) { return b < a ? b : a; }\n",
        [HELP_MAX_INT] = "int64_t md_max_int(int64_t a, int64_t b) { return b > a ? b : a; }\n",
        [HELP_MIN_FLOAT] = "double md_min_float(double a, double b) { return b < a ? b : a; }\n",
        [HELP_MAX_FLOAT] = "double md_max_float(double a, double b) { return b > a ? b : a; }\n",
        [HELP_DIVIDE] = "double md_divide(double a, double b) { return a / b; }\n",
        [HELP_FLOOR_DIVIDE] =
            "// Python's a // b, which rounds down\n"
            "int64_t md_floor_divide(int64_t a, int64_t b) {\n"
            "    int64_t q = md_abs_int(a) / md_abs_int(b);\n"
            "    if ((a < " I("0") ") == (b < " I("0") ")) {\n"
            "        return q;\n"
            "    }\n"
            "    return q * md_abs_int(b) == md_abs_int(a) ? -q : -q - " I("1") ";\n"
            "}\n",
        [HELP_MODULO] =
            "// Python's a % b, which takes the sign of b\n"
            "int64_t md_modulo(int64_t a, int64_t b) { return a - md_floor_divide(a, b) * b; }\n",
        [HELP_POWER] =
            "int64_t md_power(int64_t base, int64_t exponent) {\n"
            "    int64_t result = " I("1") ";\n"
            "    int64_t factor = base;\n"
            "    int64_t remaining = exponent;\n"
            "    while (remaining > " I("0") ") {\n"
            "        if (remaining - (remaining / " I("2") ") * " I("2") " == " I("1") ") {\n"
            "            result *= factor;\n"
            "        }\n"
            "        factor *= factor;\n"
            "        remaining /= " I("2") ";\n"
            "    }\n"
            "    return result;\n"
            "}\n",
        [HELP_NEXT_RANGE] =
            "// The next value of a range, or its stop once the step reaches it: the distance is unsigned,\n"
            "// so the step can't wrap past the largest int\n"
            "int64_t md_next_range(int64_t position, int64_t step, int64_t stop) {\n"
            "    uint64_t left = step > " I("0") " ? uint64_t(stop) - uint64_t(position) : uint64_t(position) - uint64_t(stop);\n"
            "    uint64_t size = step > " I("0") " ? uint64_t(step) : uint64_t(" I("0") ") - uint64_t(step);\n"
            "    return size >= left ? stop : position + step;\n"
            "}\n",
    };
#undef I
#undef D
    bool any = false;
    for (int helper = 0; helper < HELP_COUNT; ++helper) {
        if (shader->needs[helper]) {
            put(out, text[helper]);
            any = true;
        }
    }
    if (any) put(out, "\n");
}

/* The library: header, helpers, the constants the functions read, then the functions callees first. The
 * functions are written to a buffer first, because they decide which helpers the library needs. */
typedef struct {
    char *text;
    size_t size, capacity;
} Buffer;

static bool buffer_write(void *context, const char *text, size_t size) {
    Buffer *buffer = context;
    if (buffer->size + size + 1 > buffer->capacity) {
        size_t capacity = buffer->capacity ? buffer->capacity : 4096;
        while (capacity < buffer->size + size + 1) capacity *= 2;
        char *grown = realloc(buffer->text, capacity);
        if (!grown) return false;
        buffer->text = grown;
        buffer->capacity = capacity;
    }
    memcpy(buffer->text + buffer->size, text, size);
    buffer->size += size;
    buffer->text[buffer->size] = '\0';
    return true;
}

static bool library(Shader *shader, const size_t *order, size_t count, MdWrite write, void *file) {
    const MdProgram *program = shader->program;
    Buffer functions = {0};
    shader->base.write = buffer_write;
    shader->base.output = &functions;
    for (size_t i = 0; i < count; ++i) gpu_function(shader, &program->functions[order[i]]);
    bool ok = shader->base.ok;
    shader->base.write = write;
    shader->base.output = file;
    Emitter *out = &shader->base;
    put(out, "// ");
    put(out, program->project);
    put(out, ": the device functions of a Markdown Code program. Do not edit: change the spec.\n");
    if (!count) put(out, "// All application functions run on the host.\n");
#ifdef ALGODOWN_EMIT_GLSL
    put(out, "// GLSL 4.50 with 64-bit ints and doubles; a shader that includes this file needs:\n"
             "//   #extension GL_ARB_gpu_shader_int64 : require\n\n");
#else
    put(out, "// HLSL for Shader Model 6.0 or newer (int64_t and double).\n\n");
#endif
    helpers(shader);
    bool constants = false;
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        size_t target = statement->value.assignment.variable;
        if (!shader->in_function[target]) continue;
#ifdef ALGODOWN_EMIT_HLSL
        put(out, "static ");
#endif
        put(out, "const ");
        put(out, gpu_type(program->variables[target].type));
        put(out, " ");
        identifier(out, &program->variables[target]);
        put(out, " = ");
        gpu_value(shader, statement->value.assignment.expression, program->variables[target].type);
        put(out, ";  // Markdown spec line ");
        number(out, statement->line);
        put(out, "\n");
        constants = true;
    }
    if (constants) put(out, "\n");
    if (ok && functions.size) ok = write(file, functions.text, functions.size);
    free(functions.text);
    return ok && out->ok;
}

static bool shader_emit(const MdProgram *program, const MdOutput *destination) {
    size_t variables = program->variable_count ? program->variable_count : 1;
    size_t functions = program->function_count ? program->function_count : 1;
    Shader shader = {.base = {.write = destination->write, .output = destination->context, .ok = true},
                     .output = destination};
    shader.program = program;
    shader.constant = calloc(variables, sizeof(bool));
    shader.in_function = calloc(variables, sizeof(bool));
    shader.needs = calloc(HELP_COUNT, sizeof(bool));
    size_t *order = calloc(functions, sizeof(size_t));
    size_t *path = calloc(functions + 1, sizeof(size_t));
    unsigned char *state = calloc(functions, 1);
    bool ok = shader.constant && shader.in_function && shader.needs && order && path && state;
    for (size_t i = program->constants.first; ok && i < program->constants.past; i = program->statements[i].next) {
        shader.constant[program->statements[i].value.assignment.variable] = true;
    }
    char message[200];
    for (size_t i = 0; ok && i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        if (function->host_only) continue;
        ok = usable_name(&shader, function->name, function->line);
        for (size_t j = 0; ok && j <= function->parameter_count; ++j) {
            bool result = j == function->parameter_count;
            const MdVariable *variable = result ? NULL : &program->variables[function->first_parameter + j];
            MdType type = result ? function->type : variable->type;
            if (type == MD_TEXT) {
                if (result) {
                    snprintf(message, sizeof(message), "`%.60s` returns %s; " LANGUAGE " functions take and "
                             "return int, float or bool only", function->name, type_word(type));
                } else {
                    snprintf(message, sizeof(message), "`%.60s` takes `%.40s: %s`; " LANGUAGE " functions take "
                             "and return int, float or bool only", function->name, variable->name, type_word(type));
                }
                ok = reject(&shader, function->line, message, MOVE_HINT);
            } else if (!result) {
                ok = usable_name(&shader, variable->name, function->line);
            }
        }
        if (ok) ok = check_block(&shader, function->body);
    }
    size_t placed = 0, closing = 0;
    for (size_t i = 0; ok && i < program->function_count; ++i) {
        if (program->functions[i].host_only) continue;
        size_t cycle = place(program, i, state, order, &placed, path, 0, &closing);
        if (cycle != SIZE_MAX) ok = recursion_error(&shader, path, closing, cycle);
    }
    if (ok) ok = library(&shader, order, placed, destination->write, destination->context);
#ifdef ALGODOWN_EMIT_GLSL
    static const char *const check_suffix = ".comp";
#else
    static const char *const check_suffix = ".hlsl";
#endif
    if (ok) ok = destination->next_file(destination->context, check_suffix);
    if (ok) {
        shader.base.write = destination->write;
        shader.base.output = destination->context;
        Emitter *out = &shader.base;
#ifdef ALGODOWN_EMIT_GLSL
        put(out, "// Checks ");
        put(out, program->project);
        put(out, ".glsl: glslangValidator -V ");
        put(out, program->project);
        put(out, ".comp\n#version 450\n#extension GL_ARB_gpu_shader_int64 : require\n"
                 "#extension GL_GOOGLE_include_directive : require\n#include \"");
        put(out, program->project);
        put(out, ".glsl\"\n\nlayout(local_size_x = 1) in;\nvoid main() {}\n");
#else
        put(out, "// Checks ");
        put(out, program->project);
        put(out, ".hlsli: dxc -T cs_6_0 -E main ");
        put(out, program->project);
        put(out, ".hlsl\n#include \"");
        put(out, program->project);
        put(out, ".hlsli\"\n\n[numthreads(1, 1, 1)]\nvoid main() {}\n");
#endif
        ok = out->ok;
    }
    /* `## Main` runs on the CPU: the C generator's program, with the same functions in C. */
    if (ok) ok = destination->next_file(destination->context, ".c") && emit(program, destination);
    free(shader.constant);
    free(shader.in_function);
    free(shader.needs);
    free(order);
    free(path);
    free(state);
    return ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
#ifdef ALGODOWN_EMIT_GLSL
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "glsl", ".glsl", shader_emit, true, false};
#else
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "hlsl", ".hlsli", shader_emit, true, false};
#endif
    return &generator;
}
