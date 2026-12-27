#include "../../core/generator.h"
#include "../../core/scalar_stop.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    MdWrite write;
    void *output;
    bool ok;
} Emitter;

static void put(Emitter *out, const char *text) {
    if (out->ok) out->ok = out->write(out->output, text, strlen(text));
}

static void indent(Emitter *out, unsigned depth) {
    for (unsigned i = 0; i < depth; ++i) put(out, "    ");
}

static void identifier(Emitter *out, const MdProgram *program, size_t index) {
    put(out, "md_var_");
    put(out, program->variables[index].name);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

#ifdef ALGODOWN_EMIT_TYPESCRIPT
static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "bigint";
    case MD_FLOAT: return "number";
    case MD_BOOL: return "boolean";
    case MD_TEXT: return "string";
    }
    return "never";
}
#endif

static void annotation(Emitter *out, MdType type) {
#ifdef ALGODOWN_EMIT_TYPESCRIPT
    put(out, ": ");
    put(out, type_name(type));
#else
    (void)out;
    (void)type;
#endif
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
            if (*p >= 32 && *p != 127) {
                char byte[] = {(char)*p, '\0'};
                put(out, byte);
            } else {
                char escape[5];
                snprintf(escape, sizeof(escape), "\\x%02x", (unsigned)*p);
                put(out, escape);
            }
        }
    }
    put(out, "\"");
}

static void expression(Emitter *out, const MdProgram *program, size_t index);

static void arguments(Emitter *out, const MdProgram *program, size_t first) {
    for (size_t i = first; i != SIZE_MAX; i = program->arguments[i].next) {
        if (i != first) put(out, ", ");
        expression(out, program, program->arguments[i].expression);
    }
}

static const char *binary_operator(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: case MD_CONCAT: return " + ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: return " * ";
    case MD_POWER: return " ** ";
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

static void expression(Emitter *out, const MdProgram *program, size_t index) {
    const MdExpr *expr = &program->expressions[index];
    switch (expr->kind) {
    case MD_BIND: {
        size_t binding = expr->value.binding.variable;
        put(out, "((");
        identifier(out, program, binding);
        annotation(out, program->variables[binding].type);
        put(out, ") => ");
        expression(out, program, expr->value.binding.body);
        put(out, ")(");
        expression(out, program, expr->value.binding.initializer);
        put(out, ")");
        break;
    }
    case MD_INTEGER: {
        char literal[32];
        snprintf(literal, sizeof(literal), "(%" PRId64 "n)", expr->value.integer);
        put(out, literal);
        break;
    }
    case MD_FLOAT_LITERAL: {
        char literal[40];
        snprintf(literal, sizeof(literal), "(%.17g)", expr->value.floating);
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
        identifier(out, program, expr->value.variable);
        break;
    case MD_CALL:
        function_name(out, &program->functions[expr->value.call.function]);
        put(out, "(");
        arguments(out, program, expr->value.call.first_argument);
        put(out, ")");
        break;
    case MD_FAILURE:
        put(out, "mdAbort(");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "md_utf8_char(");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "md_utf8_byte(");
        expression(out, program, expr->value.operands.left);
        put(out, ", ");
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_LENGTH:
        put(out, "BigInt(Array.from(");
        expression(out, program, expr->value.operands.left);
        put(out, ").length)");
        break;
    case MD_TO_TEXT: {
        MdType from = program->expressions[expr->value.operands.left].type;
        if (from == MD_BOOL) put(out, "(");
        else put(out, from == MD_FLOAT ? "md_float_text(" : "String(");
        expression(out, program, expr->value.operands.left);
        put(out, from == MD_BOOL ? " ? \"True\" : \"False\")" : ")");
        break;
    }
    case MD_ABS: case MD_ROUND_INT:
        if (expr->kind == MD_ROUND_INT) put(out, "md_round_int(");
        else put(out, expr->type == MD_FLOAT ? "Math.abs(" : "md_int_abs(");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_MIN: case MD_MAX: case MD_ROUND_TO:
        if (expr->kind == MD_MIN) put(out, "md_min(");
        else put(out, expr->kind == MD_MAX ? "md_max(" : "md_round_to(");
        expression(out, program, expr->value.operands.left);
        put(out, ", ");
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_REPEAT:
        put(out, "(");
        expression(out, program, expr->value.operands.left);
        put(out, ").repeat(Math.max(0, Number(");
        expression(out, program, expr->value.operands.right);
        put(out, ")))");
        break;
    case MD_TO_FLOAT: case MD_NEGATE: case MD_NOT:
        if (expr->kind == MD_TO_FLOAT) put(out, "Number(");
        else put(out, expr->kind == MD_NEGATE ? "(-" : "(!");
        expression(out, program, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_DIVIDE: case MD_FLOOR_DIVIDE: case MD_MODULO:
        if (expr->kind == MD_DIVIDE) put(out, "md_float_divide(");
        else if (expr->kind == MD_FLOOR_DIVIDE) put(out, expr->type == MD_FLOAT ? "md_float_floor(" : "md_floor_divide(");
        else put(out, expr->type == MD_FLOAT ? "md_float_modulo(" : "md_modulo(");
        expression(out, program, expr->value.operands.left);
        put(out, ", ");
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    default: {
        const char *op = binary_operator(expr->kind);
        if (!op) {
            out->ok = false;
            return;
        }
        put(out, "(");
#ifdef ALGODOWN_EMIT_TYPESCRIPT
        /* Preserve the checked scalar type when TypeScript narrows a literal. */
        bool equality = expr->kind == MD_EQUAL || expr->kind == MD_NOT_EQUAL;
        if (equality) put(out, "(");
#endif
        expression(out, program, expr->value.operands.left);
#ifdef ALGODOWN_EMIT_TYPESCRIPT
        if (equality) {
            put(out, " as ");
            put(out, type_name(program->expressions[expr->value.operands.left].type));
            put(out, ")");
        }
#endif
        put(out, op);
        expression(out, program, expr->value.operands.right);
        put(out, ")");
        break;
    }
    }
}

#define MD_SOURCE_COMMENT "//"
#include "../../core/scalar_source.h"

static void block(Emitter *out, const MdProgram *program, MdBlock body, unsigned depth) {
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent(out, depth);
        source_ref(out, program, statement->line);
        indent(out, depth);
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN:
            if (statement->kind == MD_DECLARE) {
                put(out, i >= program->constants.first && i < program->constants.past ? "const " : "let ");
            }
            identifier(out, program, statement->value.assignment.variable);
            if (statement->kind == MD_DECLARE) annotation(out, program->variables[statement->value.assignment.variable].type);
            put(out, " = ");
            expression(out, program, statement->value.assignment.expression);
            put(out, ";\n");
            break;
        case MD_PRINT:
            put(out, "md_print(");
            arguments(out, program, statement->value.first_argument);
            put(out, ");\n");
            break;
        case MD_IF: case MD_WHILE:
            put(out, statement->kind == MD_IF ? "if (" : "while (");
            expression(out, program, statement->value.branch.condition);
            put(out, ") {\n");
            block(out, program, statement->value.branch.body, depth + 1);
            indent(out, depth);
            if (statement->value.branch.alternate.first != statement->value.branch.alternate.past) {
                put(out, "} else {\n");
                block(out, program, statement->value.branch.alternate, depth + 1);
                indent(out, depth);
            }
            put(out, "}\n");
            break;
        case MD_RANGE:
            put(out, "for (let ");
            identifier(out, program, statement->value.range.variable);
            put(out, " of md_range(");
            expression(out, program, statement->value.range.start);
            put(out, ", ");
            expression(out, program, statement->value.range.stop);
            put(out, ", ");
            expression(out, program, statement->value.range.step);
            put(out, ")) {\n");
            block(out, program, statement->value.range.body, depth + 1);
            indent(out, depth);
            put(out, "}\n");
            break;
        case MD_RETURN:
            put(out, "return ");
            expression(out, program, statement->value.expression);
            put(out, ";\n");
            break;
        case MD_BREAK: put(out, "break;\n"); break;
        case MD_CONTINUE: put(out, "continue;\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        case MD_PASS: put(out, ";\n"); break;
        }
    }
}

static void float_printer(Emitter *out) {
    put(out, "// Float formatting adapted from the Markdown Code runtime (MIT License).\n"
             "function md_float_text(v"); annotation(out, MD_FLOAT);
    put(out, ") {\n"
             "    if (Number.isNaN(v)) return \"nan\";\n"
             "    if (!Number.isFinite(v)) return v > 0 ? \"inf\" : \"-inf\";\n"
             "    if (v === 0) return Object.is(v, -0) ? \"-0.0\" : \"0.0\";\n"
             "    const [mantissa, exponent] = Math.abs(v).toExponential().split(\"e\");\n"
             "    const digits = mantissa.replace(\".\", \"\");\n"
             "    const e = Number(exponent), point = e + 1;\n"
             "    let result;\n"
             "    if (e < -4 || e >= 16) {\n"
             "        result = mantissa + \"e\" + (e < 0 ? \"-\" : \"+\") + String(Math.abs(e)).padStart(2, \"0\");\n"
             "    } else if (point <= 0) {\n"
             "        result = \"0.\" + \"0\".repeat(-point) + digits;\n"
             "    } else if (point >= digits.length) {\n"
             "        result = digits + \"0\".repeat(point - digits.length) + \".0\";\n"
             "    } else {\n"
             "        result = digits.slice(0, point) + \".\" + digits.slice(point);\n"
             "    }\n"
             "    return v < 0 ? \"-\" + result : result;\n"
             "}\n\n");
}

static void float_arithmetic(Emitter *out, const char *name, const char *body) {
    put(out, "function "); put(out, name); put(out, "(a"); annotation(out, MD_FLOAT);
    put(out, ", b"); annotation(out, MD_FLOAT);
    put(out, ") {\n");
    put(out, body);
    put(out, "}\n\n");
}

static void emit_minmax(Emitter *out, bool min) {
    put(out, min ? "function md_min" : "function md_max");
#ifdef ALGODOWN_EMIT_TYPESCRIPT
    put(out, "<T extends bigint | number>(a: T, b: T)");
#else
    put(out, "(a, b)");
#endif
    put(out, min ? " { return b < a ? b : a; }\n\n" : " { return b > a ? b : a; }\n\n");
}

static void emit_round_to(Emitter *out) {
    put(out, "function md_round_to(value"); annotation(out, MD_FLOAT);
    put(out, ", digits"); annotation(out, MD_INT);
    put(out, ") {\n"
             "    if (digits < 0n || digits > 100n) throw new RangeError(\"round precision must be between 0 and 100\");\n"
             "    if (!Number.isFinite(value) || value === 0) return value;\n"
             "    const view = new DataView(new ArrayBuffer(8));\n"
             "    view.setFloat64(0, value);\n"
             "    const bits = view.getBigUint64(0);\n"
             "    const exp = (bits >> 52n) & 2047n;\n"
             "    let mantissa = bits & ((1n << 52n) - 1n);\n"
             "    if (exp !== 0n) mantissa |= 1n << 52n;\n"
             "    const binaryExponent = exp === 0n ? -1074n : exp - 1075n;\n"
             "    const scaled = mantissa * 10n ** digits;\n"
             "    let units;\n"
             "    if (binaryExponent >= 0n) units = scaled << binaryExponent;\n"
             "    else {\n"
             "        const divisor = 1n << -binaryExponent;\n"
             "        units = scaled / divisor;\n"
             "        const doubledRemainder = 2n * (scaled % divisor);\n"
             "        if (doubledRemainder > divisor || (doubledRemainder === divisor && units % 2n)) units++;\n"
             "    }\n"
             "    const precision = Number(digits);\n"
             "    const decimal = units.toString().padStart(precision + 1, \"0\");\n"
             "    const magnitude = precision === 0 ? decimal : decimal.slice(0, -precision) + \".\" + decimal.slice(-precision);\n"
             "    return Number((value < 0 ? \"-\" : \"\") + magnitude);\n"
             "}\n\n");
}

static void runtime(Emitter *out, const MdProgram *program) {
    bool divide = false, modulo = false, range = false, print = false;
    bool failure_expr = false, utf8_char = false, utf8_byte = false;
    bool float_divide = false, float_floor = false, float_modulo = false;
    bool float_print = false, float_text = false;
    bool int_abs = false, min = false, max = false, round_int = false, round_to = false;
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        utf8_byte |= expr->kind == MD_UTF8_BYTE;
        utf8_char |= expr->kind == MD_UTF8_CHAR;
        failure_expr |= expr->kind == MD_FAILURE;
        divide |= expr->kind == MD_FLOOR_DIVIDE && expr->type == MD_INT;
        modulo |= expr->kind == MD_MODULO && expr->type == MD_INT;
        float_divide |= expr->kind == MD_DIVIDE;
        float_floor |= expr->kind == MD_FLOOR_DIVIDE && expr->type == MD_FLOAT;
        float_modulo |= expr->kind == MD_MODULO && expr->type == MD_FLOAT;
        float_text |= expr->kind == MD_TO_TEXT && program->expressions[expr->value.operands.left].type == MD_FLOAT;
        int_abs |= expr->kind == MD_ABS && expr->type == MD_INT;
        min |= expr->kind == MD_MIN;
        max |= expr->kind == MD_MAX;
        round_int |= expr->kind == MD_ROUND_INT;
        round_to |= expr->kind == MD_ROUND_TO;
    }
    for (size_t i = 0; i < program->statement_count; ++i) {
        const MdStatement *statement = &program->statements[i];
        range |= statement->kind == MD_RANGE;
        if (statement->kind != MD_PRINT) continue;
        print = true;
        for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            float_print |= program->expressions[program->arguments[a].expression].type == MD_FLOAT;
        }
    }
    if (failure_expr) {
        put(out, "function mdAbort(message"); annotation(out, MD_TEXT);
        put(out, ")");
#ifdef ALGODOWN_EMIT_TYPESCRIPT
        put(out, ": never");
#endif
        put(out, " {\n"
                 "    throw new Error(message);\n"
                 "}\n"
                 "\n");
    }
    if (utf8_char) {
        put(out, "function md_utf8_char(code"); annotation(out, MD_INT);
        put(out, ") {\n"
                 "    if (code <= 0n || code > 0x10ffffn || (code >= 0xd800n && code <= 0xdfffn)) return \"\";\n"
                 "    return String.fromCodePoint(Number(code));\n"
                 "}\n\n");
    }
    if (utf8_byte) {
        put(out, "function md_utf8_byte(text"); annotation(out, MD_TEXT);
        put(out, ", offset"); annotation(out, MD_INT);
        put(out, ") {\n"
                 "    const bytes = new TextEncoder().encode(text);\n"
                 "    return offset >= 0n && offset < BigInt(bytes.length) ? BigInt(bytes[Number(offset)]) : -1n;\n"
                 "}\n\n");
    }
    if (float_print || float_text) float_printer(out);
    if (int_abs) {
        put(out, "function md_int_abs(value"); annotation(out, MD_INT);
        put(out, ") { return value < 0n ? -value : value; }\n\n");
    }
    if (min) emit_minmax(out, true);
    if (max) emit_minmax(out, false);
    if (round_int) {
        put(out, "function md_round_int(value"); annotation(out, MD_FLOAT);
        put(out, ") {\n"
                 "    if (!(value >= -(2 ** 63) && value < 2 ** 63)) throw new RangeError(\"cannot convert float to int\");\n"
                 "    const floor = Math.floor(value), fraction = value - floor;\n"
                 "    return BigInt(fraction > 0.5 || (fraction === 0.5 && floor % 2 !== 0) ? floor + 1 : floor);\n"
                 "}\n\n");
    }
    if (round_to) emit_round_to(out);
    if (print) {
        put(out, "function md_print(...values");
#ifdef ALGODOWN_EMIT_TYPESCRIPT
        put(out, ": (string | bigint | boolean");
        if (float_print) put(out, " | number");
        put(out, ")[]");
#endif
        put(out, ") {\n"
                 "    console.log(values.map(value => {\n"
                 "        if (typeof value === \"boolean\") return value ? \"True\" : \"False\";\n");
        if (float_print) put(out, "        if (typeof value === \"number\") return md_float_text(value);\n");
        put(out, "        return String(value);\n"
                 "    }).join(\" \"));\n"
                 "}\n\n");
    }
    if (divide) {
        put(out, "function md_floor_divide(a"); annotation(out, MD_INT);
        put(out, ", b"); annotation(out, MD_INT);
        put(out, ") {\n"
                 "    if (b === 0n) throw new RangeError(\"integer division by zero\");\n"
                 "    const q = a / b, r = a % b;\n"
                 "    return r !== 0n && (r < 0n) !== (b < 0n) ? q - 1n : q;\n"
                 "}\n\n");
    }
    if (modulo) {
        put(out, "function md_modulo(a"); annotation(out, MD_INT);
        put(out, ", b"); annotation(out, MD_INT);
        put(out, ") {\n"
                 "    if (b === 0n) throw new RangeError(\"integer modulo by zero\");\n"
                 "    const r = a % b;\n"
                 "    return r !== 0n && (r < 0n) !== (b < 0n) ? r + b : r;\n"
                 "}\n\n");
    }
    if (float_divide) float_arithmetic(out, "md_float_divide",
        "    if (b === 0) throw new RangeError(\"float division by zero\");\n"
        "    return a / b;\n");
    if (float_floor) float_arithmetic(out, "md_float_floor",
        "    if (b === 0) throw new RangeError(\"float floor division by zero\");\n"
        "    const r = a % b;\n"
        "    let q = (a - r) / b;\n"
        "    if (r !== 0 && (r < 0) !== (b < 0)) q--;\n"
        "    if (q === 0) return (a < 0 || Object.is(a, -0)) !== (b < 0) ? -0 : 0;\n"
        "    const floor = Math.floor(q);\n"
        "    return q - floor > 0.5 ? floor + 1 : floor;\n");
    if (float_modulo) float_arithmetic(out, "md_float_modulo",
        "    if (b === 0) throw new RangeError(\"float modulo by zero\");\n"
        "    const r = a % b;\n"
        "    if (r === 0) return b < 0 ? -0 : 0;\n"
        "    return (r < 0) !== (b < 0) ? r + b : r;\n");
    if (range) {
        put(out, "function* md_range(start"); annotation(out, MD_INT);
        put(out, ", stop"); annotation(out, MD_INT);
        put(out, ", step"); annotation(out, MD_INT);
        put(out, ") {\n"
                 "    if (step === 0n) throw new RangeError(\"range() step must not be zero\");\n"
                 "    for (let i = start; step > 0n ? i < stop : i > stop; i += step) yield i;\n"
                 "}\n\n");
    }
}

static bool emit_program(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {.write = write, .output = output, .ok = true};
    source_ref(&out, program, 0);
    put(&out, "// Generated by Markdown Code.\n\"use strict\";\n\n");
    runtime(&out, program);
    block(&out, program, program->constants, 0);
    if (program->constants.first != program->constants.past) put(&out, "\n");
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        source_ref(&out, program, function->line);
        put(&out, "function ");
        function_name(&out, function);
        put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            if (j) put(&out, ", ");
            size_t parameter = function->first_parameter + j;
            identifier(&out, program, parameter);
            annotation(&out, program->variables[parameter].type);
        }
        put(&out, ")");
        annotation(&out, function->type);
        put(&out, " {\n");
        block(&out, program, function->body, 1);
        put(&out, "}\n\n");
    }
    put(&out, "function main() {\n");
    block(&out, program, program->main, 1);
    put(&out, "}\n\n");
    if (!md_can_stop(program)) {
        put(&out, "main();\n");
        return out.ok;
    }
    put(&out, "try {\n"
              "    main();\n"
              "} catch (error) {\n"
              "    if (!(error instanceof Error) || ![\"Error\", \"RangeError\"].includes(error.name)) throw error;\n"
              "    console.error(\"error: \" + error.message);\n"
#ifdef ALGODOWN_EMIT_TYPESCRIPT
              "    process.exitCode = 1;\n"
#else
              "    if (globalThis.process) globalThis.process.exitCode = 1;\n"
#endif
              "}\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
#ifdef ALGODOWN_EMIT_TYPESCRIPT
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "typescript", ".ts", emit, true, false};
#else
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "javascript", ".js", emit, true, false};
#endif
    return &generator;
}
