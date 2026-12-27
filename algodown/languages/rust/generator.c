#include "../../core/generator.h"
#include "../../core/scalar_stop.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    MdWrite write;
    void *output;
    const MdProgram *program;
    bool *constants;
    bool ok;
} Emitter;

static void put(Emitter *out, const char *text) {
    if (out->ok) out->ok = out->write(out->output, text, strlen(text));
}

static void indent(Emitter *out, unsigned depth) {
    for (unsigned i = 0; i < depth; ++i) put(out, "    ");
}

static void variable(Emitter *out, size_t index) {
    char suffix[32];
    snprintf(suffix, sizeof(suffix), "_%zu", index);
    put(out, "md_var_");
    put(out, out->program->variables[index].name);
    put(out, suffix);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "i64";
    case MD_FLOAT: return "f64";
    case MD_BOOL: return "bool";
    case MD_TEXT: return "String";
    }
    return "()";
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

static void text_expression(Emitter *out, size_t index) {
    switch (out->program->expressions[index].type) {
    case MD_INT:
        put(out, "("); expression(out, index); put(out, ").to_string()");
        break;
    case MD_FLOAT:
        put(out, "md_float_text("); expression(out, index); put(out, ")");
        break;
    case MD_BOOL:
        put(out, "(if "); expression(out, index); put(out, " { \"True\" } else { \"False\" }).to_owned()");
        break;
    case MD_TEXT:
        expression(out, index);
        break;
    }
}

static void arguments(Emitter *out, size_t index, bool print) {
    for (size_t i = index; i != SIZE_MAX; i = out->program->arguments[i].next) {
        if (i != index) put(out, ", ");
        size_t argument = out->program->arguments[i].expression;
        if (print) text_expression(out, argument);
        else expression(out, argument);
    }
}

static const char *binary_operator(MdExprKind kind) {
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

static const char *binary_helper(const MdExpr *expr) {
    switch (expr->kind) {
    case MD_FLOOR_DIVIDE: return expr->type == MD_FLOAT ? "md_float_floor" : "md_int_floor";
    case MD_MODULO: return expr->type == MD_FLOAT ? "md_float_modulo" : "md_int_modulo";
    case MD_DIVIDE: return "md_float_divide";
    case MD_MIN: return "md_min";
    case MD_MAX: return "md_max";
    case MD_POWER: return "md_int_power";
    case MD_REPEAT: return "md_text_repeat";
    case MD_ROUND_TO: return "md_round_to";
    default: return NULL;
    }
}

static const char *wrapping_method(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: return ").wrapping_add(";
    case MD_SUBTRACT: return ").wrapping_sub(";
    case MD_MULTIPLY: return ").wrapping_mul(";
    default: return NULL;
    }
}

static void binary(Emitter *out, const MdExpr *expr) {
    const char *helper = binary_helper(expr);
    const char *method = expr->type == MD_INT ? wrapping_method(expr->kind) : NULL;
    const char *op = binary_operator(expr->kind);
    if (!helper && !method && !op && expr->kind != MD_CONCAT) {
        out->ok = false;
        return;
    }
    if (helper) put(out, helper);
    put(out, "(");
    expression(out, expr->value.operands.left);
    if (helper) put(out, ", ");
    else if (method) put(out, method);
    else put(out, expr->kind == MD_CONCAT ? " + &(" : op);
    expression(out, expr->value.operands.right);
    put(out, expr->kind == MD_CONCAT ? "))" : ")");
}

static void expression(Emitter *out, size_t index) {
    const MdExpr *expr = &out->program->expressions[index];
    switch (expr->kind) {
    case MD_INTEGER: {
        char literal[40];
        snprintf(literal, sizeof(literal), "(%" PRId64 "i64)", expr->value.integer);
        put(out, literal);
        break;
    }
    case MD_FLOAT_LITERAL: {
        char literal[48];
        snprintf(literal, sizeof(literal), "(%.17gf64)", expr->value.floating);
        put(out, literal);
        break;
    }
    case MD_BOOLEAN:
        put(out, expr->value.boolean ? "true" : "false");
        break;
    case MD_STRING:
        string(out, expr->value.text); put(out, ".to_owned()");
        break;
    case MD_VARIABLE: {
        size_t i = expr->value.variable;
        if (out->constants[i] && expr->type != MD_TEXT) put(out, "*");
        variable(out, i);
        if (expr->type == MD_TEXT) put(out, ".clone()");
        break;
    }
    case MD_BIND:
        put(out, "{ let "); variable(out, expr->value.binding.variable);
        put(out, " = "); expression(out, expr->value.binding.initializer);
        put(out, "; "); expression(out, expr->value.binding.body); put(out, " }");
        break;
    case MD_CALL:
        function_name(out, &out->program->functions[expr->value.call.function]); put(out, "(");
        arguments(out, expr->value.call.first_argument, false); put(out, ")");
        break;
    case MD_TO_TEXT:
        text_expression(out, expr->value.operands.left);
        break;
    case MD_FAILURE:
        put(out, "md_abort(");
        expression(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "md_utf8_char(");
        expression(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "md_utf8_byte(&(");
        expression(out, expr->value.operands.left);
        put(out, "), ");
        expression(out, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_NEGATE: case MD_NOT: case MD_LENGTH: case MD_TO_FLOAT: case MD_ABS: case MD_ROUND_INT:
        if (expr->kind == MD_ROUND_INT) put(out, "md_round_int");
        put(out, expr->kind == MD_LENGTH ? "((" : "(");
        if (expr->kind == MD_NOT) put(out, "!");
        if (expr->kind == MD_NEGATE && expr->type == MD_FLOAT) put(out, "-");
        expression(out, expr->value.operands.left);
        switch (expr->kind) {
        case MD_LENGTH: put(out, ").chars().count() as i64)"); break;
        case MD_TO_FLOAT: put(out, " as f64)"); break;
        case MD_NEGATE: put(out, expr->type == MD_INT ? ").wrapping_neg()" : ")"); break;
        case MD_ABS: put(out, expr->type == MD_INT ? ").wrapping_abs()" : ").abs()"); break;
        default: put(out, ")"); break;
        }
        break;
    default:
        binary(out, expr);
        break;
    }
}

#define MD_SOURCE_COMMENT "//"
#include "../../core/scalar_source.h"

static void block(Emitter *out, MdBlock body, unsigned depth) {
    for (size_t i = body.first; i < body.past && out->ok; i = out->program->statements[i].next) {
        const MdStatement *statement = &out->program->statements[i];
        indent(out, depth);
        source_ref(out, out->program, statement->line);
        indent(out, depth);
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN:
            if (statement->kind == MD_DECLARE) put(out, "let mut ");
            variable(out, statement->value.assignment.variable); put(out, " = ");
            expression(out, statement->value.assignment.expression); put(out, ";\n");
            break;
        case MD_PRINT:
            if (statement->value.first_argument == SIZE_MAX) {
                put(out, "println!();\n");
                break;
            }
            put(out, "println!(\"{}\", ["); arguments(out, statement->value.first_argument, true);
            put(out, "].join(\" \"));\n");
            break;
        case MD_IF: case MD_WHILE:
            put(out, statement->kind == MD_IF ? "if " : "while ");
            expression(out, statement->value.branch.condition); put(out, " {\n");
            block(out, statement->value.branch.body, depth + 1);
            indent(out, depth);
            if (statement->value.branch.alternate.first != statement->value.branch.alternate.past) {
                put(out, "} else {\n");
                block(out, statement->value.branch.alternate, depth + 1);
                indent(out, depth);
            }
            put(out, "}\n");
            break;
        case MD_RANGE:
            put(out, "for mut "); variable(out, statement->value.range.variable);
            put(out, " in md_range("); expression(out, statement->value.range.start);
            put(out, ", "); expression(out, statement->value.range.stop);
            put(out, ", "); expression(out, statement->value.range.step);
            put(out, ") {\n");
            block(out, statement->value.range.body, depth + 1);
            indent(out, depth); put(out, "}\n");
            break;
        case MD_RETURN:
            put(out, "return "); expression(out, statement->value.expression); put(out, ";\n");
            break;
        case MD_BREAK: put(out, "break;\n"); break;
        case MD_CONTINUE: put(out, "continue;\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        case MD_PASS: put(out, "// no operation\n"); break;
        }
    }
}

static void runtime(Emitter *out) {
    bool used[MD_FAILURE + 1] = {false};
    bool int_floor = false, int_modulo = false, float_floor = false, float_modulo = false, float_text = false;
    const MdProgram *program = out->program;
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        used[expr->kind] = true;
        int_floor |= expr->kind == MD_FLOOR_DIVIDE && expr->type == MD_INT;
        int_modulo |= expr->kind == MD_MODULO && expr->type == MD_INT;
        float_floor |= expr->kind == MD_FLOOR_DIVIDE && expr->type == MD_FLOAT;
        float_modulo |= expr->kind == MD_MODULO && expr->type == MD_FLOAT;
        float_text |= expr->kind == MD_TO_TEXT && program->expressions[expr->value.operands.left].type == MD_FLOAT;
    }
    bool range = false;
    for (size_t i = 0; i < program->statement_count; ++i) {
        const MdStatement *statement = &program->statements[i];
        range |= statement->kind == MD_RANGE;
        if (statement->kind != MD_PRINT) continue;
        for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            float_text |= program->expressions[program->arguments[a].expression].type == MD_FLOAT;
        }
    }
    if (range) {
        put(out, "fn md_range(start: i64, stop: i64, step: i64) -> impl Iterator<Item = i64> {\n"
                 "    assert!(step != 0, \"range() step must not be zero\");\n"
                 "    let mut current = start;\n"
                 "    std::iter::from_fn(move || {\n"
                 "        if if step > 0 { current >= stop } else { current <= stop } { return None; }\n"
                 "        let result = current;\n"
                 "        current = current.checked_add(step).unwrap_or(stop);\n"
                 "        Some(result)\n"
                 "    })\n"
                 "}\n\n");
    }
    if (float_text) {
        put(out, "fn md_float_text(v: f64) -> String {\n"
                 "    if v.is_nan() { return \"nan\".to_owned(); }\n"
                 "    if !v.is_finite() { return v.to_string(); }\n"
                 "    let scientific = format!(\"{v:e}\");\n"
                 "    let (mantissa, exponent) = scientific.split_once('e').unwrap();\n"
                 "    let e: i32 = exponent.parse().unwrap();\n"
                 "    if !(-4..16).contains(&e) { return format!(\"{mantissa}e{e:+03}\"); }\n"
                 "    let mut fixed = v.to_string();\n"
                 "    if !fixed.contains('.') { fixed.push_str(\".0\"); }\n"
                 "    fixed\n"
                 "}\n\n");
    }
    if (int_floor) {
        put(out, "fn md_int_floor(a: i64, b: i64) -> i64 {\n"
                 "    let q = a.wrapping_div(b);\n"
                 "    let r = a.wrapping_rem(b);\n"
                 "    if r != 0 && (r < 0) != (b < 0) { q - 1 } else { q }\n"
                 "}\n\n");
    }
    if (int_modulo) {
        put(out, "fn md_int_modulo(a: i64, b: i64) -> i64 {\n"
                 "    let r = a.wrapping_rem(b);\n"
                 "    if r != 0 && (r < 0) != (b < 0) { r + b } else { r }\n"
                 "}\n\n");
    }
    if (used[MD_DIVIDE]) {
        put(out, "fn md_float_divide(a: f64, b: f64) -> f64 {\n"
                 "    assert!(b != 0.0, \"float division by zero\");\n"
                 "    a / b\n"
                 "}\n\n");
    }
    if (float_floor) {
        put(out, "fn md_float_floor(a: f64, b: f64) -> f64 {\n"
                 "    assert!(b != 0.0, \"float floor division by zero\");\n"
                 "    let r = a % b;\n"
                 "    let mut q = (a - r) / b;\n"
                 "    if r != 0.0 && (r < 0.0) != (b < 0.0) { q -= 1.0; }\n"
                 "    if q == 0.0 { return 0.0f64.copysign(a / b); }\n"
                 "    let floor = q.floor();\n"
                 "    if q - floor > 0.5 { floor + 1.0 } else { floor }\n"
                 "}\n\n");
    }
    if (float_modulo) {
        put(out, "fn md_float_modulo(a: f64, b: f64) -> f64 {\n"
                 "    assert!(b != 0.0, \"float modulo by zero\");\n"
                 "    let r = a % b;\n"
                 "    if r == 0.0 { return 0.0f64.copysign(b); }\n"
                 "    if (r < 0.0) != (b < 0.0) { r + b } else { r }\n"
                 "}\n\n");
    }
    if (used[MD_POWER]) {
        put(out, "fn md_int_power(mut base: i64, mut exponent: i64) -> i64 {\n"
                 "    assert!(exponent >= 0, \"negative exponent for an int power\");\n"
                 "    let mut result = 1i64;\n"
                 "    while exponent > 0 {\n"
                 "        if exponent & 1 != 0 { result = result.wrapping_mul(base); }\n"
                 "        exponent >>= 1;\n"
                 "        if exponent != 0 { base = base.wrapping_mul(base); }\n"
                 "    }\n"
                 "    result\n"
                 "}\n\n");
    }
    if (used[MD_REPEAT]) {
        put(out, "fn md_text_repeat(value: String, count: i64) -> String {\n"
                 "    if count <= 0 || value.is_empty() { return String::new(); }\n"
                 "    value.repeat(usize::try_from(count).expect(\"text is too long\"))\n"
                 "}\n\n");
    }
    if (used[MD_MIN]) put(out, "fn md_min<T: PartialOrd>(a: T, b: T) -> T { if b < a { b } else { a } }\n\n");
    if (used[MD_MAX]) put(out, "fn md_max<T: PartialOrd>(a: T, b: T) -> T { if b > a { b } else { a } }\n\n");
    if (used[MD_ROUND_INT]) {
        put(out, "fn md_round_int(value: f64) -> i64 {\n"
                 "    let rounded = value.round_ties_even();\n"
                 "    assert!((-9223372036854775808.0..9223372036854775808.0).contains(&rounded), \"cannot convert float to int\");\n"
                 "    rounded as i64\n"
                 "}\n\n");
    }
    if (used[MD_ROUND_TO]) {
        put(out, "fn md_round_to(value: f64, digits: i64) -> f64 {\n"
                 "    assert!((0..=100).contains(&digits), \"round precision must be between 0 and 100\");\n"
                 "    if !value.is_finite() { return value; }\n"
                 "    let digits = digits as usize;\n"
                 "    format!(\"{value:.digits$}\").parse().unwrap()\n"
                 "}\n\n");
    }
}

static bool emit_program(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    bool *constants = calloc(program->variable_count ? program->variable_count : 1, sizeof(*constants));
    if (!constants) return false;
    Emitter out = {write, output, program, constants, true};
    source_ref(&out, program, 0);
    put(&out, "// Generated by Markdown Code.\n"
              "#![allow(dead_code, non_snake_case, non_upper_case_globals, unused_mut, unused_parens, unused_variables, unused_assignments)]\n\n");
    bool failure_expr = false, utf8_char = false, utf8_byte = false;
    for (size_t i = 0; i < program->expression_count; ++i) {
        utf8_byte |= program->expressions[i].kind == MD_UTF8_BYTE;
        utf8_char |= program->expressions[i].kind == MD_UTF8_CHAR;
        failure_expr |= program->expressions[i].kind == MD_FAILURE;
    }
    if (failure_expr) {
        put(&out, "fn md_abort(message: String) -> String {\n"
                 "    eprintln!(\"error: {}\", message);\n"
                 "    std::process::exit(1);\n"
                 "}\n"
                 "\n");
    }
    if (utf8_char) {
        put(&out, "fn md_utf8_char(code: i64) -> String {\n"
                 "    if code == 0 { return String::new(); }\n"
                 "    u32::try_from(code).ok().and_then(char::from_u32).map_or_else(String::new, |ch| ch.to_string())\n"
                 "}\n"
                 "\n");
    }
    if (utf8_byte) {
        put(&out, "fn md_utf8_byte(text: &str, offset: i64) -> i64 {\n"
                 "    usize::try_from(offset).ok().and_then(|i| text.as_bytes().get(i)).map_or(-1, |b| i64::from(*b))\n"
                 "}\n"
                 "\n");
    }
    runtime(&out);
    for (size_t i = program->constants.first; i < program->constants.past; ++i) {
        source_ref(&out, program, program->statements[i].line);
        const MdStatement *statement = &program->statements[i];
        size_t index = statement->value.assignment.variable;
        constants[index] = true;
        put(&out, "static "); variable(&out, index); put(&out, ": std::sync::LazyLock<");
        put(&out, type_name(program->variables[index].type)); put(&out, "> = std::sync::LazyLock::new(|| ");
        expression(&out, statement->value.assignment.expression); put(&out, ");\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        source_ref(&out, program, function->line);
        put(&out, "fn "); function_name(&out, function); put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            if (j) put(&out, ", ");
            size_t parameter = function->first_parameter + j;
            put(&out, "mut "); variable(&out, parameter); put(&out, ": ");
            put(&out, type_name(program->variables[parameter].type));
        }
        put(&out, ") -> "); put(&out, type_name(function->type)); put(&out, " {\n");
        block(&out, function->body, 1); put(&out, "}\n\n");
    }
    put(&out, "fn main() {\n");
    if (md_can_stop(program)) {
        put(&out, "    std::panic::set_hook(Box::new(|info| {\n"
                  "        let message = if let Some(text) = info.payload().downcast_ref::<String>() {\n"
                  "            text.clone()\n"
                  "        } else if let Some(text) = info.payload().downcast_ref::<&str>() {\n"
                  "            text.to_string()\n"
                  "        } else {\n"
                  "            \"panic\".to_string()\n"
                  "        };\n"
                  "        eprintln!(\"error: {}\", message);\n"
                  "        std::process::exit(1);\n"
                  "    }));\n");
    }
    for (size_t i = program->constants.first; i < program->constants.past; ++i) {
        source_ref(&out, program, program->statements[i].line);
        put(&out, "    std::sync::LazyLock::force(&");
        variable(&out, program->statements[i].value.assignment.variable); put(&out, ");\n");
    }
    block(&out, program->main, 1); put(&out, "}\n");
    free(constants);
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "rust", ".rs", emit, true, false};
    return &generator;
}
