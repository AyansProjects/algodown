/* Shared helpers for the standalone generators that include this header.
 * Everything is static: each generator is built as one translation unit. */
#ifndef ALGODOWN_NATIVE_GENERATOR_COMMON_H
#define ALGODOWN_NATIVE_GENERATOR_COMMON_H

#include "generator.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    MdWrite write;
    void *output;
    const MdProgram *program;
    bool ok;
    bool bare; /* the next binary expression is a whole condition or statement value: no parentheses */
} Emitter;

static inline void put(Emitter *out, const char *text) {
    if (out->ok) out->ok = out->write(out->output, text, strlen(text));
}

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
static inline void putf(Emitter *out, const char *format, ...) {
    char buffer[256];
    va_list arguments;
    va_start(arguments, format);
    int size = vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    if (size < 0 || (size_t)size >= sizeof(buffer)) {
        out->ok = false;
        return;
    }
    put(out, buffer);
}

static inline void indent_by(Emitter *out, unsigned depth, const char *unit) {
    for (unsigned i = 0; i < depth; ++i) put(out, unit);
}

/* prefix + source name + "_" + index: unique in every scope, so block and function scoping agree.
 * The front end names the temporaries of comparison chains with a leading digit. */
static inline void numbered_name(Emitter *out, const char *prefix, size_t index) {
    const char *name = out->program->variables[index].name;
    if (*name >= '0' && *name <= '9') {
        putf(out, "md_tmp_%zu", index);
        return;
    }
    put(out, prefix);
    put(out, name);
    putf(out, "_%zu", index);
}

/* Returns whether to parenthesize a binary expression, and clears the request for bare output. */
static inline bool wrap(Emitter *out) {
    bool bare = out->bare;
    out->bare = false;
    return !bare;
}

/* The project name as a type name: hello_world -> HelloWorld (Md first when it would start with a digit). */
static inline void pascal_case(Emitter *out, const char *name) {
    if (*name >= '0' && *name <= '9') put(out, "Md");
    bool upper = true;
    for (const char *p = name; *p; ++p) {
        if (*p == '_') {
            upper = true;
            continue;
        }
        char letter[2] = {upper && *p >= 'a' && *p <= 'z' ? (char)(*p - 'a' + 'A') : *p, '\0'};
        put(out, letter);
        upper = false;
    }
}

static inline void int_literal(Emitter *out, int64_t value) {
    putf(out, "%" PRId64, value);
}

/* The shortest decimal that reads back as the same double, always with a point or an exponent. */
static inline void float_literal(Emitter *out, double value) {
    char text[40];
    for (int precision = 1; precision <= 17; ++precision) {
        snprintf(text, sizeof(text), "%.*g", precision, value);
        if (strtod(text, NULL) == value) break;
    }
    put(out, text);
    if (!strpbrk(text, ".e")) put(out, ".0");
}

/* Decodes one UTF-8 sequence (the front end only accepts valid UTF-8). */
static inline uint32_t utf8_next(const unsigned char **cursor) {
    const unsigned char *p = *cursor;
    uint32_t value;
    int extra;
    if (*p < 0x80) { value = *p; extra = 0; }
    else if (*p < 0xE0) { value = *p & 0x1Fu; extra = 1; }
    else if (*p < 0xF0) { value = *p & 0x0Fu; extra = 2; }
    else { value = *p & 0x07u; extra = 3; }
    ++p;
    for (int i = 0; i < extra && (*p & 0xC0u) == 0x80u; ++i) value = (value << 6) | (*p++ & 0x3Fu);
    *cursor = p;
    return value;
}

typedef enum {
    ESCAPE_RAW,      /* non-ASCII text is written as UTF-8 */
    ESCAPE_UTF16,    /* \uXXXX, with surrogate pairs */
    ESCAPE_BRACED,   /* \u{X} */
    ESCAPE_BIDI      /* UTF-8 with direction controls written as \uXXXX */
} UnicodeEscape;

/* A double-quoted literal with backslash escapes. `extra` lists characters that also need a backslash;
 * `control` formats the other control bytes (for example "\\u%04X" or "\\x%02X"). */
static inline void quoted(Emitter *out, const char *value, const char *extra, UnicodeEscape unicode,
                          const char *control) {
    put(out, "\"");
    for (const unsigned char *p = (const unsigned char *)value; *p;) {
        unsigned char c = *p;
        if (c >= 0x80) {
            if (unicode == ESCAPE_RAW || unicode == ESCAPE_BIDI) {
                const unsigned char *start = p;
                uint32_t code = utf8_next(&p);
                if (unicode == ESCAPE_BIDI && (code == 0x061Cu || code == 0x200Eu || code == 0x200Fu ||
                    (code >= 0x2028u && code <= 0x202Eu) || (code >= 0x2066u && code <= 0x206Fu))) {
                    putf(out, "\\u%04" PRIX32, code);
                } else {
                    char bytes[5] = {0};
                    memcpy(bytes, start, (size_t)(p - start));
                    put(out, bytes);
                }
                continue;
            }
            uint32_t code = utf8_next(&p);
            if (unicode == ESCAPE_BRACED) putf(out, "\\u{%" PRIX32 "}", code);
            else if (code > 0xFFFFu) {
                code -= 0x10000u;
                putf(out, "\\u%04" PRIX32 "\\u%04" PRIX32, 0xD800u + (code >> 10), 0xDC00u + (code & 0x3FFu));
            } else putf(out, "\\u%04" PRIX32, code);
            continue;
        }
        ++p;
        switch (c) {
        case '\\': put(out, "\\\\"); break;
        case '"': put(out, "\\\""); break;
        case '\n': put(out, "\\n"); break;
        case '\r': put(out, "\\r"); break;
        case '\t': put(out, "\\t"); break;
        default:
            if (c < 32 || c == 127) {
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
#endif
                putf(out, control, (unsigned)c);
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
            } else {
                char text[3] = {'\\', (char)c, '\0'};
                put(out, extra && strchr(extra, c) ? text : text + 1);
            }
        }
    }
    put(out, "\"");
}

/* What a program uses, so each generator writes only the helpers it needs. */
typedef struct {
    bool any[MD_FAILURE + 1];
    bool on_int[MD_FAILURE + 1];
    bool on_float[MD_FAILURE + 1];
    bool text_of[MD_FLOAT + 1];
    bool printed[MD_FLOAT + 1];
    bool print, range, float_text;
} Usage;

static inline Usage program_usage(const MdProgram *program) {
    Usage usage;
    memset(&usage, 0, sizeof(usage));
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        usage.any[expr->kind] = true;
        if (expr->type == MD_INT) usage.on_int[expr->kind] = true;
        if (expr->type == MD_FLOAT) usage.on_float[expr->kind] = true;
        if (expr->kind == MD_TO_TEXT) usage.text_of[program->expressions[expr->value.operands.left].type] = true;
    }
    for (size_t i = 0; i < program->statement_count; ++i) {
        const MdStatement *statement = &program->statements[i];
        usage.range |= statement->kind == MD_RANGE;
        if (statement->kind != MD_PRINT) continue;
        usage.print = true;
        for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            usage.printed[program->expressions[program->arguments[a].expression].type] = true;
        }
    }
    usage.float_text = usage.text_of[MD_FLOAT] || usage.printed[MD_FLOAT];
    return usage;
}

static inline bool block_ends(const MdProgram *program, MdBlock body);

/* A break that leaves this loop (not one in a nested loop). */
static inline bool loop_breaks(const MdProgram *program, MdBlock body) {
    for (size_t i = body.first; i < body.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        if (statement->kind == MD_BREAK) return true;
        if (statement->kind == MD_IF &&
            (loop_breaks(program, statement->value.branch.body) ||
             loop_breaks(program, statement->value.branch.alternate))) return true;
    }
    return false;
}

/* Whether a loop body continues at its own level (continue in a nested loop belongs to that loop). */
static inline bool loop_continues(const MdProgram *program, MdBlock body) {
    for (size_t i = body.first; i < body.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        if (statement->kind == MD_CONTINUE) return true;
        if (statement->kind == MD_IF &&
            (loop_continues(program, statement->value.branch.body) ||
             loop_continues(program, statement->value.branch.alternate))) return true;
    }
    return false;
}

/* True when control never continues after the statement, so anything after it in the block is dead. */
static inline bool statement_ends(const MdProgram *program, const MdStatement *statement) {
    switch (statement->kind) {
    case MD_RETURN: case MD_BREAK: case MD_CONTINUE: return true;
    case MD_IF:
        return statement->value.branch.alternate.first != statement->value.branch.alternate.past &&
            block_ends(program, statement->value.branch.body) &&
            block_ends(program, statement->value.branch.alternate);
    case MD_WHILE: {
        const MdExpr *condition = &program->expressions[statement->value.branch.condition];
        return condition->kind == MD_BOOLEAN && condition->value.boolean &&
            !loop_breaks(program, statement->value.branch.body);
    }
    default: return false;
    }
}

static inline bool block_ends(const MdProgram *program, MdBlock body) {
    for (size_t i = body.first; i < body.past; i = program->statements[i].next) {
        if (statement_ends(program, &program->statements[i])) return true;
    }
    return false;
}

/* How a range loop can be written: a literal step fixes the direction, and a step of one cannot overflow. */
static inline bool block_assigns(const MdProgram *program, MdBlock body, size_t variable);

typedef struct {
    bool known_step, ascending, unit_step, literal_stop, own_cursor;
} RangeShape;

/* An integer literal, or the negation of one. */
static inline bool constant_int(const MdProgram *program, size_t index, int64_t *value) {
    const MdExpr *expr = &program->expressions[index];
    if (expr->kind == MD_INTEGER) {
        *value = expr->value.integer;
        return true;
    }
    if (expr->kind == MD_NEGATE && program->expressions[expr->value.operands.left].kind == MD_INTEGER) {
        int64_t positive = program->expressions[expr->value.operands.left].value.integer;
        if (positive == INT64_MIN) return false;
        *value = -positive;
        return true;
    }
    return false;
}

/* Left-associative operators: `a + b + c` needs no parentheses around `a + b` in any target. */
static inline bool same_chain(const MdProgram *program, const MdExpr *expr, size_t left) {
    const MdExpr *inner = &program->expressions[left];
    if (inner->kind != expr->kind) return false;
    switch (expr->kind) {
    case MD_ADD: case MD_SUBTRACT: case MD_MULTIPLY: case MD_CONCAT: case MD_AND: case MD_OR: return true;
    default: return false;
    }
}

static inline RangeShape range_shape(const MdProgram *program, const MdStatement *statement) {
    int64_t step = 0, stop = 0;
    RangeShape shape = {false, false, false, false, false};
    shape.known_step = constant_int(program, statement->value.range.step, &step) && step != 0;
    shape.ascending = shape.known_step && step > 0;
    shape.unit_step = shape.known_step && (step == 1 || step == -1);
    shape.literal_stop = constant_int(program, statement->value.range.stop, &stop);
    shape.own_cursor = block_assigns(program, statement->value.range.body, statement->value.range.variable);
    return shape;
}

static inline bool empty_block(MdBlock body) {
    return body.first == body.past;
}

/* The single statement of an else block that holds only an if, for `else if` chains. */
static inline const MdStatement *else_if(const MdProgram *program, MdBlock alternate) {
    if (empty_block(alternate)) return NULL;
    const MdStatement *statement = &program->statements[alternate.first];
    return statement->kind == MD_IF && statement->next == alternate.past ? statement : NULL;
}


/* Whether a block assigns the variable again (parameters some languages make read-only). */
static inline bool block_assigns(const MdProgram *program, MdBlock body, size_t variable) {
    for (size_t i = body.first; i < body.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        switch (statement->kind) {
        case MD_ASSIGN:
            if (statement->value.assignment.variable == variable) return true;
            break;
        case MD_IF: case MD_WHILE:
            if (block_assigns(program, statement->value.branch.body, variable) ||
                block_assigns(program, statement->value.branch.alternate, variable)) return true;
            break;
        case MD_RANGE:
            if (block_assigns(program, statement->value.range.body, variable)) return true;
            break;
        default: break;
        }
    }
    return false;
}

/* Whether a variable is one of the program's constants (declared in the Constants section). */
static inline bool is_constant(const MdProgram *program, size_t variable) {
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        if (program->statements[i].value.assignment.variable == variable) return true;
    }
    return false;
}

/* Whether any statement assigns the variable after its declaration (indices are unique per variable). */
static inline bool reassigned(const MdProgram *program, size_t variable) {
    for (size_t i = 0; i < program->statement_count; ++i) {
        const MdStatement *statement = &program->statements[i];
        if (statement->kind == MD_ASSIGN && statement->value.assignment.variable == variable) return true;
    }
    return false;
}

/* Calls visit for every MD_BIND in an expression, outermost first. */
static inline void each_binding(const MdProgram *program, size_t index, void (*visit)(Emitter *, size_t, unsigned),
                         Emitter *out, unsigned depth) {
    const MdExpr *expr = &program->expressions[index];
    switch (expr->kind) {
    case MD_BIND:
        visit(out, index, depth);
        each_binding(program, expr->value.binding.initializer, visit, out, depth);
        each_binding(program, expr->value.binding.body, visit, out, depth);
        break;
    case MD_CALL:
        for (size_t a = expr->value.call.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            each_binding(program, program->arguments[a].expression, visit, out, depth);
        }
        break;
    case MD_INTEGER: case MD_BOOLEAN: case MD_STRING: case MD_VARIABLE: case MD_FLOAT_LITERAL:
        break;
    case MD_NEGATE: case MD_NOT: case MD_LENGTH: case MD_TO_FLOAT: case MD_TO_TEXT: case MD_ABS:
    case MD_ROUND_INT: case MD_UTF8_CHAR: case MD_FAILURE:
        each_binding(program, expr->value.operands.left, visit, out, depth);
        break;
    default:
        each_binding(program, expr->value.operands.left, visit, out, depth);
        each_binding(program, expr->value.operands.right, visit, out, depth);
        break;
    }
}

/* Calls visit for each expression a statement evaluates directly (not its nested blocks). */
static inline void statement_expressions(const MdProgram *program, const MdStatement *statement,
                                  void (*visit)(Emitter *, size_t, unsigned), Emitter *out, unsigned depth) {
    switch (statement->kind) {
    case MD_DECLARE: case MD_ASSIGN:
        each_binding(program, statement->value.assignment.expression, visit, out, depth);
        break;
    case MD_PRINT:
        for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
            each_binding(program, program->arguments[a].expression, visit, out, depth);
        }
        break;
    case MD_IF: case MD_WHILE:
        each_binding(program, statement->value.branch.condition, visit, out, depth);
        break;
    case MD_RANGE:
        each_binding(program, statement->value.range.start, visit, out, depth);
        each_binding(program, statement->value.range.stop, visit, out, depth);
        each_binding(program, statement->value.range.step, visit, out, depth);
        break;
    case MD_RETURN:
        each_binding(program, statement->value.expression, visit, out, depth);
        break;
    default: break;
    }
}

#endif
